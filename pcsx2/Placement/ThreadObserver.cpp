// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Placement/ThreadObserver.h"
#include "Placement/HostView.h"
#include "Placement/PlacementApplier.h"
#include "Placement/PlacementStore.h"
#include "Placement/WaitPolicy.h"

#include "PerformanceMetrics.h"
#include "Placement/PlacementRuntime.h"
#include "R3000A.h"
#include "R5900.h"
#include "VU.h"
#include "VUmicro.h"
#include "GS/GSPerfMon.h"

#include "common/Console.h"
#include "common/SpinTime.h"
#include "common/Threading.h"

#include "fmt/format.h"

#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

#if defined(__linux__)
#include <time.h>
#endif

namespace ThreadObserver
{
	namespace
	{
		constexpr size_t kRoles = static_cast<size_t>(Role::Count);
		constexpr std::array<const char*, kRoles> kRoleNames = {"ee", "gs", "gsback", "vu1", "iop"};

		/// The placement controller's late windows since the last record.
		std::atomic<u32> s_controller_late{0};
		/// The EE's wait shares of the controller's latest window (GS, VU1, IOP); negative where not measured.
		std::array<std::atomic<double>, 3> s_ee_wait = {-1.0, -1.0, -1.0};

		// A window every 0.5 s, and the sampler wakes only then. Which class of processor a thread ran on needs a read
		// only for a thread whose mask spans classes: a thread confined to one class can only have run there, and is
		// credited with it without a read. A thread that spans classes has its last processor read once a window, an
		// unbiased but coarse share (all or nothing per window); the demand model learns class speeds only from
		// confined windows (ThreadWindow::confined). The wake is not tied to the frame: a thread read at vsync has
		// always just woken.
		constexpr auto kWindowInterval = std::chrono::milliseconds(500);
		using Placement::kMaxClasses;

		// What a registered thread publishes about itself. Guarded by s_threads_mutex, which the
		// owner holds to register and unregister, so the spin counter is never read after its
		// thread is gone.
		struct ThreadSlot
		{
			u32 tid = 0;
			const std::atomic<u64>* spin = nullptr;
			const std::array<std::atomic<u64>, Threading::kSpinGroups>* group_spin = nullptr;
			u32 samples = 0;
			std::array<u32, kMaxClasses + 1> class_samples = {}; // last entry: a processor with no class
			std::array<u16, Placement::kMaxProcessors> cpu_samples = {};
		};
		std::mutex s_threads_mutex;
		std::array<ThreadSlot, kRoles> s_threads;

		// Forced masks, 0 = none. Written by the debug socket, read by every placement.
		std::array<std::atomic<u64>, kRoles> s_forced = {};
		// What the app's placement last asked for, so that clearing a forced mask can give it back.
		std::array<std::atomic<u64>, kRoles> s_app_mask = {};
		std::array<std::atomic<bool>, kRoles> s_app_placed = {};

		// Every thread other than the five, forced onto one mask; 0 = none, the plan's helper mask applies.
		std::atomic<u64> s_helpers_mask{0};

		std::atomic<bool> s_trace{false};

		// Moves on whenever this process sets a mask on one of the five, so the sampler reads every mask again at its
		// next window instead of waiting for the full one.
		std::atomic<u32> s_mask_generation{0};

		// Everything a window measured, kept as numbers; it becomes text only when a trace is on or the debug socket
		// asks for it, so a window with the trace off formats nothing and allocates nothing.
		struct ThreadDetail
		{
			u32 tid = 0;
			bool have_base = false;
			std::optional<double> cpu_ms;
			double spin_ms = 0;
			double work_ms = 0;
			std::optional<double> runq_ms;
			std::optional<u64> allowed;
			u64 forced = 0;
			bool put_back = false;
			int last_cpu = -1;
			bool confined = false;
			u32 samples = 0;
			std::array<u32, kMaxClasses + 1> class_samples = {};
		};
		struct WindowDetail
		{
			WindowRecord rec;
			double speed = 0;
			std::optional<u64> process_allowed;
			std::optional<u64> cpuset;
			std::string cpuset_file;
			u64 helpers = 0;
			bool helpers_forced = false;
			std::array<double, Threading::kSpinGroups> spin_by_group_ms = {};
			std::array<ThreadDetail, kRoles> threads = {};
		};

		std::mutex s_window_mutex;
		WindowDetail s_window; // s_window.rec.seq is 0 before the first window
		// The classes of every processor and each one's top capacity, set when the sampler starts.
		std::vector<Placement::ProcessorClass> s_record_classes;
		std::vector<u32> s_record_class_capacity;

		std::mutex s_sampler_mutex;
		std::condition_variable s_sampler_cv;
		bool s_sampler_stop = false;
		std::thread s_sampler;

		std::string Hex(u64 mask)
		{
			return fmt::format("\"0x{:x}\"", mask);
		}

		std::string OptHex(const std::optional<u64>& mask)
		{
			return mask ? Hex(*mask) : std::string("null");
		}

		std::string WaitsJson()
		{
			std::string waits;
			for (size_t g = 0; g < Placement::kWaitGroupCount; g++)
			{
				const Placement::WaitGroup group = static_cast<Placement::WaitGroup>(g);
				waits += fmt::format("{}\"{}\":\"{}\"", g ? "," : "", Placement::WaitGroupName(group),
					Placement::GetWaitPolicy(group) == Placement::Wait::Spin ? "spin" : "sleep");
			}
			return "{" + waits + "}";
		}

		std::string ErrorJson(std::string_view error)
		{
			return fmt::format("{{\"ok\":false,\"error\":\"{}\"}}", error);
		}

		u32 TidOf(Role role)
		{
			std::unique_lock lock(s_threads_mutex);
			return s_threads[static_cast<size_t>(role)].tid;
		}

		// The mask the app would have this thread on. 0 from the app, or a thread it never placed,
		// is every processor; the kernel drops the bits of processors that do not exist.
		u64 AppMask(Role role)
		{
			const size_t i = static_cast<size_t>(role);
			const u64 mask = s_app_placed[i].load(std::memory_order_relaxed) ? s_app_mask[i].load(std::memory_order_relaxed) : 0;
			return mask != 0 ? mask : ~u64(0);
		}

		std::array<u32, kRoles> HotTids()
		{
			std::array<u32, kRoles> hot = {};
			std::unique_lock lock(s_threads_mutex);
			for (size_t i = 0; i < kRoles; i++)
				hot[i] = s_threads[i].tid;
			return hot;
		}

		// --- forced masks on the five ---

		void ClearForced(Role role)
		{
			const size_t i = static_cast<size_t>(role);
			if (s_forced[i].exchange(0, std::memory_order_relaxed) == 0)
				return;
			s_mask_generation.fetch_add(1, std::memory_order_relaxed);
			if (const u32 tid = TidOf(role))
				Placement::SetAffinity(tid, AppMask(role));
		}

		// Puts forced masks back on threads something else moved. Returns a bit per role put back. A mask that reads as
		// part of the forced one is not moved: the kernel leaves out the processors core_ctl has paused, and setting it
		// again would change nothing (PlacementApplier.h, CheckPlan).
		u32 ReassertForced(const std::array<u32, kRoles>& tids)
		{
			u32 put_back = 0;
			for (size_t i = 0; i < kRoles; i++)
			{
				const u64 forced = s_forced[i].load(std::memory_order_relaxed);
				if (forced == 0 || tids[i] == 0)
					continue;
				const u64 now = Placement::GetAffinity(tids[i]);
				if ((now == 0 || (now & ~forced) != 0) && Placement::SetAffinity(tids[i], forced))
					put_back |= 1u << i;
			}
			return put_back;
		}

		// --- the sampler, which runs on Linux and Android only ---
		std::string FormatWindow(const WindowDetail& d, const std::vector<Placement::ProcessorClass>& classes,
			const std::vector<u32>& class_capacity)
		{
			const WindowRecord& rec = d.rec;
			const auto opt_ms = [](const std::optional<double>& v) { return v ? fmt::format("{:.3f}", *v) : std::string("null"); };
			const auto opt_share = [](const std::optional<double>& v) { return v ? fmt::format("{:.4f}", *v) : std::string("null"); };
			std::string threads;
			for (size_t i = 0; i < kRoles; i++)
			{
				if (!threads.empty())
					threads += ',';
				threads += fmt::format("\"{}\":", kRoleNames[i]);
				const ThreadDetail& t = d.threads[i];
				if (t.tid == 0)
				{
					threads += "null";
					continue;
				}
				std::string shares;
				const size_t nclasses = std::min(classes.size(), kMaxClasses);
				for (size_t c = 0; c < nclasses; c++)
				{
					if (c)
						shares += ',';
					shares += fmt::format("{:.3f}", t.samples ? static_cast<double>(t.class_samples[c]) / t.samples : 0.0);
				}
				threads += fmt::format(
					"{{\"tid\":{},\"cpu_ms\":{},\"spin_ms\":{},\"work_ms\":{},\"runq_ms\":{},"
					"\"allowed\":{},\"affinity\":{},\"forced\":{},\"put_back\":{},"
					"\"last_cpu\":{},\"confined\":{},\"samples\":{},\"class_share\":[{}],\"unclassed_samples\":{}}}",
					t.tid, t.have_base ? opt_ms(t.cpu_ms) : "null", t.have_base ? fmt::format("{:.3f}", t.spin_ms) : "null",
					t.have_base && t.cpu_ms ? fmt::format("{:.3f}", t.work_ms) : "null", t.have_base ? opt_ms(t.runq_ms) : "null",
					OptHex(t.allowed), OptHex(t.allowed), t.forced ? Hex(t.forced) : std::string("null"), t.put_back ? "true" : "false",
					t.last_cpu, t.confined ? "true" : "false", t.samples, shares, t.class_samples[kMaxClasses]);
			}

			std::string class_text;
			for (size_t c = 0; c < classes.size() && c < class_capacity.size(); c++)
			{
				if (c)
					class_text += ',';
				class_text += fmt::format("{{\"capacity\":{},\"cpus\":{}}}", class_capacity[c], Hex(classes[c].mask));
			}

			// Spin time of the five threads by wait group; the ungrouped sites (the EE's VU1 ring yield and its
			// waits on the IOP, the GS thread's Vulkan fence) are their own entry.
			std::string by_group;
			for (size_t g = 0; g < Threading::kSpinGroups; g++)
			{
				const char* name = g < Placement::kWaitGroupCount ? Placement::WaitGroupName(static_cast<Placement::WaitGroup>(g)) : "ungrouped";
				by_group += fmt::format("{}\"{}\":{:.3f}", g ? "," : "", name, d.spin_by_group_ms[g]);
			}

			// How late each group's sleeping waits ran again: in all, and the largest one. And how many of its waits a
			// spin caught, and how many slept.
			std::string overslept;
			std::string woke;
			for (size_t g = 0; g < Placement::kWaitGroupCount; g++)
			{
				const char* name = Placement::WaitGroupName(static_cast<Placement::WaitGroup>(g));
				overslept += fmt::format("{}\"{}\":[{:.3f},{:.3f}]", g ? "," : "", name, rec.overslept[g].total_ms, rec.overslept[g].largest_ms);
				woke += fmt::format("{}\"{}\":[{},{}]", g ? "," : "", name, rec.woke[g].caught, rec.woke[g].slept);
			}

			// The plan and the waits are the ones in effect when the record is written out.
			return fmt::format(
				"{{\"seq\":{},\"window_ms\":{:.1f},\"frames\":{},\"fps\":{:.2f},\"frame_ms_max\":{:.3f},"
				"\"speed\":{:.1f},\"gs_prims\":{},\"vu1_programs\":{},\"ee_cycles\":{},\"vu1_cycles\":{},\"iop_cycles\":{},\"sampler_cpu_ms\":{:.3f},\"sampler_cpu_ms_per_s\":{:.3f},\"sampler_wakes\":{},"
				"\"process_cpu_ms\":{:.3f},\"process_allowed\":{},\"cpuset\":{},\"cpuset_file\":\"{}\","
				"\"helpers\":{},\"helpers_forced\":{},\"plan\":\"{}\",\"waits\":{},\"spin_by_group_ms\":{{{}}},\"overslept_ms\":{{{}}},\"woke\":{{{}}},"
				"\"controller_late\":{},\"ee_wait\":{{\"gs\":{},\"vu1\":{},\"iop\":{}}},\"classes\":[{}],\"threads\":{{{}}}}}",
				rec.seq, rec.seconds * 1000.0, rec.frames, rec.seconds > 0 ? rec.frames / rec.seconds : 0.0, rec.frame_ms_max, d.speed,
				rec.gs_prims, rec.vu1_programs, rec.ee_cycles, rec.vu1_cycles, rec.iop_cycles, rec.sampler_cpu_ms, rec.seconds > 0 ? rec.sampler_cpu_ms / rec.seconds : 0.0, rec.sampler_wakes, rec.process_cpu_ms,
				OptHex(d.process_allowed), OptHex(d.cpuset), d.cpuset_file, Hex(d.helpers), d.helpers_forced ? "true" : "false",
				Placement::ActivePlanText(), WaitsJson(), by_group, overslept, woke, rec.controller_late, opt_share(rec.ee_wait_gs),
				opt_share(rec.ee_wait_vu1), opt_share(rec.ee_wait_iop), class_text, threads);
		}

#if defined(__linux__)

		struct Baseline
		{
			u32 tid = 0;
			u64 cpu_ns = 0;
			u64 wait_ns = 0;
			u64 spin_ns = 0;
			std::array<u64, Threading::kSpinGroups> group_spin_ns = {};
		};

		// Most of what a window costs is not the system calls themselves but running cold: one pass every half second
		// finds the code, the data and the kernel's per-thread structures out of cache, so each call costs several
		// microseconds on a little core. So a window makes as few as it can, and the ones that only catch rare events
		// run every kFullWindowEvery windows (2 s):
		//   every window   the wake (futex), the sampler's own and the process's CPU clocks, per registered thread one
		//                  pread of schedstat (or, where the kernel has none, one clock_gettime on the thread's CPU
		//                  clock), and the EE thread's mask (sched_getaffinity) as the sign that the masks moved: a class
		//                  gained or lost (MaskMoved), not a processor core_ctl paused, which an unconfined EE thread's
		//                  mask shows in most windows
		//   every 4 s      every other thread's mask and the process's, the cpuset bound (two preads), and the scan
		//                  for new helper threads (lseek and getdents64 of /proc/self/task, a sched_setaffinity each)
		// A window whose EE mask moved (Android resets every mask when it moves the app between cpusets), or after this
		// process set a mask, does the 4 s part at once. Where the cpuset file cannot be read (the RG 477V and RG 55G1
		// deny it), the bound comes from the affinity probe, and only in such a window: a move between cpusets moves
		// the masks, so a periodic window has nothing for the probe to find, and the file is not searched again (each
		// denied open was logged, and the full windows cost 1.2 to 1.7 ms on the RG 55G1's A55s against 0.16 to 0.22
		// for the others). Nothing is opened, allocated or formatted while the trace is off. A thread whose mask spans
		// classes costs one more pread a window, of its stat file.
		constexpr u32 kFullWindowEvery = 8;

		struct SamplerState
		{
			// The classes of every processor the system has, so a sample's class is the one a plan would name.
			std::vector<Placement::ProcessorClass> classes;
			Placement::CpusetReader cpuset;
			std::array<Placement::LastCpuReader, kRoles> last_cpu;
			std::array<Placement::SchedStatReader, kRoles> schedstat;
			std::array<Baseline, kRoles> base = {};
			// Per thread, from its mask at the last window: the one class it is confined to, or -1 when it spans
			// classes (or is not known yet) and is sampled.
			std::array<int, kRoles> confined = {-1, -1, -1, -1, -1};
			std::array<int, kRoles> last_seen_cpu = {-1, -1, -1, -1, -1};
			// Each thread's mask as last read, and the thread it was read for.
			std::array<std::optional<u64>, kRoles> allowed = {};
			std::array<u32, kRoles> allowed_tid = {};
			u32 windows = 0;
			u32 mask_generation = 0;
			u64 last_frame = 0;
			u64 self_cpu_ns = 0;
			u64 process_cpu_ns = 0;
			u64 ee_cycle = 0;
			u64 vu1_cycle = 0;
			u64 iop_cycle = 0;
			u64 gs_prims = 0;
			u64 vu1_programs = 0;
			u32 wakes = 0;
			u64 seq = 0;
			WindowDetail detail;
			std::chrono::steady_clock::time_point window_start;
		};

		int ClassOf(const std::vector<Placement::ProcessorClass>& classes, size_t cpu)
		{
			for (size_t c = 0; c < classes.size() && c < kMaxClasses && cpu < 64; c++)
			{
				if (classes[c].mask & (u64(1) << cpu))
					return static_cast<int>(c);
			}
			return static_cast<int>(kMaxClasses);
		}

		// The one class a mask lies inside, or -1.
		int ConfinedClass(const std::vector<Placement::ProcessorClass>& classes, u64 mask)
		{
			if (mask == 0)
				return -1;
			for (size_t c = 0; c < classes.size() && c < kMaxClasses; c++)
			{
				if ((mask & ~classes[c].mask) == 0)
					return static_cast<int>(c);
			}
			return -1;
		}

		// Reads the last processor of each thread that is not confined to one class.
		void TakeSample(SamplerState& st)
		{
			const std::array<u32, kRoles> tids = HotTids();
			std::array<int, kRoles> cpus;
			for (size_t i = 0; i < kRoles; i++)
				cpus[i] = (tids[i] != 0 && st.confined[i] < 0) ? st.last_cpu[i].Read(tids[i]) : -1;

			std::unique_lock lock(s_threads_mutex);
			for (size_t i = 0; i < kRoles; i++)
			{
				ThreadSlot& slot = s_threads[i];
				if (slot.tid == 0 || slot.tid != tids[i] || cpus[i] < 0)
					continue;
				const size_t cpu = static_cast<size_t>(cpus[i]);
				st.last_seen_cpu[i] = cpus[i];
				slot.samples++;
				slot.class_samples[ClassOf(st.classes, cpu)]++;
				if (cpu < Placement::kMaxProcessors)
					slot.cpu_samples[cpu]++;
			}
		}

		void CloseWindow(SamplerState& st)
		{
			const auto now = std::chrono::steady_clock::now();
			const double window_s = std::chrono::duration<double>(now - st.window_start).count();
			st.window_start = now;

			struct Snapshot
			{
				u32 tid;
				u64 spin_ns;
				std::array<u64, Threading::kSpinGroups> group_spin_ns;
				u32 samples;
				std::array<u32, kMaxClasses + 1> class_samples;
				std::array<u16, Placement::kMaxProcessors> cpu_samples;
			};
			std::array<Snapshot, kRoles> snap;
			{
				std::unique_lock lock(s_threads_mutex);
				for (size_t i = 0; i < kRoles; i++)
				{
					ThreadSlot& slot = s_threads[i];
					std::array<u64, Threading::kSpinGroups> groups = {};
					for (size_t g = 0; slot.group_spin && g < Threading::kSpinGroups; g++)
						groups[g] = (*slot.group_spin)[g].load(std::memory_order_relaxed);
					snap[i] = {slot.tid, slot.spin ? slot.spin->load(std::memory_order_relaxed) : 0, groups, slot.samples,
						slot.class_samples, slot.cpu_samples};
					slot.samples = 0;
					slot.class_samples = {};
					slot.cpu_samples = {};
				}
			}

			std::array<u32, kRoles> tids;
			for (size_t i = 0; i < kRoles; i++)
				tids[i] = snap[i].tid;
			const u32 put_back = ReassertForced(tids);
			std::array<std::optional<u64>, kRoles> allowed_now = {};

			const u64 frame = PerformanceMetrics::GetFrameNumber();
			const u64 frames = frame - st.last_frame;
			st.last_frame = frame;
			const float longest = PerformanceMetrics::TakeLongestFrameTime(PerformanceMetrics::LongestFrameReader::ThreadObserver);

			const auto ms = [](u64 ns) { return static_cast<double>(ns) / 1e6; };

			WindowDetail& d = st.detail;
			WindowRecord& rec = d.rec;
			rec = {};
			d.spin_by_group_ms = {};
			rec.seq = ++st.seq;
			rec.seconds = window_s;
			rec.frames = frames;
			rec.frame_ms_max = longest;
			rec.controller_late = s_controller_late.exchange(0, std::memory_order_relaxed);
			const auto share = [](const std::atomic<double>& v) {
				const double x = v.load(std::memory_order_relaxed);
				return x >= 0 ? std::optional<double>(x) : std::nullopt;
			};
			rec.ee_wait_gs = share(s_ee_wait[0]);
			rec.ee_wait_vu1 = share(s_ee_wait[1]);
			rec.ee_wait_iop = share(s_ee_wait[2]);
			rec.overslept = Placement::TakeOversleep(Placement::OversleepReader::Observer);
			rec.woke = Placement::TakeWaitCounts();
			d.speed = PerformanceMetrics::GetSpeed();
			{
				timespec ts = {};
				clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts);
				const u64 now_ns = static_cast<u64>(ts.tv_sec) * 1000000000ull + static_cast<u64>(ts.tv_nsec);
				rec.process_cpu_ms = st.process_cpu_ns ? ms(now_ns - st.process_cpu_ns) : 0.0;
				st.process_cpu_ns = now_ns;
			}
			{
				const u64 ee = __atomic_load_n(&cpuRegs.cycle, __ATOMIC_RELAXED);
				const u64 vu1 = __atomic_load_n(&g_vu1_cycles_run, __ATOMIC_RELAXED);
				const u64 iop = __atomic_load_n(&psxRegs.cycle, __ATOMIC_RELAXED);
				// A counter that went backwards was reset (a state load, a VM reset): no figure for this window.
				rec.ee_cycles = ee >= st.ee_cycle ? ee - st.ee_cycle : 0;
				rec.vu1_cycles = vu1 >= st.vu1_cycle ? vu1 - st.vu1_cycle : 0;
				rec.iop_cycles = iop >= st.iop_cycle ? iop - st.iop_cycle : 0;
				st.ee_cycle = ee;
				st.vu1_cycle = vu1;
				st.iop_cycle = iop;

				const u64 prims = g_perfmon.PrimsTotal();
				const u64 programs = __atomic_load_n(&g_vu1_programs, __ATOMIC_RELAXED);
				rec.gs_prims = prims >= st.gs_prims ? prims - st.gs_prims : 0;
				rec.vu1_programs = programs >= st.vu1_programs ? programs - st.vu1_programs : 0;
				st.gs_prims = prims;
				st.vu1_programs = programs;
			}

			// The full window: every mask, the bound and the helpers. Also at once when the EE's mask moved, and only then
			// with the bound's probe.
			const bool periodic = (st.windows++ % kFullWindowEvery) == 0;
			bool moved = false;
			const size_t ee = static_cast<size_t>(Role::EE);
			if (snap[ee].tid != 0)
			{
				const u64 mask = Placement::GetAffinity(snap[ee].tid);
				moved = st.allowed_tid[ee] != snap[ee].tid || !st.allowed[ee] || Placement::MaskMoved(*st.allowed[ee], mask, st.classes);
				st.allowed[ee] = mask ? std::optional<u64>(mask) : std::nullopt;
				st.allowed_tid[ee] = snap[ee].tid;
				allowed_now[ee] = st.allowed[ee];
			}
			if (const u32 gen = s_mask_generation.load(std::memory_order_relaxed); gen != st.mask_generation)
			{
				st.mask_generation = gen;
				moved = true;
			}
			const bool full = periodic || moved;

			for (size_t i = 0; i < kRoles; i++)
			{
				const Snapshot& s = snap[i];
				Baseline& base = st.base[i];
				Placement::ThreadWindow& tw = rec.threads[i];
				ThreadDetail& td = d.threads[i];
				td = {};
				if (s.tid == 0)
				{
					base = {};
					st.confined[i] = -1;
					st.last_seen_cpu[i] = -1;
					continue;
				}

				if ((full && i != ee) || st.allowed_tid[i] != s.tid)
				{
					const u64 affinity = Placement::GetAffinity(s.tid);
					st.allowed[i] = affinity ? std::optional<u64>(affinity) : std::nullopt;
					st.allowed_tid[i] = s.tid;
					allowed_now[i] = st.allowed[i];
				}
				const std::optional<u64> allowed = st.allowed[i];
				// schedstat gives the run time and the run-queue delay in one read; without it, the thread's CPU clock.
				const std::optional<Placement::SchedStat> sched = st.schedstat[i].Read(s.tid);
				const std::optional<u64> cpu_ns = sched ? std::optional<u64>(sched->run_ns) : Placement::ThreadCpuNs(s.tid);
				const std::optional<u64> wait_ns = sched ? std::optional<u64>(sched->wait_ns) : std::nullopt;

				// Where the thread ran this window. Confined to one class, it can only have run there: every processor
				// of its mask is credited with one sample, which gives that class all of the share and leaves which
				// processor inside it to the kernel. Otherwise the samples read during the window stand.
				td.samples = s.samples;
				td.class_samples = s.class_samples;
				tw.cpu_samples = s.cpu_samples;
				const int confined = allowed ? ConfinedClass(st.classes, *allowed) : -1;
				if (confined >= 0 && st.confined[i] >= 0)
				{
					tw.confined = true;
					td.samples = 0;
					td.class_samples = {};
					tw.cpu_samples = {};
					for (size_t cpu = 0; cpu < Placement::kMaxProcessors; cpu++)
					{
						if (*allowed & (u64(1) << cpu))
						{
							tw.cpu_samples[cpu] = 1;
							td.samples++;
						}
					}
					td.class_samples[static_cast<size_t>(confined)] = td.samples;
					td.confined = true;
				}
				st.confined[i] = confined;
				td.last_cpu = td.confined ? -1 : st.last_seen_cpu[i];

				// A thread new in this window has nothing to subtract from yet.
				td.tid = s.tid;
				td.have_base = (base.tid == s.tid);
				td.allowed = allowed;
				td.forced = s_forced[i].load(std::memory_order_relaxed);
				td.put_back = (put_back >> i) & 1;
				if (td.have_base)
				{
					const u64 spin_d = s.spin_ns - base.spin_ns;
					tw.present = true;
					tw.spin_ms = ms(spin_d);
					td.spin_ms = tw.spin_ms;
					for (size_t g = 0; g < Threading::kSpinGroups; g++)
					{
						tw.spin_by_group_ms[g] = ms(s.group_spin_ns[g] - base.group_spin_ns[g]);
						d.spin_by_group_ms[g] += tw.spin_by_group_ms[g];
					}
					if (cpu_ns)
					{
						const u64 cpu_d = *cpu_ns - base.cpu_ns;
						tw.cpu_ms = ms(cpu_d);
						td.cpu_ms = tw.cpu_ms;
						td.work_ms = ms(cpu_d > spin_d ? cpu_d - spin_d : 0);
					}
					if (wait_ns)
					{
						tw.runq_ms = ms(*wait_ns - base.wait_ns);
						td.runq_ms = tw.runq_ms;
					}
				}
				else
				{
					tw.cpu_samples = {};
				}
				base = {s.tid, cpu_ns.value_or(0), wait_ns.value_or(0), s.spin_ns, s.group_spin_ns};
			}

			// The process's own mask, from its first thread, and the widest set the kernel grants this process: Android
			// moves an app between cpusets as it comes and goes from the foreground. Between full windows the record
			// keeps the last values read.
			std::optional<u64> bound;
			if (full)
			{
				const u64 process_mask = Placement::GetAffinity(Placement::MainThreadId());
				d.process_allowed = process_mask ? std::optional<u64>(process_mask) : std::nullopt;
				bound = st.cpuset.Read();
				d.cpuset_file = bound ? st.cpuset.File() : std::string_view("probe");
			}
			// The placement plans again if the bound moved, and puts the plan back on a thread something moved. Masks
			// and a bound not read this window are not compared. Where the file gave nothing it probes for the bound.
			const std::optional<u64> used = Placement::OnWindow(bound, allowed_now, full, moved);
			if (used)
				d.cpuset = used; // a window that read no bound keeps the last
			d.helpers = Placement::HelperMask();
			d.helpers_forced = s_helpers_mask.load(std::memory_order_relaxed) != 0;

			// The sampler's own processor time over the window, everything above included. Read last.
			const u64 self_cpu = Placement::CallingThreadCpuNs();
			rec.sampler_cpu_ms = st.self_cpu_ns ? ms(self_cpu - st.self_cpu_ns) : 0.0;
			rec.sampler_wakes = st.wakes;
			st.self_cpu_ns = self_cpu;
			st.wakes = 0;

			if (s_trace.load(std::memory_order_relaxed))
				Console.WriteLn("Placement: %s", FormatWindow(d, st.classes, s_record_class_capacity).c_str());

			std::unique_lock lock(s_window_mutex);
			s_window = d;
		}

		void SamplerMain()
		{
			Threading::SetNameOfCurrentThread("Placement");
			Threading::ThreadHandle::GetForCallingThread().SetNicePriority(10);
			// Not on the processors of whichever emulation thread started it: the process's first
			// thread has the mask the system gave the app.
			SamplerState st;
			if (const u64 process_mask = Placement::GetAffinity(Placement::MainThreadId()))
				Placement::SetAffinity(Placement::CurrentThreadId(), process_mask);
			{
				const std::vector<u32> capacity = Placement::CapacitiesForVm();
				st.classes = Placement::DeriveClasses(Placement::MakeHostView(std::nullopt, capacity, Placement::ConfiguredProcessorCount()));
				std::vector<u32> class_capacity;
				for (const Placement::ProcessorClass& c : st.classes)
				{
					u32 top = 0;
					for (size_t cpu = 0; cpu < capacity.size() && cpu < 64; cpu++)
						top = (c.mask & (u64(1) << cpu)) ? std::max(top, capacity[cpu]) : top;
					class_capacity.push_back(top);
				}
				std::unique_lock lock(s_window_mutex);
				s_record_classes = st.classes;
				s_record_class_capacity = std::move(class_capacity);
			}
			st.cpuset.SetMounts(Placement::ReadCgroupMounts());
			st.detail.cpuset_file.reserve(256);
			st.last_frame = PerformanceMetrics::GetFrameNumber();
			PerformanceMetrics::TakeLongestFrameTime(PerformanceMetrics::LongestFrameReader::ThreadObserver);
			st.self_cpu_ns = Placement::CallingThreadCpuNs();
			st.window_start = std::chrono::steady_clock::now();

			auto next = st.window_start + kWindowInterval;
			std::unique_lock lock(s_sampler_mutex);
			for (;;)
			{
				if (s_sampler_cv.wait_until(lock, next, [] { return s_sampler_stop; }))
					break;
				lock.unlock();
				st.wakes++;
				TakeSample(st);
				CloseWindow(st);
				Placement::FlushRecordWrites(); // the CPU thread never waits on the record's file
				// A late wake-up does not shorten the next interval to catch up.
				next += kWindowInterval;
				const auto now = std::chrono::steady_clock::now();
				if (next < now)
					next = now + kWindowInterval;
				lock.lock();
			}
		}
#endif // __linux__

		std::optional<u64> ParseMask(std::string_view text)
		{
			if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
				text.remove_prefix(2);
			u64 mask = 0;
			const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), mask, 16);
			if (ec != std::errc() || ptr != text.data() + text.size() || text.empty())
				return std::nullopt;
			return mask;
		}

		std::optional<Role> ParseRole(std::string_view name)
		{
			for (size_t i = 0; i < kRoles; i++)
			{
				if (name == kRoleNames[i])
					return static_cast<Role>(i);
			}
			return std::nullopt;
		}

		std::vector<std::string_view> Words(std::string_view text)
		{
			std::vector<std::string_view> out;
			size_t pos = 0;
			while (pos < text.size())
			{
				while (pos < text.size() && (text[pos] == ' ' || text[pos] == '\t' || text[pos] == '\n'))
					pos++;
				const size_t start = pos;
				while (pos < text.size() && text[pos] != ' ' && text[pos] != '\t' && text[pos] != '\n')
					pos++;
				if (pos > start)
					out.push_back(text.substr(start, pos - start));
			}
			return out;
		}
	} // namespace

	const char* RoleName(Role role)
	{
		return kRoleNames[static_cast<size_t>(role)];
	}

	void RegisterCallingThread(Role role)
	{
		const size_t i = static_cast<size_t>(role);
		const u32 tid = Placement::CurrentThreadId();
		{
			std::unique_lock lock(s_threads_mutex);
			s_threads[i] = {};
			s_threads[i].tid = tid;
			s_threads[i].spin = Threading::GetSpinCounterOfCallingThread();
			s_threads[i].group_spin = Threading::GetGroupSpinCountersOfCallingThread();
		}
		// The thread inherited its creator's mask: it gets its own now, or before a plan the whole cpuset.
		const u64 forced = s_forced[i].load(std::memory_order_relaxed);
		Placement::SetAffinity(tid, forced != 0 ? forced : AppMask(role));
		// The IOP and GS back threads come and go with settings and renderers: the plan changes with them.
		if (role == Role::IOP || role == Role::GSBack)
			Placement::Replan();
	}

	void UnregisterCallingThread(Role role)
	{
		{
			// Only the thread that holds the slot clears it.
			std::unique_lock lock(s_threads_mutex);
			ThreadSlot& slot = s_threads[static_cast<size_t>(role)];
			if (slot.tid != Placement::CurrentThreadId())
				return;
			slot = {};
		}
		if (role == Role::IOP || role == Role::GSBack)
			Placement::Replan();
	}

	void Start()
	{
#if defined(__linux__)
		if (s_sampler.joinable())
			return;
		{
			std::unique_lock lock(s_sampler_mutex);
			s_sampler_stop = false;
		}
		{
			std::unique_lock lock(s_window_mutex);
			s_window = {};
		}
		Placement::TakeOversleep(Placement::OversleepReader::Observer); // the first window counts from here
		Placement::TakeWaitCounts();
		NoteEeWaits(std::nullopt, std::nullopt, std::nullopt); // none from the last VM
		s_sampler = std::thread(SamplerMain);
#endif
	}

	void Stop()
	{
		if (s_sampler.joinable())
		{
			{
				std::unique_lock lock(s_sampler_mutex);
				s_sampler_stop = true;
			}
			s_sampler_cv.notify_all();
			s_sampler.join();
		}
		Placement::FlushRecordWrites(); // what the VM's last windows queued
		for (size_t i = 0; i < kRoles; i++)
			ClearForced(static_cast<Role>(i));
		// The next VM's plan names the masks again: a thread that registers before it gets the whole cpuset.
		for (size_t i = 0; i < kRoles; i++)
		{
			s_app_placed[i].store(false, std::memory_order_relaxed);
			s_app_mask[i].store(0, std::memory_order_relaxed);
		}
		s_helpers_mask.store(0, std::memory_order_relaxed);
		s_trace.store(false, std::memory_order_relaxed);
		Placement::ResetWaitPolicy();
	}

	void NoteControllerLate()
	{
		s_controller_late.fetch_add(1, std::memory_order_relaxed);
	}

	void NoteEeWaits(std::optional<double> gs, std::optional<double> vu1, std::optional<double> iop)
	{
		s_ee_wait[0].store(gs.value_or(-1.0), std::memory_order_relaxed);
		s_ee_wait[1].store(vu1.value_or(-1.0), std::memory_order_relaxed);
		s_ee_wait[2].store(iop.value_or(-1.0), std::memory_order_relaxed);
	}

	bool LatestWindow(WindowRecord* out)
	{
		std::unique_lock lock(s_window_mutex);
		if (s_window.rec.seq == 0)
			return false;
		*out = s_window.rec;
		return true;
	}

	std::optional<u64> SetThreadMask(Role role, u64 mask)
	{
		const size_t i = static_cast<size_t>(role);
		s_app_mask[i].store(mask, std::memory_order_relaxed);
		s_app_placed[i].store(true, std::memory_order_relaxed);
		s_mask_generation.fetch_add(1, std::memory_order_relaxed);
		const u32 tid = TidOf(role);
		if (tid == 0)
			return std::nullopt;
		const u64 forced = s_forced[i].load(std::memory_order_relaxed);
		Placement::SetAffinity(tid, forced != 0 ? forced : mask);
		// Read as the sampler reads it, so the two compare like with like.
		const u64 granted = Placement::GetAffinity(tid);
		return granted ? std::optional<u64>(granted) : std::nullopt;
	}

	std::array<u32, kRoles> RegisteredThreads()
	{
		return HotTids();
	}

	bool IsRegistered(Role role)
	{
		return TidOf(role) != 0;
	}

	std::optional<u64> ForcedMask(Role role)
	{
		const u64 forced = s_forced[static_cast<size_t>(role)].load(std::memory_order_relaxed);
		return forced ? std::optional<u64>(forced) : std::nullopt;
	}

	u64 ForcedHelperMask()
	{
		return s_helpers_mask.load(std::memory_order_relaxed);
	}

	void ForceMask(Role role, u64 mask)
	{
		s_forced[static_cast<size_t>(role)].store(mask, std::memory_order_relaxed);
		s_mask_generation.fetch_add(1, std::memory_order_relaxed);
		if (const u32 tid = TidOf(role))
			Placement::SetAffinity(tid, mask);
	}

	std::string HandleCommand(std::string_view command)
	{
		const std::vector<std::string_view> w = Words(command);
		if (w.empty())
			return ErrorJson("empty command");

		if (w[0] == "trace" && w.size() == 2 && (w[1] == "on" || w[1] == "off"))
		{
			s_trace.store(w[1] == "on", std::memory_order_relaxed);
			return fmt::format("{{\"ok\":true,\"trace\":{}}}", w[1] == "on" ? "true" : "false");
		}

		if (w[0] == "window" && w.size() == 1)
		{
			WindowDetail d;
			std::vector<Placement::ProcessorClass> classes;
			std::vector<u32> capacity;
			{
				std::unique_lock lock(s_window_mutex);
				if (s_window.rec.seq == 0)
					return ErrorJson("no window yet");
				d = s_window;
				classes = s_record_classes;
				capacity = s_record_class_capacity;
			}
			return fmt::format("{{\"ok\":true,\"window\":{}}}", FormatWindow(d, classes, capacity));
		}

		if (w[0] == "mask" && w.size() == 3)
		{
			const std::optional<Role> role = ParseRole(w[1]);
			const std::optional<u64> mask = ParseMask(w[2]);
			if (!role)
				return ErrorJson("unknown thread: ee, gs, gsback, vu1 or iop");
			if (!mask || *mask == 0)
				return ErrorJson("bad mask");
			s_forced[static_cast<size_t>(*role)].store(*mask, std::memory_order_relaxed);
			s_mask_generation.fetch_add(1, std::memory_order_relaxed);
			const u32 tid = TidOf(*role);
			const bool applied = tid != 0 && Placement::SetAffinity(tid, *mask);
			return fmt::format("{{\"ok\":true,\"thread\":\"{}\",\"tid\":{},\"mask\":{},\"applied\":{},\"readback\":{}}}",
				RoleName(*role), tid, Hex(*mask), applied ? "true" : "false",
				tid ? Hex(Placement::GetAffinity(tid)) : std::string("null"));
		}

		if (w[0] == "helpers" && w.size() == 2)
		{
			const std::optional<u64> mask = ParseMask(w[1]);
			if (!mask || *mask == 0)
				return ErrorJson("bad mask");
			s_helpers_mask.store(*mask, std::memory_order_relaxed);
			Placement::PlaceHelpers();
			return fmt::format("{{\"ok\":true,\"helpers\":{}}}", Hex(*mask));
		}

		if (w[0] == "clear" && w.size() <= 2)
		{
			if (w.size() == 1 || w[1] == "helpers")
			{
				s_helpers_mask.store(0, std::memory_order_relaxed);
				Placement::PlaceHelpers();
			}
			if (w.size() == 1 || w[1] == "waits")
			{
				for (size_t g = 0; g < Placement::kWaitGroupCount; g++)
					Placement::ForceWaitPolicy(static_cast<Placement::WaitGroup>(g), std::nullopt);
			}
			if (w.size() == 1)
			{
				for (size_t i = 0; i < kRoles; i++)
					ClearForced(static_cast<Role>(i));
			}
			else if (w[1] != "helpers" && w[1] != "waits")
			{
				const std::optional<Role> role = ParseRole(w[1]);
				if (const std::optional<Placement::WaitGroup> group = Placement::ParseWaitGroup(w[1]); !role && group)
					Placement::ForceWaitPolicy(*group, std::nullopt);
				else if (!role)
					return ErrorJson("unknown: ee, gs, gsback, vu1, iop, helpers, waits or a wait group");
				else
					ClearForced(*role);
			}
			return "{\"ok\":true}";
		}

		if (w[0] == "wait" && w.size() == 3 && (w[2] == "spin" || w[2] == "sleep"))
		{
			const Placement::Wait wait = w[2] == "spin" ? Placement::Wait::Spin : Placement::Wait::Sleep;
			if (w[1] == "all")
			{
				for (size_t g = 0; g < Placement::kWaitGroupCount; g++)
					Placement::ForceWaitPolicy(static_cast<Placement::WaitGroup>(g), wait);
			}
			else if (const std::optional<Placement::WaitGroup> group = Placement::ParseWaitGroup(w[1]))
				Placement::ForceWaitPolicy(*group, wait);
			else
				return ErrorJson("unknown wait group: eeongs, gsforwork, vu1forwork, gsback, limiter, iopforwork or all");
			return fmt::format("{{\"ok\":true,\"waits\":{}}}", WaitsJson());
		}

		if (w[0] == "controller" && w.size() <= 2)
		{
			if (w.size() == 2 && w[1] != "hold" && w[1] != "run")
				return ErrorJson("controller [hold|run]");
			if (w.size() == 2)
				Placement::SetDebugHold(w[1] == "hold");
			return fmt::format("{{\"ok\":true,\"controller\":{}}}", Placement::DescribeControllerJson());
		}

		return ErrorJson("commands: trace on|off, window, mask <thread> <hex>, helpers <hex>, clear [<thread>|helpers], "
						 "wait <group|all> spin|sleep, controller [hold|run]");
	}
} // namespace ThreadObserver

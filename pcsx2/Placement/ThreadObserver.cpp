// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Placement/ThreadObserver.h"
#include "Placement/HostView.h"
#include "Placement/PlacementApplier.h"
#include "Placement/WaitPolicy.h"

#include "PerformanceMetrics.h"
#include "Placement/PlacementRuntime.h"
#include "R3000A.h"
#include "R5900.h"
#include "VU.h"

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

		// A sample every 20 ms, a window every 25 samples. The samples are not tied to the frame: a
		// thread read at vsync has always just woken.
		constexpr auto kSampleInterval = std::chrono::milliseconds(20);
		constexpr u32 kSamplesPerWindow = 25;
		constexpr size_t kMaxClasses = 8;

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

		std::mutex s_window_mutex;
		std::string s_window; // the latest record, empty before the first
		WindowRecord s_window_record;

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
			if (const u32 tid = TidOf(role))
				Placement::SetAffinity(tid, AppMask(role));
		}

		// Puts forced masks back on threads something else moved. Returns a bit per role put back.
		u32 ReassertForced(const std::array<u32, kRoles>& tids)
		{
			u32 put_back = 0;
			for (size_t i = 0; i < kRoles; i++)
			{
				const u64 forced = s_forced[i].load(std::memory_order_relaxed);
				if (forced == 0 || tids[i] == 0)
					continue;
				if (Placement::GetAffinity(tids[i]) != forced && Placement::SetAffinity(tids[i], forced))
					put_back |= 1u << i;
			}
			return put_back;
		}

		// --- the sampler, which runs on Linux and Android only ---
#if defined(__linux__)

		struct Baseline
		{
			u32 tid = 0;
			u64 cpu_ns = 0;
			u64 wait_ns = 0;
			u64 spin_ns = 0;
			std::array<u64, Threading::kSpinGroups> group_spin_ns = {};
		};

		struct SamplerState
		{
			// The planner's classes of every processor the system has, so a sample's class is the one a plan
			// would name, and each class's top capacity for the record.
			std::vector<Placement::ProcessorClass> classes;
			std::vector<u32> class_capacity;
			Placement::CgroupMounts cgroup_mounts;
			std::array<Placement::LastCpuReader, kRoles> last_cpu;
			std::array<Placement::ThreadReader, kRoles> readers;
			Placement::ThreadReader self_reader;
			Placement::ThreadReader main_reader;
			std::array<Baseline, kRoles> base = {};
			u64 last_frame = 0;
			u64 self_cpu_ns = 0;
			u64 process_cpu_ns = 0;
			u64 ee_cycle = 0;
			u64 vu1_cycle = 0;
			u64 iop_cycle = 0;
			u32 self_tid = 0;
			u64 seq = 0;
			std::chrono::steady_clock::time_point window_start;
		};

		void TakeSample(SamplerState& st)
		{
			const std::array<u32, kRoles> tids = HotTids();
			std::array<int, kRoles> cpus;
			for (size_t i = 0; i < kRoles; i++)
				cpus[i] = st.last_cpu[i].Read(tids[i]);

			std::unique_lock lock(s_threads_mutex);
			for (size_t i = 0; i < kRoles; i++)
			{
				ThreadSlot& slot = s_threads[i];
				if (slot.tid == 0 || slot.tid != tids[i] || cpus[i] < 0)
					continue;
				const size_t cpu = static_cast<size_t>(cpus[i]);
				size_t cls = kMaxClasses;
				for (size_t c = 0; c < st.classes.size() && c < kMaxClasses && cpu < 64; c++)
				{
					if (st.classes[c].mask & (u64(1) << cpu))
						cls = c;
				}
				slot.samples++;
				slot.class_samples[cls]++;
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
			const float longest = PerformanceMetrics::TakeLongestFrameTime();

			const Placement::ThreadView self = st.self_reader.Read(st.self_tid);
			const u64 self_cpu = self.sched ? self.sched->run_ns : (self.stat ? Placement::TaskStatCpuNs(*self.stat) : 0);
			const double self_ms = static_cast<double>(self_cpu - st.self_cpu_ns) / 1e6;
			st.self_cpu_ns = self_cpu;

			const auto ms = [](u64 ns) { return static_cast<double>(ns) / 1e6; };

			WindowRecord rec;
			std::array<double, Threading::kSpinGroups> rec_group_ms = {};
			rec.seq = st.seq + 1;
			rec.seconds = window_s;
			rec.frames = frames;
			rec.frame_ms_max = longest;
			{
				timespec ts = {};
				clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts);
				const u64 now_ns = static_cast<u64>(ts.tv_sec) * 1000000000ull + static_cast<u64>(ts.tv_nsec);
				rec.process_cpu_ms = st.process_cpu_ns ? ms(now_ns - st.process_cpu_ns) : 0.0;
				st.process_cpu_ns = now_ns;
			}
			{
				const u64 ee = __atomic_load_n(&cpuRegs.cycle, __ATOMIC_RELAXED);
				const u64 vu1 = __atomic_load_n(&VU1.cycle, __ATOMIC_RELAXED);
				const u64 iop = __atomic_load_n(&psxRegs.cycle, __ATOMIC_RELAXED);
				// A counter that went backwards was reset (a state load, a VM reset): no figure for this window.
				rec.ee_cycles = ee >= st.ee_cycle ? ee - st.ee_cycle : 0;
				rec.vu1_cycles = vu1 >= st.vu1_cycle ? vu1 - st.vu1_cycle : 0;
				rec.iop_cycles = iop >= st.iop_cycle ? iop - st.iop_cycle : 0;
				st.ee_cycle = ee;
				st.vu1_cycle = vu1;
				st.iop_cycle = iop;
			}

			std::string threads;
			for (size_t i = 0; i < kRoles; i++)
			{
				if (!threads.empty())
					threads += ',';
				threads += fmt::format("\"{}\":", kRoleNames[i]);
				const Snapshot& s = snap[i];
				Baseline& base = st.base[i];
				Placement::ThreadWindow& tw = rec.threads[i];
				if (s.tid == 0)
				{
					base = {};
					threads += "null";
					continue;
				}

				const Placement::ThreadView v = st.readers[i].Read(s.tid);
				allowed_now[i] = v.allowed;
				const std::optional<u64> cpu_ns = v.sched ? std::optional<u64>(v.sched->run_ns) :
				                                  v.stat  ? std::optional<u64>(Placement::TaskStatCpuNs(*v.stat)) :
				                                            std::nullopt;
				const std::optional<u64> wait_ns = v.sched ? std::optional<u64>(v.sched->wait_ns) : std::nullopt;

				// A thread new in this window has nothing to subtract from yet.
				const bool have_base = (base.tid == s.tid);
				std::string cpu = "null", spin = "null", work = "null", runq = "null";
				if (have_base)
				{
					const u64 spin_d = s.spin_ns - base.spin_ns;
					spin = fmt::format("{:.3f}", ms(spin_d));
					tw.present = true;
					tw.spin_ms = ms(spin_d);
					for (size_t g = 0; g < Threading::kSpinGroups; g++)
					{
						tw.spin_by_group_ms[g] = ms(s.group_spin_ns[g] - base.group_spin_ns[g]);
						rec_group_ms[g] += tw.spin_by_group_ms[g];
					}
					tw.cpu_samples = s.cpu_samples;
					if (cpu_ns)
					{
						const u64 cpu_d = *cpu_ns - base.cpu_ns;
						tw.cpu_ms = ms(cpu_d);
						cpu = fmt::format("{:.3f}", ms(cpu_d));
						work = fmt::format("{:.3f}", ms(cpu_d > spin_d ? cpu_d - spin_d : 0));
					}
					if (wait_ns)
					{
						runq = fmt::format("{:.3f}", ms(*wait_ns - base.wait_ns));
						tw.runq_ms = ms(*wait_ns - base.wait_ns);
					}
				}
				base = {s.tid, cpu_ns.value_or(0), wait_ns.value_or(0), s.spin_ns, s.group_spin_ns};

				std::string shares;
				const size_t nclasses = std::min(st.classes.size(), kMaxClasses);
				for (size_t c = 0; c < nclasses; c++)
				{
					if (c)
						shares += ',';
					shares += fmt::format("{:.3f}", s.samples ? static_cast<double>(s.class_samples[c]) / s.samples : 0.0);
				}
				const u64 forced = s_forced[i].load(std::memory_order_relaxed);
				threads += fmt::format(
					"{{\"tid\":{},\"cpu_ms\":{},\"spin_ms\":{},\"work_ms\":{},\"runq_ms\":{},"
					"\"allowed\":{},\"affinity\":{},\"forced\":{},\"put_back\":{},"
					"\"last_cpu\":{},\"samples\":{},\"class_share\":[{}],\"unclassed_samples\":{}}}",
					s.tid, cpu, spin, work, runq, OptHex(v.allowed), OptHex(v.affinity),
					forced ? Hex(forced) : std::string("null"), (put_back >> i) & 1 ? "true" : "false",
					v.stat ? v.stat->last_cpu : -1, s.samples, shares, s.class_samples[kMaxClasses]);
			}

			std::string classes;
			for (size_t c = 0; c < st.classes.size(); c++)
			{
				if (c)
					classes += ',';
				classes += fmt::format("{{\"capacity\":{},\"cpus\":{}}}", st.class_capacity[c], Hex(st.classes[c].mask));
			}

			// The process's own mask, from its first thread.
			const std::optional<u64> process_allowed = st.main_reader.Read(Placement::MainThreadId()).allowed;
			// The widest set the kernel grants this process. Read each window: Android moves an app between
			// cpusets as it comes and goes from the foreground.
			const Placement::CpusetBound cpuset = Placement::ReadCpusetBound(st.cgroup_mounts);
			// The placement plans again if the bound moved, and puts the plan back on a thread something moved.
			Placement::OnWindow(cpuset.cpus, allowed_now);
			const u64 helpers = Placement::HelperMask();

			// Spin time of the five threads by wait group; the ungrouped sites (the EE's VU1 ring yield, the GS
			// thread's Vulkan fence, the IOP's waits) are their own entry.
			std::string by_group;
			for (size_t g = 0; g < Threading::kSpinGroups; g++)
			{
				const char* name = g < Placement::kWaitGroupCount ? Placement::WaitGroupName(static_cast<Placement::WaitGroup>(g)) : "ungrouped";
				by_group += fmt::format("{}\"{}\":{:.3f}", g ? "," : "", name, rec_group_ms[g]);
			}

			std::string record = fmt::format(
				"{{\"seq\":{},\"window_ms\":{:.1f},\"frames\":{},\"fps\":{:.2f},\"frame_ms_max\":{:.3f},"
				"\"speed\":{:.1f},\"sampler_cpu_ms\":{:.3f},\"process_allowed\":{},\"cpuset\":{},\"cpuset_file\":\"{}\","
				"\"helpers\":{},\"helpers_forced\":{},\"plan\":\"{}\",\"waits\":{},\"spin_by_group_ms\":{{{}}},"
				"\"classes\":[{}],\"threads\":{{{}}}}}",
				++st.seq, window_s * 1000.0, frames, window_s > 0 ? frames / window_s : 0.0, longest,
				PerformanceMetrics::GetSpeed(), self_ms, OptHex(process_allowed), OptHex(cpuset.cpus), cpuset.file, Hex(helpers),
				s_helpers_mask.load(std::memory_order_relaxed) ? "true" : "false", Placement::ActivePlanText(), WaitsJson(), by_group, classes, threads);

			if (s_trace.load(std::memory_order_relaxed))
				Console.WriteLn("Placement: %s", record.c_str());

			std::unique_lock lock(s_window_mutex);
			s_window = std::move(record);
			s_window_record = rec;
		}

		void SamplerMain()
		{
			Threading::SetNameOfCurrentThread("Placement");
			Threading::ThreadHandle::GetForCallingThread().SetNicePriority(10);
			// Not on the processors of whichever emulation thread started it: the process's first
			// thread has the mask the system gave the app.
			SamplerState st;
			st.self_tid = Placement::CurrentThreadId();
			if (const u64 process_mask = Placement::GetAffinity(Placement::MainThreadId()))
				Placement::SetAffinity(st.self_tid, process_mask);
			{
				const std::vector<u32> capacity = Placement::ReadCpuCapacities();
				st.classes = Placement::DeriveClasses(Placement::MakeHostView(std::nullopt, capacity, Placement::ConfiguredProcessorCount()));
				for (const Placement::ProcessorClass& c : st.classes)
				{
					u32 top = 0;
					for (size_t cpu = 0; cpu < capacity.size() && cpu < 64; cpu++)
						top = (c.mask & (u64(1) << cpu)) ? std::max(top, capacity[cpu]) : top;
					st.class_capacity.push_back(top);
				}
			}
			st.cgroup_mounts = Placement::ReadCgroupMounts();
			st.last_frame = PerformanceMetrics::GetFrameNumber();
			PerformanceMetrics::TakeLongestFrameTime();
			st.window_start = std::chrono::steady_clock::now();

			auto next = st.window_start + kSampleInterval;
			u32 tick = 0;
			std::unique_lock lock(s_sampler_mutex);
			for (;;)
			{
				if (s_sampler_cv.wait_until(lock, next, [] { return s_sampler_stop; }))
					break;
				lock.unlock();
				TakeSample(st);
				if (++tick == kSamplesPerWindow)
				{
					tick = 0;
					CloseWindow(st);
				}
				// A late wake-up does not shorten the next interval to catch up.
				next += kSampleInterval;
				const auto now = std::chrono::steady_clock::now();
				if (next < now)
					next = now + kSampleInterval;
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
		// The thread inherited its creator's mask; it gets its own now if the placement has named one.
		if (const u64 forced = s_forced[i].load(std::memory_order_relaxed); forced != 0)
			Placement::SetAffinity(tid, forced);
		else if (s_app_placed[i].load(std::memory_order_relaxed))
			Placement::SetAffinity(tid, AppMask(role));
		// The IOP and GS back threads come and go with settings and renderers: the plan changes with them.
		if (role == Role::IOP || role == Role::GSBack)
			Placement::Replan();
	}

	void UnregisterCallingThread(Role role)
	{
		{
			std::unique_lock lock(s_threads_mutex);
			s_threads[static_cast<size_t>(role)] = {};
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
			s_window.clear();
			s_window_record = {};
		}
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
		for (size_t i = 0; i < kRoles; i++)
			ClearForced(static_cast<Role>(i));
		s_helpers_mask.store(0, std::memory_order_relaxed);
		s_trace.store(false, std::memory_order_relaxed);
		Placement::ResetWaitPolicy();
	}

	bool LatestWindow(WindowRecord* out)
	{
		std::unique_lock lock(s_window_mutex);
		if (s_window_record.seq == 0)
			return false;
		*out = s_window_record;
		return true;
	}

	std::optional<u64> SetThreadMask(Role role, u64 mask)
	{
		const size_t i = static_cast<size_t>(role);
		s_app_mask[i].store(mask, std::memory_order_relaxed);
		s_app_placed[i].store(true, std::memory_order_relaxed);
		const u32 tid = TidOf(role);
		if (tid == 0)
			return std::nullopt;
		const u64 forced = s_forced[i].load(std::memory_order_relaxed);
		Placement::SetAffinity(tid, forced != 0 ? forced : mask);
		// Read as the sampler reads it, so the two compare like with like.
		return Placement::ReadCpusAllowed(tid);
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
			std::unique_lock lock(s_window_mutex);
			if (s_window.empty())
				return ErrorJson("no window yet");
			return fmt::format("{{\"ok\":true,\"window\":{}}}", s_window);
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
				return ErrorJson("unknown wait group: eeongs, gsforwork, vu1forwork, gsback, limiter or all");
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

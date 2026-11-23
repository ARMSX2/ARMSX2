// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The host view's parsers, over /proc and /sys contents captured from real hosts.

#include <gtest/gtest.h>

#include "Placement/HostView.h"
#include "Placement/PlacementStore.h"

#include "fmt/format.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <atomic>
#include <chrono>
#include <thread>

namespace
{
	// The tail of /proc/self/status on the M2 (Fedora Asahi, 6.19), tabs as the kernel writes them.
	constexpr const char* kStatusM2 =
		"Name:\tcat\n"
		"Umask:\t0022\n"
		"State:\tR (running)\n"
		"Threads:\t1\n"
		"Speculation_Store_Bypass:\tthread vulnerable\n"
		"SpeculationIndirectBranch:\tunknown\n"
		"Cpus_allowed:\tfff\n"
		"Cpus_allowed_list:\t0-11\n"
		"Mems_allowed:\t00000000,00000000,00000000,00000000,00000000,00000000,00000000,00000000,"
		"00000000,00000000,00000000,00000000,00000000,00000000,00000000,00000001\n"
		"Mems_allowed_list:\t0\n"
		"voluntary_ctxt_switches:\t1\n"
		"nonvoluntary_ctxt_switches:\t0\n";

	// An Android kernel built with NR_CPUS above 32 prints the mask in comma-separated groups. A
	// foreground app on the Retroid Duo is allowed cpu3-7.
	constexpr const char* kStatusGroups =
		"Name:\tCPU Thread\n"
		"Cpus_allowed:\t00000000,000000f8\n"
		"Cpus_allowed_list:\t3-7\n";

	// /proc/self/task/<tid>/stat of a thread whose name has a space, as "GS Back" does.
	constexpr const char* kStatGsBack =
		"174781 (GS Back) S 174776 174781 174776 0 -1 4194304 91 0 0 0 1234 56 0 0 20 0 1 0 38735752 "
		"236109824 98 18446744073709551615 187653765267456 187653765295780 281474381380736 0 0 0 0 0 0 0 "
		"0 0 17 6 0 0 0 0 0 187653765397000 187653765398728 187653966675968 281474381392790 "
		"281474381392817 281474381392817 281474381397995 0\n";
} // namespace

TEST(PlacementHostView, HexMaskSingleGroup)
{
	EXPECT_EQ(Placement::ParseHexCpuMask("fff"), 0xfffu);
	EXPECT_EQ(Placement::ParseHexCpuMask("  f8\n"), 0xf8u);
}

TEST(PlacementHostView, HexMaskGroupsMostSignificantFirst)
{
	EXPECT_EQ(Placement::ParseHexCpuMask("00000000,000000f8"), 0xf8u);
	EXPECT_EQ(Placement::ParseHexCpuMask("00000001,00000003"), 0x100000003ull);
	// Processors 64 and up are dropped, the lower 64 kept.
	EXPECT_EQ(Placement::ParseHexCpuMask("ffffffff,00000001,00000002"), 0x100000002ull);
}

TEST(PlacementHostView, HexMaskRejectsGarbage)
{
	EXPECT_FALSE(Placement::ParseHexCpuMask(""));
	EXPECT_FALSE(Placement::ParseHexCpuMask("xyz"));
	EXPECT_FALSE(Placement::ParseHexCpuMask("ff,"));
	EXPECT_FALSE(Placement::ParseHexCpuMask("123456789"));
}

TEST(PlacementHostView, CpusAllowedFromStatus)
{
	EXPECT_EQ(Placement::ParseCpusAllowed(kStatusM2), 0xfffu);
	EXPECT_EQ(Placement::ParseCpusAllowed(kStatusGroups), 0xf8u);
}

TEST(PlacementHostView, CpusAllowedIsNotTheListLine)
{
	EXPECT_FALSE(Placement::ParseCpusAllowed("Cpus_allowed_list:\t0-11\n"));
	EXPECT_FALSE(Placement::ParseCpusAllowed(""));
	// Last line without a newline.
	EXPECT_EQ(Placement::ParseCpusAllowed("Name:\tx\nCpus_allowed:\t3"), 0x3u);
}

TEST(PlacementHostView, SchedStat)
{
	// /proc/thread-self/schedstat on the M2.
	const auto s = Placement::ParseSchedStat("108541 43541 1\n");
	ASSERT_TRUE(s);
	EXPECT_EQ(s->run_ns, 108541u);
	EXPECT_EQ(s->wait_ns, 43541u);
	EXPECT_EQ(s->timeslices, 1u);

	EXPECT_FALSE(Placement::ParseSchedStat(""));
	EXPECT_FALSE(Placement::ParseSchedStat("12 34\n"));
	EXPECT_FALSE(Placement::ParseSchedStat("12 x 3\n"));
}

TEST(PlacementHostView, TaskStatFieldsAfterACommWithSpaces)
{
	const auto s = Placement::ParseTaskStat(kStatGsBack);
	ASSERT_TRUE(s);
	EXPECT_EQ(s->utime_ticks, 1234u);
	EXPECT_EQ(s->stime_ticks, 56u);
	EXPECT_EQ(s->last_cpu, 6);
}

TEST(PlacementHostView, TaskStatCommWithParentheses)
{
	// A name may hold ')' itself; the fields start after the last one.
	const std::string stat = std::string("1 (a) (b)) ") + (std::string(kStatGsBack).substr(std::string(kStatGsBack).find(')') + 2));
	const auto s = Placement::ParseTaskStat(stat);
	ASSERT_TRUE(s);
	EXPECT_EQ(s->last_cpu, 6);
}

TEST(PlacementHostView, TaskStatTooShort)
{
	EXPECT_FALSE(Placement::ParseTaskStat("1 (x) S 0 0 0"));
	EXPECT_FALSE(Placement::ParseTaskStat("no parenthesis"));
}

TEST(PlacementHostView, HostViewIsTheCpusetWithCapacities)
{
	// Snapdragon 865: four A55, three A77, one prime A77. A foreground cpuset of cpu4-7 leaves the planner the
	// four big cores, and the classes it derives from them are the prime with the three others.
	const std::vector<u32> cap = {178, 178, 178, 178, 869, 869, 869, 1024};
	const Placement::HostView host = Placement::MakeHostView(u64{0xf0}, cap, 8);
	ASSERT_EQ(host.processors.size(), 4u);
	EXPECT_EQ(host.processors[0].id, 4u);
	EXPECT_EQ(host.processors[0].capacity, 869u);
	EXPECT_EQ(host.processors[3].capacity, 1024u);
	const std::vector<Placement::ProcessorClass> classes = Placement::DeriveClasses(host);
	ASSERT_EQ(classes.size(), 1u);
	EXPECT_EQ(classes[0].mask, 0xf0u);
}

TEST(PlacementHostView, HostViewWithoutABoundIsEveryProcessor)
{
	const std::vector<u32> cap = {561, 561, 561, 561, 1024, 1024, 1024, 1024, 1024, 1024, 1024, 1024};
	const Placement::HostView host = Placement::MakeHostView(std::nullopt, cap, 12);
	ASSERT_EQ(host.processors.size(), 12u);
	const std::vector<Placement::ProcessorClass> classes = Placement::DeriveClasses(host);
	ASSERT_EQ(classes.size(), 2u);
	EXPECT_EQ(classes[0].mask, 0xff0u);
	EXPECT_EQ(classes[1].mask, 0x00fu);

	// No capacity table: the configured count, every processor alike.
	const Placement::HostView bare = Placement::MakeHostView(std::nullopt, {}, 4);
	ASSERT_EQ(bare.processors.size(), 4u);
	EXPECT_EQ(Placement::DeriveClasses(bare).size(), 1u);
}

TEST(PlacementHostView, HostViewProcessorPastTheTableReadsZero)
{
	const Placement::HostView host = Placement::MakeHostView(u64{0x30}, {100, 100, 100, 100, 100}, 6);
	ASSERT_EQ(host.processors.size(), 2u);
	EXPECT_EQ(host.processors[1].id, 5u);
	EXPECT_EQ(host.processors[1].capacity, 0u);
}

TEST(PlacementHostView, CpuList)
{
	// cpuset.cpus.effective at the root of the M2's cgroup v2 tree.
	EXPECT_EQ(Placement::ParseCpuList("0-11\n"), 0xfffu);
	EXPECT_EQ(Placement::ParseCpuList("3-7"), 0xf8u);
	EXPECT_EQ(Placement::ParseCpuList("0,2,4-5"), 0x35u);
	EXPECT_EQ(Placement::ParseCpuList("\n"), 0u);
	EXPECT_FALSE(Placement::ParseCpuList("3-"));
	EXPECT_FALSE(Placement::ParseCpuList("7-3"));
	EXPECT_FALSE(Placement::ParseCpuList("a"));
}

TEST(PlacementHostView, ProcCgroupV2)
{
	// /proc/self/cgroup on the M2 (Fedora, cgroup v2 only).
	const Placement::CgroupPaths p = Placement::ParseProcCgroup(
		"0::/user.slice/user-1000.slice/user@1000.service/app.slice/ptyxis-spawn-8cc79c0e.scope\n");
	ASSERT_TRUE(p.v2);
	EXPECT_EQ(*p.v2, "/user.slice/user-1000.slice/user@1000.service/app.slice/ptyxis-spawn-8cc79c0e.scope");
	EXPECT_FALSE(p.v1_cpuset);
}

TEST(PlacementHostView, ProcCgroupAndroidLayout)
{
	// The layout Android's cgroups.json gives an app: cpuset on its own v1 hierarchy, the rest on v2.
	// Written from that layout, not captured from a device.
	const Placement::CgroupPaths p = Placement::ParseProcCgroup(
		"4:memory:/\n"
		"3:cpuset:/top-app\n"
		"2:cpu:/top-app\n"
		"1:blkio:/\n"
		"0::/uid_10234/pid_12345\n");
	ASSERT_TRUE(p.v1_cpuset);
	EXPECT_EQ(*p.v1_cpuset, "/top-app");
	ASSERT_TRUE(p.v2);
	EXPECT_EQ(*p.v2, "/uid_10234/pid_12345");
	// A controller list that only contains the word is not the cpuset hierarchy.
	EXPECT_FALSE(Placement::ParseProcCgroup("3:cpusetx:/a\n").v1_cpuset);
	EXPECT_TRUE(Placement::ParseProcCgroup("3:cpu,cpuset:/a:b\n").v1_cpuset);
}

TEST(PlacementHostView, MountInfo)
{
	// The M2's cgroup2 line, and the cpuset line of the Android layout.
	const Placement::CgroupMounts m = Placement::ParseMountInfo(
		"23 1 259:2 / / rw,relatime shared:1 - ext4 /dev/root rw\n"
		"44 42 0:31 / /sys/fs/cgroup rw,nosuid,nodev,noexec,relatime shared:8 - cgroup2 cgroup2 rw,seclabel,nsdelegate,memory_recursiveprot\n"
		"27 23 0:23 / /dev/cpuset rw,nosuid,nodev,noexec,relatime shared:12 - cgroup none rw,cpuset,noprefix,release_agent=/sbin/cpuset_release_agent\n"
		"28 23 0:24 / /dev/memcg rw,nosuid,nodev,noexec,relatime shared:13 - cgroup none rw,memory\n");
	ASSERT_TRUE(m.v2);
	EXPECT_EQ(*m.v2, "/sys/fs/cgroup");
	ASSERT_TRUE(m.v1_cpuset);
	EXPECT_EQ(*m.v1_cpuset, "/dev/cpuset");
	EXPECT_FALSE(Placement::ParseMountInfo("garbage\n").v2);
}

#if defined(__linux__)
TEST(PlacementHostView, CpusetBoundOfThisProcess)
{
	// Every Linux this runs on has a readable cpuset somewhere up the tree, and a thread's own mask
	// is inside it.
	const Placement::CpusetBound b = Placement::ReadCpusetBound(Placement::ReadCgroupMounts());
	ASSERT_TRUE(b.cpus) << "no cpuset file found";
	EXPECT_FALSE(b.file.empty());
	const u64 mask = Placement::GetAffinity(Placement::CurrentThreadId());
	ASSERT_NE(mask, 0u);
	EXPECT_EQ(mask & ~*b.cpus, 0u);
}

TEST(PlacementHostView, TheKeptOpenCpusetReaderAgreesWithTheOneShotRead)
{
	const Placement::CgroupMounts mounts = Placement::ReadCgroupMounts();
	const Placement::CpusetBound once = Placement::ReadCpusetBound(mounts);
	Placement::CpusetReader reader;
	reader.SetMounts(mounts);
	for (int i = 0; i < 3; i++)
	{
		EXPECT_EQ(reader.Read(), once.cpus);
		EXPECT_EQ(reader.File(), once.file);
	}
}

TEST(PlacementHostView, ACpusetFileThatCannotBeReadIsNotSearchedForAgain)
{
	// On the RG 477V and RG 55G1 the app may not read its cpuset file: every search tried four to eight paths, each a
	// logged SELinux denial, twice every full window. Once nothing readable is found for the process's cgroup, the
	// reader does not search again until the cgroup changes; the file appearing later is not seen.
	namespace fs = std::filesystem;
	const fs::path root = fs::temp_directory_path() / fmt::format("placement-cpuset-{}", Placement::CurrentThreadId());
	fs::remove_all(root);
	fs::create_directories(root);
	Placement::CgroupMounts mounts;
	mounts.v2 = root.string();
	Placement::CpusetReader reader;
	reader.SetMounts(mounts);
	EXPECT_FALSE(reader.Read().has_value());

	// The file appears where the search would have found it: the root of the hierarchy.
	{
		std::FILE* f = std::fopen((root / "cpuset.cpus.effective").c_str(), "w");
		ASSERT_NE(f, nullptr);
		std::fputs("0-3\n", f);
		std::fclose(f);
	}
	EXPECT_FALSE(reader.Read().has_value()) << "searched again for the same cgroup";

	// A new search (new mounts) finds it.
	reader.SetMounts(mounts);
	EXPECT_EQ(reader.Read(), std::optional<u64>(0xF));
	fs::remove_all(root);
}

TEST(PlacementHostView, ReadsThisThread)
{
	const u32 tid = Placement::CurrentThreadId();
	Placement::LastCpuReader reader;
	EXPECT_GE(reader.Read(tid), 0);
	EXPECT_GE(reader.Read(tid), 0);
	EXPECT_EQ(reader.Read(0), -1);
	EXPECT_NE(Placement::GetAffinity(tid), 0u);
}

TEST(PlacementHostView, AThreadsCpuClockCountsItsWorkFromAnotherThread)
{
	std::atomic<u32> tid{0};
	std::atomic<bool> stop{false};
	std::thread busy([&] {
		tid.store(Placement::CurrentThreadId());
		while (!stop.load(std::memory_order_relaxed))
		{
		}
	});
	while (tid.load() == 0)
		std::this_thread::yield();
	const std::optional<u64> a = Placement::ThreadCpuNs(tid.load());
	std::this_thread::sleep_for(std::chrono::milliseconds(30));
	const std::optional<u64> b = Placement::ThreadCpuNs(tid.load());
	Placement::SchedStatReader sched;
	const std::optional<Placement::SchedStat> ss = sched.Read(tid.load());
	stop = true;
	busy.join();
	ASSERT_TRUE(a && b);
	// A spinning thread runs most of 30 ms; the clock is in nanoseconds, not 10 ms ticks.
	EXPECT_GT(*b - *a, 5'000'000u);
	EXPECT_NE((*b - *a) % 10'000'000u, 0u);
	// Where schedstat exists its run time is the same clock.
	if (ss)
		EXPECT_GE(ss->run_ns + 1'000'000u, *a);
	EXPECT_FALSE(Placement::ThreadCpuNs(0));
	EXPECT_GT(Placement::CallingThreadCpuNs(), 0u);
}

TEST(PlacementHostView, TheTaskListerSeesThisThreadAndANewOne)
{
	Placement::TaskLister lister;
	const u32 self = Placement::CurrentThreadId();
	const std::vector<u32>& first = lister.List();
	EXPECT_NE(std::find(first.begin(), first.end(), self), first.end());
	EXPECT_EQ(Placement::ListTasks().size(), first.size());

	std::atomic<u32> tid{0};
	std::atomic<bool> stop{false};
	std::thread other([&] {
		tid.store(Placement::CurrentThreadId());
		while (!stop.load())
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
	});
	while (tid.load() == 0)
		std::this_thread::yield();
	const std::vector<u32>& second = lister.List();
	const bool seen = std::find(second.begin(), second.end(), tid.load()) != second.end();
	stop = true;
	other.join();
	EXPECT_TRUE(seen);
}
#endif

TEST(PlacementHostView, TheCpusetFileWinsAndTheProbeStandsInWithoutIt)
{
	// RG 55G1: cpu0-5 at 439, cpu6-7 at 1024. RG 477V: cpu0-3 little, cpu4-6 big, cpu7 prime (one class with them).
	const std::vector<u32> rg55g1 = {439, 439, 439, 439, 439, 439, 1024, 1024};
	const std::vector<u32> rg477v = {280, 280, 280, 280, 855, 855, 855, 1024};
	EXPECT_EQ(Placement::ChooseBound(u64{0xF8}, u64{0xFF}, rg477v), std::optional<u64>(0xF8)) << "the file wins";
	EXPECT_EQ(Placement::ChooseBound(std::nullopt, u64{0xFF}, rg477v), std::optional<u64>(0xFF));
	EXPECT_FALSE(Placement::ChooseBound(std::nullopt, std::nullopt, rg477v).has_value());
	// core_ctl paused cpu4, then cpu4 and cpu5: the little class is still there, so the bound is not narrowed.
	EXPECT_EQ(Placement::ChooseBound(std::nullopt, u64{0xEF}, rg55g1), std::optional<u64>(0xFF));
	EXPECT_EQ(Placement::ChooseBound(std::nullopt, u64{0xCF}, rg55g1), std::optional<u64>(0xFF));
	// Android moved the app to the background cpuset: the big class is gone, so the bound is the little cores.
	EXPECT_EQ(Placement::ChooseBound(std::nullopt, u64{0x0F}, rg477v), std::optional<u64>(0x0F));
	// And back to the foreground.
	EXPECT_EQ(Placement::ChooseBound(std::nullopt, u64{0xFF}, rg477v), std::optional<u64>(0xFF));
}

TEST(PlacementHostView, ACorePausedAtBootDoesNotChangeTheLayoutARecordIsStoredUnder)
{
	// The RG 55G1 at boot, with core_ctl holding two or one A55s paused: the probe reads 0xcf or 0xdf, and nothing has
	// been read before. The bound is still the whole A55 class, so the layout is the one the record was stored under
	// ("1024x2_439x6"), not "1024x2_439x4" or "_439x5", where no record is found.
	const std::vector<u32> rg55g1 = {439, 439, 439, 439, 439, 439, 1024, 1024};
	const auto signature = [&](const std::optional<u64>& bound) {
		return Placement::LayoutSignature(Placement::MakeHostView(bound, rg55g1, 8));
	};
	for (const u64 probe : {u64{0xCF}, u64{0xDF}, u64{0xEF}, u64{0x8F}, u64{0xFF}})
	{
		const std::optional<u64> bound = Placement::ChooseBound(std::nullopt, probe, rg55g1);
		EXPECT_EQ(bound, std::optional<u64>(0xFF)) << fmt::format("probe {:x}", probe);
		EXPECT_EQ(signature(bound), "1024x2_439x6") << fmt::format("probe {:x}", probe);
	}
	// A cpuset that takes a whole class away still changes it: the background cpuset, A55s only.
	EXPECT_EQ(signature(Placement::ChooseBound(std::nullopt, u64{0x0F}, rg55g1)), "439x6");
	EXPECT_EQ(signature(Placement::ChooseBound(std::nullopt, u64{0xC0}, rg55g1)), "1024x2");

	// The planner plans on the same set: with two A55s paused at boot its standing layout is the one it gives with none
	// paused, and no mask in it is narrower than a class.
	const Placement::Limits free_limits{};
	const Placement::Plan paused = Placement::StandingLayout(
		Placement::MakeHostView(Placement::ChooseBound(std::nullopt, u64{0xCF}, rg55g1), rg55g1, 8), free_limits);
	const Placement::Plan all = Placement::StandingLayout(Placement::MakeHostView(u64{0xFF}, rg55g1, 8), free_limits);
	EXPECT_EQ(paused.masks, all.masks);
	EXPECT_EQ(paused.helper_mask, all.helper_mask);
}

#if defined(__linux__)
TEST(PlacementHostView, TheProbeReadsTheCpusetAndPutsTheThreadsMaskBack)
{
	const u32 self = Placement::CurrentThreadId();
	const u64 before = Placement::GetAffinity(self);
	const u64 narrow = before & (~before + 1); // one processor of it
	ASSERT_TRUE(Placement::SetAffinity(self, narrow));
	const std::optional<u64> probe = Placement::ProbeBoundByAffinity();
	EXPECT_EQ(Placement::GetAffinity(self), narrow) << "the thread's own mask is put back";
	ASSERT_TRUE(Placement::SetAffinity(self, before));
	ASSERT_TRUE(probe.has_value());
	EXPECT_EQ(*probe & before, before) << "the probe asks for more than the thread had";
	const Placement::CpusetBound file = Placement::ReadCpusetBound(Placement::ReadCgroupMounts());
	if (file.cpus)
		EXPECT_EQ(*probe & ~*file.cpus, 0u) << "and the kernel grants no more than the cpuset";
}
#endif

TEST(PlacementHostView, AProcessorCoreCtlPausesInsideAClassIsNotAMovedMask)
{
	// The RG 55G1 with EE, GS and VU1 on the whole set: the kernel reported their mask as 0xff, 0xcf, 0xdf and 0xef from
	// one window to the next as core_ctl paused and let go A55s, and every one of those windows was read in full and
	// probed the bound (sampler 2.2 to 3.6 ms/s against 0.4 to 0.5 with the threads on the A78s).
	const std::vector<Placement::ProcessorClass> classes =
		Placement::DeriveClasses(Placement::MakeHostView(std::nullopt, {439, 439, 439, 439, 439, 439, 1024, 1024}, 8));
	EXPECT_FALSE(Placement::MaskMoved(0xFF, 0xCF, classes));
	EXPECT_FALSE(Placement::MaskMoved(0xCF, 0xDF, classes));
	EXPECT_FALSE(Placement::MaskMoved(0xEF, 0xFF, classes));
	EXPECT_FALSE(Placement::MaskMoved(0xC0, 0x80, classes)); // an A78 paused under a mask of the A78s
	EXPECT_FALSE(Placement::MaskMoved(0x3F, 0x0F, classes));
	// Android's moves between cpusets take or give whole classes, and its reset puts a thread on the whole cpuset.
	EXPECT_TRUE(Placement::MaskMoved(0xC0, 0xFF, classes));
	EXPECT_TRUE(Placement::MaskMoved(0xC0, 0xCF, classes));
	EXPECT_TRUE(Placement::MaskMoved(0xFF, 0x0F, classes));
	EXPECT_TRUE(Placement::MaskMoved(0x0F, 0xCF, classes));
	EXPECT_TRUE(Placement::MaskMoved(0xFF, 0, classes));
	EXPECT_TRUE(Placement::MaskMoved(0, 0xFF, classes));
	EXPECT_FALSE(Placement::MaskMoved(0xFF, 0xFF, classes));
}

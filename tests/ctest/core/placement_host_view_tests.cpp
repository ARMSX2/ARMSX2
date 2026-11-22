// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The host view's parsers, over /proc and /sys contents captured from real hosts.

#include <gtest/gtest.h>

#include "Placement/HostView.h"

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
	const Placement::ThreadView v = Placement::ReadThread(Placement::CurrentThreadId());
	ASSERT_TRUE(v.allowed);
	EXPECT_EQ(*v.allowed & ~*b.cpus, 0u);
}

TEST(PlacementHostView, ReadsThisThread)
{
	const u32 tid = Placement::CurrentThreadId();
	const Placement::ThreadView v = Placement::ReadThread(tid);
	ASSERT_TRUE(v.allowed);
	ASSERT_TRUE(v.affinity);
	ASSERT_TRUE(v.stat);
	EXPECT_NE(*v.allowed, 0u);
	EXPECT_EQ(*v.affinity & ~*v.allowed, 0u);
	EXPECT_GE(Placement::ReadLastCpu(tid), 0);
	Placement::LastCpuReader reader;
	EXPECT_GE(reader.Read(tid), 0);
	EXPECT_GE(reader.Read(tid), 0);
	EXPECT_EQ(reader.Read(0), -1);
	EXPECT_EQ(Placement::GetAffinity(tid), *v.affinity);
}
#endif

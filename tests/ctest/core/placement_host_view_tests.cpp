// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// HostView's parsers, over /proc and /sys contents captured from real hosts.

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
	EXPECT_EQ(HostView::ParseHexCpuMask("fff"), 0xfffu);
	EXPECT_EQ(HostView::ParseHexCpuMask("  f8\n"), 0xf8u);
}

TEST(PlacementHostView, HexMaskGroupsMostSignificantFirst)
{
	EXPECT_EQ(HostView::ParseHexCpuMask("00000000,000000f8"), 0xf8u);
	EXPECT_EQ(HostView::ParseHexCpuMask("00000001,00000003"), 0x100000003ull);
	// Processors 64 and up are dropped, the lower 64 kept.
	EXPECT_EQ(HostView::ParseHexCpuMask("ffffffff,00000001,00000002"), 0x100000002ull);
}

TEST(PlacementHostView, HexMaskRejectsGarbage)
{
	EXPECT_FALSE(HostView::ParseHexCpuMask(""));
	EXPECT_FALSE(HostView::ParseHexCpuMask("xyz"));
	EXPECT_FALSE(HostView::ParseHexCpuMask("ff,"));
	EXPECT_FALSE(HostView::ParseHexCpuMask("123456789"));
}

TEST(PlacementHostView, CpusAllowedFromStatus)
{
	EXPECT_EQ(HostView::ParseCpusAllowed(kStatusM2), 0xfffu);
	EXPECT_EQ(HostView::ParseCpusAllowed(kStatusGroups), 0xf8u);
}

TEST(PlacementHostView, CpusAllowedIsNotTheListLine)
{
	EXPECT_FALSE(HostView::ParseCpusAllowed("Cpus_allowed_list:\t0-11\n"));
	EXPECT_FALSE(HostView::ParseCpusAllowed(""));
	// Last line without a newline.
	EXPECT_EQ(HostView::ParseCpusAllowed("Name:\tx\nCpus_allowed:\t3"), 0x3u);
}

TEST(PlacementHostView, SchedStat)
{
	// /proc/thread-self/schedstat on the M2.
	const auto s = HostView::ParseSchedStat("108541 43541 1\n");
	ASSERT_TRUE(s);
	EXPECT_EQ(s->run_ns, 108541u);
	EXPECT_EQ(s->wait_ns, 43541u);
	EXPECT_EQ(s->timeslices, 1u);

	EXPECT_FALSE(HostView::ParseSchedStat(""));
	EXPECT_FALSE(HostView::ParseSchedStat("12 34\n"));
	EXPECT_FALSE(HostView::ParseSchedStat("12 x 3\n"));
}

TEST(PlacementHostView, TaskStatFieldsAfterACommWithSpaces)
{
	const auto s = HostView::ParseTaskStat(kStatGsBack);
	ASSERT_TRUE(s);
	EXPECT_EQ(s->utime_ticks, 1234u);
	EXPECT_EQ(s->stime_ticks, 56u);
	EXPECT_EQ(s->last_cpu, 6);
}

TEST(PlacementHostView, TaskStatCommWithParentheses)
{
	// A name may hold ')' itself; the fields start after the last one.
	const std::string stat = std::string("1 (a) (b)) ") + (std::string(kStatGsBack).substr(std::string(kStatGsBack).find(')') + 2));
	const auto s = HostView::ParseTaskStat(stat);
	ASSERT_TRUE(s);
	EXPECT_EQ(s->last_cpu, 6);
}

TEST(PlacementHostView, TaskStatTooShort)
{
	EXPECT_FALSE(HostView::ParseTaskStat("1 (x) S 0 0 0"));
	EXPECT_FALSE(HostView::ParseTaskStat("no parenthesis"));
}

TEST(PlacementHostView, CapacityClassesM2)
{
	// cpu_capacity on the M2 Max: cpu0-3 are the efficiency cores, cpu4-11 the performance cores.
	const std::vector<u32> cap = {561, 561, 561, 561, 1024, 1024, 1024, 1024, 1024, 1024, 1024, 1024};
	const HostView::CapacityClasses c = HostView::MakeCapacityClasses(cap);
	ASSERT_EQ(c.capacity.size(), 2u);
	EXPECT_EQ(c.capacity[0], 1024u);
	EXPECT_EQ(c.capacity[1], 561u);
	EXPECT_EQ(c.mask[0], 0xff0u);
	EXPECT_EQ(c.mask[1], 0x00fu);
	EXPECT_EQ(c.class_of_cpu[0], 1);
	EXPECT_EQ(c.class_of_cpu[4], 0);
}

TEST(PlacementHostView, CapacityClassesSd865)
{
	// Snapdragon 865: four A55, three A77, one prime A77. A processor reading 0 has no class.
	const std::vector<u32> cap = {178, 178, 178, 178, 869, 869, 869, 1024, 0};
	const HostView::CapacityClasses c = HostView::MakeCapacityClasses(cap);
	ASSERT_EQ(c.capacity.size(), 3u);
	EXPECT_EQ(c.mask[0], 0x80u);
	EXPECT_EQ(c.mask[1], 0x70u);
	EXPECT_EQ(c.mask[2], 0x0fu);
	EXPECT_EQ(c.class_of_cpu[8], -1);
}

TEST(PlacementHostView, CapacityClassesEmpty)
{
	const HostView::CapacityClasses c = HostView::MakeCapacityClasses({});
	EXPECT_TRUE(c.capacity.empty());
	EXPECT_TRUE(c.class_of_cpu.empty());
}

TEST(PlacementHostView, CpuList)
{
	// cpuset.cpus.effective at the root of the M2's cgroup v2 tree.
	EXPECT_EQ(HostView::ParseCpuList("0-11\n"), 0xfffu);
	EXPECT_EQ(HostView::ParseCpuList("3-7"), 0xf8u);
	EXPECT_EQ(HostView::ParseCpuList("0,2,4-5"), 0x35u);
	EXPECT_EQ(HostView::ParseCpuList("\n"), 0u);
	EXPECT_FALSE(HostView::ParseCpuList("3-"));
	EXPECT_FALSE(HostView::ParseCpuList("7-3"));
	EXPECT_FALSE(HostView::ParseCpuList("a"));
}

TEST(PlacementHostView, ProcCgroupV2)
{
	// /proc/self/cgroup on the M2 (Fedora, cgroup v2 only).
	const HostView::CgroupPaths p = HostView::ParseProcCgroup(
		"0::/user.slice/user-1000.slice/user@1000.service/app.slice/ptyxis-spawn-8cc79c0e.scope\n");
	ASSERT_TRUE(p.v2);
	EXPECT_EQ(*p.v2, "/user.slice/user-1000.slice/user@1000.service/app.slice/ptyxis-spawn-8cc79c0e.scope");
	EXPECT_FALSE(p.v1_cpuset);
}

TEST(PlacementHostView, ProcCgroupAndroidLayout)
{
	// The layout Android's cgroups.json gives an app: cpuset on its own v1 hierarchy, the rest on v2.
	// Written from that layout, not captured from a device.
	const HostView::CgroupPaths p = HostView::ParseProcCgroup(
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
	EXPECT_FALSE(HostView::ParseProcCgroup("3:cpusetx:/a\n").v1_cpuset);
	EXPECT_TRUE(HostView::ParseProcCgroup("3:cpu,cpuset:/a:b\n").v1_cpuset);
}

TEST(PlacementHostView, MountInfo)
{
	// The M2's cgroup2 line, and the cpuset line of the Android layout.
	const HostView::CgroupMounts m = HostView::ParseMountInfo(
		"23 1 259:2 / / rw,relatime shared:1 - ext4 /dev/root rw\n"
		"44 42 0:31 / /sys/fs/cgroup rw,nosuid,nodev,noexec,relatime shared:8 - cgroup2 cgroup2 rw,seclabel,nsdelegate,memory_recursiveprot\n"
		"27 23 0:23 / /dev/cpuset rw,nosuid,nodev,noexec,relatime shared:12 - cgroup none rw,cpuset,noprefix,release_agent=/sbin/cpuset_release_agent\n"
		"28 23 0:24 / /dev/memcg rw,nosuid,nodev,noexec,relatime shared:13 - cgroup none rw,memory\n");
	ASSERT_TRUE(m.v2);
	EXPECT_EQ(*m.v2, "/sys/fs/cgroup");
	ASSERT_TRUE(m.v1_cpuset);
	EXPECT_EQ(*m.v1_cpuset, "/dev/cpuset");
	EXPECT_FALSE(HostView::ParseMountInfo("garbage\n").v2);
}

#if defined(__linux__)
TEST(PlacementHostView, CpusetBoundOfThisProcess)
{
	// Every Linux this runs on has a readable cpuset somewhere up the tree, and a thread's own mask
	// is inside it.
	const HostView::CpusetBound b = HostView::ReadCpusetBound(HostView::ReadCgroupMounts());
	ASSERT_TRUE(b.cpus) << "no cpuset file found";
	EXPECT_FALSE(b.file.empty());
	const HostView::ThreadView v = HostView::ReadThread(HostView::CurrentThreadId());
	ASSERT_TRUE(v.allowed);
	EXPECT_EQ(*v.allowed & ~*b.cpus, 0u);
}

TEST(PlacementHostView, ReadsThisThread)
{
	const u32 tid = HostView::CurrentThreadId();
	const HostView::ThreadView v = HostView::ReadThread(tid);
	ASSERT_TRUE(v.allowed);
	ASSERT_TRUE(v.affinity);
	ASSERT_TRUE(v.stat);
	EXPECT_NE(*v.allowed, 0u);
	EXPECT_EQ(*v.affinity & ~*v.allowed, 0u);
	EXPECT_GE(HostView::ReadLastCpu(tid), 0);
	HostView::LastCpuReader reader;
	EXPECT_GE(reader.Read(tid), 0);
	EXPECT_GE(reader.Read(tid), 0);
	EXPECT_EQ(reader.Read(0), -1);
	EXPECT_EQ(HostView::GetAffinity(tid), *v.affinity);
}
#endif

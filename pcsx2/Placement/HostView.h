// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

// What the kernel says about a thread of this process: the processors it may run on, how long it
// waited on a run queue, which processor it last ran on, and how fast each processor is. It also
// builds the planner's input (Placement::HostView in Placement.h): the processors of the cpuset
// bound, each with its capacity.
//
// The parsers are pure functions over the text of the /proc and /sys files, so they are tested on
// any host with captured file contents. The readers exist on Linux and Android; elsewhere they
// report that nothing could be read.

#include "Placement/Placement.h"

#include "common/Pcsx2Defs.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Placement
{
	/// /proc/<pid>/task/<tid>/schedstat: three numbers, the first two in nanoseconds.
	struct SchedStat
	{
		u64 run_ns = 0; ///< time on a processor
		u64 wait_ns = 0; ///< time runnable on a run queue, not running
		u64 timeslices = 0;
	};

	/// The fields of /proc/<pid>/task/<tid>/stat this module uses.
	struct TaskStat
	{
		u64 utime_ticks = 0; ///< field 14, in clock ticks (sysconf(_SC_CLK_TCK))
		u64 stime_ticks = 0; ///< field 15
		int last_cpu = -1; ///< field 39
	};

	/// A kernel cpumask in hex, as /proc prints it: 32-bit groups separated by commas, most
	/// significant first ("ff", "00000000,000000ff"). Processors 64 and up are dropped.
	std::optional<u64> ParseHexCpuMask(std::string_view text);

	/// The "Cpus_allowed:" line of a status file.
	std::optional<u64> ParseCpusAllowed(std::string_view status_text);

	/// A kernel cpu list, as cpuset files print it: "0-3,5,7". Empty text is the empty set.
	std::optional<u64> ParseCpuList(std::string_view text);

	// The cpuset bound: the widest set of processors the kernel lets this process's threads have.
	// A thread's own mask (Cpus_allowed) can be narrower, set by a launcher's taskset or by the app,
	// and can be widened again up to this bound; the bound itself is the cgroup's cpuset.

	/// This process's cgroup paths, from /proc/self/cgroup: the cpuset hierarchy's on cgroup v1
	/// ("N:...cpuset...:/path"), and the unified one on cgroup v2 ("0::/path").
	struct CgroupPaths
	{
		std::optional<std::string> v1_cpuset;
		std::optional<std::string> v2;
	};
	CgroupPaths ParseProcCgroup(std::string_view text);

	/// Where the cgroup file systems are mounted, from /proc/self/mountinfo: the v1 hierarchy that
	/// carries the cpuset controller (Android's /dev/cpuset) and the v2 one (/sys/fs/cgroup).
	struct CgroupMounts
	{
		std::optional<std::string> v1_cpuset;
		std::optional<std::string> v2;
	};
	CgroupMounts ParseMountInfo(std::string_view text);

	struct CpusetBound
	{
		std::optional<u64> cpus; ///< empty when no cpuset file could be read
		std::string file; ///< the file it came from
	};

	/// Reads this process's cpuset bound without touching any thread's mask: the effective cpus of its
	/// cpuset cgroup, or of the nearest ancestor that has the file (on v2 a cgroup without the cpuset
	/// controller has none, and the root always does). v1 is tried first, as Android mounts it.
	CpusetBound ReadCpusetBound(const CgroupMounts& mounts);
	CgroupMounts ReadCgroupMounts();

	std::optional<SchedStat> ParseSchedStat(std::string_view text);

	/// The comm field (2) is in parentheses and may hold spaces and parentheses itself, so the
	/// fields are counted from the last ')'.
	std::optional<TaskStat> ParseTaskStat(std::string_view text);

	/// The planner's input: every processor of `bound` with its capacity from `capacity_of_cpu` (indexed by
	/// processor number; a processor past its end reads 0). Without a bound, every processor the table names, or
	/// the first `configured` processors when there is no table either. Processors 64 and up are dropped.
	HostView MakeHostView(const std::optional<u64>& bound, const std::vector<u32>& capacity_of_cpu, u32 configured);

	/// What one read of a thread returned. Each field is empty when its file could not be read.
	struct ThreadView
	{
		std::optional<u64> allowed; ///< Cpus_allowed from status
		std::optional<u64> affinity; ///< sched_getaffinity
		std::optional<SchedStat> sched;
		std::optional<TaskStat> stat;
	};

	/// Reads every field of ThreadView for a thread of this process.
	ThreadView ReadThread(u32 tid);

	/// ReadThread for a reader that asks every window: the thread's status, schedstat and stat files stay
	/// open and are read again from the start, which costs a quarter of reopening them on a little core.
	/// A file that would not open (a kernel without schedstat) is not tried again for the same thread.
	class ThreadReader
	{
	public:
		ThreadReader() = default;
		~ThreadReader();
		ThreadReader(const ThreadReader&) = delete;
		ThreadReader& operator=(const ThreadReader&) = delete;

		ThreadView Read(u32 tid);

	private:
		void Close();

		u32 m_tid = 0;
		int m_status = -1;
		int m_schedstat = -1;
		int m_stat = -1;
	};

	/// Cpus_allowed alone: the mask the observation sampler compares with the plan.
	std::optional<u64> ReadCpusAllowed(u32 tid);

	/// The last processor the thread ran on, or -1. One file read.
	int ReadLastCpu(u32 tid);

	/// The same, for a reader that asks fifty times a second: the thread's stat file stays open and
	/// is read again from the start, which saves the open and close of every read.
	class LastCpuReader
	{
	public:
		LastCpuReader() = default;
		~LastCpuReader();
		LastCpuReader(const LastCpuReader&) = delete;
		LastCpuReader& operator=(const LastCpuReader&) = delete;

		int Read(u32 tid);

	private:
		u32 m_tid = 0;
		int m_fd = -1;
	};

	/// Thread CPU time in nanoseconds from the stat fields, for kernels without schedstat.
	u64 TaskStatCpuNs(const TaskStat& stat);

	/// Per-processor capacity: cpu_capacity, or cpufreq's cpuinfo_max_freq when no processor has
	/// cpu_capacity. Indexed by processor number; empty when neither can be read.
	std::vector<u32> ReadCpuCapacities();

	/// The number of processors the system is configured with (at most 64); 0 where it cannot be read.
	u32 ConfiguredProcessorCount();

	/// The thread ids of this process.
	std::vector<u32> ListTasks();

	/// The id of the calling thread, or 0 where there is none to give.
	u32 CurrentThreadId();

	/// The id of the process's first thread, whose mask is the one the system gave the app; 0 where
	/// there is none to give.
	u32 MainThreadId();

	/// sched_getaffinity / sched_setaffinity on a thread of this process. Get returns 0 on failure.
	u64 GetAffinity(u32 tid);
	bool SetAffinity(u32 tid, u64 mask);
} // namespace Placement

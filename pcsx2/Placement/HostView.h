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

	/// The bound without a file, where the app cannot read its cpuset (the RG 477V and RG 55G1): the calling thread
	/// asks for every processor and reads back what the kernel granted, which is the request intersected with the
	/// cpuset, less any processor core_ctl has paused; then its mask is put back as it read before. Empty where either
	/// call fails.
	std::optional<u64> ProbeBoundByAffinity();

	/// The bound to plan with, the processors the process may be given whether or not core_ctl has paused them. The
	/// cpuset file's when it gave one. Otherwise the probe's, widened to the whole of each processor class (from
	/// `capacity`, which names every present processor) it touches: core_ctl pauses single processors and lets them go
	/// again, while Android's cpuset moves take or give whole classes. So a pause, at boot or later, never changes the
	/// bound, and a cpuset move still does. Empty when neither gave anything.
	std::optional<u64> ChooseBound(const std::optional<u64>& file, const std::optional<u64>& probe, const std::vector<u32>& capacity);

	/// Whether a thread's mask, read `before` and `after` as the kernel reports it, moved in a way the placement has to
	/// answer: a whole class gained or lost (Android's moves between cpusets, and its reset of every mask to the whole
	/// cpuset). The kernel reports a mask without the processors core_ctl has paused, so an unconfined thread's mask reads
	/// differently from one window to the next (the RG 55G1: 0xff, 0xcf, 0xdf, 0xef); a processor dropped or regained
	/// inside a class the mask still holds is not a move. `classes` are the processor classes of the whole system.
	bool MaskMoved(u64 before, u64 after, const std::vector<ProcessorClass>& classes);

	std::optional<SchedStat> ParseSchedStat(std::string_view text);

	/// The comm field (2) is in parentheses and may hold spaces and parentheses itself, so the
	/// fields are counted from the last ')'.
	std::optional<TaskStat> ParseTaskStat(std::string_view text);

	/// The planner's input: every processor of `bound` with its capacity from `capacity_of_cpu` (indexed by
	/// processor number; a processor past its end reads 0). Without a bound, every processor the table names, or
	/// the first `configured` processors when there is no table either. Processors 64 and up are dropped.
	HostView MakeHostView(const std::optional<u64>& bound, const std::vector<u32>& capacity_of_cpu, u32 configured);

	/// The last processor the thread ran on, for a reader that asks several times a window: the thread's stat file
	/// stays open and is read again from the start with pread. -1 when it cannot be read.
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

	/// The thread's schedstat, kept open and read with pread. A thread whose file does not open (a kernel without
	/// schedstat) is not tried again; a new thread id opens the file anew.
	class SchedStatReader
	{
	public:
		SchedStatReader() = default;
		~SchedStatReader();
		SchedStatReader(const SchedStatReader&) = delete;
		SchedStatReader& operator=(const SchedStatReader&) = delete;

		std::optional<SchedStat> Read(u32 tid);

	private:
		u32 m_tid = 0;
		int m_fd = -1;
	};

	/// Processor time of a thread of this process in nanoseconds, from its CPU clock: one clock_gettime, no file,
	/// and the same figure as schedstat's first field, so it is exact on kernels without schedstat. Empty when the
	/// thread is gone or the clock cannot be read.
	std::optional<u64> ThreadCpuNs(u32 tid);
	/// The calling thread's processor time in nanoseconds, 0 where it cannot be read.
	u64 CallingThreadCpuNs();

	/// ReadCpusetBound for a reader that asks every window: /proc/self/cgroup and the cpuset file it leads to stay
	/// open and are read with pread. The file is looked for again only when the cgroup text changes (Android moving
	/// the app between cpusets) or the file stops giving a set. Allocates only then.
	class CpusetReader
	{
	public:
		CpusetReader() = default;
		~CpusetReader();
		CpusetReader(const CpusetReader&) = delete;
		CpusetReader& operator=(const CpusetReader&) = delete;

		void SetMounts(const CgroupMounts& mounts);
		std::optional<u64> Read();
		/// The file the last set came from; empty when none was found.
		const std::string& File() const { return m_file; }

	private:
		void Locate();
		std::optional<u64> ReadFile();

		CgroupMounts m_mounts;
		std::string m_cgroup_text;
		std::string m_file;
		int m_cgroup_fd = -1;
		int m_fd = -1;
		/// The files were searched for m_cgroup_text. Where none could be read, they are not searched again until the
		/// cgroup changes: on Android each failed open is a logged SELinux denial.
		bool m_searched = false;
	};

	/// The thread ids of this process, for a reader that asks every window: /proc/self/task stays open and is read
	/// again from the start into a list that keeps its storage.
	class TaskLister
	{
	public:
		TaskLister() = default;
		~TaskLister();
		TaskLister(const TaskLister&) = delete;
		TaskLister& operator=(const TaskLister&) = delete;

		const std::vector<u32>& List();

	private:
		int m_fd = -1;
		std::vector<u32> m_tids;
	};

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

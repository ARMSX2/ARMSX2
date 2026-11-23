// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Placement/HostView.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <initializer_list>

#if defined(__linux__)
#include <dirent.h>
#include <fcntl.h>
#include <sched.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#endif

namespace Placement
{
	namespace
	{
		bool IsSpace(char c)
		{
			return c == ' ' || c == '\t' || c == '\n' || c == '\r';
		}

		std::string_view Trim(std::string_view s)
		{
			while (!s.empty() && IsSpace(s.front()))
				s.remove_prefix(1);
			while (!s.empty() && IsSpace(s.back()))
				s.remove_suffix(1);
			return s;
		}

		// Splits off the next whitespace-separated field. Empty when there is none.
		std::string_view NextField(std::string_view& s)
		{
			while (!s.empty() && IsSpace(s.front()))
				s.remove_prefix(1);
			size_t end = 0;
			while (end < s.size() && !IsSpace(s[end]))
				end++;
			const std::string_view field = s.substr(0, end);
			s.remove_prefix(end);
			return field;
		}

		template <typename T>
		std::optional<T> ParseNumber(std::string_view s)
		{
			T value{};
			const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), value);
			if (ec != std::errc() || ptr != s.data() + s.size() || s.empty())
				return std::nullopt;
			return value;
		}
	} // namespace

	std::optional<u64> ParseHexCpuMask(std::string_view text)
	{
		text = Trim(text);
		if (text.empty())
			return std::nullopt;

		// Groups of 32 bits, most significant first. Count the groups to know each one's shift.
		u32 groups = 1;
		for (const char c : text)
			groups += (c == ',');

		u64 mask = 0;
		for (u32 group = groups; group-- > 0;)
		{
			const size_t comma = text.find(',');
			const std::string_view part = text.substr(0, comma);
			text.remove_prefix(comma == std::string_view::npos ? text.size() : comma + 1);
			if (part.empty() || part.size() > 8)
				return std::nullopt;
			u32 bits = 0;
			const auto [ptr, ec] = std::from_chars(part.data(), part.data() + part.size(), bits, 16);
			if (ec != std::errc() || ptr != part.data() + part.size())
				return std::nullopt;
			if (group < 2)
				mask |= static_cast<u64>(bits) << (group * 32);
		}
		return mask;
	}

	std::optional<u64> ParseCpusAllowed(std::string_view status_text)
	{
		// "Cpus_allowed:\tff" -- not "Cpus_allowed_list:", which the prefix with the colon excludes.
		static constexpr std::string_view key = "Cpus_allowed:";
		size_t pos = 0;
		while (pos < status_text.size())
		{
			const size_t eol = status_text.find('\n', pos);
			const std::string_view line =
				status_text.substr(pos, (eol == std::string_view::npos ? status_text.size() : eol) - pos);
			if (line.substr(0, key.size()) == key)
				return ParseHexCpuMask(line.substr(key.size()));
			if (eol == std::string_view::npos)
				break;
			pos = eol + 1;
		}
		return std::nullopt;
	}

	std::optional<u64> ParseCpuList(std::string_view text)
	{
		text = Trim(text);
		u64 mask = 0;
		while (!text.empty())
		{
			const size_t comma = text.find(',');
			const std::string_view part = text.substr(0, comma);
			text.remove_prefix(comma == std::string_view::npos ? text.size() : comma + 1);
			const size_t dash = part.find('-');
			const auto lo = ParseNumber<u32>(part.substr(0, dash));
			const auto hi = (dash == std::string_view::npos) ? lo : ParseNumber<u32>(part.substr(dash + 1));
			if (!lo || !hi || *hi < *lo)
				return std::nullopt;
			for (u32 cpu = *lo; cpu <= *hi && cpu < 64; cpu++)
				mask |= u64(1) << cpu;
		}
		return mask;
	}

	namespace
	{
		// Calls fn(line) for each line of text.
		template <typename Fn>
		void ForEachLine(std::string_view text, Fn&& fn)
		{
			while (!text.empty())
			{
				const size_t eol = text.find('\n');
				fn(text.substr(0, eol));
				text.remove_prefix(eol == std::string_view::npos ? text.size() : eol + 1);
			}
		}

		bool HasCommaItem(std::string_view list, std::string_view item)
		{
			while (!list.empty())
			{
				const size_t comma = list.find(',');
				if (list.substr(0, comma) == item)
					return true;
				list.remove_prefix(comma == std::string_view::npos ? list.size() : comma + 1);
			}
			return false;
		}
	} // namespace

	CgroupPaths ParseProcCgroup(std::string_view text)
	{
		CgroupPaths out;
		ForEachLine(text, [&](std::string_view line) {
			// hierarchy-id:controller-list:path; the path may itself hold ':'.
			const size_t c1 = line.find(':');
			const size_t c2 = (c1 == std::string_view::npos) ? c1 : line.find(':', c1 + 1);
			if (c2 == std::string_view::npos)
				return;
			const std::string_view id = line.substr(0, c1);
			const std::string_view controllers = line.substr(c1 + 1, c2 - c1 - 1);
			const std::string_view path = Trim(line.substr(c2 + 1));
			if (id == "0" && controllers.empty())
				out.v2 = std::string(path);
			else if (HasCommaItem(controllers, "cpuset"))
				out.v1_cpuset = std::string(path);
		});
		return out;
	}

	CgroupMounts ParseMountInfo(std::string_view text)
	{
		CgroupMounts out;
		ForEachLine(text, [&](std::string_view line) {
			// id parent major:minor root mount-point options [optional fields] - fstype source super-options
			std::string_view rest = line;
			NextField(rest);
			NextField(rest);
			NextField(rest);
			NextField(rest);
			const std::string_view mount_point = NextField(rest);
			const size_t sep = rest.find(" - ");
			if (mount_point.empty() || sep == std::string_view::npos)
				return;
			rest.remove_prefix(sep + 3);
			const std::string_view fstype = NextField(rest);
			NextField(rest);
			const std::string_view super_options = NextField(rest);
			if (fstype == "cgroup2" && !out.v2)
				out.v2 = std::string(mount_point);
			else if (fstype == "cgroup" && HasCommaItem(super_options, "cpuset") && !out.v1_cpuset)
				out.v1_cpuset = std::string(mount_point);
		});
		return out;
	}

	std::optional<SchedStat> ParseSchedStat(std::string_view text)
	{
		SchedStat out;
		const auto run = ParseNumber<u64>(NextField(text));
		const auto wait = ParseNumber<u64>(NextField(text));
		const auto slices = ParseNumber<u64>(NextField(text));
		if (!run || !wait || !slices)
			return std::nullopt;
		out.run_ns = *run;
		out.wait_ns = *wait;
		out.timeslices = *slices;
		return out;
	}

	std::optional<TaskStat> ParseTaskStat(std::string_view text)
	{
		const size_t close = text.rfind(')');
		if (close == std::string_view::npos)
			return std::nullopt;
		text.remove_prefix(close + 1);

		// The text after the comm starts at field 3 (state).
		TaskStat out;
		bool have_utime = false, have_stime = false, have_cpu = false;
		for (int field = 3; field <= 39; field++)
		{
			const std::string_view f = NextField(text);
			if (f.empty())
				return std::nullopt;
			if (field == 14)
			{
				const auto v = ParseNumber<u64>(f);
				if (!v)
					return std::nullopt;
				out.utime_ticks = *v;
				have_utime = true;
			}
			else if (field == 15)
			{
				const auto v = ParseNumber<u64>(f);
				if (!v)
					return std::nullopt;
				out.stime_ticks = *v;
				have_stime = true;
			}
			else if (field == 39)
			{
				const auto v = ParseNumber<int>(f);
				if (!v)
					return std::nullopt;
				out.last_cpu = *v;
				have_cpu = true;
			}
		}
		if (!have_utime || !have_stime || !have_cpu)
			return std::nullopt;
		return out;
	}

	std::optional<u64> ChooseBound(const std::optional<u64>& file, const std::optional<u64>& probe, const std::vector<u32>& capacity)
	{
		if (file)
			return file;
		if (!probe || *probe == 0)
			return std::nullopt;
		// The classes of every processor the capacity table names, paused or not.
		u64 bound = *probe;
		for (const ProcessorClass& c : DeriveClasses(MakeHostView(std::nullopt, capacity, static_cast<u32>(capacity.size()))))
		{
			if (c.mask & *probe)
				bound |= c.mask;
		}
		return bound;
	}

	bool MaskMoved(u64 before, u64 after, const std::vector<ProcessorClass>& classes)
	{
		// Each mask widened to the whole classes it touches: core_ctl's pauses then read as no change.
		const auto classes_of = [&classes](u64 mask) {
			u64 out = mask;
			for (const ProcessorClass& c : classes)
				out |= (c.mask & mask) ? c.mask : 0;
			return out;
		};
		return classes_of(before) != classes_of(after);
	}

	HostView MakeHostView(const std::optional<u64>& bound, const std::vector<u32>& capacity_of_cpu, u32 configured)
	{
		u64 cpus = 0;
		if (bound)
			cpus = *bound;
		else
		{
			const size_t count = capacity_of_cpu.empty() ? configured : capacity_of_cpu.size();
			cpus = count >= 64 ? ~u64(0) : ((u64(1) << count) - 1);
		}
		HostView host;
		for (u32 cpu = 0; cpu < 64; cpu++)
		{
			if (cpus & (u64(1) << cpu))
				host.processors.push_back({cpu, cpu < capacity_of_cpu.size() ? capacity_of_cpu[cpu] : 0});
		}
		return host;
	}

#if defined(__linux__)
	namespace
	{
		// These files report st_size == 0, so they are read with read() until it returns 0.
		// Returns the number of bytes in buf, or -1.
		int ReadSmallFile(const char* path, char* buf, size_t size)
		{
			const int fd = open(path, O_RDONLY | O_CLOEXEC);
			if (fd < 0)
				return -1;
			size_t got = 0;
			while (got + 1 < size)
			{
				const ssize_t n = read(fd, buf + got, size - 1 - got);
				if (n < 0)
				{
					close(fd);
					return -1;
				}
				if (n == 0)
					break;
				got += static_cast<size_t>(n);
			}
			close(fd);
			buf[got] = '\0';
			return static_cast<int>(got);
		}

		int ReadTaskFile(u32 tid, const char* name, char* buf, size_t size)
		{
			char path[64];
			std::snprintf(path, sizeof(path), "/proc/self/task/%u/%s", tid, name);
			return ReadSmallFile(path, buf, size);
		}
	} // namespace

	namespace
	{
		// The first file of `names` that gives a set, in `dir` or the nearest ancestor of it below `root`: its path and
		// the set. Empty path when there is none.
		std::string FindCpusetUp(const std::string& root, std::string dir, std::initializer_list<const char*> names,
			std::optional<u64>* cpus)
		{
			for (;;)
			{
				for (const char* name : names)
				{
					const std::string path = dir + "/" + name;
					char buf[512];
					const int n = ReadSmallFile(path.c_str(), buf, sizeof(buf));
					if (n < 0)
						continue;
					if (const std::optional<u64> set = ParseCpuList(std::string_view(buf, n)); set && *set != 0)
					{
						*cpus = set;
						return path;
					}
				}
				if (dir.size() <= root.size())
					return {};
				const size_t slash = dir.rfind('/');
				if (slash == std::string::npos || slash < root.size())
					dir = root;
				else
					dir.resize(slash);
			}
		}

		std::string JoinCgroupPath(const std::string& mount, const std::string& path)
		{
			std::string dir = mount;
			if (!path.empty() && path != "/")
				dir += (path.front() == '/') ? path : "/" + path;
			return dir;
		}
	} // namespace

	CgroupMounts ReadCgroupMounts()
	{
		// mountinfo runs to tens of kilobytes on Android, so it is read whole.
		const int fd = open("/proc/self/mountinfo", O_RDONLY | O_CLOEXEC);
		if (fd < 0)
			return {};
		std::string text;
		char chunk[8192];
		for (;;)
		{
			const ssize_t n = read(fd, chunk, sizeof(chunk));
			if (n <= 0)
				break;
			text.append(chunk, static_cast<size_t>(n));
		}
		close(fd);
		return ParseMountInfo(text);
	}

	namespace
	{
		// The cpuset file this process's cgroup text leads to, and the set it gives.
		std::string FindCpusetFile(const CgroupMounts& mounts, std::string_view cgroup_text, std::optional<u64>* cpus)
		{
			const CgroupPaths paths = ParseProcCgroup(cgroup_text);
			// Android mounts v1 with noprefix, so its files have no "cpuset." in front.
			if (paths.v1_cpuset && mounts.v1_cpuset)
			{
				std::string file = FindCpusetUp(*mounts.v1_cpuset, JoinCgroupPath(*mounts.v1_cpuset, *paths.v1_cpuset),
					{"cpuset.effective_cpus", "effective_cpus", "cpuset.cpus", "cpus"}, cpus);
				if (!file.empty())
					return file;
			}
			if (paths.v2 && mounts.v2)
				return FindCpusetUp(*mounts.v2, JoinCgroupPath(*mounts.v2, *paths.v2), {"cpuset.cpus.effective"}, cpus);
			return {};
		}
	} // namespace

	CpusetBound ReadCpusetBound(const CgroupMounts& mounts)
	{
		CpusetBound out;
		char buf[4096];
		const int n = ReadSmallFile("/proc/self/cgroup", buf, sizeof(buf));
		if (n <= 0)
			return out;
		out.file = FindCpusetFile(mounts, std::string_view(buf, n), &out.cpus);
		return out;
	}

	std::optional<u64> ProbeBoundByAffinity()
	{
		cpu_set_t saved;
		CPU_ZERO(&saved);
		if (sched_getaffinity(0, sizeof(saved), &saved) != 0)
			return std::nullopt;
		cpu_set_t all;
		CPU_ZERO(&all);
		for (int cpu = 0; cpu < CPU_SETSIZE; cpu++)
			CPU_SET(cpu, &all);
		if (sched_setaffinity(0, sizeof(all), &all) != 0)
			return std::nullopt;
		const u64 granted = GetAffinity(CurrentThreadId());
		sched_setaffinity(0, sizeof(saved), &saved);
		return granted ? std::optional<u64>(granted) : std::nullopt;
	}

	CpusetReader::~CpusetReader()
	{
		for (const int fd : {m_cgroup_fd, m_fd})
		{
			if (fd >= 0)
				close(fd);
		}
	}

	void CpusetReader::SetMounts(const CgroupMounts& mounts)
	{
		m_mounts = mounts;
		m_cgroup_text.clear();
		m_searched = false;
	}

	void CpusetReader::Locate()
	{
		if (m_fd >= 0)
			close(m_fd);
		m_fd = -1;
		std::optional<u64> cpus;
		m_file = FindCpusetFile(m_mounts, m_cgroup_text, &cpus);
		if (!m_file.empty())
			m_fd = open(m_file.c_str(), O_RDONLY | O_CLOEXEC);
	}

	std::optional<u64> CpusetReader::ReadFile()
	{
		char buf[512];
		const ssize_t n = m_fd >= 0 ? pread(m_fd, buf, sizeof(buf), 0) : -1;
		if (n <= 0)
			return std::nullopt;
		const std::optional<u64> cpus = ParseCpuList(std::string_view(buf, static_cast<size_t>(n)));
		return (cpus && *cpus != 0) ? cpus : std::nullopt;
	}

	std::optional<u64> CpusetReader::Read()
	{
		if (m_cgroup_fd < 0)
			m_cgroup_fd = open("/proc/self/cgroup", O_RDONLY | O_CLOEXEC);
		char buf[4096];
		const ssize_t n = m_cgroup_fd >= 0 ? pread(m_cgroup_fd, buf, sizeof(buf), 0) : -1;
		if (n <= 0)
			return std::nullopt;
		const std::string_view text(buf, static_cast<size_t>(n));
		if (!m_searched || text != m_cgroup_text)
		{
			m_cgroup_text.assign(text);
			Locate();
			m_searched = true;
		}
		if (m_fd < 0)
			return std::nullopt; // nothing readable for this cgroup
		if (const std::optional<u64> cpus = ReadFile())
			return cpus;
		// The cgroup is the same but its file gives nothing now (the directory went away): look again once.
		Locate();
		return ReadFile();
	}

	LastCpuReader::~LastCpuReader()
	{
		if (m_fd >= 0)
			close(m_fd);
	}

	int LastCpuReader::Read(u32 tid)
	{
		if (tid != m_tid)
		{
			if (m_fd >= 0)
				close(m_fd);
			char path[64];
			std::snprintf(path, sizeof(path), "/proc/self/task/%u/stat", tid);
			m_fd = (tid != 0) ? open(path, O_RDONLY | O_CLOEXEC) : -1;
			m_tid = tid;
		}
		if (m_fd < 0)
			return -1;
		char buf[1024];
		const ssize_t n = pread(m_fd, buf, sizeof(buf) - 1, 0);
		if (n <= 0)
			return -1;
		const std::optional<TaskStat> stat = ParseTaskStat(std::string_view(buf, static_cast<size_t>(n)));
		return stat ? stat->last_cpu : -1;
	}

	SchedStatReader::~SchedStatReader()
	{
		if (m_fd >= 0)
			close(m_fd);
	}

	std::optional<SchedStat> SchedStatReader::Read(u32 tid)
	{
		if (tid != m_tid)
		{
			if (m_fd >= 0)
				close(m_fd);
			char path[64];
			std::snprintf(path, sizeof(path), "/proc/self/task/%u/schedstat", tid);
			m_fd = (tid != 0) ? open(path, O_RDONLY | O_CLOEXEC) : -1;
			m_tid = tid;
		}
		if (m_fd < 0)
			return std::nullopt;
		char buf[128];
		const ssize_t n = pread(m_fd, buf, sizeof(buf), 0);
		return n > 0 ? ParseSchedStat(std::string_view(buf, static_cast<size_t>(n))) : std::nullopt;
	}

	std::optional<u64> ThreadCpuNs(u32 tid)
	{
		if (tid == 0)
			return std::nullopt;
		// The kernel's clock id for a thread's CPU clock (what pthread_getcpuclockid returns for it): the thread id,
		// inverted and shifted, with CPUCLOCK_SCHED (2) and the per-thread flag (4). Any thread of this process may
		// read it.
		const clockid_t clock = static_cast<clockid_t>((~static_cast<u32>(tid) << 3) | 6);
		timespec ts = {};
		if (clock_gettime(clock, &ts) != 0)
			return std::nullopt;
		return static_cast<u64>(ts.tv_sec) * 1000000000ull + static_cast<u64>(ts.tv_nsec);
	}

	u64 CallingThreadCpuNs()
	{
		timespec ts = {};
		if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0)
			return 0;
		return static_cast<u64>(ts.tv_sec) * 1000000000ull + static_cast<u64>(ts.tv_nsec);
	}

	TaskLister::~TaskLister()
	{
		if (m_fd >= 0)
			close(m_fd);
	}

	const std::vector<u32>& TaskLister::List()
	{
		m_tids.clear();
		if (m_fd < 0)
			m_fd = open("/proc/self/task", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
		if (m_fd < 0 || lseek(m_fd, 0, SEEK_SET) != 0)
			return m_tids;
		// linux_dirent64, which not every libc declares.
		struct Entry
		{
			u64 ino;
			s64 off;
			unsigned short reclen;
			unsigned char type;
			char name[1];
		};
		alignas(8) char buf[4096];
		for (;;)
		{
			const long n = syscall(SYS_getdents64, m_fd, buf, sizeof(buf));
			if (n <= 0)
				break;
			for (long pos = 0; pos < n;)
			{
				const Entry* e = reinterpret_cast<const Entry*>(buf + pos);
				if (const auto tid = ParseNumber<u32>(e->name))
					m_tids.push_back(*tid);
				pos += e->reclen;
			}
		}
		return m_tids;
	}

	u32 ConfiguredProcessorCount()
	{
		const long configured = sysconf(_SC_NPROCESSORS_CONF);
		return configured > 0 ? static_cast<u32>(std::min<long>(configured, 64)) : 0;
	}

	std::vector<u32> ReadCpuCapacities()
	{
		const u32 count = ConfiguredProcessorCount();
		std::vector<u32> out(count, 0);
		for (const char* node : {"cpu_capacity", "cpufreq/cpuinfo_max_freq"})
		{
			bool any = false;
			for (u32 cpu = 0; cpu < count; cpu++)
			{
				char path[96];
				std::snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%u/%s", cpu, node);
				char buf[32];
				const int n = ReadSmallFile(path, buf, sizeof(buf));
				out[cpu] = (n > 0) ? ParseNumber<u32>(Trim(std::string_view(buf, n))).value_or(0) : 0;
				any |= (out[cpu] != 0);
			}
			if (any)
				return out;
		}
		return {};
	}

	std::vector<u32> ListTasks()
	{
		std::vector<u32> out;
		DIR* dir = opendir("/proc/self/task");
		if (!dir)
			return out;
		while (const dirent* ent = readdir(dir))
		{
			if (const auto tid = ParseNumber<u32>(ent->d_name))
				out.push_back(*tid);
		}
		closedir(dir);
		return out;
	}

	u32 CurrentThreadId()
	{
		return static_cast<u32>(syscall(SYS_gettid));
	}

	u32 MainThreadId()
	{
		return static_cast<u32>(getpid());
	}

	u64 GetAffinity(u32 tid)
	{
		cpu_set_t set;
		CPU_ZERO(&set);
		if (sched_getaffinity(static_cast<pid_t>(tid), sizeof(set), &set) != 0)
			return 0;
		u64 mask = 0;
		for (u32 i = 0; i < 64; i++)
			mask |= CPU_ISSET(i, &set) ? (u64(1) << i) : 0;
		return mask;
	}

	bool SetAffinity(u32 tid, u64 mask)
	{
		if (tid == 0 || mask == 0)
			return false;
		cpu_set_t set;
		CPU_ZERO(&set);
		for (u32 i = 0; i < 64; i++)
		{
			if (mask & (u64(1) << i))
				CPU_SET(i, &set);
		}
		return sched_setaffinity(static_cast<pid_t>(tid), sizeof(set), &set) == 0;
	}
#else
	CgroupMounts ReadCgroupMounts()
	{
		return {};
	}

	CpusetBound ReadCpusetBound(const CgroupMounts&)
	{
		return {};
	}

	LastCpuReader::~LastCpuReader() = default;

	int LastCpuReader::Read(u32)
	{
		return -1;
	}

	SchedStatReader::~SchedStatReader() = default;

	std::optional<SchedStat> SchedStatReader::Read(u32)
	{
		return std::nullopt;
	}

	std::optional<u64> ThreadCpuNs(u32)
	{
		return std::nullopt;
	}

	u64 CallingThreadCpuNs()
	{
		return 0;
	}

	std::optional<u64> ProbeBoundByAffinity()
	{
		return std::nullopt;
	}

	CpusetReader::~CpusetReader() = default;

	void CpusetReader::SetMounts(const CgroupMounts& mounts)
	{
		m_mounts = mounts;
	}

	std::optional<u64> CpusetReader::Read()
	{
		return std::nullopt;
	}

	TaskLister::~TaskLister() = default;

	const std::vector<u32>& TaskLister::List()
	{
		return m_tids;
	}

	u32 ConfiguredProcessorCount()
	{
		return 0;
	}

	std::vector<u32> ReadCpuCapacities()
	{
		return {};
	}

	std::vector<u32> ListTasks()
	{
		return {};
	}

	u32 CurrentThreadId()
	{
		return 0;
	}

	u32 MainThreadId()
	{
		return 0;
	}

	u64 GetAffinity(u32)
	{
		return 0;
	}

	bool SetAffinity(u32, u64)
	{
		return false;
	}
#endif
} // namespace Placement

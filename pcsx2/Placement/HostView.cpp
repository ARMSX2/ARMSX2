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

	u64 TaskStatCpuNs(const TaskStat& stat)
	{
#if defined(__linux__)
		static const long ticks_per_second = sysconf(_SC_CLK_TCK);
		if (ticks_per_second <= 0)
			return 0;
		return (stat.utime_ticks + stat.stime_ticks) * (1000000000ull / static_cast<u64>(ticks_per_second));
#else
		(void)stat;
		return 0;
#endif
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
		// The first readable file of `names`, in `dir` or the nearest ancestor of it below `root`.
		std::optional<u64> ReadCpusetUp(const std::string& root, std::string dir, std::initializer_list<const char*> names,
			std::string* file)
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
					if (const std::optional<u64> cpus = ParseCpuList(std::string_view(buf, n)); cpus && *cpus != 0)
					{
						*file = path;
						return cpus;
					}
				}
				if (dir.size() <= root.size())
					return std::nullopt;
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

	CpusetBound ReadCpusetBound(const CgroupMounts& mounts)
	{
		CpusetBound out;
		char buf[4096];
		const int n = ReadSmallFile("/proc/self/cgroup", buf, sizeof(buf));
		if (n <= 0)
			return out;
		const CgroupPaths paths = ParseProcCgroup(std::string_view(buf, n));
		// Android mounts v1 with noprefix, so its files have no "cpuset." in front.
		if (paths.v1_cpuset && mounts.v1_cpuset)
		{
			out.cpus = ReadCpusetUp(*mounts.v1_cpuset, JoinCgroupPath(*mounts.v1_cpuset, *paths.v1_cpuset),
				{"cpuset.effective_cpus", "effective_cpus", "cpuset.cpus", "cpus"}, &out.file);
			if (out.cpus)
				return out;
		}
		if (paths.v2 && mounts.v2)
			out.cpus = ReadCpusetUp(*mounts.v2, JoinCgroupPath(*mounts.v2, *paths.v2), {"cpuset.cpus.effective"}, &out.file);
		return out;
	}

	ThreadView ReadThread(u32 tid)
	{
		ThreadView out;
		char buf[4096];
		int n = ReadTaskFile(tid, "status", buf, sizeof(buf));
		if (n > 0)
			out.allowed = ParseCpusAllowed(std::string_view(buf, n));
		n = ReadTaskFile(tid, "schedstat", buf, sizeof(buf));
		if (n > 0)
			out.sched = ParseSchedStat(std::string_view(buf, n));
		n = ReadTaskFile(tid, "stat", buf, sizeof(buf));
		if (n > 0)
			out.stat = ParseTaskStat(std::string_view(buf, n));
		cpu_set_t set;
		CPU_ZERO(&set);
		if (sched_getaffinity(static_cast<pid_t>(tid), sizeof(set), &set) == 0)
		{
			u64 mask = 0;
			for (u32 i = 0; i < 64; i++)
				mask |= CPU_ISSET(i, &set) ? (u64(1) << i) : 0;
			out.affinity = mask;
		}
		return out;
	}

	std::optional<u64> ReadCpusAllowed(u32 tid)
	{
		char buf[4096];
		const int n = ReadTaskFile(tid, "status", buf, sizeof(buf));
		return n > 0 ? ParseCpusAllowed(std::string_view(buf, n)) : std::nullopt;
	}

	int ReadLastCpu(u32 tid)
	{
		char buf[1024];
		const int n = ReadTaskFile(tid, "stat", buf, sizeof(buf));
		if (n <= 0)
			return -1;
		const std::optional<TaskStat> stat = ParseTaskStat(std::string_view(buf, n));
		return stat ? stat->last_cpu : -1;
	}

	LastCpuReader::~LastCpuReader()
	{
		if (m_fd >= 0)
			close(m_fd);
	}

	ThreadReader::~ThreadReader()
	{
		Close();
	}

	void ThreadReader::Close()
	{
		for (int* fd : {&m_status, &m_schedstat, &m_stat})
		{
			if (*fd >= 0)
				close(*fd);
			*fd = -1;
		}
		m_tid = 0;
	}

	ThreadView ThreadReader::Read(u32 tid)
	{
		ThreadView out;
		if (tid != m_tid)
		{
			Close();
			if (tid == 0)
				return out;
			const auto open_task = [tid](const char* name) {
				char path[64];
				std::snprintf(path, sizeof(path), "/proc/self/task/%u/%s", tid, name);
				return open(path, O_RDONLY | O_CLOEXEC);
			};
			m_status = open_task("status");
			m_schedstat = open_task("schedstat");
			m_stat = open_task("stat");
			m_tid = tid;
		}
		// A thread that has exited reads nothing; the next thread in its place has a new id and is opened anew.
		char buf[4096];
		const auto read_fd = [&buf](int fd) -> std::string_view {
			const ssize_t n = fd >= 0 ? pread(fd, buf, sizeof(buf) - 1, 0) : -1;
			return n > 0 ? std::string_view(buf, static_cast<size_t>(n)) : std::string_view();
		};
		if (const std::string_view text = read_fd(m_status); !text.empty())
			out.allowed = ParseCpusAllowed(text);
		if (const std::string_view text = read_fd(m_schedstat); !text.empty())
			out.sched = ParseSchedStat(text);
		if (const std::string_view text = read_fd(m_stat); !text.empty())
			out.stat = ParseTaskStat(text);
		if (const u64 affinity = GetAffinity(tid))
			out.affinity = affinity;
		return out;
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

	ThreadView ReadThread(u32)
	{
		return {};
	}

	std::optional<u64> ReadCpusAllowed(u32)
	{
		return std::nullopt;
	}

	int ReadLastCpu(u32)
	{
		return -1;
	}

	LastCpuReader::~LastCpuReader() = default;

	ThreadReader::~ThreadReader() = default;

	void ThreadReader::Close()
	{
	}

	ThreadView ThreadReader::Read(u32)
	{
		return {};
	}

	int LastCpuReader::Read(u32)
	{
		return -1;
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

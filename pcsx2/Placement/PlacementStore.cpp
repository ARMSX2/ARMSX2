// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Placement/PlacementStore.h"
#include "Config.h"
#include "Host.h"
#include "INISettingsInterface.h"

#include "common/Console.h"
#include "common/FileSystem.h"
#include "common/Path.h"
#include "common/SettingsInterface.h"
#include "common/StringUtil.h"

#include "fmt/format.h"
#include "fmt/ranges.h"

#include <algorithm>
#include <charconv>
#include <functional>
#include <map>
#include <mutex>
#include <sstream>

namespace Placement
{
	namespace
	{
		constexpr const char* kKeptPrefix = "Placement.";
		constexpr const char* kForcedPrefix = "PlacementForced.";
		constexpr const char* kRejectedPrefix = "PlacementRejected.";
		constexpr const char* kUndecidedPrefix = "PlacementUndecided.";
		constexpr const char* kSleepPrefix = "PlacementSleep.";
		constexpr const char* kIopWorkPrefix = "PlacementIopWork.";

		const char* SwitchName(Thread t)
		{
			switch (t)
			{
				case Thread::IOP:
					return "iop";
				case Thread::GSBack:
					return "split";
				case Thread::VU1:
					return "vu1";
				default:
					return nullptr;
			}
		}

		std::optional<Thread> SwitchOfName(std::string_view name)
		{
			for (const Thread t : {Thread::IOP, Thread::GSBack, Thread::VU1})
			{
				if (name == SwitchName(t))
					return t;
			}
			return std::nullopt;
		}

		// The forced threads of `limits` in a key, <iop><split><vu1>: "xx0" is the VU1 thread forced off.
		std::string EncodeForced(const Limits& limits)
		{
			const auto one = [](Choice c) { return c == Choice::Free ? 'x' : (c == Choice::On ? '1' : '0'); };
			return {one(limits.iop_thread), one(limits.gs_split), one(limits.vu1_thread)};
		}

		// Empty when the text is no such name, or names no thread.
		std::optional<Limits> DecodeForced(std::string_view text)
		{
			if (text.size() != 3 || text.find_first_not_of("x01") != std::string_view::npos || text == "xxx")
				return std::nullopt;
			const auto one = [](char c) { return c == 'x' ? Choice::Free : (c == '1' ? Choice::On : Choice::Off); };
			return Limits{one(text[0]), one(text[1]), one(text[2])};
		}

		// "sessions/looks/gain sum in percent from <iop><split><vu1>": "2/3/9.75 from 001". Read without the locale, as it
		// is written: a '.' whatever the locale.
		std::optional<UndecidedSwitch> DecodeUndecided(const std::string& text, Thread thread)
		{
			UndecidedSwitch u;
			u.thread = thread;
			std::string_view rest = text;
			const std::optional<u32> sessions = StringUtil::FromChars<u32>(rest, 10, &rest);
			if (!sessions || !rest.starts_with('/'))
				return std::nullopt;
			const std::optional<u32> looks = StringUtil::FromChars<u32>(rest.substr(1), 10, &rest);
			if (!looks || !rest.starts_with('/'))
				return std::nullopt;
			const std::optional<double> sum = StringUtil::FromChars<double>(rest.substr(1), &rest);
			constexpr std::string_view from = " from ";
			if (!sum || !rest.starts_with(from) || rest.size() != from.size() + 3 ||
				rest.substr(from.size()).find_first_not_of("01") != std::string_view::npos)
				return std::nullopt;
			rest.remove_prefix(from.size());
			u.sessions = *sessions;
			u.looks = *looks;
			u.gain_sum = *sum / 100.0;
			u.from_iop = rest[0] == '1';
			u.from_split = rest[1] == '1';
			u.from_vu1 = rest[2] == '1';
			return u;
		}
		constexpr std::array<const char*, kThreadCount> kMaskNames = {"ee", "gs", "gsback", "vu1m", "iopm"};

		u32 ClassBits(u64 mask, const std::vector<ProcessorClass>& classes)
		{
			u32 bits = 0;
			for (size_t c = 0; c < classes.size() && c < 32; c++)
			{
				if (mask & classes[c].mask)
					bits |= 1u << c;
			}
			return bits;
		}

		std::optional<u64> MaskOfBits(u32 bits, const std::vector<ProcessorClass>& classes)
		{
			u64 mask = 0;
			for (size_t c = 0; c < 32; c++)
			{
				if (!(bits & (1u << c)))
					continue;
				if (c >= classes.size())
					return std::nullopt;
				mask |= classes[c].mask;
			}
			return mask;
		}

		std::optional<u32> ParseHex(std::string_view text)
		{
			u32 v = 0;
			const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), v, 16);
			if (ec != std::errc() || ptr != text.data() + text.size() || text.empty())
				return std::nullopt;
			return v;
		}

		bool StartsWith(const std::string& s, const char* prefix)
		{
			return s.rfind(prefix, 0) == 0;
		}

		// Rewrites the layout's rejected lines from a list.
		void WriteRejected(SettingsInterface& si, const std::string& signature, const std::vector<std::string>& lines)
		{
			const std::string prefix = std::string(kRejectedPrefix) + signature + ".";
			for (const auto& [key, value] : si.GetKeyValueList(kRecordSection))
			{
				if (StartsWith(key, prefix.c_str()))
					si.DeleteValue(kRecordSection, key.c_str());
			}
			for (size_t i = 0; i < lines.size(); i++)
				si.SetStringValue(kRecordSection, fmt::format("{}{}", prefix, i).c_str(), lines[i].c_str());
		}
	} // namespace

	namespace
	{
		std::mutex s_file_mutex;

		// A queued write of a record file: an edit, or with none the file's deletion.
		struct RecordWrite
		{
			std::string path;
			std::function<void(SettingsInterface&)> edit;
		};
		std::mutex s_queue_mutex;
		std::vector<RecordWrite> s_queue;
	} // namespace

	std::string RecordFilePath(const std::string& serial, u32 crc)
	{
		return Path::Combine(Path::Combine(EmuFolders::Cache, "placement"), Path::SanitizeFileName(fmt::format("{}_{:08X}.ini", serial, crc)));
	}

	void ReadRecordFile(const std::string& path, const std::function<void(const SettingsInterface&)>& read)
	{
		std::lock_guard lock(s_file_mutex);
		INISettingsInterface ini(path);
		if (FileSystem::FileExists(path.c_str()))
			ini.Load();
		read(ini);
	}

	bool DeleteRecordFile(const std::string& path)
	{
		std::lock_guard lock(s_file_mutex);
		return FileSystem::FileExists(path.c_str()) && FileSystem::DeleteFilePath(path.c_str());
	}

	void QueueRecordEdit(std::string path, std::function<void(SettingsInterface&)> edit)
	{
		std::lock_guard lock(s_queue_mutex);
		s_queue.push_back({std::move(path), std::move(edit)});
	}

	void QueueRecordDelete(std::string path)
	{
		std::lock_guard lock(s_queue_mutex);
		s_queue.push_back({std::move(path), {}});
	}

	void FlushRecordWrites()
	{
		std::vector<RecordWrite> writes;
		{
			std::lock_guard lock(s_queue_mutex);
			writes.swap(s_queue);
		}
		for (size_t i = 0; i < writes.size();)
		{
			const std::string& path = writes[i].path;
			if (!writes[i].edit)
			{
				DeleteRecordFile(path);
				i++;
				continue;
			}
			std::lock_guard lock(s_file_mutex);
			// The first record makes this folder, but not the one it is in: without that the card is out.
			FileSystem::CreateDirectoryPath(std::string(Path::GetDirectory(path)).c_str(), false);
			INISettingsInterface ini(path);
			ini.Reload(); // when the file cannot be read, Save() leaves it alone
			for (; i < writes.size() && writes[i].edit && writes[i].path == path; i++)
				writes[i].edit(ini);
			if (!ini.Save())
				Console.Warning("Placement: could not save %s; the plan holds for this session only.", path.c_str());
		}
	}

	std::string LayoutSignature(const HostView& host)
	{
		std::vector<u32> caps;
		for (const Processor& p : host.processors)
			caps.push_back(p.capacity);
		std::sort(caps.begin(), caps.end(), std::greater<u32>());
		std::string out;
		for (size_t i = 0; i < caps.size();)
		{
			size_t j = i;
			while (j < caps.size() && caps[j] == caps[i])
				j++;
			out += fmt::format("{}{}x{}", out.empty() ? "" : "_", caps[i], j - i);
			i = j;
		}
		return out.empty() ? std::string("none") : out;
	}

	std::string EncodePlan(const Plan& plan, const std::vector<ProcessorClass>& classes)
	{
		std::string waits;
		for (Wait w : plan.waits)
			waits += (w == Wait::Spin) ? 's' : 'S';
		std::string text = fmt::format("iop={} split={} vu1={}", plan.iop_thread ? 1 : 0, plan.gs_split ? 1 : 0, plan.vu1_thread ? 1 : 0);
		for (size_t i = 0; i < kThreadCount; i++)
			text += fmt::format(" {}={:x}", kMaskNames[i], ClassBits(plan.masks[i], classes));
		text += fmt::format(" helpers={:x} waits={}", ClassBits(plan.helper_mask, classes), waits);
		return text;
	}

	std::optional<Plan> DecodePlan(const std::string& text, const std::vector<ProcessorClass>& classes)
	{
		Plan plan;
		u32 seen = 0; // one bit per field
		std::istringstream in(text);
		std::string field;
		while (in >> field)
		{
			const size_t eq = field.find('=');
			if (eq == std::string::npos)
				return std::nullopt;
			const std::string name = field.substr(0, eq);
			const std::string value = field.substr(eq + 1);
			const auto flag = [&](bool* out, u32 bit) {
				if (value != "0" && value != "1")
					return false;
				*out = value == "1";
				seen |= bit;
				return true;
			};
			bool ok = true;
			if (name == "iop")
				ok = flag(&plan.iop_thread, 1u << 0);
			else if (name == "split")
				ok = flag(&plan.gs_split, 1u << 1);
			else if (name == "vu1")
				ok = flag(&plan.vu1_thread, 1u << 2);
			else if (name == "waits")
			{
				// A record written before the IOP thread's group existed has one letter fewer: that group spun.
				if (value.size() != kWaitGroupCount && value.size() != kWaitGroupCount - 1)
					return std::nullopt;
				for (size_t g = 0; g < value.size(); g++)
				{
					if (value[g] != 's' && value[g] != 'S')
						return std::nullopt;
					plan.waits[g] = value[g] == 'S' ? Wait::Sleep : Wait::Spin;
				}
				seen |= 1u << 3;
			}
			else
			{
				const std::optional<u32> bits = ParseHex(value);
				if (!bits)
					return std::nullopt;
				const std::optional<u64> mask = MaskOfBits(*bits, classes);
				if (!mask)
					return std::nullopt;
				if (name == "helpers")
				{
					plan.helper_mask = *mask;
					seen |= 1u << 4;
				}
				else
				{
					const auto it = std::find_if(kMaskNames.begin(), kMaskNames.end(), [&](const char* n) { return name == n; });
					if (it == kMaskNames.end())
						return std::nullopt;
					const size_t i = static_cast<size_t>(it - kMaskNames.begin());
					plan.masks[i] = *mask;
					seen |= 1u << (5 + i);
				}
			}
			if (!ok)
				return std::nullopt;
		}
		if (seen != (1u << (5 + kThreadCount)) - 1)
			return std::nullopt;
		return plan;
	}

	namespace
	{
		// Unsigned numbers separated by `sep`, exactly `out.size()` of them.
		template <size_t N>
		bool DecodeNumbers(std::string_view text, char sep, std::array<uint32_t, N>& out)
		{
			const char* p = text.data();
			const char* const end = text.data() + text.size();
			for (size_t i = 0; i < N; i++)
			{
				const auto r = std::from_chars(p, end, out[i]);
				if (r.ec != std::errc() || (i + 1 < N ? (r.ptr == end || *r.ptr != sep) : r.ptr != end))
					return false;
				p = r.ptr + 1;
			}
			return true;
		}

		// "<waits>:<late>/<windows>/<looks missed>/<recent>,<recent>,<recent>[:off] ...", waits in WaitGroup order; nothing
		// when any part does not read, which is what a line of the earlier forms (a spinning count and a stretch first, or
		// fewer numbers) gives.
		SleepCounts DecodeSleepCounts(const std::string& value)
		{
			std::istringstream in(value);
			std::string word;
			SleepCounts c;
			while (in >> word)
			{
				const size_t colon = word.find(':');
				if (colon != kWaitGroupCount || word.substr(0, colon).find_first_not_of("sS") != std::string::npos)
					return {};
				SleepEntry e;
				for (size_t g = 0; g < kWaitGroupCount; g++)
					e.waits[g] = word[g] == 'S' ? Wait::Sleep : Wait::Spin;
				const size_t verdict = word.find(':', colon + 1);
				const std::string_view counts = std::string_view(word).substr(colon + 1, verdict - colon - 1);
				const size_t recent = counts.rfind('/');
				std::array<uint32_t, 3> n{};
				const std::string_view v = verdict == std::string::npos ? std::string_view() : std::string_view(word).substr(verdict + 1);
				if (recent == std::string_view::npos || !DecodeNumbers(counts.substr(0, recent), '/', n) ||
					!DecodeNumbers(counts.substr(recent + 1), ',', e.recent) || n[0] > n[1] ||
					std::find(e.waits.begin(), e.waits.end(), Wait::Sleep) == e.waits.end() || (verdict != std::string::npos && v != "off"))
					return {};
				e.asleep = {n[0], n[1]};
				e.misses = n[2];
				e.verdict = v == "off" ? SleepVerdict::Off : SleepVerdict::Undecided;
				c.sleeps.push_back(e);
			}
			return c;
		}
	} // namespace

	StoredRecord ReadStoredRecord(const SettingsInterface& si, const std::string& signature, const std::vector<ProcessorClass>& classes)
	{
		StoredRecord record;
		const std::string kept_key = std::string(kKeptPrefix) + signature;
		const std::string forced_prefix = std::string(kForcedPrefix) + signature + ".";
		const std::string rejected_prefix = std::string(kRejectedPrefix) + signature + ".";
		const std::string undecided_prefix = std::string(kUndecidedPrefix) + signature + ".";
		const std::string sleep_key = std::string(kSleepPrefix) + signature;
		const std::string iop_work_key = std::string(kIopWorkPrefix) + signature;
		for (const auto& [key, value] : si.GetKeyValueList(kRecordSection))
		{
			if (key == kept_key)
			{
				if (const std::optional<Plan> p = DecodePlan(value, classes))
					record.kept = StandingMasks(*p, classes);
			}
			else if (StartsWith(key, forced_prefix.c_str()))
			{
				const std::optional<Limits> limits = DecodeForced(std::string_view(key).substr(forced_prefix.size()));
				const std::optional<Plan> p = DecodePlan(value, classes);
				if (limits && p)
					record.kept_forced.push_back({*limits, StandingMasks(*p, classes)});
			}
			else if (key == sleep_key)
			{
				record.sleeps = DecodeSleepCounts(value);
			}
			else if (key == iop_work_key)
			{
				if (const std::optional<double> ms = StringUtil::FromChars<double>(value); ms && *ms > 0)
					record.iop_work = *ms / 1e3;
			}
			else if (StartsWith(key, undecided_prefix.c_str()))
			{
				if (const std::optional<Thread> t = SwitchOfName(std::string_view(key).substr(undecided_prefix.size())))
				{
					if (const std::optional<UndecidedSwitch> u = DecodeUndecided(value, *t))
						record.undecided.push_back(*u);
				}
			}
			else if (StartsWith(key, rejected_prefix.c_str()))
			{
				if (const std::optional<Plan> p = DecodePlan(value, classes); p && *p == StandingMasks(*p, classes))
					record.rejected.push_back(*p);
			}
		}
		// A kept plan written before its sleep was ruled off is read with those groups spinning.
		const auto spin_ruled_off = [&record](Plan& kept) {
			for (const SleepEntry& e : record.sleeps.sleeps)
			{
				if (e.verdict == SleepVerdict::Off && std::equal(e.waits.begin(), e.waits.end(), kept.waits.begin(),
														  [](Wait o, Wait k) { return o != Wait::Sleep || k == Wait::Sleep; }))
				{
					for (size_t g = 0; g < kWaitGroupCount; g++)
					{
						if (e.waits[g] == Wait::Sleep)
							kept.waits[g] = Wait::Spin;
					}
				}
			}
		};
		if (record.kept)
			spin_ruled_off(*record.kept);
		for (ForcedPlan& f : record.kept_forced)
			spin_ruled_off(f.plan);
		return record;
	}

	std::optional<Plan> StoredPlanFor(const StoredRecord& record, const Limits& limits, const std::vector<ProcessorClass>& classes)
	{
		for (const ForcedPlan& f : record.kept_forced)
		{
			if (f.limits == limits && PlanAllowedBy(f.plan, limits, classes))
				return f.plan;
		}
		return (record.kept && PlanAllowedBy(*record.kept, limits, classes)) ? record.kept : std::nullopt;
	}

	void WriteKeptPlans(SettingsInterface& si, const std::string& signature, const std::vector<ProcessorClass>& classes, const StoredRecord& record)
	{
		if (record.kept)
			WriteKeptPlan(si, signature, classes, *record.kept, record.iop_work);
		for (const ForcedPlan& f : record.kept_forced)
		{
			si.SetStringValue(kRecordSection, fmt::format("{}{}.{}", kForcedPrefix, signature, EncodeForced(f.limits)).c_str(),
				EncodePlan(f.plan, classes).c_str());
		}
	}

	void WriteKeptPlan(SettingsInterface& si, const std::string& signature, const std::vector<ProcessorClass>& classes, const Plan& plan,
		std::optional<double> iop_work)
	{
		si.SetStringValue(kRecordSection, (std::string(kKeptPrefix) + signature).c_str(), EncodePlan(plan, classes).c_str());
		if (iop_work)
			si.SetStringValue(kRecordSection, (std::string(kIopWorkPrefix) + signature).c_str(), fmt::format("{:.2f}", *iop_work * 1e3).c_str());
	}

	void WriteUndecided(SettingsInterface& si, const std::string& signature, const UndecidedSwitch& entry)
	{
		const char* name = SwitchName(entry.thread);
		if (!name)
			return;
		si.SetStringValue(kRecordSection, fmt::format("{}{}.{}", kUndecidedPrefix, signature, name).c_str(),
			fmt::format("{}/{}/{:.2f} from {:d}{:d}{:d}", entry.sessions, entry.looks, entry.gain_sum * 100.0, entry.from_iop, entry.from_split,
				entry.from_vu1)
				.c_str());
	}

	void RemoveUndecided(SettingsInterface& si, const std::string& signature, Thread thread)
	{
		if (const char* name = SwitchName(thread))
			si.DeleteValue(kRecordSection, fmt::format("{}{}.{}", kUndecidedPrefix, signature, name).c_str());
	}

	void WriteSleepCounts(SettingsInterface& si, const std::string& signature, const SleepCounts& counts)
	{
		std::string text;
		for (const SleepEntry& e : counts.sleeps)
		{
			if (!text.empty())
				text += ' ';
			for (Wait w : e.waits)
				text += w == Wait::Sleep ? 'S' : 's';
			text += fmt::format(":{}/{}/{}/{}{}", e.asleep.late, e.asleep.windows, e.misses, fmt::join(e.recent, ","),
				e.verdict == SleepVerdict::Off ? ":off" : "");
		}
		si.SetStringValue(kRecordSection, (std::string(kSleepPrefix) + signature).c_str(), text.c_str());
	}

	void AddRejectedPlan(SettingsInterface& si, const std::string& signature, const std::vector<ProcessorClass>& classes, const Plan& plan)
	{
		const std::string text = EncodePlan(plan, classes);
		const std::string prefix = std::string(kRejectedPrefix) + signature + ".";
		std::vector<std::pair<size_t, std::string>> found;
		for (const auto& [key, value] : si.GetKeyValueList(kRecordSection))
		{
			if (!StartsWith(key, prefix.c_str()))
				continue;
			if (value == text)
				return;
			size_t index = 0;
			const std::string_view tail = std::string_view(key).substr(prefix.size());
			std::from_chars(tail.data(), tail.data() + tail.size(), index);
			found.emplace_back(index, value);
		}
		std::sort(found.begin(), found.end());
		std::vector<std::string> lines;
		for (auto& f : found)
			lines.push_back(std::move(f.second));
		lines.push_back(text);
		WriteRejected(si, signature, lines);
	}

	void RemoveRejectedPlan(SettingsInterface& si, const std::string& signature, const std::vector<ProcessorClass>& classes, const Plan& plan)
	{
		const std::string prefix = std::string(kRejectedPrefix) + signature + ".";
		std::vector<std::pair<size_t, std::string>> found;
		bool removed = false;
		for (const auto& [key, value] : si.GetKeyValueList(kRecordSection))
		{
			if (!StartsWith(key, prefix.c_str()))
				continue;
			// Compared as read back (ReadStoredRecord), so a line written by an older build, and a loss remembered with a
			// prime, which no line holds, match.
			if (const std::optional<Plan> p = DecodePlan(value, classes); p && StandingMasks(*p, classes) == StandingMasks(plan, classes))
			{
				removed = true;
				continue;
			}
			size_t index = 0;
			const std::string_view tail = std::string_view(key).substr(prefix.size());
			std::from_chars(tail.data(), tail.data() + tail.size(), index);
			found.emplace_back(index, value);
		}
		if (!removed)
			return;
		std::sort(found.begin(), found.end());
		std::vector<std::string> lines;
		for (auto& f : found)
			lines.push_back(std::move(f.second));
		WriteRejected(si, signature, lines);
	}

	std::vector<std::string> DescribeStoredPlans(const SettingsInterface& si)
	{
		std::vector<std::string> lines;
		for (const auto& [key, value] : si.GetKeyValueList(kRecordSection))
		{
			if (!StartsWith(key, kKeptPrefix))
				continue;
			const bool iop = value.find("iop=1") != std::string::npos;
			const bool split = value.find("split=1") != std::string::npos;
			const bool vu1 = value.find("vu1=1") != std::string::npos;
			const auto word = [](bool on) { return on ? std::string(TRANSLATE_SV("AutoTune", "on")) : std::string(TRANSLATE_SV("AutoTune", "off")); };
			lines.push_back(fmt::format(TRANSLATE_FS("AutoTune", "Thread placement for processors {0}: IOP thread {1}, GS split {2}, VU1 thread {3}"),
				key.substr(std::char_traits<char>::length(kKeptPrefix)), word(iop), word(split), word(vu1)));
		}
		// The losses too: a record that holds only those is still a record the reset removes, and the frontends offer the
		// reset only where there is a line to show.
		std::map<std::string, size_t> losses;
		for (const auto& [key, value] : si.GetKeyValueList(kRecordSection))
		{
			if (!StartsWith(key, kRejectedPrefix))
				continue;
			const std::string rest = key.substr(std::char_traits<char>::length(kRejectedPrefix));
			losses[rest.substr(0, rest.rfind('.'))]++;
		}
		for (const auto& [layout, count] : losses)
		{
			lines.push_back(fmt::format(TRANSLATE_FS("AutoTune", "Thread placement for processors {0}: {1} plan(s) tried without benefit"),
				layout, count));
		}
		std::map<std::string, size_t> undecided;
		for (const auto& [key, value] : si.GetKeyValueList(kRecordSection))
		{
			if (!StartsWith(key, kUndecidedPrefix))
				continue;
			const std::string rest = key.substr(std::char_traits<char>::length(kUndecidedPrefix));
			undecided[rest.substr(0, rest.rfind('.'))]++;
		}
		for (const auto& [layout, count] : undecided)
		{
			lines.push_back(fmt::format(TRANSLATE_FS("AutoTune", "Thread placement for processors {0}: {1} switch(es) without a verdict yet"),
				layout, count));
		}
		return lines;
	}
} // namespace Placement

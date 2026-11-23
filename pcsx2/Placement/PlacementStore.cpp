// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Placement/PlacementStore.h"
#include "AutoTune/AutoTuneStore.h"
#include "Host.h"

#include "common/SettingsInterface.h"

#include "fmt/format.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <sstream>

namespace Placement
{
	namespace
	{
		constexpr const char* kKeptPrefix = "Placement.";
		constexpr const char* kRejectedPrefix = "PlacementRejected.";
		constexpr const char* kSpinLatePrefix = "PlacementSpinLate.";
		constexpr const char* kUndecidedPrefix = "PlacementUndecided.";
		constexpr const char* kSleepProbePrefix = "PlacementSleepProbe.";
		constexpr const char* kSleepOffPrefix = "PlacementSleepOff.";
		constexpr const char* kSleepStaysPrefix = "PlacementSleepStays.";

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

		// "sessions/looks/gain sum in percent from <iop><split><vu1>": "2/3/9.75 from 001".
		std::optional<UndecidedSwitch> DecodeUndecided(const std::string& text, Thread thread)
		{
			UndecidedSwitch u;
			u.thread = thread;
			unsigned sessions = 0, looks = 0;
			double sum = 0;
			char from[4] = {};
			int used = 0;
			if (std::sscanf(text.c_str(), "%u/%u/%lf from %3[01]%n", &sessions, &looks, &sum, from, &used) != 4 ||
				static_cast<size_t>(used) != text.size() || std::strlen(from) != 3)
				return std::nullopt;
			u.sessions = sessions;
			u.looks = looks;
			u.gain_sum = sum / 100.0;
			u.from_iop = from[0] == '1';
			u.from_split = from[1] == '1';
			u.from_vu1 = from[2] == '1';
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
			for (const auto& [key, value] : si.GetKeyValueList(AutoTune::kStoreSection))
			{
				if (StartsWith(key, prefix.c_str()))
					si.DeleteValue(AutoTune::kStoreSection, key.c_str());
			}
			for (size_t i = 0; i < lines.size(); i++)
				si.SetStringValue(AutoTune::kStoreSection, fmt::format("{}{}", prefix, i).c_str(), lines[i].c_str());
		}
	} // namespace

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
		// "<spin late>/<spin windows>/<asleep late>/<asleep windows> <kept|trial> <plan>"; empty when any part does not read.
		std::optional<SleepProbeState> DecodeSleepProbe(const std::string& value, const std::vector<ProcessorClass>& classes)
		{
			const size_t sp1 = value.find(' ');
			const size_t sp2 = sp1 == std::string::npos ? std::string::npos : value.find(' ', sp1 + 1);
			if (sp2 == std::string::npos)
				return std::nullopt;
			u32 n[4] = {};
			const char* p = value.data();
			const char* const end = value.data() + sp1;
			for (int i = 0; i < 4; i++)
			{
				const auto r = std::from_chars(p, end, n[i]);
				if (r.ec != std::errc() || (i < 3 ? (r.ptr == end || *r.ptr != '/') : r.ptr != end))
					return std::nullopt;
				p = r.ptr + 1;
			}
			const std::string_view tag = std::string_view(value).substr(sp1 + 1, sp2 - sp1 - 1);
			if ((tag != "kept" && tag != "trial") || n[0] > n[1] || n[2] > n[3])
				return std::nullopt;
			const std::optional<Plan> plan = DecodePlan(value.substr(sp2 + 1), classes);
			if (!plan)
				return std::nullopt;
			SleepProbeState probe;
			probe.plan = *plan;
			probe.kept = tag == "kept";
			probe.spin = SpinLate{n[0], n[1]};
			probe.sleep_late = n[2];
			probe.sleep_windows = n[3];
			return probe;
		}
	} // namespace

	namespace
	{
		// "ssssSs ssSsss": the waits of each plan judged, in WaitGroup order; empty when any entry does not read or has
		// nothing asleep.
		std::vector<std::array<Wait, kWaitGroupCount>> DecodeWaitsList(const std::string& value)
		{
			std::vector<std::array<Wait, kWaitGroupCount>> out;
			std::istringstream in(value);
			std::string word;
			while (in >> word)
			{
				if (word.size() != kWaitGroupCount || word.find_first_not_of("sS") != std::string::npos || word.find('S') == std::string::npos)
					return {};
				std::array<Wait, kWaitGroupCount> waits;
				for (size_t g = 0; g < kWaitGroupCount; g++)
					waits[g] = word[g] == 'S' ? Wait::Sleep : Wait::Spin;
				out.push_back(waits);
			}
			return out;
		}

		std::string EncodeWaitsList(const std::vector<std::array<Wait, kWaitGroupCount>>& list)
		{
			std::string out;
			for (const std::array<Wait, kWaitGroupCount>& waits : list)
			{
				if (!out.empty())
					out += ' ';
				for (Wait w : waits)
					out += w == Wait::Sleep ? 'S' : 's';
			}
			return out;
		}
	} // namespace

	StoredRecord ReadStoredRecord(const SettingsInterface& si, const std::string& signature, const std::vector<ProcessorClass>& classes)
	{
		StoredRecord record;
		const std::string kept_key = std::string(kKeptPrefix) + signature;
		const std::string rejected_prefix = std::string(kRejectedPrefix) + signature + ".";
		const std::string spin_late_key = std::string(kSpinLatePrefix) + signature;
		const std::string undecided_prefix = std::string(kUndecidedPrefix) + signature + ".";
		const std::string sleep_probe_key = std::string(kSleepProbePrefix) + signature;
		const std::string sleep_off_key = std::string(kSleepOffPrefix) + signature;
		const std::string sleep_stays_key = std::string(kSleepStaysPrefix) + signature;
		const bool losses = AutoTune::ReadStoreVersion(si) >= 3;
		for (const auto& [key, value] : si.GetKeyValueList(AutoTune::kStoreSection))
		{
			if (key == kept_key)
			{
				if (const std::optional<Plan> p = DecodePlan(value, classes))
					record.kept = StandingMasks(*p, classes);
			}
			else if (key == spin_late_key)
			{
				// "late/windows"
				const size_t slash = value.find('/');
				u32 late = 0, windows = 0;
				const char* end = value.data() + value.size();
				if (slash != std::string::npos)
				{
					const auto a = std::from_chars(value.data(), value.data() + slash, late);
					const auto b = std::from_chars(value.data() + slash + 1, end, windows);
					if (a.ec == std::errc() && a.ptr == value.data() + slash && b.ec == std::errc() && b.ptr == end && late <= windows)
					{
						record.spin_late = late;
						record.spin_windows = windows;
					}
				}
			}
			else if (key == sleep_probe_key)
			{
				record.sleep_probe = DecodeSleepProbe(value, classes);
			}
			else if (key == sleep_off_key)
			{
				record.sleep_verdicts.off = DecodeWaitsList(value);
			}
			else if (key == sleep_stays_key)
			{
				record.sleep_verdicts.stays = DecodeWaitsList(value);
			}
			else if (StartsWith(key, undecided_prefix.c_str()))
			{
				if (const std::optional<Thread> t = SwitchOfName(std::string_view(key).substr(undecided_prefix.size())))
				{
					if (const std::optional<UndecidedSwitch> u = DecodeUndecided(value, *t))
						record.undecided.push_back(*u);
				}
			}
			else if (losses && StartsWith(key, rejected_prefix.c_str()))
			{
				if (const std::optional<Plan> p = DecodePlan(value, classes); p && *p == StandingMasks(*p, classes))
					record.rejected.push_back(*p);
			}
		}
		// A kept plan written before its sleep was ruled off is read with those groups spinning.
		if (record.kept)
		{
			for (const std::array<Wait, kWaitGroupCount>& off : record.sleep_verdicts.off)
			{
				if (std::equal(off.begin(), off.end(), record.kept->waits.begin(), [](Wait o, Wait k) { return o != Wait::Sleep || k == Wait::Sleep; }))
				{
					for (size_t g = 0; g < kWaitGroupCount; g++)
					{
						if (off[g] == Wait::Sleep)
							record.kept->waits[g] = Wait::Spin;
					}
				}
			}
		}
		return record;
	}

	void WriteKeptPlan(SettingsInterface& si, const std::string& signature, const std::vector<ProcessorClass>& classes, const Plan& plan)
	{
		AutoTune::WriteStoreVersion(si);
		si.SetStringValue(AutoTune::kStoreSection, (std::string(kKeptPrefix) + signature).c_str(), EncodePlan(plan, classes).c_str());
	}

	void WriteUndecided(SettingsInterface& si, const std::string& signature, const UndecidedSwitch& entry)
	{
		const char* name = SwitchName(entry.thread);
		if (!name)
			return;
		AutoTune::WriteStoreVersion(si);
		si.SetStringValue(AutoTune::kStoreSection, fmt::format("{}{}.{}", kUndecidedPrefix, signature, name).c_str(),
			fmt::format("{}/{}/{:.2f} from {:d}{:d}{:d}", entry.sessions, entry.looks, entry.gain_sum * 100.0, entry.from_iop, entry.from_split,
				entry.from_vu1)
				.c_str());
	}

	void RemoveUndecided(SettingsInterface& si, const std::string& signature, Thread thread)
	{
		if (const char* name = SwitchName(thread))
			si.DeleteValue(AutoTune::kStoreSection, fmt::format("{}{}.{}", kUndecidedPrefix, signature, name).c_str());
	}

	void WriteSleepProbe(SettingsInterface& si, const std::string& signature, const std::vector<ProcessorClass>& classes, const SleepProbeState& probe)
	{
		AutoTune::WriteStoreVersion(si);
		si.SetStringValue(AutoTune::kStoreSection, (std::string(kSleepProbePrefix) + signature).c_str(),
			fmt::format("{}/{}/{}/{} {} {}", probe.spin.late, probe.spin.windows, probe.sleep_late, probe.sleep_windows,
				probe.kept ? "kept" : "trial", EncodePlan(probe.plan, classes))
				.c_str());
	}

	void RemoveSleepProbe(SettingsInterface& si, const std::string& signature)
	{
		si.DeleteValue(AutoTune::kStoreSection, (std::string(kSleepProbePrefix) + signature).c_str());
	}

	void WriteSleepVerdicts(SettingsInterface& si, const std::string& signature, const SleepVerdicts& verdicts)
	{
		const auto write = [&](const char* prefix, const std::vector<std::array<Wait, kWaitGroupCount>>& list) {
			const std::string key = std::string(prefix) + signature;
			if (list.empty())
			{
				si.DeleteValue(AutoTune::kStoreSection, key.c_str());
				return;
			}
			AutoTune::WriteStoreVersion(si);
			si.SetStringValue(AutoTune::kStoreSection, key.c_str(), EncodeWaitsList(list).c_str());
		};
		write(kSleepOffPrefix, verdicts.off);
		write(kSleepStaysPrefix, verdicts.stays);
	}

	void WriteSpinLate(SettingsInterface& si, const std::string& signature, u32 late, u32 windows)
	{
		AutoTune::WriteStoreVersion(si);
		si.SetStringValue(AutoTune::kStoreSection, (std::string(kSpinLatePrefix) + signature).c_str(), fmt::format("{}/{}", late, windows).c_str());
	}

	void AddRejectedPlan(SettingsInterface& si, const std::string& signature, const std::vector<ProcessorClass>& classes, const Plan& plan)
	{
		// First: an upgrade from version 2 drops the old losses, which must not be read back below.
		AutoTune::WriteStoreVersion(si);
		const std::string text = EncodePlan(plan, classes);
		const std::string prefix = std::string(kRejectedPrefix) + signature + ".";
		std::vector<std::pair<size_t, std::string>> found;
		for (const auto& [key, value] : si.GetKeyValueList(AutoTune::kStoreSection))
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
		for (const auto& [key, value] : si.GetKeyValueList(AutoTune::kStoreSection))
		{
			if (!StartsWith(key, prefix.c_str()))
				continue;
			// Compared as read back (ReadStoredRecord), so a line written by an older build matches.
			if (const std::optional<Plan> p = DecodePlan(value, classes); p && StandingMasks(*p, classes) == plan)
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

	void DropStoredLosses(SettingsInterface& si)
	{
		for (const auto& [key, value] : si.GetKeyValueList(AutoTune::kStoreSection))
		{
			if (StartsWith(key, kRejectedPrefix))
				si.DeleteValue(AutoTune::kStoreSection, key.c_str());
		}
	}

	std::vector<std::string> DescribeStoredPlans(const SettingsInterface& si)
	{
		std::vector<std::string> lines;
		for (const auto& [key, value] : si.GetKeyValueList(AutoTune::kStoreSection))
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
		for (const auto& [key, value] : si.GetKeyValueList(AutoTune::kStoreSection))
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
		for (const auto& [key, value] : si.GetKeyValueList(AutoTune::kStoreSection))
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

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineModules.h"

#include "Catalog/Json.h"
#include "common/SHA256.h"
#include "DebugTools/PineInspect.h"
#include "IopMem.h"
#include "ps2/BiosTools.h"

#include "fmt/format.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <deque>
#include <iterator>
#include <map>
#include <mutex>
#include <set>

namespace PineDebug::Modules
{
	namespace
	{
		const u8* Data(u32 address, u32 length)
		{
			const auto offset = TranslateRam(BREAKPOINT_IOP, address, length);
			return offset ? iopMem->Main + *offset : nullptr;
		}

		u32 Word(const u8* data)
		{
			u32 word;
			std::memcpy(&word, data, sizeof(word));
			return word;
		}

#ifdef ENABLE_PINE_DEBUGGER
		struct Export
		{
			u32 address;
			u32 offset;
			Library library;
		};

		// loadcore keeps the library tail and head four words before
		// the module chain. Registration replaces the export magic with
		// the link towards the head. A cached module pointer cannot prove
		// which firmware is running after an IOP reset.
		const char* ReadExports(std::vector<Export>& current)
		{
			current.clear();
			const u32 modules = FindList();
			const u8* root = modules >= 16 ? Data(modules - 16, 20) : nullptr;
			if (!root)
				return "unavailable";
			const u32 tail = Word(root);
			const u32 head = Word(root + 4);
			if (!tail && !head)
				return "unavailable";
			if (!tail || !head || head % 4)
				return "incomplete";
			const auto last = TranslateRam(BREAKPOINT_IOP, head, 20);
			if (!last)
				return "unmapped";

			std::vector<Export> result;
			const u32 base = static_cast<u32>(root - iopMem->Main);
			std::map<u32, u32> ends{{base, base + 20}};
			bool loadcore = false;
			for (u32 node = tail; node;)
			{
				if (node % 4 || result.size() == 256)
					return "incomplete";
				const auto offset = TranslateRam(BREAKPOINT_IOP, node, 20);
				if (!offset)
					return "unmapped";
				const u32 link = Word(iopMem->Main + *offset);
				// Use physical byte ranges so aliases, cycles and partially
				// overlapping vectors cannot pass as independent tables.
				const auto next = ends.upper_bound(*offset);
				if ((next != ends.begin() && std::prev(next)->second > *offset) || (*offset == *last) != (link == 0))
					return "incomplete";
				auto library = ReadLibrary(node, true);
				if (!library || !library->padded)
					return "incomplete";
				const u32 end = *offset + 24 + 4 * static_cast<u32>(library->functions.size());
				if (next != ends.end() && next->first < end)
					return "incomplete";
				ends.emplace_hint(next, *offset, end);
				loadcore |= library->name == "loadcore";
				result.push_back({node, *offset, std::move(*library)});
				node = link;
			}
			// Only recognize the boot chain rooted at sysmem with the
			// loader present. Unknown layouts cannot establish membership.
			if (!loadcore || result.back().library.name != "sysmem")
				return "unavailable";
			current.swap(result);
			return nullptr;
		}

		struct Event
		{
			const char* kind;
			u32 address;
			u32 seq = 0;
			u32 previous = 0;
			bool candidate = false;
			std::optional<Library> library;
			std::optional<Module> module;
			bool listed = false;
		};

		// The IOP owner appends only on existing library callbacks. Queries
		// run while the IOP is held. Never take the symbol lock under this lock.
		std::atomic<u32> s_observer{0};
		std::vector<Module> s_last;
		std::map<u32, Library> s_listed;
		std::mutex s_mutex;
		std::deque<Event> s_events;
		u32 s_generation = 1;
		u32 s_next = 1;

		void Append(Event event)
		{
			if (s_next == UINT32_MAX)
				return;
			if (s_events.size() == 512)
				s_events.pop_front();
			event.seq = s_next++;
			s_events.push_back(std::move(event));
		}

		void Expire()
		{
			s_last.clear();
			s_listed.clear();
			for (auto& event : s_events)
				event.listed = event.candidate = false;
		}

		void Retire(Event& event)
		{
			if (event.listed)
			{
				if (const auto offset = TranslateRam(BREAKPOINT_IOP, event.address, 20))
					s_listed.erase(*offset);
				event.listed = false;
			}
			event.candidate = false;
		}

		void Boundary(const char* kind)
		{
			const u32 observer = Observer();
			if (!observer)
				return;
			std::lock_guard lock(s_mutex);
			if (Observer() != observer)
				return;
			Expire();
			Append({kind, 0});
		}

		const char* Refresh(std::vector<Export> live, const char* exports)
		{
			std::vector<Module> snapshot;
			const char* gap = Firmware(snapshot);
			std::map<u32, Library> listed;
			for (auto& entry : live)
				listed.emplace(entry.offset, std::move(entry.library));
			std::set<u32> matched;
			// An evicted moduleSeen row must not be regenerated on every page.
			const bool changed = snapshot != s_last;
			std::map<u32, Module> current;
			std::map<u32, u32> retired;
			if (changed)
			{
				for (const auto& module : snapshot)
					current.emplace(module.node, module);
				// Unloading a module need not erase the export table or its code.
				// Record retired spans independently of event ring eviction.
				for (const auto& old : s_last)
				{
					const auto it = current.find(old.node);
					if (it != current.end() && it->second == old)
						continue;
					const u32 size = old.text + old.data + old.bss;
					if (size)
					{
						const auto base = TranslateRam(BREAKPOINT_IOP, old.address, size);
						if (base)
							retired[*base] = std::max(retired[*base], *base + size);
						else
							retired[0] = UINT32_MAX;
					}
				}
				s_last = std::move(snapshot);
			}
			u32 end = 0;
			for (auto& span : retired)
				span.second = end = std::max(end, span.second);
			const auto expired = [&](u32 pc) {
				const auto offset = TranslateRam(BREAKPOINT_IOP, pc, 4);
				if (!offset)
					return true;
				const auto it = retired.upper_bound(*offset);
				return it != retired.begin() && *offset < std::prev(it)->second;
			};
			std::vector<Event> pending;
			for (auto& event : s_events)
			{
				if (!event.candidate)
					continue;
				if (event.library)
				{
					const auto& functions = event.library->functions;
					const bool gone = !retired.empty() && (expired(event.address) ||
						std::any_of(functions.begin(), functions.end(), expired));
					const auto offset = TranslateRam(BREAKPOINT_IOP, event.address, 20);
					const auto found = offset ? listed.find(*offset) : listed.end();
					if (!gone && found != listed.end() && found->second == *event.library)
					{
						event.listed = true;
						matched.insert(*offset);
						continue;
					}
					if (gone || ReadLibrary(event.address, true) != event.library)
						pending.push_back({gone ? "tableExpired" : "tableChanged", event.address, 0, event.seq});
					else if (event.listed)
						pending.push_back({exports ? "libraryGap" : "libraryMissing", event.address, 0, event.seq});
					else
						continue; // An unconfirmed attempt may still be in progress.
				}
				else
				{
					if (!changed)
						continue;
					const auto found = current.find(event.address);
					if (!gap && found != current.end() && found->second == *event.module)
					{
						current.erase(found);
						continue;
					}
					pending.push_back({gap ? "moduleGap" : "moduleMissing", event.address, 0, event.seq});
				}
				Retire(event);
			}
			for (auto& event : pending)
				Append(std::move(event));
			if (!gap)
			{
				for (auto& [address, module] : current)
					Append({"moduleSeen", address, 0, 0, true, {}, std::move(module)});
			}
			// Snapshot identity outlives the event ring. Paging must not
			// reinsert evicted librarySeen rows and evict the next page.
			for (const auto& entry : live)
			{
				if (matched.contains(entry.offset))
					continue;
				const auto& library = listed.at(entry.offset);
				const auto old = s_listed.find(entry.offset);
				if (old == s_listed.end() || old->second != library)
					Append({"librarySeen", entry.address, 0, 0, true, library, {}, true});
			}
			s_listed = std::move(listed);
			return gap ? gap : "ok";
		}

		std::string Name(std::string name)
		{
			const size_t slash = name.find_last_of("/\\");
			if (slash != std::string::npos)
				name.erase(0, slash + 1);
			for (char& c : name)
				if (c < 32 || c > 126)
					c = '?';
			return name;
		}
#endif
	} // namespace

	u32 FindList()
	{
		const auto* anchor = Data(0x3f0, 4);
		if (!anchor)
			return 0;
		const u32 modes = Word(anchor);
		if (modes < 0x4c || modes % 4)
			return 0;
		const auto* bytes = Data(modes - 0x4c, 0x54);
		if (!bytes)
			return 0;
		// Some firmware revisions have a "PsIIload" marker before
		// the boot mode array. Older versions use a fixed displacement.
		u64 list = modes - 0x10;
		for (u32 offset = 0; offset <= 0x4c; offset += 4)
		{
			const auto* word = bytes + (0x4c - offset);
			if (Word(word) == 0x49497350 && Word(word + 4) == 0x64616f6c)
			{
				list = u64(modes - offset) + 0x28;
				break;
			}
		}
		return list <= UINT32_MAX && Data(static_cast<u32>(list), 4) ? static_cast<u32>(list) : 0;
	}

#ifdef ENABLE_PINE_DEBUGGER
	// A damaged chain cannot establish that a previously seen module disappeared.
	const char* Firmware(std::vector<Module>& current)
	{
		current.clear();
		std::vector<Module> result;
		std::set<u32> seen;
		const u32 address = FindList();
		const u32 root = address ? address : CurrentBiosInformation.iopModListAddr;
		const auto* head = Data(root, 4);
		if (!root || root % 4 || !head)
			return "unavailable";
		for (u32 node = Word(head); node;)
		{
			if (node % 4 || !seen.insert(node).second || result.size() == 256)
				return "incomplete";
			const u8* data = Data(node, 40);
			if (!data)
				return "unmapped";
			Module& module = result.emplace_back();
			module.node = node;
			if (const u32 name = Word(data + 4))
			{
				for (u32 i = 0;; ++i)
				{
					const u8* byte = Data(name, i + 1);
					if (!byte)
						return "unmapped";
					if (!byte[i])
						break;
					if (i == 192)
						return "incomplete";
					module.name.push_back(static_cast<char>(byte[i]));
				}
			}
			module.version = Word(data + 8) & 0xffff;
			module.entry = Word(data + 16);
			module.gp = Word(data + 20);
			module.address = Word(data + 24);
			module.text = Word(data + 28);
			module.data = Word(data + 32);
			module.bss = Word(data + 36);
			const u64 size = u64(module.text) + module.data + module.bss;
			if (size > UINT32_MAX || (size && !module.address) ||
				(module.address && !Data(module.address, size ? static_cast<u32>(size) : 1)) ||
				(module.gp && !Data(module.gp, 1)) ||
				(module.entry && (module.entry % 4 || !Data(module.entry, 4))))
				return "unmapped";
			node = Word(data);
		}
		current.swap(result);
		return nullptr;
	}
#endif

	std::optional<Library> ReadLibrary(u32 address, bool functions)
	{
		const auto* data = Data(address, 20);
		if (!address || address % 4 || !data || Word(data) == 0x41e00000)
			return {};
		const auto* name = reinterpret_cast<const char*>(data + 12);
		Library library{{name, std::find(name, name + 8, '\0')}, data[9], data[8], {}};
		if (library.name.empty())
			return {};
#ifdef ENABLE_PINE_DEBUGGER
		// loadcore compares the full eight-byte field. A truncated display
		// name cannot prove a match when bytes after the first NUL differ.
		library.padded = std::all_of(name + library.name.size(), name + 8, [](char c) { return c == 0; });
#endif
		if (!functions)
			return library;
		for (u32 i = 0; i <= 256; ++i)
		{
			const u32 offset = 20 + i * 4;
			const u8* table = Data(address, offset + 4);
			if (!table)
				return {};
			const u32 pc = Word(table + offset);
			if (!pc)
				break;
			if (i == 256 || pc % 4 || !Data(pc, 4))
				return {};
			library.functions.push_back(pc);
		}
		if (library.functions.empty())
			return {};
		return library;
	}

#ifdef ENABLE_PINE_DEBUGGER
	u32 Observer()
	{
		return s_observer.load(std::memory_order_acquire);
	}

	void Enable()
	{
		std::lock_guard lock(s_mutex);
		s_observer.store(s_generation, std::memory_order_release);
	}

	void Reset()
	{
		std::lock_guard lock(s_mutex);
		s_observer.store(0, std::memory_order_release);
		s_events.clear();
		s_last.clear();
		s_listed.clear();
		s_next = 1;
		if (++s_generation == 0)
			++s_generation;
	}

	void IopReset() { Boundary("iopReset"); }
	void SymbolsCleared() { Boundary("symbolsCleared"); }

	void Observe(u32 observer, u32 address, const std::optional<Library>& library, bool release)
	{
		std::lock_guard lock(s_mutex);
		if (!observer || observer != Observer())
			return;
		Event event{release ? "release" : "register", address};
		event.library = library;
		event.candidate = library && !release;
		if (!library)
			Expire();
		else
		{
			const auto offset = TranslateRam(BREAKPOINT_IOP, address, 20);
			for (auto& prior : s_events)
			{
				if (!prior.candidate || !prior.library)
					continue;
				const auto& old = *prior.library;
				const bool same = old.major == library->major && old.name == library->name;
				// A newer version can coexist with an older table. Neither
				// registration nor release owns another table with its name.
				const bool same_table = offset && offset == TranslateRam(BREAKPOINT_IOP, prior.address, 20);
				if (!release && same && old.minor < library->minor)
				{
					event.kind = "upgrade";
					event.previous = prior.seq;
				}
				if (same_table && (!release || (same && old.minor == library->minor && old.padded && library->padded)))
				{
					Retire(prior);
					event.previous = prior.seq;
				}
			}
		}
		Append(std::move(event));
	}

	static void DescribeLibrary(rapidjson::Value& row, rapidjson::Document::AllocatorType& alloc,
		u32 address, const Library& library)
	{
		row.AddMember("table", rapidjson::Value(fmt::format("{:08x}", address).c_str(), alloc), alloc);
		row.AddMember("name", rapidjson::Value(Name(library.name).c_str(), alloc), alloc);
		row.AddMember("major", static_cast<u32>(library.major), alloc);
		row.AddMember("minor", static_cast<u32>(library.minor), alloc);
		const auto& functions = library.functions;
		if (!functions.empty())
		{
			row.AddMember("count", static_cast<u32>(functions.size()), alloc);
			SHA256Digest hash;
			hash.Update(functions.data(), functions.size() * sizeof(u32));
			row.AddMember("functionsSha256", rapidjson::Value(hash.FinalHex().c_str(), alloc), alloc);
		}
	}

	std::string Libraries(u32 offset, u32 limit)
	{
		if (!limit || limit > 32 || offset > 256)
			return R"({"ok":false,"error":"invalid","effect":"none"})";
		std::lock_guard lock(s_mutex);
		std::vector<Export> live;
		const char* gap = ReadExports(live);
		rapidjson::Document out(rapidjson::kObjectType);
		auto& alloc = out.GetAllocator();
		rapidjson::Value rows(rapidjson::kArrayType);
		u32 next = offset;
		for (; next < live.size() && rows.Size() < limit; ++next)
		{
			rapidjson::Value row(rapidjson::kObjectType);
			DescribeLibrary(row, alloc, live[next].address, live[next].library);
			rows.PushBack(row, alloc);
		}
		out.AddMember("ok", true, alloc);
		out.AddMember("source", "loadcore", alloc);
		out.AddMember("exports", rapidjson::StringRef(gap ? gap : "ok"), alloc);
		out.AddMember("offset", offset, alloc);
		out.AddMember("total", static_cast<u32>(live.size()), alloc);
		out.AddMember("next", next, alloc);
		out.AddMember("more", next < live.size(), alloc);
		out.AddMember("libraries", rows, alloc);
		// Once history is active, a listing is also an observation. Record
		// changes in the whole snapshot, including tables outside this page.
		if (Observer())
			Refresh(std::move(live), gap);
		return Catalog::JsonToString(out);
	}

	std::string Page(u32 offset, u32 limit, u32 generation)
	{
		std::lock_guard lock(s_mutex);
		if (!Observer() || !limit || limit > 32)
			return R"({"ok":false,"error":"invalid","effect":"none"})";
		if (generation != (offset ? s_generation : 0))
			return R"({"ok":false,"error":"stale","effect":"none"})";
		std::vector<Export> live;
		const char* exports = ReadExports(live);
		const auto* firmware = Refresh(std::move(live), exports);
		if (s_next == UINT32_MAX)
			return R"({"ok":false,"error":"quota","effect":"none"})";
		const u32 oldest = s_next - static_cast<u32>(s_events.size());
		if (!offset)
			offset = oldest;
		if (offset < oldest || offset > s_next)
			return R"({"ok":false,"error":"stale","effect":"none"})";

		rapidjson::Document out(rapidjson::kObjectType);
		auto& alloc = out.GetAllocator();
		rapidjson::Value rows(rapidjson::kArrayType);
		for (; offset < s_next && rows.Size() < limit; ++offset)
		{
			const auto& e = s_events[offset - oldest];
			rapidjson::Value row(rapidjson::kObjectType);
			auto put = [&](const char* key, const std::string& value) {
				row.AddMember(rapidjson::StringRef(key), rapidjson::Value(value.c_str(), alloc), alloc);
			};
			row.AddMember("seq", e.seq, alloc);
			put("kind", e.kind);
			row.AddMember("candidate", e.candidate, alloc);
			if (e.previous)
				row.AddMember("previous", e.previous, alloc);
			if (e.module)
			{
				const auto& m = *e.module;
				put("node", fmt::format("{:08x}", e.address));
				put("name", Name(m.name));
				put("addr", fmt::format("{:08x}", m.address));
				put("entry", fmt::format("{:08x}", m.entry));
				put("gp", fmt::format("{:08x}", m.gp));
				row.AddMember("version", m.version, alloc);
				row.AddMember("textSize", m.text, alloc);
				row.AddMember("dataSize", m.data, alloc);
				row.AddMember("bssSize", m.bss, alloc);
			}
			else if (e.library)
			{
				DescribeLibrary(row, alloc, e.address, *e.library);
				row.AddMember("listed", e.listed, alloc);
			}
			else if (e.address || !e.previous)
			{
				if (!e.previous && (std::string_view(e.kind) == "register" || std::string_view(e.kind) == "release"))
					row.AddMember("invalid", true, alloc);
				if (e.address)
					put("address", fmt::format("{:08x}", e.address));
			}
			rows.PushBack(row, alloc);
		}
		out.AddMember("ok", true, alloc);
		out.AddMember("source", "loadcore", alloc);
		out.AddMember("firmware", rapidjson::StringRef(firmware), alloc);
		out.AddMember("exports", rapidjson::StringRef(exports ? exports : "ok"), alloc);
		out.AddMember("partial", true, alloc);
		out.AddMember("generation", s_generation, alloc);
		out.AddMember("oldest", oldest, alloc);
		out.AddMember("lost", oldest - 1, alloc);
		out.AddMember("next", offset, alloc);
		out.AddMember("more", offset < s_next, alloc);
		out.AddMember("events", rows, alloc);
		return Catalog::JsonToString(out);
	}
#endif
} // namespace PineDebug::Modules

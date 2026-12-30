// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/Panel.h"

#include <algorithm>
#include <optional>
#include <utility>

namespace GamePanels
{
	namespace
	{
		struct Profile
		{
			std::string_view serial;
			u32 crc;
			Game game;
			const Panel& panel;
		};

		constexpr Profile PROFILES[] = {
#define PANEL(name, page)
#define DISC(name, serial, crc) {serial, crc, Game::name, name##Panel},
#include "GamePanels/PanelList.h"
#undef PANEL
#undef DISC
		};
	} // namespace

	std::span<const char* const> GameNames()
	{
		static constexpr const char* NAMES[] = {
			"None",
#define PANEL(name, page) #name,
#define DISC(name, serial, crc)
#include "GamePanels/PanelList.h"
#undef PANEL
#undef DISC
		};
		return NAMES;
	}

	Game Identify(std::string_view serial, u32 crc)
	{
		for (const Profile& profile : PROFILES)
		{
			if (profile.crc == crc && profile.serial == serial)
				return profile.game;
		}
		return Game::None;
	}

	const Panel* FindPanel(Game game)
	{
		for (const Profile& profile : PROFILES)
		{
			if (profile.game == game)
				return &profile.panel;
		}
		return nullptr;
	}

	Frame Sample(Game game, std::span<const u8> memory, bool hardcore, s32 last_scene)
	{
		Frame frame{};
		const Panel* panel = FindPanel(game);
		if (hardcore || !panel)
			return frame;
		if (panel->side_by_side)
			frame[Scene] = last_scene;
		// A reader that gives up half way must not leave values behind.
		if (memory.size() < MEMORY_SIZE || !panel->read(Memory{memory.first(MEMORY_SIZE)}, frame))
			frame = {};
		else
			frame[Valid] = 1;
		frame[Id] = static_cast<s32>(game);
		return frame;
	}

	std::vector<Switch> FixedSwitches(const Memory& m, std::span<const Switch> words)
	{
		std::vector<Switch> switches(words.begin(), words.end());
		for (Switch& s : switches)
		{
			const u32 value = m.Read(s.address) & s.bits;
			if (value != s.shown && value != s.hidden)
				return {};
			s.marked = value == s.hidden;
		}
		return switches;
	}

	bool OwnDisplay::Update(Game game, std::span<u8> memory, u32 items, bool hardcore)
	{
		if (hardcore)
			items = 0;
		if (!items && m_taken.empty() && !m_look_for_marks)
			return false;
		const Panel* panel = FindPanel(game);
		if (!panel || !panel->switches || memory.size() < MEMORY_SIZE)
			return false;
		const Memory m{memory.first(MEMORY_SIZE)};
		const std::vector<Switch> switches = panel->switches(m);
		if (!switches.empty())
			m_look_for_marks = false;

		std::optional<bool> readable;
		const auto has_gauges = [&]() {
			if (!readable)
			{
				Frame frame{};
				readable = panel->readable ? panel->readable(m) : panel->read(m, frame);
			}
			return *readable;
		};
		bool wrote = false;
		const auto write = [&](u32 address, u32 bits, u32 value) {
			const u32 word = m.Read(address), changed = (word & ~bits) | value;
			std::memcpy(memory.data() + address, &changed, sizeof(changed));
			wrote |= changed != word;
		};
		const auto turn = [&](const Switch& s, u32 value) {
			write(s.address, s.bits, value);
			for (const Nudge& n : s.nudges)
			{
				if (n.address && n.address % sizeof(u32) == 0 && n.address <= MEMORY_SIZE - sizeof(u32))
					write(n.address, n.bits, n.value);
			}
		};
		const auto is_same = [](const auto& a, const auto& b) { return a.address == b.address && a.bits == b.bits; };

		std::vector<Taken> taken;
		for (const Switch& s : switches)
		{
			// What is read outside of the memory is 0, which can look like something that shows.
			if (s.address % sizeof(u32) || s.address > MEMORY_SIZE - sizeof(u32))
				continue;
			const u32 value = m.Read(s.address) & s.bits;
			bool off = s.marked || (value == s.hidden && std::ranges::any_of(m_taken, [&](const Taken& t) { return is_same(t, s); }));
			if ((items & s.items) == s.items)
			{
				// Also when the game has written its own value again.
				if (value != s.hidden && has_gauges())
				{
					turn(s, s.hidden);
					off = true;
				}
			}
			else if (off)
			{
				turn(s, s.shown);
				off = false;
			}
			if (off)
			{
				const u32 proof = s.proof ? s.proof : s.address;
				taken.push_back({s.items, s.address, s.bits, s.hidden, s.shown, proof, m.Read(proof)});
			}
		}
		// The game can be without a switch that it had before: while it loads something, or because the object is gone.
		for (const Taken& t : m_taken)
		{
			if (std::ranges::any_of(switches, [&](const Switch& s) { return is_same(t, s); }) ||
				(m.Read(t.address) & t.bits) != t.hidden || m.Read(t.proof) != t.proven)
				continue;
			if ((items & t.items) == t.items)
				taken.push_back(t);
			else
				write(t.address, t.bits, t.shown);
		}
		m_taken = std::move(taken);
		return wrote;
	}
} // namespace GamePanels

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Samurai Champloo: Sidetracked, the US disc.

#include "GamePanels/SamuraiChamplooFrame.h"
#include "panels/SamuraiChamploo/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <cmath>

namespace GamePanels
{
	namespace
	{
		// ---- The game's own display ----

		/// The object of all the windows. SHOWN is what the game wants of them, and with SLIDE it moves them out over the edges of the
		/// screen and back in: 1 is in their places.
		constexpr u32 WINDOWS = 0x44c380, SLIDE = 0x4ec, SHOWN = 0x76c, MAP_SHOWN = 0x816;
		constexpr u32 IN_PLACE = 0x3f800000;

		/// As good as 0, but not a value that the game has there by itself.
		constexpr u32 AWAY = 0x35800000;

		/// Notes the moves of the combo window only while they are on the screen. This is the branch around those above its upper edge.
		constexpr u32 ABOVE = 0x1fd524, SKIP_ABOVE = 0x1a00010c;

		std::vector<Switch> ChamplooSwitches(const Memory& m)
		{
			constexpr u32 ALL = 0xffffffff;
			constexpr u32 IN_WINDOWS = Bit(Item::Map) | Bit(Item::Health) | Bit(Item::Weapon) | Bit(Item::Money) | Bit(Item::Score) |
									   Bit(Item::Clock) | Bit(Item::Style) | Bit(Item::Energy);
			const Switch notes[] = {{IN_WINDOWS, ABOVE, ALL, 0, SKIP_ABOVE}};
			std::vector<Switch> switches = FixedSwitches(m, notes);
			const u32 windows = m.Object(WINDOWS);
			if (switches.empty() || !windows)
				return {};
			// While the windows are on their way the game has other values there.
			const Switch slide[] = {{IN_WINDOWS, windows + SLIDE, ALL, AWAY, IN_PLACE}};
			for (const Switch& found : FixedSwitches(m, slide))
				switches.push_back(found);
			return switches;
		}

		// ---- The fight ----

		/// 1 in the pause menu and while the game says what is to be done.
		constexpr u32 HALTED = 0x44c038;

		/// What the gauges show: the game lets them follow the real values.
		constexpr u32 HEALTH = 0x1168, WEAPON = 0xff8, TENSION = 0x140c, COINS = 0xfec, TRICK = 0x1150, SECONDS = 0x1154;
		constexpr u32 PURSE = 0x44c39c, GOLD = 0x20;

		/// The first of the fighters is the player.
		constexpr u32 FIGHTERS = 0x49cca4, MOVE = 0x21bc, FILE = 0x17564;

		/// The moves of the combo window, as the game has just drawn them: number, and place on the screen. The last number is -1.
		constexpr u32 MOVES = 0x1a07560, MOVE_SIZE = 12, MOST_MOVE = 0x1ff;

		/// Each hero has a table of the moves that can follow others: how many, the move before, what follows, and flags.
		struct Hero
		{
			char file[4];
			u32 begin, end;
		};
		constexpr Hero HEROES[] = {{"JIN", 0x41a630, 0x41aee0}, {"MUG", 0x41caf0, 0x41d2d0}, {"WRS", 0x4243d0, 0x424c50}};
		constexpr u32 ENTRY = 16, BEFORE = 4, FOLLOWS = 8, BUTTON = 5, AFTER = 6;

		/// How much of a whole a gauge shows, in thousandths. A value that is not a number is nothing.
		s32 Share(float share)
		{
			return share > 0 ? s32(std::min(share, 1.0f) * 1000 + 0.5f) : 0;
		}

		s32 ButtonOf(u8 mask)
		{
			switch (mask)
			{
				case 0x08:
					return CHAMPLOO_SQUARE;
				case 0x10:
					return CHAMPLOO_TRIANGLE;
				case 0x20:
					return CHAMPLOO_CIRCLE;
				case 0x40:
					return CHAMPLOO_CROSS;
				default:
					return CHAMPLOO_START;
			}
		}

		struct Step
		{
			s32 move, x, y;
			s32 before = -1, button = CHAMPLOO_START;
		};

		void ReadMoves(const Memory& m, const Hero& hero, s32 current, SamuraiChamplooFrame panel)
		{
			std::vector<Step> steps;
			for (u32 at = MOVES; steps.size() < CHAMPLOO_MOST_STEPS; at += MOVE_SIZE)
			{
				const Step step = {m.Read<s32>(at), m.Read<s32>(at + 4), m.Read<s32>(at + 8)};
				if (step.move < 0 || step.move > s32(MOST_MOVE))
					break;
				steps.push_back(step);
			}
			// A move is to the right of the one before it, in the same line or in one below.
			for (size_t i = 1; i < steps.size(); i++)
			{
				for (size_t k = i; k-- > 0 && steps[i].before < 0;)
				{
					const s32 right = steps[i].x - steps[k].x;
					if (right > 5 && right <= 16 && steps[k].y <= steps[i].y)
						steps[i].before = s32(k);
				}
			}
			for (u32 entry = hero.begin; entry < hero.end; entry += ENTRY)
			{
				const s32 from = m.Read<s32>(entry + BEFORE);
				const u32 follows = m.Object(entry + FOLLOWS);
				const s32 button = follows ? ButtonOf(m.Read<u8>(follows + BUTTON)) : CHAMPLOO_START;
				if (button == CHAMPLOO_START)
					continue;
				const s32 to = m.Read<u16>(follows + AFTER) & 0xfff;
				for (Step& step : steps)
				{
					// Two buttons can lead to the same move. Then it is the one that the line goes on with.
					if (step.before >= 0 && step.move == to && steps[step.before].move == from &&
						(step.button == CHAMPLOO_START || button == steps[step.before].button))
						step.button = button;
				}
			}
			panel.steps() = s32(steps.size());
			for (size_t i = 0; i < steps.size(); i++)
			{
				const Step& step = steps[i];
				const s32 right = std::clamp(step.x - steps[0].x, 0, 511), down = std::clamp(step.y - steps[0].y, 0, 511);
				panel.setButton(i, step.button);
				panel.setBefore(i, step.before + 1);
				panel.setStepRight(i, right);
				panel.setStepDown(i, down);
				panel.setCurrent(i, step.move == current);
			}
		}

		// ---- The map ----

		/// The map's window. The game keeps the area's own map as it sends it to the GS: commands with the size, then pixels, and the
		/// same again for the colours.
		constexpr u32 MAP = 0x1c4f700, CENTRE_X = MAP + 0x50, CENTRE_Z = MAP + 0x54, AREA = MAP + 0x70, ANGLE = MAP + 0x1840,
					  PLAYER_X = MAP + 0x1844, PLAYER_Z = MAP + 0x184c;
		constexpr u32 FOE_X = MAP + 0x1cf0, FOE_Z = MAP + 0x1cf8, FOE_THERE = MAP + 0x1de8, FOE_SIZE = 0x2a0;
		constexpr u32 WIDTH = 0x40, HEIGHT = 0x44, PIXELS = 0x70, COLOURS = 0x60;
		constexpr int SIDE = 512, SIDE_BYTES = SIDE * SIDE / 2;

		/// Pixels of the map for a unit of the world, and the same for the marks on it.
		constexpr float MAP_ACROSS = 0.217f, MAP_DOWN = 0.27125f, MARK_ACROSS = 0.22f, MARK_DOWN = 0.28f;

		bool FindArea(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			const u32 area = m.Object(AREA);
			if (!area || m.Read(area + WIDTH) != u32(SIDE) || m.Read(area + HEIGHT) != u32(SIDE) ||
				area + PIXELS + SIDE_BYTES + COLOURS + 64 > memory.size())
				return false;
			texture.pixels = area + PIXELS;
			texture.palette = area + PIXELS + SIDE_BYTES + COLOURS;
			return true;
		}

		/// Tells the maps of the areas apart by some of their lines, for they can be in the same place. 1 without one.
		s32 Stamp(const Memory& m)
		{
			Texture area = {"area", SIDE, SIDE, 4, Layout::Linear, 0, 0};
			if (!FindArea(m.bytes, area))
				return 1;
			u32 stamp = 0;
			for (u32 row = 8; row < u32(SIDE); row += 16)
				stamp = Checksum(m.bytes.subspan(area.pixels.address + row * SIDE / 2, SIDE / 2), stamp);
			return s32(stamp | 2);
		}

		/// In sixteenths of a pixel of the map.
		s32 Fine(float pixels)
		{
			return std::isfinite(pixels) ? s32(std::lrint(std::clamp(pixels, -2000.0f, 2000.0f) * 16)) : 0;
		}

		void ReadMap(const Memory& m, Frame& f)
		{
			SamuraiChamplooFrame panel{f};
			const float x = m.Read<float>(PLAYER_X), z = m.Read<float>(PLAYER_Z), angle = m.Read<float>(ANGLE);
			panel.map() = 1;
			panel.across() = Fine(SIDE / 2 + (x - m.Read<float>(CENTRE_X)) * MAP_ACROSS);
			panel.down() = Fine(SIDE / 2 + (z - m.Read<float>(CENTRE_Z)) * MAP_DOWN);
			panel.angle() = std::isfinite(angle) ? s32(std::lrint(std::remainder(angle, 6.2831855f) * 57.29578f)) : 0;
			for (u32 i = 0; i < CHAMPLOO_MOST_FOES; i++)
			{
				const u32 foe = i * FOE_SIZE;
				if (!(m.Read(FOE_THERE + foe) & 1))
					continue;
				const s32 right = Fine((m.Read<float>(FOE_X + foe) - x) * MARK_ACROSS), down = Fine((m.Read<float>(FOE_Z + foe) - z) * MARK_DOWN);
				const u32 index = panel.nearby()++;
				panel.setFoeRight(index, right);
				panel.setFoeDown(index, down);
			}
		}

		// ---- One reading ----

		bool ReadChamploo(const Memory& m, Frame& f)
		{
			SamuraiChamplooFrame panel{f};
			const u32 windows = m.Object(WINDOWS), player = m.Object(FIGHTERS), purse = m.Object(PURSE);
			if (!windows || !player || !purse || m.Read(HALTED) || m.Read<u8>(windows + SHOWN) != 1)
				return false;
			const auto hero = std::ranges::find_if(HEROES, [&](const Hero& one) { return Word(reinterpret_cast<const u8*>(one.file)) == (m.Read(player + FILE) & 0xffffff); });
			if (hero == std::end(HEROES))
				return false;
			ReadMoves(m, *hero, m.Read<s32>(player + MOVE), panel);
			// There are none while the game loads.
			if (!panel.steps())
				return false;
			panel.hero() = s32(hero - HEROES);
			panel.health() = Share(m.Read<float>(windows + HEALTH));
			panel.weapon() = Share(m.Read<float>(windows + WEAPON));
			panel.tension() = Share(m.Read<float>(windows + TENSION));
			panel.gold() = std::clamp(m.Read<s32>(purse + GOLD), 0, 999999);
			panel.coins() = std::clamp(m.Read<s32>(windows + COINS), 0, 999999);
			panel.trick() = std::clamp(m.Read<s32>(windows + TRICK), 0, 999999);
			panel.seconds() = std::clamp(m.Read<s32>(windows + SECONDS), 0, 999);
			panel.scene() = Stamp(m);
			if (m.Read<u8>(windows + MAP_SHOWN) == 1 && panel.scene() != 1)
				ReadMap(m, f);
			return true;
		}

		constexpr Texture CHAMPLOO_TEXTURES[] = {
			{"jin", 144, 92, 8, Layout::Linear, 0x1abffb0, 0x1ac33d0, 0x91e0de79, 0x863803a8},
			{"mugen", 144, 92, 8, Layout::Linear, 0x1ac3850, 0x1ac6c70, 0xd94af037, 0x40ac5c77},
			{"worso", 144, 92, 8, Layout::Linear, 0x1ac70f0, 0x1aca510, 0x1a467b99, 0x3dcd3d1b},
			{"money", 144, 92, 8, Layout::Linear, 0x1acfef0, 0x1ad3310, 0xc66953d5, 0x905f66fb},
			{"digits", 80, 48, 4, Layout::Linear, 0x1ad7f50, 0x1ad8730, 0xdc9e7d95, 0xaf286d9b},
			{"record", 80, 80, 8, Layout::Linear, 0x1adde70, 0x1adf7d0, 0xff08c096, 0x66864355},
			{"triangle", 64, 64, 8, Layout::Linear, 0x1b46e50, 0x1b47eb0, 0xc5414cfa, 0xfbd07122},
			{"square", 64, 64, 8, Layout::Linear, 0x1b48330, 0x1b49390, 0xff077831, 0x4dd88b36},
			{"circle", 64, 64, 8, Layout::Linear, 0x1b49810, 0x1b4a870, 0x92f83333, 0x9c42efed},
			{"cross", 64, 64, 8, Layout::Linear, 0x1b4acf0, 0x1b4bd50, 0x67aee343, 0x74a5a685},
			{"area", SIDE, SIDE, 4, Layout::Linear, 0, 0, 0, 0, 0, FindArea},
		};
	} // namespace

	constexpr Panel SamuraiChamplooPanel = {
		.read = ReadChamploo,
		.memory = CHAMPLOO_TEXTURES,
		.switches = ChamplooSwitches,
	};
} // namespace GamePanels

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Sonic Riders: Zero Gravity, the US disc.

#include "GamePanels/SonicRidersZeroGravityFrame.h"
#include "panels/SonicRidersZeroGravity/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <cmath>

namespace GamePanels
{
	namespace
	{
		/// The race, its racers with the player as the first, and the display.
		constexpr u32 RACE = 0xaf0e00, RACERS = 0xaf0e04, DISPLAY = 0xaf0e2c;
		constexpr u32 RACER_KIND = 0x69cec0, DISPLAY_KIND = 0x6a87f0;

		// ---- The race ----

		constexpr u32 COURSE = 0x968, LAPS = 0x78c, COUNT = 0x77c, CHARACTERS = 0x758, STATE = 0xcb4, PARTS_SHOWN = 0x960;
		constexpr u32 MINUTES = 0x83c, SECONDS = 0x840, HUNDREDTHS = 0x844;
		constexpr u32 READY = 5, RACING = 8;

		/// What a kind of race has on its display. The game goes by it in each frame, and only when it draws. Survival does without
		/// SHOWS_RINGS: its display is another one, with scores.
		constexpr u32 SHOWS_PLACE = 1, SHOWS_LAP = 4, SHOWS_RINGS = 8, SHOWS_GEAR = 0x10, SHOWS_COURSE = 0x20, SHOWS_PROMPTS = 0xc00;

		// ---- The display ----

		constexpr u32 STEP = 0x10, STEP_SHOWN = 4, HIDES = 0xe4, MAP = 0xf8, CLOCK = 0xfc, SCREENS = 0x110, OPACITY = 0x116;
		constexpr u32 HIDES_PLACE = 2, HIDES_GRAVITY = 4, HIDES_MAP = 8;

		/// The byte that has the clock drawn. The game only ever sets it, when it makes the clock ready, so a clear one was cleared here.
		constexpr u32 CLOCK_STEP = 0, CLOCK_READY = 5, CLOCK_DRAWN = 0x14;

		/// The parts of the display go one by one. These bits are the game's own, and the marks beside them are not used by it:
		/// they stand where the other players of a split screen have theirs, and at the end of a word with no more kinds of parts.
		constexpr u32 RINGS_BITS = SHOWS_RINGS | SHOWS_GEAR | SHOWS_PROMPTS, RINGS_MARK = 0x80000000;

		struct Riders
		{
			u32 race = 0, player = 0, display = 0;
		};

		Riders RidersOf(const Memory& m)
		{
			const Riders all{m.Object(RACE), m.Object(RACERS), m.Object(DISPLAY)};
			const bool are = all.race && all.player && all.display && m.Read(all.player) == RACER_KIND && m.Read(all.display) == DISPLAY_KIND;
			return are ? all : Riders{};
		}

		std::vector<Switch> RidersSwitches(const Memory& m)
		{
			const Riders all = RidersOf(m);
			// With a split screen the marks below are the bits of the other players.
			if (!all.display || m.Read(all.display + SCREENS) != 1)
				return {};
			std::vector<Switch> switches;
			// Each is hidden with the mark, or as the game shows it, whatever the mark is then, or the game hides it and it stays so.
			const auto add = [&](u32 items, u32 address, u32 bits, u32 hidden, u32 own, u32 shown) {
				const u32 now = m.Read(address) & bits;
				if (now == hidden || (now & own) == shown)
					switches.push_back({items, address, bits, hidden, shown, now == hidden});
			};
			const auto hide = [&](u32 items, u32 bit) { add(items, all.display + HIDES, bit * 0x101, bit * 0x101, bit, 0); };
			hide(Bit(Item::Rank) | Bit(Item::Lap), HIDES_PLACE);
			hide(Bit(Item::Speed) | Bit(Item::Energy), HIDES_GRAVITY);
			hide(Bit(Item::Map), HIDES_MAP);
			add(Bit(Item::Money) | Bit(Item::Weapon), all.race + PARTS_SHOWN, RINGS_MARK | RINGS_BITS, RINGS_MARK, RINGS_BITS, RINGS_BITS);
			if (const u32 clock = m.Object(all.display + CLOCK); clock && m.Read(clock + CLOCK_STEP) == CLOCK_READY)
				add(Bit(Item::Clock), clock + CLOCK_DRAWN, 0xff, 0, 0xff, 1);
			return switches;
		}

		// ---- The values ----

		constexpr u32 PRESENT = 0x11a1, ACTION = 0xda0, HIDDEN = 0x10;
		constexpr u32 PLACE = 0xe3f, COURSE_WAY = 0xd78, LAP = 0x3c, SPEED = 0xde4, RINGS = 0xe00, GRAVITY = 0xa7c, GRAVITY_BEFORE = 0xa84, POSITION = 0x2c0;

		/// What his gear can do, in one of two lots.
		constexpr u32 ABLE = 0x440, ABLE_KIND = 0xfc, ABLE_OTHER = 0xcc, ABLE_FIRST = 0x54, ABLE_SECOND = 0xa8, MOST_GRAVITY = 0x34, MOST_RINGS = 0x50;

		/// The parts of the gear: which ones, the one he can pay for now, and whether each was used.
		constexpr u32 GEAR = 0xd70, GEAR_USED = 0x19, GEAR_PARTS = 0xf4, GEAR_READY = 0x100, GEAR_COUNT = 0x108, GEAR_KINDS = 33;
		constexpr u32 OFF_MAP = 0xa4, IS_OFF_MAP = 0x20;

		/// The middle of the map on the screen, half of its size, and the matrix that puts the course there.
		constexpr u32 MAP_X = 4, MAP_Y = 6, MAP_MATRIX = 0x40;
		constexpr float MAP_HALF = 64, NEAR_X = 320 * 1.8111511f, NEAR_Y = 224 * 2.4148684f;

		s32 Share(float value, float most)
		{
			return most > 0 && value > 0 ? s32(std::min(value / most, 1.0f) * 1000 + 0.5f) : 0;
		}

		s32 Whole(float value, s32 most)
		{
			value = std::abs(value) + 0.001f;
			return value < most ? s32(value) : most; // also for one that is not a number
		}

		/// Where a racer is on the course's picture, in tenths of its pixels, with RIDERS_HEAD_FROM for the picture's own corner.
		void ReadHead(const Memory& m, u32 map, u32 racer, u32 character, SonicRidersZeroGravityFrame panel, u32 i)
		{
			const u32 gear = m.Object(racer + GEAR);
			if (!m.Read<u8>(racer + PRESENT) || !gear || m.Read(gear + OFF_MAP) & IS_OFF_MAP)
				return;
			float v[3];
			for (u32 to = 0; to < 3; to++)
			{
				v[to] = m.Read<float>(map + MAP_MATRIX + 0x30 + to * 4);
				for (u32 from = 0; from < 3; from++)
					v[to] += m.Read<float>(racer + POSITION + from * 4) * m.Read<float>(map + MAP_MATRIX + from * 0x10 + to * 4);
			}
			if (!(v[2] < -0.001f))
				return;
			const float x = 320 - NEAR_X * v[0] / v[2] - m.Read<s16>(map + MAP_X) + MAP_HALF;
			const float y = 224 + NEAR_Y * v[1] / v[2] - m.Read<s16>(map + MAP_Y) + MAP_HALF;
			const float across = x * 10 + RIDERS_HEAD_FROM, down = y * 10 + RIDERS_HEAD_FROM;
			if (!(across >= 0 && across < 4096) || !(down >= 0 && down < 4096))
				return;
			panel.setRacer(i, std::min(character, RIDERS_CHARACTERS) % RIDERS_CHARACTERS + 1);
			panel.setAcross(i, u32(across));
			panel.setDown(i, u32(down));
		}

		bool ReadRiders(const Memory& m, Frame& f)
		{
			SonicRidersZeroGravityFrame panel{f};
			const auto [race, player, display] = RidersOf(m);
			if (!display || m.Read<u8>(display + STEP) != STEP_SHOWN || !m.Read<u8>(display + OPACITY) || m.Read(display + SCREENS) != 1)
				return false;
			const u32 state = m.Read(race + STATE), shows = m.Read(race + PARTS_SHOWN);
			if (state < READY || state > RACING || !(shows & (SHOWS_RINGS | RINGS_MARK)) || !m.Read<u8>(player + PRESENT) || m.Read(player + ACTION) & HIDDEN)
				return false;
			const u32 gear = m.Object(player + GEAR), way = m.Object(player + COURSE_WAY), kind = m.Object(player + ABLE + ABLE_KIND);
			const u32 clock = m.Object(display + CLOCK), map = m.Object(display + MAP);
			if (!gear || !way || !kind || !clock || !map)
				return false;
			const u32 able = player + ABLE + (m.Read(kind + ABLE_OTHER) ? ABLE_SECOND : ABLE_FIRST);
			// A part that the game itself hides now is not shown here either.
			const u32 hides = m.Read(display + HIDES);
			const auto shown = [&](u32 bit) { return !(hides & bit) || (hides & bit << 8); };
			const bool racing = state == RACING;

			s32 parts = 0;
			panel.time() = s32(std::min(m.Read(race + MINUTES), 100u) * 6000 + std::min(m.Read(race + SECONDS), 59u) * 100) + Whole(m.Read<float>(race + HUNDREDTHS), 99);
			if (panel.time() >= 600'000)
				panel.time() = 599'999;
			if (shown(HIDES_GRAVITY))
			{
				const float most = m.Read<float>(able + MOST_GRAVITY);
				parts |= RIDERS_HAS_SPEED;
				panel.speed() = Whole(m.Read<float>(player + SPEED) * 216, 999);
				panel.gravity() = Share(m.Read<float>(player + GRAVITY), most);
				panel.gravityBefore() = std::max(Share(m.Read<float>(player + GRAVITY_BEFORE), most), panel.gravity());
			}
			panel.rings() = std::clamp(m.Read<s32>(player + RINGS), 0, 999);
			panel.mostRings() = std::clamp<s32>(m.Read<s16>(able + MOST_RINGS), 0, 999);
			const u32 count = std::min<u32>(m.Read<u8>(gear + GEAR_COUNT), RIDERS_GEAR_PARTS), ready = m.Read(gear + GEAR_READY);
			for (u32 i = 0; i < count; i++)
			{
				const u32 part = m.Read(gear + GEAR_PARTS + i * 4);
				if (part >= GEAR_KINDS)
					continue;
				const bool used = m.Read<u8>(gear + GEAR_USED + i) != 0;
				panel.setPart(i, part + 1);
				panel.setReady(i, !used && ready == i + 1);
				panel.setUsed(i, used);
			}
			if (shown(HIDES_PLACE))
			{
				if (racing && shows & SHOWS_PLACE)
					panel.place() = std::min<s32>(m.Read<u8>(player + PLACE) + 1, 8);
				if (shows & SHOWS_LAP)
				{
					panel.laps() = std::clamp(m.Read<s32>(race + LAPS), 0, 99);
					panel.lap() = std::clamp(m.Read<s32>(way + LAP), 0, panel.laps());
				}
			}
			if (racing && shows & SHOWS_COURSE && shown(HIDES_MAP))
			{
				parts |= RIDERS_HAS_MAP;
				for (u32 i = 0; i < std::min(m.Read(race + COUNT), RIDERS_RACERS); i++)
				{
					const u32 racer = m.Object(RACERS + i * 4);
					if (racer && m.Read(racer) == RACER_KIND)
						ReadHead(m, map, racer, m.Read<u8>(race + CHARACTERS + i * 4) & 0x1f, panel, i);
				}
			}
			panel.parts() = parts;
			// Each course has a picture of its own.
			panel.scene() = s32((race * 31 ^ display ^ m.Read(race + COURSE) << 24) & 0x7fffffff) | 1;
			return true;
		}

		// ---- The pictures ----

		/// The game has its pictures in lists: one for the display, and one for the course with its map as the first.
		constexpr u32 SHEETS = 0xaf1c88, COURSE_SHEETS = 0xaf1c8c, FIRST = 8, EACH = 0x50, SIZE = 0xc, FORM = 0x18, DATA = 0x30;
		constexpr u32 EIGHT_BITS = 0x13, COLOURS = 0x400;

		template <u32 LIST, u32 AT>
		bool FindSheet(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			const u32 list = m.Object(LIST), entry = list + FIRST + AT * EACH;
			if (!list || AT >= m.Read(list) || m.Read(entry + SIZE) != u32(texture.height << 16 | texture.width) || (m.Read(entry + FORM) >> 20 & 0x3f) != EIGHT_BITS)
				return false;
			const u32 data = m.Object(entry + DATA);
			if (!data)
				return false;
			texture.palette = data;
			texture.pixels = data + COLOURS;
			return true;
		}

		constexpr Texture RIDERS_TEXTURES[] = {
			{"display", 256, 256, 8, Layout::Upload, 0, 0, 0x62c45740, 0, 0, FindSheet<SHEETS, 0>},
			{"heads", 128, 128, 8, Layout::Upload, 0, 0, 0x214f7a19, 0, 0, FindSheet<SHEETS, 1>},
			{"places", 256, 256, 8, Layout::Upload, 0, 0, 0xeaca5424, 0, 0, FindSheet<SHEETS, 3>},
			{"gear", 256, 256, 8, Layout::Upload, 0, 0, 0x0da3a843, 0, 0, FindSheet<SHEETS, 5>},
			{"names", 256, 256, 8, Layout::Upload, 0, 0, 0xe3f196d3, 0, 0, FindSheet<SHEETS, 7>},
			{"names 2", 256, 256, 8, Layout::Upload, 0, 0, 0x4712ed66, 0, 0, FindSheet<SHEETS, 8>},
			{"course", 128, 128, 8, Layout::Upload, 0, 0, 0, 0, 0, FindSheet<COURSE_SHEETS, 0>},
		};
	} // namespace

	constexpr Panel SonicRidersPanel = {
		.read = ReadRiders,
		.memory = RIDERS_TEXTURES,
		.switches = RidersSwitches,
	};
} // namespace GamePanels

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Sonic Heroes, the US disc.

#include "GamePanels/SonicHeroesFrame.h"
#include "panels/SonicHeroes/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>

namespace GamePanels
{
	namespace
	{
		// ---- The game's own display ----

		/// The models that the display is made of, by the pointers to them. The game makes them one after the other, so all from the
		/// leader to the blast gauge are the display's, and those of the pause menu, the lives and the signs lie outside.
		constexpr u32 LEADER = 0x477cf0, RING = 0x477ce8, FLIGHT = 0x477cf8, BLAST = 0x477d08;

		/// The drawing goes by the game's own flags. These are its branches around the time, the score and the rings, here always taken.
		/// Then the loop over all models that are to be drawn: with the display's flag off it draws three only, and with that comparison
		/// changed it draws all but those from the leader to the blast gauge.
		std::vector<Switch> HeroesSwitches(const Memory& m)
		{
			constexpr u32 ALL = 0xffffffff;
			constexpr u32 MODELS = Bit(Item::Party) | Bit(Item::Energy) | Bit(Item::Money);
			constexpr Switch CODE[] = {
				{Bit(Item::Clock), 0x2b3b50, ALL, 0x10000131, 0x14400131, true},
				{Bit(Item::Score), 0x2b4024, ALL, 0x10000060, 0x14400060, true},
				{Bit(Item::Money), 0x2b377c, ALL, 0x100000cb, 0x144000cb, true},
				{MODELS, 0x2b35d8, ALL, 0x00000000, 0x1440000b, true}, // nop
				{MODELS, 0x2b35e0, ALL, 0x8f82b580, 0x8f82b5bc, true}, // lw v0, LEADER
				{MODELS, 0x2b35e4, ALL, 0x0222102b, 0x12220007, true}, // sltu v0, s1, v0
				{MODELS, 0x2b35e8, ALL, 0x14400007, 0x00000000, true}, // bne v0, zero, draw
				{MODELS, 0x2b35ec, ALL, 0x8f82b598, 0x8f82b5c4, true}, // lw v0, BLAST
				{MODELS, 0x2b35f0, ALL, 0x0051102b, 0x12220004, true}, // sltu v0, v0, s1
				{MODELS, 0x2b35f4, ALL, 0x10400006, 0x00000000, true}, // beq v0, zero, next
				{MODELS, 0x2b35fc, ALL, 0x00000000, 0x16220004, true}, // nop
			};
			const u32 first = m.Object(LEADER), last = m.Object(BLAST);
			const auto within = [&](u32 model) { return first < model && model < last; };
			if (!first || !within(m.Object(RING)) || !within(m.Object(FLIGHT)))
				return {};
			return FixedSwitches(m, CODE);
		}

		// ---- When there is a display ----

		constexpr u32 MODE = 0x4cddb8, IN_PLAY = 5;

		/// The stage, over a pointer. The bonus stages and those of the emeralds count time down and have a display of their own.
		constexpr u32 STAGE = 0x4cdde0, NUMBER = 4;

		/// The game's flags, a byte each. The display is drawn while none of the first is set, and all of it only with both of the last.
		/// Two players share the screen with other places for everything.
		constexpr u32 FLAGS = 0x477df0;
		constexpr u32 NO_DISPLAY[] = {5, 6, 7, 8, 9, 10, 0x18, 0x1e, 0x22}, HAS_MODELS = 0x1a, HAS_NUMBERS = 0x1b;
		/// The scene that runs now, or -1.
		constexpr u32 IN_SCENE = 0x40;

		bool HasDisplay(const Memory& m)
		{
			const u32 flags = m.Object(FLAGS), stage = m.Object(STAGE);
			if (m.Read(MODE) != IN_PLAY || !flags || !stage || m.Read<s32>(flags + IN_SCENE) >= 0)
				return false;
			const u32 number = m.Read(stage + NUMBER);
			if ((number >= 0x28 && number < 0x32) || (number >= 0x50 && number < 0x5a))
				return false;
			return m.Read<u8>(flags + HAS_MODELS) && m.Read<u8>(flags + HAS_NUMBERS) &&
				   std::ranges::none_of(NO_DISPLAY, [&](u32 flag) { return m.Read<u8>(flags + flag) != 0; });
		}

		// ---- The values ----

		constexpr u32 SCORE = 0x4de0b0, RINGS = 0x4de080, MINUTES = 0x477d7c, SECONDS = 0x477d80, FIELDS = 0x477d84;

		/// 0 while it fills up, 1 when the blast is ready, then 2 and 3 while it goes on, and 4 at the end.
		constexpr u32 BLAST_STATE = 0x4de0e0, CHARGE = 0x4de0f0, REMAINS = 0x4de100;

		/// The player's team. Its levels are in the order speed, fly, power, and everything else is in the order speed, power, fly.
		constexpr u32 TEAM = 0x4cdc40, TEAM_NUMBER = 0x478050, TEAM_NAME = 0x462bd8, FORMATION = 0x148, LEVELS = 0x208;
		constexpr u32 LEVEL_OF[] = {0, 2, 1};

		/// The object of the emblems, with a bit for each hero that cannot take the lead now.
		constexpr u32 EMBLEMS = 0x4ddea0, SIGNS = 0x74;

		/// The object of the ring around the flying hero, whether it is there, and how much of the flight is used up.
		constexpr u32 METER = 0x4ddef0, METER_SHOWN = 0x3c, USED = 0x34;

		/// In thousandths. A value that is not a number is nothing.
		s32 Share(float share)
		{
			return share > 0 ? s32(std::min(share, 1.0f) * 1000 + 0.5f) : 0;
		}

		bool ReadHeroes(const Memory& m, Frame& f)
		{
			SonicHeroesFrame panel{f};
			if (!HasDisplay(m))
				return false;
			const u32 team = m.Object(TEAM), emblems = m.Object(EMBLEMS), meter = m.Object(METER);
			const u32 number = m.Read(TEAM_NUMBER), formation = team ? m.Read(team + FORMATION) : 3;
			if (!emblems || !meter || formation > 2 || number > 3 || m.Read(team) != TEAM_NAME)
				return false;
			panel.scene() = s32(number + 1); // the heads are those of the team
			const s64 score = s64(m.Read<s32>(SCORE)) + m.Read<s32>(SCORE + 4) + m.Read<s32>(SCORE + 8);
			panel.score() = s32(std::clamp<s64>(score, 0, 99999999));
			panel.rings() = std::clamp(m.Read<s32>(RINGS), 0, 999);
			// The game counts sixtieths and shows hundredths. At the end of its clock it shows 99.
			const s32 minutes = m.Read<u8>(MINUTES), seconds = m.Read<u8>(SECONDS), fields = m.Read<u8>(FIELDS);
			const bool over = minutes == 99 && seconds == 59 && fields == 59;
			panel.time() = (std::min(minutes, 99) * 60 + std::min(seconds, 59)) * 100 + (over ? 99 : std::min(fields, 59) * 5 / 3);
			const u32 blast = m.Read(BLAST_STATE);
			panel.blast() = blast == 1 ? HEROES_READY : blast == 2 || blast == 3 ? HEROES_BURNING : HEROES_CHARGING;
			panel.charge() = blast == 0 ? Share(m.Read<float>(CHARGE) / 100) :
								 blast == 3 ? Share(m.Read<float>(REMAINS)) :
								 blast == 4 ? 0 : 1000;
			panel.leader() = s32(formation);
			for (u32 i = 0; i < 3; i++)
				panel.level(i) = std::min<s32>(m.Read<u8>(team + LEVELS + LEVEL_OF[i]), 3);
			panel.blocked() = s32(m.Read(emblems + SIGNS) >> 4 & 7);
			panel.flight() = m.Read(meter + METER_SHOWN) ? 1000 - Share(m.Read<float>(meter + USED)) : -1;
			return true;
		}

		// ---- The pictures ----

		/// The game keeps the textures of its display in a set, and those of its numbers in another. A set is a ring of entries, each
		/// with its name, and with a pointer to its size and its places.
		constexpr u32 DISPLAY = 0x477cd8, FONT = 0x477d4c, FONT_SET = 0x14;
		constexpr u32 LINK = 8, NAME = 16, NAME_SIZE = 32, MOST = 100;
		constexpr u32 PIXELS = 4, PALETTE = 8, WIDTH = 0xc, HEIGHT = 0x10, DEPTH = 0x14;

		bool FindInSet(const Memory& m, u32 set, Texture& texture)
		{
			if (!set)
				return false;
			const std::string_view name = texture.name;
			const u32 ring = set + LINK;
			u32 at = m.Object(ring);
			for (u32 i = 0; i < MOST && at && at != ring; i++, at = m.Object(at))
			{
				const u32 entry = at - LINK;
				u32 same = 0;
				while (same < name.size() && m.Read<u8>(entry + NAME + same) == u8(name[same]))
					same++;
				if (same < name.size() || m.Read<u8>(entry + NAME + same))
					continue;
				const u32 raster = m.Object(entry);
				if (!raster || m.Read<s32>(raster + WIDTH) != texture.width || m.Read<s32>(raster + HEIGHT) != texture.height ||
					m.Read<s32>(raster + DEPTH) != texture.depth)
					return false;
				texture.pixels = m.Object(raster + PIXELS);
				texture.palette = texture.depth == 32 ? 0 : m.Object(raster + PALETTE);
				return texture.pixels.address != 0;
			}
			return false;
		}

		bool FindShown(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			return FindInSet(m, m.Object(DISPLAY), texture);
		}

		bool FindNumbers(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			const u32 font = m.Object(FONT);
			return font && FindInSet(m, m.Object(font + FONT_SET), texture);
		}

		constexpr Texture HEROES_TEXTURES[] = {
			{"fchg_001", 16, 16, 8, Layout::Upload32, 0, 0, 0xf51c407e, 0, 0, FindShown},
			{"fchg_003", 16, 16, 8, Layout::Upload32, 0, 0, 0x8a6ee9a9, 0, 0, FindShown},
			{"fchg_007", 64, 64, 8, Layout::Upload32, 0, 0, 0x147aeb62, 0, 0, FindShown},
			{"fchg_009", 64, 64, 8, Layout::Upload32, 0, 0, 0x411caad1, 0, 0, FindShown},
			{"fchg_011", 64, 64, 8, Layout::Upload32, 0, 0, 0xf3bcee93, 0, 0, FindShown},
			// The heads of power, flight and speed. Each team has its own.
			{"fchg_013", 64, 64, 8, Layout::Upload32, 0, 0, 0, 0, 0, FindShown},
			{"fchg_015", 64, 64, 8, Layout::Upload32, 0, 0, 0, 0, 0, FindShown},
			{"fchg_017", 64, 64, 8, Layout::Upload32, 0, 0, 0, 0, 0, FindShown},
			{"flymeter_005", 128, 128, 8, Layout::Upload32, 0, 0, 0xacbb1ba9, 0, 0, FindShown},
			{"nofchg_001", 64, 64, 4, Layout::Upload, 0, 0, 0x314d4f53, 0, 0, FindShown},
			{"ring_001", 32, 32, 4, Layout::Upload, 0, 0, 0x2617c611, 0, 0, FindShown},
			{"sfa_001", 128, 16, 32, Layout::Linear, 0, 0, 0x2a07e8dd, 0, 0, FindShown},
			{"sfa_003", 128, 16, 32, Layout::Linear, 0, 0, 0x7bc49a2e, 0, 0, FindShown},
			{"sfa_005", 8, 8, 32, Layout::Linear, 0, 0, 0xb81c0f70, 0, 0, FindShown},
			{"sfa_007", 64, 8, 32, Layout::Linear, 0, 0, 0xdd47f0ec, 0, 0, FindShown},
			{"sfa_011", 32, 16, 32, Layout::Linear, 0, 0, 0x9b4025b8, 0, 0, FindShown},
			{"sfa_015", 16, 16, 32, Layout::Linear, 0, 0, 0x2769c926, 0, 0, FindShown},
			{"a", 128, 128, 32, Layout::Linear, 0, 0, 0xb5f638c0, 0, 0, FindNumbers},
		};
	} // namespace

	constexpr Panel SonicHeroesPanel = {
		.read = ReadHeroes,
		.memory = HEROES_TEXTURES,
		.switches = HeroesSwitches,
	};
} // namespace GamePanels

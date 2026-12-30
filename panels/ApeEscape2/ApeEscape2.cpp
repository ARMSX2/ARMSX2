// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Ape Escape 2, the US disc.

#include "panels/ApeEscape2/Layout.h"
#include "GamePanels/Panel.h"

#include <string_view>

namespace GamePanels
{
	namespace
	{
		// ---- The game's own display ----

		/// The game has a window for its display. A handle leads to a window by its number, as long as the entry has the same
		/// number and the game's sign for one that is in use.
		constexpr u32 WINDOW = 0x48cc70, OBJECTS = 0x5c2f30, HANDLES = 0x5c4f30, MOST_HANDLES = 0x800, IN_USE = 0x73277469; // "it's"
		constexpr u32 WINDOW_MEMORY = 0x50, WINDOW_PROCEDURE = 0x60, DISPLAY_PROCEDURE = 0x245bf0;

		/// Of the window's memory. The game multiplies the light of all of the display with the second factor of these, and has never
		/// anything else than 1 in it.
		constexpr u32 IS_OPEN = 0x18, SHOWS_COOKIES = 0x1c4, LIGHT = 0x1cc, GADGET_LIGHT = 0x1d0, PAUSE_LIGHT = 0x1d4, OTHER_LIGHT = 0x1d8;
		/// The game shows the cookies only for 1, and has 0 to hide them. They go with a 2, which tells ours from the game's. There is no
		/// such value for the light, which can be anything.
		constexpr u32 COOKIES_ON = 1, COOKIES_TAKEN = 2, ONE = 0x3f800000;

		constexpr u32 SignOf(u32 number) { return HANDLES + number * 16 + 8; }

		u32 ByHandle(const Memory& m, u32 number, u32 sign)
		{
			if (!number || number >= MOST_HANDLES || sign != IN_USE)
				return 0;
			return m.Read(HANDLES + number * 16) == number && m.Read(SignOf(number)) == IN_USE ? m.Object(OBJECTS + number * 4) : 0;
		}

		/// What the display keeps for itself, or 0 while there is none, and the word that says that this memory is in use.
		struct Display
		{
			u32 at = 0, sign = 0;
		};

		Display DisplayOf(const Memory& m)
		{
			const u32 window = ByHandle(m, m.Read(WINDOW), m.Read(WINDOW + 8));
			if (!window || m.Read(window + WINDOW_PROCEDURE) != DISPLAY_PROCEDURE)
				return {};
			const u32 number = m.Read(window + WINDOW_MEMORY);
			return {ByHandle(m, number, IN_USE), SignOf(number)};
		}

		std::vector<Switch> ApeSwitches(const Memory& m)
		{
			constexpr u32 ALL = 0xffffffff, AWAY = 0x40a00000; // five screens off
			/// Where the counters are that only show now and then. The pause menu has places of its own for them.
			constexpr Switch COUNTERS[] = {
				{Bit(Item::Money), 0x52d788, ALL, AWAY, 0x3ed70a3d},
				{Bit(Item::Party), 0x52d87c, ALL, AWAY, 0x3df5c28f},
				{Bit(Item::Goal), 0x52d890, ALL, AWAY, 0x3f5c28f5},
			};
			const auto [display, sign] = DisplayOf(m);
			if (!display)
				return {};
			std::vector<Switch> switches = FixedSwitches(m, COUNTERS);
			if (switches.empty())
				return {};
			const u32 cookies = m.Read(display + SHOWS_COOKIES) & 0xffff, light = m.Read(display + GADGET_LIGHT);
			if (cookies == COOKIES_ON || cookies == COOKIES_TAKEN)
				switches.push_back({Bit(Item::Health), display + SHOWS_COOKIES, 0xffff, COOKIES_TAKEN, COOKIES_ON, cookies == COOKIES_TAKEN, sign});
			if (light == ONE || light == 0)
				switches.push_back({Bit(Item::Weapon), display + GADGET_LIGHT, ALL, 0, ONE, light == 0, sign});
			return switches;
		}

		// ---- The player and the level ----

		constexpr u32 PLAYS = 0x3b20d4, IS_PLAYING = 3, HALTED = 0x3b2104, CHARACTER = 0x3e0664, LIVES = 0x3e0668, HEALTH = 0x3e066c, COINS = 0x3e0670;
		constexpr s32 HEALTH_OF_COOKIE = 10, MOST_HEALTH = s32(APE_ESCAPE_COOKIES) * HEALTH_OF_COOKIE, MOST_LIVES = 99, MOST_COINS = 999;

		/// The gadgets by the buttons, and which of them is in hand.
		constexpr u32 GADGETS = 0x4d4d1c, IN_HAND = 0x4d4d2c;

		/// The levels have a record each, with 0 for a kind of place without monkeys.
		constexpr u32 LEVEL = 0x3b2118, LEVELS = 0x536468, LEVEL_SIZE = 0x30, LEVEL_KIND = 4, MOST_LEVELS = 47, BASE = 1, TRAINER = 30;

		/// What the game counted last. It leaves that as it is in places without monkeys.
		constexpr u32 MONKEYS_LEFT = 0x53c0c8, MONKEY_FACE = 0x53c0c4;
		constexpr s32 MOST_MONKEYS = 99;

		bool HasMonkeys(const Memory& m)
		{
			const u32 level = m.Read(LEVEL), levels = m.Object(LEVELS);
			return levels && level < MOST_LEVELS && level != BASE && level != TRAINER && m.Read(levels + level * LEVEL_SIZE + LEVEL_KIND) != 0;
		}

		bool ReadApes(const Memory& m, Frame& f)
		{
			const u32 display = DisplayOf(m).at;
			if (!display || m.Read(PLAYS) != IS_PLAYING || (m.Read(HALTED) & 3) != 0 || m.Read(display + IS_OPEN) != 1)
				return false;
			for (const u32 light : {LIGHT, PAUSE_LIGHT, OTHER_LIGHT})
			{
				if (!(m.Read<float>(display + light) > 0))
					return false;
			}
			const s32 health = m.Read<s32>(HEALTH), lives = m.Read<s32>(LIVES), coins = m.Read<s32>(COINS), character = m.Read<s32>(CHARACTER);
			const u32 hand = m.Read(IN_HAND);
			if (health < 0 || health > MOST_HEALTH || lives < 0 || lives > MOST_LIVES || coins < 0 || coins > MOST_COINS || hand >= APE_ESCAPE_BUTTONS)
				return false;
			s32* const out = &f[Points];
			for (u32 i = 0; i < APE_ESCAPE_BUTTONS; i++)
			{
				const u32 gadget = m.Read(GADGETS + i * 4);
				if (gadget > APE_ESCAPE_GADGET_KINDS)
					return false;
				out[APE_ESCAPE_GADGET + i] = s32(gadget);
			}
			out[APE_ESCAPE_HAND] = s32(hand);
			out[APE_ESCAPE_LIVES] = lives;
			out[APE_ESCAPE_COINS] = coins;
			out[APE_ESCAPE_JACKET] = character == 3 || character == 4;
			const u32 cookies = m.Read(display + SHOWS_COOKIES) & 0xffff;
			if (cookies == COOKIES_ON || cookies == COOKIES_TAKEN)
			{
				out[APE_ESCAPE_HAS_COOKIES] = 1;
				out[APE_ESCAPE_COOKIES_WHOLE] = health / HEALTH_OF_COOKIE;
				out[APE_ESCAPE_COOKIE_BROKEN] = health % HEALTH_OF_COOKIE != 0;
			}
			const s32 left = m.Read<s32>(MONKEYS_LEFT), face = m.Read<s32>(MONKEY_FACE);
			if (HasMonkeys(m) && left > 0 && left <= MOST_MONKEYS && face >= 0 && face < s32(APE_ESCAPE_FACES))
			{
				out[APE_ESCAPE_LEFT] = left;
				out[APE_ESCAPE_FACE] = face;
			}
			return true;
		}

		// ---- The pictures ----

		/// The game has a list of its pictures, where each of these always has the same place. An entry starts with the name and has
		/// the address of the file, which is a header, the pixels and then the palette.
		constexpr u32 PICTURES = 0x5e7fb0, PICTURE_SIZE = 0x90, FILE = 0x40, HEADER = 0x50, IS_PICTURE = 0x4d4959, // "YIM"
					  PREFIX = 0x5f6432; // "2d_"
		constexpr u32 FILE_WIDTH = 0x30, FILE_HEIGHT = 0x32, FILE_PALETTE = 0x4c;

		template <u32 ENTRY>
		bool FindPicture(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			const u32 entry = PICTURES + ENTRY * PICTURE_SIZE, file = m.Object(entry + FILE);
			if (!file || m.Read(file) != IS_PICTURE || (m.Read(entry) & 0xffffff) != PREFIX || !m.Text(entry + 3, texture.name))
				return false;
			if (m.Read<u16>(file + FILE_WIDTH) != texture.width || m.Read<u16>(file + FILE_HEIGHT) != texture.height)
				return false;
			if (m.Read(file + FILE_PALETTE) != u32(HEADER + texture.width * texture.height * texture.depth / 8))
				return false;
			texture.pixels = file + HEADER;
			texture.palette = file + m.Read(file + FILE_PALETTE);
			return true;
		}

		constexpr Texture APE_TEXTURES[] = {
			{"biscuit", 256, 256, 8, Layout::Upload, 0, 0, 0, 0, 0, FindPicture<5>},
			{"bisc_paint", 128, 128, 8, Layout::Upload, 0, 0, 0, 0, 0, FindPicture<6>},
			{"life", 128, 64, 8, Layout::Upload, 0, 0, 0, 0, 0, FindPicture<9>},
			{"number_m", 256, 64, 4, Layout::Upload32, 0, 0, 0, 0, 0, FindPicture<20>},
			{"button", 128, 128, 8, Layout::Upload, 0, 0, 0, 0, 0, FindPicture<23>},
			{"pause_remain", 128, 128, 4, Layout::Upload32, 0, 0, 0, 0, 0, FindPicture<27>},
			{"mecha1", 512, 256, 8, Layout::Upload, 0, 0, 0, 0, 0, FindPicture<36>},
			{"mecha7", 256, 128, 8, Layout::Upload, 0, 0, 0, 0, 0, FindPicture<41>},
			{"face_saru", 256, 128, 8, Layout::Upload, 0, 0, 0, 0, 0, FindPicture<51>},
			{"face_col", 256, 128, 8, Layout::Upload, 0, 0, 0, 0, 0, FindPicture<52>},
			{"medal2", 64, 64, 8, Layout::Upload, 0, 0, 0, 0, 0, FindPicture<60>},
		};
	} // namespace

	constexpr Panel ApeEscape2Panel = {
		.read = ReadApes,
		.memory = APE_TEXTURES,
		.switches = ApeSwitches,
	};
} // namespace GamePanels

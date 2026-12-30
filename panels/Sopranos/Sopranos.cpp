// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The Sopranos: Road to Respect, the US disc. All of it is read off the parts of the game's own display.

#include "panels/Sopranos/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <cmath>

namespace GamePanels
{
	namespace
	{
		// ---- What the game draws over its picture ----

		/// Everything that is drawn has an entry in a list, and a part of the display knows its own by number and by a count that
		/// tells one use of the entry from the next.
		constexpr u32 DRAWN = 0x14d4fc0, ENTRIES = DRAWN + 8, ENTRY_SIZE = 0x2c, MOST_ENTRIES = 0xc0;
		constexpr u32 PICTURE_NUMBER = 8, PAGE = 0x1c, USE = 0x24, OWNER = 0x28;
		/// The game draws only the entries of its page 1. It sets the page once, when the entry is made.
		constexpr u32 THE_PAGE = 1, NO_PAGE = 0x8001;
		/// In films and in the pause menu only one layer is drawn, and it is another one than the display's.
		constexpr u32 ONLY_LAYER = DRAWN + 0xcac8, HAS_ONLY_LAYER = DRAWN + 0xcacc, DISPLAY_LAYER = 10;

		constexpr u32 DISPLAY = 0x1a80a20, HAS_COME_IN = DISPLAY + 0x190, ROUNDS = DISPLAY + 0x180;
		constexpr u32 HEALTH = DISPLAY + 0x5360, GLASS = DISPLAY + 0x53b8, LOW_HEALTH = DISPLAY + 0x5410, RESPECT = DISPLAY + 0x5470,
					  LOW_RESPECT = DISPLAY + 0x54c8, STARS = DISPLAY + 0x5528, GUN = DISPLAY + 0x5580, HAS_ROUNDS = DISPLAY + 0x55d8;
		constexpr u32 LOW_FOE = DISPLAY + 0x563c, FOE = DISPLAY + 0x5694, FOE_GLASS = DISPLAY + 0x56ec;
		constexpr u32 ENTRY_OF = 0x24, IS_HIDDEN = 0x3c, SHARE = 0x4c;

		constexpr u32 MONEY = 0x4aa140;
		constexpr s32 MOST_MONEY = 9999999, MOST_ROUNDS = 999, MOST_STARS = 3;

		/// The entry of a part, or 0 while it has none.
		u32 EntryOf(const Memory& m, u32 part)
		{
			const u32 number = m.Read(part + ENTRY_OF), index = number & 0xffff, entry = ENTRIES + index * ENTRY_SIZE;
			return index && index < MOST_ENTRIES && m.Read<u16>(entry + USE) == (number >> 16 & 0xff) && m.Read(entry + OWNER) == part ? entry : 0;
		}

		/// Which picture of a part is shown, or -1 while it is not there.
		s32 PictureOf(const Memory& m, u32 part)
		{
			const u32 entry = EntryOf(m, part);
			return entry && !m.Read(part + IS_HIDDEN) ? m.Read<s32>(entry + PICTURE_NUMBER) : -1;
		}

		bool Shows(const Memory& m, u32 part) { return PictureOf(m, part) >= 0; }

		/// A bar has two pictures, empty and full, and how far it is from one to the next. In thousandths, or -1 without a bar.
		s32 BarOf(const Memory& m, u32 part)
		{
			const s32 picture = PictureOf(m, part);
			const float share = float(picture) + m.Read<float>(part + SHARE);
			return picture >= 0 && share >= 0 && share <= 1 ? s32(std::lround(share * 1000)) : -1;
		}

		std::vector<Switch> SopranosSwitches(const Memory& m)
		{
			constexpr struct
			{
				Item item;
				u32 part;
			} PARTS[] = {
				// These share one glass.
				{Item::Health, GLASS},
				{Item::Health, HEALTH},
				{Item::Health, LOW_HEALTH},
				{Item::Health, RESPECT},
				{Item::Health, LOW_RESPECT},
				{Item::Health, STARS},
				{Item::Health, GUN},
				{Item::Health, HAS_ROUNDS},
				{Item::Foe, FOE_GLASS},
				{Item::Foe, FOE},
				{Item::Foe, LOW_FOE},
			};
			std::vector<Switch> switches;
			for (const auto& [item, part] : PARTS)
			{
				const u32 entry = EntryOf(m, part), page = entry ? m.Read(entry + PAGE) : 0;
				if (page != THE_PAGE && page != NO_PAGE)
					return {};
				switches.push_back({Bit(item), entry + PAGE, 0xffffffff, NO_PAGE, THE_PAGE, page == NO_PAGE, entry + OWNER});
			}
			return switches;
		}

		bool ReadSopranos(const Memory& m, Frame& f)
		{
			const s32 health = BarOf(m, HEALTH), respect = BarOf(m, RESPECT), stars = PictureOf(m, STARS), money = m.Read<s32>(MONEY);
			if (!m.Read(HAS_COME_IN) || (m.Read(HAS_ONLY_LAYER) && m.Read(ONLY_LAYER) != DISPLAY_LAYER) || health < 0 || respect < 0 || stars > MOST_STARS ||
				money < 0 || money > MOST_MONEY)
				return false;
			s32* out = &f[Points];
			out[SOPRANOS_HEALTH] = health;
			out[SOPRANOS_HEALTH_FLASHES] = Shows(m, LOW_HEALTH);
			out[SOPRANOS_RESPECT] = respect;
			out[SOPRANOS_RESPECT_FLASHES] = Shows(m, LOW_RESPECT);
			out[SOPRANOS_STARS] = std::max(stars, 0);
			out[SOPRANOS_HAS_GUN] = Shows(m, GUN);
			out[SOPRANOS_ROUNDS] = Shows(m, HAS_ROUNDS) ? std::clamp(m.Read<s32>(ROUNDS), 0, MOST_ROUNDS) : -1;
			out[SOPRANOS_FOE] = BarOf(m, FOE);
			out[SOPRANOS_FOE_FLASHES] = Shows(m, LOW_FOE);
			out[SOPRANOS_MONEY] = money;
			return true;
		}

		// ---- The pictures ----

		/// A file has a kind and its sides, and behind its head the pixels and then the colours.
		constexpr u32 IS_PICTURE = 0x65, FILE_SIDES = 0x14;

		template <u32 SIDE>
		bool FindFile(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			const u32 file = texture.pixels.address - 0x80;
			return m.Read(file) == IS_PICTURE && m.Read(file + FILE_SIDES) == (SIDE << 16 | SIDE);
		}

		constexpr Texture SOPRANOS_TEXTURES[] = {
			{"sheet", 128, 128, 8, Layout::Linear, 0x51bb80, 0x51fb80, 0, 0, 0, FindFile<128>},
			{"letters", 256, 256, 8, Layout::Linear, 0x4be440, 0x4ce440, 0, 0, 0, FindFile<256>},
		};
	} // namespace

	constexpr Panel SopranosPanel = {
		.read = ReadSopranos,
		.memory = SOPRANOS_TEXTURES,
		.switches = SopranosSwitches,
	};
} // namespace GamePanels

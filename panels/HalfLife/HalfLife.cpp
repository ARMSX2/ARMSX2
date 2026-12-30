// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Half-Life, the US and European discs. Its display is the one of the PC, so its parts have the names they have there.

#include "GamePanels/HalfLifeFrame.h"
#include "panels/HalfLife/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <iterator>
#include <zlib.h>

namespace GamePanels
{
	namespace
	{
		// ---- The game's own display ----

		/// The display. A second player would have another one behind it.
		constexpr u32 HUD = 0x308988, HIDDEN = HUD + 0x48, TITLE = HUD + 0x2a4, CARRIED = HUD + 0x20e4;
		constexpr u32 HEALTH = 0x308a54, SUIT = 0x308b7c, IN_HAND = 0x308a20;
		constexpr u32 PLAYERS = 0x334fb4;
		/// Which menu is open. The one for a pause leaves the display where it is.
		constexpr u32 MENU = 0x331db4, NO_MENU = 0, PAUSE = 5;

		/// Bits of HIDDEN.
		constexpr u32 WITHOUT_ANYTHING = 4, WITHOUT_HEALTH = 8;

		/// The highest bit of CARRIED is for the suit, without which there is no display. The others are for the weapons.
		constexpr u32 HAS_SUIT = 0x80000000;

		/// The weapons by their number, and the rounds he has by their kind.
		constexpr u32 WEAPONS = 0x302a60, WEAPON = 0x170, ROUNDS = 0x3058f0, KINDS = 32;

		/// The branches that leave out the numbers of the health, of the suit, and of the rounds, taken always.
		constexpr Switch SWITCHES[] = {
			{Bit(Item::Health), 0x118d5c, ~0u, 0x10000096, 0x10400096},
			{Bit(Item::Energy), 0x115928, ~0u, 0x100000ea, 0x10c000ea},
			{Bit(Item::Ammunition), 0x1132ec, ~0u, 0x1000fffd, 0x1040fffd},
		};

		std::vector<Switch> HalfLifeSwitches(const Memory& m) { return FixedSwitches(m, SWITCHES); }

		std::vector<Switch> EuropeanSwitches(const Memory& m)
		{
			// The three Draw methods in the European display's class tables. The suit branch must land
			// inside its method. Accept only one complete set with the original spacing, including
			// when a saved state already has some of the numbers hidden.
			constexpr u32 SUIT_DRAW = 0x115a80, NEXT = 0x115e90;
			if (m.Read(0x338aec) != SUIT_DRAW || m.Read(0x338afc) != NEXT ||
				m.Read(0x338ec4) != 0x118d88 || m.Read(0x338a0c) != 0x113370)
				return {};
			constexpr u32 reach = (1 + (SWITCHES[1].shown & 0xffff)) * 4;
			std::vector<Switch> found;
			for (u32 at = SUIT_DRAW; at + reach < NEXT; at += 4)
			{
				if (m.Read(at) != SWITCHES[1].shown && m.Read(at) != SWITCHES[1].hidden)
					continue;
				auto words = std::to_array(SWITCHES);
				for (Switch& word : words)
					word.address += at - SWITCHES[1].address;
				auto match = FixedSwitches(m, words);
				if (match.empty())
					continue;
				if (!found.empty())
					return {};
				found = std::move(match);
			}
			return found;
		}

		// ---- One reading ----

		/// How many rounds of a kind he has, or -1 when there is no such kind.
		// All the display data, including the weapons and player count, starts 0x300 earlier in Europe.
		template <u32 earlier>
		s32 RoundsOf(const Memory& m, u32 kind)
		{
			return kind && kind < KINDS ? std::clamp(m.Read<s32>(ROUNDS - earlier + kind * 4), 0, 9999) : -1;
		}

		template <u32 earlier>
		bool ReadHalfLife(const Memory& m, Frame& f)
		{
			HalfLifeFrame panel{f};
			const u32 menu = m.Read(MENU - earlier), carried = m.Read(CARRIED - earlier);
			if (m.Read(PLAYERS - earlier) > 1 || (menu != NO_MENU && menu != PAUSE) || !(carried & HAS_SUIT) ||
				(m.Read(HIDDEN - earlier) & (WITHOUT_ANYTHING | WITHOUT_HEALTH)) || !(m.Read<float>(TITLE - earlier) <= 0))
				return false;
			const s32 health = m.Read<s32>(HEALTH - earlier), suit = m.Read<s32>(SUIT - earlier);
			if (health < 0 || health > 999 || suit < 0 || suit > 999)
				return false;
			panel.health() = health;
			panel.armour() = suit;
			panel.weapons() = carried & ((1u << HalfLifeFrame::SLOTS) - 2);
			constexpr u32 weapons = WEAPONS - earlier;
			const u32 hand = m.Read(IN_HAND - earlier) - weapons;
			if (hand % WEAPON == 0 && hand / WEAPON < HalfLifeFrame::SLOTS && panel.weapons() >> hand / WEAPON & 1)
				panel.selected() = hand / WEAPON;
			panel.alternate() = panel.selected() ? RoundsOf<earlier>(m, m.Read(weapons + panel.selected() * WEAPON + 0x84)) : -1;
			for (u32 i = 1; i < HalfLifeFrame::SLOTS; i++)
			{
				if (!(panel.weapons() >> i & 1))
					continue;
				const u32 weapon = weapons + i * WEAPON;
				const s32 rounds = RoundsOf<earlier>(m, m.Read(weapon + 0x80)), clip = std::clamp(m.Read<s32>(weapon + 0xa0), -1, 999);
				panel.setLoaded(i, clip);
				panel.setSpare(i, rounds);
				panel.most(i) = std::clamp(m.Read<s32>(weapon + 0x88), 0, 9999);
			}
			return true;
		}

		// ---- The disc ----

		constexpr const char* PACKS[] = {"PAKS/GLOBAL.PAK", "VALVE/VALVE.PAK"};

		/// A part of one of the game's sheets.
		struct Part
		{
			const char *name, *sheet;
			u16 x, y, width, height;
		};

		/// The weapons have two pictures, the second one for the one that is chosen, and one of their rounds, by their number.
		/// The last rounds are the submachine gun's grenades.
		constexpr Part PARTS[] = {
			{"digits", "sprites/640hud7.spz", 0, 0, 240, 24},
			{"cross", "sprites/640hud7.spz", 80, 24, 32, 32},
			{"suit", "sprites/640hud7.spz", 0, 24, 40, 40},
			{"nosuit", "sprites/640hud7.spz", 40, 24, 40, 40},
			{"weapon1", "sprites/640hud1.spz", 0, 0, 170, 45},
			{"weapon2", "sprites/640hud1.spz", 0, 45, 170, 45},
			{"weapon3", "sprites/640hud1.spz", 0, 90, 170, 45},
			{"weapon4", "sprites/640hud1.spz", 0, 135, 170, 45},
			{"weapon7", "sprites/640hud1.spz", 0, 180, 170, 45},
			{"weapon6", "sprites/640hud2.spz", 0, 0, 170, 45},
			{"weapon8", "sprites/640hud2.spz", 0, 45, 170, 45},
			{"weapon9", "sprites/640hud2.spz", 0, 90, 170, 45},
			{"weapon10", "sprites/640hud2.spz", 0, 135, 170, 45},
			{"weapon11", "sprites/640hud2.spz", 0, 180, 170, 45},
			{"weapon12", "sprites/640hud3.spz", 0, 0, 170, 45},
			{"weapon14", "sprites/640hud3.spz", 0, 45, 170, 45},
			{"weapon13", "sprites/640hud3.spz", 0, 90, 170, 45},
			{"weapon15", "sprites/640hud3.spz", 0, 135, 170, 45},
			{"chosen1", "sprites/640hud4.spz", 0, 0, 170, 45},
			{"chosen2", "sprites/640hud4.spz", 0, 45, 170, 45},
			{"chosen3", "sprites/640hud4.spz", 0, 90, 170, 45},
			{"chosen4", "sprites/640hud4.spz", 0, 135, 170, 45},
			{"chosen7", "sprites/640hud4.spz", 0, 180, 170, 45},
			{"chosen6", "sprites/640hud5.spz", 0, 0, 170, 45},
			{"chosen8", "sprites/640hud5.spz", 0, 45, 170, 45},
			{"chosen9", "sprites/640hud5.spz", 0, 90, 170, 45},
			{"chosen10", "sprites/640hud5.spz", 0, 135, 170, 45},
			{"chosen11", "sprites/640hud5.spz", 0, 180, 170, 45},
			{"chosen12", "sprites/640hud6.spz", 0, 0, 170, 45},
			{"chosen14", "sprites/640hud6.spz", 0, 45, 170, 45},
			{"chosen13", "sprites/640hud6.spz", 0, 90, 170, 45},
			{"chosen15", "sprites/640hud6.spz", 0, 135, 170, 45},
			{"rounds2", "sprites/640hud7.spz", 0, 72, 24, 24},
			{"rounds3", "sprites/640hud7.spz", 24, 72, 24, 24},
			{"rounds4", "sprites/640hud7.spz", 0, 72, 24, 24},
			{"rounds6", "sprites/640hud7.spz", 96, 72, 24, 24},
			{"rounds7", "sprites/640hud7.spz", 72, 72, 24, 24},
			{"rounds8", "sprites/640hud7.spz", 120, 72, 24, 24},
			{"rounds9", "sprites/640hud7.spz", 0, 96, 24, 24},
			{"rounds10", "sprites/640hud7.spz", 0, 96, 24, 24},
			{"rounds11", "sprites/640hud7.spz", 24, 96, 24, 24},
			{"rounds12", "sprites/640hud7.spz", 48, 96, 24, 24},
			{"rounds13", "sprites/640hud7.spz", 120, 96, 24, 24},
			{"rounds14", "sprites/640hud7.spz", 72, 96, 24, 24},
			{"rounds15", "sprites/640hud7.spz", 96, 96, 24, 24},
			{"rounds16", "sprites/640hud7.spz", 48, 72, 24, 24},
		};

		/// A pack is compressed as a whole, with its size before it.
		Buffer LoadPack(const SectorReader& read, const char* path)
		{
			constexpr u32 SECTOR = 2048, MOST = 0x1000000;
			const DiscFile file = FindFile(read, path);
			if (!file.sector || file.size < 8 || file.size > MOST)
				return {};
			Buffer packed((file.size + SECTOR - 1) / SECTOR * SECTOR);
			if (!read(file.sector, packed) || Word(&packed[0]) > MOST)
				return {};
			Buffer pack(Word(&packed[0]));
			uLongf size = pack.size();
			if (uncompress(pack.data(), &size, &packed[4], file.size - 4) != Z_OK || size != pack.size())
				return {};
			return pack;
		}

		/// One file of a pack, whose list has a name of up to 56 characters, a place, and a size for each.
		Bytes FindIn(const Buffer& pack, std::string_view name)
		{
			constexpr u32 ROW = 64, NAME = 56;
			const u32 list = pack.size() < 12 ? 0 : Word(&pack[4]), size = list ? Word(&pack[8]) : 0;
			if (!list || std::memcmp(&pack[0], "PACK", 4) || size > pack.size() || list > pack.size() - size)
				return {};
			for (u32 at = list; at + ROW <= list + size; at += ROW)
			{
				const char* text = reinterpret_cast<const char*>(&pack[at]);
				if (std::string_view(text, strnlen(text, NAME)) != name)
					continue;
				const u32 place = Word(&pack[at + NAME]), bytes = Word(&pack[at + NAME + 4]);
				return bytes <= pack.size() && place <= pack.size() - bytes ? Bytes(pack).subspan(place, bytes) : Bytes();
			}
			return {};
		}

		/// The game adds its grey pictures to what is behind them. Here they are white, and the greyer the more transparent.
		bool PublishPart(const Part& part, Bytes sheet, const Publish& publish)
		{
			constexpr u32 COLORS = 0x30, PIXELS = COLORS + 256 * 4;
			if (sheet.size() < PIXELS)
				return false;
			const u32 width = Word(&sheet[0x28]) & 0xffff, height = Word(&sheet[0x28]) >> 16;
			if (width * height > sheet.size() - PIXELS || part.x + part.width > width || part.y + part.height > height)
				return false;
			std::vector<u32> pixels;
			for (u32 y = part.y; y < part.y + part.height; y++)
			{
				for (u32 x = part.x; x < part.x + part.width; x++)
				{
					// The GS wants the second and the third eight of each 32 colours the other way round.
					const u32 color = sheet[PIXELS + y * width + x], at = (color & ~0x18) | (color & 8) << 1 | (color & 16) >> 1;
					pixels.push_back(std::min(sheet[COLORS + at * 4] * 2, 255) << 24 | 0xffffff);
				}
			}
			return publish(part.name, part.width, part.height, -1, pixels);
		}

		bool PublishHalfLife(const SectorReader& read, s32, const Publish& publish)
		{
			Buffer packs[std::size(PACKS)];
			for (u32 i = 0; i < std::size(PACKS); i++)
				packs[i] = LoadPack(read, PACKS[i]);
			return std::ranges::all_of(PARTS, [&](const Part& part) {
				return std::ranges::any_of(packs, [&](const Buffer& pack) { return PublishPart(part, FindIn(pack, part.sheet), publish); });
			});
		}
	} // namespace

	constexpr Panel HalfLifePanel = {
		.read = ReadHalfLife<0>,
		.disc = PublishHalfLife,
		.switches = HalfLifeSwitches,
	};
	constexpr Panel HalfLifeEuropePanel = {
		.read = ReadHalfLife<0x300>,
		.disc = PublishHalfLife,
		.switches = EuropeanSwitches,
	};
} // namespace GamePanels

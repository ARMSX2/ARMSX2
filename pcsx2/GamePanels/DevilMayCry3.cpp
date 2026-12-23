// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Devil May Cry 3: Dante's Awakening, the first US disc.

#include "GamePanels/Panel.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace GamePanels
{
	namespace
	{
		// The first word of an object says what class it is of.
		constexpr u32 PLAY_CLASS = 0x5a7a70, RECORD_CLASS = 0x5a7970, DANTE_CLASS = 0x5a8140, COCKPIT_CLASS = 0x5aba40;

		constexpr u32 SCENE = 0x1caff0c; // a pointer into the object that runs a mission
		constexpr u32 SCENE_IN_PLAY = 0x140; // how far in
		constexpr u32 MISSION = 0x1caff30, MISSIONS = 20;

		constexpr u32 NEEDED = 0x5459c0; // the experience that a style takes for its second and its third level, for each style
		constexpr u32 STYLES = 6;
		constexpr s32 SWORDMASTER = 0, GUNSLINGER = 1;

		// The button for each action, as a bit of the pad's own word. The player can change them.
		constexpr u32 BUTTONS = 0x66671a;
		/// The game's places for them, in the order of DevilControl.
		constexpr u32 CONTROLS[] = {4, 6, 5, 7, 11, 8, 9, 12};

		/// A line in the lists of moves in the game's own menu. The first of each list is the weapon or the style itself.
		struct Line
		{
			u8 sheet, cell; // where the name is in the game's pictures
			u8 more[2];
			u32 number; // of its description
			u32 film;
			u32 condition; // what the player must have for it to be there
		};
		static_assert(sizeof(Line) == 16);

		struct List
		{
			u32 lines, counts; // the lines of the first list, and how many each has
			u32 room; // for the lines of one
		};
		constexpr List WEAPON_MOVES = {0x576420, 0x576400, 14}, STYLE_MOVES = {0x576960, 0x576940, 25};
		static_assert(WEAPON_MOVES.room + STYLE_MOVES.room <= POINT_COUNT - DEVIL_MOVES);
		constexpr u32 MELEE = 5, ARMS = 10; // the numbers of the weapons: first those for melee, then the guns

		/// Where the style of this number comes in the menu.
		constexpr u32 STYLE_LIST[STYLES] = {1, 2, 0, 3, 4, 5};

		/// The weapon that a style's move is for, or -1 when it is for all.
		s32 WeaponOf(u32 condition, s32 style)
		{
			// The numbers of the weapons as items. The game has other things between them.
			constexpr u32 items[ARMS] = {0x16, 0x17, 0x18, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f, 0x21};
			if (condition & 0x8000)
			{
				const auto item = std::ranges::find(items, condition & 0xfff);
				return item != std::end(items) ? static_cast<s32>(item - items) : -1;
			}
			if ((condition & 0x1000) && (condition & 15) < ARMS)
				return condition & 15;
			return style == SWORDMASTER ? 0 : style == GUNSLINGER ? s32(MELEE) : -1;
		}

		/// Adds the moves of a list that the player has. Returns how many, or -1 when it is not the game's list.
		s32 AddMoves(const Memory& m, s32* to, const List& list, u32 index, const auto& has)
		{
			const u32 count = m.Read(list.counts + index * 4);
			if (count < 2 || count > list.room)
				return -1;
			s32 moves = 0;
			for (u32 i = 1; i < count; i++)
			{
				const Line line = m.Read<Line>(list.lines + (index * list.room + i) * sizeof(Line));
				if (line.number < 20000 || line.number >= 21000 || line.sheet >= 64)
					return -1;
				if (has(line.condition))
					to[moves++] = line.number | line.sheet << DEVIL_SHEET | (line.cell & 7) << DEVIL_CELL;
			}
			return moves;
		}

		bool ReadDevilMayCry3(const Memory& m, Frame& f)
		{
			// 1 is play. The menus, the results and loading have other numbers.
			const u32 scene = m.Object(SCENE), play = scene - SCENE_IN_PLAY;
			if (!scene || m.Read(play) != PLAY_CLASS || m.Read<u8>(play + 0x18) != 1)
				return false;
			// The game takes its own display off for these.
			if (m.Read<u8>(scene + 0x9) != 0 || m.Read<u8>(scene + 0xa) != 0)
				return false;
			const u32 record = m.Object(scene + 0x4), dante = m.Object(scene + 0xc);
			const u32 mission = m.Read(MISSION);
			if (m.Read(record) != RECORD_CLASS || m.Read(dante) != DANTE_CLASS || mission - 1 >= MISSIONS)
				return false;

			const float health = m.Read<float>(dante + 0x2ad4), capacity = m.Read<float>(dante + 0x2aa8);
			const float trigger = m.Read<float>(dante + 0x28c4), trigger_cap = m.Read<float>(dante + 0x28c8);
			if (!(health >= 0 && health <= capacity && capacity > 0 && capacity <= 20000) || !(trigger >= 0 && trigger <= trigger_cap && trigger_cap <= 10000))
				return false;

			const u32 style = m.Read<u8>(dante + 0x3c6c), level = m.Read<u8>(dante + 0x3c74);
			if (style >= STYLES || level > 2)
				return false;
			const float experience = m.Read<float>(dante + 0x3c7c), needed = m.Read<float>(NEEDED + style * 8 + std::min(level, 1u) * 4);
			if (!(experience >= 0 && experience <= needed && needed > 0 && needed < 1000000))
				return false;

			const s32 orbs = m.Read<s32>(record + 0x1c);
			if (orbs < 0 || orbs > 9999999)
				return false;

			// The two weapons for melee and the two guns, and which of each two he has in hand. The numbers are signed bytes.
			const u32 melee = m.Read<u8>(dante + 0x3d4a), gun = m.Read<u8>(dante + 0x3d4b);
			if (melee > 1 || gun < 2 || gun > 3)
				return false;
			s32 arms[DEVIL_ARMS];
			for (u32 i = 0; i < DEVIL_ARMS; i++)
			{
				const bool shoots = i >= DEVIL_ARMS / 2;
				const s32 arm = m.Read<s8>(dante + 0x3d4c + i), arm_level = m.Read<s8>(dante + 0x3d6d + i);
				if (arm < -1 || (arm >= 0 && (static_cast<u32>(arm) >= MELEE) != shoots) || arm >= s32(ARMS))
					return false;
				arms[i] = arm;
				f[Points + i] = arm < 0 ? -1 : arm | std::clamp(arm_level, 0, 15) << DEVIL_ARM_LEVEL | (i == melee || i == gun ? DEVIL_IN_HAND : 0);
			}
			if (arms[melee] < 0 || arms[gun] < 0)
				return false;

			// How many he has of the large and the small vital star, the devil star, holy water and the yellow orb.
			constexpr u32 items[DEVIL_ITEMS] = {0x10, 0x11, 0x12, 0x13, 0x06};
			for (u32 i = 0; i < DEVIL_ITEMS; i++)
				f[Points + DEVIL_ARMS + i] = m.Read<u8>(record + 0x20 + items[i]);

			for (u32 i = 0; i < std::size(CONTROLS); i++)
			{
				const u32 button = m.Read<u16>(BUTTONS + CONTROLS[i] * 2);
				if (!std::has_single_bit(button))
					return false;
				f[Controls] |= std::countr_zero(button) << (4 * i);
			}

			// A weapon's moves by what he has bought, and a style's by its level and by the weapon.
			s32* const moves = &f[Points + DEVIL_MOVES];
			const auto bought = [&](u32 condition) {
				const u32 bit = condition & 0xff;
				return !(condition & 0x4000) || (m.Read(dante + 0x29f8 + bit / 32 * 4) >> bit % 32 & 1);
			};
			const auto learned = [&](u32 condition) {
				const s32 weapon = WeaponOf(condition, style);
				return (!(condition & 0x1000) || level >= (condition >> 4 & 15)) && (weapon < 0 || weapon == arms[melee] || weapon == arms[gun]);
			};
			const s32 of_weapon = AddMoves(m, moves, WEAPON_MOVES, arms[melee], bought);
			if (of_weapon < 0)
				return false;
			const s32 of_style = AddMoves(m, moves + of_weapon, STYLE_MOVES, STYLE_LIST[style], learned);
			if (of_style < 0)
				return false;

			// Without any he falls, and the game keeps its own bar until the menu after that.
			f[Health] = static_cast<s32>(std::ceil(health));
			f[Capacity] = std::lround(capacity);
			f[Magic] = std::lround(trigger);
			f[MagicCap] = std::lround(trigger_cap);
			f[Triggered] = m.Read<u8>(dante + 0x28a7) == 1;
			f[Style] = style;
			f[StyleLevel] = level;
			f[Experience] = std::lround(experience);
			f[ExperienceCap] = level < 2 ? std::lround(needed) : 0;
			f[Money] = orbs;
			f[Scene] = mission;
			f[Moves] = of_weapon;
			f[StyleMoves] = of_style;
			return true;
		}

		/// The game's display is made of models. Each has a byte that says whether it is drawn, and the game sets it only when it
		/// loads the model and when it gives it back.
		std::vector<Switch> DevilMayCry3Switches(const Memory& m)
		{
			struct Part
			{
				Item item;
				u32 at;
			};
			constexpr Part parts[] = {
				{Item::Health, 0x6c0}, {Item::Health, 0xcc0}, {Item::Health, 0x12c0}, {Item::Health, 0x18c0}, {Item::Health, 0x1ec0},
				{Item::Health, 0x24c0}, {Item::Magic, 0x2ac0}, {Item::Magic, 0x48c0}, {Item::Magic, 0x4ec0}, {Item::Style, 0x30c0},
				{Item::Money, 0x36c0},
			};
			constexpr u32 PART_CLASS = 0x5a8650;
			const u32 scene = m.Object(SCENE), keeper = scene ? m.Object(scene + 0x18) : 0, cockpit = keeper ? m.Object(keeper + 0x6a8) : 0;
			if (!cockpit || cockpit > MEMORY_SIZE - 0x6000 || m.Read(cockpit) != COCKPIT_CLASS)
				return {};
			std::vector<Switch> switches;
			for (const Part& part : parts)
			{
				const u32 at = cockpit + part.at;
				if (m.Read(at) != PART_CLASS)
					return {};
				// Its model stays where it is as long as the part is the same.
				switches.push_back({Bit(part.item), at + 8, 0x00ff0000, 0, 0x00010000, false, at + 0x24});
			}
			return FixedSwitches(m, switches);
		}

		// The pictures of the game's menus, which it does not have in memory while one plays. Each piece of the disc starts in the
		// sector where the picture's description does.
		constexpr DiscPicture DEVIL_MAY_CRY_3_PICTURES[] = {
			{{1766754, 66640, 0x5d095fc3}, {"names21", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{1751561, 66640, 0xfe2d0a36}, {"names22", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{1758220, 66640, 0x25128772}, {"names23", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{1758255, 66640, 0xa88ae87f}, {"names24", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{1758290, 66640, 0x5c67dec8}, {"names25", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{1758325, 66640, 0x5f3b180d}, {"names26", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{1758360, 66640, 0xe4236b5e}, {"names27", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{1767202, 66640, 0x03ef525b}, {"names34", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{1767482, 66640, 0xcb8fbeb9}, {"names35", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{1767762, 66640, 0x3fd08710}, {"names36", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{1757835, 66640, 0x18143dba}, {"names37", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{1757870, 66640, 0xb4762fb1}, {"names40", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{1757905, 66640, 0x9d0f7f39}, {"names41", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{1757940, 66640, 0x7102ce37}, {"names42", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{1757975, 66640, 0x7a30a681}, {"names43", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{1708291, 67008, 0x2a5a1adb}, {"arm0", 256, 256, 8, Layout::Linear, 0x1c0, 0x101c0}},
			{{1708326, 67008, 0x1d6fdc8b}, {"arm1", 256, 256, 8, Layout::Linear, 0x1c0, 0x101c0}},
			{{1708361, 67008, 0x9b8a2e14}, {"arm2", 256, 256, 8, Layout::Linear, 0x1c0, 0x101c0}},
			{{1708396, 67008, 0x11b51152}, {"arm3", 256, 256, 8, Layout::Linear, 0x1c0, 0x101c0}},
			{{1708431, 67008, 0x2310f215}, {"arm4", 256, 256, 8, Layout::Linear, 0x1c0, 0x101c0}},
			{{1708081, 67008, 0x516977be}, {"arm5", 256, 256, 8, Layout::Linear, 0x1c0, 0x101c0}},
			{{1708116, 67008, 0x156b7135}, {"arm6", 256, 256, 8, Layout::Linear, 0x1c0, 0x101c0}},
			{{1708151, 67008, 0x298cb155}, {"arm7", 256, 256, 8, Layout::Linear, 0x1c0, 0x101c0}},
			{{1708186, 67008, 0x9626de7f}, {"arm8", 256, 256, 8, Layout::Linear, 0x1c0, 0x101c0}},
			{{1708221, 67008, 0xe80238a1}, {"arm9", 256, 256, 8, Layout::Linear, 0x1c0, 0x101c0}},
			{{1702846, 66656, 0x47c90c40}, {"item0", 256, 256, 8, Layout::Linear, 0x60, 0x10060}},
			{{1702923, 66656, 0xc9a19e5f}, {"item1", 256, 256, 8, Layout::Linear, 0x60, 0x10060}},
			{{1703000, 66656, 0x25d8c82f}, {"item2", 256, 256, 8, Layout::Linear, 0x60, 0x10060}},
			{{1703077, 66656, 0x58ef23a6}, {"item3", 256, 256, 8, Layout::Linear, 0x60, 0x10060}},
			{{1702424, 66656, 0x3168bc32}, {"item4", 256, 256, 8, Layout::Linear, 0x60, 0x10060}},
			{{1600441, 17632, 0xb4ca4dcd}, {"style0", 128, 128, 8, Layout::Linear, 0xe0, 0x40e0}},
			{{1600453, 18784, 0x348c31d1}, {"style1", 128, 128, 8, Layout::Linear, 0x560, 0x4560}},
			{{1600428, 18560, 0x9e9dc14f}, {"style2", 128, 128, 8, Layout::Linear, 0x480, 0x4480}},
			{{1600466, 17888, 0xc54b3237}, {"style3", 128, 128, 8, Layout::Linear, 0x1e0, 0x41e0}},
			{{1600478, 19040, 0x454655a9}, {"style4", 128, 128, 8, Layout::Linear, 0x660, 0x4660}},
			{{1600489, 17664, 0x27b09142}, {"style5", 128, 128, 8, Layout::Linear, 0x100, 0x4100}},
			{{1600332, 66864, 0x08a22d31}, {"gauges", 256, 256, 8, Layout::Linear, 0x130, 0x10130}},
			{{1684179, 67632, 0xbb4094ae}, {"buttons", 256, 256, 8, Layout::Linear, 0x430, 0x10430}},
			{{1634915, 34432, 0x3d065d93}, {"styles0", 256, 256, 4, Layout::Linear, 0x640, 0x8640}},
			{{1634932, 34432, 0x168cb6f0}, {"styles3", 256, 256, 4, Layout::Linear, 0x640, 0x8640}},
			{{1634849, 68160, 0x2f0eb614}, {"levels", 256, 256, 8, Layout::Linear, 0x640, 0x10640}},
			{{1705965, 35104, 0x9fc4bcce}, {"brush", 256, 128, 8, Layout::Linear, 0x520, 0x8520}},
			{{1705708, 263680, 0xca9ffa09}, {"ground", 512, 512, 8, Layout::Linear, 0x200, 0x40200}},
		};

		/// The picture that the game shows before each mission, with its number and its name.
		constexpr Extent MISSION_CARDS[MISSIONS] = {
			{1601761, 263248, 0xfb278a97}, {1602809, 263248, 0x8bff4255}, {1603857, 263248, 0x2208e9b2},
			{1604905, 263248, 0xe37fcc53}, {1605953, 263248, 0x5d5c8a56}, {1607001, 263248, 0xc331efee},
			{1608049, 263248, 0x8453a429}, {1609097, 263248, 0x22ffdf7d}, {1610145, 263248, 0x587804ca},
			{1611193, 263248, 0x8368becf}, {1612241, 263248, 0x5af9a040}, {1613289, 263248, 0x63ebbd29},
			{1614337, 263248, 0xa830ee62}, {1615385, 263248, 0x9b020c2b}, {1616433, 263248, 0x50df973f},
			{1617481, 263248, 0xa86cffac}, {1618529, 263248, 0xc742c9bf}, {1619577, 263248, 0x682e6eb1},
			{1620625, 263248, 0xd56be125}, {1621673, 263248, 0x8c2081b5},
		};

		bool PublishCard(const SectorReader& read, s32 scene, const Publish& publish)
		{
			if (scene <= 0 || scene > static_cast<s32>(MISSIONS))
				return true;
			const Buffer data = Read(read, MISSION_CARDS[scene - 1]);
			constexpr Texture card = {"mission", 512, 512, 8, Layout::Linear, 0x50, 0x40050};
			return !data.empty() &&
				   Decode(card, Bytes(data).subspan(card.pixels.address), Bytes(data).subspan(card.palette.address), publish);
		}
	} // namespace

	constexpr Panel DEVIL_MAY_CRY_3_PANEL = {
		.read = ReadDevilMayCry3,
		.memory = {},
		.pictures = DEVIL_MAY_CRY_3_PICTURES,
		.disc = PublishCard,
		.switches = DevilMayCry3Switches,
	};
} // namespace GamePanels

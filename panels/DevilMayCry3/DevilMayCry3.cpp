// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Devil May Cry 3: Dante's Awakening, the original and Special Edition discs in the US and Europe.

#include "GamePanels/DevilMayCry3Frame.h"
#include "panels/DevilMayCry3/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <string>

namespace GamePanels
{
	namespace
	{
		constexpr u32 SCENE_IN_PLAY = 0x140, MISSIONS = 20;
		constexpr u32 STYLES = 6;
		constexpr s32 SWORDMASTER = 0, GUNSLINGER = 1;
		constexpr u32 MELEE = 5, ARMS = 10; // the numbers of the weapons: first those for melee, then the guns

		/// Vergil has three weapons for melee, whose numbers in the game start here, his swords that fly, and one style. The game gives it the
		/// number of one of Dante's, but it comes after his in the menu.
		constexpr u32 VERGILS = 3, VERGILS_FIRST = 11, DARK_SLAYER = 6;
		constexpr u32 VERGILS_IN_HAND = 0x3d4a;
		constexpr u8 VERGILS_SHEETS = 50, SWORDS_SHEET = 53, DARK_SLAYER_SHEET = 54;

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

		/// Where a disc's program has everything.
		struct Program
		{
			// The first word of an object says what class it is of.
			u32 play_class, record_class, dante_class, cockpit_class, part_class;
			u32 scene; // a pointer into the object that runs a mission, SCENE_IN_PLAY far in
			u32 mission;
			u32 needed; // the experience that a style takes for its second and its third level, for each style
			u32 buttons; // for each action, as a bit of the pad's own word. The player can change them.
			List weapon_moves, style_moves;
			u32 cockpit; // the pointer to the game's display, in the object that keeps it
			u32 hands; // which weapon of each two Dante has in hand, and after that the weapons
			/// The number here of the picture that a list starts with, for each weapon and for each style. On the first disc the
			/// lines have the numbers themselves.
			std::array<u8, MELEE> weapon_sheets;
			std::array<u8, STYLES> style_sheets;

			// Vergil's. The first disc does not have him.
			u32 vergil_class;
			List vergil_moves, sword_moves;
		};
		constexpr Program FIRST = {0x5a7a70, 0x5a7970, 0x5a8140, 0x5aba40, 0x5a8650, 0x1caff0c, 0x1caff30, 0x5459c0, 0x66671a,
			{0x576420, 0x576400, 14}, {0x576960, 0x576940, 25}, 0x6a8, 0x3d4a};
		constexpr Program SPECIAL = {0x601f80, 0x601e80, 0x602650, 0x605fe0, 0x602b80, 0x1d0d70c, 0x1d0d730, 0x594850, 0x6c37da,
			{0x5ca2a0, 0x5ca270, 14}, {0x5ca9d0, 0x5ca9a0, 25}, 0x790, 0x3d4d, {22, 21, 23, 25, 26}, {34, 34, 40, 42, 42, 42},
			0x615e70, {0x5ca700, 0x5ca284, 8}, {0x5ca950, 0x5ca894, 5}};
		constexpr Program FIRST_EUROPE = {0x5a9f00, 0x5a9e00, 0x5aa5d0, 0x5aded0, 0x5aaae0, 0x1cb240c, 0x1cb2430, 0x547a40, 0x668c1a,
			{0x5784c0, 0x5784a0, 14}, {0x578a00, 0x5789e0, 25}, FIRST.cockpit, FIRST.hands};
		constexpr Program SPECIAL_EUROPE = {0x6045b0, 0x6044b0, 0x604c80, 0x608610, 0x6051b0, 0x1d1000c, 0x1d10030, 0x5967e0, 0x6c609a,
			{0x5cc790, 0x5cc760, 14}, {0x5ccec0, 0x5cce90, 25}, SPECIAL.cockpit, SPECIAL.hands, SPECIAL.weapon_sheets, SPECIAL.style_sheets,
			0x6184d0, {0x5ccbf0, 0x5cc774, 8}, {0x5cce40, 0x5ccd84, 5}};
		static_assert(FIRST.weapon_moves.room + FIRST.style_moves.room <= DevilMayCry3Frame::MOVE_COUNT);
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
		s32 AddMoves(const Memory& m, DevilMayCry3Frame panel, u32 first, const List& list, u32 index, u32 sheets, const auto& has, u32 numbers = 0)
		{
			const u32 count = m.Read(list.counts + index * 4);
			if (count < 2 || count > list.room)
				return -1;
			s32 moves = 0;
			for (u32 i = 1; i < count; i++)
			{
				const Line line = m.Read<Line>(list.lines + (index * list.room + i) * sizeof(Line));
				const u32 sheet = sheets + line.sheet;
				if (line.number < 20000 || line.number >= 21000 || sheet >= 64)
					return -1;
				if (has(line.condition))
				{
					panel.setMoveNumber(first + moves, line.number + numbers);
					panel.setSheet(first + moves, sheet);
					panel.setCell(first + moves, line.cell & 7);
					moves++;
				}
			}
			return moves;
		}

		template <const Program& PROGRAM>
		bool ReadDevilMayCry3(const Memory& m, Frame& f)
		{
			DevilMayCry3Frame panel{f};
			// 1 is play. The menus, the results and loading have other numbers.
			const u32 scene = m.Object(PROGRAM.scene), play = scene - SCENE_IN_PLAY;
			if (!scene || m.Read(play) != PROGRAM.play_class || m.Read<u8>(play + 0x18) != 1)
				return false;
			// The game takes its own display off for these.
			if (m.Read<u8>(scene + 0x9) != 0 || m.Read<u8>(scene + 0xa) != 0)
				return false;
			const u32 record = m.Object(scene + 0x4), dante = m.Object(scene + 0xc);
			const u32 mission = m.Read(PROGRAM.mission);
			const bool vergil = PROGRAM.vergil_class && m.Read(dante) == PROGRAM.vergil_class;
			if (m.Read(record) != PROGRAM.record_class || !(vergil || m.Read(dante) == PROGRAM.dante_class) || mission - 1 >= MISSIONS)
				return false;

			const float health = m.Read<float>(dante + 0x2ad4), capacity = m.Read<float>(dante + 0x2aa8);
			const float trigger = m.Read<float>(dante + 0x28c4), trigger_cap = m.Read<float>(dante + 0x28c8);
			if (!(health >= 0 && health <= capacity && capacity > 0 && capacity <= 20000) || !(trigger >= 0 && trigger <= trigger_cap && trigger_cap <= 10000))
				return false;

			const u32 style = m.Read<u8>(dante + 0x3c6c), level = m.Read<u8>(dante + 0x3c74);
			if (style >= STYLES || level > 2)
				return false;
			const float experience = m.Read<float>(dante + 0x3c7c), needed = m.Read<float>(PROGRAM.needed + style * 8 + std::min(level, 1u) * 4);
			if (!(experience >= 0 && experience <= needed && needed > 0 && needed < 1000000))
				return false;

			const s32 orbs = m.Read<s32>(record + 0x1c);
			if (orbs < 0 || orbs > 9999999)
				return false;

			// The numbers of the weapons are signed bytes.
			s32 arms[DEVIL_ARMS];
			u32 melee = 0, gun = 0;
			if (vergil)
			{
				melee = m.Read<u8>(dante + VERGILS_IN_HAND);
				if (melee >= VERGILS)
					return false;
				for (u32 i = 0; i < VERGILS; i++)
				{
					if (m.Read<u8>(dante + PROGRAM.hands + 2 + i) != VERGILS_FIRST + i)
						return false;
					panel.setArmNumber(i, DEVIL_VERGILS_ARMS + i);
					panel.setInHand(i, i == melee);
				}
				panel.setArmNumber(VERGILS, DEVIL_VERGILS_ARMS + VERGILS);
				panel.setInHand(VERGILS, true);
			}
			else
			{
				// The two for melee and the two guns, and which of each two he has in hand.
				melee = m.Read<u8>(dante + PROGRAM.hands);
				gun = m.Read<u8>(dante + PROGRAM.hands + 1);
				if (melee > 1 || gun < 2 || gun > 3)
					return false;
				for (u32 i = 0; i < DEVIL_ARMS; i++)
				{
					const bool shoots = i >= DEVIL_ARMS / 2;
					const s32 arm = m.Read<s8>(dante + PROGRAM.hands + 2 + i), arm_level = m.Read<s8>(dante + 0x3d6d + i);
					if (arm < -1 || (arm >= 0 && (static_cast<u32>(arm) >= MELEE) != shoots) || arm >= s32(ARMS))
						return false;
					arms[i] = arm;
					if (arm < 0)
						panel.arm(i) = -1;
					else
					{
						panel.setArmNumber(i, arm);
						panel.setArmLevel(i, std::clamp(arm_level, 0, 15));
						panel.setInHand(i, i == melee || i == gun);
					}
				}
				if (arms[melee] < 0 || arms[gun] < 0)
					return false;
			}

			// How many he has of the large and the small vital star, the devil star, holy water and the yellow orb.
			constexpr u32 items[DEVIL_ITEMS] = {0x10, 0x11, 0x12, 0x13, 0x06};
			for (u32 i = 0; i < DEVIL_ITEMS; i++)
				panel.itemCount(i) = m.Read<u8>(record + 0x20 + items[i]);

			for (u32 i = 0; i < std::size(CONTROLS); i++)
			{
				const u32 button = m.Read<u16>(PROGRAM.buttons + CONTROLS[i] * 2);
				if (!std::has_single_bit(button))
					return false;
				panel.setButton(i, std::countr_zero(button));
			}

			// A weapon's moves by what he has bought, and a style's by its level and by the weapon.
			const auto bought = [&](u32 condition) {
				const u32 bit = condition & 0xff;
				return !(condition & 0x4000) || (m.Read(dante + 0x29f8 + bit / 32 * 4) >> bit % 32 & 1);
			};
			const auto learned = [&](u32 condition) {
				const s32 weapon = vergil ? -1 : WeaponOf(condition, style);
				return (!(condition & 0x1000) || level >= (condition >> 4 & 15)) && (weapon < 0 || weapon == arms[melee] || weapon == arms[gun]);
			};
			const s32 of_weapon = vergil ? AddMoves(m, panel, 0, PROGRAM.vergil_moves, melee, VERGILS_SHEETS, bought, DEVIL_VERGILS_NUMBERS) :
										   AddMoves(m, panel, 0, PROGRAM.weapon_moves, arms[melee], PROGRAM.weapon_sheets[arms[melee]], bought);
			if (of_weapon < 0)
				return false;
			s32 of_style;
			if (vergil)
			{
				// His flying swords are no style, but the page has room for them there.
				of_style = AddMoves(m, panel, of_weapon, PROGRAM.style_moves, DARK_SLAYER, DARK_SLAYER_SHEET, learned, DEVIL_VERGILS_NUMBERS);
				const s32 of_swords =
					of_style < 0 ? -1 : AddMoves(m, panel, of_weapon + of_style, PROGRAM.sword_moves, 0, SWORDS_SHEET, bought, DEVIL_VERGILS_NUMBERS);
				if (of_swords < 0)
					return false;
				of_style += of_swords;
			}
			else
			{
				const u32 list = STYLE_LIST[style];
				of_style = AddMoves(m, panel, of_weapon, PROGRAM.style_moves, list, PROGRAM.style_sheets[list], learned);
				if (of_style < 0)
					return false;
			}

			// Without any he falls, and the game keeps its own bar until the menu after that.
			panel.health() = static_cast<s32>(std::ceil(health));
			panel.capacity() = std::lround(capacity);
			panel.magic() = std::lround(trigger);
			panel.magicCap() = std::lround(trigger_cap);
			panel.triggered() = m.Read<u8>(dante + 0x28a7) == 1;
			panel.style() = vergil ? DARK_SLAYER : style;
			panel.styleLevel() = level;
			panel.experience() = std::lround(experience);
			panel.experienceCap() = level < 2 ? std::lround(needed) : 0;
			panel.money() = orbs;
			panel.scene() = mission;
			panel.moves() = of_weapon;
			panel.styleMoves() = of_style;
			return true;
		}

		/// The game's display is made of models. Each has a byte that says whether it is drawn, and the game sets it only when it
		/// loads the model and when it gives it back.
		template <const Program& PROGRAM>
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
			const u32 scene = m.Object(PROGRAM.scene), keeper = scene ? m.Object(scene + 0x18) : 0, cockpit = keeper ? m.Object(keeper + PROGRAM.cockpit) : 0;
			if (!cockpit || cockpit > MEMORY_SIZE - 0x6000 || m.Read(cockpit) != PROGRAM.cockpit_class)
				return {};
			std::vector<Switch> switches;
			for (const Part& part : parts)
			{
				const u32 at = cockpit + part.at;
				if (m.Read(at) != PROGRAM.part_class)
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

		/// In the order of the disc: going back and forth on one costs time.
		constexpr DiscPicture SPECIAL_PICTURES[] = {
			{{1834974, 66864, 0x08a22d31}, {"gauges", 256, 256, 8, Layout::Linear, 0x130, 0x10130}},
			{{1835070, 18704, 0x70b5de79}, {"style2", 128, 128, 8, Layout::Linear, 0x510, 0x4510}},
			{{1835083, 17776, 0x75845486}, {"style0", 128, 128, 8, Layout::Linear, 0x170, 0x4170}},
			{{1835095, 18928, 0x6ae1fd64}, {"style1", 128, 128, 8, Layout::Linear, 0x5f0, 0x45f0}},
			{{1835108, 18032, 0x1d8e2910}, {"style3", 128, 128, 8, Layout::Linear, 0x270, 0x4270}},
			{{1835120, 19184, 0xd083eba5}, {"style4", 128, 128, 8, Layout::Linear, 0x6f0, 0x46f0}},
			{{1835131, 17808, 0xbe590d61}, {"style5", 128, 128, 8, Layout::Linear, 0x190, 0x4190}},
			{{1835320, 18704, 0x656d7930}, {"style6", 128, 128, 8, Layout::Linear, 0x510, 0x4510}},
			{{1868525, 68160, 0x2f0eb614}, {"levels", 256, 256, 8, Layout::Linear, 0x640, 0x10640}},
			{{1868591, 34432, 0x3d065d93}, {"styles0", 256, 256, 4, Layout::Linear, 0x640, 0x8640}},
			{{1868608, 34432, 0x168cb6f0}, {"styles3", 256, 256, 4, Layout::Linear, 0x640, 0x8640}},
			{{1918488, 67632, 0xbb4094ae}, {"buttons", 256, 256, 8, Layout::Linear, 0x430, 0x10430}},
			{{1936369, 66656, 0x3168bc32}, {"item4", 256, 256, 8, Layout::Linear, 0x60, 0x10060}},
			{{1936791, 66656, 0x47c90c40}, {"item0", 256, 256, 8, Layout::Linear, 0x60, 0x10060}},
			{{1936868, 66656, 0xc9a19e5f}, {"item1", 256, 256, 8, Layout::Linear, 0x60, 0x10060}},
			{{1936945, 66656, 0x25d8c82f}, {"item2", 256, 256, 8, Layout::Linear, 0x60, 0x10060}},
			{{1937022, 66656, 0x58ef23a6}, {"item3", 256, 256, 8, Layout::Linear, 0x60, 0x10060}},
			{{1940466, 263680, 0xca9ffa09}, {"ground", 512, 512, 8, Layout::Linear, 0x200, 0x40200}},
			{{1940723, 35104, 0x9fc4bcce}, {"brush", 256, 128, 8, Layout::Linear, 0x520, 0x8520}},
			{{1942842, 67008, 0x516977be}, {"arm5", 256, 256, 8, Layout::Linear, 0x1c0, 0x101c0}},
			{{1942877, 67008, 0x156b7135}, {"arm6", 256, 256, 8, Layout::Linear, 0x1c0, 0x101c0}},
			{{1942912, 67008, 0x298cb155}, {"arm7", 256, 256, 8, Layout::Linear, 0x1c0, 0x101c0}},
			{{1942947, 67008, 0x9626de7f}, {"arm8", 256, 256, 8, Layout::Linear, 0x1c0, 0x101c0}},
			{{1942982, 67008, 0xe80238a1}, {"arm9", 256, 256, 8, Layout::Linear, 0x1c0, 0x101c0}},
			{{1943052, 67008, 0x2a5a1adb}, {"arm0", 256, 256, 8, Layout::Linear, 0x1c0, 0x101c0}},
			{{1943087, 67008, 0x1d6fdc8b}, {"arm1", 256, 256, 8, Layout::Linear, 0x1c0, 0x101c0}},
			{{1943122, 67008, 0x9b8a2e14}, {"arm2", 256, 256, 8, Layout::Linear, 0x1c0, 0x101c0}},
			{{1943157, 67008, 0x11b51152}, {"arm3", 256, 256, 8, Layout::Linear, 0x1c0, 0x101c0}},
			{{1943192, 67008, 0x2310f215}, {"arm4", 256, 256, 8, Layout::Linear, 0x1c0, 0x101c0}},
			{{1987819, 66640, 0xfe2d0a36}, {"names22", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{1987853, 66640, 0x25128772}, {"names23", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{1995810, 66656, 0x196bee96}, {"names40", 256, 256, 8, Layout::Linear, 0x60, 0x10060}},
			{{1995844, 66656, 0x3012be1e}, {"names41", 256, 256, 8, Layout::Linear, 0x60, 0x10060}},
			{{1995913, 66640, 0x7102ce37}, {"names42", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{1995947, 66640, 0x7a30a681}, {"names43", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{1996294, 66640, 0xa88ae87f}, {"names24", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{1996329, 66640, 0x5c67dec8}, {"names25", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{1996363, 66640, 0x5f3b180d}, {"names26", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{1996432, 66640, 0xe4236b5e}, {"names27", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{2006760, 66640, 0x5d095fc3}, {"names21", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{2007610, 66656, 0xaef2937c}, {"names34", 256, 256, 8, Layout::Linear, 0x60, 0x10060}},
			{{2007644, 66656, 0x66927f9e}, {"names35", 256, 256, 8, Layout::Linear, 0x60, 0x10060}},
			{{2007678, 66656, 0x92cd4637}, {"names36", 256, 256, 8, Layout::Linear, 0x60, 0x10060}},
			{{2007712, 66656, 0xb509fc9d}, {"names37", 256, 256, 8, Layout::Linear, 0x60, 0x10060}},
			{{2095913, 263664, 0x39031744}, {"groundv", 512, 512, 8, Layout::Linear, 0x1f0, 0x401f0}},
			{{2097253, 67040, 0x9b7fe6be}, {"arm10", 256, 256, 8, Layout::Linear, 0x1e0, 0x101e0}},
			{{2097288, 67040, 0xb2db9e35}, {"arm11", 256, 256, 8, Layout::Linear, 0x1e0, 0x101e0}},
			{{2097323, 67040, 0xa0be65be}, {"arm12", 256, 256, 8, Layout::Linear, 0x1e0, 0x101e0}},
			{{2097358, 66656, 0xea358929}, {"names50", 256, 256, 8, Layout::Linear, 0x60, 0x10060}},
			{{2097392, 66656, 0x49975d21}, {"names51", 256, 256, 8, Layout::Linear, 0x60, 0x10060}},
			{{2097426, 66656, 0xa3de0307}, {"names52", 256, 256, 8, Layout::Linear, 0x60, 0x10060}},
			{{2097461, 66640, 0x1e49ddbe}, {"names53", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{2097531, 66640, 0x36c64c96}, {"names54", 256, 256, 8, Layout::Linear, 0x50, 0x10050}},
			{{2097913, 67040, 0x34c43e4b}, {"arm13", 256, 256, 8, Layout::Linear, 0x1e0, 0x101e0}},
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

		constexpr Extent SPECIAL_CARDS[MISSIONS] = {
			{1836653, 263248, 0xfb278a97}, {1837701, 263248, 0x8bff4255}, {1838749, 263248, 0x2208e9b2},
			{1839797, 263248, 0xe37fcc53}, {1840845, 263248, 0x5d5c8a56}, {1841893, 263248, 0xc331efee},
			{1842941, 263248, 0x8453a429}, {1843989, 263248, 0x22ffdf7d}, {1845037, 263248, 0x587804ca},
			{1846085, 263248, 0x8368becf}, {1847133, 263248, 0x5af9a040}, {1848181, 263248, 0x63ebbd29},
			{1849229, 263248, 0xa830ee62}, {1850277, 263248, 0x9b020c2b}, {1851325, 263248, 0x50df973f},
			{1852373, 263248, 0xa86cffac}, {1853421, 263248, 0xc742c9bf}, {1854469, 263248, 0x682e6eb1},
			{1855517, 263248, 0xd56be125}, {1856565, 263248, 0x8c2081b5},
		};

		template <const Extent (&CARDS)[MISSIONS]>
		bool PublishCard(const SectorReader& read, s32 scene, const Publish& publish)
		{
			if (scene <= 0 || scene > static_cast<s32>(MISSIONS))
				return true;
			const Buffer data = Read(read, CARDS[scene - 1]);
			constexpr Texture card = {"mission", 512, 512, 8, Layout::Linear, 0x50, 0x40050};
			return !data.empty() &&
				   Decode(card, Bytes(data).subspan(card.pixels.address), Bytes(data).subspan(card.palette.address), publish);
		}

		// On the European discs resolve each package by its archive name. The sector within it comes from
		// the corresponding menu picture. The checksum still has to match before any pixels are used.
		struct PictureFile
		{
			std::string_view picture, file;
			u32 sector;
		};

		constexpr PictureFile FILES[] = {
			{"gauges", "id100.pac", 1}, {"style0", "id100.pac", 110}, {"style1", "id100.pac", 122},
			{"style2", "id100.pac", 97}, {"style3", "id100.pac", 135}, {"style4", "id100.pac", 147},
			{"style5", "id100.pac", 158}, {"style6", "id100.pac", 347},
			{"levels", "id300J.pac", 85}, {"styles0", "id300J.pac", 151}, {"styles3", "id300J.pac", 168},
			{"buttons", "id430J.pac", 255}, {"ground", "id620J.pac", 1}, {"brush", "id620J.pac", 258},
			{"item0", "id516S.pac", 34}, {"item1", "id517S.pac", 34}, {"item2", "id518S.pac", 34},
			{"item3", "id519S.pac", 34}, {"item4", "id506S.pac", 34},
			{"arm0", "id633.pac", 1}, {"arm1", "id634.pac", 1}, {"arm2", "id635.pac", 1}, {"arm3", "id636.pac", 1},
			{"arm4", "id637.pac", 1}, {"arm5", "id627.pac", 1}, {"arm6", "id628.pac", 1}, {"arm7", "id629.pac", 1},
			{"arm8", "id630.pac", 1}, {"arm9", "id631.pac", 1},
			{"names21", "id890j.pac", 1}, {"names22", "id828.pac", 1}, {"names23", "id848.pac", 1},
			{"names24", "id849.pac", 1}, {"names25", "id850.pac", 1}, {"names26", "id851.pac", 1},
			{"names27", "id852.pac", 1}, {"names34", "id892j.pac", 1}, {"names35", "id893j.pac", 1},
			{"names36", "id894j.pac", 1}, {"names37", "id836.pac", 1}, {"names40", "id837.pac", 1},
			{"names41", "id838.pac", 1}, {"names42", "id839.pac", 1}, {"names43", "id840.pac", 1},
		};

		/// Vergil's extra packages are together at the end of the Special Edition's menus. Identify the group by the
		/// spacing of the weapons and the names. Each picture still needs its own checksum.
		u32 VergilGroup(std::span<const AfsFile> files)
		{
			constexpr u32 offsets[] = {0, 35, 70, 105, 139, 173, 208};
			u32 group = 0;
			for (size_t i = 0; i + std::size(offsets) <= files.size(); i++)
			{
				const u32 start = files[i].sector;
				const auto relative = [start](const AfsFile& file) { return file.sector - start; };
				if (start <= 1340 || !std::ranges::equal(files.subspan(i, std::size(offsets)), offsets, {}, relative))
					continue;
				if (group)
					return 0;
				group = start - 1340; // the file with the background comes this far before the first weapon
			}
			return group;
		}

		template <bool special>
		bool PublishEuropean(const SectorReader& read, s32 scene, const Publish& publish)
		{
			std::vector<AfsFile> files = AfsFiles(read, "GDATA.AFS");
			std::span<const DiscPicture> pictures = DEVIL_MAY_CRY_3_PICTURES;
			u32 vergil = 0;
			if constexpr (special)
			{
				pictures = SPECIAL_PICTURES;
				std::ranges::sort(files, {}, &AfsFile::sector);
				vergil = VergilGroup(files);
			}
			std::vector<DiscPicture> found;
			const auto add = [&](std::string_view name, u32 sector, DiscPicture picture) {
				const auto file = std::ranges::find(files, name, &AfsFile::name);
				if (file == files.end() || sector > file->size / 2048 || picture.extent.size > file->size - sector * 2048)
					return;
				picture.extent.sector = file->sector + sector;
				found.push_back(picture);
			};
			if (scene >= 1 && scene <= static_cast<s32>(MISSIONS))
			{
				constexpr Texture card = {"mission", 512, 512, 8, Layout::Linear, 0x50, 0x40050};
				add("id" + std::to_string(200 + scene) + ".pac", 1, {MISSION_CARDS[scene - 1], card});
			}
			for (DiscPicture picture : pictures)
			{
				const auto source = std::ranges::find(FILES, std::string_view(picture.texture.name), &PictureFile::picture);
				if (source != std::end(FILES))
					add(source->file, source->sector, picture);
				else if (vergil)
				{
					// These start one sector into their packages. Keep their distances from the background.
					constexpr u32 background = 2095913;
					const u64 sector = u64(vergil) + picture.extent.sector - background;
					const auto entry = std::ranges::lower_bound(files, sector, {}, &AfsFile::sector);
					if (entry != files.end() && entry->sector == sector && entry->size >= 2048 + picture.extent.size)
					{
						picture.extent.sector = entry->sector + 1;
						found.push_back(picture);
					}
				}
			}
			std::ranges::sort(found, {}, [](const DiscPicture& p) { return p.extent.sector; });
			bool any = false;
			for (const DiscPicture& picture : found)
			{
				Buffer data(picture.extent.size);
				if (!read(picture.extent.sector, data))
					return false;
				if (Checksum(data) != picture.extent.crc)
					continue;
				const Texture& t = picture.texture;
				if (!Decode(t, Bytes(data).subspan(t.pixels.address), Bytes(data).subspan(t.palette.address), publish))
					return false;
				any = true;
			}
			return any;
		}
	} // namespace

	constexpr Panel DevilMayCry3Panel = {
		.read = ReadDevilMayCry3<FIRST>,
		.memory = {},
		.pictures = DEVIL_MAY_CRY_3_PICTURES,
		.disc = PublishCard<MISSION_CARDS>,
		.switches = DevilMayCry3Switches<FIRST>,
	};
	constexpr Panel DevilMayCry3SpecialPanel = {
		.read = ReadDevilMayCry3<SPECIAL>,
		.memory = {},
		.pictures = SPECIAL_PICTURES,
		.disc = PublishCard<SPECIAL_CARDS>,
		.switches = DevilMayCry3Switches<SPECIAL>,
	};
	constexpr Panel DevilMayCry3EuropePanel = {
		.read = ReadDevilMayCry3<FIRST_EUROPE>,
		.memory = {},
		.disc = PublishEuropean<false>,
		.switches = DevilMayCry3Switches<FIRST_EUROPE>,
	};
	constexpr Panel DevilMayCry3SpecialEuropePanel = {
		.read = ReadDevilMayCry3<SPECIAL_EUROPE>,
		.memory = {},
		.disc = PublishEuropean<true>,
		.switches = DevilMayCry3Switches<SPECIAL_EUROPE>,
	};
} // namespace GamePanels

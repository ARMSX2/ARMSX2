// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Armored Core 3, the US disc.

#include "GamePanels/ArmoredCore3Frame.h"
#include "panels/ArmoredCore3/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <numbers>

namespace GamePanels
{
	namespace
	{
		/// Where Armored Core 3 keeps the player's machine, and in it the pointers to the parts it is fitted with.
		constexpr u32 CORE = 0x4f50a0, FITTED = CORE + 0x778;

		/// What the cockpit goes by: its layout, the form of the radar's dial, and the state of the machine.
		constexpr u32 COCKPIT = 0x4b8238;

		/// Adds the weapon that a fitted part is, if the part names its kind and a weapon's record has a possible count.
		void AddWeapon(const Memory& m, Frame& f, Mount mount, u32 part, u32 left, u32 most, bool in_hand)
		{
			ArmoredCore3Frame panel{f};
			// A part starts with its name and its kind, 18 characters each. The longest kind of weapon has 16.
			std::array<char, 18> kind;
			for (u32 i = 0; i < kind.size(); i++)
			{
				kind[i] = m.Read<char>(part + 18 + i);
				if (kind[i] < ' ' || kind[i] > '~')
					return;
			}
			if (kind[0] == ' ' || kind[16] != ' ' || kind[17] != ' ' || most > 9999 || left > most ||
				panel.weapons() >= ArmoredCore3Frame::WEAPONS)
				return;
			if (in_hand)
				panel.selected() = panel.weapons();
			const u32 index = panel.weapons()++;
			panel.setLeft(index, left);
			panel.setMost(index, most);
			panel.mount(index) = static_cast<s32>(mount);
			std::memcpy(panel.kind(index), kind.data(), 16);
		}

		/// Fills in the weapons as the game's cockpit lists them. Four records have the ones that count rounds, whatever
		/// they are: each says where its weapon is mounted, and the part fitted there has the weapon's kind.
		void ReadArmoredCore3Weapons(const Memory& m, Frame& f)
		{
			ArmoredCore3Frame panel{f};
			constexpr u32 records = CORE + 0x8c0, record_size = 0x80, count = 4;
			// The place in FITTED of the part on each mount. A pair for both backs has a record for each, and the game lists
			// the left one. Arms that are weapons themselves are fitted as the arms. The game passes over number 5, which a
			// record without a weapon and the right one of a pair have.
			constexpr u32 none = 0;
			constexpr std::array<u32, 7> places = {13, 10, 11, 8, 10, none, 2};
			const u32 in_hand = m.Read<u8>(CORE + 0x1d);

			panel.selected() = -1;
			for (u32 i = 0; i < count; i++)
			{
				const u32 record = records + i * record_size;
				const u8 mount = m.Read<u8>(record + 6);
				const u32 place = mount < places.size() ? places[mount] : none;
				const u32 part = place != none ? m.Object(FITTED + place * 4) : 0;
				const u32 most = m.Read<u16>(record + 0x1a);
				if (!part || most == 0)
					continue;
				// The part and the record both have the weapon's number.
				const bool arms = static_cast<Mount>(mount) == Mount::BothArms;
				const u32 number = arms ? m.Read<u8>(part + 0x11c) : m.Read<u16>(part + 0x104);
				if (number == m.Read(record))
					AddWeapon(m, f, static_cast<Mount>(mount), part, m.Read<u16>(record + 0x18), most, i == in_hand);
			}

			// The left arm is used by a button of its own and is never in hand. A gun there has its record elsewhere. The
			// game counts nothing for a blade or a shield.
			constexpr u8 gun = 3, empty = 4;
			constexpr u32 gun_record = 0x5080f0;
			const u32 part = m.Object(FITTED + 12 * 4);
			const u8 type = m.Read<u8>(CORE + 0xb42);
			if (!part || type >= empty)
				return;
			if (type != gun)
				AddWeapon(m, f, Mount::LeftArm, part, 0, 0, false);
			else if (const u32 most = m.Read<u16>(gun_record + 0x1a);
				most && m.Read(gun_record) == m.Read<u8>(part + 0x101))
				AddWeapon(m, f, Mount::LeftArm, part, m.Read<u16>(gun_record + 0x18), most, false);
		}

		/// Fills in what the cockpit's radar shows now. The game itself works out which marks there are and where, by the radar
		/// that is fitted, how often it looks, and what jams it, and this only reads the outcome.
		void ReadArmoredCore3Radar(const Memory& m, Frame& f)
		{
			ArmoredCore3Frame panel{f};
			panel.dial() = m.Read<u8>(COCKPIT + 1);
			const float most = m.Read<float>(CORE + 0x7c4), heading = m.Read<float>(CORE + 0x64);
			if (!(most > 0) || !(std::abs(heading) < 10))
				return;
			panel.radar() = 1;
			panel.facing() = (static_cast<s32>(std::lround(heading * 1800 / std::numbers::pi_v<float>)) % 3600 + 3600) % 3600;

			// What it reaches now. It is 0 while the radar is jammed, grows again afterwards, and shrinks when a foe is close.
			const float range = m.Read<float>(CORE + 0xca8);
			const auto scaled = [range](float distance) {
				const float part = distance / range * 1000;
				if (!(std::abs(part) < RADAR_FAR))
					return part < 0 ? -RADAR_FAR : RADAR_FAR;
				return static_cast<s32>(std::lround(part));
			};
			const u32 borders = panel.weapons() * ArmoredCore3Frame::WEAPON_SIZE;
			const float x = m.Read<float>(CORE + 0x50), z = m.Read<float>(CORE + 0x58);
			// Two opposite corners of each. East and north are where the game's own numbers get smaller.
			for (u32 i = 0; i < RADAR_BORDERS; i += 2)
			{
				const u32 corners = 0x5b0970 + i * 0x10;
				panel.setBorderFirst(borders + i, scaled(x - m.Read<float>(corners)));
				panel.setBorderSecond(borders + i, scaled(x - m.Read<float>(corners + 0x10)));
				panel.setBorderFirst(borders + i + 1, scaled(z - m.Read<float>(corners + 8)));
				panel.setBorderSecond(borders + i + 1, scaled(z - m.Read<float>(corners + 0x18)));
			}

			// The game has room for this many marks.
			constexpr u32 list = 0x6ebce0, mark_size = 0x30, room = 127;
			const u32 count = m.Read(0x6f1d60);
			if (!(range > 0) || count > room)
				return;
			struct Mark
			{
				s16 right, ahead;
				u8 kind;
				s8 lower;
				float distance;
			};
			std::vector<Mark> found;
			for (u32 at = list; at < list + count * mark_size; at += mark_size)
			{
				const u32 kind = m.Read(at + 0x10);
				const float left = m.Read<float>(at + 0x20) / range, lower = m.Read<float>(at + 0x24) / 125;
				const float behind = m.Read<float>(at + 0x28) / range, distance = std::hypot(left, behind);
				if (kind > static_cast<u32>(RadarMark::Friend) || !(distance <= 1) || !(std::abs(lower) < 1000))
					continue;
				const s32 depth = std::lround(std::clamp(lower, -1.0f, 1.0f) * RADAR_LOWEST);
				found.push_back({s16(std::lround(-left * 1000)), s16(std::lround(-behind * 1000)), u8(kind), s8(depth), distance});
			}
			// The page can have fewer. Then the ones farthest away are left out.
			while (found.size() > ArmoredCore3Frame::MARKS - borders)
				found.erase(std::ranges::max_element(found, {}, &Mark::distance));
			for (const Mark& mark : found)
			{
				const u32 index = borders + panel.nearby()++;
				panel.setRight(index, mark.right);
				panel.setAhead(index, mark.ahead);
				panel.setMarkKind(index, mark.kind);
				panel.setLower(index, mark.lower);
			}
		}

		bool ReadArmoredCore3(const Memory& m, Frame& f)
		{
			ArmoredCore3Frame panel{f};
			// The cockpit keeps the charge it shows; the generator's record has the capacity.
			const u32 armour = m.Read(0x4b823c), heat = m.Read(0x4b824c);
			const u32 charge = m.Read(0x4b826c), limit = m.Read(0x4f5bf0);
			// The layout goes by the maker of the machine's core, and the dial by its radar. Of the machine's state, which the
			// upper half holds, one bit says that the game has taken it out of the player's hands, as after a mission. The others
			// are for what happens in play, such as too much heat.
			const u8 layout = m.Read<u8>(COCKPIT), dial = m.Read<u8>(COCKPIT + 1);
			constexpr u16 out_of_play = 0x4000;
			if (layout > 1 || dial > 3 || (m.Read<u16>(COCKPIT + 2) & out_of_play) || armour == 0 || armour > 99999 ||
				heat > 9999 || limit == 0 || limit > 1000000 || charge > limit)
				return false;
			panel.health() = armour;
			panel.heat() = heat;
			panel.energy() = (charge * 100 + limit / 2) / limit;
			panel.charging() = m.Read<float>(0x4b8264) < 0;
			ReadArmoredCore3Weapons(m, f);
			ReadArmoredCore3Radar(m, f);
			return true;
		}

		/// The cockpit is a list of commands, and there are two lists to choose from. An item's commands become ones of the same
		/// length that draw nothing.
		constexpr u32 PICTURE = 2, AMOUNT = 7, DEGREES = 11, CHARGE_BAR = 13, HEAT_BAR = 14, NOTHING = 15;
		constexpr u32 COLOUR = 0x00640001; // the usual one, which the time takes from the number in front of it
		constexpr Switch Command(Item item, u32 address, u32 command)
		{
			return {Bit(item), address, ~0u, command == AMOUNT || command == DEGREES ? COLOUR : NOTHING, command};
		}
		constexpr Switch Number(Item item, u32 address, float shown, float hidden)
		{
			return {Bit(item), address, ~0u, std::bit_cast<u32>(hidden), std::bit_cast<u32>(shown)};
		}
		constexpr u32 WEAPONS = Bit(Item::Weapon) | Bit(Item::Ammunition); // one makes no sense without the other
		constexpr Switch ARMORED_CORE_3_SWITCHES[] = {
			Command(Item::Health, 0x4b67e8, PICTURE),
			Command(Item::Health, 0x4b67f8, PICTURE),
			Command(Item::Health, 0x4b6f58, PICTURE),
			Command(Item::Health, 0x4b6e30, AMOUNT),
			Command(Item::Health, 0x4b7580, AMOUNT),
			Command(Item::Heat, 0x4b6808, PICTURE),
			Command(Item::Heat, 0x4b6818, PICTURE),
			Command(Item::Heat, 0x4b6828, PICTURE),
			Command(Item::Heat, 0x4b6838, PICTURE),
			Command(Item::Heat, 0x4b6848, PICTURE),
			Command(Item::Heat, 0x4b6f68, PICTURE),
			Command(Item::Heat, 0x4b6f78, PICTURE),
			Command(Item::Heat, 0x4b6f88, PICTURE),
			Command(Item::Heat, 0x4b6f98, PICTURE),
			Command(Item::Heat, 0x4b6e80, DEGREES),
			Command(Item::Heat, 0x4b75d0, DEGREES),
			Command(Item::Heat, 0x4b6e88, HEAT_BAR),
			Command(Item::Heat, 0x4b75d8, HEAT_BAR),
			Command(Item::Energy, 0x4b6858, PICTURE),
			Command(Item::Energy, 0x4b6868, PICTURE),
			Command(Item::Energy, 0x4b6fa8, PICTURE),
			Command(Item::Energy, 0x4b6fb8, PICTURE),
			Command(Item::Energy, 0x4b6fc8, PICTURE),
			Command(Item::Energy, 0x4b6f28, CHARGE_BAR),
			Command(Item::Energy, 0x4b7670, CHARGE_BAR),
			// The weapons are text, in a font whose letters are whole names and pictures. These are the first letters of the texts
			// for a weapon, for the left arm's, for the rounds and for the stroke between two weapons.
			{WEAPONS, 0x5f0638, 0xff, 0, '%'},
			{WEAPONS, 0x5f0620, 0xff, 0, '4'},
			{WEAPONS, 0x5f0628, 0xff, 0, '%'},
			{WEAPONS, 0x5f0630, 0xff, 0, ':'},
			// How opaque the green is that the weapon in hand, its rounds and "NO LIMIT" have.
			{WEAPONS, 0x5dad7c, ~0u, 0, 0x80},
			// The radar's frame. In the first layout its picture also has the right ends of the frames of the two lights beside
			// it. Those stay: only the size of the picture changes, from 136 by 108 to 40 by 90.
			{Bit(Item::Map), 0x4b6884, ~0u, 90 << 16 | 40, 108 << 16 | 136},
			Command(Item::Map, 0x4b6fe8, PICTURE),
			Command(Item::Map, 0x4b6ff8, PICTURE),
			// A function of its own draws the rest. For each of the four dials, the right and the lower edge of its picture: the
			// same as the left and the upper one, that is an empty corner, stretched over all of the dial.
			Number(Item::Map, 0x5db498, 43.5f, 0.5f),
			Number(Item::Map, 0x5db49c, 175.5f, 89.5f),
			Number(Item::Map, 0x5db4a8, 87.5f, 44.5f),
			Number(Item::Map, 0x5db4ac, 175.5f, 89.5f),
			Number(Item::Map, 0x5db4b8, 131.5f, 88.5f),
			Number(Item::Map, 0x5db4bc, 175.5f, 89.5f),
			Number(Item::Map, 0x5db4c8, 175.5f, 132.5f),
			Number(Item::Map, 0x5db4cc, 175.5f, 89.5f),
			// How far from the middle the letters N, W, S and E are: beyond the edge of the screen in every direction.
			Number(Item::Map, 0x5db518, 50, 1000),
			Number(Item::Map, 0x5db520, -50, -1000),
			Number(Item::Map, 0x5db538, -50, -1000),
			Number(Item::Map, 0x5db540, 50, 1000),
			// How opaque the colours of the marks are.
			Number(Item::Map, 0x4b840c, 128, 0),
			Number(Item::Map, 0x4b841c, 128, 0),
			Number(Item::Map, 0x4b842c, 128, 0),
			Number(Item::Map, 0x4b843c, 128, 0),
			Number(Item::Map, 0x4b844c, 128, 0),
			// What is added to the ends of the lines before they are rounded: enough to be off the screen.
			Number(Item::Map, 0x5edfdc, 0.1f, 1000),
		};

		std::vector<Switch> ArmoredCore3Switches(const Memory& m)
		{
			if (m.Read(0x4b8180) != 0x4b67d0 || m.Read(0x4b8184) != 0x4b6f40 || m.Read(0x4b8188) != 0x4b7688)
				return {};
			std::vector<Switch> switches = FixedSwitches(m, ARMORED_CORE_3_SWITCHES);
			// The third list is for two players on one screen. The panel has the first one's machine only.
			const bool both = m.Read(0x5f2380) >= 2;
			// In some of the game's modes the weapons of the machine he aims at are there too, written with the same texts.
			const u8 mode = m.Read<u8>(0x5b56ac);
			const bool others = mode >= 2 && mode <= 6;
			for (Switch& s : switches)
				s.items |= both || (others && s.items == WEAPONS) ? Bit(Item::Other) : 0;
			return switches;
		}

		constexpr Texture ARMORED_CORE_3_TEXTURES[] = {
			// In the file of the cockpit's pictures, which the game loads for each mission and keeps a pointer to.
			{"cockpit", 256, 256, 8, Layout::Linear, {0x5bdfc4, 0xb0}, {0x5bdfc4, 0x100b0}, 0xeef693f5, 0x13dc19cc},
			// The left halves of the radar's four dials, side by side, in the next picture of the same file.
			{"dials", 176, 88, 8, Layout::Linear, {0x5bdfc4, 0x15cd0}, {0x5bdfc4, 0x204d0}, 0x5f0baf2f, 0x11889d00, 256},
		};
	} // namespace

	constexpr Panel ArmoredCore3Panel = {
		.read = ReadArmoredCore3,
		.memory = ARMORED_CORE_3_TEXTURES,
		.switches = ArmoredCore3Switches,
	};
} // namespace GamePanels

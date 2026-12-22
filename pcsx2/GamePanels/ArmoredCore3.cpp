// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Armored Core 3, the US disc.

#include "GamePanels/Panel.h"

#include <cstring>

namespace GamePanels
{
	namespace
	{
		/// Where Armored Core 3 keeps the player's machine, and in it the pointers to the parts it is fitted with.
		constexpr u32 CORE = 0x4f50a0, FITTED = CORE + 0x778;

		/// Adds the weapon that a fitted part is, if the part names its kind and a weapon's record has a possible count.
		void AddWeapon(const Memory& m, Frame& f, Mount mount, u32 part, u32 left, u32 most, bool in_hand)
		{
			// A part starts with its name and its kind, 18 characters each. The longest kind of weapon has 16.
			std::array<char, 18> kind;
			for (u32 i = 0; i < kind.size(); i++)
			{
				kind[i] = m.Read<char>(part + 18 + i);
				if (kind[i] < ' ' || kind[i] > '~')
					return;
			}
			if (kind[0] == ' ' || kind[16] != ' ' || kind[17] != ' ' || most > 9999 || left > most ||
				u32(f[Weapons] + 1) * WEAPON_SIZE > POINT_COUNT)
				return;
			if (in_hand)
				f[Selected] = f[Weapons];
			const u32 at = Points + f[Weapons]++ * WEAPON_SIZE;
			f[at] = left << 16 | most;
			f[at + 1] = static_cast<s32>(mount);
			std::memcpy(&f[at + 2], kind.data(), 16);
		}

		/// Fills in the weapons as the game's cockpit lists them. Four records have the ones that count rounds, whatever
		/// they are: each says where its weapon is mounted, and the part fitted there has the weapon's kind.
		void ReadArmoredCore3Weapons(const Memory& m, Frame& f)
		{
			constexpr u32 records = CORE + 0x8c0, record_size = 0x80, count = 4;
			// The place in FITTED of the part on each mount. A pair for both backs has a record for each, and the game lists
			// the left one. Arms that are weapons themselves are fitted as the arms. The game passes over number 5, which a
			// record without a weapon and the right one of a pair have.
			constexpr u32 none = 0;
			constexpr std::array<u32, 7> places = {13, 10, 11, 8, 10, none, 2};
			const u32 in_hand = m.Read<u8>(CORE + 0x1d);

			f[Selected] = -1;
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

		bool ReadArmoredCore3(const Memory& m, Frame& f)
		{
			// The cockpit keeps the charge it shows; the generator's record has the capacity.
			const u32 armour = m.Read(0x4b823c), heat = m.Read(0x4b824c);
			const u32 charge = m.Read(0x4b826c), limit = m.Read(0x4f5bf0);
			if (m.Read(0x4b8238) != 1 || armour == 0 || armour > 99999 || heat > 9999 ||
				limit == 0 || limit > 1000000 || charge > limit)
				return false;
			f[Health] = armour;
			f[Heat] = heat;
			f[Energy] = (charge * 100 + limit / 2) / limit;
			f[Charging] = m.Read<float>(0x4b8264) < 0;
			ReadArmoredCore3Weapons(m, f);
			return true;
		}

		constexpr Texture ARMORED_CORE_3_TEXTURES[] = {
			// In the file of the cockpit's pictures, which the game loads for each mission and keeps a pointer to.
			{"cockpit", 256, 256, 8, Layout::Linear, {0x5bdfc4, 0xb0}, {0x5bdfc4, 0x100b0}, 0xeef693f5, 0x13dc19cc},
		};
	} // namespace

	constexpr Panel ARMORED_CORE_3_PANEL = {ReadArmoredCore3, ARMORED_CORE_3_TEXTURES};
} // namespace GamePanels

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Dokapon Kingdom, the US disc.

#include "GamePanels/DokaponFrame.h"
#include "GamePanels/Panel.h"

#include <algorithm>

namespace GamePanels
{
	namespace
	{
		constexpr u32 PLAYERS = 0x544ad8, STRIDE = 0x2d8, TURN = 0x542864, COUNT = 0x542868;
		constexpr u32 PORTRAITS = 0x599140, EFFECTS = 0x56de04;

		bool OnBoard(const Memory& m)
		{
			// The field command window owns the gauges. It releases its task before the spinner appears.
			const u32 task = m.Object(0x578594);
			const u16 phase = m.Read<u16>(0x5312e0);
			return task && m.Read(task + 0x18) == 0x2032c0 && m.Object(task + 0x2c) == 0x542850 &&
				m.Read(task + 0x34) == 0x4e414d47 && m.Read<float>(task + 0x8c) == 1.0f &&
				m.Object(0x58cae0) && !m.Read(0x5785d0) && (phase == 1 || phase == 2) &&
				m.Read<u16>(0x578c0e) == 4 && m.Read<u16>(0x578c10) == 4;
		}

		// A positive entry in a status row gives a percentage, applied once for each stack.
		bool Multipliers(const Memory& m, u32 player, std::array<float, 5>& factors)
		{
			factors.fill(1);
			const u32 table = m.Object(EFFECTS), count = m.Read(EFFECTS + 4);
			if (!table || !count || count > 64)
				return false;
			for (u32 i = 0; i < count; i++)
			{
				const u32 entry = table + 12 * i, index = m.Read<u8>(entry);
				u32 times;
				switch (m.Read<u8>(entry + 1))
				{
					case 1: times = m.Read<u8>(player + 0x37 + index); break;
					case 2: times = index < 64 && (m.Read(player + 4 + index / 32 * 4) & (1u << (index % 32))); break;
					case 3: times = m.Read<u8>(player + 0xc + index) != 0; break;
					case 4: times = m.Read<u8>(player + 0x2b2 + index) != 0; break;
					default: return false;
				}
				if (!times)
					continue;
				for (u32 stat = 0; stat < factors.size(); stat++)
				{
					const s32 percent = m.Read<s16>(entry + 2 + 2 * stat);
					if (percent > 0 && percent != 100)
						for (u32 k = 0; k < times; k++)
							factors[stat] = factors[stat] * percent / 100;
				}
			}
			return true;
		}

		// The game adds the equipment after applying the job's bonus. Only then does it apply status effects.
		bool Player(const Memory& m, Frame& f, u32 slot, u32 row)
		{
			DokaponFrame panel{f};
			const u32 p = PLAYERS + STRIDE * slot;
			const u32 sex = m.Read(p + 0x64), job = m.Read(p + 0x68), colour = m.Read(p + 0x6c);
			const u32 level = m.Read<u8>(p + 0x2c9);
			if (m.Read(p) != 1 || m.Read(p + 0x60) != slot || sex > 1 || job >= 12 || colour >= 7 || !level || level > 99)
				return false;

			const u32 portrait = 1 + 7 * sex + colour;
			if (m.Read(PORTRAITS + 16 + slot * 4) != portrait)
				return false;
			panel.scene() |= portrait << (4 * slot);
			const bool dark = m.Read<u8>(p + 0x2b6) != 0;
			panel.portrait(row) = slot * 256 + (dark ? 13 + sex : job);
			panel.playerLevel(row) = level;
			for (u32 i = 0; i < 44; i++)
			{
				const u32 letter = m.Read<u8>(p + 0x218 + i);
				if (!letter && i)
					break;
				if (letter < 32 || letter > 126 || i == 43)
					return false;
				panel.playerName(row)[i / 4] |= letter << (8 * (i % 4));
			}

			const u32 weapon = dark ? 65 : m.Read<u8>(p + 0xc2);
			const u32 shield = dark ? 40 : m.Read<u8>(p + 0xc3);
			const u32 accessory = dark ? 33 : m.Read<u8>(p + 0xc4);
			std::array<float, 5> factors;
			if (weapon > 70 || shield > 45 || accessory > 40 || !Multipliers(m, p, factors))
				return false;
			const u32 profession = 0x547508 + 3520 * job + 1760 * sex;
			const s32 hp = m.Read<s16>(p + 0x3c);
			const bool current = row == 0;
			s32 capacity = 0;
			for (int stat = 4; stat >= (current ? 0 : 4); stat--)
			{
				const u32 offset = stat * 2;
				s32 base = m.Read<s16>(profession + offset) + m.Read<s16>(p + 0x44 + offset);
				if (dark)
					base *= 3;
				else if (stat != 4 && m.Read<u8>(profession + 0x61e) == 8)
				{
					const int percent = 100 * hp / capacity;
					const int bonus = percent < 20 ? 50 : percent < 40 ? 30 : percent < 60 ? 20 : percent < 80 ? 10 : 0;
					base = base * (100 + bonus) / 100;
				}
				if (weapon)
					base += m.Read<s16>(0x55c6e0 + (weapon - 1) * 128 + 0x3c + offset);
				if (shield)
					base += m.Read<s16>(0x55e9e0 + (shield - 1) * 88 + 0x3c + offset);
				if (accessory)
					base += m.Read<s16>(0x55f958 + (accessory - 1) * 84 + 0x3c + offset);
				if (accessory == 31 && m.Read<u8>(p + 0x2b5))
					base += 30;
				if (stat == 4)
					base *= 10;
				const s32 fixed = m.Read<s16>(p + 0x50 + offset);
				if ((m.Read(p + 4) & 0x100000) && fixed)
					base = fixed;
				const int limit = stat == 4 ? 9999 : 999;
				base = std::clamp(base, 1, limit);
				const float scale = factors[stat];
				if (!(scale >= 0 && scale <= 1000))
					return false;
				int value = base * static_cast<int>(scale * 100 + 0.5f) / 100;
				if (value == base)
					value += (scale > 1) - (scale < 1);
				value = std::clamp(value, 1, limit);
				if (stat == 4)
				{
					capacity = value;
					if (hp < 0 || hp > capacity)
						return false;
					panel.bar(row) = 110 * hp / capacity;
				}
				else
					panel.stat(stat) = value;
				if (current)
					panel.setChange(stat, value > base ? 1 : value < base ? 2 : 0);
			}
			if (current)
			{
				panel.level() = level;
				panel.health() = hp;
				panel.capacity() = capacity;
				panel.money() = m.Read<s32>(p + 0x200);
				if (panel.money() < -999999999 || panel.money() > 999999999)
					return false;
			}
			return true;
		}

		bool ReadDokapon(const Memory& m, Frame& f)
		{
			DokaponFrame panel{f};
			const u32 count = m.Read(COUNT), turn = m.Read(TURN);
			if (!OnBoard(m) || count < 2 || count > 4 || turn >= count)
				return false;
			panel.members() = count;
			panel.day() = m.Read<u8>(0x54287e);
			panel.week() = m.Read<u8>(0x54287f) ? 999 : m.Read<s16>(0x54287c);
			panel.condition() = m.Read(0x542c4c) & 0x3e;
			if (panel.day() > 6 || panel.week() < 1 || panel.week() > 999)
				return false;

			// The turn order and the standings are two different permutations of the player slots.
			u32 played = 0, ranked = 0, next = 1;
			for (u32 i = 0; i < count; i++)
			{
				const u32 slot = m.Read(0x54286c + 4 * i), place = m.Read(0x573ad8 + 16 * i);
				if (slot >= count || place >= count || (played & (1u << slot)) || (ranked & (1u << place)))
					return false;
				played |= 1u << slot;
				ranked |= 1u << place;
				if (place == m.Read(0x54286c + 4 * turn))
					panel.rank() = i + 1;
				if (!Player(m, f, slot, i == turn ? 0 : next))
					return false;
				if (i != turn)
					next++;
			}
			return true;
		}

		template <u32 slot>
		bool FaceOf(Bytes bytes, Texture& texture)
		{
			const Memory m{bytes};
			const u32 face = m.Object(PORTRAITS + 4 * slot), sheet = m.Object(face + 0x30), clut = m.Object(sheet + 0x44);
			if (!face || !sheet || !clut || m.Read(face) != 0x521c70 || m.Read(sheet) != 0x52ae10 ||
				m.Read(sheet + 8) != 256 || m.Read(sheet + 12) != 128 || m.Read(sheet + 0x30) != 32768 ||
				m.Read(clut) != 0x52c110 || m.Read(clut + 0x18) != 1024)
				return false;
			const u32 pixels = m.Object(sheet + 0x34), palette = m.Object(clut + 0x14);
			if (!pixels || !palette || pixels + 32768 > bytes.size())
				return false;
			texture.pixels = pixels;
			texture.palette = palette;
			return true;
		}

		constexpr Texture SHEETS[] = {
			{"labels", 256, 256, 8, Layout::Indexed, 0xfd3f80, 0xfd3b00, 0xa8936e7b, 0x0f90275e},
			{"places", 256, 256, 8, Layout::Indexed, 0xfe4500, 0xfe4080, 0xb1527a87, 0x61c2b813},
			{"calendar", 256, 256, 8, Layout::Indexed, 0xff4a00, 0xff4580, 0x6f5fd1e0, 0x32405e90},
			{"shops", 256, 256, 8, Layout::Indexed, 0x1046480, 0x1046000, 0x6c2134c6, 0x8577340f},
			{"face0", 256, 128, 8, Layout::Indexed, 0, 0, 0, 0, 0, FaceOf<0>},
			{"face1", 256, 128, 8, Layout::Indexed, 0, 0, 0, 0, 0, FaceOf<1>},
			{"face2", 256, 128, 8, Layout::Indexed, 0, 0, 0, 0, 0, FaceOf<2>},
			{"face3", 256, 128, 8, Layout::Indexed, 0, 0, 0, 0, 0, FaceOf<3>},
		};
	} // namespace

	constexpr Panel DokaponPanel = {.read = ReadDokapon, .memory = SHEETS};
} // namespace GamePanels

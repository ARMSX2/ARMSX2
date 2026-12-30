// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// FIFA 14, European editions. The two discs have the same executable.

#include "GamePanels/FifaFrame.h"
#include "GamePanels/Panel.h"

namespace GamePanels
{
	namespace
	{
		// Each team has its short and long names, then eleven pairs of player name and shirt number.
		// Each string here has its own inline storage and the length counts UTF-8 bytes.
		bool Name(const Memory& m, u32 object, s32* dest, u32 words)
		{
			const u32 length = m.Read(object);
			if (!length || length >= words * 4 || length != m.Read(object + 4) ||
				m.Object(object + 0x48) != object + 8 || m.Read<u8>(object + 8 + length))
				return false;
			for (u32 i = 0; i < length; i++)
			{
				if (m.Read<u8>(object + 8 + i) < ' ')
					return false;
			}
			std::memcpy(dest, &m.bytes[object + 8], length);
			return true;
		}

		bool ReadFifa(const Memory& m, Frame& f)
		{
			FifaFrame panel{f};
			if (m.Read(0x6d30e0) || m.Read(0x7a38c4) != 1)
				return false;
			const u32 seconds = m.Read(0x77b4d0), home = m.Read(0x77b4c8), away = m.Read(0x77b4cc);
			if (seconds > 180 * 60 || home > 99 || away > 99 || seconds != m.Read(0x7a38c8) ||
				home != m.Read(0x7a3998) || away != m.Read(0x7a39dc))
				return false;
			panel.lapTime() = seconds * 1000;
			panel.score() = home;
			panel.goals() = away;

			// Use the positions that feed the radar. Its vertices can still show the previous half at kick-off.
			const float width = m.Read<float>(0x835ef0), length = m.Read<float>(0x835ef4);
			if (!(width > 1000 && width < 3000 && length > width && length < 5000))
				return false;
			const auto place = [&](u32 i, u32 pos) {
				if (!pos)
					return false;
				const float x = -m.Read<float>(pos + 8) / length, y = m.Read<float>(pos) / width;
				if (!(std::abs(x) < 1.5f && std::abs(y) < 1.5f))
					return false;
				panel.setRight(i, std::lround(x * 1000));
				panel.setDown(i, std::lround(y * 1000));
				return true;
			};
			for (u32 side = 0; side < 2; side++)
			{
				const u32 squad = 0x844a98 + 0x110 * side, names = 0x777b50 + 0xa20 * side;
				const u32 colour = m.Read(0x77efb8 + side * 4);
				if (m.Read(squad + 0xbc) != 11 || colour >> 24 != 0xff ||
					!Name(m, names, panel.abbreviation(side), 4) || !Name(m, names + 0x6c, panel.teamName(side), 12) ||
					m.Read(names + 8) != m.Read(0x7a3958 + 0x44 * side))
					return false;
				panel.colour(side) = colour;
				for (u32 i = 0; i < 11; i++)
				{
					const u32 player = m.Object(squad + 12 + i * 4);
					const u32 pos = m.Object(player + 0x4e0), index = 11 * side + i;
					const u32 name = names + 0xd8 * (1 + i);
					if (!player || !pos || !place(index, pos + 8) ||
						!Name(m, name, side ? panel.awayName(i) : panel.homeName(i), 15) ||
						!Name(m, name + 0x6c, side ? panel.awayNumber(i) : panel.homeNumber(i), 1))
						return false;
					if (m.Object(player + 0xdc))
						panel.selected() |= 1 << index;
				}
			}
			const u32 match = m.Object(0x6eda88);
			if (!match || match > MEMORY_SIZE - 0x2888)
				return false;
			// When a player has the ball its mark follows his feet.
			const u32 carrier = m.Object(match + 0x2884);
			if (!carrier)
				return !m.Read(match + 0x2884) && place(22, 0x7a0bac);
			const u32 pos = m.Object(carrier + 0x4e0);
			return pos && place(22, pos + 8);
		}

		std::vector<Switch> FifaSwitches(const Memory& m)
		{
			// Only the call after the game's own radar option. Leave the scoreboard and player strips alone.
			if (m.Read(0x1f8df8) != 0x10400004 || m.Read(0x1f8dfc) != 0x7bb000c0 ||
				m.Read(0x1f8e04) || m.Read(0x1f8e08) != 0x7bb000c0)
				return {};
			const Switch radar[] = {{Bit(Item::Map), 0x1f8e00, ~0u, 0, 0x0c080cd4}};
			return FixedSwitches(m, radar);
		}

		bool FindPitch(Bytes bytes, Texture& t)
		{
			const Memory m{bytes};
			const u32 pitch = m.Object(0x77eac0);
			const u32 mesh = m.Object(pitch + 0x9c), resource = m.Object(mesh + 0x18), sheet = m.Object(resource + 4);
			if (!pitch || !mesh || !resource || !sheet || m.Read(sheet) != 0x44455355 || m.Read(sheet + 0x40) != 0x100100)
				return false;
			t.pixels = m.Object(sheet + 0x44);
			t.palette = m.Object(sheet + 0x2c);
			return t.pixels.address && t.palette.address;
		}

		constexpr Texture PITCH[] = {
			{"pitch", 256, 256, 8, Layout::Linear, 0, 0, 0x324c2ae8, 0x5c3f0df6, 0, FindPitch},
		};
	} // namespace

	constexpr Panel Fifa14Panel = {.read = ReadFifa, .memory = PITCH, .switches = FifaSwitches};
} // namespace GamePanels

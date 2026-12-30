// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Just Cause, US and Europe.

#include "GamePanels/JustCauseFrame.h"
#include "GamePanels/Panel.h"

namespace GamePanels
{
	namespace
	{
		struct Program
		{
			u32 gp, tables, goal, show_distance;
		};
		constexpr Program US{0x7bd670, 0x730000, 0x5ecfd0, 0x278ef0};
		constexpr Program EUROPE{0x7bd1f0, 0x72fc00, 0x5ecbd0, 0x278eec};

		bool Visible(const Memory& m, u32 node)
		{
			return (m.Read(node + 0x2c) & 2) != 0;
		}

		u32 Child(const Memory& m, u32 parent, u32 name)
		{
			const u32 first = m.Object(parent + 0x40), end = m.Object(parent + 0x44);
			if (!first || end - first > 256 * 4)
				return 0;
			for (u32 address = first; address < end; address += 4)
			{
				const u32 node = m.Object(address);
				if (node && m.Read(node + 0x34) == name && m.Read(node + 0x3c) == parent)
					return node;
			}
			return 0;
		}

		struct Display
		{
			u32 map, altitude, factions;

			bool Find(const Memory& m, const Program& p)
			{
				map = m.Object(p.gp - 0x3014);
				if (!map || m.Read(map) != p.tables + 0x7470 || m.Read(map + 4) != map)
					return false;
				// Follow the same parent links as the game's visibility test. A loading screen hides a
				// window several levels up, leaving the old numbers and the map itself enabled.
				u32 window = map + 0xe4;
				for (const u32 name : {0x3568ccd3u, 0xfcbc640cu, 0xf740dac7u, 0u})
				{
					if (!window || m.Read(window) != p.tables + 0xe348 || m.Read(window + 0x34) != name || !Visible(m, window))
						return false;
					if (name == 0xf740dac7)
						altitude = Child(m, window, 0xca9d9e6d);
					if (name == 0)
					{
						const u32 gui = m.Object(p.gp + 0x13dc);
						if (!gui || m.Read(gui + 8) != window || m.Read(window + 0x3c))
							return false;
						factions = Child(m, window, 0x185abe59);
					}
					window = m.Object(window + 0x3c);
				}
				return altitude && factions && m.Read(altitude) == p.tables + 0xe348 && m.Read(factions) == p.tables + 0xe348;
			}
		};

		bool Distance(const Memory& m, const Program& p, u32 map, Frame& f)
		{
			JustCauseFrame panel{f};
			panel.reach() = -1;
			if (m.Read(map + 0x604) != 4 || !(m.Read(p.goal) | m.Read(p.goal + 4) | m.Read(p.goal + 8)))
				return true;

			// The label already contains the game's rounded distance in the selected units.
			const u32 label = map + 0x3f4, text = m.Object(label + 0x60);
			if (m.Read(label) != p.tables + 0xe210 || m.Read(label + 0x3c) != map + 0xe4 || !text)
				return false;
			const u32 length = m.Read(text - 12);
			if (length < 6 || length > 8)
				return false;
			const bool yards = m.Text(text + length - 3, " YD");
			if (!yards && !m.Text(text + length - 2, " M"))
				return false;
			const u32 digits = length - (yards ? 3 : 2);
			if (digits < 4 || digits > 5)
				return false;
			s32 value = -1;
			for (u32 i = 0; i < digits; i++)
			{
				const u8 c = m.Read<u8>(text + i);
				if (c == ' ' && value < 0)
					continue;
				if (c < '0' || c > '9')
					return false;
				value = (value < 0 ? 0 : value * 10) + c - '0';
			}
			panel.reach() = value;
			panel.miles() = yards;
			return value >= 0;
		}

		bool Altimeter(const Memory& m, const Program& p, u32 window, Frame& f)
		{
			JustCauseFrame panel{f};
			panel.altitude() = -1;
			if (!Visible(m, window))
				return true;
			const u32 list = m.Object(window + 0x40);
			if (!list || m.Read(window + 0x44) != list + 12)
				return false;
			const u32 scale = m.Object(list), hand = m.Object(list + 4), ground = m.Object(list + 8);
			for (const u32 part : {scale, hand, ground})
			{
				if (!part || m.Read(part) != p.tables + 0xe2d8 || m.Read(part + 0x3c) != window || !Visible(m, part))
					return false;
			}
			// Keep the hand and the ground at their places on the scale. The dial has no numbers.
			const float h = m.Read<float>(scale + 0x28);
			const float y = m.Read<float>(hand + 0x18) + m.Read<float>(hand + 0x28) * 0.5f - m.Read<float>(scale + 0x18);
			const float fill = m.Read<float>(ground + 0x28);
			if (!(h > 0 && h <= 1 && y >= 0 && y <= h && fill >= 0 && fill <= h))
				return false;
			panel.altitude() = std::lround(1000 * (1 - y / h));
			panel.height() = std::lround(1000 * fill / h);
			panel.opacity() = m.Read<u8>(hand + 0x2e);
			return true;
		}

		bool WantedLevels(const Memory& m, const Program& p, u32 window, Frame& f)
		{
			JustCauseFrame panel{f};
			// The two columns share a strip of cells. Each lit number is an overlay on its empty square.
			const u32 list = m.Object(window + 0x40);
			if (!list || m.Read(window + 0x44) != list + 36 * 4)
				return false;
			for (u32 column = 0; column < 2; column++)
			{
				s32 level = 0;
				for (u32 row = 0; row < 5; row++)
				{
					const u32 slot = list + (10 + row * 4 + column) * 4;
					const u32 box = m.Object(slot), number = m.Object(slot + 8);
					for (const u32 part : {box, number})
					{
						if (!part || m.Read(part) != p.tables + 0xe2d8 || m.Read(part + 0x3c) != window)
							return false;
					}
					if (m.Read<float>(number + 0x50) != (9 - row) / 16.0f)
						return false;
					if (!Visible(m, window) || !Visible(m, box))
						level = -1;
					else if (level >= 0 && Visible(m, number))
						level = 5 - row;
				}
				(column ? panel.wanted() : panel.heat()) = level;
			}
			return true;
		}

		template <const Program& p>
		bool ReadJustCause(const Memory& m, Frame& f)
		{
			JustCauseFrame panel{f};
			const u32 world = m.Object(p.gp - 0x6bb8), player = m.Object(world + 0x2c);
			if (!world || !player || m.Read(player) != p.tables + 0x528 || !m.Object(player + 0x18) ||
				m.Read<s8>(p.gp - 0x3340) > 0 || (m.Read<u8>(p.gp - 0x333f) && !m.Read<u8>(p.gp - 0x333e)))
				return false;
			Display d{};
			return d.Find(m, p) && Distance(m, p, d.map, f) && Altimeter(m, p, d.altitude, f) &&
				WantedLevels(m, p, d.factions, f) && (panel.reach() >= 0 || panel.altitude() >= 0 || panel.heat() >= 0 || panel.wanted() >= 0);
		}

		enum class Art { Objective, Levels, Altimeter, Font };

		template <const Program& p, Art art>
		bool Picture(Bytes bytes, Texture& t)
		{
			const Memory m{bytes};
			Display d{};
			if (!d.Find(m, p))
				return false;
			const u32 sprite = art == Art::Font ? m.Object(d.map + 0x448) : art == Art::Objective ? d.map + 0x554 :
				art == Art::Altimeter ? m.Object(m.Object(d.altitude + 0x40)) : m.Object(m.Object(d.factions + 0x40) + 40);
			const u32 raster = m.Object(sprite + (art == Art::Font ? 0x24 : 0x64)), palette = m.Object(raster + 0x14);
			if (!sprite || !raster || !palette || m.Read(raster) != p.tables + 0xf080 ||
				m.Read<u16>(raster + 8) != t.width || m.Read<u16>(raster + 10) != t.height)
				return false;
			t.palette = palette;
			t.pixels = palette + (4u << t.depth);
			return true;
		}

		template <const Program& p>
		bool GatherLetters(Bytes bytes, Buffer& data)
		{
			const Memory m{bytes};
			const u32 map = m.Object(p.gp - 0x3014), font = m.Object(map + 0x448), table = m.Object(font + 0x20);
			if (!map || !font || !table || table + 127 * 20 > bytes.size())
				return false;
			const Bytes ascii = bytes.subspan(table + 32 * 20, 95 * 20);
			if (Checksum(ascii) != 0x92ca1dc1)
				return false;
			data.assign(ascii.begin(), ascii.end());
			return true;
		}

		bool DrawLetters(Bytes data, const Publish& publish)
		{
			const Memory table{data};
			std::vector<Letter> letters;
			for (u32 i = 1; i < 95; i++)
			{
				const u32 at = 20 * i;
				const float x = table.Read<float>(at) * 256, y = table.Read<float>(at + 4) * 256;
				const float bearing = table.Read<s16>(at + 16);
				const float width = table.Read<u8>(at + 18), advance = table.Read<u8>(at + 19);
				letters.push_back({static_cast<float>(32 + i), x, y, width, 16, bearing, 0, advance});
			}
			return PublishNumbers(publish, "type letters", letters);
		}

		template <const Program& p>
		constexpr Drawing LETTERS = {GatherLetters<p>, DrawLetters};

		template <const Program& p>
		constexpr Texture PICTURES[] = {
			{"objective", 32, 32, 4, Layout::Linear, 0, 0, 0xe89d2285, 0xf73b500b, 0, Picture<p, Art::Objective>},
			{"levels", 256, 16, 8, Layout::Linear, 0, 0, 0xe427fb60, 0xf32368fa, 0, Picture<p, Art::Levels>},
			{"altimeter", 16, 128, 4, Layout::Linear, 0, 0, 0xfccae678, 0xbd43dffc, 0, Picture<p, Art::Altimeter>},
			{"type", 256, 256, 8, Layout::Linear, 0, 0, 0x0062cea3, 0x73514b8f, 0, Picture<p, Art::Font>},
			{"type letters", 0, 0, 8, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &LETTERS<p>},
		};

		template <const Program& p>
		std::vector<Switch> Switches(const Memory& m)
		{
			// Only the distance case enables these three together. Other messages share its background.
			const Switch distance[] = {
				{Bit(Item::Goal), p.show_distance, ~0u, 0x24050000, 0x24050001},
				{Bit(Item::Goal), p.show_distance + 12, ~0u, 0x24050000, 0x24050001},
				{Bit(Item::Goal), p.show_distance + 24, ~0u, 0x24050000, 0x24050001},
			};
			auto words = FixedSwitches(m, distance);
			// Only the three elements of the altimeter belong to this window. Move the parent
			// and mark its layout dirty both ways, as the game's position setter does.
			Display d{};
			if (d.Find(m, p) && m.Read(d.altitude + 0x38) == 0xf740dac7 &&
				m.Read(d.altitude + 0x44) == m.Object(d.altitude + 0x40) + 12)
			{
				const u32 x = d.altitude + 0x14, value = m.Read(x);
				constexpr u32 OUTSIDE = 0x40000000;
				if (value == OUTSIDE || (value == 0 && Visible(m, d.altitude)))
					words.push_back({Bit(Item::Altitude), x, ~0u, OUTSIDE, 0, value == OUTSIDE, d.altitude + 0x34,
						{{{d.altitude + 0x2c, 4, 4}}}});
			}
			return words;
		}
	} // namespace

	constexpr Panel JustCausePanel = {.read = ReadJustCause<US>, .memory = PICTURES<US>, .switches = Switches<US>};
	constexpr Panel JustCauseEuropePanel = {.read = ReadJustCause<EUROPE>, .memory = PICTURES<EUROPE>, .switches = Switches<EUROPE>};
} // namespace GamePanels

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Need for Speed: Hot Pursuit 2, US disc. Single-player circuit races.

#include "GamePanels/HotPursuitFrame.h"
#include "GamePanels/Panel.h"

#include <bit>
#include <cstdio>

namespace GamePanels
{
	namespace
	{
		constexpr u32 PLAYER = 0x330728;
		constexpr u32 POSITION = 0x3d4, SUFFIX = 0x3dc, TOTAL = 0x3e0, COUNTER = 0x3e4, CURRENT = 0x3e8, RECORD = 0x3ec;
		constexpr u32 SHOW_POSITION = 0x200, SHOW_TIMES = 0x508;

		// Read what the game's formatter wrote, including its choice between the previous record
		// and this driver's best lap. The copy in the renderer can be a frame behind.
		s32 Clock(const Memory& m, u32 text)
		{
			if (m.Text(text, "--:--:--"))
				return NO_TIME;
			if (m.Read<u8>(text + 8) || m.Read<u8>(text + 5) != '.')
				return -2;
			const auto pair = [&](u32 i, bool padded) -> s32 {
				const int high = m.Read<u8>(text + i), low = m.Read<u8>(text + i + 1);
				const int tens = padded && high == ' ' ? 0 : high - '0';
				return tens >= 0 && tens <= 9 && low >= '0' && low <= '9' ? tens * 10 + low - '0' : -1;
			};
			const bool minutes = m.Read<u8>(text + 2) == ':';
			if (!minutes && (m.Read<u16>(text) != 0x2020 || m.Read<u8>(text + 2) != ' '))
				return -2;
			const int min = minutes ? pair(0, true) : 0, sec = pair(3, !minutes), hundredths = pair(6, false);
			return min < 0 || sec < 0 || sec >= 60 || hundredths < 0 ? -2 : (min * 60 + sec) * 1000 + hundredths * 10;
		}

		struct Element
		{
			u32 slot, key;
			float x;
			u32 offset = 0; // the backing and captions share the lap counter's layout
			u32 group = 0;
		};

		constexpr Element PLACE[] = {
			{POSITION, 0x004e27a0, 83}, {SUFFIX, 0x9a492668, 88}, {TOTAL, 0x84bb420f, 77}};
		constexpr Element TIMES[] = {
			{COUNTER, 0x6486623b, 613}, {CURRENT, 0xfc1b498a, 614}, {RECORD, 0xa8247197, 614},
			{COUNTER, 0x40e81be1, 444, 0xe08}, {COUNTER, 0x40e81be2, 444, 0xea0}, {COUNTER, 0x40e81be3, 444, 0xf38},
			{COUNTER, 0x0390d3e0, 523, 0xfd0}, {COUNTER, 0x0390d3e1, 523, 0x1048}, {COUNTER, 0x0390d3df, 525, 0x10c0}};
		constexpr Element DIAL[] = {
			{0x408, 0xd2f7fa46, 541, 0, 0xcd086c25}, {0x410, 0x7be1e0f4, 568, 0, 0x0faf5a2f},
			{0x408, 0x9309e75c, 492, 0x3474, 0x457755c9}, {0x310, 0xd312f0cb, 557}, {0x318, 0x39c9eead, 510}};

		u32 Find(const Memory& m, u32 player, const Element& e)
		{
			const u32 base = m.Object(player + e.slot), node = base + e.offset;
			const u32 group = e.group ? e.group : e.slot < COUNTER ? 0x457755c9 : 0xb7a3bc7a;
			return base && m.Read(node + 8) == e.key && m.Read(node + 12) == group ? node : 0;
		}

		// The third-person dial has its own face for each rev range. Leave other cameras,
		// the manual shift light and cars with a different dial entirely on the main screen.
		void ReadDial(const Memory& m, Frame& f, u32 player, u32 car)
		{
			HotPursuitFrame panel{f};
			if ((m.Read(player + 0x300) & 0x10000060) != 0x40 || m.Read<u8>(player + 0x23))
				return;
			for (const Element& e : DIAL)
			{
				const u32 node = Find(m, player, e);
				const bool text = !e.offset && (e.slot == 0x408 || e.slot == 0x410);
				if (!node || m.Read<u16>(node + 0x28) != (text ? 0x101 : 0x102))
					return;
			}
			const u32 face = m.Read(Find(m, player, DIAL[2]) + 0x50);
			const u32 spec = m.Object(car + 12);
			if (!spec || (face != 0xc2a113c5 && face != 0xc2a1a026))
				return;
			const float rpm = m.Read<float>(car + 0x3d0), red = m.Read<float>(spec + 0x2b4), end = m.Read<float>(spec + 0x2b8);
			const s32 speed = m.Read<s32>(player + 0x658);
			const s32 gear = m.Read<s32>(car + 0x3c8);
			if (!(rpm >= 0 && rpm < 20000 && red >= 500 && red <= end && end < 20000) || speed < -999 || speed > 999 || gear < 0 || gear > 8)
				return;
			const char shift[] = {"RN1234567"[gear], 0};
			char digits[5];
			std::snprintf(digits, sizeof(digits), "%3d", std::abs(speed));
			if (!m.Text(m.Object(player + 0x408) + 0x64, digits) || !m.Text(m.Object(player + 0x410) + 0x64, shift))
				return;
			panel.speed() = std::abs(speed);
			panel.miles() = m.Read<u8>(0x31ab85) != 1;
			panel.gear() = gear == 0 ? 0 : gear == 1 ? NEUTRAL : gear - 1;
			panel.revs() = static_cast<s32>(rpm);
			panel.redLine() = static_cast<s32>(red);
			panel.dialEnd() = static_cast<s32>(end);
			panel.scene() = face == 0xc2a113c5 ? 7 : 8;
		}

		bool ReadHotPursuit(const Memory& m, Frame& f)
		{
			HotPursuitFrame panel{f};
			const u32 player = m.Object(PLAYER), state = m.Object(0x330228), race = m.Object(0x3301f0);
			const u32 mode = m.Read(0x31a8b8);
			// The pause menu keeps the car, the driver's record and all the old text.
			if (!player || !state || !race || m.Read(state) != 3 || m.Read(race) != 4 || m.Read(0x330738) != 1 ||
				m.Read(0x3304d4) != 1 || m.Read(player + 0x58) || m.Read(player + 0x304) != 0xf1f1f8e5 ||
				(mode != 1 && mode != 3) || m.Read(0x31a8bc) || m.Read(0x31a8c0))
				return false;
			const u32 features = m.Read(player + 0x300);
			if ((features & (SHOW_POSITION | SHOW_TIMES)) != (SHOW_POSITION | SHOW_TIMES))
				return false;

			const u32 car = m.Object(player + 4), driver = m.Object(car + 0x1c);
			if (!car || !driver || m.Read(car + 0x18) != player || m.Read(driver) != car)
				return false;
			const u32 count = m.Read(race + 0x18), out = mode == 3 ? m.Read(race + 0x1c) : 0;
			const u32 rank = m.Read<u8>(driver + 10), lap = m.Read<u8>(driver + 9) + 1, laps = m.Read(race + 0x644);
			if (count > 8 || out >= count || !rank || rank > count - out || m.Read(race + 0x624 + (rank - 1) * 4) != driver ||
				laps > 99 || lap > laps)
				return false;

			const auto visible = [&](const Element& e) {
				const u32 node = Find(m, player, e);
				const bool backing = e.offset && e.offset < 0xfd0;
				return node && m.Read<u16>(node + 0x28) == (backing ? 0x102 : 0x101);
			};
			for (const Element& e : PLACE)
			{
				if (!visible(e))
					return false;
			}
			for (const Element& e : TIMES)
			{
				if (!visible(e))
					return false;
			}
			const u32 board = m.Object(player + COUNTER);
			if (m.Read(board + 0xfd0 + 0x60) != 0x494a9 || m.Read(board + 0x1048 + 0x60) != 0x494a8 ||
				m.Read(board + 0x10c0 + 0x60) != 0x494aa)
				return false;
			const auto text = [&](u32 slot) { return m.Object(player + slot) + 0x64; };
			const char position[] = {static_cast<char>('0' + rank), 0};
			const char total[] = {'/', static_cast<char>('0' + count - out), 0};
			char counter[6];
			std::snprintf(counter, sizeof(counter), "%u/%u", lap, laps);
			if (!m.Text(text(POSITION), position) || !m.Text(text(TOTAL), total) || !m.Text(text(COUNTER), counter) ||
				m.Read(m.Object(player + SUFFIX) + 0x60) != 0xeeac + rank)
				return false;

			panel.rank() = rank;
			panel.cars() = count - out;
			panel.lap() = lap;
			panel.laps() = laps;
			panel.lapTime() = Clock(m, text(CURRENT));
			panel.bestLap() = Clock(m, text(RECORD));
			panel.shown() = SHOWS_RANK | SHOWS_LAP | SHOWS_CLOCK | SHOWS_BEST;
			ReadDial(m, f, player, car);
			return panel.lapTime() >= 0 && panel.bestLap() >= NO_TIME;
		}

		std::vector<Switch> HotPursuitSwitches(const Memory& m)
		{
			const u32 player = m.Object(PLAYER);
			if (!player || m.Read(player + 0x304) != 0xf1f1f8e5)
				return {};
			Frame frame{};
			const bool racing = ReadHotPursuit(m, frame);
			std::vector<Switch> words;
			const auto add = [&](u32 items, u32 address, float normal, float off, u32 proof, u32 node) {
				const u32 x = m.Read(address), shown = std::bit_cast<u32>(normal), hidden = std::bit_cast<u32>(off);
				if (x != shown && x != hidden)
					return false;
				// The game's x setter requests a redraw on the way back as well.
				words.push_back({items, address, ~0u, hidden, shown, x == hidden, proof, {{{node + 0x28, 0x04000000, 0x04000000}}}});
				return true;
			};
			const auto move = [&](std::span<const Element> elements, u32 items) {
				const auto first = words.size();
				for (const Element& e : elements)
				{
					const u32 node = Find(m, player, e);
					bool valid = node != 0;
					if (e.slot == 0x318)
					{
						// The arc is drawn from absolute points prepared when the gauge was created.
						constexpr float X[] = {566, 566, 510, 510, 510, 566, 622, 622, 622};
						const u32 points = player + 0x31c;
						valid = valid && m.Read(node + 0x6c) == points;
						for (u32 i = 0; valid && i < std::size(X); i++)
							valid = add(items, points + 20 * i, X[i], X[i] - 1600, player + e.slot, node);
					}
					else
						valid = valid && add(items, node + 0x30, e.x, -1000, node + 8, node);
					if (!valid)
					{
						words.resize(first);
						return;
					}
				}
			};
			move(PLACE, racing ? Bit(Item::Rank) : Bit(Item::Other));
			move(TIMES, racing ? Bit(Item::Lap) | Bit(Item::Times) : Bit(Item::Other));
			move(DIAL, racing && HotPursuitFrame{frame}.dialEnd() ? Bit(Item::Speed) : Bit(Item::Other));
			return words;
		}

		bool DialTexture(Bytes bytes, Texture& texture)
		{
			const Memory m{bytes};
			const u32 player = m.Object(PLAYER), node = Find(m, player, DIAL[2]);
			const u32 face = m.Object(node + 0x54);
			if (!player || !node || !face || m.Read(face + 0x24) != 0x00800080 || m.Read(face + 0x20) != m.Read(node + 0x50))
				return false;
			const u32 key = m.Read(face + 0x20);
			texture.pixel_crc = key == 0xc2a113c5 ? 0x54421e8a : key == 0xc2a1a026 ? 0x04dbd1e8 : 0;
			texture.pixels = m.Object(face + 0x90);
			texture.palette = m.Object(face + 0x94);
			return texture.pixel_crc && texture.pixels.address && texture.palette.address;
		}

		constexpr Texture LETTERS[] = {
			{"place", 64, 1024, 4, Layout::Linear, 0x19d4d00, 0x19b8a80, 0x7b9b2768, 0xa3c028cb},
			{"clock", 128, 256, 4, Layout::Upload32, 0x1b75d00, 0x1b65a80, 0xcf872ea2},
			{"speed", 512, 512, 4, Layout::Upload32, 0x1b79d00, 0x1b65ac0, 0x20305b16},
			{"needle", 24, 112, 8, Layout::Linear, 0x19c2f00, 0x19b5780, 0xcb61a1b3, 0xa4575517},
			{"dial", 128, 128, 8, Layout::Upload, 0, 0, 0, 0, 0, DialTexture},
		};
	} // namespace

	constexpr Panel HotPursuitPanel = {.read = ReadHotPursuit, .memory = LETTERS, .switches = HotPursuitSwitches};
} // namespace GamePanels

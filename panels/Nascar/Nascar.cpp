// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// NASCAR 2005, US disc. The digital gauges and lap clock have their own refresh intervals.
// Read the text sent to the renderer, which can be several updates behind the car.

#include "GamePanels/NascarFrame.h"
#include "GamePanels/Panel.h"

#include <bit>
#include <string_view>

namespace GamePanels
{
	namespace
	{
		constexpr u32 DISPLAY = 0x5befc0;
		constexpr u32 CLIP = 0x434898, MOVIE = 0x0d, TEXT = 0x0f, LEVEL = 0x12;
		constexpr u32 ALPHA = 0x28, VISIBLE = 0x48, PARENT = 0x4c, DATA = 0x50, PREVIOUS = 0x54, NEXT = 0x58;

		bool Racing(const Memory& m)
		{
			// One driver, a race, and the conditions for sending GaugesVisibility with the gauges on.
			if (m.Read<u8>(0x486259) != 1 || m.Read(0x4a5db0) != 3 || !m.Read<u8>(0x411248) ||
				!m.Read<u8>(0x4d1884) || !m.Read(0x4d1888))
				return false;

			// The player's entry in the field must still own its record in the array of car instruments.
			const u32 driver = m.Object(0x4918a0), cars = m.Object(0x403b4c), count = m.Read<u8>(0x48625b);
			const u32 index = driver - 0x486320;
			return count <= 43 && index < count * 0x420 && index % 0x420 == 0 && !m.Read(driver + 0xc) &&
				!m.Read(driver + 0x24) && !m.Read<u8>(driver + 0x2c) && cars && m.Object(driver + 0x20) == cars + index / 0x420 * 0x50;
		}

		// Every list begins with a sentinel. Walk in drawing order, including the root list of movie levels.
		struct List
		{
			const Memory& m;
			u32 parent, previous;

			List(const Memory& memory, u32 owner, u32 list)
				: m(memory), parent(owner), previous(list ? m.Object(list) : 0)
			{
			}

			List(const Memory& memory, u32 owner)
				: List(memory, owner, owner ? memory.Object(memory.Object(owner + DATA) + 0x24) : 0)
			{
			}

			u32 Find(u32 depth, u32 kind, std::string_view name = {}, bool skip = true)
			{
				for (int i = 0; previous && i < 64; ++i)
				{
					const u32 node = m.Object(previous + NEXT);
					if (!node || m.Read(node + 4) != CLIP || m.Read(node + PREVIOUS) != previous || m.Read(node + PARENT) != parent)
						return 0;
					previous = node;
					if (skip && m.Read(node + 8) < depth)
						continue;
					if (m.Read(node + 8) != depth || (m.Read(node) & 0x803f) != (0x8000 | kind) || !m.Object(node + DATA))
						return 0;
					const u32 key = m.Object(node + 12), visibility = m.Object(node + VISIBLE);
					if (!name.empty() && (!key || !m.Text(key + 8, name)))
						return 0;
					const float alpha = m.Read<float>(node + ALPHA);
					if (!(alpha > 0 && alpha <= 1) || (m.Read(node + VISIBLE) && (!visibility || !(m.Read<float>(visibility + 0x2c) >= 0.5f))))
						return 0;
					return node;
				}
				return 0;
			}

			bool End() const { return previous && !m.Read(previous + NEXT); }
		};

		// A text field holds a counted string and a second copy in its drawing record.
		std::string_view Letters(const Memory& m, u32 node)
		{
			if (!node)
				return {};
			const u32 data = m.Object(node + DATA);
			const u32 string = m.Object(data + 0x18), drawing = m.Object(data + 0x20);
			if (!string || !drawing || m.Read(data + 0x14) != 0x434998 || drawing == 0x4294f0)
				return {};
			const u32 text = m.Object(drawing + 0x30), length = m.Read<u16>(string + 2);
			if (!text || !length || length > 9 || m.Read<u8>(string + 8 + length))
				return {};
			const std::string_view value(reinterpret_cast<const char*>(m.bytes.data() + string + 8), length);
			return m.Text(text, value) ? value : std::string_view{};
		}

		s32 Number(std::string_view text)
		{
			if (text.empty() || text.size() > 5)
				return -1;
			s32 n = 0;
			for (const char c : text)
			{
				if (c < '0' || c > '9')
					return -1;
				n = n * 10 + (c - '0');
			}
			return n;
		}

		s32 Time(std::string_view text)
		{
			if (text == "--:--.---")
				return NO_TIME;
			const size_t colon = text.find(':');
			const s32 minutes = colon == text.npos ? 0 : Number(text.substr(0, colon));
			if (colon != text.npos)
				text.remove_prefix(colon + 1);
			if (minutes < 0 || minutes > 99 || (text.size() != 6 && (minutes || text.size() != 5)) || text[text.size() - 4] != '.')
				return -2;
			const s32 seconds = Number(text.substr(0, text.size() - 4)), ms = Number(text.substr(text.size() - 3));
			return seconds >= 0 && seconds < 60 && ms >= 0 ? (minutes * 60 + seconds) * 1000 + ms : -2;
		}

		// The cluster can switch to timing a pit stop. Its lookup table has one key and value pointer per slot.
		bool LapClocks(const Memory& m, u32 cluster)
		{
			const u32 vars = m.Object(m.Object(cluster + DATA) + 12);
			const u32 size = m.Read(vars), entries = m.Object(vars + 4);
			if (!vars || !entries || size > 64)
				return false;
			bool shown = false, laps = false;
			for (u32 i = 0; i < size; ++i)
			{
				const u32 key = m.Object(entries + 8 * i), value = m.Object(entries + 8 * i + 4);
				if (!key || !value || (m.Read(value) & 0x803f) != 0x8005)
					continue;
				if (m.Text(key + 8, "bTimeClusterVisible"))
					shown = m.Read(value + 8) == 1;
				if (m.Text(key + 8, "bPitTimerVisible"))
					laps = m.Read(value + 8) == 0;
			}
			return shown && laps;
		}

		struct Gauges
		{
			u32 position = 0, laps = 0, clocks = 0;

			bool Read(const Memory& m, Frame& f)
			{
				NascarFrame panel{f};
				const u32 display = m.Object(DISPLAY);
				if (!display || !Racing(m))
					return false;
				List levels(m, 0, m.Object(display + 0x122c));
				const u32 root = levels.Find(4, LEVEL);
				const u32 player = List(m, root).Find(17, MOVIE, "OneP_P1");
				List board(m, player);
				const u32 dash = board.Find(29, MOVIE, "DigitalGaugeComp");
				position = board.Find(72, MOVIE, "PositionComp");
				laps = board.Find(76, MOVIE, "LapCounterComp");
				clocks = board.Find(84, MOVIE, "TimeClusterComp");
				if (!root || !player || !dash || !position || !laps || !clocks)
					return false;

				List dial(m, dash);
				const u32 speed = dial.Find(14, TEXT, "SpeedText");
				const u32 gear = dial.Find(15, TEXT, "GearText");
				const u32 rpm = dial.Find(16, TEXT, "RPMText");
				panel.speed() = Number(Letters(m, speed));
				panel.revs() = Number(Letters(m, rpm));
				const auto shift = Letters(m, gear);
				if (shift.size() != 1 || (shift != "N" && shift != "R" && (shift[0] < '1' || shift[0] > '4')) ||
					panel.speed() < 0 || panel.speed() > 999 || panel.revs() < 0 || panel.revs() > 20000)
					return false;
				panel.gear() = shift == "N" ? NEUTRAL : shift == "R" ? 0 : shift[0] - '0';
				panel.miles() = 1;

				const auto counter = [&](u32 group, std::string_view label) {
					List list(m, group);
					if (!list.Find(1, 0x0c, {}, false))
						return std::string_view{};
					const auto value = Letters(m, list.Find(2, TEXT, {}, false));
					return Letters(m, list.Find(3, TEXT, {}, false)) == label && list.End() ? value : std::string_view{};
				};
				panel.rank() = Number(counter(position, "pos"));
				const auto lap = counter(laps, "lap");
				const size_t split = lap.find('/');
				if (panel.rank() < 1 || panel.rank() > m.Read<u8>(0x48625b) || split == lap.npos)
					return false;
				panel.lap() = Number(lap.substr(0, split));
				panel.laps() = Number(lap.substr(split + 1));
				if (panel.laps() < 1 || panel.laps() > 999 || panel.laps() != m.Read<u16>(0x48625e) || panel.lap() < 0 || panel.lap() > panel.laps())
					return false;

				List times(m, clocks);
				if (!LapClocks(m, clocks) || !times.Find(1, 0x0c, {}, false) || !times.Find(2, 0x0c, {}, false) || !times.Find(3, 0x0c, {}, false) ||
					Letters(m, times.Find(4, TEXT, {}, false)) != "prev lap" || Letters(m, times.Find(5, TEXT, {}, false)) != "lap time" ||
					Letters(m, times.Find(6, TEXT, {}, false)) != "best lap")
					return false;
				panel.lastLap() = Time(Letters(m, times.Find(7, TEXT, "PrevLap", false)));
				panel.lapTime() = Time(Letters(m, times.Find(8, TEXT, "LapTime", false)));
				panel.bestLap() = Time(Letters(m, times.Find(9, TEXT, "BestLap", false)));
				panel.shown() = SHOWS_RANK | SHOWS_LAP | SHOWS_CLOCK | SHOWS_LAST | SHOWS_BEST;
				return times.End() && panel.lastLap() >= NO_TIME && panel.lapTime() >= NO_TIME && panel.bestLap() >= NO_TIME;
			}
		};

		bool ReadNascar(const Memory& m, Frame& f)
		{
			return Gauges{}.Read(m, f);
		}

		// Keep the dashboard intact. The same face carries the fuel, drafting, brake and stability indicators.
		std::vector<Switch> NascarSwitches(const Memory& m)
		{
			Gauges gauges;
			Frame frame{};
			const bool racing = gauges.Read(m, frame);
			if (!gauges.position || !gauges.laps || !gauges.clocks)
				return {};

			// When the cluster switches to pit timing, give it back even while the page holds its last reading.
			const auto move = [racing](Item item, u32 node, float y) -> Switch {
				return {Bit(racing ? item : Item::Other), node + 0x24, ~0u, std::bit_cast<u32>(1024.0f), std::bit_cast<u32>(y), false, node + DATA};
			};
			const Switch words[] = {
				move(Item::Rank, gauges.position, -192.15f),
				move(Item::Lap, gauges.laps, -171.15f),
				move(Item::Times, gauges.clocks, 108.5f),
			};
			return FixedSwitches(m, words);
		}
	} // namespace

	constexpr Panel NascarPanel = {.read = ReadNascar, .memory = {}, .switches = NascarSwitches};
} // namespace GamePanels

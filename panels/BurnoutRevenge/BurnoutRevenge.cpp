// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Burnout Revenge, the single-player timed run with a medal to beat.

#include "GamePanels/BurnoutRevengeFrame.h"
#include "GamePanels/Panel.h"

namespace GamePanels
{
	namespace
	{
		struct Gauge
		{
			Item item;
			u32 object, type, first_picture, pictures, group, groups, offset;
		};

		// The boost meter owns four groups. Only its third contains the gauge.
		constexpr Gauge GAUGES[] = {
			{Item::Speed, 0x1c03ac0, 0x49f678, 0x20, 3, 0, 1, 0},
			{Item::Goal, 0x1c049e0, 0x49f2e0, 0x24, 2, 1, 1, 0},
			{Item::Times, 0x1c04880, 0x49f308, 0x20, 4, 2, 1, 0},
			{Item::Energy, 0x1c02bf0, 0x49f2b8, 0x56c, 1, 6, 4, 2},
		};

		constexpr u32 HIDDEN = 1, OURS = 0x100;
		constexpr u32 HUD = 0x1c024a0, GROUPS = 0x1c05530;
		constexpr u32 Group(const Gauge& gauge) { return GROUPS + 16 * (gauge.group + gauge.offset); }

		// On the European disc the data moved by 0x280 and the classes by 0x180.
		template <u32 D>
		bool TimedRun(const Memory& m)
		{
			constexpr u32 hud = HUD + D, classes = D ? 0x180 : 0;
			if (m.Read(hud + 0x5d4) != 1 || m.Read(hud + 0x5d8) != 3 || !m.Object(hud + 0x2e0) ||
				m.Object(hud + 0x2b4) != GROUPS + D || m.Read(hud + 0x2b8) != 18)
				return false;

			// Check the group and every picture in its list before taking it off the screen.
			for (const Gauge& gauge : GAUGES)
			{
				const u32 object = gauge.object + D, group = Group(gauge) + D;
				const u32 transform = m.Object(object + 4);
				if (m.Object(object) != hud || !transform || m.Read(object + 0x1c) != gauge.type + classes ||
					m.Read(object + 0xc) != (gauge.groups << 16 | gauge.group) || m.Read<u8>(object + 0x18) ||
					m.Object(group + 4) != hud + 0x2a0)
					return false;
				u32 link = group + 8;
				if (m.Object(object + gauge.first_picture) != m.Object(link) + 8)
					return false;
				for (u32 i = 0; i < gauge.pictures; i++)
				{
					const u32 node = m.Object(link);
					if (!node || m.Object(node + 0x40) != transform)
						return false;
					link = node;
				}
				if (m.Read(link))
					return false;
			}
			return true;
		}

		template <u32 D>
		bool ReadRevenge(const Memory& m, Frame& f)
		{
			BurnoutRevengeFrame panel{f};
			constexpr u32 speed = D + 0x1c03ac0, goal = D + 0x1c049e0, boost = D + 0x1c02bf0;
			constexpr u32 driver = D + 0x1ed8070, car = D + 0x1dd2490;
			if (!TimedRun<D>(m) || !m.Read<u8>(D + 0x1bfe7bb) || m.Read<u8>(D + 0x1c0f906) ||
				m.Read<u8>(D + 0x1eff24b) || m.Read<u8>(D + 0x54b91f) || m.Read(HUD + D + 0x274) != 2 ||
				m.Read(D + 0x1ec7480) != 1 || m.Object(speed + 0x2c) != car || m.Object(boost + 0x6cc) != driver ||
				m.Read<u8>(boost + 0x555))
				return false;

			for (const Gauge& gauge : GAUGES)
			{
				const float fade = m.Read<float>(m.Object(gauge.object + D + 4) + 0x1c);
				if (!(fade > 0 && fade <= 1) || (m.Read(Group(gauge) + D) & (HIDDEN | OURS)) == HIDDEN)
					return false;
			}

			// The last speed sent to the number, in metres per second.
			const float metres = m.Read<float>(speed + 0x3c);
			if (!(metres >= 0 && metres < 250 && std::abs(metres - m.Read<float>(car + 0xac)) < 3))
				return false;
			panel.miles() = m.Read(D + 0x4efee4) < 2;
			panel.speed() = static_cast<s32>(metres * (panel.miles() ? 2.2369363f : 3.6000001f));

			// The clock returns zero until the first timing point. The target changes from gold to silver to bronze.
			const u32 event = m.Object(D + 0x54b8e8);
			if (!event || m.Object(event) != D + 0x51c7d0 || m.Read(D + 0x51c7d0 + 0x118) != (D ? 0x49dbf8 : 0x49da78))
				return false;
			const float seconds = m.Read<s32>(driver + 0x24f4) < 0 ? 0 : m.Read<float>(driver + 0x2578);
			const u32 medal = m.Read(goal + 0xa4);
			if (!(seconds >= 0 && seconds < 6000) || medal > 2)
				return false;
			const float target = m.Read<float>(goal + 0x38 + medal * 4);
			const u32 label = m.Object(goal + 0x24);
			if (!(target > 0 && target < 6000) || !label || m.Object(label + 0x28) != goal + 0x44 + medal * 32)
				return false;
			const s32 whole = static_cast<s32>(seconds);
			panel.lapTime() = whole * 1000 + static_cast<s32>((seconds - whole) * 100) * 10;
			panel.medal() = medal;
			panel.aimCount() = std::lround(target * 1000);

			// Read the animated fill, which can lag behind the amount the car has.
			const float fill = m.Read<float>(boost + 0x528);
			const u32 factor = m.Read<u8>(boost + 0x53c);
			if (factor < 1 || factor > 4 || !(fill >= 0 && fill <= 1))
				return false;
			panel.boost() = std::lround(fill * 1000);
			panel.factor() = factor;
			return true;
		}

		template <u32 D>
		std::vector<Switch> RevengeSwitches(const Memory& m)
		{
			if (!TimedRun<D>(m))
				return {};
			std::vector<Switch> switches;
			switches.reserve(std::size(GAUGES));
			for (const Gauge& gauge : GAUGES)
			{
				const u32 group = Group(gauge) + D;
				// The game turns bit zero at the end of a fade. Leave its hidden groups hidden on return.
				const bool visible = m.Read<float>(m.Object(gauge.object + D + 4) + 0x1c) > 0;
				switches.push_back({Bit(visible ? gauge.item : Item::Other), group, HIDDEN | OURS, HIDDEN | OURS,
					visible ? 0 : HIDDEN, (m.Read(group) & OURS) != 0, group + 8});
			}
			return switches;
		}

		template <u32 D>
		constexpr Texture TEXTURES[] = {
			{"bronze", 64, 64, 4, Layout::Upload, D + 0x62a190, D + 0x62aa10, 0x213b693a},
			{"silver", 64, 64, 4, Layout::Upload, D + 0x62b890, D + 0x62c110, 0xe618afab},
			{"gold", 64, 64, 4, Layout::Upload, D + 0x62ad10, D + 0x62b590, 0x2ac802d5},
			{"tread", 32, 32, 4, Layout::Upload, D + 0x590b90, D + 0x590e10, 0xac97e455},
			{"plate", 8, 8, 4, Layout::Upload, D + 0x58d310, D + 0x58d410, 0x10abcb28},
			{"type", 256, 512, 4, Layout::Upload, D + 0x85c110, D + 0x86c190, 0x0349d5fe},
			{"clock top", 64, 64, 4, Layout::Upload, D + 0x871b90, D + 0x872c10, 0x844b5ed9},
			{"clock bottom", 64, 64, 4, Layout::Upload, D + 0x872390, D + 0x872c10, 0x677dbd2f},
		};
		template <u32 D>
		constexpr Panel PANEL = {.read = ReadRevenge<D>, .memory = TEXTURES<D>, .switches = RevengeSwitches<D>};
	} // namespace

	constexpr Panel BurnoutRevengePanel = PANEL<0>;
	constexpr Panel BurnoutRevengeEuropePanel = PANEL<0x280>;
} // namespace GamePanels

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Dragon Ball Z: Budokai Tenkaichi 3 and Dragon Ball Z: Sparking! Meteor.

#include "GamePanels/TenkaichiFrame.h"
#include "GamePanels/Panel.h"

namespace GamePanels
{
	namespace
	{
		struct Program
		{
			u32 display, pause, draw;
		};
		constexpr Program US{0x2feb3c, 0x3337b8, 0x21cc08};
		constexpr Program EUROPE{0x2fffbc, 0x3305f8, 0x21d158};
		constexpr Program JAPAN{0x2feb3c, 0x3337b8, 0x21ca78};

		// The manager and its battle gauges both point to the root of the display list.
		constexpr u32 ROOT = 0xb60;
		u32 Gauges(const Memory& m, const Program& p)
		{
			const u32 manager = m.Object(p.display), bars = m.Object(p.display + 12), root = bars + ROOT;
			if (!manager || !bars || m.Object(manager) != root || m.Object(bars + 8) != root ||
				m.Read(root + 0x30) != p.draw || m.Read(root + 0x68) != p.draw + 0x80)
				return 0;
			return bars;
		}

		template <const Program& p>
		bool ReadFight(const Memory& m, Frame& f)
		{
			TenkaichiFrame panel{f};
			const u32 bars = Gauges(m, p);
			if (!bars || !(m.Read(m.Object(p.display) + 0x30) & 1) || (m.Read(p.pause) & 0x100))
				return false;

			// The two columns follow screen order. During a hit the red bar lags the green one.
			for (u32 side = 0; side < 2; side++)
			{
				const u32 column = bars + 4 * side;
				const u32 health = m.Read(column + 0x30), trail = m.Read(column + 0x28);
				const u32 ki = m.Read(column + 0x78), stock = m.Read(column + 0x70);
				const u32 fighter = m.Object(column + 0x1f0), face = m.Read(fighter + 12);
				if (!fighter || face > 255 || health > 100000 || trail > 100000 || ki > 100000 || stock > 700000)
					return false;
				panel.scene() |= face << (8 * side);
				(side ? panel.foeHealth() : panel.health()) = health;
				panel.trail(side) = trail;
				panel.ki(side) = ki;
				panel.stock(side) = stock;
			}
			return true;
		}

		// The game visits all nodes to update them before it visits the visible ones to draw. The parent
		// also holds the status icons, so leave its children running and take only its six frame pieces.
		template <const Program& p>
		std::vector<Switch> FightSwitches(const Memory& m)
		{
			const u32 bars = Gauges(m, p);
			if (!bars)
				return {};
			// Give the game its ordinary gauges back when its special energy display starts.
			const bool special = m.Read(bars + 0xe8) || m.Read(bars + 0xec);
			const u32 items = Bit(Item::Health) | Bit(Item::Energy) | Bit(Item::Magic) | (special ? Bit(Item::Other) : 0);
			const u32 root = bars + ROOT;
			if (m.Read(root + 0x6c) != p.draw + 0x29d0)
				return {};
			std::vector<Switch> words = {{items, root + 0x58, ~0u, 0, 6, false, root + 0x6c}};
			constexpr struct
			{
				u32 offset, draw;
			} parts[] = {{0x70, 0x2720}, {0xa8, 0x2478}, {0xe0, 0x29d0}, {0x1c0, 0x2798}, {0x268, 0x2878}};
			for (const auto& part : parts)
			{
				const u32 node = root + part.offset;
				if (m.Read(node + 0x34) != p.draw + part.draw)
					return {};
				words.push_back({items, node, ~0u, 1, 0, false, node + 0x34});
			}
			return FixedSwitches(m, words);
		}

		// Each fighter has two portraits. The first one is made from a 32 x 32 transfer and a 16 x 16 palette.
		template <const Program& p, u32 side>
		bool Portrait(Bytes bytes, Texture& texture)
		{
			const Memory m{bytes};
			const u32 bars = Gauges(m, p);
			if (!bars)
				return false;
			// The ordinary drawing copies this pointer to the display. Read it at its source even while hidden.
			const u32 fighter = m.Object(bars + 0x1f0 + 4 * side);
			const u32 face = fighter ? m.Object(fighter + 0x50) : 0;
			if (!face || face + 0x1580 > bytes.size() || m.Read(face) != 2 || m.Object(face + 0x10) != face + 0x20)
				return false;
			const u32 image = m.Object(face + 0x58), palette = m.Object(face + 0x5c);
			if (image != face + 0xa0 || palette != face + 0x1120 || m.Read(image + 0x30) != 32 ||
				m.Read(image + 0x34) != 32 || m.Read(palette + 0x30) != 16 || m.Read(palette + 0x34) != 16)
				return false;
			texture.pixels = image + 0x60;
			texture.palette = palette + 0x60;
			return true;
		}

		template <const Program& p>
		constexpr Texture FACES[] = {
			{"left", 64, 64, 8, Layout::Upload, 0, 0, 0, 0, 0, Portrait<p, 0>},
			{"right", 64, 64, 8, Layout::Upload, 0, 0, 0, 0, 0, Portrait<p, 1>},
		};

		template <const Program& p>
		constexpr Panel PANEL = {.read = ReadFight<p>, .memory = FACES<p>, .switches = FightSwitches<p>};
	} // namespace

	constexpr Panel Tenkaichi3Panel = PANEL<US>;
	constexpr Panel Tenkaichi3EuropePanel = PANEL<EUROPE>;
	constexpr Panel SparkingMeteorPanel = PANEL<JAPAN>;
} // namespace GamePanels

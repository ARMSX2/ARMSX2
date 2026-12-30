// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Prince of Persia: Warrior Within, the US and European discs.

#include "GamePanels/WarriorWithinFrame.h"
#include "GamePanels/Panel.h"

namespace GamePanels
{
	namespace
	{
		struct Program
		{
			u32 player, world, enabled, sprite, arc, textures;
		};

		constexpr Program US = {0x7b86c0, 0x7bc4c0, 0x7baefc, 0x7b3470, 0x7b3420, 0x82c130};
		constexpr Program EUROPE = {0x7b7cc0, 0x7bbac0, 0x7ba4f8, 0x7b2a70, 0x7b2a20, 0x82b930};

		u32 Variables(const Memory& m, u32 actor)
		{
			const u32 script = actor ? m.Object(actor + 0x18) : 0;
			const u32 instance = script ? m.Object(script + 4) : 0;
			return instance ? m.Object(instance + 0x48) : 0;
		}

		// The game also caches the last layer it touched. Walk the current world's list to get the live one.
		u32 Dial(const Memory& m, const Program& p)
		{
			const u32 world = m.Object(p.world);
			u32 layer = world ? m.Object(world + 0x4a8) : 0;
			for (u32 i = 0; layer && i < 64; i++, layer = m.Object(layer + 0x14))
			{
				if (m.Read<u16>(layer + 4) == 20)
					return m.Read<u8>(layer) == 24 ? layer : 0;
			}
			return 0;
		}

		u32 Element(const Memory& m, u32 dial, u32 slot, u32 type)
		{
			const u32 node = m.Object(dial + 0x14 + slot * 4);
			return node && m.Read(node) == type ? node : 0;
		}

		template <const Program& P>
		bool ReadWarriorWithin(const Memory& m, Frame& f)
		{
			WarriorWithinFrame panel{f};
			const u32 layer = Dial(m, P);
			if (!layer || (m.Read<u16>(layer + 2) & 0x81) != 1)
				return false;
			const u32 dial = m.Object(layer + 8);
			const u32 display = Variables(m, m.Object(layer + 0x10));
			const u32 enabled = m.Object(P.enabled);
			if (!dial || !display || !enabled || m.Read(enabled) != 1 || m.Read(display + 0x190) != 20 ||
				m.Read(display + 0x8c) != 0 || m.Read(display + 0xe4) != 1)
				return false;
			const float alpha = m.Read<float>(dial + 0x10);
			if (!(alpha > 0 && alpha <= 1))
				return false;

			// The interface keeps its own copy, including the life upgrades and the number of unlocked tanks.
			const u32 prince = Variables(m, m.Object(P.player));
			const u32 life = m.Read(display + 0x90), capacity = m.Read(display + 0xb0);
			const u32 sand = m.Read(display + 0xd4), tanks = m.Read(display + 0xec);
			if (!prince || !capacity || capacity > 375 || life > capacity || tanks > 6 || sand > tanks ||
				life != m.Read(prince + 0x1f4) || capacity != m.Read(prince + 0x1490) ||
				sand != m.Read(prince + 0xa94) || tanks != m.Read(prince + 0x11c8))
				return false;

			// The white arc measures different powers. The game clips its texture to the same fraction in all modes.
			const u32 arc = Element(m, dial, 6, P.sprite);
			const float time = m.Read<float>(display + 0x68);
			if (!arc || !(time >= 0 && time <= 1) || time != m.Read<float>(arc + 0x50))
				return false;

			panel.health() = life;
			panel.capacity() = capacity;
			panel.magic() = sand;
			panel.magicCap() = tanks;
			panel.timeLeft() = std::lround(time * 1000);
			panel.shown() = m.Read(display + 0xa4) != 0;
			return true;
		}

		template <const Program& P>
		std::vector<Switch> WarriorWithinSwitches(const Memory& m)
		{
			const u32 layer = Dial(m, P);
			const u32 dial = layer ? m.Object(layer + 8) : 0;
			if (!dial)
				return {};

			// The same layer carries the boss and weapon. Leave their slots alone. The life rings change their
			// visibility as the Prince takes damage, but their horizontal positions are fixed.
			constexpr u32 items = Bit(Item::Health) | Bit(Item::Magic) | Bit(Item::Clock);
			constexpr u32 outside = 0xc0400000; // -3 screen widths
			std::vector<Switch> words;
			words.reserve(29);
			for (const u32 i : {1u, 2u, 3u, 30u, 31u, 32u, 33u, 34u, 35u})
			{
				const u32 arc = Element(m, dial, i, P.arc);
				const u32 x = i < 33 ? 0x3da3d70a : 0x3dc18937;
				if (!arc || m.Read<u32>(arc + 0x34) != (i < 33 ? 0x3dcac083 : 0x3e44ea4b))
					return {};
				const u32 here = m.Read(arc + 0x30);
				if ((here != x && here != outside) || (!words.empty() && words.front().marked != (here == outside)))
					return {};
				words.push_back({items, arc + 0x30, ~0u, outside, x, here == outside, arc});
			}

			// The game sets the positions of the sand and time sprites every frame. Only their draw bit is
			// constant. A clear bit belongs to us only with all nine rings already off screen.
			const bool moved = words.front().marked;
			for (u32 i = 0; i <= 24; i = (i == 0 ? 6 : i + 1))
			{
				const u32 sprite = Element(m, dial, i, P.sprite);
				if (!sprite || (!moved && !(m.Read(sprite + 4) & 1)))
					return {};
				words.push_back({items, sprite + 4, 1, 0, 1, moved && !(m.Read(sprite + 4) & 1), sprite});
			}
			return words;
		}

		template <const Program& P, u32 Index>
		bool FindPicture(Bytes memory, Texture& t)
		{
			const Memory m{memory};
			const u32 textures = m.Object(P.textures), palettes = m.Object(P.textures + 4);
			if (!textures || !palettes)
				return false;
			const u32 entry = textures + Index * 40;
			if (m.Read<u16>(entry + 4) != t.width || m.Read<u16>(entry + 6) != t.height)
				return false;
			const u32 palette = m.Read<u16>(entry + 8) & 0x7fff;
			t.pixels = Place(entry, 0x60);
			t.palette = Place(palettes + palette * 20, 0x60);
			return true;
		}

		template <const Program& P>
		constexpr Texture TEXTURES[] = {
			{"dial", 128, 128, 8, Layout::Upload, 0, 0, 0xdbd6e665, 0, 0, FindPicture<P, 252>},
			{"time", 32, 16, 8, Layout::Upload, 0, 0, 0x8eb60c1a, 0, 0, FindPicture<P, 253>},
			{"power", 32, 16, 8, Layout::Upload, 0, 0, 0xeee7e41f, 0, 0, FindPicture<P, 255>},
			{"sand", 16, 16, 8, Layout::Upload, 0, 0, 0xa3a09137, 0, 0, FindPicture<P, 256>},
			{"life", 64, 64, 8, Layout::Upload, 0, 0, 0x2c4b872b, 0, 0, FindPicture<P, 278>},
		};

		template <const Program& P>
		constexpr Panel PANEL = {.read = ReadWarriorWithin<P>, .memory = TEXTURES<P>, .switches = WarriorWithinSwitches<P>};
	} // namespace

	constexpr Panel WarriorWithinPanel = PANEL<US>;
	constexpr Panel WarriorWithinEuropePanel = PANEL<EUROPE>;
} // namespace GamePanels

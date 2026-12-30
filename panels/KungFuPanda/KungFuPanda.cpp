// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Kung Fu Panda, the US disc.

#include "GamePanels/KungFuPandaFrame.h"
#include "GamePanels/Panel.h"

namespace GamePanels
{
	namespace
	{
		constexpr u32 UI = 0x785c20, HUD = UI + 0x30;
		constexpr u32 PORTRAIT = 0x8c, DRAGON = 0x90, LIFE = 0x94, CHI = 0x98, COIN = 0x110;

		// The display keeps meshes by pointer and portraits by name. The two low bits of the parent are flags.
		u32 Find(const Memory& m, u32 tree, u32 key, u32 offset)
		{
			u32 parent = tree, node = m.Object(tree);
			for (int depth = 0; node && node != tree && depth < 16; depth++)
			{
				if ((m.Read(node + 8) & ~3u) != parent)
					return 0;
				const u32 value = m.Read(node + offset);
				if (value == key)
					return node;
				parent = node;
				node = m.Object(node + (value < key ? 4 : 0));
			}
			return 0;
		}

		u32 MeshNode(const Memory& m, u32 hud, u32 offset, u32 name)
		{
			const u32 mesh = m.Object(hud + offset);
			const u32 id = mesh ? m.Object(mesh) : 0;
			return id && m.Read(id) == name ? Find(m, hud + 0x80, mesh, 0x10) : 0;
		}

		struct Ring
		{
			u32 frame, life, chi, portrait;
		};

		bool RingOf(const Memory& m, u32 hud, Ring& ring)
		{
			if (!hud || m.Object(hud + 0x84) != hud + 0x80 ||
				m.Object(hud + 0xa0) != m.Object(hud + LIFE) || m.Object(hud + 0xa8) != m.Object(hud + CHI))
				return false;
			ring.frame = MeshNode(m, hud, DRAGON, 0x09e474df);
			ring.life = MeshNode(m, hud, LIFE, 0x6cb2ebbf);
			ring.chi = MeshNode(m, hud, CHI, 0x03d8d17b);
			ring.portrait = Find(m, hud + 0xc4, m.Read(hud + 0xd0), 0xc);
			return ring.frame && ring.life && ring.chi && ring.portrait && m.Read(ring.portrait + 0x10) &&
				MeshNode(m, hud, PORTRAIT, 0x1a7bc015);
		}

		bool ReadPanda(const Memory& m, Frame& f)
		{
			KungFuPandaFrame panel{f};
			// The video and loading paths bypass the drawing of the world. Only mode 2 draws the
			// single-player gauges. Mode 3 (journal) leaves the whole display and the player alive.
			const u32 loading = m.Object(UI + 0x3c);
			if (m.Read(0x6998a4) || m.Read(0x694e00) || m.Read(0x694edc) || m.Read<u8>(0x6b946c) ||
				m.Read<u16>(UI + 0x18) != 2 || (m.Read(UI + 0x3c) && (!loading || !(m.Read(loading + 0xf8) & 0x800))))
				return false;

			const u32 hud = m.Object(HUD);
			Ring ring;
			if (!RingOf(m, hud, ring) || !m.Read(hud + 0xd0))
				return false;
			const u32 actor = m.Object(hud + 0xac), handle = m.Object(hud + 0xb0);
			if (!actor || !handle || actor != m.Object(hud + 0xb4) || handle != m.Object(hud + 0xb8) ||
				!m.Read<u16>(handle) || m.Object(handle + 4) != actor || m.Read(handle + 8) != 0x64bff8)
				return false;

			// The game rounds both fractions to whole percentages before setting these animation frames.
			const float life = m.Read<float>(ring.life + 0xc4), chi = m.Read<float>(ring.chi + 0xc4);
			if (!(life >= 0 && life <= 100 && life == std::floor(life) && chi >= 0 && chi <= 100 && chi == std::floor(chi)))
				return false;
			const u8 show = m.Read<u8>(hud + 0x11c);
			const s32 coins = m.Read<s32>(hud + 0x120);
			if (show > 1 || (show && (coins < 0 || coins != m.Read<s32>(0x6a6b20))))
				return false;
			panel.health() = static_cast<s32>(life);
			panel.energy() = static_cast<s32>(chi);
			panel.money() = show ? coins : -1;
			panel.scene() = m.Read(ring.portrait + 0x10);
			return true;
		}

		std::vector<Switch> PandaSwitches(const Memory& m)
		{
			// Use the game's own skips for an absent portrait and for an expired coin counter.
			// The other meshes in this display include the boss, objectives and the clock.
			constexpr u32 ring = Bit(Item::Health) | Bit(Item::Energy);
			constexpr Switch skips[] = {
				{ring, 0x37038c, ~0u, 0x1000006f, 0x1057006f},
				{Bit(Item::Money), 0x37006c, ~0u, 0x10000022, 0x10400022},
			};
			auto words = FixedSwitches(m, skips);
			if (words.empty())
				return {};
			const u32 hud = m.Object(HUD);
			Ring parts;
			if (!RingOf(m, hud, parts) || !MeshNode(m, hud, COIN, 0x355dfe3b))
				return {};
			for (const u32 node : {parts.frame, parts.life, parts.chi})
			{
				// These three flags are set once when the display is built. Only the drawing tests them.
				const u8 flag = m.Read<u8>(node + 0x114);
				if (flag > 1 || (!flag && !words[0].marked))
					return {};
				words.push_back({ring, node + 0x114, 0xff, 0, 1, !flag, node + 0x10});
			}
			return words;
		}

		// The portrait's draw would bind this texture to its material. Find it by the same name in
		// the texture list, even while the game skips that draw.
		u32 PortraitImage(const Memory& m, u32 key)
		{
			u32 list = m.Object(0x62b4a8);
			s32 level = m.Read<s32>(0x62b4ac);
			for (int steps = 0; list && level >= 0 && level < 16 && steps < 64; steps++)
			{
				const u32 next = m.Object(list + 4 + 4 * level);
				if (next)
				{
					const u32 image = m.Object(next);
					if (!image)
						return 0;
					const u32 name = m.Read(image + 0x7c);
					const u32 id = (name & 1) ? name : m.Read(m.Object(image + 0x7c));
					if (key == id)
						return image;
					if (key > id)
					{
						list = next;
						continue;
					}
				}
				level--;
			}
			return 0;
		}

		u32 MaterialImage(const Memory& m, u32 offset)
		{
			const u32 hud = m.Object(HUD), mesh = hud ? m.Object(hud + offset) : 0;
			const u32 material = mesh ? m.Object(mesh + 0x84) : 0;
			return material && m.Object(mesh) && m.Object(material) == m.Object(mesh) ? m.Object(material + 0x10) : 0;
		}

		bool CoinImage(Bytes bytes, Texture& t)
		{
			const Memory m{bytes};
			const u32 image = MaterialImage(m, COIN);
			if (!image || m.Read(image + 0x54) != 0x00400606 || m.Read(image + 0x58) != 64)
				return false;
			const u32 pixels = m.Object(image + 0xb4), palette = m.Object(image + 0xa0);
			if (!pixels || !palette)
				return false;
			t.pixels = pixels + 0x60;
			t.palette = palette + 0x60;
			return true;
		}

		template <bool face>
		bool Gather(Bytes bytes, Buffer& data)
		{
			const Memory m{bytes};
			u32 image, key = 0;
			if constexpr (face)
			{
				const u32 hud = m.Object(HUD);
				const u32 portrait = hud ? Find(m, hud + 0xc4, m.Read(hud + 0xd0), 0xc) : 0;
				if (!portrait || !(key = m.Read(portrait + 0x10)))
					return false;
				image = PortraitImage(m, key);
			}
			else
				image = MaterialImage(m, DRAGON);
			if (!image || m.Read(image + 0x50) != 0x57fcf0 ||
				m.Read(image + 0x54) != (face ? 0x00800707 : 0x01000808) || m.Read(image + 0x58) != (face ? 128 : 256))
				return false;

			const u32 pixels = m.Object(image + 0xb4), palette = m.Object(image + 0xa0);
			if (!pixels || !palette || pixels + (face ? 0x18b0 : 0x6060) > bytes.size() ||
				pixels != palette + 0x460 || m.Read(palette) != 0x60000045 ||
				m.Read(pixels) != (face ? 0x6000018a : 0x60000605))
				return false;
			// Portraits have two image transfers, with a second transfer header after 4 KiB.
			constexpr u32 packed = face ? 6144 : 24576;
			data.resize(packed + 1024 + 4);
			std::memcpy(data.data(), &bytes[pixels + 0x60], face ? 4096 : packed);
			if constexpr (face)
				std::memcpy(&data[4096], &bytes[pixels + 0x10b0], 2048);
			std::memcpy(&data[packed], &bytes[palette + 0x60], 1024);
			std::memcpy(&data[packed + 1024], &key, 4);
			return true;
		}

		template <bool face>
		bool Draw(Bytes data, const Publish& publish)
		{
			constexpr int size = face ? 128 : 256, width = face ? 32 : 192, packed = size * size * 3 / 8;
			if (data.size() != packed + 1028)
				return false;
			const u32 key = Word(&data[packed + 1024]);
			const u32 expected = !face ? 0x6355255d : key == 0xf3aac72d ? 0xe8786930 : key == 0xc2065931 ? 0x8598b2eb : 0;
			if (expected && Checksum(data.first(packed + 1024)) != expected)
				return false;

			Buffer blocks(packed), pixels(size * size), palette(1024);
			for (int i = 0; i < packed / 4; i++)
			{
				const int y = i / width;
				const int dest = y / 32 * width * 32 + Position(i % width, y % 32, width, 32);
				std::memcpy(&blocks[dest * 4], &data[i * 4], 4);
			}
			for (int i = 0; i < 256; i++)
				std::memcpy(&palette[Position(i % 16, i / 16, 16, 32) * 4], &data[packed + i * 4], 4);

			// Per page, a 16 x 16 table of four indices at a time, then a 64 x 32 picture
			// selecting those words. Each selection produces one 32-bit pixel of the finished page.
			for (int page = 0; page < size * size / 8192; page++)
			{
				const u8* table = &blocks[page * 3072];
				for (int y = 0; y < 32; y++)
				{
					for (int x = 0; x < 64; x++)
					{
						const u8 i = table[1024 + Position(x, y, 64, 8)];
						const int word = Position((i & 7) | ((i & 16) >> 1), (i >> 4 & 14) | ((i & 8) >> 3), 16, 32);
						std::memcpy(&pixels[page * 8192 + Position(x, y, 64, 32) * 4], table + word * 4, 4);
					}
				}
			}
			return Decode({face ? "face" : "dragon", size, size, 8, Layout::Local, 0, 0}, pixels, palette, publish);
		}

		constexpr Drawing HEAD{Gather<true>, Draw<true>}, FRAME{Gather<false>, Draw<false>};
		constexpr Texture ART[] = {
			{"face", 0, 0, 0, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &HEAD},
			{"dragon", 0, 0, 0, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &FRAME},
			{"coin", 64, 64, 8, Layout::Upload, 0, 0, 0xfeb3186b, 0, 0, CoinImage},
		};
	} // namespace

	constexpr Panel KungFuPandaPanel = {.read = ReadPanda, .memory = ART, .switches = PandaSwitches};
} // namespace GamePanels

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The Lord of the Rings: The Return of the King, the US disc.

#include "panels/ReturnOfTheKing/Layout.h"
#include "GamePanels/ReturnOfTheKingFrame.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace GamePanels
{
	namespace
	{
		// ---- The game's own display ----

		/// The parts of the first player's display, one pointer each, and those of the second player's, which are 0 without one.
		constexpr u32 DISPLAY = 0x2af914, SECOND_DISPLAY = 0x2af9a4, HEAD_RING = 4, EXPERIENCE = 8, HEALTH = 0xc, MOMENTUM = 0x18, ARROWS = 0x30,
					  POINTS = 0x8c;
		constexpr u32 HEADS[] = {0x48, 0x4c, 0x58, 0x6c, 0x70, 0x78, 0x80, 0x7c, 0x84};
		constexpr u32 WEAPONS[] = {0x44, 0x50, 0x54, 0x74, 0x88, 0x5c, 0x60, 0x64, 0x68};

		/// Whether the game draws its display, which it does not in films, and the page that it draws. The menus are other pages.
		constexpr u32 DRAWN = 0x2af718, PAGE = 0x2af6f8;

		/// Of a part. STATE has whether it is shown in its lower half and in its upper half its kind. The one that holds all the
		/// others is a group. Of a kind that there is not the game draws nothing.
		constexpr u32 PARENT = 0, DESCRIPTION = 8, STATE = 0x74, VALUE = 0x88, LETTERS = 0x8c, PICTURE = 0x90;
		constexpr u32 KIND = 0xffff0000, GROUP = 0x00140000, NO_KIND = 0x7fff0000;

		bool Shown(const Memory& m, u32 part) { return part && (m.Read(part + STATE) & 0xffff) == 1; }

		/// The text at an address, up to its end or this many letters.
		std::string Letters(const Memory& m, u32 address, u32 most)
		{
			std::string text;
			for (u32 i = 0; i < most; i++)
			{
				const char c = m.Read<char>(address + i);
				if (!c)
					break;
				text += c;
			}
			return text;
		}

		/// In a film and with another page the game does not draw its display, but it can do something else with it, such as clear
		/// it away. So the kind goes back at once, and not only when the panel's page is gone.
		std::vector<Switch> KingSwitches(const Memory& m)
		{
			const u32 all = m.Object(DISPLAY);
			if (!all)
				return {};
			const bool drawn = m.Read(DRAWN) == 1 && m.Read(all + PARENT) == m.Read(PAGE);
			const u32 items = Bit(Item::Health) | (drawn ? 0 : Bit(Item::Other));
			const Switch switches[] = {{items, all + STATE, KIND, NO_KIND, GROUP, true, all + DESCRIPTION}};
			return FixedSwitches(m, switches);
		}

		// ---- The pictures ----

		/// The game sends the pictures of its display to the GS as one, 64 pixels of 32 bits wide, and keeps them in main memory.
		/// Before them is a list with the name, the size and the block of each. All have 16 colours.
		struct Listed
		{
			const char* name;
			u32 width, height;
		};
		constexpr Listed PICTURES[] = {{"gandalf", 64, 64}, {"aragorn", 64, 64}, {"gimli", 64, 64}, {"sam", 64, 64}, {"legolas", 64, 64},
			{"frodo", 64, 64}, {"pippin", 64, 64}, {"merry", 64, 64}, {"faramir", 64, 64}, {"staff", 64, 32}, {"sword1", 64, 64}, {"axe", 128, 64},
			{"bow", 64, 64}, {"sword2", 64, 64}, {"swordsam", 64, 32}, {"swordfar", 64, 64}, {"swordmer", 64, 64}, {"swordpip", 64, 64},
			{"headring", 64, 64}, {"colorund", 64, 64}, {"orname01", 128, 64}, {"star", 32, 32}, {"image", 64, 64}};
		constexpr u32 BOOK = 0x20465854, LIST = 0x40, ENTRY = 0x50, HEAD_RING_ENTRY = 23, PALETTES = 0x24, SENT = 0x28, LIST_SIZE = 0x3c, PALETTE_ENTRY = 12;
		constexpr u32 SENT_SIZE = 0x2e000, FIRST_BLOCK = 0x3003, BLOCK = 256, BLOCKS = SENT_SIZE / BLOCK, COLORS = 16;

		struct Blocks
		{
			u32 pixels, palette;
		};

		bool GatherPictures(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const u32 all = m.Object(DISPLAY), ring = all ? m.Object(DISPLAY + HEAD_RING) : 0, entry = ring ? m.Object(ring + PICTURE) : 0;
			const u32 book = entry ? entry - HEAD_RING_ENTRY * ENTRY - LIST : 0;
			if (!book || m.Read(book) != BOOK)
				return false;
			const u32 palettes = m.Object(book + PALETTES), sent = m.Object(book + SENT), count = m.Read(book + LIST_SIZE) / ENTRY;
			if (!palettes || !sent || sent + SENT_SIZE > MEMORY_SIZE || count > 200)
				return false;
			data.clear();
			for (const Listed& picture : PICTURES)
			{
				u32 at = 0;
				for (u32 i = 0; i < count && !at; i++)
				{
					if (Letters(m, book + LIST + i * ENTRY, 16) == picture.name)
						at = book + LIST + i * ENTRY;
				}
				if (!at || m.Read(at + 0x38) != (picture.height << 16 | picture.width))
					return false;
				const u32 colors = m.Read(palettes + (m.Read(at + 0x44) >> 16) * PALETTE_ENTRY + 4) >> 16 & 0x3fff;
				const Blocks blocks = {(m.Read(at + 0x10) & 0x3fff) - FIRST_BLOCK, colors - FIRST_BLOCK};
				if (blocks.pixels >= BLOCKS || blocks.palette >= BLOCKS)
					return false;
				const u8* bytes = reinterpret_cast<const u8*>(&blocks);
				data.insert(data.end(), bytes, bytes + sizeof(blocks));
			}
			data.insert(data.end(), &memory[sent], &memory[sent] + SENT_SIZE);
			return true;
		}

		bool PublishPictures(Bytes data, const Publish& publish)
		{
			const Buffer graphics = InGraphics(data.last(SENT_SIZE), 64);
			for (u32 n = 0; n < std::size(PICTURES); n++)
			{
				const Listed& picture = PICTURES[n];
				Blocks blocks;
				std::memcpy(&blocks, &data[n * sizeof(blocks)], sizeof(blocks));
				u32 colors[COLORS];
				for (u32 i = 0; i < COLORS; i++)
				{
					const u8* c = &graphics[blocks.palette * BLOCK + Position(i % 8, i / 8, 64, 32) * 4];
					colors[i] = std::min(c[3] * 2u, 255u) << 24 | c[0] << 16 | c[1] << 8 | c[2];
				}
				std::vector<u32> pixels(picture.width * picture.height);
				for (u32 i = 0; i < pixels.size(); i++)
				{
					const u32 at = blocks.pixels * BLOCK * 2 + Position(i % picture.width, i / picture.width, 128, 4);
					if (at / 2 >= graphics.size())
						return false;
					pixels[i] = colors[graphics[at / 2] >> at % 2 * 4 & 15];
				}
				if (!publish(picture.name, picture.width, picture.height, -1, pixels))
					return false;
			}
			return true;
		}

		constexpr Drawing DISPLAY_PICTURES = {GatherPictures, PublishPictures};
		constexpr Texture KING_TEXTURES[] = {
			{"pictures", 0, 0, 8, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &DISPLAY_PICTURES},
			{"letters", 512, 192, 4, Layout::HighTopLocal, 0x200000, 0x300000, 0x74198ca7, 0x70ae8314},
		};

		// ---- One reading ----

		/// Which of these parts shows, or -1.
		template <size_t N>
		s32 Which(const Memory& m, const u32 (&parts)[N])
		{
			for (u32 i = 0; i < N; i++)
			{
				if (Shown(m, m.Object(DISPLAY + parts[i])))
					return i;
			}
			return -1;
		}

		/// A part's value, which goes up to 1, in thousandths.
		s32 Thousandths(const Memory& m, u32 part)
		{
			const float value = m.Read<float>(part + VALUE);
			return std::isfinite(value) ? std::lround(std::clamp(value, 0.0f, 1.0f) * 1000) : 0;
		}

		/// Reads the two numbers of a text like "@360/1000".
		bool ReadPoints(const std::string& text, s32* now, s32* needed)
		{
			const size_t slash = text.find('/');
			if (text.size() < 4 || text[0] != '@' || slash == std::string::npos)
				return false;
			const std::string first = text.substr(1, slash - 1), second = text.substr(slash + 1);
			const auto number = [](const std::string& s) {
				return !s.empty() && s.size() < 8 && std::ranges::all_of(s, [](char c) { return c >= '0' && c <= '9'; });
			};
			if (!number(first) || !number(second))
				return false;
			*now = std::stoi(first);
			*needed = std::stoi(second);
			return true;
		}

		bool ReadKing(const Memory& m, Frame& f)
		{
			const u32 all = m.Object(DISPLAY);
			// With two players the game's own display stays: this page is for one.
			if (!all || m.Read(DRAWN) != 1 || !Shown(m, all) || m.Read(all + PARENT) != m.Read(PAGE) || m.Read(SECOND_DISPLAY))
				return false;
			const u32 health = m.Object(DISPLAY + HEALTH), experience = m.Object(DISPLAY + EXPERIENCE), momentum = m.Object(DISPLAY + MOMENTUM);
			const u32 arrows = m.Object(DISPLAY + ARROWS), points = m.Object(DISPLAY + POINTS);
			if (!health || !experience || !momentum || !arrows || !points)
				return false;
			ReturnOfTheKingFrame panel{f};
			panel.hero() = Which(m, HEADS);
			panel.weapon() = Which(m, WEAPONS);
			panel.health() = Thousandths(m, health);
			panel.momentum() = Thousandths(m, momentum);
			panel.experience() = Thousandths(m, experience);
			const float left = m.Read<float>(arrows + VALUE);
			panel.arrows() = Shown(m, arrows) && left >= 0 && left < 1000 ? static_cast<s32>(left) : -1;
			const u32 text = Shown(m, points) ? m.Object(points + LETTERS) : 0;
			if (!text || !ReadPoints(Letters(m, text, 20), &panel.points(), &panel.needed()))
				panel.points() = panel.needed() = -1;
			return panel.hero() >= 0;
		}
	} // namespace

	constexpr Panel ReturnOfTheKingPanel = {
		.read = ReadKing,
		.memory = KING_TEXTURES,
		.switches = KingSwitches,
	};
} // namespace GamePanels

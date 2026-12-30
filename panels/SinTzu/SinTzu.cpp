// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Batman: Rise of Sin Tzu, the US disc.

#include "GamePanels/SinTzuFrame.h"
#include "panels/SinTzu/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>

namespace GamePanels
{
	namespace
	{
		// ---- The game's own display ----

		/// The game keeps the pieces of all its displays and menus in a search tree, by a number that each piece has.
		constexpr u32 TREE = 0x565b80, ROOT = 0xc, LESS = 0, MORE = 4, NUMBER = 0xc, PIECE = 0x10, DEEPEST = 40;

		/// Of a piece. MODE is 2 for all of them. With 1 a piece that is part of another one is not drawn.
		constexpr u32 OWN_NUMBER = 4, VISIBLE = 0xd, MODE = 0x10, SHOWN_MODE = 2, HIDDEN_MODE = 1, LEFT = 0x14, SKIN = 0x30, PARTS = 0x38,
					  VALUE = 0xe8;

		/// While something else is on the screen, such as the pause menu, the game has its display this far to the side.
		constexpr float ASIDE = 900;

		u32 Find(const Memory& m, u32 number)
		{
			const u32 tree = m.Object(TREE);
			u32 node = tree ? m.Object(tree + ROOT) : 0;
			for (u32 i = 0; node && i < DEEPEST; i++)
			{
				const u32 here = m.Read(node + NUMBER);
				if (here == number)
				{
					const u32 piece = m.Object(node + PIECE);
					return piece && m.Read(piece + OWN_NUMBER) == number ? piece : 0;
				}
				node = m.Object(node + (number < here ? LESS : MORE));
			}
			return 0;
		}

		bool Shows(const Memory& m, u32 piece) { return piece && m.Read<u8>(piece + VISIBLE) && m.Read<float>(piece + LEFT) < ASIDE; }

		/// The two goals: the usual one in the middle of the top, and one that some places have below.
		constexpr struct
		{
			u32 all, icon, done, needed;
		} GOALS[] = {{0x4b0001a6, 0x4b00018c, 0x4b00018d, 0x4b00018e}, {0x36b0067b, 0x4b000e69, 0x36b0067c, 0x36b0067d}};
		constexpr u32 CLOCK = 0x4b00018b;

		/// The frame of a player's gauges, his sign in it, and the picture of his gadget.
		constexpr struct
		{
			u32 frame, sign, gadget;
		} PLAYERS[] = {{0x4b000002, 0x4b000031, 0x4b000059}, {0x4b00001d, 0x4b000033, 0x4b00006b}};

		/// Everything that goes: for each player the frame, the sign, the two bars, the number, and the gadget in hand with what is
		/// around it; and the goals. The gadgets at its sides stay, for they are not on the page.
		constexpr u32 DISPLAY[] = {0x4b000002, 0x4b000030, 0x4b00008f, 0x4b000010, 0x4b0000c9, 0x4b0004a8, 0x4b000057, 0x4b00001d, 0x4b000032,
			0x4b00015c, 0x4b000155, 0x4b0000e6, 0x4b0004df, 0x4b000069, GOALS[0].all, GOALS[1].all};

		std::vector<Switch> SinTzuSwitches(const Memory& m)
		{
			constexpr u32 MOST_PARTS = 32;
			std::vector<Switch> switches;
			for (const u32 number : DISPLAY)
			{
				const u32 piece = Find(m, number), list = piece ? m.Object(piece + PARTS) : 0, end = list + 0xc;
				if (!list)
					return {};
				u32 node = m.Object(list + 0x10);
				for (u32 i = 0; node != end; i++)
				{
					const u32 part = node ? m.Object(node + 8) : 0;
					if (!part || i == MOST_PARTS)
						return {};
					switches.push_back({Bit(Item::Health), part + MODE, ~0u, HIDDEN_MODE, SHOWN_MODE, true, part + OWN_NUMBER});
					node = m.Object(node + 4);
				}
			}
			return FixedSwitches(m, switches);
		}

		// ---- The pictures ----

		/// Each picture has a place in a table, always the same one, which leads to a description of it. The game loads them all when
		/// it starts. They are upside down in memory.
		constexpr struct
		{
			const char* name;
			u32 slot;
			u16 width, height;
			u8 depth;
		} PICTURES[] = {{"sign0", 0x56ff24, 64, 64, 8}, {"sign1", 0x56ff28, 64, 64, 8}, {"sign2", 0x56ff2c, 64, 64, 8},
			{"sign3", 0x56ff20, 64, 64, 8}, {"gadget0", 0x56fee4, 32, 32, 4}, {"gadget1", 0x56fee8, 32, 32, 4}, {"gadget2", 0x56feec, 32, 32, 4},
			{"gadget3", 0x56fef0, 32, 32, 4}, {"gadget4", 0x56fef4, 32, 32, 4}, {"gadget5", 0x56fef8, 32, 32, 4},
			{"gadget6", 0x56fefc, 32, 32, 4}, {"goal0", 0x56fff0, 32, 32, 8}, {"goal1", 0x56fff4, 32, 32, 8}, {"goal2", 0x56fff8, 32, 32, 8},
			{"wing0", 0x56fed4, 16, 16, 4}, {"wing1", 0x56fed8, 8, 16, 4}, {"wing2", 0x56fedc, 64, 16, 4}, {"wing3", 0x56fee0, 16, 8, 4},
			{"frame0", 0x56fe5c, 16, 64, 4}, {"frame1", 0x56fe60, 32, 64, 4}, {"frame2", 0x56fe64, 8, 64, 4}, {"frame3", 0x56fe68, 8, 64, 4},
			{"frame4", 0x56fe6c, 64, 64, 4}, {"health", 0x56fe70, 64, 32, 8}, {"power", 0x56fe7c, 64, 32, 8}, {"glow", 0x56fe80, 64, 32, 4}};
		constexpr u32 FIRST_SIGN = 0, SIGNS = 4, FIRST_GADGET = 4, GADGETS = 7, FIRST_GOAL = 11, GOAL_ICONS = 3;

		/// The game's letters, on two sheets.
		constexpr u32 LETTERS[] = {0x570020, 0x570024}, LETTERS_SIDE = 256;

		/// How many bytes a picture has. It goes to the GS as one of deeper pixels, whose blocks are 32 by 16 of 4 bits.
		constexpr u32 Size(u32 width, u32 height, u32 depth)
		{
			return depth == 4 ? std::max(width, 32u) * std::max(height, 16u) / 2 : width * height;
		}

		/// Adds the colours of a picture and then its pixels.
		bool Gather(const Memory& m, u32 slot, u32 width, u32 height, u32 depth, Buffer& data)
		{
			const u32 material = m.Object(slot), layer = material ? m.Object(material + 0x5c) : 0, texture = layer ? m.Object(layer) : 0;
			const u32 at = texture ? m.Object(texture) : 0;
			const u32 pixels = at ? m.Object(at + 4) : 0, colors = at ? m.Object(at + 8) : 0, size = Size(width, height, depth);
			if (!pixels || !colors || m.Read(at) != at || m.Read(at + 0xc) != width || m.Read(at + 0x10) != height || m.Read(at + 0x14) != depth ||
				pixels + size > MEMORY_SIZE)
				return false;
			data.insert(data.end(), &m.bytes[colors], &m.bytes[colors] + (4u << depth));
			data.insert(data.end(), &m.bytes[pixels], &m.bytes[pixels] + size);
			return true;
		}

		bool GatherPictures(Bytes memory, Buffer& data)
		{
			data.clear();
			const Memory m{memory};
			return std::ranges::all_of(PICTURES, [&](const auto& p) { return Gather(m, p.slot, p.width, p.height, p.depth, data); }) &&
				   std::ranges::all_of(LETTERS, [&](u32 slot) { return Gather(m, slot, LETTERS_SIDE, LETTERS_SIDE, 4, data); });
		}

		/// The next picture of the gathered ones, the right way up.
		std::vector<u32> Decoded(Bytes& data, u32 width, u32 height, u32 depth)
		{
			const u32 size = Size(width, height, depth), row = depth == 4 ? std::max(width, 32u) : width, sent_depth = depth == 4 ? 16 : 32;
			constexpr u32 SEEN = 4; // around the frame there is a trace of colour that would show on a dark page
			const u8 *colors = data.data(), *sent = colors + (4u << depth);
			const u32 step = sent_depth / 8, sent_row = row / 2;
			Buffer graphics(std::max((width + 127) / 128 * ((height + 63) / 64), 1u) * 8192);
			for (u32 i = 0; i < size / step; i++)
				std::memcpy(&graphics[Position(i % sent_row, i / sent_row, sent_row, sent_depth) * step], sent + i * step, step);
			std::vector<u32> pixels(width * height);
			for (u32 i = 0; i < pixels.size(); i++)
			{
				const u32 at = Position(i % width, i / width, row, depth);
				u32 index = depth == 4 ? graphics[at / 2] >> at % 2 * 4 & 15 : graphics[at];
				if (depth == 8)
					index = (index & ~24) | (index & 8) << 1 | (index & 16) >> 1;
				const u8* c = colors + index * 4;
				pixels[(height - 1 - i / width) * width + i % width] =
					c[3] < SEEN ? 0 : std::min(c[3] * 2u, 255u) << 24 | c[0] << 16 | c[1] << 8 | c[2];
			}
			data = data.subspan((4u << depth) + size);
			return pixels;
		}

		/// The digits, the colon and the slash, side by side.
		bool PublishDigits(Bytes data, const Publish& publish)
		{
			constexpr u32 CELL = 38, HEIGHT = 34;
			constexpr struct
			{
				u8 sheet, x, y, width, height;
			} CHARACTERS[] = {{0, 74, 136, 35, 34}, {0, 74, 101, 20, 34}, {0, 73, 221, 33, 34}, {0, 107, 101, 32, 34}, {0, 110, 136, 37, 34},
				{0, 148, 136, 34, 34}, {0, 183, 136, 34, 34}, {0, 218, 136, 32, 34}, {0, 118, 4, 34, 34}, {0, 116, 46, 33, 34}, {0, 183, 5, 14, 25},
				{1, 200, 72, 20, 34}};
			std::vector<u32> sheets[std::size(LETTERS)];
			for (std::vector<u32>& sheet : sheets)
				sheet = Decoded(data, LETTERS_SIDE, LETTERS_SIDE, 4);
			std::vector<u32> pixels(std::size(CHARACTERS) * CELL * HEIGHT);
			for (u32 i = 0; i < std::size(CHARACTERS); i++)
			{
				const auto& c = CHARACTERS[i];
				for (u32 y = 0; y < c.height; y++)
					std::copy_n(&sheets[c.sheet][(c.y + y) * LETTERS_SIDE + c.x], c.width,
						&pixels[((y + (HEIGHT - c.height) / 2) * std::size(CHARACTERS) + i) * CELL]);
			}
			return publish("digits", std::size(CHARACTERS) * CELL, HEIGHT, -1, pixels);
		}

		bool PublishPictures(Bytes data, const Publish& publish)
		{
			for (const auto& p : PICTURES)
			{
				if (!publish(p.name, p.width, p.height, -1, Decoded(data, p.width, p.height, p.depth)))
					return false;
			}
			return PublishDigits(data, publish);
		}

		constexpr Drawing PICTURES_AND_DIGITS = {GatherPictures, PublishPictures};
		constexpr Texture SIN_TZU_TEXTURES[] = {{"digits", 0, 0, 8, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &PICTURES_AND_DIGITS}};

		// ---- One reading ----

		/// Which of these pictures a piece has, counted from the first, or -1.
		s32 PictureOf(const Memory& m, u32 piece, u32 first, u32 count)
		{
			const u32 skin = piece ? m.Object(piece + SKIN) : 0, layers = skin ? m.Object(skin + 0x10) : 0, node = layers ? m.Object(layers + 0xc) : 0;
			const u32 layer = node ? m.Object(node + 8) : 0, slot = layer ? m.Read(layer + 0x14) : 0;
			for (u32 i = 0; i < count; i++)
			{
				if (PICTURES[first + i].slot == slot)
					return i;
			}
			return -1;
		}

		/// What runs the level has the display of each player.
		constexpr u32 LEVEL = 0x55a2d0, DISPLAYS[] = {0x18, 0x2c}, STATUS = 4, STATUS_KIND = 0x531b50;

		/// Of the status: the bars, and the number at the end of the upper one. Health goes up to 1000, and power is in percent.
		constexpr u32 HEALTH_BAR = 4, DRAWN_HEALTH = 0x38, POWER_BAR = 0xc, POWER = 0x60, NUMBER_SHOWN = 0x4d4;

		bool ReadPlayer(const Memory& m, u32 player, SinTzuFrame panel)
		{
			const u32 level = m.Object(LEVEL), display = level ? m.Object(level + DISPLAYS[player]) : 0, status = display ? m.Object(display + STATUS) : 0;
			const u32 health = status && m.Read(status) == STATUS_KIND ? m.Object(status + HEALTH_BAR) : 0, power = health ? m.Object(status + POWER_BAR) : 0;
			if (!power)
				return false;
			panel.there(player) = 1;
			panel.sign(player) = PictureOf(m, Find(m, PLAYERS[player].sign), FIRST_SIGN, SIGNS);
			panel.gadget(player) = PictureOf(m, Find(m, PLAYERS[player].gadget), FIRST_GADGET, GADGETS);
			panel.health(player) = std::clamp<s32>(m.Read<s32>(health + DRAWN_HEALTH), 0, 1000);
			panel.power(player) = std::clamp<s32>(m.Read<s32>(power + POWER), 0, 100);
			panel.number(player) = std::clamp<s32>(m.Read<s32>(status + NUMBER_SHOWN), 0, 99);
			return true;
		}

		bool ReadSinTzu(const Memory& m, Frame& f)
		{
			SinTzuFrame panel{f};
			for (u32 player = 0; player < std::size(PLAYERS); player++)
			{
				if (!Shows(m, Find(m, PLAYERS[player].frame)))
					continue;
				if (!ReadPlayer(m, player, panel))
					return false;
				panel.members()++;
			}
			for (u32 i = 0; i < std::size(GOALS); i++)
			{
				const u32 done = Find(m, GOALS[i].done), needed = Find(m, GOALS[i].needed), icon = Find(m, GOALS[i].icon);
				const bool there = Shows(m, Find(m, GOALS[i].all)), counts = there && Shows(m, done) && Shows(m, needed);
				panel.goalIcon(i) = there && Shows(m, icon) ? PictureOf(m, icon, FIRST_GOAL, GOAL_ICONS) : -1;
				panel.goalDone(i) = counts ? std::clamp<s32>(m.Read<s32>(done + VALUE), 0, 999) : -1;
				panel.goalAll(i) = counts ? std::clamp<s32>(m.Read<s32>(needed + VALUE), 0, 999) : -1;
			}
			const u32 clock = Find(m, CLOCK);
			panel.seconds() = Shows(m, Find(m, GOALS[0].all)) && Shows(m, clock) ? std::clamp(m.Read<s32>(clock + VALUE) / 1000, 0, 5999) : -1;
			return panel.members() > 0;
		}
	} // namespace

	constexpr Panel SinTzuPanel = {
		.read = ReadSinTzu,
		.memory = SIN_TZU_TEXTURES,
		.switches = SinTzuSwitches,
	};
} // namespace GamePanels

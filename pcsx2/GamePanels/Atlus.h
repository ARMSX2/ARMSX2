// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What the panels of two games share that are made with one engine: Persona 4 and Digital Devil Saga 2. The engine runs as
// tasks that have names, and its pictures and its lettering have the same forms on both discs.

#pragma once

#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>

namespace GamePanels::Atlus
{
	/// A task of the game starts with its name and has a pointer to its own data.
	inline constexpr u32 TASK_DATA = 0x38;

	/// The data of the task that a pointer leads to, or 0 without that task.
	inline u32 TaskData(const Memory& m, u32 pointer, std::string_view name)
	{
		const u32 task = m.Object(pointer);
		return task && m.Text(task, name) ? m.Object(task + TASK_DATA) : 0;
	}

	inline u16 Half(const u8* p) { return static_cast<u16>(p[0] | p[1] << 8); }

	/// A picture of the game has a header with its size, its form and its name, then its palette, then its pixels. False when it
	/// has a form that is not among those that the page's pictures have, when it does not end within the file, or when publish
	/// returns false.
	inline bool PublishPicture(Bytes file, const Publish& publish, const char* name)
	{
		constexpr u32 HEADER = 0x40, WIDTH = 0x12, HEIGHT = 0x14, FORM = 0x16, INDICES_8 = 0x13, INDICES_4 = 0x14;
		if (file.size() < HEADER)
			return false;
		const int width = Half(&file[WIDTH]), height = Half(&file[HEIGHT]), form = file[FORM];
		const int depth = form == INDICES_8 ? 8 : 4;
		if ((form != INDICES_8 && form != INDICES_4) || width < 1 || height < 1 || width > 512 || height > 512)
			return false;
		const u32 palette = 4 << depth, pixels = static_cast<u32>(width * height * depth / 8);
		if (file.size() - HEADER < palette + pixels)
			return false;
		return Decode({name, width, height, depth, Layout::Linear, 0, 0}, file.subspan(HEADER + palette, pixels), file.subspan(HEADER, palette), publish);
	}

	/// The pictures with these names out of a file with many of them.
	inline bool PublishNamed(Bytes file, const Publish& publish, std::span<const std::array<const char*, 2>> names)
	{
		constexpr u32 STEP = 16, MARK = 8, NAME = 0x24, NAME_SIZE = 28;
		size_t found = 0;
		for (size_t at = 0; at + 0x40 <= file.size(); at += STEP)
		{
			if (std::memcmp(&file[at + MARK], "TMX0", 4))
				continue;
			const char* text = reinterpret_cast<const char*>(&file[at + NAME]);
			const std::string_view here(text, strnlen(text, NAME_SIZE));
			const auto name = std::ranges::find_if(names, [&](const auto& n) { return here == n[0]; });
			if (name == names.end())
				continue;
			if (!PublishPicture(file.subspan(at), publish, (*name)[1]))
				return false;
			found++;
		}
		return found >= names.size();
	}

	/// The game's lettering, as one picture: the characters of ASCII from the space on, LETTER_COLUMNS to a row. They are packed with
	/// one tree for all of them, bit by bit, and come out as squares of so many pixels with 4 bits each.
	inline bool PublishLetters(Bytes file, const Publish& publish, const char* name, u32 side)
	{
		constexpr u32 COUNT = 0xe, WIDTHS = 0x60, PLACE_SIZE = 4;
		constexpr u32 LETTER_COLUMNS = 32, LETTERS = 96;
		const u32 bytes = side * side / 2;
		struct Head
		{
			u32 size, tree, packed, unused, letter, places, places_size, unpacked;
		} head;
		struct Node
		{
			u16 unused, next[2]; // a leaf has 0 and then its value
		};
		const auto word = [&](size_t at) { return at <= file.size() && file.size() - at >= 4 ? Word(&file[at]) : 0; };
		// After the width of each character and an empty table comes one with 4 empty bytes for each of them.
		const size_t from = size_t(WIDTHS) + 8 + word(WIDTHS) + size_t(word(COUNT) & 0xffff) * PLACE_SIZE;
		if (from > file.size() || file.size() - from < sizeof(head))
			return false;
		std::memcpy(&head, &file[from], sizeof(head));
		const size_t left = file.size() - from - sizeof(head);
		if (head.size != sizeof(head) || head.letter != bytes || head.tree > left || head.places_size > left - head.tree ||
			head.packed > left - head.tree - head.places_size)
			return false;
		std::vector<Node> tree(head.tree / sizeof(Node));
		if (tree.empty())
			return false;
		std::memcpy(tree.data(), &file[from + sizeof(head)], tree.size() * sizeof(Node));
		const Bytes packed = file.subspan(from + sizeof(head) + head.tree + head.places_size, head.packed);
		Buffer letters;
		u32 node = 0;
		for (size_t bit = 0; bit < packed.size() * 8 && letters.size() < LETTERS * bytes; bit++)
		{
			node = tree[node].next[packed[bit / 8] >> bit % 8 & 1];
			if (node >= tree.size())
				return false;
			if (!tree[node].next[0])
			{
				letters.push_back(static_cast<u8>(tree[node].next[1]));
				node = 0;
			}
		}
		if (letters.size() < LETTERS * bytes)
			return false;
		const u32 width = LETTER_COLUMNS * side, height = LETTERS / LETTER_COLUMNS * side;
		std::vector<u32> pixels(width * height);
		for (u32 i = 0; i < LETTERS * side * side; i++)
		{
			const u32 letter = i / (side * side), x = i % side, y = i / side % side;
			// The lightest level is a shadow around each letter that would only keep them apart.
			u32 light = letters[i / 2] >> (i % 2 * 4) & 15;
			light = light > 1 ? light : 0;
			pixels[(letter / LETTER_COLUMNS * side + y) * width + letter % LETTER_COLUMNS * side + x] = (light * 17) << 24 | 0xffffff;
		}
		return publish(name, static_cast<int>(width), static_cast<int>(height), -1, pixels);
	}
} // namespace GamePanels::Atlus

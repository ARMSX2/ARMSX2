// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What the panels of three games share that are made with one engine: Champions of Norrath and both parts of Baldur's Gate:
// Dark Alliance. The engine loads files with many small ones in them, looks up its pictures and texts by name, and sends a
// picture to the GS with a list of transfers that it keeps with it.

#pragma once

#include "GamePanels/Panel.h"

#include <string>

namespace GamePanels
{
	/// In Champions of Norrath Points holds the skills on the eight places of his wheel first, clockwise from the top: a byte for
	/// each with the number of its cell in the picture "skills", which has SNOW_SKILL_COLUMNS in a row, or 0. Then comes a value with two bytes for
	/// each of two buttons, the first one low: which place it casts, from 1, or 0, and which of the SNOW_BUTTON_KINDS buttons it is.
	inline constexpr u32 SNOW_SKILLS = 8;
	inline constexpr u32 SNOW_SKILL_KINDS = 62;
	inline constexpr u32 SNOW_SKILL_COLUMNS = 8;
	inline constexpr u32 SNOW_BUTTONS_AT = SNOW_SKILLS / 4;
	inline constexpr u32 SNOW_BUTTON_KINDS = 12;

	/// From SNOW_MARKS_AT on there are Nearby marks of the map: a SnowMark (from bit 28), how much of it is uncovered, up to 15 (from bit 24), and its place
	/// to the east (from bit 12) and to the north (from bit 0) in sixteenths of a cell.
	inline constexpr u32 SNOW_MARKS_AT = 4;
	inline constexpr u32 SNOW_MARKS = POINT_COUNT - SNOW_MARKS_AT;
	inline constexpr s32 SNOW_CELL = 100;

	enum class SnowMark : u32
	{
		Crystal, // where he can save
		Portal,
		Up, // ways to another area, to this side of the map
		Down,
		Left,
		Right,
		LadderUp,
		LadderDown,
	};

	/// The picture "words" has a row for his name, for the area, for what he has in his right hand and in the other one, and from
	/// SNOW_QUEST_LINE on two for each quest, its name and what there is to do.
	inline constexpr u32 SNOW_QUEST_LINE = 4;
	inline constexpr u32 SNOW_LINES = SNOW_QUEST_LINE + 2 * 4;
}

namespace GamePanels::Snowblind
{
	/// How a game lists the loaded files, and each file its parts.
	enum class Listing
	{
		Pointers, // a part is a pointer to its name and one to itself
		Names, // a part is its name with the pointer to itself behind it, and the file begins at the next 256 bytes
	};

	/// Where a game has the engine's lists.
	struct Engine
	{
		u32 files, file_count; // the loaded files
		Listing listing;
		u32 texts, text_count; // pointers to the texts, each at a place that is made of its name
	};

	/// The address of a part of a loaded file, or 0.
	u32 Find(const Memory& m, const Engine& engine, std::string_view file, std::string_view part);

	/// A text of the game by its name, in the player's language and in Latin-1. Empty when there is none.
	std::string Text(const Memory& m, const Engine& engine, std::string_view name);

	/// The text for an area by its short name. Some have it under a shorter one, such as "cellar" for "cellar1".
	std::string AreaText(const Memory& m, const Engine& engine, std::string_view name);

	/// The text at an address, up to a zero or to this many characters.
	std::string_view NameAt(const Memory& m, u32 address, size_t most);

	/// A number that stands for some bytes, never 0.
	u32 Sum(Bytes bytes, u32 seed = 0);

	struct Image
	{
		int width = 0, height = 0;
		std::vector<u32> pixels;

		Image() = default;
		Image(int width, int height)
			: width(width)
			, height(height)
			, pixels(size_t(width) * height)
		{
		}

		/// Copies a part of another image to a place in this one, or as much of it as there is room for.
		void Paste(const Image& from, int left, int top, int width, int height, int x, int y);
	};

	/// Puts the picture at this address at the end of data, or nothing but a mark when there is none.
	void CopyPicture(const Memory& m, u32 address, Buffer& data);

	/// Takes the first picture off data that CopyPicture has written. Empty when there was none.
	Image TakePicture(Bytes& data);

	/// The picture that a file of the disc is made of.
	Image PictureInFile(Bytes file);

	/// The game draws its display in the two fields of a frame, and has the lines of the first field in the upper half of a
	/// picture and those of the second in the lower one. This brings them together.
	Image Woven(const Image& fields);

	/// A picture for the page, from the part "file.tex".
	struct FilePicture
	{
		const char* name;
		const char* file;
		const char* part;
		bool fields = true; // see Woven
	};

	/// Returns whether any of them is there.
	bool GatherPictures(const Memory& m, const Engine& engine, std::span<const FilePicture> wanted, Buffer& data);
	bool DrawPictures(Bytes data, std::span<const FilePicture> wanted, const Publish& publish);

	/// The letters of the engine's font at this address come as the picture "letters": white, with the characters from the blank on in
	/// cells of this size, LETTER_COLUMNS in a row. The SNOW_BUTTON_KINDS buttons that
	/// the font has among them are pictures of their own.
	inline constexpr int LETTER_WIDTH = 32, LETTER_HEIGHT = 36, LETTER_COLUMNS = 16;
	bool GatherLetters(const Memory& m, u32 font, Buffer& data);
	bool DrawLetters(Bytes data, const Publish& publish);

	/// A row of the picture "words".
	struct Line
	{
		char text[200];
	};

	/// The Drawing's second half for a list of lines that its first half has copied.
	bool DrawLines(Bytes data, const Publish& publish);

	/// The row of the picture "map at": the area, which part of its map the picture "map" shows, from the west and from the south,
	/// and how wide and high that is, in SNOW_CELL to a cell.
	struct MapPlace
	{
		u32 area;
		s32 west, south, width, height;
	};

	/// Whether a number is one, and in this range.
	inline bool Between(float value, float low, float high) { return value >= low && value <= high; }

	/// A row of a panel's list of pictures for one that a Drawing makes.
	constexpr Texture Made(const char* name, const Drawing& drawing)
	{
		return {.name = name, .width = 0, .height = 0, .depth = 4, .layout = Layout::Linear, .pixels = 0, .palette = 0, .drawing = &drawing};
	}
} // namespace GamePanels::Snowblind

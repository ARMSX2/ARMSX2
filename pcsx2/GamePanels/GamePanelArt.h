// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Takes the lettering, icons and street maps for a game's panel from the player's own copy of the game: from the
// textures it has in memory, and from the disc image for the street maps and for what the game keeps in memory in
// one level only. ARMSX2 contains none of these pictures, only where they are and the checksum they must have. What
// does not match is left out, and the panel draws plain shapes in its place.
//
// Copying memory and decoding are separate steps because they belong to different threads: only the thread that
// owns a memory may read it (CaptureMain, CaptureGraphics), and everything after that works on the copy.

#pragma once

#include "GamePanels/GamePanels.h"

#include <functional>
#include <span>
#include <vector>

namespace GamePanels
{
	/// How a texture's colour indices are arranged where they are read.
	enum class Layout
	{
		Linear, // main memory, row by row
		Upload, // main memory, arranged for a transfer to the GS as a half-size picture of a deeper format
		Pages, // main memory, arranged for a transfer to the GS as a 32-bit picture one page (64 pixels) wide
		Local, // GS memory, in the GS's own order; the palette is there too
		High, // GS memory, in the top byte of each 32-bit pixel; the palette is in main memory
		HighHalf, // GS memory, in the lower half of that byte, 4 bits; the palette is there too
		HighTop, // GS memory, in the upper half of that byte, 4 bits; the palette is in main memory
		HighTopLocal, // the same with the palette in GS memory
		Upload32, // like Upload, but as a 32-bit picture whatever the depth; a square, or pages (128 by 128 of 4 bits) one beside the other
		Sheet, // like Pages, but with the palette in a transfer of its own, without gaps between its rows
		Indexed, // rows in main memory with the palette still in index order, before the game prepares it for the GS
	};

	/// An address in the memory that is read. In main memory it can be relative to a pointer the game keeps at a fixed
	/// address, for what the game puts somewhere else each time it starts. With more than one step, the pointer leads to
	/// a structure whose first word is the next pointer.
	struct Place
	{
		constexpr Place(u32 address)
			: address(address)
		{
		}
		constexpr Place(u32 pointer, u32 offset, int steps = 1)
			: address(offset)
			, pointer(pointer)
			, steps(steps)
		{
		}

		u32 address;
		u32 pointer = 0; // the address of the pointer, or 0 for none
		int steps = 0; // how many pointers to follow
	};

	struct Drawing;

	struct Texture
	{
		const char* name;
		int width, height;
		int depth; // bits per index: 4 or 8. A Linear one of 32 has its colours itself, and no palette
		Layout layout;
		Place pixels, palette;
		u32 pixel_crc = 0, palette_crc = 0; // for an Upload, pixel_crc covers the indices and then the palette
		int stride = 0; // the indices from one row to the next, when that is more than the width

		/// Finds the picture through the game's own description of it, which is in main memory, and fills in its size and places,
		/// and its layout if that can differ. False when the description does not hold together. A picture that has checksums is
		/// still checked by them.
		bool (*find)(std::span<const u8> memory, Texture& texture) = nullptr;

		int tile = -1; // which square of a picture made of squares this is, or -1 for a picture of its own

		const Drawing* drawing = nullptr; // for a picture the game does not have; then only the name counts of all this
	};

	/// Receives one picture, as 0xAARRGGBB. A tile of 0 or more is that square of the street map or of the radar's icons,
	/// -1 a picture of its own. Returning false stops the loading. One without pixels is no picture: with a width and no height
	/// it says that there is none of this name now, so that an earlier one has to go, and without a width it only asks whether
	/// to go on, where some time has gone by without one.
	using Publish = std::function<bool(const char* name, int width, int height, int tile, const std::vector<u32>& pixels)>;

	/// A picture made here, from what the game knows about its world or from a form of the game's own.
	struct Drawing
	{
		/// Copies what the picture needs, on the thread that owns main memory. False when the game does not have it now.
		bool (*gather)(std::span<const u8> memory, std::vector<u8>& data);

		/// Draws and publishes it, on the thread that loads pictures. False when it was not published, for instance because
		/// the data does not hold together.
		bool (*draw)(std::span<const u8> data, const Publish& publish);
	};

	/// Fills dest with user data (2048 bytes a sector) from this sector on.
	using SectorReader = std::function<bool(u32 sector, std::span<u8> dest)>;

	/// Turns indices and palette into colours. False when either is too short, when the size does not go with the layout, or
	/// when publish returns false.
	bool Decode(const Texture& texture, std::span<const u8> pixels, std::span<const u8> palette, const Publish& publish,
		int tile = -1);

	/// Decodes and publishes a picture in Sony's own format, TIM2, with 16 or 256 colours. False when the data is none.
	bool PublishTim2(std::span<const u8> data, const char* name, const Publish& publish);

	/// Graphics memory after a transfer of 32-bit pixels to its start, with this many in a row.
	std::vector<u8> InGraphics(std::span<const u8> sent, int width);

	/// The squares of the picture "marks" have this size, and each has the icon of its own number on the game's radar.
	inline constexpr int ICON_SIZE = 16;

	/// A map of Dragon Quest VIII comes with numbers, which are pictures too: a row for each record, two pixels for each of
	/// its numbers (32-bit floats), with half of its bits in the lower half of a pixel, the upper half first. "floors" says
	/// how the player's place is found on the picture "floor0", "floor1" and so on, and "houses" where in a town it is
	/// while he is in a building. DragonQuest8.cpp says what each number is.
	inline constexpr int MAP_FLOOR_SIZE = 22;
	inline constexpr int MAP_HOUSE_SIZE = 4;

	/// The parts a game's pictures come in, one bit each: the disc's all together, apart from those that every scene has the same,
	/// which are only loaded once if the game has a part for them, and every texture in memory. A game
	/// does not have all of its textures in memory at all times, so each part can be asked for again on its own.
	using Parts = u32;
	inline constexpr Parts DISC_PART = 1, LASTING_PART = 1u << 30;
	Parts AllParts(Game game);

	/// A copy of one texture as the game has it in memory.
	struct Snapshot
	{
		Snapshot(const Texture& texture, Parts part);

		Texture texture;
		Parts part;
		std::vector<u8> pixels, palette;
		bool captured = true; // false when a place it is read from turned out to be outside the memory
	};

	/// Room for the wanted ones of the textures a game's panel takes from memory.
	std::vector<Snapshot> TexturesInMemory(Game game, Parts wanted);

	/// Whether any part of these is in GS memory, so that CaptureGraphics is needed for them.
	bool NeedsGraphicsMemory(const std::vector<Snapshot>& shots);

	/// Copies what is in main memory, on the thread that owns it.
	void CaptureMain(std::vector<Snapshot>& shots, std::span<const u8> memory);

	/// Copies what is in GS memory, on the thread that owns it.
	void CaptureGraphics(std::vector<Snapshot>& shots, std::span<const u8> memory);

	/// Decodes the copies whose checksum matches and skips the others: the game may have had something else there.
	/// Returns the parts published.
	Parts PublishTextures(const std::vector<Snapshot>& shots, const Publish& publish);

	/// Reads the disc's parts for a Scene, or one of them. False when some of it is unreadable or not what it should be.
	bool PublishDisc(Game game, const SectorReader& read, const Publish& publish, s32 scene = 0, Parts parts = DISC_PART | LASTING_PART);
} // namespace GamePanels

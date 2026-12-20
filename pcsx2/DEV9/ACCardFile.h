// SPDX-FileCopyrightText: 2026 PCSX2x6 contributors
// SPDX-License-Identifier: GPL-3.0+

// Arcade card reader emulation from PCSX2x6 (https://github.com/PS2Homebrew-arcade/pcsx2x6),
// contributed by Keropon (PCSX2x6 PR #169). Only reached while an arcade game runs
// (Arcade::IsActive(), common/ARCADE.h).

// One file per arcade card: "<name>.card.png". It is a PNG of the card's front (art with the print 
// on it, 442x700, the card at the print head's 8.18 dots/mm), so any image viewer shows the card, 
// plus private chunks, which viewers skip:
//
//   caDt  required  format version (1), then the card data: the same bytes an old "<card>.bin" held
//   caIn  optional  the print head's ink alone: a 1-bit 336x576 greyscale PNG, black = a burnt dot,
//                   drawn on the front at 63,71 in the ink colour. Kept apart from the art, so
//                   erasing a printed row brings the art back and the art can change under the print
//   caFr  optional  front art without ink (442x700 PNG); none = a plain white card
//   caBk  optional  back art (442x700 PNG); none = a plain white card
//
// The visible image is only a picture of the card: it is rebuilt from the chunks on every save.
// Image editors drop unknown chunks when they save, so a re-saved file has no caDt and is refused
// rather than read as a blank card. Older cards ("<card>.bin" with "<card>.bin.png" ink and
// ".bin.front.png" / ".bin.back.png" art beside it) still load, and are saved in this format.
// An external reader should use the same format

#pragma once

#include "common/Image.h"
#include "common/Pcsx2Types.h"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class Error;

namespace ACCardFile
{
	static constexpr std::string_view EXTENSION = ".card.png";
	static constexpr std::string_view LEGACY_EXTENSION = ".bin";
	static constexpr u8 VERSION = 1;

	static constexpr u32 PANEL_W = 442;
	static constexpr u32 PANEL_H = 700;
	static constexpr u32 PRINT_X = 63; // ink window on the panel
	static constexpr u32 PRINT_Y = 71;
	static constexpr u32 INK_RGB = 0x00966464; // the head's one colour, #646496 (RGBA8 little endian)

	struct Card
	{
		std::vector<u8> data;
		RGBA8Image ink; // invalid (0x0) = never printed
		RGBA8Image front; // invalid = plain
		RGBA8Image back; // invalid = plain
	};

	// "<name>.card.png" (not an old external-reader render, "<name>.bin.card.png").
	bool IsCardFile(std::string_view path);
	// an older "<name>.bin" card.
	bool IsLegacyCardFile(std::string_view path);
	// where a card is saved: itself, or the new-format name of an older card.
	std::string SavePath(std::string_view path);

	std::optional<std::vector<u8>> Pack(const Card& card, Error* error);
	bool Unpack(std::span<const u8> file, Card* card, Error* error);

	// Either format.
	bool Load(const std::string& path, Card* card, Error* error);
	// New format, written to a temporary file and renamed over the old one.
	bool Save(const std::string& path, const Card& card, Error* error);

	// The visible image: front art (or white) with the ink on it.
	RGBA8Image RenderFront(const Card& card);
	// Files an older card is made of, for backing up and removing once it is converted.
	std::vector<std::string> LegacyFiles(const std::string& bin_path);
} // namespace ACCardFile

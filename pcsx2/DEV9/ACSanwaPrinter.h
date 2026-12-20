// SPDX-FileCopyrightText: 2020-2025 wutno (https://github.com/GXTX), 2026 PCSX2x6 contributors
// SPDX-License-Identifier: GPL-3.0+

// Arcade card reader emulation from PCSX2x6 (https://github.com/PS2Homebrew-arcade/pcsx2x6),
// contributed by Keropon (PCSX2x6 PR #169). Only reached while an arcade game runs
// (Arcade::IsActive(), common/ARCADE.h).

// Thermal print head of the Sanwa CRP-1231: rasterises image (7B), text line (7C), erase (7D)
// and user glyph (7A) commands onto the card face: ink on transparency, 336x576, saved in the
// card file (ACCardFile). Port of Hi-Touch's internal/printer, so cards and their
// prints are interchangeable with it.

#pragma once

#include "common/Image.h"
#include "common/Pcsx2Types.h"

#include <array>
#include <memory>
#include <span>
#include <string>
#include <vector>

class SanwaPrinter
{
public:
	static constexpr u32 CARD_WIDTH = 336;
	static constexpr u32 CARD_HEIGHT = 576;

	SanwaPrinter();
	~SanwaPrinter();

	// The card under the head, with its existing print, so later prints and erases build on it.
	void InsertCard(RGBA8Image ink);
	// Eject: flushes queued lines and hands back the print.
	RGBA8Image RemoveCard();

	void RegisterFont(std::span<const u8> data);
	void QueuePrintImage(std::span<const u8> data);
	void QueuePrintLine(std::span<const u8> data);
	void Erase(u8 begin, u8 end);

private:
	struct ImageCmd
	{
		u8 x_begin, x_end, y_begin, y_end, packet_id;
		std::vector<u8> data;
	};
	struct LineCmd
	{
		u8 offset;
		std::vector<u8> data;
	};
	struct Font;

	void EnsureCanvas();
	void RenderImages();
	void RenderLines();
	void RenderLine(Font& font, const LineCmd& line);
	int DrawGlyph(Font& font, u32 codepoint, int x, int y, int x_scale, int y_scale);
	std::pair<int, int> Blit(const RGBA8Image& src, int x, int y, int x_scale, int y_scale);
	Font* GetFont();

	RGBA8Image m_canvas;
	std::array<std::unique_ptr<RGBA8Image>, 256> m_glyphs;
	std::vector<ImageCmd> m_images;
	std::vector<LineCmd> m_lines;
	std::unique_ptr<Font> m_font;
	bool m_font_tried = false;
};

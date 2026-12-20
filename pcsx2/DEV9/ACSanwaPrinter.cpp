// SPDX-FileCopyrightText: 2020-2025 wutno (https://github.com/GXTX), 2026 PCSX2x6 contributors
// SPDX-License-Identifier: GPL-3.0+

// Arcade card reader emulation from PCSX2x6 (https://github.com/PS2Homebrew-arcade/pcsx2x6),
// contributed by Keropon (PCSX2x6 PR #169). Only reached while an arcade game runs
// (Arcade::IsActive(), common/ARCADE.h).

#include "ACSanwaPrinter.h"
#include "ACCardFile.h"

#include "Config.h"

#include "common/Console.h"
#include "common/FileSystem.h"

#include <ft2build.h>
#include FT_FREETYPE_H

#include <algorithm>

extern wchar_t ShiftJIS_ConvertChar(const u8* input, int& used);

static constexpr int CELL = 24; // print grid cell, px
static constexpr int GLYPH = 24; // user glyph size, px
static constexpr int FONT_SIZE = 24; // px
// Extra gaps on a vertical card, per offset step and per carriage return. A return was +4
// (YACardEmu); +8 makes the pitch 32 dots, which lands Cobra's and iM@S's text rows on the
// fields their card art prints for them.
static constexpr int OFFSET_GAP = 2;
static constexpr int RETURN_GAP = 8;
static constexpr u32 INK_RGB = ACCardFile::INK_RGB;

// Line control bytes.
static constexpr u8 CTL_RETURN = '\r', CTL_DOUBLE = 0x11, CTL_RESET_SCALE = 0x14, CTL_ESCAPE = 0x1B,
					CTL_GLYPH = 0x67, CTL_SET_SCALE = 0x73;

struct SanwaPrinter::Font
{
	FT_Library lib = nullptr;
	FT_Face face = nullptr;
	int ascent = 0;
	int line_skip = 0;

	~Font()
	{
		if (face)
			FT_Done_Face(face);
		if (lib)
			FT_Done_FreeType(lib);
	}
};

// The thermal head burns a dot or it doesn't: coverage of half or more is a dot (so smoothed
// font edges come out as whole dots), in the one ink colour. That keeps the print 1-bit, which
// is how the card file stores it.
static void Over(u32& dst, u8 a)
{
	if (a >= 128)
		dst = 0xFF000000u | INK_RGB;
}

static int Round26_6(long v) { return static_cast<int>((v + 32) >> 6); }

SanwaPrinter::SanwaPrinter() = default;
SanwaPrinter::~SanwaPrinter() = default;

void SanwaPrinter::InsertCard(RGBA8Image ink)
{
	m_canvas = std::move(ink);
	EnsureCanvas();
}

RGBA8Image SanwaPrinter::RemoveCard()
{
	RenderLines(); // lines queued with "wait"
	return std::move(m_canvas);
}

// The card's print (resumed by InsertCard), or a blank one. Nothing is ever drawn under it.
void SanwaPrinter::EnsureCanvas()
{
	if (m_canvas.GetWidth() != CARD_WIDTH || m_canvas.GetHeight() != CARD_HEIGHT)
		m_canvas = RGBA8Image(CARD_WIDTH, CARD_HEIGHT, std::vector<u32>(CARD_WIDTH * CARD_HEIGHT, 0));
}

// A 24x24 user glyph: slot byte + 0x48 bytes of MSB-first bitmap.
void SanwaPrinter::RegisterFont(std::span<const u8> data)
{
	if (data.size() != 0x49)
		return;
	auto glyph = std::make_unique<RGBA8Image>(GLYPH, GLYPH, std::vector<u32>(GLYPH * GLYPH, 0));
	int idx = 0;
	for (u8 b : data.subspan(1))
		for (int i = 7; i >= 0; i--, idx++)
			if (idx < GLYPH * GLYPH && (b & (1 << i)))
				glyph->SetPixel(idx % GLYPH, idx / GLYPH, 0xFF000000u | INK_RGB);
	m_glyphs[data[0]] = std::move(glyph);
}

// mode, buffer control, x begin, x end, y begin, y end, packet id, packet count, bitmap...
void SanwaPrinter::QueuePrintImage(std::span<const u8> data)
{
	if (data.size() < 8)
		return;
	EnsureCanvas();
	m_images.push_back({data[2], data[3], data[4], data[5], data[6], {data.begin() + 8, data.end()}});
	if (data[0] == '0') // print now; '1' waits for more frames
		RenderImages();
}

// mode, buffer control, line offset, Shift-JIS text with control bytes...
void SanwaPrinter::QueuePrintLine(std::span<const u8> data)
{
	if (data.size() < 3)
		return;
	EnsureCanvas();
	if (data[1] == '0') // buffer control: clear
		m_lines.clear();
	m_lines.push_back({std::min<u8>(data[2], 0x14), {data.begin() + 3, data.end()}});
	if (data[0] == '0')
		RenderLines();
}

// Clears whole rows of cells [begin, end] (1-based).
void SanwaPrinter::Erase(u8 begin, u8 end)
{
	EnsureCanvas();
	const int y0 = std::max(0, CELL * (begin - 1));
	const int y1 = std::min<int>(m_canvas.GetHeight(), CELL * (begin - 1) + CELL * (end - begin + 1));
	for (int y = y0; y < y1; y++)
		std::fill_n(m_canvas.GetRowPixels(y), m_canvas.GetWidth(), 0u);
}

void SanwaPrinter::RenderImages()
{
	if (m_images.empty())
		return;
	std::stable_sort(m_images.begin(), m_images.end(), [](const ImageCmd& a, const ImageCmd& b) { return a.packet_id < b.packet_id; });
	const ImageCmd& first = m_images.front();
	const int width = CELL * (first.x_end - first.x_begin + 1);
	const int height = CELL * (first.y_end - first.y_begin + 1);
	const int px = CELL * (first.x_begin - 1), py = CELL * (first.y_begin - 1);
	if (width > 0 && height > 0)
	{
		int x = 0, y = 0;
		for (const ImageCmd& pk : m_images)
			for (u8 b : pk.data)
				for (int i = 7; i >= 0; i--)
				{
					const int cx = px + x, cy = py + y;
					if (y < height && (b & (1 << i)) && cx >= 0 && cy >= 0 && cx < static_cast<int>(m_canvas.GetWidth()) &&
						cy < static_cast<int>(m_canvas.GetHeight()))
						m_canvas.SetPixel(cx, cy, 0xFF000000u | INK_RGB);
					if (++x == width)
					{
						x = 0;
						y++;
					}
				}
	}
	m_images.clear();
}

SanwaPrinter::Font* SanwaPrinter::GetFont()
{
	if (m_font_tried)
		return m_font.get();
	m_font_tried = true;

	std::vector<std::string> paths = {EmuFolders::GetOverridableResourcePath("fonts" FS_OSPATH_SEPARATOR_STR "kochi-gothic-subst.ttf")};
#if defined(__ANDROID__)
	// Android ships Noto Sans CJK (face 0 is the Japanese one), so the APK carries no font of its own.
	// Older or vendor builds without Noto CJK still carry one of the Droid fallbacks.
	paths.insert(paths.end(), {"/system/fonts/NotoSansCJK-Regular.ttc", "/system/fonts/NotoSerifCJK-Regular.ttc",
								  "/system/fonts/DroidSansJapanese.ttf", "/system/fonts/DroidSansFallbackFull.ttf",
								  "/system/fonts/DroidSansFallback.ttf"});
#elif defined(_WIN32)
	paths.insert(paths.end(), {"C:\\Windows\\Fonts\\msgothic.ttc", "C:\\Windows\\Fonts\\YuGothM.ttc", "C:\\Windows\\Fonts\\meiryo.ttc"});
#else
	paths.insert(paths.end(), {"/usr/share/fonts/truetype/kochi/kochi-gothic.ttf", "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
								  "/System/Library/Fonts/ヒラギノ角ゴシック W3.ttc"});
#endif
	auto font = std::make_unique<Font>();
	if (FT_Init_FreeType(&font->lib) != 0)
		return nullptr;
	for (const std::string& path : paths)
	{
		if (!FileSystem::FileExists(path.c_str()))
			continue;
		// FreeType reads the face from the file as it needs it: the system CJK collections are
		// 25-35 MB, which there is no reason to hold in memory for a few lines of card text.
		if (FT_New_Face(font->lib, path.c_str(), 0, &font->face) != 0)
		{
			font->face = nullptr;
			continue;
		}
		FT_Set_Char_Size(font->face, 0, FONT_SIZE * 64, 72, 72);
		font->ascent = Round26_6(font->face->size->metrics.ascender);
		font->line_skip = Round26_6(font->face->size->metrics.height);
		m_font = std::move(font);
		return m_font.get();
	}
	Console.Warning("CARDRW: no Japanese font for card text; text prints are skipped");
	return nullptr;
}

void SanwaPrinter::RenderLines()
{
	if (m_lines.empty())
		return;
	if (Font* font = GetFont())
	{
		EnsureCanvas();
		for (const LineCmd& line : m_lines)
			RenderLine(*font, line);
	}
	m_lines.clear();
}

void SanwaPrinter::RenderLine(Font& font, const LineCmd& line)
{
	int x = 0, y = 0, x_scale = 1, y_scale = 1, max_y = 0;
	bool y_compensate = false;
	if (line.offset > 1)
		y += font.line_skip * line.offset + line.offset * OFFSET_GAP;

	std::vector<u8> text;
	auto flush = [&]() {
		text.push_back(0); // the decoder may look at a second byte
		for (size_t i = 0; i + 1 < text.size();)
		{
			int used = 1;
			const u32 cp = static_cast<u16>(ShiftJIS_ConvertChar(&text[i], used));
			i += used;
			if (y_compensate && max_y > 0)
			{
				y += max_y - font.line_skip;
				y_compensate = false;
			}
			max_y = std::max(max_y, DrawGlyph(font, cp, x, y, x_scale, y_scale));
			if (FT_Load_Char(font.face, cp, FT_LOAD_DEFAULT) == 0)
				x += Round26_6(font.face->glyph->advance.x) * x_scale;
		}
		text.clear();
	};

	const std::vector<u8>& d = line.data;
	for (size_t i = 0; i < d.size(); i++)
	{
		switch (d[i])
		{
			case CTL_RETURN:
				flush();
				y += font.line_skip * y_scale + RETURN_GAP;
				x = 0;
				x_scale = y_scale = 1;
				y_compensate = false;
				max_y = 0;
				break;
			case CTL_DOUBLE:
				flush();
				y_scale = 2;
				break;
			case CTL_RESET_SCALE:
				flush();
				if (y_scale != 1)
					y_compensate = true;
				x_scale = y_scale = 1;
				break;
			case CTL_ESCAPE:
				flush();
				if (i + 1 >= d.size())
					break;
				i++;
				if (d[i] == CTL_SET_SCALE && i + 2 < d.size())
				{
					auto scale = [](u8 b) { return (b >= '1' && b <= '9') ? b - '0' : 1; };
					y_scale = scale(d[i + 1]);
					x_scale = scale(d[i + 2]);
					i += 2;
				}
				else if (d[i] == CTL_GLYPH && i + 1 < d.size())
				{
					i++;
					if (const RGBA8Image* g = m_glyphs[d[i]].get())
						x += Blit(*g, x, (y_scale != 1) ? y - GLYPH : y, x_scale, y_scale).first; // scaled glyphs sit one glyph higher
				}
				break;
			default:
				text.push_back(d[i]);
				break;
		}
	}
	flush();
}

// Draws one character with its top at y; returns the drawn height.
int SanwaPrinter::DrawGlyph(Font& font, u32 codepoint, int x, int y, int x_scale, int y_scale)
{
	if (FT_Load_Char(font.face, codepoint, FT_LOAD_RENDER) != 0)
		return 0;
	const FT_GlyphSlot g = font.face->glyph;
	const FT_Bitmap& bm = g->bitmap;
	if (bm.width == 0 || bm.rows == 0 || bm.pixel_mode != FT_PIXEL_MODE_GRAY)
		return 0;
	RGBA8Image box(bm.width, bm.rows, std::vector<u32>(bm.width * bm.rows, 0));
	for (u32 r = 0; r < bm.rows; r++)
		for (u32 c = 0; c < bm.width; c++)
			Over(box.GetRowPixels(r)[c], bm.buffer[r * bm.pitch + c]);
	return Blit(box, x + g->bitmap_left, y + font.ascent - g->bitmap_top, x_scale, y_scale).second;
}

// Draws src at (x, y), nearest-neighbour scaled; returns the drawn size.
std::pair<int, int> SanwaPrinter::Blit(const RGBA8Image& src, int x, int y, int x_scale, int y_scale)
{
	x_scale = std::max(x_scale, 1);
	y_scale = std::max(y_scale, 1);
	const int w = src.GetWidth() * x_scale, h = src.GetHeight() * y_scale;
	for (int j = 0; j < h; j++)
	{
		const int cy = y + j;
		if (cy < 0 || cy >= static_cast<int>(m_canvas.GetHeight()))
			continue;
		for (int i = 0; i < w; i++)
		{
			const int cx = x + i;
			if (cx < 0 || cx >= static_cast<int>(m_canvas.GetWidth()))
				continue;
			Over(m_canvas.GetRowPixels(cy)[cx], src.GetRowPixels(j / y_scale)[i / x_scale] >> 24);
		}
	}
	return {w, h};
}

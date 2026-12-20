// SPDX-FileCopyrightText: 2026 PCSX2x6 contributors
// SPDX-License-Identifier: GPL-3.0+

// Arcade card reader emulation from PCSX2x6 (https://github.com/PS2Homebrew-arcade/pcsx2x6),
// contributed by Keropon (PCSX2x6 PR #169). Only reached while an arcade game runs
// (Arcade::IsActive(), common/ARCADE.h).

#include "ACCardFile.h"

#include "common/Console.h"
#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/Path.h"

#include "fmt/format.h"

#include <png.h>
#include <zlib.h>

#include <algorithm>

#include <cstring>

static constexpr u8 PNG_SIGNATURE[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
static constexpr char CHUNK_DATA[] = "caDt";
static constexpr char CHUNK_INK[] = "caIn";
static constexpr char CHUNK_FRONT[] = "caFr";
static constexpr char CHUNK_BACK[] = "caBk";

static u32 ReadBE32(const u8* p)
{
	return (u32{p[0]} << 24) | (u32{p[1]} << 16) | (u32{p[2]} << 8) | u32{p[3]};
}

static void AppendBE32(std::vector<u8>& out, u32 v)
{
	const u8 b[4] = {static_cast<u8>(v >> 24), static_cast<u8>(v >> 16), static_cast<u8>(v >> 8), static_cast<u8>(v)};
	out.insert(out.end(), b, b + 4);
}

static void AppendChunk(std::vector<u8>& out, const char* type, std::span<const u8> data)
{
	AppendBE32(out, static_cast<u32>(data.size()));
	const size_t start = out.size();
	out.insert(out.end(), type, type + 4);
	out.insert(out.end(), data.begin(), data.end());
	AppendBE32(out, static_cast<u32>(crc32(0, out.data() + start, static_cast<uInt>(out.size() - start))));
}

static bool EncodeImage(const RGBA8Image& image, std::vector<u8>* out, Error* error)
{
	std::optional<std::vector<u8>> png = image.SaveToBuffer("chunk.png");
	if (!png)
	{
		Error::SetStringView(error, "Failed to encode a card image.");
		return false;
	}
	*out = std::move(*png);
	return true;
}

// The ink is 1-bit: a dot or none, in the ink colour. A pixel with half alpha or more is a dot.
static bool IsDot(u32 rgba) { return (rgba >> 24) >= 128; }

static RGBA8Image BinaryInk(const RGBA8Image& ink)
{
	RGBA8Image out(ink);
	for (u32 y = 0; y < out.GetHeight(); y++)
		for (u32 x = 0; x < out.GetWidth(); x++)
			out.SetPixel(x, y, IsDot(out.GetPixel(x, y)) ? (0xFF000000u | ACCardFile::INK_RGB) : 0);
	return out;
}

// caIn: a 1-bit greyscale PNG, black = dot, white = no dot, so on its own it reads as the print.
static bool EncodeInk(const RGBA8Image& ink, std::vector<u8>* out, Error* error)
{
	std::vector<u8> row((ink.GetWidth() + 7) / 8); // before setjmp: a longjmp must not skip a destructor
	png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
	png_infop info = png ? png_create_info_struct(png) : nullptr;
	if (!info || setjmp(png_jmpbuf(png)))
	{
		png_destroy_write_struct(&png, info ? &info : nullptr);
		Error::SetStringView(error, "Failed to encode the card's print.");
		return false;
	}
	out->clear();
	png_set_write_fn(png, out, [](png_structp p, png_bytep data, png_size_t size) {
		auto* v = static_cast<std::vector<u8>*>(png_get_io_ptr(p));
		v->insert(v->end(), data, data + size);
	}, nullptr);
	png_set_IHDR(png, info, ink.GetWidth(), ink.GetHeight(), 1, PNG_COLOR_TYPE_GRAY, PNG_INTERLACE_NONE,
		PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
	png_write_info(png, info);
	for (u32 y = 0; y < ink.GetHeight(); y++)
	{
		std::fill(row.begin(), row.end(), 0xFF);
		for (u32 x = 0; x < ink.GetWidth(); x++)
			if (IsDot(ink.GetPixel(x, y)))
				row[x / 8] &= ~(0x80 >> (x % 8));
		png_write_row(png, row.data());
	}
	png_write_end(png, nullptr);
	png_destroy_write_struct(&png, &info);
	return true;
}

static bool DecodeInk(std::span<const u8> data, RGBA8Image* ink, Error* error)
{
	if (!ink->LoadFromBuffer("chunk.png", data.data(), data.size()))
	{
		Error::SetStringView(error, "The card's print is damaged.");
		return false;
	}
	for (u32 y = 0; y < ink->GetHeight(); y++)
		for (u32 x = 0; x < ink->GetWidth(); x++)
			ink->SetPixel(x, y, (ink->GetPixel(x, y) & 0xFF) < 128 ? (0xFF000000u | ACCardFile::INK_RGB) : 0); // dark = dot
	return true;
}

static bool DecodeImage(std::span<const u8> png, RGBA8Image* image, const char* what, Error* error)
{
	if (image->LoadFromBuffer("chunk.png", png.data(), png.size()))
		return true;
	Error::SetString(error, fmt::format("The card's {} image is damaged.", what));
	return false;
}

bool ACCardFile::IsCardFile(std::string_view path)
{
	return path.ends_with(EXTENSION) && !path.substr(0, path.size() - EXTENSION.size()).ends_with(LEGACY_EXTENSION);
}

bool ACCardFile::IsLegacyCardFile(std::string_view path)
{
	return path.ends_with(LEGACY_EXTENSION);
}

std::string ACCardFile::SavePath(std::string_view path)
{
	if (IsLegacyCardFile(path))
		return std::string(path.substr(0, path.size() - LEGACY_EXTENSION.size())) + std::string(EXTENSION);
	return std::string(path);
}

std::vector<std::string> ACCardFile::LegacyFiles(const std::string& bin_path)
{
	// The data, the ink, art an external reader kept beside it, and the renders it made.
	return {bin_path, bin_path + ".png", bin_path + ".front.png", bin_path + ".back.png", bin_path + ".card.png",
		bin_path + ".render.png"};
}

RGBA8Image ACCardFile::RenderFront(const Card& card)
{
	RGBA8Image out(PANEL_W, PANEL_H, std::vector<u32>(PANEL_W * PANEL_H, 0xFFFFFFFFu));
	if (card.front.IsValid())
	{
		for (u32 y = 0; y < std::min(PANEL_H, card.front.GetHeight()); y++)
			for (u32 x = 0; x < std::min(PANEL_W, card.front.GetWidth()); x++)
				out.SetPixel(x, y, card.front.GetPixel(x, y));
	}
	if (card.ink.IsValid())
	{
		// Straight alpha over (RGBA bytes, little-endian u32).
		for (u32 y = 0; y < card.ink.GetHeight() && PRINT_Y + y < PANEL_H; y++)
		{
			for (u32 x = 0; x < card.ink.GetWidth() && PRINT_X + x < PANEL_W; x++)
			{
				const u32 src = card.ink.GetPixel(x, y);
				const u32 a = src >> 24;
				if (a == 0)
					continue;
				const u32 dst = out.GetPixel(PRINT_X + x, PRINT_Y + y);
				const u32 da = dst >> 24;
				const u32 oa = a + da * (255 - a) / 255;
				u32 px = oa << 24;
				for (u32 shift = 0; shift < 24; shift += 8)
				{
					const u32 s = (src >> shift) & 0xFF, d = (dst >> shift) & 0xFF;
					px |= ((s * a + d * da * (255 - a) / 255) / oa) << shift;
				}
				out.SetPixel(PRINT_X + x, PRINT_Y + y, px);
			}
		}
	}
	return out;
}

std::optional<std::vector<u8>> ACCardFile::Pack(const Card& in, Error* error)
{
	// The visible image is drawn from the same 1-bit ink the file keeps, so it can be rebuilt.
	Card card;
	card.data = in.data;
	card.front = in.front;
	card.back = in.back;
	if (in.ink.IsValid())
		card.ink = BinaryInk(in.ink);

	std::vector<u8> out;
	if (!EncodeImage(RenderFront(card), &out, error))
		return std::nullopt;
	// libpng's output ends with the 12-byte IEND chunk: the card's chunks go right before it.
	if (out.size() < sizeof(PNG_SIGNATURE) + 12 || std::memcmp(&out[out.size() - 8], "IEND", 4) != 0)
	{
		Error::SetStringView(error, "Unexpected PNG encoder output.");
		return std::nullopt;
	}
	std::vector<u8> iend(out.end() - 12, out.end());
	out.resize(out.size() - 12);

	std::vector<u8> data{VERSION};
	data.insert(data.end(), card.data.begin(), card.data.end());
	AppendChunk(out, CHUNK_DATA, data);
	std::vector<u8> png;
	if (card.ink.IsValid())
	{
		if (!EncodeInk(card.ink, &png, error))
			return std::nullopt;
		AppendChunk(out, CHUNK_INK, png);
	}
	const std::pair<const char*, const RGBA8Image*> art[] = {{CHUNK_FRONT, &card.front}, {CHUNK_BACK, &card.back}};
	for (const auto& [type, image] : art)
	{
		if (!image->IsValid())
			continue;
		if (!EncodeImage(*image, &png, error))
			return std::nullopt;
		AppendChunk(out, type, png);
	}
	out.insert(out.end(), iend.begin(), iend.end());
	return out;
}

bool ACCardFile::Unpack(std::span<const u8> file, Card* card, Error* error)
{
	*card = {};
	if (file.size() < sizeof(PNG_SIGNATURE) || std::memcmp(file.data(), PNG_SIGNATURE, sizeof(PNG_SIGNATURE)) != 0)
	{
		Error::SetStringView(error, "Not a PNG file.");
		return false;
	}
	bool have_data = false;
	size_t pos = sizeof(PNG_SIGNATURE);
	while (pos + 12 <= file.size())
	{
		const u32 length = ReadBE32(&file[pos]);
		if (length > file.size() - pos - 12)
			break; // truncated
		const u8* type = &file[pos + 4];
		const std::span<const u8> body = file.subspan(pos + 8, length);
		const bool ours = std::memcmp(type, "ca", 2) == 0;
		if (ours && ReadBE32(&file[pos + 8 + length]) != static_cast<u32>(crc32(0, type, length + 4)))
		{
			Error::SetString(error, fmt::format("The card's {:.4} chunk is damaged.", reinterpret_cast<const char*>(type)));
			return false;
		}
		if (std::memcmp(type, CHUNK_DATA, 4) == 0)
		{
			if (body.empty() || body[0] != VERSION)
			{
				Error::SetString(error, fmt::format("Card format version {} is not supported.", body.empty() ? 0 : body[0]));
				return false;
			}
			card->data.assign(body.begin() + 1, body.end());
			have_data = true;
		}
		else if (std::memcmp(type, CHUNK_INK, 4) == 0 && !DecodeInk(body, &card->ink, error))
			return false;
		else if (std::memcmp(type, CHUNK_FRONT, 4) == 0 && !DecodeImage(body, &card->front, "front", error))
			return false;
		else if (std::memcmp(type, CHUNK_BACK, 4) == 0 && !DecodeImage(body, &card->back, "back", error))
			return false;
		else if (std::memcmp(type, "IEND", 4) == 0)
			break;
		pos += 12 + length;
	}
	if (!have_data)
	{
		Error::SetStringView(error, "The image has no card data in it. Was it saved by an image editor? "
									"Editors drop the card data; restore the card from the backups folder.");
		return false;
	}
	return true;
}

bool ACCardFile::Load(const std::string& path, Card* card, Error* error)
{
	*card = {};
	std::optional<std::vector<u8>> file = FileSystem::ReadBinaryFile(path.c_str());
	if (!file)
	{
		Error::SetString(error, fmt::format("Cannot read {}.", Path::GetFileName(path)));
		return false;
	}
	if (!IsLegacyCardFile(path))
		return Unpack(*file, card, error);

	card->data = std::move(*file);
	const std::pair<std::string, RGBA8Image*> sidecars[] = {
		{path + ".png", &card->ink}, {path + ".front.png", &card->front}, {path + ".back.png", &card->back}};
	for (const auto& [sidecar, image] : sidecars)
	{
		if (FileSystem::FileExists(sidecar.c_str()) && !image->LoadFromFile(sidecar.c_str()))
			Console.Warning("CARDRW: could not read '%s'", sidecar.c_str());
	}
	return true;
}

bool ACCardFile::Save(const std::string& path, const Card& card, Error* error)
{
	std::optional<std::vector<u8>> file = Pack(card, error);
	if (!file)
		return false;
	const std::string temp = path + ".tmp";
	if (!FileSystem::WriteBinaryFile(temp.c_str(), file->data(), file->size()) ||
		!FileSystem::RenamePath(temp.c_str(), path.c_str(), error))
	{
		if (error && !error->IsValid())
			Error::SetString(error, fmt::format("Cannot write {}.", Path::GetFileName(temp)));
		FileSystem::DeleteFilePath(temp.c_str());
		return false;
	}
	return true;
}

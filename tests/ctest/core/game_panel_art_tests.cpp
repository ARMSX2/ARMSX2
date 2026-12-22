// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The second screen's pictures, on data made up here. The GS's local memory class arranges the textures, so the
// decoder's own address arithmetic is checked against the emulator's. The disc tests build files with the right
// names in the right places and then set their last four bytes so that the checksum comes out as expected.

#include <gtest/gtest.h>

#include "GamePanels/GamePanelArt.h"
#include "GS/GSLocalMemory.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <zlib.h>

using namespace GamePanels;

namespace
{
	struct Picture
	{
		std::string name;
		int width, height, tile;
		std::vector<u32> pixels;
	};

	/// Keeps what is published and stops after `limit` pictures.
	struct Collector
	{
		std::vector<Picture> pictures;
		size_t limit = SIZE_MAX;

		Publish Sink()
		{
			return [this](const char* name, int width, int height, int tile, const std::vector<u32>& pixels) {
				pictures.push_back({name, width, height, tile, pixels});
				return pictures.size() < limit;
			};
		}
	};

	u32 Checksum(std::span<const u8> bytes, u32 seed = 0)
	{
		return crc32(seed, bytes.data(), static_cast<uInt>(bytes.size()));
	}

	/// The index at (x, y) of every made-up texture.
	int IndexAt(int x, int y, int depth) { return (x * 7 + y * 13 + (x ^ y) / 5) & ((1 << depth) - 1); }

	/// The made-up palette's colour as the GS keeps it, and as the decoder returns it.
	u32 GsColour(int i) { return (i * 3 & 255) | ((255 - i) << 8) | ((i ^ 85) << 16) | ((i & 127) << 24); }
	u32 ArgbColour(int i) { return ((i & 127) * 2u << 24) | ((i * 3 & 255) << 16) | ((255 - i) << 8) | (i ^ 85); }

	/// Where the GS looks for colour i of a palette.
	int PaletteX(int i, int depth) { return depth == 4 ? i & 7 : (i & 7) | ((i & 16) >> 1); }
	int PaletteY(int i, int depth) { return depth == 4 ? i >> 3 : ((i & 0xe0) >> 4) | ((i & 8) >> 3); }

	std::vector<u8> LinearPalette(int depth)
	{
		std::vector<u8> palette(4 << depth);
		for (int i = 0; i < 1 << depth; i++)
		{
			const u32 colour = GsColour(i);
			std::memcpy(&palette[4 * (PaletteY(i, depth) * (depth == 4 ? 8 : 16) + PaletteX(i, depth))], &colour, 4);
		}
		return palette;
	}

	std::vector<u8> LinearPixels(int width, int height, int depth)
	{
		std::vector<u8> pixels(width * height * depth / 8);
		for (int y = 0; y < height; y++)
		{
			for (int x = 0; x < width; x++)
			{
				const int p = y * width + x;
				if (depth == 4)
					pixels[p / 2] |= IndexAt(x, y, 4) << (4 * (p & 1));
				else
					pixels[p] = IndexAt(x, y, 8);
			}
		}
		return pixels;
	}

	void ExpectMadeUpPicture(const Picture& picture, int width, int height, int depth)
	{
		ASSERT_EQ(picture.width, width);
		ASSERT_EQ(picture.height, height);
		ASSERT_EQ(picture.pixels.size(), size_t(width) * height);
		for (int y = 0; y < height; y++)
		{
			for (int x = 0; x < width; x++)
				ASSERT_EQ(picture.pixels[y * width + x], ArgbColour(IndexAt(x, y, depth))) << x << "," << y;
		}
	}

	/// The bytes a game keeps in main memory for a texture it sends as a half-size picture: fill GS memory with the
	/// texture as it will be read, then take it out again in the format it is sent in.
	std::vector<u8> UploadPixels(GSLocalMemory& mem, int width, int height, int depth)
	{
		const int sent_width = std::max(128 / depth, width);
		const u32 buffer = std::max(1, sent_width / 64), sent_buffer = std::max(1, sent_width / 2 / 64);
		for (int y = 0; y < height; y++)
		{
			for (int x = 0; x < width; x++)
			{
				if (depth == 4)
					mem.WritePixel4(x, y, IndexAt(x, y, 4), 0, buffer);
				else
					mem.WritePixel8(x, y, IndexAt(x, y, 8), 0, buffer);
			}
		}
		std::vector<u8> bytes;
		for (int y = 0; y < height / 2; y++)
		{
			for (int x = 0; x < sent_width / 2; x++)
			{
				const u32 value = depth == 4 ? mem.ReadPixel16(x, y, 0, sent_buffer) : mem.ReadPixel32(x, y, 0, sent_buffer);
				const u8* p = reinterpret_cast<const u8*>(&value);
				bytes.insert(bytes.end(), p, p + (depth == 4 ? 2 : 4));
			}
		}
		return bytes;
	}

	constexpr Parts TEXTURE_PART = DISC_PART << 1;
	constexpr u32 PIXEL_BLOCK = 0x400, PALETTE_BLOCK = 0x200;

	/// A palette in GS memory, as a 32-bit picture.
	void PutPalette(GSLocalMemory& mem, int depth)
	{
		for (int i = 0; i < 1 << depth; i++)
			mem.WritePixel32(PaletteX(i, depth), PaletteY(i, depth), GsColour(i), PALETTE_BLOCK, 1);
	}

	std::span<const u8> GsBytes(const GSLocalMemory& mem) { return {mem.vm8(), 4 * 1024 * 1024}; }
} // namespace

TEST(GamePanelArt, DecodesRowsOfMainMemory)
{
	for (const int depth : {4, 8})
	{
		Collector out;
		const Texture texture{"made up", 48, 20, depth, Layout::Linear, 0, 0};
		ASSERT_TRUE(Decode(texture, LinearPixels(48, 20, depth), LinearPalette(depth), out.Sink()));
		ASSERT_EQ(out.pictures.size(), 1u);
		EXPECT_EQ(out.pictures[0].name, "made up");
		EXPECT_EQ(out.pictures[0].tile, -1);
		ExpectMadeUpPicture(out.pictures[0], 48, 20, depth);
	}
}

TEST(GamePanelArt, FullAlphaStaysOpaque)
{
	// The GS's 128 is opaque; games also store 255.
	std::vector<u8> palette(64, 0);
	palette[3] = 128;
	palette[7] = 255;
	palette[11] = 64;
	const std::vector<u8> pixels = {0x10, 0x32};
	Collector out;
	ASSERT_TRUE(Decode({"alpha", 4, 1, 4, Layout::Linear, 0, 0}, pixels, palette, out.Sink()));
	EXPECT_EQ(out.pictures[0].pixels, (std::vector<u32>{0xff000000, 0xff000000, 0x80000000, 0}));
}

TEST(GamePanelArt, DecodesWhatTheGameSendsAsAHalfSizePicture)
{
	const auto mem = std::make_unique<GSLocalMemory>();
	const struct
	{
		int width, height, depth;
	} sizes[] = {{16, 16, 4}, {16, 16, 8}, {64, 64, 4}, {128, 128, 4}, {256, 256, 4}, {512, 512, 4}, {64, 32, 8}, {64, 64, 8}, {128, 64, 8}};
	for (const auto& s : sizes)
	{
		SCOPED_TRACE(testing::Message() << s.width << "x" << s.height << " depth " << s.depth);
		std::memset(mem->vm8(), 0, 4 * 1024 * 1024);
		const std::vector<u8> pixels = UploadPixels(*mem, s.width, s.height, s.depth);
		Collector out;
		ASSERT_TRUE(Decode({"sent", s.width, s.height, s.depth, Layout::Upload, 0, 0}, pixels, LinearPalette(s.depth), out.Sink(), 7));
		ASSERT_EQ(out.pictures.size(), 1u);
		EXPECT_EQ(out.pictures[0].tile, 7);
		ExpectMadeUpPicture(out.pictures[0], s.width, s.height, s.depth);
	}
}

TEST(GamePanelArt, DecodesWhatTheGameSendsAsAColumnOfPages)
{
	const auto mem = std::make_unique<GSLocalMemory>();
	for (const int depth : {4, 8})
	{
		SCOPED_TRACE(depth);
		constexpr int width = 256, height = 128;
		for (int y = 0; y < height; y++)
		{
			for (int x = 0; x < width; x++)
			{
				if (depth == 4)
					mem->WritePixel4(x, y, IndexAt(x, y, 4), 0, width / 64);
				else
					mem->WritePixel8(x, y, IndexAt(x, y, 8), 0, width / 64);
			}
		}
		const Snapshot shot(Texture{"pages", width, height, depth, Layout::Pages, 0, 0}, TEXTURE_PART);
		std::vector<u8> pixels, palette(shot.palette.size());
		for (int i = 0; i < width * height * depth / 32; i++)
		{
			const u32 value = mem->ReadPixel32(i % 64, i / 64, 0, 1);
			const u8* p = reinterpret_cast<const u8*>(&value);
			pixels.insert(pixels.end(), p, p + 4);
		}
		// The palette's rows are 64 colours apart.
		for (int i = 0; i < 1 << depth; i++)
		{
			const u32 colour = GsColour(i);
			std::memcpy(&palette[4 * (PaletteY(i, depth) * 64 + PaletteX(i, depth))], &colour, 4);
		}
		ASSERT_EQ(pixels.size(), shot.pixels.size());
		EXPECT_FALSE(NeedsGraphicsMemory({shot}));
		Collector out;
		ASSERT_TRUE(Decode(shot.texture, pixels, palette, out.Sink()));
		ExpectMadeUpPicture(out.pictures[0], width, height, depth);
	}
}

TEST(GamePanelArt, DecodesGsMemory)
{
	const auto mem = std::make_unique<GSLocalMemory>();
	for (const int depth : {4, 8})
	{
		SCOPED_TRACE(depth);
		PutPalette(*mem, depth);
		for (int y = 0; y < 128; y++)
		{
			for (int x = 0; x < 256; x++)
			{
				if (depth == 4)
					mem->WritePixel4(x, y, IndexAt(x, y, 4), PIXEL_BLOCK, 4);
				else
					mem->WritePixel8(x, y, IndexAt(x, y, 8), PIXEL_BLOCK, 4);
			}
		}
		std::vector<Snapshot> shots;
		shots.emplace_back(Texture{"local", 256, 128, depth, Layout::Local, PIXEL_BLOCK * 256, PALETTE_BLOCK * 256}, TEXTURE_PART);
		EXPECT_TRUE(NeedsGraphicsMemory(shots));
		// Main memory has no part of it.
		CaptureMain(shots, {});
		CaptureGraphics(shots, GsBytes(*mem));
		ASSERT_TRUE(shots[0].captured);
		Collector out;
		ASSERT_TRUE(Decode(shots[0].texture, shots[0].pixels, shots[0].palette, out.Sink()));
		ExpectMadeUpPicture(out.pictures[0], 256, 128, depth);
	}
}

TEST(GamePanelArt, DecodesTheTopByteOfGsMemoryWithAPaletteFromMainMemory)
{
	const auto mem = std::make_unique<GSLocalMemory>();
	std::memset(mem->vm8(), 0x5a, 4 * 1024 * 1024);
	for (int y = 0; y < 96; y++)
	{
		for (int x = 0; x < 256; x++)
			mem->WritePixel8H(x, y, IndexAt(x, y, 8), PIXEL_BLOCK, 4);
	}
	std::vector<u8> main(0x1000);
	const std::vector<u8> palette = LinearPalette(8);
	std::copy(palette.begin(), palette.end(), main.begin() + 0x800);

	std::vector<u8> plane;
	std::vector<Snapshot> shots;
	shots.emplace_back(Texture{"high", 256, 96, 8, Layout::High, PIXEL_BLOCK * 256, 0x800, 0, Checksum(palette)}, TEXTURE_PART);
	CaptureMain(shots, main);
	CaptureGraphics(shots, GsBytes(*mem));
	ASSERT_TRUE(shots[0].captured);
	for (size_t i = 3; i < shots[0].pixels.size(); i += 4)
		plane.push_back(shots[0].pixels[i]);
	shots[0].texture.pixel_crc = Checksum(plane);

	Collector out;
	EXPECT_EQ(PublishTextures(shots, out.Sink()), TEXTURE_PART);
	ASSERT_EQ(out.pictures.size(), 1u);
	ExpectMadeUpPicture(out.pictures[0], 256, 96, 8);

	// Another picture in the lower bytes is no concern of this one.
	shots[0].pixels[0] ^= 0xff;
	shots[0].pixels[6] ^= 0xff;
	Collector again;
	EXPECT_EQ(PublishTextures(shots, again.Sink()), TEXTURE_PART);
	EXPECT_EQ(again.pictures.size(), 1u);
	shots[0].pixels[3] ^= 1;
	Collector changed;
	EXPECT_EQ(PublishTextures(shots, changed.Sink()), 0u);
	EXPECT_TRUE(changed.pictures.empty());
}

TEST(GamePanelArt, ShortDataIsNotDecoded)
{
	for (const Layout layout : {Layout::Linear, Layout::Upload, Layout::Pages, Layout::Local, Layout::High})
	{
		for (const int depth : {4, 8})
		{
			if (layout == Layout::High && depth == 4)
				continue;
			const Snapshot shot(Texture{"short", 64, 64, depth, layout, 0, 0}, TEXTURE_PART);
			Collector out;
			const std::span<const u8> pixels = shot.pixels, palette = shot.palette;
			EXPECT_TRUE(Decode(shot.texture, pixels, palette, out.Sink()));
			EXPECT_FALSE(Decode(shot.texture, pixels.first(pixels.size() - 1), palette, out.Sink()));
			EXPECT_FALSE(Decode(shot.texture, pixels, palette.first(palette.size() - 1), out.Sink()));
			EXPECT_EQ(out.pictures.size(), 1u);
		}
	}
}

TEST(GamePanelArt, ATextureWithTheWrongChecksumIsLeftOut)
{
	const auto mem = std::make_unique<GSLocalMemory>();
	const std::vector<u8> rows = LinearPixels(64, 64, 8), sent = UploadPixels(*mem, 64, 64, 8), palette = LinearPalette(8);
	std::vector<Snapshot> shots;
	shots.emplace_back(Texture{"rows", 64, 64, 8, Layout::Linear, 0, 0, Checksum(rows), Checksum(palette)}, TEXTURE_PART);
	shots.emplace_back(Texture{"sent", 64, 64, 8, Layout::Upload, 0, 0, Checksum(palette, Checksum(sent))}, TEXTURE_PART << 1);
	shots[0].pixels = rows;
	shots[1].pixels = sent;
	shots[0].palette = shots[1].palette = palette;

	const auto names = [](const std::vector<Snapshot>& from) {
		Collector out;
		const Parts parts = PublishTextures(from, out.Sink());
		EXPECT_EQ(parts & TEXTURE_PART ? 1u : 0u, out.pictures.empty() ? 0u : out.pictures[0].name == "rows");
		std::string all;
		for (const Picture& picture : out.pictures)
			all += picture.name + " ";
		return all;
	};
	EXPECT_EQ(names(shots), "rows sent ");
	for (size_t i = 0; i < 2; i++)
	{
		const std::string other = i ? "rows " : "sent ";
		std::vector<Snapshot> changed = shots;
		changed[i].pixels.back() ^= 1;
		EXPECT_EQ(names(changed), other);
		changed = shots;
		changed[i].palette[1] ^= 1;
		EXPECT_EQ(names(changed), other);
	}

	// The receiver can stop between two pictures.
	Collector one;
	one.limit = 1;
	EXPECT_EQ(PublishTextures(shots, one.Sink()), 0u);
	EXPECT_EQ(one.pictures.size(), 1u);
}

TEST(GamePanelArt, MemoryThatEndsTooSoonIsNotCaptured)
{
	const std::vector<u8> memory(0x800, 0xaa);
	const auto captured = [](u32 pixels, u32 palette, std::span<const u8> from) {
		std::vector<Snapshot> shots;
		shots.emplace_back(Texture{"rows", 16, 16, 8, Layout::Linear, pixels, palette}, TEXTURE_PART);
		EXPECT_FALSE(NeedsGraphicsMemory(shots));
		CaptureMain(shots, from);
		// A second step for the other memory does not bring it back.
		CaptureGraphics(shots, from);
		if (shots[0].captured)
		{
			EXPECT_EQ(shots[0].pixels, std::vector<u8>(256, 0xaa));
			EXPECT_EQ(shots[0].palette, std::vector<u8>(1024, 0xaa));
		}
		return shots[0].captured;
	};
	EXPECT_TRUE(captured(0x100, 0x400, memory));
	EXPECT_FALSE(captured(0x100, 0x400, std::span(memory).first(0x7ff)));
	EXPECT_FALSE(captured(0x100, 0x400, std::span(memory).first(0x80)));
	EXPECT_FALSE(captured(0x100, 0x400, {}));
	EXPECT_FALSE(captured(0x701, 0x400, memory));
	EXPECT_FALSE(captured(0xffffff80, 0x400, memory));
}

TEST(GamePanelArt, FollowsAPointerToATextureThatMoves)
{
	constexpr u32 pixel_pointer = 0x3000, palette_pointer = 0x4000;
	const std::vector<u8> pixels = LinearPixels(64, 64, 8), palette = LinearPalette(8);
	const auto published = [&](u32 pixels_at, u32 palette_at, u32 pixel_base, u32 palette_base) {
		std::vector<u8> memory(0x200000);
		std::copy(pixels.begin(), pixels.end(), memory.begin() + pixels_at);
		std::copy(palette.begin(), palette.end(), memory.begin() + palette_at);
		std::memcpy(&memory[pixel_pointer], &pixel_base, 4);
		std::memcpy(&memory[palette_pointer], &palette_base, 4);
		std::vector<Snapshot> shots;
		shots.emplace_back(Texture{"moves", 64, 64, 8, Layout::Linear, {pixel_pointer, 0x40}, {palette_pointer, 0x10},
							   Checksum(pixels), Checksum(palette)},
			TEXTURE_PART);
		CaptureMain(shots, memory);
		Collector out;
		const bool found = PublishTextures(shots, out.Sink()) == TEXTURE_PART;
		if (found)
			ExpectMadeUpPicture(out.pictures.at(0), 64, 64, 8);
		return found;
	};
	EXPECT_TRUE(published(0x150040, 0x160010, 0x150000, 0x160000));
	EXPECT_TRUE(published(0x1a8040, 0x120010, 0x1a8000, 0x120000));
	// Up to the last byte of memory.
	EXPECT_TRUE(published(0x1ff000, 0x160010, 0x1fefc0, 0x160000));

	EXPECT_FALSE(published(0x150040, 0x160010, 0, 0x160000)) << "not loaded yet";
	EXPECT_FALSE(published(0x150040, 0x160010, 0x150000, 0)) << "palette not loaded yet";
	EXPECT_FALSE(published(0x150040, 0x160010, 0x150004, 0x160000)) << "points at something else";
	EXPECT_FALSE(published(0x150040, 0x160010, 0x1ff000, 0x160000)) << "runs past the end";
	EXPECT_FALSE(published(0x150040, 0x160010, 0xfffffffc, 0x160000)) << "outside memory";
	EXPECT_FALSE(published(0x0f0040, 0x160010, 0x0f0000, 0x160000)) << "below the program";
	EXPECT_FALSE(published(0x150041, 0x160010, 0x150001, 0x160000)) << "not aligned";
}

namespace
{
	// A city's radar icon in memory: the game's table leads to the texture, that to the raster, and that to the rest.
	constexpr u32 SPRITE = 0x00100000, TEXTURE = 0x00101000, RASTER = 0x00102000, ICON = 0x00103000, COLOURS = 0x00104000;

	struct IconMemory
	{
		std::vector<u8> bytes = std::vector<u8>(0x2000000);

		void Put(u32 addr, u32 value) { std::memcpy(&bytes[addr], &value, 4); }

		void PutPicture(const std::vector<u8>& pixels, u32 pixels_at, const std::vector<u8>& palette, u32 palette_at)
		{
			std::copy(pixels.begin(), pixels.end(), bytes.begin() + pixels_at);
			std::copy(palette.begin(), palette.end(), bytes.begin() + palette_at);
		}

		void PutRaster(u32 width, u32 height, u32 depth)
		{
			Put(TEXTURE, RASTER);
			Put(RASTER + 4, ICON);
			Put(RASTER + 8, COLOURS);
			Put(RASTER + 12, width);
			Put(RASTER + 16, height);
			Put(RASTER + 20, depth);
		}

		/// The icons found, which must all be the made-up picture, by number.
		std::vector<int> Find(Game game, int depth) const
		{
			// The icons are the last part.
			const Parts part = std::bit_floor(AllParts(game));
			std::vector<Snapshot> shots = TexturesInMemory(game, part);
			EXPECT_FALSE(NeedsGraphicsMemory(shots));
			CaptureMain(shots, bytes);
			Collector out;
			const Parts published = PublishTextures(shots, out.Sink());
			EXPECT_EQ(published, out.pictures.empty() ? 0u : part);
			std::vector<int> found;
			for (const Picture& picture : out.pictures)
			{
				EXPECT_EQ(picture.name, "marks");
				ExpectMadeUpPicture(picture, ICON_SIZE, ICON_SIZE, depth);
				found.push_back(picture.tile);
			}
			return found;
		}
	};
} // namespace

TEST(GamePanelArt, FindsTheIconsOfACitysRadar)
{
	const auto mem = std::make_unique<GSLocalMemory>();
	const struct
	{
		Game game;
		u32 table;
		int count;
		bool direct, sent; // whether the table leads to the texture itself, and whether its pixels are arranged for a transfer
	} cities[] = {{Game::LibertyCity, 0x3fba20, 21, false, false}, {Game::ViceCity, 0x4422d0, 40, false, true},
		{Game::SanAndreas, 0x703a70, 64, true, true}, {Game::SanAndreas3, 0x7045f0, 64, true, true}};
	for (const auto& city : cities)
	{
		for (const int depth : {4, 8})
		{
			SCOPED_TRACE(testing::Message() << static_cast<int>(city.game) << " depth " << depth);
			IconMemory memory;
			memory.PutPicture(city.sent ? UploadPixels(*mem, 16, 16, depth) : LinearPixels(16, 16, depth), ICON, LinearPalette(depth), COLOURS);
			memory.PutRaster(16, 16, depth);
			memory.Put(SPRITE, TEXTURE);
			EXPECT_TRUE(memory.Find(city.game, depth).empty()) << "nothing in the table yet";
			for (const int number : {0, 7, city.count - 1, city.count})
				memory.Put(city.table + number * 4, city.direct ? TEXTURE : SPRITE);
			const std::vector<int> all = {0, 7, city.count - 1};
			EXPECT_EQ(memory.Find(city.game, depth), all);

			const auto none = [&](u32 addr, u32 value, const char* what) {
				IconMemory bad = memory;
				bad.Put(addr, value);
				EXPECT_TRUE(bad.Find(city.game, depth).empty()) << what;
			};
			for (const u32 wild : {0u, 4u, 0x00103002u, 0x01fffffcu, 0x02000000u, 0xfffffffcu})
			{
				IconMemory bad = memory;
				bad.Put(city.table + 7 * 4, wild);
				EXPECT_EQ(bad.Find(city.game, depth), (std::vector<int>{0, city.count - 1})) << "one wild pointer in the table";
				if (!city.direct)
					none(SPRITE, wild, "no texture");
				none(TEXTURE, wild, "no raster");
				none(RASTER + 4, wild, "no pixels");
				none(RASTER + 8, wild, "no palette");
			}
			none(RASTER + 12, 32, "too wide");
			none(RASTER + 16, 32, "too high");
			none(RASTER + 20, 32, "no palette of that kind");
		}
	}
}

TEST(GamePanelArt, FindsTheIconsOfLibertyStories)
{
	const auto mem = std::make_unique<GSLocalMemory>();
	for (const int depth : {4, 8})
	{
		for (const bool sent : {false, true})
		{
			SCOPED_TRACE(testing::Message() << "depth " << depth << (sent ? " sent" : ""));
			const std::vector<u8> pixels = sent ? UploadPixels(*mem, 16, 16, depth) : LinearPixels(16, 16, depth);
			if (pixels.size() != size_t(16 * 16 * depth / 8))
				continue; // it keeps no icon in this form, whose rows would be wider than the picture
			IconMemory memory;
			memory.PutPicture(pixels, ICON, LinearPalette(depth), ICON + static_cast<u32>(pixels.size()));
			memory.Put(0x388fc8 + 61 * 4, SPRITE);
			memory.Put(SPRITE, TEXTURE);
			memory.Put(TEXTURE, RASTER);
			memory.Put(RASTER, ICON);
			const u32 form = 4 | 4 << 6 | depth << 12 | (sent ? 1 << 24 : 0);
			memory.Put(RASTER + 4, form);
			EXPECT_EQ(memory.Find(Game::LibertyStories, depth), std::vector<int>{61});
			for (const u32 other : {form ^ 1, form ^ (1 << 6), form ^ (32 << 12), 0u, ~0u})
			{
				memory.Put(RASTER + 4, other);
				EXPECT_TRUE(memory.Find(Game::LibertyStories, depth).empty()) << other;
			}
			memory.Put(RASTER + 4, form);
			for (const u32 wild : {0u, 0x00103002u, 0x01fffffcu, 0x02000000u, 0xfffffffcu})
			{
				memory.Put(RASTER, wild);
				EXPECT_TRUE(memory.Find(Game::LibertyStories, depth).empty()) << wild;
			}
		}
	}
}

TEST(GamePanelArt, FollowsSeveralPointers)
{
	const std::vector<u8> pixels = LinearPixels(64, 64, 8), palette = LinearPalette(8);
	constexpr u32 sprite = 0x3000, texture = 0x120000, raster = 0x130010, data = 0x140000;
	std::vector<u8> memory(0x200000);
	const auto put = [&](u32 addr, u32 value) { std::memcpy(&memory[addr], &value, 4); };
	std::copy(pixels.begin(), pixels.end(), memory.begin() + data);
	std::copy(palette.begin(), palette.end(), memory.begin() + data + 0x1000);
	const auto captured = [&] {
		std::vector<Snapshot> shots;
		shots.emplace_back(Texture{"chain", 64, 64, 8, Layout::Linear, {sprite, 0, 3}, {sprite, 0x1000, 3}}, TEXTURE_PART);
		CaptureMain(shots, memory);
		return shots[0].captured && shots[0].pixels == pixels && shots[0].palette == palette;
	};
	EXPECT_FALSE(captured());
	put(sprite, texture);
	EXPECT_FALSE(captured());
	put(texture, raster);
	EXPECT_FALSE(captured());
	put(raster, data);
	EXPECT_TRUE(captured());
	put(texture, 0xfffffff0);
	EXPECT_FALSE(captured());
}

TEST(GamePanelArt, EveryGameHasASource)
{
	for (s32 id = static_cast<s32>(Game::LibertyCity); id <= static_cast<s32>(Game::GranTurismo4); id++)
	{
		SCOPED_TRACE(id);
		const Game game = static_cast<Game>(id);
		const Parts all = AllParts(game);
		EXPECT_NE(all, 0u);
		std::vector<Snapshot> shots = TexturesInMemory(game, all);
		Parts textures = 0;
		for (const Snapshot& shot : shots)
			textures |= shot.part;
		EXPECT_EQ(textures, all & ~DISC_PART);

		// Every fixed place lies inside the memory it is read from, and nothing is found in cleared memory.
		CaptureMain(shots, std::vector<u8>(32 * 1024 * 1024));
		CaptureGraphics(shots, std::vector<u8>(4 * 1024 * 1024));
		for (const Snapshot& shot : shots)
		{
			const Texture& t = shot.texture;
			EXPECT_EQ(shot.captured, !t.pixels.pointer && !t.palette.pointer && !t.find) << t.name;
		}
		Collector out;
		EXPECT_EQ(PublishTextures(shots, out.Sink()), 0u);
		EXPECT_TRUE(out.pictures.empty());
	}
	EXPECT_EQ(AllParts(Game::None), 0u);
	EXPECT_TRUE(TexturesInMemory(Game::None, ~0u).empty());
}

TEST(GamePanelArt, OnlyTheMissingPartsAreAskedForAgain)
{
	const Parts all = AllParts(Game::GodOfWar2);
	EXPECT_TRUE(all & DISC_PART);
	const std::vector<Snapshot> shots = TexturesInMemory(Game::GodOfWar2, all);
	ASSERT_EQ(shots.size(), 2u);
	const std::vector<Snapshot> rest = TexturesInMemory(Game::GodOfWar2, all & ~shots[0].part);
	ASSERT_EQ(rest.size(), 1u);
	EXPECT_STREQ(rest[0].texture.name, shots[1].texture.name);
	EXPECT_EQ(rest[0].part, shots[1].part);
	EXPECT_TRUE(TexturesInMemory(Game::GodOfWar2, 0).empty());

	// Asking costs a wait for the graphics thread, so it matters when nothing is in its memory.
	EXPECT_FALSE(NeedsGraphicsMemory(TexturesInMemory(Game::LibertyStories, AllParts(Game::LibertyStories))));
	EXPECT_FALSE(NeedsGraphicsMemory(TexturesInMemory(Game::SnakeEater, AllParts(Game::SnakeEater))));
	EXPECT_FALSE(NeedsGraphicsMemory({}));
	EXPECT_TRUE(NeedsGraphicsMemory(rest));
}

namespace
{
	/// Sets the last four bytes so that the whole has this CRC-32.
	void ForceChecksum(std::span<u8> data, u32 wanted)
	{
		std::array<u32, 256> table;
		for (u32 i = 0; i < 256; i++)
		{
			table[i] = i;
			for (int bit = 0; bit < 8; bit++)
				table[i] = (table[i] >> 1) ^ (table[i] & 1 ? 0xedb88320 : 0);
		}
		u32 state = ~wanted;
		for (int i = 0; i < 4; i++)
		{
			const u32 last = std::find_if(table.begin(), table.end(), [&](u32 t) { return t >> 24 == state >> 24; }) - table.begin();
			state = ((state ^ table[last]) << 8) | last;
		}
		const std::span<u8> body = data.first(data.size() - 4);
		state ^= ~Checksum(body);
		std::memcpy(&data[body.size()], &state, 4);
		ASSERT_EQ(Checksum(data), wanted);
	}

	/// A disc of a few files at their sectors.
	class Disc
	{
	public:
		std::vector<u8>& Add(u32 sector, size_t size) { return m_files[sector] = std::vector<u8>(size); }
		std::vector<u8>& At(u32 sector) { return m_files.at(sector); }

		SectorReader Reader()
		{
			return [this](u32 sector, std::span<u8> dest) {
				auto it = m_files.upper_bound(sector);
				if (it == m_files.begin())
					return false;
				--it;
				const size_t start = size_t(sector - it->first) * 2048;
				if (start + dest.size() > it->second.size())
					return false;
				std::copy_n(it->second.begin() + start, dest.size(), dest.begin());
				return true;
			};
		}

	private:
		std::map<u32, std::vector<u8>> m_files;
	};

	constexpr size_t RECORD = 10240;

	/// The colour that fills a made-up map square, and the palette entry that gives it.
	u32 TileColour(int id) { return 0xff000000 | (id << 16) | (id * 5 & 255); }

	/// One map square: the name at 72, indices that are all 0, and its colour as entry 0.
	void PutTile(std::span<u8> record, int id, u32 pixels)
	{
		std::snprintf(reinterpret_cast<char*>(&record[72]), 12, "radar%02d", id);
		const u8 colour[4] = {static_cast<u8>(id), 0, static_cast<u8>(id * 5), 128};
		std::memcpy(&record[pixels + 8272], colour, 4);
	}

	void ExpectStreets(const Collector& out, int tiles, int missing = -1)
	{
		std::map<int, int> seen;
		for (const Picture& picture : out.pictures)
		{
			if (picture.tile < 0)
				continue;
			EXPECT_EQ(picture.name, "map");
			seen[picture.tile]++;
			EXPECT_EQ(picture.pixels, std::vector<u32>(128 * 128, TileColour(picture.tile))) << picture.tile;
		}
		EXPECT_EQ(seen.size(), size_t(tiles) - (missing >= 0));
		EXPECT_FALSE(seen.contains(missing));
	}

	std::string SheetNames(const Collector& out)
	{
		std::string all;
		for (const Picture& picture : out.pictures)
		{
			if (picture.tile < 0)
				all += picture.name + " ";
		}
		return all;
	}

	constexpr u32 VICE_STREETS = 378560, VICE_STREETS_CRC = 0xa4037dbe;

	Disc ViceCityDisc()
	{
		Disc disc;
		std::vector<u8>& streets = disc.Add(VICE_STREETS, 64 * RECORD);
		for (int i = 0; i < 64; i++)
			PutTile(std::span(streets).subspan(i * RECORD, RECORD), 63 - i, 0x114);
		ForceChecksum(streets, VICE_STREETS_CRC);
		ForceChecksum(disc.Add(47160, 263096), 0xfd2342d9);
		ForceChecksum(disc.Add(47289, 104088), 0x04510d54);
		return disc;
	}

	Disc SanAndreasDisc()
	{
		constexpr u32 archive = 950925;
		Disc disc;
		std::vector<u8> tiles(144 * RECORD);
		for (int i = 0; i < 144; i++)
			PutTile(std::span(tiles).subspan(i * RECORD, RECORD), 143 - i, 143 - i >= 100 ? 0x118 : 0x114);
		ForceChecksum(tiles, 0xfe299e20);

		std::vector<u8>& directory = disc.Add(archive, 600000);
		const u32 entries = 146;
		std::memcpy(&directory[4], &entries, 4);
		const auto entry = [&](u32 index, u32 sector, u32 sectors, const char* name) {
			std::memcpy(&directory[8 + 32 * index], &sector, 4);
			std::memcpy(&directory[8 + 32 * index + 4], &sectors, 4);
			std::snprintf(reinterpret_cast<char*>(&directory[8 + 32 * index + 8]), 24, "%s", name);
		};
		// Two records that are not map squares, and the squares in another order than on the disc.
		entry(0, 500, 5, "player.txd");
		entry(1, 600, 3, "radar.txt");
		for (u32 i = 0; i < 144; i++)
		{
			const u32 sector = 1000 + 7 * i;
			entry(145 - i, sector, 5, "radar.txd");
			std::copy_n(tiles.begin() + i * RECORD, RECORD, disc.Add(archive + sector, RECORD).begin());
		}
		ForceChecksum(directory, 0x1ae2c377);
		ForceChecksum(disc.Add(24442, 263088), 0x9d23c942);
		ForceChecksum(disc.Add(24582, 56468), 0xd6ded5fb);
		return disc;
	}
} // namespace

TEST(GamePanelArt, ReadsAMapInRecordsAndTheLettering)
{
	Disc disc = ViceCityDisc();
	Collector out;
	ASSERT_TRUE(PublishDisc(Game::ViceCity, disc.Reader(), out.Sink()));
	ExpectStreets(out, 64);
	EXPECT_EQ(SheetNames(out), "font1 font2 radar_north radardisc ");
}

TEST(GamePanelArt, ReadsAMapScatteredInAnArchive)
{
	Disc disc = SanAndreasDisc();
	Collector out;
	ASSERT_TRUE(PublishDisc(Game::SanAndreas, disc.Reader(), out.Sink()));
	ExpectStreets(out, 144);
	EXPECT_EQ(SheetNames(out), "font1 font2 radar_north ");

	// The other revision keeps its directory two sectors on.
	Collector other;
	EXPECT_FALSE(PublishDisc(Game::SanAndreas3, disc.Reader(), other.Sink()));
	EXPECT_TRUE(other.pictures.empty());
}

TEST(GamePanelArt, ReadsAMapAmongOtherRecords)
{
	Disc disc;
	std::vector<u8>& streets = disc.Add(1238879, 0xa2000);
	// A blank record first, then the squares without number 4.
	size_t at = 2048;
	for (int id = 0; id < 64; id++)
	{
		if (id == 4)
			continue;
		const std::span<u8> record = std::span(streets).subspan(at, RECORD);
		std::memcpy(record.data(), "xet", 4);
		std::snprintf(reinterpret_cast<char*>(&record[0x2098]), 12, "radar%02d", id);
		const u8 colour[4] = {static_cast<u8>(id), 0, static_cast<u8>(id * 5), 128};
		std::memcpy(&record[64 + 8192], colour, 4);
		at += RECORD;
	}
	ForceChecksum(streets, 0x3065fb2a);
	Collector out;
	ASSERT_TRUE(PublishDisc(Game::LibertyStories, disc.Reader(), out.Sink()));
	ExpectStreets(out, 64, 4);
	EXPECT_EQ(SheetNames(out), "");
}

TEST(GamePanelArt, AChangedDiscGivesNothing)
{
	Disc disc = ViceCityDisc();
	disc.At(VICE_STREETS)[RECORD * 20 + 5000] ^= 1;
	Collector out;
	EXPECT_FALSE(PublishDisc(Game::ViceCity, disc.Reader(), out.Sink()));
	EXPECT_TRUE(out.pictures.empty());

	disc = SanAndreasDisc();
	disc.At(950925 + 1000 + 7 * 143)[4000] ^= 1;
	EXPECT_FALSE(PublishDisc(Game::SanAndreas, disc.Reader(), out.Sink()));
	EXPECT_TRUE(out.pictures.empty());
}

TEST(GamePanelArt, SectorsThatEndTooSoonGiveNothing)
{
	Disc disc = ViceCityDisc();
	disc.At(VICE_STREETS).resize(64 * RECORD - 2048);
	Collector out;
	EXPECT_FALSE(PublishDisc(Game::ViceCity, disc.Reader(), out.Sink()));
	EXPECT_TRUE(out.pictures.empty());

	disc = SanAndreasDisc();
	disc.At(950925 + 1000 + 7 * 30).resize(RECORD - 2048);
	EXPECT_FALSE(PublishDisc(Game::SanAndreas, disc.Reader(), out.Sink()));
	EXPECT_TRUE(out.pictures.empty());

	// The map is whole and a later file is not.
	disc = ViceCityDisc();
	disc.At(47289).resize(2048);
	EXPECT_FALSE(PublishDisc(Game::ViceCity, disc.Reader(), out.Sink()));
	EXPECT_EQ(SheetNames(out), "");
}

TEST(GamePanelArt, StopsWhenTheReceiverHasEnough)
{
	Disc disc = ViceCityDisc();
	Collector out;
	out.limit = 3;
	EXPECT_FALSE(PublishDisc(Game::ViceCity, disc.Reader(), out.Sink()));
	EXPECT_EQ(out.pictures.size(), 3u);
}

TEST(GamePanelArt, GamesWithoutADiscPartDoNotTouchTheDisc)
{
	const SectorReader read = [](u32, std::span<u8>) {
		ADD_FAILURE() << "disc read";
		return false;
	};
	Collector out;
	EXPECT_FALSE(PublishDisc(Game::None, read, out.Sink()));
	EXPECT_FALSE(PublishDisc(Game::Burnout3, read, out.Sink()));
}

TEST(GamePanelArt, ReadsTwoPicturesFromTheDiscForGodOfWar2)
{
	Disc disc;
	const std::vector<u8> pixels = LinearPixels(128, 64, 4), palette = LinearPalette(4);
	const auto add = [&](u32 sector, u32 pixels_at, u32 palette_at, u32 crc) {
		std::vector<u8>& file = disc.Add(sector, 0x1800);
		std::copy(pixels.begin(), pixels.end(), file.begin() + pixels_at);
		std::copy(palette.begin(), palette.end(), file.begin() + palette_at);
		ForceChecksum(file, crc);
	};
	add(967172, 424, 4584, 0x81fd1160);
	add(967019, 296, 4456, 0x6722d0a0);
	Collector out;
	ASSERT_TRUE(PublishDisc(Game::GodOfWar2, disc.Reader(), out.Sink()));
	ASSERT_EQ(out.pictures.size(), 2u);
	EXPECT_EQ(out.pictures[0].name, "stone");
	EXPECT_EQ(out.pictures[1].name, "frieze");
	for (const Picture& picture : out.pictures)
	{
		EXPECT_EQ(picture.tile, -1);
		ExpectMadeUpPicture(picture, 128, 64, 4);
	}

	disc.At(967019)[0] ^= 1;
	Collector changed;
	EXPECT_FALSE(PublishDisc(Game::GodOfWar2, disc.Reader(), changed.Sink()));
}

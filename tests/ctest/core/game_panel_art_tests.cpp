// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Decoding the second screen's pictures, on data made up here. The GS's local memory class arranges the textures, so the
// decoder's own address arithmetic is checked against the emulator's.

#include "GamePanels/GamePanelArt.h"
#include "GamePanelArtTestSupport.h"

#include <memory>

using namespace GamePanelTest;

namespace
{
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

TEST(GamePanelArt, DecodesPaletteInIndexOrderBeforeUpload)
{
	Collector out;
	std::vector<u8> palette(256 * 4);
	for (int i = 0; i < 256; i++)
	{
		const u32 colour = GsColour(i);
		std::memcpy(palette.data() + i * 4, &colour, 4);
	}
	const Texture texture{"calendar", 48, 20, 8, Layout::Indexed, 0, 0};
	ASSERT_TRUE(Decode(texture, LinearPixels(48, 20, 8), palette, out.Sink()));
	ASSERT_EQ(out.pictures.size(), 1u);
	ExpectMadeUpPicture(out.pictures[0], 48, 20, 8);
}

TEST(GamePanelArt, ReadsAPictureInSonysFormat)
{
	struct Head
	{
		u32 all, palette, pixels;
		u16 header, colours;
		u8 format, levels, palette_type, type;
		u16 width, height;
	};
	static_assert(sizeof(Head) == 24);
	// The heads of the file and of the picture are both longer in one of two ways of laying it out.
	for (const auto& [depth, line] : {std::pair<int, u32>{4, 0x10}, {8, 0x10}, {4, 0x80}, {8, 0x80}})
	{
		const std::vector<u8> pixels = LinearPixels(48, 20, depth), palette = LinearPalette(depth);
		const u32 header = line == 0x10 ? 0x30 : line;
		std::vector<u8> file(line + header);
		std::memcpy(file.data(), "TIM2\x04", 5);
		file[5] = line == 0x80;
		const Head head = {0, u32(palette.size()), u32(pixels.size()), u16(header), u16(1 << depth), 0, 1, 3, u8(depth == 8 ? 5 : 4), 48, 20};
		std::memcpy(&file[line], &head, sizeof(head));
		file.insert(file.end(), pixels.begin(), pixels.end());
		file.insert(file.end(), palette.begin(), palette.end());

		Collector out;
		ASSERT_TRUE(PublishTim2(file, "made up", out.Sink()));
		ASSERT_EQ(out.pictures.size(), 1u);
		EXPECT_EQ(out.pictures[0].name, "made up");
		ExpectMadeUpPicture(out.pictures[0], 48, 20, depth);

		// Whatever is wrong with it, or how short it is, there is no picture.
		for (const size_t size : {size_t(0), size_t(4), size_t(0x11), size_t(line + 0x2f), size_t(line + header), file.size() - palette.size() - 1, file.size() - 1})
			EXPECT_FALSE(PublishTim2(std::vector<u8>(file.begin(), file.begin() + size), "short", out.Sink())) << size;
		const auto with = [&](u32 at, auto value) {
			std::vector<u8> other = file;
			std::memcpy(&other[at], &value, sizeof(value));
			return PublishTim2(other, "wrong", out.Sink());
		};
		EXPECT_FALSE(with(0, u32(0)));
		EXPECT_FALSE(with(line + 8, 0xffffffffu));
		EXPECT_FALSE(with(line + 12, u16(0xffff)));
		EXPECT_FALSE(with(line + 20, u16(1025)));
		EXPECT_FALSE(with(line + 22, u16(1025)));
		EXPECT_FALSE(with(line + 20, 0xffffffffu));
		EXPECT_EQ(out.pictures.size(), 1u);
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

TEST(GamePanelArt, DecodesFourBitsSentAsA32BitPicture)
{
	const auto mem = std::make_unique<GSLocalMemory>();
	for (const auto& [width, height] : {std::pair(64, 64), std::pair(128, 128), std::pair(256, 128), std::pair(512, 512)})
	{
		SCOPED_TRACE(testing::Message() << width << "x" << height);
		for (int y = 0; y < height; y++)
		{
			for (int x = 0; x < width; x++)
				mem->WritePixel4(x, y, IndexAt(x, y, 4), 0, width / 64);
		}
		std::vector<u8> pixels;
		for (int i = 0; i < width * height / 8; i++)
		{
			const u32 value = mem->ReadPixel32(i % (width / 2), i / (width / 2), 0, std::max(1, width / 128));
			const u8* p = reinterpret_cast<const u8*>(&value);
			pixels.insert(pixels.end(), p, p + 4);
		}
		Collector out;
		ASSERT_TRUE(Decode({"wide", width, height, 4, Layout::Upload32, 0, 0}, pixels, LinearPalette(4), out.Sink()));
		ExpectMadeUpPicture(out.pictures[0], width, height, 4);
	}
}

TEST(GamePanelArt, DecodesPagesOfFourBitsThatAreCutOff)
{
	const auto mem = std::make_unique<GSLocalMemory>();
	for (const auto& [width, height] : {std::pair(128, 64), std::pair(256, 64), std::pair(384, 64), std::pair(128, 32)})
	{
		SCOPED_TRACE(testing::Message() << width << "x" << height);
		for (int y = 0; y < height; y++)
		{
			for (int x = 0; x < width; x++)
				mem->WritePixel4(x, y, IndexAt(x, y, 4), 0, width / 64);
		}
		// The left part of each page, one page under the other.
		std::vector<u8> pixels;
		for (int i = 0; i < width * height / 8; i++)
		{
			const u32 value = mem->ReadPixel32(i % (height / 2), i / (height / 2), 0, 1);
			const u8* p = reinterpret_cast<const u8*>(&value);
			pixels.insert(pixels.end(), p, p + 4);
		}
		Collector out;
		ASSERT_TRUE(Decode({"cut", width, height, 4, Layout::Upload32, 0, 0}, pixels, LinearPalette(4), out.Sink()));
		ExpectMadeUpPicture(out.pictures[0], width, height, 4);
	}

	// Pages can only be cut between two rows of blocks. Otherwise pixels are in blocks that were not sent.
	for (const int height : {8, 40, 72})
	{
		Collector out;
		EXPECT_FALSE(Decode({"odd", 128, height, 4, Layout::Upload32, 0, 0}, std::vector<u8>(128 * height / 2), LinearPalette(4), out.Sink())) << height;
		EXPECT_TRUE(out.pictures.empty());
	}
}

TEST(GamePanelArt, ASizeThatDoesNotFitItsTransferIsRefused)
{
	// The size can come out of a damaged file. Some of a picture's pixels are then in none of the pixels that were sent.
	const auto decode = [](int width, int height, int depth, Layout layout) {
		const Snapshot shot(Texture{"odd", width, height, depth, layout, 0, 0}, TEXTURE_PART);
		return Decode(shot.texture, shot.pixels, shot.palette, Collector().Sink());
	};
	for (const auto& [width, height] : {std::pair(17, 4), {193, 64}, {252, 65}, {1, 1}, {130, 70}})
		EXPECT_FALSE(decode(width, height, 8, Layout::Upload)) << width << "x" << height;
	for (const Layout layout : {Layout::Linear, Layout::Upload, Layout::Pages, Layout::Sheet, Layout::Local, Layout::High, Layout::Upload32})
	{
		for (const int depth : {4, 8})
		{
			for (int width = 1; width <= 270; width += width < 20 ? 1 : 25)
			{
				for (int height = 1; height <= 140; height += height < 20 ? 1 : 25)
					decode(width, height, depth, layout); // whatever it says, it stays in its memory
			}
		}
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
		std::vector<u8> pixels;
		for (int i = 0; i < width * height * depth / 32; i++)
		{
			const u32 value = mem->ReadPixel32(i % 64, i / 64, 0, 1);
			const u8* p = reinterpret_cast<const u8*>(&value);
			pixels.insert(pixels.end(), p, p + 4);
		}
		for (const Layout layout : {Layout::Pages, Layout::Sheet})
		{
			const Snapshot shot(Texture{"pages", width, height, depth, layout, 0, 0}, TEXTURE_PART);
			std::vector<u8> palette = LinearPalette(depth);
			if (layout == Layout::Pages)
			{
				// The palette's rows are 64 colours apart.
				palette.assign(shot.palette.size(), 0);
				for (int i = 0; i < 1 << depth; i++)
				{
					const u32 colour = GsColour(i);
					std::memcpy(&palette[4 * (PaletteY(i, depth) * 64 + PaletteX(i, depth))], &colour, 4);
				}
			}
			ASSERT_EQ(pixels.size(), shot.pixels.size());
			ASSERT_EQ(palette.size(), shot.palette.size());
			EXPECT_FALSE(NeedsGraphicsMemory({shot}));
			Collector out;
			ASSERT_TRUE(Decode(shot.texture, pixels, palette, out.Sink()));
			ExpectMadeUpPicture(out.pictures[0], width, height, depth);
		}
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

TEST(GamePanelArt, DecodesTheLowerHalfOfThatByteWithAPaletteFromGsMemory)
{
	const auto mem = std::make_unique<GSLocalMemory>();
	std::memset(mem->vm8(), 0x5a, 4 * 1024 * 1024);
	PutPalette(*mem, 4);
	for (int y = 0; y < 64; y++)
	{
		for (int x = 0; x < 200; x++)
			mem->WritePixel4HL(x, y, IndexAt(x, y, 4), PIXEL_BLOCK, 4);
	}
	std::vector<Snapshot> shots;
	shots.emplace_back(Texture{"half", 200, 64, 4, Layout::HighHalf, PIXEL_BLOCK * 256, PALETTE_BLOCK * 256, 0, 0, 256}, TEXTURE_PART);
	EXPECT_TRUE(NeedsGraphicsMemory(shots));
	CaptureMain(shots, {});
	CaptureGraphics(shots, GsBytes(*mem));
	ASSERT_TRUE(shots[0].captured);
	std::vector<u8> plane;
	for (size_t i = 3; i < shots[0].pixels.size(); i += 4)
		plane.push_back(shots[0].pixels[i] & 15);
	shots[0].texture.pixel_crc = Checksum(plane);
	shots[0].texture.palette_crc = Checksum(shots[0].palette);
	Collector out;
	EXPECT_EQ(PublishTextures(shots, out.Sink()), TEXTURE_PART);
	ASSERT_EQ(out.pictures.size(), 1u);
	ExpectMadeUpPicture(out.pictures[0], 200, 64, 4);

	// The upper half has another picture.
	shots[0].pixels[3] ^= 0xf0;
	EXPECT_EQ(PublishTextures(shots, Collector().Sink()), TEXTURE_PART);
	shots[0].pixels[3] ^= 1;
	EXPECT_EQ(PublishTextures(shots, Collector().Sink()), 0u);
}

TEST(GamePanelArt, DecodesTheUpperHalfOfThatByteWithAPaletteFromMainMemory)
{
	const auto mem = std::make_unique<GSLocalMemory>();
	std::memset(mem->vm8(), 0x5a, 4 * 1024 * 1024);
	for (int y = 0; y < 64; y++)
	{
		for (int x = 0; x < 200; x++)
			mem->WritePixel4HH(x, y, IndexAt(x, y, 4), PIXEL_BLOCK, 4);
	}
	std::vector<u8> main(0x1000);
	const std::vector<u8> palette = LinearPalette(4);
	std::copy(palette.begin(), palette.end(), main.begin() + 0x800);
	std::vector<Snapshot> shots;
	shots.emplace_back(Texture{"top", 200, 64, 4, Layout::HighTop, PIXEL_BLOCK * 256, 0x800, 0, Checksum(palette), 256}, TEXTURE_PART);
	EXPECT_TRUE(NeedsGraphicsMemory(shots));
	CaptureMain(shots, main);
	CaptureGraphics(shots, GsBytes(*mem));
	ASSERT_TRUE(shots[0].captured);
	std::vector<u8> plane;
	for (size_t i = 3; i < shots[0].pixels.size(); i += 4)
		plane.push_back(shots[0].pixels[i] & 0xf0);
	shots[0].texture.pixel_crc = Checksum(plane);
	Collector out;
	EXPECT_EQ(PublishTextures(shots, out.Sink()), TEXTURE_PART);
	ASSERT_EQ(out.pictures.size(), 1u);
	ExpectMadeUpPicture(out.pictures[0], 200, 64, 4);

	// The lower half has another picture.
	shots[0].pixels[3] ^= 0xf;
	EXPECT_EQ(PublishTextures(shots, Collector().Sink()), TEXTURE_PART);
	shots[0].pixels[3] ^= 0x10;
	EXPECT_EQ(PublishTextures(shots, Collector().Sink()), 0u);
}

TEST(GamePanelArt, DecodesTheUpperHalfOfThatByteWithAPaletteFromThere)
{
	const auto mem = std::make_unique<GSLocalMemory>();
	std::memset(mem->vm8(), 0x5a, 4 * 1024 * 1024);
	PutPalette(*mem, 4);
	for (int y = 0; y < 64; y++)
	{
		for (int x = 0; x < 200; x++)
			mem->WritePixel4HH(x, y, IndexAt(x, y, 4), PIXEL_BLOCK, 4);
	}
	std::vector<Snapshot> shots;
	shots.emplace_back(Texture{"top", 200, 64, 4, Layout::HighTopLocal, PIXEL_BLOCK * 256, PALETTE_BLOCK * 256, 0, 0, 256}, TEXTURE_PART);
	EXPECT_TRUE(NeedsGraphicsMemory(shots));
	CaptureMain(shots, {});
	CaptureGraphics(shots, GsBytes(*mem));
	ASSERT_TRUE(shots[0].captured);
	std::vector<u8> plane;
	for (size_t i = 3; i < shots[0].pixels.size(); i += 4)
		plane.push_back(shots[0].pixels[i] & 0xf0);
	shots[0].texture.pixel_crc = Checksum(plane);
	shots[0].texture.palette_crc = Checksum(shots[0].palette);
	Collector out;
	EXPECT_EQ(PublishTextures(shots, out.Sink()), TEXTURE_PART);
	ASSERT_EQ(out.pictures.size(), 1u);
	ExpectMadeUpPicture(out.pictures[0], 200, 64, 4);

	// The lower half has another picture.
	shots[0].pixels[3] ^= 0x0f;
	EXPECT_EQ(PublishTextures(shots, Collector().Sink()), TEXTURE_PART);
	shots[0].pixels[3] ^= 0x10;
	EXPECT_EQ(PublishTextures(shots, Collector().Sink()), 0u);
}

TEST(GamePanelArt, ShortDataIsNotDecoded)
{
	for (const Layout layout : {Layout::Linear, Layout::Upload, Layout::Upload32, Layout::Pages, Layout::Sheet, Layout::Local, Layout::High})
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

TEST(GamePanelArt, APictureCanBeDrawnFromWhatTheGameKnows)
{
	// Two squares of one pixel, from the two bytes after a mark that says they are there.
	static constexpr Drawing drawing = {
		[](std::span<const u8> memory, std::vector<u8>& data) {
			if (memory.size() < 3 || memory[0] != 0xaa)
				return false;
			data.assign(memory.begin() + 1, memory.begin() + 3);
			return true;
		},
		[](std::span<const u8> data, const Publish& publish) {
			return data[0] && publish("drawn", 1, 1, 0, {0xff000000u | data[0]}) && publish("drawn", 1, 1, 1, {0xff000000u | data[1]});
		},
	};
	Texture texture{"drawn", 0, 0, 4, Layout::Linear, 0, 0};
	texture.drawing = &drawing;
	std::vector<Snapshot> shots(1, Snapshot(texture, TEXTURE_PART));
	EXPECT_FALSE(NeedsGraphicsMemory(shots));

	CaptureMain(shots, std::vector<u8>{0, 5, 6});
	Collector none;
	EXPECT_EQ(PublishTextures(shots, none.Sink()), 0u);
	EXPECT_TRUE(none.pictures.empty());

	CaptureMain(shots, std::vector<u8>{0xaa, 5, 6});
	Collector both;
	EXPECT_EQ(PublishTextures(shots, both.Sink()), TEXTURE_PART);
	ASSERT_EQ(both.pictures.size(), 2u);
	EXPECT_EQ(both.pictures[1].tile, 1);
	EXPECT_EQ(both.pictures[1].pixels, std::vector<u32>{0xff000006});

	// Stopped after the first square, it is still missing.
	Collector one;
	one.limit = 1;
	EXPECT_EQ(PublishTextures(shots, one.Sink()), 0u);
	EXPECT_EQ(one.pictures.size(), 1u);

	// One that does not hold together does not keep the next one out.
	shots.push_back(shots[0]);
	shots[1].part = TEXTURE_PART << 1;
	shots[0].pixels[0] = 0;
	EXPECT_EQ(PublishTextures(shots, Collector().Sink()), TEXTURE_PART << 1);
}

TEST(GamePanelArt, EveryGameHasASource)
{
	for (s32 id = 1; id <= static_cast<s32>(Game::GranTurismo4) || AllParts(static_cast<Game>(id)); id++)
	{
		SCOPED_TRACE(id);
		const Game game = static_cast<Game>(id);
		const Parts all = AllParts(game);
		EXPECT_NE(all, 0u);
		std::vector<Snapshot> shots = TexturesInMemory(game, all);
		Parts textures = 0;
		for (const Snapshot& shot : shots)
			textures |= shot.part;
		EXPECT_EQ(textures, all & ~(DISC_PART | LASTING_PART));

		// Every fixed place lies inside the memory it is read from, and nothing is found in cleared memory.
		CaptureMain(shots, std::vector<u8>(32 * 1024 * 1024));
		CaptureGraphics(shots, std::vector<u8>(4 * 1024 * 1024));
		for (const Snapshot& shot : shots)
		{
			const Texture& t = shot.texture;
			EXPECT_EQ(shot.captured, !t.pixels.pointer && !t.palette.pointer && !t.find && !t.drawing) << t.name;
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

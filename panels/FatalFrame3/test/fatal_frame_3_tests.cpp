// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Fatal Frame III's panel: its reader, what it takes off the game's screen, and the map, letters and pictures it makes from the disc.

#include "panels/FatalFrame3/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <array>
#include <map>
#include <random>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::FatalFrame3;

	// ---- The game ----

	constexpr u32 PEOPLE = 0x32cf20, PERSON_SIZE = 0x350, CAMERA_AT = 0x3e5244, PLACE = 0x3eec30, COUNTS = 0x326cb0, STATES = 0x390ca4, LAMP = 0x0041aac0;
	constexpr u32 ROOM_TABLE = 0x01380000, DOOR_TABLE = 0x01390000;
	constexpr u32 RoomRow(u32 i) { return ROOM_TABLE + 32 + i * 12; }
	constexpr u32 DoorRow(u32 i) { return DOOR_TABLE + 32 + i * 64; }
	s32 Bits(const Frame& f, u32 at, u32 number, u32 size) { return f[Points + at + number / (32 / size)] >> number % (32 / size) * size & ((1 << size) - 1); }

	/// Somebody in the seventh room of the table, on the upper floor, with the camera and all that can be done with it.
	GuestMemory Walking(u32 who = 0)
	{
		GuestMemory mem;
		mem.Put<u32>(0x325260, 0x40000);
		mem.Put<u8>(0x325270, who);
		const u32 player = PEOPLE + who * PERSON_SIZE;
		mem.Put(0x32529c, player);
		mem.Put(player + 0x10, 400.0f);
		mem.Put(player + 0x18, -1000.0f);
		mem.Put(player + 0x54, 1.5707964f);
		mem.Put<s32>(player + 0xf8, 5000);
		mem.Put<s32>(player + 0x100, 9500);
		mem.Put(0x36e640, ROOM_TABLE);
		mem.Put<u32>(ROOM_TABLE + 8, 125);
		mem.Put<u32>(ROOM_TABLE + 12, 12);
		mem.Put<u32>(PLACE + 4, 3);
		mem.Put(PLACE + 8, RoomRow(6));
		mem.Put<u16>(RoomRow(6), 205);
		mem.Put<u8>(RoomRow(6) + 5, 6);
		mem.Put(0x36b28c, DOOR_TABLE);
		mem.Put<u32>(DOOR_TABLE + 8, 161);
		mem.Put<u32>(DOOR_TABLE + 12, 64);
		for (u32 i = 0; i < 161; i++)
			mem.Put<s16>(DoorRow(i) + 14, i < 100 ? i : 300 + i % 12);
		for (u32 i = 0; i < 3; i++)
			mem.Put(CAMERA_AT + i * 22 + 14, std::array<s8, 3>{-1, -1, -1});
		mem.Put<s16>(COUNTS + (who * TORMENTED_THINGS + 8) * 2, 1);
		mem.Put<u32>(0x370e68, 0x00010001);
		return mem;
	}

	// ---- The disc ----

	constexpr u32 ARCHIVE = 300390;
	constexpr u32 MAPS = ARCHIVE + 0xe6ca8, ROOMS = ARCHIVE + 0x34d, ORIGINS = ARCHIVE + 0x34e, THINGS = ARCHIVE + 0xe03a0, STATUS = ARCHIVE + 0xe789e;
	constexpr u32 MENU = ARCHIVE + 0xe788a, WALL = ARCHIVE + 0xe79fe, PAPER = ARCHIVE + 0xe6c94, DISPLAY = ARCHIVE + 0x1ce, LETTERS = ARCHIVE + 0x127, TEXTS = ARCHIVE + 0x28b;
	struct Expected
	{
		size_t size;
		u32 checksum;
	};
	const std::map<u32, Expected> EXPECTED = {{MAPS, {262272, 0x0ff04a73}}, {ROOMS, {1532, 0x5eb61b26}}, {ORIGINS, {592, 0x91702a76}},
		{THINGS, {2732688, 0xa776334a}}, {STATUS, {42384, 0x68421542}}, {MENU, {40928, 0x383f847e}}, {WALL, {150704, 0x0e168375}}, {PAPER, {34064, 0xbeae6fc8}}, {DISPLAY, {298192, 0x23ff3990}},
		{LETTERS, {232192, 0x93f24c1c}}, {TEXTS, {344414, 0xbe811b14}}};
	using Files = std::map<u32, std::vector<u8>>;

	/// Where the list and the pictures of each part of a floor are in the file of the maps.
	struct SheetAt
	{
		u32 floor, part, list, pictures;
	};
	constexpr SheetAt SHEETS[] = {{0, 1, 0, 2048}, {0, 4, 8192, 10240}, {1, 1, 22528, 24576}, {1, 2, 30720, 32768}, {1, 3, 40960, 43008}, {1, 4, 51200, 53248},
		{2, 0, 65536, 67584}, {2, 1, 79872, 83968}, {2, 2, 98304, 102400}, {2, 3, 112640, 116736}, {2, 4, 129024, 131072}, {3, 0, 141312, 143360},
		{3, 1, 153600, 155648}, {3, 2, 165888, 167936}, {3, 3, 176128, 178176}, {3, 4, 184320, 186368}, {4, 0, 194560, 196608}, {4, 1, 204800, 206848},
		{4, 2, 215040, 217088}, {4, 4, 223232, 225280}, {5, 0, 233472, 235520}, {6, 0, 243712, 245760}, {7, 0, 253952, 256000}};

	/// The sectors of the first pictures of things, of the last one, and of two that have the same.
	constexpr std::pair<u32, u32> SOME_THINGS[] = {{0, 261}, {1, 281}, {8, 0}, {9, 0}, {68, 1303}};
	constexpr u16 THING_SECTORS[] = {261, 281, 301, 320, 339, 359, 377, 395, 0, 1088, 412, 524, 22, 39, 57, 244, 204, 114, 188, 229, 447, 626, 731, 745, 760,
		845, 868, 1327, 1108, 1150, 1134, 910, 925, 940, 955, 997, 1019, 1036, 1054, 1069, 429, 563, 608, 487, 783, 810, 643, 659, 675, 691, 505, 581, 891, 978,
		1168, 1187, 1279, 464, 1207, 1231, 1255, 1303};

	template <typename T>
	void PutAt(std::vector<u8>& to, size_t at, T value)
	{
		if (to.size() < at + sizeof(value))
			to.resize(at + sizeof(value));
		std::memcpy(&to[at], &value, sizeof(value));
	}
	void PutText(std::vector<u8>& to, size_t at, std::string_view text)
	{
		for (size_t i = 0; i <= text.size(); i++)
			PutAt<u8>(to, at + i, i < text.size() ? text[i] : 0);
	}
	void PutFile(std::vector<u8>& to, size_t at, const std::vector<u8>& file)
	{
		if (to.size() < at + file.size())
			to.resize(at + file.size());
		std::ranges::copy(file, to.begin() + at);
	}

	/// Packs a file as the game's are: blocks with bytes and with copies of what came before. Every other block stays as it is.
	std::vector<u8> Packed(const std::vector<u8>& file, u32 block = 0x8000, bool stored = false)
	{
		const u32 blocks = static_cast<u32>((file.size() + block - 1) / block), table = 0x20;
		size_t at = (table + blocks * 4 + 15) & ~15;
		std::vector<u8> packed(at);
		PutAt<u32>(packed, 0, static_cast<u32>(file.size()));
		PutText(packed, 4, "LESS");
		PutAt(packed, 8, block);
		PutAt(packed, 12, blocks);
		PutAt(packed, 16, static_cast<u32>(at));
		PutAt(packed, 20, table);
		for (u32 b = 0; b < blocks; b++)
		{
			const std::span<const u8> from = std::span(file).subspan(size_t(b) * block, std::min<size_t>(block, file.size() - size_t(b) * block));
			std::vector<u8> to;
			const bool as_it_is = stored && b % 2;
			if (as_it_is)
				to.assign(from.begin(), from.end());
			size_t flags = 0;
			for (size_t i = 0, bit = 8; i < from.size() && !as_it_is; bit++)
			{
				if (bit == 8)
				{
					flags = to.size();
					to.push_back(0);
					bit = 0;
				}
				// Only what is one byte, four or a row of 256 before.
				size_t best = 0, length = 0;
				for (const size_t back : {1, 4, 256})
				{
					size_t same = 0;
					while (same < 18 && i + same < from.size() && from[i + same] == (i + same >= back ? from[i + same - back] : 0))
						same++;
					if (same > length)
						best = back, length = same;
				}
				if (length < 3)
				{
					to[flags] |= 1 << bit;
					to.push_back(from[i++]);
					continue;
				}
				const u32 start = (0xfee + i - best) & 0xfff;
				to.push_back(start & 0xff);
				to.push_back((start >> 4 & 0xf0) | (length - 3));
				i += length;
			}
			PutAt<u16>(packed, table + b * 4, as_it_is ? 0 : 1);
			PutAt<u16>(packed, table + b * 4 + 2, static_cast<u16>(to.size()));
			PutFile(packed, at, to);
			at = (at + to.size() + 15) & ~15;
			packed.resize(at);
		}
		return packed;
	}

	/// A TIM2 file with one picture. Its palette has GsColour, and 0 for the first colour.
	std::vector<u8> Tim2(int width, int height, int depth, int (*index)(int x, int y))
	{
		std::vector<u8> file(0x40);
		PutText(file, 0, "TIM2");
		file[4] = 4;
		file[5] = 0;
		const u32 pixels = width * height * depth / 8, colours = 4 << depth;
		PutAt<u32>(file, 0x10, 0x30 + pixels + colours);
		PutAt<u32>(file, 0x14, colours);
		PutAt<u32>(file, 0x18, pixels);
		PutAt<u16>(file, 0x1c, 0x30);
		PutAt<u16>(file, 0x1e, 1 << depth);
		file[0x23] = depth == 4 ? 4 : 5;
		PutAt<u16>(file, 0x24, width);
		PutAt<u16>(file, 0x26, height);
		file.resize(0x40 + pixels + colours);
		for (int y = 0; y < height; y++)
		{
			for (int x = 0; x < width; x++)
			{
				const int p = y * width + x;
				if (depth == 4)
					file[0x40 + p / 2] |= (index(x, y) & 15) << 4 * (p & 1);
				else
					file[0x40 + p] = index(x, y);
			}
		}
		for (int i = 1; i < 1 << depth; i++)
			PutAt(file, 0x40 + pixels + 4 * (PaletteY(i, depth) * (depth == 4 ? 8 : 16) + PaletteX(i, depth)), GsColour(i) | 0x80000000);
		return file;
	}

	/// A file with several, each with a name.
	std::vector<u8> Sheet(const std::vector<std::pair<std::string, std::vector<u8>>>& files)
	{
		const u32 base = 16 + static_cast<u32>(files.size()) * 32;
		std::vector<u8> sheet(base);
		PutText(sheet, 0, "phf");
		PutAt(sheet, 8, static_cast<u32>(files.size()));
		PutAt(sheet, 12, base);
		for (size_t i = 0; i < files.size(); i++)
		{
			PutText(sheet, 16 + i * 32, files[i].first);
			PutAt(sheet, 16 + i * 32 + 24, static_cast<u32>(sheet.size() - base));
			PutAt(sheet, 16 + i * 32 + 28, static_cast<u32>(files[i].second.size()));
			PutFile(sheet, sheet.size(), files[i].second);
		}
		return sheet;
	}

	/// Something that a list puts on the map.
	struct Put
	{
		std::string name;
		std::array<s32, 4> part;
		s32 x, y, number = 0, scale = 1024, turned = 0, solid = 128;
	};
	std::vector<u8> List(const std::vector<Put>& all)
	{
		std::vector<s32> words = {0, 2, 0, 1000};
		std::vector<std::string> names = {"maps"};
		for (size_t i = 0; i < all.size(); i++)
		{
			const auto& [left, top, width, height] = all[i].part;
			words.insert(words.end(), {4, 11, 1000 + static_cast<s32>(i), 1000, left, top, width, height, 100, static_cast<s32>(names.size() * 16), 0, 0, -1});
			names.push_back(all[i].name);
		}
		words.insert(words.end(), {2, 0, 5, 1, 30, 16, 1, 5, 0, 0}); // the last five only look like the first part
		for (size_t i = 0; i < all.size(); i++)
		{
			const Put& put = all[i];
			words.insert(words.end(), {16, 1, 1000 + static_cast<s32>(i), 9, 4, put.x, put.y, put.number, 2049, 10, 4, put.scale, put.scale, 0, 2049, 11, 3, put.solid, 0, 2049});
			if (put.turned)
				words.insert(words.end(), {12, 3, put.turned, 0, 2049});
		}
		words.insert(words.end(), {2, 0});
		std::vector<u8> list(16);
		PutText(list, 0, "b2d");
		PutAt<u32>(list, 4, 16);
		for (const s32 word : words)
			PutAt(list, list.size(), word);
		const u32 at = static_cast<u32>(list.size());
		PutAt(list, 8, at);
		for (size_t i = 0; i < names.size(); i++)
			PutText(list, at + i * 16, names[i]);
		list.resize(at + names.size() * 16);
		return list;
	}

	/// In the made-up table the rooms of area 205 come first, by their number, and each sheet has two of them.
	int MapPixel(int x, int y) { return x < 4 ? 0 : (x + y) % 3; }
	std::vector<Put> OnSheet(int sheet)
	{
		const std::string first = "R Rs205_r" + std::to_string(sheet * 2) + "_c", second = "R Rs205_r" + std::to_string(sheet * 2 + 1);
		return {{first, {8, 0, 16, 16}, 100, 50}, {second, {24, 0, 8, 16}, 116, 50}, {"R door", {0, 0, 24, 16}, 114, 60, 7 + sheet, 256, sheet % 2 ? 90 : 0}};
	}
	std::vector<u8> MapsFile()
	{
		std::vector<u8> file(EXPECTED.at(MAPS).size);
		const std::vector<u8> maps = Tim2(32, 16, 4, MapPixel), icons = Tim2(16, 16, 8, [](int x, int y) { return y * 16 + x; });
		for (size_t i = 0; i < std::size(SHEETS); i++)
		{
			PutFile(file, SHEETS[i].list, Packed(List(OnSheet(static_cast<int>(i))), 0x100, true));
			PutFile(file, SHEETS[i].pictures, i ? Sheet({{"maps.tm2", maps}}) : Sheet({{"other.tm2", icons}, {"maps.tm2", maps}, {"mapicon.tm2", icons}}));
		}
		return file;
	}
	std::vector<u8> RoomsFile()
	{
		std::vector<u8> file(EXPECTED.at(ROOMS).size);
		for (u32 i = 0; i < 125; i++)
		{
			PutAt<u16>(file, 32 + i * 12, 205);
			PutAt<u8>(file, 32 + i * 12 + 2, i);
			PutAt<u16>(file, 32 + i * 12 + 6, i < 5 ? 30 + i : 0);
		}
		return file;
	}
	std::vector<u8> OriginsFile()
	{
		std::vector<u8> file(EXPECTED.at(ORIGINS).size);
		for (size_t i = 0; i < std::size(SHEETS); i++)
		{
			// Not in the order of the sheets.
			const size_t row = 32 + (27 - i) * 20;
			PutAt<u16>(file, row, SHEETS[i].floor);
			PutAt<u16>(file, row + 2, SHEETS[i].part);
			PutAt(file, row + 4, -100.f * i);
			PutAt(file, row + 8, 10.f * i);
		}
		return file;
	}

	/// Each picture is in one colour, that of its place among the sectors.
	std::vector<u8> ThingsFile()
	{
		std::vector<u8> file(EXPECTED.at(THINGS).size);
		for (size_t i = 0; i < std::size(THING_SECTORS); i++)
		{
			std::vector<u8> picture = Tim2(256, 256, 8, [](int, int) { return 0; });
			std::fill(picture.begin() + 0x40, picture.begin() + 0x40 + 65536, static_cast<u8>(i + 1));
			PutFile(file, THING_SECTORS[i] * 2048, Packed(picture));
		}
		return file;
	}

	/// The letters are white blocks, wider for each one.
	int LetterWidth(int letter) { return 4 + letter % 20; }
	std::vector<u8> LettersFile()
	{
		const std::vector<u8> picture = Tim2(512, 256, 4, [](int x, int y) { return x < 504 && x % 24 < LetterWidth(y / 24 * 21 + x / 24) ? 15 : 0; });
		std::vector<u8> file(0x20);
		PutAt<u32>(file, 8, 1);
		PutAt<u32>(file, 16, 0x20);
		PutFile(file, 0x20, picture);
		return Packed(file);
	}
	std::vector<u8> TextsFile()
	{
		std::vector<u8> file(EXPECTED.at(TEXTS).size);
		size_t at = 0x8000;
		for (const u32 list : {0u, 86u, 122u})
		{
			const u32 table = 0x1000 + list * 0x20;
			PutAt(file, list * 4, table);
			for (u32 i = 0; i < 120; i++)
			{
				// A name with as many letters as its number has, all with that number.
				PutAt(file, table + i * 4, static_cast<u32>(at));
				for (u32 k = 0; k < i % 40; k++)
					file[at++] = static_cast<u8>(i + (list == 86 ? 100 : 0));
				file[at++] = 0xff;
			}
		}
		return file;
	}

	/// The 36 pictures of the display. Only the last one is right.
	std::vector<u8> DisplayFile()
	{
		std::vector<u8> file(16 + 36 * 4);
		PutAt<u32>(file, 8, 36);
		for (u32 i = 0; i < 36; i++)
			PutAt(file, 16 + i * 4, 0x100 + i * 0x10);
		PutFile(file, 0x100 + 35 * 0x10, Tim2(40, 24, 8, [](int x, int y) { return IndexAt(x, y, 8); }));
		return Packed(file, 0x400);
	}

	const Files& GameFiles()
	{
		const auto picture = [](const char* name, int width, int height) {
			return Packed(Sheet({{"_phf_.b2d", std::vector<u8>(100)}, {name, Tim2(width, height, 8, [](int x, int y) { return IndexAt(x, y, 8); })}}), 0x800, true);
		};
		static const Files files = {{MAPS, MapsFile()}, {ROOMS, RoomsFile()}, {ORIGINS, OriginsFile()}, {THINGS, ThingsFile()}, {LETTERS, LettersFile()}, {TEXTS, TextsFile()},
			{STATUS, picture("status_cmn.tm2", 64, 32)}, {MENU, picture("tpmn2_menu.tm2", 32, 48)}, {WALL, picture("cm_base_01.tm2", 80, 16)}, {PAPER, picture("mapbg.tm2", 48, 24)}, {DISPLAY, DisplayFile()}};
		return files;
	}

	bool PublishAll(const Files& files, Collector& out, bool right = true)
	{
		Disc disc;
		for (const auto& [sector, bytes] : files)
		{
			std::vector<u8>& file = disc.Add(sector, 0) = bytes;
			EXPECT_LE(bytes.size(), EXPECTED.at(sector).size) << sector - ARCHIVE;
			file.resize(EXPECTED.at(sector).size);
			if (right)
				ForceChecksum(file, EXPECTED.at(sector).checksum);
		}
		return PublishDisc(GAME, disc.Reader(), out.Sink(), 0);
	}

	const Picture& Named(const Collector& out, const std::string& name)
	{
		static const Picture none{};
		const auto found = std::ranges::find(out.pictures, name, &Picture::name);
		EXPECT_NE(found, out.pictures.end()) << name;
		return found == out.pictures.end() ? none : *found;
	}
	std::vector<float> NumbersOf(const Collector& out, const std::string& name)
	{
		const Picture& picture = Named(out, name);
		std::vector<float> numbers(picture.pixels.size() / 2);
		for (size_t i = 0; i < numbers.size(); i++)
			numbers[i] = std::bit_cast<float>(picture.pixels[i * 2] << 16 | (picture.pixels[i * 2 + 1] & 0xffff));
		return numbers;
	}
	constexpr const char* NAMES[] = {"wall", "status", "paper", "words", "lenses", "signs", "walls", "floors", "rooms", "marks", "letters", "names", "things"};
} // namespace

TEST(FatalFrame3, ReadsHer)
{
	const Frame f = Walking().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Pilot], 0);
	EXPECT_EQ(f[Health], 5000);
	EXPECT_EQ(f[Capacity], 9500);
	EXPECT_EQ(f[Storey], 3);
	EXPECT_EQ(f[Room], 6);
	EXPECT_EQ(f[Area], 6);
	EXPECT_EQ(f[East], 1000);
	EXPECT_EQ(f[North], 2500);
	EXPECT_EQ(f[Facing], 90);
	EXPECT_EQ(f[Held], 0);
	EXPECT_EQ(f[Score], 0);
	EXPECT_EQ(f[TormentedLenses], 0x1fff) << "one place, with nothing in it";
	EXPECT_EQ(f[TormentedFlash], 0);
	EXPECT_EQ(f[TormentedStone], -1);
	EXPECT_EQ(f[TormentedCandle], 0);
	for (u32 i = 0; i < POINT_COUNT; i++)
		EXPECT_EQ(f[Points + i], i == TORMENTED_THINGS_AT + 2 ? 1 : 0) << i;
}

TEST(FatalFrame3, KnowsTheDirection)
{
	GuestMemory mem = Walking();
	for (const auto& [angle, degrees] : {std::pair(-1.5707964f, 270), {-3.1415927f, 180}, {0.f, 0}, {6.2831855f, 0}, {-7.8539816f, 270}, {-.001f, 0}})
	{
		mem.Put(PEOPLE + 0x54, angle);
		EXPECT_EQ(mem.Read(GAME)[Facing], degrees) << angle;
	}
}

TEST(FatalFrame3, ReadsTheOneWhoIsPlayed)
{
	for (u32 who = 0; who < 3; who++)
	{
		GuestMemory mem = Walking(who);
		for (u32 i = 0; i < 3; i++)
		{
			mem.Put<u16>(COUNTS + (i * TORMENTED_THINGS + 1) * 2, 10 + i);
			mem.Put<u16>(COUNTS + (i * TORMENTED_THINGS + 68) * 2, 1 + i);
			mem.Put<u16>(PEOPLE + i * PERSON_SIZE + 0x268, 5 + i);
			mem.Put<s8>(CAMERA_AT + i * 22 + 14, 2 + i);
		}
		mem.Put<s32>(0x325278, 933892);
		const Frame f = mem.Read(GAME);
		ASSERT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Pilot], static_cast<s32>(who));
		EXPECT_EQ(Bits(f, TORMENTED_THINGS_AT, 0, 8), 0);
		EXPECT_EQ(Bits(f, TORMENTED_THINGS_AT, 1, 8), static_cast<s32>(10 + who));
		EXPECT_EQ(Bits(f, TORMENTED_THINGS_AT, 68, 8), static_cast<s32>(1 + who));
		EXPECT_EQ(f[Score], 933892);
		EXPECT_EQ(f[TormentedFlash], who ? -1 : 5);
		EXPECT_EQ(f[TormentedLenses], who == 1 ? 0 : static_cast<s32>(0x1ff2 + who));
	}
	GuestMemory mem = Walking();
	mem.Put<u16>(COUNTS + 6, 999);
	mem.Put<s16>(COUNTS + 8, -1);
	mem.Put<s32>(0x325278, -5);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(Bits(f, TORMENTED_THINGS_AT, 3, 8), 255);
	EXPECT_EQ(Bits(f, TORMENTED_THINGS_AT, 4, 8), 0);
	EXPECT_EQ(f[Score], 0);
}

TEST(FatalFrame3, ReadsTheCamera)
{
	GuestMemory mem = Walking();
	mem.Put<u8>(0x3e50b8, 3);
	mem.Put<s8>(CAMERA_AT + 0x69, 1);
	mem.Put(CAMERA_AT + 14, std::array<s8, 3>{8, -1, 0});
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Held], 3);
	EXPECT_EQ(f[TormentedLenses], 0x30f8);
	mem.Put<s8>(CAMERA_AT + 0x69, 0);
	EXPECT_EQ(mem.Read(GAME)[TormentedLenses], 0x1ff8) << "the other two places are not there yet";
	mem.Put<s8>(CAMERA_AT + 0x69, 1);
	mem.Put(CAMERA_AT + 14, std::array<s8, 3>{9, 100, -100});
	mem.Put<u8>(0x3e50b8, 200);
	f = mem.Read(GAME);
	EXPECT_EQ(f[TormentedLenses], 0x3fff) << "there are nine";
	EXPECT_EQ(f[Held], 4);
}

TEST(FatalFrame3, HasNothingOfTheCameraWithoutIt)
{
	const auto nothing = [](const GuestMemory& mem, const char* what) {
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1) << what;
		EXPECT_EQ(f[Held], -1) << what;
		EXPECT_EQ(f[TormentedLenses], 0) << what;
		EXPECT_EQ(f[TormentedOrbs], 0) << what;
		EXPECT_EQ(f[TormentedFlash], -1) << what;
		EXPECT_EQ(f[TormentedStone], -1) << what;
	};
	for (u32 who = 0; who < 3; who++)
	{
		GuestMemory mem = Walking(who);
		mem.Put<s16>(COUNTS + (who * TORMENTED_THINGS + 8) * 2, 0);
		nothing(mem, "not found yet");
		mem = Walking(who);
		mem.Put<u8>(0x3e5350, 1);
		nothing(mem, "her own camera");
	}
}

TEST(FatalFrame3, ReadsWhatTheyCanDoWithTheCamera)
{
	GuestMemory mem = Walking();
	mem.Put<u16>(PEOPLE + 0x268, 4);
	mem.Put<u32>(0x370e68, 0x00010000);
	EXPECT_EQ(mem.Read(GAME)[TormentedFlash], -1) << "not yet";

	mem = Walking(1);
	for (const auto& [left, shown] : {std::pair(1.0f, 1000), {.25f, 250}, {0.0f, 0}, {-1.0f, 0}, {7.0f, 1000}, {NOT_A_NUMBER, 0}})
	{
		mem.Put(0x3e5238, left);
		EXPECT_EQ(mem.Read(GAME)[TormentedStone], shown) << left;
	}
	mem.Put<u32>(0x370e68, 1);
	EXPECT_EQ(mem.Read(GAME)[TormentedStone], -1) << "not yet";
	EXPECT_EQ(Walking(2).Read(GAME)[TormentedStone], -1);
}

TEST(FatalFrame3, ReadsTheOrbsOfTheLenses)
{
	for (const auto& [who, level, orbs] : {std::tuple(0u, 0, 2), {0u, 3, 5}, {0u, 9, 5}, {1u, 3, 0}, {2u, 0, 1}, {2u, 1, 3}, {2u, 3, 7}})
	{
		GuestMemory mem = Walking(who);
		mem.Put<u8>(CAMERA_AT + who * 22 + 4, level);
		mem.Put<s32>(CAMERA_AT + 0x48 + who * 8, orbs * 100 - 30);
		Frame f = mem.Read(GAME);
		EXPECT_EQ(f[TormentedOrbs], orbs) << who << " " << level;
		EXPECT_EQ(f[TormentedSpirit], who == 1 ? 0 : orbs * 100 - 30);
		mem.Put<s32>(CAMERA_AT + 0x48 + who * 8, 9999);
		EXPECT_EQ(mem.Read(GAME)[TormentedSpirit], orbs * 100);
		mem.Put<s32>(CAMERA_AT + 0x48 + who * 8, -1);
		EXPECT_EQ(mem.Read(GAME)[TormentedSpirit], 0);
	}
}

TEST(FatalFrame3, ReadsTheCandle)
{
	GuestMemory mem = Walking();
	mem.Put(0x36ffd8, LAMP);
	mem.Put(LAMP + 0x1c, 64.9f);
	mem.Put<u32>(LAMP + 0x10, 1);
	EXPECT_EQ(mem.Read(GAME)[TormentedCandle], 0);
	mem.Put<u32>(LAMP + 0x10, 0);
	mem.Put<u32>(LAMP + 0x14, 1);
	EXPECT_EQ(mem.Read(GAME)[TormentedCandle], 0) << "as in the house";
	mem.Put<u32>(LAMP + 0x10, 1);
	for (const auto& [left, shown] : {std::pair(100.0f, 4), {70.1f, 4}, {70.0f, 3}, {30.1f, 3}, {30.0f, 2}, {10.1f, 2}, {10.0f, 1}, {.1f, 1}, {0.0f, 0}, {-3.0f, 0}, {NOT_A_NUMBER, 0}})
	{
		mem.Put(LAMP + 0x1c, left);
		EXPECT_EQ(mem.Read(GAME)[TormentedCandle], shown) << left;
	}
}

TEST(FatalFrame3, TheHouseHasFloorsOfItsOwn)
{
	GuestMemory mem = Walking();
	mem.Put<u16>(RoomRow(6), 100);
	EXPECT_EQ(mem.Read(GAME)[Storey], 6);
	mem.Put<u16>(RoomRow(6), 101);
	EXPECT_EQ(mem.Read(GAME)[Storey], 3);
	mem.Put<u16>(RoomRow(6), 1);
	mem.Put<u32>(PLACE + 4, 7);
	EXPECT_EQ(mem.Read(GAME)[Storey], 7) << "there are no more";
	mem.Put(PLACE + 8, 0);
	EXPECT_EQ(mem.Read(GAME)[Storey], 7);
	EXPECT_EQ(mem.Read(GAME)[Room], -1);
}

TEST(FatalFrame3, HasTheRoomsOfTheMap)
{
	GuestMemory mem = Walking();
	mem.Put<u8>(RoomRow(0) + 10, 0x13);
	mem.Put<u8>(RoomRow(1) + 10, 0x12);
	mem.Put<u8>(RoomRow(2) + 10, 0x03);
	mem.Put<u8>(RoomRow(3) + 10, 0x10);
	mem.Put<u8>(RoomRow(17) + 10, 0x11);
	mem.Put<u8>(RoomRow(124) + 10, 0xff);
	const Frame f = mem.Read(GAME);
	for (const auto& [room, state] : {std::pair(0u, 2), {1u, 1}, {2u, 0}, {3u, 0}, {4u, 0}, {17u, 2}, {123u, 0}, {124u, 2}})
		EXPECT_EQ(Bits(f, TORMENTED_ROOMS_AT, room, 2), state) << room;
	EXPECT_EQ(Bits(f, TORMENTED_DOORS_AT, 0, 2), 0);
}

TEST(FatalFrame3, HasTheDoorsThatHaveBeenTried)
{
	GuestMemory mem = Walking();
	const auto state = [&](u32 number) { return Bits(mem.Read(GAME), TORMENTED_DOORS_AT, TormentedDoor(number), 2); };
	mem.Put<u32>(STATES + 5 * 4, 8);
	mem.Put<u32>(STATES + 6 * 4, 8 | 2);
	mem.Put<u32>(STATES + 7 * 4, 2);
	mem.Put<u32>(STATES + 90 * 4, 8);
	mem.Put<u32>(STATES + 101 * 4, 8);
	EXPECT_EQ(state(5), 1);
	EXPECT_EQ(state(6), 2);
	EXPECT_EQ(state(7), 0) << "nobody has tried it";
	EXPECT_EQ(state(300 + 101 % 12), 1) << "in the house";
	EXPECT_EQ(TormentedDoor(79), 79u);
	EXPECT_EQ(TormentedDoor(80), TORMENTED_DOORS);
	EXPECT_EQ(TormentedDoor(299), TORMENTED_DOORS);
	EXPECT_EQ(TormentedDoor(300), 80u);
	// A door has two sides.
	mem.Put<s16>(DoorRow(120) + 14, 5);
	mem.Put<u32>(STATES + 120 * 4, 8 | 1);
	EXPECT_NE(state(5) & 2, 0);
	// These would stand in what comes after the doors.
	const s32 after = mem.Read(GAME)[Points + TORMENTED_THINGS_AT];
	mem.Put<s16>(DoorRow(121) + 14, 299);
	mem.Put<s16>(DoorRow(122) + 14, 317);
	mem.Put<u32>(STATES + 121 * 4, 8 | 1);
	mem.Put<u32>(STATES + 122 * 4, 8 | 1);
	EXPECT_EQ(mem.Read(GAME)[Points + TORMENTED_THINGS_AT], after);
	for (const u32 size : {0u, 32u, 60u, 128u})
	{
		mem.Put(DOOR_TABLE + 12, size);
		for (u32 i = 0; i < TORMENTED_DOORS / 16; i++)
			EXPECT_EQ(mem.Read(GAME)[Points + TORMENTED_DOORS_AT + i], 0) << size;
	}
}

TEST(FatalFrame3, IsNowhereWithoutAMap)
{
	const auto nowhere = [](u32 address, auto value) {
		GuestMemory mem = Walking();
		mem.Put<u8>(RoomRow(0) + 10, 0x13);
		mem.Put(address, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Storey], -1) << std::hex << address;
		EXPECT_EQ(f[Room], -1);
		EXPECT_EQ(f[Points], 0);
	};
	nowhere(0x36e640, 0u);
	nowhere(ROOM_TABLE + 8, 124u);
	nowhere(ROOM_TABLE + 12, 16u);
	nowhere(PLACE + 4, 8u);
	nowhere(PLACE + 4, -1);
	for (const u32 at : {0x10, 0x18, 0x54})
	{
		nowhere(PEOPLE + at, NOT_A_NUMBER);
		nowhere(PEOPLE + at, 1e9f);
	}
	for (const u32 room : {0u, RoomRow(6) + 4, RoomRow(125), ROOM_TABLE - 12 + 32, 0x01ffffffu})
	{
		GuestMemory mem = Walking();
		mem.Put(PLACE + 8, room);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Storey], 3);
		EXPECT_EQ(f[Room], -1) << std::hex << room;
	}
	GuestMemory mem = Walking();
	mem.Put<u8>(RoomRow(6) + 5, 200);
	EXPECT_EQ(mem.Read(GAME)[Area], static_cast<s32>(TORMENTED_PLACES)) << "a place without a name";
}

TEST(FatalFrame3, HasNoGaugesOutsideOfPlay)
{
	const GuestMemory good = Walking(2);
	const u32 player = PEOPLE + 2 * PERSON_SIZE;
	ExpectRejected<u32>(good, GAME, 0x325260, 0, "the title");
	ExpectRejected<u32>(good, GAME, 0x325260, 0x8000, "the list of saves");
	ExpectRejected<u8>(good, GAME, 0x3252a5, 1, "a scene");
	ExpectRejected<u8>(good, GAME, 0x3252a5, 3, "a scene with a text");
	ExpectRejected<u8>(good, GAME, 0x325270, 3, "nobody");
	ExpectRejected<u8>(good, GAME, 0x325270, 1, "another one than the pointer");
	ExpectRejected<u32>(good, GAME, 0x32529c, 0, "before the game has begun");
	ExpectRejected<u32>(good, GAME, 0x32529c, player + 4, "a wrong pointer");
	ExpectRejected<s32>(good, GAME, player + 0x100, 0, "no health at all");
	ExpectRejected<s32>(good, GAME, player + 0x100, 0x7fffffff, "too much health");
	ExpectRejected<s32>(good, GAME, player + 0xf8, -1, "less than none");
	ExpectRejected<s32>(good, GAME, player + 0xf8, 9501, "more than all");

	GuestMemory mem = good;
	mem.Put<s32>(player + 0xf8, 0);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	ExpectRejected<s32>(mem, GAME, player + 0x100, 0, "no health at all, and nothing of it left");
	mem.Put<u8>(0x3252a5, 0xfe);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1) << "the other bits count the texts";
	mem = Walking(3);
	ExpectInvalid(mem, GAME, "a fourth one");
}

TEST(FatalFrame3, StaysInsideOfTheMemoryWithWildPointers)
{
	std::mt19937 random(5);
	GuestMemory mem = Walking();
	mem.Put(0x36ffd8, LAMP);
	for (const u32 pointer : {0x32529cu, 0x36e640u, 0x36b28cu, 0x36ffd8u, PLACE + 4, PLACE + 8, DOOR_TABLE + 8, DOOR_TABLE + 12, ROOM_TABLE + 8, DoorRow(3) + 14})
	{
		u32 good;
		std::memcpy(&good, &mem.Bytes()[pointer], 4);
		for (const u32 value : {0xffffffffu, 0x01fffffcu, 0x01fff000u, 0x7ffffffcu, 0x80000000u, static_cast<u32>(random()) & 0x1fffffc})
		{
			mem.Put(pointer, value);
			(void)mem.Read(GAME);
		}
		mem.Put(pointer, good);
	}
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
}

namespace
{
	/// How solid each part of the display is, with what stands above that in the same word.
	constexpr u32 PartAt(u32 part) { return 0x322fc0 + part * 32 + 0x1c; }
	constexpr u32 PARTS = 260;
	constexpr u32 PartOf(u32 part) { return 0x80 + part % 4 * 0x100; }

	Item OwnerOf(u32 part)
	{
		if (part < 12)
			return Item::Health;
		if ((part >= 12 && part < 30) || (part >= 62 && part < 67) || (part >= 241 && part < 247))
			return Item::Ammunition;
		return part >= 193 && part < 217 ? Item::Weapon : Item::Other;
	}

	GuestMemory WithDisplay()
	{
		GuestMemory mem = Walking();
		for (u32 i = 0; i < PARTS; i++)
			mem.Put<u32>(PartAt(i), PartOf(i));
		return mem;
	}

	u32 WordAt(const std::vector<u8>& memory, u32 at)
	{
		u32 word;
		std::memcpy(&word, &memory[at], sizeof(word));
		return word;
	}
} // namespace

TEST(FatalFrame3, ProjectZeroReadsTheSameRoomBagAndCamera)
{
	const Game europe = Identify("SLES-53825", 0x23B754F4);
	ASSERT_NE(europe, Game::None);
	EXPECT_EQ(Identify("SLES-53825", 0x2ADBA7BC), Game::None);
	GuestMemory mem = Walking();
	mem.Put(0x325278, 7400);
	mem.Put(0x36ffd8, LAMP);
	mem.Put(LAMP + 0x10, 1);
	mem.Put(LAMP + 0x14, 1);
	mem.Put(LAMP + 0x1c, 52.0f);
	mem.Put<u8>(0x3e50b8, 3);
	mem.Put<u16>(PEOPLE + 0x268, 4);
	mem.Put<u8>(CAMERA_AT + 14, 3);
	mem.Put(STATES + 8, 9);
	mem.Put<u8>(RoomRow(6) + 10, 0x11);
	Frame expected = mem.Read(GAME);
	ASSERT_EQ(expected[Valid], 1);
	ASSERT_EQ(expected[TormentedCandle], 3);
	ASSERT_EQ(expected[TormentedFlash], 4);
	ASSERT_EQ(expected[Room], 6);
	const auto copy = [&](u32 from, u32 to, u32 length = 4) {
		std::memcpy(&mem.Bytes()[to], &mem.Bytes()[from], length);
	};
	copy(0x325260, 0x327550, 0x48);
	copy(PEOPLE, 0x32f4a0, PERSON_SIZE);
	mem.Put(0x32758c, 0x32f4a0);
	copy(COUNTS, 0x328fe0, 2 * TORMENTED_THINGS);
	copy(PLACE, 0x3f16d0, 12);
	copy(0x36e640, 0x370fb0);
	copy(0x36b28c, 0x36dbe4);
	copy(STATES, 0x39374c, 12);
	copy(0x370e68, 0x373820);
	copy(0x3e50b8, 0x3e7b58);
	copy(CAMERA_AT, 0x3e7ce4, 0x70);
	copy(0x36ffd8, 0x372960);
	for (u32 i = 0; i < PARTS; i++)
		mem.Put(0x3252b0 + i * 32 + 0x1c, PartOf(i));
	for (const u32 at : {0x325260u, 0x325278u, COUNTS + 16, PLACE + 8, 0x36e640u, 0x36b28cu, STATES + 8, 0x370e68u, 0x3e50b8u, CAMERA_AT + 14, 0x36ffd8u})
		mem.Put(at, 0);
	expected[Id] = static_cast<s32>(europe);
	EXPECT_EQ(mem.Read(europe), expected);
	ExpectInvalid(mem, GAME, "other disc");
	ExpectTheReaderDoesNotNotice(europe, mem.Bytes());
	ExpectRejected<u8>(mem, europe, 0x327595, 1, "film");
	ExpectRejected(mem, europe, 0x32758c, PEOPLE, "wrong player");
	mem.Put<u8>(0x3e7df0, 1);
	EXPECT_EQ(mem.Read(europe)[Held], -1);
}

TEST(FatalFrame3, ProjectZeroUsesTheEuropeanArchiveIndex)
{
	const Game europe = Identify("SLES-53825", 0x23B754F4);
	ASSERT_NE(europe, Game::None);
	constexpr u32 archive = 412000, directory = 0x1886c;
	Disc disc;
	auto& volume = disc.Add(16, 2048);
	PutText(volume, 1, "CD001");
	PutAt(volume, 158, 20u);
	PutAt(volume, 166, 2048u);
	auto& root = disc.Add(20, 2048);
	const auto entry = [&](size_t at, std::string_view name, u32 sector, u32 size) {
		root[at] = 64;
		PutAt(root, at + 2, sector);
		PutAt(root, at + 10, size);
		root[at + 32] = static_cast<u8>(name.size());
		PutText(root, at + 33, name);
	};
	entry(0, "ZERO3.FHD;1", 30, 0x4758b);
	entry(64, "IMG_BD.BIN;1", archive, 0xb0000000);
	struct Record
	{
		u32 id, sector, size;
	};
	const std::map<u32, Record> records = {
		{MAPS, {4871, 0x103370, 262272}}, {ROOMS, {3849, 0x72c, 1532}}, {ORIGINS, {3850, 0x72d, 592}}, {THINGS, {42, 0xf8b4b, 2732688}},
		{STATUS, {4555, 0x103fd2, 42384}}, {MENU, {4550, 0x103f6a, 41056}}, {WALL, {4672, 0x1044ce, 152208}}, {PAPER, {4861, 0x10335c, 34064}},
		{DISPLAY, {2760, 0x260, 298192}}, {LETTERS, {2758, 0x1b8, 234112}}, {TEXTS, {2769, 0x664, 354938}}};
	auto& index = disc.Add(30, directory);
	for (const auto& [sector, record] : records)
	{
		PutAt(index, 0x10fbc + record.id * 4, record.sector);
		PutAt(index, 0x970c + record.id * 4, record.size * 2);
		auto& file = disc.Add(archive + record.sector, 0) = GameFiles().at(sector);
		file.resize(record.size);
		if (record.size == EXPECTED.at(sector).size)
			ForceChecksum(file, EXPECTED.at(sector).checksum);
	}
	ForceChecksum(index, 0x5ba11bb2);
	Collector out;
	ASSERT_TRUE(PublishDisc(europe, disc.Reader(), out.Sink(), 0));
	for (const char* name : NAMES)
		EXPECT_GT(Named(out, name).width, 0) << name;
	const auto rejected = [&]() {
		Collector wrong;
		EXPECT_FALSE(PublishDisc(europe, disc.Reader(), wrong.Sink(), 0));
		EXPECT_TRUE(wrong.pictures.empty());
	};
	entry(0, "ZERO3.FHD;1", 30, directory - 1);
	rejected();
	entry(0, "ZERO3.FHD;1", 30, 0x4758b);
	entry(64, "IMG_BD.BIN;1", archive, 2048);
	rejected();
	entry(64, "IMG_BD.BIN;1", archive, 0xb0000000);
	index[100] ^= 1;
	rejected();
	index[100] ^= 1;
	const Record& wall = records.at(WALL);
	PutAt(index, 0x970c + wall.id * 4, (wall.size - 1) * 2);
	ForceChecksum(index, 0x5ba11bb2);
	rejected();
}

TEST(FatalFrame3, TakesItsGaugesOffTheScreen)
{
	ExpectTheReaderDoesNotNotice(GAME, WithDisplay().Bytes());
	for (const Item item : {Item::Health, Item::Ammunition, Item::Weapon})
	{
		std::vector<u8> memory = WithDisplay().Bytes();
		OwnDisplay display;
		ASSERT_TRUE(display.Update(GAME, memory, Bit(item), false));
		for (u32 i = 0; i < PARTS; i++)
			EXPECT_EQ(WordAt(memory, PartAt(i)), PartOf(i) - (OwnerOf(i) == item ? 0x80 : 0)) << i;
	}

	GuestMemory other = WithDisplay();
	other.Put<u32>(PartAt(3), 0x40);
	const std::vector<u8> before = other.Bytes();
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, other.Bytes(), ~0u, false)) << "a program with other places";
	EXPECT_EQ(other.Bytes(), before);
}

TEST(FatalFrame3, PutsItsGaugesBackAfterLoading)
{
	const std::vector<u8> before = WithDisplay().Bytes();
	std::vector<u8> memory = before;
	OwnDisplay display;
	ASSERT_TRUE(display.Update(GAME, memory, ~0u, false));
	OwnDisplay loaded = AfterLoading();
	EXPECT_TRUE(loaded.Update(GAME, memory, 0, false));
	EXPECT_EQ(memory, before);
}

TEST(FatalFrame3, HasThePicturesOfTheGame)
{
	Collector out;
	ASSERT_TRUE(PublishAll(GameFiles(), out));
	EXPECT_EQ(out.pictures.size(), std::size(NAMES));
	for (const auto& [name, width, height] : {std::tuple("status", 64, 32), {"words", 32, 48}, {"wall", 80, 16}, {"paper", 48, 24}, {"lenses", 40, 24}})
	{
		const Picture& picture = Named(out, name);
		ASSERT_EQ(picture.width, width);
		ASSERT_EQ(picture.height, height);
		for (int i = 0; i < width * height; i++)
		{
			const int colour = IndexAt(i % width, i / width, 8);
			ASSERT_EQ(picture.pixels[i] & 0xffffff, colour ? ArgbColour(colour) & 0xffffff : 0) << name << " " << i;
		}
	}
}

TEST(FatalFrame3, PutsTheFloorsTogether)
{
	Collector out;
	ASSERT_TRUE(PublishAll(GameFiles(), out));
	const std::vector<float> rooms = NumbersOf(out, "rooms"), marks = NumbersOf(out, "marks");
	constexpr size_t PIECE = 8, SIGN = 8 + TORMENTED_SIGN_ROOMS;
	ASSERT_EQ(rooms.size(), std::size(SHEETS) * 2 * PIECE);
	ASSERT_EQ(marks.size(), std::size(SHEETS) * SIGN);
	const Picture &walls = Named(out, "walls"), &floors = Named(out, "floors");
	ASSERT_EQ(walls.width, 512);
	ASSERT_EQ(walls.height, 32) << "sixteen in a row";
	for (size_t i = 0; i < std::size(SHEETS); i++)
	{
		const float left = i % 16 * 32, top = i / 16 * 16, x = 100 - 100.f * i, y = 50 + 10.f * i, floor = SHEETS[i].floor;
		const std::vector<float> expected = {floor, i * 2.f, left + 8, top, 16, 16, x, y, floor, i * 2 + 1.f, left + 24, top, 8, 16, x + 16, y};
		EXPECT_EQ(std::vector(rooms.begin() + i * 2 * PIECE, rooms.begin() + (i + 1) * 2 * PIECE), expected) << i;
		// The door is 6 by 4 at a quarter of its size. Turned it reaches to the left of its place, and so only into the first room.
		const bool turned = i % 2;
		const std::vector<float> door = {floor, TORMENTED_DOOR, 7.f + i, x + 14, y + 10, 6, 4, turned ? 90.f : 0.f, i * 2.f, turned ? -1 : i * 2 + 1.f, -1, -1};
		EXPECT_EQ(std::vector(marks.begin() + i * SIGN, marks.begin() + (i + 1) * SIGN), door) << i;
		for (int v = 0; v < 16; v++)
		{
			for (int u = 0; u < 32; u++)
			{
				const size_t at = static_cast<size_t>((top + v) * 512 + left + u);
				ASSERT_EQ(walls.pixels[at] >> 24, MapPixel(u, v) == 2 ? 255u : 0u);
				ASSERT_EQ(floors.pixels[at] >> 24, MapPixel(u, v) == 1 ? 255u : 0u);
			}
		}
	}
}

TEST(FatalFrame3, LeavesOutWhatIsNotOnTheMap)
{
	Files files = GameFiles();
	float kind = 0;
	std::vector<float> of_door;
	const auto with = [&](Put put) {
		std::vector<Put> all = OnSheet(0);
		all.push_back(put);
		PutFile(files[MAPS], 0, Packed(List(all)));
		Collector out;
		EXPECT_TRUE(PublishAll(files, out));
		const std::vector<float> signs = NumbersOf(out, "marks");
		of_door.assign(signs.begin() + 8, signs.begin() + 8 + TORMENTED_SIGN_ROOMS);
		kind = signs[8 + TORMENTED_SIGN_ROOMS + 1]; // the second one is the new one, if it is a sign
		return std::pair(NumbersOf(out, "rooms").size() / 8 - std::size(SHEETS) * 2, NumbersOf(out, "marks").size() / (8 + TORMENTED_SIGN_ROOMS) - std::size(SHEETS));
	};
	using Pair = std::pair<size_t, size_t>;
	EXPECT_EQ(with({"R Rs205_r9", {0, 0, 8, 8}, 0, 0}), Pair(1, 0));
	EXPECT_EQ(with({"R Rs205_r9", {0, 0, 8, 8}, 114, 60}), Pair(1, 0));
	EXPECT_EQ(of_door, (std::vector<float>{0, 1, 9, -1}));
	EXPECT_EQ(with({"R Rs205_r0", {0, 0, 8, 8}, 114, 60}), Pair(1, 0));
	EXPECT_EQ(of_door, (std::vector<float>{0, 1, -1, -1})) << "a room in two parts counts once";
	EXPECT_EQ(with({"R savepoint", {0, 0, 8, 8}, 0, 0}), Pair(0, 1));
	EXPECT_EQ(kind, TORMENTED_SAVE_POINT);
	EXPECT_EQ(with({"R exit", {0, 0, 8, 8}, 0, 0}), Pair(0, 1));
	EXPECT_EQ(kind, TORMENTED_EXIT);
	EXPECT_EQ(with({"R sirube", {0, 0, 8, 8}, 0, 0}), Pair(0, 0)) << "the game has it only at times";
	EXPECT_EQ(with({"R savepoint", {0, 0, 8, 8}, 0, 0, 0, 1024, 0, 0}), Pair(0, 0)) << "transparent";
	EXPECT_EQ(with({"R Rs206_r9", {0, 0, 8, 8}, 0, 0}), Pair(0, 0)) << "a room that the table does not have";
	for (const std::array<s32, 4>& part : {std::array{0, 0, 33, 8}, {0, 0, 8, 17}, {-1, 0, 8, 8}, {0, -1, 8, 8}, {30, 0, 8, 8}, {0, 12, 8, 8}, {0, 0, 0, 8}, {0, 0, 8, 0}, {0x7ffffff0, 0, 0x20, 8}})
		EXPECT_EQ(with({"R Rs205_r9", part, 0, 0}), Pair(0, 0)) << part[0] << "," << part[1];
}

TEST(FatalFrame3, HasTheLettersAndTheNames)
{
	Collector out;
	ASSERT_TRUE(PublishAll(GameFiles(), out));
	const Picture& letters = Named(out, "letters");
	ASSERT_EQ(letters.width, 21 * TORMENTED_LETTER);
	ASSERT_EQ(letters.height, 6 * TORMENTED_LETTER);
	for (int letter = 0; letter < 21 * 6; letter++)
	{
		const int left = letter % 21 * TORMENTED_LETTER, y = letter / 21 * TORMENTED_LETTER + TORMENTED_LETTER / 2, edge = left + LetterWidth(letter) * 3;
		EXPECT_EQ(letters.pixels[y * letters.width + left + 2], 0xffffffff) << letter;
		EXPECT_EQ(letters.pixels[y * letters.width + edge - 3], 0xffffffff) << letter;
		if (edge + 3 < left + TORMENTED_LETTER)
			EXPECT_EQ(letters.pixels[y * letters.width + edge + 3] >> 24, 0u) << letter;
	}

	const std::vector<float> names = NumbersOf(out, "names");
	ASSERT_EQ(names.size(), (TORMENTED_PLACES + TORMENTED_ROOMS + TORMENTED_THINGS) * TORMENTED_NAME_PARTS);
	const auto name = [&](u32 row) {
		std::vector<u32> codes;
		for (u32 i = 0; i < TORMENTED_NAME_PARTS * 3; i++)
			codes.push_back(static_cast<u32>(names[row * TORMENTED_NAME_PARTS + i / 3]) >> i % 3 * 8 & 0xff);
		return codes;
	};
	const auto expected = [](u32 number, u32 letter) {
		std::vector<u32> codes(TORMENTED_NAME_PARTS * 3);
		std::fill_n(codes.begin(), std::min<size_t>(number % 40, codes.size()), letter);
		return codes;
	};
	for (u32 i = 0; i < TORMENTED_PLACES; i++)
		EXPECT_EQ(name(i), expected(i, i)) << i;
	for (u32 i = 0; i < 5; i++)
		EXPECT_EQ(name(TORMENTED_PLACES + i), expected(30 + i, 30 + i)) << i;
	EXPECT_EQ(name(TORMENTED_PLACES + 124), expected(0, 0));
	for (const auto& [thing, number] : {std::pair(0u, 0u), {4u, 4u}, {8u, 11u}, {30u, 85u}, {59u, 116u}, {68u, 115u}})
		EXPECT_EQ(name(TORMENTED_PLACES + TORMENTED_ROOMS + thing), expected(number, number + 100)) << thing;
}

TEST(FatalFrame3, HasAPictureForEachThing)
{
	Collector out;
	ASSERT_TRUE(PublishAll(GameFiles(), out));
	const Picture& things = Named(out, "things");
	ASSERT_EQ(things.width, TORMENTED_THING * TORMENTED_THING_COLUMNS);
	ASSERT_EQ(things.height, TORMENTED_THING * 6);
	for (const auto& [thing, sector] : SOME_THINGS)
	{
		const int number = static_cast<int>(std::ranges::find(THING_SECTORS, sector) - THING_SECTORS) + 1;
		for (const int at : {0, TORMENTED_THING / 2, TORMENTED_THING - 1})
		{
			const u32 pixel = things.pixels[(thing / TORMENTED_THING_COLUMNS * TORMENTED_THING + at) * things.width + thing % TORMENTED_THING_COLUMNS * TORMENTED_THING + at];
			for (int bit = 0; bit < 24; bit += 8)
				EXPECT_NEAR(pixel >> bit & 255, ArgbColour(number) >> bit & 255, 1) << thing;
			EXPECT_EQ(pixel >> 24, 255u) << thing;
		}
	}
	EXPECT_EQ(things.pixels.back(), 0u) << "there are 69 in 72 places";
}

TEST(FatalFrame3, TakesNothingFromAnotherDisc)
{
	Collector out;
	EXPECT_FALSE(PublishAll(GameFiles(), out, false));
	EXPECT_TRUE(out.pictures.empty());
	for (const auto& [sector, expected] : EXPECTED)
	{
		Files files = GameFiles();
		files.erase(sector);
		EXPECT_FALSE(PublishAll(files, out)) << sector - ARCHIVE;
	}
	for (size_t limit = 1; limit < std::size(NAMES); limit++)
	{
		Collector few{{}, limit};
		EXPECT_FALSE(PublishAll(GameFiles(), few)) << limit;
		EXPECT_EQ(few.pictures.size(), limit) << "it goes on after it was told to stop";
	}
}

TEST(FatalFrame3, StaysInsideOfDamagedFiles)
{
	const auto changed = [](u32 file, size_t at, u32 value, bool whole = true) {
		Files files = GameFiles();
		if (!whole && file != LETTERS && file != TEXTS && file != THINGS)
			files.erase(LETTERS); // these three come last and take longest
		PutAt(files[file], at, value);
		Collector out;
		return PublishAll(files, out);
	};
	EXPECT_FALSE(changed(STATUS, 8, 0)) << "blocks without a size";
	EXPECT_FALSE(changed(STATUS, 12, 65)) << "more blocks than there can be";
	EXPECT_FALSE(changed(STATUS, 16, 0x7fffffff)) << "nothing at their place";
	EXPECT_FALSE(changed(LETTERS, 0, 0x100)) << "a file that ends too early";
	Files files = GameFiles();
	std::vector<u8> cut = Tim2(32, 16, 4, MapPixel);
	cut.resize(0x40 + 100);
	PutFile(files[MAPS], SHEETS[3].pictures, Sheet({{"maps.tm2", cut}}));
	Collector out;
	EXPECT_FALSE(PublishAll(files, out)) << "a picture that ends too early";
	std::mt19937 random(11);
	std::vector<std::pair<u32, size_t>> places;
	for (size_t at = 0; at < 0x100; at += 4)
		places.insert(places.end(), {{MAPS, at}, {MAPS, 2048 + at}, {MAPS, 24576 + at}, {STATUS, at}});
	for (size_t at = 0; at < 0x60; at += 4)
		places.push_back({LETTERS, at});
	for (size_t at = 0; at < 0x40; at += 4)
		places.insert(places.end(), {{TEXTS, at}, {TEXTS, 0x1ac0 + at}, {THINGS, at}, {ROOMS, 32 + at}, {ORIGINS, 32 + at}});
	for (const auto& [file, place] : places)
	{
		const u32 values[] = {0xffffffffu, 0x7ffffff0u, static_cast<u32>(random())};
		changed(file, place, values[place / 4 % 3], false);
	}
	// The same in a list that is not packed.
	const std::vector<u8> list = List(OnSheet(0));
	for (size_t at = 0; at < list.size(); at += 4)
	{
		const u32 values[] = {0xffffffffu, 0x7fffffffu, 1000u, static_cast<u32>(random())};
		Files files = GameFiles();
		files.erase(LETTERS);
		std::vector<u8> other = list;
		PutAt(other, at, values[at / 4 % 4]);
		PutFile(files[MAPS], 0, other);
		for (const auto& [sheet, part, from, pictures] : SHEETS)
		{
			if (from)
				PutAt<u32>(files[MAPS], from, 0); // the others are not needed for this
		}
		Collector out;
		PublishAll(files, out);
	}
}

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The panel of Ratchet & Clank: Up Your Arsenal.

#include "GamePanels/RatchetLayout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <array>
#include <bit>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::RatchetClank3;
	constexpr u32 TABLE = 0x00300000; // of the items, behind its two headers
	constexpr u32 MAP = 0x1fa5340, MAP_START = MAP + 8;
	constexpr u32 SHAPES = 0x1fa8800, UNEXPLORED = SHAPES + 0x1000;
	constexpr u32 LEVEL = 0x1d545c, FIRST_PART = DISC_PART << 1;

	struct Row
	{
		s32 number;
		u32 map, display, shift;
		bool has_map;
	};
	constexpr Row ROWS[] = {
		{1, 0x1f4020, 0x1e0358, 0, true},
		{2, 0x1f1660, 0x1decd8, 0, true},
		{3, 0x1f2820, 0x1dfcd8, 0, true},
		{4, 0x1f2ba0, 0x1e00d8, 0, true},
		{5, 0x1f3ce0, 0x1dfed8, 0, true},
		{6, 0x1f19e0, 0x1df058, 0, true},
		{7, 0x1f21a0, 0x1df6d8, 0, true},
		{8, 0x1f2020, 0x1df4d8, 0, true},
		{9, 0x1f2fa0, 0x1e03d8, 0, true},
		{10, 0x1f2120, 0x1df5d8, 0, true},
		{11, 0x1f1a60, 0x1df0d8, 0, false},
		{12, 0x1f3d60, 0x1e0058, 0x50, true},
		{13, 0x1f24a0, 0x1df8d8, 0, true},
		{14, 0x1f2e60, 0x1df9d8, 0, true},
		{16, 0x1f35e0, 0x1e0418, 0, true},
		{17, 0x1f1c60, 0x1df358, 0, true},
		{18, 0x1f40a0, 0x1e03d8, 0x50, true},
		{19, 0x1f23e0, 0x1df9d8, 0x40, true},
		{20, 0x1f3160, 0x1e0558, 0, true},
		{21, 0x1f1a60, 0x1df0d8, 0, true},
		{22, 0x1f2de0, 0x1e0058, 0, true},
		{24, 0x1f24e0, 0x1df7d8, 0, false},
		{26, 0x1f3e20, 0x1e0158, 0x50, true},
		{28, 0x1f1820, 0x1def58, 0, true},
		{29, 0x1f3ae0, 0x1dfdd8, 0x50, true},
	};

	const Row& RowOf(s32 number)
	{
		return *std::find_if(std::begin(ROWS), std::end(ROWS), [&](const Row& row) { return row.number == number; });
	}

	constexpr u32 ItemAt(u32 item) { return TABLE + item * 0xf0; }

	/// Two versions of a weapon that follow each other, with what each takes to the next.
	void PutVersions(GuestMemory& mem, u16 item, u16 following, u8 version, s32 need, s32 following_need, u16 most)
	{
		for (const u16 i : {item, following})
		{
			mem.Put<u8>(ItemAt(i), 1);
			mem.Put<u16>(ItemAt(i) + 0x8a, most);
		}
		mem.Put<u8>(ItemAt(item) + 1, version - 1);
		mem.Put<u8>(ItemAt(following) + 1, version);
		mem.Put<u16>(ItemAt(item) + 0x46, following);
		mem.Put<u16>(ItemAt(following) + 0x48, item);
		mem.Put<s32>(ItemAt(item) + 0x68, need);
		mem.Put<s32>(ItemAt(following) + 0x68, following_need);
	}

	void PutOwned(GuestMemory& mem, u32 weapon, u8 item, s32 left, s32 experience)
	{
		mem.Put<u8>(0x142ca0 + weapon, 1);
		mem.Put<u8>(0x1425c0 + weapon, item);
		mem.Put<s32>(0x1427f0 + weapon * 4, left);
		mem.Put<s32>(0x142de0 + weapon * 4, experience * 32 + 31); // the game counts in 32nds
	}

	/// What the program of one level keeps in places of its own.
	void PutDescription(GuestMemory& mem, const Row& row, u32 at)
	{
		const u32 words[] = {MAP_START, MAP_START, SHAPES, UNEXPLORED, 1};
		for (u32 i = 0; i < 5; i++)
			mem.Put<u32>(at + i * 4, row.has_map || i == 4 ? words[i] : 0);
	}

	constexpr u32 DISPLAY = 0x01c00000;
	constexpr u32 Group(u32 slot) { return DISPLAY + 0x1000 + slot * 0x400; }

	/// The three gauges among the groups of the game's own display: bolts, the weapon and nanotech.
	void PutDisplay(GuestMemory& mem, u32 pointer)
	{
		mem.Put(pointer, DISPLAY);
		const std::array<float, 4> whole = {0, 0, 1, 1};
		mem.Put(DISPLAY, whole);
		for (const auto& [slot, elements] : {std::pair(5u, 7u), {6u, 11u}, {7u, 11u}})
		{
			const u32 group = Group(slot);
			mem.Put(DISPLAY + 0x50 + 4 * slot, group);
			mem.Put<u32>(group, 1);
			mem.Put<u32>(group + 8, 0x001c5d10);
			mem.Put<u32>(group + 0xc, slot == 6 ? 0x1e0d : 0x1e0c); // the weapon is on the screen now
			mem.Put(group + 0x10, std::array<float, 4>{0.5f, 0.5f, 1, 1});
			mem.Put(group + 0x2c, group + 100);
			mem.Put(group + 100 + 0x48, elements);
			mem.Put(group + 100 + 0x50, whole);
		}
	}
	void PutProgram(GuestMemory& mem, const Row& row, u32 shift)
	{
		mem.Put<u32>(0x1d64f4 + shift, TABLE - 0x80);
		mem.Put<s32>(0x1d6690 + shift, -2);
	}

	/// On foot in a level, with the first weapon in hand and, bought out of order, one more that is at its second version.
	GuestMemory Playing(s32 number)
	{
		GuestMemory mem;
		const Row& row = RowOf(number);
		mem.Put<s32>(LEVEL, number);
		PutDescription(mem, row, row.map);
		PutProgram(mem, row, row.shift);
		PutDisplay(mem, row.display);
		mem.Put<u32>(0x1d4b48, 5);
		mem.Put<s32>(0x1a7430, 7);
		mem.Put<s32>(0x142668, 12);
		mem.Put<s32>(0x142660, 1908);
		mem.Put<s32>(0x142694, 260 * 32 + 5);
		mem.Put<s32>(0x1a7494, 300);
		mem.Put<s32>(0x1a7498, 150);
		mem.Put(0x1a4c60, 380.0f);
		mem.Put(0x1a4c64, 200.0f);
		mem.Put(0x1a4c68, 200.0f);
		mem.Put(0x1a4c78, 0.5f); // 29 degrees left of east
		mem.Put<u32>(UNEXPLORED, 0x00010203);
		mem.Put<u8>(UNEXPLORED + 0x7fff, 0xf0);
		PutVersions(mem, 39, 40, 1, 150, 400, 30);
		PutVersions(mem, 21, 162, 1, 400, 1000, 10);
		PutOwned(mem, 21, 162, 4, 550);
		PutOwned(mem, 39, 39, 24, 15);
		mem.Put<u32>(0x1a5e08, 39);
		return mem;
	}

	struct ReadGun
	{
		s32 number, version, left, most, percent;

		bool operator==(const ReadGun&) const = default;
	};
	std::vector<ReadGun> GunsOf(const Frame& f)
	{
		std::vector<ReadGun> guns;
		for (s32 i = 0; i < f[Weapons]; i++)
		{
			const u32 rounds = f[Points + i * GUN_SIZE], what = f[Points + i * GUN_SIZE + 1];
			guns.push_back({s32(what >> 16), s32(what >> 8 & 255), s32(rounds >> 16), s32(rounds & 0xffff), s32(what & 255)});
		}
		return guns;
	}

	/// What the game's data for a map of 512 by 512 pixels looks like. `piece` gives 0 where there is no ground.
	template <typename Piece>
	std::vector<u8> PackMap(const Piece& piece)
	{
		std::vector<u8> bytes(8 + 512);
		bytes[1] = 1; // 256 squares
		bytes[4] = 32; // of 32 by 32
		for (int square = 0; square < 256; square++)
		{
			std::vector<u32> runs;
			for (int i = 0; i < 1024;)
			{
				const auto at = [&](int n) { return piece(square % 16 * 32 + n % 32, square / 16 * 32 + n / 32); };
				int length = 1;
				while (length < 256 && i + length < 1024 && at(i + length) == at(i))
					length++;
				runs.push_back(at(i) | (length & 255) << 4);
				i += length;
			}
			for (size_t i = 0; i < runs.size(); i += 2)
			{
				const u32 two = runs[i] | (i + 1 < runs.size() ? runs[i + 1] << 12 : 0);
				bytes.push_back(two);
				bytes.push_back(two >> 8);
				if (i + 1 < runs.size())
					bytes.push_back(two >> 16);
			}
			const size_t end = bytes.size() - 8;
			bytes[8 + square * 2] = end;
			bytes[9 + square * 2] = end >> 8;
		}
		return bytes;
	}

	std::vector<Picture> PicturesIn(const GuestMemory& mem, Parts wanted, Parts* published = nullptr)
	{
		GuestMemory copy = mem;
		std::vector<Snapshot> shots = TexturesInMemory(GAME, wanted);
		CaptureMain(shots, copy.Bytes());
		Collector out;
		const Parts parts = PublishTextures(shots, out.Sink());
		if (published)
			*published = parts;
		return out.pictures;
	}
} // namespace

TEST(GamePanels, RatchetClank3)
{
	const GuestMemory good = Playing(1);
	const Frame f = good.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 7);
	EXPECT_EQ(f[Capacity], 12);
	EXPECT_EQ(f[Money], 1908);
	EXPECT_EQ(f[Experience], 110);
	EXPECT_EQ(f[ExperienceCap], 150);
	EXPECT_EQ(f[Facing], 61);
	EXPECT_EQ(f[Scene], 1);
	EXPECT_EQ(f[Unexplored], 8); // the bits set above
	const std::vector<ReadGun> expected = {{39, 1, 24, 30, 10}, {21, 2, 4, 10, 25}};
	EXPECT_EQ(GunsOf(f), expected);
	EXPECT_EQ(f[Selected], 0);

	ExpectRejected<u32>(good, GAME, 0x1d4b48, 4, "between two levels");
	ExpectRejected<u32>(good, GAME, 0x1d4b4c, 1, "a level is loading");
	ExpectRejected<u32>(good, GAME, 0x1d6674, 1, "leaving the level");
	ExpectRejected<s32>(good, GAME, 0x1d668c, 2, "a film");
	ExpectRejected<s32>(good, GAME, 0x1d668c, 3, "a menu");
	ExpectRejected<s32>(good, GAME, 0x1d6690, 3, "a menu about to open");
	ExpectRejected<s32>(good, GAME, 0x1d6694, 3, "a menu to come");
	ExpectRejected<u8>(good, GAME, 0x1a71c4, 1, "Clank");
	ExpectRejected<u8>(good, GAME, 0x1a71c4, 5, "Qwark");
	ExpectRejected<u32>(good, GAME, 0x1a71a4, 0x31, "in a vehicle");
	ExpectRejected<u32>(good, GAME, 0x1a71a4, 0x74, "not in the scene");
	ExpectRejected<s32>(good, GAME, 0x1a7430, 0, "dead");
	ExpectRejected<s32>(good, GAME, 0x1a7430, 13, "more health than fits");
	ExpectRejected<s32>(good, GAME, 0x142668, 1000, "too much health");
	ExpectRejected<s32>(good, GAME, 0x142660, -1, "a debt");
	ExpectRejected<u8>(good, GAME, ItemAt(39), 0, "a first weapon that is none");
	ExpectRejected<u16>(good, GAME, ItemAt(39) + 0x46, 41, "its second version somewhere else");
	ExpectRejected<u16>(good, GAME, ItemAt(40) + 0x48, 38, "a second version of something else");
	for (const u32 address : {0x1a4c60, 0x1a4c64, 0x1a4c68, 0x1a4c78})
	{
		ExpectRejected(good, GAME, address, NOT_A_NUMBER, "no place");
		ExpectRejected(good, GAME, address, 1e30f, "far away");
	}
	for (const u32 pointer : {0u, TABLE - 0x7e, 0x02000000u - 0x80, 0xffffff80u})
		ExpectRejected<u32>(good, GAME, 0x1d64f4, pointer, "a wild table");
}

TEST(GamePanels, RatchetClank3ShowsWhileTheQuickSelectIsOpen)
{
	GuestMemory mem = Playing(1);
	mem.Put<s32>(0x1d668c, 4);
	ExpectInvalid(mem, GAME, "half open");
	mem.Put<s32>(0x1d6694, 4);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
}

TEST(GamePanels, RatchetClank3ReadsTheSecondItemTable)
{
	GuestMemory mem = Playing(1);
	mem.Put<u32>(0x1d64f4, TABLE - 0x40);
	ExpectInvalid(mem, GAME, "the header of the other table");
	mem.Put<u32>(0x1d55e8, 1);
	EXPECT_EQ(mem.Read(GAME)[Weapons], 2);
	mem.Put<u32>(0x1d55e8, 2);
	ExpectInvalid(mem, GAME, "there is no third");
}

// The programs of the levels differ in where they keep things, so each row of the reader's table has to be right for its
// own level and wrong for all others.
TEST(GamePanels, RatchetClank3ReadsEachLevelByItsOwnRowOnly)
{
	for (const Row& row : ROWS)
	{
		SCOPED_TRACE(testing::Message() << "level " << row.number);
		const GuestMemory good = Playing(row.number);
		const Frame f = good.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Scene], row.number);
		EXPECT_EQ(f[Unexplored], row.has_map ? 8 : -1);

		GuestMemory mem = good;
		for (s32 other = -1; other < 60; other++)
		{
			mem.Put<s32>(LEVEL, other);
			if (other != row.number)
				ExpectInvalid(mem, GAME, "another level's number");
		}
		mem.Put<s32>(LEVEL, row.number);

		// The same words, a little beside the place in the row.
		for (const s32 by : {-0x60, -0x50, -0x40, -0x10, -8, -4, 4, 8, 0x10, 0x40, 0x50, 0x60})
		{
			for (u32 i = 0; i < 5; i++)
				mem.Put<u32>(row.map + i * 4, 0);
			PutDescription(mem, row, row.map + by);
			ExpectInvalid(mem, GAME, "a shifted description of the map");
			for (u32 i = 0; i < 5; i++)
				mem.Put<u32>(row.map + by + i * 4, 0);
			PutDescription(mem, row, row.map);
			ASSERT_EQ(mem.Read(GAME), f);

			mem.Put<u32>(0x1d64f4 + row.shift, 0);
			mem.Put<s32>(0x1d6690 + row.shift, 0);
			PutProgram(mem, row, row.shift + by);
			ExpectInvalid(mem, GAME, "the level's own words shifted");
			mem.Put<u32>(0x1d64f4 + row.shift + by, 0);
			mem.Put<s32>(0x1d6690 + row.shift + by, 0);
			PutProgram(mem, row, row.shift);
			ASSERT_EQ(mem.Read(GAME), f);
		}

		for (u32 i = 0; i < 5; i++)
		{
			for (const u32 wild : {2u, MAP_START + 4, 0x02000000u, 0xffffffffu})
				ExpectRejected<u32>(good, GAME, row.map + i * 4, wild, "a wild word in the description of the map");
			if (row.has_map)
				ExpectRejected<u32>(good, GAME, row.map + i * 4, 0, "a missing word in the description of the map");
		}
		for (const u32 shapes : {MAP_START + 0x200, MAP_START + 0x10000, 0x00400000u, 0x01fff000u})
		{
			mem.Put<u32>(row.map + 8, shapes);
			mem.Put<u32>(row.map + 12, shapes + 0x1000);
			ExpectInvalid(mem, GAME, "a map that does not lie behind its start, or is too large");
		}
	}
}

// Two places in the world on each map, and where they are on it. A level can have several maps in one picture, and picks
// one by the place itself or by the number of the part he is in.
TEST(GamePanels, RatchetClank3FindsThePlayerOnTheMap)
{
	struct Part
	{
		s32 level, area;
		float height;
		float from[2], to[2]; // east, north
		float from_pixel[2], to_pixel[2]; // from the left, from the top
	};
	constexpr Part parts[] = {
		{1, 0, 200, {364.91f, 90.91f}, {479.93f, 378.27f}, {326.0f, 501.0f}, {500.0f, 55.0f}},
		{1, 0, 200, {190.76f, 442.68f}, {229.74f, 410.28f}, {55.0f, 34.0f}, {115.0f, 84.0f}},
		{2, 0, 200, {410.66f, 496.6f}, {563.81f, 591.43f}, {65.0f, 185.0f}, {245.0f, 78.0f}},
		{2, 0, 200, {136.49f, 311.42f}, {199.79f, 188.23f}, {295.0f, 263.0f}, {390.0f, 455.0f}},
		{3, 0, 200, {550.34f, 303.99f}, {528.03f, 326.26f}, {175.0f, 425.0f}, {106.0f, 306.0f}},
		{3, 0, 200, {310.45f, 209.55f}, {421.55f, 98.45f}, {3.0f, 121.0f}, {213.0f, 328.0f}},
		{3, 0, 200, {64.68f, 165.56f}, {178.49f, 327.05f}, {228.0f, 380.0f}, {414.0f, 117.0f}},
		{4, 0, 200, {346.21f, 264.05f}, {506.24f, 205.5f}, {82.5f, 340.0f}, {435.5f, 468.5f}},
		{4, 1, 200, {203.39f, 317.52f}, {378.17f, 212.2f}, {21.0f, 8.5f}, {299.0f, 173.0f}},
		{4, 2, 200, {527.38f, 837.9f}, {478.08f, 899.1f}, {465.0f, 109.0f}, {402.5f, 35.0f}},
		{5, 0, 200, {470.85f, 140.22f}, {273.61f, 227.74f}, {454.0f, 480.0f}, {190.0f, 360.0f}},
		{6, 0, 200, {157.04f, 97.1f}, {221.67f, 224.39f}, {382.0f, 505.0f}, {482.0f, 282.0f}},
		{7, 0, 200, {461.83f, 238.23f}, {504.95f, 359.5f}, {159.0f, 498.0f}, {240.5f, 269.5f}},
		{7, 0, 100, {125.77f, 176.74f}, {161.79f, 129.5f}, {364.5f, 363.0f}, {431.0f, 457.0f}},
		{7, 0, 200, {462.21f, 790.23f}, {487.04f, 814.8f}, {393.0f, 211.5f}, {440.0f, 164.5f}},
		{8, 0, 200, {141.36f, 170.16f}, {545.27f, 344.96f}, {4.0f, 386.0f}, {447.0f, 194.0f}},
		{9, 0, 200, {210.55f, 834.59f}, {318.18f, 952.09f}, {170.0f, 472.0f}, {282.0f, 361.0f}},
		{9, 1, 200, {278.84f, 339.33f}, {171.53f, 298.16f}, {270.0f, 62.0f}, {212.0f, 82.0f}},
		{9, 2, 200, {941.87f, 509.04f}, {532.71f, 745.79f}, {461.0f, 348.0f}, {45.0f, 112.0f}},
		{10, 0, 200, {112.76f, 259.67f}, {270.62f, 179.87f}, {30.0f, 177.0f}, {338.0f, 327.0f}},
		{10, 1, 200, {213.07f, 53.55f}, {253.62f, 260.61f}, {423.0f, 505.0f}, {495.0f, 100.0f}},
		{12, 0, 200, {261.18f, 348.44f}, {178.25f, 185.62f}, {182.0f, 400.0f}, {331.0f, 114.0f}},
		{13, 0, 200, {395.16f, 285.79f}, {236.8f, 356.82f}, {335.0f, 286.0f}, {77.0f, 165.0f}},
		{14, 0, 200, {87.63f, 429.13f}, {368.19f, 305.47f}, {18.0f, 185.0f}, {470.0f, 385.0f}},
		{16, 0, 200, {365.21f, 300.3f}, {513.49f, 457.81f}, {185.0f, 482.0f}, {500.0f, 148.0f}},
		{17, 0, 200, {349.54f, 371.53f}, {587.2f, 545.08f}, {35.0f, 480.0f}, {483.0f, 150.0f}},
		{18, 0, 200, {693.23f, 169.02f}, {170.4f, 303.96f}, {462.0f, 305.0f}, {48.0f, 204.0f}},
		{19, 0, 200, {293.4f, 439.86f}, {514.05f, 176.03f}, {133.0f, 78.0f}, {406.0f, 401.0f}},
		{19, 1, 200, {373.54f, 49.57f}, {331.17f, 213.94f}, {359.0f, 291.0f}, {300.0f, 85.0f}},
		{20, 0, 200, {160.24f, 163.08f}, {337.95f, 364.97f}, {178.0f, 436.0f}, {370.0f, 215.0f}},
		{21, 0, 200, {87.51f, 512.82f}, {454.37f, 464.0f}, {7.0f, 263.5f}, {506.0f, 331.5f}},
		{21, 0, 200, {730.01f, 454.28f}, {720.02f, 464.0f}, {401.5f, 209.5f}, {383.0f, 192.0f}},
		{22, 0, 200, {381.95f, 408.85f}, {262.64f, 332.35f}, {505.0f, 150.0f}, {254.0f, 311.5f}},
		{26, 0, 200, {858.59f, 203.09f}, {652.34f, 475.32f}, {442.0f, 495.0f}, {72.0f, 15.0f}},
		{28, 0, 200, {365.62f, 249.35f}, {724.9f, 658.03f}, {129.0f, 404.0f}, {400.0f, 92.0f}},
		{29, 0, 200, {184.13f, 285.74f}, {316.14f, 477.89f}, {16.0f, 383.0f}, {238.0f, 67.0f}}};
	for (const Part& part : parts)
	{
		SCOPED_TRACE(testing::Message() << "level " << part.level << ", part " << part.area << ", east " << part.from[0]);
		GuestMemory mem = Playing(part.level);
		mem.Put<s32>(RowOf(part.level).map - 0x60, part.area);
		mem.Put(0x1a4c68, part.height);
		for (const auto& [place, pixel] : {std::pair(part.from, part.from_pixel), std::pair(part.to, part.to_pixel)})
		{
			mem.Put(0x1a4c60, place[0]);
			mem.Put(0x1a4c64, place[1]);
			const Frame f = mem.Read(GAME);
			EXPECT_NEAR(f[East], (pixel[0] - 256) * 100, 25);
			EXPECT_NEAR(f[North], (256 - pixel[1]) * 100, 25);
		}
	}
}

TEST(GamePanels, RatchetClank3KeepsThePlayerOnTheMap)
{
	GuestMemory mem = Playing(1);
	mem.Put(0x1a4c60, 9999.0f);
	mem.Put(0x1a4c64, -9999.0f);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[East], 25600);
	EXPECT_EQ(f[North], -25600);
	mem.Put(0x1a4c60, 301.0f);
	mem.Put(0x1a4c64, 9999.0f);
	EXPECT_EQ(mem.Read(GAME)[North], 25600);

	// Without a map there is no place on it, whatever the numbers are.
	f = Playing(11).Read(GAME);
	EXPECT_EQ(f[East], 0);
	EXPECT_EQ(f[Facing], 0);
}

TEST(GamePanels, RatchetClank3TurnsThePlayerWithTheMap)
{
	const std::pair<float, s32> turns[] = {{0.0f, 90}, {1.5708f, 0}, {3.1415f, 270}, {-3.1415f, 270}, {-1.5708f, 180}, {9.5f, 266}};
	for (const auto& [turn, degrees] : turns)
	{
		GuestMemory mem = Playing(1);
		mem.Put(0x1a4c78, turn);
		EXPECT_EQ(mem.Read(GAME)[Facing], degrees) << turn;
		mem = Playing(12); // has south at the top
		mem.Put(0x1a4c78, turn);
		EXPECT_EQ(mem.Read(GAME)[Facing], (degrees + 180) % 360) << turn;
	}
}

TEST(GamePanels, RatchetClank3ListsTheWeaponsInTheOrderOfTheMenu)
{
	GuestMemory mem = Playing(2);
	constexpr s32 menu[] = {39, 119, 47, 127, 55, 135, 71, 87, 111, 63, 103, 79, 95, 143, 151, 21, 17, 22, 19, 16};
	std::vector<ReadGun> expected;
	for (const s32 weapon : menu)
	{
		if (weapon != 39 && weapon != 21)
		{
			mem.Put<u8>(ItemAt(weapon), 1);
			mem.Put<u16>(ItemAt(weapon) + 0x8a, weapon);
			PutOwned(mem, weapon, weapon, weapon - 1, 0);
			expected.push_back({weapon, 1, weapon - 1, weapon, 100}); // nothing says what it takes to the next version
		}
		else
			expected.push_back(weapon == 39 ? ReadGun{39, 1, 24, 30, 10} : ReadGun{21, 2, 4, 10, 25});
	}
	mem.Put<u8>(0x142ca0 + 23, 1); // something he owns that is no weapon
	EXPECT_EQ(GunsOf(mem.Read(GAME)), expected);
	for (s32 i = 0; i < 20; i++)
	{
		mem.Put<u32>(0x1a5e08, menu[i]);
		EXPECT_EQ(mem.Read(GAME)[Selected], i);
		EXPECT_EQ(mem.Read(GAME)[Held], menu[i]);
	}
	mem.Put<u32>(0x1a5e08, 9);
	EXPECT_EQ(mem.Read(GAME)[Selected], -1) << "the wrench";
	EXPECT_EQ(mem.Read(GAME)[Held], 9);
	mem.Put<u32>(0x1a5e08, 198);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	EXPECT_EQ(mem.Read(GAME)[Held], 0) << "no such item";
}

TEST(GamePanels, RatchetClank3GivesNoHintOfAWeaponHeDoesNotOwn)
{
	GuestMemory mem = Playing(1);
	mem.Put<u8>(0x142ca0 + 21, 0);
	const std::vector<ReadGun> first = {{39, 1, 24, 30, 10}};
	EXPECT_EQ(GunsOf(mem.Read(GAME)), first);
	mem.Put<u8>(0x142ca0 + 39, 0);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Weapons], 0);
	EXPECT_EQ(f[Selected], -1);
	EXPECT_EQ(f[Points], 0);
}

TEST(GamePanels, RatchetClank3CountsExperienceWithinAVersion)
{
	GuestMemory mem = Playing(1);
	const auto percent = [&](s32 experience) {
		mem.Put<s32>(0x142de0 + 21 * 4, experience * 32);
		return GunsOf(mem.Read(GAME))[1].percent;
	};
	EXPECT_EQ(percent(399), 0) << "less than the version before took";
	EXPECT_EQ(percent(400), 0);
	EXPECT_EQ(percent(999), 99);
	EXPECT_EQ(percent(60000), 100);
	mem.Put<s32>(ItemAt(162) + 0x68, 0);
	EXPECT_EQ(percent(400), 100) << "the last version";

	mem.Put<s32>(0x142694, 0);
	EXPECT_EQ(mem.Read(GAME)[Experience], 0);
	mem.Put<s32>(0x142694, 9999 * 32);
	EXPECT_EQ(mem.Read(GAME)[Experience], 150);
	for (const s32 next : {150, 0}) // the last level of health
	{
		mem.Put<s32>(0x1a7494, next);
		EXPECT_EQ(mem.Read(GAME)[ExperienceCap], 0);
		EXPECT_EQ(mem.Read(GAME)[Experience], 0);
	}
}

TEST(GamePanels, RatchetClank3LeavesOutAWeaponThatDoesNotHoldTogether)
{
	const GuestMemory good = Playing(1);
	const auto left_out = [&](u32 address, auto value, const char* what) {
		GuestMemory mem = good;
		mem.Put(address, value);
		const Frame f = mem.Read(GAME);
		const std::vector<ReadGun> rest = {{39, 1, 24, 30, 10}};
		EXPECT_EQ(f[Valid], 1) << what;
		EXPECT_EQ(GunsOf(f), rest) << what;
	};
	left_out(0x1425c0 + 21, u8(0), "no version");
	left_out(0x1425c0 + 21, u8(200), "a version past the table");
	left_out(0x1425c0 + 21, u8(100), "a version that is no weapon");
	left_out(ItemAt(162) + 1, u8(8), "a ninth version");
	left_out(ItemAt(162) + 0x8a, u16(1000), "too many rounds");
	left_out(0x1427f0 + 21 * 4, s32(11), "more rounds than fit");
	left_out(0x1427f0 + 21 * 4, s32(-1), "less than none");
	left_out(0x142ca0 + 21, u8(7), "owned in no way the game knows");

	// One without rounds has none, whatever the count says.
	GuestMemory mem = good;
	mem.Put<u16>(ItemAt(162) + 0x8a, 0);
	const ReadGun endless = {21, 2, 0, 0, 25};
	EXPECT_EQ(GunsOf(mem.Read(GAME))[1], endless);
}

TEST(GamePanels, RatchetClank3sGaugesLeaveTheScreenInEachLevel)
{
	for (const Row& row : ROWS)
	{
		SCOPED_TRACE(testing::Message() << "level " << row.number);
		ExpectTheReaderDoesNotNotice(GAME, Playing(row.number).Bytes());
		GuestMemory mem = Playing(row.number);
		mem.Put<u32>(row.display, 0);
		for (const s32 by : {-0x80, -4, 4, 0x80})
			mem.Put(row.display + by, DISPLAY);
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ~0u, false)) << "a pointer beside the place in the row";
	}
}

TEST(GamePanels, RatchetClank3sGaugesHaveASwitchEach)
{
	for (const auto& [item, slot] : {std::pair(Item::Money, 5u), {Item::Weapon, 6u}, {Item::Health, 7u}})
	{
		GuestMemory mem = Playing(1), expected = Playing(1);
		expected.Put(Group(slot) + 0x14, 2.0f);
		expected.Put<u32>(Group(slot) + 100 + 0x4c, 1);
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), Bit(item), false));
		EXPECT_EQ(mem.Bytes(), expected.Bytes()) << slot;
	}
}

TEST(GamePanels, RatchetClank3sGaugesComeBackInAStateThatWasSavedWithoutThem)
{
	GuestMemory mem = Playing(1);
	const std::vector<u8> before = mem.Bytes();
	OwnDisplay display;
	display.Update(GAME, mem.Bytes(), ~0u, false);
	EXPECT_TRUE(AfterLoading().Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), before);

	// A new level has them again.
	display.Update(GAME, mem.Bytes(), ~0u, false);
	const std::vector<u8> without = mem.Bytes();
	mem.Bytes() = before;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ~0u, false));
	EXPECT_EQ(mem.Bytes(), without);
}

TEST(GamePanels, RatchetClank3sGaugesComeBackWithoutTheirList)
{
	ExpectItemsComeBackWithout(GAME, Playing(1).Bytes(), DISPLAY + 8, 0);
	ExpectNothingIsWrittenTo(GAME, Playing(1).Bytes(), DISPLAY + 8, {Group(5) + 0x2c, Group(6) + 0x2c, Group(7) + 0x2c});
}

TEST(GamePanels, RatchetClank3sDisplayIsLeftAloneWhenItLooksDifferent)
{
	const GuestMemory good = Playing(1);
	const auto expect_untouched = [&](u32 address, u32 value) {
		GuestMemory mem = good;
		mem.Put(address, value);
		const std::vector<u8> before = mem.Bytes();
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ~0u, false)) << std::hex << address << " " << value;
		EXPECT_EQ(mem.Bytes(), before);
	};
	for (const u32 wild : {0u, 2u, 0x01fffffcu, 0xfffffffcu})
	{
		expect_untouched(RowOf(1).display, wild);
		for (const u32 slot : {5u, 6u, 7u})
		{
			expect_untouched(DISPLAY + 0x50 + 4 * slot, wild);
			expect_untouched(Group(slot) + 0x2c, wild);
		}
	}
	for (u32 i = 0; i < 4; i++)
		expect_untouched(DISPLAY + i * 4, 0x3e800000);
	for (const u32 slot : {5u, 6u, 7u})
	{
		for (const u32 offset : {0x0u, 0x8u, 0x10u, 0x14u, 0x18u, 0x1cu, 100 + 0x48u, 100 + 0x4cu, 100 + 0x50u, 100 + 0x54u, 100 + 0x58u, 100 + 0x5cu})
			expect_untouched(Group(slot) + offset, 0x3e800000);
		expect_untouched(Group(slot) + 0xc, 0x1e0e);
		expect_untouched(Group(slot) + 0x14, 0x40000000); // only one of the two words
		expect_untouched(Group(slot) + 100 + 0x4c, 1);
	}
}

TEST(GamePanelArt, UnpacksTheMapOfRatchetClank3)
{
	// Broad shapes with holes in them, some squares of one piece and some with no two pixels alike.
	const auto piece = [](int x, int y) {
		if (x < 64 && y < 64)
			return (x + y) % 5;
		if ((x - 300) * (x - 300) + (y - 200) * (y - 200) < 10000)
			return 15;
		return x > 256 && y > 384 ? 1 : 0;
	};
	const auto unexplored = [&](int x, int y) { return piece(x, y) && (x * 3 + y) % 7 < 4; };
	const std::vector<u8> packed = PackMap(piece);
	ASSERT_LT(packed.size(), SHAPES - MAP);
	for (const s32 level : {1, 12, 29})
	{
		GuestMemory good = Playing(level);
		std::copy(packed.begin(), packed.end(), good.Bytes().begin() + MAP);
		std::fill_n(good.Bytes().begin() + UNEXPLORED, 512 * 512 / 8, 0);
		for (int i = 0; i < 512 * 512; i++)
			good.Bytes()[UNEXPLORED + i / 8] |= unexplored(i % 512, i / 512) << i % 8;

		Parts parts = 0;
		const std::vector<Picture> pictures = PicturesIn(good, AllParts(GAME), &parts);
		ASSERT_EQ(pictures.size(), 1u) << "the icons are not there";
		EXPECT_EQ(parts, FIRST_PART) << "the page asks for this part again";
		EXPECT_EQ(pictures[0].name, "area");
		ASSERT_EQ(pictures[0].pixels.size(), 512u * 512);
		for (int i = 0; i < 512 * 512; i++)
		{
			const int x = i % 512, y = i / 512;
			ASSERT_EQ(pictures[0].pixels[i], !piece(x, y) ? 0 : unexplored(x, y) ? 0xff808080 :
																				   0xffffffff)
			    << x << "," << y;
		}

		const auto refused = [&](u32 address, auto value, const char* what) {
			GuestMemory bad = good;
			bad.Put(address, value);
			EXPECT_TRUE(PicturesIn(bad, FIRST_PART).empty()) << what;
		};
		refused(MAP, u32(255), "fewer squares");
		refused(MAP + 4, u32(16), "smaller squares");
		refused(MAP_START, u16(511), "a square that ends before it starts");
		refused(MAP_START + 100, u16(0xffff), "a square that ends behind the data");
		refused(MAP_START + 510, u16(packed.size() - 8 - 3), "a last square that is cut short");
		refused(MAP_START + 510, u16(packed.size() - 8 + 3), "a last square that goes on past the picture");
		refused(MAP_START + 512, u8(packed[520] ^ 0x10), "a square of another size");
		refused(LEVEL, s32(3), "another level");
		refused(LEVEL, s32(11), "a level without a map");
		refused(RowOf(level).map + 12, u32(0x02000000), "a wild place");

		// All squares are whole here, but the last of them lie where the unexplored part should be.
		const u32 early = (MAP + static_cast<u32>(packed.size()) - 64) & ~15u;
		GuestMemory bad = good;
		bad.Put<u32>(RowOf(level).map + 8, early - 0x1000);
		bad.Put<u32>(RowOf(level).map + 12, early);
		EXPECT_EQ(bad.Read(GAME)[Valid], 1);
		EXPECT_TRUE(PicturesIn(bad, FIRST_PART).empty()) << "squares behind the data";
	}
	GuestMemory none = Playing(11);
	std::copy(packed.begin(), packed.end(), none.Bytes().begin() + MAP);
	EXPECT_TRUE(PicturesIn(none, FIRST_PART).empty()) << "a level without a map, and an old one still in memory";
}

TEST(GamePanelArt, TakesTheWeaponIconsOfRatchetClank3)
{
	constexpr Parts icons = ((1u << 20) - 1) * (FIRST_PART << 1);
	std::vector<Snapshot> shots = TexturesInMemory(GAME, icons);
	ASSERT_EQ(shots.size(), 20u);
	EXPECT_TRUE(NeedsGraphicsMemory(shots));
	for (size_t i = 0; i < shots.size(); i++)
	{
		Snapshot& shot = shots[i];
		SCOPED_TRACE(shot.texture.name);
		const bool high = shot.texture.layout == Layout::High;
		std::vector<u8> plane(32 * 32);
		for (size_t p = 0; p < plane.size(); p++)
			plane[p] = p * 7 + i;
		ForceChecksum(plane, shot.texture.pixel_crc);
		ASSERT_EQ(shot.pixels.size(), high ? plane.size() * 4 : plane.size());
		for (size_t p = 0; p < plane.size(); p++)
			shot.pixels[high ? p * 4 + 3 : p] = plane[p];
		ForceChecksum(shot.palette, shot.texture.palette_crc);
	}
	Collector out;
	EXPECT_EQ(PublishTextures(shots, out.Sink()), icons);
	std::vector<std::string> names, in_graphics;
	for (const Snapshot& shot : shots)
	{
		if (shot.texture.layout == Layout::High)
			in_graphics.push_back(shot.texture.name);
	}
	EXPECT_EQ(in_graphics, (std::vector<std::string>{"39", "47", "17", "22"}));
	for (const Picture& picture : out.pictures)
	{
		names.push_back(picture.name);
		EXPECT_EQ(picture.width, 32);
		EXPECT_EQ(picture.height, 32);
	}
	const std::vector<std::string> expected = {"39", "119", "47", "127", "55", "135", "71", "87", "111", "63", "103", "79", "95",
		"143", "151", "21", "17", "22", "19", "16"};
	EXPECT_EQ(names, expected);

	// A menu has put something else over one of them.
	const auto high = std::find_if(shots.begin(), shots.end(), [](const Snapshot& s) { return s.texture.layout == Layout::High; });
	high->pixels[3] ^= 1;
	EXPECT_EQ(PublishTextures(shots, out.Sink()), icons & ~high->part);
}

namespace
{
	/// What a game's numbers look like when they have come as a picture.
	std::vector<std::vector<float>> NumbersOf(const Picture& picture)
	{
		std::vector<std::vector<float>> rows(picture.height, std::vector<float>(picture.width / 2));
		for (size_t i = 0; i < picture.pixels.size() / 2; i++)
			rows[i / (picture.width / 2)][i % (picture.width / 2)] = std::bit_cast<float>(picture.pixels[2 * i] << 16 | (picture.pixels[2 * i + 1] & 0xffff));
		return rows;
	}

	const Picture* Find(const std::vector<Picture>& pictures, const std::string& name)
	{
		const auto it = std::ranges::find(pictures, name, &Picture::name);
		return it == pictures.end() ? nullptr : &*it;
	}

	constexpr Parts FONTS_PART = FIRST_PART << 21, PLATES_PART = FIRST_PART << 22, SIGNS_PART = FIRST_PART << 23;
	constexpr u32 RECORD_BYTES = 184 * 8, FONT_BYTES = RECORD_BYTES + 256 * 96 / 2;

	/// Both fonts, with a few letters in them and the right checksums.
	void PutFonts(GuestMemory& mem)
	{
		for (const auto& [records, pixels, crc] : {std::tuple(0x143e44u, 0x145ed0u, 0x6f1c0e2du), {0x14a244u, 0x14c2d0u, 0x8e5d1e32u}})
		{
			std::vector<u8> font(FONT_BYTES);
			const auto put = [&](u32 character, std::array<u8, 6> bytes, int width, int height) {
				std::copy(bytes.begin(), bytes.end(), font.begin() + character * 8);
				const u16 size = 0x6000 | width << 7 | height * 2;
				std::memcpy(&font[character * 8 + 6], &size, 2);
			};
			put(' ', {}, 6, 0);
			put('A', {0, 0, 124, 8, 46, 24}, 15, 11);
			put('/', {0, 0, 31, 14, 22, 24}, 8, 11);
			put(139, {0, 0, 7, 8, 74, 0xf8}, 15, 14); // reaches above the line
			font[RECORD_BYTES + 5 * 128 + 3] = 0xf3; // in the sixth row
			ForceChecksum(font, crc);
			std::copy_n(font.begin(), RECORD_BYTES, mem.Bytes().begin() + records);
			std::copy(font.begin() + RECORD_BYTES, font.end(), mem.Bytes().begin() + pixels);
		}
	}

	constexpr u32 LIBRARY = 0x1fbf090, MADE_SHAPES = 0x1fc0000, PLATES_CRC = 0xd64b14f1;

	/// The library with the six plates in it. The last corner of the last one is such that the checksum is right.
	void PutPlates(GuestMemory& mem)
	{
		mem.Put<u32>(LIBRARY + 0x18, 8);
		const auto corner = [](u32 end, s32 x, s32 y) { return end << 28 | (-y & 0x3fff) << 14 | (x & 0x3fff); };
		std::vector<u8> all;
		constexpr u32 numbers[] = {0x8d, 0x8c, 0x20, 0x1f, 0x24, 0x23};
		for (u32 i = 0; i < 6; i++)
		{
			const u32 shape = MADE_SHAPES + i * 0x100;
			mem.Put<u32>(LIBRARY + 0x1c + (i + 2) * 8, numbers[i]);
			mem.Put<u32>(LIBRARY + 0x20 + (i + 2) * 8, shape);
			std::vector<u32> words = {2 << 16 | 5, 0x03020100, 0x04040302, corner(1, -100 - s32(i), -50), corner(2, 100, -50), corner(2, 6143, 6144), corner(15, -6144, 7), corner(15, 3, 9)};
			mem.Put<u32>(shape + 0x10, shape + 0x40);
			mem.Put<u32>(shape + 0x14, shape + 0x20);
			mem.Put<u32>(shape + 0x20, 0xffffffff);
			std::vector<u8> bytes(words.size() * 4);
			std::memcpy(bytes.data(), words.data(), bytes.size());
			all.insert(all.end(), bytes.begin(), bytes.end());
			if (i == 5)
				ForceChecksum(all, PLATES_CRC);
			std::memcpy(words.data(), &all[all.size() - bytes.size()], bytes.size());
			mem.Put(shape, words[0]);
			for (u32 n = 0; n < 2; n++)
				mem.Put(shape + 0x24 + n * 4, words[1 + n]);
			for (u32 n = 0; n < 5; n++)
				mem.Put(shape + 0x40 + n * 4, words[3 + n]);
		}
	}
} // namespace

TEST(GamePanelArt, FindsTheLettersOfRatchetClank3)
{
	GuestMemory mem = Playing(1);
	PutFonts(mem);
	const std::vector<Picture> pictures = PicturesIn(mem, FONTS_PART);
	ASSERT_EQ(pictures.size(), 4u);
	for (const std::string name : {"wide", "narrow"})
	{
		SCOPED_TRACE(name);
		const Picture *const image = Find(pictures, name), *const table = Find(pictures, name + " letters");
		ASSERT_TRUE(image && table);
		EXPECT_EQ(image->width, 256);
		EXPECT_EQ(image->height, 96);
		EXPECT_EQ(image->pixels[5 * 256 + 6], 0x33ffffffu) << "the lower half of a byte comes first";
		EXPECT_EQ(image->pixels[5 * 256 + 7], 0xffffffffu);
		EXPECT_EQ(image->pixels[5 * 256 + 8], 0x00ffffffu);
		const auto rows = NumbersOf(*table);
		const auto letter = [&](float character) {
			const auto it = std::ranges::find_if(rows, [&](const auto& row) { return row[0] == character; });
			return it == rows.end() ? std::vector<float>{} : *it;
		};
		EXPECT_EQ(letter(' '), (std::vector<float>{' ', 0, 0, 0, 0, 0, 0, 6}));
		EXPECT_EQ(letter('A'), (std::vector<float>{'A', 124, 46, 15, 11, 0, 3, 15}));
		EXPECT_EQ(letter('/'), (std::vector<float>{'/', 31, 22, 8, 11, -0.75f, 3, 7.25f}));
		EXPECT_EQ(letter(0xc1), (std::vector<float>{0xc1, 7, 74, 15, 14, 0, -1, 15}));
		EXPECT_TRUE(letter(0).empty());
		EXPECT_TRUE(letter(127).empty());
		EXPECT_FALSE(letter(0x153).empty()) << "the last one";
		ASSERT_EQ(rows.size(), 149u);
		for (size_t i = 1; i < rows.size(); i++)
			EXPECT_LT(rows[i - 1][0], rows[i][0]) << "the game has them in the order of their codes";
	}
	mem.Put<u8>(0x14a244 + 65 * 8, 1);
	EXPECT_EQ(PicturesIn(mem, FONTS_PART).size(), 2u) << "a changed table";
	mem.Put<u8>(0x145ed0 + 700, 1);
	EXPECT_TRUE(PicturesIn(mem, FONTS_PART).empty()) << "a changed picture";
}

TEST(GamePanelArt, FindsThePlatesOfRatchetClank3)
{
	GuestMemory mem = Playing(1);
	EXPECT_TRUE(PicturesIn(mem, PLATES_PART).empty()) << "no library";
	PutPlates(mem);
	const std::vector<Picture> pictures = PicturesIn(mem, PLATES_PART);
	ASSERT_EQ(pictures.size(), 1u);
	EXPECT_EQ(pictures[0].name, "plates");
	const auto rows = NumbersOf(pictures[0]);
	ASSERT_EQ(rows.size(), 6u * 8);
	for (u32 plate = 0; plate < 5; plate++)
	{
		const auto expect = [&](u32 row, float end, float x, float y) { EXPECT_EQ(rows[plate * 8 + row], (std::vector<float>{float(plate), end, x, y})) << plate << " " << row; };
		expect(0, 0, -100 - float(plate), -50);
		expect(1, 1, 100, -50);
		expect(2, 1, 6143, 6144);
		expect(3, 0, -6144, 7);
		expect(4, 1, 6143, 6144);
		expect(6, 0, 3, 9);
		expect(7, 0, 3, 9);
	}

	const GuestMemory good = mem;
	const auto expect_none = [&](u32 address, u32 value, const char* what) {
		GuestMemory other = good;
		other.Put(address, value);
		EXPECT_TRUE(PicturesIn(other, PLATES_PART).empty()) << what;
	};
	expect_none(LIBRARY + 0x18, 7, "one of the six is missing");
	expect_none(MADE_SHAPES + 0x40, 0, "a changed corner");
	expect_none(MADE_SHAPES, 0xffffffff, "too many corners");
	for (const u32 wild : {0u, 0x01fffff0u, 0x02000000u, 0xfffffffcu})
	{
		expect_none(LIBRARY + 0x20 + 2 * 8, wild, "a wild shape");
		expect_none(MADE_SHAPES + 0x10, wild, "wild corners");
		expect_none(MADE_SHAPES + 0x14, wild, "wild pieces");
	}
	for (const auto& [counts, list] : {std::pair(0x0001ffffu, 0x10u), {0xffff0001u, 0x14u}})
	{
		GuestMemory other = good;
		other.Put(MADE_SHAPES, counts);
		other.Put(MADE_SHAPES + list, 0x01fff000u);
		EXPECT_TRUE(PicturesIn(other, PLATES_PART).empty()) << "more than there is memory";
	}
}

TEST(GamePanelArt, FindsTheDigitsAndTheBoltOfRatchetClank3)
{
	GuestMemory mem = Playing(1);
	constexpr u32 count = 11, bytes = 32 * 32;
	std::vector<u8> all;
	for (u32 i = 0; i < count; i++)
	{
		std::vector<u8> pixels = LinearPixels(32, 32, 8);
		pixels[0] = 100 + i;
		pixels[2] = 0;
		all.insert(all.end(), pixels.begin(), pixels.end());
	}
	for (u32 i = 0; i < count; i++)
	{
		std::vector<u8> palette = LinearPalette(8);
		palette[0] = 200 + i; // the red of the first colour
		all.insert(all.end(), palette.begin(), palette.end());
	}
	ForceChecksum(all, 0xbf2497e8);
	std::copy_n(all.begin(), count * bytes, mem.Bytes().begin() + 0x1f8a740);
	std::copy(all.begin() + count * bytes, all.end(), mem.Bytes().begin() + 0x1f5eb40);
	const std::vector<Picture> pictures = PicturesIn(mem, SIGNS_PART);
	ASSERT_EQ(pictures.size(), 2u);
	const Picture *const digits = Find(pictures, "digits"), *const bolt = Find(pictures, "bolt");
	ASSERT_TRUE(digits && bolt);
	EXPECT_EQ(bolt->width, 32);
	EXPECT_EQ(bolt->pixels[0], ArgbColour(110));
	EXPECT_EQ(bolt->pixels[2] >> 16 & 0xff, 210u);
	EXPECT_EQ(bolt->pixels[33], ArgbColour(IndexAt(1, 1, 8)));
	EXPECT_EQ(digits->width, 320);
	EXPECT_EQ(digits->height, 32);
	for (u32 i = 0; i < 10; i++)
	{
		EXPECT_EQ(digits->pixels[i * 32], ArgbColour(100 + i));
		EXPECT_EQ(digits->pixels[i * 32 + 2] >> 16 & 0xff, 200 + i);
		EXPECT_EQ(digits->pixels[320 + i * 32 + 1], ArgbColour(IndexAt(1, 1, 8)));
	}
	mem.Put<u8>(0x1f8a740 + 5000, mem.Bytes()[0x1f8a740 + 5000] ^ 1);
	EXPECT_TRUE(PicturesIn(mem, SIGNS_PART).empty());
}

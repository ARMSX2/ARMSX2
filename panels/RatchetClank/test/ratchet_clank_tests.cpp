// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The panel of the first Ratchet & Clank.

#include "GamePanels/RatchetLayout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <array>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::RatchetClank;
	constexpr u32 LEVEL = 0x15ed84, WEAPON = 0x141660, WHO = 0x1413f4;
	constexpr u32 MAP = 0x01000000, UNEXPLORED = 0x01010000, CATALOGUE = 0x01100000, PICTURES = 0x01200000;
	constexpr u32 FIRST_PART = DISC_PART << 1;
	constexpr s32 WEAPONS[] = {10, 16, 15, 20, 17, 14, 9, 11, 18, 13, 25, 24, 19, 21, 23};

	/// How much higher the tables of each level are, and how its map lies in the world, all as in the game.
	struct Row
	{
		u32 shift;
		float map[4];
	};
	constexpr Row ROWS[] = {
		{0, {-118.188f, 1.413684f, 538.9169f, -1.417464f}},
		{0x480, {-22.90208f, 1.640557f, 516.0482f, -1.614256f}},
		{0x600, {-60.1167f, 1.723728f, 587.268f, -1.731959f}},
		{0x100, {-44.12982f, 1.28453f, 602.1067f, -1.286934f}},
		{0x180, {-160.3529f, 1.805986f, 619.1041f, -1.770833f}},
		{0x480, {-241.8357f, 1.680885f, 659.9492f, -1.673321f}},
		{0x780, {-152.4628f, 1.390257f, 621.621f, -1.389784f}},
		{0x80, {-33.41351f, 1.121542f, 560.4266f, -1.12539f}},
		{0x800, {-158.2645f, 1.571588f, 534.2384f, -1.561022f}},
		{0x180, {-180.3021f, 1.618575f, 717.7188f, -1.647556f}},
		{0x480, {-161.6694f, 1.667652f, 655.6058f, -1.691078f}},
		{0xa00, {-620.2992f, 1.70766f, 1151.922f, -1.747212f}},
		{0x480, {-202.9039f, 1.611887f, 904.373f, -1.608466f}},
		{0x300, {-569.6212f, 1.595049f, 1075.609f, -1.59687f}},
		{0x700, {-74.06628f, 1.45079f, 550.8635f, -1.452491f}},
		{0x600, {-114.9218f, 1.43975f, 566.8583f, -1.422776f}},
		{0x480, {-72.04633f, 1.471202f, 554.8529f, -1.468998f}},
		{0x900, {-260.3862f, 1.012349f, 662.0416f, -1.012081f}},
		{0xa00, {-400.5007f, 1.413684f, 1265.084f, -1.417464f}},
	};

	constexpr u32 Slot(s32 level, u32 slot) { return 0x17dc50 + ROWS[level].shift + slot * 0x90; }

	void PutSlot(GuestMemory& mem, s32 level, u32 slot, u32 id, u32 value, u32 x, u32 y)
	{
		mem.Put(Slot(level, slot) + 0x20, id);
		mem.Put(Slot(level, slot) + 0x2c, value);
		mem.Put(Slot(level, slot) + 0x50, x);
		mem.Put(Slot(level, slot) + 0x54, y);
	}

	/// The tables of one level, `by` beside where they belong.
	void PutTables(GuestMemory& mem, s32 level, s32 by = 0)
	{
		const u32 shift = ROWS[level].shift + by;
		const u32 map[] = {MAP + 8, MAP + 8, MAP + 0x8000, UNEXPLORED, 1};
		for (u32 i = 0; i < 5; i++)
			mem.Put(0x1841f0 + shift + i * 4, map[i]);
		for (u32 i = 0; i < 4; i++)
			mem.Put(0x182a70 + shift + level * 16 + i * 4, ROWS[level].map[i]);
		constexpr std::pair<u32, u16> most[] = {{10, 40}, {11, 20}, {13, 20}, {15, 200}, {16, 240}, {17, 50}, {19, 240}, {20, 10}, {23, 50}, {24, 10}, {25, 20}};
		for (const auto& [item, rounds] : most)
			mem.Put(0x1c40b0 + shift + item * 24 + 14, rounds);
		for (const u32 table : {0x1c, 0x20, 0x24, 0x28})
			mem.Put(0x17e4d8 + shift + table, CATALOGUE + (table - 0x1c) * 0x1000);
	}

	/// Playing with two weapons, the Blaster chosen.
	GuestMemory Playing(s32 level)
	{
		GuestMemory mem;
		mem.Put(LEVEL, level);
		mem.Put<u32>(MAP, 256);
		mem.Put<u32>(MAP + 4, 32);
		PutTables(mem, level);
		PutSlot(mem, level, 0, 0xea60 + 15, 0x13d428 + 15 * 4, 20, 15);
		PutSlot(mem, level, 1, 0x7535, 0x1415f8, 256, 32);
		PutSlot(mem, level, 2, 0x754e, 0x15ed98, 492, 15);
		mem.Put<s32>(0x1415f8, 3);
		mem.Put<s32>(0x1415fc, 4);
		mem.Put<s32>(0x15eda0, 5);
		mem.Put<s32>(0x15ed98, 12345);
		mem.Put<u32>(WEAPON, 15);
		for (const s32 item : {2, 10, 12, 15})
			mem.Put<u8>(0x13d4c0 + item, 1);
		mem.Put<s32>(0x13d428 + 10 * 4, 8);
		mem.Put<s32>(0x13d428 + 15 * 4, 143);
		mem.Put(0x13f3d0, 200.0f);
		mem.Put(0x13f3d4, 180.0f);
		mem.Put(0x13f3e8, 0.5f);
		mem.Put<u32>(UNEXPLORED, 0x00010203);
		mem.Put<u8>(UNEXPLORED + 0x7fff, 0xf0);
		return mem;
	}

	struct ReadWeapon
	{
		s32 number, left, most;

		bool operator==(const ReadWeapon&) const = default;
	};
	std::vector<ReadWeapon> WeaponsOf(const Frame& f)
	{
		std::vector<ReadWeapon> weapons;
		for (s32 i = 0; i < f[Weapons]; i++)
		{
			const u32 rounds = f[Points + i * GUN_SIZE];
			weapons.push_back({f[Points + i * GUN_SIZE + 1] >> 16, s32(rounds >> 16), s32(rounds & 0xffff)});
		}
		return weapons;
	}

	/// The pictures of the interface as the game describes them: a group for each, with this many pictures in it.
	struct InterfacePicture
	{
		const char* name;
		u32 group, number;
		u32 pixel_crc, palette_crc;
	};
	std::vector<InterfacePicture> Interface()
	{
		std::vector<InterfacePicture> all;
		constexpr std::pair<const char*, u32> icons[] = {{"9", 0x06e8cdf4}, {"10", 0xecb3f7ec}, {"11", 0x164bdaa7}, {"12", 0x2eefd01b}, {"13", 0xf93b0a17},
			{"14", 0xa33950e3}, {"15", 0xec9be72e}, {"16", 0x3fb8b80d}, {"17", 0x074cfac4}, {"18", 0x3cff7750}, {"19", 0x0d5bb36d}, {"20", 0x9a1ca94a},
			{"21", 0x3749937c}, {"22", 0x5d9d3495}, {"23", 0x04d3eb10}, {"24", 0x5933383b}, {"25", 0x8f463e61}, {"26", 0xcf533997}, {"27", 0xe44782a2},
			{"31", 0x42974304}, {"32", 0x3b631e4a}};
		for (const auto& [name, crc] : icons)
			all.push_back({name, 0xea60u + std::atoi(name), 1, crc, 0x1857c86b});
		constexpr std::pair<const char*, u32> rounds[] = {{"rounds10", 0xaec442f1}, {"rounds11", 0x76053b3e}, {"rounds13", 0xb95cf6df},
			{"rounds15", 0xdbd55784}, {"rounds16", 0xc55ff33b}, {"rounds17", 0x6b0b820e}, {"rounds19", 0x921069fa}, {"rounds20", 0xbe90480a},
			{"rounds23", 0x72078d7f}, {"rounds24", 0x1bbdba14}, {"rounds25", 0x091921da}};
		for (const auto& [name, crc] : rounds)
			all.push_back({name, 0xea60u + std::atoi(name + 6), 3, crc, 0xa7c4cd9d});
		all.push_back({"full", 0x7536, 0, 0x92326d4f, 0xd65c2e3f});
		all.push_back({"empty", 0x7536, 30, 0xa002e77b, 0xd65c2e3f});
		all.push_back({"bolt", 0x754f, 9, 0x70fe7673, 0x3e34f8ec});
		return all;
	}

	/// All of them in main memory. Each has made-up pixels that only their checksum tells from the game's.
	void PutPictures(GuestMemory& mem)
	{
		const std::vector<InterfacePicture> all = Interface();
		std::vector<std::pair<u32, u32>> groups; // number and first picture
		for (u32 i = 0; i < all.size(); i++)
		{
			const auto known = std::find_if(groups.begin(), groups.end(), [&](const auto& g) { return g.first == all[i].group; });
			const u32 group = known - groups.begin(), first = group * 40;
			if (known == groups.end())
				groups.emplace_back(all[i].group, first);
			mem.Put<u16>(CATALOGUE + group * 8, all[i].group);
			mem.Put<u16>(CATALOGUE + group * 8 + 2, 31);
			mem.Put<u16>(CATALOGUE + group * 8 + 4, first);
			const u32 pixels = PICTURES + i * 0x800, palette = pixels + 0x400;
			mem.Put<u16>(CATALOGUE + 0x4000 + (first + all[i].number) * 4, i + 100); // the palette
			mem.Put<u16>(CATALOGUE + 0x4000 + (first + all[i].number) * 4 + 2, i);
			mem.Put<u32>(CATALOGUE + 0x8000 + i * 8, pixels | 0x80000000);
			mem.Put<u16>(CATALOGUE + 0x8000 + i * 8 + 6, 0x0505);
			mem.Put<u32>(CATALOGUE + 0xc000 + (i + 100) * 8, palette | 0x80000000);
			std::fill_n(mem.Bytes().begin() + pixels, 0x800, u8(i));
			ForceChecksum(std::span(mem.Bytes()).subspan(pixels, 0x400), all[i].pixel_crc);
			ForceChecksum(std::span(mem.Bytes()).subspan(palette, 0x400), all[i].palette_crc);
		}
		mem.Put<u16>(CATALOGUE + groups.size() * 8, 0xffff);
	}

	std::vector<std::string> NamesIn(const GuestMemory& mem, u32 wanted, std::span<const u8> graphics = {})
	{
		GuestMemory copy = mem;
		std::vector<Snapshot> shots = TexturesInMemory(GAME, wanted);
		CaptureMain(shots, copy.Bytes());
		if (!graphics.empty())
			CaptureGraphics(shots, graphics);
		Collector out;
		PublishTextures(shots, out.Sink());
		std::vector<std::string> names;
		for (const Picture& picture : out.pictures)
			names.push_back(picture.name);
		std::sort(names.begin(), names.end());
		return names;
	}
} // namespace

TEST(GamePanels, RatchetClank)
{
	const GuestMemory good = Playing(1);
	const Frame f = good.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 3);
	EXPECT_EQ(f[Capacity], 5);
	EXPECT_EQ(f[Money], 12345);
	EXPECT_EQ(f[Facing], 61);
	EXPECT_EQ(f[Scene], 1);
	EXPECT_EQ(f[Unexplored], 8); // the bits set above
	EXPECT_EQ(f[Held], 15);
	EXPECT_EQ(f[Selected], 1);
	const std::vector<ReadWeapon> expected = {{10, 8, 40}, {15, 143, 200}};
	EXPECT_EQ(WeaponsOf(f), expected);

	ExpectRejected<u32>(good, GAME, 0x15f5c4, 2, "a film");
	ExpectRejected<u32>(good, GAME, 0x15f5c4, 3, "a menu");
	ExpectRejected<u32>(good, GAME, 0x15f5c4, 6, "on the way");
	ExpectRejected<u32>(good, GAME, 0x15f5d8, 1, "leaving the level");
	ExpectRejected<u8>(good, GAME, WHO, 2, "someone without a health");
	ExpectRejected<u32>(good, GAME, 0x1413d4, 0x32, "a state without a display");
	ExpectRejected<s32>(good, GAME, 0x1415f8, 0, "dead");
	ExpectRejected<s32>(good, GAME, 0x1415f8, 6, "more health than fits");
	ExpectRejected<s32>(good, GAME, 0x15eda0, 9, "too much health");
	ExpectRejected<s32>(good, GAME, 0x15ed98, -1, "a debt");
	ExpectRejected<s32>(good, GAME, 0x15ed98, 10000000, "too many bolts");
	ExpectRejected<u32>(good, GAME, MAP, 255, "no map");
	ExpectRejected<u32>(good, GAME, MAP + 4, 31, "no map");
	for (const u32 address : {0x13f3d0, 0x13f3d4, 0x13f3e8})
	{
		ExpectRejected(good, GAME, address, NOT_A_NUMBER, "no place");
		ExpectRejected(good, GAME, address, 1e30f, "far away");
	}
	for (u32 i = 0; i < 4; i++)
	{
		ExpectRejected(good, GAME, 0x182a70 + 0x480 + 16 + i * 4, NOT_A_NUMBER, "no scale");
		ExpectRejected(good, GAME, 0x182a70 + 0x480 + 16 + i * 4, i == 1 ? -1.0f : i == 3 ? 1.0f : 1e6f, "a wild scale");
	}
}

TEST(GamePanels, RatchetClankReadsClankOnHisOwn)
{
	GuestMemory mem = Playing(10);
	mem.Put<u8>(WHO, 1);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 3);
	EXPECT_EQ(f[Capacity], 4);
	EXPECT_EQ(f[Held], 0);
	EXPECT_EQ(f[Selected], -1);
	EXPECT_EQ(f[Weapons], 0);
	EXPECT_EQ(f[Points], 0);
}

// The levels differ in where they keep their tables, so each row has to be right for its own level and wrong for the others.
TEST(GamePanels, RatchetClankReadsEachLevelByItsOwnRowOnly)
{
	for (s32 level = 0; level < s32(std::size(ROWS)); level++)
	{
		SCOPED_TRACE(testing::Message() << "level " << level);
		const GuestMemory good = Playing(level);
		const Frame f = good.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Scene], level);
		for (s32 other = -1; other < 40; other++)
		{
			if (other < 0 || other >= s32(std::size(ROWS)) || ROWS[other].shift != ROWS[level].shift)
				ExpectRejected(good, GAME, LEVEL, other, "another level's number");
		}
		const u32 map = 0x1841f0 + ROWS[level].shift;
		for (const u32 wild : {0u, 2u, MAP + 12, 0x02000000u, 0xffffffffu})
		{
			ExpectRejected(good, GAME, map, wild, "a wild map");
			ExpectRejected(good, GAME, map + 4, wild, "a wild second map");
		}
		for (const u32 wild : {0u, 0x01ff8004u, 0xffffffffu})
			ExpectRejected(good, GAME, map + 12, wild, "a wild word for what he has seen");
		ExpectRejected<u16>(good, GAME, 0x1c40b0 + ROWS[level].shift + 10 * 24 + 14, 41, "another table of items");
	}
}

// Where he stood in the game on some of the maps, and where the game's own map had him.
TEST(GamePanels, RatchetClankFindsThePlayerOnTheMap)
{
	for (s32 level = 0; level < s32(std::size(ROWS)); level++)
	{
		SCOPED_TRACE(testing::Message() << "level " << level);
		const auto& [u0, u, v0, v] = ROWS[level].map;
		for (const auto& [x, y] : {std::pair(100.0f, 50.0f), {400.0f, 300.0f}})
		{
			GuestMemory mem = Playing(level);
			mem.Put(0x13f3d0, (x - u0) / u);
			mem.Put(0x13f3d4, (y - v0) / v);
			const Frame f = mem.Read(GAME);
			EXPECT_NEAR(f[East], (x - 256) * 100, 2);
			EXPECT_NEAR(f[North], (256 - y) * 100, 2);
		}
	}
}

TEST(GamePanels, RatchetClankTurnsTheSecondPartOfTheStation)
{
	const auto& [u0, u, v0, v] = ROWS[6].map;
	GuestMemory mem = Playing(6);
	mem.Put<u32>(0x15fdf8, 1);
	mem.Put(0x13f3d0, (740 - 200) / u);
	mem.Put(0x13f3d4, (300 - 1053) / v);
	mem.Put(0x13f3e8, 0.0f);
	const Frame f = mem.Read(GAME);
	EXPECT_NEAR(f[East], 4400, 2);
	EXPECT_NEAR(f[North], 5600, 2);
	EXPECT_EQ(f[Facing], 0);

	// No other level has one, whatever the word is there.
	mem = Playing(7);
	const Frame before = mem.Read(GAME);
	mem.Put<u32>(0x15fdf8, 1);
	EXPECT_EQ(mem.Read(GAME), before);
}

TEST(GamePanels, RatchetClankKeepsThePlayerOnTheMap)
{
	GuestMemory mem = Playing(1);
	mem.Put(0x13f3d0, 9999.0f);
	mem.Put(0x13f3d4, -9999.0f);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[East], 25600);
	EXPECT_EQ(f[North], -25600);
	mem.Put(0x13f3d0, -9999.0f);
	mem.Put(0x13f3d4, 9999.0f);
	f = mem.Read(GAME);
	EXPECT_EQ(f[East], -25600);
	EXPECT_EQ(f[North], 25600);
}

TEST(GamePanels, RatchetClankCountsTheTurnFromTheTop)
{
	const std::pair<float, s32> turns[] = {{0.0f, 90}, {1.5708f, 0}, {3.1415f, 270}, {-3.1415f, 270}, {-1.5708f, 180}, {9.5f, 266}};
	for (const auto& [turn, degrees] : turns)
	{
		GuestMemory mem = Playing(1);
		mem.Put(0x13f3e8, turn);
		EXPECT_EQ(mem.Read(GAME)[Facing], degrees) << turn;
	}
}

TEST(GamePanels, RatchetClankListsTheWeaponsInTheOrderOfTheMenu)
{
	GuestMemory mem = Playing(3);
	std::vector<ReadWeapon> expected;
	for (const s32 weapon : WEAPONS)
	{
		mem.Put<u8>(0x13d4c0 + weapon, 1);
		mem.Put<s32>(0x13d428 + weapon * 4, weapon == 20 || weapon == 24 ? 7 : weapon - 5);
		u16 most;
		std::memcpy(&most, &mem.Bytes()[0x1c40b0 + 0x100 + weapon * 24 + 14], 2);
		expected.push_back({weapon, most ? (weapon == 20 || weapon == 24 ? 7 : weapon - 5) : 0, most});
	}
	EXPECT_EQ(WeaponsOf(mem.Read(GAME)), expected);
	for (s32 i = 0; i < s32(std::size(WEAPONS)); i++)
	{
		mem.Put<u32>(WEAPON, WEAPONS[i]);
		EXPECT_EQ(mem.Read(GAME)[Selected], i);
		EXPECT_EQ(mem.Read(GAME)[Held], WEAPONS[i]);
	}
	mem.Put<u32>(WEAPON, 12);
	EXPECT_EQ(mem.Read(GAME)[Selected], -1) << "a gadget";
	EXPECT_EQ(mem.Read(GAME)[Held], 12);
	mem.Put<u32>(WEAPON, 40);
	EXPECT_EQ(mem.Read(GAME)[Held], 0) << "no such item";
}

TEST(GamePanels, RatchetClankLeavesOutAWeaponThatDoesNotHoldTogether)
{
	const GuestMemory good = Playing(1);
	const auto left_out = [&](u32 address, auto value, const char* what) {
		GuestMemory mem = good;
		mem.Put(address, value);
		const std::vector<ReadWeapon> rest = {{10, 8, 40}};
		EXPECT_EQ(mem.Read(GAME)[Valid], 1) << what;
		EXPECT_EQ(WeaponsOf(mem.Read(GAME)), rest) << what;
	};
	left_out(0x13d4c0 + 15, u8(0), "not his");
	left_out(0x13d4c0 + 15, u8(7), "his in no way the game knows");
	left_out(0x13d428 + 15 * 4, s32(201), "more rounds than fit");
	left_out(0x13d428 + 15 * 4, s32(-1), "less than none");
	left_out(0x1c40b0 + 0x480 + 15 * 24 + 14, u16(1000), "too many rounds");
}

TEST(GamePanels, RatchetClanksGaugesLeaveTheScreenInEachLevel)
{
	for (s32 level = 0; level < s32(std::size(ROWS)); level++)
	{
		SCOPED_TRACE(testing::Message() << "level " << level);
		ExpectTheReaderDoesNotNotice(GAME, Playing(level).Bytes());
	}
}

TEST(GamePanels, RatchetClanksGaugesHaveASwitchEach)
{
	for (const auto& [item, slot] : {std::pair(Item::Weapon, 0u), {Item::Health, 1u}, {Item::Money, 2u}})
	{
		GuestMemory mem = Playing(1), expected = Playing(1);
		expected.Put<u32>(Slot(1, slot) + 0x50, 1024);
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), Bit(item), false));
		EXPECT_EQ(mem.Bytes(), expected.Bytes()) << slot;

		// It comes back in a state that was saved without it.
		EXPECT_TRUE(AfterLoading().Update(GAME, mem.Bytes(), 0, false));
		EXPECT_EQ(mem.Bytes(), Playing(1).Bytes());
	}
}

// The Suck Cannon has a gauge of its own, which the panel does not draw. The game puts it into the slot where the rounds were.
TEST(GamePanels, RatchetClankShowsAnotherGaugeAfterAWeapons)
{
	constexpr u32 drawn = ~Bit(Item::Other);
	for (const u32 slot : {0u, 1u, 2u})
	{
		SCOPED_TRACE(slot);
		GuestMemory mem = Playing(1);
		u32 gauge, value;
		std::memcpy(&gauge, &mem.Bytes()[Slot(1, slot) + 0x20], 4);
		std::memcpy(&value, &mem.Bytes()[Slot(1, slot) + 0x2c], 4);
		OwnDisplay display;
		ASSERT_TRUE(display.Update(GAME, mem.Bytes(), drawn, false));
		const std::vector<u8> hidden = mem.Bytes();

		mem.Put<u32>(Slot(1, slot) + 0x20, 0xea60 + 9);
		mem.Put<u32>(Slot(1, slot) + 0x2c, 0x13d400);
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), drawn, false));
		GuestMemory other = Playing(1);
		for (const u32 rest : {0u, 1u, 2u})
			other.Put<u32>(Slot(1, rest) + 0x50, rest == slot ? (slot == 0 ? 20 : slot == 1 ? 256 : 492) : 1024);
		other.Put<u32>(Slot(1, slot) + 0x20, 0xea60 + 9);
		other.Put<u32>(Slot(1, slot) + 0x2c, 0x13d400);
		EXPECT_EQ(mem.Bytes(), other.Bytes());
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), drawn, false)) << "it stays";

		mem.Put(Slot(1, slot) + 0x20, gauge);
		mem.Put(Slot(1, slot) + 0x2c, value);
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), drawn, false));
		EXPECT_EQ(mem.Bytes(), hidden) << "and back to the weapon";
	}
}

TEST(GamePanels, RatchetClanksEmptySlotsAreTakenOffToo)
{
	GuestMemory mem = Playing(1);
	for (const u32 slot : {0u, 1u, 2u})
	{
		mem.Put<u32>(Slot(1, slot) + 0x20, 0xffff);
		mem.Put<u32>(Slot(1, slot) + 0x2c, 0);
	}
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false));
	for (const u32 slot : {0u, 1u, 2u})
		EXPECT_EQ(mem.Bytes()[Slot(1, slot) + 0x51], 4) << slot;
}

TEST(GamePanels, RatchetClanksDisplayIsLeftAloneWhenItLooksDifferent)
{
	const GuestMemory good = Playing(1);
	const auto changes = [&](u32 address, u32 value) {
		GuestMemory mem = good;
		mem.Put(address, value);
		const std::vector<u8> before = mem.Bytes();
		OwnDisplay display;
		display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false);
		s32 count = 0;
		for (u32 i = 0; i < before.size(); i += 4)
			count += std::memcmp(&before[i], &mem.Bytes()[i], 4) != 0;
		return count;
	};
	for (const u32 slot : {0u, 1u, 2u})
	{
		EXPECT_EQ(changes(Slot(1, slot) + 0x50, 21), 0) << "another place";
		EXPECT_EQ(changes(Slot(1, slot) + 0x54, 16), 0) << "another height";
		EXPECT_EQ(changes(Slot(1, slot) + 0x2c, 0x13d400), 2) << "another gauge in the slot";
	}
	EXPECT_EQ(changes(Slot(1, 0) + 0x20, 0xea60 + 16), 2) << "a gauge that is not of this weapon";
	EXPECT_EQ(changes(MAP, 0), 0) << "no level";
	EXPECT_EQ(changes(LEVEL, 19), 0) << "no level";
}

TEST(GamePanelArt, UnpacksTheMapOfRatchetClank)
{
	// Each square has ground in its upper half, up to a column of its own, and in its last pixel.
	GuestMemory good = Playing(2);
	std::vector<u8>& bytes = good.Bytes();
	std::fill_n(bytes.begin() + UNEXPLORED, 512 * 512 / 8, 0);
	const auto ground = [](int x, int y) { return (x % 32 < y / 32 + 1 && y % 32 < 16) || (x % 32 == 31 && y % 32 == 31); };
	u32 end = 8 + 512;
	for (int square = 0; square < 256; square++)
	{
		std::vector<u32> runs;
		const auto at = [&](int i) { return ground(square % 16 * 32 + i % 32, square / 16 * 32 + i / 32) ? 1 + square % 15 : 0; };
		for (int i = 0; i < 1024;)
		{
			int length = 1;
			while (length < 256 && i + length < 1024 && at(i + length) == at(i))
				length++;
			runs.push_back(at(i) | (length & 255) << 4);
			i += length;
		}
		ASSERT_LT(end + runs.size() * 2, 0x4000u);
		for (size_t i = 0; i < runs.size(); i += 2)
		{
			const u32 two = runs[i] | (i + 1 < runs.size() ? runs[i + 1] << 12 : 0);
			for (int k = 0; k < (i + 1 < runs.size() ? 3 : 2); k++)
				bytes[MAP + end++] = two >> k * 8;
		}
		good.Put<u16>(MAP + 8 + square * 2, end - 8);
	}
	for (int i = 0; i < 512 * 512; i += 3)
		bytes[UNEXPLORED + i / 8] |= 1 << i % 8;

	const auto pictures = [](const GuestMemory& mem) {
		GuestMemory copy = mem;
		std::vector<Snapshot> shots = TexturesInMemory(GAME, FIRST_PART);
		CaptureMain(shots, copy.Bytes());
		Collector out;
		PublishTextures(shots, out.Sink());
		return out.pictures;
	};
	const std::vector<Picture> drawn = pictures(good);
	ASSERT_EQ(drawn.size(), 1u);
	EXPECT_EQ(drawn[0].name, "area");
	EXPECT_EQ(drawn[0].width, 512);
	EXPECT_EQ(drawn[0].height, 512);
	int wrong = 0;
	for (int i = 0; i < 512 * 512; i++)
		wrong += drawn[0].pixels[i] != (!ground(i % 512, i / 512) ? 0 : i % 3 ? 0xffffffff : 0xff808080);
	EXPECT_EQ(wrong, 0);

	for (const u16 wild : {u16(0), u16(0xffff), u16(end - 9)})
	{
		GuestMemory mem = good;
		mem.Put<u16>(MAP + 8 + 100 * 2, wild);
		EXPECT_TRUE(pictures(mem).empty()) << wild;
	}
	GuestMemory mem = good;
	mem.Bytes()[MAP + 8 + 512] ^= 0x10; // the first run is longer
	EXPECT_TRUE(pictures(mem).empty());
	mem = good;
	const u8* before = &mem.Bytes()[MAP + 8 + 39 * 2];
	mem.Bytes()[MAP + 8 + (before[0] | before[1] << 8)] ^= 0x10; // one of 3 pixels has 2
	EXPECT_TRUE(pictures(mem).empty());
}

TEST(GamePanelArt, FindsThePicturesOfRatchetClankByTheGamesCatalogue)
{
	std::vector<std::string> all;
	for (const InterfacePicture& wanted : Interface())
		all.push_back(wanted.name);
	std::sort(all.begin(), all.end());
	const u32 parts = AllParts(GAME) & ~FIRST_PART;
	for (const s32 level : {0, 6, 18})
	{
		GuestMemory good = Playing(level);
		PutPictures(good);
		EXPECT_EQ(NamesIn(good, parts), all) << level;
	}

	GuestMemory good = Playing(0);
	PutPictures(good);
	const std::vector<InterfacePicture> wanted = Interface();
	const auto index = [&](const char* name) {
		return u32(std::find_if(wanted.begin(), wanted.end(), [&](const InterfacePicture& w) { return !std::strcmp(w.name, name); }) - wanted.begin());
	};
	const auto lost = [&](const GuestMemory& mem) { return all.size() - NamesIn(mem, parts).size(); };
	GuestMemory mem = good;
	mem.Bytes()[PICTURES + index("full") * 0x800 + 5] ^= 1;
	EXPECT_EQ(lost(mem), 1u) << "other pixels";
	mem = good;
	mem.Bytes()[PICTURES + index("rounds15") * 0x800 + 0x405] ^= 1;
	EXPECT_EQ(lost(mem), 1u) << "another palette";
	mem = good;
	mem.Put<u16>(CATALOGUE + 0x8000 + index("bolt") * 8 + 6, 0x0506);
	EXPECT_EQ(lost(mem), 1u) << "another size";
	for (const char* icon : {"9", "32"})
	{
		mem = good;
		mem.Bytes()[PICTURES + index(icon) * 0x800 + 5] ^= 1;
		EXPECT_LT(NamesIn(mem, parts).size(), all.size()) << icon;
		mem = good;
		mem.Bytes()[PICTURES + index(icon) * 0x800 + 0x405] ^= 1;
		EXPECT_LT(NamesIn(mem, parts).size(), all.size()) << icon;
	}
	// One that the game has sent to the GS, in the top byte of its pixels, is the same picture.
	const u32 entry = CATALOGUE + 0x8000 + index("full") * 8, block = 0x2a00;
	const auto graphics = std::make_unique<GSLocalMemory>();
	std::memset(graphics->vm8(), 0x5a, 4 * 1024 * 1024);
	for (int i = 0; i < 1024; i++)
		graphics->WritePixel8H(i % 32, i / 32, good.Bytes()[PICTURES + index("full") * 0x800 + i], block, 1);
	const std::span<const u8> bytes(graphics->vm8(), 4 * 1024 * 1024);
	mem = good;
	mem.Put<u32>(entry, 0);
	mem.Put<u16>(entry + 4, block);
	EXPECT_EQ(NamesIn(mem, parts, bytes), all);
	mem.Put<u16>(entry + 4, block + 8);
	EXPECT_EQ(NamesIn(mem, parts, bytes).size(), all.size() - 1) << "something else is there now";
	for (const u32 table : {0x1c, 0x20, 0x24, 0x28})
	{
		mem = good;
		mem.Put<u32>(0x17e4d8 + table, 0);
		EXPECT_TRUE(NamesIn(mem, parts).empty()) << table;
	}
}

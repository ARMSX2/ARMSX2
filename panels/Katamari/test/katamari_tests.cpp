// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Katamari Damacy's panel.

#include "GamePanels/GamePanels.h"
#include "GamePanels/KatamariFrame.h"
#include "GamePanelTestSupport.h"

#include <cmath>
#include <iterator>
#include <utility>
#include <vector>

using namespace GamePanelTest;

namespace
{
	constexpr u32 OBJECTS = 0x00c00000;

	void PutKatamariObject(GuestMemory& mem, u32 index, float x, float y, float z)
	{
		const u32 object = OBJECTS + index * 0x100;
		mem.Put<u32>(0x4c2f04 + index * 16, object);
		mem.Put(object + 0x80, x);
		mem.Put(object + 0x84, y);
		mem.Put(object + 0x88, z);
		mem.Put(object + 0x8c, 1.0f);
	}

	constexpr u32 LEVEL = 0x001be800;

	// A ball of 125 mm at (10, 0, 20), in a level that starts with 111 mm.
	GuestMemory KatamariRolling(u16 objects)
	{
		GuestMemory mem;
		mem.Put(0x4c2f00, 125.0f);
		mem.Put(0x9889c8, 12.5f);
		mem.Put<u32>(0x9889cc, 125);
		mem.Put(0x988de0, 10.0f);
		mem.Put(0x988de4, 0.0f);
		mem.Put(0x988de8, 20.0f);
		mem.Put<u16>(0x4c2ee6, objects);
		mem.Put<u32>(0x54eab4, 1); // the level's first frame
		mem.Put<u32>(0x54ea9c, LEVEL);
		mem.Put(LEVEL + 0x38, 11.1f);
		mem.Put(0x54eac0, 1.0f); // the camera looks along +z
		return mem;
	}
} // namespace

TEST(GamePanels, KatamariCoordinatesKeepBothSigns)
{
	Frame frame{};
	KatamariFrame data{frame};
	constexpr u32 last = KatamariFrame::OBJECTS - 1;
	data.setRight(last, -32768);
	data.setDown(last, -1);
	data.setDown(last, 32767);
	EXPECT_EQ(u32(frame[Points + last]), 0x80007fffu);
	EXPECT_EQ(data.right(last), -32768);
	EXPECT_EQ(data.down(last), 32767);
}

TEST(GamePanels, KatamariKeepsNearbyLooseObjects)
{
	GuestMemory mem = KatamariRolling(7);
	PutKatamariObject(mem, 0, 10.0f, 0.0f, 45.0f); // two diameters along +z
	PutKatamariObject(mem, 1, -2.5f, 0.0f, 20.0f); // one diameter along -x
	PutKatamariObject(mem, 2, 10.0f, 25.0f, 20.0f); // too high up
	PutKatamariObject(mem, 3, 10.0f + 12.5f * 20, 0.0f, 20.0f); // too far away
	PutKatamariObject(mem, 4, 11.0f, 0.0f, 20.0f);
	mem.Put<u8>(OBJECTS + 4 * 0x100 + 5, 2); // already collected
	PutKatamariObject(mem, 5, 11.0f, 0.0f, 20.0f);
	mem.Put(OBJECTS + 5 * 0x100 + 0x8c, 0.0f); // not a position
	mem.Put<u32>(0x4c2f04 + 6 * 16, 0x01fff400); // pointer past the end
	const Frame f = mem.Read(Game::Katamari);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Diameter], 12500);
	EXPECT_EQ(f[StartDiameter], 11100);
	ASSERT_EQ(f[Nearby], 2);
	EXPECT_EQ(PointX(f[Points]), -100);
	EXPECT_EQ(PointY(f[Points]), 0);
	EXPECT_EQ(PointX(f[Points + 1]), 0);
	EXPECT_EQ(PointY(f[Points + 1]), -200); // ahead is up
	EXPECT_EQ(f[Points + 2], 0);
}

TEST(GamePanels, KatamariTurnsTheObjectsWithTheCamera)
{
	GuestMemory mem = KatamariRolling(1);
	PutKatamariObject(mem, 0, 10.0f, 0.0f, 32.5f); // one diameter along +z
	const auto at = [&](float right_x, float right_z) {
		mem.Put(0x54eac0, right_x);
		mem.Put(0x54eae0, right_z);
		const Frame f = mem.Read(Game::Katamari);
		EXPECT_EQ(f[Valid], 1);
		return f[Nearby] ? std::pair<int, int>(PointX(f[Points]), PointY(f[Points])) : std::pair(0, 0);
	};
	EXPECT_EQ(at(0, -1), std::pair(-100, 0)); // looking along +x, it is on the left
	EXPECT_EQ(at(-1, 0), std::pair(0, 100)); // looking along -z, it is behind
	EXPECT_EQ(at(0, 1), std::pair(100, 0)); // looking along -x, it is on the right
	EXPECT_EQ(at(0.6f, -0.8f), std::pair(-80, -60));
	EXPECT_EQ(at(0, 0), std::pair(0, 0)) << "no camera, no objects";
	EXPECT_EQ(at(NOT_A_NUMBER, 0), std::pair(0, 0));
}

TEST(GamePanels, KatamariKeepsTheNearestWhenThereAreTooMany)
{
	constexpr u32 MOST = 32, COUNT = MOST + 20;
	GuestMemory mem = KatamariRolling(COUNT);
	// Farthest first, 0.125 of a diameter apart.
	for (u32 i = 0; i < COUNT; i++)
		PutKatamariObject(mem, i, 10.0f + 1.5625f * (COUNT - i), 0.0f, 20.0f);
	const Frame f = mem.Read(Game::Katamari);
	ASSERT_EQ(f[Nearby], static_cast<s32>(MOST));
	for (u32 i = 0; i < MOST; i++)
		EXPECT_EQ(PointX(f[Points + i]), std::lround(12.5f * (i + 1))) << i;
}

TEST(GamePanels, KatamariRejects)
{
	const GuestMemory good = KatamariRolling(0);
	ASSERT_EQ(good.Read(Game::Katamari)[Valid], 1);
	const Game game = Game::Katamari;
	ExpectRejected(good, game, 0x4c2f00, 0.0f, "no size");
	ExpectRejected(good, game, 0x4c2f00, NOT_A_NUMBER, "size is not a number");
	ExpectRejected(good, game, 0x9889c8, 13.0f, "the two sizes differ");
	ExpectRejected<u32>(good, game, 0x9889cc, 126, "the whole millimetres differ");
	ExpectRejected(good, game, 0x988de0, 2e8f, "position out of range");
	ExpectRejected<u8>(good, game, 0x54ea86, 9, "the title");
	ExpectRejected<u8>(good, game, 0x54ea86, 4, "an introduction");
	ExpectRejected<u8>(good, game, 0x54ea87, 2, "the results");
	ExpectRejected<u8>(good, game, 0x561192, 1, "a level that is over");
	ExpectRejected<u32>(good, game, 0x54eab4, 0, "a level that has not started");
	ExpectRejected<u32>(good, game, 0x54ea9c, 0, "no level");
	ExpectRejected(good, game, LEVEL + 0x38, 0.0f, "a level without a size to start with");

	// A broken object count leaves the size readable.
	GuestMemory table = good;
	PutKatamariObject(table, 0, 11.0f, 0.0f, 20.0f);
	table.Put<u16>(0x4c2ee6, 2048);
	EXPECT_EQ(table.Read(game)[Nearby], 1);
	table.Put<u16>(0x4c2ee6, 2049);
	const Frame f = table.Read(game);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Nearby], 0);
}

TEST(GamePanels, KatamariHasTheSizeToReach)
{
	GuestMemory mem = KatamariRolling(0);
	EXPECT_EQ(mem.Read(Game::Katamari)[GoalDiameter], 0);
	mem.Put(LEVEL + 0x3c, 300.0f);
	EXPECT_EQ(mem.Read(Game::Katamari)[GoalDiameter], 300000);
	for (const float wild : {-1.0f, 1000000.0f, NOT_A_NUMBER})
	{
		mem.Put(LEVEL + 0x3c, wild);
		EXPECT_EQ(mem.Read(Game::Katamari)[Valid], 1);
		EXPECT_EQ(mem.Read(Game::Katamari)[GoalDiameter], 0) << wild;
	}
}

namespace
{
	constexpr u32 LETTERS = 0x268518, BALL = 0x268658, ARROW[] = {0x268bf8, 0x268c30}, LABELS = 0x2688d8;

	/// The places of the size's letters, across and down, as the program has them.
	constexpr float LETTER_PLACES[][2] = {{-1, -1}, {56, 45}, {47, 45}, {66, 45}, {94, 52}, {104, 52}, {75, 62}, {85, 62}, {108, 62},
		{118, 62}, {-1, -1}, {-1, -1}, {38, 45}, {-1, -1}, {29, 45}, {48, 45}, {19, 45}, {38, 45}, {57, 45}, {69, 52}, {83, 52}, {79, 52},
		{93, 52}, {88, 52}, {102, 52}, {116, 57}, {126, 57}, {135, 57}, {57, 62}, {67, 62}, {76, 62}, {97, 62}, {107, 62}, {116, 62},
		{126, 62}, {136, 62}, {145, 62}};

	GuestMemory KatamariWithItsGauge(u32 without = 0)
	{
		GuestMemory mem = KatamariRolling(0);
		mem.Put(LEVEL + 0x3c, 20.0f);
		const auto place = [&](Item item, float x) { return without & Bit(item) ? 1000.0f : x; };
		for (u32 i = 0; i < std::size(LETTER_PLACES); i++)
		{
			const auto& [x, y] = LETTER_PLACES[i];
			mem.Put(LETTERS + i * 8, x < 0 ? x : place(Item::Size, x));
			mem.Put(LETTERS + i * 8 + 4, y);
		}
		mem.Put(BALL, place(Item::Size, 19));
		mem.Put(ARROW[0], place(Item::Goal, 0));
		mem.Put(ARROW[1], place(Item::Goal, 75));
		for (u32 i = 0; i < 11; i++)
			mem.Put<u32>(LABELS + i * 16, without & Bit(Item::Goal) ? 0 : 0x00200040);
		return mem;
	}
} // namespace

TEST(GamePanels, KatamarisSizeLeavesTheScreen)
{
	constexpr u32 all = Bit(Item::Size) | Bit(Item::Goal);
	GuestMemory mem = KatamariWithItsGauge();
	ExpectTheReaderDoesNotNotice(Game::Katamari, mem.Bytes());
	OwnDisplay display;
	for (const u32 items : {Bit(Item::Size), Bit(Item::Goal), all})
	{
		EXPECT_TRUE(display.Update(Game::Katamari, mem.Bytes(), items, false));
		EXPECT_EQ(mem.Bytes(), KatamariWithItsGauge(items).Bytes()) << items;
	}
	EXPECT_TRUE(AfterLoading().Update(Game::Katamari, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), KatamariWithItsGauge().Bytes());

	// The panel has no size to reach where the level has none.
	GuestMemory endless = KatamariWithItsGauge(), expected = KatamariWithItsGauge(Bit(Item::Size));
	endless.Put(LEVEL + 0x3c, 0.0f);
	expected.Put(LEVEL + 0x3c, 0.0f);
	EXPECT_TRUE(OwnDisplay().Update(Game::Katamari, endless.Bytes(), all, false));
	EXPECT_EQ(endless.Bytes(), expected.Bytes());
}

TEST(GamePanels, KatamarisDisplayComesBackWhenOneWordLooksDifferent)
{
	ExpectItemsComeBackWithout(Game::Katamari, KatamariWithItsGauge().Bytes(), BALL, 0x3f800000);
}

TEST(GamePanels, KatamarisDisplayIsLeftAloneWhenItLooksDifferent)
{
	std::vector<u32> words = {BALL, ARROW[0], ARROW[1]};
	for (u32 i = 0; i < 11; i++)
		words.push_back(LABELS + i * 16);
	for (u32 i = 0; i < std::size(LETTER_PLACES); i++)
	{
		if (LETTER_PLACES[i][0] >= 0)
			words.push_back(LETTERS + i * 8);
	}
	EXPECT_EQ(words.size(), 47u);
	for (const u32 address : words)
	{
		GuestMemory mem = KatamariWithItsGauge();
		mem.Put(address, 1.0f);
		const std::vector<u8> before = mem.Bytes();
		EXPECT_FALSE(OwnDisplay().Update(Game::Katamari, mem.Bytes(), ~0u, false)) << std::hex << address;
		EXPECT_EQ(mem.Bytes(), before);
	}
}

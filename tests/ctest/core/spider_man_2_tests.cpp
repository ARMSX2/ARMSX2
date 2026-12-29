// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Spider-Man 2's panel: its reader, what it takes off the screen, its picture, and the city from the disc.

#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <cmath>
#include <limits>
#include <string>

using namespace GamePanelTest;

namespace
{
	struct Edition
	{
		Game game;
		u32 display, menus, world, flow, cheats, gauge, map;
	};
	constexpr Edition US = {Game::SpiderMan2, 0x5e20c0, 0x5e20c4, 0x5e2710, 0x608314, 0x608940, 0x656da0, 0x656cd8};
	constexpr Edition EUROPE = {Game::SpiderMan2Europe, 0x5e2440, 0x5e2444, 0x5e2a90, 0x608694, 0x608cc0, 0x657120, 0x657058};

	// The objects the game keeps, at places made up here.
	constexpr u32 DISPLAY = 0x00900000, GAUGE = 0x00900200, MAP = 0x00900400, BANNER = 0x00900600, MENUS = 0x00901000,
				  WORLD = 0x00902000, FLOW = 0x00903000, STORY = 0x00904000, HERO = 0x00905000, BODY = 0x00906000,
				  LIFE = 0x00907000, ACTOR = 0x00908000, LEGS = 0x00909000, THINGS = 0x0090b000, OTHER = 0x0090c000,
				  REFLEXES = 0x0090d000, REGIONS = 0x0090e000, REGION_LIST = 0x0090e100, REGION = 0x0090f000, BOX = 0x00910000,
				  MARKS = 0x00911000, MARK = 0x00912000, CHEATS = 0x00914000;

	void PutVector(GuestMemory& mem, u32 at, float x, float y, float z)
	{
		mem.Put(at, x);
		mem.Put(at + 4, y);
		mem.Put(at + 8, z);
	}

	/// One that waits on the map's rim while it is farther away. What the game's drawing found out about it is not there.
	void PutMark(GuestMemory& mem, u32 index, u32 kind, float north, float east)
	{
		const u32 mark = MARK + index * 0x40;
		mem.Put(MARKS + index * 4, mark);
		PutVector(mem, mark + 0x10, -north, 5, east);
		mem.Put(mark + 0x1c, kind);
		mem.Put<u8>(mark + 0x20, 1);
		mem.Put<u8>(mark + 0x22, 1);
		mem.Put(MAP + 0xc, MARKS + (index + 1) * 4);
	}

	void PutText(GuestMemory& mem, u32 at, const std::string& text) { std::memcpy(&mem.Bytes()[at], text.c_str(), text.size() + 1); }

	/// He stands 20 metres north of the world's middle and 30 east of it, and looks east.
	GuestMemory PlayingOn(const Edition& p)
	{
		GuestMemory mem;
		mem.Put(p.display, DISPLAY);
		mem.Put(DISPLAY, GAUGE);
		mem.Put<u32>(GAUGE, 1);
		mem.Put<u32>(GAUGE + 4, p.gauge);
		mem.Put(DISPLAY + 0xc, MAP);
		mem.Put<u32>(MAP, 1);
		mem.Put<u32>(MAP + 4, p.map);
		mem.Put(MAP + 8, MARKS);
		mem.Put(MAP + 0xc, MARKS);
		mem.Put(MAP + 0xc0, 1000.0f);
		mem.Put(DISPLAY + 0x30, BANNER);
		mem.Put(p.menus, MENUS);
		mem.Put<s32>(MENUS + 0x14, -1);
		mem.Put(p.world, WORLD);
		mem.Put(p.flow, FLOW);
		mem.Put(FLOW + 0x138, STORY);
		mem.Put<u32>(STORY + 0x774, 1);
		mem.Put(p.cheats, CHEATS);

		mem.Put(WORLD + 0x1c8, HERO);
		mem.Put(HERO + 0x30, BODY);
		PutVector(mem, BODY + 0x20, 0, 0, 1);
		PutVector(mem, BODY + 0x30, -20, 5, 30);
		mem.Put(HERO + 0x94, LIFE);
		mem.Put<s32>(LIFE + 0x178, 150);
		mem.Put<s32>(LIFE + 0x180, 200);
		mem.Put(HERO + 0x90, ACTOR);
		mem.Put(ACTOR + 0x44, LEGS);
		mem.Put(LEGS + 0x754, 0.2f);
		mem.Put(LEGS + 0x758, 1.0f);
		mem.Put(LEGS + 0x15b8, 0.6f);
		mem.Put(ACTOR + 0x48, THINGS);
		mem.Put(THINGS, THINGS + 0x10);
		mem.Put(THINGS + 4, THINGS + 0x18);
		mem.Put(THINGS + 0x10, OTHER);
		PutText(mem, OTHER + 0x20, "WEBS");
		mem.Put(THINGS + 0x14, REFLEXES);
		PutText(mem, REFLEXES + 0x20, "SPIDERMANX");
		mem.Put<u32>(REFLEXES + 0x528 + 0x28, 1);
		mem.Put(REFLEXES + 0x528 + 0x1c, 10.0f);
		mem.Put(REFLEXES + 0x528 + 0x20, 40.0f);
		mem.Put(REFLEXES + 0x528 + 0x34, 10.0f);

		// The first region is outdoors and all around him, the second a building away from him.
		mem.Put(WORLD + 0x1c4, REGIONS);
		mem.Put(REGIONS, REGION_LIST);
		mem.Put<u32>(REGIONS + 0xc, 2);
		for (u32 i = 0; i < 2; i++)
		{
			mem.Put(REGION_LIST + i * 4, REGION + i * 0x100);
			mem.Put(REGION + i * 0x100 + 0x70, BOX + i * 0x40);
			PutVector(mem, BOX + i * 0x40 + 0x18, 150, 750, 150);
		}
		mem.Put<u16>(REGION + 0x60, 0xff7f);
		mem.Put<u16>(REGION + 0x100 + 0x60, 0x0080);
		PutVector(mem, BOX + 0x40 + 4, 500, 0, 0);
		return mem;
	}

	class SpiderMan2 : public testing::TestWithParam<Edition>
	{
	protected:
		const Edition& p = GetParam();
		const Game game = p.game;

		GuestMemory Playing() const { return PlayingOn(p); }
	};

	INSTANTIATE_TEST_SUITE_P(Discs, SpiderMan2, testing::Values(US, EUROPE),
		[](const testing::TestParamInfo<Edition>& info) { return info.param.game == US.game ? "US" : "Europe"; });
} // namespace

TEST_P(SpiderMan2, TurnsItsMapWithTheCamera)
{
	constexpr u32 CAMERA = 0x00940000, VIEW = 0x00941000;
	GuestMemory mem = Playing();
	EXPECT_EQ(mem.Read(game)[Turned], KEEPS_TURN) << "there is no camera";
	mem.Put(WORLD + 0x1d8, CAMERA);
	EXPECT_EQ(mem.Read(game)[Turned], KEEPS_TURN);
	mem.Put(CAMERA + 0x30, VIEW);
	// It turns by so many degrees from the north to the east and looks down by so many.
	const auto look = [this, &mem](float turn, float down) {
		const float side = std::sin(turn * 3.14159265f / 180), ahead = std::cos(turn * 3.14159265f / 180);
		const float below = std::sin(down * 3.14159265f / 180), level = std::cos(down * 3.14159265f / 180);
		PutVector(mem, VIEW + 0x10, -(ahead * below), level, side * below);
		PutVector(mem, VIEW + 0x20, -(ahead * level), -below, side * level);
		return mem.Read(game)[Turned];
	};
	for (const float turn : {0.0f, 30.0f, 90.0f, -45.0f, -120.0f, 179.0f})
	{
		for (const float down : {0.0f, 40.0f, 90.0f, -60.0f})
			EXPECT_NEAR(look(turn, down), turn * -10, 1) << turn << " and down " << down;
	}
	EXPECT_EQ(mem.Read(game)[Facing], 90) << "he himself has not turned";
	look(0, std::numeric_limits<float>::quiet_NaN());
	EXPECT_EQ(mem.Read(game)[Turned], KEEPS_TURN);
	EXPECT_EQ(mem.Read(game)[Valid], 1);
}

TEST(GamePanels, IdentifiesBothSpiderMan2Discs)
{
	EXPECT_EQ(Identify("SLUS-20776", 0xE2DFCE12), US.game);
	EXPECT_EQ(Identify("SLES-52372", 0x6B68932C), EUROPE.game);
	EXPECT_EQ(Identify("SLUS-20776", 0x6B68932C), Game::None);
	EXPECT_EQ(Identify("SLES-52372", 0xE2DFCE12), Game::None);
	ExpectInvalid(PlayingOn(US), EUROPE.game, "the US program");
	ExpectInvalid(PlayingOn(EUROPE), US.game, "the European program");
}

TEST_P(SpiderMan2, ReadsTheGauges)
{
	const Frame f = Playing().Read(game);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 750);
	EXPECT_EQ(f[Capacity], 1000);
	EXPECT_EQ(f[Charging], 500);
	EXPECT_EQ(f[SlowMotion], 250);
	EXPECT_EQ(f[North], 10700);
	EXPECT_EQ(f[East], -1200);
	EXPECT_EQ(f[Facing], 90);
	EXPECT_EQ(f[Indoors], 0);
	EXPECT_EQ(f[Nearby], 0);
}

TEST_P(SpiderMan2, NorthIsAgainstX)
{
	GuestMemory mem = Playing();
	PutVector(mem, BODY + 0x20, -1, 0, 0);
	EXPECT_EQ(mem.Read(game)[Facing], 0);
	PutVector(mem, BODY + 0x20, 0, 0, -1);
	EXPECT_EQ(mem.Read(game)[Facing], -90);
}

TEST_P(SpiderMan2, HasNoPageWhileTheGameShowsNoGauges)
{
	const GuestMemory mem = Playing();
	ExpectRejected<u32>(mem, game, FLOW + 0x200, 1, "a scene");
	ExpectRejected<u8>(mem, game, BANNER + 0x28, 1, "the title of a chapter");
	ExpectRejected<s32>(mem, game, MENUS + 0x14, 0, "a menu");
	ExpectRejected<u32>(mem, game, GAUGE + 4, p.gauge + 4, "another gauge");
	ExpectRejected<u32>(mem, game, MAP + 4, p.gauge, "another map");
	for (const u32 pointer : {p.display, p.menus, p.world, p.flow, DISPLAY, DISPLAY + 0xc, DISPLAY + 0x30, WORLD + 0x1c8, HERO + 0x30,
			 HERO + 0x90, HERO + 0x94, ACTOR + 0x44})
	{
		for (const u32 wild : {0u, 2u, 0xfffffffcu})
			ExpectRejected(mem, game, pointer, wild, "a pointer");
	}
	ExpectRejected<s32>(mem, game, LIFE + 0x178, 201, "more than all of his health");
	ExpectRejected<s32>(mem, game, LIFE + 0x17c, 200, "no health at all");
	ExpectRejected<s32>(mem, game, LIFE + 0x17c, -1, "less than none");
	ExpectRejected<s32>(mem, game, LIFE + 0x180, 100001, "far too much");
	for (const u32 at : {0x20u, 0x30u, 0x34u, 0x38u})
		ExpectRejected(mem, game, BODY + at, NOT_A_NUMBER, "a place");
	for (const u32 at : {0x30u, 0x34u, 0x38u})
		ExpectRejected(mem, game, BODY + at, -30001.0f, "far away");
}

TEST_P(SpiderMan2, HealthStartsAtTheLeast)
{
	GuestMemory mem = Playing();
	mem.Put<s32>(LIFE + 0x17c, 100);
	EXPECT_EQ(mem.Read(game)[Health], 500);
	mem.Put<s32>(LIFE + 0x178, -20);
	EXPECT_EQ(mem.Read(game)[Health], 0);
}

TEST_P(SpiderMan2, JumpFillsBetweenItsTwoLimits)
{
	GuestMemory mem = Playing();
	const auto jump = [&](float held) {
		mem.Put(LEGS + 0x15b8, held);
		return mem.Read(game)[Charging];
	};
	EXPECT_EQ(jump(0.1f), 0);
	EXPECT_EQ(jump(1), 1000);
	EXPECT_EQ(jump(3), 1000);
	EXPECT_EQ(jump(NOT_A_NUMBER), 0);
	EXPECT_EQ(jump(0.6f), 500);
	mem.Put<u16>(LEGS + 0x15c6, 0x10);
	EXPECT_EQ(mem.Read(game)[Charging], 0) << "he does not hold it";
	mem.Put<u16>(LEGS + 0x15c6, 0xffef);
	EXPECT_EQ(mem.Read(game)[Charging], 500);
	mem.Put(LEGS + 0x758, 0.2f);
	EXPECT_EQ(mem.Read(game)[Charging], 0);
	mem.Put(LEGS + 0x758, 0.1f);
	EXPECT_EQ(jump(0.1f), 0) << "limits that are the wrong way round";
}

TEST_P(SpiderMan2, ReflexesAreAThingHeHas)
{
	const GuestMemory good = Playing();
	const auto left = [&](u32 at, auto value) {
		GuestMemory mem = good;
		mem.Put(at, value);
		const Frame f = mem.Read(game);
		EXPECT_EQ(f[Valid], 1);
		return f[SlowMotion];
	};
	constexpr u32 GAUGE_OF_IT = REFLEXES + 0x528;
	EXPECT_EQ(left(GAUGE_OF_IT + 0x34, 40.0f), 1000);
	EXPECT_EQ(left(GAUGE_OF_IT + 0x28, 0u), 1000);
	EXPECT_EQ(left(GAUGE_OF_IT + 0x28, 3u), 0);
	EXPECT_EQ(left(GAUGE_OF_IT + 0x20, 0.0f), 0);
	EXPECT_EQ(left(GAUGE_OF_IT + 0x34, -1.0f), 0);
	EXPECT_EQ(left(GAUGE_OF_IT + 0x34, NOT_A_NUMBER), 0);
	EXPECT_EQ(left(REFLEXES + 0x20, 'x'), 0);
	EXPECT_EQ(left(THINGS + 0x10, 0u), 250) << "a gap in the list";
	EXPECT_EQ(left(THINGS + 4, THINGS + 0x14), 0) << "after the end of the list";
	EXPECT_EQ(left(ACTOR + 0x48, 0u), 0);
	EXPECT_EQ(left(THINGS, 0u), 0);
}

TEST_P(SpiderMan2, HasNoMapInABuildingAndBeforeTheStoryGivesItToHim)
{
	const GuestMemory good = Playing();
	const auto without = [&](u32 at, auto value) {
		GuestMemory mem = good;
		PutMark(mem, 0, 2, 25, 30);
		mem.Put(at, value);
		const Frame f = mem.Read(game);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Nearby], !f[Indoors]);
		return f[Indoors];
	};
	EXPECT_EQ(without(STORY + 0x774, 1u), 0);
	EXPECT_EQ(without(STORY + 0x774, 0u), 1);
	EXPECT_EQ(without(FLOW + 0x138, 0u), 1);
	EXPECT_EQ(without(REGION + 0x60, u16{0x0080}), 1);
	EXPECT_EQ(without(REGION + 0x100 + 0x70, BOX), 0) << "a building within one of the city's regions";
	EXPECT_EQ(without(REGION + 0x70, 0u), 0) << "in no region at all";
	// The same with the building before the region in the game's list.
	GuestMemory other_order = good;
	other_order.Put<u16>(REGION + 0x60, 0x0080);
	other_order.Put<u16>(REGION + 0x100 + 0x60, 0xff7f);
	other_order.Put(REGION + 0x100 + 0x70, BOX);
	EXPECT_EQ(other_order.Read(game)[Indoors], 0);

	// The edges of the building's box, in each direction, where the city has no region.
	for (int axis = 0; axis < 3; axis++)
	{
		for (const float side : {-1.0f, 1.0f})
		{
			for (const bool inside : {true, false})
			{
				GuestMemory mem = good;
				float middle[] = {-20, 5, 30};
				const float half[] = {150, 750, 150};
				middle[axis] += side * (half[axis] + (inside ? -1 : 1));
				PutVector(mem, BOX + 0x40 + 4, middle[0], middle[1], middle[2]);
				mem.Put<u32>(REGION + 0x70, 0);
				EXPECT_EQ(mem.Read(game)[Indoors], inside) << axis << " " << side;
			}
		}
	}

	GuestMemory cheat = good;
	cheat.Put<u32>(STORY + 0x774, 0);
	cheat.Put<u32>(CHEATS + 0x210, 1);
	EXPECT_EQ(cheat.Read(game)[Indoors], 0);
}

TEST_P(SpiderMan2, MarksAreThoseOnTheGamesMap)
{
	GuestMemory mem = Playing();
	PutMark(mem, 0, 9, 70, 30);
	PutMark(mem, 1, 10, 20, 30); // himself
	PutMark(mem, 2, 0, 20, 60);
	PutMark(mem, 3, 2, 10, 30);
	PutMark(mem, 4, 2, 21, 30);
	mem.Put<u8>(MARK + 4 * 0x40 + 0x20, 0);
	PutMark(mem, 5, 2, 21, 30);
	mem.Put<u8>(MARK + 5 * 0x40 + 0x23, 1);
	PutMark(mem, 6, 3, 20, 70);
	PutMark(mem, 7, 3, 20, 5000);
	PutMark(mem, 8, 3, NOT_A_NUMBER, 30);
	const Frame f = mem.Read(game);
	ASSERT_EQ(f[Nearby], 4);
	const s32 looks[] = {0xd23b3b, 0x3cb43c, 0xe6d040, 0xbebebe};
	const s16 east[] = {-1200, -900, -800, -1200}, north[] = {10600, 10700, 10700, 11200};
	for (int i = 0; i < 4; i++)
	{
		EXPECT_EQ(PointX(f[Points + i * 2]), east[i]) << i;
		EXPECT_EQ(PointY(f[Points + i * 2]), north[i]) << i;
		EXPECT_EQ(static_cast<u32>(f[Points + i * 2 + 1]), static_cast<u32>(looks[i]) << 8 | MARKER_PLAIN) << i;
	}
}

TEST_P(SpiderMan2, MarksShowAsFarAsTheGamesMapWould)
{
	/// One mark this far south of him. 1 is on the rim, -1 not there, and 0 only where the map reaches it.
	const auto shows = [this](float away, bool waits, float ground, float up) {
		GuestMemory mem = Playing();
		PutMark(mem, 0, 2, 20 - away, 30);
		mem.Put<u8>(MARK + 0x22, waits);
		// The word of the game for how far its map reaches stands still while the map is off its screen.
		mem.Put(MAP + 0xbc, 1.0f);
		mem.Put(HERO + 0x70, REGION);
		mem.Put(REGION + 0xcc, ground);
		mem.Put(BODY + 0x34, ground + up);
		const Frame f = mem.Read(game);
		return f[Nearby] ? f[Points + 1] & s32(MARKER_NEAR) ? 0 : 1 : -1;
	};
	for (const float away : {50.0f, 2000.0f})
		EXPECT_EQ(shows(away, true, 0, 0), 1) << away;
	EXPECT_EQ(shows(99, false, 0, 0), 0) << "100 metres on the street";
	EXPECT_EQ(shows(101, false, 0, 0), -1);
	EXPECT_EQ(shows(99, false, 60, 0), 0) << "the street can be high up";
	EXPECT_EQ(shows(101, false, 60, 0), -1);
	EXPECT_EQ(shows(140, false, 0, 200), 0) << "143 from the roofs";
	EXPECT_EQ(shows(145, false, 0, 200), -1);
	EXPECT_EQ(shows(249, false, 0, 600), 0) << "and never more than 250";
	EXPECT_EQ(shows(251, false, 0, 600), -1);

	GuestMemory mem = Playing();
	PutMark(mem, 0, 2, 25, 30);
	mem.Put(MAP + 0xc0, 4.0f);
	EXPECT_EQ(mem.Read(game)[Nearby], 0) << "higher up than the map shows";
	mem.Put(MAP + 0xc0, 5.0f);
	EXPECT_EQ(mem.Read(game)[Nearby], 1);
	mem.Put<u32>(HERO + 0x70, 0);
	EXPECT_EQ(mem.Read(game)[Nearby], 1);
}

TEST_P(SpiderMan2, NearestMarksGoFirst)
{
	GuestMemory mem = Playing();
	for (u32 i = 0; i < MARKER_COUNT + 8; i++)
		PutMark(mem, i, 2, 20 + 100.0f - i, 30);
	const Frame f = mem.Read(game);
	ASSERT_EQ(f[Nearby], static_cast<s32>(MARKER_COUNT));
	EXPECT_EQ(PointY(f[Points]), 10700 + 1000 - 10 * static_cast<s32>(MARKER_COUNT + 7));
	mem.Put<u32>(MAP + 0xc, MARKS + 8);
	EXPECT_EQ(mem.Read(game)[Nearby], 2) << "what is left behind the end of the list";
	mem.Put<u32>(MAP + 0xc, 0xfffffffc);
	EXPECT_EQ(mem.Read(game)[Valid], 1);
	mem.Put<u32>(MAP + 8, 0);
	EXPECT_EQ(mem.Read(game)[Nearby], 0);
}

TEST_P(SpiderMan2, TakesItsGaugeAndItsMapOff)
{
	GuestMemory mem = Playing();
	ExpectTheReaderDoesNotNotice(game, mem.Bytes());
	constexpr u32 GAUGES = Bit(Item::Health) | Bit(Item::Energy);
	OwnDisplay display;
	EXPECT_FALSE(display.Update(game, mem.Bytes(), Bit(Item::Health), false)) << "it is one gauge";
	EXPECT_TRUE(display.Update(game, mem.Bytes(), GAUGES, false));
	EXPECT_EQ(mem.Bytes()[GAUGE], 0);
	EXPECT_EQ(mem.Bytes()[MAP], 1);
	EXPECT_TRUE(display.Update(game, mem.Bytes(), Bit(Item::Map), false));
	EXPECT_EQ(mem.Bytes()[GAUGE], 1);
	EXPECT_EQ(mem.Bytes()[MAP], 0);
	EXPECT_TRUE(display.Update(game, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), Playing().Bytes());

	ExpectItemsComeBackWithout(game, Playing().Bytes(), p.display, 0);
	ExpectNothingIsWrittenTo(game, Playing().Bytes(), p.display, {GAUGE + 4, MAP + 4});
}

// ---- The gauge's picture ----

TEST_P(SpiderMan2, FindsTheGauge)
{
	constexpr u32 ROW = 0x6bec2c, LIST = 0x00a00000, COLORS = 0x00a10000, PIXELS = 0x00a20000;
	GuestMemory mem;
	PutText(mem, ROW, "i_igo_gauge");
	mem.Put(ROW + 0x20, LIST);
	mem.Put<u32>(LIST + 0x158, 0x30000040);
	mem.Put(LIST + 0x15c, COLORS);
	mem.Put<u32>(LIST + 0x1d8, 0x30001000);
	mem.Put(LIST + 0x1dc, PIXELS);
	std::ranges::copy(LinearPalette(8), mem.Bytes().begin() + COLORS);
	std::ranges::copy(LinearPixels(256, 256, 8), mem.Bytes().begin() + PIXELS);
	const auto pictures = [this](const GuestMemory& from) {
		Collector out;
		std::vector<Snapshot> shots = TexturesInMemory(game, AllParts(game));
		CaptureMain(shots, from.Bytes());
		PublishTextures(shots, out.Sink());
		return out.pictures;
	};
	const auto found = pictures(mem);
	ASSERT_EQ(found.size(), 1u);
	EXPECT_EQ(found[0].name, "gauge");
	ExpectMadeUpPicture(found[0], 256, 256, 8);
	for (const u32 at : {ROW, ROW + 0x20, LIST + 0x158, LIST + 0x15c, LIST + 0x1d8, LIST + 0x1dc})
	{
		GuestMemory bad = mem;
		bad.Put<u32>(at, 0);
		EXPECT_TRUE(pictures(bad).empty()) << std::hex << at;
	}
}

// ---- The city ----

namespace
{
	constexpr u32 PAK = 30, HEAD = 0x8800, PACK_AT = 0x1000, LIST_SIZE = 0x2000, SHAPE_SIZE = 256;

	void PutWord(std::vector<u8>& to, size_t at, u32 value) { std::memcpy(&to[at], &value, 4); }

	/// A list of the commands of one square: its corner and size in metres, its height, and its colour as the GS has it.
	std::vector<u8> Square(float x, float z, float size, float height, u16 color, u8 flag = 0)
	{
		std::vector<u8> out;
		const auto word = [&](u32 value) {
			const u8* p = reinterpret_cast<const u8*>(&value);
			out.insert(out.end(), p, p + 4);
		};
		const auto half = [&](int value) {
			out.push_back(value & 255);
			out.push_back(value >> 8 & 255);
		};
		const auto units = [](float metres) { return static_cast<s32>(std::lround(metres * 50)); };
		word(0x68010000);
		for (int i = 0; i < 3; i++)
			word(77);
		word(0x64010001);
		word(77);
		word(77);
		word(0x01000404);
		word(0x30000000);
		word(units(x));
		word(units(height));
		word(units(z));
		word(0);
		word(0x05000002);
		word(0x69040000);
		for (const auto& [dx, dz] : {std::pair(0.0f, 0.0f), {size, 0.0f}, {-size, size}, {size, 0.0f}})
		{
			half(units(dx));
			half(0);
			half(units(dz));
		}
		word(0x05000000);
		word(0x6f040000);
		for (int i = 0; i < 4; i++)
			half(color);
		word(0x62040000);
		for (const u8 f : {u8{0x80}, u8{0x80}, flag, flag})
			out.push_back(f);
		word(0x14000000);
		out.resize((out.size() + 15) & ~size_t{15});
		return out;
	}

	/// A disc whose map has `shapes` blocks, of which the first is `first` and the others are empty.
	Disc City(const std::vector<u8>& first, int shapes = 161)
	{
		Disc disc;
		std::vector<u8>& volume = disc.Add(16, 2048);
		std::memcpy(&volume[1], "CD001", 5);
		PutWord(volume, 156 + 2, 20);
		PutWord(volume, 156 + 10, 2048);
		std::vector<u8>& root = disc.Add(20, 2048);
		const std::string file = "AMALGA.PAK;1";
		root[0] = 33 + file.size() + 1;
		root[32] = file.size();
		std::memcpy(&root[33], file.data(), file.size());
		std::vector<u8> pak(HEAD + PACK_AT + LIST_SIZE + SHAPE_SIZE * 2);
		PutWord(root, 2, PAK);
		PutWord(root, 10, pak.size());
		PutWord(pak, 16, HEAD);
		// The first pack is not a block of the city, and names no shape that counts.
		std::memcpy(&pak[0x30], "ARENA", 5);
		PutWord(pak, 0x30 + 28, 0x13000000);
		std::memcpy(&pak[0x68], "B10", 3);
		PutWord(pak, 0x68 + 28, 0x13000000);
		PutWord(pak, 0x68 + 32, PACK_AT);
		const u32 pack = HEAD + PACK_AT;
		PutWord(pak, pack + 24, LIST_SIZE);
		for (int i = 0; i < shapes; i++)
		{
			const u32 entry = pack + 0x30 + i * 40;
			const std::string name = "MINIMAP_" + std::to_string(i);
			std::memcpy(&pak[entry], name.data(), name.size());
			PutWord(pak, entry + 28, 0x11000000);
			PutWord(pak, entry + 32, i ? SHAPE_SIZE : 0);
			PutWord(pak, entry + 36, i ? 16 : first.size());
		}
		// The same name again is the same block.
		std::memcpy(&pak[pack + 0x30 + shapes * 40], "MINIMAP_1", 9);
		PutWord(pak, pack + 0x30 + shapes * 40 + 28, 0x11000000);
		std::copy(first.begin(), first.end(), pak.begin() + pack + LIST_SIZE);
		pak.resize((pak.size() + 2047) / 2048 * 2048);
		disc.Add(PAK, 0) = std::move(pak);
		return disc;
	}

	/// The colour of the city where a place in metres is.
	u32 ColorAt(const Collector& city, float x, float z)
	{
		const int px = static_cast<int>((z - 150) / 2.25f + 664), py = static_cast<int>((x - 1050) / 2.25f + 1536);
		for (const Picture& p : city.pictures)
		{
			if (p.tile == py / 384 * 8 + px / 166)
				return p.pixels[py % 384 * 166 + px % 166];
		}
		return 0;
	}
} // namespace

TEST(GamePanelArt, DrawsTheCityOfSpiderMan2)
{
	// A square, a smaller one on top of it that the disc has first, one that is not drawn, and a tint high above everything.
	std::vector<u8> shape = Square(1040, 140, 20, 30, 0x001f);
	for (const auto& more : {Square(1000, 100, 100, 10, 0x2108), Square(1000, 100, 100, 50, 0x7fff, 0x80), Square(1000, 100, 100, 950, 0x7fff)})
		shape.insert(shape.end(), more.begin(), more.end());
	ASSERT_LE(shape.size(), SHAPE_SIZE * 2);
	Disc disc = City(shape);
	Collector out;
	ASSERT_TRUE(PublishDisc(US.game, disc.Reader(), out.Sink(), 0));
	ASSERT_EQ(out.pictures.size(), 64u);
	EXPECT_EQ(out.pictures[0].name, "map");
	EXPECT_EQ(out.pictures[0].width, 166);
	EXPECT_EQ(out.pictures[0].height, 384);
	EXPECT_EQ(ColorAt(out, 1050, 150), 0xffff0000) << "twice 31 of 31 is still red";
	EXPECT_EQ(ColorAt(out, 1010, 110), 0xff808080);
	EXPECT_EQ(ColorAt(out, 1090, 110), 0xff808080);
	EXPECT_EQ(ColorAt(out, 1090, 190), 0xff808080);
	EXPECT_EQ(ColorAt(out, 990, 150), 0xff000000);
	EXPECT_EQ(ColorAt(out, 1050, 210), 0xff000000);
}

TEST(GamePanelArt, ReadsOnlyTheCitysPacksForSpiderMan2)
{
	Disc disc = City(Square(1000, 100, 100, 10, 0x2108));
	std::vector<u32> sectors;
	const SectorReader noting = [&, read = disc.Reader()](u32 sector, std::span<u8> dest) {
		sectors.push_back(sector);
		return read(sector, dest);
	};
	Collector out;
	EXPECT_TRUE(PublishDisc(US.game, noting, out.Sink(), 0));
	EXPECT_NE(std::ranges::count(sectors, PAK + (HEAD + PACK_AT) / 2048), 0);
	EXPECT_EQ(std::ranges::count(sectors, PAK + HEAD / 2048), 0) << "a pack with another name";
}

TEST(GamePanelArt, TakesNoOtherCityForSpiderMan2s)
{
	const std::vector<u8> shape = Square(1000, 100, 100, 10, 0x2108);
	Collector out;
	EXPECT_FALSE(PublishDisc(US.game, City(shape, 160).Reader(), out.Sink(), 0)) << "a block is missing";
	Disc none = City(shape);
	none.At(20)[33] = 'B';
	EXPECT_FALSE(PublishDisc(US.game, none.Reader(), out.Sink(), 0));
	Disc cut = City(shape);
	cut.At(PAK).resize(HEAD);
	EXPECT_FALSE(PublishDisc(US.game, cut.Reader(), out.Sink(), 0));
	EXPECT_TRUE(out.pictures.empty());
	Collector two;
	two.limit = 2;
	EXPECT_FALSE(PublishDisc(US.game, City(shape).Reader(), two.Sink(), 0));
	EXPECT_EQ(two.pictures.size(), 2u);
}

TEST(GamePanelArt, SurvivesABrokenCityOfSpiderMan2)
{
	const std::vector<u8> shape = Square(1000, 100, 100, 10, 0x2108);
	for (size_t at = 0; at < shape.size(); at++)
	{
		std::vector<u8> bad = shape;
		bad[at] ^= 0xff;
		Collector out;
		PublishDisc(US.game, City(bad).Reader(), out.Sink(), 0);
	}
	for (size_t size = 0; size < shape.size(); size += 4)
	{
		Collector out;
		PublishDisc(US.game, City({shape.begin(), shape.begin() + size}).Reader(), out.Sink(), 0);
	}
}

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Spider-Man 3's panel: its reader, and the map and the icons it takes from memory.

#include "panels/SpiderMan3/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <bit>
#include <cmath>
#include <numbers>
#include <string>
#include <tuple>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::SpiderMan3;

	// The objects the game keeps, at places made up here.
	constexpr u32 ANY_SYSTEM = 0x00900000, SYSTEMS = 0x00901000;
	constexpr u32 CAMERAS = 0x00902000, FLOW = 0x00903000, MAP = 0x00904000, TASKS = 0x00905000, UPGRADES = 0x00906000,
				  PLAYERS = 0x00907000, LOADING = 0x00908000, MOVIE = 0x00909000, TILES = 0x0090a000;
	constexpr u32 POSITION = 0x00910000, INFO = 0x00911000, COMBAT = 0x00912000, GUI = 0x00913000, ADRENALINE = 0x00914000,
				  HUD = 0x00915000, CAMERA = 0x00916000, VIEW = 0x00917000;
	constexpr u32 MENUS = 0x00920000, NUMBERS = 0x00921000, STYLES = 0x00922000, MARKS = 0x00923000, RUNNING = 0x00924000,
				  GOALS = 0x00925000, INNER_GOALS = 0x00926000;
	constexpr u32 STYLE = 0x00930000, MARK = 0x00940000, NUMBER = 0x00980000, MISSION = 0x00990000, TASK = 0x009a0000;
	constexpr u32 HUD_PARTS = 0x009c0000, HUD_PART = 0x009c1000, MAP_LOOK = 0x009c8000;
	constexpr u32 ICON = 0x009b0000, CHUNKS = 0x00a00000, CHUNK = 0x00a10000;

	// The tables of functions that tell the classes apart.
	constexpr u32 ENTITY_CLASS = 0x51d7c0, POSITION_CLASS = 0x529340, STYLE_CLASS = 0x52f540, MISSION_CLASS = 0x52fa30;

	/// A list of pointers to `count` objects `step` apart, or to nothing with a step of 0.
	void PutList(GuestMemory& mem, u32 list, u32 count, u32 first, u32 step)
	{
		mem.Put(list + 8, count);
		mem.Put(list + 0xc, count);
		mem.Put(list + 0x10, list + 0x20);
		for (u32 i = 0; i < count; i++)
			mem.Put(list + 0x20 + i * 4, step ? first + i * step : 0);
	}

	void PutVector(GuestMemory& mem, u32 at, float x, float y, float z)
	{
		mem.Put(at, x);
		mem.Put(at + 4, y);
		mem.Put(at + 8, z);
	}

	/// A marker of a style with its place in metres north and east of the player, who is at (6231, 2400).
	void PutMark(GuestMemory& mem, u32 index, u32 style, float north, float east, float up = 0)
	{
		const u32 mark = MARK + index * 0x400, instance = mark + 0x100, entity = mark + 0x200, position = mark + 0x300;
		mem.Put(mark, 0x52f440);
		mem.Put(mark + 0xc, STYLE + style * 0x100);
		mem.Put(mark + 0x10, instance);
		mem.Put<u8>(mark + 0x14, 1);
		mem.Put(instance, 0x527220);
		mem.Put(instance + 0x10, entity);
		mem.Put(entity, ENTITY_CLASS);
		mem.Put(entity + 0x18, position);
		mem.Put(position, POSITION_CLASS);
		PutVector(mem, position + 0xc, 6231 + north, 2400 - east, 50 + up);
	}

	/// Turns the camera to so many degrees clockwise from north, and lets it look down as far as `down`, or up.
	void LookTo(GuestMemory& mem, float degrees, float down = 0.1f)
	{
		const float angle = degrees * std::numbers::pi_v<float> / 180, north = std::cos(angle), west = -std::sin(angle);
		const float level = std::sqrt(1 - down * down);
		PutVector(mem, VIEW + 0x18, west, -north, 0); // to the right
		PutVector(mem, VIEW + 0x24, north * down, west * down, level); // up
		PutVector(mem, VIEW + 0x30, -north * level, -west * level, down); // back
	}

	void PutText(GuestMemory& mem, u32 at, const std::string& text)
	{
		std::copy(text.begin(), text.end(), mem.Bytes().begin() + at);
		mem.Put<u8>(at + static_cast<u32>(text.size()), 0);
	}

	void PutTask(GuestMemory& mem, u32 task, u32 state, const std::string& text)
	{
		mem.Put(task, 0x531c20);
		mem.Put(task + 0x10, state);
		mem.Put(task + 0x38, task + 0x40);
		mem.Put(task + 0x40, 0x54e270);
		mem.Put(task + 0x54, task + 0x60);
		PutText(mem, task + 0x60, text);
	}

	/// On a street, 100 metres north and 20 metres east of the middle of the city, looking east.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put(0x7c3a88, ANY_SYSTEM);
		mem.Put(ANY_SYSTEM + 0x14, SYSTEMS);
		const struct
		{
			u32 number, object, functions;
		} systems[] = {{5, CAMERAS, 0x51b930}, {9, FLOW, 0x51ab30}, {36, MAP, 0x52acf0}, {44, TASKS, 0x52c620},
			{46, UPGRADES, 0x52c9a0}, {53, PLAYERS, 0x533850}, {56, LOADING, 0x5409b0}, {58, MOVIE, 0x540760},
			{66, TILES, 0x53ea40}};
		for (const auto& system : systems)
		{
			mem.Put(SYSTEMS + system.number * 4, system.object);
			mem.Put(system.object, system.functions);
		}

		mem.Put(PLAYERS + 0x30, PLAYER);
		const struct
		{
			u32 offset, object, functions;
		} parts[] = {{0x18, POSITION, POSITION_CLASS}, {0x24, INFO, 0x5342c0}, {0x48, COMBAT, 0x5255f0}, {0x64, GUI, 0x549000},
			{0x6c, ADRENALINE, 0x52d1c0}};
		mem.Put(PLAYER, ENTITY_CLASS);
		for (const auto& part : parts)
		{
			mem.Put(PLAYER + part.offset, part.object);
			mem.Put(part.object, part.functions);
		}
		PutVector(mem, POSITION + 0xc, 6231, 2400, 50);
		PutVector(mem, POSITION + 0x24, 0, -1, 0);
		mem.Put(COMBAT + 0x14, 0.75f);
		mem.Put(COMBAT + 0x18, 0.4f);
		mem.Put(COMBAT + 0x1c, 0.6f);
		mem.Put(ADRENALINE + 0xc, 1500.0f);
		mem.Put(ADRENALINE + 0x10, 7500.0f);

		mem.Put(GUI + 0xc, MENUS);
		PutList(mem, MENUS, 2, HUD, 0x100);
		mem.Put(HUD, 0x549060);
		mem.Put(HUD + 0xc, 1);
		mem.Put(HUD + 8, 0x5b99a683);
		mem.Put(HUD + 0x14, HUD_PARTS);
		PutList(mem, HUD_PARTS, 53, HUD_PART, 0x100);
		for (u32 i = 0; i < 53; i++)
		{
			mem.Put(HUD_PART + i * 0x100, i % 3 ? 0x54a290 : 0x54a230);
			mem.Put(HUD_PART + i * 0x100 + 0xc, i % 2 ? 0x41 : 1);
			mem.Put(HUD_PART + i * 0x100 + 0x3c, HUD);
		}
		mem.Put(MAP + 0x38, MAP_LOOK);
		mem.Put(MAP_LOOK, 0x52f660);
		mem.Put(MAP_LOOK + 8, 0x5d6d6cc6);
		PutVector(mem, MAP_LOOK + 0xa8, 500, 90, 90);
		mem.Put<u8>(MAP + 0x28, 1);
		mem.Put<u8>(MAP + 0x29, 1);
		mem.Put<u8>(MAP + 0x2b, 1);

		mem.Put(PLAYER + 0x7c, NUMBERS);
		PutList(mem, NUMBERS, 5, NUMBER, 0x20);
		for (const auto& [index, key, value] : {std::tuple(1u, 0x2cu, 7.0f), std::tuple(3u, 0x30u, 2500.0f), std::tuple(4u, 0x34u, 10000.0f)})
		{
			mem.Put(NUMBER + index * 0x20 + 0xc, 0x00700000 + index);
			mem.Put(NUMBER + index * 0x20 + 0x10, value);
			mem.Put(UPGRADES + key, 0x00700000 + index);
		}

		// The camera is 30 metres west of the player and 40 metres up.
		mem.Put(CAMERAS + 0x1c, CAMERA);
		mem.Put(CAMERA, ENTITY_CLASS);
		mem.Put(CAMERA + 0x18, VIEW);
		mem.Put(VIEW, POSITION_CLASS);
		PutVector(mem, VIEW + 0xc, 6231, 2430, 90);
		LookTo(mem, 90);

		// Styles have icons of their own but for 2, which has that of 11, and 7 and 20, which have none.
		mem.Put(MAP + 0x5c, STYLES);
		PutList(mem, STYLES, 62, STYLE, 0x100);
		for (u32 i = 0; i < 62; i++)
		{
			mem.Put(STYLE + i * 0x100, STYLE_CLASS);
			mem.Put(STYLE + i * 0x100 + 0x48, i == 7 || i == 20 ? 0 : ICON + (i == 2 ? 11 : i) * 0x100);
			mem.Put(STYLE + i * 0x100 + 0x10, 1.0f);
			mem.Put(STYLE + i * 0x100 + 0x14, 0.5f);
			mem.Put(STYLE + i * 0x100 + 0x18, 0.2f);
			mem.Put<u8>(STYLE + i * 0x100 + 0x30, i == 14 || i == 19 ? 0 : 1);
		}
		mem.Put(MAP + 0x60, MARKS);
		PutList(mem, MARKS, 0, 0, 0);
		return mem;
	}

	std::string Goal(const Frame& f)
	{
		const char* text = reinterpret_cast<const char*>(&f[Points + WAYMARK_TEXT]);
		return std::string(text, strnlen(text, WAYMARK_TEXT_SIZE * 4));
	}

	u32 Icon(const Frame& f, u32 index) { return f[Points + index * MARKER_SIZE + 1] & 0x3f; }
} // namespace

TEST(GamePanels, SpiderMan3HasTheSameLayoutOnBothDiscs)
{
	EXPECT_EQ(Identify("SLUS-21552", 0x29873A0C), GAME);
	EXPECT_EQ(Identify("SLES-54723", 0x0C881B25), GAME);
	EXPECT_EQ(Identify("SLUS-21552", 0x0C881B25), Game::None);
	EXPECT_EQ(Identify("SLES-54723", 0x29873A0C), Game::None);
}

TEST(GamePanels, SpiderMan3IsReadInTheStreets)
{
	const Frame f = Playing().Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Capacity], 750);
	EXPECT_EQ(f[Health], 400);
	EXPECT_EQ(f[Healing], 600);
	EXPECT_EQ(f[Adrenaline], 200);
	EXPECT_EQ(f[HeroPoints], 7);
	EXPECT_EQ(f[Progress], 250);
	EXPECT_EQ(f[North], 1000);
	EXPECT_EQ(f[East], 200);
	EXPECT_EQ(f[Facing], 90);
	EXPECT_EQ(f[Indoors], 0);
	EXPECT_EQ(f[Nearby], 0);
	EXPECT_EQ(Goal(f), "");
}

TEST(GamePanels, SpiderMan3HasNoMapInBuildings)
{
	GuestMemory mem = Playing();
	mem.Put<u8>(MAP + 0x28, 0);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	EXPECT_EQ(mem.Read(GAME)[Indoors], 1);
}

TEST(GamePanels, SpiderMan3HasNoGaugesWhileTheGameHasNone)
{
	const GuestMemory good = Playing();
	ASSERT_EQ(good.Read(GAME)[Valid], 1);
	ExpectRejected<u32>(good, GAME, HUD + 0xc, 0, "the gauges are not there");
	ExpectRejected<u32>(good, GAME, HUD + 0xc, 9, "the gauges are hidden");
	ExpectRejected<u32>(good, GAME, MENUS + 8, 0, "no menus");
	ExpectRejected<u8>(good, GAME, MAP + 0x29, 0, "the small map is off");
	ExpectRejected<u8>(good, GAME, MAP + 0x2b, 0, "the markers are off");
	ExpectRejected<u32>(good, GAME, FLOW + 0x34, 1, "paused");
	ExpectRejected<u8>(good, GAME, MOVIE + 0x30, 1, "a film");
	ExpectRejected<u8>(good, GAME, LOADING + 0x8c, 1, "loading");
	ExpectRejected<u8>(good, GAME, INFO + 0xe8, 1, "the black suit");
}

TEST(GamePanels, SpiderMan3RefusesWhatDoesNotHoldTogether)
{
	const GuestMemory good = Playing();
	const u32 pointers[] = {0x7c3a88, ANY_SYSTEM + 0x14, SYSTEMS + 5 * 4, SYSTEMS + 9 * 4, SYSTEMS + 36 * 4, SYSTEMS + 46 * 4,
		SYSTEMS + 53 * 4, SYSTEMS + 56 * 4, SYSTEMS + 58 * 4, PLAYERS + 0x30, PLAYER + 0x18, PLAYER + 0x24, PLAYER + 0x48,
		PLAYER + 0x64, PLAYER + 0x6c, PLAYER + 0x7c, GUI + 0xc, MENUS + 0x10, MENUS + 0x20, CAMERAS + 0x1c, CAMERA + 0x18};
	for (const u32 pointer : pointers)
	{
		SCOPED_TRACE(testing::Message() << std::hex << pointer);
		for (const u32 wild : {0u, 2u, 0x7c3a8au, 0x00200000u, 0x01fffffcu, 0x02000000u, 0xfffffffcu})
			ExpectRejected(good, GAME, pointer, wild, "a wild pointer");
	}
	for (const u32 value : {COMBAT + 0x14, COMBAT + 0x18, COMBAT + 0x1c, ADRENALINE + 0xc, ADRENALINE + 0x10,
			 NUMBER + 0x20 + 0x10, NUMBER + 0x60 + 0x10, NUMBER + 0x80 + 0x10, POSITION + 0xc, POSITION + 0x10, POSITION + 0x14,
			 VIEW + 0xc})
	{
		SCOPED_TRACE(testing::Message() << std::hex << value);
		ExpectRejected(good, GAME, value, NOT_A_NUMBER, "not a number");
		ExpectRejected(good, GAME, value, -1e30f, "far too small");
		if (value != ADRENALINE + 0x10)
			ExpectRejected(good, GAME, value, 1e30f, "far too large");
	}
	ExpectRejected(good, GAME, COMBAT + 0x14, 0.0f, "a bar without a length");
	ExpectRejected(good, GAME, COMBAT + 0x18, 1.1f, "more than all health");
	ExpectRejected(good, GAME, ADRENALINE + 0xc, 8000.0f, "more than all adrenaline");
	ExpectRejected<u32>(good, GAME, UPGRADES + 0x2c, 0, "no key for the hero points");
	ExpectRejected<u32>(good, GAME, NUMBERS + 8, 100000, "a list that cannot be that long");
	ExpectRejected<u32>(good, GAME, HUD, POSITION_CLASS, "an object of another class");
}

TEST(GamePanels, SpiderMan3LooksWhereTheCameraDoesOnAWall)
{
	GuestMemory mem = Playing();
	PutVector(mem, POSITION + 0x24, 0.02f, 0.01f, 1);
	EXPECT_EQ(mem.Read(GAME)[Facing], 90);
	LookTo(mem, -30, -0.6f); // up the wall
	EXPECT_EQ(mem.Read(GAME)[Facing], -30);
	PutVector(mem, POSITION + 0x24, NOT_A_NUMBER, 0, 0);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	EXPECT_EQ(mem.Read(GAME)[Facing], -30);
	PutVector(mem, POSITION + 0x24, -0.7f, 0.7f, 0);
	EXPECT_EQ(mem.Read(GAME)[Facing], -135);
	// The second camera.
	mem.Put<u8>(CAMERAS + 0x19, 1);
	ExpectInvalid(mem, GAME, "no second camera");
	mem.Put(CAMERAS + 0x48, CAMERA);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
}

TEST(GamePanels, SpiderMan3TurnsItsMapWithTheCamera)
{
	GuestMemory mem = Playing();
	EXPECT_EQ(mem.Read(GAME)[Turned], -900) << "north is to the left when the camera looks east";
	for (const float down : {-0.9f, 0.2f, 1.0f})
	{
		SCOPED_TRACE(down);
		for (const s32 tenths : {0, 1, 455, 1507, -218, -1516})
		{
			LookTo(mem, tenths / 10.0f, down);
			EXPECT_EQ(mem.Read(GAME)[Turned], -tenths);
		}
	}
	EXPECT_EQ(mem.Read(GAME)[Facing], 90) << "he himself has not turned";
	PutVector(mem, VIEW + 0x18, NOT_A_NUMBER, 0, 0);
	EXPECT_EQ(mem.Read(GAME)[Turned], KEEPS_TURN);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
}

TEST(GamePanels, SpiderMan3ListsTheMarkersOfItsMap)
{
	GuestMemory mem = Playing();
	PutMark(mem, 0, 14, 30, 0); // a gang's
	PutMark(mem, 1, 11, 300, 0); // a goal, and one that is nearer
	PutMark(mem, 2, 2, 0, -120, 40);
	PutMark(mem, 3, 7, 10, 10); // a district's name
	PutMark(mem, 4, 11, 10, 10); // hidden
	mem.Put<u8>(MARK + 4 * 0x400 + 0x14, 0);
	PutMark(mem, 5, 28, 0, 0); // the player himself
	mem.Put(MARK + 5 * 0x400 + 0x110, PLAYER);
	PutMark(mem, 6, 20, 10, 10); // without an icon
	PutMark(mem, 7, 11, NOT_A_NUMBER, 0);
	PutMark(mem, 8, 11, 1e9f, 0);
	PutMark(mem, 9, 19, -10, 0); // another gang's
	PutList(mem, MARKS, 12, MARK, 0x400);
	mem.Put<u32>(MARKS + 0x20 + 10 * 4, 0x01fffffc); // two pointers to nothing
	mem.Put<u32>(MARKS + 0x20 + 11 * 4, 0);

	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	ASSERT_EQ(f[Nearby], 4);
	EXPECT_EQ(Icon(f, 0), 11u); // of style 2
	EXPECT_EQ(PointX(f[Points]), 200 - 1200);
	EXPECT_EQ(PointY(f[Points]), 1000);
	EXPECT_EQ(static_cast<u32>(f[Points + 1]) >> 8, 0xff8033u);
	EXPECT_FALSE(f[Points + 1] & MARKER_NEAR);
	EXPECT_EQ(f[Points + WAYMARK_DISTANCES], 90); // from the camera, which is on that side and as high up
	EXPECT_EQ(Icon(f, 1), 11u);
	EXPECT_EQ(PointY(f[Points + MARKER_SIZE]), 4000);
	EXPECT_EQ(f[Points + WAYMARK_DISTANCES + 1], 304);
	EXPECT_EQ(Icon(f, 2), 19u);
	EXPECT_EQ(Icon(f, 3), 14u);
	EXPECT_TRUE(f[Points + 2 * MARKER_SIZE + 1] & MARKER_NEAR);

	mem.Put<u32>(MARKS + 8, 100000);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 0) << "a list that cannot be that long";
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	mem.Put<u32>(MARKS + 8, 12);
	mem.Put<u32>(STYLES + 8, 61);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 0) << "other styles";
}

TEST(GamePanels, SpiderMan3KeepsTheGoalsAndTheNearestOfManyMarkers)
{
	GuestMemory mem = Playing();
	for (u32 i = 0; i < 40; i++)
		PutMark(mem, i, 14, 10.0f * (40 - i), 0);
	PutMark(mem, 40, 11, 3000, 0);
	PutList(mem, MARKS, 41, MARK, 0x400);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Nearby], static_cast<s32>(WAYMARK_COUNT));
	EXPECT_EQ(Icon(f, 0), 11u);
	for (u32 i = 1; i < WAYMARK_COUNT; i++)
	{
		EXPECT_EQ(Icon(f, i), 14u);
		EXPECT_EQ(PointY(f[Points + i * MARKER_SIZE]), 1000 + 100 * static_cast<s32>(i));
	}
	EXPECT_EQ(Goal(f), "");
}

TEST(GamePanels, SpiderMan3SaysWhatThereIsToDo)
{
	GuestMemory mem = Playing();
	mem.Put(TASKS + 0x2c, RUNNING);
	mem.Put<u32>(TASKS + 0x48, 77);
	PutList(mem, RUNNING, 4, MISSION, 0x100);
	const u32 levels[] = {3, 9, 5, 1};
	for (u32 i = 0; i < 4; i++)
	{
		mem.Put(MISSION + i * 0x100, MISSION_CLASS);
		mem.Put(MISSION + i * 0x100 + 0x4c, levels[i]);
	}
	mem.Put<u32>(MISSION + 0x100 + 0x58, 77); // not one for the page, though it is the farthest down
	mem.Put(MISSION + 0x40, GOALS);
	PutList(mem, GOALS, 1, TASK, 0x100);
	PutTask(mem, TASK, 1, "The outer mission");
	mem.Put(MISSION + 0x200 + 0x40, INNER_GOALS);
	PutList(mem, INNER_GOALS, 4, TASK + 0x100, 0x100);
	PutTask(mem, TASK + 0x100, 2, "Done");
	mem.Put(TASK + 0x200, 0x531c20); // without a name
	mem.Put<u32>(TASK + 0x200 + 0x10, 1);
	PutTask(mem, TASK + 0x300, 0, "Still to come");
	PutTask(mem, TASK + 0x400, 1, "Follow the\nlizard");
	EXPECT_EQ(Goal(mem.Read(GAME)), "Follow the lizard");

	const std::string longest(76, 'x');
	PutText(mem, TASK + 0x460, longest + "yz");
	EXPECT_EQ(Goal(mem.Read(GAME)), longest);
	mem.Put<u32>(TASK + 0x454, 0x01fffffc);
	EXPECT_EQ(Goal(mem.Read(GAME)), "");
	mem.Put<u32>(MISSION + 0x200, 0); // no mission any more
	EXPECT_EQ(Goal(mem.Read(GAME)), "The outer mission");
	mem.Put<u32>(RUNNING + 8, 0xffffffff);
	EXPECT_EQ(Goal(mem.Read(GAME)), "");
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
}

namespace
{
	constexpr u32 GAUGES = Bit(Item::Health) | Bit(Item::Adrenaline) | Bit(Item::HeroPoints);

	/// The parts of the game's gauges that are not drawn now, the first lowest.
	u64 PartsOff(const GuestMemory& mem)
	{
		GuestMemory copy = mem;
		u64 off = 0;
		for (u64 i = 0; i < 53; i++)
			off |= u64(~copy.Bytes()[HUD_PART + i * 0x100 + 0xc] & 1) << i;
		return off;
	}
} // namespace

TEST(GamePanels, SpiderMan3sReaderDoesNotNoticeThatItsGaugesAreGone)
{
	ExpectTheReaderDoesNotNotice(GAME, Playing().Bytes());
}

TEST(GamePanels, SpiderMan3KeepsTheComboCounterOfItsGauges)
{
	GuestMemory mem = Playing();
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), GAUGES & ~Bit(Item::HeroPoints), false)) << "the panel does not draw all of them";
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), GAUGES, false));
	u64 kept = 0;
	for (const u32 part : {7, 9, 37, 38, 39, 40, 45, 46, 49, 52})
		kept |= u64(1) << part;
	EXPECT_EQ(PartsOff(mem), ((u64(1) << 53) - 1) & ~kept);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), GAUGES, false));

	// The game's other flags are as the game has them.
	mem.Put(HUD_PART + 0xc, 0x2040);
	mem.Put(HUD_PART + 0x100 + 0xc, 0);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(PartsOff(mem), 0u);
	EXPECT_EQ(mem.Bytes()[HUD_PART + 0xc], 0x41);
	EXPECT_EQ(mem.Bytes()[HUD_PART + 0xd], 0x20);
	EXPECT_EQ(mem.Bytes()[HUD_PART + 0x100 + 0xc], 1);
}

TEST(GamePanels, SpiderMan3sGaugesGoAgainInANewMenu)
{
	GuestMemory mem = Playing();
	OwnDisplay display;
	display.Update(GAME, mem.Bytes(), GAUGES, false);
	constexpr u32 moved = 0x00c00000;
	const std::vector<u8> fresh = Playing().Bytes();
	std::copy_n(fresh.begin() + HUD_PART, 53 * 0x100, mem.Bytes().begin() + moved);
	for (u32 i = 0; i < 53; i++)
		mem.Put(HUD_PARTS + 0x20 + i * 4, moved + i * 0x100);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), GAUGES, false));
	EXPECT_EQ(mem.Bytes()[moved + 0xc], 0);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_TRUE(std::equal(fresh.begin() + HUD_PART, fresh.begin() + HUD_PART + 53 * 0x100, mem.Bytes().begin() + moved));
	EXPECT_EQ(PartsOff(mem), 0u) << "what is left of the old menu is as the game left it";
}

TEST(GamePanels, SpiderMan3sPartsAreJudgedOneByOne)
{
	// One with a flag that is not known, of another class, or of another menu stays as it is. The others go and come back.
	for (const auto& [at, value] : {std::pair(0xcu, 0x101u), {0u, 0x549060u}, {0x3cu, HUD + 0x100}})
	{
		constexpr u32 odd = HUD_PART + 0x100;
		GuestMemory mem = Playing();
		mem.Put(odd + at, value);
		const std::vector<u8> before = mem.Bytes();
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), GAUGES, false));
		EXPECT_FALSE(PartsOff(mem) & 2);
		EXPECT_TRUE(PartsOff(mem) & 5);
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
		EXPECT_EQ(mem.Bytes(), before);
	}

	for (const u32 wild : {0u, 2u, 0x01fffffcu, 0xfffffffcu})
	{
		GuestMemory mem = Playing();
		mem.Put(HUD_PARTS + 0x20 + 1 * 4, wild);
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), GAUGES, false));
		EXPECT_FALSE(PartsOff(mem) & 2) << wild;
		EXPECT_TRUE(PartsOff(mem) & 5) << wild;
	}

	// It can become so while it is away, and then a state is saved.
	GuestMemory mem = Playing();
	const u8 flags = mem.Bytes()[HUD_PART + 0xc];
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), GAUGES, false));
	mem.Bytes()[HUD_PART + 0xd] = 1;
	display.PutBack(GAME, mem.Bytes());
	EXPECT_EQ(PartsOff(mem), 0u);
	EXPECT_EQ(mem.Bytes()[HUD_PART + 0xc], flags);
}

TEST(GamePanels, SpiderMan3sGaugesComeBackWithoutTheirList)
{
	ExpectItemsComeBackWithout(GAME, Playing().Bytes(), HUD + 8, 1);
	ExpectItemsComeBackWithout(GAME, Playing().Bytes(), MAP_LOOK + 0xac, 0);

	// Another part, where one of the parts was.
	GuestMemory mem = Playing();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), GAUGES, false));
	mem.Put<u32>(HUD + 8, 1);
	mem.Put<u32>(HUD_PART + 8, 0x12345678);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(PartsOff(mem), 1u);
}

TEST(GamePanels, SpiderMan3sMapHasASwitchOfItsOwn)
{
	GuestMemory mem = Playing(), expected = Playing();
	const std::vector<u8> before = mem.Bytes();
	expected.Put(MAP_LOOK + 0xa8, 5000.0f);
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), Bit(Item::Map), false));
	EXPECT_EQ(mem.Bytes(), expected.Bytes());
	EXPECT_TRUE(AfterLoading().Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), before);
}

TEST(GamePanels, SpiderMan3sDisplayIsLeftAloneWhenItLooksDifferent)
{
	const GuestMemory good = Playing();
	const auto expect_untouched = [&](u32 items, u32 address, u32 value) {
		GuestMemory mem = good;
		mem.Put(address, value);
		const std::vector<u8> before = mem.Bytes();
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), items, false)) << std::hex << address << " " << value;
		EXPECT_EQ(mem.Bytes(), before);
	};
	for (const u32 wild : {0u, 2u, 0x01fffffcu, 0xfffffffcu})
	{
		for (const u32 pointer : {HUD + 0x14, HUD_PARTS + 0x10})
			expect_untouched(GAUGES, pointer, wild);
		expect_untouched(Bit(Item::Map), MAP + 0x38, wild);
	}
	expect_untouched(GAUGES, HUD + 8, 1);
	expect_untouched(GAUGES, HUD_PARTS + 8, 52);
	expect_untouched(Bit(Item::Map), MAP_LOOK + 8, 1);
	expect_untouched(Bit(Item::Map), MAP_LOOK + 0xa8, std::bit_cast<u32>(501.0f));
	expect_untouched(Bit(Item::Map), MAP_LOOK + 0xac, 0);
	expect_untouched(Bit(Item::Map), MAP_LOOK + 0xb0, 0);
}

namespace
{
	constexpr Parts MAP_PART = DISC_PART << 1;
	constexpr int WIDTH = 154, HEIGHT = 394, COLUMNS = 8;

	/// The city with two chunks of streets. The one with the middle of the city in it starts 6000 metres north and 2400 west,
	/// and the next one, which has the same tiles, 300 metres farther north and 150 less far west.
	GuestMemory City()
	{
		GuestMemory mem = Playing();
		mem.Put(TILES + 0x18, CHUNKS);
		PutList(mem, CHUNKS, 33 * 15, 0, 0);
		for (u32 i = 0; i < 2; i++)
		{
			const u32 chunk = CHUNK + i * 0x80;
			mem.Put(CHUNKS + 0x20 + (7 + i) * 4, chunk);
			mem.Put(chunk, 0x53f000);
			mem.Put<u32>(chunk + 0xc, 20 + i);
			mem.Put<u32>(chunk + 0x10, 8 - i);
			mem.Put(chunk + 0x18, CHUNK + 0x100);
			mem.Put(chunk + 0x1c, CHUNK + 0x400);
		}
		mem.Put(CHUNK + 0x110, CHUNK + 0x200);
		PutList(mem, CHUNK + 0x400, 4, CHUNK + 0x1000, 0x1000);
		return mem;
	}

	/// Numbers for a place in the chunk, in metres north and west of the middle of the city.
	void PutPlace(GuestMemory& mem, u32 at, float north, float west, float up)
	{
		mem.Put(at, static_cast<u16>((6131 + north - 6000 + 16) * 128));
		mem.Put(at + 2, static_cast<u16>((2420 + west - 2400 + 16) * 128));
		mem.Put(at + 4, static_cast<u16>((up + 100) * 64));
	}

	void PutTile(GuestMemory& mem, u32 index, u16 piece, u16 turn, float north, float west, float up)
	{
		const u32 tile = CHUNK + 0x200 + index * 12;
		mem.Put(tile, piece);
		mem.Put(tile + 4, turn);
		PutPlace(mem, tile + 6, north, west, up);
		mem.Put(CHUNK + 0x14, index + 1);
		mem.Put(CHUNK + 0x80 + 0x14, index + 1);
	}

	/// The map a game's memory gives, as one picture, or an empty one.
	std::vector<u32> DrawnMap(GuestMemory& mem)
	{
		std::vector<Snapshot> shots = TexturesInMemory(GAME, MAP_PART);
		EXPECT_EQ(shots.size(), 1u);
		EXPECT_FALSE(NeedsGraphicsMemory(shots));
		CaptureMain(shots, mem.Bytes());
		Collector out;
		if (PublishTextures(shots, out.Sink()) != MAP_PART)
		{
			EXPECT_TRUE(out.pictures.empty());
			return {};
		}
		EXPECT_EQ(out.pictures.size(), 64u);
		std::vector<u32> map(WIDTH * HEIGHT * out.pictures.size());
		for (const Picture& p : out.pictures)
		{
			EXPECT_EQ(p.name, "map");
			EXPECT_EQ(p.width, WIDTH);
			EXPECT_EQ(p.height, HEIGHT);
			for (int i = 0; i < WIDTH * HEIGHT; i++)
				map[(p.tile / COLUMNS * HEIGHT + i / WIDTH) * WIDTH * COLUMNS + p.tile % COLUMNS * WIDTH + i % WIDTH] = p.pixels[i];
		}
		return map;
	}

	/// The colour some metres north and west of the middle of the city, and so of the map.
	u32 At(const std::vector<u32>& map, float north, float west)
	{
		const int x = static_cast<int>(std::floor(WIDTH * COLUMNS / 2 - west / 2)), y = static_cast<int>(std::floor(HEIGHT * 4 - north / 2));
		return map.at(y * WIDTH * COLUMNS + x);
	}

	constexpr u32 GROUND = 0xff35312f, LOW = 0xff7f7f7f, HIGH = 0xffffffff;
} // namespace

TEST(GamePanelArt, SpiderMan3sMapHasTheHousesOfTheCity)
{
	GuestMemory mem = City();
	// A house 40 metres long, 20 wide and 5 high, and one 200 metres up over a part of it.
	mem.Put(CHUNK + 0x1000, 0x53ec70);
	mem.Put<u8>(CHUNK + 0x1000 + 0xd, 8);
	mem.Put<u8>(CHUNK + 0x1000 + 0xe, 1);
	mem.Put<u8>(CHUNK + 0x1000 + 0xf, 4);
	PutTile(mem, 0, 0, 0x8000, 10, 5, 195);
	PutTile(mem, 1, 0, 0x8000, -10, 5, 0);
	PutTile(mem, 2, 0, 0xc000, -100, 100, 0); // turned by a quarter
	// Two houses in one piece, which has places of its own.
	mem.Put(CHUNK + 0x2000, 0x53f850);
	mem.Put(CHUNK + 0x2000 + 0x10, CHUNK + 0x2100);
	mem.Put<u32>(CHUNK + 0x2000 + 0x18, 2);
	for (u32 i = 0; i < 2; i++)
	{
		const u32 house = CHUNK + 0x2100 + i * 20;
		mem.Put<u16>(house, 0x8000);
		PutPlace(mem, house + 2, 100, 100.0f + 50 * i, 0);
		mem.Put<u8>(house + 0xd, 4);
		mem.Put<u8>(house + 0xe, 1);
		mem.Put<u8>(house + 0xf, 4);
	}
	PutTile(mem, 3, 1, 0, 0, 0, 0);
	// A building of one triangle, 20 metres from corner to corner along both directions.
	mem.Put(CHUNK + 0x3000, 0x53f400);
	mem.Put(CHUNK + 0x3000 + 0x10, CHUNK + 0x3100);
	PutVector(mem, CHUNK + 0x3000 + 0x18, 0, 0, 0);
	PutVector(mem, CHUNK + 0x3000 + 0x24, 20, 20, 5);
	mem.Put(CHUNK + 0x3000 + 0x30, CHUNK + 0x3200);
	mem.Put<u16>(CHUNK + 0x3000 + 0x34, 1);
	mem.Put<u16>(CHUNK + 0x3200, 3);
	mem.Put<u16>(CHUNK + 0x3106, 0xffff);
	mem.Put<u16>(CHUNK + 0x310e, 0xffff);
	PutTile(mem, 4, 2, 0x8000, -60, 200, 0);
	PutTile(mem, 5, 3, 0, 50, 50, 0); // of a kind that is not on the map
	PutTile(mem, 6, 4, 0, 50, 50, 0); // after the last piece, where there is a pointer to a house too
	mem.Put(CHUNK + 0x420 + 4 * 4, CHUNK + 0x1000);

	const std::vector<u32> map = DrawnMap(mem);
	ASSERT_FALSE(map.empty());
	EXPECT_EQ(At(map, 25, 5), HIGH);
	EXPECT_EQ(At(map, -5, 5), HIGH) << "the higher one is on top";
	EXPECT_EQ(At(map, -25, 5), LOW);
	EXPECT_EQ(At(map, 25, 13), HIGH);
	EXPECT_EQ(At(map, 25, 19), GROUND);
	EXPECT_EQ(At(map, 35, 5), GROUND);
	EXPECT_EQ(At(map, -100, 85), LOW);
	EXPECT_EQ(At(map, -100, 115), LOW);
	EXPECT_EQ(At(map, -115, 100), GROUND);
	EXPECT_EQ(At(map, 100, 100), LOW);
	EXPECT_EQ(At(map, 100, 150), LOW);
	EXPECT_EQ(At(map, 100, 125), GROUND);
	EXPECT_EQ(At(map, -55, 205), LOW);
	EXPECT_EQ(At(map, -43, 217), GROUND);
	EXPECT_EQ(At(map, 50, 50), GROUND);
	EXPECT_EQ(At(map, 300 + 25, 5 - 150), HIGH) << "the next chunk";
	EXPECT_EQ(At(map, 300 + 25, 19 - 150), GROUND);
	EXPECT_EQ(map.front(), GROUND);
	EXPECT_EQ(map.back(), GROUND);
}

TEST(GamePanelArt, SpiderMan3HasNoMapWithoutAWholeCity)
{
	GuestMemory good = City();
	good.Put(CHUNK + 0x1000, 0x53ec70);
	good.Put<u8>(CHUNK + 0x1000 + 0xd, 8);
	good.Put<u8>(CHUNK + 0x1000 + 0xf, 4);
	good.Put(CHUNK + 0x2000, 0x53f850);
	good.Put(CHUNK + 0x2000 + 0x10, CHUNK + 0x2100);
	good.Put<u32>(CHUNK + 0x2000 + 0x18, 1);
	good.Put(CHUNK + 0x3000, 0x53f400);
	good.Put(CHUNK + 0x3000 + 0x10, CHUNK + 0x3100);
	good.Put(CHUNK + 0x3000 + 0x30, CHUNK + 0x3200);
	good.Put<u16>(CHUNK + 0x3000 + 0x34, 1);
	good.Put<u16>(CHUNK + 0x3200, 3);
	for (u16 i = 0; i < 3; i++)
		PutTile(good, i, i, 0x8000, 0, 0, 0);
	ASSERT_FALSE(DrawnMap(good).empty());

	GuestMemory streets = City();
	EXPECT_TRUE(DrawnMap(streets).empty()) << "no houses";
	const auto refused = [&](u32 addr, auto value, const char* what) {
		GuestMemory bad = good;
		bad.Put(addr, value);
		EXPECT_TRUE(DrawnMap(bad).empty()) << what;
	};
	refused(CHUNKS + 8, 20u * 11, "the inside of a building");
	refused(CHUNKS + 8, 0u, "nothing loaded");
	refused(CHUNK, 0x53f001u, "something else in place of a chunk");
	refused(CHUNK + 0x14, 0xffffffffu, "far too many tiles");
	refused(CHUNK + 0xc, 1000u, "a chunk outside the city");
	refused(CHUNK + 0x2000 + 0x18, 0xffffffffu, "far too many houses");
	refused(CHUNK + 0x3200, u16(2000), "far too many corners");
	refused(CHUNK + 0x3200, u16(2), "too few corners");
	refused(CHUNK + 0x3000 + 0x34, u16(0xffff), "far too many strips");
	refused(CHUNK + 0x3000 + 0x24, NOT_A_NUMBER, "not a size");
	for (const u32 pointer : {SYSTEMS + 66 * 4, TILES + 0x18, CHUNKS + 0x10, CHUNKS + 0x20 + 7 * 4, CHUNK + 0x18, CHUNK + 0x110,
			 CHUNK + 0x2000 + 0x10, CHUNK + 0x3000 + 0x10, CHUNK + 0x3000 + 0x30})
	{
		SCOPED_TRACE(testing::Message() << std::hex << pointer);
		for (const u32 wild : {2u, 0x02000000u, 0xfffffffcu})
			refused(pointer, wild, "a wild pointer");
	}
}

TEST(GamePanelArt, SpiderMan3sIconsAreFoundThroughItsStyles)
{
	GuestMemory mem = Playing();
	constexpr u32 info = ICON + 11 * 0x100, texture = 0x009d0000, palette = 0x009d0100, pixels = 0x009e0000, colours = 0x009f0000;
	mem.Put(info, 0x541520);
	mem.Put(info + 0x2c, texture);
	mem.Put(texture, 0x555870);
	mem.Put(texture + 0x40, palette);
	mem.Put(texture + 0x44, pixels);
	mem.Put<u16>(texture + 0x58, 64);
	mem.Put<u16>(texture + 0x5a, 64);
	mem.Put<u8>(texture + 0x5c, 0x14);
	mem.Put(palette, 0x555870);
	mem.Put(palette + 0x44, colours);
	const std::vector<u8> table = LinearPalette(4);
	std::copy(table.begin(), table.end(), mem.Bytes().begin() + colours);
	std::fill_n(mem.Bytes().begin() + pixels, 64 * 64 / 2, u8(0x55));

	const auto published = [](GuestMemory& from) {
		std::vector<Snapshot> shots = TexturesInMemory(GAME, AllParts(GAME) & ~MAP_PART);
		CaptureMain(shots, from.Bytes());
		Collector out;
		PublishTextures(shots, out.Sink());
		std::string names;
		for (const Picture& p : out.pictures)
		{
			names += p.name + " ";
			EXPECT_EQ(p.width, 64);
			EXPECT_EQ(p.height, 64);
			EXPECT_EQ(p.pixels, std::vector<u32>(64 * 64, ArgbColour(5)));
		}
		return names;
	};
	EXPECT_EQ(published(mem), "icon11 ");
	for (const u32 pointer : {MAP + 0x5c, STYLES + 0x20 + 11 * 4, STYLE + 11 * 0x100 + 0x48, info + 0x2c, texture + 0x40, texture + 0x44, palette + 0x44})
	{
		SCOPED_TRACE(testing::Message() << std::hex << pointer);
		for (const u32 wild : {0u, 2u, 0x01fffffcu, 0xfffffffcu})
		{
			GuestMemory bad = mem;
			bad.Put(pointer, wild);
			EXPECT_EQ(published(bad), "");
		}
	}
	mem.Put<u16>(texture + 0x58, 128);
	EXPECT_EQ(published(mem), "") << "another size";
}

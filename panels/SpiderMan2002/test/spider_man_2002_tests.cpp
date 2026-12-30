// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Spider-Man, the game of the first film: the reader, what comes off its screen, and its pictures.

#include "panels/SpiderMan2002/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <cmath>
#include <cstring>
#include <map>
#include <string>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::SpiderMan2002;
	constexpr u32 STATE = 0x1a00000, INTERFACE = 0x1a01000, SCRIPT = 0x1a02000, INTERFACE_LIST = 0x1a03000, SCRIPT_LIST = 0x1a04000;
	constexpr u32 HERO = 0x1a10000, COMPASS = 0x1a11000, ALTIMETER = 0x1a12000, CLOCK = 0x1a13000, LEAD = 0x1a14000, BODY = 0x1a15000;
	constexpr u32 ABILITIES = 0x1a16000, ABILITY_LIST = 0x1a17000, WEB = 0x1a18000, PLACE = 0x1a19000, CAMERA = 0x1a1a000, MATRIX = 0x1a1b000, GLOW = 0x1a1c000;
	constexpr u32 DARK = 0x1a1d000, FIRST = 0x1b00000, COUNTER = FIRST, NUMBER = FIRST + 0x1000, FOE = 0x1c00000, NAMES = 0x1d00000, PICTURES = 0x1d80000;
	constexpr u32 TEXT = 0x1a20000, STRING = 0x1a21000, NOTHING = 0x42d068;

	struct Method
	{
		Item item;
		u32 address, draws;
	};
	constexpr Method METHODS[] = {{Item::Health, 0x53be8c, 0x347038}, {Item::Compass, 0x53c75c, 0x3446d0}, {Item::Altitude, 0x53c004, 0x3453e0},
		{Item::Foe, 0x53c17c, 0x3469d8}, {Item::Foe, 0x53c46c, 0x3461e0}, {Item::Clock, 0x546824, 0x3b0970}};

	u32 WordAt(const std::vector<u8>& memory, u32 address)
	{
		u32 value;
		std::memcpy(&value, &memory[address], sizeof(value));
		return value;
	}

	/// Adds a part to one of the two lists.
	void Add(GuestMemory& mem, u32 owner, u32 part, u32 kind, u32 flags = 0x63)
	{
		const u32 end = WordAt(mem.Bytes(), owner + 0x1c);
		mem.Put(end, part);
		mem.Put(owner + 0x1c, end + 4);
		mem.Put(part, flags);
		mem.Put(part + 0x160, kind);
	}

	void PutText(GuestMemory& mem, u32 address, const std::string& text) { std::memcpy(&mem.Bytes()[address], text.c_str(), text.size() + 1); }

	/// The i-th picture that the script of the level shows.
	u32 AddPicture(GuestMemory& mem, u32 i, const std::string& name, u32 flags = 0x63)
	{
		const u32 part = FIRST + i * 0x1000, picture = NAMES + i * 0x1000;
		Add(mem, SCRIPT, part, 0x561ca0, flags);
		mem.Put(part + 0x1c4, picture);
		PutText(mem, picture + 0x40, name);
		return part;
	}

	void AddNumber(GuestMemory& mem, u32 i, const std::string& text, float across = 0.844f, float down = 0.185f)
	{
		const u32 part = FIRST + i * 0x1000;
		Add(mem, SCRIPT, part, 0x5619a0);
		mem.Put(part + 0x3c, across);
		mem.Put(part + 0x40, down);
		mem.Put(part + 0x18, part + 0x800);
		mem.Put(part + 0x1c, part + 0x804);
		mem.Put(part + 0x800, TEXT + i * 0x1000);
		mem.Put<u32>(TEXT + i * 0x1000, 0x61);
		mem.Put<u32>(TEXT + i * 0x1000 + 0x160, 0x561b28);
		mem.Put(TEXT + i * 0x1000 + 0xbc, 1.0f);
		mem.Put(TEXT + i * 0x1000 + 0x16c, STRING + i * 0x10);
		PutText(mem, STRING + i * 0x10, text);
	}

	u32 FoeOf(u32 i) { return FOE + i * 0x3000; }

	void AddFoe(GuestMemory& mem, u32 i, u32 kind, s32 side, s32 health, u32 flags = 0x61)
	{
		const u32 foe = FoeOf(i);
		Add(mem, INTERFACE, foe, kind, flags);
		mem.Put(foe + 0x1d8, side);
		mem.Put(foe + 0x1cc, 200.0f);
		mem.Put(foe + 0x1d0, 50.0f);
		mem.Put(foe + 0x1d4, foe + 0x1000);
		mem.Put(foe + 0x10c8, foe + 0x2000);
		mem.Put(foe + 0x2008, health);
		mem.Put<s32>(foe + 0x2010, 400);
	}

	/// On a roof with a goal to his right, as the camera looks along x.
	GuestMemory OnTheRoof()
	{
		GuestMemory mem;
		mem.Put(0x50fdbc, STATE);
		mem.Put(STATE + 0x64, INTERFACE);
		mem.Put(STATE + 0x68, SCRIPT);
		mem.Put<u32>(INTERFACE, 0x21);
		mem.Put<u32>(INTERFACE + 0x160, 0x53bb10);
		mem.Put<u32>(SCRIPT + 0x160, 0x546620);
		mem.Put(INTERFACE + 0x18, INTERFACE_LIST);
		mem.Put(INTERFACE + 0x1c, INTERFACE_LIST);
		mem.Put(SCRIPT + 0x18, SCRIPT_LIST);
		mem.Put(SCRIPT + 0x1c, SCRIPT_LIST);
		mem.Put(INTERFACE + 0x168, HERO);
		mem.Put(INTERFACE + 0x184, COMPASS);
		mem.Put(INTERFACE + 0x188, ALTIMETER);
		Add(mem, INTERFACE, HERO, 0x53be00, 0x61);
		Add(mem, INTERFACE, COMPASS, 0x53c6d0, 0x61);
		Add(mem, INTERFACE, ALTIMETER, 0x53bf78, 0x61);
		mem.Put(SCRIPT + 0x164, CLOCK);
		mem.Put<u32>(CLOCK, 0x68);
		mem.Put<u32>(CLOCK + 0x160, 0x546798);
		mem.Put(HERO + 0x16c, DARK);
		mem.Put<u32>(DARK, 0x6a);
		mem.Put(0x50b304, LEAD);
		mem.Put(LEAD + 0x134, LEAD + 0x200);
		const u32 player = LEAD + 0x200;
		mem.Put(player + 0x60, BODY);
		mem.Put(player + 0xc0, ABILITIES);
		mem.Put(player + 0xc8, LEAD + 0x800);
		mem.Put<s32>(LEAD + 0x808, 150);
		mem.Put<s32>(LEAD + 0x810, 200);
		mem.Put(BODY + 0x30, 10.0f);
		mem.Put(BODY + 0x34, 60.0f);
		mem.Put(BODY + 0x38, 20.0f);
		mem.Put(ABILITIES + 0x90, ABILITY_LIST);
		mem.Put(ABILITIES + 0x94, ABILITY_LIST + 8);
		mem.Put(ABILITY_LIST, WEB + 0x800);
		mem.Put(ABILITY_LIST + 4, WEB);
		mem.Put<u32>(WEB + 0x818, 0x1710767a);
		mem.Put(WEB + 0xbb0, 7.0f);
		mem.Put(WEB + 0xbb8, 10.0f);
		mem.Put<u32>(WEB + 0x18, 0x1710767a);
		mem.Put<u32>(WEB + 0x1c, 0x89f61352);
		mem.Put(WEB + 0x3b0, 60.0f);
		mem.Put(WEB + 0x3b4, 20.0f);
		mem.Put(WEB + 0x3b8, 120.0f);
		mem.Put(ABILITIES + 0x48, PLACE);
		mem.Put(PLACE + 0x8a4, 10.0f);
		mem.Put(PLACE + 0x8a8, 110.0f);
		mem.Put(ALTIMETER + 0x188, 85.0f);
		mem.Put(COMPASS + 0x168, 10.0f);
		mem.Put(COMPASS + 0x170, 50.0f);
		mem.Put(COMPASS + 0x164, GLOW);
		mem.Put(GLOW + 0x164, GLOW + 0x200);
		mem.Put(GLOW + 0x300, GLOW + 0x400);
		mem.Put(GLOW + 0x40c, GLOW + 0x500);
		mem.Put<u32>(GLOW + 0x564, 1);
		mem.Put(0x50fdb0, CAMERA);
		mem.Put(CAMERA + 0x18, CAMERA + 0x100);
		mem.Put(CAMERA + 0x14c, CAMERA + 0x200);
		mem.Put(CAMERA + 0x260, MATRIX);
		mem.Put(MATRIX + 8, 1.0f);
		mem.Put(MATRIX + 0x20, 1.0f);
		for (const Method& method : METHODS)
			mem.Put(method.address, method.draws);
		return mem;
	}

	s32 Value(const GuestMemory& mem, u32 value) { return mem.Read(GAME)[Points + value]; }

	void ShowClock(GuestMemory& mem)
	{
		mem.Put<u32>(CLOCK, 0x69);
		const s32 digits[] = {2, 4, 3, 7};
		for (u32 i = 0; i < 4; i++)
			mem.Put(CLOCK + 0x19c + i * 4, digits[i]);
		mem.Put(CLOCK + 0x164, CLOCK + 0x400);
		mem.Put(CLOCK + 0x4b0, 0.0f);
		mem.Put(CLOCK + 0x4b4, 1.0f);
		mem.Put(CLOCK + 0x4b8, 0.2f);
	}
} // namespace

TEST(GamePanels, SpiderMan2002ShowsHimAndTheWay)
{
	const Frame f = OnTheRoof().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	const s32 expected[] = {SPIDER_2002_HAS_HERO | SPIDER_2002_HAS_COMPASS | SPIDER_2002_HAS_ALTIMETER, 750, 0, 400, 900, 12, 6, 0, 0, -1, -1, 0, 0};
	for (size_t i = 0; i < std::size(expected); i++)
		EXPECT_EQ(f[Points + i], expected[i]) << i;
	EXPECT_GT(f[Scene], 0);
}

TEST(GamePanels, SpiderMan2002HasOnlyWhatTheGameShows)
{
	const auto without = [](u32 part) {
		GuestMemory mem = OnTheRoof();
		mem.Put<u32>(part, 0x60);
		return mem.Read(GAME);
	};
	const Frame hero = without(HERO), compass = without(COMPASS), altimeter = without(ALTIMETER);
	EXPECT_EQ(hero[Points + SPIDER_2002_PARTS], SPIDER_2002_HAS_COMPASS | SPIDER_2002_HAS_ALTIMETER);
	EXPECT_EQ(hero[Points + SPIDER_2002_HEALTH], 0);
	EXPECT_EQ(compass[Points + SPIDER_2002_PARTS], SPIDER_2002_HAS_HERO | SPIDER_2002_HAS_ALTIMETER);
	EXPECT_EQ(compass[Points + SPIDER_2002_ANGLE], 0);
	EXPECT_EQ(altimeter[Points + SPIDER_2002_PARTS], SPIDER_2002_HAS_HERO | SPIDER_2002_HAS_COMPASS);
	EXPECT_EQ(altimeter[Points + SPIDER_2002_CELL], 0);
	GuestMemory mem = OnTheRoof();
	mem.Put<u32>(DARK, 0x6b);
	mem.Put<u32>(GLOW + 0x564, 0);
	mem.Put(HERO + 0x17c, 0.5f);
	EXPECT_EQ(Value(mem, SPIDER_2002_PARTS), 0x15 | SPIDER_2002_IS_DARK | SPIDER_2002_IS_THERE);
	EXPECT_EQ(Value(mem, SPIDER_2002_FLASH), 500);
}

TEST(GamePanels, SpiderMan2002PointsToTheGoal)
{
	const struct
	{
		float x, z;
		s32 angle;
	} WAYS[] = {{20, 20, 0}, {10, 30, 900}, {0, 20, 1800}, {10, 10, 2700}, {20, 30, 450}, {20, 19.999f, 0}, {20, 10, 3150}, {NAN, 0, -1}};
	for (const auto& [x, z, angle] : WAYS)
	{
		GuestMemory mem = OnTheRoof();
		mem.Put(COMPASS + 0x168, x);
		mem.Put(COMPASS + 0x170, z);
		EXPECT_EQ(Value(mem, SPIDER_2002_ANGLE), angle) << x << " " << z;
	}
	for (const u32 pointer : {0x50fdb0u, CAMERA + 0x18, CAMERA + 0x14c, CAMERA + 0x260})
	{
		GuestMemory mem = OnTheRoof();
		mem.Put<u32>(pointer, 0);
		EXPECT_EQ(Value(mem, SPIDER_2002_ANGLE), -1) << std::hex << pointer;
	}
	// Turned by a quarter: ahead is now along z.
	GuestMemory mem = OnTheRoof();
	mem.Put(MATRIX, -1.0f);
	mem.Put(MATRIX + 8, 0.0f);
	mem.Put(MATRIX + 0x20, 0.0f);
	mem.Put(MATRIX + 0x28, 1.0f);
	EXPECT_EQ(Value(mem, SPIDER_2002_ANGLE), 0);
}

TEST(GamePanels, SpiderMan2002HasTheHeightInCells)
{
	const std::pair<float, s32> HEIGHTS[] = {{110, 0}, {500, 0}, {106, 0}, {105.8f, 1}, {15.5f, 22}, {15.4f, 23}, {10, 23}, {-90, 23}, {NAN, 0}};
	for (const auto& [height, cell] : HEIGHTS)
	{
		GuestMemory mem = OnTheRoof();
		mem.Put(BODY + 0x34, height);
		mem.Put(ALTIMETER + 0x188, height);
		EXPECT_EQ(Value(mem, SPIDER_2002_CELL), cell) << height;
		EXPECT_EQ(Value(mem, SPIDER_2002_GOAL_CELL), cell) << height;
	}
	GuestMemory mem = OnTheRoof();
	mem.Put<u32>(ABILITIES + 0x48, 0);
	EXPECT_EQ(Value(mem, SPIDER_2002_CELL), 9) << "from 0 to 100 where the place says nothing";
	mem = OnTheRoof();
	mem.Put(PLACE + 0x8a8, 10.0f);
	EXPECT_EQ(Value(mem, SPIDER_2002_PARTS), SPIDER_2002_HAS_HERO | SPIDER_2002_HAS_COMPASS) << "no height at all";
}

TEST(GamePanels, SpiderMan2002KeepsItsNumbersInTheirPlaces)
{
	const struct
	{
		u32 address;
		s32 value;
		u32 field;
		s32 expected;
	} NUMBERS[] = {{LEAD + 0x808, -5, SPIDER_2002_HEALTH, 0}, {LEAD + 0x808, 900, SPIDER_2002_HEALTH, 1000}, {LEAD + 0x810, 0, SPIDER_2002_HEALTH, 0}, {ABILITIES + 0x90, 0, SPIDER_2002_WEB, 0},
		{ABILITIES + 0x94, ABILITY_LIST - 4, SPIDER_2002_WEB, 0}, {ABILITIES + 0x94, ABILITY_LIST + 0x100, SPIDER_2002_WEB, 0}, {ABILITIES + 0x94, ABILITY_LIST + 4, SPIDER_2002_WEB, 0}, {WEB + 0x18, 1, SPIDER_2002_WEB, 0}};
	for (const auto& [address, value, field, expected] : NUMBERS)
	{
		GuestMemory mem = OnTheRoof();
		mem.Put(address, value);
		EXPECT_EQ(Value(mem, field), expected) << std::hex << address << " " << value;
	}
	for (const auto& [web, share] : std::initializer_list<std::pair<float, s32>>{{0, 0}, {20, 0}, {500, 1000}, {NAN, 0}})
	{
		GuestMemory mem = OnTheRoof();
		mem.Put(WEB + 0x3b0, web);
		EXPECT_EQ(Value(mem, SPIDER_2002_WEB), share) << web;
	}
}

TEST(GamePanels, SpiderMan2002HasAClockWhenTimeRunsOut)
{
	GuestMemory mem = OnTheRoof();
	ShowClock(mem);
	EXPECT_EQ(Value(mem, SPIDER_2002_PARTS), 0x15 | SPIDER_2002_HAS_CLOCK);
	EXPECT_EQ(Value(mem, SPIDER_2002_TIME), 1637);
	EXPECT_EQ(Value(mem, SPIDER_2002_TIME_COLOUR), 0x00ff33);
	for (u32 i = 0; i < 4; i++)
		mem.Put<s32>(CLOCK + 0x19c + i * 4, i % 2 ? -3 : 50);
	EXPECT_EQ(Value(mem, SPIDER_2002_TIME), 5490);
	mem.Put<u32>(CLOCK + 0x164, 0);
	EXPECT_EQ(Value(mem, SPIDER_2002_TIME_COLOUR), 0);
	mem.Put<u32>(CLOCK + 0x160, 0);
	EXPECT_EQ(Value(mem, SPIDER_2002_PARTS), 0x15);
}

TEST(GamePanels, SpiderMan2002ShowsTheFoesInTheirOrder)
{
	GuestMemory mem = OnTheRoof();
	AddFoe(mem, 0, 0x53c3e0, 1, 100, 0x60);
	AddFoe(mem, 1, 0x53c0f0, -1, 200);
	AddFoe(mem, 2, 0x53c3e0, 1, 300);
	const Frame two = mem.Read(GAME);
	const s32 expected[] = {SPIDER_2002_FOE_SHOWN | SPIDER_2002_FOE_SHIELD, 500, 250, SPIDER_2002_FOE_SHOWN | SPIDER_2002_FOE_LEFT, 750, 0, 0, 0, 0};
	for (size_t i = 0; i < std::size(expected); i++)
		EXPECT_EQ(two[Points + SPIDER_2002_FOES_FIRST + i], expected[i]) << i;
	EXPECT_NE(two[Scene], OnTheRoof().Read(GAME)[Scene]) << "their faces are loaded";
	AddFoe(mem, 3, 0x53c3e0, -1, 400);
	AddFoe(mem, 4, 0x53c3e0, -1, 40);
	const Frame many = mem.Read(GAME);
	EXPECT_EQ(many[Points + SPIDER_2002_FOES_FIRST + 7], 1000);
	EXPECT_EQ(many[Points + SPIDER_2002_FOES_FIRST + 9], 0) << "no more than three";
	mem.Put<u32>(FoeOf(1) + 0x1d4, 0);
	EXPECT_EQ(Value(mem, SPIDER_2002_FOES_FIRST + 1), 0) << "nobody";
	mem.Put(INTERFACE + 0x1c, INTERFACE_LIST + 2049 * 4);
	EXPECT_EQ(Value(mem, SPIDER_2002_FOES_FIRST), 0) << "no such list";
	mem.Put(INTERFACE + 0x1c, INTERFACE_LIST - 4);
	EXPECT_EQ(Value(mem, SPIDER_2002_FOES_FIRST), 0) << "no such list";
}

TEST(GamePanels, SpiderMan2002CountsWhatTheLevelCounts)
{
	const auto with = [](const std::string& text, float across = 0.844f, float down = 0.185f) {
		GuestMemory mem = OnTheRoof();
		AddPicture(mem, 0, "ib_slayer");
		AddNumber(mem, 1, text, across, down);
		return mem;
	};
	EXPECT_EQ(Value(with("19"), SPIDER_2002_COUNT), 19);
	EXPECT_EQ(Value(with("19"), SPIDER_2002_PARTS), 0x15 | SPIDER_2002_HAS_COUNT);
	EXPECT_NE(with("19").Read(GAME)[Scene], OnTheRoof().Read(GAME)[Scene]) << "it has a sign of its own";
	EXPECT_EQ(Value(with("0"), SPIDER_2002_COUNT), 0);
	EXPECT_EQ(Value(with("999"), SPIDER_2002_COUNT), 999);
	for (const char* text : {"", "1000", "Go", "1/2", "7:"})
		EXPECT_EQ(Value(with(text), SPIDER_2002_COUNT), -1) << text;
	for (const auto& [across, down] : {std::pair(0.5f, 0.185f), std::pair(0.95f, 0.185f), std::pair(0.844f, 0.1f), std::pair(0.844f, 0.7f)})
		EXPECT_EQ(Value(with("19", across, down), SPIDER_2002_COUNT), -1) << across << " " << down;
	GuestMemory mem = with("19");
	mem.Put<u32>(TEXT + 0x1000, 0x60);
	EXPECT_EQ(Value(mem, SPIDER_2002_COUNT), -1) << "the text is hidden";
	mem = with("19");
	mem.Put<u32>(TEXT + 0x1000 + 0x160, 0);
	EXPECT_EQ(Value(mem, SPIDER_2002_COUNT), -1) << "no text";
	mem = with("19");
	mem.Put(NUMBER + 0x1c, NUMBER + 0x808);
	EXPECT_EQ(Value(mem, SPIDER_2002_COUNT), -1) << "more than a number";
	mem = with("19");
	mem.Put<u32>(NUMBER, 0x62);
	mem.Put<u32>(COUNTER, 0x62);
	EXPECT_EQ(Value(mem, SPIDER_2002_COUNT), -1) << "the game hides it";
	EXPECT_EQ(Value(mem, SPIDER_2002_PARTS), 0x15);
}

TEST(GamePanels, SpiderMan2002HasASceneForEachSetOfPictures)
{
	GuestMemory mem = OnTheRoof();
	const auto name = [&](u32 part, u32 picture, const std::string& text) {
		mem.Put(part + 0x1c4, picture);
		PutText(mem, picture + 0x40, text);
	};
	const auto scene = [&]() { return mem.Read(GAME)[Scene]; };
	mem.Put(HERO + 0x168, HERO + 0x800);
	name(HERO + 0x800, HERO + 0xa00, "ib_spideywrestle");
	AddFoe(mem, 0, 0x53c3e0, 1, 100);
	mem.Put(FoeOf(0) + 0x1c4, FoeOf(0) + 0x2800);
	name(FoeOf(0) + 0x2800, FoeOf(0) + 0x2a00, "ib_vulture");
	const u32 sign = AddPicture(mem, 0, "ib_slayer");
	AddPicture(mem, 1, "ib_vulturechase");
	AddPicture(mem, 2, "a_green_off");

	const s32 before = scene();
	mem.Put<s32>(LEAD + 0x808, 20);
	mem.Put<s32>(FoeOf(0) + 0x2008, 20);
	PutText(mem, NAMES + 0x2040, "a_green_on");
	EXPECT_EQ(scene(), before) << "the letters are not pictures";
	const struct
	{
		u32 at;
		const char *text, *own;
	} NAMED[] = {{HERO + 0xa40, "ib_spidey", "ib_spideywrestle"}, {FoeOf(0) + 0x2a40, "ib_shocker", "ib_vulture"}, {NAMES + 0x40, "ib_bomb", "ib_slayer"},
		{NAMES + 0x1040, "e_chase_bar", "ib_vulturechase"}, {NAMES + 0x1040, "ib_vulturechasd", "ib_vulturechase"},
		{NAMES + 0x1040, "ib_vulturechasf", "ib_vulturechase"}};
	for (const auto& [at, text, own] : NAMED)
	{
		PutText(mem, at, text);
		EXPECT_NE(scene(), before) << text << " at the same place";
		PutText(mem, at, own);
		EXPECT_EQ(scene(), before) << own;
	}
	mem.Put<u32>(sign, 0x62);
	EXPECT_NE(scene(), before) << "it is no longer shown";
}

TEST(GamePanels, SpiderMan2002ShowsTheChaseAndTheLetters)
{
	GuestMemory mem = OnTheRoof();
	AddPicture(mem, 0, "ib_vulturechase");
	AddPicture(mem, 1, "e_chase_bar");
	const u32 chaser = AddPicture(mem, 2, "e_chase_bar_spider");
	mem.Put(chaser + 0x3c, 0.55144417f);
	EXPECT_EQ(Value(mem, SPIDER_2002_CHASE), 369);
	EXPECT_EQ(Value(mem, SPIDER_2002_PARTS), 0x15) << "nothing is counted";
	EXPECT_NE(mem.Read(GAME)[Scene], OnTheRoof().Read(GAME)[Scene]);
	mem.Put(chaser + 0x3c, 0.2f);
	EXPECT_EQ(Value(mem, SPIDER_2002_CHASE), 0);
	mem.Put(chaser + 0x3c, 0.9f);
	EXPECT_EQ(Value(mem, SPIDER_2002_CHASE), 1000);
	mem.Put<u32>(chaser, 0x62);
	EXPECT_EQ(Value(mem, SPIDER_2002_CHASE), -1);

	mem = OnTheRoof();
	const char* names[] = {"a_green_off", "a_green_on", "b_blue_on", "c_yellow_off", "d_red_on", "d_red", "lockon"};
	for (u32 i = 0; i < std::size(names); i++)
		AddPicture(mem, i, names[i], i ? 0x63 : 0x62);
	EXPECT_EQ(Value(mem, SPIDER_2002_KEYS), 0xbf);
	mem.Put<u32>(FIRST, 0x63);
	mem.Put<u32>(FIRST + 0x1000, 0x62);
	EXPECT_EQ(Value(mem, SPIDER_2002_KEYS), 0xaf);
	const char* letters[] = {"a_green", "b_blue", "c_yellow", "d_red"};
	for (u32 i = 0; i < std::size(letters); i++)
	{
		for (const bool lit : {false, true})
		{
			mem = OnTheRoof();
			AddPicture(mem, 0, std::string(letters[i]) + (lit ? "_on" : "_off"));
			EXPECT_EQ(Value(mem, SPIDER_2002_KEYS), (lit ? 0x11 : 1) << i) << letters[i] << lit;
		}
	}
}

TEST(GamePanels, SpiderMan2002HasAPageOnlyInPlay)
{
	const GuestMemory mem = OnTheRoof();
	ExpectRejected<u32>(mem, GAME, 0x50fdbc, 0, "no game");
	ExpectRejected<u32>(mem, GAME, STATE + 0x1ac, 1, "a film or a menu");
	ExpectRejected<u32>(mem, GAME, STATE + 0x64, 0, "no interface");
	ExpectRejected<u32>(mem, GAME, STATE + 0x68, 0, "no script");
	ExpectRejected<u32>(mem, GAME, INTERFACE + 0x160, 0x53bb14, "not the interface");
	ExpectRejected<u32>(mem, GAME, SCRIPT + 0x160, 0x546624, "not the script's");
	ExpectRejected<u32>(mem, GAME, INTERFACE, 0x20, "it is hidden");
	ExpectRejected<u32>(mem, GAME, INTERFACE + 0x168, 0, "no hero");
	ExpectRejected<u32>(mem, GAME, INTERFACE + 0x184, 0, "no compass");
	ExpectRejected<u32>(mem, GAME, INTERFACE + 0x188, 0, "no altimeter");
	ExpectRejected<u32>(mem, GAME, HERO + 0x160, 0, "not the hero");
	ExpectRejected<u32>(mem, GAME, 0x50b304, 0, "no characters");
	ExpectRejected<u32>(mem, GAME, LEAD + 0x134, 0, "no player");
	ExpectRejected<u32>(mem, GAME, LEAD + 0x260, 0, "he is nowhere");
	ExpectRejected<u32>(mem, GAME, LEAD + 0x2c0, 0, "he can do nothing");
	ExpectRejected<u32>(mem, GAME, LEAD + 0x2c8, 0, "he has no life");
}

TEST(GamePanels, SpiderMan2002TakesItsDisplayOff)
{
	GuestMemory good = OnTheRoof();
	AddPicture(good, 0, "ib_slayer");
	AddNumber(good, 1, "19");
	AddPicture(good, 2, "lockon");
	const u32 hidden = AddPicture(good, 3, "e_chase_bar", 0x62);
	AddNumber(good, 4, "Go", 0.5f, 0.7f);
	AddPicture(good, 5, "ib_bomb", 0x61);
	ExpectTheReaderDoesNotNotice(GAME, good.Bytes());
	const auto update = [&](u32 items, const auto& check) {
		std::vector<u8> memory = good.Bytes();
		OwnDisplay display;
		EXPECT_EQ(display.Update(GAME, memory, items, false), memory != good.Bytes()) << items;
		check(memory);
		// It comes back by itself, and after the state is loaded.
		std::vector<u8> loaded = memory;
		display.Update(GAME, memory, 0, false);
		OwnDisplay later = AfterLoading();
		later.Update(GAME, loaded, 0, false);
		EXPECT_EQ(memory, good.Bytes()) << items;
		EXPECT_EQ(loaded, good.Bytes()) << items;
	};
	const auto expect = [&](const std::vector<u8>& memory, u32 items) {
		for (const Method& method : METHODS)
			EXPECT_EQ(WordAt(memory, method.address), items & Bit(method.item) ? NOTHING : method.draws) << std::hex << method.address;
		const bool goal = items & Bit(Item::Goal);
		EXPECT_EQ(WordAt(memory, COUNTER), goal ? 0x80000061 : 0x63u);
		EXPECT_EQ(WordAt(memory, hidden), goal ? 0x80000060 : 0x62u) << "the script may show it again";
		EXPECT_EQ(WordAt(memory, TEXT + 0x1000 + 0xbc), goal ? 1u : 0x3f800000u);
		EXPECT_EQ(WordAt(memory, TEXT + 0x4000 + 0xbc), 0x3f800000u) << "another text";
		EXPECT_EQ(WordAt(memory, FIRST + 0x2000), 0x63u) << "the camera's sign";
		EXPECT_EQ(WordAt(memory, FIRST + 0x5000), 0x61u) << "the game does not draw it";
	};
	const u32 both = Bit(Item::Health) | Bit(Item::Ammunition);
	for (const u32 items : {both, Bit(Item::Compass), Bit(Item::Altitude), Bit(Item::Foe), Bit(Item::Clock), Bit(Item::Goal), ~0u})
		update(items, [&](const std::vector<u8>& memory) { expect(memory, items); });
	for (const Item alone : {Item::Health, Item::Ammunition})
		update(Bit(alone), [&](const std::vector<u8>& memory) { EXPECT_EQ(memory, good.Bytes()) << "one draws both"; });
	// Another program, or one that was changed.
	std::vector<u8> other = good.Bytes();
	other[0x53be8c]++;
	const std::vector<u8> before = other;
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, other, ~0u, false));
	EXPECT_EQ(other, before);
}

TEST(GamePanels, SpiderMan2002TakesOnlyANumberFromItsPlace)
{
	constexpr u32 LIGHT = TEXT + 0x1000 + 0xbc, WORDS = STRING + 0x10, CLEAR = 1, FULL = 0x3f800000;
	GuestMemory mem = OnTheRoof();
	AddPicture(mem, 0, "ib_slayer");
	AddNumber(mem, 1, "19");
	OwnDisplay display;
	const auto light = [&](const char* text) {
		PutText(mem, WORDS, text);
		display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false);
		return WordAt(mem.Bytes(), LIGHT);
	};
	EXPECT_EQ(light("19"), CLEAR);
	EXPECT_EQ(light("Go!"), FULL) << "the page has no words";
	EXPECT_EQ(light("999"), CLEAR);
	EXPECT_EQ(light("1000"), FULL) << "nor a number of four digits";
	EXPECT_EQ(light(""), FULL);
	EXPECT_EQ(light("0"), CLEAR);
}

TEST(GamePanels, SpiderMan2002GivesTheSignsBackOnlyToTheirLevel)
{
	GuestMemory mem = OnTheRoof();
	AddPicture(mem, 0, "ib_slayer");
	AddNumber(mem, 1, "19");
	constexpr u32 LIGHT = TEXT + 0x1000 + 0xbc;
	const auto after = [&](const auto& change) {
		std::vector<u8> memory = mem.Bytes();
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, memory, Bit(Item::Goal), false));
		// The level goes, and with it the list that they are found by.
		std::memset(&memory[0x50fdbc], 0, 4);
		change(memory);
		display.Update(GAME, memory, 0, false);
		return memory;
	};
	const std::vector<u8> same = after([](std::vector<u8>& memory) { memory[COUNTER] ^= 1; });
	EXPECT_EQ(WordAt(same, COUNTER), 0x62u) << "the script has hidden it in the meantime";
	EXPECT_EQ(WordAt(same, LIGHT), 0x3f800000u);
	const std::vector<u8> other = after([](std::vector<u8>& memory) { memory[COUNTER + 0x160] ^= 0x55, memory[TEXT + 0x1160] ^= 0x55; });
	EXPECT_EQ(WordAt(other, COUNTER), 0x80000061u) << "something else is there now";
	EXPECT_EQ(WordAt(other, LIGHT), 1u);
}

TEST(GamePanels, SpiderMan2002FindsItsPictures)
{
	GuestMemory mem = OnTheRoof();
	u32 next = 0;
	std::map<std::string, u32> data, heads;
	const auto describe = [&](u32 picture, u32 width, u32 height, u32 depth, const std::string& name) {
		const u32 at = PICTURES + next;
		next += 0x80 + width * height * depth / 8 + 0x400;
		mem.Put(picture + 8, width);
		mem.Put(picture + 0xc, height);
		mem.Put(picture + 0x1c, at);
		data[name] = at + 0x80;
		heads[name] = picture;
		// Each has pixels and colours of its own.
		std::fill_n(mem.Bytes().begin() + at + 0x80, width * height * depth / 8, u8(data.size()));
		std::fill_n(mem.Bytes().begin() + at + 0x80 + width * height * depth / 8, 0x400, u8(0x80 + data.size()));
	};
	const auto part = [&](u32 owner, u32 offset, u32 index) {
		mem.Put(owner + offset, 0x1cc0000 + index * 0x400);
		mem.Put(0x1cc0000 + index * 0x400 + 0x1c4, 0x1cd0000 + index * 0x400);
		return 0x1cd0000 + index * 0x400;
	};
	ShowClock(mem);
	describe(part(HERO, 0x164, 0), 256, 64, 8, "frame");
	describe(part(HERO, 0x168, 1), 64, 64, 8, "hero");
	describe(part(HERO, 0x16c, 2), 64, 64, 8, "hero dark");
	describe(part(ALTIMETER, 0x180, 4), 64, 32, 4, "altimeter low");
	mem.Put<u32>(ALTIMETER + 0x17c, 0x1cc1000 + 0x400 * 3);
	mem.Put<u32>(0x1cc1c00 + 0x1c4, 0x1ce0000);
	describe(0x1ce0000, 64, 128, 4, "altimeter");
	describe(0x1ce0000 + 0x18f0, 128, 128, 4, "ring");
	describe(0x1ce0000 + 0x1b60, 128, 128, 8, "bubble");
	describe(0x1ce0000 + 0x1dd0, 128, 128, 4, "arrow");
	describe(0x1ce0000 + 0x2120, 64, 64, 4, "glow");
	for (u32 i = 0; i < 10; i++)
		describe(part(CLOCK, 0x164 + i * 4, 10 + i), 64, 64, 4, std::to_string(i));
	AddFoe(mem, 0, 0x53c3e0, 1, 100, 0x60);
	for (u32 i = 0; i < 3; i++)
	{
		AddFoe(mem, i + 1, 0x53c3e0, 1, 100);
		describe(part(FoeOf(i + 1), 0x1c4, 24 + i), 64, 64, 8, "foe " + std::to_string(i));
	}
	describe(part(FoeOf(1), 0x1c8, 28), 256, 64, 8, "foe frame");
	const struct
	{
		const char *name, *sign;
		u32 width, height, depth;
	} SIGNS[] = {{"count", "ib_slayer", 64, 64, 8}, {"chased", "ib_vulturechase", 128, 128, 8}, {"chase", "e_chase_bar", 256, 32, 4}, {"chaser", "e_chase_bar_spider", 64, 64, 4}};
	for (u32 i = 0; i < 4; i++)
	{
		const u32 shown = AddPicture(mem, i, SIGNS[i].sign);
		describe(WordAt(mem.Bytes(), shown + 0x1c4), SIGNS[i].width, SIGNS[i].height, SIGNS[i].depth, SIGNS[i].name);
	}
	AddPicture(mem, 5, "ib_generator", 0x62);

	const auto capture = [](const GuestMemory& from) {
		GuestMemory copy = from;
		std::vector<Snapshot> shots = TexturesInMemory(GAME, ~0u);
		CaptureMain(shots, copy.Bytes());
		return shots;
	};
	const std::vector<Snapshot> shots = capture(mem);
	EXPECT_EQ(shots.size(), data.size());
	for (const Snapshot& shot : shots)
	{
		const char* name = shot.texture.name;
		ASSERT_TRUE(data.count(name)) << name;
		ASSERT_TRUE(shot.captured) << name;
		const u32 size = shot.texture.width * shot.texture.height * shot.texture.depth / 8;
		ASSERT_EQ(shot.pixels.size(), size) << name;
		ASSERT_FALSE(shot.palette.empty()) << name;
		const u8 own = mem.Bytes()[data[name]];
		EXPECT_EQ(shot.pixels.front(), own) << name;
		EXPECT_EQ(shot.pixels.back(), own) << name;
		EXPECT_EQ(shot.palette.front(), u8(0x80 + own)) << name;
		EXPECT_EQ(shot.palette.back(), u8(0x80 + own)) << name;
		// One of another size, or without data.
		for (const u32 change : {8u, 0xcu, 0x1cu})
		{
			GuestMemory other = mem;
			other.Put<u32>(heads[name] + change, 0);
			for (const Snapshot& now : capture(other))
				EXPECT_EQ(now.captured, std::string(now.texture.name) != name) << name << " " << now.texture.name << " " << change;
		}
	}
	for (const Snapshot& shot : capture(GuestMemory()))
		EXPECT_FALSE(shot.captured) << shot.texture.name;
}

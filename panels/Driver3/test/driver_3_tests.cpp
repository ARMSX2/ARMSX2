// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Driv3r's panel: its reader, what it takes off the game's screen, and the maps and pictures it makes from the disc.

#include "panels/Driver3/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <functional>
#include <memory>
#include <numbers>
#include <random>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::Driver3;

	// The objects the game keeps, at places made up here, and the words of the program that lead to them.
	constexpr u32 DISPLAY = 0x00a00000, LIST = DISPLAY + 0x1e0, VALUES = 0x00b00000, MAP = 0x00b10000, MISSION = 0x00b20000, NAME = 0x00b30000;
	constexpr u32 DISPLAY_AT = 0x3dc3a4, MISSION_AT = 0x3dc27c;
	constexpr u32 DRAWN = DISPLAY + 0x1e64, OPENING = DISPLAY + 0x1ea4, CLOSING = DISPLAY + 0x1ea8, GROUPS = LIST + 0x1c28;
	constexpr u32 MARKS = MAP + 0x2f0, MARK_COUNT = MAP + 0x2e0, OWN = MAP + 0x620;
	constexpr u32 MAP_LEFT = 0x3f39999a, OUTSIDE = 0x40000000;
	// Left, top, width and height of the small map, and where the game keeps them while it has the map in full.
	constexpr u32 MAP_PLACES[] = {MAP + 0xc, DISPLAY + 0x1ec8, DISPLAY + 0x1f38};
	constexpr std::array<u32, 4> SMALL_MAP = {MAP_LEFT, 0x3f288889, 0x3e4ccccc, 0x3e888888}, FULL_MAP = {0, 0, 0x3f800000, 0x3f800000};

	struct Widget
	{
		u8 type; // 1 for a picture, 2 for a text
		u8 group;
		s16 number;
		s32 picture;
		u32 left;
		u32 item; // the bit of the item it belongs to
		bool shown = false;
	};
	constexpr u32 LIFE = Bit(Item::Health), FELONY = Bit(Item::Heat), DAMAGE = Bit(Item::Energy), WEAPON = Bit(Item::Weapon), FOE = Bit(Item::Foe),
				  CLOCK = Bit(Item::Clock), SPEED = Bit(Item::Speed), ROADS = Bit(Item::Map);
	constexpr Widget WIDGETS[] = {
		{2, 0, 12, -1, 0x3eb9999a, CLOCK}, {2, 0, 13, -1, 0x3d99999a, SPEED}, {2, 0, 24, -1, 0x3d99999a, SPEED}, {1, 0, 15, 0, MAP_LEFT, ROADS},
		{1, 0, 17, 15, 0x3ef33333, 0, true}, // the crosshair
		{1, 1, -1, 19, 0x3d8ccccd, DAMAGE, true}, {1, 1, -1, 4, 0x3e1e6666, DAMAGE, true}, {1, 1, 0, 16, 0x3e233333, DAMAGE, true},
		{1, 1, 25, 5, 0x3e466666, DAMAGE}, {1, 2, -1, 18, 0x3d8ccccd, LIFE, true}, {1, 2, -1, 4, 0x3e1e6666, LIFE, true},
		{1, 2, 1, 16, 0x3e233333, LIFE, true}, {1, 3, -1, 20, 0x3d8ccccd, FELONY, true}, {1, 3, -1, 4, 0x3e1e6666, FELONY, true},
		{1, 3, -1, 5, 0x3e400000, FELONY, true}, {1, 3, 2, 16, 0x3e233333, FELONY, true}, {1, 4, 3, 6, 0x3f533333, WEAPON, true},
		{1, 4, 4, 7, 0x3f533333, WEAPON}, {1, 4, 9, 13, 0x3f533333, WEAPON}, {1, 4, 5, 9, MAP_LEFT, WEAPON}, {1, 4, 6, 10, MAP_LEFT, WEAPON},
		{1, 4, 7, 11, MAP_LEFT, WEAPON}, {1, 4, 8, 12, MAP_LEFT, WEAPON}, {1, 4, 10, 14, MAP_LEFT, WEAPON}, {1, 4, 23, 8, MAP_LEFT, WEAPON},
		{2, 4, 14, -1, MAP_LEFT, WEAPON}, {2, 4, 26, -1, MAP_LEFT, WEAPON, true}, {1, 0, 16, 4, 0x3edccccd, FOE}, {1, 6, 18, 16, 0x3edf3333, FOE},
		{1, 7, 20, 16, 0x3edf3333, FOE}, {1, 8, 21, 16, 0x3edf3333, FOE}, {1, 9, 22, 16, 0x3edf3333, FOE}, {2, 6, 19, -1, 0x3eb9999a, FOE},
		{1, 10, 27, 16, 0x3eac0000, FOE}, {1, 10, 28, 4, 0x3ea9999a, FOE}, {2, 10, 29, -1, 0x3e866666, FOE}, {1, 11, 30, 16, 0x3f093333, FOE},
		{1, 11, 31, 4, 0x3f080000, FOE}, {2, 11, 32, -1, 0x3eeccccd, FOE},
	};
	constexpr u32 COUNT = std::size(WIDGETS);
	constexpr u32 WidgetAt(u32 index) { return LIST + 0x20 + index * 0x70; }
	constexpr u32 LeftOf(u32 index) { return WidgetAt(index) + (WIDGETS[index].type == 2 ? 0x18 : 0x10); }
	u32 WithNumber(s16 number) { return WidgetAt(static_cast<u32>(std::ranges::find(WIDGETS, number, &Widget::number) - WIDGETS)); }

	void Show(GuestMemory& mem, s16 number, bool shown = true) { mem.Put<u8>(WithNumber(number) + 0x60, shown); }

	void PutMark(GuestMemory& mem, u32 index, u32 kind, float x, float z, float turned = 0, u32 look = 0)
	{
		const u32 at = MARKS + index * 0x30;
		mem.Put(at, kind);
		mem.Put(at + 0x10, x);
		mem.Put(at + 0x18, z);
		mem.Put(at + 0x20, turned);
		mem.Put(at + 0x24, look);
		mem.Put(MARK_COUNT, index + 1);
	}

	void PutName(GuestMemory& mem, s16 widget, u32 at, std::u16string_view name)
	{
		mem.Put(WithNumber(widget) + 0x48, at);
		for (u32 i = 0; i <= name.size(); i++)
			mem.Put<u16>(at + i * 2, i < name.size() ? name[i] : 0);
		Show(mem, widget);
	}

	/// Miami by day, 100 metres to the east and 50 to the south of the middle of its map.
	GuestMemory OnFoot()
	{
		GuestMemory mem;
		mem.Put(DISPLAY_AT, DISPLAY);
		mem.Put<u32>(DISPLAY, 0x395ac8);
		mem.Put<u32>(DISPLAY + 4, 1);
		mem.Put(DISPLAY + 0xc, VALUES);
		mem.Put(DISPLAY + 0x10, MAP);
		mem.Put<u32>(DRAWN, 1);
		mem.Put(LIST + 0x1c24, COUNT);
		for (u32 group = 0; group < 16; group++)
			mem.Put<u32>(GROUPS + group * 4, group != 5);
		for (u32 i = 0; i < COUNT; i++)
		{
			const Widget& widget = WIDGETS[i];
			mem.Put(LeftOf(i), widget.left);
			mem.Put(WidgetAt(i) + 0x38, widget.type == 1 ? widget.picture : 0);
			mem.Put<u8>(WidgetAt(i) + 0x60, widget.shown);
			mem.Put(WidgetAt(i) + 0x61, widget.type);
			mem.Put(WidgetAt(i) + 0x62, widget.group);
			mem.Put(WidgetAt(i) + 0x64, widget.number);
		}
		mem.Put(VALUES + 4, LIST);
		mem.Put(VALUES + 0x10, 0.75f);
		mem.Put(VALUES + 0x14, 0.125f);
		mem.Put(VALUES + 0x18, 0.0f);
		mem.Put<s32>(VALUES + 0x38, 0);
		mem.Put<s32>(VALUES + 0x3c, 17);
		mem.Put<s32>(VALUES + 0x40, 999);
		mem.Put<u32>(VALUES + 0x48, 1);
		mem.Put<u32>(MAP, 0x395b28);
		for (const u32 place : MAP_PLACES)
			mem.Put(place, SMALL_MAP);
		mem.Put<u32>(OWN, 2);
		mem.Put(OWN + 0x10, -150.0f);
		mem.Put(OWN + 0x18, -100.0f);
		mem.Put(OWN + 0x20, std::numbers::pi_v<float> / 2);
		PutMark(mem, 0, 5, 250, -650);
		mem.Put(MISSION_AT, MISSION);
		mem.Put<u32>(MISSION, 0x3776b8);
		mem.Put<u32>(MISSION + 0x14, 1);
		return mem;
	}

	/// In a car that is chased, by night, against the clock.
	GuestMemory Driving()
	{
		GuestMemory mem = OnFoot();
		Show(mem, 13);
		Show(mem, 25);
		Show(mem, 12);
		mem.Put<s32>(VALUES + 0x34, 87);
		mem.Put(VALUES + 0x18, 0.4f);
		mem.Put<s32>(VALUES + 0x54, 1);
		mem.Put<s32>(VALUES + 0x58, 23);
		mem.Put<s32>(VALUES + 0x5c, 45);
		mem.Put<u32>(MAP + 0x2c8, 1);
		mem.Put<u32>(MISSION + 0x14, 2);
		PutMark(mem, 1, 3, -160, -110, -std::numbers::pi_v<float> / 2, 0);
		PutMark(mem, 2, 3, -170, -120, 0, 1);
		PutMark(mem, 3, 4, -180, -130, 0, 0);
		return mem;
	}

	std::string NameOf(const Frame& frame, u32 gauge)
	{
		std::string name;
		for (u32 i = 0; i < DRIVER_NAME_SIZE * 4; i++)
		{
			if (const char letter = static_cast<char>(frame[Points + DRIVER_NAMES_AT + gauge * DRIVER_NAME_SIZE + i / 4] >> i % 4 * 8))
				name += letter;
		}
		return name;
	}
	s32 Gauge(DriverMeter meter, s32 level) { return static_cast<s32>(meter) << 16 | level; }
} // namespace

TEST(Driver3, TurnsItsMapWithWhatItFollows)
{
	constexpr u32 TOP = MAP + 0x610;
	GuestMemory mem = OnFoot();
	for (const auto& [quarters, turned] : {std::pair(2.0f, 0), {1.0f, -900}, {1.5f, -450}, {3.0f, 900}, {-.5f, 1350}})
	{
		mem.Put(TOP, quarters * std::numbers::pi_v<float> / 2);
		EXPECT_EQ(mem.Read(GAME)[Turned], turned) << quarters;
	}
	mem.Put(TOP, std::numeric_limits<float>::quiet_NaN());
	EXPECT_EQ(mem.Read(GAME)[Turned], KEEPS_TURN);
	EXPECT_EQ(mem.Read(GAME)[Scene], 1);
}

TEST(Driver3, ReadsHimOnFoot)
{
	const Frame f = OnFoot().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 750);
	EXPECT_EQ(f[Capacity], 1000);
	EXPECT_EQ(f[Heat], 125);
	EXPECT_EQ(f[Condition], 1000);
	EXPECT_EQ(f[Vehicle], 0);
	EXPECT_EQ(f[Held], 1);
	EXPECT_EQ(f[Clip], 17);
	EXPECT_EQ(f[Reserve], -1);
	EXPECT_EQ(f[Shown], DRIVER_HEALTH | DRIVER_FELONY | DRIVER_DAMAGE | DRIVER_MAP);
	EXPECT_EQ(f[TimeLeft], 0);
	EXPECT_EQ(f[Chase], 0);
	EXPECT_EQ(f[DriverMeters], 0);
	EXPECT_EQ(f[Scene], 1);
	EXPECT_EQ(f[East], 1000);
	EXPECT_EQ(f[North], -500);
	EXPECT_EQ(f[Facing], 90);
	ASSERT_EQ(f[Nearby], 1);
	EXPECT_EQ(PointX(f[Points]), 5000);
	EXPECT_EQ(PointY(f[Points]), 5000);
	EXPECT_EQ(f[Points + 1], static_cast<s32>(DriverMark::Goal) << 16);
}

TEST(Driver3, ReadsTheCarAndTheChase)
{
	GuestMemory mem = Driving();
	Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Vehicle], 1);
	EXPECT_EQ(f[Miles], 1);
	EXPECT_EQ(f[Speed], 87);
	EXPECT_EQ(f[Condition], 600);
	EXPECT_EQ(f[TimeLeft], 8345);
	EXPECT_TRUE(f[Shown] & DRIVER_CLOCK);
	EXPECT_EQ(f[Chase], 1);
	EXPECT_EQ(f[Scene], 1) << "the same city by night";
	ASSERT_EQ(f[Nearby], 4);
	EXPECT_EQ(f[Points + 3], static_cast<s32>(DriverMark::Police) << 16 | 270);
	EXPECT_EQ(f[Points + 5], static_cast<s32>(DriverMark::Chasing) << 16 | 180) << "0 is the south";
	EXPECT_EQ(f[Points + 7], static_cast<s32>(DriverMark::Chasing) << 16 | 180);
	EXPECT_EQ(PointX(f[Points + 2]), 900);
	EXPECT_EQ(PointY(f[Points + 2]), -400);

	mem.Put<u32>(VALUES + 0x50, 1);
	EXPECT_EQ(mem.Read(GAME)[TimeLeft], -8345);
	Show(mem, 13, false);
	Show(mem, 24);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Vehicle], 1);
	EXPECT_EQ(f[Miles], 0) << "kilometres";
	mem.Put(OWN + 0x20, -std::numbers::pi_v<float> / 4);
	EXPECT_EQ(mem.Read(GAME)[Facing], 225) << "a turn below 0";
	mem.Put(MAP + 0x610, std::numbers::pi_v<float>);
	EXPECT_EQ(mem.Read(GAME)[Turned], 0) << "the map goes by the place that it follows, not by his own mark";
	mem.Put<s32>(VALUES + 0x34, -3);
	EXPECT_EQ(mem.Read(GAME)[Speed], 0);
	mem.Put<s32>(VALUES + 0x34, 5000);
	EXPECT_EQ(mem.Read(GAME)[Speed], 999);
}

TEST(Driver3, ShowsNoMoreThanTheGame)
{
	// A bar that is not there, by itself or with its group.
	GuestMemory mem = Driving();
	mem.Put<u32>(GROUPS + 3 * 4, 0);
	EXPECT_EQ(mem.Read(GAME)[Shown], DRIVER_HEALTH | DRIVER_DAMAGE | DRIVER_CLOCK | DRIVER_MAP);
	Show(mem, 1, false);
	EXPECT_EQ(mem.Read(GAME)[Shown], DRIVER_DAMAGE | DRIVER_CLOCK | DRIVER_MAP);
	mem.Put<u32>(GROUPS + 1 * 4, 0);
	EXPECT_EQ(mem.Read(GAME)[Shown], DRIVER_CLOCK | DRIVER_MAP);

	// No weapon in his hands, or none on the screen.
	mem = OnFoot();
	mem.Put<s32>(VALUES + 0x38, -1);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Held], 0);
	EXPECT_EQ(f[Clip], 0);
	mem.Put<s32>(VALUES + 0x38, 9);
	EXPECT_EQ(mem.Read(GAME)[Held], 0) << "no such weapon";
	mem.Put<s32>(VALUES + 0x38, 8);
	mem.Put<s32>(VALUES + 0x3c, 6);
	mem.Put<s32>(VALUES + 0x40, 24);
	mem.Put<u32>(VALUES + 0x48, 0);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Held], 9);
	EXPECT_EQ(f[Clip], 6);
	EXPECT_EQ(f[Reserve], 24);
	mem.Put<u32>(GROUPS + 4 * 4, 0);
	EXPECT_EQ(mem.Read(GAME)[Held], 0);
}

TEST(Driver3, HasTheGaugesOfAMission)
{
	struct Case
	{
		s16 widget;
		u32 value;
		DriverMeter meter;
	};
	for (const Case& c : {Case{18, 0x1c, DriverMeter::Health}, {27, 0x20, DriverMeter::Health}, {30, 0x24, DriverMeter::Health},
			 {20, 0x28, DriverMeter::Damage}, {21, 0x2c, DriverMeter::Level}, {22, 0x30, DriverMeter::Middle}})
	{
		GuestMemory mem = OnFoot();
		mem.Put(VALUES + c.value, 0.5f);
		EXPECT_EQ(mem.Read(GAME)[DriverMeters], 0) << c.widget;
		Show(mem, c.widget);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[DriverMeters], 1) << c.widget;
		EXPECT_EQ(f[DriverFirst], Gauge(c.meter, 500)) << c.widget;
		EXPECT_EQ(NameOf(f, 0), "");
		mem.Put(VALUES + c.value, NOT_A_NUMBER);
		EXPECT_EQ(mem.Read(GAME)[DriverMeters], 0) << c.widget;
	}

	GuestMemory mem = OnFoot();
	mem.Put(VALUES + 0x20, 1.0f);
	mem.Put(VALUES + 0x24, 0.25f);
	Show(mem, 27);
	Show(mem, 30);
	PutName(mem, 29, NAME + 2, u"Somebody"); // the game has them at any even address
	PutName(mem, 32, NAME + 0x100, u"Somebody with a name that is longer");
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[DriverMeters], 2);
	EXPECT_EQ(f[DriverFirst], Gauge(DriverMeter::Health, 1000));
	EXPECT_EQ(f[DriverSecond], Gauge(DriverMeter::Health, 250));
	EXPECT_EQ(NameOf(f, 0), "Somebody");
	EXPECT_EQ(NameOf(f, 1), "Somebody with a name tha");
	EXPECT_EQ(f[Nearby], 1) << "the names have a place of their own";

	Show(mem, 29, false);
	EXPECT_EQ(NameOf(mem.Read(GAME), 0), "") << "the game does not show it";

	Show(mem, 18);
	EXPECT_EQ(mem.Read(GAME)[DriverMeters], 2) << "there is room for no more";
	PutName(mem, 29, NAME, u"A\u017Fb");
	mem.Put<u32>(WithNumber(32) + 0x48, 0xfffffff0);
	Show(mem, 18, false);
	f = mem.Read(GAME);
	EXPECT_EQ(NameOf(f, 0), "A");
	EXPECT_EQ(NameOf(f, 1), "");
}

TEST(Driver3, HasNoGaugesOutsideOfPlay)
{
	ExpectRejected<u32>(OnFoot(), GAME, DRAWN, 0, "in a film or while it loads");
	ExpectRejected<u32>(OnFoot(), GAME, OPENING, 1, "on the way to the pause menu");
	ExpectRejected<u32>(OnFoot(), GAME, CLOSING, 1, "in the pause menu");
	ExpectRejected<u32>(OnFoot(), GAME, DISPLAY_AT, 0, "in the main menu");
	ExpectRejected<u32>(OnFoot(), GAME, DISPLAY, 0x395ac0, "another object");
	ExpectRejected<u32>(OnFoot(), GAME, DISPLAY + 4, 0, "a display that is not ready");
	ExpectRejected<u32>(OnFoot(), GAME, DISPLAY + 0xc, 0, "no values");
	ExpectRejected<u32>(OnFoot(), GAME, VALUES + 4, LIST + 4, "the values of another display");
	ExpectRejected<u32>(OnFoot(), GAME, DISPLAY + 0x10, 0, "no map");
	ExpectRejected<u32>(OnFoot(), GAME, MAP, 0x395b20, "another object for the map");
	ExpectRejected<u32>(OnFoot(), GAME, MISSION_AT, 0, "no mission");
	ExpectRejected<u32>(OnFoot(), GAME, MISSION, 0, "another object for the mission");
}

TEST(Driver3, RefusesWrongValues)
{
	for (const u32 value : {0x10u, 0x14u, 0x18u})
	{
		ExpectRejected(OnFoot(), GAME, VALUES + value, 1.1f, "more than all of it");
		ExpectRejected(OnFoot(), GAME, VALUES + value, -0.1f, "less than nothing");
		ExpectRejected(OnFoot(), GAME, VALUES + value, NOT_A_NUMBER, "no number");
	}
	ExpectRejected<s32>(Driving(), GAME, VALUES + 0x54, 100, "minutes");
	ExpectRejected<s32>(Driving(), GAME, VALUES + 0x58, 60, "seconds");
	ExpectRejected<s32>(Driving(), GAME, VALUES + 0x5c, 100, "hundredths");
	ExpectRejected<s32>(Driving(), GAME, VALUES + 0x5c, -1, "hundredths");
	GuestMemory mem = OnFoot();
	mem.Put<s32>(VALUES + 0x54, 100);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1) << "without a clock";
}

TEST(Driver3, KeepsItsGaugesWithoutAMap)
{
	const auto expect_none = [](GuestMemory mem, u32 address, auto value, const char* what) {
		mem.Put(address, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1) << what;
		EXPECT_EQ(f[Health], 750) << what;
		EXPECT_EQ(f[Scene], 0) << what;
		EXPECT_EQ(f[Nearby], 0) << what;
		EXPECT_FALSE(f[Shown] & DRIVER_MAP) << what;
	};
	expect_none(OnFoot(), MISSION + 0x14, 0u, "no city");
	expect_none(OnFoot(), MISSION + 0x14, 7u, "no such city");
	expect_none(OnFoot(), MISSION + 0x14, 0xffffffffu, "a wild city");
	expect_none(OnFoot(), OWN + 0x10, NOT_A_NUMBER, "a wild place");
	expect_none(OnFoot(), OWN + 0x18, 6000.0f, "a place outside");
	expect_none(OnFoot(), OWN + 0x20, 1e9f, "a wild direction");
	GuestMemory mem = OnFoot();
	mem.Put<u32>(MISSION + 0x14, 4);
	EXPECT_EQ(mem.Read(GAME)[Scene], 2);
	mem.Put<u32>(MISSION + 0x14, 5);
	EXPECT_EQ(mem.Read(GAME)[Scene], 3);
	// The place of the player whom the map follows.
	mem = OnFoot();
	mem.Put<u32>(MAP + 0x2c, 1);
	mem.Put<u32>(OWN + 0x30, 2);
	mem.Put(OWN + 0x40, -140.0f);
	EXPECT_EQ(mem.Read(GAME)[East], 1100);
}

TEST(Driver3, KeepsItsMapWhileTheGameWritesTheMarksAnew)
{
	// In every update the game empties the kinds of all marks and then writes them again. The places stay.
	GuestMemory mem = OnFoot();
	mem.Put<u32>(OWN, 0);
	mem.Put<u32>(MARKS, 0);
	mem.Put<u32>(MARK_COUNT, 0);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Scene], 1);
	EXPECT_EQ(f[East], 1000);
	EXPECT_EQ(f[North], -500);
	EXPECT_EQ(f[Facing], 90);
	EXPECT_TRUE(f[Shown] & DRIVER_MAP);
	EXPECT_EQ(f[Nearby], 0);
}

TEST(Driver3, LeavesOutMarksThatAreNone)
{
	GuestMemory mem = OnFoot();
	PutMark(mem, 1, 1, 0, 0);
	PutMark(mem, 2, 6, 0, 0);
	PutMark(mem, 3, 5, NOT_A_NUMBER, 0);
	PutMark(mem, 4, 5, 0, 1e9f);
	PutMark(mem, 5, 5, 0, 0, NOT_A_NUMBER);
	PutMark(mem, 6, 5, 4000, 0);
	PutMark(mem, 7, 5, 0, 0);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 2);
	for (u32 i = 0; i < 20; i++)
		PutMark(mem, i, 5, float(i), 0);
	mem.Put<u32>(MARK_COUNT, 1000);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Nearby], static_cast<s32>(DRIVER_MARKS));
	EXPECT_EQ(NameOf(f, 0), "") << "the marks stay in their part";
}

// ---- The game's own display ----

namespace
{
	void ExpectHidden(GuestMemory mem, u32 items, bool with_map = true)
	{
		GuestMemory expected = mem;
		for (u32 i = 0; i < COUNT; i++)
		{
			if (WIDGETS[i].item & items)
				expected.Put(LeftOf(i), OUTSIDE);
		}
		for (const u32 place : MAP_PLACES)
		{
			if (items & ROADS && with_map)
				expected.Put(place, std::array<u32, 4>{MAP_LEFT, 0x3f7ff972, 0x3e4ccccc, 0x2f000000});
		}
		const std::vector<u8> before = mem.Bytes();
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), items, false));
		EXPECT_TRUE(mem.Bytes() == expected.Bytes()) << std::hex << items;
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
		EXPECT_TRUE(mem.Bytes() == before) << std::hex << items;
	}
	constexpr u32 ALL = LIFE | FELONY | DAMAGE | WEAPON | FOE | CLOCK | SPEED | ROADS;
} // namespace

TEST(Driver3, ItsGaugesLeaveTheScreen)
{
	ExpectTheReaderDoesNotNotice(GAME, OnFoot().Bytes());
	ExpectTheReaderDoesNotNotice(GAME, Driving().Bytes());
	for (const u32 item : {LIFE, FELONY, DAMAGE, WEAPON, FOE, CLOCK, SPEED, ROADS, ALL})
		ExpectHidden(Driving(), item);
}

TEST(Driver3, ItsGaugesComeBackInAStateThatWasSavedWithoutThem)
{
	GuestMemory mem = Driving();
	const std::vector<u8> before = mem.Bytes();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ALL, false));
	EXPECT_TRUE(AfterLoading().Update(GAME, mem.Bytes(), 0, false));
	EXPECT_TRUE(mem.Bytes() == before);
}

TEST(Driver3, ItsMapComesBackFromThePauseMenu)
{
	// The game keeps the place of the small map while its pause menu has the map in full, and so also the one that is written here.
	GuestMemory mem = OnFoot();
	const std::vector<u8> before = mem.Bytes();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ALL, false));
	mem.Put<u32>(DRAWN, 0);
	mem.Put<u32>(CLOSING, 1);
	mem.Put(MAP + 0xc, FULL_MAP);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ALL, false));
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	GuestMemory expected;
	expected.Bytes() = before;
	expected.Put<u32>(DRAWN, 0);
	expected.Put<u32>(CLOSING, 1);
	expected.Put(MAP + 0xc, FULL_MAP);
	EXPECT_TRUE(mem.Bytes() == expected.Bytes());
}

TEST(Driver3, LeavesWidgetsThatItDoesNotKnow)
{
	GuestMemory mem = OnFoot();
	const u32 health = WithNumber(1);
	mem.Put(health + 0x10, 0.5f);
	std::vector<u8> bytes = mem.Bytes();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, bytes, ALL, false));
	float left;
	std::memcpy(&left, &bytes[health + 0x10], 4);
	EXPECT_EQ(left, 0.5f) << "at another place";
	// A frame of a bar goes with its group, and there are only three with a bar.
	for (u32 i = 0; i < COUNT; i++)
	{
		if (WIDGETS[i].type == 1 && WIDGETS[i].number == -1 && WIDGETS[i].picture == 4)
			mem.Put<u8>(WidgetAt(i) + 0x62, 200);
	}
	bytes = mem.Bytes();
	OwnDisplay strange;
	EXPECT_TRUE(strange.Update(GAME, bytes, ALL, false));
	for (u32 i = 0; i < COUNT; i++)
	{
		if (WIDGETS[i].type != 1 || WIDGETS[i].number != -1 || WIDGETS[i].picture != 4)
			continue;
		u32 bits;
		std::memcpy(&bits, &bytes[LeftOf(i)], 4);
		EXPECT_EQ(bits, WIDGETS[i].left) << "of a group without a bar";
	}
	const auto stays = [](GuestMemory other, const char* what) {
		const std::vector<u8> before = other.Bytes();
		OwnDisplay none;
		EXPECT_FALSE(none.Update(GAME, other.Bytes(), ALL, false)) << what;
		EXPECT_TRUE(other.Bytes() == before) << what;
	};
	mem = OnFoot();
	mem.Put<u32>(DISPLAY, 1);
	stays(mem, "another object");
	mem = OnFoot();
	mem.Put<u32>(DRAWN, 0);
	stays(mem, "nothing is drawn");
}

TEST(Driver3, ItsGaugesComeBackWhereTheyAreNotFound)
{
	ExpectItemsComeBackWithout(GAME, OnFoot().Bytes(), DISPLAY_AT, 0);
	ExpectNothingIsWrittenTo(GAME, OnFoot().Bytes(), DISPLAY_AT, {DISPLAY, MAP});
	// Something else where the map was, and the display is still there.
	GuestMemory mem = OnFoot(), expected = OnFoot();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ALL, false));
	mem.Put<u32>(MAP, 0x12345678);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	expected.Put<u32>(MAP, 0x12345678);
	expected.Put<u32>(MAP + 0x10, 0x3f7ff972);
	expected.Put<u32>(MAP + 0x18, 0x2f000000);
	EXPECT_TRUE(mem.Bytes() == expected.Bytes());
}

TEST(Driver3, StaysInsideOfTheMemoryWithWildPointers)
{
	std::mt19937 random(3);
	GuestMemory mem = Driving();
	PutName(mem, 19, NAME, u"Name");
	Show(mem, 18);
	const std::vector<u8> before = mem.Bytes();
	for (const u32 pointer : {DISPLAY_AT, MISSION_AT, DISPLAY + 0xc, DISPLAY + 0x10, LIST + 0x1c24, MARK_COUNT, MAP + 0x2c, WithNumber(19) + 0x48, WithNumber(1) + 0x62})
	{
		u32 good;
		std::memcpy(&good, &mem.Bytes()[pointer], 4);
		for (const u32 value : {0xffffffffu, 0x01fffffcu, 0x01fff000u, 0x7ffffffcu, 0x80000000u, static_cast<u32>(random()) & 0x1fffffc})
		{
			mem.Put(pointer, value);
			(void)mem.Read(GAME);
			OwnDisplay display;
			display.Update(GAME, mem.Bytes(), ALL, false);
			display.Update(GAME, mem.Bytes(), 0, false);
		}
		mem.Put(pointer, good);
	}
	EXPECT_TRUE(mem.Bytes() == before);
}

// ---- The disc ----

namespace
{
	constexpr u32 OVERLAYS = 1255691, LOADING = 15180, FONT = 1961, MIAMI = 1255505, NICE = 1255559, ISTANBUL = 1255439;

	template <typename T>
	void PutAt(std::vector<u8>& to, size_t at, T value)
	{
		if (to.size() < at + sizeof(value))
			to.resize(at + sizeof(value));
		std::memcpy(&to[at], &value, sizeof(value));
	}
	void Append(std::vector<u8>& to, const std::vector<u8>& more) { to.insert(to.end(), more.begin(), more.end()); }

	struct Sheet
	{
		u8 kind;
		u16 width, height;
		std::vector<u8> palette, pixels, packed;
	};

	std::vector<u8> Palette(const std::function<u32(u32)>& colour, u32 count)
	{
		std::vector<u8> palette;
		for (u32 i = 0; i < count; i++)
			PutAt(palette, (count == 256 ? (i & ~0x18u) | (i & 8) << 1 | (i & 16) >> 1 : i) * 4, colour(i));
		return palette;
	}

	Sheet Bytes(u16 width, u16 height)
	{
		GSLocalMemory mem;
		return {1, width, height, LinearPalette(8), UploadPixels(mem, width, height, 8), {}};
	}
	Sheet Halves(u16 width, u16 height)
	{
		GSLocalMemory mem;
		return {2, width, height, LinearPalette(4), UploadPixels(mem, width, height, 4), {}};
	}

	/// The 16 colours of the map at 16 by 16 places. Only half of each word of GS memory is in the file.
	constexpr u32 MapColour(int index) { return 0x80000000 | index << 20 | 0x4000 | index * 2; }
	constexpr u32 Drawn(int index) { return 0xff000000 | (index * 2) << 16 | 0x4000 | index << 4; }
	Sheet Colours()
	{
		Sheet sheet = {2, 16, 16, Palette([](u32 i) { return MapColour(i); }, 16), std::vector<u8>(128), {}};
		for (int y = 0; y < 16; y++)
		{
			for (int x = 0; x < 16; x++)
			{
				const u32 half = GSLocalMemory::PixelAddress4(x, y, 0, 2);
				const u32 word = half / 8, sent = word / 16 * 16 + word / 2 % 2 * 8 + word % 16 / 4 * 2 + word % 2;
				sheet.pixels[sent * 2 + (half & 7) / 2] |= IndexAt(x, y, 4) << (half & 1) * 4;
			}
		}
		return sheet;
	}

	/// Two letters of a name in rows 20 to 27, and a part of another one in the rows from 34 on.
	bool IsLetter(int x, int y) { return ((y >= 20 && y < 28) || (y >= 34 && y < 40)) && x >= 8 && x < 72 && x % 32 < 24; }
	Sheet Packed(bool (*has_letter)(int x, int y), u16 height)
	{
		GSLocalMemory mem;
		static bool (*letter)(int, int);
		letter = has_letter;
		Sheet sheet = {4, 256, height, {}, {}, {}};
		// The pixels are transparent or not, so that there are four pairs of them.
		sheet.palette = Palette([](u32 pair) { return (pair & 1) | (pair >> 1 & 1) << 16; }, 256);
		sheet.pixels = Palette([](u32 index) { return index ? 0x80ffffffu : 0u; }, 256);
		sheet.packed = UploadPixels(mem, 256, height / 2, 8, [](int from, int row, int) {
			const int x = (from & 3) << 6 | (from >> 3) << 1;
			const int y = (row >> 1) << 2 | ((from >> 2 & 1) ^ (row >> 1 & 1)) << 1 | (row & 1);
			return int(letter(x, y)) | int(letter(x + 1, y)) << 1;
		});
		return sheet;
	}

	std::vector<u8> PicturesOf(const std::vector<Sheet>& sheets)
	{
		std::vector<u8> file(0x14 + 16 + 4 + 12);
		std::memcpy(file.data(), "TSC2", 4);
		PutAt<u16>(file, 4, 1);
		PutAt<u16>(file, 6, 1);
		PutAt<u16>(file, 8, 1);
		PutAt<u16>(file, 10, static_cast<u16>(sheets.size()));
		const size_t table = file.size();
		file.resize(table + sheets.size() * 4);
		for (size_t i = 0; i < sheets.size(); i++)
		{
			const Sheet& sheet = sheets[i];
			const u32 head = static_cast<u32>(file.size());
			PutAt(file, table + i * 4, head);
			PutAt(file, head + 9, sheet.kind);
			PutAt(file, head + 12, sheet.width);
			PutAt(file, head + 14, sheet.height);
			PutAt(file, head + 28, head + 40);
			PutAt(file, head + 32, static_cast<u32>(head + 40 + sheet.palette.size()));
			PutAt(file, head + 36, static_cast<u32>(head + 40 + sheet.palette.size() + sheet.pixels.size()));
			Append(file, sheet.palette);
			Append(file, sheet.pixels);
			Append(file, sheet.packed);
		}
		return file;
	}

	/// A flat piece of the map in metres of the game's world, which points at one place of a texture or at a part of it.
	struct Piece
	{
		u16 picture;
		float west, north, east, south;
		float left, top, right, bottom;
	};
	constexpr float PLACE_SCALE = 1.0f / 1024, TEXTURE_SCALE = 1.0f / 4096;

	std::vector<u8> ModelOf(const std::vector<Piece>& pieces)
	{
		std::vector<u8> model(0x80 + pieces.size() * 12);
		PutAt(model, 0x60, PLACE_SCALE);
		PutAt(model, 0x64, PLACE_SCALE);
		PutAt(model, 0x6c, TEXTURE_SCALE);
		PutAt<u16>(model, 0x70, static_cast<u16>(pieces.size()));
		PutAt<u32>(model, 0x74, 0x80);
		for (size_t i = 0; i < pieces.size(); i++)
		{
			const Piece& piece = pieces[i];
			const u32 head = static_cast<u32>(model.size());
			PutAt(model, 0x80 + i * 12 + 8, head);
			PutAt(model, head + 12, piece.picture);
			PutAt<u32>(model, head + 0x24, head + 0x28);
			std::vector<u8> data;
			const auto word = [&](u32 value) { PutAt(data, data.size(), value); };
			word(0x01000404); // the length of a cycle, which nobody asks for
			word(0x69040000);
			const auto place = [](float metres) { return static_cast<s16>(std::lround(metres / 500 / PLACE_SCALE)); };
			for (int c = 0; c < 4; c++)
			{
				PutAt(data, data.size(), place(-(c & 1 ? piece.east : piece.west)));
				PutAt(data, data.size(), place(c & 2 ? piece.south : piece.north));
				PutAt<s16>(data, data.size(), 0);
			}
			word(0x6e040000);
			for (int c = 0; c < 4; c++)
				word(c < 2 ? 0x80000000 : 0);
			word(0x65040000);
			const auto texture = [](float part) { return static_cast<s16>(std::lround(part / TEXTURE_SCALE)); };
			for (int c = 0; c < 4; c++)
			{
				PutAt(data, data.size(), texture(c & 1 ? piece.right : piece.left));
				PutAt(data, data.size(), texture(c & 2 ? piece.bottom : piece.top));
			}
			word(0x14000000);
			data.resize((data.size() + 15) / 16 * 16);
			PutAt(model, head + 0x20, static_cast<u32>(data.size() / 16));
			Append(model, data);
		}
		return model;
	}

	constexpr float Texel(int at) { return (at + 0.5f) / 16; }

	/// The middle of Miami's picture is at -250, -150.
	std::vector<u8> CityFile(const std::vector<std::vector<u8>>& models, size_t size)
	{
		std::vector<u8> file(0x20 + models.size() * 4);
		std::memcpy(file.data(), "MPAK", 4);
		PutAt(file, 0x14, static_cast<u32>(models.size()));
		for (size_t i = 0; i < models.size(); i++)
		{
			PutAt(file, 0x20 + i * 4, static_cast<u32>(file.size()));
			Append(file, models[i]);
		}
		file.resize((file.size() + 15) / 16 * 16);
		Append(file, PicturesOf({Colours(), Halves(32, 32), Packed(IsLetter, 128), Halves(64, 32), Halves(128, 64), Halves(32, 32), Halves(64, 64), Halves(32, 32),
							Halves(16, 64), Halves(128, 64)}));
		EXPECT_LT(file.size(), size - 4);
		file.resize(size);
		return file;
	}
	std::vector<std::vector<u8>> CityModels()
	{
		const std::vector<u8> roads = ModelOf({{0, -300, -200, -200, -100, Texel(3), Texel(9), Texel(3), Texel(9)}});
		const std::vector<u8> ground = ModelOf({{0, -9000, -9000, 9000, 9000, Texel(5), Texel(2), Texel(5), Texel(2)}});
		const std::vector<u8> names = ModelOf({{2, 250, -400, 750, -300, 0, 16.0f / 128, 0.5f, 32.0f / 128}, {1, -350, 50, -250, 150, 0, 0, 1, 1}});
		return {roads, ground, names};
	}

	constexpr std::string_view LETTERS = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:.,/%-'!?&()+abcdefghijklmnopqrstuvwxyz";
	bool IsInk(int x, int y) { return y < 60 ? (x + y) % 3 != 0 : x % 2 == 0; }

	/// The letters are 10 wide and 20 high, one beside the other.
	std::vector<u8> FontFile(std::string_view letters = LETTERS)
	{
		std::vector<u8> file(16);
		Append(file, PicturesOf({Packed(IsInk, 512)}));
		EXPECT_LT(file.size(), 0x25000u);
		PutAt<u16>(file, 0x25000 + 4, static_cast<u16>(letters.size() + 1));
		for (u32 i = 0; i <= letters.size(); i++)
		{
			const size_t at = 0x25000 + 12 + i * 8;
			PutAt<u16>(file, at, i < letters.size() ? letters[i] : 0x17f);
			PutAt<u8>(file, at + 2, 10);
			PutAt<u8>(file, at + 3, 20);
			PutAt<u32>(file, at + 4, i % 25 * 10 | (i / 25 * 20) << 8 | (0x106 + 5) << 22);
		}
		file.resize(163840);
		return file;
	}

	std::vector<u8> OverlayFile()
	{
		std::vector<Sheet> sheets(6, Halves(32, 32));
		sheets.resize(8, Bytes(64, 64));
		sheets.resize(11, Bytes(128, 64));
		sheets.resize(13, Bytes(128, 32));
		sheets.resize(14, Bytes(64, 64));
		sheets.resize(15, Bytes(128, 32));
		sheets.resize(18, Halves(32, 32));
		sheets.resize(21, Bytes(64, 32));
		std::vector<u8> file = PicturesOf(sheets);
		file.resize(122880);
		return file;
	}

	std::vector<u8> LoadingFile()
	{
		std::vector<u8> file = PicturesOf({Packed(IsLetter, 128)});
		file.resize(65536);
		return file;
	}

	struct File
	{
		u32 sector, checksum;
		std::vector<u8> bytes;
	};
	using Files = std::map<u32, std::vector<u8>>;
	const std::map<u32, u32> CHECKSUMS = {{OVERLAYS, 0xc3ebcfa7}, {LOADING, 0x7356bd47}, {FONT, 0xa174a88b}, {MIAMI, 0x925ca356}, {NICE, 0x3ac3944a},
		{ISTANBUL, 0xd419f878}};

	const Files& GameFiles()
	{
		static const Files files = {{OVERLAYS, OverlayFile()}, {LOADING, LoadingFile()}, {FONT, FontFile()}, {MIAMI, CityFile(CityModels(), 110592)}};
		return files;
	}

	bool PublishAll(const Files& files, Collector& out, s32 scene = 1, bool right = true)
	{
		Disc disc;
		for (const auto& [sector, bytes] : files)
		{
			disc.Add(sector, 0) = bytes;
			if (right)
				ForceChecksum(disc.At(sector), CHECKSUMS.at(sector));
		}
		return PublishDisc(GAME, disc.Reader(), out.Sink(), scene);
	}

	const Picture& Named(const Collector& out, const std::string& name)
	{
		static const Picture none{};
		const auto found = std::ranges::find(out.pictures, name, &Picture::name);
		EXPECT_NE(found, out.pictures.end()) << name;
		return found == out.pictures.end() ? none : *found;
	}

	/// The same as ExpectMadeUpPicture for a picture of 256 colours, whose alpha this game's file has read more exactly.
	void ExpectColours(const Picture& picture, int width, int height)
	{
		ASSERT_EQ(picture.width, width);
		ASSERT_EQ(picture.height, height);
		for (int i = 0; i < width * height; i++)
		{
			const int index = IndexAt(i % width, i / width, 8);
			ASSERT_EQ(picture.pixels[i], (index & 127) * 255u / 128 << 24 | (ArgbColour(index) & 0xffffff)) << picture.name << " " << i;
		}
	}

	float NumberAt(const Picture& numbers, size_t index)
	{
		const u32 bits = numbers.pixels.at(index * 2) << 16 | (numbers.pixels.at(index * 2 + 1) & 0xffff);
		float number;
		std::memcpy(&number, &bits, 4);
		return number;
	}
} // namespace

TEST(Driver3, DrawsTheCityFromTheDisc)
{
	Collector out;
	ASSERT_TRUE(PublishAll(GameFiles(), out));
	const int road = IndexAt(3, 9, 4), ground = IndexAt(5, 2, 4);
	ASSERT_NE(road, ground);
	std::vector<const Picture*> squares;
	for (const Picture& picture : out.pictures)
	{
		if (picture.name == "map")
			squares.push_back(&picture);
	}
	ASSERT_EQ(squares.size(), 64u);
	const auto at = [&](int x, int y) {
		const Picture& square = *squares[y / 248 * 8 + x / 264];
		EXPECT_EQ(square.tile, y / 248 * 8 + x / 264);
		return square.pixels.at(y % 248 * 264 + x % 264);
	};
	// The road goes from 50 metres to the west of the middle to 50 to the east, and the same to the north and the south.
	const int x = 4 * 264, y = 4 * 248;
	EXPECT_EQ(at(x, y), Drawn(road));
	EXPECT_EQ(at(x + 15, y - 15), Drawn(road));
	EXPECT_EQ(at(x - 15, y + 15), Drawn(road));
	EXPECT_EQ(at(x + 18, y), Drawn(ground));
	EXPECT_EQ(at(x - 19, y), Drawn(ground));
	EXPECT_EQ(at(x, y - 19), Drawn(ground));
	EXPECT_EQ(at(x, y + 18), Drawn(ground));
	EXPECT_EQ(at(0, 0), Drawn(ground));

	const Picture& land = Named(out, "land");
	ASSERT_EQ(land.width, 512);
	EXPECT_EQ(land.pixels.at(256 * 512 + 256), Drawn(road));
	EXPECT_EQ(land.pixels.at(256 * 512 + 262), Drawn(ground));
	EXPECT_EQ(land.pixels.at(0), Drawn(ground));
}

TEST(Driver3, FindsEachColourOfTheMap)
{
	// Sixteen pieces of 50 metres side by side, each with a colour from another place in the texture.
	for (int shift = 0; shift < 16; shift += 3)
	{
		const auto row = [&](int i) { return (i * 7 + shift) % 16; };
		std::vector<Piece> pieces;
		for (int i = 0; i < 16; i++)
		{
			const float west = -250.0f + (i - 8) * 50;
			pieces.push_back({0, west, -200, west + 50, -100, Texel(i), Texel(row(i)), Texel(i), Texel(row(i))});
		}
		Files files = GameFiles();
		files[MIAMI] = CityFile({ModelOf(pieces), CityModels()[1], CityModels()[2]}, 110592);
		Collector out;
		ASSERT_TRUE(PublishAll(files, out));
		std::vector<const Picture*> squares;
		for (const Picture& picture : out.pictures)
		{
			if (picture.name == "map")
				squares.push_back(&picture);
		}
		ASSERT_EQ(squares.size(), 64u);
		for (int i = 0; i < 16; i++)
		{
			const int x = 4 * 264 + (i - 8) * 16 + 8;
			EXPECT_EQ(squares[4 * 8 + x / 264]->pixels.at(4 * 264 + x % 264), Drawn(IndexAt(i, row(i), 4))) << i << ", " << row(i);
		}
	}
}

TEST(Driver3, KnowsWhereATriangleOfTheMapEnds)
{
	Files files = GameFiles();
	std::vector<u8>& city = files[MIAMI];
	u32 roads, draw;
	std::memcpy(&roads, &city[0x20], 4);
	const size_t packet = roads + 0x8c + 0x28;
	std::memcpy(&draw, &city[packet + 72], 4);
	ASSERT_EQ(draw, 0x14000000u);
	PutAt(city, packet + 72, 0x17000000); // the other command that draws
	PutAt(city, packet + 44, 0x80000000); // the third corner ends none
	Collector out;
	ASSERT_TRUE(PublishAll(files, out));
	const Picture& land = Named(out, "land");
	const u32 ground = Drawn(IndexAt(5, 2, 4)), road = Drawn(IndexAt(3, 9, 4));
	EXPECT_EQ(land.pixels.at(254 * 512 + 254), ground) << "the triangle in the north-west";
	EXPECT_EQ(land.pixels.at(257 * 512 + 257), road) << "the one in the south-east";
	// On the edge between them three of the four that a pixel is made from are road.
	u32 mixed = 0xff000000;
	for (int shift = 0; shift < 24; shift += 8)
		mixed |= ((ground >> shift & 255) + 3 * (road >> shift & 255)) / 4 << shift;
	const auto square = std::ranges::find_if(out.pictures, [](const Picture& p) { return p.name == "map" && p.tile == 3 * 8 + 4; });
	ASSERT_NE(square, out.pictures.end());
	EXPECT_EQ(square->pixels.at(243 * 264 + 4), mixed);
}

TEST(Driver3, HasTheNamesAndTheMarksOfTheMap)
{
	Collector out;
	ASSERT_TRUE(PublishAll(GameFiles(), out));
	const Picture& names = Named(out, "names");
	ASSERT_EQ(names.width, 256);
	ASSERT_EQ(names.height, 128);
	for (int y = 0; y < 128; y++)
	{
		for (int x = 0; x < 256; x++)
			ASSERT_EQ(names.pixels[y * 256 + x], IsLetter(x, y) ? 0xffffffff : 0) << x << "," << y;
	}
	const Picture& signs = Named(out, "signs");
	ASSERT_EQ(signs.width, 18);
	ASSERT_EQ(signs.height, 2);
	// 750 metres to the east and 200 to the north of the middle, from row 16 to 32, of which only 8 have its letters.
	const float expected[] = {0, 7500, 2000, 5000, 500, 0, 20, 128, 28, 1, -500, -2500, 1000, 1000, 0, 0, 32, 32};
	for (size_t i = 0; i < std::size(expected); i++)
		EXPECT_NEAR(NumberAt(signs, i), expected[i], 6) << i;
	ExpectMadeUpPicture(Named(out, "safehouse"), 32, 32, 4);
	ExpectMadeUpPicture(Named(out, "police"), 128, 64, 4);
	ExpectMadeUpPicture(Named(out, "goal"), 64, 64, 4);
	ExpectMadeUpPicture(Named(out, "chaser"), 128, 64, 4);
}

TEST(Driver3, HasTheWeaponsTheIconsAndTheTitle)
{
	Collector out;
	ASSERT_TRUE(PublishAll(GameFiles(), out));
	for (const char* name : {"weapon6", "weapon7", "weapon13"})
		ExpectColours(Named(out, name), 64, 64);
	for (const char* name : {"weapon8", "weapon9", "weapon10"})
		ExpectColours(Named(out, name), 128, 64);
	for (const char* name : {"weapon11", "weapon12", "weapon14"})
		ExpectColours(Named(out, name), 128, 32);
	for (const char* name : {"health", "damage", "felony"})
		ExpectColours(Named(out, name), 64, 32);
	EXPECT_TRUE(Named(out, "title").pixels == Named(out, "names").pixels);
}

TEST(Driver3, HasACellForEachLetter)
{
	Collector out;
	ASSERT_TRUE(PublishAll(GameFiles(), out));
	const Picture& letters = Named(out, "letters");
	ASSERT_EQ(letters.width, static_cast<int>(LETTERS.size()) * 38);
	ASSERT_EQ(letters.height, 40);
	for (const int letter : {0, 1, 24, 25, 60, 74})
	{
		for (int y = 0; y < 40; y++)
		{
			for (int x = 0; x < 38; x++)
			{
				const bool inside = x >= 1 && x < 11 && y >= 5 && y < 25;
				const bool ink = inside && IsInk(letter % 25 * 10 + x - 1, letter / 25 * 20 + y - 5);
				ASSERT_EQ(letters.pixels[y * letters.width + letter * 38 + x] >> 24, ink ? 255u : 0u) << letter << ": " << x << "," << y;
			}
		}
	}
	Files files = GameFiles();
	files[FONT] = FontFile(LETTERS.substr(1));
	EXPECT_FALSE(PublishAll(files, out)) << "a letter is missing";

	// Half as bright and half as solid is a quarter of the ink.
	files = GameFiles();
	for (size_t at = 0; at < 0x1000; at += 4)
	{
		u32 word;
		std::memcpy(&word, &files[FONT][at], 4);
		if (word == 0x80ffffff)
			PutAt<u32>(files[FONT], at, 0x40808080);
	}
	Collector faint;
	ASSERT_TRUE(PublishAll(files, faint));
	const Picture& grey = Named(faint, "letters");
	for (size_t i = 0; i < grey.pixels.size(); i++)
		ASSERT_EQ(grey.pixels[i] >> 24, letters.pixels[i] >> 24 ? 63u : 0u) << i;
}

TEST(Driver3, TakesNothingFromAnotherDisc)
{
	Collector out;
	EXPECT_TRUE(PublishAll(GameFiles(), out, 0, false)) << "without a city there is nothing to read";
	EXPECT_TRUE(PublishAll(GameFiles(), out, 4, false));
	EXPECT_TRUE(out.pictures.empty());
	EXPECT_FALSE(PublishAll(GameFiles(), out, 1, false)) << "other checksums";
	EXPECT_TRUE(out.pictures.empty());
	EXPECT_FALSE(PublishAll(GameFiles(), out, 2)) << "the city is not on the disc";
	for (const auto& [scene, sector] : {std::pair(2, NICE), {3, ISTANBUL}})
	{
		Files files = GameFiles();
		files[sector] = CityFile(CityModels(), 135168);
		Collector other;
		EXPECT_TRUE(PublishAll(files, other, scene));
		EXPECT_EQ(std::ranges::count(other.pictures, "map", &Picture::name), 64);
	}
	for (size_t limit = 1; limit < 20; limit++)
	{
		Collector few{{}, limit};
		EXPECT_FALSE(PublishAll(GameFiles(), few)) << limit;
		EXPECT_EQ(few.pictures.size(), limit) << "it goes on after it was told to stop";
	}
}

TEST(Driver3, StaysInsideOfDamagedFiles)
{
	const auto city = [](const std::vector<std::vector<u8>>& models) {
		Files files = GameFiles();
		files[MIAMI] = CityFile(models, 110592);
		Collector out;
		return PublishAll(files, out);
	};
	EXPECT_TRUE(city(CityModels()));
	EXPECT_FALSE(city({CityModels()[0], CityModels()[1]})) << "without names";
	EXPECT_FALSE(city({CityModels()[2], CityModels()[2], CityModels()[2]})) << "without roads and ground";
	const auto changed = [&](u32 file, size_t at, u32 value, size_t limit = SIZE_MAX) {
		Files files = GameFiles();
		PutAt(files[file], at, value);
		Collector out{{}, limit};
		return PublishAll(files, out);
	};
	EXPECT_FALSE(changed(MIAMI, 0, 0)) << "another kind of file";
	EXPECT_FALSE(changed(MIAMI, 0x14, 33)) << "too many models";
	EXPECT_FALSE(changed(MIAMI, 0x14, 2)) << "too few, whatever comes after them";
	EXPECT_TRUE(changed(FONT, 0x25000 + 12, 'A' | 36 << 16 | 20 << 24));
	EXPECT_FALSE(changed(FONT, 0x25000 + 12, 'A' | 37 << 16 | 20 << 24)) << "a letter that is wider than its cell";
	EXPECT_FALSE(changed(FONT, 0x25000 + 12 + 4, 247 | (0x106 + 5) << 22)) << "one that goes on behind the edge of the picture";
	EXPECT_FALSE(changed(FONT, 0x25000 + 12 + 4, 500 << 8 | (0x106 + 5) << 22)) << "and below the last row";
	EXPECT_TRUE(changed(FONT, 0x25000 + 12 + 4, (0x106 + 20) << 22));
	EXPECT_FALSE(changed(FONT, 0x25000 + 12 + 4, (0x106 + 21) << 22)) << "lower than its cell";
	EXPECT_FALSE(changed(FONT, 0x25000 + 12 + 4, (0x106 - 1) << 22)) << "higher than its cell";
	EXPECT_FALSE(changed(MIAMI, 0x24, 0x7fffffff)) << "a model behind the end";
	// Where the pictures of a file are, and in it the head of the first one of a kind. The panel takes none of the first six of the overlays.
	const auto start_of = [](const std::vector<u8>& file) { return std::search(file.begin(), file.end(), std::begin("TSC2"), std::end("TSC2") - 1) - file.begin(); };
	const auto half = [](const std::vector<u8>& file, size_t at) { return file[at] | file[at + 1] << 8; };
	const auto head_of = [&](const std::vector<u8>& file, u8 kind, u32 first = 0) {
		const size_t tables = start_of(file);
		size_t list = tables + 0x14 + half(file, tables + 4) * 16 + half(file, tables + 6) * 4 + half(file, tables + 8) * 12 + first * 4;
		while (file[tables + half(file, list) + (half(file, list + 2) << 16) + 9] != kind)
			list += 4;
		return tables + half(file, list) + (half(file, list + 2) << 16);
	};
	const auto sized = [&](u32 file, u8 kind, u32 width, u32 height) { return changed(file, head_of(GameFiles().at(file), kind, file == OVERLAYS ? 6 : 0) + 12, width | height << 16); };
	EXPECT_TRUE(sized(OVERLAYS, 1, 64, 32));
	EXPECT_TRUE(sized(OVERLAYS, 1, 128, 16));
	EXPECT_FALSE(sized(OVERLAYS, 1, 32, 64)) << "a row that is less than half a page";
	EXPECT_FALSE(sized(OVERLAYS, 1, 64, 128)) << "half pages, and more than one";
	EXPECT_FALSE(sized(OVERLAYS, 1, 1024, 8)) << "wider than any";
	EXPECT_FALSE(sized(OVERLAYS, 1, 128, 4)) << "lower than any";
	EXPECT_FALSE(sized(MIAMI, 4, 128, 128)) << "a width that the game does not have for the names";
	EXPECT_FALSE(sized(MIAMI, 4, 256, 100)) << "a height that it does not have";
	EXPECT_FALSE(changed(OVERLAYS, start_of(GameFiles().at(OVERLAYS)) + 10, 6)) << "six pictures, and one wants the seventh";
	const auto pixels_at_the_end = [&](u32 file, u8 kind, size_t word) {
		const std::vector<u8>& bytes = GameFiles().at(file);
		return changed(file, head_of(bytes, kind, file == OVERLAYS ? 6 : 0) + word, static_cast<u32>(bytes.size() - start_of(bytes) - 100));
	};
	EXPECT_FALSE(pixels_at_the_end(OVERLAYS, 1, 32));
	EXPECT_FALSE(changed(OVERLAYS, head_of(GameFiles().at(OVERLAYS), 1, 6) + 32, 0x7ffffff0)) << "pixels far behind the end";
	EXPECT_FALSE(changed(MIAMI, head_of(GameFiles().at(MIAMI), 2, 4) + 28, 0x7ffffff0)) << "colours far behind it";
	EXPECT_FALSE(pixels_at_the_end(MIAMI, 4, 36));
	// Wild numbers in the heads of a model, its parts and its data, and of the pictures: it can come out wrong, but it has to stay inside.
	std::mt19937 random(7);
	for (const u32 file : {MIAMI, FONT, OVERLAYS, LOADING})
	{
		const std::vector<u8>& bytes = GameFiles().at(file);
		const auto start = std::search(bytes.begin(), bytes.end(), std::begin("TSC2"), std::end("TSC2") - 1) - bytes.begin();
		std::vector<size_t> places;
		for (size_t at = 0; at < 0x90; at += 4)
			places.push_back(start + at);
		if (file == MIAMI)
		{
			for (size_t at = 0x20; at < static_cast<size_t>(start); at += 4)
				places.push_back(at);
		}
		if (file == FONT)
		{
			for (size_t at = 0; at < 64; at += 4)
				places.push_back(0x25000 + at);
		}
		for (const size_t place : places)
		{
			// One value for each, and only the first squares of the map, since all of it takes a while.
			const u32 values[] = {0xffffffffu, 0x7ffffff0u, static_cast<u32>(random())};
			changed(file, place, values[place / 4 % 3], 24);
		}
	}
}

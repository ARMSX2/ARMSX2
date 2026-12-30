// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Scarface's panel: its reader, and the maps and the pictures it takes from the disc.

#include "panels/Scarface/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <numbers>
#include <string>
#include <tuple>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::Scarface;

	// The objects the game keeps, at places made up here.
	constexpr u32 TONY = 0x00900000, VALUES = 0x00901000, NUMBERS = 0x00902000, DISPLAY = 0x00903000, CITY_PARTS = 0x00904000,
				  OTHER_PARTS = 0x00905000, PART = 0x00910000, OBJECTS = 0x00920000, CAR = 0x00930000, BODY = 0x00931000,
				  MOTION = 0x00932000, MARKS = 0x00940000, MARK = 0x00941000, TARGETS = 0x00950000, FLOORS = 0x00960000,
				  DRAWN = 0x00961000, MARKS_READY = 0x00970000;

	// The words of the program that lead to them.
	constexpr u32 TONY_AT = 0x8089f8, VALUES_AT = 0x80a66c, DISPLAY_AT = 0x81dfe8, OBJECTS_AT = 0x80a574, LAST_OBJECT = 0x80a578,
				  MARKS_AT = 0x81ee40, LOADING = 0x8099c4, BUILDING = 0x807e78, MAP_READY = 0x807e7c, STREETS = 0x80a758, MAPS = 0x82eac0;

	// The parts of the display, in the order that they have here.
	enum Part : u32
	{
		HEALTH,
		BALLS,
		COPS,
		GANGS,
		WEAPON,
		CASH,
		BANK,
		DRUGS,
		MAP,
		FRAME,
		DIALOG,
		PARTS,
	};
	constexpr u32 PART_CLASS[PARTS] = {0x7ec3f0, 0x7ec2d0, 0x7ec0a0, 0x7ec0a0, 0x7e61f0, 0x7e9930, 0x7e9930, 0x7e9820, 0x7f9230, 0x7f94a0,
		0x7ecae0};
	constexpr u32 PART_NAME[PARTS] = {
		0xe34f4163, 0xceb3e035, 0xae97cee8, 0xff650ff7, 0x9227c727, 0xaccbfd21, 0x93cf33b7, 0xc208afe4, 0xead104e5, 0xecbbddad, 0xdf51539a};

	// The page of a part has two layers, and each of these has a sprite, a text and a shape. A page and a layer are two objects each.
	constexpr u32 LAYOUT = 0x00980000, PAGE = 0x00990000, LAYERS = 2, KINDS = 3;
	constexpr u32 PAGE_NAME = 0x1234567, LAYER_NAME = 0x7654321;
	constexpr u32 PICTURE_CLASS[KINDS] = {0x8013b0, 0x801420, 0x801250};
	constexpr u32 PageAt(u32 part) { return PAGE + part * 0x1000; }
	constexpr u32 LayerAt(u32 part, u32 layer) { return PageAt(part) + 0x100 + layer * 0x100; }
	constexpr u32 PictureAt(u32 part, u32 layer, u32 kind) { return PageAt(part) + 0x400 + (layer * KINDS + kind) * 0x100; }

	/// The word whose highest byte says that a part is drawn. Of the page of his health only the first layer is his health.
	constexpr u32 DrawnWord(u32 part) { return (part == 0 ? LayerAt(part, 0) : PageAt(part)) + 0x10; }

	// The lists the game draws from.
	constexpr u32 DRAWING_AT = 0x80ad9c, DRAWING = 0x009b0000, LISTS = 0x009b1000, SPRITES = 0x009b2000, TEXTS = 0x009b6000, SHAPES = 0x009b7000,
				  MARK_SPRITES = 0x009b8000, TRACK = 0x009b9000, CIRCLE = 0x009d0000, ROOM_FOR_MARKS = LISTS + 0xdc;
	constexpr u32 EntryOf(u32 part, u32 layer, u32 kind)
	{
		const u32 number = part * LAYERS + layer;
		return kind == 0 ? SPRITES + number * 0x60 : kind == 1 ? TEXTS + number * 4 : SHAPES + number * 8;
	}

	constexpr u32 PartAt(u32 part) { return PART + part * 0x400; }
	constexpr u8 ON = 0x9d, OFF = 0x8d; // as the game has them

	/// The number that the display's scripts know by this place.
	template <typename T>
	void PutValue(GuestMemory& mem, u32 value, T number)
	{
		mem.Put(VALUES + 0x100 + 4 + value * 8, NUMBERS + value * 4);
		mem.Put<u8>(VALUES + 0x100 + 8 + value * 8, std::is_same_v<T, float>);
		mem.Put(NUMBERS + value * 4, number);
	}

	void PutPlace(GuestMemory& mem, u32 at, float x, float z)
	{
		mem.Put(at, x);
		mem.Put(at + 4, 3.0f);
		mem.Put(at + 8, z);
	}

	/// Gives an object a number, and returns that.
	u32 Number(GuestMemory& mem, u32 place, u32 object)
	{
		const u32 number = 0x00054000 | place;
		mem.Put(OBJECTS + place * 8, object);
		mem.Put(OBJECTS + place * 8 + 4, number);
		return number;
	}

	void PutMark(GuestMemory& mem, u32 index, u32 icon, u8 flags, float x, float z)
	{
		const u32 shown = MARK + index * 0x100, mark = shown + 0x80, target = TARGETS + index * 0x100;
		mem.Put(MARKS + index * 4, shown);
		mem.Put(MARKS_AT + 4, MARKS + index * 4 + 4);
		mem.Put(shown, mark);
		mem.Put<u32>(shown + 4, 0x00a00000);
		mem.Put(mark, 0x7ecd10);
		mem.Put(mark + 0x30, Number(mem, 100 + index, target));
		mem.Put(mark + 0x3c, icon);
		mem.Put(mark + 0x45, flags);
		PutPlace(mem, target + (flags & 8 ? 0x20 : 0x70), x, z);
	}

	/// One picture that the game does not draw by itself, on a layer that it does.
	constexpr bool HiddenAnyway(u32 part, u32 kind) { return part == WEAPON && kind == 2; }

	/// Puts the page of a part there. The game does not draw the second layer, except on the page of his health.
	void PutPage(GuestMemory& mem, u32 part, bool drawn)
	{
		const u32 layout = LAYOUT + part * 0x100, page = PageAt(part);
		mem.Put(PartAt(part) + 0x44, layout);
		mem.Put(layout + 0xc, PAGE_NAME + part);
		mem.Put(layout + 0x40, page);
		mem.Put(PartAt(part) + 0x74, layout + 0x80);
		mem.Put(layout + 0x80 + 0xc, LAYER_NAME + part);
		mem.Put(layout + 0x80 + 0x40, LayerAt(part, 0));
		mem.Put(page, 0x8011d0);
		mem.Put(page + 8, PAGE_NAME + part);
		mem.Put(page + 0x10, drawn ? 0x10003ffu : 0x3ffu);
		mem.Put(page + 0x14, page + 0x40);
		mem.Put(page + 0x18, page + 0x40 + LAYERS * 4);
		for (u32 layer = 0; layer < LAYERS; layer++)
		{
			const u32 at = LayerAt(part, layer);
			const bool on = layer == 0 || part == HEALTH;
			mem.Put(page + 0x40 + layer * 4, at);
			mem.Put(at, 0x801190);
			mem.Put(at + 8, LAYER_NAME + part + layer * 0x100);
			// The layer with his health goes together with its page.
			mem.Put(at + 0x10, on && (drawn || part != HEALTH || layer != 0) ? 0x10003ffu : 0x3ffu);
			mem.Put(at + 0x14, at + 0x40);
			mem.Put(at + 0x18, at + 0x40 + KINDS * 4);
			for (u32 kind = 0; kind < KINDS; kind++)
			{
				const u32 picture = PictureAt(part, layer, kind), entry = EntryOf(part, layer, kind);
				mem.Put(at + 0x40 + kind * 4, picture);
				mem.Put(picture, PICTURE_CLASS[kind]);
				mem.Put<u32>(picture + 0x10, 0x01030300);
				const bool own = !HiddenAnyway(part, kind);
				mem.Put(picture + 0x2c, (part * LAYERS + layer) << 7 | (own ? 0x40 : 0));
				mem.Put<u32>(entry, 0x2a00 | (kind == 1 ? 0x54 : 0) | (drawn && on && own));
				if (kind == 2)
					mem.Put(entry + 4, picture);
			}
		}
	}

	/// A red circle on the map, which the game draws only with the flag for it.
	void PutCircle(GuestMemory& mem, u32 index, float x, float z, float radius, u8 flags = 0x1d)
	{
		const u32 circle = CIRCLE + index * 0x100, place = CITY_PARTS + (DIALOG + index) * 4;
		mem.Put(place, circle);
		mem.Put(DISPLAY + 0xc, place + 4);
		mem.Put(circle, 0x7f9390);
		mem.Put(circle + 0x64, flags);
		PutPlace(mem, circle + 0x70, x, z);
		mem.Put(circle + 0x7c, radius);
	}

	/// On foot in Miami, 100 metres east and 50 north of the middle of its map, with a pistol.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put(TONY_AT, TONY);
		mem.Put(TONY, 0x7de510);
		PutPlace(mem, TONY + 0x60, 1, 0);
		PutPlace(mem, TONY + 0x70, -500, -575);

		mem.Put(VALUES_AT, VALUES);
		mem.Put(VALUES + 0x14, VALUES + 0x100);
		PutValue(mem, 13, 3264942);
		PutValue(mem, 14, 1500);
		PutValue(mem, 18, 250);
		PutValue(mem, 32, 2500.0f);
		PutValue(mem, 33, 10000.0f);
		PutValue(mem, 34, 7500.0f);
		PutValue(mem, 35, 10000.0f);
		PutValue(mem, 37, 600);
		PutValue(mem, 38, 800);
		PutValue(mem, 39, 62.5f);
		PutValue(mem, 40, 100.0f);
		PutValue(mem, 73, 410.0f);
		PutValue(mem, 74, 1000.0f);
		PutValue(mem, 119, 0);
		PutValue(mem, 120, 0);
		PutValue(mem, 121, 0);
		PutValue(mem, 124, 6);
		PutValue(mem, 125, 12);
		PutValue(mem, 126, 48);
		PutValue(mem, 127, 3);

		mem.Put(DISPLAY_AT, DISPLAY);
		mem.Put(DISPLAY + 8, CITY_PARTS);
		mem.Put(DISPLAY + 0xc, CITY_PARTS + DIALOG * 4);
		mem.Put(DISPLAY + 0x18, OTHER_PARTS);
		mem.Put(DISPLAY + 0x1c, OTHER_PARTS + 4);
		for (u32 part = 0; part < PARTS; part++)
		{
			mem.Put(part < DIALOG ? CITY_PARTS + part * 4 : OTHER_PARTS, PartAt(part));
			mem.Put(PartAt(part), PART_CLASS[part]);
			mem.Put(PartAt(part) + 0xc, PART_NAME[part]);
			mem.Put(PartAt(part) + 0x64, part == DIALOG ? OFF : ON);
			PutPage(mem, part, part != DIALOG);
		}
		mem.Put(DRAWING_AT, DRAWING);
		mem.Put(DRAWING + 0x14 + 3 * 4, LISTS);
		for (const auto& [list, first] : {std::pair(0xc8u, SPRITES), {0x190u, TEXTS}, {0x128u, SHAPES}})
		{
			mem.Put(LISTS + list, first);
			mem.Put(LISTS + list + 4, PARTS * LAYERS);
		}
		mem.Put(LISTS + 0xd4, MARK_SPRITES);
		mem.Put(ROOM_FOR_MARKS, 150);

		PutPlace(mem, PartAt(MAP) + 0xe4, 0, 0.9f); // the camera looks north

		mem.Put(PartAt(FRAME) + 0x70, TRACK);
		mem.Put(TRACK, 0x7ff430);

		mem.Put(OBJECTS_AT, OBJECTS);
		mem.Put<u32>(LAST_OBJECT, 0x00060000);
		mem.Put(MARKS_AT, MARKS);
		mem.Put(MARKS_AT + 4, MARKS);
		mem.Put(0x809b04, MARKS_READY);
		mem.Put<u8>(0x809b08, 1);
		mem.Put<u32>(BUILDING, 24);
		mem.Put<u32>(MAP_READY, 1);
		mem.Put<u32>(STREETS, 6);
		mem.Put<u32>(STREETS + 4, 24);
		return mem;
	}

	/// The same in a car that goes 90 kilometres an hour to the south.
	GuestMemory Driving()
	{
		GuestMemory mem = Playing();
		mem.Put(TONY + 0x3a8, Number(mem, 7, CAR));
		PutPlace(mem, CAR + 0x60, 0, -1);
		mem.Put<u32>(CAR + 0xc4, 1);
		mem.Put(CAR + 0xdc, BODY);
		mem.Put<u8>(BODY + 0x44, 1);
		mem.Put(BODY + 0x78, MOTION);
		mem.Put(MOTION + 0x50, 15.0f);
		mem.Put(MOTION + 0x58, -20.0f);
		PutValue(mem, 119, 1);
		PutValue(mem, 120, 1);
		return mem;
	}

	/// In a building, of whose map each floor but one is half transparent.
	void PutFloors(GuestMemory& mem, u32 region, u32 count, u32 here)
	{
		mem.Put(BUILDING, region);
		mem.Put(MAPS + 5 * 24, region);
		mem.Put<u32>(MAPS + 5 * 24 + 8, 26); // one of its maps, which is not looked at
		mem.Put(MAPS + 6 * 24, region);
		mem.Put<u32>(MAPS + 6 * 24 + 8, 25);
		mem.Put(MAPS + 6 * 24 + 0x14, FLOORS);
		mem.Put(FLOORS, FLOORS + 0x100);
		mem.Put(FLOORS + 4, FLOORS + 0x100 + count * 12);
		mem.Put<u8>(FLOORS + 0x10, 1);
		for (u32 floor = 0; floor < count; floor++)
		{
			mem.Put(FLOORS + 0x100 + floor * 12, DRAWN + floor * 0x100);
			mem.Put(DRAWN + floor * 0x100, 0x7dffd0);
			mem.Put(DRAWN + floor * 0x100 + 0x28, floor == here ? 0.0f : 0.5f);
		}
	}

	s32 SceneAfter(const GuestMemory& mem, s32 last) { return Sample(GAME, mem.Bytes(), false, last)[Scene]; }
} // namespace

TEST(GamePanels, ScarfaceTurnsItsMapWithTheCamera)
{
	GuestMemory mem = Playing();
	EXPECT_EQ(mem.Read(GAME)[Turned], 0);
	for (const s32 tenths : {900, 1, -455, -1507, 1218})
	{
		const float angle = tenths * std::numbers::pi_v<float> / 1800;
		PutPlace(mem, PartAt(MAP) + 0xe4, 0.8f * std::sin(angle), 0.8f * std::cos(angle));
		EXPECT_EQ(mem.Read(GAME)[Turned], -tenths);
	}
	EXPECT_EQ(mem.Read(GAME)[Facing], 90) << "he himself has not turned";
	PutPlace(mem, PartAt(MAP) + 0xe4, NOT_A_NUMBER, 0);
	EXPECT_EQ(mem.Read(GAME)[Turned], KEEPS_TURN);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	PutPlace(mem, PartAt(MAP) + 0xe4, 1, 0);
	mem.Put(PartAt(MAP) + 0x64, OFF);
	EXPECT_EQ(mem.Read(GAME)[Turned], KEEPS_TURN) << "without a map";
}

TEST(GamePanels, ScarfaceOnFoot)
{
	const Frame f = Playing().Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Shown], SHOWS_MAP | SHOWS_HEALTH | SHOWS_BALLS | SHOWS_WEAPON | SHOWS_CASH | SHOWS_BANK | SHOWS_DRUGS | SHOWS_COPS |
							SHOWS_GANGS);
	EXPECT_EQ(f[Bank], 3264942);
	EXPECT_EQ(f[Money], 1500);
	EXPECT_EQ(f[Drugs], 250);
	EXPECT_EQ(f[Health], 600);
	EXPECT_EQ(f[Capacity], 800);
	EXPECT_EQ(f[Balls], 410);
	EXPECT_EQ(f[Raging], 0);
	EXPECT_EQ(f[CopHeat], 250);
	EXPECT_EQ(f[GangHeat], 750);
	EXPECT_EQ(f[Seen], 0);
	EXPECT_EQ(f[Held], 6);
	EXPECT_EQ(f[Clip], 12);
	EXPECT_EQ(f[Reserve], 48);
	EXPECT_EQ(f[Magazine], 0);
	EXPECT_EQ(f[Scene], 1);
	EXPECT_EQ(f[East], 1000);
	EXPECT_EQ(f[North], 500);
	EXPECT_EQ(f[Facing], 90);
	EXPECT_EQ(f[Vehicle], 0);
	EXPECT_EQ(f[Condition], 0);
	EXPECT_EQ(f[Speed], 0);
	EXPECT_EQ(f[Nearby], 0);
}

TEST(GamePanels, ScarfaceInACar)
{
	GuestMemory mem = Driving();
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Vehicle], 1);
	EXPECT_EQ(f[Condition], 625);
	EXPECT_EQ(f[Speed], 90);
	EXPECT_EQ(f[Facing], 180);

	mem.Put<u32>(CAR + 0xc4, 0); // nothing moves it now
	EXPECT_EQ(mem.Read(GAME)[Speed], 0);
	EXPECT_EQ(mem.Read(GAME)[Vehicle], 1);
	PutValue(mem, 120, 2);
	EXPECT_EQ(mem.Read(GAME)[Vehicle], 2);
	PutValue(mem, 119, 0); // he is getting out
	EXPECT_EQ(mem.Read(GAME)[Vehicle], 0);
	PutValue(mem, 119, 1);
	mem.Put<u32>(LAST_OBJECT, 0x00053fff); // the number is from before
	f = mem.Read(GAME);
	EXPECT_EQ(f[Vehicle], 0);
	EXPECT_EQ(f[Facing], 90);
}

TEST(GamePanels, ScarfaceCountsRoundsOnlyWhereTheGameDoes)
{
	GuestMemory mem = Playing();
	for (const u32 blade : {1, 3, 5})
	{
		PutValue(mem, 124, blade);
		EXPECT_EQ(mem.Read(GAME)[Held], static_cast<s32>(blade));
		EXPECT_EQ(mem.Read(GAME)[Clip], -1);
		EXPECT_EQ(mem.Read(GAME)[Reserve], -1);
	}
	PutValue(mem, 124, 12);
	EXPECT_EQ(mem.Read(GAME)[Magazine], 3);
	PutValue(mem, 124, 14);
	EXPECT_EQ(mem.Read(GAME)[Magazine], 3);
	PutValue(mem, 126, 999); // stands for no end of them
	EXPECT_EQ(mem.Read(GAME)[Clip], -1);
	PutValue(mem, 126, 1200);
	EXPECT_EQ(mem.Read(GAME)[Reserve], 999);
	PutValue(mem, 125, -1);
	EXPECT_EQ(mem.Read(GAME)[Clip], -1);
	PutValue(mem, 124, 27);
	EXPECT_EQ(mem.Read(GAME)[Held], 0);
}

TEST(GamePanels, ScarfaceShowsNoMoreThanTheGame)
{
	const std::pair<Part, s32> bits[] = {{MAP, SHOWS_MAP}, {HEALTH, SHOWS_HEALTH}, {BALLS, SHOWS_BALLS}, {WEAPON, SHOWS_WEAPON},
		{CASH, SHOWS_CASH}, {BANK, SHOWS_BANK}, {DRUGS, SHOWS_DRUGS}, {COPS, SHOWS_COPS}, {GANGS, SHOWS_GANGS}};
	const s32 all = Playing().Read(GAME)[Shown];
	for (const auto& [part, bit] : bits)
	{
		for (const u8 off : {0x99, 0x95, 0x8d}) // not loaded, not running, not visible
		{
			GuestMemory mem = Playing();
			mem.Put(PartAt(part) + 0x64, off);
			EXPECT_EQ(mem.Read(GAME)[Shown], all & ~bit) << part;
		}
	}
	GuestMemory mem = Playing();
	PutMark(mem, 0, 15, 1, -400, -575);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 1);
	mem.Put(PartAt(MAP) + 0x64, OFF);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 0);
	mem.Put(PartAt(HEALTH) + 0x64, OFF);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	mem.Put(PartAt(BALLS) + 0x64, OFF);
	ExpectInvalid(mem, GAME, "a film");
}

TEST(GamePanels, ScarfaceTellsHowMuchThePoliceHaveSeen)
{
	GuestMemory mem = Playing();
	for (const auto& [place, seen] : {std::pair(64.9f, 649), {100.0f, 1000}, {150.0f, 1500}, {200.0f, 2000}})
	{
		mem.Put(TRACK + 0x28, place);
		EXPECT_EQ(mem.Read(GAME)[Seen], seen);
	}
	GuestMemory hidden = mem;
	hidden.Put(PartAt(FRAME) + 0x64, OFF);
	EXPECT_EQ(hidden.Read(GAME)[Seen], 0);
	hidden = mem;
	hidden.Put(PartAt(MAP) + 0x64, OFF); // it goes around the map
	EXPECT_EQ(hidden.Read(GAME)[Seen], 0);
	hidden = mem;
	hidden.Put<u32>(PartAt(FRAME) + 0x70, 0);
	EXPECT_EQ(hidden.Read(GAME)[Seen], 0);
	EXPECT_EQ(hidden.Read(GAME)[Valid], 1);
	ExpectRejected(mem, GAME, TRACK + 0x28, 201.0f, "past the end");
	ExpectRejected(mem, GAME, TRACK + 0x28, -1.0f, "before the start");
	ExpectRejected<u32>(mem, GAME, TRACK, 0x7ff434, "something else in its place");
}

TEST(GamePanels, ScarfaceHasNoGaugesOutsideOfPlay)
{
	const GuestMemory good = Playing();
	ExpectRejected<u32>(good, GAME, TONY_AT, 0, "no player");
	ExpectRejected<u32>(good, GAME, TONY, 0x7de514, "something else in his place");
	ExpectRejected<u32>(good, GAME, VALUES_AT, 0, "no values");
	ExpectRejected<u32>(good, GAME, DISPLAY_AT, 0, "no display");
	ExpectRejected<u32>(good, GAME, DISPLAY + 0xc, CITY_PARTS, "the pause menu has none of the parts");
	ExpectRejected<u32>(good, GAME, DISPLAY + 0x1c, OTHER_PARTS + 0x1000, "a list too long");
	ExpectRejected<u8>(good, GAME, LOADING, 1, "loading");
	ExpectRejected<u8>(good, GAME, PartAt(DIALOG) + 0x64, ON, "a message");
	ExpectRejected<u32>(good, GAME, PartAt(MAP) + 0xa0, 1, "the large map");
	ExpectRejected<u32>(good, GAME, PartAt(MAP) + 0x9c, 2, "the large map comes");
}

TEST(GamePanels, ScarfaceRefusesWrongValues)
{
	const GuestMemory good = Driving();
	const auto at = [](u32 value) { return NUMBERS + value * 4; };
	for (const u32 value : {13, 14, 18, 37, 38, 121})
		ExpectRejected<s32>(good, GAME, at(value), -1, "below 0");
	for (const u32 value : {13, 14, 18, 37})
		ExpectRejected<s32>(good, GAME, at(value), 0x7fffffff, "too large");
	for (const u32 value : {13, 32, 33, 34, 35, 37, 38, 39, 40, 73, 74, 121})
	{
		ExpectRejected<u32>(good, GAME, VALUES + 0x100 + 4 + value * 8, 0x02000000, "a value outside of memory");
	}
	for (const u32 value : {32, 34, 39, 73})
	{
		ExpectRejected(good, GAME, at(value), -1.0f, "below 0");
		ExpectRejected(good, GAME, at(value), 20000.0f, "more than full");
		ExpectRejected(good, GAME, at(value), NOT_A_NUMBER, "no number");
		ExpectRejected(good, GAME, at(value + 1), 0.0f, "nothing to fill");
	}
	ExpectRejected<u8>(good, GAME, VALUES + 0x100 + 8 + 37 * 8, 1, "health is a whole number");
	ExpectRejected<u8>(good, GAME, VALUES + 0x100 + 8 + 73 * 8, 0, "and the balls are not");
	ExpectRejected<s32>(good, GAME, at(38), 0, "no room for health");
	ExpectRejected<s32>(good, GAME, at(37), 801, "too healthy");
	ExpectRejected<s32>(good, GAME, at(121), 2, "neither in rage nor out of it");
	ExpectRejected(good, GAME, TONY + 0x70, 90000.0f, "out of the world");
	ExpectRejected(good, GAME, TONY + 0x78, NOT_A_NUMBER, "nowhere");
	ExpectRejected(good, GAME, CAR + 0x60, NOT_A_NUMBER, "facing nowhere");
	ExpectRejected(good, GAME, MOTION + 0x50, 1000.0f, "too fast");
	ExpectRejected(good, GAME, MOTION + 0x50, NOT_A_NUMBER, "no speed");
}

TEST(GamePanels, ScarfacesMarksComeFromTheRimAndTheNearestFirst)
{
	GuestMemory mem = Playing();
	PutMark(mem, 0, 21, 0, -500, -475); // 100 metres north, only where it is
	PutMark(mem, 1, 20, 8, -520, -575); // 20 metres west, with its place elsewhere in the object
	PutMark(mem, 2, 15, 1, -500, -1075); // 500 metres south, waits on the rim
	Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Nearby], 3);
	const auto expect = [&](u32 i, s16 east, s16 north, u32 look) {
		EXPECT_EQ(PointX(f[Points + i * MARKER_SIZE]), east) << i;
		EXPECT_EQ(PointY(f[Points + i * MARKER_SIZE]), north) << i;
		EXPECT_EQ(static_cast<u32>(f[Points + i * MARKER_SIZE + 1]), look) << i;
	};
	expect(0, 1000, -4500, 15);
	expect(1, 800, 500, MARKER_NEAR | 20);
	expect(2, 1000, 1500, MARKER_NEAR | 21);

	const u32 first = MARK, mark = MARK + 0x80;
	for (const auto& [address, value] : {std::pair(first, 0u), {first + 4, 0u}, {mark, 0x7ecd14u}, {mark + 0x30, 0u}, {mark + 0x30, 0x00058064u},
			 {mark + 0x3c, 0u}, {mark + 0x3c, 1u}, {mark + 0x3c, 29u}, {OBJECTS + 100 * 8, 0u}, {TARGETS + 0x70, 0x7fc00000u}})
	{
		GuestMemory less = mem;
		less.Put(address, value);
		EXPECT_EQ(less.Read(GAME)[Nearby], 2) << std::hex << address;
	}
	for (const u32 address : {0x809b04u, 0x809b08u, MARKS_AT, MARKS_AT + 4})
	{
		GuestMemory none = mem;
		none.Put<u32>(address, 0);
		EXPECT_EQ(none.Read(GAME)[Nearby], 0) << std::hex << address;
		EXPECT_EQ(none.Read(GAME)[Valid], 1);
	}
	mem.Put<u32>(MARKS_AT + 4, MARKS + 0x1000);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 0);
}

TEST(GamePanels, ScarfaceSaysWhichMarksAreOnAnotherLevel)
{
	GuestMemory mem = Playing();
	PutMark(mem, 0, 15, 1, -400, -575);
	const auto look = [&](float height, bool tells) {
		mem.Put(TARGETS + 0x74, height); // he is at 3
		mem.Put<u8>(MARK + 0x1c, tells);
		return mem.Read(GAME)[Points + 1];
	};
	EXPECT_EQ(look(6.5f, true), MARKER_ABOVE | 15);
	EXPECT_EQ(look(-0.5f, true), MARKER_BELOW | 15);
	EXPECT_EQ(look(5.5f, true), 15);
	EXPECT_EQ(look(0.5f, true), 15);
	EXPECT_EQ(look(100, false), 15);
}

TEST(GamePanels, ScarfaceHasTheCirclesOfTheGamesMap)
{
	GuestMemory mem = Playing();
	EXPECT_EQ(mem.Read(GAME)[Circles], 0);

	const auto expect = [](const Frame& f, u32 index, s16 east, s16 north, s32 radius) {
		const u32 at = Points + POINT_COUNT - (index + 1) * CIRCLE_SIZE;
		EXPECT_EQ(PointX(f[at]), east) << index;
		EXPECT_EQ(PointY(f[at]), north) << index;
		EXPECT_EQ(f[at + 1], radius) << index;
	};
	PutCircle(mem, 0, -500, -575, 360.8f);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Circles], 1);
	expect(f, 0, 1000, 500, 3608);

	for (u32 i = 1; i < 4; i++)
		PutCircle(mem, i, -600 - 10 * float(i), -625, 100 * float(i));
	f = mem.Read(GAME);
	EXPECT_EQ(f[Circles], 4);
	expect(f, 0, 1000, 500, 3608);
	expect(f, 3, -300, 0, 3000);

	// One that is over keeps its place and its size, and so does one that is beyond all maps.
	mem.Put<u8>(CIRCLE + 0x64, 0xd);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Circles], 3);
	expect(f, 0, -100, 0, 1000);
	mem.Put(CIRCLE + 0x100 + 0x70, 10000.0f);
	EXPECT_EQ(mem.Read(GAME)[Circles], 2);
	mem.Put(PartAt(MAP) + 0x64, OFF);
	EXPECT_EQ(mem.Read(GAME)[Circles], 0);
}

TEST(GamePanels, ScarfaceRefusesAWildCircle)
{
	GuestMemory mem = Playing();
	PutCircle(mem, 0, -500, -575, 360);
	for (const float wild : {-1.0f, 1e9f, std::numeric_limits<float>::quiet_NaN()})
	{
		ExpectRejected(mem, GAME, CIRCLE + 0x7c, wild, "its radius");
		if (wild != -1)
		{
			ExpectRejected(mem, GAME, CIRCLE + 0x70, wild, "its place to the east");
			ExpectRejected(mem, GAME, CIRCLE + 0x78, wild, "its place to the north");
		}
	}
	mem.Put(CIRCLE + 0x7c, 1e9f);
	mem.Put<u8>(CIRCLE + 0x64, 0xd);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1) << "the game does not draw it";
}

TEST(GamePanels, ScarfacesCirclesLeaveTheirRoomToTheMarks)
{
	GuestMemory mem = Playing();
	for (u32 i = 0; i < 40; i++)
		PutMark(mem, i, 21, 0, -500, -575 + float(i));
	for (u32 i = 0; i < 14; i++)
		PutCircle(mem, i, -500, -575, 75);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Circles], static_cast<s32>(CIRCLE_COUNT));
	ASSERT_EQ(f[Nearby], static_cast<s32>(MARKER_COUNT - CIRCLE_COUNT));
	for (u32 i = 0; i < MARKER_COUNT - CIRCLE_COUNT; i++)
		EXPECT_EQ(PointY(f[Points + i * MARKER_SIZE]), 500 + 10 * static_cast<s32>(i));
	for (u32 i = 0; i < CIRCLE_COUNT; i++)
		EXPECT_EQ(f[Points + POINT_COUNT - i * CIRCLE_SIZE - 1], 750);
}

TEST(GamePanels, ScarfaceBringsFarMarksInAlongTheWay)
{
	GuestMemory mem = Playing();
	PutMark(mem, 0, 15, 1, -500 + 6000, -575 - 3000);
	PutMark(mem, 1, 21, 0, -500 + 6000, -575 - 3000); // this one is only seen when it is near
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Nearby], 1);
	const int east = PointX(f[Points]) - f[East], north = PointY(f[Points]) - f[North];
	EXPECT_NEAR(east, 31000, 1);
	EXPECT_NEAR(north, -15500, 1);
}

TEST(GamePanels, ScarfaceKeepsTheNearestOfTooManyMarks)
{
	GuestMemory mem = Playing();
	for (u32 i = 0; i < 40; i++)
		PutMark(mem, i, 21, 0, -500, -575 + float(40 - i));
	PutMark(mem, 40, 15, 1, 0, 0);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Nearby], static_cast<s32>(MARKER_COUNT));
	EXPECT_EQ(f[Points + 1] & 0xff, 15);
	for (u32 i = 1; i < MARKER_COUNT; i++)
		EXPECT_EQ(PointY(f[Points + i * MARKER_SIZE]), 500 + 10 * static_cast<s32>(i));
}

TEST(GamePanels, ScarfaceHasAMapForEachPartOfTheWorld)
{
	GuestMemory mem = Playing();
	EXPECT_EQ(SceneAfter(mem, 0), 1);
	mem.Put(TONY + 0x78, -4000.0f); // at sea, half way to the islands
	EXPECT_EQ(SceneAfter(mem, 0), 1);
	EXPECT_EQ(SceneAfter(mem, 1), 1);
	EXPECT_EQ(SceneAfter(mem, 2), 2);
	mem.Put(TONY + 0x78, -4700.0f);
	EXPECT_EQ(SceneAfter(mem, 1), 2);
	mem.Put(TONY + 0x78, -3700.0f);
	EXPECT_EQ(SceneAfter(mem, 2), 1);

	PutPlace(mem, TONY + 0x70, -2925 + 12, -8290 - 30);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Scene], 2);
	EXPECT_EQ(f[East], 120);
	EXPECT_EQ(f[North], -300);

	// The first mission is far from all of it, and has a map only after it.
	PutPlace(mem, TONY + 0x70, -9359, -8089);
	EXPECT_EQ(SceneAfter(mem, 0), 0);
	EXPECT_EQ(mem.Read(GAME)[East], 0 + (-9359 + 9000) * 10);
	mem.Put<u32>(STREETS + 4, 23);
	EXPECT_EQ(SceneAfter(mem, 0), 3);
	EXPECT_EQ(mem.Read(GAME)[East], 100);
}

TEST(GamePanels, ScarfaceKnowsTheFloorOfABuilding)
{
	GuestMemory mem = Playing();
	PutPlace(mem, TONY + 0x70, 1281 + 5, -825 - 7);
	PutFloors(mem, 18, 3, 1);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Scene], 18 * 8 + 1);
	EXPECT_EQ(f[East], 50);
	EXPECT_EQ(f[North], -70);

	// Until the map of the building is there, or the player is on one of its floors, the last map stays.
	const auto changed = [&](u32 address, u32 value) {
		GuestMemory other = mem;
		other.Put(address, value);
		return SceneAfter(other, 1);
	};
	EXPECT_EQ(changed(MAP_READY, 0), 1);
	EXPECT_EQ(changed(FLOORS + 0x10, 0), 1);
	EXPECT_EQ(changed(DRAWN + 0x100 + 0x28, 0x3f000000), 1);
	EXPECT_EQ(changed(FLOORS + 4, FLOORS + 0x100 + 9 * 12), 1);
	EXPECT_EQ(changed(MAPS + 6 * 24 + 0x14, 0), 1);
	EXPECT_EQ(changed(MAPS + 6 * 24, 24), 1);
	// One without a map in the game.
	EXPECT_EQ(changed(BUILDING, 12), 1);
}

namespace
{
	constexpr u32 GAUGES = Bit(Item::Map) | Bit(Item::Health) | Bit(Item::Rage) | Bit(Item::Weapon) | Bit(Item::Money) | Bit(Item::Heat);

	/// The parts that are not drawn, one bit for each.
	u32 PartsOff(const GuestMemory& mem)
	{
		GuestMemory copy = mem;
		u32 off = 0;
		const bool more_than_health = copy.Bytes()[PageAt(HEALTH) + 0x13];
		for (u32 part = 0; part < PARTS; part++)
		{
			const bool drawn = copy.Bytes()[DrawnWord(part) + 3];
			off |= drawn ? 0 : 1 << part;
			for (u32 kind = 0; kind < KINDS; kind++)
			{
				EXPECT_EQ(copy.Bytes()[EntryOf(part, 0, kind)] & 1, drawn && !HiddenAnyway(part, kind)) << part << ", " << kind;
				EXPECT_EQ(copy.Bytes()[EntryOf(part, 1, kind)] & 1, part == HEALTH && more_than_health) << "the other layer of " << part << ", " << kind;
			}
		}
		return off;
	}
	s32 MarksThatFit(GuestMemory mem) { return mem.Bytes()[ROOM_FOR_MARKS]; }
	constexpr u32 ALL_OFF = (1 << PARTS) - 1, NONE_OFF = 1 << DIALOG;
} // namespace

TEST(GamePanels, ScarfacesReaderDoesNotNoticeThatItsGaugesAreGone)
{
	ExpectTheReaderDoesNotNotice(GAME, Playing().Bytes());
}

TEST(GamePanels, ScarfaceDrawsOnlyWhatThePanelDoesNot)
{
	GuestMemory mem = Playing();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), GAUGES & ~Bit(Item::Map), false));
	EXPECT_EQ(PartsOff(mem), ALL_OFF & ~(1u << MAP | 1u << FRAME));
	EXPECT_EQ(MarksThatFit(mem), 150);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), GAUGES, false));
	EXPECT_EQ(PartsOff(mem), ALL_OFF);
	EXPECT_EQ(mem.Bytes()[PageAt(HEALTH) + 0x13], 1);
	EXPECT_EQ(MarksThatFit(mem), 0);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), Bit(Item::Money), false));
	EXPECT_EQ(PartsOff(mem), NONE_OFF | 1 << CASH | 1 << BANK | 1 << DRUGS);
	EXPECT_EQ(MarksThatFit(mem), 150);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), GAUGES, true)) << "hardcore mode";
	EXPECT_EQ(PartsOff(mem), NONE_OFF);
}

TEST(GamePanels, ScarfaceKeepsWhatItHidesItself)
{
	for (const Part part : {MAP, HEALTH})
	{
		GuestMemory mem = Playing();
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), GAUGES, false));
		// Now the game takes its part away, and then the panel goes.
		mem.Put(PartAt(part) + 0x64, OFF);
		PutPage(mem, part, false);
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), GAUGES, false));
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
		EXPECT_EQ(PartsOff(mem), NONE_OFF | 1 << part);

		// And when it brings it back, that is taken off again.
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), GAUGES, false));
		mem.Put(PartAt(part) + 0x64, ON);
		PutPage(mem, part, true);
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), GAUGES, false));
		EXPECT_EQ(PartsOff(mem), ALL_OFF);
	}
}

TEST(GamePanels, ScarfacesGaugesComeBackAfterAStateWithoutThem)
{
	GuestMemory mem = Playing();
	OwnDisplay before;
	EXPECT_TRUE(before.Update(GAME, mem.Bytes(), GAUGES, false));
	OwnDisplay display = AfterLoading();
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), Playing().Bytes());
}

TEST(GamePanels, ScarfaceWritesToNoPageThatIsGone)
{
	// The pause menu frees the parts, their pages and the lists. The names of the pages are still there then.
	GuestMemory mem = Playing();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), GAUGES, false));
	mem.Put(DISPLAY + 0xc, CITY_PARTS);
	GuestMemory gone = mem;
	for (u32 part = 0; part < PARTS; part++)
	{
		for (u32 at = PageAt(part); at < PageAt(part) + 0x1000; at += 0x100)
			gone.Put<u32>(at, 0x00aaaaaa);
	}
	gone.Put<u32>(DRAWING + 0x14 + 3 * 4, 0);
	gone.Put<u32>(LISTS + 0xd4, 0);
	const std::vector<u8> before = gone.Bytes();
	OwnDisplay other = display;
	EXPECT_FALSE(other.Update(GAME, gone.Bytes(), 0, false));
	EXPECT_EQ(gone.Bytes(), before);
	// While they are there, they come back also without the parts.
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(PartsOff(mem), NONE_OFF);
	EXPECT_EQ(MarksThatFit(mem), 150);
}

TEST(GamePanels, ScarfaceWritesOnlyToPagesItIsSureOf)
{
	const auto unchanged = [](GuestMemory mem, u32 part) {
		const std::vector<u8> before = mem.Bytes();
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), GAUGES, false));
		const auto same = [&](u32 at) { return std::equal(before.begin() + at, before.begin() + at + 4, mem.Bytes().begin() + at); };
		for (u32 kind = 0; kind < KINDS; kind++)
			EXPECT_TRUE(same(EntryOf(part, 0, kind))) << kind;
		EXPECT_TRUE(same(DrawnWord(part)));
		EXPECT_FALSE(same(DrawnWord(CASH)));
	};
	for (const auto& [address, value] : {std::pair(PageAt(MAP), 0x801190u), {PageAt(MAP) + 8, 1u}, {PartAt(MAP) + 0x44, 0u},
			 {LAYOUT + MAP * 0x100 + 0x40, 0u}})
	{
		GuestMemory mem = Playing();
		mem.Put(address, value);
		unchanged(mem, MAP);
	}
	for (const auto& [address, value] : {std::pair(LayerAt(HEALTH, 0), 0x8011d0u), {LayerAt(HEALTH, 0) + 8, 1u}, {PartAt(HEALTH) + 0x74, 0u}})
	{
		GuestMemory mem = Playing();
		mem.Put(address, value);
		unchanged(mem, HEALTH);
	}
}

TEST(GamePanels, ScarfaceLeavesAListOfMarksThatItDoesNotKnow)
{
	for (const auto& [address, value] : {std::pair(ROOM_FOR_MARKS, 100u), {LISTS + 0xd4, 0u}, {PartAt(MAP), 0x7f9234u}})
	{
		GuestMemory mem = Playing();
		mem.Put(address, value);
		const s32 before = MarksThatFit(mem);
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), GAUGES, false));
		EXPECT_EQ(MarksThatFit(mem), before) << std::hex << address;
	}
}

TEST(GamePanels, ScarfaceFindsAPictureInTheListForItsPlace)
{
	// Sprites and texts have a list for each order that they are drawn in, and are there by their number.
	constexpr u32 SPRITE = PictureAt(MAP, 0, 0), TEXT = PictureAt(MAP, 0, 1), LIST = 0x009c0000;
	constexpr u32 FIRST = PARTS * LAYERS, OWN = FIRST + 7, END = FIRST + 10; // the numbers up to FIRST belong to other pictures
	const auto is_taken = [](u32 picture, u32 order, u32 list, u32 count_at, u32 size) {
		GuestMemory mem = Playing();
		mem.Put<u8>(picture + 0x12, order);
		mem.Put(LISTS + list, LIST);
		mem.Put(LISTS + count_at, OWN + 1);
		mem.Put<u32>(picture + 0x2c, OWN << 7 | 0x40);
		for (u32 number = FIRST; number < END; number++)
			mem.Put<u32>(LIST + number * size, 1);
		GuestMemory few = mem;
		OwnDisplay display, other;
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), GAUGES, false));
		for (u32 number = FIRST; number < END; number++)
			EXPECT_EQ(mem.Bytes()[LIST + number * size], number != OWN) << order << ", " << number;

		few.Put(LISTS + count_at, OWN); // now the number is past the end
		EXPECT_TRUE(other.Update(GAME, few.Bytes(), GAUGES, false));
		EXPECT_EQ(few.Bytes()[LIST + OWN * size], 1) << order;
	};
	for (const auto& [order, list] : {std::pair(0u, 0xb0u), {1u, 0xbcu}, {2u, 0xc8u}, {3u, 0xc8u}, {6u, 0xa4u}})
		is_taken(SPRITE, order, list, list + 4, 0x60);
	for (const auto& [order, list] : {std::pair(0u, 0x19cu), {1u, 0x19cu}, {2u, 0x18cu}, {3u, 0x18cu}, {6u, 0x17cu}})
		is_taken(TEXT, order, list + 4, list + 8, 4);
}

namespace
{
	/// Where one of the game's maps is on the disc, and its checksum.
	struct File
	{
		u32 sector, size, crc;
	};
	constexpr File TUTORIAL = {1390732, 4832, 0x14d4be59}, PICTURES = {1364066, 187767, 0x4a3d9e7e}, TITLE = {1390629, 17717, 0x46f11223},
				   POSTER = {1390314, 35939, 0x96d960df}, FONT = {1390286, 50580, 0x782bb9d7};
	constexpr File BANK_FLOORS[] = {{1389968, 5984, 0x812a6923}, {1389971, 2336, 0xd4499058}};
	constexpr u32 SEA = 0xff182436;

	void Append(std::vector<u8>& to, const void* from, size_t size)
	{
		const u8* bytes = static_cast<const u8*>(from);
		to.insert(to.end(), bytes, bytes + size);
	}

	template <typename T>
	void Append(std::vector<u8>& to, T value)
	{
		Append(to, &value, sizeof(value));
	}

	void Append(std::vector<u8>& to, const std::vector<u8>& from) { Append(to, from.data(), from.size()); }

	/// A chunk with others inside it.
	std::vector<u8> Chunk(u32 number, const std::vector<u8>& own, const std::vector<u8>& inside = {})
	{
		std::vector<u8> chunk;
		Append(chunk, number);
		Append(chunk, static_cast<u32>(12 + own.size()));
		Append(chunk, static_cast<u32>(12 + own.size() + inside.size()));
		chunk.insert(chunk.end(), own.begin(), own.end());
		chunk.insert(chunk.end(), inside.begin(), inside.end());
		return chunk;
	}

	/// A rectangle of a map in metres.
	struct Ground
	{
		float x0, z0, x1, z1, height;
		u16 colour;
	};

	/// A map in the way the game has them: one packet with a strip of four corners for each rectangle, of which the first two end
	/// no triangle. The older way has two numbers for a texture in place of the byte that says so.
	std::vector<u8> MapFile(const std::vector<Ground>& grounds, bool older = false)
	{
		const u32 corners = static_cast<u32>(grounds.size()) * 4, count = corners << 16;
		const float scale = 0.5f;
		std::vector<u8> own(16);
		Append<u32>(own, 0x31000000); // a command with four words
		own.resize(own.size() + 16);
		Append<u32>(own, 0x6c048000);
		Append(own, corners);
		own.resize(own.size() + 28);
		Append(own, scale);
		own.resize(own.size() + 28);
		Append<u32>(own, 0x20000000); // and one with a word
		Append<u32>(own, 0xffffffff);
		Append(own, (older ? 0x75008004 : 0x6200c004) | count);
		for (size_t i = 0; i < grounds.size(); i++)
		{
			Append<u32>(own, older ? 0x7fff0001 : 0x00000101);
			if (older)
			{
				Append<u32>(own, 0x00007fff);
				Append<u32>(own, 0x00017ffe);
				Append<u32>(own, 0x7fff0000);
			}
		}
		Append(own, 0x6f00c005 | count);
		for (const Ground& g : grounds)
		{
			for (int i = 0; i < 4; i++)
				Append(own, g.colour);
		}
		Append(own, 0x79008006 | count);
		for (const Ground& g : grounds)
		{
			for (int i = 0; i < 4; i++)
			{
				Append(own, static_cast<s16>((i & 1 ? g.x1 : g.x0) / scale));
				Append(own, static_cast<s16>(g.height / scale));
				Append(own, static_cast<s16>((i & 2 ? g.z1 : g.z0) / scale));
			}
		}
		return Chunk(0x10000, {}, Chunk(0x10012, own));
	}

	/// A road above the land, though it is first in the file. The map is 384 by 448 metres.
	const std::vector<Ground> ROAD_AND_LAND = {{-9379, -8150, -9359, -8000, 2, 0x001f}, {-9469, -8123, -9269, -8023, 1, 0x7c00}};

	void PutFile(Disc& disc, const File& file, const std::vector<u8>& bytes)
	{
		std::vector<u8>& to = disc.Add(file.sector, (file.size + 2047) / 2048 * 2048);
		ASSERT_LE(bytes.size() + 4, file.size);
		std::copy(bytes.begin(), bytes.end(), to.begin());
		ForceChecksum(std::span(to).first(file.size), file.crc);
	}

	/// The bytes a game keeps for a texture that it sends as a 32-bit picture of half the width.
	std::vector<u8> Upload32Pixels(int width, int height)
	{
		const std::unique_ptr<GSLocalMemory> gs = std::make_unique<GSLocalMemory>();
		for (int y = 0; y < height; y++)
		{
			for (int x = 0; x < width; x++)
				gs->WritePixel4(x, y, IndexAt(x, y, 4), 0, std::max(1, width / 64));
		}
		std::vector<u8> pixels;
		for (int i = 0; i < width * height / 8; i++)
			Append(pixels, gs->ReadPixel32(i % (width / 2), i / (width / 2), 0, std::max(1, width / 128)));
		return pixels;
	}

	/// One picture in the way the game has them, with its name.
	std::vector<u8> PictureChunk(const std::string& name, int width, int height)
	{
		std::vector<u8> own;
		Append<u32>(own, 0);
		Append<u32>(own, 0);
		Append<u32>(own, 13);
		for (const int value : {width, height, 4, 64, width * height / 2})
			Append<u32>(own, value);
		for (int i = 0; i < 16; i++)
			Append(own, GsColour(i));
		const std::vector<u8> pixels = width == height && width >= 32 ? Upload32Pixels(width, height) : LinearPixels(width, height, 4);
		own.insert(own.end(), pixels.begin(), pixels.end());
		std::vector<u8> named = {static_cast<u8>(name.size() + 2)};
		Append(named, name.data(), name.size());
		named.resize(named.size() + 2);
		return Chunk(0x19001, named, Chunk(0x19002, own));
	}

	std::vector<u8> PictureFile(std::initializer_list<std::tuple<std::string, int, int>> pictures)
	{
		std::vector<u8> inside;
		for (const auto& [name, width, height] : pictures)
			Append(inside, PictureChunk(name, width, height));
		return Chunk(0xff443350, {}, inside);
	}

	constexpr std::string_view LETTERS = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789$,./%-";

	/// The place in the font's picture made up here of a character, which is 5 to 13 pixels wide.
	constexpr int LetterLeft(int i) { return i % 16 * 16 + 1; }
	constexpr int LetterTop(int i) { return i / 16 * 32 + 3; }
	constexpr int LetterWidth(int i) { return 5 + i % 9; }

	std::vector<u8> FontFile()
	{
		std::vector<u8> letters;
		Append<u32>(letters, static_cast<u32>(LETTERS.size() + 1));
		const auto add = [&](u32 picture, float left, float top, float width, u32 code) {
			Append(letters, picture);
			for (const float edge : {left / 256, 1 - (top + 28) / 128, (left + width) / 256, 1 - top / 128, 0.0f, 0.0f, 0.0f, 0.0f})
				Append(letters, edge);
			Append(letters, code);
		};
		add(1, 1, 1, 5, 'A'); // from another picture, for a language of its own
		for (int i = 0; i < static_cast<int>(LETTERS.size()); i++)
			add(0, LetterLeft(i), LetterTop(i), LetterWidth(i), LETTERS[i]);
		std::vector<u8> inside = PictureChunk("", 256, 128);
		Append(inside, PictureChunk("", 256, 64));
		Append(inside, Chunk(0x22001, letters));
		return Chunk(0xff443350, {}, Chunk(0x22000, std::vector<u8>(20), inside));
	}

	Disc MadeUpDisc()
	{
		Disc disc;
		PutFile(disc, PICTURES, PictureFile({{"something else.tga", 32, 32}, {"m16.tga", 64, 32}, {"MIcon29.png", 16, 16}, {"icon_cops.tga", 32, 32}}));
		PutFile(disc, TITLE, PictureFile({{"roundrectanglecorner.tga", 64, 16}, {"ScarfaceTWIY.tga", 256, 128}}));
		PutFile(disc, POSTER, PictureFile({{"death_tony.tga", 128, 128}}));
		PutFile(disc, FONT, FontFile());
		PutFile(disc, TUTORIAL, MapFile(ROAD_AND_LAND));
		PutFile(disc, BANK_FLOORS[0], MapFile({{1150, -80, 1158, -68, 0, 0x7fff}}));
		PutFile(disc, BANK_FLOORS[1], MapFile({{1154, -80, 1162, -68, 9, 0x7fff}}));
		return disc;
	}

	/// The map as one picture.
	struct Whole
	{
		int width = 0, height = 0;
		std::vector<u32> pixels;

		explicit Whole(const std::vector<Picture>& pictures)
		{
			for (const Picture& p : pictures)
			{
				if (p.name != "map")
					continue;
				width = p.width * 8;
				height = p.height * 8;
				pixels.resize(size_t(width) * height);
				for (int y = 0; y < p.height; y++)
					std::copy_n(p.pixels.begin() + y * p.width, p.width, pixels.begin() + size_t(p.tile / 8 * p.height + y) * width + p.tile % 8 * p.width);
			}
		}

		u32 At(int x, int y) const { return pixels.at(size_t(y) * width + x); }
	};
} // namespace

TEST(GamePanelArt, ScarfaceDrawsTheHigherPartsOfAMapOverTheLower)
{
	for (const bool older : {false, true})
	{
		SCOPED_TRACE(older);
		Disc disc = MadeUpDisc();
		PutFile(disc, TUTORIAL, MapFile(ROAD_AND_LAND, older));
		Collector collector;
		ASSERT_TRUE(PublishDisc(GAME, disc.Reader(), collector.Sink(), 3));
		const Whole map(collector.pictures);
		ASSERT_EQ(map.width, 192);
		ASSERT_EQ(map.height, 224);
		const int x = 96, y = 112; // the middle, which is the place (-9369, -8073)
		constexpr u32 ROAD = 0xfff80000, LAND = 0xff0000f8;
		EXPECT_EQ(map.At(x, y), ROAD);
		EXPECT_EQ(map.At(x + 4, y), ROAD);
		EXPECT_EQ(map.At(x + 6, y), LAND);
		EXPECT_EQ(map.At(x + 48, y), LAND);
		EXPECT_EQ(map.At(x + 51, y), SEA);
		EXPECT_EQ(map.At(x, y - 35), ROAD) << "north is up";
		EXPECT_EQ(map.At(x, y + 37), ROAD);
		EXPECT_EQ(map.At(x, y + 40), SEA);
		EXPECT_EQ(map.At(x + 20, y - 24), LAND);
		EXPECT_EQ(map.At(x + 20, y - 27), SEA);
	}
}

TEST(GamePanelArt, ScarfacesOtherFloorsAreDarkerAndBelow)
{
	Disc disc = MadeUpDisc();
	const auto draw = [&](s32 scene) {
		Collector collector;
		EXPECT_TRUE(PublishDisc(GAME, disc.Reader(), collector.Sink(), scene));
		return Whole(collector.pictures);
	};
	constexpr u32 FLOOR = 0xfff8f8f8, FAINT = 0xff888e97;
	const Whole first = draw(17 * 8), second = draw(17 * 8 + 1);
	ASSERT_EQ(first.width, 240);
	const int left = 120 - 10, right = 120 + 30, both = 120 + 10, y = 136;
	EXPECT_EQ(first.At(left, y), FLOOR);
	EXPECT_EQ(first.At(both, y), FLOOR) << "the player's floor covers the one above";
	EXPECT_EQ(first.At(right, y), FAINT);
	EXPECT_EQ(second.At(left, y), FAINT);
	EXPECT_EQ(second.At(both, y), FLOOR);
	EXPECT_EQ(second.At(right, y), FLOOR);
}

TEST(GamePanelArt, ScarfacesPicturesAreTurnedAndNamed)
{
	Disc disc = MadeUpDisc();
	Collector collector;
	ASSERT_TRUE(PublishDisc(GAME, disc.Reader(), collector.Sink(), 0));
	const std::tuple<std::string, int, int> expected[] = {
		{"weapon13", 64, 32}, {"icon26", 16, 16}, {"cops", 32, 32}, {"title", 256, 128}, {"poster", 128, 128}};
	ASSERT_EQ(collector.pictures.size(), std::size(expected) + 1) << "with the letters, and no map without a scene";
	for (size_t i = 0; i < std::size(expected); i++)
	{
		const auto& [name, width, height] = expected[i];
		Picture picture = collector.pictures[i];
		EXPECT_EQ(picture.name, name);
		for (int y = 0; y < height / 2; y++)
			std::swap_ranges(picture.pixels.begin() + y * width, picture.pixels.begin() + (y + 1) * width, picture.pixels.end() - (y + 1) * width);
		ExpectMadeUpPicture(picture, width, height, 4);
	}
}

TEST(GamePanelArt, ScarfacesLettersEachHaveACell)
{
	Disc disc = MadeUpDisc();
	Collector collector;
	ASSERT_TRUE(PublishDisc(GAME, disc.Reader(), collector.Sink(), 0));
	const Picture& letters = collector.pictures.back();
	const int count = static_cast<int>(LETTERS.size());
	ASSERT_EQ(letters.name, "letters");
	ASSERT_EQ(letters.width, 24 * count);
	ASSERT_EQ(letters.height, 28);
	for (int i = 0; i < count; i++)
	{
		for (int y = 0; y < 28; y++)
		{
			for (int x = 0; x < 24; x++)
			{
				const bool inside = x >= 2 && x < 2 + LetterWidth(i);
				// The file has the picture upside down.
				const u32 colour = inside ? ArgbColour(IndexAt(LetterLeft(i) + x - 2, 127 - LetterTop(i) - y, 4)) : 0;
				ASSERT_EQ(letters.pixels[(y * count + i) * 24 + x], colour) << LETTERS[i] << " " << x << "," << y;
			}
		}
	}
}

TEST(GamePanelArt, ScarfaceNeedsAllOfItsLetters)
{
	Disc disc = MadeUpDisc();
	std::vector<u8> font = FontFile();
	const size_t last = font.size() - 4; // the code of the last one
	ASSERT_EQ(font[last], '-');
	font[last] = '_';
	PutFile(disc, FONT, font);
	Collector collector;
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), collector.Sink(), 0));
}

TEST(GamePanelArt, ScarfaceTakesNothingFromAnotherDisc)
{
	for (const File& file : {PICTURES, TITLE, POSTER, FONT, TUTORIAL})
	{
		Disc disc = MadeUpDisc();
		disc.At(file.sector)[file.size / 2] ^= 1;
		Collector collector;
		EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), collector.Sink(), 3));
		EXPECT_TRUE(std::ranges::none_of(collector.pictures, [](const Picture& p) { return p.name == "map"; }));
	}
	Disc disc = MadeUpDisc();
	for (const size_t limit : {1, 3, 4, 6, 7, 20})
	{
		Collector collector;
		collector.limit = limit;
		EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), collector.Sink(), 3));
		EXPECT_EQ(collector.pictures.size(), limit) << "stops when it is told to";
	}
}

namespace
{
	constexpr Game EUROPE = Game::ScarfaceEurope;

	class ScarfaceEditions : public testing::TestWithParam<Game>
	{
	protected:
		void UseDisc(GuestMemory& mem) const
		{
			if (GetParam() == GAME)
				return;
			auto& b = mem.Bytes();
			const auto move = [&](u32 from, u32 to, u32 size = 4) {
				std::copy_n(b.begin() + from, size, b.begin() + to);
				std::fill_n(b.begin() + from, size, 0);
			};
			move(TONY_AT, 0x8098fc);
			move(VALUES_AT, 0x80b54c);
			move(DISPLAY_AT, 0x81edb8);
			move(OBJECTS_AT, 0x80b454, 8);
			move(MARKS_AT, 0x81fc10, 8);
			move(LOADING, 0x80a8bc);
			move(BUILDING, 0x808d38, 8);
			move(STREETS, 0x80b638, 8);
			move(MAPS, 0x82f890, 57 * 24);
			move(0x809b04, 0x80a9fc, 8);
			move(DRAWING_AT, 0x80bc7c);

			mem.Put<u32>(TONY, 0x7df590);
			mem.Put<u32>(TRACK, 0x8004b0);
			for (u32 part = 0; part < PARTS; part++)
			{
				mem.Put(PartAt(part), PART_CLASS[part] + 0x1080);
				mem.Put<u32>(PageAt(part), 0x802250);
				for (u32 layer = 0; layer < LAYERS; layer++)
				{
					mem.Put<u32>(LayerAt(part, layer), 0x802210);
					for (u32 kind = 0; kind < KINDS; kind++)
						mem.Put(PictureAt(part, layer, kind), PICTURE_CLASS[kind] + 0x1080);
				}
			}
			mem.Put<u32>(MARK + 0x80, 0x7edd90);
			mem.Put<u32>(CIRCLE, 0x7fa410);
			for (u32 i = 0; i < 3; i++)
				mem.Put<u32>(DRAWN + i * 0x100, 0x7e1050);
		}
	};
	INSTANTIATE_TEST_SUITE_P(Discs, ScarfaceEditions, testing::Values(GAME, EUROPE));
} // namespace

TEST_P(ScarfaceEditions, TheSameValuesAtTheWheelAndInABuilding)
{
	const Game game = GetParam();
	const Game other = game == GAME ? EUROPE : GAME;
	EXPECT_EQ(Identify("SLES-54182", 0x301a1b6e), EUROPE);
	EXPECT_EQ(Identify("SLES-54182", 0x41f4a178), Game::None);
	const auto compare = [&](GuestMemory& mem) {
		Frame expected = mem.Read(GAME);
		ASSERT_EQ(expected[Valid], 1);
		expected[Id] = static_cast<s32>(game);
		UseDisc(mem);
		EXPECT_EQ(mem.Read(game), expected);
		EXPECT_EQ(mem.Read(other)[Valid], 0);
		EXPECT_FALSE(OwnDisplay().Update(other, mem.Bytes(), GAUGES, false));
	};
	GuestMemory car = Driving();
	PutMark(car, 0, 7, 8, -501, -570);
	PutCircle(car, 0, -550, -575, 40);
	compare(car);
	GuestMemory floor = Playing();
	PutPlace(floor, TONY + 0x70, 1286, -832);
	PutFloors(floor, 18, 3, 1);
	compare(floor);
	ExpectRejected<u8>(floor, game, game == GAME ? LOADING : 0x80a8bc, 1, "loading");
}

TEST_P(ScarfaceEditions, HidesAndRestoresTheSameParts)
{
	const Game game = GetParam();
	GuestMemory mem = Playing();
	UseDisc(mem);
	ExpectTheReaderDoesNotNotice(game, mem.Bytes());
	auto before = mem.Bytes();
	OwnDisplay display;
	ASSERT_TRUE(display.Update(game, mem.Bytes(), GAUGES, false));
	EXPECT_EQ(PartsOff(mem), ALL_OFF);
	EXPECT_EQ(MarksThatFit(mem), 0);
	ASSERT_TRUE(display.Update(game, mem.Bytes(), 0, false));
	EXPECT_TRUE(mem.Bytes() == before);
	mem.Put<u32>(PageAt(BALLS), game == GAME ? 0x802250 : 0x8011d0);
	EXPECT_TRUE(display.Update(game, mem.Bytes(), GAUGES, false));
	EXPECT_EQ(PartsOff(mem), ALL_OFF & ~(1u << BALLS));
}

TEST(GamePanelArt, EuropeanScarfaceFindsTheArchiveAndChecksThePictures)
{
	Disc disc = MadeUpDisc();
	Collector out;
	EXPECT_FALSE(PublishDisc(EUROPE, disc.Reader(), out.Sink(), 3));

	constexpr u32 DIRECTORY = 20, SIZE = 2048, ARCHIVE = 30000, LENGTH = 572868 * 2048;
	auto& volume = disc.Add(16, 2048);
	std::memcpy(&volume[1], "CD001", 5);
	std::memcpy(&volume[158], &DIRECTORY, 4);
	std::memcpy(&volume[166], &SIZE, 4);
	auto& root = disc.Add(DIRECTORY, SIZE);
	root[0] = 48;
	std::memcpy(&root[2], &ARCHIVE, 4);
	std::memcpy(&root[10], &LENGTH, 4);
	root[32] = 12;
	std::memcpy(&root[33], "CEMENT.RCF;1", 12);
	EXPECT_FALSE(PublishDisc(EUROPE, disc.Reader(), out.Sink(), 3));

	auto icon = PictureFile({{"m16.tga", 64, 32}});
	ForceChecksum(std::span(icon).last(64 + 64 * 32 / 2), 0xd00787e8);
	auto& pictures = disc.Add(ARCHIVE + 545661, 187811);
	std::copy(icon.begin(), icon.end(), pictures.begin());
	disc.Add(ARCHIVE + 572175, 0) = disc.At(FONT.sector);
	disc.Add(ARCHIVE + 572203, 0) = disc.At(POSTER.sector);
	disc.Add(ARCHIVE + 572762, 0) = disc.At(TITLE.sector);
	disc.Add(ARCHIVE + 572865, 0) = disc.At(TUTORIAL.sector);
	ASSERT_TRUE(PublishDisc(EUROPE, disc.Reader(), out.Sink(), 3));
	ASSERT_FALSE(out.pictures.empty());
	EXPECT_EQ(out.pictures.front().name, "weapon13");
	EXPECT_EQ(Whole(out.pictures).width, 192);

	// A complete file is present, but the directory entry no longer covers its sectors.
	for (const auto& [start, size] : {std::pair(ARCHIVE, LENGTH - 2048), {0u, LENGTH}, {0xfff80000u, LENGTH}})
	{
		std::memcpy(&root[2], &start, 4);
		std::memcpy(&root[10], &size, 4);
		const SectorReader directory_only = [&](u32 sector, std::span<u8> bytes) {
			EXPECT_TRUE(sector == 16 || sector == DIRECTORY);
			return disc.Reader()(sector, bytes);
		};
		Collector refused;
		EXPECT_FALSE(PublishDisc(EUROPE, directory_only, refused.Sink(), 3));
		EXPECT_TRUE(refused.pictures.empty());
	}
	std::memcpy(&root[2], &ARCHIVE, 4);
	std::memcpy(&root[10], &LENGTH, 4);

	Collector one;
	one.limit = 1;
	EXPECT_FALSE(PublishDisc(EUROPE, disc.Reader(), one.Sink(), 3));
	EXPECT_EQ(one.pictures.size(), 1u);
	pictures[icon.size() - 1] ^= 1;
	Collector bad;
	EXPECT_FALSE(PublishDisc(EUROPE, disc.Reader(), bad.Sink(), 3));
	EXPECT_TRUE(bad.pictures.empty());
}

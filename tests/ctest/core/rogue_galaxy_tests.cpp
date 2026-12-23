// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Rogue Galaxy's panel.

#include "GamePanels/GamePanels.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <iterator>
#include <string>
#include <utility>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::RogueGalaxy;
	constexpr u32 MINIMAP = 0x4d8830, STATUS = 0x4d8730, SAVED = 0x5c0eb0, FIRST_BITS = 0x4526e0;
	constexpr u32 PLACE = 0x01000000, KIND = 0x01001000, LEVELS = 0x01001100, ROWS = 0x01001200;
	constexpr u32 PLANET = 0x4baf50, PARTS = 0x01002000, CELLS = 0x01003001, DOORS = 0x01004010;
	constexpr u32 TASKS = 0x01005000, TASK_ROWS = 0x01005100, GOALS = 0x01005200, TRANSPORTERS = 0x01006000;
	constexpr u32 SHEETS = 0x01010000, SYMBOLS = 0x01030000;
	constexpr u32 WIDTH = 6, HEIGHT = 4, PART = PARTS + 0x78, FIRST_CELL = 1000 + 24;

	constexpr u32 FIRST = Points; // where the first of the party is

	constexpr u32 Character(u32 number) { return 0x5c7d80 + number * 0x4c8; }

	void PutText(GuestMemory& mem, u32 at, std::string_view text)
	{
		std::copy(text.begin(), text.end(), mem.Bytes().begin() + at);
		mem.Bytes()[at + text.size()] = 0;
	}

	void PutStep(GuestMemory& mem, u32 step, u32 name, std::string_view text)
	{
		mem.Put(step, name);
		mem.Put<u16>(step + 12, 5); // on now and before the last film, off in between
		PutText(mem, name, text);
	}

	void PutCharacter(GuestMemory& mem, u32 number, u32 kind, u32 level, s32 health, s32 most, s32 ability, s16 most_ability)
	{
		const u32 at = Character(number);
		mem.Put(at, kind);
		mem.Put<u16>(at + 0x10, level | 0x400);
		mem.Put(at + 0x14, health);
		mem.Put(at + 0x18, ability);
		mem.Put(at + 0x1c, most - 7);
		mem.Put(at + 0x20, most);
		mem.Put<s16>(at + 0x24, most_ability - 1);
		mem.Put(at + 0x26, most_ability);
		mem.Put(at + 0x1c4, 1000.0f);
		mem.Put(at + 0x230, KIND);
		mem.Put<s32>(at + 0x4b8, 20 + number);
	}

	void PutExplored(GuestMemory& mem, u32 x, u32 y, bool explored = true)
	{
		const u32 bit = FIRST_CELL + y * WIDTH + x;
		u8& byte = mem.Bytes()[SAVED + 0x2d0 + bit / 8];
		byte = explored ? byte | 1 << (bit % 8) : byte & ~(1 << (bit % 8));
	}

	void PutPlace(GuestMemory& mem, u32 at, float x, float z)
	{
		mem.Put(at, x);
		mem.Put(at + 4, 12.5f);
		mem.Put(at + 8, z);
	}

	/// Two walk about on the second part of the third planet's map, which is six cells wide and four high. It has tiles but
	/// in its last column, and the upper two rows are explored.
	GuestMemory Walking()
	{
		GuestMemory mem;
		PutStep(mem, MINIMAP, 0x4602e8, "Draw Minimap");
		PutStep(mem, STATUS, 0x460368, "Draw Status");
		mem.Put<s16>(SAVED + 4, 2);
		mem.Put(SAVED + 0x24, PLACE);
		mem.Put(PLACE + 12, PLACE + 0x101);
		PutText(mem, PLACE + 0x101, "Rosa: Salgin");
		mem.Put<u32>(SAVED + 0x160, 1608);
		mem.Put<s16>(SAVED + 0x18e, 3);
		mem.Put<s16>(SAVED + 0x190, 0);
		mem.Put<s16>(SAVED + 0x192, -1);
		mem.Put<s16>(SAVED + 0x194, 3);

		PutCharacter(mem, 0, 0x472cc0, 5, 130, 132, 24, 25);
		PutCharacter(mem, 3, 0x4731d0, 99, 0, 117, 0, 26);
		mem.Put(KIND + 0x30, LEVELS);
		mem.Put<u32>(LEVELS + 8, 99);
		mem.Put(LEVELS + 12, ROWS);
		for (u32 level = 1; level <= 99; level++)
			mem.Put<u32>(ROWS + (level - 1) * 16, level | (level < 99 ? level * 7 : 0) << 10 | 0x40000000);

		mem.Put(0x4bb460, PLANET);
		mem.Put(PLANET + 0x134, PARTS);
		mem.Put(PLANET + 0x170, PART);
		mem.Put<u16>(PLANET + 0x13c, 3);
		mem.Put<u16>(PLANET + 0x142, 2);
		mem.Put(PLANET + 0x120, DOORS);
		mem.Put<u32>(FIRST_BITS + 8, 1000);
		mem.Put(PART, CELLS);
		mem.Put(PART + 4, 25.0f);
		mem.Put(PART + 8, -800.0f);
		mem.Put(PART + 12, 400.0f);
		mem.Put(PART + 0x18, WIDTH);
		mem.Put(PART + 0x1c, HEIGHT);
		mem.Put<u32>(PART + 0x28, 16);
		mem.Put<u32>(PART + 0x30, 24);
		for (u32 i = 0; i < WIDTH * HEIGHT; i++)
		{
			mem.Put<u8>(CELLS + i * 3, i % WIDTH == 5 ? 255 : i % 2);
			mem.Put<u8>(CELLS + i * 3 + 1, i * 9);
			mem.Put<u8>(CELLS + i * 3 + 2, i % 4);
		}
		for (u32 x = 0; x < WIDTH; x++)
		{
			PutExplored(mem, x, 0);
			PutExplored(mem, x, 1);
		}

		// In the fifth cell of the second row, looking to the north-east.
		PutPlace(mem, SAVED + 0xa0, -800 + 4.5f * 400, 400 + 1.25f * 400);
		mem.Put(SAVED + 0xd0, 2.3561945f);
		return mem;
	}

	/// The mark's kind and place out of its value.
	struct Marked
	{
		u32 mark;
		s32 east, north;
		bool operator==(const Marked&) const = default;
	};
	Marked MarkAt(const Frame& f, u32 i)
	{
		const s32 value = f[Points + ROGUE_MARKS + i];
		return {u32(value) >> 28, s32(u32(value) << 4) >> 18, s32(u32(value) << 18) >> 18};
	}
	constexpr Marked At(RogueMark mark, s32 east, s32 north) { return {static_cast<u32>(mark), east, north}; }

	void PutTransporter(GuestMemory& mem, u32 i, s32 number, float x, float z)
	{
		const u32 at = TRANSPORTERS + i * 0x44;
		mem.Put(at, number);
		mem.Put<u32>(at + 12, 40 + i);
		PutPlace(mem, at + 0x20, x, z);
		mem.Put<u8>(at + 0x40, 1);
		mem.Put(0x5bcaa8 + 0x8c, TRANSPORTERS);
		mem.Put<s16>(0x5bcaa8 + 0x7c, i + 1);
	}

	/// A goal of the open task 1001, beyond the map's edge.
	void PutGoal(GuestMemory& mem)
	{
		mem.Put(0x5beb74, TASKS + 0x800);
		mem.Put(TASKS + 0x800 + 0x1c, TASKS);
		mem.Put<s16>(TASKS + 0x7c, 2);
		mem.Put(TASKS + 0x8c, TASK_ROWS);
		mem.Put<s16>(TASK_ROWS, 1000);
		mem.Put<s16>(TASK_ROWS + 16, 1001);
		mem.Put<s16>(TASK_ROWS + 16 + 10, 2);
		mem.Put(TASK_ROWS + 16 + 12, GOALS);
		mem.Put<s16>(GOALS, 3);
		PutPlace(mem, GOALS + 4, 0, 1000);
		mem.Put<s16>(GOALS + 16, 2);
		PutPlace(mem, GOALS + 20, 4400, 1200);
		mem.Put<s16>(0x5beeb8, 1);
		mem.Put<s32>(0x5beebc, 1001);
	}

	/// The console's usual file for a picture of 16 colours, and the object that leads to its two halves.
	void PutTexture(GuestMemory& mem, u32 object, u32 file, u16 size, u32 seed)
	{
		PutText(mem, file, "TIM2\x04");
		mem.Put<u8>(file + 0x10 + 0x13, 4);
		mem.Put(file + 0x10 + 0x14, size);
		mem.Put(file + 0x10 + 0x16, size);
		const u32 pixels = file + 0x40, palette = pixels + size * size / 2;
		mem.Put(object + 0x50, pixels);
		mem.Put(object + 0x60, palette);
		for (u32 i = 0; i < size * size / 2u; i++)
			mem.Put<u8>(pixels + i, i * 7 + i / size + seed);
		for (u32 i = 0; i < 16; i++)
			mem.Put<u32>(palette + i * 4, (i < 4 ? 0 : 0x80000000) | (i * 15) | (seed * 100) << 8 | (255 - i) << 16);
	}

	Collector Pictures(const GuestMemory& mem)
	{
		std::vector<Snapshot> shots = TexturesInMemory(GAME, AllParts(GAME));
		CaptureMain(shots, GuestMemory(mem).Bytes());
		Collector out;
		PublishTextures(shots, out.Sink());
		return out;
	}

	GuestMemory WithSheets()
	{
		GuestMemory mem = Walking();
		for (u32 i = 0; i < 2; i++)
		{
			mem.Put(PLANET + 0x84 + i * 4, SHEETS + 0xf000 + i * 0x100);
			PutTexture(mem, SHEETS + 0xf000 + i * 0x100, SHEETS + 0x10000 + i * 0x9000, 256, i);
		}
		return mem;
	}
} // namespace

TEST(GamePanels, RogueGalaxyReadsTheParty)
{
	const Frame f = Walking().Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Money], 1608);
	EXPECT_EQ(f[Selected], 4);
	EXPECT_EQ(f[InFight], 0);
	const std::vector<s32> party(f.begin() + Points, f.begin() + Points + ROGUE_NAME);
	EXPECT_EQ(party, (std::vector<s32>{
						 1, 5, 130, 132, 24, 25, 20, 35, 1000, //
						 4, 99, 0, 117, 0, 26, 23, 0, 1000, // down, and at the last level
						 0, 0, 0, 0, 0, 0, 0, 0, 0,
					 }))
		<< "an empty place leaves no gap";
	std::string name(ROGUE_NAME_SIZE * 4, '\0');
	std::memcpy(name.data(), &f[Points + ROGUE_NAME], name.size());
	EXPECT_STREQ(name.c_str(), "Rosa: Salgin");
}

TEST(GamePanels, RogueGalaxyShowsTheActionGaugeInAFight)
{
	GuestMemory mem = Walking();
	mem.Put<u8>(0x4821b8, 1);
	mem.Put(Character(0) + 0x1c4, 607.9f);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[InFight], 1);
	EXPECT_EQ(f[FIRST + ROGUE_ACTION], 607);
}

TEST(GamePanels, RogueGalaxyIsThereOnlyWhileTheGameShowsItsOwn)
{
	const GuestMemory mem = Walking();
	ExpectInvalid(GuestMemory(), GAME, "nothing loaded");
	ExpectRejected<u16>(mem, GAME, MINIMAP + 12, 10, "a film or a menu: no map");
	ExpectRejected<u16>(mem, GAME, STATUS + 12, 2, "no party");
	ExpectRejected<u32>(mem, GAME, MINIMAP, 0, "the steps are not there yet");
	ExpectRejected<u32>(mem, GAME, STATUS, 0x4602e8, "another step");
	ExpectRejected<u8>(mem, GAME, 0x460368 + 11, 'z', "a name that goes on");

	// The menu of a fight stops the logic of the display, and the display stays.
	GuestMemory menu = mem;
	PutStep(menu, 0x4d8310, 0x4603e8, "Step Minimap");
	PutStep(menu, 0x4d8370, 0x460468, "Step Status");
	menu.Put<u16>(0x4d8370 + 12, 10);
	EXPECT_EQ(menu.Read(GAME)[Valid], 1);
}

TEST(GamePanels, RogueGalaxyRefusesAPartyThatCannotBe)
{
	const GuestMemory mem = Walking();
	const u32 jaster = Character(0), steve = Character(3);
	GuestMemory nobody = mem;
	nobody.Put<s16>(SAVED + 0x190, -1);
	nobody.Put<s16>(SAVED + 0x194, -1);
	ExpectInvalid(nobody, GAME, "nobody");
	ExpectRejected<s16>(mem, GAME, SAVED + 0x194, 9, "a character that does not exist");
	ExpectRejected<s16>(mem, GAME, SAVED + 0x194, -2, "neither somebody nor nobody");
	ExpectRejected<s16>(mem, GAME, SAVED + 0x194, 1, "a character that was not set up");
	ExpectRejected<u32>(mem, GAME, jaster, 0x472cc4, "something that is not a character");
	ExpectRejected<u16>(mem, GAME, jaster + 0x10, 0, "level 0");
	ExpectRejected<u16>(mem, GAME, jaster + 0x10, 100, "level 100");
	ExpectRejected<s32>(mem, GAME, jaster + 0x14, 133, "more health than there can be");
	ExpectRejected<s32>(mem, GAME, steve + 0x14, -1, "less than none");
	ExpectRejected<s32>(mem, GAME, steve + 0x20, 0, "no health possible");
	ExpectRejected<s32>(mem, GAME, steve + 0x20, 100000, "too much");
	ExpectRejected<s32>(mem, GAME, jaster + 0x18, 26, "more points than there can be");
	ExpectRejected<s32>(mem, GAME, jaster + 0x18, -1, "less than none");
	ExpectRejected<s16>(mem, GAME, steve + 0x26, -1, "a limit below none");
	ExpectRejected<float>(mem, GAME, jaster + 0x1c4, 1000.5f, "more action than there can be");
	ExpectRejected<float>(mem, GAME, jaster + 0x1c4, -1, "less than none");
	ExpectRejected<float>(mem, GAME, jaster + 0x1c4, NOT_A_NUMBER, "no number");
	ExpectRejected<s32>(mem, GAME, jaster + 0x4b8, -1, "less experience than none");
}

TEST(GamePanels, RogueGalaxyLeavesOutWhatItCannotRead)
{
	const auto needed = [](u32 addr, u32 value) {
		GuestMemory mem = Walking();
		mem.Put(addr, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		return f[FIRST + ROGUE_NEEDED];
	};
	EXPECT_EQ(needed(Character(0) + 0x230, 0), 0);
	EXPECT_EQ(needed(KIND + 0x30, 0), 0);
	EXPECT_EQ(needed(LEVELS + 8, 5), 35) << "the last of a shorter table";
	EXPECT_EQ(needed(LEVELS + 8, 4), 0) << "beyond its end";
	EXPECT_EQ(needed(LEVELS + 12, 0x02000000), 0);
	EXPECT_EQ(needed(ROWS + 4 * 16, 6 | 42 << 10), 0) << "another level's row";

	const auto name = [](u32 addr, u32 value) {
		GuestMemory mem = Walking();
		mem.Put(addr, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		return f[Points + ROGUE_NAME];
	};
	EXPECT_EQ(name(SAVED + 0x24, 0), 0) << "no place";
	EXPECT_EQ(name(PLACE + 12, 0x01fffff0), 0) << "too near the end of memory";
	EXPECT_EQ(name(PLACE + 0x105, 0x80808080), 0) << "not a text";

	GuestMemory mem = Walking();
	PutText(mem, PLACE + 0x101, std::string(60, 'x'));
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Points + ROGUE_NAME + ROGUE_NAME_SIZE - 1], 0x78787878);
	EXPECT_EQ(f[Points + ROGUE_MARKS], 0);
}

TEST(GamePanels, RogueGalaxyKnowsThePlaceOnTheMap)
{
	GuestMemory mem = Walking();
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Scene], 2 * 32 + 1 + 1);
	EXPECT_EQ(f[East], 75) << "a cell and a half from the middle";
	EXPECT_EQ(f[North], 38) << "three quarters of a cell";
	EXPECT_EQ(f[Facing], 45);
	EXPECT_EQ(f[Unexplored], 10) << "two rows without their last column";

	const auto facing = [&](float angle) {
		mem.Put(SAVED + 0xd0, angle);
		return (mem.Read(GAME)[Facing] % 360 + 360) % 360;
	};
	EXPECT_EQ(facing(0), 180);
	EXPECT_EQ(facing(1.5707963f), 90);
	EXPECT_EQ(facing(-1.5707963f), 270);
	EXPECT_EQ(facing(NOT_A_NUMBER), 0);
	EXPECT_EQ(facing(1e9f), 0) << "not an angle";

	// Another part has explored cells of its own.
	std::copy_n(&mem.Bytes()[PART], 0x78, &mem.Bytes()[PARTS]);
	mem.Put<u32>(PARTS + 0x30, 0);
	mem.Put(PLANET + 0x170, PARTS);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Scene], 2 * 32 + 1);
	EXPECT_EQ(f[Unexplored], 20);
}

TEST(GamePanels, RogueGalaxyGoesOnWithoutAMap)
{
	const auto expect_none = [](u32 addr, auto value, const char* what) {
		GuestMemory mem = Walking();
		mem.Put(addr, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1) << what;
		EXPECT_EQ(f[FIRST + ROGUE_HEALTH], 130) << what;
		EXPECT_EQ(f[Scene], 0) << what;
		EXPECT_EQ(f[Unexplored], -1) << what;
		EXPECT_EQ(f[Nearby], 0) << what;
	};
	expect_none(0x4bb460, 0u, "none");
	expect_none(PLANET + 0x134, 0u, "no parts");
	expect_none(PLANET + 0x170, PARTS - 0x78, "before the first");
	expect_none(PLANET + 0x142, u16(9), "a planet that does not exist");
	expect_none(PART, 0x01ffff00u, "cells beyond the end of memory");
	expect_none(PART + 0x18, 0u, "no width");
	expect_none(PART + 0x18, 161u, "too wide");
	expect_none(PART + 0x1c, 161u, "too high");
	expect_none(PART + 0x28, 8u, "other tiles");
	expect_none(PART + 4, 0.0f, "cells without a size");
	expect_none(PART + 4, NOT_A_NUMBER, "no size");
	expect_none(PART + 8, NOT_A_NUMBER, "no corner");
	expect_none(FIRST_BITS + 8, 0x01000000u, "bits beyond the saved game");
	expect_none(SAVED + 0xa0, 1e9f, "far off it");
	expect_none(SAVED + 0xa8, NOT_A_NUMBER, "nowhere");

	// What looks like a part, but is not one of the planet's.
	for (const u32 part : {PART + 0x3c, PARTS + 3 * 0x78})
	{
		GuestMemory mem = Walking();
		std::copy_n(&Walking().Bytes()[PART], 0x78, &mem.Bytes()[part]);
		mem.Put(PLANET + 0x170, part);
		EXPECT_EQ(mem.Read(GAME)[Scene], 0) << part;
	}
}

TEST(GamePanels, RogueGalaxyMarksWhatTheGameMarks)
{
	GuestMemory mem = Walking();
	EXPECT_EQ(mem.Read(GAME)[Nearby], 0);
	PutGoal(mem);
	PutTransporter(mem, 0, 201, -600, 600); // in the first cell
	PutTransporter(mem, 1, 202, -200, 1000); // in the second of the second row, and used
	PutTransporter(mem, 2, 203, -600, 1800); // where it is not explored
	PutTransporter(mem, 3, 301, -600, 600); // on another planet
	PutTransporter(mem, 4, 204, -600, 600); // not for the map
	mem.Put<u8>(TRANSPORTERS + 4 * 0x44 + 0x40, 2);
	mem.Put<u8>(0x5bee98 + 41 / 8, 1 << 41 % 8);
	mem.Put<u32>(DOORS - 12, 3);
	PutPlace(mem, DOORS, 200, 600);
	mem.Put(DOORS + 12, PART);
	PutPlace(mem, DOORS + 16, 200, 600);
	mem.Put(DOORS + 16 + 12, PARTS); // on another part
	PutPlace(mem, DOORS + 32, -600, 1800);
	mem.Put(DOORS + 32 + 12, PART); // not explored

	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Nearby], 4);
	EXPECT_EQ(MarkAt(f, 0), At(RogueMark::Goal, 500, 0)) << "shown although it is off this map";
	EXPECT_EQ(MarkAt(f, 1), At(RogueMark::NewTransporter, -125, 75));
	EXPECT_EQ(MarkAt(f, 2), At(RogueMark::Transporter, -75, 25));
	EXPECT_EQ(MarkAt(f, 3), At(RogueMark::Door, -25, 75));

	// More than there is room for: the rest is left out.
	for (u32 i = 0; i < 40; i++)
		PutTransporter(mem, i, 201, -600, 600);
	EXPECT_EQ(mem.Read(GAME)[Nearby], static_cast<s32>(POINT_COUNT - ROGUE_MARKS));

	// Lists that lead nowhere.
	mem.Put<u32>(0x5beb74, 0);
	mem.Put<u32>(0x5bcaa8 + 0x8c, 0);
	mem.Put<u32>(PLANET + 0x120, 0);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 0);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
}

TEST(GamePanelArt, RogueGalaxyDrawsTheExploredPartOfTheMap)
{
	// The page asks for this part again while the player explores.
	EXPECT_STREQ(TexturesInMemory(GAME, DISC_PART << 1).at(0).texture.name, "map");

	const GuestMemory mem = WithSheets();
	const Collector out = Pictures(mem);
	ASSERT_EQ(out.pictures.size(), 1u);
	const Picture& map = out.pictures[0];
	EXPECT_EQ(map.name, "map");
	ASSERT_EQ(map.width, 6 * 8);
	ASSERT_EQ(map.height, 4 * 8);

	// The same from the tiles themselves, turned the slow way. The game puts a tile's upper right corner at the upper left of
	// its cell for one turn.
	const auto pixel = [&](u32 cell, u32 x, u32 y) {
		for (u32 turn = 0; turn < cell % 4; turn++)
		{
			const u32 before = y;
			y = x;
			x = 15 - before;
		}
		const u32 tile = cell * 9 & 255, sheet = SHEETS + 0x10000 + cell % 2 * 0x9000 + 0x40;
		const u32 at = (tile / 16 * 16 + y) * 256 + tile % 16 * 16 + x;
		const u8 index = GuestMemory(mem).Bytes()[sheet + at / 2] >> (at % 2 * 4) & 15;
		return index;
	};
	for (u32 cell : {0u, 1u, 2u, 3u, 9u})
	{
		for (const auto& [x, y] : {std::pair{0u, 0u}, {7u, 0u}, {2u, 5u}})
		{
			SCOPED_TRACE(cell * 100 + x * 10 + y);
			u32 sum = 0, seen = 0;
			for (u32 k = 0; k < 4; k++)
			{
				const u32 index = pixel(cell, x * 2 + k % 2, y * 2 + k / 2);
				if (index < 4)
					continue; // clear
				sum += index * 15;
				seen++;
			}
			const u32 colour = map.pixels[(cell / 6 * 8 + y) * 48 + cell % 6 * 8 + x];
			ASSERT_EQ(colour >> 24, std::min(255u, seen * 64));
			if (seen)
			{
				EXPECT_EQ(colour >> 16 & 255, sum / seen);
				EXPECT_EQ(colour >> 8 & 255, cell % 2 * 100);
			}
		}
	}
	for (u32 y = 0; y < 32; y++)
	{
		for (u32 x = 0; x < 48; x++)
		{
			if (y >= 16 || x >= 40)
				ASSERT_EQ(map.pixels[y * 48 + x], 0u) << x << "," << y << " is not explored or has no tile";
		}
	}
}

TEST(GamePanelArt, RogueGalaxyHasAnEmptyMapBeforeAnythingIsExplored)
{
	GuestMemory mem = WithSheets();
	for (u32 x = 0; x < WIDTH; x++)
	{
		PutExplored(mem, x, 0, false);
		PutExplored(mem, x, 1, false);
	}
	const Collector out = Pictures(mem);
	ASSERT_EQ(out.pictures.size(), 1u);
	EXPECT_EQ(out.pictures[0].pixels, std::vector<u32>(48 * 32));
}

TEST(GamePanelArt, RogueGalaxyLeavesOutAMapThatDoesNotHoldTogether)
{
	const auto pictures = [](u32 addr, auto value) {
		GuestMemory mem = WithSheets();
		mem.Put(addr, value);
		return Pictures(mem).pictures.size();
	};
	constexpr u32 file = SHEETS + 0x10000;
	EXPECT_EQ(pictures(0x4bb460, 0u), 0u);
	EXPECT_EQ(pictures(PART + 4, NOT_A_NUMBER), 0u) << "cells without a size";
	EXPECT_EQ(pictures(CELLS + 3, u8(200)), 0u) << "a sheet that cannot be";
	EXPECT_EQ(pictures(PLANET + 0x88, 0u), 0u) << "a sheet that is missing";
	EXPECT_EQ(pictures(SHEETS + 0xf050, 0u), 0u);
	EXPECT_EQ(pictures(SHEETS + 0xf060, 0u), 0u);
	EXPECT_EQ(pictures(file, u8('X')), 0u);
	EXPECT_EQ(pictures(file + 0x23, u8(5)), 0u) << "256 colours";
	EXPECT_EQ(pictures(file + 0x24, u16(128)), 0u);
	EXPECT_EQ(pictures(file + 0x26, u16(128)), 0u);

	GuestMemory end = WithSheets();
	std::copy_n(&end.Bytes()[file], 0x40, &end.Bytes()[0x01ff8000]);
	end.Put<u32>(SHEETS + 0xf050, 0x01ff8040);
	EXPECT_EQ(Pictures(end).pictures.size(), 0u) << "pixels beyond the end of memory";
}

TEST(GamePanelArt, RogueGalaxyFindsTheMarksOfTheMap)
{
	GuestMemory mem = Walking();
	mem.Put<u32>(CELLS, 255); // no sheets, no map
	mem.Put(PLANET + 0xc4, SYMBOLS);
	PutTexture(mem, SYMBOLS, SYMBOLS + 0x100, 64, 0);
	const Collector out = Pictures(mem);
	ASSERT_EQ(out.pictures.size(), 1u);
	EXPECT_EQ(out.pictures[0].name, "symbols");
	EXPECT_EQ(out.pictures[0].width, 64);
	EXPECT_EQ(out.pictures[0].height, 64);
	mem.Put<u16>(SYMBOLS + 0x100 + 0x24, 32);
	EXPECT_TRUE(Pictures(mem).pictures.empty());
}

namespace
{
	constexpr u32 MAP_HEIGHT = PLANET + 0x10e, COMPASS = 0x4d8820, STEP_COMPASS = 0x4d8350, FIGHT = 0x527020;
	constexpr std::pair<u32, float> BOXES[] = {{0x6a833c, 376}, {0x6a83d0, 367}, {0x6a8464, 367}, {0x6a84f8, 367}, {0x6a858c, 380},
		{0x6a8998, 380}, {0x6a8da4, 380}};
	constexpr u32 ALL = ~Bit(Item::Other), MAP_AND_COMPASS = Bit(Item::Map) | Bit(Item::Compass);

	/// A fight on an area with a map.
	GuestMemory Fighting(u32 without = 0)
	{
		GuestMemory mem = Walking();
		mem.Put<u16>(MAP_HEIGHT, without & Bit(Item::Map) ? 2000 : 302);
		PutStep(mem, COMPASS, 0x460400, "Draw Compass");
		PutStep(mem, STEP_COMPASS, 0x460480, "Step Compass");
		if (without & Bit(Item::Compass))
			mem.Put<u16>(COMPASS + 12, 0);
		mem.Put<u32>(FIGHT, 0x01f50a00);
		const u32 kinds[] = {0x10002, 0x10003, 0x10004, 0x10005, 6, 13, 20};
		for (u32 i = 0; i < std::size(BOXES); i++)
		{
			const auto& [part, height] = BOXES[i];
			mem.Put(part, kinds[i]);
			mem.Put(part + 0x14, 135.0f);
			mem.Put(part + 0x18, without & Bit(Item::Party) ? 2000.0f : height);
			mem.Put(part + 0x64, without & Bit(Item::Party) ? 2000.0f : height);
		}
		return mem;
	}

	template <typename T>
	T Value(const GuestMemory& mem, u32 address)
	{
		T value;
		std::memcpy(&value, &mem.Bytes()[address], sizeof(value));
		return value;
	}
} // namespace

TEST(GamePanels, RogueGalaxysDisplayLeavesTheScreen)
{
	ExpectTheReaderDoesNotNotice(GAME, Fighting().Bytes());
	GuestMemory mem = Fighting();
	OwnDisplay display;
	for (const u32 items : {Bit(Item::Map), Bit(Item::Compass), Bit(Item::Party), MAP_AND_COMPASS, ALL})
	{
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), items, false));
		EXPECT_EQ(mem.Bytes(), Fighting(items).Bytes()) << items;
	}
	// Each says by itself that it was hidden here.
	EXPECT_TRUE(OwnDisplay().Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), Fighting().Bytes());
	EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), 0, false));
}

TEST(GamePanels, RogueGalaxysLargeMapIsLeftAlone)
{
	GuestMemory mem = Fighting();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ALL, false));
	mem.Put<u16>(MAP_HEIGHT, 16);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ALL, false));
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ALL & ~Bit(Item::Map), false));
	mem.Put<u16>(MAP_HEIGHT, 302);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ALL, false));
	EXPECT_EQ(mem.Bytes(), Fighting(ALL).Bytes());
}

TEST(GamePanels, RogueGalaxysCompassComesBackInAMenuToo)
{
	// The game moves the flags of both steps up when the menu opens, and the lowest bit is off meanwhile.
	GuestMemory mem = Fighting();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ALL, false));
	mem.Put<u16>(STEP_COMPASS + 12, 10);
	mem.Put<u16>(MINIMAP + 12, 10);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ALL, false));
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(Value<u16>(mem, COMPASS + 12), 10);

	// When the menu closes, the game turns the step on. The compass goes again.
	mem = Fighting(ALL);
	mem.Put<u16>(COMPASS + 12, 1);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ALL, false));
	EXPECT_EQ(mem.Bytes(), Fighting(ALL).Bytes());

	// A compass that the game has turned off now and for later is not the panel's.
	mem = Fighting();
	mem.Put<u16>(COMPASS + 12, 0);
	mem.Put<u16>(STEP_COMPASS + 12, 0);
	EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), 0, false));
}

TEST(GamePanels, RogueGalaxysMapAndCompassStayWhereThePanelHasNoMap)
{
	GuestMemory mem = Fighting();
	mem.Put<u32>(PART + 0x18, 0);
	const std::vector<u8> before = mem.Bytes();
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), MAP_AND_COMPASS, false));

	// They come back when the map goes.
	mem = Fighting(MAP_AND_COMPASS);
	mem.Put<u32>(PART + 0x18, 0);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), MAP_AND_COMPASS, false));
	EXPECT_EQ(mem.Bytes(), before);
}

TEST(GamePanels, RogueGalaxysDisplayIsLeftAloneWhenItLooksDifferent)
{
	const auto expect_kept = [](u32 address, auto value, u32 items) {
		GuestMemory mem = Fighting(), expected = Fighting(ALL & ~items);
		mem.Put(address, value);
		expected.Put(address, value);
		OwnDisplay().Update(GAME, mem.Bytes(), ALL, false);
		EXPECT_EQ(mem.Bytes(), expected.Bytes()) << std::hex << address << " " << value;
	};
	expect_kept(MAP_HEIGHT, u16(303), Bit(Item::Map));
	expect_kept(COMPASS, STATUS, Bit(Item::Compass));
	expect_kept(STEP_COMPASS, STATUS, Bit(Item::Compass));
	expect_kept(FIGHT, 0u, Bit(Item::Party));
	for (const auto& [part, height] : BOXES)
	{
		expect_kept(part, 0x20002u, Bit(Item::Party));
		expect_kept(part + 0x18, 0x43000000u, Bit(Item::Party));
		expect_kept(part + 0x64, 0x43000000u, Bit(Item::Party));
	}
}

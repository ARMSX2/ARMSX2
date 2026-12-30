// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The panel of WipEout Fusion.

#include "panels/WipeoutFusion/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <cmath>
#include <functional>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::WipeoutFusion;
	constexpr u32 SHIPS = 0x2dbd20, SHIP_SIZE = 0xe90, STATE = 0xda4;
	constexpr u32 RACE = 0x3624c8, EVENT = 0x3a4f58, SCREENS = 0x284a94, VIEW_LIST = 0x285478;
	constexpr u32 VIEW = 0x700000, COURSE = 0x710000, SECTIONS = 0x720000, POINTS = 0x730000, FACES = 0x740000, PADS = 0x750000;
	constexpr u32 CAMERA = VIEW + 0x1c0;
	constexpr u32 EVENTS = 0x399a68, EVENT_SIZE = 0xe0;

	constexpr u32 Ship(u32 i) { return SHIPS + i * SHIP_SIZE; }

	void PutPoint(GuestMemory& mem, u32 i, float x, float y, float z)
	{
		mem.Put(POINTS + i * 16, x);
		mem.Put(POINTS + i * 16 + 4, y);
		mem.Put(POINTS + i * 16 + 8, z);
	}

	void PutFace(GuestMemory& mem, u32 i, std::array<u16, 3> corners, u16 surface)
	{
		for (u32 k = 0; k < 3; k++)
			mem.Put(FACES + i * 32 + k * 2, corners[k]);
		mem.Put(FACES + i * 32 + 6, surface);
	}

	void PutRectangle(GuestMemory& mem, u32 i, float west, float east, float south, float north, float height, u16 surface)
	{
		const u16 first = u16(i * 4);
		PutPoint(mem, first, west, height, south);
		PutPoint(mem, first + 1, east, height, south);
		PutPoint(mem, first + 2, east, height, north);
		PutPoint(mem, first + 3, west, height, north);
		PutFace(mem, i * 2, {first, u16(first + 1), u16(first + 2)}, surface);
		PutFace(mem, i * 2 + 1, {first, u16(first + 2), u16(first + 3)}, surface);
	}

	/// The second of four ships, 9.7 s into the third lap of five, in the third course of the second place.
	GuestMemory Racing(WipeoutEvent event = WipeoutEvent::League)
	{
		GuestMemory mem;
		mem.Put(VIEW_LIST, VIEW);
		mem.Put(VIEW + 0x1dc, SHIPS);
		mem.Put<u8>(CAMERA, 3);
		mem.Put<u32>(0x2848a8, 1);
		mem.Put(EVENT, static_cast<u32>(event));
		mem.Put<u8>(RACE, 1);
		mem.Put<u8>(RACE + 1, 2);
		mem.Put<u8>(RACE + 5, 4);
		mem.Put<u8>(RACE + 6, 5);
		mem.Put<u32>(0x282f40, 2);
		mem.Put<u32>(0x28349c, 200000);
		for (u32 i = 0; i < 4; i++)
		{
			mem.Put(Ship(i) + 0xd80, Ship(i) + 0x40);
			mem.Put(Ship(i) + 0x30, 100.0f + i);
			mem.Put(Ship(i) + 0x38, -200.0f - i);
			mem.Put<u32>(Ship(i) + 0xda0, i << 2);
			mem.Put<u32>(Ship(i) + STATE, i ? 0x402 : 0x403);
			mem.Put<u32>(Ship(i) + 0xde8, i + 1);
		}
		mem.Put<u32>(SHIPS + 0xda0, 5 << 3 | 1 << 2 | 3);
		mem.Put(SHIPS + 0x20, 1.0f); // it flies east
		mem.Put(SHIPS + 0x40 + 0x294, 812.9f);
		mem.Put(SHIPS + 0x770, 1000.0f);
		mem.Put(SHIPS + 0x3ec, 40.7f);
		mem.Put(SHIPS + 0x81c, 51.0f);
		mem.Put<u32>(SHIPS + 0xce4, 5);
		mem.Put<u32>(SHIPS + 0xdf8, 3);
		mem.Put<u8>(SHIPS + 0xda8, 3);
		mem.Put<u32>(SHIPS + 0xdb0, 190000);
		mem.Put<u32>(SHIPS + 0xdc0, 300);
		mem.Put<u32>(SHIPS + 0xdb4, 40510);
		mem.Put<u32>(SHIPS + 0xdb8, 39870);
		mem.Put<u32>(SHIPS + 0xdc8, 39870);
		mem.Put<u32>(SHIPS + 0xdcc, 40510);
		mem.Put<u32>(SHIPS + 0xdd0, 55555); // from the race before

		// A course of 2000 by 1000 with a bridge over it.
		mem.Put(0x282e70, COURSE);
		mem.Put<u32>(COURSE, 1);
		mem.Put(COURSE + 0xc, SECTIONS);
		mem.Put<u32>(COURSE + 0x10, 3);
		mem.Put<u32>(COURSE + 0x28, 12);
		mem.Put(COURSE + 0x2c, POINTS);
		mem.Put<u32>(COURSE + 0x3c, 6);
		mem.Put(COURSE + 0x40, FACES);
		constexpr u32 surfaces = 0x35474c;
		mem.Put<u8>(surfaces + 16, 7); // the start line
		mem.Put<u8>(surfaces + 32, 10); // not to be seen
		PutRectangle(mem, 0, 500, 700, 0, 1000, 100, 1);
		PutRectangle(mem, 1, 0, 2000, 0, 1000, 0, 0);
		PutRectangle(mem, 2, 5000, 9000, 0, 1000, 500, 2);
		// Two pads that make the ship faster, one of them under the bridge, and one with a weapon.
		const float pads[][2] = {{1500, 500}, {600, 500}, {250, 500}};
		mem.Put<u32>(SECTIONS + 0xf8, 2);
		mem.Put(SECTIONS + 0x128, PADS);
		mem.Put<u32>(SECTIONS + 0xfc, 1);
		mem.Put(SECTIONS + 0x12c, PADS + 8);
		for (u32 i = 0; i < 3; i++)
		{
			const u32 pad = PADS + 0x100 * (i + 1);
			mem.Put(PADS + i * 4, pad);
			mem.Put(pad + 0x30, pads[i][0]);
			mem.Put(pad + 0x38, pads[i][1]);
			mem.Put(pad + 0x28, 1.0f);
		}
		return mem;
	}

	/// The gauges, the icons, the fonts and the texts that the display is made of.
	constexpr u32 DISC = 0x762000, SPEED_SHAPE = DISC - 0x2000, SHIELD_SHAPE = DISC - 0x1000, ICONS = 0x770000, FONTS = 0x780000;
	constexpr u32 LETTERS = 0x790000, TEXTS = 0x7a0000;
	constexpr u8 PIECES[] = {3, 4, 3, 4, 5, 1, 2, 7, 3, 5, 5, 8, 1, 2, 3, 3, 6, 2, 6, 3, 0, 5, 3, 3, 4, 4, 1, 0};
	constexpr u16 WEAPON_NAMES[] = {575, 576, 567, 572, 566, 573, 574, 578, 579, 582, 584, 583, 585, 569, 570, 580, 568, 581, 571, 565, 1119,
		588, 587, 590, 589, 577, 586};

	void PutShape(GuestMemory& mem, u32 at, u32 size, u32 count, u32 kind)
	{
		mem.Put(at, size);
		mem.Put(at + 4, count);
		mem.Put(at + 0xc, kind);
		mem.Put(at + 0x10, at + 0x20);
		for (u32 i = 0; i < count; i++)
		{
			mem.Put(at + 0x20 + i * 16, float(i));
			mem.Put(at + 0x24 + i * 16, float(i) / 2);
		}
	}

	GuestMemory WithDisplay(WipeoutEvent event = WipeoutEvent::League)
	{
		GuestMemory mem = Racing(event);
		mem.Put<u32>(0x285258, 12);
		mem.Put<u32>(0x2852a0, 9);
		mem.Put<u32>(0x285278, 1);
		mem.Put(0x28527c, DISC);
		mem.Put(0x285280, SPEED_SHAPE);
		mem.Put(0x285268, SHIELD_SHAPE);
		PutShape(mem, SPEED_SHAPE, 0xff0, 202, 0);
		PutShape(mem, SHIELD_SHAPE, 0xff0, 202, 0);
		for (u32 i = 0, at = ICONS; i < std::size(PIECES); i++)
		{
			mem.Put<u32>(0x358cb8 + i * 8, PIECES[i]);
			mem.Put(0x358cbc + i * 8, PIECES[i] ? at : 0);
			for (u32 k = 0; k < PIECES[i]; k++, at += 0x80)
				PutShape(mem, at, 0x80, 5, k & 1);
		}
		for (u32 i = 0; i < std::size(WEAPON_NAMES); i++)
			mem.Put<u32>(0x248268 + i * 4, WEAPON_NAMES[i]);
		for (u32 i = 0; i < 5; i++)
		{
			mem.Put(0x282e4c + i * 4, FONTS + i * 0x1240);
			mem.Put<u16>(FONTS + i * 0x1240 + 0x300, 1);
		}
		mem.Put(0x285214, LETTERS);
		const std::pair<char, u8> signs[] = {{'0', 74}, {'1', 20}, {'2', 125}, {'3', 159}, {'4', 8}, {'5', 149}, {'6', 98}, {'7', 97},
			{'8', 142}, {'9', 48}, {':', 175}, {'.', 73}, {'-', 58}};
		for (const auto& [sign, place] : signs)
			mem.Put<u32>(LETTERS + sign * 4, place);
		mem.Put(0x29d050, TEXTS);
		const std::pair<u32, u32> texts[] = {{65, 5276}, {104, 5674}, {287, 7965}, {496, 11881}, {943, 19528}, {1087, 21976}, {1088, 21984},
			{1089, 21991}, {1090, 21999}, {1106, 22182}};
		for (const auto& [number, start] : texts)
			mem.Put(TEXTS + number * 4, start);
		const std::pair<u32, const char*> formats[] = {{0x282f48, "x"}, {0x282f70, "%s:"}, {0x282f78, "%s"}, {0x282f80, "00"}, {0x282f88, "%d %s"}};
		for (const auto& [at, format] : formats)
			std::strcpy(reinterpret_cast<char*>(&mem.Bytes()[at]), format);
		return mem;
	}

	constexpr u32 ALL_ITEMS = Bit(Item::Speed) | Bit(Item::Rank) | Bit(Item::Lap) | Bit(Item::Times) | Bit(Item::Health) | Bit(Item::Weapon);

	u32 Word(const GuestMemory& mem, u32 address)
	{
		u32 value;
		std::memcpy(&value, &mem.Bytes()[address], sizeof(value));
		return value;
	}

	std::vector<Picture> Pictures(const GuestMemory& mem)
	{
		std::vector<Snapshot> shots = TexturesInMemory(GAME, AllParts(GAME));
		CaptureMain(shots, mem.Bytes());
		Collector collector;
		PublishTextures(shots, collector.Sink());
		return collector.pictures;
	}

	const Picture* Find(const std::vector<Picture>& pictures, const char* name)
	{
		const auto found = std::find_if(pictures.begin(), pictures.end(), [&](const Picture& p) { return p.name == name; });
		return found == pictures.end() ? nullptr : &*found;
	}

	/// The numbers of a picture that is a list of them, with two pixels for each.
	std::vector<float> Numbers(const Picture& picture)
	{
		std::vector<float> numbers(picture.pixels.size() / 2);
		for (size_t i = 0; i < numbers.size(); i++)
		{
			const u32 bits = picture.pixels[2 * i] << 16 | (picture.pixels[2 * i + 1] & 0xffff);
			std::memcpy(&numbers[i], &bits, sizeof(bits));
		}
		return numbers;
	}
} // namespace

TEST(GamePanels, WipeoutFusionReadsTheShip)
{
	const Frame f = Racing().Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Speed], 812);
	EXPECT_EQ(f[DialEnd], 1086);
	EXPECT_EQ(f[Health], 40);
	EXPECT_EQ(f[Capacity], 51);
	EXPECT_EQ(f[Held], 6);
	EXPECT_EQ(f[Clip], 3);
	EXPECT_EQ(f[Facing], 90);
	EXPECT_EQ(f[East], 1000);
	EXPECT_EQ(f[North], -2000);
	EXPECT_EQ(f[Pilot], 11);
	EXPECT_EQ(f[Scene], 1 + 11 * 48 + 1 * 6 + 2);
	EXPECT_EQ(f[Halted], 0);
}

TEST(GamePanels, WipeoutFusionReadsTheRace)
{
	GuestMemory mem = Racing();
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Event], static_cast<s32>(WipeoutEvent::League));
	EXPECT_EQ(f[Shown], SHOWS_RANK | SHOWS_LAP | SHOWS_CLOCK | SHOWS_BEST);
	EXPECT_EQ(f[Rank], 2);
	EXPECT_EQ(f[Cars], 4);
	EXPECT_EQ(f[Lap], 3);
	EXPECT_EQ(f[Laps], 5);
	EXPECT_EQ(f[LapTime], 9700);
	EXPECT_EQ(f[LastLap], 40510);
	EXPECT_EQ(f[BestLap], 39870);
	EXPECT_EQ(f[Points + WIPEOUT_LAPS], 39870);
	EXPECT_EQ(f[Points + WIPEOUT_LAPS + 1], 40510);
	EXPECT_EQ(f[Points + WIPEOUT_LAPS + 2], NO_TIME) << "it flies this one";
	EXPECT_EQ(f[Aim], 0);

	mem.Put<u32>(0x2834b4, 1);
	mem.Put<u32>(SHIPS + 0xdc4, 195000);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Halted], 1);
	EXPECT_EQ(f[LapTime], 4700) << "the clock goes on in a break, but not the lap's";

	mem = Racing();
	mem.Put<u8>(SHIPS + 0xda8, 0);
	mem.Put<u32>(SHIPS + 0xdb4, 0);
	mem.Put<u32>(0x282f40, 0);
	mem.Put<u8>(RACE + 6, 0xff);
	f = mem.Read(GAME);
	EXPECT_EQ(f[LapTime], 0) << "before the start line";
	EXPECT_EQ(f[LastLap], NO_TIME);
	EXPECT_EQ(f[Rank], 1) << "from the ship, before the display has one";
	EXPECT_EQ(f[Laps], 0) << "no last lap";
	EXPECT_EQ(f[Shown] & SHOWS_LAP, 0);
}

TEST(GamePanels, WipeoutFusionHasTheShipsOnTheCourse)
{
	GuestMemory mem = Racing();
	Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Nearby], 4);
	for (s32 i = 0; i < 4; i++)
	{
		const s32* ship = &f[Points + i * WIPEOUT_SHIP_SIZE];
		EXPECT_EQ(ship[WIPEOUT_EAST], 1000 + 10 * i);
		EXPECT_EQ(ship[WIPEOUT_NORTH], -2000 - 10 * i);
		EXPECT_EQ(ship[WIPEOUT_WHO], (i + 1) | (i ? i : 11) << 8);
	}
	mem.Put<u32>(Ship(1) + 0xd80, 0);
	mem.Put(Ship(2) + 0x30, NOT_A_NUMBER);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Nearby], 2) << "one that is not there and one that is nowhere";
	EXPECT_EQ(f[Points + WIPEOUT_SHIP_SIZE], 1030);
}

TEST(GamePanels, WipeoutFusionLeavesOutTheWrecks)
{
	GuestMemory mem = Racing();
	const auto out = [&](u32 ship) { return (mem.Read(GAME)[Points + ship * WIPEOUT_SHIP_SIZE + WIPEOUT_WHO] & WIPEOUT_OUT) != 0; };
	// What a ship goes through once its shield is gone, and how many the game writes that there are.
	for (const u32 burning : {0x2402u, 0x3402u, 0x23402u})
	{
		mem.Put(Ship(2) + STATE, burning);
		EXPECT_TRUE(out(2)) << burning;
		EXPECT_EQ(mem.Read(GAME)[Cars], 4) << burning;
	}
	mem.Put<u32>(Ship(2) + STATE, 0x3500);
	EXPECT_TRUE(out(2));
	EXPECT_EQ(mem.Read(GAME)[Cars], 3);
	EXPECT_FALSE(out(1));
	mem.Put<u32>(Ship(1) + STATE, 0x200402);
	EXPECT_FALSE(out(1)) << "in the pit lane";
	mem.Put<u32>(Ship(1) + STATE, 0x422);
	EXPECT_EQ(mem.Read(GAME)[Cars], 2) << "one that the game does not count";
	mem.Put(EVENT, static_cast<u32>(WipeoutEvent::Challenge));
	EXPECT_EQ(mem.Read(GAME)[Cars], 3) << "but it does in a challenge";
}

TEST(GamePanels, WipeoutFusionReadsATimeTrial)
{
	GuestMemory mem = Racing(WipeoutEvent::TimeTrial);
	mem.Put<u8>(RACE + 5, 1);
	mem.Put<u8>(RACE + 6, 0xff);
	mem.Put<u32>(0x393b70 + 1 * 0x4b0 + 2 * 0xc8, 38000);
	mem.Put<u32>(0x388728, 0xffffffff);
	for (u32 i = 0; i < 3; i++)
		mem.Put(EVENTS + (1 * 6 + 2) * EVENT_SIZE + 0x4c + i * 4, 45 - i * 3);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Shown], SHOWS_CLOCK | SHOWS_BEST);
	EXPECT_EQ(f[LapRecord], 38000);
	EXPECT_EQ(f[BronzeTime], 45000);
	EXPECT_EQ(f[SilverTime], 42000);
	EXPECT_EQ(f[GoldTime], 39000);
	mem.Put<u32>(0x388728, 37500);
	EXPECT_EQ(mem.Read(GAME)[LapRecord], 37500) << "a new one, just now";
	mem.Put<u32>(0x388728, 38500);
	EXPECT_EQ(mem.Read(GAME)[LapRecord], 38000);
}

TEST(GamePanels, WipeoutFusionReadsTheZone)
{
	GuestMemory mem = Racing(WipeoutEvent::Zone);
	mem.Put<u8>(RACE + 5, 1);
	mem.Put<u32>(0x3a4f54, 7);
	mem.Put<u32>(0x3882f0, 20000);
	mem.Put<u32>(0x3a4f50, 100);
	mem.Put<u32>(0x282f38, 123456);
	mem.Put<u32>(0x388478, 2);
	mem.Put<u32>(0x388468 + 2 * 4, 4);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Level], 7);
	EXPECT_EQ(f[Score], 123456);
	EXPECT_EQ(f[Factor], 4);
	EXPECT_EQ(f[TimeLeft], 1840);
	EXPECT_EQ(f[Shown], SHOWS_LAP);
}

TEST(GamePanels, WipeoutFusionReadsWhatAChallengeTakes)
{
	constexpr u32 number = 120 + 37;
	const auto with = [](u32 kind, u32 gold, u32 silver, u32 bronze) {
		GuestMemory mem = Racing(WipeoutEvent::Challenge);
		mem.Put<u32>(0x3a4f50, 6);
		mem.Put<u32>(0x3a4f54, 1);
		mem.Put(EVENTS + number * EVENT_SIZE, kind);
		for (u32 i = 0; i < 3; i++)
			mem.Put(EVENTS + number * EVENT_SIZE + 0x4c + i * 4, 60 - 10 * i);
		const u32 won[] = {gold, silver, bronze};
		for (u32 i = 0; i < 3; i++)
			mem.Put<u64>(0x3a5890 + i * 8, u64(won[i]) << 37);
		mem.Put<u32>(RACE + 0xf8 + 11 * 4, 0b1011);
		mem.Put<u32>(0x284c04, 65432);
		return mem.Read(GAME);
	};
	const auto expect = [](const Frame& f, WipeoutAim aim, s32 medal, s32 count, s32 shown) {
		SCOPED_TRACE(static_cast<int>(aim));
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Aim], static_cast<s32>(aim));
		EXPECT_EQ(f[Medal], medal);
		EXPECT_EQ(f[AimCount], count);
		EXPECT_EQ(f[Shown], SHOWS_CLOCK | SHOWS_BEST | shown);
		EXPECT_EQ(f[Eliminated], 3);
	};
	expect(with(0, 0, 0, 0), WipeoutAim::Place, 0, 60, SHOWS_LAP | SHOWS_RANK);
	expect(with(1, 0, 0, 0), WipeoutAim::LapTime, 0, 60000, 0);
	expect(with(2, 0, 0, 0), WipeoutAim::Ships, 0, 60, SHOWS_LAP);
	expect(with(3, 0, 0, 0), WipeoutAim::Win, 2, 40, SHOWS_LAP | SHOWS_RANK);
	expect(with(4, 0, 0, 0), WipeoutAim::Laps, 0, 60, SHOWS_LAP | SHOWS_RANK);
	expect(with(5, 0, 0, 0), WipeoutAim::Time, 0, 60000, 0);
	EXPECT_EQ(with(5, 0, 0, 0)[LapTime], 65432) << "the time of all of it";
	expect(with(0, 0, 0, 1), WipeoutAim::Place, 1, 50, SHOWS_LAP | SHOWS_RANK);
	expect(with(0, 0, 1, 0), WipeoutAim::Place, 2, 40, SHOWS_LAP | SHOWS_RANK);
	expect(with(0, 1, 0, 1), WipeoutAim::Place, 2, 40, SHOWS_LAP | SHOWS_RANK);
	EXPECT_EQ(with(6, 0, 0, 0)[Aim], 0) << "no such kind";
	GuestMemory mem = Racing(WipeoutEvent::Challenge);
	for (const u32 other : {48u, 0x7fffffffu, 0xffffffffu})
	{
		mem.Put(0x3a4f54, other);
		EXPECT_EQ(mem.Read(GAME)[Aim], 0) << other;
		EXPECT_EQ(mem.Read(GAME)[Valid], 1) << other;
	}
}

TEST(GamePanels, WipeoutFusionRejects)
{
	const GuestMemory good = Racing();
	ASSERT_EQ(good.Read(GAME)[Valid], 1);
	const auto rejected = [&](u32 address, auto value, const char* what) { ExpectRejected(good, GAME, address, value, what); };
	rejected(SCREENS, 2u, "two players side by side");
	rejected(SCREENS, 3u, "one player above the other");
	rejected(VIEW_LIST, 0u, "no view");
	rejected(VIEW + 0x1dc, Ship(1), "the view of another ship");
	rejected(VIEW + 0x120, 1u, "the second view");
	rejected(VIEW + 0x1f0, 0x701000u, "one more view");
	rejected(CAMERA, u8(5), "the flight to the grid");
	rejected(CAMERA, u8(6), "the music player");
	rejected(CAMERA, u8(10), "the results");
	rejected(0x29ab28, 1u, "loading");
	rejected(0x29ab34, 1u, "a menu");
	rejected(0x2848a8, 0u, "a display that is switched off");
	rejected(0x282e70, 0u, "no course");
	rejected(COURSE + 0x3c, 40001u, "too many faces");
	rejected(COURSE + 0x28, 2u, "too few points");
	rejected(RACE, u8(8), "no such place");
	rejected(RACE + 1, u8(6), "no such course");
	rejected(RACE + 5, u8(0), "no ship");
	rejected(RACE + 5, u8(17), "more ships than there can be");
	rejected(SHIPS + 0x2d4, NOT_A_NUMBER, "a speed that is no number");
	rejected(SHIPS + 0x770, 0.0f, "a ship that cannot fly");
	rejected(SHIPS + 0x3ec, 5000.0f, "a shield that is no shield");
	rejected(SHIPS + 0x81c, 0.0f, "no shield at all");
	rejected(SHIPS + 0xd80, 0u, "no ship of the player's");
	rejected(SHIPS + 0x30, NOT_A_NUMBER, "a ship that is nowhere");
	rejected(SHIPS + 0x28, 3.0f, "a direction that is none");
	for (const u8 camera : {0, 1, 2, 3, 4, 7, 8, 9})
	{
		GuestMemory mem = good;
		mem.Put(CAMERA, camera);
		EXPECT_EQ(mem.Read(GAME)[Valid], 1) << int(camera);
	}
	GuestMemory mem = good;
	mem.Put<u32>(COURSE + 0x3c, 200);
	ASSERT_EQ(mem.Read(GAME)[Valid], 1);
	ExpectRejected(mem, GAME, COURSE + 0x40, u32(MEMORY_SIZE - 0x1010), "faces that end outside of the memory");
	mem = good;
	mem.Put<u32>(SHIPS + 0xce4, 28);
	EXPECT_EQ(mem.Read(GAME)[Held], 0) << "no weapon";
	mem.Put(SHIPS + 0x3ec, -3.0f);
	EXPECT_EQ(mem.Read(GAME)[Health], 0);
}

TEST(GamePanels, WipeoutFusionsDisplayLeavesTheScreenAndComesBack)
{
	for (const WipeoutEvent event : {WipeoutEvent::Arcade, WipeoutEvent::TimeTrial, WipeoutEvent::Challenge, WipeoutEvent::League, WipeoutEvent::Zone})
	{
		SCOPED_TRACE(static_cast<int>(event));
		GuestMemory mem = WithDisplay(event);
		ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());
		const GuestMemory before = mem;
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ALL_ITEMS, false));
		EXPECT_EQ(Word(mem, 0x285258), 0x8000000cu) << "the panes";
		EXPECT_EQ(Word(mem, 0x2852a0), 0x80000009u) << "their edges";
		for (const u32 shape : {0x285280u, 0x285268u, 0x285278u})
			EXPECT_EQ(Word(mem, shape), 0u) << shape;
		for (u32 i = 0; i < std::size(PIECES); i++)
			EXPECT_EQ(Word(mem, 0x358cb8 + i * 8), 0u) << "the icon of weapon " << i;
		for (u32 i = 0; i < std::size(WEAPON_NAMES); i++)
			EXPECT_EQ(Word(mem, 0x248268 + i * 4), 374u) << "the name of weapon " << i;
		EXPECT_EQ(Word(mem, 0x282e4c), FONTS + 0x1740);
		for (u32 i = 1; i < 5; i++)
			EXPECT_EQ(Word(mem, 0x282e4c + i * 4), FONTS + i * 0x1240 + 0x500);
		for (const char sign : {'0', '1', '9', ':', '.', '-'})
			EXPECT_EQ(Word(mem, LETTERS + sign * 4), 0u) << sign;
		EXPECT_EQ(Word(mem, TEXTS + 104 * 4), 5678u);
		EXPECT_EQ(Word(mem, TEXTS + 1090 * 4), 22009u);
		for (const u32 format : {0x282f48u, 0x282f70u, 0x282f78u, 0x282f80u, 0x282f88u})
			EXPECT_EQ(Word(mem, format), 0u) << format;
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ALL_ITEMS, false)) << "once is enough";
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
		EXPECT_EQ(mem.Bytes(), before.Bytes());
	}
}

TEST(GamePanels, WipeoutFusionsDisplayGoesAsAWhole)
{
	GuestMemory mem = WithDisplay();
	const std::vector<u8> before = mem.Bytes();
	OwnDisplay display;
	for (const Item item : {Item::Speed, Item::Rank, Item::Lap, Item::Times, Item::Health, Item::Weapon})
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ALL_ITEMS & ~Bit(item), false)) << static_cast<int>(item);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ALL_ITEMS, true)) << "hardcore";
	EXPECT_EQ(mem.Bytes(), before);
}

// The page stays for some seconds after a race, but the results are written with the same letters.
TEST(GamePanels, WipeoutFusionsResultsHaveEverythingAtOnce)
{
	const GuestMemory good = WithDisplay();
	const std::pair<u32, u32> ends[] = {{CAMERA, 10}, {VIEW_LIST, 0}, {0x29ab28, 1}, {SCREENS, 2}};
	for (const auto& [address, value] : ends)
	{
		SCOPED_TRACE(address);
		GuestMemory mem = good, expected = good;
		OwnDisplay display;
		ASSERT_TRUE(display.Update(GAME, mem.Bytes(), ALL_ITEMS, false));
		mem.Put(address, value);
		expected.Put(address, value);
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ALL_ITEMS, false));
		EXPECT_EQ(mem.Bytes(), expected.Bytes());
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ALL_ITEMS, false));
		mem.Put(address, Word(good, address));
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ALL_ITEMS, false)) << "the next race";
	}
}

TEST(GamePanels, WipeoutFusionsDisplayComesBackInAStateThatWasSavedWithoutIt)
{
	GuestMemory mem = WithDisplay();
	const std::vector<u8> before = mem.Bytes();
	OwnDisplay().Update(GAME, mem.Bytes(), ALL_ITEMS, false);
	ASSERT_NE(mem.Bytes(), before);
	OwnDisplay display = AfterLoading();
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), before);
	ExpectItemsComeBackWithout(GAME, before, EVENT, 12);
}

TEST(GamePanels, WipeoutFusionsDisplayStaysWhereItIsNotKnown)
{
	const GuestMemory good = WithDisplay();
	const auto untouched = [&](u32 address, auto value, const char* what) {
		GuestMemory mem = good;
		mem.Put(address, value);
		const std::vector<u8> before = mem.Bytes();
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ~0u, false)) << what;
		EXPECT_EQ(mem.Bytes(), before) << what;
	};
	untouched(EVENT, 12u, "a race for two");
	untouched(EVENT, 0u, "no event");
	untouched(0x28527c, 0u, "no disc behind the weapon");
	untouched(SPEED_SHAPE + 4, 200u, "a gauge with fewer lines");
	untouched(SHIELD_SHAPE, 0x800u, "a smaller one");
	untouched(0x29d050, 0u, "no texts");
	untouched(TEXTS + 496 * 4, 11880u, "other texts");
	untouched(0x285214, 0u, "no letters");
	untouched(LETTERS + '7' * 4, 96u, "other letters");
	untouched(0x282e50, 0u, "no numbers");
	untouched(FONTS + 2 * 0x1240 + 0x300, u16(2), "other numbers");
	untouched(0x282f70, 0x3b7325u, "another format");
	untouched(0x358cb8, 9u, "another icon");
}

TEST(GamePanelArt, DrawsTheCourseOfWipeoutFusion)
{
	const std::vector<Picture> found = Pictures(Racing());
	const Picture *place = Find(found, "place"), *course = Find(found, "course");
	ASSERT_TRUE(place && course);
	const std::vector<float> at = Numbers(*place);
	ASSERT_GE(at.size(), 5u);
	const float unit = std::sqrt(2000.0f * 1000 / 2400000);
	EXPECT_NEAR(at[0], -8 * unit, 0.01f);
	EXPECT_NEAR(at[1], 1000 + 8 * unit, 0.01f);
	EXPECT_NEAR(at[2], unit, 1e-5f);
	EXPECT_EQ(at[3], course->width);
	EXPECT_EQ(at[4], course->height);
	EXPECT_EQ(course->width, int(2000 / unit) + 16);
	EXPECT_EQ(course->height, int(1000 / unit) + 16);
	const auto seen = [&](float x, float z) {
		return course->pixels[int((at[1] - z) / unit) * course->width + int((x - at[0]) / unit)];
	};
	constexpr u32 low = 0xff223450, line = 0xffdcecfa, start = 0xfff4f8fc, boost = 0xff2c7dff, weapon = 0xff19ff9c;
	EXPECT_EQ(seen(1000, 300), low);
	EXPECT_EQ(seen(600, 300), start);
	EXPECT_EQ(seen(1500, 500), boost);
	EXPECT_EQ(seen(1506, 510), boost);
	EXPECT_EQ(seen(1500, 516), low) << "a pad is 24 long";
	EXPECT_EQ(seen(250, 500), weapon);
	EXPECT_EQ(seen(600, 500), start) << "the pad is under the bridge";
	EXPECT_EQ(seen(500, 300), line) << "at the edge of the bridge";
	EXPECT_EQ(seen(1000, 999.5f), line);
	EXPECT_EQ(seen(-4, 300), 0u) << "beside the course";
}

TEST(GamePanelArt, HasNoCourseOfWipeoutFusionThatDoesNotHoldTogether)
{
	const GuestMemory good = Racing();
	const auto without = [&](u32 address, auto value, const char* what) {
		GuestMemory mem = good;
		mem.Put(address, value);
		EXPECT_FALSE(Find(Pictures(mem), "course")) << what;
	};
	without(0x282e70, 0u, "no course");
	without(COURSE, 501u, "too many sections");
	without(COURSE + 0x10, 32u, "too many surfaces");
	without(COURSE + 0x2c, 0u, "no points");
	GuestMemory mem = good;
	for (u32 i = 0; i < 6; i++)
		mem.Put<u16>(FACES + i * 32 + 6, 2);
	EXPECT_FALSE(Find(Pictures(mem), "course")) << "nothing to be seen";
	// One bad face or pad is left out, and the rest is there.
	mem = good;
	mem.Put<u16>(FACES + 4 * 32, 12);
	mem.Put<u16>(FACES + 5 * 32 + 6, 31);
	mem.Put(PADS + 0x100 + 0x30, NOT_A_NUMBER);
	mem.Put<u32>(PADS + 8, 0);
	const std::vector<Picture> found = Pictures(mem), whole = Pictures(good);
	ASSERT_TRUE(Find(found, "course") && Find(whole, "course"));
	EXPECT_EQ(Find(found, "course")->width, Find(whole, "course")->width) << "the faces that were left out are far away";
	mem.Put(POINTS, NOT_A_NUMBER);
	EXPECT_TRUE(Find(Pictures(mem), "course"));
	const auto weapon_pads = [](const std::vector<Picture>& pictures) {
		const Picture* course = Find(pictures, "course");
		return course ? std::count(course->pixels.begin(), course->pixels.end(), 0xff19ff9c) : -1;
	};
	EXPECT_GT(weapon_pads(whole), 0);
	mem = good;
	mem.Put(PADS + 0x300 + 0x20, 1000.0f);
	EXPECT_EQ(weapon_pads(Pictures(mem)), 0) << "a pad that would be as long as the course";
}

TEST(GamePanelArt, TakesTheShapesOfWipeoutFusionsDisplay)
{
	GuestMemory mem = WithDisplay();
	const std::vector<Picture> found = Pictures(mem);
	const Picture* shapes = Find(found, "shapes");
	ASSERT_TRUE(shapes);
	const std::vector<float> numbers = Numbers(*shapes);
	size_t pieces = 0;
	for (const u8 count : PIECES)
		pieces += count;
	ASSERT_GE(numbers.size(), (2 * 202 + pieces * 5) * 4);
	const auto point = [&](size_t i) { return std::vector<float>(numbers.begin() + i * 4, numbers.begin() + i * 4 + 4); };
	using P = std::vector<float>;
	EXPECT_EQ(point(0), (P{float(WIPEOUT_SPEED_SHAPE), 0, 0, 0}));
	EXPECT_EQ(point(201), (P{float(WIPEOUT_SPEED_SHAPE), 0, 201, 100.5f}));
	EXPECT_EQ(point(202), (P{float(WIPEOUT_SHIELD_SHAPE), 0, 0, 0}));
	// A strip goes up on one side and back on the other, and a fan is in order.
	const float strip[] = {0, 2, 4, 3, 1};
	for (int i = 0; i < 5; i++)
	{
		EXPECT_EQ(point(404 + i), (P{float(WIPEOUT_ICONS), 0, strip[i], strip[i] / 2}));
		EXPECT_EQ(point(409 + i), (P{float(WIPEOUT_ICONS), 1, float(i), float(i) / 2}));
	}
	// They are there too while the display is off the screen.
	OwnDisplay().Update(GAME, mem.Bytes(), ALL_ITEMS, false);
	const std::vector<Picture> without = Pictures(mem);
	ASSERT_TRUE(Find(without, "shapes"));
	EXPECT_EQ(Find(without, "shapes")->pixels, shapes->pixels);

	const auto refused = [&](u32 address, auto value, const char* what) {
		GuestMemory bad = WithDisplay();
		bad.Put(address, value);
		EXPECT_FALSE(Find(Pictures(bad), "shapes")) << what;
	};
	refused(CAMERA, u8(10), "in the results the game can have let go of them");
	refused(0x28527c, 0u, "no disc");
	refused(ICONS, 0u, "a piece without a size");
	refused(ICONS + 4, 257u, "too many points");
	refused(ICONS + 0x20, NOT_A_NUMBER, "a corner that is nowhere");
	refused(SPEED_SHAPE + 0x10, 0u, "no corners");
}

TEST(GamePanelArt, ReadsThePilotOfWipeoutFusionFromTheDisc)
{
	const auto put = [](Disc& disc, u32 sector, size_t size, u32 checksum, int width, int height) {
		GSLocalMemory gs;
		std::vector<u8>& file = disc.Add(sector, size);
		const std::vector<u8> pixels = UploadPixels(gs, width, height, 8), palette = LinearPalette(8);
		std::copy(pixels.begin(), pixels.end(), file.begin() + 0x300);
		std::copy(palette.begin(), palette.end(), file.begin() + 0x300 + pixels.size() + 0x70);
		ForceChecksum(file, checksum);
	};
	Disc disc;
	put(disc, 910896, 18288, 0xb0873d4f, 128, 128);
	put(disc, 911001, 67440, 0x12a3e390, 256, 256);
	put(disc, 910950, 18288, 0x9c89e747, 256, 64);
	put(disc, 911364, 67440, 0xf958a8d1, 256, 256);
	const auto expect = [](const Picture& picture, const char* name, int width, int height) {
		EXPECT_EQ(picture.name, name);
		ASSERT_EQ(picture.width, width);
		ASSERT_EQ(picture.height, height);
		for (int i = 0; i < width * height; i += 5)
		{
			// The checksum has taken the place of the last colour.
			const int index = IndexAt(i % width, i / width, 8);
			if (index != 255)
				ASSERT_EQ(picture.pixels[i], ArgbColour(index)) << i;
		}
	};
	Collector first;
	ASSERT_TRUE(PublishDisc(GAME, disc.Reader(), first.Sink(), 1 + 1 * 48 + 47));
	ASSERT_EQ(first.pictures.size(), 2u);
	expect(first.pictures[0], "emblem", 128, 128);
	expect(first.pictures[1], "face", 256, 256);
	Collector wide;
	ASSERT_TRUE(PublishDisc(GAME, disc.Reader(), wide.Sink(), 1 + 12 * 48));
	ASSERT_EQ(wide.pictures.size(), 2u);
	expect(wide.pictures[0], "emblem", 256, 64);

	Collector none;
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), none.Sink(), 0));
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), none.Sink(), 1 + 16 * 48));
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), none.Sink(), 1 + 4 * 48)) << "not on this disc";
	disc.At(910896)[0x1000] ^= 1;
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), none.Sink(), 1 + 1 * 48)) << "another file";
	EXPECT_TRUE(none.pictures.empty());
}

// Whatever the lists of the course and of the shapes hold, nothing may be read outside of them. The sanitizers look on.
TEST(GamePanelArt, SurvivesAnythingInWipeoutFusion)
{
	const GuestMemory good = WithDisplay();
	u32 random = 1;
	const auto next = [&]() {
		random = random * 1664525 + 1013904223;
		return random >> 8;
	};
	const std::pair<u32, u32> places[] = {{COURSE, 0x44}, {SECTIONS + 0xf8, 0x38}, {POINTS, 12 * 16}, {FACES, 6 * 32}, {PADS, 0x400}, {ICONS, 0x400},
		{SPEED_SHAPE, 0x40}, {0x35474c, 48}, {0x358cb8, 0xe0}};
	for (int round = 0; round < 150; round++)
	{
		GuestMemory mem = good;
		for (int n = 0; n <= round / 40; n++)
		{
			const auto& [start, size] = places[(round + n) % std::size(places)];
			// Any bits, or only a slightly wrong number.
			const u32 at = start + next() % (size / 4) * 4;
			mem.Put(at, round % 3 ? next() * 257 : Word(mem, at) + next() % 9 - 4);
		}
		Pictures(mem);
		mem.Read(GAME);
	}
}

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Gran Turismo 4's panel on memory made up here: a race with three cars, then the same race with one thing wrong at a
// time, the outline of its track, and what the panel takes off the game's own display.

#include <gtest/gtest.h>

#include "GamePanels/GamePanelArt.h"
#include "GamePanels/GamePanels.h"
#include "GamePanelTestSupport.h"

#include <array>
#include <cstring>
#include <limits>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace GamePanels;

namespace
{
	constexpr Game GAME = Game::GranTurismo4, EUROPE = Game::GranTurismo4Europe;
	constexpr float NOT_A_NUMBER = std::numeric_limits<float>::quiet_NaN();

	// Where the made-up objects are.
	constexpr u32 RACE_DATA = 0x621cb4, SPEED_UNIT = 0x6244d8;
	constexpr u32 DATA = 0x1000000, RACE = 0x1010000, DASHBOARD = 0x1020000, CARS = 0x1030000, TABLE = 0x1031000;
	constexpr u32 FILES = 0x1032000, TRACK = 0x1033000, OUTLINE = 0x1034000, PICTURE = 0x1035000, TRANSFERS = 0x1036000;
	constexpr u32 COURSE = 0x1037000, PIXELS = 0x1040000, COLOURS = 0x1050000;
	constexpr u32 PARTS = DASHBOARD + 0x58, CHOSEN = DASHBOARD + 0x5c, INSTRUMENTS = DASHBOARD + 0x108, MESSAGE = DASHBOARD + 0x228c;
	constexpr u32 TO_BEAT = DASHBOARD + 0x3f30, CONES = DASHBOARD + 0x42c8;

	constexpr u32 Car(u32 i) { return 0x1100000 + i * 0x10000; }
	constexpr u32 Physics(u32 i) { return Car(i) + 0x4000; }
	constexpr u32 Specification(u32 i) { return Car(i) + 0x8000; }

	class RaceMemory
	{
	public:
		/// The player's car is number 1 of 3, on lap 2 of 5. Car 0 is 50 m ahead and car 2 is 1010.25 m behind.
		explicit RaceMemory(Game game = GAME)
		{
			if (game == EUROPE)
			{
				Put<u32>(0x3bf1ac, 0x92220000);
				Put<u32>(0x39ff94, 0x0c0efc5c);
			}
			else
			{
				Put<u32>(0x3beeb4, 0x92220000);
				Put<u32>(0x39fc9c, 0x0c0efb9e);
			}
			Put<u32>(0x5fdfe0, 0x8c621cb4);
			Put(RACE_DATA, DATA);
			Put(DATA + 0x84, RACE);
			Put(RACE + 0xe420, DASHBOARD);
			Put(DATA + 0x60, CARS);
			Put(DATA + 0x80, FILES);
			Put(FILES + 4, TRACK);
			Put(TRACK + 0x84, OUTLINE);
			Put(TRACK + 0xdc, COURSE);
			Put(COURSE + 0x14, 4000.0f);

			Put(CARS, 3u);
			Put(CARS + 8, TABLE);
			Put(CARS + 0x18, Car(0));
			for (u32 i = 0; i < 3; i++)
			{
				Put(TABLE + i * 4, Car(i));
				Put(Car(i) + 0xc, i < 2 ? Car(i + 1) : 0);
				Put(Car(i) + 0x14, i);
				Put(Car(i) + 0x18, Physics(i));
				Put(Physics(i) + 0x10, Specification(i));
			}
			Place(0, 2, 1050, 210, -90);
			Place(1, 2, 1000, 200, -100);
			Place(2, 1, 3989.75f, 190, -120);

			Put(DASHBOARD, 0x67e278u);
			Put(DASHBOARD + 4, DATA);
			Put<u8>(DASHBOARD + 0x2e, 1);
			Put<u8>(DASHBOARD + 0x3e, 1);
			Put(DASHBOARD + 0xbc, 1.0f);
			Put(PARTS, 0x3fau);
			Put(CHOSEN, 0x3fau);
			Put(DASHBOARD + 0x60, 0x80u);
			Put(DASHBOARD + 0x14, INSTRUMENTS);
			Put(INSTRUMENTS, 0xbe010201u);
			Put(MESSAGE, 0x01020301u);
			Put(MESSAGE + 0x54, 1.0f);
			for (u32 shown : {0x1398, 0x1300, 0x15f8, 0x1588, 0x14a8})
				Put<u8>(DASHBOARD + shown, 1);
			Put(DASHBOARD + 0x13b0, 2);
			Put(DASHBOARD + 0x1368, 2);
			Put(DASHBOARD + 0x136c, 5);
			Put(DASHBOARD + 0x1664, 62345);
			Put(DASHBOARD + 0x15f4, 121002);
			Put(DASHBOARD + 0x1514, 359999999);

			Put(Physics(1) + 0x6c8, 50.0f);
			Put<u8>(Physics(1) + 0x624, 4);
			Put(Physics(1) + 0x738, 6543.4f);
			Put(Physics(1) + 0x58c, 1.0f);
			Put(Physics(1) + 0x590, 0.25f);
			Put(Physics(1) + 0x60c, 1.25f);
			Put(Physics(1) + 0x5d4, 60.5f);
			Put(Physics(1) + 0x5d0, 80.0f);
			Put<u8>(Specification(1) + 0x1074, 75);
			Put<u8>(Specification(1) + 0x1075, 9);
			Put(Specification(1) + 0x230, 1.0f);

			// Turned by a quarter and with 2 m to a pixel, around (100, -200).
			Put(OUTLINE, std::string_view("GTCM"));
			Put(OUTLINE + 0x10, 6u);
			Resize(16, 16, 20);
			Put(OUTLINE + 0x18, 100.0f);
			Put(OUTLINE + 0x1c, -200.0f);
			Put(OUTLINE + 0x20, 0.5f);
			Put(OUTLINE + 0x24, 90.0f);
			Put(OUTLINE + 0x28, PICTURE);
			Put(PICTURE, std::string_view("Tex1"));
			Put(PICTURE + 4, PICTURE);
			Put<u16>(PICTURE + 0x16, 2);
			Put(PICTURE + 0x1c, TRANSFERS);
			Put(TRANSFERS, PIXELS);
			Put<u8>(TRANSFERS + 7, 20);
			Put(TRANSFERS + 12, COLOURS);
			Put<u8>(TRANSFERS + 12 + 7, 0);
			Put<u16>(TRANSFERS + 12 + 8, 8);
			Put<u16>(TRANSFERS + 12 + 10, 2);
			for (u32 i = 0; i < 16; i++)
				Put(COLOURS + i * 4, 0x40000000 | (i * 0x010101));
		}

		template <typename T>
		void Put(u32 address, T value)
		{
			std::memcpy(&bytes[address], &value, sizeof(value));
		}

		void Put(u32 address, std::string_view text) { std::memcpy(&bytes[address], text.data(), text.size()); }

		template <typename T = u32>
		T Get(u32 address) const
		{
			T value;
			std::memcpy(&value, &bytes[address], sizeof(value));
			return value;
		}

		/// Makes the race a licence test, with 17.5, 18 and 19.5 seconds to beat.
		void PutLicenceTest()
		{
			Put(DASHBOARD, 0x680d00u);
			Put(DASHBOARD + 0x4380, 1u);
			Put(CONES, 0x01020301u);
			for (u32 i = 0; i < 3; i++)
			{
				Put(TO_BEAT + i * 0x70, 0x01020301u);
				Put(TO_BEAT + i * 0x70 + 0x6c, std::array{17500, 18000, 19500}[i]);
			}
		}

		void Resize(u32 width, u32 height, u16 stride)
		{
			Put(OUTLINE + 0x10, width);
			Put(OUTLINE + 0x14, height);
			Put<u16>(TRANSFERS + 8, stride);
			Put<u16>(TRANSFERS + 10, static_cast<u16>(height));
		}

		void Place(u32 car, s16 lap, float along, float x, float z)
		{
			Put(Physics(car) + 0x5b0, lap);
			Put(Physics(car) + 0x5a8, along);
			Put(Physics(car) + 0x888, x);
			Put(Physics(car) + 0x890, z);
		}

		Frame Read(bool hardcore = false) const { return Sample(GAME, bytes, hardcore); }

		std::vector<u8> bytes = std::vector<u8>(0x2000000);
	};

	s32 PointX(const Frame& f, u32 car) { return static_cast<s16>(f[Points + 2 * car] >> 16); }
	s32 PointY(const Frame& f, u32 car) { return static_cast<s16>(f[Points + 2 * car]); }
	s32 Gap(const Frame& f, u32 car) { return f[Points + 2 * car + 1]; }

	/// The race with one value changed gives a frame with nothing in it.
	template <typename T>
	void ExpectRejected(u32 address, T value, const char* what)
	{
		RaceMemory memory;
		memory.Put(address, value);
		Frame expected{};
		expected[Id] = static_cast<s32>(GAME);
		EXPECT_EQ(memory.Read(), expected) << what;
	}

	/// Every pointer the reader goes through.
	constexpr std::pair<u32, const char*> LINKS[] = {{RACE_DATA, "race data"}, {DATA + 0x84, "race"},
		{RACE + 0xe420, "dashboard"}, {DATA + 0x60, "cars"}, {CARS + 8, "table"}, {DATA + 0x80, "files"},
		{FILES + 4, "track"}, {TRACK + 0x84, "outline"}, {TABLE + 4, "the player's car"}, {Car(1) + 0x18, "its physics"},
		{Physics(1) + 0x10, "its specification"}, {Car(0) + 0x18, "another car's physics"}};
	constexpr u32 WILD[] = {4, 0x000ffffc, 0x01020002, 0x01fff004, 0x02000000, 0x81020000, 0xffffffff};
} // namespace

TEST(GranTurismo4, ChecksBothDiscs)
{
	EXPECT_EQ(Identify("SCUS-97328", 0x77E61C8A), GAME);
	EXPECT_EQ(Identify("SCUS-97328", 0x77E61C8B), Game::None);
	EXPECT_EQ(Identify("SCES-51719", 0x77E61C8A), Game::None);
	EXPECT_EQ(Identify("SCES-51719", 0x44A61C8F), EUROPE);
	EXPECT_EQ(Identify("SCUS-97328", 0x44A61C8F), Game::None);
}

TEST(GranTurismo4, ReadsARace)
{
	const Frame f = RaceMemory().Read();
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Speed], 180);
	EXPECT_EQ(f[Miles], 0);
	EXPECT_EQ(f[Gear], 4);
	EXPECT_EQ(f[Revs], 6543);
	EXPECT_EQ(f[RedLine], 7500);
	EXPECT_EQ(f[DialEnd], 9000);
	EXPECT_EQ(f[Rank], 2);
	EXPECT_EQ(f[Cars], 3);
	EXPECT_EQ(f[Lap], 2);
	EXPECT_EQ(f[Laps], 5);
	EXPECT_EQ(f[LapTime], 62345);
	EXPECT_EQ(f[LastLap], 121002);
	EXPECT_EQ(f[BestLap], NO_TIME);
	EXPECT_EQ(f[Shown], SHOWS_RANK | SHOWS_LAP | SHOWS_CLOCK | SHOWS_LAST | SHOWS_BEST);
	EXPECT_EQ(f[Throttle], 100);
	EXPECT_EQ(f[Brake], 25);
	EXPECT_EQ(f[Turbo], 1);
	EXPECT_EQ(f[Boost], 125);
	EXPECT_EQ(f[Fuel], 6050);
	EXPECT_EQ(f[Tank], 8000);
	EXPECT_EQ(f[Halted], 0);
}

TEST(GranTurismo4, SpeedIsRoundedAsTheGameDoes)
{
	// 27.638889 m/s is 99.5 km/h and 61.83 mph.
	for (const auto& [speed, unit, shown] : {std::tuple(27.6388f, 0, 99), {27.6390f, 0, 100}, {27.6390f, 1, 62},
			 {27.4900f, 1, 61}, {0.0f, 1, 0}, {-0.01f, 0, 0}})
	{
		RaceMemory memory;
		memory.Put(Physics(1) + 0x6c8, speed);
		memory.Put(SPEED_UNIT, unit);
		const Frame f = memory.Read();
		EXPECT_EQ(f[Speed], shown) << speed << " " << unit;
		EXPECT_EQ(f[Miles], unit);
	}
}

TEST(GranTurismo4, PutsTheCarsOnTheMapWithThePlayerFirst)
{
	const Frame f = RaceMemory().Read();
	ASSERT_EQ(f[Nearby], 3);
	// 100 m east and 100 m north of the centre, turned by a quarter.
	EXPECT_EQ(PointX(f, 0), -5000);
	EXPECT_EQ(PointY(f, 0), 5000);
	EXPECT_EQ(PointX(f, 1), -5500);
	EXPECT_EQ(PointY(f, 1), 5500);
	EXPECT_EQ(PointX(f, 2), -4000);
	EXPECT_EQ(PointY(f, 2), 4500);
}

TEST(GranTurismo4, DrawsACarBetweenItsLastTwoPositions)
{
	RaceMemory memory;
	memory.Put(Physics(1) + 0x8a4, 220.0f);
	memory.Put(Physics(1) + 0x8ac, -100.0f);
	memory.Put(Physics(1) + 0x554, 0.5f);
	const Frame f = memory.Read();
	EXPECT_EQ(PointX(f, 0), -5000);
	EXPECT_EQ(PointY(f, 0), 5500);
}

TEST(GranTurismo4, GapsAreAlongTheTrack)
{
	RaceMemory memory;
	Frame f = memory.Read();
	EXPECT_EQ(Gap(f, 0), 0);
	EXPECT_EQ(Gap(f, 1), 5000);
	EXPECT_EQ(Gap(f, 2), -101025);

	// Before the first crossing of the line the lap is 0.
	memory.Place(1, 0, 3990, 200, -100);
	memory.Place(0, 1, 15, 210, -90);
	f = memory.Read();
	EXPECT_EQ(Gap(f, 1), 2500);
}

TEST(GranTurismo4, AFinishedCarHasNoGap)
{
	RaceMemory memory;
	memory.Put<u8>(Physics(0) + 0x5b6, 1);
	Frame f = memory.Read();
	EXPECT_EQ(Gap(f, 1), NO_GAP);
	EXPECT_EQ(Gap(f, 2), -101025);

	// Nor has any other once the player has finished.
	memory.Put<u8>(Physics(1) + 0x5b6, 1);
	f = memory.Read();
	EXPECT_EQ(f[Valid], 1);
	for (u32 i = 0; i < 3; i++)
		EXPECT_EQ(Gap(f, i), NO_GAP);
}

TEST(GranTurismo4, ReadsOnWithoutTheTracksLength)
{
	for (float length : {0.0f, -4000.0f, 1e9f, NOT_A_NUMBER})
	{
		RaceMemory memory;
		memory.Put(COURSE + 0x14, length);
		const Frame f = memory.Read();
		EXPECT_EQ(f[Valid], 1) << length;
		EXPECT_EQ(f[Nearby], 3) << length;
		EXPECT_EQ(Gap(f, 1), NO_GAP) << length;
	}
	RaceMemory memory;
	memory.Put(TRACK + 0xdc, 0xffffffffu);
	EXPECT_EQ(memory.Read()[Valid], 1);
	EXPECT_EQ(Gap(memory.Read(), 1), NO_GAP);
}

TEST(GranTurismo4, LeavesOutWhatTheEventDoesNotShow)
{
	const std::pair<u32, s32> flags[] = {{0x1398, SHOWS_RANK}, {0x1300, SHOWS_LAP}, {0x15f8, SHOWS_CLOCK},
		{0x1588, SHOWS_LAST}, {0x14a8, SHOWS_BEST}};
	const s32 all = RaceMemory().Read()[Shown];
	for (const auto& [offset, what] : flags)
	{
		RaceMemory memory;
		memory.Put<u8>(DASHBOARD + offset, 0);
		EXPECT_EQ(memory.Read()[Shown], all & ~what) << what;
	}
	RaceMemory memory;
	memory.Put<u8>(DASHBOARD + 0x3a, 1);
	EXPECT_EQ(memory.Read()[Shown], all & ~SHOWS_LAP);

	// A rank and a lap that are not shown can be anything.
	memory.Put<u8>(DASHBOARD + 0x1398, 0);
	memory.Put(DASHBOARD + 0x13b0, -1);
	memory.Put(DASHBOARD + 0x1368, -1);
	EXPECT_EQ(memory.Read()[Valid], 1);
}

TEST(GranTurismo4, ACarWithoutATurboAndAnEventWithoutFuel)
{
	RaceMemory memory;
	memory.Put(Specification(1) + 0x230, 0.0f);
	memory.Put(Physics(1) + 0x5d4, 0.0f);
	memory.Put(Physics(1) + 0x5d0, 0.0f);
	const Frame f = memory.Read();
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Turbo], 0);
	EXPECT_EQ(f[Boost], 0);
	EXPECT_EQ(f[Tank], 0);
}

TEST(GranTurismo4, StaysValidInThePauseMenu)
{
	RaceMemory memory;
	memory.Put(RACE + 0xcd8, 1u);
	EXPECT_EQ(memory.Read()[Valid], 1);
	EXPECT_EQ(memory.Read()[Halted], 1);
}

TEST(GranTurismo4, RejectsEveryBrokenLink)
{
	for (const auto& [address, name] : LINKS)
	{
		ExpectRejected(address, 0u, name);
		for (u32 wild : WILD)
			ExpectRejected(address, wild, name);
	}
	for (u32 wild : WILD)
	{
		ExpectRejected(CARS + 0x18, wild, "first car");
		ExpectRejected(Car(0) + 0xc, wild, "next car");
	}
}

TEST(GranTurismo4, RejectsAPlaceThatIsNotARace)
{
	ExpectRejected(0x3beeb4, 0u, "map routine");
	ExpectRejected(0x39fc9c, 0u, "dashboard routine");
	ExpectRejected(0x5fdfe0, 0u, "race data routine");
	ExpectRejected(DASHBOARD + 4, DATA + 4, "the dashboard's race data");
	ExpectRejected(CARS, 0u, "no cars");
	ExpectRejected(CARS, 7u, "too many cars");
	ExpectRejected<u8>(DASHBOARD + 0x2e, 3, "the player's number");
}

TEST(GranTurismo4, RejectsReplaysAndMenusAndFailedTests)
{
	ExpectRejected(DASHBOARD + 0x20, 2u, "replay");
	ExpectRejected(DASHBOARD + 0x20, 4u, "event menu");
	ExpectRejected(DASHBOARD + 0xbc, 0.0f, "failed test");
	ExpectRejected(DASHBOARD + 0xbc, NOT_A_NUMBER, "fade");
}

TEST(GranTurismo4, RejectsValuesThatDoNotHoldTogether)
{
	ExpectRejected(DASHBOARD + 0x13b0, 0, "rank 0");
	ExpectRejected(DASHBOARD + 0x13b0, 4, "rank after the last car");
	ExpectRejected(DASHBOARD + 0x1368, -1, "lap");
	ExpectRejected(DASHBOARD + 0x136c, 1 << 20, "laps");
	ExpectRejected<u8>(Physics(1) + 0x624, 200, "gear");
	for (float bad : {-5.0f, 1e9f, NOT_A_NUMBER})
	{
		ExpectRejected(Physics(1) + 0x6c8, bad, "speed");
		ExpectRejected(Physics(1) + 0x738, bad, "revs");
		ExpectRejected(Physics(1) + 0x58c, bad, "throttle");
		ExpectRejected(Physics(1) + 0x590, bad, "brake");
	}
	ExpectRejected(Physics(1) + 0x888, NOT_A_NUMBER, "the player's position");
	ExpectRejected(Physics(2) + 0x890, 1e6f, "another car's position");
	ExpectRejected(OUTLINE + 0x20, NOT_A_NUMBER, "the map's scale");
}

TEST(GranTurismo4, SurvivesACarListThatNeverEnds)
{
	RaceMemory memory;
	memory.Put(Car(0) + 0xc, Car(0));
	const Frame f = memory.Read();
	EXPECT_EQ(f[Valid], 1);
	EXPECT_LE(f[Nearby], 4);
}

TEST(GranTurismo4, GivesNothingInHardcoreModeOrFromShortMemory)
{
	RaceMemory memory;
	EXPECT_EQ(memory.Read(true), Frame{});
	const Frame f = Sample(GAME, std::span<const u8>(memory.bytes).first(0x1fffffc), false);
	EXPECT_EQ(f[Valid], 0);
}

TEST(GranTurismo4, TheSceneChangesWithTheTrackAndItsPlace)
{
	const s32 scene = RaceMemory().Read()[Scene];
	const auto changed = [&](u32 address, auto value) {
		RaceMemory memory;
		memory.Put(address, value);
		const Frame f = memory.Read();
		return f[Valid] && f[Scene] != scene;
	};
	EXPECT_TRUE(changed(DATA - 0x108, 'a')) << "the track's name";
	EXPECT_TRUE(changed(OUTLINE + 0x18, 101.0f)) << "where the outline lies";
	EXPECT_TRUE(changed(OUTLINE + 0x28, PICTURE + 4)) << "the picture";
	EXPECT_FALSE(changed(DASHBOARD + 0x1664, 5)) << "the clock";
	EXPECT_FALSE(changed(TRANSFERS + 4, u16(77))) << "the place in GS memory, which the game changes all the time";

	RaceMemory memory;
	std::memcpy(&memory.bytes[OUTLINE + 0x800], &memory.bytes[OUTLINE], 0x40);
	memory.Put(TRACK + 0x84, OUTLINE + 0x800);
	EXPECT_NE(memory.Read()[Scene], scene) << "the outline's object";
}

// ---- The outline ----

namespace
{
	struct Outline
	{
		Parts published = 0;
		int width = 0, height = 0;
		std::vector<u32> pixels;
	};

	Outline Load(const RaceMemory& memory, Game game = GAME)
	{
		Outline result;
		std::vector<Snapshot> shots = TexturesInMemory(game, AllParts(game));
		EXPECT_FALSE(NeedsGraphicsMemory(shots));
		CaptureMain(shots, memory.bytes);
		result.published = PublishTextures(shots,
			[&](const char* name, int width, int height, int tile, const std::vector<u32>& pixels) {
				EXPECT_STREQ(name, "outline");
				EXPECT_EQ(tile, -1);
				result.width = width;
				result.height = height;
				result.pixels = pixels;
				return true;
			});
		return result;
	}
} // namespace

TEST(GranTurismo4Outline, IsCutOutOfItsTransfer)
{
	RaceMemory memory;
	// Colour (x + y) % 16 in rows of 20, two to a byte.
	for (u32 i = 0; i < 20 * 16; i += 2)
	{
		const u32 colour = i / 20 + i % 20;
		memory.Put<u8>(PIXELS + i / 2, (colour & 15) | ((colour + 1) & 15) << 4);
	}
	const Outline outline = Load(memory);
	EXPECT_EQ(outline.published, AllParts(GAME));
	ASSERT_EQ(outline.width, 16);
	ASSERT_EQ(outline.height, 16);
	ASSERT_EQ(outline.pixels.size(), 256u);
	for (u32 i = 0; i < 256; i++)
		ASSERT_EQ(outline.pixels[i], 0x80000000 | ((i / 16 + i % 16) % 16 * 0x010101)) << i;
}

TEST(GranTurismo4Outline, IsFoundWhateverTheOrderOfItsTransfers)
{
	RaceMemory memory;
	u8 first[12], second[12];
	std::memcpy(first, &memory.bytes[TRANSFERS], 12);
	std::memcpy(second, &memory.bytes[TRANSFERS + 12], 12);
	std::memcpy(&memory.bytes[TRANSFERS], second, 12);
	std::memcpy(&memory.bytes[TRANSFERS + 12], first, 12);
	EXPECT_EQ(Load(memory).published, AllParts(GAME));
}

TEST(GranTurismo4Outline, HasToHoldTogether)
{
	const auto refused = [](u32 address, auto value, const char* what) {
		RaceMemory memory;
		memory.Put(address, value);
		const Outline outline = Load(memory);
		EXPECT_EQ(outline.published, 0u) << what;
		EXPECT_TRUE(outline.pixels.empty()) << what;
	};
	refused(OUTLINE, 'X', "the map's tag");
	refused(PICTURE, 'X', "the picture's tag");
	refused(PICTURE + 4, PICTURE + 4, "the picture's own address");
	refused(PICTURE + 0x16, u16(0), "no transfers");
	refused(PICTURE + 0x16, u16(1), "no colours");
	refused(PICTURE + 0x16, u16(9), "too many transfers");
	refused(OUTLINE + 0x10, 0u, "no width");
	refused(OUTLINE + 0x10, 22u, "wider than its rows");
	refused(OUTLINE + 0x14, 17u, "higher than its transfer");
	refused(OUTLINE + 0x14, 100000u, "height");
	refused(TRANSFERS + 7, u8(19), "8-bit indices");
	refused(TRANSFERS + 8, u16(21), "rows that end inside a byte");
	refused(TRANSFERS + 12 + 7, u8(1), "24-bit colours");
	refused(TRANSFERS + 12 + 8, u16(16), "32 colours");
	refused(TRANSFERS + 12 + 8, 0xffffffffu, "more colours than an int can count");
	refused(RACE_DATA, 0u, "no race");
	for (u32 wild : {0u, 4u, 0x01020002u, 0x02000000u, 0xffffffffu})
	{
		refused(OUTLINE + 0x28, wild, "picture");
		refused(PICTURE + 0x1c, wild, "transfer list");
	}
	for (u32 wild : {0x01ffffffu, 0x02000000u, 0xffffffffu})
	{
		refused(TRANSFERS, wild, "indices outside memory");
		refused(TRANSFERS + 12, wild, "colours outside memory");
	}
}

// ---- The game's own display ----

namespace
{
	constexpr u32 MAP = Bit(Item::Map);
	constexpr u32 ALL = MAP | Bit(Item::Speed) | Bit(Item::Rank) | Bit(Item::Lap) | Bit(Item::Times);
} // namespace

TEST(GranTurismo4Display, TheMapGoesWithOneWriteAndComesBackWithAnother)
{
	RaceMemory memory;
	const std::vector<u8> before = memory.bytes;
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, memory.bytes, 0, false));
	EXPECT_EQ(memory.bytes, before);

	EXPECT_TRUE(display.Update(GAME, memory.bytes, MAP, false));
	EXPECT_EQ(memory.Get(PARTS), 0x3f8u);
	EXPECT_EQ(memory.Get(CHOSEN), 0x3fau);
	EXPECT_EQ(memory.Get(INSTRUMENTS), 0xbe010201u);
	for (int i = 0; i < 100; i++)
		EXPECT_FALSE(display.Update(GAME, memory.bytes, MAP, false));

	// That word is all that has changed, and it comes back.
	EXPECT_TRUE(display.Update(GAME, memory.bytes, 0, false));
	EXPECT_EQ(memory.bytes, before);
	EXPECT_FALSE(display.Update(GAME, memory.bytes, 0, false));
}

TEST(GranTurismo4Display, EachItemHasItsOwnSwitch)
{
	const std::pair<Item, u32> parts[] = {
		{Item::Map, 0x3f8}, {Item::Rank, 0x3ba}, {Item::Lap, 0x3da}, {Item::Times, 0x3ea}, {Item::Speed, 0x3f2}};
	for (const auto& [item, left] : parts)
	{
		RaceMemory memory;
		const std::vector<u8> before = memory.bytes;
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, memory.bytes, Bit(item), false));
		EXPECT_EQ(memory.Get(PARTS), left);
		EXPECT_EQ(memory.Get(INSTRUMENTS), item == Item::Speed ? 0xbe010200u : 0xbe010201u);
		EXPECT_TRUE(display.Update(GAME, memory.bytes, 0, false));
		EXPECT_EQ(memory.bytes, before);
	}

	RaceMemory memory;
	OwnDisplay display;
	display.Update(GAME, memory.bytes, ALL, false);
	EXPECT_EQ(memory.Get(PARTS), 0x380u);
	EXPECT_EQ(memory.Get(INSTRUMENTS), 0xbe010200u);
	EXPECT_TRUE(display.Update(GAME, memory.bytes, MAP, false));
	EXPECT_EQ(memory.Get(PARTS), 0x3f8u);
	EXPECT_EQ(memory.Get(INSTRUMENTS), 0xbe010201u);
}

TEST(GranTurismo4Display, TheReaderDoesNotNotice) { GamePanelTest::ExpectTheReaderDoesNotNotice(GAME, RaceMemory().bytes); }

TEST(GranTurismo4, ALicenceTestHasTimesToBeat)
{
	RaceMemory memory;
	const Frame race = memory.Read();
	memory.PutLicenceTest();
	Frame expected = race;
	expected[GoldTime] = 17500;
	expected[SilverTime] = 18000;
	expected[BronzeTime] = 19500;
	EXPECT_EQ(memory.Read(), expected);

	const std::tuple<u32, u32, const char*> wrong[] = {{DASHBOARD, 0x67e278, "a race"},
		{DASHBOARD + 0x4380, 0, "something else to beat"}, {DASHBOARD + 0x4380, 2, "a word that is no answer"},
		{TO_BEAT + 0x6c, 0, "no time for gold"}, {TO_BEAT + 0x6c, 359999999, "a time that stands for none"},
		{TO_BEAT + 0x70 + 0x6c, 17500, "silver as fast as gold"}, {TO_BEAT + 0xe0 + 0x6c, 0xffffffff, "no time for bronze"},
		{TO_BEAT + 0xe0, 0x01020300, "one that is not on the screen"}};
	for (const auto& [address, value, what] : wrong)
	{
		RaceMemory bad;
		bad.PutLicenceTest();
		bad.Put(address, value);
		EXPECT_EQ(bad.Read(), race) << what;
	}
}

TEST(GranTurismo4Display, ALicenceTestKeepsWhatThePanelDoesNotHave)
{
	RaceMemory memory;
	memory.PutLicenceTest();
	GamePanelTest::ExpectTheReaderDoesNotNotice(GAME, memory.bytes);
	OwnDisplay display;
	display.Update(GAME, memory.bytes, ALL, false);
	EXPECT_EQ(memory.Get(PARTS), 0x380u);

	// The number of cones he has knocked over is on the game's screen only.
	const std::tuple<u32, u32, u32> cones[] = {{CONES + 0x6c, 2, 0}, {CONES + 0x6c, 2, 0xffffffff}};
	for (const auto& [address, some, none] : cones)
	{
		memory.Put(address, some);
		EXPECT_TRUE(display.Update(GAME, memory.bytes, ALL, false));
		EXPECT_EQ(memory.Get(PARTS), 0x390u);
		EXPECT_FALSE(display.Update(GAME, memory.bytes, ALL, false));
		memory.Put(address, none);
		EXPECT_TRUE(display.Update(GAME, memory.bytes, ALL, false));
		EXPECT_EQ(memory.Get(PARTS), 0x380u);
	}
	memory.Put(CONES, 0u);
	memory.Put(CONES + 0x6c, 2u);
	EXPECT_FALSE(display.Update(GAME, memory.bytes, ALL, false)) << "a number that is not drawn";

	// And so is what there is to beat when it is not a time.
	memory.Put(DASHBOARD + 0x4380, 0u);
	EXPECT_TRUE(display.Update(GAME, memory.bytes, ALL, false));
	EXPECT_EQ(memory.Get(PARTS), 0x390u);
}

TEST(GranTurismo4Display, OnlyWhatWasTakenOffAndTheGameStillWantsComesBack)
{
	// The game never had the clock's part on.
	RaceMemory memory;
	memory.Put(PARTS, 0x3eau);
	OwnDisplay display;
	display.Update(GAME, memory.bytes, ALL, false);
	EXPECT_EQ(memory.Get(PARTS), 0x380u);
	display.Update(GAME, memory.bytes, 0, false);
	EXPECT_EQ(memory.Get(PARTS), 0x3eau);

	// The player turned the map off in the meantime.
	display.Update(GAME, memory.bytes, MAP, false);
	memory.Put(CHOSEN, 0x3f8u);
	EXPECT_FALSE(display.Update(GAME, memory.bytes, 0, false));
	EXPECT_EQ(memory.Get(PARTS), 0x3e8u);
	EXPECT_EQ(memory.Get(CHOSEN), 0x3f8u);
}

TEST(GranTurismo4Display, AMessageComesBackAtOnceAndWithoutTheInstruments)
{
	RaceMemory memory;
	OwnDisplay display;
	display.Update(GAME, memory.bytes, ALL, false);
	memory.Put(MESSAGE + 0x90, std::string_view("FULL THROTTLE"));
	EXPECT_TRUE(display.Update(GAME, memory.bytes, ALL, false));
	EXPECT_EQ(memory.Get(PARTS), 0x388u);
	EXPECT_EQ(memory.Get(INSTRUMENTS), 0xbe010200u);
	EXPECT_FALSE(display.Update(GAME, memory.bytes, ALL, false));

	// Also when there is nothing to read any more, as after failing a licence test.
	memory.Put<u8>(MESSAGE + 0x90, 0);
	EXPECT_TRUE(display.Update(GAME, memory.bytes, ALL, false));
	EXPECT_EQ(memory.Get(PARTS), 0x380u);
	memory.Put<u8>(MESSAGE + 0x90, 'A');
	memory.Put(DASHBOARD + 0xbc, 0.0f);
	EXPECT_TRUE(display.Update(GAME, memory.bytes, ALL, false));
	EXPECT_EQ(memory.Get(PARTS), 0x388u);

	// One that is not drawn is none. A message can be a picture too.
	memory.Put(DASHBOARD + 0xbc, 1.0f);
	const std::tuple<u32, u32, u32> faint[] = {{MESSAGE, 0, 0x01020301}, {MESSAGE + 0x54, 0, 0x3f800000}};
	for (const auto& [address, off, on] : faint)
	{
		memory.Put(address, off);
		EXPECT_TRUE(display.Update(GAME, memory.bytes, ALL, false)) << address;
		EXPECT_EQ(memory.Get(PARTS), 0x380u);
		memory.Put(address, on);
		EXPECT_TRUE(display.Update(GAME, memory.bytes, ALL, false)) << address;
		EXPECT_EQ(memory.Get(PARTS), 0x388u);
	}
	memory.Put<u8>(MESSAGE + 0x90, 0);
	memory.Put(MESSAGE + 0x30, 0x01234560u);
	EXPECT_FALSE(display.Update(GAME, memory.bytes, ALL, false));
	EXPECT_TRUE(display.Update(GAME, memory.bytes, 0, false));
	EXPECT_EQ(memory.Get(PARTS), 0x3fau);
	EXPECT_EQ(memory.Get(INSTRUMENTS), 0xbe010201u);
}

TEST(GranTurismo4Display, TheInstrumentsStayAwayThroughAChangeOfTheView)
{
	RaceMemory memory;
	OwnDisplay display;
	display.Update(GAME, memory.bytes, ALL, false);
	memory.Put(INSTRUMENTS, 0xbe010201u);
	EXPECT_EQ(memory.Get(PARTS), 0x380u) << "the game draws them only with this part, which it leaves as it is";
	EXPECT_TRUE(display.Update(GAME, memory.bytes, ALL, false));
	EXPECT_EQ(memory.Get(PARTS), 0x380u);
	EXPECT_EQ(memory.Get(INSTRUMENTS), 0xbe010200u);
	EXPECT_FALSE(display.Update(GAME, memory.bytes, ALL, false));

	// A view without instruments, and then one with the others.
	memory.Put(DASHBOARD + 0x14, 0u);
	EXPECT_FALSE(display.Update(GAME, memory.bytes, ALL, false));
	memory.Put(DASHBOARD + 0x14, DASHBOARD + 0xd58);
	memory.Put(DASHBOARD + 0xd58, 0x10201u);
	EXPECT_TRUE(display.Update(GAME, memory.bytes, ALL, false));
	EXPECT_EQ(memory.Get(DASHBOARD + 0xd58), 0x10200u);
	EXPECT_TRUE(display.Update(GAME, memory.bytes, 0, false));
	EXPECT_EQ(memory.Get(DASHBOARD + 0xd58), 0x10201u);
	EXPECT_EQ(memory.Get(PARTS), 0x3fau);

	// The game has turned them on again by itself.
	display.Update(GAME, memory.bytes, ALL, false);
	memory.Put(DASHBOARD + 0xd58, 0x10201u);
	memory.Put(PARTS, 0x3fau);
	EXPECT_FALSE(display.Update(GAME, memory.bytes, 0, false));
}

TEST(GranTurismo4Display, NothingIsWrittenToAWordThatIsNotAsItShouldBe)
{
	const std::tuple<u32, u32, const char*> wrong[] = {{PARTS, 0xbfau, "the parts"}, {CHOSEN, 0xffffffffu, "the choice"}};
	for (const auto& [address, value, what] : wrong)
	{
		RaceMemory memory;
		memory.Put(address, value);
		const std::vector<u8> before = memory.bytes;
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, memory.bytes, ALL, false)) << what;
		EXPECT_EQ(memory.bytes, before) << what;
	}
	for (const auto& [address, value] : {std::pair(INSTRUMENTS, 0x10202u), {DASHBOARD + 0x14, DASHBOARD + 0x10c},
			 {DASHBOARD + 0x14, 0x2000000u}, {DASHBOARD + 0x14, 0xffffffffu}})
	{
		RaceMemory memory;
		memory.Put(address, value);
		const std::vector<u8> before = memory.bytes;
		OwnDisplay display;
		display.Update(GAME, memory.bytes, Bit(Item::Speed), false);
		EXPECT_EQ(memory.Get(PARTS), 0x3f2u) << address;
		memory.Put(PARTS, 0x3fau);
		EXPECT_EQ(memory.bytes, before) << address;
	}
}

TEST(GranTurismo4Display, ItemsGoOnlyWhileDrivingButComeBackAtAnyTime)
{
	for (const auto& [address, value] : {std::pair(DASHBOARD + 0x20, 2u), {DASHBOARD + 0xbc, 0u}, {RACE_DATA, 0u}})
	{
		RaceMemory memory;
		memory.Put(address, value);
		const std::vector<u8> before = memory.bytes;
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, memory.bytes, ALL, false)) << address;
		EXPECT_EQ(memory.bytes, before) << address;
	}
	RaceMemory memory;
	const u32 instruments = memory.Get(INSTRUMENTS);
	OwnDisplay display;
	display.Update(GAME, memory.bytes, ALL, false);
	memory.Put(DASHBOARD + 0xbc, 0u);
	EXPECT_FALSE(display.Update(GAME, memory.bytes, ALL, false));
	EXPECT_TRUE(display.Update(GAME, memory.bytes, 0, false));
	EXPECT_EQ(memory.Get(PARTS), 0x3fau);
	EXPECT_EQ(memory.Get(INSTRUMENTS), instruments);
}

TEST(GranTurismo4Display, ANewRaceIsWrittenToOnceMore)
{
	RaceMemory memory;
	OwnDisplay display;
	display.Update(GAME, memory.bytes, MAP, false);

	// The same place, all parts back.
	memory.Put(PARTS, 0x3fau);
	EXPECT_TRUE(display.Update(GAME, memory.bytes, MAP, false));
	EXPECT_FALSE(display.Update(GAME, memory.bytes, MAP, false));

	// Another place. What was taken off the old dashboard is not put into the new one, which has no map.
	constexpr u32 other = DASHBOARD + 0x8000;
	std::memcpy(&memory.bytes[other], &memory.bytes[DASHBOARD], 0x2000);
	memory.Put(RACE + 0xe420, other);
	std::vector<u8> expected = memory.bytes;
	EXPECT_FALSE(display.Update(GAME, memory.bytes, MAP, false));
	EXPECT_EQ(memory.bytes, expected);
	EXPECT_TRUE(display.Update(GAME, memory.bytes, 0, false));
	expected[PARTS] = 0xfa;
	EXPECT_EQ(memory.bytes, expected) << "what is left of the old one is as the game left it";
}

TEST(GranTurismo4Display, WhatTheGameHidesInAReplayOrAMenuStaysHidden)
{
	// The word is what the game writes itself by its mode, and in a replay by what the player wants to see there.
	const struct
	{
		u32 mode;
		u8 started, nothing;
		u32 replay, parts;
	} cases[] = {{2, 1, 0, 0x80, 0x80}, {3, 1, 0, 0x80, 0x80}, {2, 1, 0, 0x3fa, 0x3fa}, {2, 1, 1, 0x3fa, 0}, {3, 1, 0, 0x3fe, 0x3fa},
		{4, 1, 0, 0x3fa, 0x80}, {0, 0, 0, 0x80, 0}, {1, 1, 0, 0x80, 0x3fa}};
	for (const auto& c : cases)
	{
		SCOPED_TRACE(testing::Message() << "mode " << c.mode << " of a drive that has " << (c.started ? "" : "not ") << "begun, "
										<< std::hex << c.replay << " in a replay");
		RaceMemory memory;
		OwnDisplay display;
		ASSERT_TRUE(display.Update(GAME, memory.bytes, ALL, false));
		memory.Put(DASHBOARD + 0x20, c.mode);
		memory.Put<u8>(DASHBOARD + 0x3e, c.started);
		memory.Put<u8>(DASHBOARD + 0x43, c.nothing);
		memory.Put(DASHBOARD + 0x60, c.replay);
		memory.Put(DASHBOARD + 0x14, 0u);
		memory.Put(PARTS, c.parts);
		const std::vector<u8> before = memory.bytes;
		display.Update(GAME, memory.bytes, 0, false);
		EXPECT_EQ(memory.Get(PARTS), c.parts);
		EXPECT_EQ(memory.bytes, before);
	}
}

TEST(GranTurismo4Display, ItemsComeBackWhenTheRaceCannotBeFound)
{
	GamePanelTest::ExpectItemsComeBackWithout(GAME, RaceMemory().bytes, DATA + 0x84, 0);
	// The view has other instruments by then, or something else is where the dashboard was.
	GamePanelTest::ExpectNothingIsWrittenTo(GAME, RaceMemory().bytes, DATA + 0x84, {DASHBOARD, DASHBOARD + 0x14});
}

TEST(GranTurismo4Display, ASavedStateIsLikeOneWithoutThePanel)
{
	RaceMemory memory;
	const std::vector<u8> before = memory.bytes;
	OwnDisplay display;
	display.Update(GAME, memory.bytes, ALL, false);
	EXPECT_NE(memory.bytes, before);
	const std::vector<u8> during = memory.bytes;
	display.PutBack(GAME, memory.bytes);
	EXPECT_EQ(memory.bytes, before);

	// The game goes on without them.
	EXPECT_TRUE(display.Update(GAME, memory.bytes, ALL, false));
	EXPECT_EQ(memory.bytes, during);
	EXPECT_TRUE(display.Update(GAME, memory.bytes, 0, false));
	EXPECT_EQ(memory.bytes, before);
}

TEST(GranTurismo4Display, ALoadedStateIsLeftAsItIsUntilTheMapHasToGo)
{
	RaceMemory memory;
	OwnDisplay display;
	display.Update(GAME, memory.bytes, MAP, false);
	display.OnStateLoaded();
	EXPECT_FALSE(display.Update(GAME, memory.bytes, 0, false));
	EXPECT_EQ(memory.Get(PARTS), 0x3f8u);
	memory.Put(PARTS, 0x3fau);
	EXPECT_TRUE(display.Update(GAME, memory.bytes, MAP, false));
}

TEST(GranTurismo4Display, HardcoreModeTakesNothingAwayAndGivesEverythingBack)
{
	RaceMemory memory;
	const std::vector<u8> before = memory.bytes;
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, memory.bytes, ALL, true));
	EXPECT_EQ(memory.bytes, before);

	EXPECT_TRUE(display.Update(GAME, memory.bytes, ALL, false));
	EXPECT_TRUE(display.Update(GAME, memory.bytes, ALL, true));
	EXPECT_EQ(memory.bytes, before);
}

TEST(GranTurismo4Display, NoOtherGameIsWrittenTo)
{
	RaceMemory memory;
	const std::vector<u8> before = memory.bytes;
	OwnDisplay display;
	for (s32 game = 0; game < static_cast<s32>(GAME); game++)
		EXPECT_FALSE(display.Update(static_cast<Game>(game), memory.bytes, 0xffffffff, false));
	EXPECT_FALSE(display.Update(GAME, std::span(memory.bytes).first(0x1000000), ALL, false));
	EXPECT_EQ(memory.bytes, before);
}

namespace
{
	class GranTurismo4Editions : public testing::TestWithParam<Game>
	{
	};
	INSTANTIATE_TEST_SUITE_P(Discs, GranTurismo4Editions, testing::Values(GAME, EUROPE));
} // namespace

TEST_P(GranTurismo4Editions, RaceAndLicenceUseTheSameDashboardFields)
{
	const Game game = GetParam();
	RaceMemory memory(game);
	const Frame race = Sample(game, memory.bytes, false);
	ASSERT_EQ(race[Valid], 1);
	EXPECT_EQ(race[Speed], 180);
	EXPECT_EQ(race[LapTime], 62345);
	EXPECT_EQ(race[Cars], 3);
	EXPECT_EQ(Gap(race, 1), 5000);
	EXPECT_EQ(Load(memory, game).published, AllParts(game));
	GamePanelTest::ExpectTheReaderDoesNotNotice(game, memory.bytes);
	memory.PutLicenceTest();
	EXPECT_EQ(Sample(game, memory.bytes, false)[GoldTime], 17500);
	GamePanelTest::ExpectTheReaderDoesNotNotice(game, memory.bytes);
	const auto before = memory.bytes;
	OwnDisplay display;
	ASSERT_TRUE(display.Update(game, memory.bytes, ALL, false));
	EXPECT_EQ(memory.Get(PARTS), 0x380u);
	ASSERT_TRUE(display.Update(game, memory.bytes, 0, false));
	EXPECT_TRUE(memory.bytes == before);
}

TEST_P(GranTurismo4Editions, EachRoutineIsRequiredForTheReaderOutlineAndSwitches)
{
	const Game game = GetParam();
	RaceMemory memory(game);
	const auto rejects = [&](Game disc) {
		EXPECT_EQ(Sample(disc, memory.bytes, false)[Valid], 0);
		EXPECT_EQ(Load(memory, disc).published, 0u);
		EXPECT_FALSE(OwnDisplay().Update(disc, memory.bytes, ALL, false));
	};
	rejects(game == GAME ? EUROPE : GAME);
	for (u32 address : {game == GAME ? 0x3beeb4u : 0x3bf1acu, game == GAME ? 0x39fc9cu : 0x39ff94u, 0x5fdfe0u})
	{
		const u32 word = memory.Get(address);
		memory.Put(address, word ^ 1u);
		rejects(game);
		memory.Put(address, word);
	}
}

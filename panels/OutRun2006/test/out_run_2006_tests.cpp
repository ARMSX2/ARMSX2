// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The panel of OutRun 2006.

#include "panels/OutRun2006/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <memory>
#include <utility>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::OutRun2006;
	constexpr u32 MODE = 0x443508, STATE = 0x443510, SHOWS = 0x5a39e8, CARS = 0x557108, CAR_USED = 0x55cf40, CARS_IN_RACE = 0x36bfd0;
	constexpr u32 STAGE_LIST = 0x359ee8, STAGE_COUNT = 0x359ef0, STAGE_NAMES = 0x369518, VISITED = 0x5a3ca8, ROAD = 0x556e68;
	constexpr u32 MISSION = 0x616238, RACE = 0x36f3b4, RIVALS = 0x36bce0, RIVAL = 0x36bfd4, DIALS = 0x404a70;
	constexpr u32 STAGE = 0x740000, POINTS = 0x730000, KIND = 0x720000, RACE_AT = 0x724000, RIVALS_AT = 0x728000, FORK = 0x750000;
	constexpr u32 ROAD_LENGTH = 101;

	constexpr u32 Car(u32 i) { return 0x700000 + i * 0x2000; }
	constexpr u32 Stage(u32 i) { return STAGE + i * 0x78; }

	/// The first of five stages, whose road goes 400 metres east and then 400 south. He is halfway along the first part, and
	/// nobody else is there.
	GuestMemory Driving(s32 mode = OUTRUN_SCORE)
	{
		GuestMemory mem;
		mem.Put(MODE, mode);
		mem.Put<u32>(STATE, 16);
		mem.Put<u32>(SHOWS, 1);
		mem.Put<u32>(0x5c5f44, 60 * 54);
		mem.Put<u32>(0x5c5f48, 2714);
		mem.Put<u32>(0x5a3a18, 23020);
		mem.Put(CARS, Car(0));
		mem.Put<u8>(CAR_USED, 2);
		mem.Put<u16>(Car(0) + 0x64, 25);
		mem.Put<u8>(Car(0) + 0x11, 4);
		mem.Put(Car(0) + 0x1f8, 184.7f);
		mem.Put<u32>(Car(0) + 0x208, 5);
		mem.Put<u32>(Car(0) + 0x20c, 5459);
		mem.Put<u16>(Car(0) + 0x260, 25);
		mem.Put(Car(0) + 0x2b4, KIND);
		mem.Put<u32>(KIND + 0x10a0, 5);
		mem.Put<u32>(CARS_IN_RACE, 1);

		mem.Put(ROAD, POINTS);
		mem.Put<u32>(POINTS, 1);
		mem.Put(POINTS + 4, POINTS + 8);
		mem.Put(POINTS + 0x14, ROAD_LENGTH - 1);
		mem.Put(POINTS + 0x38, ROAD_LENGTH);
		for (u32 i = 0; i < ROAD_LENGTH; i++)
		{
			mem.Put(POINTS + 0x3c + i * 16, i < 50 ? -400.0f + 8 * static_cast<float>(i) : 0.0f);
			mem.Put(POINTS + 0x3c + i * 16 + 8, i < 50 ? 0.0f : 8 * static_cast<float>(i - 50));
			mem.Put(POINTS + 0x3c + i * 16 + 12, NOT_A_NUMBER);
		}

		mem.Put(STAGE_LIST, STAGE);
		mem.Put<u32>(STAGE_COUNT, 15);
		for (u32 row = 0, i = 0; row < 5; row++)
		{
			for (u32 column = 0; column <= row; column++, i++)
			{
				const u32 words[] = {0, i, row, column, 0, 0, 0, 20 + i, 0, row < 4 ? i + row + 1 : ~0u, row < 4 ? i + row + 2 : ~0u};
				for (u32 k = 0; k < std::size(words); k++)
					mem.Put(Stage(i) + k * 4, words[k]);
				mem.Put(STAGE_NAMES + (20 + i) * 4, 0x2c0048 + 2 * i);
			}
		}
		mem.Put<s32>(VISITED, 0);
		mem.Put<s32>(VISITED + 4, -1);
		return mem;
	}

	/// On the piece between two stages, 48 metres on the way to the right. The ways begin in the middle and end 480 metres to
	/// the left and right of it, as far ahead.
	GuestMemory AtTheFork()
	{
		GuestMemory mem = Driving();
		mem.Put(ROAD + 4, FORK);
		mem.Put<u32>(FORK, 4);
		for (u32 way = 0; way < 4; way++)
		{
			const u32 at = FORK + 0x14 + way * 0x1000;
			mem.Put(FORK + 4 + way * 4, at);
			mem.Put(at, 100 + way);
			mem.Put(at + 0xc, ROAD_LENGTH - 1);
			mem.Put(at + 0x30, ROAD_LENGTH);
			for (u32 i = 0; i < ROAD_LENGTH; i++)
			{
				mem.Put(at + 0x34 + i * 16, 4.8f * static_cast<float>(i) * (way % 2 ? 1 : -1));
				mem.Put(at + 0x34 + i * 16 + 8, -4.8f * static_cast<float>(i));
			}
		}
		mem.Put<u32>(Car(0) + 0x5c, 1);
		mem.Put<u32>(Car(0) + 0x60, 101);
		mem.Put<u16>(Car(0) + 0x64, 10);
		return mem;
	}

	/// The third of four in a race. One is close ahead, one far, and the last one behind him.
	GuestMemory Racing(u32 kind = 0)
	{
		GuestMemory mem = Driving(OUTRUN_RACE);
		mem.Put(RACE, RACE_AT);
		mem.Put(RACE_AT + 0x20, kind);
		mem.Put(RIVALS, RIVALS_AT);
		mem.Put<u32>(RIVAL, 1);
		mem.Put<u32>(0x5d5da0, 1000);
		mem.Put<u32>(RIVALS_AT + 0xa0 + 0x3c, 750);
		mem.Put<u32>(RIVALS_AT + 0xa0 + 0x98, 7500);
		mem.Put<u32>(0x36f3c0, 6984);
		mem.Put<u32>(CARS_IN_RACE, 4);
		mem.Put<u8>(Car(0) + 0xc36, 2);
		const u16 others[] = {37, 88, 0};
		for (u32 i = 1; i <= 3; i++)
		{
			mem.Put(CARS + i * 0x3c, Car(i));
			mem.Put<u8>(CAR_USED + i, 2);
			mem.Put(Car(i) + 0x64, others[i - 1]);
			mem.Put(Car(i) + 0x260, others[i - 1]);
		}
		return mem;
	}

	// The game's calls for its display, by what goes with them.
	constexpr u32 MAP = Bit(Item::Map), SPEED = Bit(Item::Speed), RANK = Bit(Item::Rank), CLOCK = Bit(Item::Clock), TIMES = Bit(Item::Times);
	constexpr u32 SCORE = Bit(Item::Score), HEARTS = Bit(Item::Crew);
	struct Call
	{
		u32 items, address, word;
	};
	constexpr Call CALLS[] = {{MAP, 0x1bd7e8, 0x0c06f890}, {MAP, 0x1bd760, 0x0c06ff5e}, {SPEED, 0x1bded0, 0x0c070f1a},
		{SPEED, 0x1bdee8, 0x0c0455da}, {SPEED, 0x1bdf80, 0x0c070f1a}, {SPEED, 0x1bdf9c, 0x0c0455da}, {SPEED, 0x1be09c, 0x0c0454f6},
		{SPEED, 0x1be114, 0x0c0455da}, {SPEED, 0x1be134, 0x0c0455da}, {SPEED, 0x1be15c, 0x0c0455da}, {CLOCK, 0x1c022c, 0x0c06fffe},
		{CLOCK, 0x1c024c, 0x0c06fffe}, {TIMES, 0x1bd504, 0x0c06fe96}, {TIMES, 0x1bd6e4, 0x0c06fe96}, {SCORE, 0x1bf4ec, 0x0c070f1a},
		{SCORE, 0x1bf508, 0x0c070f1a}, {SCORE, 0x1bd758, 0x0c0455da}, {SCORE, 0x1bf19c, 0x0c070f1a}, {SCORE, 0x1bf1b0, 0x0c070f1a},
		{SCORE, 0x1bf210, 0x0c070f1a}, {SCORE, 0x1bf248, 0x0c045eb0}, {SCORE, 0x1bf2dc, 0x0c045eb0}, {SCORE, 0x1bf2f4, 0x0c070f1a},
		{SCORE, 0x1bf310, 0x0c070f1a}, {SCORE, 0x1bf35c, 0x0c045eb0}, {SCORE, 0x1bf378, 0x0c070f1a}, {SCORE, 0x1bf390, 0x0c070f1a},
		{TIMES, 0x1bd5bc, 0x0c06fe96}, {TIMES, 0x1c2aac, 0x0c045eb0}, {TIMES, 0x1c2b08, 0x0c045eb0}, {TIMES, 0x1c2b50, 0x0c045eb0},
		{TIMES, 0x1c2ba8, 0x0c045eb0}, {TIMES, 0x1c2bd0, 0x0c045eb0}, {TIMES, 0x1c2c04, 0x0c045eb0}, {TIMES, 0x1c2c34, 0x0c045eb0},
		{TIMES, 0x1c2cac, 0x0c070f1a}, {TIMES, 0x1c2e4c, 0x0c045eb0}, {TIMES, 0x1c2ea4, 0x0c045eb0}, {TIMES, 0x1c2eec, 0x0c045eb0}, {TIMES, 0x1c2f3c, 0x0c045eb0},
		{TIMES, 0x1c2f6c, 0x0c045eb0}, {TIMES, 0x1c2fe0, 0x0c070f1a},
		{SCORE, 0x1bf3c8, 0x0c045eb0}, {CLOCK | TIMES, 0x1bd4fc, 0x0c0455da}, {CLOCK | TIMES, 0x1bd5ac, 0x0c0455da}, {SCORE, 0x1bd4cc, 0x0c0455da},
		{CLOCK | TIMES | HEARTS, 0x1bd56c, 0x0c0455da}, {CLOCK | TIMES | HEARTS, 0x1bd67c, 0x0c0455da}, {CLOCK, 0x1bd724, 0x0c0455da},
		{RANK, 0x1c032c, 0x0c0455da}, {RANK, 0x1c0530, 0x0c045eb0}, {RANK, 0x1c0558, 0x0c045eb0}, {RANK, 0x1c05a4, 0x0c045eb0},
		{RANK, 0x1c05f0, 0x0c045eb0}, {RANK, 0x1c0628, 0x0c045eb0}, {RANK, 0x1c0664, 0x0c045eb0}, {RANK, 0x1c068c, 0x0c045eb0},
		{RANK, 0x1c06c8, 0x0c045eb0}, {RANK, 0x1c06f0, 0x0c045eb0}, {HEARTS, 0x1bdb68, 0x0c0455da}, {HEARTS, 0x1bdc6c, 0x0c070f1a}, {HEARTS, 0x1bdafc, 0x0c06f648},
		{HEARTS, 0x1bdb2c, 0x0c06f648}, {HEARTS, 0x22a70c, 0x0c0455da}, {HEARTS, 0x22a728, 0x0c0455da}, {HEARTS, 0x22a74c, 0x0c070f1a},
		{HEARTS, 0x22a680, 0x0c06f648}};

	GuestMemory WithDisplay()
	{
		GuestMemory mem = Racing();
		for (const Call& call : CALLS)
			mem.Put(call.address, call.word);
		return mem;
	}

	// ---- Its pictures ----

	constexpr u32 GROUPS = 0x523c30, SLOTS = 0x359044, SLOTS_AT = 0x72c000, SQUEEZED = 0x980000, DIAL = 0x9c0000, DIAL_PALETTE = 0x9f0000;
	constexpr u32 GROUP_NUMBERS[] = {0x26, 0x2b, 0x2c, 0x46};
	constexpr u32 PICTURES_IN_GROUP = 0x90;
	constexpr u32 Group(u32 number) { return 0x800000 + (number - 0x20) * 0x8000; }
	constexpr u32 PictureAt(u32 number, u32 i) { return Group(number) + 0x1000 + i * 0x40; }
	constexpr u32 Palette(u32 number, u32 i) { return Group(number) + 0x1000 + PICTURES_IN_GROUP * 0x40 + i * 0x40; }

	/// The game's compression, with a step of each kind wherever it fits.
	std::vector<u8> Squeeze(const std::vector<u8>& bytes)
	{
		std::vector<u8> out;
		size_t flags = 0;
		u32 steps = 8;
		for (size_t i = 0; i < bytes.size();)
		{
			if (steps == 8)
			{
				flags = out.size();
				out.push_back(0);
				steps = 0;
			}
			size_t run = 1, again = 0, back = 0;
			while (i + run < bytes.size() && bytes[i + run] == bytes[i] && run < 16 + 0xfff)
				run++;
			for (const size_t b : {size_t(4), size_t(64), size_t(2048)})
			{
				size_t n = 0;
				while (b <= i && i + n < bytes.size() && bytes[i + n] == bytes[i + n - b] && n < 18)
					n++;
				if (n > again)
				{
					again = n;
					back = b;
				}
			}
			if (run >= 16)
			{
				out[flags] |= 0x80 >> steps;
				out.push_back(0);
				out.push_back(static_cast<u8>((run - 16) >> 8));
				out.push_back(static_cast<u8>(run - 16));
				out.push_back(bytes[i]);
				i += run;
			}
			else if (again >= 3)
			{
				out[flags] |= 0x80 >> steps;
				out.push_back(static_cast<u8>(back >> 4));
				out.push_back(static_cast<u8>(back << 4 | (again - 3)));
				i += again;
			}
			else
				out.push_back(bytes[i++]);
			steps++;
		}
		out.resize(out.size() + 16);
		return out;
	}

	/// Squares of 16 pixels in 15 colours: long runs for the compression, and in every other row of them also stripes, which come again.
	int Squares(int x, int y, int) { return y / 16 % 2 && x % 16 < 3 ? (x + y) % 4 + 1 : (x / 16 + y / 16 * 3) % 15 + 1; }

	void PutPicture(GuestMemory& mem, u32 at, u32 pixels, u32 palette, u16 size, u8 form, u32 bytes, bool squeezed)
	{
		mem.Put(at, pixels);
		mem.Put(at + 4, palette);
		mem.Put(at + 0xc, bytes / 16);
		mem.Put<u16>(at + 0x28, size / 2);
		mem.Put<u16>(at + 0x2a, size / 2);
		mem.Put<u8>(at + 0x2d, squeezed ? 0x80 : 0);
		mem.Put(at + 0x2e, form);
	}

	/// All groups with the same squares in every picture. The colours say which picture of which group it is.
	GuestMemory WithPictures(s32 mode = OUTRUN_SCORE)
	{
		GuestMemory mem = Driving(mode);
		const std::unique_ptr<GSLocalMemory> gs = std::make_unique<GSLocalMemory>();
		const std::vector<u8> plain = UploadPixels(*gs, 256, 256, 4, Squares), squeezed = Squeeze(plain);
		std::copy(squeezed.begin(), squeezed.end(), &mem.Bytes()[SQUEEZED]);
		for (const u32 number : GROUP_NUMBERS)
		{
			mem.Put<u32>(GROUPS + number * 0x20, 2);
			mem.Put(GROUPS + number * 0x20 + 4, Group(number));
			mem.Put(GROUPS + number * 0x20 + 8, Group(number) + 0x100);
			mem.Put(Group(number) + 8, PICTURES_IN_GROUP);
			for (u32 i = 0; i < PICTURES_IN_GROUP; i++)
			{
				mem.Put(Group(number) + 0x100 + i * 4, PictureAt(number, i));
				PutPicture(mem, PictureAt(number, i), SQUEEZED, Palette(number, i), 256, 0x14, static_cast<u32>(plain.size()), true);
				for (u32 c = 1; c < 16; c++)
					mem.Put(Palette(number, i) + c * 4, 0x80000000 | c << 20 | i << 8 | number);
			}
		}
		const std::vector<u8> dial = UploadPixels(*gs, 128, 128, 8, [](int x, int y, int) { return 64 + x / 16 + y / 16 * 8; }), colours = LinearPalette(8);
		std::copy(dial.begin(), dial.end(), &mem.Bytes()[DIAL]);
		std::copy(colours.begin(), colours.end(), &mem.Bytes()[DIAL_PALETTE]);
		PutPicture(mem, PictureAt(0x26, 0), DIAL, DIAL_PALETTE, 128, 0x13, static_cast<u32>(dial.size()), false);
		mem.Put<u32>(DIALS + 4 * 4, 0x260000);
		return mem;
	}

	std::vector<Picture> Pictures(const GuestMemory& mem, Game game = GAME)
	{
		std::vector<Snapshot> shots = TexturesInMemory(game, AllParts(game));
		CaptureMain(shots, mem.Bytes());
		Collector collector;
		PublishTextures(shots, collector.Sink());
		return collector.pictures;
	}

	const Picture* Find(const std::vector<Picture>& pictures, std::string_view name)
	{
		const auto found = std::find_if(pictures.begin(), pictures.end(), [&](const Picture& p) { return p.name == name; });
		return found == pictures.end() ? nullptr : &*found;
	}

	/// The colour of (x, y) in one of these pictures.
	u32 Colour(u32 number, u32 i, int x, int y) { return 0xff000000 | number << 16 | i << 8 | Squares(x, y, 4) << 4; }

	constexpr std::string_view ALL_PICTURES[] = {"road", "large", "speed", "slipstream", "small", "words", "names", "passengers", "dial"};
} // namespace

TEST(GamePanels, OutRun2006ReadsTheDrive)
{
	GuestMemory mem = Driving();
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Event], OUTRUN_SCORE);
	EXPECT_EQ(f[Speed], 184);
	EXPECT_EQ(f[Miles], 0);
	EXPECT_EQ(f[Gear], 5);
	EXPECT_EQ(f[DialEnd], 5);
	EXPECT_EQ(f[Revs], 5459);
	EXPECT_EQ(f[TimeLeft], 54);
	EXPECT_EQ(f[LapTime], 45083);
	EXPECT_EQ(f[Score], 23020);
	EXPECT_EQ(f[AimCount], -1);
	EXPECT_EQ(f[Aim], -1);
	EXPECT_EQ(f[Orbs], -1);
	EXPECT_EQ(f[Pilot], -1);
	EXPECT_EQ(f[Covered], -1);
	EXPECT_EQ(f[Foe], -1);
	EXPECT_EQ(f[Turbo], 0);
	mem.Put<u32>(0x5d5da0, 1000);
	EXPECT_EQ(mem.Read(GAME)[Covered], -1) << "only a race has a line to the goal";
	mem.Put<u32>(0x588744, 1);
	mem.Put<u32>(KIND + 0x10a0, 6);
	mem.Put<u32>(Car(0) + 0x208, 0);
	mem.Put<u32>(Car(0) + 0x20c, 10400);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Miles], 1);
	EXPECT_EQ(f[Speed], 114);
	EXPECT_EQ(f[DialEnd], 6);
	EXPECT_EQ(f[Gear], 1) << "as the game's display has it";
	EXPECT_EQ(f[Revs], 10000);
	// The clock rounds, and stands still behind the goal.
	mem.Put<u32>(0x5c5f44, 60 * 54 - 10);
	EXPECT_EQ(mem.Read(GAME)[TimeLeft], 53);
	mem.Put<u32>(0x5c5f44, 0);
	EXPECT_EQ(mem.Read(GAME)[TimeLeft], 0);
	mem.Put<s32>(0x5c5f48, -1);
	EXPECT_EQ(mem.Read(GAME)[LapTime], 0);
	mem.Put<u32>(0x5c5f9c, 1);
	mem.Put<u32>(0x5c60a4, 304567);
	EXPECT_EQ(mem.Read(GAME)[LapTime], 304567);
}

TEST(OutRun2006, TheScoreIsTheOneThatTheGameShows)
{
	constexpr u32 DRIVEN = 0x5a3d24, BONUSES = 0x5a3d40, BONUS_SIZE = 0x24;
	GuestMemory mem = Driving();
	mem.Put(DRIVEN, 5.9f);
	EXPECT_EQ(mem.Read(GAME)[Score], 23025);
	mem.Put(DRIVEN, 38.2f);
	EXPECT_EQ(mem.Read(GAME)[Score], 23028) << "only the last digit";
	mem.Put<s32>(BONUSES, 1500);
	EXPECT_EQ(mem.Read(GAME)[Score], 23028) << "one that has arrived";
	mem.Put<s32>(BONUSES + 4, 1);
	EXPECT_EQ(mem.Read(GAME)[Score], 21528) << "one that is on its way";
	mem.Put<s32>(BONUSES + 9 * BONUS_SIZE, 7500);
	mem.Put<s32>(BONUSES + 9 * BONUS_SIZE + 4, 30);
	mem.Put<s32>(BONUSES + 10 * BONUS_SIZE, 100);
	mem.Put<s32>(BONUSES + 10 * BONUS_SIZE + 4, 30);
	EXPECT_EQ(mem.Read(GAME)[Score], 14028) << "there are ten of them";
	for (u32 i = 0; i < 10; i++)
	{
		mem.Put<s32>(BONUSES + i * BONUS_SIZE, 0x7fffffff);
		mem.Put<s32>(BONUSES + i * BONUS_SIZE + 4, 1);
	}
	EXPECT_EQ(mem.Read(GAME)[Score], 0);
	mem = Driving();
	for (const u32 wild : {0x7fc00000u, 0x7f800000u, 0xc0f00000u, 0x7fffffffu})
	{
		mem.Put(DRIVEN, wild);
		EXPECT_EQ(mem.Read(GAME)[Score], 23020) << std::hex << wild;
	}
	mem.Put<s32>(0x5a3a18, -5);
	EXPECT_EQ(mem.Read(GAME)[Score], 0) << "-1 would say that there is none";
	mem.Put<s32>(0x5a3a18, 0x7fffffff);
	mem.Put(DRIVEN, 5.9f);
	EXPECT_EQ(mem.Read(GAME)[Score], 100000004);
}

TEST(GamePanels, OutRun2006ReadsTheTimesOfATrial)
{
	GuestMemory mem = Driving(OUTRUN_TRIAL);
	mem.Put<u32>(Car(0) + 0x68, 4);
	mem.Put<s32>(0x5c5f4c, 725);
	for (s32 i = 0; i < 6; i++)
		mem.Put<s32>(0x5c5f58 + i * 4, 80000 + i);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Score], -1);
	EXPECT_EQ(f[Orbs], -1);
	const s32 times[] = {80000, 80001, 12043, OUTRUN_UNKNOWN, OUTRUN_UNKNOWN};
	for (u32 i = 0; i < OUTRUN_WAY; i++)
		EXPECT_EQ(f[Points + OUTRUN_WON + i], times[i]) << i;
	mem.Put<s32>(0x5c5f58, -1);
	EXPECT_EQ(mem.Read(GAME)[Points + OUTRUN_WON], 0);
	mem.Put<u32>(Stage(4) + 8, 11);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Lap], 12);
	EXPECT_EQ(f[Points + OUTRUN_WON + 3], 80003);
	EXPECT_EQ(f[Points + OUTRUN_WON + OUTRUN_WAY], 0) << "no more than there is room for";
}

TEST(GamePanels, OutRun2006KnowsTheSlipstream)
{
	GuestMemory mem = Driving();
	mem.Put(Car(0) + 0xe68, 0.19f);
	EXPECT_EQ(mem.Read(GAME)[Turbo], 1);
	mem.Put<s16>(Car(0) + 0x162, -1501);
	EXPECT_EQ(mem.Read(GAME)[Turbo], 0) << "he slides";
	mem.Put<s16>(Car(0) + 0x162, 0);
	mem.Put(Car(0) + 0xe68, 0.17f);
	EXPECT_EQ(mem.Read(GAME)[Turbo], 0);
}

TEST(GamePanels, OutRun2006ReadsTheCourse)
{
	GuestMemory mem = Driving();
	mem.Put<u32>(Car(0) + 0x68, 4);
	mem.Put<s32>(VISITED + 4, 1);
	mem.Put<s32>(VISITED + 8, 4);
	mem.Put<s32>(VISITED + 12, -1);
	mem.Put<s32>(VISITED + 16, 9);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Laps], 15);
	EXPECT_EQ(f[Room], 4);
	EXPECT_EQ(f[Lap], 3);
	const auto stage = [&](u32 i) { return f[Points + OUTRUN_COURSE + i]; };
	EXPECT_EQ(stage(0), 0 | 0 << 5 | 0 << 9 | 1 << 13 | 2 << 17 | 1 << 21);
	EXPECT_EQ(stage(1), 2 | 1 << 5 | 0 << 9 | 3 << 13 | 4 << 17 | 1 << 21);
	EXPECT_EQ(stage(2), 4 | 1 << 5 | 1 << 9 | 4 << 13 | 5 << 17);
	EXPECT_EQ(stage(4), 8 | 2 << 5 | 1 << 9 | 7 << 13 | 8 << 17 | 1 << 21);
	EXPECT_EQ(stage(9), 18 | 3 << 5 | 3 << 9 | 13 << 13 | 14 << 17) << "after the end of the list";
	EXPECT_EQ(stage(14), 28 | 4 << 5 | 4 << 9 | 15 << 13 | 15 << 17) << "nothing follows";
	mem.Put<s32>(VISITED, -1);
	f = mem.Read(GAME);
	EXPECT_EQ(stage(4) >> 21, 1) << "where he is he has been";
	EXPECT_EQ(stage(0) >> 21, 0);

	mem.Put<u32>(Stage(1) + 0x24, 0);
	mem.Put<u32>(Stage(1) + 0x28, 40);
	mem.Put<u32>(Stage(2) + 0x1c, 66);
	mem.Put<u32>(STAGE_NAMES + 20 * 4, 0x2c0100);
	f = mem.Read(GAME);
	EXPECT_EQ(stage(1) >> 13 & 0xff, 0xff) << "one that does not come next, and one that is not there";
	EXPECT_EQ(stage(2) & 31, 30) << "a kind that has no name";
	EXPECT_EQ(stage(0) & 31, 30) << "a picture that is no name";
	mem.Put<u32>(Stage(1) + 0x28, 16);
	mem.Put<u32>(Stage(16) + 8, 2);
	f = mem.Read(GAME);
	EXPECT_EQ(stage(1) >> 13 & 0xff, 0xff) << "one beyond the end of the list";

	const std::pair<u32, u32> without[] = {{STAGE_LIST, 0}, {STAGE_COUNT, 0}, {STAGE_COUNT, 16}, {Car(0) + 0x68, 15}, {Car(0) + 0x68, ~0u},
		{Stage(0) + 4, 1}, {Stage(0) + 8, 15}, {Stage(0) + 0xc, 15}};
	for (const auto& [address, value] : without)
	{
		GuestMemory none = Driving();
		none.Put<u32>(Stage(15) + 4, 15);
		none.Put(address, value);
		f = none.Read(GAME);
		EXPECT_EQ(f[Valid], 1) << std::hex << address;
		EXPECT_EQ(f[Laps], 0) << std::hex << address;
	}
}

TEST(GamePanels, OutRun2006HasHimOnTheRoad)
{
	GuestMemory mem = Driving();
	Frame f = mem.Read(GAME);
	EXPECT_NE(f[Scene], 0);
	EXPECT_EQ(f[Facing], 90);
	EXPECT_EQ(static_cast<u32>(f[Points + OUTRUN_CARS]), 32768u << 16);
	EXPECT_EQ(f[Cars], 1);
	mem.Put<u16>(Car(0) + 0x64, 75);
	Frame later = mem.Read(GAME);
	EXPECT_EQ(later[Points + OUTRUN_CARS], static_cast<s32>(65535u << 16 | 32768u));
	EXPECT_EQ(later[Facing], 180);
	EXPECT_EQ(later[Scene], f[Scene]);
	mem.Put<u16>(Car(0) + 0x64, 60000);
	later = mem.Read(GAME);
	EXPECT_EQ(later[Points + OUTRUN_CARS], -1) << "no further than the end";
	EXPECT_EQ(later[Facing], 180);
	mem.Put<u8>(Car(0) + 0x11, 1);
	EXPECT_NE(mem.Read(GAME)[Scene], f[Scene]) << "another dial";
	mem.Put<u8>(Car(0) + 0x11, 4);
	mem.Put(POINTS + 0x3c + 32 * 16, -140.0f);
	EXPECT_NE(mem.Read(GAME)[Scene], f[Scene]) << "another road";

	const std::pair<u32, u32> without[] = {{ROAD, 0}, {POINTS, 2}, {POINTS + 0x38, 49}, {POINTS + 0x38, 100000}, {POINTS + 0x14, 7},
		{POINTS + 0x3c + 5 * 16, 0x7fc00000}, {POINTS + 0x3c + 7 * 16 + 8, 0x7f000000}, {POINTS + 4, 0}, {Car(0) + 0x5c, 2}, {Car(0) + 0x5c, 1}};
	for (const auto& [address, value] : without)
	{
		GuestMemory none = Driving();
		none.Put(address, value);
		f = none.Read(GAME);
		EXPECT_EQ(f[Valid], 1) << std::hex << address;
		EXPECT_EQ(f[Scene], 0) << std::hex << address;
	}
	GuestMemory point = Driving();
	for (u32 i = 0; i < ROAD_LENGTH; i++)
	{
		point.Put(POINTS + 0x3c + i * 16, 1.0f);
		point.Put(POINTS + 0x3c + i * 16 + 8, 1.0f);
	}
	EXPECT_EQ(point.Read(GAME)[Scene], 0) << "a road without a length";
	for (const auto& [count, there] : {std::pair<u32, bool>{49, false}, {50, true}, {2000, true}, {2001, false}})
	{
		GuestMemory road = Driving();
		road.Put(POINTS + 0x38, count);
		road.Put(POINTS + 0x14, count - 1);
		EXPECT_EQ(road.Read(GAME)[Scene] != 0, there) << count;
	}
	GuestMemory south = Driving();
	for (u32 i = 0; i < ROAD_LENGTH; i++)
	{
		south.Put(POINTS + 0x3c + i * 16, 5.0f);
		south.Put(POINTS + 0x3c + i * 16 + 8, 8 * static_cast<float>(i));
	}
	EXPECT_EQ(south.Read(GAME)[Points + OUTRUN_CARS], static_cast<s32>(32768u << 16 | 16384u)) << "one that goes only south is in the middle";
}

TEST(GamePanels, OutRun2006ShowsTheChoiceUntilTheCarTakesABranch)
{
	GuestMemory mem = AtTheFork();
	constexpr u32 choosing = Points + 26;
	mem.Put<u32>(Car(0) + 0x5c, 0);
	mem.Put<u32>(Car(0) + 0x60, 0);
	mem.Put<u16>(Car(0) + 0x64, ROAD_LENGTH - 41);
	EXPECT_EQ(mem.Read(GAME)[choosing], 0);
	mem.Put<u16>(Car(0) + 0x64, ROAD_LENGTH - 40);
	EXPECT_EQ(mem.Read(GAME)[choosing], 1);
	// Alpine changes the road one frame before it sets the undecided branch.
	mem.Put<u32>(Car(0) + 0x5c, 1);
	mem.Put<u16>(Car(0) + 0x64, 0);
	EXPECT_EQ(mem.Read(GAME)[choosing], 1);
	mem.Put<s32>(Car(0) + 0x60, -1);
	mem.Put<u16>(Car(0) + 0x64, 8);
	EXPECT_EQ(mem.Read(GAME)[choosing], 1);
	for (const u32 way : {100u, 101u})
	{
		mem.Put(Car(0) + 0x60, way);
		EXPECT_EQ(mem.Read(GAME)[choosing], 0);
	}
	mem.Put<s32>(Car(0) + 0x60, -1);
	for (const u32 right : {1u, ~0u})
	{
		mem.Put(Stage(0) + 0x28, right);
		EXPECT_EQ(mem.Read(GAME)[choosing], 0);
	}
}

TEST(GamePanels, OutRun2006USReadsTheAmericanTablesAndChecksEveryCall)
{
	constexpr Game us = Game::OutRun2006US;
	GuestMemory mem = WithPictures();
	auto& bytes = mem.Bytes();
	const auto move = [&](u32 from, u32 to, u32 size) {
		std::memmove(&bytes[to], &bytes[from], size);
		std::fill_n(&bytes[from], std::min(size, to - from), 0);
	};
	move(MODE, 0x443f08, 12);
	move(SHOWS, 0x5a43e8, 0x400);
	move(0x5c5f44, 0x5c6944, 0x200);
	move(CARS, 0x557b08, 4);
	move(CAR_USED, 0x55d940, 1);
	move(ROAD, 0x557868, 8);
	move(STAGE_LIST, 0x35a868, 12);
	move(STAGE_NAMES, 0x369e98, 0x100);
	move(DIALS, 0x405430, 0x80);
	move(GROUPS, 0x524630, 0x900);
	mem.Put<u32>(0x589144, 1);
	const Frame f = mem.Read(us);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Speed], 114);
	EXPECT_EQ(f[TimeLeft], 54);
	EXPECT_EQ(f[Score], 23020);
	EXPECT_EQ(f[Laps], 15);
	EXPECT_EQ(f[Points + 1] & 31, 2);
	EXPECT_NE(f[Scene], 0);
	EXPECT_EQ(mem.Read(GAME)[Valid], 0);
	const auto pictures = Pictures(mem, us);
	for (const auto name : ALL_PICTURES)
		EXPECT_NE(Find(pictures, name), nullptr) << name;
	for (const Call& call : CALLS)
	{
		const u32 word = call.word >= 0x0c060000 ? call.word + 0x14a : call.word;
		mem.Put(call.address + (call.address >= 0x220000 ? 0x5f0 : 0x528), word);
	}
	const auto before = bytes;
	OwnDisplay display;
	ASSERT_TRUE(display.Update(us, bytes, ~0u, false));
	EXPECT_EQ(Memory{bytes}.Read(0x1bdd10), 0u);
	EXPECT_EQ(Memory{bytes}.Read(0x22ad3c), 0u);
	ASSERT_TRUE(display.Update(us, bytes, 0, false));
	EXPECT_EQ(bytes, before);
	mem.Put<u32>(0x22ad3c, 1);
	EXPECT_FALSE(display.Update(us, bytes, ~0u, false));
	EXPECT_EQ(Memory{bytes}.Read(0x1bdd10), 0x0c06f9dau);
}

TEST(GamePanels, OutRun2006HasBothWaysOfAFork)
{
	GuestMemory mem = AtTheFork();
	Frame f = mem.Read(GAME);
	EXPECT_NE(f[Scene], 0);
	EXPECT_NE(f[Scene], Driving().Read(GAME)[Scene]);
	EXPECT_EQ(f[Facing], 45);
	// 960 metres go across, and half of that down in the middle.
	EXPECT_EQ(f[Points + OUTRUN_CARS], static_cast<s32>(36044u << 16 | 45875u));
	mem.Put<u32>(Car(0) + 0x60, 100);
	mem.Put<u16>(Car(0) + 0x64, 500);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Facing], 315);
	EXPECT_EQ(f[Points + OUTRUN_CARS], 16384) << "no further than the end";
	// One who is still on the stage is not on this map.
	mem.Put<u32>(CARS_IN_RACE, 3);
	for (u32 i = 1; i < 3; i++)
	{
		mem.Put(CARS + i * 0x3c, Car(i));
		mem.Put<u8>(CAR_USED + i, 2);
		mem.Put<u16>(Car(i) + 0x260, 25);
		mem.Put<u32>(Car(i) + 0x5c, i - 1);
		mem.Put<u32>(Car(i) + 0x60, 101);
		mem.Put<u16>(Car(i) + 0x64, 100);
	}
	f = mem.Read(GAME);
	EXPECT_EQ(static_cast<u32>(f[Points + OUTRUN_CARS + 1]), 65535u << 16 | 16384);
	EXPECT_EQ(f[Points + OUTRUN_CARS + 2], -1);

	// Where only one stage follows there is only the way that he is on.
	const s32 both = f[Scene];
	mem.Put<s32>(Stage(0) + 0x24, -1);
	f = mem.Read(GAME);
	EXPECT_NE(f[Scene], both);
	EXPECT_EQ(f[Points + OUTRUN_CARS], 0);
	mem.Put<u32>(Car(0) + 0x60, 102);
	EXPECT_EQ(mem.Read(GAME)[Scene], 0) << "a way that is none of the two";
	mem = AtTheFork();
	mem.Put(ROAD + 8, FORK);
	mem.Put<u32>(Car(0) + 0x5c, 2);
	EXPECT_EQ(mem.Read(GAME)[Scene], 0) << "there are only two";
	for (const auto& [address, value] : {std::pair<u32, u32>{FORK, 1}, {FORK + 8, 0}, {FORK + 0x14 + 0x1000 + 0x30, 5}, {ROAD + 4, 0}})
	{
		GuestMemory none = AtTheFork();
		none.Put(address, value);
		EXPECT_EQ(none.Read(GAME)[Scene], 0) << std::hex << address;
	}
}

TEST(GamePanels, OutRun2006ReadsARace)
{
	GuestMemory mem = Racing();
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Aim], OUTRUN_FOR_PLACE);
	EXPECT_EQ(f[Rank], 3);
	EXPECT_EQ(f[Cars], 4);
	EXPECT_EQ(f[Score], -1);
	EXPECT_EQ(f[AimCount], -1);
	EXPECT_EQ(f[Covered], 25);
	EXPECT_EQ(f[Foe], 750);
	EXPECT_EQ(static_cast<u32>(f[Points + OUTRUN_CARS + 1]), 48496u << 16);
	EXPECT_EQ(f[Points + OUTRUN_CARS + 2], 0) << "the game does not mark the one far ahead, but the one behind";
	EXPECT_EQ(f[Points + OUTRUN_CARS + 3], -1);
	mem.Put<u16>(Car(2) + 0x260, 87);
	mem.Put<u16>(Car(2) + 0x64, 50);
	mem.Put<u16>(Car(3) + 0x260, static_cast<u16>(-1));
	mem.Put<u8>(CAR_USED + 1, 1);
	f = mem.Read(GAME);
	EXPECT_EQ(static_cast<u32>(f[Points + OUTRUN_CARS + 1]), 65535u << 16);
	EXPECT_EQ(f[Points + OUTRUN_CARS + 2], -1) << "one is not there, and one is too far behind";
	mem.Put<u16>(Car(0) + 0x260, static_cast<u16>(-3));
	EXPECT_EQ(mem.Read(GAME)[Covered], 0) << "before the start";
	mem.Put<u32>(CARS_IN_RACE, 30);
	EXPECT_EQ(mem.Read(GAME)[Cars], 16);
	for (u32 i = 1; i < 15; i++)
	{
		mem.Put(CARS + i * 0x3c, Car(i));
		mem.Put<u8>(CAR_USED + i, 2);
		mem.Put<u16>(Car(i) + 0x260, 0);
		mem.Put<u16>(Car(i) + 0x64, 10);
	}
	mem.Put<u32>(CARS_IN_RACE, 15);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Cars], 15);
	EXPECT_NE(f[Points + OUTRUN_CARS + 5], -1);
	EXPECT_EQ(f[Points + OUTRUN_WON + OUTRUN_WAY], 0) << "no more cars than there is room for";
	mem.Put<u32>(CARS_IN_RACE, 0);
	EXPECT_EQ(mem.Read(GAME)[Cars], 1);
	mem.Put<u32>(0x5d5da0, 0);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Covered], -1);
	EXPECT_EQ(f[Foe], -1);
	for (const auto& [address, value] : {std::pair<u32, u32>{RIVALS, 0}, {RIVAL, ~0u}, {RIVAL, 16}})
	{
		GuestMemory none = Racing(2);
		none.Put(address, value);
		EXPECT_EQ(none.Read(GAME)[Foe], -1);
		EXPECT_EQ(none.Read(GAME)[AimCount], -1);
		EXPECT_EQ(none.Read(GAME)[Covered], 25);
	}
}

TEST(GamePanels, OutRun2006ReadsWhatARivalHas)
{
	for (const u32 kind : {2u, 3u})
	{
		const Frame f = Racing(kind).Read(GAME);
		EXPECT_EQ(f[Aim], OUTRUN_FOR_POINTS);
		EXPECT_EQ(f[Score], 6984);
		EXPECT_EQ(f[AimCount], 7500);
	}
	GuestMemory mem = Racing(6);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Aim], OUTRUN_FOR_HEARTS);
	EXPECT_EQ(f[Score], 1164);
	EXPECT_EQ(f[AimCount], 1250);
	mem.Put<s32>(0x36f3c0, 6979);
	EXPECT_EQ(mem.Read(GAME)[Score], 1164) << "a part of one is one";
	mem.Put<s32>(0x36f3c0, -20);
	EXPECT_EQ(mem.Read(GAME)[Score], 0);
	EXPECT_EQ(Racing(1).Read(GAME)[Aim], OUTRUN_FOR_PLACE);
	f = Racing(4).Read(GAME);
	EXPECT_EQ(f[Aim], 0);
	EXPECT_EQ(f[Score], -1);
	EXPECT_EQ(f[AimCount], -1);
	EXPECT_EQ(Racing(7).Read(GAME)[Aim], 0);
}

TEST(GamePanels, OutRun2006ReadsTheHearts)
{
	GuestMemory mem = Driving(OUTRUN_HEARTS);
	mem.Put<u32>(Car(0) + 0x68, 4);
	mem.Put<u32>(0x58a534, 12345678);
	for (s32 i = 0; i < 6; i++)
		mem.Put<s32>(0x589b2c + i * 4, 100 + i);
	mem.Put<s32>(0x589b44, -15);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Orbs], 1234);
	EXPECT_EQ(f[Pilot], 1);
	EXPECT_EQ(f[Score], -1);
	const s32 won[] = {100, 101, -15, OUTRUN_UNKNOWN, OUTRUN_UNKNOWN};
	for (u32 i = 0; i < OUTRUN_WAY; i++)
		EXPECT_EQ(f[Points + OUTRUN_WON + i], won[i]) << i;

	mem = Driving(OUTRUN_MISSION);
	mem.Put<s32>(MISSION + 0x1fe8, 321);
	mem.Put<s32>(MISSION + 0x74, 2);
	mem.Put<s32>(MISSION + 0x168, 1);
	mem.Put<s32>(MISSION + 0xfc, 15);
	mem.Put<s32>(MISSION + 0x100, 3);
	mem.Put<s32>(MISSION + 0x104, 4);
	mem.Put<s32>(MISSION + 0x20c + 15 * 0x74, 200);
	mem.Put<s32>(MISSION + 0x20c + 3 * 0x74, 121);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Orbs], 321);
	EXPECT_EQ(f[Pilot], 2);
	EXPECT_EQ(f[Points + OUTRUN_WON], 200);
	EXPECT_EQ(f[Points + OUTRUN_WON + 1], 121);
	EXPECT_EQ(f[Points + OUTRUN_WON + 2], OUTRUN_UNKNOWN) << "he has not been there yet";
	mem.Put<s32>(MISSION + 0x74, 7);
	mem.Put<s32>(MISSION + 0x168, 100);
	mem.Put<u32>(MISSION + 0x100, 64);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Pilot], 2);
	EXPECT_EQ(f[Points + OUTRUN_WON + 1], OUTRUN_UNKNOWN);
	EXPECT_EQ(f[Points + OUTRUN_WON + OUTRUN_WAY], 0) << "no more than there is room for";
	mem.Put<s32>(MISSION + 0x168, -1);
	mem.Put<s32>(MISSION + 0x1fe8, -5);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Points + OUTRUN_WON], OUTRUN_UNKNOWN);
	EXPECT_EQ(f[Orbs], 0) << "-1 would say that hearts do not count";
}

TEST(GamePanels, OutRun2006Rejects)
{
	const GuestMemory good = Driving();
	const auto expect_none = [&](u32 address, u32 value, const char* what) { ExpectRejected(good, GAME, address, value, what); };
	expect_none(STATE, 13, "the countdown");
	expect_none(STATE, 32, "the menus");
	expect_none(STATE, 34, "behind the goal");
	expect_none(SHOWS, 0, "the game does not show its display");
	for (const u32 mode : {0u, 3u, 4u, 8u, 9u, 10u, 32u, 33u, ~0u})
		expect_none(MODE, mode, "another kind of drive");
	expect_none(CARS, 0, "no car");
	expect_none(CARS, 0x02000000, "a car beyond the memory");
	expect_none(CAR_USED, 1, "the car is not in use");
	for (const float value : {NOT_A_NUMBER, -0.5f, 1000.0f})
		ExpectRejected(good, GAME, Car(0) + 0x1f8, value, "the speed");
	for (const u32 value : {~0u, 20001u})
		expect_none(Car(0) + 0x20c, value, "the revs");
	for (const u32 value : {~0u, 8u})
		expect_none(Car(0) + 0x208, value, "the gear");
	for (const u32 value : {~0u, 60001u})
		expect_none(0x5c5f44, value, "the time left");
}

TEST(GamePanels, OutRun2006sDisplayLeavesTheScreenAndComesBack)
{
	const GuestMemory mem = WithDisplay();
	ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());
	const auto word = [](const std::vector<u8>& memory, u32 at) {
		u32 value;
		std::memcpy(&value, &memory[at], sizeof(value));
		return value;
	};
	constexpr u32 all = MAP | SPEED | RANK | CLOCK | TIMES | SCORE | HEARTS;
	for (const u32 items : {all, MAP, SPEED, RANK, CLOCK, TIMES, SCORE, HEARTS, CLOCK | TIMES, CLOCK | TIMES | HEARTS})
	{
		std::vector<u8> memory = mem.Bytes();
		ASSERT_TRUE(OwnDisplay().Update(GAME, memory, items, false));
		for (const Call& call : CALLS)
		{
			const bool goes = (call.items & items) == call.items;
			EXPECT_EQ(word(memory, call.address), goes ? 0 : call.word) << std::hex << call.address;
			std::memcpy(&memory[call.address], &call.word, sizeof(call.word));
		}
		EXPECT_EQ(memory, mem.Bytes()) << "and nothing else";
	}
}

TEST(GamePanels, OutRun2006sDisplayComesBackInAStateThatWasSavedWithoutIt)
{
	const GuestMemory mem = WithDisplay();
	std::vector<u8> memory = mem.Bytes();
	OwnDisplay display;
	ASSERT_TRUE(display.Update(GAME, memory, ~0u, false));
	OwnDisplay loaded = AfterLoading();
	EXPECT_TRUE(loaded.Update(GAME, memory, 0, false));
	EXPECT_EQ(memory, mem.Bytes());
	for (const u32 found_by : {MODE, STATE, SHOWS, CARS, RACE})
		ExpectItemsComeBackWithout(GAME, memory, found_by, 0);
}

TEST(GamePanels, OutRun2006sDisplayStaysWhereItIsNotKnown)
{
	for (const Call& call : CALLS)
	{
		GuestMemory mem = WithDisplay();
		mem.Put(call.address, call.word + 1);
		const std::vector<u8> before = mem.Bytes();
		EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ~0u, false)) << std::hex << call.address;
		EXPECT_EQ(mem.Bytes(), before) << std::hex << call.address;
	}
	GuestMemory mem = WithDisplay();
	EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ~0u, true)) << "in hardcore mode";
	mem.Put<u32>(STATE, 32);
	EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ~0u, false)) << "in the menus";
}

TEST(GamePanelArt, DrawsTheRoadOfOutRun2006)
{
	const std::vector<Picture> found = Pictures(Driving());
	const Picture* road = Find(found, "road");
	ASSERT_TRUE(road);
	ASSERT_GE(road->pixels.size(), ROAD_LENGTH * 4);
	const auto number = [&](u32 i) {
		const u32 bits = road->pixels[2 * i] << 16 | (road->pixels[2 * i + 1] & 0xffff);
		float value;
		std::memcpy(&value, &bits, sizeof(bits));
		return value;
	};
	const std::pair<u32, std::array<float, 2>> points[] = {{0, {0.0f, 0.0f}}, {25, {0.5f, 0.0f}}, {50, {1.0f, 0.0f}}, {75, {1.0f, 0.5f}}, {100, {1.0f, 1.0f}}};
	for (const auto& [i, place] : points)
	{
		EXPECT_NEAR(number(2 * i), place[0], 1e-5) << i;
		EXPECT_NEAR(number(2 * i + 1), place[1], 1e-5) << i;
	}
	GuestMemory none = Driving();
	none.Put(ROAD, 0);
	EXPECT_FALSE(Find(Pictures(none), "road"));
	none = Driving();
	none.Put(CARS, 0);
	EXPECT_FALSE(Find(Pictures(none), "road"));

	const std::vector<Picture> fork = Pictures(AtTheFork());
	road = Find(fork, "road");
	ASSERT_TRUE(road);
	ASSERT_GE(road->pixels.size(), (2 * ROAD_LENGTH + 1) * 4);
	const std::pair<u32, std::array<float, 2>> ways[] = {{0, {0.5f, 0.75f}}, {100, {0.0f, 0.25f}}, {101, {-1.0f, -1.0f}}, {102, {0.5f, 0.75f}}, {202, {1.0f, 0.25f}}};
	for (const auto& [i, place] : ways)
	{
		EXPECT_NEAR(number(2 * i), place[0], 1e-5) << i;
		EXPECT_NEAR(number(2 * i + 1), place[1], 1e-5) << i;
	}
}

TEST(GamePanelArt, TakesTheLettersOfOutRun2006)
{
	const std::vector<Picture> found = Pictures(WithPictures());
	const auto expect = [&](std::string_view name, int width, int height, int x, int y, u32 colour) {
		SCOPED_TRACE(testing::Message() << name << " " << x << "," << y);
		const Picture* p = Find(found, name);
		ASSERT_TRUE(p);
		ASSERT_EQ(p->width, width);
		ASSERT_EQ(p->height, height);
		EXPECT_EQ(p->pixels[y * width + x], colour);
	};
	// The middle of a pixel in the middle of one of the squares, in the first cell, in one of the next picture and in the last.
	expect("large", 5 * 174, 2 * 180, 14 * 3 + 1, 8 * 3 + 1, Colour(0x2c, 8, 72, 8));
	expect("large", 5 * 174, 2 * 180, (2 * 58 + 14) * 3 + 1, 24 * 3 + 1, Colour(0x2c, 9, 72, 24));
	expect("large", 5 * 174, 2 * 180, (4 * 58 + 8) * 3 + 1, (60 + 40) * 3 + 1, Colour(0x2c, 7, 8, 40));
	expect("speed", 5 * 136, 2 * 136, 4 * 4 + 2, 4 * 4 + 2, Colour(0x2c, 0x11, 72, 72));
	expect("speed", 5 * 136, 2 * 136, (4 * 34 + 8) * 4 + 2, (34 + 8) * 4 + 2, Colour(0x2c, 0x10, 8, 8));
	expect("slipstream", 5 * 136, 2 * 136, 4 * 4 + 2, 4 * 4 + 2, Colour(0x2c, 0xf, 72, 72));
	expect("slipstream", 5 * 136, 2 * 136, (2 * 34 + 4) * 4 + 2, (34 + 8) * 4 + 2, Colour(0x2c, 0xe, 72, 8));
	expect("small", 6 * 72, 2 * 72, 16 * 3 + 1, 8 * 3 + 1, Colour(0x2c, 5, 88, 56));
	expect("small", 6 * 72, 2 * 72, (4 * 24 + 16) * 3 + 1, (24 + 8) * 3 + 1, Colour(0x2c, 5, 88, 8));
	expect("words", 3 * 300, 6 * 128, 8 * 2 + 1, 6 * 2 + 1, Colour(0x2c, 0x4d, 8, 40));
	expect("words", 3 * 300, 6 * 128, (150 + 8) * 2 + 1, (64 + 8) * 2 + 1, Colour(0x2b, 0x59, 8, 8));
	expect("words", 3 * 300, 6 * 128, (300 + 8) * 2 + 1, (4 * 64 + 8) * 2 + 1, Colour(0x2c, 0x30, 8, 8));
	expect("words", 3 * 300, 6 * 128, 8 * 2 + 1, (5 * 64 + 8) * 2 + 1, Colour(0x2c, 0x85, 8, 8));
	expect("words", 3 * 300, 6 * 128, (150 + 8) * 2 + 1, (5 * 64 + 12) * 2 + 1, Colour(0x2c, 0x4d, 8, 72));
	expect("words", 3 * 300, 6 * 128, (300 + 8) * 2 + 1, (5 * 64 + 18) * 2 + 1, Colour(0x2c, 0x4d, 88, 104));
	expect("words", 3 * 300, 6 * 128, 148 * 2 + 1, 6 * 2 + 1, 0x00ffffff);
	expect("names", 3 * 252, 10 * 76, 8 * 2 + 1, 12 * 2 + 1, Colour(0x2c, 0x5e, 8, 88));
	expect("names", 3 * 252, 10 * 76, (2 * 126 + 8) * 2 + 1, (5 * 38 + 8) * 2 + 1, Colour(0x2c, 0x59, 8, 8));
	expect("passengers", 3 * 252, 252, 10 * 2 + 1, 8 * 2 + 1, Colour(0x46, 0x51, 136, 8));
	expect("passengers", 3 * 252, 252, (126 + 8) * 2 + 1, 8 * 2 + 1, Colour(0x2c, 0x3e, 8, 8));
	expect("passengers", 3 * 252, 252, (252 + 10) * 2 + 1, 10 * 2 + 1, Colour(0x46, 0x51, 136, 136));
	const Picture* dial = Find(found, "dial");
	ASSERT_TRUE(dial);
	ASSERT_EQ(dial->width, 126 * 3);
	EXPECT_EQ(dial->pixels[(40 * 3 + 1) * dial->width + 24 * 3 + 1] & 0xffffff, ArgbColour(64 + 1 + 2 * 8) & 0xffffff);
}

TEST(GamePanelArt, OutRun2006ReadsTheMenuAlphabet)
{
	GuestMemory mem = Driving();
	constexpr u32 font = 0xa00000, list = font + 0x40, picture = font + 0x80, palette = font + 0xc0;
	mem.Put<u32>(GROUPS, 2);
	mem.Put(GROUPS + 4, font);
	mem.Put(GROUPS + 8, list);
	mem.Put<u32>(font + 8, 4);
	mem.Put(list + 3 * 4, picture);
	const std::unique_ptr<GSLocalMemory> gs = std::make_unique<GSLocalMemory>();
	const auto pixels = UploadPixels(*gs, 512, 256, 4, Squares);
	std::copy(pixels.begin(), pixels.end(), &mem.Bytes()[font + 0x100]);
	PutPicture(mem, picture, font + 0x100, palette, 512, 0x14, static_cast<u32>(pixels.size()), false);
	mem.Put<u16>(picture + 0x2a, 128);
	for (u32 c = 1; c < 16; c++)
		mem.Put(palette + 4 * c, c == 1 ? 0x80000000u : 0x80ffffffu);
	const auto pictures = Pictures(mem);
	const Picture* caps = Find(pictures, "caps");
	ASSERT_TRUE(caps);
	EXPECT_EQ(caps->width, 16 * 66);
	EXPECT_EQ(caps->height, 4 * 78);
	EXPECT_EQ(caps->pixels[(88 * 3 + 1) * caps->width + 344 * 3 + 1], 0xffffffffu);
	EXPECT_EQ(caps->pixels[(8 * 3 + 1) * caps->width + 8 * 3 + 1] >> 24, 0u) << "the shadow stays clear";
}

TEST(GamePanelArt, OutRun2006RejectsAnUnfamiliarMenuPack)
{
	Disc disc;
	auto& description = disc.Add(16, 2048);
	const auto put = [](u8* address, u32 value) { std::memcpy(address, &value, 4); };
	std::memcpy(&description[1], "CD001", 5);
	put(&description[158], 32);
	put(&description[166], 2048);
	auto& root = disc.Add(32, 2048);
	root[0] = 43;
	put(&root[2], 64);
	put(&root[10], 0x800000);
	root[32] = 10;
	std::memcpy(&root[33], "SPRITE.PS2", 10);
	auto& archive = disc.Add(64, 0x800000);
	put(&archive[0], 1);
	put(&archive[16], 0xe259af8c);
	put(&archive[20], 0x100c0);
	put(&archive[24], 6415387);
	Collector collector;
	for (const Game game : {GAME, Game::OutRun2006US})
	{
		EXPECT_NE(AllParts(game) & LASTING_PART, 0u);
		EXPECT_FALSE(PublishDisc(game, disc.Reader(), collector.Sink(), 0, LASTING_PART));
		EXPECT_TRUE(collector.pictures.empty());
	}
}

TEST(GamePanelArt, FollowsAPictureOfOutRun2006ThatTheGameHasExpanded)
{
	GuestMemory mem = WithPictures();
	const u32 at = PictureAt(0x2c, 8);
	mem.Put(SLOTS, SLOTS_AT);
	mem.Put(SLOTS_AT + 3 * 16 + 4, SQUEEZED);
	mem.Put<u32>(at, 0x900000);
	mem.Put<u8>(at + 0x2d, 0);
	mem.Put<u8>(at + 0x37, 3);
	const std::vector<Picture> found = Pictures(mem);
	const Picture* large = Find(found, "large");
	ASSERT_TRUE(large);
	EXPECT_EQ(large->pixels[(8 * 3 + 1) * large->width + 14 * 3 + 1], Colour(0x2c, 8, 72, 8));
}

TEST(GamePanelArt, HasNoPicturesOfOutRun2006ThatAreNotThere)
{
	const auto names = [](const GuestMemory& mem) {
		std::vector<std::string> found;
		for (const Picture& p : Pictures(mem))
			found.push_back(p.name);
		return found;
	};
	// One of them stands for all, since they are found in the same way.
	GuestMemory good = WithPictures();
	for (const u32 number : {0x2bu, 0x2cu, 0x46u})
		good.Put<u32>(GROUPS + number * 0x20, 1);
	ASSERT_EQ(names(good), (std::vector<std::string>{"road", "dial"}));
	const auto expect_none = [&](u32 address, auto value) {
		GuestMemory bad = good;
		bad.Put(address, value);
		EXPECT_EQ(names(bad), std::vector<std::string>{"road"}) << std::hex << address << " " << value;
	};
	const u32 dial = PictureAt(0x26, 0);
	expect_none(GROUPS + 0x26 * 0x20, 1u);
	expect_none(GROUPS + 0x26 * 0x20 + 4, 0u);
	expect_none(GROUPS + 0x26 * 0x20 + 8, 0u);
	expect_none(Group(0x26) + 8, 0u);
	expect_none(Group(0x26) + 0x100, 0u);
	expect_none(dial, 0x01fff000u);
	expect_none(dial, 0x40u);
	expect_none(dial + 4, 0x01ffff00u);
	expect_none(dial + 0xc, 0u);
	expect_none(dial + 0xc, 0x10000u);
	expect_none(dial + 0x28, u16(96));
	expect_none(dial + 0x2a, u16(1024));
	expect_none(dial + 0xc, 0xfffffffu);
	GuestMemory other = good;
	other.Put(dial + 0xc, 512);
	other.Put(dial + 0x2e, u8(0)); // a kind that is no picture with a palette
	EXPECT_EQ(names(other), std::vector<std::string>{"road"});
	expect_none(DIALS + 4 * 4, 0x4b0000u);
	expect_none(DIALS + 4 * 4, 0x1f0000u);
	expect_none(Car(0) + 0x11, u8(12));

	GuestMemory bad = WithPictures();
	bad.Put(SQUEEZED, u32(0xffffff80)); // a stream that says it goes on before its own beginning
	EXPECT_EQ(names(bad), (std::vector<std::string>{"road", "dial"}));
	// Without one of its groups the rest of a picture still shows.
	bad = WithPictures();
	bad.Put(GROUPS + 0x46 * 0x20, 0u);
	EXPECT_EQ(names(bad).size(), std::size(ALL_PICTURES));
	bad.Put(CARS, 0u);
	EXPECT_EQ(names(bad).size(), std::size(ALL_PICTURES) - 2) << "neither a road nor a dial";
}

TEST(GamePanelArt, SurvivesAnythingInOutRun2006)
{
	const GuestMemory good = WithPictures(OUTRUN_MISSION);
	u32 random = 1;
	const auto next = [&]() {
		random = random * 1664525 + 1013904223;
		return random >> 8;
	};
	const std::pair<u32, u32> places[] = {{GROUPS + 0x2b * 0x20, 0x40}, {GROUPS + 0x26 * 0x20, 0x20}, {Group(0x26) + 0x100, 4}, {PictureAt(0x26, 0), 0x40},
		{PictureAt(0x2c, 8), 0x40}, {PictureAt(0x2c, 5), 0x40}, {SQUEEZED, 0x4000}, {ROAD, 4}, {POINTS, 0x100}, {STAGE_LIST, 0xc}, {STAGE, 0x700}, {CARS, 4},
		{Car(0), 0x300}, {MISSION, 0x400}, {STAGE_NAMES, 0x100}, {VISITED, 0x40}, {DIALS, 0x30}};
	for (int round = 0; round < 50; round++)
	{
		GuestMemory mem = good;
		for (int n = 0; n <= round / 15; n++)
		{
			const auto& [start, size] = places[(round + n) % std::size(places)];
			mem.Put(start + next() % (size / 4) * 4, round % 3 ? next() * 257 : next() % 0x02000000);
		}
		Pictures(mem);
		mem.Read(GAME);
	}
}

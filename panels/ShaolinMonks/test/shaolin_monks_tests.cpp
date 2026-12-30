// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The panel of Mortal Kombat: Shaolin Monks.

#include "panels/ShaolinMonks/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string_view>
#include <vector>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::ShaolinMonks;
	constexpr u32 IN_FILM = 0x4d8c1c, IN_LEVEL = 0x4d8c20, IN_MENU = 0x4c49e8, IN_THE_LIGHT = 0x51326c, HEIGHT = 0x4bbc14;
	constexpr u32 GAUGES_ON = 0x4eba14, GAUGES_HIDDEN = 0x4eba18, GAUGES_WAIT = 0x4f4ba4;
	constexpr u32 PROGRESS = 0x500000, BARS = 0x501000, MOVES = PROGRESS + 0x1c4, RESULTS = PROGRESS + 0x4ba0;
	constexpr u32 ENERGY = 0x5cce30, FOUND = 0x5c3c9c, FOUND_COUNT = 0x5c42dc, TAKEN = 0x5d8280, ROOMS = 0x579c60;
	constexpr u32 FIGHTER = 0x510000, BODY = 0x520000, SECOND = 0x8000; // from the first's to the second's
	constexpr u32 MAP = 0x5d16d0, MAP_ABOUT = 0x530000, MAP_PICTURE = 0x531000, MANAGER = 0x532000, TEXTURES = 0x540000, THINGS = 0x533000;
	constexpr u32 MAP_NUMBER = 5, MAP_TEXTURE = TEXTURES + MAP_NUMBER * 0x430;

	/// Liu Kang with 150 of 400 of health.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put<u32>(IN_LEVEL, 1);
		mem.Put<u32>(GAUGES_ON, 1);
		mem.Put<u32>(IN_THE_LIGHT, 1);
		mem.Put<u32>(0x6fb478, BARS);
		mem.Put<u8>(BARS + 0x70, 1);
		mem.Put(HEIGHT, 32.0f);
		mem.Put<u32>(0x4d8b80, PROGRESS);
		mem.Put<u32>(PROGRESS + 0x90, 1);
		mem.Put<u32>(PROGRESS + 0x94, 400);
		for (u32 i = 0; i < 2; i++)
		{
			mem.Put<u32>(i ? 0x67c5b4 : 0x67c5a8, FIGHTER + i * SECOND);
			mem.Put<u32>(FIGHTER + i * SECOND + 0x68, i + 1);
			mem.Put<s16>(FIGHTER + i * SECOND + 0x1e0e, i);
			mem.Put<u32>(i ? 0x6826ac : 0x6826a8, BODY + i * SECOND);
			mem.Put<s32>(BODY + i * SECOND + 0x398, i ? 1280 : 150);
			mem.Put(ENERGY + i * 0x24, i ? 30.0f : 75.0f);
		}
		mem.Put(RESULTS + 0x18, 530.0f);
		mem.Put<u32>(RESULTS + 0x40, 2);
		mem.Put<s32>(RESULTS + 4, 2680);
		mem.Put<s32>(RESULTS + 8, 35);
		for (u32 i = 0; i < 4; i++)
			mem.Put<u8>(MOVES + i, i + 1);
		mem.Put<u8>(MOVES + 13, 1);
		mem.Put<u8>(MOVES + 16, 1);
		for (u32 i = 0; i < 130 * 30; i++)
			mem.Put<u8>(ROOMS + i, 0xff);
		return mem;
	}

	void PutMapTexture(GuestMemory& mem, u32 number = MAP_NUMBER)
	{
		const u32 texture = TEXTURES + number * 0x430;
		mem.Put<u32>(MAP + 4, 1);
		mem.Put<u32>(MAP + 0x10, MAP_PICTURE);
		mem.Put<u32>(MAP_PICTURE + 0x128, number);
		mem.Put<u32>(0x4efe94, MANAGER);
		mem.Put<u32>(MANAGER + 0x20, TEXTURES);
		mem.Put<u16>(texture + 8, 128);
		mem.Put<u16>(texture + 0xa, 128);
		mem.Put<u16>(texture + 0xc, 0x13);
		mem.Put<u16>(texture + 0x10, 2);
		mem.Put<u16>(texture + 0x12, 0x3000);
		mem.Put<u16>(texture + 0x16, 1);
		mem.Put<u32>(texture + 0x20, 0x2000);
		mem.Put<u32>(texture + 0x240, 850);
	}

	/// 100 of the game's units to a pixel. The place (1000, 2000) is on the pixel (74, 44), so 10 to the east and 20 to the north.
	GuestMemory OnMap()
	{
		GuestMemory mem = Playing();
		PutMapTexture(mem);
		mem.Put<u32>(MAP + 0xc, MAP_ABOUT);
		mem.Put(MAP_ABOUT, 100.0f);
		mem.Put(MAP_ABOUT + 4, 100.0f);
		mem.Put<s32>(MAP_ABOUT + 0xc, 74);
		mem.Put<s32>(MAP_ABOUT + 0x10, 44);
		mem.Put(MAP + 0x50, 1000.0f);
		mem.Put(MAP + 0x58, 2000.0f);
		mem.Put(FIGHTER + 0x80, 1500.0f);
		mem.Put(FIGHTER + 0x88, 1800.0f);
		mem.Put(FIGHTER + 0x94, 1024.0f); // a quarter of a turn
		return mem;
	}

	void PutIcon(GuestMemory& mem, u32 index, u32 kind, float x, float z)
	{
		const u32 icon = MAP + 0xbc + index * 16, thing = THINGS + index * 16;
		mem.Put<u32>(icon, thing);
		mem.Put<u32>(icon + 4, 1);
		mem.Put<u32>(icon + 12, kind);
		mem.Put(thing + 4, x);
		mem.Put(thing + 12, z);
	}

	/// What an item on the map comes to.
	u32 Mark(u32 kind, s32 east, s32 north) { return kind << 28 | (static_cast<u32>(east) & 0x3fff) << 14 | (static_cast<u32>(north) & 0x3fff); }
} // namespace

TEST(ShaolinMonks, EuropeanStoryHasItsOwnMapAndGaugeAddresses)
{
	const Game europe = Identify("SLES-53524", 0x3D02E0BF);
	ASSERT_NE(europe, Game::None);
	EXPECT_EQ(Identify("SLES-53524", 0x455DD546), Game::None);
	GuestMemory mem = OnMap();
	PutIcon(mem, 0, 1, 1300, 2200);
	mem.Put<u32>(FOUND, 0x426);
	mem.Put<u32>(FOUND_COUNT, 1);
	mem.Put<u8>(ROOMS + 2, 0);
	mem.Put<u32>(TAKEN + 12, 1u << 5);
	Frame expected = mem.Read(GAME);
	ASSERT_EQ(expected[Valid], 1);
	ASSERT_EQ(expected[Room], 850);
	ASSERT_EQ(expected[Secrets], 1);
	ASSERT_EQ(expected[Nearby], 1);

	// Different parts of the program moved by different amounts.
	const auto move = [&](u32 from, u32 to, u32 size = 4) {
		auto& bytes = mem.Bytes();
		std::memmove(bytes.data() + to, bytes.data() + from, size);
		std::fill_n(bytes.data() + from, std::min(size, to - from), 0);
	};
	move(IN_LEVEL, 0x4d8f10);
	move(GAUGES_ON, 0x4ebce4);
	move(IN_THE_LIGHT, 0x51353c);
	move(0x6fb478, 0x6fb778);
	move(HEIGHT, 0x4bbe84);
	move(0x4d8b80, 0x4d8e70);
	move(0x67c5a8, 0x67c8a8, 16);
	move(0x6826a8, 0x6829a8, 8);
	move(ENERGY, 0x5cd130, 0x48);
	move(ROOMS, 0x579fb0, 130 * 30);
	move(TAKEN, 0x5d8580, 16);
	move(FOUND, 0x5c3f9c);
	move(FOUND_COUNT, 0x5c45dc);
	move(MAP, 0x5d19d0, 0x2bc);
	move(0x4efe94, 0x4f0164);
	expected[Id] = static_cast<s32>(europe);
	EXPECT_EQ(mem.Read(europe), expected);
	ExpectInvalid(mem, GAME, "the US disc has other addresses");
	ExpectTheReaderDoesNotNotice(europe, mem.Bytes());
	for (u32 at : {0x4d8f0c, 0x4c4c88, 0x4ebce8, 0x4f4e74})
		ExpectRejected<u32>(mem, europe, at, 1, "gauges hidden");
	mem.Put(0x4bbe84, -1000.0f);
	mem.Put(0x4d8e70, 0);
	EXPECT_FALSE(AfterLoading().Update(europe, mem.Bytes(), 0, false)) << "no story record";
}

TEST(ShaolinMonks, ReadsThePlayer)
{
	const Frame f = Playing().Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Members], 1);
	EXPECT_EQ(f[Health], 150);
	EXPECT_EQ(f[Capacity], 400);
	const s32* const one = &f[Points];
	EXPECT_EQ(one[MONKS_WHO], 0);
	EXPECT_EQ(one[MONKS_HAS], 0x94321) << "four levels, the first and the fourth combo";
	EXPECT_EQ(one[MONKS_ENERGY], 75);
	EXPECT_EQ(one[MONKS_RAGE], 530);
	EXPECT_EQ(one[MONKS_RAGE_PARTS], 2);
	EXPECT_EQ(one[MONKS_EXPERIENCE], 2680);
	EXPECT_EQ(one[MONKS_BEST_COMBO], 35);
	EXPECT_EQ(one[MONKS_FIGHTER_SIZE], 0) << "the game has the second one here too, who does not play";
}

TEST(ShaolinMonks, TwoPlayersShareTheirHealth)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(PROGRESS + 0x88, 1);
	mem.Put<s32>(BODY + SECOND + 0x398, 90);
	mem.Put<s16>(FIGHTER + SECOND + 0x1e0e, 0x52);
	mem.Put<s32>(RESULTS + 0x60 + 4, 77);
	mem.Put<u8>(MOVES + 0x1c, 5);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Members], 2);
	EXPECT_EQ(f[Health], 240);
	const s32* const two = &f[Points + MONKS_FIGHTER_SIZE];
	EXPECT_EQ(two[MONKS_WHO], 3);
	EXPECT_EQ(two[MONKS_HAS], 5);
	EXPECT_EQ(two[MONKS_ENERGY], 30);
	EXPECT_EQ(two[MONKS_EXPERIENCE], 77);
	mem.Put<s32>(BODY + SECOND + 0x398, -20);
	EXPECT_EQ(mem.Read(GAME)[Health], 150) << "one of them is down";
	ExpectRejected<u32>(mem, GAME, FIGHTER + SECOND + 0x68, 1, "the second is not the second");
}

TEST(ShaolinMonks, HasNothingToShowOutsideThePlay)
{
	const GuestMemory good = Playing();
	ExpectRejected<u32>(good, GAME, IN_LEVEL, 0, "no level");
	ExpectRejected<u32>(good, GAME, IN_FILM, 1, "a film");
	ExpectRejected<u32>(good, GAME, IN_MENU, 1, "the menu");
	ExpectRejected<u32>(good, GAME, IN_THE_LIGHT, 0, "a defeat, or a way out");
	ExpectRejected<u32>(good, GAME, GAUGES_ON, 0, "the game has its gauges off");
	ExpectRejected<u32>(good, GAME, GAUGES_HIDDEN, 2, "it hides them while it loads");
	ExpectRejected<u32>(good, GAME, GAUGES_WAIT, 1, "the room fades in");
	ExpectRejected<u8>(good, GAME, BARS + 0x70, 0, "a scene");
	ExpectRejected<u32>(good, GAME, 0x6fb478, 0, "nothing for scenes yet");
	ExpectRejected<u32>(good, GAME, PROGRESS + 0x88, 2, "a fight of the two players");
	GuestMemory early = good;
	early.Put<u8>(0x70, 1);
	early.Put<u32>(0x6fb478, 0);
	EXPECT_EQ(early.Read(GAME)[Valid], 0) << "what stands at the address without an object says nothing";
	early = good;
	early.Put<u32>(0x90, 1);
	early.Put<u32>(0x94, 400);
	early.Put<u32>(0x4d8b80, 0);
	EXPECT_EQ(early.Read(GAME)[Valid], 0) << "nor without the progress";
}

TEST(ShaolinMonks, RefusesWildValues)
{
	const GuestMemory good = Playing();
	ExpectRejected<u32>(good, GAME, 0x4d8b80, 0, "no progress");
	ExpectRejected<u32>(good, GAME, 0x67c5a8, 0, "no player");
	ExpectRejected<u32>(good, GAME, 0x6826a8, 0, "no health");
	ExpectRejected<s32>(good, GAME, BODY + 0x398, 401, "more health than he can have");
	ExpectRejected<s32>(good, GAME, BODY + 0x398, -401, "much less than none");
	ExpectRejected<u32>(good, GAME, PROGRESS + 0x90, 0, "no health to have");
	ExpectRejected<u32>(good, GAME, PROGRESS + 0x94, 90000, "far too much");
	ExpectRejected<s16>(good, GAME, FIGHTER + 0x1e0e, 2, "a character the story does not have");
	ExpectRejected<u32>(good, GAME, FIGHTER + 0x68, 0, "not the first player");
	ExpectRejected(good, GAME, ENERGY, 101.0f, "energy");
	ExpectRejected(good, GAME, ENERGY, -1.0f, "less energy than none");
	ExpectRejected(good, GAME, ENERGY, NOT_A_NUMBER, "energy that is no number");
	ExpectRejected(good, GAME, RESULTS + 0x18, 1201.0f, "meter");
	ExpectRejected(good, GAME, RESULTS + 0x18, -1.0f, "less than an empty meter");
	ExpectRejected(good, GAME, RESULTS + 0x18, NOT_A_NUMBER, "a meter that is no number");
	ExpectRejected<u32>(good, GAME, RESULTS + 0x40, 4, "parts of the meter");
	ExpectRejected<s32>(good, GAME, RESULTS + 4, -1, "experience");
	ExpectRejected<s32>(good, GAME, RESULTS + 4, 10000000, "experience");
	ExpectRejected<u8>(good, GAME, MOVES + 2, 6, "the level of a move");
	GuestMemory none = good;
	none.Put<u32>(PROGRESS + 0x90, 0);
	none.Put<s32>(BODY + 0x398, 0);
	EXPECT_EQ(none.Read(GAME)[Valid], 0) << "no health of none";
	GuestMemory down = good;
	down.Put<s32>(BODY + 0x398, -30);
	EXPECT_EQ(down.Read(GAME)[Valid], 1);
	EXPECT_EQ(down.Read(GAME)[Health], 0);
}

TEST(ShaolinMonks, KnowsTheFatalitiesOfItsOwnCharacter)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(FOUND_COUNT, 4);
	const u32 numbers[] = {0x426, 0x432, 0x430, 0x5ee, 0x427}; // the second is Kung Lao's, and the last does not count
	for (u32 i = 0; i < 5; i++)
		mem.Put<u32>(FOUND + i * 4, numbers[i]);
	EXPECT_EQ(mem.Read(GAME)[Points + MONKS_FOUND], 1 | 1 << 10);
	mem.Put<s16>(FIGHTER + 0x1e0e, 1);
	EXPECT_EQ(mem.Read(GAME)[Points + MONKS_FOUND], 1);
	mem.Put<s16>(FIGHTER + 0x1e0e, 0x58);
	EXPECT_EQ(mem.Read(GAME)[Points + MONKS_WHO], 2);
	EXPECT_EQ(mem.Read(GAME)[Points + MONKS_FOUND], 0);
	mem.Put<s16>(FIGHTER + 0x1e0e, 0);
	mem.Put<u32>(FOUND_COUNT, 65);
	EXPECT_EQ(mem.Read(GAME)[Points + MONKS_FOUND], 0) << "a wild count";
}

TEST(ShaolinMonks, CountsTheRoomsWithoutSecretsLeft)
{
	GuestMemory mem = Playing();
	const auto secret = [&](u32 room, u32 kind, u8 number) { mem.Put(ROOMS + room * 30 + 2 + kind, number); };
	const auto take = [&](u32 bit) { mem.Put<u32>(TAKEN + bit / 32 * 4, mem.Read(GAME)[Valid] ? 1u << bit % 32 : 0); };
	secret(0, 0, 3);
	secret(7, 9, 1);
	secret(7, 17, 200);
	secret(129, 27, 254);
	EXPECT_EQ(mem.Read(GAME)[SecretsCap], 3);
	EXPECT_EQ(mem.Read(GAME)[Secrets], 0);
	take(0x65 + 3);
	EXPECT_EQ(mem.Read(GAME)[Secrets], 1);
	take(0xa6 + 1);
	EXPECT_EQ(mem.Read(GAME)[Secrets], 1) << "one of two";
	take(200);
	EXPECT_EQ(mem.Read(GAME)[Secrets], 2);
	take(0x157 + 254);
	EXPECT_EQ(mem.Read(GAME)[Secrets], 3);
}

TEST(ShaolinMonks, PutsHimOnTheMapOfTheRoom)
{
	GuestMemory mem = OnMap();
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Scene], 850);
	EXPECT_EQ(f[Room], 850);
	EXPECT_EQ(f[Points + MONKS_ON_MAP], 1);
	EXPECT_EQ(f[Points + MONKS_EAST], 1500);
	EXPECT_EQ(f[Points + MONKS_NORTH], 1800);
	EXPECT_EQ(f[Points + MONKS_FACING], 270);
	mem.Put(MAP_ABOUT + 8, 90.0f); // the room lies on its side on the map
	const Frame turned = mem.Read(GAME);
	EXPECT_EQ(turned[Points + MONKS_EAST], 1200);
	EXPECT_EQ(turned[Points + MONKS_NORTH], 2500);
	EXPECT_EQ(turned[Points + MONKS_FACING], 180);
	mem = OnMap();
	mem.Put(FIGHTER + 0x80, 20000.0f);
	EXPECT_EQ(mem.Read(GAME)[Points + MONKS_ON_MAP], 0) << "beside the map";
	mem.Put(FIGHTER + 0x80, NOT_A_NUMBER);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	EXPECT_EQ(mem.Read(GAME)[Points + MONKS_ON_MAP], 0);
}

TEST(ShaolinMonks, HasTheIconsOfTheGamesMap)
{
	GuestMemory mem = OnMap();
	PutIcon(mem, 0, 0, 1000, 2000);
	PutIcon(mem, 3, 3, -3000, -1000);
	PutIcon(mem, 4, 1, 90000, 2000); // beside the map
	PutIcon(mem, 5, 4, 1000, 2000); // no icon of the game
	PutIcon(mem, 6, 1, 1000, 2000);
	mem.Put<u32>(MAP + 0xbc + 6 * 16 + 4, 0); // hidden
	PutIcon(mem, 7, 1, 1000, 2000);
	mem.Put<u32>(MAP + 0xbc + 7 * 16, 0); // gone
	PutIcon(mem, 31, 2, 1100, 2100);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Nearby], 3);
	EXPECT_EQ(static_cast<u32>(f[Points + MONKS_MARKS]), Mark(0, 1000, 2000));
	EXPECT_EQ(static_cast<u32>(f[Points + MONKS_MARKS + 1]), Mark(3, -3000, -1000));
	EXPECT_EQ(static_cast<u32>(f[Points + MONKS_MARKS + 2]), Mark(2, 1100, 2100));
	for (u32 i = 0; i < 32; i++)
		PutIcon(mem, i, 1, 1000, 2000);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 32);
	EXPECT_LE(MONKS_MARKS + 32, POINT_COUNT);
}

TEST(ShaolinMonks, ARoomWithoutAMapKeepsTheLastScene)
{
	const GuestMemory good = OnMap();
	EXPECT_EQ(Sample(GAME, good.Bytes(), false, 7)[Scene], 850);
	const auto without = [&](u32 address, u32 value) {
		GuestMemory mem = good;
		mem.Put(address, value);
		const Frame f = Sample(GAME, mem.Bytes(), false, 7);
		EXPECT_EQ(f[Valid], 1) << std::hex << address;
		EXPECT_EQ(f[Room], 0) << std::hex << address;
		EXPECT_EQ(f[Scene], 7) << std::hex << address;
		EXPECT_EQ(f[Points + MONKS_ON_MAP], 0) << std::hex << address;
	};
	without(MAP + 4, 0);
	without(MAP + 0xc, 0);
	without(MAP + 0x10, 0);
	without(MAP_PICTURE + 0x128, 0x141);
	without(MANAGER + 0x20, 0);
	without(MAP_TEXTURE + 8, 0x00400080);
	without(MAP_TEXTURE + 0x14, 0); // not in the memory of the GS
	without(MAP_TEXTURE + 0x240, 0);
	without(MAP_ABOUT, 0);
	without(MAP_ABOUT + 0xc, 4000);
	GuestMemory past = good;
	PutMapTexture(past, 0x141);
	EXPECT_EQ(past.Read(GAME)[Room], 0) << "one more than the game has";
	past = good;
	past.Put<u32>(0x128, MAP_NUMBER);
	past.Put<u32>(MAP + 0x10, 0);
	EXPECT_EQ(past.Read(GAME)[Room], 0) << "no picture has a number";
}

TEST(ShaolinMonks, TakesItsGaugesOffTheScreen)
{
	GuestMemory mem = Playing();
	ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());
	constexpr u32 all = Bit(Item::Health) | Bit(Item::Energy) | Bit(Item::Rage) | Bit(Item::HeroPoints);
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), all & ~Bit(Item::Energy), false)) << "they only go together";
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), all, false));
	GuestMemory expected = Playing();
	expected.Put(HEIGHT, -1000.0f);
	EXPECT_EQ(mem.Bytes(), expected.Bytes());
	mem.Put(HEIGHT, 32.0f); // as after the game's menu
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), all, false));
	EXPECT_EQ(mem.Bytes(), expected.Bytes());
	EXPECT_TRUE(AfterLoading().Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), Playing().Bytes());

	mem.Put(HEIGHT, 30.0f);
	const std::vector<u8> before = mem.Bytes();
	EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ~0u, false)) << "not where they should be";
	EXPECT_EQ(mem.Bytes(), before);
	GuestMemory two = Playing();
	two.Put<u32>(PROGRESS + 0x88, 1);
	two.Put<s32>(BODY + SECOND + 0x398, 90);
	EXPECT_EQ(two.Read(GAME)[Valid], 1);
	EXPECT_FALSE(OwnDisplay().Update(GAME, two.Bytes(), ~0u, false)) << "those of two players stay";
}

TEST(ShaolinMonks, ItsGaugesComeBackWithoutTheProgress)
{
	ExpectItemsComeBackWithout(GAME, Playing().Bytes(), 0x4d8b80, 0);
}

TEST(ShaolinMonks, TheMapComesFromTheMemoryOfTheGS)
{
	GSLocalMemory gs;
	for (int y = 0; y < 128; y++)
	{
		for (int x = 0; x < 128; x++)
			gs.WritePixel8(x, y, IndexAt(x, y, 8), 0x2000, 2);
	}
	for (int i = 0; i < 256; i++)
		gs.WritePixel32(PaletteX(i, 8), PaletteY(i, 8), GsColour(i), 0x3000, 1);
	const auto rooms = [&](const GuestMemory& mem) {
		std::vector<Snapshot> shots = TexturesInMemory(GAME, DISC_PART << 1);
		EXPECT_EQ(shots.size(), 1u);
		EXPECT_TRUE(NeedsGraphicsMemory(shots));
		CaptureMain(shots, mem.Bytes());
		CaptureGraphics(shots, {gs.vm8(), GSLocalMemory::m_vmsize});
		Collector pictures;
		PublishTextures(shots, pictures.Sink());
		return pictures.pictures;
	};
	const std::vector<Picture> found = rooms(OnMap());
	ASSERT_EQ(found.size(), 1u);
	EXPECT_EQ(found[0].name, "room");
	ExpectMadeUpPicture(found[0], 128, 128, 8);
	EXPECT_TRUE(rooms(Playing()).empty()) << "a room without one";
}

namespace
{
	constexpr u32 TREE = 0x600000, TEXTS = 0x610000;

	/// Makes up the game's texts and the tree of its menu.
	struct Menu
	{
		GuestMemory mem = Playing();
		u32 next_node = TREE + 0x1000, next_text = TEXTS + 0x4000, next_number = 0x600;

		Menu()
		{
			mem.Put<u32>(0x5e3768, TEXTS);
			mem.Put<u32>(0x5d2670, TREE);
			mem.Put<u32>(0x5d2678, 1);
			mem.Put<u32>(TREE + 0x10, TREE + 0x100);
		}

		u32 Text(u32 number, std::string_view text)
		{
			mem.Put<u32>(TEXTS + number * 4, next_text);
			for (const char c : text)
				mem.Put(next_text++, c);
			next_text++;
			return number;
		}
		u32 Text(std::string_view text) { return Text(next_number++, text); }

		u32 Node(u32 parent, u32 name, u32 description = 0xffffffff, s32 cost = -1)
		{
			const u32 node = next_node;
			next_node += 0x100;
			mem.Put<u32>(node + 0x14, node + 0x40);
			mem.Put<u32>(node + 0x18, name);
			mem.Put<u32>(node + 0x1c, description);
			mem.Put<s32>(node + 0x28, cost);
			const u32 list = parent == TREE ? TREE + 0x100 : parent + 0x40;
			u32 count;
			std::memcpy(&count, &mem.Bytes()[parent + 0xc], sizeof(count));
			mem.Put<u32>(list + count * 4, node);
			mem.Put<u32>(parent + 0xc, count + 1);
			return node;
		}

		/// Without it the app looks for the moves again, for the game may not have read them yet.
		bool Captured() const
		{
			std::vector<Snapshot> shots = TexturesInMemory(GAME, DISC_PART << 2);
			CaptureMain(shots, mem.Bytes());
			return shots.at(0).captured;
		}

		std::vector<MonksMove> Load(Game game = GAME) const
		{
			std::vector<Snapshot> shots = TexturesInMemory(game, DISC_PART << 2);
			EXPECT_EQ(shots.size(), 1u);
			CaptureMain(shots, mem.Bytes());
			Collector pictures;
			PublishTextures(shots, pictures.Sink());
			if (pictures.pictures.empty())
				return {};
			const Picture& picture = pictures.pictures[0];
			EXPECT_EQ(picture.name, "moves");
			EXPECT_EQ(picture.width, static_cast<int>(sizeof(MonksMove) / 2));
			std::vector<MonksMove> moves(picture.height);
			std::vector<u32> numbers(picture.pixels.size() / 2);
			for (size_t i = 0; i < numbers.size(); i++)
				numbers[i] = picture.pixels[2 * i] << 16 | (picture.pixels[2 * i + 1] & 0xffff);
			std::memcpy(moves.data(), numbers.data(), moves.size() * sizeof(MonksMove));
			return moves;
		}
	};

	u32 What(u32 who, MonksKind kind, u32 button, u32 number, u32 cost)
	{
		return who | static_cast<u32>(kind) << 4 | button << 8 | number << 12 | cost << 16;
	}
} // namespace

TEST(ShaolinMonks, TheMovesComeFromTheGamesMenu)
{
	Menu menu;
	const u32 first = menu.Node(TREE, 1), second = menu.Node(TREE, 0x52);
	const u32 basic = menu.Node(first, 0x192);
	menu.Node(menu.Node(basic, 0x193), 0x193);
	const u32 specials = menu.Node(first, 0x1cd);
	const u32 square = menu.Node(specials, 0x1d2), triangle = menu.Node(specials, 0x1d3);
	menu.Node(square, 0x208, menu.Text("Teleport.\nHe goes behind\nan enemy. \n$ + *"), 0);
	menu.Node(square, 0x209, menu.Text("Double Teleport.\nTwice.\n$ + * , *"), 3000);
	menu.Node(triangle, 0x26c, menu.Text("Spin\n$ + ~"));
	menu.Node(menu.Node(second, 0x1cf), 0x398, menu.Text("Combo: Stun-Ender \n ~ , * , *"), 5000);
	const u32 fatalities = menu.Node(first, 0x190);
	menu.Node(fatalities, menu.Text(0x432, "Body Slice"), menu.Text(">  >  >  >  *"));
	menu.Node(fatalities, menu.Text(0x43d, "A name that is longer than there is room"), menu.Text("<  *"));

	const std::vector<MonksMove> moves = menu.Load();
	ASSERT_EQ(moves.size(), 6u);
	const auto expect = [&](u32 i, u32 what, const char* name, const char* buttons) {
		EXPECT_EQ(moves[i].what, what) << i;
		EXPECT_STREQ(moves[i].name, name);
		EXPECT_STREQ(moves[i].buttons, buttons);
	};
	expect(0, What(1, MonksKind::Special, 0, 0, 0), "Teleport", "$ + *");
	expect(1, What(1, MonksKind::Special, 0, 1, 3000), "Double Teleport", "$ + * , *");
	expect(2, What(1, MonksKind::Special, 1, 0, 0), "Spin", "$ + ~");
	expect(3, What(1, MonksKind::Fatality, 0, 0, 0), "Body Slice", ">  >  >  >  *");
	expect(4, What(1, MonksKind::Fatality, 0, 11, 0), "A name that is longer t", "<  *");
	expect(5, What(3, MonksKind::Combo, 0, 0, 5000), "Stun-Ender", "~ , * , *");
}

TEST(ShaolinMonks, EuropeanMoveNamesComeFromTheEuropeanTextTable)
{
	Menu menu;
	const u32 one = menu.Node(TREE, 0), combos = menu.Node(one, 0x1cf);
	menu.Node(combos, 0x398, menu.Text("Combo: Strike\n * , *"), 1000);
	menu.mem.Put<u32>(0x5e3768, 0);
	menu.mem.Put<u32>(0x5d2670, 0);
	menu.mem.Put<u32>(0x5e3a68, TEXTS);
	menu.mem.Put<u32>(0x5d2970, TREE);
	menu.mem.Put<u32>(0x5d2978, 1);
	const auto moves = menu.Load(Identify("SLES-53524", 0x3D02E0BF));
	ASSERT_EQ(moves.size(), 1u);
	EXPECT_STREQ(moves[0].name, "Strike");
	EXPECT_STREQ(moves[0].buttons, "* , *");
}

TEST(ShaolinMonks, HasNoMovesFromATreeThatDoesNotHoldTogether)
{
	Menu good;
	const u32 character = good.Node(TREE, 0), kind = good.Node(character, 0x1cd), square = good.Node(kind, 0x1d2);
	const u32 move = good.Node(square, 0x208, good.Text("Fireball.\n$ + *"), 0);
	ASSERT_EQ(good.Load().size(), 1u);
	ASSERT_TRUE(good.Captured());
	const auto without = [&](u32 address, u32 value) {
		Menu bad = good;
		bad.mem.Put(address, value);
		return !bad.Captured();
	};
	EXPECT_TRUE(without(0x5d2670, 0)) << "no tree";
	EXPECT_TRUE(without(0x5d2678, 0)) << "not all of it is there";
	EXPECT_TRUE(without(character + 0x18, 2)) << "no character of the story";
	EXPECT_TRUE(without(character + 0xc, 0)) << "no moves";
	EXPECT_TRUE(without(square + 0x14, 0x7000000)) << "no list";
	EXPECT_TRUE(without(move + 0x1c, 0xffffffff)) << "no text";
	EXPECT_TRUE(without(TEXTS + 0x600 * 4, 0x1ffffff)) << "a text past the end";
	Menu many = good;
	for (u32 i = 0; i < 19; i++)
		many.Node(square, 0x208, many.Text("Fireball.\n$ + *"), 0);
	EXPECT_EQ(many.Load().size(), 16u) << "not one after the other without end";
	Menu last = good;
	last.next_text = static_cast<u32>(last.mem.Bytes().size()) - 0x40;
	last.mem.Put(move + 0x1c, last.Text("Fireball.\n$ + *"));
	EXPECT_FALSE(last.Captured()) << "a text that could go past the end";
	Menu nameless = good;
	nameless.mem.Put(move + 0x1c, nameless.Text(" . \n$ + *"));
	EXPECT_FALSE(nameless.Captured()) << "a move without a name";
	Menu mute = good;
	mute.mem.Put(move + 0x1c, mute.Text("Fireball.\n"));
	EXPECT_FALSE(mute.Captured()) << "a move without buttons";
}

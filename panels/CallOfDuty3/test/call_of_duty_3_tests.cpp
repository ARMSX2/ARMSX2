// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "panels/CallOfDuty3/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"
#include "GamePanels/GuestMemory.h"

using namespace GamePanelTest;

namespace
{
	class CallOfDuty3 : public testing::TestWithParam<Game>
	{
	protected:
		const Game GAME = GetParam();
	};
	INSTANTIATE_TEST_SUITE_P(Discs, CallOfDuty3, testing::Values(Game::CallOfDuty3, Game::CallOfDuty3Europe));

	u32 At(u32 address)
	{
		if (CallOfDuty3::GetParam() == Game::CallOfDuty3)
			return address;
		if (address >= 0x1cd0000)
			return address - 0x1780;
		if (address >= 0x575000)
			return address + 0x60;
		if (address >= 0x470000)
			return address + 0x80;
		return address == 0x1e124c ? 0x1e1264 : address + 0x20;
	}

	constexpr u32 GAUGES = 0x700000, COMPASS = 0x701000, GLASS = 0x704000, ROUNDS = 0x705000, GRENADES = 0x705100, TANK_GAUGE = 0x705200;
	constexpr u32 PLAYERS = 0x710000, SOLDIER = 0x711000, STATE = 0x712000, TANK = 0x714000, KINDS = 0x720000, NAMES = 0x730000;
	constexpr u32 PALETTES = 0x01000000, PIXELS = 0x01010000, FONTS = 0x01100000;

	void PutText(GuestMemory& mem, u32 at, std::string_view text)
	{
		for (const char c : text)
			mem.Put(at++, c);
		mem.Put<u8>(at, 0);
	}

	/// One of the weapons: what sort it is, which of his places it takes, and how many rounds go in.
	void PutWeapon(GuestMemory& mem, u32 number, std::string_view name, u32 sort, u32 place, s32 size, bool has)
	{
		const u32 kind = KINDS + 0x1000 + number * 0x800;
		mem.Put<u32>(KINDS + number * 4, kind);
		mem.Put<u32>(kind + 0xac, sort);
		mem.Put<u32>(kind + 0xb4, place);
		mem.Put<s32>(kind + 0x5c4, size);
		mem.Put<u32>(At(0x4bb31c) + number * 0xc4, NAMES + number * 0x40);
		PutText(mem, NAMES + number * 0x40, name);
		const u32 at = STATE + 0x400 + number / 32 * 4;
		mem.Put<u32>(at, Memory{mem.Bytes()}.Read(at) | u32(has) << number % 32);
	}

	void PutGoal(GuestMemory& mem, u32 n, u32 state, std::string_view text, u32 next = 0)
	{
		const u32 at = At(0x4b9714) + n * 0xa4;
		mem.Put<u32>(at, state);
		mem.Put<u32>(at + 0x1c, next ? At(0x4b9714) + next * 0xa4 : 0);
		PutText(mem, at + 0x24, text);
	}

	/// An entry of a list of the compass.
	void PutMark(GuestMemory& mem, u32 at, float right, float down, float solid = 1, float heading = 0)
	{
		mem.Put<std::array<float, 3>>(COMPASS + at, {102 + right, 388 + down, solid});
		mem.Put<u32>(COMPASS + at + 0xc, 1);
		mem.Put(COMPASS + at + 0x14, heading);
	}

	constexpr u32 GOAL_LIST = 0x111c, FOE_LIST = 0x514, TANK_LIST = 0xd98, FRIEND_LIST = 0x94;

	/// On foot with a rifle and a submachine gun.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put<u32>(At(0x49d7f8), GAUGES);
		mem.Put<u32>(At(0x4b7298), 1);
		mem.Put<u32>(At(0x4b8050), At(0x4b8060));
		mem.Put<u32>(At(0x4b8060) + 0x120, 600);
		mem.Put<u32>(At(0x4b8060) + 0x90, 0x101d);
		mem.Put<u32>(At(0x47a06c), 70953);
		mem.Put<u32>(At(0x4a5cc0), PLAYERS);
		mem.Put<u32>(PLAYERS + 4, SOLDIER);
		mem.Put<u32>(SOLDIER + 0x200, STATE);
		mem.Put<std::array<u32, 2>>(At(0x473280) + 0x1d * 8, {SOLDIER, 1});
		mem.Put<u8>(SOLDIER + 3, 2);

		mem.Put<u32>(GAUGES + 4, COMPASS);
		mem.Put<u32>(COMPASS, 1);
		mem.Put<u32>(COMPASS + 8, At(0x575e38));
		mem.Put<u32>(COMPASS + 0x84, GLASS);
		mem.Put(COMPASS + 0x8c, 316.4f);
		mem.Put(COMPASS + 0x162c, 1.0f);
		mem.Put<std::array<float, 2>>(GLASS + 0x14, {102, 388});
		mem.Put(At(0x4b91f4), 136.4f);
		mem.Put<u32>(At(0x4832a4), 1);

		mem.Put<u32>(At(0x4a26e4), KINDS);
		mem.Put<u32>(At(0x4a26dc), 40);
		PutWeapon(mem, 2, "M1 Garand", 0, 1, 8, true);
		PutWeapon(mem, 1, "Pistol", 0, 2, 7, true);
		PutWeapon(mem, 3, "Frag Grenade", 1, 4, 4, true);
		PutWeapon(mem, 4, "Bomb", 1, 1, 1, true);
		PutWeapon(mem, 8, "MP40", 0, 1, 32, false);
		PutWeapon(mem, 11, "", 3, 7, 10, false);
		PutWeapon(mem, 33, "Thompson", 0, 1, 20, true);
		mem.Put<u32>(At(0x4c2728), 2);
		mem.Put<u32>(GAUGES + 0x14, ROUNDS);
		mem.Put<u32>(ROUNDS, 1);
		mem.Put<std::array<s32, 3>>(ROUNDS + 0x18, {7, 112, 0});
		mem.Put<u32>(GAUGES + 0x28, GRENADES);
		mem.Put<u32>(GRENADES, 1);
		mem.Put<std::array<s32, 4>>(GRENADES + 0x20, {4, 6, 0, 0});
		mem.Put<u32>(GAUGES + 0x20, TANK_GAUGE);

		PutGoal(mem, 1, 3, "Complete training.");
		PutGoal(mem, 2, 4, "Move into Saint Lo.", 16);
		PutGoal(mem, 16, 4, "Take the Church.");
		return mem;
	}

	struct Spot
	{
		float right, down;
		u32 look;
		u32 Kind() const { return look & 7; }
		u32 Solid() const { return look >> DUTY_SOLID_SHIFT & 15; }
		u32 Ring() const { return look >> DUTY_RING_SHIFT & 15; }
		u32 Turned() const { return look >> DUTY_TURNED_SHIFT; }
	};

	std::vector<Spot> Marks(const Frame& f)
	{
		std::vector<Spot> marks;
		for (s32 i = 0; i < f[Nearby]; i++)
		{
			const s32* mark = &f[Points + i * DUTY_MARK_SIZE];
			marks.push_back({(mark[0] >> 16) / 16.0f, static_cast<s16>(mark[0]) / 16.0f, static_cast<u32>(mark[1])});
		}
		return marks;
	}
} // namespace

TEST(GamePanels, CallOfDuty3RecognizesTheEuropeanProgram)
{
	EXPECT_EQ(Identify("SLES-54167", 0x247F025E), Game::CallOfDuty3Europe);
	EXPECT_EQ(Identify("SLES-54167", 0x5E843024), Game::None);
	EXPECT_EQ(Identify("SLUS-21426", 0x247F025E), Game::None);
}

TEST_P(CallOfDuty3, ReadsWhatHeCarries)
{
	GuestMemory mem = Playing();
	Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Held], 2);
	EXPECT_EQ(f[Weapons], 33);
	EXPECT_EQ(f[Clip], 7);
	EXPECT_EQ(f[Reserve], 112);
	EXPECT_EQ(f[Magazine], 8);
	EXPECT_EQ(f[Grenades], 4);
	EXPECT_EQ(f[Special], 6);
	EXPECT_EQ(f[Kit], 0);
	EXPECT_EQ(f[Pose], 1);
	EXPECT_EQ(f[Vehicle], 0);

	mem.Put<u32>(STATE + 0x2c, 0x4002);
	mem.Put<u32>(GRENADES + 0x2c, 1);
	mem.Put<u32>(At(0x4c2728), 33);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Pose], 2);
	EXPECT_EQ(f[Kit], 1);
	EXPECT_EQ(f[Held], 33);
	EXPECT_EQ(f[Weapons], 2);

	// He has the one in his hands while the game does not know another.
	mem.Put<u32>(STATE + 0x2c, 3);
	mem.Put<u32>(At(0x4c2728), 8);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Pose], 3);
	EXPECT_EQ(f[Held], 2);
	mem.Put<u32>(At(0x4c2728), ~0u);
	EXPECT_EQ(mem.Read(GAME)[Held], 2);
	GuestMemory more = mem;
	more.Put<u32>(At(0x4a26dc), 100);
	more.Put<u32>(STATE + 0x408, ~0u);
	more.Put<u32>(At(0x4c2728), 66);
	EXPECT_EQ(more.Read(GAME)[Held], 2) << "no game has so many";
	mem.Put<u8>(SOLDIER + 3, 200);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Held], 0);
	EXPECT_EQ(f[Clip], -1);
}

TEST_P(CallOfDuty3, HasNoRoundsThatTheGameDoesNotShow)
{
	const GuestMemory mem = Playing();
	const auto with = [&](u32 at, u32 value) {
		GuestMemory other = mem;
		other.Put<u32>(at, value);
		const Frame f = other.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		return f;
	};
	const u32 kind = KINDS + 0x1000 + 2 * 0x800;
	EXPECT_EQ(with(ROUNDS, 0)[Clip], -1);
	EXPECT_EQ(with(ROUNDS + 0x20, 1)[Reserve], -1);
	EXPECT_EQ(with(At(0x4c2728), 3)[Clip], -1) << "a grenade";
	EXPECT_EQ(with(kind + 0xb4, 7)[Clip], -1) << "field glasses";
	EXPECT_EQ(with(kind + 0xb0, 8)[Clip], -1);
	EXPECT_EQ(with(ROUNDS + 0x18, ~0u)[Clip], -1) << "one that is loaded round by round";
	EXPECT_EQ(with(ROUNDS + 0x18, ~0u)[Reserve], 112);
	EXPECT_EQ(with(ROUNDS + 0x1c, 5000)[Reserve], 999);
	EXPECT_EQ(with(GRENADES, 0)[Grenades], -1);
	EXPECT_EQ(with(GRENADES + 0x28, 1)[Special], -1);
	EXPECT_EQ(with(GAUGES + 0x14, 0)[Clip], -1);
	EXPECT_EQ(with(GAUGES + 0x28, 0x7ffffff0)[Grenades], -1);
	EXPECT_EQ(with(KINDS + 8, 0)[Clip], -1);
}

TEST_P(CallOfDuty3, HasTheMarksOfTheCompass)
{
	GuestMemory mem = Playing();
	EXPECT_EQ(mem.Read(GAME)[Radar], 1);
	EXPECT_EQ(mem.Read(GAME)[Facing], 3164);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 0);
	PutMark(mem, FRIEND_LIST, -1, -23.25f, 1, 127.4f);
	PutMark(mem, FRIEND_LIST + 0x24, 5, 6, 0.5f, 146.4f);
	PutMark(mem, FRIEND_LIST + 2 * 0x24, 5, 6);
	mem.Put<u32>(COMPASS + FRIEND_LIST + 2 * 0x24 + 0xc, 0); // away
	PutMark(mem, FRIEND_LIST + 31 * 0x24, 1, 1, 1, 90);
	mem.Put<u32>(COMPASS + FRIEND_LIST + 31 * 0x24 + 0x20, 0x20); // this one does not turn
	PutMark(mem, FOE_LIST, 10, -20, 0.5f); // these do not fade
	mem.Put<u32>(COMPASS + FOE_LIST + 0x20, 2);
	PutMark(mem, FOE_LIST + 0x28, 10, -20); // the game does not show that one
	PutMark(mem, FOE_LIST + 2 * 0x28, 10, -20, 0);
	mem.Put<u32>(COMPASS + FOE_LIST + 2 * 0x28 + 0x20, 2);
	PutMark(mem, TANK_LIST, 3, 4);
	PutMark(mem, TANK_LIST + 0x24, 4, 3);
	mem.Put<u32>(COMPASS + TANK_LIST + 0x24 + 0x20, 2);
	PutMark(mem, GOAL_LIST + 2 * 0x24, 0, -43.75f);
	mem.Put<std::array<float, 2>>(COMPASS + GOAL_LIST + 2 * 0x24 + 0x10, {0.6f, 1.4f});
	mem.Put<std::array<u32, 3>>(COMPASS + GOAL_LIST + 2 * 0x24 + 0x18, {1, 1, 0});
	PutMark(mem, GOAL_LIST + 35 * 0x24, 200, 0);

	const std::vector<Spot> marks = Marks(mem.Read(GAME));
	ASSERT_EQ(marks.size(), 7u);
	EXPECT_EQ(marks[0].Kind(), DUTY_GOAL_ABOVE);
	EXPECT_EQ(marks[0].down, -43.75f);
	EXPECT_EQ(marks[0].Ring(), 9u);
	EXPECT_NEAR(marks[0].Turned(), 140, 1);
	EXPECT_EQ(marks[1].Kind(), DUTY_FOE);
	EXPECT_EQ(marks[1].right, 10);
	EXPECT_EQ(marks[1].Solid(), 15u);
	EXPECT_EQ(marks[2].Kind(), DUTY_FRIEND_TANK);
	EXPECT_EQ(marks[3].Kind(), DUTY_FOE_TANK);
	EXPECT_EQ(marks[4].Kind(), DUTY_FRIEND);
	EXPECT_EQ(marks[4].right, -1);
	EXPECT_EQ(marks[4].down, -23.25f);
	EXPECT_EQ(marks[4].Turned(), 9u);
	EXPECT_EQ(marks[4].Solid(), 15u);
	EXPECT_EQ(marks[5].Solid(), 7u);
	EXPECT_EQ(marks[5].Turned(), 350u);
	EXPECT_EQ(marks[6].Turned(), 0u);
	EXPECT_EQ(mem.Read(GAME)[Radar], 1);
	EXPECT_EQ(mem.Read(GAME)[Scene], 0);

	mem.Put<u32>(COMPASS + GOAL_LIST + 2 * 0x24 + 0x1c, 0);
	mem.Put<u32>(COMPASS + GOAL_LIST + 2 * 0x24 + 0x18, 0);
	EXPECT_EQ(Marks(mem.Read(GAME))[0].Kind(), DUTY_GOAL);
	EXPECT_EQ(Marks(mem.Read(GAME))[0].Ring(), 0u);
	mem.Put<u32>(COMPASS + GOAL_LIST + 2 * 0x24 + 0x20, 1);
	EXPECT_EQ(Marks(mem.Read(GAME))[0].Kind(), DUTY_GOAL_BELOW);
	mem.Put<u32>(At(0x4832a4), 0);
	EXPECT_EQ(Marks(mem.Read(GAME)).size(), 6u) << "without foes on it";
	for (u32 i = 0; i < 32; i++)
		PutMark(mem, FRIEND_LIST + i * 0x24, 1, 1);
	EXPECT_EQ(mem.Read(GAME)[Nearby], static_cast<s32>(DUTY_MARK_MOST));

	for (const auto& [at, value] : std::initializer_list<std::pair<u32, u32>>{{COMPASS, 0}, {COMPASS + 0x90, 1}, {At(0x483334), 1}, {COMPASS + 0x8c, 0x7fc00000}})
	{
		GuestMemory away = mem;
		away.Put<u32>(at, value);
		const Frame f = away.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Radar], 0) << std::hex << at;
		EXPECT_EQ(f[Nearby], 0);
	}
	GuestMemory faded = mem;
	faded.Put(COMPASS + 0x162c, 0.0f);
	EXPECT_EQ(faded.Read(GAME)[Radar], 1) << "he stands still";
	EXPECT_EQ(faded.Read(GAME)[Nearby], 0);
	mem.Put<u32>(COMPASS + 0x84, 0);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 0) << "all of them far away";
}

TEST_P(CallOfDuty3, KnowsHowATankIs)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(STATE + 0xd0, 0x100018);
	Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Vehicle], 0) << "a seat of something else";
	EXPECT_EQ(f[Clip], -1);
	EXPECT_EQ(f[Grenades], -1);
	EXPECT_EQ(f[Weapons], 0);
	EXPECT_EQ(f[Pose], 0);

	mem.Put<u32>(STATE + 0x4f8, 2);
	mem.Put<u32>(SOLDIER + 0x1b0, 0x5030);
	mem.Put<std::array<u32, 2>>(At(0x473280) + 0x30 * 8, {TANK, 5});
	mem.Put<u32>(TANK + 0x20c, 1);
	mem.Put<std::array<s32, 2>>(TANK + 0x2f8, {750, 1000});
	mem.Put<u32>(TANK_GAUGE, 1);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Vehicle], 1);
	EXPECT_EQ(f[Condition], 750);
	mem.Put<s32>(TANK + 0x2f8, -20);
	EXPECT_EQ(mem.Read(GAME)[Condition], 0);
	mem.Put<std::array<u32, 2>>(At(0x473280) + 0x600 * 8, {TANK, 5}); // behind the end of the list
	for (const auto& [at, value] : std::initializer_list<std::pair<u32, u32>>{{TANK_GAUGE, 0}, {SOLDIER + 0x1b0, 0x5600}, {STATE + 0x4f8, 1}, {TANK + 0x2fc, 0}, {TANK + 0x20c, 0}, {SOLDIER + 0x1b0, 0x6030},
			 {SOLDIER + 0x1b0, 0x5fff}})
	{
		GuestMemory other = mem;
		other.Put<u32>(at, value);
		EXPECT_EQ(other.Read(GAME)[Vehicle], 0) << std::hex << at;
	}
}

TEST_P(CallOfDuty3, GoalsHaveAnotherNumberWhenTheyChange)
{
	GuestMemory mem = Playing();
	const s32 first = mem.Read(GAME)[Goals];
	EXPECT_EQ(mem.Read(GAME)[PrimaryDone], s32(DUTY_DONE | DUTY_NOW << 2 | DUTY_NOW << 4));
	mem.Put<u32>(At(0x4b9714) + 16 * 0xa4, 3);
	EXPECT_EQ(mem.Read(GAME)[Goals], first) << "done, but the same";
	EXPECT_EQ(mem.Read(GAME)[PrimaryDone], s32(DUTY_DONE | DUTY_NOW << 2 | DUTY_DONE << 4));
	mem.Put<u32>(At(0x4b9714) + 2 * 0xa4, 5);
	EXPECT_EQ(mem.Read(GAME)[PrimaryDone], s32(DUTY_DONE | DUTY_FAILED << 2 | DUTY_DONE << 4));
	mem.Put<u32>(At(0x4b9714) + 2 * 0xa4, 1);
	EXPECT_EQ(mem.Read(GAME)[PrimaryDone], s32(DUTY_DONE | DUTY_DONE << 4));
	mem.Put<u32>(At(0x4c2728), 33);
	EXPECT_NE(mem.Read(GAME)[Goals], first) << "another weapon's name";
	mem.Put<u32>(At(0x4c2728), 2);
	mem.Put<u32>(At(0x4b9714) + 2 * 0xa4, 2);
	EXPECT_NE(mem.Read(GAME)[Goals], first) << "one that the game does not list";
	mem.Put<u32>(At(0x4b9714) + 2 * 0xa4, 4);
	mem.Put(At(0x4b9714) + 16 * 0xa4 + 0x24 + 14, 'X');
	EXPECT_NE(mem.Read(GAME)[Goals], first);
}

TEST_P(CallOfDuty3, IsThereOnlyWhileHePlays)
{
	const GuestMemory mem = Playing();
	ASSERT_EQ(mem.Read(GAME)[Valid], 1);
	for (const u32 pointer : {At(0x49d7f8), At(0x4b8050), At(0x4a5cc0), PLAYERS + 4, SOLDIER + 0x200, GAUGES + 4})
	{
		for (const u32 value : {0u, 1u, 0x02000000u, ~0u})
			ExpectRejected(mem, GAME, pointer, value, "a pointer to nothing");
	}
	ExpectRejected<u32>(mem, GAME, At(0x4b7298), 0, "the game shows no gauges");
	ExpectRejected<u32>(mem, GAME, At(0x47a06c), 0, "it loads");
	ExpectRejected<u32>(mem, GAME, At(0x47a06c), 1087, "its picture for that is still there");
	ExpectRejected<u32>(mem, GAME, At(0x49d854), 1, "a film");
	ExpectRejected<u32>(mem, GAME, COMPASS + 8, At(0x575de8), "something else is there");
	ExpectRejected<u32>(mem, GAME, At(0x4b8060) + 0x120, 0, "he is dead");
	ExpectRejected<s32>(mem, GAME, At(0x4b8060) + 0x120, -20, "he is dead");
}

namespace
{
	struct Put
	{
		u32 at;
		int width, height, depth;
	};
	constexpr Put PICTURES[] = {{0x1cd7e90, 128, 128, 8}, {0x1cd8cd0, 128, 128, 8}, {0x1cd8010, 16, 16, 4}, {0x1cd77e0, 16, 16, 4}, {0x1cd6d60, 32, 32, 4},
		{0x1cd8d90, 32, 32, 4}, {0x1cd7a10, 32, 32, 4}, {0x1cd72a0, 32, 32, 4}, {0x1cd7060, 32, 32, 4}, {0x1cd7120, 32, 32, 4}, {0x1cd8190, 64, 64, 4},
		{0x1cd8a90, 64, 64, 4}, {0x1cd80d0, 64, 64, 4}, {0x1cd89d0, 32, 32, 4}, {0x1cd7ad0, 32, 64, 4}, {0x1cd8250, 32, 64, 4}, {0x1cd86d0, 16, 16, 4},
		{0x1cd7b90, 16, 16, 8}, {0x1cd78a0, 16, 16, 4}, {0x1cd6a60, 128, 32, 8}, {0x1cd7660, 512, 256, 4}, {0x1cd6ca0, 512, 256, 4}};

	constexpr u32 ROADS = 0x740000, ROADS_IMAGE = 0x741000, ROADS_PICTURE = 0x742000, ROADS_PALETTE = 0x01200000, ROADS_PACKED = 0x01201000;

	/// He drives by the map of a mission. Each of its colours has its own number as red.
	void PutRoads(GuestMemory& mem)
	{
		mem.Put<u32>(At(0x483334), 1);
		mem.Put<u32>(GAUGES + 8, ROADS);
		mem.Put<u32>(ROADS, 1);
		mem.Put<u32>(ROADS + 8, At(0x575de8));
		mem.Put<u32>(ROADS + 0xc, ROADS_IMAGE);
		mem.Put(ROADS + 0x1c, 32767.0f);
		mem.Put<std::array<float, 8>>(ROADS + 0x30, {0.575f, 0.575f, 0.775f, 0.775f, 0.565f, 0.765f, 0.565f, 0.765f});
		mem.Put(ROADS + 0x54, 0.7896f);
		mem.Put<u32>(ROADS_IMAGE + 0xe4, ROADS_PICTURE);
		mem.Put<u64>(ROADS_PICTURE + 0x18, 0x13ull << 20 | 8ull << 26 | 8ull << 30 | 0x13d2e | 1ull << 37);
		mem.Put<u32>(ROADS_PICTURE + 0xa4, ROADS_PALETTE);
		mem.Put<u32>(ROADS_PICTURE + 0xb8, ROADS_PACKED);
		mem.Put<std::array<u32, 2>>(ROADS_PALETTE + 0x30, {16, 16});
		mem.Put<std::array<u32, 2>>(ROADS_PACKED + 0x30, {128, 32});
		for (u32 i = 0; i < 256; i++)
			mem.Put<u32>(ROADS_PALETTE + 0x60 + ((i & ~24) | (i & 8) << 1 | (i & 16) >> 1) * 4, 0x80000000 | i);
	}

	/// A pixel of the packed map, which is four indices.
	void PutPacked(GuestMemory& mem, u32 x, u32 y, u32 value) { mem.Put<u32>(ROADS_PACKED + 0x60 + (y * 128 + x) * 4, value); }

	/// The game's pictures, each in a colour of its own: red has its number.
	GuestMemory WithPictures()
	{
		GuestMemory mem = Playing();
		u32 n = 0, pixels = PIXELS;
		for (const Put& p : PICTURES)
		{
			const u32 palette = PALETTES + n * 0x400;
			const u64 across = std::countr_zero(static_cast<u32>(p.width)), down = std::countr_zero(static_cast<u32>(p.height));
			mem.Put<u64>(At(p.at) + 0x18, (p.depth == 8 ? 0x13ull : 0x14ull) << 20 | across << 26 | down << 30 | 0x3305 | 1ull << 37);
			mem.Put<u32>(At(p.at) + 0xa4, palette);
			mem.Put<u32>(At(p.at) + 0xb8, pixels);
			for (u32 i = 0; i < 1u << p.depth; i++)
				mem.Put<u32>(palette + i * 4, 0x80000000 | 0x4000 | n);
			pixels += p.width * p.height * p.depth / 8;
			n++;
		}
		mem.Put<u32>(At(0x1cdf7e8) + 8, FONTS);
		mem.Put<u32>(At(0x1cdd130) + 8, FONTS + 0x4000);
		mem.Put<std::array<s32, 7>>(FONTS + ('A' - 0x20) * 28, {30, 112, 30, 31, -3, 1, 23});
		mem.Put<std::array<s32, 7>>(FONTS + 0x4000 + ('A' - 0x20) * 28, {202, 189, 25, 32, -5, 3, 17});
		return mem;
	}

	Collector Pictures(const GuestMemory& mem)
	{
		Collector out;
		std::vector<Snapshot> shots = TexturesInMemory(CallOfDuty3::GetParam(), ~DISC_PART);
		CaptureMain(shots, mem.Bytes());
		PublishTextures(shots, out.Sink());
		return out;
	}

	const Picture* Find(const Collector& out, std::string_view name)
	{
		const auto it = std::find_if(out.pictures.begin(), out.pictures.end(), [&](const Picture& p) { return p.name == name; });
		return it == out.pictures.end() ? nullptr : &*it;
	}

	s32 Number(const Picture& picture, u32 row, u32 at)
	{
		return static_cast<s32>(picture.pixels[row * picture.width + at * 2] << 16 | (picture.pixels[row * picture.width + at * 2 + 1] & 0xffff));
	}

	std::string LineOf(const Picture& picture, u32 row)
	{
		std::string text;
		for (int i = 0; i < picture.width / 2; i++)
		{
			const s32 value = Number(picture, row, i);
			text.append(reinterpret_cast<const char*>(&value), 4);
		}
		return text.substr(0, text.find('\0'));
	}
} // namespace

TEST_P(CallOfDuty3, TakesItsGaugesOffTheScreen)
{
	GuestMemory mem = Playing();
	for (const auto& [at, function] : std::initializer_list<std::pair<u32, u32>>{
			 {At(0x575e5c), At(0x1a3e3c)}, {At(0x57612c), At(0x1a06a0)}, {At(0x57603c), At(0x1a1f30)}, {At(0x5760dc), At(0x1a0ea4)}, {At(0x5762bc), At(0x19f22c)}, {At(0x575fec), At(0x1a2248)},
			 {At(0x575e0c), At(0x1a6ce4)}})
		mem.Put<u32>(at, function);
	ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());

	std::vector<u8> memory = mem.Bytes();
	OwnDisplay display;
	ASSERT_TRUE(display.Update(GAME, memory, ~Bit(Item::Other) & ~Bit(Item::Compass), false));
	const Memory m{memory};
	for (const u32 at : {At(0x57612c), At(0x57603c), At(0x5760dc), At(0x5762bc), At(0x575fec)})
		EXPECT_EQ(m.Read(at), At(0x1e124c));
	EXPECT_EQ(m.Read(At(0x575e5c)), At(0x1a3e3c)) << "the page has no dial yet";
	ASSERT_TRUE(display.Update(GAME, memory, ~Bit(Item::Other), false));
	EXPECT_EQ(m.Read(At(0x575e5c)), At(0x1e124c));

	// While he drives, the marks and the map below them go when the page has that map.
	const auto by_map = [this](std::vector<u8> driving, u32 items) {
		OwnDisplay with_map;
		EXPECT_TRUE(with_map.Update(GAME, driving, items, false));
		const Memory now{driving};
		return std::pair{now.Read(At(0x575e5c)) == At(0x1e124c), now.Read(At(0x575e0c)) == At(0x1e124c)};
	};
	GuestMemory drives = mem;
	PutRoads(drives);
	EXPECT_EQ(by_map(drives.Bytes(), ~Bit(Item::Other)), (std::pair{true, true}));
	EXPECT_EQ(by_map(drives.Bytes(), ~Bit(Item::Other) & ~Bit(Item::Map)), (std::pair{false, false})) << "the page has only the dial";
	drives.Put<u32>(ROADS_IMAGE + 0xe4, 0);
	EXPECT_EQ(by_map(drives.Bytes(), ~Bit(Item::Other)), (std::pair{false, false})) << "a map that no page can have";

	// A state that was saved so finds back.
	OwnDisplay other = AfterLoading();
	EXPECT_TRUE(other.Update(GAME, memory, 0, false));
	EXPECT_EQ(memory, mem.Bytes());

	mem.Put<u32>(At(0x57612c), At(0x1a06a4));
	memory = mem.Bytes();
	OwnDisplay none;
	EXPECT_FALSE(none.Update(GAME, memory, ~Bit(Item::Other), false)) << "not the program that is known";
	EXPECT_EQ(memory, mem.Bytes());
}

TEST_P(CallOfDuty3, PutsItsPicturesTogether)
{
	const Collector out = Pictures(WithPictures());
	const auto at = [&](std::string_view name, int x, int y) {
		const Picture* p = Find(out, name);
		return p ? p->pixels[y * p->width + x] : 1;
	};
	const auto colour = [](u32 n) { return 0xff000000 | n << 16 | 0x4000; };
	EXPECT_EQ(at("dial", 127, 127), colour(0));
	EXPECT_EQ(at("glass", 0, 0), colour(1));
	EXPECT_EQ(at("marks", 8, 8), colour(2));
	EXPECT_EQ(at("marks", 7, 8), 0u) << "a small one is in the middle of its square";
	EXPECT_EQ(at("marks", 32 * DUTY_FOE + 23, 23), colour(3));
	EXPECT_EQ(at("marks", 32 * DUTY_FOE_TANK, 0), colour(5));
	EXPECT_EQ(at("marks", 32 * DUTY_GOAL_BELOW + 31, 31), colour(8));
	EXPECT_EQ(at("marks", 32 * DUTY_RING, 5), colour(9));
	EXPECT_EQ(at("poses", 128, 63), colour(12));
	EXPECT_EQ(at("grenades", 5, 15), 0u);
	EXPECT_EQ(at("grenades", 5, 16), colour(13));
	EXPECT_EQ(at("grenades", 64, 0), colour(15));
	EXPECT_EQ(at("boxes", 16, 3), colour(17));
	EXPECT_EQ(at("plate", 100, 31), colour(19));
	EXPECT_EQ(at("title", 511, 255), 0x40ffffffu) << "the shadow is gone";
	EXPECT_EQ(at("letters", 0, 0), 0x40ffffffu);
	const Picture* letters = Find(out, "lettersAt");
	ASSERT_TRUE(letters);
	EXPECT_EQ(Number(*letters, 'A' - 0x20, 0), 202);
	EXPECT_EQ(Number(*letters, 'A' - 0x20, 4), -5);
	ASSERT_TRUE(Find(out, "titleAt"));
	EXPECT_EQ(Number(*Find(out, "titleAt"), 'A' - 0x20, 6), 23);
}

TEST_P(CallOfDuty3, HasTheTextsOfTheGoals)
{
	GuestMemory mem = WithPictures();
	PutGoal(mem, 5, 4, "");
	Collector out = Pictures(mem);
	const Picture* lines = Find(out, "lines");
	ASSERT_TRUE(lines);
	ASSERT_EQ(lines->height, 5);
	EXPECT_EQ(LineOf(*lines, 0), "M1 Garand");
	EXPECT_EQ(LineOf(*lines, 1), "Thompson");
	EXPECT_EQ(LineOf(*lines, 2), "Complete training.");
	EXPECT_EQ(LineOf(*lines, 4), "\tTake the Church.");

	// More than there is room for, a text without an end, and parts that go round in a circle.
	for (u32 i = 0; i < 16; i++)
		PutGoal(mem, i, 4, std::string(i == 15 ? 200 : 1, static_cast<char>('a' + i)));
	mem.Put<u32>(At(0x4a5cc0), PLAYERS); // which the last text does not reach
	out = Pictures(mem);
	lines = Find(out, "lines");
	ASSERT_EQ(lines->height, 2 + 12);
	EXPECT_EQ(LineOf(*lines, 2), "e");
	EXPECT_EQ(LineOf(*lines, 13), std::string(95, 'p'));
	PutGoal(mem, 0, 4, "a", 16);
	PutGoal(mem, 16, 4, "b", 16);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	EXPECT_EQ(Find(Pictures(mem), "lines")->height, 2 + 12);
}

TEST_P(CallOfDuty3, ShowsNoPictureThatIsDamaged)
{
	const GuestMemory mem = WithPictures();
	EXPECT_EQ(Pictures(mem).pictures.size(), 12u);
	for (const auto& [at, value] : std::initializer_list<std::pair<u32, u32>>{{At(0x1cd7e90) + 0x18, 0xdd40b305}, {At(0x1cd7e90) + 0x18, 0xd930b305},
			 {At(0x1cd7e90) + 0x1c, 0x20}, {At(0x1cd7e90) + 0xa4, 0}, {At(0x1cd7e90) + 0xb8, 0x01ffffff}, {At(0x1cd7660) + 0xb8, 0x01ff8000}, {At(0x1cdf7e8) + 8, 0x01fffff0},
			 {At(0x1cdd130) + 8, ~0u}})
	{
		GuestMemory bad = mem;
		bad.Put(at, value);
		const Collector out = Pictures(bad);
		ASSERT_EQ(out.pictures.size(), 1u) << std::hex << at;
		EXPECT_EQ(out.pictures[0].name, "lines");
	}
	GuestMemory bad = mem;
	bad.Put<u32>(SOLDIER + 0x200, 0);
	EXPECT_FALSE(Find(Pictures(bad), "lines"));
}

TEST_P(CallOfDuty3, HasTheMapThatHeDrivesBy)
{
	GuestMemory mem = Playing();
	PutRoads(mem);
	PutMark(mem, FRIEND_LIST, 20, -10);
	PutMark(mem, GOAL_LIST, 0, -12);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Radar], 2);
	EXPECT_EQ(f[Scene], 32767);
	EXPECT_NEAR(f[East], 0.675f * DUTY_MAP, 2);
	EXPECT_NEAR(f[North], 0.665f * DUTY_MAP, 2);
	EXPECT_EQ(f[Facing], 452);
	ASSERT_EQ(f[Nearby], 1) << "the game shows no friends on it";
	EXPECT_EQ(Marks(f)[0].Kind(), DUTY_GOAL);

	// One that does not hold together stays with the game.
	for (const auto& [at, value] : std::initializer_list<std::pair<u32, u32>>{{GAUGES + 8, 0}, {ROADS, 0}, {ROADS + 8, At(0x575e38)}, {ROADS + 0xc, 0},
			 {ROADS_IMAGE + 0xe4, 0}, {ROADS_PICTURE + 0x18, 0xe0000000}, {ROADS_PICTURE + 0xa4, 0}, {ROADS_PICTURE + 0xb8, 0},
			 {ROADS_PALETTE + 0x30, 8}, {ROADS_PALETTE + 0x34, 8}, {ROADS_PACKED + 0x30, 64}, {ROADS_PACKED + 0x34, 128},
			 {ROADS + 0x1c, 0x7fc00000}, {ROADS + 0x30, 0xbf800000}, {ROADS + 0x38, 0x40000000}, {ROADS + 0x38, 0}, {ROADS + 0x40, 0x7fc00000}, {ROADS + 0x40, 0xbf800000},
			 {ROADS + 0x44, 0x40000000}, {ROADS + 0x44, 0}, {ROADS + 0x54, 0x7fc00000}, {COMPASS + 0x90, 1}})
	{
		GuestMemory bad = mem;
		bad.Put(at, value);
		const Frame none = bad.Read(GAME);
		EXPECT_EQ(none[Valid], 1);
		EXPECT_EQ(none[Radar], 0) << std::hex << at;
		EXPECT_EQ(none[Scene], 0) << std::hex << at;
		EXPECT_EQ(none[Nearby], 0) << std::hex << at;
		EXPECT_FALSE(at != COMPASS + 0x90 && Find(Pictures(bad), "map")) << std::hex << at;
	}
	GuestMemory bad = mem;
	bad.Put<u32>(ROADS_PICTURE + 0xb8, 0x01ffe000);
	bad.Put<std::array<u32, 2>>(0x01ffe030, {128, 32});
	EXPECT_EQ(bad.Read(GAME)[Radar], 0) << "it would end behind the end of memory";
	mem.Put<u32>(At(0x483334), 0);
	EXPECT_EQ(mem.Read(GAME)[Radar], 1);
	EXPECT_EQ(mem.Read(GAME)[Scene], 0);
	EXPECT_FALSE(Find(Pictures(mem), "map"));
}

TEST_P(CallOfDuty3, UnpacksTheMap)
{
	GuestMemory mem = Playing();
	PutRoads(mem);
	// The first pixel of each palette has the number of that palette.
	for (u32 row = 0; row < 32; row += 2)
	{
		for (u32 column = 0; column < 128; column += 8)
			PutPacked(mem, column, row, (row * 8 + column / 8) * 0x01010101);
	}
	// One of the 4 bits in the page of numbers, and the pixel that it chooses in the palette at 8, 12.
	PutPacked(mem, 16, 0, 5 << 16);
	PutPacked(mem, 13, 12, 200 * 0x01010101u);
	// Another one in the second page, which chooses from the second row of the palette at 72, 14.
	PutPacked(mem, 64 + 16, 0, 9 << 16);
	PutPacked(mem, 73, 13, 210 * 0x01010101u);

	const Collector out = Pictures(mem);
	const Picture* map = Find(out, "map");
	ASSERT_TRUE(map);
	ASSERT_EQ(map->width, 256);
	ASSERT_EQ(map->height, 256);
	const auto index = [&](u32 x, u32 y) { return map->pixels[y * 256 + x] >> 16 & 0xff; };
	EXPECT_EQ(map->pixels[0] >> 24, 0xffu);
	const auto palette = [](u32 column, u32 row) { return row * 8 + column / 8; };
	// Where the game's own unpacking has these: across, down, and the place of the palette.
	for (const auto& [right, down, column, row] : std::initializer_list<std::array<u32, 4>>{{0, 0, 8, 14}, {1, 0, 8, 12}, {2, 0, 8, 6}, {3, 0, 8, 4},
			 {4, 0, 8, 30}, {5, 0, 8, 28}, {6, 0, 8, 22}, {7, 0, 8, 20}, {0, 1, 0, 14}, {7, 1, 0, 20}, {0, 2, 8, 10}, {3, 2, 8, 0}, {7, 3, 0, 16},
			 {0, 4, 40, 14}, {7, 4, 40, 20}})
		EXPECT_EQ(index(right * 32 + 21, down * 16 + 11), palette(column, row)) << right << ' ' << down;
	EXPECT_EQ(index(32, 0), 200u);
	EXPECT_EQ(index(33, 0), palette(8, 12)) << "only that one";
	EXPECT_EQ(index(32, 128), 210u);
}

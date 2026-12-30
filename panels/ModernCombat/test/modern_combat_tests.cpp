// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "panels/ModernCombat/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"
#include "GamePanels/GuestMemory.h"

using namespace GamePanelTest;

namespace
{
	struct Edition
	{
		Game game;
		u32 player, session, display, boost, goals;
		u32 vehicle_kinds, soldier_kinds, radar_class, radar_wider, weapon_shown, texture_class, fonts;
		u32 radar_left, health, weapon, score, clock, rank;
		u32 draw_health, draw_weapon, draw_score, draw_clock, draw_rank, nothing, flying;
	};

	constexpr Edition US = {Game::ModernCombat,
		0x623404, 0x64493c, 0x644940, 0x644f90, 0x645374, 0x646668, 0x645898, 0x669ab8, 0x637eec, 0x75d00c, 0x6524a0, 0x734c78,
		0x734ce8, 0x66a74c, 0x66a954, 0x669f64, 0x66a6a4, 0x66a85c, 0x346b18, 0x350158, 0x328af0, 0x3446f0, 0x34e5b8, 0x320568, 0x328ba8};
	constexpr Edition EUROPE = {Game::ModernCombatEurope,
		0x623414, 0x6448fc, 0x644900, 0x644f50, 0x645334, 0x646628, 0x645858, 0x669a78, 0x637eac, 0x75d08c, 0x652460, 0x734cf8,
		0x734d68, 0x66a70c, 0x66a914, 0x669f24, 0x66a664, 0x66a81c, 0x3469d0, 0x350010, 0x328948, 0x3445a8, 0x34e470, 0x3201e0, 0x328a00};

	class ModernCombat : public testing::TestWithParam<Edition>
	{
	protected:
		const Game GAME = GetParam().game;
	};

	INSTANTIATE_TEST_SUITE_P(Discs, ModernCombat, testing::Values(US, EUROPE));

	const Edition& Program() { return ModernCombat::GetParam(); }

	constexpr u32 WORLD = 0x700000, PEOPLE = 0x701000, CARS = 0x702000, LEVEL = 0x703000, SESSION = 0x704000;
	constexpr u32 SHOWN = 0x710000, GAUGES = 0x711000, RADAR = 0x712000, BOOST = 0x713000, REWARD = 0x714000, GOALS = 0x715000, NAME = 0x716000,
				  EFFORT = 0x717000, WEAPON_GAUGE = 0x718000, RENDERER = 0x719000;
	constexpr u32 KINDS = 0x720000, NODES = 0x730100, PERSON = 0x740000, SOLDIER = 0x750000, VEHICLE = 0x760000, WEAPONS = 0x770000, SEAT = 0x780000;
	constexpr u32 TEXTS = 0x790000, CORNERS = 0x798000, RIDES = 0x7a0000, STEP = 0x1000;
	constexpr u32 TREE = 0x01000000, HANDLES = 0x01010000, TEXTURES = 0x01020000, PARTS = 0x01030000, FONT = 0x01040000, DATA = 0x01100000;

	constexpr u32 Person(u32 n) { return PERSON + n * STEP; }
	constexpr u32 Soldier(u32 n) { return SOLDIER + n * STEP; }
	constexpr u32 Car(u32 n) { return VEHICLE + n * STEP; }

	u32 Word(const GuestMemory& mem, u32 at) { return Memory{mem.Bytes()}.Read(at); }

	void PutText(GuestMemory& mem, u32 at, std::string_view text)
	{
		for (const char c : text)
			mem.Put(at++, c);
		mem.Put<u8>(at, 0);
	}

	void PutWide(GuestMemory& mem, u32 at, std::string_view text)
	{
		for (const char c : text)
			mem.Put<u16>(at, static_cast<u8>(c)), at += 2;
		mem.Put<u16>(at, 0);
	}

	/// The kinds of soldiers or vehicles: each has a number that leads through a list to what the disc says.
	void PutKind(GuestMemory& mem, u32 lists, u32 list, u32 number, u32 kind)
	{
		mem.Put<u32>(lists, list);
		mem.Put<u32>(list + 0x28, list + 0x100);
		mem.Put<u32>(list + 0x2c, list + 0x100 + 32 * 4);
		mem.Put<u32>(list + 0x100 + number * 4, list + 0x200 + number * 4);
		mem.Put<u32>(list + 0x200 + number * 4, kind);
	}

	/// Puts something at the end of a ring of nodes.
	void PutNode(GuestMemory& mem, u32 head, u32 node, u32 what)
	{
		if (!Word(mem, head))
			mem.Put<std::array<u32, 2>>(head, {head, head});
		const u32 last = Word(mem, head + 4);
		mem.Put<std::array<u32, 3>>(node, {head, last, what});
		mem.Put<u32>(last, node);
		mem.Put<u32>(head + 4, node);
	}

	constexpr u64 ON_RADAR = 1ull << 60, DEAD = 1ull << 42;

	void PutSoldier(GuestMemory& mem, u32 n, u32 side, float x, float z, u64 state)
	{
		mem.Put<u32>(Person(n) + 0x2c, Soldier(n));
		mem.Put<u32>(Person(n) + 0x54, n % 2 << 14 | side << 6 | 1 << 5 | 0x3a000000); // what stands above the side is something else
		mem.Put<u64>(Soldier(n) + 0x458, state);
		mem.Put(Soldier(n) + 0x460, 1.0f);
		mem.Put<std::array<float, 3>>(Soldier(n) + 0xa0, {x, 50, z});
		PutNode(mem, PEOPLE + 0x100, NODES + n * 0x10, Person(n));
	}

	void PutVehicle(GuestMemory& mem, u32 n, u32 type, u32 shown, float x, float z, float ahead_x, float ahead_z)
	{
		const u32 at = Car(n);
		mem.Put<u32>(at + 0x280, shown);
		mem.Put(at + 0x284, 1.0f);
		mem.Put<u32>(at + 0x60, at + 0x800);
		mem.Put(at + 0x800 + 0x20, ahead_x);
		mem.Put(at + 0x800 + 0x28, ahead_z);
		mem.Put(at + 0x800 + 0x30, x);
		mem.Put(at + 0x800 + 0x38, z);
		mem.Put<u32>(at + 0x15c, at + 0x900);
		mem.Put<u16>(at + 0x904, static_cast<u16>(type));
		PutKind(mem, Program().vehicle_kinds, KINDS + 0x1000, type, KINDS + 0x2000 + type * 0x40);
		mem.Put<u32>(KINDS + 0x2000 + type * 0x40 + 0x1c, type);
		PutNode(mem, CARS + 0x100, NODES + 0x1000 + n * 0x10, at);
	}

	void PutSeat(GuestMemory& mem, u32 vehicle, u32 seat, u32 count, u32 person)
	{
		const u32 at = SEAT + vehicle * 0x400, place = at + 0x100 + seat * 0x180;
		mem.Put<std::array<u32, 2>>(Car(vehicle) + 0xf0, {at, at + count * 4});
		mem.Put<u32>(at + seat * 4, place);
		mem.Put<std::array<u32, 2>>(place + 0x148, {Person(person), Soldier(person)});
	}

	void PutWeapon(GuestMemory& mem, u32 n, u32 picture, s32 loaded, s32 spare, s32 size, s32 loads)
	{
		const u32 at = WEAPONS + 0x100 + n * 0x100;
		mem.Put<u32>(WEAPONS + n * 4, at);
		mem.Put<u32>(at + 0xc, at + 0x40);
		mem.Put<u32>(at + 0x10, picture);
		mem.Put<u32>(at + 0x4c, at + 0xb0);
		mem.Put<std::array<s32, 2>>(at + 0x40 + 0x58, {loaded, spare});
		mem.Put<std::array<s32, 2>>(at + 0xb0 + 0x2c, {size, loads});
		mem.Put<std::array<u32, 2>>(Soldier(0) + 0x218, {WEAPONS, WEAPONS + (n + 1) * 4});
	}

	void PutMark(GuestMemory& mem, u32 n, u8 kind, float x, float z, u8 type = 0)
	{
		const u32 at = RADAR + 0x31c + n * 0x1c;
		mem.Put<std::array<u8, 7>>(at, {10, 0, type, kind, 0x81, 0x42, 0xff});
		mem.Put(at + 8, x);
		mem.Put(at + 16, z);
		mem.Put<u32>(RADAR + 0x69c, Word(mem, RADAR + 0x69c) | 1u << n);
	}

	/// On foot in the middle of the map and looking east, with three weapons, two of which the game shows.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put<u32>(0x6231c8, WORLD);
		mem.Put<u32>(Program().player, Person(0));
		mem.Put<u32>(Program().session, SESSION);
		mem.Put<u32>(Program().display, SHOWN);
		mem.Put<u32>(Program().boost, BOOST);
		mem.Put<u32>(Program().goals, GOALS);
		mem.Put<u32>(WORLD + 0x20, PEOPLE);
		mem.Put<u32>(PEOPLE + 0xc, PEOPLE + 0x100);
		mem.Put<u32>(WORLD + 0x30, CARS);
		mem.Put<u32>(CARS + 0x34, CARS + 0x100);
		mem.Put<u32>(WORLD + 0x2c, LEVEL);
		PutText(mem, TEXTS, "field_01");
		mem.Put<std::array<u32, 2>>(LEVEL + 0x30, {TEXTS, TEXTS + 8});

		mem.Put<u32>(SHOWN + 0x5c0, 1);
		mem.Put<u32>(SHOWN + 0x608, 0xfffffdff);
		mem.Put<u32>(SHOWN + 0x60c, GAUGES);
		mem.Put<u32>(SHOWN + 0x630, ~0u);
		mem.Put<u32>(GAUGES + 4, RENDERER);
		mem.Put<u32>(GAUGES + 0x14, WEAPON_GAUGE);
		mem.Put<u32>(GAUGES + 0x2c, NAME);
		mem.Put<u32>(GAUGES + 0x30, EFFORT);
		mem.Put<u32>(GAUGES + 0x40, RADAR);
		mem.Put<u32>(RADAR + 0x14, Program().radar_class);
		mem.Put(RADAR + 0x94, -1.5707964f);
		mem.Put(RADAR + 0x2a0, 400.0f);
		mem.Put(RADAR + 0x2a8, 600.0f);
		mem.Put(RADAR + 0x314, 80.0f);

		PutSoldier(mem, 0, 1, 400, 600, ON_RADAR);
		mem.Put(Person(0) + 0x50, 75.9f);
		mem.Put<u32>(Person(0) + 0x134, REWARD);
		mem.Put<s32>(REWARD + 0xc, 12500);
		mem.Put<u32>(REWARD + 0x14, 3);
		mem.Put(BOOST + 4, 30.0f);
		mem.Put(Soldier(0) + 0x110, 70.0f);
		mem.Put(Soldier(0) + 0x4e0, 140.0f);
		mem.Put<u32>(Soldier(0) + 0x1d8, Soldier(0) + 0x800);
		mem.Put<u16>(Soldier(0) + 0x804, 7);
		PutKind(mem, Program().soldier_kinds, KINDS, 7, KINDS + 0x800);
		mem.Put<u32>(KINDS + 0x800 + 0x8c, 3);
		mem.Put<u32>(Soldier(0) + 0x1e0, Soldier(0) + 0x820);
		mem.Put<u32>(Soldier(0) + 0x844, Soldier(0) + 0x860);
		mem.Put<u32>(Soldier(0) + 0x880, 1);
		mem.Put<u32>(Soldier(0) + 0x208, Soldier(0) + 0x8a0);
		mem.Put<u32>(Soldier(0) + 0x8a4, 1);
		PutWeapon(mem, 0, 20, 25, 125, 25, 6);
		PutWeapon(mem, 1, 18, 5, 10, 5, 3);
		PutWeapon(mem, 2, 19, 1, 2, 1, 3);
		mem.Put<u8>(Program().weapon_shown + 3 * 5 + 2, 1);

		mem.Put<u32>(GOALS + 4, 2);
		mem.Put<std::array<u32, 6>>(GOALS + 8, {TEXTS + 0x100, 0x1234, 0, TEXTS + 0x200, 0x5678, 1});
		PutWide(mem, TEXTS + 0x100, "Reach the bridge");
		PutWide(mem, TEXTS + 0x200, "Hold the caf\xe9");
		mem.Put<std::array<u32, 2>>(NAME + 0x70, {TEXTS + 0x300, TEXTS + 0x400});
		PutWide(mem, TEXTS + 0x300, "CORPORAL");
		PutWide(mem, TEXTS + 0x400, "SOMEBODY");
		return mem;
	}

	struct Seen
	{
		s32 x, y;
		u32 look;
		u32 Kind() const { return look & 7; }
		u32 Type() const { return look >> COMBAT_TYPE_SHIFT & 15; }
		u32 Side() const { return look >> COMBAT_SIDE_SHIFT & 3; }
		u32 Facing() const { return look >> COMBAT_FACING_SHIFT; }
		bool Beyond() const { return look & COMBAT_BEYOND; }
	};

	std::vector<Seen> Marks(const Frame& f)
	{
		std::vector<Seen> marks;
		for (s32 i = 0; i < f[Nearby]; i++)
		{
			const s32* mark = &f[Points + COMBAT_MARKS + i * COMBAT_MARK_SIZE];
			marks.push_back({mark[0] >> 16, mark[0] & 0xffff, static_cast<u32>(mark[1])});
		}
		return marks;
	}

	s32 Weapon(u32 picture, u32 loaded, u32 spare)
	{
		return static_cast<s32>(picture | loaded << COMBAT_ROUNDS_SHIFT | spare << COMBAT_SPARE_SHIFT);
	}

	/// Puts him into the second one of three seats of a vehicle.
	void PutRide(GuestMemory& mem)
	{
		constexpr u32 KIND = KINDS + 0x3000;
		mem.Put<u32>(Person(0) + 0x34, Car(8));
		mem.Put<u32>(Car(8) + 0x90, 1 << 4);
		mem.Put(Car(8) + 0xc0, 75.5f);
		mem.Put<u32>(Car(8) + 0x15c, Car(8) + 0x900);
		mem.Put<u16>(Car(8) + 0x904, 5);
		PutKind(mem, Program().vehicle_kinds, KINDS + 0x1000, 5, KIND);
		PutText(mem, TEXTS + 0x500, "vehicles/truck");
		mem.Put<std::array<u32, 2>>(KIND + 0xc, {TEXTS + 0x500, TEXTS + 0x500 + 14});
		for (const u32 seat : {1u, 2u, 0u})
			PutSeat(mem, 8, seat, 3, seat == 1 ? 0 : 1);
		mem.Put<u32>(SEAT + 8 * 0x400 + 0x100 + 0x148, 0); // nobody drives
		mem.Put<std::array<s32, 4>>(SHOWN + 0x630, {1, 8, 184, 0});
	}
} // namespace

TEST(GamePanels, ModernCombatRecognizesTheEuropeanProgram)
{
	EXPECT_EQ(Identify("SLES-53729", 0x0BC3B265), Game::ModernCombatEurope);
	EXPECT_EQ(Identify("SLES-53729", 0xAE1F3139), Game::None);
	EXPECT_EQ(Identify("SLUS-21026", 0x0BC3B265), Game::None);
}

TEST_P(ModernCombat, ReadsTheSoldier)
{
	const GuestMemory mem = Playing();
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 500);
	EXPECT_EQ(f[Capacity], 1000);
	EXPECT_EQ(f[Kit], 3);
	EXPECT_EQ(f[Pose], 1);
	EXPECT_EQ(f[Played], 75);
	EXPECT_EQ(f[Score], 12500);
	EXPECT_EQ(f[Factor], 0) << "its time is over";
	EXPECT_EQ(f[Boost], 1200);
	EXPECT_EQ(f[Vehicle], 0);
	EXPECT_EQ(f[Effort], 0);
	EXPECT_EQ(f[PrimaryDone], 2);
	EXPECT_NE(f[Scene], 0);
	EXPECT_NE(f[Goals], 0);

	GuestMemory other = mem;
	other.Put(REWARD, 0.5f);
	other.Put(EFFORT + 0xd0, 1.0f);
	other.Put<u32>(EFFORT + 0x60, 3);
	other.Put<u32>(EFFORT + 0x70, 2);
	other.Put(BOOST + 4, 4000.0f);
	other.Put<u32>(Soldier(0) + 0x880, 3);
	const Frame g = other.Read(GAME);
	EXPECT_EQ(g[Factor], 3);
	EXPECT_EQ(g[Effort], 0) << "neither part of it shows";
	EXPECT_EQ(g[Boost], 5000);
	EXPECT_EQ(g[Pose], 2);
}

TEST_P(ModernCombat, ReadsHowTheBattleGoes)
{
	GuestMemory mem = Playing();
	const auto effort = [&] { return static_cast<u32>(mem.Read(GAME)[Effort]); };
	mem.Put<std::array<u32, 2>>(EFFORT + 0x5c, {5, 7});
	mem.Put<u32>(EFFORT + 0x70, 2);
	mem.Put(EFFORT + 0x58, 1.0f);
	EXPECT_EQ(effort(), 0u) << "all of it is away";
	mem.Put(EFFORT + 0xd0, 1.0f);
	EXPECT_EQ(effort(), COMBAT_EFFORT_RING | COMBAT_EFFORT_FOES | 58 << COMBAT_RING_SHIFT);
	mem.Put(EFFORT + 0x6c, 0.5f);
	mem.Put<u32>(EFFORT + 0x64, 3);
	EXPECT_EQ(effort(), COMBAT_EFFORT_RING | COMBAT_EFFORT_WEDGES | 4 << COMBAT_WEDGE_SHIFT | 70 << COMBAT_RING_SHIFT);
	mem.Put<u32>(EFFORT + 0xd8, 1);
	mem.Put<std::array<u32, 2>>(EFFORT + 0x5c, {0, 0});
	mem.Put<u32>(EFFORT + 0x70, 7);
	EXPECT_EQ(effort(), COMBAT_EFFORT_RING | COMBAT_EFFORT_FOES | 50 << COMBAT_RING_SHIFT);
	mem.Put<u32>(EFFORT + 0x60, ~0u);
	EXPECT_EQ(effort(), 0u);

	mem.Put<std::array<u32, 2>>(EFFORT + 0x7c, {EFFORT + 0x200, EFFORT + 0x300});
	mem.Put<std::array<float, 2>>(EFFORT + 0x308, {12.34f, 9.5f});
	EXPECT_EQ(mem.Read(GAME)[TimeLeft], 0) << "it does not run";
	mem.Put<u32>(EFFORT + 0x204, 1);
	EXPECT_EQ(mem.Read(GAME)[TimeLeft], 1234);
	mem.Put<u32>(EFFORT + 0x314, 8);
	EXPECT_EQ(mem.Read(GAME)[TimeLeft], 950);
	mem.Put(EFFORT + 0x30c, NOT_A_NUMBER);
	EXPECT_EQ(mem.Read(GAME)[TimeLeft], 0);
}

TEST_P(ModernCombat, ReadsTheWeaponsThatTheGameShows)
{
	GuestMemory mem = Playing();
	Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Weapons], 2) << "the first is not for this kind of soldier now";
	EXPECT_EQ(f[Selected], 0);
	EXPECT_EQ(f[Clip], 5);
	EXPECT_EQ(f[Reserve], 10);
	EXPECT_EQ(f[Points], Weapon(18, 5, 10));
	EXPECT_EQ(f[Points + 1], Weapon(19, 3, COMBAT_NO_SPARE)) << "single ones count together";

	mem.Put<u8>(Program().weapon_shown + 3 * 5, 1);
	PutWeapon(mem, 1, 18, 7, 9, 20, 1);
	PutWeapon(mem, 2, 63, -1, -1, -1, -1);
	f = mem.Read(GAME);
	ASSERT_EQ(f[Weapons], 3);
	EXPECT_EQ(f[Selected], 1);
	EXPECT_EQ(f[Reserve], -1);
	EXPECT_EQ(f[Points], Weapon(20, 25, 125));
	EXPECT_EQ(f[Points + 1], Weapon(18, 7, COMBAT_NO_SPARE)) << "there is no other load for it";
	EXPECT_EQ(f[Points + 2], Weapon(63, COMBAT_NO_ROUNDS, COMBAT_NO_SPARE)) << "a knife";

	// More than the page has room for, and one without a picture.
	for (u32 i = 0; i < 9; i++)
		PutWeapon(mem, i, i == 1 ? 64 : i, 1, 1, 2, 2);
	for (u32 i = 0; i < 5; i++)
		mem.Put<u8>(Program().weapon_shown + 3 * 5 + i, 1);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Weapons], 4);
	EXPECT_EQ(f[Selected], -1);
	EXPECT_EQ(f[Points + 4], 0);
}

TEST_P(ModernCombat, ReadsTheVehicle)
{
	GuestMemory mem = Playing();
	PutRide(mem);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_NE(f[Vehicle], 0);
	EXPECT_EQ(f[Condition], 755);
	EXPECT_EQ(f[Held], 8);
	EXPECT_EQ(f[Clip], 184);
	EXPECT_EQ(f[Reserve], -1);
	EXPECT_EQ(f[Seats], 1 | 2 << 2 | 2 << 4);
	EXPECT_EQ(f[Health], 500);

	// The display has a list of the vehicles, which the game fills and empties in every frame. It does not matter.
	GuestMemory filled = mem;
	filled.Put<std::array<u32, 2>>(SHOWN + 0x364, {RIDES, RIDES + 3 * 0xd0});
	EXPECT_EQ(filled.Read(GAME), f);

	for (const s32 weapon : {-1, 64})
	{
		mem.Put<s32>(SHOWN + 0x634, weapon);
		EXPECT_EQ(mem.Read(GAME)[Held], -1) << "a seat without a weapon";
	}
	mem.Put<u32>(Car(8) + 0xf4, SEAT + 8 * 0x400 + 20 * 4);
	EXPECT_EQ(mem.Read(GAME)[Seats], 0x5569) << "no more than eight";
}

TEST_P(ModernCombat, WaitsWhileTheGameLooksUpTheVehiclesWeapon)
{
	GuestMemory mem = Playing();
	PutRide(mem);
	ExpectRejected<s32>(mem, GAME, SHOWN + 0x630, -1, "the display has not found his vehicle yet");
	ExpectRejected<u16>(mem, GAME, Car(8) + 0x904, 0xffff, "no such kind");
	for (const float health : {-1.0f, 101.0f, NOT_A_NUMBER})
		ExpectRejected(mem, GAME, Car(8) + 0xc0, health, "no such health");

	// The display leaves some out, and is in none for as long as he is in one of them.
	mem.Put<s32>(SHOWN + 0x630, -1);
	mem.Put<u32>(Car(8) + 0x90, ~(1u << 4));
	EXPECT_EQ(mem.Read(GAME), Playing().Read(GAME));

	PutRide(mem);
	mem.Put<u32>(Person(0) + 0x34, 0);
	mem.Put<u32>(0x90, 1 << 4);
	EXPECT_EQ(mem.Read(GAME)[Valid], 0) << "he has just got up, and may sit down on another seat";
	mem.Put<s32>(SHOWN + 0x630, -1);
	EXPECT_EQ(mem.Read(GAME), Playing().Read(GAME)) << "he has got out";
}

TEST_P(ModernCombat, ReadsAFixedGun)
{
	GuestMemory mem = Playing();
	PutRide(mem);
	mem.Put<u32>(KINDS + 0x3000 + 0x10, TEXTS + 0x500); // the only kind without a name
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Vehicle], 0);
	EXPECT_EQ(f[Condition], 0);
	EXPECT_EQ(f[Seats], 0);
	EXPECT_EQ(f[Held], 8);
	EXPECT_EQ(f[Clip], 184);
	EXPECT_EQ(f[Reserve], -1);
	EXPECT_EQ(f[Weapons], 0) << "the game shows none of his own";
	EXPECT_EQ(f[Selected], -1);
	EXPECT_EQ(f[Health], 500);
}

TEST_P(ModernCombat, PutsOnTheMapWhatTheRadarShows)
{
	GuestMemory mem = Playing();
	PutSoldier(mem, 1, 1, 440, 600, ON_RADAR);
	PutSoldier(mem, 2, 2, 400, 560, ON_RADAR);
	PutSoldier(mem, 3, 2, 400, 590, 0); // nobody has seen that one
	PutSoldier(mem, 4, 2, 400, 580, ON_RADAR | DEAD);
	PutSoldier(mem, 5, 1, 400, 570, ON_RADAR);
	mem.Put<u32>(Person(5) + 0x34, 1); // rides
	PutSoldier(mem, 6, 2, 400, 1000, ON_RADAR);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[East], 1600);
	EXPECT_EQ(f[North], 2400);
	EXPECT_EQ(f[Facing], 90);
	EXPECT_EQ(f[Radar], 192);
	auto marks = Marks(f);
	ASSERT_EQ(marks.size(), 3u);
	EXPECT_EQ(marks[0].Kind(), COMBAT_SOLDIER);
	EXPECT_EQ(marks[0].Side(), COMBAT_FRIENDS);
	EXPECT_EQ(marks[0].x, 1760);
	EXPECT_EQ(marks[0].y, 2400);
	EXPECT_FALSE(marks[0].Beyond());
	EXPECT_EQ(marks[1].Side(), COMBAT_FOES);
	EXPECT_EQ(marks[1].y, 2240);
	EXPECT_TRUE(marks[2].Beyond());
	EXPECT_EQ(marks[2].y, 2400 + 192) << "on the edge, and not where he is";

	PutVehicle(mem, 0, 3, 8, 380, 600, 1, 0);
	PutSeat(mem, 0, 0, 2, 4); // dead
	PutSeat(mem, 0, 1, 2, 1);
	PutVehicle(mem, 1, 9, 0, 390, 600, 0, 1); // nobody has seen it
	PutVehicle(mem, 2, 13, 8, 400, 660, 0, 1); // a gun shows only from near
	PutVehicle(mem, 3, 14, 8, 400, 640, 0, 1);
	PutVehicle(mem, 4, 11, 0xc, 400, 620, 0, 1);
	PutVehicle(mem, 5, 6, 1, 400, 620, 0, 1); // nobody has seen it
	PutVehicle(mem, 7, COMBAT_TYPES + 1, 8, 400, 620, 0, 1); // no such type
	mem.Put<u32>(RADAR + 0x69c, 0);
	PutMark(mem, 0, 0, 0, 600);
	PutMark(mem, 1, 3, 410, 600);
	PutMark(mem, 2, 2, 410, 600); // nothing to see
	PutMark(mem, 3, 4, 420, 600, 2);
	PutMark(mem, 4, 4, 420, 600, 5);
	PutMark(mem, 5, 1, 430, 600);
	PutMark(mem, 6, 0, 410, 610);
	mem.Put<u16>(RADAR + 0x31c + 6 * 0x1c, 0); // new
	PutMark(mem, 7, 0, 410, 610);
	mem.Put<u32>(RADAR + 0x69c, Word(mem, RADAR + 0x69c) & ~(1u << 7)); // gone
	mem.Put<u32>(RADAR + 0x31c + 5 * 0x1c + 0x18, Car(6)); // went with an object
	PutMark(mem, 31, 3 | 8, 0, 0); // goes with an object
	mem.Put<std::array<u32, 2>>(RADAR + 0x31c + 31 * 0x1c + 0x14, {1, Car(6)});
	mem.Put<u32>(Car(6) + 0x60, Car(6) + 0x100);
	PutMark(mem, 30, 3 | 8, 0, 0); // whose object is gone
	mem.Put<u32>(RADAR + 0x31c + 30 * 0x1c + 0x18, Car(6));
	mem.Put(Car(6) + 0x130, 404.0f);
	mem.Put(Car(6) + 0x138, 608.0f);
	f = mem.Read(GAME);
	marks = Marks(f);
	ASSERT_EQ(marks.size(), 11u);
	EXPECT_EQ(marks[0].Kind(), COMBAT_ARROW);
	EXPECT_TRUE(marks[0].Beyond());
	EXPECT_EQ(marks[0].x, 1600 - 192);
	EXPECT_EQ(marks[0].look >> COMBAT_COLOUR_SHIFT, 0x0f0u);
	EXPECT_EQ(marks[1].look >> COMBAT_COLOUR_SHIFT, 0x84fu);
	EXPECT_EQ(marks[2].Kind(), COMBAT_GATE);
	EXPECT_EQ(marks[2].Type(), 2u);
	EXPECT_EQ(marks[3].Kind(), COMBAT_BLIP);
	EXPECT_EQ(marks[3].x, 1720);
	EXPECT_EQ(marks[4].x, 1616);
	EXPECT_EQ(marks[4].y, 2432);
	EXPECT_EQ(marks[5].Kind(), COMBAT_VEHICLE);
	EXPECT_EQ(marks[5].Type(), 3u);
	EXPECT_EQ(marks[5].Side(), COMBAT_FRIENDS);
	EXPECT_EQ(marks[5].Facing(), 90u);
	EXPECT_EQ(marks[6].Type(), 14u);
	EXPECT_EQ(marks[6].Side(), COMBAT_NOBODYS);
	EXPECT_EQ(marks[6].Facing(), 180u);
	EXPECT_EQ(marks[7].Side(), COMBAT_CHOSEN);

	mem.Put<u32>(SHOWN + 0x608, 0xffffffbf);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Radar], 0) << "the game has taken it away";
	EXPECT_EQ(f[Nearby], 0);
}

TEST_P(ModernCombat, FollowsNoListWithoutAnEnd)
{
	GuestMemory mem = Playing();
	for (u32 i = 1; i < 40; i++)
		PutMark(mem, i % 32, 0, 400, 600);
	PutSoldier(mem, 1, 1, 440, 600, ON_RADAR);
	mem.Put<u32>(NODES + 0x10, NODES + 0x10); // leads to itself
	PutVehicle(mem, 0, 3, 8, 380, 600, 1, 0);
	mem.Put<u32>(NODES + 0x1000, NODES + 0x1000);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Nearby], static_cast<s32>(COMBAT_MARK_MOST));
}

TEST_P(ModernCombat, IsThereOnlyWhileHePlays)
{
	const GuestMemory mem = Playing();
	ASSERT_EQ(mem.Read(GAME)[Valid], 1);
	for (const u32 pointer : {0x6231c8u, Program().player, Program().session, Program().display, Program().boost, SHOWN + 0x60c, GAUGES + 0x40, Person(0) + 0x2c, Person(0) + 0x134})
	{
		for (const u32 value : {0u, 1u, 0x02000000u, ~0u})
			ExpectRejected(mem, GAME, pointer, value, "a pointer to nothing");
	}
	ExpectRejected<u32>(mem, GAME, SESSION + 0x2c, 1, "with others");
	ExpectRejected<u32>(mem, GAME, SHOWN + 0x5c0, 0, "a film");
	ExpectRejected(mem, GAME, Person(0) + 0x50, 0.0f, "he still reads his orders");
	ExpectRejected<u32>(mem, GAME, RADAR + 0x14, 0x669f48, "something else is there");
	ExpectRejected<u32>(mem, GAME, LEVEL + 0x34, TEXTS, "no mission");
	ExpectRejected(mem, GAME, Soldier(0) + 0x110, 0.0f, "he is dead");
	ExpectRejected(mem, GAME, Soldier(0) + 0x110, 200.0f, "more than there is");
	ExpectRejected(mem, GAME, Soldier(0) + 0x110, NOT_A_NUMBER, "no number");
	ExpectRejected(mem, GAME, Soldier(0) + 0x4e0, 0.0f, "none at all");
	ExpectRejected<u32>(mem, GAME, KINDS + 0x88c, 9, "no such kind");
	ExpectRejected<u16>(mem, GAME, Soldier(0) + 0x804, 0xffff, "not in the list");
	GuestMemory longer = mem;
	longer.Put<u32>(KINDS + 0x100 + 40 * 4, KINDS + 0x200 + 7 * 4);
	ExpectRejected<u16>(longer, GAME, Soldier(0) + 0x804, 40, "behind the end of the list");
	ExpectRejected<s32>(mem, GAME, REWARD + 0xc, -5, "a score below nothing");
	ExpectRejected<s32>(mem, GAME, WEAPONS + 0x298, 5000, "more rounds than any weapon has");

	// The menu of the pause has no gauges, and the page stays.
	GuestMemory paused = mem;
	paused.Put<u32>(SHOWN + 0x5c0, 0);
	paused.Put<u32>(SHOWN + 0x4ec, 1);
	paused.Put<u32>(SHOWN + 0x318, 1);
	EXPECT_EQ(paused.Read(GAME), mem.Read(GAME));
	ExpectRejected<u32>(paused, GAME, SHOWN + 0x4ec, 3, "the mission is over");

	for (const u32 at : {RADAR + 0x2a0, RADAR + 0x2a8, RADAR + 0x94, RADAR + 0x314})
	{
		GuestMemory bad = mem;
		bad.Put(at, NOT_A_NUMBER);
		const Frame f = bad.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Radar], 0);
	}
	for (const float reach : {0.5f, 4000.0f})
	{
		GuestMemory bad = mem;
		bad.Put(RADAR + 0x314, reach);
		EXPECT_EQ(bad.Read(GAME)[Radar], 0) << reach;
	}
}

TEST_P(ModernCombat, GoalsHaveAnotherNumberWhenTheyChange)
{
	GuestMemory mem = Playing();
	const s32 first = mem.Read(GAME)[Goals];
	mem.Put<u32>(GOALS + 16, 1);
	EXPECT_EQ(mem.Read(GAME)[Goals], first) << "done, but the same";
	EXPECT_EQ(mem.Read(GAME)[PrimaryDone], 3);
	mem.Put<u32>(RADAR + 0x740, 2);
	const s32 second = mem.Read(GAME)[Goals];
	EXPECT_NE(second, first);
	mem.Put<u32>(GOALS + 4, 3);
	EXPECT_NE(mem.Read(GAME)[Goals], second);
	mem.Put<u32>(GOALS + 4, ~0u);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	mem.Put<u32>(Program().goals, 0);
	EXPECT_EQ(mem.Read(GAME)[Goals], 0);
}

namespace
{
	/// The game's functions that draw its gauges, as the tables of its classes have them.
	void PutSwitches(GuestMemory& mem)
	{
		mem.Put<u32>(Program().health, Program().draw_health);
		mem.Put<u32>(Program().weapon, Program().draw_weapon);
		mem.Put<u32>(Program().score, Program().draw_score);
		mem.Put<u32>(Program().clock, Program().draw_clock);
		mem.Put<u32>(Program().rank, Program().draw_rank);
		mem.Put(Program().radar_left, 110.0f);
	}

	/// A texture as the game sends it: a packet for each page, and one for the palette.
	u32 PutTexture(GuestMemory& mem, u32 number, int width, int height, int depth)
	{
		static GSLocalMemory gs;
		const u32 at = TEXTURES + number * 0x20;
		u32 data = DATA + number * 0x40000, start = data;
		data += 0x10;
		const auto packet = [&](const std::vector<u8>& bytes) {
			mem.Put<u32>(data + 0x40, static_cast<u32>(bytes.size() / 16) | 0x8000);
			for (size_t i = 0; i < bytes.size(); i++)
				mem.Put<u8>(data + 0x50 + static_cast<u32>(i), bytes[i]);
			data += 0x50 + static_cast<u32>(bytes.size());
		};
		const int page_height = depth == 4 ? 128 : 64;
		for (int i = 0; i < ((width + 127) / 128) * ((height + page_height - 1) / page_height); i++)
			packet(UploadPixels(gs, std::min(width, 128), std::min(height, page_height), depth));
		if (depth == 8)
		{
			packet(LinearPalette(8));
		}
		else
		{
			for (int i = 0; i < 16; i++)
				gs.WritePixel32(i % 8, i / 8, GsColour(i), 0, 1);
			std::vector<u8> sent;
			for (int i = 0; i < 32; i++)
			{
				const u32 value = gs.ReadPixel16(i % 16, i / 16, 0, 1);
				sent.push_back(static_cast<u8>(value));
				sent.push_back(static_cast<u8>(value >> 8));
			}
			packet(sent);
		}
		mem.Put<std::array<u16, 2>>(at, {static_cast<u16>(width), static_cast<u16>(height)});
		mem.Put<std::array<u32, 3>>(at + 8, {Program().texture_class, start, data - start});
		return at;
	}

	/// Puts a picture into the game's tree of names. Each new one goes to the right of the last.
	u32 PutPicture(GuestMemory& mem, u32 number, std::string_view name, u32 texture, std::array<s32, 4> part = {})
	{
		const u32 node = TREE + 0x100 + number * 0x80, handle = HANDLES + number * 0x20;
		PutText(mem, node + 0x30, name);
		mem.Put<std::array<u32, 2>>(node + 0x10, {node + 0x30, node + 0x30 + static_cast<u32>(name.size())});
		mem.Put<u32>(node + 0x20, handle);
		mem.Put<u32>(number ? node - 0x80 + 0xc : TREE + 4, node);
		mem.Put<u32>(handle, texture);
		if (part[2])
		{
			const u32 parts = PARTS + number * 0x10;
			mem.Put<u32>(handle + 4, parts);
			mem.Put<u32>(parts, parts + 0x2000);
			mem.Put(parts + 0x2000, part);
		}
		return handle;
	}

	GuestMemory WithPictures()
	{
		GuestMemory mem = Playing();
		mem.Put<u32>(RENDERER + 0xac, TREE);
		const u32 map = PutTexture(mem, 0, 256, 256, 4), sheet = PutTexture(mem, 1, 256, 128, 8), small = PutTexture(mem, 2, 32, 32, 8);
		mem.Put<u32>(RADAR + 0x18, PutPicture(mem, 0, "map", map));
		PutPicture(mem, 1, "Hud/Stand", sheet, {130, 60, 147, 82});
		PutPicture(mem, 2, "hud/Minimap/Frustum.tga", small);
		PutPicture(mem, 3, "vehicles/truck", sheet, {0, 0, 56, 30});
		mem.Put<u32>(RADAR + 0x30 + 4 * 4, PutPicture(mem, 4, "tank", sheet, {10, 10, 20, 23}));
		const u32 gun = PutPicture(mem, 5, "gun", sheet, {100, 40, 180, 74});
		PutPicture(mem, 6, "EAFont/Univer24.tga", PutTexture(mem, 3, 256, 128, 4));

		mem.Put<u32>(WEAPON_GAUGE + 0x24, WEAPON_GAUGE + 0x100);
		mem.Put<u32>(WEAPON_GAUGE + 0x104, WEAPON_GAUGE + 0x200);
		mem.Put<std::array<u32, 4>>(WEAPON_GAUGE + 0x208, {0, 0, 18, gun});

		// The font has a B and one letter that it does not have a picture of.
		mem.Put<u32>(Program().fonts, FONT);
		mem.Put<u32>(FONT + 0x118, FONT + 0x1000);
		mem.Put<u16>(FONT + 0x100a, 2);
		mem.Put<u32>(FONT + 0x1014, 0x80);
		mem.Put<std::array<u8, 16>>(FONT + 0x1080, {'B', 0, 10, 15, 20, 0, 30, 0, 0, 2, 242, 0, 0, 0, 11, 0});
		mem.Put<std::array<u8, 16>>(FONT + 0x1090, {' ', 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 4, 0});
		return mem;
	}

	Collector Pictures(const GuestMemory& mem)
	{
		Collector out;
		std::vector<Snapshot> shots = TexturesInMemory(Program().game, ~DISC_PART);
		CaptureMain(shots, mem.Bytes());
		PublishTextures(shots, out.Sink());
		return out;
	}

	const Picture* Find(const Collector& out, std::string_view name)
	{
		const auto it = std::find_if(out.pictures.begin(), out.pictures.end(), [&](const Picture& p) { return p.name == name; });
		return it == out.pictures.end() ? nullptr : &*it;
	}

	float Number(const Picture& picture, u32 row, u32 at)
	{
		const u32 bits = picture.pixels[row * picture.width + at * 2] << 16 | (picture.pixels[row * picture.width + at * 2 + 1] & 0xffff);
		float value;
		std::memcpy(&value, &bits, sizeof(value));
		return value;
	}

	std::string LineOf(const Picture& picture, u32 row)
	{
		std::string text;
		for (int i = 0; i < picture.width / 2; i++)
		{
			const float value = Number(picture, row, i);
			char four[4];
			std::memcpy(four, &value, 4);
			text.append(four, 4);
		}
		return text.substr(0, text.find('\0'));
	}
} // namespace

TEST_P(ModernCombat, TakesItsGaugesOffTheScreen)
{
	GuestMemory mem = Playing();
	PutSwitches(mem);
	ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());

	std::vector<u8> memory = mem.Bytes();
	OwnDisplay display;
	ASSERT_TRUE(display.Update(GAME, memory, Bit(Item::Map), false));
	const Memory m{memory};
	EXPECT_EQ(m.Read<float>(Program().radar_left), 800);
	EXPECT_EQ(m.Read(Program().health), Program().draw_health) << "only the radar was asked for";
	ASSERT_TRUE(display.Update(GAME, memory, Bit(Item::Weapon), false));
	EXPECT_EQ(m.Read(Program().weapon), Program().draw_weapon) << "its rounds have to go too";
	ASSERT_TRUE(display.Update(GAME, memory, ~Bit(Item::Other), false));
	EXPECT_EQ(m.Read(Program().health), Program().nothing);
	EXPECT_EQ(m.Read(Program().score), Program().flying) << "the points that fly to it stay";

	// A state that was saved so finds back.
	OwnDisplay other = AfterLoading();
	EXPECT_TRUE(other.Update(GAME, memory, 0, false));
	EXPECT_EQ(memory, mem.Bytes());

	mem.Put(Program().radar_left, 90.0f);
	memory = mem.Bytes();
	OwnDisplay none;
	EXPECT_FALSE(none.Update(GAME, memory, ~Bit(Item::Other), false)) << "not the place that is known";
	EXPECT_EQ(memory, mem.Bytes());
}

TEST_P(ModernCombat, PutsItsPicturesTogether)
{
	const GuestMemory mem = WithPictures();
	const Collector out = Pictures(mem);
	const Picture* map = Find(out, "map");
	ASSERT_TRUE(map);
	ASSERT_EQ(map->width, 256);
	const Picture* signs = Find(out, "signs");
	ASSERT_TRUE(signs);
	ASSERT_EQ(signs->width, 8 * 36);
	const auto at = [](const Picture* p, int x, int y) { return p->pixels[y * p->width + x]; };
	// Each page of a made-up texture is the same.
	const auto sheet = [](int x, int y) { return ArgbColour(IndexAt(x % 128, y % 64, 8)); };
	EXPECT_EQ(at(signs, 5 * 36 + 9, 7), sheet(130, 60)) << "17 by 22 in the middle of 36";
	EXPECT_EQ(at(signs, 5 * 36 + 9 + 16, 7 + 21), sheet(146, 81));
	EXPECT_EQ(at(signs, 5 * 36 + 8, 7), 0u);
	const Picture* fills = Find(out, "fills");
	ASSERT_TRUE(fills);
	const u32 pixel = sheet(130, 60);
	EXPECT_EQ(at(fills, 5 * 36 + 9, 7), (pixel >> 24) * (pixel >> 8 & 0xff) / 255 << 24 | 0xffffff);
	EXPECT_EQ(at(signs, 7 * 36 + 2, 36 + 2), ArgbColour(IndexAt(0, 0, 8)));
	EXPECT_EQ(at(signs, 4 * 36 + 13, 2 * 36 + 11), sheet(10, 10)) << "the fourth type of vehicle";
	const Picture* weapons = Find(out, "weapons");
	ASSERT_TRUE(weapons);
	EXPECT_EQ(at(weapons, 2 * 80 + 79, 2 * 34 + 33), sheet(179, 73));
	const Picture* letters = Find(out, "letters");
	ASSERT_TRUE(letters);
	EXPECT_EQ(at(letters, 2 * 24 + 3, 2 * 26 + 4), ArgbColour(IndexAt(20, 30, 4)));
	const Picture* wide = Find(out, "wide");
	ASSERT_TRUE(wide);
	EXPECT_EQ(Number(*wide, 'B' - 32, 0), 11);
	EXPECT_EQ(Number(*wide, 0, 0), 4);

	// The page finds a vehicle's picture by the number that the reader has for it.
	GuestMemory riding = mem;
	PutRide(riding);
	const Picture* names = Find(out, "names");
	ASSERT_TRUE(names);
	const float number = Number(*names, 0, 0);
	s32 bits;
	std::memcpy(&bits, &number, 4);
	EXPECT_EQ(bits, riding.Read(GAME)[Vehicle]);

	const Picture* lines = Find(out, "lines");
	ASSERT_TRUE(lines);
	ASSERT_EQ(lines->height, 4);
	EXPECT_EQ(LineOf(*lines, 0), "CORPORAL");
	EXPECT_EQ(LineOf(*lines, 1), "SOMEBODY");
	EXPECT_EQ(LineOf(*lines, 3), "Hold the caf\xe9");
}

TEST_P(ModernCombat, ShowsNoPictureThatIsDamaged)
{
	const GuestMemory mem = WithPictures();
	const auto names = [](const Collector& out) {
		std::string all;
		for (const Picture& p : out.pictures)
			all += p.name + " ";
		return all;
	};
	const std::string all = names(Pictures(mem));
	GuestMemory bad = mem;
	bad.Put<u32>(TEXTURES + 0x10, 0x7fffffff);
	EXPECT_EQ(names(Pictures(bad)), "lines areas ") << "without a map none";
	for (const auto& [address, value] : std::initializer_list<std::pair<u32, u32>>{{TEXTURES + 0x20 + 8, 5}, {TEXTURES + 0x20, 0xffffffff},
			 {TEXTURES + 0x20 + 0xc, 0x01fffff0}, {TEXTURES + 0x20 + 0x10, 0x50000}, {PARTS + 0x2010 + 8, 5000}, {DATA + 0x40000 + 0x50, 0xffffffff},
			 {DATA + 0x40000 + 0x50, 0x8001}, {TREE + 0x100 + 0x80 + 0xc, TREE + 0x100}, {TREE + 0x100 + 0x80 + 0x14, ~0u}, {FONT + 0x1014, 0x7fffffff},
			 {FONT + 0x1084, 0x00780014}, {WEAPON_GAUGE + 0x20c, WEAPON_GAUGE + 0x200}, {HANDLES + 0x20 + 8, 0x7fffffff},
			 {TEXTURES + 0x20, 0x00800200}, {DATA + 0x40000 + 0x50, 0x8000}, {FONT + 0x1014, 0x00fbfff0}, {WEAPON_GAUGE + 0x210, 200}})
	{
		bad = mem;
		bad.Put(address, value);
		const std::string left = names(Pictures(bad));
		EXPECT_TRUE(left.starts_with("map ")) << std::hex << address << " " << left;
		EXPECT_LE(left.size(), all.size());
	}
	bad = mem;
	bad.Put<std::array<s32, 4>>(PARTS + 0x2010, {250, 110, 265, 128}); // over the right edge
	EXPECT_TRUE(names(Pictures(bad)).starts_with("map "));
	bad.Put<u32>(GAUGES + 0x40, 0);
	EXPECT_EQ(names(Pictures(bad)), "");
}

TEST_P(ModernCombat, HasTheAreasToLookAt)
{
	GuestMemory mem = WithPictures();
	mem.Put<u32>(RADAR + 0x740, 0b101);
	for (const u32 i : {0u, 1u, 2u})
		mem.Put<std::array<u32, 2>>(RADAR + 0x6a4 + i * 0x10, {CORNERS + i * 0x100, 3 + i});
	mem.Put<std::array<float, 6>>(CORNERS, {400, 500, 440, 500, 420, 540});
	Collector out = Pictures(mem);
	const Picture* areas = Find(out, "areas");
	ASSERT_TRUE(areas);
	ASSERT_EQ(areas->height, 1 + 3 + 5);
	EXPECT_EQ(Number(*areas, 0, 0), -1);
	EXPECT_EQ(Number(*areas, 2, 0), 0);
	EXPECT_EQ(Number(*areas, 2, 1), 110);
	EXPECT_EQ(Number(*areas, 2, 2), 125);
	EXPECT_EQ(Number(*areas, 4, 0), 2);

	mem.Put<u32>(RADAR + 0x6a8, ~0u);
	out = Pictures(mem);
	EXPECT_EQ(Find(out, "areas")->height, 1 + 48 + 5);
	mem.Put<u32>(RADAR + 0x740, 0);
	out = Pictures(mem);
	EXPECT_EQ(Find(out, "areas")->height, 1);
}

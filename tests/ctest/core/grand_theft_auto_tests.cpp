// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The Grand Theft Auto games' panels: the player and the radar's markers, the icons, and the map and the lettering on the disc.

#include "GamePanels/GamePanelArt.h"
#include "GamePanels/GamePanels.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <memory>
#include <tuple>

using namespace GamePanelTest;

namespace
{
	constexpr u32 CAR = 0x00900000;

	/// One of the programs of a city. The tests are written with the addresses of the first one.
	struct Program
	{
		const char* name;
		Game game;
		std::vector<std::array<u32, 2>> moved = {}; // from an address of the first program on, and where that is here

		u32 Own(u32 address) const
		{
			const auto after = std::ranges::find_if(moved, [&](const auto& place) { return place[0] > address; });
			return after == moved.begin() ? address : address - (*std::prev(after))[0] + (*std::prev(after))[1];
		}
	};

	void PrintTo(const Program& p, std::ostream* out) { *out << p.name; }

	const Program LIBERTY_CITY{"LibertyCity", Game::LibertyCity}, LIBERTY_STORIES{"LibertyStories", Game::LibertyStories};
	const Program VICE_CITY[] = {{"UnitedStates", Game::ViceCity},
		{"Earlier", Game::ViceCityEarlier, {{0x2d9ddc, 0x2d1f08}, {0x2da24c, 0x2d2378}, {0x2dbb5c, 0x2d3934}, {0x4422d0, 0x4386e0}, {0x4b3370, 0x4a95f0},
			{0x4b78b0, 0x4adb28}, {0x4ba2f0, 0x4b0570}, {0x4ba778, 0x4b09f8}, {0x4ba924, 0x4b0b9c}, {0x4bae94, 0x4b1114}, {0x555880, 0x54b580},
			{0x5baf10, 0x5b0a10}, {0x5cb660, 0x5c1160}, {0x5d13c0, 0x5c6ec0}}},
		{"Europe", Game::ViceCityEurope, {{0x2d9ddc, 0x2dad7c}, {0x2da24c, 0x2db1ec}, {0x2dbb5c, 0x2dcafc}, {0x4422d0, 0x4433d0}, {0x4b3370, 0x4b4470},
			{0x4b78b0, 0x4b8ab0}}}};
	const Program SAN_ANDREAS[] = {{"UnitedStates", Game::SanAndreas},
		{"UnitedStates3", Game::SanAndreas3, {{0x600000, 0x600780}, {0x6fe000, 0x6feb60}, {0x700000, 0x700b80}, {0x709000, 0x709b90}}},
		{"Europe", Game::SanAndreasEurope, {{0x600000, 0x600100}}},
		{"Europe2", Game::SanAndreasEurope2, {{0x600000, 0x600880}, {0x6fe000, 0x6fec60}, {0x700000, 0x700c80}, {0x709000, 0x709c90}}}};

	// Vice City, on foot, with the player object at an address of choice.
	GuestMemory ViceCityOnFoot(const Program& p = VICE_CITY[0], u32 player = PLAYER)
	{
		GuestMemory mem;
		mem.Put<u32>(p.Own(0x5d13c0), player);
		mem.Put<u32>(player + 0x40, p.Own(0x4b3370));
		mem.Put<u8>(p.Own(0x4ba778), 23);
		mem.Put<u8>(p.Own(0x4ba77c), 59);
		mem.Put<s32>(p.Own(0x5d1460), -250);
		mem.Put(player + 0x368, 87.6f);
		mem.Put(player + 0x36c, 12.0f);
		mem.Put<u32>(player + 0x610, 0x00a00000);
		mem.Put<u32>(0x00a00000 + 0x20, 3);
		mem.Put(player + 0x30, -123.44f);
		mem.Put(player + 0x34, 987.06f);
		return mem;
	}

	GuestMemory ViceCityDriving(const Program& p)
	{
		GuestMemory mem = ViceCityOnFoot(p);
		mem.Put<u32>(PLAYER + 0x3bc, CAR);
		mem.Put<u8>(PLAYER + 0x3c0, 1);
		mem.Put<u32>(CAR + 0x1a8, PLAYER);
		mem.Put(CAR + 0x30, 50.0f);
		mem.Put(CAR + 0x34, 60.0f);
		mem.Put(CAR + 0x6c, 0.3f);
		mem.Put(CAR + 0x70, -0.4f);
		mem.Put(CAR + 0x204, 640.0f);
		return mem;
	}

	bool IsSanAndreas(Game game)
	{
		return std::ranges::any_of(SAN_ANDREAS, [&](const Program& program) { return program.game == game; });
	}

	GuestMemory LibertyCityOnFoot()
	{
		GuestMemory mem;
		mem.Put<u32>(0x510380, PLAYER);
		mem.Put<u32>(PLAYER + 0x50, 0x412080);
		mem.Put<u32>(PLAYER + 0x560, 0x00a00000);
		return mem;
	}

	GuestMemory LibertyStoriesOnFoot()
	{
		GuestMemory mem;
		mem.Put<u32>(0x408e40, PLAYER);
		mem.Put<u32>(PLAYER + 0x5c, 0x3cb278);
		return mem;
	}

	GuestMemory SanAndreasArmed(const Program& p)
	{
		GuestMemory mem;
		mem.Put<u32>(p.Own(0x7095d0), PLAYER);
		mem.Put<u32>(p.Own(0x7095d4), 0x00a00000);
		mem.Put<u32>(PLAYER, p.Own(0x65bdb0));
		mem.Put<u32>(PLAYER + 0x4b8, p.Own(0x7095d4));
		mem.Put<u8>(p.Own(0x66b7ac), 7);
		mem.Put<u8>(p.Own(0x66b7b0), 13);
		mem.Put<s32>(p.Own(0x7096b8), 350);
		mem.Put(PLAYER + 0x580, 100.0f);
		mem.Put(PLAYER + 0x588, 25.0f);
		mem.Put<u32>(0x00a00000 + 0x2c, 6);
		mem.Put<u32>(PLAYER + 0x14, 0x00b00000);
		mem.Put(0x00b00000 + 0x30, 2495.0f);
		mem.Put(0x00b00000 + 0x34, -1687.0f);
		mem.Put<u8>(PLAYER + 0x758, 2);
		mem.Put<u32>(PLAYER + 0x5e0 + 28 * 2, 22);
		mem.Put<u32>(PLAYER + 0x5e0 + 28 * 2 + 8, 7);
		mem.Put<u32>(PLAYER + 0x5e0 + 28 * 2 + 12, 40);
		return mem;
	}

	class SanAndreas : public testing::TestWithParam<Program>
	{
	protected:
		const Program& program = GetParam();
		const Game GAME = program.game;

		u32 Own(u32 address) const { return program.Own(address); }
		GuestMemory Armed() const { return SanAndreasArmed(program); }

		u32 PutMarker(GuestMemory& mem, u32 index, u32 kind, float x, float y, u8 icon = 0, u32 colour = 0) const
		{
			const u32 at = Own(0x701f00) + index * 0x28;
			mem.Put<u32>(at, colour);
			mem.Put(at + 8, x);
			mem.Put(at + 0xc, y);
			mem.Put<u8>(at + 0x24, icon);
			mem.Put<u8>(at + 0x25, 3); // bright, in use
			mem.Put<u8>(at + 0x26, 2 | kind << 2);
			return at;
		}
	};
	INSTANTIATE_TEST_SUITE_P(GamePanels, SanAndreas, testing::ValuesIn(SAN_ANDREAS), [](const auto& info) { return info.param.name; });

	class ViceCity : public testing::TestWithParam<Program>
	{
	protected:
		const Program& program = GetParam();
		const Game GAME = program.game;

		u32 Own(u32 address) const { return program.Own(address); }
		GuestMemory OnFoot(u32 player = PLAYER) const { return ViceCityOnFoot(program, player); }
		GuestMemory Driving() const { return ViceCityDriving(program); }

		/// An entry in the list of the radar, shown at this place on the ground.
		u32 PutMarker(GuestMemory& mem, u32 index, u32 kind, float x, float y, u16 icon = 0, u32 colour = 0) const
		{
			const u32 at = Own(0x5cb660) + index * 0x38;
			mem.Put<u32>(at, colour);
			mem.Put<u32>(at + 4, kind);
			mem.Put(at + 0xc, x);
			mem.Put(at + 0x10, y);
			mem.Put<u8>(at + 0x26, 1);
			mem.Put<u8>(at + 0x27, 1);
			mem.Put<u16>(at + 0x32, 2);
			mem.Put<u16>(at + 0x34, icon);
			return at;
		}
	};
	INSTANTIATE_TEST_SUITE_P(GamePanels, ViceCity, testing::ValuesIn(VICE_CITY), [](const auto& info) { return info.param.name; });

	/// A marker of a city's radar, in metres.
	struct ReadMarker
	{
		float x, y;
		u32 icon, colour; // the icon's number is 0 for a marker without one, which has the values below
		bool near;
		u32 size = 0;
		MarkerForm form = MarkerForm::Square;

		bool operator==(const ReadMarker&) const = default;
	};

	void PrintTo(const ReadMarker& k, std::ostream* out)
	{
		*out << k.icon << (k.near ? " near" : "") << " at " << k.x << "," << k.y << " in " << std::hex << k.colour << std::dec
			 << " size " << k.size << " form " << static_cast<u32>(k.form);
	}

	std::vector<ReadMarker> MarkersOf(const Frame& f)
	{
		EXPECT_EQ(f[Valid], 1);
		std::vector<ReadMarker> list;
		for (s32 i = 0; i < f[Nearby]; i++)
		{
			const s32 place = f[Points + i * MARKER_SIZE];
			const u32 look = f[Points + i * MARKER_SIZE + 1];
			ReadMarker marker{PointX(place) / 10.0f, PointY(place) / 10.0f, look & 0x3f, look >> 8, (look & MARKER_NEAR) != 0};
			if (look & MARKER_PLAIN)
			{
				marker.icon = 0;
				marker.size = look >> 2 & 15;
				marker.form = static_cast<MarkerForm>(look & 3);
			}
			else
				EXPECT_NE(marker.icon, 0u);
			list.push_back(marker);
		}
		return list;
	}

	// The kinds of marker, in the numbers all the cities use.
	constexpr u32 ON_VEHICLE = 1, ON_PERSON = 2, ON_OBJECT = 3, AT_PLACE = 4, AT_CONTACT = 5, ON_PICKUP = 7;

	// The game's list of one kind of object, and where the object with this index is.
	constexpr u32 LISTS = 0x00a10000, NUMBERS = 0x00a11000, OBJECT = 7, HANDLE = OBJECT << 8 | 0x25;

	u32 PutObjectList(GuestMemory& mem, u32 pointer, u32 size)
	{
		constexpr u32 objects = 0x00d00000;
		mem.Put<u32>(pointer, LISTS);
		mem.Put<u32>(LISTS, objects);
		mem.Put<u32>(LISTS + 4, NUMBERS);
		mem.Put<u32>(LISTS + 8, OBJECT + 1);
		mem.Put<u8>(NUMBERS + OBJECT, 0x25);
		return objects + OBJECT * size;
	}

	void PutPlace(GuestMemory& mem, u32 addr, float x, float y, float z = 0)
	{
		mem.Put(addr, x);
		mem.Put(addr + 4, y);
		mem.Put(addr + 8, z);
	}
} // namespace

TEST_P(ViceCity, ReadsWhatTheDisplayShows)
{
	const Frame f = OnFoot().Read(GAME);
	EXPECT_EQ(f[Id], static_cast<s32>(GAME));
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Hour], 23);
	EXPECT_EQ(f[Minute], 59);
	EXPECT_EQ(f[Money], -250);
	EXPECT_EQ(f[Health], 87);
	EXPECT_EQ(f[Armour], 12);
	EXPECT_EQ(f[Wanted], 3);
	EXPECT_EQ(f[East], -1234);
	EXPECT_EQ(f[North], 9871);
	EXPECT_EQ(f[Vehicle], 0);
	EXPECT_EQ(f[Clip], -1);
}

TEST_P(ViceCity, TakesPositionAndSpeedFromTheVehicle)
{
	const Frame f = Driving().Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Vehicle], 1);
	EXPECT_EQ(f[East], 500);
	EXPECT_EQ(f[North], 600);
	EXPECT_EQ(f[Speed], 90); // 0.5 m per 20 ms
	EXPECT_EQ(f[Condition], 640);
}

TEST_P(ViceCity, AVehicleLeftBehindIsNotDriven)
{
	const auto on_foot = [&](const GuestMemory& mem, const char* what) {
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1) << what;
		EXPECT_EQ(f[Vehicle], 0) << what;
		EXPECT_EQ(f[East], -1234) << what;
	};
	GuestMemory mem = Driving();
	mem.Put<u8>(PLAYER + 0x3c0, 0);
	on_foot(mem, "not aboard");
	mem = Driving();
	mem.Put<u32>(CAR + 0x1a8, 0x00810000);
	on_foot(mem, "somebody else drives");
	mem = Driving();
	mem.Put<u32>(PLAYER + 0x3bc, CAR + 2);
	on_foot(mem, "vehicle pointer is not aligned");
}

TEST_P(ViceCity, AVehicleWithBrokenNumbersShowsNoSpeed)
{
	for (const float velocity : {10.0f, -11.0f, NOT_A_NUMBER})
	{
		GuestMemory mem = Driving();
		mem.Put(CAR + 0x6c, velocity);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Vehicle], 0);
		EXPECT_EQ(f[Speed], 0);
	}
}

TEST_P(ViceCity, RejectsAnythingThatDoesNotHoldTogether)
{
	const GuestMemory good = OnFoot();
	ASSERT_EQ(good.Read(GAME)[Valid], 1);
	const Game game = GAME;
	ExpectRejected<u32>(good, game, Own(0x5d13c0), 0, "no player");
	ExpectRejected<u32>(good, game, Own(0x5d13c0), 0x80800000, "player pointer outside memory");
	ExpectRejected<u32>(good, game, PLAYER + 0x40, 0x4b3374, "not a player object");
	ExpectRejected<u8>(good, game, Own(0x4ba778), 24, "hour");
	ExpectRejected<u8>(good, game, Own(0x4ba77c), 60, "minute");
	ExpectRejected(good, game, PLAYER + 0x368, -1.0f, "negative health");
	ExpectRejected(good, game, PLAYER + 0x368, NOT_A_NUMBER, "health is not a number");
	ExpectRejected(good, game, PLAYER + 0x368, 10000.0f, "health too high");
	ExpectRejected(good, game, PLAYER + 0x36c, -1.0f, "negative armour");
	ExpectRejected(good, game, PLAYER + 0x36c, 10000.0f, "armour too high");
	ExpectRejected<u32>(good, game, PLAYER + 0x610, 0, "no wanted record");
	ExpectRejected<s32>(good, game, 0x00a00000 + 0x20, 7, "seven stars");
	ExpectRejected<s32>(good, game, 0x00a00000 + 0x20, -1, "negative stars");
	ExpectRejected(good, game, PLAYER + 0x30, 50000.0f, "off the map");
	ExpectRejected(good, game, PLAYER + 0x34, NOT_A_NUMBER, "position is not a number");
}

// The same player object is whole in each of these places. Only the pointer to it is wrong.
TEST(GamePanels, PointersAreCheckedBeforeTheyAreFollowed)
{
	const auto valid = [](u32 player) { return ViceCityOnFoot(VICE_CITY[0], player).Read(Game::ViceCity)[Valid] != 0; };
	EXPECT_TRUE(valid(0x00100000));
	EXPECT_TRUE(valid(0x01fff000));
	EXPECT_FALSE(valid(0x000ffffc)) << "below the program";
	EXPECT_FALSE(valid(0x01fff004)) << "too close to the end of memory";
	EXPECT_FALSE(valid(PLAYER + 1)) << "not aligned";
	EXPECT_FALSE(valid(PLAYER + 2)) << "not aligned";
}

TEST_P(SanAndreas, ReadsAmmunitionAndItsOwnPositionRecord)
{
	const GuestMemory good = Armed();
	const Frame f = good.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Hour], 7);
	EXPECT_EQ(f[Money], 350);
	EXPECT_EQ(f[Health], 100);
	EXPECT_EQ(f[Armour], 25);
	EXPECT_EQ(f[Wanted], 6);
	EXPECT_EQ(f[East], 24950);
	EXPECT_EQ(f[North], -16870);
	EXPECT_EQ(f[Clip], 7);
	EXPECT_EQ(f[Reserve], 33);

	// The other revisions' addresses hold nothing here.
	for (const Program& other : SAN_ANDREAS)
	{
		if (other.game != GAME)
			ExpectInvalid(good, other.game, other.name);
	}
	ExpectRejected<u32>(good, GAME, PLAYER + 0x4b8, Own(0x7095d8), "player does not point back");
	ExpectRejected<u32>(good, GAME, Own(0x7095d4), 0, "no extra data");
	ExpectRejected<u32>(good, GAME, PLAYER + 0x14, 0, "no position record");
}

TEST_P(SanAndreas, ShowsOneNumberForAWeaponThatLoadsOneRound)
{
	GuestMemory mem = Armed();
	mem.Put<u8>(PLAYER + 0x758, 7);
	mem.Put<u32>(PLAYER + 0x5e0 + 28 * 7, 35);
	mem.Put<u32>(PLAYER + 0x5e0 + 28 * 7 + 8, 1);
	mem.Put<u32>(PLAYER + 0x5e0 + 28 * 7 + 12, 200);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Clip], 200);
	EXPECT_EQ(f[Reserve], -1);
}

TEST_P(SanAndreas, ShowsFuelInTenths)
{
	GuestMemory mem = Armed();
	mem.Put<u8>(PLAYER + 0x758, 7);
	mem.Put<u32>(PLAYER + 0x5e0 + 28 * 7, 37);
	mem.Put<u32>(PLAYER + 0x5e0 + 28 * 7 + 8, 500);
	mem.Put<u32>(PLAYER + 0x5e0 + 28 * 7 + 12, 700);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Clip], 50);
	EXPECT_EQ(f[Reserve], 20);
}

TEST_P(SanAndreas, HidesAmmunitionItCannotTrust)
{
	const auto no_ammo = [&](GuestMemory mem, const char* what) {
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1) << what;
		EXPECT_EQ(f[Clip], -1) << what;
		EXPECT_EQ(f[Reserve], 0) << what;
	};
	GuestMemory mem = Armed();
	mem.Put<u8>(PLAYER + 0x758, 0);
	no_ammo(mem, "fists");
	mem = Armed();
	mem.Put<u8>(PLAYER + 0x758, 10);
	no_ammo(mem, "slot without rounds");
	mem = Armed();
	mem.Put<u32>(PLAYER + 0x5e0 + 28 * 2 + 8, 41);
	no_ammo(mem, "more in the magazine than in all");
	mem = Armed();
	mem.Put<u32>(PLAYER + 0x5e0 + 28 * 2 + 12, 100000);
	no_ammo(mem, "too many rounds");
}

TEST_P(ViceCity, SaysWhereHeFaces)
{
	const auto facing = [&](float x, float y) {
		GuestMemory mem = OnFoot();
		PutPlace(mem, PLAYER + 0x10, x, y);
		return mem.Read(GAME)[Facing];
	};
	EXPECT_EQ(facing(0, 1), 0);
	EXPECT_EQ(facing(1, 0), 90);
	EXPECT_EQ(facing(-0.5f, 0.5f), -45);
	EXPECT_EQ(std::abs(facing(0, -1)), 180);
	EXPECT_EQ(facing(NOT_A_NUMBER, 1), 0);

	GuestMemory mem = Driving();
	PutPlace(mem, PLAYER + 0x10, 1, 0);
	PutPlace(mem, CAR + 0x10, -1, 0);
	EXPECT_EQ(mem.Read(GAME)[Facing], -90) << "the vehicle's direction";
}

TEST_P(ViceCity, MarkersHaveTheGamesIconsAndColours)
{
	GuestMemory mem = OnFoot(); // at -123, 987
	PutMarker(mem, 0, AT_PLACE, -100, 987, 24, 5);
	PutMarker(mem, 3, AT_CONTACT, -123.44f, 1187, 0, 4);
	mem.Put<u8>(PutMarker(mem, 5, AT_PLACE, -423, 987, 0, 4) + 0x26, 0); // dim
	PutMarker(mem, 74, AT_PLACE, 1500, -1500, 0, 0x123456ff);
	EXPECT_EQ(MarkersOf(mem.Read(GAME)),
		(std::vector<ReadMarker>{{-100, 987, 24, 0xff00ff, false}, {-123.4f, 1187, 0, 0xffff00, false},
			{-423, 987, 0, 0x7f7f00, false}, {1500, -1500, 0, 0x123456, false}}));
}

TEST_P(ViceCity, MarkersFollowTheGamesRules)
{
	const u32 mission = Own(0x4ba2f0), script = Own(0x555880);
	// What is left of one marker 100 m away after a change to it.
	const auto shown = [&](u32 kind, auto change) {
		GuestMemory mem = OnFoot();
		change(mem, PutMarker(mem, 1, kind, -23, 987, 3, 1));
		return MarkersOf(mem.Read(GAME)).size();
	};
	const auto nothing = [&](GuestMemory&, u32) {};
	EXPECT_EQ(shown(AT_PLACE, nothing), 1u);
	EXPECT_EQ(shown(AT_CONTACT, nothing), 1u);
	EXPECT_EQ(shown(0, nothing), 0u);
	EXPECT_EQ(shown(6, nothing), 0u);
	EXPECT_EQ(shown(AT_PLACE, [](GuestMemory& mem, u32 at) { mem.Put<u8>(at + 0x27, 0); }), 0u) << "not in use";
	for (const u16 display : {0, 1, 2, 3, 4})
	{
		EXPECT_EQ(shown(AT_PLACE, [&](GuestMemory& mem, u32 at) { mem.Put<u16>(at + 0x32, display); }), display == 2 || display == 3)
		    << display;
	}

	const auto on_mission = [&](GuestMemory& mem, u32) {
		mem.Put<u32>(mission, 0x4e4);
		mem.Put<u32>(script + 0x4e4, 1);
	};
	EXPECT_EQ(shown(AT_PLACE, on_mission), 1u);
	EXPECT_EQ(shown(AT_CONTACT, on_mission), 0u) << "nobody waits for the player during a mission";

	// The panel's map ends 660 m from the player at its widest.
	const auto near = [&](float distance) {
		return shown(AT_PLACE, [&](GuestMemory& mem, u32 at) {
			mem.Put<u8>(at + 0x28, 1);
			mem.Put(at + 0xc, -123.44f + distance);
		});
	};
	EXPECT_EQ(near(655), 1u);
	EXPECT_EQ(near(665), 0u);
	EXPECT_EQ(shown(AT_PLACE, [](GuestMemory& mem, u32 at) { mem.Put(at + 0xc, 3000.0f); }), 1u) << "waits on the rim";

	for (const float broken : {50000.0f, -1e30f, NOT_A_NUMBER})
	{
		for (const u32 axis : {0u, 4u, 8u})
			EXPECT_EQ(shown(AT_PLACE, [&](GuestMemory& mem, u32 at) { mem.Put(at + 0xc + axis, broken); }), 0u) << broken;
	}
	for (const u16 icon : {40, 0xffff})
		EXPECT_EQ(shown(AT_PLACE, [&](GuestMemory& mem, u32 at) { mem.Put(at + 0x34, icon); }), 0u) << "there is no such icon";
}

TEST_P(ViceCity, MarkersWithoutAnIconSayWhetherTheyAreAboveOrBelow)
{
	GuestMemory mem = OnFoot();
	mem.Put(PLAYER + 0x38, 10.0f);
	const u32 at = PutMarker(mem, 0, AT_PLACE, 0, 987);
	mem.Put<s16>(at + 0x30, 3);
	const auto read = [&](float height) {
		mem.Put(at + 0x14, height);
		return MarkersOf(mem.Read(GAME));
	};
	const auto plain = [&](MarkerForm form) { return std::vector<ReadMarker>{{0, 987, 0, 0x712b49, false, 3, form}}; };
	EXPECT_EQ(read(12.0f), plain(MarkerForm::Square));
	EXPECT_EQ(read(12.5f), plain(MarkerForm::Above));
	EXPECT_EQ(read(6.0f), plain(MarkerForm::Square));
	EXPECT_EQ(read(5.5f), plain(MarkerForm::Below));
	mem.Put<u16>(at + 0x34, 9);
	EXPECT_EQ(read(50.0f), (std::vector<ReadMarker>{{0, 987, 9, 0x712b49, false}})) << "an icon is the same at any height";
}

TEST(GamePanels, CityMarkersWithoutAnIconHaveTheGamesSize)
{
	struct City
	{
		Game game;
		GuestMemory mem;
		u32 entry, used, display, icon, size; // the first entry of the list, and offsets into it
	};
	std::vector<City> cities = {{Game::LibertyCity, LibertyCityOnFoot(), 0x509c30, 0x23, 0x2a, 0x2c, 0x28},
		{Game::LibertyStories, LibertyStoriesOnFoot(), 0x3f6360, 0x33, 0x3e, 0x40, 0x3c}};
	for (const Program& p : SAN_ANDREAS)
		cities.push_back({p.game, SanAndreasArmed(p), p.Own(0x701f00), 0x25, 0x26, 0x24, 0x1c});
	for (const Program& p : VICE_CITY)
		cities.push_back({p.game, ViceCityOnFoot(p), p.Own(0x5cb660), 0x27, 0x32, 0x34, 0x30});
	for (const auto& city : cities)
	{
		SCOPED_TRACE(static_cast<int>(city.game));
		const bool san_andreas = IsSanAndreas(city.game);
		GuestMemory mem = city.mem;
		if (!san_andreas)
			mem.Put<u32>(city.entry + 4, AT_PLACE);
		mem.Put<u8>(city.entry + city.used, 2);
		mem.Put<u8>(city.entry + city.display, san_andreas ? 2 | AT_PLACE << 2 : 2);
		for (const auto& [size, shown] : {std::pair<int, u32>(3, 3), {1, 1}, {2, 2}, {0, 0}, {15, 15}, {16, 15}, {32767, 15}, {-1, 0}, {-32768, 0}})
		{
			mem.Put<s16>(city.entry + city.size, static_cast<s16>(size));
			const std::vector<ReadMarker> list = MarkersOf(mem.Read(city.game));
			ASSERT_EQ(list.size(), 1u) << size;
			EXPECT_EQ(list[0].icon, 0u) << size;
			EXPECT_EQ(list[0].size, shown) << size;
			EXPECT_EQ(list[0].form, MarkerForm::Square) << size;
		}
		// Every icon there is leaves the bit free that stands for none.
		for (u32 icon = 1; icon < 256; icon++)
		{
			mem.Put<u8>(city.entry + city.icon, icon);
			const std::vector<ReadMarker> list = MarkersOf(mem.Read(city.game));
			ASSERT_LE(list.size(), icon < MARKER_PLAIN ? 1u : 0u) << icon;
			EXPECT_TRUE(list.empty() || list[0].icon == icon) << icon;
		}
	}
}

TEST_P(ViceCity, MarkersThatAlwaysShowComeFirstWhenThereAreTooMany)
{
	const auto read = [&](u32 always, u32 when_near) {
		GuestMemory mem = OnFoot();
		// The farthest are first in the game's list, and the ones that only show when near are closer than the others.
		for (u32 i = 0; i < always; i++)
			PutMarker(mem, i, AT_PLACE, -23.0f + 10 * (always - i), 987.06f, 1);
		for (u32 i = 0; i < when_near; i++)
			mem.Put<u8>(PutMarker(mem, always + i, AT_PLACE, -123.0f + (when_near - i), 987.06f, 2) + 0x28, 1);
		return MarkersOf(mem.Read(GAME));
	};
	std::vector<ReadMarker> list = read(20, 40);
	ASSERT_EQ(list.size(), size_t(MARKER_COUNT));
	for (u32 i = 0; i < MARKER_COUNT; i++)
	{
		EXPECT_EQ(list[i].near, i >= 20) << i;
		EXPECT_EQ(list[i].x, i < 20 ? -13.0f + 10 * i : -122.0f + (i - 20)) << i;
	}
	list = read(MARKER_COUNT + 5, 10);
	ASSERT_EQ(list.size(), size_t(MARKER_COUNT));
	for (u32 i = 0; i < MARKER_COUNT; i++)
		EXPECT_EQ(list[i].x, -13.0f + 10 * i) << i;
}

TEST_P(ViceCity, MarkersAreWhereTheirObjectsAreNow)
{
	const struct
	{
		u32 kind, pointer, size;
	} kinds[] = {{ON_VEHICLE, Own(0x4ba928), 0x650}, {ON_PERSON, Own(0x4ba924), 0x700}, {ON_OBJECT, Own(0x4ba934), 0x1a0}};
	for (const auto& kind : kinds)
	{
		SCOPED_TRACE(kind.kind);
		GuestMemory mem = OnFoot();
		// The place in the entry itself is not used.
		mem.Put<u32>(PutMarker(mem, 0, kind.kind, 1, 1) + 8, HANDLE);
		const u32 object = PutObjectList(mem, kind.pointer, kind.size);
		PutPlace(mem, object + 0x30, 40, 50);
		EXPECT_EQ(MarkersOf(mem.Read(GAME)), (std::vector<ReadMarker>{{40, 50, 0, 0x712b49, false}}));
		PutPlace(mem, object + 0x30, 41, 50);
		EXPECT_EQ(MarkersOf(mem.Read(GAME)), (std::vector<ReadMarker>{{41, 50, 0, 0x712b49, false}}));

		// Someone in a vehicle is where that is.
		mem.Put<u8>(object + 0x3c0, 1);
		mem.Put<u32>(object + 0x3bc, CAR);
		PutPlace(mem, CAR + 0x30, 60, 70);
		EXPECT_EQ(MarkersOf(mem.Read(GAME)).at(0).x, kind.kind == ON_PERSON ? 60 : 41);
		mem.Put<u32>(object + 0x3bc, 0x03000000);
		EXPECT_EQ(MarkersOf(mem.Read(GAME)).at(0).x, 41);

		const auto gone = [&](u32 addr, auto value, const char* what) {
			GuestMemory bad = mem;
			bad.Put(addr, value);
			EXPECT_TRUE(MarkersOf(bad.Read(GAME)).empty()) << what;
		};
		gone(NUMBERS + OBJECT, u8(0x26), "another object has its place");
		gone(LISTS + 8, u32(OBJECT), "the list is shorter");
		gone(object + 0x30, NOT_A_NUMBER, "the object is nowhere");
		for (const u32 wild : {0u, 4u, 0x00a10002u, 0x01fffffcu, 0x02000000u, 0xfffffffcu})
		{
			gone(kind.pointer, wild, "no list");
			gone(LISTS + 4, wild, "no numbers");
			gone(LISTS, wild, "no objects");
		}
		mem.Put<u32>(LISTS + 8, 0xffffffff);
		mem.Put<u32>(Own(0x5cb660) + 8, 0xffffff25);
		EXPECT_TRUE(MarkersOf(mem.Read(GAME)).empty());
	}
}

TEST_P(SanAndreas, HasTheGamesMarkers)
{
	GuestMemory mem = Armed(); // at 2495, -1687
	PutMarker(mem, 0, AT_PLACE, 2505, -1687, 15, 8);
	mem.Put<u8>(PutMarker(mem, 1, AT_PLACE, 2515, -1687, 10, 8) + 0x25, 7); // near only
	mem.Put<u8>(PutMarker(mem, 2, AT_PLACE, 2525, -1687, 0, 0) + 0x25, 2); // dim
	mem.Put<u8>(PutMarker(mem, 3, AT_PLACE, 2535, -1687, 0, 2) + 0x25, 0x42); // a friend's
	mem.Put<u8>(PutMarker(mem, 4, AT_PLACE, 2545, -1687, 0, 2) + 0x25, 0x83); // a foe's
	mem.Put<u8>(PutMarker(mem, 5, AT_PLACE, 2555, -1687, 5, 8) + 0x25, 1); // not in use
	mem.Put<u8>(PutMarker(mem, 6, AT_PLACE, 2565, -1687, 5, 8) + 0x26, 1 | AT_PLACE << 2); // in the world only
	PutMarker(mem, 7, AT_PLACE, 2575, -1687, 64, 8); // no such icon
	PutMarker(mem, 8, 8, 2585, -1687, 0, 0); // an airstrip
	mem.Put<u8>(PutMarker(mem, 9, AT_PLACE, 2587, -1687, 0, 7) + 0x25, 0xb); // the friend's bit is not for places
	PutMarker(mem, 174, AT_CONTACT, 2595, -1687, 33, 8);
	const std::vector<ReadMarker> shown = {{2505, -1687, 15, 0xe2c063, false}, {2525, -1687, 0, 0x680f11, false},
		{2535, -1687, 0, 0x1419c8, false}, {2545, -1687, 0, 0xb4191d, false}, {2587, -1687, 0, 0xb4191d, false}, {2595, -1687, 33, 0xe2c063, false},
		{2515, -1687, 10, 0xe2c063, true}};
	EXPECT_EQ(MarkersOf(mem.Read(GAME)), shown);

	mem.Put<u32>(Own(0x66b510), 0x664);
	mem.Put<u32>(Own(0x6b1ff0) + 0x664, 1);
	std::vector<ReadMarker> on_mission = shown;
	on_mission.erase(on_mission.begin() + 5);
	EXPECT_EQ(MarkersOf(mem.Read(GAME)), on_mission);
}

TEST_P(SanAndreas, HasMarkersOnThingsThatMove)
{
	const auto with_object = [&](u32 kind, u32 pointer, u32 size) {
		GuestMemory mem = Armed();
		mem.Put<u32>(PutMarker(mem, 0, kind, 1, 1, 0, 7) + 4, HANDLE);
		return std::pair(mem, PutObjectList(mem, Own(pointer), size));
	};
	for (const auto& [kind, pointer, size] :
		{std::tuple(ON_VEHICLE, 0x66b91cu, 0xa80u), std::tuple(ON_PERSON, 0x66b918u, 0x810u), std::tuple(ON_OBJECT, 0x66b924u, 0x19cu)})
	{
		SCOPED_TRACE(kind);
		auto [first, object] = with_object(kind, pointer, size);
		GuestMemory mem = first;
		PutObjectList(mem, Own(pointer), size);
		// Without a matrix the place is in the object.
		PutPlace(mem, object + 4, 2400, -1600);
		EXPECT_EQ(MarkersOf(mem.Read(GAME)), (std::vector<ReadMarker>{{2400, -1600, 0, 0xb4191d, false}}));
		mem.Put<u32>(object + 0x14, 0x00b10000);
		PutPlace(mem, 0x00b10000 + 0x30, 2410, -1610);
		mem.Put<u8>(Own(0x701f00) + 0x25, 0xb); // friendly
		EXPECT_EQ(MarkersOf(mem.Read(GAME)), (std::vector<ReadMarker>{{2410, -1610, 0, 0x1419c8, false}}));
	}

	GuestMemory mem = Armed();
	const u32 at = PutMarker(mem, 0, ON_PICKUP, 1, 1, 31, 8), pickup = Own(0x803170) + 619 * 32;
	mem.Put<u32>(at + 4, 0x00090000 | 619);
	mem.Put<u16>(pickup + 0x1a, 9);
	mem.Put<s16>(pickup + 0x10, 2400 * 8);
	mem.Put<s16>(pickup + 0x12, -1600 * 8);
	EXPECT_EQ(MarkersOf(mem.Read(GAME)), (std::vector<ReadMarker>{{2400, -1600, 31, 0xe2c063, false}}));
	mem.Put<u16>(pickup + 0x1a, 10);
	EXPECT_TRUE(MarkersOf(mem.Read(GAME)).empty()) << "another pickup has its place";
	mem.Put<u16>(pickup + 32 + 0x1a, 9);
	mem.Put<u32>(at + 4, 0x00090000 | 620);
	EXPECT_TRUE(MarkersOf(mem.Read(GAME)).empty()) << "past the last pickup";
}

TEST_P(SanAndreas, HasMarkersInBuildings)
{
	// Inside, the radar keeps few of its icons.
	GuestMemory mem = Armed();
	for (u8 icon = 0; icon < 64; icon++)
		PutMarker(mem, icon, AT_PLACE, 2495.0f + icon, -1687, icon, 8);
	EXPECT_EQ(MarkersOf(mem.Read(GAME)).size(), size_t(MARKER_COUNT));
	const auto icons = [&](const GuestMemory& from) {
		std::vector<u32> list;
		for (const ReadMarker& marker : MarkersOf(from.Read(GAME)))
			list.push_back(marker.icon);
		return list;
	};
	const std::vector<u32> indoors = {0, 1, 2, 3, 4, 25, 36, 41, 44, 52};
	GuestMemory inside = mem;
	inside.Put<u32>(Own(0x66b868), 3);
	EXPECT_EQ(icons(inside), indoors);
	inside = mem;
	inside.Put<u8>(PLAYER + 0x2f, 3);
	EXPECT_EQ(icons(inside), indoors);

	// A marker inside is drawn at the door: the middle of the way in, plus how far it is from the way out.
	constexpr u32 DOOR = 0x00c10000, WAY_OUT = 0x00c10100;
	mem = Armed();
	const u32 at = PutMarker(mem, 0, AT_PLACE, 303, 204, 41, 8);
	mem.Put<u32>(at + 0x20, DOOR);
	mem.Put<u32>(DOOR + 0x38, WAY_OUT);
	mem.Put(DOOR + 8, 2400.0f);
	mem.Put(DOOR + 0xc, -1600.0f);
	mem.Put(DOOR + 0x10, 2402.0f);
	mem.Put(DOOR + 0x14, -1604.0f);
	mem.Put<u8>(WAY_OUT + 0x32, 5);
	PutPlace(mem, WAY_OUT + 0x20, 300, 200, 1000);
	const std::vector<ReadMarker> outside = {{2404, -1598, 41, 0xe2c063, false}}, unmoved = {{303, 204, 41, 0xe2c063, false}};
	EXPECT_EQ(MarkersOf(mem.Read(GAME)), outside);
	mem.Put<u8>(WAY_OUT + 0x32, 0);
	EXPECT_EQ(MarkersOf(mem.Read(GAME)), unmoved) << "both ends are outdoors";
	mem.Put<u8>(WAY_OUT + 0x32, 5);
	mem.Put<u32>(at + 0x20, 0x02000000);
	EXPECT_EQ(MarkersOf(mem.Read(GAME)), unmoved) << "no door";
	mem.Put<u32>(at + 0x20, DOOR);
	mem.Put<u32>(DOOR + 0x38, 0xfffffffc);
	EXPECT_EQ(MarkersOf(mem.Read(GAME)), unmoved) << "no way out";
}

TEST(GamePanels, LibertyCityAndLibertyStoriesMarkers)
{
	GuestMemory mem;
	mem.Put<u32>(0x510380, PLAYER);
	mem.Put<u32>(PLAYER + 0x50, 0x412080);
	mem.Put<u32>(PLAYER + 0x560, 0x00a00000);
	u32 at = 0x509c30 + 31 * 0x30;
	mem.Put<u32>(at, 2);
	mem.Put<u32>(at + 4, AT_PLACE);
	PutPlace(mem, at + 0xc, 100, 200);
	mem.Put<u16>(at + 0x22, 0x0101);
	mem.Put<u16>(at + 0x2a, 3);
	EXPECT_EQ(MarkersOf(mem.Read(Game::LibertyCity)), (std::vector<ReadMarker>{{100, 200, 0, 0x80a7f3, false}}));
	mem.Put(at + 0x14, 90.0f); // this game does not show how high a target is
	EXPECT_EQ(MarkersOf(mem.Read(Game::LibertyCity)).at(0).form, MarkerForm::Square);
	mem.Put<u16>(at + 0x2c, 20);
	EXPECT_EQ(MarkersOf(mem.Read(Game::LibertyCity)).at(0).icon, 20u);
	mem.Put<u16>(at + 0x2c, 21);
	EXPECT_TRUE(MarkersOf(mem.Read(Game::LibertyCity)).empty());

	mem = {};
	mem.Put<u32>(0x408e40, PLAYER);
	mem.Put<u32>(PLAYER + 0x5c, 0x3cb278);
	at = 0x3f6360 + 74 * 0x50;
	mem.Put<u32>(at, 4);
	mem.Put<u32>(at + 4, AT_CONTACT);
	PutPlace(mem, at + 0xc, 100, 200);
	mem.Put<u16>(at + 0x32, 0x0101);
	mem.Put<u16>(at + 0x3e, 2);
	mem.Put<u16>(at + 0x40, 61);
	// Half as bright as the colour with this number.
	EXPECT_EQ(MarkersOf(mem.Read(Game::LibertyStories)), (std::vector<ReadMarker>{{100, 200, 61, 0x7f7f00, false}}));
	GuestMemory changed = mem;
	changed.Put<u8>(at + 0x34, 1);
	EXPECT_EQ(MarkersOf(changed.Read(Game::LibertyStories)).at(0).near, true);
	changed.Put<u8>(at + 0x42, 1);
	EXPECT_TRUE(MarkersOf(changed.Read(Game::LibertyStories)).empty()) << "hidden";
	// The script's variables are behind a pointer here.
	mem.Put<u32>(0x3d9c10, 0x8c0);
	mem.Put<u32>(0x3cf0f4, 0x00e00000);
	mem.Put<u32>(0x00e00000 + 0x8c0, 1);
	EXPECT_TRUE(MarkersOf(mem.Read(Game::LibertyStories)).empty()) << "a contact during a mission";
	for (const u32 wild : {0u, 0x00e00002u, 0x02000000u, 0xfffffffcu})
	{
		mem.Put<u32>(0x3cf0f4, wild);
		EXPECT_EQ(MarkersOf(mem.Read(Game::LibertyStories)).size(), 1u) << wild;
	}
}

TEST(GamePanels, CityMarkersOfNoiseAreHarmless)
{
	const struct
	{
		Game game;
		GuestMemory mem;
		u32 list, bytes;
	} cities[] = {{Game::ViceCity, ViceCityOnFoot(), 0x5cb660, 75 * 0x38}, {Game::SanAndreas, SanAndreasArmed(SAN_ANDREAS[0]), 0x701f00, 175 * 0x28}};
	u32 seed = 1;
	const auto random = [&]() { return seed = seed * 1664525 + 1013904223, seed >> 8; };
	for (const auto& city : cities)
	{
		GuestMemory mem = city.mem;
		for (int round = 0; round < 200; round++)
		{
			for (u32 i = 0; i < city.bytes; i += 4)
				mem.Put<u32>(city.list + i, random() % 3 ? random() << 8 ^ random() : random() % 16);
			const Frame f = mem.Read(city.game);
			EXPECT_EQ(f[Valid], 1);
			EXPECT_LE(f[Nearby], static_cast<s32>(MARKER_COUNT));
		}
	}
}

// The remaining city discs differ only in their addresses.
TEST(GamePanels, LibertyCityAndLibertyStoriesKeepTheWantedLevelInDifferentPlaces)
{
	GuestMemory mem;
	mem.Put<u32>(0x510380, PLAYER);
	mem.Put<u32>(PLAYER + 0x50, 0x412080);
	mem.Put<u8>(0x4166e8, 30);
	mem.Put(PLAYER + 0x300, 50.0f);
	mem.Put<u32>(PLAYER + 0x560, 0x00a00000);
	mem.Put<u32>(0x00a00000 + 0x18, 2);
	Frame f = mem.Read(Game::LibertyCity);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Minute], 30);
	EXPECT_EQ(f[Health], 50);
	EXPECT_EQ(f[Wanted], 2);

	mem = GuestMemory();
	mem.Put<u32>(0x408e40, PLAYER);
	mem.Put<u32>(PLAYER + 0x5c, 0x3cb278);
	mem.Put<u8>(0x3d9b80, 45);
	mem.Put(PLAYER + 0x4b8, 75.0f);
	mem.Put<u32>(PLAYER + 0x810, 4);
	f = mem.Read(Game::LibertyStories);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Minute], 45);
	EXPECT_EQ(f[Health], 75);
	EXPECT_EQ(f[Wanted], 4);
}

namespace
{
	/// A word that keeps a gauge on the game's own screen, with what counts of it in play and without the gauge.
	struct Gauge
	{
		Item item;
		u32 address, bits, in_play, hidden;
	};

	/// A program of a city with a memory, and its words.
	struct City : Program
	{
		GuestMemory mem;
		std::vector<Gauge> words;
		u32 kind; // where the player's object has the address of its table
	};

	constexpr u32 STARS = 0x66bc8c, STAR_COUNT = 0x66bc88, RADAR = 0x66bca8, TRIP = 0x66bbb4; // of San Andreas

	/// Each city on foot. The words have something else around the bits that count.
	std::vector<City> CitiesInPlay()
	{
		std::vector<City> cities;
		const auto add = [&](const Program& p, GuestMemory mem, u32 kind, std::vector<Gauge> words) {
			for (Gauge& word : words)
			{
				word.address = p.Own(word.address);
				mem.Put<u32>(word.address, (0x25642d25 & ~word.bits) | word.in_play);
			}
			cities.push_back({p, std::move(mem), std::move(words), PLAYER + kind});
		};
		add(LIBERTY_CITY, LibertyCityOnFoot(), 0x50, {{Item::Money, 0x4146f0, 0xff, '$', 0}, {Item::Clock, 0x3fda58, 0xff, '%', 0},
			{Item::Health, 0x2d00b8, ~0u, 0x50200009, 0x1000007b}, {Item::Health, 0x2d0330, ~0u, 0x45010073, 0x10000073},
			{Item::Wanted, 0x2d0550, ~0u, 0x2402005d, 0x10000045}, {Item::Map, 0x2d1850, ~0u, 0x14a30006, 0x10000037}});
		for (const Program& p : VICE_CITY)
		{
			// How far the jumps behind the stars and the map go.
			const u32 stars = p.game == Game::ViceCityEarlier ? 0x7d : 0xa6, map = p.game == Game::ViceCityEurope ? 0x6e : 0x6a;
			add(p, ViceCityOnFoot(p), 0x40, {{Item::Money, 0x4b78b0, 0xff, '$', 0}, {Item::Clock, 0x4bae94, ~0u, 1, 0},
				{Item::Health, 0x2d9ddc, ~0u, 0x1040010e, 0x1000010e}, {Item::Wanted, 0x2da24c, ~0u, 0x10600000 | stars, 0x10000000 | stars},
				{Item::Map, 0x2dbb5c, ~0u, 0x14600000 | map, 0x10000000 | map}});
		}
		for (const Program& p : SAN_ANDREAS)
		{
			add(p, SanAndreasArmed(p), 0, {{Item::Health, 0x663bd0, ~0u, 0x428fbbbc, 0x447a0000}, {Item::Health, 0x663bd8, ~0u, 0x42333334, 0x447a0000},
				{Item::Money, 0x666d50, 0xff, '$', 0}, {Item::Money, 0x666d58, 0xff, '-', 0}, {Item::Ammunition, 0x666d38, 0xff, '%', 0},
				{Item::Ammunition, 0x666d40, 0xff, '%', 0}, {Item::Ammunition, 0x666d48, 0xff, '%', 0}, {Item::Clock, 0x66bca0, ~0u, 1, 0},
				{Item::Wanted, STAR_COUNT, 0x80000000, 0, 0x80000000}, {Item::Wanted, STARS, ~0u, 5, 2}, {Item::Map, RADAR, 0xff, 0, 2}});
		}
		add(LIBERTY_STORIES, LibertyStoriesOnFoot(), 0x5c, {{Item::Money, 0x3d66c8, 0xff, '$', 0}, {Item::Clock, 0x3da078, ~0u, 1, 0},
			{Item::Health, 0x2407f0, ~0u, 0x104000a2, 0x100000a2}, {Item::Wanted, 0x240aa4, ~0u, 0x10400040, 0x10000040},
			{Item::Map, 0x241e1c, ~0u, 0x1440005a, 0x1000005a}});
		return cities;
	}

	std::vector<City> SanAndreasInPlay()
	{
		std::vector<City> cities = CitiesInPlay();
		std::erase_if(cities, [](const City& city) { return !IsSanAndreas(city.game); });
		return cities;
	}

	/// The memory without what goes with the items.
	std::vector<u8> Without(const City& city, u32 items)
	{
		GuestMemory mem = city.mem;
		for (const Gauge& word : city.words)
		{
			if (items & Bit(word.item))
				mem.Put<u32>(word.address, (0x25642d25 & ~word.bits) | word.hidden);
		}
		return mem.Bytes();
	}
} // namespace

namespace
{
	/// Where a city's camera has what decides how its radar is turned. The values of a view are those of the first.
	struct View
	{
		u32 camera, film, active, size, mode, looking, target, before;
	};

	View ViewOf(const Program& p)
	{
		View view = p.game == Game::LibertyCity  ? View{0x4e2df0, 0x4f1913, 0x4e3694, 0x29c, 0x4e2ec0, 0x4e2f2c, 0x4e3004, 0x4e2f14} :
		            p.game == Game::LibertyStories ? View{0x43bbf0, 0x43bcd4, 0x43bcfc, 0x2b0, 0x43be50, 0x43be6c, 0x43c084, 0x43bff0} :
		            IsSanAndreas(p.game)          ? View{0x6fe530, 0x6fe56d, 0x6fe589, 0x238, 0x6fe6b0, 0x6fe6cc, 0x6fe8c0, 0x6fe84c} :
		                                            View{0x5baf10, 0x5baf75, 0x5baf7e, 0x1cc, 0x5bb0ac, 0x5bb0c8, 0x5bb250, 0x5bb220};
		for (u32* address : {&view.camera, &view.film, &view.active, &view.mode, &view.looking, &view.target, &view.before})
			*address = p.Own(*address);
		return view;
	}

	// The modes of a view that the games tell apart, and where a player can look.
	constexpr s16 FROM_ABOVE = 1, BEHIND_PERSON = 4, FROM_EYES = 16, BEHIND_CAR = 18, BEHIND_BOAT = 22, OTHER = 36, PERSON_FROM_ABOVE = 37;
	constexpr u32 BACK = 0, LEFT = 1, RIGHT = 2, AHEAD = 3;

	struct Turning
	{
		City city;
		View view;

		bool HasMatrices() const { return IsSanAndreas(city.game); }
		s32 Read() const { return city.mem.Read(city.game)[Turned]; }

		/// Gives an object a direction and a place, in San Andreas by a matrix.
		void Put(u32 object, u32 matrix, float x, float y, float at_x = 0, float at_y = 0)
		{
			if (HasMatrices())
				city.mem.Put<u32>(object + 0x14, matrix);
			PutPlace(city.mem, (HasMatrices() ? matrix : object) + 0x10, x, y);
			PutPlace(city.mem, (HasMatrices() ? matrix : object) + 0x30, at_x, at_y);
		}

		void Look(s16 mode, u32 where, u32 number = 0)
		{
			city.mem.Put<u8>(view.active, number);
			city.mem.Put<s16>(view.mode + number * view.size, mode);
			city.mem.Put<u32>(view.looking + number * view.size, where);
		}
	};

	/// Each city with the camera to the east, and behind it a car that faces south and is north-east of where the camera was
	/// before the player looked to a side.
	std::vector<Turning> CitiesFromTheWest()
	{
		std::vector<Turning> list;
		for (City& city : CitiesInPlay())
		{
			const View view = ViewOf(city);
			Turning t{std::move(city), view};
			t.Put(t.view.camera, 0x00b10000, 0.9f, 0);
			t.Put(CAR, 0x00b20000, 0, -1, 130, 240);
			for (u32 number = 0; number < 3; number++)
			{
				t.city.mem.Put<u32>(t.view.target + number * t.view.size, CAR);
				PutPlace(t.city.mem, t.view.before + number * t.view.size, 100, 210);
			}
			t.Look(BEHIND_PERSON, AHEAD);
			list.push_back(std::move(t));
		}
		return list;
	}
} // namespace

// Grand Theft Auto III and Vice City print the two without the fraction. The others only have a bar for each.
TEST(GamePanels, ACitysHealthAndArmourAreTheNumbersOfTheGame)
{
	for (City& city : CitiesInPlay())
	{
		SCOPED_TRACE(city.name);
		SCOPED_TRACE(static_cast<int>(city.game));
		const bool bars = IsSanAndreas(city.game) || city.game == Game::LibertyStories;
		const u32 health = PLAYER + (city.game == Game::LibertyCity ? 0x300 : city.game == Game::LibertyStories ? 0x4b8 : bars ? 0x580 : 0x368);
		const u32 armour = health + (IsSanAndreas(city.game) ? 8 : 4);
		city.mem.Put(health, 92.61f);
		city.mem.Put(armour, 40.5f);
		Frame f = city.mem.Read(city.game);
		EXPECT_EQ(f[Health], bars ? 93 : 92);
		EXPECT_EQ(f[Armour], bars ? 41 : 40);
		// He is alive with less than one, and the page stays.
		city.mem.Put(health, 0.9f);
		f = city.mem.Read(city.game);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Health], bars ? 1 : 0);
	}
}

TEST(GamePanels, ACitysMapIsTurnedAsTheCameraLooks)
{
	for (Turning& t : CitiesFromTheWest())
	{
		SCOPED_TRACE(static_cast<u32>(t.city.game));
		EXPECT_EQ(t.Read(), -900) << "what is in the east is at the top";
		t.Put(t.view.camera, 0x00b10000, -0.5f, 0.5f);
		EXPECT_EQ(t.Read(), 450);
		t.Put(t.view.camera, 0x00b10000, 0.01f, 1);
		EXPECT_EQ(t.Read(), -6) << "in tenths of a degree";
		t.Put(t.view.camera, 0x00b10000, 0, 1);
		EXPECT_EQ(t.Read(), 0);
	}
}

TEST(GamePanels, ACitysMapDoesNotTurnWhenThePlayerLooksAside)
{
	for (Turning& t : CitiesFromTheWest())
	{
		SCOPED_TRACE(static_cast<u32>(t.city.game));
		for (const u32 number : {0, 1, 2})
		{
			for (const s16 mode : {BEHIND_PERSON, BEHIND_CAR, BEHIND_BOAT})
			{
				for (const u32 where : {LEFT, RIGHT})
				{
					t.Look(mode, where, number);
					EXPECT_EQ(t.Read(), -450) << "from where the camera was to what it follows, view " << number << " mode " << mode;
				}
				t.Look(mode, BACK, number);
				EXPECT_EQ(std::abs(t.Read()), IsSanAndreas(t.city.game) ? 1800 : 450) << "back, view " << number << " mode " << mode;
				t.Look(mode, AHEAD, number);
				EXPECT_EQ(t.Read(), -900);
			}
			t.Look(FROM_EYES, LEFT, number);
			EXPECT_EQ(std::abs(t.Read()), 1800) << "the way he sits";
			t.Look(OTHER, LEFT, number);
			EXPECT_EQ(t.Read(), -900) << "left over from another mode";
		}
	}
}

TEST(GamePanels, ACityFromAboveHasNorthAtTheTop)
{
	for (Turning& t : CitiesFromTheWest())
	{
		SCOPED_TRACE(static_cast<u32>(t.city.game));
		for (const s16 mode : {FROM_ABOVE, PERSON_FROM_ABOVE})
		{
			t.Look(mode, AHEAD);
			EXPECT_EQ(t.Read(), t.city.game == Game::LibertyCity ? 0 : -900);
		}
	}
}

TEST(GamePanels, ACitysMapStaysAsItIsInAFilm)
{
	for (Turning& t : CitiesFromTheWest())
	{
		SCOPED_TRACE(static_cast<u32>(t.city.game));
		GuestMemory& mem = t.city.mem;
		mem.Put<u8>(t.view.film, 1);
		EXPECT_EQ(t.Read(), KEEPS_TURN);
		mem.Put<u8>(t.view.film, 0);
		EXPECT_EQ(t.Read(), -900);

		// And where the camera makes no sense, with the rest of the panel as always.
		t.Look(BEHIND_CAR, LEFT);
		for (const u32 wild : {0u, CAR + 2, 0x02000000u, 0xfffffffcu})
		{
			mem.Put<u32>(t.view.target, wild);
			EXPECT_EQ(t.Read(), KEEPS_TURN) << std::hex << wild;
		}
		t.Look(BEHIND_CAR, AHEAD);
		for (const float broken : {NOT_A_NUMBER, 1e30f, -std::numeric_limits<float>::infinity()})
		{
			t.Put(t.view.camera, 0x00b10000, broken, 0);
			EXPECT_EQ(t.Read(), KEEPS_TURN);
			t.Put(t.view.camera, 0x00b10000, 0, broken);
			EXPECT_EQ(t.Read(), KEEPS_TURN);
		}
		t.Put(t.view.camera, 0x00b10000, 1, 0);
		mem.Put<u8>(t.view.active, 3);
		EXPECT_EQ(t.Read(), KEEPS_TURN);
		EXPECT_EQ(mem.Read(t.city.game)[Valid], 1);
	}
}

TEST(GamePanels, ACameraOfSanAndreasCanDoWithoutAMatrix)
{
	for (Turning& t : CitiesFromTheWest())
	{
		if (!t.HasMatrices())
			continue;
		t.city.mem.Put<u32>(t.view.camera + 0x14, 0);
		t.city.mem.Put(t.view.camera + 0x10, 0.5f); // counterclockwise, in radians
		EXPECT_EQ(t.Read(), 286);
	}
}

TEST(GamePanels, EachGaugeOfACityLeavesTheScreenByItself)
{
	for (const City& city : CitiesInPlay())
	{
		SCOPED_TRACE(static_cast<int>(city.game));
		ExpectTheReaderDoesNotNotice(city.game, city.mem.Bytes());
		GuestMemory mem = city.mem;
		OwnDisplay display;
		u32 all = 0;
		for (const Gauge& word : city.words)
		{
			all |= Bit(word.item);
			display.Update(city.game, mem.Bytes(), Bit(word.item), false);
			EXPECT_EQ(mem.Bytes(), Without(city, Bit(word.item))) << std::hex << word.address;
		}
		EXPECT_TRUE(display.Update(city.game, mem.Bytes(), all, false));
		EXPECT_EQ(mem.Bytes(), Without(city, all));
	}
}

TEST(GamePanels, ACitysGaugesComeBackWithoutAPlayerToo)
{
	constexpr u32 all = ~Bit(Item::Other);
	for (const City& city : CitiesInPlay())
	{
		SCOPED_TRACE(static_cast<int>(city.game));
		const auto without_player = [&](std::vector<u8> memory) {
			std::memset(&memory[city.kind], 0, 4);
			return memory;
		};
		GuestMemory mem = city.mem;
		mem.Bytes() = without_player(mem.Bytes());
		OwnDisplay display;
		EXPECT_FALSE(display.Update(city.game, mem.Bytes(), all, false)) << "there are no gauges";

		// A state can be saved while there is none.
		mem = city.mem;
		display.Update(city.game, mem.Bytes(), all, false);
		mem.Bytes() = without_player(mem.Bytes());
		EXPECT_TRUE(display.Update(city.game, mem.Bytes(), 0, false));
		EXPECT_EQ(mem.Bytes(), without_player(city.mem.Bytes()));
	}
}

TEST(GamePanels, ACitysGaugesComeBackWhenOneLooksDifferent)
{
	for (const City& city : CitiesInPlay())
	{
		for (const Gauge& word : city.words)
		{
			if (!IsSanAndreas(city.game) || word.address != city.Own(STAR_COUNT)) // any number can be there
				ExpectItemsComeBackWithout(city.game, city.mem.Bytes(), word.address, word.in_play ^ 0x10);
		}
	}
}

TEST(GamePanels, ACitysGaugesAreJudgedOneByOne)
{
	// The clock's word and those of the stars and the radar in San Andreas can have a value that nobody knows.
	const auto expect_others = [](const City& city, Item item, u32 address, u32 value) {
		SCOPED_TRACE(static_cast<int>(city.game));
		City odd = city;
		odd.mem.Put(address, value);
		GuestMemory mem = odd.mem;
		OwnDisplay display;
		EXPECT_TRUE(display.Update(city.game, mem.Bytes(), ~Bit(Item::Other), false));
		EXPECT_EQ(mem.Bytes(), Without(odd, ~Bit(item)));
	};
	for (const City& city : CitiesInPlay())
	{
		if (city.game == Game::LibertyCity)
			continue;
		expect_others(city, Item::Clock, std::ranges::find(city.words, Item::Clock, &Gauge::item)->address, 2);
		if (IsSanAndreas(city.game))
		{
			expect_others(city, Item::Wanted, city.Own(STARS), 6);
			expect_others(city, Item::Map, city.Own(RADAR), 0x25642d03);
		}
	}
}

TEST(GamePanels, ACitysClockIsTheGamesUntilItIsSetUp)
{
	for (const City& city : CitiesInPlay())
	{
		if (city.game == Game::LibertyCity)
			continue; // there it is a text
		SCOPED_TRACE(static_cast<int>(city.game));
		const u32 clock = std::ranges::find(city.words, Item::Clock, &Gauge::item)->address;
		GuestMemory mem = city.mem;
		mem.Put<u32>(clock, 0);
		OwnDisplay display;
		EXPECT_FALSE(display.Update(city.game, mem.Bytes(), Bit(Item::Clock), false));
		EXPECT_FALSE(display.Update(city.game, mem.Bytes(), 0, false));
	}
}

TEST(GamePanels, ACitysDisplayIsLeftAloneWhenItLooksDifferent)
{
	for (const City& city : CitiesInPlay())
	{
		SCOPED_TRACE(static_cast<int>(city.game));
		for (const Gauge& word : city.words)
		{
			// These are judged by themselves.
			if (word.item == Item::Clock && city.game != Game::LibertyCity)
				continue;
			if (IsSanAndreas(city.game) && (word.item == Item::Wanted || word.item == Item::Map))
				continue;
			for (const u32 bit : {0x10u, 0x01000000u})
			{
				if (!(word.bits & bit))
					continue;
				GuestMemory mem = city.mem;
				mem.Put<u32>(word.address, word.in_play ^ bit);
				const std::vector<u8> before = mem.Bytes();
				EXPECT_FALSE(OwnDisplay().Update(city.game, mem.Bytes(), ~Bit(Item::Other), false)) << std::hex << word.address;
				EXPECT_EQ(mem.Bytes(), before);
			}
		}
	}
}

TEST(GamePanels, SanAndreasFadesItsStars)
{
	for (const City& city : SanAndreasInPlay())
	{
		SCOPED_TRACE(static_cast<int>(city.game));
		const u32 state = city.Own(STARS), count = city.Own(STAR_COUNT);
		for (const u32 step : {1u, 2u, 3u, 4u, 5u})
		{
			// The count goes on while they are away.
			GuestMemory mem = city.mem, expected = city.mem;
			mem.Put(state, step);
			OwnDisplay display;
			EXPECT_TRUE(display.Update(city.game, mem.Bytes(), Bit(Item::Wanted), false));
			expected.Put<u32>(state, 2);
			expected.Put<u32>(count, 0xa5642d25);
			EXPECT_EQ(mem.Bytes(), expected.Bytes()) << step;
			mem.Put<u32>(count, 0xa5642e00);
			EXPECT_FALSE(display.Update(city.game, mem.Bytes(), Bit(Item::Wanted), false));

			// The state is as it is only with stars that go away here, which the count says, also in one that was loaded.
			EXPECT_TRUE(AfterLoading().Update(city.game, mem.Bytes(), 0, false));
			expected.Put<u32>(state, 5);
			expected.Put<u32>(count, 0x25642e00);
			EXPECT_EQ(mem.Bytes(), expected.Bytes()) << step;
		}
		// The game's own fade is not taken for the panel's.
		GuestMemory mem = city.mem;
		mem.Put<u32>(state, 2);
		EXPECT_FALSE(AfterLoading().Update(city.game, mem.Bytes(), 0, false));

		// Without a display there is nothing to take away, and the count alone is put back.
		mem.Put<u32>(state, 0);
		GuestMemory expected = mem;
		EXPECT_FALSE(OwnDisplay().Update(city.game, mem.Bytes(), Bit(Item::Wanted), false));
		mem.Put<u32>(count, 0xa5642d25);
		EXPECT_TRUE(OwnDisplay().Update(city.game, mem.Bytes(), Bit(Item::Wanted), false));
		EXPECT_EQ(mem.Bytes(), expected.Bytes());

		mem.Put<u32>(state, 6);
		EXPECT_FALSE(OwnDisplay().Update(city.game, mem.Bytes(), Bit(Item::Wanted), false)) << "a state that there is not";
	}
}

TEST(GamePanels, AScriptThatWantsNoRadarIsLeftAlone)
{
	for (const City& city : SanAndreasInPlay())
	{
		SCOPED_TRACE(static_cast<int>(city.game));
		const u32 radar = city.Own(RADAR);
		GuestMemory mem = city.mem;
		OwnDisplay display;
		mem.Put<u8>(radar, 1);
		EXPECT_FALSE(display.Update(city.game, mem.Bytes(), Bit(Item::Map), false));
		EXPECT_FALSE(display.Update(city.game, mem.Bytes(), 0, false));

		// Also when the radar was off already. Once the script has it back, it goes again.
		mem = city.mem;
		EXPECT_TRUE(display.Update(city.game, mem.Bytes(), Bit(Item::Map), false));
		mem.Put<u8>(radar, 1);
		EXPECT_FALSE(display.Update(city.game, mem.Bytes(), Bit(Item::Map), false));
		EXPECT_FALSE(display.Update(city.game, mem.Bytes(), 0, false));
		mem.Put<u8>(radar, 0);
		EXPECT_TRUE(display.Update(city.game, mem.Bytes(), Bit(Item::Map), false));

		// 2 is never the game's own, so it does not matter who remembers it.
		EXPECT_TRUE(AfterLoading().Update(city.game, mem.Bytes(), 0, false));
		EXPECT_EQ(mem.Bytes(), Without(city, 0));
	}
}

TEST(GamePanels, SanAndreasKeepsWhatGoesWithSomethingThatThePanelDoesNotHave)
{
	for (const City& city : SanAndreasInPlay())
	{
		SCOPED_TRACE(static_cast<int>(city.game));
		const u32 button = city.Own(0x700b48);
		constexpr u32 all = ~Bit(Item::Other);
		const auto expect_kept = [&](const GuestMemory& changed, u32 items, const char* what) {
			SCOPED_TRACE(what);
			City now = city;
			now.mem = changed;
			GuestMemory mem = changed;
			EXPECT_TRUE(OwnDisplay().Update(city.game, mem.Bytes(), all, false));
			EXPECT_EQ(mem.Bytes(), Without(now, all & ~items));
		};

		GuestMemory mem = city.mem;
		mem.Put<u8>(PLAYER + 0x4a5, 0xfe);
		expect_kept(mem, 0, "on foot");
		mem.Put<u8>(PLAYER + 0x4a5, 1);
		expect_kept(mem, Bit(Item::Ammunition), "aboard, where the panel has no rounds");

		for (const u32 state : {0u, 1u, 2u, 3u, 4u, 5u})
		{
			mem = city.mem;
			mem.Put(city.Own(TRIP), state);
			expect_kept(mem, state == 1 || state == 4 ? Bit(Item::Map) : 0, "a trip that can be skipped");
		}
		mem = city.mem;
		mem.Put<u32>(button, 0xffff0000);
		expect_kept(mem, 0, "another button");
		mem.Put<u16>(button, 255);
		expect_kept(mem, Bit(Item::Map), "the statistics");

		// It comes back at once, and goes again afterwards.
		OwnDisplay display;
		mem = city.mem;
		display.Update(city.game, mem.Bytes(), all, false);
		mem.Put<u16>(button, 255);
		EXPECT_TRUE(display.Update(city.game, mem.Bytes(), all, false));
		mem.Put<u16>(button, 0);
		EXPECT_EQ(mem.Bytes(), Without(city, all & ~Bit(Item::Map)));
		EXPECT_TRUE(display.Update(city.game, mem.Bytes(), all, false));
		EXPECT_EQ(mem.Bytes(), Without(city, all));
	}
}

namespace
{
	// A city's radar icon in memory: the game's table leads to the texture, that to the raster, and that to the rest.
	constexpr u32 SPRITE = 0x00100000, TEXTURE = 0x00101000, RASTER = 0x00102000, ICON = 0x00103000, COLOURS = 0x00104000;

	struct IconMemory
	{
		std::vector<u8> bytes = std::vector<u8>(0x2000000);

		void Put(u32 addr, u32 value) { std::memcpy(&bytes[addr], &value, 4); }

		void PutPicture(const std::vector<u8>& pixels, u32 pixels_at, const std::vector<u8>& palette, u32 palette_at)
		{
			std::copy(pixels.begin(), pixels.end(), bytes.begin() + pixels_at);
			std::copy(palette.begin(), palette.end(), bytes.begin() + palette_at);
		}

		void PutRaster(u32 width, u32 height, u32 depth)
		{
			Put(TEXTURE, RASTER);
			Put(RASTER + 4, ICON);
			Put(RASTER + 8, COLOURS);
			Put(RASTER + 12, width);
			Put(RASTER + 16, height);
			Put(RASTER + 20, depth);
		}

		/// The icons found, which must all be the made-up picture, by number.
		std::vector<int> Find(Game game, int depth) const
		{
			// The icons are the last part.
			const Parts part = std::bit_floor(AllParts(game));
			std::vector<Snapshot> shots = TexturesInMemory(game, part);
			EXPECT_FALSE(NeedsGraphicsMemory(shots));
			CaptureMain(shots, bytes);
			Collector out;
			const Parts published = PublishTextures(shots, out.Sink());
			EXPECT_EQ(published, out.pictures.empty() ? 0u : part);
			std::vector<int> found;
			for (const Picture& picture : out.pictures)
			{
				EXPECT_EQ(picture.name, "marks");
				ExpectMadeUpPicture(picture, ICON_SIZE, ICON_SIZE, depth);
				found.push_back(picture.tile);
			}
			return found;
		}
	};
} // namespace

TEST(GamePanelArt, FindsTheIconsOfACitysRadar)
{
	const auto mem = std::make_unique<GSLocalMemory>();
	struct City
	{
		Game game;
		u32 table;
		int count;
		bool direct, sent; // whether the table leads to the texture itself, and whether its pixels are arranged for a transfer
	};
	std::vector<City> cities = {{Game::LibertyCity, 0x3fba20, 21, false, false}};
	for (const Program& p : VICE_CITY)
		cities.push_back({p.game, p.Own(0x4422d0), 40, false, true});
	for (const Program& p : SAN_ANDREAS)
		cities.push_back({p.game, p.Own(0x703a70), 64, true, true});
	for (const auto& city : cities)
	{
		for (const int depth : {4, 8})
		{
			SCOPED_TRACE(testing::Message() << static_cast<int>(city.game) << " depth " << depth);
			IconMemory memory;
			memory.PutPicture(city.sent ? UploadPixels(*mem, 16, 16, depth) : LinearPixels(16, 16, depth), ICON, LinearPalette(depth), COLOURS);
			memory.PutRaster(16, 16, depth);
			memory.Put(SPRITE, TEXTURE);
			EXPECT_TRUE(memory.Find(city.game, depth).empty()) << "nothing in the table yet";
			for (const int number : {0, 7, city.count - 1, city.count})
				memory.Put(city.table + number * 4, city.direct ? TEXTURE : SPRITE);
			const std::vector<int> all = {0, 7, city.count - 1};
			EXPECT_EQ(memory.Find(city.game, depth), all);

			const auto none = [&](u32 addr, u32 value, const char* what) {
				IconMemory bad = memory;
				bad.Put(addr, value);
				EXPECT_TRUE(bad.Find(city.game, depth).empty()) << what;
			};
			for (const u32 wild : {0u, 4u, 0x00103002u, 0x01fffffcu, 0x02000000u, 0xfffffffcu})
			{
				IconMemory bad = memory;
				bad.Put(city.table + 7 * 4, wild);
				EXPECT_EQ(bad.Find(city.game, depth), (std::vector<int>{0, city.count - 1})) << "one wild pointer in the table";
				if (!city.direct)
					none(SPRITE, wild, "no texture");
				none(TEXTURE, wild, "no raster");
				none(RASTER + 4, wild, "no pixels");
				none(RASTER + 8, wild, "no palette");
			}
			none(RASTER + 12, 32, "too wide");
			none(RASTER + 16, 32, "too high");
			none(RASTER + 20, 32, "no palette of that kind");
		}
	}
}

TEST(GamePanelArt, FindsTheIconsOfLibertyStories)
{
	const auto mem = std::make_unique<GSLocalMemory>();
	for (const int depth : {4, 8})
	{
		for (const bool sent : {false, true})
		{
			SCOPED_TRACE(testing::Message() << "depth " << depth << (sent ? " sent" : ""));
			const std::vector<u8> pixels = sent ? UploadPixels(*mem, 16, 16, depth) : LinearPixels(16, 16, depth);
			if (pixels.size() != size_t(16 * 16 * depth / 8))
				continue; // it keeps no icon in this form, whose rows would be wider than the picture
			IconMemory memory;
			memory.PutPicture(pixels, ICON, LinearPalette(depth), ICON + static_cast<u32>(pixels.size()));
			memory.Put(0x388fc8 + 61 * 4, SPRITE);
			memory.Put(SPRITE, TEXTURE);
			memory.Put(TEXTURE, RASTER);
			memory.Put(RASTER, ICON);
			const u32 form = 4 | 4 << 6 | depth << 12 | (sent ? 1 << 24 : 0);
			memory.Put(RASTER + 4, form);
			EXPECT_EQ(memory.Find(Game::LibertyStories, depth), std::vector<int>{61});
			for (const u32 other : {form ^ 1, form ^ (1 << 6), form ^ (32 << 12), 0u, ~0u})
			{
				memory.Put(RASTER + 4, other);
				EXPECT_TRUE(memory.Find(Game::LibertyStories, depth).empty()) << other;
			}
			memory.Put(RASTER + 4, form);
			for (const u32 wild : {0u, 0x00103002u, 0x01fffffcu, 0x02000000u, 0xfffffffcu})
			{
				memory.Put(RASTER, wild);
				EXPECT_TRUE(memory.Find(Game::LibertyStories, depth).empty()) << wild;
			}
		}
	}
}

namespace
{
	constexpr size_t RECORD = 10240;

	/// The colour that fills a made-up map square, and the palette entry that gives it.
	u32 TileColour(int id) { return 0xff000000 | (id << 16) | (id * 5 & 255); }
	void PutTileColour(u8* palette, int id)
	{
		const u8 colour[4] = {static_cast<u8>(id), 0, static_cast<u8>(id * 5), 128};
		std::memcpy(palette, colour, 4);
	}

	void ExpectStreets(const Collector& out, int tiles, int missing = -1)
	{
		std::map<int, int> seen;
		for (const Picture& picture : out.pictures)
		{
			if (picture.tile < 0)
				continue;
			EXPECT_EQ(picture.name, "map");
			seen[picture.tile]++;
			EXPECT_EQ(picture.pixels, std::vector<u32>(128 * 128, TileColour(picture.tile))) << picture.tile;
		}
		EXPECT_EQ(seen.size(), size_t(tiles) - (missing >= 0));
		EXPECT_FALSE(seen.contains(missing));
	}

	std::string SheetNames(const Collector& out)
	{
		std::string all;
		for (const Picture& picture : out.pictures)
		{
			if (picture.tile < 0)
				all += picture.name + " ";
		}
		return all;
	}

	/// The indices of a texture and its palette, one after the other.
	using Raster = std::vector<u8>;

	struct Lettering
	{
		const char *name, *mask;
		bool hud;
		int size, depth;
		u32 crc;
	};

	/// What a city's disc has, and in which form.
	struct Edition
	{
		const char* name;
		Game game;
		bool in_archive; // the archive's directory is at its start
		bool sent; // the pixels are arranged for a transfer
		bool capitals; // in the names of files
		int squares;
		u32 crc;
		std::vector<Lettering> sheets;
	};

	void PrintTo(const Edition& e, std::ostream* out) { *out << e.name; }

	const std::vector<Lettering> VICE_CITY_SHEETS = {{"font2", "font2m", false, 512, 4, 0x8c6c8496}, {"font1", "font1m", false, 512, 4, 0x2fd2ea40},
		{"radar_north", "radar_north_mask", true, 16, 4, 0xf769316c}, {"radardisc", "radardiscm", true, 64, 8, 0xa80d6874}};
	const std::vector<Lettering> SAN_ANDREAS_SHEETS = {{"font1", "", false, 512, 4, 0x5bedab6b}, {"font2", "", false, 512, 4, 0x69241754},
		{"radar_north", "", true, 16, 4, 0x2e437bee}};
	const Edition EDITIONS[] = {
		{"LibertyCity", Game::LibertyCity, false, false, true, 64, 0xd4ca4bf2,
			{{"font1", "font1_mask", false, 512, 4, 0xf92417af}, {"radar_north", "radar_north_mask", true, 16, 4, 0x18335c80},
				{"radardisc", "radardiscm", true, 64, 4, 0x4a6e41b2}}},
		{"ViceCity", Game::ViceCity, false, true, false, 64, 0x136c1a35, VICE_CITY_SHEETS},
		{"ViceCityEarlier", Game::ViceCityEarlier, false, true, false, 64, 0x136c1a35, VICE_CITY_SHEETS},
		{"ViceCityEurope", Game::ViceCityEurope, false, true, false, 64, 0x136c1a35, VICE_CITY_SHEETS},
		{"SanAndreas", Game::SanAndreas, true, true, false, 144, 0x4530cdde, SAN_ANDREAS_SHEETS},
		{"SanAndreas3", Game::SanAndreas3, true, true, false, 144, 0x4530cdde, SAN_ANDREAS_SHEETS},
		{"SanAndreasEurope", Game::SanAndreasEurope, true, true, false, 144, 0x4530cdde, SAN_ANDREAS_SHEETS},
		{"SanAndreasEurope2", Game::SanAndreasEurope2, true, true, false, 144, 0x4530cdde, SAN_ANDREAS_SHEETS},
	};

	/// A file of textures as the RenderWare engine writes them.
	class Dictionary
	{
	public:
		std::vector<u8> bytes = std::vector<u8>(28);

		void Add(const std::string& name, const std::string& mask, const Raster& raster, size_t palette)
		{
			const size_t start = bytes.size();
			Chunk(0x15, 0);
			Chunk(1, 8);
			bytes.resize(bytes.size() + 8);
			for (const std::string& text : {name, mask})
			{
				const size_t padded = (text.size() + 4) / 4 * 4;
				Chunk(2, padded);
				bytes.insert(bytes.end(), text.begin(), text.end());
				bytes.resize(bytes.size() + padded - text.size());
			}
			Chunk(1, 0);
			Chunk(1, 64);
			bytes.resize(bytes.size() + 64);
			Chunk(1, 160 + raster.size());
			bytes.resize(bytes.size() + 80);
			bytes.insert(bytes.end(), raster.begin(), raster.end() - palette);
			bytes.resize(bytes.size() + 80);
			bytes.insert(bytes.end(), raster.end() - palette, raster.end());
			const u32 size = static_cast<u32>(bytes.size() - start - 12);
			std::memcpy(&bytes[start + 4], &size, 4);
		}

	private:
		void Chunk(u32 kind, size_t size)
		{
			const u32 words[3] = {kind, static_cast<u32>(size), 0x1803ffff};
			const u8* p = reinterpret_cast<const u8*>(words);
			bytes.insert(bytes.end(), p, p + sizeof(words));
		}
	};

	class ACitysDisc : public testing::TestWithParam<Edition>
	{
	protected:
		const Edition& city = GetParam();
		const u32 archive = 5000; // the sector of it, and those of the other files
		static constexpr u32 VOLUME = 16, ROOT = 20, MODELS = 21, DIRECTORY = 300, FONTS = 500, HUD = 800;
		static constexpr u32 FIRST = 1000, APART = 7; // where in the archive the squares are

		std::vector<Raster> squares; // by number
		std::vector<Raster> sheets;

		void SetUp() override
		{
			// Every square is of one colour. The last colour of the last one, which it does not use, makes the checksum right.
			std::vector<u8> all;
			for (int id = 0; id < city.squares; id++)
			{
				Raster square(8192 + 64);
				PutTileColour(&square[8192], id);
				all.insert(all.end(), square.begin(), square.end());
			}
			ForceChecksum(all, city.crc);
			for (int id = 0; id < city.squares; id++)
				squares.emplace_back(all.begin() + id * (8192 + 64), all.begin() + (id + 1) * (8192 + 64));

			const auto mem = std::make_unique<GSLocalMemory>();
			for (const Lettering& sheet : city.sheets)
			{
				Raster raster = city.sent ? UploadPixels(*mem, sheet.size, sheet.size, sheet.depth) : LinearPixels(sheet.size, sheet.size, sheet.depth);
				const std::vector<u8> palette = LinearPalette(sheet.depth);
				raster.insert(raster.end(), palette.begin(), palette.end());
				ForceChecksum(raster, sheet.crc);
				sheets.push_back(std::move(raster));
			}
		}

		/// The file of one square, which says its number in the texture's name.
		std::vector<u8> Square(int id) const
		{
			Dictionary file;
			char name[12];
			std::snprintf(name, sizeof(name), "radar%02d", id);
			file.Add(name, city.sent ? "" : "radarM00", squares[id], 64);
			file.bytes.resize(RECORD);
			return file.bytes;
		}

		static void PutFile(std::vector<u8>& directory, size_t& at, const std::string& name, u32 sector, size_t size)
		{
			directory[at] = 48;
			directory[at + 32] = static_cast<u8>(name.size());
			std::copy(name.begin(), name.end(), directory.begin() + at + 33);
			const u32 words[2] = {sector, static_cast<u32>(size)};
			std::memcpy(&directory[at + 2], &words[0], 4);
			std::memcpy(&directory[at + 10], &words[1], 4);
			at += 48;
		}

		/// The disc with its archive from this sector on.
		Disc Build(u32 from) const
		{
			Disc disc;
			std::vector<u8>& volume = disc.Add(VOLUME, 2048);
			std::memcpy(&volume[1], "CD001", 5);
			const u32 root[2] = {ROOT, 2048};
			std::memcpy(&volume[156 + 2], &root[0], 4);
			std::memcpy(&volume[156 + 10], &root[1], 4);

			Dictionary fonts, hud;
			hud.Add("radar_centre", "", Raster(256 + 64), 64);
			for (size_t i = 0; i < city.sheets.size(); i++)
				(city.sheets[i].hud ? hud : fonts).Add(city.sheets[i].name, city.sheets[i].mask, sheets[i], size_t(4) << city.sheets[i].depth);
			disc.Add(FONTS, 0) = fonts.bytes;
			disc.Add(HUD, 0) = hud.bytes;

			// A file that is no square but has their name, one that is as long as they are, and the squares in another order than
			// on the disc.
			const std::string radar = city.capitals ? "RADAR" : "radar";
			std::vector<u8> files(size_t(city.squares + 2) * 32);
			size_t next = 0;
			const auto add = [&](u32 sector, u32 sectors, const std::string& name) {
				std::memcpy(&files[next], &sector, 4);
				std::memcpy(&files[next + 4], &sectors, 4);
				std::copy(name.begin(), name.end(), files.begin() + next + 8);
				next += 32;
			};
			add(500, 8, radar + "_bit_02.dff");
			add(600, 5, "player.txd");
			for (int i = city.squares - 1; i >= 0; i--)
				add(FIRST + APART * i, 5, radar + ".txd");
			for (int i = 0; i < city.squares; i++)
				disc.Add(from + FIRST + APART * i, 0) = Square(IdAt(i));

			if (city.in_archive)
			{
				const u32 head[2] = {0x32524556, static_cast<u32>(city.squares + 2)};
				const u8* p = reinterpret_cast<const u8*>(head);
				files.insert(files.begin(), p, p + sizeof(head));
			}
			const size_t size = files.size();
			disc.Add(city.in_archive ? from : DIRECTORY, 0) = files;

			size_t at = 0;
			PutFile(disc.Add(ROOT, 2048), at, "MODELS", MODELS, 2048);
			std::vector<u8>& models = disc.Add(MODELS, 2048);
			at = 0;
			PutFile(models, at, "FONTS.TXD;1", FONTS, fonts.bytes.size());
			PutFile(models, at, "HUD.TXD;1", HUD, hud.bytes.size());
			PutFile(models, at, "GTA3.IMG;1", from, 0x10000000);
			if (!city.in_archive)
				PutFile(models, at, "GTA3.DIR;1", DIRECTORY, size);
			return disc;
		}
		Disc Build() const { return Build(archive); }

		/// The number of a square by its place on the disc.
		int IdAt(int place) const { return (place * 5 + 3) % city.squares; }

		/// The bytes of the square at this place on the disc.
		std::vector<u8>& SquareAt(Disc& disc, int place) const { return disc.At(archive + FIRST + APART * place); }

		std::string AllSheets() const
		{
			// In the order of the reader, which begins with the first font.
			std::string all;
			for (const char* name : {"font1", "font2", "radar_north", "radardisc"})
			{
				if (std::ranges::any_of(city.sheets, [&](const Lettering& sheet) { return !std::strcmp(sheet.name, name); }))
					all += std::string(name) + " ";
			}
			return all;
		}

		void ExpectNothing(Disc disc, const char* what) const
		{
			Collector out;
			EXPECT_FALSE(PublishDisc(city.game, disc.Reader(), out.Sink())) << what;
			EXPECT_TRUE(out.pictures.empty()) << what;
		}
	};
	INSTANTIATE_TEST_SUITE_P(GamePanelArt, ACitysDisc, testing::ValuesIn(EDITIONS), [](const auto& info) { return info.param.name; });
} // namespace

TEST_P(ACitysDisc, HasTheMapAndTheLettering)
{
	// Each pressing has the archive at another sector.
	for (const u32 from : {archive, archive + 12345})
	{
		Disc disc = Build(from);
		Collector out;
		ASSERT_TRUE(PublishDisc(city.game, disc.Reader(), out.Sink()));
		ExpectStreets(out, city.squares);
		EXPECT_EQ(SheetNames(out), AllSheets());
		for (const Picture& picture : out.pictures)
		{
			if (picture.tile >= 0)
				continue;
			const Lettering& sheet = *std::ranges::find(city.sheets, picture.name, &Lettering::name);
			ASSERT_EQ(picture.width, sheet.size);
			ASSERT_EQ(picture.height, sheet.size);
			for (int i = 0; i < sheet.size * sheet.size; i++)
			{
				const int index = IndexAt(i % sheet.size, i / sheet.size, sheet.depth);
				if (index != (1 << sheet.depth) - 1) // its colour makes the checksum right
				{
					ASSERT_EQ(picture.pixels[i], ArgbColour(index)) << picture.name << " " << i;
				}
			}
		}
	}
}

TEST_P(ACitysDisc, GivesNothingWhenTheMapIsNotTheRightOne)
{
	Disc disc = Build();
	SquareAt(disc, 20)[4000] ^= 1;
	ExpectNothing(disc, "a pixel");
	disc = Build();
	SquareAt(disc, 20)[8600] ^= 1;
	ExpectNothing(disc, "a colour");
	disc = Build();
	SquareAt(disc, 20)[78] = '9';
	SquareAt(disc, 20)[79] = '9';
	SquareAt(disc, 20)[80] = '9';
	ExpectNothing(disc, "a number that there is not");
	disc = Build();
	SquareAt(disc, 30).resize(RECORD - 2048);
	ExpectNothing(disc, "a square ends too soon");
	disc = Build();
	(city.in_archive ? disc.At(archive) : disc.At(DIRECTORY)).resize(1000);
	ExpectNothing(disc, "the directory ends too soon");
	disc = Build();
	std::copy_n("SOUNDS", 6, disc.At(ROOT).begin() + 33);
	ExpectNothing(disc, "no such files");
	ExpectNothing({}, "no disc");
}

TEST_P(ACitysDisc, WithSizesThatMakeNoSenseIsHarmless)
{
	for (const u32 wild : {0u, 5u, 0x3000u, 0x7fffffffu, 0xfffffff0u, 0xffffffffu})
	{
		// The size of the texture, of its name and of that of its mask, which come after 28 bytes.
		for (const u32 at : {32u, 64u, city.squares > 99 ? 88u : 84u})
		{
			Disc disc = Build();
			std::memcpy(&SquareAt(disc, 7)[at], &wild, 4);
			Collector out;
			PublishDisc(city.game, disc.Reader(), out.Sink());
			disc = Build();
			std::memcpy(&disc.At(HUD)[at], &wild, 4);
			std::memcpy(&disc.At(FONTS)[at], &wild, 4);
			PublishDisc(city.game, disc.Reader(), out.Sink());
		}
		if (city.in_archive)
		{
			Disc disc = Build();
			std::memcpy(&disc.At(archive)[4], &wild, 4);
			ExpectNothing(disc, "the number of files");
		}
	}
}

TEST_P(ACitysDisc, HasTheMapWithoutTheLetteringWhenThatIsNotTheRightOne)
{
	for (const u32 file : {FONTS, HUD})
	{
		Disc disc = Build();
		disc.At(file).resize(200);
		Collector out;
		EXPECT_FALSE(PublishDisc(city.game, disc.Reader(), out.Sink()));
		ExpectStreets(out, city.squares);
		EXPECT_EQ(SheetNames(out), file == HUD ? AllSheets().substr(0, AllSheets().find("radar")) : "");

		disc = Build();
		disc.At(file)[disc.At(file).size() - 1] ^= 1;
		EXPECT_FALSE(PublishDisc(city.game, disc.Reader(), out.Sink())) << "a colour of the last one";
	}
}

TEST_P(ACitysDisc, StopsWhenTheReceiverHasEnough)
{
	Disc disc = Build();
	for (const size_t limit : {size_t(3), size_t(city.squares) + 2})
	{
		Collector out;
		out.limit = limit;
		EXPECT_FALSE(PublishDisc(city.game, disc.Reader(), out.Sink()));
		EXPECT_EQ(out.pictures.size(), limit);
	}
}

TEST(GamePanelArt, ReadsAMapAmongOtherRecords)
{
	Disc disc;
	std::vector<u8>& streets = disc.Add(1238879, 0xa2000);
	// First the start of a texture that has another name, then the squares without number 4.
	std::memcpy(streets.data(), "xet", 4);
	size_t at = 2048;
	for (int id = 0; id < 64; id++)
	{
		if (id == 4)
			continue;
		const std::span<u8> record = std::span(streets).subspan(at, RECORD);
		std::memcpy(record.data(), "xet", 4);
		std::snprintf(reinterpret_cast<char*>(&record[0x2098]), 12, "radar%02d", id);
		PutTileColour(&record[64 + 8192], id);
		at += RECORD;
	}
	// Last a record that is no texture and has the name of a square.
	std::memcpy(&streets[at + 0x2098], "radar04", 8);
	ForceChecksum(streets, 0x3065fb2a);
	Collector out;
	ASSERT_TRUE(PublishDisc(Game::LibertyStories, disc.Reader(), out.Sink()));
	ExpectStreets(out, 64, 4);
	EXPECT_EQ(SheetNames(out), "");

	out = {};
	out.limit = 3;
	EXPECT_FALSE(PublishDisc(Game::LibertyStories, disc.Reader(), out.Sink()));
	EXPECT_EQ(out.pictures.size(), 3u);
	disc.At(1238879)[5000] ^= 1;
	out = {};
	EXPECT_FALSE(PublishDisc(Game::LibertyStories, disc.Reader(), out.Sink()));
	EXPECT_TRUE(out.pictures.empty());
}

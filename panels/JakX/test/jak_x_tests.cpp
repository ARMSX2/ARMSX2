// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The panel of Jak X.

#include "panels/JakX/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"
#include "GamePanels/Panel.h"

#include <cmath>
#include <map>
#include <string>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::JakX;
	constexpr float METRE = 4096;

	// Symbols, and the addresses of the values of others, which are one less than the symbols.
	constexpr u32 NIL = 0x2e1601, ADVENTURE = 0x2e8e81;
	constexpr u32 PLAYERS = 0x2da580, WORLD = 0x2db0d8, NETWORK = 0x2e2eb8, EVENT = 0x2dd420, NAMES = 0x2dc8bc;
	constexpr u32 SETTINGS = 0x2e4030, RACE = 0x2e83c4, MAPS = 0x2dc9b0, SMALL_MAP = 0x2e7268, MARK_KINDS = 0x2e766c, LEVELS = 0x2e2aa8;
	constexpr u32 PAGES = 0x2e29ac, DRIVERS = 0x2e7558, INFO = 0x2e33a0, VEHICLE_DISPLAY = 0x2e7388, VEHICLE_ITEMS = 0x2e7394, VIEWS = 0x2e8a60;
	constexpr u32 NOTHING = 0x2e1694, HERO_MODE = 0x2db4d8;
	constexpr u32 LEVELS_TYPE = 0x2e2a84, PAGE_TYPE = 0x2e16d8, TEXTURE_TYPE = 0x2e1d8c, SETTINGS_TYPE = 0x2e2c64, MESH_TYPE = 0x2e1e04;
	constexpr u32 MAP_TYPE = 0x2e3d50, SPRITE_TYPE = 0x2da38c, WEAPON_TYPE = 0x2e5934;
	constexpr u32 CLOCK_TYPE = 0x2e53d8, LAP_TYPE = 0x2da630, RANK_TYPE = 0x2da66c, RACERS_TYPE = 0x2dadbc, SCORE_TYPE = 0x2dab70;
	constexpr u32 SCORES_TYPE = 0x2da794, MEDAL_TYPE = 0x2da620, LEADER_TYPE = 0x2dacfc, BONUS_TYPE = 0x2db39c, OTHER_TYPE = 0x2da448;
	constexpr u32 RESULTS[] = {0x2db49c, 0x2db444, 0x2db548, 0x2db0a0, 0x2df0cc, 0x2db5b0, 0x2e7da0, 0x2dede4, 0x2dedf8};
	constexpr u32 TYPES[] = {LEVELS_TYPE, PAGE_TYPE, TEXTURE_TYPE, SETTINGS_TYPE, MESH_TYPE, MAP_TYPE, SPRITE_TYPE, WEAPON_TYPE,
		CLOCK_TYPE, LAP_TYPE, RANK_TYPE, RACERS_TYPE, SCORE_TYPE, SCORES_TYPE, MEDAL_TYPE, LEADER_TYPE, BONUS_TYPE, OTHER_TYPE};

	// Objects of the made-up memory. Those with a type lie at the odd multiples of four, behind the word with it.
	constexpr u32 LIST = 0x900004, THE_WORLD = 0x901004, THE_NETWORK = 0x902004, THE_EVENT = 0x903004, THE_SETTINGS = 0x904004, NODE = 0x905004;
	constexpr u32 THE_NAMES = 0x906000, THE_RACE = 0x907000, THE_MAPS = 0x908000, SMALL = 0x909000, MARKS = 0x90a004, KINDS = 0x90b000;
	constexpr u32 THE_LEVELS = 0x910004, THE_PAGES = 0x920004, THE_DRIVERS = 0x930004, THE_INFO = 0x931004, THE_DISPLAY = 0x932004, SIDES = 0x933004;
	constexpr u32 ITEMS = 0x934004, STATS = 0x935004, MESH = 0x940004, EDGES = 0x941000, SLICES = 0x950000, PARTS = 0x960004, PLAYER_AT = 0x980004;
	constexpr u32 CAR_AT = 0x990004, WEAPON_AT = 0x9b0004, HOLDERS = 0x9c0000, MARK_AT = 0x9d0000, TYPE_AT = 0xa00004;
	constexpr u32 MAP_DRAW = 0xabb354, DRAWS_NOTHING = 0x2f9744;

	class JakX : public GuestMemory
	{
	public:
		JakX()
		{
			Put<u32>(NIL - 1, NIL);
			Put<u32>(VIEWS, 1);
			Put<u32>(NOTHING, DRAWS_NOTHING);
			for (u32 i = 0; i < std::size(TYPES); i++)
				Put<u32>(TYPES[i], TYPE_AT + i * 0x100);
			for (const u32 results : RESULTS)
				Put<u32>(results, NIL);
			for (const auto& [value, object] : {std::pair(PLAYERS, LIST), {WORLD, THE_WORLD}, {NETWORK, THE_NETWORK}, {EVENT, THE_EVENT},
					 {SETTINGS, THE_SETTINGS}, {NAMES, THE_NAMES}, {RACE, THE_RACE}, {MAPS, THE_MAPS}, {SMALL_MAP, SMALL}, {MARK_KINDS, KINDS},
					 {LEVELS, THE_LEVELS}, {PAGES, THE_PAGES}, {DRIVERS, THE_DRIVERS}, {INFO, THE_INFO}, {VEHICLE_DISPLAY, THE_DISPLAY}, {VEHICLE_ITEMS, SIDES}})
				Put<u32>(value, object);
			SetType(THE_SETTINGS, SETTINGS_TYPE);
			SetType(THE_LEVELS, LEVELS_TYPE);
			Put<u32>(THE_WORLD + 0x454, NODE);
			for (u32 i = 0; i < 24; i++)
				Put<s8>(THE_WORLD + 0x3bc + i, -1);
			Put<u32>(THE_EVENT + 0xbc, NIL);
			SetHandle(THE_EVENT + 0xfc, 60, STATS);
			Put<u32>(STATS + 0x18dc, ITEMS);
			Put<u32>(SMALL + 0x110, MARKS);
			Put<u32>(MARKS + 0x14, NIL);
			SetClock(83420);
			SetLaps(1, 3);

			// Two round displays, each with its number and its weapon.
			for (u32 side = 0; side < 2; side++)
			{
				const u32 parts = PARTS + side * 0x1000;
				Put<u32>(SIDES + 0xc + side * 4, Side(side));
				Put<u32>(Side(side) + 0x18, 0x28001);
				Put<u32>(Side(side) + 0x24, parts + 0x200);
				Put<u32>(parts + 0x200 + 0x10, Field(side));
				SetType(Field(side), WEAPON_TYPE);
				Put<u32>(Field(side) + 0x24, parts + 0x300);
				for (u32 i = 0; i < 2; i++)
				{
					Put<u32>(parts + 0x300 + 0xc + i * 4, parts + 0x500 + i * 0x80);
					SetType(parts + 0x500 + i * 0x80, SPRITE_TYPE);
					Put<u32>(parts + 0x500 + i * 0x80 + 0x24, parts + 0x600 + i * 0x80);
				}
				for (u32 i = 0; i < 3; i++)
				{
					Put<u32>(Field(side) + 0x48 + i * 4, Back(i));
					SetType(Back(i), TEXTURE_TYPE);
				}
				Put<u32>(parts + 0x600 + 0x30, Back(1));
				Put<u32>(parts + 0x680 + 0x30, NIL);
				for (u32 i = 0; i < 30; i++)
				{
					Put<u32>(Field(side) + 0x58 + i * 4, i == 1 ? NIL : Icon(i));
					SetType(Icon(i), TEXTURE_TYPE);
				}
			}
			Put<u32>(SIDES, 2);
			AddItem(RACERS_TYPE);
			AddItem(RANK_TYPE);
			AddItem(LAP_TYPE);
			AddItem(CLOCK_TYPE);

			AddPlayer(0, 0, "Jak", 100 * METRE, 200 * METRE);
			AddPlayer(16, 5, "Shiv", 300 * METRE, 250 * METRE);
			AddPlayer(17, 10, "Si~+7Vg~-7V", 400 * METRE, 100 * METRE);
			SetOrder({16, 0, 17});
			// A square with the road along its sides, 10 metres wide.
			SetRoad({{0, 0, 10, 10}, {500, 0, 490, 10}, {500, 250, 490, 240}, {0, 250, 10, 240}, {0, 0, 10, 10}});
			Put<s32>(THE_SETTINGS + 0x174, 19);
		}

		static u32 Player(u32 number) { return PLAYER_AT + number * 0x400; }
		static u32 Car(u32 number) { return CAR_AT + number * 0x1400; }
		static u32 Root(u32 number) { return Car(number) + 0x1300; }
		static u32 Side(u32 side) { return PARTS + side * 0x1000; }
		static u32 Field(u32 side) { return PARTS + side * 0x1000 + 0x400; }
		static u32 Back(u32 i) { return PARTS + 0x3000 + i * 0x40; } // yellow, plain and red
		static u32 Icon(u32 i) { return PARTS + 0x4000 + i * 0x40; }
		static u32 Item(u32 i) { return ITEMS + 0x200 + i * 0x80; }

		template <typename T>
		T Get(u32 addr) const
		{
			T value;
			std::memcpy(&value, &Bytes()[addr], sizeof(value));
			return value;
		}
		void SetType(u32 object, u32 type) { Put<u32>(object - 4, Get<u32>(type)); }

		/// Makes a process that a handle at `handle` leads to.
		void SetHandle(u32 handle, u32 number, u32 process)
		{
			Put<u32>(HOLDERS + number * 4, process);
			Put<u32>(process + 0x30, 700 + number);
			Put<u32>(handle, HOLDERS + number * 4);
			Put<u32>(handle + 4, 700 + number);
		}

		void AddPlayer(u32 number, s8 driver, std::string_view name, float x, float z, float turn = 0)
		{
			Put<u32>(LIST + 0xc + number * 4, Player(number));
			Put<u32>(Player(number) + 0xd0, THE_EVENT);
			Put<u8>(Player(number) + 0xed, static_cast<u8>(number)); // everybody alone
			SetHandle(Player(number) + 0xd4, number, Car(number));
			Put<u32>(Car(number) + 0xb8, Root(number));
			Put<s8>(THE_WORLD + 0x3bc + number, driver);
			const std::string text = std::string(name) + std::string("\0before", 7);
			std::copy(text.begin(), text.end(), Bytes().begin() + THE_NAMES + number * 0x60);
			PutPlace(number, x, z, turn);
			AddMark(HOLDERS + number * 4, number ? number - 14 : 1);
		}
		/// A turn around the upright axis, in degrees. At 0 the car looks along z, which goes down on the map.
		void PutPlace(u32 number, float x, float z, float turn = 0)
		{
			Put(Root(number) + 0xc, x);
			Put(Root(number) + 0x14, z);
			Put(Root(number) + 0x20, std::sin(turn * 3.14159265f / 360));
			Put(Root(number) + 0x28, std::cos(turn * 3.14159265f / 360));
		}
		void AddMark(u32 holder, u32 kind)
		{
			const u32 mark = MARK_AT + m_marks++ * 0x40;
			Put<u32>(mark, Get<u32>(MARKS + 0x14));
			Put<u32>(MARKS + 0x14, mark);
			Put<u32>(mark + 8, holder);
			Put<u32>(mark + 0xc, 700 + (holder - HOLDERS) / 4);
			Put<u32>(mark + 0x1c, KINDS + kind * 0x30);
		}

		void SetOrder(std::initializer_list<u8> players)
		{
			Put<s8>(THE_EVENT + 0xc0, static_cast<s8>(players.size()));
			u32 place = 0;
			for (const u8 number : players)
			{
				Put<u8>(THE_EVENT + 0xc2 + place, number);
				Put<s8>(Player(number) + 0x11e, static_cast<s8>(place++));
			}
		}
		void AddItem(u32 type)
		{
			const u32 number = Get<u32>(ITEMS);
			Put<u32>(ITEMS, number + 1);
			Put<u32>(ITEMS + 0xc + number * 4, Item(number));
			SetType(Item(number), type);
			Put<u32>(Item(number) + 0x18, 0x221);
			Put<u32>(Item(number) + 0x28, NIL + 4);
			Put<u32>(Item(number) + 0x2c, NIL + 4);
			Put<u32>(Item(number) + 0x30, NIL);
			Put<u32>(Item(number) + 0x24, 0x0005000a);
		}
		void SetItems(std::initializer_list<u32> types)
		{
			Put<u32>(ITEMS, 0);
			for (const u32 type : types)
				AddItem(type);
		}
		void SetClock(s32 ms)
		{
			Put<s32>(THE_NETWORK + 0xa8, ms * 3 / 10 + 5000 + 300 + 60);
			Put<s32>(THE_WORLD + 0x3dc, 5000);
			Put<s32>(THE_WORLD + 0x3e0, 300);
			Put<s32>(THE_EVENT + 0xdc, 60);
		}
		void SetLaps(s8 done, u8 laps)
		{
			Put<s8>(Player(0) + 0x1d8, done);
			Put<u8>(THE_WORLD + 0x411, laps);
		}

		struct Edge
		{
			float x, z, x2, z2;
		};
		/// The road between these edges, in metres. The last is the first of the next lap.
		void SetRoad(const std::vector<Edge>& edges)
		{
			SetType(MESH, MESH_TYPE);
			Put<u32>(THE_RACE + 0x5c, MESH);
			Put<u16>(MESH + 2, static_cast<u16>(edges.size() - 1));
			Put<u16>(MESH + 4, static_cast<u16>(edges.size() - 1));
			Put<u32>(MESH + 0xc, SLICES);
			Put<u32>(MESH + 0x10, EDGES);
			for (u32 i = 0; i < edges.size(); i++)
			{
				Put(EDGES + i * 0x20, edges[i].x * METRE);
				Put(EDGES + i * 0x20 + 8, edges[i].z * METRE);
				Put(EDGES + i * 0x20 + 0x10, edges[i].x2 * METRE);
				Put(EDGES + i * 0x20 + 0x18, edges[i].z2 * METRE);
				if (i + 1 < edges.size())
					Put<u32>(SLICES + i * 4, i | (i + 1) << 16);
			}
		}
		/// An arena, whose map is a picture with this corner in the world and with this many units to a pixel.
		void SetArena(float left, float top, float unit, u32 kind = 1)
		{
			Put<u32>(THE_RACE + 0x5c, NIL);
			const u32 map = THE_MAPS + 19 * 0x20;
			Put<u32>(map, THE_MAPS + 0x800);
			Put(THE_MAPS + 0x800, left);
			Put(THE_MAPS + 0x804, top);
			Put(map + 0xc, unit);
			Put<u32>(map + 0x10, kind);
		}
		/// Shows a weapon on one of the two displays, by the number of its picture from 0 on, with these rounds.
		void SetWeapon(u32 side, u32 icon, u32 back, s8 rounds)
		{
			const u32 parts = PARTS + side * 0x1000, weapon = WEAPON_AT + side * 0x400;
			Put<u32>(parts + 0x600 + 0x30, Back(back));
			Put<u32>(parts + 0x680 + 0x30, Icon(icon));
			SetHandle(Car(0) + 0x1194 + side * 8, 40 + side, weapon);
			Put<s8>(weapon + 0xfc, rounds);
		}

		struct Racer
		{
			s32 x, y, rank, driver, color, heading, score;
			bool own, out, shown;
			std::string name;
		};
		static Racer Of(const Frame& f, u32 i)
		{
			const s32* v = &f[Points + i * JAKX_CAR_SIZE];
			Racer r{v[JAKX_PLACE] >> 16, v[JAKX_PLACE] & 0xffff, v[JAKX_WHO] & 31, v[JAKX_WHO] >> 5 & 31, v[JAKX_WHO] >> 12 & 15, v[JAKX_WHO] >> 16, v[JAKX_SCORE],
				(v[JAKX_WHO] & JAKX_OWN) != 0, (v[JAKX_WHO] & JAKX_OUT) != 0, v[JAKX_PLACE] >= 0, {}};
			for (u32 k = 0; k < JAKX_NAME * 4; k++)
			{
				if (const char c = static_cast<char>(v[JAKX_NAME_AT + k / 4] >> k % 4 * 8 & 255))
					r.name += c;
			}
			return r;
		}

	private:
		u32 m_marks = 0;
	};
} // namespace

TEST(GamePanels, KnowsTheDiscOfJakX)
{
	EXPECT_EQ(Identify("SCUS-97429", 0x3091E6FB), GAME);
	EXPECT_EQ(Identify("SCUS-97429", 0x3091E6FC), Game::None);
	EXPECT_EQ(Identify("SCUS-97330", 0x3091E6FB), Game::None);
}

TEST(GamePanels, JakXReadsARace)
{
	JakX mem;
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Event], s32(JakXEvent::Race));
	EXPECT_EQ(f[Shown], SHOWS_RANK | SHOWS_LAP | SHOWS_CLOCK | JAKX_SHOWS_RACERS);
	EXPECT_EQ(f[Rank], 2);
	EXPECT_EQ(f[Cars], 3);
	EXPECT_EQ(f[Lap], 2);
	EXPECT_EQ(f[Laps], 3);
	EXPECT_EQ(f[LapTime], 83420);
	EXPECT_EQ(f[Aim], 0);
	EXPECT_EQ(f[Nearby], 3);

	const JakX::Racer first = JakX::Of(f, 0), own = JakX::Of(f, 1), last = JakX::Of(f, 2);
	EXPECT_EQ(first.name, "Shiv");
	EXPECT_EQ(first.rank, 1);
	EXPECT_EQ(first.driver, 6);
	EXPECT_EQ(first.color, 2);
	EXPECT_FALSE(first.own);
	EXPECT_EQ(own.name, "Jak");
	EXPECT_EQ(own.rank, 2);
	EXPECT_EQ(own.driver, 1);
	EXPECT_EQ(own.color, 1);
	EXPECT_TRUE(own.own);
	EXPECT_EQ(last.name, "Sig") << "without the game's orders in it";
	EXPECT_EQ(last.driver, 11);
}

TEST(GamePanels, JakXCountsLapsAsItsDisplayDoes)
{
	JakX mem;
	for (const auto& [done, laps, lap] : {std::tuple(-1, 3, 1), {0, 3, 1}, {2, 3, 3}, {3, 3, 3}, {0, 0, 1}})
	{
		mem.SetLaps(static_cast<s8>(done), static_cast<u8>(laps));
		EXPECT_EQ(mem.Read(GAME)[Lap], lap) << done;
		EXPECT_EQ(mem.Read(GAME)[Laps], laps);
	}
	mem.Put<u32>(JakX::Item(2) + 0x28, NIL);
	mem.SetLaps(4, 3);
	EXPECT_EQ(mem.Read(GAME)[Lap], 5) << "an event of three minutes";
	EXPECT_EQ(mem.Read(GAME)[Laps], 0);
}

TEST(GamePanels, JakXsClockRunsUpOrDown)
{
	JakX mem;
	mem.SetClock(-3000);
	EXPECT_EQ(mem.Read(GAME)[LapTime], 0) << "before the start";
	mem.SetClock(83420);
	mem.SetItems({SCORES_TYPE, CLOCK_TYPE});
	mem.Put<u32>(JakX::Item(1) + 0x2c, NIL);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Shown], SHOWS_CLOCK | JAKX_SHOWS_SCORES);
	EXPECT_EQ(f[LapTime], 3 * 60000 - 83420) << "three minutes";
	mem.Put<s32>(JakX::Item(1) + 0x38, 1500);
	mem.SetClock(175000);
	EXPECT_EQ(mem.Read(GAME)[Shown], SHOWS_CLOCK | JAKX_SHOWS_SCORES);
	mem.SetClock(175010);
	EXPECT_EQ(mem.Read(GAME)[Shown], SHOWS_CLOCK | JAKX_SHOWS_SCORES | JAKX_LAST_SECONDS) << "the game has it in red now";
	mem.Put<s32>(JakX::Item(1) + 0x38, 0);
	mem.SetClock(200000);
	EXPECT_EQ(mem.Read(GAME)[LapTime], 0);
	mem.SetClock(-3000);
	EXPECT_EQ(mem.Read(GAME)[LapTime], 3 * 60000);

	// The one of a freeze rally is told what to show.
	mem.Put<u32>(JakX::Item(1) + 0x30, NIL + 4);
	mem.Put<s32>(JakX::Item(1) + 0x40, 14900);
	EXPECT_EQ(mem.Read(GAME)[LapTime], 49666);
	EXPECT_EQ(mem.Read(GAME)[Shown], SHOWS_CLOCK | JAKX_SHOWS_SCORES);
	mem.Put<s32>(JakX::Item(1) + 0x40, -5);
	EXPECT_EQ(mem.Read(GAME)[LapTime], 0);
	mem.Put<s32>(JakX::Item(1) + 0x40, 0x7fffffff);
	EXPECT_EQ(mem.Read(GAME)[LapTime], 35999000);
}

TEST(GamePanels, JakXShowsOnlyWhatItsDisplayHas)
{
	JakX mem;
	mem.Put<s32>(JakX::Player(0) + 0xe8, 1250);
	mem.SetItems({SCORE_TYPE, OTHER_TYPE});
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Shown], SHOWS_POINTS);
	EXPECT_EQ(f[Score], 1250);
	EXPECT_EQ(f[Lap], 0);
	EXPECT_EQ(f[Rank], 0);
	mem.Put<u32>(JakX::Item(0) + 0x18, 0x220);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Shown], 0) << "it is there and does not show";
	EXPECT_EQ(f[Score], 0);
	mem.Put<u32>(ITEMS, 9);
	ExpectInvalid(mem, GAME, "more than any event has");
}

TEST(GamePanels, JakXListsNobodyWhereItsDisplayDoesNot)
{
	JakX mem;
	mem.SetItems({SCORE_TYPE, LAP_TYPE});
	Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Nearby], 1) << "the player is on the map";
	EXPECT_TRUE(JakX::Of(f, 0).own);
	EXPECT_TRUE(JakX::Of(f, 0).shown);
	EXPECT_EQ(f[Others], 2) << "and what else the game has there";
	mem.SetItems({SCORE_TYPE, SCORES_TYPE});
	f = mem.Read(GAME);
	EXPECT_EQ(f[Nearby], 3);
	EXPECT_EQ(f[Others], 0);
}

TEST(GamePanels, JakXHasThePointsOfTwoTeams)
{
	JakX mem;
	mem.AddPlayer(18, 3, "Razer", 200 * METRE, 100 * METRE);
	mem.SetOrder({16, 0, 17, 18});
	mem.SetItems({SCORES_TYPE, CLOCK_TYPE});
	const auto team = [&](u32 number, u8 team, s32 points) {
		mem.Put<u8>(JakX::Player(number) + 0xed, team);
		mem.Put<s32>(JakX::Player(number) + 0xe8, points);
	};
	team(0, 0, 2);
	team(16, 1, 10);
	team(17, 0, 3);
	team(18, 1, 7);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Shown], SHOWS_CLOCK) << "nobody's own points, as the game does not show them";
	EXPECT_EQ(f[Nearby], 1);
	EXPECT_EQ(f[Aim], JAKX_TEAMS);
	EXPECT_EQ(f[Score], 5) << "the player's team together";
	EXPECT_EQ(f[AimCount], 17);
	EXPECT_EQ(f[Medal], 1);

	team(0, 1, 2);
	team(16, 0, 10);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Score], 9) << "the player is in the second one";
	EXPECT_EQ(f[AimCount], 13);
	EXPECT_EQ(f[Medal], 2);

	// Three, or two with other numbers, are more than the page has room for.
	for (const u8 other : {2, 40})
	{
		team(16, other, 10);
		team(18, other, 7);
		f = mem.Read(GAME);
		EXPECT_EQ(f[Aim], 0);
		EXPECT_EQ(f[Shown], SHOWS_CLOCK);
		EXPECT_EQ(f[Nearby], 1);
	}

	// Everybody alone again.
	team(0, 0, 2);
	team(16, 1, 10);
	team(17, 2, 3);
	team(18, 3, 7);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Aim], 0);
	EXPECT_EQ(f[Shown], SHOWS_CLOCK | JAKX_SHOWS_SCORES);
	EXPECT_EQ(f[Nearby], 4);
}

TEST(GamePanels, JakXNamesTheNextMedal)
{
	JakX mem;
	mem.SetItems({MEDAL_TYPE});
	mem.Put<u8>(NODE + 5, s32(JakXEvent::DeathRace) - 1);
	mem.Put<u32>(JakX::Item(0) + 0x28, NIL);
	const float gold[2] = {110, 310}, silver[2] = {70, 260}, bronze[2] = {30, 210};
	for (u32 i = 0; i < 2; i++)
	{
		mem.Put(NODE + 0x3c + i * 4, gold[i]);
		mem.Put(NODE + 0x44 + i * 4, silver[i]);
		mem.Put(NODE + 0x4c + i * 4, bronze[i]);
	}
	const auto expect = [&](s32 score, s32 medal, s32 count) {
		mem.Put<s32>(JakX::Player(0) + 0x154, score);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Aim], JAKX_POINTS);
		EXPECT_EQ(f[Medal], medal) << score;
		EXPECT_EQ(f[AimCount], count) << score;
	};
	expect(29, 0, 30);
	expect(30, 1, 70);
	expect(70, 2, 110);
	expect(5000, 2, 110);
	mem.Put<u32>(THE_INFO + 0x43c, 1);
	expect(29, 0, 30);
	mem.Put<u32>(HERO_MODE, ADVENTURE);
	expect(29, 0, 210);
	expect(260, 2, 310);
	mem.Put<u32>(THE_INFO + 0x43c, 0);
	expect(29, 0, 30);

	// In a freeze rally less is better, and the score is a time.
	mem.Put<u8>(NODE + 5, s32(JakXEvent::Freeze) - 1);
	mem.Put<u32>(JakX::Item(0) + 0x28, NIL + 4);
	mem.Put<u32>(NODE + 0x14, 0x80000);
	mem.Put(NODE + 0x3c, 140.0f);
	mem.Put(NODE + 0x44, 160.0f);
	mem.Put(NODE + 0x4c, 180.0f);
	const auto expect_time = [&](s32 seconds, s32 medal, s32 count) {
		mem.Put<s32>(JakX::Player(0) + 0xe8, seconds * 300 + 299);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Aim], JAKX_SECONDS);
		EXPECT_EQ(f[Medal], medal) << seconds;
		EXPECT_EQ(f[AimCount], count) << seconds;
	};
	expect_time(0, 2, 140);
	expect_time(139, 2, 140);
	expect_time(140, 1, 160);
	expect_time(160, 0, 180);
	expect_time(500, 0, 180);
}

TEST(GamePanels, JakXHasTheBestOfTheOthersAndTheBonusOfALap)
{
	JakX mem;
	mem.SetItems({SCORE_TYPE, BONUS_TYPE, CLOCK_TYPE, LEADER_TYPE});
	mem.Put<s32>(JakX::Player(16) + 0xe8, 7);
	mem.Put<s32>(JakX::Player(17) + 0xe8, 4);
	mem.SetLaps(2, 3);
	mem.Put<s8>(JakX::Player(0) + 0xf5, 2);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Shown], SHOWS_POINTS | SHOWS_CLOCK | JAKX_SHOWS_BONUS);
	EXPECT_EQ(f[Lap], 6);
	EXPECT_EQ(f[Laps], 0);
	EXPECT_EQ(f[Aim], JAKX_LEADER);
	EXPECT_EQ(f[AimCount], 7);
	EXPECT_EQ(f[Medal], 2);
	mem.SetOrder({0, 17, 16});
	f = mem.Read(GAME);
	EXPECT_EQ(f[Aim], JAKX_SECOND);
	EXPECT_EQ(f[AimCount], 4);
	EXPECT_EQ(f[Medal], 3);
	mem.SetOrder({0});
	EXPECT_EQ(mem.Read(GAME)[Aim], 0) << "nobody else is there";
	mem.SetOrder({0, 30});
	mem.Put<u32>(LIST + 0xc + 30 * 4, JakX::Player(16));
	EXPECT_EQ(mem.Read(GAME)[Aim], 0) << "there is no such player";
}

TEST(GamePanels, JakXReadsTheEcoAndTheWeapons)
{
	JakX mem;
	mem.Put(JakX::Car(0) + 0x2ac, 0.817f);
	mem.Put(JakX::Car(0) + 0x2bc, 0.25f);
	mem.Put(JakX::Car(0) + 0x2c0, 1.4f);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Health], 817);
	EXPECT_EQ(f[Boost], 250);
	EXPECT_EQ(f[DarkEco], 1000);
	EXPECT_EQ(f[Held], 0);
	EXPECT_EQ(f[Clip], -1);
	EXPECT_EQ(f[Equipped], 0);
	EXPECT_EQ(f[Reserve], -1);

	mem.SetWeapon(0, 2, 0, 40);
	mem.SetWeapon(1, 12, 2, -1);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Held], 3 | JAKX_YELLOW);
	EXPECT_EQ(f[Clip], 40);
	EXPECT_EQ(f[Equipped], 13 | JAKX_RED);
	EXPECT_EQ(f[Reserve], -1);
	mem.Put<s32>(JakX::Car(0) + 0x11dc, 5);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Held], 3 | JAKX_YELLOW) << "the picture that runs by, as the game shows it";
	EXPECT_EQ(f[Clip], -1) << "but not yet how many rounds there will be";
	mem.SetWeapon(0, 0, 1, -1);
	EXPECT_EQ(mem.Read(GAME)[Held], 1) << "the one that everybody has";
	mem.Put<u32>(JakX::Side(1) + 0x18, 0x28000);
	EXPECT_EQ(mem.Read(GAME)[Equipped], 0) << "this display does not show";
	mem.Put<u32>(JakX::Field(0) - 4, 0);
	EXPECT_EQ(mem.Read(GAME)[Held], 0) << "another item";
}

TEST(GamePanels, JakXPutsEverybodyOnTheRoad)
{
	JakX mem;
	mem.PutPlace(0, 250 * METRE, 125 * METRE, 90);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Scene] & 0xff, 20 | 0x80);
	EXPECT_EQ(f[MapSide], 525) << "500 metres in 976 of 1024 pixels";
	const JakX::Racer own = JakX::Of(f, 1), first = JakX::Of(f, 0), last = JakX::Of(f, 2);
	EXPECT_NEAR(own.x, 512 * 16, 1);
	EXPECT_NEAR(own.y, (24 + 125 * 1.952) * 16, 1);
	EXPECT_EQ(own.heading, 90) << "to the right";
	EXPECT_NEAR(first.x, (24 + 300 * 1.952) * 16, 1);
	EXPECT_EQ(first.heading, 180) << "down";
	EXPECT_EQ(f[Others], 0);
	EXPECT_TRUE(last.shown);

	// A road is never so wide that a place on it does not fit.
	mem.PutPlace(16, -20 * METRE, 100 * METRE);
	EXPECT_EQ(mem.Read(GAME)[Points + JAKX_PLACE], -1) << "beside the picture";
	mem.PutPlace(16, 100 * METRE, -20 * METRE);
	EXPECT_EQ(mem.Read(GAME)[Points + JAKX_PLACE], -1);
	mem.PutPlace(16, 100 * METRE, 270 * METRE);
	EXPECT_EQ(mem.Read(GAME)[Points + JAKX_PLACE], -1);
	mem.PutPlace(16, 100 * METRE, 100 * METRE, 270);
	EXPECT_EQ(JakX::Of(mem.Read(GAME), 0).heading, 270) << "to the left";
	mem.PutPlace(16, NOT_A_NUMBER, 100 * METRE);
	EXPECT_FALSE(JakX::Of(mem.Read(GAME), 0).shown);

	// The picture is as high as the road where that is the longer side.
	JakX high;
	high.SetRoad({{0, 0, 10, 10}, {250, 0, 240, 10}, {250, 500, 240, 490}, {0, 500, 10, 490}, {0, 0, 10, 10}});
	EXPECT_EQ(high.Read(GAME)[MapSide], 525);
	EXPECT_NEAR(JakX::Of(high.Read(GAME), 1).y, (24 + 200 * 1.952) * 16, 1);

	JakX nowhere;
	nowhere.Put(JakX::Root(16) + 0x28, NOT_A_NUMBER);
	EXPECT_FALSE(JakX::Of(nowhere.Read(GAME), 0).shown);

	// Only the game's own drivers have their colours by their numbers.
	JakX guest;
	guest.AddPlayer(3, 4, "Guest", 100 * METRE, 100 * METRE);
	guest.Put<u32>(MARKS + 0x14, NIL);
	guest.SetOrder({0, 3});
	EXPECT_EQ(JakX::Of(guest.Read(GAME), 1).color, 0);
	EXPECT_EQ(JakX::Of(guest.Read(GAME), 1).heading, 0);

	// The game's map decides about the colour.
	JakX blue;
	blue.Put<u32>(MARK_AT + 2 * 0x40 + 0x1c, KINDS + 5 * 0x30);
	EXPECT_EQ(JakX::Of(blue.Read(GAME), 2).color, 5);

	// One whose car is destroyed has no mark, and is still in the race.
	mem.Put<u32>(HOLDERS + 17 * 4, 0);
	const JakX::Racer out = JakX::Of(mem.Read(GAME), 2);
	EXPECT_FALSE(out.shown);
	EXPECT_TRUE(out.out);
	EXPECT_EQ(out.name, "Sig");
	EXPECT_EQ(out.color, 3) << "as before";
	EXPECT_FALSE(own.out);
}

TEST(GamePanels, JakXHasTheOtherMarksOfItsMap)
{
	JakX mem;
	mem.AddPlayer(20, 3, "", 100 * METRE, 100 * METRE); // it has a place, and is not in the race
	mem.AddMark(HOLDERS + 20 * 4, 9);
	Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Others], 2);
	const s32 place = (24 + 195) << 12 | (24 + 195);
	EXPECT_EQ(f[Points + JAKX_MARKS], place | 9 << 24);
	EXPECT_EQ(f[Points + JAKX_MARKS + 1], s32(place | 6 << 24 | 8u << 28)) << "a car that looks down";
	mem.PutPlace(20, 100 * METRE, 100 * METRE, 170);
	EXPECT_EQ(mem.Read(GAME)[Points + JAKX_MARKS + 1], place | 6 << 24) << "nearly up, and a little beyond";
	mem.PutPlace(20, 100 * METRE, 100 * METRE, 188);
	EXPECT_EQ(mem.Read(GAME)[Points + JAKX_MARKS + 1], place | 6 << 24) << "the same from the other side";
	mem.PutPlace(20, 100 * METRE, 100 * METRE, 95);
	EXPECT_EQ(mem.Read(GAME)[Points + JAKX_MARKS + 1], place | 6 << 24 | 4 << 28);
	mem.PutPlace(20, -30 * METRE, 100 * METRE);
	EXPECT_EQ(mem.Read(GAME)[Others], 0) << "beside the picture";
	mem.PutPlace(20, 100 * METRE, 100 * METRE);
	for (int i = 0; i < 40; i++)
		mem.AddMark(HOLDERS + 20 * 4, 8);
	EXPECT_EQ(mem.Read(GAME)[Others], s32(JAKX_MARK_COUNT));
	JakX none;
	none.AddPlayer(20, 3, "", 100 * METRE, 100 * METRE);
	none.Put<u32>(MARKS + 0x14, NIL);
	EXPECT_EQ(none.Read(GAME)[Others], 0);
	EXPECT_FALSE(JakX::Of(none.Read(GAME), 0).shown);
	JakX ring;
	ring.AddMark(HOLDERS + 0, 9);
	ring.Put<u32>(MARK_AT, MARK_AT); // a list without an end
	EXPECT_EQ(ring.Read(GAME)[Valid], 1);
	for (const u32 kind : {0u, 15u, 0x1000000u})
	{
		JakX bad;
		bad.Put<u32>(MARK_AT + 0x1c, KINDS + kind * 0x30);
		EXPECT_FALSE(JakX::Of(bad.Read(GAME), 1).shown) << kind;
		EXPECT_EQ(bad.Read(GAME)[Others], 0) << kind;
	}
}

TEST(GamePanels, JakXFindsTheMapOfAnArena)
{
	JakX mem;
	mem.SetArena(-100 * METRE, -50 * METRE, 4 * METRE);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Scene] & 0xff, 20);
	EXPECT_EQ(f[MapSide], 512);
	const JakX::Racer own = JakX::Of(f, 1);
	EXPECT_EQ(own.x, 200 * 2 * 16);
	EXPECT_EQ(own.y, 250 * 2 * 16);

	mem.SetArena(-100 * METRE, -50 * METRE, 4 * METRE, 2);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Scene], 0) << "a map that only says how far everybody is";
	EXPECT_EQ(f[Valid], 1);
	EXPECT_FALSE(JakX::Of(f, 1).shown);
	for (const float unit : {0.0f, -4096.0f, 1e7f, NOT_A_NUMBER})
	{
		mem.SetArena(0, 0, unit);
		EXPECT_EQ(mem.Read(GAME)[Scene], 0) << unit;
	}
	mem.SetArena(NOT_A_NUMBER, 0, 4 * METRE);
	EXPECT_EQ(mem.Read(GAME)[Scene], 0);
	mem.SetArena(0, 2e9f, 4 * METRE);
	EXPECT_EQ(mem.Read(GAME)[Scene], 0);
	mem.SetArena(0, 0, 4 * METRE);
	std::copy_n(mem.Bytes().begin() + THE_MAPS + 19 * 0x20, 0x20, mem.Bytes().begin() + THE_MAPS + 32 * 0x20);
	mem.Put<s32>(THE_SETTINGS + 0x174, 32);
	EXPECT_EQ(mem.Read(GAME)[Scene], 0);
	mem.Put<s32>(THE_SETTINGS + 0x174, -1);
	EXPECT_EQ(mem.Read(GAME)[Scene], 0);
}

TEST(GamePanels, JakXsSceneStandsForTheDriversToo)
{
	JakX mem;
	const s32 scene = mem.Read(GAME)[Scene];
	JakX other = mem;
	other.Put<s8>(THE_WORLD + 0x3bc + 17, 4);
	EXPECT_NE(other.Read(GAME)[Scene], scene);
	EXPECT_EQ(other.Read(GAME)[Scene] & 0xff, scene & 0xff);
	EXPECT_GT(scene, 0);
	mem.SetClock(99000);
	mem.PutPlace(0, 0, 0);
	EXPECT_EQ(mem.Read(GAME)[Scene], scene);
	// Overtaking changes nothing of it, nor does a reading while the game sorts the list, when somebody can be in it twice.
	mem.SetOrder({17, 16, 0});
	EXPECT_EQ(mem.Read(GAME)[Scene], scene);
	mem.SetOrder({17, 17, 0});
	EXPECT_EQ(mem.Read(GAME)[Scene], scene);
	mem.AddPlayer(18, 3, "Razer", 200 * METRE, 100 * METRE);
	EXPECT_NE(mem.Read(GAME)[Scene], scene);
	mem.Put<u32>(JakX::Player(18) + 0xd0, NIL);
	EXPECT_EQ(mem.Read(GAME)[Scene], scene) << "he is not in this event";
}

TEST(GamePanels, JakXTakesNoRoadThatDoesNotHoldTogether)
{
	const auto expect_no_road = [](u32 address, auto value, const char* what) {
		JakX mem;
		mem.Put(address, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1) << what;
		EXPECT_EQ(f[Scene], 0) << what;
	};
	expect_no_road(MESH + 4, u16(0xffff), "too many edges");
	expect_no_road(MESH + 2, u16(1025), "too many slices");
	expect_no_road(MESH + 0x10, 0u, "no edges");
	expect_no_road(MESH + 0xc, 0u, "no slices");
	expect_no_road(EDGES, 1e9f, "too wide");
	expect_no_road(EDGES + 8, -1e9f, "too high");
	expect_no_road(MESH - 4, 0u, "something else");
	expect_no_road(THE_RACE + 0x5c, NIL, "none");
	JakX end;
	end.Put<u32>(MESH + 0xc, 0x1fff000);
	end.Put<u16>(MESH + 2, 1024);
	EXPECT_EQ(end.Read(GAME)[Scene] & 0x80, 0x80) << "that just fits";
	JakX point;
	point.SetRoad({{0, 0, 1, 1}, {2, 0, 1, 1}, {2, 2, 1, 1}});
	EXPECT_EQ(point.Read(GAME)[Scene], 0) << "too small for a road";
}

TEST(GamePanels, JakXHasNoGaugesWhereTheGameHasNone)
{
	const JakX good;
	ASSERT_EQ(good.Read(GAME)[Valid], 1);
	ExpectRejected(good, GAME, NIL - 1, 0u, "another program");
	ExpectRejected(good, GAME, VIEWS, 2u, "two players");
	ExpectRejected(good, GAME, VEHICLE_DISPLAY, NIL, "no display of the car");
	ExpectRejected(good, GAME, THE_EVENT + 0xfc, NIL, "no display of the event");
	ExpectRejected(good, GAME, HOLDERS + 60 * 4, 0u, "it has gone");
	ExpectRejected(good, GAME, STATS + 0x30, 5u, "another object is there now");
	ExpectRejected(good, GAME, THE_SETTINGS + 0x1ec, 1.0f, "the game hides it");
	ExpectRejected(good, GAME, THE_EVENT + 0xbc, NIL + 8, "it is over");
	for (const u32 results : RESULTS)
		ExpectRejected(good, GAME, results, THE_DISPLAY, "the results");
	for (const u32 pointer : {EVENT, WORLD, PLAYERS, NETWORK, SETTINGS, VEHICLE_ITEMS})
	{
		ExpectRejected(good, GAME, pointer, NIL, "none");
		ExpectRejected(good, GAME, pointer, 0xfffffff0u, "a wild pointer");
	}
	ExpectRejected(good, GAME, LIST + 0xc, NIL, "no player");
	ExpectRejected(good, GAME, JakX::Player(0) + 0xd0, 0u, "of another event");
	ExpectRejected(good, GAME, THE_WORLD + 0x454, NIL, "no event");
	ExpectRejected(good, GAME, THE_EVENT + 0xc0, s8(0), "nobody");
	ExpectRejected(good, GAME, THE_EVENT + 0xc0, s8(25), "too many");
	ExpectRejected(good, GAME, JakX::Player(16) + 0x11e, s8(-2), "no place");
	ExpectRejected(good, GAME, JakX::Player(16) + 0x11e, s8(24), "no place either");
	EXPECT_EQ(Sample(GAME, good.Bytes(), true), Frame{}) << "hardcore mode";
}

TEST(GamePanels, JakXGoesOnWithoutTheCar)
{
	JakX mem;
	mem.SetWeapon(0, 2, 0, 40);
	mem.Put<u32>(HOLDERS, 0);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 0);
	EXPECT_EQ(f[Clip], -1);
	EXPECT_TRUE(JakX::Of(f, 1).out);
	EXPECT_FALSE(JakX::Of(f, 1).shown);
	for (const u32 pointer : {NAMES, MAPS, SMALL_MAP, MARK_KINDS, INFO, RACE})
	{
		JakX bad;
		bad.Put<u32>(pointer, 0xfffffff0);
		EXPECT_EQ(bad.Read(GAME)[Valid], 1) << std::hex << pointer;
	}
	JakX strange;
	strange.SetOrder({16, 0, 17});
	strange.Put<u8>(THE_EVENT + 0xc2, 24);
	strange.Put<u32>(LIST + 0xc + 24 * 4, JakX::Player(16));
	EXPECT_EQ(strange.Read(GAME)[Nearby], 2) << "there is no such player";
	JakX gone;
	gone.Put<u32>(JakX::Player(17) + 0xd0, 0);
	EXPECT_EQ(gone.Read(GAME)[Nearby], 2) << "not in this event";
	strange.Put<u8>(THE_WORLD + 0x3bc, 23);
	EXPECT_EQ(JakX::Of(strange.Read(GAME), 0).driver, 0) << "nor such a driver";
}

TEST(GamePanels, JakXShowsSixOfMore)
{
	JakX mem;
	for (u32 i = 1; i < 8; i++)
		mem.AddPlayer(i, 3, "Kleiver the Second", 100 * METRE, 100 * METRE);
	mem.SetOrder({1, 2, 3, 4, 5, 6, 7, 0});
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Cars], 8);
	EXPECT_EQ(f[Nearby], s32(JAKX_CARS));
	EXPECT_EQ(JakX::Of(f, 5).name, "Kleiver the ") << "as much as there is room for";
	mem.Put<u32>(MARKS + 0x14, NIL);
	EXPECT_EQ(mem.Read(GAME)[Points + JAKX_MARKS], 0) << "and no more";
}

// ---- The game's own display ----

namespace
{
	constexpr u32 TEXTS = 0x18cc, PICTURES = 0x18d0;
	constexpr u32 HIDDEN = 0x80000000;

	JakX WithDisplay()
	{
		JakX mem;
		mem.Put<u32>(mem.Get<u32>(MAP_TYPE) + 0x70, MAP_DRAW);
		for (const auto& [display, texts, pictures] : {std::tuple(STATS, 26, 24), {THE_DISPLAY, 4, 48}})
		{
			mem.Put<u32>(display + TEXTS, texts);
			mem.Put<u32>(display + PICTURES, pictures);
		}
		return mem;
	}
	constexpr u32 DIAL_ITEMS = Bit(Item::Health) | Bit(Item::Energy) | Bit(Item::Magic) | Bit(Item::Weapon) | Bit(Item::Ammunition);
	constexpr u32 RACE_ITEMS = Bit(Item::Party) | Bit(Item::Rank) | Bit(Item::Lap) | Bit(Item::Clock);
} // namespace

TEST(GamePanels, JakXLeavesItsGaugesOut)
{
	const JakX good = WithDisplay();
	for (const u32 items : {DIAL_ITEMS, RACE_ITEMS, DIAL_ITEMS | RACE_ITEMS, Bit(Item::Map), ~Bit(Item::Other)})
	{
		JakX mem = good, expected = good;
		for (const auto& [all, display] : {std::pair(DIAL_ITEMS, THE_DISPLAY), {RACE_ITEMS, STATS}})
		{
			if ((all & items) != all)
				continue;
			for (const u32 count : {TEXTS, PICTURES})
				expected.Put<u32>(display + count, good.Get<u32>(display + count) | HIDDEN);
		}
		if (items & Bit(Item::Map))
			expected.Put<u32>(mem.Get<u32>(MAP_TYPE) + 0x70, DRAWS_NOTHING);
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), items, false));
		EXPECT_EQ(mem.Bytes(), expected.Bytes()) << std::hex << items;
		EXPECT_EQ(mem.Read(GAME), good.Read(GAME));
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), items, false));
	}
	// One display has all of it, so it stays as long as the page lacks something.
	for (const u32 items : {DIAL_ITEMS & ~Bit(Item::Energy), DIAL_ITEMS & ~Bit(Item::Health), DIAL_ITEMS & ~Bit(Item::Magic), DIAL_ITEMS & ~Bit(Item::Weapon),
			 DIAL_ITEMS & ~Bit(Item::Ammunition), RACE_ITEMS & ~Bit(Item::Party), RACE_ITEMS & ~Bit(Item::Rank), RACE_ITEMS & ~Bit(Item::Lap),
			 RACE_ITEMS & ~Bit(Item::Clock)})
	{
		JakX mem = good;
		EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), items, false)) << std::hex << items;
	}
}

TEST(GamePanels, JakXGetsItsGaugesBack)
{
	const JakX good = WithDisplay();
	JakX mem = good;
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false));
	EXPECT_NE(mem.Bytes(), good.Bytes());
	EXPECT_TRUE(AfterLoading().Update(GAME, mem.Bytes(), 0, false)) << "a state that was saved without them";
	EXPECT_EQ(mem.Bytes(), good.Bytes());

	// The event is over, and its display is not to be found any more, but its numbers are still there.
	for (const u32 address : {THE_EVENT + 0xfc, EVENT, NIL - 1, VEHICLE_DISPLAY})
	{
		JakX gone = good;
		OwnDisplay own;
		own.Update(GAME, gone.Bytes(), ~Bit(Item::Other), false);
		gone.Put<u32>(address, 0);
		EXPECT_TRUE(own.Update(GAME, gone.Bytes(), 0, false));
		EXPECT_EQ(gone.Get<u32>(STATS + TEXTS), 26u) << std::hex << address;
		EXPECT_EQ(gone.Get<u32>(THE_DISPLAY + PICTURES), 48u);
		EXPECT_EQ(gone.Get<u32>(gone.Get<u32>(MAP_TYPE) + 0x70), MAP_DRAW);
	}
}

TEST(GamePanels, JakXLeavesAnUnknownDisplayAlone)
{
	JakX mem = WithDisplay();
	mem.Put<u32>(mem.Get<u32>(MAP_TYPE) + 0x70, MAP_DRAW + 4);
	EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), Bit(Item::Map), false));
	EXPECT_TRUE(OwnDisplay().Update(GAME, mem.Bytes(), Bit(Item::Map) | RACE_ITEMS, false)) << "the rest can go";
	for (const std::initializer_list<u32>& types : {std::initializer_list<u32>{OTHER_TYPE}, {}, {RANK_TYPE, OTHER_TYPE}})
	{
		JakX other = WithDisplay();
		other.SetItems(types);
		const std::vector<u8> before = other.Bytes();
		EXPECT_FALSE(OwnDisplay().Update(GAME, other.Bytes(), ~(DIAL_ITEMS | Bit(Item::Map)), false));
		EXPECT_EQ(other.Bytes(), before);
	}
	for (const auto& [type, item] : {std::pair(SCORE_TYPE, Item::Score), {SCORES_TYPE, Item::Party}, {MEDAL_TYPE, Item::Goal}, {LEADER_TYPE, Item::Goal},
			 {BONUS_TYPE, Item::Lap}})
	{
		JakX event = WithDisplay();
		event.SetItems({type});
		EXPECT_FALSE(OwnDisplay().Update(GAME, event.Bytes(), ~(Bit(item) | DIAL_ITEMS | Bit(Item::Map)), false));
		EXPECT_TRUE(OwnDisplay().Update(GAME, event.Bytes(), Bit(item), false));
		EXPECT_EQ(event.Get<u32>(STATS + TEXTS), 26 | HIDDEN);
	}
	JakX teams = WithDisplay();
	teams.SetItems({SCORES_TYPE, CLOCK_TYPE});
	constexpr u32 listed = Bit(Item::Party) | Bit(Item::Clock);
	for (const u32 number : {0, 16, 17})
		teams.Put<u8>(JakX::Player(number) + 0xed, number == 17 ? 2 : 0);
	EXPECT_FALSE(OwnDisplay().Update(GAME, teams.Bytes(), listed, false)) << "teams that the page does not show";
	teams.Put<u8>(JakX::Player(17) + 0xed, 1);
	EXPECT_TRUE(OwnDisplay().Update(GAME, teams.Bytes(), listed, false));
	JakX none = WithDisplay();
	none.Put<u32>(VEHICLE_DISPLAY, NIL);
	none.Put<u32>(TEXTS, 16 | HIDDEN);
	EXPECT_FALSE(AfterLoading().Update(GAME, none.Bytes(), 0, false)) << "without a display these are words of something else";
	JakX strange = WithDisplay();
	strange.Put<u32>(THE_DISPLAY + TEXTS, 65);
	strange.Put<u32>(THE_DISPLAY + PICTURES, 0x40000000);
	const std::vector<u8> before = strange.Bytes();
	EXPECT_FALSE(OwnDisplay().Update(GAME, strange.Bytes(), DIAL_ITEMS, false));
	EXPECT_EQ(strange.Bytes(), before);
}

// ---- Pictures ----

namespace
{
	constexpr Parts COURSE = DISC_PART << 1, FACES = DISC_PART << 2, DISPLAY = DISC_PART << 3;

	/// By their names. None may come twice.
	std::map<std::string, Picture> PicturesIn(const JakX& mem, Parts wanted, Parts* published = nullptr)
	{
		std::vector<Snapshot> shots = TexturesInMemory(GAME, wanted);
		CaptureMain(shots, mem.Bytes());
		Collector out;
		const Parts parts = PublishTextures(shots, out.Sink());
		if (published)
			*published = parts;
		std::map<std::string, Picture> pictures;
		for (const Picture& picture : out.pictures)
			EXPECT_TRUE(pictures.emplace(picture.name, picture).second) << picture.name;
		return pictures;
	}

	std::vector<float> Numbers(const Picture& picture)
	{
		std::vector<float> numbers;
		for (size_t i = 0; i + 1 < picture.pixels.size(); i += 2)
		{
			const u32 bits = picture.pixels[i] << 16 | (picture.pixels[i + 1] & 0xffff);
			numbers.push_back(std::bit_cast<float>(bits));
		}
		return numbers;
	}

	/// One page of the game's textures: builds what it sends to graphics memory out of made-up pictures there.
	class Page
	{
	public:
		Page(JakX& mem, u32 number, std::string_view name)
			: page(0xb00004 + number * 0x20000)
			, words(0xb10000 + number * 0x20000)
			, m_mem(mem)
		{
			mem.SetType(page, PAGE_TYPE);
			mem.Put<u32>(page + 4, page + 0x4000);
			std::copy(name.begin(), name.end(), mem.Bytes().begin() + page + 0x4004);
			mem.Put<u32>(page + 0x18, words);
			mem.Put<u32>(page + 0x20, START);
		}
		void PutInLevel(u32 level, u32 slot) { m_mem.Put<u32>(THE_LEVELS + 0x220 + level * 0x5a0 + 0x100 + slot * 4, page); }

		/// Adds a texture at a block of 256 bytes. The colour of an index depends on `shade`.
		u32 Add(std::string_view name, int width, int height, int depth, u32 block, u32 palette, u32 shade)
		{
			const u32 number = m_count++, texture = page + 0x1000 + number * 0x80;
			m_mem.SetType(texture, TEXTURE_TYPE);
			m_mem.Put<u32>(page + 0xc, m_count);
			m_mem.Put<u32>(page + 0x7c + number * 4, texture);
			m_mem.Put<u16>(texture, static_cast<u16>(width));
			m_mem.Put<u16>(texture + 2, static_cast<u16>(height));
			m_mem.Put<u8>(texture + 6, depth == 8 ? 0x13 : 0x14);
			m_mem.Put<u16>(texture + 0xa, static_cast<u16>(START / 64 + block));
			m_mem.Put<u16>(texture + 0x18, static_cast<u16>(START / 64 + palette));
			m_mem.Put<u32>(texture + 0x24, page + 0x5000 + number * 0x40);
			std::copy(name.begin(), name.end(), m_mem.Bytes().begin() + page + 0x5004 + number * 0x40);
			for (int y = 0; y < height; y++)
			{
				for (int x = 0; x < width; x++)
				{
					if (depth == 8)
						m_graphics.WritePixel8(x, y, IndexAt(x, y, 8), block, 2);
					else
						m_graphics.WritePixel4(x, y, IndexAt(x, y, 4), block, 2);
				}
			}
			for (int i = 0; i < 1 << depth; i++)
				m_graphics.WritePixel32(PaletteX(i, depth), PaletteY(i, depth), Colour(i, shade), palette, 1);
			// The game says a little less than it sends.
			m_mem.Put<u32>(page + 0x1c, ROWS * 128 - 0x700);
			for (int i = 0; i < ROWS * 128; i++)
				m_mem.Put<u32>(words + i * 4, m_graphics.ReadPixel32(i % 128, i / 128, 0, 2));
			return texture;
		}

		static u32 Colour(int i, u32 shade) { return i ? 0x80000000 | u32(i) | shade << 8 : 0; }
		static u32 Published(int i, u32 shade) { return i ? 0xff000000 | u32(i) << 16 | shade << 8 : 0; }

		static constexpr u32 START = 0x4000;
		static constexpr int ROWS = 128;
		const u32 page, words;

	private:
		JakX& m_mem;
		u32 m_count = 0;
		GSLocalMemory m_graphics;
	};
} // namespace

TEST(GamePanelArt, DrawsTheRoadOfJakX)
{
	JakX mem;
	Parts parts = 0;
	std::map<std::string, Picture> pictures = PicturesIn(mem, COURSE, &parts);
	EXPECT_EQ(parts, COURSE);
	ASSERT_EQ(pictures.size(), 2u);
	const Picture& course = pictures.at("course");
	EXPECT_EQ(course.width, 1024);
	EXPECT_EQ(course.height, 536);
	EXPECT_EQ(Numbers(pictures.at("ground")), (std::vector<float>{0, 0, 1024, 536}));
	const auto at = [&](float x, float z) { return course.pixels[static_cast<int>(24 + z * 1.952f) * course.width + static_cast<int>(24 + x * 1.952f)]; };
	const u32 road = at(250, 5);
	EXPECT_EQ(road >> 24, 255u);
	EXPECT_EQ(at(495, 125), road);
	EXPECT_EQ(at(5, 125), road) << "the last piece leads back to the start";
	EXPECT_EQ(at(250, 125), 0u) << "in the middle there is nothing";
	EXPECT_EQ(course.pixels[0], 0u);
	EXPECT_NE(at(4, 4), road) << "the line of the start goes across the road";
	EXPECT_EQ(at(4, 4) >> 24, 255u);

	JakX bad = mem;
	bad.Put<u16>(SLICES + 2, 0xffff);
	pictures = PicturesIn(bad, COURSE);
	ASSERT_EQ(pictures.size(), 2u) << "a piece that leads nowhere is left out";
	bad.Put<u32>(MESH + 0xc, 0);
	EXPECT_TRUE(PicturesIn(bad, COURSE).empty());
}

TEST(GamePanelArt, TakesTheMapOfAnArenaOfJakX)
{
	JakX mem;
	mem.SetArena(0, 0, 4 * METRE);
	Page before(mem, 1, "before-it");
	before.PutInLevel(0, 1);
	before.Add("something", 128, 128, 8, 0, 132, 9);
	Page page(mem, 0, "some-minimap");
	page.PutInLevel(3, 2);
	page.Add("another", 32, 32, 4, 128, 140, 9);
	const u32 texture = page.Add("map-of-it", 128, 128, 8, 0, 132, 5);
	EXPECT_TRUE(PicturesIn(mem, COURSE).empty()) << "the game has not chosen it yet";
	mem.Put<u32>(SMALL + 0xf8, texture);
	Parts parts = 0;
	const std::map<std::string, Picture> pictures = PicturesIn(mem, COURSE, &parts);
	EXPECT_EQ(parts, COURSE);
	ASSERT_EQ(pictures.size(), 2u);
	const Picture& course = pictures.at("course");
	ASSERT_EQ(course.width, 1024);
	ASSERT_EQ(course.height, 1024);
	EXPECT_EQ(Numbers(pictures.at("ground")), (std::vector<float>{0, 0, 1024, 1024}));
	EXPECT_NEAR(course.pixels[1024 * 600 + 700] >> 8 & 255, 5, 1);
	EXPECT_GT(course.pixels[1024 * 600 + 700] >> 24, 200u);
	JakX bad = mem;
	bad.Put<u16>(texture + 2, 64);
	EXPECT_TRUE(PicturesIn(bad, COURSE).empty()) << "all of them have the same size";
}

TEST(GamePanelArt, TakesTheFacesOfTheDriversOfJakX)
{
	JakX mem;
	Page first(mem, 0, "first"), second(mem, 1, "second");
	first.Add("upper", 64, 64, 8, 0, 100, 5);
	first.Add("lower", 64, 32, 8, 32, 104, 6);
	second.Add("other", 64, 64, 8, 0, 100, 7);
	second.Add("upper", 64, 64, 8, 32, 104, 8);
	second.Add("lower", 64, 32, 8, 64, 108, 9);
	mem.Put<u32>(THE_PAGES, 4);
	const auto put_page = [&](u32 number, u32 page) { mem.Put<u32>(THE_PAGES + 4 + number * 0xc + 4, page); };
	put_page(1, first.page);
	put_page(3, second.page);
	const auto describe = [&](u32 driver, u32 page, u32 upper, u32 lower) {
		const u32 description = THE_DRIVERS + 0x200 + driver * 0x40 - 4;
		mem.Put<u32>(THE_DRIVERS + 0xc + driver * 4, description);
		mem.Put<u32>(description + 0x10, page << 20 | upper << 8);
		mem.Put<u32>(description + 0x14, page << 20 | lower << 8);
	};
	describe(0, 1, 0, 1);
	describe(5, 3, 1, 2);
	describe(10, 2, 0, 1);
	Parts parts = 0;
	EXPECT_TRUE(PicturesIn(mem, FACES, &parts).empty()) << "one of them is not there yet";
	EXPECT_EQ(parts, 0u);
	describe(10, 1, 0, 1);
	const std::map<std::string, Picture> pictures = PicturesIn(mem, FACES, &parts);
	EXPECT_EQ(parts, FACES);
	ASSERT_EQ(pictures.size(), 3u);
	for (const auto& [name, upper, lower] : {std::tuple("face1", 5, 6), {"face6", 8, 9}, {"face11", 5, 6}})
	{
		const Picture& face = pictures.at(name);
		ASSERT_EQ(face.width, 64);
		ASSERT_EQ(face.height, 96);
		EXPECT_EQ(face.pixels[64 * 10 + 20], Page::Published(IndexAt(20, 10, 8), upper)) << name;
		EXPECT_EQ(face.pixels[64 * 74 + 20], Page::Published(IndexAt(20, 10, 8), lower)) << name;
	}
	JakX bad = mem;
	bad.Put<u32>(THE_PAGES, 3);
	EXPECT_TRUE(PicturesIn(bad, FACES).empty()) << "a page beyond the list";
	JakX twice = mem;
	twice.Put<s8>(THE_WORLD + 0x3bc + 16, 0);
	EXPECT_EQ(PicturesIn(twice, FACES).size(), 2u) << "two with the same driver";
	JakX few = mem;
	few.SetOrder({0});
	EXPECT_EQ(PicturesIn(few, FACES).size(), 1u);
}

TEST(GamePanelArt, TakesTheDisplayOfJakX)
{
	JakX mem;
	Page page(mem, 0, "level-default-minimap");
	page.PutInLevel(18, 5);
	page.Add("hud-w-mine-01", 64, 64, 4, 0, 200, 5);
	page.Add("hud-w-mine-01-other", 64, 64, 4, 8, 201, 6);
	const u32 dial = page.Add("hud-display-weapon-field-red", 64, 64, 8, 32, 204, 7);
	Parts parts = 0;
	const std::map<std::string, Picture> pictures = PicturesIn(mem, DISPLAY, &parts);
	EXPECT_EQ(parts, DISPLAY);
	ASSERT_EQ(pictures.size(), 2u);
	const Picture &mine = pictures.at("weapon14"), &red = pictures.at("red");
	ASSERT_EQ(mine.pixels.size(), 64u * 64);
	ASSERT_EQ(red.pixels.size(), 64u * 64);
	for (int i = 0; i < 64 * 64; i++)
	{
		ASSERT_EQ(mine.pixels[i], Page::Published(IndexAt(i % 64, i / 64, 4), 5));
		ASSERT_EQ(red.pixels[i], Page::Published(IndexAt(i % 64, i / 64, 8), 7));
	}
	JakX far = mem;
	far.Put<u16>(dial + 0xa, 0xffff);
	EXPECT_EQ(PicturesIn(far, DISPLAY).size(), 1u) << "a place outside of what is sent";
	JakX deep = mem;
	deep.Put<u8>(dial + 6, 0);
	EXPECT_EQ(PicturesIn(deep, DISPLAY).size(), 1u) << "another format";
	JakX large = mem;
	large.Put<u16>(dial, 256);
	EXPECT_EQ(PicturesIn(large, DISPLAY).size(), 1u);
	for (const auto& [offset, value] : {std::pair(0x18u, 0u), {0x18u, 0x01fffffcu}, {0x1cu, 0u}, {0x1cu, 0x20001u}, {0x1cu, 0xffffffffu}})
	{
		JakX bad = mem;
		bad.Put<u32>(page.page + offset, value);
		EXPECT_TRUE(PicturesIn(bad, DISPLAY).empty()) << std::hex << value;
	}
	JakX renamed = mem;
	renamed.Put<u8>(page.page + 0x4004, 'L');
	EXPECT_TRUE(PicturesIn(renamed, DISPLAY).empty());
}

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// True Crime: New York City's panel: its reader, what it takes off the game's screen, and the map and pictures it makes from the disc.

#include "panels/TrueCrime/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <array>
#include <functional>
#include <limits>
#include <map>
#include <random>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::TrueCrime;

	// The objects the game keeps, at places made up here, and the words of the program that lead to them.
	constexpr u32 HIM = 0x00a00000, WORLD = 0x00a10000, HEALTH = 0x00a20000, MISSION = 0x00a30000, ARMS = 0x00a40000, BODY = 0x00a50000;
	constexpr u32 RIGHT = 0x00a60000, LEFT = 0x00a70000, CAR = 0x00a80000, SHOWN = 0x00a90000, LISTED = 0x00aa0000, SOMEBODY = 0x00ab0000;
	constexpr u32 HIM_AT = 0x502420, WORLD_AT = 0x503398, DISPLAY = 0x52ad80, SHOWN_AT = DISPLAY + 0xc1c, LIST_AT = DISPLAY + 0x3c;
	constexpr u32 TASK = DISPLAY + 0x4c;
	constexpr u32 CAREER = WORLD + 0x1d0, STEPS = 0x53e1e8, CRIME = 0x4d664c, LIMITS = 0x53e24c;

	/// The objects of the game's display: their number in its table, the entry in the file of menus that each comes from, and their place from
	/// the left.
	constexpr u32 ALL_OBJECTS = 0x00ac0000, TABLE = 0x00ad0000, OBJECTS = 0x00ae0000, MENUS = 0x1d59240;
	struct Placed
	{
		u32 number, entry, at, shown, hidden, items;
	};
	constexpr u32 AWAY = 0x44800000; // 1024
	constexpr Placed PLACES[] = {{155, 0xe648, 0x30, 0xc1700000, AWAY, Bit(Item::Weapon)}, {74, 0x1c39c, 0x30, 0x436f0000, AWAY, Bit(Item::Health) | Bit(Item::Money)},
		{77, 0x1f838, 0x30, 0x43898000, AWAY, Bit(Item::Stamina)}, {117, 0x20d78, 0x30, 0x43460000, AWAY, Bit(Item::Rank)},
		{97, 0x1895c, 0x30, 0x436f0000, AWAY, Bit(Item::Energy)}, {0, 0x25e08, 0x24, 0x425c0000, AWAY, Bit(Item::Map)}, {3, 0x2ab94, 0x24, 115, 1024, Bit(Item::Map)},
		{2, 0x2ac90, 0x24, 115, 1024, Bit(Item::Map)}, {1, 0x2ad8c, 0x24, 115, 1024, Bit(Item::Map)}};
	constexpr u32 ALL = Bit(Item::Weapon) | Bit(Item::Health) | Bit(Item::Money) | Bit(Item::Stamina) | Bit(Item::Rank) | Bit(Item::Energy) | Bit(Item::Map);
	constexpr u32 ObjectOf(const Placed& placed) { return OBJECTS + placed.number * 0x100; }

	/// Close to what the reader has for a place, which can be off by one of its sixteenths of a pixel.
	void ExpectAt(s32 place, float x, float z)
	{
		EXPECT_NEAR(place >> 16, (195 + x * 0.218109) * 16, 1.01);
		EXPECT_NEAR(place & 0xffff, (825 - z * 0.218109) * 16, 1.01);
	}

	/// Puts something into the world, or into something else, turned clockwise by a part of the circle.
	void Stand(GuestMemory& mem, u32 object, float x, float z, float turned = 0, u32 in = 0)
	{
		const float angle = turned * 2 * 3.14159265f;
		const std::array<float, 16> axes = {std::cos(angle), 0, -std::sin(angle), 0, 0, 1, 0, 0, std::sin(angle), 0, std::cos(angle), 0, x, 3, z, 1};
		mem.Put(object + 0x18, in);
		mem.Put(object + 0x30, axes);
	}

	void Write(GuestMemory& mem, u32 at, std::string_view text)
	{
		for (size_t i = 0; i <= text.size(); i++)
			mem.Put<u8>(at + i, i < text.size() ? text[i] : 0);
	}

	std::string TextOf(const Frame& f, u32 at, u32 size)
	{
		std::string text;
		for (u32 i = 0; i < size * 4; i++)
		{
			if (const char letter = static_cast<char>(f[Points + at + i / 4] >> i % 4 * 8))
				text += letter;
		}
		return text;
	}

	/// A list of marks, each with its kind and its place, or the person whose place it has. The last entry stands for nothing.
	struct Mark
	{
		u32 kind;
		float x, z;
		u32 whose = 0;
	};
	void PutMarks(GuestMemory& mem, const std::vector<Mark>& marks)
	{
		mem.Put(LIST_AT, LISTED);
		for (u32 i = 0; i <= marks.size(); i++)
		{
			const u32 node = LISTED + i * 0x40, mark = node + 0x10;
			const bool last = i == marks.size();
			mem.Put(node, last ? 0 : node + 0x40);
			mem.Put(node + 8, mark);
			mem.Put(mark, last ? 0 : marks[i].whose);
			mem.Put(mark + 0x10, last ? 0 : marks[i].x);
			mem.Put(mark + 0x18, last ? 0 : marks[i].z);
			mem.Put(mark + 0x20, last ? 1 : marks[i].kind);
		}
	}

	/// On foot, looking to the east.
	GuestMemory OnFoot()
	{
		GuestMemory mem;
		mem.Put(HIM_AT, HIM);
		mem.Put(WORLD_AT, WORLD);
		mem.Put(SHOWN_AT, SHOWN);
		mem.Put(HIM + 0x98, BODY);
		mem.Put(HIM + 0xa4, ARMS);
		mem.Put(HIM + 0xac, HEALTH);
		Stand(mem, HIM, 100, -2000, .25f);
		mem.Put(HEALTH + 8, 400.0f);
		mem.Put(HEALTH + 0x10, 300.0f);
		mem.Put<u32>(BODY + 0x10, 4);
		mem.Put(BODY + 0xac, 45.0f);
		mem.Put<u32>(ARMS + 0x78, 0);
		mem.Put<u32>(ARMS + 0x7c, 3);
		mem.Put(WORLD + 0x2638, MISSION);
		mem.Put(CAREER + 8, 45.0f);
		mem.Put<s32>(CAREER + 0x10, 179149);
		mem.Put<s32>(CAREER + 0x24, 700);
		mem.Put<s32>(CAREER + 0x30, 5);
		for (u32 i = 0; i < 7; i++)
			mem.Put(STEPS + i * 4, 100.0f * (7 - i));
		for (u32 i = 0; i < 5; i++)
			mem.Put(LIMITS + i * 4, 100.0f * (i + 1));
		mem.Put<u32>(MISSION + 0xc40, 0xffffffff);
		mem.Put<s32>(CAREER + 0x28, 3105);
		mem.Put<s32>(CAREER + 0x2c, 1560);
		Write(mem, TASK, "FIND KEV LAR");
		mem.Put(SHOWN + 0x18, ALL_OBJECTS);
		mem.Put(ALL_OBJECTS + 0x4c, TABLE);
		mem.Put<u32>(ALL_OBJECTS + 0x50, 235);
		for (const Placed& placed : PLACES)
		{
			mem.Put(TABLE + placed.number * 4, ObjectOf(placed));
			mem.Put(ObjectOf(placed) + 0x14, MENUS + placed.entry);
			mem.Put(ObjectOf(placed) + placed.at, placed.shown);
		}
		return mem;
	}

	void PutWeapon(GuestMemory& mem, u32 hand, u32 weapon, u32 kind, s32 picture, s32 rounds, s32 room)
	{
		mem.Put(ARMS + hand, weapon);
		Write(mem, weapon + 0x310, ".38 Auto");
		mem.Put(weapon + 0x324, kind);
		mem.Put(weapon + 0x340, picture);
		mem.Put(weapon + 0x364, room);
		mem.Put(weapon + 0x39c, kind == 3 ? rounds : 11);
		mem.Put(weapon + 0x3a0, kind == 3 ? 3 : rounds);
		mem.Put<u32>(ARMS + 0x7c, 2);
	}

	/// In a car that goes north, damaged on three sides.
	GuestMemory Driving()
	{
		GuestMemory mem = OnFoot();
		Stand(mem, CAR, -200, -1000);
		Stand(mem, HIM, 1, 2, 0, CAR);
		mem.Put<u8>(CAR + 8, 2);
		mem.Put(CAR + 0x330, 800.0f);
		mem.Put(CAR + 0x334, 100.0f);
		mem.Put(CAR + 0x338, 200.0f);
		mem.Put(CAR + 0x33c, 0.0f);
		mem.Put(CAR + 0x340, 150.0f);
		return mem;
	}
} // namespace

TEST(TrueCrime, ReadsHimOnFoot)
{
	GuestMemory mem = OnFoot();
	Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 750);
	EXPECT_EQ(f[Capacity], 1000);
	EXPECT_EQ(f[Stamina], 450);
	EXPECT_EQ(f[StaminaCap], 1000);
	EXPECT_EQ(f[Money], 179149);
	EXPECT_EQ(f[Wanted], 750);
	EXPECT_EQ(f[Vehicle], 0);
	EXPECT_EQ(f[Held], 0);
	EXPECT_EQ(f[TrueCrimeStance], 5);
	EXPECT_EQ(f[Facing], 90);
	EXPECT_EQ(f[Nearby], 0);
	EXPECT_EQ(f[Indoors], 0);
	ExpectAt(f[East] << 16 | f[North], 100, -2000);
	EXPECT_EQ(f[TrueCrimeGood], 3105);
	EXPECT_EQ(f[TrueCrimeBad], 1560);
	EXPECT_EQ(TextOf(f, TRUE_CRIME_TASK, TRUE_CRIME_TASK_SIZE), "FIND KEV LAR");

	// A kind of six or more stands for the way that is in another place.
	mem.Put<u32>(BODY + 0x10, 7);
	mem.Put<u32>(BODY + 0x94, 2);
	EXPECT_EQ(mem.Read(GAME)[TrueCrimeStance], 3);
	mem.Put<u32>(BODY + 0x94, 5);
	EXPECT_EQ(mem.Read(GAME)[TrueCrimeStance], 0) << "there are five";
	for (const s32 wrong : {-1, -5})
	{
		mem.Put(BODY + 0x10, wrong);
		EXPECT_EQ(mem.Read(GAME)[TrueCrimeStance], 0);
	}
	mem.Put<u32>(BODY + 0x10, 0xffffffff);
	EXPECT_EQ(mem.Read(GAME)[TrueCrimeStance], 0);
	mem.Put<s32>(CAREER + 0x10, -250);
	EXPECT_EQ(mem.Read(GAME)[Money], -250);
	mem.Put(CAREER + 8, 70.0f);
	EXPECT_EQ(mem.Read(GAME)[Wanted], 1000);
	mem.Put(BODY + 0xac, 130.0f);
	mem.Put(HEALTH + 0x10, -20.0f);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Stamina], 1000);
	EXPECT_EQ(f[Health], 0);
	Stand(mem, HIM, 100, -2000, -.125f);
	EXPECT_EQ(mem.Read(GAME)[Facing], 315);
}

TEST(TrueCrime, HasTheWayToTheNextRank)
{
	// The steps are 700, 600 and so on down to 100 points here, and he goes from the last rank, 7, to the first.
	GuestMemory mem = OnFoot();
	const auto at = [&](s32 rank, s32 points) {
		mem.Put(CAREER + 0x30, rank);
		mem.Put(CAREER + 0x24, points);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Rank], std::clamp(rank, 0, 7));
		return f[Progress];
	};
	EXPECT_EQ(at(7, 50), 500);
	EXPECT_EQ(at(6, 150), 250) << "after the 100 for the first step";
	EXPECT_EQ(at(5, 450), 500);
	EXPECT_EQ(at(5, 100), 0);
	EXPECT_EQ(at(2, 9000), 1000);
	EXPECT_EQ(at(1, 9000), 0) << "there is none above";
	EXPECT_EQ(at(0, 9000), 0);
	EXPECT_EQ(at(9, 50), 500);
	mem.Put(STEPS + 6 * 4, 0.0f);
	EXPECT_EQ(at(7, 50), 0);
}

TEST(TrueCrime, HasTheCrimeOfThePrecincts)
{
	GuestMemory mem = OnFoot();
	EXPECT_EQ(mem.Read(GAME)[TrueCrimeSouth], 0);
	mem.Put(CRIME, 100.0f);
	mem.Put(CRIME + 16, 101.0f);
	mem.Put(CRIME + 2 * 16, 300.0f);
	mem.Put(CRIME + 9 * 16, 442.0f);
	mem.Put(CRIME + 10 * 16, 350.0f);
	mem.Put(CRIME + 19 * 16, 150.0f);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[TrueCrimeSouth], 1 << 2 | 2 << 4 | 3 << 18);
	EXPECT_EQ(f[TrueCrimeNorth], 3 | 1 << 18);
	mem.Put<u32>(CRIME, 0x7fc00000);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
}

TEST(TrueCrime, ReadsWhatHeHolds)
{
	GuestMemory mem = OnFoot();
	PutWeapon(mem, 0x38, RIGHT, 2, 31, 9, 15);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Held], 32);
	EXPECT_EQ(f[Clip], 9);
	EXPECT_EQ(f[Magazine], 15);
	EXPECT_EQ(TextOf(f, TRUE_CRIME_WEAPON, TRUE_CRIME_WEAPON_SIZE), ".38 Auto");
	EXPECT_EQ(f[TrueCrimeLeft], 0);
	EXPECT_EQ(f[TrueCrimeStance], 0) << "the game has the weapon in its place";
	PutWeapon(mem, 0x3c, LEFT, 2, 0, 80, 60);
	f = mem.Read(GAME);
	EXPECT_EQ(f[TrueCrimeLeft], 1);
	EXPECT_EQ(f[TrueCrimeLeftClip], 60);
	EXPECT_EQ(f[TrueCrimeLeftRoom], 60);

	// While it changes, the state is the one before.
	mem.Put<u32>(ARMS + 0x7c, 3);
	EXPECT_EQ(mem.Read(GAME)[Held], 0);
	mem.Put<u32>(ARMS + 0x78, 2);
	EXPECT_EQ(mem.Read(GAME)[Held], 32);

	mem.Put<u32>(ARMS + 0x38, 0);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Held], 0);
	EXPECT_EQ(f[TrueCrimeLeft], 1);
	EXPECT_EQ(f[TrueCrimeStance], 0) << "one in the left hand alone";

	mem.Put<u32>(ARMS + 0x3c, 0);
	PutWeapon(mem, 0x38, RIGHT, 3, 62, 7, 90);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Held], 63);
	EXPECT_EQ(f[Clip], 7);
	EXPECT_EQ(f[Magazine], 12) << "what any weapon without rounds can take";
	for (const auto& [kind, picture] : {std::pair(1u, 5), {4u, 5}, {2u, 63}, {2u, -1}, {2u, -2}})
	{
		PutWeapon(mem, 0x38, RIGHT, kind, picture, 7, 90);
		f = mem.Read(GAME);
		EXPECT_EQ(f[Held], 0) << kind << " " << picture;
		EXPECT_EQ(TextOf(f, TRUE_CRIME_WEAPON, TRUE_CRIME_WEAPON_SIZE), "");
		EXPECT_EQ(f[TrueCrimeStance], 5);
	}
	PutWeapon(mem, 0x38, RIGHT, 2, 5, -7, -90);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Clip], 0);
	EXPECT_EQ(f[Magazine], 0);
}

TEST(TrueCrime, ReadsTheCar)
{
	GuestMemory mem = Driving();
	Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Vehicle], 1);
	EXPECT_EQ(f[TrueCrimeSides], 125 | 62 << 8 | 250 << 16) << "in front, behind and left";
	EXPECT_EQ(f[Facing], 0);
	ExpectAt(f[East] << 16 | f[North], -199, -998);

	// The car's own turn goes for him too: its right is south now.
	Stand(mem, CAR, -200, -1000, .25f);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Facing], 90);
	ExpectAt(f[East] << 16 | f[North], -198, -1001);

	mem.Put<u32>(CAR + 0x350, 1);
	EXPECT_EQ(mem.Read(GAME)[Vehicle], 2);
	mem.Put(CAR + 0x330, 0.0f);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Vehicle], 0);
	EXPECT_EQ(f[TrueCrimeSides], 0);
	mem = Driving();
	mem.Put<u8>(CAR + 8, 3);
	EXPECT_EQ(mem.Read(GAME)[Vehicle], 0) << "something else that carries him";
	// Things one in the other without an end.
	mem.Put(CAR + 0x18, CAR);
	(void)mem.Read(GAME);
}

TEST(TrueCrime, HasTheMarksOfTheMap)
{
	GuestMemory mem = OnFoot();
	Stand(mem, SOMEBODY, 300, -2500);
	PutMarks(mem, {{1, 10, -100}, {2, 0, 0, SOMEBODY}, {5, 20, -200}, {16, 30, -300}, {27, 40, -400}, {28, 50, -500}, {0, 60, -600}, {3, 99999, 0}});
	mem.Put<u32>(MISSION + 0xc40, 1);
	mem.Put(MISSION + 0xc30, -100.0f);
	mem.Put(MISSION + 0xc38, -1500.0f);
	Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Nearby], 4);
	EXPECT_EQ(f[Points + 1], 2);
	ExpectAt(f[Points], 10, -100);
	EXPECT_EQ(f[Points + 3], 3);
	ExpectAt(f[Points + 2], 300, -2500);
	EXPECT_EQ(f[Points + 5], 27);
	EXPECT_EQ(f[Points + 7], 2) << "where he has to go";
	ExpectAt(f[Points + 6], -100, -1500);

	mem.Put<u8>(WORLD + 0x1081, 1);
	f = mem.Read(GAME);
	ASSERT_EQ(f[Nearby], 5);
	EXPECT_EQ(f[Points + 5], 12) << "the cars, which it can show or not";
	mem.Put<s32>(SOMEBODY + 4, -1);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 4) << "somebody who is no more";

	mem.Put(MISSION + 0x2270, 122.0f);
	mem.Put(MISSION + 0x2278, -460.0f);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 4) << "the place that he has marked, and he has taken it away again";
	mem.Put<u32>(MISSION + 0x2280, 1);
	f = mem.Read(GAME);
	ASSERT_EQ(f[Nearby], 5);
	EXPECT_EQ(f[Points + 1], 17);
	ExpectAt(f[Points], 122, -460);
	mem.Put<u32>(MISSION + 0x2280, 0);

	const std::pair<u32, s32> goals[] = {{0, 3}, {1, 2}, {2, 19}};
	for (const auto& [goal, icon] : goals)
	{
		PutMarks(mem, {});
		mem.Put(MISSION + 0xc40, goal);
		f = mem.Read(GAME);
		ASSERT_EQ(f[Nearby], 1) << goal;
		EXPECT_EQ(f[Points + 1], icon);
	}
	mem.Put<u32>(MISSION + 0xc40, 3);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 0);
	PutMarks(mem, std::vector<Mark>(40, {1, 10, -100}));
	f = mem.Read(GAME);
	EXPECT_EQ(f[Nearby], static_cast<s32>(TRUE_CRIME_MARKS));
	EXPECT_EQ(TextOf(f, TRUE_CRIME_TASK, TRUE_CRIME_TASK_SIZE), "FIND KEV LAR") << "behind the marks";
	mem.Put(LISTED, LISTED);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1) << "a list without an end";
}

TEST(TrueCrime, TurnsItsMapWithTheCamera)
{
	constexpr u32 CAMERA_AHEAD = 0x57c430, FIXED = WORLD + 0x1164;
	GuestMemory mem = OnFoot();
	const auto look = [&mem](float east, float up, float north) { mem.Put(CAMERA_AHEAD, std::array{east, up, north}); };
	look(0, 0, 1);
	EXPECT_EQ(mem.Read(GAME)[Turned], 0);
	look(.5f, .7f, .5f);
	EXPECT_EQ(mem.Read(GAME)[Turned], -450) << "the north-east is on top";
	EXPECT_EQ(mem.Read(GAME)[Facing], 45) << "the arrow goes by the camera";
	look(-1, 0, 0);
	EXPECT_EQ(mem.Read(GAME)[Turned], 900);
	EXPECT_EQ(mem.Read(GAME)[Facing], 270);
	for (const float wrong : {0.0f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()})
	{
		look(wrong, 1, 0);
		EXPECT_EQ(mem.Read(GAME)[Turned], KEEPS_TURN) << wrong;
		EXPECT_EQ(mem.Read(GAME)[Facing], 90) << "his own";
	}

	look(-1, 0, 0);
	mem.Put<u32>(WORLD + 0x2668, 1);
	EXPECT_EQ(mem.Read(GAME)[Turned], KEEPS_TURN) << "in a building";
	for (const u32 indoors : {0, 1})
	{
		mem.Put<u32>(WORLD + 0x2668, indoors);
		mem.Put<u8>(FIXED, 1);
		EXPECT_EQ(mem.Read(GAME)[Turned], 0) << "the player wants it fixed";
	}
}

TEST(TrueCrime, IndoorsHeIsWhereTheBuildingIs)
{
	GuestMemory mem = OnFoot();
	mem.Put<u32>(WORLD + 0x2668, 1);
	mem.Put(WORLD + 0xc0, 400.0f);
	mem.Put(WORLD + 0xc8, -2900.0f);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Indoors], 1);
	ExpectAt(f[East] << 16 | f[North], 400, -2900);
	EXPECT_EQ(f[Facing], 0);
	mem = OnFoot();
	Stand(mem, HIM, 9999, -2000);
	EXPECT_EQ(mem.Read(GAME)[East], -1) << "outside of the map";
	EXPECT_EQ(mem.Read(GAME)[North], -1);
}

TEST(TrueCrime, HasNoGaugesOutsideOfPlay)
{
	for (const u32 pointer : {HIM_AT, WORLD_AT, SHOWN_AT, HIM + 0xac, WORLD + 0x2638})
	{
		GuestMemory mem = OnFoot();
		mem.Put<u32>(pointer, 0);
		EXPECT_EQ(mem.Read(GAME)[Valid], 0) << std::hex << pointer;
		// Whatever is at the start of the memory is not his.
		mem.Put(0xac, HEALTH);
		mem.Put(0x2638, MISSION);
		mem.Put(8, 100.0f);
		mem.Put(0x10, 100.0f);
		EXPECT_EQ(mem.Read(GAME)[Valid], 0) << std::hex << pointer;
	}
}

TEST(TrueCrime, RefusesWrongValues)
{
	for (const float most : {0.0f, -5.0f, 1e9f})
	{
		GuestMemory mem = OnFoot();
		mem.Put(HEALTH + 8, most);
		EXPECT_EQ(mem.Read(GAME)[Valid], 0) << most;
	}
	GuestMemory mem = OnFoot();
	mem.Put<u32>(HEALTH + 0x10, 0x7fc00000);
	EXPECT_EQ(mem.Read(GAME)[Valid], 0);
	mem = OnFoot();
	for (const u32 place : {HIM + 0x60, HIM + 0x68, HIM + 0x50, HIM + 0x58})
	{
		mem = OnFoot();
		mem.Put<u32>(place, 0x7f800000);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[East], -1) << std::hex << place;
		EXPECT_EQ(f[Facing], 0);
	}
	mem = OnFoot();
	mem.Put<s32>(CAREER + 0x10, 0x7fffffff);
	mem.Put<s32>(CAREER + 0x28, -5);
	mem.Put<s32>(CAREER + 0x2c, 0x7fffffff);
	Frame wild = mem.Read(GAME);
	EXPECT_EQ(wild[Money], 99999999);
	EXPECT_EQ(wild[TrueCrimeGood], 0);
	EXPECT_EQ(wild[TrueCrimeBad], 999999);
	mem.Put<s32>(CAREER + 0x2c, -5);
	EXPECT_EQ(mem.Read(GAME)[TrueCrimeBad], 0);
	Write(mem, TASK, "TAKE THE \x01 TRAIN TO THE STATION AT THE CORNER OF BROADWAY AND THE OTHER STREET");
	EXPECT_EQ(TextOf(mem.Read(GAME), TRUE_CRIME_TASK, TRUE_CRIME_TASK_SIZE), "TAKE THE   TRAIN TO THE STATION AT THE CORNER OF BROADWAY AND");
	Write(mem, TASK, std::string(200, 'A'));
	EXPECT_EQ(TextOf(mem.Read(GAME), TRUE_CRIME_TASK, TRUE_CRIME_TASK_SIZE), std::string(64, 'A'));
}

// ---- The game's own display ----

TEST(TrueCrime, ItsGaugesLeaveTheScreen)
{
	for (const Placed& placed : PLACES)
	{
		GuestMemory mem = OnFoot(), expected = OnFoot();
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), placed.items, false));
		for (const Placed& other : PLACES)
			expected.Put(ObjectOf(other) + other.at, other.items & placed.items ? other.hidden : other.shown);
		EXPECT_TRUE(mem.Bytes() == expected.Bytes()) << std::hex << placed.entry;
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
		EXPECT_TRUE(mem.Bytes() == OnFoot().Bytes());
	}
	GuestMemory mem = OnFoot();
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), Bit(Item::Health), false)) << "without the money, which is in the same place";
	EXPECT_TRUE(mem.Bytes() == OnFoot().Bytes());
}

TEST(TrueCrime, ItsGaugesComeBackInAStateThatWasSavedWithoutThem)
{
	GuestMemory mem = OnFoot();
	const std::vector<u8> before = mem.Bytes();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ALL, false));
	EXPECT_TRUE(AfterLoading().Update(GAME, mem.Bytes(), 0, false));
	EXPECT_TRUE(mem.Bytes() == before);
}

TEST(TrueCrime, LeavesObjectsThatItDoesNotKnow)
{
	const auto stays = [](GuestMemory mem, u32 items, const char* what) {
		const std::vector<u8> before = mem.Bytes();
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), items, false)) << what;
		EXPECT_TRUE(mem.Bytes() == before) << what;
	};
	for (const Placed& placed : PLACES)
	{
		if (placed.items == Bit(Item::Map) && placed.number)
			continue; // the others of the map would still go
		GuestMemory mem = OnFoot();
		mem.Put(ObjectOf(placed) + placed.at, placed.shown + 1);
		if (placed.items != Bit(Item::Map))
			stays(mem, placed.items, "at another place");
		mem = OnFoot();
		mem.Put(ObjectOf(placed) + 0x14, MENUS + placed.entry + 4);
		if (placed.items != Bit(Item::Map))
			stays(mem, placed.items, "from another entry");
	}
	GuestMemory mem = OnFoot();
	mem.Put<u32>(ALL_OBJECTS + 0x50, 236);
	stays(mem, ALL, "another number of objects");
	mem = OnFoot();
	for (const Placed& placed : PLACES)
		mem.Put<u32>(TABLE + placed.number * 4, 0);
	stays(mem, ALL, "none of them is there");
}

TEST(TrueCrime, ItsGaugesComeBackWhereTheyAreNotFound)
{
	ExpectItemsComeBackWithout(GAME, OnFoot().Bytes(), SHOWN_AT, 0);
}

TEST(TrueCrime, StaysInsideOfTheMemoryWithWildPointers)
{
	std::mt19937 random(5);
	GuestMemory mem = Driving();
	PutWeapon(mem, 0x38, RIGHT, 2, 31, 9, 15);
	Stand(mem, SOMEBODY, 300, -2500);
	PutMarks(mem, {{1, 0, 0, SOMEBODY}, {1, 10, -100}});
	const std::vector<u8> before = mem.Bytes();
	for (const u32 pointer : {HIM_AT, WORLD_AT, SHOWN_AT, LIST_AT, LISTED, LISTED + 8, LISTED + 0x10, LISTED + 0x30, HIM + 0x18, HIM + 0x98, HIM + 0xa4,
			 HIM + 0xac, CAR + 0x18, ARMS + 0x38, ARMS + 0x3c, WORLD + 0x2638, MISSION + 0xc40, RIGHT + 0x340, CAREER + 0x30, SHOWN + 0x18, ALL_OBJECTS + 0x4c, TABLE, TABLE + 155 * 4})
	{
		u32 good;
		std::memcpy(&good, &mem.Bytes()[pointer], 4);
		for (const u32 value : {0xffffffffu, 0x01fffffcu, 0x01fff000u, 0x7ffffffcu, 0x80000000u, static_cast<u32>(random()) & 0x1fffffc})
		{
			mem.Put(pointer, value);
			(void)mem.Read(GAME);
			OwnDisplay display;
			display.Update(GAME, mem.Bytes(), ALL, false);
			display.Update(GAME, mem.Bytes(), 0, false);
		}
		mem.Put(pointer, good);
	}
	EXPECT_TRUE(mem.Bytes() == before);
}

// ---- The disc ----

namespace
{
	constexpr u32 SHELL = 555965, WEAPONS = 553681, CITY = 553720, CITY_MENU = 553866, STATIONS = 557833, FONTS = 2502, PROGRAM = 1534936, HOME = 1535013;
	const std::map<u32, u32> CHECKSUMS = {{SHELL, 0x88a13ae5}, {WEAPONS, 0x00c5509c}, {CITY, 0x1a9d446c}, {CITY_MENU, 0x8934921e},
		{STATIONS, 0x9e88ee0b}, {FONTS, 0x4a497cbc}, {PROGRAM, 0xb25a78a9}, {HOME, 0xe807e8f1}};
	using Files = std::map<u32, std::vector<u8>>;

	template <typename T>
	void PutAt(std::vector<u8>& to, size_t at, T value)
	{
		if (to.size() < at + sizeof(value))
			to.resize(at + sizeof(value));
		std::memcpy(&to[at], &value, sizeof(value));
	}

	u32 Exchanged(u32 index) { return (index & ~0x18u) | (index & 8) << 1 | (index & 16) >> 1; }

	/// The pictures of the display, with their size and the number of their colours.
	struct Icon
	{
		const char* name;
		u32 at;
		bool bytes; // or two pixels to a byte
		u16 width, height, colours;
	};
	constexpr Icon ICONS[] = {{"person", 0x1c680, true, 40, 81, 224}, {"health", 0x1d8a0, true, 32, 80, 192},
		{"arc", 0x1fb00, true, 24, 48, 96}, {"stamina", 0x20860, true, 16, 40, 64}, {"badge", 0x210a0, true, 40, 39, 96},
		{"progress", 0x219a0, true, 32, 31, 64}, {"rank1", 0x220c0, false, 24, 24, 16}, {"rank2", 0x22260, true, 24, 24, 64},
		{"rank3", 0x225e0, true, 24, 24, 64}, {"rank4", 0x22960, true, 24, 24, 64}, {"rank5", 0x22ce0, true, 24, 24, 64},
		{"ring", 0x232e0, true, 64, 66, 128}, {"complaint", 0x24760, true, 64, 64, 256}, {"car", 0x18c20, true, 40, 80, 96},
		{"bike", 0x19a60, true, 40, 80, 160}, {"cardamage", 0x1ac20, false, 32, 72, 16}, {"bikedamage", 0x1b8e0, false, 32, 72, 16},
		{"magazine", 0xeaa0, true, 24, 58, 128}, {"rounds", 0xf380, true, 16, 48, 64}};
	/// The marks of the map and the precincts, in another file.
	constexpr Icon MARKS[] = {{"mark0", 0xd20, true, 32, 32, 32}, {"mark1", 0x11e0, true, 32, 32, 32}, {"mark2", 0x16a0, false, 24, 20, 8},
		{"mark3", 0x17e0, false, 16, 16, 8}, {"mark6", 0x1b80, false, 16, 16, 8}, {"mark7", 0x1c60, false, 16, 16, 8},
		{"mark8", 0x1d40, true, 24, 24, 32}, {"mark10", 0x21a0, false, 8, 8, 8}, {"mark11", 0x2220, true, 24, 24, 32},
		{"mark12", 0x2520, true, 24, 24, 32}, {"mark13", 0x2820, true, 24, 24, 32}, {"mark14", 0x2b20, true, 24, 24, 32},
		{"mark16", 0x3120, true, 24, 24, 32}, {"mark17", 0x3420, false, 16, 16, 16}, {"mark18", 0x3520, false, 24, 20, 16}, {"mark19", 0x3680, false, 24, 20, 8},
		{"mark20", 0x37c0, false, 24, 20, 8}, {"mark21", 0x3900, false, 16, 16, 8}, {"mark22", 0x39e0, true, 24, 18, 32},
		{"mark26", 0x41a0, true, 24, 24, 32}, {"mark27", 0x44a0, false, 24, 24, 8}, {"precinct0", 0x11c60, true, 24, 32, 96},
		{"precinct1", 0x12200, false, 16, 28, 16}, {"precinct2", 0x12440, false, 16, 12, 16}, {"precinct3", 0x12600, false, 24, 11, 16},
		{"precinct4", 0x127e0, false, 24, 18, 16}, {"precinct5", 0x12a20, false, 32, 27, 16}, {"precinct6", 0x12d20, false, 32, 10, 16},
		{"precinct7", 0x12f20, false, 32, 22, 16}, {"precinct8", 0x131e0, false, 24, 24, 8}, {"precinct9", 0x13440, false, 24, 37, 16},
		{"precinct10", 0x13760, false, 16, 10, 8}, {"precinct11", 0x138e0, false, 16, 48, 8}, {"precinct12", 0x13ba0, false, 24, 32, 16},
		{"precinct13", 0x13e80, false, 16, 34, 16}, {"precinct14", 0x140e0, false, 16, 12, 16}, {"precinct15", 0x142a0, false, 16, 19, 16},
		{"precinct16", 0x144a0, false, 32, 31, 16}, {"precinct17", 0x147e0, false, 16, 29, 16}, {"precinct18", 0x14a20, false, 32, 31, 16},
		{"precinct19", 0x14d60, false, 24, 37, 16}};

	u32 ColourOf(u32 index) { return 0x80000000 | (index * 5 & 255) << 16 | index << 8 | (index ^ 0x5a); }
	/// The same as the panel has it.
	u32 Drawn(u32 index) { return 0xff000000 | (index ^ 0x5a) << 16 | index << 8 | (index * 5 & 255); }
	u32 PixelOf(int x, int y, u32 colours) { return (x * 7 + y * 3 + x * y) % colours; }

	void PutPicture(std::vector<u8>& file, size_t at, bool bytes, u16 width, u16 height, u16 colours)
	{
		PutAt<u16>(file, at, bytes ? 0x13 : 0x14);
		PutAt(file, at + 2, width);
		PutAt(file, at + 4, height);
		PutAt(file, at + 6, colours);
		for (u32 i = 0; i < colours; i++)
			PutAt(file, at + 0x30 + (bytes ? Exchanged(i) : i) * 4, ColourOf(i));
		const size_t pixels = at + 0x30 + colours * 4;
		PutAt<u8>(file, pixels + (width * height - 1) / (bytes ? 1 : 2), 0);
		for (int i = 0; i < width * height; i++)
		{
			const u32 index = PixelOf(i % width, i / width, colours);
			if (bytes)
				file[pixels + i] = index;
			else
				file[pixels + i / 2] = i & 1 ? (file[pixels + i / 2] & 15) | index << 4 : index;
		}
	}
	void ExpectPicture(const Picture& picture, int width, int height, u32 colours)
	{
		ASSERT_EQ(picture.width, width) << picture.name;
		ASSERT_EQ(picture.height, height) << picture.name;
		for (int i = 0; i < width * height; i++)
			ASSERT_EQ(picture.pixels[i], Drawn(PixelOf(i % width, i / width, colours))) << picture.name << " " << i;
	}

	std::vector<u8> ShellFile()
	{
		std::vector<u8> file(306876);
		for (const Icon& icon : ICONS)
			PutPicture(file, icon.at, icon.bytes, icon.width, icon.height, icon.colours);
		// The colours of the weapons.
		for (u32 i = 0; i < 256; i++)
			PutAt(file, 0xff50 + Exchanged(i) * 4, ColourOf(i));
		return file;
	}

	std::vector<u8> CityMenuFile()
	{
		std::vector<u8> file(105648);
		for (const Icon& icon : MARKS)
			PutPicture(file, icon.at, icon.bytes, icon.width, icon.height, icon.colours);
		return file;
	}

	/// The pixels of a picture as the game packs them. In GS memory there is for each page a list of 256 words with four pixels, and then the
	/// number of a word for each place of the page.
	std::vector<u8> Pack(int width, int height, const std::function<u8(int x, int y)>& pixel)
	{
		std::vector<u8> pixels(size_t(width) * height);
		for (int y = 0; y < height; y++)
		{
			for (int x = 0; x < width; x++)
				pixels[GSLocalMemory::PixelAddress8(x, y, 0, width / 64)] = pixel(x, y);
		}
		std::vector<u8> sent(pixels.size() / 8192 * 3072), packed(sent.size());
		for (size_t page = 0; page < pixels.size() / 8192; page++)
		{
			std::map<u32, u32> words;
			for (int y = 0; y < 32; y++)
			{
				for (int x = 0; x < 64; x++)
				{
					u32 four;
					std::memcpy(&four, &pixels[page * 8192 + GSLocalMemory::PixelAddress32(x, y, 0, 1) * 4], 4);
					const u32 number = words.try_emplace(four, static_cast<u32>(words.size())).first->second;
					EXPECT_LT(number, 256u) << "too many words for the list";
					sent[page * 3072 + 1024 + GSLocalMemory::PixelAddress8(x, y, 0, 2)] = number;
				}
			}
			for (const auto& [four, number] : words)
			{
				const u32 at = Exchanged(number);
				std::memcpy(&sent[page * 3072 + GSLocalMemory::PixelAddress32(at % 16, at / 16, 0, 1) * 4], &four, 4);
			}
		}
		for (size_t i = 0; i < sent.size() / 4; i++)
			std::memcpy(&packed[i * 4], &sent[GSLocalMemory::PixelAddress32(i % 64, i / 64, 0, 1) * 4], 4);
		return packed;
	}

	/// The map is 1536 rows high on the disc, in three parts.
	u8 CityPixel(int x, int y) { return x / 8 + y / 16 * 5; }
	std::vector<u8> CityFile()
	{
		std::vector<u8> file(298288);
		for (int part = 0; part < 3; part++)
		{
			const size_t at = 0x80 + part * 0x18440;
			for (u32 i = 0; i < 256; i++)
				PutAt(file, at + 0x30 + Exchanged(i) * 4, ColourOf(i));
			const std::vector<u8> packed = Pack(512, 512, [&](int x, int y) { return CityPixel(x, part * 512 + y); });
			std::ranges::copy(packed, file.begin() + at + 0x430);
		}
		return file;
	}

	/// The second row of a weapon is stored as it is, and the others as one number so many times and a transparent pixel.
	constexpr u32 CLEAR = 14, ARM_HEIGHT = 60;
	u32 ArmWidth(int cell) { return cell < 5 ? 64 : 48 + cell % 8 * 8; }
	u32 ArmPixel(int cell, u32 x, u32 y) { return y == 1 ? 20 + (cell + x) % 200 : x == ArmWidth(cell) - 1 ? CLEAR : 20 + (cell + y) % 200; }
	std::vector<u8> WeaponsFile()
	{
		std::vector<u8> file(79004);
		size_t at = 0x4000;
		const auto records = [&](u32 pictures, u32 names, int count, int first) {
			for (int i = 0; i < count; i++)
			{
				const int number = (i * 2 + 1) % count, cell = first + number; // not in order
				const u32 width = ArmWidth(cell);
				const u32 picture = 0x2000 + (first + i) * 0x34, name = names + i * 0x24;
				PutAt(file, pictures + i * 4, picture - pictures);
				PutAt<u32>(file, name + 0x10, number);
				PutAt(file, picture + 0x10, width);
				PutAt(file, picture + 0x20, ARM_HEIGHT);
				PutAt<u32>(file, picture + 0x30, at - picture - 0x24);
				for (u32 y = 0; y < ARM_HEIGHT; y++)
				{
					const u32 stored = y == 1 ? width : 1;
					if (y != 1)
					{
						file[at++] = 257 - (width - 1);
						file[at++] = ArmPixel(cell, 0, y);
					}
					file[at++] = stored - 1;
					for (u32 x = width - stored; x < width; x++)
						file[at++] = ArmPixel(cell, x, y);
				}
			}
		};
		records(0x18a0, 0x18b4, 5, 0);
		records(0x129c8, 0x12ac4, 63, 5);
		return file;
	}

	/// The places that are always on the map: metres to the east and to the south for each, and the kinds one after the other.
	std::vector<u8> ProgramFile()
	{
		std::vector<u8> file(2048);
		for (s16 i = 0; i < 56; i++)
		{
			PutAt<s16>(file, 0x2a0 + i * 4, i * 10 - 300);
			PutAt<s16>(file, 0x2a0 + i * 4 + 2, i * -50);
		}
		return file;
	}

	// ---- The letters ----

	/// A letter is a block that is as wide as its number says, and its cell has more letters around it.
	constexpr int LETTERS = 95, FONT_WIDTH = 128, PAGES = 8;
	struct Glyph
	{
		int left, top, width;
	};
	Glyph GlyphOf(int letter) { return {letter % 4 * 32, letter / 4 % 16 * 32, 8 + letter % 24}; }
	/// 0 is transparent, 1 white, 2 the dark edge and 3 white that is half transparent.
	u8 FontPixel(int x, int y) { return x % 32 < 8 + (x / 32 + y / 32 * 4) % 24 ? (y % 32 < 24 ? 1 + (x / 4 + y) % 3 : 0) : 0; }

	std::vector<u8> FontFile()
	{
		std::vector<u8> file(64064);
		for (const u32 start : {0u, 0x7720u})
		{
			for (int i = 0; i < LETTERS; i++)
			{
				const Glyph glyph = GlyphOf(i);
				PutAt<u16>(file, start + 0x2c + i * 8, glyph.left);
				PutAt<u16>(file, start + 0x2e + i * 8, glyph.top);
				PutAt<u8>(file, start + 0x30 + i * 8, glyph.width);
			}
			const u32 colours[] = {0, 0x80ffffff, 0x80000000, 0x40ffffff};
			for (u32 i = 0; i < std::size(colours); i++)
				PutAt(file, start + 0x720 + i * 4, colours[i]);

			std::ranges::copy(Pack(FONT_WIDTH, PAGES * 64, FontPixel), file.begin() + start + 0x720 + 1024);
		}
		return file;
	}

	/// Two stations with their place somewhere behind their name, and something else that is no place.
	std::vector<u8> StationsFile()
	{
		std::vector<u8> file(8048);
		PutAt<u32>(file, 0x80, 0xa756fdeb);
		PutAt<u32>(file, 0x84, 0x30004);
		PutAt<u32>(file, 0x88, 0x34);
		PutAt(file, 0xb0, std::array<float, 3>{298, -2, -2690});
		PutAt<u32>(file, 0x100, 0xa756fdeb);
		PutAt<u32>(file, 0x104, 0x30003);
		PutAt<u32>(file, 0x200, 0xa756fdeb);
		PutAt<u32>(file, 0x204, 0x30004);
		PutAt<u32>(file, 0x208, static_cast<u32>(-0x20));
		PutAt(file, 0x1dc, std::array<float, 3>{-100, 5, 1000});
		return file;
	}

	std::vector<u8> HomeFile()
	{
		std::vector<u8> file(2048);
		PutAt<s16>(file, 0x368, -88);
		PutAt<s16>(file, 0x36a, -755);
		return file;
	}

	const Files& GameFiles()
	{
		static const Files files = {{SHELL, ShellFile()}, {WEAPONS, WeaponsFile()}, {CITY, CityFile()}, {CITY_MENU, CityMenuFile()},
			{STATIONS, StationsFile()}, {FONTS, FontFile()}, {PROGRAM, ProgramFile()}, {HOME, HomeFile()}};
		return files;
	}

	bool PublishAll(const Files& files, Collector& out, bool right = true)
	{
		Disc disc;
		for (const auto& [sector, bytes] : files)
		{
			disc.Add(sector, 0) = bytes;
			if (right)
				ForceChecksum(disc.At(sector), CHECKSUMS.at(sector));
		}
		return PublishDisc(GAME, disc.Reader(), out.Sink(), 0);
	}

	const Picture& Named(const Collector& out, const std::string& name)
	{
		static const Picture none{};
		const auto found = std::ranges::find(out.pictures, name, &Picture::name);
		EXPECT_NE(found, out.pictures.end()) << name;
		return found == out.pictures.end() ? none : *found;
	}

	u32 NumberAt(const Picture& numbers, size_t index)
	{
		return index * 2 + 1 < numbers.pixels.size() ? numbers.pixels[index * 2] << 16 | (numbers.pixels[index * 2 + 1] & 0xffff) : 0;
	}
} // namespace

TEST(TrueCrime, HasThePicturesOfTheGame)
{
	Collector out;
	ASSERT_TRUE(PublishAll(GameFiles(), out));
	for (const Icon& icon : ICONS)
		ExpectPicture(Named(out, icon.name), icon.width, icon.height, icon.colours);
	for (const Icon& icon : MARKS)
		ExpectPicture(Named(out, icon.name), icon.width, icon.height, icon.colours);
	EXPECT_EQ(out.pictures.size(), std::size(ICONS) + std::size(MARKS) + 5);

	// An alpha above 128 is opaque too.
	Files files = GameFiles();
	PutAt<u32>(files[SHELL], ICONS[0].at + 0x30, 0xff102030);
	Collector other;
	ASSERT_TRUE(PublishAll(files, other));
	EXPECT_NE(std::ranges::find(Named(other, ICONS[0].name).pixels, 0xff302010), Named(other, ICONS[0].name).pixels.end());
}

TEST(TrueCrime, PutsTheCityTogether)
{
	Collector out;
	ASSERT_TRUE(PublishAll(GameFiles(), out));
	const Picture& city = Named(out, "city");
	ASSERT_EQ(city.width, 436);
	ASSERT_EQ(city.height, 1475);
	for (int y = 0; y < 1475; y++)
	{
		for (int x = 0; x < 436; x++)
			ASSERT_EQ(city.pixels[y * 436 + x], Drawn(CityPixel(x, y))) << x << "," << y;
	}
}

TEST(TrueCrime, HasACellForEachWeapon)
{
	Collector out;
	ASSERT_TRUE(PublishAll(GameFiles(), out));
	const Picture& arms = Named(out, "arms");
	ASSERT_EQ(arms.width, 8 * 104);
	ASSERT_EQ(arms.height, 9 * 60);
	for (int cell = 0; cell < 72; cell++)
	{
		const u32 width = ArmWidth(cell), left = (104 - width) / 2;
		for (u32 y = 0; y < 60; y++)
		{
			for (u32 x = 0; x < 104; x++)
			{
				const bool inside = cell < 68 && x >= left && x < left + width && ArmPixel(cell, x - left, y) != CLEAR;
				ASSERT_EQ(arms.pixels[(cell / 8 * 60 + y) * arms.width + cell % 8 * 104 + x], inside ? Drawn(ArmPixel(cell, x - left, y)) : 0u)
					<< cell << ": " << x << "," << y;
			}
		}
	}
}

TEST(TrueCrime, StopsAtTheEndOfAWeaponsPicture)
{
	// The first record has cell 1. Its last run is one pixel, and now it says 40.
	Files files = GameFiles();
	const size_t last = 0x4000 + 59 * 4 + 1 + ArmWidth(1) - 2;
	ASSERT_EQ(files[WEAPONS][last], 0);
	files[WEAPONS][last] = 39;
	Collector before, after;
	ASSERT_TRUE(PublishAll(GameFiles(), before));
	ASSERT_TRUE(PublishAll(files, after));
	EXPECT_TRUE(Named(before, "arms").pixels == Named(after, "arms").pixels);
}

TEST(TrueCrime, TakesEachPictureFromItsPlace)
{
	Files files = GameFiles();
	u32 mark = 0;
	for (const Icon& icon : ICONS)
		PutAt<u32>(files[SHELL], icon.at + 0x30, 0x80000000 | ++mark);
	for (const Icon& icon : MARKS)
		PutAt<u32>(files[CITY_MENU], icon.at + 0x30, 0x80000000 | ++mark);
	Collector out;
	ASSERT_TRUE(PublishAll(files, out));
	mark = 0;
	const auto expect = [&](const Icon& icon) {
		const Picture& picture = Named(out, icon.name);
		EXPECT_NE(std::ranges::find(picture.pixels, 0xff000000 | ++mark << 16), picture.pixels.end()) << icon.name;
	};
	std::ranges::for_each(ICONS, expect);
	std::ranges::for_each(MARKS, expect);
}

TEST(TrueCrime, HasThePlacesThatAreAlwaysThere)
{
	Collector out;
	ASSERT_TRUE(PublishAll(GameFiles(), out));
	const Picture& places = Named(out, "places");
	ASSERT_EQ(places.width, 4);
	ASSERT_EQ(places.height, 2 + 55 + 1);
	const auto expect = [&](int row, float x, float z, u32 icon) {
		ExpectAt(NumberAt(places, row * 2), x, z);
		EXPECT_EQ(NumberAt(places, row * 2 + 1), icon) << row;
	};
	expect(0, 298, -2690, 10);
	expect(1, -100, 1000, 10);
	// The kinds in the order of the file, and in that of the picture.
	struct Kind
	{
		int first, count, icon;
	};
	int row = 2;
	for (const Kind& kind : {Kind{32, 7, 11}, {50, 6, 13}, {20, 12, 14}, {40, 10, 16}, {0, 20, 8}})
	{
		for (int i = 0; i < kind.count; i++, row++)
			expect(row, (kind.first + i) * 10 - 300, (kind.first + i) * -50, kind.icon);
	}
	expect(row, -88, -755, 1);
}

TEST(TrueCrime, HasACellForEachLetter)
{
	Collector out;
	ASSERT_TRUE(PublishAll(GameFiles(), out));
	for (const char* name : {"bold", "plain"})
	{
		const Picture& letters = Named(out, name);
		ASSERT_EQ(letters.width, 19 * 32);
		ASSERT_EQ(letters.height, 5 * 32);
		for (int letter = 0; letter < LETTERS; letter++)
		{
			const Glyph glyph = GlyphOf(letter);
			for (int y = 0; y < 32; y++)
			{
				for (int x = 0; x < 32; x++)
				{
					const u8 pixel = letter && x < glyph.width ? FontPixel(glyph.left + x, glyph.top + y) : 0;
					const u32 alpha = letters.pixels[(letter / 19 * 32 + y) * letters.width + letter % 19 * 32 + x] >> 24;
					ASSERT_EQ(alpha, pixel == 1 ? 255u : pixel == 3 ? 127u : 0u) << name << " " << letter << ": " << x << "," << y;
				}
			}
		}
	}
}

TEST(TrueCrime, TakesNothingFromAnotherDisc)
{
	Collector out;
	EXPECT_FALSE(PublishAll(GameFiles(), out, false));
	EXPECT_TRUE(out.pictures.empty());
	for (const u32 sector : {SHELL, WEAPONS, CITY, CITY_MENU, STATIONS, FONTS, PROGRAM, HOME})
	{
		Files files = GameFiles();
		files.erase(sector);
		EXPECT_FALSE(PublishAll(files, out)) << sector;
	}
	for (size_t limit = 1; limit < std::size(ICONS) + std::size(MARKS) + 5; limit++)
	{
		Collector few{{}, limit};
		EXPECT_FALSE(PublishAll(GameFiles(), few)) << limit;
		EXPECT_EQ(few.pictures.size(), limit) << "it goes on after it was told to stop";
	}
}

TEST(TrueCrime, StaysInsideOfDamagedFiles)
{
	const auto changed = [](u32 file, size_t at, u32 value) {
		Files files = GameFiles();
		PutAt(files[file], at, value);
		Collector out;
		return PublishAll(files, out);
	};
	EXPECT_FALSE(changed(SHELL, 0x1c680, 0x00280015)) << "another kind of picture";
	EXPECT_FALSE(changed(SHELL, 0x1c684, 0x01010050)) << "more colours than there can be";
	EXPECT_FALSE(changed(CITY_MENU, 0xd20, 0x00200015)) << "in the other file too";
	EXPECT_FALSE(changed(WEAPONS, 0x12ac4 + 0x10, 63)) << "a number that is too high";
	EXPECT_FALSE(changed(FONTS, 0x2c + 8, 120)) << "a letter behind the edge";
	EXPECT_FALSE(changed(FONTS, 0x2c + 8, 481 << 16)) << "and one below the last row";
	EXPECT_TRUE(changed(FONTS, 0x2c + 8 + 4, 32));
	EXPECT_FALSE(changed(FONTS, 0x2c + 8 + 4, 33)) << "one that is wider than its cell";
	for (const u32 wrong : {0, 105})
		EXPECT_FALSE(changed(WEAPONS, 0x2000 + 0x10, wrong)) << "a width of " << wrong;
	for (const u32 wrong : {0, 61})
		EXPECT_FALSE(changed(WEAPONS, 0x2000 + 0x20, wrong)) << "a height of " << wrong;
	EXPECT_FALSE(changed(WEAPONS, 0x18a0, 79004 - 0x10 - 2 - 0x18a0)) << "a size that goes on behind the end of the file";
	std::mt19937 random(7);
	std::vector<std::pair<u32, size_t>> places;
	for (size_t at = 0; at < 0x40; at += 4)
	{
		places.insert(places.end(), {{CITY_MENU, 0xd20 + at}, {SHELL, 0xeaa0 + at}, {STATIONS, 0x80 + at}, {WEAPONS, 0x18a0 + at}, {WEAPONS, 0x129c8 + at}, {WEAPONS, 0x2000 + at},
										{WEAPONS, 0x12ac4 + at}, {WEAPONS, 0x4000 + at}, {FONTS, 0x2c + at}, {FONTS, 0xb20 + at}});
	}
	for (const auto& [file, place] : places)
	{
		// One value for each, since all of it takes a while.
		const u32 values[] = {0xffffffffu, 0x7ffffff0u, static_cast<u32>(random())};
		changed(file, place, values[place / 4 % 3]);
	}
}

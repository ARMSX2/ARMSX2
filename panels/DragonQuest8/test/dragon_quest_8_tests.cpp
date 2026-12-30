// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Dragon Quest VIII's panel.

#include "panels/DragonQuest8/Layout.h"
#include "GamePanels/GuestMemory.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::DragonQuest8;

	// ---- A game made up here ----

	constexpr u32 DOING = 0x3d2860, AREA_READY = 0x3d2888, INNER_AREA = 0x3d2970, TURNS = 0x461940, MONSTER_TEAM = 0x461948;
	constexpr u32 SAVED = 0x408e40, PARTY = SAVED + 2544, BAG = PARTY + 672, STORY = SAVED + 1152, DUNGEON_BITS = SAVED + 704;
	constexpr u32 NAMES = 0x00a7c000, TEXTS = 0x00b00000, AREAS = 0x008fa000, TOWNS = 0x0093a000, DUNGEONS = 0x0093b000, OWNERS = 0x0093c000;
	constexpr u32 ITEMS = 0x00416800, ITEM_COUNT = 0x004167c0, STEPS = 0x41e8c0;
	constexpr u32 HERO = 0x00b3c1e0, FIELD_PLACE = 0x40eb10, HOUR = 0x3f8570;
	constexpr u32 PARTS = 0x00a0b690;

	constexpr u32 Record(u32 who) { return PARTY + 64 + who * 104; }
	constexpr u32 Fighter(u32 i) { return 0x420690 + i * 1424; }

	void PutText(GuestMemory& mem, u32 address, std::string_view text)
	{
		std::memcpy(&mem.Bytes()[address], text.data(), text.size());
		mem.Bytes()[address + text.size()] = 0;
	}

	/// Each name has room for 40 characters, at an address that is not even.
	void PutName(GuestMemory& mem, u32 index, std::string_view one, std::string_view several)
	{
		const u32 at = TEXTS + index * 82 + 1;
		PutText(mem, at, one);
		PutText(mem, at + 41, several);
		mem.Put(NAMES + index * 20, at);
		mem.Put(NAMES + index * 20 + 4, at + 41);
	}

	void PutMember(GuestMemory& mem, u32 who, s32 health, s32 most_health, s32 magic, s32 most_magic, s16 level, s32 experience)
	{
		mem.Put(Record(who), most_health);
		mem.Put(Record(who) + 4, health);
		mem.Put(Record(who) + 8, most_magic);
		mem.Put(Record(who) + 12, magic);
		mem.Put<s16>(Record(who) + 16, level - 1);
		mem.Put(Record(who) + 24, experience);
		for (u32 slot = 0; slot < 5; slot++)
			mem.Put<s16>(PARTY + 2592 + who * 10 + slot * 2, -1);
	}

	enum Area : s32
	{
		VILLAGE = 1,
		INN,
		CAVE,
		PLAINS,
		NOTE,
		BAZAAR,
		STAGE,
	};

	void PutArea(GuestMemory& mem, s32 area, std::string_view file, std::string_view name, u8 kind)
	{
		const u32 at = TEXTS + 0x30000 + area * 100;
		PutText(mem, at, file);
		PutText(mem, at + 9, name);
		mem.Put(AREAS + area * 36, at);
		mem.Put(AREAS + area * 36 + 4, at + 9);
		mem.Put(AREAS + area * 36 + 23, kind);
	}

	void PutPlace(GuestMemory& mem, u32 address, float x, float height, float z)
	{
		mem.Put(address, x);
		mem.Put(address + 4, height);
		mem.Put(address + 8, z);
	}

	/// The hero and Angelo are in a village by day, he in front, and look north-east.
	GuestMemory Walking()
	{
		GuestMemory mem;
		mem.Put<u32>(DOING, 1);
		mem.Put<u8>(AREA_READY, 1);
		mem.Put<s32>(INNER_AREA, -1);
		PutText(mem, PARTY, "bmo");
		mem.Put<s32>(PARTY + 16, 1234);
		mem.Put<s32>(PARTY + 2660, 5000);
		mem.Put<u16>(PARTY + 20, 0b1001);
		for (const auto& [i, who] : {std::pair{0, 3}, {1, 1}, {2, 0}, {3, 2}})
			mem.Put<s16>(PARTY + 24 + i * 2, who);
		PutMember(mem, 0, 20, 60, 5, 10, 7, 800);
		PutMember(mem, 1, 30, 30, 0, 0, 1, 3);
		PutMember(mem, 2, 41, 41, 22, 22, 9, 1406);
		PutMember(mem, 3, 72, 72, 38, 40, 12, 4062);
		mem.Put<s32>(0x41d1a0 + 6 * 4, 1100);
		mem.Put<s32>(0x41d1a0 + 3 * 400 + 11 * 4, 5890);

		mem.Put(0x3d383c, NAMES);
		mem.Put<u16>(0x3d3840, 1886);
		mem.Put<s16>(0x461156, 396);
		mem.Put<s16>(0x461152, 785);
		mem.Put<s16>(0x461158, 1500);
		mem.Put<s16>(0x46115a, 1650);
		for (const auto& [who, name] : {std::pair{1, "Yangus"}, {2, "Jessica"}, {3, "Angelo"}})
			PutName(mem, 396 + who, name, name);

		mem.Put(0x3d2928, AREAS);
		mem.Put<u16>(0x3d2924, 10);
		PutArea(mem, VILLAGE, "m01", "Village", 1);
		PutArea(mem, INN, "m01i02", "Village: Inn", 1);
		PutArea(mem, CAVE, "d02i01", "Cave <endash> Depths", 5);
		PutArea(mem, PLAINS, "f01", "Plains", 7);
		PutArea(mem, NOTE, "f02", "(not finished)", 7);
		PutArea(mem, BAZAAR, "c03", "Bazaar", 2);
		PutArea(mem, STAGE, "b01", "", 9);
		mem.Put(0x3d2d40, TOWNS);
		mem.Put(0x3d2d44, DUNGEONS);
		mem.Put(0x3d2d48, OWNERS);
		for (const auto& [i, value] : {std::pair{0, 3}, {1, +VILLAGE}, {2, +INN}, {3, +BAZAAR}})
			mem.Put<s16>(TOWNS + i * 2, value);
		mem.Put<s16>(DUNGEONS, 1);
		mem.Put<s16>(DUNGEONS + 2, CAVE);
		// The last pair counts too, unlike in the lists above.
		mem.Put<s16>(OWNERS, 1);
		mem.Put<s16>(OWNERS + 4, 3);
		mem.Put<s16>(OWNERS + 6, 9);
		mem.Put<s16>(OWNERS + 8, 37);
		mem.Put<s16>(OWNERS + 10, CAVE);

		mem.Put<s32>(0x3d296c, VILLAGE);
		mem.Put<u32>(0x3f1a70 + 1360, 192);
		mem.Put<u32>(0x3f1a70 + 17584, 2);
		mem.Put(0x3f1a70 + 1364 + 2 * 64 + 56, HERO);
		PutPlace(mem, HERO + 384, -695.0f, 0.25f, 914.0f);
		mem.Put(HERO + 404, 0.75f * std::numbers::pi_v<float>);
		mem.Put(HOUR, 7.5f);
		return mem;
	}

	void PutFighter(GuestMemory& mem, u32 i, s32 kind, s16 number, s16 group, s32 health, s16 tension = 0)
	{
		mem.Put(Fighter(i), kind);
		mem.Put(Fighter(i) + 12, number);
		mem.Put(Fighter(i) + 16, group);
		mem.Put(Fighter(i) + 104, health);
		mem.Put(Fighter(i) + 166, tension);
	}

	/// Outside the village: a slime and two of another kind, with the pictures' and the party's windows of the game.
	GuestMemory Fighting()
	{
		GuestMemory mem = Walking();
		mem.Put<u32>(DOING, 5);
		mem.Put<s32>(0x3d296c, PLAINS);
		PutPlace(mem, HERO + 384, 30.0f, 0.0f, -70.0f);
		PutPlace(mem, FIELD_PLACE, 29697.5f, 602.5f, -26666.0f);
		PutFighter(mem, 0, 1000, 0, 0, 20, 3);
		PutFighter(mem, 1, 1003, 3, 0, 72);
		PutFighter(mem, 2, 101, 128, 3, 7);
		PutFighter(mem, 3, 145, 129, 2, 10);
		PutFighter(mem, 4, 145, 130, 2, 3);
		PutName(mem, 785 + 1 + 1, "she<->slime", "she<->slimes");
		PutName(mem, 785 + 1 + 45, "statue of <hero>", "statues of <hero>");

		mem.Put(0x44ee04, PARTS);
		mem.Put<u32>(PARTS, 5001);
		mem.Put(PARTS + 40, 0x00160000);
		mem.Put(PARTS + 144, PARTS + 148);
		mem.Put<u32>(PARTS + 148, 5002);
		mem.Put<u32>(PARTS + 152, 5001);
		return mem;
	}

	// ---- What the frame says ----

	std::string Text(const Frame& f, u32 at, u32 values)
	{
		const std::string all(reinterpret_cast<const char*>(&f[Points + at]), values * 4);
		return all.substr(0, all.find('\0'));
	}

	struct MemberSeen
	{
		std::string name;
		s32 health, most_health, magic, most_magic, next, level, tension;
		u32 ailments;
	};

	MemberSeen Member(const Frame& f, u32 i)
	{
		const s32* v = &f[Points + i * MEMBER_SIZE];
		return {Text(f, i * MEMBER_SIZE, 3), v[3] >> 16, v[3] & 0xffff, v[4] >> 16, v[4] & 0xffff, v[5], v[6] & 0xff, v[6] >> 8 & 0xff, u32(v[6]) >> 16};
	}

	std::string Enemy(const Frame& f, u32 i)
	{
		return Text(f, FOES_AT + i * FOE_SIZE, 6) + " x" + std::to_string(f[Points + FOES_AT + i * FOE_SIZE + 6]);
	}

	std::string PlaceName(const Frame& f) { return Text(f, FOES_AT, PLACE_NAME / 4); }

	s32 SceneAt(GuestMemory mem, s32 area)
	{
		mem.Put(0x3d296c, area);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		return f[Scene];
	}

	// Letters are numbered from 1. Then there are two digits, a mark, and two digits more or 15.
	constexpr s32 File(char letter, s32 first, s32 second, s32 mark = 0, s32 third = 15, s32 fourth = 15)
	{
		return (letter - 'a' + 1) << 18 | first << 14 | second << 10 | mark << 8 | third << 4 | fourth;
	}
	constexpr s32 TOWN = 1 << 24, DUNGEON = 2 << 24, WORLD = 3 << 24;
} // namespace

TEST(DragonQuest8, TheWorldsMapChangesOnlyWellPastTheBorder)
{
	// The corner between b and c, 5 and 6 is at (22000, -26000), and the one before it at (6000, -26000).
	GuestMemory mem = Walking();
	mem.Put<s32>(0x3d296c, PLAINS);
	mem.Put<s16>(PARTY + 480 + 48 + 11 * 4, 343);
	const auto at = [&mem](float x, float z, s32 last) {
		PutPlace(mem, HERO + 384, x, 0, z);
		const Frame f = Sample(GAME, mem.Bytes(), false, last);
		EXPECT_EQ(f[Valid], 1);
		return f[Scene];
	};
	constexpr s32 west = WORLD | 1 << 4 | 4, east = WORLD | 1 << 4 | 5, north = WORLD | 5, south = WORLD | 2 << 4 | 5;
	constexpr float border = 14000, across = -18000;
	EXPECT_EQ(at(border - 1, -26000, 0), west);
	EXPECT_EQ(at(border + 1, -26000, 0), east);
	EXPECT_EQ(at(border + 400, -26000, west), west);
	EXPECT_EQ(at(border + 600, -26000, west), east);
	EXPECT_EQ(at(border - 400, -26000, east), east);
	EXPECT_EQ(at(border - 600, -26000, east), west);
	EXPECT_EQ(at(22000, across + 400, east), east);
	EXPECT_EQ(at(22000, across + 600, east), south);
	EXPECT_EQ(at(22000, -34000 + 400, north), north);
	EXPECT_EQ(at(22000, -34000 + 600, north), east);

	// It is the last one only when it is a part of the world, and one to the side does not hold the other direction.
	EXPECT_EQ(at(border + 400, -26000, 0), east);
	EXPECT_EQ(at(border + 400, -26000, TOWN | 1 << 4 | 4), east);
	EXPECT_EQ(at(border + 400, across + 600, west), WORLD | 2 << 4 | 4);
	EXPECT_EQ(at(-58000, -42000, WORLD | 15 << 4 | 15), WORLD);
	mem.Put<s32>(0x3d296c, INN);
	EXPECT_EQ(at(border + 400, -26000, west), at(border + 400, -26000, 0)) << "a town is not beside the world";
}

TEST(DragonQuest8, ReadsThePartyWhereItWalks)
{
	const GuestMemory good = Walking();
	const Frame f = good.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Money], 1234);
	EXPECT_EQ(f[Bank], 5000);
	EXPECT_EQ(f[Foes], -1);
	EXPECT_EQ(f[Night], 0);
	EXPECT_EQ(f[Scene], TOWN | File('m', 0, 1));
	EXPECT_EQ(f[Room], File('m', 0, 1));
	EXPECT_EQ(f[East], -6950);
	EXPECT_EQ(f[North], -9140);
	EXPECT_EQ(f[Height], 3);
	EXPECT_EQ(f[Facing], 45);
	EXPECT_EQ(PlaceName(f), "Village");

	ASSERT_EQ(f[Members], 2);
	const MemberSeen first = Member(f, 0), second = Member(f, 1);
	EXPECT_EQ(first.name, "Angelo");
	EXPECT_EQ(first.health, 72);
	EXPECT_EQ(first.magic, 38);
	EXPECT_EQ(first.most_magic, 40);
	EXPECT_EQ(first.level, 12);
	EXPECT_EQ(first.next, 1828);
	EXPECT_EQ(second.name, "Bmo");
	EXPECT_EQ(second.health, 20);
	EXPECT_EQ(second.most_health, 60);
	EXPECT_EQ(second.magic, 5);
	EXPECT_EQ(second.most_magic, 10);
	EXPECT_EQ(second.level, 7);
	EXPECT_EQ(second.next, 300);
	EXPECT_EQ(second.tension, 0);
	EXPECT_EQ(second.ailments, 0u);

	ExpectRejected<u32>(good, GAME, DOING, 0, "the title");
	ExpectRejected<u32>(good, GAME, DOING, 2, "a menu, or the game's map");
	ExpectRejected<u8>(good, GAME, AREA_READY, 0, "the black screen before the next area");
	ExpectRejected<u16>(good, GAME, PARTY + 20, 0, "nobody");
	ExpectRejected<s32>(good, GAME, Record(0), 0, "never any health");
	ExpectRejected<s32>(good, GAME, Record(0), 1000, "more than the game allows");
	ExpectRejected<s32>(good, GAME, Record(0) + 4, -1, "less than none");
	ExpectRejected<s32>(good, GAME, Record(0) + 12, 1000, "magic beyond the limit");
	ExpectRejected<s16>(good, GAME, Record(0) + 16, 99, "level 100");
	ExpectRejected<s16>(good, GAME, Record(0) + 16, -1, "level 0");
	ExpectRejected<s32>(good, GAME, PARTY + 16, -5, "debts");
	ExpectRejected<s32>(good, GAME, PARTY + 2660, 100000000, "too rich");
}

TEST(DragonQuest8, ThePartyShowsWithoutWhatIsMissing)
{
	const GuestMemory good = Walking();
	const auto with = [&](auto address, auto value) {
		GuestMemory mem = good;
		mem.Put<u32>(4, TEXTS + 0x30000 + VILLAGE * 100 + 9); // where the name would be without an area
		mem.Put(address, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1) << std::hex << address;
		EXPECT_EQ(Member(f, 0).health, 72) << std::hex << address;
		return f;
	};
	EXPECT_EQ(with(PARTY + 26, s16{3})[Members], 2) << "nobody shows twice";
	EXPECT_EQ(Member(with(PARTY, u8{0}), 1).name, "");
	EXPECT_EQ(Member(with(0x3d383c, 0x02000000u), 0).name, "") << "names outside the memory";
	EXPECT_EQ(Member(with(0x3d3840, u16{399}), 0).name, "") << "no name for Angelo";

	for (const auto& [address, value] : {std::pair{0x3d2928u, 3u}, {0x3d296cu, 10u}})
	{
		const Frame f = with(address, value);
		EXPECT_EQ(f[Scene], 0) << "no such area";
		EXPECT_EQ(PlaceName(f), "");
	}
	const u32 nowhere = std::bit_cast<u32>(NOT_A_NUMBER);
	for (const auto& [address, value] : {std::pair{0x3f1a70u + 1360, 2u}, {0x3f1a70u + 1364 + 2 * 64 + 56, 0x7ffffffcu},
			 {HERO + 384, nowhere}, {HERO + 404, nowhere}})
	{
		const Frame f = with(address, value);
		EXPECT_EQ(f[Scene], 0) << std::hex << address;
		EXPECT_EQ(PlaceName(f), "Village");
	}
	EXPECT_EQ(with(HOUR, NOT_A_NUMBER)[Night], 0);
}

TEST(DragonQuest8, AnyNameOfTheHeroWillDo)
{
	GuestMemory mem = Walking();
	PutText(mem, PARTY, "Ren\xe9");
	EXPECT_EQ(Member(mem.Read(GAME), 1).name, "Hero");
}

TEST(DragonQuest8, NobodyHasMoreThanHeCanHave)
{
	GuestMemory mem = Walking();
	mem.Put<s32>(Record(0) + 4, 70);
	mem.Put<s32>(Record(0) + 12, 11);
	EXPECT_EQ(Member(mem.Read(GAME), 1).health, 60);
	EXPECT_EQ(Member(mem.Read(GAME), 1).magic, 10);
}

TEST(DragonQuest8, NightIsFromSixToSix)
{
	GuestMemory mem = Walking();
	for (const auto& [hour, night] : {std::pair{0.0f, 1}, {5.9f, 1}, {6.0f, 0}, {17.9f, 0}, {18.0f, 1}, {24.0f, 1}})
	{
		mem.Put(HOUR, hour);
		EXPECT_EQ(mem.Read(GAME)[Night], night) << hour;
	}
}

TEST(DragonQuest8, TheLastLevelHasNoNext)
{
	GuestMemory mem = Walking();
	mem.Put<s16>(Record(0) + 16, 98);
	mem.Put<s32>(0x41d1a0 + 98 * 4, 900);
	EXPECT_EQ(Member(mem.Read(GAME), 1).next, 0);
	EXPECT_EQ(Member(mem.Read(GAME), 1).level, 99);
}

TEST(DragonQuest8, SomeoneElseInTheStoryHasHisOwnParty)
{
	constexpr u32 other = 0x00c00000;
	GuestMemory mem = Walking();
	std::vector<u8>& bytes = mem.Bytes();
	std::copy_n(bytes.begin() + SAVED, 0x7000, bytes.begin() + other);
	mem.Put<s32>(other + 2544 + 16, 77);
	mem.Put(0x3d2820, other);
	EXPECT_EQ(mem.Read(GAME)[Money], 1234);
	mem.Put<s8>(0x3d281c, 1);
	EXPECT_EQ(mem.Read(GAME)[Money], 77);
	mem.Put<u32>(0x3d2820, 0);
	EXPECT_EQ(mem.Read(GAME)[Money], 1234);
}

TEST(DragonQuest8, WhatTheyWearAndHaveLearnedRaisesTheMost)
{
	enum : s16
	{
		KNIFE = 30,
		STAFF = 88,
		BRACER = 232,
		RING = 248,
		HALVING = 249,
	};
	GuestMemory mem = Walking();
	mem.Put(0x3d2f50, ITEM_COUNT);
	mem.Put(0x3d2f54, ITEMS);
	mem.Put<u32>(ITEM_COUNT, 5);
	const auto item = [&mem](u32 i, s16 number, u8 kind, u8 health, u8 magic) {
		mem.Put(ITEMS + i * 48, number);
		mem.Put(ITEMS + i * 48 + 14, kind);
		mem.Put(ITEMS + i * 48 + 20, health);
		mem.Put(ITEMS + i * 48 + 21, magic);
	};
	item(0, KNIFE, 11, 0, 0);
	item(1, STAFF, 13, 0, 0);
	item(2, BRACER, 0, 30, 0);
	item(3, RING, 0, 0, 30);
	item(4, HALVING, 0, 0, 0);
	// Angelo's second skill is the staff. Its steps are at 28 and 80 points, and there is one of another kind and one of Jessica's.
	mem.Put<u8>(0x39b0c0 + 3 * 5 + 1, 13);
	mem.Put<u32>(0x41e8b0, 4);
	const auto step = [&mem](u32 i, u8 skill, u8 who, u8 points, u8 kind, u8 amount) {
		const u8 values[8] = {skill, who, 0, points, 0, 0, kind, amount};
		std::copy_n(values, 8, mem.Bytes().begin() + STEPS + i * 8);
	};
	step(0, 13, 3, 28, 4, 20);
	step(1, 13, 3, 80, 4, 50);
	step(2, 13, 3, 5, 1, 90);
	step(3, 13, 2, 5, 4, 100);
	const auto wear = [&mem](u32 slot, s16 carried, s16 number) {
		mem.Put(PARTY + 480 + 3 * 48 + carried * 4, number);
		mem.Put(PARTY + 2592 + 3 * 10 + slot * 2, carried);
	};
	const auto most = [&mem] {
		const MemberSeen m = Member(mem.Read(GAME), 0);
		return std::pair{m.most_health, m.most_magic};
	};
	EXPECT_EQ(most(), std::pair(72, 40));

	wear(4, 11, BRACER);
	EXPECT_EQ(most(), std::pair(102, 40));
	wear(4, 2, RING);
	EXPECT_EQ(most(), std::pair(72, 70));

	wear(0, 0, STAFF);
	mem.Put<s16>(Record(3) + 58 + 2, 27);
	EXPECT_EQ(most(), std::pair(72, 70));
	mem.Put<s16>(Record(3) + 58 + 2, 28);
	EXPECT_EQ(most(), std::pair(72, 90));
	mem.Put<s16>(Record(3) + 58 + 2, 100);
	EXPECT_EQ(most(), std::pair(72, 120)) << "the best step counts, not their sum";
	wear(1, 1, KNIFE);
	EXPECT_EQ(most(), std::pair(72, 120)) << "his other things are not weapons";
	wear(0, 0, KNIFE);
	EXPECT_EQ(most(), std::pair(72, 70)) << "only with the weapon in his hand";

	wear(0, 0, STAFF);
	wear(4, 2, HALVING);
	EXPECT_EQ(most(), std::pair(72, 45));
	EXPECT_EQ(Member(mem.Read(GAME), 0).magic, 38);
	mem.Put<s32>(Record(3) + 8, 20);
	EXPECT_EQ(Member(mem.Read(GAME), 0).magic, 35) << "what he has is never more than that";

	mem.Put<s32>(Record(3), 990);
	wear(4, 11, BRACER);
	EXPECT_EQ(most().first, 999);
	wear(4, 12, BRACER);
	EXPECT_EQ(most().first, 990) << "he carries twelve things at most";
}

TEST(DragonQuest8, SaysWhatIsWrongWithThem)
{
	GuestMemory mem = Walking();
	const auto bit = [](Ailment a) { return 1u << static_cast<u32>(a); };
	const auto ailments = [&mem](u32 states, u32 who = 3) {
		mem.Put(Record(who) + 32, states);
		return Member(mem.Read(GAME), who == 3 ? 0 : 1).ailments;
	};
	EXPECT_EQ(ailments(0x8), bit(Ailment::Paralysed));
	EXPECT_EQ(ailments(0x10), bit(Ailment::Asleep));
	EXPECT_EQ(ailments(0x40000), bit(Ailment::Confused));
	EXPECT_EQ(ailments(0x200000), bit(Ailment::Envenomated));
	EXPECT_EQ(ailments(0x400000), bit(Ailment::Poisoned));
	for (const u32 one : {0x40, 0x80, 0x100})
		EXPECT_EQ(ailments(one), bit(Ailment::Dazzled));
	EXPECT_EQ(ailments(0x8000), bit(Ailment::Fizzled));
	EXPECT_EQ(ailments(0x1000), 0u) << "tension is not one";
	EXPECT_EQ(ailments(0x2000000), 0u) << "only the hero says so";
	EXPECT_EQ(ailments(0x2000000, 0), bit(Ailment::Cursed));
	EXPECT_EQ(ailments(0x400010, 0), bit(Ailment::Poisoned) | bit(Ailment::Asleep));
	mem.Put<s32>(Record(0) + 4, 0);
	EXPECT_EQ(Member(mem.Read(GAME), 1).ailments, 0u) << "the dead have nothing else";
}

TEST(DragonQuest8, ListsTheEnemiesOfAFightWithoutTheirHealth)
{
	const GuestMemory good = Fighting();
	const Frame f = good.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(Member(f, 0).tension, 0);
	EXPECT_EQ(Member(f, 1).tension, 3);
	ASSERT_EQ(f[Foes], 2);
	EXPECT_EQ(Enemy(f, 0), "Statues of Bmo x2");
	EXPECT_EQ(Enemy(f, 1), "She-slime x1");

	// Their health changes nothing until there is none.
	GuestMemory mem = good;
	mem.Put<s32>(Fighter(3) + 104, 1);
	mem.Put<s32>(Fighter(3) + 100, 9999);
	EXPECT_EQ(mem.Read(GAME), f);
	mem.Put<s32>(Fighter(3) + 104, 0);
	EXPECT_EQ(Enemy(mem.Read(GAME), 0), "Statue of Bmo x1");
	mem.Put<u8>(Fighter(4) + 1377, 1);
	EXPECT_EQ(mem.Read(GAME)[Foes], 1) << "it has run away";
	EXPECT_EQ(Enemy(mem.Read(GAME), 0), "She-slime x1");
	mem.Put<s32>(Fighter(2), 700);
	EXPECT_EQ(mem.Read(GAME)[Foes], 0) << "no such monster";

	// Places in the list that are not in use, and monsters on the party's side.
	mem = good;
	PutFighter(mem, 0, -1, 0, 0, 0, 4);
	PutFighter(mem, 9, 1000, 0, 0, 20, 2);
	PutFighter(mem, 10, 145, 160, 1, 50);
	EXPECT_EQ(Member(mem.Read(GAME), 1).tension, 2);
	EXPECT_EQ(mem.Read(GAME)[Foes], 2);

	mem = good;
	for (u32 i = 0; i < 6; i++)
		PutFighter(mem, 10 + i, 101, 140 + i, 4 + i, 5);
	EXPECT_EQ(mem.Read(GAME)[Foes], 4) << "as many as there is room for";

	ExpectRejected<u8>(good, GAME, MONSTER_TEAM, 1, "his monsters fight, not the party");
}

TEST(DragonQuest8, AFightShowsFromTheFirstTurnToTheLast)
{
	GuestMemory mem = Fighting();
	for (const u32 over : {0, 1, 2, 10000})
	{
		mem.Put(TURNS, over);
		EXPECT_EQ(mem.Read(GAME)[Members], 2) << over;
		EXPECT_EQ(mem.Read(GAME)[Foes], 2) << over;
	}
}

TEST(DragonQuest8, AFightKeepsTheMapOfThePlace)
{
	GuestMemory mem = Fighting();
	EXPECT_EQ(mem.Read(GAME)[Scene], 0);
	mem.Put<s16>(BAG + 8, 343);
	mem.Put<s16>(BAG + 10, 1);
	const s32 scene = mem.Read(GAME)[Scene];
	EXPECT_EQ(scene, WORLD | 1 << 4 | 5);
	mem.Put<s16>(BAG + 10, 0);
	EXPECT_EQ(mem.Read(GAME)[Scene], 0) << "a place in the bag that is empty now";
	mem.Put<s16>(BAG + 10, 1);
	mem.Put<u32>(DOING, 1);
	PutPlace(mem, HERO + 384, 29697.5f, 602.5f, -26666.0f);
	EXPECT_EQ(mem.Read(GAME)[Scene], scene);

	// The stage of a fight is loaded like an area within the area.
	mem.Put<s32>(INNER_AREA, STAGE);
	EXPECT_EQ(mem.Read(GAME)[Scene], 0);
	mem.Put<u32>(DOING, 5);
	EXPECT_EQ(mem.Read(GAME)[Scene], scene);
}

TEST(DragonQuest8, AnAreaCanLieWithinAnother)
{
	GuestMemory mem = Walking();
	mem.Put<s32>(INNER_AREA, INN);
	const Frame inside = mem.Read(GAME);
	EXPECT_EQ(PlaceName(inside), "Village: Inn");
	EXPECT_EQ(inside[Room], File('m', 0, 1, 1, 0, 2));
	EXPECT_EQ(inside[Scene], TOWN | File('m', 0, 1));
	mem.Put<s32>(INNER_AREA, -1);
	EXPECT_EQ(PlaceName(mem.Read(GAME)), "Village");
}

TEST(DragonQuest8, ShowsAMapOnlyWhereTheGameWould)
{
	const GuestMemory good = Walking();
	EXPECT_EQ(SceneAt(good, INN), TOWN | File('m', 0, 1));

	// A dungeon's map has to be found.
	EXPECT_EQ(SceneAt(good, CAVE), 0);
	GuestMemory mem = good;
	mem.Put<u32>(DUNGEON_BITS + 4, ~(1u << 5));
	EXPECT_EQ(SceneAt(mem, CAVE), 0);
	mem.Put<u32>(DUNGEON_BITS + 4, 1u << 5);
	EXPECT_EQ(SceneAt(mem, CAVE), DUNGEON | File('d', 0, 2, 1, 0, 1));
	mem.Put<u32>(DUNGEON_BITS + 4, 0);
	mem.Put<s16>(OWNERS + 8, -1);
	EXPECT_EQ(SceneAt(mem, CAVE), DUNGEON | File('d', 0, 2, 1, 0, 1)) << "one that needs no finding";
	PutText(mem, TEXTS + 0x30000 + CAVE * 100, "x05");
	EXPECT_EQ(SceneAt(mem, CAVE), 0) << "one where the ground decides";
	mem.Put<s16>(OWNERS, 0);
	EXPECT_EQ(SceneAt(mem, CAVE), 0) << "not in the list";

	// The world's map is a thing to carry.
	EXPECT_EQ(SceneAt(good, PLAINS), 0);
	mem = good;
	PutPlace(mem, HERO + 384, 30023.0f, 602.6f, -26345.1f);
	mem.Put<s16>(PARTY + 480 + 48 + 11 * 4, 343);
	EXPECT_EQ(SceneAt(mem, PLAINS), WORLD | 1 << 4 | 6);
	PutPlace(mem, HERO + 384, 70000.0f, 0.0f, 0.0f);
	EXPECT_EQ(SceneAt(mem, PLAINS), 0) << "off its edge";
	PutPlace(mem, HERO + 384, 0.0f, 0.0f, 0.0f);
	EXPECT_NE(SceneAt(mem, PLAINS), 0);
	EXPECT_EQ(SceneAt(mem, STAGE), 0) << "a place that is not in the world";
	mem.Put<u8>(0x45c010, 1);
	EXPECT_EQ(SceneAt(mem, PLAINS), 0) << "at sea";
	mem.Put<u8>(0x45c010, 0);
	mem.Put<s16>(0x45c288, 1);
	EXPECT_EQ(SceneAt(mem, PLAINS), 0) << "in the air";
}

TEST(DragonQuest8, PicksThePictureOfATownAsTheStoryGoes)
{
	GuestMemory mem = Walking();
	EXPECT_EQ(SceneAt(mem, BAZAAR), TOWN | File('c', 0, 3));
	mem.Put<u16>(STORY + 20, 10);
	EXPECT_EQ(SceneAt(mem, BAZAAR), TOWN | File('c', 0, 3, 2, 2));
	mem.Put<u16>(STORY + 22, 4);
	EXPECT_EQ(SceneAt(mem, BAZAAR), TOWN | File('c', 0, 3, 2, 3));
	mem.Put<u16>(STORY + 32, 8);
	EXPECT_EQ(SceneAt(mem, BAZAAR), TOWN | File('c', 0, 3));

	const u32 file = TEXTS + 0x30000 + BAZAAR * 100;
	PutText(mem, file, "x01i04");
	EXPECT_EQ(SceneAt(mem, BAZAAR), TOWN | File('x', 0, 1));
	mem.Put<u16>(STORY + 32, 7);
	EXPECT_EQ(SceneAt(mem, BAZAAR), TOWN | File('x', 0, 1, 2, 2));
	PutText(mem, file, "m09i08");
	EXPECT_EQ(SceneAt(mem, BAZAAR), TOWN | File('m', 0, 9, 1, 0, 8));
	PutText(mem, file, "m09i07");
	EXPECT_EQ(SceneAt(mem, BAZAAR), TOWN | File('m', 0, 9));
	for (const char* none : {"m11", "m1", "M01", "town", ""})
	{
		PutText(mem, file, none);
		EXPECT_EQ(SceneAt(mem, BAZAAR), 0) << none;
	}
	for (const char* unknown : {"m01x02", "m01i", "m01i0x", "m01i023"})
	{
		PutText(mem, file, unknown);
		mem.Put<s32>(0x3d296c, BAZAAR);
		EXPECT_EQ(mem.Read(GAME)[Room], 0) << unknown;
	}
}

TEST(DragonQuest8, LeavesOutTheNotesOfTheDevelopers)
{
	GuestMemory mem = Walking();
	mem.Put<s32>(0x3d296c, CAVE);
	EXPECT_EQ(PlaceName(mem.Read(GAME)), "Cave - Depths");
	mem.Put<s32>(0x3d296c, NOTE);
	EXPECT_EQ(PlaceName(mem.Read(GAME)), "");
	const u32 text = TEXTS + 0x30000 + NOTE * 100 + 9;
	PutText(mem, text, "Ruins (V2): Depths (Inside)");
	EXPECT_EQ(PlaceName(mem.Read(GAME)), "Ruins: Depths");
	PutText(mem, text, "Ruins (without an end");
	EXPECT_EQ(PlaceName(mem.Read(GAME)), "Ruins");
	PutText(mem, text, std::string(79, 'x'));
	EXPECT_EQ(PlaceName(mem.Read(GAME)), std::string(PLACE_NAME, 'x'));
}

TEST(DragonQuest8, TheGamesWindowGoesInAFightOnly)
{
	GuestMemory good = Fighting();
	ExpectTheReaderDoesNotNotice(GAME, good.Bytes());

	const u32 party = Bit(Item::Party);
	std::vector<u8> memory = good.Bytes();
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, memory, Bit(Item::Map), false));
	ASSERT_TRUE(display.Update(GAME, memory, party, false));
	std::vector<u8> expected = good.Bytes();
	constexpr float below = 1000;
	std::memcpy(&expected[PARTS + 36], &below, sizeof(below));
	EXPECT_EQ(memory, expected);

	// The fight is over while the panel still has its page up.
	std::memcpy(&memory[DOING], "\1\0\0\0", 4);
	EXPECT_TRUE(display.Update(GAME, memory, party, false));
	EXPECT_TRUE(std::all_of(&memory[PARTS + 36], &memory[PARTS + 40], [](u8 byte) { return byte == 0; }));
	EXPECT_FALSE(display.Update(GAME, memory, party, false));

	for (const u32 word : {PARTS, PARTS + 36, PARTS + 148, PARTS + 152})
	{
		memory = good.Bytes();
		memory[word] ^= 2;
		EXPECT_FALSE(OwnDisplay().Update(GAME, memory, party, false)) << "another part of the display";
	}
	memory = good.Bytes();
	std::memcpy(&memory[0x44ee04], "\0\0\0\x7f", 4);
	EXPECT_FALSE(OwnDisplay().Update(GAME, memory, party, false));
}

TEST(DragonQuest8, TheGamesWindowComesBackWithoutItsList)
{
	ExpectItemsComeBackWithout(GAME, Fighting().Bytes(), 0x44ee04, 0);
}

// ---- The maps on the disc ----

namespace
{
	constexpr u32 LIST = 2162, LIST_SIZE = 188732, LIST_CRC = 0x3bf447d7, ARCHIVE = 1135132;

	using Bytes = std::vector<u8>;

	template <typename T>
	void Put(Bytes& bytes, size_t at, T value)
	{
		if (bytes.size() < at + sizeof(value))
			bytes.resize(at + sizeof(value));
		std::memcpy(&bytes[at], &value, sizeof(value));
	}

	void PutChars(Bytes& bytes, size_t at, std::string_view text)
	{
		bytes.resize(std::max(bytes.size(), at + text.size()));
		std::copy(text.begin(), text.end(), bytes.begin() + at);
	}

	/// The archive's list with these files and many others in between.
	void PutList(Disc& disc, const std::vector<std::pair<std::string, Bytes>>& files)
	{
		Bytes list, codes, entries;
		std::vector<std::string> pieces(200, "zz");
		pieces[0] = "";
		pieces[1] = "\\";
		pieces[2] = "menu";
		pieces[199] = ".pak";
		u32 sector = 100, count = 0;
		size_t next = 122; // some of the pieces below 128 and some above, which take a byte more
		const auto entry = [&](size_t name, u32 at, u32 size) {
			Put<u64>(entries, 8 * count++, (name & 0xffff) | u64(at << 2 | 3) << 16 | u64((size + 15) / 16) << 40);
		};
		entry(0, 5, 16);
		codes = {0xff, 0x7f, 0}; // a piece that does not exist
		for (const auto& [name, bytes] : files)
		{
			// Others with long names, so that the names are more than 64 KiB apart.
			for (int i = 0; i < 3 && codes.size() < 0x14000; i++)
			{
				entry(codes.size(), 5, 16);
				codes.insert(codes.end(), 15000, 7);
				codes.push_back(0);
			}
			entry(codes.size(), sector, static_cast<u32>(bytes.size()));
			for (std::string_view rest = name; !rest.empty();)
			{
				size_t best = 0;
				for (size_t i = 1; i < pieces.size(); i++)
					best = rest.starts_with(pieces[i]) && pieces[i].size() > pieces[best].size() ? i : best;
				if (best == 0)
				{
					// The next letters make a piece of their own.
					pieces[best = next++] = rest.substr(0, 3);
				}
				if (best >= 0x80)
					codes.push_back(static_cast<u8>(0x80 | (best & 0x7f)));
				codes.push_back(static_cast<u8>(best >= 0x80 ? best >> 7 : best));
				rest.remove_prefix(pieces[best].size());
			}
			codes.push_back(0);
			disc.Add(ARCHIVE + sector, (bytes.size() + 15) / 16 * 16 + 2048);
			std::copy(bytes.begin(), bytes.end(), disc.At(ARCHIVE + sector).begin());
			sector += static_cast<u32>(bytes.size()) / 2048 + 2;
		}
		size_t at = 52;
		for (const std::string& piece : pieces)
		{
			PutChars(list, at, piece);
			at += piece.size() + 1;
		}
		list.resize(at);
		Put<u32>(list, 4, 52);
		Put<u32>(list, 20, static_cast<u32>(list.size()));
		list.insert(list.end(), codes.begin(), codes.end());
		Put<u32>(list, 36, count);
		Put<u32>(list, 40, static_cast<u32>(list.size()));
		list.insert(list.end(), entries.begin(), entries.end());
		ASSERT_LT(list.size(), LIST_SIZE - 4);
		Bytes& sectors = disc.Add(LIST, LIST_SIZE);
		std::copy(list.begin(), list.end(), sectors.begin());
		ForceChecksum(sectors, LIST_CRC);
	}

	/// A set of pictures, all alike but for the size. The paper of the dungeons' maps has 16 colours, and the others 256.
	Bytes Pictures(const std::vector<std::tuple<std::string, int, int>>& pictures)
	{
		static GSLocalMemory memory;
		Bytes set;
		PutChars(set, 0, "IM3");
		Put<u32>(set, 8, static_cast<u32>(pictures.size()));
		set.resize(16 + pictures.size() * 64);
		size_t entry = 16;
		for (const auto& [name, width, height] : pictures)
		{
			const size_t at = set.size();
			PutChars(set, entry, name);
			Put<u32>(set, entry + 36, static_cast<u32>(at));
			entry += 64;
			const bool paper = name == "nabibase";
			const Bytes pixels = paper ? LinearPixels(width, height, 4) : UploadPixels(memory, width, height, 8);
			const Bytes palette = LinearPalette(paper ? 4 : 8);
			PutChars(set, at, "TIM2");
			Put<u32>(set, at + 20, static_cast<u32>(palette.size()));
			Put<u32>(set, at + 24, static_cast<u32>(pixels.size()));
			Put<u16>(set, at + 28, 48);
			Put<u8>(set, at + 35, paper ? 4 : 5);
			Put<u16>(set, at + 36, width);
			Put<u16>(set, at + 38, height);
			set.resize(at + 64);
			set.insert(set.end(), pixels.begin(), pixels.end());
			set.insert(set.end(), palette.begin(), palette.end());
		}
		return set;
	}

	Bytes Package(const std::vector<std::pair<std::string, Bytes>>& files)
	{
		Bytes package;
		for (const auto& [name, bytes] : files)
		{
			const size_t at = package.size(), step = 80 + (bytes.size() + 15) / 16 * 16;
			package.resize(at + step);
			PutChars(package, at, name);
			Put<u32>(package, at + 64, 80);
			Put<u32>(package, at + 68, static_cast<u32>(bytes.size()));
			Put<u32>(package, at + 72, static_cast<u32>(step));
			std::copy(bytes.begin(), bytes.end(), package.begin() + at + 80);
		}
		package.resize(package.size() + 80);
		return package;
	}

	Bytes Description(std::string_view text) { return Bytes(text.begin(), text.end()); }

	/// The numbers of a picture that stands for some.
	std::vector<std::vector<float>> Numbers(const Picture& picture)
	{
		std::vector<std::vector<float>> rows(picture.height, std::vector<float>(picture.width / 2));
		for (int y = 0; y < picture.height; y++)
		{
			for (int x = 0; x < picture.width; x++)
				EXPECT_EQ(picture.pixels[y * picture.width + x] >> 16, 0xff00u) << "a pixel that is not opaque would change";
			for (int x = 0; x < picture.width / 2; x++)
			{
				const u32* half = &picture.pixels[y * picture.width + x * 2];
				const u32 bits = half[0] << 16 | (half[1] & 0xffff);
				std::memcpy(&rows[y][x], &bits, 4);
			}
		}
		return rows;
	}

	/// Where a place in the game is on a floor's picture, as the page works it out.
	std::pair<float, float> On(const std::vector<float>& floor, float x, float y, float z)
	{
		const auto along = [&](int i) { return floor[i] * (x - floor[1]) + floor[i + 1] * (y - floor[2]) + floor[i + 2] * (z - floor[3]); };
		const float there = along(10) + floor[13];
		return {floor[14] + along(4) / there, floor[15] + along(7) / there};
	}

	const std::string TOWN_FILE = "menu\\navi_frm\\m01_navi.pak";
	constexpr std::string_view TOWN_TEXT = "//CAMPROJ 10;\r\nCAMPROJ 90.0,1;\r\nCAMPOS 0.0, 10.0 ,10.0;\nCAMREF 0,0,0; /* MARK \"inn\",0,0;\n*/"
										   "MAP \"m01i02\",730.0,120.0,-580.0,\t-90.0;//\x8f\xa7\nMARK \"church\",100,200;\nMARK \"nothing\",1,1;";

	Disc TownDisc(std::string_view text = TOWN_TEXT, int width = 512)
	{
		Disc disc;
		PutList(disc, {{"map\\d01\\d01.nav", Bytes(100)},
						  {TOWN_FILE, Package({{"m01_navi.img", Pictures({{"m01_navi0", width, 448}})},
											  {"towninfo.cfg", Description(text)}, {"navisys.img", Pictures({{"marks", 128, 128}})}})}});
		return disc;
	}
} // namespace

TEST(DragonQuest8, ReadsTheMapOfATownFromTheDisc)
{
	Disc disc = TownDisc();
	Collector out;
	ASSERT_TRUE(PublishDisc(GAME, disc.Reader(), out.Sink(), TOWN | File('m', 0, 1)));
	ASSERT_EQ(out.pictures.size(), 3u);

	const Picture& map = out.pictures[0];
	EXPECT_EQ(map.name, "floor0");
	EXPECT_EQ(map.width, 512);
	EXPECT_EQ(map.height, 448);
	EXPECT_EQ(map.pixels[199 * 512 + 100], ArgbColour(IndexAt(100, 199, 8)));
	// The church's icon is at 32, 96 in its picture. This one is half transparent.
	const u32 below = ArgbColour(IndexAt(101, 203, 8)), above = ArgbColour(IndexAt(33, 99, 8)), alpha = above >> 24;
	EXPECT_EQ(map.pixels[203 * 512 + 101] & 255, ((above & 255) * alpha + (below & 255) * (255 - alpha)) / 255);
	EXPECT_EQ(map.pixels[203 * 512 + 132], ArgbColour(IndexAt(132, 203, 8)));

	EXPECT_EQ(out.pictures[1].name, "houses");
	EXPECT_EQ(Numbers(out.pictures[1]), (std::vector<std::vector<float>>{{float(File('m', 0, 1, 1, 0, 2)), 730, 120, -580}}));
	EXPECT_EQ(out.pictures[2].name, "floors");
	const auto floors = Numbers(out.pictures[2]);
	ASSERT_EQ(floors.size(), 1u);
	EXPECT_EQ(floors[0][0], float(File('m', 0, 1)));
	// The camera looks at the middle from 200 units above and to the south, 90 degrees high before the game widens that.
	const auto near = [&](float x, float y, float z, float across, float down) {
		const auto [px, py] = On(floors[0], x, y, z);
		EXPECT_NEAR(px, across, 0.05f);
		EXPECT_NEAR(py, down, 0.05f);
	};
	near(0, 0, 0, 256, 224);
	near(100, 0, 0, 256 + 100 * 179.20f / 282.843f, 224);
	near(0, 0, 100, 256, 224 + 70.711f * 209.067f / 212.132f);
	near(0, 100, 0, 256, 224 - 70.711f * 209.067f / 212.132f);

	Collector none;
	EXPECT_TRUE(PublishDisc(GAME, disc.Reader(), none.Sink())) << "a place without a map";
	EXPECT_TRUE(none.pictures.empty());
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), none.Sink(), TOWN | File('m', 0, 2))) << "no such file";
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), none.Sink(), 9 << 24 | 1)) << "no such kind";
	Collector full;
	full.limit = 1;
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), full.Sink(), TOWN | File('m', 0, 1))) << "nobody wants it any more";
	EXPECT_EQ(full.pictures.size(), 1u);
}

TEST(DragonQuest8, ABrokenDiscGivesNoMap)
{
	const s32 scene = TOWN | File('m', 0, 1);
	const auto refuses = [](Disc disc, const char* what) {
		Collector out;
		EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), out.Sink(), scene)) << what;
		EXPECT_TRUE(out.pictures.empty()) << what;
	};
	Disc changed = TownDisc();
	changed.At(LIST)[1000] ^= 1;
	refuses(changed, "another list of files");
	refuses(TownDisc("CAMPOS 0,1,1; CAMREF 0,0,0;"), "no angle");
	refuses(TownDisc("CAMPROJ 40; CAMPOS 0,1,0; CAMREF 0,0,0;"), "straight down");
	refuses(TownDisc("/*"), "no description");
	const auto after = [](std::string text) { return TownDisc(text.append(TOWN_TEXT)); };
	Collector town;
	EXPECT_TRUE(PublishDisc(GAME, after(std::string(200, ';')).Reader(), town.Sink(), scene));
	EXPECT_TRUE(PublishDisc(GAME, after("MARK " + std::string(15, ',') + ";").Reader(), town.Sink(), scene));
	refuses(after(std::string(256, ';')), "more statements than any map has");
	refuses(after("MARK " + std::string(16, ',') + ";"), "more values than any statement has");
	refuses(TownDisc(TOWN_TEXT, 256), "another size");
	Bytes cut = Package({{"m01_navi.img", Pictures({{"m01_navi0", 512, 448}})}});
	cut.resize(cut.size() - 80 - 512);
	Disc shorter;
	PutList(shorter, {{TOWN_FILE, cut}});
	refuses(shorter, "a file without its end");

	// A byte that is wrong must not lead out of the file. The headers get more of them than the pixels.
	const Disc good = TownDisc();
	Disc bad = good;
	u32 file = 0; // the sector of the town's file
	for (u32 sector = ARCHIVE; sector < ARCHIVE + 400 && !file; sector++)
	{
		std::array<u8, 16> start;
		if (bad.Reader()(sector, start) && !std::memcmp(start.data(), "m01_navi.img", 12))
			file = sector;
	}
	ASSERT_NE(file, 0u);
	Bytes& bytes = bad.At(file);
	constexpr std::string_view head = "TIM2";
	const auto picture = std::ranges::search(bytes, head).begin();
	ASSERT_NE(picture, bytes.end());
	picture[35] = 3;
	refuses(bad, "a picture without a table of colours");
	picture[35] = 5;
	const size_t text = bytes.size() - 0x5200;
	for (size_t at = 0; at < bytes.size(); at += at < 0x100 ? 2 : at > text && at < text + 0x800 ? 11 : 6007)
	{
		const u8 before = bytes[at];
		bytes[at] = 0xff;
		Collector out;
		PublishDisc(GAME, bad.Reader(), out.Sink(), scene);
		bytes[at] = before;
	}
}

TEST(DragonQuest8, ReadsTheFloorsOfADungeonFromTheDisc)
{
	Disc disc;
	const auto put = [&disc](std::string_view text) {
		PutList(disc, {{"map\\d02\\d02i01.nav", Package({{"naviinfo.cfg", Description(text)}, {"navisys_dng.img", Pictures({{"dng_sys", 128, 128}, {"nabibase", 512, 512}})},
														{"d02i01.img", Pictures({{"title", 128, 64}, {"line0", 512, 448}, {"line1", 512, 448}})}})}});
	};
	const s32 scene = DUNGEON | File('d', 0, 2, 1, 0, 1);
	put("DMAP \"line0\",0.5,0.25,-100,20;\nBORDER -500.0,-60,-500.0,  \t600.0,70.0,600.0;\nDMAP \"line1\",1,2,0,0;\nBORDER 0,70,0,1,2,3;\n"
		"MARK \"line1\",\"u_kai\",241,352;");
	Collector out;
	ASSERT_TRUE(PublishDisc(GAME, disc.Reader(), out.Sink(), scene));
	ASSERT_EQ(out.pictures.size(), 3u);
	EXPECT_EQ(out.pictures[0].name, "floor0");
	ASSERT_EQ(out.pictures[0].pixels.size(), 512u * 448);
	// What is drawn darkens the paper.
	const auto darkened = [](int x, int y) {
		const u32 taken = ArgbColour(IndexAt(x, y, 8)), paper = ArgbColour(IndexAt(x, y, 4));
		u32 left = paper & 0xff000000;
		for (const int shift : {0, 8, 16})
			left |= u32(std::max(0, int(paper >> shift & 255) - int((taken >> shift & 255) * (taken >> 24) / 255))) << shift;
		return left;
	};
	for (const auto& [x, y] : {std::pair{0, 0}, {511, 447}, {77, 300}, {300, 77}})
		EXPECT_EQ(out.pictures[0].pixels[y * 512 + x], darkened(x, y)) << x << "," << y;
	EXPECT_EQ(out.pictures[1].name, "floor1");
	EXPECT_NE(out.pictures[1].pixels, out.pictures[0].pixels) << "the stairs";
	EXPECT_EQ(out.pictures[2].name, "floors");
	const auto floors = Numbers(out.pictures[2]);
	ASSERT_EQ(floors.size(), 2u);
	EXPECT_EQ(floors[0][0], 0) << "in any room";
	EXPECT_EQ(std::vector(floors[0].begin() + 16, floors[0].end()), (std::vector<float>{-500, -60, -500, 600, 70, 600}));
	EXPECT_EQ(On(floors[0], 100, 5, -60), (std::pair<float, float>{256 + 200 * 0.5f, 224 - 80 * 0.25f}));
	EXPECT_EQ(On(floors[1], 10, 5, 10), (std::pair<float, float>{266, 244}));

	// A quarter of a turn, and a floor that is alone counts everywhere.
	put("DMAP \"line0\",0.5,0.25,0,0; BORDER 0,0,0,1,1,1; ROT 90.0;");
	Collector turned;
	ASSERT_TRUE(PublishDisc(GAME, disc.Reader(), turned.Sink(), scene));
	const auto one = Numbers(turned.pictures.back());
	ASSERT_EQ(one.size(), 1u);
	EXPECT_LT(one[0][16], -1e6f);
	EXPECT_GT(one[0][21], 1e6f);
	EXPECT_NEAR(On(one[0], 100, 0, 0).second, 224 + 50, 0.01f);
	EXPECT_NEAR(On(one[0], 0, 0, 100).first, 256 - 25, 0.01f);

	for (const char* text : {"", "DMAP \"line7\",1,1,0,0;"})
	{
		put(text);
		Collector none;
		EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), none.Sink(), scene)) << text;
	}
}

TEST(DragonQuest8, ReadsTheFourSquaresOfTheWorldAroundHim)
{
	Disc disc;
	const Bytes square = Pictures({{"", 512, 448}});
	PutList(disc, {{"menu\\wmap\\a04.img", square}, {"menu\\wmap\\a05.img", square}, {"menu\\wmap\\b04.img", square}, {"menu\\wmap\\sea0.img", square},
					  {"menu\\wmap\\a00.img", square}});
	Collector out;
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), out.Sink(), WORLD | 1 << 4 | 5)) << "b05 is missing";
	ASSERT_EQ(out.pictures.size(), 3u);
	for (int i = 0; i < 3; i++)
	{
		EXPECT_EQ(out.pictures[i].name, "map");
		EXPECT_EQ(out.pictures[i].tile, i);
	}
	Collector corner;
	EXPECT_TRUE(PublishDisc(GAME, disc.Reader(), corner.Sink(), WORLD)) << "three of the four are sea";
	EXPECT_EQ(corner.pictures.size(), 4u);
}

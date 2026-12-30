// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Xenosaga Episode I's panel: its reader outside and in a fight, what it takes off the game's screen, and the pictures and names from the disc.

#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"
#include "GamePanels/XenosagaFrame.h"

#include <array>
#include <bit>
#include <map>
#include <random>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::Xenosaga;
	using Xeno = XenosagaFrame;
	constexpr s32 FOES_AT = Xeno::PEOPLE_AT + Xeno::PEOPLE;
	constexpr s32 STATES_AT = FOES_AT + Xeno::FOES;
	constexpr s32 WEAPONS_AT = STATES_AT + Xeno::STATES;

	// ---- The game ----

	constexpr u32 MODE = 0x33868c, FRONT = 0x4a1858, FRIENDS = 0x4a1850, AWAY = 0x4a184e, FLAGS = 0x491824, TABLES = 0x426f40;
	constexpr u32 PersonAt(u32 who) { return 0x4227c0 + who * 0x180; }
	constexpr u32 GrowthAt(u32 who) { return 0x425a18 + who * 0xa8; }

	/// What everyone has, different for each.
	void PutValues(GuestMemory& mem, u32 at, u32 who)
	{
		mem.Put<s16>(at, 1000 + who);
		mem.Put<s16>(at + 2, 90 + who);
		mem.Put<u8>(at + 0x14, 20 + who);
		mem.Put<s16>(at + 0x34, 500 + who);
		mem.Put<s16>(at + 0x36, 40 + who);
		mem.Put<u16>(at + 0x38, who);
		for (u32 i = 0; i < 6; i++)
		{
			mem.Put<s16>(at + 0x76 + i * 2, (who - 1) * 6 + 1 + i);
			mem.Put<s16>(at + 0x82 + i * 2, i < 2 ? 0 : 45 + who + i);
		}
	}

	/// Three who fight and two more who are with them, in the second place of the list.
	GuestMemory Walking()
	{
		GuestMemory mem;
		mem.Put<u16>(MODE, 2);
		mem.Put<s16>(0x3386d0, 803);
		mem.Put<s32>(0x4dbb68, 12345);
		for (u32 who = 1; who <= 12; who++)
		{
			PutValues(mem, PersonAt(who), who);
			mem.Put<s32>(GrowthAt(who), 100000 + who);
			mem.Put<s32>(GrowthAt(who) + 4, 700 + who);
			for (u32 i = 0; i < 3; i++)
				mem.Put<s32>(GrowthAt(who) + 0xc + i * 4, (i + 1) * 100 + who);
		}
		for (u32 i = 0; i < 3; i++)
		{
			mem.Put<u16>(FRONT + i * 4, std::array{3, 2, 7}[i]);
			mem.Put<u16>(FRONT + i * 4 + 2, i + 1);
		}
		mem.Put<u16>(FRIENDS, 0x7f);
		mem.Put<u16>(AWAY, 0x01);
		// The attacks have a table with their colours. Every third one has the second one.
		mem.Put<u32>(TABLES + 0xc, 0x2618);
		for (u32 i = 1; i < 98; i++)
			mem.Put<u8>(TABLES + 0x2618 + (i - 1) * 24 + 5, i % 3 == 0 ? i : 0);
		mem.Put<u32>(TABLES + 0x1c, 0x92a8);
		mem.Put<u32>(TABLES + 0x2c, 0xb8bc);
		return mem;
	}

	constexpr u32 UNITS = 0xa57240, ACTING = 0xa57544, TARGET = 0xa57550, TURNS = 0xa57c58, SLOT = 0xa5a2e4, FIGHTING = 0xa5a218, MAP_OPEN = 0xa5a2f8;
	constexpr u32 MAP_POINTER = 0xa5a2a8, HERO_POINTERS = 0xa5a2b8, TURN_POINTERS = 0xa5a2c8, ICONS = 0xa3f448, SPOTS = 0xa3dcf0;
	constexpr u32 DRAWS_MAP = 0xa28378, DRAWS_HERO = 0xa29bd8, DRAWS_TURN = 0xa28df8, DRAWS_NOTHING = 0xa27278;
	constexpr u32 UnitOf(u32 i) { return 0xa55a00 + i * 0x80; }
	constexpr u32 BodyOf(u32 i) { return 0xa51000 + i * 0x110; }
	constexpr u32 ValuesOf(u32 i) { return 0xa57e00 + i * 0x180; }
	constexpr u32 DrawerOf(u32 i) { return 0xa56000 + i * 0x80; }
	constexpr u32 DrawnBodyOf(u32 i) { return 0xa52000 + i * 0x110; }
	constexpr u32 ICON_LIST = 0xa3e800;

	/// The same three against two enemies. The first one acts, and the order is the first, the first enemy, the third and the second.
	GuestMemory Fighting()
	{
		GuestMemory mem = Walking();
		mem.Put<u16>(MODE, 5);
		mem.Put<u32>(FIGHTING, 1);
		mem.Put<u32>(MAP_OPEN, 0x40);
		mem.Put<u32>(SLOT, 2);
		for (u32 i = 0; i < 5; i++)
		{
			mem.Put(UNITS + i * 4, UnitOf(i));
			mem.Put(UnitOf(i) + 0x10, BodyOf(i));
			mem.Put(BodyOf(i) + 0x84, ValuesOf(i));
			mem.Put<u32>(BodyOf(i), i < 3 ? 0x31 : 0x51);
			PutValues(mem, ValuesOf(i), i < 3 ? std::array{3, 2, 7}[i] : 100 + i);
			mem.Put<s8>(ValuesOf(i) + 0x3a, 4 - i);
			mem.Put<s8>(ValuesOf(i) + 0x3c, i);
			mem.Put<s8>(ValuesOf(i) + 0x3d, i * 20);
			mem.Put<s16>(ValuesOf(i) + 0x44, i < 3 ? i + 1 : -10 - s32(i));
		}
		mem.Put<u16>(ValuesOf(3) + 0x1c, 0x6403);
		mem.Put<u16>(ValuesOf(4) + 0x1c, 0x2000);
		mem.Put(ACTING, UnitOf(0));
		mem.Put(TARGET, UnitOf(3));
		for (u32 i = 0; i < 4; i++)
			mem.Put(TURNS + i * 4, UnitOf(std::array{0, 3, 2, 1}[i]));
		mem.Put<u32>(TURNS + 0x18, 4);
		mem.Put<u32>(TURNS + 0x1c, 1);
		for (u32 i = 0; i < 9; i++)
		{
			const u32 pointer = i < 1 ? MAP_POINTER : i < 4 ? HERO_POINTERS + (i - 1) * 4 : TURN_POINTERS + (i - 4) * 4;
			mem.Put(pointer, DrawerOf(i));
			mem.Put(DrawerOf(i) + 0x10, DrawnBodyOf(i));
			mem.Put(DrawerOf(i) + 0x18, i < 1 ? DRAWS_MAP : i < 4 ? DRAWS_HERO : DRAWS_TURN);
			mem.Put<u32>(DrawnBodyOf(i), 1);
			if (i >= 4)
			{
				mem.Put<u32>(DrawnBodyOf(i) + 0x7c, i - 4);
				mem.Put<u32>(DrawnBodyOf(i) + 0x80, i - 4);
			}
			else
			{
				mem.Put<u32>(DrawnBodyOf(i) + 0x78, 7);
				mem.Put<u32>(DrawnBodyOf(i) + 0x7c, 0x8000);
			}
		}
		for (u32 list = 0; list < 7; list++)
		{
			mem.Put(ICONS + list * 4, ICON_LIST + list * 0x100);
			for (u32 i = 0; i < 14; i++)
			{
				mem.Put<u32>(ICON_LIST + list * 0x100 + i * 12, 0x4000 >> i);
				mem.Put<u32>(ICON_LIST + list * 0x100 + i * 12 + 4, (i + list) % 6 * 22);
				mem.Put<u32>(ICON_LIST + list * 0x100 + i * 12 + 8, i % 4 * 24);
			}
		}
		for (u32 i = 0; i < 36; i++)
		{
			mem.Put(SPOTS + i * 32, float(i % 7));
			mem.Put(SPOTS + i * 32 + 8, float(s32(i % 5) - 2));
		}
		return mem;
	}

	// Check the packed words independently of the generated view.
	s32 MemberWord(const Frame& f, u32 i, u32 word) { return f[Points + i * 8 + word]; }
	u32 ByteAt(const Frame& f, u32 at, u32 i) { return u32(f[Points + at + i / 4]) >> i % 4 * 8 & 0xff; }
} // namespace

TEST(Xenosaga, LastTechSharesAWordWithTheFlags)
{
	Frame frame{};
	Xeno data{frame};
	data.setUsual(5, true);
	data.setTechKinds(5, 0xabc);
	data.setTech(5, 4, 0xff);
	data.setTech(5, 5, 0x80);
	EXPECT_EQ(frame[Points + 59], 0x1abc80ff);
	data.setUsual(5, false);
	data.setTech(5, 4, 0);
	EXPECT_EQ(frame[Points + 59], 0x0abc8000);
}

TEST(Xenosaga, ReadsTheParty)
{
	GuestMemory mem = Walking();
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[InFight], 0);
	EXPECT_EQ(f[Selected], -1);
	EXPECT_EQ(f[Area], 803);
	EXPECT_EQ(f[Money], 12345);
	// The first three fight. One is away and there is no fourth, so that two are left.
	ASSERT_EQ(f[Members], 5);
	for (u32 i = 0; i < 5; i++)
	{
		const u32 who = std::array{3, 2, 7, 5, 6}[i];
		EXPECT_EQ(u32(MemberWord(f, i, 0)), who | (20 + who) << 8 | who << 24 | (i < 3 ? 0x80000000u : 0)) << i;
		EXPECT_EQ(MemberWord(f, i, 1), s32((500 + who) | (1000 + who) << 16));
		EXPECT_EQ(MemberWord(f, i, 2), s32((40 + who) | (90 + who) << 16));
		EXPECT_EQ(MemberWord(f, i, 3), s32(700 + who));
		EXPECT_EQ(MemberWord(f, i, 4), s32(100000 + who));
		EXPECT_EQ(MemberWord(f, i, 5), s32((100 + who) | (200 + who) << 16));
		EXPECT_EQ(MemberWord(f, i, 6), s32(300 + who));
		EXPECT_EQ(MemberWord(f, i, 7), 0);
		u32 kinds = 0;
		for (u32 k = 0; k < 12; k++)
		{
			const u32 attack = k < 6 ? (who - 1) * 6 + 1 + k : k < 8 ? 0 : 45 + who + k - 6;
			kinds |= u32(attack != 0 && attack % 3 == 0) << (16 + k);
			if (k >= 6)
				EXPECT_EQ(ByteAt(f, 48 + i * 2, k - 6), attack) << who << " " << k;
		}
		EXPECT_EQ(u32(f[Points + 48 + i * 2 + 1]) & 0xffff0000, kinds | 0x10000000u) << who;
	}

	mem.Put<s16>(PersonAt(2) + 0x78, 44);
	EXPECT_EQ(XenosagaView{mem.Read(GAME)}.usual(1), false) << "another attack than usual";
	mem.Put<s16>(PersonAt(2) + 0x88, 98);
	EXPECT_EQ(XenosagaView{mem.Read(GAME)}.tech(1, 3), 0) << "there is no such attack";
	mem.Put<s16>(PersonAt(2) + 0x88, -1);
	EXPECT_EQ(XenosagaView{mem.Read(GAME)}.tech(1, 3), 0);

	mem.Put<s32>(GrowthAt(3) + 0xc, 123456);
	mem.Put<s32>(GrowthAt(3) + 0x10, -1);
	mem.Put<s32>(GrowthAt(3) + 0x14, 10000);
	EXPECT_EQ(MemberWord(mem.Read(GAME), 0, 5), 9999);
	EXPECT_EQ(MemberWord(mem.Read(GAME), 0, 6), 9999);
}

TEST(Xenosaga, SkillsAndAccessoriesAddToTheMostHealth)
{
	constexpr u32 SKILLS = TABLES + 0xc3fc, WORN = TABLES + 0xb8bc;
	const auto skill = [&](GuestMemory& mem, u32 number, u16 kind, u16 what) {
		mem.Put<u32>(TABLES + 0x30, 0xc3fc);
		mem.Put(SKILLS + (number - 1) * 8, kind);
		mem.Put(SKILLS + (number - 1) * 8 + 2, what);
	};
	const auto health = [](const GuestMemory& mem) { return XenosagaView{mem.Read(GAME)}.healthMost(0); };
	const auto ether = [](const GuestMemory& mem) { return XenosagaView{mem.Read(GAME)}.etherMost(0); };
	GuestMemory mem = Walking();
	skill(mem, 36, 0x8000, 0x10f);
	skill(mem, 37, 0x8000, 0x8f);
	skill(mem, 38, 0x0400, 0x18f);
	skill(mem, 0, 0x8000, 0x18f); // what stands before the first one is no skill, and neither is this an accessory
	mem.Put<u16>(WORN - 16 + 14, 37);
	mem.Put<s16>(PersonAt(3) + 0xa8, 36);
	EXPECT_EQ(health(mem), 1003 + 150);
	EXPECT_EQ(ether(mem), 93);
	mem.Put<u16>(WORN + 95 * 16 + 14, 37);
	mem.Put<s16>(PersonAt(3) + 0x64, 96);
	EXPECT_EQ(health(mem), 1003 + 150);
	EXPECT_EQ(ether(mem), 99) << "it never gets more";
	mem.Put<s16>(PersonAt(3) + 0x34, 1153);
	ASSERT_EQ(mem.Read(GAME)[Valid], 1);
	EXPECT_EQ(XenosagaView{mem.Read(GAME)}.health(0), 1153) << "with all of it he has more than without the skill";
	mem.Put<s16>(PersonAt(3), 9000);
	EXPECT_EQ(health(mem), 9999);
	mem.Put<s16>(PersonAt(3) + 0xa8, 38);
	EXPECT_EQ(health(mem), 9000) << "a skill of another kind";
	mem.Put<s16>(PersonAt(3) + 0xa8, -1);
	EXPECT_EQ(health(mem), 9000);

	GuestMemory fight = Fighting();
	skill(fight, 36, 0x8000, 0x10f);
	fight.Put<s16>(ValuesOf(0) + 0xa8, 36);
	EXPECT_EQ(health(fight), 1003) << "in a fight the game has added it";
}

TEST(Xenosaga, HasThoseWhoAreThere)
{
	GuestMemory mem = Walking();
	mem.Put<u16>(AWAY, 0xffff);
	EXPECT_EQ(mem.Read(GAME)[Members], 3);
	mem.Put<u16>(FRONT + 4, 0);
	const Frame two = mem.Read(GAME);
	EXPECT_EQ(two[Members], 2);
	EXPECT_EQ(XenosagaView{two}.face(1), 7) << "the second place is empty";
	mem.Put<u16>(AWAY, 0);
	mem.Put<u16>(FRIENDS, 0xffff);
	EXPECT_EQ(mem.Read(GAME)[Members], 6) << "there is no room for more";
	mem.Put<u8>(PersonAt(5) + 0x38, 4);
	const Frame other = mem.Read(GAME);
	EXPECT_EQ(other[Members], 6);
	for (u32 i = 0; i < 6; i++)
		EXPECT_NE(XenosagaView{other}.face(i), 5) << "these are the values of somebody else";
}

TEST(Xenosaga, ZiggyGetsHisNameLater)
{
	GuestMemory mem = Walking();
	const auto name = [&] { return XenosagaView{mem.Read(GAME)}.name(3); };
	EXPECT_EQ(name(), 5);
	mem.Put<u8>(FLAGS + 500 / 8, 1 << 500 % 8);
	EXPECT_EQ(XenosagaView{mem.Read(GAME)}.name(0), 3) << "only he";
	mem.Put<u8>(FLAGS + 500 / 8, 0);
	for (const auto& [flag, known] : {std::pair(107u, false), {108u, true}, {197u, true}, {198u, false}, {299u, false}, {300u, true}, {400u, true}, {401u, false}, {499u, false}, {500u, true}, {501u, false}})
	{
		mem.Put<u8>(FLAGS + flag / 8, 1 << flag % 8);
		EXPECT_EQ(name(), known ? 0 : 5) << flag;
		mem.Put<u8>(FLAGS + flag / 8, 0);
	}
}

TEST(Xenosaga, ReadsAFight)
{
	GuestMemory mem = Fighting();
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[InFight], 1);
	ASSERT_EQ(f[Members], 3);
	EXPECT_EQ(f[Selected], 0);
	for (u32 i = 0; i < 3; i++)
	{
		const u32 who = std::array{3, 2, 7}[i];
		EXPECT_EQ(u32(MemberWord(f, i, 0)), who | (20 + who) << 8 | (4 - i) << 16 | i << 20 | who << 24 | 0x80000000u);
		EXPECT_EQ(MemberWord(f, i, 1), s32((500 + who) | (1000 + who) << 16));
		EXPECT_EQ(MemberWord(f, i, 6), s32((300 + who) | i * 40 << 16));
		EXPECT_EQ(MemberWord(f, i, 7), 0);
	}
	const std::array<u32, 6> turns = {3, Xeno::FACES + 1, 7, 2, 0, 3};
	for (u32 i = 0; i < 6; i++)
		EXPECT_EQ(ByteAt(f, 48, i), turns[i]) << i;
	for (u32 i = 0; i < 12; i++)
	{
		const u32 attack = i < 6 ? 13 + i : i < 8 ? 0 : 48 + i - 6;
		EXPECT_EQ(ByteAt(f, 60, i), attack) << i;
		EXPECT_EQ(u32(f[Points + 49]) >> (16 + i) & 1, u32(attack != 0 && attack % 3 == 0)) << i;
	}
	EXPECT_EQ(f[Points + 63], 0);

	mem.Put(ACTING, UnitOf(3));
	const Frame enemy = mem.Read(GAME);
	EXPECT_EQ(enemy[Selected], -1);
	EXPECT_EQ(enemy[Points + 60], 0);
	mem.Put<u32>(UNITS + 4, 0);
	mem.Put(ACTING, UnitOf(2));
	const Frame two = mem.Read(GAME);
	EXPECT_EQ(two[Members], 2);
	EXPECT_EQ(two[Selected], 1);
	EXPECT_EQ(XenosagaView{two}.face(1), 7);
	mem.Put<u32>(SLOT, 77);
	EXPECT_EQ(XenosagaView{mem.Read(GAME)}.eventSlot(), 4);
}

TEST(Xenosaga, KnowsTheTargetAsFarAsTheGameTells)
{
	GuestMemory mem = Fighting();
	const auto target = [&] { const Frame f = mem.Read(GAME); return std::pair(f[Points + 50], f[Points + 51]); };
	const s32 row = FOES_AT + 103 - Xeno::FIRST_FOE;
	EXPECT_EQ(target(), std::pair(row | 1 << 16, -1)) << "nobody can see its health";
	mem.Put<s16>(ValuesOf(1) + 0xaa, 0x41);
	EXPECT_EQ(target(), std::pair(row | 1 << 16, 603));
	mem.Put<s16>(ValuesOf(1) + 0xaa, 0);
	mem.Put<s16>(ValuesOf(2) + 0x66, 5);
	EXPECT_EQ(target().second, -1);
	mem.Put<u16>(TABLES + 0xb8bc + 4 * 16 + 14, 0x41);
	EXPECT_EQ(target().second, 603) << "with an accessory";
	mem.Put<s16>(ValuesOf(3) + 0x34, 10000);
	EXPECT_EQ(target().second, -1) << "too much for the game's four digits";
	mem.Put<s16>(ValuesOf(3) + 0x34, 9999);
	EXPECT_EQ(target().second, 9999);

	mem.Put(TARGET, UnitOf(4));
	EXPECT_EQ(target(), std::pair(row + 1 | 2 << 16, 604));
	mem.Put<u16>(ValuesOf(4) + 0x1c, 0);
	EXPECT_EQ(target().first >> 16, 3);
	for (const auto& [number, name] : {std::pair(33, s32(FOES_AT)), {32, 0}, {166, s32(FOES_AT + 133)}, {167, 0}})
	{
		mem.Put<s16>(ValuesOf(4) + 0x38, number);
		EXPECT_EQ(target().first & 0xffff, name) << number;
	}
	mem.Put(TARGET, UnitOf(1));
	EXPECT_EQ(target(), std::pair(s32(Xeno::PEOPLE_AT + 2), 502));
	mem.Put<u32>(BodyOf(1), 0x91);
	EXPECT_EQ(target(), std::pair(0, 0)) << "gone";
	mem.Put<u32>(BodyOf(1), 0x11);
	mem.Put<u32>(MAP_OPEN, 0x3f);
	EXPECT_EQ(target(), std::pair(0, 0)) << "the map opens";
}

TEST(Xenosaga, PutsEveryoneOnTheSmallMap)
{
	GuestMemory mem = Fighting();
	const auto mark = [&](u32 i) { return u32(mem.Read(GAME)[Points + 52 + i]); };
	const auto place = [&](u32 i) { return std::pair(mark(i) & 0xff, mark(i) >> 8 & 0xff); };
	using Pair = std::pair<u32, u32>;
	EXPECT_EQ(place(0), Pair(66, 76)); // the first spot is one to the left and one before
	EXPECT_EQ(place(1), Pair(56, 84));
	EXPECT_EQ(place(2), Pair(45, 92));
	EXPECT_EQ(place(3), Pair(46, 32));
	EXPECT_EQ(place(4), Pair(37, 56));
	EXPECT_EQ(mark(0) >> 16, 0x10u);
	EXPECT_EQ(mark(3) >> 16, 0x19u) << "an enemy and the target";
	EXPECT_EQ(mark(4) >> 16, 0x11u);
	EXPECT_EQ(mark(5), 0u);

	for (const auto& [spot, other] : {std::pair(35, 28), {32, 30}, {34, 30}, {31, 29}, {33, 29}})
	{
		mem.Put<s16>(ValuesOf(3) + 0x44, -other);
		const Pair close = place(3);
		mem.Put<s16>(ValuesOf(3) + 0x44, -spot);
		EXPECT_EQ(place(3), close) << spot;
	}
	mem.Put<s16>(ValuesOf(3) + 0x44, -36);
	EXPECT_EQ(mark(3), 0u);
	mem.Put<s16>(ValuesOf(3) + 0x44, -12);
	mem.Put(SPOTS + 12 * 32, 1000.0f);
	EXPECT_EQ(mark(3), 0u) << "nowhere on the map";
	for (const float far : {NOT_A_NUMBER, 1e30f, -1000.0f, 100.0f, -100.0f})
	{
		mem.Put(SPOTS + 12 * 32, far);
		EXPECT_EQ(mark(3), 0u) << far;
	}
	mem.Put(SPOTS + 12 * 32, 5.0f);
	EXPECT_NE(mark(3), 0u);
	for (const float far : {NOT_A_NUMBER, 1e30f, -100.0f, 100.0f})
	{
		mem.Put(SPOTS + 12 * 32 + 8, far);
		EXPECT_EQ(mark(3), 0u) << far;
	}

	for (const auto& [list, bits, colour] : {std::tuple(2, 0x100, 1u), {2, 0x80, 1u}, {6, 0x4000, 1u}, {6, 0x2000, 1u}, {0, 0x1000, 2u}, {4, 0x800, 2u}, {0, 0x2000, 0u}, {2, 0x40, 0u}, {4, 0x1000, 0u}})
	{
		mem.Put<u16>(ValuesOf(0) + 0xac + list * 2, bits);
		EXPECT_EQ(mark(0) >> 17 & 3, colour) << list << " " << bits;
		mem.Put<u16>(ValuesOf(0) + 0xac + list * 2, 0);
	}
	mem.Put<u32>(BodyOf(0), 0x91);
	EXPECT_EQ(mark(0), 0u);
	mem.Put<u32>(BodyOf(4) + 0x84, 0);
	EXPECT_EQ(mark(4), 0u) << "one without values";
	mem.Put<u32>(MAP_OPEN, 0x14);
	for (u32 i = 0; i < 8; i++)
		EXPECT_EQ(mark(i), 0u);
}

TEST(Xenosaga, HasTheOrderOfTheTurns)
{
	GuestMemory mem = Fighting();
	const auto places = [&] {
		const Frame f = mem.Read(GAME);
		std::array<u32, 5> all{};
		for (u32 i = 0; i < 5; i++)
			all[i] = XenosagaView{f}.turn(i);
		return all;
	};
	using Places = std::array<u32, 5>;
	constexpr u32 BIOLOGICAL = Xeno::FACES + 1, GNOSIS = Xeno::FACES + 2, MACHINE = Xeno::FACES + 3;
	EXPECT_EQ(places(), (Places{3, BIOLOGICAL, 7, 2, 0}));
	mem.Put<u16>(ValuesOf(3) + 0x1c, 0x2000);
	EXPECT_EQ(places()[1], GNOSIS);
	mem.Put<u16>(ValuesOf(3) + 0x1c, 0);
	EXPECT_EQ(places()[1], MACHINE);

	// After the first turn the faces have moved, and there are only three left.
	mem.Put<u32>(TURNS + 0x1c, 2);
	for (u32 i = 0; i < 4; i++)
		mem.Put<u32>(DrawnBodyOf(4 + i) + 0x80, (i + 3) % 4);
	EXPECT_EQ(places(), (Places{MACHINE, 7, 2, 0, 0}));
	mem.Put<u32>(DrawnBodyOf(5), 5);
	EXPECT_EQ(places(), (Places{0, 7, 2, 0, 0})) << "a face that the game has hidden";
	mem.Put<u32>(DrawnBodyOf(5), 1);
	mem.Put<u32>(BodyOf(2), 0x91);
	EXPECT_EQ(places(), (Places{MACHINE, 0, 2, 0, 0})) << "somebody who is gone";
	mem.Put<u32>(BodyOf(2), 0x11);

	// Whoever has asked for a boost has a place of his own, an enemy first, until he has it.
	mem.Put(TURNS + 0x14, UnitOf(2));
	EXPECT_EQ(places(), (Places{MACHINE, 7, 2, 0, 7}));
	mem.Put(TURNS + 0x10, UnitOf(4));
	EXPECT_EQ(places(), (Places{MACHINE, 7, 2, 0, GNOSIS}));
	mem.Put<u32>(TURNS + 0x10, 0);

	// The one who boosts comes before all others.
	mem.Put(TURNS + 0x20, UnitOf(1));
	mem.Put<u32>(TURNS + 0x24, 1);
	EXPECT_EQ(places(), (Places{MACHINE, 7, 2, 0, 7})) << "it is not his turn yet";
	mem.Put<u32>(TURNS + 0x14, 0);
	EXPECT_EQ(places(), (Places{MACHINE, 7, 2, 0, 0}));
	mem.Put<u32>(TURNS + 0x24, 2);
	mem.Put(TURNS + 0x14, UnitOf(2)); // the next one
	EXPECT_EQ(places(), (Places{0, 7, 2, 0, 2}));

	for (const u32 count : {0u, 7u, 0xffffffffu})
	{
		mem.Put(TURNS + 0x18, count);
		EXPECT_EQ(places(), Places{}) << count;
	}
	mem.Put<u32>(TURNS + 0x18, 4);
	mem.Put<u32>(DrawnBodyOf(6) + 0x7c, 8); // what stands there is the one who boosts
	mem.Put<u32>(DrawnBodyOf(7) + 0x80, 5);
	EXPECT_EQ(places(), (Places{0, 0, 0, 0, 2}));
}

TEST(Xenosaga, ShowsWhatIsTheMatterWithThem)
{
	GuestMemory mem = Fighting();
	const auto state = [&](u32 list, u32 bits) {
		mem.Put(DrawnBodyOf(2) + 0x78, list);
		mem.Put(DrawnBodyOf(2) + 0x7c, bits);
		return MemberWord(mem.Read(GAME), 1, 7);
	};
	constexpr u32 sizes[] = {14, 11, 12, 8, 13, 3, 4};
	u32 row = STATES_AT;
	for (u32 list = 0; list < 7; row += sizes[list++])
	{
		for (u32 i = 0; i < sizes[list]; i++)
			EXPECT_EQ(state(list, 0x4000 >> i), s32((row + i) | (i % 4 * 6 + (i + list) % 6 + 1) << 16)) << list << " " << i;
		if (sizes[list] < 14)
			EXPECT_EQ(state(list, 0x4000 >> sizes[list]), 0) << "past the end of the list";
	}
	EXPECT_EQ(state(7, 0x8000), 0);
	EXPECT_EQ(state(0xffffffff, 0xffffffff), 0);
	mem.Put<u32>(ICON_LIST + 4, 132);
	EXPECT_EQ(state(0, 0x4000), 0) << "outside of the picture";
	mem.Put<u32>(ICON_LIST + 4, 0);
	mem.Put<u32>(ICON_LIST + 8, 96);
	EXPECT_EQ(state(0, 0x4000), 0);
}

TEST(Xenosaga, HasTheWeaponWithAButton)
{
	GuestMemory mem = Fighting();
	const auto weapon = [&] { return XenosagaView{mem.Read(GAME)}.weapon(); };
	mem.Put<s16>(ValuesOf(0) + 0x60, 18);
	mem.Put<s16>(ValuesOf(0) + 0x72, 12);
	EXPECT_EQ(weapon(), 0) << "not one who can";
	mem.Put<u16>(ValuesOf(0) + 0x1c, 0xffaf);
	EXPECT_EQ(weapon(), 0);
	mem.Put<u16>(ValuesOf(0) + 0x1c, 0x810);
	EXPECT_EQ(weapon(), s32(WEAPONS_AT + 17)) << "one that needs no rounds";
	mem.Put<u8>(TABLES + 0x92a8 + 17 * 32 + 0x10, 20);
	EXPECT_EQ(weapon(), s32((WEAPONS_AT + 17) | 13 << 16));
	mem.Put<s16>(ValuesOf(0) + 0x72, 0);
	EXPECT_EQ(weapon() >> 16, 1);
	mem.Put<s16>(ValuesOf(0) + 0x72, 1000);
	EXPECT_EQ(weapon() >> 16, 100);
	mem.Put<s16>(ValuesOf(0) + 0x72, -1);
	EXPECT_EQ(weapon() >> 16, 1);
	for (const s16 none : {0, -1, 293})
	{
		mem.Put(ValuesOf(0) + 0x60, none);
		EXPECT_EQ(weapon(), 0) << none;
	}
	mem.Put<s16>(ValuesOf(0) + 0x60, 292);
	EXPECT_EQ(weapon() & 0xffff, s32(WEAPONS_AT + 291));
}

TEST(Xenosaga, HasTheFaceOfTheOneInTheMachine)
{
	GuestMemory mem = Fighting();
	const u32 pilot = 0xa58800;
	mem.Put<u16>(ValuesOf(0) + 0x1c, 0x40);
	mem.Put<u16>(ValuesOf(0) + 0x38, 23);
	mem.Put(ValuesOf(0) + 0x50, pilot);
	mem.Put<u16>(pilot + 0x38, 6);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(XenosagaView{f}.face(0), 6);
	EXPECT_EQ(XenosagaView{f}.name(0), 23);
	EXPECT_EQ(XenosagaView{f}.turn(0), 6);
	EXPECT_EQ(f[Points + 63], Xeno::MACHINE);
	EXPECT_EQ(f[Points + 60], 0) << "it has no weapon";
	mem.Put<u8>(TABLES + 0x92a8 + 79 * 32 + 0x10, 20);
	for (u32 i = 0; i < 3; i++)
	{
		mem.Put<s16>(ValuesOf(0) + 0x5e + i * 2, std::array{80, 0, 292}[i]);
		mem.Put<s16>(ValuesOf(0) + 0x70 + i * 2, 12 + i);
	}
	const Frame armed = mem.Read(GAME);
	EXPECT_EQ(armed[Points + 60], s32((WEAPONS_AT + 79) | 13 << 16));
	EXPECT_EQ(armed[Points + 61], 0);
	EXPECT_EQ(armed[Points + 62], s32(WEAPONS_AT + 291)) << "one that needs no rounds";
	EXPECT_EQ(XenosagaView{f}.targetHealth(), -1);
	mem.Put<s16>(pilot + 0xa6, 0x41);
	EXPECT_EQ(XenosagaView{mem.Read(GAME)}.targetHealth(), 603);
}

TEST(Xenosaga, HasNoGaugesOutsideOfPlay)
{
	const GuestMemory good = Walking();
	for (const u16 mode : {0, 1, 3, 4, 5, 6})
		ExpectRejected<u16>(good, GAME, MODE, mode, "another program");
	ExpectRejected<s16>(good, GAME, PersonAt(2), 0, "no health at all");
	ExpectRejected<s16>(good, GAME, PersonAt(2) + 0x34, -1, "less than none");
	ExpectRejected<s16>(good, GAME, PersonAt(2) + 0x34, 1003, "more than all");
	ExpectRejected<s16>(good, GAME, PersonAt(2) + 0x36, 93, "more EP than there can be");
	ExpectRejected<s16>(good, GAME, PersonAt(2) + 0x36, -1, "less EP than none");
	ExpectRejected<u8>(good, GAME, PersonAt(2) + 0x38, 3, "somebody else");
	GuestMemory more = good;
	PutValues(more, PersonAt(13), 13);
	ExpectRejected<u16>(more, GAME, FRONT + 4, 13, "nobody");
	GuestMemory none = good;
	none.Put<s16>(PersonAt(2) + 0x34, 0);
	ExpectRejected<s16>(none, GAME, PersonAt(2), 0, "no health and never any");
	GuestMemory nobody = good;
	nobody.Put<u16>(FRIENDS, 0);
	for (u32 i = 0; i < 3; i++)
		nobody.Put<u16>(FRONT + i * 4, 0);
	ExpectInvalid(nobody, GAME, "the title");

	const GuestMemory fight = Fighting();
	ExpectRejected<u32>(fight, GAME, FIGHTING, 2, "the results");
	ExpectRejected<u32>(fight, GAME, MAP_POINTER, 0, "before the fight has begun");
	ExpectRejected<u32>(fight, GAME, DrawerOf(0) + 0x18, 0xa28370, "another program of the game");
	ExpectRejected<u32>(fight, GAME, BodyOf(1) + 0x84, 0, "one without values");
	ExpectRejected<u16>(fight, GAME, ValuesOf(1) + 0x38, 0, "nobody");
	ExpectRejected<s16>(fight, GAME, ValuesOf(1) + 0x34, 1003, "more health than all");
	GuestMemory empty = fight;
	for (u32 i = 0; i < 3; i++)
		empty.Put<u32>(UNITS + i * 4, 0);
	ExpectInvalid(empty, GAME, "nobody of the party");
	GuestMemory down = fight;
	down.Put<s16>(ValuesOf(1) + 0x34, 0);
	EXPECT_EQ(down.Read(GAME)[Valid], 1);
}

TEST(Xenosaga, StaysInsideOfTheMemoryWithWildPointers)
{
	std::mt19937 random(5);
	GuestMemory mem = Fighting();
	mem.Put<u16>(ValuesOf(1) + 0x1c, 0x40);
	mem.Put(ValuesOf(1) + 0x50, ValuesOf(4));
	mem.Put<u16>(ValuesOf(4) + 0x38, 6);
	mem.Put<u16>(ValuesOf(0) + 0x1c, 0x10);
	mem.Put<s16>(ValuesOf(0) + 0x60, 18);
	mem.Put<u32>(DrawnBodyOf(2) + 0x78, 1);
	mem.Put<u32>(DrawnBodyOf(2) + 0x7c, 0x10);
	ASSERT_EQ(mem.Read(GAME)[Valid], 1);
	for (const u32 pointer : {UNITS, UNITS + 4, UNITS + 12, UnitOf(0) + 0x10, BodyOf(0) + 0x84, BodyOf(3) + 0x84, ValuesOf(1) + 0x50, MAP_POINTER, HERO_POINTERS + 4, TURN_POINTERS, DrawerOf(2) + 0x10,
			 DrawerOf(5) + 0x10, TURNS, TURNS + 0x18, TURNS + 0x1c, TURNS + 0x20, ICONS + 4, TABLES + 0xc, TABLES + 0x1c, TABLES + 0x2c, DrawnBodyOf(5) + 0x7c, DrawnBodyOf(5) + 0x80})
	{
		u32 good;
		std::memcpy(&good, &mem.Bytes()[pointer], 4);
		for (const u32 value : {0xffffffffu, 0x01fffffcu, 0x01fff000u, 0x7ffffffcu, 0x80000000u, static_cast<u32>(random()) & 0x1fffffc})
		{
			mem.Put(pointer, value);
			(void)mem.Read(GAME);
			OwnDisplay display;
			(void)display.Update(GAME, mem.Bytes(), ~0u, false);
			(void)display.Update(GAME, mem.Bytes(), 0, false);
		}
		mem.Put(pointer, good);
	}
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
}

TEST(Xenosaga, TakesItsGaugesOffTheScreen)
{
	ExpectTheReaderDoesNotNotice(GAME, Fighting().Bytes());
	for (const auto& [item, first, last] : {std::tuple(Item::Party, 1u, 3u), {Item::Turns, 0u, 8u}})
	{
		GuestMemory mem = Fighting();
		std::vector<u8> expected = mem.Bytes();
		for (u32 i = first; i <= last; i++)
		{
			if (item == Item::Party || i == 0 || i > 3)
				std::memcpy(&expected[DrawerOf(i) + 0x18], &DRAWS_NOTHING, 4);
		}
		OwnDisplay display;
		ASSERT_TRUE(display.Update(GAME, mem.Bytes(), Bit(item), false));
		EXPECT_EQ(mem.Bytes(), expected) << u32(item);
	}

	OwnDisplay display;
	std::vector<u8> walking = Walking().Bytes();
	EXPECT_FALSE(display.Update(GAME, walking, ~0u, false)) << "there is nothing of it outside a fight";
	GuestMemory after = Fighting();
	after.Put<u16>(MODE, 2);
	EXPECT_FALSE(display.Update(GAME, after.Bytes(), ~0u, false)) << "the program of the fight stays in memory";
}

TEST(Xenosaga, PutsItsGaugesBackAfterLoading)
{
	const std::vector<u8> before = Fighting().Bytes();
	std::vector<u8> memory = before;
	OwnDisplay display;
	ASSERT_TRUE(display.Update(GAME, memory, ~0u, false));
	OwnDisplay loaded = AfterLoading();
	EXPECT_TRUE(loaded.Update(GAME, memory, 0, false));
	EXPECT_EQ(memory, before);
}

// ---- The disc ----

namespace
{
	constexpr u32 FIGHT_PICTURES = 577769, MENU_PICTURES = 6728, PLACES = 6994, FIGHT_NAMES = 424;
	struct Expected
	{
		size_t size;
		u32 checksum;
	};
	const std::map<u32, Expected> EXPECTED = {
		{FIGHT_PICTURES, {237696, 0xb4eaadaf}}, {MENU_PICTURES, {262224, 0x665925ad}}, {PLACES, {2660, 0x59b3cb56}}, {FIGHT_NAMES, {65536, 0x3cfcd000}}};
	using Files = std::map<u32, std::vector<u8>>;

	template <typename T>
	void PutAt(std::vector<u8>& to, size_t at, T value)
	{
		if (to.size() < at + sizeof(value))
			to.resize(at + sizeof(value));
		std::memcpy(&to[at], &value, sizeof(value));
	}
	void PutText(std::vector<u8>& to, size_t at, std::string_view text)
	{
		for (size_t i = 0; i <= text.size(); i++)
			PutAt<u8>(to, at + i, i < text.size() ? text[i] : 0);
	}

	/// The colour of each 64 dots of the pictures, and that colour in a palette as the page gets it.
	constexpr int SquareAt(int x, int y) { return y / 64 * 16 + x / 64 + 1; }
	constexpr u32 LETTERS = 0x2d0;
	u32 ColourOf(u32 palette, int square)
	{
		if (palette == LETTERS) // the letters are light, and the lines around them dark
			return std::popcount(u32(square)) % 2 ? 0xffd5d5d5 : 0xff202020;
		return 0xff000000 | (palette + square * 7) % 97 << 16 | square * 3 << 8 | (palette / 7 & 0xff);
	}

	/// A file with everything that is in the memory of the GS in the game, in such blocks: width, height, and the first word there.
	std::vector<u8> PicturesFile(const std::vector<u32>& palettes, const std::vector<std::array<u32, 3>>& blocks)
	{
		GSLocalMemory mem;
		for (int y = 0; y < 256; y++)
		{
			for (int x = 0; x < 1024; x++)
				mem.WritePixel8(x, y, SquareAt(x, y), 0, 16);
		}
		for (const u32 palette : palettes)
		{
			for (int i = 0; i < 256; i++)
			{
				const u32 argb = ColourOf(palette, i);
				mem.WritePixel32(PaletteX(i, 8), PaletteY(i, 8), 0x80000000 | (argb & 0xff) << 16 | (argb & 0xff00) | (argb >> 16 & 0xff), palette, 1);
			}
		}
		std::vector<u8> file;
		PutAt<u32>(file, 8, static_cast<u32>(blocks.size()));
		PutAt<u32>(file, 12, 16);
		size_t at = 16 + blocks.size() * 20;
		at = (at + 15) & ~15;
		for (size_t i = 0; i < blocks.size(); i++)
		{
			const auto [width, height, first] = blocks[i];
			PutAt<u32>(file, 16 + i * 20, width | 8 << 16);
			PutAt<u32>(file, 16 + i * 20 + 4, height);
			PutAt<u32>(file, 16 + i * 20 + 8, first);
			PutAt<u32>(file, 16 + i * 20 + 16, static_cast<u32>(at));
			for (u32 y = 0; y < height; y++)
			{
				for (u32 x = 0; x < width; x++)
					PutAt<u32>(file, at + 32 + (y * width + x) * 4, mem.ReadPixel32(x, y, first / 64, 8));
			}
			at += 32 + width * height * 4;
		}
		return file;
	}

	const std::string& NameOf(u32 row)
	{
		static std::vector<std::string> names;
		if (names.empty())
		{
			for (u32 i = 0; i < WEAPONS_AT + Xeno::WEAPONS; i++)
				names.push_back(i == 0 ? "" : i == 1 ? "R\xa1\xa6""BLADE" : i == 2 ? "MOMO's No.1/2-#" : i == 3 ? "\xa6\xc2 one" : i == 4 ? "A name that is much too long for it" : "Name " + std::to_string(i));
		}
		return names[row];
	}

	std::vector<u8> NamesFile()
	{
		std::vector<u8> file(EXPECTED.at(FIGHT_NAMES).size);
		constexpr u32 START = 0xa3f000;
		u32 text = 0xa46000;
		const auto put = [&](u32 pointer, u32 row) {
			PutAt(file, pointer - START, text);
			PutText(file, text - START, NameOf(row));
			text += static_cast<u32>(NameOf(row).size()) + 1;
		};
		for (u32 i = 1; i < 98; i++)
			put(0xa4183c + i * 12, i);
		put(0xa420f0, 98);
		for (u32 i = 1; i < 33; i++)
			put(0xa4206c + i * 4, 98 + i);
		for (u32 i = 0; i < 134; i++)
			put(0xa41c54 + (33 + i) * 4, 131 + i);
		u32 row = 265, pointers = 0xa41f00;
		for (u32 list = 0; list < 7; list++)
		{
			PutAt(file, 0xa42050 + list * 4 - START, pointers);
			for (u32 i = 0; i < std::array{14, 11, 12, 8, 13, 3, 4}[list]; i++, pointers += 4)
				put(pointers, row++);
		}
		for (u32 i = 1; i <= 292; i++)
			put(0xa40a8c + i * 12, row++);
		EXPECT_EQ(row, WEAPONS_AT + Xeno::WEAPONS);
		return file;
	}

	std::vector<u8> PlacesFile()
	{
		std::vector<u8> file(EXPECTED.at(PLACES).size);
		for (u32 i = 0; i < 38; i++)
		{
			PutText(file, i * 0x46, i == 5 ? "Region with-a-long-name" : "Region " + std::to_string(i));
			PutText(file, i * 0x46 + 0x21, "Lab ##" + std::to_string(i));
			PutAt<s16>(file, i * 0x46 + 0x42, static_cast<s16>(i * 40));
		}
		return file;
	}

	const Files& GameFiles()
	{
		static const Files files = {{FIGHT_PICTURES, PicturesFile({0x2e4, 0x2e0, 0x2f4, LETTERS}, {{384, 128, 0}, {128, 80, 12288}})},
			{MENU_PICTURES, PicturesFile({0x38c, 0x398, 0x39c, 0x3a8, 0x3ac}, {{512, 128, 0}})}, {PLACES, PlacesFile()}, {FIGHT_NAMES, NamesFile()}};
		return files;
	}

	bool PublishAll(const Files& files, Collector& out, bool right = true)
	{
		Disc disc;
		for (const auto& [sector, bytes] : files)
		{
			std::vector<u8>& file = disc.Add(sector, 0) = bytes;
			EXPECT_LE(bytes.size(), EXPECTED.at(sector).size) << sector;
			file.resize(EXPECTED.at(sector).size);
			if (right)
				ForceChecksum(file, EXPECTED.at(sector).checksum);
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
	std::vector<float> NumbersOf(const Collector& out, const std::string& name)
	{
		const Picture& picture = Named(out, name);
		std::vector<float> numbers(picture.pixels.size() / 2);
		for (size_t i = 0; i < numbers.size(); i++)
			numbers[i] = std::bit_cast<float>(picture.pixels[i * 2] << 16 | (picture.pixels[i * 2 + 1] & 0xffff));
		return numbers;
	}
	constexpr const char* NAMES[] = {"digits", "red", "states", "ground", "marks", "letters", "faces", "names", "places"};

	/// What the letters of a row are in the order of the game's font.
	std::string TextOf(const std::vector<float>& numbers, size_t at, size_t parts)
	{
		std::string text;
		for (size_t i = 0; i < parts * 3; i++)
		{
			const u32 letter = u32(numbers[at + i / 3]) >> i % 3 * 8 & 0xff;
			const std::map<u32, char> others = {{0, ' '}, {147, '.'}, {152, '\''}, {175, '/'}, {177, '*'}, {191, '#'}, {195, '-'}};
			text += letter >= 1 && letter < 11 ? char('0' + letter - 1) : letter >= 11 && letter < 37 ? char('A' + letter - 11) : letter >= 37 && letter < 63 ? char('a' + letter - 37) : others.contains(letter) ? others.at(letter) : '?';
		}
		return text.substr(0, text.find_last_not_of(' ') + 1);
	}
} // namespace

TEST(Xenosaga, HasThePicturesOfTheGame)
{
	Collector out;
	ASSERT_TRUE(PublishAll(GameFiles(), out));
	EXPECT_EQ(out.pictures.size(), std::size(NAMES));
	struct Part
	{
		const char* name;
		int left, top, width, height;
		u32 palette;
	};
	for (const Part& part : {Part{"digits", 0, 144, 256, 112, 0x2e4}, {"red", 0, 144, 120, 16, 0x2e4}, {"states", 0, 0, 132, 96, 0x2e0}, {"ground", 768, 0, 64, 64, 0x2f4}, {"marks", 832, 0, 192, 128, 0x2e4}, {"letters", 512, 0, 250, 180, LETTERS}})
	{
		const Picture& picture = Named(out, part.name);
		ASSERT_EQ(picture.width, part.width * 3);
		ASSERT_EQ(picture.height, part.height * 3);
		// Away from the edges of the cells and of the squares the colour stays as it is.
		for (int y = 4; y < part.height - 4; y += 3)
		{
			for (int x = 4; x < part.width - 4; x += 3)
			{
				const int from_x = part.left + x, from_y = part.top + y;
				if (from_x % 64 < 3 || from_x % 64 > 60 || from_y % 64 < 3 || from_y % 64 > 60 || part.name == std::string("letters") || (part.name == std::string("states") && (x % 22 < 3 || x % 22 > 18 || y % 24 < 3 || y % 24 > 20)))
					continue;
				u32 expected = ColourOf(part.palette, SquareAt(from_x, from_y));
				if (part.name == std::string("digits") && y == 28)
					continue;
				if ((part.name == std::string("digits") && y < 28) || part.name == std::string("red"))
				{
					for (const u32 at : {0, 8, 16})
						expected = (expected & ~(0xffu << at)) | std::min((expected >> at & 0xff) * 2, 0xffu) << at;
				}
				if (part.name == std::string("red"))
					expected &= 0xffff0000;
				ASSERT_EQ(picture.pixels[(y * 3 + 1) * picture.width + x * 3 + 1], expected) << part.name << " " << x << "," << y;
			}
		}
	}
	const Picture& letters = Named(out, "letters");
	for (int i = 0; i < 250; i++)
	{
		const int x = i % 25 * 10 + 5, y = i / 25 * 18 + 9;
		if ((x + 512) % 64 > 3 && (x + 512) % 64 < 60 && y % 64 > 3 && y % 64 < 60)
			EXPECT_EQ(letters.pixels[(y * 3 + 1) * letters.width + x * 3 + 1] >> 24, std::popcount(u32(SquareAt(512 + x, y))) % 2 ? 0xffu : 0u) << i;
	}
}

TEST(Xenosaga, HasTheFacesInTheOrderOfTheGame)
{
	Collector out;
	ASSERT_TRUE(PublishAll(GameFiles(), out));
	const Picture& faces = Named(out, "faces");
	ASSERT_EQ(faces.width, 6 * 64 * 3);
	ASSERT_EQ(faces.height, 2 * 93 * 3);
	const std::map<int, std::array<u32, 3>> places = {{1, {2, 0, 0x398}}, {2, {1, 0, 0x38c}}, {3, {0, 0, 0x38c}}, {5, {1, 1, 0x39c}}, {6, {3, 0, 0x398}}, {7, {0, 1, 0x39c}},
		{10, {3, 1, 0x3a8}}, {11, {4, 0, 0x3ac}}, {12, {2, 1, 0x3a8}}};
	for (int who = 1; who <= 12; who++)
	{
		const int left = (who - 1) % 6 * 192, top = (who - 1) / 6 * 279;
		const u32 middle = faces.pixels[(top + 60) * faces.width + left + 96];
		if (const auto place = places.find(who); place != places.end())
		{
			const auto [column, row, palette] = place->second;
			EXPECT_EQ(middle, ColourOf(palette, SquareAt(512 + column * 64 + 32, row * 93 + 20))) << who;
		}
		else
			EXPECT_EQ(middle, 0u) << who;
	}
}

TEST(Xenosaga, HasTheNames)
{
	Collector out;
	ASSERT_TRUE(PublishAll(GameFiles(), out));
	const std::vector<float> names = NumbersOf(out, "names");
	ASSERT_EQ(names.size(), (WEAPONS_AT + Xeno::WEAPONS) * Xeno::NAME_PARTS);
	for (u32 i = 0; i < WEAPONS_AT + Xeno::WEAPONS; i++)
		EXPECT_EQ(TextOf(names, i * Xeno::NAME_PARTS, Xeno::NAME_PARTS), i == 1 ? "R*BLADE" : i == 3 ? " one" : i == 4 ? "A name that is muc" : NameOf(i)) << i;
	const std::vector<float> places = NumbersOf(out, "places");
	constexpr size_t ROW = 1 + 2 * Xeno::PLACE_PARTS;
	ASSERT_EQ(places.size(), 38 * ROW);
	for (u32 i = 0; i < 38; i++)
	{
		if (i < 37) // after the last name is what makes the checksum right
			EXPECT_EQ(places[i * ROW], i * 40.f);
		EXPECT_EQ(TextOf(places, i * ROW + 1, Xeno::PLACE_PARTS), i == 5 ? "Region with-" : "Region " + std::to_string(i));
		EXPECT_EQ(TextOf(places, i * ROW + 1 + Xeno::PLACE_PARTS, Xeno::PLACE_PARTS), "Lab ##" + std::to_string(i));
	}
}

TEST(Xenosaga, TakesNothingFromAnotherDisc)
{
	Collector out;
	EXPECT_FALSE(PublishAll(GameFiles(), out, false));
	EXPECT_TRUE(out.pictures.empty());
	for (const auto& [sector, expected] : EXPECTED)
	{
		Files files = GameFiles();
		files.erase(sector);
		EXPECT_FALSE(PublishAll(files, out)) << sector;
	}
	for (size_t limit = 1; limit < std::size(NAMES); limit++)
	{
		Collector few{{}, limit};
		EXPECT_FALSE(PublishAll(GameFiles(), few)) << limit;
		EXPECT_EQ(few.pictures.size(), limit) << "it goes on after it was told to stop";
	}
}

TEST(Xenosaga, StaysInsideOfDamagedFiles)
{
	std::mt19937 random(11);
	const auto changed = [&](u32 file, size_t at, u32 value) {
		Files files = GameFiles();
		PutAt(files[file], at, value);
		Collector out{{}, file == FIGHT_PICTURES ? size_t(1) : SIZE_MAX};
		if (file == FIGHT_NAMES)
			files[FIGHT_PICTURES] = GameFiles().at(FIGHT_PICTURES);
		PublishAll(files, out);
	};
	for (size_t at = 8; at < 56; at += 4)
	{
		for (const u32 value : {0xffffffffu, 0x7ffffff0u, static_cast<u32>(random())})
			changed(FIGHT_PICTURES, at, value);
	}
	for (const size_t at : {0xa4183c + 12 - 0xa3f000, 0xa42050 - 0xa3f000, 0xa420f0 - 0xa3f000})
	{
		for (const u32 value : {0u, 0xffffffffu, 0xa4efffu})
			changed(FIGHT_NAMES, at, value);
	}
}

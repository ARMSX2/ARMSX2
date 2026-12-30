// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Resident Evil 4's panel, for each of the programs that it knows.

#include "panels/ResidentEvil4/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <bit>
#include <random>

using namespace GamePanelTest;

namespace
{
	/// A program, and how much farther on than the US one it has its values.
	struct Edition
	{
		const char* name;
		Game game;
		u32 moved;
	};
	constexpr Edition EDITIONS[] = {{"UnitedStates", Game::ResidentEvil4, 0}, {"Europe", Game::ResidentEvil4Europe, 0x280}};

	constexpr u32 MENU = 0xdf0800, MODELS = 0xe5b000; // what is in the menu before the items, and the items
	constexpr u32 PARTNER = 0x00810000, ITEMS = 0x010f6540, SAVED_ROOMS = 0x010e0ac0, ELEMENTS = 0x01084620;
	constexpr u32 HANDGUN = 0x23, HANDGUN_AMMO = 4, GRENADE = 1, SPRAY = 5, TYPEWRITER_GUN = 0x34;

	/// `x` and `y` are the middle of the item in halves of a square, from the middle of the first square.
	void PutItem(GuestMemory& mem, u32 index, u16 number, u16 count, u16 rounds, s8 x, s8 y, s8 turn = 0, u8 in_case = 1,
		u16 levels = 0)
	{
		const u32 at = ITEMS + index * 14;
		mem.Put<u16>(at, number);
		mem.Put<u16>(at + 2, count);
		mem.Put<u8>(at + 4, 1);
		mem.Put<u16>(at + 6, levels);
		mem.Put<u16>(at + 8, static_cast<u16>(rounds << 3 | 4));
		mem.Put<s8>(at + 10, x);
		mem.Put<s8>(at + 11, y);
		mem.Put<s8>(at + 12, turn);
		mem.Put<u8>(at + 13, in_case);
	}

	/// The first group has the rooms 0x000 and 0x002, the second all from 0x100 to 0x12f.
	void SetEntered(GuestMemory& mem, u32 room)
	{
		mem.Put<u8>(SAVED_ROOMS + (2 + room - 0x100) * 0xd8 + 2, 0x80);
	}

	class ResidentEvil4 : public testing::TestWithParam<Edition>
	{
	protected:
		const Game GAME = GetParam().game;
		const u32 OWN = GetParam().moved; // to add to a US address
		const u32 HEALTH = OWN + 0x42da76, ROOM = OWN + 0x42da58, FLAGS = OWN + 0x42dda0;

		void SetFlag(GuestMemory& mem, u32 number) const
		{
			mem.Bytes()[FLAGS + number / 32 * 4 + 3 - number % 32 / 8] |= 0x80 >> number % 8;
		}

		GuestMemory Playing() const
		{
			GuestMemory mem;
			mem.Put<u32>(OWN + 0x325308, OWN + 0x425ba0);
			mem.Put<u32>(OWN + 0x4177c4, MODELS - MENU);
			mem.Put<u32>(OWN + 0x425a38, 0xd0002800);
			mem.Put<u32>(OWN + 0x425a78, ELEMENTS);
			mem.Put<std::array<s16, 4>>(HEALTH, {900, 1200, 400, 600});
			mem.Put<s32>(OWN + 0x42da6c, 12345);
			mem.Put<u16>(ROOM, 0x100);
			mem.Put<u32>(OWN + 0x4203d0, PLAYER);
			mem.Put(PLAYER + 0x30, 0.6f); // looks along x, and a little more against z
			mem.Put(PLAYER + 0x38, -0.8f);
			mem.Put(PLAYER + 0x40, -1500.4f);
			mem.Put(PLAYER + 0x44, 77.0f);
			mem.Put(PLAYER + 0x48, 2500.4f);

			// The life meter, after another element of its group, one that hangs on it, and one of another group.
			mem.Put<u32>(ELEMENTS, 0x0121000d);
			mem.Put<u32>(ELEMENTS + 4, 0x02ff0001);
			mem.Put<std::array<u8, 4>>(ELEMENTS + 0x1b0, {0x0d, 0, 0x21, 0});
			mem.Put<u32>(ELEMENTS + 0x1b0 + 4, 0x00000101);
			mem.Put<u32>(ELEMENTS + 0x1b0 + 0x90, ELEMENTS + 0x510);
			mem.Put<std::array<u8, 4>>(ELEMENTS + 0x360, {0x0d, 0, 0x22, 0});
			mem.Put<u32>(ELEMENTS + 0x360 + 4, 0x02ff0001);
			mem.Put<std::array<u8, 4>>(ELEMENTS + 0x510, {0x0d, 0, 0x21, 0});
			mem.Put<u32>(ELEMENTS + 0x510 + 4, 0x02ff0001);

			constexpr struct
			{
				u16 number;
				s8 columns, rows;
			} SIZES[] = {{HANDGUN, 3, 2}, {TYPEWRITER_GUN, 7, 3}, {HANDGUN_AMMO, 2, 1}, {GRENADE, 1, 2}, {SPRAY, 1, 2}, {0xffff, 0, 0}};
			for (u32 i = 0; i < std::size(SIZES); i++)
				mem.Put(OWN + 0x326de8 + i * 0x58, std::array<u16, 3>{SIZES[i].number, 0, static_cast<u16>(SIZES[i].columns | SIZES[i].rows << 8)});
			constexpr std::array<u16, 11> WEAPONS[] = {{HANDGUN, 0x200, 0, HANDGUN_AMMO, 10, 13, 16, 19, 22, 25, 0},
				{TYPEWRITER_GUN, 0xc00, 0, 0x6a, 20, 25, 30, 35, 40, 50, 0x8000}, {GRENADE, 0x1300, 0, 0xff, 1, 1, 1, 0, 0, 0, 0}};
			for (u32 i = 0; i < std::size(WEAPONS); i++)
				mem.Put(OWN + 0x3a99c0 + i * 22, WEAPONS[i]);

			mem.Put<u32>(OWN + 0x32a7b8, 0x00329600);
			mem.Put<u16>(OWN + 0x32a7bc, 3);
			mem.Put<u8>(0x329600, 1);
			mem.Put<u8>(0x329600 + 24, 1);
			mem.Put<u32>(OWN + 0x32a7c0, 0x00329900);
			mem.Put<u16>(OWN + 0x32a7c4, 0x30);
			for (u32 i = 0; i < 0x30; i++)
				mem.Put<u8>(0x329900 + i * 12, 1);
			mem.Put<u32>(OWN + 0x45621c, SAVED_ROOMS);

			mem.Put<u32>(OWN + 0x3ce15c, ITEMS);
			mem.Put<u32>(OWN + 0x3ce154, ITEMS + 14);
			PutItem(mem, 0, HANDGUN_AMMO, 30, 0, 7, 0);
			PutItem(mem, 1, HANDGUN, 1, 8, 2, 1, 0, 1, 0x1000);
			PutItem(mem, 3, HANDGUN_AMMO, 12, 0, 7, 2);
			return mem;
		}

		std::vector<Picture> DrawItems(const std::vector<u8>& models, GuestMemory mem) const;
		std::vector<Picture> DrawItems(const std::vector<u8>& models) const { return DrawItems(models, Playing()); }
	};
	INSTANTIATE_TEST_SUITE_P(Discs, ResidentEvil4, testing::ValuesIn(EDITIONS), [](const auto& info) { return info.param.name; });

	struct InCase
	{
		u32 number, count, column, row, turn;
		bool operator==(const InCase&) const = default;
	};

	std::vector<InCase> CaseOf(const Frame& f)
	{
		std::vector<InCase> items;
		for (s32 i = 0; i < f[Weapons]; i++)
		{
			const u32 v = f[Points + i];
			items.push_back({v & 0xff, v >> CASE_COUNT & CASE_COUNT_MAX, v >> CASE_LEFT & 15, v >> CASE_TOP & 7, v >> CASE_TURN});
		}
		return items;
	}
} // namespace

TEST_P(ResidentEvil4, ReadsHealthWeaponMoneyAndPlace)
{
	const Frame f = Playing().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 900);
	EXPECT_EQ(f[Capacity], 1200);
	EXPECT_EQ(f[PartnerCapacity], 0);
	EXPECT_EQ(f[Money], 12345);
	EXPECT_EQ(f[Selected], 1);
	EXPECT_EQ(f[Clip], 8);
	EXPECT_EQ(f[Magazine], 13); // at the second level
	EXPECT_EQ(f[Reserve], 42);
	EXPECT_EQ(f[East], -1500);
	EXPECT_EQ(f[North], -2500);
	EXPECT_EQ(f[Height], 77);
	EXPECT_EQ(f[Facing], 37);
	EXPECT_EQ(f[CaseColumns], 10);
	EXPECT_EQ(f[CaseRows], 6);
	EXPECT_EQ(CaseOf(f), (std::vector<InCase>{{HANDGUN_AMMO, 30, 3, 0, 0}, {HANDGUN, 8, 0, 0, 0}, {HANDGUN_AMMO, 12, 3, 1, 0}}));
}

TEST_P(ResidentEvil4, HealthAboveTheMostIsTheMost)
{
	GuestMemory mem = Playing();
	mem.Put<s16>(HEALTH, 2400);
	EXPECT_EQ(mem.Read(GAME)[Health], 1200);
}

TEST_P(ResidentEvil4, HasAGaugeForAshleyOnlyWhileSheIsWithHim)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(OWN + 0x4203d4, PARTNER);
	mem.Put<u8>(PARTNER + 0x11c, 3);
	EXPECT_EQ(mem.Read(GAME)[PartnerHealth], 400);
	EXPECT_EQ(mem.Read(GAME)[PartnerCapacity], 600);
	mem.Put<s16>(HEALTH + 4, -5);
	EXPECT_EQ(mem.Read(GAME)[PartnerHealth], 0);
	EXPECT_EQ(mem.Read(GAME)[PartnerCapacity], 600);
	mem.Put<u8>(PARTNER + 0x11c, 2);
	EXPECT_EQ(mem.Read(GAME)[PartnerCapacity], 0);
}

TEST_P(ResidentEvil4, TurnsAndLeavesOutItemsAsTheCaseHasThem)
{
	GuestMemory mem = Playing();
	PutItem(mem, 4, HANDGUN, 1, 3, 15, 8, 5); // two columns and three rows
	PutItem(mem, 5, SPRAY, 1, 0, 18, 9, 4); // turned over, in the last column and the last two rows
	PutItem(mem, 6, SPRAY, 1, 0, 0, 5, 0, 0); // not in the case
	PutItem(mem, 7, SPRAY, 1, 0, 20, 9); // past the right edge
	PutItem(mem, 8, SPRAY, 1, 0, 18, 10); // half a square down
	PutItem(mem, 9, SPRAY, 1, 0, 18, 11); // past the lower edge
	PutItem(mem, 10, 0x77, 1, 0, 4, 9); // nothing the case knows
	PutItem(mem, 11, SPRAY, 1, 0, 4, 9);
	mem.Put<u8>(ITEMS + 11 * 14 + 5, 1); // of someone else
	PutItem(mem, 12, SPRAY, 1, 0, 4, 9);
	mem.Put<u8>(ITEMS + 12 * 14 + 4, 0); // used up
	PutItem(mem, 13, SPRAY, 1, 0, -2, 1); // past the left edge
	PutItem(mem, 14, SPRAY, 1, 0, 4, -1); // past the upper edge
	const std::vector<InCase> items = CaseOf(mem.Read(GAME));
	ASSERT_EQ(items.size(), 5u);
	EXPECT_EQ(items[3], (InCase{HANDGUN, 3, 7, 3, 5}));
	EXPECT_EQ(items[4], (InCase{SPRAY, 1, 9, 4, 4}));
}

TEST_P(ResidentEvil4, KnowsEveryCaseAndNoMoreThanFits)
{
	GuestMemory mem = Playing();
	constexpr std::array<s32, 2> SIZES[] = {{10, 6}, {11, 7}, {12, 8}, {15, 8}};
	for (u8 i = 0; i < 4; i++)
	{
		mem.Put<u8>(OWN + 0x4178af, i);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ((std::array{f[CaseColumns], f[CaseRows]}), SIZES[i]);
	}
	for (u32 i = 0; i < 100; i++)
		PutItem(mem, i, SPRAY, 1, 0, static_cast<s8>(i % 15 * 2), static_cast<s8>(i / 15 * 2 + 1));
	EXPECT_EQ(mem.Read(GAME)[Weapons], static_cast<s32>(POINT_COUNT));
	ExpectRejected<u8>(mem, GAME, OWN + 0x4178af, 4, "a case of another size");
}

TEST_P(ResidentEvil4, WhatIsInHandNeedNotTakeRounds)
{
	GuestMemory mem = Playing();
	PutItem(mem, 1, GRENADE, 1, 0, 0, 1);
	PutItem(mem, 2, GRENADE, 2, 0, 2, 1);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Magazine], 0);
	EXPECT_EQ(f[Clip], 3);
	EXPECT_EQ(f[Reserve], 0);

	PutItem(mem, 1, TYPEWRITER_GUN, 1, 50, 6, 8, 0, 1, 0x6000);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Magazine], -1);
	EXPECT_EQ(CaseOf(f)[1], (InCase{TYPEWRITER_GUN, CASE_COUNT_MAX, 0, 3, 0}));

	mem.Put<u32>(OWN + 0x3ce154, 0);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Selected], -1);
	EXPECT_EQ(f[Clip], 0);
}

TEST_P(ResidentEvil4, HasNothingToShowOutsideThePlay)
{
	const GuestMemory mem = Playing();
	ExpectRejected<u32>(mem, GAME, OWN + 0x325308, 0, "before the game has started");
	ExpectRejected<u32>(mem, GAME, OWN + 0x425a38, 0x2800, "no gauges yet");
	ExpectRejected<u32>(mem, GAME, OWN + 0x425a58, 0x40002800, "a film");
	ExpectRejected<u32>(mem, GAME, OWN + 0x425a58, 0xd0002800, "the options");
	ExpectRejected<s16>(mem, GAME, HEALTH, 0, "dead");
	ExpectRejected<s16>(mem, GAME, HEALTH + 2, 0, "no health at all");
	ExpectRejected<s16>(mem, GAME, HEALTH + 2, 20000, "too much health");
	ExpectRejected<s32>(mem, GAME, OWN + 0x42da6c, -1, "debts");
	ExpectRejected<u8>(mem, GAME, OWN + 0x42da8a, 1, "played as Ashley");
	ExpectRejected<u32>(mem, GAME, OWN + 0x4203d0, 0, "nobody there");
	ExpectRejected(mem, GAME, PLAYER + 0x40, NOT_A_NUMBER, "nowhere");
	ExpectRejected(mem, GAME, PLAYER + 0x44, NOT_A_NUMBER, "at no height");
	ExpectRejected(mem, GAME, PLAYER + 0x48, 1e8f, "too far away");
	ExpectRejected(mem, GAME, PLAYER + 0x30, NOT_A_NUMBER, "looking nowhere");
	ExpectRejected<u32>(mem, GAME, OWN + 0x3ce15c, 0, "no items");
}

TEST_P(ResidentEvil4, TheMapShowsWhatTheGamesOwnMapShows)
{
	GuestMemory mem = Playing();
	SetEntered(mem, 0x102);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ((std::array{f[Scene], f[Room], f[Destination]}), (std::array{0, -1, -1})) << "he has no map yet";
	EXPECT_EQ(f[RoomsShown], 0);

	SetFlag(mem, 29);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Scene], 1);
	EXPECT_EQ(f[Room], 0);
	EXPECT_EQ(f[Merchants], 0);
	EXPECT_EQ(f[Destination], 0);
	EXPECT_EQ(f[RoomsShown], (1 << 22) - 1);
	EXPECT_EQ(f[RoomsEntered], 0b101);
	EXPECT_EQ(f[RoomsSealed], 0);
	mem.Put<u8>(0x329900 + 1 * 12, 0); // nothing is saved of a room without use, and all that follow move up
	EXPECT_EQ(mem.Read(GAME)[RoomsEntered], 0b1001);
	SetEntered(mem, 0x101);
	EXPECT_EQ(mem.Read(GAME)[RoomsEntered], 0b1101);
	mem = Playing();
	SetFlag(mem, 29);
	SetEntered(mem, 0x102);

	mem.Put<u16>(ROOM, 0x102);
	SetEntered(mem, 0x104);
	SetFlag(mem, 28);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Room], 2);
	EXPECT_EQ(f[RoomsSealed], 0b11110001);
	EXPECT_EQ(f[RoomsEntered], 0b100);
	SetFlag(mem, 11);
	EXPECT_EQ(mem.Read(GAME)[RoomsSealed], 0b111111011110001);

	mem.Put<u16>(ROOM, 0x112); // the same room later
	EXPECT_EQ(mem.Read(GAME)[Room], 2);
	mem.Put<u16>(ROOM, 0x120); // the film at the start
	f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Scene], 0);
	EXPECT_EQ(f[Room], -1);
	EXPECT_EQ(f[Destination], -1);
}

TEST_P(ResidentEvil4, TheGoalAndTheMerchantsMoveWithTheStory)
{
	GuestMemory mem = Playing();
	SetFlag(mem, 29);
	SetFlag(mem, 17);
	EXPECT_EQ(mem.Read(GAME)[Destination], 1);
	SetFlag(mem, 23);
	EXPECT_EQ(mem.Read(GAME)[Destination], 9);
	SetFlag(mem, 49);
	EXPECT_EQ(mem.Read(GAME)[Merchants], 0b1100001);
	SetFlag(mem, 25);
	EXPECT_EQ(mem.Read(GAME)[Merchants], 0b1000101);
	SetFlag(mem, 28);
	EXPECT_EQ(mem.Read(GAME)[Merchants], 0b10101);
	SetFlag(mem, 11);
	EXPECT_EQ(mem.Read(GAME)[Merchants], 0b10001101);
	SetFlag(mem, 40);
	mem.Put<u16>(ROOM, 0x201);
	EXPECT_EQ(mem.Read(GAME)[Merchants], 0x7f);
	SetFlag(mem, 88);
	EXPECT_EQ(mem.Read(GAME)[Merchants], 0xfb);
	mem.Put<u16>(ROOM, 0x400);
	EXPECT_EQ(mem.Read(GAME)[Destination], -1);
	EXPECT_EQ(mem.Read(GAME)[Merchants], 0);
}

TEST_P(ResidentEvil4, FindsTheAreaOfRoomsThatAreOnMoreThanOneMap)
{
	GuestMemory mem = Playing();
	const auto place = [&](u16 room) {
		mem.Put<u16>(ROOM, room);
		const Frame f = mem.Read(GAME);
		return std::array{f[Scene], f[Room]};
	};
	using Place = std::array<s32, 2>;
	EXPECT_EQ(place(0x400), (Place{0, -1})) << "another mode of the game";
	SetFlag(mem, 29);
	EXPECT_EQ(place(0x11f), (Place{1, 20}));
	EXPECT_EQ(place(0x118), (Place{1, 8}));
	EXPECT_EQ(place(0x11b), (Place{1, 11}));
	EXPECT_EQ(place(0x200), (Place{1, 21})) << "still on the first map";
	EXPECT_EQ(place(0x201), (Place{0, -1}));
	SetFlag(mem, 40);
	EXPECT_EQ(place(0x200), (Place{2, 0}));
	EXPECT_EQ(place(0x100), (Place{0, -1}));
	EXPECT_EQ(place(0x21a), (Place{4, 0}));
	EXPECT_EQ(place(0x21d), (Place{3, 0}));
	EXPECT_EQ(mem.Read(GAME)[RoomsShown], 0b11111111111);
	EXPECT_EQ(place(0x227), (Place{3, 7}));
	EXPECT_EQ(mem.Read(GAME)[RoomsShown], 0b11011111111) << "0x228 is the same place";
	EXPECT_EQ(place(0x228), (Place{3, 8}));
	EXPECT_EQ(mem.Read(GAME)[RoomsShown], 0b11101111111);
	EXPECT_EQ(place(0x214), (Place{2, 20}));
	EXPECT_EQ(mem.Read(GAME)[RoomsShown] >> 23, 0b1111 & ~1) << "0x217 shows only while he is in it, 0x814 only later";
	SetFlag(mem, 33);
	EXPECT_EQ(place(0x214), (Place{2, 27}));
	EXPECT_EQ(mem.Read(GAME)[RoomsShown] >> 20, 0b11110111 & ~1);
	SetFlag(mem, 47);
	EXPECT_EQ(place(0x306), (Place{7, 0}));
	mem.Put(PLAYER + 0x48, 1999.0f);
	EXPECT_EQ(place(0x306), (Place{6, 4}));
	EXPECT_EQ(place(0x333), (Place{10, 4}));
	EXPECT_EQ(place(0x310), (Place{8, 0}));
	EXPECT_EQ(mem.Read(GAME)[RoomsEntered], 1);
	EXPECT_EQ(place(0x334), (Place{8, 5}));
	EXPECT_EQ(mem.Read(GAME)[RoomsEntered], 0b110000) << "0x30f is the same place";
}

TEST_P(ResidentEvil4, AHallOnTwoMapsStaysOnOneCloseToTheBorder)
{
	GuestMemory mem = Playing();
	SetFlag(mem, 47);
	mem.Put<u16>(ROOM, 0x306);
	const auto at = [&](float z, s32 last) {
		mem.Put(PLAYER + 0x48, z);
		const Frame f = Sample(GAME, mem.Bytes(), false, last);
		EXPECT_EQ(f[Room], f[Scene] == 6 ? 4 : 0) << "the room's place in the list of that map";
		return f[Scene];
	};
	for (const s32 last : {0, 5, 8})
	{
		EXPECT_EQ(at(1999, last), 6);
		EXPECT_EQ(at(2000, last), 7);
	}
	EXPECT_EQ(at(2900, 6), 6);
	EXPECT_EQ(at(3100, 6), 7);
	EXPECT_EQ(at(1100, 7), 7);
	EXPECT_EQ(at(900, 7), 6);
}

TEST_P(ResidentEvil4, ItsLifeMeterComesBackWithoutItsList)
{
	ExpectItemsComeBackWithout(GAME, Playing().Bytes(), OWN + 0x425a78, 0);
}

TEST_P(ResidentEvil4, TakesOnlyItsLifeMeterOffTheScreen)
{
	GuestMemory mem = Playing();
	ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());
	constexpr u32 ALL = Bit(Item::Health) | Bit(Item::Weapon) | Bit(Item::Ammunition), KIND = ELEMENTS + 0x510 + 4;
	const auto kind = [&mem] {
		u32 value;
		std::memcpy(&value, &mem.Bytes()[KIND], sizeof(value));
		return value;
	};
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), Bit(Item::Health) | Bit(Item::Weapon), false)) << "the rounds go with it";
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ALL, false));
	EXPECT_EQ(kind(), 0x02ff0002u);

	// In a film the game hides the meter by a word of its own. That one must stay when the gauges go away in the middle of
	// the film and the meter gets its own value back.
	mem.Put<u32>(OWN + 0x425a58, 0x40002800);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ALL, false));
	EXPECT_EQ(kind(), 0x02ff0002u);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(kind(), 0x02ff0001u);
	EXPECT_EQ(mem.Bytes()[OWN + 0x425a58 + 3], 0x40);

	mem = Playing();
	mem.Put<u32>(KIND, 0x02ff0002); // from a state that was saved with the gauges on
	EXPECT_TRUE(AfterLoading().Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(kind(), 0x02ff0001u);

	mem = Playing();
	mem.Put<u32>(KIND, 0x02ff0003);
	EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ALL, false)) << "not the element it should be";
	EXPECT_EQ(kind(), 0x02ff0003u);
	mem = Playing();
	mem.Put<u8>(ELEMENTS + 0x510, 0xff);
	EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ALL, false)) << "no meter there";
	mem.Put<u8>(ELEMENTS + 0x510, 0x0c);
	EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ALL, false)) << "an element that is not in use";
	mem = Playing();
	mem.Put<u32>(OWN + 0x425a38, 0x2800);
	EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ALL, false)) << "no gauges yet";
	EXPECT_EQ(kind(), 0x02ff0001u);
}

namespace
{
	template <typename T>
	void Put(std::vector<u8>& data, size_t at, T value)
	{
		if (data.size() < at + sizeof(T))
			data.resize(at + sizeof(T));
		std::memcpy(&data[at], &value, sizeof(T));
	}

	/// A place in a list of a file, counted from the start of the list.
	void PutPlace(std::vector<u8>& data, size_t list, u32 index, size_t place)
	{
		Put<u32>(data, list + 16 + index * 4, static_cast<u32>(place - list));
	}

	struct Corner
	{
		s16 x, y, z, u, v;
	};

	/// A model with one part, at `joint`, and one strip of triangles. It is scaled by 2.
	size_t PutModel(std::vector<u8>& data, std::array<float, 3> joint, const std::vector<Corner>& strip, u8 texture = 0)
	{
		data.resize((data.size() + 15) / 16 * 16);
		const size_t at = data.size();
		Put<u16>(data, at, 0x30);
		Put<u32>(data, at + 4, 0x10);
		Put<u8>(data, at + 9, 1);
		Put<u16>(data, at + 10, strip.empty() ? 0 : 1);
		Put<u32>(data, at + 12, 0x20);
		Put(data, at + 0x14, joint);
		Put<std::array<u8, 4>>(data, at + 0x20, {0, texture, 0xff, 0xff});
		Put<u32>(data, at + 0x2c, 0x30);
		if (strip.empty())
			return at;
		Put<std::array<u8, 4>>(data, at + 0x30, {0, 0, 0, 1});
		Put<u32>(data, at + 0x40, 0x10000001);
		Put<u32>(data, at + 0x4c, 0x6c010000);
		Put(data, at + 0x5c, 2.0f);
		Put<u32>(data, at + 0x60, 0x10000000 | static_cast<u32>(strip.size() * 24 + 15) / 16);
		Put<u32>(data, at + 0x6c, 0x6d000000 | static_cast<u32>(strip.size() * 3) << 16);
		for (size_t i = 0; i < strip.size(); i++)
		{
			const Corner& c = strip[i];
			Put<std::array<s16, 12>>(data, at + 0x70 + i * 24, {c.x, c.y, c.z, 0, 0, 0, 127, 0, c.u, c.v, 1, s16(i > 1)});
		}
		data.resize((data.size() + 15) / 16 * 16);
		return at;
	}

	/// Two pictures of 16 by 16: one that is all clear, and one of a single colour, the tenth of its palette.
	size_t PutTextures(std::vector<u8>& data, u32 color)
	{
		data.resize((data.size() + 15) / 16 * 16);
		const size_t at = data.size();
		Put<std::array<u32, 3>>(data, at, {0x1000, 2, 0x10});
		for (u32 i = 0; i < 2; i++)
		{
			Put<std::array<u16, 3>>(data, at + 0x10 + i * 48, {16, 16, 8});
			Put<std::array<u32, 2>>(data, at + 0x30 + i * 48, {0x70 + i * 0xe0, 0xf0 + i * 0xe0});
		}
		data.resize(at + 0x70 + 2 * 0xe0);
		std::fill_n(data.begin() + at + 0x150, 0x80, 0x99);
		Put(data, at + 0x1d0 + 17 * 4, color);
		return at;
	}

	constexpr u32 MODELS_SIZE = 0xda000;

	/// A handgun whose model fills the middle square of its three columns, and rounds that share the model of another item.
	std::vector<u8> ItemModels()
	{
		std::vector<u8> data(0x800);
		Put<u32>(data, 0, 408);
		const std::vector<Corner> square = {{-25, 50, 0, 0, 0}, {25, 50, 0, 256, 0}, {-25, 0, 0, 0, 256}, {25, 0, 0, 256, 256}};
		PutPlace(data, 0, 2 * HANDGUN, PutModel(data, {}, square, 1));
		PutPlace(data, 0, 2 * HANDGUN + 1, PutTextures(data, 0x80102040));
		PutPlace(data, 0, 0, PutModel(data, {}, square, 0));
		PutPlace(data, 0, 2 * HANDGUN_AMMO + 1, PutTextures(data, 0x80000000));
		return data;
	}

	std::vector<Picture> ResidentEvil4::DrawItems(const std::vector<u8>& models, GuestMemory mem) const
	{
		std::ranges::copy(models, mem.Bytes().begin() + MODELS);
		std::vector<Snapshot> shots = TexturesInMemory(GAME, ~DISC_PART);
		EXPECT_FALSE(NeedsGraphicsMemory(shots));
		CaptureMain(shots, mem.Bytes());
		Collector out;
		const Parts published = PublishTextures(shots, out.Sink());
		std::vector<Picture> items;
		std::ranges::copy_if(out.pictures, std::back_inserter(items), [](const Picture& p) { return p.name != "itemsizes"; });
		EXPECT_EQ(published, items.empty() ? 0 : AllParts(GAME) & ~DISC_PART);
		return items;
	}

	/// A mesh as the game looks up places in.
	size_t PutMesh(std::vector<u8>& data, const std::vector<std::array<float, 3>>& corners, const std::vector<std::array<u16, 3>>& triangles)
	{
		data.resize((data.size() + 15) / 16 * 16);
		const size_t at = data.size(), header = at + 8;
		Put<u32>(data, at + 4, 8);
		Put<std::array<u16, 10>>(data, header, {0, static_cast<u16>(corners.size()), 0, 0, 0, static_cast<u16>(triangles.size())});
		for (size_t i = 0; i < corners.size(); i++)
			Put(data, header + 20 + i * 12, corners[i]);
		for (size_t i = 0; i < triangles.size(); i++)
		{
			Put(data, header + 20 + corners.size() * 12 + i * 20, triangles[i]);
			Put<u16>(data, header + 20 + corners.size() * 12 + i * 20 + 18, 0);
		}
		return at;
	}

	std::vector<float> Numbers(const std::vector<Picture>& pictures, const std::string& name)
	{
		std::vector<float> numbers;
		for (const Picture& p : pictures)
		{
			for (size_t i = 0; p.name == name && i + 1 < p.pixels.size(); i += 2)
				numbers.push_back(std::bit_cast<float>(p.pixels[i] << 16 | (p.pixels[i + 1] & 0xffff)));
		}
		return numbers;
	}

	/// The fourth area's file: two rooms, both turned by 90 degrees. The second is out of shape: its second triangle is
	/// twice as long on the map as it should be.
	constexpr u32 AREA = 4, AREA_FILE = 1213, AREA_SECTOR = 1500, AREA_SIZE = 152768, AREA_CHECKSUM = 0x292eb1f2;

	std::vector<u8> AreaFile()
	{
		std::vector<u8> data(0x60);
		Put<u32>(data, 0, 9);
		const std::vector<Corner> square = {{0, 0, 0, 0, 0}, {1000, 0, 0, 0, 0}, {0, 0, 500, 0, 0}, {1000, 0, 500, 0, 0}};
		PutPlace(data, 0, 2, PutModel(data, {70, 0, 80}, {}));
		const std::vector<std::array<float, 3>> world = {{0, 0, 0}, {10000, 10, 0}, {10000, 20, 10000}, {0, 0, 10000}};
		const std::vector<std::array<u16, 3>> triangles = {{0, 1, 2}, {0, 2, 3}};
		for (u32 room = 0; room < 2; room++)
		{
			std::vector<std::array<float, 3>> map;
			for (const auto& [x, y, z] : world)
				map.push_back({-z / 10, 0, x / 10});
			if (room)
				map[3][0] *= 2;
			const size_t list = data.size();
			data.resize(list + 0x40);
			Put<u32>(data, list, 4);
			PutPlace(data, 0, 7 + room, list);
			PutPlace(data, list, 0, PutModel(data, {room * 3000.0f, 0, 100}, square));
			PutPlace(data, list, 1, PutModel(data, {room * 3000.0f, 0, 100}, {}));
			PutPlace(data, list, 2, PutMesh(data, map, {triangles[1], triangles[0]}));
			// With a wall, and one that has a corner too many.
			PutPlace(data, list, 3, PutMesh(data, world, {triangles[0], {0, 1, 1}, triangles[1], {0, 1, 9}}));
			data.resize((data.size() + 15) / 16 * 16);
		}
		data.resize(AREA_SIZE);
		ForceChecksum(data, AREA_CHECKSUM);
		return data;
	}

	/// A disc with that file in its archive, which starts with a list of the files.
	Disc DiscWithArea()
	{
		constexpr u32 archive = 1000, folder = 30;
		Disc disc;
		const auto name = [&disc](u32 directory, const std::string& name, u32 sector, u32 size) {
			std::vector<u8>& entry = disc.Add(directory, 2048);
			entry[0] = 48;
			Put(entry, 2, sector);
			Put(entry, 10, size);
			entry[32] = static_cast<u8>(name.size());
			std::ranges::copy(name, entry.begin() + 33);
		};
		std::vector<u8>& volume = disc.Add(16, 2048);
		std::memcpy(&volume[1], "CD001", 5);
		Put<std::array<u32, 3>>(volume, 156 + 2, {20, 0, 2048});
		name(20, "DATA", folder, 2048);
		name(folder, "BIO4DAT.AFS;1", archive, 0x5ba00000);
		std::vector<u8>& list = disc.Add(archive, 0);
		for (u32 i = 0; i < 2628; i++)
			Put<std::array<u32, 2>>(list, 8 + i * 8, {(i == AREA_FILE ? AREA_SECTOR - archive : 1000 + i) * 2048, i == AREA_FILE ? AREA_SIZE : 5});
		disc.Add(AREA_SECTOR, 0) = AreaFile();
		return disc;
	}
} // namespace

TEST_P(ResidentEvil4, DrawsTheItemsFromTheirModels)
{
	const std::vector<Picture> pictures = DrawItems(ItemModels());
	ASSERT_EQ(pictures.size(), 2u);
	EXPECT_EQ(pictures[0].name, "item4");
	EXPECT_EQ(pictures[0].width, 2 * CASE_SQUARE);
	EXPECT_EQ(std::ranges::count(pictures[0].pixels, 0u), 2 * CASE_SQUARE * CASE_SQUARE) << "all of its texture is clear";
	const Picture& gun = pictures[1];
	EXPECT_EQ(gun.name, "item35");
	EXPECT_EQ(gun.width, 3 * CASE_SQUARE);
	EXPECT_EQ(gun.height, 2 * CASE_SQUARE);
	for (int y = 0; y < gun.height; y++)
	{
		for (int x = 0; x < gun.width; x++)
		{
			// Red and blue change places, and the light from above makes it brighter.
			const bool there = x >= CASE_SQUARE && x < 2 * CASE_SQUARE && y < CASE_SQUARE;
			ASSERT_EQ(gun.pixels[y * gun.width + x], there ? 0xff492412u : 0u) << x << "," << y;
		}
	}
}

TEST_P(ResidentEvil4, TheItemsComeWithTheirSizes)
{
	GuestMemory mem = Playing();
	std::ranges::copy(ItemModels(), mem.Bytes().begin() + MODELS);
	std::vector<Snapshot> shots = TexturesInMemory(GAME, ~DISC_PART);
	CaptureMain(shots, mem.Bytes());
	Collector out;
	PublishTextures(shots, out.Sink());
	const std::vector<float> expected = {HANDGUN, 3, 2, TYPEWRITER_GUN, 7, 3, HANDGUN_AMMO, 2, 1, GRENADE, 1, 2, SPRAY, 1, 2};
	EXPECT_EQ(Numbers(out.pictures, "itemsizes"), expected);
}

TEST_P(ResidentEvil4, FindsTheItemsAfterTheRestOfTheMenu)
{
	// The European one is larger in Italian.
	const std::vector<u8> models = ItemModels();
	GuestMemory mem = Playing();
	const u32 end = MEMORY_SIZE - MODELS_SIZE + 0x800 - MENU; // the last of the items would be after the end of memory
	mem.Put<u32>(MENU + end, 408);
	for (const u32 size : {0u, 0x6c000u, end, 0x01200000u, 0xf0000000u})
	{
		mem.Put<u32>(OWN + 0x4177c4, size);
		EXPECT_TRUE(DrawItems({}, mem).empty()) << std::hex << size;
	}
	mem.Put<u32>(OWN + 0x4177c4, 0x6c000);
	std::ranges::copy(models, mem.Bytes().begin() + MENU + 0x6c000);
	EXPECT_EQ(DrawItems({}, mem).size(), 2u);
}

TEST_P(ResidentEvil4, ACornerCanBeginANewStrip)
{
	std::vector<u8> models = ItemModels();
	u32 gun;
	std::memcpy(&gun, &models[16 + 2 * HANDGUN * 4], 4);
	Put<s16>(models, gun + 0x70 + 3 * 24 + 22, 0); // the last corner makes no triangle with the two before it
	const std::vector<Picture> pictures = DrawItems(models);
	ASSERT_EQ(pictures.size(), 2u);
	const Picture& p = pictures[1];
	EXPECT_EQ(p.pixels[5 * p.width + CASE_SQUARE + 5], 0xff492412u);
	EXPECT_EQ(p.pixels[(CASE_SQUARE - 5) * p.width + 2 * CASE_SQUARE - 5], 0u);
}

TEST_P(ResidentEvil4, TheNearerPartOfAnItemCoversTheOther)
{
	std::vector<u8> models = ItemModels();
	const std::vector<Corner> two = {{-25, 50, 10, 0, 0}, {25, 50, 10, 256, 0}, {-25, 0, 10, 0, 256}, {25, 0, 10, 256, 256},
		{-25, 50, 0, 0, 0}, {25, 50, 0, 256, 0}, {-25, 0, 0, 0, 256}, {25, 0, 0, 256, 256}};
	const size_t gun = PutModel(models, {}, two, 1);
	PutPlace(models, 0, 2 * HANDGUN, gun);
	for (u32 i = 4; i < 8; i++)
	{
		Put<s16>(models, gun + 0x70 + i * 24 + 12, 0); // without light from above
		Put<s16>(models, gun + 0x70 + i * 24 + 22, i > 5); // a strip of its own
	}
	const std::vector<Picture> pictures = DrawItems(models);
	ASSERT_EQ(pictures.size(), 2u);
	EXPECT_EQ(pictures[1].pixels[20 * pictures[1].width + CASE_SQUARE + 20], 0xff492412u);
}

TEST_P(ResidentEvil4, LeavesOutAModelThatDoesNotHoldTogether)
{
	const std::vector<u8> good = ItemModels();
	u32 gun, skin;
	std::memcpy(&gun, &good[16 + 2 * HANDGUN * 4], 4);
	std::memcpy(&skin, &good[16 + (2 * HANDGUN + 1) * 4], 4);
	const auto only_the_rounds = [&](size_t at, auto value, const char* what) {
		std::vector<u8> bad = good;
		Put(bad, at, value);
		const std::vector<Picture> pictures = DrawItems(bad);
		ASSERT_EQ(pictures.size(), 1u) << what;
		EXPECT_EQ(pictures[0].name, "item4") << what;
	};
	only_the_rounds(16 + 2 * HANDGUN * 4, 0x7fffffffu, "a place outside the memory");
	only_the_rounds(gun, u16(0x31), "no model");
	only_the_rounds(gun + 4, 0xfffffff0u, "its parts are outside");
	only_the_rounds(gun + 10, u16(0xffff), "too many materials");
	only_the_rounds(gun + 0x2c, 0x00f00000u, "a strip outside");
	only_the_rounds(gun + 0x32, u8(0xff), "more parts than there are");
	only_the_rounds(gun + 0x5c, NOT_A_NUMBER, "a scale that is no number");
	only_the_rounds(gun + 0x43, u8(0x20), "a packet of another kind");
	only_the_rounds(skin, 0x2000u, "no textures");
	only_the_rounds(skin + 4, 0xffffffffu, "too many textures");
	only_the_rounds(skin + 0x40, std::array<u16, 3>{16, 5000, 8}, "a texture that is too large");
	only_the_rounds(skin + 0x44, u16(6), "a texture of another kind");
	only_the_rounds(skin + 0x60, 0x00f00000u, "pixels outside");
	std::vector<u8> none = good;
	Put<u32>(none, 0, 407);
	EXPECT_TRUE(DrawItems(none).empty());
}

TEST_P(ResidentEvil4, LeavesOutATextureThatEndsAfterTheModels)
{
	std::vector<u8> models = ItemModels();
	u32 skin;
	std::memcpy(&skin, &models[16 + (2 * HANDGUN + 1) * 4], 4);
	Put<std::array<u16, 3>>(models, skin + 0x40, {1, 1, 8}); // half a byte
	Put<u32>(models, skin + 0x60, MODELS_SIZE - 1 - skin);
	EXPECT_EQ(DrawItems(models).size(), 2u);
	Put<u32>(models, skin + 0x60, MODELS_SIZE - skin);
	EXPECT_EQ(DrawItems(models).size(), 1u);
}

/// A model can hold together and still be so large that nobody would see the end of its drawing.
TEST_P(ResidentEvil4, LeavesOutAModelThatTakesTooLong)
{
	const std::vector<Corner> square = {{-25, 50, 0, 0, 0}, {25, 50, 0, 256, 0}, {-25, 0, 0, 0, 256}, {25, 0, 0, 256, 256}};
	std::vector<Corner> sheet; // each of its 83 triangles goes from one corner of the picture to the other
	for (s16 i = 0; i < 85; i++)
		sheet.push_back({s16(i % 2 ? 75 : -75), s16(i % 4 < 2 ? 50 : -50), 0, 0, 0});
	const std::vector<Corner> points(85, Corner{}); // 83 triangles without a size

	// The gun gets a model with this many materials, and each of them draws the same strips.
	const auto is_drawn = [this](const std::vector<Corner>& strip, u16 materials, u8 strips) {
		std::vector<u8> models = ItemModels();
		std::vector<u8> one;
		PutModel(one, {}, strip, 1);
		const size_t packets = 0x40, end = one.size(), at = (models.size() + 15) / 16 * 16;
		Put<u8>(one, 0x32, strips - 1);
		for (u8 i = 1; i < strips; i++)
			one.insert(one.end(), one.begin() + packets, one.begin() + end);
		const size_t list = one.size();
		for (u16 i = 0; i < materials; i++)
		{
			Put<std::array<u8, 4>>(one, list + i * 16, {0, 1, 0xff, 0xff});
			Put<u32>(one, list + i * 16 + 12, 0x30);
		}
		Put<u16>(one, 10, materials);
		Put<u32>(one, 12, static_cast<u32>(list));
		models.resize(at);
		models.insert(models.end(), one.begin(), one.end());
		PutPlace(models, 0, 2 * HANDGUN, at);
		return DrawItems(models).size() == 2;
	};
	EXPECT_TRUE(is_drawn(square, 64, 1));
	EXPECT_FALSE(is_drawn(square, 65, 1)) << "materials";
	EXPECT_TRUE(is_drawn(points, 60, 4));
	EXPECT_FALSE(is_drawn(points, 62, 4)) << "triangles";
	EXPECT_TRUE(is_drawn(sheet, 1, 7));
	EXPECT_FALSE(is_drawn(sheet, 1, 8)) << "pixels";

	// It is the same limit for all items together.
	std::vector<u8> models = ItemModels();
	const size_t model = PutModel(models, {}, sheet, 1), skin = PutTextures(models, 0x80102040);
	GuestMemory mem = Playing();
	for (u32 item = 0; item < 64; item++)
	{
		PutPlace(models, 0, 2 * item, model);
		PutPlace(models, 0, 2 * item + 1, skin);
		mem.Put(OWN + 0x326de8 + item * 0x58, std::array<u16, 3>{static_cast<u16>(item), 0, 3 | 2 << 8});
	}
	EXPECT_EQ(DrawItems(models, std::move(mem)).size(), 7u);
}

TEST_P(ResidentEvil4, StopsAtTheNextItemWhenThePicturesAreNotWantedAnyMore)
{
	std::vector<u8> models = ItemModels();
	PutPlace(models, 0, 2 * HANDGUN_AMMO + 1, PutTextures(models, 0) + 4); // no textures
	GuestMemory mem = Playing();
	std::ranges::copy(models, mem.Bytes().begin() + MODELS);
	std::vector<Snapshot> shots = TexturesInMemory(GAME, ~DISC_PART);
	CaptureMain(shots, mem.Bytes());
	std::vector<std::string> asked;
	const auto publish = [&asked](const char* name, int, int, int, const std::vector<u32>&) {
		asked.push_back(name);
		return asked.size() < 2;
	};
	EXPECT_EQ(PublishTextures(shots, publish), 0u);
	EXPECT_EQ(asked, (std::vector<std::string>{"itemsizes", ""})) << "after the first item, which has no picture";
}

TEST_P(ResidentEvil4, SurvivesModelsOfNonsense)
{
	std::mt19937 random(4);
	const std::vector<u8> good = ItemModels();
	for (int round = 0; round < 150; round++)
	{
		std::vector<u8> bad = good;
		for (int i = 0; i < 30; i++)
			bad[4 + random() % (bad.size() - 4)] = static_cast<u8>(random());
		for (const Picture& p : DrawItems(bad))
			EXPECT_EQ(p.pixels.size(), static_cast<size_t>(p.width) * p.height);
	}
}

TEST_P(ResidentEvil4, DrawsTheMapOfAnAreaFromTheDisc)
{
	Disc disc = DiscWithArea();
	Collector out;
	ASSERT_TRUE(PublishDisc(GAME, disc.Reader(), out.Sink(), AREA));
	ASSERT_EQ(out.pictures.size(), 5u);
	EXPECT_EQ(out.pictures[0].name, "room0");
	EXPECT_EQ(out.pictures[1].name, "room1");
	const Picture& room = out.pictures[0];
	EXPECT_NEAR(room.width, 2000 / 8, 1);
	EXPECT_NEAR(room.height, 1000 / 8, 1);
	EXPECT_EQ(room.pixels[room.width * 5 + 5], 0xffffffffu);

	const std::vector<float> sheets = Numbers(out.pictures, "sheets");
	ASSERT_EQ(sheets.size(), 10u);
	EXPECT_EQ((std::vector(sheets.begin() + 5, sheets.begin() + 8)), (std::vector<float>{1, 3000, 100}));
	EXPECT_EQ(Numbers(out.pictures, "signs"), (std::vector<float>{1, 0, 70, 80}));

	// A room that is only turned has one row, and the other one a row for each triangle besides.
	const std::vector<float> ground = Numbers(out.pictures, "ground");
	ASSERT_EQ(ground.size(), 16u * 4);
	const auto on_map = [&ground](int row, float x, float z) {
		const float* g = &ground[row * 16 + 10];
		return std::array{std::round(g[0] * x + g[1] * z + g[2]), std::round(g[3] * x + g[4] * z + g[5])};
	};
	using Place = std::array<float, 2>;
	EXPECT_EQ(ground[0], 0);
	EXPECT_EQ(on_map(0, 10000, 5000), (Place{-500, 1100}));
	EXPECT_EQ((std::vector(ground.begin() + 16, ground.begin() + 26)), (std::vector<float>{1, 0, 0, 0, 10000, 10, 0, 10000, 20, 10000}));
	EXPECT_EQ(on_map(1, 10000, 5000), (Place{2500, 1100}));
	EXPECT_EQ(on_map(2, 0, 10000), (Place{1000, 100}));
	EXPECT_EQ(on_map(2, 10000, 10000), (Place{2000, 1100}));
	EXPECT_EQ(on_map(3, 0, 10000), (Place{2000, 100}));
}

TEST_P(ResidentEvil4, ReadsNoMapWithoutAnAreaOrFromAnotherDisc)
{
	Disc disc = DiscWithArea();
	Collector out;
	EXPECT_TRUE(PublishDisc(GAME, disc.Reader(), out.Sink(), 0));
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), out.Sink(), 26));
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), out.Sink(), -1));
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), out.Sink(), 5));
	disc.At(AREA_SECTOR)[1000] ^= 1;
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), out.Sink(), AREA));
	EXPECT_TRUE(out.pictures.empty());
	Collector one;
	one.limit = 1;
	disc.At(AREA_SECTOR)[1000] ^= 1;
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), one.Sink(), AREA));
	EXPECT_EQ(one.pictures.size(), 1u) << "it stops when nobody wants the map any more";
	disc.At(30)[33] = 'C';
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), one.Sink(), AREA)) << "no archive";
}

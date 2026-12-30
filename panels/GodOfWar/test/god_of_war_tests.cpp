// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The first God of War's panel, for each of the programs that it knows.

#include "GamePanels/GamePanelArt.h"
#include "panels/GodOfWar/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"
#include "GodOfWarTestSupport.h"

#include <array>

using namespace GamePanelTest;

namespace
{
	/// Where a program has its values, and where its display's film has the entries that count.
	struct Edition
	{
		Game game;
		u32 state, film, display, player, screen, saved, capacities, rages; // the last two are tables with a row for each level
		u32 entries, places; // where the entries start in the film, and the number of the blade's place
	};
	constexpr Edition US = {Game::GodOfWar, 0x29e560, 0x29c838, 0x29cb94, 0x29cd58, 0x29cc6c, 0x302cc0, 0x3028f4, 0x302974, 0x3e570, 0x194c};
	// The film in English, and the one that is loaded for Spanish.
	constexpr Edition EUROPE = {Game::GodOfWarEurope, 0x29f3a8, 0x29d478, 0x29d974, 0x29db9c, 0x29da74, 0x304d40, 0x304974, 0x3049f4, 0x3d864, 0x192c};
	constexpr Edition EUROPE_IN_SPANISH = {Game::GodOfWarEurope, 0x29f3a8, 0x29d478, 0x29d974, 0x29db9c, 0x29da74, 0x304d40, 0x304974, 0x3049f4, 0x3e690, 0x191e};

	constexpr u32 DISPLAY = 0x0076d608, KRATOS = 0x00700000, BODY = 0x00790000;
	constexpr u32 SCREEN = 0x00780000, FILM_AT = 0x01ef02c0, COLOURS = 0x01f600f8, NAMES = 0x01f80000;
	constexpr u32 IN_THE_METER = Bit(Item::Health) | Bit(Item::Magic) | Bit(Item::Money), ALL = IN_THE_METER | Bit(Item::Rage);

	using Three = std::array<s32, RELIC_SIZE>;

	Three RelicOf(const Frame& f, u32 index)
	{
		Three relic;
		std::copy_n(&f[Points + index * RELIC_SIZE], RELIC_SIZE, relic.begin());
		return relic;
	}

	class GodOfWar : public testing::TestWithParam<const Edition*>
	{
	protected:
		const Edition& p = *GetParam();
		const Game GAME = p.game;

		// Where the game keeps them.
		const u32 STATE = p.state, FILM = p.film, MAGIC = p.saved + 0x5c, RAGE = p.saved + 0x60, ORBS = p.saved + 0x68;
		const u32 POSEIDONS_ORBS = p.saved + 0x6a, BLADES_ORBS = p.saved + 0x74, MAGIC_LEVEL = p.saved + 0x77, POSEIDONS_LEVEL = p.saved + 0x78;
		const u32 BLADES_LEVEL = p.saved + 0x7d, MAGIC_IN_HAND = p.saved + 0x7e, EYES = p.saved + 0x7f, ITEMS = p.saved + 0x82;
		const u32 METER = FILM_AT + p.entries + 0x44c, HELMET = FILM_AT + p.entries + 0x488;

		GuestMemory Playing() const
		{
			GuestMemory mem;
			mem.Put<u32>(STATE, 11);
			mem.Put<u32>(p.display, DISPLAY);
			mem.Put<u32>(p.player, KRATOS);
			mem.Put<u32>(KRATOS, BODY);
			mem.Put<u32>(KRATOS + 0xc, 0x40);
			for (const u32 body : {BODY, 0u}) // a missing pointer must not pass for one to the start of memory
			{
				mem.Put(body + 0x178, 112.6f);
				mem.Put(body + 0x17c, 125.0f);
			}
			for (int level = 1; level <= 6; level++) // the last is no level of the game's
				mem.Put(p.capacities + level * 4, 75.0f + 25 * level);
			mem.Put(MAGIC, 70.2f);
			mem.Put<u8>(MAGIC_LEVEL, 1);
			mem.Put(RAGE, 64.4f);
			for (int level = 1; level <= 5; level++)
				mem.Put<u32>(p.rages + level * 80, 1);
			mem.Put<u16>(ORBS, 1234);
			mem.Put<u16>(BLADES_ORBS, 300);
			mem.Put<u16>(POSEIDONS_ORBS, 150);
			mem.Put<u8>(POSEIDONS_LEVEL, 1);
			mem.Put<u8>(BLADES_LEVEL, 2);
			mem.Put<u8>(MAGIC_IN_HAND, 4);
			mem.Put<u8>(EYES, 8);
			mem.Put<u8>(EYES + 1, 3);
			mem.Put<u8>(EYES + 2, 1);
			mem.Put<u16>(ITEMS, 0x260c);
			return mem;
		}

		GuestMemory WithDisplay(u32 without = 0) const
		{
			GuestMemory mem = Playing();
			mem.Put(p.screen, SCREEN);
			mem.Put<u32>(SCREEN, 0xc0de1111);
			mem.Put(SCREEN + 0x18, FILM_AT - 0xc);
			mem.Put<u32>(FILM_AT, 0x21);
			mem.Put<u32>(FILM_AT + 4, 0x1e000004);
			mem.Put<u32>(FILM_AT + 8, 0x25803200);
			mem.Put(FILM_AT + 0x44, FILM_AT + p.entries);
			mem.Put(FILM_AT + 0x54, COLOURS);
			mem.Put(FILM_AT + 0x5c, NAMES);
			mem.Put<u32>(COLOURS + 22 * 8, 0x01000100);
			mem.Put<u32>(COLOURS + 22 * 8 + 4, 0x00000100);
			std::memcpy(&mem.Bytes()[NAMES + 0x1b0], "MainMeter\0CoolMeter", 20);
			mem.Put<u32>(METER, p.places | ((without & IN_THE_METER) == IN_THE_METER ? 22 << 16 : 0));
			mem.Put<u16>(METER + 4, 0x1b0);
			mem.Put<u32>(HELMET, (p.places + 3) | (without & Bit(Item::Rage) ? 22 << 16 : 0));
			mem.Put<u16>(HELMET + 4, 0x1ba);
			return mem;
		}
	};
	INSTANTIATE_TEST_SUITE_P(Discs, GodOfWar, testing::Values(&US, &EUROPE, &EUROPE_IN_SPANISH),
		[](const auto& info) { return info.param == &US ? "UnitedStates" : info.param == &EUROPE ? "Europe" : "EuropeInSpanish"; });
} // namespace

TEST_P(GodOfWar, ReadsWhatThePlayerHas)
{
	const Frame f = Playing().Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 113);
	EXPECT_EQ(f[Capacity], 125);
	EXPECT_EQ(f[Magic], 70);
	EXPECT_EQ(f[MagicCap], 100);
	EXPECT_EQ(f[Rage], 64);
	EXPECT_EQ(f[Money], 1234);
	EXPECT_EQ(f[Eyes], 8);
	EXPECT_EQ(f[Feathers], 3);
	EXPECT_EQ(f[Keys], 1);
	EXPECT_EQ(f[Trident], 0);
	EXPECT_EQ(f[Weapons], static_cast<s32>(RELIC_COUNT));
	EXPECT_EQ(f[Selected], 0);
	EXPECT_EQ(f[Spell], 2);
	EXPECT_EQ(RelicOf(f, 0), (Three{3, 3450, 3750}));
	EXPECT_EQ(RelicOf(f, 1), (Three{2, 4350, 4500}));
	EXPECT_EQ(RelicOf(f, 2), (Three{1, 3000, 3000}));
	for (u32 i = 3; i < RELIC_COUNT; i++)
		EXPECT_EQ(RelicOf(f, i), Three{}) << i;
}

TEST_P(GodOfWar, NothingShowsOutsideOfPlay)
{
	const GuestMemory good = Playing();
	for (const u32 state : {0u, 4u, 10u, 12u, 13u, 14u, 15u})
		ExpectRejected(good, GAME, STATE, state, "title, menus, death, saving");
	ExpectRejected<u32>(good, GAME, FILM, 11, "a film plays");
	for (const u32 pointer : {p.display, p.player, KRATOS})
	{
		for (const u32 wild : {0u, 3u, 0xfffffffcu})
			ExpectRejected(good, GAME, pointer, wild, "bad pointer");
	}
	ExpectRejected(good, GAME, BODY + 0x178, 0.0f, "dead");
	ExpectRejected(good, GAME, BODY + 0x178, 126.0f, "more health than fits");
	ExpectRejected(good, GAME, BODY + 0x178, NOT_A_NUMBER, "health is not a number");
	ExpectRejected(good, GAME, BODY + 0x17c, 1001.0f, "capacity too high");
	ExpectRejected(good, GAME, MAGIC, 101.0f, "more magic than fits");
	ExpectRejected(good, GAME, MAGIC, -1.0f, "negative magic");
	ExpectRejected(good, GAME, MAGIC, NOT_A_NUMBER, "magic is not a number");
	ExpectRejected(good, GAME, p.capacities + 4, 1001.0f, "magic capacity too high");
	ExpectRejected<u8>(good, GAME, MAGIC_LEVEL, 6, "no such level of magic");
	ExpectRejected<u8>(good, GAME, BLADES_LEVEL, 6, "no such level of the blades");
	ExpectRejected<u8>(good, GAME, MAGIC_IN_HAND, 7, "no such magic");
}

TEST_P(GodOfWar, GoesOnWhileAFilmLoads)
{
	GuestMemory mem = Playing();
	const Frame before = mem.Read(GAME);
	mem.Put<u32>(FILM, 10);
	EXPECT_EQ(mem.Read(GAME), before);
}

TEST_P(GodOfWar, AtTheStart)
{
	GuestMemory mem = Playing();
	mem.Put(BODY + 0x178, 0.3f);
	mem.Put(MAGIC, 0.0f);
	mem.Put<u16>(ITEMS, 0);
	for (const u32 none : {MAGIC_LEVEL, BLADES_LEVEL, MAGIC_IN_HAND})
		mem.Put<u8>(none, 0);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 1) << "alive";
	EXPECT_EQ(f[Magic], -1) << "comes with the first magic";
	EXPECT_EQ(f[MagicCap], 0);
	EXPECT_EQ(f[Rage], -1) << "comes with the second level of the blades";
	EXPECT_EQ(f[Spell], -1);
	EXPECT_EQ(RelicOf(f, 0), (Three{1, 1200, 1500}));
	for (u32 i = 1; i < RELIC_COUNT; i++)
		EXPECT_EQ(RelicOf(f, i), Three{}) << i;
}

TEST_P(GodOfWar, WithEverything)
{
	GuestMemory mem = Playing();
	mem.Put<u16>(ITEMS, 0x277c);
	mem.Put<u8>(BLADES_LEVEL, 4);
	for (u32 level = POSEIDONS_LEVEL; level < BLADES_LEVEL; level++)
		mem.Put<u8>(level, 2);
	mem.Put<u16>(ORBS, 60000);
	mem.Put<u32>(KRATOS + 0xc, 0x60);
	mem.Put(RAGE, 101.0f);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Money], 60000);
	EXPECT_EQ(f[Rage], -1) << "out of range";
	EXPECT_EQ(f[Trident], 1);
	EXPECT_EQ(f[Selected], 4) << "the Blade of Artemis";
	EXPECT_EQ(RelicOf(f, 0), (Three{5, 0, 0}));
	for (u32 i = 1; i < RELIC_COUNT; i++)
		EXPECT_EQ(RelicOf(f, i), (Three{3, 0, 0})) << i;

	// The relics are in the order of the menu, which is not that of the game's numbers.
	constexpr s32 places[] = {-1, -1, -1, 1, 2, 3, 5};
	for (u8 spell = 0; spell < std::size(places); spell++)
	{
		mem.Put(MAGIC_IN_HAND, spell);
		EXPECT_EQ(mem.Read(GAME)[Spell], places[spell]) << int(spell);
	}

	mem.Put<u32>(DISPLAY + 0x1b8, 1);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Weapons], 0) << "the last fight";
	EXPECT_EQ(f[Selected], -1);
	EXPECT_EQ(f[Spell], -1);
	EXPECT_EQ(RelicOf(f, 0), Three{});
}

TEST_P(GodOfWar, EachRelicHasItsOwnLevelsAndCosts)
{
	struct Expected
	{
		u16 item;
		u32 level, spent; // from the start of what is saved
		std::array<s32, 2> costs;
	};
	constexpr Expected relics[] = {{0x04, 0x78, 0x6a, {1650, 4500}}, {0x08, 0x79, 0x6c, {3000, 7500}},
		{0x10, 0x7a, 0x6e, {750, 3500}}, {0x40, 0x7c, 0x72, {3750, 10000}}, {0x20, 0x7b, 0x70, {4500, 10000}}};
	for (u32 i = 0; i < std::size(relics); i++)
	{
		const Expected& relic = relics[i];
		for (int level = 0; level < 2; level++)
		{
			GuestMemory mem = Playing();
			mem.Put<u16>(ITEMS, relic.item);
			mem.Put<u16>(POSEIDONS_ORBS, 0);
			mem.Put<u8>(POSEIDONS_LEVEL, 0);
			mem.Put<u8>(p.saved + relic.level, level);
			mem.Put<u16>(p.saved + relic.spent, 700);
			const Frame f = mem.Read(GAME);
			for (u32 j = 0; j < std::size(relics); j++)
				EXPECT_EQ(RelicOf(f, 1 + j), i == j ? (Three{level + 1, relic.costs[level] - 700, relic.costs[level]}) : Three{}) << i << " " << j;
		}
	}
	constexpr s32 blades[] = {1500, 2250, 3750, 9000};
	for (int level = 0; level < 4; level++)
	{
		GuestMemory mem = Playing();
		mem.Put<u8>(BLADES_LEVEL, level);
		EXPECT_EQ(RelicOf(mem.Read(GAME), 0), (Three{level + 1, blades[level] - 300, blades[level]}));
	}
	GuestMemory mem = Playing();
	mem.Put<u16>(BLADES_ORBS, 60000);
	EXPECT_EQ(RelicOf(mem.Read(GAME), 0), (Three{3, 0, 3750})) << "never below 0";
}

TEST_P(GodOfWar, TheDisplayLeavesTheScreen)
{
	ExpectTheReaderDoesNotNotice(GAME, WithDisplay().Bytes());
	GuestMemory mem = WithDisplay();
	OwnDisplay display;
	for (const u32 items : {IN_THE_METER, u32(Bit(Item::Rage)), ALL})
	{
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), items, false));
		EXPECT_EQ(mem.Bytes(), WithDisplay(items).Bytes()) << items;
	}
	// One picture holds health, magic and orbs, so it goes only with all of them.
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ALL & ~Bit(Item::Money), false));
	EXPECT_EQ(mem.Bytes(), WithDisplay(Bit(Item::Rage)).Bytes());

	// It comes back in a menu too, and says by itself that it was hidden here.
	mem = WithDisplay(ALL);
	mem.Put<u32>(STATE, 12);
	EXPECT_TRUE(AfterLoading().Update(GAME, mem.Bytes(), 0, false));
	mem.Put<u32>(STATE, 11);
	EXPECT_EQ(mem.Bytes(), WithDisplay().Bytes());
}

TEST_P(GodOfWar, TheDisplayComesBackWithoutItsList)
{
	ExpectItemsComeBackWithout(GAME, WithDisplay().Bytes(), p.screen, 0);
}

TEST_P(GodOfWar, AnotherFilmIsLeftAlone)
{
	const auto expect_untouched = [&](u32 address, u32 value) {
		GuestMemory mem = WithDisplay();
		mem.Put(address, value);
		const std::vector<u8> before = mem.Bytes();
		EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ~Bit(Item::Other), false)) << std::hex << address << " " << value;
		EXPECT_FALSE(AfterLoading().Update(GAME, mem.Bytes(), 0, false)) << std::hex << address << " " << value;
		EXPECT_EQ(mem.Bytes(), before) << std::hex << address << " " << value;
	};
	// Another colour than none and the one that lets nothing through.
	expect_untouched(METER, p.places | 1 << 16);
	expect_untouched(HELMET, (p.places + 3) | 23 << 16);
	// Another picture, or none.
	for (const u32 name : {METER + 4, HELMET + 4})
	{
		for (const u32 value : {0u, 0x1b1u, 0xffffu})
			expect_untouched(name, value);
	}
	for (const u32 address : {p.screen, SCREEN, SCREEN + 0x18, FILM_AT, FILM_AT + 4, FILM_AT + 8, FILM_AT + 0x44, FILM_AT + 0x54, FILM_AT + 0x5c,
			 COLOURS + 22 * 8, COLOURS + 22 * 8 + 4})
	{
		for (const u32 value : {0u, 0x01fffff0u, 0x7ffffff0u})
			expect_untouched(address, value);
	}
}

TEST_P(GodOfWar, OnlyTheEuropeanDiscHasSeveralFilms)
{
	// The same film with its entries a little farther on.
	GuestMemory mem = WithDisplay();
	mem.Put(FILM_AT + 0x44, FILM_AT + p.entries + 0x100);
	for (const u32 at : {METER, HELMET})
	{
		u64 entry;
		std::memcpy(&entry, &mem.Bytes()[at], sizeof(entry));
		mem.Put(at + 0x100, entry);
	}
	EXPECT_EQ(OwnDisplay().Update(GAME, mem.Bytes(), ALL, false), &p != &US);
}

TEST_P(GodOfWar, FindsItsTwoPicturesOnTheDisc)
{
	// An entry has the name, the size and the place.
	constexpr u32 entry = 24, level = 2, sector = 4321;
	std::vector<u8> list(4 * entry);
	const char* names[] = {"R_PERM.WAD", "ATHN03A.VPK", "ATHN03A.WAD", "ATHN03B.WAD"};
	for (u32 i = 0; i < std::size(names); i++)
	{
		std::strcpy(reinterpret_cast<char*>(&list[i * entry]), names[i]);
		PutWord(list, i * entry + 16, LEVEL_SIZE);
		PutWord(list, i * entry + 20, i == level ? sector : 100000 * i);
	}
	const std::vector<u8> good = LevelWith({{"GFX_stnBlock03a", 0x6caa8, 0xca767037, 0x29311b67}, {"GFX_decorCurly", 0x3f748, 0x1dc4e223, 0xb71f388e}});
	ExpectBothPictures(GAME, GodOfWarDisc(list, sector, good));
	ExpectNoPictures(GAME, GodOfWarDisc(list, sector + 1, good), "nothing at that place");
	std::vector<u8> changed = good;
	changed[0x3f748 + 0x30] ^= 1;
	ExpectNoPictures(GAME, GodOfWarDisc(list, sector, changed), "another picture");
	list[level * entry] = 'B';
	ExpectNoPictures(GAME, GodOfWarDisc(list, sector, good), "no such level");
}

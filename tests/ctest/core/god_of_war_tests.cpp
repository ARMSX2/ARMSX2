// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The first God of War's panel.

#include "GamePanels/GamePanelArt.h"
#include "GamePanels/GamePanels.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <array>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::GodOfWar;
	constexpr u32 DISPLAY = 0x0076d608, KRATOS = 0x00700000, BODY = 0x00790000;

	// Where the game keeps them.
	constexpr u32 STATE = 0x29e560, FILM = 0x29c838, MAGIC = 0x302d1c, RAGE = 0x302d20, ORBS = 0x302d28;
	constexpr u32 MAGIC_LEVEL = 0x302d37, BLADES_LEVEL = 0x302d3d, MAGIC_IN_HAND = 0x302d3e, EYES = 0x302d3f, ITEMS = 0x302d42;

	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put<u32>(STATE, 11);
		mem.Put<u32>(0x29cb94, DISPLAY);
		mem.Put<u32>(0x29cd58, KRATOS);
		mem.Put<u32>(KRATOS, BODY);
		mem.Put<u32>(KRATOS + 0xc, 0x40);
		for (const u32 body : {BODY, 0u}) // a missing pointer must not pass for one to the start of memory
		{
			mem.Put(body + 0x178, 112.6f);
			mem.Put(body + 0x17c, 125.0f);
		}
		for (int level = 1; level <= 6; level++) // the last is no level of the game's
			mem.Put(0x3028f4 + level * 4, 75.0f + 25 * level);
		mem.Put(MAGIC, 70.2f);
		mem.Put<u8>(MAGIC_LEVEL, 1);
		mem.Put(RAGE, 64.4f);
		for (int level = 1; level <= 5; level++)
			mem.Put<u32>(0x302974 + level * 80, 1);
		mem.Put<u16>(ORBS, 1234);
		mem.Put<u16>(0x302d34, 300); // into the blades
		mem.Put<u16>(0x302d2a, 150); // into Poseidon's Rage
		mem.Put<u8>(0x302d38, 1);
		mem.Put<u8>(BLADES_LEVEL, 2);
		mem.Put<u8>(MAGIC_IN_HAND, 4);
		mem.Put<u8>(EYES, 8);
		mem.Put<u8>(EYES + 1, 3);
		mem.Put<u8>(EYES + 2, 1);
		mem.Put<u16>(ITEMS, 0x260c);
		return mem;
	}

	using Three = std::array<s32, RELIC_SIZE>;

	Three RelicOf(const Frame& f, u32 index)
	{
		Three relic;
		std::copy_n(&f[Points + index * RELIC_SIZE], RELIC_SIZE, relic.begin());
		return relic;
	}
} // namespace

TEST(GamePanels, GodOfWar)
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

TEST(GamePanels, GodOfWarIsInvalidOutsideOfPlay)
{
	const GuestMemory good = Playing();
	for (const u32 state : {0u, 4u, 10u, 12u, 13u, 14u, 15u})
		ExpectRejected(good, GAME, STATE, state, "title, menus, death, saving");
	ExpectRejected<u32>(good, GAME, FILM, 11, "a film plays");
	for (const u32 pointer : {0x29cb94u, 0x29cd58u, KRATOS})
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
	ExpectRejected(good, GAME, 0x3028f8, 1001.0f, "magic capacity too high");
	ExpectRejected<u8>(good, GAME, MAGIC_LEVEL, 6, "no such level of magic");
	ExpectRejected<u8>(good, GAME, BLADES_LEVEL, 6, "no such level of the blades");
	ExpectRejected<u8>(good, GAME, MAGIC_IN_HAND, 7, "no such magic");
}

TEST(GamePanels, GodOfWarGoesOnWhileAFilmLoads)
{
	GuestMemory mem = Playing();
	const Frame before = mem.Read(GAME);
	mem.Put<u32>(FILM, 10);
	EXPECT_EQ(mem.Read(GAME), before);
}

TEST(GamePanels, GodOfWarAtTheStart)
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

TEST(GamePanels, GodOfWarWithEverything)
{
	GuestMemory mem = Playing();
	mem.Put<u16>(ITEMS, 0x277c);
	mem.Put<u8>(BLADES_LEVEL, 4);
	for (u32 level = 0x302d38; level <= 0x302d3c; level++)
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

TEST(GamePanels, GodOfWarsRelicsHaveTheirOwnLevelsAndCosts)
{
	struct Expected
	{
		u16 item;
		u32 level, spent;
		std::array<s32, 2> costs;
	};
	constexpr Expected relics[] = {{0x04, 0x302d38, 0x302d2a, {1650, 4500}}, {0x08, 0x302d39, 0x302d2c, {3000, 7500}},
		{0x10, 0x302d3a, 0x302d2e, {750, 3500}}, {0x40, 0x302d3c, 0x302d32, {3750, 10000}}, {0x20, 0x302d3b, 0x302d30, {4500, 10000}}};
	for (u32 i = 0; i < std::size(relics); i++)
	{
		const Expected& relic = relics[i];
		for (int level = 0; level < 2; level++)
		{
			GuestMemory mem = Playing();
			mem.Put<u16>(ITEMS, relic.item);
			mem.Put<u16>(0x302d2a, 0);
			mem.Put<u8>(0x302d38, 0);
			mem.Put<u8>(relic.level, level);
			mem.Put<u16>(relic.spent, 700);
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
	mem.Put<u16>(0x302d34, 60000);
	EXPECT_EQ(RelicOf(mem.Read(GAME), 0), (Three{3, 0, 3750})) << "never below 0";
}

namespace
{
	constexpr u32 SCREEN = 0x00780000, FILM_AT = 0x01ef02c0, COLOURS = 0x01f600f8;
	constexpr u32 METER = FILM_AT + 0x3e9bc, HELMET = FILM_AT + 0x3e9f8;
	constexpr u32 IN_THE_METER = Bit(Item::Health) | Bit(Item::Magic) | Bit(Item::Money);

	GuestMemory WithDisplay(u32 without = 0)
	{
		GuestMemory mem = Playing();
		mem.Put(0x29cc6c, SCREEN);
		mem.Put<u32>(SCREEN, 0xc0de1111);
		mem.Put(SCREEN + 0x18, FILM_AT - 0xc);
		mem.Put<u32>(FILM_AT, 0x21);
		mem.Put<u32>(FILM_AT + 4, 0x1e000004);
		mem.Put<u32>(FILM_AT + 8, 0x25803200);
		mem.Put<u32>(FILM_AT + 0xc, 0x3a8);
		mem.Put(FILM_AT + 0x54, COLOURS);
		mem.Put<u32>(COLOURS + 22 * 8, 0x01000100);
		mem.Put<u32>(COLOURS + 22 * 8 + 4, 0x00000100);
		mem.Put<u32>(METER, (without & IN_THE_METER) == IN_THE_METER ? 0x0016194c : 0x0000194c);
		mem.Put<u32>(HELMET, without & Bit(Item::Rage) ? 0x0016194f : 0x0000194f);
		return mem;
	}
} // namespace

TEST(GamePanels, GodOfWarsDisplayLeavesTheScreen)
{
	constexpr u32 all = IN_THE_METER | Bit(Item::Rage);
	ExpectTheReaderDoesNotNotice(GAME, WithDisplay().Bytes());
	GuestMemory mem = WithDisplay();
	OwnDisplay display;
	for (const u32 items : {IN_THE_METER, u32(Bit(Item::Rage)), all})
	{
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), items, false));
		EXPECT_EQ(mem.Bytes(), WithDisplay(items).Bytes()) << items;
	}
	// One picture holds health, magic and orbs, so it goes only with all of them.
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), all & ~Bit(Item::Money), false));
	EXPECT_EQ(mem.Bytes(), WithDisplay(Bit(Item::Rage)).Bytes());

	// It comes back in a menu too, and says by itself that it was hidden here.
	mem = WithDisplay(all);
	mem.Put<u32>(STATE, 12);
	EXPECT_TRUE(AfterLoading().Update(GAME, mem.Bytes(), 0, false));
	mem.Put<u32>(STATE, 11);
	EXPECT_EQ(mem.Bytes(), WithDisplay().Bytes());
}

TEST(GamePanels, GodOfWarsDisplayComesBackWithoutItsList)
{
	ExpectItemsComeBackWithout(GAME, WithDisplay().Bytes(), 0x29cc6c, 0);
}

TEST(GamePanels, GodOfWarsDisplayIsLeftAloneOnADiscWithAnotherFilm)
{
	const auto expect_untouched = [](u32 address, u32 value) {
		GuestMemory mem = WithDisplay();
		mem.Put(address, value);
		const std::vector<u8> before = mem.Bytes();
		EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ~Bit(Item::Other), false)) << std::hex << address << " " << value;
		EXPECT_FALSE(AfterLoading().Update(GAME, mem.Bytes(), 0, false)) << std::hex << address << " " << value;
		EXPECT_EQ(mem.Bytes(), before) << std::hex << address << " " << value;
	};
	// The right half alone is not enough, and neither is the number of the colour.
	for (const u32 word : {METER, HELMET})
	{
		for (const u32 value : {0u, 0x00000001u, 0x0000ffffu, 0xffff0000u, 0x00160000u, 0x0016ffffu, 0x01ef3b08u})
			expect_untouched(word, value);
	}
	expect_untouched(METER, 0x0001194c);
	expect_untouched(HELMET, 0x0017194f);
	for (const u32 address : {0x29cc6cu, SCREEN, SCREEN + 0x18, FILM_AT, FILM_AT + 4, FILM_AT + 8, FILM_AT + 0xc, FILM_AT + 0x54,
			 COLOURS + 22 * 8, COLOURS + 22 * 8 + 4})
	{
		for (const u32 value : {0u, 0x01fffff0u, 0x7ffffff0u})
			expect_untouched(address, value);
	}
}

TEST(GamePanelArt, ReadsTwoPicturesFromTheDiscForGodOfWar)
{
	Disc disc;
	const std::vector<u8> pixels = LinearPixels(128, 64, 4), palette = LinearPalette(4);
	const auto add = [&](u32 sector, u32 pixels_at, u32 palette_at, u32 crc) {
		std::vector<u8>& file = disc.Add(sector, 0x1800);
		std::copy(pixels.begin(), pixels.end(), file.begin() + pixels_at);
		std::copy(palette.begin(), palette.end(), file.begin() + palette_at);
		ForceChecksum(file, crc);
	};
	add(1303558, 728, 4888, 0x0517763d);
	add(1303467, 1912, 6072, 0xebd8002f);
	Collector out;
	ASSERT_TRUE(PublishDisc(GAME, disc.Reader(), out.Sink()));
	ASSERT_EQ(out.pictures.size(), 2u);
	EXPECT_EQ(out.pictures[0].name, "stone");
	EXPECT_EQ(out.pictures[1].name, "frieze");
	for (const Picture& picture : out.pictures)
		ExpectMadeUpPicture(picture, 128, 64, 4);
}

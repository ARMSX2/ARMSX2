// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Shadow of the Colossus' panel.

#include "GamePanels/GamePanels.h"
#include "GamePanels/GuestMemory.h"
#include "GamePanelTestSupport.h"

#include <cmath>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::Colossus;
	constexpr u32 WANDER = 0x01ddd000, HORSE = 0x01ce7000, GIANT = 0x01c83000, MIND = 0x01ef9000, STATE = 0x01efd000;
	constexpr u32 LINKS = 0x21b900, TABLE = 0x0156a580, LIMITS = 0x012d9ba0, FLAGS = 0x012d9b50;
	constexpr u32 REASONS = 0x1465bfc;
	constexpr u32 PLAYERS = 0x1465940, HORSES = 0x1465944, GIANTS = 0x1465948;

	void PutCharacter(GuestMemory& mem, u32 group, u16 link, u32 object, s16 kind, float x, float y, float z)
	{
		mem.Put(group, link);
		mem.Put(LINKS + link * 24, object);
		mem.Put<u32>(object + 4, 0x1206dd8);
		mem.Put(object + 0x400, kind);
		mem.Put(object + 0xa0, x);
		mem.Put(object + 0xa4, y);
		mem.Put(object + 0xa8, z);
	}

	void PutFlag(GuestMemory& mem, u32 number, bool set)
	{
		u8& byte = mem.Bytes()[FLAGS + number / 8];
		byte = set ? byte | 1 << (number % 8) : byte & ~(1 << (number % 8));
	}

	/// The numbers of the flags of colossus i: whether it is still alive, and whether the player has met it.
	constexpr u32 Alive(u32 i) { return 40 + (i * 5) % 16; }
	constexpr u32 Met(u32 i) { return 66 + i; }

	/// The player faces south, 100 m from his horse, with the second colossus half beaten.
	GuestMemory Fighting()
	{
		GuestMemory mem;
		mem.Put<u32>(0x1333540, 0x32666678);
		PutCharacter(mem, PLAYERS, 0x12af, WANDER, 2, -400.0f, 50.0f, -700.0f);
		PutCharacter(mem, HORSES, 0x182e, HORSE, 3, -400.0f, 0.0f, -600.0f);
		PutCharacter(mem, GIANTS, 0x0f00, GIANT, 4, -420.0f, 0.0f, -720.0f);
		mem.Put(WANDER + 0x50c, 1.0f);
		mem.Put(WANDER + 0x9e0, WANDER); // on his own feet
		mem.Put(0x12de264, 70.25f);
		mem.Put(0x12de260, 33.0f);
		mem.Put(0x1465bb0, LIMITS);
		mem.Put(LIMITS + 44, 104.0f);
		mem.Put(LIMITS + 48, 108.0f);
		mem.Put<u32>(0x1466eb0, 4);
		mem.Put<u32>(0x156b44c, 16);
		mem.Put(0x156b450, TABLE);
		for (u32 i = 0; i < 16; i++)
		{
			const u32 colossus = TABLE + i * 0xec;
			mem.Put(colossus + 0x18, Alive(i));
			mem.Put(colossus + 0x1c, Met(i));
			mem.Put(colossus + 0x44, 100.0f * i);
			mem.Put(colossus + 0x4c, -50.0f * i - 10);
			PutFlag(mem, Alive(i), i != 0);
		}
		PutFlag(mem, Met(0), true);
		PutFlag(mem, Met(1), true);
		mem.Put<u32>(0x12d9bc0, 1);
		mem.Put(GIANT + 0x1220, MIND);
		mem.Put(MIND, STATE);
		mem.Put(STATE + 0x40, 220.0f);
		mem.Put(STATE + 0x44, 106.4f);
		return mem;
	}
} // namespace

TEST(GamePanels, ColossusReadsAFight)
{
	const Frame f = Fighting().Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 71);
	EXPECT_EQ(f[Capacity], 104);
	EXPECT_EQ(f[Stamina], 33);
	EXPECT_EQ(f[StaminaCap], 108);
	EXPECT_EQ(f[Selected], 4);
	EXPECT_EQ(f[East], 4000);
	EXPECT_EQ(f[North], 7460) << "50 metres up is 46 metres farther north on the map";
	EXPECT_EQ(std::abs(f[Facing]), 180);
	EXPECT_EQ(f[Foe], 2);
	EXPECT_EQ(f[FoeHealth], 107);
	EXPECT_EQ(f[FoeCapacity], 220);
}

TEST(GamePanels, ColossusFacesTheWayTheGameTurnsHim)
{
	GuestMemory mem = Fighting();
	const auto turned = [&](float y, float w) {
		mem.Put(WANDER + 0x504, y);
		mem.Put(WANDER + 0x50c, w);
		return mem.Read(GAME)[Facing];
	};
	const float half = std::sqrt(0.5f);
	EXPECT_EQ(turned(half, half), 90);
	EXPECT_EQ(turned(-half, half), -90);
	EXPECT_EQ(turned(1, 0), 0);
	EXPECT_EQ(turned(-0.323f, -0.946f), 142);
	EXPECT_EQ(turned(3, 0), 0) << "not a rotation";
	EXPECT_EQ(turned(NOT_A_NUMBER, 0), 0);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
}

TEST(GamePanels, ColossusReadsHowStrongAStabWouldBe)
{
	GuestMemory mem = Fighting();
	EXPECT_EQ(mem.Read(GAME)[ColossusCharge], 0) << "neither the sword is up nor the bow drawn";
	const auto at = [&](float power) {
		mem.Put(0x12de268, power);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[ColossusStab], 0);
		return f[ColossusCharge];
	};
	EXPECT_EQ(at(0.02f), 1) << "it has begun";
	EXPECT_EQ(at(39.875f), 399);
	EXPECT_EQ(at(100.0f), 1000);
	EXPECT_EQ(at(101.5f), 1000) << "the game takes the rest off a moment later";
	EXPECT_EQ(at(-1.0f), 0);
	EXPECT_EQ(at(NOT_A_NUMBER), 0);
}

TEST(GamePanels, ColossusFlashesForAStab)
{
	constexpr u32 clock = 0x1465808, strength = 0x12f2994, began = 0x12f2998;
	GuestMemory mem = Fighting();
	mem.Put(strength, 0.399f);
	mem.Put(began, 522.0f);
	const auto at = [&](float now) {
		mem.Put(clock, now);
		return mem.Read(GAME);
	};
	Frame f = at(522.25f);
	EXPECT_EQ(f[ColossusStab], 399);
	EXPECT_EQ(f[ColossusFlash], 1000);
	EXPECT_EQ(f[ColossusCharge], 0);
	EXPECT_EQ(at(522.0f)[ColossusStab], 399) << "it begins dark";
	EXPECT_EQ(at(522.0f)[ColossusFlash], 0);
	EXPECT_NEAR(at(522.0625f)[ColossusFlash], 383, 1);
	EXPECT_NEAR(at(522.4375f)[ColossusFlash], 383, 1);

	const auto none = [&](const char* what) {
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1) << what;
		EXPECT_EQ(f[ColossusStab], 0) << what;
		EXPECT_EQ(f[ColossusFlash], 0) << what;
	};
	for (const float now : {521.9f, 522.5f, 600.0f, NOT_A_NUMBER})
	{
		mem.Put(clock, now);
		none("it is over, or of another time");
	}
	mem.Put(clock, 522.25f);
	for (const float wrong : {0.0f, -0.5f, 1.5f, NOT_A_NUMBER})
	{
		mem.Put(strength, wrong);
		none("no strength");
	}
}

TEST(GamePanels, ColossusFindsTheHorse)
{
	GuestMemory mem = Fighting();
	Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Nearby], 1);
	EXPECT_EQ(PointX(f[Points]), 4000);
	EXPECT_EQ(PointY(f[Points]), 6000);
	EXPECT_EQ(f[HorseAway], 112) << "100 metres away and 50 down, but 146 on the map";
	EXPECT_EQ(f[Vehicle], 0);

	mem.Put(WANDER + 0x9e0, HORSE);
	EXPECT_EQ(mem.Read(GAME)[Vehicle], 1);

	for (const u32 wrong : {0u, 2u, 0x01fff400u, 0xfffffff0u})
	{
		mem.Put(LINKS + 0x182e * 24, wrong);
		f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Nearby], 0) << wrong;
		EXPECT_EQ(f[Points], 0);
		EXPECT_EQ(f[Vehicle], 0);
		EXPECT_EQ(f[HorseAway], 0);
	}
}

TEST(GamePanels, ColossusPassesOverObjectsThatAreGoing)
{
	GuestMemory mem = Fighting();
	// One link that is being taken out and one object that is being deleted come before the horse.
	mem.Put<u16>(HORSES, 7);
	mem.Put(LINKS + 7 * 24, GIANT);
	mem.Put<u8>(LINKS + 7 * 24 + 12, 1);
	mem.Put<u16>(LINKS + 7 * 24 + 14, 8);
	mem.Put<u32>(LINKS + 8 * 24, 0x01000000);
	mem.Put<u16>(0x01000000 + 10, 1);
	mem.Put<u16>(LINKS + 8 * 24 + 14, 0x182e);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 1);

	// A ring without an end.
	mem.Put<u16>(LINKS + 8 * 24 + 14, 7);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 0);
	mem.Put<u16>(HORSES, 0xffff);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 0);
	// Link 0 ends a list, whatever it has.
	mem.Put(LINKS, HORSE);
	mem.Put<u16>(HORSES, 0);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 0);
}

TEST(GamePanels, ColossusShowsTheBeatenOnesOnly)
{
	GuestMemory mem = Fighting();
	PutFlag(mem, Alive(3), false);
	PutFlag(mem, Alive(15), false);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Beaten], 0x8009);
	EXPECT_EQ(PointX(f[Points + 1 + 3]), 3000);
	EXPECT_EQ(PointY(f[Points + 1 + 3]), -1600);
	EXPECT_EQ(PointX(f[Points + 1 + 15]), 15000);
	EXPECT_EQ(f[Points + 1 + 4], 0) << "the place of one that is alive stays unknown";
}

TEST(GamePanels, ColossusKeepsQuietAboutTheNextOne)
{
	GuestMemory mem = Fighting();
	PutFlag(mem, Met(1), false);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Foe], 0);
	EXPECT_EQ(f[FoeHealth], 0);
	EXPECT_EQ(f[FoeCapacity], 0);

	PutFlag(mem, Met(1), true);
	mem.Put(TABLE + 16 * 0xec + 0x1c, Met(0)); // behind the table
	for (const u32 none : {16u, 0xffffffffu})
	{
		mem.Put(0x12d9bc0, none);
		f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Foe], 0) << none;
	}
}

TEST(GamePanels, ColossusNeedsTheFoesOwnHealth)
{
	const GuestMemory good = Fighting();
	const auto without = [&](u32 addr, auto value, const char* what) {
		GuestMemory mem = good;
		mem.Put(addr, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1) << what;
		EXPECT_EQ(f[Foe], 2) << what;
		EXPECT_EQ(f[FoeHealth], 0) << what;
		EXPECT_EQ(f[FoeCapacity], 0) << what;
	};
	without(GIANTS, u16(0), "it is not there");
	without(GIANT + 0x400, s16(3), "that is not a colossus");
	without(GIANT + 0x1220, u32(0), "no mind");
	without(GIANT + 0x1220, u32(0x01fff800), "a wild pointer");
	without(MIND, u32(0x00000040), "a wild pointer in it");
	without(STATE + 0x40, 0.0f, "nothing at most");
	without(STATE + 0x40, NOT_A_NUMBER, "not a number at most");
	without(STATE + 0x44, NOT_A_NUMBER, "not a number left");
	without(STATE + 0x44, 230.0f, "more than at most");
}

namespace
{
	constexpr u32 GAUGES = Bit(Item::Health) | Bit(Item::Stamina) | Bit(Item::Weapon) | Bit(Item::Foe);

	/// The count after one Update with it.
	u32 After(OwnDisplay& display, GuestMemory& mem, u32 items, bool hardcore = false)
	{
		display.Update(GAME, mem.Bytes(), items, hardcore);
		return Memory{mem.Bytes()}.Read(REASONS);
	}
} // namespace

TEST(GamePanels, ColossusReaderDoesNotNoticeThatTheGaugesAreGone) { ExpectTheReaderDoesNotNotice(GAME, Fighting().Bytes()); }

TEST(GamePanels, ColossusGaugesGoTogether)
{
	GuestMemory mem = Fighting();
	const std::vector<u8> before = mem.Bytes();
	OwnDisplay display;
	EXPECT_EQ(After(display, mem, GAUGES & ~Bit(Item::Foe)), 0u) << "the panel does not draw all of them";
	EXPECT_EQ(After(display, mem, ~GAUGES), 0u);
	EXPECT_EQ(mem.Bytes(), before);
	EXPECT_EQ(After(display, mem, GAUGES), 0x100u);
	EXPECT_EQ(After(display, mem, GAUGES), 0x100u);
	EXPECT_EQ(After(display, mem, GAUGES & ~Bit(Item::Health)), 0u);
	EXPECT_EQ(mem.Bytes(), before);

	EXPECT_EQ(After(display, mem, GAUGES), 0x100u);
	EXPECT_EQ(After(display, mem, GAUGES, true), 0u) << "hardcore mode";
	EXPECT_EQ(After(display, mem, GAUGES, true), 0u);
}

TEST(GamePanels, ColossusGoesOnCountingWhileTheGaugesAreGone)
{
	GuestMemory mem = Fighting();
	OwnDisplay display;
	After(display, mem, GAUGES);
	mem.Put<u32>(REASONS, 0x101); // play has stopped
	EXPECT_EQ(After(display, mem, GAUGES), 0x101u);
	EXPECT_EQ(After(display, mem, 0), 1u);
	EXPECT_EQ(After(display, mem, GAUGES), 1u) << "there is nothing to take off before play goes on";
	mem.Put<u32>(REASONS, 0);
	EXPECT_EQ(After(display, mem, GAUGES), 0x100u);

	// The game's count would have stopped at 0.
	mem.Put<u32>(REASONS, 0xff);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	EXPECT_EQ(After(display, mem, GAUGES), 0x100u);
	mem.Put<u32>(REASONS, 0xff);
	EXPECT_EQ(After(display, mem, 0), 0u);
}

TEST(GamePanels, ColossusStatesHaveTheGauges)
{
	GuestMemory mem = Fighting();
	const std::vector<u8> before = mem.Bytes();
	OwnDisplay display;
	After(display, mem, GAUGES);
	display.PutBack(GAME, mem.Bytes());
	EXPECT_EQ(mem.Bytes(), before);
	EXPECT_EQ(After(display, mem, GAUGES), 0x100u);

	// One without them can be told by the count.
	display.OnStateLoaded();
	EXPECT_EQ(After(display, mem, GAUGES), 0x100u);
	EXPECT_EQ(After(display, mem, 0), 0u);
	mem.Put<u32>(REASONS, 0x101);
	OwnDisplay other = AfterLoading();
	EXPECT_EQ(After(other, mem, 0), 1u);
}

TEST(GamePanels, ColossusLeavesAWordAloneThatIsNotTheCount)
{
	for (const u32 count : {5u, 0xfbu, 0x105u, 0xffffffffu})
	{
		GuestMemory mem = Fighting();
		mem.Put(REASONS, count);
		OwnDisplay display;
		EXPECT_EQ(After(display, mem, GAUGES), count);
		EXPECT_EQ(After(display, mem, 0), count);
	}
	GuestMemory mem = Fighting();
	mem.Put<u32>(0x1333540, 0);
	mem.Put<u32>(REASONS, 0x100);
	OwnDisplay display;
	EXPECT_EQ(After(display, mem, 0), 0x100u) << "another program";
}

TEST(GamePanels, ColossusRejects)
{
	const GuestMemory good = Fighting();
	ASSERT_EQ(good.Read(GAME)[Valid], 1);
	ExpectRejected<u32>(good, GAME, 0x1333540, 0, "that part of the program is not loaded");
	ExpectRejected<u32>(good, GAME, REASONS, 1, "the title");
	for (const u32 count : {5u, 0xfbu, 0x101u, 0x105u, 0xffffffffu})
		ExpectRejected(good, GAME, REASONS, count, "a reason not to show gauges, or no count at all");
	ExpectRejected(good, GAME, 0x1465aa8, 0.4f, "a film scene");
	ExpectRejected(good, GAME, 0x1465aa8, NOT_A_NUMBER, "not a number for the bars");
	ExpectRejected(good, GAME, 0x1465a90, 1.0f, "a black screen");
	ExpectRejected<u32>(good, GAME, 0x146583c, 1, "the menu");
	ExpectRejected<u16>(good, GAME, PLAYERS, 0, "no player");
	ExpectRejected<u32>(good, GAME, WANDER + 4, 0, "freed memory");
	ExpectRejected<s16>(good, GAME, WANDER + 0x400, 3, "the horse for a player");
	ExpectRejected<u32>(good, GAME, LINKS + 0x12af * 24, 0x01fff004, "a wild pointer");
	ExpectRejected(good, GAME, WANDER + 0xa0, NOT_A_NUMBER, "no place");
	ExpectRejected(good, GAME, WANDER + 0xa0, 5000.0f, "outside the world");
	ExpectRejected(good, GAME, WANDER + 0xa8, 5000.0f, "outside the world");
	ExpectRejected(good, GAME, WANDER + 0xa4, NOT_A_NUMBER, "no height");
	ExpectRejected(good, GAME, 0x12de264, -1.0f, "health below 0");
	ExpectRejected(good, GAME, 0x12de264, NOT_A_NUMBER, "health is not a number");
	ExpectRejected(good, GAME, 0x12de264, 106.0f, "more health than fits");
	ExpectRejected(good, GAME, 0x12de260, NOT_A_NUMBER, "grip is not a number");
	ExpectRejected(good, GAME, 0x12de260, 110.0f, "more grip than fits");
	ExpectRejected<u32>(good, GAME, 0x1465bb0, 0, "no limits");
	ExpectRejected(good, GAME, LIMITS + 44, 0.0f, "no room for health");
	ExpectRejected(good, GAME, LIMITS + 48, NOT_A_NUMBER, "no room for grip");
	ExpectRejected<u32>(good, GAME, 0x156b44c, 15, "another table");
	ExpectRejected<u32>(good, GAME, 0x156b450, 0x01fffff0, "a wild table");
}

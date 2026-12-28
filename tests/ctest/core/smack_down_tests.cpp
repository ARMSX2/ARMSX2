// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanelTestSupport.h"

#include <cstring>

using namespace GamePanelTest;

namespace
{
	struct Disc
	{
		Game game;
		const char* serial;
		u32 crc, display, actors, enabled, hidden, stopped;
		u32 display_class, actor_class, text_class, pause, slots, names;
		u32 draw[5];
	};

	constexpr Disc US = {Game::SmackDown, "SLUS-20787", 0x9b85b093, 0x529300, 0x526ea0, 0x4fb966, 0x527af8, 0x5279d0,
		0x47eff0, 0x47dab0, 0x47bcd0, 0x4780, 0x4894, 0x4540, {0x23c88c, 0x23c92c, 0x23d0c8, 0x23d0dc, 0x23d270}};
	constexpr Disc EUROPE = {Game::SmackDownEurope, "SLES-52036", 0xf418f2ec, 0x529000, 0x526ba0, 0x4fb666, 0x5277f8, 0x5276d0,
		0x47ece0, 0x47d7b0, 0x47b9d0, 0x47c0, 0x48e0, 0x4570, {0x23c50c, 0x23c5ac, 0x23cd48, 0x23cd5c, 0x23cef0}};
	constexpr u32 DISPLAY = 0x850000, ACTOR = 0x900000, TEXT = 0xa00000;
	constexpr u32 ALL = Bit(Item::Health) | Bit(Item::Energy);

	class SmackDown : public testing::TestWithParam<Disc>
	{
	protected:
		const Disc p = GetParam();
		const u32 slots = DISPLAY + p.slots;

		GuestMemory Match(u32 count = 2, u32 hidden = 0) const
		{
			GuestMemory mem;
			mem.Put(p.display, DISPLAY);
			mem.Put(DISPLAY, p.display_class);
			mem.Put<u8>(DISPLAY + 0x84, 1);
			mem.Put<u8>(p.enabled, 1);
			for (u32 i = 0; i < 6; i++)
			{
				mem.Put(slots + 0x404 + i * 4, i);
				if (i >= count)
					continue;
				const u32 w = slots + i * 0x7c, actor = ACTOR + i * 0x400, label = TEXT + i * 0x200;
				mem.Put(p.actors + i * 4, actor);
				mem.Put(actor, p.actor_class);
				mem.Put<u8>(actor + 0x188, 0x11);
				mem.Put(DISPLAY + p.names + i * 4, label);
				mem.Put(label + 0xb0, p.text_class);
				mem.Put(label + 0x160, w);
				std::memcpy(&mem.Bytes()[w], i ? "Rival" : "Atlas", 6);
				mem.Put<u32>(w + 0x20, i ? 2 : 1);
				mem.Put<u16>(w + 0x26, i);
				mem.Put<u16>(w + 0x28, 5);
				mem.Put<u16>(w + 0x2a, 20 * i);
				mem.Put<u16>(w + 0x2c, 3);
				mem.Put<u16>(w + 0x3e, 2);
				mem.Put<u16>(w + 0x40, 3);
				mem.Put<u16>(w + 0x42, 4);
				mem.Put<u8>(w + 0x4e, 1);
				mem.Put<u16>(w + 0x5e, i ? 8 + i : 0);
			}
			for (u32 i = 0; i < 5; i++)
			{
				mem.Put<u32>(p.draw[i] - 8, 0x8c9900b0);
				mem.Put<u32>(p.draw[i] - 4, 0x8f390038);
				mem.Put<u32>(p.draw[i], hidden & Bit(i < 2 ? Item::Health : Item::Energy) ? 0 : 0x0320f809);
			}
			const bool plates = (hidden & ALL) == ALL;
			mem.Put<u32>(p.draw[0] + 0x484, plates ? 0x1000001c : 0x10800005);
			mem.Put<u32>(p.draw[0] + 0x878, plates ? 0x10000006 : 0x10800006);
			return mem;
		}
	};
	INSTANTIATE_TEST_SUITE_P(Discs, SmackDown, testing::Values(US, EUROPE));
} // namespace

TEST_P(SmackDown, ReadsNamesAndColoursInScreenOrder)
{
	EXPECT_EQ(Identify(p.serial, p.crc), p.game);
	EXPECT_EQ(Identify(p.serial, p.crc ^ 1), Game::None);
	GuestMemory mem = Match(6);
	mem.Put<u32>(slots + 0x404, 5);
	mem.Put<u32>(slots + 0x418, 0);
	const Frame f = mem.Read(p.game);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Members], 6);
	EXPECT_EQ(f[Points], 0x616c7441);
	EXPECT_EQ(f[Points + 1], 's');
	EXPECT_EQ(f[Points + 6], 1);
	EXPECT_EQ(f[Points + 7], 0);
	EXPECT_EQ(f[Points + 8], 0x50);
	EXPECT_EQ(f[Points + 9], 0x30432);
	EXPECT_EQ(f[Points + 10], 0x61766952);
	EXPECT_EQ(f[Points + 16], 0);
	EXPECT_EQ(f[Points + 17], 20);
	EXPECT_EQ(f[Points + 57], 100);
	EXPECT_EQ(f[Points + 58], 0x55);
	std::memcpy(&mem.Bytes()[slots], "ABCDEFGHIJKLMNOPQRSTUVWX", 25);
	mem.Put<u16>(slots + 0x5e, 5);
	mem.Put<u16>(slots + 0x44, 3);
	const Frame changed = mem.Read(p.game);
	EXPECT_EQ(changed[Points + 5], 0x58575655);
	EXPECT_EQ(changed[Points + 6], 6);
	EXPECT_EQ(changed[Points + 9], 0x33432);
}

TEST_P(SmackDown, LeavesOutTheRefereeAndVacantSlotsWithOldNames)
{
	GuestMemory mem = Match(5);
	mem.Put<u32>(slots + 2 * 0x7c + 0x20, 0);
	mem.Put<u32>(p.actors + 12, 0);
	mem.Put<u8>(ACTOR + 4 * 0x400 + 0x188, 0x10);
	EXPECT_EQ(mem.Read(p.game), Match().Read(p.game));
}

TEST_P(SmackDown, RejectsPauseWarningsOtherPlatesAndBrokenRecords)
{
	GuestMemory mem = Match();
	const auto reject = [&](u32 address, auto value) {
		SCOPED_TRACE(address);
		decltype(value) before;
		std::memcpy(&before, &mem.Bytes()[address], sizeof(before));
		mem.Put(address, value);
		ExpectInvalid(mem, p.game, "invalid match");
		OwnDisplay display;
		EXPECT_FALSE(display.Update(p.game, mem.Bytes(), ALL, false));
		mem.Put(address, before);
	};
	for (const u32 bad : {0u, DISPLAY + 2, GamePanelTest::MEMORY_SIZE})
	{
		reject(p.display, bad);
		reject(p.actors, bad);
		reject(DISPLAY + p.names, bad);
		reject(TEXT + 0x160, bad);
	}
	reject(p.display, GamePanelTest::MEMORY_SIZE - 0x1000);
	reject(DISPLAY, 1u);
	reject(DISPLAY + 0x84, u8{0});
	reject(p.enabled, u8{0});
	reject(p.hidden, 1u);
	reject(p.stopped, u8{1});
	reject(DISPLAY + p.pause, 3u);
	reject(DISPLAY + p.pause + 8, 4u);
	reject(slots - 4, u8{1});
	reject(slots + 0x2e8, 1u);
	reject(slots + 0x404, 6u);
	reject(slots + 0x404, 1u);
	reject(ACTOR, 0u);
	reject(ACTOR + 0x188, u8{0});
	reject(TEXT + 0xb0, 1u);
	reject(TEXT + 0x160, slots + 0x7c);
	reject(slots + 0x2f0, 1u);
	reject(slots + 0x20, 3u);
	reject(slots + 0x4e, u8{0});
	reject(slots + 0x50, 2u);
	reject(slots + 0x58, u16{1});
	reject(slots + 0x5e, u16{6});
	reject(slots + 0x28, u16{0});
	reject(slots + 0x28, u16{6});
	reject(slots + 0x26, u16{6});
	reject(slots + 0x2a, u16{101});
	reject(slots + 0x2c, u16{5});
	reject(slots + 0x44, u16{5});
	reject(slots, u8{0});
	reject(slots, u8{31});
	reject(slots, u8{127});
	std::memset(&mem.Bytes()[slots], 'W', 25);
	ExpectInvalid(mem, p.game, "unterminated name");
}

TEST_P(SmackDown, RestoresEachGroupAndStopsOnPause)
{
	GuestMemory mem = Match();
	ExpectTheReaderDoesNotNotice(p.game, mem.Bytes());
	OwnDisplay display;
	for (const u32 items : {Bit(Item::Health), Bit(Item::Energy), ALL})
	{
		ASSERT_TRUE(display.Update(p.game, mem.Bytes(), items, false));
		EXPECT_EQ(mem.Bytes(), Match(2, items).Bytes());
	}
	mem.Put<u32>(DISPLAY + p.pause + 8, 4);
	EXPECT_TRUE(display.Update(p.game, mem.Bytes(), ALL, false));
	mem.Put<u32>(DISPLAY + p.pause + 8, 0);
	EXPECT_EQ(mem.Bytes(), Match().Bytes());
	ASSERT_TRUE(display.Update(p.game, mem.Bytes(), ALL, false));
	EXPECT_TRUE(display.Update(p.game, mem.Bytes(), ALL, true));
	EXPECT_EQ(mem.Bytes(), Match().Bytes());
	GuestMemory saved = Match(2, ALL);
	EXPECT_TRUE(AfterLoading().Update(p.game, saved.Bytes(), 0, false));
	EXPECT_EQ(saved.Bytes(), Match().Bytes());
}

TEST_P(SmackDown, RefusesUnloadedOrChangedCode)
{
	GuestMemory blank;
	EXPECT_FALSE(AfterLoading().Update(p.game, blank.Bytes(), 0, false));
	for (const u32 call : p.draw)
	{
		for (const u32 address : {call - 8, call - 4, call, call + 4})
		{
			GuestMemory mem = Match();
			mem.Put<u32>(address, 1);
			OwnDisplay display;
			EXPECT_FALSE(display.Update(p.game, mem.Bytes(), ALL, false));
		}
	}
}

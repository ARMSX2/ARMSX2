// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanelTestSupport.h"

#include <initializer_list>
#include <string_view>

namespace
{
	using namespace GamePanelTest;

	constexpr Game GAME = Game::Nascar;
	constexpr u32 DISPLAY = 0x600000, DRIVER = 0x486320, VISIBILITY = 0x610000, FLAGS = 0x620000;
	constexpr u32 LEVEL = 0x700000, VIEW = 0x701000, DASH = 0x702000, POS = 0x703000, LAPS = 0x704000, TIMES = 0x705000;
	constexpr u32 MPH = 0x710000, GEAR = 0x711000, RPM = 0x712000, RANK = 0x713000, LAP = 0x714000;
	constexpr u32 PREV = 0x715000, CLOCK = 0x716000, BEST = 0x717000;

	void String(GuestMemory& mem, u32 at, std::string_view value)
	{
		std::memcpy(mem.Bytes().data() + at, value.data(), value.size());
		mem.Put<u8>(at + static_cast<u32>(value.size()), 0);
	}

	void Text(GuestMemory& mem, u32 node, std::string_view text)
	{
		mem.Put<u16>(node + 0x142, static_cast<u16>(text.size()));
		String(mem, node + 0x148, text);
		String(mem, node + 0x1c0, text);
	}

	struct Child
	{
		u32 node, depth, type;
		const char* name = "";
		const char* text = "";
		float y = 0;
	};

	void List(GuestMemory& mem, u32 parent, std::initializer_list<Child> nodes)
	{
		const u32 head = (parent ? parent : DISPLAY) + 0x200;
		mem.Put(parent ? parent + 0xa4 : DISPLAY + 0x122c, head + 0x70);
		mem.Put(head + 0x70, head);
		u32 previous = head;
		for (const auto& [node, depth, type, name, text, y] : nodes)
		{
			mem.Put(previous + 0x58, node);
			mem.Put(node, 0x8040 | type);
			mem.Put(node + 4, 0x434898);
			mem.Put(node + 8, depth);
			mem.Put(node + 12, node + 0x100);
			String(mem, node + 0x108, name);
			mem.Put(node + 0x24, y);
			mem.Put(node + 0x28, 1.0f);
			mem.Put(node + 0x4c, parent);
			mem.Put(node + 0x50, node + 0x80);
			mem.Put(node + 0x54, previous);
			if (type == 15)
			{
				mem.Put(node + 0x94, 0x434998);
				mem.Put(node + 0x98, node + 0x140);
				mem.Put(node + 0xa0, node + 0x180);
				mem.Put(node + 0x1b0, node + 0x1c0);
				Text(mem, node, text);
			}
			previous = node;
		}
	}

	GuestMemory Race()
	{
		GuestMemory mem;
		mem.Put<u8>(0x486259, 1);
		mem.Put<u8>(0x48625b, 43);
		mem.Put<u16>(0x48625e, 15);
		mem.Put(0x4a5db0, 3);
		mem.Put<u8>(0x411248, 1);
		mem.Put<u8>(0x4d1884, 1);
		mem.Put(0x4d1888, 2);
		mem.Put(0x4918a0, DRIVER);
		mem.Put(0x403b4c, 0x800000);
		mem.Put(DRIVER + 0x20, 0x800000);
		mem.Put(0x5befc0, DISPLAY);
		List(mem, 0, {{LEVEL, 4, 18}});
		List(mem, LEVEL, {{VIEW, 17, 13, "OneP_P1"}});
		List(mem, VIEW, {{DASH, 29, 13, "DigitalGaugeComp"}, {POS, 72, 13, "PositionComp", "", -192.15f},
			{LAPS, 76, 13, "LapCounterComp", "", -171.15f}, {TIMES, 84, 13, "TimeClusterComp", "", 108.5f}});
		List(mem, DASH, {{0x720000, 12, 13, "FuelGraphic"}, {MPH, 14, 15, "SpeedText", "153", -2.2f},
			{GEAR, 15, 15, "GearText", "4"}, {RPM, 16, 15, "RPMText", "7361", -0.2f}});
		List(mem, POS, {{0x721000, 1, 12}, {RANK, 2, 15, "", "11"}, {0x722000, 3, 15, "", "pos"}});
		List(mem, LAPS, {{0x723000, 1, 12}, {LAP, 2, 15, "", "3/15"}, {0x724000, 3, 15, "", "lap"}});
		List(mem, TIMES, {{0x725000, 1, 12}, {0x726000, 2, 12}, {0x727000, 3, 12},
			{0x728000, 4, 15, "", "prev lap"}, {0x729000, 5, 15, "", "lap time"}, {0x72a000, 6, 15, "", "best lap"},
			{PREV, 7, 15, "PrevLap", "1:02.017"}, {CLOCK, 8, 15, "LapTime", "7.053"}, {BEST, 9, 15, "BestLap", "54.321"}});
		mem.Put(POS + 0x48, VISIBILITY);
		mem.Put(VISIBILITY + 0x2c, 1.0f);
		mem.Put(TIMES + 0x8c, FLAGS);
		mem.Put(FLAGS, 4);
		mem.Put(FLAGS + 4, FLAGS + 0x20);
		mem.Put(FLAGS + 0x20, FLAGS + 0x40);
		mem.Put(FLAGS + 0x24, FLAGS + 0x80);
		mem.Put(FLAGS + 0x28, FLAGS + 0x60);
		mem.Put(FLAGS + 0x2c, FLAGS + 0x90);
		String(mem, FLAGS + 0x48, "bTimeClusterVisible");
		String(mem, FLAGS + 0x68, "bPitTimerVisible");
		mem.Put(FLAGS + 0x80, 0x18005);
		mem.Put(FLAGS + 0x88, 1);
		mem.Put(FLAGS + 0x90, 0x18005);
		return mem;
	}

	TEST(Nascar, ReadsTheDigitalGaugeAndAllThreeClocks)
	{
		auto mem = Race();
		const auto f = mem.Read(GAME);
		ASSERT_TRUE(f[Valid]);
		EXPECT_EQ(f[Speed], 153);
		EXPECT_EQ(f[Miles], 1);
		EXPECT_EQ(f[Gear], 4);
		EXPECT_EQ(f[Revs], 7361);
		EXPECT_EQ(f[Rank], 11);
		EXPECT_EQ(f[Lap], 3);
		EXPECT_EQ(f[Laps], 15);
		EXPECT_EQ(f[LastLap], 62017);
		EXPECT_EQ(f[LapTime], 7053);
		EXPECT_EQ(f[BestLap], 54321);

		Text(mem, GEAR, "R");
		Text(mem, LAP, "0/15");
		for (const auto clock : {CLOCK, PREV, BEST})
			Text(mem, clock, "--:--.---");
		const auto start = mem.Read(GAME);
		ASSERT_TRUE(start[Valid]);
		EXPECT_EQ(start[Gear], 0);
		EXPECT_EQ(start[Lap], 0);
		EXPECT_EQ(start[LastLap], NO_TIME);
		EXPECT_EQ(start[LapTime], NO_TIME);
		EXPECT_EQ(start[BestLap], NO_TIME);
		Text(mem, GEAR, "N");
		EXPECT_EQ(mem.Read(GAME)[Gear], NEUTRAL);
	}

	TEST(Nascar, TheCarAndTheDisplayedFieldsMustStillBeThere)
	{
		const auto mem = Race();
		for (const u32 addr : {0x4918a0u, 0x403b4cu, DRIVER + 0x20, 0x5befc0u, DISPLAY + 0x122c, LEVEL + 0x50, VIEW + 0xa4,
				 DASH + 0x58, POS + 0x4c, LAPS + 0x54, TIMES + 0x8c, FLAGS + 4, MPH + 0x98, GEAR + 0xa0, RPM + 0x1b0})
		{
			for (u32 bad : {0u, 0x700002u, 0x1ffffffu})
				ExpectRejected(mem, GAME, addr, bad, "object");
		}
		ExpectRejected(mem, GAME, 0x486259, u8{2}, "two players");
		ExpectRejected(mem, GAME, 0x48625b, u8{44}, "outside the field");
		ExpectRejected(mem, GAME, 0x4918a0, DRIVER + 4, "partway into the entry");
		ExpectRejected(mem, GAME, 0x4a5db0, 2, "outside race");
		ExpectRejected(mem, GAME, 0x411248, u8{0}, "pause");
		ExpectRejected(mem, GAME, 0x4d1884, u8{0}, "gauges off");
		ExpectRejected(mem, GAME, 0x4d1888, 0, "camera");
		ExpectRejected(mem, GAME, DRIVER + 12, 1, "not first player");
		ExpectRejected(mem, GAME, DRIVER + 0x24, 1, "entry not in use");
		ExpectRejected(mem, GAME, DRIVER + 0x2c, u8{255}, "no driver");
		ExpectRejected(mem, GAME, VISIBILITY + 0x2c, NOT_A_NUMBER, "visibility");
		ExpectRejected(mem, GAME, POS + 0x48, 0x520002, "visibility pointer");
		ExpectRejected(mem, GAME, POS + 0x28, NOT_A_NUMBER, "invalid alpha");
		ExpectRejected(mem, GAME, VIEW + 0x28, 0.0f, "invisible");
		ExpectRejected(mem, GAME, DASH, 0x4d, "unloaded");
		ExpectRejected(mem, GAME, GEAR + 4, 0, "wrong class");
		ExpectRejected(mem, GAME, CLOCK + 0x108, 0, "another field");
		ExpectRejected(mem, GAME, CLOCK + 0x94, 0, "text class");
		ExpectRejected(mem, GAME, CLOCK + 0x1c0, u8{'6'}, "partly updated text");
		ExpectRejected(mem, GAME, CLOCK + 0x142, u16{10}, "oversized text");
		ExpectRejected(mem, GAME, CLOCK + 0x14d, u8{'4'}, "unterminated text");
		ExpectRejected(mem, GAME, 0x722148, u8{'x'}, "changed counter");
		ExpectRejected(mem, GAME, FLAGS, 65, "oversized property table");
		ExpectRejected(mem, GAME, FLAGS + 0x80, 0x18007, "non-boolean flag");
		ExpectRejected(mem, GAME, FLAGS + 0x88, 0, "clock hidden");
		ExpectRejected(mem, GAME, FLAGS + 0x98, 1, "pit timer");
		ExpectRejected(mem, GAME, BEST + 0x58, VIEW, "more than clocks");
	}

	TEST(Nascar, RejectsMalformedOrInconsistentText)
	{
		const auto reject = [](u32 node, const char* text) {
			auto mem = Race();
			Text(mem, node, text);
			ExpectInvalid(mem, GAME, text);
		};
		reject(GEAR, "5");
		reject(GEAR, "34");
		reject(MPH, "1000");
		reject(MPH, "34x");
		reject(RPM, "20001");
		reject(RANK, "44");
		reject(RANK, "0");
		reject(LAP, "16/15");
		reject(LAP, "2/12");
		reject(LAP, "2");
		reject(LAP, "X/15");
		reject(PREV, "00:60.000");
		reject(PREV, "00:07,123");
		reject(CLOCK, "1:5.123");
		reject(BEST, "32.17A");
	}

	TEST(Nascar, MovesOnlyTheTwoCountersAndTheThreeLapTimes)
	{
		auto mem = Race();
		ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());
		ExpectItemsComeBackWithout(GAME, mem.Bytes(), 0x5befc0, 0);
		ExpectNothingIsWrittenTo(GAME, mem.Bytes(), 0x5befc0, {POS + 0x50, LAPS + 0x50, TIMES + 0x50});

		OwnDisplay display;
		const auto before = mem.Bytes();
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), Bit(Item::Speed), false));
		ASSERT_TRUE(display.Update(GAME, mem.Bytes(), Bit(Item::Rank) | Bit(Item::Lap), false));
		auto expected = Race();
		expected.Put(POS + 0x24, 1024.0f);
		expected.Put(LAPS + 0x24, 1024.0f);
		EXPECT_EQ(mem.Bytes(), expected.Bytes());
		ASSERT_TRUE(display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false));
		expected.Put(TIMES + 0x24, 1024.0f);
		EXPECT_EQ(mem.Bytes(), expected.Bytes());
		AfterLoading().PutBack(GAME, mem.Bytes());
		EXPECT_EQ(mem.Bytes(), before);
	}

	TEST(Nascar, RestoresTheDisplayAsSoonAsItChangesToPitTiming)
	{
		auto mem = Race();
		OwnDisplay display;
		ASSERT_TRUE(display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false));
		mem.Put(FLAGS + 0x98, 1);
		ASSERT_TRUE(display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false));
		auto expected = Race();
		expected.Put(FLAGS + 0x98, 1);
		EXPECT_EQ(mem.Bytes(), expected.Bytes());
	}

	TEST(Nascar, NoWriteToAnUnknownLayoutOrWhilePaused)
	{
		auto mem = Race();
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ~0u, true));
		mem.Put<u8>(0x411248, 0);
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ~0u, false));
		mem.Put<u8>(0x411248, 1);
		mem.Put(LAPS + 0x24, 12.0f);
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ~0u, false));
	}
} // namespace

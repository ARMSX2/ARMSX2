// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/GamePanels.h"
#include "GamePanelTestSupport.h"

using namespace GamePanelTest;

namespace
{
	class BurnoutRevenge : public testing::TestWithParam<Game>
	{
	protected:
		u32 At(u32 address) const { return address + (GetParam() == Game::BurnoutRevenge ? 0 : 0x280); }
		u32 Type(u32 type) const { return type + (GetParam() == Game::BurnoutRevenge ? 0 : 0x180); }

		void SetUp() override
		{
			const u32 hud = At(0x1c024a0), speed = At(0x1c03ac0), boost = At(0x1c02bf0);
			mem.Put<u8>(At(0x1bfe7bb), 1);
			mem.Put<u32>(hud + 0x5d4, 1);
			mem.Put<u32>(hud + 0x5d8, 3);
			mem.Put<u32>(hud + 0x274, 2);
			mem.Put(hud + 0x2e0, boost);
			mem.Put(hud + 0x2b4, At(0x1c05530));
			mem.Put<u32>(hud + 0x2b8, 18);
			mem.Put<u32>(At(0x1ec7480), 1);
			mem.Put(speed + 0x2c, At(0x1dd2490));
			mem.Put(speed + 0x3c, 30.0f);
			mem.Put(At(0x1dd253c), 30.0f);
			mem.Put(At(0x54b8e8), At(0x51bad8));
			mem.Put(At(0x51bad8), At(0x51c7d0));
			mem.Put(At(0x51c8e8), Type(0x49da78));
			mem.Put(At(0x1eda5e8), 96.375f);
			mem.Put(At(0x1c04a18), 152.0f);
			mem.Put(At(0x1c04a1c), 126.0f);
			mem.Put(At(0x1c04a20), 112.0f);
			mem.Put(boost + 0x6cc, At(0x1ed8070));
			mem.Put(boost + 0x528, 0.25f);
			mem.Put<u8>(boost + 0x53c, 4);

			const auto gauge = [&](u32 object, u32 type, u32 first, u32 count, u32 groups, u32 index) {
				const u32 group = At(0x1c05530 + index * 16), transform = 0x800000 + 64 * index;
				u32 node = 0x810000 + index * 0x400;
				mem.Put(At(object), hud);
				mem.Put(At(object + 4), transform);
				mem.Put(At(object + 0xc), groups);
				mem.Put(At(object + 0x1c), Type(type));
				mem.Put(At(object + first), node + 8);
				mem.Put(transform + 0x1c, 1.0f);
				mem.Put(group + 4, hud + 0x2a0);
				mem.Put(group + 8, node);
				for (u32 i = 0; i < count; i++, node += 0x50)
				{
					mem.Put(node + 0x40, transform);
					mem.Put(node, i + 1 == count ? 0 : node + 0x50);
				}
			};
			gauge(0x1c03ac0, 0x49f678, 0x20, 3, 0x10000, 0);
			gauge(0x1c049e0, 0x49f2e0, 0x24, 2, 0x10001, 1);
			gauge(0x1c04880, 0x49f308, 0x20, 4, 0x10002, 2);
			gauge(0x1c02bf0, 0x49f2b8, 0x56c, 1, 0x40006, 8);
			MedalTarget(2);
		}

		void MedalTarget(u32 medal)
		{
			mem.Put(At(0x1c04a84), medal);
			mem.Put(0x810408 + 0x28, At(0x1c04a24 + medal * 32));
		}

		GuestMemory mem;
	};

	INSTANTIATE_TEST_SUITE_P(Discs, BurnoutRevenge, testing::Values(Game::BurnoutRevenge, Game::BurnoutRevengeEurope));
} // namespace

TEST(GamePanels, BurnoutRevengePrograms)
{
	EXPECT_EQ(Identify("SLUS-21242", 0xd224d348), Game::BurnoutRevenge);
	EXPECT_EQ(Identify("SLES-53507", 0x7e83cc5b), Game::BurnoutRevengeEurope);
	EXPECT_EQ(Identify("SLES-53507", 0xd224d348), Game::None);
}

TEST_P(BurnoutRevenge, ReadsOnlyTheCurrentMedalAndUsesTheGamesUnits)
{
	const Frame gold = mem.Read(GetParam());
	ASSERT_EQ(gold[Valid], 1);
	EXPECT_EQ(gold[Speed], 67);
	EXPECT_EQ(gold[Miles], 1);
	EXPECT_EQ(gold[LapTime], 96370);
	EXPECT_EQ(gold[Medal], 2);
	EXPECT_EQ(gold[AimCount], 112000);
	EXPECT_EQ(gold[Boost], 250);
	EXPECT_EQ(gold[Factor], 4);

	mem.Put<u32>(At(0x4efee4), 2);
	mem.Put(At(0x1eda5e8), 118.0f);
	MedalTarget(1);
	const Frame silver = mem.Read(GetParam());
	EXPECT_EQ(silver[Miles], 0);
	EXPECT_EQ(silver[Speed], 108);
	EXPECT_EQ(silver[Medal], 1);
	EXPECT_EQ(silver[AimCount], 126000);
	mem.Put(At(0x1eda5e8), 231.5f);
	MedalTarget(0);
	EXPECT_EQ(mem.Read(GetParam())[AimCount], 152000);
	MedalTarget(2);
	mem.Put<s32>(At(0x1eda564), -1);
	EXPECT_EQ(mem.Read(GetParam())[LapTime], 0);
}

TEST_P(BurnoutRevenge, RejectsInactiveOrStaleGauges)
{
	const Game game = GetParam();
	ASSERT_EQ(mem.Read(game)[Valid], 1);
	ExpectRejected<u32>(mem, game, At(0x1c02a74), 2, "two players");
	ExpectRejected<u32>(mem, game, At(0x1c02a78), 8, "cash target");
	ExpectRejected<u32>(mem, game, At(0x1c02780), 0, "display list cleared");
	ExpectRejected<u8>(mem, game, At(0x1bfe7bb), 0, "display disabled");
	ExpectRejected<u8>(mem, game, At(0x1c0f906), 1, "paused");
	ExpectRejected<u8>(mem, game, At(0x1eff24b), 1, "other display");
	ExpectRejected<u8>(mem, game, At(0x54b91f), 1, "alternate speed scale");
	ExpectRejected<u32>(mem, game, At(0x1c02714), 3, "crash");
	ExpectRejected<u32>(mem, game, At(0x1ec7480), 0, "no driver");
	ExpectRejected<u32>(mem, game, At(0x1c03aec), 0, "player gone");
	ExpectRejected<u32>(mem, game, At(0x1c032bc), 0, "boost has no driver");
	ExpectRejected<u8>(mem, game, At(0x1c03145), 1, "meter hidden");
	ExpectRejected<u32>(mem, game, At(0x1c05530), 1, "game hid the speed");
	ExpectRejected(mem, game, 0x80001c, 0.0f, "faded");
	ExpectRejected(mem, game, 0x80001c, NOT_A_NUMBER, "bad opacity");
	ExpectRejected(mem, game, At(0x1dd253c), 60.0f, "different speed");
	ExpectRejected(mem, game, At(0x1c03afc), NOT_A_NUMBER, "speed");
	ExpectRejected<u32>(mem, game, At(0x54b8e8), 0xfffffff0, "no event");
	ExpectRejected<u32>(mem, game, At(0x51bad8), 0, "no clock");
	ExpectRejected<u32>(mem, game, At(0x51c8e8), 0, "other clock");
	ExpectRejected(mem, game, At(0x1eda5e8), NOT_A_NUMBER, "time");
	ExpectRejected<u32>(mem, game, At(0x1c04a84), 3, "unknown medal");
	ExpectRejected(mem, game, At(0x1c04a20), 0.0f, "no target");
	ExpectRejected<u32>(mem, game, 0x810430, 0, "other target");
	ExpectRejected(mem, game, At(0x1c03118), NOT_A_NUMBER, "boost");
	ExpectRejected<u8>(mem, game, At(0x1c0312c), 5, "unknown multiplier");
}

TEST_P(BurnoutRevenge, HidesOnlyTheFourGroupsAndRestoresThem)
{
	const Game game = GetParam();
	ExpectTheReaderDoesNotNotice(game, mem.Bytes());
	const GuestMemory start = mem;
	GuestMemory expected = mem;
	OwnDisplay display;
	for (const u32 address : {0x1c05530, 0x1c05540, 0x1c05550, 0x1c055b0})
		expected.Put<u32>(At(address), 0x101);
	EXPECT_TRUE(display.Update(game, mem.Bytes(), Bit(Item::Speed) | Bit(Item::Times) | Bit(Item::Goal) | Bit(Item::Energy), false));
	EXPECT_EQ(mem.Bytes(), expected.Bytes());
	EXPECT_TRUE(AfterLoading().Update(game, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), start.Bytes());
	ExpectItemsComeBackWithout(game, mem.Bytes(), At(0x1c02754), 0);
	ExpectNothingIsWrittenTo(game, mem.Bytes(), At(0x1c02754), {At(0x1c05538), At(0x1c05548), At(0x1c05558), At(0x1c055b8)});
}

TEST_P(BurnoutRevenge, TheGameCanStillFadeOut)
{
	GuestMemory expected = mem;
	OwnDisplay display;
	ASSERT_TRUE(display.Update(GetParam(), mem.Bytes(), Bit(Item::Speed), false));
	mem.Put(0x80001c, 0.0f);
	expected.Put(0x80001c, 0.0f);
	expected.Put<u32>(At(0x1c05530), 1);
	EXPECT_TRUE(display.Update(GetParam(), mem.Bytes(), Bit(Item::Speed), false));
	EXPECT_EQ(mem.Bytes(), expected.Bytes());
	EXPECT_FALSE(display.Update(GetParam(), mem.Bytes(), 0, false));
}

TEST_P(BurnoutRevenge, LeavesAnUnfamiliarListAlone)
{
	for (const u32 address : {At(0x1c02754), At(0x1c02758), At(0x1c03ac0), At(0x1c03ac4), At(0x1c03acc),
			 At(0x1c03adc), At(0x1c03ae0), At(0x1c05534), At(0x1c05538), 0x810000u, 0x810040u, 0x8100a0u})
	{
		GuestMemory other = mem;
		other.Put<u32>(address, 0xfffffffc);
		ExpectInvalid(other, GetParam(), "wrong owner, count or list");
		EXPECT_FALSE(OwnDisplay().Update(GetParam(), other.Bytes(), ~0u, false));
	}
}

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Burnout 3's panel.

#include "GamePanels/GamePanelArt.h"
#include "GamePanels/GamePanels.h"
#include "GamePanelTestSupport.h"

#include <algorithm>
#include <tuple>

using namespace GamePanelTest;

namespace
{
	class Burnout3 : public testing::TestWithParam<Game>
	{
	};
	INSTANTIATE_TEST_SUITE_P(Discs, Burnout3, testing::Values(Game::Burnout3, Game::Burnout3Europe));

	u32 At(u32 address)
	{
		return Burnout3::GetParam() == Game::Burnout3 ? address : address + 0x580;
	}


	// Heading along +X, two rivals.
	GuestMemory Burnout3Racing()
	{
		GuestMemory mem;
		mem.Put<u32>(At(0x64d380), 6);
		mem.Put<u32>(At(0x64d384), 3);
		mem.Put<u32>(At(0x64d388), At(0x64d3b0));
		mem.Put(At(0x64d3b0) + 0x20, 1.0f);
		mem.Put(At(0x64d3b0) + 0x28, 0.0f);
		mem.Put(At(0x64d3b0) + 0x30, 100.0f);
		mem.Put(At(0x64d3b0) + 0x38, 200.0f);
		mem.Put(At(0x64d3b0) + 0x54, 61.25f);
		mem.Put(At(0x57bbac), 60.0f);
		const u32 first = At(0x652350), second = At(0x652350) + 0x2460;
		mem.Put<u32>(At(0x64d38c), first);
		mem.Put(first + 0x30, 150.0f);
		mem.Put(first + 0x38, 200.0f);
		mem.Put<u32>(At(0x64d390), second);
		mem.Put(second + 0x30, 100.0f);
		mem.Put(second + 0x38, 230.0f);
		return mem;
	}
} // namespace

TEST(GamePanels, Burnout3RecognizesTheEuropeanProgram)
{
	EXPECT_EQ(Identify("SLES-52584", 0x75BECC18), Game::Burnout3Europe);
	EXPECT_EQ(Identify("SLES-52584", 0xBEBF8793), Game::None);
	EXPECT_EQ(Identify("SLUS-21050", 0x75BECC18), Game::None);
}

TEST_P(Burnout3, TurnsRivalsToThePlayersHeading)
{
	const Frame f = Burnout3Racing().Read(GetParam());
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Speed], 6125);
	ASSERT_EQ(f[Nearby], 2);
	// 50 m ahead is up the screen; 30 m along +z is to the right when driving along +x.
	EXPECT_EQ(PointX(f[Points]), 0);
	EXPECT_EQ(PointY(f[Points]), -500);
	EXPECT_EQ(PointX(f[Points + 1]), 300);
	EXPECT_EQ(PointY(f[Points + 1]), 0);
}

TEST_P(Burnout3, WaitsForTheLastFlameTransferBeforeCopyingTheStrip)
{
	GuestMemory mem;
	auto shots = TexturesInMemory(GetParam(), AllParts(GetParam()));
	ASSERT_EQ(shots.size(), 5u);
	for (u32 i = 0; i < 30; i++)
	{
		const u32 rect = At(0x694a10) + 0xb80 * i - 0x30;
		mem.Put(rect, 32);
		mem.Put(rect + 4, 32);
		mem.Put(rect + 8, 0x52);
	}
	CaptureMain(shots, mem.Bytes());
	EXPECT_TRUE(shots[2].captured);
	EXPECT_FALSE(shots[3].captured);
	EXPECT_FALSE(shots[4].captured);
	mem.Put(At(0x694a10) + 0xb80 * 29 - 0x30, 0);
	CaptureMain(shots, mem.Bytes());
	EXPECT_FALSE(shots[2].captured);
}

TEST_P(Burnout3, UsesTheDisplayedBoostAndFlameClock)
{
	GuestMemory mem = Burnout3Racing();
	const Game game = GetParam();
	const u32 gauge = At(0x66a610);
	mem.Put<u32>(gauge, game == Game::Burnout3 ? 0x4ddec0 : 0x4de450);
	mem.Put<u32>(gauge + 4, At(0x66a3d0));
	mem.Put<u32>(gauge + 0x68c, At(0x64e470));
	mem.Put<u8>(gauge + 0x538, 2);
	mem.Put(gauge + 0x520, 1.0f);
	mem.Put(gauge + 0x524, 0.5f);
	mem.Put(gauge + 0x528, 0.375f);
	const Frame shown = mem.Read(game);
	EXPECT_EQ(shown[Factor], 2);
	EXPECT_EQ(shown[Boost], 375);
	mem.Put(gauge + 0x520, 1.25f);
	EXPECT_NE(shown[Points + 5], mem.Read(game)[Points + 5]);
	mem.Put(gauge + 0x528, 0.0f);
	EXPECT_EQ(mem.Read(game)[Boost], 0);
	mem.Put(gauge + 0x528, NOT_A_NUMBER);
	EXPECT_EQ(mem.Read(game)[Factor], 0);
	mem.Put(gauge + 0x528, 0.25f);
	mem.Put<u8>(gauge + 0x538, 5);
	EXPECT_EQ(mem.Read(game)[Factor], 0);
	mem.Put<u8>(gauge + 0x538, 1);
	mem.Put<u32>(gauge + 0x68c, 0);
	EXPECT_EQ(mem.Read(game)[Factor], 0);
	EXPECT_EQ(mem.Read(game)[Speed], 6125);
}

TEST_P(Burnout3, SkipsCarsItCannotTrust)
{
	GuestMemory mem = Burnout3Racing();
	mem.Put<u32>(At(0x64d38c), At(0x652354)); // not where the first rival is kept
	mem.Put(At(0x652350) + 0x2460 + 0x30, 5000.0f); // too far to place
	const Frame f = mem.Read(GetParam());
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Nearby], 0);
}

TEST_P(Burnout3, Rejects)
{
	const GuestMemory good = Burnout3Racing();
	ASSERT_EQ(good.Read(GetParam())[Valid], 1);
	const Game game = GetParam();
	GuestMemory other = good;
	std::copy_n(&good.Bytes()[At(0x64d3b0)], 0x58, &other.Bytes()[0x780000]);
	ExpectRejected<u32>(other, game, At(0x64d388), 0x780000, "same car in another place");
	ExpectRejected<u32>(good, game, At(0x64d384), 0, "no cars");
	other.Put<u32>(At(0x64d380), 7);
	ExpectRejected<u32>(other, game, At(0x64d384), 7, "too many cars");
	ExpectRejected<u32>(good, game, At(0x64d380), 2, "more cars than slots");
	ExpectRejected(good, game, At(0x64d3b0) + 0x20, 0.1f, "no heading");
	ExpectRejected(good, game, At(0x64d3b0) + 0x20, 1.5f, "heading too long");
	ExpectRejected(good, game, At(0x64d3b0) + 0x30, 100000.0f, "off the map");
	ExpectRejected(good, game, At(0x64d3b0) + 0x38, -100000.0f, "off the map");
	for (const float speed : {-1.0f, 250.0f})
	{
		other.Put(At(0x57bbac), speed);
		ExpectRejected(other, game, At(0x64d3b0) + 0x54, speed, "impossible speed even if the gauge agrees");
	}
	ExpectRejected(good, game, At(0x64d3b0) + 0x54, NOT_A_NUMBER, "speed is not a number");
	ExpectRejected(good, game, At(0x57bbac), 50.0f, "speed differs from the game's gauge");
}

namespace
{
	constexpr u32 GROUPS = 0x006672d0, GROUP = GROUPS + 2 * 16;

	GuestMemory Burnout3WithASpeedometer()
	{
		GuestMemory mem = Burnout3Racing();
		mem.Put<u32>(At(0x66ae10), Burnout3::GetParam() == Game::Burnout3 ? 0x4ddea0 : 0x4de430);
		mem.Put<u32>(At(0x66ae10) + 8, At(0x6683d0));
		mem.Put<u32>(At(0x66ae10) + 4, At(0x66a3d0));
		mem.Put<s16>(At(0x66ae10) + 0x10, 2);
		mem.Put<s16>(At(0x66ae10) + 0x12, 1);
		mem.Put<u32>(At(0x66a410), GROUPS);
		mem.Put<u32>(GROUP, 0x01234400); // other bits of the word
		mem.Put<u32>(GROUP + 4, At(0x66a3fc));
		mem.Put(At(0x6683ec), 1.0f);
		return mem;
	}
} // namespace

TEST_P(Burnout3, RestoresTheBoostTrackAndLeavesTheAwardsAlone)
{
	const Game game = GetParam();
	GuestMemory mem = Burnout3WithASpeedometer();
	const u32 gauge = At(0x66a610), track = GROUPS + 5 * 16;
	const u32 picture = At(0x668490), node = At(0x667628);
	mem.Put<u32>(gauge, game == Game::Burnout3 ? 0x4ddec0 : 0x4de450);
	mem.Put<u32>(gauge + 4, At(0x66a3d0));
	mem.Put<u32>(gauge + 8, picture);
	mem.Put<u32>(gauge + 0x10, 0x20004);
	mem.Put<u32>(gauge + 0x68c, At(0x64e470));
	mem.Put<u8>(gauge + 0x538, 4);
	mem.Put(gauge + 0x524, 1.0f);
	mem.Put(gauge + 0x528, 1.0f);
	mem.Put(gauge + 0x560, node + 8);
	mem.Put(track + 4, At(0x66a3fc));
	mem.Put(track + 8, node);
	mem.Put(node + 0x28, gauge + 0x20);
	mem.Put(node + 0x40, picture);
	mem.Put<u32>(node + 0x44, game == Game::Burnout3 ? 0x1a6290 : 0x1a6280);
	mem.Put(picture + 0x1c, 1.0f);
	EXPECT_EQ(mem.Read(game)[Boost], 1000);
	const GuestMemory original = mem;
	GuestMemory hidden = mem;
	hidden.Put<u32>(track, 0x101);
	OwnDisplay display;
	EXPECT_TRUE(display.Update(game, mem.Bytes(), Bit(Item::Energy), false));
	EXPECT_EQ(mem.Bytes(), hidden.Bytes());
	EXPECT_TRUE(AfterLoading().Update(game, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), original.Bytes());
	mem.Put<u32>(node + 0x44, 0);
	EXPECT_FALSE(display.Update(game, mem.Bytes(), Bit(Item::Energy), false));
	mem = hidden;
	mem.Put(picture + 0x1c, 0.0f);
	EXPECT_TRUE(AfterLoading().Update(game, mem.Bytes(), 0, false));
	mem.Put(picture + 0x1c, 1.0f);
	hidden.Put<u32>(track, 1);
	EXPECT_EQ(mem.Bytes(), hidden.Bytes());
}

TEST_P(Burnout3, SpeedometerLeavesTheScreen)
{
	const GuestMemory good = Burnout3WithASpeedometer();
	ExpectTheReaderDoesNotNotice(GetParam(), good.Bytes());
	GuestMemory mem = good, expected = good;
	expected.Put<u32>(GROUP, 0x01234501);
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GetParam(), mem.Bytes(), ~Bit(Item::Speed), false));
	EXPECT_TRUE(display.Update(GetParam(), mem.Bytes(), Bit(Item::Speed), false));
	EXPECT_EQ(mem.Bytes(), expected.Bytes());

	// The game may turn its own bit at the end of a fade.
	mem.Put<u32>(GROUP, 0x01234500);
	EXPECT_TRUE(display.Update(GetParam(), mem.Bytes(), Bit(Item::Speed), false));
	EXPECT_EQ(mem.Bytes(), expected.Bytes());

	// A state that was saved without it says so by itself.
	EXPECT_TRUE(AfterLoading().Update(GetParam(), mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), good.Bytes());
}

TEST_P(Burnout3, KeepsItsSpeedometerHiddenWhenItWantsTo)
{
	// Before the start and after the finish.
	GuestMemory gone = Burnout3WithASpeedometer();
	gone.Put(At(0x6683ec), 0.0f);
	gone.Put<u32>(GROUP, 0x01234401);
	GuestMemory mem = gone;
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GetParam(), mem.Bytes(), Bit(Item::Speed), false));
	EXPECT_FALSE(display.Update(GetParam(), mem.Bytes(), 0, false));

	// It has to be so as well when the panel had it off before.
	mem = Burnout3WithASpeedometer();
	EXPECT_TRUE(display.Update(GetParam(), mem.Bytes(), Bit(Item::Speed), false));
	mem.Put(At(0x6683ec), 0.0f);
	EXPECT_TRUE(display.Update(GetParam(), mem.Bytes(), Bit(Item::Speed), false));
	EXPECT_EQ(mem.Bytes(), gone.Bytes());
	EXPECT_FALSE(display.Update(GetParam(), mem.Bytes(), 0, false));
}

TEST_P(Burnout3, SpeedometerComesBackWithoutItsList)
{
	const std::vector<u8> memory = Burnout3WithASpeedometer().Bytes();
	ExpectItemsComeBackWithout(GetParam(), memory, At(0x66ae10), 0);
	ExpectNothingIsWrittenTo(GetParam(), memory, At(0x66ae10), {GROUP + 4});
}

TEST_P(Burnout3, DisplayIsLeftAloneWhenItLooksDifferent)
{
	const std::tuple<u32, u32> wrong[] = {{At(0x66ae10), 0}, {At(0x66ae10) + 4, At(0x66a3d4)}, {At(0x66ae10) + 0x10, 2},
		{At(0x66ae10) + 0x10, 0x00010003}, {At(0x66ae10) + 0x10, 0x0001ffff}, {At(0x66a410), 0}, {At(0x66a410), 0xfffffff0}, {At(0x66a410), GROUPS + 4},
		{GROUP + 4, 0}};
	for (const auto& [address, value] : wrong)
	{
		GuestMemory mem = Burnout3WithASpeedometer();
		mem.Put(address, value);
		const std::vector<u8> before = mem.Bytes();
		EXPECT_FALSE(OwnDisplay().Update(GetParam(), mem.Bytes(), Bit(Item::Speed), false)) << std::hex << address << " " << value;
		EXPECT_EQ(mem.Bytes(), before);
	}
}

TEST_P(Burnout3, FollowsTheEuropeanFade)
{
	GuestMemory mem = Burnout3WithASpeedometer();
	if (GetParam() == Game::Burnout3)
	{
		mem.Put<u32>(0x66ae18, 0);
		EXPECT_TRUE(OwnDisplay().Update(GetParam(), mem.Bytes(), Bit(Item::Speed), false));
		return;
	}
	mem.Put<u32>(0x66b398, 0x700000);
	EXPECT_FALSE(OwnDisplay().Update(GetParam(), mem.Bytes(), Bit(Item::Speed), false));
	mem.Put(0x70001c, 1.0f);
	EXPECT_TRUE(OwnDisplay().Update(GetParam(), mem.Bytes(), Bit(Item::Speed), false));
	mem.Put<u32>(0x66b398, 0);
	mem.Put(0x1c, 1.0f);
	mem.Put<u32>(GROUP, 0);
	EXPECT_FALSE(OwnDisplay().Update(GetParam(), mem.Bytes(), Bit(Item::Speed), false));
}

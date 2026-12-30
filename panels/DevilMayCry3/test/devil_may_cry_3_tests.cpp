// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "panels/DevilMayCry3/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"
#include "GamePanels/Panel.h"

#include <set>

using namespace GamePanelTest;

namespace
{
	class DevilMayCry3 : public testing::TestWithParam<bool>
	{
	protected:
		const Game GAME = GetParam() ? Game::DevilMayCry3Europe : Game::DevilMayCry3;
		const Game SPECIAL = GetParam() ? Game::DevilMayCry3SpecialEurope : Game::DevilMayCry3Special;
	};
	INSTANTIATE_TEST_SUITE_P(Regions, DevilMayCry3, testing::Bool());

	u32 Address(u32 us, u32 europe) { return DevilMayCry3::GetParam() ? europe : us; }

	struct Locations
	{
		u32 scene, mission, buttons, weapons, weapon_counts, styles, style_counts;
	};

	Locations Here()
	{
		if (DevilMayCry3::GetParam())
			return {0x1cb240c, 0x1cb2430, 0x668c1a, 0x5784c0, 0x5784a0, 0x578a00, 0x5789e0};
		return {0x1caff0c, 0x1caff30, 0x66671a, 0x576420, 0x576400, 0x576960, 0x576940};
	}

	constexpr u32 PLAY = 0x00e66640, IN_PLAY = PLAY + 0x140, RECORD = 0x00731670, KEEPER = 0x007317c0, DANTE = 0x01783200;
	constexpr u32 COCKPIT = 0x018d6c00;
	constexpr u32 HEALTH = DANTE + 0x2ad4, HEALTH_CAP = DANTE + 0x2aa8, TRIGGER = DANTE + 0x28c4, TRIGGER_CAP = DANTE + 0x28c8;
	constexpr u32 STYLE = DANTE + 0x3c6c, STYLE_LEVEL = DANTE + 0x3c74, EXPERIENCE = DANTE + 0x3c7c, SKILLS = DANTE + 0x29f8;
	constexpr u32 MELEE_IN_HAND = DANTE + 0x3d4a, GUN_IN_HAND = DANTE + 0x3d4b, ARMS = DANTE + 0x3d4c, ARM_LEVELS = DANTE + 0x3d6d;
	constexpr u8 SWORDMASTER = 0, GUNSLINGER = 1, TRICKSTER = 2, ROYALGUARD = 3;

	/// The parts of the game's display by their places, and what the panel has in their place.
	constexpr struct
	{
		u32 at;
		Item item;
	} PARTS[] = {{0x6c0, Item::Health}, {0xcc0, Item::Health}, {0x12c0, Item::Health}, {0x18c0, Item::Health}, {0x1ec0, Item::Health},
		{0x24c0, Item::Health}, {0x2ac0, Item::Magic}, {0x30c0, Item::Style}, {0x36c0, Item::Money}, {0x48c0, Item::Magic},
		{0x4ec0, Item::Magic}};

	void PutLine(GuestMemory& mem, u32 at, u8 sheet, u8 cell, u32 number, u32 condition)
	{
		mem.Put<std::array<u8, 4>>(at, {sheet, cell, 1, 2});
		mem.Put<std::array<u32, 3>>(at + 4, {number, 0, condition});
	}

	/// Mission 2 with the first sword and the pistols.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put<u32>(Here().scene, IN_PLAY);
		mem.Put<u32>(PLAY, Address(0x5a7a70, 0x5a9f00));
		mem.Put<u8>(PLAY + 0x18, 1);
		mem.Put<u32>(IN_PLAY + 4, RECORD);
		mem.Put<u32>(IN_PLAY + 0xc, DANTE);
		mem.Put<u32>(IN_PLAY + 0x18, KEEPER);
		mem.Put<u32>(RECORD, Address(0x5a7970, 0x5a9e00));
		mem.Put<u32>(DANTE, Address(0x5a8140, 0x5aa5d0));
		mem.Put<u32>(Here().mission, 2);
		mem.Put(HEALTH, 4321.4f);
		mem.Put(HEALTH_CAP, 6000.0f);
		mem.Put(TRIGGER, 2500.0f);
		mem.Put(TRIGGER_CAP, 3000.0f);
		mem.Put<u8>(STYLE, TRICKSTER);
		mem.Put(EXPERIENCE, 2996.0f);
		for (u32 style = 0; style < 6; style++)
			mem.Put(Address(0x5459c0, 0x547a40) + style * 8, std::array<float, 2>{30000, 99999});
		mem.Put<s32>(RECORD + 0x1c, 2920);
		constexpr std::array<u8, 20> items = {0, 1, 0, 0, 0, 2, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 5, 6, 7};
		mem.Put(RECORD + 0x20, items);
		mem.Put<u8>(GUN_IN_HAND, 2);
		mem.Put<std::array<s8, 5>>(ARMS, {0, -1, 5, -1, -1});
		mem.Put<std::array<u16, 15>>(Here().buttons, {0x1000, 0x4000, 0x2000, 0x8000, 0x10, 0x40, 0x20, 0x80, 4, 1, 0x200, 8, 2, 0x400, 0x100});

		mem.Put<std::array<u32, 5>>(Here().weapon_counts, {5, 3, 2, 2, 2});
		PutLine(mem, Here().weapons, 22, 0, 20160, 0);
		PutLine(mem, Here().weapons + 0x10, 22, 2, 20162, 0);
		PutLine(mem, Here().weapons + 0x20, 22, 5, 20165, 0x4007);
		PutLine(mem, Here().weapons + 0x30, 23, 8, 20168, 0);
		PutLine(mem, Here().weapons + 0x40, 23, 10, 20170, 0x40d2);
		PutLine(mem, Here().weapons + 0xe0, 21, 0, 20180, 0x8017);
		PutLine(mem, Here().weapons + 0xf0, 21, 1, 20181, 0x8017);
		PutLine(mem, Here().weapons + 0x100, 21, 5, 20185, 0x4027);

		// Trickster comes first in the menu, although it is the third by its number.
		mem.Put<std::array<u32, 6>>(Here().style_counts, {4, 7, 6, 2, 2, 2});
		constexpr u32 list = 0x190;
		PutLine(mem, Here().styles + 0x10, 34, 1, 20311, 0);
		PutLine(mem, Here().styles + 0x20, 34, 3, 20313, 0x121f);
		PutLine(mem, Here().styles + 0x30, 34, 5, 20315, 0x122f);
		PutLine(mem, Here().styles + list + 0x10, 35, 0, 20361, 0);
		PutLine(mem, Here().styles + list + 0x20, 35, 2, 20363, 0x101f);
		PutLine(mem, Here().styles + list + 0x30, 35, 3, 20364, 0x102f);
		PutLine(mem, Here().styles + list + 0x40, 35, 5, 20366, 0x8017);
		PutLine(mem, Here().styles + list + 0x50, 35, 6, 20367, 0x1011);
		PutLine(mem, Here().styles + list + 0x60, 36, 0, 20369, 0x1021);
		PutLine(mem, Here().styles + 2 * list + 0x10, 40, 1, 20331, 0);
		PutLine(mem, Here().styles + 2 * list + 0x20, 40, 6, 20336, 0x801d);
		PutLine(mem, Here().styles + 2 * list + 0x30, 41, 1, 20339, 0x1126);
		PutLine(mem, Here().styles + 2 * list + 0x40, 42, 1, 20347, 0x8021);
		PutLine(mem, Here().styles + 2 * list + 0x50, 42, 2, 20348, 0x1119);
		for (u32 i = 3; i < 6; i++)
			PutLine(mem, Here().styles + i * list + 0x10, 43, i, 20400 + i, 0);
		return mem;
	}

	GuestMemory WithDisplay(u32 hidden = 0)
	{
		GuestMemory mem = Playing();
		mem.Put<u32>(KEEPER + 0x6a8, COCKPIT);
		mem.Put<u32>(COCKPIT, Address(0x5aba40, 0x5aded0));
		for (u32 i = 0; i < 13; i++)
		{
			const u32 at = COCKPIT + 0x6c0 + i * 0x600;
			mem.Put<u32>(at, Address(0x5a8650, 0x5aaae0));
			mem.Put<u32>(at + 8, 0x02010003);
			mem.Put<u32>(at + 0x24, 0x00f4b000 + i * 0x400);
		}
		for (const auto& part : PARTS)
		{
			if (hidden & Bit(part.item))
				mem.Put<u32>(COCKPIT + part.at + 8, 0x02000003);
		}
		return mem;
	}

	std::vector<u32> NumbersOf(const Frame& f, u32 from, u32 count)
	{
		std::vector<u32> numbers;
		for (u32 i = 0; i < count; i++)
			numbers.push_back(f[Points + DEVIL_MOVES + from + i] & 0xffff);
		return numbers;
	}

	std::vector<u32> WeaponMoves(const Frame& f) { return NumbersOf(f, 0, f[Moves]); }
	std::vector<u32> StyleMovesOf(const GuestMemory& mem)
	{
		const Frame f = mem.Read(DevilMayCry3::GetParam() ? Game::DevilMayCry3Europe : Game::DevilMayCry3);
		return NumbersOf(f, f[Moves], f[StyleMoves]);
	}
	using Numbers = std::vector<u32>;
} // namespace

TEST(GamePanels, DevilMayCry3RecognizesTheEuropeanPrograms)
{
	EXPECT_EQ(Identify("SLES-53038", 0x7ADCB24A), Game::DevilMayCry3Europe);
	EXPECT_EQ(Identify("SLES-54186", 0x18C9343F), Game::DevilMayCry3SpecialEurope);
	EXPECT_EQ(Identify("SLES-53038", 0x18C9343F), Game::None);
	EXPECT_EQ(Identify("SLES-54186", 0x7ADCB24A), Game::None);
	EXPECT_EQ(Identify("SLUS-20964", 0x7ADCB24A), Game::None);
	EXPECT_EQ(Identify("SLUS-21361", 0x18C9343F), Game::None);
}

TEST_P(DevilMayCry3, ReadsWhatHeHas)
{
	const Frame f = Playing().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 4322);
	EXPECT_EQ(f[Capacity], 6000);
	EXPECT_EQ(f[Magic], 2500);
	EXPECT_EQ(f[MagicCap], 3000);
	EXPECT_EQ(f[Triggered], 0);
	EXPECT_EQ(f[Style], 2);
	EXPECT_EQ(f[StyleLevel], 0);
	EXPECT_EQ(f[Experience], 2996);
	EXPECT_EQ(f[ExperienceCap], 30000);
	EXPECT_EQ(f[Money], 2920);
	EXPECT_EQ(f[Scene], 2);
	EXPECT_EQ(f[Points], s32(DEVIL_IN_HAND)) << "the first sword";
	EXPECT_EQ(f[Points + 1], -1);
	EXPECT_EQ(f[Points + 2], s32(5 | DEVIL_IN_HAND));
	EXPECT_EQ(f[Points + 3], -1);
	constexpr s32 counts[DEVIL_ITEMS] = {3, 5, 6, 7, 4};
	for (u32 i = 0; i < DEVIL_ITEMS; i++)
		EXPECT_EQ(f[Points + DEVIL_ARMS + i], counts[i]) << i;
}

TEST_P(DevilMayCry3, IsInvalidOutsideOfPlay)
{
	const GuestMemory good = Playing();
	for (const u8 state : {0, 2, 3, 6, 12})
		ExpectRejected(good, GAME, PLAY + 0x18, state, "a menu, the results, loading");
	ExpectRejected<u8>(good, GAME, IN_PLAY + 0x9, 1, "the display is held");
	ExpectRejected<u8>(good, GAME, IN_PLAY + 0xa, 1, "a scene without the display");
	for (const u32 pointer : {Here().scene, IN_PLAY + 0x4, IN_PLAY + 0xc})
	{
		for (const u32 wild : {0u, 3u, 0xfffffffcu, 0x00900000u})
			ExpectRejected(good, GAME, pointer, wild, "bad pointer");
	}
	for (const u32 object : {PLAY, RECORD, DANTE})
		ExpectRejected<u32>(good, GAME, object, Address(0x5a7940, 0x5a9dd0), "an object of another class");
	ExpectRejected<u32>(good, GAME, Here().mission, 0, "no mission");
	ExpectRejected<u32>(good, GAME, Here().mission, 21, "no such mission");
}

TEST_P(DevilMayCry3, IsInvalidWithWildValues)
{
	const GuestMemory good = Playing();
	for (const float health : {-1.0f, 6000.5f, NOT_A_NUMBER})
		ExpectRejected(good, GAME, HEALTH, health, "health");
	ExpectRejected(good, GAME, HEALTH_CAP, 20001.0f, "more health than there can be");
	GuestMemory none = good;
	none.Put(HEALTH, 0.0f);
	EXPECT_EQ(none.Read(GAME)[Valid], 1);
	ExpectRejected(none, GAME, HEALTH_CAP, 0.0f, "no health at all");
	for (const float trigger : {-1.0f, 3000.5f, NOT_A_NUMBER})
		ExpectRejected(good, GAME, TRIGGER, trigger, "devil trigger");
	ExpectRejected(good, GAME, TRIGGER_CAP, 10001.0f, "more devil trigger than there can be");
	GuestMemory other = good; // with numbers where those of a seventh style would be
	other.Put(Address(0x5459c0, 0x547a40) + 6 * 8, std::array<float, 2>{30000, 99999});
	ExpectRejected<u8>(other, GAME, STYLE, 6, "no such style");
	ExpectRejected<u8>(good, GAME, STYLE_LEVEL, 3, "no such level");
	for (const float experience : {-1.0f, 30001.0f, NOT_A_NUMBER})
		ExpectRejected(good, GAME, EXPERIENCE, experience, "experience");
	for (const float needed : {0.0f, 1000000.0f, NOT_A_NUMBER})
		ExpectRejected(good, GAME, Address(0x5459c0, 0x547a40) + TRICKSTER * 8, needed, "the experience it takes");
	none = good;
	none.Put(EXPERIENCE, 0.0f);
	ExpectRejected(none, GAME, Address(0x5459c0, 0x547a40) + TRICKSTER * 8, 0.0f, "it takes none");
	for (const s32 orbs : {-1, 10000000})
		ExpectRejected(good, GAME, RECORD + 0x1c, orbs, "red orbs");
	// Lists where those of a sixth weapon and of the one before the first would be.
	other = good;
	other.Put<u32>(Here().weapon_counts + 5 * 4, 2);
	PutLine(other, Here().weapons + (5 * 14 + 1) * 0x10, 22, 0, 20160, 0);
	other.Put<u32>(Here().weapon_counts - 4, 2);
	PutLine(other, Here().weapons - 13 * 0x10, 22, 0, 20160, 0);
	ExpectRejected<u8>(other, GAME, MELEE_IN_HAND, 2, "no such place");
	ExpectRejected<u8>(other, GAME, MELEE_IN_HAND, 1, "nothing there");
	for (const u8 gun : {0, 1, 3, 4})
		ExpectRejected(good, GAME, GUN_IN_HAND, gun, "no gun there");
	for (const s8 arm : {-2, 5, 10})
		ExpectRejected(good, GAME, ARMS + 1, arm, "not a weapon for melee");
	for (const s8 arm : {-2, 4, 10})
		ExpectRejected(good, GAME, ARMS + 3, arm, "not a gun");
	for (const u16 button : {0, 0x30})
		ExpectRejected(good, GAME, Here().buttons + 11 * 2, button, "not one button");
	for (const u32 count : {0u, 1u, 15u, ~0u})
		ExpectRejected(good, GAME, Here().weapon_counts, count, "a list of moves of another length");
	other = good;
	for (u32 i = 5; i < 14; i++)
		PutLine(other, Here().weapons + i * 0x10, 22, 0, 20160, 0);
	other.Put<u32>(Here().weapon_counts, 14);
	EXPECT_EQ(other.Read(GAME)[Moves], 11);
	ExpectRejected<u32>(other, GAME, Here().weapon_counts, 15, "a list that goes on into the next one");
	for (const u32 count : {0u, 1u, 26u, ~0u})
		ExpectRejected(good, GAME, Here().style_counts, count, "a list of moves of another length");
	for (const u32 number : {0u, 19999u, 21000u})
	{
		ExpectRejected(good, GAME, Here().weapons + 0x14, number, "not a move");
		ExpectRejected(good, GAME, Here().styles + 0x14, number, "not a move");
	}
	ExpectRejected<u8>(good, GAME, Here().weapons + 0x10, 64, "no such picture");
}

TEST_P(DevilMayCry3, GoesToTheEndsOfItsValues)
{
	GuestMemory mem = Playing();
	mem.Put(HEALTH, 0.2f);
	mem.Put(TRIGGER, 0.0f);
	mem.Put(TRIGGER_CAP, 0.0f);
	mem.Put<u32>(Here().mission, 1);
	mem.Put(EXPERIENCE, 0.0f);
	Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 1) << "he is alive";
	mem.Put(HEALTH, 0.0f);
	EXPECT_EQ(mem.Read(GAME)[Health], 0) << "he falls";
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	EXPECT_EQ(f[MagicCap], 0) << "the story has not given it to him yet";

	mem.Put(HEALTH, 20000.0f);
	mem.Put(HEALTH_CAP, 20000.0f);
	mem.Put(TRIGGER, 10000.0f);
	mem.Put(TRIGGER_CAP, 10000.0f);
	mem.Put<u8>(DANTE + 0x28a7, 1);
	mem.Put<u32>(Here().mission, 20);
	mem.Put<u8>(STYLE_LEVEL, 1);
	mem.Put(EXPERIENCE, 45000.0f);
	mem.Put<s32>(RECORD + 0x1c, 9999999);
	f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 20000);
	EXPECT_EQ(f[Magic], 10000);
	EXPECT_EQ(f[Triggered], 1);
	EXPECT_EQ(f[ExperienceCap], 99999);
	EXPECT_EQ(f[Money], 9999999);

	mem.Put<u8>(STYLE_LEVEL, 2);
	mem.Put(EXPERIENCE, 99999.0f);
	f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Experience], 99999);
	EXPECT_EQ(f[ExperienceCap], 0) << "the last level";
}

TEST_P(DevilMayCry3, KnowsTheWeaponsInHandAndTheirLevels)
{
	GuestMemory mem = Playing();
	mem.Put<std::array<s8, 5>>(ARMS, {4, 1, 9, 6, -1});
	mem.Put<std::array<s8, 5>>(ARM_LEVELS, {0, 0, 1, 2, 0});
	mem.Put<u8>(MELEE_IN_HAND, 1);
	mem.Put<u8>(GUN_IN_HAND, 3);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Points], 4);
	EXPECT_EQ(f[Points + 1], s32(1 | DEVIL_IN_HAND));
	EXPECT_EQ(f[Points + 2], s32(9 | 1 << DEVIL_ARM_LEVEL));
	EXPECT_EQ(f[Points + 3], s32(6 | 2 << DEVIL_ARM_LEVEL | DEVIL_IN_HAND));
}

TEST_P(DevilMayCry3, HasTheButtonsThePlayerChose)
{
	GuestMemory mem = Playing();
	const auto button = [](const Frame& f, DevilControl control) { return f[Controls] >> (4 * static_cast<u32>(control)) & 15; };
	Frame f = mem.Read(GAME);
	constexpr s32 usual[] = {4, 5, 6, 7, 3, 2, 0, 1};
	for (u32 i = 0; i < std::size(usual); i++)
		EXPECT_EQ(button(f, static_cast<DevilControl>(i)), usual[i]) << i;
	mem.Put<u16>(Here().buttons + 4 * 2, 0x80); // melee and the gun the other way round
	mem.Put<u16>(Here().buttons + 7 * 2, 0x10);
	mem.Put<u16>(Here().buttons + 12 * 2, 0x8000);
	f = mem.Read(GAME);
	EXPECT_EQ(button(f, DevilControl::Melee), 7);
	EXPECT_EQ(button(f, DevilControl::Gun), 4);
	EXPECT_EQ(button(f, DevilControl::OtherMelee), 15);
}

TEST_P(DevilMayCry3, ListsTheMovesHeHasWithTheWeaponInHand)
{
	GuestMemory mem = Playing();
	EXPECT_EQ(WeaponMoves(mem.Read(GAME)), (Numbers{20162, 20168}));
	EXPECT_EQ(mem.Read(GAME)[Points + DEVIL_MOVES], s32(20162 | 22 << DEVIL_SHEET | 2 << DEVIL_CELL));
	EXPECT_EQ(mem.Read(GAME)[Points + DEVIL_MOVES + 1], s32(20168 | 23 << DEVIL_SHEET)) << "the ninth name is the first of its picture";
	mem.Put<u32>(SKILLS, 1u << 7);
	EXPECT_EQ(WeaponMoves(mem.Read(GAME)), (Numbers{20162, 20165, 20168})) << "bought";
	mem.Put<u32>(SKILLS + 0xd2 / 32 * 4, 1u << 0xd2 % 32);
	EXPECT_EQ(WeaponMoves(mem.Read(GAME)), (Numbers{20162, 20165, 20168, 20170}));

	mem.Put<s8>(ARMS + 1, 1);
	EXPECT_EQ(WeaponMoves(mem.Read(GAME)), (Numbers{20162, 20165, 20168, 20170})) << "carried, not in hand";
	mem.Put<u8>(MELEE_IN_HAND, 1);
	EXPECT_EQ(WeaponMoves(mem.Read(GAME)), (Numbers{20181}));
	mem.Put<u32>(SKILLS + 4, 1u << 7);
	EXPECT_EQ(WeaponMoves(mem.Read(GAME)), (Numbers{20181, 20185}));
}

TEST_P(DevilMayCry3, ListsTheMovesOfTheStyleByItsLevelAndTheWeapons)
{
	GuestMemory mem = Playing();
	EXPECT_EQ(StyleMovesOf(mem), (Numbers{20311}));
	mem.Put<u32>(Here().styles + 0x1c, 0x8019);
	EXPECT_EQ(StyleMovesOf(mem), (Numbers{20311})) << "the item is not a weapon";
	mem.Put<u8>(STYLE_LEVEL, 1);
	EXPECT_EQ(StyleMovesOf(mem), (Numbers{20311, 20313}));
	mem.Put<u8>(STYLE_LEVEL, 2);
	EXPECT_EQ(StyleMovesOf(mem), (Numbers{20311, 20313, 20315}));

	mem.Put<u8>(STYLE, SWORDMASTER);
	mem.Put<s8>(ARMS + 1, 1);
	EXPECT_EQ(StyleMovesOf(mem), (Numbers{20361, 20363, 20364}));
	mem.Put<u8>(MELEE_IN_HAND, 1);
	EXPECT_EQ(StyleMovesOf(mem), (Numbers{20366, 20367, 20369}));
	mem.Put<u8>(STYLE_LEVEL, 0);
	EXPECT_EQ(StyleMovesOf(mem), (Numbers{20366}));
	mem.Put<u8>(MELEE_IN_HAND, 0);
	EXPECT_EQ(StyleMovesOf(mem), (Numbers{20361}));

	mem.Put<u8>(STYLE, GUNSLINGER);
	mem.Put<s8>(ARMS + 3, 6);
	EXPECT_EQ(StyleMovesOf(mem), (Numbers{20331}));
	mem.Put<u8>(GUN_IN_HAND, 3);
	EXPECT_EQ(StyleMovesOf(mem), (Numbers{20336}));
	mem.Put<u8>(STYLE_LEVEL, 2);
	EXPECT_EQ(StyleMovesOf(mem), (Numbers{20336, 20339}));
	mem.Put<s8>(ARMS + 3, 9);
	EXPECT_EQ(StyleMovesOf(mem), (Numbers{20347, 20348}));

	for (const u8 style : {ROYALGUARD, u8(4), u8(5)})
	{
		mem.Put(STYLE, style);
		EXPECT_EQ(StyleMovesOf(mem), (Numbers{20400u + style}));
	}
}

TEST_P(DevilMayCry3, ItsDisplayLeavesTheScreen)
{
	constexpr u32 all = Bit(Item::Health) | Bit(Item::Magic) | Bit(Item::Style) | Bit(Item::Money);
	ExpectTheReaderDoesNotNotice(GAME, WithDisplay().Bytes());
	GuestMemory mem = WithDisplay();
	OwnDisplay display;
	for (const u32 items : {Bit(Item::Health), Bit(Item::Magic), Bit(Item::Style), Bit(Item::Money), all})
	{
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), items, false));
		EXPECT_EQ(mem.Bytes(), WithDisplay(items).Bytes()) << items;
	}
	mem = WithDisplay(all);
	mem.Put<u8>(PLAY + 0x18, 2);
	EXPECT_TRUE(AfterLoading().Update(GAME, mem.Bytes(), 0, false)) << "it comes back in a menu too";
	mem.Put<u8>(PLAY + 0x18, 1);
	EXPECT_EQ(mem.Bytes(), WithDisplay().Bytes());
}

TEST_P(DevilMayCry3, ItsDisplayComesBackWithoutItsList)
{
	ExpectItemsComeBackWithout(GAME, WithDisplay().Bytes(), KEEPER + 0x6a8, 0);
	ExpectItemsComeBackWithout(GAME, WithDisplay().Bytes(), Here().scene, 0);
	ExpectNothingIsWrittenTo(GAME, WithDisplay().Bytes(), KEEPER + 0x6a8,
		{COCKPIT + 0x6c0 + 0x24, COCKPIT + 0xcc0 + 0x24, COCKPIT + 0x12c0 + 0x24, COCKPIT + 0x18c0 + 0x24, COCKPIT + 0x1ec0 + 0x24,
			COCKPIT + 0x24c0 + 0x24, COCKPIT + 0x2ac0 + 0x24, COCKPIT + 0x30c0 + 0x24, COCKPIT + 0x36c0 + 0x24, COCKPIT + 0x48c0 + 0x24,
			COCKPIT + 0x4ec0 + 0x24});
}

TEST_P(DevilMayCry3, ItsDisplayIsLeftAloneWhenItLooksDifferent)
{
	const auto expect_untouched = [this](u32 address, u32 value) {
		GuestMemory mem = WithDisplay();
		mem.Put(address, value);
		const std::vector<u8> before = mem.Bytes();
		EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ~Bit(Item::Other), false)) << std::hex << address << " " << value;
		EXPECT_FALSE(AfterLoading().Update(GAME, mem.Bytes(), 0, false)) << std::hex << address << " " << value;
		EXPECT_EQ(mem.Bytes(), before) << std::hex << address << " " << value;
	};
	for (const u32 address : {Here().scene, IN_PLAY + 0x18, KEEPER + 0x6a8, COCKPIT})
	{
		for (const u32 value : {0u, 3u, 0x01fffff0u, 0x00900000u})
			expect_untouched(address, value);
	}
	for (const auto& part : PARTS)
	{
		expect_untouched(COCKPIT + part.at, Address(0x5a8640, 0x5aaad0));
		expect_untouched(COCKPIT + part.at + 8, 0x00020000);
	}
}

TEST_P(DevilMayCry3, NeverFollowsANullDisplayPointer)
{
	GuestMemory mem = WithDisplay();
	// Leave convincing data at the offsets from zero and a partial display at the end of memory.
	mem.Put<u32>(Here().scene, 0);
	mem.Put<u32>(0x18, KEEPER);
	EXPECT_TRUE(FindPanel(GAME)->switches(Memory{mem.Bytes()}).empty());
	EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ~0u, false));
	mem.Put<u32>(Here().scene, IN_PLAY);
	mem.Put<u32>(IN_PLAY + 0x18, 0);
	mem.Put<u32>(0x6a8, COCKPIT);
	EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ~0u, false));
	mem.Put<u32>(IN_PLAY + 0x18, KEEPER);
	for (const u32 fake : {0u, GamePanels::MEMORY_SIZE - 0x5000})
	{
		std::memcpy(&mem.Bytes()[fake], &mem.Bytes()[COCKPIT], 0x5000);
		mem.Put<u32>(KEEPER + 0x6a8, fake);
		EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ~0u, false));
	}
}

TEST(DevilMayCry3Disc, ReadsTheCardOfItsMissionFromTheDisc)
{
	constexpr Game GAME = Game::DevilMayCry3;
	std::set<u32> asked;
	const SectorReader read = [&](u32 sector, std::span<u8> dest) {
		asked.insert(sector);
		std::ranges::fill(dest, u8(0));
		return true;
	};
	Collector out;
	EXPECT_FALSE(PublishDisc(GAME, read, out.Sink(), 1)) << "not the game's";
	EXPECT_EQ(asked, (std::set<u32>{1601761}));
	EXPECT_FALSE(PublishDisc(GAME, read, out.Sink(), 20));
	EXPECT_EQ(asked, (std::set<u32>{1601761, 1621673}));
	EXPECT_TRUE(out.pictures.empty());
	asked.clear();
	for (const s32 scene : {0, 21, -1})
		EXPECT_FALSE(PublishDisc(GAME, read, out.Sink(), scene));
	EXPECT_EQ(asked, (std::set<u32>{1766754})) << "without a mission there is no card, only the rest";
	Disc disc;
	ForceChecksum(disc.Add(1601761, 263248), 0xfb278a97);
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), out.Sink(), 1)) << "the card alone";
	ASSERT_EQ(out.pictures.size(), 1u);
	EXPECT_EQ(out.pictures[0].name, "mission");
}

namespace
{
	constexpr u32 SPECIAL_COCKPIT = KEEPER + 0x790, VERGILS_HAND = DANTE + 0x3d4a, VERGILS_ARMS = DANTE + 0x3d4f;

	/// The same on the disc of the Special Edition, whose lists number the pictures of each weapon and each style of Dante from 0, and those of Vergil's weapons in one go.
	GuestMemory PlayingSpecial(bool vergil)
	{
		GuestMemory mem = Playing();
		mem.Put<u32>(Here().scene, 0);
		mem.Put<u32>(Address(0x1d0d70c, 0x1d1000c), IN_PLAY);
		mem.Put<u32>(PLAY, Address(0x601f80, 0x6045b0));
		mem.Put<u32>(RECORD, Address(0x601e80, 0x6044b0));
		mem.Put<u32>(DANTE, vergil ? Address(0x615e70, 0x6184d0) : Address(0x602650, 0x604c80));
		mem.Put<u32>(Address(0x1d0d730, 0x1d10030), 2);
		mem.Put<std::array<u8, 4>>(DANTE + 0x3d4a, {0, 0, 0, 0});
		mem.Put<u8>(DANTE + 0x3d4e, 2);
		mem.Put<std::array<s8, 5>>(VERGILS_ARMS, {0, -1, 5, -1, -1});
		for (u32 style = 0; style < 6; style++)
			mem.Put(Address(0x594850, 0x5967e0) + style * 8, std::array<float, 2>{30000, 99999});
		mem.Put<std::array<u16, 15>>(Address(0x6c37da, 0x6c609a), {0x1000, 0x4000, 0x2000, 0x8000, 0x10, 0x40, 0x20, 0x80, 4, 1, 0x200, 8, 2, 0x400, 0x100});

		mem.Put<std::array<u32, 8>>(Address(0x5ca270, 0x5cc760), {3, 2, 2, 2, 2, 3, 2, 2});
		constexpr u8 sheets[] = {22, 21, 23, 25, 26};
		for (u32 i = 0; i < std::size(sheets); i++)
			PutLine(mem, Address(0x5ca2a0, 0x5cc790) + i * 0xe0 + 0x10, 0, 1, 20161 + i * 20, 0);
		PutLine(mem, Address(0x5ca2a0, 0x5cc790) + 0x20, 1, 8, 20168, 0);
		for (u32 i = 0; i < 3; i++)
			PutLine(mem, Address(0x5ca700, 0x5ccbf0) + i * 0x80 + 0x10, i, 1, 20161 + i * 20, 0);
		PutLine(mem, Address(0x5ca700, 0x5ccbf0) + 0x20, 0, 3, 20163, 0x4007);
		mem.Put<u32>(Address(0x5ca894, 0x5ccd84), 3);
		PutLine(mem, Address(0x5ca950, 0x5cce40) + 0x10, 0, 1, 20261, 0);
		PutLine(mem, Address(0x5ca950, 0x5cce40) + 0x20, 0, 2, 20262, 0x4035);
		mem.Put<std::array<u32, 7>>(Address(0x5ca9a0, 0x5cce90), {2, 2, 2, 2, 2, 2, 4});
		for (u32 i = 0; i < 6; i++)
			PutLine(mem, Address(0x5ca9d0, 0x5ccec0) + i * 0x190 + 0x10, 0, 1, 20311 + i, 0);
		PutLine(mem, Address(0x5cb330, 0x5cd820) + 0x10, 0, 1, 20311, 0);
		PutLine(mem, Address(0x5cb330, 0x5cd820) + 0x20, 0, 2, 20312, 0x121f);
		PutLine(mem, Address(0x5cb330, 0x5cd820) + 0x30, 0, 3, 20313, 0x122f);

		mem.Put<u32>(SPECIAL_COCKPIT, COCKPIT);
		mem.Put<u32>(COCKPIT, Address(0x605fe0, 0x608610));
		for (u32 i = 0; i < 13; i++)
		{
			mem.Put<u32>(COCKPIT + 0x6c0 + i * 0x600, Address(0x602b80, 0x6051b0));
			mem.Put<u32>(COCKPIT + 0x6c0 + i * 0x600 + 8, 0x02010003);
		}
		return mem;
	}
	constexpr s32 Move(u32 number, u32 sheet, u32 cell) { return number | sheet << DEVIL_SHEET | cell << DEVIL_CELL; }
} // namespace

TEST_P(DevilMayCry3, ReadsDanteInTheSpecialEdition)
{
	GuestMemory mem = PlayingSpecial(false);
	mem.Put<u8>(VERGILS_HAND, 1); // says nothing about Dante
	Frame f = mem.Read(SPECIAL);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 4322);
	EXPECT_EQ(f[Scene], 2);
	EXPECT_EQ(f[Money], 2920);
	EXPECT_EQ(f[Style], TRICKSTER);
	EXPECT_EQ(f[ExperienceCap], 30000);
	EXPECT_EQ(f[Controls], 0x10237654);
	EXPECT_EQ(f[Points], s32(DEVIL_IN_HAND));
	EXPECT_EQ(f[Points + 1], -1);
	EXPECT_EQ(f[Points + 2], s32(5 | DEVIL_IN_HAND));
	ASSERT_EQ(f[Moves], 2);
	EXPECT_EQ(f[Points + DEVIL_MOVES], Move(20161, 22, 1));
	EXPECT_EQ(f[Points + DEVIL_MOVES + 1], Move(20168, 23, 0));
	constexpr s32 sheets[] = {22, 21, 23, 25, 26};
	for (s8 arm = 1; arm < 5; arm++)
	{
		mem.Put(VERGILS_ARMS + 1, arm);
		mem.Put<u8>(DANTE + 0x3d4d, 1);
		f = mem.Read(SPECIAL);
		ASSERT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Points + DEVIL_MOVES], Move(20161 + arm * 20, sheets[arm], 1));
	}
	// Style by style: the place in the menu and the picture.
	mem.Put<u8>(DANTE + 0x3d4d, 0);
	constexpr s32 lists[][2] = {{1, 34}, {2, 40}, {0, 34}, {3, 42}, {4, 42}, {5, 42}};
	for (u8 style = 0; style < 6; style++)
	{
		mem.Put(STYLE, style);
		f = mem.Read(SPECIAL);
		ASSERT_EQ(f[StyleMoves], 1);
		EXPECT_EQ(f[Points + DEVIL_MOVES + f[Moves]], Move(20311 + lists[style][0], lists[style][1], 1)) << int(style);
	}
	ExpectRejected<u32>(mem, SPECIAL, DANTE, Address(0x6066b0, 0x608ce0), "someone without weapons");
	EXPECT_EQ(mem.Read(GAME)[Valid], 0) << "the first disc";
}

TEST_P(DevilMayCry3, ReadsVergil)
{
	GuestMemory mem = PlayingSpecial(true);
	Frame f = mem.Read(SPECIAL);
	ASSERT_EQ(f[Valid], 0) << "with the weapons of Dante";
	mem.Put<std::array<s8, 5>>(VERGILS_ARMS, {11, 12, 13, -1, -1});
	const GuestMemory good = mem;
	for (u8 hand = 0; hand < 3; hand++)
	{
		mem.Put(VERGILS_HAND, hand);
		f = mem.Read(SPECIAL);
		ASSERT_EQ(f[Valid], 1);
		for (s32 i = 0; i < 3; i++)
			EXPECT_EQ(f[Points + i], s32((10 + i) | (i == hand ? DEVIL_IN_HAND : 0)));
		EXPECT_EQ(f[Points + 3], s32(13 | DEVIL_IN_HAND)) << "his swords are always there";
		ASSERT_EQ(f[Moves], 1);
		EXPECT_EQ(f[Points + DEVIL_MOVES], Move(21161 + hand * 20, 50 + hand, 1));
		ASSERT_EQ(f[StyleMoves], 2);
		EXPECT_EQ(f[Points + DEVIL_MOVES + 1], Move(21311, 54, 1));
		EXPECT_EQ(f[Points + DEVIL_MOVES + 2], Move(21261, 53, 1));
	}
	EXPECT_EQ(f[Style], 6);
	mem = good;
	mem.Put<u32>(SKILLS, 1u << 7);
	mem.Put<u32>(SKILLS + 4, 1u << 0x15);
	EXPECT_EQ(NumbersOf(mem.Read(SPECIAL), 0, 4), (Numbers{21161, 21163, 21311, 21261}));
	EXPECT_EQ(mem.Read(SPECIAL)[StyleMoves], 3) << "bought for the swords";
	mem.Put<u8>(STYLE_LEVEL, 2);
	EXPECT_EQ(NumbersOf(mem.Read(SPECIAL), 2, 5), (Numbers{21311, 21312, 21313, 21261, 21262}));

	mem = good;
	mem.Put<u8>(STYLE, SWORDMASTER);
	EXPECT_EQ(mem.Read(SPECIAL)[StyleMoves], 2) << "his moves are not those of a weapon of Dante";
	ExpectRejected<u8>(good, SPECIAL, VERGILS_HAND, 3, "he has three");
	mem.Put<u32>(Address(0x5ca284, 0x5cc774) + 4 * 4, 2);
	PutLine(mem, Address(0x5ca700, 0x5ccbf0) + 4 * 0x80 + 0x10, 0, 1, 20161, 0);
	ExpectRejected<u8>(mem, SPECIAL, VERGILS_HAND, 4, "even when a later list looks valid");
	for (u32 i = 0; i < 3; i++)
		ExpectRejected<s8>(good, SPECIAL, VERGILS_ARMS + i, 5, "not his");
	for (const u32 count : {Address(0x5ca284, 0x5cc774), Address(0x5ca9b8, 0x5ccea8), Address(0x5ca894, 0x5ccd84)})
		ExpectRejected<u32>(good, SPECIAL, count, 40, "a list of moves of another length");
}

TEST_P(DevilMayCry3, TheDisplayOfTheSpecialEditionLeavesTheScreen)
{
	constexpr u32 all = Bit(Item::Health) | Bit(Item::Magic) | Bit(Item::Style) | Bit(Item::Money);
	const GuestMemory shown = PlayingSpecial(false);
	ExpectTheReaderDoesNotNotice(SPECIAL, shown.Bytes());
	GuestMemory mem = shown;
	OwnDisplay display;
	EXPECT_TRUE(display.Update(SPECIAL, mem.Bytes(), all, false));
	for (const auto& part : PARTS)
	{
		u32 word;
		std::memcpy(&word, &mem.Bytes()[COCKPIT + part.at + 8], 4);
		EXPECT_EQ(word, 0x02000003u) << std::hex << part.at;
	}
	EXPECT_TRUE(AfterLoading().Update(SPECIAL, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), shown.Bytes());
	ExpectItemsComeBackWithout(SPECIAL, shown.Bytes(), SPECIAL_COCKPIT, 0);
}

TEST(DevilMayCry3Disc, ReadsTheCardsOfTheSpecialEdition)
{
	constexpr Game SPECIAL = Game::DevilMayCry3Special;
	std::set<u32> asked;
	const SectorReader read = [&](u32 sector, std::span<u8> dest) {
		asked.insert(sector);
		std::ranges::fill(dest, u8(0));
		return true;
	};
	Collector out;
	EXPECT_FALSE(PublishDisc(SPECIAL, read, out.Sink(), 1));
	EXPECT_FALSE(PublishDisc(SPECIAL, read, out.Sink(), 20));
	EXPECT_EQ(asked, (std::set<u32>{1836653, 1856565}));
}

// A disc in blocks of a megabyte costs time for each one that the reader comes back to.
TEST(DevilMayCry3Disc, ReadsThePicturesOfTheSpecialEditionInTheOrderOfTheDisc)
{
	constexpr Game SPECIAL = Game::DevilMayCry3Special;
	const auto pictures = GamePanels::FindPanel(SPECIAL)->pictures;
	EXPECT_EQ(pictures.size(), 54u);
	EXPECT_TRUE(std::ranges::is_sorted(pictures, {}, [](const GamePanels::DiscPicture& picture) { return picture.extent.sector; }));
}

TEST(DevilMayCry3Disc, FindsTheEuropeanMenusByArchiveNameAndChecksEachPicture)
{
	Disc disc;
	disc.AddAfs("GDATA.AFS", {{68, 32, "dummy"}, {100, 70016, "id633.pac"}, {300, 266624, "id201.pac"},
							   {600, 70016, "id100.pac"}, {700, 67008, "id634.pac"}}, true);
	ForceChecksum(disc.Add(101, 67008), 0x2a5a1adb);
	ForceChecksum(disc.Add(301, 263248), 0xfb278a97);
	ForceChecksum(disc.Add(601, 66864), 0x08a22d31);
	ForceChecksum(disc.Add(701, 67008), 0x1d6fdc8b); // outside the package

	for (Game game : {Game::DevilMayCry3Europe, Game::DevilMayCry3SpecialEurope})
	{
		Collector out;
		ASSERT_TRUE(PublishDisc(game, disc.Reader(), out.Sink(), 1));
		ASSERT_EQ(out.pictures.size(), 3u);
		EXPECT_EQ(out.pictures[0].name, "arm0");
		EXPECT_EQ(out.pictures[1].name, "mission");
		EXPECT_EQ(out.pictures[2].name, "gauges");
		Collector cancelled;
		cancelled.limit = 1;
		EXPECT_FALSE(PublishDisc(game, disc.Reader(), cancelled.Sink(), 1));
		EXPECT_EQ(cancelled.pictures.size(), 1u);
	}
	Collector no_mission;
	EXPECT_TRUE(PublishDisc(Game::DevilMayCry3Europe, disc.Reader(), no_mission.Sink(), 21));
	EXPECT_EQ(no_mission.pictures.size(), 2u);
	disc.At(101)[0]++;
	Collector out;
	ASSERT_TRUE(PublishDisc(Game::DevilMayCry3Europe, disc.Reader(), out.Sink(), 2));
	ASSERT_EQ(out.pictures.size(), 1u);
	EXPECT_EQ(out.pictures.front().name, "gauges");
	disc.At(601)[0]++;
	EXPECT_FALSE(PublishDisc(Game::DevilMayCry3Europe, disc.Reader(), out.Sink(), 2));
}

TEST(DevilMayCry3Disc, FindsVergilsPicturesOnlyInTheSpecialEdition)
{
	Disc disc;
	std::vector<Disc::Member> files = {{68, 32, "dummy"}, {660, 266240, "background"}};
	for (u32 at : {2000, 2035, 2070, 2105, 2139, 2173, 2208, 2278, 2660})
	{
		files.push_back({at, 34 * 2048, "package"});
		disc.Add(at + 1, 33 * 2048);
	}
	disc.AddAfs("GDATA.AFS", files);
	ForceChecksum(disc.Add(661, 263664), 0x39031744);
	ForceChecksum(disc.Add(2001, 67040), 0x9b7fe6be);
	ForceChecksum(disc.Add(2279, 66640), 0x36c64c96);
	ForceChecksum(disc.Add(2661, 67040), 0x34c43e4b);
	Collector out;
	EXPECT_FALSE(PublishDisc(Game::DevilMayCry3Europe, disc.Reader(), out.Sink()));
	ASSERT_TRUE(PublishDisc(Game::DevilMayCry3SpecialEurope, disc.Reader(), out.Sink()));
	ASSERT_EQ(out.pictures.size(), 4u);
	EXPECT_EQ(out.pictures[0].name, "groundv");
	EXPECT_EQ(out.pictures[1].name, "arm10");
	EXPECT_EQ(out.pictures[2].name, "names54");
	EXPECT_EQ(out.pictures[3].name, "arm13");
	const auto check = [&](const std::vector<Disc::Member>& entries) {
		disc.AddAfs("GDATA.AFS", entries);
		Collector result;
		EXPECT_FALSE(PublishDisc(Game::DevilMayCry3SpecialEurope, disc.Reader(), result.Sink()));
		EXPECT_TRUE(result.pictures.empty());
	};
	auto broken = files;
	broken[3].sector++;
	check(broken);
	auto ambiguous = files;
	for (size_t i = 2; i < 9; i++)
		ambiguous.push_back({files[i].sector + 1000, 34 * 2048, "other"});
	ForceChecksum(disc.Add(3001, 67040), 0x9b7fe6be);
	check(ambiguous);
	auto earlier = files;
	for (size_t i = 2; i < 9; i++)
		earlier.push_back({files[i].sector - 1000, 34 * 2048, "too early for a background"});
	disc.AddAfs("GDATA.AFS", earlier);
	Collector unique;
	EXPECT_TRUE(PublishDisc(Game::DevilMayCry3SpecialEurope, disc.Reader(), unique.Sink()));
	EXPECT_EQ(unique.pictures.size(), 4u);
	ForceChecksum(disc.Add(1341, 67040), 0x9b7fe6be);
	check({{68, 32, "dummy"}, {1340, 34 * 2048, "no group"}});
	auto shifted = files;
	shifted.back().sector++;
	ForceChecksum(disc.Add(2662, 67040), 0x34c43e4b);
	disc.AddAfs("GDATA.AFS", shifted);
	Collector partial;
	EXPECT_TRUE(PublishDisc(Game::DevilMayCry3SpecialEurope, disc.Reader(), partial.Sink()));
	EXPECT_EQ(partial.pictures.size(), 3u);
	auto small = files;
	for (auto& file : small)
		file.size = 2048;
	check(small);
	auto short_list = files;
	short_list.resize(9);
	short_list.erase(short_list.begin() + 1);
	for (auto& file : short_list)
		file.size = 2048;
	check(short_list);
}

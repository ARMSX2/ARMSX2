// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"
#include "GamePanels/Panel.h"

#include <set>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::DevilMayCry3;
	constexpr u32 PLAY = 0x00e66640, IN_PLAY = PLAY + 0x140, RECORD = 0x00731670, KEEPER = 0x007317c0, DANTE = 0x01783200;
	constexpr u32 COCKPIT = 0x018d6c00, SCENE = 0x1caff0c, MISSION = 0x1caff30, BUTTONS = 0x66671a;
	constexpr u32 HEALTH = DANTE + 0x2ad4, HEALTH_CAP = DANTE + 0x2aa8, TRIGGER = DANTE + 0x28c4, TRIGGER_CAP = DANTE + 0x28c8;
	constexpr u32 STYLE = DANTE + 0x3c6c, STYLE_LEVEL = DANTE + 0x3c74, EXPERIENCE = DANTE + 0x3c7c, SKILLS = DANTE + 0x29f8;
	constexpr u32 MELEE_IN_HAND = DANTE + 0x3d4a, GUN_IN_HAND = DANTE + 0x3d4b, ARMS = DANTE + 0x3d4c, ARM_LEVELS = DANTE + 0x3d6d;
	constexpr u32 WEAPON_LINES = 0x576420, WEAPON_COUNTS = 0x576400, STYLE_LINES = 0x576960, STYLE_COUNTS = 0x576940;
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
		mem.Put<u32>(SCENE, IN_PLAY);
		mem.Put<u32>(PLAY, 0x5a7a70);
		mem.Put<u8>(PLAY + 0x18, 1);
		mem.Put<u32>(IN_PLAY + 4, RECORD);
		mem.Put<u32>(IN_PLAY + 0xc, DANTE);
		mem.Put<u32>(IN_PLAY + 0x18, KEEPER);
		mem.Put<u32>(RECORD, 0x5a7970);
		mem.Put<u32>(DANTE, 0x5a8140);
		mem.Put<u32>(MISSION, 2);
		mem.Put(HEALTH, 4321.4f);
		mem.Put(HEALTH_CAP, 6000.0f);
		mem.Put(TRIGGER, 2500.0f);
		mem.Put(TRIGGER_CAP, 3000.0f);
		mem.Put<u8>(STYLE, TRICKSTER);
		mem.Put(EXPERIENCE, 2996.0f);
		for (u32 style = 0; style < 6; style++)
			mem.Put(0x5459c0 + style * 8, std::array<float, 2>{30000, 99999});
		mem.Put<s32>(RECORD + 0x1c, 2920);
		constexpr std::array<u8, 20> items = {0, 1, 0, 0, 0, 2, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 5, 6, 7};
		mem.Put(RECORD + 0x20, items);
		mem.Put<u8>(GUN_IN_HAND, 2);
		mem.Put<std::array<s8, 5>>(ARMS, {0, -1, 5, -1, -1});
		mem.Put<std::array<u16, 15>>(BUTTONS, {0x1000, 0x4000, 0x2000, 0x8000, 0x10, 0x40, 0x20, 0x80, 4, 1, 0x200, 8, 2, 0x400, 0x100});

		mem.Put<std::array<u32, 5>>(WEAPON_COUNTS, {5, 3, 2, 2, 2});
		PutLine(mem, WEAPON_LINES, 22, 0, 20160, 0);
		PutLine(mem, WEAPON_LINES + 0x10, 22, 2, 20162, 0);
		PutLine(mem, WEAPON_LINES + 0x20, 22, 5, 20165, 0x4007);
		PutLine(mem, WEAPON_LINES + 0x30, 23, 8, 20168, 0);
		PutLine(mem, WEAPON_LINES + 0x40, 23, 10, 20170, 0x40d2);
		PutLine(mem, WEAPON_LINES + 0xe0, 21, 0, 20180, 0x8017);
		PutLine(mem, WEAPON_LINES + 0xf0, 21, 1, 20181, 0x8017);
		PutLine(mem, WEAPON_LINES + 0x100, 21, 5, 20185, 0x4027);

		// Trickster comes first in the menu, although it is the third by its number.
		mem.Put<std::array<u32, 6>>(STYLE_COUNTS, {4, 7, 6, 2, 2, 2});
		constexpr u32 list = 0x190;
		PutLine(mem, STYLE_LINES + 0x10, 34, 1, 20311, 0);
		PutLine(mem, STYLE_LINES + 0x20, 34, 3, 20313, 0x121f);
		PutLine(mem, STYLE_LINES + 0x30, 34, 5, 20315, 0x122f);
		PutLine(mem, STYLE_LINES + list + 0x10, 35, 0, 20361, 0);
		PutLine(mem, STYLE_LINES + list + 0x20, 35, 2, 20363, 0x101f);
		PutLine(mem, STYLE_LINES + list + 0x30, 35, 3, 20364, 0x102f);
		PutLine(mem, STYLE_LINES + list + 0x40, 35, 5, 20366, 0x8017);
		PutLine(mem, STYLE_LINES + list + 0x50, 35, 6, 20367, 0x1011);
		PutLine(mem, STYLE_LINES + list + 0x60, 36, 0, 20369, 0x1021);
		PutLine(mem, STYLE_LINES + 2 * list + 0x10, 40, 1, 20331, 0);
		PutLine(mem, STYLE_LINES + 2 * list + 0x20, 40, 6, 20336, 0x801d);
		PutLine(mem, STYLE_LINES + 2 * list + 0x30, 41, 1, 20339, 0x1126);
		PutLine(mem, STYLE_LINES + 2 * list + 0x40, 42, 1, 20347, 0x8021);
		PutLine(mem, STYLE_LINES + 2 * list + 0x50, 42, 2, 20348, 0x1119);
		for (u32 i = 3; i < 6; i++)
			PutLine(mem, STYLE_LINES + i * list + 0x10, 43, i, 20400 + i, 0);
		return mem;
	}

	GuestMemory WithDisplay(u32 hidden = 0)
	{
		GuestMemory mem = Playing();
		mem.Put<u32>(KEEPER + 0x6a8, COCKPIT);
		mem.Put<u32>(COCKPIT, 0x5aba40);
		for (u32 i = 0; i < 13; i++)
		{
			const u32 at = COCKPIT + 0x6c0 + i * 0x600;
			mem.Put<u32>(at, 0x5a8650);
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
		const Frame f = mem.Read(GAME);
		return NumbersOf(f, f[Moves], f[StyleMoves]);
	}
	using Numbers = std::vector<u32>;
} // namespace

TEST(DevilMayCry3, ReadsWhatHeHas)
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

TEST(DevilMayCry3, IsInvalidOutsideOfPlay)
{
	const GuestMemory good = Playing();
	for (const u8 state : {0, 2, 3, 6, 12})
		ExpectRejected(good, GAME, PLAY + 0x18, state, "a menu, the results, loading");
	ExpectRejected<u8>(good, GAME, IN_PLAY + 0x9, 1, "the display is held");
	ExpectRejected<u8>(good, GAME, IN_PLAY + 0xa, 1, "a scene without the display");
	for (const u32 pointer : {SCENE, IN_PLAY + 0x4, IN_PLAY + 0xc})
	{
		for (const u32 wild : {0u, 3u, 0xfffffffcu, 0x00900000u})
			ExpectRejected(good, GAME, pointer, wild, "bad pointer");
	}
	for (const u32 object : {PLAY, RECORD, DANTE})
		ExpectRejected<u32>(good, GAME, object, 0x5a7940, "an object of another class");
	ExpectRejected<u32>(good, GAME, MISSION, 0, "no mission");
	ExpectRejected<u32>(good, GAME, MISSION, 21, "no such mission");
}

TEST(DevilMayCry3, IsInvalidWithWildValues)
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
	other.Put(0x5459c0 + 6 * 8, std::array<float, 2>{30000, 99999});
	ExpectRejected<u8>(other, GAME, STYLE, 6, "no such style");
	ExpectRejected<u8>(good, GAME, STYLE_LEVEL, 3, "no such level");
	for (const float experience : {-1.0f, 30001.0f, NOT_A_NUMBER})
		ExpectRejected(good, GAME, EXPERIENCE, experience, "experience");
	for (const float needed : {0.0f, 1000000.0f, NOT_A_NUMBER})
		ExpectRejected(good, GAME, 0x5459c0 + TRICKSTER * 8, needed, "the experience it takes");
	none = good;
	none.Put(EXPERIENCE, 0.0f);
	ExpectRejected(none, GAME, 0x5459c0 + TRICKSTER * 8, 0.0f, "it takes none");
	for (const s32 orbs : {-1, 10000000})
		ExpectRejected(good, GAME, RECORD + 0x1c, orbs, "red orbs");
	// Lists where those of a sixth weapon and of the one before the first would be.
	other = good;
	other.Put<u32>(WEAPON_COUNTS + 5 * 4, 2);
	PutLine(other, WEAPON_LINES + (5 * 14 + 1) * 0x10, 22, 0, 20160, 0);
	other.Put<u32>(WEAPON_COUNTS - 4, 2);
	PutLine(other, WEAPON_LINES - 13 * 0x10, 22, 0, 20160, 0);
	ExpectRejected<u8>(other, GAME, MELEE_IN_HAND, 2, "no such place");
	ExpectRejected<u8>(other, GAME, MELEE_IN_HAND, 1, "nothing there");
	for (const u8 gun : {0, 1, 3, 4})
		ExpectRejected(good, GAME, GUN_IN_HAND, gun, "no gun there");
	for (const s8 arm : {-2, 5, 10})
		ExpectRejected(good, GAME, ARMS + 1, arm, "not a weapon for melee");
	for (const s8 arm : {-2, 4, 10})
		ExpectRejected(good, GAME, ARMS + 3, arm, "not a gun");
	for (const u16 button : {0, 0x30})
		ExpectRejected(good, GAME, BUTTONS + 11 * 2, button, "not one button");
	for (const u32 count : {0u, 1u, 15u, ~0u})
		ExpectRejected(good, GAME, WEAPON_COUNTS, count, "a list of moves of another length");
	other = good;
	for (u32 i = 5; i < 14; i++)
		PutLine(other, WEAPON_LINES + i * 0x10, 22, 0, 20160, 0);
	other.Put<u32>(WEAPON_COUNTS, 14);
	EXPECT_EQ(other.Read(GAME)[Moves], 11);
	ExpectRejected<u32>(other, GAME, WEAPON_COUNTS, 15, "a list that goes on into the next one");
	for (const u32 count : {0u, 1u, 26u, ~0u})
		ExpectRejected(good, GAME, STYLE_COUNTS, count, "a list of moves of another length");
	for (const u32 number : {0u, 19999u, 21000u})
	{
		ExpectRejected(good, GAME, WEAPON_LINES + 0x14, number, "not a move");
		ExpectRejected(good, GAME, STYLE_LINES + 0x14, number, "not a move");
	}
	ExpectRejected<u8>(good, GAME, WEAPON_LINES + 0x10, 64, "no such picture");
}

TEST(DevilMayCry3, GoesToTheEndsOfItsValues)
{
	GuestMemory mem = Playing();
	mem.Put(HEALTH, 0.2f);
	mem.Put(TRIGGER, 0.0f);
	mem.Put(TRIGGER_CAP, 0.0f);
	mem.Put<u32>(MISSION, 1);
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
	mem.Put<u32>(MISSION, 20);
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

TEST(DevilMayCry3, KnowsTheWeaponsInHandAndTheirLevels)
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

TEST(DevilMayCry3, HasTheButtonsThePlayerChose)
{
	GuestMemory mem = Playing();
	const auto button = [](const Frame& f, DevilControl control) { return f[Controls] >> (4 * static_cast<u32>(control)) & 15; };
	Frame f = mem.Read(GAME);
	constexpr s32 usual[] = {4, 5, 6, 7, 3, 2, 0, 1};
	for (u32 i = 0; i < std::size(usual); i++)
		EXPECT_EQ(button(f, static_cast<DevilControl>(i)), usual[i]) << i;
	mem.Put<u16>(BUTTONS + 4 * 2, 0x80); // melee and the gun the other way round
	mem.Put<u16>(BUTTONS + 7 * 2, 0x10);
	mem.Put<u16>(BUTTONS + 12 * 2, 0x8000);
	f = mem.Read(GAME);
	EXPECT_EQ(button(f, DevilControl::Melee), 7);
	EXPECT_EQ(button(f, DevilControl::Gun), 4);
	EXPECT_EQ(button(f, DevilControl::OtherMelee), 15);
}

TEST(DevilMayCry3, ListsTheMovesHeHasWithTheWeaponInHand)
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

TEST(DevilMayCry3, ListsTheMovesOfTheStyleByItsLevelAndTheWeapons)
{
	GuestMemory mem = Playing();
	EXPECT_EQ(StyleMovesOf(mem), (Numbers{20311}));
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

TEST(DevilMayCry3, ItsDisplayLeavesTheScreen)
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

TEST(DevilMayCry3, ItsDisplayComesBackWithoutItsList)
{
	ExpectItemsComeBackWithout(GAME, WithDisplay().Bytes(), KEEPER + 0x6a8, 0);
	ExpectItemsComeBackWithout(GAME, WithDisplay().Bytes(), SCENE, 0);
	ExpectNothingIsWrittenTo(GAME, WithDisplay().Bytes(), KEEPER + 0x6a8,
		{COCKPIT + 0x6c0 + 0x24, COCKPIT + 0xcc0 + 0x24, COCKPIT + 0x12c0 + 0x24, COCKPIT + 0x18c0 + 0x24, COCKPIT + 0x1ec0 + 0x24,
			COCKPIT + 0x24c0 + 0x24, COCKPIT + 0x2ac0 + 0x24, COCKPIT + 0x30c0 + 0x24, COCKPIT + 0x36c0 + 0x24, COCKPIT + 0x48c0 + 0x24,
			COCKPIT + 0x4ec0 + 0x24});
}

TEST(DevilMayCry3, ItsDisplayIsLeftAloneWhenItLooksDifferent)
{
	const auto expect_untouched = [](u32 address, u32 value) {
		GuestMemory mem = WithDisplay();
		mem.Put(address, value);
		const std::vector<u8> before = mem.Bytes();
		EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ~Bit(Item::Other), false)) << std::hex << address << " " << value;
		EXPECT_FALSE(AfterLoading().Update(GAME, mem.Bytes(), 0, false)) << std::hex << address << " " << value;
		EXPECT_EQ(mem.Bytes(), before) << std::hex << address << " " << value;
	};
	for (const u32 address : {SCENE, IN_PLAY + 0x18, KEEPER + 0x6a8, COCKPIT})
	{
		for (const u32 value : {0u, 3u, 0x01fffff0u, 0x00900000u})
			expect_untouched(address, value);
	}
	for (const auto& part : PARTS)
	{
		expect_untouched(COCKPIT + part.at, 0x5a8640);
		expect_untouched(COCKPIT + part.at + 8, 0x00020000);
	}
}

TEST(DevilMayCry3, ReadsTheCardOfItsMissionFromTheDisc)
{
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
}

namespace
{
	constexpr Game SPECIAL = Game::DevilMayCry3Special;
	constexpr u32 SPECIAL_SCENE = 0x1d0d70c, SPECIAL_COCKPIT = KEEPER + 0x790, VERGILS_HAND = DANTE + 0x3d4a, VERGILS_ARMS = DANTE + 0x3d4f;

	/// The same on the disc of the Special Edition, whose lists number the pictures of each weapon and each style of Dante from 0, and those of Vergil's weapons in one go.
	GuestMemory PlayingSpecial(bool vergil)
	{
		GuestMemory mem = Playing();
		mem.Put<u32>(SCENE, 0);
		mem.Put<u32>(SPECIAL_SCENE, IN_PLAY);
		mem.Put<u32>(PLAY, 0x601f80);
		mem.Put<u32>(RECORD, 0x601e80);
		mem.Put<u32>(DANTE, vergil ? 0x615e70 : 0x602650);
		mem.Put<u32>(0x1d0d730, 2);
		mem.Put<std::array<u8, 4>>(DANTE + 0x3d4a, {0, 0, 0, 0});
		mem.Put<u8>(DANTE + 0x3d4e, 2);
		mem.Put<std::array<s8, 5>>(VERGILS_ARMS, {0, -1, 5, -1, -1});
		for (u32 style = 0; style < 6; style++)
			mem.Put(0x594850 + style * 8, std::array<float, 2>{30000, 99999});
		mem.Put<std::array<u16, 15>>(0x6c37da, {0x1000, 0x4000, 0x2000, 0x8000, 0x10, 0x40, 0x20, 0x80, 4, 1, 0x200, 8, 2, 0x400, 0x100});

		mem.Put<std::array<u32, 8>>(0x5ca270, {3, 2, 2, 2, 2, 3, 2, 2});
		constexpr u8 sheets[] = {22, 21, 23, 25, 26};
		for (u32 i = 0; i < std::size(sheets); i++)
			PutLine(mem, 0x5ca2a0 + i * 0xe0 + 0x10, 0, 1, 20161 + i * 20, 0);
		PutLine(mem, 0x5ca2a0 + 0x20, 1, 8, 20168, 0);
		for (u32 i = 0; i < 3; i++)
			PutLine(mem, 0x5ca700 + i * 0x80 + 0x10, i, 1, 20161 + i * 20, 0);
		PutLine(mem, 0x5ca700 + 0x20, 0, 3, 20163, 0x4007);
		mem.Put<u32>(0x5ca894, 3);
		PutLine(mem, 0x5ca950 + 0x10, 0, 1, 20261, 0);
		PutLine(mem, 0x5ca950 + 0x20, 0, 2, 20262, 0x4035);
		mem.Put<std::array<u32, 7>>(0x5ca9a0, {2, 2, 2, 2, 2, 2, 4});
		for (u32 i = 0; i < 6; i++)
			PutLine(mem, 0x5ca9d0 + i * 0x190 + 0x10, 0, 1, 20311 + i, 0);
		PutLine(mem, 0x5cb330 + 0x10, 0, 1, 20311, 0);
		PutLine(mem, 0x5cb330 + 0x20, 0, 2, 20312, 0x121f);
		PutLine(mem, 0x5cb330 + 0x30, 0, 3, 20313, 0x122f);

		mem.Put<u32>(SPECIAL_COCKPIT, COCKPIT);
		mem.Put<u32>(COCKPIT, 0x605fe0);
		for (u32 i = 0; i < 13; i++)
		{
			mem.Put<u32>(COCKPIT + 0x6c0 + i * 0x600, 0x602b80);
			mem.Put<u32>(COCKPIT + 0x6c0 + i * 0x600 + 8, 0x02010003);
		}
		return mem;
	}
	constexpr s32 Move(u32 number, u32 sheet, u32 cell) { return number | sheet << DEVIL_SHEET | cell << DEVIL_CELL; }
} // namespace

TEST(DevilMayCry3, ReadsDanteInTheSpecialEdition)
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
	ExpectRejected<u32>(mem, SPECIAL, DANTE, 0x6066b0, "someone without weapons");
	EXPECT_EQ(mem.Read(GAME)[Valid], 0) << "the first disc";
}

TEST(DevilMayCry3, ReadsVergil)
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
	for (u32 i = 0; i < 3; i++)
		ExpectRejected<s8>(good, SPECIAL, VERGILS_ARMS + i, 5, "not his");
	for (const u32 count : {0x5ca284u, 0x5ca9b8u, 0x5ca894u})
		ExpectRejected<u32>(good, SPECIAL, count, 40, "a list of moves of another length");
}

TEST(DevilMayCry3, TheDisplayOfTheSpecialEditionLeavesTheScreen)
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

TEST(DevilMayCry3, ReadsTheCardsOfTheSpecialEdition)
{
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
TEST(DevilMayCry3, ReadsThePicturesOfTheSpecialEditionInTheOrderOfTheDisc)
{
	const auto pictures = GamePanels::FindPanel(SPECIAL)->pictures;
	EXPECT_EQ(pictures.size(), 54u);
	EXPECT_TRUE(std::ranges::is_sorted(pictures, {}, [](const GamePanels::DiscPicture& picture) { return picture.extent.sector; }));
}

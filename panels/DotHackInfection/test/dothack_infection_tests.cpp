// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Synthetic US Part 1 samples. All strings and game objects are made here.

#include "GamePanels/GamePanels.h"
#include "GamePanels/DotHackInfectionFrame.h"
#include "GamePanelTestSupport.h"
#include "GamePanelArtTestSupport.h"

#include <algorithm>
#include <cstring>
#include <numbers>
#include <span>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::DotHackInfection;
	constexpr u32 PARTY = 0x730310, ALLY = 0x1020000, STATE = 0x1030000, SAVE = 0x1040000;
	constexpr u32 MENU = 0x1050000, MANAGER = 0x1060000;

	template <size_t N>
	void PutText(GuestMemory& mem, u32 at, const char (&text)[N])
	{
		std::memcpy(mem.Bytes().data() + at, text, N);
	}

	// The second slot is empty. A reader that stops there will miss the ally.
	GuestMemory InField()
	{
		GuestMemory mem;
		mem.Put(0x3789cc, STATE);
		mem.Put(STATE, 5);
		mem.Put(STATE + 0x14, 1);
		mem.Put(0x378a7c, MANAGER);
		mem.Put(MANAGER + 8, 1);
		mem.Put(0x730300, PLAYER);
		mem.Put(PARTY, PLAYER);
		mem.Put(PARTY + 8, ALLY);
		mem.Put(PARTY + 0x10, -1);
		mem.Put(PARTY + 0x14, 15);
		mem.Put(PARTY + 0x18, 2);
		mem.Put<s16>(PLAYER + 0x70, 48);
		mem.Put<s16>(PLAYER + 0x72, 9);
		mem.Put<s16>(PLAYER + 0x74, 63);
		mem.Put<s16>(PLAYER + 0x76, 13);
		mem.Put<s16>(ALLY + 0x70, 20);
		mem.Put<s16>(ALLY + 0x74, 100);
		mem.Put<s16>(ALLY + 0x76, 25);
		mem.Put(0x378c88, MENU);
		mem.Put<s16>(MENU + 6, -1);
		mem.Put<s16>(MENU + 8, -1);
		mem.Put<s16>(MENU + 0x14, -1);
		return mem;
	}

	void PutPartyDisplay(GuestMemory& mem)
	{
		mem.Put(MENU + 0x0c, 0x00030002); // map flag and party flag share a word
		mem.Put(MENU + 0x40, 128);
		mem.Put(0x520640, 0x8604000cu);
		mem.Put(0x520a80, 0x0260302d);
		mem.Put(0x520a84, 0x0c148bac);
		mem.Put(0x520ab8, 0x0c148a44);
		mem.Put(0x520ac0, 0x26730001);
	}
} // namespace

TEST(GamePanels, DotHackInfectionRequiresTheUSDiscAndUsableMemory)
{
	EXPECT_EQ(Identify("SLUS-20267", 0x38a894c6), GAME);
	EXPECT_EQ(Identify("SLES-52237", 0x38a894c6), Game::None);
	EXPECT_EQ(Identify("SLUS-20267", 0x38a894c7), Game::None);
	const GuestMemory good = InField();
	ASSERT_EQ(good.Read(GAME)[Valid], 1);
	EXPECT_EQ(Sample(GAME, good.Bytes(), true), Frame{});
	EXPECT_EQ(Sample(GAME, std::span<const u8>(good.Bytes()).first(MEMORY_SIZE - 1), false)[Valid], 0);
	ExpectRejected(good, GAME, STATE, 3, "party left behind after leaving the world");
	ExpectRejected(good, GAME, STATE + 0x14, 3, "unknown area");
	ExpectRejected<u32>(good, GAME, 0x3789cc, 0xfffffffcu, "bad game pointer");
	ExpectRejected(good, GAME, PARTY + 8, MEMORY_SIZE - 4, "truncated ally");
	ExpectRejected(good, GAME, PARTY + 8, PLAYER, "duplicate character pointer");
	ExpectRejected(good, GAME, PARTY + 0x14, 0, "duplicate member ID");
	ExpectRejected(good, GAME, PARTY + 0x18, 3, "count disagrees with slots");
	ExpectRejected<s16>(good, GAME, ALLY + 0x70, 101, "HP exceeds maximum");
	ExpectRejected<s16>(good, GAME, PLAYER + 0x72, -1, "negative SP");
}

TEST(GamePanels, DotHackInfectionSkipsMissingOrDamagedDiscArt)
{
	Collector out;
	EXPECT_FALSE(PublishDisc(GAME, {}, out.Sink()));
	const SectorReader unreadable = [](u32, std::span<u8>) { return false; };
	EXPECT_FALSE(PublishDisc(GAME, unreadable, out.Sink()));

	// A sector read can succeed even when the gzip body is damaged. Supply
	// the expected trailers for both mandatory members but no valid stream.
	int reads = 0;
	const SectorReader damaged = [&](u32 sector, std::span<u8> data) {
		const bool font = sector == 12464;
		if (!font && sector != 12558)
			return false;
		const size_t length = font ? 4890 : 27961;
		if (data.size() < length)
			return false;
		std::fill(data.begin(), data.end(), 0);
		const u32 trailer[] = {font ? 0x28bbbf0eu : 0x54287f08u, font ? 33164u : 142988u};
		std::memcpy(data.data() + length - sizeof(trailer), trailer, sizeof(trailer));
		reads++;
		return true;
	};
	EXPECT_FALSE(PublishDisc(GAME, damaged, out.Sink()));
	EXPECT_GT(reads, 0);
	EXPECT_TRUE(out.pictures.empty());
	EXPECT_EQ(InField().Read(GAME)[Valid], 1);
}

TEST(GamePanels, DotHackInfectionKeepsPartySlotsAndLiveConditions)
{
	GuestMemory mem = InField();
	mem.Put(STATE + 0x58, 1);
	mem.Put<s16>(PLAYER + 8 + 13 * 2, 45);
	mem.Put<s16>(PLAYER + 0x26, 60);
	mem.Put(PLAYER + 0x28, 0.5f);
	mem.Put<s16>(ALLY + 8, 4);
	mem.Put<s16>(ALLY + 0x70, 0);
	Frame f = mem.Read(GAME);
	const DotHackInfectionView d{f};
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(d.area(), 1);
	EXPECT_EQ(d.inFight(), 1);
	EXPECT_EQ(d.members(), 2);
	EXPECT_EQ(d.who(0), 1);
	EXPECT_EQ(d.who(1), 0);
	EXPECT_EQ(d.who(2), 16);
	EXPECT_EQ(d.hp(0), 48);
	EXPECT_EQ(d.hpMax(0), 63);
	EXPECT_EQ(d.sp(0), 9);
	EXPECT_EQ(d.spMax(0), 13);
	EXPECT_EQ(d.conditions(0), (1 << 13) | (1 << 16));
	EXPECT_EQ(d.hp(2), 0);
	EXPECT_EQ(d.conditions(2), 1);
	EXPECT_EQ(d.infection(), -1);
	EXPECT_EQ(d.cores(0), -1);

	mem.Put(STATE + 0x58, 2); // end-of-battle delay
	mem.Put(PLAYER + 0x28, 1.5f);
	mem.Put<s16>(ALLY + 8, 5); // getting up
	f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(d.inFight(), 0);
	EXPECT_EQ(d.conditions(0), (1 << 13) | (1 << 15));
	EXPECT_EQ(d.conditions(2), 0);
}

TEST(GamePanels, DotHackInfectionMatchesDetailsByMemberAndKeepsVitalsIfTheyChange)
{
	GuestMemory mem = InField();
	constexpr u32 param = SAVE + 0x7488 + 15 * 0xdc;
	mem.Put(0x3789d8, SAVE);
	mem.Put<s16>(SAVE + 0x676e, 87);
	mem.Put<u8>(SAVE + 0xcfd, 31);
	mem.Put(ALLY, param);
	mem.Put(ALLY + 4, param);
	mem.Put(param, SAVE + 1); // deliberately unaligned
	PutText(mem, SAVE + 1, "Aster");
	mem.Put<s16>(param + 0x0c, 15);
	mem.Put<s16>(param + 0x0e, 23);
	mem.Put<s16>(param + 0x10, 999);
	mem.Put(param + 0x14, 56000);
	mem.Put<s16>(param + 0x48, 649);
	mem.Put<s16>(param + 0x58, -25);
	mem.Put<s16>(param + 0xd8, 5);
	mem.Put<s16>(param + 0xd0, 75);
	mem.Put(0x646760 + 75 * 72, 0x6dfde0);
	PutText(mem, 0x6dfde0, "Wand  ");
	Frame f = mem.Read(GAME);
	const DotHackInfectionView d{f};
	constexpr u32 weapon = Height + 2 * DotHackInfectionFrame::GEAR_COUNT * DotHackInfectionFrame::GEAR_WORDS;
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(d.infection(), 87);
	EXPECT_EQ(d.cores(1), 31);
	EXPECT_STREQ(reinterpret_cast<const char*>(d.name(2)), "Aster");
	EXPECT_EQ(d.level(2), 23);
	EXPECT_FALSE(d.details(1));
	EXPECT_TRUE(d.details(2));
	EXPECT_EQ(d.gpC(), 56000);
	EXPECT_EQ(d.exp(2), 999);
	EXPECT_EQ(d.job(2), 5);
	EXPECT_TRUE(d.stats(2));
	EXPECT_EQ(d.atk(2), 64);
	EXPECT_EQ(d.earth(2), -2);
	EXPECT_STREQ(reinterpret_cast<const char*>(&f[weapon]), "Wand");

	mem.Put(ALLY + 4, SAVE + 0x7488); // another member's parameter record
	mem.Put<s16>(SAVE + 0x676e, 101);
	mem.Put<u8>(SAVE + 0xcfd, 100);
	f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(d.infection(), -1);
	EXPECT_EQ(d.cores(1), -1);
	EXPECT_FALSE(d.details(2));
	EXPECT_FALSE(d.stats(2));
	EXPECT_EQ(f[weapon], 0);
	EXPECT_EQ(d.hp(2), 20);
}

TEST(GamePanels, DotHackInfectionKeepsSkillNamesCostsAndHelpTogether)
{
	GuestMemory mem = InField();
	mem.Put(0x3789d8, SAVE);
	constexpr u32 list = SAVE + 0x1ec4, table = 0x61f4a0;
	const auto equip = [&](u32 slot, s16 id, u32 name, s32 cost, u32 help) {
		const u32 row = table + static_cast<u32>(id) * 0x38;
		mem.Put(list + slot * 2, id);
		mem.Put(row, name);
		mem.Put(row + 0x28, cost);
		mem.Put(row + 0x34, help);
	};
	equip(0, 6, 0x6b1000, 10, 0x6b2300);
	mem.Put<s16>(list + 2, -1);
	mem.Put<s16>(list + 4, 304); // beyond the table
	equip(3, 9, 0x6b1000, -1, 0);
	equip(4, 150, 0x6b1020, 16, 0xfffffffcu);
	equip(5, 233, 0x6b1040, 999, 0x6b2400);
	PutText(mem, 0x6b1000, "First");
	PutText(mem, 0x6b1020, "Second");
	PutText(mem, 0x6b1040, "Last");
	PutText(mem, 0x6b2300, "Lv. 1 test\0Two\0lines.\0");
	PutText(mem, 0x6b2400, "End.\0");
	const auto before = mem.Bytes();
	Frame f = mem.Read(GAME);
	const DotHackInfectionView d{f};
	ASSERT_EQ(f[Valid], 1);
	ASSERT_EQ(d.skillCount(), 3);
	EXPECT_EQ(d.skillId(0), 6);
	EXPECT_EQ(d.skillId(1), 150);
	EXPECT_EQ(d.skillId(2), 233);
	EXPECT_STREQ(reinterpret_cast<const char*>(d.skillName(0)), "First");
	EXPECT_STREQ(reinterpret_cast<const char*>(d.skillName(1)), "Second");
	EXPECT_STREQ(reinterpret_cast<const char*>(d.skillName(2)), "Last");
	EXPECT_EQ(d.skillCost(0), 10);
	EXPECT_EQ(d.skillCost(1), 16);
	EXPECT_EQ(d.skillCost(2), 999);
	// A missing middle description keeps its position in the lengths table.
	const auto* help = reinterpret_cast<const u8*>(&f[Vehicle]);
	EXPECT_EQ(help[0], 10);
	EXPECT_EQ(help[1], 0);
	EXPECT_EQ(help[2], 4);
	EXPECT_EQ(std::memcmp(help + 3, "Two lines.End.", 14), 0);
	EXPECT_EQ(f[Scene], 0);
	EXPECT_EQ(mem.Bytes(), before);
}

TEST(GamePanels, DotHackInfectionFieldMirrorsTerrainAndShowsOnlyRevealedPortals)
{
	GuestMemory mem = InField();
	constexpr u32 world = 0x880000, field = 0x900000, heights = field + 0xaf02c;
	constexpr u32 entries = 0x120000, portal = 0x130000;
	mem.Put(PLAYER + 0x40, 12000.0f);
	mem.Put(PLAYER + 0x44, 12000.0f);
	mem.Put(PLAYER + 0x68, std::numbers::pi_v<float> / 2);
	mem.Put(MANAGER + 0x434, world);
	mem.Put(world + 0x6168, field);
	mem.Put(world + 0x53d8, 20);
	mem.Put(world + 0x53e4, 60);
	mem.Put(heights, 200.0f);
	mem.Put(heights + 4 * (79 * 80 + 20), 600.0f);
	mem.Put(0x378ba8, entries);
	mem.Put(entries + 0x1c, 1);
	mem.Put(entries + 0x20, portal);
	mem.Put(portal + 0x138, 4);
	mem.Put(portal + 0x13c, 79);
	Frame f = mem.Read(GAME);
	const DotHackInfectionView d{f};
	ASSERT_EQ(f[Valid], 1);
	ASSERT_EQ(d.mapKind(), 1);
	EXPECT_EQ(d.cell(0), 1);
	EXPECT_EQ(d.cell(63), 2);
	EXPECT_EQ(d.cell(16 * 64), 3);
	EXPECT_EQ(d.playerX(), 749);
	EXPECT_EQ(d.playerY(), 250);
	EXPECT_EQ(d.heading(), 270);
	EXPECT_EQ(d.gateX(), 749);
	EXPECT_EQ(d.gateY(), 749);
	EXPECT_EQ(d.portal(0), 0);

	mem.Put(world + 0x6170, 1);
	f = mem.Read(GAME);
	EXPECT_EQ(d.portal(0), 0x5005);
	mem.Put<u8>(portal + 0xe0, 0x20); // already open
	f = mem.Read(GAME);
	EXPECT_EQ(d.portal(0), 0);
	mem.Put<u8>(portal + 0xe0, 0);
	mem.Put(portal + 0x1c4, portal);
	f = mem.Read(GAME);
	EXPECT_EQ(d.portal(0), 0);
	EXPECT_EQ(d.mapKind(), 1);
	mem.Put(heights + 4 * 6399, NOT_A_NUMBER);
	f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(d.mapKind(), 0);
	EXPECT_EQ(d.cell(63), 0);
	EXPECT_EQ(d.hp(0), 48);
}

TEST(GamePanels, DotHackInfectionDungeonKeepsOnlyCompleteExploredFloors)
{
	GuestMemory mem = InField();
	constexpr u32 dungeon = 0xa00000, first = dungeon + 0x33538, second = first + 0x10000;
	mem.Put(STATE + 0x14, 2);
	mem.Put(STATE + 0x2c, 1);
	mem.Put(MANAGER + 8, 2);
	mem.Put(MANAGER + 0x160, -1);
	mem.Put(MANAGER + 0x438, dungeon);
	mem.Put(dungeon + 4, 1);
	mem.Put<u8>(second + 0xffff, 255); // outside the 200 by 200 explored layer
	mem.Put<u8>(second + 1, 3);
	mem.Put<u8>(second + 256, 2);
	mem.Put<u8>(first + 60 * 256 + 12, 1);
	mem.Put<u8>(first + 59 * 256 + 12, 4); // the same floor tile
	Frame f = mem.Read(GAME);
	const DotHackInfectionView d{f};
	ASSERT_EQ(f[Valid], 1);
	ASSERT_EQ(d.mapKind(), 2);
	EXPECT_EQ(d.floorIndex(), 1);
	ASSERT_EQ(d.rectCount(), 2);
	ASSERT_EQ(d.previousCount(), 1);
	EXPECT_EQ(static_cast<u32>(d.roomRect(0)), (2u << 30) | 198u);
	EXPECT_EQ(static_cast<u32>(d.roomRect(1)), (3u << 30) | (1u << 8) | 199u);
	EXPECT_EQ(static_cast<u32>(d.roomRect(2)), (1u << 30) | (1u << 16) | (12u << 8) | 139u);

	mem.Put<u8>(first + 199, 5); // malformed history cannot invalidate the live map
	f = mem.Read(GAME);
	EXPECT_EQ(d.rectCount(), 2);
	EXPECT_EQ(d.previousCount(), 0);
	EXPECT_EQ(d.roomRect(2), 0);
	mem.Put(dungeon + 4, 0); // the player and map now disagree about the floor
	f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(d.mapKind(), 0);
	EXPECT_EQ(d.rectCount(), 0);
	EXPECT_EQ(d.hp(0), 48);
}

TEST(GamePanels, DotHackInfectionReportsOnlyTheVisibleBattleTarget)
{
	GuestMemory mem = InField();
	constexpr u32 enemy = 0xa40000, row = 0x5f1e70 + 130 * 0x1c0, name = 0x6af978;
	mem.Put(STATE + 0x58, 1);
	mem.Put(MENU + 0x3c, 128);
	mem.Put(MENU + 0x54, enemy);
	mem.Put(0x378c50, enemy);
	mem.Put(0x378c54, enemy);
	mem.Put(0x378c64, enemy);
	mem.Put(0x51f9d8, 0x86a40070u);
	mem.Put(0x51f9dc, 0x86a30074u);
	mem.Put(0x51fb90, 0x28412710);
	mem.Put(enemy, row);
	mem.Put<s16>(enemy + 0x70, 17);
	mem.Put<s16>(enemy + 0x74, 50);
	mem.Put(row, name);
	mem.Put(row + 8, 0x20);
	mem.Put<s16>(row + 0x0c, 130);
	PutText(mem, name, "Decoy");
	Frame f = mem.Read(GAME);
	const DotHackInfectionView d{f};
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(d.targetHp(), 17);
	EXPECT_EQ(d.targetMax(), 50);
	EXPECT_STREQ(reinterpret_cast<const char*>(&f[Ailments]), "Decoy");

	const auto hidden = [&](u32 at, auto value) {
		SCOPED_TRACE(at);
		const auto original = Memory{mem.Bytes()}.Read<decltype(value)>(at);
		mem.Put(at, value);
		f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(d.hp(0), 48);
		EXPECT_EQ(d.targetHp(), 0);
		EXPECT_EQ(d.targetMax(), 0);
		EXPECT_EQ(f[Ailments], 0);
		mem.Put(at, original);
	};
	hidden(MENU + 0x54, ALLY);
	hidden(MENU + 0x3c, 127);
	hidden(enemy + 0xbc, enemy);
	hidden(enemy + 0x74, s16{10000}); // the game obscures this value
	hidden(row, 0xfffffffcu);
	hidden(0x51fb90, 0);
	hidden(STATE + 0x58, 2);
}

TEST(GamePanels, DotHackInfectionSkipsOnlyPartyDrawingAndRestoresItForCriticalHealth)
{
	GuestMemory mem = InField();
	PutPartyDisplay(mem);
	ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());
	constexpr u32 party = Bit(Item::Party);
	const auto before = mem.Bytes();
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), Bit(Item::Map), false));
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), party, true));
	ASSERT_TRUE(display.Update(GAME, mem.Bytes(), party, false));
	EXPECT_EQ(Memory{mem.Bytes()}.Read(0x520a84), 0x1000000eu);
	EXPECT_EQ(Memory{mem.Bytes()}.Read(MENU + 0x0c), 0x00030002u);
	auto loaded = mem.Bytes();
	EXPECT_TRUE(AfterLoading().Update(GAME, loaded, 0, false));
	EXPECT_EQ(loaded, before);
	display.PutBack(GAME, mem.Bytes());
	EXPECT_EQ(mem.Bytes(), before);

	ASSERT_TRUE(display.Update(GAME, mem.Bytes(), party, false));
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), party, true));
	EXPECT_EQ(mem.Bytes(), before);
	ASSERT_TRUE(display.Update(GAME, mem.Bytes(), party, false));
	mem.Put<s16>(ALLY + 0x70, 19); // below 20%, the native warning must return
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), party, false));
	EXPECT_EQ(Memory{mem.Bytes()}.Read(0x520a84), 0x0c148bacu);
	EXPECT_EQ(Memory{mem.Bytes()}.Read(MENU + 0x0c), 0x00030002u);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), party, false));
}

TEST(GamePanels, DotHackInfectionLeavesTheGameInControlOfPartyVisibility)
{
	GuestMemory mem = InField();
	PutPartyDisplay(mem);
	constexpr u32 party = Bit(Item::Party);
	OwnDisplay display;
	mem.Put(0x520640, 0); // different overlay
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), party, false));
	PutPartyDisplay(mem);
	mem.Put<s16>(MENU + 0x0c, 1); // fade in progress
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), party, false));
	PutPartyDisplay(mem);
	ASSERT_TRUE(display.Update(GAME, mem.Bytes(), party, false));
	mem.Put<s16>(MENU + 0xfe, 1);
	display.PutBack(GAME, mem.Bytes());
	EXPECT_EQ(Memory{mem.Bytes()}.Read(0x520a84), 0x0c148bacu);
	EXPECT_EQ(Memory{mem.Bytes()}.Read(MENU + 0x0c), 0x00030002u);

	mem.Put<s16>(MENU + 0xfe, 0);
	ASSERT_TRUE(display.Update(GAME, mem.Bytes(), party, false));
	mem.Put<s16>(MENU + 0x0c, 0); // the game itself hides the party
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), party, false));
	EXPECT_EQ(Memory{mem.Bytes()}.Read(0x520a84), 0x0c148bacu);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), party, false));
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_FALSE(AfterLoading().Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(Memory{mem.Bytes()}.Read(MENU + 0x0c), 0x00030000u);
}

TEST(GamePanels, DotHackInfectionReleasesPartyOnReaderLossAndRespectsReplacementCode)
{
	GuestMemory mem = InField();
	PutPartyDisplay(mem);
	constexpr u32 party = Bit(Item::Party);
	OwnDisplay display;
	mem.Put(0x520a88, 1);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), party, false));
	mem.Put(0x520a88, 0);
	ASSERT_TRUE(display.Update(GAME, mem.Bytes(), party, false));
	mem.Put(PARTY + 0x18, 3);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), party, false));
	EXPECT_EQ(Memory{mem.Bytes()}.Read(0x520a84), 0x0c148bacu);
	mem.Put(PARTY + 0x18, 2);
	ASSERT_TRUE(display.Update(GAME, mem.Bytes(), party, false));
	mem.Put(0x520a84, 0x12345678);
	display.PutBack(GAME, mem.Bytes());
	EXPECT_EQ(Memory{mem.Bytes()}.Read(0x520a84), 0x12345678u);
}

TEST(GamePanels, DotHackInfectionAnyOfThreeMembersCanTriggerTheWarning)
{
	GuestMemory mem = InField();
	PutPartyDisplay(mem);
	constexpr u32 third = 0x1070000;
	mem.Put(PARTY + 4, third);
	mem.Put(PARTY + 0x10, 4);
	mem.Put(PARTY + 0x18, 3);
	mem.Put<s16>(third + 0x70, 100);
	mem.Put<s16>(third + 0x74, 100);
	mem.Put<s16>(third + 0x76, 25);
	OwnDisplay display;
	for (const u32 member : {PLAYER, third, ALLY})
	{
		const s16 hp = Memory{mem.Bytes()}.Read<s16>(member + 0x70);
		ASSERT_TRUE(display.Update(GAME, mem.Bytes(), Bit(Item::Party), false));
		mem.Put<s16>(member + 0x70, 1);
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), Bit(Item::Party), false));
		EXPECT_EQ(Memory{mem.Bytes()}.Read(0x520a84), 0x0c148bacu);
		mem.Put<s16>(member + 0x70, hp);
	}
}

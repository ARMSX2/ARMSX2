// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/GamePanelArt.h"
#include "GamePanelTestSupport.h"

using namespace GamePanelTest;

namespace
{
	struct Disc
	{
		Game game;
		const char* serial;
		u32 crc, player, world, enabled, sprite, arc, textures;
	};

	constexpr Disc US = {Game::WarriorWithin, "SLUS-21022", 0x6b17b39f, 0x7b86c0, 0x7bc4c0, 0x7baefc, 0x7b3470, 0x7b3420, 0x82c130};
	constexpr Disc EUROPE = {Game::WarriorWithinEurope, "SLES-52822", 0x105cc366, 0x7b7cc0, 0x7bbac0, 0x7ba4f8, 0x7b2a70, 0x7b2a20, 0x82b930};
	constexpr u32 WORLD = 0x910000, HEAD = 0x920000, LAYER = 0x930000, DIAL = 0x940000, ENABLED = 0x950000;
	constexpr u32 PRINCE = 0xa00000, OWNER = 0xb00000, LIFE = PRINCE + 0x1000, DISPLAY = OWNER + 0x1000;
	constexpr u32 ITEMS = Bit(Item::Health) | Bit(Item::Magic) | Bit(Item::Clock);
	constexpr u32 Slot(u32 i) { return DIAL + 0x14 + 4 * i; }
	constexpr u32 Node(u32 i) { return 0xc00000 + 0x100 * i; }
	constexpr bool Ring(u32 i) { return (i >= 1 && i <= 3) || (i >= 30 && i <= 35); }
	constexpr bool Sprite(u32 i) { return !i || (i >= 6 && i <= 24); }

	class WarriorWithin : public testing::TestWithParam<Disc>
	{
	protected:
		const Disc p = GetParam();
		GuestMemory mem;

		void SetUp() override
		{
			mem.Put(p.world, WORLD);
			mem.Put(WORLD + 0x4a8, HEAD);
			mem.Put(HEAD + 4, 112u);
			mem.Put(HEAD + 0x14, LAYER);
			mem.Put(LAYER, 0x01010018u);
			mem.Put(LAYER + 4, 20u);
			mem.Put(LAYER + 8, DIAL);
			mem.Put(LAYER + 0x10, OWNER);
			mem.Put(DIAL + 0x10, .42f);
			mem.Put(p.enabled, ENABLED);
			mem.Put(ENABLED, 1u);
			mem.Put(p.player, PRINCE);
			for (const u32 actor : {PRINCE, OWNER})
			{
				mem.Put(actor + 0x18, actor + 0x100);
				mem.Put(actor + 0x104, actor + 0x200);
				mem.Put(actor + 0x248, actor + 0x1000);
			}
			mem.Put(DISPLAY + 0x190, 20u);
			mem.Put(DISPLAY + 0xe4, 1u);
			mem.Put(DISPLAY + 0x68, .8124f);
			mem.Put(DISPLAY + 0xa4, 1u);
			mem.Put(Node(6) + 0x50, .8124f);
			for (u32 i = 0; i < 44; i++)
			{
				mem.Put(Slot(i), Node(i));
				mem.Put(Node(i), Ring(i) ? p.arc : p.sprite);
				mem.Put(Node(i) + 4, i == 2 ? 0u : 5u);
				mem.Put(Node(i) + 0x30, i < 33 ? 0x3da3d70au : 0x3dc18937u);
				mem.Put(Node(i) + 0x34, i < 33 ? 0x3dcac083u : 0x3e44ea4bu);
			}
			Amounts(140, 175, 3, 4);
		}

		void Amounts(u32 life, u32 capacity, u32 sand, u32 tanks)
		{
			mem.Put(LIFE + 0x1f4, life);
			mem.Put(LIFE + 0x1490, capacity);
			mem.Put(LIFE + 0xa94, sand);
			mem.Put(LIFE + 0x11c8, tanks);
			mem.Put(DISPLAY + 0x90, life);
			mem.Put(DISPLAY + 0xb0, capacity);
			mem.Put(DISPLAY + 0xd4, sand);
			mem.Put(DISPLAY + 0xec, tanks);
		}

		u32 Word(u32 at) const
		{
			u32 value;
			std::memcpy(&value, &mem.Bytes()[at], sizeof(value));
			return value;
		}

		void Reject(u32 at, u32 value)
		{
			SCOPED_TRACE(testing::Message() << at << " = " << value);
			const u32 before = Word(at);
			mem.Put(at, value);
			ExpectInvalid(mem, p.game, "inactive or inconsistent dial");
			EXPECT_FALSE(OwnDisplay().Update(p.game, mem.Bytes(), ITEMS, false));
			mem.Put(at, before);
		}
	};

	INSTANTIATE_TEST_SUITE_P(Discs, WarriorWithin, testing::Values(US, EUROPE));
} // namespace

TEST_P(WarriorWithin, ReadsLifeTanksAndTheClippedTimeArc)
{
	EXPECT_EQ(Identify(p.serial, p.crc), p.game);
	EXPECT_EQ(Identify(p.serial, p.crc ^ 1), Game::None);
	const Frame f = mem.Read(p.game);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 140);
	EXPECT_EQ(f[Capacity], 175);
	EXPECT_EQ(f[Magic], 3);
	EXPECT_EQ(f[MagicCap], 4);
	EXPECT_EQ(f[TimeLeft], 812);
	EXPECT_EQ(f[Shown], 1);

	Amounts(0, 100, 0, 3);
	mem.Put(DISPLAY + 0xa4, 0u);
	mem.Put(DISPLAY + 0x68, 1.f);
	mem.Put(Node(6) + 0x50, 1.f);
	const Frame empty = mem.Read(p.game);
	ASSERT_EQ(empty[Valid], 1);
	EXPECT_EQ(empty[Health], 0);
	EXPECT_EQ(empty[Capacity], 100);
	EXPECT_EQ(empty[Magic], 0);
	EXPECT_EQ(empty[MagicCap], 3);
	EXPECT_EQ(empty[TimeLeft], 1000);
	EXPECT_EQ(empty[Shown], 0);
	Amounts(375, 375, 6, 6);
	EXPECT_EQ(mem.Read(p.game)[Valid], 1);
}

TEST_P(WarriorWithin, SkipsFadesPausesAndStaleActors)
{
	for (const u32 at : {p.world, WORLD + 0x4a8, HEAD + 0x14, LAYER + 8, LAYER + 0x10, p.player, p.enabled,
			 OWNER + 0x18, OWNER + 0x104, OWNER + 0x248, PRINCE + 0x18, PRINCE + 0x104, PRINCE + 0x248, Slot(6)})
	{
		for (const u32 pointer : {0u, 0x100002u, GamePanelTest::MEMORY_SIZE})
			Reject(at, pointer);
	}
	Reject(HEAD + 0x14, HEAD);
	Reject(LAYER, 0x01000018);
	Reject(LAYER, 0x01810018);
	Reject(LAYER, 0x01010017);
	Reject(LAYER + 4, 21);
	Reject(ENABLED, 0);
	Reject(DISPLAY + 0x190, 21);
	Reject(DISPLAY + 0x8c, 1);
	Reject(DISPLAY + 0xe4, 0);
	Reject(Node(6), p.arc);
	Reject(Node(6) + 0x50, 0);
	for (const u32 alpha : {0u, 0x3f800001u, 0x7fc00000u})
		Reject(DIAL + 0x10, alpha);
	for (const u32 value : {0xbf800000u, 0x3f800001u, 0x7fc00000u})
	{
		mem.Put(DISPLAY + 0x68, value);
		mem.Put(Node(6) + 0x50, value);
		ExpectInvalid(mem, p.game, "bad time arc");
	}
}

TEST_P(WarriorWithin, RejectsMismatchesAndOutOfRangeAmounts)
{
	for (const u32 at : {LIFE + 0x1f4, LIFE + 0x1490, LIFE + 0xa94, LIFE + 0x11c8})
		Reject(at, Word(at) + 1);
	Amounts(0, 0, 0, 3);
	ExpectInvalid(mem, p.game, "no life gauge");
	Amounts(0, 376, 0, 3);
	ExpectInvalid(mem, p.game, "life limit");
	Amounts(151, 150, 2, 3);
	ExpectInvalid(mem, p.game, "life");
	Amounts(100, 150, 4, 3);
	ExpectInvalid(mem, p.game, "sand");
	Amounts(100, 150, 4, 7);
	ExpectInvalid(mem, p.game, "tanks");
}

TEST_P(WarriorWithin, KeepsTheWeaponAndBossAndRestoresTheDial)
{
	ExpectTheReaderDoesNotNotice(p.game, mem.Bytes());
	const auto before = mem.Bytes();
	OwnDisplay display;
	for (const Item item : {Item::Health, Item::Magic, Item::Clock})
		EXPECT_FALSE(display.Update(p.game, mem.Bytes(), ITEMS ^ Bit(item), false));
	ASSERT_TRUE(display.Update(p.game, mem.Bytes(), ITEMS, false));
	for (u32 i = 0; i < 44; i++)
	{
		EXPECT_EQ(Word(Node(i) + 4), Sprite(i) ? 4u : (i == 2 ? 0u : 5u)) << i;
		EXPECT_EQ(Word(Node(i) + 0x30), Ring(i) ? 0xc0400000u : (i < 33 ? 0x3da3d70au : 0x3dc18937u)) << i;
	}
	auto hidden = mem.Bytes();
	EXPECT_TRUE(AfterLoading().Update(p.game, hidden, 0, false));
	EXPECT_EQ(hidden, before);
	EXPECT_TRUE(display.Update(p.game, mem.Bytes(), ITEMS, true));
	EXPECT_EQ(mem.Bytes(), before);
}

TEST_P(WarriorWithin, WritesNothingOnAnUnknownPartAndChecksOwnershipOnRestore)
{
	for (const u32 at : {Slot(1), Slot(24), Node(24), Node(35), Node(2) + 0x30, Node(35) + 0x34, Node(8) + 4})
	{
		const u32 before = Word(at);
		mem.Put(at, 0u);
		EXPECT_FALSE(OwnDisplay().Update(p.game, mem.Bytes(), ITEMS, false)) << at;
		mem.Put(at, before);
	}
	mem.Put(Node(35) + 0x30, 0xc0400000u);
	EXPECT_FALSE(OwnDisplay().Update(p.game, mem.Bytes(), ITEMS, false));
	mem.Put(Node(35) + 0x30, 0x3dc18937u);
	ExpectItemsComeBackWithout(p.game, mem.Bytes(), p.world, 0);
	std::vector<u32> proofs;
	for (u32 i = 0; i < 44; i++)
		if (Ring(i) || Sprite(i))
			proofs.push_back(Node(i));
	ExpectNothingIsWrittenTo(p.game, mem.Bytes(), p.world, proofs);
}

TEST_P(WarriorWithin, FollowsTheTwoPictureTablesAndRejectsOtherPixels)
{
	auto shots = TexturesInMemory(p.game, AllParts(p.game));
	ASSERT_EQ(shots.size(), 5u);
	constexpr u32 images = 0xd00000, palettes = 0xe00000, pixels = 0xf00000, colors = 0xf10000;
	constexpr u32 entry = images + 252 * 40;
	mem.Put(p.textures, images);
	mem.Put(p.textures + 4, palettes);
	mem.Put(entry, pixels);
	mem.Put(entry + 4, 0x00800080u);
	mem.Put(entry + 8, 0x8036u);
	mem.Put(palettes + 54 * 20, colors);
	mem.Put(pixels + 0x60, 0xabcdef23u);
	mem.Put(colors + 0x60, 0x12345678u);
	CaptureMain(shots, mem.Bytes());
	ASSERT_TRUE(shots.front().captured);
	EXPECT_EQ(shots.front().pixels[0], 0x23);
	EXPECT_EQ(shots.front().palette[0], 0x78);
	EXPECT_FALSE(shots.back().captured);
	EXPECT_EQ(PublishTextures(shots, [](const auto&...) { return true; }), 0u);
	mem.Put(entry + 4, 0x00400080u);
	CaptureMain(shots, mem.Bytes());
	EXPECT_FALSE(shots.front().captured);
	mem.Put(p.textures, 0u);
	CaptureMain(shots, mem.Bytes());
	EXPECT_FALSE(shots.front().captured);
}

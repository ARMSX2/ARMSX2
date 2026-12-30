// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The Sopranos: the reader, what comes off its screen, and its pictures.

#include "panels/Sopranos/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <cstring>
#include <functional>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::Sopranos;
	constexpr u32 DISPLAY = 0x1a80a20, ENTRIES = 0x14d4fc8, ONLY_LAYER = 0x14e1a88, HAS_ONLY_LAYER = 0x14e1a8c;
	constexpr u32 PARTS[] = {0x53b8, 0x5360, 0x5410, 0x5470, 0x54c8, 0x5528, 0x5580, 0x55d8, 0x56ec, 0x5694, 0x563c};
	enum : u32
	{
		GLASS,
		HEALTH,
		LOW_HEALTH,
		RESPECT,
		LOW_RESPECT,
		STARS,
		GUN,
		HAS_ROUNDS,
		FOE_GLASS,
		FOE,
		LOW_FOE,
	};

	u32 PartAt(u32 part) { return DISPLAY + PARTS[part]; }
	/// The last part has the last entry there is.
	u32 IndexOf(u32 part) { return part == LOW_FOE ? 0xbf : 3 + part; }
	u32 EntryAt(u32 part) { return ENTRIES + IndexOf(part) * 0x2c; }

	void Put(GuestMemory& mem, u32 part, s32 picture, float share, bool hidden = false)
	{
		mem.Put(PartAt(part) + 0x24, 0x1450000 + IndexOf(part));
		mem.Put(PartAt(part) + 0x3c, u32(hidden));
		mem.Put(PartAt(part) + 0x4c, share);
		mem.Put(EntryAt(part) + 8, picture);
		mem.Put(EntryAt(part) + 0x1c, 1);
		mem.Put(EntryAt(part) + 0x24, 0x45);
		mem.Put(EntryAt(part) + 0x28, PartAt(part));
	}

	/// In a fight, with two stars and a gun.
	GuestMemory InTheGym()
	{
		GuestMemory mem;
		mem.Put(DISPLAY + 0x190, 1);
		mem.Put(DISPLAY + 0x180, 16);
		mem.Put(0x4aa140, 5066);
		mem.Put(ONLY_LAYER, 14); // from the last film
		for (const u32 part : {GLASS, FOE_GLASS, GUN, HAS_ROUNDS})
			Put(mem, part, 0, 0);
		Put(mem, HEALTH, 0, 0.89f);
		Put(mem, LOW_HEALTH, 0, 0.89f, true);
		Put(mem, RESPECT, 1, 0);
		Put(mem, LOW_RESPECT, 1, 0, true);
		Put(mem, STARS, 2, 0);
		Put(mem, FOE, 0, 0.25f);
		Put(mem, LOW_FOE, 0, 0.25f, true);
		return mem;
	}

	GuestMemory With(const std::function<void(GuestMemory&)>& change)
	{
		GuestMemory mem = InTheGym();
		change(mem);
		return mem;
	}

	s32 Value(const std::function<void(GuestMemory&)>& change, u32 value)
	{
		const Frame f = With(change).Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		return f[Points + value];
	}

	u32 WordAt(const std::vector<u8>& memory, u32 address)
	{
		u32 value;
		std::memcpy(&value, &memory[address], sizeof(value));
		return value;
	}

	void Hide(GuestMemory& mem, u32 part) { mem.Put(PartAt(part) + 0x3c, 1); }
	void Show(GuestMemory& mem, u32 part) { mem.Put(PartAt(part) + 0x3c, 0); }
} // namespace

TEST(GamePanels, SopranosShowsWhatTheGameShows)
{
	const Frame f = InTheGym().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	const s32 expected[] = {890, 0, 1000, 0, 2, 1, 16, 250, 0, 5066};
	static_assert(std::size(expected) == SOPRANOS_MONEY + 1);
	for (size_t i = 0; i < std::size(expected); i++)
		EXPECT_EQ(f[Points + i], expected[i]) << i;

	EXPECT_EQ(Value([](GuestMemory& mem) { Show(mem, LOW_HEALTH); }, SOPRANOS_HEALTH_FLASHES), 1);
	EXPECT_EQ(Value([](GuestMemory& mem) { Show(mem, LOW_RESPECT); }, SOPRANOS_RESPECT_FLASHES), 1);
	EXPECT_EQ(Value([](GuestMemory& mem) { Show(mem, LOW_FOE); }, SOPRANOS_FOE_FLASHES), 1);
	EXPECT_EQ(Value([](GuestMemory& mem) { Hide(mem, FOE); }, SOPRANOS_FOE), -1);
	EXPECT_EQ(Value([](GuestMemory& mem) { Hide(mem, FOE), mem.Put(PartAt(FOE) + 0x4c, 1.0f); }, SOPRANOS_FOE), -1);
	EXPECT_EQ(Value([](GuestMemory& mem) { Hide(mem, GUN); }, SOPRANOS_HAS_GUN), 0);
	EXPECT_EQ(Value([](GuestMemory& mem) { Hide(mem, HAS_ROUNDS); }, SOPRANOS_ROUNDS), -1);
	EXPECT_EQ(Value([](GuestMemory& mem) { Hide(mem, STARS); }, SOPRANOS_STARS), 0);
	EXPECT_EQ(Value([](GuestMemory& mem) { Put(mem, STARS, 3, 0); }, SOPRANOS_STARS), 3);
	EXPECT_EQ(Value([](GuestMemory& mem) { Put(mem, GUN, -1, 0); }, SOPRANOS_HAS_GUN), 0) << "a part without a picture";
	EXPECT_EQ(Value([](GuestMemory& mem) { mem.Put(DISPLAY + 0x180, 1000); }, SOPRANOS_ROUNDS), 999);
	EXPECT_EQ(Value([](GuestMemory& mem) { mem.Put(DISPLAY + 0x180, -1); }, SOPRANOS_ROUNDS), 0);
	for (const float share : {-0.1f, 1.1f, NOT_A_NUMBER})
		EXPECT_EQ(Value([&](GuestMemory& mem) { mem.Put(PartAt(FOE) + 0x4c, share); }, SOPRANOS_FOE), -1) << share;
	EXPECT_EQ(Value([](GuestMemory& mem) { mem.Put(ENTRIES + 0xbf * 0x2c + 0x28, 0), Show(mem, LOW_FOE); }, SOPRANOS_FOE_FLASHES), 0);
}

TEST(GamePanels, SopranosHasNoPanelWithoutTheDisplay)
{
	const GuestMemory good = InTheGym();
	ExpectRejected<u32>(good, GAME, DISPLAY + 0x190, 0, "the display has gone out");
	ExpectRejected<u32>(good, GAME, HAS_ONLY_LAYER, 1, "a film or the menu");
	GuestMemory own = good;
	own.Put(HAS_ONLY_LAYER, 1);
	own.Put(ONLY_LAYER, 10);
	EXPECT_EQ(own.Read(GAME)[Valid], 1);
	for (const u32 part : {HEALTH, RESPECT})
	{
		ExpectRejected<u32>(good, GAME, PartAt(part) + 0x3c, 1, "a part the game hides");
		ExpectRejected<u32>(good, GAME, PartAt(part) + 0x24, 0, "no entry");
		ExpectRejected<u32>(good, GAME, PartAt(part) + 0x24, 0x1450000, "the first entry is nobody's");
		ExpectRejected<u32>(good, GAME, PartAt(part) + 0x24, 0x1450000 + 0xc0, "no such entry");
		ExpectRejected<u16>(good, GAME, EntryAt(part) + 0x24, 0x46, "used again since");
		ExpectRejected<u32>(good, GAME, EntryAt(part) + 0x28, PartAt(STARS), "another part's");
		ExpectRejected<s32>(good, GAME, EntryAt(part) + 8, 2, "no bar has that");
		ExpectRejected(good, GAME, PartAt(part) + 0x4c, NOT_A_NUMBER, "no number");
	}
	// The entries it must not go by would do.
	GuestMemory first = good;
	first.Put(PartAt(HEALTH) + 0x24, 0x1450000);
	first.Put(ENTRIES + 0x24, 0x45);
	first.Put(ENTRIES + 0x28, PartAt(HEALTH));
	ExpectInvalid(first, GAME, "the first entry");
	GuestMemory behind = good;
	behind.Put(PartAt(HEALTH) + 0x24, 0x1450000 + 0xc0);
	behind.Put(ENTRIES + 0xc0 * 0x2c + 0x24, 0x45);
	behind.Put(ENTRIES + 0xc0 * 0x2c + 0x28, PartAt(HEALTH));
	ExpectInvalid(behind, GAME, "behind the last one");
	ExpectRejected<s32>(good, GAME, EntryAt(STARS) + 8, 4, "too many stars");
	ExpectRejected<s32>(good, GAME, 0x4aa140, -1, "debts");
	ExpectRejected<s32>(good, GAME, 0x4aa140, 10000000, "too rich");
}

TEST(GamePanels, SopranosTakesEachPartOffByItself)
{
	const GuestMemory good = InTheGym();
	ExpectTheReaderDoesNotNotice(GAME, good.Bytes());
	for (const u32 items : {Bit(Item::Health), Bit(Item::Foe), ~0u})
	{
		std::vector<u8> memory = good.Bytes();
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, memory, items, false));
		for (u32 part = 0; part < std::size(PARTS); part++)
			EXPECT_EQ(WordAt(memory, EntryAt(part) + 0x1c), items & Bit(part < FOE_GLASS ? Item::Health : Item::Foe) ? 0x8001u : 1u) << part;
		std::vector<u8> loaded = memory;
		display.Update(GAME, memory, 0, false);
		OwnDisplay later = AfterLoading();
		later.Update(GAME, loaded, 0, false);
		EXPECT_EQ(memory, good.Bytes()) << items;
		EXPECT_EQ(loaded, good.Bytes()) << items;
	}
	ExpectItemsComeBackWithout(GAME, good.Bytes(), PartAt(STARS) + 0x24, 0);
	ExpectNothingIsWrittenTo(GAME, good.Bytes(), PartAt(STARS) + 0x24, {EntryAt(0) + 0x28, EntryAt(1) + 0x28, EntryAt(2) + 0x28, EntryAt(3) + 0x28,
		EntryAt(4) + 0x28, EntryAt(5) + 0x28, EntryAt(6) + 0x28, EntryAt(7) + 0x28, EntryAt(8) + 0x28, EntryAt(9) + 0x28, EntryAt(10) + 0x28});
	// Without one of the entries, or with another page, the game keeps them all.
	for (const auto& [address, value] : {std::pair(EntryAt(GUN) + 0x1c, 2u), std::pair(PartAt(GUN) + 0x24, 0u)})
	{
		const GuestMemory other = With([&, address = address, value = value](GuestMemory& mem) { mem.Put(address, value); });
		std::vector<u8> memory = other.Bytes();
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, memory, ~0u, false));
		EXPECT_EQ(memory, other.Bytes());
	}
}

TEST(GamePanels, SopranosFindsItsPictures)
{
	const struct
	{
		const char* name;
		u32 file, side;
	} EXPECTED[] = {{"sheet", 0x51bb00, 128}, {"letters", 0x4be3c0, 256}};
	GuestMemory mem = InTheGym();
	for (const auto& e : EXPECTED)
	{
		for (u32 at = e.file; at < e.file + 0x80 + e.side * e.side + 0x400; at += 4)
			mem.Put(at, at);
		mem.Put(e.file, 0x65);
		mem.Put(e.file + 0x14, e.side << 16 | e.side);
	}
	const auto capture = [](const GuestMemory& from) {
		GuestMemory copy = from;
		std::vector<Snapshot> shots = TexturesInMemory(GAME, ~0u);
		CaptureMain(shots, copy.Bytes());
		return shots;
	};
	const std::vector<Snapshot> shots = capture(mem);
	ASSERT_EQ(shots.size(), std::size(EXPECTED));
	for (size_t i = 0; i < shots.size(); i++)
	{
		const auto& e = EXPECTED[i];
		EXPECT_STREQ(shots[i].texture.name, e.name);
		ASSERT_TRUE(shots[i].captured) << e.name;
		EXPECT_EQ(shots[i].pixels.size(), e.side * e.side) << e.name;
		EXPECT_EQ(WordAt(shots[i].pixels, 0), e.file + 0x80) << e.name;
		EXPECT_EQ(WordAt(shots[i].palette, 0), e.file + 0x80 + e.side * e.side) << e.name;
		for (const auto& [address, value] : {std::pair(e.file, 0x66u), std::pair(e.file + 0x14, e.side << 16 | 64), std::pair(e.file + 0x14, 64 << 16 | e.side)})
		{
			GuestMemory other = mem;
			other.Put(address, value);
			const std::vector<Snapshot> now = capture(other);
			for (size_t j = 0; j < now.size(); j++)
				EXPECT_EQ(now[j].captured, j != i) << e.name << " " << std::hex << address;
		}
	}
}

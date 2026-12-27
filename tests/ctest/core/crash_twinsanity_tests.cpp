// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Crash Twinsanity's panel: its reader, what it takes off the screen, and the pictures from the disc.

#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include "GamePanels/Panel.h"

#include <cstdio>
#include <cstring>
#include <set>
#include <string>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::CrashTwinsanity;
	constexpr u32 ROOT = 0x309508, ROOT_AT = 0x98c140, STATE = ROOT_AT + 4, HIDDEN = ROOT_AT + 0x5d4, PROGRESS = ROOT_AT + 0x960,
				  PROGRESS_AT = 0x98c630, PLACES = PROGRESS_AT + 0x34;

	constexpr s32 PLACE[] = {0, 1, 1, 2, 3, 0, 4, 5, 5, 6, 7, 7, 4, 8, -1, 9, 9, 10, 11, 8, 12, 13, 14, 15, 12};
	constexpr s32 TITLE[] = {0, 4, 4, 5, 6, 0, 1, 7, 7, 8, 9, 9, 1, 2, 10, 11, 11, 12, 13, 2, 3, 14, 15, 16, 3};
	constexpr u8 STORY[] = {0, 2, 6, 8, 10, 16, 16, 18, 22, 24, 26, 30, 36, 36, 36, 38, 42, 44, 46, 52, 52, 55, 58, 61, 68};

	/// 87 wumpa fruit, 24 lives, Cortex, and the twelfth stage, whose place is the eighth.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put(ROOT, ROOT_AT);
		mem.Put<u32>(ROOT_AT, 0x1810000);
		mem.Put<u32>(STATE, 0x60c44c);
		mem.Put(PROGRESS, PROGRESS_AT);
		mem.Put<u32>(PROGRESS_AT, 25 << 7 | 87 | 0x3ffffu << 14);
		mem.Put<u32>(PROGRESS_AT + 4, 14 << 21 | 11 << 16 | 0x6110);
		mem.Put<u32>(PLACES, 0xffff013f);
		mem.Put<u32>(PLACES + 7 * 4, 0x12b);
		mem.Put<u32>(PLACES + 15 * 4, 0xfec1);
		mem.Put<u32>(PLACES + 16 * 4, 0x13f);
		// The game's own tables: the place and the name of each stage, and what the steps of the story count for.
		constexpr u32 NAMES = 0x309628;
		for (u32 stage = 0; stage < 25; stage++)
		{
			mem.Put(0x2e6c40 + stage * 4, PLACE[stage]);
			mem.Put(0x2e6cc8 + stage * 4, NAMES + TITLE[stage] * 8);
			mem.Put(0x2e6ca8 + stage, STORY[stage]);
		}
		for (u32 title = 0; title < 17; title++)
		{
			char name[8];
			std::snprintf(name, sizeof(name), title < 4 ? "Hub%02u" : "Level%02u", title < 4 ? title + 1 : title - 3);
			std::memcpy(&mem.Bytes()[NAMES + title * 8], name, sizeof(name));
		}
		return mem;
	}

	s32 Value(const GuestMemory& mem, GamePanels::TwinsanityValue what) { return mem.Read(GAME)[Points + u32(what)]; }
} // namespace

TEST(GamePanels, CrashTwinsanityIsTheUsDisc)
{
	EXPECT_EQ(Identify("SLUS-20909", 0x8CFAB4EA), GAME);
	EXPECT_EQ(Identify("SLUS-20909", 0x8CFAB4EB), Game::None);
}

TEST(GamePanels, ReadsCrashTwinsanity)
{
	using namespace GamePanels;
	const GuestMemory mem = Playing();
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	EXPECT_EQ(Value(mem, TWIN_WUMPA), 87);
	EXPECT_EQ(Value(mem, TWIN_LIVES), 24);
	EXPECT_EQ(Value(mem, TWIN_HEAD), 1);
	EXPECT_EQ(Value(mem, TWIN_TITLE), 9);
	EXPECT_EQ(Value(mem, TWIN_CRYSTALS), 2);
	EXPECT_EQ(Value(mem, TWIN_GEMS), 0x2b);
	EXPECT_EQ(Value(mem, TWIN_PERCENT), 36 + (6 + 4 + 1) / 3);
}

TEST(GamePanels, CrashTwinsanityKnowsEveryStage)
{
	using namespace GamePanels;
	GuestMemory mem = Playing();
	for (u32 place = 0; place < 16; place++)
		mem.Put(PLACES + place * 4, place + 1);
	for (u32 stage = 0; stage < 25; stage++)
	{
		mem.Put(PROGRESS_AT + 4, stage << 16);
		EXPECT_EQ(Value(mem, TWIN_GEMS), stage == 14 ? 0 : PLACE[stage] + 1) << stage;
		EXPECT_EQ(Value(mem, TWIN_TITLE), TITLE[stage]) << stage;
	}
	ExpectRejected<u32>(mem, GAME, PROGRESS_AT + 4, 25 << 16, "there is no such stage");
	// The last one's name is not that of a title.
	ExpectRejected<u32>(mem, GAME, 0x2e6cc8 + 24 * 4, 0, "no name");
	for (const char* name : {"Hub00", "Hub05", "Hub0x", "Level00", "Level14", "Legal01", "Leg"})
	{
		GuestMemory other = mem;
		std::memcpy(&other.Bytes()[0x309628 + 3 * 8], name, std::strlen(name) + 1);
		ExpectInvalid(other, GAME, name);
	}
}

TEST(GamePanels, CrashTwinsanityCountsPercent)
{
	using namespace GamePanels;
	GuestMemory mem = Playing();
	const auto expect = [&](u32 step, u32 places, s32 percent) {
		for (u32 place = 0; place < 16; place++)
			mem.Put<u32>(PLACES + place * 4, place < places ? 0x13f : 0);
		mem.Put(PROGRESS_AT + 4, step << 21);
		EXPECT_EQ(Value(mem, TWIN_PERCENT), percent) << step << ", " << places;
	};
	for (u32 step = 0; step < 25; step++)
		expect(step, 0, STORY[step]);
	expect(24, 16, 100);
	ExpectRejected<u32>(mem, GAME, PROGRESS_AT + 4, 25 << 21, "there is no such step");
}

TEST(GamePanels, CrashTwinsanityCanHaveNoCounters)
{
	using namespace GamePanels;
	GuestMemory mem = Playing();
	for (const u32 kind : {1, 2})
	{
		mem.Put<u32>(PROGRESS_AT + 4, 0x6010 | kind);
		EXPECT_EQ(Value(mem, TWIN_WUMPA), -1);
		EXPECT_EQ(Value(mem, TWIN_LIVES), -1);
		EXPECT_EQ(Value(mem, TWIN_CRYSTALS), 2);
	}
	mem.Put<u32>(PROGRESS_AT + 4, 0x6f10);
	mem.Put<u32>(PROGRESS_AT, 5);
	EXPECT_EQ(Value(mem, TWIN_LIVES), 0);
	EXPECT_EQ(Value(mem, TWIN_HEAD), TWIN_HEADS);
}

TEST(GamePanels, CrashTwinsanityHasAPageOnlyWhileItIsPlayed)
{
	GuestMemory mem = Playing();
	for (u32 state = 0; state < 0x40; state++)
	{
		mem.Put(STATE, 0x80600000 | state << 12 | 12 << 6);
		EXPECT_EQ(mem.Read(GAME)[Valid], state == 12) << state;
	}
	mem.Put<u32>(STATE, 0x60c44c);
	// What a missing object would seem to say
	mem.Put<u32>(4, 0xc000);
	mem.Put(0x960, PROGRESS_AT);
	ExpectRejected<u32>(mem, GAME, ROOT, 0, "no game");
	ExpectRejected<u32>(mem, GAME, PROGRESS, 0, "no progress");
	ExpectRejected<u32>(mem, GAME, PROGRESS, PROGRESS_AT + 1, "that is no object");
}

TEST(GamePanels, CrashTwinsanityTakesBothCountersOff)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(HIDDEN, 0x40);
	ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());
	const std::vector<u8> before(mem.Bytes().begin(), mem.Bytes().end());
	const auto value = [&] {
		u32 word;
		std::memcpy(&word, &mem.Bytes()[HIDDEN], 4);
		return word;
	};
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), Bit(Item::Score), false));
	EXPECT_EQ(value(), 0x340u);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_TRUE(std::ranges::equal(mem.Bytes(), before));
}

TEST(GamePanels, CrashTwinsanityWritesNothingBeforeTheGameRuns)
{
	// There is no object yet, and at its place from address 0 on is the console's own program.
	GuestMemory mem;
	mem.Put<u32>(0x5d4, 0x8c420300);
	for (const u32 root : {0u, 0xac602b00u})
	{
		mem.Put(ROOT, root);
		std::vector<u8> memory = mem.Bytes();
		OwnDisplay display, later = AfterLoading();
		for (const u32 items : {~0u, 0u})
		{
			EXPECT_FALSE(display.Update(GAME, memory, items, false)) << root;
			EXPECT_FALSE(later.Update(GAME, memory, items, false)) << root;
		}
		EXPECT_EQ(memory, mem.Bytes()) << root;
	}
}

// ---- The disc ----

namespace
{
	constexpr u32 PACK = 475688, ICONS = 3535951, TITLES = 512771, FONT = 0xa25d;
	constexpr u32 ICON_AT[] = {236, 8788, 17341, 25892, 34443, 42999, 51560, 60113, 68664, 77216, 85768, 94321, 102871, 111424, 128534};

	u32 TitleAt(u32 i) { return TITLES + 236 + std::min(i, 4u) * 24933 + (i - std::min(i, 4u)) * 24935; }

	/// The numbers of one picture as the GS has them after they were sent: `pages` pages, 64 pixels of 32 bits wide.
	void PutPicture(std::vector<u8>& pack, u32 at, u32 pages, u32 seed)
	{
		const u32 words[] = {0x8000 | pages * 512, 0x08000000};
		std::memcpy(&pack[at - 16], words, 8);
		for (u32 i = 0; i < pages * 8192; i++)
			pack[at + i] = i * 7 + i / 251 + seed;
	}

	void PutFolder(std::vector<u8>& list, size_t at, const char* name, u32 sector, u32 size)
	{
		const u8 length = std::strlen(name);
		list[at] = 48;
		std::memcpy(&list[at + 2], &sector, 4);
		std::memcpy(&list[at + 10], &size, 4);
		list[at + 32] = length;
		std::memcpy(&list[at + 33], name, length);
	}

	Disc PackedDisc(u32 size = 921960448)
	{
		Disc disc;
		std::vector<u8>& volume = disc.Add(16, 2048);
		std::memcpy(&volume[1], "CD001", 5);
		constexpr u32 ROOT_SECTOR = 20, LIST_SIZE = 2048;
		std::memcpy(&volume[156 + 2], &ROOT_SECTOR, 4);
		std::memcpy(&volume[156 + 10], &LIST_SIZE, 4);
		std::vector<u8>& root = disc.Add(20, 2048);
		PutFolder(root, 0, "CRASH6", 21, 2048);
		root[25] = 2;
		PutFolder(disc.Add(21, 2048), 0, "CRASH.BD;1", PACK, size);
		std::vector<u8>& pack = disc.Add(PACK, 1800 * 2048);
		PutPicture(pack, FONT, 5, 3);
		for (u32 i = 0; i < std::size(ICON_AT); i++)
			PutPicture(pack, ICONS + ICON_AT[i], 1, i);
		for (u32 i = 0; i < 17; i++)
			PutPicture(pack, TitleAt(i), 3, i * 5);
		return disc;
	}

	bool Loads(Disc disc, Collector& out) { return PublishDisc(GAME, disc.Reader(), out.Sink(), 0); }

	/// A pixel of a picture that was sent as 32-bit pixels and is read as numbers of its colours, from the lower edge up.
	u32 Expected(const u8* sent, u32 pages, u32 colors, int height, int x, int y)
	{
		using namespace GamePanels;
		std::vector<u8> memory(pages * 8192);
		for (u32 i = 0; i < pages * 2048; i++)
			std::memcpy(&memory[Position(i % 64, i / 64, 64, 32) * 4], sent + i * 4, 4);
		const u8 index = memory[Position(x, height - 1 - y, 128, 8)];
		const u8* color = &memory[colors * 256 + Position(index % 16, index / 16, 64, 32) * 4];
		const auto bright = [](u32 v) { return std::min(v * 3 / 2, 255u); };
		return std::min<u32>(color[3], 127) * 255 / 127 << 24 | bright(color[0]) << 16 | bright(color[1]) << 8 | bright(color[2]);
	}
} // namespace

TEST(GamePanelArt, LoadsCrashTwinsanitysPictures)
{
	Disc disc = PackedDisc();
	Collector out;
	ASSERT_TRUE(Loads(disc, out));
	std::set<std::string> names;
	for (const Picture& p : out.pictures)
		names.insert(p.name);
	EXPECT_EQ(names.size(), out.pictures.size());
	EXPECT_EQ(names.size(), 1u + 15 + 17);
	const std::vector<u8>& pack = disc.At(PACK);
	const auto expect = [&](const std::string& name, int width, int height, u32 at, u32 pages, u32 colors) {
		const auto p = std::ranges::find(out.pictures, name, &Picture::name);
		ASSERT_NE(p, out.pictures.end()) << name;
		ASSERT_EQ(p->width, width) << name;
		ASSERT_EQ(p->height, height) << name;
		for (int y = 0; y < height; y += 5)
		{
			for (int x = y % 3; x < width; x += 7)
				ASSERT_EQ(p->pixels[y * width + x], Expected(&pack[at], pages, colors, height, x, y)) << name << ": " << x << ", " << y;
		}
	};
	constexpr const char* ICON_NAMES[] = {"head0", "head1", "head2", "head3", "head4", "head5", "nogem", "gem0", "gem1", "gem2", "gem3", "gem4",
		"gem5", "wumpa", "crystal"};
	for (u32 i = 0; i < std::size(ICON_NAMES); i++)
		expect(ICON_NAMES[i], i == 13 ? 32 : 64, 64, ICONS + ICON_AT[i], 1, i == 13 ? 4 : 16);
	for (u32 i = 0; i < 17; i++)
		expect("title" + std::to_string(i), 128, 128, TitleAt(i), 3, 64);

	const auto digits = std::ranges::find(out.pictures, "digits", &Picture::name);
	ASSERT_NE(digits, out.pictures.end());
	ASSERT_EQ(digits->width, 11 * 36);
	ASSERT_EQ(digits->height, 46);
	constexpr int LEFT[] = {58, 1, 18, 48, 1, 33, 67, 98, 1, 33, 84}, TOP[] = {185, 93, 93, 93, 139, 139, 139, 139, 185, 185, 47},
				  WIDTH[] = {31, 17, 30, 29, 32, 34, 31, 27, 32, 25, 26};
	for (int i = 0; i < 11; i++)
	{
		const int from = (36 - WIDTH[i]) / 2;
		for (int y = 0; y < 46; y += 9)
		{
			for (int x = 0; x < 36; x++)
			{
				const bool in = x >= from && x < from + WIDTH[i];
				ASSERT_EQ(digits->pixels[(y * 11 + i) * 36 + x], in ? Expected(&pack[FONT], 5, 128, 256, LEFT[i] + x - from, TOP[i] + y) : 0)
					<< i << ": " << x << ", " << y;
			}
		}
	}
}

TEST(GamePanelArt, ReadsCrashTwinsanitysPicturesInTheOrderOfTheDisc)
{
	Disc disc = PackedDisc();
	Collector out;
	std::vector<u32> sectors;
	const auto noting = [&, read = disc.Reader()](u32 sector, std::span<u8> dest) { return sectors.push_back(sector), read(sector, dest); };
	ASSERT_TRUE(PublishDisc(GAME, noting, out.Sink(), 0));
	EXPECT_TRUE(std::ranges::is_sorted(sectors));
}

TEST(GamePanelArt, StopsLoadingCrashTwinsanitysPictures)
{
	for (const u32 limit : {1, 4, 18})
	{
		Collector out;
		out.limit = limit;
		EXPECT_FALSE(Loads(PackedDisc(), out));
		EXPECT_EQ(out.pictures.size(), limit);
	}
}

TEST(GamePanelArt, SurvivesOtherDiscsThanCrashTwinsanitys)
{
	for (const u32 at : {FONT, ICONS + ICON_AT[14], TitleAt(16)})
	{
		for (const u32 word : {16, 12})
		{
			Disc disc = PackedDisc();
			disc.At(PACK)[at - word] ^= 1;
			Collector out;
			EXPECT_FALSE(Loads(disc, out)) << at << ", " << word;
		}
	}
	Collector out;
	EXPECT_FALSE(Loads(PackedDisc(1700 * 2048), out)) << "the pack ends before the icons do";
	EXPECT_FALSE(Loads(PackedDisc(0), out));
	EXPECT_FALSE(Loads(Disc(), out));
}

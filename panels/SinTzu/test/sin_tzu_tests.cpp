// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The panel of Batman: Rise of Sin Tzu: its reader, what it takes off the screen, and the pictures from main memory.

#include "panels/SinTzu/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"
#include "GamePanels/Panel.h"

#include <map>
#include <string>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::SinTzu;
	constexpr u32 TREE = 0x565b80, TREE_AT = 0x700000, NODES = 0x710000, PIECES = 0x720000, LISTS = 0x740000, SKINS = 0x760000;
	constexpr u32 LEVEL = 0x55a2d0, LEVEL_AT = 0x780000, STATUS = 0x790000, PICTURES = 0x800000;
	constexpr u32 FIRST_FRAME = 0x4b000002, SECOND_FRAME = 0x4b00001d, GOAL = 0x4b0001a6, OTHER_GOAL = 0x36b0067b, CLOCK = 0x4b00018b;

	/// Everything the panel looks for, with the parts of what it takes away, and SIDES. The other pieces of the game are left out.
	const std::map<u32, std::vector<u32>> DISPLAY = {{FIRST_FRAME, {0x4b000003, 0x4b000004}}, {0x4b000030, {0x4b000031}}, {0x4b00008f, {0x4b000090}},
		{0x4b000010, {0x4b000011}}, {0x4b0000c9, {0x4b0000ca}}, {0x4b0004a8, {0x4b0004a9}}, {0x4b000057, {0x4b000058, 0x4b000059}},
		{0x4b00005a, {0x4b00005b}}, {0x4b00005d, {0x4b00005e}}, {SECOND_FRAME, {0x4b00001e}}, {0x4b000032, {0x4b000033}},
		{0x4b00015c, {0x4b00015d}}, {0x4b000155, {0x4b000156}}, {0x4b0000e6, {0x4b0000e7}}, {0x4b0004df, {0x4b0004e0}},
		{0x4b000069, {0x4b00006a, 0x4b00006b}}, {0x4b00006c, {0x4b00006d}}, {0x4b00006f, {0x4b000070}},
		{GOAL, {CLOCK, 0x4b00018c, 0x4b00018d, 0x4b00018e}}, {OTHER_GOAL, {0x36b0067c, 0x36b0067d, 0x4b000e69}}};

	/// The gadgets beside the one in hand, which the panel does not have.
	constexpr u32 SIDES[] = {0x4b00005a, 0x4b00005d, 0x4b00006c, 0x4b00006f};

	std::vector<u32> Numbers()
	{
		std::vector<u32> all;
		for (const auto& [top, parts] : DISPLAY)
		{
			all.push_back(top);
			all.insert(all.end(), parts.begin(), parts.end());
		}
		std::ranges::sort(all);
		return all;
	}

	u32 Index(u32 number)
	{
		const std::vector<u32> all = Numbers();
		return std::ranges::find(all, number) - all.begin();
	}
	u32 NodeOf(u32 number) { return NODES + Index(number) * 0x20; }
	u32 PieceOf(u32 number) { return PIECES + Index(number) * 0x100; }

	/// The middle one of these is the root, and so on for both halves.
	u32 PutTree(GuestMemory& mem, std::span<const u32> numbers)
	{
		if (numbers.empty())
			return TREE_AT + 0xc;
		const size_t middle = numbers.size() / 2;
		const u32 node = NodeOf(numbers[middle]);
		mem.Put(node, PutTree(mem, numbers.first(middle)));
		mem.Put(node + 4, PutTree(mem, numbers.subspan(middle + 1)));
		mem.Put(node + 0xc, numbers[middle]);
		mem.Put(node + 0x10, PieceOf(numbers[middle]));
		return node;
	}

	void PutSkin(GuestMemory& mem, u32 number, u32 slot)
	{
		const u32 at = SKINS + Index(number) * 0x80;
		mem.Put(PieceOf(number) + 0x30, at);
		mem.Put(at + 0x10, at + 0x20);
		mem.Put(at + 0x2c, at + 0x40);
		mem.Put(at + 0x48, at + 0x50);
		mem.Put(at + 0x64, slot);
	}

	void PutPlayer(GuestMemory& mem, u32 player, s32 health, s32 power, s32 number)
	{
		const u32 display = LEVEL_AT + 0x1000 + player * 0x100, status = STATUS + player * 0x1000;
		mem.Put(LEVEL_AT + (player ? 0x2c : 0x18), display);
		mem.Put(display + 4, status);
		mem.Put<u32>(status, 0x531b50);
		mem.Put(status + 4, status + 0x800);
		mem.Put(status + 0xc, status + 0x900);
		mem.Put(status + 0x838, health);
		mem.Put(status + 0x960, power);
		mem.Put(status + 0x4d4, number);
	}

	/// Two players with one goal and a clock. The other goal is not on the screen.
	GuestMemory Playing()
	{
		GuestMemory mem;
		const std::vector<u32> all = Numbers();
		mem.Put(TREE, TREE_AT);
		mem.Put<u32>(TREE_AT + 0x18, 0);
		mem.Put(TREE_AT + 0xc, PutTree(mem, all));
		for (const u32 number : all)
		{
			mem.Put(PieceOf(number) + 4, number);
			mem.Put<u8>(PieceOf(number) + 0xd, 1);
			mem.Put<u32>(PieceOf(number) + 0x10, 2);
			mem.Put(PieceOf(number) + 0x14, 30.0f);
		}
		for (const auto& [top, parts] : DISPLAY)
		{
			const u32 list = LISTS + Index(top) * 0x100, end = list + 0xc;
			mem.Put(PieceOf(top) + 0x38, list);
			mem.Put(list + 0x10, list + 0x20);
			for (u32 i = 0; i < parts.size(); i++)
			{
				mem.Put(list + 0x20 + i * 0x10 + 4, i + 1 < parts.size() ? list + 0x30 + i * 0x10 : end);
				mem.Put(list + 0x20 + i * 0x10 + 8, PieceOf(parts[i]));
			}
		}
		mem.Put(LEVEL, LEVEL_AT);
		PutPlayer(mem, 0, 485, 9, 3);
		PutPlayer(mem, 1, 700, 100, 2);
		PutSkin(mem, 0x4b000031, 0x56ff24);
		PutSkin(mem, 0x4b000033, 0x56ff28);
		PutSkin(mem, 0x4b000059, 0x56fee4);
		PutSkin(mem, 0x4b00006b, 0x56fefc);
		PutSkin(mem, 0x4b00018c, 0x56fff8);
		PutSkin(mem, 0x4b000e69, 0x56fff4);
		mem.Put<u8>(PieceOf(OTHER_GOAL) + 0xd, 0);
		mem.Put<u32>(PieceOf(0x4b00018d) + 0xe8, 4);
		mem.Put<u32>(PieceOf(0x4b00018e) + 0xe8, 8);
		mem.Put<u32>(PieceOf(CLOCK) + 0xe8, 67999);
		mem.Put<u32>(PieceOf(0x36b0067c) + 0xe8, 10);
		mem.Put<u32>(PieceOf(0x36b0067d) + 0xe8, 14);
		return mem;
	}

	constexpr u32 COUNT = GamePanels::TZU_PLAYERS + 2 * GamePanels::TZU_PLAYER_VALUES;
	using Values = std::vector<s32>;

	Values Of(const GuestMemory& mem)
	{
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		return Values(&f[Points], &f[Points] + COUNT);
	}

	const Values GOOD = {2, 4, 8, -1, -1, -1, 67, 1, 0, 485, 9, 3, 0, 1, 1, 700, 100, 2, 6};

	/// The values of the good frame with some of them changed.
	Values With(std::initializer_list<std::pair<u32, s32>> changes)
	{
		Values values = GOOD;
		for (const auto& [at, value] : changes)
			values[at] = value;
		return values;
	}
	template <typename T>
	Values After(u32 address, T value)
	{
		GuestMemory mem = Playing();
		mem.Put(address, value);
		return Of(mem);
	}
} // namespace

TEST(GamePanels, SinTzuIsTheUsDisc)
{
	EXPECT_EQ(Identify("SLUS-20709", 0x24280F22), GAME);
	EXPECT_EQ(Identify("SLUS-20709", 0x24280F23), Game::None);
}

TEST(GamePanels, ReadsSinTzu)
{
	EXPECT_EQ(Of(Playing()), GOOD);
	EXPECT_EQ(Playing().Read(GAME)[Members], 2);
}

TEST(GamePanels, SinTzuHasOneOrTwoPlayers)
{
	GuestMemory mem = Playing();
	mem.Put<u8>(PieceOf(SECOND_FRAME) + 0xd, 0);
	EXPECT_EQ(Of(mem), With({{13, 0}, {14, 0}, {15, 0}, {16, 0}, {17, 0}, {18, 0}}));
	EXPECT_EQ(mem.Read(GAME)[Members], 1);
	mem = Playing();
	mem.Put<u8>(PieceOf(FIRST_FRAME) + 0xd, 0);
	EXPECT_EQ(Of(mem), With({{7, 0}, {8, 0}, {9, 0}, {10, 0}, {11, 0}, {12, 0}}));
	mem.Put<u8>(PieceOf(SECOND_FRAME) + 0xd, 0);
	ExpectInvalid(mem, GAME, "nobody has gauges");
}

TEST(GamePanels, SinTzusDisplayIsAsideInTheMenu)
{
	GuestMemory mem = Playing();
	for (const u32 top : {FIRST_FRAME, SECOND_FRAME, GOAL})
		mem.Put(PieceOf(top) + 0x14, 1030.0f);
	ExpectInvalid(mem, GAME, "the pause menu is open");
}

TEST(GamePanels, SinTzuHasGoalsAndAClock)
{
	EXPECT_EQ(After(PieceOf(GOAL) + 0xd, u8(0)), With({{0, -1}, {1, -1}, {2, -1}, {6, -1}})) << "no goal";
	EXPECT_EQ(After(PieceOf(CLOCK) + 0xd, u8(0)), With({{6, -1}})) << "no clock";
	EXPECT_EQ(After(PieceOf(0x4b00018d) + 0xd, u8(0)), With({{1, -1}, {2, -1}})) << "no numbers";
	EXPECT_EQ(After(PieceOf(0x4b00018e) + 0xd, u8(0)), With({{1, -1}, {2, -1}}));
	EXPECT_EQ(After(PieceOf(0x4b00018c) + 0xd, u8(0)), With({{0, -1}})) << "no icon";
	EXPECT_EQ(After(PieceOf(OTHER_GOAL) + 0xd, u8(1)), With({{3, 1}, {4, 10}, {5, 14}})) << "two goals";
	EXPECT_EQ(After(PieceOf(0x4b00018d) + 0xe8, -5), With({{1, 0}}));
	EXPECT_EQ(After(PieceOf(0x4b00018d) + 0xe8, 5000), With({{1, 999}}));
	EXPECT_EQ(After(PieceOf(0x4b00018e) + 0xe8, -5), With({{2, 0}}));
	EXPECT_EQ(After(PieceOf(0x4b00018e) + 0xe8, 5000), With({{2, 999}}));
	EXPECT_EQ(After(PieceOf(CLOCK) + 0xe8, -2000), With({{6, 0}}));
	EXPECT_EQ(After(PieceOf(CLOCK) + 0xe8, 7000000), With({{6, 5999}}));
	EXPECT_EQ(After(PieceOf(CLOCK) + 0xe8, 68000), With({{6, 68}}));
}

TEST(GamePanels, SinTzusBarsStayInTheirFrames)
{
	EXPECT_EQ(After(STATUS + 0x838, -3), With({{9, 0}}));
	EXPECT_EQ(After(STATUS + 0x838, 1200), With({{9, 1000}}));
	EXPECT_EQ(After(STATUS + 0x960, -3), With({{10, 0}}));
	EXPECT_EQ(After(STATUS + 0x960, 120), With({{10, 100}}));
	EXPECT_EQ(After(STATUS + 0x4d4, -1), With({{11, 0}}));
	EXPECT_EQ(After(STATUS + 0x4d4, 200), With({{11, 99}}));
}

TEST(GamePanels, SinTzuTellsHeroesAndGadgetsApart)
{
	const auto with = [](u32 piece, u32 slot, u32 value) {
		GuestMemory mem = Playing();
		PutSkin(mem, piece, slot);
		return Of(mem)[value];
	};
	constexpr u32 SIGNS[] = {0x56ff24, 0x56ff28, 0x56ff2c, 0x56ff20}, ICONS[] = {0x56fff0, 0x56fff4, 0x56fff8};
	for (s32 i = 0; i < 4; i++)
		EXPECT_EQ(with(0x4b000031, SIGNS[i], 8), i);
	for (s32 i = 0; i < 7; i++)
		EXPECT_EQ(with(0x4b000059, 0x56fee4 + i * 4, 12), i);
	for (s32 i = 0; i < 3; i++)
		EXPECT_EQ(with(0x4b00018c, ICONS[i], 0), i);
	EXPECT_EQ(with(0x4b000031, 0x56ff1c, 8), -1);
	EXPECT_EQ(with(0x4b000059, 0x56ff00, 12), -1);
	EXPECT_EQ(with(0x4b000059, 0x56ff24, 12), -1) << "a hero is not a gadget";
	EXPECT_EQ(After(PieceOf(0x4b000031) + 0x30, 0u), With({{8, -1}}));
	EXPECT_EQ(After(SKINS + Index(0x4b000031) * 0x80 + 0x10, 0u), With({{8, -1}}));
	EXPECT_EQ(After(SKINS + Index(0x4b000031) * 0x80 + 0x2c, 0u), With({{8, -1}}));
	EXPECT_EQ(After(SKINS + Index(0x4b000031) * 0x80 + 0x48, 0u), With({{8, -1}}));
}

TEST(GamePanels, RejectsWhatIsNotSinTzusDisplay)
{
	const GuestMemory good = Playing();
	ExpectRejected(good, GAME, TREE, 0u, "no tree");
	ExpectRejected(good, GAME, TREE_AT + 0xc, 0u, "an empty tree");
	ExpectRejected(good, GAME, LEVEL, 0u, "no level");
	ExpectRejected(good, GAME, LEVEL_AT + 0x18, 0u, "no display");
	ExpectRejected(good, GAME, LEVEL_AT + 0x1004, 0u, "no status");
	ExpectRejected(good, GAME, STATUS, 0x531b54u, "something else");
	ExpectRejected(good, GAME, STATUS + 4, 0u, "no health");
	ExpectRejected(good, GAME, STATUS + 0xc, 0u, "no power");

	// A tree that leads back to its root, and a piece that has another number than its node.
	GuestMemory mem = good;
	const u32 root = NodeOf(Numbers()[Numbers().size() / 2]);
	for (const u32 number : Numbers())
	{
		mem.Put(NodeOf(number), root);
		mem.Put(NodeOf(number) + 4, root);
	}
	ExpectInvalid(mem, GAME, "a tree without an end");
	mem = good;
	mem.Put(PieceOf(FIRST_FRAME) + 4, 5);
	EXPECT_EQ(mem.Read(GAME)[Members], 1);
}

// ---- What the panel takes off the screen ----

TEST(GamePanels, TakesAllOfSinTzusDisplayAway)
{
	GuestMemory mem = Playing();
	ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), Bit(Item::Health), false));
	const auto mode = [&](u32 number) {
		u32 value;
		std::memcpy(&value, &mem.Bytes()[PieceOf(number) + 0x10], 4);
		return value;
	};
	for (const auto& [top, parts] : DISPLAY)
	{
		EXPECT_EQ(mode(top), 2u) << std::hex << top;
		for (const u32 part : parts)
			EXPECT_EQ(mode(part), std::ranges::find(SIDES, top) == std::end(SIDES) ? 1u : 2u) << std::hex << part;
	}
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), Playing().Bytes());
}

TEST(GamePanels, LeavesSinTzusDisplayWhenItIsNotAsExpected)
{
	const auto touches = [](u32 address, u32 value) {
		GuestMemory mem = Playing();
		mem.Put(address, value);
		return OwnDisplay().Update(GAME, mem.Bytes(), Bit(Item::Health), false);
	};
	const u32 list = LISTS + Index(FIRST_FRAME) * 0x100;
	EXPECT_FALSE(touches(PieceOf(0x4b000003) + 0x10, 3)) << "another mode";
	EXPECT_FALSE(touches(PieceOf(0x4b0004df) + 4, 1)) << "a piece is missing";
	EXPECT_FALSE(touches(PieceOf(FIRST_FRAME) + 0x38, 0)) << "no parts";
	EXPECT_FALSE(touches(list + 0x10, 0)) << "the list stops";
	EXPECT_FALSE(touches(list + 0x28, 0)) << "no part";
	EXPECT_FALSE(touches(list + 0x24, list + 0x20)) << "a list without an end";
}

// ---- The pictures ----

namespace
{
	struct Stored
	{
		const char* name;
		u32 slot;
		int width, height, depth;
	};
	constexpr Stored STORED[] = {{"sign0", 0x56ff24, 64, 64, 8}, {"sign1", 0x56ff28, 64, 64, 8}, {"sign2", 0x56ff2c, 64, 64, 8},
		{"sign3", 0x56ff20, 64, 64, 8}, {"gadget0", 0x56fee4, 32, 32, 4}, {"gadget1", 0x56fee8, 32, 32, 4}, {"gadget2", 0x56feec, 32, 32, 4},
		{"gadget3", 0x56fef0, 32, 32, 4}, {"gadget4", 0x56fef4, 32, 32, 4}, {"gadget5", 0x56fef8, 32, 32, 4}, {"gadget6", 0x56fefc, 32, 32, 4},
		{"goal0", 0x56fff0, 32, 32, 8}, {"goal1", 0x56fff4, 32, 32, 8}, {"goal2", 0x56fff8, 32, 32, 8}, {"wing0", 0x56fed4, 16, 16, 4},
		{"wing1", 0x56fed8, 8, 16, 4}, {"wing2", 0x56fedc, 64, 16, 4}, {"wing3", 0x56fee0, 16, 8, 4}, {"frame0", 0x56fe5c, 16, 64, 4},
		{"frame1", 0x56fe60, 32, 64, 4}, {"frame2", 0x56fe64, 8, 64, 4}, {"frame3", 0x56fe68, 8, 64, 4}, {"frame4", 0x56fe6c, 64, 64, 4},
		{"health", 0x56fe70, 64, 32, 8}, {"power", 0x56fe7c, 64, 32, 8}, {"glow", 0x56fe80, 64, 32, 4}, {"letters", 0x570020, 256, 256, 4},
		{"others", 0x570024, 256, 256, 4}};
	constexpr u32 EACH = 0x9000, PIXELS = 0x800;

	/// Which colour a pixel has. The rows count from the top of what one sees.
	u32 IndexAt(u32 picture, int x, int y, int depth) { return (x * 5 + y * 3 + x * y / 7 + picture) % (depth == 4 ? 16 : 256); }
	u32 ColorAt(u32 picture, u32 index) { return (index % 16 * 8 + picture % 4) << 24 | index << 16 | (255 - index) << 8 | picture; }

	/// As the game has them: upside down, and in the order in which the blocks of the GS are sent.
	GuestMemory WithPictures()
	{
		GuestMemory mem = Playing();
		for (u32 n = 0; n < std::size(STORED); n++)
		{
			const Stored& p = STORED[n];
			const u32 at = PICTURES + n * EACH, row = p.depth == 4 ? std::max(p.width, 32) : p.width, rows = p.depth == 4 ? std::max(p.height, 16) : p.height;
			mem.Put(p.slot, at);
			mem.Put(at + 0x5c, at + 0x100);
			mem.Put(at + 0x100, at + 0x200);
			mem.Put(at + 0x200, at + 0x300);
			const u32 words[] = {at + 0x300, at + PIXELS, at + 0x400, u32(p.width), u32(p.height), u32(p.depth)};
			for (u32 i = 0; i < 6; i++)
				mem.Put(at + 0x300 + i * 4, words[i]);
			for (u32 i = 0; i < 1u << p.depth; i++)
			{
				const u32 place = p.depth == 8 ? (i & ~24) | (i & 8) << 1 | (i & 16) >> 1 : i, c = ColorAt(n, i);
				mem.Put(at + 0x400 + place * 4, (c & 0xff00ff00) | (c >> 16 & 0xff) | (c & 0xff) << 16);
			}
			std::vector<u8> graphics(0x10000);
			for (int y = 0; y < p.height; y++)
			{
				for (int x = 0; x < p.width; x++)
				{
					const u32 place = GamePanels::Position(x, p.height - 1 - y, row, p.depth), index = IndexAt(n, x, y, p.depth);
					if (p.depth == 8)
						graphics[place] = index;
					else
						graphics[place / 2] |= index << place % 2 * 4;
				}
			}
			// Pixels of 32 bits carry four of 8, and pixels of 16 bits carry four of 4.
			const u32 depth = p.depth * 4, step = depth / 8, width = row / 2;
			for (u32 i = 0; i < row * rows * p.depth / 8 / step; i++)
				std::memcpy(&mem.Bytes()[at + PIXELS + i * step], &graphics[GamePanels::Position(i % width, i / width, width, depth) * step], step);
		}
		return mem;
	}

	bool Loads(const GuestMemory& mem, Collector& out)
	{
		std::vector<Snapshot> shots = TexturesInMemory(GAME, AllParts(GAME));
		CaptureMain(shots, mem.Bytes());
		PublishTextures(shots, out.Sink());
		return !out.pictures.empty();
	}

	/// The colour as the page has it. Traces of colour are left out.
	u32 AsShown(u32 color) { return color >> 24 < 4 ? 0 : std::min((color >> 24) * 2, 255u) << 24 | (color & 0xffffff); }
} // namespace

TEST(GamePanelArt, HasSinTzusPictures)
{
	Collector out;
	ASSERT_TRUE(Loads(WithPictures(), out));
	ASSERT_EQ(out.pictures.size(), std::size(STORED) - 1);
	for (u32 n = 0; n < std::size(STORED) - 2; n++)
	{
		const Picture& p = out.pictures[n];
		const Stored& from = STORED[n];
		ASSERT_EQ(p.name, from.name);
		ASSERT_EQ(p.width, from.width);
		ASSERT_EQ(p.height, from.height);
		for (int i = 0; i < p.width * p.height; i++)
			ASSERT_EQ(p.pixels[i], AsShown(ColorAt(n, IndexAt(n, i % p.width, i / p.width, from.depth)))) << p.name << ", " << i;
	}

	const Picture& digits = out.pictures.back();
	ASSERT_EQ(digits.name, "digits");
	ASSERT_EQ(digits.width, 12 * 38);
	ASSERT_EQ(digits.height, 34);
	constexpr struct
	{
		u32 sheet;
		int left, top, width, height;
	} PLACES[] = {{26, 74, 136, 35, 34}, {26, 74, 101, 20, 34}, {26, 73, 221, 33, 34}, {26, 107, 101, 32, 34}, {26, 110, 136, 37, 34},
		{26, 148, 136, 34, 34}, {26, 183, 136, 34, 34}, {26, 218, 136, 32, 34}, {26, 118, 4, 34, 34}, {26, 116, 46, 33, 34}, {26, 183, 5, 14, 25},
		{27, 200, 72, 20, 34}};
	for (int i = 0; i < 12 * 38 * 34; i++)
	{
		const auto& c = PLACES[i / 38 % 12];
		const int x = i % 38, y = i / (12 * 38) - (34 - c.height) / 2;
		const bool in = x < c.width && y >= 0 && y < c.height;
		ASSERT_EQ(digits.pixels[i], in ? AsShown(ColorAt(c.sheet, IndexAt(c.sheet, c.left + x, c.top + y, 4))) : 0) << i;
	}
}

TEST(GamePanelArt, WaitsForAllOfSinTzusPictures)
{
	const GuestMemory good = WithPictures();
	for (const u32 n : {0u, 13u, 25u, 26u, 27u})
	{
		const u32 at = PICTURES + n * EACH;
		const std::pair<u32, u32> changes[] = {{STORED[n].slot, 0}, {at + 0x5c, 0}, {at + 0x100, 0}, {at + 0x200, 0}, {at + 0x300, at},
			{at + 0x304, 0}, {at + 0x304, GamePanelTest::MEMORY_SIZE - 0x100}, {at + 0x308, 0}, {at + 0x30c, 24}, {at + 0x310, 24}, {at + 0x314, 16}};
		for (const auto& [address, value] : changes)
		{
			GuestMemory mem = good;
			mem.Put(address, value);
			Collector out;
			EXPECT_FALSE(Loads(mem, out)) << n << ", " << std::hex << address;
		}
	}
	for (const u32 limit : {1u, 5u, 26u})
	{
		Collector out;
		out.limit = limit;
		Loads(good, out);
		EXPECT_EQ(out.pictures.size(), limit);
	}
}

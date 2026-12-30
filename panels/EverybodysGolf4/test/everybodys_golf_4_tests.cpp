// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Everybody's Golf 4: the reader, what comes off its screen, and its pictures.

#include "panels/EverybodysGolf4/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <cmath>
#include <cstring>
#include <functional>
#include <string>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::EverybodysGolf4;
	constexpr u32 SHOW = 0x1a00000, PART = 0x1a10000, VIEW = 0x1a20000, ROUND = 0x1a21000, EVERYONE = 0x1a22000, LIST = 0x1a23000;
	constexpr u32 GOLFER = 0x1a30000, STATE = 0x1a40000, CLUBS = 0x1a50000, BAG = 0x1a51000, PICTURES = 0x1b00000, DATA = 0x1c00000;
	constexpr u32 NOTHING = 0x1279c0, CARDS = 0x45b860, CARD_SIZE = 888;

	struct Method
	{
		Item item;
		u32 table, draws;
	};
	/// The parts in the order in which these tests have them. The players are the last ones.
	constexpr Method METHODS[] = {{Item::Goal, 0x1838a0, 0x552ec0}, {Item::Altitude, 0x183b70, 0x54ae60}, {Item::Compass, 0x1837b0, 0x557530},
		{Item::Weapon, 0x183800, 0x556730}, {Item::Speed, 0x183b20, 0x54c140}, {Item::Score, 0x183850, 0x553900}};
	enum
	{
		HOLE_PART,
		HEIGHT_PART,
		WIND_PART,
		CLUB_PART,
		FLIGHT_PART,
		FIRST_PLAYER,
		SECOND_PLAYER,
		PARTS,
	};

	u32 PartAt(u32 i) { return PART + i * 0x1000; }

	void Show(GuestMemory& mem, u32 part, bool shown) { mem.Put<u8>(PartAt(part) + 0x41, shown); }

	/// Gives a part a texture of its own, sent in transfers of these sizes. Its data starts at DATA + i * 0x30000.
	void PutPicture(GuestMemory& mem, u32 place, u32 i, int width, int height, std::initializer_list<u32> transfers)
	{
		const u32 at = PICTURES + i * 0x1000;
		mem.Put(place, at);
		mem.Put(at + 0xc, at + 0x100);
		mem.Put(at + 0x108, at + 0x200);
		mem.Put(at + 0x230, width);
		mem.Put(at + 0x234, height);
		mem.Put(at + 0x20c, at + 0x300);
		mem.Put(at + 0x308, 0x30000000 | (at + 0x400));
		u32 data = DATA + i * 0x30000, list = at + 0x400;
		for (const u32 size : transfers)
		{
			mem.Put(list + 0x70, 0x30000000 | size / 16);
			mem.Put(list + 0x74, data);
			data += size;
			list += 0x80;
		}
	}

	/// A match against the computer on the first tee. It is the first player's turn, for his third stroke.
	GuestMemory OnTheTee()
	{
		GuestMemory mem;
		mem.Put(0x60d1f8, SHOW);
		mem.Put(SHOW + 0x20, PartAt(0));
		for (u32 i = 0; i < PARTS; i++)
		{
			mem.Put(PartAt(i) + 0x28, i + 1 < PARTS ? PartAt(i + 1) : 0);
			mem.Put(PartAt(i) + 0x30, METHODS[std::min<u32>(i, FIRST_PLAYER)].table);
			Show(mem, i, i != FLIGHT_PART);
		}
		for (const Method& method : METHODS)
			mem.Put(method.table + 0x18, method.draws);
		mem.Put(0x60dca0, VIEW);
		mem.Put(0x60acd0, ROUND);
		mem.Put(ROUND + 0x40, EVERYONE);
		mem.Put(ROUND + 0x44, GOLFER);
		mem.Put<u8>(ROUND + 0x1cd, 1);
		mem.Put<u32>(EVERYONE + 4, 2);
		mem.Put(EVERYONE + 8, LIST);
		for (u32 i = 0; i < 2; i++)
		{
			mem.Put(LIST + i * 4, GOLFER + i * 0x2000);
			mem.Put(GOLFER + i * 0x2000 + 0x1150, i);
			mem.Put(GOLFER + i * 0x2000 + 0x129c, STATE + i * 0x1000);
			mem.Put(PartAt(FIRST_PLAYER + i) + 0x80, i);
		}
		mem.Put(0x60db60, CLUBS);
		mem.Put(CLUBS + 0x48, BAG);
		mem.Put<u8>(0x463051, 4);
		mem.Put<u8>(0x46305f, 1);
		mem.Put<u32>(0x4630a8 + 56, 1); // the computer
		mem.Put<u32>(0x4824b0, 2);
		mem.Put<u32>(0x4824b4, 7);
		mem.Put(0x4823e8, 368.59f);
		mem.Put<s32>(0x45c710 + 2 * 152 + 7 * 8, 13);
		mem.Put<s32>(0x45c714 + 2 * 152 + 7 * 8, 4);
		mem.Put<s32>(0x60aab8, 2);
		mem.Put(0x60aab4, 298.0f);
		mem.Put(0x4497c0 + 0x28, 1.0f);
		mem.Put<u32>(0x60d210, 0x79343187);
		mem.Put(0x60a988, 398.92f);
		mem.Put(0x60a98c, 364.78f);
		mem.Put(0x60aa4c, 212.42f);
		mem.Put<u32>(0x60a7b4, 1);
		mem.Put<s16>(CARDS + 4 + 40, 3);
		mem.Put<s16>(CARDS + CARD_SIZE + 4 + 40, 1);
		mem.Put<s32>(CARDS + 0x364, -60);
		mem.Put<s32>(CARDS + CARD_SIZE + 0x364, 20);
		PutPicture(mem, PartAt(HOLE_PART) + 0x50, 0, 512, 512, {0x20000, 0x40});
		return mem;
	}

	u32 WordAt(const std::vector<u8>& memory, u32 address)
	{
		u32 value;
		std::memcpy(&value, &memory[address], sizeof(value));
		return value;
	}

	s32 Value(const GuestMemory& mem, u32 value) { return mem.Read(GAME)[Points + value]; }
	s32 Player(const GuestMemory& mem, u32 i, u32 value) { return Value(mem, EVERYBODYS_GOLF_PLAYERS_FIRST + i * EVERYBODYS_GOLF_PLAYER_VALUES + value); }

	GuestMemory With(const std::function<void(GuestMemory&)>& change)
	{
		GuestMemory mem = OnTheTee();
		change(mem);
		return mem;
	}

	void TakePutter(GuestMemory& mem, float metres)
	{
		mem.Put<u8>(BAG + 0x41, 13);
		mem.Put(0x60a98c, metres);
		mem.Put(0x60aa4c, 9.6f);
	}

	constexpr s32 ALL_PARTS = EVERYBODYS_GOLF_HAS_HOLE | EVERYBODYS_GOLF_HAS_HEIGHT | EVERYBODYS_GOLF_HAS_WIND |
								EVERYBODYS_GOLF_HAS_CLUB | EVERYBODYS_GOLF_HAS_LEFT | EVERYBODYS_GOLF_HAS_PLAYERS;
} // namespace

TEST(GamePanels, EverybodysGolf4ShowsTheHoleAndThePlayers)
{
	const Frame f = OnTheTee().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	const s32 expected[] = {ALL_PARTS, 7, 4, 0, 404, 2, 2980, 0x79343187, 0, 0, 232, 398, EVERYBODYS_GOLF_YARDS, 0,
		EVERYBODYS_GOLF_IS_SHOWN | EVERYBODYS_GOLF_IS_NOW | EVERYBODYS_GOLF_IS_MATCH | EVERYBODYS_GOLF_HAS_POINTS, 0, 3, -60, 0,
		EVERYBODYS_GOLF_IS_SHOWN | EVERYBODYS_GOLF_IS_MATCH, 0, 2, 20, 0};
	static_assert(std::size(expected) == EVERYBODYS_GOLF_PLAYERS_FIRST + EVERYBODYS_GOLF_PLAYERS * EVERYBODYS_GOLF_PLAYER_VALUES);
	for (size_t i = 0; i < std::size(expected); i++)
		EXPECT_EQ(f[Points + i], expected[i]) << i;
	EXPECT_GT(f[Scene], 0);
}

TEST(GamePanels, EverybodysGolf4HasOnlyWhatTheGameShows)
{
	const std::pair<u32, s32> SHOWN[] = {{HOLE_PART, EVERYBODYS_GOLF_HAS_HOLE}, {HEIGHT_PART, EVERYBODYS_GOLF_HAS_HEIGHT}, {WIND_PART, EVERYBODYS_GOLF_HAS_WIND},
		{CLUB_PART, EVERYBODYS_GOLF_HAS_CLUB | EVERYBODYS_GOLF_HAS_LEFT}};
	for (const auto& [part, bits] : SHOWN)
		EXPECT_EQ(Value(With([&](GuestMemory& mem) { Show(mem, part, false); }), EVERYBODYS_GOLF_PARTS), ALL_PARTS & ~bits) << part;
	const GuestMemory alone = With([](GuestMemory& mem) { Show(mem, SECOND_PLAYER, false); });
	EXPECT_NE(Player(alone, 0, EVERYBODYS_GOLF_LOOK), 0);
	EXPECT_EQ(Player(alone, 1, EVERYBODYS_GOLF_LOOK), 0);
	const GuestMemory nobody = With([](GuestMemory& mem) { mem.Put<u8>(0x60aa43, 1); });
	EXPECT_EQ(Value(nobody, EVERYBODYS_GOLF_PARTS), ALL_PARTS & ~EVERYBODYS_GOLF_HAS_PLAYERS);
	EXPECT_EQ(Player(nobody, 0, EVERYBODYS_GOLF_LOOK), 0);

	const GuestMemory flight = With([](GuestMemory& mem) {
		Show(mem, FLIGHT_PART, true);
		mem.Put(PartAt(FLIGHT_PART) + 0x50, 102.13f);
	});
	EXPECT_EQ(Value(flight, EVERYBODYS_GOLF_PARTS), ALL_PARTS | EVERYBODYS_GOLF_HAS_FLIGHT);
	EXPECT_EQ(Value(flight, EVERYBODYS_GOLF_FLIGHT), 11168);
	EXPECT_EQ(Value(With([](GuestMemory& mem) { mem.Put<u8>(PartAt(WIND_PART) + 0x50, 1); }), EVERYBODYS_GOLF_PARTS), ALL_PARTS | EVERYBODYS_GOLF_WIND_IS_SECRET);

	// Nothing is left of the display, or all of it is off.
	const std::function<void(GuestMemory&)> OFF[] = {
		[](GuestMemory& mem) { for (u32 i = 0; i < PARTS; i++) Show(mem, i, false); },
		[](GuestMemory& mem) { mem.Put<u8>(0x60aaca, 1); },
		[](GuestMemory& mem) { mem.Put<u32>(VIEW + 0x90, 2); mem.Put<u8>(VIEW + 0xf6, 1); },
		[](GuestMemory& mem) { mem.Put<u8>(0x463051, 7); },
		[](GuestMemory& mem) { mem.Put<u32>(0x60d1f8, 0); },
		[](GuestMemory& mem) { mem.Put<u32>(0x60acd0, 0); },
		[](GuestMemory& mem) { mem.Put<u32>(CLUBS + 0x48, 0); },
		[](GuestMemory& mem) { mem.Put<u8>(BAG + 0x41, 14); },
		[](GuestMemory& mem) { mem.Put<u32>(0x4824b0, 32); },
		[](GuestMemory& mem) { mem.Put<u32>(0x4824b4, 0); },
		[](GuestMemory& mem) { mem.Put<u32>(0x4824b4, 19); },
	};
	for (size_t i = 0; i < std::size(OFF); i++)
		EXPECT_EQ(With(OFF[i]).Read(GAME)[Valid], 0) << i;
	EXPECT_EQ(With([](GuestMemory& mem) { mem.Put<u32>(VIEW + 0x90, 2); }).Read(GAME)[Valid], 1);
	EXPECT_EQ(With([](GuestMemory& mem) { mem.Put<u8>(VIEW + 0xf6, 1); }).Read(GAME)[Valid], 1);
}

TEST(GamePanels, EverybodysGolf4RoundsAsTheGameDoes)
{
	const auto left = [](const GuestMemory& mem) { return std::pair(Value(mem, EVERYBODYS_GOLF_LEFT), Value(mem, EVERYBODYS_GOLF_LEFT_UNIT)); };
	EXPECT_EQ(left(With([](GuestMemory& mem) { mem.Put(0x60a988, 54.87f); })), std::pair(54, s32(EVERYBODYS_GOLF_YARDS)));
	EXPECT_EQ(left(With([](GuestMemory& mem) { mem.Put(0x60a988, 54.86f); })), std::pair(548, s32(EVERYBODYS_GOLF_YARD_TENTHS)));
	EXPECT_EQ(left(With([](GuestMemory& mem) { TakePutter(mem, 12.9f); })), std::pair(12, s32(EVERYBODYS_GOLF_METRES)));
	EXPECT_EQ(left(With([](GuestMemory& mem) { TakePutter(mem, 5.57f); })), std::pair(55, s32(EVERYBODYS_GOLF_METRE_TENTHS)));
	EXPECT_EQ(left(With([](GuestMemory& mem) { TakePutter(mem, 0.296f); })), std::pair(29, s32(EVERYBODYS_GOLF_CENTIMETRES)));
	EXPECT_EQ(left(With([](GuestMemory& mem) { mem.Put(0x60a988, NAN); })), std::pair(0, s32(EVERYBODYS_GOLF_YARDS)));

	const GuestMemory putt = With([](GuestMemory& mem) {
		TakePutter(mem, 5);
		Show(mem, FLIGHT_PART, true);
		mem.Put(PartAt(FLIGHT_PART) + 0x50, 4.075f);
	});
	EXPECT_EQ(Value(putt, EVERYBODYS_GOLF_RANGE), 10);
	EXPECT_EQ(Value(putt, EVERYBODYS_GOLF_FLIGHT), 407);
	EXPECT_EQ(Value(putt, EVERYBODYS_GOLF_CLUB), s32(EVERYBODYS_GOLF_PUTTER));

	// What is left is not always on the screen.
	const auto has_left = [](u8 hidden, u8 always, u8 moment) {
		return (Value(With([&](GuestMemory& mem) {
			mem.Put<u8>(SHOW + 0x69, hidden);
			mem.Put<u8>(0x46305f, always);
			mem.Put<u8>(0x60aa58, moment);
		}), EVERYBODYS_GOLF_PARTS) & EVERYBODYS_GOLF_HAS_LEFT) != 0;
	};
	EXPECT_FALSE(has_left(1, 1, 1));
	EXPECT_TRUE(has_left(0, 1, 0));
	EXPECT_FALSE(has_left(0, 0, 0));
	EXPECT_TRUE(has_left(0, 0, 1));
	EXPECT_TRUE(has_left(0, 0, 2));
	EXPECT_FALSE(has_left(0, 0, 3));
}

TEST(GamePanels, EverybodysGolf4TurnsTheWindWithTheCamera)
{
	const struct
	{
		float wind, x, z;
		s32 angle;
	} WAYS[] = {{298, 0, 1, 2980}, {298, 1, 0, 2080}, {298, 0, -1, 1180}, {298, -1, 0, 280}, {0, 1, 1, 3150}, {359.96f, 0, 1, 0}, {NAN, 0, 1, 0}};
	for (const auto& [wind, x, z, angle] : WAYS)
	{
		EXPECT_EQ(Value(With([&](GuestMemory& mem) {
			mem.Put(0x60aab4, wind);
			mem.Put(0x4497c0 + 0x20, x);
			mem.Put(0x4497c0 + 0x28, z);
		}), EVERYBODYS_GOLF_WIND_ANGLE), angle) << wind << " " << x << " " << z;
	}
}

TEST(GamePanels, EverybodysGolf4CountsTheStrokesAsTheGameDoes)
{
	const auto second = [](const std::function<void(GuestMemory&)>& change) { return Player(With(change), 1, EVERYBODYS_GOLF_STROKES); };
	EXPECT_EQ(second([](GuestMemory&) {}), 2) << "his next one";
	EXPECT_EQ(second([](GuestMemory& mem) { mem.Put<u8>(STATE + 0x1000 + 0x1d0, 1); }), 1);
	EXPECT_EQ(second([](GuestMemory& mem) { mem.Put<u8>(GOLFER + 0x2000 + 0x7f8, 1); }), 1);
	EXPECT_EQ(second([](GuestMemory& mem) { mem.Put<u8>(CARDS + CARD_SIZE + 0x35c, 1); }), 1);
	EXPECT_EQ(second([](GuestMemory& mem) { mem.Put<u32>(EVERYONE + 4, 1); }), 1);
	EXPECT_EQ(second([](GuestMemory& mem) { mem.Put<s16>(CARDS + CARD_SIZE + 4 + 40, 0); }), 0) << "none before his first turn";
	const GuestMemory turn = With([](GuestMemory& mem) { mem.Put(ROUND + 0x44, GOLFER + 0x2000); });
	EXPECT_EQ(Player(turn, 0, EVERYBODYS_GOLF_STROKES), 4);
	EXPECT_EQ(Player(turn, 1, EVERYBODYS_GOLF_STROKES), 1);
	EXPECT_EQ(Player(turn, 1, EVERYBODYS_GOLF_LOOK), EVERYBODYS_GOLF_IS_SHOWN | EVERYBODYS_GOLF_IS_NOW | EVERYBODYS_GOLF_IS_MATCH);
	const GuestMemory later = With([](GuestMemory& mem) {
		mem.Put<u32>(0x60a7b4, 3);
		mem.Put<s16>(CARDS + 4 + 3 * 40, 5);
	});
	EXPECT_EQ(Player(later, 0, EVERYBODYS_GOLF_STROKES), 5);
}

TEST(GamePanels, EverybodysGolf4KnowsHowTheRoundStands)
{
	const GuestMemory match = With([](GuestMemory& mem) {
		mem.Put<s32>(0x45c650, -1);
		mem.Put<s32>(0x45c650 + 76, 1);
		mem.Put<u8>(CARDS + 0x35c, 1);
	});
	EXPECT_EQ(Player(match, 0, EVERYBODYS_GOLF_SCORE), -1);
	EXPECT_EQ(Player(match, 1, EVERYBODYS_GOLF_SCORE), 1);
	EXPECT_EQ(Player(match, 0, EVERYBODYS_GOLF_LOOK),
		EVERYBODYS_GOLF_IS_SHOWN | EVERYBODYS_GOLF_IS_NOW | EVERYBODYS_GOLF_IS_IN | EVERYBODYS_GOLF_IS_MATCH) << "without his points";
	EXPECT_EQ(Player(With([](GuestMemory& mem) { mem.Put<u8>(0x463051, 1); }), 0, EVERYBODYS_GOLF_LOOK) & EVERYBODYS_GOLF_IS_MATCH, s32(EVERYBODYS_GOLF_IS_MATCH));

	const auto tournament = [](u32 hole) {
		return With([&](GuestMemory& mem) {
			mem.Put<u8>(0x463051, 2);
			mem.Put<s16>(CARDS + 4, 9);
			mem.Put<s16>(CARDS + 6, 12);
			mem.Put<u32>(0x60a7b4, hole);
			mem.Put<s32>(PartAt(FIRST_PLAYER) + 0xc0, 21);
		});
	};
	EXPECT_EQ(Player(tournament(1), 0, EVERYBODYS_GOLF_SCORE), -3);
	EXPECT_EQ(Player(tournament(1), 0, EVERYBODYS_GOLF_RANK), 0);
	EXPECT_EQ(Player(tournament(2), 0, EVERYBODYS_GOLF_RANK), 21);
	EXPECT_EQ(Player(tournament(2), 0, EVERYBODYS_GOLF_LOOK) & EVERYBODYS_GOLF_IS_MATCH, 0);

	// The computer's points are only there in some matches.
	const auto points = [](const std::function<void(GuestMemory&)>& change) {
		return (Player(With(change), 1, EVERYBODYS_GOLF_LOOK) & EVERYBODYS_GOLF_HAS_POINTS) != 0;
	};
	EXPECT_FALSE(points([](GuestMemory&) {}));
	EXPECT_TRUE(points([](GuestMemory& mem) { mem.Put<u8>(0x463060, 1); }));
	EXPECT_TRUE(points([](GuestMemory& mem) { mem.Put<u32>(0x4630a8 + 56, 9); }));
	EXPECT_TRUE(points([](GuestMemory& mem) { mem.Put<u32>(0x4630a8 + 56, 2); }));
	const GuestMemory before = With([](GuestMemory& mem) { mem.Put<u8>(ROUND + 0x1cd, 0); });
	EXPECT_EQ(Player(before, 0, EVERYBODYS_GOLF_LOOK) & EVERYBODYS_GOLF_HAS_POINTS, 0);
	EXPECT_EQ(Value(before, EVERYBODYS_GOLF_HANDICAP), 13);
}

TEST(GamePanels, EverybodysGolf4IgnoresPlayersThatCannotBe)
{
	const GuestMemory number = With([](GuestMemory& mem) { mem.Put<u32>(PartAt(FIRST_PLAYER) + 0x80, 8); });
	EXPECT_EQ(Player(number, 0, EVERYBODYS_GOLF_LOOK), 0);
	const GuestMemory hole = With([](GuestMemory& mem) { mem.Put<u32>(0x60a7b4, 19); });
	EXPECT_EQ(Player(hole, 0, EVERYBODYS_GOLF_LOOK), 0);
	const GuestMemory many = With([](GuestMemory& mem) { mem.Put(PartAt(FLIGHT_PART) + 0x30, METHODS[5].table); });
	EXPECT_EQ(many.Read(GAME)[Valid], 1);
	const GuestMemory ring = With([](GuestMemory& mem) { mem.Put(PartAt(SECOND_PLAYER) + 0x28, PartAt(0)); });
	EXPECT_EQ(ring.Read(GAME)[Valid], 1) << "a list without an end";
}

TEST(GamePanels, EverybodysGolf4TakesEachPartOffByItsMethod)
{
	const GuestMemory good = OnTheTee();
	ExpectTheReaderDoesNotNotice(GAME, good.Bytes());
	for (const u32 items : {Bit(Item::Goal), Bit(Item::Altitude), Bit(Item::Compass), Bit(Item::Weapon), Bit(Item::Speed), Bit(Item::Score), ~0u})
	{
		std::vector<u8> memory = good.Bytes();
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, memory, items, false));
		for (const Method& method : METHODS)
			EXPECT_EQ(WordAt(memory, method.table + 0x18), items & Bit(method.item) ? NOTHING : method.draws) << std::hex << method.table;
		// It comes back by itself, and after the state is loaded.
		std::vector<u8> loaded = memory;
		display.Update(GAME, memory, 0, false);
		OwnDisplay later = AfterLoading();
		later.Update(GAME, loaded, 0, false);
		EXPECT_EQ(memory, good.Bytes()) << items;
		EXPECT_EQ(loaded, good.Bytes()) << items;
	}
	// Another program, or one that was changed.
	std::vector<u8> other = good.Bytes();
	other[METHODS[2].table + 0x18]++;
	const std::vector<u8> before = other;
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, other, ~0u, false));
	EXPECT_EQ(other, before);
}

TEST(GamePanels, EverybodysGolf4FindsItsPictures)
{
	GuestMemory mem = OnTheTee();
	PutPicture(mem, PartAt(FIRST_PLAYER) + 0x54, 1, 128, 64, {0x2000, 0x400});
	PutPicture(mem, PartAt(FIRST_PLAYER) + 0x50, 2, 64, 64, {0x1000, 0x400});
	PutPicture(mem, PartAt(SECOND_PLAYER) + 0x50, 3, 64, 64, {0x1000, 0x400});
	PutPicture(mem, PartAt(CLUB_PART) + 0x50, 4, 192, 64, {0x2000, 0x1000, 0x400});
	const struct
	{
		const char* name;
		u32 picture, pixels, size, palette;
	} EXPECTED[] = {{"font", 0, 0, 0x20000, 0x20000}, {"ring", 1, 0, 0x2000, 0x2000}, {"face 0", 2, 0, 0x1000, 0x1000}, {"face 1", 3, 0, 0x1000, 0x1000},
		{"clubs", 4, 0, 0x2000, 0x3000}, {"putter", 4, 0x2000, 0x1000, 0x3000}};
	// Every place in the data has a number of its own.
	for (u32 at = DATA; at < DATA + 5 * 0x30000; at += 4)
		mem.Put(at, at);
	const auto capture = [](const GuestMemory& from) {
		GuestMemory copy = from;
		std::vector<Snapshot> shots = TexturesInMemory(GAME, ~0u);
		CaptureMain(shots, copy.Bytes());
		return shots;
	};
	const auto first = [](const std::vector<u8>& bytes) {
		u32 value;
		std::memcpy(&value, bytes.data(), sizeof(value));
		return value;
	};
	const std::vector<Snapshot> shots = capture(mem);
	ASSERT_EQ(shots.size(), std::size(EXPECTED));
	for (size_t i = 0; i < shots.size(); i++)
	{
		const auto& [name, picture, pixels, size, palette] = EXPECTED[i];
		EXPECT_STREQ(shots[i].texture.name, name);
		ASSERT_TRUE(shots[i].captured) << name;
		EXPECT_EQ(first(shots[i].pixels), DATA + picture * 0x30000 + pixels) << name;
		EXPECT_EQ(shots[i].pixels.size(), size) << name;
		EXPECT_EQ(first(shots[i].palette), DATA + picture * 0x30000 + palette) << name;
		EXPECT_EQ(shots[i].palette.size(), i ? 0x400u : 0x40u) << name;
	}
	// A texture that the game has given up, or one of another size.
	for (u32 i = 0; i < 5; i++)
	{
		for (const u32 change : {0xcu, 0x108u, 0x20cu, 0x230u, 0x234u, 0x308u, 0x470u, 0x474u})
		{
			GuestMemory other = mem;
			other.Put<u32>(PICTURES + i * 0x1000 + change, 0);
			const std::vector<Snapshot> now = capture(other);
			for (size_t j = 0; j < now.size(); j++)
			{
				if (EXPECTED[j].picture != i)
					EXPECT_TRUE(now[j].captured) << i << " " << std::hex << change << " " << EXPECTED[j].name;
				else if (EXPECTED[j].pixels == 0 || change < 0x400)
					EXPECT_FALSE(now[j].captured) << i << " " << std::hex << change << " " << EXPECTED[j].name;
			}
		}
	}
	// Something else is where the list has its palette.
	for (size_t j = 0; j < std::size(EXPECTED); j++)
	{
		GuestMemory other = mem;
		other.Put<u32>(PICTURES + EXPECTED[j].picture * 0x1000 + (EXPECTED[j].picture == 4 ? 0x570 : 0x4f0), 0);
		EXPECT_FALSE(capture(other)[j].captured) << EXPECTED[j].name;
	}
	for (const Snapshot& shot : capture(GuestMemory()))
		EXPECT_FALSE(shot.captured) << shot.texture.name;
}

TEST(GamePanels, EverybodysGolf4LoadsItsPicturesAgainForOtherPlayers)
{
	GuestMemory mem = OnTheTee();
	PutPicture(mem, PartAt(FIRST_PLAYER) + 0x50, 2, 64, 64, {0x1000, 0x400});
	PutPicture(mem, PartAt(SECOND_PLAYER) + 0x50, 3, 64, 64, {0x1000, 0x400});
	PutPicture(mem, PartAt(CLUB_PART) + 0x50, 4, 192, 64, {0x2000, 0x1000, 0x400});
	const auto scene_after = [](const GuestMemory& memory, s32 last) { return Sample(GAME, memory.Bytes(), false, last)[Scene]; };
	const s32 scene = scene_after(mem, 0);
	EXPECT_GT(scene, 0);
	EXPECT_EQ(scene_after(mem, scene), scene);
	EXPECT_EQ(scene_after(mem, -1), scene) << "it does not go by another game's";
	const auto changed = [&](const std::function<void(GuestMemory&)>& change) {
		GuestMemory other = mem;
		change(other);
		return scene_after(other, scene);
	};
	// The other one's clubs, or somebody else's face.
	EXPECT_NE(changed([](GuestMemory& m) { PutPicture(m, PartAt(CLUB_PART) + 0x50, 5, 192, 64, {0x2000, 0x1000, 0x400}); }), scene);
	for (const u32 player : {FIRST_PLAYER, SECOND_PLAYER})
		EXPECT_NE(changed([&](GuestMemory& m) { PutPicture(m, PartAt(player) + 0x50, 6, 64, 64, {0x1000, 0x400}); }), scene) << player;
	// Another opponent's picture comes to the same place.
	for (const u32 palette : {DATA + 2 * 0x30000 + 0x1000, DATA + 3 * 0x30000 + 0x1000, DATA + 4 * 0x30000 + 0x3000})
		EXPECT_NE(changed([&](GuestMemory& m) { for (u32 at = palette; at < palette + 0x400; at += 4) m.Put(at, 0x80402010); }), scene) << std::hex << palette;
}

TEST(GamePanels, EverybodysGolf4KeepsItsPicturesWhenPartsGo)
{
	GuestMemory mem = OnTheTee();
	PutPicture(mem, PartAt(FIRST_PLAYER) + 0x50, 2, 64, 64, {0x1000, 0x400});
	PutPicture(mem, PartAt(SECOND_PLAYER) + 0x50, 3, 64, 64, {0x1000, 0x400});
	PutPicture(mem, PartAt(CLUB_PART) + 0x50, 4, 192, 64, {0x2000, 0x1000, 0x400});
	const s32 scene = mem.Read(GAME)[Scene];
	const auto changed = [&](const std::function<void(GuestMemory&)>& change) {
		GuestMemory other = mem;
		change(other);
		const Frame f = Sample(GAME, other.Bytes(), false, scene);
		EXPECT_EQ(f[Valid], 1);
		return f[Scene];
	};
	// The game hides a part, or all of the players.
	for (const u32 part : {CLUB_PART, FIRST_PLAYER, SECOND_PLAYER})
		EXPECT_EQ(changed([&](GuestMemory& m) { Show(m, part, false); }), scene) << part;
	EXPECT_EQ(changed([](GuestMemory& m) { m.Put<u8>(0x60aa43, 1); }), scene);
	// It drops the pictures of one after a hole, or what they are sent with.
	for (const u32 i : {2, 3, 4})
	{
		for (const u32 at : {0xcu, 0x108u, 0x20cu, 0x308u, 0x474u})
			EXPECT_EQ(changed([&](GuestMemory& m) { m.Put<u32>(PICTURES + i * 0x1000 + at, 0); }), scene) << i << " " << std::hex << at;
	}
	EXPECT_EQ(changed([](GuestMemory& m) { for (const u32 part : {CLUB_PART, FIRST_PLAYER, SECOND_PLAYER}) m.Put<u32>(PartAt(part) + 0x50, 0); }), scene);
}

TEST(GamePanels, EverybodysGolf4DrawsMoreThanTwoPlayersItself)
{
	constexpr u32 THIRD = 0x1a18000;
	const auto with_third = [](bool shown) {
		return With([&](GuestMemory& mem) {
			mem.Put(PartAt(SECOND_PLAYER) + 0x28, THIRD);
			mem.Put(THIRD + 0x30, 0x183850);
			mem.Put<u32>(THIRD + 0x80, 2);
			mem.Put<u8>(THIRD + 0x41, shown);
		});
	};
	constexpr u32 PLAYERS_DRAW = 0x183850 + 0x18, HOLE_DRAWS = 0x1838a0 + 0x18, ITEMS = ~Bit(Item::Other);
	std::vector<u8> memory = with_third(false).Bytes();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, memory, ITEMS, false));
	EXPECT_EQ(WordAt(memory, PLAYERS_DRAW), NOTHING);
	// The third one comes onto the screen: the page has no place for him.
	memory[THIRD + 0x41] = 1;
	EXPECT_TRUE(display.Update(GAME, memory, ITEMS, false));
	EXPECT_EQ(WordAt(memory, PLAYERS_DRAW), METHODS[5].draws);
	EXPECT_EQ(WordAt(memory, HOLE_DRAWS), NOTHING) << "the rest stays off";
	EXPECT_FALSE(display.Update(GAME, memory, ITEMS, false));
	EXPECT_TRUE(display.Update(GAME, memory, 0, false));
	EXPECT_EQ(memory, with_third(true).Bytes());
}

namespace
{
	constexpr Game FORE = Game::HotShotsGolfFore;
	constexpr u32 FORE_NOTHING = 0x12b540, HEIGHT_Y = 0x6b1384, FLIGHT_Y = 0x6b13cc;
	constexpr Method FORE_METHODS[] = {{Item::Goal, 0x1f6420, 0x613230}, {Item::Altitude, 0x1f6790, 0x607d00}, {Item::Compass, 0x1f6330, 0x618c40},
		{Item::Weapon, 0x1f6380, 0x617ea0}, {Item::Speed, 0x1f6740, 0x608fd0}, {Item::Score, 0x1f63d0, 0x613c80}};

	GuestMemory ForeTee()
	{
		GuestMemory mem;
		mem.Put(0x6d0208, SHOW);
		mem.Put(SHOW + 0x20, PartAt(0));
		constexpr u32 starts[] = {0x27bdff40, 0x27bdfdb0, 0x27bdff70, 0x27bdff20, 0x27bdff20, 0x27bdfae0};
		for (u32 i = 0; i < std::size(FORE_METHODS); i++)
		{
			const Method& method = FORE_METHODS[i];
			mem.Put(PartAt(i) + 0x28, i == FIRST_PLAYER ? 0 : PartAt(i + 1));
			mem.Put(PartAt(i) + 0x30, method.table);
			Show(mem, i, i != FLIGHT_PART);
			mem.Put(method.table + 0x18, method.draws);
			mem.Put(method.draws, starts[i]);
		}
		mem.Put(FORE_NOTHING, 0x03e00008);
		mem.Put(0x608c68, 0xc4201384);
		mem.Put(0x608c80, 0x0c0a8494);
		mem.Put(0x6091a0, 0xe6090050);
		mem.Put(0x6095f8, 0xc42013cc);
		mem.Put(0x6095fc, 0x0c0a8494);
		mem.Put(0x609678, 0xc42013cc);
		mem.Put(0x60967c, 0x0c0a8494);
		mem.Put(0x6d0da0, VIEW);
		mem.Put(0x6cdcd0, ROUND);
		mem.Put(ROUND + 0x44, GOLFER);
		mem.Put(GOLFER + 0x1150, 7); // not this disc's player number
		mem.Put<u8>(ROUND + 0x1cd, 1);
		mem.Put(0x6d0c48, CLUBS);
		mem.Put(CLUBS + 0x48, BAG);
		mem.Put<u8>(0x51bc91, 2);
		mem.Put<u8>(0x51bc9f, 1);
		mem.Put(0x53b120, 1);
		mem.Put(0x53b124, 2);
		mem.Put(0x53b058, 170.42284f);
		mem.Put(0x513394 + 152 + 16, 3);
		mem.Put(0x6cdab8, 3);
		mem.Put(0x6cdab4, 349.6353f);
		mem.Put(0x500320, -0.06355f);
		mem.Put(0x500328, -0.996598f);
		mem.Put<u8>(PartAt(WIND_PART) + 0x50, 1);
		mem.Put(0x6d0220, 0x382e333e);
		mem.Put<u8>(0x6d0224, 'y');
		mem.Put(0x6cd988, 177.04786f);
		mem.Put(0x6cda4c, 165.9087f);
		mem.Put<u8>(BAG + 0x41, 4);
		mem.Put(0x6cd7b4, 2);
		mem.Put<s16>(0x5124e4, 6);
		mem.Put<s16>(0x5124e6, 4);
		mem.Put<s16>(0x5124e4 + 80, 1);
		mem.Put(PartAt(FIRST_PLAYER) + 0xc0, 30);
		PutPicture(mem, PartAt(HOLE_PART) + 0x50, 0, 512, 512, {0x20000, 0x40});
		return mem;
	}
} // namespace

TEST(GamePanels, ForeUsesItsOwnDiscAndTee)
{
	EXPECT_EQ(Identify("SCUS-97401", 0xD7F42600), FORE);
	EXPECT_EQ(Identify("SCKA-20057", 0xE12A4CFA), GAME);
	EXPECT_EQ(Identify("SCUS-97401", 0xE12A4CFA), Game::None);
	EXPECT_EQ(Identify("SCUS-97401", 0xD7F42601), Game::None);
	const GuestMemory mem = ForeTee();
	ExpectInvalid(mem, GAME, "US data on Korean disc");
	ExpectInvalid(OnTheTee(), FORE, "Korean data on US disc");
	const Frame f = mem.Read(FORE);
	ASSERT_EQ(f[Valid], 1);
	const s32 expected[] = {ALL_PARTS | EVERYBODYS_GOLF_WIND_IS_SECRET, 2, 3, 0, 187, 3, 1660, 0x382e333e, 'y', 4, 181, 177,
		EVERYBODYS_GOLF_YARDS, 0, EVERYBODYS_GOLF_IS_SHOWN | EVERYBODYS_GOLF_IS_NOW | EVERYBODYS_GOLF_HAS_POINTS, 2, 1, 0, 30};
	for (size_t i = 0; i < std::size(expected); i++)
		EXPECT_EQ(f[Points + i], expected[i]) << i;
	auto shots = TexturesInMemory(FORE, ~0u);
	CaptureMain(shots, mem.Bytes());
	ASSERT_FALSE(shots.empty());
	EXPECT_TRUE(shots.front().captured);
	ExpectRejected<u8>(mem, FORE, 0x6cdaca, 1, "score card");
	ExpectRejected<u32>(mem, FORE, 0x6d0c48, 0, "no clubs");
}

TEST(GamePanels, ForePuttsInFeet)
{
	GuestMemory mem = ForeTee();
	mem.Put<u8>(BAG + 0x41, 13);
	mem.Put(0x6cda4c, 12.192f);
	mem.Put(0x6cd98c, 2.35612f);
	Show(mem, FLIGHT_PART, true);
	mem.Put(PartAt(FLIGHT_PART) + 0x50, 0.2087f);
	const Frame f = mem.Read(FORE);
	EXPECT_EQ(f[Points + EVERYBODYS_GOLF_RANGE], 40);
	EXPECT_EQ(f[Points + EVERYBODYS_GOLF_LEFT], 77);
	EXPECT_EQ(f[Points + EVERYBODYS_GOLF_LEFT_UNIT], EVERYBODYS_GOLF_FOOT_TENTHS);
	EXPECT_EQ(f[Points + EVERYBODYS_GOLF_FLIGHT], 68);
	mem.Put(0x6cd98c, 378.25125f);
	EXPECT_EQ(mem.Read(FORE)[Points + EVERYBODYS_GOLF_LEFT], 1240);
	EXPECT_EQ(mem.Read(FORE)[Points + EVERYBODYS_GOLF_LEFT_UNIT], EVERYBODYS_GOLF_FEET);
}

TEST(GamePanels, ForePreservesTheAimMarkersAndRestoresEveryWord)
{
	const std::vector<u8> before = ForeTee().Bytes();
	std::vector<u8> memory = before;
	OwnDisplay display;
	ASSERT_TRUE(display.Update(FORE, memory, ~Bit(Item::Other), false));
	auto expected = before;
	for (const Method& method : FORE_METHODS)
	{
		if (method.item != Item::Altitude && method.item != Item::Speed)
			std::memcpy(&expected[method.table + 0x18], &FORE_NOTHING, 4);
	}
	const float above = -512.0f;
	std::memcpy(&expected[HEIGHT_Y], &above, 4);
	std::memcpy(&expected[FLIGHT_Y], &above, 4);
	EXPECT_EQ(memory, expected);
	display.OnStateLoaded();
	display.PutBack(FORE, memory);
	EXPECT_EQ(memory, before);
	for (const u32 at : {FORE_NOTHING, FORE_NOTHING + 4, HEIGHT_Y, FLIGHT_Y, 0x608c68u, 0x608c80u, 0x1f67a8u, 0x1f6348u,
			 0x617ea0u, 0x1f6758u, 0x6091a0u, 0x6095f8u, 0x6095fcu, 0x609678u, 0x60967cu})
	{
		memory = before;
		memory[at] ^= 1;
		EXPECT_FALSE(display.Update(FORE, memory, ~Bit(Item::Other), false)) << std::hex << at;
	}
}

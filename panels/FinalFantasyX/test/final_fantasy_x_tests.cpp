// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Final Fantasy X's panel, for each of the programs that it knows.

#include "panels/FinalFantasyX/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <iterator>
#include <numbers>
#include <string>
#include <utility>

using namespace GamePanelTest;

namespace
{
	/// Where a program has things, and where they are in a fighter's record.
	struct Edition
	{
		Game game;
		u32 saved, fight, coming, windows, set_up, offered, choosing, front, waiting, turns, rows, row_size;
		u32 fighters, event, guide, texts, faces, palettes, faces_sum;
		u32 map_on, map_waits, map_comes, party_place, turns_place;
		u32 fighter_size, most_health, most_magic, overdrive, sign, health, magic, states, state_turns, more_states, barred, at_front, kept_out;
	};
	constexpr Edition US = {Game::FinalFantasyX, 0x3162e0, 0x314130, 0x314132, 0x672c2c, 0x3217b0, 0x3217f0, 0x3220b4, 0x6763a8, 0x3160eb, 0x674000,
		0x674080, 20, 0x646360, 0x5721d0, 0x310710, 0x64ec40, 0x64f2d4, 0x64f2d8, 0xf63f749f, 0x310760, 0x310778, 0x310780, 0x321124, 0x321184,
		0xc40, 0x240, 0x244, 0x268, 0x26e, 0x27c, 0x280, 0x2b2, 0x2b4, 0x2c2, 0x33c, 0xa80, 0xa85};
	constexpr Edition EARLIER_US = {Game::FinalFantasyXEarlier, 0x31af90, 0x318e00, 0x318e02, 0x66d730, 0x325bd0, 0x325c10, 0x3264d4, 0x670c28, 0x31adbb,
		0x66e880, 0x66e900, 20, 0x64fbe0, 0x57bb50, 0x3153e0, 0x659100, 0x3255a4, 0x3255a8, 0xf63f749f, 0x315430, 0x315448, 0x315450, 0x3254ac,
		0x32550c, 0xbf0, 0x218, 0x21c, 0x240, 0x246, 0x254, 0x258, 0x28a, 0x28c, 0x29a, 0x314, 0xa34, 0xa39};
	constexpr Edition INTERNATIONAL = {Game::FinalFantasyXInternational, 0x319150, 0x316f80, 0x316f82, 0x68e9dc, 0x324620, 0x324660, 0x324f24, 0x6921d8,
		0x318f43, 0x68fdb0, 0x68fe30, 24, 0x662070, 0x58df58, 0x313350, 0x66aa04, 0x66b094, 0x66b098, 0x94ec0a2f, 0x3133a0, 0x3133b8, 0x3133c0,
		0x323f94, 0x323ff4, 0xc50, 0x254, 0x258, 0x27c, 0x282, 0x290, 0x294, 0x2c6, 0x2c8, 0x2d6, 0x350, 0xa88, 0xa8d};

	constexpr u32 EVENT = 0x01000000, FIGURES = 0x01001000, KINDS = 0x01008000, DATA = 0x01009000, TEXTS = 0x0100a000;
	constexpr u32 GUIDE = 0x01010000, MAP = 0x01010100, VIEW = 0x01010200, VIEWS = 0x01010400, MODEL = 0x01011000, SHAPE = 0x01012000;
	constexpr u32 FIGHTERS = 0x01100000;
	constexpr u32 PEOPLE = 2, AREAS = 1, THINGS = 2, FIRST_AREA = FIGURES + PEOPLE * 2904, FIRST_THING = FIRST_AREA + 1368;

	constexpr u32 TIDUS = 0, YUNA = 1, AURON = 2, KIMAHRI = 3, WAKKA = 4, LULU = 5, RIKKU = 6, GUEST = 7, IFRIT = 9;

	constexpr u32 Slot(u32 index) { return Points + index * FANTASY_MEMBER_SIZE; }

	/// In the game's lettering.
	void PutText(GuestMemory& mem, u32 at, std::string_view text)
	{
		for (const char c : text)
			mem.Bytes()[at++] = c >= '0' && c <= '9' ? c : c < '0' ? c + 0x1a : c <= '?' ? c + 0x10 : c + 0xf;
		mem.Bytes()[at] = 0;
	}

	std::string TextOf(const Frame& f, u32 at, u32 size)
	{
		std::string text(size * 4, '\0');
		std::memcpy(text.data(), &f[at], text.size());
		return text.c_str();
	}

	std::string NameOf(const Frame& f, u32 index) { return TextOf(f, Slot(index), FANTASY_NAME_SIZE); }

	std::vector<std::string> Names(const Frame& f)
	{
		std::vector<std::string> names;
		for (s32 i = 0; i < f[Members]; i++)
			names.push_back(NameOf(f, i));
		return names;
	}

	constexpr const char* NAMES[] = {"Tidus", "Yuna", "Auron", "Kimahri", "Wakka", "Lulu", "Rikku", "Seymour", "Valefor", "Ifrit"};

	void PutOrder(GuestMemory& mem, u32 at, std::vector<u32> order, u32 size)
	{
		for (u32 i = 0; i < size; i++)
			mem.Put<u8>(at + i, i < order.size() ? order[i] : 255);
	}

	void PutFigure(GuestMemory& mem, u32 at, u32 kind, float x, float z, float heading)
	{
		mem.Put(at, KINDS + kind * 4);
		mem.Put<u8>(KINDS + kind * 4, kind);
		mem.Put<u32>(at + 52, 1 << 27);
		const u32 place = at + (kind == 5 || kind == 6 ? 644 : 1368);
		mem.Put(place, x);
		mem.Put(place + 4, 77.0f);
		mem.Put(place + 8, z);
		mem.Put(place + 52, heading);
	}

	u32 Turn(const Frame& f, u32 index) { return static_cast<u32>(f[Points + FANTASY_REST + index / 2]) >> (index % 2 * 16) & 0xffff; }
	constexpr u32 Enemy(FantasyBadge badge, u32 number, u32 name) { return FANTASY_ENEMY | static_cast<u32>(badge) << 8 | number << 4 | name; }

	constexpr u32 ALL = Bit(Item::Map) | Bit(Item::Party) | Bit(Item::Turns);

	std::vector<s32> Marks(const Frame& f)
	{
		return std::vector<s32>(f.begin() + Points + FANTASY_MARKS, f.begin() + Points + FANTASY_MARKS + f[Nearby]);
	}

	s32 Mark(u32 colour, FantasyMark mark, s32 x, s32 y)
	{
		return static_cast<s32>(colour << 28 | static_cast<u32>(mark) << 26 | (x / FANTASY_MARK_UNIT & 0x1fff) << 13 | (y / FANTASY_MARK_UNIT & 0x1fff));
	}

	class FinalFantasyX : public testing::TestWithParam<const Edition*>
	{
	protected:
		const Edition& p = *GetParam();
		const Game game = p.game;
		const u32 saved = p.saved, party = saved + 0x3d58, story = saved + 0xbec, language = saved + 0x3d0e;
		const bool international = &p == &INTERNATIONAL;

		u32 Character(u32 number) const { return saved + 0x55cc + number * 0x94; }
		u32 Fighter(u32 number) const { return FIGHTERS + number * p.fighter_size; }
		u32 Row(u32 number) const { return p.rows + number * p.row_size; }

		void PutCharacters(GuestMemory& mem)
		{
			for (u32 i = 0; i < std::size(NAMES); i++)
			{
				const u32 at = Character(i);
				PutText(mem, saved + 0x634c + i * 20, NAMES[i]);
				mem.Put<s32>(at + 0x1c, 500 + i);
				mem.Put<s32>(at + 0x20, 50 + i);
				mem.Put<s32>(at + 0x24, 1000 + i);
				mem.Put<s32>(at + 0x28, 100 + i);
				mem.Put<u32>(at + 0x2c, 0x11);
				mem.Put<u8>(at + 0x39, i * 10);
				mem.Put<u8>(at + 0x3a, 100);
				mem.Put<u8>(at + 0x3b, i);
			}
		}

		/// Two squares beside each other, of which the second one fades out to the right, and a triangle nobody sees.
		void PutFloor(GuestMemory& mem)
		{
			mem.Put(p.guide, GUIDE);
			mem.Put(GUIDE, VIEWS);
			mem.Put(GUIDE + 4, MAP);
			mem.Put(VIEWS + 8, VIEW);
			mem.Put(VIEW + 252, 5.0f);
			mem.Put(MAP, MODEL);
			mem.Put(MODEL + 20, SHAPE);
			mem.Put(MODEL + 192, 0.5f);
			mem.Put<u32>(SHAPE + 4, 0x40);
			mem.Put<u32>(SHAPE + 8, 0x200);
			mem.Put<u16>(SHAPE + 16, 5);
			mem.Put<u16>(SHAPE + 18, 6);
			mem.Put<u8>(SHAPE + 0x40, 1);
			mem.Put<u16>(SHAPE + 0x42, 5);
			constexpr s16 points[][3] = {{0, 9, 0}, {100, 9, 0}, {200, 9, 0}, {0, 9, 100}, {100, 9, 100}, {200, 9, 100}};
			constexpr u16 triangles[][3] = {{0, 1, 3}, {1, 3, 4}, {1, 2, 4}, {2, 5, 4}, {2, 5, 0}};
			for (u32 i = 0; i < std::size(points); i++)
			{
				for (u32 k = 0; k < 3; k++)
					mem.Put(SHAPE + 0x200 + i * 6 + k * 2, points[i][k]);
			}
			for (u32 i = 0; i < std::size(triangles); i++)
			{
				for (u32 k = 0; k < 3; k++)
				{
					const u16 point = triangles[i][k];
					mem.Put<u32>(SHAPE + 0x50 + i * 20 + k * 4, point % 3 == 2 || i == 4 ? 0x80000000 : 0x80808080);
					mem.Put<u16>(SHAPE + 0x50 + i * 20 + 12 + k * 2, point);
				}
			}
		}

		/// What the game itself has in the words that take its display off the screen.
		void PutDisplay(GuestMemory& mem)
		{
			mem.Put<u32>(p.map_waits, 2);
			mem.Put<u32>(p.map_comes, 6);
			mem.Put<u16>(p.party_place, 206);
			mem.Put<u16>(p.party_place + 2, 346);
			mem.Put<u16>(p.turns_place, 7);
			mem.Put<u16>(p.turns_place + 2, 438);
		}

		/// Tidus walks with four others. Beside him the map has the way, a door, an area and something without a mark.
		GuestMemory Walking()
		{
			GuestMemory mem;
			PutCharacters(mem);
			PutDisplay(mem);
			mem.Put<s32>(saved + 0x3d48, 12980);
			mem.Put<u16>(saved + 14, 3);
			mem.Put<u16>(language, 1);
			PutOrder(mem, party, {AURON, TIDUS, 255, LULU, YUNA, 255, WAKKA}, 20);

			mem.Put(p.texts, TEXTS);
			mem.Put(TEXTS + 0x2c, TEXTS + 0x100);
			mem.Put<u16>(TEXTS + 0x100, 4 * 4);
			mem.Put<u16>(TEXTS + 0x100 + 3 * 4, 0x40);
			PutText(mem, TEXTS + 0x140, "Djose - Pilgrimage Road");

			mem.Put(p.event, EVENT);
			mem.Put<u32>(EVENT, 0x20000003);
			mem.Put<u16>(EVENT + 10, 1);
			mem.Put<u16>(EVENT + 12, PEOPLE + AREAS + THINGS);
			mem.Put<u16>(EVENT + 20, THINGS);
			mem.Put<u16>(EVENT + 22, AREAS);
			mem.Put(EVENT + 28, FIGURES);
			mem.Put(EVENT + 72, DATA);
			mem.Put<u32>(EVENT + 500, 3);
			mem.Put<u32>(p.map_on, 0x10d);
			PutFigure(mem, FIGURES, 1, 1, 2, 0);
			PutFigure(mem, FIGURES + 2904, 1, 30, -20, std::numbers::pi_v<float> / 2);
			PutFigure(mem, FIRST_AREA, 6, -40, 60, 0);
			PutFigure(mem, FIRST_THING, 5, 10, 20, 0);
			mem.Put(FIRST_THING + 644 + 48, 30.0f);
			mem.Put(FIRST_THING + 644 + 56, 60.0f);
			PutFigure(mem, FIRST_THING + 1464, 1, 400, 0, 0);

			mem.Put<u32>(DATA + 44, 0x100);
			mem.Put<u32>(DATA + 0x100 + 24, 0x200);
			mem.Put<u32>(DATA + 0x200, 5);
			constexpr std::pair<u32, u16> marks[] = {{0, 0}, {0x20003, 2}, {0x102, 3}, {0x3201, 4}, {0x800, 1}};
			for (u32 i = 0; i < std::size(marks); i++)
			{
				mem.Put(DATA + 0x204 + i * 8, marks[i].first);
				mem.Put(DATA + 0x208 + i * 8, marks[i].second);
			}
			PutFloor(mem);
			return mem;
		}

		/// Auron, Tidus and Lulu against two of one kind and a boss.
		GuestMemory Fighting()
		{
			GuestMemory mem = Walking();
			mem.Put<u32>(GUIDE + 4, 0);
			mem.Put<u8>(p.fight, 1);
			mem.Put<u32>(p.windows, 1);
			mem.Put(p.fighters, FIGHTERS);
			mem.Put<u32>(p.set_up, 1);
			mem.Put(p.offered, FIGHTERS);
			mem.Put<u16>(p.choosing, TIDUS);
			constexpr u16 front[] = {AURON, TIDUS, LULU};
			for (u32 i = 0; i < 3; i++)
				mem.Put(p.front + i * 2, front[i]);
			PutOrder(mem, p.waiting, {WAKKA, 255, YUNA}, 17);
			for (u32 i = 0; i < std::size(NAMES); i++)
			{
				const u32 at = Fighter(i);
				mem.Put<s32>(at + p.most_health, 2000 + i);
				mem.Put<s32>(at + p.most_magic, 200 + i);
				mem.Put<s32>(at + p.health, 1500 + i);
				mem.Put<s32>(at + p.magic, 150 + i);
				mem.Put<u8>(at + p.overdrive, 10);
				mem.Put<u8>(at + p.overdrive + 1, i < 8 ? 100 : 20);
			}
			for (const u32 there : {TIDUS, YUNA, AURON, KIMAHRI, WAKKA, LULU})
				mem.Put<u8>(Fighter(there) + 0x10, 1);
			for (const u32 fights : front)
				mem.Put<u8>(Fighter(fights) + p.at_front, 1);

			constexpr std::pair<u8, u8> marks[] = {{20, 0}, {20, 1}, {21, 0}};
			constexpr const char* names[] = {"Garm", "Garm", "Sinspawn Ammes"};
			for (u32 i = 0; i < 3; i++)
			{
				PutText(mem, Fighter(20 + i) + 0x200, names[i]);
				mem.Put(Fighter(20 + i) + p.sign, marks[i].first);
				mem.Put(Fighter(20 + i) + p.sign + 1, marks[i].second);
			}
			// The rows are not in the order of the turns.
			constexpr u8 turns[] = {TIDUS, 20, LULU, 21, 22, AURON, TIDUS, 20};
			for (u32 i = 0; i < 16; i++)
			{
				const u32 row = Row(31 - i * 2);
				mem.Put(p.turns + i * 4, row);
				mem.Put<u8>(row + 1, turns[i % 8]);
			}
			return mem;
		}

		Collector Pictures(const GuestMemory& mem)
		{
			std::vector<Snapshot> shots = TexturesInMemory(game, AllParts(game));
			CaptureMain(shots, GuestMemory(mem).Bytes());
			Collector out;
			PublishTextures(shots, out.Sink());
			return out;
		}

		/// The corners of the floor's outline: to the right, up, whether a new line starts, and whether there is no edge to the next.
		std::vector<std::array<float, 4>> Outline(const GuestMemory& mem)
		{
			std::vector<std::array<float, 4>> corners;
			const Collector out = Pictures(mem);
			for (const Picture& picture : out.pictures)
			{
				if (picture.name != "floor")
					continue;
				EXPECT_EQ(picture.width, 8);
				for (size_t i = 0; i < picture.pixels.size(); i += 2)
				{
					if (i % 8 == 0)
						corners.emplace_back();
					corners.back()[i % 8 / 2] = std::bit_cast<float>(picture.pixels[i] << 16 | (picture.pixels[i + 1] & 0xffff));
				}
			}
			return corners;
		}

		/// The game's words with these items off its screen.
		GuestMemory Without(GuestMemory mem, u32 items)
		{
			if (items & Bit(Item::Map))
			{
				mem.Put<u32>(p.map_waits, 0x7fffffff);
				mem.Put<u32>(p.map_comes, 0xc0000000);
			}
			if (items & Bit(Item::Party))
				mem.Put<u16>(p.party_place + 2, 900);
			if (items & Bit(Item::Turns))
				mem.Put<u16>(p.turns_place + 2, 900);
			return mem;
		}
	};

	INSTANTIATE_TEST_SUITE_P(Discs, FinalFantasyX, testing::Values(&US, &EARLIER_US, &INTERNATIONAL),
		[](const auto& info) { return info.param == &US ? "US" : info.param == &EARLIER_US ? "EarlierUS" : "International"; });
} // namespace

TEST_P(FinalFantasyX, ReadsThePartyOnItsWay)
{
	const Frame f = Walking().Read(game);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Money], 12980);
	EXPECT_EQ(f[InFight], 0);
	EXPECT_EQ(f[Selected], -1);
	EXPECT_EQ(Names(f), (std::vector<std::string>{"Auron", "Tidus", "Lulu", "Yuna", "Wakka"})) << "in the order of the menu";
	EXPECT_EQ(f[Slot(0) + FANTASY_HEALTH], 502 | 20 << 17 | 2 << 24);
	EXPECT_EQ(f[Slot(0) + FANTASY_HEALTH_CAP], 1002);
	EXPECT_EQ(f[Slot(0) + FANTASY_MAGIC], 52 << 16 | 102);
	EXPECT_EQ(static_cast<u32>(f[Slot(0) + FANTASY_STATES]), (AURON + 1) << FANTASY_STATE_COUNT);
	EXPECT_EQ(TextOf(f, Points + FANTASY_REST, FANTASY_PLACE_SIZE), "Djose - Pilgrimage Road");
}

TEST_P(FinalFantasyX, ShowsNobodyBeforeTheyJoin)
{
	// A new game starts out with some in the order whom he has not met.
	GuestMemory mem = Walking();
	mem.Put<u32>(Character(YUNA) + 0x2c, 0x10);
	mem.Put<u32>(Character(WAKKA) + 0x2c, 0x10);
	EXPECT_EQ(Names(mem.Read(game)), (std::vector<std::string>{"Auron", "Tidus", "Lulu"}));

	// The menu leaves the guest out.
	PutOrder(mem, party, {TIDUS, GUEST, 40}, 20);
	EXPECT_EQ(Names(mem.Read(game)), (std::vector<std::string>{"Tidus"}));
	PutOrder(mem, party, {}, 20);
	ExpectInvalid(mem, game, "nobody");

	PutOrder(mem, party, {TIDUS, AURON, KIMAHRI, LULU, RIKKU, YUNA, WAKKA, TIDUS}, 20);
	mem.Put<u32>(Character(YUNA) + 0x2c, 0x11);
	mem.Put<u32>(Character(WAKKA) + 0x2c, 0x11);
	EXPECT_EQ(mem.Read(game)[Members], static_cast<s32>(FANTASY_PARTY)) << "there is no room for more";
}

TEST_P(FinalFantasyX, HasTheNamesThatThePlayerGave)
{
	GuestMemory mem = Walking();
	PutText(mem, saved + 0x634c, "Z-9:Q.?z");
	EXPECT_EQ(NameOf(mem.Read(game), 1), "Z-9:Q.?z");
	PutText(mem, saved + 0x634c, "abcdefghijkl");
	EXPECT_EQ(NameOf(mem.Read(game), 1), "abcdefgh") << "as much as there is room for";
	mem.Put<u16>(saved + 0x634c, 0x05d0);
	EXPECT_EQ(NameOf(mem.Read(game), 1), "??cdefgh") << "what is no letter";
}

TEST_P(FinalFantasyX, KnowsLettersWithAccentsOnlyInTranslations)
{
	// The page takes a name as Latin-1. Codes from 0xa3 to 0xcf are the letters from the A with a grave accent to the u with two dots.
	GuestMemory mem = Walking();
	mem.Put<u32>(saved + 0x634c, 0x00a7a3a2);
	EXPECT_EQ(NameOf(mem.Read(game), 1), international ? "?\xc0\xc7" : "???");
	mem.Put<u32>(saved + 0x634c, 0x00b0afd0);
	EXPECT_EQ(NameOf(mem.Read(game), 1), international ? "?\xcf\xd1" : "???");
	mem.Put<u32>(saved + 0x634c, 0x00bfbacf);
	EXPECT_EQ(NameOf(mem.Read(game), 1), international ? "\xfc\xe0\xe8" : "???");
}

TEST_P(FinalFantasyX, LeavesOutTheNamesOfEnemiesInJapanese)
{
	GuestMemory mem = Fighting();
	mem.Put<u16>(language, 0xfffe);
	Frame f = mem.Read(game);
	EXPECT_EQ(Names(f), (std::vector<std::string>{"Auron", "Tidus", "Lulu", "Wakka", "Yuna", "Kimahri"})) << "they are in Latin letters";
	EXPECT_EQ(TextOf(f, Points + FANTASY_FOES, FANTASY_FOE_SIZE), international ? "" : "Garm");
	const u32 boss = Enemy(FantasyBadge::Boss, 0, international ? 0 : 1);
	EXPECT_EQ(Turn(f, 1), Enemy(FantasyBadge::Letter, 0, 0));
	EXPECT_EQ(Turn(f, 3), Enemy(FantasyBadge::Letter, 1, 0));
	EXPECT_EQ(Turn(f, 4), boss) << "still with its mark";
	EXPECT_EQ(f[Points + FANTASY_FOES + 2 * FANTASY_FOE_SIZE], 0);

	// The game can say of an enemy that its name is in Latin letters all the same.
	if (!international)
		return;
	mem.Put<u8>(Fighter(22) + 0xa95, 1);
	f = mem.Read(game);
	EXPECT_EQ(TextOf(f, Points + FANTASY_FOES + FANTASY_FOE_SIZE, FANTASY_FOE_SIZE), "Sinspawn Ammes");
	EXPECT_EQ(Turn(f, 4), Enemy(FantasyBadge::Boss, 0, 1));

	mem = Walking();
	mem.Put<u16>(language, 0);
	EXPECT_EQ(TextOf(mem.Read(game), Points + FANTASY_REST, FANTASY_PLACE_SIZE), "Djose - Pilgrimage Road") << "it is there in English too";
}

TEST_P(FinalFantasyX, IsNotReadAsAnotherProgram)
{
	for (const Edition* other : {&US, &EARLIER_US, &INTERNATIONAL})
	{
		if (other == &p)
			continue;
		for (const GuestMemory& shown : {Walking(), Fighting()})
		{
			ExpectInvalid(shown, other->game, "what this one has is elsewhere there");
			GuestMemory mem = shown;
			EXPECT_FALSE(OwnDisplay().Update(other->game, mem.Bytes(), ALL, false));
			EXPECT_EQ(mem.Bytes(), shown.Bytes());
		}
	}
}

TEST_P(FinalFantasyX, MasksRikkuUntilThePartyKnowsHer)
{
	GuestMemory mem = Walking();
	PutOrder(mem, party, {RIKKU}, 20);
	mem.Put<u16>(story, 1075);
	EXPECT_EQ(static_cast<u32>(mem.Read(game)[Slot(0) + FANTASY_STATES]) >> FANTASY_STATE_COUNT, FANTASY_MASKED);
	mem.Put<u16>(story, 1076);
	EXPECT_EQ(static_cast<u32>(mem.Read(game)[Slot(0) + FANTASY_STATES]) >> FANTASY_STATE_COUNT, FANTASY_RIKKU);
}

TEST_P(FinalFantasyX, IsThereOnlyWhileThePlayerWalksOrFights)
{
	const GuestMemory mem = Walking();
	ExpectInvalid(GuestMemory(), game, "nothing loaded");
	ExpectRejected<u32>(mem, game, EVENT, 0x20000001, "a film");
	ExpectRejected<u32>(mem, game, EVENT, 0x20000002, "loading");
	ExpectRejected<u32>(mem, game, EVENT + 500, 2, "the first moments of a place");
	ExpectRejected<u32>(mem, game, p.event, 0x01ffffff, "no place");
	ExpectRejected<u8>(mem, game, p.coming, 1, "a fight is about to start");
	ExpectRejected<u32>(mem, game, p.windows, 2, "a menu");
	ExpectRejected<s32>(mem, game, saved + 0x3d48, -1, "money");
	ExpectRejected<s32>(mem, game, saved + 0x3d48, 1000000000, "money");

	const GuestMemory fight = Fighting();
	ASSERT_EQ(fight.Read(game)[Valid], 1);
	for (const u8 phase : {4, 9, 11})
		ExpectRejected<u8>(fight, game, p.fight, phase, "the picture breaks");
	for (const u8 phase : {2, 12, 22, 26})
	{
		GuestMemory other = fight;
		other.Put<u8>(p.fight, phase);
		EXPECT_EQ(other.Read(game)[Valid], 1) << static_cast<int>(phase);
	}
	ExpectRejected<u32>(fight, game, p.windows, 2, "what the fight has brought");
	ExpectRejected<u32>(fight, game, p.windows, 0, "its windows are not there yet");
	ExpectRejected<u32>(fight, game, p.fighters, 0, "no fighters");
	ExpectRejected<u32>(fight, game, p.fighters, 0x01ff0000, "fighters beyond the end of memory");
	ExpectRejected<u32>(fight, game, p.set_up, 0, "the last fight's windows");
}

TEST_P(FinalFantasyX, RefusesACharacterThatCannotBe)
{
	const auto expect_refused = [&](const GuestMemory& mem, u32 health, u32 magic, u32 most_health, u32 most_magic, u32 overdrive) {
		ExpectRejected<s32>(mem, game, health, -1, "health");
		ExpectRejected<s32>(mem, game, health, 3000, "more health than there can be");
		GuestMemory empty = mem;
		empty.Put<s32>(health, 0);
		ExpectRejected<s32>(empty, game, most_health, 0, "no health at all");
		ExpectRejected<s32>(mem, game, most_health, 100000, "too much health");
		ExpectRejected<s32>(mem, game, magic, -1, "magic");
		ExpectRejected<s32>(mem, game, magic, 1000, "more magic than there can be");
		ExpectRejected<s32>(mem, game, most_magic, -1, "no room for magic");
		ExpectRejected<s32>(mem, game, most_magic, 10000, "too much magic");
		ExpectRejected<u8>(mem, game, overdrive, 101, "a gauge that is more than full");
	};
	const u32 saved = Character(TIDUS), fights = Fighter(TIDUS), waits = Fighter(YUNA);
	expect_refused(Walking(), saved + 0x1c, saved + 0x20, saved + 0x24, saved + 0x28, saved + 0x39);
	expect_refused(Fighting(), fights + p.health, fights + p.magic, fights + p.most_health, fights + p.most_magic, fights + p.overdrive);
	expect_refused(Fighting(), waits + p.health, waits + p.magic, waits + p.most_health, waits + p.most_magic, waits + p.overdrive);

	// Down, and with the most that the game can have.
	GuestMemory mem = Fighting();
	mem.Put<s32>(fights + p.health, 0);
	mem.Put<s32>(Fighter(LULU) + p.most_health, 99999);
	mem.Put<s32>(Fighter(LULU) + p.health, 99999);
	mem.Put<s32>(Fighter(LULU) + p.most_magic, 9999);
	mem.Put<s32>(Fighter(LULU) + p.magic, 9999);
	const Frame f = mem.Read(game);
	EXPECT_EQ(f[Slot(1) + FANTASY_HEALTH] & 0x1ffff, 0);
	EXPECT_EQ(f[Slot(2) + FANTASY_HEALTH] & 0x1ffff, 99999);
	EXPECT_EQ(f[Slot(2) + FANTASY_HEALTH_CAP] & 0x1ffff, 99999);
	EXPECT_EQ(f[Slot(2) + FANTASY_MAGIC], 9999 << 16 | 9999);
}

TEST_P(FinalFantasyX, ReadsAFight)
{
	GuestMemory mem = Fighting();
	// Poison, a broken armor, two turns of silence and five of haste. The highest bits of the first list mean nothing here.
	mem.Put<u16>(Fighter(TIDUS) + p.states, 1 << 3 | 1 << 6 | 1 << 14);
	mem.Put<u8>(Fighter(TIDUS) + p.state_turns + 1, 2);
	mem.Put<u8>(Fighter(TIDUS) + p.state_turns + 11, 5);
	mem.Put<u16>(Fighter(TIDUS) + p.more_states, 0x8204);
	const Frame f = mem.Read(game);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[InFight], 1);
	EXPECT_EQ(f[Selected], 1);
	EXPECT_EQ(Names(f), (std::vector<std::string>{"Auron", "Tidus", "Lulu", "Wakka", "Yuna", "Kimahri"}));
	for (u32 i = 0; i < 6; i++)
		EXPECT_EQ((static_cast<u32>(f[Slot(i) + FANTASY_HEALTH]) & FANTASY_FRONT) != 0, i < 3) << i;
	EXPECT_EQ(f[Slot(1) + FANTASY_HEALTH] & 0x7fffffff, 1500 | 10 << 17);
	EXPECT_EQ(f[Slot(1) + FANTASY_HEALTH_CAP], 2000 | 0x204 << 17);
	EXPECT_EQ(f[Slot(1) + FANTASY_MAGIC], 150 << 16 | 200);
	const auto bit = [](FantasyEffect effect) { return 1u << static_cast<u32>(effect); };
	EXPECT_EQ(static_cast<u32>(f[Slot(1) + FANTASY_STATES]), bit(FantasyEffect::Poison) | bit(FantasyEffect::ArmorBreak) |
																bit(FantasyEffect::Silence) | bit(FantasyEffect::Haste) |
																(TIDUS + 1) << FANTASY_STATE_COUNT);
	mem.Put<u16>(p.choosing, 255);
	EXPECT_EQ(mem.Read(game)[Selected], -1) << "nobody has a command to choose";
}

TEST_P(FinalFantasyX, OffersOnlyTheOnesTheGameOffers)
{
	const auto names = [&](u32 address, auto value) {
		GuestMemory mem = Fighting();
		mem.Put(address, value);
		return Names(mem.Read(game));
	};
	using List = std::vector<std::string>;
	EXPECT_EQ(names(Fighter(YUNA) + 0x10, u8(0)), (List{"Auron", "Tidus", "Lulu", "Wakka", "Kimahri"})) << "not in this fight";
	EXPECT_EQ(names(Fighter(WAKKA) + p.kept_out, u8(1)), (List{"Auron", "Tidus", "Lulu", "Yuna", "Kimahri"})) << "out of it";
	EXPECT_EQ(names(Fighter(KIMAHRI) + p.at_front, u8(1)), (List{"Auron", "Tidus", "Lulu", "Wakka", "Yuna"})) << "fights already";
	for (const u32 barred : {AURON, TIDUS, LULU})
		EXPECT_EQ(names(Fighter(barred) + p.barred, u8(4)).size(), 6u) << "the others can still be changed";

	// Tidus alone, and the fight bars the change.
	GuestMemory alone = Fighting();
	alone.Put<u16>(p.front, 255);
	alone.Put<u16>(p.front + 4, 255);
	alone.Put<u8>(Fighter(TIDUS) + p.barred, 0xc);
	EXPECT_EQ(Names(alone.Read(game)), (List{"Tidus"}));
	EXPECT_EQ(alone.Read(game)[Selected], 0);

	// An aeon stands in for all.
	GuestMemory aeon = alone;
	aeon.Put<u16>(p.front + 2, IFRIT);
	EXPECT_EQ(Names(aeon.Read(game)), (List{"Ifrit"}));
	EXPECT_EQ(aeon.Read(game)[Slot(0) + FANTASY_HEALTH] >> 17 & 0x7f, 50) << "its gauge is full at 20";

	ExpectRejected<u16>(Fighting(), game, p.front + 2, 18, "an enemy in the window of the party");
	ExpectRejected<u16>(Fighting(), game, p.front + 2, AURON, "the same one twice");
	ExpectRejected<u16>(alone, game, p.front + 2, 255, "nobody fights");
}

TEST_P(FinalFantasyX, HasTheTurnsOfTheGamesWindow)
{
	GuestMemory mem = Fighting();
	Frame f = mem.Read(game);
	const u32 garm = Enemy(FantasyBadge::Letter, 0, 0), other = Enemy(FantasyBadge::Letter, 1, 0), boss = Enemy(FantasyBadge::Boss, 0, 1);
	const u32 expected[] = {TIDUS + 1, garm, LULU + 1, other, boss, AURON + 1, TIDUS + 1, garm, TIDUS + 1, garm, LULU + 1, other};
	for (u32 i = 0; i < FANTASY_TURNS; i++)
		EXPECT_EQ(Turn(f, i), expected[i]) << i;
	EXPECT_EQ(TextOf(f, Points + FANTASY_FOES, FANTASY_FOE_SIZE), "Garm");
	EXPECT_EQ(TextOf(f, Points + FANTASY_FOES + FANTASY_FOE_SIZE, FANTASY_FOE_SIZE), "Sinspawn Ammes");
	EXPECT_EQ(f[Points + FANTASY_FOES + 2 * FANTASY_FOE_SIZE], 0);

	// Before the first command the window has not been there.
	GuestMemory start = mem;
	start.Put<u32>(p.offered, 0);
	f = start.Read(game);
	EXPECT_EQ(f[Members], 6);
	for (u32 i = FANTASY_REST; i < POINT_COUNT; i++)
		EXPECT_EQ(f[Points + i], 0) << i;

	// An aeon has come since the last command, and the window with it in place of the others.
	GuestMemory aeon = mem;
	for (const u32 slot : {0u, 2u, 4u})
		aeon.Put<u16>(p.front + slot, slot ? 255 : IFRIT);
	EXPECT_EQ(Turn(aeon.Read(game), 0), 0u);
	EXPECT_EQ(aeon.Read(game)[Points + FANTASY_FOES], 0);
	for (u32 i = 0; i < 16; i++)
		aeon.Put<u8>(Row(31 - i * 2) + 1, i % 2 ? 20 : IFRIT);
	EXPECT_EQ(Turn(aeon.Read(game), 0), IFRIT + 1);
	EXPECT_EQ(Turn(aeon.Read(game), 1), garm);
	for (const auto& [slot, fights] : {std::pair{0u, AURON}, {2u, TIDUS}, {4u, LULU}})
		aeon.Put<u16>(p.front + slot, fights);
	EXPECT_EQ(Turn(aeon.Read(game), 0), 0u) << "it has gone again";

	// The list ends before what cannot be a turn.
	for (const auto& [address, value] : {std::pair{p.turns + 8, 0u}, {p.turns + 8, p.rows + 7}, {p.turns + 8, Row(32)}, {p.turns + 8, p.rows - 16}})
	{
		GuestMemory ends = mem;
		ends.Put(address, value);
		f = ends.Read(game);
		EXPECT_EQ(Turn(f, 1), garm);
		EXPECT_EQ(Turn(f, 2), 0u) << std::hex << value;
		EXPECT_EQ(Turn(f, 3), 0u);
	}
	for (const u8 nobody : {18, 19, 31, 255})
	{
		GuestMemory ends = mem;
		ends.Put<u8>(Row(27) + 1, nobody);
		EXPECT_EQ(Turn(ends.Read(game), 2), 0u) << static_cast<int>(nobody);
	}

	// The other marks for an enemy, and more names than there is room for.
	mem.Put<u8>(Fighter(20) + p.sign, 19);
	mem.Put<u8>(Fighter(21) + p.sign, 22);
	mem.Put<u8>(Fighter(21) + p.sign + 1, 40);
	mem.Put<u8>(Fighter(22) + p.sign, 23);
	f = mem.Read(game);
	EXPECT_EQ(Turn(f, 1), Enemy(FantasyBadge::Plain, 0, 0));
	EXPECT_EQ(Turn(f, 3), Enemy(FantasyBadge::BossPart, 15, 0));
	EXPECT_EQ(Turn(f, 4), Enemy(FantasyBadge::Fighter, 0, 1));
	for (u32 i = 0; i < 6; i++)
	{
		mem.Put<u8>(Row(31 - i * 2) + 1, 20 + i);
		mem.Put<u8>(Fighter(20 + i) + 0x200, 0x60 + i);
	}
	f = mem.Read(game);
	EXPECT_EQ(Turn(f, 3) & 15, 3u);
	EXPECT_EQ(Turn(f, 4) & 15, FANTASY_NAMELESS);
	EXPECT_EQ(Turn(f, 5) & 15, FANTASY_NAMELESS);
}

TEST_P(FinalFantasyX, KnowsThePlaceOnTheMap)
{
	GuestMemory mem = Walking();
	const Frame f = mem.Read(game);
	// Ten to the unit of the view, and that to the unit of the model.
	EXPECT_EQ(f[East], 120);
	EXPECT_EQ(f[North], -80);
	EXPECT_EQ(f[Facing], 0);
	EXPECT_EQ(f[Turned], 0);
	EXPECT_NE(f[Scene], 0);
	EXPECT_EQ(Marks(f), (std::vector<s32>{
							Mark(1, FantasyMark::Goal, 1600, 0),
							Mark(3, FantasyMark::Disc, -160, 240),
							Mark(2, FantasyMark::Square, 80, 160), // half way between its two ends
						}));

	// The map turns with the picture. One angle is for the whole place, or there is one for each picture of it.
	mem.Put(DATA + 0x100 + 20, std::numbers::pi_v<float> / 2);
	EXPECT_EQ(mem.Read(game)[Turned], -90);
	mem.Put<u32>(DATA + 0x100 + 60, 0x300);
	mem.Put<u16>(VIEW + 26, 2);
	mem.Put(DATA + 0x300 + 68 + 8, -std::numbers::pi_v<float> / 4);
	EXPECT_EQ(mem.Read(game)[Turned], 45);
	for (const float wild : {NOT_A_NUMBER, 1e6f, -1e30f})
	{
		mem.Put(DATA + 0x300 + 68 + 8, wild);
		EXPECT_EQ(mem.Read(game)[Turned], 0) << wild;
	}
	mem.Put<u16>(VIEW + 26, 64);
	mem.Put(DATA + 0x300 + 68 + 64 * 4, 1.0f);
	EXPECT_EQ(mem.Read(game)[Turned], 0);

	GuestMemory elsewhere = Walking();
	elsewhere.Put(MODEL + 192, 0.25f);
	EXPECT_NE(elsewhere.Read(game)[Scene], f[Scene]);
	EXPECT_EQ(elsewhere.Read(game)[East], 240);
}

TEST_P(FinalFantasyX, GoesOnWithoutAMap)
{
	const auto expect_none = [&](u32 address, auto value, const char* what) {
		GuestMemory mem = Walking();
		mem.Put(address, value);
		const Frame f = Sample(game, mem.Bytes(), false, 1234);
		EXPECT_EQ(f[Valid], 1) << what;
		EXPECT_EQ(f[Scene], 0) << what;
		EXPECT_EQ(f[Nearby], 0) << what;
		EXPECT_EQ(f[Members], 5) << what;
	};
	expect_none(EVENT, 3u, "the place has none now");
	expect_none(p.map_on, 0x10cu, "it is off");
	expect_none(MAP + 112, 1u, "the game uncovers it bit by bit");
	expect_none(MAP, 0u, "no model");
	expect_none(p.guide, 0u, "no guide");
	expect_none(GUIDE + 4, 0x02000000u, "wild");
	expect_none(GUIDE, 0u, "no view");
	expect_none(VIEWS + 8, 3u, "wild");
	expect_none(MODEL + 20, 0xffffffffu, "wild");
	expect_none(MODEL + 192, 0.0f, "no size");
	expect_none(MODEL + 192, -0.5f, "a mirrored model");
	expect_none(MODEL + 192, NOT_A_NUMBER, "no size");
	expect_none(VIEW + 252, 0.0f, "no size");
	expect_none(VIEW + 252, -5.0f, "a mirrored view");
	expect_none(VIEW + 252, NOT_A_NUMBER, "no size");
	expect_none(SHAPE + 4, 0u, "no triangles");
	expect_none(SHAPE + 4, 0x01fff000u, "triangles beyond the end of memory");
	expect_none(SHAPE + 8, 0u, "no points");
	expect_none(SHAPE + 8, 0x01fff000u, "points beyond the end of memory");
	const auto expect_none_with = [&](u16 triangles) {
		GuestMemory mem = Walking();
		mem.Put(SHAPE + 16, triangles);
		mem.Put(SHAPE + 0x42, triangles);
		EXPECT_EQ(mem.Read(game)[Scene], 0) << triangles;
	};
	expect_none_with(0);
	expect_none_with(1025);
	expect_none(SHAPE + 16, u16(4), "not as many as the list itself says");
	expect_none(SHAPE + 18, u16(2), "too few points");
	expect_none(SHAPE + 18, u16(1537), "too many");
	expect_none(SHAPE + 0x41, u8(1), "another kind of triangles");
	expect_none(EVENT + 72, 0u, "no marks");
	expect_none(DATA + 44, 0u, "no marks");
	expect_none(DATA + 44, 0x02000000u, "wild");
	expect_none(EVENT + 10, u16(5), "he is no figure");
	expect_none(EVENT + 28, 0u, "no figures");
	expect_none(EVENT + 28, 0x01ffe000u, "figures beyond the end of memory");
	expect_none(EVENT + 20, u16(5), "more figures of a kind than there are");
	expect_none(FIGURES + 2904 + 52, 0u, "he is not to be seen");
	expect_none(FIGURES + 2904 + 1368, NOT_A_NUMBER, "he is nowhere");
	expect_none(FIGURES + 2904 + 1368, 1e9f, "he is far away");

	// The game can make a model out of the ground.
	GuestMemory mem = Walking();
	mem.Put<u32>(MAP, 0);
	mem.Put(MAP + 8, MODEL);
	EXPECT_NE(mem.Read(game)[Scene], 0);
	mem.Put<u16>(saved + 14, 4);
	EXPECT_EQ(mem.Read(game)[Points + FANTASY_REST], 0) << "no name in the table";

	// A name that is too long stays within its place.
	mem.Put<u16>(saved + 14, 3);
	mem.Put<u32>(GUIDE + 4, 0);
	PutText(mem, TEXTS + 0x140, "The Calm Lands - Remiem Temple - Northern Entrance");
	const Frame f = mem.Read(game);
	EXPECT_EQ(TextOf(f, Points + FANTASY_REST, FANTASY_PLACE_SIZE), "The Calm Lands - Remiem Temple -");
	EXPECT_EQ(f[Points + FANTASY_MARKS], 0);
}

TEST_P(FinalFantasyX, MarksWhatTheGameMarks)
{
	GuestMemory mem = Walking();
	EXPECT_EQ(mem.Read(game)[Nearby], 3);
	// The game gives a figure another mark, or none, and one that is gone has none.
	mem.Put<u32>(FIRST_AREA + 188, 0x107);
	EXPECT_EQ(Marks(mem.Read(game))[1], Mark(3, FantasyMark::Disc, -160, 240)) << "without the bit that says so";
	mem.Put<u32>(FIRST_AREA + 188, 0x80000107);
	EXPECT_EQ(Marks(mem.Read(game))[1], Mark(7, FantasyMark::Square, -160, 240));
	mem.Put<u32>(FIRST_AREA + 188, 0x80000000);
	EXPECT_EQ(mem.Read(game)[Nearby], 2);
	mem.Put<u32>(FIRST_THING + 1464 + 52, 0);
	EXPECT_EQ(Marks(mem.Read(game)), std::vector<s32>{Mark(2, FantasyMark::Square, 80, 160)});
	mem.Put<u8>(KINDS + 5 * 4, 4);
	EXPECT_EQ(mem.Read(game)[Nearby], 0) << "a figure without a place";

	// There can be more than there is room for.
	mem = Walking();
	mem.Put<u32>(DATA + 0x200, 60);
	for (u32 i = 0; i < 60; i++)
	{
		mem.Put<u32>(DATA + 0x204 + i * 8, i == 59 ? 0x2201 : 0x102);
		mem.Put<u16>(DATA + 0x208 + i * 8, 2);
	}
	const Frame f = mem.Read(game);
	EXPECT_EQ(f[Nearby], static_cast<s32>(POINT_COUNT - FANTASY_MARKS));
	EXPECT_EQ(Marks(f)[0], Mark(1, FantasyMark::Goal, -160, 240)) << "the way is never left out";

	mem = Walking();
	mem.Put<u32>(DATA + 0x100 + 24, 0x02000000);
	EXPECT_EQ(mem.Read(game)[Nearby], 0) << "a wild list";
}

TEST_P(FinalFantasyX, DrawsTheEdgeOfTheFloor)
{
	// The two squares are one shape, and to the right it has no edge.
	const std::vector<std::array<float, 4>> expected = {{0, 0, 1, 0}, {100, 0, 0, 0}, {200, 0, 0, 1}, {200, 100, 0, 0}, {100, 100, 0, 0}, {0, 100, 0, 0}};
	EXPECT_EQ(Outline(Walking()), expected);

	// Triangles that go round the other way, or that are lines, make no difference.
	GuestMemory mem = Walking();
	mem.Put<u16>(SHAPE + 0x50 + 12, 1);
	mem.Put<u16>(SHAPE + 0x50 + 14, 0);
	mem.Put<u16>(SHAPE + 0x50 + 4 * 20 + 12, 1);
	mem.Put<u32>(SHAPE + 0x50 + 4 * 20, 0x80808080);
	mem.Put<u16>(SHAPE + 0x50 + 4 * 20 + 16, 1);
	EXPECT_EQ(Outline(mem), expected);

	mem.Put<u16>(SHAPE + 0x50 + 12, 6);
	EXPECT_TRUE(Outline(mem).empty()) << "a point that is not there";
	mem = Walking();
	mem.Put<u32>(MAP, 0);
	EXPECT_TRUE(Outline(mem).empty());
	mem = Walking();
	for (u32 i = 0; i < 15; i++)
		mem.Put<u32>(SHAPE + 0x50 + i / 3 * 20 + i % 3 * 4, 0x80000000);
	EXPECT_TRUE(Outline(mem).empty()) << "nothing of it is to be seen";
}

TEST_P(FinalFantasyX, DrawsNoEdgeWhereTheFloorGoesOn)
{
	// The upper left corner moves in, and another triangle lies over the side that this opens.
	GuestMemory mem = Walking();
	constexpr u16 across[] = {0, 4, 3};
	mem.Put<s16>(SHAPE + 0x200 + 3 * 6, 50);
	for (u32 k = 0; k < 3; k++)
	{
		mem.Put<u16>(SHAPE + 0x50 + 1 * 20 + 12 + k * 2, across[k]);
		mem.Put<u32>(SHAPE + 0x50 + 1 * 20 + k * 4, 0x80808080);
	}
	u32 open = 0;
	for (const auto& corner : Outline(mem))
		open += corner[3] != 0;
	EXPECT_GE(open, 2u);
}

TEST_P(FinalFantasyX, CutsOutTheFaces)
{
	constexpr u32 sheet = 0x01200000, palettes = 0x01220000;
	std::vector<u8> data(64 * 256 + 16 * 16 * 4);
	for (u32 i = 0; i < data.size(); i++)
		data[i] = i * 7 + i / 64;
	ForceChecksum(data, p.faces_sum);
	GuestMemory mem;
	mem.Put(p.faces, sheet);
	mem.Put(p.palettes, palettes);
	for (u32 y = 0; y < 256; y++)
		std::copy_n(&data[y * 64], 64, &mem.Bytes()[sheet + y * 256 + 192]);
	for (u32 y = 0; y < 16; y++)
		std::copy_n(&data[64 * 256 + y * 64], 64, &mem.Bytes()[palettes + 0x40 + y * 256]);

	const Collector out = Pictures(mem);
	ASSERT_EQ(out.pictures.size(), 15u + 16u);
	const auto colour = [&](u32 x, u32 y) {
		const u32 code = data[y * 64 + x], row = (code >> 5) * 2 + (code >> 3 & 1), column = (code & 7) + (code >> 4 & 1) * 8;
		const u8* c = &data[64 * 256 + (row * 16 + column) * 4];
		return std::min(255u, c[3] * 2u) << 24 | c[0] << 16 | c[1] << 8 | c[2];
	};
	const auto expect_cut = [&](const char* name, u32 left, u32 top, int width, int height) {
		const auto picture = std::find_if(out.pictures.begin(), out.pictures.end(), [&](const Picture& p) { return p.name == name; });
		ASSERT_NE(picture, out.pictures.end()) << name;
		ASSERT_EQ(picture->width, width);
		ASSERT_EQ(picture->height, height);
		for (int i = 0; i < width * height; i++)
			ASSERT_EQ(picture->pixels[i], colour(left + i % width, top + i / width)) << name << " " << i;
	};
	expect_cut("face1", 0, 0, 30, 19);
	expect_cut("face8", 32, 72, 30, 19);
	expect_cut("aeon", 0, 96, 30, 19);
	expect_cut("letter", 0, 144, 30, 19);
	expect_cut("face19", 0, 168, 30, 19);
	expect_cut("number7", 56, 208, 8, 16);
	expect_cut("letter5", 16, 240, 16, 16);

	mem.Put<u8>(sheet + 200, data[8] ^ 1);
	EXPECT_TRUE(Pictures(mem).pictures.empty()) << "something else is in its place";
	mem.Put<u32>(p.faces, 0x01ffe000);
	EXPECT_TRUE(Pictures(mem).pictures.empty()) << "beyond the end of memory";
}

TEST_P(FinalFantasyX, ItsDisplayLeavesTheScreen)
{
	for (const GuestMemory& shown : {Walking(), Fighting()})
	{
		ExpectTheReaderDoesNotNotice(game, shown.Bytes());
		GuestMemory mem = shown;
		OwnDisplay display;
		for (const u32 items : {Bit(Item::Map), Bit(Item::Party), Bit(Item::Turns), ALL})
		{
			EXPECT_TRUE(display.Update(game, mem.Bytes(), items, false));
			EXPECT_EQ(mem.Bytes(), Without(shown, items).Bytes()) << items;
		}
		// Each says by itself that it was hidden here.
		EXPECT_TRUE(AfterLoading().Update(game, mem.Bytes(), 0, false));
		EXPECT_EQ(mem.Bytes(), shown.Bytes());
		EXPECT_FALSE(AfterLoading().Update(game, mem.Bytes(), 0, false));
	}
}

TEST_P(FinalFantasyX, ItsMapStaysWhereThePanelHasNone)
{
	GuestMemory mem = Walking();
	mem.Put<u32>(MAP + 112, 1);
	const GuestMemory shown = mem;
	OwnDisplay display;
	EXPECT_TRUE(display.Update(game, mem.Bytes(), ALL, false));
	EXPECT_EQ(mem.Bytes(), Without(shown, ALL & ~Bit(Item::Map)).Bytes());

	// It comes back when the next place is such a one.
	mem = Without(shown, ALL);
	EXPECT_TRUE(AfterLoading().Update(game, mem.Bytes(), ALL, false));
	EXPECT_EQ(mem.Bytes(), Without(shown, ALL & ~Bit(Item::Map)).Bytes());
}

TEST_P(FinalFantasyX, ItsDisplayIsLeftAloneWhenItLooksDifferent)
{
	for (const u32 address : {p.map_waits, p.map_comes, p.party_place + 2, p.turns_place + 2})
	{
		GuestMemory mem = Walking();
		mem.Put<u16>(address, 100);
		const std::vector<u8> before = mem.Bytes();
		EXPECT_FALSE(OwnDisplay().Update(game, mem.Bytes(), ALL, false)) << std::hex << address;
		EXPECT_EQ(mem.Bytes(), before);
	}
}

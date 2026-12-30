// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "panels/Persona4/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <bit>
#include <random>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::Persona4;

	// The program's own addresses.
	constexpr u32 OBSERVER = 0x764298, DATE = 0x7642cc, FIELD = 0x7d2510, HERO = 0x7973c4, SLOTS = 0x79b690, STOCK = 0x797f8c, IN_USE = 0x797f88;
	constexpr u32 GROWTH = 0x5dd844, ITEMS = 0x7642a0, HERO_WEARS = 0x797574, FLAGS = 0x79b1cc, CELLS = FIELD + 0x54, STAIRS = FIELD + 0x46;
	constexpr u32 DUNGEON = 0x764334, EXPLORED = 0x764658, PLAYER_AT = 0x7efa00, CHESTS = 0x7e80a0, SHADOWS = 0x7e8c00, FIGHT = 0x76449c;
	constexpr u32 UNITS = 0x7644b4, AFFINITIES = 0x7644b8, KNOWN = 0x79bcd8, PERSONAS = 0x7644c4, LINKS = 0x797410, VIRTUES = 0x7973f4;
	constexpr u32 PERSONA_NAMES = 0x764530, FOE_NAMES = 0x764534, SKILL_NAMES = 0x764538, SKILLS = 0x7644a8;

	// Where this test puts what the program finds through pointers.
	constexpr u32 TASKS = 0xfe0000, DATE_DATA = 0x01200000, PLATE = 0x01201000, MAP = 0x01202000, BODY = 0x01203000, SEEN = 0x01204000;
	constexpr u32 ITEM_TABLE = 0x01210000, PERSONA_TABLE = 0x01220000, NAMES = 0x01230000, UNIT_TABLE = 0x01240000, AFFINITY_TABLE = 0x01250000;
	constexpr u32 STEPS = 0x01260000, LINK_TABLE = 0x01261000, DUNGEON_DATA = 0x01270000, PARTY_DATA = 0x01271000, OBSERVER_DATA = 0x01272000;
	constexpr u32 COVER = 0x7642bc, COVER_DATA = 0x01273000;
	constexpr u32 BATTLE = 0x01280000, TURN = 0x01281000, DISPLAY_DATA = 0x01282000, FIGHTERS = 0x01290000, FOES = 0x012a0000;
	constexpr u32 PLACE = 0x012f0000, PLACE_LIST = 0x012f1000, SHADOW_BODIES = 0x012b0000, SKILL_TABLE = 0x012c0000, PEOPLE = 0x012d0000;

	void PutText(GuestMemory& mem, u32 at, std::string_view text)
	{
		std::copy(text.begin(), text.end(), mem.Bytes().begin() + at);
		mem.Put<u8>(at + static_cast<u32>(text.size()), 0);
	}

	/// A task with a name, and its data.
	u32 PutTask(GuestMemory& mem, u32 number, std::string_view name, u32 data)
	{
		const u32 task = TASKS + number * 0x54;
		PutText(mem, task, name);
		mem.Put<u32>(task + 0x38, data);
		return task;
	}

	u32 Friend(u32 who) { return 0x796e54 + (who - 2) * 0x88; }

	void PutUnit(GuestMemory& mem, u32 unit, u32 who, u32 health, u32 spirit)
	{
		mem.Put<u16>(unit, 1);
		mem.Put<u16>(unit + 2, static_cast<u16>(who));
		mem.Put<u16>(unit + 8, static_cast<u16>(health));
		mem.Put<u16>(unit + 0xa, static_cast<u16>(spirit));
	}

	void PutPersona(GuestMemory& mem, u32 at, u32 kind, u32 level, s32 points, std::initializer_list<u16> skills)
	{
		mem.Put<u16>(at, 1);
		mem.Put<u16>(at + 2, static_cast<u16>(kind));
		mem.Put<u8>(at + 4, static_cast<u8>(level));
		mem.Put<s32>(at + 8, points);
		u32 to = at + 0xc;
		for (const u16 skill : skills)
		{
			mem.Put<u16>(to, skill);
			to += 2;
		}
	}

	void SetFlag(GuestMemory& mem, u32 number, bool on = true)
	{
		u8& byte = mem.Bytes()[FLAGS + number / 8];
		byte = static_cast<u8>((byte & ~(1 << number % 8)) | (on ? 1 : 0) << number % 8);
	}

	/// In the town: the hero with two others on the 1st of May, a Sunday, after school.
	GuestMemory InTown()
	{
		GuestMemory mem;
		mem.Put<u32>(OBSERVER, PutTask(mem, 0, "sequence observer", OBSERVER_DATA));
		mem.Put<u32>(OBSERVER_DATA + 4, 9);
		mem.Put<u32>(COVER, COVER_DATA);
		mem.Put<u32>(FIELD + 0x30, PutTask(mem, 2, "field 2d panel", PLATE));
		mem.Put<u32>(0x762ea0, PLACE);
		mem.Put<u32>(PLACE, 8);
		mem.Put<u32>(PLACE + 4, 2);
		mem.Put<u32>(0x5f51e0 + 8 * 4, PLACE_LIST);
		mem.Put<u16>(PLACE_LIST + 2 * 2, 48);
		PutText(mem, 0x5f2210 + 48 * 26, "Shopping District, North");
		mem.Put<u32>(DATE, DATE_DATA);
		mem.Put<s16>(DATE_DATA + 4, 30);
		mem.Put<s16>(DATE_DATA + 6, 4);
		mem.Put<s16>(DATE_DATA + 8, 2);
		mem.Put<u32>(DATE_DATA + 0xc, 7);
		mem.Put<u32>(DATE_DATA + 0x14, 1);
		mem.Put<u8>(0x5e3a00 + 30 * 6, 1);
		mem.Put<s32>(0x79b68c, 48250);

		// The most HP and SP are 10 for each level and 1 for each number of the party, and half of that.
		for (u32 level = 0; level < 101; level++)
		{
			for (u32 who = 0; who < 11; who++)
			{
				mem.Put<u16>(GROWTH + level * 44 + who * 4, static_cast<u16>(level * 10 + who));
				mem.Put<u16>(GROWTH + level * 44 + who * 4 + 2, static_cast<u16>(level * 5 + who));
			}
		}
		mem.Put<u32>(ITEMS, ITEM_TABLE);
		PutUnit(mem, HERO, 1, 171, 60);
		mem.Put<u8>(HERO + 6, 20);
		PutUnit(mem, Friend(2), 2, 0, 50);
		PutPersona(mem, Friend(2) + 0x50, 0xc0, 14, 0, {});
		PutUnit(mem, Friend(4), 4, 99, 0);
		PutPersona(mem, Friend(4) + 0x50, 0xc4, 15, 0, {});
		mem.Put<u16>(SLOTS, 2);
		mem.Put<u16>(SLOTS + 4, 4);

		mem.Put<u32>(PERSONAS, PERSONA_TABLE);
		mem.Put<u8>(PERSONA_TABLE + 0x20 * 14 + 2, 15);
		mem.Put<u8>(PERSONA_TABLE + 0x20 * 14 + 3, 11);
		PutPersona(mem, STOCK, 0x1, 11, 7100, {39, 121});
		PutPersona(mem, STOCK + 2 * 0x30, 0x20, 11, 6908, {14, 220, 200, 218, 145});
		mem.Put<s16>(IN_USE, 2);

		mem.Put<u32>(0x8814ac, STEPS);
		mem.Put<u32>(0x881480, LINK_TABLE);
		mem.Put<u32>(LINK_TABLE + 4, 31);
		constexpr s16 steps[5][4] = {{16, 24, 40, 60}, {30, 50, 70, 90}, {16, 24, 40, 50}, {16, 24, 40, 60}, {13, 20, 20, 32}};
		constexpr s16 virtues[5] = {15, 30, 79, 80, 200};
		for (u32 i = 0; i < 5; i++)
		{
			for (u32 k = 0; k < 4; k++)
				mem.Put<s16>(STEPS + 8 + i * 8 + k * 2, steps[i][k]);
			mem.Put<s16>(VIRTUES + i * 2, virtues[i]);
		}
		return mem;
	}

	u32 Cell(u32 x, u32 z) { return CELLS + (z * 16 + x) * 16; }

	void PutBody(GuestMemory& mem, u32 body, float x, float z)
	{
		mem.Put<float>(body + 0x30, x * 1200 - 600);
		mem.Put<float>(body + 0x38, z * 1200 - 600);
	}

	void PutShadow(GuestMemory& mem, u32 number, float x, float z)
	{
		const u32 at = SHADOWS + number * 0x750, body = SHADOW_BODIES + number * 0x100;
		mem.Put<u32>(at + 0x48, 1);
		mem.Put<u32>(at + 0x50, body);
		mem.Put<u32>(at + 0x54, 1);
		PutBody(mem, body, x, z);
	}

	void PutChest(GuestMemory& mem, u32 number, float x, float z)
	{
		const u32 at = CHESTS + number * 0x168;
		mem.Put<u32>(at, 1);
		mem.Put<float>(at + 0x150, x * 1200 - 600);
		mem.Put<float>(at + 0x158, z * 1200 - 600);
	}

	/// On a floor of a dungeon, of which he has seen three rows on the left.
	GuestMemory InDungeon()
	{
		GuestMemory mem = InTown();
		mem.Put<u32>(OBSERVER_DATA + 4, 11);
		mem.Put<u32>(DUNGEON, PutTask(mem, 3, "automatic dungeon ", DUNGEON_DATA));
		mem.Put<u32>(DUNGEON_DATA + 4, 8);
		PutText(mem, 0x5f4090 + 8 * 27, "Yukiko's Castle 3F");
		mem.Put<u32>(DUNGEON_DATA + 0x1c, PutTask(mem, 4, "cmpPartyPanelDraw", PARTY_DATA));
		mem.Put<u32>(PARTY_DATA + 0xb8, 0x363540);
		mem.Put<u32>(FIELD + 0x18, PutTask(mem, 5, "YazySMapDraw", MAP));
		mem.Put<u32>(0x76464c, 1);
		mem.Put<u32>(PLAYER_AT, BODY);
		PutBody(mem, BODY, 3.25f, 2.5f);
		mem.Put<float>(BODY + 0x20, 1);
		mem.Put<u32>(EXPLORED, SEEN);
		for (u32 z = 1; z < 4; z++)
			mem.Put<u16>(SEEN + z * 2, 0x00ff);
		mem.Put<u16>(SEEN + 23 * 2, 0x8000);
		mem.Put<u16>(Cell(3, 2) + 0xa, 0x0105);
		mem.Put<u16>(Cell(15, 23) + 0xa, 0x0802);
		return mem;
	}

	void PutFoe(GuestMemory& mem, u32 number, u32 kind, u32 level, u32 health, u32 states = 0)
	{
		const u32 fighter = FOES + number * 0x1000, unit = fighter + 0xb00;
		mem.Put<u32>(number ? fighter - 0x1000 + 0xa6c : BATTLE + 0x180, fighter);
		mem.Put<u32>(fighter + 0xa64, unit);
		mem.Put<u16>(unit, 5);
		mem.Put<u16>(unit + 2, static_cast<u16>(kind));
		mem.Put<u8>(unit + 6, static_cast<u8>(level));
		mem.Put<u16>(unit + 8, static_cast<u16>(health));
		mem.Put<u32>(unit + 0xc, states);
	}

	void Learn(GuestMemory& mem, u32 kind, u32 elements) { mem.Bytes()[KNOWN + kind] = static_cast<u8>(elements); }

	/// In a fight there, in which the third one's turn has come.
	GuestMemory Fighting()
	{
		GuestMemory mem = InDungeon();
		mem.Put<u32>(DATE_DATA + 0xc, 0);
		mem.Put<u32>(DATE_DATA + 0x14, 0);
		mem.Put<u32>(FIELD + 0x18, 0);
		mem.Put<u32>(FIGHT, BATTLE);
		mem.Put<u32>(BATTLE + 0xc, 0x800);
		mem.Put<u32>(BATTLE + 0xdd4, PutTask(mem, 6, "battle_panel", DISPLAY_DATA));
		mem.Put<u32>(DISPLAY_DATA + 0x824, 0x2167f0);
		mem.Put<u32>(BATTLE + 0x29c, TURN);
		mem.Put<u32>(TURN + 0x30, FIGHTERS);
		mem.Put<u32>(FIGHTERS + 0xa64, Friend(4));
		mem.Put<u32>(UNITS, UNIT_TABLE);
		mem.Put<u32>(AFFINITIES, AFFINITY_TABLE);
		PutFoe(mem, 0, 0x137, 24, 899);
		constexpr u16 affinities[] = {0x0800, 0x1000, 0x0100, 0x0200, 0x0400, 0x0100, 0x0014, 0x0000};
		for (u32 i = 0; i < 8; i++)
			mem.Put<u16>(AFFINITY_TABLE + 0x137 * 32 + i * 2, affinities[i]);
		Learn(mem, 0x137, 0xff);
		return mem;
	}

	s32 PointOf(const GuestMemory& mem, u32 at) { return mem.Read(GAME)[Points + at]; }
	u32 HalfOf(const GuestMemory& mem, u32 at, u32 index) { return static_cast<u32>(PointOf(mem, at + index / 2)) >> index % 2 * 16 & 0xffff; }

	std::string PlaceOf(const Frame& f)
	{
		const char* text = reinterpret_cast<const char*>(&f[Points + P4_PLACE_AT]);
		return std::string(text, strnlen(text, P4_PLACE_SIZE * 4));
	}
} // namespace

// ---- The party ----

TEST(Persona4, ReadsTheParty)
{
	const Frame f = InTown().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[PersonaPlace], P4_TOWN);
	ASSERT_EQ(f[Members], 3);
	constexpr struct
	{
		s32 who, level, health, most_health, spirit, most_spirit;
	} expected[] = {{1, 20, 171, 201, 60, 101}, {2, 14, 0, 142, 50, 72}, {4, 15, 99, 154, 0, 79}};
	for (u32 i = 0; i < 3; i++)
	{
		const s32* member = &f[Points + i * P4_MEMBER_SIZE];
		EXPECT_EQ(member[P4_HEALTH], expected[i].health << 16 | expected[i].most_health);
		EXPECT_EQ(member[P4_SPIRIT], expected[i].spirit << 16 | expected[i].most_spirit);
		EXPECT_EQ(member[P4_STATES], expected[i].who << P4_WHO_SHIFT | expected[i].level << P4_LEVEL_SHIFT);
	}
	EXPECT_EQ(f[Points + 3 * P4_MEMBER_SIZE], 0);
	EXPECT_EQ(f[Money], 48250);
}

TEST(Persona4, KnowsWhatIsTheMatterWithThem)
{
	GuestMemory mem = InTown();
	mem.Put<u32>(HERO + 0xc, 0xffe00000 | 1u << 20 | 1 << static_cast<u32>(P4State::Poison));
	mem.Put<u8>(HERO + 6, 99);
	const u32 states = static_cast<u32>(PointOf(mem, P4_STATES));
	EXPECT_EQ(states & 0x1fffff, 1u << static_cast<u32>(P4State::Down) | 0x20u);
	EXPECT_EQ(states >> P4_WHO_SHIFT & 15, 1u);
	EXPECT_EQ(states >> P4_LEVEL_SHIFT, 99u);
}

TEST(Persona4, SkillsAndWhatTheyWearMakeTheMostLarger)
{
	// The hero has the most of 201 HP and 101 SP without them.
	const auto most = [](u32 skill, u32 wears, u32 place) {
		GuestMemory mem = InTown();
		if (skill)
			mem.Put<u16>(STOCK + 2 * 0x30 + 0xc + 14, static_cast<u16>(skill));
		if (wears)
		{
			mem.Put<u16>(HERO_WEARS + place * 2, 7);
			mem.Put<u16>(ITEM_TABLE + 7 * 0x44 + (place == 2 ? 0x24 : 0x28), static_cast<u16>(wears));
		}
		const Frame f = mem.Read(GAME);
		return std::pair(f[Points + P4_HEALTH] & 0xffff, f[Points + P4_SPIRIT] & 0xffff);
	};
	constexpr struct
	{
		u32 what;
		s32 health, spirit;
	} skills[] = {{0x1f0, 20, 0}, {0x1f1, 40, 0}, {0x1f2, 60, 0}, {0x22d, 100, 0}, {0x20c, 201, -50}, {0x20d, -100, 101}, {0x1f3, 0, 10},
		{0x1f4, 0, 20}, {0x1f5, 0, 30}, {0x22e, 0, 50}, {0x1ef, 0, 0}},
	  effects[] = {{0x1a, 10, 0}, {0x1b, 20, 0}, {0x1c, 30, 0}, {0x1d, 40, 0}, {0x1e, 50, 0}, {0x5b, 100, 0}, {0x1f, 0, 10}, {0x20, 0, 20},
		  {0x21, 0, 30}, {0x22, 0, 40}, {0x23, 0, 50}, {0x8a, 0, 100}, {0x19, 0, 0}};
	for (const auto& s : skills)
	{
		EXPECT_EQ(most(s.what, 0, 0), std::pair(201 + s.health, 101 + s.spirit)) << std::hex << s.what;
		EXPECT_EQ(most(0, s.what, 2), std::pair(201 + s.health, 101 + s.spirit)) << "of an accessory: " << std::hex << s.what;
		EXPECT_EQ(most(s.what, s.what, 2), std::pair(201 + s.health, 101 + s.spirit)) << "only once: " << std::hex << s.what;
		EXPECT_EQ(most(0, s.what, 0), std::pair(201, 101)) << "not of a weapon";
	}
	for (const auto& e : effects)
	{
		for (const u32 place : {0u, 1u})
			EXPECT_EQ(most(0, e.what, place), std::pair(201 + e.health, 101 + e.spirit)) << std::hex << e.what << " " << place;
		GuestMemory mem = InTown();
		mem.Put<u16>(HERO_WEARS + 4, 7);
		mem.Put<u16>(ITEM_TABLE + 7 * 0x44 + 0x28, static_cast<u16>(e.what));
		EXPECT_EQ(PointOf(mem, P4_HEALTH) & 0xffff, 201) << "an accessory has none";
	}

	GuestMemory mem = InTown();
	mem.Put<u8>(HERO + 6, 99);
	mem.Put<u16>(STOCK + 2 * 0x30 + 0xc, 0x20c);
	EXPECT_EQ(PointOf(mem, P4_HEALTH) & 0xffff, 999) << "the game has no more";
	mem = InTown();
	mem.Put<u16>(Friend(4) + 0x48 + 2, 7);
	mem.Put<u16>(ITEM_TABLE + 7 * 0x44 + 0x28, 0x5b);
	mem.Put<u16>(Friend(2) + 0x50 + 0xc, 0x20c);
	EXPECT_EQ(PointOf(mem, 2 * P4_MEMBER_SIZE) & 0xffff, 254) << "the others have their own";
	EXPECT_EQ(PointOf(mem, P4_MEMBER_SIZE) & 0xffff, 284);
	for (const u32 at : {0xcu, STOCK - 0x30 + 0xc, STOCK + 12 * 0x30 + 0xc})
		mem.Put<u16>(at, 0x20c);
	for (const s16 none : {-1, 12})
	{
		mem.Put<s16>(IN_USE, none);
		EXPECT_EQ(PointOf(mem, P4_HEALTH), 171 << 16 | 201) << "without a persona";
	}
}

TEST(Persona4, RefusesWhatDoesNotHoldTogether)
{
	const GuestMemory town = InTown(), dungeon = InDungeon(), fight = Fighting();
	EXPECT_EQ(dungeon.Read(GAME)[Valid], 1);
	EXPECT_EQ(fight.Read(GAME)[Valid], 1);
	ExpectInvalid(GuestMemory(), GAME, "nothing is loaded");
	ExpectRejected<u32>(town, GAME, OBSERVER, 0, "no observer");
	ExpectRejected<u8>(town, GAME, TASKS, 'x', "another task in its place");
	for (const u32 part : {0u, 1u, 6u, 8u, 10u, 0x19u, 0x1bu})
		ExpectRejected<u32>(town, GAME, OBSERVER_DATA + 4, part, "another part of the game");
	ExpectRejected<u32>(town, GAME, FIELD + 0x30, 0, "the place is not loaded yet");
	GuestMemory wild = town;
	wild.Put<u32>(0xc, 7);
	wild.Put<u32>(0x14, 1);
	ExpectRejected<u32>(wild, GAME, DATE, 0, "no date");
	ExpectRejected<u32>(town, GAME, DATE_DATA + 0xc, 5, "the date is not shown");
	ExpectRejected<u32>(town, GAME, DATE_DATA + 0x14, 0, "the date goes away");
	ExpectRejected<u32>(dungeon, GAME, DATE_DATA + 0x14, 0, "the date goes away in a dungeon");
	ExpectRejected<u32>(fight, GAME, BATTLE + 0xc, 0x7ff, "the display of the fight is not there");
	ExpectRejected<u16>(town, GAME, HERO + 2, 2, "not the hero");
	ExpectRejected<u16>(town, GAME, HERO + 8, 1000, "too much HP");
	ExpectRejected<u16>(town, GAME, Friend(4) + 0xa, 1000, "too much SP");
	ExpectRejected<u8>(town, GAME, HERO + 6, 0, "no level");
	ExpectRejected<u8>(town, GAME, HERO + 6, 100, "too high a level");
	ExpectRejected<u8>(town, GAME, Friend(2) + 0x54, 0, "no level");
	GuestMemory more = town;
	PutUnit(more, Friend(9), 9, 10, 10);
	PutPersona(more, Friend(9) + 0x50, 0xc0, 14, 0, {});
	ExpectRejected<u16>(more, GAME, SLOTS + 4, 9, "nobody has this number");
	ExpectRejected<u16>(town, GAME, SLOTS + 4, 0xffff, "nobody has this number");
	ExpectRejected<u16>(town, GAME, SLOTS + 4, 5, "he is not there");
	ExpectRejected<u16>(town, GAME, GROWTH + 20 * 44 + 4, 0, "no HP at all");
	ExpectRejected<u16>(town, GAME, GROWTH + 20 * 44 + 6, 0, "no SP at all");
}

// ---- The head of the page ----

TEST(Persona4, ReadsTheDate)
{
	GuestMemory mem = InTown();
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Day], 30 | P4_HOLIDAY);
	EXPECT_EQ(f[TimeOfDay], 4);
	EXPECT_EQ(f[Weather], 2);
	mem.Put<s16>(DATE_DATA + 6, 3);
	EXPECT_EQ(mem.Read(GAME)[TimeOfDay], 6) << "the afternoon of a holiday has another name";
	mem.Put<s16>(DATE_DATA + 4, 31);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Day], 31);
	EXPECT_EQ(f[TimeOfDay], 3);

	constexpr struct
	{
		Field field;
		u32 at;
		s16 last;
	} limits[] = {{Day, 4, 364}, {TimeOfDay, 6, 5}, {Weather, 8, 4}};
	for (const auto& limit : limits)
	{
		mem.Put<s16>(DATE_DATA + limit.at, limit.last);
		EXPECT_EQ(mem.Read(GAME)[limit.field], limit.last);
		mem.Put<s16>(DATE_DATA + limit.at, static_cast<s16>(limit.last + 1));
		EXPECT_EQ(mem.Read(GAME)[limit.field], -1);
		mem.Put<s16>(DATE_DATA + limit.at, -2);
		EXPECT_EQ(mem.Read(GAME)[limit.field], -1);
	}
	EXPECT_EQ(InDungeon().Read(GAME)[Weather], -1) << "the game does not show it there";
	EXPECT_EQ(Fighting().Read(GAME)[Weather], -1);
	EXPECT_EQ(Fighting().Read(GAME)[Day], 30 | P4_HOLIDAY) << "it does not change in a fight";
	mem.Put<s32>(0x79b68c, -5);
	EXPECT_EQ(mem.Read(GAME)[Money], 0);
	mem.Put<s32>(0x79b68c, 10000000);
	EXPECT_EQ(mem.Read(GAME)[Money], 9999999);
}

TEST(Persona4, ReadsTheNameOfThePlace)
{
	constexpr u32 NAME = 0x5f2210 + 48 * 26;
	GuestMemory mem = InTown();
	EXPECT_EQ(PlaceOf(mem.Read(GAME)), "Shopping District, North");
	PutText(mem, NAME, "A name that is longer than twenty-eight");
	EXPECT_EQ(PlaceOf(mem.Read(GAME)), "A name that is longer than t");
	EXPECT_EQ(PointOf(mem, P4_VIRTUES_AT), PointOf(InTown(), P4_VIRTUES_AT)) << "it stays in its own values";
	PutText(mem, NAME, "Half\x80 of it");
	EXPECT_EQ(PlaceOf(mem.Read(GAME)), "Half");
	PutText(mem, NAME, "~ and\t");
	EXPECT_EQ(PlaceOf(mem.Read(GAME)), "~ and");

	PutText(mem, NAME, "Somewhere");
	mem.Put<u8>(0, 'A');
	for (const auto& [address, value] : {std::pair(0x762ea0u, 0u), {PLACE, 9u}, {PLACE, 0xffffffffu}, {PLACE + 4, 3u}, {PLACE + 4, 0x7fffffffu}})
	{
		GuestMemory other = mem;
		other.Put(address, value);
		EXPECT_EQ(PlaceOf(other.Read(GAME)), "") << std::hex << address << " " << value;
	}
	PutText(mem, 0x5f2210, "The first name");
	mem.Put<u32>(PLACE, 9);
	EXPECT_EQ(PlaceOf(mem.Read(GAME)), "") << "an area without names";
	mem.Put<u32>(PLACE, 40);
	mem.Put<u32>(0x5f51e0 + 40 * 4, PLACE_LIST);
	EXPECT_EQ(PlaceOf(mem.Read(GAME)), "") << "behind the last area";

	mem = InDungeon();
	EXPECT_EQ(PlaceOf(mem.Read(GAME)), "Yukiko's Castle 3F");
	EXPECT_EQ(PlaceOf(Fighting().Read(GAME)), "Yukiko's Castle 3F");
	PutText(mem, 0x5f4090 + 163 * 27, "No floor");
	mem.Put<u32>(DUNGEON_DATA + 4, 163);
	EXPECT_EQ(PlaceOf(mem.Read(GAME)), "");
}

TEST(Persona4, HasAPageOnTheMapOfTheTown)
{
	GuestMemory mem = InTown();
	mem.Put<u32>(OBSERVER_DATA + 4, 12);
	mem.Put<u32>(FIELD + 0x30, 0);
	mem.Put<u16>(PLACE_LIST + 2 * 2, 0);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[PersonaPlace], P4_TOWN);
	EXPECT_EQ(f[Members], 3);
	EXPECT_EQ(PlaceOf(f), "");
	ExpectRejected<u32>(mem, GAME, OBSERVER_DATA + 4, 9, "a place that is not loaded yet");
	ExpectRejected<u32>(mem, GAME, DATE_DATA + 0x14, 0, "it goes away");
}

TEST(Persona4, HasNoPageWhileTheScreenIsCovered)
{
	GuestMemory places[] = {InTown(), InDungeon(), Fighting(), InTown()};
	places[3].Put<u32>(OBSERVER_DATA + 4, 12);
	for (GuestMemory& mem : places)
	{
		// The game covers it and takes the cover away again bit by bit.
		for (const u32 step : {0, 1, 2, 4, 5})
		{
			mem.Put<u32>(COVER_DATA, step);
			EXPECT_TRUE(mem.Read(GAME)[Valid]) << step;
		}
		mem.Put<u32>(COVER_DATA, 3);
		EXPECT_FALSE(mem.Read(GAME)[Valid]);
		mem.Put<u32>(COVER_DATA, 0);
		mem.Put<u32>(COVER, 0);
		EXPECT_FALSE(mem.Read(GAME)[Valid]);
	}
}

TEST(Persona4, SaysWhichPersonasHeHas)
{
	GuestMemory mem = InTown();
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Scene], 0x20);
	EXPECT_EQ(f[PersonaLevel], 11);
	EXPECT_EQ(f[Missing], 8455 - 6908);
	EXPECT_EQ(f[Points + P4_STOCK_AT], 1 | 11 << 9);
	EXPECT_EQ(f[Points + P4_STOCK_AT + 1], 0);
	EXPECT_EQ(f[Points + P4_STOCK_AT + 2], 0x20 | 11 << 9 | P4_IN_USE);
	EXPECT_EQ(f[Points + P4_SKILLS_AT], 14 | 220 << 16);
	EXPECT_EQ(f[Points + P4_SKILLS_AT + 1], 200 | 218 << 16);
	EXPECT_EQ(f[Points + P4_SKILLS_AT + 2], 145);
	EXPECT_EQ(f[Points + P4_SKILLS_AT + 3], 0);

	mem.Put<s16>(IN_USE, 0);
	EXPECT_EQ(mem.Read(GAME)[Missing], 8961 - 7100) << "what it takes goes by the persona's own level at the start";
	mem.Put<s32>(STOCK + 8, 20000);
	EXPECT_EQ(mem.Read(GAME)[Missing], 0) << "it has them already";
	mem.Put<s32>(STOCK + 8, 0);
	mem.Put<u8>(STOCK + 4, 1);
	EXPECT_EQ(mem.Read(GAME)[Missing], 51);
	mem.Put<u8>(STOCK + 4, 99);
	EXPECT_EQ(mem.Read(GAME)[Missing], 0) << "there is no higher level";

	constexpr std::tuple<u32, u32, const char*> wrong[] = {{0, 0, "an empty place"}, {2, 0, "no persona"}, {2, 0xc0, "the persona of somebody else"}};
	for (const auto& [at, value, what] : wrong)
	{
		mem = InTown();
		mem.Put<u16>(STOCK + 2 * 0x30 + at, static_cast<u16>(value));
		EXPECT_EQ(mem.Read(GAME)[Scene], -1) << what;
		EXPECT_EQ(PointOf(mem, P4_STOCK_AT + 2), 0) << what;
		EXPECT_EQ(PointOf(mem, P4_STOCK_AT), 1 | 11 << 9) << what;
	}
	for (const u8 level : {0, 100})
	{
		mem = InTown();
		mem.Put<u8>(STOCK + 2 * 0x30 + 4, level);
		EXPECT_EQ(PointOf(mem, P4_STOCK_AT + 2), 0);
	}
	mem = InTown();
	PutPersona(mem, STOCK + 11 * 0x30, 0xbf, 99, 0, {0x24f});
	mem.Put<s16>(IN_USE, 11);
	EXPECT_EQ(mem.Read(GAME)[Scene], 0xbf);
	for (const s16 number : {-1, 12})
	{
		mem.Put<s16>(IN_USE, number);
		EXPECT_EQ(mem.Read(GAME)[Scene], -1);
		EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	}
	mem.Put<u32>(PERSONAS, 0);
	EXPECT_EQ(PointOf(mem, P4_STOCK_AT), 0) << "the game's tables are not there";
}

// ---- The map ----

TEST(Persona4, ReadsWhatHeHasSeenOfTheFloor)
{
	GuestMemory mem = InDungeon();
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[PersonaPlace], P4_DUNGEON);
	EXPECT_NE(f[Mapped], 0);
	EXPECT_EQ(f[East], 325);
	EXPECT_EQ(f[North], -250);
	EXPECT_EQ(f[Facing], 90);
	EXPECT_EQ(f[Points + P4_EXPLORED_AT], 0x00ff0000);
	EXPECT_EQ(f[Points + P4_EXPLORED_AT + 1], 0x00ff00ff);
	EXPECT_EQ(f[Points + P4_EXPLORED_AT + 11], static_cast<s32>(0x80000000));

	constexpr std::tuple<float, float, s32> ways[] = {{0, -1, 0}, {0, 1, 180}, {-1, 0, -90}, {1, 1, 135}};
	for (const auto& [x, z, facing] : ways)
	{
		mem.Put<float>(BODY + 0x20, x);
		mem.Put<float>(BODY + 0x28, z);
		EXPECT_EQ(mem.Read(GAME)[Facing], facing);
	}
	SetFlag(mem, 0x1416);
	for (u32 i = 0; i < 12; i++)
		EXPECT_EQ(PointOf(mem, P4_EXPLORED_AT + i), -1) << "somebody of the party can see all of it";

	EXPECT_EQ(InTown().Read(GAME)[Mapped], 0);
	EXPECT_EQ(Fighting().Read(GAME)[Mapped], 0);
}

TEST(Persona4, HasNoMapWhereTheGameHasNone)
{
	const GuestMemory good = InDungeon();
	const auto expect_none = [](GuestMemory mem, const char* what) {
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1) << what;
		EXPECT_EQ(f[Mapped], 0) << what;
		EXPECT_EQ(f[Points + P4_EXPLORED_AT + 1], 0) << what;
	};
	GuestMemory mem = good;
	mem.Put<u32>(FIELD + 0x18, 0);
	expect_none(mem, "the floor has no map");
	mem = good;
	SetFlag(mem, 0x1417);
	expect_none(mem, "the map is hidden");
	mem = good;
	mem.Put<u32>(EXPLORED, 0);
	expect_none(mem, "nothing about what he has seen");
	mem = good;
	mem.Put<u32>(PLAYER_AT, 0);
	expect_none(mem, "nobody is there");
	for (const auto& [x, z] : {std::pair(-0.5f, 2.f), {2.f, -0.5f}, {16.f, 2.f}, {2.f, 24.f}, {NOT_A_NUMBER, 2.f}, {2.f, NOT_A_NUMBER}})
	{
		mem = good;
		PutBody(mem, BODY, x, z);
		expect_none(mem, "outside of the map");
	}
	for (const u32 at : {BODY + 0x20, BODY + 0x28})
	{
		mem = good;
		mem.Put<float>(at, NOT_A_NUMBER);
		expect_none(mem, "no direction");
	}
}

TEST(Persona4, TellsTheFloorsApart)
{
	const s32 stamp = InDungeon().Read(GAME)[Mapped];
	EXPECT_GT(stamp, 0);
	EXPECT_LE(stamp, 1 << 24) << "a float has to hold it";
	const auto changed = [&](u32 at, u16 value) {
		GuestMemory mem = InDungeon();
		mem.Put<u16>(at, value);
		return mem.Read(GAME)[Mapped] != stamp;
	};
	EXPECT_TRUE(changed(Cell(3, 2) + 0xa, 0x0104));
	EXPECT_TRUE(changed(Cell(3, 2) + 0xa, 0x0005));
	EXPECT_TRUE(changed(Cell(0, 0) + 0xa, 1));
	EXPECT_TRUE(changed(Cell(15, 23) + 0xa, 1));
	EXPECT_TRUE(changed(STAIRS, 0x0102));
	EXPECT_FALSE(changed(Cell(3, 2) + 0xa, 0x1105)) << "a door that he has opened";
	EXPECT_FALSE(changed(Cell(3, 2) + 0xc, 0xffff));
	GuestMemory mem = InDungeon();
	mem.Put<u16>(SEEN + 8, 0xffff);
	EXPECT_EQ(mem.Read(GAME)[Mapped], stamp);
}

namespace
{
	u32 Packed(float x, float z) { return 1 + static_cast<u32>(z * 13) * 16 * 13 + static_cast<u32>(x * 13); }
} // namespace

TEST(Persona4, HasTheChestsThatTheGameShows)
{
	GuestMemory mem = InDungeon();
	PutChest(mem, 0, 9.5f, 2.5f); // not seen
	PutChest(mem, 1, 0.5f, 3.5f);
	PutChest(mem, 2, 7.25f, 1.5f);
	PutChest(mem, 7, 15.5f, 23.5f);
	EXPECT_EQ(HalfOf(mem, P4_CHESTS_AT, 0), Packed(0.5f, 3.5f));
	EXPECT_EQ(HalfOf(mem, P4_CHESTS_AT, 1), Packed(7.25f, 1.5f));
	EXPECT_EQ(HalfOf(mem, P4_CHESTS_AT, 2), Packed(15.5f, 23.5f));
	EXPECT_EQ(HalfOf(mem, P4_CHESTS_AT, 3), 0u);
	mem.Put<u32>(CHESTS + 0x168 + 8, 1);
	EXPECT_EQ(HalfOf(mem, P4_CHESTS_AT, 0), Packed(7.25f, 1.5f)) << "he has opened one";
	mem.Put<u32>(CHESTS + 2 * 0x168, 0);
	EXPECT_EQ(HalfOf(mem, P4_CHESTS_AT, 0), Packed(15.5f, 23.5f));
	SetFlag(mem, 0x1416);
	EXPECT_EQ(HalfOf(mem, P4_CHESTS_AT, 0), Packed(15.5f, 23.5f)) << "who sees all of the floor does not see its chests";
	SetFlag(mem, 0x1416, false);
	SetFlag(mem, 0x1013);
	EXPECT_EQ(HalfOf(mem, P4_CHESTS_AT, 0), Packed(9.5f, 2.5f)) << "somebody of the party can feel them";
	for (const auto& [x, z] : {std::pair(16.5f, 2.5f), {-0.5f, 2.5f}, {2.5f, -0.5f}, {2.5f, 24.5f}})
	{
		PutChest(mem, 0, x, z);
		EXPECT_EQ(HalfOf(mem, P4_CHESTS_AT, 0), Packed(15.5f, 23.5f)) << "outside of the map";
	}
	SetFlag(mem, 0x1013, false);
	for (const auto& [x, z] : {std::pair(-0.5f, 2.5f), {2.5f, 24.5f}, {2.5f, 1000.5f}})
	{
		PutChest(mem, 0, x, z);
		EXPECT_EQ(HalfOf(mem, P4_CHESTS_AT, 0), Packed(15.5f, 23.5f));
	}
	mem.Put<u32>(CHESTS + 0x168 + 8, 0);
	for (u32 i = 0; i < 8; i++)
		PutChest(mem, i, 15.99f, 23.99f);
	EXPECT_EQ(HalfOf(mem, P4_CHESTS_AT, 7), Packed(15.99f, 23.99f));
	EXPECT_EQ(PointOf(mem, P4_SHADOWS_AT), 0);
}

TEST(Persona4, HasOnlyTheShadowsNearHim)
{
	// He is at 3.25, 2.5.
	GuestMemory mem = InDungeon();
	PutShadow(mem, 0, 5.3f, 2.5f); // too far
	PutShadow(mem, 1, 5.2f, 2.5f);
	PutShadow(mem, 2, 3.25f, 4.4f); // not seen
	PutShadow(mem, 14, 3.25f, 1.f);
	EXPECT_EQ(HalfOf(mem, P4_SHADOWS_AT, 0), Packed(5.2f, 2.5f));
	EXPECT_EQ(HalfOf(mem, P4_SHADOWS_AT, 1), Packed(3.25f, 1.f));
	EXPECT_EQ(HalfOf(mem, P4_SHADOWS_AT, 2), 0u);
	SetFlag(mem, 0x1012);
	EXPECT_EQ(HalfOf(mem, P4_SHADOWS_AT, 0), Packed(5.3f, 2.5f)) << "somebody of the party can feel them";
	EXPECT_EQ(HalfOf(mem, P4_SHADOWS_AT, 2), Packed(3.25f, 4.4f));
	EXPECT_EQ(HalfOf(mem, P4_SHADOWS_AT, 3), Packed(3.25f, 1.f));
	PutShadow(mem, 0, -3, 2.5f);
	EXPECT_EQ(HalfOf(mem, P4_SHADOWS_AT, 0), Packed(5.2f, 2.5f)) << "outside of the map";
	SetFlag(mem, 0x1012, false);
	for (const u32 part : {0x48u, 0x50u, 0x54u})
	{
		GuestMemory gone = mem;
		SetFlag(gone, 0x1012);
		gone.Put<u32>(SHADOWS + 0x750 + part, 0);
		EXPECT_EQ(HalfOf(gone, P4_SHADOWS_AT, 0), Packed(3.25f, 4.4f)) << part;
	}
	for (u32 i = 0; i < 15; i++)
		PutShadow(mem, i, 4, 2);
	EXPECT_EQ(HalfOf(mem, P4_SHADOWS_AT, 14), Packed(4, 2));
	EXPECT_EQ(HalfOf(mem, P4_SHADOWS_AT, 15), 0u);
	EXPECT_EQ(PointOf(mem, P4_PEOPLE_AT), 0);
}

TEST(Persona4, HasThePeopleWhoAreThere)
{
	GuestMemory mem = InDungeon();
	for (u32 i = 0; i < 3; i++)
	{
		mem.Put<u32>(MAP + 0xd0 + i * 4, PutTask(mem, 10 + i, "Y_NpcSymbolDraw", PEOPLE + i * 0x40));
		PutBody(mem, PEOPLE + i * 0x40 + 0xc - 0x30, 1.5f + i, 1.5f);
	}
	EXPECT_EQ(PointOf(mem, P4_PEOPLE_AT), static_cast<s32>(Packed(1.5f, 1.5f) | Packed(2.5f, 1.5f) << 16));
	PutBody(mem, PEOPLE + 0xc - 0x30, 1.5f, 5.5f);
	EXPECT_EQ(PointOf(mem, P4_PEOPLE_AT), static_cast<s32>(Packed(2.5f, 1.5f) << 16)) << "he has not seen the place";
	mem.Put<u8>(TASKS + 11 * 0x54, 'x');
	EXPECT_EQ(PointOf(mem, P4_PEOPLE_AT), 0);
}

// ---- A fight ----

TEST(Persona4, ReadsWhatTheAnalysisHas)
{
	GuestMemory mem = Fighting();
	Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[PersonaPlace], P4_FIGHT);
	EXPECT_EQ(f[Selected], 2);
	ASSERT_EQ(f[Nearby], 1);
	EXPECT_EQ(f[Points + P4_FOES_AT], 0x137 | 24 << 9);
	EXPECT_EQ(f[Points + P4_FOES_AT + 2], 0);
	const auto affinities = [](const GuestMemory& from, u32 foe = 0) {
		std::vector<P4Affinity> found;
		for (u32 i = 0; i < P4_ELEMENTS; i++)
			found.push_back(static_cast<P4Affinity>(PointOf(from, P4_FOES_AT + foe * P4_FOE_SIZE + 1) >> i * 3 & 7));
		return found;
	};
	using enum P4Affinity;
	EXPECT_EQ(affinities(mem), (std::vector{Weak, Strong, Null, Repel, Drain, Usual, Usual}));
	Learn(mem, 0x137, 0x09);
	EXPECT_EQ(affinities(mem), (std::vector{Weak, Unknown, Unknown, Repel, Unknown, Unknown, Unknown}));
	Learn(mem, 0x137, 0xe0);
	EXPECT_EQ(affinities(mem), (std::vector{Unknown, Unknown, Unknown, Unknown, Unknown, Usual, Usual})) << "the one between is not shown";

	// Some fights teach the player with fixed answers.
	SetFlag(mem, 0x1408);
	EXPECT_EQ(affinities(mem)[0], Unknown);
	SetFlag(mem, 0x1403);
	EXPECT_EQ(affinities(mem)[0], Weak);
	SetFlag(mem, 0x1409);
	EXPECT_EQ(affinities(mem)[0], Weak);
	SetFlag(mem, 0x1408, false);
	EXPECT_EQ(affinities(mem)[5], Unknown);
	SetFlag(mem, 0x1409, false);
	EXPECT_EQ(affinities(mem)[5], Usual);

	for (const u16 secret : {0x4000, 4})
	{
		GuestMemory other = mem;
		SetFlag(other, 0x1409);
		other.Put<u16>(UNIT_TABLE + 0x137 * 60, secret);
		EXPECT_EQ(PointOf(other, P4_FOES_AT), 0x137) << "the game has ? for the level";
		EXPECT_EQ(affinities(other)[5], Usual) << "only the player's own findings count";
	}
}

TEST(Persona4, HasTheEnemiesThatStand)
{
	GuestMemory mem = Fighting();
	PutFoe(mem, 1, 0x20, 30, 0);
	PutFoe(mem, 2, 0x21, 31, 10, 0x80000);
	PutFoe(mem, 3, 0x22, 32, 10, 0xffe00000 | 1 << 20 | 4);
	PutFoe(mem, 4, 0, 33, 10);
	PutFoe(mem, 5, 0x150, 33, 10);
	PutFoe(mem, 6, 0x23, 100, 10);
	PutFoe(mem, 7, 0x14f, 99, 10);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Nearby], 3);
	EXPECT_EQ(f[Points + P4_FOES_AT + P4_FOE_SIZE], 0x22 | 32 << 9);
	EXPECT_EQ(f[Points + P4_FOES_AT + P4_FOE_SIZE + 2], 1 << 20 | 4);
	EXPECT_EQ(f[Points + P4_FOES_AT + 2 * P4_FOE_SIZE], 0x14f | 99 << 9);

	for (u32 i = 0; i < 10; i++)
		PutFoe(mem, i, 0x20 + i, 30, 10);
	EXPECT_EQ(mem.Read(GAME)[Nearby], static_cast<s32>(P4_FOES));
	EXPECT_EQ(PointOf(mem, P4_FOES_AT + 7 * P4_FOE_SIZE) & 0x1ff, 0x27);

	mem = Fighting();
	mem.Put<u16>(FOES + 0xb00 + 8, 0);
	mem.Put<u32>(FOES + 0xa6c, FOES);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 0) << "a list without an end";
	mem = Fighting();
	mem.Put<u32>(FOES + 0xa64, 0);
	mem.Put<u16>(2, 0x137);
	mem.Put<u16>(8, 10);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 0);
}

TEST(Persona4, SaysWhoseTurnItIs)
{
	GuestMemory mem = Fighting();
	constexpr std::pair<u32, s32> turns[] = {{HERO, 0}, {0x796e54, 1}, {0x796edc, -1}, {0x796f64, 2}, {FOES + 0xb00, -1}, {0, -1}};
	for (const auto& [unit, member] : turns)
	{
		mem.Put<u32>(FIGHTERS + 0xa64, unit);
		EXPECT_EQ(mem.Read(GAME)[Selected], member) << std::hex << unit;
	}
	mem.Put<u32>(FIGHTERS + 0xa64, HERO);
	mem.Put<u32>(BATTLE + 0x29c, 0);
	mem.Put<u32>(0x30, FIGHTERS);
	EXPECT_EQ(mem.Read(GAME)[Selected], -1);
	EXPECT_EQ(InTown().Read(GAME)[Selected], 0);
}

// ---- The town ----

TEST(Persona4, ReadsTheVirtuesAndTheSocialLinks)
{
	GuestMemory mem = InTown();
	EXPECT_EQ(PointOf(mem, P4_VIRTUES_AT), 1 | 2 << 4 | 3 << 8 | 4 << 12 | 5 << 16);
	mem.Put<u8>(LINK_TABLE + 8 + 8, 7);
	EXPECT_EQ(PointOf(mem, P4_LINKS_AT), 0) << "the first person of the table is nobody";

	const auto put = [&](u32 place, u16 who, u16 rank, u32 bits, u8 arcana) {
		mem.Put<u32>(LINKS + place * 16, bits);
		mem.Put<u16>(LINKS + place * 16 + 4, who);
		mem.Put<u16>(LINKS + place * 16 + 6, rank);
		mem.Put<u16>(LINK_TABLE + 8 + who * 100 + 8, static_cast<u16>(0x0900 | arcana));
	};
	put(0, 7, 2, 4, 2);
	put(3, 30, 10, 1, 21);
	put(4, 5, 1, 2, 3);
	put(5, 31, 1, 0, 9); // the table has no such person
	put(6, 6, 11, 0, 9);
	put(7, 8, 1, 0, 0);
	put(8, 9, 1, 0, 32);
	put(20, 1, 0, 0, 1);
	EXPECT_EQ(HalfOf(mem, P4_LINKS_AT, 0), 2u | 2 << 5);
	EXPECT_EQ(HalfOf(mem, P4_LINKS_AT, 1), 21u | 10 << 5 | P4_REVERSED);
	EXPECT_EQ(HalfOf(mem, P4_LINKS_AT, 2), 3u | 1 << 5 | P4_BROKEN);
	EXPECT_EQ(HalfOf(mem, P4_LINKS_AT, 3), 1u);
	EXPECT_EQ(HalfOf(mem, P4_LINKS_AT, 4), 0u);
	mem.Put<u32>(LINK_TABLE + 4, 0xffffffff);
	put(5, 64, 1, 0, 9);
	EXPECT_EQ(HalfOf(mem, P4_LINKS_AT, 3), 1u) << "no more people than there can be";
	for (u32 i = 0; i < 21; i++)
		put(i, static_cast<u16>(1 + i), 1, 0, 1);
	EXPECT_NE(HalfOf(mem, P4_LINKS_AT, 20), 0u);

	for (const u32 table : {0x8814acu, 0x881480u})
	{
		mem = InTown();
		mem.Put<u32>(table, 0);
		EXPECT_EQ(mem.Read(GAME)[Valid], 1);
		EXPECT_EQ(PointOf(mem, P4_VIRTUES_AT), 0);
	}
}

TEST(Persona4, StaysInsideOfTheMemoryWithWildPointers)
{
	std::mt19937 random(4);
	constexpr u32 pointers[] = {ITEMS, PERSONAS, EXPLORED, PLAYER_AT, FIGHT, UNITS, AFFINITIES, DUNGEON, FIELD + 0x18, FIELD + 0x30, 0x762ea0,
		PLACE + 4, 0x5f51e0 + 8 * 4, BATTLE + 0x180, BATTLE + 0x29c, TURN + 0x30, FOES + 0xa64, FOES + 0xa6c, FIGHTERS + 0xa64, SHADOWS + 0x50, 0x8814ac,
		0x881480, MAP + 0xd0, LINK_TABLE + 4, DATE, OBSERVER, COVER, SLOTS, IN_USE, BATTLE + 0xdd4, DUNGEON_DATA + 0x1c};
	const GuestMemory scenes[] = {InTown(), InDungeon(), Fighting()};
	for (const GuestMemory& scene : scenes)
	{
		GuestMemory mem = scene;
		for (const u32 pointer : pointers)
		{
			u32 before;
			std::memcpy(&before, &mem.Bytes()[pointer], 4);
			for (const u32 value : {0xffffffffu, 0x01fffffcu, 0x01fff000u, 0x7ffffffcu, 0x80000000u, static_cast<u32>(random()) & 0x1fffffc})
			{
				mem.Put<u32>(pointer, value);
				(void)mem.Read(GAME);
				OwnDisplay display;
				display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false);
				display.PutBack(GAME, mem.Bytes());
			}
			mem.Put<u32>(pointer, before);
		}
		EXPECT_EQ(mem.Bytes(), scene.Bytes());
	}
}

// ---- The pictures ----

namespace
{
	enum : u32
	{
		CELLS_PART,
		PERSONAS_PART,
		SKILLS_PART,
		FOES_PART,
	};

	Collector FromMemory(const GuestMemory& mem, u32 part)
	{
		Collector out;
		std::vector<Snapshot> shots = TexturesInMemory(GAME, DISC_PART << (1 + part));
		CaptureMain(shots, mem.Bytes());
		PublishTextures(shots, out.Sink());
		return out;
	}

	float NumberAt(const Picture& picture, u32 row, u32 column)
	{
		const u32* at = &picture.pixels[row * picture.width + column * 2];
		return std::bit_cast<float>(at[0] << 16 | (at[1] & 0xffff));
	}

	std::string NameAt(const Picture& picture, u32 row)
	{
		std::string name;
		for (u32 i = 0; i < 21; i++)
			name += static_cast<char>(static_cast<u32>(NumberAt(picture, row, 3 + i / 3)) >> i % 3 * 8 & 0xff);
		return name.substr(0, name.find('\0'));
	}
} // namespace

TEST(Persona4, MakesAPictureOfTheCells)
{
	GuestMemory mem = InDungeon();
	Collector out = FromMemory(mem, CELLS_PART);
	ASSERT_EQ(out.pictures.size(), 1u);
	const Picture& cells = out.pictures[0];
	EXPECT_EQ(cells.name, "cells");
	EXPECT_EQ(cells.width, 32);
	EXPECT_EQ(cells.height, 25);
	EXPECT_EQ(NumberAt(cells, 0, 0), static_cast<float>(mem.Read(GAME)[Mapped]));
	EXPECT_EQ(NumberAt(cells, 0, 1), 0) << "no stairs";
	EXPECT_EQ(NumberAt(cells, 3, 3), 5);
	EXPECT_EQ(NumberAt(cells, 24, 15), 2);
	EXPECT_EQ(NumberAt(cells, 1, 0), 0);
	mem.Put<u16>(Cell(3, 2) + 0xa, 0xf0f5);
	EXPECT_EQ(NumberAt(FromMemory(mem, CELLS_PART).pictures.at(0), 3, 3), 5) << "the upper halves say something else";
	mem.Put<u32>(FIELD + 0x18, 0);
	EXPECT_TRUE(FromMemory(mem, CELLS_PART).pictures.empty());
}

TEST(Persona4, HasADoorWhereBothCellsHaveOne)
{
	constexpr u8 UP = 1, LEFT = 2, DOWN = 4, RIGHT = 8;
	const auto door = [](u32 x, u32 z, u8 here, u8 right, u8 below) {
		GuestMemory mem = InDungeon();
		mem.Put<u8>(Cell(x, z) + 0xb, here);
		mem.Put<u8>(Cell(x + 1, z) + 0xb, right);
		mem.Put<u8>(Cell(x, z + 1) + 0xb, below);
		return static_cast<u32>(NumberAt(FromMemory(mem, CELLS_PART).pictures.at(0), 1 + z, x)) >> 4;
	};
	EXPECT_EQ(door(5, 5, DOWN | RIGHT, LEFT, UP), u32(DOWN | RIGHT));
	EXPECT_EQ(door(5, 5, 15, LEFT, 15 - UP), RIGHT);
	EXPECT_EQ(door(5, 5, 15, 15 - LEFT, UP), DOWN);
	EXPECT_EQ(door(5, 5, UP | LEFT, 15, 15), 0u);
	EXPECT_EQ(door(5, 5, 0xf0, 0xff, 0xff), 0u) << "that he has opened it is not asked for";
	EXPECT_EQ(door(15, 5, 15, 15, 0), 0u) << "at the right edge";
	EXPECT_EQ(door(5, 23, 15, 0, 15), 0u) << "at the lower edge";
}

TEST(Persona4, KnowsWhereHeHasComeFrom)
{
	GuestMemory mem = InDungeon();
	mem.Put<u8>(Cell(3, 2) + 4, 6);
	EXPECT_EQ(NumberAt(FromMemory(mem, CELLS_PART).pictures.at(0), 3, 3), static_cast<float>(5 | P4_ENTRANCE));
}

TEST(Persona4, SaysWhereASlantLeads)
{
	// The ways of the four cells, from the upper left one on.
	constexpr struct
	{
		u8 shape, ways[4];
		P4Slant expected;
	} slants[] = {{8, {0xe, 6, 9, 0xb}, P4Slant::LeftDown}, {7, {0xc, 0xe, 0xb, 3}, P4Slant::LeftUp}, {7, {0xd, 6, 9, 7}, P4Slant::UpRight},
		{8, {0xc, 7, 0xd, 3}, P4Slant::UpLeft}};
	for (const auto& slant : slants)
	{
		GuestMemory mem = InDungeon();
		for (u32 i = 0; i < 4; i++)
		{
			const u32 cell = Cell(14 + i % 2, 22 + i / 2);
			mem.Put<u8>(cell + 1, i ? 0 : 1);
			mem.Put<u8>(cell + 4, slant.shape);
			mem.Put<u8>(cell + 0xa, slant.ways[i]);
			mem.Put<u8>(cell + 0xb, i ? 2 : 8);
		}
		const Collector out = FromMemory(mem, CELLS_PART);
		EXPECT_EQ(NumberAt(out.pictures.at(0), 23, 14), static_cast<float>(static_cast<u32>(slant.expected) << 8 | 0x80)) << "with its doors";
		for (const auto& [row, column] : {std::pair(23, 15), {24, 14}, {24, 15}})
			EXPECT_EQ(NumberAt(out.pictures.at(0), row, column), 0);
		mem.Put<u8>(Cell(14, 22) + 4, 9);
		EXPECT_EQ(NumberAt(FromMemory(mem, CELLS_PART).pictures.at(0), 23, 14), slant.ways[0] | 0x80) << "another shape";
	}
}

TEST(Persona4, FindsTheStairsInTheirRoom)
{
	const auto stairs = [](u32 left, u32 top, u32 x, u32 z, u8 part = 0x20) {
		GuestMemory mem = InDungeon();
		mem.Put<u8>(STAIRS, static_cast<u8>(left));
		mem.Put<u8>(STAIRS + 1, static_cast<u8>(top));
		mem.Put<u8>(Cell(x, z) + 1, part);
		const Collector out = FromMemory(mem, CELLS_PART);
		return std::pair(NumberAt(out.pictures.at(0), 0, 1), NumberAt(out.pictures.at(0), 0, 2));
	};
	EXPECT_EQ(stairs(9, 11, 9, 12), std::pair(10.f, 13.f));
	EXPECT_EQ(stairs(9, 11, 9, 11), std::pair(10.f, 12.f));
	EXPECT_EQ(stairs(10, 18, 11, 19, 0x21), std::pair(12.f, 20.f));
	EXPECT_EQ(stairs(10, 0, 11, 0), std::pair(12.f, 1.f));
	EXPECT_EQ(stairs(10, 18, 11, 19, 0x12), std::pair(0.f, 0.f)) << "another part of the piece";
	EXPECT_EQ(stairs(10, 18, 12, 18), std::pair(0.f, 0.f)) << "too far away";
	EXPECT_EQ(stairs(0, 0, 0, 0), std::pair(0.f, 0.f)) << "a floor without stairs";
	EXPECT_EQ(stairs(14, 22, 15, 23), std::pair(0.f, 0.f)) << "over the edge";
	EXPECT_EQ(stairs(255, 255, 0, 0), std::pair(0.f, 0.f));
}

TEST(Persona4, TakesTheNamesOutOfTheGamesTables)
{
	GuestMemory mem = InTown();
	EXPECT_TRUE(FromMemory(mem, PERSONAS_PART).pictures.empty()) << "they are not there yet";
	mem.Put<u32>(PERSONA_NAMES, NAMES);
	PutText(mem, NAMES + 0x20 * 17, "Sylph");
	PutText(mem, NAMES + 0xff * 17, "Sixteen letters!");
	mem.Put<u8>(PERSONA_TABLE + 0xff * 14 + 2, 21);
	const Picture personas = FromMemory(mem, PERSONAS_PART).pictures.at(0);
	EXPECT_EQ(personas.name, "personas");
	EXPECT_EQ(personas.height, 256);
	EXPECT_EQ(personas.width, 20);
	EXPECT_EQ(NameAt(personas, 0x20), "Sylph");
	EXPECT_EQ(NumberAt(personas, 0x20, 0), 15);
	EXPECT_EQ(NameAt(personas, 0xff), "Sixteen letters!");
	EXPECT_EQ(NumberAt(personas, 0xff, 0), 21);

	mem.Put<u32>(SKILL_NAMES, NAMES);
	mem.Put<u32>(SKILLS, SKILL_TABLE);
	PutText(mem, NAMES, "\x80");
	PutText(mem, NAMES + 0x79 * 19, "Cleave");
	mem.Put<u8>(SKILL_TABLE + 0x79 * 40 + 3, 1);
	mem.Put<u16>(SKILL_TABLE + 0x79 * 40 + 4, 0x105);
	const Picture skills = FromMemory(mem, SKILLS_PART).pictures.at(0);
	EXPECT_EQ(skills.name, "skills");
	EXPECT_EQ(skills.height, 0x240);
	EXPECT_EQ(NameAt(skills, 0), "?");
	EXPECT_EQ(NameAt(skills, 0x79), "Cleave");
	EXPECT_EQ(NumberAt(skills, 0x79, 0), 1);
	EXPECT_EQ(NumberAt(skills, 0x79, 1), 0x105);

	mem.Put<u32>(FOE_NAMES, NAMES);
	mem.Put<u32>(UNITS, UNIT_TABLE);
	PutText(mem, NAMES + 0x14f * 21, "Twenty letters at all");
	mem.Put<u8>(UNIT_TABLE + 0x14f * 60 + 2, 12);
	mem.Put<u16>(UNIT_TABLE + 0x14f * 60 + 4, 928);
	mem.Put<u16>(UNIT_TABLE + 0x14f * 60 + 6, 100);
	const Picture foes = FromMemory(mem, FOES_PART).pictures.at(0);
	EXPECT_EQ(foes.name, "foes");
	EXPECT_EQ(foes.height, 0x150);
	EXPECT_EQ(NameAt(foes, 0x14f), "Twenty letters at all");
	EXPECT_EQ(NumberAt(foes, 0x14f, 0), 12);
	EXPECT_EQ(NumberAt(foes, 0x14f, 1), 928);
	EXPECT_EQ(NumberAt(foes, 0x14f, 2), 100);
	for (const u32 wild : {0u, 0xffffff00u, 0x01ffff00u})
	{
		mem.Put<u32>(FOE_NAMES, wild);
		EXPECT_TRUE(FromMemory(mem, FOES_PART).pictures.empty());
		mem.Put<u32>(SKILLS, wild);
		EXPECT_TRUE(FromMemory(mem, SKILLS_PART).pictures.empty());
	}
}

// ---- The pictures on the disc ----

namespace
{
	constexpr u32 SECTOR = 2048, ARCHIVE = 100, ARCHIVE_HEADER = 3;
	using Files = std::map<std::string, std::vector<u8>>;

	/// A sector with the entries of a directory.
	void AddEntry(std::vector<u8>& directory, size_t& at, std::string_view name, u32 sector, u32 size)
	{
		directory[at] = static_cast<u8>((33 + name.size() + 1) & ~size_t(1));
		std::memcpy(&directory[at + 2], &sector, 4);
		std::memcpy(&directory[at + 10], &size, 4);
		directory[at + 32] = static_cast<u8>(name.size());
		std::copy(name.begin(), name.end(), directory.begin() + at + 33);
		at += directory[at];
	}

	void AddVolume(Disc& disc, u32 base, u32 root)
	{
		std::vector<u8>& volume = disc.Add(base + 16, SECTOR);
		std::copy_n("CD001", 5, volume.begin() + 1);
		size_t at = 156;
		AddEntry(volume, at, std::string_view("\0", 1), root, SECTOR);
	}

	/// The game's disc: one large file, in which the others are as on a disc of their own.
	Disc WithFiles(const Files& files)
	{
		Disc disc;
		constexpr u32 inside = ARCHIVE + ARCHIVE_HEADER;
		AddVolume(disc, 0, 20);
		AddVolume(disc, inside, 20);
		std::map<std::string, std::pair<u32, size_t>> folders{{"", {20, 0}}};
		disc.Add(inside + 20, SECTOR);
		u32 next = 21;
		for (const auto& [path, bytes] : files)
		{
			std::string folder;
			std::string_view rest = path;
			for (size_t slash; (slash = rest.find('/')) != std::string_view::npos; rest.remove_prefix(slash + 1))
			{
				const std::string name(rest.substr(0, slash)), deeper = folder + name + "/";
				if (!folders.contains(deeper))
				{
					folders[deeper] = {next, 0};
					disc.Add(inside + next, SECTOR);
					auto& [sector, at] = folders[folder];
					AddEntry(disc.At(inside + sector), at, name, next++, SECTOR);
				}
				folder = deeper;
			}
			auto& [sector, at] = folders[folder];
			AddEntry(disc.At(inside + sector), at, std::string(rest) + ";1", next, static_cast<u32>(bytes.size()));
			disc.Add(inside + next, bytes.size()) = bytes;
			next += static_cast<u32>(bytes.size() / SECTOR) + 1;
		}
		size_t at = 0;
		AddEntry(disc.Add(20, SECTOR), at, "DATA.CVM;1", ARCHIVE, (ARCHIVE_HEADER + next) * SECTOR);
		return disc;
	}

	std::vector<u8> PictureFile(const std::string& name, int width, int height, int depth)
	{
		std::vector<u8> file(0x40);
		std::copy_n("TMX0", 4, file.begin() + 8);
		file[0x12] = static_cast<u8>(width);
		file[0x13] = static_cast<u8>(width >> 8);
		file[0x14] = static_cast<u8>(height);
		file[0x15] = static_cast<u8>(height >> 8);
		file[0x16] = depth == 8 ? 0x13 : 0x14;
		std::copy(name.begin(), name.end(), file.begin() + 0x24);
		for (const std::vector<u8>& part : {LinearPalette(depth), LinearPixels(width, height, depth)})
			file.insert(file.end(), part.begin(), part.end());
		return file;
	}

	std::vector<u8> Many(std::initializer_list<const char*> names)
	{
		std::vector<u8> all(0x30);
		for (const char* name : names)
		{
			const std::vector<u8> one = PictureFile(name, 16, 8, 4);
			all.insert(all.end(), one.begin(), one.end());
			all.resize((all.size() + 15) & ~size_t(15));
		}
		return all;
	}

	constexpr u32 LETTER_BYTES = 512, LETTERS = 96, FONT_HEAD = 0x60 + 8 + 100 + 100 * 4;
	u8 LetterByte(u32 at) { return static_cast<u8>(at * 7 + at / 512); }

	/// The lettering, packed with a tree in which every byte takes eight bits.
	std::vector<u8> Font()
	{
		std::vector<u8> file(FONT_HEAD);
		file[0xe] = file[0x60] = 100;
		constexpr u32 LEAVES = 255, NODES = 511;
		std::vector<u8> tree(NODES * 6), packed;
		for (u32 i = 0; i < NODES; i++)
		{
			const u16 next[2] = {static_cast<u16>(i < LEAVES ? 2 * i + 1 : 0), static_cast<u16>(i < LEAVES ? 2 * i + 2 : i - LEAVES)};
			std::memcpy(&tree[i * 6 + 2], next, 4);
		}
		for (u32 i = 0; i < 100 * LETTER_BYTES; i++)
		{
			u8 bits = 0;
			u32 node = LEAVES + LetterByte(i);
			for (int bit = 7; bit >= 0; bit--, node = (node - 1) / 2)
				bits |= static_cast<u8>((node % 2 ? 0 : 1) << bit);
			packed.push_back(bits);
		}
		const u32 head[8] = {32, static_cast<u32>(tree.size()), static_cast<u32>(packed.size()), 0, LETTER_BYTES, 100, 400, 100 * LETTER_BYTES};
		const u8* p = reinterpret_cast<const u8*>(head);
		file.insert(file.end(), p, p + sizeof(head));
		file.insert(file.end(), tree.begin(), tree.end());
		file.resize(file.size() + 400);
		file.insert(file.end(), packed.begin(), packed.end());
		return file;
	}

	Files GameFiles()
	{
		static const Files files = [] {
			Files all{{"INIT/CAMP.BIN", Many({"C_top_99", "C_top_01", "C_top_05", "C_top_06", "C_top_10", "C_top_12", "C_top_22", "fld_01", "fld_03",
											"fld_04", "fld_icon_01", "fld_icon_02", "fld_icon_03", "fld_icon_04", "fld_icon_05"})},
				{"SMAP/FLD_MAP_01.SPR", Many({"fld_map_04", "fld_map_02"})}, {"FONT/FONT0.FNT", Font()},
				{"CARD/PERSONA/I_PRC020.TMX", PictureFile("persona", 512, 512, 8)}};
			for (const int who : {1, 2, 3, 4, 6, 7, 8})
				all["CAMP/PARTY/FLD_KAO0" + std::to_string(who) + ".SPR"] = Many({("fld_kao0" + std::to_string(who)).c_str()});
			for (int i = 0; i < 21; i++)
			{
				char name[32];
				std::snprintf(name, sizeof(name), "CAMP/COMMU/CARD/C_CARD%02X.TMX", i);
				all[name] = PictureFile("card", 8 + i, 4, 8);
			}
			return all;
		}();
		return files;
	}

	const Picture* Find(const Collector& out, std::string_view name)
	{
		const auto it = std::ranges::find(out.pictures, name, &Picture::name);
		return it == out.pictures.end() ? nullptr : &*it;
	}
} // namespace

TEST(Persona4, FindsItsPicturesOnTheDisc)
{
	Disc disc = WithFiles(GameFiles());
	Collector out;
	EXPECT_TRUE(PublishDisc(GAME, disc.Reader(), out.Sink(), 0x20));
	ASSERT_TRUE(Find(out, "persona"));
	ExpectMadeUpPicture(*Find(out, "persona"), 512, 512, 8);
	for (const char* name : {"words", "signs", "titles", "arcana", "virtues", "star", "days", "times", "ring", "weather0", "weather4", "symbols",
			 "ground", "face1", "face4", "face6", "face8"})
	{
		ASSERT_TRUE(Find(out, name)) << name;
		ExpectMadeUpPicture(*Find(out, name), 16, 8, 4);
	}
	ASSERT_TRUE(Find(out, "card1") && Find(out, "card21"));
	EXPECT_EQ(Find(out, "card1")->width, 8);
	EXPECT_EQ(Find(out, "card21")->width, 28) << "the names of the files count in hexadecimal";
	EXPECT_EQ(out.pictures.size(), 1 + 14 + 2 + 1 + 7 + 21u);

	Collector other;
	EXPECT_TRUE(PublishDisc(GAME, disc.Reader(), other.Sink(), -1)) << "without a persona";
	EXPECT_EQ(other.pictures.size(), out.pictures.size() - 1);
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), other.Sink(), 0x21)) << "there is no picture of this one";
	Collector few;
	few.limit = 3;
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), few.Sink(), 0x20));
	EXPECT_EQ(few.pictures.size(), 3u) << "nobody wants the rest";
}

TEST(Persona4, UnpacksTheLettering)
{
	Disc disc = WithFiles(GameFiles());
	Collector out;
	EXPECT_TRUE(PublishDisc(GAME, disc.Reader(), out.Sink(), -1));
	const Picture* letters = Find(out, "letters");
	ASSERT_TRUE(letters);
	ASSERT_EQ(letters->width, 1024);
	ASSERT_EQ(letters->height, 96);
	for (u32 letter = 0; letter < LETTERS; letter++)
	{
		for (u32 i = 0; i < 1024; i++)
		{
			const u32 light = LetterByte(letter * LETTER_BYTES + i / 2) >> i % 2 * 4 & 15;
			ASSERT_EQ(letters->pixels[(letter / 32 * 32 + i / 32) * 1024 + letter % 32 * 32 + i % 32], (light > 1 ? light * 17 : 0) << 24 | 0xffffff)
			    << letter << " " << i;
		}
	}
}

TEST(Persona4, StaysInsideOfDamagedFiles)
{
	const auto result = [](Files files) {
		Disc disc = WithFiles(files);
		Collector out;
		const SectorReader read = [reader = disc.Reader()](u32 sector, std::span<u8> dest) {
			EXPECT_LE(dest.size(), 1u << 20);
			return reader(sector, dest);
		};
		return PublishDisc(GAME, read, out.Sink(), 0x20);
	};
	EXPECT_TRUE(result(GameFiles()));
	for (const auto& [path, bytes] : GameFiles())
	{
		Files files = GameFiles();
		files.erase(path);
		EXPECT_FALSE(result(files)) << "without " << path;
		files[path] = std::vector<u8>(bytes.begin(), bytes.begin() + 0x50);
		EXPECT_FALSE(result(files)) << "the start of " << path;
		files[path] = std::vector<u8>((1 << 20) + 1);
		EXPECT_FALSE(result(files)) << "too large: " << path;
	}
	const auto changed = [&](const char* path, size_t at, std::initializer_list<u8> values) {
		Files files = GameFiles();
		std::copy(values.begin(), values.end(), files[path].begin() + at);
		return result(files);
	};
	constexpr const char* PERSONA = "CARD/PERSONA/I_PRC020.TMX";
	EXPECT_FALSE(changed(PERSONA, 0x12, {0, 0}));
	EXPECT_FALSE(changed(PERSONA, 0x14, {0, 0}));
	const auto with = [&](const char* path, const std::vector<u8>& bytes) {
		Files files = GameFiles();
		files[path] = bytes;
		return result(files);
	};
	EXPECT_TRUE(with(PERSONA, PictureFile("persona", 512, 4, 8)));
	EXPECT_FALSE(with(PERSONA, PictureFile("persona", 520, 4, 8))) << "wider than any";
	EXPECT_FALSE(with(PERSONA, PictureFile("persona", 4, 520, 8))) << "higher than any";
	EXPECT_FALSE(changed(PERSONA, 0x16, {0})) << "a form without a palette";
	EXPECT_FALSE(changed("CAMP/COMMU/CARD/C_CARD00.TMX", 0x12, {9})) << "it ends too early";
	constexpr const char* FONT = "FONT/FONT0.FNT";
	for (const u32 at : {0x60u, 0x62u, FONT_HEAD, FONT_HEAD + 4, FONT_HEAD + 6, FONT_HEAD + 8, FONT_HEAD + 10, FONT_HEAD + 16, FONT_HEAD + 24, FONT_HEAD + 26})
		EXPECT_FALSE(changed(FONT, at, {0xff, 0xff})) << at;
	const std::vector<u8> font = Font();
	EXPECT_FALSE(with(FONT, {font.begin(), font.begin() + FONT_HEAD + 10})) << "it ends in the head of the packed letters";
	EXPECT_FALSE(changed(FONT, FONT_HEAD + 4, {5, 0})) << "no tree";
	EXPECT_FALSE(changed(FONT, FONT_HEAD + 32 + 2, {0xff, 0x01})) << "a branch behind the tree";
	EXPECT_FALSE(changed(FONT, FONT_HEAD + 8, {0, 0x10})) << "too few letters";
	Collector out;
	EXPECT_FALSE(PublishDisc(GAME, Disc().Reader(), out.Sink(), 0x20)) << "no disc";
	Disc shorter = WithFiles(GameFiles());
	const u32 size = (ARCHIVE_HEADER + 17) * SECTOR;
	std::memcpy(&shorter.At(20)[10], &size, 4);
	EXPECT_FALSE(PublishDisc(GAME, shorter.Reader(), out.Sink(), 0x20)) << "the files are behind its end";
	EXPECT_TRUE(out.pictures.empty());
}

// ---- The game's own gauges ----

namespace
{
	constexpr u32 NOTHING = 0x21b1e0, FAR_BELOW = 0x447a0000, MAP_SHOWN = 0x76464c;

	void HideDate(GuestMemory& mem)
	{
		for (u32 part = 0; part < 5; part++)
		{
			mem.Put<u32>(DATE_DATA + 0x20 + part * 0x30 + 4, FAR_BELOW);
			mem.Put<u32>(DATE_DATA + 0x20 + part * 0x30 + 0xc, FAR_BELOW);
		}
	}
} // namespace

TEST(Persona4, ItsGaugesLeaveTheScreen)
{
	constexpr u32 all = Bit(Item::Party) | Bit(Item::Clock) | Bit(Item::Map);
	const auto expect_hidden = [](const GuestMemory& before, u32 items, const GuestMemory& after) {
		ExpectTheReaderDoesNotNotice(GAME, before.Bytes());
		std::vector<u8> memory = before.Bytes();
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, memory, items, false));
		EXPECT_EQ(memory, after.Bytes());
		EXPECT_FALSE(display.Update(GAME, memory, items, false));
		EXPECT_TRUE(display.Update(GAME, memory, 0, false));
		EXPECT_EQ(memory, before.Bytes());
		memory = after.Bytes();
		EXPECT_TRUE(AfterLoading().Update(GAME, memory, 0, false)) << "saved without them";
		EXPECT_EQ(memory, before.Bytes());
	};
	GuestMemory expected = InTown();
	HideDate(expected);
	expect_hidden(InTown(), all, expected);

	expected = InDungeon();
	HideDate(expected);
	expect_hidden(InDungeon(), Bit(Item::Clock), expected);
	expected.Put<u32>(PARTY_DATA + 0xb8, NOTHING);
	expect_hidden(InDungeon(), Bit(Item::Party) | Bit(Item::Clock), expected);
	expected.Put<u32>(MAP_SHOWN, 0);
	expect_hidden(InDungeon(), all, expected);

	expected = Fighting();
	HideDate(expected);
	expected.Put<u32>(PARTY_DATA + 0xb8, NOTHING);
	expected.Put<u32>(DISPLAY_DATA + 0x824, NOTHING);
	expect_hidden(Fighting(), all, expected);
}

TEST(Persona4, TheMapThatThePlayerOpensStays)
{
	constexpr u32 all = Bit(Item::Party) | Bit(Item::Clock) | Bit(Item::Map);
	GuestMemory mem = InDungeon();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), all, false));
	const std::vector<u8> before = mem.Bytes();
	mem.Put<u32>(PLATE + 4, 1);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), all, false));
	u32 shown;
	std::memcpy(&shown, &mem.Bytes()[MAP_SHOWN], 4);
	EXPECT_EQ(shown, 1u);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), all, false));
	mem.Put<u32>(PLATE + 4, 0);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), all, false));
	EXPECT_EQ(mem.Bytes(), before) << "and leaves when he closes it";
}

TEST(Persona4, ItsGaugesComeBackWhereTheyAreNotFound)
{
	ExpectItemsComeBackWithout(GAME, InTown().Bytes(), DATE, 0);
	ExpectItemsComeBackWithout(GAME, InDungeon().Bytes(), OBSERVER, 0);
	for (const u32 pointer : {DATE, DUNGEON, FIELD + 0x18, FIELD + 0x30, DUNGEON_DATA + 0x1c})
	{
		GuestMemory mem = InDungeon();
		OwnDisplay display;
		ASSERT_TRUE(display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false));
		mem.Put<u32>(pointer, 0);
		display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false);
		display.Update(GAME, mem.Bytes(), 0, false);
		GuestMemory expected = InDungeon();
		expected.Put<u32>(pointer, 0);
		EXPECT_EQ(mem.Bytes(), expected.Bytes()) << std::hex << pointer;
	}
	for (const u32 pointer : {FIGHT, BATTLE + 0xdd4})
	{
		GuestMemory mem = Fighting();
		OwnDisplay display;
		ASSERT_TRUE(display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false));
		mem.Put<u32>(pointer, 0);
		display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false);
		display.Update(GAME, mem.Bytes(), 0, false);
		GuestMemory expected = Fighting();
		expected.Put<u32>(pointer, 0);
		EXPECT_EQ(mem.Bytes(), expected.Bytes()) << std::hex << pointer;
	}
}

TEST(Persona4, ItsGaugesAreLeftAloneWhenTheyLookDifferent)
{
	// What the game has put elsewhere, and other functions that draw.
	GuestMemory mem = Fighting();
	mem.Put<u32>(FIELD + 0x18, PutTask(mem, 5, "YazySMapDraw", MAP));
	mem.Put<u32>(DATE_DATA + 0x20 + 4, 0x41200000);
	mem.Put<u32>(PARTY_DATA + 0xb8, 0x363544);
	mem.Put<u32>(DISPLAY_DATA + 0x824, 0);
	mem.Put<u32>(MAP_SHOWN, 2);
	const std::vector<u8> before = mem.Bytes();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false));
	GuestMemory expected = InTown();
	expected.Bytes() = before;
	HideDate(expected);
	expected.Put<u32>(DATE_DATA + 0x20 + 4, 0x41200000);
	EXPECT_EQ(mem.Bytes(), expected.Bytes());
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), before);
}

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "panels/DigitalDevilSaga2/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <bit>
#include <random>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::DigitalDevilSaga2;

	// The program's own addresses.
	constexpr u32 SAVED = 0x435dd0, FIELD = 0x389770, AREA_NAMES = 0x39a1d0, FLOOR_NAMES = 0x3a25a8, LEVELS = 0x3d845c, MANTRA_TABLE = 0x401320;
	constexpr u32 GRIDS = 0x389170, FIRST_ROWS = 0x3899f0, GROUPS_AT = 0x387ce0, MAP_GROUPS = 0x436270, FIGHT = 0x4366e4;
	constexpr u32 SKILL_TABLE = 0x435e20, EFFECTS = 0x435e2c, SKILL_NAMES = 0x435e64, MANTRA_NAMES = 0x435e50, NOISE_TASK = 0x437200;

	// Where this test puts what the program finds through pointers.
	constexpr u32 S = 0x01100000, GROUPS = 0x01200000, MOVED = 0x01201000, TASKS = 0x00fe0000;
	constexpr u32 BATTLE = 0x01210000, TURN = 0x01211000, FIGHTERS = 0x01220000, SKILLS = 0x01230000, EFFECT_TABLE = 0x01240000, NAMES = 0x01250000;

	constexpr u32 TURNS = 0x01212000, DRAWS = 0x30, NOTHING = 0x1200e0;
	constexpr u32 DISPLAY = 0x01214000, PICTURES = 0x01270000, PICTURE_LIST = 0x01271000;

	constexpr u32 AREA = 26, OTHER_AREA = 25, SLOT = 3, PART = 2;

	void PutText(GuestMemory& mem, u32 at, std::string_view text)
	{
		std::copy(text.begin(), text.end(), mem.Bytes().begin() + at);
		mem.Put<u8>(at + static_cast<u32>(text.size()), 0);
	}

	u32 PutTask(GuestMemory& mem, u32 number, std::string_view name, u32 runs, u32 data = 0)
	{
		const u32 task = TASKS + number * 0x80;
		PutText(mem, task, name);
		mem.Put<u32>(task + 0x30, runs);
		mem.Put<u32>(task + 0x38, data);
		return task;
	}

	u32 Unit(u32 place) { return S + 0xa60 + place * 0x1c4; }

	void PutUnit(GuestMemory& mem, u32 unit, u32 flags, u32 who, u32 level, u32 health, u32 most_health, u32 magic, u32 most_magic)
	{
		mem.Put<u16>(unit, static_cast<u16>(flags));
		mem.Put<u16>(unit + 4, static_cast<u16>(who));
		mem.Put<u16>(unit + 6, static_cast<u16>(health));
		mem.Put<u16>(unit + 8, static_cast<u16>(most_health));
		mem.Put<u16>(unit + 0xa, static_cast<u16>(magic));
		mem.Put<u16>(unit + 0xc, static_cast<u16>(most_magic));
		mem.Put<u16>(unit + 0x14, static_cast<u16>(level));
	}

	void PutGrid(GuestMemory& mem, u32 number, u32 area, u32 floor, float x, float z, u32 columns, u32 rows, u32 cell)
	{
		const u32 at = GRIDS + number * 16;
		mem.Put<s16>(at, static_cast<s16>(area));
		mem.Put<s16>(at + 2, static_cast<s16>(floor));
		mem.Put<float>(at + 4, x);
		mem.Put<float>(at + 8, z);
		mem.Put<u8>(at + 12, static_cast<u8>(columns));
		mem.Put<u8>(at + 13, static_cast<u8>(rows));
		mem.Put<s16>(at + 14, static_cast<s16>(cell));
	}

	void PutFloorName(GuestMemory& mem, u32 number, u32 area, u32 floor, std::string_view name)
	{
		const u32 at = FLOOR_NAMES + number * 28;
		mem.Put<u16>(at, static_cast<u16>(area));
		mem.Put<u16>(at + 2, static_cast<u16>(floor));
		PutText(mem, at + 4, name);
	}

	/// In an area without a map: Gale and Sera, who fight, and Cielo, who does not.
	GuestMemory InPlace()
	{
		GuestMemory mem;
		mem.Put<u32>(SAVED, S);
		mem.Put<s32>(S + 0x3c, 492611);
		mem.Put<u32>(0x435f8c, 4);
		mem.Put<u8>(S + 0xa40, 3);
		mem.Put<u8>(S + 0xa41, 13);
		PutUnit(mem, Unit(0), 0x9005, 6, 43, 306, 320, 234, 360);
		PutUnit(mem, Unit(1), 0x9007, 5, 44, 334, 334, 292, 356);
		PutUnit(mem, Unit(3), 0x9007, 2, 43, 0, 322, 287, 384);
		mem.Put<u32>(Unit(1) + 0x10, 186211);
		mem.Put<u8>(Unit(1) + 0x55, 55);
		mem.Put<u32>(S + 0x17210 + 5 * 0x580 + 55 * 8, 1234);
		for (u32 level = 0; level < 100; level++)
		{
			mem.Put<u32>(LEVELS + 5 * 400 + level * 4, level * 200);
			mem.Put<u32>(LEVELS + 6 * 400 + level * 4, level);
		}
		mem.Put<u32>(FIELD + 0x10, 4);
		mem.Put<u32>(FIELD + 0x14, PART);
		mem.Put<u32>(FIELD + 0xc0, 1);
		mem.Put<u32>(FIELD + 0xcc, 1);
		PutText(mem, AREA_NAMES + 4 * 24, "Underground City");
		PutText(mem, AREA_NAMES + AREA * 24, "Twenty-three letters...");
		PutFloorName(mem, 0, 4, 1, "Alley");
		PutFloorName(mem, 1, OTHER_AREA, 3, "B13");
		PutFloorName(mem, 2, AREA, 2, "B27");
		PutFloorName(mem, 3, AREA, 3, "Twenty-three letters...");
		mem.Put<u32>(NOISE_TASK, PutTask(mem, 0, "moon", 0x243430));
		return mem;
	}

	/// In an area with two floors, on the upper one of which two cells and one part have been seen.
	GuestMemory InDungeon()
	{
		GuestMemory mem = InPlace();
		mem.Put<u32>(FIELD + 0x10, AREA);
		mem.Put<u32>(FIELD + 0xc0, 3);
		mem.Put<float>(FIELD + 0x14c, -2070);
		mem.Put<float>(FIELD + 0x154, -50);
		mem.Put<float>(FIELD + 0x64, 90.0457f);
		mem.Put<float>(FIELD + 0x170, -90.4f);
		mem.Put<u32>(GROUPS_AT + AREA * 4, SLOT);
		mem.Put<u32>(FIRST_ROWS + AREA * 4, 50);
		PutGrid(mem, 0, OTHER_AREA, 1, 0, 0, 8, 50, 500);
		PutGrid(mem, 1, AREA, 2, -3950, 24800, 16, 20, 500);
		PutGrid(mem, 2, AREA, 3, -4950, 25050, 80, 26, 500);
		mem.Put<u32>(MAP_GROUPS, GROUPS);
		mem.Put<u32>(MAP_GROUPS + 4, 57);
		mem.Put<u32>(GROUPS + PART * 20 + 16, MOVED);
		mem.Put<float>(MOVED, -1900);
		mem.Put<float>(MOVED + 8, 17600);
		mem.Put<u64>(S + 0xfcd0 + (SLOT * 64 + PART) * 8, 0x8000000100020005);
		const u32 rows = S + 0x11130 + 50 * 10;
		mem.Put<u16>(rows + 20 * 10, 0x0006);
		mem.Put<u16>(rows + 45 * 10 + 8, 0x8000);
		return mem;
	}

	/// The fighters are in a list: an enemy, and Sera and Gale with their own HP.
	GuestMemory Fighting()
	{
		GuestMemory mem = InDungeon();
		mem.Put<u32>(FIELD + 0x10, 201);
		mem.Put<u32>(FIGHT, BATTLE);
		mem.Put<u32>(BATTLE + 0x218, 0x1703d7);
		mem.Put<u32>(0x436804, PICTURES);
		mem.Put<u32>(PICTURES + 0x18, PICTURES + 0x20);
		mem.Put<u32>(PICTURES + 0x20 + 8, 62);
		mem.Put<u32>(PICTURES + 0x20 + 0x10, PICTURE_LIST);
		mem.Put<u32>(0x4367f4, DISPLAY);
		mem.Put<u32>(DISPLAY + 0x38, 2);
		mem.Put<u32>(BATTLE + 0x24c, FIGHTERS);
		constexpr struct
		{
			u32 flags, place;
		} fighters[] = {{0x8050f, 6}, {0x8130f, 3}, {0x8130f, 1}};
		for (u32 i = 0; i < 3; i++)
		{
			const u32 fighter = FIGHTERS + i * 0x400;
			mem.Put<u32>(fighter + 0x110, fighters[i].flags);
			mem.Put<u8>(fighter + 0x2e4, static_cast<u8>(fighters[i].place));
			mem.Put<u32>(fighter + 0x364, i < 2 ? fighter + 0x400 : 0);
		}
		PutUnit(mem, FIGHTERS + 0x120, 0x23, 62, 39, 280, 280, 264, 264);
		PutUnit(mem, FIGHTERS + 0x400 + 0x120, 0x9007, 2, 43, 111, 322, 22, 384);
		PutUnit(mem, FIGHTERS + 0x800 + 0x120, 0x9007, 5, 44, 300, 334, 280, 356);
		mem.Put<u32>(BATTLE + 0x184, TURN);
		mem.Put<u32>(TURN + 0x18, FIGHTERS + 0x800);
		// Gale is first, then the enemy's list has an entry of its own, and Sera is last.
		for (u32 i = 0; i < 3; i++)
			mem.Put<u32>(BATTLE + 0x318 + i * 4, TURNS + i * 0x200);
		mem.Put<u32>(TURNS + 0x18, FIGHTERS + 0x800);
		mem.Put<u32>(TURNS + 0x400 + 0x18, FIGHTERS + 0x400);
		// One icon is whole, one is half and one is gone.
		constexpr u8 icons[3][2] = {{1, 50}, {1, 100}, {0, 100}};
		for (u32 i = 0; i < 3; i++)
		{
			mem.Put<u8>(BATTLE + 0x480 + i * 8, icons[i][0]);
			mem.Put<u8>(BATTLE + 0x480 + i * 8 + 1, icons[i][1]);
		}
		constexpr const char* tasks[] = {"btl_panel__", "bpnl_autop_nm", "bpnl_stwr_nm", "btl_panel_command"};
		for (u32 i = 0; i < 4; i++)
			mem.Put<u32>(PutTask(mem, 1 + i, tasks[i], i == 2 ? 0x1c1f10 : 0x1ca490) + 0x3c, i < 3 ? TASKS + (2 + i) * 0x80 : 0);
		mem.Put<u32>(BATTLE + 0x2d8, TASKS + 0x80);
		mem.Put<u32>(SKILL_TABLE, SKILLS);
		mem.Put<u32>(EFFECTS, EFFECT_TABLE);
		mem.Put<float>(EFFECT_TABLE + 0x1a0, 0.75f);
		mem.Put<float>(EFFECT_TABLE + 0x1a8, 0.5f);
		constexpr struct
		{
			u16 number;
			u8 takes;
			u16 cost, more;
		} skills[] = {{564, 0, 0x20, 0}, {160, 2, 3, 0}, {224, 1, 5, 0}, {21, 2, 15, 0}, {40, 1, 10, 7}};
		for (u32 i = 0; i < 5; i++)
		{
			mem.Put<u16>(FIGHTERS + 0x800 + 0x120 + 0x22 + i * 2, skills[i].number);
			const u32 at = SKILLS + skills[i].number * 0x38;
			mem.Put<u8>(at + 3, skills[i].takes);
			mem.Put<u16>(at + 4, skills[i].cost);
			mem.Put<u16>(at + 6, skills[i].more);
		}
		return mem;
	}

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

	std::string TextOf(const Frame& f, u32 at, u32 size)
	{
		const char* text = reinterpret_cast<const char*>(&f[Points + at]);
		return std::string(text, strnlen(text, size * 4));
	}
	std::string AreaOf(const Frame& f) { return TextOf(f, DDS2_AREA_AT, DDS2_AREA_SIZE); }
	std::string NameOf(const Frame& f) { return TextOf(f, DDS2_NAME_AT, DDS2_NAME_SIZE); }
	const s32* MemberOf(const Frame& f, u32 i) { return &f[Points + i * DDS2_MEMBER_SIZE]; }
} // namespace

// ---- The party ----

TEST(DigitalDevilSaga2, ReadsThePartyWithThoseWhoFightFirst)
{
	const Frame f = InPlace().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[SagaPlace], DDS2_PLACE);
	ASSERT_EQ(f[Members], 3);
	constexpr struct
	{
		s32 who, level, health, most_health, magic, most_magic, fights;
	} expected[] = {{5, 44, 334, 334, 292, 356, 1}, {2, 43, 0, 322, 287, 384, 1}, {6, 43, 306, 320, 234, 360, 0}};
	for (u32 i = 0; i < 3; i++)
	{
		const s32* member = MemberOf(f, i);
		EXPECT_EQ(member[DDS2_HEALTH], expected[i].health << 16 | expected[i].most_health);
		EXPECT_EQ(member[DDS2_MAGIC], expected[i].magic << 16 | expected[i].most_magic);
		EXPECT_EQ(member[DDS2_STATES],
			expected[i].who << DDS2_WHO_SHIFT | expected[i].level << DDS2_LEVEL_SHIFT | expected[i].fights * DDS2_FIGHTS);
	}
	EXPECT_EQ(MemberOf(f, 3)[DDS2_STATES], 0);
	EXPECT_EQ(f[Money], 492611);
	EXPECT_EQ(f[SolarNoise], 13);
	EXPECT_EQ(f[Selected], -1);
}

TEST(DigitalDevilSaga2, KnowsWhatTheyLearn)
{
	GuestMemory mem = InPlace();
	// 200 for each level and more with each: 44 levels have taken 198000 karma.
	const auto of_gale = [&](u32 what) {
		const Frame f = mem.Read(GAME);
		return MemberOf(f, 0)[what];
	};
	EXPECT_EQ(of_gale(DDS2_MISSING), 198000 - 186211);
	EXPECT_EQ(of_gale(DDS2_MANTRA), 55);
	EXPECT_EQ(of_gale(DDS2_ATMA), 1234);
	mem.Put<u32>(Unit(1) + 0x10, 198001);
	EXPECT_EQ(of_gale(DDS2_MISSING), 0) << "he has it already";
	mem.Put<u32>(Unit(1) + 0x10, 0);
	mem.Put<u16>(Unit(1) + 0x14, 98);
	EXPECT_EQ(of_gale(DDS2_MISSING), 98 * 99 * 100);
	mem.Put<u16>(Unit(1) + 0x14, 99);
	EXPECT_EQ(of_gale(DDS2_MISSING), 0) << "there is no level after this one";
	mem.Put<u8>(Unit(1) + 0x55, 175);
	mem.Put<u32>(S + 0x17210 + 5 * 0x580 + 175 * 8, 77);
	EXPECT_EQ(of_gale(DDS2_MANTRA), 175);
	EXPECT_EQ(of_gale(DDS2_ATMA), 77);
	mem.Put<u8>(Unit(1) + 0x55, 176);
	EXPECT_EQ(of_gale(DDS2_MANTRA), 0) << "there is no such mantra";
	EXPECT_EQ(of_gale(DDS2_ATMA), 0);
	mem.Put<u8>(Unit(1) + 0x55, 0);
	mem.Put<u32>(S + 0x17210 + 5 * 0x580, 78);
	EXPECT_EQ(of_gale(DDS2_ATMA), 0) << "he learns nothing";
}

TEST(DigitalDevilSaga2, RefusesWhatCannotBeOneOfTheParty)
{
	const GuestMemory good = InPlace();
	constexpr struct
	{
		u32 at;
		u16 value;
	} wrong[] = {{4, 0}, {4, 10}, {6, 1000}, {8, 0}, {8, 1000}, {0xa, 1000}, {0xc, 1000}, {0x14, 0}, {0x14, 100}};
	for (const auto& w : wrong)
		ExpectRejected<u16>(good, GAME, Unit(1) + w.at, w.value, "a value of Gale");
	ExpectRejected<u16>(good, GAME, Unit(0) + 4, 0, "of one who does not fight");
	GuestMemory mem = good;
	for (const u32 place : {0, 1, 3})
		mem.Put<u16>(Unit(place), 2);
	ExpectInvalid(mem, GAME, "nobody is there");
	mem = good;
	mem.Put<u16>(Unit(1) + 0xc, 0);
	mem.Put<u16>(Unit(1) + 0xa, 0);
	mem.Put<u16>(Unit(1) + 4, 9);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1) << "somebody without MP";
	for (u32 place = 0; place < 5; place++)
		PutUnit(mem, Unit(place), 1, 1, 99, 999, 999, 999, 999);
	EXPECT_EQ(mem.Read(GAME)[Members], 5);
}

TEST(DigitalDevilSaga2, HasNoPageWithoutTheGamesOwnDisplay)
{
	const GuestMemory good = InPlace();
	ExpectRejected<u8>(good, GAME, S + 0xa40, 1, "in a talk or a film");
	for (const u32 state : {2, 5})
		ExpectRejected<u32>(good, GAME, 0x435f8c, state, "before the place is there and when he leaves");
	for (const u32 wild : {0u, 0x02000000u, 0x01fffff0u, 0xffffffffu})
		ExpectRejected<u32>(good, GAME, SAVED, wild, "no saved data");
	ExpectRejected<u32>(Fighting(), GAME, BATTLE + 0x218, 0x1701d7, "before the fight's own display and after it");
	ExpectRejected<u32>(Fighting(), GAME, DISPLAY + 0x38, 1, "the game takes it away");
	ExpectRejected<u32>(Fighting(), GAME, 0x4367f4, 0, "there is no display");
	ExpectRejected<u32>(good, GAME, FIGHT, BATTLE, "a fight that has just begun");
	GuestMemory mem = Fighting();
	mem.Put<u8>(S + 0xa40, 1);
	mem.Put<u32>(0x435f8c, 0);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1) << "a fight needs no solar noise and no place";
}

TEST(DigitalDevilSaga2, KeepsItsPageInTheGamesMenu)
{
	GuestMemory mem = InDungeon();
	mem.Put<u8>(S + 0xa40, 1);
	for (const auto& [state, still, page] : {std::tuple(4, 1, 1), {4, 0, 0}, {4, 3, 0}, {4, 2, 0}, {5, 1, 0}, {0, 1, 0}})
	{
		mem.Put<u32>(0x435f8c, state);
		mem.Put<u32>(0x435f88, still);
		EXPECT_EQ(mem.Read(GAME)[Valid], page) << state << " " << still;
	}
}

TEST(DigitalDevilSaga2, KeepsMoneyAndNoiseWithinWhatTheyCanBe)
{
	GuestMemory mem = InPlace();
	for (const auto& [value, expected] : {std::pair(-1, 0), {10000000, 9999999}, {9999999, 9999999}, {0, 0}})
	{
		mem.Put<s32>(S + 0x3c, value);
		EXPECT_EQ(mem.Read(GAME)[Money], expected);
	}
	mem.Put<u8>(S + 0xa41, 16);
	EXPECT_EQ(mem.Read(GAME)[SolarNoise], 0);
	mem.Put<u8>(S + 0xa41, 15);
	EXPECT_EQ(mem.Read(GAME)[SolarNoise], 15);
}

// ---- The place ----

TEST(DigitalDevilSaga2, SaysWhereHeIs)
{
	GuestMemory mem = InPlace();
	EXPECT_EQ(AreaOf(mem.Read(GAME)), "Underground City");
	EXPECT_EQ(NameOf(mem.Read(GAME)), "Alley");
	EXPECT_EQ(mem.Read(GAME)[Scene], 0) << "there is no map";
	mem.Put<u32>(FIELD + 0xc0, 2);
	EXPECT_EQ(NameOf(mem.Read(GAME)), "") << "a part without a name";
	mem.Put<u32>(FIELD + 0x10, AREA);
	EXPECT_EQ(AreaOf(mem.Read(GAME)), "Twenty-three letters...");
	EXPECT_EQ(NameOf(mem.Read(GAME)), "B27");
	mem.Put<u32>(FIELD + 0xc0, 3);
	EXPECT_EQ(NameOf(mem.Read(GAME)), "Twenty-three letters...");
	mem.Put<u8>(FLOOR_NAMES + 3 * 28 + 4 + 3, 0x82);
	EXPECT_EQ(NameOf(mem.Read(GAME)), "Twe") << "up to what is no letter";
	PutText(mem, AREA_NAMES + 41 * 24, "Behind the last one");
	for (const u32 area : {41u, 0xffffffffu})
	{
		mem.Put<u32>(FIELD + 0x10, area);
		EXPECT_EQ(AreaOf(mem.Read(GAME)), "");
	}
}

// ---- The map ----

TEST(DigitalDevilSaga2, KnowsWhereHeIsOnTheMap)
{
	GuestMemory mem = InDungeon();
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[SagaPlace], DDS2_DUNGEON);
	EXPECT_EQ(f[Scene], static_cast<s32>(AREA));
	EXPECT_EQ(f[East], -3970);
	EXPECT_EQ(f[North], 17550);
	EXPECT_EQ(f[Storey], 2);
	EXPECT_EQ(f[Facing], 270);
	EXPECT_EQ(f[View], 270);
	EXPECT_GT(f[Mapped], 0);
	for (const auto& [game, north] : {std::pair(0.f, 180), {180.f, 0}, {90.f, 90}, {-90.2f, 270}, {359.95f, 180}, {-540.f, 0}})
	{
		mem.Put<float>(FIELD + 0x170, game);
		EXPECT_EQ(mem.Read(GAME)[Facing], north) << game;
		mem.Put<float>(FIELD + 0x64, -game);
		EXPECT_EQ(mem.Read(GAME)[View], north) << game;
	}
	mem.Put<u32>(FIELD + 0xc0, 0);
	EXPECT_EQ(mem.Read(GAME)[Storey], 0);
}

TEST(DigitalDevilSaga2, TheMapHasANumberForWhatHasBeenSeen)
{
	const s32 first = InDungeon().Read(GAME)[Mapped];
	const auto with = [](u32 at, u8 value) {
		GuestMemory mem = InDungeon();
		mem.Put<u8>(at, value);
		return mem.Read(GAME)[Mapped];
	};
	const u32 bits = S + 0xfcd0 + SLOT * 64 * 8, rows = S + 0x11130 + 50 * 10;
	EXPECT_NE(with(bits, 1), first);
	EXPECT_NE(with(bits + 511, 1), first);
	EXPECT_EQ(with(bits + 512, 1), first) << "another area";
	EXPECT_EQ(with(bits - 1, 1), first);
	EXPECT_NE(with(rows + 200, 1), first);
	EXPECT_NE(with(rows + 459, 1), first);
	EXPECT_EQ(with(rows + 460, 1), first);
	EXPECT_EQ(with(rows + 199, 1), first) << "the floor below";
	// Two floors with nothing seen on them still have another number each.
	GuestMemory mem = InDungeon();
	for (u32 at = rows; at < rows + 460; at += 4)
		mem.Put<u32>(at, 0);
	mem.Put<u8>(GRIDS + 16 + 13, 26); // as many rows as the other one
	const s32 upper = mem.Read(GAME)[Mapped];
	mem.Put<u32>(FIELD + 0xc0, 2);
	EXPECT_NE(mem.Read(GAME)[Mapped], upper);
	EXPECT_EQ(static_cast<s32>(NumberAt(FromMemory(mem, 0).pictures.at(0), 0, 0)), mem.Read(GAME)[Mapped]) << "the picture has the same one";
}

TEST(DigitalDevilSaga2, IsAPlaceWithoutAMapWhenThatIsNotThere)
{
	const auto expect_none = [](u32 at, u32 value, const char* what) {
		GuestMemory mem = InDungeon();
		mem.Put<u32>(at, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1) << what;
		EXPECT_EQ(f[SagaPlace], DDS2_PLACE) << what << std::hex << value;
		EXPECT_EQ(f[Mapped] | f[Scene] | f[East], 0) << what;
	};
	for (const u32 slot : {0xffffffffu, 30u})
		expect_none(GROUPS_AT + AREA * 4, slot, "an area without a place for its bits");
	expect_none(FIRST_ROWS + AREA * 4, 0xa00 - 45, "rows behind those of the maps");
	expect_none(FIRST_ROWS + AREA * 4, 0x80000000, "rows somewhere");
	for (const u32 wild : {0u, 0x02000000u, 0xfffffff0u})
	{
		expect_none(MAP_GROUPS, wild, "no file");
		expect_none(GROUPS + PART * 20 + 16, wild, "no vector");
	}
	expect_none(MAP_GROUPS + 4, PART, "a part that is not in the file");
	expect_none(FIELD + 0x14, 64, "a part behind all others");
	for (const u32 at : {0x14cu, 0x154u, 0x64u, 0x170u})
	{
		for (const float value : {NOT_A_NUMBER, 1e7f, -1e7f})
			expect_none(FIELD + at, std::bit_cast<u32>(value), "a place nowhere");
	}
	for (const u32 grid : {1, 2})
	{
		GuestMemory mem = InDungeon();
		mem.Put<s16>(GRIDS + grid * 16, OTHER_AREA);
		EXPECT_EQ(mem.Read(GAME)[SagaPlace], DDS2_DUNGEON) << "one floor less";
		mem.Put<s16>(GRIDS + (3 - grid) * 16, OTHER_AREA);
		EXPECT_EQ(mem.Read(GAME)[SagaPlace], DDS2_PLACE) << "no floors";
	}
	GuestMemory mem = InDungeon();
	mem.Put<u32>(FIRST_ROWS + AREA * 4, 0xa00 - 46);
	EXPECT_EQ(mem.Read(GAME)[SagaPlace], DDS2_DUNGEON) << "the last rows of all";
	for (const u32 area : {20u, 31u})
	{
		mem.Put<u32>(GROUPS_AT + area * 4, SLOT);
		mem.Put<s16>(GRIDS, static_cast<s16>(area));
		mem.Put<u32>(FIELD + 0x10, area);
		EXPECT_EQ(mem.Read(GAME)[SagaPlace], DDS2_PLACE);
	}
}

// ---- A fight ----

TEST(DigitalDevilSaga2, ReadsThoseWhoFight)
{
	const Frame f = Fighting().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[SagaPlace], DDS2_FIGHT);
	EXPECT_EQ(f[Scene] | f[Mapped], 0);
	EXPECT_EQ(AreaOf(f), "");
	ASSERT_EQ(f[Members], 3);
	EXPECT_EQ(MemberOf(f, 0)[DDS2_HEALTH], 300 << 16 | 334);
	EXPECT_EQ(MemberOf(f, 0)[DDS2_MAGIC], 280 << 16 | 356);
	EXPECT_EQ(MemberOf(f, 1)[DDS2_HEALTH], 111 << 16 | 322);
	EXPECT_EQ(MemberOf(f, 2)[DDS2_HEALTH], 306 << 16 | 320) << "who does not fight has what is saved";
	EXPECT_EQ(f[Selected], 0);
	EXPECT_EQ(f[TurnIcons], 1 | 2 << 2);
}

TEST(DigitalDevilSaga2, SaysWhoseTurnComesWhen)
{
	GuestMemory mem = Fighting();
	const auto turn = [&](u32 i) { return static_cast<u32>(mem.Read(GAME)[Points + i * DDS2_MEMBER_SIZE + DDS2_STATES]) >> DDS2_ORDER_SHIFT; };
	EXPECT_EQ(turn(0), 1u);
	EXPECT_EQ(turn(1), 3u);
	EXPECT_EQ(turn(2), 0u) << "he does not fight";
	mem.Put<u32>(BATTLE + 0x318, 0);
	EXPECT_EQ(turn(0), 0u);
	mem = InPlace();
	EXPECT_EQ(turn(0), 0u);
}

TEST(DigitalDevilSaga2, CountsTheTurnsThatAreLeft)
{
	GuestMemory mem = Fighting();
	const auto icons = [&] { return mem.Read(GAME)[TurnIcons]; };
	for (u32 i = 0; i < 9; i++)
	{
		mem.Put<u8>(BATTLE + 0x480 + i * 8, 1);
		mem.Put<u8>(BATTLE + 0x480 + i * 8 + 1, 100);
	}
	EXPECT_EQ(icons(), 0xaaaa) << "never more than eight";
	mem.Put<u8>(BATTLE + 0x480 + 7 * 8 + 1, 0);
	EXPECT_EQ(icons(), 0x2aaa);
	mem.Put<u8>(BATTLE + 0x480 + 6 * 8 + 1, 99);
	EXPECT_EQ(icons(), 0x1aaa);
	for (u32 i = 0; i < 8; i++)
		mem.Put<u8>(BATTLE + 0x480 + i * 8, i < 2 ? 2 : 0);
	EXPECT_EQ(icons(), 0xa | DDS2_ENEMIES_TURN);
	// The one who acted last is still there.
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Selected], -1);
	EXPECT_EQ(static_cast<u32>(MemberOf(f, 0)[DDS2_STATES]) >> DDS2_ORDER_SHIFT, 0u);
	EXPECT_EQ(f[Points + DDS2_SKILLS_AT], 0);
}

TEST(DigitalDevilSaga2, ShowsTheSkillsOfTheOneWhoseTurnItIs)
{
	GuestMemory mem = Fighting();
	const auto skill = [&](u32 i) { return mem.Read(GAME)[Points + DDS2_SKILLS_AT + i]; };
	EXPECT_EQ(skill(0), 564) << "it takes nothing";
	EXPECT_EQ(skill(1), 160 | 3 << 16);
	EXPECT_EQ(skill(2), 224 | 16 << 16 | DDS2_TAKES_HEALTH) << "5 percent of 334";
	EXPECT_EQ(skill(3), 21 | 15 << 16);
	EXPECT_EQ(skill(4), 40 | 40 << 16 | DDS2_TAKES_HEALTH) << "10 percent and 7";
	EXPECT_EQ(skill(5), 0);
	const u32 slot = FIGHTERS + 0x800 + 0x120 + 0x22;
	mem.Put<u16>(slot + 23 * 2, 0x255);
	EXPECT_EQ(skill(1), 160 | 1 << 16);
	EXPECT_EQ(skill(3), 21 | 7 << 16) << "MP Down";
	EXPECT_EQ(skill(2), 224 | 16 << 16 | DDS2_TAKES_HEALTH) << "not for HP";
	mem.Put<u16>(slot + 23 * 2, 0x254);
	EXPECT_EQ(skill(3), 21 | 15 << 16);
	EXPECT_EQ(skill(2), 224 | 12 << 16 | DDS2_TAKES_HEALTH);
	mem.Put<u16>(SKILLS + 224 * 0x38 + 4, 0);
	EXPECT_EQ(skill(2), 224 | 1 << 16 | DDS2_TAKES_HEALTH) << "never for nothing";
	mem.Put<u16>(SKILLS + 21 * 0x38 + 4, 0xffff);
	EXPECT_EQ(skill(3), 21 | 999 << 16);
	mem.Put<u16>(slot, 0x2a0);
	EXPECT_EQ(skill(0), 0) << "there is no such skill";
	mem.Put<u16>(slot, 0x29f);
	EXPECT_EQ(skill(0), 0x29f);
}

TEST(DigitalDevilSaga2, NobodyActsWhileItIsTheEnemysTurn)
{
	GuestMemory mem = Fighting();
	mem.Put<u32>(TURN + 0x18, FIGHTERS);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Selected], -1);
	EXPECT_EQ(f[Points + DDS2_SKILLS_AT], 0);
	mem.Put<u32>(TURN + 0x18, FIGHTERS + 0x400);
	EXPECT_EQ(mem.Read(GAME)[Selected], 1);
	for (const u32 wild : {0u, 0x02000000u, 0x01ffffffu, 0xffffffffu})
	{
		mem.Put<u32>(BATTLE + 0x184, wild);
		EXPECT_EQ(mem.Read(GAME)[Selected], -1);
	}
}

TEST(DigitalDevilSaga2, TheListOfFightersHasAnEnd)
{
	GuestMemory mem = Fighting();
	mem.Put<u32>(FIGHTERS + 0x800 + 0x364, FIGHTERS);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1) << "a ring";
	mem.Put<u32>(BATTLE + 0x24c, 0);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(MemberOf(f, 0)[DDS2_HEALTH], 334 << 16 | 334) << "then the saved data has them";
	mem = Fighting();
	for (const u8 place : {12, 255, 5})
	{
		mem.Put<u8>(FIGHTERS + 0x400 + 0x2e4, place);
		EXPECT_EQ(mem.Read(GAME)[Members], 3);
	}
	mem.Put<u32>(FIGHTERS + 0x800 + 0x110, 0x810f);
	f = mem.Read(GAME);
	EXPECT_EQ(MemberOf(f, 0)[DDS2_HEALTH], 334 << 16 | 334) << "one that is not ours";
	EXPECT_EQ(MemberOf(f, 1)[DDS2_HEALTH], 0 << 16 | 322) << "a place that there is not";
}

TEST(DigitalDevilSaga2, SurvivesAnyMemory)
{
	std::mt19937 random(7);
	for (u32 round = 0; round < 400; round++)
	{
		GuestMemory mem = round % 2 ? Fighting() : InDungeon();
		constexpr u32 POINTERS[] = {SAVED, FIELD + 0x10, FIELD + 0x14, GROUPS_AT + AREA * 4, FIRST_ROWS + AREA * 4, MAP_GROUPS, MAP_GROUPS + 4,
			GROUPS + PART * 20 + 16, FIGHT, BATTLE + 0x24c, BATTLE + 0x184, TURN + 0x18, FIGHTERS + 0x364, SKILL_TABLE, EFFECTS, NOISE_TASK};
		for (u32 i = 0; i < 3; i++)
			mem.Put<u32>(POINTERS[random() % std::size(POINTERS)], random() % 3 ? static_cast<u32>(random()) : 0x01ffff00 + random() % 0x200);
		mem.Read(GAME);
		OwnDisplay display;
		display.Update(GAME, mem.Bytes(), ~0u, false);
	}
}

// ---- Off the game's own screen ----

TEST(DigitalDevilSaga2, ItsGaugesLeaveTheScreen)
{
	constexpr u32 all = Bit(Item::Party) | Bit(Item::Clock) | Bit(Item::Map) | Bit(Item::Turns);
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
	GuestMemory expected = InDungeon();
	expected.Put<u32>(TASKS + DRAWS, NOTHING);
	expect_hidden(InDungeon(), Bit(Item::Clock) | Bit(Item::Party), expected);
	expected.Put<u32>(FIELD + 0xcc, 9);
	expect_hidden(InDungeon(), Bit(Item::Clock) | Bit(Item::Party) | Bit(Item::Map), expected);

	expected = Fighting();
	expected.Put<u32>(TASKS + DRAWS, NOTHING);
	expected.Put<u32>(TASKS + 3 * 0x80 + DRAWS, NOTHING);
	expect_hidden(Fighting(), Bit(Item::Clock) | Bit(Item::Party), expected);
	expected.Put<u32>(FIELD + 0xcc, 9);
	for (const u32 picture : {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 50, 51, 52, 53, 54, 55})
		expected.Put<u32>(PICTURE_LIST + picture * 0x80 + 0x48, 1000);
	expect_hidden(Fighting(), all, expected);
}

TEST(DigitalDevilSaga2, TheMapStaysOffTheScreenOnlyWhereTheGameShowsIt)
{
	// What a script sets there in a scene of its own stays.
	for (const u32 display : {0u, 2u, 7u})
	{
		GuestMemory mem = InDungeon();
		mem.Put<u32>(FIELD + 0xcc, display);
		OwnDisplay own;
		own.Update(GAME, mem.Bytes(), ~0u, false);
		u32 now;
		std::memcpy(&now, &mem.Bytes()[FIELD + 0xcc], 4);
		EXPECT_EQ(now, display);
	}
}

TEST(DigitalDevilSaga2, ItsGaugesComeBackWhereTheyAreNotFound)
{
	ExpectItemsComeBackWithout(GAME, InDungeon().Bytes(), NOISE_TASK, 0);
	ExpectItemsComeBackWithout(GAME, Fighting().Bytes(), FIGHT, 0);
	ExpectItemsComeBackWithout(GAME, Fighting().Bytes(), BATTLE + 0x2d8, 0);
	ExpectItemsComeBackWithout(GAME, Fighting().Bytes(), 0x436804, 0);
	ExpectItemsComeBackWithout(GAME, Fighting().Bytes(), PICTURES + 0x20 + 8, 61);
	GuestMemory other = Fighting();
	other.Put<u32>(PICTURES + 0x20 + 8, 61);
	const std::vector<u8> before = other.Bytes();
	OwnDisplay nothing;
	EXPECT_FALSE(nothing.Update(GAME, other.Bytes(), Bit(Item::Turns), false)) << "a list of other pictures";
	EXPECT_EQ(other.Bytes(), before);
	GuestMemory mem = Fighting();
	mem.Put<u32>(TASKS + 2 * 0x80 + 0x3c, TASKS + 0x80);
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), Bit(Item::Clock), false)) << "a ring of tasks has an end";
}

// ---- What the page takes out of memory ----

namespace
{
	constexpr u32 SEEN_PART = 0, MANTRAS_PART = 1, SKILLS_PART = 2;

	std::string LettersAt(const Picture& picture, u32 row, u32 column, u32 count)
	{
		std::string text;
		for (u32 i = 0; i < count * 3; i++)
		{
			const u32 at = column + i / 3, wide = static_cast<u32>(picture.width) / 2;
			text += static_cast<char>(static_cast<u32>(NumberAt(picture, row + at / wide, at % wide)) >> i % 3 * 8);
		}
		return text.substr(0, text.find('\0'));
	}
} // namespace

TEST(DigitalDevilSaga2, PublishesWhatHasBeenSeenOfTheMap)
{
	const GuestMemory mem = InDungeon();
	const Collector out = FromMemory(mem, SEEN_PART);
	ASSERT_EQ(out.pictures.size(), 1u);
	const Picture& seen = out.pictures[0];
	EXPECT_EQ(seen.name, "seen");
	EXPECT_EQ(seen.width, 10);
	ASSERT_EQ(seen.height, 1 + 64 + 2 * 3 + 20 + 26);
	EXPECT_EQ(NumberAt(seen, 0, 0), static_cast<float>(mem.Read(GAME)[Mapped]));
	EXPECT_EQ(NumberAt(seen, 0, 1), 2);
	EXPECT_EQ(NumberAt(seen, 0, 2), AREA);
	constexpr float bits[] = {5, 2, 1, 0x8000};
	for (u32 i = 0; i < 4; i++)
		EXPECT_EQ(NumberAt(seen, 1 + PART, i), bits[i]);
	EXPECT_EQ(NumberAt(seen, PART, 0), 0);
	constexpr float floors[2][5] = {{-3950, 24800, 500, 16, 20}, {-4950, 25050, 500, 80, 26}};
	for (u32 floor = 0; floor < 2; floor++)
	{
		for (u32 i = 0; i < 5; i++)
			EXPECT_EQ(NumberAt(seen, 65 + floor * 3, i), floors[floor][i]);
	}
	EXPECT_EQ(LettersAt(seen, 66, 0, 10), "B27");
	EXPECT_EQ(LettersAt(seen, 69, 0, 10), "Twenty-three letters...");
	EXPECT_EQ(NumberAt(seen, 71 + 20, 0), 6);
	EXPECT_EQ(NumberAt(seen, 71 + 45, 4), 0x8000);
	EXPECT_EQ(NumberAt(seen, 71 + 44, 4), 0);

	EXPECT_TRUE(FromMemory(InPlace(), SEEN_PART).pictures.empty()) << "there is no map";
	GuestMemory wild = InDungeon();
	wild.Put<u32>(SAVED, 0x01ff0000);
	EXPECT_TRUE(FromMemory(wild, SEEN_PART).pictures.empty()) << "over the end of the memory";
	wild.Put<u32>(SAVED, 0x02000000 - 0xfcd0 - (SLOT + 1) * 64 * 8);
	EXPECT_TRUE(FromMemory(wild, SEEN_PART).pictures.empty()) << "only the bits of the parts are inside";
	wild.Put<u32>(SAVED, 0);
	FromMemory(wild, SEEN_PART);
}

TEST(DigitalDevilSaga2, TakesTheNamesOutOfTheGamesTables)
{
	GuestMemory mem = InPlace();
	EXPECT_TRUE(FromMemory(mem, MANTRAS_PART).pictures.empty()) << "they are not there yet";
	EXPECT_TRUE(FromMemory(mem, SKILLS_PART).pictures.empty());
	mem.Put<u32>(MANTRA_NAMES, NAMES);
	PutText(mem, NAMES + 55 * 19, "Priestess");
	PutText(mem, NAMES + 175 * 19, "Eighteen letters..");
	mem.Put<u32>(MANTRA_TABLE + 55 * 36 + 8, 4000);
	mem.Put<u32>(MANTRA_TABLE + 175 * 36 + 8, 200000);
	const Picture mantras = FromMemory(mem, MANTRAS_PART).pictures.at(0);
	EXPECT_EQ(mantras.name, "mantras");
	EXPECT_EQ(mantras.height, 176);
	EXPECT_EQ(mantras.width, 16);
	EXPECT_EQ(LettersAt(mantras, 55, 1, 7), "Priestess");
	EXPECT_EQ(NumberAt(mantras, 55, 0), 4000);
	EXPECT_EQ(LettersAt(mantras, 175, 1, 7), "Eighteen letters..");
	EXPECT_EQ(NumberAt(mantras, 175, 0), 200000);

	mem.Put<u32>(SKILL_NAMES, NAMES);
	PutText(mem, NAMES, "\x80!");
	PutText(mem, NAMES + 0x29f * 17, "Sixteen letters!");
	const Picture skills = FromMemory(mem, SKILLS_PART).pictures.at(0);
	EXPECT_EQ(skills.name, "skills");
	EXPECT_EQ(skills.height, 0x2a0);
	EXPECT_EQ(LettersAt(skills, 0, 1, 7), "?!");
	EXPECT_EQ(LettersAt(skills, 0x29f, 1, 7), "Sixteen letters!");
	for (const u32 wild : {0u, 0xffffff00u, 0x01ffff00u})
	{
		mem.Put<u32>(MANTRA_NAMES, wild);
		mem.Put<u32>(SKILL_NAMES, wild);
		EXPECT_TRUE(FromMemory(mem, MANTRAS_PART).pictures.empty());
		EXPECT_TRUE(FromMemory(mem, SKILLS_PART).pictures.empty());
	}
}

// ---- The files on the disc ----

namespace
{
	constexpr u32 SECTOR = 2048, LIST = 40, ARCHIVE = 100;
	using Files = std::map<std::string, std::vector<u8>>;

	void AddEntry(std::vector<u8>& directory, size_t& at, std::string_view name, u32 sector, u32 size)
	{
		directory[at] = static_cast<u8>((33 + name.size() + 1) & ~size_t(1));
		std::memcpy(&directory[at + 2], &sector, 4);
		std::memcpy(&directory[at + 10], &size, 4);
		directory[at + 32] = static_cast<u8>(name.size());
		std::copy(name.begin(), name.end(), directory.begin() + at + 33);
		at += directory[at];
	}

	/// A folder of the archive, or a file in it.
	struct Folder
	{
		std::map<std::string, Folder> inside;
		const std::vector<u8>* bytes = nullptr;
	};

	/// The game's disc: one file with all others, and one with the directories of it.
	Disc WithFiles(const Files& files)
	{
		Folder root;
		for (const auto& [path, bytes] : files)
		{
			Folder* folder = &root;
			std::string_view rest = path;
			for (size_t slash; (slash = rest.find('/')) != std::string_view::npos; rest.remove_prefix(slash + 1))
				folder = &folder->inside[std::string(rest.substr(0, slash))];
			folder->inside[std::string(rest)].bytes = &bytes;
		}
		Disc disc;
		std::vector<u8> list(12), archive(SECTOR);
		const auto put = [&](size_t at, u32 value) { std::memcpy(&list[at], &value, 4); };
		const auto add = [&](const auto& self, const Folder& folder, size_t entry) -> void {
			const size_t first = list.size();
			put(entry + 4, static_cast<u32>(first));
			put(entry + 8, static_cast<u32>(-static_cast<s32>(folder.inside.size())));
			list.resize(first + folder.inside.size() * 12);
			size_t at = first;
			for (const auto& [name, inner] : folder.inside)
			{
				put(at, static_cast<u32>(list.size()));
				list.insert(list.end(), name.begin(), name.end());
				list.push_back(0);
				list.resize((list.size() + 3) & ~size_t(3));
				if (inner.bytes)
				{
					put(at + 4, static_cast<u32>(archive.size() / SECTOR));
					put(at + 8, static_cast<u32>(inner.bytes->size()));
					archive.insert(archive.end(), inner.bytes->begin(), inner.bytes->end());
					archive.resize((archive.size() / SECTOR + 1) * SECTOR);
				}
				else
					self(self, inner, at);
				at += 12;
			}
		};
		add(add, root, 0);
		std::vector<u8>& volume = disc.Add(16, SECTOR);
		std::copy_n("CD001", 5, volume.begin() + 1);
		size_t at = 156;
		AddEntry(volume, at, std::string_view("\0", 1), 20, SECTOR);
		at = 0;
		std::vector<u8>& directory = disc.Add(20, SECTOR);
		AddEntry(directory, at, "DDS3.DDT;1", LIST, static_cast<u32>(list.size()));
		AddEntry(directory, at, "DDS3.IMG;1", ARCHIVE, static_cast<u32>(archive.size()));
		disc.Add(LIST, list.size()) = list;
		disc.Add(ARCHIVE, archive.size()) = archive;
		return disc;
	}

	std::vector<u8> PictureFile(int width, int height, int depth)
	{
		std::vector<u8> file(0x40);
		std::copy_n("TMX0", 4, file.begin() + 8);
		file[0x12] = static_cast<u8>(width);
		file[0x13] = static_cast<u8>(width >> 8);
		file[0x14] = static_cast<u8>(height);
		file[0x15] = static_cast<u8>(height >> 8);
		file[0x16] = depth == 8 ? 0x13 : 0x14;
		for (const std::vector<u8>& part : {LinearPalette(depth), LinearPixels(width, height, depth)})
			file.insert(file.end(), part.begin(), part.end());
		return file;
	}

	/// Several pictures, each wider than the one before.
	std::vector<u8> Many(int count, int width = 16)
	{
		std::vector<u8> all(0x30);
		for (int i = 0; i < count; i++)
		{
			const std::vector<u8> one = PictureFile(width + i * 16, 8, 4);
			all.insert(all.end(), one.begin(), one.end());
			all.resize((all.size() + 15) & ~size_t(15));
		}
		return all;
	}

	constexpr u32 LETTER_BYTES = 288, FONT_HEAD = 0x60 + 8 + 100 + 100 * 4;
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

	/// Puts a file together piece by piece, and gives the place of each.
	struct Builder
	{
		std::vector<u8> bytes = std::vector<u8>(0x20);

		u32 Add(std::initializer_list<u32> words)
		{
			const u32 at = static_cast<u32>(bytes.size());
			for (const u32 word : words)
				bytes.insert(bytes.end(), reinterpret_cast<const u8*>(&word), reinterpret_cast<const u8*>(&word) + 4);
			return at;
		}
		u32 AddVector(float x, float y, float z) { return Add({std::bit_cast<u32>(x), std::bit_cast<u32>(y), std::bit_cast<u32>(z)}); }
		void Put(u32 at, u32 value) { std::memcpy(&bytes[at], &value, 4); }
	};

	/// A model of one piece with these corners, three numbers each, one triangle and one of the colours.
	u32 AddModel(Builder& b, std::initializer_list<float> corners, u32 color, u32 triangle = 0x020100)
	{
		const u32 count = static_cast<u32>(corners.size() / 3);
		const u32 program = b.Add({0x6d00c000 | count << 16});
		for (u32 i = 0; i < count; i++)
			b.Add({0x11111111, 0x22222222});
		b.Add({0x6e01c001, triangle, 0x6800c002 | count << 16});
		for (const float corner : corners)
			b.Add({std::bit_cast<u32>(corner)});
		b.Add({0x14000000});
		while ((b.bytes.size() - program) % 16)
			b.Add({0});
		const u32 size = static_cast<u32>(b.bytes.size() - program) / 16;
		const u32 piece = b.Add({1, size | color << 16, program});
		const u32 list = b.Add({1, piece});
		return b.Add({list, 0});
	}

	struct Node
	{
		u32 above;
		std::array<float, 3> turned, moved, scale;
		u32 model;
	};

	constexpr float QUARTER = 1.57079633f;
	constexpr u32 NONE = 0xffffffff;

	/// Two groups. The second one has two parts: one with a piece, a wall and a triangle without its third corner below it, and one that
	/// is turned until it lies. The last piece belongs to neither.
	std::vector<u8> MapOf()
	{
		Builder b;
		const u32 colors = b.Add({2, 0, 0x02030000, 0x80454040, 0x8032373a, 0x3f800000, 1, 0x02020000, 0x80e9acaf, 0x3f800000});
		const Node nodes[] = {
			{NONE, {0, 0, 0}, {1000, 0, 2000}, {1, 1, 1}, 0},
			{0, {0, QUARTER, 0}, {10, 5, 0}, {2, 1, 1}, AddModel(b, {0, 0, 0, 100, 0, 0, 0, 0, 100}, 0)},
			{1, {0, 0, 0}, {50, 0, 0}, {1, 1, 1}, AddModel(b, {0, 0, 0, 0, 0, 100, 100, 0, 0}, 1)},
			{0, {QUARTER, 0, 0}, {0, 0, 0}, {1, 1, 1}, AddModel(b, {0, 0, 0, 100, 0, 0, 0, 100, 0}, 7)},
			{1, {0, 0, 0}, {0, 0, 0}, {1, 1, 1}, AddModel(b, {0, 0, 0, 100, 0, 0, 0, 100, 0}, 0)},
			{1, {0, 0, 0}, {0, 0, 0}, {1, 1, 1}, AddModel(b, {100, 0, 0, 0, 0, 100, 0, 0, 0}, 0, 0x030100)},
			{0, {0, 0, 0}, {0, 0, 0}, {1, 1, 1}, AddModel(b, {0, 0, 0, 100, 0, 0, 0, 0, 100}, 0)},
		};
		const u32 root = b.Add({static_cast<u32>(std::size(nodes)), 0, 0, 0});
		for (const Node& node : nodes)
		{
			b.Add({1, 0, 0, node.above});
			for (const auto& v : {node.turned, node.moved, node.scale})
			{
				b.AddVector(v[0], v[1], v[2]);
				b.Add({0});
			}
			b.Add({0, node.model, 0, 0});
		}
		const u32 model = b.Add({root, colors, 0, 0, 2});
		const u32 place = b.AddVector(1234, 1, -5678);
		const u32 marks = b.Add({5, place, 10, place});
		const u32 parts = b.Add({0, 0, marks, 2, 2, 0, 0, 0, 2, 0, 0, 0, 0, 0});
		const u32 groups = b.Add({0, 0, 0, model, 0, 0, parts, 2, model, 0});
		b.Put(0x18, groups);
		b.Put(0x1c, 2);
		return b.bytes;
	}

	Files GameFiles()
	{
		static const Files files = [] {
			Files all{{"fld/f/bin/autmap_7.tmx", PictureFile(128, 64, 8)}, {"fld/f/bin/autmap_8.tmx", PictureFile(64, 64, 8)},
				{"battle/panel/battle_03.spr", Many(4, 80)},
				{"fld/f/bin/d2_fild3.tmx", PictureFile(48, 64, 8)}, {"itf/solarnoise.spr", Many(2)}, {"font/font0.fnt", Font()},
				{"camp/spr/n_min/nall_cmm.spr", Many(3, 64)}, {"fld/f/f026/f026.amb", MapOf()}};
			for (const char* face : {"sarf", "sera", "hirt", "arujir", "geil", "siero", "roard", "seraf"})
				all[std::string("camp/spr/n_min/n_") + face + ".spr"] = Many(1);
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

TEST(DigitalDevilSaga2, FindsItsPicturesOnTheDisc)
{
	Disc disc = WithFiles(GameFiles());
	Collector out;
	EXPECT_TRUE(PublishDisc(GAME, disc.Reader(), out.Sink(), AREA));
	constexpr struct
	{
		const char* name;
		int width, height, depth;
	} pictures[] = {{"signs", 128, 64, 8}, {"marks", 64, 64, 8}, {"turns", 112, 8, 4}, {"ours", 80, 8, 4}, {"enemies", 128, 8, 4}, {"field", 48, 64, 8},
		{"noise", 16, 8, 4}, {"common", 64, 8, 4}, {"gauges", 96, 8, 4}, {"face1", 16, 8, 4}, {"face5", 16, 8, 4}, {"face8", 16, 8, 4}};
	for (const auto& expected : pictures)
	{
		ASSERT_TRUE(Find(out, expected.name)) << expected.name;
		ExpectMadeUpPicture(*Find(out, expected.name), expected.width, expected.height, expected.depth);
	}
	const size_t all = out.pictures.size();
	for (const s32 scene : {0, 20, 31, -1})
	{
		Collector other;
		EXPECT_TRUE(PublishDisc(GAME, disc.Reader(), other.Sink(), scene));
		EXPECT_EQ(other.pictures.size(), all - 2) << "without a map";
	}
	Collector few;
	few.limit = 3;
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), few.Sink(), AREA));
	EXPECT_EQ(few.pictures.size(), 3u) << "nobody wants the rest";
}

TEST(DigitalDevilSaga2, UnpacksTheLettering)
{
	Disc disc = WithFiles(GameFiles());
	Collector out;
	EXPECT_TRUE(PublishDisc(GAME, disc.Reader(), out.Sink(), 0));
	const Picture* letters = Find(out, "letters");
	ASSERT_TRUE(letters);
	ASSERT_EQ(letters->width, 32 * 24);
	ASSERT_EQ(letters->height, 3 * 24);
	for (const u32 letter : {0u, 33u, 95u})
	{
		for (u32 i = 0; i < 24 * 24; i++)
		{
			const u32 light = LetterByte(letter * LETTER_BYTES + i / 2) >> i % 2 * 4 & 15;
			ASSERT_EQ(letters->pixels[(letter / 32 * 24 + i / 24) * 768 + letter % 32 * 24 + i % 24], (light > 1 ? light * 17 : 0) << 24 | 0xffffff)
			    << letter << " " << i;
		}
	}
}

TEST(DigitalDevilSaga2, TakesTheMapOutOfItsFile)
{
	Disc disc = WithFiles(GameFiles());
	Collector out;
	EXPECT_TRUE(PublishDisc(GAME, disc.Reader(), out.Sink(), AREA));
	const Picture* map = Find(out, "map");
	ASSERT_TRUE(map);
	ASSERT_EQ(map->width, 20);
	ASSERT_EQ(map->height, 1 + 3) << "without the wall, and without the piece of neither part";
	EXPECT_EQ(NumberAt(*map, 0, 0), AREA);
	// The first part is turned to the left around its height and twice as long, then moved, and the other piece of it with it.
	constexpr float expected[3][10] = {
		{1, 0, 2, 0x3a3732, 1010, 2000, 1010, 1800, 1110, 2000},
		{1, 0, 2, 0xaface9, 1010, 1900, 1010, 1700, 1110, 1900},
		{1, 1, 0, 0, 1000, 2000, 1100, 2000, 1000, 2100},
	};
	for (u32 row = 0; row < 3; row++)
	{
		for (u32 i = 0; i < 4; i++)
			EXPECT_EQ(NumberAt(*map, 1 + row, i), expected[row][i]) << row << " " << i;
		std::vector<std::pair<int, int>> corners, wanted;
		for (u32 i = 4; i < 10; i += 2)
		{
			corners.emplace_back(std::lround(NumberAt(*map, 1 + row, i)), std::lround(NumberAt(*map, 1 + row, i + 1)));
			wanted.emplace_back(std::lround(expected[row][i]), std::lround(expected[row][i + 1]));
		}
		const auto [ax, ay] = corners[0];
		EXPECT_GT((corners[1].first - ax) * (corners[2].second - ay) - (corners[2].first - ax) * (corners[1].second - ay), 0)
			<< "all go round the same way";
		std::ranges::sort(corners);
		std::ranges::sort(wanted);
		EXPECT_EQ(corners, wanted) << row;
	}
	const Picture* stops = Find(out, "stops");
	ASSERT_TRUE(stops);
	ASSERT_EQ(stops->height, 2);
	for (u32 row = 0; row < 2; row++)
	{
		const float sign[6] = {1, 0, 2, row ? 10.f : 5.f, 1234, -5678};
		for (u32 i = 0; i < 6; i++)
			EXPECT_EQ(NumberAt(*stops, row, i), sign[i]);
	}
}

TEST(DigitalDevilSaga2, StaysInsideOfDamagedFiles)
{
	const auto result = [](const Files& files) {
		Disc disc = WithFiles(files);
		Collector out;
		const SectorReader read = [reader = disc.Reader()](u32 sector, std::span<u8> dest) {
			EXPECT_LE(dest.size(), 1u << 20);
			return reader(sector, dest);
		};
		return PublishDisc(GAME, read, out.Sink(), AREA);
	};
	EXPECT_TRUE(result(GameFiles()));
	for (const auto& [path, bytes] : GameFiles())
	{
		if (path.ends_with(".amb"))
			continue;
		Files files = GameFiles();
		files.erase(path);
		EXPECT_FALSE(result(files)) << "without " << path;
		files[path] = std::vector<u8>(bytes.begin(), bytes.begin() + 0x50);
		EXPECT_FALSE(result(files)) << "the start of " << path;
		files[path] = std::vector<u8>((1 << 20) + 1);
		EXPECT_FALSE(result(files)) << "too large: " << path;
	}
	// A map with any four bytes changed is one with other pieces, or none.
	std::mt19937 random(11);
	for (u32 round = 0; round < 300; round++)
	{
		Files files = GameFiles();
		std::vector<u8>& map = files["fld/f/f026/f026.amb"];
		const u32 value = random() % 2 ? static_cast<u32>(random()) : static_cast<u32>(random() % map.size());
		std::memcpy(&map[random() % (map.size() / 4) * 4], &value, 4);
		result(files);
	}
	Collector out;
	EXPECT_FALSE(PublishDisc(GAME, Disc().Reader(), out.Sink(), AREA)) << "no disc";
	Files few = GameFiles();
	few.erase("battle/panel/battle_03.spr");
	Disc endless = WithFiles(few);
	const u32 most = 0x80000000;
	std::memcpy(&endless.At(LIST)[8], &most, 4);
	EXPECT_FALSE(PublishDisc(GAME, endless.Reader(), out.Sink(), 0)) << "a directory without an end";
	for (u32 round = 0; round < 200; round++)
	{
		Disc disc = WithFiles(GameFiles());
		std::vector<u8>& list = disc.At(LIST);
		const u32 value = static_cast<u32>(random());
		std::memcpy(&list[random() % (list.size() / 4) * 4], &value, 4);
		PublishDisc(GAME, disc.Reader(), out.Sink(), AREA);
	}
}

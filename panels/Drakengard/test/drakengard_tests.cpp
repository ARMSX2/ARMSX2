// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Drakengard: the reader, what comes off its screen, and its pictures.

#include "panels/Drakengard/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <algorithm>
#include <map>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::Drakengard;
	constexpr u32 PLAY = 0x3b0ba4, HALT = 0x3b0c1c, LEFT_OUT = 0x3b0c28, RADAR = 0x4f6048;
	constexpr u32 SQUAD = 0x3435e0, SQUAD_SIZE = 0x2090, RUNNERS = 0x5743a0, RUNNER_COUNT = 0x56a1b4;
	constexpr u32 FIELD = 0x1701400, COMMON = 0x723f80, MISSION = 0x1721680, WORDS = 0x770460, FIELD_POINTER = 0x343018;

	void PutPicture(GuestMemory& mem, u32 at, int width, int height)
	{
		mem.Put<u32>(at, 0x4d495a77);
		mem.Put<u16>(at + 0x2c, width);
		mem.Put<u16>(at + 0x2e, height);
	}

	void PutSoldier(GuestMemory& mem, u32 squad, u32 number, float x, float z, u16 damage = 0)
	{
		const u32 at = SQUAD + squad * SQUAD_SIZE, soldier = at + number * 0x100;
		mem.Put<u32>(at + 0x10, 1);
		mem.Put<u32>(at + 0x14, number + 1);
		mem.Put(soldier + 0x20, x);
		mem.Put(soldier + 0x28, z);
		mem.Put<u16>(soldier + 0x7a, 40);
		mem.Put<u16>(soldier + 0x7e, damage);
	}

	/// At the start of a mission, a quarter from the west and from the south of its map.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put<u32>(PLAY, 3);
		mem.Put(0x3b6e6c, 3513.9f);
		mem.Put<u32>(0x3b6e70, 1);
		mem.Put(0x3ac660, -2560.0f);
		mem.Put(0x3ac668, -2560.0f);
		mem.Put<u32>(0x3ac860, 96);
		mem.Put<u32>(0x3ac864, 100);
		mem.Put<u32>(0x3acd10, 5);
		mem.Put<u32>(0x3acd14, 10);
		mem.Put<u32>(0x3abb44, 8);
		mem.Put<u32>(0x3abbe0, 2300);
		mem.Put<u32>(0x3abbe4, 2);
		mem.Put<u32>(0x3aaf00 + 8, 2000);
		mem.Put<u32>(0x3aaf00 + 16, 3500);
		// The second weapon he carries is in his hand, on its second level.
		mem.Put<u16>(0x3ab808, 1);
		mem.Put<u16>(0x3ab7f8 + 2, 0x102);
		mem.Put<u16>(0x3ab91c + 0x102 * 2, 7);
		mem.Put<u16>(0x3aace0 + 0x101 * 2, 500);
		mem.Put(0x56c890, WORDS);
		mem.Put<u32>(WORDS + 0xf4f4 + 0x101 * 4, 100);
		constexpr char name[] = "\x15\0Caim's Sword\x01Next";
		std::memcpy(&mem.Bytes()[WORDS + 0xf4ae + 100], name, sizeof(name));

		mem.Put<u32>(0x4f6790, 1);
		mem.Put(0x4f678c, MISSION);
		mem.Put(0x4f6798, COMMON);
		mem.Put<u8>(0x4f66dc, 1);
		mem.Put<u16>(0x4f66de, 9);
		mem.Put<u32>(RADAR, 0x400001);

		mem.Put(FIELD_POINTER, FIELD);
		constexpr float edges[] = {-5120, -5120, 5120, 5120};
		for (u32 i = 0; i < 4; i++)
			mem.Put(0x34301c + i * 4, edges[i]);
		PutPicture(mem, FIELD, 512, 512);

		PutSoldier(mem, 0, 0, 0, 0);
		mem.Put<u32>(RUNNER_COUNT, 1);
		mem.Put(RUNNERS, 5120.0f);
		mem.Put(RUNNERS + 8, 5120.0f);
		return mem;
	}

	s32 Value(const GuestMemory& mem, u32 value)
	{
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		return f[Points + value];
	}

	template <typename T>
	s32 With(u32 addr, T value, u32 wanted)
	{
		GuestMemory mem = Playing();
		mem.Put(addr, value);
		return Value(mem, wanted);
	}

	constexpr s32 Spot(int right, int down, bool target = false) { return right << 16 | down << 1 | s32(target); }
	constexpr s32 MIDDLE = Spot(16384, 16384);

	std::vector<s32> Soldiers(const GuestMemory& mem)
	{
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		return {f.begin() + Crowd, f.begin() + Crowd + f[Nearby]};
	}

	std::string Name(const GuestMemory& mem)
	{
		const Frame f = mem.Read(GAME);
		char text[DRAKENGARD_NAME_SIZE * 4 + 1] = {};
		std::memcpy(text, &f[Points + DRAKENGARD_WEAPON_NAME], sizeof(text) - 1);
		return text;
	}

	u32 WordAt(const std::vector<u8>& bytes, u32 at)
	{
		u32 value;
		std::memcpy(&value, &bytes[at], 4);
		return value;
	}
} // namespace

TEST(GamePanels, DrakengardReadsTheMission)
{
	const GuestMemory mem = Playing();
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	const s32 expected[] = {Spot(8192, 24575), 3513, 96, 100, 5, 10, 9, 8, 2, 200, 2, 7, 500};
	for (u32 i = 0; i < std::size(expected); i++)
		EXPECT_EQ(f[Points + i], expected[i]) << i;
	EXPECT_EQ(Name(mem), "Caim's Sword");
	EXPECT_EQ(Soldiers(mem), (std::vector<s32>{Spot(32767, 0), MIDDLE}));
}

TEST(GamePanels, DrakengardKeepsItsValuesInBounds)
{
	EXPECT_EQ(With<s32>(0x3ac860, -5, DRAKENGARD_HEALTH), 0);
	EXPECT_EQ(With<s32>(0x3ac860, 500, DRAKENGARD_HEALTH), 100);
	EXPECT_EQ(With<s32>(0x3acd10, -1, DRAKENGARD_MAGIC), 0);
	EXPECT_EQ(With<s32>(0x3acd10, 11, DRAKENGARD_MAGIC), 10);
	EXPECT_EQ(With<u32>(0x3b6e70, 0, DRAKENGARD_SECONDS), -1) << "no limit";
	EXPECT_EQ(With(0x3b6e6c, NOT_A_NUMBER, DRAKENGARD_SECONDS), -1);
	EXPECT_EQ(With(0x3b6e6c, 6000.0f, DRAKENGARD_SECONDS), -1);
	EXPECT_EQ(With<u8>(0x4f66dc, 0, DRAKENGARD_CHAIN), 0) << "the game shows none";
	EXPECT_EQ(With<u32>(0x3abb44, 1000000, DRAKENGARD_KILLS), 99999);
	EXPECT_EQ(With<u32>(0x3abbe0, 1999, DRAKENGARD_EXPERIENCE), 0);
	EXPECT_EQ(With<u32>(0x3abbe0, 9999, DRAKENGARD_EXPERIENCE), 1000);
	GuestMemory last = Playing();
	last.Put<u32>(0x3abbe4, 99);
	last.Put<u32>(0x3aaf00 + 99 * 8, 9000000); // something else after the table
	EXPECT_EQ(Value(last, DRAKENGARD_EXPERIENCE), 1000) << "the last level";
	EXPECT_EQ(With(0x3ac660, 5121.0f, DRAKENGARD_HERO), -1) << "beside the map";
	EXPECT_EQ(With(0x3ac668, NOT_A_NUMBER, DRAKENGARD_HERO), -1);
}

TEST(GamePanels, DrakengardKnowsTheWeaponInHisHand)
{
	EXPECT_EQ(With<u16>(0x3ab7f8 + 2, 0x104, DRAKENGARD_WEAPON_LEVEL), 4);
	for (const auto& [at, value] : {std::pair<u32, u16>{0x3ab808, 8}, {0x3ab808, 0}, {0x3ab7f8 + 2, 0x111}, {0x3ab7f8 + 2, 0}})
	{
		GuestMemory mem = Playing();
		mem.Put<u16>(0x3ab7f8 + 16 - 16, 0);
		mem.Put(at, value);
		EXPECT_EQ(Value(mem, DRAKENGARD_WEAPON_LEVEL), 0) << std::hex << at << " " << value;
		EXPECT_EQ(Name(mem), "");
	}
	GuestMemory odd = Playing();
	odd.Put<u8>(WORDS + 0xf4ae + 100 + 6, 0x80);
	EXPECT_EQ(Name(odd), "") << "no letters";
	EXPECT_EQ(Value(odd, DRAKENGARD_WEAPON_LEVEL), 2);
	GuestMemory longer = Playing();
	std::memset(&longer.Bytes()[WORDS + 0xf4ae + 102], 'x', 60);
	EXPECT_EQ(Name(longer), "") << "no end";
	GuestMemory none = Playing();
	none.Put<u32>(0x56c890, 0);
	EXPECT_EQ(Name(none), "");
}

TEST(GamePanels, DrakengardFindsTheSoldiersWhoStand)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(RUNNER_COUNT, 0);
	const u32 soldier = SQUAD;
	EXPECT_EQ(Soldiers(mem), std::vector<s32>{MIDDLE});
	const auto with = [&mem](u32 at, u16 value) {
		GuestMemory other = mem;
		other.Put(at, value);
		return Soldiers(other);
	};
	EXPECT_TRUE(with(soldier + 0x7e, 40).empty()) << "dead";
	EXPECT_EQ(with(soldier + 0x7e, 39).size(), 1u);
	EXPECT_TRUE(with(soldier + 0x7a, 0).empty()) << "nobody";
	EXPECT_TRUE(with(soldier + 0x7c, 1).empty()) << "he runs about and is in the other list";
	EXPECT_TRUE(with(soldier + 0x10, 2).empty()) << "the squad is not there";
	EXPECT_EQ(with(soldier + 0x78, 1 << 5), std::vector<s32>{MIDDLE | 1});

	// A target can be in the records of those at his side.
	mem.Put<u16>(soldier + 0x10c, 2);
	const u32 second = soldier + 0x82 + 0x22;
	mem.Put<u8>(second + 0x18, 1 << 5);
	mem.Put<u16>(second + 0x1a, 5);
	EXPECT_EQ(Soldiers(mem), std::vector<s32>{MIDDLE | 1});
	EXPECT_EQ(with(second + 0x1e, 5), std::vector<s32>{MIDDLE}) << "dead";
	EXPECT_EQ(with(second + 0x1c, 1), std::vector<s32>{MIDDLE}) << "in the other list";
	EXPECT_EQ(with(soldier + 0x10c, 1), std::vector<s32>{MIDDLE}) << "not one of his";

	PutSoldier(mem, 47, 31, 0, 0);
	EXPECT_EQ(Soldiers(mem).size(), 2u) << "the last place of the last squad";
	PutSoldier(mem, 46, 0, 6000, 0);
	EXPECT_EQ(Soldiers(mem).size(), 2u) << "beside the map";
	mem.Put<u32>(SQUAD + 47 * SQUAD_SIZE + 0x14, 0xffffffff);
	EXPECT_EQ(Soldiers(mem).size(), 2u);
}

TEST(GamePanels, DrakengardHasRoomForManySoldiers)
{
	GuestMemory mem = Playing();
	mem.Put<u8>(SQUAD + 0x78, 1 << 5);
	EXPECT_EQ(Soldiers(mem), (std::vector<s32>{MIDDLE | 1, Spot(32767, 0)})) << "a target takes the place of another, who goes on";
	mem.Put<u8>(SQUAD + 0x78, 0);
	for (u32 i = 0; i < 64; i++)
		mem.Put<u32>(RUNNERS + i * 16 + 12, i == 0);
	mem.Put<u32>(RUNNER_COUNT, 1000);
	EXPECT_EQ(Soldiers(mem).size(), 65u) << "no more than its list has";
	EXPECT_EQ(Soldiers(mem)[0] & 1, 1);
	EXPECT_EQ(Soldiers(mem)[1] & 1, 0);
	for (u32 squad = 0; squad < 48; squad++)
	{
		for (u32 i = 0; i < 32; i++)
			PutSoldier(mem, squad, i, 0, 0);
	}
	EXPECT_EQ(Soldiers(mem).size(), CROWD_COUNT);
	EXPECT_EQ(std::ranges::count(Soldiers(mem), MIDDLE | 1), 0);

	// The last squads have targets, and they are not the ones to be left out.
	const u32 last = SQUAD + 47 * SQUAD_SIZE;
	mem.Put<u8>(last + 31 * 0x100 + 0x78, 1 << 5);
	mem.Put<u8>(last + 0x78, 1 << 5);
	EXPECT_EQ(Soldiers(mem).size(), CROWD_COUNT);
	EXPECT_EQ(std::ranges::count(Soldiers(mem), MIDDLE | 1), 2);
	EXPECT_EQ(Soldiers(mem)[0], Spot(32767, 0, true)) << "the target among those who run about";
	for (u32 squad = 0; squad < 48; squad++)
	{
		for (u32 i = 0; i < 32; i++)
			mem.Put<u8>(SQUAD + squad * SQUAD_SIZE + i * 0x100 + 0x78, 1 << 5);
	}
	EXPECT_EQ(Soldiers(mem).size(), CROWD_COUNT);
	EXPECT_EQ(std::ranges::count_if(Soldiers(mem), [](s32 place) { return place & 1; }), CROWD_COUNT) << "more targets than there is room for";
}

TEST(GamePanels, DrakengardHasAPageOnlyInAMissionOnFoot)
{
	const GuestMemory mem = Playing();
	ExpectRejected<u32>(mem, GAME, PLAY, 4, "on the dragon");
	ExpectRejected<u32>(mem, GAME, PLAY, 9, "the title");
	ExpectRejected<u32>(mem, GAME, HALT, 0x104, "the pause menu or the map");
	ExpectRejected<u32>(mem, GAME, HALT, 0x42, "a hint");
	ExpectRejected<u32>(mem, GAME, HALT, 0x800, "the display is off");
	ExpectRejected<u32>(mem, GAME, 0x4f6790, 0, "no display");
	ExpectRejected<u32>(mem, GAME, 0x4f678c, 0, "no mission");
	ExpectRejected<u32>(mem, GAME, FIELD_POINTER, 0, "no map");
	ExpectRejected<u32>(mem, GAME, FIELD, 0, "something else in its place");
	ExpectRejected<u32>(mem, GAME, FIELD + 0x2c, 512 << 16 | 256, "a picture of another size");
	ExpectRejected<float>(mem, GAME, 0x343024, -5120.0f, "a map without width");
	ExpectRejected<float>(mem, GAME, 0x343028, NOT_A_NUMBER, "a map without height");
	ExpectRejected<u32>(mem, GAME, 0x3ac864, 0, "no health");
	ExpectRejected<u32>(mem, GAME, 0x3ac864, 10000, "too much health");
	ExpectRejected<u32>(mem, GAME, 0x3acd14, 0, "no magic");
	ExpectRejected<u32>(mem, GAME, 0x3acd14, 10000, "too much magic");
	ExpectRejected<u32>(mem, GAME, 0x3abbe4, 0, "no level");
	ExpectRejected<u32>(mem, GAME, 0x3abbe4, 100, "no such level");
}

TEST(GamePanels, DrakengardTellsItsMapsApart)
{
	const GuestMemory mem = Playing();
	const s32 scene = mem.Read(GAME)[Scene];
	EXPECT_NE(scene, 0);
	for (const u32 at : {FIELD + 0x160 + 8 * 256, FIELD + 0x160 + 504 * 256 + 255, FIELD + 0x160 + 0x200c0})
	{
		GuestMemory other = mem;
		other.Put<u8>(at, 1);
		EXPECT_NE(other.Read(GAME)[Scene], scene) << std::hex << at;
	}
}

TEST(GamePanels, DrakengardTakesItsDisplayOff)
{
	const GuestMemory good = Playing();
	ExpectTheReaderDoesNotNotice(GAME, good.Bytes());
	const struct
	{
		u32 items, left_out, radar;
	} PARTS[] = {{Bit(Item::Map), 0, 0xfe0001}, {Bit(Item::Health) | Bit(Item::Magic) | Bit(Item::Style), 0x10001, 0x400001},
		{Bit(Item::Score), 0x20002, 0x400001}, {~0u, 0x30003, 0xfe0001}, {Bit(Item::Health) | Bit(Item::Magic), 0, 0x400001}};
	for (const auto& part : PARTS)
	{
		std::vector<u8> memory = good.Bytes();
		OwnDisplay display;
		EXPECT_EQ(display.Update(GAME, memory, part.items, false), part.left_out || part.radar != 0x400001);
		EXPECT_EQ(WordAt(memory, LEFT_OUT), part.left_out);
		EXPECT_EQ(WordAt(memory, RADAR), part.radar);
		// A state saved then has them back after it is loaded.
		OwnDisplay later = AfterLoading();
		later.Update(GAME, memory, 0, false);
		EXPECT_EQ(memory, good.Bytes());
	}
	// While somebody talks the game has no radar.
	GuestMemory talk = Playing();
	talk.Put<u32>(0x4f65ac, 4);
	talk.Put<u32>(RADAR, 1);
	const std::vector<u8> before = talk.Bytes();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, talk.Bytes(), Bit(Item::Map), false));
	EXPECT_TRUE(display.Update(GAME, talk.Bytes(), 0, false));
	EXPECT_EQ(talk.Bytes(), before);
}

// What makes a page and what takes the display off are two questions to the reader, and they have one answer.
TEST(GamePanels, DrakengardKeepsItsDisplayWithoutAPage)
{
	const std::pair<u32, u32> changes[] = {{PLAY, 4}, {HALT, 0x104}, {HALT, 0x42}, {HALT, 0x800}, {0x4f6790, 0}, {0x4f678c, 0}, {FIELD_POINTER, 0}, {FIELD, 0},
		{FIELD + 0x2c, 512 << 16 | 256}, {FIELD_POINTER, 0x1fe0000}, {0x343024, 0xc5a00000}, {0x343028, 0x7fc00000}, {0x3ac864, 0}, {0x3ac864, 10000},
		{0x3acd14, 0}, {0x3acd14, 10000}, {0x3abbe4, 0}, {0x3abbe4, 100}};
	for (const auto& [address, value] : changes)
	{
		GuestMemory mem = Playing();
		PutPicture(mem, 0x1fe0000, 512, 512); // one that is partly outside of the memory
		mem.Put(address, value);
		ExpectInvalid(mem, GAME, "no page");
		EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ~Bit(Item::Other), false)) << std::hex << address << " " << value;
	}
}

TEST(GamePanels, DrakengardKeepsTheRadarAwayWhileTheGameBringsItBack)
{
	std::vector<u8> memory = Playing().Bytes();
	OwnDisplay display;
	for (int i = 0; i < 100; i++)
	{
		display.Update(GAME, memory, ~0u, false);
		// What the game does before it draws the radar.
		memory[RADAR + 2] = std::min<int>(s8(memory[RADAR + 2] + 2), 64);
		ASSERT_EQ(memory[RADAR + 2], 0) << i;
	}
}

TEST(GamePanels, DrakengardLeavesAloneWhatTheGameTakesOff)
{
	GuestMemory mem = Playing();
	OwnDisplay display;
	ASSERT_TRUE(display.Update(GAME, mem.Bytes(), ~0u, false));
	// A hint: the game takes off these parts itself, and the page goes away.
	mem.Put<u32>(LEFT_OUT, 0x30007);
	mem.Put<u32>(HALT, 0x42);
	display.Update(GAME, mem.Bytes(), 0, false);
	EXPECT_EQ(WordAt(mem.Bytes(), LEFT_OUT), 0x30007u);
	mem.Put<u32>(LEFT_OUT, 0x30000);
	mem.Put<u32>(HALT, 0);
	std::vector<u8> without_page = mem.Bytes();
	OwnDisplay other = display;
	other.Update(GAME, without_page, 0, false);
	EXPECT_EQ(WordAt(without_page, LEFT_OUT) & 0xffff, 0u) << "the marks alone hide nothing";
	display.Update(GAME, mem.Bytes(), ~0u, false);
	EXPECT_EQ(WordAt(mem.Bytes(), LEFT_OUT), 0x30003u);

	// In a mission it can do so as well, and then that is not ours to bring back.
	GuestMemory own = Playing();
	own.Put<u32>(LEFT_OUT, 1);
	OwnDisplay later = AfterLoading();
	EXPECT_FALSE(later.Update(GAME, own.Bytes(), 0, false));
	EXPECT_EQ(WordAt(own.Bytes(), LEFT_OUT), 1u);

	// In a state that was saved with our marks alone these go, or what the game leaves out later would look like ours.
	GuestMemory marks = Playing();
	marks.Put<u32>(LEFT_OUT, 0x30000);
	EXPECT_TRUE(AfterLoading().Update(GAME, marks.Bytes(), 0, false));
	EXPECT_EQ(marks.Bytes(), Playing().Bytes());

	// The page draws them all the same, and goes away again.
	for (const u32 part : {1u, 2u, 3u})
	{
		GuestMemory left_out = Playing();
		left_out.Put<u32>(LEFT_OUT, part);
		OwnDisplay page;
		EXPECT_TRUE(page.Update(GAME, left_out.Bytes(), ~Bit(Item::Other), false));
		EXPECT_EQ(WordAt(left_out.Bytes(), LEFT_OUT) & (part | part << 16), part) << "without our mark";
		EXPECT_TRUE(page.Update(GAME, left_out.Bytes(), 0, false));
		EXPECT_EQ(WordAt(left_out.Bytes(), LEFT_OUT), part);
	}

	GuestMemory dragon = Playing();
	dragon.Put<u32>(PLAY, 4);
	OwnDisplay flying;
	EXPECT_FALSE(flying.Update(GAME, dragon.Bytes(), ~0u, false));
	EXPECT_EQ(WordAt(dragon.Bytes(), LEFT_OUT), 0u);

	// The mission goes on in the air while the parts are off: the game needs them there.
	GuestMemory takes_off = Playing();
	OwnDisplay riding;
	ASSERT_TRUE(riding.Update(GAME, takes_off.Bytes(), ~0u, false));
	takes_off.Put<u32>(PLAY, 4);
	EXPECT_TRUE(riding.Update(GAME, takes_off.Bytes(), 0, false));
	EXPECT_EQ(WordAt(takes_off.Bytes(), LEFT_OUT), 0u);
	EXPECT_EQ(WordAt(takes_off.Bytes(), RADAR), 0x400001u);
}

// ---- The pictures ----

namespace
{
	struct Listed
	{
		const char* name;
		u32 set, entry;
		int width, height;
		u32 pixels, colours;
	};
	constexpr Listed PICTURES[] = {{"digits", COMMON, 0x90, 160, 24, 0x38d2823c, 0xb46d5b44}, {"chain", COMMON, 0x80, 56, 14, 0xae47d7c5, 0x671ad1fa},
		{"owl", COMMON, 0x1a0, 64, 52, 0x2263fe98, 0x761feeb0}, {"soldier", COMMON, 0x1d0, 16, 16, 0x45e787f9, 0x36b41178},
		{"target", COMMON, 0x1f0, 32, 32, 0xf9ed8f39, 0x5206ae8f}, {"hero", COMMON, 0x200, 24, 40, 0x884aea7f, 0xd172085d},
		{"paper", COMMON, 0x470, 528, 240, 0x2b8bd791, 0xc6e53950}, {"dragon", MISSION, 0x80, 80, 64, 0xc6655743, 0xae3c05ff},
		{"emblem", MISSION, 0xc0, 128, 104, 0xa1290100, 0xf1ebe10e}};

	std::map<std::string, Picture> PicturesIn(const GuestMemory& mem)
	{
		GuestMemory copy = mem;
		std::vector<Snapshot> shots = TexturesInMemory(GAME, ~0u);
		CaptureMain(shots, copy.Bytes());
		Collector out;
		PublishTextures(shots, out.Sink());
		std::map<std::string, Picture> pictures;
		for (const Picture& picture : out.pictures)
			pictures[picture.name] = picture;
		return pictures;
	}
} // namespace

TEST(GamePanelArt, FindsThePicturesOfDrakengard)
{
	GuestMemory good = Playing();
	u32 at = 0x900000;
	std::map<std::string, u32> places;
	for (const Listed& listed : PICTURES)
	{
		PutPicture(good, at, listed.width, listed.height);
		good.Put(listed.set + listed.entry, at);
		std::vector<u8> pixels(listed.width * listed.height / 2), colours(64);
		for (size_t i = 0; i < pixels.size(); i++)
			pixels[i] = i * 73 + i / 97 * 31;
		for (size_t i = 0; i < colours.size(); i++)
			colours[i] = i % 4 == 3 ? 0x80 : i * 5;
		ForceChecksum(pixels, listed.pixels);
		ForceChecksum(colours, listed.colours);
		std::ranges::copy(pixels, good.Bytes().begin() + at + 0x160);
		std::ranges::copy(colours, good.Bytes().begin() + at + ((0x160 + pixels.size() + 63) & ~size_t(63)) + 0xa0);
		places[listed.name] = at;
		at += 0x20000;
	}
	const std::map<std::string, Picture> pictures = PicturesIn(good);
	EXPECT_EQ(pictures.size(), std::size(PICTURES) + 1);
	ASSERT_TRUE(pictures.contains("field"));
	EXPECT_EQ(pictures.at("field").pixels.size(), size_t(512 * 512));
	for (const Listed& listed : PICTURES)
	{
		SCOPED_TRACE(listed.name);
		ASSERT_TRUE(pictures.contains(listed.name));
		const Picture& picture = pictures.at(listed.name);
		ASSERT_EQ(picture.pixels.size(), size_t(listed.width * listed.height));
		const u32 place = places[listed.name], palette = place + ((0x160 + listed.width * listed.height / 2 + 63) & ~63) + 0xa0;
		int wrong = 0;
		for (u32 i = 0; i < picture.pixels.size(); i++)
		{
			const u8* c = &good.Bytes()[palette + (good.Bytes()[place + 0x160 + i / 2] >> i % 2 * 4 & 15) * 4];
			wrong += (picture.pixels[i] & 0xffffff) != u32(c[0] << 16 | c[1] << 8 | c[2]);
		}
		EXPECT_EQ(wrong, 0);
		for (const u32 pointer : {0u, 0x900008u, 0xffffffc0u})
		{
			GuestMemory mem = good;
			mem.Put(listed.set + listed.entry, pointer);
			EXPECT_FALSE(PicturesIn(mem).contains(listed.name)) << std::hex << pointer;
		}
		GuestMemory mem = good;
		mem.Bytes()[place + 0x160 + 10] ^= 1;
		EXPECT_FALSE(PicturesIn(mem).contains(listed.name)) << "another picture";
	}
	GuestMemory none = good;
	none.Put<u32>(0x4f6798, 0);
	EXPECT_EQ(PicturesIn(none).size(), 3u) << "only the map and those of the mission";
}

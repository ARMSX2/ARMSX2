// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Sonic Unleashed: the reader, what comes off its screen, its pictures and the ones that are made of its map.

#include "panels/SonicUnleashed/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <map>
#include <string>

using namespace GamePanelTest;

namespace
{
	struct Edition
	{
		Game game;
		u32 manager, display, map, map_name, draw_map, nothing, list, fills, missions, medals, paused;
	};
	constexpr Edition US = {Game::SonicUnleashed, 0x875ed0, 0x7a63a0, 0x8739a0, 0x814290, 0x4e5e40, 0x4e48b0,
		0x89b424, 0x3caab4, 0x876ef8, 0x8922f0, 0xcbefc4};
	constexpr Edition EUROPE = {Game::SonicUnleashedEurope, 0x875f50, 0x7a6420, 0x873a20, 0x814310, 0x4e5eb0, 0x4e4920,
		0x89b4a4, 0x3cab04, 0x876f78, 0x892370, 0x910004};

	class SonicUnleashed : public testing::TestWithParam<Edition>
	{
	protected:
		const Game GAME = GetParam().game;
	};

	INSTANTIATE_TEST_SUITE_P(Discs, SonicUnleashed, testing::Values(US, EUROPE));

	const Edition& Program() { return SonicUnleashed::GetParam(); }

	constexpr u32 MANAGER = 0x500000, D = 0x1502000, PROJECTS = 0x501000, PROJECT = 0x501100, MEDALS = 0x501200;
	constexpr u32 NODES = 0x510000, NODE = 0x200, NAMES = 0x7a0000, DRAWN = 0x1060008c, SKIPPED = 0x1000008c;
	constexpr u32 MAP = 0x1300000, MATRICES = 0x1301000, MODELS = 0x1310000, ALWAYS_DONE = 0x800bf;

	/// All parts, those of the gauges in the order of their names as in the game, and then the medals.
	const std::vector<std::string> PARTS = {"bg_effect", "cp_boost_base", "cp_boost_line", "cp_rank_time", "cp_rec_time", "cp_ring_counter", "cp_sonic_count",
		"ef_boost_cell01", "ef_boost_cell02", "ef_boost_cell03", "ef_boost_cell04", "ef_boost_cell05", "ef_boost_cell06", "m_ring_counter", "mission_counter",
		"vital_mp_base", "vital_mp_base_ef", "vital_mp_base_ef02"};
	constexpr u32 SUN = 40, MOON = 41;

	/// Each part has a node, and in it all that hangs on it.
	u32 NodeOf(u32 part) { return NODES + part * NODE; }
	u32 LayerOf(u32 part) { return NodeOf(part) + 0x100; }
	u32 LayerOf(const std::string& name) { return LayerOf(u32(std::ranges::find(PARTS, name) - PARTS.begin())); }

	void PutPart(GuestMemory& mem, u32 part, const std::string& name, u32 left, u32 right)
	{
		const u32 node = NodeOf(part), text = NAMES + part * 0x20;
		std::memcpy(&mem.Bytes()[text], name.c_str(), name.size() + 1);
		mem.Put(node, left);
		mem.Put(node + 4, right);
		mem.Put(node + 0xc, text);
		mem.Put(node + 0x14, node + 0x40); // the value, the scene, its instance and its layer
		mem.Put(node + 0x40, node + 0x44);
		mem.Put(node + 0x44 + 0xac, node + 0x48);
		mem.Put(node + 0x48 + 0xc, node + 0x100);
		mem.Put<u32>(node + 0x100 + 0x28, 1);
		mem.Put<u32>(node + 0x100 + 0x44, 0xff00ff00);
		mem.Put<u32>(node + 0x100 + 0x7c, ALWAYS_DONE);
	}

	/// A balanced tree of the parts from `from` to before `until`.
	u32 Tree(GuestMemory& mem, u32 from, u32 until)
	{
		if (from == until)
			return 0;
		const u32 middle = (from + until) / 2;
		PutPart(mem, middle, PARTS[middle], Tree(mem, from, middle), Tree(mem, middle + 1, until));
		return NodeOf(middle);
	}

	void Show(GuestMemory& mem, const std::vector<std::string>& names)
	{
		for (const std::string& name : names)
			mem.Put<u32>(LayerOf(name) + 0x28, 0);
	}

	/// The display with nothing on it.
	GuestMemory Bare()
	{
		GuestMemory mem;
		mem.Put(Program().manager, MANAGER);
		if (Program().game == EUROPE.game)
		{
			mem.Put<u32>(0x875f58, 0x900000);
			mem.Put<u32>(0x900050, 0x910000);
		}
		mem.Put(MANAGER + 0x50, D);
		mem.Put(D + 0x880, Program().display);
		mem.Put<u8>(D + 0xa45, 1);
		mem.Put(D + 0x86c, PROJECTS);
		mem.Put(PROJECTS, PROJECT);
		mem.Put(PROJECT + 0x14, Tree(mem, 0, u32(PARTS.size())));
		mem.Put(Program().fills, DRAWN);
		return mem;
	}

	const std::vector<std::string> GAUGES_OF_THE_DAY = {"cp_boost_base", "cp_boost_line", "cp_ring_counter", "ef_boost_cell01"};

	/// A stage by day.
	GuestMemory ByDay()
	{
		GuestMemory mem = Bare();
		Show(mem, GAUGES_OF_THE_DAY);
		Show(mem, {"cp_rank_time", "cp_rec_time", "cp_sonic_count"});
		mem.Put<s32>(D + 0xa54, 2);
		mem.Put<u32>(D + 0xa58, 1);
		mem.Put<s32>(D + 0xae4, 18);
		mem.Put(D + 0xb08, 3000.0f);
		mem.Put(D + 0xb0c, 300.0f);
		mem.Put(D + 0xb1c, 6000.0f);
		mem.Put(D + 0xb20, 2000.0f);
		mem.Put(D + 0xc04, 75.5f);
		mem.Put(D + 0xc08, 80.0f);
		mem.Put(D + 0xc0c, 70.0f);
		mem.Put(D + 0xc10, 80.0f);
		mem.Put(D + 0xc14, 120.0f);
		return mem;
	}

	/// One packet of a model as it is sent to the vector unit: a strip with a colour each.
	void PutStrip(std::vector<u32>& words, const std::vector<std::array<float, 3>>& places, const std::vector<u32>& colours)
	{
		const u32 count = u32(places.size());
		words.insert(words.end(), {0x01000404, 0x6c018000, 1, 2, 3, 4, 0x78008000 | count << 16});
		for (const auto& place : places)
			for (const float value : place)
				words.push_back(std::bit_cast<u32>(value));
		words.push_back(0x6e00c000 | count << 16);
		words.insert(words.end(), colours.begin(), colours.end());
		words.push_back(0x75008000 | count << 16);
		words.insert(words.end(), count, 0x7c107c10); // looks like the start of something, but is not
		words.push_back(0x17000000);
	}

	/// A model with a mesh for each of these.
	void PutModel(GuestMemory& mem, u32 at, float x, float z, float radius, const std::vector<std::vector<u32>>& meshes)
	{
		mem.Put(at, x);
		mem.Put(at + 8, z);
		mem.Put(at + 0xc, radius);
		mem.Put(at + 0x18, u32(meshes.size()));
		mem.Put(at + 0x1c, at + 0x100);
		for (u32 i = 0; i < meshes.size(); i++)
		{
			std::vector<u32> words = meshes[i];
			words.resize((words.size() + 3) / 4 * 4);
			const u32 mesh = at + 0x200 + i * 0x10, packets = at + 0x400 + i * 0x800;
			mem.Put<u32>(at + 0x100 + i * 8, 2);
			mem.Put(at + 0x100 + i * 8 + 4, mesh);
			mem.Put(mesh + 4, u32(words.size() / 4));
			mem.Put(mesh + 8, packets);
			std::memcpy(&mem.Bytes()[packets], words.data(), words.size() * 4);
		}
	}

	std::vector<u32> Square(float left, float top, float right, float bottom, float y, u32 colour)
	{
		std::vector<u32> words;
		PutStrip(words, {{left, y, top}, {right, y, top}, {left, y, bottom}, {right, y, bottom}}, {colour, colour, colour, colour});
		return words;
	}

	constexpr u32 FLOOR = MODELS, RING = MODELS + 0x10000, ARROW = MODELS + 0x20000;

	/// The matrix of a model that is turned so far to the left.
	void PutMatrix(GuestMemory& mem, u32 at, float degrees, float x, float y)
	{
		const float turn = degrees * 3.14159265f / 180, across = 0.04f * std::cos(turn), up = 0.04f * std::sin(turn);
		const float values[16] = {across, up, 0, 0, 0, 0, 0.04f, 0, up, -across, 0, 0, x, y, -13, 1};
		std::memcpy(&mem.Bytes()[at], values, sizeof(values));
	}

	/// The Werehog's display with the map. He is 10 to the right of the middle of the floor and 20 above it, and looks to the left.
	GuestMemory ByNight()
	{
		GuestMemory mem = Bare();
		Show(mem, {"cp_rec_time", "vital_mp_base"});
		mem.Put(D + 0xc04, 45.7f);
		mem.Put(D + 0xb94, 0.97f);
		mem.Put(D + 0xb98, 0.25f);
		mem.Put(Program().map, MAP);
		mem.Put(MAP, Program().map_name);
		mem.Put(MAP + 0x44, Program().draw_map);
		const u32 objects[] = {FLOOR, RING, ARROW};
		for (u32 i = 0; i < 3; i++)
		{
			mem.Put(MAP + 0x2a0 + i * 0x20 + 8, objects[i]);
			mem.Put(MAP + 0x2a0 + i * 0x20 + 0x14, MATRICES + i * 0x40);
		}
		PutModel(mem, FLOOR, 5, -30, 100, {Square(-45, -80, 55, 20, 0, 0x80000000), Square(-45, 20, 55, 30, 0, 0x80400080)});
		PutModel(mem, RING, 0, 0, 23, {Square(-6, -6, 6, 6, 2, 0x80800000), Square(-12, -12, 12, 12, -3, 0x40008000)});
		// Turned by 90 degrees to the left, what is right on the floor is above on the screen, and what is above is to the left.
		PutMatrix(mem, MATRICES, 90, 3 + 50 * 0.04f, -1.8f - 15 * 0.04f);
		PutMatrix(mem, MATRICES + 0x40, -30, 3, -1.8f);
		PutMatrix(mem, MATRICES + 0x80, 90, 3, -1.8f);
		return mem;
	}

	GuestMemory InTemple()
	{
		GuestMemory mem = ByNight();
		mem.Put<u32>(LayerOf("cp_rec_time") + 0x28, 1);
		mem.Put(D + 0x854, MEDALS);
		mem.Put(MEDALS + 0x14, NodeOf(MOON));
		PutPart(mem, MOON, "cp_mmedal_count", 0, NodeOf(SUN));
		PutPart(mem, SUN, "cp_smedal_count", 0, 0);
		for (const u32 part : {SUN, MOON})
			mem.Put<u32>(LayerOf(part) + 0x28, 0);
		mem.Put<u8>(Program().medals, 3);
		mem.Put<u8>(Program().medals + 1, 7);
		return mem;
	}

	u32 WordAt(const std::vector<u8>& memory, u32 address)
	{
		u32 value;
		std::memcpy(&value, &memory[address], sizeof(value));
		return value;
	}

	s32 Value(const GuestMemory& mem, u32 value) { return mem.Read(Program().game)[Points + value]; }
} // namespace

TEST(GamePanels, SonicUnleashedRecognizesTheEuropeanProgram)
{
	EXPECT_EQ(Identify("SLES-55380", 0x8C913264), Game::SonicUnleashedEurope);
	EXPECT_EQ(Identify("SLES-55380", 0xFB236A46), Game::None);
	EXPECT_EQ(Identify("SLUS-21846", 0x8C913264), Game::None);
}

TEST_P(SonicUnleashed, ShowsWhatTheGameShows)
{
	const Frame day = ByDay().Read(GAME), night = ByNight().Read(GAME), temple = InTemple().Read(GAME);
	ASSERT_EQ(day[Valid], 1);
	ASSERT_EQ(night[Valid], 1);
	ASSERT_EQ(temple[Valid], 1);
	const s32 by_day[] = {0x17, 75500, 80000, 1, 2, 0, 0, 18, 3, 450, 0, 0, 0, 0, 0, 0};
	const s32 by_night[] = {0xa1, 45700, 0, 0, 0, 0, 0, 0, 1, 0, 970, 250, 0, 0, 300, -900};
	const s32 in_temple[] = {0xe0, 45700, 0, 0, 0, 0, 0, 0, 1, 0, 970, 250, 3, 7, 300, -900};
	for (size_t i = 0; i < std::size(by_day); i++)
	{
		EXPECT_EQ(day[Points + i], by_day[i]) << i;
		EXPECT_EQ(night[Points + i], by_night[i]) << i;
		EXPECT_EQ(temple[Points + i], in_temple[i]) << i;
	}
	for (const auto& [field, value] : {std::pair(East, 1000), std::pair(North, -2000), std::pair(MapSide, 10000), std::pair(Turned, -900)})
	{
		EXPECT_EQ(day[field], 0) << field;
		EXPECT_EQ(night[field], value) << field;
		EXPECT_EQ(temple[field], value) << field;
	}
}

TEST_P(SonicUnleashed, HasOnlyThePartsOnTheScreen)
{
	const std::pair<const char*, s32> SHOWS[] = {{"cp_rec_time", UNLEASHED_CLOCK}, {"cp_rank_time", UNLEASHED_TARGET}, {"cp_sonic_count", UNLEASHED_LIVES},
		{"cp_ring_counter", UNLEASHED_BOOST}};
	for (const auto& [name, part] : SHOWS)
	{
		GuestMemory mem = ByDay();
		mem.Put<u32>(LayerOf(name) + 0x28, 1);
		EXPECT_EQ(Value(mem, UNLEASHED_PARTS), 0x17 & ~part) << name;
		mem.Put<u32>(LayerOf(name) + 0x28, 2);
		EXPECT_EQ(Value(mem, UNLEASHED_PARTS), 0x17) << name << " is off the screen because it is here";
		mem.Put<u8>(LayerOf(name) + 0x47, 0);
		EXPECT_EQ(Value(mem, UNLEASHED_PARTS), 0x17 & ~part) << name << " is clear while someone talks";
	}
	for (const char* name : {"m_ring_counter", "mission_counter"})
	{
		GuestMemory mem = ByDay();
		Show(mem, {name});
		mem.Put<s32>(Program().missions, 98);
		mem.Put<s32>(Program().missions + 4, 100);
		EXPECT_EQ(Value(mem, UNLEASHED_PARTS), 0x1f);
		EXPECT_EQ(Value(mem, UNLEASHED_COUNT), 98);
		EXPECT_EQ(Value(mem, UNLEASHED_GOAL), 100);
	}
	GuestMemory mem = ByNight();
	mem.Put<u32>(MAP + 0x24, 1);
	EXPECT_EQ(Value(mem, UNLEASHED_PARTS), 0x21);
	mem = InTemple();
	mem.Put<u32>(LayerOf(SUN) + 0x28, 1);
	EXPECT_EQ(Value(mem, UNLEASHED_PARTS), 0xe0) << "the other medal is there";
	mem.Put<u32>(LayerOf(MOON) + 0x28, 1);
	EXPECT_EQ(Value(mem, UNLEASHED_PARTS), 0xa0);
}

TEST_P(SonicUnleashed, IsInAHurryOnlyWhenItsClockRunsDown)
{
	const struct
	{
		u32 down;
		float time;
		bool clock;
		s32 expected;
	} CASES[] = {{1, 9.99f, true, UNLEASHED_HURRY}, {1, 10.01f, true, 0}, {0, 5, true, 0}, {2, 5, true, 0}, {1, 5, false, 0}};
	for (const auto& [down, time, clock, expected] : CASES)
	{
		GuestMemory mem = ByDay();
		mem.Put(Program().missions + 8, down);
		mem.Put(D + 0xc04, time);
		mem.Put<u32>(LayerOf("cp_rec_time") + 0x28, clock ? 0 : 1);
		EXPECT_EQ(Value(mem, UNLEASHED_PARTS) & UNLEASHED_HURRY, expected) << down << " " << time << " " << clock;
	}
}

TEST_P(SonicUnleashed, GoesByTheFirstOfTwoWithOneName)
{
	// Each name is in the tree twice. The second one is only a pattern that never changes.
	GuestMemory mem = ByDay();
	const u32 clock = u32(std::ranges::find(PARTS, "cp_rec_time") - PARTS.begin());
	constexpr u32 PATTERN = 50;
	PutPart(mem, PATTERN, "cp_rec_time", 0, WordAt(mem.Bytes(), NodeOf(clock) + 4));
	mem.Put(NodeOf(clock) + 4, NodeOf(PATTERN));
	EXPECT_EQ(Value(mem, UNLEASHED_PARTS), 0x17);
	mem.Put<u32>(LayerOf(clock) + 0x28, 1);
	mem.Put<u32>(LayerOf(PATTERN) + 0x28, 0);
	EXPECT_EQ(Value(mem, UNLEASHED_PARTS), 0x16);
	// A tree that leads into itself comes to an end.
	mem.Put(NodeOf(0), NodeOf(0));
	EXPECT_EQ(mem.Read(GAME)[Valid], 0);
	mem = ByDay();
	mem.Put(NodeOf(u32(PARTS.size()) - 1) + 4, WordAt(mem.Bytes(), PROJECT + 0x14));
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
}

TEST_P(SonicUnleashed, KeepsItsNumbersInTheirPlaces)
{
	const struct
	{
		u32 address;
		float value;
		u32 field;
		s32 expected;
	} SHARES[] = {{D + 0xb08, 6000, UNLEASHED_ENERGY, 1000}, {D + 0xb08, 5900, UNLEASHED_ENERGY, 967}, {D + 0xb08, -5, UNLEASHED_ENERGY, 0}, {D + 0xb08, NAN, UNLEASHED_ENERGY, 0},
		{D + 0xb0c, -300, UNLEASHED_ENERGY, 500}, {D + 0xb0c, 9000, UNLEASHED_ENERGY, 0}, {D + 0xb1c, 0, UNLEASHED_ENERGY, 0}, {D + 0xb1c, 12000, UNLEASHED_CELLS, 6}, {D + 0xb1c, 90000, UNLEASHED_CELLS, 6},
		{D + 0xb1c, 0, UNLEASHED_CELLS, 1}, {D + 0xb20, 0, UNLEASHED_CELLS, 6}, {D + 0xb94, 3, UNLEASHED_VITAL, 1000}, {D + 0xb94, NAN, UNLEASHED_VITAL, 0}, {D + 0xb98, 0.6f, UNLEASHED_RAGE, 600},
		{D + 0xc04, -1, UNLEASHED_TIME, 0}, {D + 0xc04, 1e9f, UNLEASHED_TIME, 5999999}, {D + 0xc04, NAN, UNLEASHED_TIME, 0}, {D + 0xc08, 70, UNLEASHED_TARGET_TIME, 70000}};
	for (const auto& [address, value, field, expected] : SHARES)
	{
		GuestMemory mem = ByDay();
		mem.Put(address, value);
		EXPECT_EQ(Value(mem, field), expected) << std::hex << address << " " << value;
	}
	const std::pair<u32, u32> COUNTS[] = {{D + 0xa54, UNLEASHED_LIFE_COUNT}, {D + 0xae4, UNLEASHED_RINGS}, {Program().missions, UNLEASHED_COUNT}, {Program().missions + 4, UNLEASHED_GOAL}};
	for (const auto& [address, field] : COUNTS)
	{
		GuestMemory mem = ByDay();
		mem.Put<s32>(address, 5000);
		EXPECT_EQ(Value(mem, field), field == UNLEASHED_LIFE_COUNT ? 99 : 999);
		mem.Put<s32>(address, -1);
		EXPECT_EQ(Value(mem, field), 0);
	}
	// When all medals are gone, the last of their times stays.
	for (const u32 medal : {3u, 9u, 0xffffffffu})
	{
		GuestMemory mem = ByDay();
		mem.Put(D + 0xa58, medal);
		mem.Put(D + 0xc08, -1.0f);
		EXPECT_EQ(Value(mem, UNLEASHED_MEDAL), 3);
		EXPECT_EQ(Value(mem, UNLEASHED_TARGET_TIME), 120000);
	}
}

TEST_P(SonicUnleashed, HasAPageOnlyInPlay)
{
	const GuestMemory mem = ByDay();
	ExpectRejected<u32>(mem, GAME, Program().manager, 0, "no windows");
	ExpectRejected<u32>(mem, GAME, MANAGER + 0x50, 0, "no display");
	ExpectRejected<u32>(mem, GAME, D + 0x880, 0x7a63a4, "not a display");
	ExpectRejected<u8>(mem, GAME, D + 0xa45, 0, "the goal");
	ExpectRejected<u32>(mem, GAME, Program().paused, 1, "the pause menu");
	ExpectRejected<u32>(mem, GAME, D + 0x86c, 0, "no scenes");
	EXPECT_EQ(Bare().Read(GAME)[Valid], 0) << "nothing is on the screen";
}

TEST_P(SonicUnleashed, ChecksThePauseMenu)
{
	GuestMemory mem = ByDay();
	mem.Put<u32>(Program().paused, 2);
	if (GAME == US.game)
	{
		EXPECT_FALSE(mem.Read(GAME)[Valid]);
		return;
	}
	EXPECT_TRUE(mem.Read(GAME)[Valid]);
	mem.Put<u32>(Program().paused, 3);
	EXPECT_FALSE(mem.Read(GAME)[Valid]);
	mem.Put<u32>(4, 1);
	mem.Put<u32>(0x900050, 0);
	EXPECT_TRUE(mem.Read(GAME)[Valid]);
	mem.Put<u32>(0x50, 0x910000);
	mem.Put<u32>(0x875f58, 0);
	EXPECT_TRUE(mem.Read(GAME)[Valid]);
}

TEST_P(SonicUnleashed, LoadsThePicturesOfEachPlace)
{
	const s32 day = ByDay().Read(GAME)[Scene], night = ByNight().Read(GAME)[Scene];
	EXPECT_GT(day, 0);
	EXPECT_GT(night, 0);
	EXPECT_NE(day, night);
	GuestMemory mem = ByNight();
	std::copy_n(mem.Bytes().begin() + FLOOR, 0x2000, mem.Bytes().begin() + FLOOR + 0x4000);
	mem.Put(MAP + 0x2a8, FLOOR + 0x4000);
	const s32 other = mem.Read(GAME)[Scene];
	EXPECT_NE(other, night) << "another floor";
	// The page tells by the upper half that only the floor is another one.
	EXPECT_EQ(other >> 16, night >> 16);
	EXPECT_NE(day >> 16, night >> 16);
	GuestMemory next = ByNight();
	std::copy_n(next.Bytes().begin() + D, 0x1000, next.Bytes().begin() + D + 0x8000);
	next.Put(MANAGER + 0x50, D + 0x8000);
	EXPECT_NE(next.Read(GAME)[Scene] >> 16, night >> 16) << "another stage";
}

TEST_P(SonicUnleashed, KeepsTheFloorWhileTheMapIsAway)
{
	const s32 day = ByDay().Read(GAME)[Scene], night = ByNight().Read(GAME)[Scene];
	const auto after = [this](const GuestMemory& mem, s32 last) { return Sample(GAME, mem.Bytes(), false, last)[Scene]; };
	EXPECT_EQ(after(ByNight(), night), night);
	EXPECT_EQ(after(ByNight(), day), night);
	EXPECT_EQ(after(ByDay(), night), day) << "what another stage had does not stay";
	for (const auto& [address, value] : {std::pair(MAP + 0x24, 1u), std::pair(MAP + 0x2a8, 0u), std::pair(MAP + 0x2c8, 0u), std::pair(MATRICES, 0u)})
	{
		GuestMemory mem = ByNight();
		mem.Put(address, value);
		EXPECT_EQ(after(mem, night), night) << std::hex << address;
		EXPECT_EQ(after(mem, 0) >> 16, night >> 16) << std::hex << address;
	}
}

TEST_P(SonicUnleashed, HasNoMapThatDoesNotHoldTogether)
{
	const GuestMemory good = ByNight();
	const auto expect_none = [&](u32 address, u32 value, const char* why) {
		GuestMemory mem = good;
		mem.Put(address, value);
		EXPECT_EQ(Value(mem, UNLEASHED_PARTS), 0x21) << why;
	};
	expect_none(Program().map, 0, "no map");
	expect_none(MAP, 0x814294, "not a map");
	for (u32 i = 0; i < 3; i++)
	{
		expect_none(MAP + 0x2a0 + i * 0x20 + 8, 0, "no model");
		expect_none(MAP + 0x2a0 + i * 0x20 + 0x14, 0, "no matrix");
		expect_none(MATRICES + i * 0x40, std::bit_cast<u32>(0.1f), "another size");
		expect_none(MATRICES + i * 0x40 + 0x30, std::bit_cast<u32>(NAN), "nowhere");
		expect_none(MATRICES + i * 0x40 + 0x34, std::bit_cast<u32>(5000.0f), "far away");
	}
	for (const float radius : {0.5f, 5000.0f, NAN})
		expect_none(FLOOR + 0xc, std::bit_cast<u32>(radius), "no such floor");
	expect_none(FLOOR, std::bit_cast<u32>(NAN), "no middle");
	expect_none(FLOOR + 8, std::bit_cast<u32>(1e6f), "far away");
}

TEST_P(SonicUnleashed, TakesItsDisplayOff)
{
	constexpr u32 RINGS = Bit(Item::Money), GAUGES = Bit(Item::Energy);
	struct Case
	{
		u32 items;
		std::vector<std::string> off;
		bool fills = false, map = false, medals = false;
	};
	const std::pair<GuestMemory, std::vector<Case>> CASES[] = {
		{ByDay(), {{Bit(Item::Clock), {"cp_rec_time"}}, {Bit(Item::Rank), {"cp_rank_time"}}, {Bit(Item::Party), {"cp_sonic_count"}}, {RINGS, {}},
					{GAUGES, {}, true}, {RINGS | GAUGES, GAUGES_OF_THE_DAY, true}}},
		{InTemple(), {{GAUGES, {"vital_mp_base"}, true}, {Bit(Item::Map), {}, false, true}, {Bit(Item::Score), {}, false, false, true}}},
	};
	for (const auto& [good, cases] : CASES)
	{
		// The marks do not come back by themselves, so they are clear before.
		GuestMemory clear = good;
		for (u32 part = 0; part < 60; part++)
			clear.Put(LayerOf(part) + 0x7c, WordAt(good.Bytes(), LayerOf(part) + 0x7c) & ~0x80001u);
		ExpectTheReaderDoesNotNotice(GAME, clear.Bytes());
		for (const Case& c : cases)
		{
			std::vector<u8> memory = good.Bytes();
			OwnDisplay display;
			EXPECT_EQ(display.Update(GAME, memory, c.items, false), !c.off.empty() || c.fills || c.map || c.medals) << c.items;
			for (const std::string& name : PARTS)
			{
				const bool off = std::ranges::find(c.off, name) != c.off.end();
				EXPECT_EQ(WordAt(memory, LayerOf(name) + 0x28), off ? 2 : WordAt(good.Bytes(), LayerOf(name) + 0x28)) << name;
				EXPECT_EQ(WordAt(memory, LayerOf(name) + 0x7c), off ? 0xbeu : ALWAYS_DONE) << name << " is worked out again";
			}
			EXPECT_EQ(WordAt(memory, Program().fills), c.fills ? SKIPPED : DRAWN);
			if (WordAt(good.Bytes(), Program().map))
			{
				EXPECT_EQ(WordAt(memory, MAP + 0x44), c.map ? Program().nothing : Program().draw_map);
				EXPECT_EQ(WordAt(memory, LayerOf(SUN) + 0x28), c.medals ? 2u : 0u);
				EXPECT_EQ(WordAt(memory, LayerOf(MOON) + 0x28), c.medals ? 2u : 0u);
			}
		}
		// Nothing is written while the page of the buttons is up.
		{
			std::vector<u8> left = good.Bytes();
			OwnDisplay other = AfterLoading();
			EXPECT_FALSE(other.Update(GAME, left, 0, false));
			EXPECT_EQ(left, good.Bytes());
		}
		// A state saved with all of it off has it back after it is loaded, but for the marks that the game sets itself.
		std::vector<u8> memory = good.Bytes();
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, memory, ~0u, false));
		OwnDisplay later = AfterLoading();
		EXPECT_TRUE(later.Update(GAME, memory, 0, false));
		for (u32 part = 0; part < 60; part++)
			EXPECT_EQ(WordAt(memory, LayerOf(part) + 0x28), WordAt(good.Bytes(), LayerOf(part) + 0x28)) << part;
		EXPECT_EQ(WordAt(memory, Program().fills), DRAWN);
		EXPECT_EQ(WordAt(memory, MAP + 0x44), WordAt(good.Bytes(), MAP + 0x44));
	}
	// The mission's counts.
	for (const char* name : {"m_ring_counter", "mission_counter"})
	{
		GuestMemory mem = ByDay();
		Show(mem, {name});
		std::vector<u8> memory = mem.Bytes();
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, memory, Bit(Item::Goal), false));
		EXPECT_EQ(WordAt(memory, LayerOf(name) + 0x28), 2u);
	}
}

TEST_P(SonicUnleashed, WritesNothingToALayerThatIsGone)
{
	// The display goes after a stage. What was the layer of its clock belongs to something else, which has a 2 there by chance.
	constexpr u32 CLOCK = Bit(Item::Clock);
	std::vector<u8> memory = ByDay().Bytes();
	OwnDisplay display;
	ASSERT_TRUE(display.Update(GAME, memory, CLOCK, false));
	ASSERT_EQ(WordAt(memory, LayerOf("cp_rec_time") + 0x28), 2u);
	std::memset(&memory[MANAGER + 0x50], 0, 4);
	std::vector<u8> still_there = memory;
	const u32 holder = LayerOf("cp_rec_time") - 0x100 + 0x48 + 0xc;
	std::memset(&memory[holder], 0, 4);
	const std::vector<u8> before = memory;
	OwnDisplay other = display;
	EXPECT_FALSE(display.Update(GAME, memory, 0, false));
	EXPECT_EQ(memory, before);
	// While it is still that layer, the clock comes back.
	EXPECT_TRUE(other.Update(GAME, still_there, 0, false));
	EXPECT_EQ(WordAt(still_there, LayerOf("cp_rec_time") + 0x28), 0u);
}

TEST_P(SonicUnleashed, LeavesOtherThingsAlone)
{
	const auto expect_untouched = [this](u32 address, u32 value, u32 items, const char* why) {
		GuestMemory mem = ByNight();
		mem.Put(address, value);
		std::vector<u8> memory = mem.Bytes();
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, memory, items, false)) << why;
		EXPECT_EQ(memory, mem.Bytes()) << why;
	};
	expect_untouched(Program().fills, 0x24020001, ~0u, "another program");
	expect_untouched(D + 0x880, 0, ~0u, "not a display");
	expect_untouched(LayerOf("cp_rec_time") + 0x28, 1, Bit(Item::Clock), "the game hides it itself");
	expect_untouched(LayerOf("cp_rec_time") + 0x28, 7, Bit(Item::Clock), "no such number");
	expect_untouched(MAP + 0x44, 0x4e5e44, Bit(Item::Map), "another function");
	expect_untouched(MAP, 0, Bit(Item::Map), "not a map");
}

// ---- The pictures ----

namespace
{
	struct Kept
	{
		const char* name;
		int width, height, depth;
		u32 pixels, colours; // the checksums; without the second one, the first is of both
	};
	constexpr Kept KEPT[] = {{"cp_sonic_00", 64, 64, 4, 0x85c34caf, 0xd964459c},
		{"cp_sonic_03", 64, 64, 8, 0x61d0a7d7, 0x9dd6e82c},
		{"cp_sonic_04", 64, 64, 8, 0x12648021, 0xf9a4da3a},
		{"cp_sonic_06", 128, 64, 4, 0x9174f3f5, 0x99e5dc64},
		{"cp_sonic_10", 256, 128, 8, 0x20fc8f90, 0},
		{"cp_sonic_16", 32, 32, 4, 0x835f0f28, 0x77cc4340},
		{"cp_evil_04", 64, 64, 8, 0x23856406, 0x6b92288d},
		{"cp_evil_05", 64, 64, 4, 0x2ad973e2, 0x83d87eb3},
		{"cp_ev_guage00", 64, 64, 8, 0x9f2e7066, 0xf36ffbf5},
		{"cp_ev_guage01", 64, 64, 8, 0x473aeb36, 0x32d17fc0},
		{"cp_sonic_03", 64, 64, 8, 0x4fd357de, 0xbeac3edc},
		{"ecp_medal_num01", 64, 64, 4, 0x8b6e6e37, 0xc894077b},
		{"ecp_medal_num02", 32, 32, 4, 0xd90bba6c, 0x6ce57cbd},
		{"ui_sun_medals", 128, 64, 8, 0x6cc762cb, 0},
		{"ui_moon_medals", 128, 64, 8, 0x00993b7d, 0}};
	constexpr u32 ENTRIES = 0x600000, FILES = 0x1400000, FILE_SIZE = 0x9000;

	u32 EntryOf(size_t i) { return ENTRIES + u32(i) * 0x40; }
	u32 DataOf(size_t i) { return FILES + u32(i) * FILE_SIZE; }

	/// The game's list, with each name cut off after 15 letters. Two of the pictures have the same one.
	GuestMemory WithPictures()
	{
		GuestMemory mem = ByNight();
		mem.Put(Program().list + 4, EntryOf(0));
		for (size_t i = 0; i < std::size(KEPT); i++)
		{
			const Kept& kept = KEPT[i];
			const u32 colours = 4u << kept.depth, size = u32(kept.width * kept.height * kept.depth / 8);
			mem.Put(EntryOf(i) + 4, i + 1 == std::size(KEPT) ? Program().list : EntryOf(i + 1));
			mem.Put(EntryOf(i) + 0xc, DataOf(i));
			mem.Put(EntryOf(i) + 0x10, colours + size);
			const std::string file = (std::string(kept.name) + ".svr").substr(0, 15);
			std::memcpy(&mem.Bytes()[EntryOf(i) + 0x18], file.c_str(), file.size() + 1);
			std::vector<u8> pixels(size, 0x11), palette(colours, 0x80);
			if (kept.colours)
			{
				ForceChecksum(pixels, kept.pixels);
				ForceChecksum(palette, kept.colours);
			}
			else
			{
				pixels.insert(pixels.end(), palette.begin(), palette.end());
				ForceChecksum(pixels, kept.pixels);
				std::copy(pixels.end() - colours, pixels.end(), palette.begin());
				pixels.resize(size);
			}
			std::ranges::copy(palette, mem.Bytes().begin() + DataOf(i));
			std::ranges::copy(pixels, mem.Bytes().begin() + DataOf(i) + colours);
		}
		return mem;
	}

	std::multimap<std::string, Picture> PicturesIn(const GuestMemory& mem)
	{
		GuestMemory copy = mem;
		std::vector<Snapshot> shots = TexturesInMemory(Program().game, ~0u);
		CaptureMain(shots, copy.Bytes());
		Collector out;
		PublishTextures(shots, out.Sink());
		std::multimap<std::string, Picture> pictures;
		for (const Picture& picture : out.pictures)
			pictures.emplace(picture.name, picture);
		return pictures;
	}

	bool IsClose(u32 colour, u32 expected)
	{
		for (u32 shift = 0; shift < 32; shift += 8)
		{
			if (std::abs(s32(colour >> shift & 255) - s32(expected >> shift & 255)) > 2)
				return false;
		}
		return true;
	}

	/// What is at a place of a square picture, from its middle in the units of its map.
	u32 PixelAt(const Picture& picture, float x, float z, float radius)
	{
		const auto at = [&](float v) { return int((v / radius + 1) * picture.width / 2); };
		return picture.pixels[at(z) * picture.width + at(x)];
	}
} // namespace

TEST_P(SonicUnleashed, FindsThePicturesOfSonicUnleashed)
{
	const GuestMemory good = WithPictures();
	const std::multimap<std::string, Picture> pictures = PicturesIn(good);
	EXPECT_EQ(pictures.size(), std::size(KEPT) + 2) << "and the floor and the ring";
	for (size_t i = 0; i < std::size(KEPT); i++)
	{
		const Kept& kept = KEPT[i];
		SCOPED_TRACE(kept.name);
		const size_t all = pictures.count(kept.name);
		ASSERT_GE(all, 1u);
		const Picture& picture = pictures.find(kept.name)->second;
		EXPECT_EQ(picture.width, kept.width);
		EXPECT_EQ(picture.height, kept.height);
		for (const u32 at : {EntryOf(i) + 0x18 + 14, EntryOf(i) + 0x11, EntryOf(i) + 0xf, DataOf(i) + 5, DataOf(i) + (4 << kept.depth) + 9})
		{
			if (at == EntryOf(i) + 0x18 + 14 && std::strlen(kept.name) + 4 < 15)
				continue;
			GuestMemory mem = good;
			mem.Bytes()[at] ^= at == EntryOf(i) + 0x11 ? 0xff & WordAt(good.Bytes(), at) : 0x40;
			EXPECT_EQ(PicturesIn(mem).count(kept.name), all - 1) << std::hex << at;
		}
	}
	EXPECT_EQ(PicturesIn(ByDay()).size(), 0u);
	// A list that leads back into itself comes to an end.
	GuestMemory mem = good;
	mem.Put(EntryOf(4) + 4, EntryOf(2));
	EXPECT_EQ(PicturesIn(mem).size(), 5u + 2);
}

TEST_P(SonicUnleashed, DrawsTheMapOfSonicUnleashed)
{
	const std::multimap<std::string, Picture> pictures = PicturesIn(ByNight());
	ASSERT_EQ(pictures.size(), 2u);
	const Picture &floor = pictures.find("floor")->second, &ring = pictures.find("ring")->second;
	EXPECT_EQ(floor.width, 800);
	EXPECT_EQ(floor.height, 800);
	EXPECT_EQ(PixelAt(floor, 0, 0, 100), 0xff000000) << "the floor itself is black";
	EXPECT_EQ(PixelAt(floor, 49, 49, 100), 0xff000000);
	EXPECT_EQ(PixelAt(floor, 51, 0, 100), 0u) << "beside it";
	EXPECT_EQ(PixelAt(floor, 0, -51, 100), 0u);
	EXPECT_TRUE(IsClose(PixelAt(floor, 0, 55, 100), 0xffff0080)) << "the rim";
	EXPECT_EQ(PixelAt(floor, 0, 61, 100), 0u);
	EXPECT_EQ(ring.width, 512);
	EXPECT_EQ(PixelAt(ring, 0, 0, 24), 0xff0000ff) << "the higher one is above";
	EXPECT_TRUE(IsClose(PixelAt(ring, 10, 10, 24), 0x8000ff00)) << "half of it goes through";
	EXPECT_EQ(PixelAt(ring, 13, 0, 24), 0u);
}

TEST_P(SonicUnleashed, TheRimOfTheFloorOfSonicUnleashedIsLight)
{
	GuestMemory mem = ByNight();
	PutModel(mem, FLOOR, 5, -30, 100, {Square(-45, -80, 55, 20, 0, 0x80000000), Square(-45, 20, 55, 30, 0, 0x80000040)});
	const std::multimap<std::string, Picture> pictures = PicturesIn(mem);
	EXPECT_TRUE(IsClose(PixelAt(pictures.find("floor")->second, 0, 55, 100), 0x80ff0000)) << "half as bright is half clear";
}

TEST_P(SonicUnleashed, WhatGoesThroughOnTheRingOfSonicUnleashedShowsWhatIsBelow)
{
	GuestMemory mem = ByNight();
	PutModel(mem, RING, 0, 0, 23, {Square(-6, -6, 6, 6, 2, 0x40000080), Square(-12, -12, 12, 12, -3, 0x80800000)});
	const std::multimap<std::string, Picture> pictures = PicturesIn(mem);
	EXPECT_TRUE(IsClose(PixelAt(pictures.find("ring")->second, 0, 0, 24), 0xff800080));
}

TEST_P(SonicUnleashed, GoesByTheColoursOfTwoWithOneName)
{
	// One with the same pixels and other colours comes first.
	const size_t i = std::ranges::find_if(KEPT, [](const Kept& kept) { return kept.colours != 0; }) - KEPT;
	ASSERT_LT(i, std::size(KEPT));
	GuestMemory mem = WithPictures();
	const u32 other = EntryOf(std::size(KEPT)), data = DataOf(std::size(KEPT));
	std::copy_n(mem.Bytes().begin() + EntryOf(i), 0x40, mem.Bytes().begin() + other);
	std::copy_n(mem.Bytes().begin() + DataOf(i), FILE_SIZE, mem.Bytes().begin() + data);
	mem.Bytes()[data + 5] ^= 0x40;
	mem.Put(other + 0xc, data);
	mem.Put(other + 4, WordAt(mem.Bytes(), Program().list + 4));
	mem.Put(Program().list + 4, other);
	EXPECT_EQ(PicturesIn(mem).size(), std::size(KEPT) + 2);
}

TEST_P(SonicUnleashed, PassesByAStripWithoutCorners)
{
	std::vector<u32> nothing;
	PutStrip(nothing, {}, {});
	GuestMemory mem = ByNight();
	PutModel(mem, RING, 0, 0, 23, {Square(-6, -6, 6, 6, 2, 0x80800000), nothing});
	EXPECT_EQ(PicturesIn(mem).count("ring"), 0u) << "a mesh of nothing else";
	std::vector<u32> after = nothing;
	const std::vector<u32> square = Square(-12, -12, 12, 12, -3, 0x80008000);
	after.insert(after.end(), square.begin(), square.end());
	PutModel(mem, RING, 0, 0, 23, {Square(-6, -6, 6, 6, 2, 0x80800000), after});
	const std::multimap<std::string, Picture> pictures = PicturesIn(mem);
	ASSERT_EQ(pictures.count("ring"), 1u);
	EXPECT_EQ(PixelAt(pictures.find("ring")->second, 0, 0, 24), 0xff0000ff);
	EXPECT_EQ(PixelAt(pictures.find("ring")->second, 9, 9, 24), 0xff00ff00);
}

TEST_P(SonicUnleashed, DrawsNoBrokenModel)
{
	const auto expect_missing = [](u32 address, u32 value, const char* name, const char* why) {
		GuestMemory mem = ByNight();
		mem.Put(address, value);
		const std::multimap<std::string, Picture> pictures = PicturesIn(mem);
		EXPECT_EQ(pictures.size(), 1u) << why;
		EXPECT_EQ(pictures.count(name), 0u) << why;
	};
	for (const auto& [model, name] : {std::pair{FLOOR, "floor"}, std::pair{RING, "ring"}})
	{
		expect_missing(model + 0x18, 0, name, "no meshes");
		expect_missing(model + 0x18, 17, name, "too many");
		expect_missing(model + 0x1c, 0, name, "no list");
		expect_missing(model + 0x104, 0, name, "no mesh");
		expect_missing(model + 0x204, 0, name, "nothing in it");
		expect_missing(model + 0x204, 0x4001, name, "too much in it");
		expect_missing(model + 0x208, 0, name, "nowhere");
		expect_missing(model + 0x208, 0x1fffff0, name, "past the end");
		expect_missing(model + 0x204, 2, name, "it ends in the middle of a strip");
		expect_missing(model + 0x400 + 24, 0x78ff8000, name, "more than there is");
	}
	expect_missing(FLOOR + 0xc, 0, "floor", "no size");
	// A whole mesh at the end of the memory, and then one that says it is longer.
	for (const u32 more : {0u, 1u})
	{
		GuestMemory mem = ByNight();
		std::copy_n(mem.Bytes().begin() + RING + 0x400, WordAt(mem.Bytes(), RING + 0x204) * 16, mem.Bytes().end() - 0x1000);
		mem.Put(RING + 0x208, u32(mem.Bytes().size()) - 0x1000);
		mem.Put(RING + 0x204, 0x100 + more);
		EXPECT_EQ(PicturesIn(mem).count("ring"), more ? 0u : 1u);
	}
	for (const u32 meshes : {16u, 17u})
	{
		GuestMemory mem = ByNight();
		PutModel(mem, RING, 0, 0, 23, std::vector(meshes, Square(-6, -6, 6, 6, 2, 0x80800000)));
		EXPECT_EQ(PicturesIn(mem).count("ring"), meshes == 16 ? 1u : 0u);
	}
}

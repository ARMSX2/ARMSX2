// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The panel of Jak II and Jak 3.

#include "panels/Jak/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"
#include "GamePanels/Panel.h"

#include <cmath>
#include <string>

using namespace GamePanelTest;

namespace
{
	/// Where one of the games has its symbols and fields. An address of a symbol's value is one less than the symbol.
	struct Places
	{
		Game game;
		bool third;
		u32 nil, play, active, city;
		u32 target, info, settings, minimap, bigmap, bigmaps, levels, load_state, text, mode, menu, camera;
		u32 target_type, info_type, settings_type, levels_type, fact_type, control_type, gun_type, minimap_type, bigmap_type, text_type,
			node_type, actor_type, load_info_type, page_type, texture_type, pilot_type, camera_type;
		u32 nothing;
		u32 gun, gems, orbs, dark, features, secrets, ammo, nodes, wanted, movie, shade, may_pause, visible_level, checkpoint;
		u32 first_level, level_size, level_count, level_pages, map_number, marks, mark_class;
	};

	constexpr Places SECOND = {Game::Jak2, false, 0x143201, 0x13c6d1, 0x13c511, 0x13c259, 0x148e20, 0x1435f8, 0x148fd8, 0x13f118, 0x142f78,
		0x14a6c0, 0x148d70, 0x13c408, 0x147818, 0x1434c8, 0x1469b0, 0x14a738, 0x143dd8, 0x142048, 0x13f460, 0x143c50, 0x140f9c, 0x146dc8, 0x1433cc,
		0x143a78, 0x149590, 0x148b50, 0x149bc8, 0x146400, 0x13e2e8, 0x1432d8, 0x1496b4, 0x148d98, 0x14842c, 0x16b324, 0x8a0, 0x60, 0x68, 0x74, 0x7c,
		0x8c, 0xa0, 0xf8, 0x214, 0x28, 0x58, 0x64, 0x6c, 0xec, 0x100, 0x1470, 6, 0x80, 0xe8, 0x110, 0x18};
	constexpr Places THIRD = {Game::Jak3, true, 0x144c01, 0x145209, 0x146279, 0x148535, 0x146fcc, 0x146958, 0x147610, 0x14a508, 0x14629c,
		0x1461e4, 0x146034, 0x146cb8, 0x14616c, 0x145224, 0x147640, 0x146058, 0x146e04, 0x146944, 0x1461ec, 0x146014, 0x146c7c, 0x146e90, 0x14a10c,
		0x1461c4, 0x1461e8, 0x146178, 0x146588, 0x147198, 0x146030, 0x144cd8, 0x145f30, 0x14538c, 0x146054, 0x15cd44, 0x988, 0x60, 0x68, 0x80, 0x94,
		0xc4, 0xd8, 0x194, 0x2b4, 0x20, 0x50, 0x64, 0x258, 0x188, 0x140, 0x1530, 10, 0xa0, 0x6c, 0x128, 0x1c};
	constexpr Places EUROPE = {Game::Jak3Europe, true, 0x144d01, 0x145309, 0x146379, 0x148635, 0x1470cc, 0x146a58, 0x147710, 0x14a608, 0x14639c,
		0x1462e4, 0x146134, 0x146db8, 0x14626c, 0x145324, 0x147740, 0x146158, 0x146f04, 0x146a44, 0x1462ec, 0x146114, 0x146d7c, 0x146f90, 0x14a20c,
		0x1462c4, 0x1462e8, 0x146278, 0x146688, 0x147298, 0x146130, 0x144dd8, 0x146030, 0x14548c, 0x146154, 0x15ce44, 0x988, 0x60, 0x68, 0x80, 0x94,
		0xc4, 0xd8, 0x194, 0x2b4, 0x20, 0x50, 0x64, 0x258, 0x188, 0x140, 0x1530, 10, 0xa0, 0x6c, 0x128, 0x1c};

	// Objects of the made-up memory. They lie at the odd multiples of four, behind the word with their type.
	constexpr u32 TARGET = 0x900004, FACT = 0x902004, CONTROL = 0x903004, GUN = 0x904004, INFO = 0x905004, SETTINGS = 0x906004;
	constexpr u32 LEVELS = 0x910004, LOAD_STATE = 0x930004, TEXTS = 0x931004, BIGMAP = 0x932004, PILOT = 0x933004, NODES = 0x934004;
	constexpr u32 MINIMAP = 0x940000, MARKS = 0x942004, BIGMAPS = 0x943000, SEEN = 0x944000, CHECKPOINT = 0x946004, KINDS = 0x948000;
	constexpr u32 ENTRIES = 0x94a000, ACTORS = 0x950000, STRINGS = 0x960000, CAMERA = 0x968004, LEVEL_INFOS = 0x970004, TYPES = 0xa00004;
	constexpr u32 LEVEL_NAME = 0x150001; // the symbols of made-up levels, 0x100 apart

	constexpr float METRE = 4096;
	constexpr float CITY_WEST = -640 * METRE, CITY_NORTH = -1088 * METRE;

	class Jak : public GuestMemory
	{
	public:
		const Places& p;

		explicit Jak(const Places& p)
			: p(p)
		{
			Put<u32>(p.nil - 1, p.nil);
			for (const auto& [value, type, object] : {std::tuple(p.target, p.target_type, TARGET), {p.info, p.info_type, INFO},
					 {p.settings, p.settings_type, SETTINGS}, {p.levels, p.levels_type, LEVELS}, {p.text, p.text_type, TEXTS},
					 {p.bigmap, p.bigmap_type, BIGMAP}, {p.camera, p.camera_type, CAMERA}, {0u, p.fact_type, FACT}, {0u, p.control_type, CONTROL}, {0u, p.gun_type, GUN},
					 {0u, p.pilot_type, PILOT}, {0u, p.minimap_type, MARKS}})
			{
				SetType(object, type);
				if (value)
					Put<u32>(value, object);
			}
			for (const u32 type : {p.node_type, p.actor_type, p.load_info_type, p.page_type, p.texture_type})
				Put<u32>(type, TYPES + type % 0x10000 * 2);
			Put<u32>(p.load_state, LOAD_STATE);
			Put<u32>(p.minimap, MINIMAP);
			Put<u32>(p.bigmaps, BIGMAPS);
			Put<u32>(MINIMAP + p.marks, MARKS);
			Put<u32>(MARKS + 0x14, p.nil);
			Put<u32>(p.mode, p.play);
			Put<u32>(p.menu, p.nil);

			Put<u32>(TARGET + 0x9c, FACT);
			Put<u32>(TARGET + 0x7c, CONTROL);
			Put<u32>(TARGET + p.gun, GUN);
			Put(FACT + 0x4c, 6.5f);
			Put(FACT + 0x50, 8.0f);
			Put<u32>(Setting(p.movie), p.nil);
			Put<u32>(Setting(p.may_pause), p.nil + 4);
			Put(INFO + p.gems, 37.0f);
			Put(INFO + p.orbs, 12.0f);
			Put(INFO + p.dark, 62.6f);
			if (p.third)
				Put(INFO + p.dark + 8, 41.2f);
			Put<u32>(INFO + p.wanted, p.nil);
			Put<u32>(INFO + p.nodes, NODES);
			Put<u32>(INFO + p.checkpoint, CHECKPOINT);
			PutPlace(-600 * METRE, -1000 * METRE);
			LookTo(0);

			// Four pixels to a metre as in the city, for all maps.
			for (u32 i = 0; i < 24; i++)
				PutMap(i, CITY_WEST, CITY_NORTH, 4 * METRE);
			for (u32 i = 0; i < p.level_count; i++)
				Put<u32>(Level(i), p.nil);
			Put<u32>(BIGMAP + 0x24, SEEN);
			SetLevel(0, LEVEL_NAME, p.third ? 0 : 20);
			Enter(LEVEL_NAME);
			PutReach(100 * METRE);
		}

		u32 Setting(u32 field) const { return SETTINGS + 0xc + field; }
		u32 Level(u32 i) const { return LEVELS + p.first_level + i * p.level_size; }
		void SetType(u32 object, u32 type)
		{
			Put<u32>(type, TYPES + type % 0x10000 * 2);
			Put<u32>(object - 4, TYPES + type % 0x10000 * 2);
		}

		void PutPlace(float x, float z, float turn = 0)
		{
			Put(CONTROL + 0xc, x);
			Put(CONTROL + 0x14, z);
			PutTurn(CONTROL, turn);
		}

		/// A turn around the upright axis, in degrees. At 0 he looks along z, which goes down on the maps.
		void PutTurn(u32 root, float turn)
		{
			Put(root + 0x20, std::sin(turn * 3.14159265f / 360));
			Put(root + 0x28, std::cos(turn * 3.14159265f / 360));
		}

		/// Turns the camera, in degrees clockwise from the top of the maps, and lets it look down so far.
		void LookTo(float turn, float down = 0)
		{
			const float side = turn * 3.14159265f / 180, below = down * 3.14159265f / 180;
			Put(CAMERA + 0x18c, -std::sin(side));
			Put(CAMERA + 0x190, std::cos(side) * std::sin(below));
			Put(CAMERA + 0x194, -std::cos(side) * std::cos(below));
		}

		void PutMap(u32 number, float left, float top, float unit)
		{
			Put(BIGMAPS + number * 16, left);
			Put(BIGMAPS + number * 16 + 4, top);
			Put(BIGMAPS + number * 16 + 8, unit);
		}

		/// Loads a level that has this map.
		void SetLevel(u32 place, u32 name, s32 map)
		{
			const u32 info = LEVEL_INFOS + place * 0x200;
			SetType(info, p.load_info_type);
			Put<u32>(name - 1, info);
			Put<s32>(info + p.map_number, map);
			Put<u32>(Level(place), name);
			Put<u32>(Level(place) + 0x10, p.active);
		}

		void Enter(u32 name)
		{
			Put<u32>(LOAD_STATE + p.visible_level, name);
			if (!p.third)
				Put<s32>(BIGMAP + 0x10, Get<s32>(Get<u32>(name - 1) + p.map_number));
		}

		/// How far the small map reaches.
		void PutReach(float reach)
		{
			Put(MINIMAP + 0xdc, 0.5f);
			if (p.third)
			{
				Put(MINIMAP + 0x110, 16384.0f);
				Put(MINIMAP + 0x124, reach / 50 / 16384);
			}
			else
				Put(MINIMAP + 0xd4, reach / 50 / 16384);
		}

		void PutText(u32 at, std::string_view text)
		{
			Put<u32>(at, static_cast<u32>(text.size()));
			std::copy(text.begin(), text.end(), Bytes().begin() + at + 4);
		}

		/// Adds a step of the story. The numbers begin at 1.
		u32 AddNode(u8 task, std::string_view text, std::initializer_list<u16> after = {})
		{
			const u32 number = std::max(1u, Get<u32>(NODES)), node = 0x980004 + number * 0x80;
			Put<u32>(NODES, number + 1);
			Put<u32>(NODES + 12 + number * 4, node);
			SetType(node, p.node_type);
			Put<u8>(node + 4, task);
			Put<u32>(node + 0x2c, p.nil);
			u32 at = node + 0x14;
			for (const u16 before : after)
			{
				Put<u16>(at, before);
				at += 2;
			}
			if (!text.empty())
			{
				const u32 count = Get<u32>(TEXTS), string = STRINGS + 4 + number * 0x100;
				Put<u32>(TEXTS, count + 1);
				Put<u32>(TEXTS + 12 + count * 8, 1000 + number);
				Put<u32>(TEXTS + 16 + count * 8, string);
				PutText(string, text);
				Put<u32>(node + 0x44, 1000 + number);
			}
			return node;
		}
		void Close(u32 node) { Put<u32>(node + 0x10, 1); }

		/// Adds a mark at a fixed place. Returns its entry, and its kind is at Kind(entry).
		u32 AddMark(float x, float z, u32 flags, u8 column = 0, u8 row = 4, u32 color = 0x80004000)
		{
			u32 last = MARKS + 0x14, number = 0;
			while (Get<u32>(last) != p.nil)
				last = Get<u32>(last), number++;
			const u32 entry = ENTRIES + number * 0x50, kind = KINDS + number * 0x30, place = ACTORS + number * 0x200;
			Put<u32>(last, entry);
			Put<u32>(entry, p.nil);
			Put<u32>(entry + 0x10, place);
			Put(entry + 0x14, 1.0f);
			Put<u32>(entry + p.mark_class, kind);
			if (p.third)
				Put<u32>(kind + 0x10, flags);
			else
				Put<u16>(kind + 0x10, flags);
			Put<u8>(kind + 0x18, column);
			Put<u8>(kind + 0x19, row);
			Put<u32>(kind + 0x20, color);
			Put(place, x);
			Put(place + 8, z);
			return entry;
		}
		u32 Kind(u32 entry) const { return Get<u32>(entry + p.mark_class); }

		/// Makes a character of the game with a place and a direction. Returns the word that leads to it.
		u32 AddCharacter(u32 number, float x, float z, float turn = 0)
		{
			const u32 holder = 0x9a0000 + number * 0x1000, process = holder + 0x104, root = holder + 0x204;
			Put<u32>(holder, process);
			Put<u32>(process + 0x28, 500 + number);
			Put<u32>(process + 0x7c, root);
			Put(root + 0xc, x);
			Put(root + 0x14, z);
			PutTurn(root, turn);
			return holder;
		}
		void Follow(u32 entry, u32 holder)
		{
			Put<u32>(entry + 0x10, p.nil + 4);
			PutHandle(entry + 8, holder);
		}
		void PutHandle(u32 at, u32 holder)
		{
			Put<u32>(at, holder);
			Put<u32>(at + 4, Get<u32>(Get<u32>(holder) + 0x28));
		}

		template <typename T>
		T Get(u32 at) const
		{
			T value;
			std::memcpy(&value, &Bytes()[at], sizeof(value));
			return value;
		}
		Frame Read() const { return GuestMemory::Read(p.game); }
	};

	class BothJaks : public testing::TestWithParam<const Places*>
	{
	protected:
		const Places& p = *GetParam();
	};
	INSTANTIATE_TEST_SUITE_P(GamePanels, BothJaks, testing::Values(&SECOND, &THIRD, &EUROPE), [](const auto& info) {
		return info.param == &EUROPE ? "Jak3Europe" : info.param->third ? "Jak3" : "Jak2";
	});

	class Jak3Discs : public BothJaks
	{
	protected:
		const u32 shift = p.game == Game::Jak3Europe ? 0x100 : 0;
	};
	INSTANTIATE_TEST_SUITE_P(GamePanels, Jak3Discs, testing::Values(&THIRD, &EUROPE));

	std::string Text(const Frame& f)
	{
		std::string text(JAK_TEXT_SIZE * 4, 0);
		std::memcpy(text.data(), &f[Points + JAK_TEXT], text.size());
		return text.substr(0, text.find('\0'));
	}

	struct Mark
	{
		float right, down; // in pixels of the map, from its middle
		u32 look;
		friend bool operator==(const Mark&, const Mark&) = default;
		friend void PrintTo(const Mark& m, std::ostream* to) { *to << m.right << " " << m.down << " " << std::hex << m.look; }
	};
	std::vector<Mark> MarksOf(const Frame& f)
	{
		std::vector<Mark> marks;
		for (u32 i = 0; i < static_cast<u32>(f[Nearby]); i++)
		{
			const u32 at = Points + JAK_MARKS + 2 * i;
			marks.push_back({PointX(f[at]) / 16.0f, PointY(f[at]) / 16.0f, static_cast<u32>(f[at + 1])});
		}
		return marks;
	}
	constexpr u32 GREEN = 0x00800000, GOAL = GREEN | 24; // the largest dot but one, as AddMark has it

	std::pair<s32, s32> Rounds(const Frame& f, u32 kind) { return {f[Points + kind] >> 16, f[Points + kind] & 0xffff}; }
	using Pair = std::pair<s32, s32>;
} // namespace

TEST(GamePanels, KnowsTheDiscsOfJak)
{
	EXPECT_EQ(Identify("SCUS-97265", 0x9184AAF1), Game::Jak2);
	EXPECT_EQ(Identify("SCUS-97265", 0x9E84AAF1), Game::Jak2) << "another revision of the same disc";
	EXPECT_EQ(Identify("SCUS-97330", 0x644CFD03), Game::Jak3);
	EXPECT_EQ(Identify("SCES-52460", 0x12804727), Game::Jak3Europe);
	EXPECT_EQ(Identify("SCES-52460", 0x644CFD03), Game::None);
}

TEST_P(BothJaks, ReadsTheGauges)
{
	const Frame f = Jak(p).Read();
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 6);
	EXPECT_EQ(f[Capacity], 8);
	EXPECT_EQ(f[Gems], 37);
	EXPECT_EQ(f[Orbs], 12);
	EXPECT_EQ(f[DarkEco], 63);
	EXPECT_EQ(f[LightEco], p.third ? 41 : 0);
	EXPECT_EQ(f[Guns], 0);
	EXPECT_EQ(f[Held], 0);
	EXPECT_EQ(f[Selected], -1);
	EXPECT_EQ(f[Powers], 0);
	EXPECT_EQ(f[Changed], 0);
	EXPECT_EQ(f[Wanted], 0);
	EXPECT_EQ(f[Vehicle], 0);
	EXPECT_EQ(f[Condition], -1);
	EXPECT_EQ(f[Boost], -1);
	EXPECT_EQ(f[Scene], p.third ? 1 : 21);
	EXPECT_EQ(f[East], -24600); // 10 of 512 pixels from the left
	EXPECT_EQ(f[North], 39400); // 22 of 832 from the top
	EXPECT_EQ(f[Facing], 180);
	EXPECT_EQ(f[Unexplored], 0);
	EXPECT_EQ(f[Radar], 2500);
	EXPECT_EQ(f[Nearby], 0);
	EXPECT_EQ(Text(f), "");
}

TEST_P(BothJaks, ShowNothingWhileThePlayerDoesNotPlay)
{
	const Jak good(p);
	ExpectRejected<u32>(good, p.game, p.nil - 1, 0, "the program is not loaded");
	ExpectRejected<u32>(good, p.game, p.mode, p.nil, "the pause");
	ExpectRejected<u32>(good, p.game, p.menu, TARGET, "a menu");
	ExpectRejected<u32>(good, p.game, p.target, p.nil, "nobody to play");
	ExpectRejected<u32>(good, p.game, good.Setting(p.movie), LOAD_STATE, "a film");
	ExpectRejected<u32>(good, p.game, good.Setting(p.may_pause), p.nil, "loading");
	for (const float shade : {0.9f, 1.0f, NOT_A_NUMBER})
		ExpectRejected(good, p.game, good.Setting(p.shade), shade, "a black screen");
	Jak dim = good;
	dim.Put(good.Setting(p.shade), 0.45f);
	EXPECT_EQ(dim.Read()[Valid], 1) << "the dark Jak makes the picture darker";
}

TEST_P(BothJaks, ShowNothingInsteadOfWrongValues)
{
	const Jak good(p);
	for (const u32 pointer : {p.target, p.info, p.settings, TARGET + 0x9c, TARGET + 0x7c})
	{
		for (const u32 wild : {0u, 0xfffffffcu, 0x01fffffcu, LOAD_STATE})
			ExpectRejected(good, p.game, pointer, wild, "no such object");
	}
	for (const float health : {-1.0f, 8.5f, NOT_A_NUMBER, 1e30f})
		ExpectRejected(good, p.game, FACT + 0x4c, health, "health");
	for (const float most : {0.0f, 6.0f, 17.0f, NOT_A_NUMBER})
		ExpectRejected(good, p.game, FACT + 0x50, most, "the most health");
	for (const u32 field : {p.gems, p.orbs, p.dark})
	{
		for (const float value : {-1.0f, 1e6f, NOT_A_NUMBER})
			ExpectRejected(good, p.game, INFO + field, value, "a counter");
	}
	if (p.third)
		ExpectRejected(good, p.game, INFO + p.dark + 8, -1.0f, "light eco");
	for (u32 kind = 0; kind < 4; kind++)
	{
		for (const float value : {-1.0f, 1001.0f, NOT_A_NUMBER})
			ExpectRejected(good, p.game, INFO + p.ammo + kind * 4, value, "ammunition");
	}
	ExpectRejected(good, p.game, CONTROL + 0xc, NOT_A_NUMBER, "his place");
	ExpectRejected(good, p.game, CONTROL + 0x14, 1e9f, "his place");
	ExpectRejected(good, p.game, CONTROL + 0x20, NOT_A_NUMBER, "his direction");
	ExpectRejected(good, p.game, CONTROL + 0x24, NOT_A_NUMBER, "his direction");
}

TEST_P(BothJaks, CountAFullGaugeAsFull)
{
	Jak mem(p);
	mem.Put(INFO + p.dark, 1000.0f);
	mem.Put(FACT + 0x4c, 0.0f);
	mem.Put(INFO + p.wanted, p.nil + 4);
	EXPECT_EQ(mem.Read()[DarkEco], 100);
	EXPECT_EQ(mem.Read()[Health], 0) << "he is dying, and the game still shows it";
	EXPECT_EQ(mem.Read()[Wanted], 1);
}

TEST(GamePanels, Jak2sGuns)
{
	Jak mem(SECOND);
	for (const auto& [place, rounds] : {std::pair(0u, 77.0f), {1u, 19.9f}, {2u, 140.0f}, {3u, 3.0f}}) // yellow, red, blue, dark
		mem.Put(INFO + 0xa0 + place * 4, rounds);
	Frame f = mem.Read();
	EXPECT_EQ(Rounds(f, 0), Pair(19, 50));
	EXPECT_EQ(Rounds(f, 1), Pair(77, 100));
	EXPECT_EQ(Rounds(f, 2), Pair(140, 100));
	EXPECT_EQ(Rounds(f, 3), Pair(3, 5));

	mem.Put<u64>(INFO + 0x7c, 1 << 7 | 1 << 8 | 1 << 15 | 1 << 13 | 1 << 23);
	f = mem.Read();
	EXPECT_EQ(Rounds(f, 0), Pair(19, 100)) << "with the larger magazines";
	EXPECT_EQ(Rounds(f, 3), Pair(3, 10));
	EXPECT_EQ(f[Guns], 1 | 1 << 6);
	EXPECT_EQ(f[Powers], 1 | 1 << 2);

	for (const auto& [number, gun] : {std::pair(1, 3), {2, 0}, {3, 6}, {4, 9}})
	{
		mem.Put<s32>(GUN + 0x40, number);
		mem.Put<u32>(TARGET + 0xc4, 1 << 19);
		EXPECT_EQ(mem.Read()[Selected], gun);
		mem.Put<u32>(TARGET + 0xc4, 1 << 22);
		EXPECT_EQ(mem.Read()[Selected], -1) << "he has put it away";
		EXPECT_EQ(mem.Read()[Held], gun + 1);
		EXPECT_EQ(mem.Read()[Changed], 1);
	}
	for (const s32 number : {0, 5, -1})
	{
		mem.Put<s32>(GUN + 0x40, number);
		EXPECT_EQ(mem.Read()[Held], 0);
	}
}

TEST(GamePanels, Jak3sGuns)
{
	Jak mem(THIRD);
	const auto most = [&](u64 features, u64 secrets, u32 kind) {
		mem.Put(INFO + 0x94, features);
		mem.Put(INFO + 0xc4, secrets);
		return mem.Read()[Points + kind] & 0xffff;
	};
	constexpr struct
	{
		int first, more, secret;
		s32 most, step;
	} kinds[] = {{6, 25, 54, 50, 25}, {9, 23, 55, 100, 50}, {12, 27, 56, 100, 50}, {15, 29, 57, 5, 5}};
	for (u32 kind = 0; kind < 4; kind++)
	{
		const auto& k = kinds[kind];
		EXPECT_EQ(most(0, 0, kind), k.most);
		EXPECT_EQ(most(1ull << k.more, 0, kind), k.most + k.step);
		EXPECT_EQ(most(3ull << k.more, 0, kind), k.most + 2 * k.step);
		EXPECT_EQ(most(3ull << k.more, 1ull << k.secret, kind), 2 * k.most + 2 * k.step);
		most(5ull << k.first, 0, kind);
		EXPECT_EQ(mem.Read()[Guns], 5 << (3 * kind));
	}
	most(0x2a5ull << 40, 0, 0);
	EXPECT_EQ(mem.Read()[Powers], 0x2a5);

	for (s32 gun = 0; gun < 12; gun++)
	{
		mem.Put<s32>(GUN + 0x40, 26 + gun);
		mem.Put<u32>(TARGET + 0xc4, 1 << 19);
		EXPECT_EQ(mem.Read()[Selected], gun);
		mem.Put<u32>(TARGET + 0xc4, 1 << 23);
		EXPECT_EQ(mem.Read()[Selected], -1);
		EXPECT_EQ(mem.Read()[Held], gun + 1);
		EXPECT_EQ(mem.Read()[Changed], 2);
	}
	for (const s32 number : {25, 38})
	{
		mem.Put<s32>(GUN + 0x40, number);
		EXPECT_EQ(mem.Read()[Held], 0);
	}
}

TEST_P(Jak3Discs, Jak3sVehicleHasGaugesWhileTheGameShowsThem)
{
	Jak mem(p);
	const u32 bar = mem.AddCharacter(1, 0, 0), turbos = mem.AddCharacter(2, 0, 0);
	mem.Put<u32>(TARGET + 0x984, PILOT);
	mem.PutHandle(PILOT + 0x12c, bar);
	mem.PutHandle(PILOT + 0x134, turbos);
	mem.Put(INFO + 0x2f8, 0.456f);
	mem.Put<s32>(INFO + 0x2a0, 2);
	mem.Put(INFO + 0x31c, 1.0f);
	EXPECT_EQ(mem.Read()[Condition], -1) << "he has got out";
	mem.Put<u32>(TARGET + 0xc4, 1 << 20);
	Frame f = mem.Read();
	EXPECT_EQ(f[Vehicle], 1);
	EXPECT_EQ(f[Condition], 46);
	EXPECT_EQ(f[Boost], 2);
	EXPECT_EQ(f[Charging], 0);

	mem.Put(INFO + 0x2f8, 1.3f);
	mem.Put<s32>(INFO + 0x2a0, 9);
	mem.Put(INFO + 0x31c, 0.7f);
	f = mem.Read();
	EXPECT_EQ(f[Condition], 100);
	EXPECT_EQ(f[Boost], 3);
	EXPECT_EQ(f[Charging], 1);

	mem.Put<u32>(PILOT + 0x130, 77);
	EXPECT_EQ(mem.Read()[Condition], -1) << "something else is there now";
	EXPECT_EQ(mem.Read()[Boost], 3);
	mem.Put<u32>(PILOT + 0x134, 0);
	EXPECT_EQ(mem.Read()[Boost], -1);
	EXPECT_EQ(mem.Read()[Valid], 1);
}

TEST_P(BothJaks, ListTheOpenMissions)
{
	Jak mem(p);
	const u32 first = mem.AddNode(10, "Find the tower");
	mem.AddNode(10, "Climb the tower", {1});
	mem.AddNode(11, "Talk to ~[~1LKrew");
	mem.AddNode(12, "");
	const u32 later = mem.AddNode(13, "Meet at the port", {1, 3});
	EXPECT_EQ(Text(mem.Read()), "Talk to Krew\nFind the tower") << "the last is the first in the list";
	mem.Close(first);
	EXPECT_EQ(Text(mem.Read()), "Talk to Krew\nClimb the tower");
	mem.Close(0x980004 + 3 * 0x80);
	EXPECT_EQ(Text(mem.Read()), "Meet at the port\nClimb the tower");
	mem.Put<u32>(later + 0x2c, TARGET);
	EXPECT_EQ(Text(mem.Read()), "Climb the tower") << "whether that one is open takes the game's own code";

	// Two steps of a mission that are open together count once.
	mem.Put<u32>(first + 0x10, 0);
	mem.Put<u16>(0x980004 + 2 * 0x80 + 0x14, 0);
	EXPECT_EQ(Text(mem.Read()), "Climb the tower");
}

TEST_P(BothJaks, ListOnlyTheMissionThatShutsOutTheOthers)
{
	Jak mem(p);
	mem.AddNode(10, "One");
	const u32 two = mem.AddNode(11, "Two");
	mem.AddNode(12, "Three");
	if (p.third)
		mem.Put<u32>(mem.Setting(0x1dc), 1);
	mem.Put<u32>(mem.Setting(p.third ? 0x1e0 : 0x138), 10);
	EXPECT_EQ(Text(mem.Read()), "One");
	mem.Put<u32>(two + 0x10, p.third ? 4 : 2);
	EXPECT_EQ(Text(mem.Read()), "Two\nOne") << "a step that closes by itself";
	if (!p.third)
		return;
	mem.Put<u32>(two + 0x10, 8);
	EXPECT_EQ(Text(mem.Read()), "Two\nOne");
	mem.Put<u32>(two + 0x10, 0);
	mem.Put<u32>(mem.Setting(0x1dc), 0);
	constexpr u32 list = 0x992004;
	mem.Put<u32>(INFO + 0x1a0, list);
	mem.Put<u32>(list, 1);
	mem.Put<u16>(list + 12, 12);
	mem.Put<u16>(list + 14, 10); // behind the end
	EXPECT_EQ(Text(mem.Read()), "Three");
	mem.Put<u32>(mem.Setting(0x1dc), 1);
	EXPECT_EQ(Text(mem.Read()), "Three\nOne");
}

TEST_P(BothJaks, WriteTheMissionsAsTheGameDoes)
{
	Jak mem(p);
	mem.AddNode(10, "Abrifore~Y~-25H~-4V\x13~Zt"); // a circumflex over the letter before
	mem.AddNode(11, "l\x12~+7Vg~-7Vun\\\\course ~Yxyz~Z\x01!");
	mem.AddNode(12, "Pru~Y~-24H~-3V\x15~Zfung ~Yn\x14~Ze~Y\x14~Z");
	EXPECT_EQ(Text(mem.Read()), "Pr\xfc" "fung e\nl'gun course !\nAbrifor\xeat");

	Jak full(p);
	full.AddNode(10, "short");
	full.AddNode(11, std::string(91, 'x'));
	full.AddNode(12, "first");
	EXPECT_EQ(Text(full.Read()), "first\nshort") << "one for which there is no room is left out";
	Jak endless(p);
	endless.AddNode(10, std::string(95, 'y') + "zzz");
	EXPECT_EQ(Text(endless.Read()), "");
	endless.Put<u32>(STRINGS + 4 + 0x100, 95);
	EXPECT_EQ(Text(endless.Read()), std::string(95, 'y')) << "the length counts";
	endless.Put<u32>(TEXTS + 12, 999);
	EXPECT_EQ(Text(endless.Read()), "") << "a text that is not there";
}

TEST(GamePanels, Jak2ShowsTheCityByTheGatesHeCanPass)
{
	Jak mem(SECOND);
	constexpr u64 red = 1 << 18, green = 1 << 19, yellow = 1 << 20;
	for (const auto& [passes, scene] : {std::pair(u64(0), 21), {green | yellow, 21}, {red, 22}, {red | yellow, 23}, {red | green, 24}, {red | green | yellow, 25}})
	{
		mem.Put(INFO + 0x7c, passes);
		EXPECT_EQ(mem.Read()[Scene], scene);
	}
	// The place in the city does not come from the table.
	mem.PutMap(20, 0, 0, 1000);
	EXPECT_EQ(mem.Read()[East], -24600);
}

TEST(GamePanels, Jak2FindsThePlayerOnTheMapOfALevel)
{
	Jak mem(SECOND);
	mem.SetLevel(0, LEVEL_NAME, 6);
	mem.Enter(LEVEL_NAME);
	mem.PutMap(6, 1000, 2000, 500);
	mem.PutPlace(1000 + 500 * 56, 2000 + 500 * 208, 90);
	Frame f = mem.Read();
	EXPECT_EQ(f[Scene], 7);
	EXPECT_EQ(f[East], -20000);
	EXPECT_EQ(f[North], 0);
	EXPECT_EQ(f[Facing], 90);
	EXPECT_EQ(f[Unexplored], 0) << "the game has not unpacked it yet";
	mem.Put<s32>(BIGMAP + 0x20, 6);
	EXPECT_EQ(mem.Read()[Unexplored], 256 * 208);
	mem.Put<u16>(SEEN, 0x8001);
	mem.Put<u8>(SEEN + 6655, 0x80);
	EXPECT_EQ(mem.Read()[Unexplored], 256 * 208 - 3);

	for (const s32 number : {-1, 10, 21})
	{
		mem.Put<s32>(BIGMAP + 0x10, number);
		f = mem.Read();
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Scene], 0) << number;
		EXPECT_EQ(f[East], 0);
		EXPECT_EQ(f[Unexplored], -1);
	}
	mem.Put<s32>(BIGMAP + 0x10, 6);
	for (const float unit : {0.0f, NOT_A_NUMBER, 1e6f, -500.0f})
	{
		mem.Put(BIGMAPS + 6 * 16 + 8, unit);
		EXPECT_EQ(mem.Read()[Scene], 0) << "a table that does not hold together";
	}
}

TEST_P(BothJaks, TurnTheirMapWithTheCamera)
{
	Jak mem(p);
	EXPECT_EQ(mem.Read()[Turned], 0);
	for (const s32 degrees : {30, 90, -45, -120, 179})
	{
		mem.LookTo(degrees);
		EXPECT_EQ(mem.Read()[Turned], -degrees * 10);
	}
	// By the game's own rule the map turns a little further when the camera looks down.
	mem.LookTo(45, 60);
	EXPECT_EQ(mem.Read()[Turned], -634);
	EXPECT_EQ(mem.Read()[Facing], 180) << "he himself has not turned";
	mem.LookTo(90, 90);
	EXPECT_EQ(mem.Read()[Turned], -900);
	mem.LookTo(0, 90);
	EXPECT_EQ(mem.Read()[Turned], KEEPS_TURN) << "straight down";
	mem.LookTo(NOT_A_NUMBER);
	EXPECT_EQ(mem.Read()[Turned], KEEPS_TURN);
	mem.LookTo(30);
	mem.Put<u32>(CAMERA - 4, 0);
	mem.Put(0x194, 1.0f); // where a camera at 0 would have its direction
	EXPECT_EQ(mem.Read()[Turned], KEEPS_TURN) << "not a camera";
	EXPECT_EQ(mem.Read()[Valid], 1);
}

TEST_P(BothJaks, KeepThePlayerOnTheMap)
{
	Jak mem(p);
	mem.PutPlace(CITY_WEST - 1e6f, CITY_NORTH - 1e6f, -90);
	Frame f = mem.Read();
	EXPECT_EQ(f[East], -25600);
	EXPECT_EQ(f[North], 41600);
	EXPECT_EQ(f[Facing], 270);
	mem.PutPlace(1e7f, 1e7f, 180);
	f = mem.Read();
	EXPECT_EQ(f[East], 25600);
	EXPECT_EQ(f[North], -41600);
	EXPECT_EQ(f[Facing], 0);
}

TEST_P(Jak3Discs, Jak3PicksTheMapOfTheLevelHeIsIn)
{
	const u32 other = LEVEL_NAME + 0x100, held_a = 0x14113d + shift, held_b = 0x141149 + shift;
	Jak mem(p);
	mem.SetLevel(0, LEVEL_NAME, 4);
	mem.SetLevel(9, other, 6);
	EXPECT_EQ(mem.Read()[Scene], 5);
	mem.Enter(other);
	EXPECT_EQ(mem.Read()[Scene], 7) << "the last place for a level";
	mem.Enter(p.nil);
	EXPECT_EQ(mem.Read()[Scene], 0) << "nowhere";
	mem.Put<u32>(CHECKPOINT + 4, LEVEL_NAME);
	EXPECT_EQ(mem.Read()[Scene], 5) << "the level of his last checkpoint";
	mem.Enter(other);
	mem.Put<u32>(mem.Level(9) + 0x10, p.nil);
	EXPECT_EQ(mem.Read()[Scene], 5) << "one that is only being loaded";

	// The city is the map while it is loaded, except where the metal heads are.
	mem.SetLevel(3, p.city, 0);
	EXPECT_EQ(mem.Read()[Scene], 1);
	for (const u32 held : {held_a, held_b})
	{
		mem.SetLevel(4, held, 5);
		mem.Enter(held);
		EXPECT_EQ(mem.Read()[Scene], 6);
	}
	for (const s32 none : {1, 9, 24, -1})
	{
		mem.SetLevel(4, held_b, none);
		EXPECT_EQ(mem.Read()[Valid], 1);
		EXPECT_EQ(mem.Read()[Scene], 0) << none;
	}
}

TEST(GamePanels, Jak3ChangesSomeMapsWithTheStory)
{
	Jak mem(THIRD);
	std::vector<u32> nodes = {0};
	while (nodes.size() < 270)
		nodes.push_back(mem.AddNode(1, ""));
	const auto map = [&](s32 number) {
		mem.SetLevel(0, LEVEL_NAME, number);
		return mem.Read()[Scene] - 1;
	};
	EXPECT_EQ(map(17), 17);
	mem.Close(nodes[84]);
	EXPECT_EQ(map(17), 18);
	mem.Close(nodes[98]);
	EXPECT_EQ(map(17), 19);
	mem.Close(nodes[231]);
	EXPECT_EQ(map(17), 20);
	EXPECT_EQ(map(10), 10);
	mem.Close(nodes[262]);
	EXPECT_EQ(map(10), 11);
	EXPECT_EQ(map(7), 7);
	mem.Close(nodes[72]);
	EXPECT_EQ(map(7), 8);
	EXPECT_EQ(map(12), 12);
}

TEST(GamePanels, Jak3KnowsTheSizeOfItsMaps)
{
	constexpr struct
	{
		s32 map, width, height;
	} maps[] = {{0, 512, 832}, {2, 768, 768}, {3, 512, 416}, {4, 512, 416}, {5, 512, 416}, {6, 512, 416}, {7, 512, 416}, {8, 512, 416}, {10, 512, 416}, {11, 512, 416},
		{12, 512, 416}, {14, 1024, 416}, {16, 512, 416}, {17, 512, 416}, {18, 512, 832}, {19, 512, 832}, {20, 512, 832}, {21, 512, 416}, {22, 512, 832}, {23, 512, 416}};
	for (const auto& [number, width, height] : maps)
	{
		Jak mem(THIRD);
		mem.SetLevel(0, LEVEL_NAME, number);
		mem.PutPlace(CITY_WEST, CITY_NORTH);
		const Frame f = mem.Read();
		EXPECT_EQ(f[Scene], number + 1);
		EXPECT_EQ(f[East], width * -50) << number;
		EXPECT_EQ(f[North], height * 50) << number;
	}
	for (const s32 turned : {13, 15}) // tall pictures that lie on their side
	{
		Jak mem(THIRD);
		mem.SetLevel(0, LEVEL_NAME, turned);
		mem.PutPlace(CITY_WEST + 100 * 4 * METRE, CITY_NORTH + 30 * 4 * METRE, 180);
		const Frame f = mem.Read();
		EXPECT_EQ(f[East], (30 - 256) * 100);
		EXPECT_EQ(f[North], (100 - 416) * 100);
		EXPECT_EQ(f[Facing], 270);
		EXPECT_EQ(f[Turned], 900) << "the top of such a map is in the east of the world";
		mem.LookTo(180);
		EXPECT_EQ(mem.Read()[Turned], -900);
	}
}

TEST_P(BothJaks, ShowWhatWaitsForHimWhereverItIs)
{
	Jak mem(p);
	const float x = -600 * METRE, z = -1000 * METRE; // where he is, at -246, -394
	mem.AddMark(x + 1000 * METRE, z + 2000 * METRE, 1 << 13);
	mem.AddMark(x + 40 * METRE, z, 1 << 4, 2, 0, 0x80102030);
	std::vector<Mark> expected = {{4, 106, GOAL}, {-236, -394, 0x60402002}};
	EXPECT_EQ(MarksOf(mem.Read()), expected);
	mem.Put(MINIMAP + 0xdc, 0.0f);
	EXPECT_EQ(MarksOf(mem.Read()), expected) << "also while there is no small map";
	EXPECT_EQ(mem.Read()[Radar], 0);

	mem.AddMark(x - 100 * METRE, z, 1 << 13);
	mem.AddMark(NOT_A_NUMBER, z, 1 << 13);
	mem.AddMark(x, 1e9f, 1 << 13);
	mem.Put(mem.AddMark(x, z, 1 << 13) + 0x14, 0.0f);
	mem.Put<u32>(mem.AddMark(x, z, 1 << 13) + p.mark_class, 0);
	mem.Put<u32>(mem.AddMark(x, z, 1 << 13) + 0x10, 0);
	EXPECT_EQ(MarksOf(mem.Read()), expected) << "outside of the map, at no place, faded away and of no kind";
}

TEST_P(BothJaks, ShowTheRestAsFarAsTheSmallMapReaches)
{
	Jak mem(p);
	const float x = -500 * METRE, z = -800 * METRE; // at -221, -344
	mem.PutPlace(x, z);
	mem.AddMark(x + 60 * METRE, z + 80 * METRE, 0, 0, 1);
	mem.AddMark(x + 61 * METRE, z + 80 * METRE, 0, 1, 1);
	mem.AddMark(x, z - 400 * METRE, 1 << 3, 2, 1);
	EXPECT_EQ(MarksOf(mem.Read()), (std::vector<Mark>{{-206, -324, GREEN | 6}, {-221, -369, GREEN | JAK_MARK_BEYOND | 8}}));
	const u32 driver = mem.AddMark(x, z + 40 * METRE, 1 << 12, 0, 0);
	EXPECT_EQ(MarksOf(mem.Read()).at(2), (Mark{-221, -334, GREEN | 6})) << "in a race, without a sign of its own";
	mem.Put(driver + 0x14, 0.0f);
	for (const float fade : {0.0f, -1.0f, 2.0f, NOT_A_NUMBER})
	{
		mem.Put(MINIMAP + 0xdc, fade);
		EXPECT_EQ(mem.Read()[Nearby], 0) << "no small map";
		EXPECT_EQ(mem.Read()[Radar], 0);
	}
	mem.PutReach(1e9f);
	EXPECT_EQ(mem.Read()[Nearby], 0) << "a wild scale";
}

TEST_P(BothJaks, FollowACharacterAndAThingOfTheLevel)
{
	Jak mem(p);
	const float x = -600 * METRE, z = -1000 * METRE;
	const u32 walker = mem.AddCharacter(1, x + 40 * METRE, z, 90), entry = mem.AddMark(0, 0, 0);
	mem.Follow(entry, walker);
	EXPECT_EQ(MarksOf(mem.Read()), (std::vector<Mark>{{-236, -394, GOAL}}));
	mem.Put<u32>(entry + 12, 7);
	EXPECT_EQ(mem.Read()[Nearby], 0) << "it is gone, and another one has its place";
	mem.Follow(entry, walker);

	// The field of view of a guard has a direction.
	const u32 cone = mem.AddMark(0, 0, 1 << 11, 0, 1, 0x80804000);
	mem.Follow(cone, walker);
	const std::vector<Mark> marks = MarksOf(mem.Read());
	ASSERT_EQ(marks.size(), 2u);
	EXPECT_EQ(marks[1], (Mark{-236, -394, 0x08f00000 | 90 << 8 | JAK_MARK_CONE | 14})) << "57 metres";
	mem.Put(TARGET + 0xc4, mem.Get<u32>(TARGET + 0xc4) | 1 << 20);
	EXPECT_EQ(MarksOf(mem.Read())[1], (Mark{-236, -394, 0x0080ff06})) << "only a dot while he is in a vehicle";
	mem.Put(TARGET + 0xc4, mem.Get<u32>(TARGET + 0xc4) & ~(1u << 20));

	// An actor of the level is where its character is, or where the level has put it while there is none.
	constexpr u32 actor = 0x990004, links = 0x991004;
	mem.SetType(actor, p.actor_type);
	mem.Put<u32>(actor + 0x14, links);
	mem.Put(links + 0x20, x + 80 * METRE);
	mem.Put(links + 0x28, z);
	mem.Put<u32>(entry + 0x10, actor);
	EXPECT_EQ(MarksOf(mem.Read())[0], (Mark{-226, -394, GOAL}));
	mem.Put<u32>(links + 0xc, mem.Get<u32>(walker));
	EXPECT_EQ(MarksOf(mem.Read())[0], (Mark{-236, -394, GOAL}));
	mem.Put<u32>(actor - 4, 0);
	EXPECT_EQ(mem.Read()[Nearby], 1) << "another kind of object";
	mem.SetType(actor, p.actor_type);
	EXPECT_EQ(mem.Read()[Nearby], 2);
	mem.Put<u32>(actor + 0x14, 0);
	EXPECT_EQ(mem.Read()[Nearby], 1);
}

TEST(GamePanels, Jak2ShowsSomeMarksInTheCityOnly)
{
	Jak mem(SECOND);
	mem.AddMark(-600 * METRE, -900 * METRE, 1 << 15 | 1 << 13);
	EXPECT_EQ(mem.Read()[Nearby], 1);
	mem.SetLevel(0, LEVEL_NAME, 6);
	mem.Enter(LEVEL_NAME);
	EXPECT_EQ(mem.Read()[Nearby], 0);
}

TEST_P(Jak3Discs, Jak3ShowsSomeMarksInOneRegionOnly)
{
	for (const auto& [bit, name] : {std::pair(18, 0x148535u), {19, 0x14853du}, {20, 0x1485b5u}, {21, 0x148531u}})
	{
		Jak mem(p);
		mem.AddMark(-600 * METRE, -900 * METRE, 1u << bit | 1 << 16 | 1 << 13);
		EXPECT_EQ(mem.Read()[Nearby], 0);
		mem.SetLevel(2, name + shift, 0);
		EXPECT_EQ(mem.Read()[Nearby], 1) << bit;
		mem.Put<u32>(mem.Level(2) + 0x10, 0);
		EXPECT_EQ(mem.Read()[Nearby], 0);
	}
	Jak mem(p);
	mem.AddMark(0, 0, 1 << 14);
	EXPECT_EQ(mem.Read()[Nearby], 1) << "one that only the map in the menu has";
}

TEST_P(BothJaks, KeepTheMarksThatWaitForHimWhenThereAreTooMany)
{
	Jak mem(p);
	const float x = -600 * METRE, z = -1000 * METRE;
	for (int i = 0; i < 30; i++)
		mem.AddMark(x + i * 4 * METRE, z, 0, 0, 1);
	mem.AddMark(x, z + 400 * METRE, 1 << 13);
	const std::vector<Mark> marks = MarksOf(mem.Read());
	ASSERT_EQ(marks.size(), JAK_MARK_COUNT);
	EXPECT_EQ(marks[0], (Mark{-246, -294, GOAL}));
	EXPECT_EQ(marks[17], (Mark{-230, -394, GREEN | 6}));
	mem.Put<u32>(ENTRIES + 5 * 0x50, ENTRIES);
	EXPECT_EQ(mem.Read()[Valid], 1) << "a list that leads back to its start";
	mem.Put<u32>(MINIMAP + p.marks, LOAD_STATE);
	EXPECT_EQ(mem.Read()[Nearby], 0) << "no list";
}

// ---- The game's own display ----

namespace
{
	struct Drawn
	{
		u32 items, type, draw;
	};
	std::vector<Drawn> DisplayOf(const Places& p)
	{
		const u32 map = Bit(Item::Map), health = Bit(Item::Health), eco = Bit(Item::Magic), money = Bit(Item::Money);
		const u32 gun = Bit(Item::Weapon) | Bit(Item::Ammunition);
		if (p.game == Game::Jak3Europe)
			return {{map, 0x607514, 0xaa7534}, {health | eco, 0x607394, 0xaa6d24}, {gun, 0x607314, 0xaa3a1c}, {money, 0x607d14, 0xaa68ec}, {money, 0x607c94, 0xaa647c}};
		if (p.third)
			return {{map, 0x607414, 0xaa7344}, {health | eco, 0x607294, 0xaa6b34}, {gun, 0x607214, 0xaa382c}, {money, 0x607c14, 0xaa66fc}, {money, 0x607b94, 0xaa628c}};
		return {{map, 0x66e8a4, 0x9fda4c}, {health, 0x66e6a4, 0x9fd1d4}, {eco, 0x66e724, 0x9fc924}, {gun, 0x66e624, 0x9fa674}, {money, 0x66ef24, 0x9fc5fc}, {money, 0x66eea4, 0x9fc29c}};
	}
	Jak WithDisplay(const Places& p)
	{
		Jak mem(p);
		for (const Drawn& item : DisplayOf(p))
		{
			mem.Put<u32>(item.type, item.type * 2 + 1);
			mem.Put<u32>(item.type + 76, item.draw);
		}
		mem.Put<s32>(mem.Setting(p.third ? 0x188 : 0x16c), p.third ? 0 : -1);
		return mem;
	}
} // namespace

TEST_P(BothJaks, LeaveTheirOwnGaugesOut)
{
	const Jak good = WithDisplay(p);
	ExpectTheReaderDoesNotNotice(p.game, good.Bytes());
	for (const u32 items : {Bit(Item::Map), Bit(Item::Health), Bit(Item::Magic), Bit(Item::Health) | Bit(Item::Magic), Bit(Item::Money),
			 Bit(Item::Weapon) | Bit(Item::Ammunition), Bit(Item::Weapon)})
	{
		Jak mem = good, expected = good;
		bool any = false;
		for (const Drawn& item : DisplayOf(p))
		{
			if ((item.items & items) == item.items)
			{
				expected.Put<u32>(item.type + 76, p.nothing);
				any = true;
			}
		}
		OwnDisplay display;
		EXPECT_EQ(display.Update(p.game, mem.Bytes(), items, false), any);
		EXPECT_EQ(mem.Bytes(), expected.Bytes()) << items;
	}
}

TEST_P(BothJaks, KeepTheCourseOfARaceOnTheirScreen)
{
	Jak mem = WithDisplay(p);
	const u32 course = mem.Setting(p.third ? 0x188 : 0x16c), map = DisplayOf(p)[0].type + 76;
	OwnDisplay display;
	ASSERT_TRUE(display.Update(p.game, mem.Bytes(), ~Bit(Item::Other), false));
	EXPECT_EQ(mem.Get<u32>(map), p.nothing);
	mem.Put<s32>(course, p.third ? 1 : 0);
	EXPECT_TRUE(display.Update(p.game, mem.Bytes(), ~Bit(Item::Other), false));
	EXPECT_EQ(mem.Get<u32>(map), DisplayOf(p)[0].draw);
	EXPECT_EQ(mem.Get<u32>(DisplayOf(p)[1].type + 76), p.nothing);
}

TEST_P(Jak3Discs, Jak3sVehicleLeavesItsGaugesOut)
{
	// The code of the vehicles comes with some levels, each time at another place.
	const u32 BAR = 0x14337c + shift, TURBOS = 0x143378 + shift;
	const Jak on_foot = WithDisplay(p);
	Jak good = on_foot;
	const auto load = [](Jak& mem, u32 symbol, u32 type, u32 draw) {
		mem.Put<u32>(symbol, type);
		mem.Put<u32>(type, symbol + 1);
		mem.Put<u32>(type + 76, draw);
	};
	load(good, BAR, 0xe0d644, 0xe0d4dc);
	load(good, TURBOS, 0xe2eda4, 0xe2eb6c);
	ExpectTheReaderDoesNotNotice(p.game, good.Bytes());

	Jak mem = good;
	OwnDisplay display;
	EXPECT_TRUE(display.Update(p.game, mem.Bytes(), Bit(Item::Map), false));
	EXPECT_EQ(mem.Get<u32>(0xe0d644 + 76), p.nothing);
	EXPECT_EQ(mem.Get<u32>(0xe2eda4 + 76), p.nothing);
	mem.Put<s32>(mem.Setting(0x188), 1);
	display.Update(p.game, mem.Bytes(), Bit(Item::Map), false);
	EXPECT_EQ(mem.Get<u32>(0xe0d644 + 76), p.nothing) << "the page has no course of a race, but it has the bar";
	mem.Put<s32>(mem.Setting(0x188), 0);
	EXPECT_TRUE(AfterLoading().Update(p.game, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), good.Bytes());

	Jak bike = on_foot;
	load(bike, BAR, 0x13f5644, 0x13f54dc);
	display.Update(p.game, bike.Bytes(), Bit(Item::Map), false);
	EXPECT_EQ(bike.Get<u32>(0x13f5644 + 76), p.nothing);
	EXPECT_EQ(bike.Get<u32>(0xe0d644 + 76), 0u) << "that level has gone";

	// The rest goes also without them, and what is not known stays.
	for (const u32 wrong : {0xe0d4dcu + 4, 0u})
	{
		Jak other = good;
		other.Put<u32>(0xe0d644 + 76, wrong);
		OwnDisplay fresh;
		EXPECT_TRUE(fresh.Update(p.game, other.Bytes(), Bit(Item::Map), false));
		EXPECT_EQ(other.Get<u32>(0xe0d644 + 76), wrong);
		EXPECT_EQ(other.Get<u32>(0xe2eda4 + 76), p.nothing);
		EXPECT_EQ(other.Get<u32>(DisplayOf(p)[0].type + 76), p.nothing);
	}
}

TEST_P(Jak3Discs, ChecksTheProgramAndVehicleTypeBeforeChangingADrawMethod)
{
	const u32 symbol = 0x14337c + shift;
	constexpr u32 TYPE = 0xe0d834;
	Jak good = WithDisplay(p);
	good.Put(symbol, TYPE);
	good.Put(TYPE, symbol + 1);
	good.Put(TYPE + 76, TYPE - 0x168);
	const Game other = p.game == Game::Jak3 ? Game::Jak3Europe : Game::Jak3;
	EXPECT_EQ(Sample(other, good.Bytes(), false)[Valid], 0);
	EXPECT_FALSE(OwnDisplay().Update(other, good.Bytes(), Bit(Item::Map), false));

	for (u32 address : {p.nil - 1, DisplayOf(p)[0].type + 76})
	{
		Jak unknown = good;
		unknown.Put<u32>(address, 0);
		EXPECT_FALSE(OwnDisplay().Update(p.game, unknown.Bytes(), Bit(Item::Map), false));
		EXPECT_EQ(unknown.Get<u32>(TYPE + 76), TYPE - 0x168);
	}
	good.Put(TYPE, symbol + 5);
	EXPECT_TRUE(OwnDisplay().Update(p.game, good.Bytes(), Bit(Item::Map), false));
	EXPECT_EQ(good.Get<u32>(TYPE + 76), TYPE - 0x168);
}

TEST_P(BothJaks, GetTheirGaugesBack)
{
	const Jak good = WithDisplay(p);
	Jak mem = good;
	OwnDisplay display;
	display.Update(p.game, mem.Bytes(), ~Bit(Item::Other), false);
	EXPECT_TRUE(AfterLoading().Update(p.game, mem.Bytes(), 0, false)) << "a state that was saved without them";
	EXPECT_EQ(mem.Bytes(), good.Bytes());
	ExpectItemsComeBackWithout(p.game, good.Bytes(), p.settings, 0);
	ExpectItemsComeBackWithout(p.game, good.Bytes(), p.nil - 1, 0);
}

TEST_P(BothJaks, LeaveAnUnknownDisplayAlone)
{
	for (const Drawn& item : DisplayOf(p))
	{
		Jak mem = WithDisplay(p);
		mem.Put<u32>(item.type + 76, item.draw + 4);
		const std::vector<u8> before = mem.Bytes();
		OwnDisplay display;
		EXPECT_FALSE(display.Update(p.game, mem.Bytes(), ~0u, false));
		EXPECT_EQ(mem.Bytes(), before);
	}
}

// ---- Pictures ----

namespace
{
	/// One page of the game's textures: builds what it sends to graphics memory out of made-up pictures there.
	class Page
	{
	public:
		explicit Page(Jak& mem, u32 level, u32 slot, std::string_view name)
			: m_mem(mem)
		{
			mem.SetType(PAGE, mem.p.page_type);
			mem.Put<u32>(mem.Level(level) + mem.p.level_pages + slot * 4, PAGE);
			mem.Put<u32>(PAGE + 4, STRINGS + 0x8004);
			mem.PutText(STRINGS + 0x8004, name);
			mem.Put<u32>(PAGE + 0x18, WORDS);
			mem.Put<u32>(PAGE + 0x20, START);
		}

		/// Adds a texture with 4-bit indices at a block of 256 bytes. The colour of an index depends on `shade`.
		void Add(std::string_view name, int width, int height, u32 block, u32 palette, u32 shade)
		{
			const u32 number = m_count++, texture = PAGE + 0x1004 + number * 0x90 + (number % 2 ? 8 : 0);
			m_mem.SetType(texture, m_mem.p.texture_type);
			m_mem.Put<u32>(PAGE + 0xc, m_count);
			m_mem.Put<u32>(PAGE + 0x7c + number * 4, texture);
			m_mem.Put<u16>(texture, width);
			m_mem.Put<u16>(texture + 2, height);
			m_mem.Put<u8>(texture + 6, 0x14);
			m_mem.Put<u16>(texture + 0xa, START / 64 + block);
			m_mem.Put<u16>(texture + 0x18, START / 64 + palette);
			m_mem.Put<u32>(texture + 0x24, STRINGS + 0x9004 + number * 0x40);
			m_mem.PutText(STRINGS + 0x9004 + number * 0x40, name);
			for (int i = 0; i < width * height; i++)
				m_graphics.WritePixel4(i % width, i / width, IndexAt(i % width, i / width, 4), block, 2);
			for (int i = 0; i < 16 && shade; i++)
				m_graphics.WritePixel32(i % 8, i / 8, Colour(i, shade), palette, 1);
			m_mem.Put<u32>(PAGE + 0x1c, ROWS * 128);
			for (int i = 0; i < ROWS * 128; i++)
				m_mem.Put<u32>(WORDS + i * 4, m_graphics.ReadPixel32(i % 128, i / 128, 0, 2));
		}

		/// Index 0 is transparent, as in most of the game's.
		static u32 Colour(int i, u32 shade) { return i ? 0x80000000 | (i * 8) | shade << 8 : 0; }
		static u32 Published(int i, u32 shade) { return i ? 0xff000000 | (i * 8) << 16 | shade << 8 : 0; }

		static constexpr u32 PAGE = 0xb00004, WORDS = 0xb10000, START = 0x4000;
		static constexpr int ROWS = 64;

	private:
		Jak& m_mem;
		u32 m_count = 0;
		GSLocalMemory m_graphics;
	};

	std::map<std::string, Picture> PicturesIn(const Jak& mem, Parts wanted, Parts* published = nullptr)
	{
		std::vector<Snapshot> shots = TexturesInMemory(mem.p.game, wanted);
		CaptureMain(shots, mem.Bytes());
		Collector out;
		const Parts parts = PublishTextures(shots, out.Sink());
		if (published)
			*published = parts;
		std::map<std::string, Picture> pictures;
		for (const Picture& picture : out.pictures)
			pictures[picture.name] = picture;
		return pictures;
	}
	constexpr Parts SECOND_SEEN = DISC_PART << 1, SECOND_DISPLAY = DISC_PART << 2, SECOND_SIGNS = DISC_PART << 3;
	constexpr Parts THIRD_DISPLAY = DISC_PART << 1, THIRD_SIGNS = DISC_PART << 2;
} // namespace

TEST(GamePanelArt, TakesTheGunsOfJak2)
{
	Jak mem(SECOND);
	Page page(mem, 6, 3, "level-default-minimap");
	page.Add("hud-gun-red-01-other", 32, 32, 0, 62, 9);
	page.Add("hud-gun-red-01", 64, 32, 0, 60, 5);
	page.Add("hud-gun-blue-01", 64, 32, 8, 60, 5);
	page.Add("hud-gun-blue-02", 32, 32, 32, 61, 6);
	Parts parts = 0;
	std::map<std::string, Picture> pictures = PicturesIn(mem, SECOND_DISPLAY | SECOND_SIGNS, &parts);
	EXPECT_EQ(parts, SECOND_DISPLAY) << "the signs are not there";
	ASSERT_EQ(pictures.size(), 2u);
	const Picture& red = pictures.at("gun0");
	ASSERT_EQ(red.width, 64);
	ASSERT_EQ(red.height, 32);
	for (int i = 0; i < 64 * 32; i++)
		ASSERT_EQ(red.pixels[i], Page::Published(IndexAt(i % 64, i / 64, 4), 5));

	// The second half is two pixels over the first, and eight lower.
	const Picture& blue = pictures.at("gun6");
	ASSERT_EQ(blue.width, 94);
	ASSERT_EQ(blue.height, 40);
	for (int i = 0; i < 94 * 40; i++)
	{
		const int x = i % 94, y = i / 94;
		const u32 front = x < 64 && y < 32 ? Page::Published(IndexAt(x, y, 4), 5) : 0;
		const u32 back = x >= 62 && y >= 8 ? Page::Published(IndexAt(x - 62, y - 8, 4), 6) : 0;
		ASSERT_EQ(blue.pixels[i], back ? back : front) << x << "," << y;
	}

	for (const u32 wild : {0u, 0x01fffffcu})
	{
		Jak bad = mem;
		bad.Put(Page::PAGE + 0x18, wild);
		EXPECT_TRUE(PicturesIn(bad, SECOND_DISPLAY).empty());
	}
	for (const u32 words : {0u, 0x20001u, 0xffffffffu})
	{
		Jak bad = mem;
		bad.Put(Page::PAGE + 0x1c, words);
		EXPECT_TRUE(PicturesIn(bad, SECOND_DISPLAY).empty());
	}
	Jak far = mem;
	far.Put<u16>(Page::PAGE + 0x1004 + 0x98 + 0xa, 0xffff);
	EXPECT_EQ(PicturesIn(far, SECOND_DISPLAY).size(), 1u) << "a place outside of what is sent";
	Jak deep = mem;
	deep.Put<u8>(Page::PAGE + 0x1004 + 0x98 + 6, 0);
	EXPECT_EQ(PicturesIn(deep, SECOND_DISPLAY).size(), 1u) << "another format";
}

TEST_P(Jak3Discs, GivesAGunOfJak3ThePaletteThatIsMissing)
{
	Jak mem(p);
	Page page(mem, 10, 0, "level-default-minimap");
	page.Add("hud-gunpurple-01a", 64, 32, 0, 60, 5);
	page.Add("hud-gunpurple-common-01", 32, 32, 8, 63, 0);
	const std::map<std::string, Picture> pictures = PicturesIn(mem, THIRD_DISPLAY);
	ASSERT_EQ(pictures.size(), 1u);
	const Picture& gun = pictures.at("gun9");
	ASSERT_EQ(gun.width, 96);
	EXPECT_EQ(gun.pixels[96 * 3 + 64 + 4], Page::Published(IndexAt(4, 3, 4), 5));
}

TEST(GamePanelArt, TakesTheSignsOfTheMapsOfJak)
{
	Jak mem(SECOND);
	Page page(mem, 4, 15, "ctywide-minimap");
	page.Add("mini-map-icons", 128, 128, 0, 60, 0x90);
	EXPECT_TRUE(PicturesIn(mem, SECOND_SIGNS).empty()) << "the level is not loaded";
	mem.Put<u32>(mem.Level(4) + 0x10, SECOND.active);
	std::map<std::string, Picture> pictures = PicturesIn(mem, SECOND_SIGNS);
	ASSERT_EQ(pictures.size(), 1u);
	const Picture& signs = pictures.at("marks");
	ASSERT_EQ(signs.width, 120);
	ASSERT_EQ(signs.height, 120);
	for (int i = 0; i < 120 * 120; i++)
	{
		const int index = IndexAt(i % 120, i / 120, 4);
		ASSERT_EQ(signs.pixels[i], index ? 0xff00ff00 | (index * 16) << 16 : 0) << "twice as bright";
	}

	Jak third(THIRD);
	Page same(third, 10, 7, "level-default-minimap");
	same.Add("mini-map-icons", 128, 128, 0, 60, 0x90);
	EXPECT_EQ(PicturesIn(third, THIRD_SIGNS).at("marks").pixels[121], Page::Published(IndexAt(1, 1, 4), 0x90));
	Jak small(THIRD);
	Page other(small, 10, 7, "level-default-minimap");
	other.Add("mini-map-icons", 64, 64, 0, 60, 0x90);
	EXPECT_TRUE(PicturesIn(small, THIRD_SIGNS).empty());
}

TEST(GamePanelArt, ShowsWhatThePlayerHasSeenOfALevelOfJak2)
{
	Jak mem(SECOND);
	mem.SetLevel(0, LEVEL_NAME, 6);
	mem.Enter(LEVEL_NAME);
	mem.Put<u8>(SEEN, 0x02);
	mem.Put<u8>(SEEN + 32, 0x80);
	mem.Put<u8>(SEEN + 6655, 0x80);
	EXPECT_TRUE(PicturesIn(mem, SECOND_SEEN).empty()) << "that of another level";
	mem.Put<s32>(BIGMAP + 0x20, 6);
	const std::map<std::string, Picture> pictures = PicturesIn(mem, SECOND_SEEN);
	ASSERT_EQ(pictures.size(), 1u);
	const Picture& seen = pictures.at("seen");
	ASSERT_EQ(seen.width, 256);
	ASSERT_EQ(seen.height, 208);
	for (int i = 0; i < 256 * 208; i++)
		ASSERT_EQ(seen.pixels[i], i == 1 || i == 256 + 7 || i == 256 * 208 - 1 ? 0xffffffff : 0) << i;
}

namespace
{
	constexpr u32 SECTOR = 2048;

	/// Adds an entry to a directory of a disc and returns where the next one goes.
	size_t AddEntry(std::vector<u8>& directory, size_t at, std::string_view name, u32 sector, u32 size)
	{
		const size_t length = (33 + name.size() + 1) & ~size_t(1);
		if (at / SECTOR != (at + length - 1) / SECTOR)
			at = (at / SECTOR + 1) * SECTOR;
		directory[at] = static_cast<u8>(length);
		std::memcpy(&directory[at + 2], &sector, 4);
		std::memcpy(&directory[at + 10], &size, 4);
		directory[at + 32] = static_cast<u8>(name.size());
		std::copy(name.begin(), name.end(), directory.begin() + at + 33);
		return at + length;
	}

	constexpr u32 FILE_SECTOR = 1000;

	/// A disc with STR/WOMAP.STR on it, whose content is still empty.
	Disc WithMaps(size_t size)
	{
		Disc disc;
		std::vector<u8>& volume = disc.Add(16, SECTOR);
		std::copy_n("CD001", 5, volume.begin() + 1);
		AddEntry(volume, 156, std::string_view("\0", 1), 20, SECTOR);
		std::vector<u8>& root = disc.Add(20, SECTOR);
		size_t at = AddEntry(root, 0, std::string_view("\0", 1), 20, SECTOR);
		at = AddEntry(root, at, "STRANGE;1", 99, 5);
		AddEntry(root, at, "STR", 30, 2 * SECTOR);
		std::vector<u8>& folder = disc.Add(30, 2 * SECTOR);
		at = 0;
		for (int i = 0; i < 60; i++) // the last of them are in the second sector
			at = AddEntry(folder, at, "OTHER" + std::to_string(i) + ".STR;1", 50 + i, 7);
		AddEntry(folder, at, "WOMAP.STR;1", FILE_SECTOR, static_cast<u32>(size));
		disc.Add(FILE_SECTOR, size);
		return disc;
	}

	void PutWords(std::vector<u8>& bytes, size_t at, std::initializer_list<u32> words)
	{
		for (const u32 word : words)
		{
			std::memcpy(&bytes[at], &word, 4);
			at += 4;
		}
	}
	/// Expects a made-up picture at twice its size. A corner takes the colour of its two neighbours when only they are alike.
	void ExpectDoubled(const Picture& picture, int width, int height, int set = 0)
	{
		ASSERT_EQ(picture.width, width * 2);
		ASSERT_EQ(picture.height, height * 2);
		ASSERT_EQ(picture.pixels.size(), size_t(width) * height * 4);
		const auto at = [&](int x, int y) {
			return ArgbColour(IndexAt(std::clamp(x, 0, width - 1), std::clamp(y, 0, height - 1), 8) | set);
		};
		int smoothed = 0;
		for (int y = 0; y < height * 2; y++)
		{
			for (int x = 0; x < width * 2; x++)
			{
				const int across = x % 2 ? 1 : -1, down = y % 2 ? 1 : -1, px = x / 2, py = y / 2;
				const u32 beside = at(px + across, py), over = at(px, py + down);
				const bool corner = beside == over && beside != at(px - across, py) && over != at(px, py - down);
				ASSERT_EQ(picture.pixels[y * width * 2 + x], corner ? beside : at(px, py)) << x << "," << y;
				smoothed += corner && beside != at(px, py);
			}
		}
		EXPECT_GT(smoothed, 100);
	}
	void PutPalette(std::vector<u8>& bytes, size_t at)
	{
		const std::vector<u8> palette = LinearPalette(8);
		std::copy(palette.begin(), palette.end(), bytes.begin() + at);
	}
} // namespace

TEST(GamePanelArt, FindsAFileOnADisc)
{
	Disc disc = WithMaps(SECTOR);
	const auto find = [&](std::string_view path) {
		const auto [sector, size] = FindFile(disc.Reader(), path);
		return std::pair(sector, size);
	};
	using Found = std::pair<u32, u32>;
	EXPECT_EQ(find("STR/WOMAP.STR"), Found(FILE_SECTOR, SECTOR));
	EXPECT_EQ(find("STR/OTHER59.STR"), Found(109, 7));
	EXPECT_EQ(find("STRANGE"), Found(99, 5));
	EXPECT_EQ(find("STR/WOMAP.ST"), Found(0, 0));
	EXPECT_EQ(find("WOMAP.STR"), Found(0, 0));
	EXPECT_EQ(find("NONE/WOMAP.STR"), Found(0, 0));

	// An entry that ends behind its directory, and a directory too large to be one.
	disc.At(30)[2 * SECTOR - 34] = 200;
	disc.At(30)[2 * SECTOR - 2] = 200;
	EXPECT_EQ(find("STR/WOMAP.STR"), Found(FILE_SECTOR, SECTOR));
	EXPECT_EQ(find("STR/NONE"), Found(0, 0));
	disc.At(16)[1] = 'X';
	EXPECT_EQ(find("STR/WOMAP.STR"), Found(0, 0));
	Disc huge = WithMaps(SECTOR);
	PutWords(huge.At(16), 156 + 10, {0x7fffffff});
	EXPECT_EQ(FindFile(huge.Reader(), "STRANGE").sector, 0u);
	EXPECT_EQ(FindFile(Disc().Reader(), "STRANGE").sector, 0u);
}

TEST(GamePanelArt, TakesAMapOfJak2FromTheDisc)
{
	constexpr size_t city = 16 + 1024 + 512 * 832, level = 16 + 2048 + 512 * 832;
	constexpr u32 city_at = 1, level_at = 1 + (city + SECTOR - 1) / SECTOR;
	const size_t size = level_at * SECTOR + (level + SECTOR - 1) / SECTOR * SECTOR;
	Disc disc = WithMaps(size);
	std::vector<u8>& file = disc.At(FILE_SECTOR);
	PutWords(file, 24 * 4, {city_at});
	PutWords(file, 6 * 4, {level_at});
	PutWords(file, city_at * SECTOR, {0, 1024});
	PutPalette(file, city_at * SECTOR + 16);
	PutWords(file, level_at * SECTOR, {0, 2048});
	PutPalette(file, level_at * SECTOR + 16);
	PutPalette(file, level_at * SECTOR + 16 + 1024);
	const std::vector<u8> pixels = LinearPixels(512, 832, 8);
	std::copy(pixels.begin(), pixels.end(), file.begin() + city_at * SECTOR + 16 + 1024);
	for (size_t i = 0; i < pixels.size(); i++)
		file[level_at * SECTOR + 16 + 2048 + i] = i < pixels.size() / 2 ? pixels[i] : pixels[i - pixels.size() / 2] & 0x7f;

	Collector out;
	ASSERT_TRUE(PublishDisc(Game::Jak2, disc.Reader(), out.Sink(), 25));
	ASSERT_EQ(out.pictures.size(), 1u);
	EXPECT_EQ(out.pictures[0].name, "map");
	ExpectDoubled(out.pictures[0], 512, 832);

	Collector both;
	ASSERT_TRUE(PublishDisc(Game::Jak2, disc.Reader(), both.Sink(), 7));
	ASSERT_EQ(both.pictures.size(), 2u);
	EXPECT_EQ(both.pictures[0].name, "map");
	ExpectDoubled(both.pictures[0], 512, 416);
	EXPECT_EQ(both.pictures[1].name, "ground");
	ExpectDoubled(both.pictures[1], 512, 416, 0x80);

	// A single pixel stays a square.
	Disc lone = disc;
	std::vector<u8>& flat = lone.At(FILE_SECTOR);
	std::fill_n(flat.begin() + city_at * SECTOR + 16 + 1024, pixels.size(), 5);
	flat[city_at * SECTOR + 16 + 1024 + 100 * 512 + 200] = 9;
	Collector dot;
	ASSERT_TRUE(PublishDisc(Game::Jak2, lone.Reader(), dot.Sink(), 25));
	EXPECT_EQ(std::ranges::count(dot.pictures.at(0).pixels, ArgbColour(9)), 4);

	const auto refused = [&](u32 at, u32 value, s32 scene, const char* what) {
		Disc bad = disc;
		PutWords(bad.At(FILE_SECTOR), at, {value});
		Collector none;
		EXPECT_FALSE(PublishDisc(Game::Jak2, bad.Reader(), none.Sink(), scene)) << what;
		EXPECT_TRUE(none.pictures.empty());
	};
	refused(6 * 4, 0, 7, "no such map");
	refused(6 * 4, level_at + 1, 7, "past the end of the file");
	refused(6 * 4, 0xffffffff, 7, "a wild place");
	refused(level_at * SECTOR, 16, 7, "the palette somewhere else");
	refused(level_at * SECTOR + 4, 1024, 7, "the indices somewhere else");
	for (const s32 scene : {0, 26, -5, 8})
	{
		Collector none;
		EXPECT_FALSE(PublishDisc(Game::Jak2, disc.Reader(), none.Sink(), scene)) << scene;
	}
}

TEST(GamePanelArt, TakesAMapOfJak3FromTheDisc)
{
	constexpr int width = 1024, height = 416;
	constexpr size_t bytes = 16 + 1024 + width * height;
	Disc disc = WithMaps(SECTOR + (bytes + SECTOR - 1) / SECTOR * SECTOR);
	std::vector<u8>& file = disc.At(FILE_SECTOR);
	PutWords(file, 14 * 4, {1});
	PutWords(file, SECTOR, {0, 1024, width, height});
	PutPalette(file, SECTOR + 16);
	for (int i = 0; i < width * height; i++) // four columns, one after the other
		file[SECTOR + 16 + 1024 + (i % width / 256 * height + i / width) * 256 + i % 256] = IndexAt(i % width, i / width, 8);
	Collector out;
	ASSERT_TRUE(PublishDisc(Game::Jak3, disc.Reader(), out.Sink(), 15));
	ASSERT_EQ(out.pictures.size(), 1u);
	EXPECT_EQ(out.pictures[0].name, "map");
	ExpectDoubled(out.pictures[0], width, height);

	for (const u32 at : {8u, 12u})
	{
		Disc bad = disc;
		PutWords(bad.At(FILE_SECTOR), SECTOR + at, {512});
		Collector none;
		EXPECT_FALSE(PublishDisc(Game::Jak3, bad.Reader(), none.Sink(), 15)) << "another size";
	}
	// The desert comes as it is.
	Disc desert = WithMaps(SECTOR + (16 + 1024 + 768 * 768 + SECTOR - 1) / SECTOR * SECTOR);
	std::vector<u8>& sand = desert.At(FILE_SECTOR);
	PutWords(sand, 2 * 4, {1});
	PutWords(sand, SECTOR, {0, 1024, 768, 768});
	PutPalette(sand, SECTOR + 16);
	for (int i = 0; i < 768 * 768; i++)
		sand[SECTOR + 16 + 1024 + (i % 768 / 256 * 768 + i / 768) * 256 + i % 256] = IndexAt(i % 768, i / 768, 8);
	Collector plain;
	ASSERT_TRUE(PublishDisc(Game::Jak3, desert.Reader(), plain.Sink(), 3));
	ExpectMadeUpPicture(plain.pictures.at(0), 768, 768, 8);

	for (const s32 scene : {0, 2, 10, 25})
	{
		Collector none;
		EXPECT_FALSE(PublishDisc(Game::Jak3, disc.Reader(), none.Sink(), scene)) << scene;
	}
}

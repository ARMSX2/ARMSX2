// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Ultimate Spider-Man's panel: its reader, what it takes off the screen, and the portraits and the city from the disc.

#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <cmath>
#include <limits>
#include <string>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::UltimateSpiderMan;

	// The objects the game keeps, at places made up here.
	constexpr u32 DISPLAY = 0x00900000, MAP = 0x00900400, GAUGE = 0x00901000, YELLOW = 0x00901800, MENUS = 0x00902000,
				  WORLD = 0x00903000, FLOW = 0x00904000, HERO = 0x00905000, BODY = 0x00906000, REGION = 0x00907000,
				  ACTORS = 0x00908000, OWNER = 0x00920000, LIFE = 0x00924000, MARKS = 0x00930000, MARK = 0x00931000;
	constexpr u32 FOE = 0, OWN = 1, PARTNER = 2;

	void PutVector(GuestMemory& mem, u32 at, float x, float y, float z)
	{
		mem.Put(at, x);
		mem.Put(at + 4, y);
		mem.Put(at + 8, z);
	}

	/// Shows a gauge with one of its looks, for somebody with this health out of 200.
	void PutGauge(GuestMemory& mem, u32 which, u32 look, float health)
	{
		const u32 gauge = GAUGE + which * 0x100, owner = OWNER + which * 0x100, life = LIFE + which * 0x400;
		const u32 number = 0x8000 | (which + 5);
		mem.Put(DISPLAY + 8 + which * 4, gauge);
		mem.Put(gauge + 0x30, number);
		mem.Put(gauge + 0x38, look);
		mem.Put<u32>(gauge + 0x54, 1);
		mem.Put(ACTORS + (which + 5) * 8, owner);
		mem.Put(ACTORS + (which + 5) * 8 + 4, number);
		mem.Put(owner + 0x68, life);
		mem.Put(life + 0x200, health);
		mem.Put(life + 0x204, 0.0f);
		mem.Put(life + 0x208, 200.0f);
	}

	/// What the game's drawing found out about it is not there.
	void PutMark(GuestMemory& mem, u32 index, u32 kind, float north, float east)
	{
		const u32 mark = MARK + index * 0x40;
		mem.Put(MARKS + index * 4, mark);
		PutVector(mem, mark + 0x14, -350 - east, 5, 200 - north);
		mem.Put(mark + 0x20, kind);
		mem.Put<u8>(mark + 0x24, 1);
		mem.Put(MAP + 0x364, MARKS + (index + 1) * 4);
	}

	/// He stands 20 metres north of the picture's middle and 30 east of it, and looks east.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put(0x69bbfc, DISPLAY);
		mem.Put(DISPLAY + 4, MAP);
		mem.Put<u32>(MAP + 0x3b4, 0x70eac0);
		mem.Put<u32>(MAP + 0x3a4, 1);
		mem.Put(MAP + 0x3a8, 1000.0f);
		mem.Put(MAP + 0x360, MARKS);
		mem.Put(MAP + 0x364, MARKS);
		mem.Put(0x69bc00, MENUS);
		mem.Put<s32>(MENUS + 8, -1);
		mem.Put(0x698fa4, FLOW);
		mem.Put(0x66c5cc, WORLD);
		mem.Put(0x747c58, ACTORS);
		mem.Put(WORLD + 0x234, HERO);
		mem.Put(HERO + 0x14, BODY);
		mem.Put(HERO + 0x48, REGION);
		mem.Put<u32>(REGION + 0x50, 0x48d0);
		PutVector(mem, BODY + 0x20, -1, 0, 0);
		PutVector(mem, BODY + 0x30, -380, 5, 180);
		PutGauge(mem, OWN, 5, 150);
		mem.Put(GAUGE + OWN * 0x100 + 0x44, YELLOW);
		mem.Put<u32>(0x37df20, 0x0c0e203f);
		mem.Put<u32>(0x37df34, 0x0c0e203f);
		mem.Put<u32>(0x37df48, 0x0c0e203f);
		mem.Put<u32>(0x3845a8, 0x14400003);
		return mem;
	}
} // namespace

TEST(GamePanels, UltimateSpiderManTurnsItsMapWithTheCamera)
{
	constexpr u32 CAMERA = 0x00940000, VIEW = 0x00941000;
	GuestMemory mem = Playing();
	EXPECT_EQ(mem.Read(GAME)[Turned], KEEPS_TURN) << "there is no camera";
	mem.Put(WORLD + 0x238, CAMERA);
	EXPECT_EQ(mem.Read(GAME)[Turned], KEEPS_TURN);
	mem.Put(CAMERA + 0x14, VIEW);
	// It turns by so many degrees from the north to the east and looks down by so many.
	const auto look = [&mem](float turn, float down) {
		const float side = std::sin(turn * 3.14159265f / 180), ahead = std::cos(turn * 3.14159265f / 180);
		const float below = std::sin(down * 3.14159265f / 180), level = std::cos(down * 3.14159265f / 180);
		PutVector(mem, VIEW + 0x10, -(side * below), level, -(ahead * below));
		PutVector(mem, VIEW + 0x20, -(side * level), -below, -(ahead * level));
		return mem.Read(GAME)[Turned];
	};
	for (const float turn : {0.0f, 30.0f, 90.0f, -45.0f, -120.0f, 179.0f})
	{
		for (const float down : {0.0f, 40.0f, 90.0f, -60.0f})
			EXPECT_NEAR(look(turn, down), turn * -10, 1) << turn << " and down " << down;
	}
	EXPECT_EQ(mem.Read(GAME)[Facing], 90) << "he himself has not turned";
	look(0, std::numeric_limits<float>::quiet_NaN());
	EXPECT_EQ(mem.Read(GAME)[Turned], KEEPS_TURN);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
}

TEST(GamePanels, UltimateSpiderManIsTheUsDisc)
{
	EXPECT_EQ(Identify("SLUS-20870", 0xFDD12792), GAME);
	EXPECT_EQ(Identify("SLUS-20870", 0xFDD12793), Game::None);
}

TEST(GamePanels, ReadsUltimateSpiderMan)
{
	const Frame f = Playing().Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 750);
	EXPECT_EQ(f[Capacity], 1000);
	EXPECT_EQ(f[Face], 1);
	EXPECT_EQ(f[Weak], 0);
	EXPECT_EQ(f[FoeCapacity], 0);
	EXPECT_EQ(f[PartnerCapacity], 0);
	EXPECT_EQ(f[North], 200);
	EXPECT_EQ(f[East], 300);
	EXPECT_EQ(f[Facing], 90);
	EXPECT_EQ(f[Indoors], 0);
	EXPECT_EQ(f[Nearby], 0);
}

TEST(GamePanels, UltimateSpiderMansNorthIsAgainstZ)
{
	GuestMemory mem = Playing();
	PutVector(mem, BODY + 0x20, 0, 0, -1);
	EXPECT_EQ(mem.Read(GAME)[Facing], 0);
	PutVector(mem, BODY + 0x20, 1, 0, 0);
	EXPECT_EQ(mem.Read(GAME)[Facing], -90);
}

TEST(GamePanels, UltimateSpiderManHasNoPageWhileTheGameShowsNoGauges)
{
	const GuestMemory mem = Playing();
	ExpectRejected<u32>(mem, GAME, FLOW + 0x58, 1, "the title");
	ExpectRejected<u32>(mem, GAME, FLOW + 0x178, 1, "a scene");
	ExpectRejected<u32>(mem, GAME, WORLD + 0x3ac, 3, "it loads");
	ExpectRejected<s32>(mem, GAME, MENUS + 8, 0, "a menu");
	ExpectRejected<u32>(mem, GAME, MAP + 0x3b4, 0x70eac4, "another map");
	constexpr u32 OWN_GAUGE = GAUGE + OWN * 0x100, OWN_LIFE = LIFE + OWN * 0x400, ROW = ACTORS + (OWN + 5) * 8;
	ExpectRejected<u32>(mem, GAME, OWN_GAUGE + 0x54, 0, "his gauge is hidden");
	ExpectRejected<u32>(mem, GAME, OWN_GAUGE + 0x38, 6, "it has no look");
	ExpectRejected<u32>(mem, GAME, OWN_GAUGE + 0x30, 0, "it has no owner");
	ExpectRejected<u32>(mem, GAME, OWN_GAUGE + 0x30, 0x4000 | (OWN + 5), "its owner is gone");
	for (const u32 pointer : {0x69bbfcu, 0x69bc00u, 0x66c5ccu, 0x698fa4u, 0x747c58u, DISPLAY + 4, DISPLAY + 0xc, WORLD + 0x234, HERO + 0x14, ROW,
			 OWNER + OWN * 0x100 + 0x68})
	{
		for (const u32 wild : {0u, 2u, 0xfffffffcu})
			ExpectRejected(mem, GAME, pointer, wild, "a pointer");
	}
	ExpectRejected(mem, GAME, OWN_LIFE + 0x200, 210.0f, "more than all of his health");
	ExpectRejected(mem, GAME, OWN_LIFE + 0x208, 0.0f, "no health at all");
	ExpectRejected(mem, GAME, OWN_LIFE + 0x208, -200.0f, "limits that are the wrong way round");
	ExpectRejected(mem, GAME, OWN_LIFE + 0x200, NOT_A_NUMBER, "no number");
	for (const u32 at : {0x20u, 0x28u, 0x30u, 0x38u})
		ExpectRejected(mem, GAME, BODY + at, NOT_A_NUMBER, "a place");
	for (const u32 at : {0x30u, 0x38u})
		ExpectRejected(mem, GAME, BODY + at, -30001.0f, "far away");
}

TEST(GamePanels, UltimateSpiderMansOwnersAreInTheirList)
{
	// A number past the end of the list, with a row there that would do.
	GuestMemory mem = Playing();
	constexpr u32 PAST = 0x2800;
	mem.Put<u32>(GAUGE + OWN * 0x100 + 0x30, PAST);
	mem.Put<u32>(ACTORS + PAST * 8, OWNER + OWN * 0x100);
	mem.Put<u32>(ACTORS + PAST * 8 + 4, PAST);
	EXPECT_EQ(mem.Read(GAME)[Valid], 0);
	// The first row is nobody's.
	mem.Put<u32>(GAUGE + OWN * 0x100 + 0x30, 0);
	mem.Put<u32>(ACTORS, OWNER + OWN * 0x100);
	EXPECT_EQ(mem.Read(GAME)[Valid], 0);
}

TEST(GamePanels, UltimateSpiderMansGaugesSayWhoseTheyAre)
{
	GuestMemory mem = Playing();
	const auto look = [&](u32 which, u32 number, Field field) {
		PutGauge(mem, which, number, 100);
		return mem.Read(GAME)[field];
	};
	const int heroes[] = {2, 2, 2, 2, 3, 1}, foes[] = {2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 0}, partners[] = {8, 2, 6};
	for (u32 i = 0; i < std::size(heroes); i++)
		EXPECT_EQ(look(OWN, i, Face), heroes[i]) << i;
	for (u32 i = 0; i < std::size(foes); i++)
		EXPECT_EQ(look(FOE, i, Foe), foes[i]) << i;
	for (u32 i = 0; i < std::size(partners); i++)
		EXPECT_EQ(look(PARTNER, i, Partner), partners[i]) << i;
	PutGauge(mem, FOE, 1, 50);
	PutGauge(mem, PARTNER, 2, 20);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[FoeHealth], 250);
	EXPECT_EQ(f[FoeCapacity], 1000);
	EXPECT_EQ(f[PartnerHealth], 100);
	EXPECT_EQ(f[PartnerCapacity], 1000);
	EXPECT_EQ(look(FOE, 12, FoeCapacity), 0);
	EXPECT_EQ(look(PARTNER, 3, PartnerCapacity), 0);
}

TEST(GamePanels, UltimateSpiderMansHealthStartsAtTheLeast)
{
	GuestMemory mem = Playing();
	mem.Put(LIFE + OWN * 0x400 + 0x204, 100.0f);
	EXPECT_EQ(mem.Read(GAME)[Health], 500);
	mem.Put(LIFE + OWN * 0x400 + 0x200, 80.0f);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	EXPECT_EQ(mem.Read(GAME)[Health], 0);
	mem.Put(LIFE + OWN * 0x400 + 0x200, 200.5f);
	EXPECT_EQ(mem.Read(GAME)[Health], 1000);
	mem.Put<u8>(YELLOW + 0x10, 4);
	EXPECT_EQ(mem.Read(GAME)[Weak], 1);
	mem.Put<u8>(YELLOW + 0x10, 0xfb);
	EXPECT_EQ(mem.Read(GAME)[Weak], 0);
}

TEST(GamePanels, UltimateSpiderManHasNoMapWhereTheGameHasNone)
{
	const auto indoors = [](u32 at, u32 value) {
		GuestMemory mem = Playing();
		PutMark(mem, 0, 14, 25, 30);
		mem.Put<u32>(0x50, 0x100); // not a region
		mem.Put(at, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Nearby], !f[Indoors]);
		return f[Indoors];
	};
	EXPECT_EQ(indoors(MAP + 0x3a4, 1), 0);
	EXPECT_EQ(indoors(MAP + 0x3a4, 0), 1);
	EXPECT_EQ(indoors(REGION + 0x50, 0x4100), 1);
	EXPECT_EQ(indoors(REGION + 0x50, 0x44000), 1);
	EXPECT_EQ(indoors(REGION + 0x50, ~0x40100u), 0);
	EXPECT_EQ(indoors(HERO + 0x48, 0), 0) << "between regions";
}

TEST(GamePanels, UltimateSpiderMansMarksAreThoseOnTheGamesMap)
{
	GuestMemory mem = Playing();
	PutMark(mem, 0, 1, 70, 30);
	PutMark(mem, 1, 0, 20, 30); // himself
	PutMark(mem, 2, 14, 20, 60);
	PutMark(mem, 3, 19, 10, 30);
	PutMark(mem, 4, 2, 21, 30);
	mem.Put<u8>(MARK + 4 * 0x40 + 0x24, 0);
	PutMark(mem, 5, 2, 21, 30);
	mem.Put<u8>(MARK + 5 * 0x40 + 0x26, 1);
	PutMark(mem, 6, 20, 21, 30); // no such kind
	PutMark(mem, 7, 3, 20, 5000);
	PutMark(mem, 8, 3, -5000, 30);
	PutMark(mem, 9, 3, NOT_A_NUMBER, 30);
	PutMark(mem, 10, 3, 21, 30);
	mem.Put(MARK + 10 * 0x40 + 0x18, NOT_A_NUMBER);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Nearby], 3);
	const u32 looks[] = {0xd1baba, 0x24dd26, 0xe6d03f};
	const s16 east[] = {300, 600, 300}, north[] = {100, 200, 700};
	for (int i = 0; i < 3; i++)
	{
		EXPECT_EQ(PointX(f[Points + i * 2]), east[i]) << i;
		EXPECT_EQ(PointY(f[Points + i * 2]), north[i]) << i;
		EXPECT_EQ(static_cast<u32>(f[Points + i * 2 + 1]), looks[i] << 8 | MARKER_PLAIN) << i << ": it waits on the rim";
	}
}

TEST(GamePanels, UltimateSpiderMansMapHasElevenMarksAndAllThatAreNear)
{
	/// How many show of 14 around him, each a metre farther away than the one before.
	const auto shown = [](float nearest, const auto& change) {
		GuestMemory mem = Playing();
		PutMark(mem, 0, 0, 20, 30); // himself, whom the game counts too
		for (u32 i = 0; i < 14; i++)
			PutMark(mem, i + 1, 2, 20 + nearest + i, 30);
		change(mem);
		return mem.Read(GAME)[Nearby];
	};
	const auto nothing = [](GuestMemory&) {};
	EXPECT_EQ(shown(100, nothing), 14);
	EXPECT_EQ(shown(500, nothing), 10);
	EXPECT_EQ(shown(188.5f, nothing), 12) << "up to 200 metres";
	EXPECT_EQ(shown(500, [](GuestMemory& mem) { mem.Put<u8>(MARK + 0x26 + 3 * 0x40, 1); }), 9) << "one that is left out counts";
	EXPECT_EQ(shown(500, [](GuestMemory& mem) { mem.Put<u8>(MARK + 0x24 + 3 * 0x40, 0); }), 10) << "one that is not on the map does not";
	// Up and down too: he is at 5 metres.
	EXPECT_EQ(shown(188.5f, [](GuestMemory& mem) { mem.Put(MARK + 0x18 + 12 * 0x40, 105.0f); }), 11);

	const auto high = [](float highest) {
		GuestMemory mem = Playing();
		PutMark(mem, 0, 2, 25, 30);
		mem.Put(MAP + 0x3a8, highest);
		return mem.Read(GAME)[Nearby];
	};
	EXPECT_EQ(high(5), 1);
	EXPECT_EQ(high(4), 0) << "higher up than the map shows";
}

TEST(GamePanels, UltimateSpiderMansNearestMarksGoFirst)
{
	GuestMemory mem = Playing();
	for (u32 i = 0; i < MARKER_COUNT + 8; i++)
		PutMark(mem, i, 2, 20 + 100.0f - i, 30);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Nearby], static_cast<s32>(MARKER_COUNT));
	EXPECT_EQ(PointY(f[Points]), 200 + 1000 - 10 * static_cast<s32>(MARKER_COUNT + 7));
	mem.Put<u32>(MAP + 0x364, MARKS + 8);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 2) << "what is left behind the end of the list";
	mem.Put<u32>(MAP + 0x364, 0xfffffffc);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	mem.Put<u32>(MAP + 0x360, 0);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 0);
}

TEST(GamePanels, UltimateSpiderManTakesEachGaugeOffByItself)
{
	GuestMemory mem = Playing();
	ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());
	const auto word = [&](u32 at) {
		u32 value;
		std::memcpy(&value, &mem.Bytes()[at], 4);
		return value;
	};
	constexpr std::pair<Item, u32> places[] = {{Item::Foe, 0x37df20}, {Item::Health, 0x37df34}, {Item::Party, 0x37df48}, {Item::Map, 0x3845a8}};
	OwnDisplay display;
	for (const auto& [item, at] : places)
	{
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), Bit(item), false));
		for (const auto& [other, place] : places)
		{
			const u32 there = place == 0x3845a8 ? 0x14400003 : 0x0c0e203f, gone = place == 0x3845a8 ? 0x100000a0 : 0;
			EXPECT_EQ(word(place), other == item ? gone : there) << std::hex << place;
		}
	}
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), Playing().Bytes());
	ExpectNothingIsWrittenTo(GAME, Playing().Bytes(), 0x69bbfc, {0x37df20, 0x37df34, 0x37df48, 0x3845a8});
}

// ---- The disc ----

namespace
{
	constexpr u32 PAK = 40, START = 0x10000, BLOCK = 0x8000;
	const char* const PEOPLE[] = {
		"peter", "spiderman", "venom", "beetle", "carnage", "wolverine", "rhino", "sable", "goblin", "shocker", "electro_nosuit", "electro"};
	const u32 PACKS[] = {0x92cbc372, 0x003a261a, 0x0fd47256, 0x69836d94, 0x10c83fba, 0x0d02266c,
		0xb2705383, 0x0fd47256, 0xfc534056, 0x46e5cc41, 0xd81816cd, 0x7821a050};

	constexpr u32 VENOM = 2, SABLE = 7;

	void PutWord(std::vector<u8>& to, size_t at, u32 value) { std::memcpy(&to[at], &value, 4); }

	u32 Number(const std::string& name)
	{
		u32 number = 0;
		for (const char c : name)
			number = number * 33 + static_cast<u8>(c);
		return number;
	}

	/// The colour of an entry. The blocks have 3 bytes for one, and the portraits 4.
	std::array<u8, 3> Color(u32 i, u8 seed) { return {static_cast<u8>(i * 7 + seed), static_cast<u8>(i * 3), static_cast<u8>(200 - i)}; }

	/// A picture as the game has it, whose pixels count up.
	std::vector<u8> Tim(u32 width, u32 height, u32 bits, u32 parts, u8 seed)
	{
		const u32 size = width * height * bits / 8;
		std::vector<u8> out(0x100 + size + (parts << bits));
		std::memcpy(&out[0], "TIM2", 4);
		PutWord(out, 0x8c, 0x80);
		out[0x92] = parts == 3 ? 0x42 : bits == 8 ? 3 : 0x43;
		out[0x93] = bits == 8 ? 5 : 4;
		PutWord(out, 0x94, width | height << 16);
		for (u32 i = 0; i < size; i++)
		{
			// With 16 colours, each row starts one further than the row above it.
			const u32 at = 2 * i + 2 * i / width;
			out[0x100 + i] = bits == 8 ? i : (at & 15) | ((at + 1) & 15) << 4;
		}
		for (u32 i = 0; i < 1u << bits; i++)
		{
			std::ranges::copy(Color(i, seed), &out[0x100 + size + i * parts]);
			if (parts == 4)
				out[0x100 + size + i * 4 + 3] = i % 2 ? 0x80 : 0x20;
		}
		return out;
	}

	/// LZO1X with nothing but bytes as they are.
	std::vector<u8> Pack(const std::vector<u8>& data)
	{
		std::vector<u8> out;
		size_t rest = data.size() - 18;
		out.push_back(0);
		for (; rest > 255; rest -= 255)
			out.push_back(0);
		out.push_back(rest);
		out.insert(out.end(), data.begin(), data.end());
		out.insert(out.end(), {0x11, 0, 0});
		return out;
	}

	/// A pack with a picture, and maybe another one, cut into blocks of `cut` bytes.
	std::vector<u8> PackWith(u32 name, const std::vector<u8>& picture, size_t cut, u32 other = 0, const std::vector<u8>& second = {})
	{
		constexpr u32 TOP = 0x100;
		std::vector<u8> data(TOP + 0x80);
		PutWord(data, 28, TOP);
		// Rows that are not it: another name, another kind, and a place that is no picture.
		const u32 kind = static_cast<u32>(picture.size()) << 8 | 1;
		const u32 rows[][4] = {{0x40, name + 1, kind, 0x80}, {0x50, name, kind + 1, 0x80 + static_cast<u32>(picture.size() + second.size())}, {0x60, name, kind, 0x10},
			{0x70, name, 0x7fffff01, 0x80}, {0x80, name, 0x10001, 0x7fffff00}, {0x90, name, kind, 0x80}};
		for (const auto& [at, number, what, place] : rows)
		{
			PutWord(data, at, number);
			PutWord(data, at + 4, what);
			PutWord(data, at + 8, place);
		}
		PutWord(data, 0xa0, other);
		PutWord(data, 0xa4, static_cast<u32>(second.size()) << 8 | 1);
		PutWord(data, 0xa8, 0x80 + picture.size());
		data.insert(data.end(), picture.begin(), picture.end());
		data.insert(data.end(), second.begin(), second.end());
		std::vector<u8> decoy = picture;
		std::ranges::reverse(std::span(decoy).subspan(0x100));
		data.insert(data.end(), decoy.begin(), decoy.end());
		std::vector<u8> out;
		for (size_t from = 0; from < data.size(); from += cut)
		{
			const std::vector<u8> piece(data.begin() + from, data.begin() + std::min(from + cut, data.size())), packed = Pack(piece);
			const size_t at = out.size();
			out.resize(at + BLOCK);
			PutWord(out, at, 0x436c466e);
			PutWord(out, at + 24, piece.size());
			PutWord(out, at + 40, data.size());
			PutWord(out, at + 44, from);
			std::ranges::copy(packed, out.begin() + at + 0x40);
		}
		return out;
	}

	struct Part
	{
		std::string name;
		u32 number;
		std::vector<u8> data;
	};

	std::vector<Part> AllParts(int blocks = 152)
	{
		std::vector<Part> parts;
		int made = 0;
		for (char row = 'B'; row <= 'T'; row++)
		{
			for (char column = 'C'; column <= 'O' && made < blocks; column++, made++)
			{
				// The first is half as high, as one of the game's is.
				const u32 number = Number({static_cast<char>(row + 32), static_cast<char>(column + 32)});
				parts.push_back({{row, column}, number, PackWith(number, Tim(64, made ? 64 : 32, 4, 3, made), made == 1 ? 0x400 : 0x4000)});
			}
		}
		const auto name = [](u32 i) { return Number("i_hg_" + std::string(PEOPLE[i]) + "_icon"); };
		const auto portrait = [](u32 i) { return Tim(i % 2 ? 128 : 64, 64, i % 2 ? 8 : 4, 4, i); };
		for (u32 i = 0; i < std::size(PEOPLE); i++)
		{
			if (i == VENOM) // one pack has both
				parts.push_back({"SOMEBODY", PACKS[i], PackWith(name(i), portrait(i), 0x2000, name(SABLE), portrait(SABLE))});
			else if (i != SABLE)
				parts.push_back({"SOMEBODY", PACKS[i], PackWith(name(i), portrait(i), 0x4000)});
		}
		// Not blocks of the city, whatever their names begin with.
		for (const char* name : {"BCD", "AC", "UC", "BB", "BP"})
			parts.push_back({name, 99, PackWith(99, Tim(64, 64, 4, 3, 0), 0x4000)});
		// A block without a picture.
		parts.push_back({"TO", 98, PackWith(90, Tim(64, 64, 4, 3, 0), 0x4000)});
		return parts;
	}

	Disc PackedDisc(const std::vector<Part>& parts)
	{
		Disc disc;
		std::vector<u8>& volume = disc.Add(16, 2048);
		std::memcpy(&volume[1], "CD001", 5);
		PutWord(volume, 156 + 2, 20);
		PutWord(volume, 156 + 10, 2048);
		const auto entry = [&](u32 at, const std::string& name, u32 sector, u32 size, u8 flags) {
			std::vector<u8>& list = disc.Add(at, 2048);
			list[0] = 33 + name.size() + 1;
			list[25] = flags;
			list[32] = name.size();
			std::memcpy(&list[33], name.data(), name.size());
			PutWord(list, 2, sector);
			PutWord(list, 10, size);
		};
		std::vector<u8> pak(START);
		PutWord(pak, 24, START);
		PutWord(pak, 32, parts.size() * 0x50);
		for (size_t i = 0; i < parts.size(); i++)
		{
			const size_t row = 0x38 + i * 0x50;
			PutWord(pak, row, parts[i].number);
			PutWord(pak, row + 8, pak.size() - START);
			PutWord(pak, row + 24, parts[i].data.size());
			std::ranges::copy(parts[i].name, &pak[row + 0x30]);
			pak.insert(pak.end(), parts[i].data.begin(), parts[i].data.end());
		}
		entry(20, "PACKS", 21, 2048, 2);
		entry(21, "AMALGA.PAK;1", PAK, pak.size(), 0);
		disc.Add(PAK, 0) = std::move(pak);
		return disc;
	}

	bool Loads(const std::vector<Part>& parts, Collector& out) { return PublishDisc(GAME, PackedDisc(parts).Reader(), out.Sink(), 0); }

	u32 Argb(u32 i, u8 seed, u32 alpha = 255)
	{
		const auto color = Color(i, seed);
		return alpha << 24 | color[0] << 16 | color[1] << 8 | color[2];
	}

	/// The colour of the city at a pixel of the whole picture.
	u32 PixelAt(const Collector& city, int x, int y)
	{
		for (const Picture& p : city.pictures)
		{
			if (p.name == "map" && p.tile == y / 304 * 4 + x / 216)
				return p.pixels[y % 304 * 216 + x % 216];
		}
		return 0;
	}
} // namespace

TEST(GamePanelArt, HasThePortraitsOfUltimateSpiderManFirst)
{
	Collector out;
	ASSERT_TRUE(Loads(AllParts(), out));
	ASSERT_EQ(out.pictures.size(), 12u + 16u);
	for (u32 i = 0; i < 12; i++)
	{
		const auto found = std::ranges::find(out.pictures, PEOPLE[i], &Picture::name);
		ASSERT_LT(found - out.pictures.begin(), 12) << PEOPLE[i];
		const Picture& p = *found;
		ASSERT_EQ(p.width, i % 2 ? 128 : 64);
		ASSERT_EQ(p.height, 64);
		EXPECT_EQ(p.pixels[2], Argb(2, i, 0x40));
		EXPECT_EQ(p.pixels[3], Argb(3, i));
		// With 256 colours, the second and the third eight of each 32 change places.
		EXPECT_EQ(p.pixels[8 + 1], Argb(i % 2 ? 17 : 9, i));
		if (i % 2)
		{
			EXPECT_EQ(p.pixels[16 + 1], Argb(9, i));
			EXPECT_EQ(p.pixels[24 + 1], Argb(25, i));
		}
	}
}

TEST(GamePanelArt, PutsTheCityOfUltimateSpiderManTogether)
{
	Collector out;
	ASSERT_TRUE(Loads(AllParts(), out));
	const Picture& map = out.pictures[12];
	EXPECT_EQ(map.name, "map");
	EXPECT_EQ(map.width, 216);
	EXPECT_EQ(map.height, 304);
	EXPECT_EQ(PixelAt(out, 31, 5), 0xff17314cu) << "the first row starts half a block further east";
	for (int block = 0; block < 152; block++)
	{
		const int row = block / 13, column = block % 13, x = column * 64 + (row % 2 ? 0 : 32) + 5, y = row * 64 + 10;
		EXPECT_EQ(PixelAt(out, x, y), Argb(block ? 15 : 10, block)) << block;
	}
	EXPECT_EQ(PixelAt(out, 863, 64 + 5), 0xff17314cu);
	EXPECT_EQ(PixelAt(out, 32, 63), Argb(15, 0)) << "the last line of the low one";
	EXPECT_EQ(PixelAt(out, 400, 1215), 0xff17314cu);
}

TEST(GamePanelArt, ReadsThePacksOfUltimateSpiderManInTheOrderOfTheDisc)
{
	const std::vector<Part> parts = AllParts();
	Disc disc = PackedDisc(parts);
	// The list has them in another order than the disc.
	std::vector<u8>& pak = disc.At(PAK);
	for (size_t i = 0, j = parts.size() - 1; i < j; i += 3, j--)
		std::swap_ranges(&pak[0x38 + i * 0x50], &pak[0x38 + (i + 1) * 0x50], &pak[0x38 + j * 0x50]);
	std::vector<u32> sectors;
	const SectorReader noting = [&, read = disc.Reader()](u32 sector, std::span<u8> dest) {
		if (sector > PAK)
			sectors.push_back(sector);
		return read(sector, dest);
	};
	Collector out;
	ASSERT_TRUE(PublishDisc(GAME, noting, out.Sink(), 0));
	EXPECT_EQ(out.pictures.size(), 12u + 16u);
	EXPECT_EQ(PixelAt(out, 32 + 5, 10), Argb(10, 0));
	EXPECT_EQ(PixelAt(out, 64 + 32 + 5, 10), Argb(15, 1));
	EXPECT_EQ(sectors.size(), 152u + 11u + 1u) << "each once, also the one with two portraits";
	EXPECT_TRUE(std::ranges::is_sorted(sectors));
}

TEST(GamePanelArt, TakesNoOtherPacksForUltimateSpiderMans)
{
	Collector out;
	EXPECT_FALSE(Loads(AllParts(151), out)) << "a block is missing";
	EXPECT_EQ(out.pictures.size(), 12u);
	std::vector<Part> parts = AllParts();
	std::erase_if(parts, [](const Part& p) { return p.number == PACKS[3]; });
	parts.push_back({"SOMEBODY", PACKS[3], PackWith(5, Tim(64, 64, 4, 4, 0), 0x4000)});
	Collector none;
	EXPECT_FALSE(Loads(parts, none)) << "a portrait is missing";
	Collector two;
	two.limit = 2;
	EXPECT_FALSE(Loads(AllParts(), two));
	EXPECT_EQ(two.pictures.size(), 2u);
	Disc cut = PackedDisc(AllParts());
	cut.At(PAK).resize(0x20000);
	Collector short_;
	EXPECT_FALSE(PublishDisc(GAME, cut.Reader(), short_.Sink(), 0));
	Disc other = PackedDisc(AllParts());
	other.At(21)[33] = 'B';
	EXPECT_FALSE(PublishDisc(GAME, other.Reader(), short_.Sink(), 0));
}

namespace
{
	/// The first portrait's pack with this for its first block, which is to unpack to `size` bytes.
	std::vector<Part> WithBlock(const std::vector<u8>& packed, u32 size)
	{
		std::vector<Part> parts = {{"SOMEBODY", PACKS[0], std::vector<u8>(BLOCK)}};
		std::vector<u8>& data = parts[0].data;
		PutWord(data, 0, 0x436c466e);
		PutWord(data, 24, size);
		PutWord(data, 40, size);
		std::ranges::copy(packed, data.begin() + 0x40);
		return parts;
	}

	constexpr u32 SIDE = 256, PIXELS = 0x40 + 0x100, WHOLE = PIXELS + SIDE * SIDE + 256 * 3;

	/// A pack's list and the start of a picture of 256 by 256, up to its pixels.
	std::vector<u8> Start()
	{
		std::vector<u8> data(PIXELS);
		PutWord(data, 28, 0x40);
		PutWord(data, 0x30, Number("i_hg_peter_icon"));
		PutWord(data, 0x34, (WHOLE - 0x40) << 8 | 1);
		std::memcpy(&data[0x40], "TIM2", 4);
		PutWord(data, 0x40 + 0x8c, 0x80);
		data[0x40 + 0x92] = 2;
		data[0x40 + 0x93] = 5;
		PutWord(data, 0x40 + 0x94, SIDE | SIDE << 16);
		return data;
	}

	/// Writes LZO1X command by command, and what each of them stands for.
	struct Packer
	{
		std::vector<u8> packed, data;
		std::vector<size_t> plain; // where bytes as they are start and end in `packed`
		u8 seed = 0;

		void Put(std::initializer_list<u32> bytes) { packed.insert(packed.end(), bytes.begin(), bytes.end()); }

		void Longer(size_t count, size_t most)
		{
			if (count <= most)
				return;
			for (count -= most; count > 255; count -= 255)
				packed.push_back(0);
			packed.push_back(count);
		}

		void Bytes(std::span<const u8> bytes)
		{
			plain.push_back(packed.size());
			packed.insert(packed.end(), bytes.begin(), bytes.end());
			plain.push_back(packed.size());
			data.insert(data.end(), bytes.begin(), bytes.end());
		}

		std::vector<u8> Some(size_t count)
		{
			std::vector<u8> bytes(count);
			for (u8& byte : bytes)
				byte = seed = seed * 5 + 113;
			return bytes;
		}

		/// At least 4 bytes as they are. Neither these nor any others may come right before them.
		void Run(std::span<const u8> bytes)
		{
			packed.push_back(bytes.size() - 3 <= 15 ? bytes.size() - 3 : 0);
			Longer(bytes.size() - 3, 15);
			Bytes(bytes);
		}

		/// The bytes that a command repeats, and up to 3 as they are after them.
		void Again(size_t back, size_t count, u32 rest)
		{
			for (; count; count--)
				data.push_back(data[data.size() - back]);
			Bytes(Some(rest));
		}

		void TwoBytes(u32 back, u32 rest) // only after 1 to 3 bytes as they are
		{
			Put({((back - 1) & 3) << 2 | rest, (back - 1) >> 2});
			Again(back, 2, rest);
		}

		void ThreeBytes(u32 back, u32 rest) // only after a run
		{
			Put({((back - 0x801) & 3) << 2 | rest, (back - 0x801) >> 2});
			Again(back, 3, rest);
		}

		void Near(u32 back, u32 count, u32 rest)
		{
			Put({(count - 1) << 5 | ((back - 1) & 7) << 2 | rest, (back - 1) >> 3});
			Again(back, count, rest);
		}

		void Middle(u32 back, u32 count, u32 rest)
		{
			packed.push_back(0x20 | (count - 2 <= 31 ? count - 2 : 0));
			Longer(count - 2, 31);
			Put({((back - 1) & 63) << 2 | rest, (back - 1) >> 6});
			Again(back, count, rest);
		}

		void Far(u32 back, u32 count, u32 rest)
		{
			packed.push_back(0x10 | ((back - 0x4000) >> 14) << 3 | (count - 2 <= 7 ? count - 2 : 0));
			Longer(count - 2, 7);
			Put({((back - 0x4000) & 63) << 2 | rest, ((back - 0x4000) & 0x3fff) >> 6});
			Again(back, count, rest);
		}
	};

	/// A pack with every kind of command. It begins with `first` bytes in the form that only the first command has.
	Packer EveryCommand(u32 first)
	{
		Packer p;
		const std::vector<u8> start = Start();
		p.packed.push_back(17 + first);
		p.Bytes(std::span(start).first(first));
		if (first < 4)
			p.TwoBytes(1, 0); // the pack begins with zeros
		else
			p.Middle(1, 3, 0);
		p.Run(std::span(start).subspan(p.data.size()));
		p.Near(300, 3, 0);
		p.Run(p.Some(18));
		p.Near(17, 4, 0);
		p.Run(p.Some(19));
		p.Near(9, 5, 0);
		p.Run(p.Some(3000));
		p.ThreeBytes(0x801, 1);
		p.TwoBytes(1, 2);
		p.TwoBytes(0x400, 3);
		p.TwoBytes(7, 0);
		p.Run(p.Some(4));
		p.ThreeBytes(0xc00, 0);
		p.Near(1, 3, 0);
		p.Near(0x800, 8, 3);
		p.Near(13, 5, 2);
		p.Near(2, 4, 1);
		p.Middle(1, 33, 0);
		p.Middle(5, 34, 1);
		p.Middle(700, 3, 2);
		p.Middle(3000, 16000, 3);
		p.Middle(0x4000, 40, 0);
		p.Far(0x4001, 3, 0);
		p.Far(0x4321, 9, 3);
		p.Far(0x4800, 10, 0);
		p.Run(p.Some(500));
		p.Middle(499, 0x5000, 1);
		p.Far(0x8001, 700, 1);
		p.Far(0x8765, 4, 0);
		p.Run(p.Some(100));
		p.Middle(97, WHOLE - 256 * 3 - p.data.size(), 0);
		p.Run(p.Some(256 * 3));
		p.Put({0x11, 0, 0});
		return p;
	}
} // namespace

TEST(GamePanelArt, UnpacksEveryCommandOfUltimateSpiderMansPacks)
{
	for (const u32 first : {1u, 2u, 3u, 4u, 24u})
	{
		const Packer p = EveryCommand(first);
		ASSERT_EQ(p.data.size(), WHOLE);
		ASSERT_LT(p.packed.size(), BLOCK - 0x40);
		Collector out;
		Loads(WithBlock(p.packed, WHOLE), out);
		ASSERT_EQ(out.pictures.size(), 1u) << first;
		const Picture& picture = out.pictures[0];
		ASSERT_EQ(picture.pixels.size(), SIDE * SIDE);
		for (u32 i = 0; i < SIDE * SIDE; i++)
		{
			const u32 at = p.data[PIXELS + i], entry = (at & ~0x18) | (at & 8) << 1 | (at & 16) >> 1;
			const u8* color = &p.data[PIXELS + SIDE * SIDE + entry * 3];
			ASSERT_EQ(picture.pixels[i], 0xff000000 | color[0] << 16 | color[1] << 8 | color[2]) << first << ": " << i;
		}
	}
}

TEST(GamePanelArt, SurvivesBrokenPacksOfUltimateSpiderMan)
{
	const Packer all = EveryCommand(2);
	const std::vector<u8>& packed = all.packed;
	const auto shows = [](const std::vector<Part>& parts) {
		Collector out;
		Loads(parts, out);
		return !out.pictures.empty();
	};
	ASSERT_TRUE(shows(WithBlock(packed, WHOLE)));
	EXPECT_FALSE(shows(WithBlock(packed, WHOLE - 1))) << "it has more than it says";
	EXPECT_FALSE(shows(WithBlock(packed, WHOLE + 1))) << "it has less than it says";
	std::vector<u8> past(201); // more bytes as they are than the block has
	past.push_back(1);
	EXPECT_FALSE(shows(WithBlock(past, WHOLE)));
	int commands = 0;
	for (size_t at = 0; at < packed.size(); at++)
	{
		// The bytes as they are say nothing about what comes next.
		if ((std::ranges::upper_bound(all.plain, at) - all.plain.begin()) % 2)
			continue;
		commands++;
		for (const u8 change : {0xff, 0x01, 0x20, 0x40})
		{
			std::vector<u8> bad = packed;
			bad[at] ^= change;
			shows(WithBlock(bad, WHOLE));
		}
	}
	EXPECT_GT(commands, 80);
	for (const size_t at : {0, 24, 40, 44})
	{
		for (const u32 value : {1u, 0x7fffffffu, 0xffffffffu, WHOLE - 1, BLOCK * 512 + 1})
		{
			std::vector<Part> parts = WithBlock(packed, WHOLE);
			PutWord(parts[0].data, at, value);
			EXPECT_FALSE(shows(parts)) << at << " " << value;
		}
	}
}

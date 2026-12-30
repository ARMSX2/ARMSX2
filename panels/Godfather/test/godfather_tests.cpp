// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "panels/Godfather/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include "GamePanels/Panel.h"

#include <algorithm>
#include <bit>
#include <string>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::Godfather;
	constexpr u32 DISPLAY = 0x1a00000, ROOT = 0x1500000, GAUGES = 0x1501000, CORNER = 0x1502000, OWN = 0x1503000, WEAPONS = 0x1504000;
	constexpr u32 WEAPON_TEXT = 0x1505000, WEAPON_ICON = 0x1506000, SMALL_MAP = 0x1508000, HEALTH = 0x150a000, HEALING = 0x150b000;
	constexpr u32 LEVEL_1 = 0x150c000, LEVEL_2 = 0x150d000, CHASE = 0x150e000, VENUE = 0x150f000, STOREY = 0x1510000, BARS = 0x1511000, MONEY = 0x1512000, STRIPES = 0x1513000;
	constexpr u32 STREET = 0x1514000, CROSSING = 0x1515000;
	constexpr u32 PLAYERS = 0x600000, HERO = 0x700000, WAY = 0x710000, WALLET = 0x610000, STATISTICS = 0x620000, FAMILIES = 0x630000;
	constexpr u32 HOODS = 0x640000, MISSIONS = 0x650000, TEXTS = 0x660000, KINDS = 0x670000, REVOLVER = 0x720000, BOMB = 0x730000;
	constexpr u32 CAMERAS = 0x680000, CAMERA = 0x690000;

	/// A part of the display, in another one.
	void PutPart(GuestMemory& mem, u32 part, const char* name, bool there, u32 next = 0, u32 first = 0)
	{
		mem.Put<u32>(part + 4, part + 0x6d); // the name begins anywhere
		std::memcpy(&mem.Bytes()[part + 0x6d], name, std::strlen(name) + 1);
		mem.Put<u32>(part + 0x14, first);
		mem.Put<u32>(part + 0x18, next);
		mem.Put<u32>(part + 0x1c, there ? 0x2d : 0x2c);
	}

	/// A text as the game keeps it: where it is, its length and the room for it.
	void PutText(GuestMemory& mem, u32 at, u32 number, const std::string& text)
	{
		const u32 place = TEXTS + number * 0x100;
		mem.Put(at, place);
		mem.Put(at + 4, static_cast<u16>(text.size()));
		mem.Put(at + 6, static_cast<u16>(text.size() + 1));
		std::memcpy(&mem.Bytes()[place], text.c_str(), text.size() + 1);
	}

	void PutMark(GuestMemory& mem, u32 number, float x, float z, u32 kind)
	{
		const u32 at = SMALL_MAP + 0x2c + number * 0x2c;
		mem.Put(at + 0x18, x);
		mem.Put(at + 0x20, z);
		mem.Put(at + 0x24, KINDS + kind * 0x40);
		mem.Put<u8>(at + 0x28, 1);
	}

	void PutKind(GuestMemory& mem, u32 kind, std::array<float, 4> cut, u32 flags, u32 color)
	{
		for (u32 i = 0; i < 4; i++)
			mem.Put(KINDS + kind * 0x40 + 0xc + i * 4, cut[i] / 256);
		mem.Put(KINDS + kind * 0x40 + 0x28, flags);
		mem.Put(KINDS + kind * 0x40 + 0x2c, color);
	}

	/// On a street of Little Italy with a revolver in his hands, and something to do.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put<u32>(0x5c0640, 16);
		mem.Put(0x5994d0, DISPLAY);
		mem.Put(DISPLAY + 0x3d8, ROOT);
		mem.Put(DISPLAY + 0x3dc, GAUGES);
		mem.Put(DISPLAY + 0x3e0, SMALL_MAP);
		mem.Put(DISPLAY + 0x3e8, HEALTH);
		mem.Put(DISPLAY + 0x3ec, HEALING);
		PutPart(mem, ROOT, "gfhud_root", true);
		PutPart(mem, GAUGES, "normal_HUD", true, 0, WEAPONS);
		PutPart(mem, WEAPONS, "hudcontrol_weapons", true, CORNER, WEAPON_TEXT);
		PutPart(mem, WEAPON_TEXT, "weaponDisplay", true, WEAPON_ICON);
		PutPart(mem, WEAPON_ICON, "weaponDisplayIcon", true);
		PutPart(mem, CORNER, "hudcontrol_minimap", true, OWN, LEVEL_1);
		PutPart(mem, LEVEL_1, "CrimewatchLevel1", true, LEVEL_2);
		PutPart(mem, LEVEL_2, "CrimewatchLevel2", true, CHASE);
		PutPart(mem, CHASE, "pursuit_meter", false, VENUE);
		PutPart(mem, VENUE, "Venue_Name", false, STOREY);
		PutPart(mem, STOREY, "Current_Floor", false, STREET);
		PutPart(mem, STREET, "On_Street", true, CROSSING);
		PutPart(mem, CROSSING, "Cross_Street", false);
		PutPart(mem, OWN, "hudcontrol_playerhealth", true, 0, BARS);
		PutPart(mem, BARS, "healthContainer", true, MONEY);
		PutPart(mem, MONEY, "money_text", true, STRIPES);
		PutPart(mem, STRIPES, "rankPlayer", true);
		mem.Put<s32>(HEALTH + 0x60, 1200);
		mem.Put<s32>(HEALTH + 0x5c, 1500);
		mem.Put<s32>(HEALING + 0x60, 1350);
		mem.Put<s32>(CHASE + 0x5c, 80);
		mem.Put<s32>(CHASE + 0x60, 20);

		mem.Put(0x59a260, PLAYERS);
		mem.Put(PLAYERS + 4, PLAYERS + 0x100);
		mem.Put(PLAYERS + 0x100, HERO + 0x1340);
		mem.Put<s32>(HERO + 0x1094, 2);
		mem.Put(HERO + 0x6c, WAY);
		mem.Put(WAY + 0x30, 1.0f); // to the east
		mem.Put(0x5994cc, CAMERAS);
		mem.Put(CAMERAS + 0xc, CAMERAS + 0x100);
		mem.Put(CAMERAS + 0x104, CAMERA);
		mem.Put(CAMERA + 0x38, -1.0f); // to the north
		mem.Put(SMALL_MAP + 0x16e4, 100.0f);
		mem.Put(SMALL_MAP + 0x16ec, -200.0f);

		mem.Put(0x59a264, WALLET);
		mem.Put<s32>(WALLET + 0x1c, 12345);

		mem.Put(0x59978c, STATISTICS);
		constexpr u32 table = STATISTICS + 0x100, lines = STATISTICS + 0x200, rows = STATISTICS + 0x300, line = STATISTICS + 0x400;
		mem.Put(STATISTICS + 0x28, table);
		mem.Put<u32>(table + 4, 2);
		mem.Put<u32>(table + 8, 3);
		mem.Put(table + 0x1c, lines);
		mem.Put(table + 0x20, rows);
		mem.Put(lines, std::array<u32, 3>{7, 1, line});
		mem.Put(lines + 12, std::array<u32, 3>{0x7394b51c, 3, line});
		mem.Put(line, std::array<float, 6>{0, 0, 4, 400, 10, 1600});
		mem.Put(rows, 0x2ee9cb06u);
		mem.Put(rows + 8, 450.0f);
		mem.Put(rows + 0x14, 0x41b35effu);
		mem.Put(rows + 0x28, 0xc96ba6ebu);
		mem.Put(rows + 0x28 + 8, 5.0f);

		mem.Put(0x59b71c, FAMILIES);
		mem.Put(FAMILIES + 0x10, std::array<float, 4>{99, 299, 499, 749});
		const float vendetta[] = {0, 49.5f, 199, 5000, 99};
		for (u32 i = 0; i < 5; i++)
			mem.Put(FAMILIES + 0x60 + i * 0x18, vendetta[i]);
		mem.Put(FAMILIES + 0x60 + 3 * 0x18 + 0xc, 20.0f);

		mem.Put(0x59a25c, HOODS);

		mem.Put<u8>(DISPLAY + 0x95, 26);
		mem.Put<s32>(DISPLAY + 0xa0, 5);
		mem.Put<s32>(DISPLAY + 0xa8, 80);
		constexpr u32 carried = HERO + 0x1558;
		mem.Put(carried + 0x10, REVOLVER + 0x38);
		mem.Put<u8>(REVOLVER + 0xd8, 1);
		mem.Put<u8>(REVOLVER + 0xdd, 26);
		mem.Put<u32>(REVOLVER + 0x1d0, REVOLVER + 0x400);
		mem.Put<u32>(REVOLVER + 0x1e8, 5);
		mem.Put<u32>(REVOLVER + 0x1f4, 2);
		mem.Put<u32>(REVOLVER + 0x408, 80);
		mem.Put(carried + 0x10 + 8 * 0x14, BOMB + 0x38);
		mem.Put<u32>(carried + 0x18 + 8 * 0x14, 3);
		mem.Put<u8>(BOMB + 0xd8, 5);
		mem.Put<u8>(BOMB + 0xdd, 44);
		PutText(mem, REVOLVER + 0xe0, 0, "Revolver");
		PutText(mem, BOMB + 0xe0, 1, "Bomb");
		PutText(mem, DISPLAY + 0x88, 2, "Revolver (Lvl. 3)");
		PutText(mem, DISPLAY + 0x1b4, 3, "A House");
		PutText(mem, DISPLAY + 0x1bc, 4, "Floor: 2");

		mem.Put(0x59a258, MISSIONS);
		PutText(mem, DISPLAY + 0x10c, 5, "Monday, 10:45 p.m. ");
		PutText(mem, DISPLAY + 0x1a4, 8, "Grand St. ");
		PutText(mem, DISPLAY + 0x1ac, 9, "Mott St.");
		mem.Put<u32>(MISSIONS + 0xca0, 1);
		mem.Put<u16>(MISSIONS + 0xc92, 2);
		PutText(mem, MISSIONS + 0x668, 6, "[c=RED]Follow[c=RESET] him [2].");
		mem.Put<u16>(MISSIONS + 0x668 + 0x14, 8);
		PutText(mem, MISSIONS + 0x668 + 0x40, 7, "Win\nthe fight.");

		PutKind(mem, 0, {69, 184, 20, 20}, 0x3e4, 0xffffffff);
		PutKind(mem, 1, {35, 170, 14, 14}, 0x1e4, 0xff236e25);
		PutKind(mem, 2, {25, 170, 14, 14}, 0x1e6, 0xff0000ff);
		PutMark(mem, 0, 0, -5e9f, 0); // the sign for the north
		PutMark(mem, 1, 0, 0, 0);
		PutMark(mem, 4, 1000, -500, 1);
		PutMark(mem, 5, 100, 100, 2);
		PutMark(mem, 127, 100, -200, 0); // himself
		return mem;
	}

	std::vector<s32> PointsOf(const Frame& f, u32 from, u32 count) { return {&f[Points + from], &f[Points + from] + count}; }
	using Values = std::vector<s32>;
} // namespace

TEST(Godfather, TurnsItsMapWithTheCamera)
{
	GuestMemory mem = Playing();
	EXPECT_EQ(mem.Read(GAME)[Turned], 0);
	for (const s32 degrees : {30, 90, -45, -120, 179})
	{
		const float angle = degrees * 3.14159265f / 180;
		mem.Put(CAMERA + 0x30, .8f * std::sin(angle)); // it looks down too
		mem.Put(CAMERA + 0x38, -.8f * std::cos(angle));
		EXPECT_EQ(mem.Read(GAME)[Turned], -degrees * 10);
		EXPECT_EQ(mem.Read(GAME)[Facing], 90);
	}
	for (const u32 pointer : {0x5994ccu, CAMERAS + 0xc, CAMERAS + 0x104})
	{
		mem = Playing();
		mem.Put<u32>(pointer, 0);
		mem.Put(0x30, 1.0f); // where a camera at 0 would have its direction
		EXPECT_EQ(mem.Read(GAME)[Turned], KEEPS_TURN) << std::hex << pointer;
		EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	}
}

TEST(Godfather, ReadsWhatHeHas)
{
	const Frame f = Playing().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Shown], FAMILY_GAUGES | FAMILY_MAP);
	EXPECT_EQ(f[Health], 1200);
	EXPECT_EQ(f[Capacity], 1500);
	EXPECT_EQ(f[Healing], 1350);
	EXPECT_EQ(f[Money], 12345);
	EXPECT_EQ(f[Rank], 2);
	EXPECT_EQ(f[Level], 5);
	EXPECT_EQ(f[Progress], 250) << "from 400 points to 600";
	EXPECT_EQ(f[East], static_cast<s32>((100 * .3392f + 1241.48096f) * 16));
	EXPECT_EQ(f[North], static_cast<s32>((-200 * .3392f + 995.125f) * 16));
	EXPECT_EQ(f[Facing], 90);
	EXPECT_EQ(f[Room], 0);
	EXPECT_EQ(f[Heat], 2);
	EXPECT_EQ(f[Chase], -1);
	EXPECT_EQ(f[Indoors], 0);
	EXPECT_EQ(f[Held], 26);
	EXPECT_EQ(f[Clip], 5);
	EXPECT_EQ(f[Reserve], 80);
	EXPECT_EQ(f[Selected], 0);
	EXPECT_EQ(PointsOf(f, 0, 5), (Values{0, 0, 1, 4 | 1 << 8, 1}));
	EXPECT_EQ(PointsOf(f, 5, 11), (Values{26 | 85 << 8 | 3 << 24, 0, 0, 0, 0, 0, 0, 0, 44 | 3 << 8 | 2 << 24, 0, 0}));
	EXPECT_EQ(f[Nearby], 1);
	EXPECT_EQ(PointsOf(f, 16, 6), (Values{static_cast<s32>((100 * .3392f + 1241.48096f) * 16) << 16 | static_cast<s32>((100 * .3392f + 995.125f) * 16),
											 25 << 24 | 170 << 16 | 14 << 8 | 14, static_cast<s32>(0xffff0000), 0, 0, 0}));
}

TEST(Godfather, FollowsWhatTheDisplayShows)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(CHASE + 0x1c, 0x2d);
	mem.Put<u32>(VENUE + 0x1c, 0x2d);
	mem.Put<u32>(LEVEL_1 + 0x1c, 0);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Chase], 250);
	EXPECT_EQ(f[Indoors], 1);
	EXPECT_EQ(f[Heat], 1);
	mem.Put<u32>(CHASE + 0x60, 0xffffffff);
	EXPECT_EQ(mem.Read(GAME)[Chase], 1000);
	mem.Put<s32>(HERO + 0x1094, 5);
	EXPECT_EQ(mem.Read(GAME)[Rank], 5);
	mem.Put(STATISTICS + 0x300 + 0x14 + 8, 1.0f);
	EXPECT_EQ(mem.Read(GAME)[Rank], 6) << "all of the city is his";
	mem.Put<s32>(HERO + 0x1094, 99);
	EXPECT_EQ(mem.Read(GAME)[Rank], 6);
	for (const auto& [value, level] : {std::pair{98.9f, 0}, {299.0f, 2}, {498.0f, 2}, {500.0f, 3}, {749.0f, 4}, {NAN, 0}})
	{
		mem.Put(FAMILIES + 0x60, value);
		EXPECT_EQ(mem.Read(GAME)[Points], level) << value;
	}
	mem.Put<u32>(OWN + 0x1c, 0x2c);
	EXPECT_EQ(mem.Read(GAME)[Shown], FAMILY_MAP) << "a mission's script has taken it away";
	mem.Put<u32>(CORNER + 0x1c, 0x2c);
	EXPECT_EQ(mem.Read(GAME)[Shown], 0);

	// Its texts and the marks that stay go into pictures, which are made again when this number changes.
	const s32 words = f[Words];
	EXPECT_GT(words, 0);
	EXPECT_EQ(mem.Read(GAME)[Words], words);
	mem.Put<u16>(MISSIONS + 0x668 + 0x40 + 0x14, 8);
	const s32 done = mem.Read(GAME)[Words];
	EXPECT_NE(done, words);
	mem.Put(SMALL_MAP + 0x2c + 4 * 0x2c + 0x24, KINDS);
	EXPECT_NE(mem.Read(GAME)[Words], done);
	for (u32 i = 0; i < 8; i++)
	{
		mem.Put<u8>(TEXTS + 5 * 0x100, static_cast<u8>('a' + i));
		EXPECT_EQ(mem.Read(GAME)[Words] & 0x80000001, 1u) << "never 0 and never below it";
	}
}

TEST(Godfather, HasNoLevelAfterTheLast)
{
	GuestMemory mem = Playing();
	mem.Put(STATISTICS + 0x300 + 0x28 + 8, 12.0f);
	mem.Put(STATISTICS + 0x400 + 24, std::array<float, 2>{20, 99999}); // of something else
	EXPECT_EQ(mem.Read(GAME)[Progress], 1000);
}

TEST(Godfather, TakesTheMarksThatAreOnTheMap)
{
	GuestMemory mem = Playing();
	const s32 words = mem.Read(GAME)[Words];
	PutMark(mem, 20, 100, 100, 2);
	mem.Put<u8>(SMALL_MAP + 0x2c + 20 * 0x2c + 0x28, 2);
	PutMark(mem, 21, 100, 2000, 2); // below the map
	PutMark(mem, 22, -4000, 100, 2); // to the left of it
	PutMark(mem, 23, 4000, 100, 2);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 1);
	EXPECT_EQ(mem.Read(GAME)[Words], words);
	// Its place on the sheet is rounded, and nothing when it is not on the sheet.
	PutKind(mem, 2, {24.7f, -3, 300, 14.2f}, 0x1e6, 0xff0000ff);
	EXPECT_EQ(mem.Read(GAME)[Points + 17], 25 << 24 | 14);
}

TEST(Godfather, KeepsWildValuesWithinTheirBounds)
{
	const GuestMemory good = Playing();
	const auto with = [&](u32 at, auto value, u32 field) {
		GuestMemory mem = good;
		mem.Put(at, value);
		return mem.Read(GAME)[field];
	};
	EXPECT_EQ(with(HEALING + 0x60, s32{-5}, Healing), 1200);
	EXPECT_EQ(with(HEALING + 0x60, s32{9999}, Healing), 1500);
	EXPECT_EQ(with(STATISTICS + 0x300 + 0x28 + 8, 5e9f, Level), 0);
	EXPECT_EQ(with(STATISTICS + 0x300 + 0x28 + 8, -4.0f, Level), 0);
	EXPECT_EQ(with(WAY + 0x30, std::numeric_limits<float>::infinity(), Facing), 0);
	EXPECT_EQ(with(WAY + 0x38, std::numeric_limits<float>::quiet_NaN(), Facing), 0);
	EXPECT_EQ(with(WAY + 0x38, -1.0f, Facing), 45) << "to the northeast";
	EXPECT_EQ(with(CAMERA + 0x38, std::numeric_limits<float>::infinity(), Turned), KEEPS_TURN);
	EXPECT_EQ(with(CAMERA + 0x30, std::numeric_limits<float>::quiet_NaN(), Turned), KEEPS_TURN);
	EXPECT_EQ(with(HOODS + 0x3d0, s32{10}, Room), 10);
	EXPECT_EQ(with(HOODS + 0x3d0, s32{11}, Room), -1);
	EXPECT_EQ(with(HOODS + 0x3d0, s32{-7}, Room), -1);
	EXPECT_EQ(with(DISPLAY + 0xa0, s32{-1}, Clip), 0);
	EXPECT_EQ(with(DISPLAY + 0xa0, s32{5000}, Clip), 99);
	EXPECT_EQ(with(DISPLAY + 0xa8, s32{-1}, Reserve), 0);
	EXPECT_EQ(with(DISPLAY + 0xa8, s32{5000}, Reserve), 999);
	// A gun without a place for its rounds, and what is no gun, have the number that he carries.
	EXPECT_EQ(with(REVOLVER + 0x1d0, u32{0}, Points + 5), 26 | 3 << 24);
	EXPECT_EQ(with(REVOLVER + 0x1f4, u32{8}, Points + 5), 26 | 3 << 24);
	EXPECT_EQ(with(REVOLVER + 0xd8, u8{4}, Points + 5), 26 | 2 << 24);
	EXPECT_EQ(with(HERO + 0x1558 + 0x18 + 8 * 0x14, u32{0x12345}, Points + 13), 44 | 0xffff << 8 | 2 << 24);

	GuestMemory mem = good;
	mem.Put<u32>(CHASE + 0x1c, 0x2d);
	mem.Put<s32>(CHASE + 0x5c, 0);
	EXPECT_EQ(mem.Read(GAME)[Chase], -1) << "a bar without a length";
	mem = good;
	mem.Put<s32>(HEALTH + 0x5c, 0);
	mem.Put<s32>(HEALTH + 0x60, 0);
	EXPECT_EQ(mem.Read(GAME)[Valid], 0) << "no health and none to have";
	mem = good;
	mem.Put<u8>(DISPLAY + 0x95, 0);
	mem.Put<u8>(REVOLVER + 0xdd, 0);
	EXPECT_EQ(mem.Read(GAME)[Selected], -1) << "a weapon without a number";
}

TEST(Godfather, HasNothingOutsideThePlay)
{
	const GuestMemory good = Playing();
	ExpectRejected<u32>(good, GAME, 0x5c0640, 10, "the title");
	ExpectRejected<u32>(good, GAME, DISPLAY + 0x74, 8, "a film");
	ExpectRejected<u32>(good, GAME, DISPLAY + 0x78, 2, "the game's menu");
	ExpectRejected<u32>(good, GAME, ROOT + 0x1c, 0x2c, "without a display");
	for (const u32 pointer : {0x5994d0u, 0x59a260u, 0x59a264u, 0x59b71cu, 0x59a25cu, DISPLAY + 0x3d8, DISPLAY + 0x3dc, DISPLAY + 0x3e0, DISPLAY + 0x3e8,
			 DISPLAY + 0x3ec, HERO + 0x6c, PLAYERS + 4, PLAYERS + 0x100})
	{
		for (const u32 wild : {0u, 3u, 0x1fffffcu, 0xfffffff0u})
			ExpectRejected<u32>(good, GAME, pointer, wild, "a pointer to nowhere");
	}
	ExpectRejected<s32>(good, GAME, HEALTH + 0x5c, 0, "no health to have");
	ExpectRejected<s32>(good, GAME, HEALTH + 0x60, 1501, "more than all of it");
	ExpectRejected<s32>(good, GAME, HEALTH + 0x60, -1, "less than none");
	ExpectRejected(good, GAME, SMALL_MAP + 0x16e4, std::numeric_limits<float>::quiet_NaN(), "a place that is none");
	ExpectRejected(good, GAME, SMALL_MAP + 0x16ec, 1e9f, "or far away");
	ExpectRejected<u32>(good, GAME, CORNER + 4, 0, "without the small map's part");
}

TEST(Godfather, EndsItsLists)
{
	// Parts in a ring, more goals and rows than there can be, and marks without a kind.
	GuestMemory ring = Playing();
	PutPart(ring, OWN, "another_part", true, WEAPONS);
	EXPECT_EQ(ring.Read(GAME)[Shown], FAMILY_MAP);
	GuestMemory rows = Playing();
	rows.Put<u32>(STATISTICS + 0x104, 0xffffffff);
	rows.Put<u32>(STATISTICS + 0x200 + 12, 8);
	EXPECT_EQ(rows.Read(GAME)[Progress], 1000) << "no line for the levels";
	GuestMemory points = Playing();
	points.Put(STATISTICS + 0x300 + 0x28 + 8, 500.0f);
	points.Put<u32>(STATISTICS + 0x200 + 16, 0xffffffff);
	EXPECT_EQ(points.Read(GAME)[Progress], 1000);

	GuestMemory mem = Playing();
	mem.Put(OWN + 0x18, WEAPONS);
	mem.Put<u16>(MISSIONS + 0xc92, 0xffff);
	mem.Put<u32>(STATISTICS + 0x104, 0xffffffff);
	mem.Put<u32>(STATISTICS + 0x108, 0xffffffff);
	for (u32 i = 0; i < 127; i++)
		PutMark(mem, i, 100, 100, 2);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Nearby], 15);
	for (u32 i = 0; i < 127; i++)
		mem.Put<u32>(SMALL_MAP + 0x2c + i * 0x2c + 0x24, i % 2 ? 0xffffffff : 0);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Nearby], 0);
	mem.Put<u32>(0x59978c, 0);
	mem.Put<u32>(0x59a258, 0);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Level], 0);
	// What he has in his hands is not among what he carries.
	mem.Put<u8>(DISPLAY + 0x95, 255);
	EXPECT_EQ(mem.Read(GAME)[Selected], -1);
	mem.Put<s32>(HOODS + 0x3d0, 11);
	EXPECT_EQ(mem.Read(GAME)[Room], -1);
}

// ---- What comes from memory ----

namespace
{
	Collector FromMemory(const GuestMemory& mem)
	{
		Collector out;
		std::vector<Snapshot> shots = TexturesInMemory(GAME, AllParts(GAME));
		CaptureMain(shots, mem.Bytes());
		PublishTextures(shots, out.Sink());
		return out;
	}

	/// The numbers in a picture that stands for some.
	std::vector<u32> NumbersOf(const Picture& picture)
	{
		std::vector<u32> numbers;
		for (size_t i = 0; i + 1 < picture.pixels.size(); i += 2)
			numbers.push_back(picture.pixels[i] << 16 | (picture.pixels[i + 1] & 0xffff));
		return numbers;
	}
} // namespace

TEST(Godfather, HasTheTextsAndThePlaces)
{
	const Collector out = FromMemory(Playing());
	ASSERT_EQ(out.pictures.size(), 2u);
	EXPECT_EQ(out.pictures[0].name, "texts");
	const std::vector<u32> texts = NumbersOf(out.pictures[0]);
	std::vector<std::string> lines;
	for (size_t i = 0; i < texts.size(); i += 30)
		lines.emplace_back(reinterpret_cast<const char*>(&texts[i]));
	ASSERT_EQ(lines.size(), 17u);
	EXPECT_EQ(lines[0], "Grand St. ") << "not the last house, which is not on the screen any more";
	EXPECT_EQ(lines[1], "");
	EXPECT_EQ(lines[2], "Revolver (Lvl. 3)");
	EXPECT_EQ(lines[3], "Monday, 10:45 p.m. ");
	EXPECT_EQ(lines[4], "Revolver");
	EXPECT_EQ(lines[5], "");
	EXPECT_EQ(lines[12], "Bomb");
	EXPECT_EQ(lines[15], "+Follow him [2].");
	EXPECT_EQ(lines[16], "-Win the fight.");

	EXPECT_EQ(out.pictures[1].name, "places");
	const std::vector<u32> places = NumbersOf(out.pictures[1]);
	ASSERT_EQ(places.size(), 12u);
	EXPECT_FLOAT_EQ(std::bit_cast<float>(places[4]), 1241.48096f);
	EXPECT_FLOAT_EQ(std::bit_cast<float>(places[5]), 995.125f);
	EXPECT_EQ(places[6], 69u << 24 | 184 << 16 | 20 << 8 | 20);
	EXPECT_EQ(places[7], 0xffffffff);
	EXPECT_EQ(places[11], 0xff256e23);

	const auto text = [](const GuestMemory& mem, size_t line) { return std::string(reinterpret_cast<const char*>(&NumbersOf(FromMemory(mem).pictures.at(0)).at(line * 30))); };
	GuestMemory inside = Playing();
	inside.Put<u32>(CROSSING + 0x1c, 1);
	EXPECT_EQ(text(inside, 1), "Mott St.");
	inside.Put<u32>(VENUE + 0x1c, 1);
	inside.Put<u32>(STOREY + 0x1c, 1);
	EXPECT_EQ(text(inside, 0), "A House");
	EXPECT_EQ(text(inside, 1), "Floor: 2");

	GuestMemory none = Playing();
	none.Put<u32>(0x5994d0, 0);
	EXPECT_TRUE(FromMemory(none).pictures.empty());
	none = Playing();
	none.Put<u32>(0x59a260, 0);
	const Collector left = FromMemory(none);
	ASSERT_EQ(left.pictures.size(), 1u);
	EXPECT_EQ(left.pictures[0].name, "places") << "nobody whose things have names";
	GuestMemory long_one = inside;
	// Only a word for a colour is left out, a text can end early, and there are at most eight goals.
	for (const auto& [from, to] : {std::pair{"[a] [c] [cab", "[a] [c] [cab"}, {"a[c=RED]b", "ab"}, {"a[c=RED", "a"}, {"Mc=5] x", "Mc=5] x"}})
	{
		PutText(long_one, DISPLAY + 0x10c, 5, from);
		EXPECT_EQ(text(long_one, 3), to);
	}
	PutText(long_one, DISPLAY + 0x10c, 5, "early");
	long_one.Put<u8>(TEXTS + 5 * 0x100 + 2, 0);
	EXPECT_EQ(text(long_one, 3), "ea");
	long_one.Put<u16>(MISSIONS + 0xc92, 9);
	EXPECT_EQ(NumbersOf(FromMemory(long_one).pictures.at(0)).size(), (4 + 11 + 8) * 30u);
	PutText(long_one, DISPLAY + 0x10c, 5, std::string(200, 'a'));
	EXPECT_EQ(text(long_one, 3), std::string(119, 'a'));
	long_one.Put<u32>(DISPLAY + 0x10c, 0x1000);
	long_one.Put<u32>(0x1000, 0x61616161);
	EXPECT_EQ(text(long_one, 3), "") << "a pointer to nowhere";
	long_one.Put<u16>(DISPLAY + 0x1b4 + 4, 0xffff);
	long_one.Put<u32>(DISPLAY + 0x1bc, 0x1fffffc);
	EXPECT_EQ(FromMemory(long_one).pictures.size(), 2u);
}

// ---- Its own display ----

TEST(Godfather, IdentifiesBothUSDiscsAndTheEuropeanDisc)
{
	EXPECT_EQ(Identify("SLUS-21385", 0xD850707E), GAME);
	EXPECT_EQ(Identify("SLUS-21406", 0xD850707E), GAME);
	EXPECT_EQ(Identify("SLES-53967", 0x9C5C1478), Game::GodfatherEurope);
	EXPECT_EQ(Identify("SLUS-21406", 0x9C5C1478), Game::None);
	EXPECT_EQ(Identify("SLES-53967", 0xD850707E), Game::None);
}

namespace
{
	struct Edition
	{
		Game game;
		u32 draw;
	};
	class GodfatherDisplayTest : public testing::TestWithParam<Edition>
	{
	};
	INSTANTIATE_TEST_SUITE_P(Discs, GodfatherDisplayTest,
		testing::Values(Edition{GAME, 0x3ad7f8}, Edition{Game::GodfatherEurope, 0x3ad838}));
} // namespace

TEST_P(GodfatherDisplayTest, MarksThePartsOfItsDisplay)
{
	const auto [game, draw] = GetParam();
	GuestMemory mem = Playing();
	const std::array<u32, 2> test{0x9202001c, 0x000211fa};
	mem.Put(draw, test);
	ExpectTheReaderDoesNotNotice(game, mem.Bytes());
	const Game other = game == GAME ? Game::GodfatherEurope : GAME;
	OwnDisplay wrong;
	EXPECT_FALSE(wrong.Update(other, mem.Bytes(), ~0u, false));

	const auto word = [&](u32 at) {
		u32 value;
		std::memcpy(&value, &mem.Bytes()[at], sizeof(value));
		return value;
	};
	OwnDisplay display;
	constexpr u32 all = Bit(Item::Health) | Bit(Item::Money) | Bit(Item::Weapon) | Bit(Item::Ammunition);
	ASSERT_TRUE(display.Update(game, mem.Bytes(), all, false));
	EXPECT_EQ(word(draw), 0x9602001cu);
	EXPECT_EQ(word(draw + 4), 0x30428080u);
	for (const u32 part : {BARS, MONEY, STRIPES, WEAPON_TEXT, WEAPON_ICON})
		EXPECT_EQ(word(part + 0x1c), 0x802du) << std::hex << part;
	for (const u32 part : {OWN, WEAPONS, GAUGES, ROOT})
		EXPECT_EQ(word(part + 0x1c), 0x2du) << "it has other parts as well";
	EXPECT_EQ(word(CORNER + 0x1c), 0x2du) << "in a building the small map stays";

	// Its script hides one meanwhile. That stays when they come back.
	mem.Put<u32>(BARS + 0x1c, 0x802c);
	EXPECT_TRUE(display.Update(game, mem.Bytes(), 0, false));
	EXPECT_EQ(word(BARS + 0x1c), 0x2cu);
	EXPECT_EQ(word(WEAPON_TEXT + 0x1c), 0x2du);
	EXPECT_EQ(word(draw + 4), 0x000211fau);

	// Money and health are in the same part.
	EXPECT_FALSE(display.Update(game, mem.Bytes(), Bit(Item::Health), false));
	EXPECT_FALSE(display.Update(game, mem.Bytes(), all, true)) << "hardcore";
	mem.Put<u32>(draw + 4, 0);
	EXPECT_FALSE(display.Update(game, mem.Bytes(), ~0u, false)) << "another program";

	// A state that was saved with them off.
	GuestMemory saved = Playing();
	saved.Put(draw, test);
	const std::vector<u8> before = saved.Bytes();
	OwnDisplay first;
	ASSERT_TRUE(first.Update(game, saved.Bytes(), ~0u, false));
	OwnDisplay loaded = AfterLoading();
	EXPECT_TRUE(loaded.Update(game, saved.Bytes(), 0, false));
	EXPECT_EQ(saved.Bytes(), before);
}

// ---- Pictures ----

namespace
{
	using Data = std::vector<u8>;

	void PutWord(Data& data, size_t at, u32 value)
	{
		std::memcpy(&data[at], &value, sizeof(value));
	}

	/// Packs with plain bytes, and with copies of the byte before for longer runs of the same one.
	Data Packed(const Data& data)
	{
		Data out{0x10, 0xfb, static_cast<u8>(data.size() >> 16), static_cast<u8>(data.size() >> 8), static_cast<u8>(data.size())};
		size_t from = 0, at = 0;
		const auto plain = [&](size_t until) {
			while (until - from >= 4)
			{
				const size_t count = std::min<size_t>((until - from) / 4 * 4, 112);
				out.push_back(static_cast<u8>(0xe0 | (count / 4 - 1)));
				out.insert(out.end(), data.begin() + from, data.begin() + from + count);
				from += count;
			}
		};
		while (at < data.size())
		{
			size_t run = 1;
			while (at + run < data.size() && data[at + run] == data[at] && run < 1029)
				run++;
			if (run < 6)
			{
				at += run;
				continue;
			}
			plain(at + 1);
			const size_t rest = at + 1 - from, count = run - 1; // up to 3 bytes go with the copy
			// There are three forms for a copy, by its length.
			if (count <= 10)
				out.insert(out.end(), {static_cast<u8>((count - 3) << 2 | rest), 0});
			else if (count <= 67)
				out.insert(out.end(), {static_cast<u8>(0x80 | (count - 4)), static_cast<u8>(rest << 6), 0});
			else
				out.insert(out.end(), {static_cast<u8>(0xc0 | ((count - 5) >> 8 & 3) << 2 | rest), 0, 0, static_cast<u8>(count - 5)});
			out.insert(out.end(), data.begin() + from, data.begin() + from + rest);
			at += run;
			from = at;
		}
		plain(at);
		out.push_back(static_cast<u8>(0xfc | (at - from)));
		out.insert(out.end(), data.begin() + from, data.end());
		return out;
	}

	struct Made
	{
		std::string name;
		int width, height, depth;
		u32 colour;
		bool sent = true;
	};

	/// How large a texture is: all of it for the GS, or its palette and its pixels.
	size_t SizeOf(const Made& one)
	{
		if (!one.sent)
			return (4u << one.depth) + one.width * one.height * one.depth / 8;
		const int high = one.depth == 8 ? 64 : 128;
		return 0x90 + (one.width + 127) / 128 * ((one.height + high - 1) / high) * 8192 + 0x50 + (one.depth == 8 ? 1024 : 256);
	}

	/// A part with textures. In each the pixel at 0, 0 has the first colour, and all others have the second, which says which it is.
	Data PartOf(const std::vector<Made>& textures)
	{
		const size_t head = 0xa0 + textures.size() * 0x100;
		Data data(head);
		for (size_t i = 0; i < textures.size(); i++)
		{
			const Made& one = textures[i];
			const size_t entry = 0xa0 + i * 0x100, start = data.size();
			std::memcpy(&data[entry + 0x20], one.name.c_str(), one.name.size() + 1);
			PutWord(data, entry + 0x8c, static_cast<u32>(start - 0x80));
			PutWord(data, entry + 0x94, one.width);
			PutWord(data, entry + 0x98, one.height);
			PutWord(data, entry + 0x9c, one.depth);
			data.resize(start + SizeOf(one));
			const u32 blocks = one.depth == 8 ? 4 : 1;
			if (!one.sent)
			{
				PutWord(data, start, 0x80ffffff);
				PutWord(data, start + 4, one.colour);
				const size_t pixels = start + (4u << one.depth);
				std::fill(data.begin() + pixels, data.end(), one.depth == 8 ? 0x01 : 0x11);
				data[pixels] = one.depth == 8 ? 0 : 0x10;
				continue;
			}
			// The graphics memory in the order it is sent in.
			const size_t from = start + 0x90, tail = data.size() - blocks * 256, size = tail - 0x50 - from;
			std::fill(data.begin() + from, data.begin() + from + size, one.depth == 8 ? 0x01 : 0x11);
			std::fill(data.begin() + tail, data.end(), one.depth == 8 ? 0x01 : 0x11);
			PutWord(data, from, 0x80ffffff);
			PutWord(data, from + 4, one.colour);
			for (u32 i = 0; i < size / 4; i++)
			{
				if (Position(i % 64, i / 64, 64, 32) == static_cast<int>(blocks * 64))
					data[from + i * 4] = one.depth == 8 ? 0 : 0x10;
			}
		}
		return data;
	}

	struct File
	{
		u32 sector, size, crc;
	};
	constexpr File MAPS = {1819140, 350208, 0x8428acd3}, SIGNS = {1764845, 39264, 0x0faa7fd6}, LETTERS = {1764865, 16706, 0xa5796c7b};
	constexpr File FRAMES = {1766004, 64140, 0x6e8f1b62}, FONTS = {1766131, 66540, 0x71adc554};
	constexpr u32 PARTS[] = {0x800, 0x9800, 0x12800, 0x21000, 0x2a000, 0x35800, 0x3f800, 0x47000};

	Made Map(int number, int width = 128, int height = 128) { return {std::to_string(number) + "_maps", width, height, 4, 0x80000000u | number}; }

	/// The parts of the map's file, with all its pictures.
	std::vector<Data> MapParts()
	{
		std::vector<std::vector<Made>> parts(8);
		parts[7].push_back(Map(43, 512, 512));
		for (int number = 4; number <= 40; number++)
		{
			const auto among = [&](std::initializer_list<int> some) { return std::ranges::find(some, number) != some.end(); };
			const int height = among({4, 34}) ? 512 : among({18, 27, 29, 33, 35, 38, 39}) ? 256 : 128;
			parts[number % 7].push_back(Map(number, among({12, 22, 23, 25, 37}) ? 256 : height, height));
		}
		std::vector<Data> data;
		for (auto& part : parts)
		{
			part.push_back(Map(101, 16, 16)); // a sign
			data.push_back(PartOf(part));
		}
		return data;
	}

	/// Two fonts. The letter A is a square of four pixels.
	Data Tables()
	{
		Data data(0x9000);
		for (const u32 table : {0x39b0u, 0x54a0u})
		{
			PutWord(data, table, 0x464f4e54);
			PutWord(data, table + 8, 6 | 2 << 16);
			const s16 rows[] = {'0', 1, 1, 2, 0, 3, 16 * 16, 0, 0, 0, 0, 0, 'A', 2, 2, 3, 1, 5, 0, 0, 32, 32, 0, 0};
			std::memcpy(&data[table + 0x434], rows, sizeof(rows));
		}
		return data;
	}

	struct Files
	{
		Data maps, signs, letters, frames, tables;
	};

	Files AllFiles()
	{
		Files files;
		files.maps.resize(MAPS.size);
		const std::vector<Data> parts = MapParts();
		for (u32 i = 0; i < 8; i++)
		{
			const Data packed = Packed(parts[i]);
			EXPECT_LE(packed.size(), 0x9000u);
			std::ranges::copy(packed, files.maps.begin() + PARTS[i]);
		}
		files.signs = Packed(PartOf({{"signs", 256, 256, 8, 0x80000001, false}, {"a", 16, 16, 4, 0, false}, {"b", 16, 16, 4, 0, false}, {"font", 256, 128, 4, 0x80ffffff, false}}));
		files.letters = Packed(PartOf({{"font", 256, 128, 4, 0x80ffffff, false}}));
		files.frames = Packed(PartOf({{"frames", 256, 256, 8, 0x80000003}}));
		files.tables = Packed(Tables());
		return files;
	}

	Disc MenuDisc(const Files& files, const File* changed, bool europe)
	{
		Disc disc;
		const u32 archive = europe ? 1203398 : 1400000, menu = europe ? 1568328 : 1764832, map = europe ? 1622716 : MAPS.sector;
		auto& volume = disc.Add(16, 2048);
		std::memcpy(&volume[1], "CD001", 5);
		PutWord(volume, 158, 20);
		PutWord(volume, 166, 2048);
		auto& root = disc.Add(20, 2048);
		const std::string name = "GODFATH1.VIV;1";
		root[0] = 34 + name.size();
		PutWord(root, 2, archive);
		PutWord(root, 10, 1500000000);
		root[32] = name.size();
		std::memcpy(&root[33], name.data(), name.size());
		auto& directory = disc.Add(archive, 65536);
		PutWord(directory, 0, 0x484749c2);
		PutWord(directory, 8, 2);
		PutWord(directory, 12, 40);
		PutWord(directory, 16, (menu - archive) * 2048);
		PutWord(directory, 20, 2801664);
		PutWord(directory, 24, 0x2c792f84);
		PutWord(directory, 28, (map - archive) * 2048);
		PutWord(directory, 32, europe ? 352256 : MAPS.size);
		PutWord(directory, 36, 0x62b800c6);
		const auto put = [&](const File& file, const Data& data) {
			const bool longer = &file == &MAPS && europe;
			auto& bytes = disc.Add(&file == &MAPS ? map : menu + (file.sector - 1764832), (file.size + 2047) / 2048 * 2048 + (longer ? 2048 : 0));
			std::copy_n(data.begin(), std::min<size_t>(data.size(), file.size), bytes.begin());
			if (longer)
				ForceChecksum(std::span(bytes).subspan(2048, 0x53800), 0xe3a97c3e);
			else
				ForceChecksum(std::span(bytes).first(file.size), file.crc);
			if (changed == &file)
				bytes[longer ? 2055 : 7] ^= 1;
		};
		put(MAPS, files.maps);
		put(SIGNS, files.signs);
		put(LETTERS, files.letters);
		put(FRAMES, files.frames);
		put(FONTS, files.tables);
		return disc;
	}

	Collector FromDisc(const Files& files, size_t limit = SIZE_MAX, const File* changed = nullptr)
	{
		Disc disc = MenuDisc(files, changed, false);
		Collector out;
		out.limit = limit;
		PublishDisc(GAME, disc.Reader(), out.Sink(), 0);
		return out;
	}

	std::string NamesOf(const Collector& out)
	{
		std::string names;
		for (const Picture& p : out.pictures)
			names += p.name + " ";
		return names;
	}
} // namespace

TEST(Godfather, HasThePicturesOfTheDisc)
{
	const Collector out = FromDisc(AllFiles());
	ASSERT_EQ(out.pictures.size(), 5u + 48);
	EXPECT_TRUE(NamesOf(out).starts_with("signs frames letters headline city map map ")) << NamesOf(out);
	const auto colour = [](u32 number) { return 0xff000000 | number << 16; };
	for (const auto& [index, number] : {std::pair{0, 1}, {1, 3}, {4, 43}})
	{
		const Picture& p = out.pictures[index];
		EXPECT_EQ(p.pixels[0], 0xffffffff) << p.name;
		EXPECT_TRUE(std::ranges::all_of(p.pixels.begin() + 1, p.pixels.end(), [&](u32 c) { return c == colour(number); })) << p.name;
	}
	EXPECT_EQ(out.pictures[4].width, 512);
	EXPECT_EQ(out.pictures[4].height, 384) << "its lower quarter is empty";

	const auto at = [&](int x, int y) { return out.pictures[5 + y / 256 * 8 + x / 256].pixels[y % 256 * 256 + x % 256]; };
	EXPECT_EQ(out.pictures[5 + 47].tile, 47);
	EXPECT_EQ(at(0, 0), 0xff47503au) << "the ground";
	EXPECT_EQ(at(512, 0), 0xffffffffu);
	EXPECT_EQ(at(513, 0), colour(40));
	EXPECT_EQ(at(129, 384), colour(31));
	EXPECT_EQ(at(1930, 1030), colour(6));
	EXPECT_EQ(at(1600, 1200), colour(12)) << "a bridge";
	EXPECT_EQ(at(1600, 960), colour(19));
	EXPECT_EQ(at(520, 1000), colour(5)) << "a tunnel";
	EXPECT_EQ(at(1300, 1200), colour(4));
}

TEST(Godfather, FollowsTheEuropeanArchiveDirectory)
{
	const Files files = AllFiles();
	const auto read = [](Disc disc) {
		Collector out;
		PublishDisc(Game::GodfatherEurope, disc.Reader(), out.Sink(), 0);
		return NamesOf(out);
	};
	Disc disc = MenuDisc(files, nullptr, true);
	EXPECT_EQ(read(disc), NamesOf(FromDisc(files)));
	const std::string without_map = "signs frames letters headline ";
	EXPECT_EQ(read(MenuDisc(files, &MAPS, true)), without_map);
	const auto changed = [&](size_t at, u32 value) {
		Disc copy = disc;
		PutWord(copy.At(1203398), at, value);
		return read(std::move(copy));
	};
	EXPECT_EQ(changed(0, 0), "");
	EXPECT_EQ(changed(12, 65537), "");
	EXPECT_EQ(changed(16, (1568328 - 1203398) * 2048 + 1), "");
	EXPECT_EQ(changed(16, 0xfffff800), "");
	EXPECT_EQ(changed(16, 1499998208), "");
	EXPECT_EQ(changed(20, 2801663), "");
	EXPECT_EQ(changed(24, 0), "");
	EXPECT_EQ(changed(32, 352255), without_map);
	EXPECT_EQ(changed(36, 0), without_map);
	disc.At(20)[33] = 'X';
	EXPECT_EQ(read(disc), "");
}

TEST(Godfather, DrawsItsLetters)
{
	const Collector out = FromDisc(AllFiles());
	const Picture& letters = out.pictures.at(2);
	EXPECT_EQ(letters.width, 16 * 56);
	EXPECT_EQ(letters.height, 5 * 96);
	// A is the 11th: 2 by 2 pixels, one from the left and five from the top, and four times as large.
	const auto alpha = [&](int x, int y) { return letters.pixels[y * letters.width + 10 * 56 + x] >> 24; };
	EXPECT_EQ(alpha(8, 24), 255u);
	EXPECT_EQ(alpha(5, 21), 255u);
	EXPECT_EQ(alpha(1, 24), 0u);
	EXPECT_EQ(alpha(13, 24), 0u);
	EXPECT_EQ(alpha(8, 17), 0u);
	EXPECT_EQ(letters.pixels[96 * letters.width + 100] >> 24, 0u) << "one that the font does not have";
	EXPECT_EQ(out.pictures.at(3).width, 16 * 80);
}

TEST(Godfather, HasNothingFromAnotherDisc)
{
	const Files files = AllFiles();
	EXPECT_EQ(NamesOf(FromDisc(files, SIZE_MAX, &SIGNS)), "");
	EXPECT_EQ(NamesOf(FromDisc(files, SIZE_MAX, &FRAMES)), "signs ");
	EXPECT_EQ(NamesOf(FromDisc(files, SIZE_MAX, &LETTERS)), "signs frames ");
	EXPECT_EQ(NamesOf(FromDisc(files, SIZE_MAX, &FONTS)), "signs frames ");
	EXPECT_EQ(NamesOf(FromDisc(files, SIZE_MAX, &MAPS)), "signs frames letters headline ");
	for (size_t i = 1; i < 8; i++)
		EXPECT_EQ(FromDisc(files, i).pictures.size(), i) << "it ends when nobody wants more";
}

TEST(Godfather, StopsAtAPackedPartThatIsNone)
{
	const Files good = AllFiles();
	const auto names = [&](Data signs) {
		Files files = good;
		files.signs = std::move(signs);
		return NamesOf(FromDisc(files));
	};
	EXPECT_EQ(names({}), "");
	EXPECT_EQ(names({0x10, 0xfb, 0, 0, 0, 0xfc}), "") << "nothing in it";
	EXPECT_EQ(names({0x10, 0xfb, 0xff, 0xff, 0xff, 0xfc}), "") << "too long";
	EXPECT_EQ(names({0x10, 0xfb, 0, 0, 9, 0xe0, 1, 2, 3, 4, 0x00, 9, 0xfc}), "") << "from before its beginning";
	EXPECT_EQ(names({0x10, 0xfb, 0, 0, 112, 0xfb, 1, 2}), "") << "ends too early";
	Data changed = good.signs;
	changed[0] = 0x11;
	EXPECT_EQ(names(changed), "") << "packed in another way";
	changed = good.signs;
	changed[4] ^= 1;
	EXPECT_EQ(names(changed), "") << "not as long as it says";

	const auto sign = [&](size_t at, u32 value) {
		Data part = PartOf({{"signs", 256, 256, 8, 0x80000001, false}, {"a", 16, 16, 4, 0, false}, {"b", 16, 16, 4, 0, false}, {"font", 256, 128, 4, 0x80ffffff, false}});
		PutWord(part, 0xa0 + at, value);
		return names(Packed(part));
	};
	EXPECT_EQ(sign(0x8c, 0x7fffff00), "") << "outside the part";
	EXPECT_EQ(sign(0x98, 0x10000), "") << "larger than it";
}

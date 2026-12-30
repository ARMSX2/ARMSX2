// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Metal Gear Solid 2's panel, for Sons of Liberty and Substance.

#include "panels/SonsOfLiberty/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <memory>
#include <string_view>

using namespace GamePanelTest;

namespace
{
	/// Where each disc's program has what the reader starts from.
	struct Disc2
	{
		Game game;
		u32 tasks, saved, more, player, status, paused, loading, ending, gauges, magazine, weapons, marks, centre, maps, packs, first_pack;
	};
	constexpr Disc2 LIBERTY = {Game::SonsOfLiberty, 0x1b9d50, 0x191910, 0, 0x1ecc98, 0x17f48c, 0x1e6928, 0x18feb0, 0x17f4e0, 0x1c6b30, 0x1919e8,
		0x191fe8, 0x18faa8, 0x1b8140, 0x191730, 0x190b20, 0x1e6510};
	constexpr Disc2 SUBSTANCE_DISC = {Game::Substance, 0x1bc6a0, 0x1931d8, 8, 0x1f1898, 0x180bc0, 0x1eac58, 0x191600, 0x180c18, 0x1c9520, 0x1932d8,
		0x193988, 0x1911f8, 0x1baa80, 0x193000, 0x192330, 0x1ea830};
	constexpr Disc2 EUROPE = {Game::SonsOfLibertyEurope, 0x1b9d30, 0x18f6d4, 0, 0x1ecf98, 0x17d20c, 0x1e6c38, 0x18dc80, 0x17d260, 0x1c6b10, 0x18f7b0,
		0x18fe38, 0x18d870, 0x1b8120, 0x18f4f0, 0x18e8f0, 0x1e6820};
	constexpr Disc2 DISCS[] = {LIBERTY, SUBSTANCE_DISC, EUROPE};
	class MetalGearSolid2 : public testing::TestWithParam<Disc2>
	{
	};
	INSTANTIATE_TEST_SUITE_P(Discs, MetalGearSolid2, testing::ValuesIn(DISCS),
		[](const testing::TestParamInfo<Disc2>& info) {
			return info.param.game == LIBERTY.game ? "US" : info.param.game == EUROPE.game ? "Europe" : "Substance";
		});

	constexpr u32 SAVED = 0x00900000, OTHER_TASK = 0x00901000, RADAR_TASK = 0x00902000, WEAPON_TASK = 0x00903000, ITEM_TASK = 0x00904000;
	constexpr u32 NAMES = 0x00905000, COUNTS = 0x00906000, WINDOW = 0x00907000, BAR = 0x00907200;
	constexpr u32 MARKS = 0x00908000, PLACES = 0x00909000, MAP = 0x0090a000, PARTS = 0x0090b000, DOOR_LIST = 0x0090c000, DOORS = 0x0090d000;
	constexpr u32 LIFE = PLAYER + 0x2b0, GRIP = PLAYER + 0x320, FOE = 0x0090e000;
	constexpr u32 PICTURES = 0x0090f000, PICTURE_SIZE = 0x200, BUTTONS = 0x00910000;
	constexpr u32 ME = MARKS, GUARD = MARKS + 0x40, FAR_GUARD = MARKS + 0x80;

	u32 PutText(GuestMemory& mem, u32 addr, std::string_view text)
	{
		for (size_t i = 0; i < text.size(); i++)
			mem.Put(addr + static_cast<u32>(i), text[i]);
		mem.Put(addr + static_cast<u32>(text.size()), '\0');
		return addr;
	}

	void PutGauge(GuestMemory& mem, u32 gauge, std::string_view name, u16 bits, s16 value, s16 most, u32 next)
	{
		PutText(mem, gauge, name);
		mem.Put<s16>(gauge + 0x18, value);
		mem.Put<s16>(gauge + 0x1a, most);
		mem.Put<u16>(gauge + 0x20, 16);
		mem.Put<u16>(gauge + 0x26, bits);
		mem.Put<u32>(gauge + 0x3c, next);
		// The game's colours for a grip: 0x0d4ea7 at the empty end, 0x0e9aaf at the full one.
		mem.Put<u32>(gauge + 0x48, 0xff0e0d00);
		mem.Put<u32>(gauge + 0x4c, 0x009a4e00);
		mem.Put<u32>(gauge + 0x50, 0x00afa700);
	}

	/// What the game draws for the ring or for a mark: an object with a list for the GS for every other frame.
	u32 PutPicture(GuestMemory& mem, u32 index, u32 registers)
	{
		const u32 object = PICTURES + index * PICTURE_SIZE;
		for (u32 frame = 0; frame < 2; frame++)
		{
			const u32 list = object + 0x80 + frame * 0x80;
			mem.Put<u32>(object + 0x34 + frame * 4, list);
			mem.Put<u32>(list + 0x38, registers);
		}
		return object;
	}

	void PutMark(GuestMemory& mem, u32 mark, u16 bits, u16 direction, u16 kind, float x, float y, float z, u32 next)
	{
		const u32 place = PLACES + (mark - MARKS);
		mem.Put<u32>(mark, next);
		mem.Put<u16>(mark + 4, bits);
		mem.Put<u16>(mark + 6, direction);
		mem.Put<u16>(mark + 8, 1024);
		mem.Put<u16>(mark + 10, kind);
		mem.Put(mark + 0x10, 3.3333f);
		mem.Put(mark + 0x14, 0.0f);
		mem.Put(mark + 0x18, 0.0f);
		mem.Put(mark + 0x1c, 0.0002f);
		mem.Put<u32>(mark + 0x20, place);
		mem.Put(place, x);
		mem.Put(place + 4, y);
		mem.Put(place + 8, z);
		mem.Put<u32>(mark + 0x24, PutPicture(mem, 1 + (mark - MARKS) / 0x40, 0x0f5555d1));
	}

	/// A synthetic task callback with the checksums of the tested fields. None of it runs.
	void PutBoxUpdate(GuestMemory& mem, u32 task, u32 update, bool weapon, u32 countdown, u32 crc)
	{
		mem.Put<u32>(task + 4, update);
		std::vector<u8> parts((weapon ? 0x24 : 0x28) + 0x38 + 0x2c + 24);
		ForceChecksum(parts, crc);
		std::memcpy(&mem.Bytes()[update + countdown + 20], &parts[parts.size() - 4], 4);
	}

	/// He stands at (1000, 500, 2000) with an M9 and rations. A guard to the right of him looks to the right, and another one
	/// above him, on another floor, looks down.
	GuestMemory Playing(const Disc2& d)
	{
		GuestMemory mem;
		mem.Put<u32>(d.saved, SAVED);
		mem.Put<u32>(d.player, PLAYER);
		mem.Put<u32>(PLAYER + 0x28, PutText(mem, NAMES, "raiden.c"));
		const u32 saved = SAVED + d.more;
		mem.Put<u32>(saved + 0xb4, 0x3c4661);
		mem.Put<s16>(saved + 0xf2, 80);
		mem.Put<s16>(saved + 0xf4, 100);
		mem.Put<u16>(saved + 0xfc, 1);
		mem.Put<u16>(saved + 0xfe, 1);

		mem.Put<u32>(d.weapons + 4, PutText(mem, NAMES + 0x20, "M9"));
		mem.Put<u32>(d.weapons + 0x58 + 4, 8);
		mem.Put<u32>(d.weapons + 0xb0 + 4, PutText(mem, NAMES + 0x40, "RATION"));
		for (u32 i = 0; i < 4; i++)
			mem.Put<u32>(d.weapons + 0x1fc + i * 4, COUNTS + i * 0x100);
		mem.Put<s16>(COUNTS + 2, 46);
		mem.Put<s16>(COUNTS + 0x102, 60);
		mem.Put<s16>(COUNTS + 0x202, 3);
		mem.Put<s16>(COUNTS + 0x302, 5);
		mem.Put<s32>(d.magazine, 15);
		mem.Put<s32>(d.magazine + 4, 12);

		mem.Put<u32>(d.gauges, LIFE);
		PutGauge(mem, LIFE, "LIFE", 0, 80, 100, GRIP);
		PutGauge(mem, GRIP, "GRIP Lv1", 1, 900, 1800, 0);

		// The list with the radar.
		mem.Put<u32>(d.tasks + 1000, OTHER_TASK);
		mem.Put<u32>(OTHER_TASK, WEAPON_TASK);
		mem.Put<u32>(OTHER_TASK + 0x28, PutText(mem, NAMES + 0x60, "radar.cpp"));
		mem.Put<u32>(WEAPON_TASK, ITEM_TASK);
		mem.Put<u32>(WEAPON_TASK + 0x28, PutText(mem, NAMES + 0x80, "wp_chng2.c"));
		mem.Put<u32>(WEAPON_TASK + 0x30, BUTTONS);
		mem.Put<u32>(ITEM_TASK + 0x30, BUTTONS);
		if (d.game == EUROPE.game)
		{
			PutBoxUpdate(mem, WEAPON_TASK, 0xa00000, true, 0x2f4, 0xd3444965);
			PutBoxUpdate(mem, ITEM_TASK, 0xa01000, false, 0x30c, 0x84b543c4);
		}
		mem.Put<u32>(ITEM_TASK, RADAR_TASK);
		mem.Put<u32>(ITEM_TASK + 0x28, PutText(mem, NAMES + 0xa0, "it_chng2.c"));
		mem.Put<u32>(RADAR_TASK + 0x28, PutText(mem, NAMES + 0xc0, "radar.c"));
		mem.Put<u32>(RADAR_TASK + 0x720, 0x5000f);
		mem.Put<u32>(RADAR_TASK + 0x6f0, WINDOW);
		mem.Put<u32>(RADAR_TASK + 0x704, PutPicture(mem, 0, 0x51));
		mem.Put<u32>(RADAR_TASK + 0x708, BAR);
		mem.Put(BAR + 0x84, 120.0f);
		mem.Put<u32>(RADAR_TASK + 0x650, 0x01f00178);
		mem.Put(WINDOW + 0x48, 376.0f);

		mem.Put(d.centre, 1000.0f);
		mem.Put(d.centre + 4, 500.0f);
		mem.Put(d.centre + 8, 2000.0f);
		mem.Put<u32>(d.marks, ME);
		PutMark(mem, ME, 1, 0, 0, 1000, 500, 2000, GUARD);
		PutMark(mem, GUARD, 3, 1024, 1, 4000, 500, 2000, FAR_GUARD);
		PutMark(mem, FAR_GUARD, 3, 0, 2, 1000, 4000, -3000, 0);

		mem.Put<u32>(d.maps, MAP);
		mem.Put<u32>(d.maps + 4, 0x40000000);
		mem.Put<u32>(MAP, MAP + 0x100);
		mem.Put<u32>(MAP + 4, PARTS);
		mem.Put<u16>(MAP + 0x102, 2);
		return mem;
	}

	/// A made-up door from (x, z) to (x2, z2) as number i of the first part's list.
	void PutDoor(GuestMemory& mem, u32 i, u32 bits, s32 x, s32 z, s32 x2, s32 z2, s32 y = 500, bool last = true)
	{
		const u32 door = DOORS + i * 0x40;
		mem.Put<u32>(PARTS + 0x58, DOOR_LIST);
		mem.Put<u32>(DOOR_LIST, DOORS);
		mem.Put<u32>(DOOR_LIST + 12, 1);
		mem.Put<u32>(door, bits);
		mem.Put<u32>(door + 4, last ? 0 : door + 0x40);
		const s32 ends[] = {x, y, z, 2000, x2, y, z2, 2000};
		for (u32 k = 0; k < 8; k++)
			mem.Put<s32>(door + 0x20 + k * 4, ends[k]);
	}

	s32 Value(const Frame& f, u32 i) { return f[Points + i]; }
	/// A place on the radar, in the game's unit.
	int Right(s32 value) { return (value >> 21) * RADAR_STEP; }
	int Down(s32 value) { return (static_cast<s32>(static_cast<u32>(value) << 11) >> 21) * RADAR_STEP; }
	u32 Look(s32 value) { return value & 0x3ff; }

	std::string Text(const Frame& f, u32 from)
	{
		char text[GEAR_NAME + 1] = {};
		std::memcpy(text, &f[Points + from], GEAR_NAME);
		return text;
	}
} // namespace

TEST_P(MetalGearSolid2, ReadsGaugesAndRadar)
{
	const Disc2& d = GetParam();
	const GuestMemory mem = Playing(d);
	const Frame f = mem.Read(d.game);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 80);
	EXPECT_EQ(f[Capacity], 100);
	EXPECT_EQ(f[BreathCap], 0);
	EXPECT_EQ(f[Others], 0) << "he does not hang from anything";
	for (const auto& [address, value] : {std::pair(SAVED + d.more + 0xb4, 0x3c4662u), {MAP + 4, PARTS + 0x100}, {PARTS + 0x50, 7u}})
	{
		GuestMemory other = mem;
		other.Put<u32>(address, value);
		EXPECT_NE(other.Read(d.game)[Scene], f[Scene]) << "another area or another map";
	}

	EXPECT_EQ(f[Held], 1);
	EXPECT_EQ(Text(f, 0), "M9");
	EXPECT_EQ(Value(f, 3), 46 << 16 | 60);
	EXPECT_EQ(f[Clip], 12);
	EXPECT_EQ(f[Magazine], 15);
	EXPECT_EQ(f[Equipped], 28);
	EXPECT_EQ(Text(f, GEAR_SIZE), "RATION");
	EXPECT_EQ(Value(f, GEAR_SIZE + 3), 3 << 16 | 5);

	EXPECT_EQ(f[Radar], s32(RADAR_ON | RADAR_WALLS | RADAR_MARKS));
	EXPECT_EQ(f[Phase], s32(AlertPhase::None));
	EXPECT_EQ(f[Alarm], 1000);
	EXPECT_EQ(f[East], 1000);
	EXPECT_EQ(f[North], -2000);
	EXPECT_EQ(f[Height], 500);
	EXPECT_EQ(f[RoomsShown], 1);
	EXPECT_EQ(f[Doors], 0);

	ASSERT_EQ(f[Nearby], 3);
	EXPECT_EQ(Value(f, BLIPS_AT), 0) << "himself";
	const s32 guard = Value(f, BLIPS_AT + 2), view = Value(f, BLIPS_AT + 3);
	EXPECT_EQ(Right(guard), 3000);
	EXPECT_EQ(Down(guard), 0);
	EXPECT_EQ(Look(guard), 1u | BLIP_SEES);
	EXPECT_EQ(view & 0xfff, 1024);
	EXPECT_EQ(view >> 12 & 63, 4) << "a quarter of a turn";
	EXPECT_EQ(view >> 18, 600);
	const s32 above = Value(f, BLIPS_AT + 4);
	EXPECT_EQ(Right(above), 0);
	EXPECT_EQ(Down(above), -5000);
	EXPECT_EQ(Look(above), 2u | BLIP_ELSEWHERE | BLIP_SEES);
}

TEST_P(MetalGearSolid2, RadarAndLetteringOfEachRegion)
{
	const Disc2& d = GetParam();
	const bool square = d.game == EUROPE.game;
	GuestMemory mem = Playing(d);
	mem.Put(PLACES + 0x48, 11500.0f);
	PutDoor(mem, 0, 0, 1000, 2000, 1000, 14000);
	const Frame f = mem.Read(d.game);
	ASSERT_EQ(f[Nearby], square ? 3 : 2) << "9500 below the centre";
	ASSERT_EQ(f[Doors], 1);
	EXPECT_NEAR(Down(Value(f, BLIPS_AT + f[Nearby] * BLIP_SIZE + 1)), square ? 10000 : 8835, 10);
	mem.Put<u16>(GUARD + 4, 0x211);
	mem.Put(PLACES + 0x48, 14000.0f);
	const s32 arrow = Value(mem.Read(d.game), BLIPS_AT + BLIP_SIZE);
	EXPECT_EQ(Look(arrow), u32(BLIP_AWAY));
	if (square)
	{
		EXPECT_NEAR(Right(arrow), 2425, 10);
		EXPECT_NEAR(Down(arrow), 9701, 10);
	}
	const auto shots = TexturesInMemory(d.game, AllParts(d.game));
	ASSERT_GE(shots.size(), 2u);
	EXPECT_STREQ(shots[1].texture.name, "type");
	EXPECT_EQ(shots[1].texture.palette.address, square ? 0x200400u : 0x3fe400u);
}

TEST(GamePanels, EachDiscOfMetalGearSolid2HasItsOwnAddresses)
{
	EXPECT_EQ(Identify("SLUS-20144", 0xBFBBB524), Game::SonsOfLiberty);
	EXPECT_EQ(Identify("SLUS-20554", 0xC539049D), Game::Substance);
	EXPECT_EQ(Identify("SLES-50383", 0xA630B37E), Game::SonsOfLibertyEurope);
	EXPECT_EQ(Identify("SLUS-20144", 0xA630B37E), Game::None);
	EXPECT_EQ(Identify("SLES-50383", 0xBFBBB524), Game::None);
	EXPECT_EQ(Identify("SLUS-20144", 0xC539049D), Game::None);
	EXPECT_EQ(Identify("SLUS-20554", 0xBFBBB524), Game::None);
	EXPECT_EQ(Identify("SLUS-20554", 0x93B9A720), Game::None) << "the other program on this disc";
	// Even if the wrong one were asked, it would find nothing, and nothing to change.
	for (const auto& [memory, asked] : {std::pair(LIBERTY, SUBSTANCE_DISC.game), {SUBSTANCE_DISC, LIBERTY.game}, {LIBERTY, EUROPE.game},
			 {EUROPE, LIBERTY.game}, {SUBSTANCE_DISC, EUROPE.game}, {EUROPE, SUBSTANCE_DISC.game}})
	{
		GuestMemory mem = Playing(memory);
		ExpectInvalid(mem, asked, "the other disc's program");
		EXPECT_FALSE(OwnDisplay().Update(asked, mem.Bytes(), ~0u, false));
	}
}

TEST(GamePanels, SonsOfLibertyShowsNothingOutsideOfPlay)
{
	for (const Disc2& d : DISCS)
	{
		SCOPED_TRACE(static_cast<int>(d.game));
		const GuestMemory good = Playing(d);
		const u32 saved = SAVED + d.more;
		ExpectRejected<u32>(good, d.game, d.saved, 0, "nothing loaded");
		ExpectRejected<u32>(good, d.game, d.player, 0, "no player");
		ExpectRejected<u32>(good, d.game, PLAYER + 0x28, 0, "not a task");
		ExpectRejected<char>(good, d.game, NAMES, 'R', "another task");
		ExpectRejected<u32>(good, d.game, d.paused, 2, "the pause menu");
		ExpectRejected<u32>(good, d.game, d.paused, 1, "a film or the codec");
		ExpectRejected<u32>(good, d.game, d.paused, 6, "the pause menu over a window");
		ExpectRejected<u32>(good, d.game, d.loading, 1, "loading");
		ExpectRejected<u32>(good, d.game, d.ending, 1, "he dies");
		ExpectRejected<u32>(good, d.game, d.ending + 4, 1, "game over");
		ExpectRejected<u32>(good, d.game, d.status + 8, 8, "the game hides its gauges");
		ExpectRejected<u32>(good, d.game, d.status + 12, 8, "the game hides its gauges, second word");
		ExpectRejected<u32>(good, d.game, d.status, 0x40000000, "a film in the game");
		ExpectRejected<u32>(good, d.game, d.status + 4, 0x40000000, "a film in the game, second word");
		ExpectRejected<s16>(good, d.game, saved + 0xf2, -1, "less than no life");
		ExpectRejected<s16>(good, d.game, saved + 0xf2, 101, "more life than fits");
		ExpectRejected<s16>(good, d.game, saved + 0xf4, 0, "no room for life");
		ExpectRejected<s16>(good, d.game, saved + 0xf4, 10000, "too much room for life");
		ExpectRejected<u16>(good, d.game, saved + 0xfc, 22, "an unknown weapon");
		ExpectRejected<u16>(good, d.game, saved + 0xfe, 41, "an unknown item");
	}
}

TEST(GamePanels, SonsOfLibertysRadarFollowsTheGames)
{
	const GuestMemory good = Playing(LIBERTY);
	const auto shows = [&](std::initializer_list<std::pair<u32, u32>> words) {
		GuestMemory mem = good;
		for (const auto& [address, value] : words)
			mem.Put(address, value);
		const Frame f = mem.Read(Game::SonsOfLiberty);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Health], 80);
		return f;
	};
	const auto nothing = [&](const Frame& f, const char* what) {
		SCOPED_TRACE(what);
		EXPECT_EQ(f[Radar], 0);
		EXPECT_EQ(f[Nearby], 0);
		EXPECT_EQ(f[Doors], 0);
		EXPECT_EQ(f[RoomsShown], 0);
		EXPECT_EQ(f[East], 0);
		for (u32 i = BLIPS_AT; i < POINT_COUNT; i++)
			EXPECT_EQ(Value(f, i), 0) << i;
	};
	constexpr u32 mode = RADAR_TASK + 0x720, phase = RADAR_TASK + 0x73c;
	nothing(shows({{mode, 0}}), "the game draws no radar");
	nothing(shows({{mode, 0}, {LIBERTY.paused, 4}}), "he is choosing a weapon");
	nothing(shows({{mode, 1}}), "it is switched off, or no node is known here");
	nothing(shows({{mode, 0x8001}}), "its opening animation without a map");
	nothing(shows({{phase, 5}}), "an unknown phase");
	nothing(shows({{LIBERTY.tasks + 1000, 0}}), "no radar in this area");
	nothing(shows({{WEAPON_TASK, OTHER_TASK}}), "a list that never ends");

	// In an alert the game has the word for it and how much of it is left, and no map.
	GuestMemory alert = good;
	alert.Put<u32>(mode, 1);
	alert.Put<u32>(phase, 1);
	alert.Put(BAR + 0x84, 30.0f);
	Frame f = alert.Read(Game::SonsOfLiberty);
	EXPECT_EQ(f[Radar], s32(RADAR_ON));
	EXPECT_EQ(f[Phase], s32(AlertPhase::Alert));
	EXPECT_EQ(f[Alarm], 250);
	EXPECT_EQ(f[Nearby], 0);
	EXPECT_EQ(f[RoomsShown], 0);
	alert.Put(BAR + 0x84, NOT_A_NUMBER);
	EXPECT_EQ(alert.Read(Game::SonsOfLiberty)[Alarm], 0);
	alert.Put(BAR + 0x84, -60.0f);
	EXPECT_EQ(alert.Read(Game::SonsOfLiberty)[Alarm], 0);

	f = shows({{phase, 3}});
	EXPECT_EQ(f[Phase], s32(AlertPhase::Caution));
	EXPECT_EQ(f[Nearby], 3);

	f = shows({{mode, 3}});
	EXPECT_EQ(f[Radar], s32(RADAR_ON | RADAR_WALLS)) << "walls alone";
	EXPECT_EQ(f[Nearby], 0);

	GuestMemory lost = good;
	lost.Put(LIBERTY.centre, NOT_A_NUMBER);
	nothing(lost.Read(Game::SonsOfLiberty), "no place");
}

TEST(GamePanels, SonsOfLibertysMarks)
{
	const auto marks = [](auto&& change) {
		GuestMemory mem = Playing(LIBERTY);
		change(mem);
		const Frame f = mem.Read(Game::SonsOfLiberty);
		std::vector<s32> all;
		for (s32 i = 0; i < f[Nearby]; i++)
			all.push_back(Value(f, BLIPS_AT + i * BLIP_SIZE));
		return all;
	};
	const auto look = [&](auto&& change) { return Look(marks(change).at(1)); };
	constexpr u32 mode = RADAR_TASK + 0x720;
	EXPECT_EQ(marks([](GuestMemory& m) { m.Put<u16>(GUARD + 4, 2); }).size(), 2u) << "a mark that is not in use";
	EXPECT_EQ(marks([](GuestMemory& m) { m.Put<u32>(GUARD + 0x20, 0); }).size(), 2u) << "a mark without a place";
	EXPECT_EQ(marks([](GuestMemory& m) { m.Put<u16>(GUARD + 10, 4); }).size(), 2u) << "a mark of an unknown kind";
	EXPECT_EQ(marks([](GuestMemory& m) { m.Put(PLACES + 0x40, 11001.0f); }).size(), 2u) << "right of the radar";
	EXPECT_EQ(marks([](GuestMemory& m) { m.Put(PLACES + 0x48, 10900.0f); }).size(), 2u) << "below the radar";
	EXPECT_EQ(marks([](GuestMemory& m) { m.Put(PLACES + 0x40, NOT_A_NUMBER); }).size(), 2u);
	EXPECT_EQ(marks([](GuestMemory& m) { m.Put(PLACES + 0x40, 10900.0f); }).size(), 3u) << "at its edge";
	EXPECT_EQ(marks([](GuestMemory& m) { m.Put<u32>(FAR_GUARD, ME); }).size(), MOST_BLIPS) << "a list that never ends";

	EXPECT_EQ(look([](GuestMemory& m) { m.Put<u16>(GUARD + 4, 1); }), 1u) << "he sees nothing";
	EXPECT_EQ(look([](GuestMemory& m) { m.Put<u16>(GUARD + 8, 0); }), 1u);
	EXPECT_EQ(look([](GuestMemory& m) { m.Put<u16>(GUARD + 4, 7); }), 1u | BLIP_SEES | BLIP_NOISE);
	EXPECT_EQ(look([](GuestMemory& m) { m.Put(PLACES + 0x44, 1900.0f); }), 1u | BLIP_SEES) << "not much higher up";
	EXPECT_EQ(look([](GuestMemory& m) { m.Put(PLACES + 0x44, 2100.0f); }), 1u | BLIP_SEES | BLIP_ELSEWHERE) << "a floor further up";
	EXPECT_EQ(look([](GuestMemory& m) { m.Put(PLACES + 0x44, 7000.0f); }), 1u | BLIP_ELSEWHERE) << "too far up to show what he sees";

	// What a sensor finds shows only while he has one in use, and a goal always.
	EXPECT_EQ(marks([](GuestMemory& m) { m.Put<u16>(GUARD + 4, 0x101); }).size(), 2u);
	EXPECT_EQ(look([](GuestMemory& m) {
		m.Put<u16>(GUARD + 4, 0x101);
		m.Put<u32>(mode, 0x5001f);
	}),
		1u | BLIP_FOUND);
	const auto without_people = marks([](GuestMemory& m) {
		m.Put<u16>(GUARD + 4, 0x203);
		m.Put<u32>(mode, 0x50007);
	});
	ASSERT_EQ(without_people.size(), 2u);
	EXPECT_EQ(Look(without_people[1]), 1u | BLIP_ALWAYS);

	// The radar can be turned: a quarter brings what is to the right of him to the top.
	const s32 turned = marks([](GuestMemory& m) { m.Put<s16>(RADAR_TASK + 0x742, 1024); }).at(1);
	EXPECT_EQ(Right(turned), 0);
	EXPECT_EQ(Down(turned), -3000);

	// Where he has to go is an arrow at the edge while it is further away: to the lower right, twice as far to the right.
	const auto way = [&](u32 shown, float x, float z) {
		return marks([&](GuestMemory& m) {
			m.Put<u16>(GUARD + 4, 0x211);
			m.Put(PLACES + 0x40, x);
			m.Put(PLACES + 0x48, z);
			m.Put<u32>(mode, shown);
		});
	};
	const s32 arrow = way(0x5000f, 1000 + 40000 / .006f, 2000 + 20000 / .0058852504f).at(1);
	EXPECT_EQ(Look(arrow), u32(BLIP_AWAY));
	EXPECT_NEAR(Right(arrow), 10000 * .8944f, 10);
	EXPECT_NEAR(Down(arrow), 8835 * .4472f, 10);
	EXPECT_EQ(way(0x4000f, 90000, 90000).size(), 2u) << "the game shows no arrows";
	EXPECT_EQ(Look(way(0x5000f, 4000, 2000).at(1)), 1u | BLIP_ALWAYS) << "it is on the radar";

	GuestMemory own_length = Playing(LIBERTY);
	own_length.Put<u16>(GUARD + 4, 11);
	own_length.Put(GUARD + 0x14, 2000.0f);
	EXPECT_EQ(Value(own_length.Read(Game::SonsOfLiberty), BLIPS_AT + 3) >> 18, 200);
}

TEST(GamePanels, SonsOfLibertysDoors)
{
	const auto doors = [](const GuestMemory& mem) {
		const Frame f = mem.Read(Game::SonsOfLiberty);
		std::vector<std::array<s32, 2>> all;
		for (s32 i = 0; i < f[Doors]; i++)
			all.push_back({Value(f, BLIPS_AT + (f[Nearby] + i) * BLIP_SIZE), Value(f, BLIPS_AT + (f[Nearby] + i) * BLIP_SIZE + 1)});
		return all;
	};
	GuestMemory mem = Playing(LIBERTY);
	PutDoor(mem, 0, 0, 2000, 1000, 2000, 3000);
	auto all = doors(mem);
	ASSERT_EQ(all.size(), 1u);
	EXPECT_EQ(Right(all[0][0]), 1000);
	EXPECT_EQ(Down(all[0][0]), -1000);
	EXPECT_EQ(Right(all[0][1]), 1000);
	EXPECT_EQ(Down(all[0][1]), 1000);
	EXPECT_EQ(Look(all[0][0]), 0u);

	PutDoor(mem, 0, 0x2000000, 2000, 1000, 2000, 3000, 6000);
	EXPECT_EQ(Look(doors(mem).at(0)[0]), u32(WALL_LOCKED | WALL_ELSEWHERE));
	PutDoor(mem, 0, 0, -20000, 2000, 30000, 2000);
	all = doors(mem);
	ASSERT_EQ(all.size(), 1u) << "through the radar from side to side";
	EXPECT_EQ(Right(all[0][0]), -10000);
	EXPECT_EQ(Right(all[0][1]), 10000);
	EXPECT_EQ(Down(all[0][1]), 0);

	for (const u32 bits : {0x800u, 8u})
	{
		PutDoor(mem, 0, bits, 2000, 1000, 2000, 3000);
		EXPECT_TRUE(doors(mem).empty()) << "a door that is open " << bits;
	}
	PutDoor(mem, 0, 0, 20000, 1000, 20000, 3000);
	EXPECT_TRUE(doors(mem).empty()) << "right of the radar";
	PutDoor(mem, 0, 0, 1000, -9000, 2000, -9000);
	EXPECT_TRUE(doors(mem).empty()) << "above the radar";
	PutDoor(mem, 0, 0, 20500, 2000, 1000, 21500);
	EXPECT_TRUE(doors(mem).empty()) << "past a corner";

	// All there is room for, of a list that never ends.
	PutDoor(mem, 0, 0, 2000, 1000, 2000, 3000);
	mem.Put<u32>(DOORS + 4, DOORS);
	EXPECT_EQ(doors(mem).size(), (POINT_COUNT - BLIPS_AT) / BLIP_SIZE - 3);

	// The part of the map with it is shown only when the game says so.
	mem.Put<u32>(LIBERTY.maps + 4, 0x20000000);
	EXPECT_TRUE(doors(mem).empty());
	EXPECT_EQ(mem.Read(Game::SonsOfLiberty)[RoomsShown], 2);
	mem.Put<u32>(LIBERTY.maps + 0x10 + 4, 0x40000000);
	EXPECT_FALSE(doors(mem).empty()) << "seen from the part next to it";
	EXPECT_EQ(mem.Read(Game::SonsOfLiberty)[RoomsShown], 3);
}

TEST(GamePanels, SonsOfLibertysOtherGauges)
{
	GuestMemory mem = Playing(LIBERTY);
	mem.Put<u16>(LIFE + 0x26, 0x20);
	mem.Put<s16>(LIFE + 0x28, 30);
	mem.Put<s16>(LIFE + 0x2a, 120);
	mem.Put<u16>(GRIP + 0x26, 0);
	mem.Put<u32>(GRIP + 0x3c, FOE);
	PutGauge(mem, FOE, "OLGA", 0, 45, 60, 0);
	Frame f = mem.Read(Game::SonsOfLiberty);
	EXPECT_EQ(f[Breath], 250);
	EXPECT_EQ(f[BreathCap], 1000);
	ASSERT_EQ(f[Others], 2);
	EXPECT_EQ(Text(f, OTHERS_AT), "GRIP Lv1");
	EXPECT_EQ(Value(f, OTHERS_AT + 3), 500);
	EXPECT_EQ(Value(f, OTHERS_AT + 4), 0x0d4ea7);
	EXPECT_EQ(Value(f, OTHERS_AT + 5), 0x0e9aaf);
	EXPECT_EQ(Text(f, OTHERS_AT + OTHER_SIZE), "OLGA");
	EXPECT_EQ(Value(f, OTHERS_AT + OTHER_SIZE + 3), 750);
	EXPECT_EQ(f[Weak], 0);
	mem.Put<u16>(LIFE + 0x26, 0x10);
	EXPECT_EQ(mem.Read(Game::SonsOfLiberty)[Weak], 1);
	mem.Put<u16>(LIFE + 0x26, 0x20);

	mem.Put<s16>(LIFE + 0x2a, 0);
	mem.Put<s16>(FOE + 0x1a, 0);
	f = mem.Read(Game::SonsOfLiberty);
	EXPECT_EQ(f[BreathCap], 0) << "breath without an end";
	EXPECT_EQ(f[Others], 1) << "a gauge without an end";

	mem.Put<s16>(FOE + 0x1a, 60);
	mem.Put<u32>(FOE + 0x3c, FOE);
	f = mem.Read(Game::SonsOfLiberty);
	EXPECT_EQ(f[Others], s32(MOST_OTHERS)) << "a list that never ends";
	EXPECT_EQ(f[Nearby], 3);
	EXPECT_EQ(Value(f, BLIPS_AT), 0);
}

TEST(GamePanels, SonsOfLibertysWeaponsAndItems)
{
	const auto changed = [](u32 weapon, u32 item, u32 bits = 0, u32 weapon_bits = 0, s16 most = 60) {
		GuestMemory mem = Playing(LIBERTY);
		mem.Put<u16>(SAVED + 0xfc, weapon);
		mem.Put<u16>(SAVED + 0xfe, item);
		mem.Put<u16>(SAVED + 0x10c, bits);
		mem.Put<u32>(LIBERTY.weapons + 0x58 + weapon * 4, weapon_bits);
		mem.Put<s16>(COUNTS + 0x100 + weapon * 2, most);
		mem.Put<s16>(COUNTS + 0x300 + item * 2, most);
		return mem.Read(Game::SonsOfLiberty);
	};
	Frame f = changed(0, 0);
	EXPECT_EQ(f[Held], 0);
	EXPECT_EQ(f[Equipped], 0);
	for (u32 i = 0; i < 2 * GEAR_SIZE; i++)
		EXPECT_EQ(Value(f, i), 0);
	EXPECT_EQ(changed(10, 0)[Magazine], 0) << "a grenade";
	EXPECT_EQ(Value(changed(10, 0, 0, 0x8000), 3), 0) << "a weapon that is not counted";
	EXPECT_EQ(Value(changed(0, 1, 0, 0, 1), GEAR_SIZE + 3) & 0xffff, 0) << "a thing of which there is one";
	EXPECT_EQ(Value(changed(0, 18), GEAR_SIZE + 3), 0) << "the card";
	EXPECT_EQ(Value(changed(0, 33), GEAR_SIZE + 3), 0) << "dog tags";

	// The pictures that go with what is on the weapon.
	EXPECT_EQ(changed(2, 0)[Held], 2);
	EXPECT_EQ(changed(2, 0, 0x80)[Held], 24);
	EXPECT_EQ(changed(3, 0, 0x10)[Held], 22);
	EXPECT_EQ(changed(15, 0, 0x20)[Held], 23);
	EXPECT_EQ(changed(13, 0)[Held], 25);
	EXPECT_EQ(changed(13, 0, 8)[Held], 26);
	EXPECT_EQ(changed(0, 40)[Equipped], 67);
	EXPECT_EQ(changed(0, 6)[Equipped], 33);
	EXPECT_EQ(changed(0, 6, 0x40)[Equipped], 68);

	GuestMemory mem = Playing(LIBERTY);
	mem.Put<s32>(LIBERTY.magazine + 4, 99);
	EXPECT_EQ(mem.Read(Game::SonsOfLiberty)[Clip], 15) << "more rounds than fit";
	mem.Put<char>(NAMES + 0x21, 7);
	EXPECT_EQ(Text(mem.Read(Game::SonsOfLiberty), 0), "") << "a name that is none";
}

TEST(GamePanels, EuropeanSonsOfLibertyChecksTheGaugeNamesAndRadar)
{
	const Game game = EUROPE.game;
	const GuestMemory good = Playing(EUROPE);
	GuestMemory mem = good;
	OwnDisplay display;
	for (const auto& [address, value] : {std::pair(OTHER_TASK + 0x28, NAMES + 0xc0), {RADAR_TASK, OTHER_TASK}})
	{
		GuestMemory ambiguous = good;
		ambiguous.Put<u32>(address, value);
		const auto before = ambiguous.Bytes();
		EXPECT_FALSE(display.Update(game, ambiguous.Bytes(), Bit(Item::Map), false));
		EXPECT_EQ(ambiguous.Bytes(), before);
		EXPECT_EQ(ambiguous.Read(game)[Radar], 0);
	}
	mem.Put<u32>(LIFE, 0);
	mem.Put<u32>(GRIP, 0);
	const auto before = mem.Bytes();
	EXPECT_FALSE(display.Update(game, mem.Bytes(), Bit(Item::Health), false));
	EXPECT_EQ(mem.Bytes(), before);
}

TEST(GamePanels, EuropeanSonsOfLibertyLeavesUnrecognisedBoxesAndTheHitFlagAlone)
{
	for (const u32 update : {0u, 1u, 0x900000u, 0x01fffffcu})
	{
		GuestMemory mem = Playing(EUROPE);
		mem.Put<u32>(EUROPE.status + 8, 0x1000000);
		mem.Put<u32>(WEAPON_TASK + 4, update);
		mem.Put<u32>(ITEM_TASK + 4, update);
		if (update == 0x900000)
		{
			mem.Put<u16>(update + 0x20, 0xd214);
			mem.Put<u16>(update + 0xa8, 0xd214);
		}
		const auto before = mem.Bytes();
		EXPECT_FALSE(OwnDisplay().Update(EUROPE.game, mem.Bytes(), Bit(Item::Weapon) | Bit(Item::Ammunition), false));
		EXPECT_EQ(mem.Bytes(), before);
	}
	GuestMemory low = Playing(EUROPE);
	PutBoxUpdate(low, WEAPON_TASK, 0, true, 0x2f4, 0xd3444965);
	const auto before = low.Bytes();
	EXPECT_FALSE(OwnDisplay().Update(EUROPE.game, low.Bytes(), Bit(Item::Weapon) | Bit(Item::Ammunition), false));
	EXPECT_EQ(low.Bytes(), before);
}

TEST(GamePanels, SonsOfLibertyDoesNotUseMissingObjectsAtAddressZero)
{
	const Game game = LIBERTY.game;
	GuestMemory mem = Playing(LIBERTY);
	mem.Put<u32>(0x28, NAMES);
	mem.Put<u16>(0xf4, 100);
	ExpectRejected<u32>(mem, game, LIBERTY.saved, 0, "a stray capacity");
	ExpectRejected<u32>(mem, game, LIBERTY.player, 0, "a stray task name");
	mem.Put<u16>(SAVED + 0xf2, 0);
	ExpectRejected<u16>(mem, game, SAVED + 0xf4, 0, "both numbers zero");

	// No sensor, no ring of sound. Neither a cloud nor that ring's draw packet should be found.
	constexpr u32 cloud = 0x940000, packet = 0x950000;
	mem.Put<u32>(0x44, cloud);
	mem.Put<u8>(cloud + 0x3c8, 1);
	mem.Put<u32>(RADAR_TASK + 0x704, 0);
	mem.Put<u32>(0x34, packet);
	mem.Put<u32>(packet + 0x38, 0x51);
	OwnDisplay display;
	EXPECT_TRUE(display.Update(game, mem.Bytes(), Bit(Item::Map), false));
	EXPECT_EQ(mem.Bytes()[packet + 0x38], 0x51);
	EXPECT_TRUE(display.Update(game, mem.Bytes(), 0, false));

	mem.Put<u32>(LIBERTY.tasks + 1000, 0);
	mem.Put<u32>(LIBERTY.status + 8, 0x1000000);
	EXPECT_FALSE(display.Update(game, mem.Bytes(), Bit(Item::Weapon), false));
	mem.Put<u32>(PLAYER + 0x28, 0);
	mem.Put<u16>(LIFE + 0x20, 1024);
	OwnDisplay loaded = AfterLoading();
	EXPECT_FALSE(loaded.Update(game, mem.Bytes(), 0, false)) << "the life gauge no longer belongs to the player";
}

TEST(GamePanels, USMetalGearSolid2UsesTheFirstNamedTask)
{
	for (const Disc2& d : {LIBERTY, SUBSTANCE_DISC})
	{
		GuestMemory mem = Playing(d);
		mem.Put<u32>(RADAR_TASK, OTHER_TASK);
		EXPECT_NE(mem.Read(d.game)[Radar], 0);
	}
}

TEST(GamePanels, EuropeanSonsOfLibertyRequiresOnePairOfWindowsOnTheSameController)
{
	const GuestMemory good = Playing(EUROPE);
	for (const u32 address : {0xa00022u, 0xa00084u, 0xa00120u, 0xa002f4u, 0xa01024u, 0xa010c0u, 0xa0130cu, ITEM_TASK + 0x30, ITEM_TASK + 0x28})
	{
		GuestMemory mem = good;
		mem.Bytes()[address] ^= 4;
		const auto before = mem.Bytes();
		EXPECT_FALSE(OwnDisplay().Update(EUROPE.game, mem.Bytes(), Bit(Item::Weapon) | Bit(Item::Ammunition), false));
		EXPECT_EQ(mem.Bytes(), before);
	}
}

TEST(GamePanels, EuropeanSonsOfLibertyRejectsDuplicateWindowsOfTheOtherStyle)
{
	GuestMemory mem = Playing(EUROPE);
	constexpr u32 extra = 0x940000;
	mem.Put<u32>(OTHER_TASK + 0x28, PutText(mem, NAMES + 0xe0, "wp_chng1.c"));
	mem.Put<u32>(RADAR_TASK, extra);
	mem.Put<u32>(extra + 0x28, NAMES + 0xe0);
	const auto before = mem.Bytes();
	EXPECT_FALSE(OwnDisplay().Update(EUROPE.game, mem.Bytes(), Bit(Item::Weapon) | Bit(Item::Ammunition), false));
	EXPECT_EQ(mem.Bytes(), before);
}

TEST(GamePanels, SonsOfLibertysOwnGaugesLeaveTheScreen)
{
	constexpr u32 radar = Bit(Item::Map), life = Bit(Item::Health), gear = Bit(Item::Weapon) | Bit(Item::Ammunition);
	for (const Disc2& d : DISCS)
	{
		SCOPED_TRACE(static_cast<int>(d.game));
		const GuestMemory good = Playing(d);
		ExpectTheReaderDoesNotNotice(d.game, good.Bytes());
		GuestMemory mem = good, expected = good;
		OwnDisplay display;
		EXPECT_TRUE(display.Update(d.game, mem.Bytes(), radar, false));
		expected.Put(WINDOW + 0x48, 1200.0f);
		// The ring, and his mark and those of the two guards, each for both frames.
		for (const u32 list : {0x80, 0x100})
		{
			expected.Put<u32>(PICTURES + list + 0x38, 0xd1);
			for (u32 mark = 1; mark <= 3; mark++)
				expected.Put<u32>(PICTURES + mark * PICTURE_SIZE + list + 0x38, 0x0fddddd1);
		}
		expected.Put<u32>(RADAR_TASK + 0x650, 1);
		EXPECT_EQ(mem.Bytes(), expected.Bytes());

		EXPECT_TRUE(display.Update(d.game, mem.Bytes(), radar | life, false));
		expected.Put<u16>(LIFE + 0x20, 1024);
		expected.Put<u16>(GRIP + 0x20, 1024);
		EXPECT_EQ(mem.Bytes(), expected.Bytes());

		EXPECT_TRUE(display.Update(d.game, mem.Bytes(), radar | life | gear, false));
		expected.Put<u32>(WEAPON_TASK + 0x1b8, 7);
		expected.Put<u32>(ITEM_TASK + 0x258, 7);
		EXPECT_EQ(mem.Bytes(), expected.Bytes());

		// The game counts down in each frame. It must not get to where it draws the box.
		mem.Put<u32>(WEAPON_TASK + 0x1b8, 6);
		EXPECT_TRUE(display.Update(d.game, mem.Bytes(), radar | life | gear, false));
		EXPECT_EQ(mem.Bytes(), expected.Bytes());
		// He took another weapon, so the game starts anew.
		mem.Put<u32>(WEAPON_TASK + 0x1b8, 0x20);
		EXPECT_TRUE(display.Update(d.game, mem.Bytes(), radar | life | gear, false));
		mem.Put<u32>(WEAPON_TASK + 0x1b8, 0);

		display.Update(d.game, mem.Bytes(), 0, false);
		EXPECT_EQ(mem.Bytes(), good.Bytes());

		// What it does not know stays as it is.
		mem.Put(WINDOW + 0x48, 300.0f);
		mem.Put<u16>(LIFE + 0x20, 20);
		mem.Put<u32>(RADAR_TASK + 0x650, 0x01f00179);
		display.Update(d.game, mem.Bytes(), radar | life, false);
		u32 word;
		std::memcpy(&word, &mem.Bytes()[RADAR_TASK + 0x650], 4);
		EXPECT_EQ(word, 0x01f00179u);
		EXPECT_EQ(mem.Bytes()[LIFE + 0x20], 20);

		// A state that was saved with them gone.
		GuestMemory saved = good;
		saved.Put(WINDOW + 0x48, 1200.0f);
		saved.Put<u16>(LIFE + 0x20, 1024);
		saved.Put<u32>(RADAR_TASK + 0x650, 1);
		saved.Put<u32>(PICTURES + 2 * PICTURE_SIZE + 0x80 + 0x38, 0x0fddddd1);
		OwnDisplay loaded = AfterLoading();
		EXPECT_TRUE(loaded.Update(d.game, saved.Bytes(), 0, false));
		EXPECT_EQ(saved.Bytes(), good.Bytes());
	}
}

TEST(GamePanels, SonsOfLibertysWeaponBoxStaysAwayAfterAHit)
{
	constexpr u32 weapon = Bit(Item::Weapon) | Bit(Item::Ammunition), hit = 0x1000000;
	for (const Disc2& d : DISCS)
	{
		SCOPED_TRACE(static_cast<int>(d.game));
		const auto status = [&](const GuestMemory& mem) {
			u32 word;
			std::memcpy(&word, &mem.Bytes()[d.status + 8], 4);
			return word;
		};
		for (const u16 held : {0, 1, 2, 8})
		{
			GuestMemory mem = Playing(d);
			mem.Put<u32>(d.status + 8, 0x1800 | hit);
			mem.Put<u16>(BUTTONS + 2, held);
			OwnDisplay display;
			display.Update(d.game, mem.Bytes(), Bit(Item::Health), false);
			EXPECT_EQ(status(mem), 0x1800 | hit) << "the box is not to go";
			display.Update(d.game, mem.Bytes(), weapon, false);
			EXPECT_EQ(status(mem), held & 3 ? 0x1800 | hit : 0x1800u) << held << " is held";
			// The panel goes away while he is choosing. The game would take that for a button that he held before.
			mem.Put<u32>(d.status + 8, 0x1800);
			mem.Put<u16>(BUTTONS + 2, 2);
			display.Update(d.game, mem.Bytes(), 0, false);
			EXPECT_EQ(status(mem), 0x1800u);
		}
	}
}

TEST(GamePanels, SonsOfLibertyKeepsItsRadarWhileThatShowsGas)
{
	constexpr u32 sensor = 0x00940000, cloud = 0x00941000;
	const auto leaves = [&](u32 mode, u8 kind) {
		GuestMemory mem = Playing(LIBERTY);
		mem.Put<u32>(RADAR_TASK + 0x720, mode);
		mem.Put<u32>(LIBERTY.tasks + 600, sensor);
		mem.Put<u32>(sensor + 0x28, PutText(mem, NAMES + 0x100, "bomb_sensor.c"));
		mem.Put<u32>(sensor + 0x44, cloud);
		mem.Put<u8>(cloud + 0x3c8, kind);
		return OwnDisplay().Update(Game::SonsOfLiberty, mem.Bytes(), Bit(Item::Map), false);
	};
	EXPECT_TRUE(leaves(0x5000f, 0)) << "a bomb, but he does not use the sensor";
	EXPECT_FALSE(leaves(0x7000f, 0)) << "with the sensor";
	EXPECT_FALSE(leaves(0x5000f, 1)) << "gas that shows without it";
	EXPECT_TRUE(leaves(0x1000f, 1));
}

namespace
{
	/// Takes all of the game's pictures that are made from main memory, as the app does.
	std::vector<Picture> PicturesOf(Game game, const GuestMemory& mem)
	{
		std::vector<Snapshot> shots = TexturesInMemory(game, AllParts(game));
		CaptureMain(shots, mem.Bytes());
		std::erase_if(shots, [](const Snapshot& shot) { return !shot.texture.drawing; });
		Collector out;
		PublishTextures(shots, out.Sink());
		return out.pictures;
	}
} // namespace

TEST(GamePanelArt, SonsOfLibertysWalls)
{
	for (const Disc2& d : DISCS)
	{
		SCOPED_TRACE(static_cast<int>(d.game));
		GuestMemory mem = Playing(d);
		EXPECT_TRUE(PicturesOf(d.game, mem).empty()) << "a map without walls";
		// The second part has a cube with a chain of three points, and one that is not drawn.
		constexpr u32 cubes = 0x00910000, chains = 0x00911000, points = 0x00912000, header = 0x00913000;
		constexpr u32 part = PARTS + 0x5c;
		mem.Put<u16>(part + 0x50, 1);
		mem.Put<u32>(part + 0x54, cubes);
		mem.Put<s32>(cubes, 1000);
		mem.Put<s32>(cubes + 4, 2000);
		mem.Put<s32>(cubes + 8, 300);
		mem.Put<u16>(cubes + 0x14, 2);
		mem.Put<u32>(cubes + 0x20, chains);
		for (u32 i = 0; i < 2; i++)
		{
			mem.Put<u32>(chains + i * 0x20 + 0x10, points);
			mem.Put<u32>(chains + i * 0x20 + 0x14, i * 0x800);
			mem.Put<u32>(chains + i * 0x20 + 0x18, 2);
			mem.Put<u32>(chains + i * 0x20 + 0x1c, header);
		}
		mem.Put<u32>(header, 3);
		constexpr s16 xzyh[4][4] = {{-10, 20, 30, 500}, {40, 20, 30, 500}, {40, 70, 30, 600}, {9, 9, 9, 9}};
		for (u32 i = 0; i < 4; i++)
		{
			for (u32 k = 0; k < 4; k++)
				mem.Put<s16>(points + i * 8 + k * 2, xzyh[i][k]);
		}
		std::vector<Picture> pictures = PicturesOf(d.game, mem);
		ASSERT_EQ(pictures.size(), 1u);
		EXPECT_EQ(pictures[0].name, "walls");
		ASSERT_EQ(pictures[0].width, 18);
		ASSERT_EQ(pictures[0].height, 2);
		const auto number = [&](int i) {
			const u32 bits = pictures[0].pixels[2 * i] << 16 | (pictures[0].pixels[2 * i + 1] & 0xffff);
			float value;
			std::memcpy(&value, &bits, sizeof(value));
			return value;
		};
		constexpr float expected[] = {990, 2030, 320, 820, 1040, 2030, 320, 820, 1, 1040, 2030, 320, 820, 1040, 2030, 370, 970, 1};
		for (int i = 0; i < 18; i++)
			EXPECT_EQ(number(i), expected[i]) << i;

		mem.Put<u32>(header, 5);
		EXPECT_TRUE(PicturesOf(d.game, mem).empty()) << "more points than there is room for";
	}
}

TEST(GamePanelArt, SonsOfLibertysIcons)
{
	// A pack with the M9 in 8 bits and the rations in 4, as the game sends it to the GS: one page wide.
	const auto gs = std::make_unique<GSLocalMemory>();
	constexpr u32 base = 0x2000, small = base + 0x40, colours = base + 0x60, pages = 4;
	for (int y = 0; y < 48; y++)
	{
		for (int x = 0; x < 100; x++)
		{
			gs->WritePixel8(x, y, IndexAt(x, y, 8), base, 2);
			gs->WritePixel4(x, y, IndexAt(x, y, 4), small, 2);
		}
	}
	for (int i = 0; i < 256; i++)
		gs->WritePixel32(PaletteX(i, 8), PaletteY(i, 8), GsColour(i), colours, 1);
	constexpr u32 pack = 0x00920000, header = 0x00921000, records = 0x00922000, image = 0x00930000;
	for (const Disc2& d : DISCS)
	{
		SCOPED_TRACE(static_cast<int>(d.game));
		GuestMemory mem = Playing(d);
		for (u32 i = 0; i < pages * 2048; i++)
			mem.Put<u32>(image + i * 4, gs->ReadPixel32(i % 64, i / 64, base, 1));
		mem.Put<u32>(d.packs, 2);
		mem.Put<u32>(d.first_pack, pack + 0x800);
		mem.Put<u32>(d.first_pack + 4, pack);
		mem.Put<u32>(pack + 0x328, 0x899c71);
		mem.Put<u32>(pack + 0x334, header);
		mem.Put<u32>(pack + 0x338, records);
		mem.Put<u32>(pack + 0x33c, image);
		mem.Put<u32>(pack + 0x348, pages * 8192);
		mem.Put<u32>(header + 0x10, 3);
		const auto record = [&](u32 i, u32 name, int x, int y, int width, int height, u32 block, u32 format, u32 csa) {
			const u32 at = records + i * 0xa0;
			mem.Put(at, (x + .5f) / 128);
			mem.Put(at + 4, (y + .5f) / 64);
			mem.Put(at + 8, (width - 1) / 128.0f);
			mem.Put(at + 12, (height - 1) / 64.0f);
			mem.Put<u32>(at + 0x10, name);
			mem.Put<u64>(at + 0x50, block | u64(2) << 14 | u64(format) << 20 | u64(7) << 26 | u64(6) << 30 | u64(colours) << 37 | u64(csa) << 56);
		};
		record(0, 0x123456, 0, 0, 10, 10, base, 0x13, 0);
		record(1, 0x0d5c59, 8, 4, 72, 40, base, 0x13, 0);
		record(2, 0x6ca7fe, 0, 0, 100, 48, small, 0x14, 1);
		std::vector<Picture> pictures = PicturesOf(d.game, mem);
		ASSERT_EQ(pictures.size(), 1u);
		const Picture& gear = pictures[0];
		EXPECT_EQ(gear.name, "gear");
		EXPECT_EQ(gear.width, 800);
		EXPECT_EQ(gear.height, 9 * 48);
		const auto pixel = [&](int cell, int x, int y) { return gear.pixels[(cell / 8 * 48 + y) * gear.width + cell % 8 * 100 + x]; };
		for (int y = 0; y < 48; y++)
		{
			for (int x = 0; x < 100; x++)
			{
				const bool inside = x >= 14 && x < 86 && y >= 4 && y < 44;
				ASSERT_EQ(pixel(1, x, y), inside ? ArgbColour(IndexAt(x - 14 + 8, y - 4 + 4, 8)) : 0) << x << "," << y;
				ASSERT_EQ(pixel(28, x, y), ArgbColour(16 + IndexAt(x, y, 4))) << x << "," << y;
				ASSERT_EQ(pixel(2, x, y), 0u);
			}
		}

		// What does not hold together is no picture.
		const auto refused = [&](u32 address, auto value, const char* what) {
			GuestMemory bad = mem;
			bad.Put(address, value);
			EXPECT_TRUE(PicturesOf(d.game, bad).empty()) << what;
		};
		refused(pack + 0x328, u32(1), "another pack");
		refused(pack + 0x348, u32(8192), "a pack that is too short");
		refused(pack + 0x348, u32(0x7fffffff), "a pack that is too long");
		refused(pack + 0x33c, u32(0x1ffc000), "a pack that leaves memory");
		refused(pack + 0x338, u32(0), "a pack without records");
		refused(records + 0xa0, NOT_A_NUMBER, "a picture without a place");
		refused(records + 0xa0 + 8, 1.0f, "a picture that is larger than its cell");
	}
}

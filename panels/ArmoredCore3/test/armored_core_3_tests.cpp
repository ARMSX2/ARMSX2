// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Armored Core 3's panel.

#include "panels/ArmoredCore3/Layout.h"
#include "GamePanelTestSupport.h"

#include <bit>
#include <string>
#include <string_view>
#include <utility>

using namespace GamePanelTest;

namespace
{
	constexpr u32 PARTS = 0x005b5000;
	constexpr u32 GUN_RECORD = 0x5080f0; // of the left arm

	constexpr u32 WeaponRecord(u32 index)
	{
		return 0x4f5960 + index * 0x80;
	}

	/// Fits a part with this kind and weapon number to one of the machine's places.
	u32 FitPart(GuestMemory& mem, u32 place, std::string_view kind, u16 number)
	{
		const u32 part = PARTS + place * 0x200;
		for (u32 i = 0; i < 18; i++)
		{
			mem.Put<char>(part + i, 'N'); // the name
			mem.Put<char>(part + 18 + i, i < kind.size() ? kind[i] : ' ');
		}
		mem.Put<u16>(part + 0x104, number);
		mem.Put<u32>(0x4f5818 + place * 4, part);
		return part;
	}

	void PutWeapon(GuestMemory& mem, u32 record, u8 mount, u32 number, u16 left, u16 most)
	{
		mem.Put<u32>(record, number);
		mem.Put<u8>(record + 6, mount);
		mem.Put<u16>(record + 0x18, left);
		mem.Put<u16>(record + 0x1a, most);
	}

	// A machine without any weapon.
	GuestMemory ArmoredCore3Unarmed()
	{
		GuestMemory mem;
		mem.Put<u32>(0x4b8238, 1);
		mem.Put<u32>(0x4b823c, 8123);
		mem.Put<u32>(0x4b824c, 310);
		mem.Put<u32>(0x4b826c, 15000);
		mem.Put<u32>(0x4f5bf0, 40000);
		mem.Put(0x4b8264, -1.0f);
		for (u32 i = 0; i < 4; i++)
			mem.Put<u8>(WeaponRecord(i) + 6, 5);
		mem.Put<u8>(0x4f5be2, 4); // nothing on the left arm
		return mem;
	}

	// A gun on the right arm, a launcher on the right of the back, in hand, and a blade.
	GuestMemory ArmoredCore3Playing()
	{
		GuestMemory mem = ArmoredCore3Unarmed();
		FitPart(mem, 13, "TEST GUN", 11);
		PutWeapon(mem, WeaponRecord(0), 0, 11, 180, 200);
		FitPart(mem, 11, "TEST LAUNCHER", 37);
		PutWeapon(mem, WeaponRecord(2), 2, 37, 24, 30);
		FitPart(mem, 10, "RADAR", 0);
		FitPart(mem, 12, "TEST BLADE", 0);
		mem.Put<u8>(0x4f5be2, 0);
		mem.Put<u8>(0x4f50bd, 2);
		return mem;
	}

	struct ReadWeapon
	{
		u32 left, most;
		Mount mount;
		std::string kind;

		bool operator==(const ReadWeapon&) const = default;
	};

	std::vector<ReadWeapon> WeaponsOf(const Frame& f)
	{
		std::vector<ReadWeapon> list;
		for (s32 i = 0; i < f[Weapons]; i++)
		{
			const s32* w = &f[Points + i * WEAPON_SIZE];
			ReadWeapon weapon{u32(w[0]) >> 16, u32(w[0]) & 0xffff, static_cast<Mount>(w[1]), {}};
			for (u32 c = 0; c < 16; c++)
				weapon.kind += static_cast<char>(u32(w[2 + c / 4]) >> (c % 4 * 8));
			weapon.kind.resize(weapon.kind.find_last_not_of(' ') + 1);
			list.push_back(std::move(weapon));
		}
		return list;
	}
} // namespace

TEST(GamePanels, ArmoredCore3)
{
	const GuestMemory good = ArmoredCore3Playing();
	const Frame f = good.Read(Game::ArmoredCore3);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 8123);
	EXPECT_EQ(f[Heat], 310);
	EXPECT_EQ(f[Energy], 38); // 37.5 rounded
	EXPECT_EQ(f[Charging], 1);
	// The radar is on the back like a weapon, but has no record.
	const std::vector<ReadWeapon> expected = {{180, 200, Mount::RightArm, "TEST GUN"},
		{24, 30, Mount::RightBack, "TEST LAUNCHER"}, {0, 0, Mount::LeftArm, "TEST BLADE"}};
	EXPECT_EQ(WeaponsOf(f), expected);
	EXPECT_EQ(f[Selected], 1);

	const Game game = Game::ArmoredCore3;
	ExpectRejected<u8>(good, game, 0x4b8238, 2, "no such layout");
	ExpectRejected<u8>(good, game, 0x4b8239, 4, "no such dial");
	ExpectRejected<u16>(good, game, 0x4b823a, 0x4000, "the machine is out of play");
	ExpectRejected<u32>(good, game, 0x4b823c, 0, "no armour left");
	ExpectRejected<u32>(good, game, 0x4b823c, 100000, "armour too high");
	ExpectRejected<u32>(good, game, 0x4b824c, 10000, "heat too high");
	ExpectRejected<u32>(good, game, 0x4f5bf0, 0, "no generator");
	ExpectRejected<u32>(good, game, 0x4f5bf0, 1000001, "generator too large");
	ExpectRejected<u32>(good, game, 0x4b826c, 40001, "more charge than fits");
}

TEST(GamePanels, ArmoredCore3HasGaugesWithEveryCoreAndRadarAndInEveryStateOfPlay)
{
	GuestMemory mem = ArmoredCore3Playing();
	Frame expected = mem.Read(Game::ArmoredCore3);
	ASSERT_EQ(expected[Valid], 1);
	for (const u8 layout : {0, 1})
	{
		for (u8 dial = 0; dial < 4; dial++)
		{
			for (const u16 state : {0x0000, 0x0004, 0x0008, 0x8000, 0xbfff})
			{
				mem.Put<u8>(0x4b8238, layout);
				mem.Put<u8>(0x4b8239, dial);
				mem.Put<u16>(0x4b823a, state);
				expected[Dial] = dial;
				EXPECT_EQ(mem.Read(Game::ArmoredCore3), expected) << int(layout) << " " << int(dial) << " " << state;
			}
		}
	}
}

TEST(GamePanels, ArmoredCore3FindsAWeaponOnEveryMount)
{
	GuestMemory mem = ArmoredCore3Unarmed();
	Frame f = mem.Read(Game::ArmoredCore3);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Weapons], 0);
	EXPECT_EQ(f[Selected], -1);

	const u32 places[] = {13, 10, 11, 8};
	for (s32 i = 0; i < 4; i++)
	{
		PutWeapon(mem, WeaponRecord(i), i, 40 + i, i, 9999);
		FitPart(mem, places[i], "SIXTEEN LETTERS " + std::to_string(i), 40 + i);
		EXPECT_EQ(mem.Read(Game::ArmoredCore3)[Weapons], i) << "a kind of 17 letters is no weapon's";
		FitPart(mem, places[i], "FIFTEEN LETTERS" + std::to_string(i), 40 + i);
	}
	const u32 left_arm = FitPart(mem, 12, "LEFT GUN", 0);
	mem.Put<u8>(left_arm + 0x101, 50);
	mem.Put<u8>(0x4f5be2, 3);
	PutWeapon(mem, GUN_RECORD, 5, 50, 7, 8);
	f = mem.Read(Game::ArmoredCore3);
	const std::vector<ReadWeapon> expected = {{0, 9999, Mount::RightArm, "FIFTEEN LETTERS0"},
		{1, 9999, Mount::LeftBack, "FIFTEEN LETTERS1"}, {2, 9999, Mount::RightBack, "FIFTEEN LETTERS2"},
		{3, 9999, Mount::Inside, "FIFTEEN LETTERS3"}, {7, 8, Mount::LeftArm, "LEFT GUN"}};
	EXPECT_EQ(WeaponsOf(f), expected);
	EXPECT_EQ(f[Selected], 0);
}

TEST(GamePanels, ArmoredCore3FindsWeaponsThatTakeTwoMounts)
{
	GuestMemory mem = ArmoredCore3Unarmed();
	mem.Put<u8>(FitPart(mem, 2, "WEAPON ARMS", 0) + 0x11c, 60);
	PutWeapon(mem, WeaponRecord(0), 6, 60, 5, 48);
	FitPart(mem, 10, "TEST PAIR", 61);
	PutWeapon(mem, WeaponRecord(1), 4, 61, 6, 32);
	FitPart(mem, 11, "TEST PAIR", 61);
	PutWeapon(mem, WeaponRecord(2), 5, 61, 6, 32); // its other half
	mem.Put<u8>(0x4f50bd, 1);
	const Frame f = mem.Read(Game::ArmoredCore3);
	const std::vector<ReadWeapon> expected = {
		{5, 48, Mount::BothArms, "WEAPON ARMS"}, {6, 32, Mount::BothBacks, "TEST PAIR"}};
	EXPECT_EQ(WeaponsOf(f), expected);
	EXPECT_EQ(f[Selected], 1);
}

TEST(GamePanels, ArmoredCore3LeavesOutAWeaponThatDoesNotHoldTogether)
{
	const GuestMemory good = ArmoredCore3Playing();
	const auto left_out = [&](u32 addr, auto value, const char* what) {
		GuestMemory mem = good;
		mem.Put(addr, value);
		const Frame f = mem.Read(Game::ArmoredCore3);
		const std::vector<ReadWeapon> rest = {
			{180, 200, Mount::RightArm, "TEST GUN"}, {0, 0, Mount::LeftArm, "TEST BLADE"}};
		EXPECT_EQ(f[Valid], 1) << what;
		EXPECT_EQ(WeaponsOf(f), rest) << what;
		EXPECT_EQ(f[Selected], -1) << what;
	};
	const u32 record = WeaponRecord(2), part = PARTS + 11 * 0x200;
	left_out(record + 6, u8(5), "no weapon");
	left_out(record + 6, u8(7), "no such mount");
	left_out(record + 6, u8(1), "the mount of another part");
	left_out(record, u32(38), "another weapon than the part's");
	left_out(record + 0x18, u16(31), "more rounds than fit");
	left_out(record + 0x1a, u16(0), "no rounds at all");
	left_out(record + 0x1a, u16(10000), "too many rounds");
	left_out(0x4f5818 + 11 * 4, u32(0), "no part");
	left_out(0x4f5818 + 11 * 4, u32(0x01fffff0), "a part outside memory");
	left_out(part + 18, ' ', "a part without a kind");
	left_out(part + 20, '\0', "a kind that is not text");

	// The same for the left arm.
	const auto unarmed = [&](GuestMemory mem, const char* what) {
		EXPECT_EQ(mem.Read(Game::ArmoredCore3)[Weapons], 2) << what;
	};
	GuestMemory mem = good;
	mem.Put<u8>(0x4f5be2, 4);
	unarmed(mem, "dropped");
	mem.Put<u8>(0x4f5be2, 3);
	unarmed(mem, "a gun without a record");
	PutWeapon(mem, GUN_RECORD, 5, 9, 7, 8);
	unarmed(mem, "another gun than the part");
}

namespace
{
	constexpr u32 MARKS = 0x6ebce0, MARK_COUNT = 0x6f1d60;

	/// Adds a mark to the game's list, at a place that it has already turned: the game's numbers get larger to the left, down and
	/// behind.
	void PutMark(GuestMemory& mem, u32 kind, float left, float lower, float behind)
	{
		u32 count;
		std::memcpy(&count, &mem.Bytes()[MARK_COUNT], sizeof(count));
		const u32 at = MARKS + count * 0x30;
		mem.Put<u32>(at + 0x10, kind);
		mem.Put(at + 0x20, left);
		mem.Put(at + 0x24, lower);
		mem.Put(at + 0x28, behind);
		mem.Put<u32>(MARK_COUNT, count + 1);
	}

	/// A radar that reaches 500, and a player who looks to the east.
	GuestMemory ArmoredCore3WithRadar()
	{
		GuestMemory mem = ArmoredCore3Playing();
		mem.Put<u8>(0x4b8239, 2);
		mem.Put(0x4f5864, 600.0f);
		mem.Put(0x4f5d48, 500.0f);
		mem.Put(0x4f5104, 1.570796f);
		mem.Put(0x4f50f0, 100.0f);
		mem.Put(0x4f50f8, -50.0f);
		const float corners[] = {300, 0, 200, 1, -300, 0, -20000, 1, 600, 0, 450, 1, -600, 0, -20000, 1};
		for (u32 i = 0; i < std::size(corners); i++)
			mem.Put(0x5b0970 + i * 4, corners[i]);
		PutMark(mem, 2, 50, 0, -100);
		PutMark(mem, 0, -250, 62.5f, 125);
		PutMark(mem, 0, 0, -300, 500);
		PutMark(mem, 1, 499, -12.5f, 0);
		return mem;
	}

	struct ReadMark
	{
		s32 right, ahead;
		RadarMark kind;
		s32 lower;

		bool operator==(const ReadMark&) const = default;
	};

	u32 BordersAt(const Frame& f) { return Points + f[Weapons] * WEAPON_SIZE; }

	std::vector<ReadMark> MarksOf(const Frame& f)
	{
		std::vector<ReadMark> list;
		for (s32 i = 0; i < f[Nearby]; i++)
		{
			const s32 bits = f[BordersAt(f) + RADAR_BORDERS + i];
			list.push_back({bits >> 21, s32(u32(bits) << 11) >> 21, static_cast<RadarMark>(u32(bits) >> 8 & 3), s8(bits)});
		}
		return list;
	}

	void ExpectBorders(const Frame& f, std::array<s32, RADAR_BORDERS * 2> sides, const char* what)
	{
		for (u32 i = 0; i < RADAR_BORDERS; i++)
		{
			EXPECT_EQ(PointX(f[BordersAt(f) + i]), sides[i * 2]) << what << i;
			EXPECT_EQ(PointY(f[BordersAt(f) + i]), sides[i * 2 + 1]) << what << i;
		}
	}
} // namespace

TEST(GamePanels, ArmoredCore3HasTheRadarOfItsCockpit)
{
	const GuestMemory mem = ArmoredCore3WithRadar();
	const Frame f = mem.Read(Game::ArmoredCore3);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(WeaponsOf(f).size(), 3u);
	EXPECT_EQ(f[Dial], 2);
	EXPECT_EQ(f[Radar], 1);
	EXPECT_EQ(f[Facing], 900);
	ExpectBorders(f, {-400, 800, -500, RADAR_FAR, -1000, 1400, -1000, RADAR_FAR}, "");
	const std::vector<ReadMark> expected = {{-100, 200, RadarMark::Friend, 0}, {500, -250, RadarMark::Foe, 64},
		{0, -1000, RadarMark::Foe, -127}, {-998, 0, RadarMark::Missile, -13}};
	EXPECT_EQ(MarksOf(f), expected);

	// It faces the other way round, also after more than one turn.
	GuestMemory turned = mem;
	turned.Put(0x4f5104, -0.5f);
	EXPECT_EQ(turned.Read(Game::ArmoredCore3)[Facing], 3314);
	turned.Put(0x4f5104, 0.0f);
	EXPECT_EQ(turned.Read(Game::ArmoredCore3)[Facing], 0);
}

TEST(GamePanels, ArmoredCore3ShowsNoMoreThanItsOwnRadar)
{
	const GuestMemory good = ArmoredCore3WithRadar();
	const auto read = [&](u32 address, auto value) {
		GuestMemory mem = good;
		mem.Put(address, value);
		const Frame f = mem.Read(Game::ArmoredCore3);
		EXPECT_EQ(f[Valid], 1) << std::hex << address;
		EXPECT_EQ(f[Weapons], 3) << std::hex << address;
		return f;
	};
	constexpr float huge = std::numeric_limits<float>::infinity();
	for (const float none : {0.0f, -1.0f, NOT_A_NUMBER})
	{
		const Frame f = read(0x4f5864, none);
		EXPECT_EQ(f[Radar], 0) << "no radar is fitted";
		EXPECT_EQ(f[Nearby], 0);
		EXPECT_EQ(f[Dial], 2) << "the empty dial stays";
	}
	for (const float heading : {huge, NOT_A_NUMBER, 1e9f})
		EXPECT_EQ(read(0x4f5104, heading)[Radar], 0);
	for (const float jammed : {0.0f, -0.0f, -500.0f, NOT_A_NUMBER})
	{
		const Frame f = read(0x4f5d48, jammed);
		EXPECT_EQ(f[Radar], 1) << "the letters stay";
		EXPECT_EQ(f[Nearby], 0) << jammed;
	}
	const Frame jammed = read(0x4f5d48, 0.0f);
	ExpectBorders(jammed, {-RADAR_FAR, RADAR_FAR, -RADAR_FAR, RADAR_FAR, -RADAR_FAR, RADAR_FAR, -RADAR_FAR, RADAR_FAR}, "none in reach ");
	const Frame nowhere = read(0x4f50f0, NOT_A_NUMBER);
	EXPECT_EQ(nowhere[Nearby], 4) << "the marks do not go by his place";
	ExpectBorders(nowhere, {RADAR_FAR, RADAR_FAR, -500, RADAR_FAR, RADAR_FAR, RADAR_FAR, -1000, RADAR_FAR}, "no place to the east ");

	// One bad mark is left out, and a count that cannot be leaves out all of them.
	EXPECT_EQ(read(MARK_COUNT, u32(2))[Nearby], 2);
	EXPECT_EQ(read(MARK_COUNT, u32(0))[Nearby], 0);
	EXPECT_EQ(read(MARK_COUNT, u32(128))[Nearby], 0);
	EXPECT_EQ(read(MARK_COUNT, ~0u)[Nearby], 0);
	const std::vector<ReadMark> all = MarksOf(good.Read(Game::ArmoredCore3));
	const auto left_out = [&](u32 address, auto value) {
		std::vector<ReadMark> rest = all;
		rest.erase(rest.begin() + 1);
		EXPECT_EQ(MarksOf(read(MARKS + 0x30 + address, value)), rest) << std::hex << address;
	};
	left_out(0x10, u32(3));
	left_out(0x10, ~0u);
	left_out(0x20, 490.0f); // and 125 behind him
	for (const float bad : {NOT_A_NUMBER, huge, -huge, 1e30f})
	{
		left_out(0x20, bad);
		left_out(0x24, bad);
		left_out(0x28, bad);
	}
}

TEST(GamePanels, ArmoredCore3LeavesOutTheFarthestMarksWhenThereAreTooMany)
{
	GuestMemory mem = ArmoredCore3WithRadar();
	mem.Put<u32>(MARK_COUNT, 0);
	for (u32 i = 0; i < 127; i++)
		PutMark(mem, 0, 0, 0, i % 2 ? i * 2.0f : 500.0f - i);
	const Frame f = mem.Read(Game::ArmoredCore3);
	ASSERT_EQ(f[Weapons], 3);
	ASSERT_EQ(u32(f[Nearby]), POINT_COUNT - 3 * WEAPON_SIZE - RADAR_BORDERS);
	const std::vector<ReadMark> marks = MarksOf(f);
	for (u32 i = 0; i < marks.size(); i++)
		EXPECT_EQ(marks[i].ahead, -s32(i * 2 + 1) * 4) << "in the game's order";
}

namespace
{
	constexpr u32 HEALTH = Bit(Item::Health), HEAT = Bit(Item::Heat), ENERGY = Bit(Item::Energy), WEAPONS = Bit(Item::Weapon) | Bit(Item::Ammunition),
				  MAP = Bit(Item::Map);

	struct CockpitWord
	{
		u32 items;
		u32 address, in_play, hidden;
	};

	constexpr CockpitWord RadarWord(u32 address, float in_play, float hidden)
	{
		return {MAP, address, std::bit_cast<u32>(in_play), std::bit_cast<u32>(hidden)};
	}

	/// Both layouts of the cockpit for one player. The commands are for a picture, a number, and a bar.
	constexpr CockpitWord COCKPIT[] = {{HEALTH, 0x4b67e8, 2, 15}, {HEALTH, 0x4b67f8, 2, 15}, {HEALTH, 0x4b6f58, 2, 15},
		{HEALTH, 0x4b6e30, 7, 0x640001}, {HEALTH, 0x4b7580, 7, 0x640001}, {HEAT, 0x4b6808, 2, 15},
		{HEAT, 0x4b6818, 2, 15}, {HEAT, 0x4b6828, 2, 15}, {HEAT, 0x4b6838, 2, 15}, {HEAT, 0x4b6848, 2, 15},
		{HEAT, 0x4b6f68, 2, 15}, {HEAT, 0x4b6f78, 2, 15}, {HEAT, 0x4b6f88, 2, 15}, {HEAT, 0x4b6f98, 2, 15},
		{HEAT, 0x4b6e80, 11, 0x640001}, {HEAT, 0x4b75d0, 11, 0x640001}, {HEAT, 0x4b6e88, 14, 15},
		{HEAT, 0x4b75d8, 14, 15}, {ENERGY, 0x4b6858, 2, 15}, {ENERGY, 0x4b6868, 2, 15}, {ENERGY, 0x4b6fa8, 2, 15},
		{ENERGY, 0x4b6fb8, 2, 15}, {ENERGY, 0x4b6fc8, 2, 15}, {ENERGY, 0x4b6f28, 13, 15}, {ENERGY, 0x4b7670, 13, 15},
		{WEAPONS, 0x5f0628, 0x643425, 0x643400}, {WEAPONS, 0x5f0630, 0x3a, 0},
		{WEAPONS, 0x5f0638, 0x643425, 0x643400}, {WEAPONS, 0x5f0620, 0x34, 0}, {WEAPONS, 0x5dad7c, 0x80, 0},
		{MAP, 0x4b6884, 0x6c0088, 0x5a0028}, {MAP, 0x4b6fe8, 2, 15}, {MAP, 0x4b6ff8, 2, 15}, RadarWord(0x5db498, 43.5f, 0.5f),
		RadarWord(0x5db49c, 175.5f, 89.5f), RadarWord(0x5db4a8, 87.5f, 44.5f), RadarWord(0x5db4ac, 175.5f, 89.5f),
		RadarWord(0x5db4b8, 131.5f, 88.5f), RadarWord(0x5db4bc, 175.5f, 89.5f), RadarWord(0x5db4c8, 175.5f, 132.5f),
		RadarWord(0x5db4cc, 175.5f, 89.5f), RadarWord(0x5db518, 50, 1000), RadarWord(0x5db520, -50, -1000),
		RadarWord(0x5db538, -50, -1000), RadarWord(0x5db540, 50, 1000), RadarWord(0x4b840c, 128, 0), RadarWord(0x4b841c, 128, 0),
		RadarWord(0x4b842c, 128, 0), RadarWord(0x4b843c, 128, 0), RadarWord(0x4b844c, 128, 0), RadarWord(0x5edfdc, 0.1f, 1000)};

	GuestMemory ArmoredCore3Cockpit(u32 without)
	{
		GuestMemory mem = ArmoredCore3WithRadar();
		mem.Put<u32>(0x5f2380, 1);
		mem.Put<u32>(0x4b8180, 0x4b67d0);
		mem.Put<u32>(0x4b8184, 0x4b6f40);
		mem.Put<u32>(0x4b8188, 0x4b7688);
		for (const CockpitWord& word : COCKPIT)
			mem.Put(word.address, without & word.items ? word.hidden : word.in_play);
		return mem;
	}
} // namespace

TEST(GamePanels, ArmoredCore3sGaugesLeaveTheCockpit)
{
	constexpr Game game = Game::ArmoredCore3;
	constexpr u32 all = HEALTH | HEAT | ENERGY | WEAPONS | MAP;
	GuestMemory mem = ArmoredCore3Cockpit(0);
	ExpectTheReaderDoesNotNotice(game, mem.Bytes());
	OwnDisplay display;
	for (const u32 items : {HEALTH, HEAT, ENERGY, WEAPONS, MAP, all})
	{
		EXPECT_TRUE(display.Update(game, mem.Bytes(), items, false));
		EXPECT_EQ(mem.Bytes(), ArmoredCore3Cockpit(items).Bytes()) << items;
	}
	mem.Put<u32>(0x5f2380, 0); // the other layout has them off already
	EXPECT_FALSE(display.Update(game, mem.Bytes(), all, false));

	// With two players everything is back, also when another run of the game took it off.
	mem.Put<u32>(0x5f2380, 2);
	GuestMemory expected = ArmoredCore3Cockpit(0);
	expected.Put<u32>(0x5f2380, 2);
	EXPECT_TRUE(OwnDisplay().Update(game, mem.Bytes(), all, false));
	EXPECT_EQ(mem.Bytes(), expected.Bytes());
}

TEST(GamePanels, ArmoredCore3KeepsTheWeaponsWhereAnotherMachineHasThemToo)
{
	constexpr Game game = Game::ArmoredCore3;
	constexpr u32 all = HEALTH | HEAT | ENERGY | WEAPONS | MAP;
	for (u32 mode = 0; mode < 9; mode++)
	{
		GuestMemory mem = ArmoredCore3Cockpit(0), expected = ArmoredCore3Cockpit(mode >= 2 && mode <= 6 ? all & ~WEAPONS : all);
		mem.Put<u32>(0x5b56ac, 0x0100 | mode);
		expected.Put<u32>(0x5b56ac, 0x0100 | mode);
		EXPECT_TRUE(OwnDisplay().Update(game, mem.Bytes(), all, false));
		EXPECT_EQ(mem.Bytes(), expected.Bytes()) << mode;
	}

	// The names and the rounds go only together.
	GuestMemory mem = ArmoredCore3Cockpit(0);
	EXPECT_FALSE(OwnDisplay().Update(game, mem.Bytes(), Bit(Item::Ammunition), false));
	EXPECT_FALSE(OwnDisplay().Update(game, mem.Bytes(), Bit(Item::Weapon), false));
}

TEST(GamePanels, ArmoredCore3sGaugesComeBackWithoutTheirList)
{
	ExpectItemsComeBackWithout(Game::ArmoredCore3, ArmoredCore3Cockpit(0).Bytes(), 0x4b8180, 0);
}

TEST(GamePanels, ArmoredCore3sDisplayIsLeftAloneWhenItLooksDifferent)
{
	const auto expect_untouched = [](u32 address, u32 value) {
		GuestMemory mem = ArmoredCore3Cockpit(0);
		mem.Put(address, value);
		const std::vector<u8> before = mem.Bytes();
		EXPECT_FALSE(OwnDisplay().Update(Game::ArmoredCore3, mem.Bytes(), ~0u, false)) << std::hex << address;
		EXPECT_EQ(mem.Bytes(), before);
	};
	for (const CockpitWord& word : COCKPIT)
		expect_untouched(word.address, 1);
	for (const u32 list : {0x4b8180u, 0x4b8184u, 0x4b8188u})
		expect_untouched(list, 0x4b67d4);
}

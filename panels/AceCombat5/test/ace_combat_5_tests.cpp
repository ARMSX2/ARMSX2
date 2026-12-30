// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Ace Combat 5's panel.

#include "panels/AceCombat5/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <cmath>
#include <numbers>
#include <string>
#include <string_view>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::AceCombat5;
	constexpr float PI = std::numbers::pi_v<float>;

	constexpr u32 SYSTEM = 0x005c0000, STATE = 0x005d0000, MISSION = 0x00900000, PILOT = 0x01000000, DISPLAY = PILOT + 0x1230;
	constexpr u32 LIST = 0x01100000, SQUADRONS = 0x01110000, MEMBERS = 0x01120000, WEAPONS = 0x01200000, TYPES = 0x01300000, PARTS = 0x01310000;
	constexpr u32 HIDDEN_ROWS = 0x01320000, PICTURES = 0x01330000, OWN_RECORD = 0x01340000, RINGS = 0x01350000;

	constexpr u32 SquadronAt(u32 index) { return SQUADRONS + index * 0x140; }
	constexpr u32 MemberAt(u32 squadron, u32 index = 0) { return MEMBERS + squadron * 0x10000 + index * 0x410; }
	constexpr u32 TypeAt(u32 squadron) { return TYPES + squadron * 0x100; }
	constexpr u32 PartAt(u32 squadron) { return PARTS + squadron * 0x100; }

	/// Adds a squadron of one kind of machine, which stand at the origin and look to the north.
	void PutSquadron(GuestMemory& mem, u32 index, u8 side, std::string_view name, u8 health, u32 count = 1)
	{
		mem.Put<u8>(LIST + 0x20, static_cast<u8>(index + 1));
		mem.Put<u32>(SquadronAt(index) + 0xe4, MemberAt(index));
		mem.Put<u32>(SquadronAt(index) + 0xe8, count);
		mem.Put<u32>(SquadronAt(index) + 0xf0, 7);
		mem.Put<u8>(SquadronAt(index) + 0x115, side);
		const u32 type_link = TypeAt(index) + 0x80, part_link = PartAt(index) + 0x80;
		for (u32 i = 0; i < name.size(); i++)
			mem.Put<char>(TypeAt(index) + i, name[i]);
		mem.Put<u16>(TypeAt(index) + 0x60, 0x2c);
		mem.Put<u8>(TypeAt(index) + 0x62, health);
		mem.Put<u32>(type_link, TypeAt(index));
		mem.Put<u32>(part_link, PartAt(index));
		for (u32 i = 0; i < count; i++)
		{
			const u32 member = MemberAt(index, i);
			mem.Put<u32>(member + 0x160, type_link);
			mem.Put<u32>(member + 0x164, part_link);
			mem.Put<u32>(member + 0x198, 3);
			mem.Put<u32>(member + 0x2a4, member);
			mem.Put<s16>(member + 0x31c, health);
		}
	}

	void PutAt(GuestMemory& mem, u32 member, float east, float north, float heading = 0)
	{
		mem.Put(member + 0x1f0, east);
		mem.Put(member + 0x1f8, -north);
		mem.Put(member + 0x204, -heading * PI / 180);
	}

	/// He flies to the east, 10 000 units to the east of the origin and 20 000 to the north, with a wingman, two foes and a
	/// friend. The radar reaches 7600, so 10 units are a tenth of a pixel.
	GuestMemory AceCombat5Flying()
	{
		GuestMemory mem;
		mem.Put<u32>(0x4432ac, SYSTEM);
		mem.Put<u32>(SYSTEM + 0x4c60, STATE);
		mem.Put<u32>(SYSTEM + 0x4c74, MISSION);
		mem.Put<u32>(STATE, 0x3c7f88);
		mem.Put<u8>(STATE + 8, 1);
		mem.Put<u8>(STATE + 9, 0x12);
		mem.Put<u8>(MISSION + 0x9c0f7, 1);
		mem.Put<u32>(MISSION + 0x9be2c, PILOT);
		mem.Put<u32>(PILOT + 0x1acc, WEAPONS);
		mem.Put<u32>(PILOT + 0x1adc, LIST);
		mem.Put<u32>(LIST, SQUADRONS);
		PutSquadron(mem, 0, 0, "UNKNOWN", 120, 2);
		PutSquadron(mem, 1, 4, "TEST-1", 50, 2);
		PutSquadron(mem, 2, 1, "TEST-2", 60);

		mem.Put<u32>(DISPLAY + 0x454, MemberAt(0));
		mem.Put(DISPLAY + 0x14, 83.456f);
		mem.Put(DISPLAY + 0x90, 1.0f);
		mem.Put(DISPLAY + 0x94, 0.255f);
		mem.Put(DISPLAY + 0xa0, 10000.0f);
		mem.Put(DISPLAY + 0xa4, 10240.0f);
		mem.Put(DISPLAY + 0xa8, -20000.0f);
		mem.Put(DISPLAY + 0xbc, -PI / 2);
		mem.Put(DISPLAY + 0xc4, 1300.0f);
		mem.Put<s16>(DISPLAY + 0x11c, 10000);
		mem.Put<u8>(DISPLAY + 0x11e, 66);
		mem.Put<u8>(DISPLAY + 0x11f, 8);
		mem.Put<u8>(DISPLAY + 0x36c + 0x1d, 0x12);
		mem.Put<u32>(DISPLAY + 0x428, HIDDEN_ROWS);
		mem.Put<u32>(DISPLAY + 0x450, MemberAt(1));
		mem.Put(DISPLAY + 0x47c, 7600.0f);
		mem.Put<u8>(DISPLAY + 0x4d8, 4);
		const std::string_view special = "XMAA";
		for (u32 i = 0; i < special.size(); i++)
			mem.Put<char>(DISPLAY + 0x4e3 + i, special[i]);
		// The mission's area with the margin the game has around it.
		const float area[] = {-100000 - 4096, -50000 - 4096, 60000 + 4096, 90000 + 4096};
		for (u32 i = 0; i < 4; i++)
			mem.Put(DISPLAY + 4 + i * 4, area[i]);

		PutAt(mem, MemberAt(0), 10000, 20000, 90);
		PutAt(mem, MemberAt(0, 1), 9000, 20500, 90);
		PutAt(mem, MemberAt(1), 15000, 19000, 270);
		PutAt(mem, MemberAt(1, 1), 8000, 16000, 180);
		PutAt(mem, MemberAt(2), 10000, 24000, 0);
		mem.Put<s16>(MemberAt(0) + 0x31c, 90);
		mem.Put<u32>(MemberAt(0) + 0x318, 1500);
		mem.Put<u32>(MemberAt(0, 1) + 0x318, 250);
		return mem;
	}

	struct ReadMark
	{
		s32 right, up;
		SkyMark kind;
		u32 turn;
		s32 bits;

		bool operator==(const ReadMark&) const = default;
	};

	void PrintTo(const ReadMark& m, std::ostream* out)
	{
		*out << m.right << "," << m.up << " kind " << static_cast<u32>(m.kind) << " turn " << m.turn << " bits " << m.bits;
	}

	std::vector<ReadMark> MarksOf(const Frame& f)
	{
		std::vector<ReadMark> list;
		for (s32 i = 0; i < f[Nearby]; i++)
		{
			const s32 bits = f[Points + SKY_MARKS + i];
			list.push_back({bits >> 21, s32(u32(bits) << 11) >> 21, static_cast<SkyMark>(u32(bits) >> 7 & 7), u32(bits) >> 3 & 15, bits & 7});
		}
		return list;
	}

	const ReadMark WINGMAN = {-50, -100, SkyMark::Wingman, 0, 0}, CHOSEN = {100, 500, SkyMark::Foe, 8, SKY_CHOSEN},
				   FRIEND = {-400, 0, SkyMark::Friend, 12, 0}, BEHIND = {400, -200, SkyMark::Foe, 4, 0};

	/// What is on the radar when one thing is different.
	template <typename T>
	std::vector<ReadMark> MarksWith(u32 address, T value)
	{
		GuestMemory mem = AceCombat5Flying();
		mem.Put(address, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1) << std::hex << address;
		return MarksOf(f);
	}
} // namespace

TEST(GamePanels, AceCombat5)
{
	const GuestMemory good = AceCombat5Flying();
	const Frame f = good.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 90);
	EXPECT_EQ(f[Capacity], 120);
	EXPECT_EQ(f[East], 10000);
	EXPECT_EQ(f[North], 20000);
	EXPECT_EQ(f[Facing], 90);
	EXPECT_EQ(f[Miles], 1);
	EXPECT_EQ(f[Speed], 621);
	EXPECT_EQ(f[Altitude], 6561);
	EXPECT_EQ(f[TimeLeft], 8345);
	EXPECT_EQ(f[Clip], -1);
	EXPECT_EQ(f[Reserve], 66);
	EXPECT_EQ(f[Special], 8);
	EXPECT_EQ(f[Selected], 0);
	EXPECT_EQ(f[Score], 1750) << "of both planes";
	EXPECT_EQ(f[Arcade], 0);
	EXPECT_EQ(f[Order], static_cast<s32>(WingOrder::Cover) | static_cast<s32>(WingOrder::SpecialWeapons));
	EXPECT_EQ(f[Warnings], 0);
	EXPECT_EQ(f[Reach], 7600);
	EXPECT_EQ(f[MapSide], 0);
	EXPECT_EQ(f[Jammed], 0);
	EXPECT_EQ(f[Rings], 0);
	EXPECT_EQ(f[Points + SKY_NAME], 0x41414d58);
	EXPECT_EQ(f[Points + SKY_NAME + 1], 0);
	EXPECT_EQ(u32(f[Points + SKY_PYLONS]), 0xffff1a64u) << "two pylons, one loaded and one to a quarter";
	EXPECT_EQ(PointX(f[Points + SKY_BORDER]), -11000);
	EXPECT_EQ(PointY(f[Points + SKY_BORDER]), 5000);
	EXPECT_EQ(PointX(f[Points + SKY_BORDER + 1]), -11000);
	EXPECT_EQ(PointY(f[Points + SKY_BORDER + 1]), 3000);
	EXPECT_EQ(MarksOf(f), (std::vector<ReadMark>{WINGMAN, FRIEND, BEHIND, CHOSEN})) << "the nearest first";

	ExpectRejected<u32>(good, GAME, 0x4432ac, 0, "no game yet");
	ExpectRejected<u32>(good, GAME, STATE, 0x3c7f80, "another kind of mode");
	ExpectRejected<u8>(good, GAME, STATE + 8, 0x26, "loading");
	ExpectRejected<u8>(good, GAME, STATE + 9, 0x11, "not flying yet");
	ExpectRejected<u32>(good, GAME, SYSTEM + 0x4c74, 0, "no mission");
	ExpectRejected<u8>(good, GAME, MISSION + 0x9c0f7, 2, "two players");
	ExpectRejected<u32>(good, GAME, MISSION + 0x9be2c, 0, "no player");
	ExpectRejected<u32>(good, GAME, PILOT + 0x1adc, 0, "no squadrons");
	ExpectRejected<u32>(good, GAME, DISPLAY + 0x454, MemberAt(1), "somebody else's display");
	ExpectRejected<u8>(good, GAME, DISPLAY + 0x4da, 4, "a scene without a cockpit");
	ExpectRejected<u32>(good, GAME, MemberAt(0) + 0x198, 2, "he is out");
	ExpectRejected<s16>(good, GAME, MemberAt(0) + 0x31c, 0, "he is hit");
	ExpectRejected<s16>(good, GAME, MemberAt(0) + 0x31c, 121, "more than whole");
	ExpectRejected<u32>(good, GAME, MemberAt(0) + 0x160, 0, "no kind of plane");
	ExpectRejected<float>(good, GAME, MemberAt(0) + 0x1f0, 10600, "the plane is not where the display has it");
	ExpectRejected<float>(good, GAME, DISPLAY + 0x14, -1, "less than no time");
	ExpectRejected<s16>(good, GAME, DISPLAY + 0x11c, -1, "less than no rounds");
	ExpectRejected<u8>(good, GAME, DISPLAY + 0x120, 2, "no such weapon");
	for (const float bad : {NOT_A_NUMBER, std::numeric_limits<float>::infinity(), 1e30f})
	{
		for (const u32 at : {0x14, 0xa0, 0xa4, 0xa8, 0xbc, 0xc4})
			ExpectRejected(good, GAME, DISPLAY + at, bad, "a wild number");
	}
}

TEST(GamePanels, AceCombat5CountsAsItsOwnDisplayDoes)
{
	GuestMemory mem = AceCombat5Flying();
	mem.Put<u32>(SYSTEM, 2); // the option for metric units
	mem.Put(DISPLAY + 0xbc, 0.0f);
	mem.Put<s16>(DISPLAY + 0x11c, 9999);
	mem.Put<u8>(DISPLAY + 0x120, 1);
	mem.Put<u8>(DISPLAY + 0x11f, 3);
	mem.Put<u8>(DISPLAY + 0x126, 6); // the next one is on the third pylon
	mem.Put(DISPLAY + 0x98, 1.0f);
	mem.Put(DISPLAY + 0x9c, 1.0f);
	mem.Put<u32>(DISPLAY + 0x464, 0x00110017);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Miles], 0);
	EXPECT_EQ(f[Speed], 1000);
	EXPECT_EQ(f[Altitude], 2000);
	EXPECT_EQ(f[Facing], 360);
	EXPECT_EQ(f[Clip], 9999);
	EXPECT_EQ(f[Selected], 1);
	EXPECT_EQ(u32(f[Points + SKY_PYLONS]), 0x64640064u) << "with three left the second pylon is empty";
	EXPECT_EQ(f[Warnings], SKY_MISSILE | SKY_WARNING | SKY_CAUTION | SKY_STALL | SKY_PULL_UP);

	mem.Put(DISPLAY + 0xbc, 0.1f);
	EXPECT_EQ(mem.Read(GAME)[Facing], 354) << "to the west of north";
	mem.Put(DISPLAY + 0xbc, -0.52359867f);
	EXPECT_EQ(mem.Read(GAME)[Facing], 29) << "nearly 30";

	// The arcade mode has targets and no orders.
	mem.Put<u8>(DISPLAY + 0x18, 1);
	mem.Put<u8>(DISPLAY + 0x20, 12);
	mem.Put<u32>(MemberAt(0) + 0x170, OWN_RECORD);
	for (u32 i = 0; i < 3; i++)
		mem.Put<u8>(OWN_RECORD + 0x2010 + i, i + 1);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Arcade], 1);
	EXPECT_EQ(f[Downed], 6);
	EXPECT_EQ(f[Targets], 12);
	EXPECT_EQ(f[Order], 0);
}

TEST(GamePanels, AceCombat5HasTheWingmensOrders)
{
	const auto order = [](u8 bits, u8 display = 0) {
		GuestMemory mem = AceCombat5Flying();
		mem.Put<u8>(DISPLAY + 0x36c + 0x1d, bits);
		mem.Put<u8>(DISPLAY + 0x4da, display);
		return mem.Read(GAME)[Order];
	};
	EXPECT_EQ(order(0), 1);
	EXPECT_EQ(order(1), 1);
	EXPECT_EQ(order(2), 2);
	EXPECT_EQ(order(4), 3);
	EXPECT_EQ(order(0x14), 7);
	EXPECT_EQ(order(2, 1), 0) << "a mission without wingmen";
}

TEST(GamePanels, AceCombat5ShowsNoMoreThanItsOwnRadar)
{
	const std::vector<ReadMark> without_chosen = {WINGMAN, FRIEND, BEHIND}, all = {WINGMAN, FRIEND, BEHIND, CHOSEN};
	EXPECT_EQ(MarksWith<u32>(SquadronAt(1) + 0xf0, 5), (std::vector<ReadMark>{WINGMAN, FRIEND})) << "a squadron that comes later";
	EXPECT_EQ(MarksWith<u32>(MemberAt(1) + 0x198, 1), without_chosen) << "shot down";
	EXPECT_EQ(MarksWith<u32>(MemberAt(1) + 0x198, 0x2003), without_chosen);
	EXPECT_EQ(MarksWith<u32>(MemberAt(1) + 0x198, 0x10003), without_chosen) << "hidden";
	EXPECT_EQ(MarksWith<u8>(TypeAt(2) + 0x65, 3), (std::vector<ReadMark>{WINGMAN, BEHIND, CHOSEN})) << "never on a radar";
	EXPECT_EQ(MarksWith<u32>(MemberAt(0, 1) + 0x198, 0x12003), all) << "the player's own are always there";
	// The world is 16 squares wide. All are in the ninth from the west and the eighth from the north.
	EXPECT_EQ(MarksWith<u16>(HIDDEN_ROWS + 7 * 2, 1 << 8), std::vector<ReadMark>{}) << "where the radar sees nothing";
	EXPECT_EQ(MarksWith<u16>(HIDDEN_ROWS + 7 * 2, u16(~(1 << 8))), all);
	EXPECT_EQ(MarksWith<float>(MemberAt(1) + 0x1f0, NOT_A_NUMBER), without_chosen);
	EXPECT_EQ(MarksWith<float>(MemberAt(1) + 0x204, 1e9f), without_chosen);
	EXPECT_EQ(MarksWith<u32>(MemberAt(1) + 0x160, 0), without_chosen) << "of no known type";
	const ReadMark not_chosen = {CHOSEN.right, CHOSEN.up, CHOSEN.kind, CHOSEN.turn, 0};
	EXPECT_EQ(MarksWith<u32>(DISPLAY + 0x450, MemberAt(0, 1)), (std::vector<ReadMark>{WINGMAN, FRIEND, BEHIND, not_chosen})) << "a wingman never is";
	for (const u16 sign : {0x1f6, 0x1f9, 0x1fd})
		EXPECT_EQ(MarksWith<u16>(TypeAt(2) + 0x60, sign), (std::vector<ReadMark>{WINGMAN, BEHIND, CHOSEN})) << "an area or a line";

	// It reaches a little farther to the front than to the side, and not at all as far behind.
	const auto placed = [](float east, float north) {
		GuestMemory mem = AceCombat5Flying();
		PutAt(mem, MemberAt(1), 10000 + east, 20000 + north);
		for (const ReadMark& mark : MarksOf(mem.Read(GAME)))
		{
			if (mark.bits & SKY_CHOSEN)
				return true;
		}
		return false;
	};
	EXPECT_TRUE(placed(8600, 0));
	EXPECT_FALSE(placed(8800, 0));
	EXPECT_TRUE(placed(0, 5800));
	EXPECT_FALSE(placed(0, 6000));
	EXPECT_TRUE(placed(-5400, 0));
	EXPECT_FALSE(placed(-5600, 0));
	EXPECT_FALSE(placed(7500, 5500)) << "in a corner, but too far away";
}

TEST(GamePanels, AceCombat5MissesAPlaneBehindHimThatIsHardToSee)
{
	GuestMemory mem = AceCombat5Flying();
	mem.Put<u8>(TypeAt(1) + 0x6a, 50); // the one behind him is 63 degrees to the side
	EXPECT_EQ(MarksOf(mem.Read(GAME)).size(), 4u);
	mem.Put<u8>(TypeAt(1) + 0x6a, 60);
	EXPECT_EQ(MarksOf(mem.Read(GAME)), (std::vector<ReadMark>{WINGMAN, FRIEND, CHOSEN}));
	mem.Put<u8>(MemberAt(1, 1) + 0x1e1, 1);
	EXPECT_EQ(MarksOf(mem.Read(GAME)).size(), 4u) << "when it has been seen";
}

TEST(GamePanels, AceCombat5TellsItsMarksApart)
{
	const auto chosen = [](u32 address, auto value, u8 side = 4) {
		GuestMemory mem = AceCombat5Flying();
		mem.Put<u8>(SquadronAt(1) + 0x115, side);
		mem.Put(address, value);
		return MarksOf(mem.Read(GAME)).back();
	};
	const auto like = [](SkyMark kind, s32 bits) { return ReadMark{CHOSEN.right, CHOSEN.up, kind, CHOSEN.turn, bits}; };
	const u32 health = MemberAt(1) + 0x31c, type = TypeAt(1), part = PartAt(1), flags = MemberAt(1) + 0x198;
	EXPECT_EQ(chosen(health, s16(49)), like(SkyMark::HurtFoe, SKY_CHOSEN));
	EXPECT_EQ(chosen(health, s16(15)), like(SkyMark::HurtFoe, SKY_CHOSEN)) << "70 percent are gone";
	EXPECT_EQ(chosen(health, s16(14)), like(SkyMark::BrokenFoe, SKY_CHOSEN));
	EXPECT_EQ(chosen(health, s16(-5)), like(SkyMark::BrokenFoe, SKY_CHOSEN));
	EXPECT_EQ(chosen(health, s16(10), 3), like(SkyMark::Wingman, SKY_CHOSEN)) << "somebody who takes no side";
	EXPECT_EQ(chosen(health, s16(10), 2), like(SkyMark::Foe, SKY_CHOSEN)) << "whose damage does not show";
	EXPECT_EQ(chosen(type + 0x65, u8(2)), like(SkyMark::Foe, SKY_CHOSEN | SKY_GROUND));
	EXPECT_EQ(chosen(MemberAt(1) + 0x2a4, u32(0)), like(SkyMark::Foe, SKY_CHOSEN | SKY_GROUND));
	EXPECT_EQ(chosen(part + 0x19, u8(1)), like(SkyMark::Foe, SKY_CHOSEN | SKY_GOAL));
	EXPECT_EQ(chosen(type + 0x71, u8(1)), CHOSEN) << "only in the arcade mode";

	GuestMemory mem = AceCombat5Flying();
	mem.Put<u8>(part + 0x19, 1);
	mem.Put<u32>(flags, 0x1003);
	EXPECT_EQ(MarksOf(mem.Read(GAME)).back(), CHOSEN) << "a target that is done with";
	mem.Put<u8>(DISPLAY + 0x18, 1);
	mem.Put<u8>(type + 0x71, 1);
	EXPECT_EQ(MarksOf(mem.Read(GAME)).back(), like(SkyMark::Foe, SKY_CHOSEN | SKY_GOAL)) << "in the arcade mode";

	// The game puts a frame around some, and there is one without a machine in it.
	mem.Put<u8>(type + 0x67, 0x20);
	mem.Put<s16>(health, 40);
	const auto frame = [](const ReadMark& at, SkyMark colour) { return ReadMark{at.right, at.up, SkyMark::Frame, static_cast<u32>(colour), 0}; };
	EXPECT_EQ(MarksOf(mem.Read(GAME)), (std::vector<ReadMark>{WINGMAN, FRIEND, frame(BEHIND, SkyMark::Foe), BEHIND,
		frame(CHOSEN, SkyMark::HurtFoe), like(SkyMark::HurtFoe, SKY_CHOSEN)}));
	mem.Put<u16>(type + 0x60, 0x1fe);
	EXPECT_EQ(MarksOf(mem.Read(GAME)), (std::vector<ReadMark>{WINGMAN, FRIEND, frame(BEHIND, SkyMark::Wingman), frame(CHOSEN, SkyMark::Wingman)}));
}

TEST(GamePanels, AceCombat5HasTheMissilesOnItsRadar)
{
	GuestMemory mem = AceCombat5Flying();
	mem.Put<u32>(SQUADRONS + 0x140 + 0xf0, 0);
	mem.Put<u32>(SQUADRONS + 0x280 + 0xf0, 0);
	const auto put = [&](u32 at, float east, float height, float north, float to_east, float to_north) {
		mem.Put(at, 10000 + east);
		mem.Put(at + 4, 10240 + height);
		mem.Put(at + 8, -20000 - north);
		mem.Put(at + 0x20, to_east);
		mem.Put(at + 0x28, -to_north);
	};
	PutAt(mem, MemberAt(0, 1), 0, 20000, 90);
	mem.Put(MemberAt(0) + 0x1f4, 10240.0f);
	put(WEAPONS + 0xf0 + 2 * 0x50, 3000, 0, 0, 0, 5);
	put(WEAPONS + 0xf0 + 3 * 0x50, 1000, 7600, 0, 0, 5); // near, but too far above
	put(WEAPONS + 0xf0 + 4 * 0x50, 1000, 0, 0, 0, 5); // has not been fired
	mem.Put<u32>(WEAPONS + 0x600, 0b01100);
	put(WEAPONS + 0x1850 + 0x60, 0, 100, -2000, -5, 0);
	mem.Put<u32>(WEAPONS + 0x1820, 0b10);
	const ReadMark missile = {0, 300, SkyMark::Missile, 12, 0}, special = {200, 0, SkyMark::Missile, 8, 0};
	EXPECT_EQ(MarksOf(mem.Read(GAME)), std::vector<ReadMark>{missile}) << "nobody has the special weapon with number 1";
	mem.Put<u8>(WEAPONS + 0x182c8 + 3, 1);
	EXPECT_EQ(MarksOf(mem.Read(GAME)), (std::vector<ReadMark>{special, missile}));
	mem.Put(WEAPONS + 0xf0 + 2 * 0x50, NOT_A_NUMBER);
	EXPECT_EQ(MarksOf(mem.Read(GAME)), std::vector<ReadMark>{special});
}

TEST(GamePanels, AceCombat5HasTheNearestFoesOnTheRim)
{
	GuestMemory mem = AceCombat5Flying();
	PutAt(mem, MemberAt(1), 10000, 60000, 0);
	PutAt(mem, MemberAt(1, 1), 30000, 10000, 0);
	const ReadMark left = {-SKY_SIDE, 0, SkyMark::Beyond, 0, 0}, right = {SKY_SIDE, SKY_AHEAD, SkyMark::Beyond, 1, 0};
	mem.Put<s16>(MemberAt(1, 1) + 0x31c, 30);
	EXPECT_EQ(MarksOf(mem.Read(GAME)), (std::vector<ReadMark>{WINGMAN, FRIEND, left, right}));

	PutSquadron(mem, 3, 5, "TEST-3", 50, 2);
	PutAt(mem, MemberAt(3), 10000, -10000, 0);
	PutAt(mem, MemberAt(3, 1), 10000, -40000, 0); // the fourth
	std::vector<ReadMark> marks = MarksOf(mem.Read(GAME));
	EXPECT_EQ(marks.size(), 5u);
	PutAt(mem, MemberAt(1), 10000, 82000, 0);
	PutAt(mem, MemberAt(3), 10000, 82000, 0);
	PutAt(mem, MemberAt(3, 1), 10000, 82000, 0);
	EXPECT_EQ(MarksOf(mem.Read(GAME)), (std::vector<ReadMark>{WINGMAN, FRIEND, right})) << "too far away for the rim";
	PutAt(mem, MemberAt(1), 15000, 19000, 270);
	EXPECT_EQ(MarksOf(mem.Read(GAME)), (std::vector<ReadMark>{WINGMAN, FRIEND, CHOSEN})) << "one is on the radar";
}

TEST(GamePanels, AceCombat5HasTheMapWhileItIsOnTheScreen)
{
	GuestMemory mem = AceCombat5Flying();
	mem.Put(DISPLAY + 0x470, 0.125f);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[MapSide], 131072);
	EXPECT_EQ(f[MapEast], 10000);
	EXPECT_EQ(f[MapNorth], 20000);
	const std::vector<ReadMark> marks = MarksOf(f);
	ASSERT_EQ(marks.size(), 4u);
	EXPECT_EQ(marks[3], (ReadMark{66, -13, SkyMark::Foe, 12, SKY_CHOSEN})) << "north is up";

	mem.Put(DISPLAY + 0x470, 0.5f);
	f = mem.Read(GAME);
	EXPECT_EQ(f[MapSide], 524288);
	EXPECT_EQ(f[MapEast], 0) << "all of the world is on it";
	EXPECT_EQ(f[MapNorth], 0);
	EXPECT_EQ(PointX(f[Points + SKY_BORDER]), -331);

	for (const float bad : {-0.1f, 0.6f, NOT_A_NUMBER})
	{
		mem.Put(DISPLAY + 0x470, bad);
		f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Nearby], 0) << bad;
		EXPECT_EQ(f[Reach], 0);
	}
}

namespace
{
	/// Puts a circle on the radar.
	void PutRing(GuestMemory& mem, u32 index, float east, float north, float radius)
	{
		constexpr u32 lists = RINGS + 0x20, head = RINGS + 0x40, places = RINGS + 0x100, sizes = RINGS + 0x2000, spots = RINGS + 0x3000;
		mem.Put<u32>(DISPLAY, RINGS);
		mem.Put<u32>(RINGS, lists);
		mem.Put<u32>(RINGS + 0xc, sizes);
		mem.Put<u32>(lists, head);
		mem.Put<u32>(lists + 4, places);
		mem.Put<u16>(head, index + 1);
		mem.Put<u32>(places + index * 0x10, spots + index * 0x30);
		mem.Put<float>(spots + index * 0x30, east);
		mem.Put<float>(spots + index * 0x30 + 4, -north);
		mem.Put<float>(sizes + index * 4, radius);
	}

	struct ReadRing
	{
		s32 right, up, radius;
		bool operator==(const ReadRing&) const = default;
	};

	std::vector<ReadRing> RingsOf(const Frame& f)
	{
		std::vector<ReadRing> rings;
		for (s32 i = 0; i < f[Rings]; i++)
		{
			const s32 value = f[Points + SKY_MARKS + f[Nearby] + i];
			rings.push_back({value >> 21, s32(u32(value) << 11) >> 21, value & 0x3ff});
		}
		return rings;
	}
} // namespace

TEST(GamePanels, AceCombat5HasTheCirclesOfItsRadar)
{
	// The player is at 10000, 20000 and faces east. For circles a pixel of his radar is 10240 / 64 long.
	GuestMemory mem = AceCombat5Flying();
	mem.Put(DISPLAY + 0x47c, 10240.0f);
	EXPECT_EQ(mem.Read(GAME)[Rings], 0);
	const std::vector<ReadMark> marks = MarksOf(mem.Read(GAME));
	PutRing(mem, 0, 10000 + 5120, 20000 + 10240, 5120);
	PutRing(mem, 1, 10000, 20000 + 15500, 5120); // just out of sight to the left
	PutRing(mem, 2, 10000 + 3e5f, 20000, 3e5f - 5120); // so large that he sees no more than a bow
	PutRing(mem, 3, 10000 - 1e5f, 20000, 2e5f); // all around him
	PutRing(mem, 4, 10000, 20000, NAN);
	PutRing(mem, 5, 10000, 20000 - 14400, 5120); // farther to the right than a mark could be
	EXPECT_EQ(RingsOf(mem.Read(GAME)), (std::vector<ReadRing>{{-64, 32, 32}, {0, 932, 900}, {0, -275, 900}, {90, 0, 32}}));
	EXPECT_EQ(MarksOf(mem.Read(GAME)), marks);

	// The game can leave them out.
	mem.Put<u8>(DISPLAY + 0x19, 1);
	EXPECT_EQ(mem.Read(GAME)[Rings], 0);
	mem.Put<u8>(DISPLAY + 0x19, 0);
	for (u32 i = 0; i < POINT_COUNT; i++)
		PutRing(mem, i, 10000, 20000, 1000);
	const Frame full = mem.Read(GAME);
	EXPECT_EQ(full[Rings], s32(POINT_COUNT - SKY_MARKS));
	EXPECT_EQ(full[Nearby], 0);
}

TEST(GamePanels, AceCombat5KnowsWhenItsRadarIsJammed)
{
	GuestMemory mem = AceCombat5Flying();
	mem.Put<u16>(TypeAt(2) + 0x60, 0x1f8);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Jammed], 1);
	EXPECT_EQ(MarksOf(f), (std::vector<ReadMark>{WINGMAN, BEHIND, CHOSEN})) << "the noise lies over them";
	mem.Put<u32>(MemberAt(2) + 0x198, 2);
	EXPECT_EQ(mem.Read(GAME)[Jammed], 0) << "it was shot down";
	mem.Put<u32>(MemberAt(2) + 0x198, 1);
	EXPECT_EQ(mem.Read(GAME)[Jammed], 0) << "it is not there yet";
}

TEST(GamePanels, AceCombat5LeavesOutTheFarthestMarksWhenThereAreTooMany)
{
	GuestMemory mem = AceCombat5Flying();
	PutSquadron(mem, 1, 4, "TEST-1", 50, 64);
	for (u32 i = 0; i < 64; i++)
		PutAt(mem, MemberAt(1, i), 10000 + 100.0f * ((i * 37) % 64 + 1), 20000);
	mem.Put<u32>(SquadronAt(2) + 0xf0, 0);
	const std::vector<ReadMark> marks = MarksOf(mem.Read(GAME));
	ASSERT_EQ(marks.size(), POINT_COUNT - SKY_MARKS);
	EXPECT_EQ(marks.back().up, 10 * s32(marks.size() - 1)) << "with the wingman";
	mem.Put<u32>(SquadronAt(1) + 0xe8, 65);
	EXPECT_EQ(MarksOf(mem.Read(GAME)).size(), 1u) << "no squadron is that large";
}

namespace
{
	/// A picture with its two pointers at an address of the game.
	void PutPicture(GuestMemory& mem, u32 pointers, u32 at, u16 width, u16 height, u8 number)
	{
		mem.Put<u32>(at, 0x4d4947);
		mem.Put<u32>(at + 0x10, 0x13023000);
		mem.Put<u16>(at + 0x1c, width);
		mem.Put<u16>(at + 0x1e, height);
		std::fill_n(&mem.Bytes()[at + 0x20], width * height, number);
		const u32 palette = at + 0x20 + width * height;
		mem.Put<u16>(palette + 0xc, 16);
		mem.Put<u16>(palette + 0xe, 16);
		mem.Put<u32>(palette + 0x10, 0x80000000 | number);
		mem.Put<u32>(pointers, at + 0x10);
		mem.Put<u32>(pointers + 4, palette);
	}

	constexpr u32 SYMBOLS = 0x01400000;

	GuestMemory AceCombat5WithPictures()
	{
		GuestMemory mem = AceCombat5Flying();
		mem.Put<u32>(DISPLAY + 0x430, PICTURES);
		mem.Put<u8>(PICTURES + 0x1b8, 2);
		PutPicture(mem, PICTURES + 0x6c + 2 * 0x30, SYMBOLS, 256, 256, 1);
		PutPicture(mem, DISPLAY + 0x2b4, SYMBOLS + 0x20000, 48, 48, 2);
		PutPicture(mem, DISPLAY + 0x2e4, SYMBOLS + 0x21000, 32, 36, 3);
		PutPicture(mem, DISPLAY + 0x284, SYMBOLS + 0x22000, 32, 36, 4);
		return mem;
	}

	std::vector<std::string> PicturesIn(GuestMemory mem)
	{
		std::vector<Snapshot> shots = TexturesInMemory(GAME, AllParts(GAME));
		CaptureMain(shots, mem.Bytes());
		Collector out;
		PublishTextures(shots, out.Sink());
		std::vector<std::string> names;
		for (const Picture& p : out.pictures)
			names.push_back(p.name + " " + std::to_string(p.width) + "x" + std::to_string(p.height));
		return names;
	}
} // namespace

TEST(GamePanelArt, AceCombat5HasTheMapAndTheSymbolsOfItsMission)
{
	const GuestMemory good = AceCombat5WithPictures();
	EXPECT_EQ(PicturesIn(good), (std::vector<std::string>{"map 256x256", "plane 48x48", "missile 32x36", "special 32x36"}));
	EXPECT_TRUE(PicturesIn(AceCombat5Flying()).empty());

	const auto without = [&](u32 address, auto value) {
		GuestMemory mem = good;
		mem.Put(address, value);
		return PicturesIn(mem);
	};
	const std::vector<std::string> rest = {"map 256x256", "missile 32x36", "special 32x36"};
	constexpr u32 plane = SYMBOLS + 0x20000, palette = plane + 0x20 + 48 * 48;
	EXPECT_EQ(without(plane, u8('X')), rest) << "not a picture";
	EXPECT_EQ(without(plane + 0x13, u8(0)), rest) << "another format";
	EXPECT_EQ(without(plane + 0x1c, u16(0)), rest);
	EXPECT_EQ(without(plane + 0x1c, u16(264)), rest);
	EXPECT_EQ(without(plane + 0x1c, u16(44)), rest);
	EXPECT_EQ(without(plane + 0x1e, u16(0)), rest);
	EXPECT_EQ(without(plane + 0x1e, u16(300)), rest);
	EXPECT_EQ(without(palette + 0xe, u16(8)), rest) << "too few colours";
	EXPECT_EQ(without(DISPLAY + 0x2b4, 0u), rest);
	EXPECT_EQ(without(DISPLAY + 0x2b8, 0u), rest);
	EXPECT_EQ(without(PICTURES + 0x1b8, u8(4)).size(), 3u) << "no such map";
	EXPECT_TRUE(without(STATE + 8, u8(0x26)).empty()) << "no mission";
}

TEST(GamePanels, AceCombat5SaysWhenItsPicturesAreOthers)
{
	const GuestMemory good = AceCombat5WithPictures();
	const s32 scene = good.Read(GAME)[Scene];
	EXPECT_GT(scene, 0);
	for (const u32 at : {0u, 0x20000u, 0x21000u, 0x22000u})
	{
		GuestMemory mem = good;
		mem.Put<u32>(SYMBOLS + at + 0x20, 9);
		EXPECT_NE(mem.Read(GAME)[Scene], scene) << std::hex << at;
	}
	GuestMemory mem = good;
	PutAt(mem, MemberAt(1), 0, 0);
	mem.Put<u8>(DISPLAY + 0x120, 1);
	EXPECT_EQ(mem.Read(GAME)[Scene], scene);
}

namespace
{
	constexpr u32 MAP = Bit(Item::Map), SPEED = Bit(Item::Speed), ALTITUDE = Bit(Item::Altitude), HEADING = Bit(Item::Compass),
				  POINTS = Bit(Item::Score), GOAL = Bit(Item::Goal), TIME = Bit(Item::Clock), HEALTH = Bit(Item::Health), ORDERS = Bit(Item::Party),
				  ARMS = Bit(Item::Weapon) | Bit(Item::Ammunition), ALL = ~Bit(Item::Other);

	struct Call
	{
		u32 items, address, target;
	};
	constexpr Call CALLS[] = {{MAP, 0x134330, 0x139250}, {MAP, 0x134348, 0x13e6f8}, {SPEED, 0x1340ec, 0x1354d0}, {ALTITUDE, 0x13410c, 0x135ec0},
		{HEADING, 0x134154, 0x136a68}, {POINTS, 0x1340dc, 0x135378}, {GOAL, 0x1340ac, 0x141ac8}, {TIME, 0x1340fc, 0x135928},
		{ARMS | HEALTH, 0x134120, 0x13e300}, {ARMS, 0x13439c, 0x13de38}, {HEALTH, 0x13438c, 0x13dbd8}, {ORDERS, 0x134224, 0x140a20}};

	GuestMemory AceCombat5Display(u32 without)
	{
		GuestMemory mem = AceCombat5Flying();
		for (const Call& call : CALLS)
			mem.Put<u32>(call.address, (without & call.items) == call.items ? 0x00a0102d : 0x0c000000 | call.target >> 2);
		return mem;
	}
} // namespace

TEST(GamePanels, AceCombat5sGaugesLeaveItsScreen)
{
	GuestMemory mem = AceCombat5Display(0);
	ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());
	OwnDisplay display;
	for (const u32 items : {MAP, SPEED, ALTITUDE, HEADING, POINTS, GOAL, TIME, HEALTH, ARMS, ORDERS, ARMS | HEALTH, ALL})
	{
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), items, false));
		EXPECT_EQ(mem.Bytes(), AceCombat5Display(items).Bytes()) << items;
	}
}

TEST(GamePanels, AceCombat5KeepsARadarWithMoreOnIt)
{
	const auto expect_kept = [](auto change, const char* what) {
		GuestMemory mem = AceCombat5Display(0), expected = AceCombat5Display(ALL & ~MAP);
		change(mem);
		change(expected);
		EXPECT_TRUE(OwnDisplay().Update(GAME, mem.Bytes(), ALL, false)) << what;
		EXPECT_EQ(mem.Bytes(), expected.Bytes()) << what;
	};
	for (const u16 sign : {0x1f6, 0x1f7, 0x1f9, 0x1fb, 0x1fd})
		expect_kept([=](GuestMemory& mem) { mem.Put<u16>(TypeAt(2) + 0x60, sign); }, "a sign");
	expect_kept(
		[](GuestMemory& mem) {
			for (u32 i = 0; i < POINT_COUNT; i++)
				PutRing(mem, i, 10000, 20000, 1000);
		},
		"more circles than the page has room for");
	for (const u16 sign : {0x1f8, 0x1fe})
	{
		GuestMemory mem = AceCombat5Display(0), expected = AceCombat5Display(ALL);
		mem.Put<u16>(TypeAt(2) + 0x60, sign);
		expected.Put<u16>(TypeAt(2) + 0x60, sign);
		EXPECT_TRUE(OwnDisplay().Update(GAME, mem.Bytes(), ALL, false));
		EXPECT_EQ(mem.Bytes(), expected.Bytes()) << "the page has it too";
	}
}

TEST(GamePanels, AceCombat5sGaugesComeBackWithoutAMission)
{
	ExpectItemsComeBackWithout(GAME, AceCombat5Display(0).Bytes(), 0x4432ac, 0);
}

TEST(GamePanels, AceCombat5sProgramIsLeftAloneWhenItLooksDifferent)
{
	for (const Call& call : CALLS)
	{
		GuestMemory mem = AceCombat5Display(0);
		mem.Put<u32>(call.address, 0x0c04e495);
		const std::vector<u8> before = mem.Bytes();
		EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ALL, false)) << std::hex << call.address;
		EXPECT_EQ(mem.Bytes(), before);
	}
}

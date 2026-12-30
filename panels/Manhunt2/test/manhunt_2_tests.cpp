// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Manhunt 2: the reader with its radar, what comes off its screen, and its pictures.

#include "panels/Manhunt2/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <cstring>
#include <functional>
#include <string>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::Manhunt2;
	constexpr u32 HERO = 0x900000, UNIT = 0x901800, CAMERA = 0x902000, CARRIES = 0x903000, LIST = 0x903100, ITEM = 0x903200, WEAPON_TYPE = 0x903600,
				  ROUNDS = 0x903a00, ROUNDS_TYPE = 0x903b00, PLACES = 0x904000, PICTURE = 0x905000, PIXELS = 0x906000, LINKS = 0x910000, OTHERS = 0x920000;
	constexpr u32 HEALTH_X = 0x97d63c, RADAR_X = 0x97d6fc, ICON_X = PLACES, ROUNDS_X = PLACES + 0x30, AWAY = 0x40000000;
	constexpr u32 HUNTER = 0x1f, GOALS = 0x6bc890;

	/// Somebody's body is behind his own values.
	void Stand(GuestMemory& mem, u32 who, float x, float height, float z, float look_x = 0, float look_z = 1)
	{
		mem.Put(who + 0x104, who + 0x1200);
		mem.Put(who + 0x1200, who + 0x1300);
		mem.Put(who + 0x1300 + 0x70, x);
		mem.Put(who + 0x1300 + 0x74, height);
		mem.Put(who + 0x1300 + 0x78, z);
		mem.Put(who + 0x1300 + 0xa0, look_x);
		mem.Put(who + 0x1300 + 0xa8, look_z);
	}

	/// He stands at 100, 5, 200, and what the camera looks at is towards z. With a gun and 7 and 42 rounds.
	GuestMemory InTheWard()
	{
		GuestMemory mem;
		mem.Put(0x3fbbd0, HERO);
		mem.Put(HERO + 0xb8, UNIT);
		mem.Put(UNIT + 0xa4, 125);
		mem.Put(HERO + 0xd0, 50.0f);
		mem.Put(HERO + 0xbc, 0x20f);
		Stand(mem, HERO, 100, 5, 200);
		mem.Put(0x3fbbc8, CAMERA);
		mem.Put(CAMERA + 0x100, CAMERA + 0x200);
		mem.Put(CAMERA + 0x200 + 0xa8, 0.5f); // it also looks down
		for (const u32 part : {0x97d630, 0x97d6f0, 0x97d750})
			mem.Put<u8>(part, 1);
		mem.Put(0x3fa728, PLACES);
		mem.Put(HEALTH_X, 0x3f673190);
		mem.Put(RADAR_X, 0x3d9652bd);
		mem.Put(ICON_X, 0xbd178d50);
		mem.Put(ROUNDS_X, 0x3f5851ec);

		mem.Put(0x6bac70, 3);
		mem.Put(HERO + 0x224, CARRIES);
		mem.Put(CARRIES + 4, LIST);
		mem.Put(LIST + 3 * 4, ITEM);
		mem.Put(ITEM + 0xb8, WEAPON_TYPE);
		mem.Put(WEAPON_TYPE + 0x220, 5);
		mem.Put(ITEM + 0x274, ROUNDS);
		mem.Put(ROUNDS, ROUNDS_TYPE);
		mem.Put(ROUNDS_TYPE, 3);
		mem.Put(ROUNDS + 0x68, 7);
		mem.Put(ROUNDS + 0x70, 42);
		mem.Put(0x6bac98 + 2 * 4, PICTURE);
		mem.Put(PICTURE + 8, 0x636f6c67); // "gloc"
		for (const auto& [at, value] : {std::pair(0x48, 64u), std::pair(0x4c, 128u), std::pair(0x50, 4u), std::pair(0x60, PIXELS), std::pair(0x64, PIXELS + 0x4000)})
			mem.Put(PICTURE + at, value);
		return mem;
	}

	GuestMemory With(const std::function<void(GuestMemory&)>& change)
	{
		GuestMemory mem = InTheWard();
		change(mem);
		return mem;
	}

	u32 Other(u32 i) { return OTHERS + i * 0x2000; }

	/// Puts somebody into the game's list, at a place relative to the player.
	u32 Add(GuestMemory& mem, u32 i, u32 kind, float x, float z, float height = 0, float look_x = 0, float look_z = 1)
	{
		const u32 who = Other(i), link = LINKS + i * 16;
		mem.Put(i ? link - 16 + 8 : 0x4a3384, link);
		mem.Put(link, who);
		mem.Put(who + 0xbc, kind);
		Stand(mem, who, 100 + x, 5 + height, 200 + z, look_x, look_z);
		return who;
	}

	/// A hunter who has seen him, five metres to the side.
	u32 AddHunter(GuestMemory& mem, u32 i = 0, float height = 0)
	{
		const u32 who = Add(mem, i, HUNTER, 5, 0, height);
		mem.Put(who + 0xd0, 100.0f);
		mem.Put(who + 0x107c, 2);
		mem.Put<u8>(who + 0x1080, 100);
		return who;
	}

	struct Mark
	{
		int right, down;
		u32 shape, colour, light, turn;

		bool operator==(const Mark&) const = default;
	};

	void PrintTo(const Mark& m, std::ostream* out)
	{
		*out << m.right << " " << m.down << " shape " << m.shape << " colour " << m.colour << " light " << m.light << " turn " << m.turn;
	}

	std::vector<Mark> Marks(const GuestMemory& mem)
	{
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		std::vector<Mark> marks;
		for (s32 i = 0; i < f[Nearby]; i++)
		{
			const s32 place = f[Crowd + i * 2];
			const u32 bits = f[Crowd + i * 2 + 1];
			marks.push_back({PointX(place), PointY(place), bits & 15, bits >> 4 & 31, bits >> 9 & 255, bits >> 17});
		}
		return marks;
	}

	std::vector<Mark> MarksWith(const std::function<void(GuestMemory&)>& change) { return Marks(With(change)); }

	/// The one hunter there is, with something changed about him.
	std::vector<Mark> Hunter(const std::function<void(GuestMemory&, u32)>& change, float height = 0)
	{
		return MarksWith([&](GuestMemory& mem) { change(mem, AddHunter(mem, 0, height)); });
	}

	s32 Value(const GuestMemory& mem, u32 value) { return mem.Read(GAME)[Points + value]; }

	u32 WordAt(const std::vector<u8>& memory, u32 address)
	{
		u32 value;
		std::memcpy(&value, &memory[address], sizeof(value));
		return value;
	}

	using List = std::vector<Mark>;
} // namespace

TEST(GamePanels, Manhunt2EuropeanDisplayControlsAllThreeParts)
{
	const Game europe = Identify("SLES-54819", 0x887AD3A0);
	ASSERT_NE(europe, Game::None);
	EXPECT_EQ(Identify("SLES-54819", 0x3B0ADBEF), Game::None);
	GuestMemory mem = InTheWard();
	const u32 hunter = AddHunter(mem);
	mem.Put(0x4befcc, hunter);
	mem.Put(hunter + 0x220, 1);
	mem.Put(0x66cc10, 1);
	Frame expected = mem.Read(GAME);
	ASSERT_EQ(expected[Valid], 1);
	ASSERT_EQ(expected[Nearby], 1);
	const auto move = [&](u32 from, u32 to) {
		mem.Put(to, WordAt(mem.Bytes(), from));
		mem.Put(from, 0);
	};
	for (u32 at : {0x3fbbd0, 0x3fbbc8, 0x3fa728, 0x4a3384, 0x4befcc, 0x66cc10, 0x6bac70, 0x6baca0})
		move(at, at + 0x180);
	for (u32 at : {0x97d630, 0x97d6f0, 0x97d750, 0x97d63c, 0x97d6fc})
		move(at, at + 0x25a0);
	mem.Put(0x4c117c, 0x97fcf0);
	mem.Put(0x4c1180, 0x97fc90);
	mem.Put(0x4c1184, 0x97fbd0);
	mem.Put<u8>(0x4c11d9, 1);
	expected[Id] = static_cast<s32>(europe);
	EXPECT_EQ(mem.Read(europe), expected);
	ExpectInvalid(mem, GAME, "the US disc has other addresses");
	ExpectTheReaderDoesNotNotice(europe, mem.Bytes());
	ExpectRejected(mem, europe, 0x3fbd5c, 1, "pause");
	ExpectRejected(mem, europe, 0x4c25f0, 1, "no display");
	// A save with a missing display part must not restore a coordinate through a null pointer.
	for (u32 part : {0x4c1184, 0x4c1180, 0x3fa8a8})
	{
		GuestMemory missing = mem;
		missing.Put(part, 0);
		for (u32 address : {0, 0xc, 0x30})
			missing.Put(address, AWAY);
		EXPECT_FALSE(AfterLoading().Update(europe, missing.Bytes(), 0, false)) << std::hex << part;
	}
	mem.Put<u8>(0x4c11d9, 0);
	ExpectInvalid(mem, europe, "a film leaves all three parts set to show");
	OwnDisplay display;
	EXPECT_FALSE(display.Update(europe, mem.Bytes(), ~0u, false));
}

TEST(GamePanels, Manhunt2ShowsHealthAndTheWeapon)
{
	const Frame f = InTheWard().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	const s32 expected[] = {1, 1, 400, 0, 3, 1, 7, 42};
	static_assert(std::size(expected) == MANHUNT_SPARE + 1);
	for (size_t i = 0; i < std::size(expected); i++)
		EXPECT_EQ(f[Points + i], expected[i]) << i;
	EXPECT_EQ(f[Nearby], 0);
	EXPECT_NE(f[Scene], 0);

	for (const auto& [health, share] : {std::pair(125.0f, 1000), std::pair(200.0f, 1000), std::pair(0.0f, 0), std::pair(0.01f, 1)})
		EXPECT_EQ(Value(With([&](GuestMemory& m) { m.Put(HERO + 0xd0, health); }), MANHUNT_HEALTH), share) << health;
	EXPECT_EQ(Value(With([](GuestMemory& m) { m.Put(0x66cc10, 1); }), MANHUNT_LOOK), 2);
	EXPECT_EQ(Value(With([](GuestMemory& m) { m.Put(0x66cc10, 1), m.Put(0x48a328, 2); }), MANHUNT_LOOK), 1);
	EXPECT_EQ(Value(With([](GuestMemory& m) { m.Put<u8>(0x3f9c7c, 1); }), MANHUNT_LOOK), 1);
	EXPECT_EQ(Value(With([](GuestMemory& m) { m.Put<u8>(0x3f9c7d, 1); }), MANHUNT_LOOK), 0) << "another value's byte";
}

TEST(GamePanels, Manhunt2ShowsAWeaponOnlyWhenTheGameDoes)
{
	const auto slot = [](u32 address, u32 value) { return Value(With([&](GuestMemory& mem) { mem.Put(address, value); }), MANHUNT_SLOT); };
	EXPECT_EQ(slot(0x6bac70, 0), 0) << "nothing in hand";
	EXPECT_EQ(slot(0x6bac70, 5), 0) << "no such place";
	EXPECT_EQ(slot(HERO + 0x224, 0), 0) << "he carries nothing";
	EXPECT_EQ(slot(CARRIES + 4, 0), 0);
	EXPECT_EQ(slot(LIST + 3 * 4, 0), 0);
	EXPECT_EQ(slot(ITEM + 0xb8, 0), 0);
	EXPECT_EQ(slot(WEAPON_TYPE + 0x220, 0x10), 0) << "his fists";
	EXPECT_EQ(slot(0x6bac40, 0x100), 0) << "he is choosing one";
	EXPECT_EQ(slot(0x6bac40, 1), 3) << "the byte before that";
	EXPECT_EQ(slot(0x97d750, 0), 0);
	EXPECT_EQ(slot(0x97d750, 0x100), 3) << "it blinks";
	EXPECT_EQ(slot(0x97d750, 0x10000), 0) << "other bits";
	EXPECT_EQ(slot(PICTURE + 0x48, 8), 0) << "the game's empty picture";
	EXPECT_EQ(slot(0x6bac98 + 2 * 4, 0), 0) << "no picture";

	const auto rounds = [](u32 address, u32 value, u32 what) { return Value(With([&](GuestMemory& mem) { mem.Put(address, value); }), what); };
	EXPECT_EQ(rounds(ITEM + 0x274, 0, MANHUNT_HAS_ROUNDS), 0);
	EXPECT_EQ(rounds(ROUNDS, 0, MANHUNT_HAS_ROUNDS), 0);
	EXPECT_EQ(rounds(ROUNDS_TYPE, 2, MANHUNT_HAS_ROUNDS), 0);
	EXPECT_EQ(rounds(ROUNDS_TYPE, 2, MANHUNT_LOADED), 0);
	EXPECT_EQ(rounds(ROUNDS + 0x68, 20000, MANHUNT_LOADED), 9999);
	EXPECT_EQ(rounds(ROUNDS + 0x70, 20000, MANHUNT_SPARE), 9999);

	// The picture is loaded again for another weapon.
	const s32 scene = InTheWard().Read(GAME)[Scene];
	EXPECT_NE(With([](GuestMemory& mem) { mem.Put(PICTURE + 8, 0x66696e6b); }).Read(GAME)[Scene], scene);
	EXPECT_NE(With([](GuestMemory& mem) { mem.Put(PICTURE + 20, 0x31); }).Read(GAME)[Scene], scene);
}

TEST(GamePanels, Manhunt2HasNoPanelWithoutTheDisplay)
{
	const GuestMemory good = InTheWard();
	ExpectRejected<u32>(good, GAME, 0x3fbbd0, 0, "no player");
	ExpectRejected<u32>(good, GAME, HERO + 0xb8, 0, "a player of no kind");
	ExpectRejected<u32>(good, GAME, HERO + 0x104, 0, "nobody");
	ExpectRejected<u32>(good, GAME, HERO + 0x1200, 0, "no place");
	ExpectRejected<u32>(good, GAME, 0x3fbbc8, 0, "no camera");
	ExpectRejected<u32>(good, GAME, CAMERA + 0x100, 0, "a camera without a place");
	ExpectRejected<u32>(good, GAME, 0x3fbbdc, 1, "the menu");
	ExpectRejected<u32>(good, GAME, 0x4c2470, 1, "a film");
	EXPECT_EQ(With([](GuestMemory& mem) { mem.Put(0x4c2470, -1); }).Read(GAME)[Valid], 1);
	for (const u32 most : {0u, 10000u})
		ExpectRejected(good, GAME, UNIT + 0xa4, most, "no health to have");
	for (const float health : {-1.0f, NOT_A_NUMBER})
		ExpectRejected(good, GAME, HERO + 0xd0, health, "no health");
	for (const u32 at : {0x70, 0x74, 0x78, 0xa0, 0xa8})
	{
		ExpectRejected(good, GAME, HERO + 0x1300 + at, NOT_A_NUMBER, "no place");
		ExpectRejected(good, GAME, CAMERA + 0x200 + at, NOT_A_NUMBER, "no camera");
	}
	ExpectRejected(good, GAME, CAMERA + 0x200 + 0xa8, 0.0f, "it looks straight down");

	constexpr u32 PARTS[] = {0x97d630, 0x97d6f0, 0x97d750};
	ExpectInvalid(With([&](GuestMemory& mem) {
		for (const u32 part : PARTS)
			mem.Put(part, 0);
	}),
		GAME, "nothing is shown");
	for (const u32 only : PARTS)
	{
		const GuestMemory mem = With([&](GuestMemory& m) {
			AddHunter(m);
			for (const u32 part : PARTS)
				m.Put(part, part == only ? 1 : 0);
		});
		EXPECT_EQ(mem.Read(GAME)[Valid], 1);
		EXPECT_EQ(Value(mem, MANHUNT_SHOWS_BAR), only == PARTS[0]);
		EXPECT_EQ(Value(mem, MANHUNT_SHOWS_RADAR), only == PARTS[1]);
		EXPECT_EQ(mem.Read(GAME)[Nearby], only == PARTS[1]);
		EXPECT_EQ(Value(mem, MANHUNT_SLOT), only == PARTS[2] ? 3 : 0);
	}
}

TEST(GamePanels, Manhunt2RadarTurnsWithTheCamera)
{
	// The camera looks along z, and x is to the left of that.
	const auto at = [](float x, float z, float look_x, float look_z) {
		return MarksWith([&](GuestMemory& mem) {
			AddHunter(mem);
			Stand(mem, Other(0), 100 + x, 5, 200 + z, look_x, look_z);
		});
	};
	EXPECT_EQ(at(0, 10, 0, 1), (List{{0, -5000, MANHUNT_ARROW, 10, 255, 0}}));
	EXPECT_EQ(at(5, 0, 0, -1), (List{{-2500, 0, MANHUNT_ARROW, 10, 255, 180}}));
	EXPECT_EQ(at(-5, -10, -1, 0), (List{{2500, 5000, MANHUNT_ARROW, 10, 255, 90}}));
	EXPECT_EQ(at(0, 60, 1, 0), (List{{0, -10000, MANHUNT_ARROW, 10, 255, 270}})) << "far away ones are at the edge";
	EXPECT_EQ(at(30, 40, 0, 1), (List{{-6000, -8000, MANHUNT_ARROW, 10, 255, 0}}));

	const auto turned = MarksWith([](GuestMemory& mem) {
		AddHunter(mem);
		mem.Put(CAMERA + 0x200 + 0xa0, 0.7f);
		mem.Put(CAMERA + 0x200 + 0xa8, 0.0f);
	});
	EXPECT_EQ(turned, (List{{0, -2500, MANHUNT_ARROW, 10, 255, 90}}));
}

TEST(GamePanels, Manhunt2HuntersLookAsInTheGame)
{
	const auto nothing = [](GuestMemory&, u32) {};
	const Mark seen{-2500, 0, MANHUNT_ARROW, 10, 255, 0};
	EXPECT_EQ(Hunter(nothing), List{seen});
	const auto coloured = [&](u32 colour) { return List{{seen.right, 0, MANHUNT_ARROW, colour, 255, 0}}; };
	for (const auto& [mood, colour] : {std::pair(0, 8u), std::pair(1, 9u), std::pair(2, 10u), std::pair(3, 12u)})
		EXPECT_EQ(Hunter([&](GuestMemory& mem, u32 who) { mem.Put(who + 0x107c, mood); }), coloured(colour)) << mood;
	EXPECT_EQ(Hunter([](GuestMemory& mem, u32 who) { mem.Put(who + 0x36c, 0x10), mem.Put(who + 0x370, 1); }), coloured(17));
	EXPECT_EQ(Hunter([](GuestMemory& mem, u32 who) { mem.Put(who + 0x370, 1), mem.Put<u8>(who + 0x47d, 1); }), coloured(14));
	EXPECT_EQ(Hunter([](GuestMemory& mem, u32 who) { mem.Put<u8>(who + 0x47d, 1); }), coloured(15));

	// Those he does not know of are not there.
	EXPECT_EQ(Hunter([](GuestMemory& mem, u32 who) { mem.Put(who + 0x107c, 4); }), List{});
	EXPECT_EQ(Hunter([](GuestMemory& mem, u32 who) { mem.Put(who + 0x36c, 0x400000); }), List{});
	EXPECT_EQ(Hunter([](GuestMemory& mem, u32 who) { mem.Put(who + 0xc0, 0x800); }), List{});
	EXPECT_EQ(Hunter([](GuestMemory& mem, u32 who) { mem.Put(who + 0xc0, 0x800), mem.Put(who + 0x188, 1); }), List{});
	EXPECT_EQ(Hunter([](GuestMemory& mem, u32 who) { mem.Put(who + 0x104, 0); }), List{});
	EXPECT_EQ(Hunter([](GuestMemory& mem, u32 who) { mem.Put<u8>(who + 0x1080, 0); }), List{});
	EXPECT_EQ(Hunter([](GuestMemory& mem, u32 who) { mem.Put<u8>(who + 0x1080, 50); }).at(0).light, 127u);
	EXPECT_EQ(Hunter([](GuestMemory& mem, u32 who) { mem.Put<u8>(who + 0x1080, 200); }).at(0).light, 255u);

	// He aims at this one.
	const auto aimed = [&](u32 address, u32 value) {
		return Hunter([&](GuestMemory& mem, u32 who) {
			mem.Put<u8>(who + 0x1080, 0);
			mem.Put(who + 0x220, 1);
			mem.Put(0x4befcc, who);
			if (address)
				mem.Put(address, value);
		});
	};
	EXPECT_EQ(aimed(0, 0), coloured(18));
	EXPECT_EQ(aimed(0x482a14, 1), List{});
	EXPECT_EQ(aimed(0x482a14, 0x100), coloured(18));
	EXPECT_EQ(aimed(Other(0) + 0x220, 0), List{});
	EXPECT_EQ(aimed(0x4befcc, 0), List{});

	// The dead are grey, on this floor.
	const auto dead = [](GuestMemory& mem, u32 who) { mem.Put(who + 0xd0, 0.0f), mem.Put(who + 0x107c, 4); };
	EXPECT_EQ(Hunter(dead), (List{{seen.right, 0, MANHUNT_SMALL_DOT, 13, 255, 0}}));
	EXPECT_EQ(Hunter(dead, 3), List{});
	EXPECT_EQ(Hunter([&](GuestMemory& mem, u32 who) { dead(mem, who), mem.Put(who + 0xc0, 0x800); }), List{});
	EXPECT_EQ(Hunter([&](GuestMemory& mem, u32 who) { dead(mem, who), mem.Put(who + 0xc0, 0x800), mem.Put(who + 0x188, 1); }).size(), 1u);
}

TEST(GamePanels, Manhunt2HuntersOnOtherFloors)
{
	const auto nothing = [](GuestMemory&, u32) {};
	const auto faint = [](GuestMemory& mem, u32 who) { mem.Put<u8>(who + 0x1080, 50); };
	EXPECT_EQ(Hunter(nothing, 2).at(0).shape, MANHUNT_ARROW);
	EXPECT_EQ(Hunter(nothing, -2).at(0).shape, MANHUNT_ARROW);
	EXPECT_EQ(Hunter(nothing, 2.5f), (List{{-2500, 0, MANHUNT_ABOVE, 10, 160, 0}}));
	EXPECT_EQ(Hunter(nothing, -2.5f), (List{{-2500, 0, MANHUNT_BELOW, 10, 127, 0}}));
	EXPECT_EQ(Hunter(faint, 2.5f).at(0).light, 127u);
	EXPECT_EQ(Hunter(faint, -2.5f).at(0).light, 63u);
}

TEST(GamePanels, Manhunt2HuntersWhoHideOrDieAreNotThere)
{
	constexpr u32 DOES = 0x940000, FIRST = 0x940100, SECOND = 0x940200;
	const auto hides = [](u32 address, u32 value) {
		return Hunter([&](GuestMemory& mem, u32 who) {
			mem.Put(who + 0xfe4, DOES);
			mem.Put(DOES + 8, FIRST);
			mem.Put(FIRST, 3);
			mem.Put(FIRST + 4, SECOND);
			mem.Put(SECOND, 0x19);
			mem.Put(SECOND + 0x14, 6);
			if (address)
				mem.Put(address, value);
		}).empty();
	};
	EXPECT_TRUE(hides(0, 0));
	EXPECT_FALSE(hides(SECOND + 0x14, 5));
	EXPECT_FALSE(hides(SECOND, 0x18));
	EXPECT_FALSE(hides(FIRST + 4, FIRST)) << "a list without an end";
	EXPECT_FALSE(hides(FIRST, 0x19)) << "the first of these counts";
	EXPECT_FALSE(hides(DOES + 8, 0));

	for (const auto& [does, there] : {std::pair(0x11u, true), std::pair(0x12u, false), std::pair(0x13u, false), std::pair(0x14u, true)})
	{
		const auto killed = Hunter([&, does = does](GuestMemory& mem, u32 who) {
			mem.Put(HERO + 0x418, does);
			mem.Put(HERO + 0x11e4, who);
		});
		EXPECT_EQ(!killed.empty(), there) << does;
	}
	const auto another = Hunter([](GuestMemory& mem, u32) { mem.Put(HERO + 0x418, 0x12), mem.Put(HERO + 0x11e4, Other(3)); });
	EXPECT_EQ(another.size(), 1u);
}

TEST(GamePanels, Manhunt2ThingsOnTheRadar)
{
	const auto thing = [](u32 kind, float x, float z, float height, const std::function<void(GuestMemory&, u32)>& change) {
		return MarksWith([&](GuestMemory& mem) {
			const u32 who = Add(mem, 0, kind, x, z, height, 0, -1);
			mem.Put(who + 0x188, 1);
			change(mem, who);
		});
	};
	const auto nothing = [](GuestMemory&, u32) {};
	EXPECT_EQ(thing(0x8001, 0, 10, 9, nothing), (List{{0, -5000, MANHUNT_SMALL_DOT, 19, 255, 0}}));
	EXPECT_EQ(thing(0x60001, 0, 20, 0, nothing), (List{{0, -10000, MANHUNT_DOT, 19, 255, 0}})) << "larger at the edge";
	EXPECT_EQ(thing(0x201001, 0, 10, 0, nothing), (List{{0, -5000, MANHUNT_SMALL_SQUARE, 19, 255, 0}}));
	EXPECT_EQ(thing(0x201001, 0, 90, 0, nothing), (List{{0, -10000, MANHUNT_SQUARE, 19, 255, 0}}));
	for (const u32 kind : {0x8000, 0x20001, 0x40001, 0x1001, 0x200000})
		EXPECT_EQ(thing(kind, 0, 10, 0, nothing), List{}) << std::hex << kind;
	EXPECT_EQ(thing(0x8001, 0, 10, 0, [](GuestMemory& mem, u32 who) { mem.Put(who + 0x188, 0); }), List{});

	EXPECT_EQ(thing(0x181, 0, 10, 30, nothing), (List{{0, -5000, MANHUNT_COPTER, 8, 255, 180}}));
	EXPECT_EQ(thing(0x181, 0, 10, 30, [](GuestMemory& mem, u32) { mem.Put<u8>(0x3f9c7c, 1); }).at(0).colour, 10u);

	const auto body = [&](float x, float z, float height, u32 seen, u32 light) {
		return thing(0x80000001, x, z, height, [&](GuestMemory& mem, u32 who) { mem.Put<u8>(who + 0x2d5, seen), mem.Put<u8>(who + 0x220, light); });
	};
	EXPECT_EQ(body(0, 10, 0, 1, 90), (List{{0, -5000, MANHUNT_SKULL, 16, 90, 0}}));
	EXPECT_EQ(body(0, 10, 0, 0, 90), List{});
	EXPECT_EQ(body(0, 10, 0, 1, 0), List{});
	EXPECT_EQ(body(0, 10, 3, 1, 90), List{}) << "on another floor";
	EXPECT_EQ(body(26, 26, 0, 1, 90).size(), 1u);
	EXPECT_EQ(body(0, 28, 0, 1, 90), List{});
	EXPECT_EQ(body(-28, 0, 0, 1, 90), List{});
}

TEST(GamePanels, Manhunt2GoalsOnTheRadar)
{
	const auto goal = [](u32 kind, float z, float height, const std::function<void(GuestMemory&, u32)>& change) {
		return MarksWith([&](GuestMemory& mem) {
			const u32 who = Add(mem, 0, kind, 0, z, height);
			mem.Put(who + 0x188, 1);
			mem.Put(who + 0xd0, 10.0f);
			mem.Put(GOALS + 9 * 4, who);
			mem.Put(GOALS + 0x28 + 9 * 4, 11);
			change(mem, who);
		});
	};
	const auto nothing = [](GuestMemory&, u32) {};
	EXPECT_EQ(goal(0x8001, 10, 0, nothing), (List{{0, -5000, MANHUNT_DOT, 11, 255, 0}})) << "once, and in the goal's own colour";
	EXPECT_EQ(goal(0x1001, 10, 0, nothing), (List{{0, -5000, MANHUNT_SQUARE, 11, 255, 0}}));
	EXPECT_EQ(goal(0x8001, 10, 3, nothing).at(0).shape, MANHUNT_ABOVE);
	EXPECT_EQ(goal(0x8001, 10, -3, nothing).at(0).shape, MANHUNT_BELOW);
	EXPECT_EQ(goal(0x8001, 30, 3, nothing).at(0).shape, MANHUNT_DOT) << "far away the floor does not matter";
	EXPECT_EQ(goal(0x8001, 1001, 0, nothing), List{});
	EXPECT_EQ(goal(0x8001, 999, 0, nothing).size(), 1u);
	EXPECT_EQ(goal(HUNTER, 10, 0, nothing), (List{{0, -5000, MANHUNT_ARROW, 11, 255, 0}}));
	EXPECT_EQ(goal(HUNTER, 30, 3, nothing).at(0).shape, MANHUNT_ABOVE);
	EXPECT_EQ(goal(HUNTER, 10, 0, [](GuestMemory& mem, u32 who) { mem.Put(who + 0xd0, 0.0f); }), List{});
	EXPECT_EQ(goal(0x8001, 10, 0, [](GuestMemory& mem, u32) { mem.Put(GOALS + 0x28 + 9 * 4, MANHUNT_COLOURS); }), List{});
	EXPECT_EQ(goal(HUNTER, 10, 0, [](GuestMemory& mem, u32 who) { mem.Put(HERO + 0x418, 0x13), mem.Put(HERO + 0x11e4, who); }), List{});

	// Somebody has it on him.
	const auto carried = [](GuestMemory& mem, u32 who) {
		Stand(mem, Other(2), 100, 5, 185);
		mem.Put(who + 0x270, Other(2));
	};
	EXPECT_EQ(goal(0x400001, 10, 0, carried).at(0).down, 7500);
	EXPECT_EQ(goal(0x400001, 10, 0, nothing).at(0).down, -5000);
	EXPECT_EQ(goal(0x8001, 10, 0, carried).at(0).down, -5000);
}

TEST(GamePanels, Manhunt2NoisesOnTheRadar)
{
	const auto noise = [](u32 i, float x, float y, float radius, u32 light) {
		return MarksWith([&](GuestMemory& mem) {
			for (const auto& [at, value] : {std::pair(0x4bfb98, 0.1f), std::pair(0x4bfb9c, 0.7f), std::pair(0x4bfba0, 0.2f), std::pair(0x4bfba4, 0.3f)})
				mem.Put(at, value);
			mem.Put(0x4c0da8 + i * 4, 1);
			mem.Put(0x4c0de8 + i * 8, x);
			mem.Put(0x4c0dec + i * 8, y);
			mem.Put(0x4c0ee8 + i * 4, radius);
			mem.Put(0x4c0f68 + i * 4, light);
		});
	};
	EXPECT_EQ(noise(0, 0.2f, 0.85f, 6.8f, 70), (List{{0, 0, MANHUNT_NOISE, 0, 70, 68}}));
	EXPECT_EQ(noise(15, 0.3f, 0.775f, 15, 300), (List{{10000, -5000, MANHUNT_NOISE, 0, 255, 150}}));
	EXPECT_EQ(noise(16, 0.3f, 0.775f, 15, 300), List{});
	EXPECT_EQ(noise(0, 0.2f, 0.85f, 0, 70), List{});
	EXPECT_EQ(noise(0, 0.2f, 0.85f, 100, 70), List{});
	EXPECT_EQ(noise(0, 0.2f, 0.85f, 5, 0), List{});
	EXPECT_EQ(noise(0, 0.6f, 0.85f, 5, 70), List{}) << "too far off";
	EXPECT_EQ(noise(0, 0.2f, 0.2f, 5, 70), List{});
	EXPECT_EQ(noise(0, NOT_A_NUMBER, 0.85f, 5, 70), List{});

	const auto own = MarksWith([](GuestMemory& mem) { mem.Put(0x6bc46c, 8.25f), mem.Put(0x6bc484, 128); });
	EXPECT_EQ(own, (List{{0, 0, MANHUNT_NOISE, 0, 128, 83}}));
}

TEST(GamePanels, Manhunt2ReadsOnlyAsManyAsThereIsRoomFor)
{
	const auto many = [](u32 count) {
		return With([&](GuestMemory& mem) {
			for (u32 i = 0; i < count; i++)
				AddHunter(mem, i);
		});
	};
	EXPECT_EQ(Marks(many(5)).size(), 5u);
	EXPECT_EQ(Marks(many(200)).size(), size_t(CROWD_COUNT / MANHUNT_MARK_SIZE));
	GuestMemory endless = many(2);
	endless.Put(LINKS + 16 + 8, LINKS);
	EXPECT_EQ(Marks(endless).size(), size_t(CROWD_COUNT / MANHUNT_MARK_SIZE));
	// The player is in the list as well.
	EXPECT_EQ(MarksWith([](GuestMemory& mem) { AddHunter(mem), mem.Put(LINKS, HERO), mem.Put(HERO + 0xbc, 0x1f), mem.Put<u8>(HERO + 0x1080, 100); }), List{});
}

TEST(GamePanels, Manhunt2TakesEachPartOffByItself)
{
	const GuestMemory good = With([](GuestMemory& mem) { AddHunter(mem); });
	ExpectTheReaderDoesNotNotice(GAME, good.Bytes());
	constexpr std::pair<Item, u32> SWITCHES[] = {{Item::Health, HEALTH_X}, {Item::Map, RADAR_X}, {Item::Weapon, ICON_X}, {Item::Weapon, ROUNDS_X}};
	for (const u32 items : {Bit(Item::Health), Bit(Item::Map), Bit(Item::Weapon), ~0u})
	{
		std::vector<u8> memory = good.Bytes();
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, memory, items, false));
		for (const auto& [item, address] : SWITCHES)
			EXPECT_EQ(WordAt(memory, address), items & Bit(item) ? AWAY : WordAt(good.Bytes(), address)) << std::hex << address;
		std::vector<u8> loaded = memory;
		display.Update(GAME, memory, 0, false);
		OwnDisplay later = AfterLoading();
		later.Update(GAME, loaded, 0, false);
		EXPECT_EQ(memory, good.Bytes()) << items;
		EXPECT_EQ(loaded, good.Bytes()) << items;
	}
	ExpectItemsComeBackWithout(GAME, good.Bytes(), 0x3fa728, 0);
	// Another program, or one that was changed.
	for (const auto& [item, address] : SWITCHES)
	{
		const GuestMemory other = With([&, address = address](GuestMemory& mem) { mem.Put(address, 0.5f); });
		std::vector<u8> memory = other.Bytes();
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, memory, ~0u, false));
		EXPECT_EQ(memory, other.Bytes());
	}
}

TEST(GamePanels, Manhunt2FindsItsPictures)
{
	const struct
	{
		const char* name;
		u32 pointer;
		u32 width, height, depth;
		bool shuffled;
	} EXPECTED[] = {{"weapon", 0x6bac98 + 2 * 4, 64, 128, 4, true}, {"radar", 0x4bf37c, 128, 128, 4, true}, {"mappos", 0x4bf25c, 16, 16, 8, true},
		{"mapsquare", 0x4bf260, 16, 16, 4, false}, {"mapdir", 0x4bf264, 16, 16, 4, false}, {"mapenv", 0x4bf268, 16, 16, 4, false},
		{"maptri", 0x4bf26c, 16, 16, 4, false}, {"mapnoise", 0x4bf270, 64, 64, 4, true}, {"mapcopter", 0x4bf278, 32, 32, 4, false},
		{"font2", 0x4bf2b8, 256, 256, 8, true}};
	constexpr size_t COUNT = std::size(EXPECTED);
	constexpr u32 FILES = 0x1000000, FILE_SIZE = 0x11000;
	GuestMemory mem = InTheWard();
	for (u32 at = FILES; at < FILES + COUNT * FILE_SIZE; at += 4)
		mem.Put(at, at);
	const auto picture = [](size_t i) { return 0x980000 + u32(i) * 0x100; };
	const auto file = [](size_t i) { return FILES + u32(i) * FILE_SIZE; };
	for (size_t i = 0; i < COUNT; i++)
	{
		const auto& e = EXPECTED[i];
		const std::string name = i ? e.name : "glock";
		mem.Put(e.pointer, picture(i));
		for (size_t j = 0; j <= name.size(); j++)
			mem.Put<char>(picture(i) + 8 + j, name.c_str()[j]);
		for (const auto& [at, value] : {std::pair(0x48, e.width), std::pair(0x4c, e.height), std::pair(0x50, e.depth), std::pair(0x60, file(i) + 0x800), std::pair(0x64, file(i))})
			mem.Put(picture(i) + at, value);
		mem.Put<u8>(picture(i) + 0x5d, e.shuffled);
	}
	mem.Put(0x6bac98 + 4 * 4, picture(0)); // there is no fifth place, whatever is there
	const auto capture = [](const GuestMemory& from) {
		GuestMemory copy = from;
		std::vector<Snapshot> shots = TexturesInMemory(GAME, ~0u);
		CaptureMain(shots, copy.Bytes());
		return shots;
	};
	const std::vector<Snapshot> shots = capture(mem);
	ASSERT_EQ(shots.size(), COUNT);
	for (size_t i = 0; i < COUNT; i++)
	{
		const auto& e = EXPECTED[i];
		const Texture& t = shots[i].texture;
		EXPECT_STREQ(t.name, e.name);
		ASSERT_TRUE(shots[i].captured) << e.name;
		EXPECT_EQ(std::tuple(t.width, t.height, t.depth), std::tuple(int(e.width), int(e.height), int(e.depth))) << e.name;
		EXPECT_EQ(t.layout, e.shuffled ? Layout::Upload : Layout::Linear) << e.name;
		EXPECT_EQ(WordAt(shots[i].pixels, 0), file(i) + 0x800) << e.name;
		EXPECT_EQ(WordAt(shots[i].palette, 0), file(i)) << e.name;

		// It is not there, or cannot be one.
		std::vector<std::pair<u32, u32>> changes = {{e.pointer, 0}, {picture(i) + 0x48, 8}, {picture(i) + 0x48, 512}, {picture(i) + 0x48, 48}, {picture(i) + 0x4c, 8},
			{picture(i) + 0x4c, 512}, {picture(i) + 0x4c, 48}, {picture(i) + 0x50, 32}, {picture(i) + 0x60, 0}, {picture(i) + 0x64, 0}};
		if (i)
			changes.push_back({picture(i) + 8, WordAt(mem.Bytes(), picture(i) + 8) + 1});
		else
			changes.insert(changes.end(), {{0x6bac70, 0}, {0x6bac70, 5}});
		for (const auto& [address, value] : changes)
		{
			GuestMemory other = mem;
			other.Put(address, value);
			const std::vector<Snapshot> now = capture(other);
			for (size_t j = 0; j < COUNT; j++)
				EXPECT_EQ(now[j].captured, j != i) << e.name << " " << std::hex << address << " " << value << " " << EXPECTED[j].name;
		}
	}
	GuestMemory deep = mem;
	deep.Put(picture(0) + 0x50, 8);
	EXPECT_EQ(capture(deep)[0].texture.depth, 8);
}

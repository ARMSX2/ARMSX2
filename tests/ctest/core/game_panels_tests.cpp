// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The second screen's gauge readers, on memory made up here: one frame that holds together for each kind of game,
// then the same frame with one thing wrong at a time.

#include <gtest/gtest.h>

#include "GamePanels/GamePanels.h"

#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

using namespace GamePanels;

namespace
{
	constexpr u32 MEMORY_SIZE = 0x2000000;

	class GuestMemory
	{
	public:
		template <typename T>
		void Put(u32 addr, T value)
		{
			std::memcpy(&m_bytes[addr], &value, sizeof(value));
		}

		std::vector<u8>& Bytes() { return m_bytes; }
		Frame Read(Game game) const { return Sample(game, m_bytes, false); }

	private:
		std::vector<u8> m_bytes = std::vector<u8>(MEMORY_SIZE);
	};

	s16 PointX(s32 point) { return static_cast<s16>(point >> 16); }
	s16 PointY(s32 point) { return static_cast<s16>(point); }

	/// An invalid frame carries the game and nothing it read before giving up.
	void ExpectInvalid(const GuestMemory& mem, Game game, const char* what)
	{
		Frame expected{};
		expected[Id] = static_cast<s32>(game);
		EXPECT_EQ(mem.Read(game), expected) << what;
	}

	/// Changes one value of a frame that was valid and expects the reader to refuse it.
	template <typename T>
	void ExpectRejected(const GuestMemory& good, Game game, u32 addr, T value, const char* what)
	{
		GuestMemory bad = good;
		bad.Put(addr, value);
		ExpectInvalid(bad, game, what);
	}

	constexpr float NOT_A_NUMBER = std::numeric_limits<float>::quiet_NaN();
	constexpr u32 PLAYER = 0x00800000;
	constexpr u32 CAR = 0x00900000;

	// Vice City, on foot, with the player object at an address of choice.
	GuestMemory ViceCityOnFoot(u32 player = PLAYER)
	{
		GuestMemory mem;
		mem.Put<u32>(0x5d13c0, player);
		mem.Put<u32>(player + 0x40, 0x4b3370);
		mem.Put<u8>(0x4ba778, 23);
		mem.Put<u8>(0x4ba77c, 59);
		mem.Put<s32>(0x5d1460, -250);
		mem.Put(player + 0x368, 87.6f);
		mem.Put(player + 0x36c, 12.0f);
		mem.Put<u32>(player + 0x610, 0x00a00000);
		mem.Put<u32>(0x00a00000 + 0x20, 3);
		mem.Put(player + 0x30, -123.44f);
		mem.Put(player + 0x34, 987.06f);
		return mem;
	}

	GuestMemory ViceCityDriving()
	{
		GuestMemory mem = ViceCityOnFoot();
		mem.Put<u32>(PLAYER + 0x3bc, CAR);
		mem.Put<u8>(PLAYER + 0x3c0, 1);
		mem.Put<u32>(CAR + 0x1a8, PLAYER);
		mem.Put(CAR + 0x30, 50.0f);
		mem.Put(CAR + 0x34, 60.0f);
		mem.Put(CAR + 0x6c, 0.3f);
		mem.Put(CAR + 0x70, -0.4f);
		mem.Put(CAR + 0x204, 640.0f);
		return mem;
	}

	GuestMemory SanAndreasArmed()
	{
		GuestMemory mem;
		mem.Put<u32>(0x7095d0, PLAYER);
		mem.Put<u32>(0x7095d4, 0x00a00000);
		mem.Put<u32>(PLAYER, 0x65bdb0);
		mem.Put<u32>(PLAYER + 0x4b8, 0x7095d4);
		mem.Put<u8>(0x66b7ac, 7);
		mem.Put<u8>(0x66b7b0, 13);
		mem.Put<s32>(0x7096b8, 350);
		mem.Put(PLAYER + 0x580, 100.0f);
		mem.Put(PLAYER + 0x588, 25.0f);
		mem.Put<u32>(0x00a00000 + 0x2c, 6);
		mem.Put<u32>(PLAYER + 0x14, 0x00b00000);
		mem.Put(0x00b00000 + 0x30, 2495.0f);
		mem.Put(0x00b00000 + 0x34, -1687.0f);
		mem.Put<u8>(PLAYER + 0x758, 2);
		mem.Put<u32>(PLAYER + 0x5e0 + 28 * 2, 22);
		mem.Put<u32>(PLAYER + 0x5e0 + 28 * 2 + 8, 7);
		mem.Put<u32>(PLAYER + 0x5e0 + 28 * 2 + 12, 40);
		return mem;
	}

	/// A marker of a city's radar, in metres.
	struct ReadMarker
	{
		float x, y;
		u32 icon, colour; // the icon's number is 0 for a marker without one, which has the values below
		bool near;
		u32 size = 0;
		MarkerForm form = MarkerForm::Square;

		bool operator==(const ReadMarker&) const = default;
	};

	void PrintTo(const ReadMarker& k, std::ostream* out)
	{
		*out << k.icon << (k.near ? " near" : "") << " at " << k.x << "," << k.y << " in " << std::hex << k.colour << std::dec
			 << " size " << k.size << " form " << static_cast<u32>(k.form);
	}

	std::vector<ReadMarker> MarkersOf(const Frame& f)
	{
		EXPECT_EQ(f[Valid], 1);
		std::vector<ReadMarker> list;
		for (s32 i = 0; i < f[Nearby]; i++)
		{
			const s32 place = f[Points + i * MARKER_SIZE];
			const u32 look = f[Points + i * MARKER_SIZE + 1];
			ReadMarker marker{PointX(place) / 10.0f, PointY(place) / 10.0f, look & 0x3f, look >> 8, (look & MARKER_NEAR) != 0};
			if (look & MARKER_PLAIN)
			{
				marker.icon = 0;
				marker.size = look >> 2 & 15;
				marker.form = static_cast<MarkerForm>(look & 3);
			}
			else
				EXPECT_NE(marker.icon, 0u);
			list.push_back(marker);
		}
		return list;
	}

	// The kinds of marker, in the numbers all the cities use.
	constexpr u32 ON_VEHICLE = 1, ON_PERSON = 2, ON_OBJECT = 3, AT_PLACE = 4, AT_CONTACT = 5, ON_PICKUP = 7;

	/// An entry in the list of Vice City's radar, shown at this place on the ground.
	u32 PutViceCityMarker(GuestMemory& mem, u32 index, u32 kind, float x, float y, u16 icon = 0, u32 colour = 0)
	{
		const u32 at = 0x5cb660 + index * 0x38;
		mem.Put<u32>(at, colour);
		mem.Put<u32>(at + 4, kind);
		mem.Put(at + 0xc, x);
		mem.Put(at + 0x10, y);
		mem.Put<u8>(at + 0x26, 1);
		mem.Put<u8>(at + 0x27, 1);
		mem.Put<u16>(at + 0x32, 2);
		mem.Put<u16>(at + 0x34, icon);
		return at;
	}

	u32 PutSanAndreasMarker(GuestMemory& mem, u32 index, u32 kind, float x, float y, u8 icon = 0, u32 colour = 0)
	{
		const u32 at = 0x701f00 + index * 0x28;
		mem.Put<u32>(at, colour);
		mem.Put(at + 8, x);
		mem.Put(at + 0xc, y);
		mem.Put<u8>(at + 0x24, icon);
		mem.Put<u8>(at + 0x25, 3); // bright, in use
		mem.Put<u8>(at + 0x26, 2 | kind << 2);
		return at;
	}

	// The game's list of one kind of object, and where the object with this index is.
	constexpr u32 LISTS = 0x00a10000, NUMBERS = 0x00a11000, OBJECT = 7, HANDLE = OBJECT << 8 | 0x25;

	u32 PutObjectList(GuestMemory& mem, u32 pointer, u32 size)
	{
		constexpr u32 objects = 0x00d00000;
		mem.Put<u32>(pointer, LISTS);
		mem.Put<u32>(LISTS, objects);
		mem.Put<u32>(LISTS + 4, NUMBERS);
		mem.Put<u32>(LISTS + 8, OBJECT + 1);
		mem.Put<u8>(NUMBERS + OBJECT, 0x25);
		return objects + OBJECT * size;
	}

	void PutPlace(GuestMemory& mem, u32 addr, float x, float y, float z = 0)
	{
		mem.Put(addr, x);
		mem.Put(addr + 4, y);
		mem.Put(addr + 8, z);
	}

	GuestMemory GodOfWar2Playing()
	{
		GuestMemory mem;
		mem.Put<u32>(0x2d85e4, PLAYER);
		mem.Put<u32>(0x2d8734, PLAYER);
		mem.Put(PLAYER - 0x388, 74.6f);
		mem.Put(0x2d8748, 74.6f);
		mem.Put(0x2d874c, 120.0f);
		mem.Put(0x2d8750, 0.0f);
		mem.Put(0x2d8754, 100.0f);
		mem.Put<u32>(0x2d8760, 12345);
		mem.Put<u8>(0x335876, 10);
		mem.Put<u8>(0x335877, 200);
		mem.Put<u32>(0x335834, 0x200);
		mem.Put(0x335848, 55.0f);
		return mem;
	}

	// The ring of running objects: its own node, an object, the camouflage gauge, and back to the node.
	constexpr u32 SNAKE_RING = 0x213810, SNAKE_OTHER = 0x00900000, SNAKE_GAUGE = 0x00900100, SNAKE_NAMES = 0x00900200;

	void PutText(GuestMemory& mem, u32 addr, std::string_view text)
	{
		for (const char c : text)
			mem.Put(addr++, c);
		mem.Put(addr, '\0');
	}

	GuestMemory SnakeEaterPlaying()
	{
		GuestMemory mem;
		mem.Put<u32>(0x1d5b38, PLAYER);
		mem.Put<u32>(0x1d74a0, PLAYER);
		mem.Put<u32>(0x1d7444, 1);
		mem.Put<s16>(PLAYER + 0x684, 300);
		mem.Put<s16>(PLAYER + 0x686, 400);
		mem.Put<s16>(PLAYER + 0xa4a, 25000);
		mem.Put<s16>(PLAYER + 0xa4c, 30000);
		mem.Put<s8>(PLAYER + 0x67e, 5);
		mem.Put<s8>(PLAYER + 0x67f, -1);
		mem.Put<s32>(0x1d7448, -255);
		mem.Put<u32>(SNAKE_RING + 0x10, SNAKE_OTHER);
		mem.Put<u32>(SNAKE_OTHER + 0x10, SNAKE_GAUGE);
		mem.Put<u32>(SNAKE_GAUGE + 0x10, SNAKE_RING);
		mem.Put<u32>(SNAKE_OTHER + 0x38, SNAKE_NAMES);
		mem.Put<u32>(SNAKE_GAUGE + 0x38, SNAKE_NAMES + 0x20);
		PutText(mem, SNAKE_NAMES, "NewPlayerGauges");
		PutText(mem, SNAKE_NAMES + 0x20, "NewCamoufGauge");
		return mem;
	}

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

	constexpr u32 OBJECTS = 0x00c00000;

	void PutKatamariObject(GuestMemory& mem, u32 index, float x, float y, float z)
	{
		const u32 object = OBJECTS + index * 0x100;
		mem.Put<u32>(0x4c2f04 + index * 16, object);
		mem.Put(object + 0x80, x);
		mem.Put(object + 0x84, y);
		mem.Put(object + 0x88, z);
		mem.Put(object + 0x8c, 1.0f);
	}

	constexpr u32 LEVEL = 0x001be800;

	// A ball of 125 mm at (10, 0, 20), in a level that starts with 111 mm.
	GuestMemory KatamariRolling(u16 objects)
	{
		GuestMemory mem;
		mem.Put(0x4c2f00, 125.0f);
		mem.Put(0x9889c8, 12.5f);
		mem.Put<u32>(0x9889cc, 125);
		mem.Put(0x988de0, 10.0f);
		mem.Put(0x988de4, 0.0f);
		mem.Put(0x988de8, 20.0f);
		mem.Put<u16>(0x4c2ee6, objects);
		mem.Put<u32>(0x54eab4, 1); // the level's first frame
		mem.Put<u32>(0x54ea9c, LEVEL);
		mem.Put(LEVEL + 0x38, 11.1f);
		mem.Put(0x54eac0, 1.0f); // the camera looks along +z
		return mem;
	}

	constexpr u32 RACER = 0x64d3b0;

	// Heading along +X, two rivals.
	GuestMemory Burnout3Racing()
	{
		GuestMemory mem;
		mem.Put<u32>(0x64d380, 6);
		mem.Put<u32>(0x64d384, 3);
		mem.Put<u32>(0x64d388, RACER);
		mem.Put(RACER + 0x20, 1.0f);
		mem.Put(RACER + 0x28, 0.0f);
		mem.Put(RACER + 0x30, 100.0f);
		mem.Put(RACER + 0x38, 200.0f);
		mem.Put(RACER + 0x54, 61.25f);
		mem.Put(0x57bbac, 60.0f);
		const u32 first = 0x652350, second = 0x652350 + 0x2460;
		mem.Put<u32>(0x64d38c, first);
		mem.Put(first + 0x30, 150.0f);
		mem.Put(first + 0x38, 200.0f);
		mem.Put<u32>(0x64d390, second);
		mem.Put(second + 0x30, 100.0f);
		mem.Put(second + 0x38, 230.0f);
		return mem;
	}
} // namespace

TEST(GamePanels, IdentifiesADiscBySerialAndChecksumTogether)
{
	EXPECT_EQ(Identify("SLUS-20552", 0x248E6126), Game::ViceCity);
	EXPECT_EQ(Identify("SLUS-21050", 0xBEBF8793), Game::Burnout3);
	// Two revisions of one serial keep their data in different places.
	EXPECT_EQ(Identify("SLUS-20946", 0x399A49CA), Game::SanAndreas);
	EXPECT_EQ(Identify("SLUS-20946", 0x2C6BE434), Game::SanAndreas3);

	EXPECT_EQ(Identify("SLUS-20552", 0x248E6127), Game::None);
	EXPECT_EQ(Identify("SLES-51061", 0x248E6126), Game::None);
	EXPECT_EQ(Identify("SLUS-20062", 0x248E6126), Game::None);
	EXPECT_EQ(Identify("", 0), Game::None);
}

TEST(GamePanels, NothingIsReadWithoutAPanelOrInHardcoreMode)
{
	const Frame empty{};
	GuestMemory mem = GodOfWar2Playing();
	EXPECT_EQ(Sample(Game::None, mem.Bytes(), false), empty);
	EXPECT_EQ(Sample(static_cast<Game>(1000), mem.Bytes(), false), empty);
	// Not even which game it is, so the panel behaves as for any other game.
	EXPECT_EQ(Sample(Game::GodOfWar2, mem.Bytes(), true), empty);
}

TEST(GamePanels, ShortMemoryIsInvalid)
{
	const GuestMemory good = GodOfWar2Playing();
	ASSERT_EQ(good.Read(Game::GodOfWar2)[Valid], 1);
	for (const size_t size : {size_t(MEMORY_SIZE - 1), size_t(0x2d8748), size_t(0)})
	{
		GuestMemory mem = good;
		mem.Bytes().resize(size);
		ExpectInvalid(mem, Game::GodOfWar2, "short memory");
	}
}

TEST(GamePanels, EmptyMemoryIsInvalidForEveryGame)
{
	const GuestMemory mem;
	for (s32 id = static_cast<s32>(Game::LibertyCity); id <= static_cast<s32>(Game::GranTurismo4); id++)
		ExpectInvalid(mem, static_cast<Game>(id), "cleared memory");
}

TEST(GamePanels, CityOnFoot)
{
	const Frame f = ViceCityOnFoot().Read(Game::ViceCity);
	EXPECT_EQ(f[Id], static_cast<s32>(Game::ViceCity));
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Hour], 23);
	EXPECT_EQ(f[Minute], 59);
	EXPECT_EQ(f[Money], -250);
	EXPECT_EQ(f[Health], 88);
	EXPECT_EQ(f[Armour], 12);
	EXPECT_EQ(f[Wanted], 3);
	EXPECT_EQ(f[East], -1234);
	EXPECT_EQ(f[North], 9871);
	EXPECT_EQ(f[Vehicle], 0);
	EXPECT_EQ(f[Clip], -1);
}

TEST(GamePanels, CityDrivingTakesPositionAndSpeedFromTheVehicle)
{
	const Frame f = ViceCityDriving().Read(Game::ViceCity);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Vehicle], 1);
	EXPECT_EQ(f[East], 500);
	EXPECT_EQ(f[North], 600);
	EXPECT_EQ(f[Speed], 90); // 0.5 m per 20 ms
	EXPECT_EQ(f[Condition], 640);
}

TEST(GamePanels, CityVehicleLeftBehindIsNotDriven)
{
	const auto on_foot = [](const GuestMemory& mem, const char* what) {
		const Frame f = mem.Read(Game::ViceCity);
		EXPECT_EQ(f[Valid], 1) << what;
		EXPECT_EQ(f[Vehicle], 0) << what;
		EXPECT_EQ(f[East], -1234) << what;
	};
	GuestMemory mem = ViceCityDriving();
	mem.Put<u8>(PLAYER + 0x3c0, 0);
	on_foot(mem, "not aboard");
	mem = ViceCityDriving();
	mem.Put<u32>(CAR + 0x1a8, 0x00810000);
	on_foot(mem, "somebody else drives");
	mem = ViceCityDriving();
	mem.Put<u32>(PLAYER + 0x3bc, CAR + 2);
	on_foot(mem, "vehicle pointer is not aligned");
}

TEST(GamePanels, CityVehicleWithBrokenNumbersShowsNoSpeed)
{
	for (const float velocity : {10.0f, -11.0f, NOT_A_NUMBER})
	{
		GuestMemory mem = ViceCityDriving();
		mem.Put(CAR + 0x6c, velocity);
		const Frame f = mem.Read(Game::ViceCity);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Vehicle], 0);
		EXPECT_EQ(f[Speed], 0);
	}
}

TEST(GamePanels, CityRejectsAnythingThatDoesNotHoldTogether)
{
	const GuestMemory good = ViceCityOnFoot();
	ASSERT_EQ(good.Read(Game::ViceCity)[Valid], 1);
	const Game game = Game::ViceCity;
	ExpectRejected<u32>(good, game, 0x5d13c0, 0, "no player");
	ExpectRejected<u32>(good, game, 0x5d13c0, 0x80800000, "player pointer outside memory");
	ExpectRejected<u32>(good, game, PLAYER + 0x40, 0x4b3374, "not a player object");
	ExpectRejected<u8>(good, game, 0x4ba778, 24, "hour");
	ExpectRejected<u8>(good, game, 0x4ba77c, 60, "minute");
	ExpectRejected(good, game, PLAYER + 0x368, -1.0f, "negative health");
	ExpectRejected(good, game, PLAYER + 0x368, NOT_A_NUMBER, "health is not a number");
	ExpectRejected(good, game, PLAYER + 0x368, 10000.0f, "health too high");
	ExpectRejected(good, game, PLAYER + 0x36c, -1.0f, "negative armour");
	ExpectRejected(good, game, PLAYER + 0x36c, 10000.0f, "armour too high");
	ExpectRejected<u32>(good, game, PLAYER + 0x610, 0, "no wanted record");
	ExpectRejected<s32>(good, game, 0x00a00000 + 0x20, 7, "seven stars");
	ExpectRejected<s32>(good, game, 0x00a00000 + 0x20, -1, "negative stars");
	ExpectRejected(good, game, PLAYER + 0x30, 50000.0f, "off the map");
	ExpectRejected(good, game, PLAYER + 0x34, NOT_A_NUMBER, "position is not a number");
}

// The same player object is whole in each of these places. Only the pointer to it is wrong.
TEST(GamePanels, PointersAreCheckedBeforeTheyAreFollowed)
{
	const auto valid = [](u32 player) { return ViceCityOnFoot(player).Read(Game::ViceCity)[Valid] != 0; };
	EXPECT_TRUE(valid(0x00100000));
	EXPECT_TRUE(valid(0x01fff000));
	EXPECT_FALSE(valid(0x000ffffc)) << "below the program";
	EXPECT_FALSE(valid(0x01fff004)) << "too close to the end of memory";
	EXPECT_FALSE(valid(PLAYER + 1)) << "not aligned";
	EXPECT_FALSE(valid(PLAYER + 2)) << "not aligned";
}

TEST(GamePanels, SanAndreasReadsAmmunitionAndItsOwnPositionRecord)
{
	const GuestMemory good = SanAndreasArmed();
	const Frame f = good.Read(Game::SanAndreas);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Hour], 7);
	EXPECT_EQ(f[Money], 350);
	EXPECT_EQ(f[Health], 100);
	EXPECT_EQ(f[Armour], 25);
	EXPECT_EQ(f[Wanted], 6);
	EXPECT_EQ(f[East], 24950);
	EXPECT_EQ(f[North], -16870);
	EXPECT_EQ(f[Clip], 7);
	EXPECT_EQ(f[Reserve], 33);

	// The other revision's addresses hold nothing here.
	ExpectInvalid(good, Game::SanAndreas3, "wrong revision");
	ExpectRejected<u32>(good, Game::SanAndreas, PLAYER + 0x4b8, 0x7095d8, "player does not point back");
	ExpectRejected<u32>(good, Game::SanAndreas, 0x7095d4, 0, "no extra data");
	ExpectRejected<u32>(good, Game::SanAndreas, PLAYER + 0x14, 0, "no position record");
}

TEST(GamePanels, SanAndreasShowsOneNumberForAWeaponThatLoadsOneRound)
{
	GuestMemory mem = SanAndreasArmed();
	mem.Put<u8>(PLAYER + 0x758, 7);
	mem.Put<u32>(PLAYER + 0x5e0 + 28 * 7, 35);
	mem.Put<u32>(PLAYER + 0x5e0 + 28 * 7 + 8, 1);
	mem.Put<u32>(PLAYER + 0x5e0 + 28 * 7 + 12, 200);
	const Frame f = mem.Read(Game::SanAndreas);
	EXPECT_EQ(f[Clip], 200);
	EXPECT_EQ(f[Reserve], -1);
}

TEST(GamePanels, SanAndreasShowsFuelInTenths)
{
	GuestMemory mem = SanAndreasArmed();
	mem.Put<u8>(PLAYER + 0x758, 7);
	mem.Put<u32>(PLAYER + 0x5e0 + 28 * 7, 37);
	mem.Put<u32>(PLAYER + 0x5e0 + 28 * 7 + 8, 500);
	mem.Put<u32>(PLAYER + 0x5e0 + 28 * 7 + 12, 700);
	const Frame f = mem.Read(Game::SanAndreas);
	EXPECT_EQ(f[Clip], 50);
	EXPECT_EQ(f[Reserve], 20);
}

TEST(GamePanels, SanAndreasHidesAmmunitionItCannotTrust)
{
	const auto no_ammo = [](GuestMemory mem, const char* what) {
		const Frame f = mem.Read(Game::SanAndreas);
		EXPECT_EQ(f[Valid], 1) << what;
		EXPECT_EQ(f[Clip], -1) << what;
		EXPECT_EQ(f[Reserve], 0) << what;
	};
	GuestMemory mem = SanAndreasArmed();
	mem.Put<u8>(PLAYER + 0x758, 0);
	no_ammo(mem, "fists");
	mem = SanAndreasArmed();
	mem.Put<u8>(PLAYER + 0x758, 10);
	no_ammo(mem, "slot without rounds");
	mem = SanAndreasArmed();
	mem.Put<u32>(PLAYER + 0x5e0 + 28 * 2 + 8, 41);
	no_ammo(mem, "more in the magazine than in all");
	mem = SanAndreasArmed();
	mem.Put<u32>(PLAYER + 0x5e0 + 28 * 2 + 12, 100000);
	no_ammo(mem, "too many rounds");
}

TEST(GamePanels, CityFacing)
{
	const auto facing = [](float x, float y) {
		GuestMemory mem = ViceCityOnFoot();
		PutPlace(mem, PLAYER + 0x10, x, y);
		return mem.Read(Game::ViceCity)[Facing];
	};
	EXPECT_EQ(facing(0, 1), 0);
	EXPECT_EQ(facing(1, 0), 90);
	EXPECT_EQ(facing(-0.5f, 0.5f), -45);
	EXPECT_EQ(std::abs(facing(0, -1)), 180);
	EXPECT_EQ(facing(NOT_A_NUMBER, 1), 0);

	GuestMemory mem = ViceCityDriving();
	PutPlace(mem, PLAYER + 0x10, 1, 0);
	PutPlace(mem, CAR + 0x10, -1, 0);
	EXPECT_EQ(mem.Read(Game::ViceCity)[Facing], -90) << "the vehicle's direction";
}

TEST(GamePanels, CityMarkersHaveTheGamesIconsAndColours)
{
	GuestMemory mem = ViceCityOnFoot(); // at -123, 987
	PutViceCityMarker(mem, 0, AT_PLACE, -100, 987, 24, 5);
	PutViceCityMarker(mem, 3, AT_CONTACT, -123.44f, 1187, 0, 4);
	mem.Put<u8>(PutViceCityMarker(mem, 5, AT_PLACE, -423, 987, 0, 4) + 0x26, 0); // dim
	PutViceCityMarker(mem, 74, AT_PLACE, 1500, -1500, 0, 0x123456ff);
	EXPECT_EQ(MarkersOf(mem.Read(Game::ViceCity)),
		(std::vector<ReadMarker>{{-100, 987, 24, 0xff00ff, false}, {-123.4f, 1187, 0, 0xffff00, false},
			{-423, 987, 0, 0x7f7f00, false}, {1500, -1500, 0, 0x123456, false}}));
}

TEST(GamePanels, CityMarkersFollowTheGamesRules)
{
	constexpr u32 mission = 0x4ba2f0, script = 0x555880;
	// What is left of one marker 100 m away after a change to it.
	const auto shown = [](u32 kind, auto change) {
		GuestMemory mem = ViceCityOnFoot();
		change(mem, PutViceCityMarker(mem, 1, kind, -23, 987, 3, 1));
		return MarkersOf(mem.Read(Game::ViceCity)).size();
	};
	const auto nothing = [](GuestMemory&, u32) {};
	EXPECT_EQ(shown(AT_PLACE, nothing), 1u);
	EXPECT_EQ(shown(AT_CONTACT, nothing), 1u);
	EXPECT_EQ(shown(0, nothing), 0u);
	EXPECT_EQ(shown(6, nothing), 0u);
	EXPECT_EQ(shown(AT_PLACE, [](GuestMemory& mem, u32 at) { mem.Put<u8>(at + 0x27, 0); }), 0u) << "not in use";
	for (const u16 display : {0, 1, 2, 3, 4})
	{
		EXPECT_EQ(shown(AT_PLACE, [&](GuestMemory& mem, u32 at) { mem.Put<u16>(at + 0x32, display); }), display == 2 || display == 3)
		    << display;
	}

	const auto on_mission = [&](GuestMemory& mem, u32) {
		mem.Put<u32>(mission, 0x4e4);
		mem.Put<u32>(script + 0x4e4, 1);
	};
	EXPECT_EQ(shown(AT_PLACE, on_mission), 1u);
	EXPECT_EQ(shown(AT_CONTACT, on_mission), 0u) << "nobody waits for the player during a mission";

	// The panel's map ends 660 m from the player at its widest.
	const auto near = [&](float distance) {
		return shown(AT_PLACE, [&](GuestMemory& mem, u32 at) {
			mem.Put<u8>(at + 0x28, 1);
			mem.Put(at + 0xc, -123.44f + distance);
		});
	};
	EXPECT_EQ(near(655), 1u);
	EXPECT_EQ(near(665), 0u);
	EXPECT_EQ(shown(AT_PLACE, [](GuestMemory& mem, u32 at) { mem.Put(at + 0xc, 3000.0f); }), 1u) << "waits on the rim";

	for (const float broken : {50000.0f, -1e30f, NOT_A_NUMBER})
	{
		for (const u32 axis : {0u, 4u, 8u})
			EXPECT_EQ(shown(AT_PLACE, [&](GuestMemory& mem, u32 at) { mem.Put(at + 0xc + axis, broken); }), 0u) << broken;
	}
	for (const u16 icon : {40, 0xffff})
		EXPECT_EQ(shown(AT_PLACE, [&](GuestMemory& mem, u32 at) { mem.Put(at + 0x34, icon); }), 0u) << "there is no such icon";
}

TEST(GamePanels, CityMarkersWithoutAnIconSayWhetherTheyAreAboveOrBelow)
{
	GuestMemory mem = ViceCityOnFoot();
	mem.Put(PLAYER + 0x38, 10.0f);
	const u32 at = PutViceCityMarker(mem, 0, AT_PLACE, 0, 987);
	mem.Put<s16>(at + 0x30, 3);
	const auto read = [&](float height) {
		mem.Put(at + 0x14, height);
		return MarkersOf(mem.Read(Game::ViceCity));
	};
	const auto plain = [](MarkerForm form) { return std::vector<ReadMarker>{{0, 987, 0, 0x712b49, false, 3, form}}; };
	EXPECT_EQ(read(12.0f), plain(MarkerForm::Square));
	EXPECT_EQ(read(12.5f), plain(MarkerForm::Above));
	EXPECT_EQ(read(6.0f), plain(MarkerForm::Square));
	EXPECT_EQ(read(5.5f), plain(MarkerForm::Below));
	mem.Put<u16>(at + 0x34, 9);
	EXPECT_EQ(read(50.0f), (std::vector<ReadMarker>{{0, 987, 9, 0x712b49, false}})) << "an icon is the same at any height";
}

TEST(GamePanels, CityMarkersWithoutAnIconHaveTheGamesSize)
{
	GuestMemory liberty_city, later_san_andreas, liberty_stories;
	liberty_city.Put<u32>(0x510380, PLAYER);
	liberty_city.Put<u32>(PLAYER + 0x50, 0x412080);
	liberty_city.Put<u32>(PLAYER + 0x560, 0x00a00000);
	later_san_andreas.Put<u32>(0x70a160, PLAYER);
	later_san_andreas.Put<u32>(0x70a164, 0x00a00000);
	later_san_andreas.Put<u32>(PLAYER, 0x65c530);
	later_san_andreas.Put<u32>(PLAYER + 0x4b8, 0x70a164);
	later_san_andreas.Put<u32>(PLAYER + 0x14, 0x00b00000);
	liberty_stories.Put<u32>(0x408e40, PLAYER);
	liberty_stories.Put<u32>(PLAYER + 0x5c, 0x3cb278);
	const struct
	{
		Game game;
		GuestMemory mem;
		u32 entry, used, display, icon, size; // the first entry of the list, and offsets into it
	} cities[] = {{Game::LibertyCity, liberty_city, 0x509c30, 0x23, 0x2a, 0x2c, 0x28},
		{Game::ViceCity, ViceCityOnFoot(), 0x5cb660, 0x27, 0x32, 0x34, 0x30},
		{Game::SanAndreas, SanAndreasArmed(), 0x701f00, 0x25, 0x26, 0x24, 0x1c},
		{Game::SanAndreas3, later_san_andreas, 0x702a80, 0x25, 0x26, 0x24, 0x1c},
		{Game::LibertyStories, liberty_stories, 0x3f6360, 0x33, 0x3e, 0x40, 0x3c}};
	for (const auto& city : cities)
	{
		SCOPED_TRACE(static_cast<int>(city.game));
		const bool san_andreas = city.game == Game::SanAndreas || city.game == Game::SanAndreas3;
		GuestMemory mem = city.mem;
		if (!san_andreas)
			mem.Put<u32>(city.entry + 4, AT_PLACE);
		mem.Put<u8>(city.entry + city.used, 2);
		mem.Put<u8>(city.entry + city.display, san_andreas ? 2 | AT_PLACE << 2 : 2);
		for (const auto& [size, shown] : {std::pair<int, u32>(3, 3), {1, 1}, {2, 2}, {0, 0}, {15, 15}, {16, 15}, {32767, 15}, {-1, 0}, {-32768, 0}})
		{
			mem.Put<s16>(city.entry + city.size, static_cast<s16>(size));
			const std::vector<ReadMarker> list = MarkersOf(mem.Read(city.game));
			ASSERT_EQ(list.size(), 1u) << size;
			EXPECT_EQ(list[0].icon, 0u) << size;
			EXPECT_EQ(list[0].size, shown) << size;
			EXPECT_EQ(list[0].form, MarkerForm::Square) << size;
		}
		// Every icon there is leaves the bit free that stands for none.
		for (u32 icon = 1; icon < 256; icon++)
		{
			mem.Put<u8>(city.entry + city.icon, icon);
			const std::vector<ReadMarker> list = MarkersOf(mem.Read(city.game));
			ASSERT_LE(list.size(), icon < MARKER_PLAIN ? 1u : 0u) << icon;
			EXPECT_TRUE(list.empty() || list[0].icon == icon) << icon;
		}
	}
}

TEST(GamePanels, CityMarkersThatAlwaysShowComeFirstWhenThereAreTooMany)
{
	const auto read = [](u32 always, u32 when_near) {
		GuestMemory mem = ViceCityOnFoot();
		// The farthest are first in the game's list, and the ones that only show when near are closer than the others.
		for (u32 i = 0; i < always; i++)
			PutViceCityMarker(mem, i, AT_PLACE, -23.0f + 10 * (always - i), 987.06f, 1);
		for (u32 i = 0; i < when_near; i++)
			mem.Put<u8>(PutViceCityMarker(mem, always + i, AT_PLACE, -123.0f + (when_near - i), 987.06f, 2) + 0x28, 1);
		return MarkersOf(mem.Read(Game::ViceCity));
	};
	std::vector<ReadMarker> list = read(20, 40);
	ASSERT_EQ(list.size(), size_t(MARKER_COUNT));
	for (u32 i = 0; i < MARKER_COUNT; i++)
	{
		EXPECT_EQ(list[i].near, i >= 20) << i;
		EXPECT_EQ(list[i].x, i < 20 ? -13.0f + 10 * i : -122.0f + (i - 20)) << i;
	}
	list = read(MARKER_COUNT + 5, 10);
	ASSERT_EQ(list.size(), size_t(MARKER_COUNT));
	for (u32 i = 0; i < MARKER_COUNT; i++)
		EXPECT_EQ(list[i].x, -13.0f + 10 * i) << i;
}

TEST(GamePanels, CityMarkersAreWhereTheirObjectsAreNow)
{
	const struct
	{
		u32 kind, pointer, size;
	} kinds[] = {{ON_VEHICLE, 0x4ba928, 0x650}, {ON_PERSON, 0x4ba924, 0x700}, {ON_OBJECT, 0x4ba934, 0x1a0}};
	for (const auto& kind : kinds)
	{
		SCOPED_TRACE(kind.kind);
		GuestMemory mem = ViceCityOnFoot();
		// The place in the entry itself is not used.
		mem.Put<u32>(PutViceCityMarker(mem, 0, kind.kind, 1, 1) + 8, HANDLE);
		const u32 object = PutObjectList(mem, kind.pointer, kind.size);
		PutPlace(mem, object + 0x30, 40, 50);
		EXPECT_EQ(MarkersOf(mem.Read(Game::ViceCity)), (std::vector<ReadMarker>{{40, 50, 0, 0x712b49, false}}));
		PutPlace(mem, object + 0x30, 41, 50);
		EXPECT_EQ(MarkersOf(mem.Read(Game::ViceCity)), (std::vector<ReadMarker>{{41, 50, 0, 0x712b49, false}}));

		// Someone in a vehicle is where that is.
		mem.Put<u8>(object + 0x3c0, 1);
		mem.Put<u32>(object + 0x3bc, CAR);
		PutPlace(mem, CAR + 0x30, 60, 70);
		EXPECT_EQ(MarkersOf(mem.Read(Game::ViceCity)).at(0).x, kind.kind == ON_PERSON ? 60 : 41);
		mem.Put<u32>(object + 0x3bc, 0x03000000);
		EXPECT_EQ(MarkersOf(mem.Read(Game::ViceCity)).at(0).x, 41);

		const auto gone = [&](u32 addr, auto value, const char* what) {
			GuestMemory bad = mem;
			bad.Put(addr, value);
			EXPECT_TRUE(MarkersOf(bad.Read(Game::ViceCity)).empty()) << what;
		};
		gone(NUMBERS + OBJECT, u8(0x26), "another object has its place");
		gone(LISTS + 8, u32(OBJECT), "the list is shorter");
		gone(object + 0x30, NOT_A_NUMBER, "the object is nowhere");
		for (const u32 wild : {0u, 4u, 0x00a10002u, 0x01fffffcu, 0x02000000u, 0xfffffffcu})
		{
			gone(kind.pointer, wild, "no list");
			gone(LISTS + 4, wild, "no numbers");
			gone(LISTS, wild, "no objects");
		}
		mem.Put<u32>(LISTS + 8, 0xffffffff);
		mem.Put<u32>(0x5cb660 + 8, 0xffffff25);
		EXPECT_TRUE(MarkersOf(mem.Read(Game::ViceCity)).empty());
	}
}

TEST(GamePanels, SanAndreasMarkers)
{
	GuestMemory mem = SanAndreasArmed(); // at 2495, -1687
	PutSanAndreasMarker(mem, 0, AT_PLACE, 2505, -1687, 15, 8);
	mem.Put<u8>(PutSanAndreasMarker(mem, 1, AT_PLACE, 2515, -1687, 10, 8) + 0x25, 7); // near only
	mem.Put<u8>(PutSanAndreasMarker(mem, 2, AT_PLACE, 2525, -1687, 0, 0) + 0x25, 2); // dim
	mem.Put<u8>(PutSanAndreasMarker(mem, 3, AT_PLACE, 2535, -1687, 0, 2) + 0x25, 0x42); // a friend's
	mem.Put<u8>(PutSanAndreasMarker(mem, 4, AT_PLACE, 2545, -1687, 0, 2) + 0x25, 0x83); // a foe's
	mem.Put<u8>(PutSanAndreasMarker(mem, 5, AT_PLACE, 2555, -1687, 5, 8) + 0x25, 1); // not in use
	mem.Put<u8>(PutSanAndreasMarker(mem, 6, AT_PLACE, 2565, -1687, 5, 8) + 0x26, 1 | AT_PLACE << 2); // in the world only
	PutSanAndreasMarker(mem, 7, AT_PLACE, 2575, -1687, 64, 8); // no such icon
	PutSanAndreasMarker(mem, 8, 8, 2585, -1687, 0, 0); // an airstrip
	mem.Put<u8>(PutSanAndreasMarker(mem, 9, AT_PLACE, 2587, -1687, 0, 7) + 0x25, 0xb); // the friend's bit is not for places
	PutSanAndreasMarker(mem, 174, AT_CONTACT, 2595, -1687, 33, 8);
	const std::vector<ReadMarker> shown = {{2505, -1687, 15, 0xe2c063, false}, {2525, -1687, 0, 0x680f11, false},
		{2535, -1687, 0, 0x1419c8, false}, {2545, -1687, 0, 0xb4191d, false}, {2587, -1687, 0, 0xb4191d, false}, {2595, -1687, 33, 0xe2c063, false},
		{2515, -1687, 10, 0xe2c063, true}};
	EXPECT_EQ(MarkersOf(mem.Read(Game::SanAndreas)), shown);

	mem.Put<u32>(0x66b510, 0x664);
	mem.Put<u32>(0x6b1ff0 + 0x664, 1);
	std::vector<ReadMarker> on_mission = shown;
	on_mission.erase(on_mission.begin() + 5);
	EXPECT_EQ(MarkersOf(mem.Read(Game::SanAndreas)), on_mission);
}

TEST(GamePanels, SanAndreasMarkersOnThingsThatMove)
{
	const auto with_object = [](u32 kind, u32 pointer, u32 size) {
		GuestMemory mem = SanAndreasArmed();
		mem.Put<u32>(PutSanAndreasMarker(mem, 0, kind, 1, 1, 0, 7) + 4, HANDLE);
		return std::pair(mem, PutObjectList(mem, pointer, size));
	};
	for (const auto& [kind, pointer, size] :
		{std::tuple(ON_VEHICLE, 0x66b91cu, 0xa80u), std::tuple(ON_PERSON, 0x66b918u, 0x810u), std::tuple(ON_OBJECT, 0x66b924u, 0x19cu)})
	{
		SCOPED_TRACE(kind);
		auto [first, object] = with_object(kind, pointer, size);
		GuestMemory mem = first;
		PutObjectList(mem, pointer, size);
		// Without a matrix the place is in the object.
		PutPlace(mem, object + 4, 2400, -1600);
		EXPECT_EQ(MarkersOf(mem.Read(Game::SanAndreas)), (std::vector<ReadMarker>{{2400, -1600, 0, 0xb4191d, false}}));
		mem.Put<u32>(object + 0x14, 0x00b10000);
		PutPlace(mem, 0x00b10000 + 0x30, 2410, -1610);
		mem.Put<u8>(0x701f00 + 0x25, 0xb); // friendly
		EXPECT_EQ(MarkersOf(mem.Read(Game::SanAndreas)), (std::vector<ReadMarker>{{2410, -1610, 0, 0x1419c8, false}}));
	}

	GuestMemory mem = SanAndreasArmed();
	const u32 at = PutSanAndreasMarker(mem, 0, ON_PICKUP, 1, 1, 31, 8), pickup = 0x803170 + 619 * 32;
	mem.Put<u32>(at + 4, 0x00090000 | 619);
	mem.Put<u16>(pickup + 0x1a, 9);
	mem.Put<s16>(pickup + 0x10, 2400 * 8);
	mem.Put<s16>(pickup + 0x12, -1600 * 8);
	EXPECT_EQ(MarkersOf(mem.Read(Game::SanAndreas)), (std::vector<ReadMarker>{{2400, -1600, 31, 0xe2c063, false}}));
	mem.Put<u16>(pickup + 0x1a, 10);
	EXPECT_TRUE(MarkersOf(mem.Read(Game::SanAndreas)).empty()) << "another pickup has its place";
	mem.Put<u16>(pickup + 32 + 0x1a, 9);
	mem.Put<u32>(at + 4, 0x00090000 | 620);
	EXPECT_TRUE(MarkersOf(mem.Read(Game::SanAndreas)).empty()) << "past the last pickup";
}

TEST(GamePanels, SanAndreasMarkersAndBuildings)
{
	// Inside, the radar keeps few of its icons.
	GuestMemory mem = SanAndreasArmed();
	for (u8 icon = 0; icon < 64; icon++)
		PutSanAndreasMarker(mem, icon, AT_PLACE, 2495.0f + icon, -1687, icon, 8);
	EXPECT_EQ(MarkersOf(mem.Read(Game::SanAndreas)).size(), size_t(MARKER_COUNT));
	const auto icons = [](const GuestMemory& from) {
		std::vector<u32> list;
		for (const ReadMarker& marker : MarkersOf(from.Read(Game::SanAndreas)))
			list.push_back(marker.icon);
		return list;
	};
	const std::vector<u32> indoors = {0, 1, 2, 3, 4, 25, 36, 41, 44, 52};
	GuestMemory inside = mem;
	inside.Put<u32>(0x66b868, 3);
	EXPECT_EQ(icons(inside), indoors);
	inside = mem;
	inside.Put<u8>(PLAYER + 0x2f, 3);
	EXPECT_EQ(icons(inside), indoors);

	// A marker inside is drawn at the door: the middle of the way in, plus how far it is from the way out.
	constexpr u32 DOOR = 0x00c10000, WAY_OUT = 0x00c10100;
	mem = SanAndreasArmed();
	const u32 at = PutSanAndreasMarker(mem, 0, AT_PLACE, 303, 204, 41, 8);
	mem.Put<u32>(at + 0x20, DOOR);
	mem.Put<u32>(DOOR + 0x38, WAY_OUT);
	mem.Put(DOOR + 8, 2400.0f);
	mem.Put(DOOR + 0xc, -1600.0f);
	mem.Put(DOOR + 0x10, 2402.0f);
	mem.Put(DOOR + 0x14, -1604.0f);
	mem.Put<u8>(WAY_OUT + 0x32, 5);
	PutPlace(mem, WAY_OUT + 0x20, 300, 200, 1000);
	const std::vector<ReadMarker> outside = {{2404, -1598, 41, 0xe2c063, false}}, unmoved = {{303, 204, 41, 0xe2c063, false}};
	EXPECT_EQ(MarkersOf(mem.Read(Game::SanAndreas)), outside);
	mem.Put<u8>(WAY_OUT + 0x32, 0);
	EXPECT_EQ(MarkersOf(mem.Read(Game::SanAndreas)), unmoved) << "both ends are outdoors";
	mem.Put<u8>(WAY_OUT + 0x32, 5);
	mem.Put<u32>(at + 0x20, 0x02000000);
	EXPECT_EQ(MarkersOf(mem.Read(Game::SanAndreas)), unmoved) << "no door";
	mem.Put<u32>(at + 0x20, DOOR);
	mem.Put<u32>(DOOR + 0x38, 0xfffffffc);
	EXPECT_EQ(MarkersOf(mem.Read(Game::SanAndreas)), unmoved) << "no way out";
}

TEST(GamePanels, LibertyCityAndLibertyStoriesMarkers)
{
	GuestMemory mem;
	mem.Put<u32>(0x510380, PLAYER);
	mem.Put<u32>(PLAYER + 0x50, 0x412080);
	mem.Put<u32>(PLAYER + 0x560, 0x00a00000);
	u32 at = 0x509c30 + 31 * 0x30;
	mem.Put<u32>(at, 2);
	mem.Put<u32>(at + 4, AT_PLACE);
	PutPlace(mem, at + 0xc, 100, 200);
	mem.Put<u16>(at + 0x22, 0x0101);
	mem.Put<u16>(at + 0x2a, 3);
	EXPECT_EQ(MarkersOf(mem.Read(Game::LibertyCity)), (std::vector<ReadMarker>{{100, 200, 0, 0x80a7f3, false}}));
	mem.Put(at + 0x14, 90.0f); // this game does not show how high a target is
	EXPECT_EQ(MarkersOf(mem.Read(Game::LibertyCity)).at(0).form, MarkerForm::Square);
	mem.Put<u16>(at + 0x2c, 20);
	EXPECT_EQ(MarkersOf(mem.Read(Game::LibertyCity)).at(0).icon, 20u);
	mem.Put<u16>(at + 0x2c, 21);
	EXPECT_TRUE(MarkersOf(mem.Read(Game::LibertyCity)).empty());

	mem = {};
	mem.Put<u32>(0x408e40, PLAYER);
	mem.Put<u32>(PLAYER + 0x5c, 0x3cb278);
	at = 0x3f6360 + 74 * 0x50;
	mem.Put<u32>(at, 4);
	mem.Put<u32>(at + 4, AT_CONTACT);
	PutPlace(mem, at + 0xc, 100, 200);
	mem.Put<u16>(at + 0x32, 0x0101);
	mem.Put<u16>(at + 0x3e, 2);
	mem.Put<u16>(at + 0x40, 61);
	// Half as bright as the colour with this number.
	EXPECT_EQ(MarkersOf(mem.Read(Game::LibertyStories)), (std::vector<ReadMarker>{{100, 200, 61, 0x7f7f00, false}}));
	GuestMemory changed = mem;
	changed.Put<u8>(at + 0x34, 1);
	EXPECT_EQ(MarkersOf(changed.Read(Game::LibertyStories)).at(0).near, true);
	changed.Put<u8>(at + 0x42, 1);
	EXPECT_TRUE(MarkersOf(changed.Read(Game::LibertyStories)).empty()) << "hidden";
	// The script's variables are behind a pointer here.
	mem.Put<u32>(0x3d9c10, 0x8c0);
	mem.Put<u32>(0x3cf0f4, 0x00e00000);
	mem.Put<u32>(0x00e00000 + 0x8c0, 1);
	EXPECT_TRUE(MarkersOf(mem.Read(Game::LibertyStories)).empty()) << "a contact during a mission";
	for (const u32 wild : {0u, 0x00e00002u, 0x02000000u, 0xfffffffcu})
	{
		mem.Put<u32>(0x3cf0f4, wild);
		EXPECT_EQ(MarkersOf(mem.Read(Game::LibertyStories)).size(), 1u) << wild;
	}
}

TEST(GamePanels, CityMarkersOfNoiseAreHarmless)
{
	const struct
	{
		Game game;
		GuestMemory mem;
		u32 list, bytes;
	} cities[] = {{Game::ViceCity, ViceCityOnFoot(), 0x5cb660, 75 * 0x38}, {Game::SanAndreas, SanAndreasArmed(), 0x701f00, 175 * 0x28}};
	u32 seed = 1;
	const auto random = [&]() { return seed = seed * 1664525 + 1013904223, seed >> 8; };
	for (const auto& city : cities)
	{
		GuestMemory mem = city.mem;
		for (int round = 0; round < 200; round++)
		{
			for (u32 i = 0; i < city.bytes; i += 4)
				mem.Put<u32>(city.list + i, random() % 3 ? random() << 8 ^ random() : random() % 16);
			const Frame f = mem.Read(city.game);
			EXPECT_EQ(f[Valid], 1);
			EXPECT_LE(f[Nearby], static_cast<s32>(MARKER_COUNT));
		}
	}
}

// The remaining city discs differ only in their addresses.
TEST(GamePanels, LibertyCityAndLibertyStoriesKeepTheWantedLevelInDifferentPlaces)
{
	GuestMemory mem;
	mem.Put<u32>(0x510380, PLAYER);
	mem.Put<u32>(PLAYER + 0x50, 0x412080);
	mem.Put<u8>(0x4166e8, 30);
	mem.Put(PLAYER + 0x300, 50.0f);
	mem.Put<u32>(PLAYER + 0x560, 0x00a00000);
	mem.Put<u32>(0x00a00000 + 0x18, 2);
	Frame f = mem.Read(Game::LibertyCity);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Minute], 30);
	EXPECT_EQ(f[Health], 50);
	EXPECT_EQ(f[Wanted], 2);

	mem = GuestMemory();
	mem.Put<u32>(0x408e40, PLAYER);
	mem.Put<u32>(PLAYER + 0x5c, 0x3cb278);
	mem.Put<u8>(0x3d9b80, 45);
	mem.Put(PLAYER + 0x4b8, 75.0f);
	mem.Put<u32>(PLAYER + 0x810, 4);
	f = mem.Read(Game::LibertyStories);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Minute], 45);
	EXPECT_EQ(f[Health], 75);
	EXPECT_EQ(f[Wanted], 4);
}

TEST(GamePanels, GodOfWar2)
{
	const GuestMemory good = GodOfWar2Playing();
	Frame f = good.Read(Game::GodOfWar2);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 75);
	EXPECT_EQ(f[Capacity], 120);
	EXPECT_EQ(f[Magic], 0);
	EXPECT_EQ(f[MagicCap], 100);
	EXPECT_EQ(f[Money], 12345);
	EXPECT_EQ(f[Eyes], 10);
	EXPECT_EQ(f[Feathers], 200);
	EXPECT_EQ(f[Rage], 55);

	GuestMemory locked = good;
	locked.Put<u32>(0x335834, 0);
	f = locked.Read(Game::GodOfWar2);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Rage], -1);

	const Game game = Game::GodOfWar2;
	ExpectRejected<u32>(good, game, 0x2d85e4, 0, "no player");
	ExpectRejected<u32>(good, game, 0x2d8734, 3, "bad second pointer");
	ExpectRejected(good, game, PLAYER - 0x388, 0.0f, "dead");
	ExpectRejected(good, game, 0x2d874c, 0.0f, "no capacity");
	ExpectRejected(good, game, 0x2d874c, 10001.0f, "capacity too high");
	ExpectRejected(good, game, 0x2d8748, 121.0f, "more health than fits");
	ExpectRejected(good, game, 0x2d8748, NOT_A_NUMBER, "health is not a number");
	ExpectRejected(good, game, 0x2d8750, 101.0f, "more magic than fits");
	ExpectRejected(good, game, 0x2d8754, -1.0f, "negative magic capacity");
	ExpectRejected<u32>(good, game, 0x2d8760, 100000000, "too many orbs");
}

TEST(GamePanels, SnakeEater)
{
	const GuestMemory good = SnakeEaterPlaying();
	const Frame f = good.Read(Game::SnakeEater);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 300);
	EXPECT_EQ(f[Capacity], 400);
	EXPECT_EQ(f[Stamina], 25000);
	EXPECT_EQ(f[StaminaCap], 30000);
	EXPECT_EQ(f[Uniform], 5);
	EXPECT_EQ(f[Face], -1);
	EXPECT_EQ(f[Camo], -25);

	const auto hidden = [&](u32 addr, u32 value, const char* what) {
		GuestMemory mem = good;
		mem.Put(addr, value);
		const Frame frame = mem.Read(Game::SnakeEater);
		EXPECT_EQ(frame[Valid], 1) << what;
		EXPECT_EQ(frame[Camo], -101) << what;
	};
	hidden(SNAKE_OTHER + 0x10, SNAKE_RING, "an area without the gauge");
	hidden(SNAKE_RING + 0x10, 0, "no objects");
	hidden(SNAKE_OTHER + 0x10, 0, "a ring that breaks off");
	hidden(SNAKE_OTHER + 0x10, 0xfffffff0, "a ring that leaves memory");
	hidden(SNAKE_OTHER + 0x10, SNAKE_OTHER, "a ring that never comes back");
	hidden(SNAKE_GAUGE + 0x38, 0, "an object without a name");
	hidden(SNAKE_GAUGE + 0x38, 0x01fffff8, "a name at the end of memory");
	hidden(SNAKE_NAMES + 0x20 + 14, 'X', "a longer name");
	hidden(SNAKE_GAUGE + 0x44, 1, "gauge switched off");
	hidden(0x24ec90, 8, "radio call or survival viewer");
	hidden(0x24ec94, 8, "radio call or survival viewer, second flag");
	hidden(0x1d7448, 1001, "index out of range");

	const Game game = Game::SnakeEater;
	ExpectRejected<u32>(good, game, 0x1d5b38, 0, "no player");
	ExpectRejected<u32>(good, game, 0x1d74a0, 0, "no gauges");
	ExpectRejected<u32>(good, game, 0x1d7444, 0, "gauges off");
	ExpectRejected<s16>(good, game, PLAYER + 0x684, -1, "negative life");
	ExpectRejected<s16>(good, game, PLAYER + 0x684, 401, "more life than fits");
	ExpectRejected<s16>(good, game, PLAYER + 0x686, 0, "no life capacity");
	ExpectRejected<s16>(good, game, PLAYER + 0xa4a, -1, "negative stamina");
	ExpectRejected<s16>(good, game, PLAYER + 0xa4a, 30001, "more stamina than fits");
	ExpectRejected<s16>(good, game, PLAYER + 0xa4c, 0, "no stamina capacity");
}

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
	ExpectRejected<u32>(good, game, 0x4b8238, 0, "no cockpit");
	ExpectRejected<u32>(good, game, 0x4b823c, 0, "no armour left");
	ExpectRejected<u32>(good, game, 0x4b823c, 100000, "armour too high");
	ExpectRejected<u32>(good, game, 0x4b824c, 10000, "heat too high");
	ExpectRejected<u32>(good, game, 0x4f5bf0, 0, "no generator");
	ExpectRejected<u32>(good, game, 0x4f5bf0, 1000001, "generator too large");
	ExpectRejected<u32>(good, game, 0x4b826c, 40001, "more charge than fits");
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

TEST(GamePanels, KatamariKeepsNearbyLooseObjects)
{
	GuestMemory mem = KatamariRolling(7);
	PutKatamariObject(mem, 0, 10.0f, 0.0f, 45.0f); // two diameters along +z
	PutKatamariObject(mem, 1, -2.5f, 0.0f, 20.0f); // one diameter along -x
	PutKatamariObject(mem, 2, 10.0f, 25.0f, 20.0f); // too high up
	PutKatamariObject(mem, 3, 10.0f + 12.5f * 20, 0.0f, 20.0f); // too far away
	PutKatamariObject(mem, 4, 11.0f, 0.0f, 20.0f);
	mem.Put<u8>(OBJECTS + 4 * 0x100 + 5, 2); // already collected
	PutKatamariObject(mem, 5, 11.0f, 0.0f, 20.0f);
	mem.Put(OBJECTS + 5 * 0x100 + 0x8c, 0.0f); // not a position
	mem.Put<u32>(0x4c2f04 + 6 * 16, 0x01fff400); // pointer past the end
	const Frame f = mem.Read(Game::Katamari);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Diameter], 12500);
	EXPECT_EQ(f[StartDiameter], 11100);
	ASSERT_EQ(f[Nearby], 2);
	EXPECT_EQ(PointX(f[Points]), -100);
	EXPECT_EQ(PointY(f[Points]), 0);
	EXPECT_EQ(PointX(f[Points + 1]), 0);
	EXPECT_EQ(PointY(f[Points + 1]), -200); // ahead is up
	EXPECT_EQ(f[Points + 2], 0);
}

TEST(GamePanels, KatamariTurnsTheObjectsWithTheCamera)
{
	GuestMemory mem = KatamariRolling(1);
	PutKatamariObject(mem, 0, 10.0f, 0.0f, 32.5f); // one diameter along +z
	const auto at = [&](float right_x, float right_z) {
		mem.Put(0x54eac0, right_x);
		mem.Put(0x54eae0, right_z);
		const Frame f = mem.Read(Game::Katamari);
		EXPECT_EQ(f[Valid], 1);
		return f[Nearby] ? std::pair<int, int>(PointX(f[Points]), PointY(f[Points])) : std::pair(0, 0);
	};
	EXPECT_EQ(at(0, -1), std::pair(-100, 0)); // looking along +x, it is on the left
	EXPECT_EQ(at(-1, 0), std::pair(0, 100)); // looking along -z, it is behind
	EXPECT_EQ(at(0, 1), std::pair(100, 0)); // looking along -x, it is on the right
	EXPECT_EQ(at(0.6f, -0.8f), std::pair(-80, -60));
	EXPECT_EQ(at(0, 0), std::pair(0, 0)) << "no camera, no objects";
	EXPECT_EQ(at(NOT_A_NUMBER, 0), std::pair(0, 0));
}

TEST(GamePanels, KatamariKeepsTheNearestWhenThereAreTooMany)
{
	constexpr u32 MOST = 32, COUNT = MOST + 20;
	GuestMemory mem = KatamariRolling(COUNT);
	// Farthest first, 0.125 of a diameter apart.
	for (u32 i = 0; i < COUNT; i++)
		PutKatamariObject(mem, i, 10.0f + 1.5625f * (COUNT - i), 0.0f, 20.0f);
	const Frame f = mem.Read(Game::Katamari);
	ASSERT_EQ(f[Nearby], static_cast<s32>(MOST));
	for (u32 i = 0; i < MOST; i++)
		EXPECT_EQ(PointX(f[Points + i]), std::lround(12.5f * (i + 1))) << i;
}

TEST(GamePanels, KatamariRejects)
{
	const GuestMemory good = KatamariRolling(0);
	ASSERT_EQ(good.Read(Game::Katamari)[Valid], 1);
	const Game game = Game::Katamari;
	ExpectRejected(good, game, 0x4c2f00, 0.0f, "no size");
	ExpectRejected(good, game, 0x4c2f00, NOT_A_NUMBER, "size is not a number");
	ExpectRejected(good, game, 0x9889c8, 13.0f, "the two sizes differ");
	ExpectRejected<u32>(good, game, 0x9889cc, 126, "the whole millimetres differ");
	ExpectRejected(good, game, 0x988de0, 2e8f, "position out of range");
	ExpectRejected<u8>(good, game, 0x54ea86, 9, "the title");
	ExpectRejected<u8>(good, game, 0x54ea86, 4, "an introduction");
	ExpectRejected<u8>(good, game, 0x54ea87, 2, "the results");
	ExpectRejected<u8>(good, game, 0x561192, 1, "a level that is over");
	ExpectRejected<u32>(good, game, 0x54eab4, 0, "a level that has not started");
	ExpectRejected<u32>(good, game, 0x54ea9c, 0, "no level");
	ExpectRejected(good, game, LEVEL + 0x38, 0.0f, "a level without a size to start with");

	// A broken object count leaves the size readable.
	GuestMemory table = good;
	PutKatamariObject(table, 0, 11.0f, 0.0f, 20.0f);
	table.Put<u16>(0x4c2ee6, 2048);
	EXPECT_EQ(table.Read(game)[Nearby], 1);
	table.Put<u16>(0x4c2ee6, 2049);
	const Frame f = table.Read(game);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Nearby], 0);
}

TEST(GamePanels, Burnout3TurnsRivalsToThePlayersHeading)
{
	const Frame f = Burnout3Racing().Read(Game::Burnout3);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Speed], 6125);
	ASSERT_EQ(f[Nearby], 2);
	// 50 m ahead is up the screen; 30 m along +z is to the right when driving along +x.
	EXPECT_EQ(PointX(f[Points]), 0);
	EXPECT_EQ(PointY(f[Points]), -500);
	EXPECT_EQ(PointX(f[Points + 1]), 300);
	EXPECT_EQ(PointY(f[Points + 1]), 0);
}

TEST(GamePanels, Burnout3SkipsCarsItCannotTrust)
{
	GuestMemory mem = Burnout3Racing();
	mem.Put<u32>(0x64d38c, 0x652354); // not where the first rival is kept
	mem.Put(0x652350 + 0x2460 + 0x30, 5000.0f); // too far to place
	const Frame f = mem.Read(Game::Burnout3);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Nearby], 0);
}

TEST(GamePanels, Burnout3Rejects)
{
	const GuestMemory good = Burnout3Racing();
	ASSERT_EQ(good.Read(Game::Burnout3)[Valid], 1);
	const Game game = Game::Burnout3;
	ExpectRejected<u32>(good, game, 0x64d388, RACER + 0x10, "another player object");
	ExpectRejected<u32>(good, game, 0x64d384, 0, "no cars");
	ExpectRejected<u32>(good, game, 0x64d384, 7, "too many cars");
	ExpectRejected<u32>(good, game, 0x64d380, 2, "more cars than slots");
	ExpectRejected(good, game, RACER + 0x20, 0.1f, "no heading");
	ExpectRejected(good, game, RACER + 0x20, 1.5f, "heading too long");
	ExpectRejected(good, game, RACER + 0x30, 100000.0f, "off the map");
	ExpectRejected(good, game, RACER + 0x54, 250.0f, "impossible speed");
	ExpectRejected(good, game, RACER + 0x54, NOT_A_NUMBER, "speed is not a number");
	ExpectRejected(good, game, 0x57bbac, 50.0f, "speed differs from the game's gauge");
}

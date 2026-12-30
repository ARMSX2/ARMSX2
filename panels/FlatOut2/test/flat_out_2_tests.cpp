// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The panel of FlatOut 2.

#include "panels/FlatOut2/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <cmath>
#include <memory>
#include <span>
#include <string>
#include <string_view>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::FlatOut2;
	constexpr u32 EVENT_AT = 0x700000, RACE = 0x702000, DRIVERS = 0x704000, TRACK = 0x710000, MAP = 0x720000;
	constexpr u32 DRIVER_LIST = 0x705000, ENTRY_LIST = 0x706000, ENTRIES = 0x707000, NAMES = 0x708000, DISPLAY = 0x70a000;
	constexpr u32 PICTURES = 0x62f730, MAP_PICTURE = 0x722000, PICTURES_IN_USE = 0x724000, FILES = 0x726000, FONT_LIST = 0x728000;
	constexpr u32 PIXELS = 0x801000;
	constexpr u32 LAYOUT = 0x4cf510;
	constexpr u32 PLATE_END = 0x70c000, END_SIZE = 0x70c100;
	constexpr u32 COUNT = 5;

	constexpr u32 Driver(u32 i) { return 0x730000 + i * 0x2000; }
	constexpr u32 Car(u32 i) { return 0x750000 + i * 0x4000; }
	constexpr u32 Entry(u32 i) { return ENTRIES + i * 0x90; }

	void PutWide(GuestMemory& mem, u32 at, std::string_view text)
	{
		for (const char c : text)
		{
			mem.Put<u32>(at, static_cast<u8>(c));
			at += 4;
		}
		mem.Put<u32>(at, 0);
	}

	void PutText(GuestMemory& mem, u32 at, std::string_view text)
	{
		std::memcpy(&mem.Bytes()[at], text.data(), text.size());
		mem.Put<u8>(at + static_cast<u32>(text.size()), 0);
	}

	/// The places of what the display has, as the game reads them from its disc for each event.
	struct Offset
	{
		u32 at;
		float value;
	};
	constexpr Offset PLACES[] = {{0x4, -145}, {0xcc, -5}, {0x1d4, 6}, {0x22c, 130}, {0x230, 138}, {0x234, 130}, {0x238, 138},
		{0x27c, 22}, {0x280, 115}, {0x288, 124}, {0x290, -122}, {0x298, -130}};
	constexpr Offset DERBY_PLACES[] = {{0x24c, 140}, {0x250, 148}, {0x254, 140}, {0x258, 148}, {0x27c, 22}, {0x2d0, -220},
		{0x1ec, -40}, {0xcc, -5}, {0x2f8, 125}, {0x300, 134}, {0x308, -132}, {0x310, -140}};
	constexpr Offset STUNT_PLACES[] = {{0x4, -145}, {0x12c, 2}, {0x23c, 170}, {0x240, 178}, {0x2b0, 90}, {0x2b8, 98}, {0x2c0, 90}, {0x2c8, 98}};

	/// Five drivers in the second of three laps. The player is the first of the drivers and third in the race.
	GuestMemory Racing()
	{
		GuestMemory mem;
		mem.Put(0x49dde4, EVENT_AT);
		mem.Put(0x49f29c, RACE);
		mem.Put(0x41e028, DRIVERS);
		mem.Put(0x4a264c, TRACK);
		mem.Put<u32>(0x4ccc1c, 1);
		mem.Put<u32>(RACE, 3);
		mem.Put(RACE + 4, ENTRY_LIST);
		mem.Put(RACE + 8, ENTRY_LIST + COUNT * 4);
		mem.Put<s32>(RACE + 0x20, 75000);
		mem.Put<s32>(RACE + 0x2c, -1);
		mem.Put(DRIVERS + 4, DRIVER_LIST);
		mem.Put(DRIVERS + 8, DRIVER_LIST + COUNT * 4);
		constexpr std::string_view names[] = {"MOLLIE", "JACK BENTON", "SOFIA MARTINEZ", "RAY CARTER", "A NAME OF TWENTY ONE"};
		constexpr u32 who[COUNT] = {2, 4, 0, 3, 1};
		for (u32 i = 0; i < COUNT; i++)
		{
			mem.Put(DRIVER_LIST + i * 4, Driver(i));
			mem.Put(Driver(i) + 0x51c, Car(i));
			mem.Put<u32>(Driver(i) + 0x548, i + 1);
			mem.Put<u32>(Driver(i) + 0x54c, i ? 4 : 1);
			mem.Put(Driver(i) + 0x5a4, NAMES + i * 0x100);
			mem.Put<u32>(Driver(i) + 0xb58, i ? i + 1 : 6);
			mem.Put<u32>(Driver(i) + 0x4b0, 0x80102030 + i * 0x101010);
			PutWide(mem, NAMES + i * 0x100, names[i]);
			mem.Put(Car(i) + 0x1c0, -500.0f + 100 * static_cast<float>(i));
			mem.Put(Car(i) + 0x1c8, 500.0f - 200 * static_cast<float>(i));
			mem.Put(ENTRY_LIST + i * 4, Entry(i));
			mem.Put(Entry(i), who[i]);
			mem.Put<u32>(Entry(i) + 4, i + 1);
			mem.Put<u32>(Entry(i) + 0x48, 1);
			mem.Put(Entry(i) + 0x2c, 0.25f * static_cast<float>(i));
		}
		mem.Put(Driver(0) + 0x4b8, DISPLAY);
		mem.Put<u32>(Driver(0) + 0x4bc, 1);
		mem.Put<u32>(Driver(0) + 0x654, 1);
		mem.Put(DISPLAY + 0x178, Driver(4));
		mem.Put(DISPLAY + 0x6c, PLATE_END);
		mem.Put(PLATE_END + 4, END_SIZE);
		mem.Put(END_SIZE, 9.0f);
		mem.Put(END_SIZE + 4, 21.0f);
		mem.Put(Car(0) + 0x1b0, 1.0f); // it goes east
		mem.Put(Car(0) + 0x5ac, 3.75f);
		mem.Put(Car(0) + 0x5b0, 5.0f);
		mem.Put<s32>(DISPLAY + 0xb24, 112);
		mem.Put(DISPLAY + 0xb28, 0.65432f);
		mem.Put<s32>(DISPLAY + 0xb2c, 5);

		mem.Put(TRACK + 0x5098, MAP);
		mem.Put<u32>(MAP, 1);
		mem.Put(MAP + 0x10, MAP_PICTURE);
		mem.Put(MAP + 0x250, -500.0f);
		mem.Put(MAP + 0x258, 500.0f);
		mem.Put(MAP + 0x25c, 500.0f);
		mem.Put(MAP + 0x264, -500.0f);
		mem.Put(MAP_PICTURE + 0x1c, FILES);
		PutText(mem, FILES, "data/global/map/map_forest1a.tga");
		for (const std::span<const Offset> places : {std::span<const Offset>(PLACES), {DERBY_PLACES}, {STUNT_PLACES}})
			for (const Offset& p : places)
				mem.Put(LAYOUT + p.at, p.value);
		return mem;
	}

	/// One of the game's pictures in memory, with a palette of 256 colours or 16. `index` says which colour is at (x, y).
	void PutPicture(GuestMemory& mem, u32 picture, u32 pixels, int size, int depth, int (*index)(int x, int y, int depth), const std::vector<u8>& palette)
	{
		const std::unique_ptr<GSLocalMemory> gs = std::make_unique<GSLocalMemory>();
		std::vector<u8> bytes;
		if (depth == 8)
			bytes = UploadPixels(*gs, size, size, 8, index);
		else
		{
			// These are sent as a 32-bit picture of half the width.
			for (int i = 0; i < size * size; i++)
				gs->WritePixel4(i % size, i / size, index(i % size, i / size, 4), 0, size / 64);
			for (int i = 0; i < size * size / 8; i++)
			{
				const u32 value = gs->ReadPixel32(i % (size / 2), i / (size / 2), 0, size / 128);
				const u8* p = reinterpret_cast<const u8*>(&value);
				bytes.insert(bytes.end(), p, p + sizeof(value));
			}
		}
		std::copy(bytes.begin(), bytes.end(), &mem.Bytes()[pixels]);
		std::copy(palette.begin(), palette.end(), &mem.Bytes()[pixels - 0x1000]);
		mem.Put(picture + 0x2c, size);
		mem.Put(picture + 0x30, size);
		mem.Put(picture + 0x8c, pixels | 0x20000000);
		mem.Put(picture + 0x134, (pixels - 0x1000) | 0x20000000);
		mem.Put<u32>(picture + 0x154, depth == 8 ? 0x13 : 0x14);
	}

	/// Nothing, the white of a road that lets half of the screen through, and the gold of the letters.
	std::vector<u8> ThreeColours()
	{
		std::vector<u8> palette(64);
		const u32 colours[] = {0, 0x40ffffff, 0x8000a0ff};
		std::memcpy(palette.data(), colours, sizeof(colours));
		return palette;
	}

	constexpr std::string_view SIGNS = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ:/!-+'?\xb0";

	/// With the map, the faces, and a font in which each letter is the same block of 20 by 30.
	GuestMemory WithPictures()
	{
		GuestMemory mem = Racing();
		PutPicture(mem, MAP_PICTURE, PIXELS, 256, 4, [](int x, int y, int) { return int(x >= 64 && x < 192 && y >= 32 && y < 64); }, ThreeColours());

		constexpr u32 node = PICTURES_IN_USE, faces = node + 0x100;
		mem.Put(PICTURES, node);
		mem.Put(node, PICTURES);
		mem.Put(node + 8, faces);
		mem.Put(faces + 0x1c, FILES + 0x100);
		PutText(mem, FILES + 0x100, "data/overlay/ai_damage_meter.tga");
		PutPicture(mem, faces, PIXELS + 0x20000, 256, 8, IndexAt, LinearPalette(8));

		constexpr u32 font = FONT_LIST + 0x400, letters = FONT_LIST + 0x500, table = FONT_LIST + 0x1000, layer = FONT_LIST + 0x1400, picture = FONT_LIST + 0x1800;
		mem.Put(0x49e9b4, FONT_LIST);
		mem.Put<u32>(FONT_LIST + 0x144, 2);
		mem.Put(FONT_LIST + 0x14, FONT_LIST + 0x300);
		mem.Put(FONT_LIST + 0x14 + 8, font);
		PutText(mem, FONT_LIST + 0x300, "HUDNumbers");
		mem.Put(font, layer);
		mem.Put(layer, picture);
		mem.Put(font + 8, letters);
		mem.Put<u32>(font + 0x38, static_cast<u32>(SIGNS.size()));
		mem.Put(font + 0x40, table);
		for (u32 i = 0; i < SIGNS.size(); i++)
		{
			mem.Put<u16>(table + static_cast<u8>(SIGNS[i]) * 2, static_cast<u16>(i));
			const float left = static_cast<float>(i % 16 * 32), top = static_cast<float>(i / 16 * 64);
			const float place[] = {left / 512, top / 512, (left + 28) / 512, (top + 51) / 512};
			for (u32 k = 0; k < 4; k++)
				mem.Put(letters + i * 24 + k * 4, place[k]);
		}
		PutPicture(mem, picture, PIXELS + 0x40000, 512, 4,
			[](int x, int y, int) { return x % 32 >= 4 && x % 32 < 24 && y % 64 >= 10 && y % 64 < 40 ? 2 : 0; }, ThreeColours());
		return mem;
	}

	std::vector<Picture> Pictures(const GuestMemory& mem)
	{
		std::vector<Snapshot> shots = TexturesInMemory(GAME, AllParts(GAME));
		CaptureMain(shots, mem.Bytes());
		Collector collector;
		PublishTextures(shots, collector.Sink());
		return collector.pictures;
	}

	const Picture* Find(const std::vector<Picture>& pictures, const char* name)
	{
		const auto found = std::find_if(pictures.begin(), pictures.end(), [&](const Picture& p) { return p.name == name; });
		return found == pictures.end() ? nullptr : &*found;
	}

	s32 Value(const Frame& f, u32 row, u32 value) { return f[Points + row * FLATOUT_DRIVER_SIZE + value]; }

	std::string Name(const Frame& f, u32 row)
	{
		char name[FLATOUT_NAME * 4 + 1] = {};
		std::memcpy(name, &f[Points + row * FLATOUT_DRIVER_SIZE + FLATOUT_NAMED], sizeof(name) - 1);
		return name;
	}
} // namespace

TEST(GamePanels, FlatOut2ReadsTheDial)
{
	GuestMemory mem = Racing();
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Event], static_cast<s32>(FlatOutEvent::Race));
	EXPECT_EQ(f[Miles], 1);
	EXPECT_EQ(f[Speed], 112);
	EXPECT_EQ(f[Gear], 4);
	EXPECT_EQ(f[Revs], 6543);
	EXPECT_EQ(f[Nitrous], 750) << "3.75 of 5 seconds";
	mem.Put<u32>(0x4ccc1c, 0);
	mem.Put<s32>(DISPLAY + 0xb2c, 1);
	mem.Put(Car(0) + 0x5ac, 5.02f);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Miles], 0);
	EXPECT_EQ(f[Gear], NEUTRAL);
	EXPECT_EQ(f[Nitrous], 1000);
	mem.Put<s32>(DISPLAY + 0xb2c, 0);
	EXPECT_EQ(mem.Read(GAME)[Gear], 0) << "backwards";
}

TEST(GamePanels, FlatOut2ReadsTheRace)
{
	GuestMemory mem = Racing();
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Rank], 3);
	EXPECT_EQ(f[Cars], 5);
	EXPECT_EQ(f[Lap], 2);
	EXPECT_EQ(f[Laps], 3);
	EXPECT_EQ(f[LapTime], 75000);
	EXPECT_EQ(Name(f, 0), "SOFIA MARTINEZ");
	EXPECT_EQ(Name(f, 1), "A NAME OF TWENTY") << "as much as there is room for";
	EXPECT_EQ(Name(f, 2), "MOLLIE");
	EXPECT_EQ(Value(f, 2, FLATOUT_IS), FLATOUT_OWN) << "driver 0, without a face";
	EXPECT_EQ(Value(f, 0, FLATOUT_IS), 2 << 8 | 3 << 12);
	EXPECT_EQ(Value(f, 1, FLATOUT_IS), 4 << 8 | 5 << 12 | FLATOUT_SEEN);
	// Twice what the GS gets, red first.
	EXPECT_EQ(static_cast<u32>(Value(f, 2, FLATOUT_LOOKS)), 0x60402000u | 50);
	EXPECT_EQ(Value(f, 1, FLATOUT_LOOKS) & 0xff, 75);

	PutWide(mem, NAMES + 2 * 0x100, "JOS\xe9 X");
	mem.Put<u32>(Driver(2) + 0x4b0, 0x80ff7f80);
	f = mem.Read(GAME);
	EXPECT_EQ(Name(f, 0), "JOS") << "a letter that the page's have not";
	EXPECT_EQ(static_cast<u32>(Value(f, 0, FLATOUT_LOOKS)) >> 8, 0xfffeffu);

	mem.Put<u32>(Entry(0) + 0x38, 1);
	mem.Put<u32>(Entry(3) + 0x3c, 1);
	mem.Put(Entry(3) + 0x2c, 1.08f);
	mem.Put<u32>(Entry(2) + 0x48, 3);
	mem.Put<s32>(RACE + 0x20, -3000);
	f = mem.Read(GAME);
	EXPECT_EQ(Value(f, 0, FLATOUT_IS) & 0xff, FLATOUT_FINISHED);
	EXPECT_EQ(Value(f, 3, FLATOUT_IS) & 0xff, FLATOUT_OUT);
	EXPECT_EQ(Value(f, 3, FLATOUT_LOOKS) & 0xff, 0) << "nothing is left of a wreck";
	EXPECT_EQ(f[Lap], 3) << "there is no fourth one";
	EXPECT_EQ(f[LapTime], 0) << "before the start";
}

TEST(GamePanels, FlatOut2HasNoMoreThanEightDrivers)
{
	GuestMemory mem = Racing();
	for (u32 i = COUNT; i < 40; i++)
	{
		mem.Put(DRIVER_LIST + i * 4, Driver(1));
		mem.Put(ENTRY_LIST + i * 4, Entry(0));
	}
	mem.Put(DRIVERS + 8, DRIVER_LIST + 40 * 4);
	mem.Put(RACE + 8, ENTRY_LIST + 40 * 4);
	EXPECT_EQ(mem.Read(GAME)[Cars], 8);
}

TEST(GamePanels, FlatOut2TurnsItsMapWithTheCar)
{
	GuestMemory mem = Racing();
	EXPECT_EQ(mem.Read(GAME)[Turned], -900) << "he goes to the right";
	for (const s32 degrees : {0, 30, -45, -120, 179})
	{
		const float angle = degrees * 3.14159265f / 180;
		mem.Put(Car(0) + 0x1b0, .7f * std::sin(angle)); // and uphill
		mem.Put(Car(0) + 0x1b8, .7f * std::cos(angle));
		EXPECT_EQ(mem.Read(GAME)[Turned], -degrees * 10);
		EXPECT_EQ(mem.Read(GAME)[Facing], (degrees + 360) % 360);
	}
	mem.Put(Car(0) + 0x1b0, 0.0f);
	mem.Put(Car(0) + 0x1b8, 0.0f);
	EXPECT_EQ(mem.Read(GAME)[Turned], KEEPS_TURN) << "straight up";
}

TEST(GamePanels, FlatOut2HasEverybodyOnTheMap)
{
	GuestMemory mem = Racing();
	Frame f = mem.Read(GAME);
	EXPECT_NE(f[Scene], 0);
	EXPECT_EQ(f[Facing], 90);
	// The game counts the drivers from the upper left corner on, the second in the race is the fifth of them.
	EXPECT_EQ(Value(f, 2, FLATOUT_STANDS), 0);
	EXPECT_EQ(static_cast<u32>(Value(f, 1, FLATOUT_STANDS)), 26214u << 16 | 52428u);
	mem.Put(Car(0) + 0x1c0, -900.0f);
	mem.Put(Car(0) + 0x1c8, -900.0f);
	mem.Put(Car(0) + 0x1b0, 0.0f);
	mem.Put(Car(0) + 0x1b8, 1.0f);
	f = mem.Read(GAME);
	EXPECT_EQ(Value(f, 2, FLATOUT_STANDS), 65535) << "beyond the map it stays at its edge";
	EXPECT_EQ(f[Facing], 0);
	PutText(mem, FILES, "data/global/map/map_forest2a.tga");
	EXPECT_NE(mem.Read(GAME)[Scene], f[Scene]) << "another course has another map";

	const std::pair<u32, u32> without[] = {{Driver(0) + 0x654, 0}, {MAP, 0}, {MAP + 0x10, 0}, {MAP + 0x25c, 0x7fc00000},
		{MAP + 0x25c, 0xc3fa0000}, {TRACK + 0x5098, 3}};
	for (const auto& [address, value] : without)
	{
		GuestMemory none = Racing();
		none.Put(address, value);
		f = none.Read(GAME);
		EXPECT_EQ(f[Valid], 1) << std::hex << address;
		EXPECT_EQ(f[Scene], 0) << std::hex << address;
		EXPECT_EQ(Value(f, 1, FLATOUT_STANDS), 0) << std::hex << address;
	}
}

TEST(GamePanels, FlatOut2ReadsADerby)
{
	GuestMemory mem = Racing();
	mem.Put<u32>(EVENT_AT + 0x6b0, 3);
	mem.Put<u32>(0x4ceaa4, 30);
	mem.Put<s32>(Entry(2) + 0x44, 52500); // the last hit
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Event], static_cast<s32>(FlatOutEvent::Derby));
	EXPECT_EQ(f[Laps], 0);
	EXPECT_EQ(f[Lap], 0);
	EXPECT_EQ(f[TimeLeft], 7500);
	EXPECT_EQ(Value(f, 2, FLATOUT_IS), FLATOUT_OWN | FLATOUT_SEEN) << "here the game shows his own car too";
	mem.Put<s32>(RACE + 0x20, 90000);
	EXPECT_EQ(mem.Read(GAME)[TimeLeft], 0);
}

TEST(GamePanels, FlatOut2ReadsAStunt)
{
	GuestMemory mem = Racing();
	// He is alone, but the list has all of them.
	mem.Put(DRIVERS + 8, DRIVER_LIST + 4);
	mem.Put<u32>(EVENT_AT + 0x6b0, 2);
	mem.Put<u32>(EVENT_AT + 0x6b4, 3);
	mem.Put<u32>(RACE + 0x28, 3);
	mem.Put<u32>(RACE + 0x30, 3);
	mem.Put(Driver(0) + 0x6e4, 0.5f);
	for (u32 who = 0; who < COUNT; who++)
		PutWide(mem, EVENT_AT + 0x7f8 + who * 0x64, std::string("DRIVER ") + static_cast<char>('A' + who));
	const float reached[] = {28.297f, 139.01f, 5.5f};
	for (u32 i = 0; i < 3; i++)
	{
		mem.Put(Entry(2) + 0x38 + i * 0x114, reached[i]);
		mem.Put<s32>(Entry(2) + 0x3c + i * 0x114, 4321 + i);
	}
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Event], static_cast<s32>(FlatOutEvent::Stunt));
	EXPECT_EQ(f[Aim], 3);
	EXPECT_EQ(f[Lap], 3);
	EXPECT_EQ(f[Laps], 3);
	EXPECT_EQ(f[Dial], 40) << "half of 1.4, in degrees";
	EXPECT_EQ(f[Cars], 5);
	EXPECT_EQ(f[Score], 550);
	EXPECT_EQ(Name(f, 2), "DRIVER A");
	EXPECT_EQ(Name(f, 1), "DRIVER E");
	EXPECT_EQ(Value(f, 2, FLATOUT_IS), FLATOUT_OWN);
	EXPECT_EQ(Value(f, 1, FLATOUT_IS), 4 << 8);
	EXPECT_EQ(Value(f, 2, FLATOUT_BEFORE), 2830) << "the game's list rounds";
	EXPECT_EQ(Value(f, 2, FLATOUT_LAST), 13901);
	mem.Put<u32>(RACE + 0x28, 1);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Score], 2829);
	EXPECT_EQ(Value(f, 2, FLATOUT_BEFORE), -1);
	EXPECT_EQ(Value(f, 2, FLATOUT_LAST), -1);
	mem.Put<u32>(EVENT_AT + 0x6b4, 10);
	EXPECT_EQ(mem.Read(GAME)[Score], 432) << "a time";
	mem.Put<u32>(EVENT_AT + 0x6b4, 2);
	EXPECT_EQ(mem.Read(GAME)[Score], 4321);
	mem.Put<u32>(EVENT_AT + 0x6b4, 9);
	EXPECT_EQ(mem.Read(GAME)[Score], 2829);

	const std::pair<u32, u32> wrong[] = {{EVENT_AT + 0x6b4, 0}, {EVENT_AT + 0x6b4, 15}, {RACE + 0x28, 0}, {RACE + 0x28, 4}, {RACE + 0x30, 11},
		{Driver(0) + 0x6e4, 0xbf800000}, {Driver(0) + 0x6e4, 0x40000000}, {Entry(3), 8}, {Entry(2), 1}, {ENTRY_LIST + 4, 0}};
	for (const auto& [address, value] : wrong)
		ExpectRejected(mem, GAME, address, value, "in a stunt");
}

TEST(GamePanels, FlatOut2Rejects)
{
	const GuestMemory good = Racing();
	const auto expect_none = [&](u32 address, u32 value, const char* what) { ExpectRejected(good, GAME, address, value, what); };
	for (const u32 pointer : {0x49dde4u, 0x49f29cu, 0x41e028u})
	{
		expect_none(pointer, 0, "in the menus");
		expect_none(pointer, 0x02000000, "beyond the memory");
	}
	expect_none(EVENT_AT + 0x6b0, 8, "a test drive");
	expect_none(EVENT_AT + 0x6b0, 1u << 31, "no kind of event");
	expect_none(RACE + 0x18, 1, "it is over");
	expect_none(Driver(0) + 0x4bc, 0, "the game does not show its display");
	expect_none(Driver(0) + 0x4b8, 0, "there is no display");
	expect_none(Driver(0) + 0x590, static_cast<u32>(-999999), "it is still loading");
	expect_none(Driver(0) + 0x54c, 4, "nobody plays");
	expect_none(Driver(1) + 0x54c, 1, "two play");
	expect_none(Driver(3) + 0x51c, 0, "a driver without a car");
	expect_none(DRIVER_LIST + 8, 0, "a driver is missing");
	expect_none(DRIVERS + 8, DRIVER_LIST + 4 * 4, "one driver less than in the race");
	expect_none(RACE + 8, ENTRY_LIST, "nobody is in the race");
	expect_none(RACE + 8, ENTRY_LIST + 4 * 4, "one less in the race than drivers");
	expect_none(ENTRY_LIST + 8, 0x02000000, "a place beyond the memory");
	expect_none(Entry(1), 5, "a driver who is not there");
	expect_none(Entry(2), 1, "the player is not in the race");
	expect_none(DISPLAY + 0xb24, 1000, "too fast");
	expect_none(DISPLAY + 0xb24, ~0u, "a speed below 0");
	expect_none(DISPLAY + 0xb2c, 10, "no such gear");
	expect_none(DISPLAY + 0xb2c, ~0u, "no such gear");
	for (const float value : {NOT_A_NUMBER, -0.5f, 1.5f})
		ExpectRejected(good, GAME, DISPLAY + 0xb28, value, "the dial");
	for (const float value : {NOT_A_NUMBER, -0.5f, 100.0f})
		ExpectRejected(good, GAME, Entry(1) + 0x2c, value, "the damage");
	ExpectRejected(good, GAME, Car(0) + 0x5ac, NOT_A_NUMBER, "the nitro");
	ExpectRejected(good, GAME, Car(0) + 0x5b0, 0.0f, "no nitro at all");
}

TEST(GamePanels, FlatOut2sDisplayLeavesTheScreenAndComesBack)
{
	const GuestMemory mem = Racing();
	ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());
	std::vector<u8> memory = mem.Bytes();
	const auto place = [&](u32 at) {
		float value;
		std::memcpy(&value, &memory[LAYOUT + at], sizeof(value));
		return value;
	};
	OwnDisplay display;
	ASSERT_TRUE(display.Update(GAME, memory, ~0u, false));
	for (const Offset& p : PLACES)
		EXPECT_GT(std::abs(place(p.at)), 1000.0f) << std::hex << p.at;
	EXPECT_EQ(place(END_SIZE - LAYOUT), 0.0f) << "nor is there an end of a plate";

	// Each word goes with what the page draws, and the plates need both of the numbers in front of them.
	const std::pair<Item, std::vector<u32>> parts[] = {{Item::Speed, {0x4}}, {Item::Map, {0x1d4}}, {Item::Foe, {0xcc}},
		{Item::Rank, {0x280, 0x288}}, {Item::Lap, {0x290, 0x298}}};
	for (const auto& [item, words] : parts)
	{
		memory = mem.Bytes();
		ASSERT_TRUE(OwnDisplay().Update(GAME, memory, Bit(item), false));
		for (const Offset& p : PLACES)
			EXPECT_EQ(place(p.at) != p.value, std::find(words.begin(), words.end(), p.at) != words.end()) << std::hex << p.at;
	}
}

TEST(GamePanels, FlatOut2sOtherEventsHaveOtherPartsOnTheScreen)
{
	const auto expect_gone = [](GuestMemory mem, std::span<const Offset> places, std::initializer_list<u32> staying) {
		const std::vector<u8> before = mem.Bytes();
		ExpectTheReaderDoesNotNotice(GAME, before);
		ASSERT_TRUE(OwnDisplay().Update(GAME, mem.Bytes(), ~0u, false));
		for (u32 at = 0; at < 0x400; at += 4)
		{
			const bool known = std::any_of(places.begin(), places.end(), [&](const Offset& p) { return p.at == at; });
			const bool stays = std::find(staying.begin(), staying.end(), at) != staying.end();
			EXPECT_EQ(std::memcmp(&mem.Bytes()[LAYOUT + at], &before[LAYOUT + at], 4) != 0, known && !stays) << std::hex << at;
		}
	};
	GuestMemory derby = Racing();
	derby.Put<u32>(EVENT_AT + 0x6b0, 3);
	expect_gone(derby, DERBY_PLACES, {});
	GuestMemory stunt = Racing();
	stunt.Put<u32>(EVENT_AT + 0x6b0, 2);
	stunt.Put<u32>(RACE + 0x28, 1);
	stunt.Put<u32>(RACE + 0x30, 3);
	for (u32 number = 1; number <= 14; number++)
	{
		stunt.Put(EVENT_AT + 0x6b4, number);
		if (number == 1 || number == 6 || number == 8 || number == 11 || number == 14)
			expect_gone(stunt, STUNT_PLACES, {0x23c, 0x240, 0x2b0, 0x2b8, 0x2c0, 0x2c8});
		else
			expect_gone(stunt, STUNT_PLACES, {});
	}
}

TEST(GamePanels, FlatOut2sDisplayComesBackInAStateThatWasSavedWithoutIt)
{
	const GuestMemory mem = Racing();
	std::vector<u8> memory = mem.Bytes();
	OwnDisplay display;
	ASSERT_TRUE(display.Update(GAME, memory, ~0u, false));
	OwnDisplay loaded = AfterLoading();
	EXPECT_TRUE(loaded.Update(GAME, memory, 0, false));
	EXPECT_EQ(memory, mem.Bytes());
	for (const u32 found_by : {0x49dde4u, 0x49f29cu, 0x41e028u, Driver(0) + 0x4bc, DISPLAY + 0x6c})
		ExpectItemsComeBackWithout(GAME, memory, found_by, 0);
	// The words are the game's again after a race: it empties them, and later has the next ones there.
	ASSERT_TRUE(display.Update(GAME, memory, ~0u, false));
	std::memset(&memory[LAYOUT], 0, 0x400);
	std::memset(&memory[END_SIZE], 0, 8);
	const std::vector<u8> before = memory;
	EXPECT_FALSE(display.Update(GAME, memory, ~0u, false));
	EXPECT_FALSE(display.Update(GAME, memory, 0, false));
	EXPECT_EQ(memory, before);
}

TEST(GamePanels, FlatOut2sDisplayStaysWhereItIsNotKnown)
{
	for (const Offset& p : PLACES)
	{
		GuestMemory mem = Racing();
		mem.Put(LAYOUT + p.at, p.value + 1);
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ~0u, false)) << std::hex << p.at;
	}
	for (const auto& [address, value] : {std::pair<u32, u32>{DISPLAY + 0x6c, 0}, {PLATE_END + 4, 0}, {END_SIZE, 1}, {Driver(0) + 0x4bc, 0}})
	{
		GuestMemory mem = Racing();
		mem.Put(address, value);
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ~0u, false)) << std::hex << address;
	}
	GuestMemory mem = Racing();
	mem.Put<u32>(EVENT_AT + 0x6b0, 1);
	EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ~0u, false)) << "another kind of event";
	mem = Racing();
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ~0u, true)) << "in hardcore mode";
}

TEST(GamePanelArt, DrawsTheMapOfFlatOut2)
{
	const std::vector<Picture> found = Pictures(WithPictures());
	const Picture *frame = Find(found, "frame"), *course = Find(found, "course");
	ASSERT_TRUE(frame && course);
	// The road and two pixels around it, eight times as large.
	const float part[] = {62.0f / 256, 30.0f / 256, 194.0f / 256, 66.0f / 256};
	for (u32 i = 0; i < 4; i++)
	{
		const u32 bits = frame->pixels[2 * i] << 16 | (frame->pixels[2 * i + 1] & 0xffff);
		float value;
		std::memcpy(&value, &bits, sizeof(bits));
		EXPECT_EQ(value, part[i]);
	}
	ASSERT_EQ(course->width, 132 * 8);
	ASSERT_EQ(course->height, 36 * 8);
	EXPECT_EQ(course->pixels[18 * 8 * course->width + 66 * 8], 0xffffffffu) << "all of the road is solid";
	EXPECT_EQ(course->pixels[4 * course->width + 66 * 8] >> 24, 0u) << "beside the road";
}

TEST(GamePanelArt, TakesTheLettersAndTheFacesOfFlatOut2)
{
	const std::vector<Picture> found = Pictures(WithPictures());
	const Picture *gold = Find(found, "gold"), *capitals = Find(found, "capitals"), *faces = Find(found, "faces");
	ASSERT_TRUE(gold && capitals && faces);
	ExpectMadeUpPicture(*faces, 256, 256, 8);
	ASSERT_EQ(gold->width, 11 * 120);
	ASSERT_EQ(gold->height, 4 * 153);
	ASSERT_EQ(capitals->width, 11 * 80);
	ASSERT_EQ(capitals->height, 4 * 102);
	for (u32 i = 0; i < SIGNS.size(); i++)
	{
		// The block begins one pixel further right than in the font.
		const auto at = [&](const Picture& p, int k, int x, int y) {
			return p.pixels[(i / 11 * 51 + y) * k * p.width + (i % 11 * 40 + x) * k];
		};
		EXPECT_EQ(at(*gold, 3, 15, 25), 0xffffa000u) << SIGNS[i];
		EXPECT_EQ(at(*capitals, 2, 15, 25), 0xffffffffu) << SIGNS[i];
		for (const Picture* p : {gold, capitals})
		{
			const int k = p == gold ? 3 : 2;
			EXPECT_EQ(at(*p, k, 2, 25) >> 24, 0u) << SIGNS[i];
			EXPECT_EQ(at(*p, k, 15, 45) >> 24, 0u) << SIGNS[i];
			EXPECT_EQ(at(*p, k, 34, 25) >> 24, 0u) << "the next letter does not show";
		}
	}
}

TEST(GamePanelArt, HasNoPicturesOfFlatOut2ThatAreNotThere)
{
	const GuestMemory good = WithPictures();
	const auto expect_without = [&](u32 address, u32 value, std::initializer_list<const char*> missing) {
		SCOPED_TRACE(testing::Message() << std::hex << address);
		GuestMemory bad = good;
		bad.Put(address, value);
		const std::vector<Picture> found = Pictures(bad);
		for (const char* name : {"course", "frame", "gold", "capitals", "faces"})
			EXPECT_EQ(!Find(found, name), std::find_if(missing.begin(), missing.end(), [&](const char* m) { return !std::strcmp(m, name); }) != missing.end()) << name;
	};
	expect_without(MAP, 0, {"course", "frame"});
	expect_without(MAP + 0x10, 0, {"course", "frame"});
	expect_without(MAP_PICTURE + 0x2c, 1000, {"course", "frame"});
	expect_without(MAP_PICTURE + 0x154, 0, {"course", "frame"});
	expect_without(MAP_PICTURE + 0x8c, 0x21fff000, {"course", "frame"});
	expect_without(MAP_PICTURE + 0x134, 0x40, {"course", "frame"});
	expect_without(PICTURES, 0, {"faces"});
	expect_without(PICTURES_IN_USE + 0x100 + 0x1c, 0, {"faces"});
	GuestMemory ring = good;
	ring.Put(PICTURES_IN_USE, PICTURES_IN_USE);
	PutText(ring, FILES + 0x100, "data/overlay/another.tga");
	EXPECT_FALSE(Find(Pictures(ring), "faces")) << "a ring that does not come back is left after a while";
	expect_without(0x49e9b4, 0, {"gold", "capitals"});
	expect_without(FONT_LIST + 0x144, 1, {"gold", "capitals"});
	expect_without(FONT_LIST + 0x400 + 0x40, 0, {"gold", "capitals"});
}

TEST(GamePanelArt, SurvivesAnythingInFlatOut2)
{
	const GuestMemory good = WithPictures();
	u32 random = 1;
	const auto next = [&]() {
		random = random * 1664525 + 1013904223;
		return random >> 8;
	};
	const std::pair<u32, u32> places[] = {{MAP, 0x20}, {MAP_PICTURE + 0x1c, 0x140}, {PICTURES, 0xc}, {PICTURES_IN_USE, 0x260},
		{FONT_LIST, 0x24}, {FONT_LIST + 0x400, 0x500},
		{FONT_LIST + 0x1400, 4}, {FONT_LIST + 0x1800, 0x160}, {RACE, 0x34}, {DRIVERS, 0xc}, {DRIVER_LIST, 20}, {ENTRY_LIST, 20}, {Entry(0), 0x90}, {Driver(0) + 0x4b0, 0x100}};
	for (int round = 0; round < 90; round++)
	{
		GuestMemory mem = good;
		for (int n = 0; n <= round / 30; n++)
		{
			const auto& [start, size] = places[(round + n) % std::size(places)];
			mem.Put(start + next() % (size / 4) * 4, round % 3 ? next() * 257 : next() % 0x02000000);
		}
		Pictures(mem);
		mem.Read(GAME);
		OwnDisplay display;
		display.Update(GAME, mem.Bytes(), ~0u, false);
	}
}

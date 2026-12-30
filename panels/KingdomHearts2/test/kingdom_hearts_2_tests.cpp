// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The panel of Kingdom Hearts II Final Mix+.

#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <map>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::KingdomHearts2;
	constexpr u32 SORA = 0x01000000, UPPER = 0x01010000, LOWER = 0x01020000, RADAR = 0x01030000, CHARACTERS = 0x01040000;
	constexpr u32 MAP = 0x01100000, FACES = 0x01200000;
	constexpr u32 UNIT = 0x1c6c750, UPPER_UNIT = 0x1c6c280, LOWER_UNIT = 0x1c6c4e8;
	constexpr u32 AREA = DISC_PART << 1, FACE = DISC_PART << 2, DISPLAY = DISC_PART << 3;
	constexpr u32 SHEET = 0x3d46e0, KEY = 0x34ac40;

	void PutCharacter(GuestMemory& mem, u32 pointer, u32 gauge, u32 type, u32 number, u32 unit)
	{
		const u32 character = CHARACTERS + number * 0x1000;
		mem.Put(pointer, gauge);
		mem.Put(gauge, type);
		mem.Put(gauge + 0x34, character);
		mem.Put(character + 0x48c, unit);
		mem.Put(character + 0x7b0, FACES + number * 0x10000);
		mem.Put(unit + 0x25c, character);
	}

	/// Walking through a room of Hollow Bastion with both friends.
	GuestMemory Playing()
	{
		GuestMemory mem;
		std::memcpy(&mem.Bytes()[0x32bb30], "KH2J:", 6);
		mem.Put<u8>(0x32bae0, 4);
		mem.Put<u8>(0x32bae1, 9);
		PutCharacter(mem, 0x3485ec, SORA, 0x34a920, 0, UNIT);
		PutCharacter(mem, 0x3485f4, UPPER, 0x34a848, 1, UPPER_UNIT);
		PutCharacter(mem, 0x3485f0, LOWER, 0x34a848, 2, LOWER_UNIT);
		const auto unit = [&](u32 at, u32 health, u32 most, u32 magic, u32 magic_most) {
			mem.Put(at, health);
			mem.Put(at + 4, most);
			mem.Put(at + 0x180, magic);
			mem.Put(at + 0x184, magic_most);
		};
		unit(UNIT, 17, 20, 80, 100);
		unit(UPPER_UNIT, 30, 40, 5, 50);
		unit(LOWER_UNIT, 0, 28, 90, 100);
		mem.Put<u8>(UNIT + 0x1af, 1);
		mem.Put<u8>(UNIT + 0x1b0, 35);
		mem.Put<u8>(UNIT + 0x1b1, 2);
		mem.Put<u8>(UNIT + 0x1b2, 3);

		mem.Put(0x34ae80, RADAR);
		mem.Put(RADAR, 0x34af08u);
		mem.Put(RADAR + 0xba0, MAP);
		mem.Put(RADAR + 0xbb4, 39.0625f);
		mem.Put<u8>(RADAR + 0xbd0, 1);
		mem.Put(0x34e948, CHARACTERS);
		mem.Put(CHARACTERS + 0x540, 400.0f);
		mem.Put(CHARACTERS + 0x548, -3050.0f);
		mem.Put(CHARACTERS + 0x550, 1.0f);
		mem.Put(CHARACTERS + 0x558, 0.0f);
		mem.Put<u8>(0x1c61af4, 1);
		mem.Put<u32>(0x32fcd4, 8);
		mem.Put<u32>(MAP, 0x324d4954);
		mem.Put<u32>(MAP + 0x20, 0x04040100);
		mem.Put<u32>(MAP + 0x24, 512 << 16 | 512);
		return mem;
	}

	std::map<std::string, Picture> PicturesIn(const GuestMemory& mem, u32 wanted)
	{
		GuestMemory copy = mem;
		std::vector<Snapshot> shots = TexturesInMemory(GAME, wanted);
		CaptureMain(shots, copy.Bytes());
		Collector out;
		PublishTextures(shots, out.Sink());
		std::map<std::string, Picture> pictures;
		for (const Picture& picture : out.pictures)
			pictures[picture.name] = picture;
		return pictures;
	}

	/// Whether the page is content with an answer without some pictures, and which ones it takes away then.
	std::pair<bool, std::vector<std::string>> TakenAway(const GuestMemory& mem, u32 wanted)
	{
		GuestMemory copy = mem;
		std::vector<Snapshot> shots = TexturesInMemory(GAME, wanted);
		CaptureMain(shots, copy.Bytes());
		Collector out;
		const bool all = PublishTextures(shots, out.Sink()) == wanted;
		return {all, out.gone};
	}

	/// A picture as the game keeps it, one colour for each value of its pixels: the value is in the red.
	void PutImage(GuestMemory& mem, u32 at, u32 width, u32 height, const auto& pixel)
	{
		mem.Put<u32>(at, 0x44474d49);
		mem.Put<u32>(at + 8, 0x40);
		mem.Put<u32>(at + 0x10, 0x40 + width * height);
		mem.Put<u32>(at + 0x1c, height << 16 | width);
		mem.Put<u16>(at + 0x26, 0x13);
		mem.Put<u32>(at + 0x3c, 3);
		for (u32 i = 0; i < width * height; i++)
			mem.Put<u8>(at + 0x40 + i, pixel(i % width, i / width));
		for (u32 i = 0; i < 256; i++)
			mem.Put<u32>(at + 0x40 + width * height + ((i & ~24) | ((i & 8) << 1) | ((i & 16) >> 1)) * 4, 0x80404000 | i);
	}

	/// The archive of a character's movements, with another entry before the face.
	void PutFace(GuestMemory& mem, u32 number, u32 width, u32 height)
	{
		const u32 archive = FACES + number * 0x10000;
		mem.Put<u32>(archive, 0x01524142);
		mem.Put<u32>(archive + 4, 3);
		mem.Put<u32>(archive + 0x10, 0x19);
		mem.Put<u32>(archive + 0x14, 0x65636166);
		mem.Put<u32>(archive + 0x20, 0x18);
		mem.Put<u32>(archive + 0x24, 0x65636167);
		mem.Put<u32>(archive + 0x30, 0x18);
		mem.Put<u32>(archive + 0x34, 0x65636166);
		mem.Put<u32>(archive + 0x38, archive + 0x100);
		PutImage(mem, archive + 0x100, width, height, [=](u32 x, u32 y) { return x < 70 ? 1 + number : x < 140 ? 100 : x < 142 ? 0 : 200; });
	}
} // namespace

TEST(GamePanels, KingdomHearts2)
{
	const GuestMemory good = Playing();
	const Frame f = good.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 17);
	EXPECT_EQ(f[Capacity], 20);
	EXPECT_EQ(f[Magic], 80);
	EXPECT_EQ(f[MagicCap], 100);
	EXPECT_EQ(f[Charging], 0);
	EXPECT_EQ(f[Shown], 3);
	EXPECT_EQ(f[Changed], 1);
	EXPECT_EQ(f[Energy], 350);
	EXPECT_EQ(f[Level], 2);
	EXPECT_EQ(f[Condition], 0);
	EXPECT_EQ(f[Scene], 0x409);
	EXPECT_EQ(f[Members], 2);
	EXPECT_EQ(f[Points], 30 << 16 | 40);
	EXPECT_EQ(f[Points + 1], 5 << 16 | 50);
	EXPECT_EQ(f[Points + 2], 0);
	EXPECT_EQ(f[Points + 3], 28);
	EXPECT_EQ(f[Points + 4], 90 << 16 | 100);
	EXPECT_EQ(f[Points + 5], 1);
	EXPECT_EQ(f[Radar], 1);
	EXPECT_EQ(f[East], 102);
	EXPECT_EQ(f[North], -781);
	EXPECT_EQ(f[Facing], 90);
	EXPECT_NE(f[Room], 0);

	ExpectRejected<u8>(good, GAME, 0x32bb30, 'X', "no game");
	ExpectRejected<u32>(good, GAME, 0x32ba04, 1, "the pause or the menu");
	ExpectRejected<u32>(good, GAME, SORA + 0xc, 0x142, "a film");
	ExpectRejected<u32>(good, GAME, SORA + 0xc, 0x40, "no gauge");
	ExpectRejected<u32>(good, GAME, SORA, 0x34a848, "another class");
	ExpectRejected<u32>(good, GAME, SORA + 0x34, 0, "nobody");
	ExpectRejected<u32>(good, GAME, CHARACTERS + 0x48c, 0, "nobody");
	ExpectRejected<u32>(good, GAME, UNIT + 0x25c, 0x01000004, "somebody else");
	for (const u32 wild : {0u, 3u, 0x02000000u, 0xffffffffu})
		ExpectRejected<u32>(good, GAME, 0x3485ec, wild, "a wild pointer");
	ExpectRejected<s32>(good, GAME, UNIT, 21, "too much health");
	ExpectRejected<s32>(good, GAME, UNIT, -1, "less than none");
	ExpectRejected<s32>(good, GAME, UNIT + 4, 0, "no health");
	ExpectRejected<s32>(good, GAME, UNIT + 4, 256, "too much health");
	ExpectRejected<s32>(good, GAME, UNIT + 0x180, 101, "too much magic");
	ExpectRejected<s32>(good, GAME, UNIT + 0x180, -1, "less than none");
	ExpectRejected<s32>(good, GAME, UNIT + 0x184, 256, "too much magic");
	ExpectRejected<u8>(good, GAME, UNIT + 0x1b0, 101, "too much drive");
	ExpectRejected<u8>(good, GAME, UNIT + 0x1b1, 4, "too much drive");
	ExpectRejected<u8>(good, GAME, UNIT + 0x1b2, 10, "too much drive");
	ExpectRejected<u8>(good, GAME, UNIT + 0x1af, 9, "no such state");
	ExpectRejected<u32>(good, GAME, UPPER_UNIT, 41, "too much health of a friend");
	ExpectRejected<u32>(good, GAME, LOWER_UNIT + 4, 0, "a friend without health");
	ExpectRejected<u32>(good, GAME, LOWER_UNIT + 0x180, 101, "too much magic of a friend");
}

TEST(GamePanels, KingdomHearts2ShowsTheDriveAsTheGameDoes)
{
	GuestMemory mem = Playing();
	mem.Put<u8>(UNIT + 0x1b1, 3);
	EXPECT_EQ(mem.Read(GAME)[Condition], 1) << "all there is";
	for (const u8 without : {0, 4})
	{
		mem.Put<u8>(UNIT + 0x1af, without);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Changed], 0);
		EXPECT_EQ(f[Level], 0);
	}

	// A form and a friend he has called have parts of time.
	for (const u8 state : {2, 3})
	{
		mem.Put<u8>(UNIT + 0x1af, state);
		mem.Put<u8>(UNIT + 0x1b3, 4);
		mem.Put(UNIT + 0x1b8, 2000.0f);
		for (const auto& [left, whole, part] : {std::tuple(2000.0f, 3, 1000), {1999.0f, 3, 998}, {1125.0f, 2, 250}, {499.0f, 0, 998}, {0.0f, 0, 0}})
		{
			mem.Put(UNIT + 0x1b4, left);
			const Frame f = mem.Read(GAME);
			EXPECT_EQ(f[Changed], state);
			EXPECT_EQ(f[Level], whole) << left;
			EXPECT_EQ(f[Energy], part) << left;
			EXPECT_EQ(f[Condition], 0);
		}
		ExpectRejected(mem, GAME, UNIT + 0x1b4, 2001.0f, "more time than there is");
		ExpectRejected(mem, GAME, UNIT + 0x1b4, -1.0f, "less than none");
		ExpectRejected(mem, GAME, UNIT + 0x1b4, NOT_A_NUMBER, "no time");
		ExpectRejected(mem, GAME, UNIT + 0x1b8, NOT_A_NUMBER, "no time");
		ExpectRejected<u8>(mem, GAME, UNIT + 0x1af, 5, "no such state");
		ExpectRejected<u8>(mem, GAME, UNIT + 0x1b3, 0, "no parts");
		ExpectRejected<u8>(mem, GAME, UNIT + 0x1b3, 10, "too many parts");
	}
}

TEST(GamePanels, KingdomHearts2ShowsMagicComeBack)
{
	GuestMemory mem = Playing();
	mem.Put<s32>(UNIT + 0x180, 0);
	mem.Put(UNIT + 0x1c0, 1200.0f);
	for (const auto& [left, part] : {std::pair(1200.0f, 1000), {300.0f, 250}, {0.0f, 1}, {1201.0f, 0}, {NOT_A_NUMBER, 0}})
	{
		mem.Put(UNIT + 0x1bc, left);
		EXPECT_EQ(mem.Read(GAME)[Charging], part) << left;
	}
}

TEST(GamePanels, KingdomHearts2ShowsOnlyThePiecesTheGameHas)
{
	for (const auto& [piece, shown, drive] : {std::tuple(0x1bccu, 2, 1), {0x28acu, 1, 1}, {0x2d80u, 3, 0}})
	{
		GuestMemory mem = Playing();
		mem.Put<u32>(SORA + piece + 0xc, 0x84c);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Shown], shown) << piece;
		EXPECT_EQ(f[Changed], drive) << piece;
	}
	// Alone, and with one friend.
	GuestMemory mem = Playing();
	mem.Put<u32>(UPPER + 0xc, 0x40);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Members], 1);
	EXPECT_EQ(f[Points], 28);
	EXPECT_EQ(f[Points + 2], 1);
	EXPECT_NE(f[Face], Playing().Read(GAME)[Face]);
	mem.Put<u32>(LOWER + 0x34, 0);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Members], 0);
	EXPECT_EQ(f[Points], 0);
}

TEST(GamePanels, KingdomHearts2ShowsTheMapOnlyWhenTheGameDoes)
{
	const GuestMemory good = Playing();
	const auto hidden = [&](u32 address, auto value, const char* what) {
		GuestMemory mem = good;
		mem.Put(address, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1) << what;
		EXPECT_EQ(f[Radar], 0) << what;
		EXPECT_EQ(f[Room], 0) << what;
		EXPECT_EQ(f[East], 0) << what;
	};
	hidden(0x1c61af4, u8(0), "a room without its map");
	hidden(0x1c61af5, u8(1), "a map that is kept back");
	hidden(0x32fcd4, u32(0xfffffff7), "the option");
	hidden(0x34f240, u32(0x8000), "a fight");
	hidden(0x1c61958, u32(2), "a fight");
	hidden(RADAR + 0xbd0, u8(0), "switched off");
	hidden(RADAR + 0xc, u32(0x142), "a film");
	hidden(RADAR, u32(0x34a920), "another object");
	hidden(0x34ae80, u32(0), "no map");
	hidden(0x34e948, u32(0), "no leader");
	hidden(RADAR + 0xba0, u32(0), "no picture");
	hidden(MAP, u32(0), "another file");
	hidden(MAP + 0x24, u32(256 << 16 | 512), "another size");
	for (const u32 address : {RADAR + 0xbb4, CHARACTERS + 0x540, CHARACTERS + 0x548, CHARACTERS + 0x550, CHARACTERS + 0x558})
	{
		ExpectRejected(good, GAME, address, NOT_A_NUMBER, "no place");
		ExpectRejected(good, GAME, address, 1e9f, "far away");
	}
	ExpectRejected(good, GAME, RADAR + 0xbb4, 0.0f, "no scale");

	GuestMemory mem = good;
	mem.Put<u32>(0x01fe0000, 0x324d4954);
	mem.Put<u32>(0x01fe0024, 512 << 16 | 512);
	mem.Put<u32>(RADAR + 0xba0, 0x01fe0000);
	EXPECT_EQ(mem.Read(GAME)[Radar], 0) << "a picture that is partly outside the memory";
}

TEST(GamePanels, KingdomHearts2TellsTheMapsApart)
{
	const GuestMemory good = Playing();
	const s32 stamp = good.Read(GAME)[Room];
	GuestMemory mem = good;
	mem.Put<u8>(MAP + 0x40 + 248 * 256 + 5, 9);
	EXPECT_NE(mem.Read(GAME)[Room], stamp) << "a pixel";
	mem = good;
	mem.Put<u8>(MAP + 0x40 + 512 * 256 + 5, 9);
	EXPECT_NE(mem.Read(GAME)[Room], stamp) << "a colour";
}

TEST(GamePanels, KingdomHearts2CountsTheTurnFromTheTop)
{
	for (const s32 degrees : {0, 45, 90, 180, 270, 359})
	{
		GuestMemory mem = Playing();
		mem.Put(CHARACTERS + 0x550, std::sin(degrees * 0.0174533f));
		mem.Put(CHARACTERS + 0x558, std::cos(degrees * 0.0174533f));
		EXPECT_EQ(mem.Read(GAME)[Facing], degrees);
	}
}

namespace
{
	constexpr u32 SORAS[] = {0x40, 0x1a30, 0x1bcc, 0x1d68, 0x1f04, 0x20a0, 0x223c, 0x23d8, 0x2574, 0x2710, 0x28ac, 0x2a48, 0x2be4, 0x2d80, 0x2f1c, 0x30b8, 0x3260,
		0x33b0, 0x3600, 0x3850, 0x3aa0};
	constexpr u32 FRIENDS[] = {0x40, 0x394, 0x530, 0x6cc, 0x868, 0xa10, 0xc60, 0xeb0, 0x1100, 0x1350};

	void Hide(GuestMemory& mem, u32 piece) { mem.Bytes()[piece + 0xc] |= 2; }
} // namespace

TEST(GamePanels, KingdomHearts2sGaugesLeaveTheScreen)
{
	ExpectTheReaderDoesNotNotice(GAME, Playing().Bytes());
	for (const Item item : {Item::Health, Item::Magic, Item::Energy})
	{
		GuestMemory mem = Playing();
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), Bit(item), false)) << "the three go together";
	}

	const auto effect = [](GuestMemory& mem) { mem.Put<u32>(SORA + 0x394 + 6 * 0x198, 0x347e60); };
	for (int which = 0; which < 3; which++)
	{
		GuestMemory mem = Playing();
		effect(mem);
		const GuestMemory before = mem;
		GuestMemory expected = mem;
		u32 items = Bit(Item::Map);
		if (which == 0)
		{
			items = Bit(Item::Health) | Bit(Item::Magic) | Bit(Item::Energy);
			for (const u32 piece : SORAS)
				Hide(expected, SORA + piece);
			Hide(expected, SORA + 0x394 + 6 * 0x198);
		}
		else if (which == 1)
		{
			items = Bit(Item::Party);
			for (const u32 piece : FRIENDS)
			{
				Hide(expected, UPPER + piece);
				Hide(expected, LOWER + piece);
			}
		}
		else
			Hide(expected, RADAR);
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), items, false));
		EXPECT_EQ(mem.Bytes(), expected.Bytes()) << which;

		// They come back in a state that was saved without them.
		EXPECT_TRUE(AfterLoading().Update(GAME, mem.Bytes(), 0, false));
		EXPECT_EQ(mem.Bytes(), before.Bytes()) << which;
	}
}

TEST(GamePanels, KingdomHearts2sFilmsKeepTheirOwnFlags)
{
	GuestMemory mem = Playing();
	for (const u32 piece : SORAS)
		mem.Put<u32>(SORA + piece + 0xc, 0x942);
	mem.Put<u32>(SORA + 0xc, 0x142);
	mem.Put<u32>(0x3485f0, 0);
	mem.Put<u32>(0x3485f4, 0x01ffe000);
	mem.Put<u32>(0x34ae80, 3);
	const std::vector<u8> before = mem.Bytes();
	EXPECT_FALSE(AfterLoading().Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), before);
}

TEST(GamePanelArt, DrawsTheMapOfKingdomHearts2)
{
	GuestMemory good = Playing();
	// A room from 100, 60 to 300, 200, in the colour 5.
	const auto room = [](int x, int y) { return x >= 100 && x < 300 && y >= 60 && y < 200; };
	for (int i = 0; i < 512 * 512; i += 2)
		good.Put<u8>(MAP + 0x40 + i / 2, room(i % 512, i / 512) ? 0x55 : 0);
	for (u32 i = 0; i < 16; i++)
		good.Put<u32>(MAP + 0x20040 + i * 4, 0x40102000 | i);
	std::map<std::string, Picture> pictures = PicturesIn(good, AREA);
	ASSERT_EQ(pictures.size(), 3u);
	EXPECT_EQ(pictures["land"].pixels, std::vector<u32>{0xff002010});
	const Picture area = pictures["area"];
	ASSERT_EQ(area.pixels.size(), 512u * 512);
	int wrong = 0;
	for (int i = 0; i < 512 * 512; i++)
		wrong += area.pixels[i] != (room(i % 512, i / 512) ? 0xff052010 : 0xff002010);
	EXPECT_EQ(wrong, 0);
	const std::vector<u32> numbers = pictures["extent"].pixels;
	ASSERT_EQ(numbers.size(), 8u);
	constexpr float expected[] = {200 - 256, 130 - 256, 200, 140};
	for (int i = 0; i < 4; i++)
		EXPECT_EQ(std::bit_cast<float>(numbers[i * 2] << 16 | (numbers[i * 2 + 1] & 0xffff)), expected[i]);

	GuestMemory mem = good;
	mem.Put<u8>(MAP + 0x23, 6);
	pictures = PicturesIn(mem, AREA);
	EXPECT_EQ(pictures.size(), 3u);
	EXPECT_NE(pictures["area"].pixels, area.pixels) << "the other arrangement";
	mem.Put<u8>(MAP + 0x23, 5);
	EXPECT_TRUE(PicturesIn(mem, AREA).empty()) << "an unknown arrangement";
	mem = good;
	mem.Put<u32>(MAP, 0);
	EXPECT_TRUE(PicturesIn(mem, AREA).empty()) << "another file";
	mem = good;
	mem.Put<u32>(RADAR, 0);
	EXPECT_TRUE(PicturesIn(mem, AREA).empty()) << "another object";
	mem = good;
	std::fill_n(mem.Bytes().begin() + MAP + 0x40, 512 * 256, 0);
	EXPECT_TRUE(PicturesIn(mem, AREA).empty()) << "nothing on it";
}

TEST(GamePanelArt, KingdomHearts2HasRoomsWithoutAMap)
{
	const std::vector<std::string> area = {"area"};
	for (const auto& [address, value] : {std::pair{0x34ae80u, 0u}, {RADAR, 0u}, {RADAR + 0xba0, 0u}, {MAP, 0u}})
	{
		GuestMemory mem = Playing();
		mem.Put(address, value);
		EXPECT_EQ(TakenAway(mem, AREA), std::pair(true, area)) << std::hex << address;
	}
	EXPECT_EQ(TakenAway(GuestMemory(), AREA), std::pair(false, std::vector<std::string>())) << "no game";
	GuestMemory odd = Playing();
	odd.Put<u8>(MAP + 0x23, 5);
	EXPECT_EQ(TakenAway(odd, AREA), std::pair(false, std::vector<std::string>())) << "there is one, which the page asks for again";
}

TEST(GamePanelArt, FindsTheFacesOfKingdomHearts2)
{
	GuestMemory good = Playing();
	PutFace(good, 0, 256, 128);
	PutFace(good, 1, 48, 48);
	PutFace(good, 2, 48, 48);
	std::map<std::string, Picture> pictures = PicturesIn(good, FACE);
	ASSERT_EQ(pictures.size(), 7u);
	const auto all = [&](const char* name, int width, int height, u32 colour) {
		EXPECT_EQ(pictures[name].width, width) << name;
		EXPECT_EQ(pictures[name].height, height) << name;
		EXPECT_EQ(std::count(pictures[name].pixels.begin(), pictures[name].pixels.end(), colour), width * height) << name;
	};
	all("sora0", 70, 95, 0xff014040);
	all("sora1", 70, 95, 0xff644040);
	all("sora2", 70, 95, 0xffc84040);
	all("friend0", 48, 48, 0xff024040);
	all("friend1", 48, 48, 0xff034040);
	all("down0", 48, 48, 0xff02100c);
	all("down1", 48, 48, 0xff03100c);

	const auto found = [&](u32 address, u32 value) {
		GuestMemory mem = good;
		mem.Put(address, value);
		return PicturesIn(mem, FACE).size();
	};
	EXPECT_EQ(found(UPPER + 0xc, 0x40), 5u) << "a friend who is away";
	EXPECT_EQ(found(FACES + 0x10030, 0x17), 5u) << "no face";
	EXPECT_EQ(found(FACES + 0x1011c, 32 << 16 | 32), 5u) << "another size";
	EXPECT_EQ(found(FACES + 0x10110, 0x40), 5u) << "colours in another place";
	EXPECT_EQ(found(FACES + 0x10100, 0), 5u) << "no picture";
	EXPECT_EQ(found(FACES + 0x10124, 0), 5u) << "another kind of picture";
	EXPECT_EQ(found(FACES + 0x10000, 0), 5u) << "no archive";
	EXPECT_EQ(found(FACES + 0x10004, 1000), 5u) << "a wild archive";
	EXPECT_EQ(found(FACES + 0x38, 0x01fffff0), 0u) << "Sora's own";
	EXPECT_EQ(found(FACES + 0x38, 0x01ffe000), 0u) << "Sora's own, partly outside the memory";
	EXPECT_EQ(found(SORA + 0xc, 0x142), 0u) << "a film";

	// The page must not show the one who had the place before.
	const auto taken = [&](u32 address, u32 value) {
		GuestMemory mem = good;
		mem.Put(address, value);
		return TakenAway(mem, FACE);
	};
	EXPECT_EQ(taken(FACES + 0x10100, 0), std::pair(true, std::vector<std::string>{"friend0", "down0"})) << "the upper friend has no picture";
	EXPECT_EQ(taken(FACES + 0x20000, 0), std::pair(true, std::vector<std::string>{"friend1", "down1"})) << "the lower one";
	EXPECT_EQ(taken(UPPER + 0xc, 0x40), std::pair(true, std::vector<std::string>())) << "away for a while";
}

TEST(GamePanelArt, TakesTheGaugesOfKingdomHearts2ByTheirChecksum)
{
	GuestMemory good = Playing();
	good.Put<u32>(SHEET, 0x44474d49);
	ForceChecksum(std::span(good.Bytes()).subspan(SHEET + 0x40, 0x10000), 0x861b94b9);
	ForceChecksum(std::span(good.Bytes()).subspan(SHEET + 0x10040, 0x400), 0x7b991d4d);
	ForceChecksum(std::span(good.Bytes()).subspan(KEY, 0x240), 0xc44c7bd6);
	std::map<std::string, Picture> pictures = PicturesIn(good, DISPLAY);
	EXPECT_EQ(pictures.size(), 18u + 20 + 1);
	const auto size = [&](const char* name) { return std::pair(pictures[name].width, pictures[name].height); };
	EXPECT_EQ(size("arc"), std::pair(42, 42));
	EXPECT_EQ(size("arcBack"), std::pair(44, 44));
	EXPECT_EQ(size("ringMagic"), std::pair(21, 21));
	EXPECT_EQ(size("drivePlate"), std::pair(65, 23));
	EXPECT_EQ(size("n0"), std::pair(17, 19));
	EXPECT_EQ(size("f9"), std::pair(19, 19));
	EXPECT_EQ(size("key"), std::pair(11, 16));
	for (const u32 address : {SHEET + 0x40, SHEET + 0x10040, KEY, KEY + 0x200})
	{
		GuestMemory mem = good;
		mem.Bytes()[address + 9] ^= 1;
		EXPECT_TRUE(PicturesIn(mem, DISPLAY).empty()) << address;
	}
}

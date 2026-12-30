// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "panels/ValkyrieProfile2/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <bit>
#include <cmath>
#include <random>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::ValkyrieProfile2;

	// The program's own addresses.
	constexpr u32 BLOCKS = 0x1d3690, BLOCK_NUMBERS = 0x1d36d0, LEVELS = 0x35ebb8, STONES = 0x35ec10;
	constexpr u32 MANAGER = 0x48e048, CHESTS = 0x482810, ROOMS = 0x482820, FIGHT = 0x36d880;

	// Where this test puts what the program finds through pointers.
	constexpr u32 GENERAL = 0x650000, PEOPLE = 0x651000, PROGRESS = 0x654000, LEVEL_TABLE = 0x660000, STONE_TABLE = 0x661000, CHEST_TABLE = 0x662000;
	constexpr u32 FIELD = 0x48e1d0, STAGE = 0x58c720, PLAYER_BODY = 0x693120, SMALL_MAP = 0x700000, MAP_LIST = 0x710000, BODIES = 0x6a0000, BODY_LIST = 0x69f000;
	constexpr u32 FIGHT_DATA = 0x800000, FIGHT_PARTS = 0x801000, FIGHTER_LIST = 0x802000, DISPLAY = 0x803000, TARGET_BOX = 0x804000, ROUND_MAP = 0x806000;
	constexpr u32 PARTY_BAR = 0x809000, POINTS_BAR = 0x80a000, HEALTH_BAR = 0x80b000, HEAT_BAR = 0x80c000, PICTURE_LISTS = 0x80d000;
	constexpr u32 GROUND_FILE = 0x810000, SIGNS_FILE = 0x820000, TEXTS = 0x830000, TEXTS_FILE = 0x831000, FIGHTERS = 0x840000, RECORDS = 0x860000;

	struct Someone
	{
		u32 kind;
		s32 level;
		u32 health, most, points;
		u32 ill = 0;
		u32 side = 1; // 2 for a foe
	};

	void PutSomeone(GuestMemory& mem, u32 at, const Someone& who, u32 seed = 0x12345678)
	{
		mem.Put<u32>(at + 0x1c, seed);
		mem.Put<u16>(at, static_cast<u16>(who.kind ^ 0x3f97 ^ 0x3b9a ^ (seed & 0x7fff)));
		mem.Put<u32>(at + 4, who.points ^ 0x6cdf397e);
		mem.Put<u32>(at + 0xc, who.most ^ 0x7db9fc97);
		mem.Put<u32>(at + 0x10, who.health ^ 0x1c6f7603);
		mem.Put<u8>(at + 0x12e, static_cast<u8>(who.level ^ 0xb9));
		mem.Put<u16>(at + 0x62, static_cast<u16>(who.ill ^ 0xa9c3));
		mem.Put<u8>(at + 0x5a, static_cast<u8>(who.side ^ 0x65));
	}

	void PutMoney(GuestMemory& mem, u32 money, u32 crystals)
	{
		mem.Put<u32>(GENERAL + 0x6c, money ^ 0x37ce67a3);
		mem.Put<u32>(GENERAL + 0x78, (crystals + 0x49f7) << 14 | 0x2222);
	}

	void HoldStone(GuestMemory& mem, u32 place, u32 stone) { mem.Put<u16>(GENERAL + 0x8e + place * 2, static_cast<u16>(stone ^ (0x3677 - place * 0x13d))); }

	constexpr Someone PARTY[] = {{6, 23, 637, 1720, 500}, {0x24, 22, 1, 1106, 1000}, {0, 0, 0, 0, 0}, {0x41, 19, 666, 910, 0}};

	/// In a town, with three in the party: the one with the triangle is missing.
	GuestMemory InTown()
	{
		GuestMemory mem;
		// The blocks are not in the order of their numbers.
		constexpr u32 places[][2] = {{7, 0x670000}, {3, PROGRESS}, {1, GENERAL}, {2, PEOPLE}};
		for (u32 i = 0; i < 4; i++)
		{
			mem.Put<u32>(BLOCK_NUMBERS + (i + 2) * 4, places[i][0]);
			mem.Put<u32>(BLOCKS + (i + 2) * 4, places[i][1]);
		}
		PutMoney(mem, 148115, 210);
		for (u32 i = 0; i < 4; i++)
		{
			PutSomeone(mem, PEOPLE + i * 0x140, PARTY[i]);
			HoldStone(mem, i, 0);
		}
		mem.Put<u32>(LEVELS, LEVEL_TABLE);
		u32 key = 0x163d;
		for (u32 level = 1; level < 99; level++)
		{
			key = key * 0x124ba9 + 0x15705;
			mem.Put<u32>(LEVEL_TABLE + (level - 1) * 4, (level * 1000 + 0x3c5c25) ^ key >> 1);
		}
		mem.Put<u32>(STONES, STONE_TABLE);
		for (u32 stone = 1; stone <= 100; stone++)
		{
			mem.Put<u8>(STONE_TABLE + (stone - 1) * 12, static_cast<u8>(stone % 88));
			mem.Put<u8>(STONE_TABLE + (stone - 1) * 12 + 1, static_cast<u8>(stone % 3 ? 0 : stone / 3));
		}
		mem.Put<u32>(MANAGER, FIELD);
		mem.Put<u32>(FIELD, 0x1614a0);
		mem.Put<u32>(FIELD + 4, BODY_LIST);
		mem.Put<u32>(FIELD + 8, STAGE);
		mem.Put<u32>(FIELD + 0x18, PLAYER_BODY);
		mem.Put<u32>(BODY_LIST + 8, BODY_LIST);
		mem.Put<u32>(STAGE + 0xac, 4);
		mem.Put<u32>(STAGE + 0x724, STAGE + 0x7b0);
		mem.Put<u8>(ROOMS + 4 * 16 + 0xd, 1);
		return mem;
	}

	struct Exit
	{
		s32 x, y;
		u8 form;
		u16 room;
		u32 other;
	};

	/// The file of a picture as the game has it: the palette and then the indices, sent to the GS as they are or as another
	/// picture.
	std::vector<u8> PictureFile(int width, int height, int depth, bool turned = false)
	{
		std::vector<u8> palette = LinearPalette(depth), pixels;
		if (turned)
		{
			// As the game sends it: a picture of 32 bits a pixel, half as wide and a quarter as high.
			GSLocalMemory gs;
			for (int i = 0; i < width * height; i++)
				gs.WritePixel4(i % width, i / width, IndexAt(i % width, i / width, 4), 0, static_cast<u32>(width / 64));
			for (int i = 0; i < width * height / 8; i++)
			{
				const u32 value = gs.ReadPixel32(i % (width / 2), i / (width / 2), 0, static_cast<u32>(width / 128));
				const u8* p = reinterpret_cast<const u8*>(&value);
				pixels.insert(pixels.end(), p, p + 4);
			}
		}
		else
			pixels = LinearPixels(width, height, depth);
		std::vector<u8> file(0x10 + 0xf0 + palette.size() + 0x100 + pixels.size());
		const auto put = [&](size_t at, u32 value) { std::memcpy(&file[at], &value, 4); };
		const u32 block = static_cast<u32>(0x10 + 0xf0 + palette.size());
		put(0, 0x00534946);
		put(4, static_cast<u32>(file.size()) - 0x10);
		put(0x10 + 0xc, block - 0x10);
		put(0x10 + 0x10, static_cast<u32>(palette.size()));
		std::copy(palette.begin(), palette.end(), file.begin() + 0x10 + 0xf0);
		put(block + 4, static_cast<u32>(pixels.size()));
		file[block + 0xc] = depth == 8 ? 0x13 : 0x14;
		file[block + 0xe] = static_cast<u8>(std::countr_zero(static_cast<u32>(width)));
		file[block + 0xf] = static_cast<u8>(std::countr_zero(static_cast<u32>(height)));
		file[block + 0xa7] = turned ? 0 : 20;
		std::copy(pixels.begin(), pixels.end(), file.begin() + block + 0x100);
		return file;
	}

	void PutWord(std::vector<u8>& bytes, size_t at, u32 value) { std::memcpy(&bytes[at], &value, 4); }

	/// The game's own code for a character.
	u8 CodeOf(char letter)
	{
		constexpr std::string_view first = "0123456789-+% !\"#$&'()*,./:;<=>?@";
		const size_t at = first.find(letter);
		return static_cast<u8>(at != first.npos ? at + 1 : letter - 'A' + first.size() + 1);
	}

	/// A file of texts with these numbers.
	std::vector<u8> TextFile(const std::map<u32, std::string>& texts)
	{
		constexpr u32 table = 0x80;
		const u32 body = table + static_cast<u32>(texts.size()) * 8;
		std::vector<u8> out(body);
		PutWord(out, 0x24, table);
		PutWord(out, 0x28, body);
		PutWord(out, 0x54, static_cast<u32>(texts.size()));
		u32 i = 0;
		for (const auto& [number, text] : texts)
		{
			PutWord(out, table + i * 8, number);
			PutWord(out, table + i++ * 8 + 4, static_cast<u32>(out.size()) - body);
			for (const char letter : text)
				out.push_back(CodeOf(letter));
			out.push_back(0);
		}
		PutWord(out, 0x20, static_cast<u32>(out.size()));
		return out;
	}

	void PutBytes(GuestMemory& mem, u32 at, const std::vector<u8>& bytes) { std::copy(bytes.begin(), bytes.end(), mem.Bytes().begin() + at); }

	void PutRoom(GuestMemory& mem, u32 index, u16 number, s8 exits, u8 layer, u32 first_exit, std::array<u16, 4> cut, std::array<s32, 4> part, s32 x, s32 y)
	{
		const u32 at = MAP_LIST + 0x10 + index * 44;
		mem.Put<u16>(at, number);
		mem.Put<s8>(at + 2, exits);
		mem.Put<u8>(at + 3, layer);
		mem.Put<u32>(at + 8, first_exit);
		mem.Put(at + 12, cut);
		mem.Put(at + 20, part);
		mem.Put<s32>(at + 36, x);
		mem.Put<s32>(at + 40, y);
	}

	void PutExit(GuestMemory& mem, u32 at, const Exit& exit)
	{
		mem.Put<s32>(MAP_LIST + at, exit.x);
		mem.Put<s32>(MAP_LIST + at + 4, exit.y);
		mem.Put<s32>(MAP_LIST + at + 8, -1);
		mem.Put<u8>(MAP_LIST + at + 12, exit.form);
		mem.Put<u16>(MAP_LIST + at + 14, exit.room);
		mem.Put<u32>(MAP_LIST + at + 16, exit.other);
	}

	void PutArea(GuestMemory& mem, u32 room, u16 area, u8 form = 0)
	{
		mem.Put<u32>(ROOMS + room * 16, 1);
		mem.Put<u16>(ROOMS + room * 16 + 8, area);
		mem.Put<u8>(ROOMS + room * 16 + 0xd, form);
	}

	void SetBit(GuestMemory& mem, u32 bits, u32 number) { mem.Bytes()[bits + number / 8] |= static_cast<u8>(1 << number % 8); }

	void PutBody(GuestMemory& mem, u32 number, float x, float y, u32 flags = 0x2f, u32 state = 0x800000)
	{
		const u32 at = BODIES + number * 0x1000;
		mem.Put<u32>(number ? at - 0x1000 + 8 : BODY_LIST + 8, at);
		mem.Put<u32>(at + 8, BODY_LIST);
		mem.Put<u32>(at + 0x18, flags);
		mem.Put(at + 0xa0, x);
		mem.Put(at + 0xa4, y);
		mem.Put(at + 0x120, 34.2f);
		mem.Put(at + 0x124, 175.1f);
		mem.Put<u32>(at + 0x2bc, state);
	}

	/// In a dungeon with three rooms on its map, of which he has been in two.
	GuestMemory InDungeon()
	{
		GuestMemory mem = InTown();
		mem.Put<u32>(STAGE + 0xac, 71);
		mem.Put<u32>(STAGE + 0xc8, SMALL_MAP);
		mem.Put<u32>(SMALL_MAP, 0x1654f0);
		mem.Put<u32>(SMALL_MAP + 0x4c0, MAP_LIST);
		mem.Put(SMALL_MAP + 0x15b0, 128.0f);
		mem.Put<u32>(SMALL_MAP + 0x15c0, 0x18);
		mem.Put(PLAYER_BODY + 0xa0, 561.4f);
		mem.Put(PLAYER_BODY + 0xa4, -40.0f);
		mem.Put<u16>(MAP_LIST + 4, 3);
		mem.Put<u8>(MAP_LIST + 6, 2);
		constexpr u32 exits = 0x10 + 3 * 44, end = exits + 4 * 20;
		mem.Put<u32>(MAP_LIST + 8, end);
		PutRoom(mem, 0, 70, 1, 0x10, exits, {0, 0, 8, 8}, {-100, -200, 700, 600}, 1000, 0);
		PutRoom(mem, 1, 71, 2, 1, exits + 20, {8, 0, 16, 16}, {0, -500, 1600, 0}, 2000, -100);
		PutRoom(mem, 2, 75, 1, 0, exits + 60, {0, 8, 8, 16}, {0, 0, 10, 10}, 4000, 0);
		PutExit(mem, exits, {690, 500, 1, 71, 0});
		PutExit(mem, exits + 20, {10, -20, 0, 70, 0x100});
		PutExit(mem, exits + 40, {1500, -40, 5, 0xffff, 0});
		PutExit(mem, exits + 60, {5, 5, 3, 300, 0});
		const std::vector<u8> picture = PictureFile(16, 16, 4);
		mem.Put<u32>(MAP_LIST + 0xc, static_cast<u32>(picture.size()));
		PutBytes(mem, MAP_LIST + ((end + 0x7f) & ~0x7f), picture);

		// Two areas. One room of his does not count, and there are chests in both.
		PutArea(mem, 4, 1);
		for (u32 room = 1; room < 80; room++)
			PutArea(mem, room, room >= 70 ? 9 : 1);
		mem.Put<u32>(ROOMS, 1);
		PutArea(mem, 79, 9, 0x80);
		for (const u32 room : {4, 70, 71, 79})
			SetBit(mem, PROGRESS + 0x694, room);
		mem.Put<u32>(CHESTS, CHEST_TABLE);
		constexpr s16 chests[][2] = {{3, 70}, {4, 71}, {900, 75}, {7, 4}, {8, -1}, {9, 70}};
		for (u32 i = 0; i < std::size(chests); i++)
		{
			mem.Put<s16>(CHEST_TABLE + i * 4, chests[i][0]);
			mem.Put<s16>(CHEST_TABLE + i * 4 + 2, chests[i][1]);
		}
		for (const u32 chest : {4, 7, 9})
			SetBit(mem, PROGRESS + 0x594, chest);
		PutBody(mem, 0, 561, -40, 0x1f);
		PutBody(mem, 1, 2734, -523);
		PutBody(mem, 2, 2315.4f, -40);
		return mem;
	}

	void PutFighter(GuestMemory& mem, u32 number, const Someone& who, float x, float z, float degrees, float reach = 800, float width = 45, float close = 400)
	{
		const u32 fighter = FIGHTERS + number * 0x2000, record = RECORDS + number * 0x140;
		mem.Put<u32>(FIGHTER_LIST + 0x34 + number * 4, fighter);
		mem.Put<u32>(FIGHTER_LIST + 0x2c, number + 1);
		mem.Put<u32>(fighter + 0x2f8, 100 + number);
		mem.Put<u32>(fighter + 0x818, record);
		mem.Put(fighter + 0xa48, reach);
		mem.Put(fighter + 0xa4c, width / 57.29578f);
		mem.Put(fighter + 0xa50, close);
		mem.Put(fighter + 0xa60, x);
		mem.Put(fighter + 0xa68, z);
		mem.Put(fighter + 0xa70, std::sin(degrees / 57.29578f));
		mem.Put(fighter + 0xa78, std::cos(degrees / 57.29578f));
		PutSomeone(mem, record, who, 0x9abc0000 + number * 0x111);
	}

	void PutAction(GuestMemory& mem, u32 value) { mem.Put<u16>(FIGHT_DATA + 0x22, static_cast<u16>(value ^ 0x2839)); }
	void PutHeat(GuestMemory& mem, u32 value) { mem.Put<u32>(FIGHT_DATA + 0x60, value ^ 0x2c167e89); }

	/// In a fight of the three against three. Its program is where the one for the field was, and the pointers to that are junk.
	GuestMemory Fighting()
	{
		GuestMemory mem = InTown();
		mem.Put<u32>(MANAGER, 0x48a91800);
		mem.Put<u32>(FIGHT, FIGHT_DATA);
		mem.Put<u32>(FIGHT_DATA + 0x68, FIGHT_PARTS + 0x20);
		mem.Put<u32>(FIGHT_DATA + 0x70, 101);
		mem.Put<u32>(FIGHT_PARTS, 0x15bee0);
		mem.Put<u8>(FIGHT_PARTS + 0x20 + 0x4c, 3);
		mem.Put<u32>(FIGHT_PARTS + 0x20 + 0xe8, FIGHTER_LIST);
		mem.Put<u32>(FIGHTER_LIST, 0x16f7a0);
		PutAction(mem, 184 * 64 + 100);
		PutHeat(mem, 2648 * 81 + 7);
		PutFighter(mem, 0, {6, 23, 298, 1720, 500, 0x80}, 187, -1447, 0);
		PutFighter(mem, 1, {0x24, 22, 0, 1106, 1000, 0x20}, 87, -1389, 90);
		PutFighter(mem, 2, {0x41, 19, 979, 1820, 0, 0x40c}, -1500, 2000, 270);
		PutFighter(mem, 3, {0x492, 28, 5400, 5400, 0, 0, 2}, -235, 208, 180, 300, 60, 50);
		PutFighter(mem, 4, {0x49f, 27, 0, 1450, 0, 0x20, 2}, 126, -550, 0);
		PutFighter(mem, 5, {0x49f, 27, 435, 1450, 0, 0, 2}, 241, -547, 200);

		mem.Put<u32>(FIGHT_PARTS + 0x20 + 0x150, DISPLAY);
		mem.Put<u32>(DISPLAY, 0x16f1c0);
		constexpr u32 parts[][3] = {{DISPLAY + 0xe8, ROUND_MAP, 0x172f60}, {DISPLAY + 0x364, PARTY_BAR, 0x16efb0}, {DISPLAY + 0x36c, POINTS_BAR, 0x175450},
			{FIGHT_DATA + 0x94, HEALTH_BAR, 0x1753a0}, {FIGHT_DATA + 0xfc, HEAT_BAR, 0x174e30}, {FIGHT_DATA + 0xf8, TARGET_BOX, 0x1756b0}};
		for (const auto& [pointer, object, kind] : parts)
		{
			mem.Put<u32>(pointer, object);
			mem.Put<u32>(object, kind);
			mem.Put<u32>(object + 0x64, 0x80010100);
		}
		mem.Put(TARGET_BOX + 0x308, 1.0f);
		mem.Put<u32>(TARGET_BOX + 0x2d4, FIGHTERS + 5 * 0x2000);
		mem.Put<u32>(ROUND_MAP + 0xf0, PICTURE_LISTS);
		mem.Put<u32>(PICTURE_LISTS + 24, GROUND_FILE);
		mem.Put<u32>(PARTY_BAR + 0xf0, PICTURE_LISTS + 0x100);
		mem.Put<u32>(PICTURE_LISTS + 0x100, SIGNS_FILE);
		PutBytes(mem, GROUND_FILE, PictureFile(128, 128, 4, true));
		PutBytes(mem, SIGNS_FILE, PictureFile(128, 64, 8));
		mem.Put<u32>(0x35e170, TEXTS);
		mem.Put<u32>(TEXTS, 0x15a1e0);
		mem.Put<u32>(TEXTS + 0x94, TEXTS_FILE);
		PutBytes(mem, TEXTS_FILE, TextFile({{0xa5, "Troll"}, {0x152, "Phantom Guardian"}, {0xa5 + 639, "Dog"}}));
		return mem;
	}

	/// Where among the pointers to the blocks the one to this block is.
	u32 PointerTo(const GuestMemory& mem, u32 block)
	{
		for (u32 at = BLOCKS; at < BLOCKS + 64; at += 4)
		{
			u32 value;
			std::memcpy(&value, &mem.Bytes()[at], 4);
			if (value == block)
				return at;
		}
		return 0;
	}

	s32 Value(const Frame& f, u32 at) { return f[Points + at]; }
	s32 OfMember(const Frame& f, u32 member, u32 value) { return Value(f, member * VP2_MEMBER_SIZE + value); }
	s32 OfFoe(const Frame& f, u32 foe, u32 value) { return Value(f, VP2_FOES_AT + foe * VP2_FOE_SIZE + value); }
	constexpr s32 Who(u32 name, u32 level, u32 button, u32 ill = 0) { return static_cast<s32>(name | level << 8 | button << 16 | ill << 24); }
} // namespace

TEST(ValkyrieProfile2, ReadsTheParty)
{
	const Frame f = InTown().Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[ValkyriePlace], VP2_FIELD);
	EXPECT_EQ(f[Room], 4);
	EXPECT_EQ(f[Money], 148115);
	EXPECT_EQ(f[Crystals], 210);
	EXPECT_EQ(f[Selected], -1);
	ASSERT_EQ(f[Members], 3);
	EXPECT_EQ(OfMember(f, 0, VP2_HEALTH), 637);
	EXPECT_EQ(OfMember(f, 0, VP2_HEALTH_CAP), 1720);
	EXPECT_EQ(OfMember(f, 0, VP2_NEXT), 22500);
	EXPECT_EQ(OfMember(f, 0, VP2_WHO), Who(6, 23, 0)) << "somebody of the story";
	EXPECT_EQ(OfMember(f, 1, VP2_WHO), Who(0x24 - 13, 22, 1)) << "one of the many others";
	EXPECT_EQ(OfMember(f, 1, VP2_NEXT), 21000);
	EXPECT_EQ(OfMember(f, 2, VP2_WHO), Who(0x41 - 13, 19, 3)) << "nobody has the triangle";
	EXPECT_EQ(Value(f, 12), 0);
	EXPECT_EQ(f[Mapped], 0);

	GuestMemory mem = InTown();
	PutSomeone(mem, PEOPLE, {29, 98, 5, 5, 98000});
	EXPECT_EQ(OfMember(mem.Read(GAME), 0, VP2_NEXT), 0);
	EXPECT_EQ(OfMember(mem.Read(GAME), 0, VP2_WHO), Who(29, 98, 0));
	PutSomeone(mem, PEOPLE, {30, 98, 5, 5, 99000});
	EXPECT_EQ(OfMember(mem.Read(GAME), 0, VP2_NEXT), 0) << "never below nothing";
	EXPECT_EQ(OfMember(mem.Read(GAME), 0, VP2_WHO), Who(17, 98, 0));
	PutSomeone(mem, PEOPLE, {30, 99, 0, 5, 5});
	EXPECT_EQ(OfMember(mem.Read(GAME), 0, VP2_NEXT), 0) << "there is no level after the last one";
	EXPECT_EQ(mem.Read(GAME)[Members], 3);
	mem.Put<u32>(LEVELS, 0);
	EXPECT_EQ(OfMember(mem.Read(GAME), 1, VP2_NEXT), 0);
}

TEST(ValkyrieProfile2, HasABitForEachAilment)
{
	GuestMemory mem = InTown();
	const auto ill = [&](u32 bits) {
		Someone who = PARTY[0];
		who.ill = bits;
		PutSomeone(mem, PEOPLE, who);
		return static_cast<u32>(OfMember(mem.Read(GAME), 0, VP2_WHO)) >> 24;
	};
	EXPECT_EQ(ill(0x9d), 0x9du);
	EXPECT_EQ(ill(0x20), 0u) << "he is down";
	EXPECT_EQ(ill(0x400), 0x20u);
	EXPECT_EQ(ill(0xfb00), 0u);
}

TEST(ValkyrieProfile2, HasNoPageWhenTheGameIsOver)
{
	GuestMemory mem = InDungeon();
	for (u32 i = 0; i < 4; i++)
		mem.Put<u32>(PEOPLE + i * 0x140 + 0x10, 0x1c6f7603);
	EXPECT_EQ(mem.Read(GAME)[Valid], 0);
	for (const u32 i : {0, 1, 3})
	{
		GuestMemory one = mem;
		one.Put<u32>(PEOPLE + i * 0x140 + 0x10, 1 ^ 0x1c6f7603);
		EXPECT_EQ(one.Read(GAME)[Valid], 1) << i;
	}
}

TEST(ValkyrieProfile2, RefusesWhatDoesNotHoldTogether)
{
	const GuestMemory good = InTown();
	ExpectRejected<u32>(good, GAME, BLOCKS + 4 * 4, 0, "no general block");
	ExpectRejected<u32>(good, GAME, BLOCK_NUMBERS + 5 * 4, 9, "no people");
	ExpectRejected<u32>(good, GAME, BLOCK_NUMBERS + 3 * 4, 9, "no progress");
	ExpectRejected<u32>(good, GAME, GENERAL + 0x6c, 100000000 ^ 0x37ce67a3, "too much money");
	ExpectRejected<u32>(good, GAME, GENERAL + 0x6c, 0xffffffff ^ 0x37ce67a3, "less than none");
	ExpectRejected<u32>(good, GAME, GENERAL + 0x78, 0x49f6 << 14, "fewer crystals than none");
	ExpectRejected<u32>(good, GAME, GENERAL + 0x78, (0x49f7 + 100000) << 14, "too many crystals");
	ExpectRejected<u32>(good, GAME, MANAGER, 0, "no field");
	ExpectRejected<u32>(good, GAME, FIELD, 0x1614a4, "something else");
	ExpectRejected<u32>(good, GAME, FIELD + 8, 0, "no stage");
	ExpectRejected<u32>(good, GAME, FIELD + 0x18, 0, "no player");
	ExpectRejected<u32>(good, GAME, STAGE + 0x724, 0, "the screen is black, and the next room is not there yet");
	for (const u32 room : {0, 2, 469})
		ExpectRejected<u32>(good, GAME, STAGE + 0xac, room, "the title, the end and the scenes of the story");
	constexpr std::pair<Someone, const char*> people[] = {{{70, 5, 1, 1, 1}, "nobody has this name"}, {{6, 0, 1, 1, 1}, "no level"}, {{6, 100, 1, 1, 1}, "too high a level"},
		{{6, 5, 0, 0, 1}, "no health at all"}, {{6, 5, 1, 1000000, 1}, "too much health"}, {{6, 5, 11, 10, 1}, "more than the most"},
		{{6, 5, 0xffffffff, 10, 1}, "less than nothing"}, {{6, 5, 1, 1, 0x80000000}, "a negative number of points"}};
	for (const auto& [who, what] : people)
	{
		GuestMemory bad = good;
		PutSomeone(bad, PEOPLE, who);
		ExpectInvalid(bad, GAME, what);
	}
	GuestMemory bad = good;
	for (u32 i = 0; i < 4; i++)
		PutSomeone(bad, PEOPLE + i * 0x140, {0, 5, 1, 1, 1});
	ExpectInvalid(bad, GAME, "nobody");
	GuestMemory last = good;
	PutSomeone(last, PEOPLE, {69, 99, 999999, 999999, 1});
	PutMoney(last, 99999999, 99999);
	last.Put<u32>(STAGE + 0xac, 468);
	EXPECT_EQ(last.Read(GAME)[Valid], 1);
}

TEST(ValkyrieProfile2, SaysWhatTheSealstonesDo)
{
	GuestMemory mem = InTown();
	HoldStone(mem, 0, 6);
	HoldStone(mem, 2, 100);
	HoldStone(mem, 3, 5);
	mem.Put<u16>(PROGRESS + 0x714 + 4, 9);
	mem.Put<u16>(PROGRESS + 0x714 + 7 * 8 + 4, 88);
	mem.Put<u16>(PROGRESS + 0x714 + 2 * 8 + 4, 101);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(Value(f, VP2_HELD_AT), 6 | 2 << 8 | 12 << 16 | 5 << 24);
	EXPECT_EQ(Value(f, VP2_HELD_AT + 1), 0);
	EXPECT_EQ(Value(f, VP2_AROUND_AT), 9 | 3 << 8) << "88 has none, and there is no 101";
	mem.Put<u8>(STONE_TABLE + 5 * 12, 88);
	EXPECT_EQ(Value(mem.Read(GAME), VP2_HELD_AT), 2 | 12 << 8 | 5 << 16) << "there is no such effect";
	for (u32 i = 0; i < 8; i++)
		mem.Put<u16>(PROGRESS + 0x714 + i * 8 + 4, 9);
	f = mem.Read(GAME);
	for (u32 i = 0; i < 4; i++)
		EXPECT_EQ(Value(f, VP2_AROUND_AT + i), 9 | 3 << 8 | 9 << 16 | 3 << 24);
	mem.Put<u8>(STONE_TABLE - 12, 7);
	mem.Put<u8>(STONE_TABLE + 100 * 12, 7);
	EXPECT_EQ(Value(mem.Read(GAME), VP2_HELD_AT), 2 | 12 << 8 | 5 << 16) << "nothing comes from before the table";
	mem.Put<u16>(PROGRESS + 0x714 + 4, 101);
	EXPECT_EQ(Value(mem.Read(GAME), VP2_AROUND_AT), 9 | 3 << 8 | 9 << 16 | 3 << 24) << "or from behind it";
	mem.Put<u32>(STONES, 0);
	mem.Put<u8>(5 * 12, 7);
	EXPECT_EQ(Value(mem.Read(GAME), VP2_HELD_AT), 0);
}

TEST(ValkyrieProfile2, ReadsTheMapOfADungeon)
{
	GuestMemory mem = InDungeon();
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Room], 71);
	EXPECT_EQ(f[ValkyriePlace], VP2_DUNGEON);
	EXPECT_NE(f[Mapped], 0);
	EXPECT_EQ(f[East], 561);
	EXPECT_EQ(f[North], -40);
	EXPECT_EQ(Value(f, VP2_REST), 3) << "he has not been in the third room";
	EXPECT_EQ(Value(f, VP2_REST + 1), 0);
	EXPECT_EQ(f[Explored], 100 * 2 / 9) << "nine rooms count";
	EXPECT_EQ(f[Treasures], 33) << "the list ends before the last one";

	GuestMemory other = mem;
	other.Put<s32>(MAP_LIST + 0x10 + 36, 1001);
	EXPECT_NE(other.Read(GAME)[Mapped], f[Mapped]) << "another map has another number";
	other = mem;
	for (u32 i = 0; i < 4; i++)
		other.Put<s16>(CHEST_TABLE + i * 4 + 2, 4);
	EXPECT_EQ(other.Read(GAME)[Treasures], -1) << "there is nothing to find here";
	other = mem;
	other.Put<s16>(CHEST_TABLE, -1);
	other.Put<s16>(CHEST_TABLE + 4, 0x800);
	SetBit(other, PROGRESS + 0x594, 900);
	EXPECT_EQ(other.Read(GAME)[Treasures], 100) << "only the third one can be";
	other = mem;
	for (u32 room = 70; room < 80; room++)
		PutArea(other, room, 9, 1);
	EXPECT_EQ(other.Read(GAME)[Explored], 0) << "none of them is on the map";
	other = mem;
	for (u32 room = 1; room < 600; room++)
	{
		PutArea(other, room, 9);
		if (room < 469)
			SetBit(other, PROGRESS + 0x694, room);
	}
	PutArea(other, 0, 1);
	other.Put<u32>(ROOMS, 1);
	EXPECT_EQ(other.Read(GAME)[Explored], 100) << "the scenes of the story do not count";
	other = mem;
	for (s32 x = 0; x < 16; x++)
	{
		other.Put<s32>(MAP_LIST + 0x10 + 36, x);
		EXPECT_EQ(other.Read(GAME)[Mapped] & 1, 1) << "never 0";
	}
	other = mem;
	other.Put<u16>(MAP_LIST + 0x10 + 2 * 44, 0x400 + 71);
	std::fill_n(other.Bytes().begin() + PROGRESS + 0x694 + 0x80, 0x80, 0xff);
	EXPECT_EQ(Value(other.Read(GAME), VP2_REST), 3) << "there is no room with such a number";

	const auto has_map = [&](u32 at, u32 value) {
		GuestMemory changed = mem;
		changed.Put<u32>(at, value);
		const Frame frame = changed.Read(GAME);
		EXPECT_EQ(frame[Valid], 1);
		if (!frame[Mapped])
			EXPECT_EQ(Value(frame, VP2_REST), 0);
		return frame[Mapped] != 0;
	};
	EXPECT_TRUE(has_map(SMALL_MAP + 0x15b0, 0)) << "also while the player has put it away";
	EXPECT_FALSE(has_map(STAGE + 0xc8, 0));
	other = mem;
	other.Put<u32>(STAGE + 0xc8, 0);
	EXPECT_EQ(other.Read(GAME)[ValkyriePlace], VP2_DUNGEON) << "between two rooms";
	EXPECT_EQ(other.Read(GAME)[Explored], f[Explored]);
	EXPECT_FALSE(has_map(SMALL_MAP, 0x1654f4));
	EXPECT_FALSE(has_map(SMALL_MAP + 0x4c0, 0));
	EXPECT_FALSE(has_map(MAP_LIST + 4, 0)) << "no rooms";
	EXPECT_TRUE(has_map(MAP_LIST + 4, 64));
	EXPECT_FALSE(has_map(MAP_LIST + 4, 65)) << "too many of them";
	EXPECT_FALSE(has_map(MAP_LIST + 8, 0x40000));
	EXPECT_FALSE(has_map(MAP_LIST + 0xc, 0x40000));
	EXPECT_FALSE(has_map(PLAYER_BODY + 0xa0, 0x7fc00000)) << "he is nowhere";
	EXPECT_FALSE(has_map(PLAYER_BODY + 0xa4, 0x47c35080)) << "100001";
}

TEST(ValkyrieProfile2, HasTheFoesOfTheSmallMap)
{
	GuestMemory mem = InDungeon();
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Nearby], 2) << "without the player himself";
	EXPECT_EQ(PointX(Value(f, VP2_BODIES_AT)), 2700);
	EXPECT_EQ(PointY(Value(f, VP2_BODIES_AT)), -523);
	EXPECT_EQ(PointX(Value(f, VP2_BODIES_AT + 1)), 68);
	EXPECT_EQ(PointY(Value(f, VP2_BODIES_AT + 1)), 175);
	EXPECT_EQ(PointX(Value(f, VP2_BODIES_AT + 2)), 2281);

	const auto count = [&](u32 at, u32 value) {
		GuestMemory changed = mem;
		changed.Put<u32>(at, value);
		return changed.Read(GAME)[Nearby];
	};
	GuestMemory ring = mem;
	ring.Put<u32>(BODIES + 8, BODIES);
	EXPECT_EQ(ring.Read(GAME)[Nearby], 0) << "a ring that does not come back to its start";
	constexpr u32 FOE = BODIES + 0x1000;
	EXPECT_EQ(count(FOE + 0x2bc, 0x80000), 1);
	EXPECT_EQ(count(FOE + 0x2bc, 4), 1);
	EXPECT_EQ(count(FOE + 0x2bc, 0xfff7fffb), 2);
	for (const u32 at : {FOE + 0xa0, FOE + 0xa4, FOE + 0x120, FOE + 0x124})
	{
		EXPECT_EQ(count(at, 0x7fc00000), 1) << std::hex << at;
		EXPECT_EQ(count(at, 0x47000000), 1) << std::hex << at;
	}
	EXPECT_EQ(count(FOE + 0x120, 0), 1);
	EXPECT_EQ(count(FOE + 0x124, 0xbf800000), 1);
	EXPECT_EQ(count(FOE + 8, 0), 1) << "the ring is broken";
	EXPECT_EQ(count(FOE + 8, FOE), 12) << "it never ends";
	EXPECT_EQ(count(FIELD + 4, 0), 0);

	mem.Put<u8>(STONE_TABLE + 5 * 12, 0x36);
	HoldStone(mem, 1, 6);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 0) << "a stone that takes them off the map";
	HoldStone(mem, 1, 0);
	mem.Put<u16>(PROGRESS + 0x714 + 3 * 8 + 4, 6);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 0);
}

TEST(ValkyrieProfile2, ReadsAFight)
{
	GuestMemory mem = Fighting();
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[ValkyriePlace], VP2_FIGHT);
	EXPECT_EQ(f[ActionPoints], 64);
	EXPECT_EQ(f[HeatLeft], 81);
	EXPECT_EQ(f[Leading], 1);
	EXPECT_NE(f[Mapped], 0);
	ASSERT_EQ(f[Members], 3);
	EXPECT_EQ(OfMember(f, 0, VP2_HEALTH), 298) << "not what the saved game has";
	EXPECT_EQ(OfMember(f, 0, VP2_WHO), Who(6, 23, 0, 0x80));
	EXPECT_EQ(OfMember(f, 1, VP2_HEALTH), 0);
	EXPECT_EQ(OfMember(f, 2, VP2_HEALTH_CAP), 1820);
	EXPECT_EQ(OfMember(f, 2, VP2_WHO), Who(0x41 - 13, 19, 3, 0x2c));
	EXPECT_EQ(PointX(Value(f, VP2_STANDS_AT)), 1687);
	EXPECT_EQ(PointY(Value(f, VP2_STANDS_AT)), 3447) << "the far side is above";
	EXPECT_EQ(Value(f, VP2_STANDS_AT + 1), 0);
	EXPECT_EQ(Value(f, VP2_STANDS_AT + 3), 90);
	EXPECT_EQ(Value(f, VP2_STANDS_AT + 4), 0) << "in the corner";
	EXPECT_EQ(Value(f, VP2_STANDS_AT + 5), 270);

	ASSERT_EQ(f[Nearby], 2) << "without the one who is down";
	EXPECT_EQ(PointX(OfFoe(f, 0, VP2_FOE_AT)), 1265);
	EXPECT_EQ(PointY(OfFoe(f, 0, VP2_FOE_AT)), 1792);
	EXPECT_EQ(OfFoe(f, 0, VP2_FOE_LOOKS), 180 | 60 << 9);
	EXPECT_EQ(OfFoe(f, 0, VP2_FOE_REACH), 300 << 16 | 50);
	EXPECT_EQ(OfFoe(f, 0, VP2_FOE_WHO), 1000 << 16 | (0x492 - 0x34d - 0xa5));
	EXPECT_EQ(OfFoe(f, 1, VP2_FOE_LOOKS), 200 | 45 << 9);
	EXPECT_EQ(OfFoe(f, 1, VP2_FOE_WHO), 300 << 16 | (0x152 - 0xa5));
	EXPECT_EQ(f[Selected], 1);

	mem.Put<u32>(TARGET_BOX + 0x2d4, FIGHTERS + 4 * 0x2000);
	EXPECT_EQ(mem.Read(GAME)[Selected], -1) << "it points at the one who is down";
	mem.Put<u32>(FIGHT_DATA + 0x70, 99);
	EXPECT_EQ(mem.Read(GAME)[Leading], -1);
	mem.Put<u32>(ROUND_MAP + 0xf0, 0);
	EXPECT_EQ(mem.Read(GAME)[Mapped], 0) << "the battlefield has no picture";
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
}

TEST(ValkyrieProfile2, HasNoPageBeforeAndAfterAFight)
{
	GuestMemory town = InTown();
	town.Put<u8>(0x4c, 3);
	EXPECT_EQ(town.Read(GAME)[ValkyriePlace], VP2_FIELD) << "without a fight nothing says that it goes on";
	const GuestMemory good = Fighting();
	for (const u8 state : {0, 1, 2, 4, 5, 7})
		ExpectRejected<u8>(good, GAME, FIGHT_PARTS + 0x20 + 0x4c, state, "it does not go on");
	ExpectRejected<u32>(good, GAME, FIGHT, 0, "no fight");
	ExpectRejected<u32>(good, GAME, FIGHT_PARTS, 0x15bee4, "another object");
	ExpectRejected<u32>(good, GAME, FIGHTER_LIST, 0x16f7a4, "no list");
	ExpectRejected<u32>(good, GAME, FIGHTER_LIST + 0x2c, 0, "nobody in it");
	ExpectRejected<u16>(good, GAME, FIGHT_DATA + 0x22, static_cast<u16>(184 * 101 ^ 0x2839), "too many points");
	ExpectRejected<u32>(good, GAME, FIGHT_DATA + 0x60, 2648 * 1001 ^ 0x2c167e89, "too hot");
	ExpectRejected<u32>(good, GAME, FIGHTER_LIST + 0x34, 0, "one of the party is not there");
	ExpectRejected(good, GAME, FIGHTERS + 0xa60, 1601.0f, "beside the field");
	ExpectRejected(good, GAME, FIGHTERS + 0xa68, NOT_A_NUMBER, "nowhere");
	ExpectRejected(good, GAME, FIGHTERS + 0xa70, 1.5f, "he looks nowhere");
	ExpectRejected(good, GAME, FIGHTERS + 0xa78, NOT_A_NUMBER, "nor here");
	GuestMemory most = good;
	PutAction(most, 184 * 100);
	PutHeat(most, 2648 * 100);
	EXPECT_EQ(most.Read(GAME)[ActionPoints], 100);
	EXPECT_EQ(most.Read(GAME)[HeatLeft], 100);
}

TEST(ValkyrieProfile2, LeavesOutFoesThatCannotBe)
{
	const GuestMemory good = Fighting();
	const auto left = [&](auto change) {
		GuestMemory mem = good;
		change(mem);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		return f[Nearby];
	};
	constexpr u32 FOE = FIGHTERS + 3 * 0x2000, RECORD = RECORDS + 3 * 0x140;
	EXPECT_EQ(left([](GuestMemory& mem) { mem.Put<u32>(FOE + 0x818, 0); }), 1);
	EXPECT_EQ(left([](GuestMemory& mem) { mem.Put<u32>(RECORD + 0x10, 5401 ^ 0x1c6f7603); }), 1) << "more than the most";
	EXPECT_EQ(left([](GuestMemory& mem) { mem.Put<u32>(RECORD + 0x10, 0x1c6f7603); }), 1) << "nothing left";
	EXPECT_EQ(left([](GuestMemory& mem) { mem.Put<u32>(RECORD + 0xc, 100000000 ^ 0x7db9fc97); }), 1);
	EXPECT_EQ(left([](GuestMemory& mem) { mem.Put<u8>(RECORD + 0x5a, 0x65 ^ 1); }), 1) << "he is on their side";
	EXPECT_EQ(left([](GuestMemory& mem) { mem.Put<u8>(RECORD + 0x5a, 0x65 ^ 3); }), 1) << "on nobody's side";
	for (const auto& [at, place] : {std::pair<u32, float>{0xa60, 1601}, {0xa60, -1601}, {0xa68, 2101}, {0xa68, -2101}})
		EXPECT_EQ(left([&](GuestMemory& mem) { mem.Put(FOE + at, place); }), 1) << "beside the field: " << place;
	EXPECT_EQ(left([](GuestMemory& mem) { mem.Put<u32>(FIGHTER_LIST + 0x2c, 1000); }), 2);

	// One that is nearly down still has something, one without a name says so, and one who sees nothing is there all the same.
	GuestMemory mem = good;
	PutFighter(mem, 3, {0x20, 28, 1, 5400, 0, 0, 2}, 0, 0, 0, NOT_A_NUMBER);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(OfFoe(f, 0, VP2_FOE_WHO), 1 << 16 | 0xffff);
	EXPECT_EQ(OfFoe(f, 0, VP2_FOE_LOOKS), 0);
	EXPECT_EQ(OfFoe(f, 0, VP2_FOE_REACH), 0);
	constexpr float sights[][3] = {{0, 45, 0}, {8000, 45, 0}, {100, 0, 0}, {100, 400, 0}, {100, 45, -1}, {100, 45, 100}};
	for (const auto& [reach, width, close] : sights)
	{
		PutFighter(mem, 3, {0x492, 28, 1, 5400, 0, 0, 2}, 0, 0, 0, reach, width, close);
		mem.Put<u32>(FIGHTER_LIST + 0x2c, 6);
		EXPECT_EQ(OfFoe(mem.Read(GAME), 0, VP2_FOE_REACH), 0) << reach << " " << width << " " << close;
	}
	for (u32 i = 3; i < 13; i++)
		PutFighter(mem, i, {0x492, 28, 5, 10, 0, 0, 2}, 0, 0, 0);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Nearby], 8) << "as many as there is room for";
	PutSomeone(mem, RECORD, {0x492, 28, 45000000, 90000000, 0, 0, 2});
	EXPECT_EQ(OfFoe(mem.Read(GAME), 0, VP2_FOE_WHO) >> 16, 500);
	EXPECT_EQ(OfFoe(f, 7, VP2_FOE_WHO), 500 << 16 | (0x492 - 0x34d - 0xa5));
}

TEST(ValkyrieProfile2, StaysInsideOfTheMemoryWithWildPointers)
{
	std::mt19937 random(4);
	constexpr u32 pointers[] = {BLOCKS + 3 * 4, BLOCKS + 4 * 4, BLOCKS + 5 * 4, LEVELS, STONES, CHESTS, MANAGER, FIELD + 4, FIELD + 8, FIELD + 0x18, STAGE + 0xc8,
		SMALL_MAP + 0x4c0, MAP_LIST + 4, MAP_LIST + 8, MAP_LIST + 0xc, MAP_LIST + 0x18, BODY_LIST + 8, BODIES + 8, FIGHT, FIGHT_DATA + 0x68, FIGHT_PARTS + 0x108,
		FIGHT_PARTS + 0x170, FIGHTER_LIST + 0x2c, FIGHTER_LIST + 0x34, FIGHTER_LIST + 0x40, FIGHTERS + 0x818, FIGHTERS + 3 * 0x2000 + 0x818, DISPLAY + 0xe8,
		DISPLAY + 0x364, DISPLAY + 0x36c, FIGHT_DATA + 0x94, FIGHT_DATA + 0xf8, FIGHT_DATA + 0xfc, ROUND_MAP + 0xf0, PARTY_BAR + 0xf0, PICTURE_LISTS + 24,
		PICTURE_LISTS + 0x100, GROUND_FILE + 4, SIGNS_FILE + 4, 0x35e170, TEXTS + 0x94, TEXTS_FILE + 0x20, TEXTS_FILE + 0x24, TEXTS_FILE + 0x84};
	const GuestMemory scenes[] = {InTown(), InDungeon(), Fighting()};
	for (const GuestMemory& scene : scenes)
	{
		GuestMemory mem = scene;
		for (const u32 pointer : pointers)
		{
			u32 before;
			std::memcpy(&before, &mem.Bytes()[pointer], 4);
			for (const u32 value : {0xffffffffu, 0x01fffffcu, 0x01fff000u, 0x7ffffffcu, 0x80000000u, 0x10u, static_cast<u32>(random()) & 0x1fffffc})
			{
				mem.Put<u32>(pointer, value);
				(void)mem.Read(GAME);
				for (u32 part = 0; part < 3; part++)
				{
					Collector out;
					std::vector<Snapshot> shots = TexturesInMemory(GAME, DISC_PART << (1 + part));
					CaptureMain(shots, mem.Bytes());
					PublishTextures(shots, out.Sink());
				}
				OwnDisplay display;
				display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false);
				display.PutBack(GAME, mem.Bytes());
			}
			mem.Put<u32>(pointer, before);
		}
		EXPECT_EQ(mem.Bytes(), scene.Bytes());
	}
}

// ---- The pictures ----

namespace
{
	enum : u32
	{
		MAP_PART,
		OUTFIT_PART,
		FIELD_PART,
	};

	Collector FromMemory(const GuestMemory& mem, u32 part, Game game = GAME)
	{
		Collector out;
		std::vector<Snapshot> shots = TexturesInMemory(game, DISC_PART << (1 + part));
		CaptureMain(shots, mem.Bytes());
		PublishTextures(shots, out.Sink());
		return out;
	}

	const Picture* Find(const Collector& out, std::string_view name)
	{
		const auto it = std::ranges::find(out.pictures, name, &Picture::name);
		return it == out.pictures.end() ? nullptr : &*it;
	}

	float NumberAt(const Picture& picture, u32 row, u32 column)
	{
		const u32* at = &picture.pixels[row * picture.width + column * 2];
		return std::bit_cast<float>(at[0] << 16 | (at[1] & 0xffff));
	}

	std::vector<float> RowOf(const Picture& picture, u32 row)
	{
		std::vector<float> numbers;
		for (u32 i = 0; i < static_cast<u32>(picture.width) / 2; i++)
			numbers.push_back(NumberAt(picture, row, i));
		return numbers;
	}

	std::string TextAt(const Picture& picture, u32 row)
	{
		std::string text;
		for (u32 i = 0; i < 33; i++)
			text += static_cast<char>(static_cast<u32>(NumberAt(picture, row, 3 + i / 3)) >> i % 3 * 8 & 0xff);
		return text.substr(0, text.find('\0'));
	}
} // namespace

TEST(ValkyrieProfile2, HasTheRoomsAndTheirExits)
{
	GuestMemory mem = InDungeon();
	const Collector out = FromMemory(mem, MAP_PART);
	ASSERT_EQ(out.pictures.size(), 4u);
	const Picture* rooms = Find(out, "rooms");
	ASSERT_TRUE(rooms);
	EXPECT_EQ(out.pictures.back().name, "rooms") << "it says which map the others belong to, and so it comes last";
	EXPECT_EQ(rooms->height, 4);
	EXPECT_EQ(NumberAt(*rooms, 0, 0), static_cast<float>(mem.Read(GAME)[Mapped]));
	EXPECT_EQ(NumberAt(*rooms, 0, 1), 2) << "layers";
	EXPECT_EQ(RowOf(*rooms, 1), (std::vector<float>{70, 0, 0, 0, 8, 8, -100, -200, 700, 600, 1000, 0}));
	EXPECT_EQ(RowOf(*rooms, 2), (std::vector<float>{71, 1, 8, 0, 16, 16, 0, -500, 1600, 0, 2000, -100}));

	const Picture* exits = Find(out, "exits");
	ASSERT_TRUE(exits);
	ASSERT_EQ(exits->height, 4);
	EXPECT_EQ(RowOf(*exits, 0), (std::vector<float>{0, 690, 500, 1, 1, 10, -20}));
	EXPECT_EQ(RowOf(*exits, 1), (std::vector<float>{1, 10, -20, 0, 0, 690, 500}));
	EXPECT_EQ(RowOf(*exits, 2), (std::vector<float>{1, 1500, -40, 5, -1, 0, 0})) << "a point to save leads nowhere";
	EXPECT_EQ(RowOf(*exits, 3), (std::vector<float>{2, 5, 5, 3, -1, 0, 0})) << "into another area";

	const Picture *floors = Find(out, "floors"), *walls = Find(out, "walls");
	ASSERT_TRUE(floors && walls);
	ASSERT_EQ(floors->width, 16);
	ASSERT_EQ(floors->height, 16);
	for (int i = 0; i < 256; i++)
	{
		const u32 colour = ArgbColour(IndexAt(i % 16, i / 16, 4)), there = colour >> 24, light = colour >> 8 & 0xff;
		ASSERT_EQ(floors->pixels[i], (there * light / 255) << 24 | 0xffffff);
		ASSERT_EQ(walls->pixels[i], (there * (255 - light) / 255) << 24 | 0xffffff);
	}

	mem.Put<u32>(MAP_LIST + 0x10 + 3 * 44 + 16, 2);
	EXPECT_EQ(RowOf(*Find(FromMemory(mem, MAP_PART), "exits"), 0), (std::vector<float>{0, 690, 500, 1, 1, 0, 0})) << "the room there has no such exit";
	mem.Put<u32>(MAP_LIST + 0x10 + 8, 0x3fff0);
	EXPECT_EQ(RowOf(*Find(FromMemory(mem, MAP_PART), "exits"), 0), (std::vector<float>{0, 0, 0, 255, -1, 0, 0})) << "one behind the end";
	mem.Put<u32>(MAP_LIST + 8, 0x10);
	mem.Put<u32>(MAP_LIST + 0xc, 0);
	EXPECT_TRUE(FromMemory(mem, MAP_PART).pictures.empty()) << "smaller than its rooms";
	mem = InDungeon();
	const u32 end = static_cast<u32>(mem.Bytes().size()) - 0x1000;
	std::copy_n(mem.Bytes().begin() + MAP_LIST, 0x1000, mem.Bytes().begin() + end);
	mem.Put<u32>(end + 0xc, 0x2000);
	mem.Put<u32>(SMALL_MAP + 0x4c0, end);
	EXPECT_NE(mem.Read(GAME)[Mapped], 0);
	EXPECT_TRUE(FromMemory(mem, MAP_PART).pictures.empty()) << "its picture is behind the end of the memory";
	EXPECT_TRUE(FromMemory(InTown(), MAP_PART).pictures.empty());
	EXPECT_TRUE(FromMemory(Fighting(), MAP_PART).pictures.empty());
}

TEST(ValkyrieProfile2, CopiesNothingWhereThereIsNoMap)
{
	const GuestMemory town = InTown();
	for (const u32 part : {MAP_PART, FIELD_PART})
	{
		std::vector<Snapshot> shots = TexturesInMemory(GAME, DISC_PART << (1 + part));
		ASSERT_EQ(shots.size(), 1u);
		CaptureMain(shots, town.Bytes());
		EXPECT_TRUE(shots[0].pixels.empty()) << part;
	}
}

TEST(ValkyrieProfile2, HasWhatThePartyWearsAndHasLearned)
{
	GuestMemory mem = InTown();
	for (u32 who = 0; who < 4; who++)
	{
		const u32 person = PEOPLE + who * 0x140;
		constexpr u16 keys[] = {0x5c95, 0x553e, 0x1bac, 0x0b37, 0x3fe7};
		for (u32 i = 0; i < 5; i++)
		{
			mem.Put<u16>(person + 0x3c + i * 6, 0x1111);
			mem.Put<u16>(person + 0x3c + i * 6 + 4, static_cast<u16>((i == 2 ? -3 : 100 + who * 10 + i) ^ keys[i]));
		}
		for (u32 i = 0; i < 9; i++)
			mem.Put<u16>(person + 0x92 + i * 2, static_cast<u16>((i == 8 ? 704 : i * 87 + who) ^ (0x59c6 + i * 0x99)));
		for (u32 i = 0; i < 51; i++)
			mem.Put<u16>(person + 0xa6 + i * 2, static_cast<u16>((i == 50 ? 2024 : i * 10 + who) ^ (0x5be - i * 0x13)));
	}
	const s32 stamp = mem.Read(GAME)[Outfit];
	const Collector out = FromMemory(mem, OUTFIT_PART);
	ASSERT_EQ(out.pictures.size(), 1u);
	const Picture& outfits = out.pictures[0];
	EXPECT_EQ(outfits.name, "outfits");
	EXPECT_EQ(outfits.height, 5);
	EXPECT_NE(stamp, 0);
	EXPECT_EQ(NumberAt(outfits, 0, 0), static_cast<float>(stamp));
	for (u32 who = 0; who < 4; who++)
	{
		EXPECT_EQ(NumberAt(outfits, 1 + who, 0), who);
		for (u32 i = 0; i < 5; i++)
			EXPECT_EQ(NumberAt(outfits, 1 + who, 1 + i), i == 2 ? -3.0f : static_cast<float>(100 + who * 10 + i));
		for (u32 i = 0; i < 9; i++)
			EXPECT_EQ(NumberAt(outfits, 1 + who, 6 + i), i == 8 ? 0 : i * 87 + who) << "there is no item 704";
		for (u32 i = 0; i < 51; i++)
			EXPECT_EQ(NumberAt(outfits, 1 + who, 15 + i), i == 50 ? 1000 : i * 10 + who);
	}
	for (const u32 at : {PEOPLE, PEOPLE + 0x3c, PEOPLE + 0x60, PEOPLE + 0x64, PEOPLE + 0x92, PEOPLE + 0xa6 + 100, PEOPLE + 0x127, PEOPLE + 0x12f, PEOPLE + 3 * 0x140 + 0x92})
	{
		GuestMemory other = mem;
		other.Bytes()[at] ^= 1;
		EXPECT_NE(other.Read(GAME)[Outfit], stamp) << std::hex << at;
	}
	mem.Put<u32>(PEOPLE + 0x10, 5 ^ 0x1c6f7603);
	EXPECT_EQ(mem.Read(GAME)[Outfit], stamp) << "the health is not part of it";
	EXPECT_EQ(stamp & 1, 1) << "never 0, whatever they wear";

	mem.Put<u32>(PointerTo(mem, PEOPLE), 0);
	EXPECT_TRUE(FromMemory(mem, OUTFIT_PART).pictures.empty());
}

TEST(ValkyrieProfile2, HasTheAttacksAndTheSkillsInUse)
{
	GuestMemory mem = InTown();
	constexpr u32 ITEMS = 0x663000, WORN = 0x664000;
	mem.Put<u32>(0x35ec08, ITEMS);
	mem.Put<u32>(0x35ec18, WORN);
	const auto put = [&](u32 who, u32 weapon, u32 item, u32 allowed, u32 attacks, u32 has) {
		const u32 person = PEOPLE + who * 0x140;
		mem.Put<u16>(person + 0x92, static_cast<u16>(weapon ^ 0x59c6));
		mem.Put<u16>(WORN + (weapon - 1) * 4, static_cast<u16>(item));
		mem.Put<u8>(ITEMS + item * 56 + 0x2b, static_cast<u8>(allowed << 6 | 0x3f));
		mem.Put<u16>(person + 0x60, static_cast<u16>(attacks ^ 0xe6c5));
		mem.Put<u8>(person + 0x12f, static_cast<u8>(has ^ 0xb6));
		for (u32 i = 0; i < 8; i++)
			mem.Put<u8>(person + 0x126 + i, static_cast<u8>(0xba - 7 * i));
	};
	const auto attacks = [&](u32 who) {
		const Collector out = FromMemory(mem, OUTFIT_PART);
		const std::vector<float> row = RowOf(out.pictures.at(0), 1 + who);
		return std::vector<float>(row.end() - 3, row.end());
	};
	// Those of the story have names of their own, and the others those of all who fight with the same.
	put(0, 38, 5, 3, 0xf821, 0xa7);
	EXPECT_EQ(attacks(0), (std::vector<float>{5 * 16 + 2, 5 * 16 + 3, 5 * 16 + 9}));
	put(1, 16, 6, 2, 0x1d0, 7);
	EXPECT_EQ(attacks(1), (std::vector<float>{15 * 16 + 1, 15 * 16 + 14, 0})) << "the weapon allows two";
	put(0, 38, 5, 0, 0xf821, 7);
	EXPECT_EQ(attacks(0), (std::vector<float>{5 * 16 + 2, 0, 0})) << "always one";
	put(0, 38, 5, 3, 0xf821, 5);
	EXPECT_EQ(attacks(0), (std::vector<float>{5 * 16 + 2, 0, 5 * 16 + 9})) << "there is no second one";
	put(3, 16, 7, 3, 0, 0);
	mem.Put<u8>(PEOPLE + 3 * 0x140 + 0x64, 0x39);
	EXPECT_EQ(attacks(3), (std::vector<float>(3))) << "nothing at all";
	mem.Put<u8>(PEOPLE + 3 * 0x140 + 0x64, 0x39 ^ 24);
	EXPECT_EQ(attacks(3), (std::vector<float>{304 + 24, 0, 0})) << "a sorcerer";
	mem.Put<u8>(PEOPLE + 3 * 0x140 + 0x64, 0x39 ^ 25);
	EXPECT_EQ(attacks(3), (std::vector<float>(3))) << "there is no such spell";
	mem.Put<u8>(PEOPLE + 0x64, 0x39 ^ 1);
	EXPECT_EQ(attacks(0), (std::vector<float>{5 * 16 + 2, 0, 5 * 16 + 9})) << "whoever has attacks makes them";
	EXPECT_EQ(attacks(2), (std::vector<float>(3))) << "nobody";
	put(0, 38, 5, 3, 0xf821, 7);
	mem.Put<u16>(PEOPLE + 0x92, 0x59c6);
	mem.Put<u16>(WORN - 4, 5);
	EXPECT_EQ(attacks(0), (std::vector<float>{5 * 16 + 2, 0, 0})) << "without a weapon";
	PutSomeone(mem, PEOPLE + 0x140, {70, 5, 1, 1, 1});
	EXPECT_EQ(attacks(1), (std::vector<float>(3))) << "there are no names for him";

	const auto skill = [&](u32 number) { return NumberAt(FromMemory(mem, OUTFIT_PART).pictures.at(0), 1, 15 + number); };
	for (u32 i = 0; i < 51; i++)
		mem.Put<u16>(PEOPLE + 0xa6 + i * 2, static_cast<u16>(1000 ^ (0x5be - i * 0x13)));
	mem.Put<u8>(PEOPLE + 0x127, 0xb3 ^ 3);
	mem.Put<u8>(PEOPLE + 0x12d, 0x89 ^ 51);
	mem.Put<u8>(PEOPLE + 0x128, 0xac ^ 52);
	for (u32 i = 0; i < 51; i++)
		EXPECT_EQ(skill(i), i == 2 || i == 50 ? 3000 : 1000) << i;
}

TEST(ValkyrieProfile2, HasTheBattlefieldAndTheSigns)
{
	GuestMemory mem = Fighting();
	const Collector out = FromMemory(mem, FIELD_PART);
	ASSERT_EQ(out.pictures.size(), 4u);
	ASSERT_TRUE(Find(out, "ground") && Find(out, "signs") && Find(out, "foes"));
	ExpectMadeUpPicture(*Find(out, "ground"), 128, 128, 4);
	ExpectMadeUpPicture(*Find(out, "signs"), 128, 64, 8);
	const Picture& foes = *Find(out, "foes");
	EXPECT_EQ(foes.height, 640);
	EXPECT_EQ(TextAt(foes, 0), "Troll");
	EXPECT_EQ(TextAt(foes, 0x152 - 0xa5), "Phantom Guardian");
	EXPECT_EQ(TextAt(foes, 639), "Dog");
	EXPECT_EQ(out.pictures.back().name, "field") << "it says which battlefield the others belong to, and so it comes last";
	const s32 stamp = mem.Read(GAME)[Mapped];
	EXPECT_EQ(RowOf(out.pictures.back(), 0), (std::vector<float>{static_cast<float>(stamp), 0, 0, 128, 128}));
	std::fill_n(mem.Bytes().begin() + GROUND_FILE + 0x1000, 0x400, 0);
	EXPECT_NE(mem.Read(GAME)[Mapped], stamp);
	for (u8 i = 0; i < 16; i++)
	{
		mem.Put<u8>(GROUND_FILE + 0x20, i);
		EXPECT_EQ(mem.Read(GAME)[Mapped] & 1, 1) << "never 0";
	}

	// A small field in its picture: only two of the pixels are not empty.
	std::vector<u8> small = PictureFile(128, 128, 4);
	const size_t indices = 0x10 + 0xf0 + 64 + 0x100;
	std::fill(small.begin() + indices, small.end(), 0);
	small[0x10 + 0xf0 + 3] = 0;
	small[0x10 + 0xf0 + 7] = 0x80;
	small[indices + (10 * 128 + 30) / 2] = 1;
	small[indices + (120 * 128 + 99) / 2] = 0x10;
	PutBytes(mem, GROUND_FILE, small);
	mem.Put<u8>(TEXTS_FILE + 0x80 + 3 * 8, 0xf0);
	mem.Put<u32>(TEXTS_FILE + 0x54, 0xffffffff);
	const Collector changed = FromMemory(mem, FIELD_PART);
	ASSERT_TRUE(Find(changed, "field") && Find(changed, "foes"));
	EXPECT_EQ(RowOf(*Find(changed, "field"), 0), (std::vector<float>{static_cast<float>(mem.Read(GAME)[Mapped]), 30, 10, 100, 121}));
	EXPECT_EQ(TextAt(*Find(changed, "foes"), 0), "?roll") << "a letter that is not one of ours";
	for (const u32 size : {0xfffffff8u, 0x20000u})
	{
		mem.Put<u32>(GROUND_FILE + 4, size);
		EXPECT_EQ(mem.Read(GAME)[Mapped], 0) << "smaller than nothing, or too large";
	}
	mem = Fighting();
	mem.Put<u32>(TEXTS_FILE + 0x20, 0x40001);
	EXPECT_FALSE(Find(FromMemory(mem, FIELD_PART), "field")) << "too many texts";

	for (const u32 at : {PARTY_BAR, ROUND_MAP, DISPLAY, PICTURE_LISTS + 24, PICTURE_LISTS + 0x100, GROUND_FILE, SIGNS_FILE, GROUND_FILE + 4, SIGNS_FILE + 4, 0x35e170u, TEXTS,
			 TEXTS + 0x94, TEXTS_FILE + 0x20})
	{
		GuestMemory other = Fighting();
		other.Put<u32>(at, 0);
		EXPECT_TRUE(!Find(FromMemory(other, FIELD_PART), "field")) << std::hex << at;
	}
	EXPECT_TRUE(FromMemory(InDungeon(), FIELD_PART).pictures.empty());

	// Outside of a fight nothing is missing, or the page would ask again every two seconds. And the map in towns and fights.
	const auto complete = [](const GuestMemory& now, u32 which = FIELD_PART) {
		const Parts part = DISC_PART << (1 + which);
		std::vector<Snapshot> shots = TexturesInMemory(GAME, part);
		CaptureMain(shots, now.Bytes());
		return PublishTextures(shots, Collector().Sink()) == part;
	};
	EXPECT_TRUE(complete(InDungeon()));
	EXPECT_TRUE(complete(Fighting()));
	EXPECT_TRUE(complete(InDungeon(), MAP_PART));
	EXPECT_TRUE(complete(InTown(), MAP_PART));
	EXPECT_TRUE(complete(Fighting(), MAP_PART));
	mem = Fighting();
	mem.Put<u32>(PARTY_BAR, 0);
	EXPECT_FALSE(complete(mem)) << "a fight that is still loading";
}

// ---- The disc ----

namespace
{
	constexpr u32 PORTRAITS = 1137976, LETTERS = 273037, MENU = 1138296, STONE_FILE = 1263460, SKILLS = 1138711, ATTACKS = 1138723;

	/// Packed without repeating anything: a byte that says so before every eight, or two before every sixteen pairs.
	std::vector<u8> Packed(std::vector<u8> bytes, u8 form = 1, char kind = 'Z')
	{
		std::vector<u8> out(16);
		const size_t unit = form == 3 ? 2 : 1;
		bytes.resize((bytes.size() + unit - 1) / unit * unit);
		for (size_t i = 0; i < bytes.size(); i++)
		{
			if (i % (8 * unit * unit) == 0)
				out.insert(out.end(), unit, 0xff);
			out.push_back(bytes[i]);
		}
		if (kind == 'E')
		{
			constexpr u8 key[] = {0x66, 0x66, 0x54, 0x42, 0xb3, 0x79, 0xf0, 0xc7, 0xe7, 0xd5, 0x1e, 0x4b, 0x7b, 0xa4, 0x1c, 0x7d};
			for (size_t i = 16; i < out.size(); i++)
				out[i] = static_cast<u8>((out[i] ^ key[i % 16]) + 3 + 3 * (i - 16));
		}
		out[0] = 'S';
		out[1] = 'L';
		out[2] = static_cast<u8>(kind);
		out[3] = form;
		PutWord(out, 4, static_cast<u32>(out.size() - 16));
		PutWord(out, 8, static_cast<u32>(bytes.size()));
		return out;
	}

	u8 LetterByte(size_t i) { return static_cast<u8>(i * 37 + i / 251); }

	struct Parts
	{
		std::vector<u8> file;
		size_t end = 0;

		explicit Parts(size_t size)
			: file(size)
		{
		}

		/// Puts a part behind the ones before it, each with how far it is to the next one.
		void Add(std::vector<u8> part, bool last = false)
		{
			PutWord(part, 12, last ? 0 : static_cast<u32>(part.size()));
			std::copy(part.begin(), part.end(), file.begin() + end);
			end += part.size();
		}

		void At(size_t at, const std::vector<u8>& part) { std::copy(part.begin(), part.end(), file.begin() + at); }
	};

	using Files = std::map<u32, std::vector<u8>>;
	constexpr std::pair<u32, u32> CHECKSUMS[] = {{LETTERS, 0xa69b7921}, {PORTRAITS, 0xf7784bdb}, {MENU, 0x90cdd50b}, {STONE_FILE, 0xc7426634},
		{SKILLS, 0x1b246e68}, {ATTACKS, 0x6bbe4658}};

	const Files& GameFiles()
	{
		static const Files files = [] {
			Files all;
			std::vector<u8> font(0x180 + 95 * 448);
			PutWord(font, 0x30, 0x180);
			PutWord(font, 0x34, 95);
			for (size_t i = 0x180; i < font.size(); i++)
				font[i] = LetterByte(i - 0x180);
			// All of it would not fit without repeating anything, so that most of the letters are one value.
			std::vector<u8> packed = Packed({font.begin(), font.begin() + 0x180 + 16 * 448});
			PutWord(packed, 8, static_cast<u32>(font.size()));
			packed[3] = 2;
			for (size_t left = 79 * 448; left;)
			{
				const size_t once = std::min<size_t>(left, 274);
				packed.insert(packed.end(), {0, static_cast<u8>(once - 19), 0xf0, 0x55});
				// Seven more follow under one byte of flags.
				left -= once;
				for (u32 i = 1; i < 8 && left; i++)
				{
					const size_t more = std::min<size_t>(left, 274);
					packed.insert(packed.end(), {static_cast<u8>(more - 19), 0xf0, 0x55});
					left -= more;
				}
			}
			PutWord(packed, 4, static_cast<u32>(packed.size() - 16));
			Parts letters(34816);
			letters.At(23184, packed);
			all[LETTERS] = letters.file;

			Parts portraits(645120);
			portraits.Add(Packed(TextFile({{0x61, "Long Sword"}, {0x61 + 703, "The last one"}}), 1, 'E'));
			portraits.Add(Packed(PictureFile(64, 16, 8), 3));
			portraits.Add(Packed({1, 2, 3, 4}));
			for (u32 i = 0; i < 53; i++)
			{
				std::vector<u8> face = PictureFile(128, 128, 4);
				face[0x10 + 0xf0] = static_cast<u8>(i);
				portraits.Add(Packed(face), i == 52);
			}
			all[PORTRAITS] = portraits.file;

			Parts menu(675840);
			menu.At(16, Packed(TextFile({{0x50, ""}, {0x51, "Silmeria"}, {0x50 + 56, "Woltar"}})));
			menu.At(549648, Packed(PictureFile(128, 64, 8)));
			all[MENU] = menu.file;

			Parts stones(303104);
			stones.Add(Packed({1, 2}));
			stones.Add(Packed(TextFile({{0x10d + 1, "Fire Attack 150%"}, {0x173, "Nowhere"}, {0x173 + 468, "A name that is too long for its line"}})));
			stones.Add(Packed({1, 2}));
			stones.Add(Packed(PictureFile(64, 64, 8)), true);
			all[STONE_FILE] = stones.file;

			Parts skills(24576);
			skills.At(18960, Packed(TextFile({{0x1b, "First"}, {0x1b + 50, "Unholy Purifier"}})));
			all[SKILLS] = skills.file;

			Parts attacks(47104);
			attacks.At(24464, Packed(TextFile({{0x30d, "Dual Tusks"}, {0x35e, "Double Swing"}, {0x30d + 303, "The last one"}, {0x584, "Fire Storm"}, {0x59b, "Nothing"}})));
			all[ATTACKS] = attacks.file;

			return all;
		}();
		return files;
	}

	bool Publishes(Files files, Collector& out, bool checksums = true)
	{
		Disc disc;
		for (auto& [sector, bytes] : files)
		{
			if (checksums)
				ForceChecksum(bytes, std::ranges::find(CHECKSUMS, sector, &std::pair<u32, u32>::first)->second);
			disc.Add(sector, 0) = bytes;
		}
		return PublishDisc(GAME, disc.Reader(), out.Sink(), -1);
	}
} // namespace

TEST(ValkyrieProfile2, FindsItsPicturesOnTheDisc)
{
	Collector out;
	EXPECT_TRUE(Publishes(GameFiles(), out));
	for (const char* name : {"letters", "plate", "rock", "world", "faces", "people", "effects", "places", "items", "skills", "attacks"})
		EXPECT_TRUE(Find(out, name)) << name;
	EXPECT_EQ(out.pictures.size(), 11u);
	ExpectMadeUpPicture(*Find(out, "plate"), 64, 16, 8);
	ExpectMadeUpPicture(*Find(out, "rock"), 128, 64, 8);
	ExpectMadeUpPicture(*Find(out, "world"), 64, 64, 8);

	const Picture& faces = *Find(out, "faces");
	ASSERT_EQ(faces.width, 1024);
	ASSERT_EQ(faces.height, 7 * 128);
	for (const u32 face : {0u, 1u, 8u, 52u})
	{
		for (int i = 0; i < 128 * 128; i++)
		{
			const int index = IndexAt(i % 128, i / 128, 4);
			const u32 colour = index ? ArgbColour(index) : (ArgbColour(0) & 0xff00ffff) | face << 16;
			ASSERT_EQ(faces.pixels[(face / 8 * 128 + i / 128) * 1024 + face % 8 * 128 + i % 128], colour) << face << " " << i;
		}
	}
	Collector few;
	few.limit = 3;
	EXPECT_FALSE(Publishes(GameFiles(), few));
	EXPECT_EQ(few.pictures.size(), 3u) << "nobody wants the rest";
}

TEST(ValkyrieProfile2, TakesTheNamesOutOfTheGamesTexts)
{
	Collector out;
	ASSERT_TRUE(Publishes(GameFiles(), out));
	const auto text = [&](const char* name, u32 row) { return TextAt(*Find(out, name), row); };
	EXPECT_EQ(Find(out, "people")->height, 57);
	EXPECT_EQ(text("people", 0), "");
	EXPECT_EQ(text("people", 1), "Silmeria");
	EXPECT_EQ(text("people", 2), "") << "there is no text with this number";
	EXPECT_EQ(text("people", 56), "Woltar");
	EXPECT_EQ(text("effects", 1), "Fire Attack 150%");
	EXPECT_EQ(Find(out, "effects")->height, 88);
	EXPECT_EQ(text("places", 0), "Nowhere");
	EXPECT_EQ(text("places", 468), "A name that is too long for its l");
	EXPECT_EQ(text("items", 0), "Long Sword") << "encrypted";
	EXPECT_EQ(text("items", 703), "The last one");
	EXPECT_EQ(text("skills", 0), "First");
	EXPECT_EQ(text("skills", 50), "Unholy Purifier");
	EXPECT_EQ(text("attacks", 0), "Dual Tusks");
	EXPECT_EQ(text("attacks", 0x51), "Double Swing");
	EXPECT_EQ(text("attacks", 303), "The last one");
	EXPECT_EQ(text("attacks", 304), "Fire Storm");
	EXPECT_EQ(text("attacks", 327), "Nothing");
	EXPECT_EQ(Find(out, "attacks")->height, 328);
}

TEST(ValkyrieProfile2, HasTheLetteringWithoutItsShadow)
{
	Collector out;
	ASSERT_TRUE(Publishes(GameFiles(), out));
	const Picture& letters = *Find(out, "letters");
	ASSERT_EQ(letters.width, 512);
	ASSERT_EQ(letters.height, 6 * 28);
	for (u32 letter = 0; letter < 95; letter++)
	{
		for (u32 i = 0; i < 32 * 28; i++)
		{
			const u32 at = letter * 448 + i / 2, level = (letter < 16 ? LetterByte(at) : 0x55) >> i % 2 * 4 & 15;
			const u32 light = level > 7 ? (level - 7) * 255 / 8 : 0;
			ASSERT_EQ(letters.pixels[(letter / 16 * 28 + i / 32) * 512 + letter % 16 * 32 + i % 32], light << 24 | 0xffffff) << letter << " " << i;
		}
	}
}

TEST(ValkyrieProfile2, UnpacksEveryForm)
{
	// The names of the skills, packed in the different ways.
	const std::vector<u8> plain = TextFile({{0x1b, "ABABABABABAB"}, {0x1c, "CCCCCCCCCCCCCCCCCCCCCCCCC"}});
	const auto name = [](std::vector<u8> part, u32 row) {
		Files files = GameFiles();
		std::vector<u8>& skills = files[SKILLS];
		std::fill(skills.begin() + 18960, skills.end(), 0);
		std::copy(part.begin(), part.end(), skills.begin() + 18960);
		Collector out;
		EXPECT_TRUE(Publishes(files, out));
		return TextAt(*Find(out, "skills"), row);
	};
	EXPECT_EQ(name(Packed(plain), 0), "ABABABABABAB");
	EXPECT_EQ(name(Packed(plain, 3), 0), "ABABABABABAB");
	EXPECT_EQ(name(Packed(plain, 2, 'E'), 1), "CCCCCCCCCCCCCCCCCCCCCCCCC");

	// The start as it is, and then the texts as repetitions.
	const u32 body = 0x80 + 16;
	const std::vector<u8> head(plain.begin(), plain.begin() + body);
	const auto with = [&](u8 form, std::initializer_list<u8> rest) {
		std::vector<u8> part = Packed(head, form);
		part.insert(part.end(), rest);
		PutWord(part, 4, static_cast<u32>(part.size() - 16));
		PutWord(part, 8, static_cast<u32>(plain.size()));
		return part;
	};
	static_assert(body % 8 == 0 && body % 32 == 16);
	const u8 a = CodeOf('A'), b = CodeOf('B'), c = CodeOf('C');
	EXPECT_EQ(name(with(1, {0x9b, a, b, 2, 0x70, 0, c, 1, 0xf0, 1, 0x30, 0}), 0), "ABABABABABAB") << "two and ten from two before";
	EXPECT_EQ(name(with(1, {0x9b, a, b, 2, 0x70, 0, c, 1, 0xf0, 1, 0x30, 0}), 1), "CCCCCCCCCCCCCCCCCCCCCCCCC");
	EXPECT_EQ(name(with(2, {0x2b, a, b, 2, 0x70, 0, 6, 0xf0, c, 0}), 1), "CCCCCCCCCCCCCCCCCCCCCCCCC") << "one value 25 times";
	EXPECT_EQ(name(with(2, {0x4b, a, b, 2, 0x70, 0, c, 0xff, c, 0xf4, 0}), 1), "CCCCCCCCCCCCCCCCCCCCCCCCC") << "18 times and 7 times";
	EXPECT_EQ(name(with(3, {a, b, a, b, a, b, a, b, a, b, a, b, 0, c, c, c, 2, 0, 1, 0x90, 0, 0}), 1), "CCCCCCCCCCCCCCCCCCCCCCCCC") << "eleven pairs from one before";
	EXPECT_EQ(name(with(1, {0x9b, a, b, 0, 0x70, 0, c, 1, 0xf0, 1, 0x30, 0}), 0), "") << "a repetition of what is not there yet";
}

TEST(ValkyrieProfile2, StaysInsideOfDamagedFiles)
{
	const auto result = [](const Files& files, bool checksums = true) {
		Collector out;
		return Publishes(files, out, checksums);
	};
	EXPECT_TRUE(result(GameFiles()));
	EXPECT_FALSE(result(GameFiles(), false)) << "other files than expected";
	for (const auto& [sector, bytes] : GameFiles())
	{
		Files files = GameFiles();
		files.erase(sector);
		Collector out;
		EXPECT_FALSE(Publishes(files, out)) << sector;
		EXPECT_TRUE(out.pictures.empty());
	}
	const auto changed = [&](u32 file, size_t at, u32 value) {
		Files files = GameFiles();
		PutWord(files[file], at, value);
		return result(files);
	};
	EXPECT_FALSE(changed(LETTERS, 23184 + 4, 34816)) << "longer than the file";
	EXPECT_FALSE(changed(LETTERS, 23184 + 4, 100)) << "it ends too early";
	EXPECT_FALSE(changed(LETTERS, 23184 + 16, 0)) << "a repetition of nothing";
	EXPECT_FALSE(changed(LETTERS, 23184 + 16, 0x00000500)) << "of something before the start";
	EXPECT_FALSE(changed(LETTERS, 23184 + 16, 0x3000ff01)) << "of what is there already";
	EXPECT_FALSE(changed(PORTRAITS, 12, 0)) << "too few parts";
	EXPECT_FALSE(changed(PORTRAITS, 12, 1)) << "parts that lead nowhere";
	u32 last_but_one = 0;
	for (u32 i = 0; i < 54; i++)
	{
		u32 next;
		std::memcpy(&next, &GameFiles().at(PORTRAITS)[last_but_one + 12], 4);
		last_but_one += next;
	}
	EXPECT_FALSE(changed(PORTRAITS, last_but_one + 12, 645120 - last_but_one)) << "the last face is behind the end";
	EXPECT_FALSE(changed(STONE_FILE, 12, 0));
	EXPECT_FALSE(changed(MENU, 549648 + 8, 0)) << "no rock";

	// The picture's own file, unpacked.
	const auto publishes_rock = [&](const std::vector<u8>& picture) {
		Files files = GameFiles();
		const std::vector<u8> packed = Packed(picture);
		std::copy(packed.begin(), packed.end(), files[MENU].begin() + 549648);
		return result(files);
	};
	const auto with_rock = [&](size_t at, u8 value) {
		std::vector<u8> picture = PictureFile(128, 64, 8);
		picture[at] = value;
		return publishes_rock(picture);
	};
	constexpr u32 block = 0x10 + 0xf0 + 1024;
	EXPECT_TRUE(with_rock(block + 0xf, 7)) << "the rest of its height is not there";
	EXPECT_FALSE(with_rock(0, 'G'));
	EXPECT_FALSE(with_rock(0x1f, 1)) << "a block behind the end";
	EXPECT_FALSE(with_rock(0x23, 1)) << "a palette behind the end";
	EXPECT_FALSE(with_rock(block + 0xc, 0)) << "without a palette";
	EXPECT_FALSE(with_rock(block + 0xe, 3));
	EXPECT_FALSE(with_rock(block + 0xe, 10));
	EXPECT_FALSE(with_rock(block + 0xf, 10));
	EXPECT_FALSE(with_rock(block + 7, 1)) << "more than the file has";
	std::vector<u8> rock = PictureFile(128, 64, 8);
	PutWord(rock, 0x10 + 0xc, static_cast<u32>(rock.size()) - 0x10 - 0x20);
	rock[rock.size() - 0x20 + 0xc] = 0x13;
	rock[rock.size() - 0x20 + 0xe] = 7;
	rock[rock.size() - 0x20 + 0xf] = 6;
	EXPECT_FALSE(publishes_rock(rock)) << "a block that starts just before the end";

	// Packed parts that end after each of the first bytes, one after the other at the end of the memory for them.
	for (const u8 form : {1, 2, 3})
	{
		for (const u8 flags : {0x00, 0x01, 0xfe, 0xff})
		{
			for (u32 size = 0; size < 40; size++)
			{
				std::vector<u8> part = Packed(std::vector<u8>(64, 7), form);
				std::fill(part.begin() + 16, part.end(), 0xf0);
				part[16] = flags;
				part[17] = 0xff;
				PutWord(part, 4, size);
				PutWord(part, 8, 0x3000);
				Files short_files = GameFiles();
				std::copy(part.begin(), part.end(), short_files[LETTERS].begin() + 23184);
				EXPECT_FALSE(result(short_files)) << int(form) << " " << int(flags) << " " << size;
			}
		}
	}

	// Texts that begin behind the end of their file are empty.
	std::vector<u8> texts = TextFile({{0x1b, "First"}});
	PutWord(texts, 0x84, 0x7fffffff);
	Files files = GameFiles();
	const std::vector<u8> packed = Packed(texts);
	std::copy(packed.begin(), packed.end(), files[SKILLS].begin() + 18960);
	Collector out;
	EXPECT_TRUE(Publishes(files, out));
	EXPECT_EQ(TextAt(*Find(out, "skills"), 0), "");
}

// ---- The game's own gauges ----

namespace
{
	constexpr u32 ALL = ~Bit(Item::Other);

	void ExpectHidden(const GuestMemory& before, u32 items, const GuestMemory& after)
	{
		std::vector<u8> memory = before.Bytes();
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, memory, items, false));
		EXPECT_EQ(memory, after.Bytes());
		EXPECT_FALSE(display.Update(GAME, memory, items, false));
		EXPECT_TRUE(display.Update(GAME, memory, 0, false));
		EXPECT_EQ(memory, before.Bytes());
		memory = after.Bytes();
		EXPECT_TRUE(AfterLoading().Update(GAME, memory, 0, false)) << "saved without them";
		EXPECT_EQ(memory, before.Bytes());
	}
} // namespace

TEST(ValkyrieProfile2, ItsGaugesLeaveTheScreen)
{
	ExpectTheReaderDoesNotNotice(GAME, InDungeon().Bytes());
	ExpectTheReaderDoesNotNotice(GAME, Fighting().Bytes());

	GuestMemory expected = InDungeon();
	expected.Put<u32>(SMALL_MAP + 0x15b0, 0x30000000);
	ExpectHidden(InDungeon(), Bit(Item::Map), expected);

	expected = Fighting();
	const auto hide = [&](u32 items, std::initializer_list<u32> objects) {
		for (const u32 object : objects)
			expected.Put<u32>(object + 0x64, 0x80010200);
		ExpectHidden(Fighting(), items, expected);
	};
	hide(Bit(Item::Map), {ROUND_MAP});
	hide(Bit(Item::Map) | Bit(Item::Energy), {POINTS_BAR});
	hide(Bit(Item::Map) | Bit(Item::Energy) | Bit(Item::Health), {PARTY_BAR, HEALTH_BAR});
	hide(Bit(Item::Map) | Bit(Item::Energy) | Bit(Item::Health) | Bit(Item::Heat), {HEAT_BAR});
	expected.Put<u32>(TARGET_BOX + 0x308, 0);
	hide(ALL, {});
}

TEST(ValkyrieProfile2, TheSmallMapComesAndGoesAsThePlayerWants)
{
	GuestMemory mem = InDungeon();
	OwnDisplay display;
	// It is just coming, and would not stay hidden if the game went on with that.
	mem.Put(SMALL_MAP + 0x15b0, 48.0f);
	mem.Put<u32>(SMALL_MAP + 0x15c0, 0x1c);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ALL, false));
	GuestMemory expected = InDungeon();
	expected.Put<u32>(SMALL_MAP + 0x15b0, 0x30000000);
	EXPECT_EQ(mem.Bytes(), expected.Bytes());
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), InDungeon().Bytes());

	for (const auto& [at, value] : {std::pair<u32, u32>{SMALL_MAP + 0x15b0, 0}, {SMALL_MAP + 0x15c0, 0x10}, {SMALL_MAP + 0x15b0, 0x43000001}, {SMALL_MAP, 0}})
	{
		mem = InDungeon();
		mem.Put<u32>(at, value);
		const std::vector<u8> before = mem.Bytes();
		EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ALL, false)) << std::hex << at << " " << value;
		EXPECT_EQ(mem.Bytes(), before);
	}
}

TEST(ValkyrieProfile2, ItsGaugesComeBackWhereTheyAreNotFound)
{
	ExpectItemsComeBackWithout(GAME, InDungeon().Bytes(), MANAGER, 0);
	ExpectItemsComeBackWithout(GAME, InDungeon().Bytes(), STAGE + 0xc8, 0);
	ExpectItemsComeBackWithout(GAME, Fighting().Bytes(), FIGHT, 0);
	GuestMemory mem = Fighting();
	OwnDisplay display;
	ASSERT_TRUE(display.Update(GAME, mem.Bytes(), ALL, false));
	mem.Put<u8>(FIGHT_PARTS + 0x20 + 0x4c, 4);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false)) << "the fight is over, and so there is no page";
	GuestMemory expected = Fighting();
	expected.Put<u8>(FIGHT_PARTS + 0x20 + 0x4c, 4);
	EXPECT_EQ(mem.Bytes(), expected.Bytes());
}

TEST(ValkyrieProfile2, OtherObjectsAreLeftAlone)
{
	for (const u32 object : {ROUND_MAP, PARTY_BAR, POINTS_BAR, HEALTH_BAR, HEAT_BAR, TARGET_BOX})
	{
		GuestMemory mem = Fighting();
		mem.Bytes()[object] ^= 4;
		std::vector<u8> memory = mem.Bytes();
		EXPECT_TRUE(OwnDisplay().Update(GAME, memory, ALL, false));
		EXPECT_TRUE(std::equal(memory.begin() + object, memory.begin() + object + 0x400, mem.Bytes().begin() + object)) << std::hex << object;
	}
	GuestMemory mem = Fighting();
	for (const u32 object : {ROUND_MAP, PARTY_BAR, POINTS_BAR, HEALTH_BAR, HEAT_BAR})
		mem.Put<u32>(object + 0x64, 0x80010000);
	mem.Put(TARGET_BOX + 0x308, .5f);
	const std::vector<u8> before = mem.Bytes();
	EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ALL, false));
	EXPECT_EQ(mem.Bytes(), before) << "they are drawn in another way";
}

namespace
{
	constexpr Game JAPAN = Game::ValkyrieProfile2Japan;
	constexpr u32 SCENE = 0x1d5908, BATTLE = 0x373080;

	class ValkyrieEditions : public testing::TestWithParam<Game>
	{
	protected:
		GuestMemory Scene(GuestMemory mem, bool fight = false)
		{
			if (GetParam() == GAME)
				return mem;
			auto& bytes = mem.Bytes();
			std::copy_n(bytes.begin() + BLOCKS, 128, bytes.begin() + 0x1d3590);
			std::fill_n(bytes.begin() + BLOCKS, 128, 0);
			mem.Put<u32>(0x3643b8, LEVEL_TABLE);
			mem.Put<u32>(0x364410, STONE_TABLE);
			mem.Put<u32>(SCENE, fight ? BATTLE + 0x10 : FIELD);
			if (fight)
			{
				mem.Put<u32>(BATTLE, FIGHT_DATA);
				mem.Put<u32>(BATTLE + 0x28, FIGHT_PARTS + 0x20);
				mem.Put<u32>(FIGHT_PARTS, 0);
				mem.Put<u32>(FIGHTER_LIST, 0x16f6a0);
				mem.Put<u32>(DISPLAY, 0x16f0c0);
				mem.Put<u32>(ROUND_MAP, 0x172e60);
				mem.Put<u32>(PARTY_BAR, 0x16eeb0);
				mem.Put<u32>(POINTS_BAR, 0x175350);
				mem.Put<u32>(HEALTH_BAR, 0x1752a0);
				mem.Put<u32>(HEAT_BAR, 0x174d30);
				mem.Put<u32>(TARGET_BOX, 0x1755b0);
			}
			else
			{
				mem.Put<u32>(FIELD, 0x1613a0);
				mem.Put<u32>(SMALL_MAP, 0x1653f0);
			}
			return mem;
		}
	};
	INSTANTIATE_TEST_SUITE_P(Discs, ValkyrieEditions, testing::Values(GAME, JAPAN));
} // namespace

TEST_P(ValkyrieEditions, MatchesTheProgramAndChecksTheCurrentScene)
{
	const Game game = GetParam();
	const Game other = game == GAME ? JAPAN : GAME;
	const GuestMemory mem = Scene(Fighting(), true);
	EXPECT_EQ(Identify(game == GAME ? "SLUS-21452" : "SLPM-66419", game == GAME ? 0xcc96ce93 : 0x774de8e2), game);
	EXPECT_EQ(Identify("SLPM-66419", 0xcc96ce93), Game::None);
	EXPECT_EQ(mem.Read(other)[Valid], 0);
	Frame expected = Fighting().Read(GAME);
	expected[Id] = static_cast<s32>(game);
	EXPECT_EQ(mem.Read(game), expected);
	ExpectRejected<u8>(mem, game, FIGHT_PARTS + 0x20 + 0x4c, 5, "the results");
	ExpectRejected<u32>(mem, game, FIGHTER_LIST, 0, "not the fighters");
	const Collector out = FromMemory(mem, FIELD_PART, game);
	ASSERT_TRUE(Find(out, "field") && Find(out, "ground") && Find(out, "signs"));
	EXPECT_EQ(Find(out, "foes") != nullptr, game == GAME);
	if (game == JAPAN)
	{
		for (const u32 at : {SCENE, BATTLE + 0x28, DISPLAY})
		{
			GuestMemory broken = mem;
			broken.Put<u32>(at, 0);
			EXPECT_EQ(broken.Read(game)[Valid], 0);
			EXPECT_FALSE(OwnDisplay().Update(game, broken.Bytes(), ALL, false));
		}
	}
}

TEST_P(ValkyrieEditions, PutsEveryPartOfTheFightBack)
{
	const Game game = GetParam();
	const GuestMemory mem = Scene(Fighting(), true);
	ExpectTheReaderDoesNotNotice(game, mem.Bytes());
	GuestMemory expected = mem;
	for (const u32 at : {ROUND_MAP, PARTY_BAR, POINTS_BAR, HEALTH_BAR, HEAT_BAR})
		expected.Put<u32>(at + 0x64, 0x80010200);
	expected.Put<u32>(TARGET_BOX + 0x308, 0);
	OwnDisplay display;
	std::vector<u8> bytes = mem.Bytes();
	EXPECT_TRUE(display.Update(game, bytes, ALL, false));
	EXPECT_TRUE(bytes == expected.Bytes());
	EXPECT_TRUE(display.Update(game, bytes, 0, false));
	EXPECT_TRUE(bytes == mem.Bytes());
}

TEST_P(ValkyrieEditions, HasThePartyAndTheMapOnlyWithTheFieldManager)
{
	const Game game = GetParam();
	const Frame town = Scene(InTown()).Read(game);
	ASSERT_EQ(town[Valid], 1);
	EXPECT_EQ(town[Members], 3);
	EXPECT_EQ(town[Money], 148115);
	GuestMemory mem = Scene(InDungeon());
	const Frame dungeon = mem.Read(game);
	ASSERT_EQ(dungeon[Valid], 1);
	EXPECT_NE(dungeon[Mapped], 0);
	EXPECT_EQ(dungeon[Explored], game == GAME ? InDungeon().Read(GAME)[Explored] : -1);
	EXPECT_TRUE(Find(FromMemory(mem, MAP_PART, game), "rooms"));
	ExpectTheReaderDoesNotNotice(game, mem.Bytes());
	mem.Put<u32>(FIELD, 0);
	EXPECT_EQ(mem.Read(game)[Valid], 0);
	if (game == JAPAN)
	{
		EXPECT_FALSE(OwnDisplay().Update(game, mem.Bytes(), ALL, false));
		mem.Put<u32>(SMALL_MAP + 0x15b0, 0x30000000);
		EXPECT_FALSE(AfterLoading().Update(game, mem.Bytes(), 0, false));
	}
}

TEST(ValkyrieProfile2, JapaneseWeaponNumbersExtendPastTheUsNames)
{
	GuestMemory mem = InTown();
	mem.Put<u32>(0x1d3590, PEOPLE);
	mem.Put<u32>(0x1d35d0, 2);
	for (u32 id : {725u, 734u, 999u, 1000u})
	{
		mem.Put<u16>(PEOPLE + 0x92, static_cast<u16>(id ^ 0x59c6));
		const Collector out = FromMemory(mem, OUTFIT_PART, JAPAN);
		const Picture* outfits = Find(out, "outfits");
		ASSERT_TRUE(outfits);
		EXPECT_EQ(NumberAt(*outfits, 1, 6), id < 1000 ? id : 0);
	}
}

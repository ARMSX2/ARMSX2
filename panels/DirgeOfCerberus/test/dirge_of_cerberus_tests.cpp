// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "panels/DirgeOfCerberus/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <bit>
#include <cmath>
#include <functional>
#include <random>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::DirgeOfCerberus;
	constexpr u32 DISPLAY = 0x238000, PERSONS = 0x976000, PERSON = 0x9768c0, BAG = 0xa0b340, PLACES = 0xa0b000, GUNS = 0xa0a980;
	constexpr u32 FIRST_GUN = 0xa0a510, ONE_GUN = 0xcc, RECORD = 0xa0b740, COUNTERS = 0xa0b440, STAGE = 0x00930000;
	constexpr u32 GAUGES = 0x00a50000, WEAPONS = 0x00a51000, NAMES = 0x01f00000, TEXTS = 0x01f20000;
	constexpr u32 FIGURED = 0x92b7c0, FIGURE = 0x14d8180, AREA = 0x00940000, PROGRAM = 0x00948000, AREA_TEXTS = 0x00950000, TEXT_FILE = 0x00958000;
	constexpr u32 MIXING_TABLE = 0x47dc10, STEP_MASK = 0x47ccb0 + 63;
	constexpr u32 NOTHING = 0xffffffff;

	/// The numbers of the items in the made-up list of names, from 1.
	enum : s32
	{
		BULLETS = 1,
		SHELLS,
		POTION,
		ETHER,
		PISTOL,
		RIFLE,
		BARREL,
	};

	// ---- What the game scrambles ----

	/// A table like the game's: every value is there once.
	constexpr u8 Mixed(int i) { return static_cast<u8>(i * 7 + 3); }

	/// Turns bytes into what the game unscrambles to them.
	std::vector<u8> Scramble(std::vector<u8> bytes, u64 key)
	{
		const u32 high = static_cast<u32>(key >> 32), low = static_cast<u32>(key);
		u64 state = u64(std::rotl(low, 8)) << 32 | std::rotl(high, 16);
		u8 k[8];
		std::memcpy(k, &state, 8);
		k[0] += 0x45;
		for (int i = 1; i < 8; i++)
			k[i] = static_cast<u8>(((k[i] + 0xd4 + k[i - 1]) ^ (k[i - 1] << 2)) ^ 0x45);
		std::memcpy(&state, k, 8);
		std::array<u8, 256> back;
		for (int i = 0; i < 256; i++)
			back[Mixed(i)] = static_cast<u8>(i);
		std::vector<u64> keys{state};
		while (keys.size() < 32)
			keys.push_back(keys.back() * 5);
		bytes.resize((bytes.size() + 7) / 8 * 8);
		for (u64 at = 0; at < bytes.size(); at += 8)
		{
			const u64 mine = keys[at / 8 % 32];
			u64 block;
			std::memcpy(&block, &bytes[at], 8);
			block = ((std::rotl(block, 32) ^ mine) ^ ((at | at << 10 | at << 20 | at << 30) + 0xa1652347)) + mine;
			std::memcpy(&bytes[at], &block, 8);
			u8 last = static_cast<u8>(at / 8 ^ 0x45);
			for (int i = 0; i < 8; i++)
			{
				u8 value = bytes[at + i];
				for (int shift = 56; shift >= 0; shift -= 8)
					value = back[static_cast<u8>(value + static_cast<u8>(mine >> shift))];
				last = bytes[at + i] = value ^ last;
			}
		}
		return bytes;
	}

	void PutBytes(GuestMemory& mem, u32 at, std::span<const u8> bytes) { std::copy(bytes.begin(), bytes.end(), mem.Bytes().begin() + at); }

	/// The program of an area in the game's own form: a head, the constants, one method, its code and the texts.
	class Program
	{
	public:
		Program() { Text(""); }

		void Bytes(std::initializer_list<int> bytes) { code.insert(code.end(), bytes.begin(), bytes.end()); }
		void Call(const std::string& function)
		{
			const int name = Text(function);
			const int name_and_type = Constant(12, name);
			Bytes({0xb8, 0, Constant(10, name_and_type << 16)});
		}
		void Load(float value) { Bytes({0x12, Constant(4, std::bit_cast<u32>(value))}); }
		void Load(const std::string& text) { Bytes({0x13, 0, Constant(8, Text(text))}); }
		void Map(int number, float x, float z, float size)
		{
			Bytes({3 + number});
			Load(x);
			Load(z);
			Load(size);
			Call("setMap2");
		}
		void Mark(int kind, float x, float z)
		{
			Bytes({0x10, kind});
			Load(x);
			Load(z);
			Call("addMapMarker");
		}
		void Name(const char* function, const std::string& text)
		{
			Load(text);
			Call(function);
		}
		/// Fills in a number of four bytes, the upper first.
		void Set(size_t at, int value)
		{
			for (int i = 0; i < 4; i++)
				code[at + i] = static_cast<u8>(value >> (24 - 8 * i));
		}

		/// As it is on the disc, or as the game leaves it at `address` once it has opened the map.
		std::vector<u8> Build(u32 address = 0)
		{
			const int method = Text("gmap_exec");
			constexpr u32 HEAD = 0x38;
			const u32 methods = HEAD + static_cast<u32>(m_constants.size()) * 16, body = methods + 0x18, start = body + 0x10;
			const u32 texts = start + (static_cast<u32>(code.size()) + 7) / 8 * 8;
			std::vector<u8> file(texts);
			const auto put = [&](size_t at, u32 value, int bytes = 4) { std::memcpy(&file[at], &value, bytes); };
			put(8, static_cast<u32>(m_constants.size()), 2);
			put(0x10, 1, 2);
			put(0x18, HEAD + address);
			put(0x30, methods + address);
			put(methods + 2, method, 2);
			put(methods + 0x14, body + address);
			put(body + 8, static_cast<u32>(code.size()));
			put(body + 12, start + address);
			std::copy(code.begin(), code.end(), file.begin() + start);
			for (size_t i = 0; i < m_constants.size(); i++)
			{
				const auto& [kind, value, text] = m_constants[i];
				put(HEAD + i * 16, kind);
				put(HEAD + i * 16 + 8, kind == 1 ? static_cast<u32>(text.size()) : value);
				put(HEAD + i * 16 + 12, static_cast<u32>(file.size()) + address);
				file.insert(file.end(), text.begin(), text.end());
			}
			file.resize((file.size() + 7) / 8 * 8);
			const char* const kind = address ? "SSSS" : "TTTT";
			std::memcpy(&file[0], kind, 4);
			std::memcpy(&file[4], "\1\2\3\4", 4);
			if (address)
				return file;
			std::vector<u8> scrambled = Scramble({file.begin() + 8, file.end()}, 0x5454545401020304);
			scrambled.insert(scrambled.begin(), file.begin(), file.begin() + 8);
			return scrambled;
		}

		std::vector<u8> code;

	private:
		struct Entry
		{
			u32 kind, value;
			std::string text;
		};
		int Constant(u32 kind, u32 value, const std::string& text = {})
		{
			m_constants.push_back({kind, value, text});
			return static_cast<int>(m_constants.size()) - 1;
		}
		int Text(const std::string& text) { return Constant(1, 0, text); }

		std::vector<Entry> m_constants;
	};

	/// What the areas do: before the first step there is no map, step 1 has a map with two marks, and any other has a map without.
	Program Story()
	{
		Program p;
		p.Bytes({0x10, 63});
		p.Call("getZoneFlag");
		const size_t table = p.code.size();
		p.Bytes({0xaa});
		p.code.resize((table + 4) / 4 * 4 + 20);
		const size_t from = (table + 4) / 4 * 4;
		const auto here = [&] { return static_cast<int>(p.code.size() - table); };
		p.Set(from + 4, 0);
		p.Set(from + 8, 1);
		p.Set(from + 12, here());
		p.Bytes({0xb1});
		p.Set(from + 16, here());
		p.Map(2, 1000, -500, 4000);
		p.Name("setMapString", "AREA_A");
		p.Name("setMapMissionString", "GOAL_A");
		p.Mark(1, 2000, 500);
		p.Mark(3, 1000, -1500);
		p.Bytes({0xa7, 0, 4, 0xff, 0xb1}); // over a byte that is nothing
		p.Set(from, here());
		p.Map(0, 0, 0, 2048);
		p.Bytes({0xb1});
		return p;
	}

	void PutProgram(GuestMemory& mem, const std::vector<u8>& file)
	{
		mem.Put<u32>(AREA + 0x9c, PROGRAM);
		mem.Put<u32>(AREA + 0xa0, static_cast<u32>(file.size()));
		PutBytes(mem, PROGRAM, file);
	}

	void SetStep(GuestMemory& mem, u8 step) { mem.Put<u8>(AREA + 0x38 + 63, step ^ 0x5a); }

	// ---- What he has ----

	void PutText(GuestMemory& mem, u32 at, std::string_view text) { std::copy(text.begin(), text.end(), mem.Bytes().begin() + at); }

	void PutPlace(GuestMemory& mem, u32 index, u32 item, s32 count, u32 state = 0)
	{
		mem.Put<std::array<u32, 3>>(PLACES + index * 12, {item, static_cast<u32>(count), state});
	}

	void PutGun(GuestMemory& mem, u32 index, std::array<u32, 6> items, s16 rounds, s16 holds, u32 form, u32 flags = 0x100)
	{
		const u32 gun = FIRST_GUN + index * ONE_GUN;
		for (u32 slot = 0; slot < 6; slot++)
			mem.Put<u32>(gun + slot * 8, items[slot]);
		mem.Put(gun + 0x30, rounds);
		mem.Put(gun + 0x50, flags);
		mem.Put(gun + 0x60, form);
		mem.Put(gun + 0x94, holds);
	}

	void Count(GuestMemory& mem, u32 counter, s32 value) { mem.Put(COUNTERS + 0x10 + counter * 4, value); }

	/// He has a pistol in hand and a rifle for the same bullets, and stands east of the middle of a map.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put<u32>(0x470570, DISPLAY);
		mem.Put<u32>(DISPLAY + 0x34, 0x4a43e8);
		mem.Put<s32>(DISPLAY + 0xbb8, 4);
		mem.Put<u32>(DISPLAY + 0x4c, GAUGES);
		mem.Put<u32>(DISPLAY + 0x50, WEAPONS);
		mem.Put<u32>(GAUGES, 0x01000003);
		mem.Put<u32>(GAUGES + 0x48, 0x502);
		mem.Put<u32>(WEAPONS, 0x15000005);
		mem.Put<u32>(0x46d400, PERSONS);
		mem.Put<u32>(PERSONS, 2);
		mem.Put<u32>(PERSONS + 12 + 2 * 4, PERSON);
		mem.Put<s16>(PERSON + 4, 780);
		mem.Put<s16>(PERSON + 8, 100);
		mem.Put<s16>(PERSON + 0x20, 536);
		mem.Put<s16>(PERSON + 0x24, 34);
		mem.Put<u32>(PERSON + 0x80, BAG);
		mem.Put<u32>(PERSON + 0x84, GUNS);

		// Three kinds of items, and one more that he has nothing of.
		mem.Put<u32>(0x1fe0024, NAMES);
		mem.Put<u16>(NAMES, 4);
		constexpr struct
		{
			u16 kind, count;
		} kinds[] = {{0x6230, 2}, {0x6930, 2}, {0x7030, 2}, {0x7031, 1}};
		constexpr const char* names[] = {"Bullets", "Shells", "Potion \x83\xbf", "Ether \x87\x42", "Pistol", "Rifle", "Barrel \x83\xc1\x99"};
		u16 list = 0x40, text = 0x100;
		int item = 0;
		for (u32 i = 0; i < std::size(kinds); i++)
		{
			mem.Put<std::array<u16, 3>>(NAMES + 4 + i * 8, {kinds[i].count, kinds[i].kind, list});
			for (int n = 0; n < kinds[i].count; n++, list += 4, text += 0x20)
			{
				mem.Put<std::array<u16, 2>>(NAMES + list, {text, 0});
				PutText(mem, NAMES + text, names[item++]);
			}
		}

		for (u32 i = 0; i < 60; i++)
			PutPlace(mem, i, NOTHING, 0);
		PutPlace(mem, 0, 0x70300000, 1, 2);
		PutPlace(mem, 1, NOTHING, -5); // what is left there of something else
		PutPlace(mem, 2, 0x62300002, 7); // the list ends before it
		PutPlace(mem, 3, 0x62300000, 100);
		PutPlace(mem, 5, 0x69300001, 2);
		PutPlace(mem, 9, 0x69300000, 3);
		PutPlace(mem, 59, 0x62300001, 8);
		mem.Put<s16>(BAG, 9);
		mem.Put<s16>(BAG + 0x28, 50);
		mem.Put<u32>(BAG + 0x34, PLACES);
		mem.Put<u32>(GUNS, 0);
		mem.Put<u32>(GUNS + 0x10, FIRST_GUN);
		PutGun(mem, 0, {0x70300000, 0x70310000, NOTHING, NOTHING, NOTHING, 0x62300000}, 12, 18, 1 << 5 | 1 << 2);
		PutGun(mem, 1, {0x70300001, NOTHING, NOTHING, NOTHING, 0x99990000, 0x62300000}, 5, 5, 3 << 2);
		PutGun(mem, 2, {NOTHING, NOTHING, NOTHING, NOTHING, NOTHING, 0x62300001}, 3, 8, 2 << 5 | 2 << 2);

		mem.Put<u32>(0x46d448, RECORD);
		mem.Put<s32>(RECORD + 8, 300);
		mem.Put<u16>(RECORD + 0xe, 12);
		mem.Put<s32>(RECORD + 0x10, 3456);
		mem.Put<s32>(RECORD + 0x40, 789);
		mem.Put<u32>(0x46d428, COUNTERS);
		Count(mem, 1, 150);
		Count(mem, 2, 100);
		Count(mem, 3, 6);
		Count(mem, 14, 2);
		Count(mem, 52, 14);
		Count(mem, 43, 7);
		Count(mem, 33, 5);
		Count(mem, 34, 25);

		mem.Put<u32>(0x46d490, FIGURED);
		mem.Put<u32>(FIGURED + 0x50, FIGURE);
		mem.Put<std::array<float, 3>>(FIGURE + 0x30, {0, 0, 1});
		mem.Put<std::array<float, 3>>(FIGURE + 0x40, {3000, 12, -1500});
		mem.Put<u32>(0x46ea40, STAGE);
		mem.Put<u32>(0x47cc70, AREA);
		mem.Put<u32>(AREA, 0x80);
		mem.Put<u8>(STEP_MASK, 0x5a);
		for (int i = 0; i < 256; i++)
			mem.Put<u8>(MIXING_TABLE + i, Mixed(i));
		SetStep(mem, 1);
		PutProgram(mem, Story().Build());
		return mem;
	}

	/// What is left for a gun, and a row of the bag as the item and how many.
	s32 Left(const Frame& f, u32 gun) { return f[Points + gun * DIRGE_GUN_SIZE + 3] >> 16; }
	std::vector<std::pair<s32, s32>> Bag(const Frame& f)
	{
		std::vector<std::pair<s32, s32>> rows;
		for (s32 i = 0; i < f[BagRows]; i++)
			rows.emplace_back(f[Points + DIRGE_ROWS_AT + i] & 0xffff, f[Points + DIRGE_ROWS_AT + i] >> 16);
		return rows;
	}
	using Rows = std::vector<std::pair<s32, s32>>;

	s32 Mark(s32 kind, s32 east, s32 north) { return static_cast<s32>(u32(kind) << 28 | (u32(east) & 0x3fff) << 14 | (u32(north) & 0x3fff)); }

	/// The texts in the rows of a picture that stands for some, without the first `skip` bytes of each.
	std::vector<std::string> TextsIn(const Picture& picture, size_t skip = 0)
	{
		std::vector<std::string> texts;
		for (int y = 0; y < picture.height; y++)
		{
			std::string bytes;
			for (int x = 0; x < picture.width; x += 2)
			{
				const u32* p = &picture.pixels[y * picture.width + x];
				const u32 value = p[0] << 16 | (p[1] & 0xffff);
				bytes.append(reinterpret_cast<const char*>(&value), 4);
			}
			texts.push_back(bytes.substr(skip).c_str());
		}
		return texts;
	}

	/// What the game's memory gives for one of the parts of its pictures, from 0.
	Collector Pictures(const GuestMemory& mem, int part)
	{
		Collector out;
		std::vector<Snapshot> shots = TexturesInMemory(GAME, DISC_PART << (1 + part));
		CaptureMain(shots, mem.Bytes());
		PublishTextures(shots, out.Sink());
		return out;
	}
	constexpr int ITEMS_PART = 5, TASKS_PART = 6, GOAL_PART = 7;
} // namespace

TEST(DirgeOfCerberus, ReadsWhatHeHas)
{
	const Frame f = Playing().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 536);
	EXPECT_EQ(f[Capacity], 780);
	EXPECT_EQ(f[Magic], 34);
	EXPECT_EQ(f[MagicCap], 100);
	EXPECT_EQ(f[Money], 300);
	EXPECT_EQ(f[Level], 12);
	EXPECT_EQ(f[Experience], 3456);
	EXPECT_EQ(f[ExperienceCap], 789);
	EXPECT_EQ(f[Chain], 4);
	EXPECT_EQ(f[Killchains], 14);
	EXPECT_EQ(f[Accuracy], 66);
	EXPECT_EQ(f[Criticals], 6);
	EXPECT_EQ(f[Chapter], 42) << "after the 40 rows of the tasks";
	EXPECT_EQ(f[Tasks], 1);
	EXPECT_EQ(f[Points + DIRGE_TASKS_AT], 7 << 24 | 5 << 12 | 25);
	EXPECT_EQ(f[Materia], 0);
	EXPECT_EQ(f[MateriaLevel], 0);
	EXPECT_EQ(f[Ailments], 0);
}

TEST(DirgeOfCerberus, KnowsTheMateriaAndAilments)
{
	GuestMemory mem = Playing();
	mem.Put<u8>(DISPLAY + 0x2c8, 6);
	mem.Put<u8>(DISPLAY + 0x2c9, 1);
	mem.Put<u32>(PERSON + 0x64, 0x12);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Materia], 6);
	EXPECT_EQ(f[MateriaLevel], 2);
	EXPECT_EQ(f[Ailments], 0x12);
	mem.Put<u8>(DISPLAY + 0x2c9, 200);
	mem.Put<s32>(DISPLAY + 0xbb8, 1000);
	f = mem.Read(GAME);
	EXPECT_EQ(f[MateriaLevel], 3);
	EXPECT_EQ(f[Chain], 99);
	mem.Put<u8>(DISPLAY + 0x2c8, 7);
	EXPECT_EQ(mem.Read(GAME)[Materia], 0) << "no such kind";
}

TEST(DirgeOfCerberus, ReadsTheThreeGuns)
{
	GuestMemory mem = Playing();
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Selected], 0);
	EXPECT_EQ(f[Points], BARREL << 10 | PISTOL);
	EXPECT_EQ(f[Points + 1], BULLETS << 20);
	EXPECT_EQ(f[Points + 2], 12 << 16 | 18);
	EXPECT_EQ(f[Points + 3] & 0xffff, 1 << 4 | 1);
	EXPECT_EQ(f[Points + DIRGE_GUN_SIZE], RIFLE) << "and a part that the list does not have";
	EXPECT_EQ(f[Points + DIRGE_GUN_SIZE + 3] & 0xffff, 3);
	EXPECT_EQ(f[Points + 2 * DIRGE_GUN_SIZE + 3] & 0xffff, 2 << 4 | 2);
	for (u32 i = 0; i < DIRGE_GUN_SIZE; i++)
		EXPECT_EQ(f[Points + 3 * DIRGE_GUN_SIZE + i], 0) << "no other gun";
	mem.Put<u32>(GUNS, 2);
	EXPECT_EQ(mem.Read(GAME)[Selected], 2);
}

TEST(DirgeOfCerberus, ReadsTheGunOfATurret)
{
	GuestMemory mem = Playing();
	PutGun(mem, 3, {NOTHING, NOTHING, NOTHING, NOTHING, NOTHING, NOTHING}, -1, -1, 0x20010000, 0x20903);
	PutGun(mem, 4, {NOTHING, NOTHING, NOTHING, NOTHING, NOTHING, 0x62300001}, 6, 20, 1 << 5 | 1 << 2, 0x10100);
	const Frame before = mem.Read(GAME);
	mem.Put<u32>(GUNS, 0xffff0003);
	Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Selected], 3);
	constexpr u32 at = Points + 3 * DIRGE_GUN_SIZE;
	EXPECT_EQ(f[at], 0);
	EXPECT_EQ(f[at + 2], -1);
	EXPECT_EQ(f[at + 3], s32(0xffff0005)) << "without an end, and with a form of its own";
	for (u32 i = Points; i < at; i++)
		EXPECT_EQ(f[i], before[i]) << "his own are as they were";

	mem.Put<u32>(GUNS, 4);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Selected], 3) << "the page has one place for both";
	EXPECT_EQ(f[at + 1], SHELLS << 20);
	EXPECT_EQ(f[at + 2], 6 << 16 | 20);
	EXPECT_EQ(f[at + 3], 2 << 16 | 4) << "only its own rounds count";
	EXPECT_EQ(Left(f, 2), 0) << "the same shells are in both guns";
}

TEST(DirgeOfCerberus, CountsTheRoundsThatAreInNoGun)
{
	GuestMemory mem = Playing();
	Frame f = mem.Read(GAME);
	EXPECT_EQ(Left(f, 0), 83) << "two guns have the same bullets";
	EXPECT_EQ(Left(f, 1), 83);
	EXPECT_EQ(Left(f, 2), 5);
	mem.Put<u32>(FIRST_GUN + 0x50, 0x10100);
	f = mem.Read(GAME);
	EXPECT_EQ(Left(f, 0), 88) << "only its own count";
	EXPECT_EQ(Left(f, 1), 83);
	mem.Put<u32>(FIRST_GUN + 0x50, 0x20100);
	EXPECT_EQ(Left(mem.Read(GAME), 0), -1) << "they never end";
	mem.Put<s16>(FIRST_GUN + ONE_GUN + 0x30, -1);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Points + DIRGE_GUN_SIZE + 2] >> 16, -1) << "nobody counts them";
	EXPECT_EQ(Left(f, 1), 88);
	PutPlace(mem, 3, 0x62300000, 4);
	EXPECT_EQ(Left(mem.Read(GAME), 1), 0) << "never less than none";
}

TEST(DirgeOfCerberus, HasWhatCanBeUsedFirstInTheBag)
{
	GuestMemory mem = Playing();
	Frame f = mem.Read(GAME);
	EXPECT_EQ(Bag(f), (Rows{{ETHER, 2}, {POTION, 3}, {PISTOL | DIRGE_FITTED, 1}, {BULLETS, 100}, {SHELLS, 8}}));
	EXPECT_EQ(f[Chosen], 1);
	EXPECT_EQ(f[Bagged], 5);
	EXPECT_EQ(f[BagCap], 50);
	mem.Put<s16>(BAG, -1);
	EXPECT_EQ(mem.Read(GAME)[Chosen], -1);
	for (u32 i = 0; i < 60; i++)
		PutPlace(mem, i, 0x69300000, 9999);
	mem.Put<s16>(BAG, 59);
	f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[BagRows], s32(DIRGE_ROWS)) << "no more than there is room for";
	EXPECT_EQ(f[Bagged], 60);
	EXPECT_EQ(f[Chosen], -1);
}

TEST(DirgeOfCerberus, WorksOutHowWellHeAims)
{
	GuestMemory mem = Playing();
	constexpr struct
	{
		s32 shots, hits, accuracy;
	} cases[] = {{0, 0, 0}, {0, 5, 0}, {5, 0, 0}, {-3, 2, 0}, {1000, 1, 1}, {1000, 999, 99}, {7, 7, 100}, {7, 9, 100}, {0x7fffffff, 0x7ffffffe, 99}};
	for (const auto& [shots, hits, accuracy] : cases)
	{
		Count(mem, 1, shots);
		Count(mem, 2, hits);
		EXPECT_EQ(mem.Read(GAME)[Accuracy], accuracy) << hits << " of " << shots;
	}
}

TEST(DirgeOfCerberus, CountsWhatTheChapterAsksFor)
{
	GuestMemory mem = Playing();
	Count(mem, 42, 1);
	Count(mem, 44, 40);
	Count(mem, 45, 39);
	Count(mem, 37, 5000);
	Count(mem, 38, -1);
	Count(mem, 14, 15);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Tasks], 3) << "the third has no name";
	EXPECT_EQ(f[Points + DIRGE_TASKS_AT], 1 << 24);
	EXPECT_EQ(f[Points + DIRGE_TASKS_AT + 1], 7 << 24 | 5 << 12 | 25);
	EXPECT_EQ(f[Points + DIRGE_TASKS_AT + 2], 39 << 24 | 0xfff << 12);
	EXPECT_EQ(f[Chapter], 0);
}

TEST(DirgeOfCerberus, HasNoGunWhereTheMenuHasOnlyTheMap)
{
	GuestMemory mem = Playing();
	mem.Put<u64>(STAGE + 0x1558, u64(1) << 47);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 536);
	EXPECT_EQ(f[Selected], -1);
	EXPECT_EQ(f[BagRows], 0);
	EXPECT_EQ(f[Level], 0);
	EXPECT_EQ(f[Points], 0);
	EXPECT_GT(f[Scene], 0);
	mem.Put<u64>(STAGE + 0x1558, u64(3) << 47);
	EXPECT_EQ(mem.Read(GAME)[Selected], 0) << "another kind";
}

TEST(DirgeOfCerberus, IsThereAsLongAsTheGamesGauges)
{
	GuestMemory mem = Playing();
	mem.Put<s16>(PERSON + 0x20, 0);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1) << "he falls";
	for (const u32 way : {1, 2, 3})
	{
		mem.Put<u32>(GAUGES + 0x48, 0x500 | way);
		EXPECT_EQ(mem.Read(GAME)[Valid], 1) << "they are on the screen " << way;
	}
	ExpectRejected<u32>(Playing(), GAME, GAUGES + 0x48, 0x500, "they were never shown");
	ExpectRejected<u32>(Playing(), GAME, GAUGES + 0x48, 0x504, "they are outside of the screen");
	ExpectRejected<u32>(Playing(), GAME, DISPLAY + 0x4c, 0, "there are none");
	mem.Put<u32>(GAUGES + 0x48, 0x503);
	ExpectRejected<u32>(mem, GAME, 0x46d490, 0, "they slide out while the game loads after a restart");
	ExpectRejected<u32>(Playing(), GAME, FIGURED + 0x50, 0, "he is not drawn yet");
	ExpectInvalid(GuestMemory(), GAME, "nothing is loaded");
}

TEST(DirgeOfCerberus, RefusesWhatDoesNotHoldTogether)
{
	const GuestMemory good = Playing();
	ExpectRejected<u32>(good, GAME, DISPLAY + 0x34, 0x4a43e0, "another object");
	ExpectRejected<u32>(good, GAME, PERSONS, 1, "another one, who is not there");
	ExpectRejected<u32>(good, GAME, PERSONS, 0xffffffff, "no such number");
	GuestMemory nobody = good;
	nobody.Put<s16>(PERSON + 0x20, 0);
	ExpectRejected<s16>(nobody, GAME, PERSON + 4, 0, "no health at all");
	ExpectRejected<s16>(good, GAME, PERSON + 4, 10000, "too much");
	ExpectRejected<s16>(good, GAME, PERSON + 0x20, 781, "more than he can have");
	ExpectRejected<s16>(good, GAME, PERSON + 0x20, -1, "less than none");
	ExpectRejected<s16>(good, GAME, PERSON + 8, -1, "less than no magic");
	ExpectRejected<s16>(good, GAME, PERSON + 0x24, 101, "more magic than he can have");
	ExpectRejected<u32>(good, GAME, GUNS, 5, "a sixth gun");
	ExpectRejected<u32>(good, GAME, GUNS, 0xffff000f, "none");
	ExpectRejected<s16>(good, GAME, FIRST_GUN + 0x30, -2, "less than no gun");
	ExpectRejected<s16>(good, GAME, FIRST_GUN + 0x30, 10000, "too many rounds");
	ExpectRejected<s32>(good, GAME, PLACES + 3 * 12 + 4, 10000, "too many of a thing");
	ExpectRejected<s32>(good, GAME, PLACES + 3 * 12 + 4, -1, "less than none");
	for (const u32 address : {0x470570u, 0x46d400u, PERSONS + 20, PERSON + 0x80, PERSON + 0x84, BAG + 0x34, GUNS + 0x10, 0x46d448u, 0x46d428u,
			 0x46d490u, FIGURED + 0x50})
	{
		for (const u32 value : {0u, 0x02000000u, 0xffffffffu})
			ExpectRejected(good, GAME, address, value, "a pointer to nothing");
		// These lead into the memory, to the end of it or to something else. Whatever it reads there, it stays inside.
		for (const u32 value : {0x01fffff0u, 0x01fffffcu, 0x00100000u, NAMES, PROGRAM})
		{
			GuestMemory bad = good;
			bad.Put(address, value);
			bad.Read(GAME);
		}
	}
}

// ---- The map ----

TEST(DirgeOfCerberus, ReadsTheMapOutOfTheAreasProgram)
{
	const Frame f = Playing().Read(GAME);
	EXPECT_EQ(f[Scene], 0x80 * DIRGE_MAPS + 2 + 1);
	EXPECT_EQ(f[StoryStep], 2);
	EXPECT_EQ(f[East], 4096);
	EXPECT_EQ(f[North], -2048);
	ASSERT_EQ(f[Nearby], 2);
	EXPECT_EQ(f[Points + DIRGE_MARKS_AT], Mark(1, 2048, 2048));
	EXPECT_EQ(f[Points + DIRGE_MARKS_AT + 1], Mark(3, 0, -2048));
}

TEST(DirgeOfCerberus, ReadsTheMapOnceTheGameHasOpenedIt)
{
	GuestMemory mem = Playing();
	const Frame before = mem.Read(GAME);
	PutProgram(mem, Story().Build(PROGRAM));
	EXPECT_EQ(mem.Read(GAME), before);
}

TEST(DirgeOfCerberus, HasTheMapOfTheStepInTheStory)
{
	GuestMemory mem = Playing();
	SetStep(mem, 0);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Scene], 0) << "no map yet";
	EXPECT_EQ(f[Nearby], 0);
	for (const u8 step : {2, 40, 255})
	{
		SetStep(mem, step);
		f = mem.Read(GAME);
		EXPECT_EQ(f[Scene], 0x80 * DIRGE_MAPS + 1) << int(step);
		EXPECT_EQ(f[Nearby], 0);
		EXPECT_EQ(f[East], 8000) << "far outside of it";
		EXPECT_EQ(f[North], -6000);
	}
}

TEST(DirgeOfCerberus, FindsAStepInAListOfThem)
{
	Program p;
	p.Bytes({0x10, 63});
	p.Call("getZoneFlag");
	const size_t at = p.code.size(), from = (at + 4) / 4 * 4;
	p.Bytes({0xab});
	p.code.resize(from + 24);
	const auto here = [&] { return static_cast<int>(p.code.size() - at); };
	p.Set(from + 4, 2);
	p.Set(from + 8, 3);
	p.Set(from + 16, 50);
	p.Set(from + 12, here());
	p.Map(3, 0, 0, 4000);
	p.Bytes({0xb1});
	p.Set(from + 20, here());
	p.Map(4, 0, 0, 4000);
	p.Bytes({0xb1});
	p.Set(from, here());
	p.Bytes({0xb1});
	GuestMemory mem = Playing();
	PutProgram(mem, p.Build());
	for (const auto& [step, map] : {std::pair(3, 3), {50, 4}, {4, -1}})
	{
		SetStep(mem, static_cast<u8>(step));
		EXPECT_EQ(mem.Read(GAME)[Scene], map < 0 ? 0 : 0x80 * DIRGE_MAPS + map + 1) << step;
	}
}

TEST(DirgeOfCerberus, TurnsHisArrowTheWayHeLooks)
{
	GuestMemory mem = Playing();
	constexpr struct
	{
		float back_x, back_z;
		s32 facing;
	} cases[] = {{0, 1, 180}, {0, -1, 0}, {-1, 0, 90}, {1, 0, 270}, {-0.70710678f, -0.70710678f, 45}, {0.001f, -1, 0}};
	for (const auto& [x, z, facing] : cases)
	{
		mem.Put<std::array<float, 3>>(FIGURE + 0x30, {x, 0, z});
		EXPECT_EQ(mem.Read(GAME)[Facing], facing) << x << ", " << z;
	}
}

TEST(DirgeOfCerberus, HasNoMapWhereTheGameHasNone)
{
	const GuestMemory good = Playing();
	const auto expect_none = [&](u32 address, u32 value, const char* what) {
		GuestMemory mem = good;
		mem.Put(address, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1) << what;
		EXPECT_EQ(f[Scene], 0) << what << std::hex << " " << address << " " << value;
		EXPECT_EQ(f[Nearby], 0) << what;
	};
	expect_none(FIGURED + 0x10, 1 << 20, "its entry in the menu is grey");
	expect_none(FIGURED + 0x18, 1 << 20, "the same");
	expect_none(AREA, 0x100, "no such area");
	expect_none(FIGURE + 0x40, std::bit_cast<u32>(NOT_A_NUMBER), "nowhere");
	expect_none(FIGURE + 0x48, std::bit_cast<u32>(1e9f), "far away");
	expect_none(FIGURE + 0x30, std::bit_cast<u32>(NOT_A_NUMBER), "no direction");
	expect_none(AREA + 0xa0, 0, "no room for a program");
	expect_none(AREA + 0xa0, 0x20, "too little");
	expect_none(AREA + 0xa0, 0x4008, "more than a program");
	for (const u32 address : {0x47cc70u, AREA + 0x9c})
	{
		for (const u32 value : {0u, 0x02000000u, 0xffffffffu, 0x01fffff0u})
			expect_none(address, value, "a pointer to nothing");
	}
	Program p;
	p.Map(1, 0, 0, 0.5f);
	p.Bytes({0xb1});
	GuestMemory mem = good;
	PutProgram(mem, p.Build());
	EXPECT_EQ(mem.Read(GAME)[Scene], 0) << "a map without a size";
}

TEST(DirgeOfCerberus, KeepsNoMoreMarksThanThereIsRoomFor)
{
	Program p;
	p.Map(1, 0, 0, 1000);
	for (int i = 0; i < 12; i++)
		p.Mark(2, static_cast<float>(i), 1e8f);
	p.Bytes({0xb1});
	GuestMemory mem = Playing();
	PutProgram(mem, p.Build());
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Scene], 0x80 * DIRGE_MAPS + 2);
	EXPECT_EQ(f[Nearby], s32(DIRGE_MARKS));
	EXPECT_EQ(f[Points + DIRGE_MARKS_AT], 0) << "a place that cannot be";
	EXPECT_EQ(f[Points + DIRGE_TASKS_AT] >> 24, 7) << "what comes after them is as it was";
}

TEST(DirgeOfCerberus, LeavesOutMarksOfNoKnownKind)
{
	Program p;
	p.Map(1, 0, 0, 1000);
	for (const int kind : {8, 0xff, 3})
		p.Mark(kind, 0, 0);
	p.Bytes({0xb1});
	GuestMemory mem = Playing();
	PutProgram(mem, p.Build());
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Nearby], 1);
	EXPECT_EQ(f[Points + DIRGE_MARKS_AT], Mark(3, 0, 0));
}

TEST(DirgeOfCerberus, StaysInItsStackAndTime)
{
	GuestMemory mem = Playing();
	const auto map_of = [&](const std::function<void(Program&)>& write) {
		Program p;
		write(p);
		p.Bytes({0xb1});
		PutProgram(mem, p.Build());
		return mem.Read(GAME)[Scene];
	};
	EXPECT_EQ(map_of([](Program& p) { p.Bytes({0xa7, 0, 0}); }), 0) << "it never ends";
	EXPECT_EQ(map_of([](Program& p) { p.Bytes({0x57, 0x57}), p.Call("setMap2"); }), 0) << "nothing to take off";
	EXPECT_EQ(map_of([](Program& p) {
		for (int i = 0; i < 40; i++)
			p.Bytes({0x04});
		p.Bytes({0x57});
		p.Call("another");
		p.Map(1, 0, 0, 1000);
	}), 0x80 * DIRGE_MAPS + 2) << "more than there is room for, and a function it does not know";
	for (const float number : {1e20f, -1e20f, NOT_A_NUMBER, INFINITY})
	{
		EXPECT_LE(map_of([&](Program& p) {
			p.Load(number);
			p.Load(0);
			p.Load(0);
			p.Load(1000);
			p.Call("setMap2");
			p.Load(number);
			p.Load(0);
			p.Load(0);
			p.Call("addMapMarker");
			p.Load(number);
			p.Call("setMapString");
		}), 0x80 * DIRGE_MAPS + 1) << number;
	}
}

TEST(DirgeOfCerberus, IsThereWithADamagedProgram)
{
	GuestMemory mem = Playing();

	// Whatever is damaged in it, the rest of the panel is there.
	std::mt19937 random(1);
	for (const u32 address : {0u, PROGRAM})
	{
		const std::vector<u8> good = Story().Build(address);
		for (int i = 0; i < 3000; i++)
		{
			std::vector<u8> bad = good;
			for (int n = 0; n <= i % 3; n++)
				bad[8 + random() % (bad.size() - 8)] = static_cast<u8>(random());
			PutProgram(mem, bad);
			ASSERT_EQ(mem.Read(GAME)[Valid], 1);
		}
	}
}

// ---- The pictures ----

TEST(DirgeOfCerberus, TakesTheNamesOfTheItems)
{
	const Collector out = Pictures(Playing(), ITEMS_PART);
	ASSERT_EQ(out.pictures.size(), 1u);
	EXPECT_EQ(out.pictures[0].name, "items");
	EXPECT_EQ(TextsIn(out.pictures[0], 4), (std::vector<std::string>{"Bullets", "Shells", "Potion \1", "Ether \6", "Pistol", "Rifle", "Barrel \3"}));
	EXPECT_EQ(out.pictures[0].pixels[1] & 0xffff, 0x6230u);
	EXPECT_EQ(out.pictures[0].pixels[4 * out.pictures[0].width + 1] & 0xffff, 0x7030u);

	GuestMemory mem = Playing();
	PutText(mem, NAMES + 0x120, std::string_view("Shells\x99\0More", 12));
	EXPECT_EQ(TextsIn(Pictures(mem, ITEMS_PART).pictures.at(0), 4).at(1), "Shells") << "half a letter at the end";
	mem.Put<u16>(NAMES + 4, 0xffff);
	mem.Put<u16>(NAMES, 0xffff);
	EXPECT_EQ(Pictures(mem, ITEMS_PART).pictures.at(0).height, 1023) << "no more than there can be";
	mem.Put<u32>(0x1fe0024, 0);
	EXPECT_TRUE(Pictures(mem, ITEMS_PART).pictures.empty());
}

TEST(DirgeOfCerberus, TakesTheNamesOfTheTasksAndChapters)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(0x1fe0020, 0x800);
	mem.Put<u32>(0x1fe0028 + 4, TEXTS);
	mem.Put<u16>(TEXTS, 0x60);
	for (u32 i = 0; i < 0x60; i++)
	{
		mem.Put<u16>(TEXTS + 2 + i * 2, static_cast<u16>(0x200 + i * 0x30));
		PutText(mem, TEXTS + 0x200 + i * 0x30, "Text " + std::to_string(i) + (i == 5 ? " that is longer than there is room for" : ""));
	}
	for (u32 i = 1; i < 40; i++)
		mem.Put<u32>(0x479558 + i * 4, 0x400 + i);
	for (u32 i = 0; i < 15; i++)
		mem.Put<u32>(0x479470 + i * 4, 0x440 + i);
	const Collector out = Pictures(mem, TASKS_PART);
	ASSERT_EQ(out.pictures.size(), 1u);
	const std::vector<std::string> texts = TextsIn(out.pictures[0]);
	ASSERT_EQ(texts.size(), 55u);
	EXPECT_EQ(texts[0], "");
	EXPECT_EQ(texts[1], "Text 1");
	EXPECT_EQ(texts[5], "Text 5 that is longer than ther");
	EXPECT_EQ(texts[39], "Text 39");
	EXPECT_EQ(texts[42], "Text 66") << "the second chapter";
	mem.Put<u32>(0x479558 + 4, 0x460);
	EXPECT_TRUE(Pictures(mem, TASKS_PART).pictures.empty()) << "a text that the group does not have";
	mem.Put<u32>(0x479558 + 4, 0x7fffffff);
	EXPECT_TRUE(Pictures(mem, TASKS_PART).pictures.empty());
}

namespace
{
	std::vector<u8> Pack(std::span<const u8> bytes)
	{
		uLongf size = compressBound(static_cast<uLong>(bytes.size()));
		std::vector<u8> packed(size);
		EXPECT_EQ(compress(packed.data(), &size, bytes.data(), static_cast<uLong>(bytes.size())), Z_OK);
		packed.resize(size);
		return packed;
	}

	/// The texts of an area: names and what they stand for.
	std::vector<u8> AreaTexts(bool packed)
	{
		constexpr u32 HEAD = 0x20, ENTRY = 12;
		constexpr u64 KEY = ((u64(0xaf13) << 17 | 0x8fc6) << 17 | 0xa98a) << 13 | 0x1688, MINE = 0x0123456789abcdef;
		constexpr std::pair<const char*, const char*> texts[] = {{"OTHER", "Something else"}, {"GOAL_A", "Find him \x87\x40!"}, {"AREA_A", "The Town"}};
		std::vector<u8> body(std::size(texts) * ENTRY), head(HEAD);
		const auto add = [&](const char* text) {
			const u32 at = HEAD + static_cast<u32>(body.size());
			body.insert(body.end(), text, text + std::strlen(text) + 1);
			return at;
		};
		for (size_t i = 0; i < std::size(texts); i++)
		{
			const u32 places[] = {add(texts[i].first), add(texts[i].second)};
			std::memcpy(&body[i * ENTRY + 4], places, 8);
		}
		const u32 size = static_cast<u32>(body.size());
		std::memcpy(&head[0], &MINE, 8);
		head[8] = std::size(texts);
		head[11] = packed;
		std::memcpy(&head[0x10], &size, 4);
		std::vector<u8> file = Scramble(head, KEY);
		const std::vector<u8> rest = Scramble(packed ? Pack(body) : body, MINE);
		file.insert(file.end(), rest.begin(), rest.end());
		return file;
	}

	GuestMemory WithTexts(const std::vector<u8>& file)
	{
		GuestMemory mem = Playing();
		mem.Put<u32>(AREA + 0xa4, AREA_TEXTS);
		mem.Put<u32>(AREA_TEXTS + 8, TEXT_FILE);
		mem.Put<u32>(AREA_TEXTS + 12, static_cast<u32>(file.size()));
		PutBytes(mem, TEXT_FILE, file);
		return mem;
	}
} // namespace

TEST(DirgeOfCerberus, TakesTheNameOfThePlaceAndWhatThereIsToDo)
{
	for (const bool packed : {false, true})
	{
		GuestMemory mem = WithTexts(AreaTexts(packed));
		const Collector out = Pictures(mem, GOAL_PART);
		ASSERT_EQ(out.pictures.size(), 1u);
		EXPECT_EQ(TextsIn(out.pictures[0]), (std::vector<std::string>{"The Town", "Find him \4!"})) << packed;
		SetStep(mem, 2);
		EXPECT_EQ(TextsIn(Pictures(mem, GOAL_PART).pictures.at(0)), (std::vector<std::string>{"", ""})) << "a step without them";
		SetStep(mem, 0);
		EXPECT_TRUE(Pictures(mem, GOAL_PART).pictures.empty()) << "a step without a map";
	}
}

TEST(DirgeOfCerberus, StaysInsideOfTextsThatAreDamaged)
{
	std::mt19937 random(2);
	for (const bool packed : {false, true})
	{
		const std::vector<u8> good = AreaTexts(packed);
		GuestMemory mem = WithTexts(good);
		for (int i = 0; i < 400; i++)
		{
			std::vector<u8> bad = good;
			bad[random() % (i % 2 ? 0x20 : bad.size())] ^= static_cast<u8>(1 + random() % 255);
			PutBytes(mem, TEXT_FILE, bad);
			Pictures(mem, GOAL_PART);
		}
		PutBytes(mem, TEXT_FILE, good);
		for (const u32 size : {0u, 0x20u, 0x4008u, 0xffffffffu})
		{
			mem.Put<u32>(AREA_TEXTS + 12, size);
			EXPECT_TRUE(Pictures(mem, GOAL_PART).pictures.empty()) << size;
		}
	}
}

namespace
{
	constexpr u32 SECTOR = 2048, LIST_SECTOR = 300, MAP_SIZE = 0x40570;

	void AddEntry(std::vector<u8>& directory, size_t at, std::string_view name, u32 sector, u32 size)
	{
		directory[at] = static_cast<u8>((33 + name.size() + 1) & ~size_t(1));
		std::memcpy(&directory[at + 2], &sector, 4);
		std::memcpy(&directory[at + 10], &size, 4);
		directory[at + 32] = static_cast<u8>(name.size());
		std::copy(name.begin(), name.end(), directory.begin() + at + 33);
	}

	/// A disc with a list of three files, of which the last is the map 2 of area 0x80. `line` is what the list says about it.
	Disc WithMap(const std::string& line_start = "7:40570:", u32 list_change = 0, u32 change = 0)
	{
		static const std::vector<u8> map = [] {
			auto mem = std::make_unique<GSLocalMemory>();
			std::vector<u8> bytes(MAP_SIZE);
			std::copy_n("map", 4, bytes.begin());
			const std::vector<u8> pixels = UploadPixels(*mem, 512, 512, 8), palette = LinearPalette(8);
			std::copy(pixels.begin(), pixels.end(), bytes.begin() + 0xf0);
			std::copy(palette.begin(), palette.end(), bytes.begin() + 0x40170);
			return Pack(bytes);
		}();
		char size[16];
		std::snprintf(size, sizeof(size), "%zx", map.size());
		std::vector<u8> lines;
		const std::string first = "0:100:80:data/a.bin", last = line_start + size + ":data/map.bin";
		lines.insert(lines.end(), first.begin(), first.end());
		lines.push_back(0);
		const u16 line = static_cast<u16>(lines.size());
		lines.insert(lines.end(), last.begin(), last.end());
		lines.push_back(0);
		const std::vector<u8> packed = Pack(lines);

		constexpr u32 COUNT = 3, BLOCKS = 12 + COUNT * 8, PACKED = BLOCKS + 2 * 12;
		std::vector<u8> list(PACKED + packed.size());
		const auto put = [&](size_t at, std::initializer_list<u32> values) {
			for (const u32 value : values)
			{
				std::memcpy(&list[at], &value, 4);
				at += 4;
			}
		};
		put(0, {BLOCKS, PACKED, COUNT, 0x0680fd00, 0, 0x0681fd02, 0, 0x0680fd02, 1 | u32(line) << 16});
		put(BLOCKS, {1, 0, 0, static_cast<u32>(lines.size()), static_cast<u32>(packed.size()), 0});
		std::copy(packed.begin(), packed.end(), list.begin() + PACKED);
		if (change)
			std::memcpy(&list[list_change], &change, 4);

		Disc disc;
		std::vector<u8>& volume = disc.Add(16, SECTOR);
		std::copy_n("CD001", 5, volume.begin() + 1);
		AddEntry(volume, 156, std::string_view("\0", 1), 20, SECTOR);
		AddEntry(disc.Add(20, SECTOR), 0, "FILELIST.BIN;1", LIST_SECTOR, static_cast<u32>(list.size()));
		disc.Add(LIST_SECTOR, SECTOR);
		std::copy(list.begin(), list.end(), disc.At(LIST_SECTOR).begin());
		disc.Add(LIST_SECTOR + 1 + 7, map.size()) = map;
		return disc;
	}
	constexpr s32 MAP_SCENE = 0x80 * DIRGE_MAPS + 2 + 1;
} // namespace

TEST(DirgeOfCerberus, FindsTheMapOnTheDisc)
{
	Disc disc = WithMap();
	Collector out;
	EXPECT_TRUE(PublishDisc(GAME, disc.Reader(), out.Sink(), MAP_SCENE));
	ASSERT_EQ(out.pictures.size(), 1u);
	EXPECT_EQ(out.pictures[0].name, "map");
	ExpectMadeUpPicture(out.pictures[0], 512, 512, 8);

	Collector none;
	EXPECT_TRUE(PublishDisc(GAME, disc.Reader(), none.Sink(), 0)) << "where there is no map there is nothing to read";
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), none.Sink(), MAP_SCENE + 1)) << "not in the list";
	EXPECT_TRUE(none.pictures.empty());
}

TEST(DirgeOfCerberus, StaysInsideOfADamagedList)
{
	Collector out;
	const auto expect_none = [&](Disc disc, const std::string& what) {
		const SectorReader read = [reader = disc.Reader(), &what](u32 sector, std::span<u8> dest) {
			EXPECT_LE(dest.size(), 1u << 20) << what;
			return reader(sector, dest);
		};
		EXPECT_FALSE(PublishDisc(GAME, read, out.Sink(), MAP_SCENE)) << what;
	};
	for (const char* line : {"8:40570:", "7:40571:", "7:", "", "ffffffff:40570:", "7:40570:fff"})
		expect_none(WithMap(line), line);
	constexpr u32 BLOCK = 12 + 3 * 8 + 12;
	for (const u32 at : {0u, 4u, 8u, 12u + 2 * 8 + 4, BLOCK, BLOCK + 4, BLOCK + 8})
	{
		for (const u32 value : {0xffffffffu, 0x7fffffffu, 0x00ffff00u})
			expect_none(WithMap("7:40570:", at, value), std::to_string(at) + " " + std::to_string(value));
	}
	expect_none(WithMap("7:40570:", 12 + 2 * 8 + 4, 1 | 0xfff0u << 16), "a line after the last");
	Disc large = WithMap();
	const u32 size = 128 << 20;
	std::memcpy(&large.At(20)[10], &size, 4);
	expect_none(large, "a list as large as a film");
	expect_none(Disc(), "no disc");
	EXPECT_TRUE(out.pictures.empty());
}

// ---- The game's own gauges ----

TEST(DirgeOfCerberus, ItsGaugesLeaveTheScreen)
{
	constexpr u32 gauges = Bit(Item::Health) | Bit(Item::Magic), weapon = Bit(Item::Weapon) | Bit(Item::Ammunition);
	ExpectTheReaderDoesNotNotice(GAME, Playing().Bytes());
	GuestMemory mem = Playing();
	const std::vector<u8> before = mem.Bytes();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), gauges, false));
	GuestMemory expected = Playing();
	expected.Put<u32>(GAUGES, 0x01010003);
	EXPECT_EQ(mem.Bytes(), expected.Bytes());
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), gauges | weapon, false));
	expected.Put<u32>(WEAPONS, 0x15010005);
	EXPECT_EQ(mem.Bytes(), expected.Bytes());
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), before);

	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), Bit(Item::Health), false)) << "the magic is in the same group";
	EXPECT_TRUE(AfterLoading().Update(GAME, expected.Bytes(), 0, false)) << "saved without them";
	EXPECT_EQ(expected.Bytes(), before);
}

TEST(DirgeOfCerberus, ItsGaugesComeBackWithoutTheDisplay)
{
	ExpectItemsComeBackWithout(GAME, Playing().Bytes(), 0x470570, 0);
	ExpectItemsComeBackWithout(GAME, Playing().Bytes(), DISPLAY + 0x34, 0);
	ExpectNothingIsWrittenTo(GAME, Playing().Bytes(), 0x470570, {GAUGES + 0x38, WEAPONS + 0x38});
}

TEST(DirgeOfCerberus, ItsGaugesAreLeftAloneWhenTheyLookDifferent)
{
	constexpr std::pair<u32, u32> changes[] = {{0x470570, 0}, {0x470570, 0x01fffff0}, {DISPLAY + 0x34, 0x4a43e0}, {DISPLAY + 0x4c, 0}, {DISPLAY + 0x4c, WEAPONS},
		{DISPLAY + 0x50, 0xffffffff}, {DISPLAY + 0x50, 0x01fffff0}, {GAUGES, 0x02000003}, {WEAPONS, 0}};
	for (const auto& [address, value] : changes)
	{
		GuestMemory mem = Playing();
		mem.Put(address, value);
		const std::vector<u8> before = mem.Bytes();
		EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ~Bit(Item::Other), false)) << std::hex << address << " " << value;
		EXPECT_FALSE(AfterLoading().Update(GAME, mem.Bytes(), 0, false)) << std::hex << address << " " << value;
		EXPECT_EQ(mem.Bytes(), before) << std::hex << address << " " << value;
	}
}

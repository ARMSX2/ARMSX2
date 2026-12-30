// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The panel of Black.

#include "panels/Black/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <algorithm>
#include <map>
#include <random>
#include <string>
#include <utility>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::Black;
	constexpr u32 PERSON = 0x5a8ab0;
	constexpr u32 DISPLAY_MODE = 0x5a870c, OPENING_STEP = 0x6d5060, DIFFICULTY = 0x4bc14c, LEVEL = 0x4bc20c;
	constexpr u32 HEALTH = 0x5a8da8, FIRST_AID = 0x5a9351, ROUNDS = 0x5a8d30, IN_HAND = 0x5a8d54, NEVER_RUNS_OUT = 0x5ae720;
	constexpr u32 KINDS = 0x01842080, TABLE = KINDS + 0x10, SUPPRESSORS = 0x7081e0, SLOTS = 0x6ed780;
	constexpr u32 FIRST_GUN = 0x6de690, SECOND_GUN = FIRST_GUN + 0x110;
	constexpr u32 LIST = 0x013f6800, ACHIEVED = 0x01400000, TEXTS = 0x01845e80, TEXT_LIST = 0x01850000, TEXT_DATA = 0x01860000;
	constexpr u32 GROUPS = 0x42ca70, GROUP_COUNT = 14;

	constexpr u32 AK = 5, SHOTGUN = 1;
	enum : u32
	{
		PRIMARY = 0,
		DESTRUCTION = 2,
		BLACKMAIL = 4,
		INTEL = 8,
		RECON = 16,
		ARMAMENT = 32,
	};

	/// The game's numbers for its texts, some of them negative as it sorts them.
	const std::map<s32, std::string> WORDS = {
		{static_cast<s32>(0xb84d4a47), "border crossing"},
		{static_cast<s32>(0x87471dcb), "normal"},
		{static_cast<s32>(0xe01d3737), "black ops"},
		{static_cast<s32>(0x61b5ea23), "fully automatic"},
		{static_cast<s32>(0x318cea77), "burst fire"},
		{static_cast<s32>(0x1f3d624f), "high velocity"},
		{static_cast<s32>(0x39615d5a), "shrapnel"},
		{static_cast<s32>(0x077adbaa), "no objective"},
		{0x100, "ak 47"},
		{0x101, "spas 12"},
		{0x200, "find the border"},
		{0x201, "clear all outbuildings"},
	};

	void PutTexts(GuestMemory& mem, const std::map<s32, std::string>& texts)
	{
		mem.Put<u32>(TEXTS + 8, static_cast<u32>(texts.size()));
		mem.Put(TEXTS + 0xc, TEXT_LIST);
		u32 entry = TEXT_LIST, at = TEXT_DATA;
		for (const auto& [number, text] : texts)
		{
			mem.Put(entry, at);
			mem.Put(at, number);
			std::copy_n(text.c_str(), text.size() + 1, mem.Bytes().begin() + at + 4);
			at += 4 + (static_cast<u32>(text.size()) / 4 + 1) * 4;
			entry += 4;
		}
	}

	void PutKind(GuestMemory& mem, u32 kind, u32 magazine, u32 rounds, bool switches, u32 name)
	{
		const u32 entry = TABLE + 0x20 * kind, build = 0x01843000 + 0x400 * kind, look = build + 0x200;
		mem.Put(entry + 8, build);
		mem.Put(entry + 0x18, look);
		mem.Put(build + 0x60, magazine);
		mem.Put(build + 0x64, rounds);
		mem.Put<u8>(build + 0xc4, switches);
		mem.Put(look + 0xc, name);
	}

	constexpr u32 StateOf(u32 gun) { return 0x6e18b0 + (gun - FIRST_GUN) / 0x110 * 0x24; }

	void PutGun(GuestMemory& mem, u32 slot, u32 gun, u8 kind, u16 loaded)
	{
		const u32 entry = TABLE + 0x20 * kind, build = 0x01843000 + 0x400 * kind, state = StateOf(gun);
		mem.Put(SLOTS + 4 * slot, gun);
		mem.Put(gun, kind);
		mem.Put(gun + 0xe8, entry);
		mem.Put(gun + 0xec, build);
		mem.Put(gun + 0xf0, PERSON);
		mem.Put(gun + 0xf4, state);
		mem.Put(state + 4, gun);
		mem.Put(state + 8, build);
		mem.Put(state + 0x18, loaded);
	}

	void PutObjective(GuestMemory& mem, u32 index, u32 flags, s8 parts, u32 step, s32 part, u32 name = 0)
	{
		const u32 entry = LIST + 12 * index, about = 0x013f0000 + 0x20 * index;
		mem.Put(entry, about);
		mem.Put(entry + 4, part);
		mem.Put(entry + 8, step);
		mem.Put(about + 0x10, name);
		mem.Put(about + 0x14, parts);
		mem.Put<u8>(about + 0x15, flags);
	}

	/// In the second mission at normal difficulty, with a rifle in hand and a shotgun, on the way to the border.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put<u32>(0x40f0e0, 0x49c000);
		mem.Put<u32>(0x4bd070, 0x4bcf78);
		mem.Put<u32>(DIFFICULTY, 1);
		mem.Put<u8>(LEVEL, 1);
		mem.Put<u32>(0x40f518, 0x5a8680);
		mem.Put<u32>(DISPLAY_MODE, 1);
		mem.Put<u32>(0x5a86bc, 0x6d4f00);

		mem.Put<u32>(0x40f4d0, 0x5a8a80);
		mem.Put<u32>(PERSON + 0x10, 0x3dc5f8);
		mem.Put(HEALTH, 600.0f);
		mem.Put<s8>(FIRST_AID, 2);
		mem.Put<u16>(ROUNDS + 2, 114);
		mem.Put<u16>(ROUNDS + 6, 440);
		mem.Put<u16>(ROUNDS + 14, 7);
		mem.Put(0x5a8d44, SUPPRESSORS);
		mem.Put(0x5a8d50, SLOTS);

		mem.Put<u32>(0x40f4e0, 0x5ae880);
		mem.Put(0x5ae880, KINDS);
		mem.Put<u8>(KINDS + 1, 17);
		mem.Put(KINDS + 4, TABLE);
		PutKind(mem, SHOTGUN, 6, 1, false, 0x101);
		PutKind(mem, AK, 60, 3, true, 0x100);
		PutGun(mem, 0, FIRST_GUN, SHOTGUN, 4);
		PutGun(mem, 1, SECOND_GUN, AK, 57);
		mem.Put(IN_HAND, SECOND_GUN);

		mem.Put<u32>(0x40f4c4, 0x5a0000);
		mem.Put(0x5a0d10, TEXTS);
		PutTexts(mem, WORDS);

		mem.Put(0x5a9370, LIST);
		mem.Put<u32>(0x5a9374, 8);
		PutObjective(mem, 0, PRIMARY, 1, 0, 1, 0x300);
		PutObjective(mem, 1, PRIMARY | 1, 1, 3, 1, 0x300); // the lowest bit does not make it a secondary one
		PutObjective(mem, 2, PRIMARY, 1, 1, 1, 0x200);
		PutObjective(mem, 3, RECON, 1, 1, 1, 0x300);
		PutObjective(mem, 4, ARMAMENT, 1, 3, 1, 0x300);
		PutObjective(mem, 5, BLACKMAIL, 5, 2, 3, 0x300);
		PutObjective(mem, 6, INTEL, 4, 1, 1, 0x300);
		PutObjective(mem, 7, DESTRUCTION, 16, 2, 4, 0x300);
		mem.Put<u32>(0x40f4dc, 0x5ae900);
		mem.Put(0x5ae900, ACHIEVED);
		for (const auto& [at, done] : {std::pair(0x15u, 1), {0x16u, 3}, {0x17u, 2}, {0x18u, 0}, {0x19u, 0}, {0x1au, 1}})
			mem.Put<s8>(ACHIEVED + at, done);
		mem.Put<u8>(0x3f4220, 0);
		mem.Put<u8>(0x3f4221, 1);
		mem.Put<s16>(0x3bcb28 + 0x50 + 0x14 + 4, 3);
		mem.Put<s16>(0x3bcb28 + 0x50 + 0x3c + 4, 28);

		mem.Put(0x5a86ec, GROUPS);
		for (u32 i = 0; i < GROUP_COUNT + 1; i++)
			mem.Put<u32>(GROUPS + 16 * i + 4, 0x5a86d8);
		for (const auto& [part, first] : {std::pair(0x6ce900u, 0), {0x6ce9c0u, 2}, {0x6cf580u, 4}, {0x6cf800u, 6}, {0x6cf830u, 8},
				 {0x6cf8e0u, 11}, {0x6cfb00u, 14}})
			mem.Put<u16>(part + 0x10, first);
		return mem;
	}

	std::string Text(const Frame& f, u32 at, u32 size)
	{
		std::string text;
		for (u32 i = 0; i < size * 4; i++)
			text += static_cast<char>(f[Points + at + i / 4] >> (i % 4 * 8));
		return text.substr(0, text.find('\0'));
	}

	std::string Objective(const Frame& f) { return Text(f, BLACK_OBJECTIVE, BLACK_LEVEL - BLACK_OBJECTIVE); }
	std::string FireMode(const Frame& f) { return Text(f, BLACK_FIRE_MODE, BLACK_ROUNDS - BLACK_FIRE_MODE); }
	std::string Rounds(const Frame& f) { return Text(f, BLACK_ROUNDS, BLACK_OBJECTIVE - BLACK_ROUNDS); }
	std::string WeaponName(const Frame& f, u32 weapon) { return Text(f, BLACK_WEAPON_SIZE * weapon + 2, BLACK_WEAPON_SIZE - 2); }
	s32 Half(s32 high, s32 low) { return high << 16 | low; }

	constexpr u32 MODELS = 0x1cc8c80, MODEL = MODELS + 0x200, MESH = MODEL + 0x100, SHAPE = MESH + 0x30, PART = MODEL + 0x200;
	constexpr u32 LAST_PART = MODEL + 0x400, LOOK = MODEL + 0x500, PIXELS = MODEL + 0x600, PALETTE = PIXELS + 0x1000;
	constexpr u64 RIFLE = 0x5446127297c60000, MODEL_NAME = 0x60b8b40, MODEL_KIND = 0x95820ad4b8000000;

	/// Its texture has another colour in each quarter: red and green above, blue and white below.
	std::vector<u8> QuarteredPixels()
	{
		GSLocalMemory gs;
		for (int y = 0; y < 128; y++)
		{
			for (int x = 0; x < 64; x++)
				gs.WritePixel4(x, y, 1 + (x >= 32) + 2 * (y >= 64), 0, 1);
		}
		std::vector<u8> bytes;
		for (int y = 0; y < 64; y++)
		{
			for (int x = 0; x < 32; x++)
			{
				const u32 value = gs.ReadPixel16(x, y, 0, 1);
				bytes.push_back(value & 255);
				bytes.push_back(value >> 8);
			}
		}
		return bytes;
	}

	/// The rifle's model is a board 0.4 long and 0.1 high, whose texture is on it as a player sees it from the right.
	GuestMemory WithModels()
	{
		GuestMemory mem = Playing();
		mem.Put(TABLE + 0x20 * AK, RIFLE);
		mem.Put(0x599044, MODELS);
		mem.Put<u32>(MODELS + 8, 2);
		mem.Put(MODELS + 0x90, RIFLE + MODEL_NAME);
		mem.Put(MODELS + 0x98, MODEL);
		mem.Put(MODEL + 0x10, MODEL_KIND);
		mem.Put(MODEL + 0x1c, MESH);
		mem.Put<u32>(MODEL + 0x24, 1);
		mem.Put(MODEL + 0x38, MODEL + 0x80);
		mem.Put(MODEL + 0x84, LOOK);
		mem.Put(MESH, SHAPE);
		mem.Put(SHAPE + 0x20, PART);
		mem.Put(SHAPE + 0x24, LAST_PART);

		mem.Put<u32>(PART, 0x6000000a);
		mem.Put<u32>(PART + 8, 0x05000000);
		mem.Put<u32>(PART + 12, 0x01000103);
		mem.Put<u32>(PART + 16, 0x6c048000);
		constexpr float corners[4][2] = {{-0.2f, 0.1f}, {0.2f, 0.1f}, {-0.2f, 0}, {0.2f, 0}}; // along the barrel, and up
		for (u32 i = 0; i < 4; i++)
			mem.Put(PART + 20 + 16 * i, std::array{0.02f, corners[i][1], corners[i][0], 0.0f});
		mem.Put<u32>(PART + 84, 0x01000106);
		mem.Put<u32>(PART + 88, 0x6d028001);
		constexpr u32 order[] = {0, 2, 1, 3};
		for (u32 i = 0; i < 4; i++)
			mem.Put(PART + 92 + 4 * order[i], std::array<s16, 2>{static_cast<s16>(i % 2 * 4096), static_cast<s16>(i / 2 * 4096 - 4096)});
		mem.Put<u32>(PART + 108, 0x6a048002);
		for (u32 i = 0; i < 4; i++)
			mem.Put<s8>(PART + 112 + 3 * i, 127);
		mem.Put<u32>(PART + 124, 0x17000000);
		mem.Put<u32>(LAST_PART, 0x60000000);

		mem.Put(LOOK + 4, PIXELS);
		mem.Put(LOOK + 8, PALETTE);
		mem.Put(LOOK + 12, std::array<u32, 3>{64, 128, 4});
		std::ranges::copy(QuarteredPixels(), mem.Bytes().begin() + PIXELS);
		for (const auto& [i, color] : {std::pair(1u, 0x80000064u), {2u, 0x80006400u}, {3u, 0x80640000u}, {4u, 0x80646464u}})
			mem.Put(PALETTE + 4 * i, color);
		return mem;
	}

	/// Another first part for the model: a strip through these corners, each along the barrel and up.
	void PutStrip(GuestMemory& mem, const std::vector<std::array<float, 2>>& corners)
	{
		constexpr u32 part = MODELS + 0x10000;
		const u32 count = static_cast<u32>(corners.size()), places = part + 12, texture = places + 4 + 16 * count,
				  faces = texture + 4 + 4 * count, end = faces + 4 + (3 * count + 3) / 4 * 4;
		mem.Put(SHAPE + 0x20, part);
		mem.Put<u32>(part, 0x60000000 | ((end - part + 15) / 16));
		mem.Put<u32>(places, 0x6c000000 | count << 16);
		for (u32 i = 0; i < count; i++)
			mem.Put(places + 4 + 16 * i, std::array{0.02f, corners[i][1], corners[i][0], 0.0f});
		mem.Put<u32>(texture, 0x6d000000 | (count / 2) << 16);
		mem.Put<u32>(faces, 0x6a000000 | count << 16);
	}

	std::vector<Picture> DrawWeapons(const GuestMemory& mem)
	{
		std::vector<Snapshot> shots = TexturesInMemory(GAME, AllParts(GAME));
		EXPECT_FALSE(NeedsGraphicsMemory(shots));
		CaptureMain(shots, mem.Bytes());
		Collector out;
		const Parts published = PublishTextures(shots, out.Sink());
		EXPECT_EQ(published, out.pictures.empty() ? 0 : AllParts(GAME));
		return out.pictures;
	}
} // namespace

TEST(Black, ReadsHealthWeaponsAndGrenades)
{
	EXPECT_EQ(Identify("SLUS-21376", 0x5C891FF1), GAME);
	const Frame f = Playing().Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 600);
	EXPECT_EQ(f[Capacity], 1200);
	EXPECT_EQ(f[FirstAid], 2);
	EXPECT_EQ(f[Grenades], 7);
	EXPECT_EQ(f[Scene], 2) << "each mission has models of its own";
	EXPECT_EQ(f[Weapons], 2);
	EXPECT_EQ(f[Selected], 1);
	EXPECT_EQ(f[Points], Half(4, 6));
	EXPECT_EQ(f[Points + 1], Half(114, SHOTGUN << BLACK_KIND_SHIFT));
	EXPECT_EQ(WeaponName(f, 0), "spas 12");
	EXPECT_EQ(f[Points + BLACK_WEAPON_SIZE], Half(57, 60));
	EXPECT_EQ(f[Points + BLACK_WEAPON_SIZE + 1], Half(440, AK << BLACK_KIND_SHIFT | BLACK_SWITCHES));
	EXPECT_EQ(WeaponName(f, 1), "ak 47");
	EXPECT_EQ(FireMode(f), "fully automatic");
	EXPECT_EQ(Rounds(f), "high velocity");
}

TEST(Black, EuropeanMissionOrderSelectsTheSameObjectiveCounts)
{
	const Game europe = Identify("SLES-54030", 0xCAA04879);
	ASSERT_NE(europe, Game::None);
	EXPECT_EQ(Identify("SLES-54030", 0x5C891FF1), Game::None);
	EXPECT_EQ(Identify("SLUS-21376", 0xCAA04879), Game::None);
	GuestMemory mem = Playing();
	Frame expected = mem.Read(GAME);
	ASSERT_EQ(expected[SecondaryWanted], 3);
	mem.Put<u8>(0x3f4221, 0);
	mem.Put<u8>(0x3f4231, 1);
	EXPECT_EQ(mem.Read(GAME)[SecondaryWanted], 0);
	expected[Id] = static_cast<s32>(europe);
	EXPECT_EQ(mem.Read(europe), expected);
	ExpectTheReaderDoesNotNotice(europe, mem.Bytes());
	ASSERT_TRUE(OwnDisplay().Update(europe, mem.Bytes(), Bit(Item::Health), false));
	mem.Put(0x40f518, 0);
	EXPECT_FALSE(AfterLoading().Update(europe, mem.Bytes(), 0, false)) << "the display is gone";
}

TEST(Black, ReadsWhatThePauseMenuSaysOfTheMission)
{
	GuestMemory mem = Playing();
	Frame f = mem.Read(GAME);
	EXPECT_EQ(Text(f, BLACK_LEVEL, 8), "border crossing");
	EXPECT_EQ(Text(f, BLACK_DIFFICULTY, 6), "normal");
	EXPECT_EQ(Objective(f), "find the border");
	EXPECT_EQ(f[Points + BLACK_PARTS], 0);
	EXPECT_EQ(f[PrimaryDone], 1);
	const auto counts = [&]() { return std::vector<s32>(f.begin() + Points + BLACK_COUNTS, f.begin() + Points + BLACK_COUNTS + BLACK_KINDS); };
	// Destruction counts at the highest difficulty only.
	EXPECT_EQ(counts(), (std::vector<s32>{0, Half(2, 5), Half(0, 4), Half(0, 1), Half(1, 1)}));
	EXPECT_EQ(f[SecondaryDone], 3);
	EXPECT_EQ(f[SecondaryAll], 11);
	EXPECT_EQ(f[SecondaryWanted], 3);

	mem.Put<u32>(DIFFICULTY, 3);
	f = mem.Read(GAME);
	EXPECT_EQ(Text(f, BLACK_DIFFICULTY, 6), "black ops");
	EXPECT_EQ(f[Capacity], 750);
	EXPECT_EQ(counts(), (std::vector<s32>{Half(3, 16), Half(2, 5), Half(0, 4), Half(0, 1), Half(1, 1)}));
	EXPECT_EQ(f[SecondaryDone], 6);
	EXPECT_EQ(f[SecondaryAll], 27);
	EXPECT_EQ(f[SecondaryWanted], 27) << "never more than there are";

	// The lowest has none at all.
	mem.Put<u32>(DIFFICULTY, 0);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(counts(), std::vector<s32>(BLACK_KINDS));
	EXPECT_EQ(f[SecondaryDone] + f[SecondaryAll] + f[SecondaryWanted], 0);
	EXPECT_EQ(Text(f, BLACK_DIFFICULTY, 6), "") << "a text that the game does not have";
}

TEST(Black, FollowsThePrimaryObjective)
{
	GuestMemory mem = Playing();
	PutObjective(mem, 2, PRIMARY, 1, 3, 1, 0x200);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(Objective(f), "no objective");
	EXPECT_EQ(f[Points + BLACK_PARTS], -1);

	// The game says how many parts it has with the first of them.
	PutObjective(mem, 2, PRIMARY, 5, 1, 1, 0x201);
	f = mem.Read(GAME);
	EXPECT_EQ(Objective(f), "clear all outbuildings");
	EXPECT_EQ(f[Points + BLACK_PARTS], 0);
	PutObjective(mem, 2, PRIMARY, 5, 2, 3, 0x201);
	EXPECT_EQ(mem.Read(GAME)[Points + BLACK_PARTS], Half(2, 5));
	PutObjective(mem, 2, PRIMARY, 5, 2, 7, 0x201);
	EXPECT_EQ(mem.Read(GAME)[Points + BLACK_PARTS], 0) << "more than all";
	PutObjective(mem, 2, PRIMARY, 1, 2, 2, 0x201);
	EXPECT_EQ(mem.Read(GAME)[Points + BLACK_PARTS], 0) << "one part is not worth a count";

	// Of two that are open it is the first.
	PutObjective(mem, 0, PRIMARY, 1, 1, 1, 0x200);
	EXPECT_EQ(Objective(mem.Read(GAME)), "find the border");
}

TEST(Black, FollowsTheWeaponInHand)
{
	const GuestMemory good = Playing();
	GuestMemory mem = good;
	mem.Put(IN_HAND, FIRST_GUN);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Selected], 0);
	EXPECT_EQ(FireMode(f), "") << "it has no choice";
	EXPECT_EQ(Rounds(f), "shrapnel");

	mem = good;
	mem.Put<u8>(StateOf(SECOND_GUN) + 0x20, 1);
	EXPECT_EQ(FireMode(mem.Read(GAME)), "burst fire");

	mem = good;
	mem.Put<u8>(SUPPRESSORS + AK, 1);
	EXPECT_EQ(mem.Read(GAME)[Points + BLACK_WEAPON_SIZE + 1], Half(440, AK << BLACK_KIND_SHIFT | BLACK_SWITCHES | BLACK_HAS_SUPPRESSOR));
	mem.Put<u8>(SECOND_GUN + 0x108, 1);
	EXPECT_EQ(mem.Read(GAME)[Points + BLACK_WEAPON_SIZE + 1], Half(440, AK << BLACK_KIND_SHIFT | BLACK_SWITCHES | BLACK_HAS_SUPPRESSOR | BLACK_SUPPRESSED));

	mem.Put<u8>(SUPPRESSORS + AK, 0);
	EXPECT_EQ(mem.Read(GAME)[Points + BLACK_WEAPON_SIZE + 1],
		Half(440, AK << BLACK_KIND_SHIFT | BLACK_SWITCHES | BLACK_HAS_SUPPRESSOR | BLACK_SUPPRESSED))
	    << "it has the one that is on it";

	mem = good;
	mem.Put<u8>(NEVER_RUNS_OUT, 1);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Points + 1] >> 16, 999);
	EXPECT_EQ(f[Points + BLACK_WEAPON_SIZE + 1] >> 16, 999);

	mem = good;
	mem.Put<u32>(IN_HAND, 0);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Selected], -1);
	EXPECT_EQ(f[Weapons], 2);
}

TEST(Black, LeavesOutAWeaponThatDoesNotHoldTogether)
{
	const GuestMemory good = Playing();
	const u32 state = StateOf(SECOND_GUN), build = 0x01843000 + 0x400 * AK, entry = TABLE + 0x20 * AK;
	const auto expect_left_out = [&](u32 address, u32 value, const char* what) {
		GuestMemory mem = good;
		mem.Put(address, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1) << what;
		EXPECT_EQ(f[Weapons], 1) << what;
		EXPECT_EQ(f[Selected], -1) << what;
		EXPECT_EQ(WeaponName(f, 0), "spas 12") << what;
		EXPECT_EQ(WeaponName(f, 1), "") << what;
	};
	expect_left_out(SLOTS + 4, 0, "he carries only one");
	expect_left_out(SECOND_GUN, 17, "a kind there is not");
	expect_left_out(SECOND_GUN, SHOTGUN, "another kind");
	expect_left_out(SECOND_GUN + 0xe8, TABLE + 0x20 * SHOTGUN, "another kind's entry");
	expect_left_out(SECOND_GUN + 0xec, build + 4, "another build");
	expect_left_out(SECOND_GUN + 0xf0, PERSON + 0x8c0, "somebody else's");
	expect_left_out(SECOND_GUN + 0xf4, 0, "no state");
	expect_left_out(state + 4, FIRST_GUN, "the state of another weapon");
	expect_left_out(state + 8, build + 4, "the state of another build");
	expect_left_out(state + 0x18, 61, "more than it holds");
	expect_left_out(state + 0x20, 3, "a way to fire there is not");
	expect_left_out(build + 0x60, 0, "no magazine");
	for (const u32 rounds : {10u, 12u})
		expect_left_out(build + 0x64, rounds, "rounds there are not");
	expect_left_out(ROUNDS + 6, 1000, "too many rounds");
	expect_left_out(entry + 0x18, 0, "no name");
	for (const u32 wild : {1u, 0x100001u, MEMORY_SIZE - 4, MEMORY_SIZE, 0xfffffffcu})
	{
		expect_left_out(SLOTS + 4, wild, "a wild weapon");
		expect_left_out(SECOND_GUN + 0xf4, wild, "a wild state");
		expect_left_out(entry + 8, wild, "a wild build");
	}

	GuestMemory mem = good;
	mem.Put<u32>(build + 0x60, 1000);
	mem.Put<u16>(state + 0x18, 1000);
	EXPECT_EQ(mem.Read(GAME)[Weapons], 1) << "too large a magazine";
	mem.Put<u32>(build + 0x60, 0);
	mem.Put<u16>(state + 0x18, 0);
	EXPECT_EQ(mem.Read(GAME)[Weapons], 1) << "no magazine, and nothing in it";

	mem = good;
	PutKind(mem, 17, 30, 3, false, 0x100);
	PutGun(mem, 1, SECOND_GUN, 17, 30);
	EXPECT_EQ(mem.Read(GAME)[Weapons], 1) << "one more kind than there are";
}

TEST(Black, HasNothingToShowOutsideThePlay)
{
	const GuestMemory good = Playing();
	const auto expect_rejected = [&](u32 address, auto value, const char* what) { ExpectRejected(good, GAME, address, value, what); };
	expect_rejected(0x40f0e0, 0u, "no game");
	expect_rejected(0x4bd070, 0x4bc220u, "title, menus, loading and films");
	expect_rejected(0x40f518, 0u, "no display");
	expect_rejected(DISPLAY_MODE, 0u, "the pause menu");
	expect_rejected(DISPLAY_MODE, 2u, "only messages");
	expect_rejected(0x5a86bc, 0u, "no opening words");
	expect_rejected(OPENING_STEP, 3u, "the opening words");
	expect_rejected(0x40f4d0, 0u, "no player");
	expect_rejected(PERSON + 0x10, 0x3dc5fcu, "another class");
	expect_rejected(DIFFICULTY, 4u, "difficulty");
	expect_rejected(LEVEL, u8(9), "level");
	for (const float health : {1202.0f, 1e30f, -1e30f, NOT_A_NUMBER})
		expect_rejected(HEALTH, health, "health");
	expect_rejected(FIRST_AID, s8(-1), "first aid");
	expect_rejected(FIRST_AID, s8(4), "first aid");
	expect_rejected(ROUNDS + 14, u16(100), "grenades");
	for (const u32 wild : {0u, 1u, 0x100001u, MEMORY_SIZE - 4, MEMORY_SIZE, 0xfffffffcu})
	{
		expect_rejected(0x5a8d50, wild, "what he carries");
		expect_rejected(0x40f4e0, wild, "the kinds of weapons");
		expect_rejected(0x5ae880, wild, "the kinds of weapons");
		expect_rejected(KINDS + 4, wild, "the kinds of weapons");
		expect_rejected(0x5a9370, wild, "the objectives");
		expect_rejected(LIST + 12 * 5, wild, "an objective");
		expect_rejected(0x40f4dc, wild, "what is achieved");
		expect_rejected(0x5ae900, wild, "what is achieved");
	}
	expect_rejected(KINDS + 1, u8(16), "another number of weapons");
	expect_rejected(0x5a9374, 0u, "no objectives");
	expect_rejected(0x5a9374, 65u, "too many objectives");
	expect_rejected(LIST + 8, 4u, "an objective's step");
	expect_rejected(0x013f0000 + 0x20 * 6 + 0x14, s8(-1), "an objective's parts");
	expect_rejected(ACHIEVED + 0x15, s8(-1), "primary ones");
	expect_rejected(ACHIEVED + 0x17, s8(-1), "blackmail");
	expect_rejected(ACHIEVED + 0x18, s8(5), "more than there are");
	expect_rejected(0x3bcb28 + 0x50 + 0x14 + 4, s16(-2), "how many are wanted");
}

TEST(Black, HealthStaysOnItsBar)
{
	GuestMemory mem = Playing();
	for (const auto& [health, shown] : {std::pair(1200.5f, 1200), {1200.0f, 1200}, {0.25f, 1}, {0.0f, 0}, {-80.0f, 0}})
	{
		mem.Put(HEALTH, health);
		EXPECT_EQ(mem.Read(GAME)[Valid], 1) << health;
		EXPECT_EQ(mem.Read(GAME)[Health], shown) << health;
	}
	mem.Put<u32>(DIFFICULTY, 2);
	mem.Put(HEALTH, 760.0f);
	ExpectInvalid(mem, GAME, "more than the two harder ones allow");
}

TEST(Black, KeepsTextsWhole)
{
	const auto objective = [](const std::string& text) {
		GuestMemory mem = Playing();
		auto texts = WORDS;
		texts[0x200] = text;
		PutTexts(mem, texts);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(Text(f, BLACK_LEVEL, 8), "border crossing") << "the one after it";
		return Objective(f);
	};
	EXPECT_EQ(objective("Atravessar a fronteira até Treneska"), "Atravessar a fronteira até Treneska");
	EXPECT_EQ(objective(std::string(64, 'a')), std::string(64, 'a'));
	EXPECT_EQ(objective(std::string(65, 'a')), std::string(64, 'a'));
	EXPECT_EQ(objective(std::string(63, 'a') + "é"), std::string(63, 'a')) << "no half of a character";
	EXPECT_EQ(objective(std::string(62, 'a') + "€"), std::string(62, 'a'));
	EXPECT_EQ(objective("東京"), "東京");
	for (const char* bad : {"\x01", "a\nb", "\xc3", "\xc3z", "\xe2\x82", "\xff", "\x80", "\xc0\xaf", "\xf0\x9f\x98\x80"})
		EXPECT_EQ(objective(bad), "") << bad;
}

TEST(Black, DoesWithoutTextsThatItDoesNotFind)
{
	const GuestMemory good = Playing();
	const auto expect_bare = [&](u32 address, u32 value, const char* what) {
		GuestMemory mem = good;
		mem.Put(address, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1) << what;
		EXPECT_EQ(WeaponName(f, 0) + WeaponName(f, 1) + Objective(f) + FireMode(f) + Rounds(f) + Text(f, BLACK_LEVEL, 8), "") << what;
		EXPECT_EQ(f[Points + BLACK_WEAPON_SIZE], Half(57, 60)) << what;
	};
	for (const u32 wild : {0u, 1u, 0x100001u, MEMORY_SIZE - 4, MEMORY_SIZE, 0xfffffffcu})
	{
		expect_bare(0x40f4c4, wild, "no texts");
		expect_bare(0x5a0d10, wild, "no table");
		expect_bare(TEXTS + 0xc, wild, "no list");
	}
	expect_bare(TEXTS + 8, 0, "none");
	expect_bare(TEXTS + 8, 0xffffffff, "too many");

	// Every number is found, wherever it is in the list, and none that is not in it.
	GuestMemory mem = good;
	for (const auto& [number, text] : WORDS)
	{
		mem.Put(0x01843000 + 0x400 * AK + 0x20c, number);
		constexpr size_t room = 4 * (BLACK_WEAPON_SIZE - 2);
		EXPECT_EQ(WeaponName(mem.Read(GAME), 1), text.substr(0, room));
		mem.Put(0x01843000 + 0x400 * AK + 0x20c, number + 1);
		EXPECT_EQ(WeaponName(mem.Read(GAME), 1), WORDS.contains(number + 1) ? WORDS.at(number + 1).substr(0, room) : "");
	}
	// The list leads out of memory.
	for (u32 i = 0; i < WORDS.size(); i++)
		mem.Put<u32>(TEXT_LIST + 4 * i, 0xfffffff0);
	EXPECT_EQ(Objective(mem.Read(GAME)), "");
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
}

TEST(Black, TakesHealthAndAmmunitionOffTheScreen)
{
	const GuestMemory good = Playing();
	const auto hidden = [](const std::vector<u8>& memory) {
		std::string groups;
		for (u32 i = 0; i < GROUP_COUNT + 1; i++)
			groups += memory[GROUPS + 16 * i] ? 'x' : '-';
		return groups;
	};
	std::vector<u8> memory = good.Bytes();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, memory, Bit(Item::Health), false));
	EXPECT_EQ(hidden(memory), "xxxxxx---------");
	EXPECT_TRUE(display.Update(GAME, memory, Bit(Item::Health) | Bit(Item::Ammunition), false));
	EXPECT_EQ(hidden(memory), "xxxxxxxxxxxxxx-");
	EXPECT_TRUE(display.Update(GAME, memory, Bit(Item::Ammunition), false));
	EXPECT_EQ(hidden(memory), "------xxxxxxxx-");
	display.PutBack(GAME, memory);
	EXPECT_EQ(memory, good.Bytes());
	ExpectTheReaderDoesNotNotice(GAME, good.Bytes());

	// The pause menu comes and goes. What was taken off stays off, and a state saved there can be put back.
	EXPECT_TRUE(display.Update(GAME, memory, Bit(Item::Health), false));
	memory[DISPLAY_MODE] = 0;
	EXPECT_FALSE(display.Update(GAME, memory, Bit(Item::Health), false));
	OwnDisplay other = AfterLoading();
	EXPECT_TRUE(other.Update(GAME, memory, 0, false));
	EXPECT_EQ(hidden(memory), "---------------");
	EXPECT_FALSE(other.Update(GAME, memory, Bit(Item::Health), false)) << "without gauges nothing goes";
}

TEST(Black, WritesNothingToAnotherDisplay)
{
	const GuestMemory good = Playing();
	for (const auto& [address, value] : {std::pair(0x40f518u, 0u), {0x5a86ecu, GROUPS + 16}, {0x6ce910u, 1u}, {0x6cf8f0u, 12u},
			 {0x6cfb10u, 15u}, {GROUPS + 4, 0u}, {GROUPS + 16 * 13 + 4, 0u}, {GROUPS + 16 * 7, 2u}})
	{
		GuestMemory mem = good;
		mem.Put(address, value);
		const std::vector<u8> before = mem.Bytes();
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ~0u, false)) << std::hex << address;
		EXPECT_EQ(mem.Bytes(), before) << std::hex << address;
	}
}

TEST(Black, DrawsASideViewOfEachWeaponThatHasAModel)
{
	const std::vector<Picture> pictures = DrawWeapons(WithModels());
	ASSERT_EQ(pictures.size(), 1u);
	const Picture& p = pictures[0];
	EXPECT_EQ(p.name, "weapon5") << "the kind of the rifle in hand";
	EXPECT_EQ(WithModels().Read(GAME)[Points + BLACK_WEAPON_SIZE + 1] >> BLACK_KIND_SHIFT & 255, 5);
	EXPECT_EQ(p.width, 640);
	EXPECT_EQ(p.height, 160);
	const auto at = [&](int x, int y) { return p.pixels[y * p.width + x]; };
	// 100 in the light on it
	EXPECT_EQ(at(160, 40), 0xff880000);
	EXPECT_EQ(at(480, 40), 0xff008800);
	EXPECT_EQ(at(160, 120), 0xff000088);
	EXPECT_EQ(at(480, 120), 0xff888888);
	EXPECT_EQ(at(310, 40), 0xff880000);
	EXPECT_EQ(at(330, 40), 0xff008800);

	// A corner can say that no triangle ends with it.
	GuestMemory mem = WithModels();
	mem.Put<u32>(PART + 20 + 16 * 3 + 12, 0x8000);
	const std::vector<Picture> half = DrawWeapons(mem);
	ASSERT_EQ(half.size(), 1u);
	EXPECT_EQ(half[0].pixels[40 * 640 + 160], 0xff880000);
	EXPECT_EQ(half[0].pixels[120 * 640 + 480], 0u);
}

TEST(Black, LeavesOutAModelThatTakesTooLong)
{
	// Each triangle covers the whole picture.
	const auto zigzag = [](u32 corners) {
		std::vector<std::array<float, 2>> all;
		for (u32 i = 0; i < corners; i++)
			all.push_back({i % 2 ? 0.2f : -0.2f, i % 4 < 2 ? 0.1f : 0.0f});
		return all;
	};
	GuestMemory mem = WithModels();
	PutStrip(mem, zigzag(48));
	EXPECT_EQ(DrawWeapons(mem).size(), 1u);
	PutStrip(mem, zigzag(240));
	EXPECT_TRUE(DrawWeapons(mem).empty());

	// These cover nothing, but there are too many of them: 238 in each run, over and over.
	const auto with_runs = [](u32 runs) {
		GuestMemory many = WithModels();
		PutStrip(many, std::vector<std::array<float, 2>>(240, {0.1f, 0.05f}));
		constexpr u32 part = MODELS + 0x10000, size = 8 + 4 + 240 * 16 + 4 + 240 * 4 + 4 + 720;
		std::vector<u8> run(many.Bytes().begin() + part + 12, many.Bytes().begin() + part + 4 + size);
		run.insert(run.end(), {0, 0, 0, 0x17});
		many.Put(SHAPE + 0x24, part);
		many.Put(SHAPE + 0x20, PART);
		many.Put<u32>(part, 0x60000000 | ((static_cast<u32>(run.size()) * runs + 15) / 16));
		for (u32 i = 0; i < runs; i++)
			std::ranges::copy(run, many.Bytes().begin() + part + 12 + i * run.size());
		return DrawWeapons(many).size();
	};
	EXPECT_EQ(with_runs(16), 1u);
	EXPECT_EQ(with_runs(17), 0u);
}

TEST(Black, HasNoPictureRatherThanAWrongOne)
{
	const GuestMemory good = WithModels();
	const auto expect_none = [&](u32 address, auto value, const char* what) {
		GuestMemory mem = good;
		mem.Put(address, value);
		EXPECT_TRUE(DrawWeapons(mem).empty()) << what << std::hex << " " << address;
		EXPECT_EQ(mem.Read(GAME)[Valid], 1) << what;
	};
	for (const u32 wild : {0u, 1u, 0x100001u, 0x100000u, MODELS + 16, MEMORY_SIZE - 0x1000, MEMORY_SIZE, 0xfffffffcu})
	{
		expect_none(0x599044, wild, "the block");
		expect_none(MODELS + 0x98, wild, "the model");
		expect_none(MODEL + 0x1c, wild, "its meshes");
		expect_none(MODEL + 0x38, wild, "its look");
		expect_none(MODEL + 0x84, wild, "its look");
		expect_none(MESH, wild, "a mesh");
		expect_none(SHAPE + 0x20, wild, "a part");
		expect_none(SHAPE + 0x24, wild, "a part");
		if (wild < MODELS || wild >= MODELS + 0x42000)
		{
			expect_none(LOOK + 4, wild, "its texture");
			expect_none(LOOK + 8, wild, "its colours");
		}
	}
	expect_none(LOOK + 4, MODELS + 0x42000 - 0xfff, "a texture that ends after the block");
	expect_none(LOOK + 8, MODELS + 0x42000 - 63, "colours that end after the block");
	expect_none(MODELS + 8, 1u, "it is not among them");
	expect_none(MODELS + 0x90, RIFLE, "no such name");
	expect_none(MODEL + 0x10, MODEL_KIND + 1, "something else");
	expect_none(MODEL + 0x24, 0u, "no meshes");
	expect_none(MODEL + 0x24, 9u, "too many meshes");
	expect_none(PART, 0x7000000au, "another kind of transfer");
	expect_none(PART, 0x6000ffffu, "a part that ends after the block");
	expect_none(PART + 8, 0x4a000000u, "a code that these models do not have");
	{
		GuestMemory mem = good;
		constexpr u32 end = MODELS + 0x42000;
		mem.Put(SHAPE + 0x24, end - 16);
		mem.Put<u32>(end - 16, 0x60000000);
		EXPECT_EQ(DrawWeapons(mem).size(), 1u) << "nothing in it, but whole";
		mem.Put<u32>(end - 16, 0x60000001);
		EXPECT_TRUE(DrawWeapons(mem).empty()) << "it ends after the block, where everything reads as 0";

		mem = good;
		for (u32 at = PART + 108; at < PART + 124; at += 4)
			mem.Put<u32>(at, 0);
		EXPECT_TRUE(DrawWeapons(mem).empty()) << "corners that face nowhere";
	}
	expect_none(PART + 16, 0x6c008000u, "no corners");
	expect_none(PART + 16, 0x01000000u, "no places");
	for (const float wild : {10.5f, -1e30f, NOT_A_NUMBER})
	{
		for (const u32 i : {0u, 4u, 8u})
			expect_none(PART + 20 + i, wild, "a corner far away");
	}
	for (const u32 size : {0u, 16u, 48u, 512u, 0x80000040u})
	{
		expect_none(LOOK + 12, size, "a texture's width");
		expect_none(LOOK + 16, size, "a texture's height");
	}
	expect_none(LOOK + 20, 8u, "another depth");
}

TEST(Black, SurvivesModelsOfNonsense)
{
	std::mt19937 random(1);
	const GuestMemory good = WithModels();
	for (int round = 0; round < 300; round++)
	{
		GuestMemory mem = good;
		for (int i = 0; i < 8; i++)
			mem.Put<u8>(MODELS + 0x80 + random() % 0x700, static_cast<u8>(random()));
		for (const Picture& p : DrawWeapons(mem))
		{
			EXPECT_TRUE(p.width > 0 && p.width <= 640 && p.height > 0 && p.height <= 224);
			EXPECT_EQ(p.pixels.size(), size_t(p.width) * p.height);
		}
	}
}

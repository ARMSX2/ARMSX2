// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The panel of Champions of Norrath, and what it shares with the other games of its engine.

#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"
#include "SnowblindTestSupport.h"

#include <bit>
#include <functional>

using namespace GamePanelTest;

namespace
{
	struct Edition
	{
		Game game;
		u32 files, file_count, texts, world, camera, area, no_picture, shop, loading, no_gauges, scene, loading_screen, online;
		u32 player, players, controls, button_bits, needed, potions, prefixes, suffixes, language;
		u32 map_origin, map_width, map_height, map_cells, signs, sign_count, models, picture_names, picture_list, left, windows;
		float window_height;
	};
	constexpr Edition US = {Game::ChampionsOfNorrath, 0x6cb280, 0x483f8c, 0x6d8fa0, 0x4844a0, 0x484f50, 0x37f988, 0x483f18, 0x483f2c, 0x486680, 0x484af8,
		0x484318, 0x4866cc, 0x483829, 0x408600, 0x484538, 0x42e338, 0x46a9c8, 0x34b570, 0x422b48, 0x331e60, 0x332770, 0x4844b4, 0x483e80, 0x483ec0,
		0x483ec4, 0x3347c0, 0x6023c8, 0x4868b8, 0x31f544, 0x483210, 0x486800, 0x46a640, 0x46ccf0, 224};
	constexpr Edition EUROPE = {Game::ChampionsOfNorrathEurope, 0x6de180, 0x35f22c, 0x6ebea0, 0x392f44, 0x43f098, 0x392f98, 0x35e840, 0x35e854, 0x459db8, 0x43b9c0,
		0x392e58, 0x459e00, 0x3460c1, 0x41bc78, 0x41bc68, 0x4431a0, 0x481748, 0x35e8a0, 0x436200, 0x345000, 0x345910, 0x392f58, 0x347a58, 0x347a8c,
		0x347a90, 0x347aa0, 0x615218, 0x615758, 0x3326e4, 0x332610, 0x4f4e00, 0x481170, 0x485040, 256};
	constexpr Edition SPAIN = {Game::ChampionsOfNorrathSpain, 0x6e0080, 0x35fd2c, 0x6edda0, 0x393a44, 0x440570, 0x393a98, 0x35f340, 0x35f354, 0x45b3b8, 0x43c4c0,
		0x393958, 0x45b400, 0x346bc1, 0x41c778, 0x41c768, 0x444678, 0x482cc0, 0x35f3a0, 0x436d00, 0x345b00, 0x346410, 0x393a58, 0x348558, 0x34858c,
		0x348590, 0x3485a0, 0x617118, 0x617658, 0x3331e4, 0x333110, 0x4f6d00, 0x4827c0, 0x486f38, 256};

	constexpr u32 WORLD = 0x00900000, CAMERA = 0x00901000, FIGURE = 0x00902000;
	constexpr int WIDTH = 60, HEIGHT = 50; // of the map
	constexpr Parts MAP_PART = DISC_PART << 1, WORDS_PART = DISC_PART << 2, DISPLAY_PART = DISC_PART << 3, LETTERS_PART = DISC_PART << 4,
					SKILLS_PART = DISC_PART << 5;

	/// The game's memory with its lists of files and things.
	struct Norrath : SnowblindMemory
	{
		explicit Norrath(const Edition& p)
			: SnowblindMemory({p.files, p.file_count, Snowblind::Listing::Pointers, p.texts, 0x2000})
		{
		}

		/// One more thing in a list of his. Returns where it is.
		u32 Carry(u32 list, std::string_view name, u8 group, u8 kind, std::string_view picture, u16 count = 1, u64 state = 0)
		{
			u32 held;
			std::memcpy(&held, &Bytes()[list + 0x1200], 4);
			Put<u32>(list + 0x1200, held + 1);
			const u32 thing = list + held * 0x48, description = next;
			next += 0x40;
			Put<u32>(description, Text(name));
			Put<u8>(description + 0x1c, kind);
			Put<u8>(description + 0x1d, group);
			if (!picture.empty())
				Put<u32>(description + 0x30, Text(picture));
			Put<u32>(thing, description);
			Put<u16>(thing + 4, count);
			Put<u64>(thing + 8, state);
			Put<u16>(thing + 0x20, 0xffff);
			return thing;
		}
	};

	class ChampionsOfNorrath : public testing::TestWithParam<const Edition*>
	{
	protected:
		const Edition& p = *GetParam();
		const Game GAME = p.game;
		const u32 HERO = p.player;
		const u32 WEAPONS = HERO + 0x148, ARMOUR = WEAPONS + 0x1208, REST = ARMOUR + 0x1208, WORN = HERO + 0x5588;
		u32 CellAt(int x, int y) const { return p.map_cells + (y * 216 + x) * 2; }

		/// In an area, with a sword and a shield in his hands.
		Norrath Playing() const
		{
			Norrath m(p);
			m.Put<u32>(p.world, WORLD);
			m.Put<u32>(p.camera, CAMERA);
			m.Put<u32>(CAMERA + 0x34, 1);
			m.Put<u16>(CAMERA + 0x68, 0x2000);
			m.Put<u32>(p.players, 1);
			for (u32 i = 0; i < 6; i++)
				m.Put<char>(p.area + i, "cave01"[i]);
			m.Say("cave", u"The Cave"); // it has none under its whole name

			for (u32 i = 0; i < 6; i++)
				m.Put<char>(HERO + i, "Gerwyn"[i]);
			m.Put<u8>(HERO + 0x58, 3);
			m.Put<u8>(HERO + 0x59, 4);
			for (s32 i = 0; i < 100; i++)
				m.Put<s32>(p.needed + i * 4, i * i * 100);
			m.Put<s32>(HERO + 0x5c, 450);
			m.Put(HERO + 0xac, std::array{41.2f, 80.0f});
			m.Put(HERO + 0xc4, std::array{12.9f, 25.0f});
			m.Put<s32>(HERO + 0xe8, 1234567);
			m.Put(HERO + 0x134, std::array{60.25f, 95.0f});
			m.Put<u32>(HERO + 0x5570, FIGURE);
			m.Put(FIGURE + 0x10, std::array{1200.0f, -600.0f, 30.0f});
			m.Put<u16>(FIGURE + 0x38, 0x4000);

			// Nine names of potions for mana and then nine for health.
			for (u32 i = 0; i < 18; i++)
				m.Put<u32>(p.potions + i * 4, m.Text((i < 9 ? "blue" : "red") + std::to_string(i)));
			m.Carry(REST, "recallpotion", 2, 15, "scroll.tex", 9);
			m.Carry(REST, "blue2", 2, 15, "potion1", 3);
			m.Carry(REST, "red9", 2, 15, "potion1", 5);
			m.Carry(REST, "red17", 2, 15, "potion1", 6);
			const u32 sword = m.Carry(WEAPONS, "sword+fire3", 0, 0, "", 1, 0x800);
			const u32 arrows = m.Carry(WEAPONS, "arrows", 0, 8, "quiver.tex", 77);
			const u32 shield = m.Carry(ARMOUR, "tower", 1, 3, "shieldf2");
			m.Put<u8>(shield + 0x20, 7);
			m.Put<u8>(shield + 0x21, 2);
			m.Put<u32>(WORN, sword);
			m.Put<u32>(WORN + 3 * 4, shield);
			m.Put<u32>(WORN + 8 * 4, arrows);
			m.Say("sword_name", u"Long Sword");
			m.Say("tower_name", u"Tower Shield");
			m.Put<u32>(p.prefixes + 7 * 40, m.Text("ancient"));
			m.Put<u32>(p.suffixes + 2 * 20, m.Text("offire"));
			m.Say("ancient", u"Ancient");
			m.Say("offire", u"of Fire");

			// The names of the pictures on the disc, and the numbers and places of each.
			const u32 swords = m.next + 2, shields = swords + 20, list = m.next + 64;
			m.next += 128;
			m.Put(swords, std::array<u16, 10>{11, 40, 2, 30, 90, 25, 42, 2, 30, 90});
			m.Put(shields, std::array<u16, 5>{2, 60, 4, 61, 80});
			m.Put(list, std::array<u32, 6>{shields, m.Text("shieldf"), 1, swords, m.Text("sword"), 2});
			m.Put<u32>(p.picture_list, list);
			m.Put<u32>(p.picture_names, 2);
			m.Put<u32>(p.models, m.Text("sword1"));
			u32 kind;
			std::memcpy(&kind, &m.Bytes()[sword], 4);
			m.Put(kind + 0xe, std::array<s16, 2>{20, 3}); // the 6th look

			const std::array<s16, 8> skills = {37, -1, 61, -1, 1, -1, -1, 46};
			for (u32 i = 0; i < 8; i++)
				m.Put<s16>(HERO + 0x55d8 + i * 0x68 + 0x20, skills[i]);
			m.Put(HERO + 0x5c1c, std::array<s8, 2>{0, 7});
			m.Put(p.button_bits, std::array<u32, 12>{0x20, 0x10, 0x80, 0x40, 0x8000, 0x2000, 0x1000, 0x4000, 4, 1, 8, 2});
			m.Put(p.controls, std::array<u32, 2>{0x20, 0x10});

			m.Put<u32>(HERO + 0x5568, 2);
			for (const auto& [at, name] : {std::pair(0x4568u, "firstname"), {0x4588u, "firsttext"}, {0x45a8u, "lastname"}, {0x45c8u, "lasttext"}})
			{
				for (u32 i = 0; name[i]; i++)
					m.Put<char>(HERO + at + i, name[i]);
			}
			m.Say("firstname", u"The Well");
			m.Say("firsttext", u"Look into it.");
			m.Say("lastname", u"\u201cH\u00fcter\u201d");
			m.Say("lasttext", u"Find Davel\u2019s horn.\n");

			// The map: he has seen what is around the middle, and one cell is turned and mirrored.
			const u32 picture = m.Picture(310, 160);
			m.Put<u32>(WORLD + 0x6c, picture);
			m.Put(p.map_origin, std::array{20.0f, 25.0f});
			m.Put(p.map_width, std::array<s32, 2>{WIDTH, HEIGHT});
			for (int y = 0; y < HEIGHT; y++)
			{
				for (int x = 0; x < WIDTH; x++)
				{
					const int away = std::max(std::abs(x - 30), std::abs(y - 20));
					m.Put<u8>(CellAt(x, y), static_cast<u8>((x + y) % 31));
					m.Put<u8>(CellAt(x, y) + 1, static_cast<u8>(std::clamp(15 - away * 2, 0, 15) << 4 | y % 16));
				}
			}
			const u32 crystal = m.Picture(32, 32), stairs = m.Picture(32, 32);
			std::map<std::string, u32> signs;
			for (const char* name : {"crystal.tex", "portal.tex", "flatdown.tex", "flatleft.tex", "flatrght.tex", "laddup.tex", "ladddown.tex"})
				signs[name] = name == std::string("crystal.tex") ? crystal : m.Picture(32, 32);
			signs["flatup.tex"] = stairs;
			m.File("mapicons.lmp", signs);
			const auto sign = [&](u32 number, float x, float y, u32 at) {
				m.Put(p.signs + number * 28, std::array{x, y});
				m.Put(p.signs + number * 28 + 8, at);
			};
			sign(0, 1230, -540, crystal);
			sign(1, 1200, 240, stairs); // seven cells away
			sign(2, -1200, 0, crystal); // where he has not been
			sign(3, 1200, -600, picture); // none of the game's signs
			m.Put<u32>(p.sign_count, 4);

			// What the game takes its gauges off its screen by.
			m.Put(p.left, std::array<s32, 4>{12, 478, 167, 323});
			m.Put(p.windows, std::array{320.0f, p.window_height, 120.0f, 100.0f, 0.0f, 0.0f});
			return m;
		}

		std::vector<Picture> Taken(const std::vector<u8>& memory, Parts wanted, Parts expected) const
		{
			std::vector<Snapshot> shots = TexturesInMemory(GAME, wanted);
			CaptureMain(shots, memory);
			Collector collector;
			EXPECT_EQ(PublishTextures(shots, collector.Sink()), expected);
			return collector.pictures;
		}
	};

	INSTANTIATE_TEST_SUITE_P(Discs, ChampionsOfNorrath, testing::Values(&US, &EUROPE, &SPAIN),
		[](const auto& info) { return info.param == &US ? "US" : info.param == &EUROPE ? "Europe" : "Spain"; });

	std::string TextOf(const Picture& picture, u32 row)
	{
		std::string text;
		for (int i = 0; i < picture.width / 2; i++)
		{
			const u32* pair = &picture.pixels[row * picture.width + i * 2];
			const u32 value = pair[0] << 16 | (pair[1] & 0xffff);
			text.append(reinterpret_cast<const char*>(&value), 4);
		}
		return text.substr(0, text.find('\0'));
	}

	u32 At(const Picture& picture, int x, int y) { return picture.pixels[y * picture.width + x]; }
} // namespace

TEST_P(ChampionsOfNorrath, ReadsWhatHeHas)
{
	const Frame f = Playing().Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 41);
	EXPECT_EQ(f[Capacity], 80);
	EXPECT_EQ(f[Magic], 12);
	EXPECT_EQ(f[MagicCap], 25);
	EXPECT_EQ(f[Level], 4);
	EXPECT_EQ(f[Learning], 1);
	EXPECT_EQ(f[Experience], 50) << "of the level before, until he has chosen";
	EXPECT_EQ(f[ExperienceCap], 500);
	EXPECT_EQ(f[Money], 1234567);
	EXPECT_EQ(f[Burden], 603);
	EXPECT_EQ(f[BurdenCap], 95);
	EXPECT_EQ(f[HealthPotions], 11);
	EXPECT_EQ(f[ManaPotions], 3);
	EXPECT_EQ(f[Reserve], 77);
	EXPECT_EQ(f[Quests], 2);
	EXPECT_EQ(f[Points], 37 | 61 << 16);
	EXPECT_EQ(f[Points + 1], 1 | 46 << 24);
	EXPECT_EQ(f[Points + SNOW_BUTTONS_AT], 1 | 0 << 8 | 8 << 16 | 1 << 24);
	EXPECT_EQ(f[Scene], 42 << 15 | 60);

	GuestMemory m = Playing();
	m.Put<u32>(WORN + 8 * 4, 0);
	m.Put<u32>(WORN + 3 * 4, 0);
	m.Put<u8>(HERO + 0x58, 4);
	const Frame without = m.Read(GAME);
	EXPECT_EQ(without[Reserve], -1);
	EXPECT_EQ(without[Scene], 42 << 15);
	EXPECT_EQ(without[Learning], 0);
	EXPECT_EQ(without[Experience], 0);
	EXPECT_NE(without[Words], f[Words]);
	m.Put<s32>(p.needed + 4 * 4, 99999999);
	EXPECT_EQ(m.Read(GAME)[ExperienceCap], 0) << "the last level";
	m.Put<s32>(p.needed + 4 * 4, 300);
	EXPECT_EQ(m.Read(GAME)[ExperienceCap], 0) << "less than for the level before";
	m.Put<s32>(p.needed + 4 * 4, 1600);
	m.Put<s32>(HERO + 0x5c, 5000);
	EXPECT_EQ(m.Read(GAME)[Experience], 700) << "more than he needs";
	m.Put<s16>(HERO + 0x55d8 + 0x20, 62);
	EXPECT_EQ(m.Read(GAME)[Points], 61 << 16) << "a skill that there is not";
	m.Put<char>(HERO, 'H');
	EXPECT_NE(m.Read(GAME)[Words], without[Words]);
	m.Put<u32>(WORN, 0);
	EXPECT_EQ(m.Read(GAME)[Scene], 0);
	m.Put<u32>(WORN + 2 * 4, WEAPONS);
	EXPECT_EQ(m.Read(GAME)[Scene], 42 << 15) << "in both hands";
	// What he wears is in one of his lists, or it is not his.
	const u32 behind = WEAPONS + 3 * 0x1208, inside = WEAPONS + 0x1200;
	m.Put<u16>(behind + 4, 5);
	for (const u32 at : {behind, inside, WEAPONS + 0x48 + 8, WEAPONS - 0x48})
	{
		m.Put<u32>(WORN + 8 * 4, at);
		EXPECT_EQ(m.Read(GAME)[Reserve], -1) << std::hex << at;
	}
	m.Put(p.controls, std::array<u32, 2>{8, 0x100});
	m.Put(HERO + 0x5c1c, std::array<s8, 2>{-1, 100});
	EXPECT_EQ(m.Read(GAME)[Points + SNOW_BUTTONS_AT], 0 | 10 << 8 | 8 << 16 | 12 << 24) << "other buttons, and one that the game does not know";
}

TEST_P(ChampionsOfNorrath, FindsThePictureOfAWeaponAsTheGameDoes)
{
	Norrath m = Playing();
	const auto scene = [&](u32 number, u16 pictured) {
		// The first of the two pictures of swords gets this number.
		u32 list, swords;
		std::memcpy(&list, &m.Bytes()[p.picture_list], 4);
		std::memcpy(&swords, &m.Bytes()[list + 12], 4);
		m.Put<u16>(swords, pictured);
		m.Put<u32>(WORN, WEAPONS + number * 0x48);
		return m.Read(GAME)[Scene] >> 15;
	};
	const u32 plain = m.Carry(WEAPONS, "sword", 0, 0, "", 1, 0), first = 2;
	m.Put<s8>(p.prefixes + 255 * 40 + 6, 4);
	m.Put<s8>(p.prefixes + 255 * 40 + 8, 5);
	EXPECT_EQ(scene(first, 11), 40);
	m.Put<u64>(plain + 8, 0x800000);
	EXPECT_EQ(scene(first, 11), 40) << "no prefix, even with a colour";
	m.Put<u64>(plain + 8, 0);
	EXPECT_EQ(scene(first, 12), 0) << "there is none";
	m.Put<u8>(plain + 0x20, 9);
	m.Put<s8>(p.prefixes + 9 * 40 + 6, 14);
	m.Put<s8>(p.prefixes + 9 * 40 + 8, 3);
	EXPECT_EQ(scene(first, 114), 40) << "the look of what it is made of";
	m.Put<s8>(p.prefixes + 9 * 40 + 6, 0);
	EXPECT_EQ(scene(first, 11), 40) << "and it has none";
	m.Put<u64>(plain + 8, 0x800000 | 2 << 11);
	EXPECT_EQ(scene(first, 33), 40);
	m.Put<u64>(plain + 8, u64(1) << 34);
	EXPECT_EQ(scene(first, 1), 40) << "it has only one";
	u32 kind;
	std::memcpy(&kind, &m.Bytes()[plain], 4);
	m.Put<u8>(kind + 0x1e, 4);
	m.Put<u64>(plain + 8, 0);
	m.Put<s8>(p.prefixes + 9 * 40 + 6, 14);
	EXPECT_EQ(scene(first, 11), 40) << "a bow has it only when it says so";

	// A wild number of pictures, with the right one far behind.
	u32 list, swords;
	std::memcpy(&list, &m.Bytes()[p.picture_list], 4);
	std::memcpy(&swords, &m.Bytes()[list + 12], 4);
	m.Put<u32>(list + 20, 0xffffffff);
	m.Put<u16>(swords + 600 * 10, 11);
	m.Put<u16>(swords + 600 * 10 + 2, 40);
	EXPECT_EQ(scene(first, 7), 0);
}

TEST_P(ChampionsOfNorrath, HasNoPageOutsideOfPlay)
{
	const Norrath& good = Playing();
	for (const u32 word : {p.no_picture, p.shop, p.loading, FIGURE + 0x530})
		ExpectRejected<u32>(good, GAME, word, 1, "a menu, a shop, loading, or he is dead");
	for (const u32 byte : {p.no_gauges, p.scene, p.loading_screen, p.online})
		ExpectRejected<u8>(good, GAME, byte, 1, "a scene, the title or a game with others");
	ExpectRejected<u32>(good, GAME, p.players, 0, "nobody plays");
	ExpectRejected<u32>(good, GAME, p.players, 2, "two players share the screen");
	ExpectRejected<u32>(good, GAME, CAMERA + 0x34, 0, "the camera of the title");
	ExpectRejected<u8>(good, GAME, HERO + 0x58, 0, "no level");
	ExpectRejected<u8>(good, GAME, HERO + 0x58, 5, "a level that he has not reached");
	ExpectRejected<u8>(good, GAME, HERO + 0x59, 101, "a level that there is not");
	for (const u32 value : {0xacu, 0xb0u, 0xc4u, 0xc8u, 0x134u, 0x138u})
	{
		ExpectRejected(good, GAME, HERO + value, NOT_A_NUMBER, "no number");
		ExpectRejected(good, GAME, HERO + value, -1.0f, "less than nothing");
		ExpectRejected(good, GAME, HERO + value, 1e9f, "too much");
	}
	GuestMemory missing = good;
	missing.Put<u32>(p.camera, 0);
	missing.Put<u32>(0x34, 1);
	EXPECT_EQ(missing.Read(GAME)[Valid], 0);
	missing = good;
	missing.Put<u32>(p.world, 0);
	std::memcpy(&missing.Bytes()[0x6c], &good.Bytes()[WORLD + 0x6c], 4);
	Taken(missing.Bytes(), MAP_PART, 0);
	EXPECT_EQ(Sample(GAME, good.Bytes(), true), Frame{}) << "in hardcore mode";
}

TEST_P(ChampionsOfNorrath, WildPointersGiveNoGauges)
{
	const Norrath& good = Playing();
	for (const u32 wild : {0u, 3u, 0x1ffffffu, 0x1fffffcu, 0x2000000u, 0x80000000u, 0xffffffffu})
	{
		for (const u32 pointer : {p.world, p.camera, HERO + 0x5570})
			ExpectRejected(good, GAME, pointer, wild, "nothing is there");
		// Without these there is less on the page.
		u32 list, kind;
		std::memcpy(&list, &good.Bytes()[p.picture_list], 4);
		std::memcpy(&kind, &good.Bytes()[WEAPONS], 4);
		for (const u32 pointer : {WORN, WORN + 12, WORN + 32, WEAPONS, ARMOUR, REST, REST + 0x48, kind, p.picture_list, list, list + 4, list + 12, p.models,
				 p.potions, p.files + 0x10, WORLD + 0x6c, p.signs + 8, p.texts, p.prefixes + 280, p.suffixes + 40})
		{
			GuestMemory m = good;
			m.Put(pointer, wild);
			EXPECT_EQ(m.Read(GAME)[Valid], 1) << std::hex << pointer << " " << wild;
			std::vector<Snapshot> shots = TexturesInMemory(GAME, ~DISC_PART);
			CaptureMain(shots, m.Bytes());
			PublishTextures(shots, Collector().Sink());
		}
	}
}

TEST_P(ChampionsOfNorrath, NeverFollowsANullPointerIntoLowMemory)
{
	Norrath m = Playing();
	u32 list;
	std::memcpy(&list, &m.Bytes()[p.picture_list], 4);
	std::memcpy(&m.Bytes()[0], &m.Bytes()[list], 24);
	m.Put<u32>(p.picture_list, 0);
	EXPECT_EQ(m.Read(GAME)[Scene], 0);
	m.Put<u32>(p.picture_list, list);

	// An empty hand must not acquire a picture or name from the word at address zero.
	m.Put<u32>(WORN, 0);
	const s32 words = m.Read(GAME)[Words];
	std::memcpy(&m.Bytes()[0], &m.Bytes()[WEAPONS], 0x48);
	EXPECT_EQ(m.Read(GAME)[Scene], 60);
	EXPECT_EQ(m.Read(GAME)[Words], words);
	m.Put<u8>(HERO + 16, 1);
	EXPECT_EQ(m.Read(GAME)[Words], words);
	EXPECT_TRUE(TextOf(Taken(m.Bytes(), WORDS_PART, WORDS_PART)[0], 2).empty());

	m.Put<u32>(ARMOUR, 0);
	m.Put<u32>(0, m.Text("tower"));
	EXPECT_TRUE(TextOf(Taken(m.Bytes(), WORDS_PART, WORDS_PART)[0], 3).empty());
	m.Put<u32>(REST, 0);
	m.Put<u32>(0, m.Text("blue2"));
	EXPECT_EQ(m.Read(GAME)[ManaPotions], 3);
}

TEST_P(ChampionsOfNorrath, StaysInItsListsWhenACountIsWild)
{
	const Frame before = Playing().Read(GAME);
	for (const u32 count : {0x1210u, 0x7fffffffu, 0xffffffffu})
	{
		GuestMemory m = Playing();
		for (const u32 at : {REST + 0x1200, HERO + 0x5568, p.picture_names, p.file_count, p.sign_count})
			m.Put(at, count);
		const Frame f = m.Read(GAME);
		EXPECT_EQ(f[HealthPotions], before[HealthPotions]);
		EXPECT_EQ(f[Nearby], before[Nearby]);
		EXPECT_EQ(f[Quests], 64);
		std::vector<Snapshot> shots = TexturesInMemory(GAME, ~DISC_PART);
		CaptureMain(shots, m.Bytes());
		PublishTextures(shots, Collector().Sink());
	}
}

TEST_P(ChampionsOfNorrath, FindsHimOnTheMap)
{
	const Frame f = Playing().Read(GAME);
	EXPECT_EQ(f[East], 3000);
	EXPECT_EQ(f[North], 2000);
	EXPECT_EQ(f[Facing], 0);
	EXPECT_EQ(f[View], 45);
	EXPECT_GT(f[Uncovered], 1);
	ASSERT_EQ(f[Nearby], 2) << "one is where he has not been, and one is no sign of the game's";
	const s32 crystal = f[Points + SNOW_MARKS_AT], stairs = f[Points + SNOW_MARKS_AT + 1];
	EXPECT_EQ(crystal, static_cast<s32>(0u << 28 | 15 << 24 | 484 << 12 | 328));
	EXPECT_EQ(stairs, static_cast<s32>(2u << 28 | 1 << 24 | 480 << 12 | 432));
	{
		// A sign beyond the edge, and more of them than there is room for.
		GuestMemory other = Playing();
		other.Put(p.signs + 28, std::array{5000.0f, -600.0f});
		other.Put<u8>(CellAt(61, 20) + 1, 0xf0);
		EXPECT_EQ(other.Read(GAME)[Nearby], 1);
		other.Put(p.signs + 28, std::array{1200.0f, 3120.0f});
		other.Put<u8>(CellAt(30, 51) + 1, 0xf0);
		EXPECT_EQ(other.Read(GAME)[Nearby], 1);
		u32 picture;
		std::memcpy(&picture, &other.Bytes()[p.signs + 8], 4);
		for (u32 i = 0; i < 100; i++)
		{
			other.Put(p.signs + i * 28, std::array{1200.0f, -600.0f});
			other.Put(p.signs + i * 28 + 8, picture);
		}
		other.Put<u32>(p.sign_count, 100);
		EXPECT_EQ(other.Read(GAME)[Nearby], static_cast<s32>(SNOW_MARKS));
	}

	GuestMemory m = Playing();
	m.Put(FIGURE + 0x10, std::array{9000.0f, -9000.0f});
	EXPECT_EQ(m.Read(GAME)[East], WIDTH * 100) << "he stays at the edge";
	EXPECT_EQ(m.Read(GAME)[North], 0);
	m = Playing();
	m.Put<u8>(CellAt(59, 48) + 1, 0x10);
	EXPECT_EQ(m.Read(GAME)[Uncovered], f[Uncovered] + 1);
	m.Put<u8>(CellAt(59, 48), 0xff);
	EXPECT_EQ(m.Read(GAME)[Uncovered], f[Uncovered] + 1);
	m = Playing();
	m.Put(FIGURE + 0x14, 9000.0f);
	EXPECT_EQ(m.Read(GAME)[North], HEIGHT * 100);
	m = Playing();
	m.Put(p.map_width, std::array<s32, 2>{WIDTH + 1, HEIGHT});
	m.Put<u8>(CellAt(WIDTH, 0) + 1, 0x20);
	EXPECT_EQ(m.Read(GAME)[Uncovered], f[Uncovered] + 2) << "also in the last column of an odd map";
	for (int y = 0; y < HEIGHT; y++)
	{
		for (int x = 0; x <= WIDTH; x++)
			m.Put<u8>(CellAt(x, y) + 1, 0);
	}
	EXPECT_EQ(m.Read(GAME)[Uncovered], 1) << "a map that he knows nothing of";

	// An area without a map, and one whose numbers cannot be right.
	const auto expect_none = [&](u32 address, auto value) {
		GuestMemory other = Playing();
		other.Put(address, value);
		EXPECT_EQ(other.Read(GAME)[Valid], 1);
		EXPECT_EQ(other.Read(GAME)[Uncovered], 0) << std::hex << address;
		EXPECT_EQ(other.Read(GAME)[Nearby], 0);
	};
	expect_none(WORLD + 0x6c, 0u);
	expect_none(p.map_width, 0);
	expect_none(p.map_width, 217);
	expect_none(p.map_height, -1);
	expect_none(p.map_height, 217);
	expect_none(p.map_origin, NOT_A_NUMBER);
	expect_none(p.map_origin + 4, NOT_A_NUMBER);
	expect_none(FIGURE + 0x10, NOT_A_NUMBER);
	expect_none(FIGURE + 0x14, 1e9f);
}

TEST_P(ChampionsOfNorrath, DrawsWhatHeHasSeenOfTheMap)
{
	Norrath m = Playing();
	// The piece in the 5th column and the 4th row lies on its side, mirrored after that.
	m.Put<u8>(CellAt(30, 20), 5 | 0x20 | 0x80);
	m.Put<u8>(CellAt(30, 20) + 1, 4 | 0xf0);
	for (const auto& [x, y] : {std::pair(29, 20), {31, 20}, {30, 19}, {30, 21}, {29, 19}, {31, 21}, {29, 21}, {31, 19}})
		m.Put<u8>(CellAt(x, y) + 1, 0xf0);
	const std::vector<Picture> pictures = Taken(m.Bytes(), MAP_PART, MAP_PART);
	ASSERT_EQ(pictures.size(), 2u);
	const Picture& map = pictures[0];
	EXPECT_EQ(map.name, "map");
	EXPECT_EQ(pictures[1].name, "map at");
	std::array<s32, 5> place;
	for (u32 i = 0; i < 5; i++)
		place[i] = static_cast<s32>(pictures[1].pixels[i * 2] << 16 | (pictures[1].pixels[i * 2 + 1] & 0xffff));
	EXPECT_EQ(place, (std::array<s32, 5>{m.Read(GAME)[Area], 800, 0, 4000, 4000}));
	EXPECT_EQ(map.width, 400);
	EXPECT_EQ(map.height, 400);
	for (int y = 0; y < 10; y++)
	{
		for (int x = 0; x < 10; x++)
		{
			const u32 colour = ArgbColour(IndexAt(50 + y, 40 + (9 - x), 4));
			const u32 expected = std::min(255u, (colour >> 24) * 6) << 24 | (colour & 0xffffff);
			ASSERT_EQ(At(map, (30 - 8) * 10 + x, 399 - (20 * 10 + y)), expected) << x << "," << y;
		}
	}
	EXPECT_EQ(At(map, 5, 5) >> 24, 0u) << "he has not been there";
	// A missing column or row in the atlas leaves the cell empty.
	m.Put<u8>(CellAt(30, 20), 31);
	EXPECT_EQ(At(Taken(m.Bytes(), MAP_PART, MAP_PART)[0], 220, 199), 0u);
	m.Put<u32>(WORLD + 0x6c, m.Picture(310, 32));
	m.Put<u8>(CellAt(30, 20), 5);
	EXPECT_EQ(At(Taken(m.Bytes(), MAP_PART, MAP_PART)[0], 220, 199), 0u);
	m.Put<u32>(WORLD + 0x6c, m.Picture(310, 160));
	m.Put<u8>(CellAt(30, 20), 5 | 0x40);
	EXPECT_EQ(At(Taken(m.Bytes(), MAP_PART, MAP_PART)[0], (30 - 8) * 10 + 3, 399 - (20 * 10 + 1)) & 0xffffff,
		ArgbColour(IndexAt(50 + 3, 40 + (9 - 1), 4)) & 0xffffff)
	    << "another one upside down";

	// Before he has seen anything, and a large map in half the size.
	for (int y = 0; y < HEIGHT; y++)
	{
		for (int x = 0; x < WIDTH; x++)
			m.Put<u8>(CellAt(x, y) + 1, 0);
	}
	EXPECT_EQ(Taken(m.Bytes(), MAP_PART, MAP_PART)[0].width, 640);
	m.Put(p.map_width, std::array<s32, 2>{216, 216});
	m.Put<u8>(CellAt(0, 0) + 1, 0xf0);
	m.Put<u8>(CellAt(215, 215) + 1, 0xf0);
	const Picture large = Taken(m.Bytes(), MAP_PART, MAP_PART)[0];
	EXPECT_EQ(large.width, 216 * 5);
	EXPECT_EQ(large.height, 216 * 5);
	m.Put<u32>(WORLD + 0x6c, WORLD);
	Taken(m.Bytes(), MAP_PART, 0);
}

TEST_P(ChampionsOfNorrath, SaysWhatThingsAreCalled)
{
	Norrath m = Playing();
	const std::vector<Picture> pictures = Taken(m.Bytes(), WORDS_PART, WORDS_PART);
	ASSERT_EQ(pictures.size(), 1u);
	EXPECT_EQ(pictures[0].name, "words");
	ASSERT_EQ(pictures[0].height, static_cast<int>(SNOW_LINES));
	const std::array<std::string, 9> expected = {
		"Gerwyn", "The Cave", "Long Sword", "Ancient Tower Shield of Fire", "\"H\xfcter\"", "Find Davel's horn.\n", "The Well", "Look into it.", ""};
	for (u32 row = 0; row < expected.size(); row++)
		EXPECT_EQ(TextOf(pictures[0], row), expected[row]);

	// The page asks for them again when one of them is another.
	const s32 before = m.Read(GAME)[Words];
	for (const u32 at : {HERO + 2, p.area, ARMOUR + 0x20, ARMOUR + 0x21, HERO + 0x4568, HERO + 0x45c8})
	{
		GuestMemory other = m;
		other.Put<char>(at, 1);
		EXPECT_NE(other.Read(GAME)[Words], before) << std::hex << at;
	}

	// In another language the words stand in another order.
	m.Put<u8>(p.language, 1);
	EXPECT_EQ(TextOf(Taken(m.Bytes(), WORDS_PART, WORDS_PART)[0], 3), "Tower Shield");
	// A text longer than there is room for ends with a zero all the same.
	m.Say("longname", std::u16string(900, u'x'));
	for (u32 i = 0; i < 9; i++)
		m.Put<char>(HERO + 0x45a8 + i, "longname\0"[i]);
	EXPECT_EQ(TextOf(Taken(m.Bytes(), WORDS_PART, WORDS_PART)[0], 4), std::string(199, 'x'));
}

TEST_P(ChampionsOfNorrath, TakesItsDisplayFromTheLoadedFiles)
{
	Norrath m = Playing();
	std::map<std::string, u32> hud, icons, menus;
	GSLocalMemory gs;
	const int upload = m.Picture(64, 64, 8, true, UploadPixels(gs, 128, 64, 8), 64, 32);
	for (const char* name : {"bar_red00.tex", "bar_green00.tex", "bar_blue00.tex", "spellbook.tex", "menulong.tex", "gold03.tex"})
		hud[name] = m.Picture(24, 16, 8);
	hud["hud_statusbar00.tex"] = upload;
	for (const char* name : {"counthealth.tex", "countmana.tex", "countarrows.tex", "levelup.tex"})
		icons[name] = m.Picture(28, 28);
	for (const char* name : {"tilecenter.tex", "tiletopleft.tex", "tiletop.tex", "tileleft.tex"})
		menus[name] = m.Picture(32, 32);
	m.File("hud.lmp", hud);
	m.File("icons.lmp", icons);
	m.File("interfac.lmp", menus);
	const std::vector<Picture> pictures = Taken(m.Bytes(), DISPLAY_PART, DISPLAY_PART);
	EXPECT_EQ(pictures.size(), 19u);
	const auto find = [&](std::string_view name) { return *std::ranges::find(pictures, name, &Picture::name); };
	ExpectMadeUpPicture(find("crystal"), 32, 32, 4);
	// The two halves of the others are the lines of two fields.
	for (const auto& [name, width, height, depth] : {std::tuple("frame", 64, 64, 8), {"red", 24, 16, 8}, {"health", 28, 28, 4}})
	{
		const Picture picture = find(name);
		ASSERT_EQ(picture.width, width);
		ASSERT_EQ(picture.height, height);
		for (int y = 0; y < height; y++)
		{
			for (int x = 0; x < width; x++)
				ASSERT_EQ(At(picture, x, y), ArgbColour(IndexAt(x, y % 2 * height / 2 + y / 2, depth))) << name << " " << x << "," << y;
		}
	}

	// One that is missing does not keep the others away, and the part is asked for again.
	m.Put<u16>(upload, 0);
	EXPECT_EQ(Taken(m.Bytes(), DISPLAY_PART, 0).size(), 18u);
}

TEST_P(ChampionsOfNorrath, LaysOutTheLettersOfItsFont)
{
	Norrath m = Playing();
	const u32 picture = m.Picture(64, 40, 8), glyphs = m.next, font = glyphs + 0x40;
	m.next += 0x80;
	m.Put(glyphs, std::array<s16, 24>{'A', 3, 12, 4, 20, 6, 10, -1, 0x7b, 20, 40, 10, 30, 0, 21, -1, 0x2019, 0, 5, 0, 5, 0, 5, -1});
	m.Put<u16>(font, 3);
	m.Put<u32>(font + 8, glyphs);
	m.Put<u32>(font + 0x10, picture);
	m.File(GAME == US.game ? "font.lmp" : "pfont.lmp", {{"gamefonta.fnt", font}});
	const std::vector<Picture> pictures = Taken(m.Bytes(), LETTERS_PART, LETTERS_PART);
	ASSERT_EQ(pictures.size(), 2u);
	EXPECT_EQ(pictures[0].name, "circle");
	EXPECT_EQ(pictures[0].width, 20);
	EXPECT_EQ(pictures[0].height, 20);
	const Picture& letters = pictures[1];
	EXPECT_EQ(letters.name, "letters");
	EXPECT_EQ(letters.width, 512);
	EXPECT_EQ(letters.height, 504);
	// "A" is the 34th character from the blank on. A letter keeps its form and loses its colour.
	const int left = 1 * 32, top = 2 * 36;
	for (int y = 0; y < 16; y++)
	{
		for (int x = 0; x < 9; x++)
		{
			const int row = 4 + y;
			const u32 colour = ArgbColour(IndexAt(3 + x, row % 2 * 20 + row / 2, 8));
			ASSERT_EQ(At(letters, left + x, top + 6 + y), (colour >> 24) * (colour >> 8 & 255) / 255 << 24 | 0xffffff) << x << "," << y;
		}
	}
	EXPECT_EQ(At(letters, left + 9, top + 10) >> 24, 0u);
	EXPECT_EQ(At(letters, left + 4, top + 5) >> 24, 0u);
}

TEST_P(ChampionsOfNorrath, PutsTheIconsOfItsSkillsIntoOnePicture)
{
	Norrath m = Playing();
	// Two of the names are of skills that the game has icons for.
	std::map<std::string, u32> icons;
	for (const char* name : {"blank", "wizardbeam", "diseasebolt", "diseaseshield", "diseasetrail", "firestorm", "fireflares", "blessed", "raiseskeleton",
			 "lightningweapons", "heatweapons", "coldweapons", "undeadshield", "holybolt", "hammerofwrath", "coneoffire", "blindinglight", "repulseundead",
			 "dismissundead", "shockoffrost", "root", "criticalhit", "bash", "charge", "engulfingdarkness", "shock", "groundpound", "convertenemy",
			 "convertundead", "cycloneattack", "harmtouch", "heatarrow", "coldarrow", "poisonarrow", "multishot", "explodingarrow", "minorhealing",
			 "ancestralcall", "holyshield", "healing", "coneoffrost", "shockoffire", "froststorm", "lifetap"})
		icons[std::string("ic") + name + ".tex"] = m.Picture(32, 32);
	const u32 shock = m.Picture(32, 32, 8);
	icons["icshock.tex"] = shock;
	m.File("icons.lmp", icons);
	const std::vector<Picture> pictures = Taken(m.Bytes(), SKILLS_PART, SKILLS_PART);
	ASSERT_EQ(pictures.size(), 1u);
	EXPECT_EQ(pictures[0].name, "skills");
	EXPECT_EQ(pictures[0].width, 256);
	EXPECT_EQ(pictures[0].height, 256);
	EXPECT_EQ(At(pictures[0], 37 % 8 * 32 + 3, 37 / 8 * 32 + 1), ArgbColour(IndexAt(3, 16, 8)));
	EXPECT_EQ(At(pictures[0], 36 % 8 * 32 + 3, 36 / 8 * 32 + 1), ArgbColour(IndexAt(3, 16, 4)));
	m.Put<u32>(shock + 0x10, 0);
	Taken(m.Bytes(), SKILLS_PART, 0);
}

TEST_P(ChampionsOfNorrath, TakesWhatHeHasInHisHandsFromTheDisc)
{
	// The file is a list of pictures, each at the start of a sector, with pointers from there on.
	Norrath m = Playing();
	const u32 at = m.Picture(24, 32, 8);
	m.Put<u32>(at + 0x10, 0x80);
	const std::vector<u8> picture(m.Bytes().begin() + at, m.Bytes().begin() + at + 0x1000);
	std::vector<u8> disc(2048 * 300);
	const auto entry = [&](u32 sector, u32 position, std::string_view name, u32 first, u32 size) {
		u8* e = &disc[sector * 2048 + position];
		e[0] = 80;
		std::memcpy(e + 2, &first, 4);
		std::memcpy(e + 10, &size, 4);
		e[32] = static_cast<u8>(name.size());
		std::memcpy(e + 33, name.data(), name.size());
	};
	std::memcpy(&disc[16 * 2048 + 1], "CD001", 5);
	entry(16, 156, "", 20, 2048);
	entry(20, 0, "BG", 21, 2048);
	entry(21, 0, "DATA", 22, 2048);
	entry(22, 0, "PICCACHE.DAT;1", 100, 100 * 2048);
	std::ranges::copy(picture, disc.begin() + (100 + 42) * 2048);
	std::ranges::copy(picture, disc.begin() + (100 + 60) * 2048);
	const auto read = [&](u32 sector, std::span<u8> dest) {
		if (sector * size_t(2048) + dest.size() > disc.size())
			return false;
		std::copy_n(disc.begin() + sector * 2048, dest.size(), dest.begin());
		return true;
	};
	Collector collector;
	EXPECT_TRUE(PublishDisc(GAME, read, collector.Sink(), 42 << 15 | 60));
	ASSERT_EQ(collector.pictures.size(), 2u);
	EXPECT_EQ(collector.pictures[0].name, "weapon");
	EXPECT_EQ(collector.pictures[1].name, "other");
	EXPECT_EQ(At(collector.pictures[1], 5, 1), ArgbColour(IndexAt(5, 16, 8)));

	Collector none;
	EXPECT_TRUE(PublishDisc(GAME, read, none.Sink(), 0)) << "his hands are empty";
	EXPECT_TRUE(PublishDisc(GAME, read, none.Sink(), 95 << 15)) << "not in the file";
	EXPECT_FALSE(PublishDisc(GAME, read, none.Sink(), 50)) << "no picture";
	EXPECT_TRUE(none.pictures.empty());
	disc[22 * 2048 + 33] = 'X';
	EXPECT_FALSE(PublishDisc(GAME, read, none.Sink(), 60));
	EXPECT_TRUE(PublishDisc(GAME, read, none.Sink(), 0)) << "the file is not looked for";
}

TEST_P(ChampionsOfNorrath, TakesItsGaugesOffTheGamesScreen)
{
	const std::vector<u8> before = Playing().Bytes();
	std::vector<u8> memory = before;
	OwnDisplay display;
	const u32 gauges = Bit(Item::Health) | Bit(Item::Magic) | Bit(Item::Rank);
	EXPECT_FALSE(display.Update(GAME, memory, Bit(Item::Health), false)) << "they go together";
	EXPECT_FALSE(display.Update(GAME, memory, ~0u, true)) << "in hardcore mode";
	EXPECT_TRUE(display.Update(GAME, memory, gauges, false));
	Norrath expected = Playing();
	expected.Put<s32>(p.left, 1000);
	EXPECT_TRUE(memory == expected.Bytes());
	EXPECT_TRUE(display.Update(GAME, memory, Bit(Item::Map), false));
	expected = Playing();
	expected.Put(p.windows, std::array{0.0f, 0.0f, 0.0f, 0.0f});
	EXPECT_TRUE(memory == expected.Bytes());

	// A state that was saved like this.
	OwnDisplay loaded = AfterLoading();
	EXPECT_TRUE(loaded.Update(GAME, memory, 0, false));
	EXPECT_TRUE(memory == before);

	// Another version of the program.
	Norrath other = Playing();
	other.Put(p.windows, 300.0f);
	EXPECT_FALSE(OwnDisplay().Update(GAME, other.Bytes(), ~0u, false));
	ExpectTheReaderDoesNotNotice(GAME, before);
}

TEST_P(ChampionsOfNorrath, RejectsTheOtherPrograms)
{
	Norrath m = Playing();
	for (const auto other : {US.game, EUROPE.game, SPAIN.game})
	{
		if (other == GAME)
			continue;
		EXPECT_EQ(m.Read(other)[Valid], 0);
		EXPECT_FALSE(OwnDisplay().Update(other, m.Bytes(), ~0u, false));
	}

	m.Put(p.windows + 4, p.window_height == 224 ? 256.0f : 224.0f);
	EXPECT_FALSE(OwnDisplay().Update(GAME, m.Bytes(), ~0u, false));
}

TEST(ChampionsOfNorrathDiscs, KnowsItsDiscs)
{
	EXPECT_EQ(Identify("SLUS-20565", 0x90E66BC5), US.game);
	EXPECT_EQ(Identify("SLUS-20565", 0xB0C64BE5), US.game);
	EXPECT_EQ(Identify("SLUS-20565", 0), Game::None);
	EXPECT_EQ(Identify("SLES-52325", 0x75D86958), EUROPE.game);
	EXPECT_EQ(Identify("SLES-52373", 0xD18EF711), SPAIN.game);
	EXPECT_EQ(Identify("SLES-52325", 0xD18EF711), Game::None);
	EXPECT_EQ(Identify("SLES-52373", 0x75D86958), Game::None);
}

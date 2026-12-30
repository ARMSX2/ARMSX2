// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The panels of Baldur's Gate: Dark Alliance and of Dark Alliance II.

#include "panels/DarkAlliance/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"
#include "SnowblindTestSupport.h"

#include <functional>

using namespace GamePanelTest;

namespace
{
	/// Where the two programs have the same things.
	struct Places
	{
		Game game;
		Snowblind::Engine engine;
		u32 world, area, players, no_gauges;
		std::array<u32, 4> busy;
		u32 hero, weight, things, thing_size, figure;
		u32 needed, potions, quests, spells, spell_size;
		u32 icons, icon_count, font;
		u32 middle, seen, turn, signs, sign_count;
		int side;
		float scale;
		u32 gauges, gauges_shown, gauges_hidden, count_shown, map, map_shown, map_hidden;
	};

	constexpr Places ONE{Game::DarkAlliance, {0x444e00, 0x322fbc, Snowblind::Listing::Names, 0x44bea0, 0x1000}, 0x322ec4, 0x2b0f18, 0x32342c, 0x323928,
		{0x322ed0, 0x322ee4, 0x322fb0, 0x322ed8}, 0x297960, 0x124, 0x138, 16, 0x3368, 0x232c98, 0x29f440, 0x299cb8, 0x33b8, 0x50, 0x2a4d38, 24, 0x32464c, 0x324a60,
		0x2aae10, 0x322f1e, 0x5dcb50, 0x324a80, 33, 0.12f, 0x17c9fc, 0x14400024, 0x1000017d, 0x02a0202d, 0x184f2c, 0x1440050b, 0x1000050b};
	constexpr Places TWO{Game::DarkAlliance2, {0x42b520, 0x3603cc, Snowblind::Listing::Names, 0x65f0d0, 0x1000}, 0x3601b0, 0x38b510, 0x3612ac, 0x360230,
		{0x3601c0, 0x3601d8, 0x362058, 0x3601c8}, 0x55ff88, 0x164, 0x188, 24, 0x57b8, 0x313920, 0x316440, 0x56c7c8, 0x6058, 0x58, 0x40cf98, 86, 0x35f58c, 0x361f20,
		0x40c5f0, 0x361fa0, 0x40c180, 0x361f8c, 23, 0.08325f, 0x21fc80, 0x14400029, 0x100001a9, 0x27a50020, 0x21cb88, 0x14400686, 0x10000686};

	constexpr u32 WORLD = 0x00900000, FIGURE = 0x00902000;
	constexpr int WIDTH = 200, HEIGHT = 158; // of the map, in pixels
	constexpr Parts MAP_PART = DISC_PART << 1, WORDS_PART = DISC_PART << 2, DISPLAY_PART = DISC_PART << 3, LETTERS_PART = DISC_PART << 4,
					SPELLS_PART = DISC_PART << 5;

	struct Alliance : SnowblindMemory
	{
		const Places& p;

		explicit Alliance(const Places& p)
			: SnowblindMemory(p.engine)
			, p(p)
		{
		}
		Alliance(const Alliance&) = default;
		Alliance& operator=(const Alliance& other)
		{
			SnowblindMemory::operator=(other); // of the same game
			return *this;
		}

		void Write(u32 at, std::string_view text)
		{
			for (u32 i = 0; i <= text.size(); i++)
				Put<char>(at + i, i < text.size() ? text[i] : '\0');
		}

		u32 List(u32 number) const { return p.hero + p.things + number * (64 * p.thing_size + 8); }

		/// One more thing in a list of his. Returns where it is.
		u32 Carry(u32 number, std::string_view name, u16 count = 1, u64 state = 0)
		{
			const u32 count_at = List(number) + 64 * p.thing_size;
			u32 held;
			std::memcpy(&held, &Bytes()[count_at], 4);
			Put<u32>(count_at, held + 1);
			const u32 thing = List(number) + held * p.thing_size, kind = next;
			next += 0x40;
			Put<u32>(kind, Text(name));
			Put<u32>(thing, kind);
			Put<u16>(thing + 4, count);
			Put<u64>(thing + 8, state);
			if (p.thing_size > 16)
				Put<u8>(thing + 0x10, 1);
			return thing;
		}

		void Wear(u32 place, u32 thing) { Put<u32>(p.hero + p.figure + 8 + place * 4, thing); }

		void Quest(u32 number, std::string_view name, std::string_view text)
		{
			Write(p.quests + number * 0x40, name);
			Write(p.quests + number * 0x40 + 0x20, text);
			Put<u32>(p.quests + 0x1000, number + 1);
		}

		u32 SeenAt(int x, int y) const { return p.seen + y * p.side + x; }

		void Sign(u32 number, float across, float up, u32 picture, std::string_view needs = "")
		{
			// From the middle of the map, in pixels.
			Put(p.signs + number * 0x20, std::array{100 + across / p.scale, -50 + up / p.scale});
			Put<u32>(p.signs + number * 0x20 + 0xc, picture);
			Put<u32>(p.signs + number * 0x20 + 0x18, needs.empty() ? 0 : Text(needs));
			Put<u32>(p.sign_count, number + 1);
		}
	};

	/// In an area, with a sword and a shield in his hands.
	Alliance Playing(const Places& p)
	{
		Alliance m(p);
		m.Put<u32>(p.world, WORLD);
		m.Put<u32>(p.players, 1);
		m.Write(p.area, "cellar1");
		m.Say("cellar", u"The Cellar"); // it has none under its whole name
		m.Write(p.hero, "Kromlech");
		m.Put<u32>(p.hero + 0x50, 6);
		m.Put<u8>(p.hero + 0x54, 3);
		m.Put<u8>(p.hero + 0x55, 4);
		for (s32 i = 0; i < 99; i++)
			m.Put<s32>(p.needed + i * 4, i * i * 100);
		m.Put<s32>(p.hero + 0x58, 450);
		m.Put(p.hero + 0xa4, std::array{41.2f, 80.0f});
		m.Put(p.hero + 0xbc, std::array{12.9f, 25.0f});
		m.Put<s32>(p.hero + 0xdc, 1234567);
		m.Put(p.hero + p.weight, std::array{60.25f, 95.0f});
		m.Put<u32>(p.hero + p.figure, FIGURE);
		m.Put(FIGURE + 0x10, std::array{100.0f, -50.0f, 30.0f});
		m.Put<u16>(FIGURE + 0x34, 0x4000);

		// Three names of potions for magic and then three for health.
		for (u32 i = 0; i < 6; i++)
			m.Put<u32>(p.potions + i * 4, m.Text((i < 3 ? "blue" : "red") + std::to_string(i)));
		m.Carry(2, "recallpotion", 9);
		m.Carry(2, "blue2", 3);
		m.Carry(2, "red3", 5);
		m.Carry(2, "red5", 6);
		m.Wear(0, m.Carry(0, "axe"));
		m.Wear(7, m.Carry(0, "arrows", 77));
		m.Wear(2, m.Carry(1, "tower"));
		m.Say("axe_name", u"Battle Axe");
		m.Say("tower_name", u"Tower Shield");

		const auto spell = [&](u32 number, std::string_view name, s16 icon) {
			const u32 at = p.hero + p.spells + number * p.spell_size;
			m.Write(at, name);
			m.Put<s16>(at + 0x20, icon);
		};
		for (u32 i = 0; i < 4; i++)
			spell(i, "", -1);
		spell(0, "ab_rush", 5);
		spell(3, "ab_bolt", 0);
		m.Say("ab_bolt_name", u"Bolt");

		m.Quest(0, "firstname", "firsttext");
		m.Quest(1, "lastname", "lasttext");
		m.Say("firstname", u"The Well");
		m.Say("firsttext", u"Look into it.");
		m.Say("lastname", u"\u201cH\u00fcter\u201d");
		m.Say("lasttext", u"Find Alyth\u2019s cat.");

		// The map: he has seen what is around its middle.
		m.Put<u32>(WORLD + 0x6c, m.Picture(WIDTH, HEIGHT));
		m.Put(p.middle, std::array{100.0f, -50.0f});
		m.Put<u16>(p.turn, 0x2000);
		for (int y = 2; y < 4; y++)
		{
			for (int x = 2; x < 5; x++)
				m.Put<u8>(m.SeenAt(x, y), x == 3 && y == 2 ? 254 : 191);
		}
		std::map<std::string, u32> signs;
		for (const char* name : {"crystal.tex", "up.tex", "down.tex", "north.tex", "south.tex", "west.tex", "east.tex", "other.tex"})
			signs[name] = m.Picture(32, 32);
		m.File("mapicons.lmp", signs);
		m.Sign(0, -4, 11, signs["crystal.tex"]); // at 96, 90 from the lower left corner
		m.Sign(1, 20, -30, signs["west.tex"]);
		m.Sign(2, -90, 0, signs["up.tex"]); // where he has not been
		m.Sign(3, 0, 0, signs["other.tex"]); // none of the game's signs
		m.Sign(4, 0, 0, signs["up.tex"], "dragon"); // only once something has happened

		m.Put<u32>(p.gauges, p.gauges_shown);
		m.Put<u32>(p.gauges + 4, p.count_shown);
		m.Put<u32>(p.map, p.map_shown);
		return m;
	}

	const Alliance& InPlay(const Places& p)
	{
		static const Alliance first = Playing(ONE), second = Playing(TWO);
		return &p == &ONE ? first : second;
	}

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

	std::vector<Picture> Taken(const Alliance& m, Parts wanted, Parts expected)
	{
		std::vector<Snapshot> shots = TexturesInMemory(m.p.game, wanted);
		CaptureMain(shots, m.Bytes());
		Collector collector;
		EXPECT_EQ(PublishTextures(shots, collector.Sink()), expected);
		return collector.pictures;
	}

	u32 At(const Picture& picture, int x, int y) { return picture.pixels[y * picture.width + x]; }

	class DarkAlliance : public testing::TestWithParam<const Places*>
	{
	protected:
		const Places& p = *GetParam();
		const Game game = p.game;
		const bool second = &p == &TWO;
		const Alliance& good = InPlay(p);
	};
	INSTANTIATE_TEST_SUITE_P(BothGames, DarkAlliance, testing::Values(&ONE, &TWO), [](const auto& info) { return info.param == &ONE ? "First" : "Second"; });
} // namespace

TEST_P(DarkAlliance, ReadsWhatHeHas)
{
	const Frame f = good.Read(game);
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
	EXPECT_EQ(f[Points], 6 | 1 << 24);
	EXPECT_EQ(f[Selected], second ? -1 : 0);
	EXPECT_EQ(f[Face], second ? 2 : 0);

	Alliance m = good;
	m.Wear(7, 0);
	m.Put<u8>(p.hero + 0x54, 4);
	Frame g = m.Read(game);
	EXPECT_EQ(g[Reserve], -1);
	EXPECT_EQ(g[Learning], 0);
	EXPECT_EQ(g[Experience], 0) << "he had enough for the level only just";
	m.Put<s32>(p.needed + 4 * 4, 99999999);
	EXPECT_EQ(m.Read(game)[ExperienceCap], 0) << "the last level";
	m.Put<s32>(p.needed + 4 * 4, 300);
	EXPECT_EQ(m.Read(game)[ExperienceCap], 0) << "less than for the level before";
	m.Put<s32>(p.needed + 4 * 4, 1600);
	m.Put<s32>(p.hero + 0x58, 5000);
	EXPECT_EQ(m.Read(game)[Experience], 700) << "more than he needs";
	m.Put<s32>(p.hero + 0xdc, -5);
	EXPECT_EQ(m.Read(game)[Money], 0);
	m.Put(p.hero + 0xa4, 90.0f);
	EXPECT_EQ(m.Read(game)[Health], 80) << "not more than the most";
	m.Put<u32>(p.hero + 0x50, 0xffffffff);
	EXPECT_EQ(m.Read(game)[Face], second ? 5 : 0) << "nobody that there is";

	// What his things add, which only the second game keeps for itself.
	m = good;
	m.Put<u8>(p.hero + 0x630b, 20);
	m.Put<u8>(p.hero + 0x6301, 200);
	EXPECT_EQ(m.Read(game)[Capacity], second ? 100 : 80);
	EXPECT_EQ(m.Read(game)[MagicCap], second ? 225 : 25);

	// What he wears is in one of his lists, or it is not his.
	const u32 behind = m.List(3), inside = m.List(0) + 64 * p.thing_size;
	m.Put<u16>(behind + 4, 5);
	for (const u32 at : {behind, inside, m.List(0) + p.thing_size + 8, m.List(0) - p.thing_size})
	{
		m.Wear(7, at);
		EXPECT_EQ(m.Read(game)[Reserve], -1) << std::hex << at;
	}
}

TEST_P(DarkAlliance, ReadsTheSpells)
{
	Alliance m = good;
	const auto icon = [&](u32 number, s16 value) { m.Put<s16>(p.hero + p.spells + number * p.spell_size + 0x20, value); };
	icon(0, static_cast<s16>(p.icon_count));
	icon(3, static_cast<s16>(p.icon_count - 1));
	EXPECT_EQ(m.Read(game)[Points], static_cast<s32>(p.icon_count << 24)) << "there is no such picture for the first";
	m.Put<char>(p.hero + p.spells + 3 * p.spell_size, '\0');
	EXPECT_EQ(m.Read(game)[Points], 0) << "a place without a spell";
	m.Put<char>(p.hero + p.spells + 14 * p.spell_size, 'a');
	icon(14, 2);
	EXPECT_EQ(m.Read(game)[Points + 3], second ? 0 : 3 << 16);
	if (second)
		return;
	const s32 before = m.Read(game)[Words];
	m.Put<s8>(p.hero + 0x3883, 3);
	EXPECT_EQ(m.Read(game)[Selected], 3);
	EXPECT_NE(m.Read(game)[Words], before);
	for (const int wild : {15, 127, -1, -128})
	{
		m.Put<s8>(p.hero + 0x3883, static_cast<s8>(wild));
		EXPECT_EQ(m.Read(game)[Selected], -1) << wild;
	}
}

TEST_P(DarkAlliance, HasNoPageWhileTheGameShowsNoGauges)
{
	const auto expect_none = [&](u32 address, auto value, const char* why) {
		GuestMemory m = good;
		m.Put(address, value);
		EXPECT_EQ(m.Read(game)[Valid], 0) << why << " " << std::hex << address;
	};
	for (const u32 address : p.busy)
		expect_none(address, 1u, "a page of a menu, a shop or a scene");
	expect_none(p.no_gauges, u8(1), "a film");
	{
		Alliance m = good;
		m.Write(p.area, "snowpeak");
		EXPECT_EQ(m.Read(game)[Valid], second) << "the first game has no gauges there";
	}
	expect_none(p.players, 0u, "nobody plays");
	expect_none(p.players, 2u, "two share the screen");
	for (const u32 wild : {0u, 0xffffffffu, 0x1fffffeu, 0x2000000u})
	{
		expect_none(p.world, wild, "no area");
		expect_none(p.hero + p.figure, wild, "no figure");
	}
	expect_none(FIGURE + 0xc, 4u, "the figure is gone");
	expect_none(p.hero + 0x54, u8(0), "no level");
	expect_none(p.hero + 0x54, u8(5), "a level behind the next one");
	expect_none(p.hero + 0x55, u8(100), "a level that there is not");
	for (const float wild : {NOT_A_NUMBER, -1.0f, 1e9f})
	{
		for (const u32 at : {0xa4u, 0xa8u, 0xbcu, 0xc0u, p.weight, p.weight + 4})
		{
			// More health than the most is cut down to it.
			if (wild != 1e9f || (at != 0xa4 && at != 0xbc))
				expect_none(p.hero + at, wild, "a number that cannot be");
		}
	}
	expect_none(p.hero + 0xa8, 0.0f, "nobody can have no health at the most");
	EXPECT_EQ(GuestMemory().Read(game)[Valid], 0);
}

TEST_P(DarkAlliance, SurvivesWildPointersAndCounts)
{
	const auto draw = [&](const GuestMemory& m) {
		EXPECT_EQ(m.Read(game)[Valid], 1);
		std::vector<Snapshot> shots = TexturesInMemory(game, ~DISC_PART);
		CaptureMain(shots, m.Bytes());
		PublishTextures(shots, Collector().Sink());
	};
	for (const u32 wild : {0u, 1u, 0xffffffffu, 0x1ffffffu, 0x1fffff0u, 0x2000000u, 0x80000000u})
	{
		for (const u32 pointer : {p.hero + p.figure + 8, p.hero + p.figure + 0x10, p.hero + p.figure + 0x24, good.List(2), good.List(2) + p.thing_size,
				 p.potions, p.engine.files + 0x30, WORLD + 0x6c, p.signs + 0xc, p.engine.texts, p.icons, p.font, 0x317028u, 0x316fa8u})
		{
			GuestMemory m = good;
			m.Put(pointer, wild);
			draw(m);
		}
	}
	const Frame before = good.Read(game);
	for (const u32 count : {65u, 0x7fffffffu, 0xffffffffu})
	{
		GuestMemory m = good;
		for (const u32 at : {good.List(2) + 64 * p.thing_size, p.quests + 0x1000, p.engine.file_count, p.sign_count})
			m.Put(at, count);
		const Frame f = m.Read(game);
		EXPECT_EQ(f[HealthPotions], before[HealthPotions]);
		EXPECT_EQ(f[Nearby], before[Nearby]);
		EXPECT_EQ(f[Quests], 64);
		draw(m);
	}
}

TEST_P(DarkAlliance, FindsHimOnTheMap)
{
	const Frame f = good.Read(game);
	EXPECT_EQ(f[East], WIDTH / 2 * 100 / 8);
	EXPECT_EQ(f[North], HEIGHT / 2 * 100 / 8);
	EXPECT_EQ(f[Facing], 0);
	EXPECT_EQ(f[View], 45);
	EXPECT_EQ(f[Uncovered], 1 + 5 * 11 + 15);
	ASSERT_EQ(f[Nearby], 2) << "one is where he has not been, one is no sign of the game's, and one waits for something";
	const auto mark = [&](u32 number) {
		const u32 bits = static_cast<u32>(f[Points + SNOW_MARKS_AT + number]);
		return std::array<u32, 4>{bits >> 28, bits >> 24 & 15, bits >> 12 & 0xfff, bits & 0xfff};
	};
	// A sixteenth of a cell is half a pixel, and the game cuts the numbers off.
	const std::array crystal = mark(0), west = mark(1);
	EXPECT_EQ(crystal[0], static_cast<u32>(DarkAllianceMark::Crystal));
	EXPECT_EQ(crystal[1], 15u);
	EXPECT_NEAR(crystal[2], 96 * 2, 1);
	EXPECT_NEAR(crystal[3], 90 * 2, 1);
	EXPECT_EQ(west[0], static_cast<u32>(DarkAllianceMark::West));
	EXPECT_NEAR(west[2], 120 * 2, 1);
	EXPECT_NEAR(west[3], 49 * 2, 1);

	Alliance m = good;
	m.Put(FIGURE + 0x10, std::array{90000.0f, -90000.0f});
	EXPECT_EQ(m.Read(game)[East], WIDTH * 100 / 8) << "he stays at the edge";
	EXPECT_EQ(m.Read(game)[North], 0);
	m = good;
	m.Put<u8>(m.SeenAt(3, 2), 40); // where the crystal is
	EXPECT_EQ(m.Read(game)[Points + SNOW_MARKS_AT] >> 24 & 15, 4) << "it is as clear as the map";
	m.Put<u8>(m.SeenAt(p.side - 1, p.side - 1), 0x20);
	EXPECT_EQ(m.Read(game)[Uncovered], f[Uncovered] - 15 + 2 + 2);
	{
		// A sign beyond the edge, and more of them than there is room for.
		Alliance other = good;
		u32 picture;
		std::memcpy(&picture, &other.Bytes()[p.signs + 0xc], 4);
		for (int i = 0; i < p.side * p.side; i++)
			other.Put<u8>(p.seen + i, 191);
		for (const auto& [across, up] : {std::pair(100.0f, 0.0f), {-101.0f, 0.0f}, {0.0f, 79.0f}, {0.0f, -80.0f}})
		{
			other.Sign(0, across, up, picture);
			other.Put<u32>(p.sign_count, 1);
			EXPECT_EQ(other.Read(game)[Nearby], 0) << across << " " << up;
		}
		// In the second game what he has seen begins behind 35 of them.
		for (u32 i = 0; i < (second ? 35 : 64); i++)
			other.Sign(i, 0, 0, picture);
		if (second)
		{
			other.Sign(35, 0, 0, picture);
			other.Put<u32>(p.signs + 35 * 0x20 + 0x1c, 0);
		}
		other.Put<u32>(p.sign_count, 100);
		EXPECT_EQ(other.Read(game)[Nearby], second ? 35 : static_cast<s32>(SNOW_MARKS));
	}

	// An area without a map, and one whose numbers cannot be right.
	const auto expect_none = [&](u32 address, auto value) {
		Alliance other = good;
		other.Put(address, value);
		EXPECT_EQ(other.Read(game)[Valid], 1);
		EXPECT_EQ(other.Read(game)[Uncovered], 0) << std::hex << address;
		EXPECT_EQ(other.Read(game)[Nearby], 0);
		Taken(other, MAP_PART, address == FIGURE + 0x10 || address == FIGURE + 0x14 ? MAP_PART : 0);
	};
	u32 picture;
	std::memcpy(&picture, &good.Bytes()[WORLD + 0x6c], 4);
	expect_none(WORLD + 0x6c, 0u);
	expect_none(picture, u16(0));
	expect_none(picture, static_cast<u16>(p.side * 32 + 1));
	expect_none(picture + 2, u16(0));
	expect_none(picture + 2, static_cast<u16>(p.side * 32 + 1));
	expect_none(p.middle, NOT_A_NUMBER);
	expect_none(p.middle + 4, 1e9f);
	expect_none(FIGURE + 0x10, NOT_A_NUMBER);
	expect_none(FIGURE + 0x14, 1e9f);
}

TEST_P(DarkAlliance, DrawsWhatHeHasSeenOfTheMap)
{
	const auto place = [&](const Alliance& m) {
		const Picture at = Taken(m, MAP_PART, MAP_PART)[1];
		EXPECT_EQ(at.name, "map at");
		std::array<s32, 5> numbers;
		for (u32 i = 0; i < 5; i++)
			numbers[i] = static_cast<s32>(at.pixels[i * 2] << 16 | (at.pixels[i * 2 + 1] & 0xffff));
		return numbers;
	};
	// Points 2 to 4 across and 2 to 3 down, with one step around them: 32 to 160 and 32 to 128 from the upper left corner, and
	// then as much as the page shows at least, which is 24 cells.
	const Picture map = Taken(good, MAP_PART, MAP_PART)[0];
	EXPECT_EQ(map.name, "map");
	const std::array<s32, 5> at = place(good);
	EXPECT_EQ(at[0], good.Read(game)[Area]);
	EXPECT_EQ(map.width, at[3] * 8 / 100);
	EXPECT_EQ(map.height, at[4] * 8 / 100);
	EXPECT_GE(at[3], 2400);
	EXPECT_GE(at[4], 2400);
	const int west = at[1] * 8 / 100, top = HEIGHT - at[2] * 8 / 100 - map.height;
	EXPECT_LE(west, 32);
	EXPECT_LE(top, 32);
	const auto pixel = [&](const Picture& picture, int x, int y) { return At(picture, x - west, y - top); };
	const auto expected = [&](int x, int y, int seen) {
		const u32 colour = ArgbColour(IndexAt(x, HEIGHT - 1 - y, 4));
		return std::min(255u, (colour >> 24) * 3) * seen / 191 << 24 | (colour & 0xffffff);
	};
	EXPECT_EQ(pixel(map, 96, 64), expected(96, 64, 191)) << "the game does not go beyond this";
	EXPECT_EQ(pixel(map, 65, 70), expected(65, 70, 191));
	const u32 fades = pixel(map, 128 + 16, 96);
	EXPECT_NEAR(static_cast<int>(fades >> 24), static_cast<int>(expected(144, 96, 96) >> 24), 1);
	EXPECT_EQ(pixel(map, 10, 100) >> 24, 0u) << "he has not been there";
	EXPECT_EQ(pixel(map, 100, 10) >> 24, 0u);

	// Before he has seen anything there is all of its room, and a large map comes in half the size.
	Alliance m = good;
	for (int i = 0; i < p.side * p.side; i++)
		m.Put<u8>(p.seen + i, 0);
	EXPECT_GE(place(m)[3], WIDTH * 100 / 8);
	const int large = second ? 23 * 32 : 33 * 32;
	m.Put<u32>(WORLD + 0x6c, m.Picture(large, 64));
	EXPECT_EQ(Taken(m, MAP_PART, MAP_PART)[0].width, second ? large : large / 2);
	m.Put<u32>(WORLD + 0x6c, WORLD);
	Taken(m, MAP_PART, 0);
}

TEST_P(DarkAlliance, SaysWhatThingsAreCalled)
{
	Alliance m = good;
	const std::vector<Picture> pictures = Taken(m, WORDS_PART, WORDS_PART);
	ASSERT_EQ(pictures.size(), 1u);
	EXPECT_EQ(pictures[0].name, "words");
	ASSERT_EQ(pictures[0].height, static_cast<int>(ALLIANCE_SPELL_LINE) + 1);
	const std::array<std::string, 9> expected = {
		"Kromlech", "The Cellar", "Battle Axe", "Tower Shield", "\"H\xfcter\"", "Find Alyth's cat.", "The Well", "Look into it.", ""};
	for (u32 row = 0; row < expected.size(); row++)
		EXPECT_EQ(TextOf(pictures[0], row), expected[row]);
	EXPECT_EQ(TextOf(pictures[0], ALLIANCE_SPELL_LINE), "");

	// The page asks for them again when one of them is another.
	const s32 before = m.Read(game)[Words];
	for (const u32 at : {p.hero + 2, p.area, m.List(0) + 8, m.List(1) + 8, p.quests, p.quests + 0x60})
	{
		Alliance other = m;
		other.Put<char>(at, 1);
		EXPECT_NE(other.Read(game)[Words], before) << std::hex << at;
	}

	// A bow instead, and a text longer than there is room for.
	m.Wear(0, 0);
	m.Wear(1, m.Carry(0, "bow"));
	m.Say("bow_name", u"Long Bow");
	m.Quest(1, "longname", "");
	m.Say("longname", std::u16string(900, u'x'));
	if (!second)
		m.Put<s8>(p.hero + 0x3883, 3);
	const Picture other = Taken(m, WORDS_PART, WORDS_PART)[0];
	EXPECT_EQ(TextOf(other, 2), "Long Bow");
	EXPECT_EQ(TextOf(other, 4), std::string(199, 'x'));
	EXPECT_EQ(TextOf(other, ALLIANCE_SPELL_LINE), second ? "" : "Bolt");
	m.Wear(1, 0);
	EXPECT_EQ(TextOf(Taken(m, WORDS_PART, WORDS_PART)[0], 2), "") << "his fists";
}

TEST(DarkAlliance, PutsTheFirstGamesNamesTogether)
{
	Alliance m = InPlay(ONE);
	const auto name = [&] { return TextOf(Taken(m, WORDS_PART, WORDS_PART)[0], 2); };
	for (const char* word : {"mithral", "darkwood", "adamantine", "oak", "masterwork", "rusty", "worn", "fine", "serrated", "spiked", "wounding", "shockburst",
			 "shock", "frostburst", "frost", "flameburst", "flaming", "jeweled", "elven", "keen"})
		m.Say(std::string("it_") + word, std::u16string(word, word + std::string_view(word).size()));
	for (const char* word : {"speed", "superhaste", "disruption", "defense", "protection", "dexterity", "constitution", "strength", "intellect", "health", "mana"})
		m.Say(std::string("it_") + word, u"of " + std::u16string(word, word + std::string_view(word).size()));
	const u32 axe = m.List(0);
	const auto with = [&](std::initializer_list<int> bits, u32 better = 0) {
		u64 state = better;
		for (const int bit : bits)
			state |= u64(1) << bit;
		m.Put<u64>(axe + 8, state);
		return name();
	};
	const std::pair<int, const char*> front[] = {{10, "keen"}, {15, "elven"}, {38, "jeweled"}, {4, "flaming"}, {11, "flameburst"}, {6, "frost"},
		{12, "frostburst"}, {7, "shock"}, {13, "shockburst"}, {8, "wounding"}, {40, "serrated"}, {39, "fine"}, {44, "worn"}, {21, "masterwork"}, {41, "oak"},
		{42, "darkwood"}};
	for (const auto& [bit, word] : front)
		EXPECT_EQ(with({bit}), std::string(word) + " Battle Axe");
	const std::pair<int, const char*> back[] = {{9, "speed"}, {23, "superhaste"}, {14, "disruption"}, {5, "defense"}, {31, "protection"}, {32, "dexterity"},
		{33, "constitution"}, {34, "strength"}, {35, "intellect"}, {36, "health"}, {37, "mana"}};
	for (const auto& [bit, word] : back)
		EXPECT_EQ(with({bit}), std::string("Battle Axe of ") + word);
	EXPECT_EQ(with({43}), "Battle Axe") << "it only says which word another bit has";
	EXPECT_EQ(with({43, 44}), "rusty Battle Axe");
	EXPECT_EQ(with({43, 41}), "adamantine Battle Axe");
	EXPECT_EQ(with({43, 42}), "mithral Battle Axe");
	EXPECT_EQ(with({10, 4, 21, 9, 37}, 3), "keen flaming masterwork Battle Axe of speed of mana +3");
	EXPECT_EQ(with({24, 10}, 3), "Battle Axe") << "nobody has looked at it closely";
	u32 kind;
	std::memcpy(&kind, &m.Bytes()[axe], 4);
	m.Put<u8>(kind + 0x1c, 1);
	EXPECT_EQ(with({40}), "spiked Battle Axe");
}

TEST(DarkAlliance, PutsTheSecondGamesNamesTogether)
{
	Alliance m = InPlay(TWO);
	const auto name = [&](u32 row = 2) { return TextOf(Taken(m, WORDS_PART, WORDS_PART)[0], row); };
	const auto table = [&](u32 address, std::string_view key, std::u16string_view text) {
		m.Say(key, text);
		m.Put<u32>(address, m.Text(key));
	};
	for (u32 i = 0; i < 8; i++)
		table(0x316fa8 + i * 4, "quality" + std::to_string(i), u"Quality" + std::u16string(1, u'0' + i));
	const u32 pair = (3 * 14 + 5) * 4;
	table(0x317028 + pair, "weapon1", u"Burning");
	table(0x317338 + pair, "weapon2", u"of Speed");
	table(0x317648 + pair, "armour1", u"Glowing");
	table(0x317958 + pair, "armour2", u"of Life");
	// Behind the last quality and beside the last stone there are other things.
	table(0x316fa8 + 8 * 4, "wild1", u"Wild");
	table(0x317028 + (14 * 14 + 5) * 4, "wild2", u"Wild");
	table(0x317028 + (3 * 14 + 14) * 4, "wild3", u"Wild");
	const u32 axe = m.List(0), shield = m.List(1);
	const auto set = [&](u32 thing, u64 state, std::array<u8, 4> look) {
		m.Put<u64>(thing + 8, state);
		m.Put(thing + 0x10, look);
	};
	set(axe, 2, {6, 3, 5, 1});
	EXPECT_EQ(name(), "+2 Quality6 Burning Battle Axe of Speed");
	set(axe, 0, {0, 3, 5, 0});
	EXPECT_EQ(name(), "Quality0 Battle Axe") << "stones that are not at work";
	set(axe, 0, {1, 0, 0, 1});
	EXPECT_EQ(name(), "Battle Axe");
	set(axe, 0, {8, 14, 5, 1});
	EXPECT_EQ(name(), "Battle Axe") << "numbers that there are not";
	set(axe, 0, {1, 3, 14, 1});
	EXPECT_EQ(name(), "Battle Axe");
	set(axe, 0x1000002, {6, 3, 5, 1});
	EXPECT_EQ(name(), "Battle Axe") << "nobody has looked at it closely";
	u32 kind;
	std::memcpy(&kind, &m.Bytes()[shield], 4);
	m.Put(kind + 0x18, std::array<u8, 2>{2, 1});
	set(shield, 0, {5, 3, 5, 1});
	EXPECT_EQ(name(3), "Quality5 Glowing Tower Shield of Life");
	m.Put(kind + 0x18, std::array<u8, 2>{8, 1});
	EXPECT_EQ(name(3), "Quality5 Burning Tower Shield of Speed") << "gloves are named like weapons";
}

TEST_P(DarkAlliance, TakesItsDisplayFromTheLoadedFiles)
{
	Alliance m = good;
	std::map<std::string, u32> hud, icons, menus;
	for (const char* name : {"bar_red00.tex", "bar_green00.tex", "bar_blue00.tex", "menulong.tex", "hudbox.tex"})
		hud[name] = m.Picture(24, 16, 8);
	for (int i = 0; i < (second ? 7 : 1); i++)
		hud["hud_statusbar0" + std::to_string(i) + ".tex"] = m.Picture(40 + i * 8, 16, 8);
	for (const char* name : {"counthealth.tex", "countmana.tex", "countarrows.tex", "levelup.tex"})
		icons[name] = m.Picture(28, 28);
	for (const char* name :
		{"gold03.tex", "tabweaponglow.tex", "tabarmorglow.tex", "tilecenter.tex", "tiletopleft.tex", "tiletop.tex", "tileleft.tex"})
		menus[name] = m.Picture(32, 32);
	m.File("hud.lmp", hud);
	m.File("icons.lmp", icons);
	m.File("inventry.lmp", menus);
	const std::vector<Picture> pictures = Taken(m, DISPLAY_PART, DISPLAY_PART);
	EXPECT_EQ(pictures.size(), second ? 30u : 24u);
	const auto find = [&](std::string_view name) { return *std::ranges::find(pictures, name, &Picture::name); };
	ExpectMadeUpPicture(find("west"), 32, 32, 4);
	EXPECT_EQ(find("frame0").width, 40);
	if (second)
		EXPECT_EQ(find("frame6").width, 88);
	const Picture red = find("red");
	EXPECT_EQ(At(red, 5, 3), ArgbColour(IndexAt(5, 8 + 1, 8))) << "its lines are in two fields";
	m.Put<u16>(hud["hudbox.tex"], 0);
	Taken(m, DISPLAY_PART, 0);
}

TEST_P(DarkAlliance, PutsTheSpellsInOnePicture)
{
	Alliance m = good;
	for (u32 i = 0; i < p.icon_count; i++)
		m.Put<u32>(p.icons + i * 4, i == 3 ? 0 : m.Picture(44, 44, i & 1 ? 4 : 8));
	const std::vector<Picture> pictures = Taken(m, SPELLS_PART, SPELLS_PART);
	ASSERT_EQ(pictures.size(), 1u);
	EXPECT_EQ(pictures[0].name, "skills");
	EXPECT_EQ(pictures[0].width, 44 * 8);
	EXPECT_EQ(pictures[0].height, 44 * static_cast<int>((p.icon_count + 7) / 8));
	const int last = static_cast<int>(p.icon_count) - 1;
	EXPECT_EQ(At(pictures[0], last % 8 * 44 + 3, last / 8 * 44 + 1), ArgbColour(IndexAt(3, 22, last & 1 ? 4 : 8)));
	EXPECT_EQ(At(pictures[0], 3 * 44 + 3, 1), 0u) << "a number without a picture";
	EXPECT_EQ(At(pictures[0], 4 * 44 + 3, 1), ArgbColour(IndexAt(3, 22, 8)));
}

TEST_P(DarkAlliance, TakesTheLettersOfItsFont)
{
	Alliance m = good;
	const u32 picture = m.Picture(64, 40, 8), glyphs = m.next, font = glyphs + 0x40;
	m.next += 0x100;
	m.Put(glyphs, std::array<s16, 16>{'A', 3, 12, 4, 20, 6, 10, -1, 0x7b, 20, 40, 10, 30, 0, 21, -1});
	m.Put<u16>(font, 2);
	m.Put<u32>(font + 8, glyphs);
	m.Put<u32>(font + 0x10, picture);
	m.Put<u32>(p.font, font);
	const std::vector<Picture> pictures = Taken(m, LETTERS_PART, LETTERS_PART);
	ASSERT_EQ(pictures.size(), 2u);
	EXPECT_EQ(pictures[0].name, "circle");
	EXPECT_EQ(pictures[1].name, "letters");
	m.Put<u32>(p.font, 0);
	Taken(m, LETTERS_PART, 0);
}

TEST_P(DarkAlliance, TakesItsGaugesOffTheGamesScreen)
{
	const std::vector<u8> before = good.Bytes();
	std::vector<u8> memory = before;
	OwnDisplay display;
	const u32 gauges = Bit(Item::Health) | Bit(Item::Magic) | Bit(Item::Rank);
	EXPECT_FALSE(display.Update(game, memory, Bit(Item::Health), false)) << "they go together";
	EXPECT_FALSE(display.Update(game, memory, ~0u, true)) << "in hardcore mode";
	EXPECT_TRUE(display.Update(game, memory, gauges, false));
	Alliance expected = good;
	expected.Put<u32>(p.gauges, p.gauges_hidden);
	expected.Put<u32>(p.gauges + 4, 0x0000982d);
	EXPECT_TRUE(memory == expected.Bytes());
	EXPECT_TRUE(display.Update(game, memory, Bit(Item::Map), false));
	expected = good;
	expected.Put<u32>(p.map, p.map_hidden);
	EXPECT_TRUE(memory == expected.Bytes());

	// A state that was saved like this.
	OwnDisplay loaded = AfterLoading();
	EXPECT_TRUE(loaded.Update(game, memory, 0, false));
	EXPECT_TRUE(memory == before);

	// Another version of the program.
	Alliance other = good;
	other.Put<u32>(p.gauges + 4, 0);
	EXPECT_FALSE(OwnDisplay().Update(game, other.Bytes(), ~0u, false));
	ExpectTheReaderDoesNotNotice(game, before);
}

TEST(DarkAlliance, KnowsItsDiscs)
{
	EXPECT_EQ(Identify("SLUS-20035", 0x773A8DAB), Game::DarkAlliance);
	EXPECT_EQ(Identify("SLUS-20675", 0xB0859096), Game::DarkAlliance2);
	EXPECT_EQ(Identify("SLUS-20035", 0), Game::None);
}

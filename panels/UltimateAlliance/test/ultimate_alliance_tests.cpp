// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Marvel: Ultimate Alliance's panel.

#include "panels/UltimateAlliance/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <bit>
#include <functional>
#include <optional>
#include <string>
#include <utility>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::UltimateAlliance;

	// Where the game has things.
	constexpr u32 WORLD = 0x9a25f0, TEAM = 0x989700, LEADERS = 0x9dbda0, COINS = 0x1257f70, SHOWN = 0x9c46dc, LEVELS = 0x9c9500;
	constexpr u32 LEVEL_PATH = 0xa3fa34, LEVEL_NAME = 0xa3fbba, PLACE = 0xafa308, MARKS = 0xafa370, MARK_COUNT = 0xafa3f0;
	constexpr u32 FOG = 0xaa10c0, GOALS = 0x1263b40, STATES = 0xaa7f90, PARTS = 0x989714, TALENTS = 0x10ab440, VALUES = 0xb3f1a0;
	constexpr u32 FRAMES = 0x9c181c, SHEET = 0x9c00c8, FONTS = 0x9c46f4, SURFACE = 0x9c2fa8;

	// Where the made-up things are.
	constexpr u32 Actor(u32 i) { return 0x01400000 + i * 0x800; }
	constexpr u32 Hero(u32 i) { return 0x01410000 + i * 0x800; }
	constexpr u32 Numbers(u32 i) { return 0x01420000 + i * 0x100; }
	constexpr u32 Element(u32 i) { return 0x01430000 + i * 0x400; }
	constexpr u32 Thing(u32 i) { return 0x01440000 + i * 0x400; }
	constexpr u32 Look(u32 i) { return 0x01450000 + i * 0x1000; } // what leads to a picture
	constexpr u32 PIXELS = 0x01500000, POINTS = 0x01700000, GRID = 0x01710000, STRIPS = 0x01720000, CORNER = 0x01730000;

	constexpr u32 HeroAt(u32 place, AllianceHero what) { return Points + place * ALLIANCE_HERO_SIZE + what; }

	void PutText(GuestMemory& mem, u32 at, std::string_view text)
	{
		std::copy(text.begin(), text.end(), mem.Bytes().begin() + at);
		mem.Bytes()[at + text.size()] = 0;
	}

	/// Puts something into the level under a number, of which the lower bits are its place.
	u32 PutInWorld(GuestMemory& mem, u32 place, u32 object)
	{
		const u32 number = 0xd00 | place;
		mem.Put(WORLD + 4 + place * 4, object);
		mem.Put(WORLD + 0x834 + place * 4, number);
		mem.Put<u32>(WORLD + 0x810 + place / 32 * 4, ~0u);
		return number;
	}

	/// One of the game's sorted trees, balanced as far as it goes.
	template <typename Key>
	void PutTree(GuestMemory& mem, u32 tree, u32 size, const std::vector<Key>& sorted, const std::function<void(u32 at, const Key&)>& put_key)
	{
		constexpr u32 none = 0x3fffffff, red = 0x40000000;
		const std::function<u32(size_t, size_t, u32)> build = [&](size_t from, size_t to, u32 parent) -> u32 {
			if (from == to)
				return none;
			const u32 middle = static_cast<u32>((from + to) / 2), branch = tree + 12 + middle * size;
			put_key(branch + 12, sorted[middle]);
			mem.Put(branch, parent | red);
			mem.Put(branch + 4, build(from, middle, middle));
			mem.Put(branch + 8, build(middle + 1, to, middle));
			return middle;
		};
		mem.Put(tree, build(0, sorted.size(), none));
	}

	struct Power
	{
		u32 number; // of its talent
		const char* power; // the name that a button has it under
		const char* name; // of the talent
		const char* title;
		const char* icon;
	};
	constexpr Power POWERS[] = {
		{0, "", "might", "Might", "9"},
		{304, "power5", "panther_p5", "Pounce", "4"},
		{306, "power7", "panther_p7", "Master Hunter", "6"},
		{307, "team_xtreme", "panther_p8", "Panther's Might", "11"},
		{1600, "power1", "silver_p1", "Cosmic Beam", "0"},
	};
	constexpr u32 PowerName(u32 i) { return 0x20100 | (0x40 + i); } // of the talent's record: the lower bits are its place

	void PutTalents(GuestMemory& mem)
	{
		constexpr u32 tree = TALENTS + 0x4560;
		mem.Put<u32>(TALENTS + 0x4558, 0xff);
		std::vector<u32> numbers;
		for (u32 i = 0; i < std::size(POWERS); i++)
		{
			const Power& p = POWERS[i];
			numbers.push_back(p.number);
			mem.Put(tree + 0xbe8 + i * 4, PowerName(i));
			const u32 place = PowerName(i) & 0xff, record = TALENTS + 0x2460 + place * 0x30;
			mem.Put(TALENTS + 0x4300 + place * 4, PowerName(i));
			mem.Put(record + 8, Element(i));
			PutText(mem, record + 12, p.power);
			mem.Put<u16>(Element(i) + 12, 3);
			const std::pair<const char*, const char*> attributes[] = {{"descname", p.title}, {"icon", p.icon}, {"name", p.name}};
			for (u32 k = 0; k < 3; k++)
			{
				const u32 text = Element(i) + 0x100 + k * 0x41; // not a multiple of four
				PutText(mem, text, attributes[k].first);
				PutText(mem, text + 0x20, attributes[k].second);
				mem.Put(Element(i) + 16 + k * 8, text);
				mem.Put(Element(i) + 20 + k * 8, text + 0x20);
			}
		}
		PutTree<u32>(mem, tree, 16, numbers, [&](u32 at, u32 key) { mem.Put(at, key); });
	}

	/// What the powers take. The first two are for the hero with the code 2, and the last is for another one.
	void PutCosts(GuestMemory& mem)
	{
		const std::vector<std::string> names = {"panther_p5_dmg", "panther_p5_pwr", "panther_p7_pwr", "silver_p1_pwr"};
		PutTree<std::string>(mem, VALUES + 4, 0x24, names, [&](u32 at, const std::string& name) { PutText(mem, at, name); });
		for (u32 i = 0; i < names.size(); i++)
			mem.Put<u16>(VALUES + 4 + 0x2f24 + i * 2, 70 + i);
		constexpr u32 tree = VALUES + 0x4b8c;
		const std::vector<std::pair<u32, float>> values = {
			{70 << 16 | 2 << 3, 500.0f}, {71 << 16 | 2 << 3, 26.4f}, {71 << 16 | 2 << 3 | 1, 900.0f}, {72 << 16 | 2 << 3, 80.0f}, {73 << 16 | 15 << 3, 15.0f}};
		PutTree<std::pair<u32, float>>(mem, tree, 16, values, [&](u32 at, const auto& value) { mem.Put(at, value.first); });
		for (u32 i = 0; i < values.size(); i++)
			mem.Put(tree + 0x1f90 + i * 4, values[i].second);
	}

	void PutHero(GuestMemory& mem, u32 place, const char* name, u16 code, u8 level, s32 experience, float health, float energy)
	{
		mem.Put(TEAM + place * 4, PutInWorld(mem, place + 1, Actor(place)));
		mem.Put<u32>(Actor(place) + 0x6c, 0x9559b0);
		mem.Put(Actor(place) + 0x25c, health);
		mem.Put(Actor(place) + 0x264, 259.0f);
		mem.Put(Actor(place) + 0x268, energy);
		mem.Put(Actor(place) + 0x280, 206.6f);
		mem.Put(Actor(place) + 0x348, Hero(place));
		mem.Put(Hero(place) + 0x10, level);
		mem.Put(Hero(place) + 0x250, Numbers(place));
		mem.Put(Hero(place) + 0x43e, code);
		PutText(mem, Hero(place) + 0x30d, name);
		for (u32 i = 0; i < 4; i++)
			PutText(mem, Hero(place) + 0x254 + i * 22, std::array{"power1", "power_smash", "power_boost", "power_xtreme"}[i]);
		mem.Put(Numbers(place) + 0x3c, experience);
	}

	void PutLearned(GuestMemory& mem, u32 place, std::initializer_list<std::pair<u16, u16>> talents)
	{
		mem.Put<u32>(Hero(place) + 0x230, talents.size());
		u32 row = Hero(place) + 0x30;
		for (const auto& [number, rank] : talents)
		{
			mem.Put(row, number);
			mem.Put(row + 2, rank);
			row += 16;
		}
	}

	void PutGoal(GuestMemory& mem, u32 i, const char* title, const char* text, u8 kind, u8 state, u8 most = 0)
	{
		const u32 row = GOALS + i * 0x1d0;
		PutText(mem, row + 0x62, title);
		PutText(mem, row + 0x103, text);
		mem.Put<u8>(row + 0x1d4, most);
		mem.Put<u8>(row + 0x1d5, 20 + i);
		mem.Put<u8>(row + 0x1d6, kind);
		mem.Put<u32>(row + 0x1d8, 0x7bf);
		mem.Put<u8>(STATES + 20 + i, state);
	}

	/// Three heroes in Stark Tower, of whom the first player leads the one on the right. Nobody is on the left.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put<u32>(SHOWN, 0x18be);
		mem.Put<u32>(WORLD + 0xc34, 0xff);
		for (u32 level = 1; level <= 99; level++)
			mem.Put<s32>(LEVELS + level * 4, (level - 1) * 1000);
		mem.Put<s32>(LEVELS + 100 * 4, INT32_MAX);
		PutHero(mem, 0, "Blade", 3, 1, 250, 0, 58.2f);
		PutHero(mem, 1, "Black Panther", 2, 33, 32900, 120.3f, 27.0f);
		PutHero(mem, 3, "Silver Surfer", 15, 99, 98500, 259, 206.6f);
		mem.Put<u32>(LEADERS, 0xd02);
		mem.Put<u32>(Hero(1), 25);
		mem.Put(Numbers(3) + 0x10, 0.8f);
		mem.Put(Numbers(3) + 0x14, 0.2f);
		mem.Put(Numbers(3) + 0x18, 0.4f);
		mem.Put<u8>(Numbers(3) + 0x48, 127);

		PutTalents(mem);
		PutCosts(mem);
		PutLearned(mem, 1, {{0, 1}, {304, 0x200}, {306, 0x201}, {307, 1}, {1600, 0}});
		PutText(mem, Hero(1) + 0x254, "power5");
		PutText(mem, Hero(1) + 0x254 + 22, "power1"); // it is not learned yet
		PutText(mem, Hero(1) + 0x254 + 44, "power7");
		PutText(mem, Hero(1) + 0x254 + 66, "team_xtreme");
		PutLearned(mem, 3, {{1600, 1}});
		mem.Put(Actor(1) + 0x404, 0.456f);

		mem.Put<s32>(COINS, 156752);
		PutText(mem, LEVEL_PATH, "act5/doomstark/doomstark1b");
		PutText(mem, LEVEL_NAME, "Stark Tower");
		mem.Put(PLACE, 420.4f);
		mem.Put(PLACE + 4, -1701.6f);
		mem.Put(Actor(1) + 0x30, 0.7853982f);

		mem.Put<u32>(PARTS, 0x187d);
		mem.Put<u32>(PARTS + 4, 0x7bf);
		mem.Put<u32>(PARTS + 16, 2);
		mem.Put<u32>(GOALS + 0x8810, 6);
		PutGoal(mem, 0, "Find it", "%d of %d found", 0x80, 2, 5 | 0xc0);
		PutGoal(mem, 1, "Mission", "", 0x40, 0);
		PutGoal(mem, 2, "To Battle a God", "Defeat Dr. Doom.", 0, 0);
		PutGoal(mem, 3, "Later", "Not known yet", 0, 0x80);
		PutGoal(mem, 4, "Before", "Met", 0, 0x40);
		PutGoal(mem, 5, "Survive", "Hold out.", 3, 1);
		PutGoal(mem, 6, "Beyond the end", "", 0, 0);
		return mem;
	}

	/// The mark's kind and place out of its value.
	struct Marked
	{
		AllianceMark mark;
		s32 east, north;
		bool operator==(const Marked&) const = default;
	};
	Marked MarkAt(const Frame& f, u32 i)
	{
		const s32 value = f[Points + ALLIANCE_MARKS + i];
		return {AllianceMark(u32(value) >> 28), s32(u32(value) << 4) >> 18, s32(u32(value) << 18) >> 18};
	}

	void PutThing(GuestMemory& mem, u32 i, float east, float north, u8 role, u32 flags = 0x100000)
	{
		mem.Put(MARKS + i * 4, PutInWorld(mem, 40 + i, Thing(i)));
		mem.Put(MARK_COUNT, i + 1);
		mem.Put(Thing(i), flags);
		mem.Put(Thing(i) + 0x242, role);
		mem.Put(Thing(i) + 0x1c, east);
		mem.Put(Thing(i) + 0x20, north);
	}

	/// A square of the explored part: no longer explored, or explored.
	void PutFog(GuestMemory& mem, s32 x, s32 y, bool hidden)
	{
		const u32 bit = y * 82 + x;
		u8& byte = mem.Bytes()[FOG + 4 + bit / 8];
		byte = hidden ? byte | 1 << bit % 8 : byte & ~(1 << bit % 8);
	}

	/// The object that has a picture, with the picture, its palette and its pixels. The lowest row comes first.
	u32 PutPicture(GuestMemory& mem, u32 i, u32 width, u32 height)
	{
		const u32 owner = Look(i), picture = owner + 0x100, palette = owner + 0x200, pixels = PIXELS + i * 0x20000;
		mem.Put<u32>(owner, 0x9511b0);
		mem.Put(owner + 0x30, picture);
		mem.Put<u32>(picture, 0x94d1e0);
		mem.Put(picture + 8, width);
		mem.Put(picture + 12, height);
		mem.Put(picture + 0x34, pixels);
		mem.Put(picture + 0x44, palette);
		mem.Put(palette + 0x14, palette + 0x100);
		for (u32 k = 0; k < 256; k++)
			mem.Put(palette + 0x100 + k * 4, GsColour(k));
		const std::vector<u8> indices = LinearPixels(width, height, 8);
		std::copy(indices.begin(), indices.end(), mem.Bytes().begin() + pixels);
		return owner;
	}

	/// The colour that such a picture has at a place, counted from the top.
	u32 ColourAt(int x, int y, int height) { return ArgbColour(IndexAt(x, height - 1 - y, 8)); }

	/// The way from the game's display to the picture of a face, and from the hero to its icons.
	void PutLooks(GuestMemory& mem, u32 place)
	{
		const u32 model = Look(20 + place);
		mem.Put(FRAMES + place * 0x454, model);
		mem.Put<u32>(model, 0x958a80);
		mem.Put(model + 0x10, model + 0x100);
		mem.Put(model + 0x104, model + 0x200);
		mem.Put(model + 0x220, model + 0x300);
		mem.Put<u32>(model + 0x308, 3);
		mem.Put(model + 0x310, model + 0x400);
		mem.Put(model + 0x400, model + 0x500);
		mem.Put(model + 0x408, model + 0x600);
		mem.Put<u32>(model + 0x600, 0x951120);
		mem.Put(model + 0x60c, PutPicture(mem, place, 64, 64));
		const u32 style = model + 0x700;
		mem.Put(Actor(place) + 0x34c, model + 0x800);
		mem.Put(model + 0x810, style);
		mem.Put<u32>(style, 0x95f470);
		mem.Put(style + 0x60, model + 0x900);
		mem.Put(model + 0x904, PutPicture(mem, 4 + place, 128, 128));
	}

	void PutSheet(GuestMemory& mem, u32 pointer, u32 at, u32 owner)
	{
		mem.Put(pointer, at);
		mem.Put<u32>(at, 0x955500);
		mem.Put(at + 4, owner);
	}

	void PutLetter(GuestMemory& mem, u32 font, char letter, s16 width, s16 height, s32 rise, float left, float top)
	{
		const u32 at = FONTS + font * 0x1c18 + 0x14 + letter * 0x1c;
		mem.Put(at, width);
		mem.Put(at + 2, height);
		mem.Put(at + 8, rise);
		mem.Put(at + 12, left);
		mem.Put(at + 16, top);
	}

	/// All that the pictures are made of.
	GuestMemory WithPictures()
	{
		GuestMemory mem = Playing();
		for (const u32 place : {0, 1, 3})
			PutLooks(mem, place);
		PutSheet(mem, FONTS + 0x1c14, Look(30), PutPicture(mem, 8, 256, 128));
		PutSheet(mem, FONTS + 2 * 0x1c18 - 4, Look(31), PutPicture(mem, 9, 128, 256));
		PutSheet(mem, SHEET, Look(32), PutPicture(mem, 10, 512, 256));
		PutLetter(mem, 0, 'A', 14, 13, 11, 0.5f, 0.25f);
		PutLetter(mem, 0, '!', 21, 13, 11, 0.5f, 0.25f); // too wide
		PutLetter(mem, 0, '"', 5, 5, 11, NOT_A_NUMBER, 0.25f);
		PutLetter(mem, 0, '#', 5, 5, 11, 0.25f, 1.5f);
		PutLetter(mem, 0, '~', 5, 20, 99, 0.25f, 0.5f); // it reaches above the row
		PutLetter(mem, 1, 'B', 21, 36, 34, 0.0f, 0.5f);
		return mem;
	}

	Collector PicturesOf(const GuestMemory& mem, Parts parts = AllParts(GAME))
	{
		std::vector<Snapshot> shots = TexturesInMemory(GAME, parts);
		CaptureMain(shots, mem.Bytes());
		Collector out;
		PublishTextures(shots, out.Sink());
		return out;
	}

	const Picture* Find(const Collector& out, std::string_view name)
	{
		const auto found = std::ranges::find(out.pictures, name, &Picture::name);
		return found == out.pictures.end() ? nullptr : &*found;
	}

	std::vector<u32> NumbersOf(const Picture& picture)
	{
		std::vector<u32> numbers;
		for (size_t i = 0; i < picture.pixels.size(); i += 2)
			numbers.push_back(picture.pixels[i] << 16 | (picture.pixels[i + 1] & 0xffff));
		return numbers;
	}

	/// The rows of a picture that stands for texts.
	std::vector<std::string> TextsOf(const Collector& out, std::string_view name)
	{
		std::vector<std::string> texts;
		const Picture* const picture = Find(out, name);
		if (!picture)
			return texts;
		const std::vector<u32> numbers = NumbersOf(*picture);
		const size_t row = picture->width / 2;
		for (size_t i = 0; i < numbers.size(); i += row)
		{
			std::string text(row * 4, '\0');
			std::memcpy(text.data(), &numbers[i], text.size());
			EXPECT_EQ(text.back(), '\0') << name;
			texts.push_back(text.c_str());
		}
		return texts;
	}

	struct MapPoint
	{
		s16 east, north;
		u8 light;
	};

	/// Two squares of the map side by side, each of two triangles. The grid begins at 3 squares west and 2 south.
	GuestMemory WithMap()
	{
		GuestMemory mem = Playing();
		mem.Put(SURFACE + 8, CORNER);
		mem.Put(SURFACE + 12, CORNER + 2);
		mem.Put<s16>(CORNER, -3);
		mem.Put<s16>(CORNER + 2, -2);
		mem.Put(SURFACE + 0x10, POINTS);
		mem.Put(SURFACE + 0x14, GRID);
		mem.Put<s16>(FOG + 0x350, -6);
		mem.Put<s16>(FOG + 0x352, -4);
		const MapPoint points[] = {{-720, -480, 255}, {-720, -240, 255}, {-480, -480, 100}, {-480, -240, 100}, {-240, -480, 255}, {-240, -240, 255}};
		for (u32 i = 0; i < std::size(points); i++)
		{
			mem.Put(POINTS + i * 6, points[i].east);
			mem.Put(POINTS + i * 6 + 2, points[i].north);
			mem.Put(POINTS + i * 6 + 4, points[i].light);
		}
		for (u32 i = 0; i < 41 * 41; i++)
			mem.Put<u32>(GRID + i * 4, ~0u);
		for (u32 square = 0; square < 2; square++)
		{
			const u32 strip = STRIPS + square * 0x100;
			mem.Put(GRID + square * 41 * 4, strip);
			mem.Put<u16>(strip, 4);
			for (u32 i = 0; i < 4; i++)
				mem.Put<u16>(strip + 2 + i * 2, square * 2 + i);
		}
		return mem;
	}

	struct MapPicture
	{
		Picture picture;
		float west, north, step;

		u32 At(float east, float to_north) const
		{
			const int x = int((east - west) / step), y = int((north - to_north) / step);
			return x < 0 || y < 0 || x >= picture.width || y >= picture.height ? 0 : picture.pixels[y * picture.width + x];
		}
	};

	std::optional<MapPicture> MapOf(const GuestMemory& mem)
	{
		const Collector out = PicturesOf(mem, DISC_PART << 1);
		const Picture *const map = Find(out, "map"), *const at = Find(out, "mapat");
		if (!map || !at)
			return std::nullopt;
		const std::vector<u32> n = NumbersOf(*at);
		EXPECT_EQ(n.size(), 5u);
		EXPECT_EQ(std::bit_cast<float>(n[3]), map->width);
		EXPECT_EQ(std::bit_cast<float>(n[4]), map->height);
		return MapPicture{*map, std::bit_cast<float>(n[0]), std::bit_cast<float>(n[1]), std::bit_cast<float>(n[2])};
	}
} // namespace

TEST(GamePanels, UltimateAllianceReadsTheTeam)
{
	const Frame f = Playing().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Members], 3);
	EXPECT_EQ(f[Selected], 1);
	EXPECT_EQ(f[Money], 156752);
	const std::vector<s32> team(f.begin() + Points, f.begin() + Points + ALLIANCE_POWERS);
	EXPECT_EQ(team, (std::vector<s32>{
						1, 0 << 16 | 259, 59 << 16 | 207, 750, 250, ALLIANCE_DOWN, 0, //
						25 << 8 | 33, 121 << 16 | 259, 27 << 16 | 207, 100, 900, 45 | ALLIANCE_LED, 0, //
						0, 0, 0, 0, 0, 0, 0, // nobody
						99, 259 << 16 | 259, 207 << 16 | 207, 0, 0, 50 << 8, 0xcc3366, // the last level
					}));
}

TEST(GamePanels, UltimateAllianceKnowsWhoLeadsWhom)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(LEADERS + 8, 0xd01);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Selected], 1);
	EXPECT_EQ(f[HeroAt(0, ALLIANCE_GAUGES)], s32(ALLIANCE_DOWN | ALLIANCE_LED << 2)) << "the third player";
	mem.Put<u32>(LEADERS, 0xd04);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Selected], 3) << "the first player goes before the third";
	EXPECT_EQ(f[HeroAt(1, ALLIANCE_GAUGES)], 45);
	mem.Put<u32>(LEADERS + 4, 0xd02);
	mem.Put<u32>(LEADERS, 0);
	EXPECT_EQ(mem.Read(GAME)[Selected], 0) << "the first player has none for now";
}

TEST(GamePanels, UltimateAllianceIsThereOnlyWhileTheGameShowsItsOwn)
{
	const GuestMemory mem = Playing();
	ExpectInvalid(GuestMemory(), GAME, "nothing loaded");
	ExpectRejected<u32>(mem, GAME, SHOWN, 0x1a3e, "a film or a talk");
	GuestMemory menu = mem;
	menu.Put<u32>(SHOWN, 0x18bf);
	EXPECT_EQ(menu.Read(GAME)[Valid], 1) << "a menu leaves it as it was";
	GuestMemory nobody = mem;
	for (u32 i = 0; i < 4; i++)
		nobody.Put<u32>(TEAM + i * 4, 0);
	ExpectInvalid(nobody, GAME, "no team");
}

TEST(GamePanels, UltimateAllianceRefusesATeamThatCannotBe)
{
	const GuestMemory mem = Playing();
	ExpectRejected<u32>(mem, GAME, LEADERS, 0, "the player leads nobody");
	ExpectRejected<u32>(mem, GAME, TEAM + 8, 0xd0f, "somebody who is gone");
	ExpectRejected<u32>(mem, GAME, WORLD + 0x834 + 8, 0xe02, "another one in that place now");
	ExpectRejected<u32>(mem, GAME, WORLD + 0x810, ~4u, "the place is free");
	ExpectRejected<u32>(mem, GAME, WORLD + 4 + 8, 0x01fffff0, "beyond the end of memory");
	ExpectRejected<u32>(mem, GAME, Actor(1) + 0x6c, 0x9559b4, "something that does not fight");
	ExpectRejected<u32>(mem, GAME, Actor(1) + 0x348, 0, "without a record");
	ExpectRejected<u32>(mem, GAME, Hero(1) + 0x250, 3, "without numbers");
	ExpectRejected<u8>(mem, GAME, Hero(1) + 0x10, 0, "level 0");
	ExpectRejected<u8>(mem, GAME, Hero(1) + 0x10, 100, "level 100");
	ExpectRejected<float>(mem, GAME, Actor(1) + 0x25c, 261, "more health than there can be");
	ExpectRejected<float>(mem, GAME, Actor(1) + 0x264, 0, "none possible");
	ExpectRejected<float>(mem, GAME, Actor(1) + 0x264, 30000, "too much");
	ExpectRejected<float>(mem, GAME, Actor(1) + 0x264, NOT_A_NUMBER, "no number");
	ExpectRejected<float>(mem, GAME, Actor(1) + 0x268, -0.5f, "less energy than none");
	GuestMemory empty = mem;
	empty.Put(Actor(1) + 0x268, 0.0f);
	EXPECT_EQ(empty.Read(GAME)[Valid], 1);
	ExpectRejected<float>(empty, GAME, Actor(1) + 0x280, 0, "none possible");
	ExpectRejected<float>(mem, GAME, Actor(1) + 0x268, NOT_A_NUMBER, "no number");
	ExpectRejected<s32>(mem, GAME, COINS, -1, "less money than none");
	ExpectRejected<s32>(mem, GAME, COINS, 100000000, "too much of it");
	ExpectRejected<float>(mem, GAME, PLACE, NOT_A_NUMBER, "nowhere");
	ExpectRejected<float>(mem, GAME, PLACE + 4, 1e7f, "far away");

	// The place's number is beyond the end of the table.
	GuestMemory far_off = mem;
	far_off.Put<u32>(TEAM, 0);
	far_off.Put<u32>(TEAM + 12, 0);
	EXPECT_EQ(far_off.Read(GAME)[Members], 1);
	far_off.Put<u32>(WORLD + 0xc34, 0xffff);
	far_off.Put<u32>(WORLD + 0x834 + 0xd02 * 4, 0xd02);
	far_off.Put<u32>(WORLD + 0x810 + 0xd02 / 32 * 4, ~0u);
	far_off.Put(WORLD + 4 + 0xd02 * 4, Actor(1));
	ExpectInvalid(far_off, GAME, "a table of another size");

	GuestMemory hurt = mem;
	hurt.Put(Actor(1) + 0x25c, -3.0f);
	EXPECT_EQ(hurt.Read(GAME)[HeroAt(1, ALLIANCE_HEALTH)], 259) << "less than none is none";
	hurt.Put(Actor(1) + 0x25c, 0.1f);
	const Frame f = hurt.Read(GAME);
	EXPECT_EQ(f[HeroAt(1, ALLIANCE_HEALTH)], 1 << 16 | 259) << "still alive";
	EXPECT_EQ(f[HeroAt(1, ALLIANCE_GAUGES)] & ALLIANCE_DOWN, 0u);
}

TEST(GamePanels, UltimateAllianceCountsTheExperienceOfTheLevel)
{
	const auto read = [](u32 addr, s32 value) {
		GuestMemory mem = Playing();
		mem.Put(addr, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		return std::pair(f[HeroAt(1, ALLIANCE_TO_NEXT)], f[HeroAt(1, ALLIANCE_PROGRESS)]);
	};
	EXPECT_EQ(read(Numbers(1) + 0x3c, 32000), std::pair(1000, 0));
	EXPECT_EQ(read(Numbers(1) + 0x3c, 31000), std::pair(2000, 0)) << "less than the level needs";
	EXPECT_EQ(read(Numbers(1) + 0x3c, 40000), std::pair(0, 1000)) << "more than the next one needs";
	EXPECT_EQ(read(Numbers(1) + 0x3c, -1), std::pair(0, 0));
	EXPECT_EQ(read(LEVELS + 34 * 4, 32000), std::pair(0, 0)) << "not a table of levels";
	EXPECT_EQ(read(LEVELS + 33 * 4, -5), std::pair(0, 0));
}

TEST(GamePanels, UltimateAllianceLimitsThePointsToSpend)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(Hero(1), ~0u);
	EXPECT_EQ(mem.Read(GAME)[HeroAt(1, ALLIANCE_LEVEL)], 99 << 8 | 33);
}

TEST(GamePanels, UltimateAllianceShowsHowFullAGaugeIs)
{
	const auto gauges = [](u32 addr, auto value) {
		GuestMemory mem = Playing();
		mem.Put(addr, value);
		return mem.Read(GAME)[HeroAt(3, ALLIANCE_GAUGES)];
	};
	EXPECT_EQ(gauges(Actor(3) + 0x404, 1.0f) & 0xff, 100);
	EXPECT_EQ(gauges(Actor(3) + 0x404, 7.0f) & 0xff, 100);
	EXPECT_EQ(gauges(Actor(3) + 0x404, 0.996f) & 0xff, 99) << "only a full one is full";
	EXPECT_EQ(gauges(Actor(3) + 0x404, 0.006f) & 0xff, 1);
	EXPECT_EQ(gauges(Actor(3) + 0x404, -1.0f) & 0xff, 0);
	EXPECT_EQ(gauges(Actor(3) + 0x404, NOT_A_NUMBER) & 0xff, 0);
	EXPECT_EQ(gauges(Numbers(3) + 0x48, u8(253)) >> 8 & 0xff, 100);
	EXPECT_EQ(gauges(Numbers(3) + 0x48, u8(0)) >> 8 & 0xff, 0);

	GuestMemory mem = Playing();
	mem.Put(Numbers(3) + 0x10, NOT_A_NUMBER);
	mem.Put(Numbers(3) + 0x14, 5.0f);
	mem.Put(Numbers(3) + 0x18, -5.0f);
	EXPECT_EQ(mem.Read(GAME)[HeroAt(3, ALLIANCE_COLOUR)] & 0xffff, 0xff00);
}

TEST(GamePanels, UltimateAllianceReadsThePowersOnTheButtons)
{
	const auto powers = [](const GuestMemory& mem) {
		const Frame f = mem.Read(GAME);
		return std::vector<s32>(f.begin() + Points + ALLIANCE_POWERS, f.begin() + Points + ALLIANCE_GOALS);
	};
	GuestMemory mem = Playing();
	const s32 ready = POWER_THERE | POWER_READY;
	EXPECT_EQ(powers(mem), (std::vector<s32>{ready | 26 * 256, 0, 80 * 256 | 1, 1})) << "one, none, one that takes too much, and the momentum is not full";
	mem.Put(Actor(1) + 0x268, 26.3f);
	mem.Put(Actor(1) + 0x404, 1.0f);
	EXPECT_EQ(powers(mem), (std::vector<s32>{26 * 256 | 1, 0, 80 * 256 | 1, ready}));

	// Half an energy goes to the even number.
	for (const auto& [cost, shown] : {std::pair(10.5f, 10), {11.5f, 12}, {17.67f, 18}, {22.33f, 22}, {5.0f, 5}})
	{
		mem.Put(VALUES + 0x4b8c + 0x1f90 + 4, cost);
		EXPECT_EQ(powers(mem)[0] / 256, shown) << cost;
	}

	// Might has no power, and neither has a button without a name.
	mem.Put<u8>(Hero(1) + 0x254 + 22, 0);
	mem.Put<u32>(Hero(1) + 0x230, 1);
	EXPECT_EQ(powers(mem)[1], 0);

	// Those of who is led.
	mem.Put<u32>(LEADERS, 0xd04);
	EXPECT_EQ(powers(mem), (std::vector<s32>{ready | 15 * 256, 0, 0, 0}));
	mem.Put<u32>(LEADERS, 0xd01);
	EXPECT_EQ(powers(mem), (std::vector<s32>{0, 0, 0, 0})) << "nothing learned";
}

TEST(GamePanels, UltimateAllianceLeavesOutAPowerThatItDoesNotFind)
{
	const auto first = [](u32 addr, auto value) {
		GuestMemory mem = Playing();
		mem.Put(addr, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		return f[Points + ALLIANCE_POWERS];
	};
	const s32 free = POWER_THERE | POWER_READY, there = free | 26 * 256;
	const u32 place = PowerName(1) & 0xff;
	EXPECT_EQ(first(0, 0), there);
	EXPECT_EQ(first(Hero(1) + 0x230, 1u), 0) << "it is not among those learned";
	EXPECT_EQ(first(TALENTS + 0x4300 + place * 4, PowerName(2)), 0) << "another talent's record";
	EXPECT_EQ(first(TALENTS + 0x4560 + 0xbe8 + 4, 0u), 0);
	EXPECT_EQ(first(TALENTS + 0x4560, 0x3fffffffu), 0) << "an empty tree";
	EXPECT_EQ(first(TALENTS + 0x2460 + place * 0x30 + 8, 0u), free) << "it has no name to look its energy up by";
	EXPECT_EQ(first(VALUES + 4, 0x3fffffffu), free);
	EXPECT_EQ(first(VALUES + 0x4b8c, 0x3fffffffu), free);
	EXPECT_EQ(first(VALUES + 0x4b8c + 0x1f90 + 4, NOT_A_NUMBER), free);
	EXPECT_EQ(first(VALUES + 0x4b8c + 0x1f90 + 4, -3.0f), free);
	EXPECT_EQ(first(VALUES + 0x4b8c + 0x1f90 + 4, 1e6f), free);

	// What looks like a talent far beyond the last one that there is room for.
	GuestMemory mem = Playing();
	mem.Put<u32>(Hero(1) + 0x230, ~0u);
	mem.Put<u16>(Hero(1) + 0x30 + 41 * 16, 1600);
	mem.Put<u16>(Hero(1) + 0x30 + 41 * 16 + 2, 1);
	EXPECT_EQ(mem.Read(GAME)[Points + ALLIANCE_POWERS], there);
	EXPECT_EQ(mem.Read(GAME)[Points + ALLIANCE_POWERS + 1], 0);

	// What looks like a branch beyond the last one that there can be.
	mem = Playing();
	mem.Put<u32>(TALENTS + 0x4560, 300);
	mem.Put<u32>(TALENTS + 0x4560 + 12 + 300 * 16 + 12, 304);
	mem.Put(TALENTS + 0x4560 + 0xbe8 + 300 * 4, PowerName(1));
	EXPECT_EQ(mem.Read(GAME)[Points + ALLIANCE_POWERS], 0);

	// A tree that goes round in a circle.
	mem = Playing();
	for (u32 i = 0; i < 5; i++)
	{
		mem.Put(TALENTS + 0x4560 + 12 + i * 16 + 4, i);
		mem.Put(TALENTS + 0x4560 + 12 + i * 16 + 8, i);
	}
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	mem = Playing();
	mem.Put<u16>(Element(1) + 12, 0xffff);
	mem.Put<u32>(Element(1) + 16 + 16, 0);
	EXPECT_EQ(mem.Read(GAME)[Points + ALLIANCE_POWERS], free) << "attributes without a name";
}

TEST(GamePanels, UltimateAllianceListsTheOpenGoals)
{
	GuestMemory mem = Playing();
	Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Goals], 3);
	EXPECT_EQ(f[Points + ALLIANCE_GOALS], 0);
	EXPECT_EQ(f[Points + ALLIANCE_GOALS + 1], 1 << 8);
	EXPECT_EQ(f[Points + ALLIANCE_GOALS + 2], s32(GOAL_EXTRA | 2 << 8 | 5)) << "what need not be met comes last";

	GuestMemory other = mem;
	other.Put<u32>(GOALS + 2 * 0x1d0 + 0x1d8, 0x254);
	EXPECT_EQ(other.Read(GAME)[Goals], 2) << "a goal of another part of the act";
	other.Put<u32>(PARTS + 16, 1);
	EXPECT_EQ(other.Read(GAME)[Goals], 0);
	other.Put<u32>(PARTS + 20, 0x7bf);
	other.Put<u32>(PARTS + 4, 0);
	other.Put<u32>(PARTS + 16, ~0u);
	EXPECT_EQ(other.Read(GAME)[Goals], 0) << "beyond the list's end";

	for (u32 i = 0; i < 80; i++)
	{
		mem.Put<u8>(GOALS + i * 0x1d0 + 0x1d6, 0);
		mem.Put<u32>(GOALS + i * 0x1d0 + 0x1d8, 0x7bf);
	}
	mem.Put<u32>(GOALS + 0x8810, ~0u);
	f = mem.Read(GAME);
	EXPECT_EQ(f[Goals], s32(ALLIANCE_GOAL_COUNT));
	EXPECT_EQ(f[Points + ALLIANCE_MARKS], 0);
	mem.Put<u32>(GOALS + 0x8810, 0);
	EXPECT_EQ(mem.Read(GAME)[Goals], 0);

	// A list without an end, and what looks like a goal beyond the last one that there is room for.
	mem = GuestMemory(Playing());
	for (u32 i = 0; i < 6; i++)
		mem.Put<u8>(STATES + 20 + i, 0x80);
	mem.Put<u32>(GOALS + 0x8810, 200);
	for (u32 i = 6; i < 200; i++)
		PutGoal(mem, i, "x", "x", 0, i < 76 ? 0x80 : 0);
	EXPECT_EQ(mem.Read(GAME)[Goals], 0);
}

TEST(GamePanels, UltimateAllianceTurnsItsMapWithTheCamera)
{
	constexpr u32 ANGLE = 0xafa318;
	GuestMemory mem = Playing();
	EXPECT_EQ(mem.Read(GAME)[Turned], 0);
	for (const auto& [quarters, turned] : {std::pair(1.0f, 900), {-.5f, -450}, {2.5f, -1350}, {3.0f, -900}})
	{
		mem.Put(ANGLE, quarters * 3.14159265f / 2);
		EXPECT_EQ(mem.Read(GAME)[Turned], turned) << quarters;
	}
	EXPECT_EQ(mem.Read(GAME)[Facing], 45) << "he himself has not turned";
	mem.Put<u32>(ANGLE, 0x7fc00000);
	EXPECT_EQ(mem.Read(GAME)[Turned], KEEPS_TURN);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
}

TEST(GamePanels, UltimateAllianceKnowsThePlaceOnTheMap)
{
	GuestMemory mem = Playing();
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[East], 420);
	EXPECT_EQ(f[North], -1702);
	EXPECT_EQ(f[Facing], 45);
	const auto facing = [&](float angle) {
		mem.Put(Actor(1) + 0x30, angle);
		return mem.Read(GAME)[Facing];
	};
	EXPECT_EQ(facing(0), 90) << "to the east";
	EXPECT_EQ(facing(3.1415927f), 270);
	EXPECT_EQ(facing(-1.5707963f), 180);
	EXPECT_EQ(facing(NOT_A_NUMBER), 0);
	EXPECT_EQ(facing(1e9f), 0);
}

TEST(GamePanels, UltimateAllianceSaysWhenThePicturesAreOthers)
{
	const GuestMemory mem = Playing();
	const Frame f = mem.Read(GAME);
	const auto changed = [&](u32 addr, auto value) {
		GuestMemory other = mem;
		other.Put(addr, value);
		const Frame g = other.Read(GAME);
		EXPECT_EQ(g[Valid], 1);
		return std::pair(g[Scene] != f[Scene], g[Unexplored] != f[Unexplored]);
	};
	EXPECT_EQ(changed(COINS, 5), std::pair(false, false));
	EXPECT_EQ(changed(LEVEL_PATH + 25, u8('c')), std::pair(true, false)) << "another part of the level";
	EXPECT_EQ(changed(Hero(0) + 0x43e, u16(9)), std::pair(true, false)) << "another hero";
	EXPECT_EQ(changed(Hero(3) + 0x254 + 66, u8('q')), std::pair(true, false)) << "another power on the last button";
	EXPECT_EQ(changed(FOG + 4 + 840, u8(1)), std::pair(false, true)) << "the last square of the map";
	EXPECT_EQ(changed(STATES + 25, u8(2)), std::pair(false, true)) << "a goal that goes on";
	EXPECT_EQ(changed(STATES + 25, u8(0x40)), std::pair(false, true)) << "a goal that is met";
	EXPECT_GT(f[Scene], 0);
	EXPECT_GE(f[Unexplored], 0);
}

TEST(GamePanels, UltimateAllianceMarksWhatTheGameMarks)
{
	GuestMemory mem = Playing();
	EXPECT_EQ(mem.Read(GAME)[Nearby], 0);
	mem.Put<s16>(FOG + 0x350, -20);
	mem.Put<s16>(FOG + 0x352, -12);
	PutFog(mem, 20 + 5, 12 + 5, true); // from 540 to 660 both ways
	PutThing(mem, 0, 600, 600, 2);
	PutThing(mem, 1, -600, 400, 4);
	PutThing(mem, 2, 600, 600, 9); // it is not explored
	PutThing(mem, 3, 665, 600, 9);
	PutThing(mem, 4, 600, 665, 0);
	mem.Put<u32>(Thing(4) + 0x6c, 0x957f10);
	PutThing(mem, 5, 0, 0, 0);
	mem.Put<u8>(Thing(5) + 0xcf, 0xcc);
	PutThing(mem, 6, 0, -40, 0);
	mem.Put<u8>(Thing(6) + 0xd0, 2);
	PutThing(mem, 7, 0, 0, 0); // of no kind that has a mark
	PutThing(mem, 8, 0, 0, 2, 0xffefffff); // not for the map
	PutThing(mem, 9, 40000, 0, 5); // too far away to tell
	PutThing(mem, 10, NOT_A_NUMBER, 0, 5);
	PutThing(mem, 11, 32000, -32000, 5);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Nearby], 7);
	const std::vector<Marked> expected = {
		{AllianceMark::Goal, 150, 150}, {AllianceMark::Person, -150, 100}, {AllianceMark::Door, 166, 150}, {AllianceMark::Door, 150, 166},
		{AllianceMark::Shield, 0, 0}, {AllianceMark::Case, 0, -10}, {AllianceMark::Goal, 8000, -8000}};
	for (u32 i = 0; i < expected.size(); i++)
		EXPECT_EQ(MarkAt(f, i), expected[i]) << i;

	mem.Put<u32>(WORLD + 0x834 + 40 * 4, 0);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 6) << "one that is gone";
	for (u32 i = 0; i < 32; i++)
		PutThing(mem, i, 0, 0, 2);
	mem.Put<u32>(MARK_COUNT, ~0u);
	EXPECT_EQ(mem.Read(GAME)[Nearby], s32(ALLIANCE_MARK_COUNT));
}

TEST(GamePanels, UltimateAllianceTreatsWhatIsBesideTheMapAsExplored)
{
	GuestMemory mem = Playing();
	std::fill_n(mem.Bytes().begin() + FOG + 4, 844, 0xff);
	for (const auto& [east, north] : {std::pair(-200.0f, 120.0f), {0.0f, -200.0f}, {82 * 120.0f, 0.0f}, {0.0f, 82 * 120.0f}})
	{
		PutThing(mem, 0, east, north, 9);
		EXPECT_EQ(mem.Read(GAME)[Nearby], 1) << east << " " << north;
	}
	PutThing(mem, 0, 81 * 120, 81 * 120, 9);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 0);
}

TEST(GamePanelArt, UltimateAllianceTakesTheHeroesFromTheirOwnPictures)
{
	const Collector out = PicturesOf(WithPictures(), DISC_PART << 3);
	std::vector<std::string> names;
	for (const Picture& p : out.pictures)
		names.push_back(p.name);
	EXPECT_EQ(names, (std::vector<std::string>{"face0", "banner0", "face1", "banner1", "power10", "power12", "power13", "face3", "banner3", "power30", "heroes", "powers"}));
	const Picture& face = *Find(out, "face1");
	ASSERT_EQ(std::pair(face.width, face.height), std::pair(64, 64));
	for (const auto& [x, y] : {std::pair(0, 0), {63, 0}, {5, 40}, {63, 63}})
		EXPECT_EQ(face.pixels[y * 64 + x], ColourAt(x, y, 64)) << "the lowest row is the first in memory";
	const Picture& banner = *Find(out, "banner0");
	ASSERT_EQ(std::pair(banner.width, banner.height), std::pair(128, 32));
	EXPECT_EQ(banner.pixels[3 * 128 + 100], ColourAt(100, 96 + 3, 128));
	const Picture& icon = *Find(out, "power12"); // the seventh icon
	ASSERT_EQ(std::pair(icon.width, icon.height), std::pair(32, 32));
	EXPECT_EQ(icon.pixels[2 * 32 + 1], ColourAt(2 * 32 + 1, 32 + 2, 128));

	EXPECT_EQ(TextsOf(out, "heroes"), (std::vector<std::string>{"Blade", "Black Panther", "", "Silver Surfer"}));
	EXPECT_EQ(TextsOf(out, "powers"), (std::vector<std::string>{"", "", "", "", "Pounce", "", "Master Hunter", "Panther's Might", "", "", "", "", "Cosmic Beam", "", "", ""}));
}

TEST(GamePanelArt, UltimateAllianceUsesTheOtherNameOfAHero)
{
	GuestMemory mem = WithPictures();
	PutText(mem, Hero(1) + 0x32e, "Black Panther who has a name of more than 31 letters");
	EXPECT_EQ(TextsOf(PicturesOf(mem), "heroes")[1], "Black Panther who has a name of");
}

TEST(GamePanelArt, UltimateAllianceWaitsForTheHeroesPictures)
{
	const auto missing = [](u32 addr, u32 value, const char* what) {
		GuestMemory mem = WithPictures();
		mem.Put(addr, value);
		const Collector out = PicturesOf(mem);
		EXPECT_EQ(Find(out, "face0"), nullptr) << what;
		EXPECT_EQ(Find(out, "heroes"), nullptr) << what << ": the page hides the game's rings when it has this";
		EXPECT_NE(Find(out, "letters"), nullptr) << what;
	};
	EXPECT_EQ(Find(PicturesOf(GuestMemory()), "heroes"), nullptr) << "nobody";
	const u32 model = Look(21), face = Look(1), icons = Look(5);
	missing(FRAMES + 0x454, 0, "the display does not have the face yet");
	missing(model, 0x958a84, "not a model");
	missing(model + 0x104, 0, "a model without parts");
	missing(model + 0x308, 2, "the part is beyond the end of the list");
	missing(model + 0x310, 0, "no list");
	missing(model + 0x600, 0, "no part has a picture");
	missing(face, 0, "not what has a picture");
	missing(face + 0x100, 0, "not a picture");
	missing(face + 0x108, 0, "no width");
	missing(face + 0x108, 513, "too wide");
	missing(face + 0x10c, 0, "no height");
	missing(face + 0x10c, 513, "too high");
	missing(face + 0x134, 0, "no pixels");
	missing(icons + 0x134, 0x01fff000, "pixels that go on beyond the end of memory");
	missing(face + 0x144, 0, "no palette");
	missing(model + 0x810, 0, "no style");
	missing(model + 0x700, 0, "not a style");
	missing(icons, 0, "no icons");

	GuestMemory mem = WithPictures();
	mem.Put<u32>(Look(21) + 0x308, ~0u);
	EXPECT_NE(Find(PicturesOf(mem), "face0"), nullptr) << "a long list";
	std::swap_ranges(&mem.Bytes()[Look(21) + 0x408], &mem.Bytes()[Look(21) + 0x40c], &mem.Bytes()[Look(21) + 0x400 + 20 * 4]);
	EXPECT_EQ(Find(PicturesOf(mem), "face0"), nullptr) << "too far down the list";
	mem = WithPictures();
	PutText(mem, Element(1) + 0x100 + 0x41 + 0x20, "12");
	EXPECT_EQ(Find(PicturesOf(mem), "power10"), nullptr) << "an icon that the picture does not have";
	EXPECT_NE(Find(PicturesOf(mem), "power12"), nullptr);
	PutText(mem, Element(1) + 0x100 + 0x41 + 0x20, "-");
	EXPECT_EQ(Find(PicturesOf(mem), "power10"), nullptr) << "not a number";
}

TEST(GamePanelArt, UltimateAllianceSetsTheLettersSideBySide)
{
	const Collector out = PicturesOf(WithPictures(), DISC_PART << 4);
	ASSERT_EQ(out.pictures.size(), 3u);
	const Picture &small = *Find(out, "letters"), &large = *Find(out, "capitals"), &display = *Find(out, "display");
	ASSERT_EQ(std::pair(small.width, small.height), std::pair(16 * 20, 6 * 20));
	ASSERT_EQ(std::pair(large.width, large.height), std::pair(16 * 32, 3 * 48));
	ASSERT_EQ(std::pair(display.width, display.height), std::pair(512, 256));
	EXPECT_EQ(display.pixels[7 * 512 + 9], ColourAt(9, 7, 256));

	// A is the second in the third row. It stands on the line that is 14 below the top, and rises 11 from there.
	const auto at = [&](int cell_x, int cell_y, int x, int y) { return small.pixels[(cell_y * 20 + y) * 320 + cell_x * 20 + x]; };
	EXPECT_EQ(at(1, 2, 0, 3), ColourAt(128, 32, 128));
	EXPECT_EQ(at(1, 2, 13, 15), ColourAt(128 + 13, 32 + 12, 128));
	EXPECT_EQ(at(1, 2, 0, 2), 0u);
	EXPECT_EQ(at(1, 2, 14, 3), 0u);
	EXPECT_EQ(at(1, 2, 0, 16), 0u);
	for (int cell = 1; cell <= 3; cell++)
		EXPECT_EQ(at(cell, 0, 1, 4), 0u) << "a letter that cannot be, " << cell;
	EXPECT_EQ(at(14, 5, 0, 0), ColourAt(64, 64, 128)) << "it stays in its cell";
	EXPECT_EQ(large.pixels[4 * 512 + 32], ColourAt(0, 128, 256)) << "B is the second";

	GuestMemory mem = WithPictures();
	mem.Put<u32>(Look(31), 0);
	EXPECT_TRUE(PicturesOf(mem, DISC_PART << 4).pictures.empty());
	mem = WithPictures();
	mem.Put<u32>(SHEET, 0);
	EXPECT_TRUE(PicturesOf(mem, DISC_PART << 4).pictures.empty());
}

TEST(GamePanelArt, UltimateAllianceDrawsTheMap)
{
	const GuestMemory mem = WithMap();
	const std::optional<MapPicture> map = MapOf(mem);
	ASSERT_TRUE(map);
	EXPECT_EQ(map->west, -780) << "a margin of 60";
	EXPECT_EQ(map->north, -180);
	EXPECT_EQ(map->step, 4);
	EXPECT_EQ(std::pair(map->picture.width, map->picture.height), std::pair(600 / 4 + 1, 360 / 4 + 1));
	EXPECT_EQ(map->At(-750, -300), 0u) << "beside it";
	EXPECT_EQ(map->At(-600, -220), 0u) << "above it";
	// All is explored, so it is white, and as bright as its points.
	EXPECT_EQ(map->At(-600, -360) & 0xffffff, 0xffffffu);
	EXPECT_NEAR(map->At(-718, -360) >> 24, 255, 3);
	EXPECT_NEAR(map->At(-600, -470) >> 24, 178, 4);
	EXPECT_NEAR(map->At(-481, -250) >> 24, 100, 4);
	EXPECT_NEAR(map->At(-242, -300) >> 24, 255, 4);
	for (float east = -718; east < -242; east += 7)
	{
		for (float north = -478; north < -242; north += 7)
			ASSERT_GE(map->At(east, north) >> 24, 99u) << "a hole at " << east << " " << north;
	}
}

TEST(GamePanelArt, UltimateAllianceDrawsOnlyWhatIsExplored)
{
	// The squares of the explored part lie around the corners of the map's: this one around the points in the east.
	GuestMemory mem = WithMap();
	PutFog(mem, 4, 0, true);
	PutFog(mem, 4, 1, true);
	PutFog(mem, 4, 2, true);
	std::optional<MapPicture> map = MapOf(mem);
	ASSERT_TRUE(map);
	EXPECT_LT(map->At(-244, -300) >> 24, 5u) << "not explored";
	EXPECT_GE(map->At(-718, -360) & 0xff, 0xfcu) << "far from it";
	const u32 edge = map->At(-478, -360);
	EXPECT_NEAR(edge >> 24, 100, 6);
	EXPECT_NEAR(edge >> 16 & 0xff, 0xd0, 3) << "red beside it";
	EXPECT_NEAR(edge & 0xff, 0x28, 6);

	// Nothing of it.
	for (s32 x = 0; x < 6; x++)
	{
		for (s32 y = 0; y < 6; y++)
			PutFog(mem, x, y, true);
	}
	EXPECT_FALSE(MapOf(mem));
	EXPECT_TRUE(PicturesOf(mem, DISC_PART << 1).pictures.empty());

	// Only one of the two squares: the picture is no larger than that.
	mem = WithMap();
	for (s32 y = 0; y < 3; y++)
	{
		for (s32 x = 2; x < 5; x++)
			PutFog(mem, x, y, true);
	}
	map = MapOf(mem);
	ASSERT_TRUE(map);
	EXPECT_EQ(map->picture.width, 360 / 4 + 1);
}

TEST(GamePanelArt, UltimateAllianceSeesTheEdgeFromTwoSquaresAway)
{
	const auto red_at = [](std::initializer_list<std::pair<s32, s32>> hidden) {
		GuestMemory mem = WithMap();
		// The grid's corner goes to the middle, so that all neighbours are on the map.
		for (u32 square = 0; square < 2; square++)
		{
			mem.Put<u32>(GRID + square * 41 * 4, ~0u);
			mem.Put(GRID + ((square + 5) * 41 + 5) * 4, STRIPS + square * 0x100);
		}
		mem.Put<s16>(CORNER, -8);
		mem.Put<s16>(CORNER + 2, -7);
		for (const auto& [x, y] : hidden)
			PutFog(mem, 10 + x, 10 + y, true);
		const std::optional<MapPicture> map = MapOf(mem);
		return map && (map->At(-716, -476) & 0xff) < 0x80; // the lower left point, which is the square 10, 10
	};
	EXPECT_FALSE(red_at({}));
	for (const auto& near_by : {std::pair(-1, 0), {0, -1}, {1, 0}, {0, 1}, {-2, 0}, {0, -2}, {2, 0}, {0, 2}, {1, 1}, {-1, 1}, {1, -1}, {-1, -1}})
		EXPECT_TRUE(red_at({near_by})) << near_by.first << " " << near_by.second;
	EXPECT_FALSE(red_at({{-3, 0}, {0, -3}, {-2, -1}, {-1, -2}, {3, 0}, {2, 1}})) << "too far away";
}

TEST(GamePanelArt, UltimateAllianceShowsTheBrighterOfTwoFloors)
{
	GuestMemory mem = WithMap();
	std::copy_n(&mem.Bytes()[POINTS], 4 * 6, &mem.Bytes()[POINTS + 6 * 6]);
	for (u32 i = 0; i < 4; i++)
	{
		mem.Put<u8>(POINTS + (6 + i) * 6 + 4, 10);
		mem.Put<u16>(STRIPS + 0x100 + 2 + i * 2, 6 + i);
	}
	const std::optional<MapPicture> map = MapOf(mem);
	ASSERT_TRUE(map);
	EXPECT_NEAR(map->At(-600, -470) >> 24, 178, 4);
}

TEST(GamePanelArt, UltimateAllianceMakesALargeMapFit)
{
	GuestMemory mem = WithMap();
	mem.Put<s16>(POINTS + 4 * 6, 9000);
	mem.Put<s16>(POINTS + 5 * 6, 9000);
	const std::optional<MapPicture> map = MapOf(mem);
	ASSERT_TRUE(map);
	EXPECT_EQ(map->picture.width, 1001);
	EXPECT_NEAR(map->step, 9.84f, .001f);
}

TEST(GamePanelArt, UltimateAllianceGoesOnWithoutAMap)
{
	const auto none = [](u32 addr, auto value, const char* what) {
		GuestMemory mem = WithMap();
		mem.Put(addr, value);
		EXPECT_FALSE(MapOf(mem)) << what;
	};
	none(SURFACE + 0x10, 0u, "no points");
	none(SURFACE + 0x14, 0u, "no grid");
	none(STRIPS + 2, u16(0x4000), "more points than there can be");

	GuestMemory beyond = WithMap();
	beyond.Put<u32>(SURFACE + 0x10, 0x01fff000);
	beyond.Put<u16>(STRIPS + 2, 1000);
	EXPECT_FALSE(MapOf(beyond)) << "points that go on beyond the end of memory";

	const auto one = [](u32 addr, auto value, const char* what) {
		GuestMemory mem = WithMap();
		mem.Put<u16>(0x01ffff00, 0x800);
		mem.Put(addr, value);
		const std::optional<MapPicture> map = MapOf(mem);
		ASSERT_TRUE(map) << what;
		EXPECT_EQ(map->picture.width, 360 / 4 + 1) << what;
	};
	one(GRID + 41 * 4, 0x01ffff00u, "a strip at the end of memory");
	one(GRID + 41 * 4, 0u, "no strip");
	one(STRIPS + 0x100, u16(2), "too short for a triangle");
	one(STRIPS + 0x100, u16(0x1001), "too long");
}

TEST(GamePanelArt, UltimateAllianceWritesDownTheGoals)
{
	const GuestMemory mem = Playing();
	const std::vector<std::string> expected = {"Stark Tower", "To Battle a God", "Defeat Dr. Doom.", "Survive", "Hold out.", "Find it", "2 of 5 found"};
	EXPECT_EQ(TextsOf(PicturesOf(mem, DISC_PART << 2), "goals"), expected);

	GuestMemory wide = mem;
	const std::string line(159, 'x');
	PutText(wide, GOALS + 2 * 0x1d0 + 0x103, line);
	EXPECT_EQ(TextsOf(PicturesOf(wide), "goals")[2], line);
	wide.Put<u32>(GOALS + 0x8810, 0);
	EXPECT_EQ(TextsOf(PicturesOf(wide), "goals"), std::vector<std::string>{"Stark Tower"});
	PutGoal(wide, 0, "One", "%d are left, %s", 0, 3);
	wide.Put<u32>(GOALS + 0x8810, 1);
	EXPECT_EQ(TextsOf(PicturesOf(wide), "goals")[2], "3 are left, %s");
	wide.Put<u8>(LEVEL_PATH, 0);
	EXPECT_EQ(Find(PicturesOf(wide), "goals"), nullptr) << "no level";
}

TEST(GamePanels, UltimateAllianceTakesTheRingsTheCoinsAndTheMapOff)
{
	struct Word
	{
		u32 items, address, shown, hidden;
	};
	constexpr Word words[] = {
		{Bit(Item::Party) | Bit(Item::Magic), 0x7e87b4, 0x10200005, 0x10000007},
		{Bit(Item::Money), 0x7ed0d0, 0x24110002, 0x24110001},
		{Bit(Item::Map), 0x515a4c, 0x0002282b, 0x0000282d},
	};
	GuestMemory mem = Playing();
	std::vector<u8> memory = mem.Bytes();
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, memory, ~0u, false)) << "the program is another one";

	for (const Word& word : words)
		mem.Put(word.address, word.shown);
	ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());
	memory = mem.Bytes();
	const auto expect = [&](u32 hidden, const char* what) {
		for (const Word& word : words)
		{
			u32 now;
			std::memcpy(&now, &memory[word.address], 4);
			EXPECT_EQ(now, hidden & word.items ? word.hidden : word.shown) << what << " " << std::hex << word.address;
		}
	};
	for (const Word& word : words)
	{
		EXPECT_TRUE(display.Update(GAME, memory, word.items, false));
		expect(word.items, "one alone");
	}
	EXPECT_TRUE(display.Update(GAME, memory, Bit(Item::Party), false));
	expect(0, "the powers are drawn with the rings");

	// A state that was saved with all of them off.
	for (const Word& word : words)
		mem.Put(word.address, word.hidden);
	memory = mem.Bytes();
	OwnDisplay loaded = AfterLoading();
	EXPECT_TRUE(loaded.Update(GAME, memory, 0, false));
	expect(0, "as the game has them");
}

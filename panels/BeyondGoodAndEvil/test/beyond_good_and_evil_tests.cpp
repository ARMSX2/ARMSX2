// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "panels/BeyondGoodAndEvil/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include "GamePanels/Panel.h"

#include <algorithm>
#include <bit>
#include <map>
#include <string>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::BeyondGoodAndEvil;
	constexpr u32 WORLD = 0x900000, DISPLAY = 0x920000, NOTES = 0x930000, MAP = 0x940000; // the variables of four scripts
	constexpr u32 LISTS = 0x72cd00, NAMES = 0x49018776, JADE = 0x800000, HEARTS = 0x801000, FRIEND_HEARTS = 0x802000;
	constexpr u32 FLOOR = 0x950000, LOOK = 0x951000, VISUAL = 0x952000, BOUND = 0x953000, MODEL = 0x954000, COLORS = 0x955000, PIECES = 0x956000;
	constexpr u32 CORNERS = 0x957000, PARTS = 0x958000, STRIP = 0x959000, ORDER = 0x95a000, OF_PIECE = 0x95b000;

	/// Something that the game finds by its number.
	void PutNumbered(GuestMemory& mem, u32 number, u32 object)
	{
		const u32 list = LISTS + ((number + (number >> 8)) & 0xff) * 16, entries = 0x820000 + ((number + (number >> 8)) & 0xff) * 0x100;
		mem.Put<u32>(list, entries);
		mem.Put<u32>(list + 4, 2);
		mem.Put<u32>(entries, 7); // another one before it
		mem.Put<u32>(entries + 4, 0x700000);
		mem.Put<u32>(entries + 8, number);
		mem.Put<u32>(entries + 12, object);
	}

	/// A script at a place of its own with its variables.
	void PutScript(GuestMemory& mem, u32 script, u32 variables) { mem.Put(script + 0x44, variables); }

	/// An object whose script has these variables.
	void PutObject(GuestMemory& mem, u32 object, u32 variables)
	{
		mem.Put(object + 0x18, object + 0x100);
		mem.Put(object + 0x104, object + 0x200);
		PutScript(mem, object + 0x200, variables);
	}

	void PutTexts(GuestMemory& mem, u32 group, u32 at, u32 count, const std::map<u32, std::string>& texts)
	{
		PutNumbered(mem, group, at);
		mem.Put(at + 4, count);
		mem.Put(at + 8, at + 0x100);
		mem.Put(at + 12, at + 0x1000);
		u32 put = 1; // the first byte is an empty text
		for (const auto& [number, text] : texts)
		{
			mem.Put(at + 0x100 + number * 4, put);
			std::memcpy(&mem.Bytes()[at + 0x1000 + put], text.c_str(), text.size() + 1);
			put += static_cast<u32>(text.size()) + 1;
		}
	}

	void PutThing(GuestMemory& mem, u32 thing, u32 count) { mem.Put(WORLD + 0x5d0 + (8 * 50 + thing) * 4, count); }
	void PutFlag(GuestMemory& mem, u32 flag, bool set = true)
	{
		u32 word;
		std::memcpy(&word, &mem.Bytes()[WORLD + 0x118c + flag / 32 * 4], 4);
		mem.Put(WORLD + 0x118c + flag / 32 * 4, set ? word | 1u << flag % 32 : word & ~(1u << flag % 32));
	}

	constexpr u32 PIECE = 1000; // the first flag for a piece of the map

	/// On the second of three floors, of which she knows one piece, with somebody beside her.
	GuestMemory Playing()
	{
		GuestMemory mem;
		mem.Put<u32>(0xb98900, 0x810000);
		PutScript(mem, 0x810000, WORLD);
		PutNumbered(mem, 0x6c00ad99, 0x811000);
		PutScript(mem, 0x811000, DISPLAY);
		mem.Put<u32>(DISPLAY + 0x204, 1);
		mem.Put<u32>(DISPLAY + 0x8d4, 1);
		mem.Put<u32>(DISPLAY + 0x864, 8);
		mem.Put<u32>(DISPLAY + 0x86c, 1);
		mem.Put<u32>(DISPLAY + 0x1c0, 30);
		mem.Put<u32>(DISPLAY + 0x6ec, 0xc020);
		mem.Put<u32>(DISPLAY + 0x6ec + 18 * 4, 0xe043);
		mem.Put<u32>(DISPLAY + 0x6ec + 30 * 4, 0xc028);

		mem.Put(WORLD + 0x480 + 8 * 4, 90.0f);
		mem.Put(WORLD + 0x44c + 8 * 4, 160.0f);
		mem.Put(WORLD + 0x480 + 1 * 4, 40.0f);
		mem.Put(WORLD + 0x44c + 1 * 4, 80.0f);
		mem.Put<s32>(WORLD + 0x4b0, 8693);
		mem.Put<s32>(WORLD + 0x472c, 17);
		mem.Put<u32>(WORLD + 0x17f4, 9);
		mem.Put<u32>(WORLD + 0x17f4 + 55 * 4, 11);
		mem.Put<u32>(WORLD + 0x17f4 + 56 * 4, 1); // no animal
		PutTexts(mem, NAMES, 0x830000, 50, {{0, "Camera"}, {18, "Animal detector"}, {30, "Starkos"}, {45, "Pearls"}});
		PutThing(mem, 0, 1);
		PutThing(mem, 7, 1); // it has no name
		PutThing(mem, 18, 1);
		PutThing(mem, 30, 20);
		PutThing(mem, 45, 17);

		mem.Put<u32>(WORLD + 4, 170);
		mem.Put<u32>(WORLD + 0x3f20 + 3 * 4, 170);
		PutTexts(mem, 0x2600063e, 0x840000, 20, {{3, "Transmitter entrance"}});
		mem.Put<u32>(WORLD + 0x3f14, 0x812000);
		PutObject(mem, 0x812000, NOTES);
		mem.Put<u32>(NOTES + 0x596c, 1);
		mem.Put<u32>(NOTES + 0x5974, 28);
		PutTexts(mem, 0x49018e23, 0x850000, 100, {{28, "DomZ"}, {78, "Free the victims\r\nfrom the \\cFFFFFF00\\DomZ priest\\cFFFFFFFF\\."}});

		mem.Put(WORLD + 0x3e0 + 8 * 4, JADE);
		mem.Put(JADE + 0xc, JADE + 0x100);
		mem.Put(JADE + 0x110, std::array<float, 2>{0, 1}); // she looks against this
		mem.Put(JADE + 0x130, std::array<float, 2>{50, 100});
		mem.Put<u32>(WORLD + 0x418 + 8 * 4, 1);
		mem.Put<u32>(WORLD + 0x117c, 0x813000);
		PutObject(mem, 0x813000, MAP);
		mem.Put(MAP + 4, PIECE);
		mem.Put<u32>(MAP + 0x30, 3);
		mem.Put(MAP + 0x38, std::array<u32, 4>{FLOOR, FLOOR, FLOOR, FLOOR});
		mem.Put<u32>(MAP + 0x270, 3);
		mem.Put(MAP + 0x37c, std::array<u32, 3>{0, 1, 1});
		PutFlag(mem, PIECE + 1);
		// Machines in the room that she knows, in the other one, on another floor, and beside the rooms.
		mem.Put<u32>(MAP + 0x1bf4, 4);
		mem.Put(MAP + 0x1bfc, std::array<float, 12>{30, 15, 1, 90, 15, 1, 30, 15, 2, 30, 30, 1});
		mem.Put<u32>(MAP + 0x580, 2);
		mem.Put(MAP + 0x588, std::array<u32, 2>{169, 170});
		mem.Put(MAP + 0x5cc + 12, std::array<float, 2>{20, 40});

		mem.Put(FLOOR + 0x14, LOOK);
		mem.Put(LOOK, VISUAL);
		mem.Put(LOOK + 8, BOUND);
		mem.Put(BOUND + 8, std::array<float, 2>{1, 0});
		mem.Put(BOUND + 0x18, std::array<float, 2>{0, 1});
		mem.Put(BOUND + 0x38, std::array<float, 2>{10, 5});
		mem.Put(VISUAL, MODEL);
		mem.Put(VISUAL + 0xc, COLORS);
		mem.Put(FLOOR + 0x18, FLOOR + 0x100);
		mem.Put(FLOOR + 0x11c, FLOOR + 0x200);
		mem.Put(FLOOR + 0x208, PIECES);
		mem.Put<u32>(PIECES + 0x204, 8);
		mem.Put(PIECES + 0x208, OF_PIECE);
		mem.Put(OF_PIECE, std::array<u8, 8>{2, 2, 2, 2, 3, 3, 3, 3});
		mem.Put<u32>(MODEL + 8, 8);
		mem.Put(MODEL + 0xc, CORNERS);
		mem.Put<u32>(MODEL + 0x24, 1);
		mem.Put(MODEL + 0x28, PARTS);
		mem.Put(PARTS + 28, STRIP);
		mem.Put<u32>(STRIP, 8);
		mem.Put(STRIP + 4, ORDER);
		mem.Put(ORDER, std::array<u16, 8>{0, 1, 2, 3, 0x8004, 0x8005, 6, 7});
		// Two rooms of 40 by 20, of which she knows the left one.
		const float corners[8][2] = {{0, 0}, {40, 0}, {0, 20}, {40, 20}, {60, 0}, {100, 0}, {60, 20}, {100, 20}};
		mem.Put<u32>(COLORS, 8);
		for (u32 i = 0; i < 8; i++)
		{
			mem.Put(CORNERS + i * 16, std::array<float, 3>{corners[i][0], corners[i][1], 0});
			mem.Put<u32>(COLORS + 4 + i * 4, 0xffc8c8c8);
		}
		return mem;
	}

	Collector FromMemory(const GuestMemory& mem)
	{
		Collector out;
		std::vector<Snapshot> shots = TexturesInMemory(GAME, AllParts(GAME));
		CaptureMain(shots, mem.Bytes());
		PublishTextures(shots, out.Sink());
		return out;
	}

	/// The numbers in a picture that stands for some.
	std::vector<u32> NumbersOf(const Picture& picture)
	{
		std::vector<u32> numbers;
		for (size_t i = 0; i + 1 < picture.pixels.size(); i += 2)
			numbers.push_back(picture.pixels[i] << 16 | (picture.pixels[i + 1] & 0xffff));
		return numbers;
	}

	const Picture* Named(const Collector& c, std::string_view name)
	{
		const auto found = std::ranges::find_if(c.pictures, [&](const Picture& p) { return p.name == name; });
		return found == c.pictures.end() ? nullptr : &*found;
	}

	std::vector<std::string> LinesOf(const GuestMemory& mem)
	{
		const Collector out = FromMemory(mem);
		const Picture* const texts = Named(out, "texts");
		std::vector<std::string> lines;
		if (!texts)
			return lines;
		const std::vector<u32> words = NumbersOf(*texts);
		for (size_t i = 0; i < words.size(); i += 40)
			lines.emplace_back(reinterpret_cast<const char*>(&words[i]));
		return lines;
	}

	std::vector<s32> PointsOf(const Frame& f, u32 from, u32 count) { return {&f[Points + from], &f[Points + from] + count}; }
	using Values = std::vector<s32>;
} // namespace

TEST(BeyondGoodAndEvil, ReadsWhatSheHas)
{
	const Frame f = Playing().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Health], 5) << "a part of a half heart is one";
	EXPECT_EQ(f[Capacity], 8);
	EXPECT_EQ(f[Money], 8693);
	EXPECT_EQ(f[Held], 30);
	EXPECT_EQ(f[BagRows], 3);
	EXPECT_EQ(PointsOf(f, 0, 10), (Values{8, 1, 2, 4, 17, 3, 2, 0x20 | 1 << 16, 0x143 | 1 << 16, 0x228 | 20 << 16}));
	EXPECT_EQ(f[Storey], 1);
	EXPECT_EQ(f[East], (50 - 20 - 10) * 16);
	EXPECT_EQ(f[North], (100 - 40 - 5) * 16);
	EXPECT_EQ(std::abs(f[Facing]), 180);
	EXPECT_GT(f[Mapped], 0);
	EXPECT_GT(f[Words], 0);
}

TEST(BeyondGoodAndEvil, TurnsWithThePartOfTheMap)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(DISPLAY + 0x204, 2); // she looks through her camera
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	mem.Put<u32>(MAP + 0x690 + 4, 1);
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[East], (60 - 10) * 16);
	EXPECT_EQ(f[North], (-30 - 5) * 16);
	EXPECT_EQ(f[Facing], -90);
	mem.Put<u32>(MAP + 0x690 + 4, 2);
	f = mem.Read(GAME);
	EXPECT_EQ(f[East], (-60 - 10) * 16);
	EXPECT_EQ(f[North], (30 - 5) * 16);
	EXPECT_EQ(f[Facing], 90);

	mem.Put(JADE + 0x110, std::array<float, 2>{1, 0});
	EXPECT_EQ(std::abs(mem.Read(GAME)[Facing]), 180);
	mem.Put(JADE + 0x110, std::array<float, 2>{0, 1});

	// In some places she is always at one spot.
	mem.Put<u32>(MAP + 0x6d4 + 4, 1);
	f = mem.Read(GAME);
	EXPECT_EQ(f[East], (20 - 10) * 16);
	EXPECT_EQ(f[North], (40 - 5) * 16);
	EXPECT_EQ(std::abs(f[Facing]), 180);

	// A place that the map does not have is where the world has it.
	mem.Put<u32>(WORLD + 4, 171);
	f = mem.Read(GAME);
	EXPECT_GT(f[Mapped], 0);
	EXPECT_EQ(f[East], (50 - 10) * 16);
	EXPECT_EQ(f[North], (100 - 5) * 16);

	// And the game can show the whole map turned.
	mem.Put(MAP + 0x1cb4, -1.5707964f);
	f = mem.Read(GAME);
	EXPECT_NEAR(f[East], 95 * 16, 1);
	EXPECT_NEAR(f[North], -40 * 16, 1);
	EXPECT_EQ(f[Facing], -90);
	mem.Put(MAP + 0x1cb4, std::numeric_limits<float>::quiet_NaN());
	EXPECT_EQ(mem.Read(GAME)[East], (50 - 10) * 16);
}

TEST(BeyondGoodAndEvil, FollowsWhoIsThere)
{
	GuestMemory mem = Playing();
	mem.Put<s32>(DISPLAY + 0x86c, -1);
	EXPECT_EQ(PointsOf(mem.Read(GAME), 1, 3), (Values{-1, 0, 0}));
	mem.Put<s32>(DISPLAY + 0x86c, 12);
	EXPECT_EQ(PointsOf(mem.Read(GAME), 1, 3), (Values{-1, 0, 0}));
	mem.Put<s32>(DISPLAY + 0x86c, 1);
	mem.Put(WORLD + 0x480 + 1 * 4, 999.0f);
	EXPECT_EQ(PointsOf(mem.Read(GAME), 1, 3), (Values{1, 4, 4}));
	mem.Put(WORLD + 0x44c + 1 * 4, 9999.0f);
	EXPECT_EQ(PointsOf(mem.Read(GAME), 1, 3), (Values{1, 50, 100}));
	mem.Put(WORLD + 0x480 + 8 * 4, 500.0f);
	EXPECT_EQ(mem.Read(GAME)[Health], 8);
	mem.Put(WORLD + 0x480 + 8 * 4, std::numeric_limits<float>::quiet_NaN());
	EXPECT_EQ(mem.Read(GAME)[Health], 0);

	// In a vehicle the display has that one's hearts and things.
	mem.Put<u32>(DISPLAY + 0x864, 9);
	mem.Put<u32>(DISPLAY + 0x1c0, 18);
	mem.Put<u32>(WORLD + 0x5d0 + (9 * 50 + 18) * 4, 10);
	mem.Put(WORLD + 0x480 + 9 * 4, 220.0f);
	mem.Put(WORLD + 0x44c + 9 * 4, 320.0f);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Health], 11);
	EXPECT_EQ(f[Capacity], 16);
	EXPECT_EQ(f[Points], 9);
	EXPECT_EQ(PointsOf(f, HILLYS_THINGS, 2), (Values{0x343 | 10 << 16, 0}));
	EXPECT_EQ(LinesOf(mem).at(7), "Animal detector");
	EXPECT_EQ(LinesOf(mem).size(), 8u);
	EXPECT_EQ(f[Mapped], 0) << "it is not on the map";
}

TEST(BeyondGoodAndEvil, HasNothingOutsideThePlay)
{
	GuestMemory good = Playing();
	good.Put(WORLD + 0x44c + 12 * 4, 160.0f); // what comes after the twelve
	good.Put(WORLD + 0x44c, 160.0f); // somebody else
	ExpectRejected<u32>(good, GAME, DISPLAY + 0x8d4, 0, "a film");
	ExpectRejected<u32>(good, GAME, DISPLAY + 0x204, 4, "the game's menu");
	ExpectRejected<u32>(good, GAME, DISPLAY + 0x864, 12, "nobody");
	ExpectRejected<u32>(good, GAME, LISTS + ((0x6c00ad99 + 0x6c00ad) & 0xff) * 16 + 4, 1, "the title, without a display");
	ExpectRejected(good, GAME, WORLD + 0x44c + 8 * 4, 0.0f, "no hearts to have");
	ExpectRejected(good, GAME, WORLD + 0x44c + 8 * 4, 5000.0f, "too many");
	for (const u32 pointer : {0xb98900u, 0x810044u, 0x811044u, LISTS + ((0x6c00ad99 + 0x6c00ad) & 0xff) * 16})
	{
		for (const u32 wild : {0u, 3u, 0x1fffffcu, 0xfffffff0u})
			ExpectRejected<u32>(good, GAME, pointer, wild, "a pointer to nowhere");
	}
}

TEST(BeyondGoodAndEvil, HasNoMapWithoutOne)
{
	const auto without = [](u32 at, auto value) {
		GuestMemory mem = Playing();
		mem.Put(at, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		EXPECT_EQ(f[Mapped], 0) << std::hex << at;
		EXPECT_EQ(f[East], 0);
		return FromMemory(mem);
	};
	without(JADE + 0xc, 0u);
	without(JADE + 0x130, std::numeric_limits<float>::quiet_NaN());
	without(JADE + 0x134, 1e9f);
	without(JADE + 0x110, std::numeric_limits<float>::infinity());
	EXPECT_EQ(Named(without(WORLD + 0x117c, 0u), "map"), nullptr) << "the game has none";
	EXPECT_EQ(Named(without(WORLD + 0x418 + 8 * 4, 3u), "map"), nullptr) << "a floor that is none";
	EXPECT_EQ(Named(without(WORLD + 0x418 + 8 * 4, 0xffffffffu), "map"), nullptr);
	EXPECT_EQ(Named(without(WORLD + 0x418 + 8 * 4, 0u), "map"), nullptr) << "she knows nothing of it";
	EXPECT_EQ(Named(without(MAP + 0x30, 17u), "map"), nullptr) << "too many floors";
	EXPECT_EQ(Named(without(MAP + 0x38 + 4, 0x1fffffcu), "map"), nullptr);
	// The page takes the map of the place before off, and does not ask again and again.
	const std::vector<std::string> gone{"layout", "map"};
	EXPECT_EQ(without(WORLD + 0x117c, 0u).gone, gone);
	EXPECT_EQ(without(WORLD + 0x418 + 8 * 4, 0u).gone, gone);
	EXPECT_TRUE(FromMemory(Playing()).gone.empty());
	GuestMemory mem = Playing();
	mem.Put<u32>(MAP + 4, 0x2000);
	std::fill_n(mem.Bytes().begin() + WORLD + 0x118c + 0x400, 64, u8{0xff});
	EXPECT_EQ(mem.Read(GAME)[Mapped], 0) << "flags outside their list";
	mem = Playing();
	mem.Put<u32>(MAP + 0x380, 3);
	mem.Put<u32>(WORLD + 0x418 + 8 * 4, 3);
	EXPECT_EQ(mem.Read(GAME)[Mapped], 0) << "a piece of a floor that is none";
}

TEST(BeyondGoodAndEvil, HasTheTexts)
{
	GuestMemory mem = Playing();
	EXPECT_EQ(LinesOf(mem), (std::vector<std::string>{"Transmitter entrance", "DomZ", "Free the victims from the DomZ priest.", "", "", "", "", "Camera", "Animal detector", "Starkos"}));
	const s32 words = mem.Read(GAME)[Words];
	mem.Put<u32>(NOTES + 0x5974, 29);
	EXPECT_NE(mem.Read(GAME)[Words], words);
	for (u32 i = 0; i < 8; i++)
	{
		mem.Put<u8>(0x841000 + 1, static_cast<u8>('a' + i));
		EXPECT_EQ(mem.Read(GAME)[Words] & 0x80000001, 1u) << "never 0 and never below it";
	}

	mem = Playing();
	mem.Put<u32>(NOTES + 0x596c, 0);
	EXPECT_EQ(LinesOf(mem)[1], "") << "what was to do before";
	mem.Put<u32>(NOTES + 0x596c, 99);
	mem.Put(NOTES + 0x5974, std::array<u32, 5>{49, 50, 0xffffffff, 28, 28});
	mem.Put<u32>(0x850100 + 50 * 4, 1); // the long text of the first one
	EXPECT_EQ(LinesOf(mem).size(), 10u);
	EXPECT_EQ(LinesOf(mem)[3], "") << "not among the short ones";
	mem.Put<u32>(WORLD + 0x3f14, 0);
	mem.Put<u32>(WORLD + 4, 9999);
	EXPECT_EQ(LinesOf(mem)[0], "");
	EXPECT_EQ(LinesOf(mem)[1], "");

	mem = Playing();
	PutTexts(mem, 0x2600063e, 0x840000, 20, {{3, " \r\n" + std::string(300, 'x')}});
	EXPECT_EQ(LinesOf(mem)[0], " " + std::string(158, 'x'));
	mem.Put<u32>(0x840004, 3);
	EXPECT_EQ(LinesOf(mem)[0], "") << "more texts than there are";
	mem.Put<u32>(0x840004, 0xffffffff);
	mem.Put<u32>(0x840100 + 12, 0x7fffffff);
	EXPECT_EQ(LinesOf(mem)[0], "");
	mem.Put<u32>(DISPLAY + 0x8d4, 0);
	EXPECT_TRUE(FromMemory(mem).pictures.empty()) << "nothing in a film";
}

TEST(BeyondGoodAndEvil, EndsItsLists)
{
	GuestMemory mem = Playing();
	std::map<u32, std::string> names;
	for (u32 i = 0; i < 50; i++)
	{
		names[i] = "thing";
		PutThing(mem, i, 123456);
	}
	PutTexts(mem, NAMES, 0x830000, 50, names);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[BagRows], 40);
	EXPECT_EQ(f[Points + HILLYS_THINGS] >> 16, 9999);
	EXPECT_EQ(f[Points + HILLYS_THINGS + 40], 0);
	EXPECT_EQ(LinesOf(mem).size(), 47u);
	PutThing(mem, 0, 0xffffffff);
	EXPECT_EQ(mem.Read(GAME)[Points + HILLYS_THINGS], 9999 << 16) << "the next one, which has no icon";
}

// ---- The map ----

TEST(BeyondGoodAndEvil, DrawsWhatSheKnowsOfTheFloor)
{
	GuestMemory mem = Playing();
	Collector out = FromMemory(mem);
	const Picture* map = Named(out, "map");
	ASSERT_NE(map, nullptr);
	EXPECT_EQ(map->width, 768);
	EXPECT_EQ(map->height, 640);
	const auto layout = [&] { return NumbersOf(*Named(out, "layout")); };
	const float scale = std::bit_cast<float>(layout()[2]);
	EXPECT_FLOAT_EQ(scale, 756.0f / 40);
	EXPECT_FLOAT_EQ(std::bit_cast<float>(layout()[0]), 20 - 384 / scale);
	EXPECT_FLOAT_EQ(std::bit_cast<float>(layout()[1]), 10 + 320 / scale);
	EXPECT_EQ(layout()[3], static_cast<u32>(mem.Read(GAME)[Mapped]));
	ASSERT_EQ(layout().size(), 12u) << "two machines";
	EXPECT_EQ(layout()[6], 0u);
	EXPECT_FLOAT_EQ(std::bit_cast<float>(layout()[4]), 384);
	EXPECT_FLOAT_EQ(std::bit_cast<float>(layout()[5]), 320);
	const auto at = [&](int x, int y) { return map->pixels[y * 768 + x]; };
	EXPECT_EQ(at(384, 320), 0xfff0f0f0);
	EXPECT_EQ(at(10, 140), 0xfff0f0f0);
	EXPECT_EQ(at(760, 500), 0xfff0f0f0);
	EXPECT_EQ(at(2, 320), 0u);
	EXPECT_EQ(at(384, 100), 0u);

	// Another piece, and one part above another.
	PutFlag(mem, PIECE + 2);
	mem.Put(CORNERS + 6 * 16, std::array<float, 3>{0, 0, 5});
	mem.Put(CORNERS + 7 * 16, std::array<float, 3>{0, 20, 5});
	mem.Put(CORNERS + 4 * 16, std::array<float, 3>{0, 20, 5});
	mem.Put(CORNERS + 5 * 16, std::array<float, 3>{40, 20, 5});
	for (u32 i = 4; i < 8; i++)
		mem.Put<u32>(COLORS + 4 + i * 4, 0xff302010); // red is the lowest
	const Frame before = Playing().Read(GAME);
	EXPECT_NE(mem.Read(GAME)[Mapped], before[Mapped]);
	out = FromMemory(mem);
	map = Named(out, "map");
	ASSERT_NE(map, nullptr);
	EXPECT_EQ(at(100, 200), 0xff132639) << "it is higher";
	EXPECT_EQ(at(700, 480), 0xfff0f0f0);
	for (u32 i = 0; i < 4; i++)
		mem.Put(CORNERS + i * 16 + 8, 9.0f);
	out = FromMemory(mem);
	map = Named(out, "map");
	ASSERT_NE(map, nullptr);
	EXPECT_EQ(at(100, 200), 0xfff0f0f0) << "now it is not";

	// The map of a place that is known from the beginning.
	mem = Playing();
	PutFlag(mem, PIECE + 1, false);
	EXPECT_EQ(mem.Read(GAME)[Mapped], 0);
	mem.Put<u32>(MAP + 0xc, 1);
	EXPECT_GT(mem.Read(GAME)[Mapped], 0);
	out = FromMemory(mem);
	map = Named(out, "map");
	ASSERT_NE(map, nullptr);
	EXPECT_FLOAT_EQ(std::bit_cast<float>(layout()[2]), 756.0f / 100) << "both rooms";
	EXPECT_EQ(layout().size(), 16u);
	EXPECT_EQ(at(384 - 190, 320), 0xff646464) << "darker where she has not been";
	const s32 unvisited = mem.Read(GAME)[Mapped];
	PutFlag(mem, PIECE + 1);
	const s32 visited = mem.Read(GAME)[Mapped];
	EXPECT_NE(visited, unvisited);
	mem.Put<u32>(MAP + 0xc, 0);
	EXPECT_NE(mem.Read(GAME)[Mapped], visited);
	mem.Put<u32>(MAP + 0xc, 1);
	mem.Put<u32>(PARTS + 4, 2);
	out = FromMemory(mem);
	map = Named(out, "map");
	ASSERT_NE(map, nullptr);
	EXPECT_EQ(at(384 - 190, 320), 0xff000000) << "the edge";
	mem.Put<u32>(PARTS + 4, 0);
	mem.Put(MAP + 0x1cb4, -1.5707964f);
	out = FromMemory(mem);
	map = Named(out, "map");
	ASSERT_NE(map, nullptr);
	EXPECT_NEAR(std::bit_cast<float>(layout()[2]), 628.0f / 100, 0.001f) << "now it is high";
	EXPECT_NEAR(std::bit_cast<float>(layout()[4]), 384, 0.1f);
	EXPECT_NEAR(std::bit_cast<float>(layout()[5]), 320 - 30 * 6.28f, 0.1f);
	EXPECT_EQ(at(384, 100), 0xfff0f0f0);
	EXPECT_EQ(at(100, 100), 0u);
	mem.Put<u32>(MAP + 0x580, 0xffffffff);
	mem.Put<u32>(WORLD + 4, 12345);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	mem.Put<u32>(MAP + 0x1bf4, 0xffffffff);
	mem.Put(MAP + 0x1bfc + 10 * 12, std::array<float, 3>{30, 15, 1}); // there are ten at most
	out = FromMemory(mem);
	EXPECT_EQ(out.pictures.size(), 3u);
	EXPECT_EQ(layout().size(), 16u);
}

TEST(BeyondGoodAndEvil, MarksWhatThereIsToFind)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(MAP + 0x1bf4, 0);
	// The places of the marks that have this kind, on the map itself.
	const auto marks = [&](float kind) {
		const Collector out = FromMemory(mem);
		const std::vector<u32> numbers = NumbersOf(*Named(out, "layout"));
		const auto number = [&](size_t i) { return std::bit_cast<float>(numbers[i]); };
		std::vector<std::pair<int, int>> places;
		for (size_t i = 4; i + 3 < numbers.size(); i += 4)
		{
			if (number(i + 2) == kind)
				places.emplace_back(std::lround(number(0) + number(i) / number(2)), std::lround(number(1) - number(i + 1) / number(2)));
		}
		return places;
	};
	using Places = std::vector<std::pair<int, int>>;
	const s32 before = mem.Read(GAME)[Mapped];

	// What there is to do: the current one, another one, and the current one on another floor.
	mem.Put<u32>(MAP + 0x78c, 3);
	mem.Put(MAP + 0x794, std::array<u32, 3>{28, 27, 28});
	mem.Put(MAP + 0x89c, std::array<float, 9>{20, 15, 1, 25, 15, 1, 30, 15, 2});
	EXPECT_EQ(marks(1), Places()) << "she has not been told";
	PutFlag(mem, 28 + 0x6a4);
	PutFlag(mem, 27 + 0x6a4);
	EXPECT_EQ(marks(1), (Places{{10, 10}}));
	EXPECT_NE(mem.Read(GAME)[Mapped], before);
	PutFlag(mem, 28 + 0x6d6);
	EXPECT_EQ(marks(1), Places()) << "done";
	EXPECT_EQ(mem.Read(GAME)[Mapped], before);
	PutFlag(mem, 28 + 0x6d6, false);
	mem.Put<u32>(MAP + 0x818, 500);
	EXPECT_EQ(marks(1).size(), 1u);
	PutFlag(mem, 500);
	EXPECT_EQ(marks(1), Places()) << "a mark that goes with something else";
	mem.Put<u32>(MAP + 0x818, 0);
	mem.Put<u32>(NOTES + 0x596c, 0);
	EXPECT_EQ(marks(1), Places());
	mem.Put<u32>(NOTES + 0x596c, 2);
	mem.Put<u32>(NOTES + 0x5978, 27);
	EXPECT_EQ(marks(1), (Places{{10, 10}, {15, 10}}));

	// Pearls are in the world of their part of the map, which is turned here.
	mem.Put<u32>(MAP + 0x1648, 3);
	mem.Put(MAP + 0x1650, std::array<u32, 3>{7, 8, 9});
	mem.Put(MAP + 0x183c, std::array<u32, 3>{1, 1, 0});
	mem.Put(MAP + 0x18e0, std::array<u32, 3>{1, 2, 1});
	mem.Put(MAP + 0x690 + 4, 1u);
	mem.Put(MAP + 0x1984, std::array<float, 9>{10, 70, 0, 10, 70, 0, 25, 10, 0});
	EXPECT_EQ(marks(2), Places()) << "without the detector";
	PutThing(mem, 19, 1);
	EXPECT_EQ(marks(2), (Places{{20, 5}, {15, 5}}));
	PutFlag(mem, 7 + 0xb54);
	EXPECT_EQ(marks(2), (Places{{15, 5}})) << "she has it";
	mem.Put<u32>(MAP + 0x1650, 107);
	EXPECT_EQ(marks(2).size(), 1u) << "one with a price";
	mem.Put<u32>(MAP + 0x1650, 7);
	// Two at one place, and then three.
	mem.Put<u32>(MAP + 0x18e4, 1);
	mem.Put(MAP + 0x1984 + 12, std::array<float, 2>{-5, 75});
	EXPECT_EQ(marks(2), (Places{{25, 20}, {15, 5}}));
	mem.Put<u32>(MAP + 0x1840, 0);
	mem.Put(MAP + 0x1984 + 12, std::array<float, 2>{25, 12});
	EXPECT_EQ(marks(2), (Places{{15, 7}, {15, 5}}));
	mem.Put<u32>(MAP + 0x1bf4, 1);
	mem.Put(MAP + 0x1bfc, std::array<float, 3>{25, 10, 1});
	EXPECT_EQ(marks(2).size(), 2u) << "a machine at the same place";
	mem.Put<u32>(MAP + 0x1bf4, 0);
	mem.Put(MAP + 0x1984 + 12, std::array<float, 2>{25, 10});
	EXPECT_EQ(marks(2), Places());
	EXPECT_EQ(marks(3), (Places{{15, 5}}));
	PutFlag(mem, 7 + 0xb54, false);
	mem.Put<u32>(MAP + 0x183c, 0);
	mem.Put(MAP + 0x1984, std::array<float, 2>{25, 10});
	EXPECT_EQ(marks(3), (Places{{15, 5}}));
	mem.Put<u32>(MAP + 0x1648, 0);
	EXPECT_EQ(marks(3), Places());
	mem.Put<u32>(MAP + 0x1648, 3);
	mem.Put<u32>(MAP + 0x18e0, 2);
	mem.Put<u32>(MAP + 0x18e4, 2);
	for (const u32 only : {0x16f4u, 0x1798u})
	{
		mem.Put<u32>(MAP + only + 8, 501);
		EXPECT_EQ(marks(2), Places());
		PutFlag(mem, 501);
		EXPECT_EQ(marks(2).size(), 1u);
		mem.Put<u32>(MAP + only + 8, 10501);
		EXPECT_EQ(marks(2), Places());
		PutFlag(mem, 501, false);
		EXPECT_EQ(marks(2).size(), 1u);
		mem.Put<u32>(MAP + only + 8, 0);
	}
	mem.Put<u32>(MAP + 0x183c + 8, 16);
	EXPECT_EQ(marks(2), Places()) << "a part that there is not";
	for (const u32 count : {0x78cu, 0x1648u, 0x1bf4u})
		mem.Put<u32>(MAP + count, 0xffffffff);
	EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	EXPECT_LE(marks(0).size() + marks(1).size() + marks(2).size(), 82u);
}

TEST(BeyondGoodAndEvil, HasTheLandOutsideWithoutPieces)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(MAP + 0x270, 0);
	mem.Put<u32>(FLOOR + 0x18, 0);
	mem.Put<u32>(MAP + 0xc, 0);
	EXPECT_EQ(mem.Read(GAME)[Mapped], 0) << "a map that is not made yet";
	mem.Put<u32>(MAP + 0xc, 1);
	mem.Put<u32>(COLORS + 4, 0x00ffffff); // the first room fades towards its corner
	const s32 stamp = mem.Read(GAME)[Mapped];
	EXPECT_GT(stamp, 0);
	const auto picture = [&](u32& scale) {
		const Collector out = FromMemory(mem);
		scale = NumbersOf(*Named(out, "layout"))[2];
		return Named(out, "map")->pixels;
	};
	u32 scale;
	std::vector<u32> map = picture(scale);
	EXPECT_FLOAT_EQ(std::bit_cast<float>(scale), 7.56f) << "both rooms";
	EXPECT_EQ(map[320 * 768 + 700], 0xfff0f0f0) << "nothing of it is darker";
	const u32 faint = map[393 * 768 + 8];
	EXPECT_LT(faint >> 24, 0x20u);
	EXPECT_GT(faint >> 24, 0u);

	for (u32 i = 0; i < 8; i++)
		mem.Put<u32>(COLORS + 4 + i * 4, 0xffffffff);
	EXPECT_EQ(picture(scale)[320 * 768 + 700], 0xffffffff);
	for (u32 i = 0; i < 8; i++)
		mem.Put<u32>(COLORS + 4 + i * 4, i ? 0xffc8c8c8 : 0x00ffffff);

	// The model of a floor can lie turned among the others. Upright it is larger, and its left end is above.
	mem.Put(BOUND + 8, std::array<float, 2>{0, -1});
	mem.Put(BOUND + 0x18, std::array<float, 2>{1, 0});
	map = picture(scale);
	EXPECT_FLOAT_EQ(std::bit_cast<float>(scale), 6.28f);
	EXPECT_LT(map[7 * 768 + 324] >> 24, 0x20u) << "the corner that fades";
	EXPECT_EQ(map[600 * 768 + 384], 0xfff0f0f0);
	EXPECT_EQ(map[320 * 768 + 384], 0u) << "between the rooms";
	EXPECT_EQ(map[320 * 768 + 700], 0u);
}

TEST(BeyondGoodAndEvil, HasNoMapFromAModelThatIsNone)
{
	const auto map = [](u32 at, u32 value) {
		GuestMemory mem = Playing();
		// What a pointer to nothing would find.
		mem.Put(0, std::array<u8, 8>{2, 2, 2, 2, 3, 3, 3, 3});
		mem.Put(0x204, std::array<u32, 2>{8, OF_PIECE});
		mem.Put<u8>(OF_PIECE + 0x63, 2);
		mem.Put(at, value);
		const Collector out = FromMemory(mem);
		EXPECT_EQ(Named(out, "layout") != nullptr, Named(out, "map") != nullptr);
		return Named(out, "map") != nullptr;
	};
	for (const u32 pointer : {FLOOR + 0x14, LOOK, VISUAL, VISUAL + 0xc, FLOOR + 0x18, FLOOR + 0x11c, FLOOR + 0x208, MODEL + 0xc, MODEL + 0x28, PARTS + 28, PIECES + 0x208})
	{
		for (const u32 wild : {0u, 3u, 0x1fffffcu, 0xfffffff0u})
			EXPECT_FALSE(map(pointer, wild)) << std::hex << pointer << " " << wild;
	}
	EXPECT_FALSE(map(MODEL + 8, 7)) << "not as many corners as pieces for them";
	EXPECT_FALSE(map(COLORS, 7));
	EXPECT_FALSE(map(MODEL + 0x24, 65));
	EXPECT_FALSE(map(STRIP, 2));
	EXPECT_TRUE(map(STRIP, 0xffffffff)) << "it ends somewhere";
	EXPECT_TRUE(map(MODEL + 0x24, 64));
	EXPECT_TRUE(map(CORNERS, 0x7fc00000)) << "only its own triangle is missing";
	EXPECT_FALSE(map(CORNERS, 0x7f000000)) << "a corner that is far away";
	EXPECT_FALSE(map(ORDER, 0x00630063)) << "corners that there are not";

	GuestMemory mem = Playing();
	for (const u32 count : {4096u, 4097u})
	{
		for (const u32 at : {MODEL + 8, COLORS, PIECES + 0x204})
			mem.Put(at, count);
		EXPECT_EQ(Named(FromMemory(mem), "map") != nullptr, count == 4096);
	}
}

// ---- The disc ----

namespace
{
	using Data = std::vector<u8>;
	constexpr u32 SECTOR = 11858, SIZE = 651264, CRC = 0x2d14863c, UNPACKED = 0x49080;

	void PutWord(Data& data, size_t at, u32 value) { std::memcpy(&data[at], &value, 4); }

	/// Bytes, and then a copy of what came some way before.
	struct Step
	{
		Data plain;
		u32 copied, back;
	};

	/// Packs these steps, with the form for a copy that goes with its length and its way, and has them unpacked as well.
	Data Packed(const std::vector<Step>& steps, Data& unpacked)
	{
		Data out;
		size_t last = 0; // where the number of up to three bytes after a copy goes
		const auto length = [&](u32 mark, u32 most, u32 value) {
			if (value <= most)
			{
				out.push_back(static_cast<u8>(mark | value));
				return;
			}
			out.push_back(static_cast<u8>(mark));
			for (value -= most; value > 255; value -= 255)
				out.push_back(0);
			out.push_back(static_cast<u8>(value));
		};
		for (const Step& s : steps)
		{
			const u32 count = static_cast<u32>(s.plain.size());
			if (out.empty())
				out.push_back(static_cast<u8>(17 + count));
			else if (count > 3)
				length(0, 15, count - 3);
			else
				out[last] |= count;
			out.insert(out.end(), s.plain.begin(), s.plain.end());
			unpacked.insert(unpacked.end(), s.plain.begin(), s.plain.end());
			if (!s.copied)
				continue;
			for (u32 i = 0; i < s.copied; i++)
				unpacked.push_back(unpacked[unpacked.size() - s.back]);
			last = out.size();
			if (s.copied == 2 || (s.copied == 3 && s.back > 2048 && s.back <= 3072))
			{
				const u32 way = s.back - (s.copied == 2 ? 1 : 2049);
				out.insert(out.end(), {static_cast<u8>((way & 3) << 2), static_cast<u8>(way >> 2)});
			}
			else if (s.copied <= 8 && s.back <= 2048)
			{
				out.insert(out.end(), {static_cast<u8>((s.copied - 1) << 5 | ((s.back - 1) & 7) << 2), static_cast<u8>((s.back - 1) >> 3)});
			}
			else
			{
				const bool far = s.back > 16384;
				const u32 way = far ? s.back - 16384 : s.back - 1;
				length(far ? 16 | (way >> 14) << 3 : 32, far ? 7 : 31, s.copied - 2);
				last = out.size();
				out.insert(out.end(), {static_cast<u8>((way & 63) << 2), static_cast<u8>(way >> 6)});
			}
		}
		out.insert(out.end(), {17, 0, 0});
		return out;
	}

	Data Counting(u32 count, u32 from)
	{
		Data data(count);
		for (u32 i = 0; i < count; i++)
			data[i] = static_cast<u8>(from + i * 7);
		return data;
	}

	/// The palettes of both fonts, grey from black to white, with four bytes between them.
	Data Greys()
	{
		Data data(100);
		for (u32 i = 0; i < 48; i++)
			data[i] = data[52 + i] = static_cast<u8>(i / 3 * 17);
		return data;
	}

	/// The unpacked beginning of the file, up to the end of the first sheet's palette, with a copy of every form.
	const std::vector<Step> FIRST_PART = {{Counting(200, 3), 30, 7}, {{}, 0x42ed - 230, 230}, {Greys(), 0x4401 - 0x42ed - 100, 100}, {Counting(300, 9), 5, 3000 - 960}, {{1}, 2, 1000},
		{{1, 2}, 2, 1024}, {Counting(4, 5), 3, 2049}, {Counting(18, 5), 3, 3072}, {{7, 8, 9}, 8, 2048}, {{}, 9, 1}, {{4}, 40, 16384}, {{}, 9, 16385}, {{2}, 300, 17000},
		{Counting(19, 5), 33, 9}, {{}, 34, 5}, {{}, 1024 - 797, 60}};

	/// A font's table with these characters: number, left, top, right and lower edge in parts of the sheet from its lower edge.
	struct Entry
	{
		u32 number;
		float u, v, u2, v2;
	};
	void PutTable(Data& data, u32 at, const std::vector<Entry>& entries)
	{
		std::memcpy(&data[at], "FONTDESC", 8);
		for (size_t i = 0; i < entries.size(); i++)
			std::memcpy(&data[at + 12 + i * 20], &entries[i], sizeof(Entry));
	}

	struct File
	{
		Data first, rest; // two blocks, the second as it is
		Data unpacked; // the first one
	};

	File GoodFile()
	{
		File f;
		f.first = Packed(FIRST_PART, f.unpacked);
		f.rest.resize(UNPACKED - f.unpacked.size());
		Data all = f.unpacked;
		all.resize(UNPACKED);
		// A palette of its own for the faces, and the pixels of both sheets count.
		for (u32 i = 0; i < 1024; i++)
			all[0x4805 + i] = static_cast<u8>(i % 4 == 3 ? 255 : i / 4);
		for (u32 i = 0; i < 65536; i++)
			all[0x28a73 + i] = all[0x38e07 + i] = static_cast<u8>(i % 256);
		// A 6 whose upper half is full, and the letter H at the upper edge.
		for (u32 y = 0; y < 128; y++)
		{
			for (u32 x = 0; x < 128; x++)
				all[0x15f77 + y * 128 + x] = y >= 116 && x < 4 ? 0xff : 0;
		}
		for (u32 y = 0; y < 256; y++)
			std::fill_n(all.begin() + 0x1ac57 + y * 128, 128, static_cast<u8>(y >= 246 ? 0x0f : 0));
		PutTable(all, 0x19f7b, {{'6', 0, 1 - 24 / 128.0f, 12 / 256.0f, 1}, {'9', 12 / 256.0f, 1, 0, 1 - 24 / 128.0f}, {0xffffffff, 0, 0, 1, 1}, {'A', 9, 0, 1, 1}});
		PutTable(all, 0x22c5b, {{'H', 0, 1 - 33 / 256.0f, 20 / 256.0f, 1 + 1 / 256.0f}});
		PutTable(all, 0x38a77, {{0x28, 0.25f, 0.5f, 0.5f, 0.75f}, {0x2b, 0.5f, 0.75f, 0.25f, 0.5f}, {0x2c, 9, 0, 1, 1}});
		PutTable(all, 0x48e0b, {{0x22, -0.01f, 0.5f, 0.25f, 1.01f}});
		std::copy(all.begin() + f.unpacked.size(), all.end(), f.rest.begin());
		return f;
	}

	Collector FromDisc(const File& f, bool changed = false, size_t limit = SIZE_MAX)
	{
		Disc disc;
		auto& bytes = disc.Add(SECTOR, SIZE);
		Data data(4);
		const auto block = [&](const Data& packed, size_t size) {
			data.resize(data.size() + 8);
			PutWord(data, data.size() - 8, static_cast<u32>(size));
			PutWord(data, data.size() - 4, static_cast<u32>(packed.size()));
			data.insert(data.end(), packed.begin(), packed.end());
		};
		block(f.first, f.unpacked.size());
		block(f.rest, f.rest.size());
		data.resize(data.size() + 8);
		std::copy_n(data.begin(), std::min<size_t>(data.size(), SIZE), bytes.begin());
		ForceChecksum(std::span(bytes).first(SIZE), CRC);
		if (changed)
			bytes[SIZE / 2] ^= 1;
		Collector out;
		out.limit = limit;
		PublishDisc(GAME, disc.Reader(), out.Sink(), 0);
		return out;
	}

	std::string NamesIn(const Collector& c)
	{
		std::string names;
		for (const Picture& p : c.pictures)
			names += p.name + " ";
		return names;
	}
} // namespace

TEST(BeyondGoodAndEvil, UnpacksThePicturesOfTheDisc)
{
	Data unpacked;
	Packed(FIRST_PART, unpacked);
	ASSERT_EQ(unpacked.size(), 0x4401u + 1024);
	const Collector out = FromDisc(GoodFile());
	ASSERT_EQ(NamesIn(out), "cuts faces things letters headline ");
	const Picture& things = out.pictures[2];
	ASSERT_EQ(things.pixels.size(), 65536u);
	u32 wrong = 0;
	for (u32 i = 0; i < 256; i++)
	{
		u32 color;
		std::memcpy(&color, &unpacked[0x4401 + i * 4], 4);
		wrong += things.pixels[255 * 256 + i] != color;
	}
	EXPECT_EQ(wrong, 0u);
	EXPECT_EQ(out.pictures[1].pixels[77], 0xff4d4d4d);

	const std::vector<u32> cuts = NumbersOf(out.pictures[0]);
	ASSERT_EQ(cuts.size(), 512u * 4);
	const auto cut = [&](u32 n) { return std::array<float, 4>{std::bit_cast<float>(cuts[n * 4]), std::bit_cast<float>(cuts[n * 4 + 1]), std::bit_cast<float>(cuts[n * 4 + 2]), std::bit_cast<float>(cuts[n * 4 + 3])}; };
	EXPECT_EQ(cut(0x28), (std::array<float, 4>{64, 64, 64, 64}));
	EXPECT_EQ(cut(0x2b), cut(0x28)) << "the other way round";
	EXPECT_EQ(cut(0x29), (std::array<float, 4>{}));
	EXPECT_EQ(cut(0x2c), (std::array<float, 4>{})) << "a place outside of the sheet";
	EXPECT_EQ(cut(0x122)[0], 0) << "a little outside of its sheet";
	EXPECT_EQ(cut(0x122)[1], 0);
}

TEST(BeyondGoodAndEvil, DrawsItsLetters)
{
	const Collector out = FromDisc(GoodFile());
	const Picture& letters = out.pictures.at(3);
	EXPECT_EQ(letters.width, 16 * 64);
	EXPECT_EQ(letters.height, 5 * 96);
	const auto alpha = [&](int number, int x, int y) { return letters.pixels[(number / 16 * 96 + y) * letters.width + number % 16 * 64 + x] >> 24; };
	EXPECT_EQ(alpha(6, 8, 16), 255u) << "the upper half of the 6, on its left";
	EXPECT_EQ(alpha(6, 8, 80), 0u);
	EXPECT_EQ(alpha(6, 40, 16), 0u);
	EXPECT_EQ(alpha(9, 40, 80), 255u) << "the 9 is the same upside down";
	EXPECT_EQ(alpha(9, 8, 16), 0u);
	EXPECT_EQ(alpha(10, 8, 16), 0u) << "a place outside the sheet";

	// Its first row is above the sheet. The higher half of a byte is the pixel on the left.
	const Picture& headline = out.pictures.at(4);
	EXPECT_EQ(headline.width, 16 * 112);
	const auto large = [&](int x, int y) { return headline.pixels[(144 + y) * headline.width + 112 + x] >> 24; };
	EXPECT_EQ(large(6, 20), 255u);
	EXPECT_EQ(large(2, 20), 0u);
	EXPECT_EQ(large(6, 1), 0u);
}

TEST(BeyondGoodAndEvil, HasNothingFromAFileThatIsAnother)
{
	const File good = GoodFile();
	EXPECT_EQ(NamesIn(FromDisc(good, true)), "") << "another disc";
	for (size_t i = 1; i < 5; i++)
		EXPECT_EQ(FromDisc(good, false, i).pictures.size(), i) << "it ends when nobody wants more";
	const auto first = [&](Data packed) {
		File f = good;
		f.first = std::move(packed);
		return NamesIn(FromDisc(f));
	};
	EXPECT_EQ(first({}), "");
	EXPECT_EQ(first({0xff, 1, 2}), "") << "fewer bytes than it says";
	EXPECT_EQ(first({18, 1, 0x44, 9}), "") << "a copy from before its beginning";
	EXPECT_EQ(first({18, 1, 17, 0, 0}), "") << "shorter than it says";
	Data endless(good.first.begin(), good.first.end() - 3);
	EXPECT_EQ(first(endless), "") << "without an end";
	Data longer = endless;
	longer.insert(longer.end(), {0x20 | 31, 0, 0, 17, 0, 0});
	EXPECT_EQ(first(longer), "") << "longer than it says";
	File f = good;
	f.rest[0x19f7b - f.unpacked.size()] = 'f';
	EXPECT_EQ(NamesIn(FromDisc(f)), "cuts faces things ") << "no table for the letters";
	f = good;
	f.rest.resize(0x38e07 - f.unpacked.size());
	EXPECT_EQ(NamesIn(FromDisc(f)), "") << "it ends too early";
	f.rest.resize(512001);
	EXPECT_EQ(NamesIn(FromDisc(f)), "") << "a block that is too large";
}

// ---- Its own display ----

TEST(BeyondGoodAndEvil, MarksTheRowsOfHearts)
{
	GuestMemory mem = Playing();
	mem.Put<u32>(0x1c8c1c, 0x30830002);
	mem.Put<u32>(0x71efc0, 0x803000);
	mem.Put(0xbc65ac, HEARTS);
	mem.Put(0xbc65a8, FRIEND_HEARTS);
	for (const u32 object : {HEARTS, FRIEND_HEARTS})
	{
		mem.Put<u32>(object + 4, 7);
		mem.Put<u32>(object + 0x24, 0xa0110270);
		mem.Put(object + 0x14, object + 0x500);
	}
	mem.Put<u32>(0x803008, 1); // the game has not looked yet, so that all of memory is the same at the end
	ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());
	mem.Put<u32>(0x803008, 0);
	const std::vector<u8> before = mem.Bytes();
	const auto word = [&](u32 at) {
		u32 value;
		std::memcpy(&value, &mem.Bytes()[at], sizeof(value));
		return value;
	};
	OwnDisplay without = AfterLoading();
	EXPECT_FALSE(without.Update(GAME, mem.Bytes(), 0, false)) << "a state without anything off its screen, and no panel";
	OwnDisplay display;
	ASSERT_TRUE(display.Update(GAME, mem.Bytes(), Bit(Item::Health), false));
	EXPECT_EQ(word(0x1c8c1c), 0x30832002u);
	EXPECT_EQ(word(HEARTS + 4), 0x2007u);
	EXPECT_EQ(word(FRIEND_HEARTS + 4), 0x2007u);
	EXPECT_EQ(word(0x803008), 1u) << "the game makes its list again";
	mem.Put<u32>(0x803008, 0);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), Bit(Item::Health), false));
	EXPECT_EQ(word(0x803008), 0u) << "and only then";
	// The game hides one meanwhile in its own way.
	mem.Put<u32>(FRIEND_HEARTS + 4, 0x202007);
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(word(FRIEND_HEARTS + 4), 0x200007u);
	mem.Put<u32>(FRIEND_HEARTS + 4, 7);
	EXPECT_EQ(word(0x803008), 1u) << "for them to come back";
	mem.Put<u32>(0x803008, 0);
	EXPECT_EQ(mem.Bytes(), before);

	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), Bit(Item::Health), true)) << "hardcore";
	mem.Put<u32>(DISPLAY + 0x204, 4);
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), Bit(Item::Health), false)) << "the game's menu";
	mem.Put<u32>(DISPLAY + 0x204, 1);
	for (const auto& [at, value] : {std::pair{HEARTS + 0x24, 0u}, {0xbc65a8u, 0u}, {0xbc65acu, 0x1fffffcu}, {0x71efc0u, 0u}, {0x1c8c1cu, 0u}})
	{
		GuestMemory other = Playing();
		other.Bytes() = before;
		other.Put(at, value);
		OwnDisplay none;
		EXPECT_FALSE(none.Update(GAME, other.Bytes(), ~0u, false)) << std::hex << at;
	}

	// A state that was saved with them off.
	OwnDisplay first;
	ASSERT_TRUE(first.Update(GAME, mem.Bytes(), ~0u, false));
	OwnDisplay loaded = AfterLoading();
	EXPECT_TRUE(loaded.Update(GAME, mem.Bytes(), 0, false));
	mem.Put<u32>(0x803008, 0);
	EXPECT_EQ(mem.Bytes(), before);
}

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Sly 3's panel.

#include "GamePanels/GamePanelArt.h"
#include "GamePanels/GamePanels.h"
#include "GamePanelTestSupport.h"

#include <map>
#include <string>
#include <utility>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::Sly3;
	constexpr u32 SLY = 0x00d13480, POINTER = 0x36f84c, STOPPED = 0x36f8c0, LEAVING = 0x4797c4, AREA = 0x47989c, JOB = 0x4794c4;
	constexpr u32 GAUGE = 0x00d90890, COUNTER = 0x00e00000, BODY = 0x00d20000;
	constexpr u32 GAUGE_CLASS = 0x3639b8, COUNTER_CLASS = 0x366f48, ART_CLASS = 0x3674d0;
	constexpr u32 WAYPOINT_CLASS = 0x369ea8, GOAL_CLASS = 0x358628, JOB_CLASS = 0x3587d8;
	constexpr u32 TEXTS = 0x00560000, WAYPOINTS = 0x00a00000, GOALS = 0x00a40000, JOBS = 0x00a80000;

	/// The game's memory, with a place for each kind of thing that a test adds to it.
	struct Sly3Memory : GuestMemory
	{
		u32 texts = 0, waypoints = 0, goals = 0, jobs = 0;

		u32 Value(u32 address)
		{
			u32 value;
			std::memcpy(&value, &Bytes()[address], 4);
			return value;
		}

		/// Adds a text and returns its number.
		s32 Text(std::u16string_view text)
		{
			const u32 number = 0x100 + texts, at = TEXTS + 0x8000 + texts * 0x100;
			Put<u32>(0x47a2d8, TEXTS);
			Put<u32>(TEXTS + texts * 8, number);
			Put<u32>(TEXTS + texts * 8 + 4, at);
			for (size_t i = 0; i < text.size(); i++)
				Put<u16>(at + i * 2, text[i]);
			Put<u32>(0x47a2d4, ++texts);
			return number;
		}

		void Place(u32 object, u32 body, float east, float north, float up)
		{
			Put<u32>(object + 0x50, body);
			Put(body + 0x40, 1.0f);
			Put(body + 0x54, 1.0f);
			Put(body + 0x68, 1.0f);
			Put(body + 0x70, east);
			Put(body + 0x74, north);
			Put(body + 0x78, up);
		}

		/// Gives a thing one solid part, at a place in the world and not turned.
		void Form(u32 thing, u32 form, float east, float north, float up)
		{
			Put<u8>(thing + 0x2f, 1);
			Put<u32>(thing + 0xd0, 1);
			Put(thing + 0xd4, form);
			for (u32 i = 0; i < 3; i++)
				Put(form + 0x30 + i * 20, 1.0f);
			Put(form + 0x60, east);
			Put(form + 0x64, north);
			Put(form + 0x68, up);
		}

		u32 Job(std::u16string_view name)
		{
			const u32 at = JOBS + jobs++ * 0x200;
			Put<u32>(at + 0xc, JOB_CLASS);
			Put<s32>(at + 0x60, Text(name));
			return at;
		}

		/// Adds a goal to a job, after the ones it has. Without a text it stands for a step that the player is not told about.
		u32 Goal(u32 job, s32 state, std::u16string_view text)
		{
			const u32 at = GOALS + goals++ * 0x200;
			Put<u32>(at + 0xc, GOAL_CLASS);
			Put<s32>(at + 0x44, state);
			Put<s32>(at + 0x4c, text.empty() ? -1 : Text(text));
			Put<u32>(at + 0x6c, job);
			const u32 last = Value(job + 0x58);
			Put<u32>(last ? last + 0x74 : job + 0x54, at);
			Put<u32>(job + 0x58, at);
			return at;
		}

		u32 Waypoint(s32 kind, float east, float north, u32 goal = 0, u32 who = 0xff, bool there = true)
		{
			const u32 at = WAYPOINTS + waypoints * 0x400;
			Put<u32>(waypoints ? at - 0x400 + 0x20 : 0x478a40, at);
			waypoints++;
			Put<u32>(at + 0xc, WAYPOINT_CLASS);
			Put<u8>(at + 0x2f, there);
			Put<s32>(at + 0x130, kind);
			Put<u32>(at + 0x140, goal);
			Put<u32>(at + 0x1a0, who);
			Place(at, at + 0x200, east, north, 100);
			return at;
		}

		void Gadget(int slot, s32 number, s32 kind, s32 price, std::u16string_view name)
		{
			const u32 row = 0x343098 + number * 0x3c;
			Put<s32>(SLY + 0x1250 + slot * 12, number);
			Put<s32>(row, kind);
			Put<s32>(row + 12, price);
			Put<s32>(row + 28, Text(name));
		}
	};

	Sly3Memory Sly()
	{
		Sly3Memory mem;
		mem.Put<u32>(POINTER, SLY);
		mem.Put<u32>(SLY + 0xc, 0x35bc10);
		mem.Put<u32>(SLY + 0x164, 1);
		mem.Put<s32>(SLY + 0x16c, 20);
		mem.Put<s32>(SLY + 0x170, 40);
		mem.Put<s32>(SLY + 0x174, 75);
		mem.Put<s32>(SLY + 0x178, 100);
		mem.Place(SLY, BODY, -2293.6f, 3079.4f, 147);
		mem.Put<u32>(SLY + 0x168, GAUGE);
		mem.Put<u32>(GAUGE + 0xc, GAUGE_CLASS);
		mem.Put<u32>(GAUGE + 0x48, 2);
		mem.Put<u32>(GAUGE + 0x13c, SLY);
		mem.Put(GAUGE + 0x8c, 1792.0f);
		mem.Put(GAUGE + 0x90, 1936.0f);
		mem.Put<u32>(0x479764, COUNTER);
		mem.Put<u32>(COUNTER + 0xc, COUNTER_CLASS);
		mem.Put(COUNTER + 0x8c, 1792.0f);
		mem.Put(COUNTER + 0x90, 1936.0f);
		mem.Put<s32>(0x468ddc, 1234);
		mem.Put<u32>(AREA, 3);
		for (int slot = 0; slot < 3; slot++)
			mem.Put<s32>(SLY + 0x1250 + slot * 12, -1);
		return mem;
	}

	std::string Text(const Frame& f, u32 at, u32 size)
	{
		std::string text;
		for (u32 i = 0; i < size * 4; i++)
		{
			const char letter = static_cast<char>(f[Points + at + i / 4] >> i % 4 * 8);
			if (!letter)
				break;
			text += letter;
		}
		return text;
	}

	std::string Line(const Frame& f, int i) { return Text(f, SLY_LINES + i * SLY_LINE_SIZE, SLY_LINE_SIZE); }
	SlyMark Kind(const Frame& f, int i) { return static_cast<SlyMark>(f[Points + i * 2 + 1]); }
} // namespace

TEST(GamePanels, Sly3EuropeanGaugesAndGadgetTable)
{
	const Game europe = Identify("SCES-53409", 0x8164C614);
	ASSERT_NE(europe, Game::None);
	EXPECT_EQ(Identify("SCES-53409", 0x8BC95883), Game::None);
	Sly3Memory mem = Sly();
	mem.Gadget(0, 25, 2, 5, u"Smoke Bomb");
	const u32 job = mem.Job(u"Police HQ");
	const u32 goal = mem.Goal(job, 1, u"Find the key");
	const u32 waypoint = mem.Waypoint(1, 100, 200);
	mem.Put(JOB, job);
	Frame expected = mem.Read(GAME);
	ASSERT_EQ(expected[Valid], 1);
	ASSERT_EQ(expected[Nearby], 1);
	ASSERT_EQ(expected[Goals], 1);
	const auto move = [&](u32 from, u32 to) {
		mem.Put(to, mem.Value(from));
		mem.Put(from, 0);
	};
	move(POINTER, 0x3702cc);
	move(AREA, 0x47af1c);
	move(JOB, 0x47ab44);
	move(0x468ddc, 0x46a45c);
	move(0x478a40, 0x47a0c0);
	move(0x479764, 0x47ade4);
	move(0x47a2d4, 0x47b954);
	move(0x47a2d8, 0x47b958);
	for (u32 offset : {0, 12, 28})
		move(0x343098 + 25 * 0x3c + offset, 0x343a18 + 25 * 0x3c + offset);
	mem.Put(SLY + 0xc, 0x35c690);
	mem.Put(GAUGE + 0xc, 0x364438);
	mem.Put(COUNTER + 0xc, 0x3679c8);
	mem.Put(job + 0xc, 0x359258);
	mem.Put(goal + 0xc, 0x3590a8);
	mem.Put(waypoint + 0xc, 0x36a928);
	expected[Id] = static_cast<s32>(europe);
	EXPECT_EQ(mem.Read(europe), expected);
	ExpectInvalid(mem, GAME, "other disc");
	ExpectRejected(mem, europe, 0x370340, 1, "stopped");
	ExpectRejected(mem, europe, 0x47ae44, 1, "leaving");
	ExpectRejected(mem, europe, GAUGE + 0xc, GAUGE_CLASS, "US gauge");
	OwnDisplay display;
	EXPECT_FALSE(display.Update(europe, mem.Bytes(), ~0u, false)) << "US coordinates";
	for (u32 part : {GAUGE, COUNTER})
	{
		mem.Put(part + 0x8c, 1824.0f);
		mem.Put(part + 0x90, 1920.0f);
	}
	ExpectTheReaderDoesNotNotice(europe, mem.Bytes());
	mem.Put(TEXTS + 0x8000, std::array<u16, 4>{'C', 'a', 'f', 0xe9});
	EXPECT_EQ(mem.Read(europe)[Points + SLY_GADGETS], static_cast<s32>(0xe9666143));
}

TEST(GamePanels, Sly3ReadsThePlayer)
{
	Sly3Memory mem = Sly();
	mem.Gadget(0, 25, 2, 5, u"Smoke Bomb");
	mem.Gadget(1, 26, 2, 0, u"Combat Dodge");
	mem.Gadget(2, 33, 1, 1, u"Thief Reflexes");
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Thief], static_cast<s32>(SlyThief::Sly));
	EXPECT_EQ(f[Health], 20);
	EXPECT_EQ(f[Capacity], 40);
	EXPECT_EQ(f[Magic], 75);
	EXPECT_EQ(f[MagicCap], 100);
	EXPECT_EQ(f[Money], 1234);
	EXPECT_EQ(f[Scene], 3);
	EXPECT_EQ(f[East], -2293);
	EXPECT_EQ(f[North], 3079);
	EXPECT_EQ(f[Facing], 90);
	EXPECT_EQ(f[GadgetL1], 25 | 5 << 8);
	EXPECT_EQ(f[GadgetL2], 26);
	EXPECT_EQ(f[GadgetR2], 33 | 1 << 8 | 1 << 16);
	EXPECT_EQ(Text(f, SLY_GADGETS, SLY_GADGET_SIZE), "Smoke Bomb");
	EXPECT_EQ(Text(f, SLY_GADGETS + SLY_GADGET_SIZE, SLY_GADGET_SIZE), "Combat Dodge");
	EXPECT_EQ(Text(f, SLY_GADGETS + 2 * SLY_GADGET_SIZE, SLY_GADGET_SIZE), "Thief Reflexes");
}

TEST(GamePanels, Sly3KnowsWhoIsPlayed)
{
	constexpr u32 classes[] = {0x35bc10, 0x352788, 0x35dc50, 0x3646c8, 0x35e930};
	Sly3Memory mem = Sly();
	for (int i = 0; i < 5; i++)
	{
		mem.Put(SLY + 0xc, classes[i]);
		EXPECT_EQ(mem.Read(GAME)[Thief], i);
		EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	}
	mem.Put<u32>(SLY + 0xc, 0x35f0f8);
	EXPECT_EQ(mem.Read(GAME)[Valid], 0) << "Penelope, who has no gauge";
}

TEST(GamePanels, Sly3Rejects)
{
	const GuestMemory good = Sly();
	ExpectRejected<u32>(good, GAME, POINTER, 0, "no player");
	ExpectRejected<u32>(good, GAME, POINTER, 2, "a wild pointer");
	ExpectRejected<u32>(good, GAME, POINTER, 0x02000000, "past the end");
	ExpectRejected<u32>(good, GAME, STOPPED, 1, "a talk or the pause menu");
	ExpectRejected<u32>(good, GAME, LEAVING, 1, "another area is loaded");
	ExpectRejected<u32>(good, GAME, SLY + 0xc, 0x362c28, "somebody without gauges");
	ExpectRejected<u32>(good, GAME, SLY + 0x168, 0, "no gauge");
	ExpectRejected<u32>(good, GAME, GAUGE + 0xc, 1, "not a gauge");
	ExpectRejected<u32>(good, GAME, GAUGE + 0x13c, 1, "the gauge of somebody else");
	ExpectRejected<u32>(good, GAME, GAUGE + 0x48, 1, "the game has its gauge away");
	ExpectRejected<s32>(good, GAME, SLY + 0x16c, -1, "health below 0");
	ExpectRejected<s32>(good, GAME, SLY + 0x16c, 41, "health above the most");
	ExpectRejected<s32>(good, GAME, SLY + 0x170, 1001, "most health out of range");
	ExpectRejected<s32>(good, GAME, SLY + 0x174, -1, "power below 0");
	ExpectRejected<s32>(good, GAME, SLY + 0x174, 101, "power above the most");
	ExpectRejected<s32>(good, GAME, SLY + 0x178, 1001, "most power out of range");
	ExpectRejected<s32>(good, GAME, 0x468ddc, -1, "coins below 0");
	ExpectRejected<s32>(good, GAME, 0x468ddc, 1000000, "more coins than the game counts");
	ExpectRejected<u32>(good, GAME, SLY + 0x50, 0, "no place");
	ExpectRejected<float>(good, GAME, BODY + 0x70, 40000, "a place outside the world");
	ExpectRejected<float>(good, GAME, BODY + 0x74, NOT_A_NUMBER, "a place that is no number");
	ExpectRejected<float>(good, GAME, BODY + 0x40, NOT_A_NUMBER, "a direction that is no number");
	ExpectRejected<float>(good, GAME, BODY + 0x44, 7, "a direction that is too long");

	// With nothing left, only the rules for the most can refuse a most of 0.
	GuestMemory empty = Sly();
	empty.Put<s32>(SLY + 0x16c, 0);
	empty.Put<s32>(SLY + 0x174, 0);
	ExpectRejected<s32>(empty, GAME, SLY + 0x170, 0, "no most health, none left");
	ExpectRejected<s32>(empty, GAME, SLY + 0x178, 0, "no most power, none left");
}

TEST(GamePanels, Sly3LeavesOutWhatIsNoGadget)
{
	const auto slot = [](s32 number, s32 kind, s32 price) {
		Sly3Memory mem = Sly();
		mem.Put<s32>(SLY + 0x1250, number);
		mem.Put<s32>(0x343098 + number * 0x3c, kind);
		mem.Put<s32>(0x343098 + number * 0x3c + 12, price);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		return f[GadgetL1];
	};
	EXPECT_EQ(slot(8, 2, 100), 8 | 100 << 8);
	EXPECT_EQ(slot(-1, 2, 5), 0) << "nothing on the button";
	EXPECT_EQ(slot(0, 2, 5), 0);
	EXPECT_EQ(slot(67, 2, 5), 0) << "past the table";
	EXPECT_EQ(slot(27, -1, 0), 0) << "one that works by itself";
	EXPECT_EQ(slot(8, 2, -1), 0);
	EXPECT_EQ(slot(8, 2, 101), 0);
}

TEST(GamePanels, Sly3HasMapsOfTheOpenAreas)
{
	Sly3Memory mem = Sly();
	for (const u32 area : {3u, 8u, 15u, 23u, 31u, 35u})
	{
		mem.Put(AREA, area);
		EXPECT_EQ(mem.Read(GAME)[Scene], s32(area));
	}
	for (const u32 area : {0u, 4u, 5u, 40u, ~0u})
	{
		mem.Put(AREA, area);
		EXPECT_EQ(mem.Read(GAME)[Scene], 0);
		EXPECT_EQ(mem.Read(GAME)[Valid], 1);
	}
}

TEST(GamePanels, Sly3ReadsTheJobAndWhatToDo)
{
	Sly3Memory mem = Sly();
	const u32 job = mem.Job(u"Police HQ");
	mem.Goal(job, 3, u"This is done");
	mem.Goal(job, 2, u"");
	mem.Goal(job, 1, u"Get to the roof of police HQ");
	mem.Goal(job, 2, u"He\u2019s\n\u201chere\u201d\u2026");
	mem.Goal(job, 0, u"This is a secret");
	mem.Put(JOB, job);
	mem.Waypoint(1, 100, 200);
	mem.Waypoint(0, 300, 400);
	mem.Waypoint(-1, 500, -600);
	Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(Text(f, SLY_JOB, SLY_JOB_SIZE), "Police HQ");
	ASSERT_EQ(f[Goals], 2);
	EXPECT_EQ(Line(f, 0), "Get to the roof of police HQ");
	EXPECT_EQ(Line(f, 1), "He's \"here\" ");
	ASSERT_EQ(f[Nearby], 2);
	EXPECT_EQ(Kind(f, 0), SlyMark::Goal);
	EXPECT_EQ(PointX(f[Points]), 100);
	EXPECT_EQ(PointY(f[Points]), 200);
	EXPECT_EQ(Kind(f, 1), SlyMark::Safehouse);
	EXPECT_EQ(PointX(f[Points + 2]), 500);
	EXPECT_EQ(PointY(f[Points + 2]), -600);

	for (int i = 0; i < 5; i++)
		mem.Goal(job, 1, u"A line that is longer than the room there is for it");
	f = mem.Read(GAME);
	EXPECT_EQ(f[Goals], s32(SLY_LINE_COUNT));
	EXPECT_EQ(Line(f, 2), "A line that is longer than the room ");
	EXPECT_EQ(Text(f, SLY_GADGETS, SLY_GADGET_SIZE), "");

	mem.Put<s32>(job + 0x60, 0x50);
	EXPECT_EQ(Text(mem.Read(GAME), SLY_JOB, SLY_JOB_SIZE), "") << "a number without a text";
	mem.Put<u32>(job + 0xc, 1);
	EXPECT_EQ(mem.Read(GAME)[Goals], 0) << "what is no job counts as none";
}

TEST(GamePanels, Sly3ReadsWhereJobsBegin)
{
	Sly3Memory mem = Sly();
	const u32 first = mem.Goal(mem.Job(u"Canal Chase"), 1, u""), second = mem.Goal(mem.Job(u"Turf War!"), 1, u"");
	mem.Waypoint(-1, 1, 1);
	mem.Waypoint(0, 100, 200, first);
	mem.Waypoint(0, 0, 0, second, 0xff, false);
	mem.Waypoint(0, 0, 0, second, 2);
	mem.Waypoint(1, 0, 0);
	mem.Waypoint(2, 0, 0);
	mem.Waypoint(0, 0, 0);
	mem.Waypoint(0, 300, 400, second, 1);
	const Frame f = mem.Read(GAME);
	ASSERT_EQ(f[Nearby], 3);
	EXPECT_EQ(Kind(f, 0), SlyMark::Job);
	EXPECT_EQ(PointX(f[Points]), 100);
	EXPECT_EQ(Kind(f, 1), SlyMark::Job);
	EXPECT_EQ(PointX(f[Points + 2]), 300);
	EXPECT_EQ(Kind(f, 2), SlyMark::Safehouse);
	ASSERT_EQ(f[Goals], 2);
	EXPECT_EQ(Line(f, 0), "Canal Chase");
	EXPECT_EQ(Line(f, 1), "Turf War!");
	EXPECT_EQ(Text(f, SLY_JOB, SLY_JOB_SIZE), "");

	for (int i = 0; i < 3; i++)
		mem.Waypoint(0, 500, 600, second);
	const Frame many = mem.Read(GAME);
	EXPECT_EQ(many[Nearby], 6);
	EXPECT_EQ(many[Goals], s32(SLY_LINE_COUNT)) << "there is no room for more names";
	EXPECT_EQ(Text(many, SLY_GADGETS, SLY_GADGET_SIZE), "");
}

TEST(GamePanels, Sly3EndsListsThatGoInACircle)
{
	Sly3Memory mem = Sly();
	const u32 job = mem.Job(u"Police HQ"), goal = mem.Goal(job, 0, u"");
	mem.Put(goal + 0x74, goal);
	mem.Put(JOB, job);
	const u32 waypoint = mem.Waypoint(1, 100, 200);
	mem.Put(waypoint + 0x20, waypoint);
	const Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Valid], 1);
	EXPECT_EQ(f[Nearby], s32(SLY_MARK_COUNT));
}

TEST(GamePanels, Sly3sGaugesLeaveTheScreen)
{
	constexpr u32 pie = Bit(Item::Health) | Bit(Item::Magic), coins = Bit(Item::Money);
	const auto away = [](bool gauge, bool counter) {
		GuestMemory mem = Sly();
		for (const u32 at : {0x8c, 0x90})
		{
			if (gauge)
				mem.Put(GAUGE + at, 4000.0f);
			if (counter)
				mem.Put(COUNTER + at, 4000.0f);
		}
		return mem.Bytes();
	};
	GuestMemory mem = Sly();
	ExpectTheReaderDoesNotNotice(GAME, mem.Bytes());
	OwnDisplay display;
	EXPECT_FALSE(display.Update(GAME, mem.Bytes(), Bit(Item::Health), false)) << "the page has to draw all of it";
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), pie, false));
	EXPECT_EQ(mem.Bytes(), away(true, false));
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), pie | coins, false));
	EXPECT_EQ(mem.Bytes(), away(true, true));
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), coins, false));
	EXPECT_EQ(mem.Bytes(), away(false, true));
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
	EXPECT_EQ(mem.Bytes(), Sly().Bytes());
}

TEST(GamePanels, Sly3sGaugesAreLeftAloneWhenTheyLookDifferent)
{
	for (const u32 address : {GAUGE + 0xc, GAUGE + 0x13c, GAUGE + 0x8c, GAUGE + 0x90, COUNTER + 0xc, COUNTER + 0x8c, COUNTER + 0x90})
	{
		GuestMemory mem = Sly();
		mem.Put<u32>(address, 1);
		const std::vector<u8> before = mem.Bytes();
		EXPECT_FALSE(OwnDisplay().Update(GAME, mem.Bytes(), ~0u, false)) << std::hex << address;
		EXPECT_EQ(mem.Bytes(), before);
	}
}

TEST(GamePanels, Sly3TakesNothingFromTheStartOfMemoryForAGauge)
{
	// Where a gauge that is not there would be.
	Sly3Memory mem = Sly();
	mem.Put<u32>(0x48, 2);
	mem.Put(0x8c, 1792.0f);
	mem.Put(0x90, 1936.0f);
	Sly3Memory no_gauge = mem, no_counter = mem;
	no_gauge.Put<u32>(SLY + 0x168, 0);
	no_counter.Put<u32>(0x479764, 0);
	EXPECT_EQ(no_gauge.Read(GAME)[Valid], 0);
	for (Sly3Memory* some : {&no_gauge, &no_counter})
	{
		const std::vector<u8> before = some->Bytes();
		EXPECT_FALSE(OwnDisplay().Update(GAME, some->Bytes(), ~0u, false));
		EXPECT_EQ(some->Bytes(), before);
	}
}

// ---- The pictures ----

namespace
{
	struct Picture
	{
		int width, height;
		std::vector<u32> pixels;

		u32 At(int x, int y) const { return pixels[y * width + x]; }

		/// The numbers that a picture stands for.
		std::vector<float> Numbers() const
		{
			std::vector<float> numbers(pixels.size() / 2);
			for (size_t i = 0; i < numbers.size(); i++)
			{
				const u32 bits = pixels[i * 2] << 16 | (pixels[i * 2 + 1] & 0xffff);
				std::memcpy(&numbers[i], &bits, 4);
			}
			return numbers;
		}
	};

	/// What the game's memory gives for one of the parts of its pictures, from 0.
	std::map<std::string, Picture> Pictures(const GuestMemory& mem, int part)
	{
		std::map<std::string, Picture> pictures;
		const Parts wanted = DISC_PART << (1 + part);
		std::vector<Snapshot> shots = TexturesInMemory(GAME, wanted);
		CaptureMain(shots, mem.Bytes());
		const Parts made = PublishTextures(shots, [&](const char* name, int width, int height, int, const std::vector<u32>& pixels) {
			pictures[name] = {width, height, pixels};
			return true;
		});
		EXPECT_EQ(made, pictures.empty() ? 0 : wanted);
		return pictures;
	}

	constexpr u32 LAND = 0x00b00000, FORM = 0x00b10000, NODES = 0x00b20000, PLANES = 0x00b30000, CORNERS = 0x00b40000;

	/// A flat ground at 100 with a tower of 4000 by 4000 on it that is 900 high, east of the middle. The planes of the tower's
	/// sides come first, and then its roof and the ground.
	Sly3Memory Land()
	{
		Sly3Memory mem = Sly();
		mem.Waypoint(-1, -1500, -1500);
		mem.Waypoint(0, 1500, 1500, 0, 0xff, false);
		mem.Put<u32>(0x4786e0, LAND);
		mem.Form(LAND, FORM, 0, 0, 0);
		constexpr struct
		{
			float plane[4];
			s32 behind, front; // -1 is empty and -2 solid
		} nodes[] = {
			{{1, 0, 0, 5000}, 1, 5},
			{{-1, 0, 0, -1000}, 2, 5},
			{{0, 1, 0, 2000}, 3, 5},
			{{0, -1, 0, 2000}, 4, 5},
			{{0, 0, 1, 1000}, -2, -1},
			{{0, 0, 1, 100}, -2, -1},
		};
		mem.Put<u32>(FORM + 0x78, std::size(nodes));
		mem.Put<u32>(FORM + 0x84, NODES);
		for (u32 i = 0; i < std::size(nodes); i++)
		{
			mem.Put<u32>(NODES + i * 12, nodes[i].behind < 0 ? 0 : NODES + nodes[i].behind * 12);
			mem.Put<u32>(NODES + i * 12 + 4, nodes[i].front < 0 ? 0 : NODES + nodes[i].front * 12);
			mem.Put<u32>(NODES + i * 12 + 8, PLANES + i * 32);
			for (u32 k = 0; k < 4; k++)
				mem.Put(PLANES + i * 32 + k * 4, nodes[i].plane[k]);
		}
		mem.Put<u32>(FORM + 0xa0, 2);
		mem.Put<u32>(FORM + 0xa4, CORNERS);
		mem.Put<u32>(FORM + 0xa8, std::size(nodes));
		mem.Put<u32>(FORM + 0xac, PLANES);
		for (u32 k = 0; k < 3; k++)
		{
			mem.Put(CORNERS + k * 4, -8000.0f);
			mem.Put(CORNERS + 16 + k * 4, 8000.0f);
		}
		return mem;
	}

	/// The tower alone. Instead of the ground there is a plane at 100. Above it something is solid only below 50, which is nowhere,
	/// and below it nothing.
	Sly3Memory Hollow()
	{
		Sly3Memory mem = Land();
		const auto node = [&](u32 i, u32 behind, u32 front, float up, float distance) {
			mem.Put<u32>(NODES + i * 12, behind ? NODES + behind * 12 : 0);
			mem.Put<u32>(NODES + i * 12 + 4, front ? NODES + front * 12 : 0);
			mem.Put<u32>(NODES + i * 12 + 8, PLANES + i * 32);
			mem.Put(PLANES + i * 32 + 8, up);
			mem.Put(PLANES + i * 32 + 12, distance);
		};
		node(5, 6, 7, 1, 100);
		node(6, 0, 0, -1, -1000);
		node(7, 0, 0, 1, 50);
		mem.Put<u32>(FORM + 0x78, 8);
		mem.Put<u32>(FORM + 0xa8, 8);
		return mem;
	}

	/// The colour of the map at a place in the world.
	u32 On(const std::map<std::string, Picture>& pictures, float east, float north)
	{
		const std::vector<float> place = pictures.at("place").Numbers();
		return pictures.at("map").At(static_cast<int>((east - place[0]) / place[2]), static_cast<int>((place[1] - north) / place[2]));
	}
} // namespace

TEST(GamePanels, Sly3DrawsTheAreaFromAbove)
{
	const auto pictures = Pictures(Land(), 0);
	ASSERT_EQ(pictures.size(), 2u);
	const std::vector<float> place = pictures.at("place").Numbers();
	ASSERT_EQ(place.size(), 5u);
	EXPECT_EQ(place[0], -7500) << "as far west as the waypoints, and some more";
	EXPECT_EQ(place[1], 7500);
	EXPECT_EQ(place[3], pictures.at("map").width);
	EXPECT_EQ(place[4], pictures.at("map").height);
	EXPECT_NEAR(place[3] * place[2], 15000, place[2]);

	const u32 ground = On(pictures, 0, 0), roof = On(pictures, 2000, 0);
	EXPECT_GT(roof & 0xff00, ground & 0xff00) << "the higher, the lighter";
	EXPECT_EQ(On(pictures, 5500, 0), ground);
	EXPECT_EQ(On(pictures, 2000, 2500), ground);
	EXPECT_LT(On(pictures, 1000, 0) & 0xff00, ground & 0xff00) << "ink around the tower";
	const float near = 2.5f * place[2];
	EXPECT_EQ(On(pictures, 1000 - near, 0), ground) << "and only there";
	EXPECT_EQ(On(pictures, 1000 + near, 0), roof);
	EXPECT_EQ(On(pictures, 3000, 2000 + near), ground);
	EXPECT_EQ(On(pictures, 3000, 2000 - near), roof);

	// The program has one plane with the whole world behind it. Here it takes the place of the one in the east of the tower.
	Sly3Memory open = Land();
	open.Put<u32>(NODES + 8, 0x341dd0);
	EXPECT_EQ(On(Pictures(open, 0), 6500, 0), roof);

	// What stands in the area without anything solid changes nothing, whatever is at the start of memory.
	Sly3Memory more = Land();
	more.Put<u32>(0x4786d4, LAND + 0x2000);
	more.Put<u8>(LAND + 0x202f, 1);
	more.Put<u32>(LAND + 0x20d0, 1);
	more.Put<u32>(0x78, 5);
	EXPECT_EQ(On(Pictures(more, 0), 0, 0), ground);
}

TEST(GamePanels, Sly3LooksForGroundOnlyOnItsOwnSideOfAPlane)
{
	const auto pictures = Pictures(Hollow(), 0);
	EXPECT_EQ(On(pictures, 0, 0) >> 24, 0u);
	EXPECT_EQ(On(pictures, 3000, 0) >> 24, 255u) << "the tower";
}

TEST(GamePanels, Sly3TurnsWhatStandsInTheArea)
{
	// The tower again as a thing of its own, a quarter turned to the left around the origin.
	Sly3Memory mem = Land();
	mem.Put<u32>(0x4786d4, LAND + 0x2000);
	mem.Form(LAND + 0x2000, LAND + 0x3000, 0, 0, 0);
	for (const u32 at : {0x78, 0x84, 0xa0, 0xa4, 0xa8, 0xac})
		mem.Put<u32>(LAND + 0x3000 + at, mem.Value(FORM + at));
	const float axes[3][3] = {{0, 1, 0}, {-1, 0, 0}, {0, 0, 1}};
	for (u32 i = 0; i < 9; i++)
		mem.Put(LAND + 0x3030 + i / 3 * 16 + i % 3 * 4, axes[i / 3][i % 3]);
	const auto pictures = Pictures(mem, 0);
	EXPECT_EQ(On(pictures, 0, 2000), On(pictures, 2000, 0));
	EXPECT_NE(On(pictures, 0, -2000), On(pictures, 2000, 0));

	mem.Put<u8>(LAND + 0x202f, 8);
	EXPECT_NE(On(Pictures(mem, 0), 0, 2000), On(pictures, 2000, 0)) << "it is not there now";

	// And as a second part of the area.
	mem = Land();
	mem.Put<u32>(LAND + 0xd0, 2);
	for (u32 at = 0; at < 0xd0; at += 4)
		mem.Put<u32>(FORM + 0xd0 + at, mem.Value(FORM + at));
	mem.Put(FORM + 0xd0 + 0x60, -4000.0f);
	const auto twice = Pictures(mem, 0);
	EXPECT_EQ(On(twice, -2000, 0), On(twice, 2000, 0));
	EXPECT_NE(On(Pictures(Land(), 0), -2000, 0), On(twice, 2000, 0));
}

TEST(GamePanels, Sly3LeavesOutWhatHangsInTheAirAndWhatIsSmall)
{
	// A plate of 1000 by 1000 over the ground in the west, at a height of 1200 and then of 1400. The ground is at 100. Where there
	// is none, the waypoints are, also at 100.
	constexpr u32 plate = LAND + 0x4000, form = LAND + 0x6000;
	const auto with = [](float height, float half, bool ground = true) {
		Sly3Memory mem = ground ? Land() : Hollow();
		mem.Put<u32>(0x4786d4, plate);
		mem.Form(plate, form, -2000, 0, height);
		const float planes[5][4] = {{1, 0, 0, half}, {-1, 0, 0, half}, {0, 1, 0, half}, {0, -1, 0, half}, {0, 0, 1, 10}};
		for (u32 i = 0; i < 5; i++)
		{
			mem.Put<u32>(form + 0x200 + i * 12, i == 4 ? 0 : form + 0x200 + (i + 1) * 12);
			mem.Put<u32>(form + 0x208 + i * 12, form + 0x400 + i * 32);
			for (u32 k = 0; k < 4; k++)
				mem.Put(form + 0x400 + i * 32 + k * 4, planes[i][k]);
		}
		mem.Put<u32>(form + 0x78, 5);
		mem.Put<u32>(form + 0x84, form + 0x200);
		mem.Put<u32>(form + 0xa0, 2);
		mem.Put<u32>(form + 0xa4, form + 0x600);
		mem.Put<u32>(form + 0xa8, 5);
		mem.Put<u32>(form + 0xac, form + 0x400);
		for (u32 k = 0; k < 3; k++)
		{
			mem.Put(form + 0x600 + k * 4, k == 2 ? 0.0f : -half);
			mem.Put(form + 0x610 + k * 4, k == 2 ? 10.0f : half);
		}
		const auto pictures = Pictures(mem, 0);
		return On(pictures, -2000, 0) != On(pictures, -4000, 0);
	};
	EXPECT_TRUE(with(1200, 500));
	EXPECT_FALSE(with(1400, 500));
	EXPECT_FALSE(with(1200, 200)) << "a small thing could be something to find";
	EXPECT_TRUE(with(1200, 500, false));
	EXPECT_FALSE(with(1400, 500, false));
}

TEST(GamePanels, Sly3DrawsTheWallsAroundTheAreaDark)
{
	const auto tower = [](float height) {
		Sly3Memory mem = Land();
		mem.Put(PLANES + 4 * 32 + 12, height);
		const auto pictures = Pictures(mem, 0);
		return std::pair((On(pictures, 3000, 0) >> 8) & 255, (On(pictures, 0, 0) >> 8) & 255);
	};
	const auto [roof, ground] = tower(2500);
	EXPECT_GT(roof, ground);
	const auto [wall, same] = tower(2700);
	EXPECT_LT(wall, ground) << "far above the waypoints, and larger than a roof";
	EXPECT_EQ(same, ground);

	// One of 1000 by 1000 is no wall, however high it is.
	Sly3Memory mem = Land();
	mem.Put(PLANES + 0 * 32 + 12, 2000.0f);
	mem.Put(PLANES + 2 * 32 + 12, 500.0f);
	mem.Put(PLANES + 3 * 32 + 12, 500.0f);
	mem.Put(PLANES + 4 * 32 + 12, 2700.0f);
	const auto pictures = Pictures(mem, 0);
	EXPECT_GT(On(pictures, 1500, 0) & 0xff00, On(pictures, 0, 0) & 0xff00);
}

TEST(GamePanels, Sly3HasNoMapOfWhatDoesNotHoldTogether)
{
	EXPECT_FALSE(Pictures(Land(), 0).empty());
	const auto broken = [](u32 address, u32 value) {
		Sly3Memory mem = Land();
		mem.Put(address, value);
		return Pictures(mem, 0).empty();
	};
	EXPECT_TRUE(broken(AREA, 5)) << "a building";
	EXPECT_TRUE(broken(LEAVING, 1));
	EXPECT_TRUE(broken(0x478a40, 0)) << "no waypoints";
	EXPECT_TRUE(broken(0x4786e0, 0)) << "no land";
	EXPECT_TRUE(broken(LAND + 0xd4, 0));
	EXPECT_TRUE(broken(LAND + 0xd0, 0));
	EXPECT_TRUE(broken(FORM + 0x78, 0));
	EXPECT_TRUE(broken(FORM + 0x1c, 0x4000)) << "nothing to stand on";
	EXPECT_TRUE(broken(FORM + 0x78, 0x7fffffff));
	EXPECT_TRUE(broken(FORM + 0x84, 0));
	EXPECT_TRUE(broken(FORM + 0xa0, (13 << 20) / 16)) << "more than any area of the game has";
	EXPECT_TRUE(broken(FORM + 0xa0, 0x7fffffff));
	EXPECT_TRUE(broken(FORM + 0xa4, 0));
	EXPECT_TRUE(broken(FORM + 0xa8, 0x7fffffff));
	EXPECT_TRUE(broken(FORM + 0xac, 0));
	EXPECT_TRUE(broken(LAND + 0x2f, 8)) << "it is not there now";
	EXPECT_TRUE(broken(NODES + 8, PLANES + 6 * 32)) << "a plane that is not there";
	EXPECT_TRUE(broken(NODES, NODES + 6 * 12)) << "a branch to a node that is not there";
	EXPECT_TRUE(broken(CORNERS, 0x7f000000)) << "a corner outside the world";
	EXPECT_TRUE(broken(NODES + 5 * 12 + 4, NODES)) << "nodes in a circle";

	Sly3Memory mem = Land();
	mem.Put<u32>(FORM + 0x78, 1000);
	mem.Put<u32>(FORM + 0x84, MEMORY_SIZE - 0x2000);
	EXPECT_TRUE(Pictures(mem, 0).empty()) << "past the end of memory";
}

namespace
{
	constexpr u32 PEOPLE = 0x00c00000, TEXT = 0x00c10000, ROWS = 0x00c20000, PACKET = 0x00c30000, ALPHABET = 0x00c40000;

	/// The game's drawings, all of them the same: a red square of 320 by 320 units with a hole of 160 by 160 in its middle.
	Sly3Memory Art()
	{
		Sly3Memory mem = Sly();
		u32 at = PACKET + 8;
		const auto word = [&](u32 value) { mem.Put(std::exchange(at, at + 4), value); };
		const auto unpack = [&](u32 command, u32 number) { word(command << 24 | number << 16); };
		word(0x11000000);
		unpack(0x6a, 2); // the table: a fan of four on layer 1, and a strip of four on layer 0
		word(1 | 4 << 8 | 1 << 16 | 2 << 24);
		word(4 | 0 << 8);
		unpack(0x6e, 2); // their colours: nothing, and red
		word(0);
		word(0x7f0000ff);
		const auto corner = [&](s16 x, s16 y) { word(u16(x) | u32(u16(y)) << 16); };
		unpack(0x65, 4);
		corner(-80, -80), corner(80, -80), corner(80, 80), corner(-80, 80);
		unpack(0x65, 4);
		corner(-160, -160), corner(160, -160), corner(-160, 160), corner(160, 160);
		while (at % 16)
			word(0);
		mem.Put<u32>(PACKET, (at - PACKET) / 16 - 1 | 6 << 28);

		const auto rows = [&](u32 art, u32 pointer, u32 kind) {
			mem.Put(pointer, art);
			mem.Put(art + 0xc, kind);
			mem.Put<u32>(art + 0x40, 150);
			mem.Put(art + 0x44, ROWS);
		};
		rows(PEOPLE, 0x4797bc, ART_CLASS);
		rows(COUNTER, 0x479764, COUNTER_CLASS);
		for (const u32 row : {4, 25, 49, 93, 105, 107, 7})
		{
			mem.Put<u32>(ROWS + row * 48 + 4, 1);
			mem.Put(ROWS + row * 48 + 0x1c, PACKET);
		}
		rows(TEXT, 0x4797b4, ART_CLASS);
		mem.Put(TEXT + 0x44, TEXT + 0x1000);
		for (const u32 number : {0, 2})
		{
			const u32 row = TEXT + 0x1000 + number * 48;
			mem.Put<u32>(row + 4, 8);
			mem.Put<u32>(row + 0xc, 1);
			mem.Put(row + 0x10, ALPHABET);
		}
		mem.Put<u32>(ALPHABET, 'A');
		mem.Put(ALPHABET + 8, ROWS + 7 * 48);
		return mem;
	}
} // namespace

TEST(GamePanels, Sly3DrawsTheGamesShapes)
{
	const auto pictures = Pictures(Art(), 1);
	for (const char* name : {"sly", "bentley", "murray", "guru", "panda", "coin", "letters", "titles"})
		ASSERT_TRUE(pictures.contains(name)) << name;
	EXPECT_EQ(pictures.size(), 8u);
	const Picture& coin = pictures.at("coin");
	const int size = coin.width;
	EXPECT_EQ(coin.At(size / 8, size / 8), 0xffff0000u);
	EXPECT_EQ(coin.At(size / 2, size / 2), 0u) << "the hole is on the higher layer";
	EXPECT_EQ(coin.At(0, 0), 0u) << "the margin";

	// Only the A is there, which is the 26th.
	const Picture& letters = pictures.at("letters");
	const int cell = letters.width / 13;
	for (int i = 0; i < 78; i++)
	{
		bool inked = false;
		for (int k = 0; k < cell * cell; k++)
			inked |= letters.At(i % 13 * cell + k % cell, i / 13 * cell + k / cell) != 0;
		EXPECT_EQ(inked, i == 25) << i;
	}
}

TEST(GamePanels, Sly3TakesTheSignOfTheOneWhoIsPlayed)
{
	// The first three have it in the eleventh shape of their gauge, and the next two in the tenth.
	constexpr u32 classes[] = {0x35bc10, 0x352788, 0x35dc50, 0x3646c8, 0x35e930};
	for (const u32 number : {10u, 11u})
	{
		Sly3Memory mem = Art();
		mem.Put<u32>(GAUGE + 0x40, 20);
		mem.Put(GAUGE + 0x44, ROWS);
		mem.Put<u32>(ROWS + number * 48 + 4, 1);
		mem.Put(ROWS + number * 48 + 0x1c, PACKET);
		for (int i = 0; i < 5; i++)
		{
			mem.Put(SLY + 0xc, classes[i]);
			const auto pictures = Pictures(mem, 2);
			ASSERT_EQ(pictures.size(), number == (i < 3 ? 11 : 10) ? 1u : 0u) << i;
			if (!pictures.empty())
				EXPECT_EQ(pictures.begin()->first, "sign" + std::to_string(i));
		}
		mem.Put<u32>(SLY + 0xc, 1);
		EXPECT_TRUE(Pictures(mem, 2).empty());
		mem.Put(SLY + 0xc, classes[number == 11 ? 0 : 3]);
		EXPECT_FALSE(Pictures(mem, 2).empty());
		mem.Put<u32>(GAUGE + 0x13c, 1);
		EXPECT_TRUE(Pictures(mem, 2).empty()) << "the gauge of somebody else";
	}
}

TEST(GamePanels, Sly3HasNoShapesOfWhatDoesNotHoldTogether)
{
	const auto broken = [](u32 address, u32 value) {
		Sly3Memory mem = Art();
		mem.Put(address, value);
		return Pictures(mem, 1).empty();
	};
	EXPECT_TRUE(broken(0x4797bc, 0));
	EXPECT_TRUE(broken(PEOPLE + 0xc, 1));
	EXPECT_TRUE(broken(PEOPLE + 0x40, 100)) << "fewer rows than it needs";
	EXPECT_TRUE(broken(ROWS + 107 * 48 + 4, 2)) << "the arms";
	EXPECT_TRUE(broken(ROWS + 4 * 48 + 4, 2)) << "not a shape";
	EXPECT_TRUE(broken(PACKET, 4 | 3 << 28)) << "a tag of another kind";
	EXPECT_TRUE(broken(PACKET, 1 | 1 << 28)) << "a packet that goes on into something else";
	EXPECT_TRUE(broken(PACKET + 0x10, 4 | 200 << 8)) << "more corners than there are";
	EXPECT_TRUE(broken(TEXT + 0x1004, 1)) << "not a lettering";
	EXPECT_TRUE(broken(TEXT + 0x100c, 100000));
	EXPECT_TRUE(broken(TEXT + 0x1010, 0));

	Sly3Memory mem = Art();
	mem.Put<u32>(PACKET + 0x18, 0);
	mem.Put<u32>(PACKET + 0x1c, 0x6e010000);
	EXPECT_TRUE(Pictures(mem, 1).empty()) << "a strip without a colour";
}

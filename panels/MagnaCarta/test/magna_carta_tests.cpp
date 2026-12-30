// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Magna Carta's panel: its reader, what it takes off the game's screen, and the pictures it makes from the disc.

#include "panels/MagnaCarta/Layout.h"
#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"

#include <zlib.h>

#include <functional>
#include <random>

using namespace GamePanelTest;

namespace
{
	constexpr Game GAME = Game::MagnaCarta;

	// The words of the program, its classes, and objects at places made up here.
	constexpr u32 DATA_AT = 0x55433c, NAMES_AT = 0x56c0b0, NAME_COUNT = 0x56c0b4;
	constexpr u32 LISTS = 0x9ac2a0, MAGI = 0x9af8a0, FIELD = 0x9ae460, FIGHT = 0x9aebe0, STATUS = 0x9abee0, PARTY = 0x9abfa0, CHI = 0x9aee20, WINDOWS = 0x9aa0e0;
	constexpr u32 PLAYER_CLASS = 0xda3540, TEXTURE = 0x9fe190, EVENT = 0x9ac420;
	constexpr u32 DATA = 0x00a00000, RULES = 0x00a10000, CREW = 0x00a20000, INFO = 0x00a30000, CONTROL = 0x00a40000, SCREEN = 0x00a50000, DISPLAY = 0x00a60000;
	constexpr u32 NAMES = 0x00a70000, FRAME = 0x00a80000, STATE = 0x00a81000, PICTURE = 0x00a82000, PACKAGE = 0x00a83000, WALKER = 0x00a84000, PLUG = 0x00a85000;
	constexpr u32 STATUSES = 0x00a90000, FIELDS = 0x00aa0000, PLACES = 0x00ab0000, NAME = 0x00ac0000, ELEMENTS = 0x00ad0000, MARKS = 0x00ae0000, THING = 0x00af0000;
	constexpr u32 TEAM = 0x00b00000, FIGHTERS = 0x00b10000, STYLES = 0x00b20000, RHYTHMS = 0x00b30000, EVENTS = 0x00b40000;
	constexpr u32 STATE_NAME = 1, PACKAGE_NAME = 2;

	/// The places of the display's parts on the screen, as numbers in the code that draws them.
	struct Word
	{
		u32 address, bits, shown, hidden, item;
	};
	constexpr u32 MAP = Bit(Item::Map), ENERGY = Bit(Item::Energy), LEAD = Bit(Item::Party);
	constexpr Word WORDS[] = {{0x1012a90, 0xffffffff, 0x43eb0000, 0x447a0000, MAP}, {0x1012ae8, 0xffffffff, 0x1e000000, 0x1e447a00, ENERGY},
		{0xfdfe94, 0xffffff, 0x43be00, 0x447a00, LEAD}, {0xfdfeb0, 0xffffffff, 0x3f390000, 0x3f39447a, ENERGY}};
	constexpr u32 BESIDE = 0x55555555; // what the words have in their other bits

	void PutText(GuestMemory& mem, u32 at, std::string_view text)
	{
		for (size_t i = 0; i <= text.size(); i++)
			mem.Put<u8>(at + i, i < text.size() ? text[i] : 0);
	}

	void PutObject(GuestMemory& mem, u32 at, u32 of) { mem.Put(at + 0x24, of); }

	void PutName(GuestMemory& mem, u32 number, std::string_view text)
	{
		mem.Put(NAMES + number * 4, NAMES + 0x1000 + number * 0x100);
		PutText(mem, NAMES + 0x1000 + number * 0x100 + 8, text);
	}

	void PutMember(GuestMemory& mem, u32 index, u32 who, s32 level, s32 health, s32 most, s32 gained)
	{
		const u32 status = STATUSES + 0x1000 + index * 0x100;
		mem.Put(CREW + 0x34 + index * 4, who);
		mem.Put(STATUSES + index * 4, status);
		PutObject(mem, status, STATUS);
		mem.Put(status + 0x2c, who);
		mem.Put(status + 0x34, most);
		mem.Put(status + 0xa8, level);
		mem.Put(status + 0xac, health);
		mem.Put(status + 0xbc, gained);
	}

	/// In a house: three of four fight, the map has a door and a chest.
	GuestMemory Walking()
	{
		GuestMemory mem;
		mem.Put(DATA_AT, DATA);
		mem.Put(NAMES_AT, NAMES);
		mem.Put<u32>(NAME_COUNT, 3);
		PutName(mem, STATE_NAME, "MrtsFieldStateAdventure");
		PutName(mem, PACKAGE_NAME, "00004721");
		PutObject(mem, DATA, LISTS);
		mem.Put(DATA + 0x7d4, RULES);
		mem.Put(DATA + 0x330, CREW);
		mem.Put(DATA + 0x220, STATUSES);
		mem.Put<u32>(DATA + 0x224, 4);
		mem.Put<s32>(DATA + 0x7ec, 1250);
		PutObject(mem, RULES, MAGI);
		mem.Put(RULES + 0xc, FRAME);
		mem.Put(FRAME + 4, STATE);
		mem.Put(STATE + 0x20, STATE_NAME);
		mem.Put(RULES + 0x21c, INFO);
		mem.Put<u8>(RULES + 0x24b, 1);
		mem.Put(RULES + 0x3b0, PLUG);
		mem.Put(RULES + 0x57c, EVENTS);
		PutObject(mem, EVENTS, EVENT);
		mem.Put<u32>(EVENTS + 0x118, 1);
		mem.Put(RULES + 0x3ec, ELEMENTS);
		mem.Put(INFO + 0x34c, SCREEN);
		mem.Put(INFO + 0x358, CONTROL);
		PutObject(mem, SCREEN, WINDOWS);
		mem.Put<u32>(SCREEN + 0x74, 0x8000);
		PutObject(mem, CONTROL, PLAYER_CLASS);
		mem.Put(CONTROL + 0x414, DISPLAY);
		PutObject(mem, DISPLAY, FIELD);
		mem.Put<u32>(DISPLAY + 0x484, 1);
		PutObject(mem, CREW, PARTY);
		mem.Put<u32>(CREW + 0x30, 13461);
		for (u32 i = 0; i < 11; i++)
			mem.Put<s32>(CREW + 0x34 + i * 4, -1);
		for (const auto& [i, one] : {std::pair{0u, 0u}, {1u, 2u}, {2u, 3u}})
			mem.Put(CREW + 0x60 + i * 4, one);
		PutMember(mem, 0, 0, 5, 337, 337, 40);
		PutMember(mem, 1, 8, 6, 100, 301, 0);
		PutMember(mem, 2, 1, 7, 0, 280, 99);
		PutMember(mem, 3, 12, 40, 999, 2000, 100);
		// The second place of two belongs to this part of the world.
		mem.Put(DATA + 0xac, FIELDS);
		mem.Put<u32>(DATA + 0xb0, 2);
		mem.Put<u32>(FIELDS + 4, 99);
		mem.Put<u32>(FIELDS + 0x14, 13461);
		mem.Put<u32>(FIELDS + 0x18, 38);
		mem.Put(DATA + 0xa0, PLACES);
		mem.Put<u32>(DATA + 0xa4, 2);
		mem.Put<u32>(PLACES + 0x40, 38);
		mem.Put(PLACES + 0x68, NAME);
		PutText(mem, NAME, "Headquarters");
		PutObject(mem, ELEMENTS, CHI);
		for (u32 i = 0; i < 8; i++)
			mem.Put(ELEMENTS + 0x2c + i * 4, i * 0.9f);
		// A map of 1270 by 2540, from -1000, 500 on.
		mem.Put(DISPLAY + 0x4a8, PICTURE);
		PutObject(mem, PICTURE, TEXTURE);
		mem.Put(PICTURE + 0x18, PACKAGE);
		mem.Put(PACKAGE + 0x20, PACKAGE_NAME);
		mem.Put(DISPLAY + 0x4d8, -1000.0f);
		mem.Put(DISPLAY + 0x4dc, 500.0f);
		mem.Put(DISPLAY + 0x4e0, 1270.0f);
		mem.Put(DISPLAY + 0x4e4, 2540.0f);
		mem.Put(PLUG + 0x1ec, WALKER);
		mem.Put(WALKER + 0xd0, -500.0f);
		mem.Put(WALKER + 0xd4, 1100.0f);
		mem.Put<u32>(WALKER + 0xe0, 0x4000);
		mem.Put(DISPLAY + 0x4ac, MARKS);
		mem.Put<u32>(DISPLAY + 0x4b0, 2);
		mem.Put<u8>(MARKS, 5);
		mem.Put(MARKS + 8, -900.0f);
		mem.Put(MARKS + 12, 700.0f);
		mem.Put<u32>(MARKS + 0x18, 0xffffc000);
		mem.Put<u8>(MARKS + 0x20, 3);
		mem.Put(MARKS + 0x24, THING);
		mem.Put(THING + 0xd0, -1100.0f);
		mem.Put(THING + 0xd4, 1770.0f);
		for (const Word& word : WORDS)
			mem.Put(word.address, word.shown | (BESIDE & ~word.bits));
		return mem;
	}

	GuestMemory Fighting()
	{
		GuestMemory mem = Walking();
		PutName(mem, STATE_NAME, "MrtsBattleStateMenuCommand");
		mem.Put<u8>(RULES + 0x24b, 2);
		PutObject(mem, DISPLAY, FIGHT);
		mem.Put<u32>(DISPLAY + 0x76c, 0x800);
		mem.Put(DISPLAY + 0x550, 93.0f);
		mem.Put(DISPLAY + 0x554, 186.0f);
		mem.Put(DISPLAY + 0x558, 46.5f);
		mem.Put(DISPLAY + 0x55c, 37.2f);
		// The styles, and what each element wants: circle, cross, and for the third one cross, circle, circle.
		mem.Put(DATA + 0x40, STYLES);
		mem.Put<u32>(DATA + 0x44, 3);
		for (const auto& [i, name] : {std::pair{0u, "Fuget"}, {1u, "Ten'en Sho"}, {2u, "A style with a name that is long"}})
		{
			mem.Put<u32>(STYLES + i * 0x64, i * 2);
			mem.Put(STYLES + i * 0x64 + 4, STYLES + 0x1000 + i * 0x40);
			PutText(mem, STYLES + 0x1000 + i * 0x40, name);
		}
		mem.Put(DATA + 0x64, RHYTHMS);
		mem.Put<u32>(DATA + 0x68, 8);
		mem.Put<u32>(RHYTHMS + 2 * 0x4c + 0x20, 1);
		mem.Put<u32>(RHYTHMS + 7 * 0x4c + 0x28, 1);
		PutText(mem, STYLES + 0x2000, "Blitz Blade");
		// In the team they stand in another order than in the party.
		mem.Put(RULES + 0x390, TEAM);
		mem.Put(TEAM + 0x38, TEAM + 0x100);
		mem.Put<u32>(TEAM + 0x3c, 3);
		for (const auto& [i, member] : {std::pair{0u, 2u}, {1u, 0u}, {2u, 3u}})
		{
			const u32 fighter = FIGHTERS + i * 0x1000, character = fighter + 0x800, status = STATUSES + 0x1000 + member * 0x100;
			mem.Put(TEAM + 0x100 + i * 4, fighter);
			mem.Put(fighter + 0x20c, character);
			mem.Put(character + 0x60, status);
			mem.Put<u32>(status + 0x98, 1);
			mem.Put<u32>(status + 0xa0, 1 + i % 2);
			mem.Put(status + 0xe4, status + 0xf0);
			mem.Put<u32>(status + 0xe8, 3);
			for (u32 j = 0; j < 3; j++)
				mem.Put<u32>(status + 0xf0 + j * 0xc, j * 2);
			const u32 skill = fighter + 0x548 + 0x70 + 0x3c;
			mem.Put<u32>(skill, i == 2 ? 0xffffffff : 30);
			mem.Put(skill + 4, STYLES + 0x2000);
			mem.Put<u32>(skill + 0x20, i == 0 ? 8 : 3);
			mem.Put(fighter + 0x6c8, -1.0f);
		}
		mem.Put(RULES + 0x3b0, FIGHTERS + 0x1000);
		return mem;
	}

	std::string TextOf(const Frame& f, u32 at = MAGNA_TEXT_AT, u32 size = MAGNA_TEXT_SIZE)
	{
		std::string text;
		for (u32 i = 0; i < size * 4; i++)
		{
			if (const char c = static_cast<char>(f[Points + at + i / 4] >> i % 4 * 8 & 0xff))
				text += c;
		}
		return text;
	}

	struct Fighter
	{
		s32 skill;
		std::string name, style;
	};
	Fighter FighterOf(const Frame& f, u32 i)
	{
		const u32 at = MAGNA_FIGHTER_AT + i * MAGNA_FIGHTER_SIZE;
		return {f[Points + at], TextOf(f, at + 1, MAGNA_NAME_SIZE), TextOf(f, at + 1 + MAGNA_NAME_SIZE, MAGNA_NAME_SIZE)};
	}

} // namespace

TEST(MagnaCarta, ReadsThePartyAndThePlace)
{
	const Frame f = Walking().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[InFight], 0);
	EXPECT_EQ(f[Money], 1250);
	EXPECT_EQ(TextOf(f), "Headquarters");
	ASSERT_EQ(f[Members], 4);
	// First those who fight, and each group in the order of the party.
	EXPECT_EQ(f[Points], 0 | 5 << 8 | 40 << 16 | s32{MAGNA_FIGHTS});
	EXPECT_EQ(f[Points + 1], 337 << 16 | 337);
	EXPECT_EQ(f[Points + 2], 1 | 7 << 8 | 99 << 16 | s32{MAGNA_FIGHTS});
	EXPECT_EQ(f[Points + 3], 280 << 16);
	EXPECT_EQ(f[Points + 4], 12 | 40 << 8 | 100 << 16 | s32{MAGNA_FIGHTS});
	EXPECT_EQ(f[Points + 5], 2000 << 16 | 999);
	EXPECT_EQ(f[Points + 6], 8 | 6 << 8);
	EXPECT_EQ(f[Points + 7], 301 << 16 | 100);
	EXPECT_EQ(f[Points + 8], 0);
	// 0, 0.9, 1.8 and so on, and the game counts only what is whole.
	EXPECT_EQ(static_cast<u32>(f[MagnaChi]), 0x65432100u);
}

TEST(MagnaCarta, HasNoChiInATown)
{
	const auto chi = [](GuestMemory mem, float now, float most) {
		for (u32 i = 0; i < 8; i++)
			mem.Put(ELEMENTS + 0x2c + i * 4, i == 3 ? now : 0.0f);
		mem.Put(ELEMENTS + 0x4c, most);
		return mem.Read(GAME)[MagnaChi];
	};
	EXPECT_EQ(chi(Walking(), 0, 0), -1);
	EXPECT_EQ(chi(Walking(), 0, 5), 0) << "used up";
	EXPECT_EQ(chi(Walking(), 7.9f, 0), 0x7000);
	EXPECT_EQ(chi(Walking(), 1e30f, 0), 0xe000);
	EXPECT_EQ(chi(Walking(), NOT_A_NUMBER, 5), 0);
	EXPECT_EQ(chi(Fighting(), 0, 0), 0);
	GuestMemory mem = Walking();
	mem.Put(RULES + 0x3ec, 0u);
	EXPECT_EQ(mem.Read(GAME)[MagnaChi], -1);
}

TEST(MagnaCarta, ReadsTheMap)
{
	GuestMemory mem = Walking();
	Frame f = mem.Read(GAME);
	EXPECT_EQ(f[Scene], 4721);
	EXPECT_EQ(f[East], 800); // 500 of 1270, on 127 dots
	EXPECT_EQ(f[North], 480);
	EXPECT_EQ(f[Facing], 180);
	EXPECT_EQ(f[MagnaTurn], 0);
	ASSERT_EQ(f[Nearby], 2);
	const u32 at = Points + MAGNA_MARK_AT;
	EXPECT_EQ(PointX(f[at]), 160);
	EXPECT_EQ(PointY(f[at]), 160);
	EXPECT_EQ(f[at + 1], 5);
	// A thing that moves is where it is now, also beyond the picture.
	EXPECT_EQ(PointX(f[at + 2]), -160);
	EXPECT_EQ(PointY(f[at + 2]), 1016);
	EXPECT_EQ(f[at + 3], 3 | 90 << 8);
	mem.Put<u32>(THING + 0xe0, 0x4000);
	mem.Put<u32>(WALKER + 0xe0, 0xffff0000);
	EXPECT_EQ(mem.Read(GAME)[at + 3], 3 | 180 << 8);
	EXPECT_EQ(mem.Read(GAME)[Facing], 90);
	mem.Put<u32>(THING + 0xe0, 0);

	mem.Put<u8>(DISPLAY + 0x51c, 3);
	mem.Put<u8>(MARKS, 9); // none that the game knows
	f = mem.Read(GAME);
	EXPECT_EQ(f[MagnaTurn], 3);
	EXPECT_EQ(f[Nearby], 1);
	EXPECT_EQ(f[at + 1], 3 | 90 << 8);

	mem.Put(THING + 0xd0, 360.0f); // 86 dots away, where the map cannot show it
	EXPECT_EQ(mem.Read(GAME)[Nearby], 0);
	mem.Put(THING + 0xd0, -500.0f);
	mem.Put(THING + 0xd4, 2600.0f);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 0);

	mem.Put<u32>(DISPLAY + 0x4b0, 0xffffffff);
	for (u32 i = 0; i < 40; i++)
	{
		mem.Put<u8>(MARKS + i * 0x20, 1);
		mem.Put<u32>(MARKS + i * 0x20 + 4, 0);
		mem.Put(MARKS + i * 0x20 + 8, -500.0f);
		mem.Put(MARKS + i * 0x20 + 12, 1100.0f);
	}
	EXPECT_EQ(mem.Read(GAME)[Nearby], s32{MAGNA_MARKS});
}

TEST(MagnaCarta, HasNoMapWhereTheGameHasNone)
{
	const auto none = [](u32 address, auto value, const char* what) {
		GuestMemory mem = Walking();
		mem.Put(address, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1) << what;
		EXPECT_EQ(f[Scene], 0) << what;
		EXPECT_EQ(f[East], 0) << what;
		EXPECT_EQ(f[Nearby], 0) << what;
	};
	none(DISPLAY + 0x4a8, 0u, "no picture");
	none(PICTURE + 0x24, STATUS, "something else");
	none(DISPLAY + 0x51c, u8{4}, "turned by more than a circle");
	none(DISPLAY + 0x4e0, 0.0f, "no width");
	none(DISPLAY + 0x4e4, NOT_A_NUMBER, "no height");
	none(PLUG + 0x1ec, 0u, "nobody walks");
	none(WALKER + 0xd0, NOT_A_NUMBER, "nowhere");
	none(WALKER + 0xd4, 1e9f, "far away");
	GuestMemory mem = Walking();
	PutName(mem, PACKAGE_NAME, "Engine");
	EXPECT_EQ(mem.Read(GAME)[Scene], 0);
	PutName(mem, PACKAGE_NAME, "Core");
	EXPECT_EQ(mem.Read(GAME)[Scene], 0);
	PutName(mem, PACKAGE_NAME, "99999999999999");
	EXPECT_EQ(mem.Read(GAME)[Scene], 0);
	mem = Walking();
	mem.Put(MARKS + 8, NOT_A_NUMBER);
	EXPECT_EQ(mem.Read(GAME)[Nearby], 1) << "one mark that is nowhere";
}

TEST(MagnaCarta, ReadsAFight)
{
	const Frame f = Fighting().Read(GAME);
	ASSERT_EQ(f[Valid], 1);
	EXPECT_EQ(f[InFight], 1);
	EXPECT_EQ(f[Members], 4);
	EXPECT_EQ(f[MagnaLead], 500);
	EXPECT_EQ(f[MagnaFoeLead], 1000);
	EXPECT_EQ(f[MagnaLeadCost], 250);
	EXPECT_EQ(f[MagnaFoeLeadCost], 200);
	EXPECT_EQ(f[Scene], 0);
	EXPECT_EQ(TextOf(f), "");
	GuestMemory mem = Fighting();
	mem.Put(DISPLAY + 0x550, NOT_A_NUMBER);
	mem.Put(DISPLAY + 0x554, 1000.0f);
	EXPECT_EQ(mem.Read(GAME)[MagnaLead], 0);
	EXPECT_EQ(mem.Read(GAME)[MagnaFoeLead], 1000);
	mem.Put(DISPLAY + 0x550, -50.0f);
	EXPECT_EQ(mem.Read(GAME)[MagnaLead], 0);
}

TEST(MagnaCarta, ReadsStylesAndSkills)
{
	const Frame f = Fighting().Read(GAME);
	// The party's order: numbers 0, 1 and 12.
	const Fighter first = FighterOf(f, 0), second = FighterOf(f, 1), third = FighterOf(f, 2);
	EXPECT_EQ(first.skill, 3 | MAGNA_CROSS | MAGNA_KNOWN | MAGNA_CHOSEN);
	EXPECT_EQ(first.name, "Blitz Blade");
	EXPECT_EQ(first.style, "A style with a name ");
	EXPECT_EQ(second.skill, 8 | MAGNA_CROSS << 2 | MAGNA_KNOWN);
	EXPECT_EQ(second.style, "Ten'en Sho");
	EXPECT_EQ(third.skill, 0) << "no skill";
	EXPECT_EQ(third.name, "");
	EXPECT_EQ(third.style, "Ten'en Sho");

	GuestMemory mem = Fighting();
	mem.Put(FIGHTERS + 0x1000 + 0x6c8, 3.0f); // confused, so that the game hides the buttons
	EXPECT_EQ(FighterOf(mem.Read(GAME), 0).skill, 3 | MAGNA_CHOSEN);
	mem = Fighting();
	mem.Put<u32>(DATA + 0x68, 7);
	EXPECT_EQ(FighterOf(mem.Read(GAME), 0).skill, 3 | MAGNA_CHOSEN);

	const auto nothing = [](u32 address, auto value) {
		GuestMemory mem = Fighting();
		mem.Put(address, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		return FighterOf(f, 0);
	};
	const u32 status = STATUSES + 0x1000, skill = FIGHTERS + 0x1000 + 0x548 + 0x70 + 0x3c;
	EXPECT_EQ(nothing(RULES + 0x390, 0u).skill, 0);
	EXPECT_EQ(nothing(TEAM + 0x3c, 1u).skill, 0);
	EXPECT_EQ(nothing(FIGHTERS + 0x1000 + 0x20c, 0u).skill, 0);
	EXPECT_EQ(nothing(status + 0x98, 3u).skill, s32{MAGNA_CHOSEN});
	mem = Fighting();
	mem.Put<u32>(status + 0x98, 3);
	mem.Put<u32>(skill + 2 * 0x70 + 0x20, 1);
	EXPECT_EQ(FighterOf(mem.Read(GAME), 0).skill, s32{MAGNA_CHOSEN}) << "a style that there cannot be";
	EXPECT_EQ(nothing(skill + 0x20, 0u).skill, s32{MAGNA_CHOSEN});
	EXPECT_EQ(nothing(skill + 0x20, 9u).skill, s32{MAGNA_CHOSEN});
	EXPECT_EQ(nothing(skill + 4, 0u).name, "");
	EXPECT_EQ(nothing(status + 0xa0, 3u).style, "");
	EXPECT_EQ(nothing(status + 0xe4, 0u).style, "");
	EXPECT_EQ(nothing(DATA + 0x40, 0u).style, "");
	EXPECT_EQ(nothing(status + 0xf0 + 2 * 0xc, 77u).style, "");
}

TEST(MagnaCarta, ShowsOnlyWhilePlaying)
{
	const auto shows = [](GuestMemory mem, std::string_view state) {
		PutName(mem, STATE_NAME, state);
		return mem.Read(GAME)[Valid] == 1;
	};
	for (const std::string_view state : {"Adventure", "NormalMode", "DetectMode", "RestMode", "Detected", "Menu"})
		EXPECT_TRUE(shows(Walking(), std::string("MrtsFieldState") + std::string(state))) << state;
	for (const std::string_view state : {"MrtsFieldStateWaitForFadeIn", "MrtsCreateFieldState", "MrtsReleaseFieldState", "MrtsTitleState", "MrtsBattleStateMenuCommand", "Adventure", ""})
		EXPECT_FALSE(shows(Walking(), state)) << state;
	for (const std::string_view state : {"MenuCommand", "RhythmCommand", "ExclusiveWork", "Targeting"})
		EXPECT_TRUE(shows(Fighting(), std::string("MrtsBattleState") + std::string(state))) << state;
	for (const std::string_view state : {"MrtsBattleStateGameClear", "MrtsBattleStateGameOver", "MrtsBattleStateGameTie", "MrtsBattleStateGameEscape", "MrtsBattleStateEvent",
			 "MrtsCreateBattleState", "MrtsReleaseBattleState", "MrtsFieldStateAdventure"})
		EXPECT_FALSE(shows(Fighting(), state)) << state;

	const GuestMemory good = Walking();
	ExpectRejected(good, GAME, EVENTS + 0x118, 2u, "a film");
	ExpectRejected(good, GAME, DISPLAY + 0x484, 0u, "the display is off");
	ExpectRejected(good, GAME, SCREEN + 0x74, 0u, "all windows are off");
	ExpectRejected(good, GAME, RULES + 0x24b, u8{3}, "the title");
	ExpectRejected(good, GAME, NAME_COUNT, 1u, "a state without a name");
	ExpectRejected(Fighting(), GAME, DISPLAY + 0x76c, 0u, "the display of the fight is off");
}

TEST(MagnaCarta, RefusesWrongValues)
{
	const GuestMemory good = Walking();
	for (const u32 pointer : {DATA_AT, NAMES_AT, DATA + 0x7d4, DATA + 0x330, DATA + 0x220, RULES + 0x21c, RULES + 0xc, FRAME + 4, INFO + 0x34c, INFO + 0x358, CONTROL + 0x414, RULES + 0x57c})
		ExpectRejected(good, GAME, pointer, 0u, "a pointer that is missing");
	for (const u32 object : {DATA, RULES, SCREEN, CONTROL, DISPLAY, CREW, EVENTS})
		ExpectRejected(good, GAME, object + 0x24, TEXTURE, "another class");
	const u32 status = STATUSES + 0x1000;
	ExpectRejected(good, GAME, status + 0x24, TEXTURE, "nothing about somebody");
	ExpectRejected(good, GAME, status + 0xa8, 0, "no level");
	ExpectRejected(good, GAME, status + 0xa8, 256, "a level that is too high");
	ExpectRejected(good, GAME, status + 0xac, -1, "less than no health");
	ExpectRejected(good, GAME, status + 0x34, 0x8000, "too much health");
	ExpectRejected(good, GAME, CREW + 0x34, 300, "somebody unknown");
	GuestMemory mem = good;
	for (u32 i = 0; i < 4; i++)
		mem.Put<s32>(CREW + 0x34 + i * 4, -1);
	ExpectInvalid(mem, GAME, "nobody at all");
	mem = good;
	mem.Put<s32>(status + 0xbc, 5000);
	mem.Put<s32>(DATA + 0x7ec, -5);
	EXPECT_EQ(mem.Read(GAME)[Points] >> 16 & 0xff, 100);
	EXPECT_EQ(mem.Read(GAME)[Money], 0);
	mem.Put<s32>(status + 0xac, 9999);
	EXPECT_EQ(mem.Read(GAME)[Points + 1], 337 << 16 | 337);
}

TEST(MagnaCarta, DoesWithoutTheNameOfThePlace)
{
	const auto name = [](u32 address, u32 value) {
		GuestMemory mem = Walking();
		mem.Put(address, value);
		const Frame f = mem.Read(GAME);
		EXPECT_EQ(f[Valid], 1);
		return TextOf(f);
	};
	EXPECT_EQ(name(DATA + 0xac, 0), "");
	EXPECT_EQ(name(DATA + 0xa0, 0), "");
	EXPECT_EQ(name(CREW + 0x30, 5), "");
	EXPECT_EQ(name(DATA + 0xb0, 1), "");
	EXPECT_EQ(name(DATA + 0xa4, 1), "");
	EXPECT_EQ(name(DATA + 0xb0, 0xffffffff), "Headquarters");
	EXPECT_EQ(name(NAME + 4, 0x0a656c61), "Headale") << "it ends at what no letter is";
	GuestMemory mem = Walking();
	PutText(mem, NAME, "The Great Temple of the Island of Void");
	EXPECT_EQ(TextOf(mem.Read(GAME)), "The Great Temple of the ");
}

// ---- The game's own display ----

TEST(MagnaCarta, ItsGaugesLeaveTheScreen)
{
	ExpectTheReaderDoesNotNotice(GAME, Walking().Bytes());
	ExpectTheReaderDoesNotNotice(GAME, Fighting().Bytes());
	constexpr u32 ALL = MAP | ENERGY | LEAD;
	for (const u32 items : {MAP, ENERGY, LEAD, ALL})
	{
		GuestMemory mem = Walking(), expected = Walking();
		for (const Word& word : WORDS)
		{
			if (word.item & items)
				expected.Put(word.address, word.hidden | (BESIDE & ~word.bits));
		}
		OwnDisplay display;
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), items, false));
		EXPECT_TRUE(mem.Bytes() == expected.Bytes()) << std::hex << items;
		EXPECT_TRUE(display.Update(GAME, mem.Bytes(), 0, false));
		EXPECT_TRUE(mem.Bytes() == Walking().Bytes()) << std::hex << items;
	}
	GuestMemory mem = Fighting();
	OwnDisplay display;
	EXPECT_TRUE(display.Update(GAME, mem.Bytes(), ALL, false));
	EXPECT_TRUE(AfterLoading().Update(GAME, mem.Bytes(), 0, false)) << "a state that was saved without them";
	EXPECT_TRUE(mem.Bytes() == Fighting().Bytes());
}

TEST(MagnaCarta, TouchesNothingThatItDoesNotKnow)
{
	const auto stays = [](u32 address, u32 value) {
		GuestMemory mem = Walking();
		mem.Put(address, value);
		const std::vector<u8> before = mem.Bytes();
		OwnDisplay display;
		EXPECT_FALSE(display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false)) << std::hex << address;
		EXPECT_TRUE(mem.Bytes() == before);
	};
	for (const Word& word : WORDS)
		stays(word.address, word.shown ^ (word.bits & 0x01010101));
	stays(DATA_AT, 0);
	ExpectItemsComeBackWithout(GAME, Walking().Bytes(), DATA_AT, 0);
}

TEST(MagnaCarta, StaysInsideOfTheMemoryWithWildPointers)
{
	std::mt19937 random(7);
	for (GuestMemory mem : {Walking(), Fighting()})
	{
		const std::vector<u8> before = mem.Bytes();
		for (const u32 pointer : {DATA_AT, NAMES_AT, NAME_COUNT, NAMES + 4, NAMES + 8, DATA + 0x7d4, DATA + 0x330, DATA + 0x220, DATA + 0x224, DATA + 0xac, DATA + 0xb0, DATA + 0xa0,
				 DATA + 0xa4, STATUSES + 4, RULES + 0xc, FRAME + 4, STATE + 0x20, RULES + 0x21c, RULES + 0x3b0, RULES + 0x3ec, INFO + 0x34c, INFO + 0x358, CONTROL + 0x414,
				 PLACES + 0x68, DISPLAY + 0x4a8, PICTURE + 0x18, PACKAGE + 0x20, PLUG + 0x1ec, DISPLAY + 0x4ac, DISPLAY + 0x4b0, MARKS + 0x24, DISPLAY + 0x550, RULES + 0x390, TEAM + 0x38,
				 TEAM + 0x3c, TEAM + 0x104, FIGHTERS + 0x120c, FIGHTERS + 0x1860, STATUSES + 0x1098, STATUSES + 0x10a0, STATUSES + 0x10e4, STATUSES + 0x10e8, DATA + 0x40, DATA + 0x44,
				 STYLES + 0x68, DATA + 0x64, DATA + 0x68, FIGHTERS + 0x1000 + 0x5f8, FIGHTERS + 0x1000 + 0x614})
		{
			u32 good;
			std::memcpy(&good, &mem.Bytes()[pointer], 4);
			for (const u32 value : {0xffffffffu, 0x01fffffcu, 0x01fff000u, 0x7ffffffcu, 0x80000000u, static_cast<u32>(random()) & 0x1fffffc})
			{
				mem.Put(pointer, value);
				(void)mem.Read(GAME);
				OwnDisplay display;
				display.Update(GAME, mem.Bytes(), ~Bit(Item::Other), false);
				display.Update(GAME, mem.Bytes(), 0, false);
			}
			mem.Put(pointer, good);
		}
		EXPECT_TRUE(mem.Bytes() == before);
	}
}

// ---- The disc ----

namespace
{
	constexpr u32 ARCHIVE = 756734, FILES = 4099, FILE_NAMES = 180969, MAP_SECTOR = 5000, ENGINE = 747339;

	void PutBytes(std::vector<u8>& file, size_t at, const std::vector<u8>& bytes) { std::copy(bytes.begin(), bytes.end(), file.begin() + at); }

	/// Red, green and blue of a colour say its number, and the first stands for nothing.
	void PutColours(std::vector<u8>& package, size_t at)
	{
		for (int i = 0; i < 256; i++)
		{
			for (int c = 0; c < 3; c++)
				package[at + i * 4 + c] = static_cast<u8>(c == 1 ? 255 - i : i);
			package[at + i * 4 + 3] = 0xff;
		}
	}

	std::vector<u8> Packed(const std::vector<u8>& data)
	{
		constexpr size_t block = 0x6000;
		std::vector<u8> file;
		for (size_t at = 0; at < data.size(); at += block)
		{
			const u32 size = static_cast<u32>(std::min(block, data.size() - at));
			std::vector<u8> packed(compressBound(size));
			uLongf length = packed.size();
			EXPECT_EQ(compress2(packed.data(), &length, &data[at], size, 9), Z_OK);
			for (const u32 word : {size, static_cast<u32>(length)})
			{
				for (int i = 0; i < 4; i++)
					file.push_back(static_cast<u8>(word >> i * 8));
			}
			file.insert(file.end(), packed.begin(), packed.begin() + length);
		}
		return file;
	}

	void AddPackage(Disc& disc, u32 sector, size_t size, u32 crc, const std::vector<u8>& package)
	{
		std::vector<u8> file = Packed(package);
		ASSERT_LE(file.size() + 12, size);
		std::vector<u8>& on_disc = disc.Add(sector, size);
		PutBytes(on_disc, 0, file);
		ForceChecksum(on_disc, crc);
	}

	constexpr u8 INK = 200;

	/// The small map: a frame of 10 dots around nothing.
	std::vector<u8> MapPackage(u32 palette = 630)
	{
		std::vector<u8> package(0x6bc + 128 * 128 + 10);
		package[palette - 2] = 0x40;
		package[palette - 1] = 4;
		PutColours(package, palette);
		for (int i = 0; i < 128 * 128; i++)
			package[0x6bc + i] = i % 128 < 10 || i / 128 < 10 ? INK : 0;
		return package;
	}

	Disc MakeDisc()
	{
		Disc disc;
		// The list of the archive's files, whose numbers are twice their places here.
		std::vector<u8>& table = disc.Add(ARCHIVE, (8 + FILES * 8 + 4095) / 2048 * 2048);
		std::vector<u8>& names = disc.Add(ARCHIVE + FILE_NAMES, (FILES * 48 + 4095) / 2048 * 2048);
		for (u32 i = 1; i < FILES; i++)
		{
			char name[16];
			std::snprintf(name, sizeof(name), "%08u.lin", i * 2);
			std::memcpy(&names[i * 48], name, 12);
		}
		std::vector<u8> map = Packed(MapPackage());
		const u32 place[] = {MAP_SECTOR * 2048, static_cast<u32>(map.size())};
		std::memcpy(&table[8 + 2360 * 8], place, 8);
		map.resize((map.size() + 2047) / 2048 * 2048);
		disc.Add(ARCHIVE + MAP_SECTOR, map.size()) = map;

		std::vector<u8> faces(0x6b9 + 256 * 256), signs(0x1d90a + 128 * 128), wall(0x6be + 256 * 256), plates(0x6ba + 256 * 256);
		std::fill(faces.begin() + 0x6b9, faces.end(), INK);
		std::fill(signs.begin() + 0x17d9, signs.end(), INK);
		std::fill(plates.begin() + 0x6ba, plates.end(), INK);
		for (size_t i = 0; i < 256 * 256; i++)
			wall[0x6be + i] = static_cast<u8>(i);
		PutColours(faces, 0x278);
		PutColours(signs, 0xf91);
		PutColours(signs, 0x78b);
		PutColours(wall, 0x279);
		PutColours(plates, 0x279);
		AddPackage(disc, 772425, 45435, 0xe346833f, faces);
		AddPackage(disc, 769482, 53173, 0xa7b23307, signs);
		AddPackage(disc, 826285, 61736, 0x25243fa3, wall);
		AddPackage(disc, 769444, 19307, 0x6d22ff7b, plates);

		// Every letter is a solid block of its own width.
		std::vector<u8>& letters = disc.Add(ENGINE, (0x6a102 + 256 * 256 + 2047) / 2048 * 2048);
		for (u32 i = 0; i < 128; i++)
		{
			const u32 entry[] = {i % 8 * 30, i / 8 % 9 * 28, 4 + i % 20, 26, 4 + i % 20};
			std::memcpy(&letters[0x393a9 + i * 20], entry, sizeof(entry));
		}
		std::fill_n(letters.begin() + 0x6a102, 256 * 256, 255);
		const std::span<u8> all(letters);
		ForceChecksum(all.subspan(0x393a9 / 2048 * 2048, ((0x393a9 + 128 * 20 + 2047) / 2048 - 0x393a9 / 2048) * 2048), 0x21430c2a);
		ForceChecksum(all.subspan(0x6a102 / 2048 * 2048, ((0x6a102 + 65536 + 2047) / 2048 - 0x6a102 / 2048) * 2048), 0xf7d4ce5a);
		return disc;
	}

	const Picture* Find(const Collector& all, std::string_view name)
	{
		const auto it = std::ranges::find(all.pictures, name, &Picture::name);
		return it == all.pictures.end() ? nullptr : &*it;
	}
	u32 At(const Picture& picture, int x, int y) { return picture.pixels[size_t(y) * picture.width + x]; }
	constexpr u32 SOLID = 0xff000000 | INK << 16 | (255 - INK) << 8 | INK;
} // namespace

TEST(MagnaCarta, MakesItsPicturesFromTheDisc)
{
	Disc disc = MakeDisc();
	Collector all;
	ASSERT_TRUE(PublishDisc(GAME, disc.Reader(), all.Sink(), 4720));
	ASSERT_EQ(all.pictures.size(), 7u);
	const Picture *faces = Find(all, "faces"), *signs = Find(all, "signs"), *lights = Find(all, "lights"), *wall = Find(all, "wall"), *plates = Find(all, "plates");
	const Picture *letters = Find(all, "letters"), *map = Find(all, "map");
	ASSERT_TRUE(faces && signs && lights && wall && plates && letters && map);

	// A face for each number but two.
	ASSERT_EQ(faces->width, 13 * 79 * 3);
	ASSERT_EQ(faces->height, 68 * 3);
	for (int i = 0; i < 13; i++)
	{
		for (const int y : {20, 100, 180})
			EXPECT_EQ(At(*faces, i * 237 + 100, y), i == 2 || i == 3 ? 0 : SOLID) << i << " " << y;
	}
	ASSERT_EQ(signs->width, 768);
	ASSERT_EQ(signs->height, 768);
	EXPECT_EQ(At(*signs, 400, 400), SOLID);
	ASSERT_EQ(plates->width, 137 * 4);
	ASSERT_EQ(plates->height, 72 * 4);
	EXPECT_EQ(At(*plates, 200, 200), SOLID);

	// Light has the strength of its brightest colour, and the wall has no holes.
	ASSERT_EQ(lights->width, 128);
	EXPECT_EQ(At(*lights, 64, 64), u32{INK} << 24 | 0xff0000 | (55 * 255 / INK) << 8 | 0xff);
	ASSERT_EQ(wall->width, 256);
	EXPECT_EQ(At(*wall, 0, 0), 0xff000000);
	EXPECT_EQ(At(*wall, 7, 3), 0xff07f807);

	ASSERT_EQ(letters->width, 24 * 72);
	ASSERT_EQ(letters->height, 4 * 78);
	for (int i = 0; i < static_cast<int>(MAGNA_LETTERS.size()); i++)
	{
		const int width = 4 + (' ' + i) % 20, x = i % 24 * 72, y = i / 24 * 78 + 40;
		EXPECT_EQ(At(*letters, x + 5, y), 0xffffffff) << MAGNA_LETTERS[i];
		EXPECT_EQ(At(*letters, x + width * 3 - 6, y), 0xffffffff) << MAGNA_LETTERS[i];
		EXPECT_EQ(At(*letters, x + 71, y) >> 24, 0u) << MAGNA_LETTERS[i];
	}

	ASSERT_EQ(map->width, 640);
	ASSERT_EQ(map->height, 640);
	EXPECT_EQ(At(*map, 20, 300) >> 24, u32{INK});
	EXPECT_EQ(At(*map, 300, 20) >> 24, u32{INK});
	EXPECT_EQ(At(*map, 300, 300), 0u);
}

TEST(MagnaCarta, FindsTheMapOfAPlace)
{
	Disc disc = MakeDisc();
	Collector all;
	EXPECT_TRUE(PublishDisc(GAME, disc.Reader(), all.Sink(), 0));
	EXPECT_FALSE(Find(all, "map"));
	EXPECT_EQ(all.pictures.size(), 6u);
	for (const s32 number : {4719, 4721, 1, 2 * 4099, 99999, 4722})
	{
		Collector other;
		EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), other.Sink(), number)) << number;
		EXPECT_FALSE(Find(other, "map")) << number;
		EXPECT_TRUE(Find(other, "letters")) << number;
	}
	const auto fails = [](std::vector<u8> package, const char* what) {
		Disc disc = MakeDisc();
		std::vector<u8> file = Packed(package);
		const u32 size = static_cast<u32>(file.size());
		std::memcpy(&disc.At(ARCHIVE)[12 + 2360 * 8], &size, 4);
		file.resize((file.size() + 2047) / 2048 * 2048);
		disc.Add(ARCHIVE + MAP_SECTOR, file.size()) = file;
		Collector all;
		EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), all.Sink(), 4720)) << what;
		EXPECT_FALSE(Find(all, "map")) << what;
	};
	fails(std::vector<u8>(100), "too short");
	std::vector<u8> package = MapPackage();
	package[633] = 1;
	fails(package, "no palette");
	// Its first block has its size at 0, its packed size at 4, and a checksum as its end.
	const auto damaged = [](const std::function<void(std::vector<u8>&, u32)>& damage) {
		Disc disc = MakeDisc();
		std::vector<u8>& file = disc.At(ARCHIVE + MAP_SECTOR);
		u32 packed;
		std::memcpy(&packed, &file[4], 4);
		damage(file, packed);
		return !PublishDisc(GAME, disc.Reader(), Collector().Sink(), 4720);
	};
	EXPECT_FALSE(damaged([](std::vector<u8>&, u32) {}));
	EXPECT_TRUE(damaged([](std::vector<u8>& file, u32) { file[20] ^= 0xff; }));
	EXPECT_TRUE(damaged([](std::vector<u8>& file, u32 packed) { file[7 + packed] ^= 0xff; }));
	EXPECT_TRUE(damaged([](std::vector<u8>& file, u32) { file[0]++; }));
	EXPECT_TRUE(damaged([](std::vector<u8>& file, u32) { file[6] = 0xff; }));
	disc = MakeDisc();
	const u32 huge = 0x10001;
	std::memcpy(&disc.At(ARCHIVE)[12 + 2360 * 8], &huge, 4);
	disc.At(ARCHIVE + MAP_SECTOR).resize(0x10800);
	EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), Collector().Sink(), 4720)) << "no map is so large";
}

TEST(MagnaCarta, TakesNothingFromAnotherDisc)
{
	for (const u32 sector : {772425u, 769482u, 826285u, 769444u, ENGINE + 0x393a9 / 2048, ENGINE + 0x6a102 / 2048})
	{
		Disc disc = MakeDisc();
		const bool letters = sector < 756734;
		disc.At(letters ? ENGINE : sector)[letters ? (sector - ENGINE) * 2048 : 9] ^= 1;
		Collector all;
		EXPECT_FALSE(PublishDisc(GAME, disc.Reader(), all.Sink(), 4720)) << sector;
	}
}

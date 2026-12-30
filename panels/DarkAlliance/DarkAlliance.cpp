// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Baldur's Gate: Dark Alliance and Dark Alliance II, the US discs. The second one has more of everything at other places.

#include "GamePanels/DarkAllianceFrame.h"
#include "panels/DarkAlliance/Layout.h"
#include "GamePanels/Snowblind.h"

#include <algorithm>

namespace GamePanels
{
	using namespace Snowblind;

	namespace
	{
		/// Where a game has what the panel reads. An offset is into the player, and what is 0 is not there.
		struct Program
		{
			Engine engine;
			u32 font; // a pointer to it
			u32 world, area; // a pointer, and the area's short name
			std::array<u32, 4> busy; // words that are 0 while the game shows its gauges: a shop, a page of a menu, a scene, loading
			u32 no_gauges; // and a byte
			std::string_view bare_area; // where the game shows none at all
			u32 players, player;
			u32 weight, things, thing_size, figure; // offsets, and the size of what stands for a thing
			u32 more_health, more_magic; // offsets of bytes: what his things add
			u32 needed; // the experience for each level, from the first on
			u32 potions; // pointers to the names of those for magic and then of those for health
			u32 quests;
			u32 spells, spell_size, spell_count, chosen; // offsets of his spells and of the number of the one that he casts
			u32 icons, icon_count; // pointers to the pictures of the spells
			u32 map_middle, map_seen, turn, signs, sign_count, signs_most;
			s32 map_side; // of what says how much of the map he has seen
			float map_scale; // pixels of the map to one unit of the world
			std::string (*name)(const Memory& m, const Engine& engine, u32 thing);
			std::array<u32, 10> faces; // which of the frames each of the characters has
			u32 frames;
			std::array<Switch, 3> switches;
		};

		// ---- What both have ----

		constexpr u32 NAME_SIZE = 32, AREA_NAME = 16;
		constexpr u32 CHARACTER = 0x50, LEVEL_BEFORE = 0x54, LEVEL = 0x55; // the first level stays behind until he has chosen what to learn
		constexpr u32 EXPERIENCE = 0x58, HEALTH = 0xa4, MAGIC = 0xbc, GOLD = 0xdc;
		constexpr s32 LEVELS_MOST = 99, NO_LEVEL = 99999999; // what stands behind the last one

		/// He carries three lists of things, each with its count behind it, and the last one has the potions.
		constexpr u32 THINGS_MOST = 64, THING_COUNT = 4, THING_STATE = 8, POTION_LIST = 2, POTION_KINDS = 3;
		constexpr u32 ListSize(const Program& p) { return THINGS_MOST * p.thing_size + 8; }

		/// Behind the pointer to his figure are pointers to what he wears.
		constexpr u32 WORN = 8, RIGHT_HAND = 0, BOW = 1, LEFT_HAND = 2, QUIVER = 7;
		constexpr u32 FIGURE_FLAGS = 0xc, FIGURE_PLACE = 0x10, FIGURE_TURN = 0x34, FIGURE_GONE = 4;

		constexpr u32 QUEST_SIZE = 0x40, QUEST_TEXT = 0x20, QUEST_COUNT = 0x1000, QUESTS_MOST = 64;
		constexpr u32 SPELL_ICON = 0x20;

		/// The map is one picture. What he has seen of it is there for one point in every so many pixels, from the upper left corner.
		constexpr u32 MAP_PICTURE = 0x6c;
		constexpr s32 SEEN_STEP = 32, SEEN_MOST = 191; // where he stands, and the game shows no more than that
		constexpr s32 CELL_PIXELS = 8;

		constexpr u32 SIGN_SIZE = 0x20, SIGN_PICTURE = 0xc, SIGN_NEEDS = 0x18;
		constexpr const char* SIGN_PICTURES[] = {"crystal.tex", "up.tex", "down.tex", "north.tex", "south.tex", "west.tex", "east.tex"}; // as in DarkAllianceMark

		// ---- The names of things ----

		std::string OwnName(const Memory& m, const Engine& engine, u32 thing)
		{
			const u32 kind = m.Object(thing);
			return kind ? Text(m, engine, std::string(NameAt(m, m.Read(kind), 32)) + "_name") : std::string();
		}

		/// Puts a word that the game has under this name before or behind a name, with a blank between them.
		void Before(std::string& name, const std::string& word) { name = word.empty() ? name : word + ' ' + name; }
		void Behind(std::string& name, const std::string& word) { name = word.empty() ? name : name + ' ' + word; }

		constexpr u64 UNKNOWN = u64(1) << 24, BETTER = 0xf; // of a thing's state: nobody has looked at it closely, and what it adds

		/// In the first game each bit of its state is a word of its name.
		std::string FirstName(const Memory& m, const Engine& engine, u32 thing)
		{
			struct Word
			{
				u32 bit;
				const char* name;
				const char* other = nullptr; // without the bit GOOD
			};
			constexpr u32 GOOD = 43, SHARP = 40;
			// From the name to the front.
			constexpr Word FRONT[] = {{42, "it_mithral", "it_darkwood"}, {41, "it_adamantine", "it_oak"}, {21, "it_masterwork"},
				{44, "it_rusty", "it_worn"}, {39, "it_fine"}, {SHARP, "it_serrated", "it_spiked"}, {8, "it_wounding"}, {13, "it_shockburst"},
				{7, "it_shock"}, {12, "it_frostburst"}, {6, "it_frost"}, {11, "it_flameburst"}, {4, "it_flaming"}, {38, "it_jeweled"},
				{15, "it_elven"}, {10, "it_keen"}};
			constexpr Word BACK[] = {{9, "it_speed"}, {23, "it_superhaste"}, {14, "it_disruption"}, {5, "it_defense"}, {31, "it_protection"},
				{32, "it_dexterity"}, {33, "it_constitution"}, {34, "it_strength"}, {35, "it_intellect"}, {36, "it_health"}, {37, "it_mana"}};
			constexpr u32 KIND_FLAGS = 0x1c, BLUNT = 1;
			std::string name = OwnName(m, engine, thing);
			const u64 state = m.Read<u64>(thing + THING_STATE);
			if (name.empty() || state & UNKNOWN)
				return name;
			const bool blunt = m.Read(m.Object(thing) + KIND_FLAGS) & BLUNT;
			for (const Word& word : FRONT)
			{
				const bool other = word.other && (word.bit == SHARP ? blunt : !(state >> GOOD & 1));
				if (state >> word.bit & 1)
					Before(name, Text(m, engine, other ? word.other : word.name));
			}
			for (const Word& word : BACK)
			{
				if (state >> word.bit & 1)
					Behind(name, Text(m, engine, word.name));
			}
			return state & BETTER ? name + " +" + std::to_string(state & BETTER) : name;
		}

		/// In the second one it goes by how well it is made and by the two stones in it.
		std::string SecondName(const Memory& m, const Engine& engine, u32 thing)
		{
			constexpr u32 MADE = 0x10, STONE = 0x11, OTHER_STONE = 0x12, STONES = 0x13, PLAIN = 1, STONE_KINDS = 14;
			constexpr u32 QUALITIES = 0x316fa8, QUALITY_COUNT = 8; // pointers to names
			/// Pointers to names for each pair of stones, in front of the thing and behind it, for a weapon and for armour.
			constexpr u32 FRONT[] = {0x317028, 0x317648}, BACK[] = {0x317338, 0x317958};
			constexpr u32 KIND_PLACE = 0x18, KIND_GROUP = 0x19, GLOVES = 8, WEAPONS = 0;
			std::string name = OwnName(m, engine, thing);
			const u64 state = m.Read<u64>(thing + THING_STATE);
			if (name.empty() || state & UNKNOWN)
				return name;
			const u32 kind = m.Object(thing), made = m.Read<u8>(thing + MADE);
			const u32 stone = m.Read<u8>(thing + STONE), other = m.Read<u8>(thing + OTHER_STONE);
			const auto word = [&](u32 pointer) { return Text(m, engine, NameAt(m, m.Read(pointer), 32)); };
			if (m.Read<u8>(thing + STONES) && (stone || other) && stone < STONE_KINDS && other < STONE_KINDS)
			{
				const u32 armour = m.Read<u8>(kind + KIND_GROUP) != WEAPONS && m.Read<u8>(kind + KIND_PLACE) != GLOVES;
				const u32 pair = (stone * STONE_KINDS + other) * 4;
				Before(name, word(FRONT[armour] + pair));
				Behind(name, word(BACK[armour] + pair));
			}
			if (made != PLAIN && made < QUALITY_COUNT)
				Before(name, word(QUALITIES + made * 4));
			return state & BETTER ? '+' + std::to_string(state & BETTER) + ' ' + name : name;
		}

		// ---- The two games ----

		constexpr u32 GAUGES = Bit(Item::Health) | Bit(Item::Magic) | Bit(Item::Rank);

		/// The instruction that goes to another one always, and the one that clears $s3.
		constexpr u32 GoTo(u32 from, u32 to) { return 0x10000000 | ((to - from - 4) >> 2 & 0xffff); }
		constexpr u32 CLEAR_S3 = 0x0000982d;

		/// The function that draws a player's gauges begins with a jump to those of the second player. With another target it goes on
		/// behind the gauges, with the sign for a new level and what a button does then. It counts the players in $s3 from there on.
		constexpr Switch SkipGauges(u32 at, u32 behind, u32 shown) { return {GAUGES, at, ~0u, GoTo(at, behind), shown}; }

		/// The map's function draws nothing when there is no room for the map. By then it has uncovered what he sees.
		constexpr Switch SkipMap(u32 at, u32 end, u32 shown) { return {Bit(Item::Map), at, ~0u, GoTo(at, end), shown}; }

		constexpr Program FIRST{
			.engine = {.files = 0x444e00, .file_count = 0x322fbc, .listing = Listing::Names, .texts = 0x44bea0, .text_count = 0x1000},
			.font = 0x32464c,
			.world = 0x322ec4,
			.area = 0x2b0f18,
			.busy = {0x322ed0, 0x322ee4, 0x322fb0, 0x322ed8},
			.no_gauges = 0x323928,
			.bare_area = "snowpeak",
			.players = 0x32342c,
			.player = 0x297960,
			.weight = 0x124,
			.things = 0x138,
			.thing_size = 16,
			.figure = 0x3368,
			.more_health = 0,
			.more_magic = 0,
			.needed = 0x232c98,
			.potions = 0x29f440,
			.quests = 0x297960 + 0x2358,
			.spells = 0x33b8,
			.spell_size = 0x50,
			.spell_count = 15,
			.chosen = 0x3883,
			.icons = 0x2a4d38,
			.icon_count = 24,
			.map_middle = 0x324a60,
			.map_seen = 0x2aae10,
			.turn = 0x322f1e,
			.signs = 0x5dcb50,
			.sign_count = 0x324a80,
			.signs_most = 64,
			.map_side = 33,
			.map_scale = 0.12f,
			.name = FirstName,
			.faces = {},
			.frames = 1,
			.switches = {SkipGauges(0x17c9fc, 0x17cff4, 0x14400024), Switch{GAUGES, 0x17ca00, ~0u, CLEAR_S3, 0x02a0202d},
				SkipMap(0x184f2c, 0x18635c, 0x1440050b)},
		};

		constexpr Program SECOND{
			.engine = {.files = 0x42b520, .file_count = 0x3603cc, .listing = Listing::Names, .texts = 0x65f0d0, .text_count = 0x1000},
			.font = 0x35f58c,
			.world = 0x3601b0,
			.area = 0x38b510,
			.busy = {0x3601c0, 0x3601d8, 0x362058, 0x3601c8},
			.no_gauges = 0x360230,
			.bare_area = {},
			.players = 0x3612ac,
			.player = 0x55ff88,
			.weight = 0x164,
			.things = 0x188,
			.thing_size = 24,
			.figure = 0x57b8,
			.more_health = 0x630b,
			.more_magic = 0x6301,
			.needed = 0x313920,
			.potions = 0x316440,
			.quests = 0x56c7c8,
			.spells = 0x6058,
			.spell_size = 0x58,
			.spell_count = 4,
			.chosen = 0,
			.icons = 0x40cf98,
			.icon_count = 86,
			.map_middle = 0x361f20,
			.map_seen = 0x40c5f0,
			.turn = 0x361fa0,
			.signs = 0x40c180,
			.sign_count = 0x361f8c,
			.signs_most = 35, // what he has seen begins behind them
			.map_side = 23,
			.map_scale = 0.08325f,
			.name = SecondName,
			.faces = {0, 1, 0, 6, 0, 1, 2, 4, 3, 5},
			.frames = 7,
			.switches = {SkipGauges(0x21fc80, 0x220328, 0x14400029), Switch{GAUGES, 0x21fc84, ~0u, CLEAR_S3, 0x27a50020},
				SkipMap(0x21cb88, 0x21e5a4, 0x14400686)},
		};

		// ---- The player ----

		/// What he wears at one of the places, or 0.
		u32 Worn(const Memory& m, const Program& p, u32 place)
		{
			const u32 lists = p.player + p.things, thing = m.Read(p.player + p.figure + WORN + place * 4), at = thing - lists;
			const u32 in_list = at % ListSize(p);
			return at < 3 * ListSize(p) && in_list < THINGS_MOST * p.thing_size && !(in_list % p.thing_size) ? thing : 0;
		}

		u32 InRightHand(const Memory& m, const Program& p)
		{
			const u32 weapon = Worn(m, p, RIGHT_HAND);
			return weapon ? weapon : Worn(m, p, BOW);
		}

		u32 QuestCount(const Memory& m, const Program& p) { return std::min(m.Read(p.quests + QUEST_COUNT), QUESTS_MOST); }

		u32 AreaNumber(const Memory& m, const Program& p)
		{
			return Sum(m.bytes.subspan(p.area, NameAt(m, p.area, AREA_NAME).size()));
		}

		// ---- The map ----

		struct Map
		{
			u32 picture;
			s32 width, height; // in pixels
			float east, north; // the middle of the world
		};

		bool FindMap(const Memory& m, const Program& p, Map& map)
		{
			const u32 world = m.Object(p.world), picture = world ? m.Object(world + MAP_PICTURE) : 0;
			const s32 most = p.map_side * SEEN_STEP;
			constexpr float far = 100000;
			map = {picture, m.Read<u16>(picture), m.Read<u16>(picture + 2), m.Read<float>(p.map_middle), m.Read<float>(p.map_middle + 4)};
			return picture && map.width > 0 && map.width <= most && map.height > 0 && map.height <= most && Between(map.east, -far, far) &&
			       Between(map.north, -far, far);
		}

		void ReadMap(const Memory& m, const Program& p, u32 figure, Frame& f)
		{
			DarkAllianceFrame panel{f};
			Map map;
			constexpr float far = 100000;
			const float x = m.Read<float>(figure + FIGURE_PLACE), y = m.Read<float>(figure + FIGURE_PLACE + 4);
			if (!FindMap(m, p, map) || !Between(x, -far, far) || !Between(y, -far, far))
				return;
			// In pixels from the lower left corner.
			const auto across = [&](float at) { return (at - map.east) * p.map_scale + map.width / 2; };
			const auto up = [&](float at) { return (at - map.north) * p.map_scale + (map.height - map.height / 2); };
			const auto cells = [](float at, s32 most) { return static_cast<s32>(std::clamp(at, 0.0f, float(most)) * SNOW_CELL / CELL_PIXELS); };
			panel.east() = cells(across(x), map.width);
			panel.north() = cells(up(y), map.height);
			// He turns counter-clockwise from the east, and the map clockwise from the north.
			panel.facing() = (90 - m.Read<u16>(figure + FIGURE_TURN) * 360 / 0x10000 + 360) % 360;
			panel.view() = m.Read<u16>(p.turn) * 360 / 0x10000;

			// In sixteenths, so that the page does not ask for the map again at every step.
			const u32 points = static_cast<u32>(p.map_side * p.map_side);
			u32 sum = 1;
			for (u32 i = 0; i < points; i++)
				sum += m.bytes[p.map_seen + i] >> 4;
			panel.uncovered() = static_cast<s32>(sum);

			u32 pictures[std::size(SIGN_PICTURES)] = {};
			const u32 signs = std::min(m.Read(p.sign_count), p.signs_most);
			for (u32 i = 0; i < signs && panel.nearby() < DarkAllianceFrame::MARKS; i++)
			{
				const u32 sign = p.signs + i * SIGN_SIZE, picture = m.Read(sign + SIGN_PICTURE);
				const float east = across(m.Read<float>(sign)), north = up(m.Read<float>(sign + 4));
				// Some are only there once something has happened in the story, which the game's scripts know.
				if (!picture || m.Read<u64>(sign + SIGN_NEEDS) || !Between(east, 0, map.width - 1) || !Between(north, 0, map.height - 1))
					continue;
				// The game shows a sign as strongly as the map is there.
				const s32 seen = m.bytes[p.map_seen + (map.height - static_cast<s32>(north)) / SEEN_STEP * p.map_side + static_cast<s32>(east) / SEEN_STEP];
				const u32 clear = static_cast<u32>(std::min(seen, 128) * 15 / 128);
				if (!clear)
					continue;
				for (u32 kind = 0; kind < std::size(SIGN_PICTURES); kind++)
				{
					if (!pictures[kind])
						pictures[kind] = Find(m, p.engine, "mapicons.lmp", SIGN_PICTURES[kind]);
					if (pictures[kind] != picture)
						continue;
					const u32 index = panel.nearby()++;
					panel.setKind(index, kind);
					panel.setClear(index, clear);
					panel.setMarkEast(index, static_cast<u32>(east * 16 / CELL_PIXELS));
					panel.setMarkNorth(index, static_cast<u32>(north * 16 / CELL_PIXELS));
					break;
				}
			}
		}

		bool ReadGame(const Memory& m, const Program& p, Frame& f)
		{
			DarkAllianceFrame panel{f};
			if (std::ranges::any_of(p.busy, [&m](u32 address) { return m.Read(address) != 0; }) || m.Read<u8>(p.no_gauges))
				return false;
			if (!p.bare_area.empty() && NameAt(m, p.area, AREA_NAME) == p.bare_area)
				return false;
			// Two players share one screen, and there is no room for both of them here.
			const u32 figure = m.Object(p.player + p.figure);
			if (m.Read(p.players) != 1 || !m.Object(p.world) || !figure || m.Read(figure + FIGURE_FLAGS) & FIGURE_GONE)
				return false;

			const auto value = [&](u32 offset) { return m.Read<float>(p.player + offset); };
			const auto more = [&](u32 offset) { return offset ? m.Read<u8>(p.player + offset) : 0; };
			const float healthy = value(HEALTH + 4) + more(p.more_health), health = std::min(value(HEALTH), healthy);
			const float magical = value(MAGIC + 4) + more(p.more_magic), magic = std::min(value(MAGIC), magical);
			const float weight = value(p.weight), strength = value(p.weight + 4);
			const s32 before = m.Read<s8>(p.player + LEVEL_BEFORE), level = m.Read<s8>(p.player + LEVEL);
			constexpr float most = 99999;
			if (!Between(health, 0, most) || !Between(healthy, 1, most) || !Between(magic, 0, most) || !Between(magical, 0, most) ||
				!Between(weight, 0, most) || !Between(strength, 0, most) || before < 1 || level < before || level > LEVELS_MOST)
				return false;
			panel.health() = static_cast<s32>(health);
			panel.capacity() = static_cast<s32>(healthy);
			panel.magic() = static_cast<s32>(magic);
			panel.magicCap() = static_cast<s32>(magical);
			panel.burden() = static_cast<s32>(std::lround(weight * 10));
			panel.burdenCap() = static_cast<s32>(strength);
			panel.level() = level;
			panel.learning() = level > before;
			const s32 from = m.Read<s32>(p.needed + (before - 1) * 4), to = m.Read<s32>(p.needed + before * 4);
			if (to > from && to != NO_LEVEL)
			{
				panel.experienceCap() = to - from;
				panel.experience() = std::clamp(m.Read<s32>(p.player + EXPERIENCE) - from, 0, to - from);
			}
			panel.money() = std::max(m.Read<s32>(p.player + GOLD), 0);
			panel.face() = static_cast<s32>(p.faces[std::min<u32>(m.Read(p.player + CHARACTER), std::size(p.faces) - 1)]);

			const u32 potions = p.player + p.things + POTION_LIST * ListSize(p);
			for (u32 i = 0; i < std::min(m.Read(potions + THINGS_MOST * p.thing_size), THINGS_MOST); i++)
			{
				const u32 thing = potions + i * p.thing_size, kind = m.Object(thing), name = kind ? m.Read(kind) : 0;
				for (u32 potion = 0; potion < 2 * POTION_KINDS && name; potion++)
				{
					if (NameAt(m, m.Read(p.potions + potion * 4), 64) != NameAt(m, name, 64))
						continue;
					(potion < POTION_KINDS ? panel.manaPotions() : panel.healthPotions()) += m.Read<u16>(thing + THING_COUNT);
					break;
				}
			}
			const u32 quiver = Worn(m, p, QUIVER);
			panel.reserve() = quiver ? m.Read<u16>(quiver + THING_COUNT) : -1;

			for (u32 i = 0; i < p.spell_count; i++)
			{
				const u32 spell = p.player + p.spells + i * p.spell_size, icon = m.Read<u16>(spell + SPELL_ICON);
				if (icon < p.icon_count && m.Read<u8>(spell))
					panel.setSpell(i, icon + 1);
			}
			panel.selected() = p.chosen ? m.Read<s8>(p.player + p.chosen) : -1;
			if (panel.selected() >= static_cast<s32>(p.spell_count) || panel.selected() < -1)
				panel.selected() = -1;

			// A number for the area, and one for everything that the page has in words.
			const auto sum = [&m](u32 address, u32 size, u32 seed) { return Sum(m.bytes.subspan(address, size), seed); };
			panel.area() = static_cast<s32>(AreaNumber(m, p));
			panel.quests() = static_cast<s32>(QuestCount(m, p));
			u32 words = sum(p.player, NAME_SIZE, static_cast<u32>(panel.area()));
			for (const u32 thing : {InRightHand(m, p), Worn(m, p, LEFT_HAND)})
				words = sum(thing ? thing : p.player, thing ? p.thing_size : 1, words);
			if (panel.selected() >= 0)
				words = sum(p.player + p.spells + panel.selected() * p.spell_size, SPELL_ICON, words);
			panel.wordCount() = static_cast<s32>(sum(p.quests, panel.quests() * QUEST_SIZE, words));
			ReadMap(m, p, figure, f);
			return true;
		}

		// ---- Pictures ----

		constexpr FilePicture PICTURES[] = {
			// The first game has only the last one of these, for all of its characters.
			{"frame6", "hud.lmp", "hud_statusbar06.tex"},
			{"frame5", "hud.lmp", "hud_statusbar05.tex"},
			{"frame4", "hud.lmp", "hud_statusbar04.tex"},
			{"frame3", "hud.lmp", "hud_statusbar03.tex"},
			{"frame2", "hud.lmp", "hud_statusbar02.tex"},
			{"frame1", "hud.lmp", "hud_statusbar01.tex"},
			{"frame0", "hud.lmp", "hud_statusbar00.tex"},
			{"red", "hud.lmp", "bar_red00.tex"},
			{"green", "hud.lmp", "bar_green00.tex"},
			{"blue", "hud.lmp", "bar_blue00.tex"},
			{"plate", "hud.lmp", "menulong.tex"},
			{"slot", "hud.lmp", "hudbox.tex"},
			{"health", "icons.lmp", "counthealth.tex"},
			{"mana", "icons.lmp", "countmana.tex"},
			{"arrows", "icons.lmp", "countarrows.tex"},
			{"levelup", "icons.lmp", "levelup.tex"},
			{"gold", "inventry.lmp", "gold03.tex"},
			{"sword", "inventry.lmp", "tabweaponglow.tex"},
			{"shield", "inventry.lmp", "tabarmorglow.tex"},
			{"ground", "inventry.lmp", "tilecenter.tex"},
			{"corner", "inventry.lmp", "tiletopleft.tex"},
			{"edge", "inventry.lmp", "tiletop.tex"},
			{"side", "inventry.lmp", "tileleft.tex"},
			{"crystal", "mapicons.lmp", "crystal.tex", false},
			{"stairs", "mapicons.lmp", "up.tex", false},
			{"down", "mapicons.lmp", "down.tex", false},
			{"north", "mapicons.lmp", "north.tex", false},
			{"south", "mapicons.lmp", "south.tex", false},
			{"west", "mapicons.lmp", "west.tex", false},
			{"east", "mapicons.lmp", "east.tex", false},
		};
		constexpr std::span<const FilePicture> PicturesOf(const Program& p)
		{
			return std::span(PICTURES).subspan(SECOND.frames - p.frames);
		}

		bool GatherSpells(const Memory& m, const Program& p, Buffer& data)
		{
			data.clear();
			if (!m.Object(p.icons))
				return false; // not loaded yet
			for (u32 i = 0; i < p.icon_count; i++)
				CopyPicture(m, m.Object(p.icons + i * 4), data);
			return true;
		}

		/// All of them in one picture, SNOW_SKILL_COLUMNS in a row. Some numbers have none.
		bool DrawSpells(Bytes data, const Publish& publish)
		{
			constexpr int SIZE = 44, MOST = 96;
			std::vector<Image> icons;
			while (!data.empty() && icons.size() < MOST)
				icons.push_back(Woven(TakePicture(data)));
			Image all(SIZE * SNOW_SKILL_COLUMNS, SIZE * static_cast<int>((icons.size() + SNOW_SKILL_COLUMNS - 1) / SNOW_SKILL_COLUMNS));
			for (int i = 0; i < static_cast<int>(icons.size()); i++)
				all.Paste(icons[i], 0, 0, SIZE, SIZE, i % SNOW_SKILL_COLUMNS * SIZE, i / SNOW_SKILL_COLUMNS * SIZE);
			return publish("skills", all.width, all.height, -1, all.pixels);
		}

		struct MapHead
		{
			u32 area;
			s32 side; // of what he has seen, which follows, and then the picture
		};

		bool GatherMap(const Memory& m, const Program& p, Buffer& data)
		{
			Map map;
			if (!FindMap(m, p, map))
				return false;
			const MapHead head{AreaNumber(m, p), p.map_side};
			const u8* first = reinterpret_cast<const u8*>(&head);
			data.assign(first, first + sizeof(head));
			const Bytes seen = m.bytes.subspan(p.map_seen, size_t(p.map_side) * p.map_side);
			data.insert(data.end(), seen.begin(), seen.end());
			CopyPicture(m, map.picture, data);
			return true;
		}

		/// Makes a picture of the part of the map that he has seen, with that part in steps of so many cells.
		bool DrawMap(Bytes data, const Publish& publish)
		{
			constexpr s32 STEP = 4, LEAST = 24, LARGE = 110, POINT = SEEN_STEP / CELL_PIXELS;
			constexpr u32 STRENGTH = 3; // the game shows it as thin as a haze over its picture
			MapHead head;
			std::memcpy(&head, data.data(), sizeof(head));
			const Bytes seen = data.subspan(sizeof(head), size_t(head.side) * head.side);
			data = data.subspan(sizeof(head) + seen.size());
			const Image whole = TakePicture(data);
			if (!whole.width)
				return false;
			// Cells are counted from the lower left corner of the picture, and points from the upper left one.
			const s32 width = (whole.width + CELL_PIXELS - 1) / CELL_PIXELS, height = (whole.height + CELL_PIXELS - 1) / CELL_PIXELS;
			s32 west = width, east = 0, top = height, low = 0; // from the top
			for (s32 y = 0; y < head.side; y++)
			{
				for (s32 x = 0; x < head.side; x++)
				{
					if (!seen[size_t(y) * head.side + x])
						continue;
					west = std::min(west, x * POINT - POINT);
					east = std::max(east, x * POINT + POINT);
					top = std::min(top, y * POINT - POINT);
					low = std::max(low, y * POINT + POINT);
				}
			}
			if (east <= west)
				west = 0, east = width, top = 0, low = height;
			west = std::max(west, 0);
			east = std::min(east, width);
			top = std::max(top, 0);
			low = std::min(low, height);
			const auto widen = [](s32& first, s32& last) {
				const s32 more = std::max(0, LEAST - (last - first));
				first = (first - more / 2 + STEP * 64) / STEP * STEP - STEP * 64;
				last = (last + more / 2 + STEP - 1 + STEP * 64) / STEP * STEP - STEP * 64;
			};
			widen(west, east);
			widen(top, low);
			// The lower edge of the picture is not on that of a cell, so the rows go by the upper one.
			const s32 columns = east - west, rows = low - top;
			const int skip = std::max(columns, rows) > LARGE ? 2 : 1;
			Image picture(columns * CELL_PIXELS / skip, rows * CELL_PIXELS / skip);
			const auto light = [&](s32 x, s32 y) {
				return x < 0 || y < 0 || x >= head.side || y >= head.side ? 0 : std::min<s32>(seen[size_t(y) * head.side + x], SEEN_MOST);
			};
			for (int v = 0; v < picture.height; v++)
			{
				for (int u = 0; u < picture.width; u++)
				{
					const s32 x = west * CELL_PIXELS + u * skip, y = top * CELL_PIXELS + v * skip;
					if (x < 0 || y < 0 || x >= whole.width || y >= whole.height)
						continue;
					const s32 px = x / SEEN_STEP, py = y / SEEN_STEP, wx = x % SEEN_STEP, wy = y % SEEN_STEP;
					const s32 upper = light(px, py) * (SEEN_STEP - wx) + light(px + 1, py) * wx;
					const s32 lower = light(px, py + 1) * (SEEN_STEP - wx) + light(px + 1, py + 1) * wx;
					// The picture's first row is the southern one, and that of what he has seen the northern one.
					const u32 pixel = whole.pixels[size_t(whole.height - 1 - y) * whole.width + x];
					const u32 alpha = std::min(255u, (pixel >> 24) * STRENGTH) * static_cast<u32>(upper * (SEEN_STEP - wy) + lower * wy) /
					                  (SEEN_STEP * SEEN_STEP * SEEN_MOST);
					picture.pixels[size_t(v) * picture.width + u] = alpha << 24 | (pixel & 0xffffff);
				}
			}
			// The lower edge of the whole map is not always on that of a cell.
			const std::vector<MapPlace> place = {{head.area, west * SNOW_CELL, (whole.height - low * CELL_PIXELS) * SNOW_CELL / CELL_PIXELS, columns * SNOW_CELL, rows * SNOW_CELL}};
			return publish("map", picture.width, picture.height, -1, picture.pixels) && PublishNumbers(publish, "map at", place);
		}

		/// The rows of the picture "words": his name, the area, what he has in his hands, two for each quest, the last one first, and
		/// the spell that he casts.
		bool GatherWords(const Memory& m, const Program& p, Buffer& data)
		{
			if (!m.Object(p.world))
				return false;
			std::vector<Line> lines(ALLIANCE_SPELL_LINE + 1);
			const auto write = [&](u32 line, std::string_view text) { text.copy(lines[line].text, sizeof(lines[line].text) - 1); };
			write(0, NameAt(m, p.player, NAME_SIZE));
			write(1, AreaText(m, p.engine, NameAt(m, p.area, AREA_NAME)));
			for (const auto& [line, thing] : {std::pair(2u, InRightHand(m, p)), std::pair(3u, Worn(m, p, LEFT_HAND))})
			{
				if (thing)
					write(line, p.name(m, p.engine, thing));
			}
			const u32 quests = QuestCount(m, p);
			for (u32 i = 0; i < quests && SNOW_QUEST_LINE + i * 2 + 1 < SNOW_LINES; i++)
			{
				const u32 quest = p.quests + (quests - 1 - i) * QUEST_SIZE;
				write(SNOW_QUEST_LINE + i * 2, Text(m, p.engine, NameAt(m, quest, QUEST_TEXT)));
				write(SNOW_QUEST_LINE + i * 2 + 1, Text(m, p.engine, NameAt(m, quest + QUEST_TEXT, QUEST_TEXT)));
			}
			const u32 chosen = p.chosen ? m.Read<u8>(p.player + p.chosen) : p.spell_count;
			if (chosen < p.spell_count)
				write(ALLIANCE_SPELL_LINE, Text(m, p.engine, std::string(NameAt(m, p.player + p.spells + chosen * p.spell_size, SPELL_ICON)) + "_name"));
			const u8* first = reinterpret_cast<const u8*>(lines.data());
			data.assign(first, first + lines.size() * sizeof(Line));
			return true;
		}

		/// What the panel's table needs is a function for each game.
		template <const Program& P>
		struct Alliance
		{
			static bool Read(const Memory& m, Frame& f) { return ReadGame(m, P, f); }
			static std::vector<Switch> Switches(const Memory& m) { return FixedSwitches(m, P.switches); }

			static constexpr Drawing MAP{[](Bytes memory, Buffer& data) { return GatherMap(Memory{memory}, P, data); }, DrawMap};
			static constexpr Drawing WORDS{[](Bytes memory, Buffer& data) { return GatherWords(Memory{memory}, P, data); }, DrawLines};
			static constexpr Drawing DISPLAY{
				[](Bytes memory, Buffer& data) { return GatherPictures(Memory{memory}, P.engine, PicturesOf(P), data); },
				[](Bytes data, const Publish& publish) { return DrawPictures(data, PicturesOf(P), publish); },
			};
			static constexpr Drawing LETTERS{
				[](Bytes memory, Buffer& data) {
					const Memory m{memory};
					return GatherLetters(m, m.Object(P.font), data);
				},
				DrawLetters,
			};
			static constexpr Drawing SPELLS{[](Bytes memory, Buffer& data) { return GatherSpells(Memory{memory}, P, data); }, DrawSpells};

			// The page asks for the first two again.
			static constexpr Texture TEXTURES[] = {
				Made("map", MAP), Made("words", WORDS), Made("display", DISPLAY), Made("letters", LETTERS), Made("skills", SPELLS)};
		};
	} // namespace

	constinit const Panel DarkAlliancePanel{
		.read = Alliance<FIRST>::Read, .memory = Alliance<FIRST>::TEXTURES, .switches = Alliance<FIRST>::Switches};
	constinit const Panel DarkAlliance2Panel{
		.read = Alliance<SECOND>::Read, .memory = Alliance<SECOND>::TEXTURES, .switches = Alliance<SECOND>::Switches};
} // namespace GamePanels

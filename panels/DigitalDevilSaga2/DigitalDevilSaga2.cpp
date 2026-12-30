// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Shin Megami Tensei: Digital Devil Saga 2, the US disc. The party, the money and what has been seen of the maps are in the data
// that the game writes on a memory card, all behind one pointer. The maps themselves are in files, one for each area.

#include "GamePanels/DigitalDevilSaga2Frame.h"
#include "panels/DigitalDevilSaga2/Layout.h"
#include "GamePanels/Atlus.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace GamePanels
{
	namespace
	{
		using namespace Atlus;

		/// Everything that a saved game holds.
		constexpr u32 SAVED = 0x435dd0;
		constexpr u32 MACCA = 0x3c;
		constexpr s32 MOST_MACCA = 9999999;

		/// The game's display of the solar noise is there where the player can walk about, and goes away in talks, films and menus.
		constexpr u32 NOISE_STATE = 0xa40, NOISE_SHOWN = 2, NOISE = 0xa41, NOISE_STEPS = 16;

		/// Which part of a place's life it is: before FIELD_RUNS it is loaded and the screen is black, and after it the player leaves.
		/// And why everything stands still: one bit is for the game's menu and for its large map, others for the way to somewhere else.
		constexpr u32 FIELD_STATE = 0x435f8c, FIELD_RUNS = 4, FIELD_STILL = 0x435f88, FOR_MENU = 1;

		bool InPlace(const Memory& m, u32 saved)
		{
			return m.Read(FIELD_STATE) == FIELD_RUNS && (m.Read<u8>(saved + NOISE_STATE) & NOISE_SHOWN || m.Read(FIELD_STILL) == FOR_MENU);
		}

		// ---- The party ----

		constexpr u32 UNITS = 0xa60, UNIT_SIZE = 0x1c4;
		constexpr u32 IN_PARTY = 1, FIGHTS = 2;
		constexpr u32 UNIT_WHO = 4, UNIT_HEALTH = 6, UNIT_HEALTH_MOST = 8, UNIT_MAGIC = 0xa, UNIT_MAGIC_MOST = 0xc, UNIT_STATES = 0xe;
		constexpr u32 UNIT_KARMA = 0x10, UNIT_LEVEL = 0x14, UNIT_MANTRA = 0x55;
		/// Who fights is in a list, each with a copy of what the saved data has about him, and with his place there.
		constexpr u32 FIGHTER_FLAGS = 0x110, FIGHTER_OURS = 0x200, FIGHTER_UNIT = 0x120, FIGHTER_PLACE = 0x2e4, FIGHTER_NEXT = 0x364;
		constexpr u32 LAST_WHO = 9, MOST_LEVEL = 99, MOST = 999, MANTRAS = 176;

		/// How much karma each level takes, for each of them one level after the other.
		constexpr u32 LEVELS = 0x3d845c, LEVELS_SIZE = 400;
		/// The points of each mantra that somebody has begun.
		constexpr u32 ATMA = 0x17210, ATMA_SIZE = 0x580, ATMA_STEP = 8;

		/// The karma that is missing to the next level.
		s32 Missing(const Memory& m, u32 unit, u32 who, u32 level)
		{
			if (level >= MOST_LEVEL)
				return 0;
			u32 needed = 0;
			for (u32 i = 0; i <= level; i++)
				needed += m.Read(LEVELS + who * LEVELS_SIZE + i * 4);
			const u32 has = m.Read(unit + UNIT_KARMA);
			return needed > has ? static_cast<s32>(needed - has) : 0;
		}

		/// `unit` has what changes in a fight, which goes on with a copy, and `saved` the rest. False when that cannot be one of the party.
		bool ReadMember(const Memory& m, u32 saved, u32 unit, DigitalDevilSaga2Frame panel, u32 index)
		{
			const u32 who = m.Read<u16>(unit + UNIT_WHO), level = m.Read<u16>(unit + UNIT_LEVEL);
			const u32 health = m.Read<u16>(unit + UNIT_HEALTH), health_most = m.Read<u16>(unit + UNIT_HEALTH_MOST);
			const u32 magic = m.Read<u16>(unit + UNIT_MAGIC), magic_most = m.Read<u16>(unit + UNIT_MAGIC_MOST);
			if (!who || who > LAST_WHO || !level || level > MOST_LEVEL || !health_most || std::max({health, health_most, magic, magic_most}) > MOST)
				return false;
			const u32 mantra = m.Read<u8>(unit + UNIT_MANTRA);
			panel.setHealth(index, health);
			panel.setHealthCap(index, health_most);
			panel.setMagic(index, magic);
			panel.setMagicCap(index, magic_most);
			panel.setStates(index, m.Read<u16>(unit + UNIT_STATES));
			panel.setWho(index, who);
			panel.setLevel(index, level);
			panel.missing(index) = Missing(m, unit, who, level);
			panel.mantra(index) = mantra < MANTRAS ? static_cast<s32>(mantra) : 0;
			panel.atma(index) = mantra && mantra < MANTRAS ? m.Read<s32>(saved + ATMA + who * ATMA_SIZE + mantra * ATMA_STEP) : 0;
			return true;
		}

		/// Those of the party who fight, by their places in the saved data.
		struct Fighters
		{
			std::array<u32, DDS2_PARTY> at{}, turn{}; // where each is, and whose turn it is first, from 1; 0 is nobody
			u32 acting = 0;
		};

		bool ReadParty(const Memory& m, u32 saved, const Fighters& fighters, Frame& f)
		{
			DigitalDevilSaga2Frame panel{f};
			// Those who fight come first.
			for (const u32 fights : {FIGHTS, 0u})
			{
				for (u32 i = 0; i < DDS2_PARTY; i++)
				{
					const u32 unit = saved + UNITS + i * UNIT_SIZE, flags = m.Read<u16>(unit);
					if (!(flags & IN_PARTY) || (flags & FIGHTS) != fights)
						continue;
					if (fighters.acting && fighters.at[i] == fighters.acting)
						panel.selected() = panel.members();
					const u32 index = panel.members()++;
					if (!ReadMember(m, saved, fighters.at[i] ? fighters.at[i] + FIGHTER_UNIT : unit, panel, index))
						return false;
					panel.setOrder(index, fighters.turn[i]);
					panel.setFights(index, fights);
				}
			}
			return panel.members() > 0;
		}

		// ---- The place ----

		/// What the game knows about the place that is loaded.
		constexpr u32 FIELD = 0x389770, FIELD_AREA = FIELD + 0x10, FIELD_PART = FIELD + 0x14, FIELD_FLOOR = FIELD + 0xc0; // from 1
		/// Where the player is, and which way the camera and he look, in degrees.
		constexpr u32 FIELD_X = FIELD + 0x14c, FIELD_Z = FIELD + 0x154, FIELD_VIEW = FIELD + 0x64, FIELD_AHEAD = FIELD + 0x170;
		constexpr u32 AREAS = 41, AREA_NAMES = 0x39a1d0, AREA_NAME = 24;
		/// The names that the large map has for its floors, each after the numbers of the area and of the floor, from 1. The game has other
		/// names for the rooms, with numbers of their own.
		constexpr u32 FLOOR_NAMES = 0x3a25a8, FLOOR_ROW = 28, FLOOR_TEXT = 4, FLOORS = 0x100;

		void PutText(const Memory& m, u32 from, u32 size, s32* values)
		{
			for (u32 i = 0; i < size; i++)
			{
				const u8 letter = m.Read<u8>(from + i);
				if (letter < ' ' || letter > '~')
					break;
				values[i / 4] |= letter << (i % 4 * 8);
			}
		}

		/// Where the name of a floor of an area is, or 0.
		u32 FloorName(const Memory& m, u32 area, u32 floor)
		{
			for (u32 i = 0; i < FLOORS; i++)
			{
				const u32 at = FLOOR_NAMES + i * FLOOR_ROW, of = m.Read<u16>(at);
				if (!of || of > area)
					break;
				if (of == area && m.Read<u16>(at + 2) == floor)
					return at + FLOOR_TEXT;
			}
			return 0;
		}

		void ReadNames(const Memory& m, u32 area, u32 floor, Frame& f)
		{
			if (area >= AREAS)
				return;
			PutText(m, AREA_NAMES + area * AREA_NAME, AREA_NAME, DigitalDevilSaga2Frame{f}.areaName());
			if (const u32 name = FloorName(m, area, floor))
				PutText(m, name, FLOOR_ROW - FLOOR_TEXT, DigitalDevilSaga2Frame{f}.floorName());
		}

		// ---- The map ----

		/// The areas with a map, and for each where its bits begin among those of the parts that have been seen, or -1.
		constexpr u32 FIRST_MAP = 21, LAST_MAP = 30, GROUPS_AT = 0x387ce0, PARTS_SEEN = 0xfcd0, GROUPS = 64;
		/// The floors of all maps, each a grid of cells that are uncovered one by one. The rows of an area come one after the other.
		constexpr u32 GRIDS = 0x389170, GRID_COUNT = 0x60, FIRST_ROWS = 0x3899f0, UNCOVERED = 0x11130, ROW_SIZE = 10, MOST_ROWS = 0xa00;
		struct Grid
		{
			s16 area, floor; // from 1
			float x, z; // the upper left corner
			u8 columns, rows;
			s16 cell;
		};
		static_assert(sizeof(Grid) == 16);
		/// The file with the area's map: its list of groups, each with a vector from the place where it is built to its place on the map.
		constexpr u32 MAP_GROUPS = 0x436270, MAP_GROUP_COUNT = 0x436274, GROUP_SIZE = 20, GROUP_MOVED = 16;

		struct SeenRows
		{
			u32 groups = 0, rows = 0, count = 0; // where the bits of the parts and of the cells begin, and how many rows there are
			u32 here = 0, here_count = 0; // the rows of the floor that he is on
		};

		/// Where the saved data has what the player has seen of an area.
		SeenRows FindSeen(const Memory& m, u32 saved, u32 area)
		{
			SeenRows seen;
			const u32 slot = area >= FIRST_MAP && area <= LAST_MAP ? m.Read(GROUPS_AT + area * 4) : ~0u;
			if (slot >= LAST_MAP)
				return seen;
			const s32 floor = m.Read<s32>(FIELD_FLOOR);
			for (u32 i = 0; i < GRID_COUNT; i++)
			{
				const u32 grid = GRIDS + i * sizeof(Grid);
				if (m.Read<u16>(grid) != area)
					continue;
				const u32 rows = m.Read<u8>(grid + 13);
				if (m.Read<s16>(grid + 2) == floor)
				{
					seen.here = seen.count;
					seen.here_count = rows;
				}
				seen.count += rows;
			}
			const u32 first = m.Read(FIRST_ROWS + area * 4);
			if (!seen.count || first > MOST_ROWS || seen.count > MOST_ROWS - first)
				return {};
			seen.groups = saved + PARTS_SEEN + slot * GROUPS * 8;
			seen.rows = saved + UNCOVERED + first * ROW_SIZE;
			seen.here = seen.rows + seen.here * ROW_SIZE;
			return seen;
		}

		/// Stands for all of it, and is never 0. Of the cells only those of his floor go into it: the others do not change without him,
		/// and with another floor it is another number.
		s32 Stamp(const Memory& m, const SeenRows& seen, u32 area)
		{
			u32 stamp = area * 31 + seen.here;
			for (u32 at = seen.groups; at < seen.groups + GROUPS * 8; at += 4)
				stamp = stamp * 31 + m.Read(at);
			for (u32 at = seen.here; at < seen.here + seen.here_count * ROW_SIZE; at += 2)
				stamp = stamp * 31 + m.Read<u16>(at);
			return static_cast<s32>((stamp ^ stamp >> 24) & 0xffffff) + 1;
		}

		s32 FromNorth(float degrees)
		{
			return (static_cast<s32>(std::lround(degrees)) % 360 + 360) % 360;
		}

		void ReadMap(const Memory& m, u32 saved, u32 area, Frame& f)
		{
			DigitalDevilSaga2Frame panel{f};
			const SeenRows seen = FindSeen(m, saved, area);
			const u32 groups = m.Object(MAP_GROUPS), part = m.Read(FIELD_PART);
			if (!seen.count || !groups || part >= std::min(m.Read(MAP_GROUP_COUNT), GROUPS))
				return;
			const u32 moved = m.Object(groups + part * GROUP_SIZE + GROUP_MOVED);
			const float x = m.Read<float>(FIELD_X) + m.Read<float>(moved), z = m.Read<float>(FIELD_Z) + m.Read<float>(moved + 8);
			const float ahead = m.Read<float>(FIELD_AHEAD), view = m.Read<float>(FIELD_VIEW);
			if (!moved || !(std::abs(x) < 1e6f) || !(std::abs(z) < 1e6f) || !(std::abs(ahead) < 1e6f) || !(std::abs(view) < 1e6f))
				return;
			panel.sagaPlace() = DDS2_DUNGEON;
			panel.scene() = static_cast<s32>(area);
			panel.mapped() = Stamp(m, seen, area);
			panel.east() = static_cast<s32>(x);
			panel.north() = static_cast<s32>(z);
			panel.storey() = std::clamp(m.Read<s32>(FIELD_FLOOR), 1, 100) - 1;
			// He faces the south at 0, and the camera turns the other way round.
			panel.facing() = FromNorth(180 - ahead);
			panel.view() = FromNorth(180 + view);
		}

		// ---- A fight ----

		constexpr u32 FIGHT = 0x4366e4, FIGHT_STATE = 0x218, FIGHT_PANEL = 0x200, FIGHTERS = 0x24c, MOST_FIGHTERS = 24;
		/// The fight's display itself. The game takes it away after the last blow, and before a defeat.
		constexpr u32 DISPLAY = 0x4367f4, DISPLAY_STATE = 0x38, DISPLAY_AWAY = 1;
		/// The turn that is on, with the one who has it.
		constexpr u32 FIGHT_TURN = 0x184, TURN_FIGHTER = 0x18;
		/// The turns of the player's side, with the one that is on first.
		constexpr u32 FIGHT_TURNS = 0x318, TURN_COUNT = 3;
		/// The icons for the turns that a side has left: whose each is, or 0, and how much of it is left, up to 100.
		constexpr u32 ICONS = 0x480, ICON_SIZE = 8, ICON_ENEMIES = 2, ICON_WHOLE = 100;

		void ReadTurns(const Memory& m, u32 fight, DigitalDevilSaga2Frame panel)
		{
			for (u32 i = 0; i < DigitalDevilSaga2Frame::TURNS; i++)
			{
				const u32 icon = fight + ICONS + i * ICON_SIZE, side = m.Read<u8>(icon), left = m.Read<u8>(icon + 1);
				if (side && left)
				{
					panel.setTurnIcon(i, left < ICON_WHOLE ? 1 : 2);
					if (side == ICON_ENEMIES)
						panel.setEnemiesTurn(true);
				}
			}
		}

		Fighters FindFighters(const Memory& m, u32 fight)
		{
			Fighters fighters;
			fighters.acting = m.Object(m.Object(fight + FIGHT_TURN) + TURN_FIGHTER);
			u32 fighter = m.Object(fight + FIGHTERS);
			for (u32 i = 0; fighter && i < MOST_FIGHTERS; i++, fighter = m.Object(fighter + FIGHTER_NEXT))
			{
				const u32 place = m.Read<u8>(fighter + FIGHTER_PLACE);
				if (!(m.Read(fighter + FIGHTER_FLAGS) & FIGHTER_OURS) || place >= DDS2_PARTY)
					continue;
				fighters.at[place] = fighter;
				for (u32 turn = 0; turn < TURN_COUNT; turn++)
				{
					if (m.Object(m.Object(fight + FIGHT_TURNS + turn * 4) + TURN_FIGHTER) == fighter)
						fighters.turn[place] = turn + 1;
				}
			}
			return fighters;
		}

		constexpr u32 SKILL_TABLE = 0x435e20, SKILL_SIZE = 0x38, SKILL_TAKES = 3, SKILL_COST = 4, SKILL_MORE = 6, SKILL_COUNT = 0x2a0;
		constexpr u32 TAKES_HEALTH = 1, TAKES_MAGIC = 2, UNIT_SKILLS = 0x22, UNIT_SKILL_SLOTS = 24;
		/// With one of these a skill takes only a part of its HP or its MP.
		constexpr u32 LESS_HEALTH = 0x254, LESS_MAGIC = 0x255, EFFECTS = 0x435e2c, LESS_HEALTH_PART = 0x1a0, LESS_MAGIC_PART = 0x1a8;

		bool Knows(const Memory& m, u32 unit, u32 skill)
		{
			for (u32 i = 0; i < UNIT_SKILL_SLOTS; i++)
			{
				if (m.Read<u16>(unit + UNIT_SKILLS + i * 2) == skill)
					return true;
			}
			return false;
		}

		/// How much HP or MP a skill takes, in the way of the game.
		u32 CostOf(const Memory& m, u32 unit, u32 skill)
		{
			const u32 at = m.Object(SKILL_TABLE) + skill * SKILL_SIZE, takes = m.Read<u8>(at + SKILL_TAKES);
			u32 cost = 0;
			if (takes == TAKES_HEALTH)
				cost = std::max(m.Read<u16>(unit + UNIT_HEALTH_MOST) * m.Read<u16>(at + SKILL_COST) / 100u + m.Read<u16>(at + SKILL_MORE), 1u);
			else if (takes == TAKES_MAGIC)
				cost = m.Read<u16>(at + SKILL_COST);
			if (!cost)
				return 0;
			if (Knows(m, unit, takes == TAKES_HEALTH ? LESS_HEALTH : LESS_MAGIC))
			{
				const float part = m.Read<float>(m.Object(EFFECTS) + (takes == TAKES_HEALTH ? LESS_HEALTH_PART : LESS_MAGIC_PART));
				if (part > 0 && part <= 1)
					cost = std::max(static_cast<u32>(static_cast<float>(cost) * part), 1u);
			}
			return std::min(cost, static_cast<u32>(MOST));
		}

		void ReadSkills(const Memory& m, u32 unit, Frame& f)
		{
			DigitalDevilSaga2Frame panel{f};
			for (u32 i = 0; i < DDS2_SKILLS; i++)
			{
				const u32 skill = m.Read<u16>(unit + UNIT_SKILLS + i * 2);
				if (!skill || skill >= SKILL_COUNT)
					continue;
				const bool health = m.Read<u8>(m.Object(SKILL_TABLE) + skill * SKILL_SIZE + SKILL_TAKES) == TAKES_HEALTH;
				panel.setSkillNumber(i, skill);
				panel.setCost(i, CostOf(m, unit, skill));
				panel.setTakesHealth(i, health);
			}
		}

		// ---- All of it ----

		bool ReadDigitalDevilSaga2(const Memory& m, Frame& f)
		{
			DigitalDevilSaga2Frame panel{f};
			const u32 saved = m.Object(SAVED);
			if (!saved)
				return false;
			Fighters fighters;
			if (const u32 fight = m.Object(FIGHT))
			{
				const u32 display = m.Object(DISPLAY);
				if (!(m.Read(fight + FIGHT_STATE) & FIGHT_PANEL) || !display || m.Read(display + DISPLAY_STATE) == DISPLAY_AWAY)
					return false;
				panel.sagaPlace() = DDS2_FIGHT;
				ReadTurns(m, fight, panel);
				fighters = FindFighters(m, fight);
				// The last one of ours stays the one who acts until the first enemy does.
				if (panel.enemiesTurn())
				{
					fighters.acting = 0;
					fighters.turn = {};
				}
			}
			else
			{
				if (!InPlace(m, saved))
					return false;
				panel.sagaPlace() = DDS2_PLACE;
			}
			panel.selected() = -1;
			if (!ReadParty(m, saved, fighters, f))
				return false;
			if (panel.selected() >= 0)
				ReadSkills(m, fighters.acting + FIGHTER_UNIT, f);
			panel.money() = std::clamp(m.Read<s32>(saved + MACCA), 0, MOST_MACCA);
			panel.solarNoise() = m.Read<u8>(saved + NOISE) % NOISE_STEPS;
			const u32 area = m.Read(FIELD_AREA);
			if (panel.sagaPlace() == DDS2_PLACE)
				ReadMap(m, saved, area, f);
			ReadNames(m, area, m.Read(FIELD_FLOOR), f);
			return true;
		}

		// ---- What the page takes out of memory ----

		constexpr u32 FLOOR_NAME = 30;

		/// The bits of the parts, the floors with their names and the rows of cells that the player has seen in the area, one after the other.
		bool GatherSeen(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const u32 area = m.Read(FIELD_AREA);
			const SeenRows seen = FindSeen(m, m.Object(SAVED), area);
			const u32 rows = seen.count * ROW_SIZE;
			if (!seen.count || seen.rows > memory.size() - rows || seen.groups > memory.size() - GROUPS * 8)
				return false;
			data.assign(4 + 4 + GROUPS * 8, 0);
			const s32 stamp = Stamp(m, seen, area);
			std::memcpy(&data[0], &stamp, 4);
			std::memcpy(&data[4], &area, 4);
			std::ranges::copy(memory.subspan(seen.groups, GROUPS * 8), data.begin() + 8);
			for (u32 i = 0; i < GRID_COUNT; i++)
			{
				const u32 grid = GRIDS + i * sizeof(Grid);
				if (m.Read<u16>(grid) != area)
					continue;
				data.insert(data.end(), memory.begin() + grid, memory.begin() + grid + sizeof(Grid));
				const u32 name = FloorName(m, area, m.Read<u16>(grid + 2));
				for (u32 k = 0; k < FLOOR_NAME; k++)
					data.push_back(name && k < FLOOR_ROW - FLOOR_TEXT ? m.Read<u8>(name + k) : 0);
			}
			const Bytes cells = memory.subspan(seen.rows, rows);
			data.insert(data.end(), cells.begin(), cells.end());
			return true;
		}

		/// Rows of five numbers. First the number that ReadMap gives for all of it, how many floors the area has, and which one it is.
		/// Then the bits of the parts of each group, 16 to a number. Then for each floor its corner, the size of a cell, and its columns
		/// and rows, and its name, three characters to a number, in two more rows. Then the cells of all floors, 16 to a number.
		bool DrawSeen(Bytes data, const Publish& publish)
		{
			using Row = std::array<float, 5>;
			const u8* at = data.data() + 8;
			std::vector<Row> rows(1);
			rows[0] = {static_cast<float>(Word(&data[0])), 0, static_cast<float>(Word(&data[4]))};
			for (u32 group = 0; group < GROUPS; group++, at += 8)
				rows.push_back({float(Half(at)), float(Half(at + 2)), float(Half(at + 4)), float(Half(at + 6))});
			const u8* end = data.data() + data.size();
			u32 cells = 0;
			while (end - at >= static_cast<ptrdiff_t>(sizeof(Grid) + FLOOR_NAME) && cells * ROW_SIZE < static_cast<size_t>(end - at))
			{
				Grid grid;
				std::memcpy(&grid, at, sizeof(grid));
				at += sizeof(grid);
				rows.push_back({grid.x, grid.z, float(grid.cell), float(grid.columns), float(grid.rows)});
				std::array<Row, 2> name{};
				for (u32 k = 0; k < FLOOR_NAME / 3; k++, at += 3)
					name[k / 5][k % 5] = float(at[0] | at[1] << 8 | at[2] << 16);
				rows.insert(rows.end(), name.begin(), name.end());
				rows[0][1]++;
				cells += grid.rows;
			}
			for (; end - at >= static_cast<ptrdiff_t>(ROW_SIZE); at += ROW_SIZE)
				rows.push_back({float(Half(at)), float(Half(at + 2)), float(Half(at + 4)), float(Half(at + 6)), float(Half(at + 8))});
			return PublishNumbers(publish, "seen", rows);
		}

		/// The names of the mantras and of the skills, all of one length in each table, and other tables with what belongs to them.
		constexpr u32 MANTRA_NAMES = 0x435e50, MANTRA_NAME = 19, MANTRA_TABLE = 0x401320, MANTRA_SIZE = 36, MANTRA_COST = 8;
		constexpr u32 SKILL_NAMES = 0x435e64, SKILL_NAME = 17;
		constexpr u32 NAME_PARTS = 7;

		/// A number, and the name with three characters to each number.
		struct Entry
		{
			float number = 0;
			std::array<float, NAME_PARTS> name{};
		};

		void PutName(const u8* from, u32 size, Entry& entry)
		{
			std::array<u32, NAME_PARTS> parts{};
			for (u32 i = 0; i < size && from[i]; i++)
				parts[i / 3] |= (from[i] >= ' ' && from[i] <= '~' ? from[i] : '?') << (i % 3 * 8);
			std::ranges::copy(parts, entry.name.begin());
		}

		Buffer CopyOf(Bytes memory, u32 at, u32 size)
		{
			return at && at <= memory.size() && size <= memory.size() - at ? Buffer(memory.begin() + at, memory.begin() + at + size) : Buffer();
		}

		constexpr Drawing SEEN_DRAWING{GatherSeen, DrawSeen};
		constexpr Drawing MANTRA_DRAWING{
			[](Bytes memory, Buffer& data) {
				data = CopyOf(memory, Memory{memory}.Read(MANTRA_NAMES), MANTRAS * MANTRA_NAME);
				const Buffer table = CopyOf(memory, MANTRA_TABLE, MANTRAS * MANTRA_SIZE);
				data.insert(data.end(), table.begin(), table.end());
				return data.size() == MANTRAS * (MANTRA_NAME + MANTRA_SIZE);
			},
			[](Bytes data, const Publish& publish) {
				std::vector<Entry> entries(MANTRAS);
				for (u32 i = 0; i < MANTRAS; i++)
				{
					PutName(&data[i * MANTRA_NAME], MANTRA_NAME, entries[i]);
					entries[i].number = static_cast<float>(Word(&data[MANTRAS * MANTRA_NAME + i * MANTRA_SIZE + MANTRA_COST]));
				}
				return PublishNumbers(publish, "mantras", entries);
			}};
		constexpr Drawing SKILL_DRAWING{
			[](Bytes memory, Buffer& data) {
				data = CopyOf(memory, Memory{memory}.Read(SKILL_NAMES), SKILL_COUNT * SKILL_NAME);
				return !data.empty();
			},
			[](Bytes data, const Publish& publish) {
				std::vector<Entry> entries(SKILL_COUNT);
				for (u32 i = 0; i < SKILL_COUNT; i++)
					PutName(&data[i * SKILL_NAME], SKILL_NAME, entries[i]);
				return PublishNumbers(publish, "skills", entries);
			}};

		constexpr Texture Made(const char* name, const Drawing& drawing)
		{
			return {.name = name, .width = 0, .height = 0, .depth = 0, .layout = Layout::Linear, .pixels = 0, .palette = 0, .drawing = &drawing};
		}

		constexpr Texture TEXTURES[] = {Made("seen", SEEN_DRAWING), Made("mantras", MANTRA_DRAWING), Made("skills", SKILL_DRAWING)};

		// ---- The files on the disc ----

		/// Almost all files are in one, and another one has the directories of it.
		class Archive
		{
		public:
			explicit Archive(const SectorReader& disc)
				: disc(disc)
			{
				constexpr u32 MOST_TABLE = 1 << 20;
				const DiscFile list = FindFile(disc, "DDS3.DDT");
				files = FindFile(disc, "DDS3.IMG");
				table.resize(list.size <= MOST_TABLE ? list.size : 0);
				if (table.empty() || !files.sector || !disc(list.sector, table))
					table.clear();
			}

			/// The file with this path, or nothing.
			Buffer File(std::string_view path) const
			{
				constexpr u32 MOST_FILE = 1 << 20;
				Entry entry = At(0);
				while (!path.empty())
				{
					const size_t end = path.find('/');
					const std::string_view name = path.substr(0, end);
					path = end == path.npos ? std::string_view() : path.substr(end + 1);
					const s64 count = std::min(-static_cast<s64>(entry.count), static_cast<s64>(table.size() / sizeof(Entry)));
					Entry next{};
					for (s64 i = 0; i < count; i++)
					{
						const size_t at = entry.at + static_cast<size_t>(i) * sizeof(Entry);
						if (Named(At(at).name, name))
						{
							next = At(at);
							break;
						}
					}
					if (!next.count)
						return {};
					entry = next;
				}
				Buffer bytes(entry.count > 0 && entry.count <= static_cast<s32>(MOST_FILE) ? entry.count : 0);
				if (bytes.empty() || entry.at >= files.size / 2048 || !disc(files.sector + entry.at, bytes))
					return {};
				return bytes;
			}

		private:
			struct Entry
			{
				u32 name, at; // of a directory its first entry in the table, of a file its first sector
				s32 count; // of a directory how many it has, below 0, and of a file its size
			};
			Entry At(size_t at) const
			{
				Entry entry{};
				if (at <= table.size() && table.size() - at >= sizeof(entry))
					std::memcpy(&entry, &table[at], sizeof(entry));
				return entry;
			}
			bool Named(u32 at, std::string_view name) const
			{
				return at < table.size() && table.size() - at > name.size() && !std::memcmp(&table[at], name.data(), name.size()) && !table[at + name.size()];
			}

			const SectorReader& disc;
			DiscFile files;
			Buffer table;
		};

		/// The nth picture of a file with several, which have no names of their own.
		Bytes PictureIn(Bytes file, u32 number)
		{
			for (size_t at = 0; at + 0x40 <= file.size(); at += 16)
			{
				if (!std::memcmp(&file[at + 8], "TMX0", 4) && !number--)
					return file.subspan(at);
			}
			return {};
		}

		// ---- The file with an area's map ----

		/// Where a piece of a model is: turned, stretched and moved.
		struct Placed
		{
			std::array<std::array<float, 3>, 3> axes{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
			std::array<float, 3> moved{};

			std::array<float, 3> Turn(const std::array<float, 3>& p) const
			{
				std::array<float, 3> to{};
				for (u32 i = 0; i < 3; i++)
					to[i] = axes[i][0] * p[0] + axes[i][1] * p[1] + axes[i][2] * p[2];
				return to;
			}
			std::array<float, 3> At(const std::array<float, 3>& p) const
			{
				std::array<float, 3> to = Turn(p);
				for (u32 i = 0; i < 3; i++)
					to[i] += moved[i];
				return to;
			}
		};

		/// One triangle of the map: the group and the part that it belongs to, its floor from 0, its colour, and its corners from above.
		struct Triangle
		{
			float group, part, floor, color;
			float corners[6];
		};
		/// A sign on the map: the same, then what it is, and its place.
		struct Sign
		{
			float group, part, floor, kind, x, z;
		};

		class MapFile
		{
		public:
			explicit MapFile(Bytes file)
				: file(file)
			{
			}

			void Read()
			{
				constexpr u32 LIST = 0x18, COUNT = 0x1c;
				const u32 list = At(LIST), count = std::min(At(COUNT), GROUPS);
				for (u32 group = 0; group < count; group++)
					ReadGroup(group, list + group * GROUP_SIZE);
			}

			std::vector<Triangle> triangles;
			std::vector<Sign> signs;

		private:
			static constexpr u32 MOST_TRIANGLES = 8192, MOST_SIGNS = 512;
			static constexpr u32 PART_SIZE = 28, NODE_SIZE = 0x50, MOST_NODES = 512, NONE = 0xffffffff;

			u32 At(u32 at) const { return at <= file.size() && file.size() - at >= 4 ? Word(&file[at]) : 0; }
			std::array<float, 3> Vector(u32 at) const
			{
				std::array<float, 3> v{};
				if (at <= file.size() && file.size() - at >= sizeof(v))
					std::memcpy(v.data(), &file[at], sizeof(v));
				return v;
			}

			void ReadGroup(u32 group, u32 at)
			{
				const u32 parts = At(at + 4), count = std::min(At(at + 8), 64u), model = At(at + 12), root = At(model), nodes = root + 16;
				colors = At(model + 4);
				const u32 node_count = root ? std::min(At(root), MOST_NODES) : 0;
				std::vector<Placed> places(node_count);
				// Which part a node belongs to: the one that it is the model of, or that of the node above it.
				std::vector<u32> owners(node_count, NONE);
				for (u32 part = 0; part < count; part++)
				{
					const u32 from = parts + part * PART_SIZE, node = At(from + 4) + 1;
					if (node < node_count)
						owners[node] = part;
					const u32 signs_at = At(from + 8), sign_count = At(from + 12);
					for (u32 i = 0; i < sign_count && signs.size() < MOST_SIGNS; i++)
					{
						const std::array<float, 3> p = Vector(At(signs_at + i * 8 + 4));
						signs.push_back({float(group), float(part), float(At(from + 16)), float(At(signs_at + i * 8)), p[0], p[2]});
					}
				}
				for (u32 i = 0; i < node_count; i++)
				{
					const u32 node = nodes + i * NODE_SIZE, above = At(node + 0xc);
					places[i] = PlaceOf(node);
					if (above < i)
					{
						const Placed& from = places[above];
						Placed placed;
						for (u32 k = 0; k < 3; k++)
						{
							const std::array<float, 3> axis = from.Turn({places[i].axes[0][k], places[i].axes[1][k], places[i].axes[2][k]});
							for (u32 r = 0; r < 3; r++)
								placed.axes[r][k] = axis[r];
						}
						placed.moved = from.At(places[i].moved);
						places[i] = placed;
						if (owners[i] == NONE)
							owners[i] = owners[above];
					}
					if (owners[i] != NONE)
						ReadModel(At(node + 0x44), places[i], group, owners[i], At(parts + owners[i] * PART_SIZE + 16));
				}
			}

			Placed PlaceOf(u32 node) const
			{
				const std::array<float, 3> turned = Vector(node + 0x10), scale = Vector(node + 0x30);
				Placed placed;
				placed.moved = Vector(node + 0x20);
				for (u32 axis = 0; axis < 3; axis++)
				{
					const float s = std::sin(turned[axis]), c = std::cos(turned[axis]);
					const u32 a = (axis + 1) % 3, b = (axis + 2) % 3;
					const auto row_a = placed.axes[a], row_b = placed.axes[b];
					for (u32 k = 0; k < 3; k++)
					{
						placed.axes[a][k] = c * row_a[k] - s * row_b[k];
						placed.axes[b][k] = s * row_a[k] + c * row_b[k];
					}
				}
				for (auto& row : placed.axes)
				{
					for (u32 k = 0; k < 3; k++)
						row[k] *= scale[k];
				}
				return placed;
			}

			/// The colours are a list too: a number, how many words come in its third byte, and those. The colour is the last but one of them.
			u32 ColorOf(u32 number) const
			{
				u32 at = colors + 4;
				for (u32 i = 0, count = std::min(At(colors), 64u); i < count; i++)
				{
					const u32 words = At(at + 4) >> 16 & 0xff;
					if (i == number)
						return words >= 2 ? At(at + words * 4) : 0;
					at += 8 + words * 4;
				}
				return 0;
			}

			/// A model is a list of pieces, each a program for the VIF that unpacks corners and which of them make a triangle.
			void ReadModel(u32 model, const Placed& placed, u32 group, u32 part, u32 floor)
			{
				constexpr u32 NORMALS = 0x6d, INDICES = 0x6e, CORNERS = 0x68, START = 0x14;
				const u32 list = model ? At(model) : 0, count = list ? std::min(At(list), 64u) : 0;
				for (u32 i = 0; i < count; i++)
				{
					const u32 piece = At(list + 4 + i * 4);
					u32 at = At(piece + 8), corners = 0, corner_count = 0, indices = 0, index_count = 0;
					const u32 end = at + (At(piece + 4) & 0xffff) * 16, material = At(piece + 4) >> 16;
					const u32 color = ColorOf(material);
					const float rgb = static_cast<float>((color & 0xff) << 16 | (color & 0xff00) | (color >> 16 & 0xff));
					while (at < end && at < file.size())
					{
						const u32 code = At(at), command = code >> 24 & 0x7f, number = code >> 16 & 0xff;
						at += 4;
						if (command == NORMALS)
							at += number * 8;
						else if (command == INDICES)
						{
							indices = at;
							index_count = number;
							at += number * 4;
						}
						else if (command == CORNERS)
						{
							corners = at;
							corner_count = number;
							at += number * 12;
						}
						else if (command == START)
						{
							for (u32 k = 0; k < index_count && triangles.size() < MOST_TRIANGLES; k++)
								AddTriangle(At(indices + k * 4), corners, corner_count, placed, {float(group), float(part), float(floor), rgb, {}});
							index_count = 0;
						}
						else if (command)
							break;
					}
				}
			}

			void AddTriangle(u32 indices, u32 corners, u32 count, const Placed& placed, Triangle triangle)
			{
				for (u32 i = 0; i < 3; i++, indices >>= 8)
				{
					if ((indices & 0xff) >= count)
						return;
					const std::array<float, 3> p = placed.At(Vector(corners + (indices & 0xff) * 12));
					triangle.corners[i * 2] = p[0];
					triangle.corners[i * 2 + 1] = p[2];
				}
				const float* c = triangle.corners;
				const float area = (c[2] - c[0]) * (c[5] - c[1]) - (c[4] - c[0]) * (c[3] - c[1]);
				// A wall has none from above. The others all go round the same way, so that they join without a gap.
				if (!(std::abs(area) > 1))
					return;
				if (area < 0)
				{
					std::swap(triangle.corners[2], triangle.corners[4]);
					std::swap(triangle.corners[3], triangle.corners[5]);
				}
				triangles.push_back(triangle);
			}

			Bytes file;
			u32 colors = 0; // of the model that is being read
		};

		/// `scene` is the number of the area whose map the page needs, or 0.
		bool PublishPictures(const SectorReader& read, s32 scene, const Publish& publish)
		{
			struct Part
			{
				const char* path;
				u32 number;
				const char* name;
			};
			static constexpr Part PARTS[] = {
				{"fld/f/bin/autmap_7.tmx", 0, "signs"}, {"fld/f/bin/autmap_8.tmx", 0, "marks"},
				{"battle/panel/battle_03.spr", 2, "turns"}, {"battle/panel/battle_03.spr", 0, "ours"}, {"battle/panel/battle_03.spr", 3, "enemies"},
				{"itf/solarnoise.spr", 0, "noise"},
				{"camp/spr/n_min/n_sarf.spr", 0, "face1"}, {"camp/spr/n_min/n_sera.spr", 0, "face2"}, {"camp/spr/n_min/n_hirt.spr", 0, "face3"},
				{"camp/spr/n_min/n_arujir.spr", 0, "face4"}, {"camp/spr/n_min/n_geil.spr", 0, "face5"}, {"camp/spr/n_min/n_siero.spr", 0, "face6"},
				{"camp/spr/n_min/n_roard.spr", 0, "face7"}, {"camp/spr/n_min/n_seraf.spr", 0, "face8"},
				{"camp/spr/n_min/nall_cmm.spr", 2, "gauges"}, {"camp/spr/n_min/nall_cmm.spr", 0, "common"},
				{"fld/f/bin/d2_fild3.tmx", 0, "field"}};
			constexpr u32 LETTER = 24;
			const Archive archive(read);
			bool all = true;
			if (scene >= static_cast<s32>(FIRST_MAP) && scene <= static_cast<s32>(LAST_MAP))
			{
				char path[64];
				std::snprintf(path, sizeof(path), "fld/f/f%03d/f%03d.amb", scene, scene);
				const Buffer file = archive.File(path);
				MapFile map(file);
				map.Read();
				// The first row says which area it is.
				map.triangles.insert(map.triangles.begin(), {float(scene), 0, 0, 0, {}});
				all = PublishNumbers(publish, "map", map.triangles) && PublishNumbers(publish, "stops", map.signs);
			}
			all = all && PublishLetters(archive.File("font/font0.fnt"), publish, "letters", LETTER);
			for (const Part& part : PARTS)
				all = all && PublishPicture(PictureIn(archive.File(part.path), part.number), publish, part.name);
			return all;
		}

		// ---- Off the game's own screen ----

		/// What the game shows while one walks about, a number from 0 to 7. From 8 on it draws no small map, and it never sets that itself.
		constexpr u32 FIELD_DISPLAY = FIELD + 0xcc, WALKING = 1, WITHOUT_MAP = 9;
		/// The task that draws the solar noise, with the function that the game calls for each picture. NOTHING only returns 0.
		constexpr u32 NOISE_TASK = 0x437200, TASK_RUNS = 0x30, DRAW_NOISE = 0x243430, NOTHING = 0x1200e0;

		/// The same for the party in a fight. That task comes a few after the one for all of the fight's display.
		constexpr u32 FIGHT_DISPLAY = 0x2d8, TASK_NEXT = 0x3c, MOST_TASKS = 8, DRAW_PARTY = 0x1c1f10;
		/// The pictures of the fight's display have a list with what each is, and how far below its place it is drawn. That is 0 for all
		/// of them, and FAR_BELOW is under the lower edge of the screen. The game reads the list anew for each fight and never changes it.
		constexpr u32 DISPLAY_PICTURES = 0x436804, PICTURE_SET = 0x18, PICTURE_COUNT = 8, PICTURES = 0x3e, PICTURE_LIST = 0x10;
		constexpr u32 PICTURE_SIZE = 0x80, PICTURE_BELOW = 0x48, FAR_BELOW = 1000;
		/// The icons for the turns that are left, of both sides, then what joins them and the corner at their end, and the light on an
		/// icon that goes.
		constexpr u8 TURN_PICTURES[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 50, 51, 52, 53, 54, 55};

		std::vector<Switch> DigitalDevilSaga2Switches(const Memory& m)
		{
			std::vector<Switch> switches;
			const auto add = [&](Item item, u32 address, u32 hidden, u32 shown) {
				const u32 value = m.Read(address);
				if (value == hidden || value == shown)
					switches.push_back({Bit(item), address, 0xffffffff, hidden, shown, value == hidden});
			};
			add(Item::Map, FIELD_DISPLAY, WITHOUT_MAP, WALKING);
			if (const u32 noise = m.Object(NOISE_TASK); noise && m.Text(noise, "moon"))
				add(Item::Clock, noise + TASK_RUNS, NOTHING, DRAW_NOISE);
			const u32 fight = m.Object(FIGHT);
			if (!fight)
				return switches;
			const u32 pictures = m.Object(m.Object(DISPLAY_PICTURES) + PICTURE_SET), list = m.Object(pictures + PICTURE_LIST);
			if (list && m.Read(pictures + PICTURE_COUNT) == PICTURES)
			{
				for (const u32 picture : TURN_PICTURES)
					add(Item::Turns, list + picture * PICTURE_SIZE + PICTURE_BELOW, FAR_BELOW, 0);
			}
			u32 task = m.Object(fight + FIGHT_DISPLAY);
			for (u32 i = 0; task && i < MOST_TASKS; i++, task = m.Object(task + TASK_NEXT))
			{
				if (m.Text(task, "bpnl_stwr_nm"))
				{
					add(Item::Party, task + TASK_RUNS, NOTHING, DRAW_PARTY);
					break;
				}
			}
			return switches;
		}
	} // namespace

	constinit const Panel DigitalDevilSaga2Panel{.read = ReadDigitalDevilSaga2, .memory = TEXTURES, .disc = PublishPictures,
		.switches = DigitalDevilSaga2Switches};
} // namespace GamePanels

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Rogue Galaxy, SCUS-97490. The program and everything it keeps for good are at fixed addresses. Maps and their pictures
// belong to the planet and are found through pointers.

#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <numbers>
#include <optional>
#include <utility>

namespace GamePanels
{
	namespace
	{
		constexpr u32 GAME = 0x5c0eb0; // what a saved game holds: the place, the party, the money, the explored parts of the maps
		constexpr s16 NOBODY = -1;

		/// The game runs everything as named steps, and turns some of them off for menus, films and talks. The lowest bit of
		/// a step's flags says whether it runs now.
		bool Runs(const Memory& m, u32 step, std::string_view name)
		{
			const u32 text = m.Object(step);
			return text && m.Text(text, name) && (m.Read<u16>(step + 12) & 1);
		}

		/// Whether the player walks about or fights. The game itself shows the party and the map only then, and while paused.
		/// These are the steps that draw them. Those of their logic rest while the menu of a fight is open.
		bool IsInPlay(const Memory& m)
		{
			return Runs(m, 0x4d8830, "Draw Minimap") && Runs(m, 0x4d8730, "Draw Status");
		}

		/// How much experience the character needs for the level after this one, or 0 when the table does not hold together.
		s32 ExperienceNeeded(const Memory& m, u32 character, u32 level)
		{
			const u32 kind = m.Object(character + 0x230);
			const u32 levels = kind ? m.Object(kind + 0x30) : 0;
			const u32 rows = levels ? m.Object(levels + 12) : 0;
			// Someone who is with the party for a short time has fewer levels than the others.
			if (!rows || level > m.Read(levels + 8))
				return 0;
			// The level in the lowest ten bits, then the experience in twenty.
			const u32 row = m.Read(rows + (level - 1) * 16);
			return (row & 0x3ff) == level ? (row >> 10) & 0xfffff : 0;
		}

		/// Reads the values of one of the party. False when they cannot be those of a character.
		bool ReadCharacter(const Memory& m, s16 number, s32* values)
		{
			const u32 character = 0x5c7d80 + number * 0x4c8;
			const u32 kind = m.Read(character);
			if (kind != 0x472cc0 && kind != 0x4731d0 && kind != 0x4736e0)
				return false;
			const s32 level = m.Read<u16>(character + 0x10) & 0x3ff;
			// There are two limits for each, and the game shows the second.
			const s32 health = m.Read<s32>(character + 0x14), most_health = m.Read<s32>(character + 0x20);
			const s32 ability = m.Read<s32>(character + 0x18), most_ability = m.Read<s16>(character + 0x26);
			const float action = m.Read<float>(character + 0x1c4);
			const s32 experience = m.Read<s32>(character + 0x4b8);
			if (level < 1 || level > ROGUE_MOST_LEVEL || most_health < 1 || most_health > 99999 || health < 0 || health > most_health ||
				most_ability < 0 || ability < 0 || ability > most_ability || !(action >= 0 && action <= ROGUE_FULL_ACTION) || experience < 0)
				return false;
			values[ROGUE_WHO] = number + 1;
			values[ROGUE_LEVEL] = level;
			values[ROGUE_HEALTH] = health;
			values[ROGUE_HEALTH_CAP] = most_health;
			values[ROGUE_ABILITY] = ability;
			values[ROGUE_ABILITY_CAP] = most_ability;
			values[ROGUE_EXPERIENCE] = experience;
			values[ROGUE_NEEDED] = ExperienceNeeded(m, character, level);
			values[ROGUE_ACTION] = static_cast<s32>(action);
			return true;
		}

		/// A planet's map has several parts, for instance one for the streets and one for what is below them. A part is a grid
		/// of cells, each with a tile of the planet's own sheets. The game shows the cells the player has been in.
		struct Map
		{
			u32 planet; // the planet's maps and their pictures
			u32 part, number;
			u32 cells; // three bytes each: the sheet, the tile on it, and how often it is turned by a quarter
			u32 width, height;
			float west, north; // the corner of the first cell, in the world
			float cell; // the size of a cell in the world
			u32 explored; // the number of the first cell's bit in the saved game
		};
		constexpr u32 NO_SHEET = 255, CELL_SIZE = 3, MOST_CELLS = 160;

		std::optional<Map> CurrentMap(const Memory& m)
		{
			const u32 planet = m.Object(0x4bb460);
			const u32 parts = planet ? m.Object(planet + 0x134) : 0, part = planet ? m.Object(planet + 0x170) : 0;
			const u32 count = m.Read<u16>(planet + 0x13c), index = m.Read<u16>(planet + 0x142);
			constexpr u32 part_size = 0x78, planets = 9;
			if (!parts || part < parts || (part - parts) % part_size || (part - parts) / part_size >= count || count > 32 || index >= planets)
				return std::nullopt;
			const Map map = {
				.planet = planet,
				.part = part,
				.number = index * 32 + (part - parts) / part_size + 1,
				.cells = m.Read(part), // not a multiple of four
				.width = m.Read(part + 0x18),
				.height = m.Read(part + 0x1c),
				.west = m.Read<float>(part + 8),
				.north = m.Read<float>(part + 12),
				.cell = m.Read<float>(part + 4) * 16, // the first is for a pixel of a tile
				.explored = m.Read(0x4526e0 + index * 4) + m.Read(part + 0x30),
			};
			if (map.width < 1 || map.width > MOST_CELLS || map.height < 1 || map.height > MOST_CELLS || m.Read(part + 0x28) != 16 ||
				map.cells < 0x100000 || map.cells > MEMORY_SIZE - MOST_CELLS * MOST_CELLS * CELL_SIZE || map.explored > 0x40000 ||
				!(map.cell >= 1 && map.cell < 10000) || !(std::abs(map.west) < 1e6f && std::abs(map.north) < 1e6f))
				return std::nullopt;
			return map;
		}

		bool HasTile(const Memory& m, const Map& map, u32 x, u32 y)
		{
			return m.Read<u8>(map.cells + (y * map.width + x) * CELL_SIZE) != NO_SHEET;
		}

		bool IsExplored(const Memory& m, const Map& map, u32 x, u32 y)
		{
			const u32 bit = map.explored + y * map.width + x;
			return x < map.width && y < map.height && (m.Read<u8>(GAME + 0x2d0 + bit / 8) >> (bit % 8) & 1) && HasTile(m, map, x, y);
		}

		/// The position on the map in cells from its first corner, x to the east and y to the south.
		struct Spot
		{
			float x, y;
		};

		std::optional<Spot> OnMap(const Memory& m, const Map& map, u32 place)
		{
			const Spot spot = {(m.Read<float>(place) - map.west) / map.cell, (m.Read<float>(place + 8) - map.north) / map.cell};
			// No map is that large, and this also refuses what is not a number.
			if (!(std::abs(spot.x) < 160 && std::abs(spot.y) < 160))
				return std::nullopt;
			return spot;
		}

		s32 ToEast(const Map& map, const Spot& spot) { return std::lround((spot.x - map.width * 0.5f) * ROGUE_CELL); }
		s32 ToNorth(const Map& map, const Spot& spot) { return std::lround((map.height * 0.5f - spot.y) * ROGUE_CELL); }

		bool IsExplored(const Memory& m, const Map& map, const Spot& spot)
		{
			return spot.x >= 0 && spot.y >= 0 && IsExplored(m, map, static_cast<u32>(spot.x), static_cast<u32>(spot.y));
		}

		/// The marks the game puts on its map. The first ones have priority when there are too many.
		void ReadMarks(const Memory& m, const Map& map, Frame& f)
		{
			const auto add = [&](const Spot& spot, RogueMark mark) {
				const u32 at = Points + ROGUE_MARKS + f[Nearby];
				const s32 east = ToEast(map, spot), north = ToNorth(map, spot);
				constexpr s32 most = (1 << 13) - 1;
				if (at >= FRAME_SIZE || std::abs(east) > most || std::abs(north) > most)
					return;
				f[at] = static_cast<s32>(static_cast<u32>(mark) << 28 | (east & 0x3fff) << 14 | (north & 0x3fff));
				f[Nearby]++;
			};
			const s16 planet = m.Read<s16>(GAME + 4);

			// Where the story goes on. Its open tasks are numbers, and a table has the places for each.
			const u32 tasks = m.Object(0x5beb74) ? m.Object(m.Object(0x5beb74) + 0x1c) : 0;
			const u32 rows = tasks ? m.Object(tasks + 0x8c) : 0;
			const s32 open = std::min<s32>(m.Read<s16>(0x5beeb8), 16), count = rows ? std::min<s32>(m.Read<s16>(tasks + 0x7c), 200) : 0;
			for (s32 i = 0; i < open; i++)
			{
				const s32 number = m.Read<s32>(0x5beebc + i * 4);
				for (s32 row = 0; row < count; row++)
				{
					const u32 task = rows + row * 16;
					if (m.Read<s16>(task) != number)
						continue;
					const u32 places = m.Object(task + 12);
					for (s32 k = 0; places && k < std::min<s32>(m.Read<s16>(task + 10), 16); k++)
					{
						const u32 place = places + k * 16;
						const std::optional<Spot> spot = OnMap(m, map, place + 4);
						if (m.Read<s16>(place) == planet && spot)
							add(*spot, RogueMark::Goal);
					}
					break;
				}
			}

			// The transporters. The table can still be another planet's, but each number starts with its planet's.
			constexpr u32 transporters = 0x5bcaa8;
			const u32 list = m.Object(transporters + 0x8c);
			for (s32 i = 0; list && i < std::min<s32>(m.Read<s16>(transporters + 0x7c), 60); i++)
			{
				const u32 one = list + i * 0x44;
				if (m.Read<s32>(one) / 100 != planet || !(m.Read<u8>(one + 0x40) & 1))
					continue;
				const std::optional<Spot> spot = OnMap(m, map, one + 0x20);
				if (!spot || !IsExplored(m, map, *spot))
					continue;
				const u32 bit = m.Read(one + 12);
				const bool used = bit < 256 && (m.Read<u8>(0x5bee98 + bit / 8) >> (bit % 8) & 1);
				add(*spot, used ? RogueMark::Transporter : RogueMark::NewTransporter);
			}

			// The doors. Their number is in front of the first one.
			const u32 doors = m.Object(map.planet + 0x120);
			for (u32 i = 0; doors && i < std::min(m.Read(doors - 12), 64u); i++)
			{
				const u32 door = doors + i * 16;
				const std::optional<Spot> spot = OnMap(m, map, door);
				if (m.Read(door + 12) == map.part && spot && IsExplored(m, map, *spot))
					add(*spot, RogueMark::Door);
			}
		}

		/// The name of the place, or nothing when a character is not a plain one.
		void ReadPlaceName(const Memory& m, Frame& f)
		{
			const u32 place = m.Object(GAME + 0x24);
			const u32 text = place ? m.Read(place + 12) : 0;
			if (text < 0x100000 || text > MEMORY_SIZE - 0x1000)
				return;
			std::array<s32, ROGUE_NAME_SIZE> name{};
			for (u32 i = 0; i < ROGUE_NAME_SIZE * 4; i++)
			{
				const u8 character = m.Read<u8>(text + i);
				if (!character)
					break;
				if (character < ' ' || character > '~')
					return;
				name[i / 4] |= character << (i % 4 * 8);
			}
			std::copy(name.begin(), name.end(), f.begin() + Points + ROGUE_NAME);
		}

		bool ReadRogueGalaxy(const Memory& m, Frame& f)
		{
			if (!IsInPlay(m))
				return false;

			// The party, in the game's own order. The first empty place does not end it.
			constexpr s16 characters = 9;
			u32 members = 0;
			for (u32 i = 0; i < ROGUE_PARTY; i++)
			{
				const s16 number = m.Read<s16>(GAME + 0x190 + i * 2);
				if (number == NOBODY)
					continue;
				if (number < 0 || number >= characters || !ReadCharacter(m, number, &f[Points + members * ROGUE_MEMBER_SIZE]))
					return false;
				members++;
			}
			if (!members)
				return false;
			f[Selected] = m.Read<s16>(GAME + 0x18e) + 1;
			f[InFight] = m.Read<u8>(0x4821b8) == 1;
			f[Money] = m.Read<s32>(GAME + 0x160);
			ReadPlaceName(m, f);

			f[Unexplored] = -1;
			const std::optional<Map> map = CurrentMap(m);
			const std::optional<Spot> spot = map ? OnMap(m, *map, GAME + 0xa0) : std::nullopt;
			if (!spot)
				return true;
			f[Scene] = map->number;
			f[East] = ToEast(*map, *spot);
			f[North] = ToNorth(*map, *spot);
			// The game counts from the south to the east.
			const float angle = m.Read<float>(GAME + 0xd0);
			if (std::abs(angle) < 100)
				f[Facing] = std::lround(180 - angle * 180 / std::numbers::pi_v<float>) % 360;
			f[Unexplored] = 0;
			for (u32 y = 0; y < map->height; y++)
			{
				for (u32 x = 0; x < map->width; x++)
					f[Unexplored] += HasTile(m, *map, x, y) && !IsExplored(m, *map, x, y);
			}
			ReadMarks(m, *map, f);
			return true;
		}

		/// Finds the pixels and the palette of one of the map's textures, which are in the console's usual file format for
		/// pictures (TIM2): 16 colours, row by row.
		bool FindTexture(Bytes memory, u32 object, int size, Texture& texture)
		{
			const Memory m{memory};
			const u32 pixels = m.Object(object + 0x50), palette = m.Object(object + 0x60);
			const u32 header = pixels - 0x40;
			if (!pixels || !palette || !m.Text(header, std::string_view("TIM2\x04", 5)) || m.Read<u8>(header + 0x10 + 0x13) != 4 ||
				m.Read<u16>(header + 0x10 + 0x14) != size || m.Read<u16>(header + 0x10 + 0x16) != size)
				return false;
			texture.width = texture.height = size;
			texture.pixels = pixels;
			texture.palette = palette;
			return true;
		}

		/// The marks of the game's map: a transporter, a door, a goal and others.
		bool FindMarks(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			const u32 planet = m.Object(0x4bb460), object = planet ? m.Object(planet + 0xc4) : 0;
			return object && FindTexture(memory, object, 64, texture);
		}

		// The map as it is copied: its width and height in cells and how many sheets follow, a byte each; the cells; and for
		// each sheet its palette and its pixels.
		constexpr u32 MAP_HEAD = 3;
		constexpr u32 SHEET_SIZE = 256, TILE_SIZE = 16, SHEET_PALETTE = 16 * 4, SHEET_BYTES = SHEET_PALETTE + SHEET_SIZE * SHEET_SIZE / 2;

		bool GatherMap(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const std::optional<Map> map = CurrentMap(m);
			if (!map)
				return false;
			const u32 cells = map->width * map->height;
			data.assign(MAP_HEAD + cells * CELL_SIZE, 0);
			u32 sheets = 0;
			for (u32 i = 0; i < cells; i++)
			{
				u8* cell = &data[MAP_HEAD + i * CELL_SIZE];
				*cell = NO_SHEET;
				if (!IsExplored(m, *map, i % map->width, i / map->width))
					continue;
				std::memcpy(cell, &memory[map->cells + i * CELL_SIZE], CELL_SIZE);
				sheets = std::max(sheets, *cell + 1u);
			}
			data[0] = map->width;
			data[1] = map->height;
			data[2] = sheets;
			for (u32 i = 0; i < sheets; i++)
			{
				Texture sheet = {"", 0, 0, 4, Layout::Linear, 0, 0};
				const u32 object = m.Object(map->planet + 0x84 + i * 4);
				if (!object || !FindTexture(memory, object, SHEET_SIZE, sheet) || sheet.pixels.address > MEMORY_SIZE - SHEET_BYTES)
					return false;
				const auto palette = memory.subspan(sheet.palette.address, SHEET_PALETTE);
				const auto pixels = memory.subspan(sheet.pixels.address, SHEET_BYTES - SHEET_PALETTE);
				data.insert(data.end(), palette.begin(), palette.end());
				data.insert(data.end(), pixels.begin(), pixels.end());
			}
			return true;
		}

		/// Draws the explored cells at half the size of the game's tiles. The rest stays clear.
		bool DrawMap(Bytes data, const Publish& publish)
		{
			if (data.size() < MAP_HEAD)
				return false;
			constexpr u32 size = TILE_SIZE / 2;
			const u32 width = data[0], height = data[1], sheets = data[2], head = MAP_HEAD + width * height * CELL_SIZE;
			if (!width || !height || data.size() != head + sheets * SHEET_BYTES)
				return false;
			std::vector<u32> picture(width * size * height * size);
			for (u32 i = 0; i < width * height; i++)
			{
				const u8* cell = &data[MAP_HEAD + i * CELL_SIZE];
				if (cell[0] >= sheets)
					continue;
				const u8* sheet = &data[head + cell[0] * SHEET_BYTES];
				const u32 left = cell[1] % 16 * TILE_SIZE, top = cell[1] / 16 * TILE_SIZE;
				const auto colour = [&](u32 x, u32 y) {
					// Each turn is a quarter counter-clockwise, so what lands here was a quarter further on.
					for (u32 turn = 0; turn < cell[2] % 4u; turn++)
						y = std::exchange(x, TILE_SIZE - 1 - y);
					const u32 at = (top + y) * SHEET_SIZE + left + x;
					return Word(sheet + (sheet[SHEET_PALETTE + at / 2] >> (at % 2 * 4) & 15) * 4);
				};
				for (u32 y = 0; y < size; y++)
				{
					for (u32 x = 0; x < size; x++)
					{
						// Four pixels make one. Each counts by how opaque it is; the game's full is 128.
						u32 sum[4] = {};
						for (u32 k = 0; k < 4; k++)
						{
							const u32 c = colour(x * 2 + k % 2, y * 2 + k / 2), alpha = c >> 24;
							for (u32 channel = 0; channel < 3; channel++)
								sum[channel] += (c >> channel * 8 & 255) * alpha;
							sum[3] += alpha;
						}
						if (!sum[3])
							continue;
						const u32 alpha = std::min(255u, sum[3] / 2);
						picture[(i / width * size + y) * width * size + i % width * size + x] =
							alpha << 24 | sum[0] / sum[3] << 16 | sum[1] / sum[3] << 8 | sum[2] / sum[3];
					}
				}
			}
			return publish("map", width * size, height * size, -1, picture);
		}

		constexpr Drawing MAP = {GatherMap, DrawMap};

		std::vector<Switch> RogueGalaxySwitches(const Memory& m)
		{
			std::vector<Switch> switches;
			const u32 kept = CurrentMap(m) ? 0 : Bit(Item::Other);
			constexpr float far_away = 2000; // the screen is 448 high

			// The height of the small map. The game writes it when the large one opens, and again when that closes.
			if (const u32 planet = m.Object(0x4bb460))
			{
				constexpr u32 height = 302;
				const Switch map[] = {{Bit(Item::Map) | kept, planet + 0x10c, 0xffff0000, static_cast<u32>(far_away) << 16, height << 16}};
				switches = FixedSwitches(m, map);
			}

			// The step that draws the compass. The lowest flag of a step says whether it runs. For a menu or a film the game moves
			// the flags up by one, and afterwards down again, and turns the lowest one on. They are the same as those of the step
			// that turns the compass, so all of them can go and come back at any time.
			constexpr u32 drawing = 0x4d8820, turning = 0x4d8350;
			const u32 name = m.Object(drawing), other_name = m.Object(turning);
			if (name && m.Text(name, "Draw Compass") && other_name && m.Text(other_name, "Step Compass"))
			{
				const u32 flags = m.Read<u16>(turning + 12);
				const bool gone = flags && !m.Read<u16>(drawing + 12);
				switches.push_back({Bit(Item::Compass) | kept, drawing + 12, 0xffff, 0, flags, gone});
			}

			// The display of a fight has a list of parts, which start with their number and their group. The boxes of the party
			// slide in from the side, and nothing but this changes their height: where they are and where they come to rest.
			if (!m.Object(0x527020))
				return switches; // it is not loaded, and there is something else in its place
			struct Part
			{
				u32 address, kind;
				float height;
			};
			constexpr Part parts[] = {{0x6a833c, 0x10002, 376}, // the line behind the boxes
				{0x6a83d0, 0x10003, 367}, {0x6a8464, 0x10004, 367}, {0x6a84f8, 0x10005, 367}, // the action gauges
				{0x6a858c, 6, 380}, {0x6a8998, 13, 380}, {0x6a8da4, 20, 380}};
			std::vector<Switch> boxes;
			for (const Part& part : parts)
			{
				if (m.Read(part.address) != part.kind)
					return switches;
				for (const u32 height : {0x18u, 0x64u})
					boxes.push_back({Bit(Item::Party), part.address + height, ~0u, std::bit_cast<u32>(far_away), std::bit_cast<u32>(part.height)});
			}
			boxes = FixedSwitches(m, boxes);
			switches.insert(switches.end(), boxes.begin(), boxes.end());
			return switches;
		}

		constexpr Texture ROGUE_GALAXY_TEXTURES[] = {
			{.name = "map", .width = 0, .height = 0, .depth = 0, .layout = Layout::Linear, .pixels = 0, .palette = 0, .drawing = &MAP},
			{"faces", 256, 128, 8, Layout::Upload, 0x993690, 0x99b690, 0xc14d3bff},
			{.name = "symbols", .width = 0, .height = 0, .depth = 4, .layout = Layout::Linear, .pixels = 0, .palette = 0, .find = FindMarks},
		};
	} // namespace

	constexpr Panel ROGUE_GALAXY_PANEL = {
		.read = ReadRogueGalaxy,
		.memory = ROGUE_GALAXY_TEXTURES,
		.switches = RogueGalaxySwitches,
	};
} // namespace GamePanels

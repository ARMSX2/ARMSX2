// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Okami, the US disc. The program is one piece that is always loaded, so all of its data is at fixed addresses. What the
// player can look up in the game's menus is read the way the menus find it.

#include "GamePanels/OkamiFrame.h"
#include "panels/Okami/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string>

namespace GamePanels
{
	namespace
	{
		// ---- The game as a whole ----

		constexpr u32 ROOM = 0x67e738, ROOM_BEFORE = 0x67e740, PLAYER = 0x67e7a8;
		/// The rooms with these numbers are the title and what belongs to it.
		constexpr u32 TITLE_ROOMS = 0xc;

		/// Three words of the game that say what it is busy with. While one of these bits is set it shows no gauges. MENU and
		/// OPTIONS are not among them here: then only one of its menus covers them.
		constexpr u32 BUSY_1 = 0x67e78c, BUSY_2 = 0x67e790, BUSY_3 = 0x67e794, MENU = 0x08000000, OPTIONS = 0x00080000;
		constexpr u32 BUSY_BITS_1 = 0x7a227040 & ~MENU, BUSY_BITS_2 = 0x44080000 & ~OPTIONS, BUSY_BITS_3 = 0x00080010;
		/// And from the way out of a room until the next one is there: LEAVES in the first of them, then LOADS in the second.
		constexpr u32 LEAVES = 0x8000, LOADS = 0x1000;
		/// The results of a fight, which come over the display.
		constexpr u32 RESULTS = 0x200;

		/// The object of the display, and where the program keeps it.
		constexpr u32 COCKPIT_POINTER = 0x408318, COCKPIT = 0x4abb90;

		/// The file with everything that the game needs in every room, which starts with the number of its parts and the places
		/// of these.
		constexpr u32 CORE_POINTER = 0x67e4f4;
		constexpr u32 CORE_MARKS = 0x788a0, CORE_MOVED = 0x78a90, CORE_PLACES = 0x78cd0;

		template <size_t N>
		bool OneOf(const u32 (&rooms)[N], u32 room)
		{
			return std::ranges::find(rooms, room) != std::end(rooms);
		}

		// ---- What is saved ----

		constexpr u32 SAVE_POINTER = 0x4aced0, SAVE = 0x4acee0;
		constexpr u32 INK = 8, INK_MOST = 0xc, MONEY = 0x10, STOCK = 0x60, IN_USE = 0x2e8, EVENTS = 0x35c, MARKS_ON = 0xe44;
		constexpr u32 STRAY_BEAD = 0xcc, FANG = 0x1f;
		constexpr s32 BEADS = 100, BEADS_LISTED = 99; // the game's list has no place for the last one before it is found

		constexpr u32 STATUS = 0x683270, LIFE = 0, LIFE_MOST = 2, POUCH = 4, POUCH_MOST = 6, PRAISE = 0xa, FIRST_WEAPON = 0x18, SECOND_WEAPON = 0x19;
		constexpr u32 WEAPONS = 15, KIND = 5;

		/// Flags are in words, the highest bit first.
		bool Flag(const Memory& m, u32 words, u32 number)
		{
			return m.Read(words + (number / 32) * 4) & (0x80000000u >> (number & 31));
		}

		/// The number of an event has the group in its upper half. In tables NO_EVENT stands for one that never comes.
		constexpr u32 NO_EVENT = 0xffffffff;
		bool Happened(const Memory& m, u32 event)
		{
			constexpr u32 GROUP_SIZE = 32;
			return event != NO_EVENT && Flag(m, SAVE + EVENTS + (event >> 16) * GROUP_SIZE, event & 0xffff);
		}

		/// The techniques of the brush that the player has, in the order of the game's own list of them: which bit each has.
		constexpr u32 TECHNIQUES = 0x4f22a8, CATWALK = 30, SUNRISE = 4, SUNRISE_GONE = 2;
		constexpr u8 TECHNIQUE_BITS[] = {16, 30, 8, 23, 1, 22, 12, 25, 4, 5, 19, 13, 18, 6, 10};
		static_assert(std::size(TECHNIQUE_BITS) == OKAMI_TECHNIQUES);

		void ReadTechniques(const Memory& m, OkamiFrame panel)
		{
			const u64 has = m.Read<u64>(TECHNIQUES);
			for (u32 i = 0; i < OkamiFrame::TECHNIQUES; i++)
			{
				// In one part of the story the sun does not come any more, and the menu leaves it out.
				if (has >> TECHNIQUE_BITS[i] & 1 && !(i == SUNRISE && Happened(m, SUNRISE_GONE)))
					panel.setLearned(i, true);
			}
		}

		// ---- Which map it is ----

		struct MapFile
		{
			u16 room;
			u8 number; // of the floor in a dungeon, and otherwise of the part of a place that has several maps
			Extent extent;
		};

		constexpr MapFile MAPS[] = {
			{0x100, 0, {802057, 263408, 0xab36e217}}, {0x101, 0, {803592, 263376, 0x043b2e88}},
			{0x102, 0, {805076, 263632, 0xa2f7056b}}, {0x103, 0, {807503, 263408, 0xf2bd78f7}},
			{0x104, 0, {809444, 383872, 0x39175bf6}}, {0x104, 1, {809632, 282448, 0x0e3f1f02}},
			{0x104, 2, {809770, 328672, 0x42d5f20a}}, {0x104, 3, {809931, 16880, 0xc52fa253}},
			{0x105, 0, {811494, 263456, 0x67f010ad}}, {0x107, 0, {814292, 16864, 0x88e271f7}},
			{0x107, 1, {814301, 125728, 0x8a311a6e}}, {0x107, 2, {814363, 16864, 0x50e837f5}},
			{0x107, 3, {814372, 66016, 0x7647cfec}}, {0x108, 0, {816109, 263616, 0x819556a8}},
			{0x108, 1, {816238, 263616, 0x861313ab}}, {0x108, 2, {816367, 263616, 0x50fd67f5}},
			{0x109, 0, {818466, 263680, 0x3f9c0779}}, {0x10e, 0, {821713, 263408, 0x438489d0}},
			{0x110, 0, {823179, 47104, 0xda643bf4}}, {0x110, 1, {823202, 70464, 0x7f48819b}},
			{0x110, 2, {823237, 387888, 0xe2221df5}}, {0x110, 3, {823427, 50384, 0x89318571}},
			{0x110, 4, {823452, 186784, 0x3449d222}}, {0x110, 5, {823544, 87248, 0xd8885ffd}},
			{0x110, 6, {823587, 328512, 0x1a843d64}}, {0x112, 0, {826789, 263632, 0x3f4dee37}},
			{0x122, 0, {838193, 263456, 0x953521b6}}, {0x200, 0, {840477, 263808, 0x8780dd23}},
			{0x201, 0, {842167, 263760, 0x8de8a486}}, {0x203, 0, {845316, 263648, 0x22fa97c2}},
			{0x204, 0, {846990, 263376, 0x763842e5}}, {0x205, 0, {848600, 263408, 0x6912a731}},
			{0x206, 0, {849965, 263440, 0x512df6e7}}, {0x207, 0, {851952, 4624, 0x07e023fe}},
			{0x207, 1, {851955, 9248, 0x1a9962c8}}, {0x207, 2, {851960, 99872, 0xf2a4299f}},
			{0x207, 3, {852009, 281136, 0x541ab6a2}}, {0x207, 4, {852147, 66064, 0x8a04a066}},
			{0x208, 0, {853584, 66000, 0xbbe9cafa}}, {0x208, 1, {853617, 91952, 0x9bcc5b83}},
			{0x208, 2, {853662, 148496, 0x8ebdfeff}}, {0x208, 3, {853735, 66000, 0xeebf2c77}},
			{0x208, 4, {853768, 228480, 0x8395c183}}, {0x208, 5, {853880, 197984, 0xb206dd13}},
			{0x208, 6, {853977, 33696, 0x3eb4082f}}, {0x208, 7, {853994, 87392, 0x14ad3366}},
			{0x208, 8, {854037, 82848, 0xe1b81f7c}}, {0x208, 9, {854078, 66000, 0x34ac3598}},
			{0x20a, 0, {857034, 263376, 0xb2a79398}}, {0x20d, 0, {859617, 263472, 0xcec7cdee}},
			{0x301, 0, {863696, 263664, 0x22899eb0}}, {0x302, 0, {864980, 263536, 0x5328d90b}},
			{0x303, 0, {867098, 99584, 0x5d1a310e}}, {0x303, 1, {867147, 4528, 0xbdf144e8}},
			{0x303, 2, {867150, 25856, 0x1a270869}}, {0x303, 3, {867163, 128336, 0x6c64f5ba}},
			{0x303, 4, {867226, 16816, 0x0f53cf1f}}, {0x303, 5, {867235, 94544, 0x0ab86a6e}},
			{0x303, 6, {867282, 21344, 0x70682762}}, {0x305, 0, {869612, 263632, 0x67a63f82}},
			{0x306, 0, {871302, 263408, 0xacb96bdc}}, {0x307, 0, {872900, 263552, 0x07941068}},
			{0x308, 0, {873596, 263376, 0x64de4dd4}}, {0x309, 0, {874487, 263376, 0x38ff8527}},
			{0x30a, 0, {875236, 263376, 0x0f9ffa19}}, {0x30b, 0, {876258, 263376, 0x6bf8bef5}},
			{0x30c, 0, {876703, 263376, 0x0ad32607}}, {0x312, 0, {881964, 263376, 0xeecce9e9}},
			{0x313, 0, {882711, 263376, 0x379088ff}}, {0xf01, 0, {897208, 263616, 0x6209e260}},
			{0xf02, 0, {899500, 263840, 0xffc5496d}}, {0xf03, 0, {900967, 263456, 0xa93c3d98}},
			{0xf03, 1, {901096, 263456, 0xd3b43fe8}}, {0xf04, 0, {903101, 263616, 0x5e2ae8c4}},
			{0xf04, 1, {903230, 263616, 0xc6eb6c27}}, {0xf06, 0, {904889, 263440, 0x7aac2f10}},
			{0xf07, 0, {906544, 263488, 0x1cc49c9e}}, {0xf08, 0, {908278, 263584, 0xc5a11c21}},
			{0xf09, 0, {910325, 263408, 0xf96af427}}, {0xf0a, 0, {912714, 263696, 0x144b1c36}},
			{0xf0c, 0, {915028, 263712, 0x133746ab}}, {0xf0c, 1, {915157, 263712, 0x1e1dfbac}},
			{0xf0c, 2, {915286, 263712, 0xd61416cf}}, {0xf11, 0, {918619, 263504, 0x2406cde9}},
			{0xf12, 0, {920912, 263840, 0x12f16637}}, {0xf13, 0, {922704, 263616, 0x01e52e69}},
			{0xf13, 1, {922833, 263616, 0x18dc9c5d}}, {0xf20, 0, {923715, 263424, 0x7e9f75fc}},
			{0xf21, 0, {925077, 263408, 0xaddf9ea3}}, {0xf50, 0, {925206, 263712, 0xa6f9d5e8}},
			{0xf50, 1, {925335, 263712, 0x66ec19e7}}, {0xf50, 2, {925464, 263712, 0x4c88e2b6}}};

		constexpr u32 DUNGEONS = 0x47eff0, DUNGEON_COUNT = 16, DUNGEON_FIRST = 3;
		constexpr u32 LAIRS = 0x47f030, LAIR_COUNT = 10, LAIR_SIZE = 8; // rooms of a dungeon with a number of their own
		constexpr u32 PLACES = 0x47f1a8, PLACE_COUNT = 64, PLACE_SIZE = 10;
		constexpr u32 INNER_ROOMS = 0x47f590, INNER_COUNT = 17; // rooms that are on the map of the place around them

		/// The part of the room that the player is in, or 0. It has the floor and the numbers of its part of the map.
		constexpr u32 PARTS = 0x5495b0, PART_FIRST = 0x64, PART_POINTER = PARTS + 0x80, PART_FLOOR = 0x5c, PART_NUMBER = 0x5e;

		/// All parts of the room. The game keeps them in a list with all others that something happens in: a word is the next one
		/// with its highest bit set, or where the list goes on.
		struct Parts
		{
			std::array<u32, 64> at{};
			u32 count = 0;
		};

		Parts PartsOf(const Memory& m)
		{
			constexpr u32 IS_ENTRY = 0x80000000, MOST = 512, KIND = 0x35, IS_PART = 11;
			Parts parts;
			u32 at = PARTS + PART_FIRST;
			for (u32 i = 0; i < MOST && parts.count < parts.at.size(); i++)
			{
				// The word at the end is no place, and nothing is read there.
				const u32 next = m.Read(at);
				at = next & ~IS_ENTRY;
				if (!at)
					break;
				if (next & IS_ENTRY && m.Read<u8>(at + KIND) == IS_PART)
					parts.at[parts.count++] = at;
			}
			return parts;
		}

		/// The part of the room that a place is in, or 0.
		u32 PartAt(const Memory& m, const Parts& parts, float x, float y, float z)
		{
			constexpr u32 SHAPE = 5, FOUR_CORNERS = 1, ROUND = 2;
			constexpr u32 BOTTOM = 8, HEIGHT = 0xc, RADIUS = 0x10, CORNERS = 0x14; // or the middle
			for (u32 i = 0; i < parts.count; i++)
			{
				const u32 at = parts.at[i], shape = m.Read<u8>(at + SHAPE);
				const float bottom = m.Read<float>(at + BOTTOM);
				if (!(y >= bottom && y <= bottom + m.Read<float>(at + HEIGHT)))
					continue;
				if (shape == ROUND)
				{
					const float right = x - m.Read<float>(at + CORNERS), down = z - m.Read<float>(at + CORNERS + 4), radius = m.Read<float>(at + RADIUS);
					if (right * right + down * down < radius * radius)
						return at;
				}
				if (shape != FOUR_CORNERS)
					continue;
				// Inside it is on the same side of all four edges.
				u32 left = 0, right = 0;
				for (u32 corner = 0; corner < 4; corner++)
				{
					const u32 from = at + CORNERS + corner * 8, to = at + CORNERS + (corner + 1) % 4 * 8;
					const float ax = m.Read<float>(from), az = m.Read<float>(from + 4), bx = m.Read<float>(to), bz = m.Read<float>(to + 4);
					const float side = (bx - ax) * (z - az) - (bz - az) * (x - ax);
					left += side >= 0;
					right += side <= 0;
				}
				if (left == 4 || right == 4)
					return at;
			}
			return 0;
		}

		constexpr u32 GATE = 0x20d, GATE_INSIDE = 0x16, FAWN = 0x10a, DOJO = 0x10c, PALACE = 0x200;
		constexpr u32 DOJO_DOORS[] = {0xf02, 0xf0a, 0xf12}; // the dojo has a door in each of these places
		constexpr u32 WILD_1 = 0x116, WILD_2 = 0x117, WILD_3 = 0x11a, RYOSHIMA_NORTH = 0xf0c, KAMUI = 0xf13, WATERS = 0xf50;
		constexpr u32 AGATA = 0xf04, AGATA_CURSED = 0xf03, AGATA_HEALED = 0x480003;
		constexpr u32 KAMUI_CHANGED = 0x4f0005;

		struct Where
		{
			u32 room = 0; // of the map
			u32 number = 0;
			bool dungeon = false;
		};

		u32 EntryOf(const Memory& m, u32 table, u32 count, u32 size, u32 room)
		{
			for (u32 i = 0; i < count; i++)
			{
				if (m.Read<u16>(table + i * size) == room)
					return table + i * size;
			}
			return 0;
		}

		Where MapOf(const Memory& m, u32 room, u32 part)
		{
			const u32 number = part ? m.Read<u16>(part + PART_NUMBER) : 0;
			const u32 dungeon = EntryOf(m, DUNGEONS, DUNGEON_COUNT, 4, room);
			if (dungeon && (room != GATE || number == GATE_INSIDE))
			{
				const u32 lair = EntryOf(m, LAIRS, LAIR_COUNT, LAIR_SIZE, room), map = lair ? m.Read<u16>(lair + 2) : room;
				const u32 entry = EntryOf(m, DUNGEONS, DUNGEON_COUNT, 4, map);
				// There is no floor with the number 0.
				const s32 floor = part ? m.Read<s16>(part + PART_FLOOR) : 0, from_ground = floor < 0 ? floor + 1 : floor;
				const s32 first = m.Read<s8>(entry + DUNGEON_FIRST);
				return {map, static_cast<u32>(std::max(from_ground - first, 0)), true};
			}
			if (room == FAWN)
				return {Happened(m, AGATA_HEALED) ? AGATA : AGATA_CURSED, 0};
			if (room == DOJO)
			{
				const u32 before = m.Read<u16>(ROOM_BEFORE);
				return {OneOf(DOJO_DOORS, before) ? before : 0, 0};
			}
			// Off the coast in the north one swims, and some rooms are out at sea too. The map of the sea shows what has come
			// up there in the story.
			if ((room == RYOSHIMA_NORTH && !part) || room == WILD_1 || room == WILD_2 || room == WILD_3)
			{
				constexpr u32 ISLAND_GONE = 0x280001, ISLAND = 0x210007, WHIRLPOOL = 0x4d002d;
				return {WATERS, Happened(m, ISLAND_GONE) ? 1u : Happened(m, ISLAND) ? 2u : Happened(m, WHIRLPOOL) ? 1u : 0u};
			}
			if (room == KAMUI)
				return {KAMUI, Happened(m, KAMUI_CHANGED) ? 1u : number};
			if (EntryOf(m, INNER_ROOMS, INNER_COUNT, 2, room))
				return {m.Read<u16>(EntryOf(m, PLACES, PLACE_COUNT, PLACE_SIZE, room) + 2), 0};
			return {room, room == PALACE ? 0 : number};
		}

		s32 SceneOf(const Where& where)
		{
			const auto map = std::ranges::find_if(MAPS, [&](const MapFile& file) { return file.room == where.room && file.number == where.number; });
			return map == std::end(MAPS) ? 0 : static_cast<s32>(map - std::begin(MAPS)) + 1;
		}

		// ---- Where the wolf is on it ----

		constexpr u32 MENUS_POINTER = 0x410d14, OUTSIDE = 0x40, FACING = 0xa4;

		/// In a room that is not on its map the game has a place for the wolf there, most of them as numbers in a part of its program.
		struct Door
		{
			u16 room, before; // the room before this one, or 0 when it makes no difference
			u32 x, z; // the instructions with these, or the vector for x
		};
		constexpr Door DOORS[] = {
			{0x10a, 0, 0x24f7c4, 0x24f7e0}, {0x10c, 0xf02, 0x24f70c, 0x24f724}, {0x10c, 0xf0a, 0x24f748, 0x24f75c},
			{0x10c, 0xf12, 0x24f788, 0x24f79c}, {0x113, 0, 0x24f84c, 0x24f864}, {0x114, 0, 0x24f808, 0x24f824},
			{0x115, 0, 0x24fa30, 0x24fa48}, {0x116, 0, 0x24f8ec, 0x24f904}, {0x117, 0, 0x24f92c, 0x24f944},
			{0x119, 0, 0x24fa70, 0x24fa88}, {0x11a, 0, 0x24f9f0, 0x24fa08}, {0x11b, 0, 0x24fab0, 0x24fac4},
			{0x11c, 0, 0x24f9ac, 0x24f9c8}, {0x11d, 0, 0x24f96c, 0x24f984}, {0x20c, 0, 0x24f88c, 0x24f8a4},
			{0x30d, 0, 0x24faec, 0x24fb00}, {0x202, 0, 0x553c20, 0}, {0x310, 0, 0x553cb0, 0}, {0x311, 0, 0x553cb0, 0},
		};

		/// The number that the program puts together with one or two instructions.
		float NumberIn(const Memory& m, u32 at)
		{
			constexpr u32 UPPER = 0x3c01, LOWER = 0x3421;
			const u32 first = m.Read(at), second = m.Read(at + 4);
			return first >> 16 != UPPER ? 0 : std::bit_cast<float>(first << 16 | (second >> 16 == LOWER ? second & 0xffff : 0));
		}

		struct Spot
		{
			float x = 0, z = 0, turn = 0;
			bool there = true; // whether the wolf has a place on the map
		};

		constexpr u32 SEA_PALACE = 0x203;

		Spot SpotOf(const Memory& m, u32 room, u32 part)
		{
			const u32 menus = m.Object(MENUS_POINTER);
			if (!menus)
				return {.there = false};
			Spot spot{m.Read<float>(menus + OUTSIDE), m.Read<float>(menus + OUTSIDE + 8), -m.Read<float>(m.Object(PLAYER) + FACING)};
			const u32 before = m.Read<u16>(ROOM_BEFORE), number = part ? m.Read<u16>(part + PART_NUMBER) : 0;
			for (const Door& door : DOORS)
			{
				if (door.room != room || (door.before && door.before != before))
					continue;
				return door.z ? Spot{NumberIn(m, door.x), NumberIn(m, door.z)} : Spot{m.Read<float>(door.x), m.Read<float>(door.x + 8)};
			}
			// Some places have parts that are not on the map at all.
			constexpr u32 COURT = 0x553c30, SEA_GARDEN = 0x553c40;
			if (part && room == SEA_PALACE)
				return {m.Read<float>(SEA_GARDEN), m.Read<float>(SEA_GARDEN + 8)};
			if (part && number == 1 && room == PALACE)
				return {m.Read<float>(COURT), m.Read<float>(COURT + 8)};
			constexpr u32 WITH_CAVES[] = {PALACE, 0xf07, 0xf08, 0xf11, 0xf12};
			spot.there = !(part && !number && OneOf(WITH_CAVES, room));
			return spot;
		}

		/// Some parts of a dungeon lie elsewhere in the world than on its map.
		void Move(const Memory& m, u32 moved, u32 room, u32 number, Spot& spot)
		{
			constexpr u32 FIRST = 0x10, SIZE = 0x14, MOST = 64, UNSCALED = 0x190303;
			const u32 count = std::min(m.Read(moved + 4), MOST);
			for (u32 i = 0; i < count; i++)
			{
				const u32 entry = moved + FIRST + i * SIZE;
				if (m.Read<u16>(entry) != room || m.Read<u16>(entry + 2) != number)
					continue;
				const float scale = m.Read(entry) == UNSCALED ? 1 : m.Read<float>(entry + 0xc);
				const float turn = m.Read<float>(entry + 0x10) * std::numbers::pi_v<float> / 180;
				const float x = (spot.x - m.Read<s16>(entry + 4)) * scale, z = (spot.z - m.Read<s16>(entry + 6)) * scale;
				spot.x = x * std::cos(turn) - z * std::sin(turn) + m.Read<s16>(entry + 8);
				spot.z = x * std::sin(turn) + z * std::cos(turn) + m.Read<s16>(entry + 10);
				spot.turn += turn;
			}
		}

		// ---- What the map shows ----

		constexpr u32 VISITS = 0x416a20, VISIT_SIZE = 0x1c, VISITED = 0x539900, VISITED_SIZE = 0xe4, VISITED_FLAG = 0x98, VISIT_COUNT = 87;

		bool IsVisited(const Memory& m, s32 number)
		{
			return number >= 0 && m.Read(VISITED + number * VISITED_SIZE + VISITED_FLAG) & 1;
		}

		bool WasIn(const Memory& m, u32 room)
		{
			const u32 entry = EntryOf(m, VISITS, VISIT_COUNT, VISIT_SIZE, room);
			return entry && IsVisited(m, m.Read<s16>(entry + 2));
		}

		/// The game turns its marks on and off by this table whenever its map opens, and keeps what it found out then.
		u32 MarksOn(const Memory& m)
		{
			constexpr u32 TABLE = 0x471b78, ROWS = 34, ROW_SIZE = 12;
			u32 on = m.Read(SAVE + MARKS_ON);
			for (const u32 event : {4u, 8u})
			{
				for (u32 row = 0; row < ROWS; row++)
				{
					const u32 bit = 0x80000000u >> (m.Read(TABLE + row * ROW_SIZE) & 31);
					if (Happened(m, m.Read(TABLE + row * ROW_SIZE + event)))
						on = event == 4 ? on | bit : on & ~bit;
				}
			}
			return on;
		}

		void AddMark(Frame& f, OkamiMark kind, float x, float z)
		{
			OkamiFrame panel{f};
			constexpr float REACH = OKAMI_MARK_UNIT * 0x1fff;
			if (panel.nearby() >= OkamiFrame::MARKS || !(std::abs(x) < REACH && std::abs(z) < REACH))
				return;
			const u32 i = panel.nearby()++;
			panel.setMarkKind(i, static_cast<s32>(kind));
			panel.setMarkX(i, std::lround(x / OKAMI_MARK_UNIT));
			panel.setMarkZ(i, std::lround(z / OKAMI_MARK_UNIT));
		}

		/// Which parts of the dungeon the wolf has been in, as flags. A part of the room has the number of its flag at PART_SEEN.
		constexpr u32 SEEN_POINTER = 0x539818, SEEN = 0xd4, SEEN_PARTS = 64, PART_SEEN = 0x60;

		/// Whether the room has several maps, one for each of some of its parts.
		bool HasMapsForParts(const Where& where, u32 room)
		{
			constexpr u32 WITH_PARTS[] = {0x108, AGATA_CURSED, AGATA};
			return where.dungeon || OneOf(WITH_PARTS, room);
		}

		/// Puts a mark where the map shows its place, if this map does.
		void PutMark(const Memory& m, u32 core, const Parts& parts, const Where& where, u32 room, OkamiMark kind, Spot spot, float y, Frame& f)
		{
			OkamiFrame panel{f};
			if (HasMapsForParts(where, room))
			{
				const u32 part = PartAt(m, parts, spot.x, y, spot.z);
				const Where there = MapOf(m, room, part);
				if (!part || there.room != where.room || there.number != where.number)
					return;
				const bool goal = kind == OkamiMark::Goal || kind == OkamiMark::Done;
				if (where.dungeon && !goal && !panel.roomsShown() && !Flag(m, m.Object(SEEN_POINTER) + SEEN, m.Read<u16>(part + PART_SEEN) % SEEN_PARTS))
					return;
				if (where.dungeon)
					Move(m, core + CORE_MOVED, where.room, m.Read<u16>(part + PART_NUMBER), spot);
			}
			AddMark(f, kind, spot.x, spot.z);
		}

		void ReadMarks(const Memory& m, u32 core, const Parts& parts, const Where& where, u32 room, Frame& f)
		{
			// Where to go. One of the marks says that all the others are done.
			constexpr u32 ALL_DONE = 26, GOALS_MOST = 32, GOAL_SIZE = 16;
			const u32 on = MarksOn(m), goals = core + CORE_MARKS;
			const bool done = on & (0x80000000u >> ALL_DONE);
			for (u32 i = 0, count = std::min(m.Read(goals + 4), GOALS_MOST); i < count; i++)
			{
				const u32 goal = goals + 0x10 + i * GOAL_SIZE;
				if (on & (0x80000000u >> i) && m.Read<u16>(goal) == where.room)
				{
					const Spot spot{static_cast<float>(m.Read<s16>(goal + 2)), static_cast<float>(m.Read<s16>(goal + 6))};
					PutMark(m, core, parts, where, room, done && i != ALL_DONE ? OkamiMark::Done : OkamiMark::Goal, spot, m.Read<s16>(goal + 4), f);
				}
			}
			// The game shows the rest only on the map of a place that the wolf is outside in and has been to.
			constexpr u32 PLACES_MOST = 128, ONE_SIZE = 0x14, WARPS = 0x412538, WARP_SIZE = 0x20, WARP_EVENT = 0x1c, WARP_LEARNT = 0xa0024;
			constexpr float UNDERNEATH = -8000;
			constexpr u32 INSIDE[] = {DOJO, 0x20c, 0x30d};
			const u32 here = where.dungeon ? room : where.room;
			if (OneOf(INSIDE, room) || (!where.dungeon && !WasIn(m, here)))
				return;
			const u32 places = core + CORE_PLACES;
			for (u32 i = 0, count = std::min(m.Read(places + 4), PLACES_MOST); i < count; i++)
			{
				const u32 place = places + 0x10 + i * ONE_SIZE, kind = m.Read<u8>(place + 2);
				const float y = m.Read<float>(place + 0xc);
				if (m.Read<u16>(place) != here || !(y >= UNDERNEATH || where.dungeon))
					continue;
				constexpr OkamiMark KINDS[] = {OkamiMark::Mirror, OkamiMark::GreatMirror, OkamiMark::Spring, OkamiMark::Cat};
				if (kind >= std::size(KINDS) || (kind == 3 && !(m.Read<u64>(TECHNIQUES) >> CATWALK & 1)))
					continue;
				if (kind == 2 && !(Happened(m, WARP_LEARNT) && Happened(m, m.Read(WARPS + m.Read<u8>(place + 3) * WARP_SIZE + WARP_EVENT))))
					continue;
				PutMark(m, core, parts, where, room, KINDS[kind], {m.Read<float>(place + 8), m.Read<float>(place + 0x10)}, y, f);
			}
		}

		/// The doors of a dungeon that are locked. The room has a list of its doors, and what is saved has a flag for each.
		void ReadLocks(const Memory& m, u32 core, const Parts& parts, const Where& where, u32 room, Frame& f)
		{
			constexpr u32 DOORS_POINTER = 0x537128, DOORS_MOST = 64, DOOR_SIZE = 0x20, WITH_LOCK = 0x103, LOCK = 0x10, LOCKED = 0xe64;
			const u32 doors = m.Object(DOORS_POINTER);
			const u32 count = doors ? std::min(m.Read(doors), DOORS_MOST) : 0;
			for (u32 i = 0; i < count; i++)
			{
				const u32 door = doors + 4 + i * DOOR_SIZE;
				if (m.Read<u16>(door) != WITH_LOCK || !Flag(m, SAVE + LOCKED, m.Read<u8>(door + LOCK)))
					continue;
				const auto number = [&](u32 at) { return static_cast<float>(m.Read<s16>(door + at)); };
				PutMark(m, core, parts, where, room, OkamiMark::Lock, {number(0xa), number(0xe)}, number(0xc), f);
			}
		}

		/// The item that shows all of a dungeon on its map.
		constexpr std::array<u16, 2> DUNGEON_MAPS[] = {{0x104, 0xf8}, {0x107, 0xfd}, {0x110, 0xf9}, {0x207, 0xfa}, {0x208, 0xfb}, {0x303, 0xfc}};

		void ReadDungeon(const Memory& m, const Where& where, u32 part, Frame& f)
		{
			OkamiFrame panel{f};
			for (const auto& [room, item] : DUNGEON_MAPS)
			{
				if (room == where.room)
					panel.roomsShown() = m.Read<s16>(SAVE + STOCK + item * 2) > 0;
			}
			if (const u32 seen = m.Object(SEEN_POINTER))
			{
				// Bit 0 is the first part of the dungeon here.
				for (u32 i = 0; i < SEEN_PARTS; i++)
				{
					if (Flag(m, seen + SEEN, i))
						panel.setSeen(i, true);
				}
			}
			panel.room() = part ? m.Read<u16>(part + PART_NUMBER) : -1;
		}

		// ---- The rest ----

		/// The name of a place: its number among the texts from the first of them on.
		struct Named
		{
			u16 room;
			u8 name;
		};
		constexpr Named NAMES[] = {
			{0x100, 1}, {0x101, 2}, {0x102, 1}, {0x103, 4}, {0x104, 16}, {0x105, 22}, {0x107, 23}, {0x108, 20}, {0x109, 21},
			{0x10a, 12}, {0x10c, 9}, {0x10e, 49}, {0x110, 24}, {0x111, 24}, {0x112, 1}, {0x122, 0}, {0x200, 30}, {0x201, 27},
			{0x203, 35}, {0x204, 36}, {0x205, 26}, {0x206, 56}, {0x207, 56}, {0x208, 52}, {0x20a, 34}, {0x20b, 0}, {0x20d, 50},
			{0x20e, 51}, {0x20f, 52}, {0x301, 38}, {0x302, 44}, {0x303, 47}, {0x305, 40}, {0x306, 46}, {0x307, 48}, {0x310, 39},
			{0x311, 41}, {0x313, 55}, {0xf01, 3}, {0xf02, 3}, {0xf03, 7}, {0xf04, 7}, {0xf06, 6}, {0xf07, 17}, {0xf08, 17},
			{0xf09, 25}, {0xf0a, 25}, {0xf0c, 29}, {0xf11, 37}, {0xf12, 37}, {0xf13, 53}, {0xf20, 43}, {0xf21, 45}};

		static_assert(std::size(NAMES) <= 64);

		/// Which of the places with a name the wolf has been to, for the names on the map. Both lists are in the order of the rooms.
		void ReadVisits(const Memory& m, Frame& f)
		{
			OkamiFrame panel{f};
			for (u32 i = 0, name = 0; i < VISIT_COUNT; i++)
			{
				const u32 room = m.Read<u16>(VISITS + i * VISIT_SIZE);
				while (name < std::size(NAMES) && NAMES[name].room < room)
					name++;
				if (name == std::size(NAMES))
					break;
				if (NAMES[name].room == room && IsVisited(m, m.Read<s16>(VISITS + i * VISIT_SIZE + 2)))
					panel.setVisited(name, true);
			}
			// Some of them come up or go under in the story.
			constexpr u32 SEA_PALACE_IN_REACH = 0x280001, ISLAND_UP = 0x210007, INSIDE_DRAGON = 0x230021, ISLAND_ROOM = 0x20d, DRAGON = 0x204;
			const auto hide = [&](u32 room) {
				const auto name = std::ranges::find(NAMES, room, &Named::room) - std::begin(NAMES);
				panel.setVisited(name, false);
			};
			const bool gone = Happened(m, SEA_PALACE_IN_REACH), up = Happened(m, ISLAND_UP);
			if (gone || !up)
				hide(ISLAND_ROOM);
			if (!gone && up)
				hide(SEA_PALACE);
			if (Happened(m, INSIDE_DRAGON))
				hide(DRAGON);
		}

		/// What there is to do, as the game's journal lists it: a text with the event from which on and that until which it is there.
		void ReadGoals(const Memory& m, Frame& f)
		{
			OkamiFrame panel{f};
			constexpr u32 TABLE = 0x40be30, MOST = 100, SIZE = 12, FIRST_TEXT = 0x2000, END = 0xffff;
			for (u32 i = 0; i < MOST && panel.goals() < OkamiFrame::GOALS; i++)
			{
				const u32 row = TABLE + i * SIZE, text = m.Read<u16>(row + 2), number = text - FIRST_TEXT;
				if (text == END)
					break;
				if (number < OKAMI_GOAL_TEXTS && Happened(m, m.Read(row + 4)) && !Happened(m, m.Read(row + 8)))
					panel.goal(panel.goals()++) = static_cast<s32>(number);
			}
		}

		bool ReadOkami(const Memory& m, Frame& f)
		{
			OkamiFrame panel{f};
			const u32 room = m.Read<u16>(ROOM), core = m.Object(CORE_POINTER), busy = m.Read(BUSY_1);
			if (!room || room >> 8 == TITLE_ROOMS || !core || m.Read(COCKPIT_POINTER) != COCKPIT || m.Read(SAVE_POINTER) != SAVE || !m.Object(PLAYER))
				return false;
			if (busy & (BUSY_BITS_1 | LEAVES | RESULTS) || m.Read(BUSY_2) & (BUSY_BITS_2 | LOADS) || m.Read(BUSY_3) & BUSY_BITS_3)
				return false;

			panel.health() = m.Read<s16>(STATUS + LIFE);
			panel.capacity() = m.Read<s16>(STATUS + LIFE_MOST);
			panel.stamina() = m.Read<s16>(STATUS + POUCH);
			panel.staminaCap() = m.Read<s16>(STATUS + POUCH_MOST);
			panel.magic() = m.Read<s32>(SAVE + INK);
			panel.magicCap() = m.Read<s32>(SAVE + INK_MOST);
			constexpr s32 MOST_INK = OKAMI_INK_POT * 20;
			if (panel.capacity() <= 0 || panel.health() < 0 || panel.health() > panel.capacity() || panel.stamina() < 0 || panel.staminaCap() < 0 || panel.magic() < 0 ||
				panel.magicCap() < 0 || panel.magicCap() > MOST_INK)
				return false;
			panel.stamina() = std::min(panel.stamina(), panel.staminaCap());
			panel.magic() = std::min(panel.magic(), panel.magicCap());
			panel.money() = std::clamp(m.Read<s32>(SAVE + MONEY), 0, 99999999);
			panel.experience() = std::max<s32>(m.Read<u16>(STATUS + PRAISE), 0);
			panel.orbs() = std::clamp<s32>(m.Read<s16>(SAVE + STOCK + STRAY_BEAD * 2), 0, BEADS);
			panel.orbsCap() = std::max(panel.orbs(), BEADS_LISTED);
			panel.special() = std::max<s32>(m.Read<s16>(SAVE + STOCK + FANG * 2), 0);
			ReadTechniques(m, panel);
			// The game has a table for each of the two places, with the number of the weapon's model. The glaives come before the
			// rosaries there, and after them in the menu.
			constexpr u32 WEAPON_TABLE = 0x4991f0, WEAPON_ROWS = 48, FIRST_MODEL = 0x620, SECOND_MODEL = 0x630;
			const auto weapon = [&](u32 at, u32 table, u32 model) {
				const u32 row = m.Read<u8>(STATUS + at), number = m.Read(table + row * 4) - model;
				const s32 in_menu = static_cast<s32>(number < KIND ? number : number < 2 * KIND ? number + KIND : number - KIND);
				return row < WEAPON_ROWS && number < WEAPONS ? in_menu + 1 : 0;
			};
			panel.held() = weapon(FIRST_WEAPON, WEAPON_TABLE, FIRST_MODEL);
			panel.equipped() = weapon(SECOND_WEAPON, WEAPON_TABLE + WEAPON_ROWS * 4, SECOND_MODEL);
			for (u32 i = 0; i < OkamiFrame::IN_USE; i++)
				panel.setArtifact(i, m.Read<u8>(SAVE + IN_USE + i));
			ReadGoals(m, f);

			const u32 part = m.Object(PART_POINTER);
			const Where where = MapOf(m, room, part);
			const auto name = [&](u32 of) {
				const auto named = std::ranges::find(NAMES, of, &Named::room);
				return named == std::end(NAMES) ? 0 : named->name + 1;
			};
			panel.chapter() = name(room) ? name(room) : name(where.room);
			panel.scene() = SceneOf(where);
			if (!panel.scene())
				return true;
			Spot spot = SpotOf(m, room, part);
			if (where.dungeon)
			{
				Move(m, core + CORE_MOVED, where.room, part ? m.Read<u16>(part + PART_NUMBER) : 0, spot);
				ReadDungeon(m, where, part, f);
			}
			const Parts parts = HasMapsForParts(where, room) ? PartsOf(m) : Parts{};
			ReadMarks(m, core, parts, where, room, f);
			if (where.dungeon)
				ReadLocks(m, core, parts, where, room, f);
			ReadVisits(m, f);
			constexpr float FAR_OUT = 100000;
			panel.indoors() = !spot.there || !(std::abs(spot.x) < FAR_OUT && std::abs(spot.z) < FAR_OUT) || !std::isfinite(spot.turn);
			if (!panel.indoors())
			{
				panel.east() = static_cast<s32>(std::lround(spot.x));
				panel.north() = static_cast<s32>(std::lround(-spot.z));
				// Without a turn the wolf looks towards the lower edge of the map.
				const float degrees = std::remainder(180 + spot.turn * 180 / std::numbers::pi_v<float>, 360.0f);
				panel.facing() = static_cast<s32>(std::lround(degrees < 0 ? degrees + 360 : degrees)) % 360;
			}
			return true;
		}

		// ---- The pictures and texts on the disc ----

		u16 Half(Bytes bytes, size_t at) { return static_cast<u16>(bytes[at] | bytes[at + 1] << 8); }

		/// A picture as the game has it on the disc: what it is, its pixels and then its palette. They lie row by row, or as the GS
		/// has them when it gets the picture as one with 32 bits a pixel. The files are read with their checksums, so what is in them
		/// is known, and a file is either there or empty.
		bool PublishPicture(Bytes file, size_t at, const char* name, const Publish& publish)
		{
			constexpr size_t PACKED = 5, SIZES = 0x14, FORM = 0x23, WIDTH = 0x24, HEIGHT = 0x26, PIXELS = 0x40;
			constexpr u8 GS_ORDER = 6, INDICES_8 = 5;
			if (file.empty())
				return false;
			const Bytes picture = file.subspan(at);
			const u32 palette = Word(&picture[SIZES]), pixels = Word(&picture[SIZES + 4]);
			const int width = Half(picture, WIDTH), height = Half(picture, HEIGHT), bits = picture[FORM] == INDICES_8 ? 8 : 4;
			const Layout layout = picture[PACKED] == GS_ORDER ? Layout::Upload32 : Layout::Linear;
			return Decode({name, width, height, bits, layout, 0, 0}, picture.subspan(PIXELS, pixels),
				picture.subspan(PIXELS + pixels, palette), publish);
		}

		/// Many small pictures as the cells of one, row by row.
		class Sheet
		{
		public:
			Sheet(int width, int height, int columns, int count)
				: m_width(width)
				, m_height(height)
				, m_columns(columns)
				, m_pixels(static_cast<size_t>(width * columns) * height * ((count + columns - 1) / columns))
			{
			}

			/// Receives the picture for a cell.
			Publish Cell(int cell)
			{
				return [this, cell](const char*, int width, int height, int, const std::vector<u32>& pixels) {
					for (int y = 0; y < height; y++)
						std::copy_n(pixels.begin() + y * width, width, &At(cell, 0, y));
					return true;
				};
			}

			u32& At(int cell, int x, int y)
			{
				return m_pixels[static_cast<size_t>(cell / m_columns * m_height + y) * m_width * m_columns + cell % m_columns * m_width + x];
			}

			bool Send(const char* name, const Publish& publish) const
			{
				const int width = m_width * m_columns;
				return publish(name, width, static_cast<int>(m_pixels.size()) / width, -1, m_pixels);
			}

		private:
			int m_width, m_height, m_columns;
			std::vector<u32> m_pixels;
		};

		/// Characters are numbers in the order of the game's lettering. The space is the first one.
		constexpr std::string_view LETTERS = " .,?!()*/\"'[]0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
		constexpr u32 HYPHEN = 0xc6, COLON = 0xcb;

		/// The lettering, as the picture "letters": the characters of ASCII from the space on, OKAMI_LETTER_COLUMNS to a row. In the
		/// game's picture two characters share each cell, one in the lower half of the bits and the next one in the upper half.
		bool PublishLetters(Bytes core, const Publish& publish)
		{
			constexpr u32 PICTURE = 0x71f0, PIXELS = PICTURE + 0x40, PIXELS_SIZE = 0x20000, COLUMNS = 12, FIRST = ' ', COUNT = 96;
			constexpr int SIDE = 512, CELL = OKAMI_LETTER;
			// Each index becomes its own number.
			std::array<u8, 64> palette{};
			for (u32 i = 0; i < 16; i++)
				palette[i * 4] = static_cast<u8>(i);
			std::vector<u32> indices;
			const auto keep = [&](const char*, int, int, int, const std::vector<u32>& pixels) {
				indices = pixels;
				return true;
			};
			if (!Decode({"letters", SIDE, SIDE, 4, Layout::Upload32, 0, 0}, core.subspan(PIXELS, PIXELS_SIZE), palette, keep))
				return false;
			Sheet sheet(CELL, CELL, OKAMI_LETTER_COLUMNS, COUNT);
			for (u32 i = 0; i < COUNT; i++)
			{
				const char letter = static_cast<char>(FIRST + i);
				const size_t found = LETTERS.find(letter);
				const u32 number = letter == '-' ? HYPHEN : letter == ':' ? COLON : found == std::string_view::npos ? 0 : static_cast<u32>(found);
				// Between the space and the next cell lies nothing, and neither do characters that the game does not have.
				if (!number)
					continue;
				const int left = number / 2 % COLUMNS * CELL, top = number / 2 / COLUMNS * CELL;
				for (int y = 0; y < CELL; y++)
				{
					for (int x = 0; x < CELL; x++)
					{
						static constexpr u32 LIGHT[] = {0, 0xff, 0xc0, 0x80};
						const u32 index = indices[(top + y) * SIDE + left + x] >> 16 & 15;
						sheet.At(i, x, y) = LIGHT[number % 2 ? index & 3 : index >> 2] << 24 | 0xffffff;
					}
				}
			}
			return sheet.Send("letters", publish);
		}

		/// A text of a file with many: their count, then two places for each, of which the second is for small letters above it.
		/// Pages and lines end with '\n' here, and what stands for a colour or a pause is left out.
		std::string TextOf(Bytes file, size_t texts, u32 number)
		{
			constexpr u16 END = 0x8001, LINE = 0xa001, PAGE = 0xa101, COLOUR = 0xb602, CONTROL = 0x8000;
			std::string text;
			if (number >= Word(&file[texts]))
				return text;
			for (size_t at = texts + Word(&file[texts + 4 + size_t(number) * 8]); ; at += 2)
			{
				const u16 code = Half(file, at);
				if (code == END)
					break;
				if (code == COLOUR)
					at += 2; // and which one
				else if (code == LINE || code == PAGE)
					text += '\n';
				else if (code < LETTERS.size())
					text += LETTERS[code];
				else if (code < CONTROL)
					text += code == HYPHEN ? '-' : code == COLON ? ':' : '?';
			}
			return text;
		}

		/// A text as numbers with three characters each.
		template <size_t N>
		void PutText(const std::string& text, float (&numbers)[N])
		{
			u32 parts[N] = {};
			for (size_t i = 0; i < std::min(text.size(), N * 3); i++)
				parts[i / 3] |= static_cast<u32>(static_cast<u8>(text[i])) << (i % 3 * 8);
			std::copy(std::begin(parts), std::end(parts), numbers);
		}

		constexpr Extent CORE_FILE{722, 695264, 0x92f91812};
		constexpr Extent BRUSH_FILE{790125, 360224, 0xc12ccc00};
		constexpr Extent ITEM_FILE{790301, 385952, 0x114b46f1};
		constexpr Extent STATUS_FILE{790548, 336064, 0x1093546c};
		constexpr Extent JOURNAL_FILE{789440, 140096, 0x62914e97};

		bool PublishTexts(Bytes core, Bytes journal, const Publish& publish)
		{
			struct Name
			{
				float text[OKAMI_NAME_PARTS];
			};
			struct Goal
			{
				float title[OKAMI_NAME_PARTS], text[OKAMI_TEXT_PARTS];
			};
			constexpr u32 CORE_TEXTS = 0xd0, FIRST_ITEM = 0x126, FIRST_PLACE = 0x22c, JOURNAL_TEXTS = 0x70;
			if (journal.empty())
				return false;
			std::vector<Name> names(OKAMI_ITEMS + OKAMI_PLACES);
			for (u32 i = 0; i < names.size(); i++)
				PutText(TextOf(core, CORE_TEXTS, i < OKAMI_ITEMS ? FIRST_ITEM + i : FIRST_PLACE + i - OKAMI_ITEMS), names[i].text);
			std::vector<Goal> goals(OKAMI_GOAL_TEXTS);
			for (u32 i = 0; i < goals.size(); i++)
			{
				PutText(TextOf(journal, JOURNAL_TEXTS, OKAMI_GOAL_TEXTS + i), goals[i].title);
				PutText(TextOf(journal, JOURNAL_TEXTS, i), goals[i].text);
			}
			return PublishNumbers(publish, "names", names) && PublishNumbers(publish, "goals", goals);
		}

		/// The numbers of a map, and in a dungeon of each of its parts: where its middle is in the world, its size in pixels, how many
		/// units a pixel is, the numbers of the part in Room and in Points, and the part of the picture that has something in it.
		struct MapNumbers
		{
			float x, z, width, height, unit, part, seen;
			float left, top, right, bottom;
		};

		/// Passes a picture on and takes note of the part of it that has something in it.
		Publish Measured(const Publish& publish, MapNumbers& numbers)
		{
			return [&](const char* name, int width, int height, int tile, const std::vector<u32>& pixels) {
				int left = width, top = height, right = 0, bottom = 0;
				for (int i = 0; i < width * height; i++)
				{
					if (pixels[i] >> 24 < 0x40)
						continue;
					left = std::min(left, i % width);
					right = std::max(right, i % width + 1);
					top = std::min(top, i / width);
					bottom = i / width + 1;
				}
				numbers.left = static_cast<float>(std::min(left, right));
				numbers.top = static_cast<float>(std::min(top, bottom));
				numbers.right = static_cast<float>(right);
				numbers.bottom = static_cast<float>(bottom);
				return publish(name, width, height, tile, pixels);
			};
		}

		MapNumbers NumbersOf(Bytes file, size_t at)
		{
			constexpr u32 SCALE = 9, PART = 14, SEEN_FLAG = 15;
			const auto number = [&](size_t offset) { return static_cast<float>(static_cast<s16>(Half(file, at + offset))); };
			return {number(0), number(2), number(4), number(6), file[at + SCALE] * 10.0f, static_cast<float>(file[at + PART]), static_cast<float>(file[at + SEEN_FLAG]), 0, 0, 0, 0};
		}

		/// The ways out of a place with the names that its map has for them: for each the number of the name, which of the NAMES it is,
		/// where it is in the world, and how far from there the name stands, in the pixels of the game's screen.
		bool PublishWays(Bytes file, size_t at, const Publish& publish)
		{
			struct Way
			{
				float name, number, x, z, right, down;
			};
			constexpr u32 COUNT = 4, FIRST = 16, SIZE = 16, SHOWN = 12;
			std::vector<Way> ways;
			for (u32 i = 0; i < Word(&file[at + COUNT]); i++)
			{
				const size_t way = at + FIRST + size_t(i) * SIZE;
				const auto name = std::ranges::find(NAMES, Half(file, way), &Named::room);
				if (name == std::end(NAMES) || !Word(&file[way + SHOWN]))
					continue;
				const auto number = [&](size_t offset) { return static_cast<float>(static_cast<s16>(Half(file, way + offset))); };
				ways.push_back({static_cast<float>(name->name), static_cast<float>(name - std::begin(NAMES)), number(2), number(6), number(8), number(10)});
			}
			return PublishNumbers(publish, "ways", ways);
		}

		/// The map of a place is the picture "map". That of a dungeon has parts: "floor0" and so on for those that the wolf has been in, and "line0"
		/// and so on as the dungeon's own map has them. "area" has their numbers.
		bool PublishMap(const SectorReader& read, s32 scene, const Publish& publish)
		{
			if (scene <= 0 || scene > static_cast<s32>(std::size(MAPS)))
				return true;
			const Buffer data = Read(read, MAPS[scene - 1].extent);
			const Bytes file = data;
			// A file, and each part of a dungeon, starts with the number of its pieces and where they are.
			constexpr u32 NUMBERS = 4, PICTURE = 8, WAYS = 12, LINES = 16;
			const auto numbers = [&](size_t from) { return NumbersOf(file, from + Word(&file[from + NUMBERS]) + 4); };
			if (file.empty())
				return false;
			std::vector<MapNumbers> area;
			const bool dungeon = std::ranges::any_of(DUNGEON_MAPS, [&](const auto& map) { return map[0] == MAPS[scene - 1].room; });
			if (!dungeon)
			{
				area.push_back(numbers(0));
				return PublishPicture(file, Word(&file[PICTURE]), "map", Measured(publish, area[0])) && PublishNumbers(publish, "area", area) &&
				       PublishWays(file, Word(&file[WAYS]), publish);
			}
			for (u32 i = 0; i < Word(file.data()); i++)
			{
				const size_t from = Word(&file[(i + 1) * 4]);
				area.push_back(numbers(from));
				if (!PublishPicture(file, from + Word(&file[from + PICTURE]), ("floor" + std::to_string(i)).c_str(), publish) ||
					!PublishPicture(file, from + Word(&file[from + LINES]), ("line" + std::to_string(i)).c_str(), Measured(publish, area[i])))
					return false;
			}
			return PublishNumbers(publish, "area", area);
		}

		bool PublishPictures(const SectorReader& read, s32 scene, const Publish& publish)
		{
			if (!PublishMap(read, scene, publish))
				return false;
			const Buffer core = Read(read, CORE_FILE), brush = Read(read, BRUSH_FILE), items = Read(read, ITEM_FILE);
			const Buffer status = Read(read, STATUS_FILE), journal = Read(read, JOURNAL_FILE);
			struct Named
			{
				const char* name;
				u32 at;
			};
			constexpr Named CORE_PICTURES[] = {{"paper", 0x7f0c0}, {"yen", 0x81cc0}, {"signs", 0x82dc0}, {"wolf", 0x83ac0},
				{"eye", 0x85440}, {"digits", 0x8df40}, {"gourd", 0x900c0}, {"inkpot", 0x90940}, {"scroll", 0x9a840}, {"praise", 0xa1340}, {"fang", 0xa62c0},
				{"mirror", 0xa5040}, {"cat", 0xa52c0}, {"spring", 0xa5540}, {"greatmirror", 0xa57c0},
				{"goldpot", 0xa5a40}, {"lock", 0xa4bc0}};
			constexpr Named STATUS_PICTURES[] = {{"sheet", 0x45f40}, {"wolfdisc", 0x27300}, {"sun", 0x50b40}};
			for (const Named& picture : CORE_PICTURES)
			{
				if (!PublishPicture(core, picture.at, picture.name, publish))
					return false;
			}
			for (const Named& picture : STATUS_PICTURES)
			{
				if (!PublishPicture(status, picture.at, picture.name, publish))
					return false;
			}

			/// For each technique: its stroke and the plate with its name in one file, and a file with the picture that shows how to use it.
			struct Technique
			{
				u32 stroke, plate;
				Extent lesson;
			};
			constexpr u32 LESSON_SIZE = 132160;
			constexpr Technique TECHNIQUE_PICTURES[] = {
				{0xe4a0, 0x4d020, {784572, LESSON_SIZE, 0xe1ae179e}}, {0x20920, 0x51ca0, {784507, LESSON_SIZE, 0xcaa83dc2}},
				{0x1c820, 0x50ba0, {784442, LESSON_SIZE, 0x3f3caa6c}}, {0x166a0, 0x4f220, {784117, LESSON_SIZE, 0x501d7eb7}},
				{0x10520, 0x4d8a0, {784637, LESSON_SIZE, 0xb9da05f3}}, {0x14620, 0x4e9a0, {784182, LESSON_SIZE, 0xfa07d757}},
				{0x8320, 0x4b6a0, {784377, LESSON_SIZE, 0xccc3e1fb}}, {0x1e8a0, 0x51420, {785060, LESSON_SIZE, 0x20f4cd04}},
				{0xc420, 0x4c7a0, {784702, LESSON_SIZE, 0x98e512b4}}, {0x46ca0, 0x46420, {784767, LESSON_SIZE, 0x25cc8bd6}},
				{0x48d20, 0x45ba0, {784832, LESSON_SIZE, 0x085922c8}}, {0x18720, 0x4faa0, {784995, LESSON_SIZE, 0xb58686cc}},
				{0x1a7a0, 0x50320, {784247, LESSON_SIZE, 0x2dfb8df1}}, {0xa3a0, 0x4bf20, {784930, LESSON_SIZE, 0x7dd13a19}},
				{0x125a0, 0x4e120, {784312, LESSON_SIZE, 0x28ec3aac}}};
			static_assert(std::size(TECHNIQUE_PICTURES) == OKAMI_TECHNIQUES);
			Sheet strokes(128, 128, OKAMI_TECHNIQUE_COLUMNS, OKAMI_TECHNIQUES), plates(128, 32, OKAMI_TECHNIQUE_COLUMNS, OKAMI_TECHNIQUES);
			for (u32 i = 0; i < OKAMI_TECHNIQUES; i++)
			{
				if (!PublishPicture(brush, TECHNIQUE_PICTURES[i].stroke, "strokes", strokes.Cell(i)) ||
					!PublishPicture(brush, TECHNIQUE_PICTURES[i].plate, "plates", plates.Cell(i)))
					return false;
			}

			/// The icons of the items that have one, in the order of the game's own table of them.
			constexpr u32 ICONS_AT = 0xd7d0, ICON_STEP = 0x880;
			Sheet icons(64, 64, OKAMI_ICON_COLUMNS, OKAMI_ICONS);
			for (u32 i = 0; i < OKAMI_ICONS; i++)
			{
				if (!PublishPicture(items, ICONS_AT + i * ICON_STEP, "icons", icons.Cell(i)))
					return false;
			}
			if (!strokes.Send("strokes", publish) || !plates.Send("plates", publish) || !icons.Send("icons", publish) ||
				!PublishLetters(core, publish) || !PublishTexts(core, journal, publish))
				return false;
			for (u32 i = 0; i < OKAMI_TECHNIQUES; i++)
			{
				if (!PublishPicture(Read(read, TECHNIQUE_PICTURES[i].lesson), 0, ("lesson" + std::to_string(i)).c_str(), publish))
					return false;
			}
			return true;
		}

		// ---- Off the game's own screen ----

		/// Each gauge is an object of a class of its own, whose table has the function that draws it. NOTHING is the function that
		/// the class they all come from has there, which only returns. The menus have other classes for their gauges.
		constexpr u32 NOTHING = 0x1613e0, DRAWS = 0x24;
		constexpr Switch SWITCHES[] = {
			{Bit(Item::Magic), 0x46e5e8 + DRAWS, 0xffffffff, NOTHING, 0x169020},
			{Bit(Item::Health), 0x46e6d0 + DRAWS, 0xffffffff, NOTHING, 0x169f90},
			{Bit(Item::Stamina), 0x46ea50 + DRAWS, 0xffffffff, NOTHING, 0x170118},
			{Bit(Item::Money), 0x46e810 + DRAWS, 0xffffffff, NOTHING, 0x16c818},
			{Bit(Item::HeroPoints), 0x46e590 + DRAWS, 0xffffffff, NOTHING, 0x167e10},
		};

		std::vector<Switch> OkamiSwitches(const Memory& m) { return FixedSwitches(m, SWITCHES); }
	} // namespace

	constinit const Panel OkamiPanel{.read = ReadOkami, .memory = {}, .disc = PublishPictures, .switches = OkamiSwitches};
} // namespace GamePanels

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Devil May Cry 2, the US discs. There is one for Dante and one for Lucia, with the same program and the same files.

#include "GamePanels/DevilMayCry2Frame.h"
#include "panels/DevilMayCry2/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <cmath>

namespace GamePanels
{
	namespace
	{
		constexpr u32 PLAYER = 0x56f760; // what the gauges go by
		constexpr u32 WORK = 0x570b30; // the state of the game
		constexpr u32 WORK_POINTER = 0x53d610; // where the program has the address of it
		constexpr u32 WHO = WORK + 1; // whom one plays, with the costumes
		constexpr u32 BEGUN = WORK + 0x12; // 0 until the mission's script has begun
		constexpr u32 HALTED = WORK + 0xd; // 3 in the menus and while the game says which mission comes
		constexpr u32 MISSION = WORK + 0x10; // from 0, or below that where there is none
		constexpr u32 GAUGES = WORK + 0x15; // the game draws no gauges without it
		constexpr u32 ORBS = WORK + 0x78;
		constexpr u32 THINGS = WORK + 0x80; // how many there are of each
		constexpr u32 HAS_CLOCK = WORK + 0xea;
		constexpr u32 VISITED = WORK + 0x11e; // a bit for each room
		constexpr u32 ROOM = 0x570338;
		constexpr u32 STORY = 0x570234;
		constexpr u32 CLOCK = 0x570288; // in frames
		constexpr u32 STYLE = 0x5719eb;
		constexpr u32 FOE_BAR = 0x571a08, FOE_GAUGE = 0x571a0c; // whether it shows, and a pointer to what draws it
		constexpr u32 OWNED = 0x56fd70; // a bit for each gun, then the same for the swords, and later how far each has got
		constexpr u32 FOES = 57;

		constexpr u32 NO_MAP = 19, LUCIA = 20, MAPS = 34;

		/// How the game finds out which parts of a mission's map to light up. Each of the first kind of entry takes 12 bytes: the view of
		/// the map, the part of it, and up to nine rooms. One of the second kind takes four: a room, the view, the first part and how
		/// many. A few maps have no table, and the last ones of both go by the story in some rooms.
		enum class Rooms : u8
		{
			None,
			ByPart,
			ByRoom,
			ByStory,
			All, // always the whole map
			Two, // one room has a view of its own, and another one no map
		};
		struct RoomTable
		{
			Rooms kind;
			u32 entries;
		};
		constexpr RoomTable ROOM_TABLES[MAPS] = {
			{Rooms::ByPart, 0x46fd70}, {Rooms::ByRoom, 0x46fdb0}, {Rooms::ByPart, 0x46fdd0}, {Rooms::ByPart, 0x46fe00}, {Rooms::ByRoom, 0x46fe40},
			{Rooms::ByRoom, 0x46fe70}, {Rooms::ByRoom, 0x46fe80}, {Rooms::All, 0}, {Rooms::ByRoom, 0x46feb0}, {Rooms::ByRoom, 0x46fee0},
			{Rooms::ByRoom, 0x46fef0}, {Rooms::ByRoom, 0x46ff40}, {Rooms::All, 0}, {Rooms::Two, 0}, {Rooms::All, 0}, {Rooms::ByStory, 0x46ff60},
			{Rooms::ByRoom, 0x46ffc8}, {}, {}, {},
			{Rooms::ByPart, 0x46fd70}, {Rooms::ByRoom, 0x46ffe0}, {Rooms::ByPart, 0x470000}, {Rooms::ByRoom, 0x470060}, {Rooms::ByRoom, 0x470070},
			{Rooms::ByRoom, 0x4700a0}, {Rooms::ByRoom, 0x4700b0}, {Rooms::ByRoom, 0x4700e0}, {Rooms::All, 0}, {Rooms::Two, 0}, {Rooms::All, 0},
			{Rooms::ByStory, 0x470110}, {}, {},
		};

		bool IsVisited(const Memory& m, u32 room) { return m.Read<u8>(VISITED + (room >> 3)) >> (room & 7) & 1; }

		/// The view of the map that the game shows for this room, or -1. The parts of it get 2 where he or she is, and 1 where they have
		/// been.
		s32 ReadMap(const Memory& m, u32 map, u32 room, std::array<u8, HUNTER_AREAS>& parts)
		{
			constexpr u32 most = 32;
			const RoomTable& table = ROOM_TABLES[map];
			const auto entry = [&](u32 number, u32 size, u32 at) { return s32(m.Read<s8>(table.entries + number * size + at)); };
			const auto light = [&](s32 first, s32 count, u8 how) {
				for (s32 i = std::max(first, 0); i < first + count && i < s32(parts.size()); i++)
					parts[i] = std::max(parts[i], how);
			};
			s32 view = -1;
			switch (table.kind)
			{
				case Rooms::None:
					return -1;

				case Rooms::All:
					parts[0] = 2;
					return 0;

				case Rooms::Two:
					if (room == 1)
						return -1;
					parts[0] = 2;
					return room == 0x2a ? 1 : 0;

				case Rooms::ByPart:
				{
					constexpr u32 size = 12, rooms = size - 2;
					for (u32 i = 0; i < most && view < 0 && entry(i, size, 0) >= 0; i++)
					{
						for (u32 j = 0; j < rooms && entry(i, size, 2 + j) >= 0; j++)
						{
							if (entry(i, size, 2 + j) == s32(room))
								view = entry(i, size, 0);
						}
					}
					for (u32 i = 0; i < most && view >= 0 && entry(i, size, 0) >= 0; i++)
					{
						for (u32 j = 0; j < rooms && entry(i, size, 2 + j) >= 0; j++)
						{
							const s32 other = entry(i, size, 2 + j);
							if (entry(i, size, 0) == view && IsVisited(m, other))
								light(entry(i, size, 1), 1, other == s32(room) ? 2 : 1);
						}
					}
					return view;
				}

				case Rooms::ByStory:
					// From these rooms on the map is another one with each step of the story.
					if ((room >= 2 && room <= 6) || (room >= 12 && room <= 15) || room == 19)
					{
						const u32 story = m.Read(STORY);
						view = story & 0x8000 ? 4 : story & 0x4000 ? 3 : story & 0x2000 ? 2 : 1;
					}
					[[fallthrough]];

				case Rooms::ByRoom:
				{
					constexpr u32 size = 4;
					for (u32 i = 0; i < most && view < 0 && entry(i, size, 0) >= 0; i++)
						view = entry(i, size, 0) == s32(room) ? entry(i, size, 1) : -1;
					for (u32 i = 0; i < most && view >= 0 && entry(i, size, 0) >= 0; i++)
					{
						const s32 other = entry(i, size, 0);
						if (entry(i, size, 1) == view && IsVisited(m, other))
							light(entry(i, size, 2), entry(i, size, 3), other == s32(room) ? 2 : 1);
					}
					return view;
				}
			}
			return -1;
		}

		bool ReadDevilMayCry2(const Memory& m, Frame& f)
		{
			DevilMayCry2Frame panel{f};
			if (m.Read(WORK_POINTER) != WORK || m.Read<u8>(GAUGES) == 0)
				return false;
			const bool in_menu = m.Read<u8>(HALTED) == 3;
			if (in_menu && m.Read<u8>(BEGUN) == 0)
				return false;
			const s32 health = m.Read<s16>(PLAYER + 0x100), capacity = m.Read<s16>(PLAYER + 0x104);
			const s32 trigger = m.Read<s16>(PLAYER + 0x42e), trigger_most = m.Read<s16>(PLAYER + 0x432);
			if (capacity <= 0 || capacity > 20000 || health > capacity || trigger < 0 || trigger_most < 0 || trigger_most > 20000 || trigger > trigger_most)
				return false;
			const s32 orbs = m.Read<s32>(ORBS);
			const u32 who = m.Read<u8>(WHO), gun = m.Read<u8>(PLAYER + 0x3fc), sword = m.Read<u8>(PLAYER + 0x3fd);
			const s32 mission = m.Read<s8>(MISSION);
			if (orbs < 0 || orbs > 999999999 || who > 9 || gun > 3 || sword > 3 || mission > 17)
				return false;

			// The third person has guns of her own and Dante's missions. One of his costumes has another sword.
			constexpr u32 TRISH = 2, OTHER_SWORD = 6;
			const u32 person = who == TRISH ? 2 : who & 1, swords = who == TRISH ? 2 : who == OTHER_SWORD ? 3 : who & 1;
			const u32 map = mission < 0 ? NO_MAP : mission + (person == 1 ? LUCIA : 0);
			if (map >= MAPS)
				return false;
			std::array<u8, HUNTER_AREAS> parts{};
			panel.room() = ReadMap(m, map, m.Read<u8>(ROOM), parts);
			for (u32 i = 0; i < parts.size(); i++)
				panel.setAreaState(i, parts[i]);
			panel.setMap(map);
			panel.setPerson(person);
			panel.setSwordSet(swords);

			for (u32 i = 0; i < HUNTER_THINGS; i++)
				panel.itemCount(i) = m.Read<u8>(THINGS + i);
			for (u32 i = 0; i < HUNTER_HEARTS; i++)
			{
				const u32 heart = m.Read<u8>(PLAYER + 0x429 + i);
				panel.heart(i) = heart <= 3 ? heart : 0;
			}
			for (u32 i = 0; i < HUNTER_LEVELS; i++)
				panel.weaponLevel(i) = m.Read<u8>(OWNED + 6 + i);

			// The bar of a foe, which the game has for the great ones only. It goes by the foe that its gauge points to.
			const u32 gauge = m.Object(FOE_GAUGE), foe = gauge ? m.Object(gauge + 0x68) : 0;
			if (m.Read<u8>(FOE_BAR) == 1 && foe)
			{
				const s32 left = m.Read<s16>(foe + 0x100), most = m.Read<s16>(foe + 0x104);
				u32 name = m.Read<u8>(foe + 1);
				// Two of them come as two with names of their own.
				const u32 other = m.Read<u8>(foe + 2);
				if (name == 8 && other == 1)
					name = 55;
				else if (name == 31 && (other & 1))
					name = 56;
				if (most > 0 && left <= most)
				{
					panel.foeHealth() = std::max(left, 0);
					panel.foeCapacity() = most;
					panel.foe() = name < FOES ? name + 1 : 0;
				}
			}

			const u32 style = m.Read<u8>(STYLE), clock = m.Read(CLOCK);
			panel.style() = style < 5 && m.Read<float>(PLAYER + 0x534) > 0 ? style + 1 : 0;
			panel.timeLeft() = m.Read<u8>(HAS_CLOCK) != 0 && clock < 100 * 60 * 60 ? static_cast<s32>(clock * 100 / 60) : -1;
			panel.health() = std::max(health, 0);
			panel.capacity() = capacity;
			panel.magic() = trigger;
			panel.magicCap() = trigger_most;
			panel.triggered() = m.Read<u8>(PLAYER + 0x428);
			panel.money() = orbs;
			panel.held() = sword;
			panel.equipped() = gun;
			panel.setGunsOwned(m.Read<u8>(OWNED));
			panel.setSwordsOwned(m.Read<u8>(OWNED + 1));
			panel.inMenu() = in_menu;
			return true;
		}

		/// In front of each gauge the game tests whether there are any, and goes past it without them. The switches are these jumps, which
		/// the game then takes always. The mark on the one he aims at has such a test too, and stays.
		std::vector<Switch> DevilMayCry2Switches(const Memory& m)
		{
			constexpr u32 all = 0xffffffff, always = 0x10000000;
			constexpr Switch words[] = {
				{Bit(Item::Health) | Bit(Item::Magic), 0x2094f4, all, always | 7, 0x10600007}, // with the amulet between them
				{Bit(Item::Weapon), 0x20a7bc, all, always | 11, 0x1060000b}, // the gun, when it changes
				{Bit(Item::Money), 0x20ad00, all, always | 15, 0x1060000f},
				{Bit(Item::Foe), 0x20b574, all, always | 0xad, 0x106000ad},
				{Bit(Item::Clock), 0x20cff0, all, always | 0x93, 0x10600093},
				{Bit(Item::Style), 0x20cbec, all, always | 0x94, 0x10600094},
			};
			return FixedSwitches(m, words);
		}

		/// The game's packed files. They are made of 16-bit words: 16 bits that say for each of the next words whether it is one of the file
		/// or stands for some that are there already, with how many in the upper 5 bits and how far back in the others. Without these 5 bits
		/// the next word has the number, and 0 words back are zeros. Both together are the end.
		Buffer Unpack(Bytes packed)
		{
			constexpr size_t most = 1 << 20;
			Buffer out;
			size_t at = 0;
			const auto word = [&] {
				const u32 value = at + 2 <= packed.size() ? packed[at] | packed[at + 1] << 8 : 0;
				at += 2;
				return value;
			};
			while (at < packed.size())
			{
				const u32 flags = word();
				for (u32 bit = 0x8000; bit; bit >>= 1)
				{
					const u32 value = word();
					if (!(flags & bit))
					{
						out.push_back(static_cast<u8>(value));
						out.push_back(static_cast<u8>(value >> 8));
						continue;
					}
					const size_t back = (value & 0x7ff) * 2, count = (value >> 11 ? value >> 11 : word()) * 2;
					if (!count && !back)
						return out;
					if (back > out.size() || out.size() + count > most)
						return {};
					for (size_t i = 0; i < count; i++)
						out.push_back(back ? out[out.size() - back] : 0);
				}
			}
			return {};
		}

		/// Publishes some of the pictures of a packed file under these names. A file has a list with the place and the length of each.
		struct Named
		{
			u32 number;
			const char* name;
		};
		bool PublishParts(const SectorReader& read, const Extent& extent, std::span<const Named> parts, const Publish& publish, bool all = true)
		{
			const Buffer file = Unpack(Read(read, extent));
			if (file.size() < 8 || Word(file.data()) != 0x4f4d4f4d)
				return false;
			const u32 count = Word(&file[4]);
			for (const Named& part : parts)
			{
				const size_t entry = 8 + part.number * 8;
				if (part.number >= count && !all)
					return true;
				if (part.number >= count || entry + 8 > file.size())
					return false;
				const u32 at = Word(&file[entry]), size = Word(&file[entry + 4]);
				if (at > file.size() || size > file.size() - at || !PublishTim2(Bytes(file).subspan(at, size), part.name, publish))
					return false;
			}
			return true;
		}

		/// The files of the three persons: their gauges, their guns and, with one more, their swords.
		constexpr Extent GAUGE_FILES[] = {{1699520, 189972, 0xe87e893a}, {1699613, 190076, 0x6cfc87a3}, {1699706, 189850, 0xc07005ff}};
		constexpr Extent GUN_FILES[] = {{1781792, 142022, 0x810cd8b8}, {1781862, 130850, 0x01695c35}, {1781926, 138100, 0xb4e88f3a}};
		constexpr Extent SWORD_FILES[] = {
			{1781458, 160368, 0x77ae1c05}, {1781537, 178908, 0x1d1bc36d}, {1781708, 171642, 0x45aa9b22}, {1781625, 168720, 0x9da29114}};
		constexpr Extent AMULET_FILE = {1781364, 190928, 0x08b19b1c}, THING_FILE = {1782139, 83324, 0x430a6a47}, MISSION_FILE = {1696841, 67684, 0x9fc7d85e};

		constexpr Extent MAP_FILES[MAPS] = {
			{1782218, 81192, 0x6a2a0457}, {1782258, 74964, 0x3a6e737c}, {1782295, 80164, 0x02b3d7ea}, {1782335, 71660, 0x2e9f5d40},
			{1782370, 72704, 0x271f5f0d}, {1782406, 51014, 0x7deb6edc}, {1782431, 64890, 0xfe403af7}, {1782463, 64480, 0xb45f185a},
			{1782495, 70588, 0x07930838}, {1782530, 82422, 0xc88cf75e}, {1782571, 72880, 0x6c0f3c88}, {1782607, 62514, 0xec559aa8},
			{1782638, 73098, 0x710ab494}, {1782674, 85648, 0x3ea7da6f}, {1782716, 80772, 0x4dcbb233}, {1782756, 92022, 0x15d9888b},
			{1782801, 88846, 0x1bdd9b12}, {1782845, 52254, 0x4e4519e7}, {}, {1782181, 73732, 0xe50c6b3f},
			{1782871, 80540, 0x4e17f6e1}, {1782911, 75228, 0xbae36b83}, {1782948, 64372, 0x0eab5cd6}, {1782980, 49508, 0x196249ad},
			{1783005, 67572, 0xa56c5767}, {1783038, 81440, 0x79e7c392}, {1783078, 56902, 0x4d2e70cc}, {1783106, 67892, 0x21e0460d},
			{1783140, 70508, 0xcbce5b3a}, {1783175, 81082, 0x043b8023}, {1783215, 80772, 0x4dcbb233}, {1783255, 88550, 0x3947b2fa},
			{1783299, 68878, 0x698c817a}, {},
		};

		/// The part of the program with the tables of the map, and which address its first byte has.
		constexpr Extent TABLES = {1263992, 3680, 0xa12e6f49};
		constexpr u32 TABLES_AT = 0x46ef00;
		constexpr u32 MAP_TITLES = 0x46f230; // for each map which of the two titles it has, or -1
		constexpr u32 MAP_PIECES = 0x46fcd0; // for each map the address of its pieces

		/// Numbers for the page: "pieces" has for each piece of the map the view, the part, the number of its picture, the place there with
		/// its size, and the place on the map, which is 512 by 448. The first row has only which title the map has.
		bool PublishPieces(const SectorReader& read, u32 map, const Publish& publish)
		{
			const Buffer tables = Read(read, TABLES);
			if (tables.empty())
				return false;
			// Without the table, what it is called with.
			const auto get = [&]<typename T>(T value, u32 address) {
				if (address >= TABLES_AT && address - TABLES_AT + sizeof(T) <= tables.size())
					std::memcpy(&value, &tables[address - TABLES_AT], sizeof(T));
				return value;
			};
			struct Piece
			{
				s16 view; // below 0 behind the last one
				u8 part, picture, u, v;
				s16 width, height;
				u16 x, y;
			};
			static_assert(sizeof(Piece) == 14);
			std::vector<std::array<float, 9>> pieces{{float(get(s8{}, MAP_TITLES + map))}};
			const u32 first = get(u32{}, MAP_PIECES + map * 4);
			for (u32 i = 0; i < 32; i++)
			{
				const Piece p = get(Piece{.view = -1}, first + i * sizeof(Piece));
				if (p.view < 0)
					break;
				pieces.push_back({float(p.view), float(p.part), float(p.picture), float(p.u), float(p.v), float(p.width), float(p.height), float(p.x), float(p.y)});
			}
			return PublishNumbers(publish, "pieces", pieces);
		}

		bool PublishHunter(const SectorReader& read, s32 scene, const Publish& publish)
		{
			const u32 map = scene & 0xff, person = scene >> HUNTER_PERSON_SHIFT & 15, swords = scene >> HUNTER_SWORDS_SHIFT;
			if (map >= MAPS || person >= std::size(GAUGE_FILES) || swords >= std::size(SWORD_FILES))
				return true;
			constexpr Named gauges[] = {{1, "gauges"}, {3, "rounds"}, {5, "words"}, {6, "glow1"}, {7, "glow2"}, {8, "glow3"}, {4, "glow4"}};
			constexpr Named arms[] = {{1, "swords"}}, guns[] = {{1, "gunnames"}, {2, "guns"}};
			constexpr Named amulet[] = {{0, "ground"}, {2, "amulet"}, {3, "hearts"}, {4, "crescents"}};
			constexpr Named things[] = {{0, "things"}, {1, "names"}}, mission[] = {{0, "mission"}};
			constexpr Named maps[] = {{0, "maptitle"}, {1, "mapback"}, {2, "map0"}, {3, "map1"}, {4, "map2"}, {5, "map3"}, {6, "map4"}, {7, "map5"}};
			return PublishParts(read, GAUGE_FILES[person], gauges, publish) && PublishParts(read, MISSION_FILE, mission, publish) &&
				PublishPieces(read, map, publish) && PublishParts(read, MAP_FILES[map], maps, publish, false) &&
				PublishParts(read, SWORD_FILES[swords], arms, publish) && PublishParts(read, GUN_FILES[person], guns, publish) &&
				PublishParts(read, AMULET_FILE, amulet, publish) && PublishParts(read, THING_FILE, things, publish);
		}
	} // namespace

	constexpr Panel DevilMayCry2Panel = {
		.read = ReadDevilMayCry2,
		.memory = {},
		.disc = PublishHunter,
		.switches = DevilMayCry2Switches,
	};
} // namespace GamePanels

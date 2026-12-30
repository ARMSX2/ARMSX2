// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Onimusha 3: Demon Siege, the US disc.

#include "GamePanels/Onimusha3Frame.h"
#include "panels/Onimusha3/Layout.h"
#include "GamePanels/OnimushaFiles.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <numbers>
#include <utility>

namespace GamePanels
{
	namespace
	{
		constexpr u32 PLAYER = 0x8f08f0;
		constexpr u32 WHO = PLAYER + 2; // the hero, a SamuraiHero
		constexpr u32 PLACE = PLAYER + 0x90; // three numbers, the second one for the height
		constexpr u32 ANGLE = PLAYER + 0xe2;
		constexpr u32 HEALTH = PLAYER + 0x21e8, MOST_HEALTH = PLAYER + 0x21e4;
		constexpr u32 RED_SOULS = PLAYER + 0x443c;
		constexpr u32 MOST_MAGIC = PLAYER + 0x4440, MAGIC = PLAYER + 0x4442, WEAPON = PLAYER + 0x4448;
		constexpr u32 PURPLE_SOULS = PLAYER + 0x444c, SHOT = PLAYER + 0x444e, ROUNDS = PLAYER + 0x44da;
		constexpr u32 CHANGE_LEFT = PLAYER + 0x4494, CHANGE_MOST = PLAYER + 0x4496;

		constexpr u32 AREA = 0x8e1db4;
		constexpr u32 GAME = 0x8f08d0; // what the program does
		constexpr u8 PLAYING = 2;
		constexpr u32 MODE = 0x8fa354; // 0 in play, or what has stopped it
		constexpr u8 TOO_LATE = 1, STATUS_MENU = 3, SAVING = 5;
		constexpr u32 FLAGS = 0x9ed9fc, EVENT = 0x8000, CLOCK = 0x2000; // of the program
		constexpr u32 NO_GAUGES = 0x42000000; // a film, and an area that has only just been loaded
		constexpr u32 CHANGED = 0x9c6e74; // whether the hero is changed: then his gauge has only the time that he stays so
		constexpr u32 CLOCK_LEFT = 0x8fa350; // in frames

		/// Each of the areas has 12 bytes here, its number and that of its map first, and a byte there for whether he has been in it.
		constexpr u32 AREAS = 0x4d8be0, AREA_SIZE = 12, MOST_AREAS = 300, LAST = 0xffff;
		constexpr u32 VISITED = 0x9f4470;
		constexpr u8 ON_THE_MAP = 0x10, BEEN_THERE = 0x20;
		constexpr u32 FIRST_MAP = 0xb0, MAPS = 16;

		/// Where the game's map has a part of an area somewhere else than the area itself: the area with an axis, a turn, how far away, and
		/// the two ends of the part on this axis.
		struct Moved
		{
			u16 area;
			s16 turn;
			float x, z, below, from;
		};
		static_assert(sizeof(Moved) == 20);
		constexpr u32 MOVED = 0x4e3ec0, MOST_MOVED = 64;

		/// All weapons, 0x50 bytes for each: the magic that is in it, and how far it has got.
		constexpr u32 ARMS = 0x547020, ARM_SIZE = 0x50;
		/// The number of the thing that a hero has with each of them, and whose it is.
		constexpr struct
		{
			u16 thing;
			u8 hero;
		} ARMS_OF[] = {{0xf0, 0}, {0xf4, 0}, {0xf5, 0}, {0xf6, 0}, {0xf1, 0}, {0xf2, 0}, {0xf3, 0}, {0xf7, 0}, {0xf8, 0}, {0xf9, 0},
			{0x100, 1}, {0x101, 1}, {0x102, 1}, {0x103, 1}, {0x104, 1}, {0x105, 1}, {0x110, 2}, {0x111, 2}, {0x120, 3}, {0x112, 2}, {0x113, 2}};
		static_assert(std::size(ARMS_OF) == SAMURAI_ARMS);

		/// All things have a number. 8 bytes for each say whether there is one and how many each hero has, and a table of 16 bytes for each
		/// says whether they share it.
		constexpr u32 THINGS = 0xa1a228, THING_TABLE = 0x4e8c10, SHARED = 0x2000;
		constexpr u32 ARROWS = 0xfa, GRENADES = 0x114;
		constexpr struct
		{
			u16 from, to;
		} SHOWN_THINGS[] = {{0x160, 0x16e}, {0x170, 0x173}, {0x177, 0x177}, {0x17f, 0x1ad}, {0x1e2, 0x1e7}};

		/// How many of a thing a hero has.
		u32 CountOf(const Memory& m, u32 thing, u32 hero)
		{
			const u32 at = THINGS + thing * 8;
			if (m.Read<s16>(at) <= 0)
				return 0;
			const bool shared = (m.Read<u16>(at + 2) | m.Read<u16>(THING_TABLE + thing * 16)) & SHARED;
			return m.Read<u8>(at + 4 + (shared ? 0 : hero));
		}

		/// The area as the map counts it: some are the same place in another time or with another hero.
		u32 AreaOnTheMap(u32 area, u32 hero)
		{
			if (hero == 1 && area == 0x91a)
				return 0x91c;
			if (hero == 3 && ((area >= 0x50 && area <= 0x55) || (area >= 0x59 && area <= 0x5b) || (area >= 0x70 && area <= 0x73) || area == 0x75 || area == 0x76))
				return (area & 0xf0) << 4 | (area & 15);
			return area;
		}

		/// The place of an area in the game's list, or -1.
		s32 PlaceInList(const Memory& m, u32 area)
		{
			for (u32 i = 0; i < MOST_AREAS; i++)
			{
				const u32 entry = m.Read<u16>(AREAS + i * AREA_SIZE);
				if (entry == area || entry == LAST)
					return entry == area ? static_cast<s32>(i) : -1;
			}
			return -1;
		}

		/// The number of the map that goes with an area, or -1. The rooms of the map get two bits each, in the order of the areas.
		s32 ReadRooms(const Memory& m, u32 area, u32 hero, Onimusha3Frame panel)
		{
			// Two parts of an area can be on the map one by one.
			constexpr struct
			{
				u16 area, other;
			} pairs[] = {{0x410, 0x400}, {0x413, 0x403}, {0x805, 0x80c}, {0x80c, 0x805}};
			const auto pair = std::ranges::find(pairs, area, [](const auto& p) { return p.area; });
			const u32 other = pair != std::end(pairs) ? pair->other : LAST;

			const s32 here = PlaceInList(m, area);
			const u32 map = here < 0 ? LAST : m.Read<u16>(AREAS + here * AREA_SIZE + 2);
			if (map - FIRST_MAP >= MAPS)
				return -1;
			for (u32 i = 0, room = 0; i < MOST_AREAS && room < SAMURAI_ROOMS; i++)
			{
				const u32 entry = m.Read<u16>(AREAS + i * AREA_SIZE);
				if (entry == LAST)
					break;
				// The areas below are the ones that count as others.
				if (entry < 0x100 || m.Read<u16>(AREAS + i * AREA_SIZE + 2) != map)
					continue;
				const u32 counts = AreaOnTheMap(entry, hero);
				const s32 at = counts == entry ? static_cast<s32>(i) : PlaceInList(m, counts);
				const u8 visited = at < 0 ? 0 : m.Read<u8>(VISITED + at);
				const s32 state = entry == area || entry == other ? 3 : visited & BEEN_THERE ? 2 : visited & ON_THE_MAP ? 1 : 0;
				panel.setRoomState(room++, state);
			}
			return static_cast<s32>(map - FIRST_MAP);
		}

		/// His place in his room, to the right and down as the map has it, and where he looks.
		bool ReadPlace(const Memory& m, u32 area, Frame& f)
		{
			Onimusha3Frame panel{f};
			const float place[3] = {m.Read<float>(PLACE), m.Read<float>(PLACE + 4), m.Read<float>(PLACE + 8)};
			constexpr float farthest = 1e6f;
			if (!(std::abs(place[0]) < farthest) || !(std::abs(place[1]) < farthest) || !(std::abs(place[2]) < farthest))
				return false;
			float x = 0, z = 0;
			s32 turn = 0;
			for (u32 i = 0; i < MOST_MOVED; i++)
			{
				const Moved moved = m.Read<Moved>(MOVED + i * sizeof(Moved));
				if (moved.area == LAST)
					break;
				if ((moved.area & 0xfff) != area)
					continue;
				const u32 axis = moved.area >> 12;
				const float value = axis == 0 ? place[1] : axis == 1 ? place[2] : place[0];
				if (value >= moved.from && value < moved.below)
				{
					x = moved.x;
					z = moved.z;
				}
				if (moved.turn)
					turn = moved.turn;
			}
			const float angle = turn * std::numbers::pi_v<float> / 2048;
			x += place[0] * std::cos(angle) + place[2] * std::sin(angle);
			z += place[2] * std::cos(angle) - place[0] * std::sin(angle);
			if (!(std::abs(x) < farthest * 4) || !(std::abs(z) < farthest * 4))
				return false;
			panel.east() = std::lround(x);
			panel.north() = std::lround(z);
			// 4096 are a full turn, and at 0 he looks down.
			panel.facing() = std::lround(((2048 - m.Read<s16>(ANGLE) - turn) & 4095) * 360 / 4096.f) % 360;
			return true;
		}

		bool ReadOnimusha3(const Memory& m, Frame& f)
		{
			Onimusha3Frame panel{f};
			const u32 flags = m.Read(FLAGS), who = m.Read<u8>(WHO), mode = m.Read<u8>(MODE);
			const bool changed = m.Read<u8>(CHANGED) != 0;
			if (m.Read<u8>(GAME) != PLAYING || (flags & NO_GAUGES) || ((flags & EVENT) && !changed) || mode == TOO_LATE)
				return false;
			const s32 health = m.Read<s32>(HEALTH), capacity = m.Read<s32>(MOST_HEALTH), magic = m.Read<s16>(MAGIC), magic_most = m.Read<s16>(MOST_MAGIC);
			const s32 souls = m.Read<s32>(RED_SOULS), purple = m.Read<s8>(PURPLE_SOULS);
			constexpr s32 most_life = 0xa00, most_souls = 9999999;
			if (who > 4 || capacity <= 0 || capacity > most_life || health > capacity || magic_most > most_life * 2 || magic < 0 ||
				magic > magic_most || souls < 0 || souls > most_souls || purple < 0 || purple > s32(SAMURAI_SOULS))
				return false;
			// The fourth is the first one in another form.
			const u32 hero = who == 4 ? 0 : who, area = AreaOnTheMap(m.Read<u16>(AREA), hero);
			const s32 map = ReadRooms(m, area, hero, panel);
			if (!ReadPlace(m, area, f))
				return false;

			for (u32 i = 0; i < SAMURAI_ARMS; i++)
			{
				const u32 arm = ARMS + i * ARM_SIZE;
				if (ARMS_OF[i].hero != hero || !CountOf(m, ARMS_OF[i].thing, hero))
					continue;
				const s32 held = m.Read<s16>(arm + 4), level = m.Read<u8>(arm + 6);
				panel.setOwned(i, true);
				panel.setArmLevel(i, std::min(level, 7));
				panel.setArmMagic(i, std::clamp<s32>(held, 0, 0xfff));
			}
			// Two of the heroes shoot something that can run out.
			constexpr u8 never = 0xff;
			for (u32 kind = 0; kind < SAMURAI_GRENADES; kind++)
				panel.shots(kind) = kind + 1 == SAMURAI_GRENADES ? CountOf(m, GRENADES, hero) : CountOf(m, ARROWS + kind, hero);
			const u32 kind = m.Read<u8>(SHOT), rounds = m.Read<u8>(ROUNDS);
			panel.special() = hero == 0 && kind < SAMURAI_GRENADES - 1 ? kind + 1 : hero == 2 ? SAMURAI_GRENADES : 0;
			panel.clip() = rounds == never ? -1 : rounds;

			u32 row = 0;
			for (const auto& span : SHOWN_THINGS)
			{
				for (u32 thing = span.from; thing <= span.to && row < SAMURAI_THINGS; thing++)
				{
					if (const u32 count = CountOf(m, thing, hero))
					{
						panel.setItem(row, thing);
						panel.setItemCount(row, count);
						row++;
					}
				}
			}

			panel.setMap(map < 0 ? SAMURAI_NO_MAP : map);
			panel.setHero(hero);
			panel.health() = std::max(health, 0);
			panel.capacity() = capacity;
			panel.magic() = magic;
			panel.magicCap() = magic_most;
			// The game counts whole thousands in a box, and the bar beside it has the rest.
			panel.level() = std::min(souls / 1000, 99);
			panel.experience() = souls % 1000;
			panel.experienceCap() = 1000;
			panel.orbs() = purple;
			panel.orbsCap() = SAMURAI_SOULS;
			panel.triggered() = changed;
			if (changed)
			{
				panel.tensionCap() = std::max<s32>(m.Read<s16>(CHANGE_MOST), 1);
				panel.tension() = std::clamp<s32>(m.Read<s16>(CHANGE_LEFT), 0, panel.tensionCap());
			}
			panel.held() = m.Read<u8>(WEAPON);
			panel.inMenu() = mode == STATUS_MENU || mode == SAVING;
			// The game shows whole seconds, the one that has begun with them.
			const s32 left = m.Read<s32>(CLOCK_LEFT);
			panel.timeLeft() = (flags & CLOCK) && left > 0 && left < 60 * 60 * 60 ? (left + 59) / 60 * 100 : -1;
			return true;
		}

		/// The game draws its gauge in several steps. The calls are left out, and the jumps go past what the page has. What is behind them stays:
		/// the bonus for blows one after the other, and a gauge of its own that some areas have.
		std::vector<Switch> Onimusha3Switches(const Memory& m)
		{
			constexpr u32 all = 0xffffffff, always = 0x10000000;
			constexpr u32 items = Bit(Item::Health) | Bit(Item::Magic) | Bit(Item::Energy) | Bit(Item::Ammunition);
			constexpr Switch words[] = {
				{items, 0x1f339c, all, 0, 0x0c07cd4c}, // the souls and the stone
				{items, 0x1f3d18, all, 0, 0x0c07cffc}, // the level
				{items, 0x1f3e90, all, always | 0x4d, 0x14600034}, // the arrows
				{items, 0x1f44e0, all, always | 0x2b8, 0x14600227}, // the bars
				{items, 0x1f5728, all, always | 0xf1, 0x100000ea}, // the frame
				{Bit(Item::Clock), 0x1a409c, all, 0, 0x0c08a068},
			};
			return FixedSwitches(m, words);
		}

		// ---- The pictures, all from one archive on the disc ----

		constexpr Extent FILES = {1187680, 9888, 0x57483db1};
		constexpr u32 GAUGE_FILE = 7, LETTER_FILE = 9;
		/// All gauges are in one picture, which has other colours for each of its parts. The frame has some for each hero.
		constexpr u32 GAUGES = 0xe80, FRAME_COLOURS[] = {6, 0, 7, 7};
		constexpr u16 MAP_FILES[MAPS] = {805, 596, 347, 177, 669, 558, 212, 734, 938, 388, 895, 1093, 49, 250, 232, 1094};

		/// Of the weapons of each hero, in the order of ARMS_OF, and of the arrows and grenades after them. A weapon that can get better has a
		/// picture for each of its three levels.
		constexpr u16 SAMANOSUKES[] = {264, 53, 54, 55, 681, 960, 971, 640, 962, 770, 323, 968, 771, 779, 1072, 1073, 615, 634, 675, 633, 511};
		constexpr u16 JACQUES[] = {1074, 373, 667, 964, 977, 568, 965, 896, 73, 967, 969, 776};
		constexpr u16 MICHELLES[] = {700, 722, 122, 721, 723};
		constexpr u16 HEIHACHIS[] = {455};
		constexpr std::span<const u16> ARM_ICONS[] = {SAMANOSUKES, JACQUES, MICHELLES, HEIHACHIS};

		/// Of the things that can show, and their numbers in the same order.
		constexpr struct
		{
			u16 thing, file;
		} THING_ICONS[] = {
			{0x160, 666}, {0x161, 616}, {0x162, 617}, {0x163, 674}, {0x164, 207}, {0x165, 662}, {0x166, 781}, {0x167, 782}, {0x168, 783}, {0x169, 556},
			{0x16a, 636}, {0x16b, 325}, {0x16c, 206}, {0x16d, 509}, {0x16e, 508}, {0x170, 777}, {0x171, 774}, {0x172, 780}, {0x173, 769}, {0x177, 208},
			{0x17f, 659}, {0x180, 597}, {0x182, 348}, {0x185, 731}, {0x189, 668}, {0x18a, 200}, {0x18c, 869}, {0x18d, 815}, {0x18e, 933}, {0x18f, 741},
			{0x190, 456}, {0x191, 635}, {0x192, 724}, {0x193, 454}, {0x194, 663}, {0x195, 638}, {0x197, 929}, {0x198, 873}, {0x199, 930}, {0x19b, 816},
			{0x19c, 936}, {0x19f, 753}, {0x1a0, 418}, {0x1a1, 980}, {0x1a3, 903}, {0x1a4, 310}, {0x1a6, 773}, {0x1a7, 897}, {0x1a8, 826}, {0x1aa, 898},
			{0x1ab, 307}, {0x1ac, 483}, {0x1ad, 555}, {0x1e2, 767}, {0x1e3, 899}, {0x1e4, 768}, {0x1e5, 1085}, {0x1e6, 1086}, {0x1e7, 1087}};

		/// The parts of a map's file.
		constexpr u32 MAP_GROUND = 0x27, MAP_SHEETS = 0x1010e8f, MAP_FORM = 8;

		/// Numbers for the page out of the form of a map. All places are on the ground's picture, which is 512 by 448.
		/// "rooms": where the middle of each room is, and how large the game's unit is there across and down. The rooms are in the order of
		/// their areas, as in SAMURAI_STATES, and their places here are the numbers of rooms below.
		/// "outlines": the room, and both ends of a line. "floors": the room, and three corners.
		/// "pieces": the bits of the rooms that all have to show, whether it lies over the floors, the number of the sheet, the place there, the
		/// size, and the place on the ground. Later ones cover earlier ones.
		bool PublishMapForm(Bytes form, u32 hero, const Publish& publish)
		{
			constexpr u32 ROOMS = 12, FIRST_ROOM = 0xc0, ROOM_SIZE = 0x1900, PIECES = 0x12cc0, PIECE_SIZE = 18, AREA_LIST = 0x130b0;
			constexpr u32 MOST_PIECES = (AREA_LIST - PIECES) / PIECE_SIZE;
			if (form.size() < AREA_LIST + ROOMS * 2)
				return false;
			const auto get = [&]<typename T>(T value, size_t at) {
				if (at + sizeof(T) <= form.size())
					std::memcpy(&value, form.data() + at, sizeof(T));
				return value;
			};
			const u32 count = static_cast<u32>(std::clamp(get(0.f, 12), 0.f, float(ROOMS)));
			const u32 pieces = static_cast<u32>(std::clamp(get(0.f, 28), 0.f, float(MOST_PIECES)));
			const float scale = get(0.f, 44);
			if (count == 0 || !(scale > 0 && scale < 1))
				return false;
			// The game looks straight down, without any depth. Its picture is 224 lines high.
			const float across = .8f * scale, down = .46666667f * 2 * scale;

			std::vector<std::pair<u32, u32>> order; // the area and the room's place in the file
			for (u32 i = 0; i < count; i++)
				order.emplace_back(get(u16{}, AREA_LIST + i * 2), i);
			std::ranges::sort(order);
			const auto bit = [&](u32 area) {
				const auto found = std::ranges::find(order, area, &std::pair<u32, u32>::first);
				return found == order.end() ? 0u : 1u << (found - order.begin());
			};

			std::vector<std::array<float, 4>> rooms;
			std::vector<std::array<float, 5>> outlines;
			std::vector<std::array<float, 7>> floors;
			for (u32 room = 0; room < count; room++)
			{
				const u32 number = order[room].second;
				const size_t at = FIRST_ROOM + number * ROOM_SIZE, corners = at + 8;
				const float x = 256 + get(0.f, number * 16) * across, y = 224 + get(0.f, number * 16 + 8) * down;
				rooms.push_back({x, y, across, down});
				const u32 corner_count = get(u16{}, at), triangles = get(u16{}, at + 2), squares = get(u16{}, at + 4), lines = get(u16{}, at + 6);
				const size_t faces = corners + corner_count * 12, end = faces + (triangles + squares) * 8;
				if (end + lines * 4 > at + ROOM_SIZE)
					return false;
				// The place of a corner that a face or a line names.
				const auto put = [&](auto& row, u32 to, size_t name) {
					const size_t corner = corners + get(u16{}, name) * 12;
					row[to] = x + get(0.f, corner) * across;
					row[to + 1] = y + get(0.f, corner + 8) * down;
				};
				const auto add_floor = [&](size_t face, std::array<u32, 3> names) {
					floors.push_back({float(room)});
					for (u32 i = 0; i < 3; i++)
						put(floors.back(), 1 + i * 2, face + names[i] * 2);
				};
				for (u32 i = 0; i < triangles + squares; i++)
				{
					add_floor(faces + i * 8, {0, 1, 2});
					if (i >= triangles)
						add_floor(faces + i * 8, {1, 2, 3});
				}
				for (u32 i = 0; i < lines; i++)
				{
					outlines.push_back({float(room)});
					put(outlines.back(), 1, end + i * 4);
					put(outlines.back(), 3, end + i * 4 + 2);
				}
			}

			struct Piece
			{
				u16 area; // of its room, with the lowest part of a second one above it
				s16 u, v, width, height, x, y, order, sheet;
			};
			static_assert(sizeof(Piece) == PIECE_SIZE);
			std::vector<Piece> all;
			for (u32 i = 0; i < pieces; i++)
			{
				// These do not show for Heihachi, on any map.
				if (hero != 3 || (i != 13 && i != 14 && i != 28))
					all.push_back(get(Piece{}, PIECES + i * PIECE_SIZE));
			}
			std::ranges::stable_sort(all, {}, &Piece::order);
			std::vector<std::array<float, 9>> cuts;
			for (const Piece& p : all)
			{
				const u32 second = p.area >> 12;
				const u32 needed = bit(p.area & 0xfff) | (second ? bit((p.area & 0xf00) | second) : 0);
				cuts.push_back({float(needed), float(p.order > 0), float(p.sheet), float(p.u), float(p.v), float(p.width), float(p.height), float(p.x), float(p.y)});
			}
			return PublishNumbers(publish, "rooms", rooms) && PublishNumbers(publish, "outlines", outlines) && PublishNumbers(publish, "floors", floors) &&
				   PublishNumbers(publish, "pieces", cuts);
		}

		bool PublishSamurai(const SectorReader& read, s32 scene, const Publish& publish)
		{
			const OnimushaArchive files(read, FILES);
			const u32 map = scene & 0xff, hero = scene >> SAMURAI_HERO_SHIFT;
			if (!files || hero >= std::size(ARM_ICONS))
				return false;
			if (map < MAPS)
			{
				const Buffer file = files.File(MAP_FILES[map]);
				const Buffer sheets = PartOfOnimusha(file, MAP_SHEETS);
				if (!PublishMapForm(PartOfOnimusha(file, MAP_FORM), hero, publish) || !PublishOnimushaStill(PartOfOnimusha(file, MAP_GROUND), "ground", publish) ||
					!PublishOnimushaPicture(sheets, 0, "sheet0", publish) || !PublishOnimushaPicture(sheets, 1, "sheet1", publish) ||
					!PublishOnimushaPicture(sheets, 2, "sheet2", publish))
					return false;
			}
			return PublishOnimushaPicture(PartOfOnimusha(files.File(GAUGE_FILE), GAUGES), 0, "frame", publish, FRAME_COLOURS[hero]) &&
				   PublishOnimushaIcons(files, ARM_ICONS[hero], "arms", publish);
		}

		/// What is the same on every map and for each hero. The icons of the things lie all over the archive.
		bool PublishSamuraiThings(const SectorReader& read, const Publish& publish)
		{
			const OnimushaArchive files(read, FILES);
			if (!files)
				return false;
			const Buffer gauge = PartOfOnimusha(files.File(GAUGE_FILE), GAUGES);
			std::vector<u16> things;
			std::vector<std::array<float, 1>> numbers;
			for (const auto& icon : THING_ICONS)
			{
				things.push_back(icon.file);
				numbers.push_back({float(icon.thing)});
			}
			return PublishOnimushaPicture(gauge, 0, "stones", publish, 8) && PublishOnimushaPicture(gauge, 0, "signs", publish, 3) &&
				   PublishOnimushaPicture(gauge, 0, "bars", publish, 2) &&
				   PublishOnimushaPicture(PartOfOnimusha(files.File(LETTER_FILE), 0x20a80), 0, "letters", publish) &&
				   PublishNumbers(publish, "thingnumbers", numbers) && PublishOnimushaIcons(files, things, "things", publish);
		}
	} // namespace

	constexpr Panel Onimusha3Panel = {
		.read = ReadOnimusha3,
		.memory = {},
		.disc = PublishSamurai,
		.switches = Onimusha3Switches,
		.lasting = PublishSamuraiThings,
	};
} // namespace GamePanels

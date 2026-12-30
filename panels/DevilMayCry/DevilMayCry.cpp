// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Devil May Cry, the US disc.

#include "GamePanels/DevilMayCryFrame.h"
#include "panels/DevilMayCry/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <string>
#include <utility>

namespace GamePanels
{
	namespace
	{
		constexpr u32 LOOP = 0x752110; // what the game does now
		constexpr u8 LOOP_PLAY = 2;
		constexpr u32 STAGE = 0x752380, ROOM = 0x752384;
		constexpr u32 PLAYER = 0x5b71b0;
		constexpr u32 CAMERA = 0x752ec0; // a pointer

		// Flags of the running game.
		constexpr u32 FLAGS = 0x753e58; // of the program
		constexpr u32 RUNNING = 0x80000000, AT_DOOR = 0x10000000, MENU = 0x00800000, SAVING = 0x00000100;
		constexpr u32 HIDES = 0x753e60, HIDES_TOO = 0x753e64; // what a scene keeps off the screen
		constexpr u32 HOLDS = 0x753e68; // what stands still, and what is not drawn
		constexpr u32 HOLDS_BEFORE_MENU = 0x5af700; // the same, kept while the game's menu is open
		constexpr u32 NO_GAUGES = 0x80;
		constexpr u32 STATE = 0x754130; // of the player
		constexpr u32 IN_FILM = 0x200, FROM_CAMERA = 0x2000, CHANGED = 0x8000;
		constexpr u32 IN_EVENT = 0x9a3795;

		constexpr u32 STORY = 0x754140; // the flags of the story, 32 to a word
		constexpr u32 LOCKS = 0x7541f4; // the flags of the doors

		constexpr u32 MISSION = 0x754014, MISSIONS = 23;
		constexpr u32 SECRET_MISSION = 0x75421c, IN_SECRET_MISSION = 0x754222, SECRET_MISSIONS = 12;
		// The numbers of the missions' pictures: first the missions, two of them more than once, then the secret ones.
		// The table of the missions' rooms and that of their goals begin one picture earlier.
		constexpr s32 FIRST_ROOMS_CARD = 15, FIRST_CARD = 16, FIRST_SECRET_CARD = 43;

		constexpr u32 FILES_KNOWN = 0x7546ac; // a word for each foe in the game's files
		constexpr u32 BAG = 0x754240, BAG_COUNT = 0x75422b;

		// The tables of the game's map. They are part of the program.
		constexpr u32 STAGES = 6, ROOMS = 50, FLOORS = 9;
		constexpr u32 MAP_FLOORS = 0x535b18; // the lowest and the highest floor of each part, 12 bytes apart
		constexpr u32 MAP_PIECES = 0x535b60; // a Piece for each part, floor and room
		constexpr u32 MAP_ORIGINS = 0x543250; // where the pieces of a room are, for each part and room
		constexpr u32 MAP_DOORS = 0x543bb0; // DOORS of them for each part
		constexpr u32 MAP_GOALS = 0x549bb0; // up to three for each of the missions' pictures
		constexpr u32 MISSION_ROOMS = 0x542e50; // for each of the missions' pictures a count and the rooms, 32 bytes
		constexpr u32 ROOM_SIZES = 0x549e80; // the corners of each room in the world
		constexpr u32 ROOM_HEIGHTS = 0x54b140; // from which height on he is on the next floor
		constexpr u32 DOORS = 256;

		/// The part of a picture with the outline of a room on one floor.
		struct Piece
		{
			u16 page, palette;
			s32 left, top, right, bottom;
		};
		static_assert(sizeof(Piece) == 20);

		struct Door
		{
			s8 floor;
			u8 unused;
			u16 x, y;
			s8 angle; // in degrees
			u8 size, kind;
			u8 unused_too;
			u16 room, other; // the part of the game in the upper byte
			u8 lock; // the number of its flag
			u8 last;
		};
		static_assert(sizeof(Door) == 16);
		constexpr s8 LAST_DOOR = 15;

		struct Goal
		{
			s8 floor;
			u8 unused;
			u16 x, y;
			u8 stage, last;
		};
		static_assert(sizeof(Goal) == 8);

		/// The garden is one map with two rooms of the part with the ship. The page has them as a part of the garden.
		constexpr bool IsGarden(u32 stage, u32 room) { return stage == 2 || (stage == 5 && (room == 0 || room == 7)); }

		/// The maps of these are drawn at half the size.
		constexpr bool IsHalfSize(u32 stage) { return stage == 2 || stage == 5; }

		constexpr u32 FloorsAt(u32 stage) { return MAP_FLOORS + stage * 12; }
		constexpr u32 PieceAt(u32 stage, u32 floor, u32 room) { return MAP_PIECES + ((stage * FLOORS + floor) * ROOMS + room) * sizeof(Piece); }
		constexpr u32 OriginAt(u32 stage, u32 room) { return MAP_ORIGINS + (stage * ROOMS + room) * 8; }

		/// Rooms where the game writes "Unknown" in place of a map.
		bool IsUnknown(u32 stage, u32 room)
		{
			constexpr std::pair<u8, u8> unknown[] = {
				{1, 0x0d}, {1, 0x21}, {2, 0x14}, {2, 0x19}, {3, 0x14}, {3, 0x27}, {3, 0x2a}, {3, 0x2c},
				{4, 3}, {4, 4}, {4, 9}, {4, 10}, {4, 11}, {5, 12},
			};
			return std::ranges::find(unknown, std::pair<u8, u8>(stage, room)) != std::end(unknown);
		}

		/// Some rooms are there twice, as they are at different times. The map has one of each.
		u32 RoomOnMap(u32 stage, u32 room, bool garden_later)
		{
			struct Same
			{
				u8 stage, room, shown;
			};
			constexpr Same same[] = {{3, 0x1e, 2}, {4, 0x0d, 8}, {5, 6, 4}, {5, 8, 1}, {5, 9, 2}, {5, 10, 3}, {5, 11, 5}};
			constexpr Same later[] = {{2, 0x0e, 9}, {2, 0x10, 4}, {2, 0x11, 0}, {2, 0x12, 1}, {2, 0x13, 0x0d}, {2, 0x18, 5}, {2, 0x1a, 0x15},
				{2, 0x1b, 0x16}, {2, 0x1c, 0x17}, {2, 0x1d, 2}};
			for (const Same& s : garden_later && stage == 2 ? std::span<const Same>(later) : std::span<const Same>(same))
			{
				if (s.stage == stage && s.room == room)
					return s.shown;
			}
			return room;
		}

		/// Which picture stands for a mission.
		s32 CardOf(const Memory& m, u32 mission)
		{
			// The fifth can be tried again, and the last one goes on in a plane.
			if (mission < 5 || (mission == 5 && !(m.Read(STORY + 4) & 0x1000000)))
				return mission + 15;
			return mission < MISSIONS ? mission + 16 : m.Read(STORY + 16) & 0x1000 ? 40 : 39;
		}

		/// The place of the devil arm in the game's menu, which goes by its kind and by which one of that kind it is: the Force Edge,
		/// Alastor, Ifrit, the Force Edge in its true form, and Alastor in the hands of another.
		u32 ArmOf(u32 kind, u32 which)
		{
			switch (kind)
			{
				case 0:
					return which == 2 ? 4 : 1;
				case 1:
					return 2;
				case 4:
					return which == 1 ? 3 : 0;
				default:
					return 3;
			}
		}

		/// Where in the game's files the foe with this number is, or -1. These are all that the game gives a bar.
		s32 FileOf(u32 foe)
		{
			constexpr std::pair<u8, s8> files[] = {{0x00, 8}, {0x05, 12}, {0x06, 12}, {0x17, 19}, {0x1a, 10}, {0x1b, 19}, {0x1d, 17}};
			const auto file = std::ranges::find(files, foe, &std::pair<u8, s8>::first);
			return file != std::end(files) ? file->second : -1;
		}

		/// Which of the goals of a mission is the one now.
		u32 GoalOf(const Memory& m, s32 card)
		{
			struct Step
			{
				s32 card;
				u32 word, flag;
			};
			constexpr Step steps[] = {{0x13, 0, 0x100000}, {0x15, 0x14, 4}, {0x19, 0xc, 2}, {0x1f, 8, 0x20000000}, {0x20, 4, 0x2000}, {0x23, 0xc, 0x10000}};
			const auto step = std::ranges::find(steps, card, &Step::card);
			return step != std::end(steps) && (m.Read(STORY + step->word) & step->flag) ? 1 : 0;
		}

		/// The outline of the garden's first room changes with the story, and comes back once. The second one is beside the first.
		bool HasOtherOutline(const Memory& m)
		{
			const u32 later = m.Read(STORY + 4);
			return !(m.Read(STORY) & 0x8000) || ((later & 0x80000) && !(later & 0x2000));
		}
		constexpr s32 OTHER_OUTLINE = 49;

		float Turned(float angle)
		{
			constexpr float turn = 2 * std::numbers::pi_v<float>;
			return angle - turn * std::floor(angle / turn);
		}

		/// Fills in where he is on the map.
		void ReadPlace(const Memory& m, Frame& f, u32 stage, u32 room, u32 state)
		{
			DevilMayCryFrame panel{f};
			// Where he flies the game goes by the camera.
			const u32 camera = m.Object(CAMERA), at = (state & FROM_CAMERA) && camera ? camera + 0x190 : PLAYER + 0x120;
			const float x = m.Read<float>(at), height = m.Read<float>(at + 4), z = m.Read<float>(at + 8);
			float angle = -m.Read<float>(PLAYER + 0xd4);

			const s32 lowest = m.Read<s8>(FloorsAt(stage)), highest = m.Read<s8>(FloorsAt(stage) + 1);
			if (highest < lowest || highest - lowest >= s32(FLOORS))
				return;
			s32 floor = 0;
			for (u32 i = 0; i < 10; i++)
			{
				const float from = m.Read<float>(ROOM_HEIGHTS + ((stage * ROOMS + room) * 10 + i) * 4);
				if (from == -1 || !(height >= from))
					break;
				floor = i;
			}
			floor = std::min(floor, highest - lowest);

			const float left = m.Read<float>(ROOM_SIZES + (stage * ROOMS + room) * 16), bottom = m.Read<float>(ROOM_SIZES + (stage * ROOMS + room) * 16 + 4);
			const float right = m.Read<float>(ROOM_SIZES + (stage * ROOMS + room) * 16 + 8), top = m.Read<float>(ROOM_SIZES + (stage * ROOMS + room) * 16 + 12);
			const Piece piece = m.Read<Piece>(PieceAt(stage, floor, room));
			const float scale = IsHalfSize(stage) ? 5.f : 2.5f;
			const float wide = (piece.right - piece.left) * scale, high = (piece.bottom - piece.top) * scale;
			float across = (x - (left + right) / 2) / (right - left), down = (z - (bottom + top) / 2) / (bottom - top);
			if (!(std::abs(across) < 4 && std::abs(down) < 4 && std::abs(angle) < 100 && wide >= 0 && wide < 2000 && high >= 0 && high < 2000))
				return;
			// These rooms lie across on the map.
			if (stage == 5 || (stage == 2 && room == 7))
			{
				across = std::exchange(down, -across);
				angle -= std::numbers::pi_v<float> / 2;
			}
			const s32 origin_x = m.Read<s32>(OriginAt(stage, room)), origin_y = m.Read<s32>(OriginAt(stage, room) + 4);
			if (std::abs(origin_x) > 5000 || std::abs(origin_y) > 5000)
				return;
			panel.room() = stage << 8 | RoomOnMap(stage, room, m.Read(STORY + 4) & 0x40);
			panel.storey() = lowest + floor;
			panel.east() = std::lround((origin_x + wide * (across + .5f)) * 10);
			panel.north() = std::lround((origin_y + high * (down + .5f)) * 10);
			panel.facing() = std::lround(Turned(angle + std::numbers::pi_v<float>) * 180 / std::numbers::pi_v<float>) % 360;
		}

		bool ReadDevilMayCry(const Memory& m, Frame& f)
		{
			DevilMayCryFrame panel{f};
			const u32 flags = m.Read(FLAGS), state = m.Read(STATE);
			if (!(flags & RUNNING) || m.Read<u8>(LOOP) != LOOP_PLAY || (flags & AT_DOOR) || (state & IN_FILM))
				return false;
			// The game's own test before it draws its gauges. In its menu it takes them off by one of these flags.
			const bool in_menu = flags & MENU;
			if (in_menu && (flags & SAVING))
				return false;
			const u32 holds = m.Read(in_menu ? HOLDS_BEFORE_MENU : HOLDS);
			if ((m.Read(HIDES) & 0x40000000) || (m.Read(HIDES_TOO) & 0x20) || (holds & NO_GAUGES) || m.Read<u8>(IN_EVENT) != 0)
				return false;

			const u32 stage = m.Read(STAGE), room = m.Read(ROOM);
			const u32 mission = m.Read<u8>(MISSION);
			if (stage < 1 || stage >= STAGES || room >= ROOMS || mission < 1 || mission > MISSIONS)
				return false;
			// The map and its goal stay those of the mission while a secret one runs.
			const s32 mission_card = CardOf(m, mission);
			const u32 secret = m.Read<u8>(IN_SECRET_MISSION) == 1 ? m.Read(SECRET_MISSION) : 0;
			if (secret > SECRET_MISSIONS)
				return false;
			const s32 card = secret ? FIRST_SECRET_CARD + static_cast<s32>(secret) - 1 : mission_card;

			const s32 health = m.Read<s16>(PLAYER + 0x10a6), capacity = m.Read<s16>(PLAYER + 0x143c);
			const s32 trigger = m.Read<s16>(PLAYER + 0x1442), runes = m.Read<u8>(0x754615);
			if (capacity <= 0 || capacity > 5000 || health > capacity || runes > 10 || trigger < 0 || trigger > runes * 120)
				return false;
			const s32 orbs = m.Read<s32>(0x754624);
			const u32 arm = m.Read<u8>(PLAYER + 0x1440), gun = m.Read<u8>(PLAYER + 0x14a0);
			if (orbs < 0 || orbs > 999999999 || arm > 4 || gun > 5)
				return false;

			const u32 things = m.Read<u8>(BAG_COUNT);
			if (things > 64)
				return false;
			u32 keys = 0;
			for (u32 i = 0; i < things; i++)
			{
				const u32 group = m.Read<u8>(BAG + i * 4), number = m.Read<u8>(BAG + i * 4 + 1);
				const s32 count = m.Read<s16>(BAG + i * 4 + 2);
				if (count <= 0 || group > 7)
					continue;
				if (group == 0)
					panel.weapons() |= number < 10 ? 1 << number : 0;
				else if (group == 2 && number >= 10 && number < 14)
					panel.itemCount(number - 10) = count;
				else if (keys < DANTE_KEYS_MOST)
					panel.key(keys++) = group << 8 | number;
			}
			panel.itemCount(4) = m.Read<u16>(0x754610);
			panel.itemCount(5) = std::clamp(m.Read<s32>(0x754628), 0, 4);

			// The map has the rooms of all missions up to this one.
			panel.room() = -1;
			panel.goalFloor() = DANTE_NO_GOAL;
			if (!IsUnknown(stage, room))
			{
				ReadPlace(m, f, stage, room, state);
				const Goal goal = m.Read<Goal>(MAP_GOALS + ((mission_card - FIRST_ROOMS_CARD) * 3 + GoalOf(m, mission_card)) * sizeof(Goal));
				if (goal.stage == (IsGarden(stage, room) ? 2 : stage))
				{
					panel.goalX() = goal.x;
					panel.goalY() = goal.y;
					panel.goalFloor() = goal.floor;
				}
				for (u32 i = 0; i < DANTE_LOCK_WORDS; i++)
					panel.doorLocks(i) = m.Read<s32>(LOCKS + i * 4);
			}

			// The bar of a foe, which the game has for the great ones only.
			const u32 foe = m.Object(0x9ee4cc);
			if (m.Read<u8>(0x9ee4d4) == 1 && foe)
			{
				const s32 left = m.Read<s16>(foe + 0x10a6), most = m.Read<s16>(0x9ee4d2);
				if (most > 0 && left <= most)
				{
					panel.foeHealth() = std::max(left, 0);
					panel.foeCapacity() = most;
					// The game's menu has the name only after a first meeting.
					const s32 file = FileOf(m.Read<u8>(foe + 0x12));
					panel.foe() = file >= 0 && m.Read(FILES_KNOWN + file * 4) != 0 ? file + 1 : 0;
				}
			}

			const bool counts = !(holds & 0x80008000);
			const s32 clock = m.Read<s32>(0x5b0a6c);
			panel.timeLeft() = counts && (m.Read<u8>(0x5b0a63) & 1) && clock >= 0 && clock < 60 * 60 * 60 ? clock * 100 / 60 : -1;
			const s32 tally = m.Read<s32>(0x5b0a70);
			panel.tally() = (m.Read<u8>(0x5b0a65) & 1) && m.Read<u8>(0x5b0a66) == 0 && tally >= 0 && tally < 1000 ? tally : -1;

			const u32 word = m.Read<u8>(0x9ee4f2);
			panel.style() = m.Read<u8>(0x9ee4ed) == 1 && word < 5 ? word + 1 : 0;
			panel.health() = std::max(health, 0);
			panel.capacity() = capacity;
			// With the Force Edge he does not change, and the game shows no runes.
			if (arm != 4)
			{
				panel.magic() = trigger;
				panel.magicCap() = runes * 120;
			}
			panel.triggered() = (state & CHANGED) != 0;
			panel.money() = orbs;
			panel.held() = ArmOf(arm, m.Read<u8>(PLAYER + 0x14a4));
			panel.equipped() = gun;
			panel.powers() = m.Read<s32>(0x754618);
			panel.inMenu() = in_menu;
			const u32 map = !IsGarden(stage, room) ? stage : 2 | (HasOtherOutline(m) ? DANTE_OTHER_OUTLINE : 0);
			panel.setCard(card);
			panel.setMap(map);
			panel.setMission(mission_card - FIRST_ROOMS_CARD);
			return true;
		}

		/// Words of the program that nothing writes to: the places of the gauges on the game's screen. The runes have theirs in the code,
		/// so these are taken off through the table of their pictures, where one that ends where it begins has no width. A great foe's bar
		/// has its place in the code too, but not its size by its picture: it gets a clear part of the picture instead.
		std::vector<Switch> DevilMayCrySwitches(const Memory& m)
		{
			constexpr u32 all = 0xffffffff, away = 1500, clear = 200, bars = Bit(Item::Health) | Bit(Item::Magic);
			// First each of the ten in its colour, then its bright middle.
			constexpr u32 RUNES = 0x5352a4, WIDTH = 35;
			constexpr u8 left[] = {112, 112, 147, 182, 217, 0, 35, 70, 105, 140, 175, 210, 0, 35, 70, 105, 140, 175, 210, 0};
			constexpr auto words = [&] {
				// The bar has one place for its lower part, one for the upper part and one for it alone. The dragon's head goes with it.
				constexpr Switch places[] = {
					{bars, 0x535580, all, away, 8},
					{bars, 0x535588, all, away, 24},
					{bars, 0x535590, all, away, 0},
					{Bit(Item::Money), 0x5355e8, all, away, 622},
					{Bit(Item::Style), 0x535688, all, away, 420},
					{Bit(Item::Clock), 0x4fbaa4, all, std::bit_cast<u32>(1500.f), std::bit_cast<u32>(100.f)},
					{Bit(Item::Foe), 0x535560, all, clear, 0},
					{Bit(Item::Foe), 0x535568, all, clear, 24},
					// Its filling: the game repeats the first 64 dots of the picture for that, so it takes a clear one there.
					{Bit(Item::Foe), 0x535570, all, 36, 0},
					{Bit(Item::Foe), 0x535574, all, 38, 24},
					{Bit(Item::Foe), 0x535578, all, 36, 154},
					{Bit(Item::Foe), 0x53557c, all, 38, 34},
				};
				std::array<Switch, std::size(places) + std::size(left)> all_words{};
				std::ranges::copy(places, all_words.begin());
				for (u32 i = 0; i < std::size(left); i++)
					all_words[std::size(places) + i] = {bars, static_cast<u32>(RUNES + i * sizeof(Piece) + offsetof(Piece, right)), all, left[i], left[i] + WIDTH};
				return all_words;
			}();
			return FixedSwitches(m, words);
		}

		constexpr DiscPicture DEVIL_MAY_CRY_PICTURES[] = {
			{{1071841, 88384, 0xe04064ac}, {"mist", 256, 256, 8, Layout::Linear, 0x540, 0x15540}},
			{{1071884, 33280, 0x5ab59a84}, {"menu", 256, 256, 4, Layout::Linear, 0x180, 0x8180}},
			{{1056335, 32992, 0xbee1c631}, {"arms0", 256, 256, 4, Layout::Linear, 0x60, 0x8060}},
			{{1056351, 33184, 0xb959da3e}, {"arms1", 256, 256, 4, Layout::Linear, 0x120, 0x8120}},
			{{1056367, 67040, 0xb3753fe8}, {"arms2", 256, 256, 8, Layout::Linear, 0x1e0, 0x101e0}},
			{{1056399, 18976, 0x25d7758b}, {"arms3", 256, 64, 8, Layout::Linear, 0x620, 0x4620}},
			{{1058846, 67232, 0x224ff866}, {"things0", 256, 256, 8, Layout::Linear, 0x2a0, 0x102a0}},
			{{1058911, 66656, 0x63db982a}, {"things1", 256, 256, 8, Layout::Linear, 0x60, 0x10060}},
			{{1060281, 66720, 0xfc8a780f}, {"things2", 256, 256, 8, Layout::Linear, 0x60, 0x10060}},
			{{1060427, 66720, 0x26ff4f72}, {"things3", 256, 256, 8, Layout::Linear, 0x60, 0x10060}},
			{{1060103, 32992, 0x7b988e1c}, {"foes0", 256, 256, 4, Layout::Linear, 0x60, 0x8060}},
			{{1060119, 33184, 0x5862c8fe}, {"foes1", 256, 256, 4, Layout::Linear, 0x120, 0x8120}},
			{{1060135, 33376, 0x7e0dac05}, {"foes2", 256, 256, 4, Layout::Linear, 0x1e0, 0x81e0}},
			{{1071917, 131280, 0x7ec67b29}, {"moves", 512, 512, 4, Layout::Linear, 0x50, 0x20050}},
		};

		/// The file with the pictures of the gauges: three of them, sent to the GS as they are, and four palettes.
		constexpr Extent COCKPIT = {1053475, 201568, 0x8f9d0250}, FOE_COCKPIT = {1066295, 67040, 0x9537ef30};

		/// The part of the program with the tables of the map, and which address its first byte has.
		constexpr Extent TABLES = {2806, 101008, 0x2aca6ca5};
		constexpr u32 TABLES_AT = 0x535580;

		/// The pictures of each part's map.
		constexpr Extent MAPS[] = {
			{1107856, 434560, 0xb698a65b}, {1108246, 362096, 0x01e6811c}, {1108069, 361312, 0x23beb2c3}, {1108423, 197600, 0x5550e731}};
		constexpr u32 MAP_OF[STAGES] = {0, 0, 1, 2, 3, 1};

		/// The picture that the game shows before each mission, with its number, its name and what there is to do.
		constexpr u32 CARDS = 1071982, CARD_SECTORS = 114, CARD_SIZE = 0x38440;
		constexpr u32 CARD_CHECKSUMS[] = {
			0xec73adbe, 0x73b8bcb5, 0x8826df3a, 0x5da3893a, 0xecf990d1, 0xfee455a1, 0x67b32c01, 0x81533399, 0xff174b7a, 0x290cd932,
			0xd0cf012d, 0x2fd90114, 0x4d47a18a, 0xbc146f63, 0x6a919b1e, 0x3966542d, 0x9993f71a, 0x55e7688e, 0xe3033a88, 0x99847c28,
			0x2bf6b928, 0xb876a986, 0x4a4521a3, 0x8f3d6373, 0x66c8cd9d, 0x66c8cd9d, 0x7c735dbb, 0xb6e65963, 0xe17ba913, 0x4c6e50ed,
			0x76a83590, 0x09fec532, 0x0a930b1e, 0xfb025563, 0xd4d5107e, 0x992953b8, 0x590e7cca, 0x843e65a2, 0x44f2975a,
		};
		static_assert(std::size(CARD_CHECKSUMS) == FIRST_SECRET_CARD + SECRET_MISSIONS - FIRST_CARD);

		bool PublishCockpit(const SectorReader& read, const Publish& publish)
		{
			struct Part
			{
				const char* name;
				const Extent& file;
				u32 pictures, picture, palette; // how many pictures the file has, and the numbers of this one and of its palette
			};
			constexpr Part parts[] = {
				{"bar", COCKPIT, 3, 0, 0}, {"runes", COCKPIT, 3, 0, 1}, {"orbs", COCKPIT, 3, 1, 2}, {"words", COCKPIT, 3, 2, 3}, {"foe", FOE_COCKPIT, 1, 0, 0}};
			const Buffer files[] = {Read(read, COCKPIT), Read(read, FOE_COCKPIT)};
			constexpr u32 side = 16, row = side * 4;
			for (const Part& part : parts)
			{
				const Buffer& data = files[&part.file == &FOE_COCKPIT];
				if (data.empty())
					return false;
				// Decode wants the palette as a part of a page, where the next row of 16 is 64 colours further on.
				std::array<u8, row * 4 * side> palette{};
				for (u32 y = 0; y < side; y++)
					std::memcpy(&palette[y * row * 4], &data[0x1e0 + part.pictures * 0x10000 + part.palette * 0x480 + y * row], row);
				const Texture texture = {part.name, 256, 256, 8, Layout::Pages, 0, 0};
				if (!Decode(texture, Bytes(data).subspan(0xe0 + part.picture * 0x10000, 0x10000), palette, publish))
					return false;
			}
			return true;
		}

		/// What the page needs of the map, as numbers: "rooms" has for each piece the room, the floor, 0 for one of an earlier mission,
		/// 1 for this one's and 2 for where this one leads, the number of its picture, the place there and the place on the map.
		/// "doors" has for each the floor, the place, half of its length across and down, the colour and the number of its lock.
		bool PublishMap(const SectorReader& read, s32 now, u32 stage, bool other_outline, const Publish& publish)
		{
			const Buffer tables = Read(read, TABLES);
			if (tables.empty())
				return false;
			const auto get = [&]<typename T>(T, u32 address) {
				T value;
				std::memcpy(&value, &tables[address - TABLES_AT], sizeof(T));
				return value;
			};
			const auto rooms_of = [&](s32 mission) {
				std::vector<u16> rooms(std::min<u16>(get(u16{}, MISSION_ROOMS + mission * 32), 15));
				for (u32 i = 0; i < rooms.size(); i++)
					rooms[i] = get(u16{}, MISSION_ROOMS + mission * 32 + 2 + i * 2);
				return rooms;
			};

			// Which rooms the game's map has while he is in this part.
			const auto on_map = [&](u16 id) {
				const u32 part = id >> 8, room = id & 0xff;
				if (room >= ROOMS)
					return false;
				switch (stage)
				{
					case 1:
						return part == 1;
					case 2:
						return part == 2 || (part == 5 && (room == 0 || room == 7));
					case 3:
						return part == 3 && room != 0x1e && room != 0x27 && room != 0x2a && room != 0x2c;
					case 4:
						return part == 4 && room != 4 && room != 13;
					default:
						return part == 5 && room != 0 && room != 6 && room != 7 && room != 8 && room != 9 && room != 10 && room != 11;
				}
			};
			struct RoomPiece
			{
				float room, floor, kind, page, left, top, right, bottom, x, y, x2, y2;
			};
			std::vector<RoomPiece> pieces;
			std::vector<u16> done;
			const s32 lowest = get(s8{}, FloorsAt(stage)), highest = get(s8{}, FloorsAt(stage) + 1);
			for (s32 mission = now; mission > 0; mission--)
			{
				const std::vector<u16> rooms = rooms_of(mission);
				for (const u16 id : rooms)
				{
					if (std::ranges::find(done, id) != done.end())
						continue;
					done.push_back(id);
					if (!on_map(id))
						continue;
					const u32 part = id >> 8, room = id & 0xff;
					const float x = get(s32{}, OriginAt(part, room)), y = get(s32{}, OriginAt(part, room) + 4);
					const float scale = IsHalfSize(stage) ? 5.f : 2.5f;
					for (s32 floor = lowest; floor <= highest; floor++)
					{
						const Piece p = get(Piece{}, PieceAt(part, floor - lowest, room));
						const float wide = p.right - p.left, high = p.bottom - p.top;
						if (wide <= 0 || high <= 0)
							continue;
						const s32 further = other_outline && part == 2 && room == 0 ? OTHER_OUTLINE : 0;
						pieces.push_back({float(part << 8 | room), float(floor), mission != now ? 0.f : id == rooms.front() ? 2.f : 1.f, float(p.page),
							float(p.left + further), float(p.top), float(p.right + further), float(p.bottom), x, y, x + wide * scale, y + high * scale});
					}
				}
			}

			struct DoorLine
			{
				float floor, x, y, across, down, kind, lock;
			};
			std::vector<DoorLine> lines;
			const std::vector<u16> rooms = rooms_of(now);
			for (u32 i = 0; i < DOORS; i++)
			{
				const Door door = get(Door{}, MAP_DOORS + (stage * DOORS + i) * sizeof(Door));
				if (door.floor == LAST_DOOR)
					break;
				const auto in_mission = [&](u16 id) { return std::ranges::find(rooms, id) != rooms.end(); };
				const auto on_map_of_ship = [](u16 id) { return !IsGarden(id >> 8, id & 0xff); };
				if ((!in_mission(door.room) && !in_mission(door.other)) || (stage == 5 && !(on_map_of_ship(door.room) && on_map_of_ship(door.other))))
					continue;
				const float half = 6.25f * (door.size < 3 ? door.size + 1 : 1), angle = door.angle * std::numbers::pi_v<float> / 180;
				lines.push_back({float(door.floor), float(door.x), float(door.y), half * std::cos(angle), -half * std::sin(angle), float(door.kind), float(door.lock)});
			}
			return PublishNumbers(publish, "rooms", pieces) && PublishNumbers(publish, "doors", lines);
		}

		bool PublishScene(const SectorReader& read, s32 scene, const Publish& publish)
		{
			const s32 card = scene & 0xff;
			const u32 map = scene >> DANTE_STAGE_SHIFT & 0xff, stage = map & ~DANTE_OTHER_OUTLINE;
			const s32 mission = scene >> DANTE_MISSION_SHIFT;
			if (card < FIRST_CARD || card >= FIRST_CARD + s32(std::size(CARD_CHECKSUMS)) || stage < 1 || stage >= STAGES || mission < 1 || mission > 25)
				return true;
			if (!PublishCockpit(read, publish))
				return false;
			const Buffer picture = Read(read, {CARDS + card * CARD_SECTORS, CARD_SIZE, CARD_CHECKSUMS[card - FIRST_CARD]});
			if (picture.empty() || !PublishTim2(picture, "card", publish))
				return false;

			const Buffer maps = Read(read, MAPS[MAP_OF[stage]]);
			if (maps.empty())
				return false;
			// The titles, the floors and the signs, then the rooms.
			const u32 count = Word(maps.data());
			for (u32 i = 0; i < count && i < 16; i++)
			{
				const u32 at = Word(&maps[4 + i * 4]);
				const std::string name = i < 3 ? "title" + std::to_string(i) : "map" + std::to_string(i - 3);
				if (at >= maps.size() || !PublishTim2(Bytes(maps).subspan(at), name.c_str(), publish))
					return false;
			}
			return PublishMap(read, mission, stage, map & DANTE_OTHER_OUTLINE, publish);
		}
	} // namespace

	constexpr Panel DevilMayCryPanel = {
		.read = ReadDevilMayCry,
		.memory = {},
		.pictures = DEVIL_MAY_CRY_PICTURES,
		.disc = PublishScene,
		.switches = DevilMayCrySwitches,
	};
} // namespace GamePanels

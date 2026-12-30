// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Resident Evil 4, the US disc and the European one. The European program has all its own values 0x280 bytes farther on.

#include "GamePanels/ResidentEvil4Frame.h"
#include "panels/ResidentEvil4/Layout.h"
#include "GamePanels/ModelPicture.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <numbers>
#include <string>
#include <utility>

namespace GamePanels
{
	namespace
	{
		/// The game's memory, and by how much its program has its own values farther on than the US one. The addresses here are the
		/// US ones. What pointers lead to is read as it is.
		struct Program : Memory
		{
			u32 moved;

			template <typename T = u32>
			T Own(u32 address) const
			{
				return Read<T>(address + moved);
			}
			u32 OwnObject(u32 address) const { return Object(address + moved); }
		};
		constexpr u32 US = 0, EUROPE = 0x280;

		/// What the game keeps for the whole of a run: a pointer to it, and where it always is.
		constexpr u32 GLOBALS_POINTER = 0x325308, GLOBALS = 0x425ba0;
		constexpr u32 ROOM = GLOBALS + 0x7eb8, MONEY = GLOBALS + 0x7ecc;
		constexpr u32 HEALTH = GLOBALS + 0x7ed6; // four numbers: his health, the most of it, hers, and the most of hers
		constexpr u32 PLAYED = GLOBALS + 0x7eea; // who is played: 0 for Leon
		constexpr u32 FLAGS = GLOBALS + 0x8200; // of the story, the highest bit of each word first
		constexpr u32 PLAYER = 0x4203d0, PARTNER = 0x4203d4; // pointers to the persons
		constexpr float LONGEST_WAY = 1e6f; // from the origin of a room

		/// The game's own display: the groups there are, the groups that are not to be drawn, and its elements.
		constexpr u32 DISPLAY_MADE = 0x425a38, DISPLAY_HIDDEN = 0x425a58, DISPLAY_ELEMENTS = 0x425a78;
		constexpr u32 HEALTH_GROUP = 0x40000000;

		constexpr u32 ITEM_IN_HAND = 0x3ce154, ITEMS = 0x3ce15c, ITEMS_SIZE = 384;
		constexpr u32 CASE_SIZE = 0x4178af;
		constexpr struct
		{
			s32 columns, rows;
		} CASES[] = {{10, 6}, {11, 7}, {12, 8}, {15, 8}};

		/// How the game keeps an item.
		struct Carried
		{
			u16 number, count;
			u8 used, owner; // used: bit 0
			u16 levels; // of a weapon's upgrades, the one of its capacity in the highest four bits
			u16 rounds; // in a weapon, times 8
			s8 x, y; // the middle of the item in the case, in halves of a square, from the middle of the first one
			s8 turn; // quarters of a turn clockwise, and from 4 on with left and right changed before that
			u8 in_case;
		};
		static_assert(sizeof(Carried) == 14);

		/// How large each item is in the case: its number and its columns and rows, up to a number of 0xffff.
		constexpr u32 SIZES = 0x326de8, SIZES_STEP = 0x58, SIZES_COUNT = 64;

		/// The weapons: the number of the item, the number of its rounds, and how many it holds at each level.
		constexpr u32 WEAPONS = 0x3a99c0, WEAPONS_STEP = 22, WEAPONS_COUNT = 43;
		constexpr u16 ENDLESS = 0x8000;

		/// The rooms: for each of the eight groups a list of them, 12 bytes for each, and what is saved of each.
		constexpr u32 ROOM_LISTS = 0x32a7b8, ROOM_GROUPS = 8, SAVED_ROOMS = 0x45621c, SAVED_ROOM_SIZE = 0xd8;

		constexpr u32 GOAL = 1, MERCHANTS = 2, TYPEWRITERS = 4;

		struct Area
		{
			u32 size, crc; // of its file
			u8 map_flag; // of the story: he has the map
			u8 marks; // the kinds of marks it has
			std::span<const u16> rooms; // in the order of the file
			std::span<const u8> goals = {}; // flags of the story: each moves the goal to the next mark
		};

		constexpr u16 ROOMS_1[] = {0x100, 0x101, 0x102, 0x103, 0x104, 0x105, 0x106, 0x107, 0x108, 0x109, 0x10a, 0x10b, 0x10c,
			0x10d, 0x10e, 0x10f, 0x117, 0x11c, 0x11d, 0x11e, 0x11f, 0x200};
		constexpr u16 ROOMS_2[] = {0x200, 0x201, 0x202, 0x203, 0x204, 0x205, 0x206, 0x207, 0x208, 0x209, 0x20a, 0x20b, 0x20c,
			0x20d, 0x20e, 0x20f, 0x210, 0x211, 0x212, 0x213, 0x214, 0x215, 0x216, 0x217, 0x218, 0x219, 0x222, 0x814};
		constexpr u16 ROOMS_3[] = {0x21d, 0x220, 0x221, 0x223, 0x224, 0x225, 0x226, 0x227, 0x228, 0x229, 0x22a};
		constexpr u16 ROOMS_4[] = {0x21a, 0x21b};
		constexpr u16 ROOMS_5[] = {0x300};
		constexpr u16 ROOMS_6[] = {0x301, 0x303, 0x304, 0x305, 0x306};
		constexpr u16 ROOMS_7[] = {0x306, 0x307, 0x308, 0x309, 0x30a, 0x30b, 0x30c, 0x30e};
		constexpr u16 ROOMS_8[] = {0x310, 0x311, 0x312, 0x30d, 0x30f, 0x334};
		constexpr u16 ROOMS_9[] = {0x315, 0x316, 0x317, 0x318, 0x31a, 0x31b, 0x31d, 0x31c, 0x320, 0x321, 0x325, 0x326, 0x327};
		constexpr u16 ROOMS_10[] = {0x329, 0x330, 0x331, 0x332, 0x333};

		constexpr u8 GOALS_1[] = {17, 18, 19, 20, 21, 44, 167, 168, 23, 11, 46};
		constexpr u8 GOALS_2[] = {15, 45, 68, 35, 69};
		constexpr u8 GOALS_3[] = {71, 72};
		constexpr u8 GOALS_5[] = {73};
		constexpr u8 GOALS_6[] = {74, 75};
		constexpr u8 GOALS_7[] = {76, 77, 78};
		constexpr u8 GOALS_9[] = {184, 79, 80, 81, 82, 83};
		constexpr u8 GOALS_10[] = {84, 85};

		/// The files of the areas' maps lie one after the other in the disc's archive. This is the number of the first one.
		constexpr u32 FIRST_MAP = 1210;
		constexpr Area AREAS[] = {
			{641024, 0xcbfd838f, 29, GOAL | MERCHANTS | TYPEWRITERS, ROOMS_1, GOALS_1},
			{494816, 0x972afac8, 40, GOAL | MERCHANTS | TYPEWRITERS, ROOMS_2, GOALS_2},
			{257408, 0xf7d6c80d, 40, GOAL | MERCHANTS | TYPEWRITERS, ROOMS_3, GOALS_3},
			{152768, 0x292eb1f2, 40, GOAL, ROOMS_4},
			{53280, 0x582e83fc, 47, GOAL, ROOMS_5, GOALS_5},
			{85920, 0xab54d80e, 47, GOAL | MERCHANTS | TYPEWRITERS, ROOMS_6, GOALS_6},
			{138304, 0x136393e8, 47, GOAL | MERCHANTS | TYPEWRITERS, ROOMS_7, GOALS_7},
			{107136, 0x1f4ea0fb, 47, GOAL | MERCHANTS | TYPEWRITERS, ROOMS_8},
			{434496, 0xfc566078, 47, GOAL | MERCHANTS | TYPEWRITERS, ROOMS_9, GOALS_9},
			{101696, 0xb4bef37a, 47, GOAL | MERCHANTS | TYPEWRITERS, ROOMS_10, GOALS_10},
		};

		struct Size
		{
			s32 columns, rows;
		};

		/// The columns and rows of an item in the case, or none.
		Size SizeOf(const Memory& m, u32 table, u16 item)
		{
			for (u32 i = 0; i < SIZES_COUNT; i++)
			{
				const u32 entry = table + i * SIZES_STEP;
				const u16 number = m.Read<u16>(entry);
				if (number == 0xffff)
					break;
				const s8 columns = m.Read<s8>(entry + 4), rows = m.Read<s8>(entry + 5);
				if (number == item && columns > 0 && rows > 0 && columns <= 10 && rows <= 6)
					return {columns, rows};
			}
			return {};
		}

		struct Load
		{
			u16 kind; // the number of the rounds
			s32 most; // how many it holds, -1 when it never runs out, or 0 for an item that takes none
		};

		/// What a weapon takes. A grenade or a rocket launcher is an item that takes none.
		Load LoadOf(const Program& m, const Carried& item)
		{
			for (u32 i = 0; i < WEAPONS_COUNT; i++)
			{
				const u32 weapon = WEAPONS + m.moved + i * WEAPONS_STEP;
				const u16 kind = m.Read<u16>(weapon + 6);
				if (m.Read<u16>(weapon) != item.number || kind == 0xff)
					continue;
				const u16 most = m.Read<u16>(weapon + 8 + 2 * std::min(item.levels >> 12, 6));
				return {kind, most == ENDLESS ? -1 : std::max<s32>(most, 1)};
			}
			return {};
		}

		/// By how many degrees the map has a room turned.
		float TurnOf(u16 room)
		{
			constexpr u16 QUARTER[] = {0x21a, 0x21b, 0x222, 0x226, 0x227, 0x228, 0x22a};
			if (std::ranges::find(QUARTER, room) != std::end(QUARTER))
				return -90;
			return room == 0x10d ? -40 : room == 0x117 ? -70 : 0;
		}

		bool Flag(const Program& m, u32 number)
		{
			return m.Own(FLAGS + number / 32 * 4) << number % 32 >> 31;
		}

		/// Whether he has been in a room. What is saved of the rooms is in the order of the lists, without the unused ones.
		bool HasEntered(const Program& m, u32 room)
		{
			const u32 saved = m.OwnObject(SAVED_ROOMS);
			u32 index = 0;
			for (u32 group = 0; saved && group < ROOM_GROUPS && group <= room >> 8; group++)
			{
				const u32 list = m.OwnObject(ROOM_LISTS + group * 8), count = m.Own<u16>(ROOM_LISTS + group * 8 + 4);
				for (u32 i = 0; list && i < count && i < 0x100; i++)
				{
					const bool used = m.Read<u8>(list + i * 12);
					if ((group << 8 | i) == room)
						return used && m.Read<u8>(saved + index * SAVED_ROOM_SIZE + 2) & 0x80;
					index += used;
				}
			}
			return false;
		}

		enum class Look
		{
			Hidden,
			NotEntered,
			Entered,
			Sealed,
		};

		/// How the game's own map has a room while he is in another, `here`.
		Look LookOf(const Program& m, const Area& area, u32 room, u32 here)
		{
			// Some rooms are one place at two times. The map has one of them.
			if ((room == 0x217 || (room == 0x227 && here == 0x228) || (room == 0x228 && here == 0x227)) && room != here)
				return Look::Hidden;
			if ((room == 0x30f && here == 0x334) || (room == 0x334 && here == 0x30f))
				return Look::Entered;
			if (room == 0x214 && Flag(m, 33))
				return Look::Hidden;
			const bool entered = HasEntered(m, room);
			if (!entered && !Flag(m, room == 0x814 ? 33 : area.map_flag))
				return Look::Hidden;
			if (room == 0x100 || (room >= 0x104 && room <= 0x107))
			{
				if (Flag(m, 28))
					return Look::Sealed;
			}
			else if (room >= 0x109 && room <= 0x10e && Flag(m, 11))
				return Look::Sealed;
			return entered ? Look::Entered : Look::NotEntered;
		}

		/// The merchants on the map of an area, a bit for each mark. In the first two areas they go from place to place.
		u32 MerchantsOf(const Program& m, s32 area)
		{
			if (area == 2)
				return Flag(m, 88) ? 0xfb : 0x7f;
			if (area != 1)
				return 0xff;
			constexpr struct
			{
				u8 merchant, flag, mark;
			} PLACES[] = {{0, 49, 0}, {1, 49, 5}, {1, 11, 1}, {1, 25, 2}, {2, 49, 6}, {2, 28, 4}, {2, 11, 3}, {3, 11, 7}};
			u32 marks[4] = {};
			for (const auto& place : PLACES)
			{
				if (Flag(m, place.flag))
					marks[place.merchant] = 1u << place.mark;
			}
			return marks[0] | marks[1] | marks[2] | marks[3];
		}

		void ReadMap(const Program& m, Frame& f, float z)
		{
			ResidentEvil4Frame panel{f};
			u32 here = m.Own<u16>(ROOM);
			const s32 last_scene = std::exchange(panel.scene(), 0);
			panel.room() = panel.destination() = -1;
			// These are earlier rooms at another time.
			if ((here >= 0x111 && here <= 0x113) || (here >= 0x118 && here <= 0x11b))
				here -= 0x10;
			else if (here == 0x214 && Flag(m, 33))
				here = 0x814;
			// The game goes by the last of its maps that he has. Its other modes have maps of their own, and there is none for
			// them here.
			const auto [first, last] = Flag(m, 47) ? std::array{5, 10} :
			                           Flag(m, 40) ? std::array{2, 4} :
			                           Flag(m, 29) ? std::array{1, 1} :
			                                         std::array{0, -1};
			// The two halves of a hall are on one map each, and past the middle the first one stays for another metre.
			constexpr float middle = 2000, metre = 1000;
			const s32 other_half = z >= middle + (last_scene == 6 ? metre : last_scene == 7 ? -metre : 0) ? 6 : 7;
			for (s32 number = first; number <= last; number++)
			{
				const Area& area = AREAS[number - 1];
				if (here == 0x306 && number == other_half)
					continue;
				const auto room = std::ranges::find(area.rooms, here);
				if (room == area.rooms.end())
					continue;
				panel.scene() = number;
				panel.room() = static_cast<s32>(room - area.rooms.begin());
				for (u32 i = 0; i < area.rooms.size(); i++)
				{
					const Look look = static_cast<s32>(i) == panel.room() ? Look::Entered : LookOf(m, area, area.rooms[i], here);
					panel.roomsShown() |= static_cast<s32>((look != Look::Hidden) << i);
					panel.roomsEntered() |= static_cast<s32>((look == Look::Entered) << i);
					panel.roomsSealed() |= static_cast<s32>((look == Look::Sealed) << i);
				}
				if (area.marks & GOAL)
				{
					panel.destination() = 0;
					for (u32 i = 0; i < area.goals.size(); i++)
					{
						if (Flag(m, area.goals[i]))
							panel.destination() = static_cast<s32>(i + 1);
					}
				}
				if (area.marks & MERCHANTS)
					panel.merchants() = static_cast<s32>(MerchantsOf(m, number));
				return;
			}
		}

		bool ReadItems(const Program& m, Frame& f)
		{
			ResidentEvil4Frame panel{f};
			const u32 items = m.OwnObject(ITEMS), in_hand = m.Own(ITEM_IN_HAND);
			const u8 size = m.Own<u8>(CASE_SIZE);
			if (!items || items & 1 || size >= std::size(CASES))
				return false;
			const auto [columns, rows] = CASES[size];
			panel.caseColumns() = columns;
			panel.caseRows() = rows;
			panel.selected() = -1;

			std::vector<Carried> owned;
			Carried hand{};
			for (u32 i = 0; i < ITEMS_SIZE; i++)
			{
				const Carried item = m.Read<Carried>(items + i * sizeof(Carried));
				if (!(item.used & 1) || item.owner)
					continue;
				owned.push_back(item);
				if (!item.in_case)
					continue;
				Size box = SizeOf(m, SIZES + m.moved, item.number);
				if (!box.columns || item.turn < 0 || item.turn > 7 || item.number > 0xff)
					continue;
				if (item.turn & 1)
					std::swap(box.columns, box.rows);
				// From twice the middle to the first square.
				const s32 left = item.x + 1 - box.columns, top = item.y + 1 - box.rows;
				if (left < 0 || top < 0 || left & 1 || top & 1 || left / 2 + box.columns > columns || top / 2 + box.rows > rows)
					continue;
				if (panel.weapons() == ResidentEvil4Frame::ITEMS)
					break;
				const s32 most = LoadOf(m, item).most;
				const u32 count = most < 0 ? CASE_COUNT_MAX : std::min<u32>(most ? item.rounds >> 3 : item.count, CASE_COUNT_MAX - 1);
				if (items + i * sizeof(Carried) == in_hand)
				{
					panel.selected() = panel.weapons();
					hand = item;
				}
				const u32 index = panel.weapons()++;
				panel.setItemNumber(index, item.number);
				panel.setCount(index, count);
				panel.setColumn(index, left / 2);
				panel.setRow(index, top / 2);
				panel.setQuarters(index, item.turn & 3);
				panel.setMirrored(index, item.turn & 4);
			}
			if (panel.selected() < 0)
				return true;

			const auto carried = [&owned](u16 number) {
				u32 sum = 0;
				for (const Carried& item : owned)
					sum += item.number == number ? item.count : 0;
				return static_cast<s32>(std::min(sum, 9999u));
			};
			const Load load = LoadOf(m, hand);
			panel.magazine() = load.most;
			if (load.most > 0)
			{
				panel.clip() = hand.rounds >> 3;
				panel.reserve() = carried(load.kind);
			}
			else if (!load.most)
				panel.clip() = carried(hand.number);
			return true;
		}

		template <u32 MOVED>
		bool ReadResidentEvil4(const Memory& memory, Frame& f)
		{
			ResidentEvil4Frame panel{f};
			const Program m{memory, MOVED};
			// The game's own display of his health is there, and no film, menu or door hides it.
			if (m.Own(GLOBALS_POINTER) != GLOBALS + MOVED || !(m.Own(DISPLAY_MADE) & HEALTH_GROUP) || m.Own(DISPLAY_HIDDEN) & HEALTH_GROUP)
				return false;
			const auto health = m.Own<std::array<s16, 4>>(HEALTH);
			const s32 money = m.Own<s32>(MONEY);
			const u32 player = m.OwnObject(PLAYER), partner = m.OwnObject(PARTNER);
			if (!player || m.Own<u8>(PLAYED) != 0 || health[0] <= 0 || health[1] <= 0 || health[1] > 9999 || money < 0)
				return false;
			const auto [ahead_x, ahead_y, ahead_z] = m.Read<std::array<float, 3>>(player + 0x30);
			const auto [x, y, z] = m.Read<std::array<float, 3>>(player + 0x40);
			if (!(std::abs(x) < LONGEST_WAY && std::abs(y) < LONGEST_WAY && std::abs(z) < LONGEST_WAY))
				return false;
			if (!(std::abs(ahead_x) <= 2 && std::abs(ahead_z) <= 2))
				return false;
			panel.capacity() = health[1];
			panel.health() = std::min(health[0], health[1]);
			// She is with him, and not carried off or left behind.
			if (partner && m.Read<u8>(partner + 0x11c) == 3 && health[3] > 0)
			{
				panel.partnerCapacity() = health[3];
				panel.partnerHealth() = std::clamp<s32>(health[2], 0, health[3]);
			}
			panel.money() = money;
			panel.east() = static_cast<s32>(std::lround(x));
			panel.north() = static_cast<s32>(std::lround(-z));
			panel.height() = static_cast<s32>(std::lround(y));
			const float facing = std::atan2(ahead_x, -ahead_z) * 180.0f / std::numbers::pi_v<float>;
			panel.facing() = (static_cast<s32>(std::lround(facing)) + 360) % 360;
			ReadMap(m, f, z);
			return ReadItems(m, f);
		}

		/// The life meter, with the rounds in it and hers beside it, hangs on one element of the display. The kind of an
		/// element says whether it is a picture, a group of others, or neither, and then it is not drawn, nor what hangs
		/// on it. Only drawing goes by the kind, and nothing changes it once the element is there. When the game hides its
		/// display for a film or a menu, it does so by the word that the reader goes by.
		template <u32 MOVED>
		std::vector<Switch> ResidentEvil4Switches(const Memory& memory)
		{
			const Program m{memory, MOVED};
			constexpr u32 COUNT = 160, SIZE = 0x1b0, GROUP = 0x02ff0001, NEITHER = 0x02ff0002;
			const u32 elements = m.OwnObject(DISPLAY_ELEMENTS);
			if (!elements || !(m.Own(DISPLAY_MADE) & HEALTH_GROUP))
				return {};
			for (u32 element = elements; element < elements + COUNT * SIZE; element += SIZE)
			{
				const auto [state, unused, group, number] = m.Read<std::array<u8, 4>>(element);
				if (state == 0xff || !(state & 1) || group != 0x21 || number != 0 || m.Read(element + 0x90) != 0)
					continue;
				const u32 kind = m.Read(element + 4);
				if (kind != GROUP && kind != NEITHER)
					return {};
				constexpr u32 ITEMS_IN_IT = Bit(Item::Health) | Bit(Item::Weapon) | Bit(Item::Ammunition);
				return {{ITEMS_IN_IT, element + 4, ~0u, NEITHER, GROUP, kind == NEITHER}};
			}
			return {};
		}

		/// Reads numbers out of a file or a copy of memory. What lies outside is 0.
		template <typename T>
		T At(Bytes data, size_t at)
		{
			T value{};
			if (at <= data.size() && data.size() - at >= sizeof(T))
				std::memcpy(&value, data.data() + at, sizeof(T));
			return value;
		}

		/// The place that number `index` of a list of places leads to: how many there are, and from the 16th byte on where
		/// each is, counted from the list. 0 when there is none.
		size_t Entry(Bytes data, size_t list, u32 index)
		{
			const u32 to = index < At<u32>(data, list) ? At<u32>(data, list + 16 + index * 4) : 0;
			return to && to < data.size() - std::min(list, data.size()) ? list + to : 0;
		}

		struct Triangle
		{
			Vertex corners[3];
			u8 texture;
		};

		struct Model
		{
			std::vector<Triangle> triangles;
			std::vector<std::array<float, 3>> joints; // where each part of it hangs
		};

		/// Reads a model as the game has it, which is made of data for the PS2's vector unit. False when it does not hold
		/// together.
		bool ReadModel(Bytes data, size_t at, Model& model)
		{
			constexpr size_t MOST_TRIANGLES = 20000;
			const u32 joints = At<u8>(data, at + 9), materials = At<u16>(data, at + 10);
			const size_t joint = at + At<u32>(data, at + 4), material = at + At<u32>(data, at + 12);
			if (At<u16>(data, at) != 0x30 || !joints || materials > 64)
				return false;
			if (joint + joints * 16 > data.size())
				return false;
			for (u32 i = 0; i < joints; i++)
			{
				const auto place = At<std::array<float, 3>>(data, joint + i * 16 + 4);
				if (!std::ranges::all_of(place, [](float f) { return std::abs(f) < 1e6f; }))
					return false;
				model.joints.push_back(place);
			}
			for (u32 i = 0; i < materials; i++)
			{
				const u8 texture = At<u8>(data, material + i * 16 + 1);
				const size_t node = material - At<u32>(data, at + 12) + At<u32>(data, material + i * 16 + 12);
				size_t packet = node + (4 + At<u8>(data, node + 3) + 15) / 16 * 16;
				float scale = 0;
				// One packet of vertices for each part of the strip, and between them the scale and empty ones.
				for (s32 parts = At<u8>(data, node + 2) + 1; parts > 0;)
				{
					const u8 tag = At<u8>(data, packet + 3) & 0x70; // 0 after the end of the data
					const u32 code = At<u32>(data, packet + 12), count = (code >> 16 & 0xff) / 3;
					if (tag != 0x10 && tag != 0x60)
						return false;
					const size_t values = packet + 16;
					packet = values + At<u16>(data, packet) * 16;
					if (code >> 24 == 0x6c)
						scale = At<float>(data, values + 12);
					if (code >> 24 != 0x6d)
						continue;
					parts--;
					if (!(std::abs(scale) < 1e3f) || model.triangles.size() > MOST_TRIANGLES)
						return false;
					const auto vertex = [&](u32 v) -> Vertex {
						const auto n = At<std::array<s16, 12>>(data, values + v * 24);
						return {n[0] * scale, n[1] * scale, n[2] * scale, n[8] / 256.0f, n[9] / 256.0f, std::abs(n[6]) / 127.0f};
					};
					for (u32 v = 2; v < count; v++)
					{
						if (At<s16>(data, values + v * 24 + 22))
							model.triangles.push_back({{vertex(v - 2), vertex(v - 1), vertex(v)}, texture});
					}
				}
			}
			return !model.triangles.empty();
		}

		/// Reads the textures of a model. False when they do not hold together.
		bool ReadTextures(Bytes data, size_t at, std::vector<Colors>& textures)
		{
			const u32 count = At<u32>(data, at + 4);
			if (At<u32>(data, at) != 0x1000 || !count || count > 16)
				return false;
			for (u32 i = 0; i < count; i++)
			{
				const size_t entry = at + At<u32>(data, at + 8) + i * 48;
				const auto [width, height, kind] = At<std::array<u16, 3>>(data, entry);
				const size_t indices = at + At<u32>(data, entry + 0x20), palette = at + At<u32>(data, entry + 0x24);
				const int depth = kind == 8 ? 4 : 8;
				if ((kind != 8 && kind != 9) || !width || !height || width > 256 || height > 256 ||
					indices + (width * height * depth + 7) / 8 > data.size() || palette + (depth == 4 ? 24 : 256) * 4 > data.size())
					return false;
				Colors& t = textures.emplace_back();
				t.width = width;
				t.height = height;
				for (u32 pixel = 0; pixel < u32(width) * height; pixel++)
				{
					u32 index = data[indices + pixel * depth / 8];
					if (depth == 4)
						index = pixel & 1 ? index >> 4 : index & 15;
					if ((index & 0x18) == 0x08 || (index & 0x18) == 0x10)
						index ^= 0x18; // the order in which the GS takes a palette, in rows of 16 colours for both depths
					const u8* color = &data[palette + index * 4];
					t.pixels.push_back({static_cast<float>(color[0]), static_cast<float>(color[1]), static_cast<float>(color[2])});
					t.solid.push_back(color[3] > 32);
				}
			}
			return true;
		}

		/// All that the case needs to draw an item, which the game keeps from its start on: a list of 204 items with a model
		/// and textures for each. They follow the pictures and texts of the game's menu, which have another size in some languages.
		/// The copy ends with the sizes of the items.
		constexpr u32 MENU = 0xdf0800, MENU_SIZE = 0x4177c4, MODELS_SIZE = 0xda000, MODELS_COUNT = 408;

		template <u32 MOVED>
		bool GatherItems(Bytes memory, Buffer& data)
		{
			const Program m{memory, MOVED};
			const u32 models = MENU + m.Own(MENU_SIZE);
			if (memory.size() < MEMORY_SIZE || models > MEMORY_SIZE - MODELS_SIZE || m.Read(models) != MODELS_COUNT)
				return false;
			data.assign(memory.begin() + models, memory.begin() + models + MODELS_SIZE);
			const Bytes sizes = memory.subspan(SIZES + MOVED, SIZES_COUNT * SIZES_STEP);
			data.insert(data.end(), sizes.begin(), sizes.end());
			return true;
		}

		/// Some items look like another one and have no model of their own.
		u32 ModelOf(u32 item)
		{
			switch (item)
			{
				case 0x02:
				case 0x0e:
					return 0x01;
				case 0x04:
				case 0x07:
				case 0x18:
				case 0x1a:
				case 0x20:
				case 0x6a:
					return 0x00;
				case 0x09:
				case 0x0a:
					return 0x08;
				case 0x13:
				case 0x14:
				case 0x15:
				case 0x16:
				case 0xa8:
					return 0x12;
				case 0x17:
				case 0x6d:
					return 0x35;
				case 0x19:
				case 0x1c:
					return 0x06;
				case 0x40:
					return 0x21;
				default:
					return item;
			}
		}

		/// Fewer of them share the textures too.
		u32 TexturesOf(u32 item) { return item == 0x40 ? 0x21 : item == 0x6d ? 0x35 : item == 0x97 ? 0x95 : item; }

		/// Draws an item as it lies in the case, seen from above. False when its model does not hold together, or when it has to
		/// look at more pixels than are `left`, which goes down by those it did look at.
		bool DrawItem(Bytes models, u32 item, Size size, int& left, std::vector<u32>& image)
		{
			constexpr float UNIT = CASE_SQUARE * ModelPicture::FINER / 100.0f; // a square of the case is 100 units of the models
			Model model;
			std::vector<Colors> textures;
			const size_t shape = Entry(models, 0, 2 * ModelOf(item)), skin = Entry(models, 0, 2 * TexturesOf(item) + 1);
			if (!shape || !skin || !ReadModel(models, shape, model) || !ReadTextures(models, skin, textures))
				return false;
			const int width = size.columns * CASE_SQUARE, height = size.rows * CASE_SQUARE;
			ModelPicture picture(width, height);
			for (Triangle& t : model.triangles)
			{
				if (left < 0)
					return false;
				for (Vertex& v : t.corners)
				{
					v.x = v.x * UNIT + width * ModelPicture::FINER / 2;
					v.y = height * ModelPicture::FINER / 2 - v.y * UNIT;
				}
				left -= picture.Draw(t.corners, textures[t.texture < textures.size() ? t.texture : 0]);
			}
			image = picture.Pixels();
			return true;
		}

		/// Publishes how large each kind of item is in the case, as records of its number, its columns and its rows, and then a
		/// picture for each, named by its number. For the game's own models it looks at 30 million pixels altogether. With
		/// twice as many the rest is left out.
		bool DrawItems(Bytes data, const Publish& publish)
		{
			if (data.size() != MODELS_SIZE + SIZES_COUNT * SIZES_STEP)
				return false;
			const Bytes models = data.first(MODELS_SIZE);
			const Memory sizes{data.subspan(MODELS_SIZE)};
			std::vector<std::array<float, 3>> all;
			for (u32 i = 0; i < SIZES_COUNT; i++)
			{
				const u16 number = sizes.Read<u16>(i * SIZES_STEP);
				const Size size = SizeOf(sizes, 0, number);
				if (number != 0xffff && size.columns)
					all.push_back({static_cast<float>(number), static_cast<float>(size.columns), static_cast<float>(size.rows)});
			}
			if (!PublishNumbers(publish, "itemsizes", all))
				return false;
			bool any = false;
			int left = 60'000'000;
			for (u32 item = 0; item < MODELS_COUNT / 2 && left > 0; item++)
			{
				std::vector<u32> image;
				const Size size = SizeOf(sizes, 0, static_cast<u16>(item));
				if (!size.columns)
					continue;
				if (!DrawItem(models, item, size, left, image))
				{
					if (!publish("", 0, 0, -1, {}))
						return false;
					continue;
				}
				if (!publish(("item" + std::to_string(item)).c_str(), size.columns * CASE_SQUARE, size.rows * CASE_SQUARE, -1, image))
					return false;
				any = true;
			}
			return any;
		}

		template <u32 MOVED>
		constexpr Drawing CASE_ITEMS = {GatherItems<MOVED>, DrawItems};

		/// What the page gets with the map of an area, as records of numbers. The unit is that of the game's map.
		struct Sheet // where the picture of a room belongs
		{
			float room, left, top, width, height;
		};
		struct Ground // what leads from places in a room to the map: across = xx * x + xz * z + x0, down = zx * x + zz * z + z0
		{
			float room;
			float corners[3][3]; // of the triangle of the room that this is for
			float xx, xz, x0, zx, zz, z0;
		};
		struct Sign
		{
			float kind, number, across, down;
		};

		/// A mesh the game looks up places in. The map has two of each room: one as the room is in the world, and one with the
		/// same corners as the map draws them.
		struct Mesh
		{
			struct Corner
			{
				float x, y, z;
			};
			std::vector<Corner> corners;
			std::vector<std::array<u16, 3>> triangles;
		};

		bool ReadMesh(Bytes data, size_t at, Mesh& mesh)
		{
			const size_t header = at + At<u32>(data, at + 4);
			const auto counts = At<std::array<u16, 6>>(data, header); // the second is of corners, then two of directions
			const size_t corners = header + 20, triangles = corners + (counts[1] + counts[2] + counts[3]) * 12;
			if (!at || !counts[1] || triangles + counts[5] * 20 > data.size())
				return false;
			for (u32 i = 0; i < counts[1]; i++)
			{
				const auto corner = At<Mesh::Corner>(data, corners + i * 12);
				if (!(std::abs(corner.x) < LONGEST_WAY) || !(std::abs(corner.z) < LONGEST_WAY))
					return false;
				mesh.corners.push_back(corner);
			}
			for (u32 i = 0; i < counts[5]; i++)
				mesh.triangles.push_back(At<std::array<u16, 3>>(data, triangles + i * 20));
			return true;
		}

		/// Adds what leads from a place in the room to its place on the map. Most rooms are on the map as they are, only
		/// smaller and perhaps turned, and one record does for all of the room. The game draws the others out of shape and
		/// goes by the triangle he stands on, so there each triangle has a record before the last.
		void AddGround(float room, const Mesh& world, const Mesh& map, float turn, const std::array<float, 3>& joint,
			std::vector<Ground>& ground)
		{
			const float across = std::cos(turn * std::numbers::pi_v<float> / 180.0f) / 10;
			const float along = std::sin(turn * std::numbers::pi_v<float> / 180.0f) / 10;
			const size_t corners = std::min(world.corners.size(), map.corners.size());
			const auto straight = [&](size_t i) {
				const auto& [x, y, z] = world.corners[i];
				return std::abs(x * across + z * along - map.corners[i].x) < 5 && std::abs(z * across - x * along - map.corners[i].z) < 5;
			};
			bool bent = false;
			for (size_t i = 0; i < corners; i++)
				bent |= !straight(i);
			for (size_t i = 0; bent && i < world.triangles.size(); i++)
			{
				// The two have their triangles in different orders, but not their corners.
				const auto& [a, b, c] = world.triangles[i];
				if (std::max({a, b, c}) >= corners)
					continue;
				const Mesh::Corner p = world.corners[a], q = world.corners[b], r = world.corners[c];
				const Mesh::Corner s = map.corners[a], t = map.corners[b], u = map.corners[c];
				const float qx = q.x - p.x, qz = q.z - p.z, rx = r.x - p.x, rz = r.z - p.z, whole = qx * rz - rx * qz;
				if (std::abs(whole) < 100) // a wall
					continue;
				const float xx = ((t.x - s.x) * rz - (u.x - s.x) * qz) / whole, xz = ((u.x - s.x) * qx - (t.x - s.x) * rx) / whole;
				const float zx = ((t.z - s.z) * rz - (u.z - s.z) * qz) / whole, zz = ((u.z - s.z) * qx - (t.z - s.z) * rx) / whole;
				ground.push_back({room, {{p.x, p.y, p.z}, {q.x, q.y, q.z}, {r.x, r.y, r.z}}, xx, xz, s.x - xx * p.x - xz * p.z + joint[0], zx, zz,
					s.z - zx * p.x - zz * p.z + joint[2]});
			}
			// A triangle around everything.
			ground.push_back({room, {{-4e6f, 0, -4e6f}, {1e7f, 0, -4e6f}, {-4e6f, 0, 1e7f}}, across, along, joint[0], -along, across,
				joint[2]});
		}

		/// Publishes the map of an area: a picture in white of each room, for the page to colour, with its place on the map,
		/// what leads from the world to the map, and the places of the marks.
		bool PublishMap(const SectorReader& read, s32 scene, const Publish& publish)
		{
			constexpr float MOST_PIXELS = 4e6f, FINEST = 8;
			constexpr int FINER = 2;
			if (scene <= 0 || scene > static_cast<s32>(std::size(AREAS)))
				return scene == 0;
			const Area& area = AREAS[scene - 1];
			// The archive starts with a list of its files: the place and the size of each. It lies elsewhere on every pressing.
			const u32 archive = FindFile(read, "DATA/BIO4DAT.AFS").sector;
			const size_t place = 8 + (FIRST_MAP + scene - 1) * 8;
			Buffer list(place + 8);
			if (!read(archive, list))
				return false;
			const Buffer data = Read(read, {archive + Word(&list[place]) / 2048, area.size, area.crc});
			if (data.empty())
				return false;

			struct Shape
			{
				std::vector<Triangle> triangles;
				float left = 1e9f, top = 1e9f, right = -1e9f, bottom = -1e9f;
			};
			std::vector<Shape> shapes(area.rooms.size());
			std::vector<Sheet> sheets;
			std::vector<Ground> ground;
			std::vector<Sign> signs;
			float all = 0;
			for (size_t i = 0; i < area.rooms.size(); i++)
			{
				const size_t entry = Entry(data, 0, static_cast<u32>(7 + i));
				const u32 count = entry ? At<u32>(data, entry) : 0;
				if (count < 3)
					return false;
				std::array<float, 3> joint{};
				Shape& shape = shapes[i];
				for (u32 floor = 0; floor < count - 2; floor++)
				{
					Model model;
					// A room can have a floor without anything on it.
					if (!ReadModel(data, Entry(data, entry, floor), model) && model.joints.empty())
						return false;
					const std::array<float, 3> hangs = model.joints[0];
					if (floor == 0)
						joint = hangs;
					for (Triangle& t : model.triangles)
					{
						for (Vertex& v : t.corners)
						{
							v.x += hangs[0];
							v.z += hangs[2];
							shape.left = std::min(shape.left, v.x);
							shape.right = std::max(shape.right, v.x);
							shape.top = std::min(shape.top, v.z);
							shape.bottom = std::max(shape.bottom, v.z);
						}
						shape.triangles.push_back(t);
					}
				}
				if (!shape.triangles.empty())
					all += (shape.right - shape.left) * (shape.bottom - shape.top);
				Mesh map, world;
				if (!ReadMesh(data, Entry(data, entry, count - 2), map) || !ReadMesh(data, Entry(data, entry, count - 1), world))
					return false;
				AddGround(static_cast<float>(i), world, map, TurnOf(area.rooms[i]), joint, ground);
			}

			const float unit = std::max(std::sqrt(all / MOST_PIXELS), FINEST) / FINER; // of the map to a pixel
			for (size_t i = 0; i < shapes.size(); i++)
			{
				const Shape& shape = shapes[i];
				if (shape.triangles.empty())
					continue;
				const int columns = static_cast<int>((shape.right - shape.left) / unit) / FINER + 1;
				const int rows = static_cast<int>((shape.bottom - shape.top) / unit) / FINER + 1;
				const int width = columns * FINER;
				std::vector<u8> there(width * rows * FINER);
				for (const Triangle& t : shape.triangles)
				{
					float x[3], y[3];
					for (int k = 0; k < 3; k++)
					{
						x[k] = (t.corners[k].x - shape.left) / unit;
						y[k] = (t.corners[k].z - shape.top) / unit;
					}
					Fill(x, y, width, rows * FINER, [&](int px, int py, float, float, float) { there[py * width + px] = 1; });
				}
				std::vector<u32> image(columns * rows);
				for (int k = 0; k < columns * rows; k++)
				{
					const u8* at = &there[k / columns * FINER * width + k % columns * FINER];
					const u32 part = at[0] + at[1] + at[width] + at[width + 1];
					image[k] = part ? part * 255 / 4 << 24 | 0xffffff : 0;
				}
				sheets.push_back({static_cast<float>(i), shape.left, shape.top, columns * unit * FINER, rows * unit * FINER});
				if (!publish(("room" + std::to_string(i)).c_str(), columns, rows, -1, image))
					return false;
			}
			const auto add = [&](u32 kind, u32 entry) {
				Model model;
				if (area.marks & kind)
					ReadModel(data, Entry(data, 0, entry), model); // for the places its parts hang at
				for (size_t i = 0; i < model.joints.size(); i++)
					signs.push_back({static_cast<float>(kind), static_cast<float>(i), model.joints[i][0], model.joints[i][2]});
			};
			add(GOAL, 2);
			add(MERCHANTS, 3);
			add(TYPEWRITERS, 6);
			return PublishNumbers(publish, "sheets", sheets) && PublishNumbers(publish, "ground", ground) &&
			       PublishNumbers(publish, "signs", signs);
		}

		template <u32 MOVED>
		constexpr Texture TEXTURES[] = {
			{"items", 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &CASE_ITEMS<MOVED>},
		};

		template <u32 MOVED>
		constexpr Panel PANEL = {
			.read = ReadResidentEvil4<MOVED>,
			.memory = TEXTURES<MOVED>,
			.disc = PublishMap,
			.switches = ResidentEvil4Switches<MOVED>,
			.side_by_side = true,
		};
	} // namespace

	constexpr Panel ResidentEvil4Panel = PANEL<US>;
	constexpr Panel ResidentEvil4EuropePanel = PANEL<EUROPE>;
} // namespace GamePanels

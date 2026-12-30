// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Dirge of Cerberus - Final Fantasy VII, the US disc.

#include "GamePanels/DirgeOfCerberusFrame.h"
#include "panels/DirgeOfCerberus/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <string>
#include <zlib.h>

namespace GamePanels
{
	namespace
	{
		/// The object with the game's own display. It is there from the start of a chapter to its end.
		constexpr u32 DISPLAY = 0x470570, DISPLAY_CLASS = 0x4a43e8;
		constexpr u32 MATERIA = 0x2c8, MATERIA_LEVEL = 0x2c9, CHAIN = 0xbb8;
		constexpr s32 MATERIA_KINDS = 6, MATERIA_LEVELS = 3;
		constexpr s32 MOST_CHAIN = 99;

		/// What the display is made of are the parts of some groups, and the bits of a group have its number and HIDDEN.
		constexpr u32 GAUGES_GROUP = 0x4c, GAUGES_NUMBER = 0x01000000, GUN_GROUP = 0x50, GUN_NUMBER = 0x15000000;
		constexpr u32 GROUP_NUMBER = 0xff000000, GROUP_HIDDEN = 0x10000, GROUP_CLASS = 0x38;
		/// A group slides in from the side and out again. From SLIDING_IN to SLIDING_OUT it is on the screen, and between them it
		/// stands still. Before that it was never shown, as while an area is loaded. After that it is outside, as in scenes and once
		/// the game is over. In the game's menus the gauges stay.
		constexpr u32 GROUP_WAY = 0x48, SLIDING_IN = 1, SLIDING_OUT = 3;

		/// A list of what is known about each person, starting with the number of the one who is played.
		constexpr u32 PERSONS = 0x46d400;
		constexpr u32 MOST_HEALTH = 4, MOST_MAGIC = 8, HEALTH = 0x20, MAGIC = 0x24, AILMENTS = 0x64, BAG = 0x80, GUNS = 0x84;
		constexpr s32 MOST = 9999;

		/// The bag has the number of the item to use, and then places with an item, how many of it there are, and FITTED.
		constexpr u32 BAG_ROOM = 0x28, BAG_PLACES = 0x34, PLACE_SIZE = 12, PLACE_COUNT = 60;
		constexpr u32 NOTHING = 0xffffffff, FITTED = 2;
		constexpr u32 KIND_TO_USE = 0x6930;

		/// The number of the gun in hand, and a pointer to the guns: his three, and two for those that he has for a while only.
		/// Each has six slots with an item and its place in the bag.
		constexpr u32 GUN_PLACES = 5, FIRST_GUN = 0x10, GUN_SIZE = 0xcc, SLOT_SIZE = 8;
		constexpr u32 ROUNDS = 0x30, GUN_FLAGS = 0x50, GUN_FORM = 0x60, GUN_HOLDS = 0x94;
		constexpr u32 AMMUNITION = DIRGE_SLOTS - 1;
		/// A gun with one of these is not made of a frame and a barrel, and the display has a form of its own for each.
		constexpr u32 ENDLESS = 0x20000, ONLY_OWN_ROUNDS = 0x10000;

		constexpr u32 RECORD = 0x46d448, COUNTERS = 0x46d428;

		/// The game has a number for each of the counters. A task of the chapter has three: which one it is, or 0 without one, how
		/// far he is and how far he can get. TASK_NAMES has the number of the text for each task.
		constexpr u32 FIRST_COUNTER = 0x10, SHOTS = 1, HITS = 2, CRITICALS = 3, CHAPTER = 14, KILLCHAINS = 52;
		constexpr struct
		{
			u32 name, now, most;
		} TASKS[DIRGE_TASKS] = {{42, 16, 17}, {43, 33, 34}, {44, 35, 36}, {45, 37, 38}};
		constexpr u32 TASK_NAMES = 0x479558, TASK_COUNT = 40;
		/// The same for the chapters. Their names come after those of the tasks in the picture "tasks".
		constexpr u32 CHAPTER_NAMES = 0x479470, CHAPTER_COUNT = 15;

		/// The texts of the game are in groups of 1024. Each group has the number of its texts, and then where they are.
		constexpr u32 TEXTS = 0x1fe0020, TEXT_GROUPS = 0x1fe0028;

		/// The one who is played, and the figure of him that is drawn: what is behind him, and where he stands.
		constexpr u32 PLAYER = 0x46d490, PLAYER_FIGURE = 0x50, FIGURE_BACK = 0x30, FIGURE_PLACE = 0x40;
		constexpr float LONGEST_WAY = 1e6f;
		/// What he may not do now, in two words with a bit for each. With NO_MAP the entry of the map in the menu is grey.
		constexpr u32 FORBIDDEN[] = {0x10, 0x18}, NO_MAP = 1 << 20;

		/// Where Cait Sith is played there is no gun and no bag, and the menu has nothing but the map.
		constexpr u32 STAGE = 0x46ea40, STAGE_KIND = 0x1558, KIND_SHIFT = 47, KIND_BITS = 3, KIND_ONLY_MAP = 1;

		/// The names of all items: how many kinds there are, and for each how many items, the upper half of their numbers and
		/// where a list of places with their texts starts. A text for the help comes after each name.
		constexpr u32 NAMES = 0x1fe0024, NAMES_SIZE = 0x10000, KINDS_COUNT = 40, KIND_SIZE = 8, ITEMS_COUNT = 1023;

		/// The part of the game that is loaded. It has a program that says which map there is, and the texts for it.
		constexpr u32 AREA = 0x47cc70, AREA_FLAGS = 0x38, AREA_PROGRAM = 0x9c, AREA_PROGRAM_SIZE = 0xa0, AREA_TEXTS = 0xa4;
		constexpr u32 FLAG_MASKS = 0x47ccb0, STEP_FLAG = 63;
		constexpr u32 PROGRAM_MOST = 0x4000, TEXTS_LEAST = 0x28, TEXTS_MOST = 0x4000;
		constexpr u32 MIXING_TABLE = 0x47dc10, MIXING_TABLE_SIZE = 256;

		constexpr float PICTURE = 512, PART = 16; // the map's pixels, and the parts of one that places are given in

		u16 Half(const u8* p)
		{
			return static_cast<u16>(p[0] | p[1] << 8);
		}

		/// How the game scrambles the programs and the texts of its areas: blocks of 8 bytes, each on its own.
		class Scrambled
		{
		public:
			Scrambled(const u8* table, u64 key)
				: m_table(table)
			{
				const u32 high = static_cast<u32>(key >> 32), low = static_cast<u32>(key);
				u8 bytes[8];
				const u64 start = u64(std::rotl(low, 8)) << 32 | std::rotl(high, 16);
				std::memcpy(bytes, &start, sizeof(bytes));
				bytes[0] += 0x45;
				for (int i = 1; i < 8; i++)
					bytes[i] = static_cast<u8>(((bytes[i] + 0xd4 + bytes[i - 1]) ^ (bytes[i - 1] << 2)) ^ 0x45);
				std::memcpy(&m_keys[0], bytes, sizeof(bytes));
				for (size_t i = 1; i < m_keys.size(); i++)
					m_keys[i] = m_keys[i - 1] * 5;
			}

			/// The block that starts at this place.
			u64 Block(const u8* from, u32 place) const
			{
				const u64 key = m_keys[place / 8 % m_keys.size()];
				u8 bytes[8];
				u8 last = static_cast<u8>(place / 8 ^ 0x45);
				for (int i = 0; i < 8; i++)
				{
					u8 value = last ^ from[i];
					last = from[i];
					for (int k = 0; k < 64; k += 8)
						value = static_cast<u8>(m_table[value] - static_cast<u8>(key >> k));
					bytes[i] = value;
				}
				u64 block;
				std::memcpy(&block, bytes, sizeof(block));
				const u64 at = place;
				block = ((block - key) ^ ((at | at << 10 | at << 20 | at << 30) + 0xa1652347)) ^ key;
				return std::rotl(block, 32);
			}

		private:
			const u8* m_table;
			std::array<u64, 32> m_keys;
		};

		u64 BigEndian(const u8* p)
		{
			u64 value = 0;
			for (int i = 0; i < 8; i++)
				value = value << 8 | p[i];
			return value;
		}

		/// What the program of an area says about the map.
		struct AreaMap
		{
			struct Mark
			{
				s32 kind;
				float x, z;
			};

			s32 number = -1;
			float x = 0, z = 0, size = 0; // the middle, and how wide and high it is
			std::array<Mark, DIRGE_MARKS> marks;
			u32 count = 0;
			std::string place, goal; // the names of their texts
		};

		/// The program is Java bytecode in a file of the game's own form. All that it does is to take the step of the story and
		/// call some functions of the game for it. Only the blocks that are read are unscrambled.
		/// When the player opens the map for the first time in an area, the game unscrambles the file where it is. From then on it
		/// has addresses in place of the offsets in it.
		class AreaProgram
		{
		public:
			AreaProgram(Bytes file, u32 address, const u8* table)
				: m_file(file)
				, m_blocks(table, BigEndian(file.data()))
				, m_open(std::memcmp(file.data(), "SSSS", 4) == 0)
				, m_start(m_open ? address : 0)
				, m_constants(Place(0x18))
			{
			}

			/// False when it does anything else, or when the numbers do not hold together.
			bool Run(s32 step, AreaMap& map)
			{
				u32 code = 0, size = 0;
				const u32 methods = Place(0x30), count = std::min<u32>(Read16(0x10), 8);
				for (u32 i = 0; i < count; i++)
				{
					const u32 method = methods + i * 0x18;
					if (Text(Read16(method + 2)) != "gmap_exec")
						continue;
					const u32 body = Place(method + 0x14);
					size = Read32(body + 8);
					code = Place(body + 12);
				}
				if (!size || size > m_file.size() || code > m_file.size() - size)
					return false;

				u32 at = 0;
				for (int steps = 0; steps < 400 && at < size; steps++)
				{
					const u8 op = Read8(code + at);
					switch (op)
					{
						case 0x02: case 0x03: case 0x04: case 0x05: case 0x06: case 0x07: case 0x08:
							Push(static_cast<float>(op - 3));
							at++;
							break;
						case 0x0b: case 0x0c: case 0x0d:
							Push(static_cast<float>(op - 0x0b));
							at++;
							break;
						case 0x10:
							Push(static_cast<s8>(Read8(code + at + 1)));
							at += 2;
							break;
						case 0x11:
							Push(static_cast<s16>(Big(code + at + 1, 2)));
							at += 3;
							break;
						case 0x12:
							PushConstant(Read8(code + at + 1));
							at += 2;
							break;
						case 0x13:
							PushConstant(Big(code + at + 1, 2));
							at += 3;
							break;
						case 0x57:
							Pop();
							at++;
							break;
						case 0xa7:
							at += static_cast<s16>(Big(code + at + 1, 2));
							break;
						case 0xaa:
						{
							const u32 from = (at + 4) & ~3u;
							const s32 value = PopWhole(), low = Big(code + from + 4, 4), high = Big(code + from + 8, 4);
							at += Big(code + from + (value >= low && value <= high ? 12 + 4 * (u32(value) - u32(low)) : 0), 4);
							break;
						}
						case 0xab:
						{
							const u32 from = (at + 4) & ~3u, pairs = std::min<u32>(Big(code + from + 4, 4), 256);
							const s32 value = PopWhole();
							u32 to = from;
							for (u32 i = 0; i < pairs && to == from; i++)
							{
								if (static_cast<s32>(Big(code + from + 8 + 8 * i, 4)) == value)
									to = from + 12 + 8 * i;
							}
							at += Big(code + to, 4);
							break;
						}
						case 0xb1:
							return map.number >= 0 && map.size >= 1 && map.size < LONGEST_WAY && std::abs(map.x) < LONGEST_WAY &&
								   std::abs(map.z) < LONGEST_WAY;
						case 0xb8:
							Call(Big(code + at + 1, 2), step, map);
							at += 3;
							break;
						default:
							return false;
					}
				}
				return false;
			}

		private:
			u8 Read8(u32 at)
			{
				if (at < 8 || at >= (m_file.size() & ~7u))
					return 0;
				if (m_open)
					return m_file[at];
				if (const u32 block = at & ~7u; block != m_block)
				{
					const u64 value = m_blocks.Block(m_file.data() + block, block - 8);
					std::memcpy(m_bytes, &value, sizeof(m_bytes));
					m_block = block;
				}
				return m_bytes[at & 7];
			}
			u32 Read16(u32 at) { return Read8(at) | Read8(at + 1) << 8; }
			u32 Read32(u32 at) { return Read16(at) | Read16(at + 2) << 16; }
			u32 Place(u32 at) { return Read32(at) - m_start; }
			u32 Big(u32 at, int bytes)
			{
				u32 value = 0;
				for (int i = 0; i < bytes; i++)
					value = value << 8 | Read8(at + i);
				return value;
			}

			u32 Constant(u32 number) const { return m_constants + number * 16; }
			std::string Text(u32 number)
			{
				const u32 constant = Constant(number), length = std::min<u32>(Read16(constant + 8), 32), from = Place(constant + 12);
				std::string text;
				for (u32 i = 0; i < length; i++)
					text += static_cast<char>(Read8(from + i));
				return text;
			}

			void Push(float value)
			{
				if (m_used < m_stack.size())
					m_stack[m_used++] = value;
			}
			float Pop() { return m_used ? m_stack[--m_used] : 0; }
			/// In a damaged program it can be anything.
			s32 PopWhole()
			{
				const float value = Pop();
				return std::abs(value) < 1e9f ? static_cast<s32>(value) : 0;
			}

			void PushConstant(u32 number)
			{
				const u32 constant = Constant(number), value = Read32(constant + 8);
				// A text goes on the stack as the number of its constant.
				Push(Read8(constant) == 4 ? std::bit_cast<float>(value) : static_cast<float>(static_cast<s32>(value)));
			}

			void Call(u32 number, s32 step, AreaMap& map)
			{
				const u32 name_and_type = Read16(Constant(number) + 10);
				const std::string name = Text(Read16(Constant(name_and_type) + 8));
				if (name == "getZoneFlag")
				{
					Pop();
					Push(static_cast<float>(step));
				}
				else if (name == "getArea")
				{
					Push(0);
				}
				else if (name == "setMap2")
				{
					map.size = Pop();
					map.z = Pop();
					map.x = Pop();
					map.number = PopWhole();
				}
				else if (name == "setMapString")
				{
					map.place = Text(static_cast<u32>(PopWhole()));
				}
				else if (name == "setMapMissionString")
				{
					map.goal = Text(static_cast<u32>(PopWhole()));
				}
				else if (name == "addMapMarker")
				{
					const float z = Pop(), x = Pop();
					const s32 kind = PopWhole();
					if (map.count < map.marks.size() && kind >= 0 && kind < 8)
						map.marks[map.count++] = {kind, x, z};
				}
				else
				{
					m_used = 0;
				}
			}

			Bytes m_file;
			Scrambled m_blocks;
			u32 m_block = 0;
			u8 m_bytes[8] = {};
			bool m_open;
			u32 m_start, m_constants;
			std::array<float, 8> m_stack;
			u32 m_used = 0;
		};

		/// The object of the area, or 0 when none is loaded that has a map.
		u32 Area(const Memory& m)
		{
			const u32 area = m.Object(AREA);
			return area && m.Read(area) < 0x100 ? area : 0;
		}

		s32 Step(const Memory& m, u32 area)
		{
			return static_cast<s8>(m.Read<u8>(area + AREA_FLAGS + STEP_FLAG) ^ m.Read<u8>(FLAG_MASKS + STEP_FLAG));
		}

		bool FindMap(const Memory& m, u32 area, AreaMap& map)
		{
			const u32 program = m.Object(area + AREA_PROGRAM), size = m.Read(area + AREA_PROGRAM_SIZE);
			if (!program || size > PROGRAM_MOST || size > m.bytes.size() - program)
				return false;
			return AreaProgram(m.bytes.subspan(program, size), program, m.bytes.data() + MIXING_TABLE).Run(Step(m, area), map) &&
				   map.number < DIRGE_MAPS;
		}

		s32 InPicture(float way, float size)
		{
			return static_cast<s32>(std::lround(std::clamp(way / size * PICTURE * PART, -8000.0f, 8000.0f)));
		}

		void ReadMap(const Memory& m, u32 player, u32 figure, Frame& f)
		{
			DirgeOfCerberusFrame panel{f};
			AreaMap map;
			const u32 area = Area(m);
			if (!area || ((m.Read(player + FORBIDDEN[0]) | m.Read(player + FORBIDDEN[1])) & NO_MAP) || !FindMap(m, area, map))
				return;
			const float x = m.Read<float>(figure + FIGURE_PLACE), z = m.Read<float>(figure + FIGURE_PLACE + 8);
			const float back_x = m.Read<float>(figure + FIGURE_BACK), back_z = m.Read<float>(figure + FIGURE_BACK + 8);
			if (!(std::abs(x) < LONGEST_WAY && std::abs(z) < LONGEST_WAY && std::abs(back_x) < 2 && std::abs(back_z) < 2))
				return;
			panel.scene() = static_cast<s32>(m.Read(area) * DIRGE_MAPS + map.number + 1);
			panel.storyStep() = Step(m, area) + 1;
			panel.east() = InPicture(x - map.x, map.size);
			panel.north() = InPicture(z - map.z, map.size);
			panel.facing() = static_cast<s32>(std::lround(std::atan2(-back_x, -back_z) * 180 / std::numbers::pi_v<float> + 360)) % 360;
			panel.nearby() = static_cast<s32>(map.count);
			for (u32 i = 0; i < map.count; i++)
			{
				const auto& [kind, mark_x, mark_z] = map.marks[i];
				if (!(std::abs(mark_x) < LONGEST_WAY && std::abs(mark_z) < LONGEST_WAY))
					continue;
				panel.setMarkKind(i, static_cast<s32>(kind));
				panel.setMarkEast(i, InPicture(mark_x - map.x, map.size));
				panel.setMarkNorth(i, InPicture(mark_z - map.z, map.size));
			}
		}

		/// The place of an item in the game's list of names, from 1, or 0 when it is not there.
		s32 ItemNumber(const Memory& m, u32 item)
		{
			const u32 names = m.Object(NAMES), kinds = std::min<u32>(m.Read<u16>(names), KINDS_COUNT);
			if (!names || item == NOTHING)
				return 0;
			u32 before = 0;
			for (u32 i = 0; i < kinds; i++)
			{
				const u32 kind = names + 4 + i * KIND_SIZE, count = m.Read<u16>(kind);
				if (m.Read<u16>(kind + 2) == item >> 16)
					return (item & 0xffff) < count && before + (item & 0xffff) < ITEMS_COUNT ? before + (item & 0xffff) + 1 : 0;
				before += count;
			}
			return 0;
		}

		struct Carried
		{
			u32 item;
			s32 count;
			u32 state;
		};

		bool ReadGuns(const Memory& m, u32 guns, u32 in_hand, std::span<const Carried> bag, Frame& f)
		{
			DirgeOfCerberusFrame panel{f};
			std::array<u32, DIRGE_GUNS> kind{};
			std::array<s32, DIRGE_GUNS> rounds{};
			const u32 count = in_hand < DIRGE_OWN_GUNS ? DIRGE_OWN_GUNS : DIRGE_GUNS;
			const auto place = [&](u32 g) { return guns + (g < DIRGE_OWN_GUNS ? g : in_hand) * GUN_SIZE; };
			for (u32 g = 0; g < count; g++)
			{
				const u32 gun = place(g);
				kind[g] = m.Read(gun + AMMUNITION * SLOT_SIZE);
				rounds[g] = m.Read<s16>(gun + ROUNDS);
				if (rounds[g] < -1 || rounds[g] > MOST)
					return false;
			}
			for (u32 g = 0; g < count; g++)
			{
				const u32 gun = place(g);
				for (u32 slot = 0; slot < DIRGE_SLOTS; slot++)
					panel.setAttachment(g, slot, ItemNumber(m, m.Read(gun + slot * SLOT_SIZE)));
				const s16 holds = m.Read<s16>(gun + GUN_HOLDS);
				panel.setRounds(g, rounds[g]);
				panel.setHolds(g, holds);

				// What is left for a gun is what he carries without the rounds that are in his guns.
				const u32 flags = m.Read(gun + GUN_FLAGS), form = m.Read(gun + GUN_FORM);
				s32 left = 0;
				for (const Carried& carried : bag)
					left += carried.item == kind[g] ? carried.count : 0;
				for (u32 other = 0; other < count; other++)
					left -= (flags & ONLY_OWN_ROUNDS ? other == g : kind[other] == kind[g]) ? std::max(rounds[other], 0) : 0;
				left = flags & ENDLESS ? -1 : std::clamp(left, 0, MOST);
				panel.setRemaining(g, left);
				panel.setGunFrame(g, flags & ONLY_OWN_ROUNDS ? 4 : flags & ENDLESS ? 5 : form >> 2 & 7);
				panel.setBarrel(g, flags & (ONLY_OWN_ROUNDS | ENDLESS) ? 0 : form >> 5 & 3);
			}
			return true;
		}

		bool ReadDirge(const Memory& m, Frame& f)
		{
			DirgeOfCerberusFrame panel{f};
			const u32 display = m.Object(DISPLAY), persons = m.Object(PERSONS);
			if (!display || m.Read(display + 0x34) != DISPLAY_CLASS || !persons)
				return false;
			const u32 gauges = m.Object(display + GAUGES_GROUP);
			const u32 way = gauges ? m.Read<u8>(gauges + GROUP_WAY) : 0;
			if (way < SLIDING_IN || way > SLIDING_OUT)
				return false;
			// After a restart the display is there before the player, and slides out while the game is still loading.
			const u32 player = m.Object(PLAYER), figure = player ? m.Object(player + PLAYER_FIGURE) : 0;
			if (!figure)
				return false;
			const u32 person = m.Object(persons + 12 + m.Read(persons) * 4);
			const u32 bag = person ? m.Object(person + BAG) : 0, guns = person ? m.Object(person + GUNS) : 0;
			const u32 places = bag ? m.Object(bag + BAG_PLACES) : 0, first_gun = guns ? m.Object(guns + FIRST_GUN) : 0;
			if (!places || !first_gun)
				return false;

			panel.capacity() = m.Read<s16>(person + MOST_HEALTH);
			panel.health() = m.Read<s16>(person + HEALTH);
			panel.magicCap() = m.Read<s16>(person + MOST_MAGIC);
			panel.magic() = m.Read<s16>(person + MAGIC);
			if (panel.capacity() <= 0 || panel.capacity() > MOST || panel.health() < 0 || panel.health() > panel.capacity() || panel.magicCap() < 0 ||
				panel.magicCap() > MOST || panel.magic() < 0 || panel.magic() > panel.magicCap())
				return false;
			panel.ailments() = m.Read<u8>(person + AILMENTS);
			if (const s32 materia = m.Read<u8>(display + MATERIA); materia > 0 && materia <= MATERIA_KINDS)
			{
				panel.materia() = materia;
				panel.materiaLevel() = std::min<s32>(m.Read<u8>(display + MATERIA_LEVEL) + 1, MATERIA_LEVELS);
			}
			panel.chain() = std::clamp(m.Read<s32>(display + CHAIN), 0, MOST_CHAIN);

			const u32 stage = m.Object(STAGE);
			if (stage && (m.Read<u64>(stage + STAGE_KIND) >> KIND_SHIFT & KIND_BITS) == KIND_ONLY_MAP)
			{
				panel.selected() = -1;
				ReadMap(m, player, figure, f);
				return true;
			}

			std::array<Carried, PLACE_COUNT> carried;
			for (u32 i = 0; i < PLACE_COUNT; i++)
			{
				carried[i] = m.Read<Carried>(places + i * PLACE_SIZE);
				if (carried[i].item == NOTHING)
					carried[i].count = 0;
				else if (carried[i].count < 0 || carried[i].count > MOST)
					return false;
			}
			const u32 in_hand = m.Read(guns) & 0xf;
			if (in_hand >= GUN_PLACES || !ReadGuns(m, first_gun, in_hand, carried, f))
				return false;
			panel.selected() = static_cast<s32>(std::min(in_hand, DIRGE_OWN_GUNS));

			// What he can use comes first, as in the game's own list.
			const s32 chosen = m.Read<s16>(bag);
			panel.chosen() = -1;
			panel.bagCap() = m.Read<s16>(bag + BAG_ROOM);
			for (const bool to_use : {true, false})
			{
				for (u32 i = 0; i < PLACE_COUNT; i++)
				{
					const Carried& c = carried[i];
					const s32 number = (c.item >> 16 == KIND_TO_USE) == to_use ? ItemNumber(m, c.item) : 0;
					if (!number)
						continue;
					panel.bagged()++;
					if (panel.bagRows() == static_cast<s32>(DIRGE_ROWS))
						continue;
					if (chosen == static_cast<s32>(i))
						panel.chosen() = panel.bagRows();
					const u32 row = panel.bagRows()++;
					panel.setCount(row, c.count);
					panel.setFitted(row, c.state & FITTED);
					panel.setItem(row, number);
				}
			}

			const u32 record = m.Object(RECORD), counters = m.Object(COUNTERS);
			if (!record || !counters)
				return false;
			panel.money() = m.Read<s32>(record + 8);
			panel.level() = m.Read<u16>(record + 0xe);
			panel.experience() = m.Read<s32>(record + 0x10);
			panel.experienceCap() = m.Read<s32>(record + 0x40);
			const auto counter = [&](u32 number) { return m.Read<s32>(counters + FIRST_COUNTER + number * 4); };
			panel.killchains() = counter(KILLCHAINS);
			// The game works it out when its page opens and keeps that one, which is old by the next shot.
			const s64 shots = counter(SHOTS), hits = counter(HITS);
			panel.accuracy() = shots <= 0 || hits <= 0 ? 0 : hits >= shots ? 100 : static_cast<s32>(std::clamp<s64>(hits * 100 / shots, 1, 99));
			panel.criticals() = counter(CRITICALS);
			if (const s32 chapter = counter(CHAPTER); chapter > 0 && chapter < static_cast<s32>(CHAPTER_COUNT))
				panel.chapter() = static_cast<s32>(TASK_COUNT) + chapter;
			for (const auto& [name, now, most] : TASKS)
			{
				if (const s32 task = counter(name); task > 0 && task < static_cast<s32>(TASK_COUNT))
				{
					const u32 index = panel.tasks()++;
					panel.setTask(index, task);
					panel.setDone(index, std::clamp(counter(now), 0, 0xfff));
					panel.setTotal(index, std::clamp(counter(most), 0, 0xfff));
				}
			}
			ReadMap(m, player, figure, f);
			return true;
		}

		/// The game hides parts of the two groups by themselves and never a group as a whole.
		std::vector<Switch> DirgeSwitches(const Memory& m)
		{
			constexpr struct
			{
				u32 group, number, items;
			} groups[] = {
				{GAUGES_GROUP, GAUGES_NUMBER, Bit(Item::Health) | Bit(Item::Magic)},
				{GUN_GROUP, GUN_NUMBER, Bit(Item::Weapon) | Bit(Item::Ammunition)},
			};
			const u32 display = m.Object(DISPLAY);
			if (!display || m.Read(display + 0x34) != DISPLAY_CLASS)
				return {};
			std::vector<Switch> switches;
			for (const auto& [at, number, items] : groups)
			{
				const u32 group = m.Object(display + at);
				if (!group || (m.Read(group) & GROUP_NUMBER) != number)
					return {};
				const bool hidden = m.Read(group) & GROUP_HIDDEN;
				switches.push_back({items, group, GROUP_HIDDEN, GROUP_HIDDEN, 0, hidden, group + GROUP_CLASS});
			}
			return switches;
		}

		/// A row of the picture "items": the upper half of an item's number and its name.
		struct ItemName
		{
			u32 kind;
			char name[28];
		};

		/// The game has a sign in two bytes only behind a name, for the version of an item. They get the numbers from 1 on, in
		/// the order of the panel's letters.
		std::string Letters(const u8* from, const u8* end)
		{
			constexpr struct
			{
				u8 high, low;
			} SIGNS[] = {{0x83, 0xbf}, {0x83, 0xc0}, {0x83, 0xc1}, {0x87, 0x40}, {0x87, 0x41}, {0x87, 0x42}};
			std::string text;
			for (; from < end && *from; from++)
			{
				if (*from < 0x80)
				{
					if (*from >= ' ')
						text += static_cast<char>(*from);
					continue;
				}
				if (++from >= end || !*from)
					break;
				for (size_t i = 0; i < std::size(SIGNS); i++)
				{
					if (SIGNS[i].high == from[-1] && SIGNS[i].low == from[0])
						text += static_cast<char>(i + 1);
				}
			}
			return text;
		}

		bool GatherNames(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const u32 names = m.Object(NAMES);
			if (!names)
				return false;
			data.assign(memory.begin() + names, memory.begin() + std::min<size_t>(names + NAMES_SIZE, memory.size()));
			return true;
		}

		bool DrawNames(Bytes data, const Publish& publish)
		{
			std::vector<ItemName> items;
			const auto half = [&](size_t at) { return at + 2 <= data.size() ? Half(data.data() + at) : u16(0); };
			const u32 kinds = std::min<u32>(half(0), KINDS_COUNT);
			for (u32 i = 0; i < kinds; i++)
			{
				const size_t kind = 4 + i * KIND_SIZE, list = half(kind + 4) & ~1u;
				for (u32 n = 0; n < half(kind) && items.size() < ITEMS_COUNT; n++)
				{
					const size_t text = half(list + n * 4);
					ItemName item{half(kind + 2), {}};
					if (text && text < data.size())
						Letters(data.data() + text, data.data() + data.size()).copy(item.name, sizeof(item.name) - 1);
					items.push_back(item);
				}
			}
			return !items.empty() && PublishNumbers(publish, "items", items);
		}

		constexpr Drawing ITEM_NAMES{GatherNames, DrawNames};

		struct TaskName
		{
			char name[32];
		};

		bool GatherTasks(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			std::vector<TaskName> tasks(TASK_COUNT + CHAPTER_COUNT);
			for (u32 i = 1; i < tasks.size(); i++)
			{
				const u32 number = m.Read(i < TASK_COUNT ? TASK_NAMES + i * 4 : CHAPTER_NAMES + (i - TASK_COUNT) * 4);
				const u32 group = number < m.Read(TEXTS) ? m.Object(TEXT_GROUPS + (number >> 10) * 4) : 0;
				if (!group || (number & 0x3ff) >= m.Read<u16>(group))
					return false;
				const u8* text = memory.data() + group + m.Read<u16>(group + 2 + (number & 0x3ff) * 2);
				Letters(text, memory.data() + memory.size()).copy(tasks[i].name, sizeof(tasks[i].name) - 1);
			}
			const u8* first = reinterpret_cast<const u8*>(tasks.data());
			data.assign(first, first + tasks.size() * sizeof(TaskName));
			return true;
		}

		bool DrawTasks(Bytes data, const Publish& publish)
		{
			std::vector<TaskName> tasks(data.size() / sizeof(TaskName));
			std::memcpy(tasks.data(), data.data(), tasks.size() * sizeof(TaskName));
			return !tasks.empty() && PublishNumbers(publish, "tasks", tasks);
		}

		constexpr Drawing TASK_LIST{GatherTasks, DrawTasks};

		/// What GatherGoal keeps in front of the file with the texts.
		struct GoalNames
		{
			char place[32], goal[32];
			u8 table[MIXING_TABLE_SIZE];
		};

		bool GatherGoal(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			AreaMap map;
			const u32 area = Area(m);
			if (!area || !FindMap(m, area, map))
				return false;
			const u32 texts = m.Object(area + AREA_TEXTS), file = texts ? m.Object(texts + 8) : 0, size = m.Read(texts + 12);
			if (!file || size < TEXTS_LEAST || size > TEXTS_MOST || size > memory.size() - file)
				return false;
			GoalNames names{};
			map.place.copy(names.place, sizeof(names.place) - 1);
			map.goal.copy(names.goal, sizeof(names.goal) - 1);
			std::memcpy(names.table, memory.data() + MIXING_TABLE, sizeof(names.table));
			data.resize(sizeof(names) + size);
			std::memcpy(data.data(), &names, sizeof(names));
			std::memcpy(data.data() + sizeof(names), memory.data() + file, size);
			return true;
		}

		Buffer Unscrambled(const Scrambled& blocks, Bytes from)
		{
			Buffer to(from.size() / 8 * 8);
			for (u32 at = 0; at < to.size(); at += 8)
			{
				const u64 block = blocks.Block(from.data() + at, at);
				std::memcpy(to.data() + at, &block, sizeof(block));
			}
			return to;
		}

		/// Empty when the data are not packed like this, or are longer when unpacked.
		Buffer Unpacked(Bytes packed, u32 size)
		{
			Buffer data(size);
			z_stream stream{};
			if (inflateInit(&stream) != Z_OK)
				return {};
			stream.next_in = const_cast<u8*>(packed.data());
			stream.avail_in = static_cast<uInt>(packed.size());
			stream.next_out = data.data();
			stream.avail_out = size;
			const int result = inflate(&stream, Z_FINISH);
			data.resize(stream.total_out);
			inflateEnd(&stream);
			return result == Z_STREAM_END ? data : Buffer{};
		}

		/// The two rows of the picture "goal": the name of the place and what there is to do.
		struct GoalText
		{
			char text[96];
		};

		bool DrawGoal(Bytes data, const Publish& publish)
		{
			constexpr u64 KEY = ((u64(0xaf13) << 17 | 0x8fc6) << 17 | 0xa98a) << 13 | 0x1688;
			constexpr u32 HEAD = 0x20, ENTRY = 12;
			GoalNames names;
			if (data.size() < sizeof(names) + TEXTS_LEAST)
				return false;
			std::memcpy(&names, data.data(), sizeof(names));
			const Bytes file = data.subspan(sizeof(names));
			const Buffer head = Unscrambled(Scrambled(names.table, KEY), file.first(HEAD));
			u64 key;
			std::memcpy(&key, head.data(), sizeof(key));
			Buffer body = Unscrambled(Scrambled(names.table, key), file.subspan(HEAD));
			const u32 count = Half(head.data() + 8), size = Word(head.data() + 0x10);
			if (head[11])
				body = size <= 0x10000 ? Unpacked(body, size) : Buffer{};
			if (count * ENTRY > body.size())
				return false;

			// Each entry has a number made of the name, the name and the text, both by their places in the whole file.
			const auto text = [&](u32 at) {
				at -= HEAD;
				std::string found;
				while (at < body.size() && body[at])
					found += static_cast<char>(body[at++]);
				return found;
			};
			std::vector<GoalText> rows(2);
			for (u32 i = 0; i < count; i++)
			{
				const std::string name = text(Word(body.data() + i * ENTRY + 4));
				for (const int row : {0, 1})
				{
					if (name != (row ? names.goal : names.place))
						continue;
					const std::string shown = text(Word(body.data() + i * ENTRY + 8));
					Letters(reinterpret_cast<const u8*>(shown.data()), reinterpret_cast<const u8*>(shown.data()) + shown.size())
						.copy(rows[row].text, sizeof(rows[row].text) - 1);
				}
			}
			return PublishNumbers(publish, "goal", rows);
		}

		constexpr Drawing GOAL{GatherGoal, DrawGoal};

		/// The disc has a list of the numbers of all files, and packed blocks with a line for each that says where it is. The
		/// files come right after the list and are in no directory.
		bool PublishMap(const SectorReader& read, s32 scene, const Publish& publish)
		{
			constexpr u32 LIST_MOST = 1 << 19, MAP = 0x40570, PACKED_MOST = 1 << 19;
			constexpr u32 PIXELS = 0xf0, PALETTE = 0x40170;
			if (scene <= 0)
				return true;
			const u32 area = (scene - 1) / DIRGE_MAPS, number = (scene - 1) % DIRGE_MAPS;
			const DiscFile index = FindFile(read, "FILELIST.BIN");
			Buffer list(index.size);
			if (!index.sector || index.size < 12 || index.size > LIST_MOST || !read(index.sector, list))
				return false;
			const u32 blocks = Word(list.data()), packed = Word(list.data() + 4), count = Word(list.data() + 8);
			if (blocks > packed || packed > list.size() || count > (list.size() - 12) / 8)
				return false;
			const u32 wanted = 0x0600fd00 | area << 16 | number, first = index.sector + (index.size + 2047) / 2048;
			for (u32 i = 0; i < count; i++)
			{
				const u8* entry = list.data() + 12 + i * 8;
				if (Word(entry) != wanted)
					continue;
				const u32 block = Half(entry + 4), line = Half(entry + 6);
				if (block >= (packed - blocks) / 12)
					return false;
				const u8* at = list.data() + blocks + block * 12;
				const u32 size = Word(at + 4), from = Word(at + 8);
				if (from > list.size() - packed || size > list.size() - packed - from || Word(at) > 0x10000)
					return false;
				Buffer lines = Unpacked(Bytes(list).subspan(packed + from, size), Word(at));
				if (line >= lines.size())
					return false;
				lines.push_back(0);
				// Where the file starts, how large it is and how large it is packed, each in hexadecimal digits.
				u32 numbers[3] = {};
				const char* text = reinterpret_cast<const char*>(lines.data()) + line;
				for (u32& value : numbers)
				{
					char* end;
					value = static_cast<u32>(std::strtoul(text, &end, 16));
					text = end + (*end == ':');
				}
				if (numbers[1] != MAP || numbers[2] > PACKED_MOST)
					return false;
				Buffer file(numbers[2]);
				if (!read(first + numbers[0], file))
					return false;
				file = Unpacked(file, MAP);
				if (file.size() != MAP || std::memcmp(file.data(), "map", 4))
					return false;
				const Texture map{"map", 512, 512, 8, Layout::Upload32, PIXELS, PALETTE};
				return Decode(map, Bytes(file).subspan(PIXELS), Bytes(file).subspan(PALETTE), publish);
			}
			return false;
		}
		constexpr Texture TEXTURES[] = {
			{"hud", 256, 128, 8, Layout::Upload32, 0xa4d490, 0xa55510, 0xae040f05},
			{"frame", 128, 128, 8, Layout::Upload32, 0xa55a30, 0xa59ab0, 0x35228006},
			{"guns", 128, 128, 4, Layout::Upload32, 0xa4b300, 0xa4d380, 0x18ab5713},
			{"letters", 512, 256, 4, Layout::HighTop, 0x30000, 0x47c3a0, 0x3898b7a3, 0x508b87f1},
			{"more", 512, 256, 4, Layout::HighTop, 0x30000, 0x47c360, 0x3898b7a3, 0x4074330e},
			{.name = "items", .width = 0, .height = 0, .depth = 0, .layout = Layout::Linear, .pixels = 0, .palette = 0, .drawing = &ITEM_NAMES},
			{.name = "tasks", .width = 0, .height = 0, .depth = 0, .layout = Layout::Linear, .pixels = 0, .palette = 0, .drawing = &TASK_LIST},
			{.name = "goal", .width = 0, .height = 0, .depth = 0, .layout = Layout::Linear, .pixels = 0, .palette = 0, .drawing = &GOAL},
		};
	} // namespace

	constinit const Panel DirgeOfCerberusPanel{.read = ReadDirge, .memory = TEXTURES, .disc = PublishMap, .switches = DirgeSwitches};
} // namespace GamePanels

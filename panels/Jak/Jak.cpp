// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Jak II (US) and Jak 3 (US and Europe).
//
// Their program is made of many small pieces that are loaded and linked while the game runs, and an object says itself what
// it is: the word before it leads to its type. What stays in one place is the table of the program's symbols. The value of a
// symbol is at a fixed address and leads to everything here, and symbols, types and names are compared before anything is
// believed. Jak 3 has nearly the same program as Jak II, so one reader does for both, with the places of each.

#include "GamePanels/JakFrame.h"
#include "panels/Jak/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <bit>
#include <numbers>
#include <string>
#include <utility>

namespace GamePanels
{
	namespace
	{
		constexpr float METRE = 4096; // the unit of the game's world

		/// Two revisions of the US disc of Jak II have all of this at the same places.
		struct Program
		{
			bool light; // whether there is light eco, and the rest that only Jak 3 has
			u32 nil; // the symbol that stands for false, and whose value is itself
			// Symbols, which are compared with what a word holds. The value of one is in the word that begins a byte before it.
			u32 game, active, city;
			u32 held_a = 0, held_b = 0; // the two levels in the part of the city held by metal heads
			u32 regions[4]{};
			// Addresses of the values of symbols: the objects the game has one of, and types.
			u32 target, info, settings, minimap, bigmap, bigmaps, levels, load_state, text, mode, menu, camera;
			u32 target_type, info_type, settings_type, levels_type, fact_type, control_type, gun_type, minimap_type, bigmap_type;
			u32 text_type, node_type, actor_type, load_info_type, page_type, texture_type, pilot_type, camera_type;
			// The types of the items of the game's display, and the function that draws each.
			struct Drawn
			{
				u32 items, type, draw;
			};
			Drawn display[6];
			// The bar and the turbos of a vehicle. Their types are loaded with some levels, so these are the addresses of the
			// symbols' values, and how far before its type the function that draws one is.
			struct Loaded
			{
				u32 symbol, back;
			};
			Loaded vehicle[2];
			u32 nothing; // the function that does nothing
			// Fields of the player, the game, the settings and the load state.
			u32 target_gun, gems, orbs, dark, features, secrets, ammo, nodes, wanted;
			u32 movie, shade, may_pause;
			u32 visible_level, continue_point;
			// The loaded levels: where the first is in the group, how large each is and how many there are besides the one that
			// is always there and comes last.
			u32 first_level, level_size, level_count, level_pages, map_number;
			// The small map, and a mark on it.
			u32 marks, mark_class;
		};

		constexpr Program JAK_2 = {
			.light = false,
			.nil = 0x143201,
			.game = 0x13c6d1,
			.active = 0x13c511,
			.city = 0x13c259,
			.target = 0x148e20,
			.info = 0x1435f8,
			.settings = 0x148fd8,
			.minimap = 0x13f118,
			.bigmap = 0x142f78,
			.bigmaps = 0x14a6c0,
			.levels = 0x148d70,
			.load_state = 0x13c408,
			.text = 0x147818,
			.mode = 0x1434c8,
			.menu = 0x1469b0,
			.camera = 0x14a738,
			.target_type = 0x143dd8,
			.info_type = 0x142048,
			.settings_type = 0x13f460,
			.levels_type = 0x143c50,
			.fact_type = 0x140f9c,
			.control_type = 0x146dc8,
			.gun_type = 0x1433cc,
			.minimap_type = 0x143a78,
			.bigmap_type = 0x149590,
			.text_type = 0x148b50,
			.node_type = 0x149bc8,
			.actor_type = 0x146400,
			.load_info_type = 0x13e2e8,
			.page_type = 0x1432d8,
			.texture_type = 0x1496b4,
			.pilot_type = 0x148d98,
			.camera_type = 0x14842c,
			.display = {
				{Bit(Item::Map), 0x66e8a4, 0x9fda4c},
				{Bit(Item::Health), 0x66e6a4, 0x9fd1d4},
				{Bit(Item::Magic), 0x66e724, 0x9fc924},
				{Bit(Item::Weapon) | Bit(Item::Ammunition), 0x66e624, 0x9fa674},
				{Bit(Item::Money), 0x66ef24, 0x9fc5fc},
				{Bit(Item::Money), 0x66eea4, 0x9fc29c},
			},
			.nothing = 0x16b324,
			.target_gun = 0x8a0,
			.gems = 0x60,
			.orbs = 0x68,
			.dark = 0x74,
			.features = 0x7c,
			.secrets = 0x8c,
			.ammo = 0xa0,
			.nodes = 0xf8,
			.wanted = 0x214,
			.movie = 0x28,
			.shade = 0x58,
			.may_pause = 0x64,
			.visible_level = 0x6c,
			.continue_point = 0xec,
			.first_level = 0x100,
			.level_size = 0x1470,
			.level_count = 6,
			.level_pages = 0x80,
			.map_number = 0xe8,
			.marks = 0x110,
			.mark_class = 0x18,
		};

		/// On the European disc the symbols, types and empty function moved together. The
		/// five methods of the display are linked later and moved by a different amount.
		constexpr Program Jak3Program(u32 symbols, u32 methods)
		{
			return {
				.light = true,
				.nil = 0x144c01 + symbols,
				.game = 0x145209 + symbols,
				.active = 0x146279 + symbols,
				.city = 0x148535 + symbols,
				.held_a = 0x14113d + symbols,
				.held_b = 0x141149 + symbols,
				.regions = {0x148535 + symbols, 0x14853d + symbols, 0x1485b5 + symbols, 0x148531 + symbols},
				.target = 0x146fcc + symbols,
				.info = 0x146958 + symbols,
				.settings = 0x147610 + symbols,
				.minimap = 0x14a508 + symbols,
				.bigmap = 0x14629c + symbols,
				.bigmaps = 0x1461e4 + symbols,
				.levels = 0x146034 + symbols,
				.load_state = 0x146cb8 + symbols,
				.text = 0x14616c + symbols,
				.mode = 0x145224 + symbols,
				.menu = 0x147640 + symbols,
				.camera = 0x146058 + symbols,
				.target_type = 0x146e04 + symbols,
				.info_type = 0x146944 + symbols,
				.settings_type = 0x1461ec + symbols,
				.levels_type = 0x146014 + symbols,
				.fact_type = 0x146c7c + symbols,
				.control_type = 0x146e90 + symbols,
				.gun_type = 0x14a10c + symbols,
				.minimap_type = 0x1461c4 + symbols,
				.bigmap_type = 0x1461e8 + symbols,
				.text_type = 0x146178 + symbols,
				.node_type = 0x146588 + symbols,
				.actor_type = 0x147198 + symbols,
				.load_info_type = 0x146030 + symbols,
				.page_type = 0x144cd8 + symbols,
				.texture_type = 0x145f30 + symbols,
				.pilot_type = 0x14538c + symbols,
				.camera_type = 0x146054 + symbols,
				// The two kinds of eco are around the health.
				.display = {
					{Bit(Item::Map), 0x607414 + symbols, 0xaa7344 + methods},
					{Bit(Item::Health) | Bit(Item::Magic), 0x607294 + symbols, 0xaa6b34 + methods},
					{Bit(Item::Weapon) | Bit(Item::Ammunition), 0x607214 + symbols, 0xaa382c + methods},
					{Bit(Item::Money), 0x607c14 + symbols, 0xaa66fc + methods},
					{Bit(Item::Money), 0x607b94 + symbols, 0xaa628c + methods},
				},
				.vehicle = {{0x14337c + symbols, 0x168}, {0x143378 + symbols, 0x238}},
				.nothing = 0x15cd44 + symbols,
				.target_gun = 0x988,
				.gems = 0x60,
				.orbs = 0x68,
				.dark = 0x80,
				.features = 0x94,
				.secrets = 0xc4,
				.ammo = 0xd8,
				.nodes = 0x194,
				.wanted = 0x2b4,
				.movie = 0x20,
				.shade = 0x50,
				.may_pause = 0x64,
				.visible_level = 0x258,
				.continue_point = 0x188,
				.first_level = 0x140,
				.level_size = 0x1530,
				.level_count = 10,
				.level_pages = 0xa0,
				.map_number = 0x6c,
				.marks = 0x128,
				.mark_class = 0x1c,
			};
		}
		constexpr Program JAK_3 = Jak3Program(0, 0), JAK_3_EUROPE = Jak3Program(0x100, 0x1f0);

		/// The game's memory with its own rules for objects.
		struct Heap : Memory
		{
			const Program& p;

			Heap(const Memory& m, const Program& p)
				: Memory(m)
				, p(p)
			{
			}

			/// The object at `pointer`, or 0 when it is not of this type.
			u32 Of(u32 pointer, u32 type) const
			{
				const u32 object = Object(pointer);
				return object && Read(object - 4) == Read(type) ? object : 0;
			}

			/// The one object that belongs to a handle, or 0 when it is gone: its place is used again with another number.
			u32 Process(u32 handle) const
			{
				const u32 holder = Object(handle);
				const u32 process = holder ? Object(holder) : 0;
				return process && Read(process + 0x28) == Read(handle + 4) ? process : 0;
			}

			/// Whether this is the name of something: a text of the game begins with its length.
			bool Named(u32 string, std::string_view name) const
			{
				const u32 text = Object(string);
				return text && Text(text + 4, name);
			}
		};

		/// A map in the game's menu: its size and where it is in the world.
		struct Map
		{
			s32 number = -1; // of its picture on the disc
			float width = 0, height = 0;
			float left = 0, top = 0, scale = 0; // units of the world, and pixels to a unit
			bool turned = false; // whether the game has laid it on its side
			bool city = false; // of Jak II, whose picture depends on the gates that the player can pass

			/// A place in the world, in pixels from the middle of the picture.
			std::pair<float, float> Place(float x, float z) const
			{
				float right = (x - left) * scale, down = (z - top) * scale;
				if (turned)
					right = std::exchange(down, height - right);
				return {right - width / 2, down - height / 2};
			}
		};

		constexpr s32 JAK_2_CITY = 20, JAK_2_PLACEHOLDER = 10;
		constexpr s32 JAK_3_CITY = 0, JAK_3_DESERT = 2, JAK_3_MAPS = 24;

		/// The pictures of Jak 3's maps, in pixels. The two without a size only say that there is no map.
		constexpr struct
		{
			u16 width, height;
		} JAK_3_SIZES[JAK_3_MAPS] = {
			{512, 832}, {}, {768, 768}, {512, 416}, {512, 416}, {512, 416}, {512, 416}, {512, 416}, {512, 416}, {}, {512, 416}, {512, 416},
			{512, 416}, {512, 832}, {1024, 416}, {512, 832}, {512, 416}, {512, 416}, {512, 832}, {512, 832}, {512, 832}, {512, 416}, {512, 832},
			{512, 416},
		};

		/// The place and size of the maps, in the game's own table.
		bool Locate(const Heap& m, Map& map)
		{
			const u32 table = m.Object(m.p.bigmaps), at = table + map.number * 16;
			map.left = m.Read<float>(at);
			map.top = m.Read<float>(at + 4);
			const float unit = m.Read<float>(at + 8);
			map.scale = 1 / unit;
			return table && std::abs(map.left) < 1e8f && std::abs(map.top) < 1e8f && unit > 100 && unit < 1e5f;
		}

		/// Whether a step of the story is done.
		constexpr u32 CLOSED = 1;

		struct Story
		{
			const Heap& m;
			u32 list, count;

			explicit Story(const Heap& m, u32 info)
				: m(m)
				, list(m.Object(info + m.p.nodes))
				, count(list ? m.Read(list) : 0)
			{
				if (count > 1000)
					count = 0;
			}
			u32 Node(u32 number) const { return number < count ? m.Of(list + 12 + number * 4, m.p.node_type) : 0; }
			bool Closed(u32 number) const { return m.Read(Node(number) + 0x10) & CLOSED; }

			/// Whether the player can do it now, as the game's list of missions decides.
			bool Open(u32 node, u32 settings) const
			{
				const u32 flags = m.Read(node + 0x10);
				// A few have a test of their own, which is code. Those are left out.
				if ((flags & CLOSED) || m.Read(node + 0x2c) != m.p.nil)
					return false;
				for (u32 i = 0; i < 4; i++)
				{
					const u32 before = m.Read<u16>(node + 0x14 + i * 2);
					if (before && !(Node(before) && Closed(before)))
						return false;
				}
				// During some missions there are no others, but for the steps that close by themselves.
				if (flags & (m.p.light ? 12 : 2))
					return true;
				const u32 task = m.Read<u8>(node + 4);
				if (!m.p.light)
				{
					const u32 only = m.Read(settings + 0x138);
					return !only || only == task;
				}
				const u32 list = m.Object(m.Object(m.p.info) + 0x1a0);
				const u32 only = std::min(m.Read(settings + 0x1dc), 3u), more = list ? std::min(m.Read(list), 32u) : 0;
				for (u32 i = 0; i < only + more; i++)
				{
					if ((i < only ? m.Read(settings + 0x1e0 + i * 4) : m.Read<u16>(list + 12 + (i - only) * 2)) == task)
						return true;
				}
				return !(only + more);
			}
		};

		/// Turns a text of the game into Latin-1. After a '~' come orders: a number and a letter, among them V and H to shift
		/// what follows, L for a colour and Y to Z around something that is drawn over the letter before, such as an accent.
		void Append(const Heap& m, u32 text, std::string& to)
		{
			bool over = false;
			for (u32 at = text + 4; at < text + 4 + std::min(m.Read(text), 200u); at++)
			{
				u8 c = m.Read<u8>(at);
				if (!c)
					break;
				if (c == '~')
				{
					do
						c = m.Read<u8>(++at);
					while (c == '+' || c == '-' || (c >= '0' && c <= '9'));
					if (c == 'Y' || c == 'Z')
						over = c == 'Y';
				}
				else if (over && c >= 0x11 && c <= 0x15 && !to.empty())
				{
					static constexpr std::string_view letters = "aeiounAEIOUN";
					// Grave, acute, circumflex, tilde and umlaut.
					static constexpr u8 accented[5][12] = {
						{0xe0, 0xe8, 0xec, 0xf2, 0xf9, 0, 0xc0, 0xc8, 0xcc, 0xd2, 0xd9, 0},
						{0xe1, 0xe9, 0xed, 0xf3, 0xfa, 0, 0xc1, 0xc9, 0xcd, 0xd3, 0xda, 0},
						{0xe2, 0xea, 0xee, 0xf4, 0xfb, 0, 0xc2, 0xca, 0xce, 0xd4, 0xdb, 0},
						{0xe3, 0, 0, 0xf5, 0, 0xf1, 0xc3, 0, 0, 0xd5, 0, 0xd1},
						{0xe4, 0xeb, 0xef, 0xf6, 0xfc, 0, 0xc4, 0xcb, 0xcf, 0xd6, 0xdc, 0},
					};
					const size_t letter = letters.find(to.back());
					if (letter != letters.npos && accented[c - 0x11][letter])
						to.back() = static_cast<char>(accented[c - 0x11][letter]);
				}
				else if (!over)
				{
					if (c == 0x12)
						to += '\'';
					else if (c == '\\')
						to += to.empty() || to.back() == ' ' ? "" : " ";
					else if (c >= ' ' && c < 0x7f)
						to += static_cast<char>(c);
				}
			}
		}

		/// The text with this number in the player's language, or 0.
		u32 FindText(const Heap& m, u32 number)
		{
			const u32 texts = m.Of(m.p.text, m.p.text_type);
			u32 low = 0, high = texts ? std::min(m.Read(texts), 5000u) : 0;
			while (low < high)
			{
				const u32 middle = (low + high) / 2, here = m.Read(texts + 12 + middle * 8);
				if (here == number)
					return m.Object(texts + 16 + middle * 8);
				(here < number ? low : high) = here < number ? middle + 1 : middle;
			}
			return 0;
		}

		/// The missions that are open, in the order of the game's own list, as many as there is room for.
		void ReadMissions(const Heap& m, const Story& story, u32 settings, Frame& f)
		{
			std::string all;
			u32 last = 0;
			for (u32 i = story.count; i-- > 1;)
			{
				const u32 node = story.Node(i), title = node ? m.Read(node + 0x44) : 0;
				const u32 task = m.Read<u8>(node + 4);
				if (!title || task == last || !story.Open(node, settings))
					continue;
				last = task;
				std::string line;
				if (const u32 text = FindText(m, title))
					Append(m, text, line);
				if (line.empty() || all.size() + line.size() + 1 > JAK_TEXT_SIZE * 4)
					continue;
				all += (all.empty() ? "" : "\n") + line;
			}
			for (size_t i = 0; i < all.size(); i++)
				JakFrame{f}.missions()[i / 4] |= static_cast<s32>(u32(u8(all[i])) << i % 4 * 8);
		}

		/// The loaded level that the player is in, by the game's own rule: first the one it shows from inside, then the one of
		/// his last checkpoint. Gives the game's description of it.
		u32 LevelOf(const Heap& m, u32 info, u32& name)
		{
			const u32 levels = m.Of(m.p.levels, m.p.levels_type), load_state = m.Object(m.p.load_state);
			const u32 checkpoint = m.Object(info + m.p.continue_point);
			for (const u32 wanted : {load_state ? m.Read(load_state + m.p.visible_level) : 0, checkpoint ? m.Read(checkpoint + 4) : 0})
			{
				for (u32 i = 0; levels && i < m.p.level_count; i++)
				{
					const u32 level = levels + m.p.first_level + i * m.p.level_size;
					if (m.Read(level) != wanted || m.Read(level + 0x10) != m.p.active)
						continue;
					// The name of a level is a symbol, and its value is the description.
					name = wanted;
					return m.Of(wanted - 1, m.p.load_info_type);
				}
			}
			return 0;
		}

		bool IsActive(const Heap& m, u32 name)
		{
			const u32 levels = m.Of(m.p.levels, m.p.levels_type);
			for (u32 i = 0; levels && i < m.p.level_count; i++)
			{
				const u32 level = levels + m.p.first_level + i * m.p.level_size;
				if (m.Read(level) == name && m.Read(level + 0x10) == m.p.active)
					return true;
			}
			return false;
		}

		/// The map that the game's menu would show now. Its number is -1 where there is none.
		Map FindMap(const Heap& m, const Story& story, u32 info, u64 features)
		{
			Map map;
			if (!m.p.light)
			{
				const u32 bigmap = m.Of(m.p.bigmap, m.p.bigmap_type);
				map.number = bigmap ? m.Read<s32>(bigmap + 0x10) : -1;
				if (map.number < 0 || map.number > JAK_2_CITY || map.number == JAK_2_PLACEHOLDER)
					return {};
				map.width = 512;
				map.height = 416;
				if (map.number != JAK_2_CITY)
					return Locate(m, map) ? map : Map{};
				// The menu has five pictures of the city, by the gates that are open.
				const bool red = features >> 18 & 1, green = features >> 19 & 1, yellow = features >> 20 & 1;
				map.number += !red ? 0 : green ? (yellow ? 4 : 3) : yellow ? 2 : 1;
				map.height = 832;
				map.left = -640 * METRE;
				map.top = -1088 * METRE;
				map.scale = 1 / (4 * METRE);
				map.city = true;
				return map;
			}

			u32 name = 0;
			const u32 level = LevelOf(m, info, name);
			if (!level)
				return {};
			// The part of the city that the metal heads hold has a map of its own.
			map.number = m.Read<s32>(level + m.p.map_number);
			if (IsActive(m, m.p.city) && name != m.p.held_a && name != m.p.held_b)
				map.number = JAK_3_CITY;
			// Some have another picture later in the story: the temple, the catacombs and the nest.
			if (map.number == 17)
				map.number = story.Closed(231) ? 20 : story.Closed(98) ? 19 : story.Closed(84) ? 18 : 17;
			else if (map.number == 10)
				map.number = story.Closed(262) ? 11 : 10;
			else if (map.number == 7)
				map.number = story.Closed(72) ? 8 : 7;
			if (map.number < 0 || map.number >= JAK_3_MAPS || !JAK_3_SIZES[map.number].width || !Locate(m, map))
				return {};
			map.width = JAK_3_SIZES[map.number].width;
			map.height = JAK_3_SIZES[map.number].height;
			map.turned = map.number == 13 || map.number == 15;
			return map;
		}

		/// What the game says about a mark on its small map.
		enum MarkFlags : u32
		{
			CLAMPED = 1 << 3, // waits on the rim while it is farther away
			TRAILED = 1 << 4, // the game shows the way there
			GUARD = 1 << 11, // a dot with a field of view
			RACER = 1 << 12, // an arrow in the game, without a sign
			ON_BIG_MAP = 1 << 13,
		};
		constexpr u32 CITY_ONLY = 1 << 15; // Jak II
		constexpr u32 ONLY_ON_BIG_MAP = 1 << 14, HERE_ONLY = 1 << 16; // Jak 3, and then a bit for each of four regions

		/// Where something that moves is, from the object that carries its place, and which way it looks.
		struct Body
		{
			float x = 0, z = 0, ahead_x = 0, ahead_z = 0;
			bool Read(const Heap& m, u32 root)
			{
				x = m.Memory::Read<float>(root + 0xc);
				z = m.Memory::Read<float>(root + 0x14);
				float q[4];
				for (u32 i = 0; i < 4; i++)
					q[i] = m.Memory::Read<float>(root + 0x1c + i * 4);
				ahead_x = 2 * (q[0] * q[2] + q[3] * q[1]);
				ahead_z = 1 - 2 * (q[0] * q[0] + q[1] * q[1]);
				return std::abs(x) < 1e8f && std::abs(z) < 1e8f && std::abs(ahead_x) < 1.01f && std::abs(ahead_z) < 3.1f;
			}
		};

		/// Degrees clockwise from the top of a map.
		s32 Heading(const Map& map, const Body& body)
		{
			const s32 degrees = static_cast<s32>(std::lround(std::atan2(body.ahead_x, -body.ahead_z) * 180 / std::numbers::pi_v<float>));
			return (degrees + (map.turned ? 270 : 0) + 720) % 360;
		}

		/// How far the game turns its small map, for which it goes by the camera: by where the world's third axis lies in the picture.
		s32 MapTurn(const Heap& m, const Map& map)
		{
			const u32 camera = m.Of(m.p.camera, m.p.camera_type);
			if (!camera)
				return KEEPS_TURN;
			const float east = -m.Read<float>(camera + 0x18c), north = -m.Read<float>(camera + 0x194);
			return map.turned ? TurnToward(-north, east) : TurnToward(east, north);
		}

		/// The place of a mark in the world. It belongs to a character, to a thing of the level or to a fixed place.
		bool ReadPlace(const Heap& m, u32 mark, Body& body)
		{
			const u32 position = m.Read(mark + 0x10);
			if (position == m.p.nil + 4) // true
			{
				const u32 process = m.Process(mark + 8), root = process ? m.Object(process + 0x7c) : 0;
				return root && body.Read(m, root);
			}
			u32 place = m.Object(mark + 0x10);
			if (!place)
				return false;
			if (position % 8 == 4) // an object, and not a point
			{
				if (m.Read(place - 4) != m.Read(m.p.actor_type))
					return false;
				const u32 links = m.Object(place + 0x14), process = links ? m.Object(links + 0xc) : 0;
				if (const u32 root = process ? m.Object(process + 0x7c) : 0)
					return body.Read(m, root);
				if (!links)
					return false;
				place = links + 0x20;
			}
			body.x = m.Read<float>(place);
			body.z = m.Read<float>(place + 8);
			return std::abs(body.x) < 1e8f && std::abs(body.z) < 1e8f;
		}

		/// The marks that the game has on its small map or on the map in its menu now, and no others: what only the small map
		/// has shows only as far as that reaches.
		void ReadMarks(const Heap& m, const Map& map, const Body& player, Frame& f)
		{
			JakFrame panel{f};
			const u32 small = m.Object(m.p.minimap), marks = small ? m.Of(small + m.p.marks, m.p.minimap_type) : 0;
			if (!marks)
				return;
			const float fade = m.Read<float>(small + 0xdc), zoom = m.p.light ? m.Read<float>(small + 0x124) * m.Read<float>(small + 0x110) : m.Read<float>(small + 0xd4) * 16384;
			const float reach = fade > 0 && fade <= 1 && zoom > 1000 && zoom < 1e5f ? 50 * zoom : 0;
			panel.radar() = static_cast<s32>(std::lround(reach * map.scale * 100));

			u32 regions = 0;
			if (m.p.light)
			{
				const auto& names = m.p.regions;
				constexpr u32 bits[] = {18, 19, 20, 21};
				for (u32 i = 0; i < std::size(names); i++)
					regions |= IsActive(m, names[i]) ? 1u << bits[i] : 0;
			}
			const bool in_city = m.p.light || map.city;
			// The ones that wait for the player first, as there is no room for all.
			for (const bool wanted : {true, false})
			{
				u32 mark = m.Object(marks + 0x14);
				for (int i = 0; mark && i < 100 && panel.nearby() < s32(JAK_MARK_COUNT); i++, mark = m.Object(mark))
				{
					const u32 kind = m.Object(mark + m.p.mark_class);
					const u32 flags = !kind ? 0 : m.p.light ? m.Read(kind + 0x10) : m.Read<u16>(kind + 0x10);
					const bool lasting = flags & (ON_BIG_MAP | TRAILED | (m.p.light ? ONLY_ON_BIG_MAP : 0));
					if (!kind || lasting != wanted || !(m.Read<float>(mark + 0x14) > 0.05f))
						continue;
					if (m.p.light ? (flags & HERE_ONLY) && !(flags & regions) : (flags & CITY_ONLY) && !in_city)
						continue;
					Body body;
					if (!ReadPlace(m, mark, body))
						continue;
					float x = body.x - player.x, z = body.z - player.z;
					const float away = std::hypot(x, z);
					const bool beyond = !lasting && away > reach;
					if (beyond && (!(flags & CLAMPED) || !reach))
						continue;
					if (beyond)
						x *= reach / away, z *= reach / away;
					const auto [right, down] = map.Place(player.x + x, player.z + z);
					if (!(std::abs(right) < map.width / 2 && std::abs(down) < map.height / 2))
						continue;
					const u32 index = panel.nearby()++;
					panel.setMarkX(index, std::lround(right * 16));
					panel.setMarkY(index, std::lround(down * 16));
					// The game's colours are twice as bright as they say.
					u32 color = m.Read(kind + 0x20), rgb = 0;
					for (int c = 0; c < 3; c++, color >>= 8)
						rgb = rgb << 8 | std::min((color & 255) * 2, 255u);
					// The small map has no fields of view while he is in a vehicle. One is a quarter of a disc.
					if ((flags & GUARD) && !panel.vehicle())
					{
						panel.setCone(index, true);
						panel.setConeColour(index, (rgb >> 12 & 0xf00) | (rgb >> 8 & 0xf0) | (rgb >> 4 & 15));
						panel.setHeading(index, Heading(map, body));
						panel.setLength(index, std::clamp<s32>(std::lround(56.6f * METRE * map.scale), 0, 127));
					}
					else
					{
						panel.setColour(index, rgb);
						panel.setBeyond(index, beyond);
						panel.setSign(index, flags & RACER ? 6 : std::min<u32>(m.Read<u8>(kind + 0x18), 5) + std::min<u32>(m.Read<u8>(kind + 0x19), 5) * 6);
					}
				}
			}
		}

		/// Which of the 6656 bytes of what the player has seen of a level's map are set, a bit for each four pixels.
		constexpr u32 SEEN_WIDTH = 256, SEEN_HEIGHT = 208, SEEN_BYTES = SEEN_WIDTH * SEEN_HEIGHT / 8;

		u32 SeenOf(const Heap& m, s32 map)
		{
			const u32 bigmap = m.Of(m.p.bigmap, m.p.bigmap_type);
			// The game unpacks the one of the level that the player is in.
			return bigmap && m.Read<s32>(bigmap + 0x20) == map ? m.Object(bigmap + 0x24) : 0;
		}

		bool ReadJak(const Memory& memory, const Program& p, Frame& f)
		{
			JakFrame panel{f};
			const Heap m{memory, p};
			if (m.Read(p.nil - 1) != p.nil || m.Read(p.mode) != p.game || m.Read(p.menu) != p.nil)
				return false;
			const u32 settings_object = m.Of(p.settings, p.settings_type), settings = settings_object + 0xc;
			const u32 info = m.Of(p.info, p.info_type), target = m.Of(p.target, p.target_type);
			if (!settings_object || !info || !target)
				return false;
			// A film, a black screen and loading: the game says itself when the player may stop it.
			if (m.Read(settings + p.movie) != p.nil || m.Read(settings + p.may_pause) != p.nil + 4 || !(m.Read<float>(settings + p.shade) < 0.9f))
				return false;
			const u32 fact = m.Of(target + 0x9c, p.fact_type), control = m.Of(target + 0x7c, p.control_type);
			if (!fact || !control)
				return false;

			const float health = m.Read<float>(fact + 0x4c), most = m.Read<float>(fact + 0x50);
			if (!(most >= 1 && most <= 16 && health >= 0 && health <= most))
				return false;
			panel.health() = static_cast<s32>(health);
			panel.capacity() = static_cast<s32>(most);
			const auto count = [&](u32 field, float limit) {
				const float value = m.Read<float>(info + field);
				return value >= 0 && value <= limit ? static_cast<s32>(value) : -1;
			};
			panel.gems() = count(p.gems, 99999);
			panel.orbs() = count(p.orbs, 9999);
			// The gauge is full at 100, and rounds as the game does.
			const auto eco = [&](u32 field) {
				const float value = m.Read<float>(info + field);
				return value >= 0 && value < 10000 ? std::min(static_cast<s32>(value + 0.5f), 100) : -1;
			};
			panel.darkEco() = eco(p.dark);
			panel.lightEco() = p.light ? eco(p.dark + 8) : 0;
			if (panel.gems() < 0 || panel.orbs() < 0 || panel.darkEco() < 0 || panel.lightEco() < 0)
				return false;

			const u64 features = m.Read<u64>(info + p.features), secrets = m.Read<u64>(info + p.secrets);
			const auto has = [features](int bit) { return features >> bit & 1; };
			// Four kinds of ammunition: red, yellow, blue and dark, as on the buttons.
			constexpr struct
			{
				u8 place, bit; // among the game's numbers, and the first of the weapons of this kind
				u8 more; // the first of the two larger magazines of Jak 3
				u16 most;
			} kinds[2][4] = {{{1, 7, 15, 50}, {0, 6, 15, 100}, {2, 8, 15, 100}, {3, 9, 15, 5}},
				{{1, 6, 25, 50}, {0, 9, 23, 100}, {2, 12, 27, 100}, {3, 15, 29, 5}}};
			for (u32 kind = 0; kind < 4; kind++)
			{
				const auto& k = kinds[p.light][kind];
				const float rounds = m.Read<float>(info + p.ammo + k.place * 4);
				// Larger magazines: one in Jak II, and in Jak 3 two that are found and one that is a secret to buy.
				u32 limit = k.most;
				if (!p.light)
					limit *= has(k.more) ? 2 : 1;
				else
				{
					const u32 step = kind == 3 ? k.most : k.most / 2;
					limit += (has(k.more) + has(k.more + 1)) * step + (secrets >> (54 + kind) & 1) * k.most;
				}
				if (!(rounds >= 0 && rounds <= 1000))
					return false;
				panel.setRounds(kind, static_cast<u32>(rounds));
				panel.setLimit(kind, limit);
				for (int i = 0; i < (p.light ? 3 : 1); i++)
					panel.guns() |= has(k.bit + i) ? 1 << (kind * 3 + i) : 0;
			}
			// What he has in his hands. The number of the gun stays when he puts it away.
			constexpr u32 with_gun = 1 << 19, with_dark = 1 << 22;
			const u32 focus = m.Read(target + 0xc4), gun = m.Of(target + p.target_gun, p.gun_type);
			const s32 held = gun ? m.Read<s32>(gun + 0x40) : 0;
			panel.selected() = -1;
			if (p.light ? held >= 26 && held <= 37 : held >= 1 && held <= 4)
			{
				constexpr s8 order[] = {0, 3, 0, 6, 9}; // Jak II: yellow, red, blue, dark
				panel.held() = p.light ? held - 26 + 1 : order[held] + 1;
				panel.selected() = focus & with_gun ? panel.held() - 1 : -1;
			}
			panel.powers() = static_cast<s32>(p.light ? features >> 40 & 0x7ff : (features >> 13 & 1) | (features >> 22 & 15) << 1);
			panel.changed() = (focus & with_dark ? 1 : 0) | (p.light && focus >> 23 & 1 ? 2 : 0);
			panel.wanted() = m.Read(info + p.wanted) == p.nil + 4;
			panel.vehicle() = focus >> 20 & 1;
			panel.condition() = panel.boost() = -1;
			if (p.light && panel.vehicle())
			{
				// The game shows these two with some vehicles only.
				const u32 pilot = m.Of(target + 0x984, p.pilot_type);
				const float left = m.Read<float>(info + 0x2f8);
				if (pilot && m.Process(pilot + 0x12c) && left >= 0)
					panel.condition() = static_cast<s32>(std::lround(std::min(left, 1.0f) * 100));
				if (pilot && m.Process(pilot + 0x134))
				{
					panel.boost() = std::clamp(m.Read<s32>(info + 0x2a0), 0, 3);
					panel.charging() = !(m.Read<float>(info + 0x31c) >= 1);
				}
			}

			const Story story{m, info};
			ReadMissions(m, story, settings, f);

			Body player;
			if (!player.Read(m, control))
				return false;
			const Map map = FindMap(m, story, info, features);
			panel.unexplored() = -1;
			if (map.number < 0)
				return true;
			const auto [right, down] = map.Place(player.x, player.z);
			panel.scene() = map.number + 1;
			// Beside the map he stays at its edge.
			panel.east() = static_cast<s32>(std::lround(std::clamp(right, -map.width / 2, map.width / 2) * 100));
			panel.north() = static_cast<s32>(std::lround(std::clamp(-down, -map.height / 2, map.height / 2) * 100));
			panel.facing() = Heading(map, player);
			panel.turned() = MapTurn(m, map);
			panel.unexplored() = 0;
			if (const u32 seen = !p.light && !map.city ? SeenOf(m, map.number) : 0)
			{
				for (u32 i = 0; i < SEEN_BYTES; i += 8)
					panel.unexplored() += 64 - std::popcount(m.Read<u64>(seen + i));
			}
			ReadMarks(m, map, player, f);
			return true;
		}

		/// The items of the game's display are objects with a method that draws them. Each type has the address of its own in a
		/// word that nothing writes after the start. Instead of it goes the function of the game that does nothing.
		std::vector<Switch> JakSwitches(const Memory& m, const Program& p)
		{
			constexpr u32 never = Bit(Item::Other);
			const u32 settings = Heap{m, p}.Of(p.settings, p.settings_type);
			if (m.Read(p.nil - 1) != p.nil || !settings)
				return {};
			// The one of the map draws the course of a race too, which the page does not have.
			const bool race = p.light ? m.Read<s32>(settings + 0xc + 0x188) >= 1 : m.Read<s32>(settings + 0xc + 0x16c) >= 0;
			constexpr u32 method = 16 + 15 * 4; // the word in a type
			std::vector<Switch> words;
			for (const Program::Drawn& item : p.display)
			{
				if (item.type)
					words.push_back({race && (item.items & Bit(Item::Map)) ? never : item.items, item.type + method, 0xffffffff, p.nothing, item.draw, false, item.type});
			}
			std::vector<Switch> switches = FixedSwitches(m, words);
			if (switches.empty())
				return {};
			// The page has these two on its map.
			for (const Program::Loaded& item : p.vehicle)
			{
				const u32 type = item.symbol ? m.Read(item.symbol) : 0;
				if (!type || type % 4 || m.Read(type) != item.symbol + 1)
					continue;
				const Switch word{Bit(Item::Map), type + method, 0xffffffff, p.nothing, type - item.back, false, type};
				for (const Switch& known : FixedSwitches(m, {&word, 1}))
					switches.push_back(known);
			}
			return switches;
		}

		std::vector<Switch> Jak2Switches(const Memory& m) { return JakSwitches(m, JAK_2); }
		template <const Program& p>
		std::vector<Switch> Jak3Switches(const Memory& m) { return JakSwitches(m, p); }

		bool ReadJak2(const Memory& m, Frame& f) { return ReadJak(m, JAK_2, f); }
		template <const Program& p>
		bool ReadJak3(const Memory& m, Frame& f) { return ReadJak(m, p, f); }

		/// A picture for the page: one texture of the game, or two that it sets side by side.
		struct Made
		{
			const char* name;
			const char* front;
			const char* back = nullptr;
			int overlap = 0, lower = 0; // where the second one is, in pixels: over the end of the first, and lower than that
		};

		/// The weapons have the numbers of Frame::Guns.
		constexpr Made JAK_2_MADE[] = {{"gun0", "hud-gun-red-01"}, {"gun3", "hud-gun-yellow-01"}, {"gun6", "hud-gun-blue-01", "hud-gun-blue-02", 2, 8},
			{"gun9", "hud-gun-purple-01"}, {"head", "hud-jak-head-01"}, {"darkhead", "hud-darkjak-head-01"}};
		constexpr Made JAK_3_MADE[] = {{"gun0", "hud-gunred-01a", "hud-gunred-common-01"}, {"gun1", "hud-gunred-02a", "hud-gunred-common-01"},
			{"gun2", "hud-gunred-03a", "hud-gunred-common-01"}, {"gun3", "hud-gunyellow-01a", "hud-gunyellow-common-01"},
			{"gun4", "hud-gunyellow-02a", "hud-gunyellow-common-01"}, {"gun5", "hud-gunyellow-03a", "hud-gunyellow-03b"},
			{"gun6", "hud-gunblue-01a", "hud-gunblue-common-01"}, {"gun7", "hud-gunblue-02a", "hud-gunblue-common-01", 0, 32},
			{"gun8", "hud-gunblue-03a", "hud-gunblue-common-01", 0, 32}, {"gun9", "hud-gunpurple-01a", "hud-gunpurple-common-01"},
			{"gun10", "hud-gunpurple-02a", "hud-gunpurple-common-01"}, {"gun11", "hud-gunpurple-03a", "hud-gunpurple-common-01"}};
		constexpr Made SIGNS[] = {{"marks", "mini-map-icons"}};

		constexpr u32 PAGE_SENT = 128; // 32-bit pixels in a row of what the game sends

		struct Entry
		{
			u32 width, height, depth, pixels, palette;
		};

		/// Copies a page of the game's textures: for both textures of each picture the size, the depth and the places, and then
		/// the words that the game sends to graphics memory for the whole page. It keeps them in main memory to send them again.
		bool GatherPage(const Heap& m, std::string_view wanted, std::span<const Made> made, Buffer& data)
		{
			const u32 levels = m.Of(m.p.levels, m.p.levels_type);
			u32 page = 0;
			for (u32 i = 0; levels && !page && i <= m.p.level_count; i++)
			{
				const u32 level = levels + m.p.first_level + i * m.p.level_size;
				if (i < m.p.level_count && m.Read(level + 0x10) != m.p.active)
					continue;
				for (u32 k = 0; k < 16 && !page; k++)
				{
					page = m.Of(level + m.p.level_pages + k * 4, m.p.page_type);
					if (page && !m.Named(page + 4, wanted))
						page = 0;
				}
			}
			// The page comes in up to three parts, and these textures are in the first.
			const u32 from = page ? m.Object(page + 0x18) : 0, words = page ? m.Read(page + 0x1c) : 0, start = m.Read(page + 0x20) * 4;
			if (!from || !words || words > 0x20000 || from + words * 4 > MEMORY_SIZE)
				return false;
			const auto find = [&](const char* name) {
				for (u32 i = 0; name && i < std::min(m.Read(page + 0xc), 300u); i++)
				{
					const u32 texture = m.Of(page + 0x7c + i * 4, m.p.texture_type);
					if (!texture || !m.Named(texture + 0x24, name))
						continue;
					constexpr u32 indices_8 = 0x13, indices_4 = 0x14;
					const u32 format = m.Read<u8>(texture + 6), width = m.Read<u16>(texture), height = m.Read<u16>(texture + 2);
					if ((format == indices_8 || format == indices_4) && width <= 128 && height <= 128)
						return Entry{width, height, format == indices_8 ? 8u : 4u, m.Read<u16>(texture + 0xa) * 256u - start, m.Read<u16>(texture + 0x18) * 256u - start};
				}
				return Entry{};
			};
			std::vector<Entry> entries;
			for (const Made& picture : made)
			{
				entries.push_back(find(picture.front));
				entries.push_back(find(picture.back));
			}
			const size_t head = entries.size() * sizeof(Entry);
			data.resize(head + words * 4);
			std::memcpy(data.data(), entries.data(), head);
			std::memcpy(data.data() + head, m.bytes.data() + from, words * 4);
			return true;
		}

		bool DrawPage(Bytes data, std::span<const Made> made, const Publish& publish)
		{
			std::vector<Entry> entries(made.size() * 2);
			const size_t head = entries.size() * sizeof(Entry);
			if (data.size() < head)
				return false;
			std::memcpy(entries.data(), data.data(), head);
			const Buffer graphics = InGraphics(data.subspan(head), PAGE_SENT);
			const auto decode = [&](const Entry& e, std::vector<u32>& image) {
				if (!e.width || e.pixels >= graphics.size() || e.palette >= graphics.size())
					return false;
				Texture t{"", static_cast<int>(e.width), static_cast<int>(e.height), static_cast<int>(e.depth), Layout::Local, 0, 0};
				t.stride = PAGE_SENT;
				return Decode(t, Bytes(graphics).subspan(e.pixels), Bytes(graphics).subspan(e.palette), [&](const char*, int, int, int, const std::vector<u32>& pixels) {
					image = pixels;
					return true;
				});
			};
			for (size_t i = 0; i < made.size(); i++)
			{
				const Made& picture = made[i];
				const Entry& front = entries[i * 2];
				Entry back = entries[i * 2 + 1];
				std::vector<u32> image, end;
				if (!decode(front, image) || (picture.back && !back.width))
					continue;
				if (picture.back)
				{
					// The game sends too little of the page of Jak 3: the palette of the last texture is not in it. It has the colours
					// of the ones beside it.
					constexpr size_t block = 256;
					if (back.palette + block <= graphics.size() && std::all_of(graphics.begin() + back.palette, graphics.begin() + back.palette + block, [](u8 b) { return !b; }))
						back.palette = front.palette;
					if (!decode(back, end))
						continue;
				}
				const int left = static_cast<int>(front.width) - picture.overlap;
				const int width = picture.back ? left + static_cast<int>(back.width) : left;
				const int height = std::max(static_cast<int>(front.height), picture.lower + static_cast<int>(back.height));
				std::vector<u32> whole(width * height);
				for (u32 at = 0; at < image.size(); at++)
					whole[at / front.width * width + at % front.width] = image[at];
				for (u32 at = 0; at < end.size(); at++)
				{
					if (end[at] >> 24)
						whole[(at / back.width + picture.lower) * width + left + at % back.width] = end[at];
				}
				if (!publish(picture.name, width, height, -1, whole))
					return false;
			}
			return true;
		}

		/// The signs of the maps, six to a row. The rest of the texture is empty. Jak II draws them twice as bright as they are.
		bool DrawSigns(Bytes data, const Publish& publish, u32 brightness)
		{
			return DrawPage(data, SIGNS, [&](const char* name, int width, int height, int, const std::vector<u32>& pixels) {
				constexpr int side = 6 * 20;
				if (width < side || height < side)
					return true;
				std::vector<u32> signs(side * side);
				for (int i = 0; i < side * side; i++)
				{
					const u32 c = pixels[i / side * width + i % side];
					const auto part = [&](int shift) { return std::min((c >> shift & 255) * brightness, 255u) << shift; };
					signs[i] = (c & 0xff000000) | part(16) | part(8) | part(0);
				}
				return publish(name, side, side, -1, signs);
			});
		}

		bool GatherDisplay2(Bytes memory, Buffer& data) { return GatherPage({{memory}, JAK_2}, "level-default-minimap", JAK_2_MADE, data); }
		template <const Program& p>
		bool GatherDisplay3(Bytes memory, Buffer& data) { return GatherPage({{memory}, p}, "level-default-minimap", JAK_3_MADE, data); }
		bool GatherSigns2(Bytes memory, Buffer& data) { return GatherPage({{memory}, JAK_2}, "ctywide-minimap", SIGNS, data); }
		template <const Program& p>
		bool GatherSigns3(Bytes memory, Buffer& data) { return GatherPage({{memory}, p}, "level-default-minimap", SIGNS, data); }
		bool DrawDisplay2(Bytes data, const Publish& publish) { return DrawPage(data, JAK_2_MADE, publish); }
		bool DrawDisplay3(Bytes data, const Publish& publish) { return DrawPage(data, JAK_3_MADE, publish); }
		bool DrawSigns2(Bytes data, const Publish& publish) { return DrawSigns(data, publish, 2); }
		bool DrawSigns3(Bytes data, const Publish& publish) { return DrawSigns(data, publish, 1); }

		/// What the player has seen of a level of Jak II, white, a pixel for each four of the map.
		bool GatherSeen(Bytes memory, Buffer& data)
		{
			const Heap m{{memory}, JAK_2};
			const u32 bigmap = m.Of(m.p.bigmap, m.p.bigmap_type);
			const u32 seen = bigmap ? SeenOf(m, m.Read<s32>(bigmap + 0x10)) : 0;
			if (!seen)
				return false;
			data.assign(memory.begin() + seen, memory.begin() + seen + SEEN_BYTES);
			return true;
		}

		bool DrawSeen(Bytes data, const Publish& publish)
		{
			std::vector<u32> image(SEEN_WIDTH * SEEN_HEIGHT);
			if (data.size() != SEEN_BYTES)
				return false;
			for (u32 i = 0; i < image.size(); i++)
				image[i] = data[i / 8] >> i % 8 & 1 ? 0xffffffff : 0;
			return publish("seen", SEEN_WIDTH, SEEN_HEIGHT, -1, image);
		}

		constexpr Drawing SEEN = {GatherSeen, DrawSeen}, JAK_2_DISPLAY = {GatherDisplay2, DrawDisplay2};
		template <const Program& p>
		constexpr Drawing JAK_3_DISPLAY = {GatherDisplay3<p>, DrawDisplay3};
		constexpr Drawing JAK_2_SIGNS = {GatherSigns2, DrawSigns2};
		template <const Program& p>
		constexpr Drawing JAK_3_SIGNS = {GatherSigns3<p>, DrawSigns3};

		constexpr Texture Drawn(const char* name, const Drawing& drawing) { return {name, 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &drawing}; }

		// The page asks for the first again whenever the player has seen more.
		constexpr Texture JAK_2_TEXTURES[] = {Drawn("seen", SEEN), Drawn("display", JAK_2_DISPLAY), Drawn("signs", JAK_2_SIGNS)};
		template <const Program& p>
		constexpr Texture JAK_3_TEXTURES[] = {Drawn("display", JAK_3_DISPLAY<p>), Drawn("signs", JAK_3_SIGNS<p>)};

		/// Makes a picture of flat colours twice as large, with slanted edges in smaller steps: a corner of a pixel takes the
		/// colour of the two neighbours that meet there when they are alike and the ones opposite are not.
		std::vector<u32> Doubled(const std::vector<u32>& from, int width, int height)
		{
			std::vector<u32> to(from.size() * 4);
			for (int y = 0; y < height; y++)
			{
				for (int x = 0; x < width; x++)
				{
					const u32* here = &from[y * width + x];
					const u32 up = here[y ? -width : 0], down = here[y + 1 < height ? width : 0];
					const u32 left = here[x ? -1 : 0], right = here[x + 1 < width ? 1 : 0];
					const bool edge = up != down && left != right;
					u32* corner = &to[(y * width * 2 + x) * 2];
					corner[0] = edge && left == up ? left : *here;
					corner[1] = edge && up == right ? right : *here;
					corner[width * 2] = edge && left == down ? left : *here;
					corner[width * 2 + 1] = edge && down == right ? right : *here;
				}
			}
			return to;
		}

		/// The maps are in one file: the sector where each begins, and in each the places of its palettes and indices, counted
		/// from behind the first four words. Jak 3 also has the size there.
		bool PublishMaps(const SectorReader& read, s32 scene, const Publish& publish, bool light)
		{
			constexpr u32 sector = 2048, colours = 1024;
			const DiscFile file = FindFile(read, "STR/WOMAP.STR");
			const u32 number = scene - 1;
			Buffer list(sector), bytes;
			if (!file.sector || number >= (light ? u32(JAK_3_MAPS) : 25u) || !read(file.sector, list))
				return false;
			const u32 begin = Word(list.data() + number * 4);
			const bool two = !light && number < u32(JAK_2_CITY);
			const u32 width = light ? JAK_3_SIZES[number].width : 512, height = light ? JAK_3_SIZES[number].height : 832;
			const u32 pixels = width * height, start = 16 + (two ? 2 : 1) * colours;
			bytes.resize((start + pixels + sector - 1) / sector * sector);
			if (!pixels || !begin || !read(file.sector + begin, bytes) || Word(bytes.data()) != 0 ||
				Word(bytes.data() + 4) != start - 16 || (light && (Word(bytes.data() + 8) != width || Word(bytes.data() + 12) != height)))
				return false;

			const Bytes indices = Bytes(bytes).subspan(start);
			const auto decode = [&](const char* name, u32 palette, u32 rows, u32 from, u32 set) {
				Buffer plane(width * rows);
				for (u32 i = 0; i < plane.size(); i++)
				{
					// Jak 3 has columns of 256 pixels one after the other.
					const u32 x = i % width, y = i / width;
					plane[i] = indices[from + (light ? (x / 256 * rows + y) * 256 + x % 256 : i)] | set;
				}
				Texture t{name, static_cast<int>(width), static_cast<int>(rows), 8, Layout::Linear, 0, 0};
				const Publish twice = [&](const char*, int w, int h, int, const std::vector<u32>& picture) {
					return publish(name, w * 2, h * 2, -1, Doubled(picture, w, h));
				};
				// The desert is large, and painted without hard edges.
				const bool soft = light && number == JAK_3_DESERT;
				return Decode(t, plane, Bytes(bytes).subspan(16 + palette * colours, colours), soft ? publish : twice);
			};
			if (!two)
				return decode("map", 0, height, 0, 0);
			// A level of Jak II is a plate, and the map to lay over it where the player has been. The game sets the highest bit of
			// an index to show it.
			return decode("map", 0, height / 2, 0, 0) && decode("ground", 1, height / 2, pixels / 2, 0x80);
		}

		bool PublishJak2(const SectorReader& read, s32 scene, const Publish& publish) { return PublishMaps(read, scene, publish, false); }
		bool PublishJak3(const SectorReader& read, s32 scene, const Publish& publish) { return PublishMaps(read, scene, publish, true); }
	} // namespace

	constexpr Panel Jak2Panel = {
		.read = ReadJak2,
		.memory = JAK_2_TEXTURES,
		.disc = PublishJak2,
		.switches = Jak2Switches,
	};
	constexpr Panel Jak3Panel = {
		.read = ReadJak3<JAK_3>,
		.memory = JAK_3_TEXTURES<JAK_3>,
		.disc = PublishJak3,
		.switches = Jak3Switches<JAK_3>,
	};
	constexpr Panel Jak3EuropePanel = {
		.read = ReadJak3<JAK_3_EUROPE>,
		.memory = JAK_3_TEXTURES<JAK_3_EUROPE>,
		.disc = PublishJak3,
		.switches = Jak3Switches<JAK_3_EUROPE>,
	};
} // namespace GamePanels

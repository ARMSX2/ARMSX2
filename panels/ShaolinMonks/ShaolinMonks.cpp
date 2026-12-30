// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Mortal Kombat: Shaolin Monks, the US and European discs. Its story, for one player or two (which it calls Ko-op). It has no panel for
// the fights of its Versus mode.

#include "GamePanels/ShaolinMonksFrame.h"
#include "panels/ShaolinMonks/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <iterator>
#include <string_view>

namespace GamePanels
{
	namespace
	{
		struct Program
		{
			u32 progress, menu, light, gauges, wait, textures, rooms, height;
			u32 globals; // The tables after the room list all move together.
		};
		constexpr Program US{0x4d8b80, 0x4c49e8, 0x51326c, 0x4eba14, 0x4f4ba4, 0x4efe94, 0x579c60, 0x4bbc14, 0};
		constexpr Program EUROPE{0x4d8e70, 0x4c4c88, 0x51353c, 0x4ebce4, 0x4f4e74, 0x4f0164, 0x579fb0, 0x4bbe84, 0x300};

		// What the game keeps in its saves is one object, with a part for each player in every table of it.
		constexpr u32 MODE = 0x88, HEALTH_PARTS = 0x90, HEALTH_PART = 0x94; // in it
		constexpr u32 MOVES = 0x1c4, MOVES_SIZE = 0x1c; // a byte each: the levels of the special moves, and whether he has a combo
		constexpr u32 FIRST_COMBO = 13;
		constexpr u32 RESULTS = 0x4ba0, RESULTS_SIZE = 0x60; // kills, experience, the best combo, the meter
		constexpr s32 STORY = 0, KO_OP = 1;

		constexpr u32 IN_LEVEL = 0xa0, IN_FILM = 0x9c; // from the address of the progress pointer
		constexpr u32 BLACK_BARS = 0x6fb478; // the picture that makes the screen as wide as a film's, or 0

		// A table for each player.
		constexpr u32 FIGHTERS[MONKS_FIGHTERS] = {0x67c5a8, 0x67c5b4};
		constexpr u32 BODIES[MONKS_FIGHTERS] = {0x6826a8, 0x6826ac};
		constexpr u32 ENERGY = 0x5cce30, ENERGY_SIZE = 0x24;

		// The game's numbers for the characters that the story has, in the order of MONKS_WHO.
		constexpr s16 CHARACTERS[] = {0, 1, 0x58, 0x52};

		// The numbers of the texts with the names of all the fatalities that the players have found, in the order in which they
		// found them. Each character's names follow each other from this one on.
		constexpr u32 FOUND = 0x5c3c9c, FOUND_COUNT = 0x5c42dc, MOST_FOUND = 64;
		constexpr u32 FIRST_FATALITY[std::size(CHARACTERS)] = {0x426, 0x432, 0x43e, 0x456};
		constexpr u32 MOST_FATALITIES = 12;

		// What the player can pick up or open, a bit each, and a list for each room of the numbers of the ones that are secrets.
		constexpr u32 TAKEN = 0x5d8280;
		constexpr u32 ROOM_COUNT = 130, ROOM_SIZE = 30, NO_SECRET = 0xff;
		constexpr u16 FIRST_BITS[ROOM_SIZE - 2] = {0x65, 0x65, 0x65, 0x65, 0x65, 0x65, 0x65, 0x65, 0x65, 0xa6, 0xa6, 0xa6, 0xa6, 0xa6, 0xa6,
			0xa6, 0xa6, 0, 0x168, 0x5c, 0x157, 0x157, 0x157, 0x157, 0x157, 0x157, 0x157, 0x157};

		// The map of the room, which the game lays over its own screen while the player wants it.
		constexpr u32 MAP = 0x5d16d0;
		constexpr u32 MAP_ICONS = MAP + 0xbc, MAP_ICON_COUNT = 32;
		constexpr int MAP_SIZE = 128;
		constexpr u32 TEXTURE_SIZE = 0x430, TEXTURE_COUNT = 0x141;

		/// The game's description of the picture of the room's map, or 0 while it has none in the memory of the GS.
		u32 MapTexture(const Program& p, const Memory& m)
		{
			const u32 picture = m.Object(p.globals + MAP + 0x10), textures = m.Object(m.Object(p.textures) + 0x20), number = m.Read(picture + 0x128);
			if (m.Read(p.globals + MAP + 4) != 1 || !picture || number >= TEXTURE_COUNT)
				return 0;
			const u32 at = textures + number * TEXTURE_SIZE;
			constexpr u16 indexed = 0x13;
			const bool right = m.Read<u16>(at + 8) == MAP_SIZE && m.Read<u16>(at + 0xa) == MAP_SIZE && m.Read<u16>(at + 0xc) == indexed &&
							   m.Read<u16>(at + 0x10) == MAP_SIZE / 64 && (m.Read<u16>(at + 0x16) & 1);
			return right ? at : 0;
		}

		template <const Program& p>
		bool FindMap(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			const u32 at = MapTexture(p, m);
			if (!at)
				return false;
			constexpr u32 block = 256;
			texture.pixels = m.Read(at + 0x20) * block;
			texture.palette = m.Read<u16>(at + 0x12) * block;
			return true;
		}

		/// Turns places in the room into places on its map.
		struct RoomMap
		{
			RoomMap(const Program& p, const Memory& m)
			{
				const u32 at = m.Object(p.globals + MAP + 0xc);
				across = m.Read<float>(at);
				down = m.Read<float>(at + 4);
				turn = m.Read<float>(at + 8);
				left = m.Read<s32>(at + 0xc) - MAP_SIZE / 2;
				top = m.Read<s32>(at + 0x10) - MAP_SIZE / 2;
				x = m.Read<float>(p.globals + MAP + 0x50);
				z = m.Read<float>(p.globals + MAP + 0x58);
				const auto on_map = [](s32 v) { return v >= -MAP_SIZE / 2 && v <= MAP_SIZE / 2; };
				good = at && across > 0 && down > 0 && std::abs(turn) <= 360 && on_map(left) && on_map(top) && std::abs(x) < 1e6f &&
					   std::abs(z) < 1e6f;
			}

			/// In hundredths of its pixels from its centre, to the east and to the north. False for one outside of it.
			bool Place(float at_x, float at_z, s32& east, s32& north) const
			{
				const float radians = turn * 3.14159265f / 180, s = std::sin(radians), c = std::cos(radians);
				const float right = left + ((at_x - x) * c - (at_z - z) * s) / across;
				const float up = -top + ((at_z - z) * c + (at_x - x) * s) / down;
				constexpr float edge = MAP_SIZE / 2;
				if (!(std::abs(right) <= edge && std::abs(up) <= edge))
					return false;
				east = std::lround(right * 100);
				north = std::lround(up * 100);
				return true;
			}

			float across, down, turn, x, z;
			s32 left, top;
			bool good;
		};

		void ReadMap(const Program& p, const Memory& m, Frame& f, const u32* fighters)
		{
			ShaolinMonksFrame panel{f};
			const u32 texture = MapTexture(p, m);
			const RoomMap map(p, m);
			const s32 number = m.Read<s32>(texture + 0x240);
			if (!texture || !map.good || number <= 0)
				return;
			// Where a room has no map the last one's pictures stay.
			panel.scene() = panel.room() = number;
			for (s32 i = 0; i < panel.members(); i++)
			{
				panel.onMap(i) = map.Place(m.Read<float>(fighters[i] + 0x80), m.Read<float>(fighters[i] + 0x88), panel.east(i), panel.north(i));
				const float turn = m.Read<float>(fighters[i] + 0x94) * 360 / 4096 + 180 - map.turn;
				if (std::abs(turn) < 1e6f)
					panel.facing(i) = (std::lround(turn) % 360 + 360) % 360;
			}
			for (u32 i = 0; i < MAP_ICON_COUNT && panel.nearby() < static_cast<s32>(MONKS_MOST_MARKS); i++)
			{
				const u32 icon = p.globals + MAP_ICONS + i * 16, thing = m.Object(icon), kind = m.Read(icon + 12);
				s32 east, north;
				if (!thing || !m.Read(icon + 4) || kind >= MONKS_MARK_KINDS || !map.Place(m.Read<float>(thing + 4), m.Read<float>(thing + 12), east, north))
					continue;
				const u32 index = panel.nearby()++;
				panel.setMarkKind(index, kind);
				panel.setMarkEast(index, east);
				panel.setMarkNorth(index, north);
			}
		}

		void CountSecrets(const Program& p, const Memory& m, Frame& f)
		{
			ShaolinMonksFrame panel{f};
			for (u32 room = 0; room < ROOM_COUNT; room++)
			{
				u32 secrets = 0, taken = 0;
				for (u32 i = 0; i < std::size(FIRST_BITS); i++)
				{
					const u32 number = m.Read<u8>(p.rooms + room * ROOM_SIZE + 2 + i);
					if (number == NO_SECRET)
						continue;
					const u32 bit = FIRST_BITS[i] + number;
					secrets++;
					taken += m.Read(p.globals + TAKEN + bit / 32 * 4) >> bit % 32 & 1;
				}
				panel.secretsCap() += secrets != 0;
				panel.secrets() += secrets && taken == secrets;
			}
		}

		bool ReadFighter(const Program& p, const Memory& m, u32 progress, u32 player, u32 fighter, ShaolinMonksFrame panel)
		{
			const s16* const who = std::find(std::begin(CHARACTERS), std::end(CHARACTERS), m.Read<s16>(fighter + 0x1e0e));
			if (!fighter || m.Read(fighter + 0x68) != player + 1 || who == std::end(CHARACTERS))
				return false;
			panel.who(player) = static_cast<s32>(who - CHARACTERS);

			const float energy = m.Read<float>(p.globals + ENERGY + player * ENERGY_SIZE);
			const u32 results = progress + RESULTS + player * RESULTS_SIZE, parts = m.Read(results + 0x40);
			// The game's own display follows this one a little later.
			const float meter = m.Read<float>(results + 0x18);
			const s32 experience = m.Read<s32>(results + 4);
			if (!(energy >= 0 && energy <= 100) || !(meter >= 0 && meter <= MONKS_FULL_PART * MONKS_PARTS) || parts > MONKS_PARTS)
				return false;
			if (experience < 0 || experience > 9999999)
				return false;
			panel.energy(player) = std::lround(energy);
			panel.rage(player) = std::lround(meter);
			panel.parts(player) = parts;
			panel.experience(player) = experience;
			panel.bestCombo(player) = std::clamp(m.Read<s32>(results + 8), 0, 9999);

			const u32 moves = progress + MOVES + player * MOVES_SIZE;
			for (u32 i = 0; i < MONKS_SPECIALS; i++)
			{
				const u32 level = m.Read<u8>(moves + i);
				if (level > 5)
					return false;
				panel.moves(player) |= level << i * 4;
			}
			for (u32 i = 0; i < 5; i++)
				panel.moves(player) |= (m.Read<u8>(moves + FIRST_COMBO + i) != 0) << (MONKS_COMBO_BIT + i);

			const u32 found = m.Read(p.globals + FOUND_COUNT);
			for (u32 i = 0; i < found && found <= MOST_FOUND; i++)
			{
				const u32 number = m.Read(p.globals + FOUND + i * 4) - FIRST_FATALITY[panel.who(player)];
				if (number < MOST_FATALITIES)
					panel.found(player) |= 1 << number;
			}
			return true;
		}

		template <const Program& p>
		bool ReadShaolinMonks(const Memory& m, Frame& f)
		{
			ShaolinMonksFrame panel{f};
			if (m.Read(p.progress + IN_LEVEL) != 1 || m.Read(p.progress + IN_FILM) || m.Read(p.menu) || !m.Read(p.light))
				return false;
			if (!m.Read(p.gauges) || m.Read(p.gauges + 4) || m.Read(p.wait))
				return false;
			// In a scene that the game plays itself this picture is there and not hidden.
			const u32 bars = m.Object(p.globals + BLACK_BARS), progress = m.Object(p.progress);
			if (!bars || !m.Read<u8>(bars + 0x70) || !progress)
				return false;
			const s32 mode = m.Read<s32>(progress + MODE);
			if (mode != STORY && mode != KO_OP)
				return false;

			panel.members() = mode == KO_OP ? 2 : 1;
			const s32 parts = m.Read<s32>(progress + HEALTH_PARTS), part = m.Read<s32>(progress + HEALTH_PART);
			if (parts < 1 || parts > 10 || part < 1 || part > 2000)
				return false;
			u32 fighters[MONKS_FIGHTERS];
			for (s32 i = 0; i < panel.members(); i++)
			{
				fighters[i] = m.Object(p.globals + FIGHTERS[i]);
				const u32 body = m.Object(p.globals + BODIES[i]);
				const s32 health = m.Read<s32>(body + 0x398);
				if (!body || health < -parts * part || !ReadFighter(p, m, progress, i, fighters[i], panel))
					return false;
				panel.health() += std::max(health, 0); // two players share one bar
			}
			panel.capacity() = parts * part;
			if (panel.health() > panel.capacity())
				return false;
			CountSecrets(p, m, f);
			ReadMap(p, m, f, fighters);
			return true;
		}

		// The moves are a tree of the game's menu: a branch for each character, and in it one for each kind of move, whose name says
		// which. The game reads it with its first level and then keeps it.
		constexpr u32 TREE = 0x5d2670, TREE_IS_THERE = TREE + 8;
		constexpr u32 TEXTS = 0x5e3768, TEXT_COUNT = 1751;
		constexpr u32 SPECIALS = 0x1cd, COMBOS = 0x1cf, FATALITIES = 0x190;
		constexpr u32 MOST_BRANCHES = 16;

		/// A branch or a move.
		struct Node
		{
			const Memory& m;
			u32 at, texts;

			u32 Count() const { return std::min(m.Read(at + 0xc), MOST_BRANCHES); }
			Node Child(u32 i) const { return {m, m.Object(m.Object(at + 0x14) + i * 4), texts}; }
			u32 Name() const { return m.Read(at + 0x18); }

			std::string_view Text(u32 number) const
			{
				const u32 text = number < TEXT_COUNT ? m.Read(texts + number * 4) : 0;
				constexpr u32 longest = 400;
				if (text < 0x100000 || text > MEMORY_SIZE - longest)
					return {};
				const std::string_view all(reinterpret_cast<const char*>(m.bytes.data() + text), longest);
				return all.substr(0, all.find('\0'));
			}
			std::string_view Title() const { return Text(Name()); }
			std::string_view Description() const { return Text(m.Read(at + 0x1c)); }
			u32 Cost() const { return static_cast<u32>(std::clamp(m.Read<s32>(at + 0x28), 0, 0xffff)); }
		};

		template <u32 N>
		void Write(char (&to)[N], std::string_view text)
		{
			while (!text.empty() && (text.back() == ' ' || text.back() == '.'))
				text.remove_suffix(1);
			while (!text.empty() && text.front() == ' ')
				text.remove_prefix(1);
			// The last character stays 0.
			text.copy(to, N - 1);
		}

		template <const Program& p>
		bool GatherMoves(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const u32 tree = m.Object(p.globals + TREE);
			if (!tree || m.Read(p.globals + TREE_IS_THERE) != 1)
				return false;
			std::vector<MonksMove> moves;
			const auto add = [&](u32 who, MonksKind kind, u32 button, u32 number, const Node& node, std::string_view name) {
				const std::string_view text = node.Description();
				MonksMove& move = moves.emplace_back();
				move.what = who | static_cast<u32>(kind) << 4 | button << 8 | number << 12 | node.Cost() << 16;
				Write(move.name, name.empty() ? text.substr(0, text.find('\n')) : name);
				Write(move.buttons, text.substr(text.rfind('\n') + 1));
			};
			const Node root{m, tree, m.Object(p.globals + TEXTS)};
			const u32 branches = m.Object(tree + 0x10);
			for (u32 i = 0; branches && i < root.Count(); i++)
			{
				const Node character{m, m.Object(branches + i * 4), root.texts};
				const s16* const found = std::find(std::begin(CHARACTERS), std::end(CHARACTERS), static_cast<s16>(character.Name()));
				if (found == std::end(CHARACTERS))
					return false;
				const u32 who = static_cast<u32>(found - CHARACTERS);
				for (u32 k = 0; k < character.Count(); k++)
				{
					const Node kind = character.Child(k);
					for (u32 a = 0; a < kind.Count(); a++)
					{
						const Node child = kind.Child(a);
						if (kind.Name() == SPECIALS)
						{
							for (u32 b = 0; b < child.Count(); b++)
								add(who, MonksKind::Special, a, b, child.Child(b), {});
						}
						else if (kind.Name() == COMBOS)
						{
							// "Combo: " comes before the name.
							const std::string_view text = child.Description().substr(0, child.Description().find('\n'));
							add(who, MonksKind::Combo, 0, a, child, text.substr(text.find(':') + 1));
						}
						else if (kind.Name() == FATALITIES)
						{
							add(who, MonksKind::Fatality, 0, child.Name() - FIRST_FATALITY[who], child, child.Title());
						}
					}
				}
			}
			// None of the game's own is without one of the two.
			if (moves.empty() || !std::all_of(moves.begin(), moves.end(), [](const MonksMove& move) { return move.name[0] && move.buttons[0]; }))
				return false;
			data.resize(moves.size() * sizeof(MonksMove));
			std::memcpy(data.data(), moves.data(), data.size());
			return true;
		}

		bool PublishMoves(Bytes data, const Publish& publish)
		{
			std::vector<MonksMove> moves(data.size() / sizeof(MonksMove));
			std::memcpy(moves.data(), data.data(), moves.size() * sizeof(MonksMove));
			return PublishNumbers(publish, "moves", moves);
		}

		template <const Program& p>
		constexpr Drawing MOVE_LIST = {GatherMoves<p>, PublishMoves};

		// The game keeps all of these in the memory of the GS while a level runs. The map comes first: its part of the pictures is
		// the one that changes with the room.
		template <const Program& p>
		constexpr Texture SHAOLIN_MONKS_TEXTURES[] = {
			{"room", MAP_SIZE, MAP_SIZE, 8, Layout::Local, 0, 0, 0, 0, 0, FindMap<p>},
			{"moves", 0, 0, 8, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &MOVE_LIST<p>},
			{"letters", 256, 256, 8, Layout::Local, 0x3de400, 0x3ee400, 0x6c4a8c72, 0xa591d7ed},
			{"small", 128, 128, 8, Layout::Local, 0x3ee800, 0x3f2800, 0xeead6563, 0xc515e78a},
			{"gauges", 256, 256, 8, Layout::Local, 0x328800, 0x338800, 0xd301b20e, 0x21f9f301},
			{"frames", 128, 128, 8, Layout::Local, 0x34d400, 0x351400, 0x044c7b8a, 0x80bc1419},
		};

		/// The height on the screen that all of the player's gauges count from. The game sets it with its gauges and after its menu,
		/// and only their drawing goes by it. Two players have gauges on both sides, and they stay.
		template <const Program& p>
		std::vector<Switch> ShaolinMonksSwitches(const Memory& m)
		{
			constexpr u32 items = Bit(Item::Health) | Bit(Item::Energy) | Bit(Item::Rage) | Bit(Item::HeroPoints);
			constexpr Switch height = {items, p.height, ~0u, std::bit_cast<u32>(-1000.0f), std::bit_cast<u32>(32.0f)};
			const u32 progress = m.Object(p.progress);
			if (!progress || m.Read<s32>(progress + MODE) != STORY)
				return {};
			return FixedSwitches(m, {&height, 1});
		}

		template <const Program& p>
		constexpr Panel MONKS = {
			.read = ReadShaolinMonks<p>,
			.memory = SHAOLIN_MONKS_TEXTURES<p>,
			.switches = ShaolinMonksSwitches<p>,
			.side_by_side = true,
		};
	} // namespace

	constexpr Panel ShaolinMonksPanel = MONKS<US>;
	constexpr Panel ShaolinMonksEuropePanel = MONKS<EUROPE>;
} // namespace GamePanels

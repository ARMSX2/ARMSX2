// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Black. Only the table of mission numbers moves on the European disc.

#include "panels/Black/Layout.h"
#include "GamePanels/ModelPicture.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <span>
#include <string>

namespace GamePanels
{
	namespace
	{
		/// The game itself, which kind of play it is in (a pointer), and its display, whose mode says what of it is drawn.
		constexpr u32 GAME_POINTER = 0x40f0e0, GAME = 0x49c000;
		constexpr u32 PLAY = GAME + 0x21070, MISSION = GAME + 0x20f78;
		constexpr u32 DIFFICULTY = GAME + 0x2014c, LEVEL = GAME + 0x2020c;
		constexpr u32 DISPLAY_POINTER = 0x40f518, DISPLAY = 0x5a8680, DISPLAY_MODE = DISPLAY + 0x8c;
		constexpr u32 WHOLE_DISPLAY = 1;
		/// The words on black with which a mission begins, and how far they have come: 0 when they are over.
		constexpr u32 OPENING_WORDS = 0x6d4f00, OPENING_STEP = OPENING_WORDS + 0x160;

		constexpr u32 PLAYER_POINTER = 0x40f4d0, PLAYER = 0x5a8a80;
		constexpr u32 PERSON = PLAYER + 0x30; // what everybody in the game has, with its class
		constexpr u32 PERSON_CLASS = 0x3dc5f8;
		constexpr u32 HEALTH = PLAYER + 0x328, FIRST_AID = PLAYER + 0x8d1;
		constexpr u32 ROUNDS = PLAYER + 0x2b0; // a number for each kind; grenades are one of them
		constexpr u32 KINDS_OF_ROUNDS = 10, GRENADES = 7;
		constexpr u32 SUPPRESSORS = PLAYER + 0x2c4; // a pointer to a byte for each kind of weapon
		constexpr u32 CARRIED = PLAYER + 0x2d0, IN_HAND = PLAYER + 0x2d4;
		constexpr u32 NEVER_RUNS_OUT = PLAYER + 0x5ca0;

		constexpr u32 WEAPONS_POINTER = 0x40f4e0, KINDS_OF_WEAPONS = 17;

		constexpr u32 OBJECTIVES = PLAYER + 0x8f0, ACHIEVED_POINTER = 0x40f4dc;
		constexpr u32 MOST_OBJECTIVES = 64;
		/// For each mission, in the order of the disc's level table, how many secondary objectives each difficulty asks for.
		constexpr u32 WANTED = 0x3bcb28;
		constexpr u32 LEVEL_COUNT = 8;

		constexpr u32 TEXTS_POINTER = 0x40f4c4, MOST_TEXTS = 20000;

		/// The game finds its texts by numbers it makes of their names. These are for the levels, the difficulties, the ways
		/// to fire, and the rounds of each kind of weapon (0 where the game has no name for them).
		constexpr u32 LEVEL_NAMES[] = {0xcf4a7ad1, 0xb84d4a47, 0x21441bfd, 0x56432b6b, 0xc827bec8, 0xbf208e5e, 0x2629dfe4,
			0x512eef72, 0xc191f2e3};
		constexpr u32 DIFFICULTIES[] = {0xbf4a3fd5, 0x87471dcb, 0xc8c2ba90, 0xe01d3737};
		constexpr u32 NO_OBJECTIVE = 0x077adbaa;
		constexpr u32 FIRE_MODES[] = {0x61b5ea23, 0x318cea77, 0xd4ffcb44};
		constexpr u32 HOLLOW_POINT = 0xf65ec77a, SHRAPNEL = 0x39615d5a, HIGH_CALIBRE = 0x72e086a4, LEAD_TIP = 0x955fc667,
					  HIGH_VELOCITY = 0x1f3d624f, ROCKET = 0x3aa0b866, FRAGMENTS = 0x140e6f33;
		constexpr u32 ROUNDS_OF[KINDS_OF_WEAPONS] = {HOLLOW_POINT, SHRAPNEL, HIGH_CALIBRE, LEAD_TIP, HIGH_VELOCITY, HIGH_VELOCITY,
			ROCKET, FRAGMENTS, 0, 0, HIGH_VELOCITY, HOLLOW_POINT, HIGH_VELOCITY, SHRAPNEL, HOLLOW_POINT, LEAD_TIP, HIGH_VELOCITY};

		/// Where a text of the game is, or 0. They are sorted by their numbers, which count as signed ones.
		u32 FindText(const Memory& m, u32 number)
		{
			const u32 texts = m.Object(m.Object(TEXTS_POINTER) + 0xd10);
			const u32 count = m.Read(texts + 8), list = m.Object(texts + 0xc);
			if (!texts || !list || !count || count > MOST_TEXTS)
				return 0;
			u32 low = 0, high = count;
			while (low < high)
			{
				const u32 middle = (low + high) / 2;
				const u32 entry = m.Read(list + 4 * middle); // the texts lie close together, at any address
				if (entry < 0x100000 || entry > MEMORY_SIZE - 0x1000)
					return 0;
				const s32 here = m.Read<s32>(entry);
				if (here == static_cast<s32>(number))
					return entry + 4;
				if (here < static_cast<s32>(number))
					low = middle + 1;
				else
					high = middle;
			}
			return 0;
		}

		/// Copies a text of the game in UTF-8, four bytes to a value, and cuts one that is too long before a character. Leaves
		/// nothing when it is not a text.
		void PutText(const Memory& m, u32 number, std::span<s32> out)
		{
			const u32 at = number ? FindText(m, number) : 0;
			if (!at)
				return;
			const u32 room = static_cast<u32>(out.size()) * 4;
			u32 size = 0;
			for (u32 i = 0;;)
			{
				const u8 first = m.Read<u8>(at + i);
				if (!first)
				{
					size = i;
					break;
				}
				const u32 ones = std::countl_one(first), length = std::max(ones, 1u); // as many as it has bytes, or none for one
				if (ones == 1 || ones > 3 || first == 0xc0 || first == 0xc1 || first < ' ')
					return;
				for (u32 k = 1; k < length; k++)
				{
					if ((m.Read<u8>(at + i + k) & 0xc0) != 0x80)
						return;
				}
				if (i + length > room)
				{
					size = i;
					break;
				}
				i += length;
			}
			for (u32 i = 0; i < size; i++)
				out[i / 4] |= static_cast<s32>(u32(m.Read<u8>(at + i)) << (i % 4 * 8));
		}

		std::span<s32> Part(Frame& f, u32 at, u32 size)
		{
			return std::span(f).subspan(Points + at, size);
		}

		struct Carried
		{
			u32 kind, loaded, magazine, spare, mode;
			bool switches, has_suppressor, suppressed;
			u32 name;
		};

		/// One of the weapons he carries. False when it is none of his, or does not hold together.
		bool ReadWeapon(const Memory& m, u32 gun, Carried& w)
		{
			const u32 kinds = m.Object(m.Object(WEAPONS_POINTER));
			const u32 table = m.Object(kinds + 4);
			w.kind = m.Read<u8>(gun);
			if (!table || m.Read<u8>(kinds + 1) != KINDS_OF_WEAPONS || w.kind >= KINDS_OF_WEAPONS)
				return false;
			const u32 entry = table + 0x20 * w.kind;
			const u32 build = m.Object(entry + 8), look = m.Object(entry + 0x18), state = m.Object(gun + 0xf4);
			if (!build || !look || !state || m.Read(gun + 0xf0) != PERSON || m.Read(gun + 0xe8) != entry ||
				m.Read(gun + 0xec) != build || m.Read(state + 4) != gun || m.Read(state + 8) != build)
				return false;
			const u32 rounds = m.Read(build + 0x64);
			w.loaded = m.Read<u16>(state + 0x18);
			w.magazine = m.Read(build + 0x60);
			w.mode = m.Read<u8>(state + 0x20);
			if (rounds >= KINDS_OF_ROUNDS || !w.magazine || w.magazine > 999 || w.loaded > w.magazine || w.mode >= std::size(FIRE_MODES))
				return false;
			// What the game writes there when he never runs out.
			w.spare = m.Read<u8>(NEVER_RUNS_OUT) ? 999 : m.Read<u16>(ROUNDS + 2 * rounds);
			w.switches = m.Read<u8>(build + 0xc4) != 0;
			w.suppressed = m.Read<u8>(gun + 0x108) == 1;
			const u32 suppressors = m.Object(SUPPRESSORS);
			w.has_suppressor = w.suppressed || (suppressors && m.Read<u8>(suppressors + w.kind) == 1);
			w.name = m.Read(look + 0xc);
			return w.spare <= 999;
		}

		void ReadWeapons(const Memory& m, Frame& f)
		{
			f[Selected] = -1;
			const u32 carried = m.Object(CARRIED), in_hand = m.Read(IN_HAND);
			for (u32 slot = 0; carried && slot < BLACK_WEAPONS; slot++)
			{
				Carried w;
				const u32 gun = m.Object(carried + 4 * slot);
				if (!gun || !ReadWeapon(m, gun, w))
					continue;
				const u32 at = BLACK_WEAPON_SIZE * f[Weapons];
				f[Points + at] = static_cast<s32>(w.loaded << 16 | w.magazine);
				f[Points + at + 1] = static_cast<s32>(w.spare << 16 | (w.switches ? BLACK_SWITCHES : 0) |
													  (w.has_suppressor ? BLACK_HAS_SUPPRESSOR : 0) | (w.suppressed ? BLACK_SUPPRESSED : 0) |
													  w.kind << BLACK_KIND_SHIFT);
				PutText(m, w.name, Part(f, at + 2, BLACK_WEAPON_SIZE - 2));
				if (gun == in_hand)
				{
					f[Selected] = f[Weapons];
					if (w.switches)
						PutText(m, FIRE_MODES[w.mode], Part(f, BLACK_FIRE_MODE, BLACK_ROUNDS - BLACK_FIRE_MODE));
					PutText(m, ROUNDS_OF[w.kind], Part(f, BLACK_ROUNDS, BLACK_OBJECTIVE - BLACK_ROUNDS));
				}
				f[Weapons]++;
			}
		}

		/// What the game's pause menu has about the mission: the primary objective he is at, how many he has achieved, and the
		/// kinds of secondary ones, which the easiest difficulty does without. False when the list does not hold together.
		bool ReadObjectives(const Memory& m, u32 difficulty, u32 levels, Frame& f)
		{
			const u32 list = m.Object(OBJECTIVES), count = m.Read(OBJECTIVES + 4);
			const u32 achieved = m.Object(m.Object(ACHIEVED_POINTER));
			if (!list || !achieved || !count || count > MOST_OBJECTIVES)
				return false;
			constexpr u32 current = 1, begun = 2, last_step = 3;
			std::array<s32, BLACK_KINDS> all{};
			bool found = false;
			for (u32 i = 0; i < count; i++)
			{
				const u32 entry = list + 12 * i, about = m.Object(entry), step = m.Read(entry + 8);
				const s32 parts = m.Read<s8>(about + 0x14);
				if (!about || step > last_step || parts < 0)
					return false;
				const u32 kind = m.Read<u8>(about + 0x15) >> 1 & 0x1f; // a bit for each, or none for a primary one
				if (kind)
					all[std::min<u32>(std::countr_zero(kind), BLACK_KINDS - 1)] += parts;
				if (kind || found || (step != current && step != begun))
					continue;
				found = true;
				PutText(m, m.Read(about + 0x10), Part(f, BLACK_OBJECTIVE, BLACK_LEVEL - BLACK_OBJECTIVE));
				// It says how far he has come only after the first part.
				const s32 part = m.Read<s32>(entry + 4) - 1;
				if (parts > 1 && step == begun && part > 0 && part <= parts)
					f[Points + BLACK_PARTS] = part << 16 | parts;
			}

			// Between two of them it has a text for that.
			if (!found)
			{
				PutText(m, NO_OBJECTIVE, Part(f, BLACK_OBJECTIVE, BLACK_LEVEL - BLACK_OBJECTIVE));
				f[Points + BLACK_PARTS] = -1;
			}

			constexpr u32 destruction = 0, hardest = std::size(DIFFICULTIES) - 1;
			for (u32 k = 0; k < BLACK_KINDS; k++)
			{
				const s32 done = m.Read<s8>(achieved + 0x16 + k);
				if (done < 0 || done > all[k])
					return false;
				if (!difficulty || (k == destruction && difficulty != hardest))
					continue;
				f[Points + BLACK_COUNTS + k] = done << 16 | all[k];
				f[SecondaryDone] += done;
				f[SecondaryAll] += all[k];
			}
			f[PrimaryDone] = m.Read<s8>(achieved + 0x15);
			for (u32 i = 0; i < LEVEL_COUNT; i++)
			{
				if (m.Read<u8>(levels + i) == m.Read<u8>(LEVEL))
					f[SecondaryWanted] = std::min<s32>(m.Read<s16>(WANTED + 0x50 * i + 0x14 * difficulty + 4), f[SecondaryAll]);
			}
			return f[PrimaryDone] >= 0 && f[SecondaryWanted] >= 0;
		}

		template <u32 Levels>
		bool ReadBlack(const Memory& m, Frame& f)
		{
			if (m.Read(GAME_POINTER) != GAME || m.Read(PLAY) != MISSION || m.Read(DISPLAY_POINTER) != DISPLAY ||
				m.Read(DISPLAY_MODE) != WHOLE_DISPLAY || m.Read(DISPLAY + 0x3c) != OPENING_WORDS || m.Read(OPENING_STEP) ||
				m.Read(PLAYER_POINTER) != PLAYER || m.Read(PERSON + 0x10) != PERSON_CLASS)
				return false;
			const u32 difficulty = m.Read(DIFFICULTY), level = m.Read<u8>(LEVEL);
			if (difficulty >= std::size(DIFFICULTIES) || level >= std::size(LEVEL_NAMES))
				return false;
			const float most = difficulty < 2 ? 1200 : 750, health = m.Read<float>(HEALTH);
			const s32 packs = m.Read<s8>(FIRST_AID), grenades = m.Read<u16>(ROUNDS + 2 * GRENADES);
			if (!(health > -1e6f && health <= most + 1) || packs < 0 || packs > BLACK_MOST_PACKS || grenades > 99)
				return false;
			f[Scene] = static_cast<s32>(level + 1); // each has models of the weapons in it
			f[Health] = static_cast<s32>(std::ceil(std::clamp(health, 0.0f, most)));
			f[Capacity] = static_cast<s32>(most);
			f[FirstAid] = packs;
			f[Grenades] = grenades;
			ReadWeapons(m, f);
			if (!f[Weapons] || !ReadObjectives(m, difficulty, Levels, f))
				return false;
			PutText(m, LEVEL_NAMES[level], Part(f, BLACK_LEVEL, BLACK_DIFFICULTY - BLACK_LEVEL));
			PutText(m, DIFFICULTIES[difficulty], Part(f, BLACK_DIFFICULTY, BLACK_COUNTS - BLACK_DIFFICULTY));
			return true;
		}

		/// The parts of the display draw into groups that lie in a table, each its own from a first one on. The game never
		/// hides a group of these, and clears the words of all when it makes the display for a mission.
		std::vector<Switch> BlackSwitches(const Memory& m)
		{
			constexpr u32 drawing = DISPLAY + 0x40, groups = 0x42ca70, hidden = 1;
			constexpr struct
			{
				u32 address, first;
				Item item;
			} parts[] = {
				{0x6ce900, 0, Item::Health}, // the plate
				{0x6ce9c0, 2, Item::Health}, // the bar
				{0x6cf580, 4, Item::Health}, // the first aid kits
				{0x6cf800, 6, Item::Ammunition}, // the plate
				{0x6cf830, 8, Item::Ammunition}, // the name of the rounds
				{0x6cf8e0, 11, Item::Ammunition}, // the rounds and the grenades
				{0x6cfb00, 14, Item::Other}, // the crosshair, which stays
			};
			if (m.Read(DISPLAY_POINTER) != DISPLAY || m.Read(drawing + 0x2c) != groups)
				return {};
			std::vector<Switch> switches;
			for (u32 i = 0; i < std::size(parts); i++)
			{
				if (m.Read<u16>(parts[i].address + 0x10) != parts[i].first)
					return {};
				for (u32 group = parts[i].first; i + 1 < std::size(parts) && group < parts[i + 1].first; group++)
				{
					const u32 address = groups + 16 * group;
					if (m.Read(address + 4) != drawing + 0x18)
						return {};
					switches.push_back({Bit(parts[i].item), address, ~0u, hidden, 0});
				}
			}
			return FixedSwitches(m, switches);
		}

		/// The models of the weapons that lie about or that others carry. Each mission has those that are in it, with their
		/// textures behind them, in one block that ends within this size.
		constexpr u32 MODELS_POINTER = 0x599044, MODELS_SIZE = 0x42000;

		/// What the copy begins with: the block's address in the game, and the name of each kind of weapon.
		constexpr u32 MODELS_HEAD = 8 + 8 * KINDS_OF_WEAPONS;

		bool GatherWeapons(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const u32 models = m.Object(MODELS_POINTER), kinds = m.Object(m.Object(WEAPONS_POINTER)), table = m.Object(kinds + 4);
			if (memory.size() < MEMORY_SIZE || !models || !table || m.Read<u8>(kinds + 1) != KINDS_OF_WEAPONS)
				return false;
			data.resize(MODELS_HEAD);
			std::memcpy(data.data(), &models, sizeof(models));
			for (u32 kind = 0; kind < KINDS_OF_WEAPONS; kind++)
				std::memcpy(&data[8 + 8 * kind], &memory[table + 0x20 * kind], 8);
			const auto from = memory.begin() + models;
			data.insert(data.end(), from, from + std::min(MODELS_SIZE, MEMORY_SIZE - models));
			return true;
		}

		/// The copied block, read by the addresses it had in the game. What lies outside is 0.
		struct Models
		{
			Memory block;
			u32 address;

			template <typename T = u32>
			T Read(u32 at) const
			{
				return block.Read<T>(at - address);
			}

			bool Has(u32 at, u32 size) const
			{
				return at - address <= block.bytes.size() && size <= block.bytes.size() - (at - address);
			}
		};

		using Corners = std::array<Vertex, 3>;

		/// Reads a part of a model, which is made of data for the PS2's vector unit: strips of up to 48 corners, each with its
		/// place, its place in the texture and the way it faces. The barrel points along z, and y is up.
		bool ReadPart(const Models& m, u32 at, std::vector<Corners>& triangles)
		{
			constexpr u32 last_transfer = 0x6000, most_triangles = 4000;
			enum : u32
			{
				NOP = 0x00,
				STCYCL = 0x01,
				ITOP = 0x04,
				STMOD = 0x05,
				MSCNT = 0x17,
				UNPACK_FACES = 0x6a,
				UNPACK_PLACES = 0x6c,
				UNPACK_TEXTURE = 0x6d,
			};
			if (m.Read(at) >> 16 != last_transfer)
				return false;
			u32 places = 0, faces = 0, texture = 0, count = 0;
			const auto finish = [&]() {
				if (count && (!places || !faces || !texture))
					return false;
				for (u32 i = 2; i < count; i++)
				{
					constexpr u32 no_triangle = 0x8000;
					if (m.Read(places + 16 * i + 12) & no_triangle)
						continue;
					Corners& t = triangles.emplace_back();
					for (u32 k = 0; k < 3; k++)
					{
						const u32 v = i - 2 + k;
						const auto [x, y, z] = m.Read<std::array<float, 3>>(places + 16 * v);
						constexpr u32 order[] = {0, 2, 1, 3}; // in which the places in the texture come for every four corners
						const auto [s, r] = m.Read<std::array<s16, 2>>(texture + 4 * (v / 4 * 4 + order[v % 4]));
						const auto [side, up, ahead] = m.Read<std::array<s8, 3>>(faces + 3 * v);
						if (!(std::abs(x) < 10 && std::abs(y) < 10 && std::abs(z) < 10))
							return false;
						// Seen from the side, with the light from above.
						t[k] = {z, y, x, s / 4096.0f, r / 4096.0f, (side * 0.5f + up * 0.8f) / 127};
					}
				}
				places = faces = texture = count = 0;
				return triangles.size() < most_triangles;
			};
			const u32 size = 16 + (m.Read(at) & 0xffff) * 16, end = at + size;
			if (!m.Has(at, size))
				return false;
			for (at += 8; at < end; at += 4)
			{
				const u32 code = m.Read(at), number = code >> 16 & 0xff;
				switch (code >> 24 & 0x7f)
				{
					case NOP:
					case STCYCL:
					case ITOP:
					case STMOD:
						break;
					case MSCNT:
						if (!finish())
							return false;
						break;
					case UNPACK_PLACES:
						places = at + 4;
						count = number;
						at += number * 16;
						break;
					case UNPACK_TEXTURE: // of two corners each
						texture = at + 4;
						at += number * 8;
						break;
					case UNPACK_FACES:
						faces = at + 4;
						at += (number * 3 + 3) & ~3;
						break;
					default:
						return false;
				}
			}
			return finish();
		}

		/// Reads the model with this name, and its texture. False when there is none, or when it does not hold together.
		bool ReadWeaponModel(const Models& m, u64 name, std::vector<Corners>& triangles, Colors& colors)
		{
			constexpr u64 model_kind = 0x95820ad4b8000000;
			const u32 count = std::min(m.Read(m.address + 8), 32u);
			u32 model = 0;
			for (u32 i = 0; i < count && !model; i++)
			{
				if (m.Read<u64>(m.address + 0x80 + 16 * i) == name)
					model = m.Read(m.address + 0x88 + 16 * i);
			}
			const u32 meshes = m.Read(model + 0x1c), mesh_count = m.Read(model + 0x24);
			if (!model || m.Read<u64>(model + 0x10) != model_kind || !mesh_count || mesh_count > 8)
				return false;
			for (u32 i = 0; i < mesh_count; i++)
			{
				const u32 mesh = m.Read(meshes + 0x30 * i);
				if (!ReadPart(m, m.Read(mesh + 0x20), triangles) || !ReadPart(m, m.Read(mesh + 0x24), triangles))
					return false;
			}

			const u32 look = m.Read(m.Read(model + 0x38) + 4);
			const auto [pixels, palette, width, height, depth] = m.Read<std::array<u32, 5>>(look + 4);
			if (width < 32 || width > 256 || !std::has_single_bit(width) || height < 32 || height > 256 || !std::has_single_bit(height) ||
				depth != 4 || !m.Has(pixels, width * height / 2) || !m.Has(palette, 64) || triangles.empty())
				return false;
			// It is sent as a picture of half the size. A page of the GS's memory is 64 pixels of that, so the rows of a narrower
			// one go into the left half of a page.
			const u32 row = width, page_row = std::max(row, 128u);
			Buffer sent(page_row * height / 2);
			for (u32 i = 0; i < row * height / 2; i++)
				sent[i / row * page_row + i % row] = m.Read<u8>(pixels + i);
			const Texture texture{"", static_cast<int>(page_row), static_cast<int>(height), 4, Layout::Upload, 0, 0};
			const auto table = m.Read<std::array<u8, 64>>(palette);
			return Decode(texture, sent, table,
				[&](const char*, int, int, int, const std::vector<u32>& image) {
					colors = {static_cast<int>(width), static_cast<int>(height), {}, std::vector<bool>(width * height, true)};
					for (u32 i = 0; i < width * height; i++)
					{
						const u32 c = image[i / width * page_row + i % width];
						colors.pixels.push_back({static_cast<float>(c >> 16 & 255), static_cast<float>(c >> 8 & 255), static_cast<float>(c & 255)});
					}
					return true;
				});
		}

		/// Publishes a side view of each kind of weapon in this mission, named by the kind's number and as large as fits. For the
		/// game's own models it looks at up to 17 million pixels altogether. With twice as many the rest is left out.
		bool DrawWeapons(Bytes data, const Publish& publish)
		{
			constexpr u64 model_name = 0x60b8b40; // a model has the weapon's name with "_LOD" after it, in the game's code for names
			constexpr float width = 640, height = 224, exposure = 1.6f;
			const Memory head{data.first(MODELS_HEAD)};
			const Models models{{data.subspan(MODELS_HEAD)}, head.Read(0)};
			bool any = false;
			int left = 34'000'000;
			for (u32 kind = 0; kind < KINDS_OF_WEAPONS; kind++)
			{
				std::vector<Corners> triangles;
				Colors colors;
				if (!ReadWeaponModel(models, head.Read<u64>(8 + 8 * kind) + model_name, triangles, colors))
					continue;
				float from[2] = {10, 10}, to[2] = {-10, -10};
				for (const Corners& t : triangles)
				{
					for (const Vertex& v : t)
					{
						from[0] = std::min(from[0], v.x), to[0] = std::max(to[0], v.x);
						from[1] = std::min(from[1], v.y), to[1] = std::max(to[1], v.y);
					}
				}
				const float scale = std::min(width / std::max(to[0] - from[0], 0.01f), height / std::max(to[1] - from[1], 0.01f));
				const int columns = static_cast<int>(std::ceil((to[0] - from[0]) * scale)), rows = static_cast<int>(std::ceil((to[1] - from[1]) * scale));
				if (columns < 1 || rows < 1)
					continue;
				ModelPicture picture(columns, rows, exposure);
				for (Corners& t : triangles)
				{
					if (left < 0)
						return any;
					for (Vertex& v : t)
					{
						v.x = (v.x - from[0]) * scale * ModelPicture::FINER;
						v.y = (to[1] - v.y) * scale * ModelPicture::FINER;
					}
					left -= picture.Draw({t[0], t[1], t[2]}, colors);
				}
				if (!publish(("weapon" + std::to_string(kind)).c_str(), columns, rows, -1, picture.Pixels()))
					return false;
				any = true;
			}
			return any;
		}

		constexpr Drawing WEAPONS = {GatherWeapons, DrawWeapons};

		constexpr Texture BLACK_TEXTURES[] = {
			{"weapons", 0, 0, 0, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &WEAPONS},
		};
	} // namespace

	constexpr Panel BlackPanel = {.read = ReadBlack<0x3f4220>, .memory = BLACK_TEXTURES, .switches = BlackSwitches};
	constexpr Panel BlackEuropePanel = {.read = ReadBlack<0x3f4230>, .memory = BLACK_TEXTURES, .switches = BlackSwitches};
} // namespace GamePanels

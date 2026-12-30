// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Dragon Quest VIII: Journey of the Cursed King, the US disc.
//
// The game has a map in memory only while the player looks at it, so the maps come from the disc, those of one place at
// a time. The frame's Scene says which. It is 0 where the game would show none, also when the party lacks the map.

#include "GamePanels/DragonQuest8Frame.h"
#include "panels/DragonQuest8/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <map>
#include <numbers>
#include <optional>
#include <string>
#include <utility>

namespace GamePanels
{
	namespace
	{
		constexpr u32 HERO = 0, JESSICA = 2, CHARACTERS = 4; // the other two are Yangus and Angelo

		/// What the game writes to a memory card. While the story has the player be someone else, that one has his own.
		u32 Saved(const Memory& m)
		{
			const u32 other = m.Object(0x3d2820);
			return m.Read<s8>(0x3d281c) == 1 && other ? other : 0x408e40;
		}

		u32 Party(const Memory& m) { return Saved(m) + 2544; }

		/// Everybody in a fight, on both sides.
		constexpr u32 FIGHTERS = 0x420690, FIGHTER_SIZE = 1424, FIGHTER_COUNT = 32;

		// ---- Texts ----

		/// A text of the game without its marks, or nothing when there is none at this address.
		std::string TextAt(const Memory& m, u32 address, size_t limit, std::string_view hero = {})
		{
			std::string raw;
			for (char c; raw.size() < 80 && (c = m.Read<char>(address + raw.size())) != 0; raw += c)
			{
				if (address < 0x100000 || c < ' ' || c > '~')
					return {};
			}
			std::string text;
			for (size_t i = 0; i < raw.size(); i++)
			{
				const size_t end = raw[i] != '<' ? std::string::npos : raw.find('>', raw.compare(i, 3, "<->") ? i : i + 2);
				if (end == std::string::npos)
				{
					text += raw[i];
					continue;
				}
				const std::string_view mark = std::string_view(raw).substr(i, end - i + 1);
				if (mark == "<->" || mark == "<endash>")
					text += '-';
				else if (mark == "<hero>")
					text += hero;
				i = end;
			}
			text.resize(std::min(text.size(), limit));
			return text;
		}

		std::string Capital(std::string text)
		{
			if (!text.empty() && text[0] >= 'a' && text[0] <= 'z')
				text[0] -= 'a' - 'A';
			return text;
		}

		/// Four characters to a value, the first lowest, and zeros after the last.
		void PutText(s32* to, const std::string& text) { std::memcpy(to, text.data(), text.size()); }

		/// One of the names of items, characters and monsters, for one of them or for several.
		std::string Name(const Memory& m, s32 index, bool several, size_t limit, std::string_view hero)
		{
			const u32 names = m.Object(0x3d383c);
			if (!names || index < 0 || index >= m.Read<u16>(0x3d3840))
				return {};
			return Capital(TextAt(m, m.Read(names + index * 20 + (several ? 4 : 0)), limit, hero));
		}

		/// The place of a monster in the table of names, where they are in three groups.
		s32 NameOfMonster(const Memory& m, s32 kind)
		{
			if (kind >= 100 && kind < 500)
				return m.Read<s16>(0x461152) + 1 + kind - 100;
			if (kind >= 500 && kind <= 600)
				return m.Read<s16>(0x461158) + kind - 500;
			if (kind > 800 && kind < 1000)
				return m.Read<s16>(0x46115a) + kind - 801;
			return -1;
		}

		// ---- The party ----

		constexpr s32 LAST_LEVEL = 99, MOST_POINTS = 999;

		struct Limits
		{
			s32 health, magic;
		};

		/// What a character wears adds to the most health and magic he can have, and so does what he has learned to do with
		/// the weapon in his hand.
		Limits WithEquipment(const Memory& m, u32 party, u32 who, Limits most)
		{
			constexpr u32 slots = 5, items = 12, half_the_magic = 249;
			constexpr u8 dagger_as_sword = 1, dagger = 11, raises_magic = 4;
			const u32 table = m.Read(0x3d2f54), head = m.Object(0x3d2f50);
			const u32 count = head ? std::min(m.Read(head), 1000u) : 0;
			u8 weapon = 4; // bare hands
			bool half = false;
			for (u32 slot = 0; slot < slots; slot++)
			{
				// Which of the things he carries it is.
				const s16 carried = m.Read<s16>(party + 2592 + who * 10 + slot * 2);
				if (carried < 0 || carried >= static_cast<s16>(items))
					continue;
				const s16 item = m.Read<s16>(party + 480 + who * 48 + carried * 4);
				for (u32 i = 0; i < count; i++)
				{
					const u32 entry = table + i * 48;
					if (m.Read<s16>(entry) != item)
						continue;
					most.health += m.Read<u8>(entry + 20);
					most.magic += m.Read<u8>(entry + 21);
					if (slot == 0)
						weapon = m.Read<u8>(entry + 14);
					break;
				}
				half |= slot == slots - 1 && item == half_the_magic;
			}
			if (who == JESSICA && weapon == dagger_as_sword)
				weapon = dagger;

			// He has put points into five skills. Each step of a skill needs some, and the best one reached counts.
			const u32 record = party + 64 + who * 104;
			s32 points = 0;
			for (u32 i = 0; i < 5; i++)
			{
				if (m.Read<u8>(0x39b0c0 + who * 5 + i) == weapon)
					points = m.Read<s16>(record + 58 + i * 2);
			}
			s32 best = 0;
			for (u32 i = 0, steps = std::min(m.Read(0x41e8b0), 256u); i < steps; i++)
			{
				const u32 step = 0x41e8c0 + i * 8;
				if (m.Read<u8>(step) == weapon && m.Read<u8>(step + 1) == who && m.Read<u8>(step + 6) == raises_magic &&
					m.Read<u8>(step + 3) <= points)
					best = std::max<s32>(best, m.Read<u8>(step + 7));
			}
			most.magic += best;
			if (half)
				most.magic /= 2;
			return {std::min(most.health, MOST_POINTS), std::min(most.magic, MOST_POINTS)};
		}

		/// The states the game has a word for, each with its bits, in the order in which it picks the one to show.
		constexpr struct
		{
			u32 bits;
			Ailment ailment;
		} AILMENTS[] = {
			{0x8, Ailment::Paralysed},
			{0x10, Ailment::Asleep},
			{0x40000, Ailment::Confused},
			{0x200000, Ailment::Envenomated},
			{0x400000, Ailment::Poisoned},
			{0x1c0, Ailment::Dazzled},
			{0x8000, Ailment::Fizzled},
			{0x2000000, Ailment::Cursed},
		};

		/// The steps of tension of someone who fights: 0 to 4.
		s32 TensionOf(const Memory& m, u32 who)
		{
			for (u32 i = 0; i < FIGHTER_COUNT; i++)
			{
				const u32 fighter = FIGHTERS + i * FIGHTER_SIZE;
				if (m.Read(fighter) == 1000 + who && m.Read<s16>(fighter + 12) == static_cast<s16>(who))
					return std::clamp<s32>(m.Read<s16>(fighter + 166), 0, 4);
			}
			return 0;
		}

		bool ReadParty(const Memory& m, bool fighting, const std::string& hero, Frame& f)
		{
			DragonQuest8Frame panel{f};
			const u32 party = Party(m), members = m.Read<u16>(party + 20);
			u32 seen = 0;
			for (u32 i = 0; i < CHARACTERS; i++)
			{
				const s16 number = m.Read<s16>(party + 24 + i * 2);
				if (number < 0 || number >= static_cast<s16>(CHARACTERS) || !((members & ~seen) >> number & 1))
					continue;
				const u32 who = number, record = party + 64 + who * 104;
				const s32 level = m.Read<s16>(record + 16) + 1, experience = m.Read<s32>(record + 24);
				const s32 health = m.Read<s32>(record + 4), magic = m.Read<s32>(record + 12);
				Limits most{m.Read<s32>(record), m.Read<s32>(record + 8)};
				const std::string name = who == HERO ? hero : Name(m, m.Read<s16>(0x461156) + who, false, MEMBER_NAME, hero);
				// The game's own limits.
				if (level < 1 || level > LAST_LEVEL || most.health < 1 || most.health > MOST_POINTS || most.magic < 0 ||
					most.magic > MOST_POINTS || health < 0 || health > MOST_POINTS || magic < 0 || magic > MOST_POINTS)
					return false;
				seen |= 1 << who;
				most = WithEquipment(m, party, who, most);

				const u32 states = m.Read(record + 32);
				u32 ailments = 0;
				for (const auto& [bits, ailment] : AILMENTS)
				{
					if ((states & bits) && (ailment != Ailment::Cursed || who == HERO))
						ailments |= 1u << static_cast<u32>(ailment);
				}
				// How much experience a level takes, counted from the start.
				const s32 next = m.Read<s32>(0x41d1a0 + who * 400 + (level - 1) * 4) - experience;

				const u32 index = panel.members()++;
				PutText(panel.name(index), name);
				panel.setHealth(index, std::min(health, most.health));
				panel.setMostHealth(index, most.health);
				panel.setMagic(index, std::min(magic, most.magic));
				panel.setMostMagic(index, most.magic);
				panel.toNext(index) = level < LAST_LEVEL && next > 0 ? next : 0;
				panel.setLevel(index, level);
				panel.setTension(index, fighting ? TensionOf(m, who) : 0);
				panel.setAilments(index, health > 0 ? ailments : 0);
			}
			return panel.members() > 0;
		}

		// ---- A fight ----

		/// The enemies who are still there, by name and number. The game lists them like that, and says nothing of their health.
		void ReadFoes(const Memory& m, std::string_view hero, Frame& f)
		{
			DragonQuest8Frame panel{f};
			struct Kind
			{
				s32 number, count;
			};
			std::map<s16, Kind> groups; // in the game's order
			for (u32 i = 0; i < FIGHTER_COUNT; i++)
			{
				const u32 fighter = FIGHTERS + i * FIGHTER_SIZE;
				const s16 group = m.Read<s16>(fighter + 16);
				const bool enemy = m.Read<s16>(fighter + 12) >= 128 && group >= 2;
				if (!enemy || NameOfMonster(m, m.Read<s32>(fighter)) < 0 || m.Read<s32>(fighter + 104) <= 0 || m.Read<u8>(fighter + 1377))
					continue;
				groups.try_emplace(group, Kind{m.Read<s32>(fighter), 0}).first->second.count++;
			}
			for (const auto& [group, kind] : groups)
			{
				const std::string name = Name(m, NameOfMonster(m, kind.number), kind.count > 1, FOE_NAME, hero);
				if (name.empty() || u32(panel.foes()) == MOST_FOES)
					continue;
				const u32 index = panel.foes()++;
				PutText(panel.foeName(index), name);
				panel.foeCount(index) = kind.count;
			}
		}

		// ---- Places and their maps ----

		constexpr u32 AREA_SIZE = 36;

		/// The entry of the area he is in, or 0.
		u32 AreaEntry(const Memory& m, s32 area)
		{
			const u32 areas = m.Object(0x3d2928);
			return areas && area >= 0 && area < m.Read<u16>(0x3d2924) ? areas + area * AREA_SIZE : 0;
		}

		/// The names of areas in the game's files are a letter and two digits, and some go on with an i or a _ and one or two
		/// digits more: m01, m01i02, x01_2. As a number, which is 0 for anything else.
		s32 Pack(std::string_view name)
		{
			const auto digit = [&](size_t i) { return i < name.size() && name[i] >= '0' && name[i] <= '9' ? name[i] - '0' : 15; };
			const s32 mark = name.size() == 3 ? 0 : name.size() > 4 && name[3] == 'i' ? 1 : name.size() > 4 && name[3] == '_' ? 2 : 3;
			if (name.size() < 3 || name.size() > 6 || name[0] < 'a' || name[0] > 'z' || digit(1) > 9 || digit(2) > 9 || mark == 3 ||
				(mark && digit(4) > 9) || (name.size() == 6 && digit(5) > 9))
				return 0;
			return (name[0] - 'a' + 1) << 18 | digit(1) << 14 | digit(2) << 10 | mark << 8 | digit(4) << 4 | digit(5);
		}

		std::string Unpack(s32 packed)
		{
			std::string name(1, static_cast<char>('a' - 1 + (packed >> 18 & 31)));
			for (const int shift : {14, 10})
				name += static_cast<char>('0' + (packed >> shift & 15));
			if (const s32 mark = packed >> 8 & 3)
				name += mark == 1 ? 'i' : '_';
			for (const int shift : {4, 0})
			{
				if ((packed >> shift & 15) < 10)
					name += static_cast<char>('0' + (packed >> shift & 15));
			}
			return name;
		}

		/// What Scene is, from bit 24 on. The lower bits have the packed name of the map's file, or for the world the corner
		/// of its squares that is nearest: the column in the lowest four, and then the row.
		enum class MapKind : s32
		{
			Town = 1,
			Dungeon,
			World,
		};

		constexpr s32 KIND_SHIFT = 24;

		// The map of the world is in squares of this many of the game's units, six rows of seven.
		constexpr float SQUARE = 16000, WEST = -58000, NORTH_EDGE = -42000;
		// This far past the middle between two corners the map changes to the next one, in squares.
		constexpr float MARGIN = 1.0f / 32;
		constexpr s32 COLUMNS = 7, ROWS = 6;

		bool Contains(const Memory& m, u32 list, s32 area)
		{
			// The number of areas and then their numbers, all of 16 bits.
			for (s32 i = 0, count = list ? std::min<s32>(m.Read<s16>(list), 1024) : 0; i < count; i++)
			{
				if (m.Read<s16>(list + 2 + i * 2) == area)
					return true;
			}
			return false;
		}

		/// Whether the party has the map of a dungeon. The game keeps a bit for each, and a table of whose bit is which.
		bool HasDungeonMap(const Memory& m, s32 area, std::string_view name)
		{
			const u32 table = m.Object(0x3d2d48);
			for (s32 i = 0, last = table ? std::min<s32>(m.Read<s16>(table), 1024) : -1; i <= last; i++)
			{
				if (m.Read<s16>(table + 4 + i * 4 + 2) != area)
					continue;
				const s16 bit = m.Read<s16>(table + 4 + i * 4);
				return bit < 0 || name.starts_with("c05") || (bit < 128 && (m.Read(Saved(m) + 704 + bit / 32 * 4) >> (bit % 32) & 1));
			}
			return false;
		}

		/// Whether somebody carries the item or it is in the bag.
		bool HasItem(const Memory& m, s16 item)
		{
			const u32 carried = Party(m) + 480, bag = carried + CHARACTERS * 48;
			constexpr u32 things = CHARACTERS * 12, kinds = 396;
			for (u32 i = 0; i < things; i++)
			{
				if (m.Read<s16>(carried + i * 4) == item)
					return true;
			}
			for (u32 i = 0; i < kinds; i++)
			{
				if (m.Read<s16>(bag + i * 4) == item)
					return m.Read<s16>(bag + i * 4 + 2) > 0;
			}
			return false;
		}

		/// The map that the game would show here, as Scene has it. `last` is the scene before this one.
		s32 MapOf(const Memory& m, s32 area, u32 entry, const std::string& name, float x, float z, s32 last)
		{
			// Here the game picks the picture by the kind of ground he stands on, or by an event, which the panel does not know.
			constexpr std::string_view undecided[] = {"d06", "t02i05", "t04i05", "x03i03", "x05", "x05i02"};
			const auto scene = [](MapKind kind, s32 what) { return what ? static_cast<s32>(kind) << KIND_SHIFT | what : 0; };

			if (Contains(m, m.Object(0x3d2d40), area))
			{
				if (name == "m09i01" || name == "m09i08")
					return scene(MapKind::Town, Pack(name));
				const std::string town = name.substr(0, 3);
				const auto story = [&](u32 part) { return m.Read<u16>(Saved(m) + 1152 + part * 2); };
				if (town == "m11")
					return 0; // two pictures, and the ground says which
				if (town == "c03" && story(16) < 8 && (story(11) >= 4 || story(10) >= 10))
					return scene(MapKind::Town, Pack(story(11) >= 4 ? "c03_3" : "c03_2"));
				return scene(MapKind::Town, Pack(town == "x01" && story(16) == 7 ? "x01_2" : town));
			}
			if (Contains(m, m.Object(0x3d2d44), area))
				return HasDungeonMap(m, area, name) && std::ranges::find(undecided, name) == std::end(undecided) ? scene(MapKind::Dungeon, Pack(name)) : 0;

			// The world, on foot. On the ship and in the air the game has other maps.
			constexpr u8 field = 7;
			constexpr s16 world_map = 343;
			if (m.Read<u8>(entry + 23) != field || m.Read<u8>(0x45c010) || m.Read<s16>(0x45c288) || !HasItem(m, world_map))
				return 0;
			const bool from_world = last >> KIND_SHIFT == static_cast<s32>(MapKind::World);
			const auto corner = [from_world](float at, s32 last_corner) {
				return from_world && std::abs(at - last_corner) < 0.5f + MARGIN ? last_corner : std::lround(at);
			};
			const long column = corner((x - WEST) / SQUARE, last & 15), row = corner((z - NORTH_EDGE) / SQUARE, last >> 4 & 15);
			if (column < 0 || column > COLUMNS || row < 0 || row > ROWS)
				return 0;
			return static_cast<s32>(MapKind::World) << KIND_SHIFT | static_cast<s32>(row << 4 | column);
		}

		/// The name of a place without the notes of the developers. These are in brackets, some are the whole name, and the game
		/// never shows them.
		std::string WithoutNotes(std::string name)
		{
			for (size_t start; (start = name.find('(')) != std::string::npos;)
			{
				const size_t end = name.find(')', start);
				name.erase(start, end == std::string::npos ? end : end + 1 - start);
				if (start > 0 && name[start - 1] == ' ')
					name.erase(start - 1, 1);
			}
			return name;
		}

		/// He is one of the characters of the scene.
		u32 PlayersCharacter(const Memory& m)
		{
			constexpr u32 scene = 0x3f1a70, characters = scene + 1364;
			const u32 count = m.Read(scene + 1360), index = m.Read(scene + 17584);
			return count <= 256 && index < count ? m.Object(characters + index * 64 + 56) : 0;
		}

		/// Where he is and when. What cannot be read of it is left out, and the party shows without.
		void ReadPlace(const Memory& m, bool fighting, Frame& f)
		{
			DragonQuest8Frame panel{f};
			const s32 last_scene = std::exchange(panel.scene(), 0);
			const float hour = m.Read<float>(0x3f8570);
			panel.night() = hour < 6 || hour >= 18;
			// Some areas are loaded within another one. So is the stage of a fight, which is none of the places of the maps.
			const s32 inner = fighting ? 0 : m.Read<s32>(0x3d2970);
			const s32 area = inner > 0 ? inner : m.Read<s32>(0x3d296c);
			const u32 entry = AreaEntry(m, area), character = PlayersCharacter(m);
			if (!entry)
				return;
			if (!fighting)
				PutText(panel.place(), WithoutNotes(TextAt(m, m.Read(entry + 4), PLACE_NAME)));
			if (!fighting && !character)
				return;
			// A fight has a stage of its own. The game keeps the place where it began.
			const u32 place = fighting ? 0x40eb10 : character + 384;
			const float x = m.Read<float>(place), height = m.Read<float>(place + 4), z = m.Read<float>(place + 8);
			const float turn = fighting ? 0 : m.Read<float>(character + 404);
			if (!(std::abs(x) < 1e6f && std::abs(height) < 1e6f && std::abs(z) < 1e6f && std::abs(turn) < 1e6f))
				return;

			const std::string name = TextAt(m, m.Read(entry), 8);
			panel.scene() = MapOf(m, area, entry, name, x, z, last_scene);
			if (fighting)
				return;
			panel.room() = Pack(name);
			panel.east() = std::lround(x * 10);
			panel.north() = std::lround(-z * 10);
			panel.height() = std::lround(height * 10);
			panel.facing() = std::lround(180 - turn * 180 / std::numbers::pi_v<float>);
		}

		bool ReadDragonQuest8(const Memory& m, Frame& f)
		{
			DragonQuest8Frame panel{f};
			// What the game does. The numbers between are its menus and its map, and 0 is the title.
			constexpr u32 walking = 1, fight = 5;
			const u32 doing = m.Read(0x3d2860);
			const bool fighting = doing == fight;
			// It clears this while it loads the next area, and nobody moves then.
			if (!m.Read<u8>(0x3d2888))
				return false;
			// In a fight it notes at the start of a turn whether the player's team of monsters fights instead of the party.
			if (doing != walking && !(fighting && !m.Read<u8>(0x461948)))
				return false;

			const u32 party = Party(m);
			std::string hero = Capital(TextAt(m, party, MEMBER_NAME));
			if (hero.empty() && m.Read<u8>(party))
				hero = "Hero"; // the player gave him a name with letters that a frame cannot hold
			const s32 gold = m.Read<s32>(party + 16), bank = m.Read<s32>(party + 2660);
			if (gold < 0 || gold > 99999999 || bank < 0 || bank > 99999999 || !ReadParty(m, fighting, hero, f))
				return false;
			ReadPlace(m, fighting, f);
			panel.money() = gold;
			panel.bank() = bank;
			panel.foes() = fighting ? 0 : -1;
			if (fighting)
				ReadFoes(m, hero, f);
			return true;
		}

		// ---- The game's own display ----

		/// In a fight the game has a window with the party in it. It is one of the parts of the display, each of which has a
		/// number, the number of the part it belongs to, and its place within that one. All of the window goes with its part, so
		/// it is moved below the picture. A part has a bit for being hidden too, but the game clears that at every turn, and
		/// draws fewer random numbers while a window is hidden.
		std::vector<Switch> DragonQuest8Switches(const Memory& m)
		{
			constexpr u32 window = 5001, frame = 5002, never = ~0u;
			const u32 part = m.Object(0x44ee04), next = part ? m.Object(part + 144) : 0;
			if (!next || m.Read(part) != window || m.Read(part + 4) != 0 || m.Read(next) != frame || m.Read(next + 4) != window)
				return {};
			// Elsewhere the panel shows nothing in place of it.
			const bool fighting = m.Read(0x3d2860) == 5;
			const Switch down = {
				.items = fighting ? Bit(Item::Party) : never,
				.address = part + 36,
				.bits = ~0u,
				.hidden = std::bit_cast<u32>(1000.0f),
				.shown = 0,
			};
			return FixedSwitches(m, {&down, 1});
		}

		// ---- The maps on the disc ----

		/// The list of the files in the game's archive, and the sector where the archive begins.
		constexpr Extent FILES = {2162, 188732, 0x3bf447d7};
		constexpr u32 ARCHIVE = 1135132;

		constexpr u32 LARGEST_FILE = 4 << 20;
		constexpr int WIDTH = 512, HEIGHT = 448; // of every map

		template <typename T>
		T At(Bytes bytes, size_t at)
		{
			T value{};
			if (at <= bytes.size() && bytes.size() - at >= sizeof(T))
				std::memcpy(&value, bytes.data() + at, sizeof(value));
			return value;
		}

		Bytes Part(Bytes bytes, size_t at, size_t size)
		{
			return at <= bytes.size() && size <= bytes.size() - at ? bytes.subspan(at, size) : Bytes();
		}

		/// The text up to a 0, or to the end of the room for it.
		std::string_view TextIn(Bytes bytes, size_t at, size_t room)
		{
			const Bytes all = Part(bytes, at, std::min(room, bytes.size() - std::min(at, bytes.size())));
			const std::string_view text(reinterpret_cast<const char*>(all.data()), all.size());
			return text.substr(0, text.find('\0'));
		}

		/// A file out of the archive, or nothing. The list has the names cut into pieces that many names share.
		Buffer ReadFile(const SectorReader& read, Bytes files, std::string_view wanted)
		{
			const u32 pieces = At<u32>(files, 4), names = At<u32>(files, 20), count = At<u32>(files, 36), entries = At<u32>(files, 40);
			std::vector<std::string_view> piece;
			for (size_t at = pieces; at < names && at < files.size(); at += piece.back().size() + 1)
				piece.push_back(TextIn(files, at, names - at));

			u32 before = 0, name_at = names;
			for (size_t i = 0; i < count && entries + (i + 1) * 8 <= files.size(); i++)
			{
				// The names are in order, and the list has only the lower half of where each begins.
				const u64 entry = At<u64>(files, entries + i * 8);
				const u32 low = entry & 0xffff;
				name_at += low - before + (low < before ? 0x10000 : 0);
				before = low;
				std::string_view rest = wanted;
				for (size_t at = name_at;;)
				{
					// One byte or two for each piece, and then a 0.
					u32 number = At<u8>(files, at++);
					if (number >= 0x80)
						number = (number & 0x7f) | At<u8>(files, at++) << 7;
					if (number == 0)
					{
						if (!rest.empty())
							break;
						const u32 sector = entry >> 18 & 0x3fffff, size = (entry >> 40) * 16;
						if (size > LARGEST_FILE)
							return {};
						Buffer file(size);
						return read(ARCHIVE + sector, file) ? file : Buffer();
					}
					if (number >= piece.size() || !rest.starts_with(piece[number]))
						break;
					rest.remove_prefix(piece[number].size());
				}
			}
			return {};
		}

		/// The files in a package, each after a header with its name.
		std::map<std::string, Bytes, std::less<>> Unpacked(Bytes package)
		{
			constexpr u32 header = 80;
			std::map<std::string, Bytes, std::less<>> files;
			for (size_t at = 0; at + header <= package.size();)
			{
				const std::string_view name = TextIn(package, at, 64);
				const u32 step = At<u32>(package, at + 72);
				if (name.empty() || At<u32>(package, at + 64) != header || step < header)
					break;
				files.emplace(name, Part(package, at + header, At<u32>(package, at + 68)));
				at += step;
			}
			return files;
		}

		struct Image
		{
			int width = 0, height = 0;
			std::vector<u32> pixels;
		};

		/// A picture out of a set of them, by its name, or the first one without. Empty when it is not there.
		Image Picture(Bytes set, std::string_view name = {})
		{
			Image image;
			for (u32 i = 0, count = std::min(At<u32>(set, 8), 32u); i < count; i++)
			{
				const size_t entry = 16 + i * 64;
				if (!name.empty() && TextIn(set, entry, 32) != name)
					continue;
				const size_t at = At<u32>(set, entry + 36);
				if (TextIn(set, at, 4) != "TIM2")
					return image;
				constexpr u8 colours_16 = 4, colours_256 = 5;
				const u32 palette_size = At<u32>(set, at + 20), size = At<u32>(set, at + 24);
				const size_t pixels = at + 16 + At<u16>(set, at + 28);
				const int width = At<u16>(set, at + 36), height = At<u16>(set, at + 38);
				const u8 kind = At<u8>(set, at + 35);
				if (kind != colours_16 && kind != colours_256)
					return image;
				// The game's own order of the pixels goes with the number of colours.
				const Texture texture{"", width, height, kind == colours_16 ? 4 : 8, kind == colours_16 ? Layout::Linear : Layout::Upload, 0, 0};
				Decode(texture, Part(set, pixels, size), Part(set, pixels + size, palette_size),
					[&](const char*, int, int, int, const std::vector<u32>& decoded) {
						image = {width, height, decoded};
						return true;
					});
				return image;
			}
			return image;
		}

		/// Lays a part of a picture over another one.
		void Lay(Image& over, int x, int y, const Image& from, int left, int top, int width, int height)
		{
			for (int row = 0; row < height; row++)
			{
				for (int column = 0; column < width; column++)
				{
					const int tx = x + column, ty = y + row, fx = left + column, fy = top + row;
					if (tx < 0 || tx >= over.width || ty < 0 || ty >= over.height || fx >= from.width || fy >= from.height)
						continue;
					u32& below = over.pixels[ty * over.width + tx];
					const u32 above = from.pixels[fy * from.width + fx], alpha = above >> 24;
					u32 mixed = std::max(alpha, below >> 24) << 24;
					for (const int shift : {0, 8, 16})
						mixed |= ((above >> shift & 255) * alpha + (below >> shift & 255) * (255 - alpha)) / 255 << shift;
					below = mixed;
				}
			}
		}

		struct Icon
		{
			std::string_view name;
			int left, top, width, height;
		};

		// The names that the maps' descriptions have for the icons, and where these are in the picture that comes along.
		constexpr Icon TOWN_ICONS[] = {
			{"inn", 0, 0, 41, 32}, {"charge", 0, 32, 32, 32}, {"guard", 32, 32, 32, 32}, {"weapon", 0, 64, 32, 32},
			{"bar", 32, 64, 32, 32}, {"item", 0, 96, 32, 32}, {"church", 32, 96, 32, 32}, {"ido", 64, 96, 32, 32},
		};
		constexpr Icon DUNGEON_ICONS[] = {
			{"up", 0, 0, 24, 24}, {"down", 24, 0, 24, 24}, {"right", 0, 24, 24, 24}, {"left", 24, 24, 24, 24},
			{"u_kai", 48, 0, 32, 32}, {"d_kai", 80, 0, 32, 32}, {"up_s", 112, 0, 16, 16}, {"down_s", 112, 16, 16, 16},
			{"right_s", 112, 48, 16, 16}, {"left_s", 112, 32, 16, 16}, {"u_kai_s", 48, 32, 24, 24}, {"d_kai_s", 72, 32, 24, 24},
			{"ue_l", 96, 32, 16, 16}, {"ue_r", 96, 48, 16, 16}, {"sita_l", 96, 64, 16, 16}, {"sita_r", 112, 64, 16, 16},
			{"ue_l_b", 0, 48, 24, 24}, {"ue_r_b", 24, 48, 24, 24}, {"sita_l_b", 48, 56, 24, 24}, {"sita_r_b", 72, 56, 24, 24},
		};

		void LayIcon(Image& map, const Image& icons, std::span<const Icon> known, std::string_view name, float x, float y)
		{
			const auto icon = std::ranges::find(known, name, &Icon::name);
			if (icon != known.end() && std::abs(x) < 1024 && std::abs(y) < 1024)
				Lay(map, static_cast<int>(x), static_cast<int>(y), icons, icon->left, icon->top, icon->width, icon->height);
		}

		/// One statement of a map's description: a word, and what follows it up to a semicolon, separated by commas. The game's
		/// longest description has 57 of them, and none has more than 7 values.
		struct Statement
		{
			std::string word;
			std::vector<std::string> values;

			std::string_view Text(size_t i) const { return i < values.size() ? std::string_view(values[i]) : std::string_view(); }
			float Number(size_t i) const { return i < values.size() ? std::strtof(values[i].c_str(), nullptr) : 0; }
		};

		/// Reads a description up to the first thing that is too long for one.
		std::vector<Statement> Statements(Bytes description)
		{
			constexpr size_t most_statements = 256, most_values = 16;
			std::vector<Statement> all;
			Statement current;
			const std::string_view text = TextIn(description, 0, description.size());
			for (size_t i = 0; i < text.size(); i++)
			{
				const char c = text[i];
				if (c == '/' && (text.substr(i, 2) == "//" || text.substr(i, 2) == "/*"))
				{
					i = text[i + 1] == '/' ? text.find('\n', i) : text.find("*/", i + 2);
					if (i == std::string_view::npos)
						break;
					i += text[i] == '*';
				}
				else if (c == ';')
				{
					all.push_back(std::move(current));
					current = {};
				}
				else if (c == ',')
					current.values.emplace_back();
				else if (c >= 'A' && c <= 'Z' && current.values.empty())
					current.word += c;
				else if (c > ' ' && c != '"')
				{
					if (current.values.empty())
						current.values.emplace_back();
					current.values.back() += c;
				}
				if (all.size() == most_statements || current.values.size() == most_values)
					break;
			}
			return all;
		}

		struct Vector
		{
			float x = 0, y = 0, z = 0;
		};

		Vector Numbers(const Statement& s, size_t i, float scale = 1) { return {s.Number(i) * scale, s.Number(i + 1) * scale, s.Number(i + 2) * scale}; }

		/// How a place p in the game's world is found on a map: d = p - from, there = ahead * d + away, x = centre_x + across * d /
		/// there, y = centre_y + down * d / there. It counts in the room with this number, or in any with 0, and inside the box.
		struct Floor
		{
			float room = 0;
			Vector from, across, down, ahead;
			float away = 1, centre_x = WIDTH / 2, centre_y = HEIGHT / 2;
			Vector low{-1e9f, -1e9f, -1e9f}, high{1e9f, 1e9f, 1e9f};
		};
		static_assert(sizeof(Floor) == MAP_FLOOR_SIZE * sizeof(float));

		/// Where a building is that has a map of its town: the player's place while he is in it.
		struct House
		{
			float room = 0;
			Vector place;
		};
		static_assert(sizeof(House) == MAP_HOUSE_SIZE * sizeof(float));

		/// A map as large as they all are. It comes with the number of its floor.
		bool PublishFloor(const Publish& publish, size_t number, const Image& image)
		{
			const std::string name = "floor" + std::to_string(number);
			return image.width == WIDTH && image.height == HEIGHT && publish(name.c_str(), WIDTH, HEIGHT, -1, image.pixels);
		}

		using Package = std::map<std::string, Bytes, std::less<>>;

		/// The maps are painted in one file of a package, and the icons to lay over them are in another.
		Bytes Paintings(const Package& files)
		{
			const auto found = std::ranges::find_if(files, [](const auto& f) { return f.first.ends_with(".img") && !f.first.starts_with("navisys"); });
			return found != files.end() ? found->second : Bytes();
		}

		Bytes FileIn(const Package& files, std::string_view name)
		{
			const auto found = files.find(name);
			return found != files.end() ? found->second : Bytes();
		}

		/// A town is painted as a camera sees it whose place the description has.
		bool PublishTown(const Package& files, std::string_view town, const Publish& publish)
		{
			Image map = Picture(Paintings(files));
			const Image icons = Picture(FileIn(files, "navisys.img"));
			float angle = 0;
			Vector ahead;
			Floor floor;
			floor.room = static_cast<float>(Pack(town.substr(0, town.find('_'))));
			floor.away = 0;
			std::vector<House> houses;
			for (const Statement& s : Statements(FileIn(files, "towninfo.cfg")))
			{
				constexpr float unit = 20; // the camera's
				if (s.word == "CAMPROJ")
					angle = s.Number(0) * std::numbers::pi_v<float> / 180;
				else if (s.word == "CAMPOS")
					floor.from = Numbers(s, 0, unit);
				else if (s.word == "CAMREF")
					ahead = Numbers(s, 0, unit);
				else if (s.word == "MAP")
					houses.push_back({static_cast<float>(Pack(s.Text(0))), Numbers(s, 1)});
				else if (s.word == "MARK")
					LayIcon(map, icons, TOWN_ICONS, s.Text(0), s.Number(1), s.Number(2));
			}
			ahead = {ahead.x - floor.from.x, ahead.y - floor.from.y, ahead.z - floor.from.z};
			const float length = std::hypot(ahead.x, ahead.y, ahead.z), level = std::hypot(ahead.x, ahead.z);
			if (!(angle > 0.01f && angle < 3 && level > 0.01f))
				return false;
			// The game widens the angle, and its picture is 512 pixels wide on a screen that it takes for 597.33.
			const float tall = HEIGHT / 2 / (1.0714285f * std::tan(angle / 2)), wide = tall * 512 / 597.33f;
			const float ax = ahead.x / length, ay = ahead.y / length, az = ahead.z / length, side = level / length;
			floor.ahead = {ax, ay, az};
			floor.across = {-az / side * wide, 0, ax / side * wide};
			floor.down = {ax * ay / side * tall, -side * tall, az * ay / side * tall};
			return PublishFloor(publish, 0, map) && PublishNumbers(publish, "houses", houses) &&
			       PublishNumbers(publish, "floors", std::vector{floor});
		}

		/// The drawing of a floor says how much darker it makes the paper below.
		Image OnPaper(const Image& drawing, const Image& paper)
		{
			if (drawing.width != WIDTH || drawing.height != HEIGHT || paper.width != WIDTH || paper.height < HEIGHT)
				return {};
			Image map = drawing;
			for (size_t i = 0; i < map.pixels.size(); i++)
			{
				const u32 taken = drawing.pixels[i], below = paper.pixels[i];
				u32 left = below & 0xff000000;
				for (const int shift : {0, 8, 16})
				{
					const u32 light = (below >> shift & 255), less = (taken >> shift & 255) * (taken >> 24) / 255;
					left |= (light > less ? light - less : 0) << shift;
				}
				map.pixels[i] = left;
			}
			return map;
		}

		/// The floors of a dungeon are drawn from above, each for the places inside a box.
		bool PublishDungeon(const Package& files, const Publish& publish)
		{
			struct Drawn
			{
				std::string_view name;
				Floor floor;
				float wide, deep;
				Image image;
			};
			constexpr size_t most = 16;
			const std::vector<Statement> statements = Statements(FileIn(files, "naviinfo.cfg"));
			const Bytes paintings = Paintings(files);
			const Bytes system = FileIn(files, "navisys_dng.img");
			const Image icons = Picture(system, "dng_sys"), paper = Picture(system, "nabibase");
			std::vector<Drawn> drawn;
			float turn = 0;
			for (const Statement& s : statements)
			{
				if (s.word == "DMAP" && drawn.size() < most)
				{
					drawn.push_back({s.Text(0), {}, s.Number(1), s.Number(2), OnPaper(Picture(paintings, s.Text(0)), paper)});
					drawn.back().floor.from = {s.Number(3), 0, s.Number(4)};
				}
				else if (s.word == "BORDER" && !drawn.empty())
				{
					drawn.back().floor.low = Numbers(s, 0);
					drawn.back().floor.high = Numbers(s, 3);
				}
				else if (s.word == "ROT")
					turn = s.Number(0) * std::numbers::pi_v<float> / 180;
			}
			for (const Statement& s : statements)
			{
				for (Drawn& d : drawn)
				{
					if (s.word == "MARK" && s.Text(0) == d.name)
						LayIcon(d.image, icons, DUNGEON_ICONS, s.Text(1), s.Number(2), s.Number(3));
				}
			}
			if (drawn.empty())
				return false;
			// A single floor counts everywhere.
			if (drawn.size() == 1)
				drawn[0].floor.low = Floor().low, drawn[0].floor.high = Floor().high;

			std::vector<Floor> floors;
			for (Drawn& d : drawn)
			{
				d.floor.across = {d.wide * std::cos(turn), 0, -d.deep * std::sin(turn)};
				d.floor.down = {d.wide * std::sin(turn), 0, d.deep * std::cos(turn)};
				if (!PublishFloor(publish, floors.size(), d.image))
					return false;
				floors.push_back(d.floor);
			}
			return PublishNumbers(publish, "floors", floors);
		}

		/// The four squares of the world around a corner. Those off its edge are all sea.
		bool PublishWorld(const SectorReader& read, Bytes files, s32 corner, const Publish& publish)
		{
			for (s32 i = 0; i < 4; i++)
			{
				const s32 column = (corner & 15) - 1 + i % 2, row = (corner >> 4) - 1 + i / 2;
				std::string name = "sea0";
				if (column >= 0 && column < COLUMNS && row >= 0 && row < ROWS)
					name = {static_cast<char>('a' + row), '0', static_cast<char>('0' + column)};
				const Image square = Picture(ReadFile(read, files, "menu\\wmap\\" + name + ".img"));
				if (square.width != WIDTH || square.height != HEIGHT || !publish("map", WIDTH, HEIGHT, i, square.pixels))
					return false;
			}
			return true;
		}

		bool PublishMap(const SectorReader& read, s32 scene, const Publish& publish)
		{
			if (scene == 0)
				return true;
			const Buffer files = Read(read, FILES); // nothing is found in it when it is not what it should be
			const s32 what = scene & ((1 << KIND_SHIFT) - 1);
			const std::string name = Unpack(what);
			switch (static_cast<MapKind>(scene >> KIND_SHIFT))
			{
				case MapKind::Town:
				{
					const Buffer town = ReadFile(read, files, "menu\\navi_frm\\" + name + "_navi.pak");
					return PublishTown(Unpacked(town), name, publish);
				}
				case MapKind::Dungeon:
				{
					const Buffer dungeon = ReadFile(read, files, "map\\" + name.substr(0, 3) + "\\" + name + ".nav");
					return PublishDungeon(Unpacked(dungeon), publish);
				}
				case MapKind::World:
					return PublishWorld(read, files, what, publish);
			}
			return false;
		}
	} // namespace

	constexpr Panel DragonQuest8Panel = {
		.read = ReadDragonQuest8,
		.memory = {},
		.disc = PublishMap,
		.switches = DragonQuest8Switches,
		.side_by_side = true,
	};
} // namespace GamePanels

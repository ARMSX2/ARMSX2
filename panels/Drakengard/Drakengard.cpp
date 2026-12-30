// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Drakengard, the US disc: the missions on foot. While he rides the dragon the game keeps its own display.

#include "panels/Drakengard/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace GamePanels
{
	namespace
	{
		// ---- The mission ----

		/// What is played now, why it stands still, and the parts of its display that the game itself leaves out at the moment.
		constexpr u32 PLAY = 0x3b0ba4, ON_FOOT = 3, HALT = 0x3b0c1c, LEFT_OUT = 0x3b0c28;
		/// The bits of HALT for the pause menu and the map, and for hints and films. The game takes all of its display away for the first.
		constexpr u32 IN_MENU = 0x804, IN_HINT = 0x42;

		constexpr u32 SECONDS = 0x3b6e6c, HAS_TIME = 0x3b6e70;
		constexpr u32 HERO_X = 0x3ac660, HERO_Z = 0x3ac668, HEALTH = 0x3ac860, MOST_HEALTH = 0x3ac864, MAGIC = 0x3acd10, MOST_MAGIC = 0x3acd14;

		// ---- What he has earned ----

		constexpr u32 KILLS = 0x3abb44, EXPERIENCE = 0x3abbe0, LEVEL = 0x3abbe4, LEVELS = 0x3aaf00, LEVEL_SIZE = 8, MOST_LEVEL = 99;

		/// A weapon has a number for each of its four levels, from 1 on. He carries eight, and one of these is in his hand.
		constexpr u32 CARRIED = 0x3ab7f8, IN_HAND = 0x3ab808, MOST_CARRIED = 8, WEAPONS = 0x110, WEAPON_LEVELS = 4;
		constexpr u32 WEAPON_KILLS = 0x3ab91c, WEAPON_NEEDS = 0x3aace0;
		/// The names are in the game's words, which are found by a pointer. Each starts with two bytes of its own and ends with a 1.
		constexpr u32 WORDS = 0x56c890, NAMES = 0xf4f4, LETTERS = 0xf4ae, BEFORE_NAME = 2, AFTER_NAME = 1;

		// ---- The game's own display ----

		constexpr u32 DISPLAY = 0x4f5430, MISSION_PICTURES = DISPLAY + 0x135c, DRAWS = DISPLAY + 0x1360, CHAIN_SHOWS = DISPLAY + 0x12ac,
					  CHAIN = DISPLAY + 0x12ae;

		/// The bits of LEFT_OUT for health, magic and chain, and for the kills. The game never looks at the bits so much further up,
		/// which tell what was left out here.
		constexpr u32 STATUS = 1, COUNTER = 2, OURS = 16;

		/// How strong the radar is drawn. The game adds 2 every time before it does so, up to 64, or takes 2 away while somebody talks.
		constexpr u32 RADAR = 0x4f6048, RADAR_BITS = 0xff0000, UNSEEN = 0xfe0000, SEEN = 0x400000, TALK = DISPLAY + 0x117c;

		std::vector<Switch> DrakengardSwitches(const Memory& m)
		{
			// In a flight as well, for one can begin while something is off.
			if (m.Read(HALT) & IN_HINT)
				return {};
			std::vector<Switch> switches = {
				{Bit(Item::Map), RADAR, RADAR_BITS, UNSEEN, m.Read(TALK) ? 0 : SEEN, (m.Read(RADAR) & RADAR_BITS) == UNSEEN}};
			for (const auto& [items, part] : {std::pair{Bit(Item::Health) | Bit(Item::Magic) | Bit(Item::Style), STATUS}, {Bit(Item::Score), COUNTER}})
			{
				const u32 both = part | part << OURS, now = m.Read(LEFT_OUT) & both;
				// The mission itself leaves it out, so it is not to come back when the page goes.
				if (now == part)
					continue;
				switches.push_back({items, LEFT_OUT, both, both, 0, (now & part << OURS) != 0});
			}
			return switches;
		}

		// ---- The map and the soldiers ----

		/// The painted map: its picture, and what it shows of the world.
		constexpr u32 FIELD = 0x343018, WEST = 0x34301c, SOUTH = 0x343020, EAST = 0x343024, NORTH = 0x343028;

		/// The soldiers stand in squads. Each has a place, and those with somebody at their side have more records.
		constexpr u32 SQUADS = 0x3435e0, SQUAD_SIZE = 0x2090, SQUAD_COUNT = 48, STANDS = 0x10, SOLDIERS = 0x14, MOST_SOLDIERS = 32;
		constexpr u32 SOLDIER_SIZE = 0x100, SOLDIER_X = 0x20, SOLDIER_Z = 0x28, WHO = 0x78, FELLOWS = 0x10c, FELLOW = 0x82, FELLOW_SIZE = 0x22,
					  MOST_FELLOWS = 4, TARGET = 1 << 5;
		/// In a record, after WHO: the most health, whether he runs about near the player, and the damage.
		constexpr u32 STRENGTH = 2, RUNS = 4, DAMAGE = 6, FELLOW_WHO = 0x18;

		/// Those who run about near the player, with their place and whether they are targets.
		constexpr u32 RUNNERS = 0x5743a0, RUNNER_SIZE = 16, RUNNER_COUNT = 0x56a1b4, MOST_RUNNERS = 64;

		struct Extent2
		{
			float west, south, east, north;

			/// A place on the map in 32767ths from its upper left corner, or -1 beside it.
			s32 Pack(float x, float z, bool target) const
			{
				const float right = (x - west) / (east - west), down = (north - z) / (north - south);
				if (!(right >= 0 && right <= 1 && down >= 0 && down <= 1))
					return -1;
				return std::lround(right * 32767) << 16 | std::lround(down * 32767) << 1 | s32(target);
			}
		};

		bool Alive(const Memory& m, u32 record)
		{
			return !m.Read<u16>(record + RUNS) && m.Read<u16>(record + DAMAGE) < m.Read<u16>(record + STRENGTH);
		}

		void ReadSoldiers(const Memory& m, const Extent2& map, Frame& f)
		{
			// The targets are first, so that others are left out when there is no room for all.
			u32 targets = 0;
			const auto add = [&](u32 at, bool target) {
				const s32 place = map.Pack(m.Read<float>(at), m.Read<float>(at + SOLDIER_Z - SOLDIER_X), target);
				if (place < 0)
					return;
				s32* to = target && targets < CROWD_COUNT ? &f[Crowd + targets++] : nullptr;
				if (f[Nearby] < s32(CROWD_COUNT))
				{
					s32& last = f[Crowd + f[Nearby]++];
					if (to)
						last = *to;
					else
						to = &last;
				}
				if (to)
					*to = place;
			};
			for (u32 i = 0, count = std::min(m.Read(RUNNER_COUNT), MOST_RUNNERS); i < count; i++)
				add(RUNNERS + i * RUNNER_SIZE, m.Read(RUNNERS + i * RUNNER_SIZE + 12) != 0);
			for (u32 squad = SQUADS; squad < SQUADS + SQUAD_COUNT * SQUAD_SIZE; squad += SQUAD_SIZE)
			{
				if (!(m.Read(squad + STANDS) & 1))
					continue;
				for (u32 i = 0, count = std::min(m.Read(squad + SOLDIERS), MOST_SOLDIERS); i < count; i++)
				{
					const u32 soldier = squad + i * SOLDIER_SIZE;
					if (!Alive(m, soldier + WHO))
						continue;
					bool target = m.Read<u8>(soldier + WHO) & TARGET;
					for (u32 j = 0, fellows = std::min<u32>(m.Read<u16>(soldier + FELLOWS), MOST_FELLOWS); j < fellows; j++)
					{
						const u32 fellow = soldier + FELLOW + j * FELLOW_SIZE + FELLOW_WHO;
						target |= Alive(m, fellow) && m.Read<u8>(fellow) & TARGET;
					}
					add(soldier + SOLDIER_X, target);
				}
			}
		}

		// ---- The pictures ----

		/// A picture of the game has its commands first, then the pixels, and after more commands at the next multiple of 64 the colours.
		constexpr u32 PICTURE_MARK = 0x4d495a77, PICTURE_SIZE = 0x2c, PIXELS = 0x160, COLOURS = 0xa0;

		/// The entry of a set of pictures for this one, and where the set is.
		bool FindPicture(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			const u32 set = texture.pixels.pointer ? m.Object(texture.pixels.pointer) : 0;
			const u32 picture = m.Object((texture.pixels.pointer ? set : 0) + texture.pixels.address);
			if (!picture || (texture.pixels.pointer && !set) || m.Read(picture) != PICTURE_MARK ||
				m.Read(picture + PICTURE_SIZE) != (u32(texture.height) << 16 | u32(texture.width)))
				return false;
			texture.pixels = picture + PIXELS;
			texture.palette = picture + ((PIXELS + texture.width * texture.height / 2 + 63) & ~63) + COLOURS;
			return true;
		}

		std::optional<Texture> FindField(const Memory& m)
		{
			Texture field = {"field", 512, 512, 4, Layout::Linear, FIELD, 0};
			if (!FindPicture(m.bytes, field) || field.palette.address + 64 > m.bytes.size())
				return {};
			return field;
		}

		/// Tells the maps of the missions apart by their colours and some of their pixels, for they can be in the same place.
		s32 Stamp(const Memory& m, const Texture& field)
		{
			u32 stamp = Checksum(m.bytes.subspan(field.palette.address, 64));
			for (u32 row = 8; row < 512; row += 16)
				stamp = Checksum(m.bytes.subspan(field.pixels.address + row * 256, 256), stamp);
			return s32(stamp | 1);
		}

		constexpr u32 COMMON_PICTURES = DISPLAY + 0x1368;
		constexpr Texture DRAKENGARD_TEXTURES[] = {
			{"field", 512, 512, 4, Layout::Linear, FIELD, 0, 0, 0, 0, FindPicture},
			{"digits", 160, 24, 4, Layout::Linear, {COMMON_PICTURES, 0x90}, 0, 0x38d2823c, 0xb46d5b44, 0, FindPicture},
			{"chain", 56, 14, 4, Layout::Linear, {COMMON_PICTURES, 0x80}, 0, 0xae47d7c5, 0x671ad1fa, 0, FindPicture},
			{"owl", 64, 52, 4, Layout::Linear, {COMMON_PICTURES, 0x1a0}, 0, 0x2263fe98, 0x761feeb0, 0, FindPicture},
			{"soldier", 16, 16, 4, Layout::Linear, {COMMON_PICTURES, 0x1d0}, 0, 0x45e787f9, 0x36b41178, 0, FindPicture},
			{"target", 32, 32, 4, Layout::Linear, {COMMON_PICTURES, 0x1f0}, 0, 0xf9ed8f39, 0x5206ae8f, 0, FindPicture},
			{"hero", 24, 40, 4, Layout::Linear, {COMMON_PICTURES, 0x200}, 0, 0x884aea7f, 0xd172085d, 0, FindPicture},
			{"paper", 528, 240, 4, Layout::Linear, {COMMON_PICTURES, 0x470}, 0, 0x2b8bd791, 0xc6e53950, 0, FindPicture},
			{"dragon", 80, 64, 4, Layout::Linear, {MISSION_PICTURES, 0x80}, 0, 0xc6655743, 0xae3c05ff, 0, FindPicture},
			{"emblem", 128, 104, 4, Layout::Linear, {MISSION_PICTURES, 0xc0}, 0, 0xa1290100, 0xf1ebe10e, 0, FindPicture},
		};

		// ---- One reading ----

		void ReadWeapon(const Memory& m, s32* out)
		{
			const u32 hand = m.Read<u16>(IN_HAND), weapon = hand < MOST_CARRIED ? m.Read<u16>(CARRIED + hand * 2) : 0;
			if (!weapon || weapon > WEAPONS)
				return;
			out[DRAKENGARD_WEAPON_LEVEL] = (weapon - 1) % WEAPON_LEVELS + 1;
			out[DRAKENGARD_WEAPON_KILLS] = m.Read<u16>(WEAPON_KILLS + weapon * 2);
			out[DRAKENGARD_WEAPON_NEEDS] = m.Read<u16>(WEAPON_NEEDS + (weapon - 1) * 2);
			const u32 words = m.Object(WORDS);
			const u32 name = words + LETTERS + m.Read(words + NAMES + (weapon - 1) * 4) + BEFORE_NAME;
			char* letters = reinterpret_cast<char*>(&out[DRAKENGARD_WEAPON_NAME]);
			for (u32 i = 0; words && i < DRAKENGARD_NAME_SIZE * 4 - 1; i++)
			{
				const u8 letter = m.Read<u8>(name + i);
				if (letter == AFTER_NAME)
					return;
				if (letter < ' ' || letter > '~')
					break;
				letters[i] = char(letter);
			}
			std::fill_n(&out[DRAKENGARD_WEAPON_NAME], DRAKENGARD_NAME_SIZE, 0);
		}

		Extent2 MapOf(const Memory& m) { return {m.Read<float>(WEST), m.Read<float>(SOUTH), m.Read<float>(EAST), m.Read<float>(NORTH)}; }

		/// Whether there is a mission on foot with all that its frame has.
		bool OnFoot(const Memory& m)
		{
			const Extent2 map = MapOf(m);
			const u32 most_health = m.Read(MOST_HEALTH), most_magic = m.Read(MOST_MAGIC), level = m.Read(LEVEL);
			return m.Read(PLAY) == ON_FOOT && !(m.Read(HALT) & (IN_MENU | IN_HINT)) && m.Read(DRAWS) == 1 && m.Object(MISSION_PICTURES) &&
				   map.east - map.west > 1 && map.north - map.south > 1 && most_health && most_health <= 9999 && most_magic && most_magic <= 9999 &&
				   level && level <= MOST_LEVEL && FindField(m);
		}

		bool ReadDrakengard(const Memory& m, Frame& f)
		{
			if (!OnFoot(m))
				return false;
			const Extent2 map = MapOf(m);
			const u32 most_health = m.Read(MOST_HEALTH), most_magic = m.Read(MOST_MAGIC), level = m.Read(LEVEL);
			f[Scene] = Stamp(m, *FindField(m));
			s32* out = &f[Points];
			out[DRAKENGARD_HERO] = map.Pack(m.Read<float>(HERO_X), m.Read<float>(HERO_Z), false);
			const float seconds = m.Read<float>(SECONDS);
			out[DRAKENGARD_SECONDS] = m.Read(HAS_TIME) && seconds >= 0 && seconds < 6000 ? s32(seconds) : -1;
			out[DRAKENGARD_HEALTH] = std::clamp<s32>(m.Read<s32>(HEALTH), 0, most_health);
			out[DRAKENGARD_MOST_HEALTH] = most_health;
			out[DRAKENGARD_MAGIC] = std::clamp<s32>(m.Read<s32>(MAGIC), 0, most_magic);
			out[DRAKENGARD_MOST_MAGIC] = most_magic;
			out[DRAKENGARD_CHAIN] = m.Read<u8>(CHAIN_SHOWS) ? m.Read<u16>(CHAIN) : 0;
			out[DRAKENGARD_KILLS] = std::min(m.Read(KILLS), 99999u);
			out[DRAKENGARD_LEVEL] = level;
			const u32 from = m.Read(LEVELS + (level - 1) * LEVEL_SIZE), to = level < MOST_LEVEL ? m.Read(LEVELS + level * LEVEL_SIZE) : 0;
			const u32 has = std::clamp(m.Read(EXPERIENCE), from, std::max(from, to));
			out[DRAKENGARD_EXPERIENCE] = to > from ? s32(u64(has - from) * 1000 / (to - from)) : 1000;
			ReadWeapon(m, out);
			ReadSoldiers(m, map, f);
			return true;
		}
	} // namespace

	constexpr Panel DrakengardPanel = {
		.read = ReadDrakengard,
		.memory = DRAKENGARD_TEXTURES,
		.switches = DrakengardSwitches,
		.readable = OnFoot,
	};
} // namespace GamePanels

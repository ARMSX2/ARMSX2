// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Marvel: Ultimate Alliance, the US disc. One program runs all levels. What it keeps for good is at fixed addresses, and the heroes,
// the map and the pictures are found from there.

#include "GamePanels/UltimateAllianceFrame.h"
#include "panels/UltimateAlliance/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

namespace GamePanels
{
	namespace
	{
		// ---- How the game keeps things ----

		constexpr u32 WORLD = 0x9a25f0; // everything that is in the level now
		constexpr u32 MOST_ENTITIES = 256;

		/// The object with a number, or 0 when it is gone. The lower bits are its place, and the rest counts who has had it.
		u32 Entity(const Memory& m, u32 number)
		{
			const u32 place = number & m.Read(WORLD + 0xc34);
			if (!number || place >= MOST_ENTITIES || m.Read(WORLD + 0x834 + place * 4) != number ||
				!(m.Read(WORLD + 0x810 + place / 32 * 4) >> place % 32 & 1))
				return 0;
			return m.Object(WORLD + 4 + place * 4);
		}

		/// A text up to its 0, cut off after this many characters. Empty when it is not in memory.
		std::string_view TextAt(const Memory& m, u32 address, u32 most)
		{
			if (address < 0x100000 || address >= MEMORY_SIZE - most)
				return {};
			const char* const text = reinterpret_cast<const char*>(&m.bytes[address]);
			return {text, strnlen(text, most)};
		}

		constexpr u32 NONE = 0xffffffff;

		/// Finds something in one of the game's sorted trees. A tree starts with the number of its root. From 12 on it has the branches,
		/// all of one size: the number of the parent, of the first one before it, of the first one after it, and then the key.
		/// order says for the address of a key whether the one looked for comes before it (less than 0) or after it.
		template <typename Order>
		u32 FindInTree(const Memory& m, u32 tree, u32 size, u32 most, const Order& order)
		{
			u32 at = m.Read(tree); // a number beyond the last one means that there is none
			for (u32 depth = 0; depth < 32 && at < most; depth++)
			{
				const u32 branch = tree + 12 + at * size;
				const int way = order(branch + 12);
				if (way == 0)
					return at;
				at = m.Read(branch + (way < 0 ? 4 : 8));
			}
			return NONE;
		}

		int Compare(u32 wanted, u32 key)
		{
			return wanted < key ? -1 : wanted > key;
		}

		/// One attribute of an element of the game's own data files, which stay in memory as they were read.
		std::string_view Attribute(const Memory& m, u32 element, std::string_view name, u32 most)
		{
			const u32 count = std::min<u32>(m.Read<u16>(element + 12), 24);
			for (u32 i = 0; i < count; i++)
			{
				const u32 pair = element + 16 + i * 8;
				if (m.Text(m.Read(pair), name))
					return TextAt(m, m.Read(pair + 4), most);
			}
			return {};
		}

		// ---- The team ----

		constexpr u32 TEAM = 0x989700; // the numbers of the active heroes, in the order of AllianceHero's places
		constexpr u32 LEADERS = 0x9dbda0; // for each player the number of the one that is led
		constexpr u32 PLAYERS = 4;
		constexpr u32 COINS = 0x1257f70;

		// The game's own display. Its word has bit 7 while the game shows it: not in films, talks and menus of the level.
		constexpr u32 DISPLAY = 0x9bfc60, DISPLAY_STATE = DISPLAY + 0x4a7c, IS_SHOWN = 0x80;

		constexpr u32 ACTOR = 0x9559b0; // the functions of all who can fight
		constexpr u32 HEALTH_NOW = 0x25c, HEALTH_MOST = 0x264, ENERGY_NOW = 0x268, ENERGY_MOST = 0x280;
		constexpr u32 HERO = 0x348, STYLES = 0x34c, MOMENTUM = 0x404;

		// What the game saves of a hero.
		constexpr u32 HERO_POINTS = 0, HERO_LEVEL = 0x10, HERO_TALENTS = 0x30, TALENT_ROW = 16, HERO_TALENT_COUNT = 0x230, MOST_TALENTS = 32;
		constexpr u32 HERO_NUMBERS = 0x250, HERO_BUTTONS = 0x254, BUTTON_SIZE = 22, HERO_NAME = 0x30d, HERO_OTHER_NAME = 0x32e, HERO_CODE = 0x43e;
		constexpr u32 NUMBERS_EXPERIENCE = 0x3c, NUMBERS_OWN = 0x48, NUMBERS_COLOUR = 0x10;
		constexpr float OWN_FULL = 253;

		constexpr u32 LEVELS = 0x9c9500; // the experience that each level needs, by its number
		constexpr s32 MOST_LEVEL = 99;

		struct Member
		{
			u32 actor, hero;
		};

		/// One of the team, or two zeros when it does not hold together.
		Member MemberOf(const Memory& m, u32 place)
		{
			const u32 actor = Entity(m, m.Read(TEAM + place * 4));
			const u32 hero = actor && m.Read(actor + 0x6c) == ACTOR ? m.Object(actor + HERO) : 0;
			return hero ? Member{actor, hero} : Member{};
		}

		/// Two numbers of 16 bits in one, rounded up as the game shows them, or -1 when they cannot be what is left and the most.
		s32 Gauge(float now, float most)
		{
			if (!(most >= 1 && most < 30000 && now >= 0 && now <= most + 1))
				return -1;
			return static_cast<s32>(std::ceil(std::min(now, most))) << 16 | static_cast<s32>(std::lround(most));
		}

		s32 Percent(float part)
		{
			return part >= 0.005f ? std::max(static_cast<s32>(std::min(part, 1.0f) * 100), 1) : 0;
		}

		bool ReadHero(const Memory& m, u32 place, UltimateAllianceFrame panel)
		{
			const auto [actor, hero] = MemberOf(m, place);
			const u32 numbers = hero ? m.Object(hero + HERO_NUMBERS) : 0;
			if (!numbers)
				return false;
			const s32 level = m.Read<u8>(hero + HERO_LEVEL), health = Gauge(std::max(m.Read<float>(actor + HEALTH_NOW), 0.0f), m.Read<float>(actor + HEALTH_MOST));
			const s32 energy = Gauge(m.Read<float>(actor + ENERGY_NOW), m.Read<float>(actor + ENERGY_MOST));
			if (level < 1 || level > MOST_LEVEL || health < 0 || energy < 0)
				return false;
			panel.setLevel(place, level);
			panel.setPointsToSpend(place, std::min<u32>(m.Read(hero + HERO_POINTS), MOST_LEVEL));
			panel.health(place) = health;
			panel.energy(place) = energy;
			const s32 experience = m.Read<s32>(numbers + NUMBERS_EXPERIENCE);
			const s32 from = m.Read<s32>(LEVELS + level * 4), to = m.Read<s32>(LEVELS + (level + 1) * 4);
			if (level < MOST_LEVEL && experience >= 0 && to > from && from >= 0)
			{
				panel.toNext(place) = std::max(to - experience, 0);
				panel.progress(place) = static_cast<s32>(std::clamp<s64>(experience - from, 0, to - from) * 1000 / (to - from));
			}
			u32 colour = 0;
			for (u32 i = 0; i < 3; i++)
			{
				const float light = m.Read<float>(numbers + NUMBERS_COLOUR + i * 4);
				colour = colour << 8 | (light > 0 ? static_cast<u32>(std::min(light, 1.0f) * 255) : 0);
			}
			panel.colour(place) = colour;
			panel.setDown(place, (health >> 16) == 0);
			u32 leaders = 0;
			for (u32 i = 0; i < PLAYERS; i++)
				leaders |= m.Read(LEADERS + i * 4) == m.Read(TEAM + place * 4) ? 1u << i : 0;
			panel.setLeaders(place, leaders);
			panel.setMomentum(place, Percent(m.Read<float>(actor + MOMENTUM)));
			panel.setPersonal(place, Percent(m.Read<u8>(numbers + NUMBERS_OWN) / OWN_FULL));
			return true;
		}

		// ---- The powers ----

		constexpr u32 TALENTS = 0x10ab440; // all that the loaded heroes can learn
		constexpr u32 TALENT_ELEMENT = 8, TALENT_POWER = 12, POWER_NAME = 16;
		constexpr std::string_view XTREME = "team_xtreme";

		/// The game's record of a talent, by the number that a hero has it under.
		u32 Talent(const Memory& m, u32 number)
		{
			constexpr u32 tree = TALENTS + 0x4560, most = 187;
			const u32 at = FindInTree(m, tree, 16, most, [&](u32 key) { return Compare(number, m.Read(key)); });
			const u32 name = at == NONE ? 0 : m.Read(tree + 0xbe8 + at * 4), place = name & m.Read(TALENTS + 0x4558);
			if (!name || place >= 0xa0 || m.Read(TALENTS + 0x4300 + place * 4) != name)
				return 0;
			return TALENTS + 0x2460 + place * 0x30;
		}

		/// The talents on the four buttons of a hero, or 0 for a button that has none yet. A button has the name of a power, and
		/// the hero has learned the talent with that power.
		std::array<u32, ALLIANCE_POWER_COUNT> TalentsOnButtons(const Memory& m, u32 hero)
		{
			std::array<std::string_view, ALLIANCE_POWER_COUNT> wanted;
			for (u32 i = 0; i < wanted.size(); i++)
				wanted[i] = TextAt(m, hero + HERO_BUTTONS + i * BUTTON_SIZE, BUTTON_SIZE);
			std::array<u32, ALLIANCE_POWER_COUNT> found{};
			const u32 count = std::min(m.Read(hero + HERO_TALENT_COUNT), MOST_TALENTS);
			for (u32 i = 0; i < count; i++)
			{
				const u32 row = hero + HERO_TALENTS + i * TALENT_ROW;
				const u32 talent = m.Read<s16>(row + 2) > 0 ? Talent(m, m.Read<u16>(row)) : 0;
				const std::string_view power = talent ? TextAt(m, talent + TALENT_POWER, POWER_NAME) : std::string_view();
				for (u32 k = 0; !power.empty() && k < found.size(); k++)
				{
					if (wanted[k] == power)
						found[k] = talent;
				}
			}
			return found;
		}

		/// The energy that a power takes, or 0 when the game has no such value for the hero.
		float Cost(const Memory& m, u32 hero, u32 talent)
		{
			constexpr u32 values = 0xb3f1a0;
			constexpr u32 names = values + 4, name_size = 0x24, numbers = values + 0x4b8c;
			// Each talent's values have its name and an ending.
			std::string name(Attribute(m, m.Object(talent + TALENT_ELEMENT), "name", 24));
			name += "_pwr";
			const u32 at = FindInTree(m, names, name_size, 300, [&](u32 key) { return name.compare(TextAt(m, key, 20)); });
			if (at == NONE)
				return 0;
			// The key has the value in the upper half, and in the lower one the hero and which of two numbers it is.
			const u32 wanted = m.Read<u16>(names + 0x2f24 + at * 2) << 16 | m.Read<u16>(hero + HERO_CODE) << 3;
			const u32 number = FindInTree(m, numbers, 16, 400, [&](u32 key) { return Compare(wanted, m.Read(key)); });
			const float cost = number == NONE ? 0 : m.Read<float>(numbers + 0x1f90 + number * 4);
			return cost >= 0 && cost < 10000 ? cost : 0;
		}

		/// The number that the game's menu has for a power's energy: the nearest one, and of two the even one.
		s32 WholeEnergy(float energy)
		{
			const s32 whole = static_cast<s32>(energy);
			const float rest = energy - whole;
			return whole + (rest > 0.5f || (rest == 0.5f && whole % 2) ? 1 : 0);
		}

		void ReadPowers(const Memory& m, const Member& member, UltimateAllianceFrame panel)
		{
			const auto talents = TalentsOnButtons(m, member.hero);
			for (u32 i = 0; i < talents.size(); i++)
			{
				if (!talents[i])
					continue;
				const bool xtreme = m.Text(talents[i] + TALENT_POWER, XTREME);
				const float cost = xtreme ? 0 : Cost(m, member.hero, talents[i]);
				const bool ready = xtreme ? m.Read<float>(member.actor + MOMENTUM) >= 1 : m.Read<float>(member.actor + ENERGY_NOW) >= cost;
				panel.setAvailable(i, true);
				panel.setReady(i, ready);
				panel.setCost(i, WholeEnergy(cost));
			}
		}

		// ---- The goals ----

		constexpr u32 GOALS = 0x1263b40, GOAL_COUNT = GOALS + 0x8810, GOAL_ROW = 0x1d0, MOST_GOALS = 75;
		constexpr u32 GOAL_TITLE = 0x62, GOAL_TEXT = 0x103, GOAL_MOST = 0x1d4, GOAL_NUMBER = 0x1d5, GOAL_KIND = 0x1d6, GOAL_PART = 0x1d8;
		constexpr u32 IS_MISSION = 0x40, IS_EXTRA = 0x80; // bits of the kind
		constexpr u32 GOAL_STATES = 0xaa7f90, IS_HIDDEN = 0x80, IS_DONE = 0x40, HOW_MANY = 0x3f;
		constexpr u32 PARTS = 0x989714, PART_COUNT = PARTS + 0x10, MOST_PARTS = 4; // the parts of the act that the player is in

		struct Goal
		{
			u32 row;
			u32 state, kind;
		};

		/// The goals that the game lists in its pause menu: those of this part of the act that are known and not reached yet, the ones
		/// that must be met first. Returns how many there are.
		u32 OpenGoals(const Memory& m, std::array<Goal, ALLIANCE_GOAL_COUNT>& goals)
		{
			const u32 all = std::min(m.Read(GOAL_COUNT), MOST_GOALS), parts = std::min(m.Read(PART_COUNT), MOST_PARTS);
			const auto is_here = [&](u32 row) {
				for (u32 i = 0; i < parts; i++)
				{
					if (m.Read(PARTS + i * 4) == m.Read(row + GOAL_PART))
						return true;
				}
				return false;
			};
			u32 count = 0;
			for (const u32 extra : {0u, IS_EXTRA})
			{
				for (u32 i = 0; i < all && count < goals.size(); i++)
				{
					const u32 row = GOALS + i * GOAL_ROW, kind = m.Read<u8>(row + GOAL_KIND);
					const u32 state = m.Read<u8>(GOAL_STATES + m.Read<u8>(row + GOAL_NUMBER));
					if ((kind & (IS_EXTRA | IS_MISSION)) == extra && !(state & (IS_HIDDEN | IS_DONE)) && is_here(row))
						goals[count++] = {row, state, kind};
				}
			}
			return count;
		}

		// ---- The map ----

		constexpr u32 PLAYER_PLACE = 0xafa308; // of the first player, for the game's small map
		constexpr u32 MAP_ANGLE = 0xafa318; // how far that map is turned clockwise
		constexpr u32 MAP_MARKS = 0xafa370, MAP_MARK_COUNT = 0xafa3f0, MOST_MARKS = 32;
		constexpr u32 LEVEL_PATH = 0xa3fa34, LEVEL_PATH_SIZE = 64, LEVEL_NAME = 0xa3fbba;

		// The explored part is a grid of squares with a bit for each that is not explored yet.
		constexpr u32 FOG = 0xaa10c0, FOG_BITS = FOG + 4, FOG_WEST = FOG + 0x350, FOG_SOUTH = FOG + 0x352;
		constexpr u32 FOG_SIDE = 82;
		constexpr s32 FOG_SQUARE = 120;
		constexpr u32 FOG_WORDS = (FOG_SIDE * FOG_SIDE + 31) / 32;

		bool IsUnexplored(const Memory& m, float east, float north)
		{
			const s32 x = static_cast<s32>(east / FOG_SQUARE - m.Read<s16>(FOG_WEST) + 0.5f);
			const s32 y = static_cast<s32>(north / FOG_SQUARE - m.Read<s16>(FOG_SOUTH) + 0.5f);
			if (static_cast<u32>(x) >= FOG_SIDE || static_cast<u32>(y) >= FOG_SIDE) // also below 0
				return false;
			const u32 bit = y * FOG_SIDE + x;
			return m.Read(FOG_BITS + bit / 32 * 4) >> bit % 32 & 1;
		}

		/// What the game marks an object with, by the rules of its own small map, or -1 for no mark.
		s32 MarkOf(const Memory& m, u32 object)
		{
			constexpr u32 on_map = 0x100000, way_out = 0x957f10; // the second is the functions of what leads to another place
			const u32 role = m.Read<u8>(object + 0x242);
			if (!(m.Read(object) & on_map))
				return -1;
			if (role == 2 || role == 5)
				return static_cast<s32>(AllianceMark::Goal);
			if (role == 4)
				return static_cast<s32>(AllianceMark::Person);
			if (role == 9 || m.Read(object + 0x6c) == way_out)
				return static_cast<s32>(AllianceMark::Door);
			if (m.Read<u8>(object + 0xcf) & 0x80)
				return static_cast<s32>(AllianceMark::Shield);
			return m.Read<u8>(object + 0xd0) & 2 ? static_cast<s32>(AllianceMark::Case) : -1;
		}

		void ReadMarks(const Memory& m, Frame& f)
		{
			UltimateAllianceFrame panel{f};
			const u32 count = std::min(m.Read(MAP_MARK_COUNT), MOST_MARKS);
			for (u32 i = 0; i < count && panel.nearby() < s32(ALLIANCE_MARK_COUNT); i++)
			{
				const u32 object = Entity(m, m.Read(MAP_MARKS + i * 4));
				const s32 mark = object ? MarkOf(m, object) : -1;
				const float east = m.Read<float>(object + 0x1c), north = m.Read<float>(object + 0x20);
				constexpr float most = 8191 * ALLIANCE_STEP;
				if (mark < 0 || !(std::abs(east) < most && std::abs(north) < most))
					continue;
				if (mark > static_cast<s32>(AllianceMark::Person) && IsUnexplored(m, east, north))
					continue;
				const u32 index = panel.nearby()++;
				panel.setMarkKind(index, static_cast<s32>(mark));
				panel.setMarkEast(index, std::lround(east / ALLIANCE_STEP));
				panel.setMarkNorth(index, std::lround(north / ALLIANCE_STEP));
			}
		}

		// ---- The reading ----

		u32 Mix(u32 sum, u32 value)
		{
			return (sum ^ value) * 0x01000193;
		}

		bool ReadUltimateAlliance(const Memory& m, Frame& f)
		{
			UltimateAllianceFrame panel{f};
			if (!(m.Read(DISPLAY_STATE) & IS_SHOWN))
				return false;

			// The pictures are those of the level, of the team and of the powers on its buttons.
			u32 scene = 0x811c9dc5;
			for (u32 i = 0; i < LEVEL_PATH_SIZE; i += 4)
				scene = Mix(scene, m.Read(LEVEL_PATH + i));
			panel.selected() = -1;
			for (u32 i = 0; i < ALLIANCE_TEAM; i++)
			{
				if (!m.Read(TEAM + i * 4))
					continue;
				if (!ReadHero(m, i, panel))
					return false;
				panel.members()++;
				// The one of the first player, or else of the first who has one.
				const u32 leaders = panel.leaders(i);
				if (leaders & 1 || (leaders && panel.selected() < 0))
					panel.selected() = i;
				const u32 hero = MemberOf(m, i).hero;
				scene = Mix(scene, m.Read<u16>(hero + HERO_CODE));
				for (u32 k = 0; k < ALLIANCE_POWER_COUNT * BUTTON_SIZE; k += 4)
					scene = Mix(scene, m.Read(hero + HERO_BUTTONS + k));
			}
			if (panel.selected() < 0)
				return false;
			panel.scene() = static_cast<s32>(scene & 0x7fffffff);
			panel.money() = m.Read<s32>(COINS);
			if (panel.money() < 0 || panel.money() > 99999999)
				return false;
			ReadPowers(m, MemberOf(m, panel.selected()), panel);

			std::array<Goal, ALLIANCE_GOAL_COUNT> goals;
			panel.goals() = OpenGoals(m, goals);
			u32 changes = 0x811c9dc5;
			for (s32 i = 0; i < panel.goals(); i++)
			{
				const Goal& goal = goals[i];
				panel.setTotal(i, m.Read<u8>(goal.row + GOAL_MOST) & HOW_MANY);
				panel.setDone(i, goal.state & HOW_MANY);
				panel.setExtra(i, goal.kind & IS_EXTRA);
				changes = Mix(changes, goal.row + (goal.state & HOW_MANY));
			}
			for (u32 i = 0; i < FOG_WORDS; i++)
				changes = Mix(changes, m.Read(FOG_BITS + i * 4));
			panel.unexplored() = static_cast<s32>(changes & 0x7fffffff);

			const float east = m.Read<float>(PLAYER_PLACE), north = m.Read<float>(PLAYER_PLACE + 4);
			if (!(std::abs(east) < 1e6f && std::abs(north) < 1e6f))
				return false;
			panel.east() = std::lround(east);
			panel.north() = std::lround(north);
			// The game counts from the east to the north.
			const float angle = m.Read<float>(MemberOf(m, panel.selected()).actor + 0x30);
			if (std::abs(angle) < 100)
				panel.facing() = (std::lround(90 - angle * 180 / std::numbers::pi_v<float>) % 360 + 360) % 360;
			// The small map has at its top what the camera looks at. The game works this out also while that map is not drawn.
			const float turned = m.Read<float>(MAP_ANGLE);
			panel.turned() = TurnToward(-std::sin(turned), std::cos(turned));
			ReadMarks(m, f);
			return true;
		}

		// ---- Switches ----

		std::vector<Switch> UltimateAllianceSwitches(const Memory& m)
		{
			constexpr Switch words[] = {
				// One function draws the heroes' rings and the powers on the buttons, and here the game chooses between that for one player
				// and that for more. The jump goes on behind both. Before this the game has moved the faces off the screen, as in each
				// frame, and it is that function that puts them in their places.
				{Bit(Item::Party) | Bit(Item::Magic), 0x7e87b4, ~0u, 0x10000007, 0x10200005, true},
				// Boxes come up below the heroes for a while when a number changes. The number of the first one that is drawn: the coins are 2.
				{Bit(Item::Money), 0x7ed0d0, ~0u, 0x24110001, 0x24110002, true},
				// Whether the display is up at all, which the game tells the small map in each frame. Here that is always no.
				{Bit(Item::Map), 0x515a4c, ~0u, 0x0000282d, 0x0002282b, true},
			};
			return FixedSwitches(m, words);
		}

		// ---- Pictures ----

		// All of the game's pictures are of one kind, with 256 colours, stored row by row with the lowest row first. An object
		// describes each by its size, where its pixels are and where its palette is.

		constexpr u32 PICTURE = 0x94d1e0, HAS_PICTURE = 0x9511b0; // the functions of a picture, and of what puts it on a surface
		constexpr u32 PALETTE_SIZE = 256 * 4, MOST_SIDE = 512;

		/// What comes before the palette and the pixels of a picture in the data that is copied.
		struct Copied
		{
			u32 width, height; // both 0 for one that is not there
		};

		void Append(Buffer& data, const void* from, size_t size)
		{
			const size_t at = data.size();
			data.resize(at + size);
			std::memcpy(data.data() + at, from, size);
		}

		/// Copies the picture of what has one. False, with nothing added, when what describes it does not hold together.
		bool GatherPicture(const Memory& m, u32 owner, Buffer& data)
		{
			const u32 picture = owner && m.Read(owner) == HAS_PICTURE ? m.Object(owner + 0x30) : 0;
			if (!picture || m.Read(picture) != PICTURE)
				return false;
			const Copied size = {m.Read(picture + 8), m.Read(picture + 12)};
			const u32 pixels = m.Object(picture + 0x34), palette = m.Object(m.Object(picture + 0x44) + 0x14);
			if (!size.width || !size.height || size.width > MOST_SIDE || size.height > MOST_SIDE || !pixels || !palette ||
				size.width * size.height > MEMORY_SIZE - pixels)
				return false;
			Append(data, &size, sizeof(size));
			Append(data, &m.bytes[palette], PALETTE_SIZE);
			Append(data, &m.bytes[pixels], size.width * size.height);
			return true;
		}

		/// Takes what was copied out of the data again, in the same order.
		struct Reader
		{
			Bytes left;

			Bytes Take(size_t size)
			{
				const Bytes taken = left.first(size);
				left = left.subspan(size);
				return taken;
			}

			template <typename T>
			T Next()
			{
				T value;
				std::memcpy(&value, Take(sizeof(T)).data(), sizeof(T));
				return value;
			}
		};

		struct Image
		{
			int width = 0, height = 0;
			std::vector<u32> pixels;

			/// A part of it. What is outside stays clear.
			Image Part(int left, int top, int part_width, int part_height) const
			{
				Image part = {part_width, part_height, std::vector<u32>(part_width * part_height)};
				for (int y = std::max(0, -top); y < std::min(part_height, height - top); y++)
				{
					for (int x = std::max(0, -left); x < std::min(part_width, width - left); x++)
						part.pixels[y * part_width + x] = pixels[(top + y) * width + left + x];
				}
				return part;
			}
		};

		bool PublishImage(const Publish& publish, const std::string& name, const Image& image)
		{
			return publish(name.c_str(), image.width, image.height, -1, image.pixels);
		}

		/// The next picture in copied data, the right way up. Without pixels when it is not there.
		Image NextImage(Reader& r)
		{
			const Copied size = r.Next<Copied>();
			Image image;
			if (!size.width)
				return image;
			// The palette is in the order of the indices here. The game sorts it for the GS when it sends it.
			const Bytes palette = r.Take(PALETTE_SIZE), pixels = r.Take(size.width * size.height);
			image = {int(size.width), int(size.height), std::vector<u32>(pixels.size())};
			for (u32 i = 0; i < pixels.size(); i++)
			{
				const u8* c = &palette[pixels[i] * 4];
				const u32 row = size.height - 1 - i / size.width;
				image.pixels[row * size.width + i % size.width] = std::min(255u, c[3] * 2u) << 24 | c[0] << 16 | c[1] << 8 | c[2];
			}
			return image;
		}

		// ---- The heroes ----

		using Name = std::array<char, ALLIANCE_NAME>;
		using Line = std::array<char, ALLIANCE_LINE>;

		/// The last character stays 0.
		template <size_t SIZE>
		std::array<char, SIZE> Copy(std::string_view text)
		{
			std::array<char, SIZE> copy{};
			std::copy_n(text.begin(), std::min(text.size(), SIZE - 1), copy.begin());
			return copy;
		}

		/// What has the picture of a hero's face in the game's display: the last of the parts that its model there is made of.
		u32 FaceOf(const Memory& m, u32 place)
		{
			constexpr u32 frames = DISPLAY + 0x1bbc, frame_size = 0x454, model = 0x958a80, surface = 0x951120;
			const u32 face = m.Object(frames + place * frame_size);
			if (!face || m.Read(face) != model)
				return 0;
			const u32 parts = m.Object(m.Object(m.Object(face + 0x10) + 4) + 0x20), count = parts ? m.Read(parts + 8) : 0;
			const u32 list = parts ? m.Object(parts + 0x10) : 0;
			for (u32 i = 0; list && i < std::min(count, 16u); i++)
			{
				const u32 part = m.Object(list + i * 4);
				if (part && m.Read(part) == surface)
					return m.Object(part + 12);
			}
			return 0;
		}

		/// A hero's own set of icons, one of the pictures of its own fight style, with a banner below the icons.
		u32 IconsOf(const Memory& m, u32 actor)
		{
			constexpr u32 style = 0x95f470;
			const u32 own = m.Object(m.Object(actor + STYLES) + 16);
			return own && m.Read(own) == style ? m.Object(m.Object(own + 0x60) + 4) : 0;
		}

		bool GatherHeroes(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			std::array<Name, ALLIANCE_TEAM> names{};
			std::array<Name, ALLIANCE_TEAM * ALLIANCE_POWER_COUNT> powers{};
			std::array<s32, ALLIANCE_TEAM * ALLIANCE_POWER_COUNT> icons;
			icons.fill(-1);
			Buffer pictures;
			bool anybody = false;
			for (u32 i = 0; i < ALLIANCE_TEAM; i++)
			{
				const auto [actor, hero] = MemberOf(m, i);
				if (!hero)
				{
					constexpr Copied none[2] = {};
					Append(pictures, none, sizeof(none));
					continue;
				}
				anybody = true;
				// The game makes the display's pictures some time after the level begins.
				if (!GatherPicture(m, FaceOf(m, i), pictures) || !GatherPicture(m, IconsOf(m, actor), pictures))
					return false;
				const std::string_view other = TextAt(m, hero + HERO_OTHER_NAME, ALLIANCE_NAME);
				names[i] = Copy<ALLIANCE_NAME>(other.empty() ? TextAt(m, hero + HERO_NAME, ALLIANCE_NAME) : other);
				const auto talents = TalentsOnButtons(m, hero);
				for (u32 k = 0; k < talents.size(); k++)
				{
					const u32 element = talents[k] ? m.Object(talents[k] + TALENT_ELEMENT) : 0;
					if (!element)
						continue;
					powers[i * ALLIANCE_POWER_COUNT + k] = Copy<ALLIANCE_NAME>(Attribute(m, element, "descname", ALLIANCE_NAME));
					s32 icon = 0;
					for (const char digit : Attribute(m, element, "icon", 3))
						icon = icon * 10 + (digit - '0');
					icons[i * ALLIANCE_POWER_COUNT + k] = icon;
				}
			}
			if (!anybody)
				return false;
			Append(data, &names, sizeof(names));
			Append(data, &powers, sizeof(powers));
			Append(data, &icons, sizeof(icons));
			data.insert(data.end(), pictures.begin(), pictures.end());
			return true;
		}

		bool DrawHeroes(Bytes data, const Publish& publish)
		{
			constexpr int icon_side = 32, icons_in_row = 4, icon_rows = 3;
			Reader r{data};
			const auto names = r.Next<std::array<Name, ALLIANCE_TEAM>>();
			const auto powers = r.Next<std::array<Name, ALLIANCE_TEAM * ALLIANCE_POWER_COUNT>>();
			const auto icons = r.Next<std::array<s32, ALLIANCE_TEAM * ALLIANCE_POWER_COUNT>>();
			for (u32 i = 0; i < ALLIANCE_TEAM; i++)
			{
				const std::string number = std::to_string(i);
				const Image face = NextImage(r), sheet = NextImage(r);
				if (face.pixels.empty())
					continue;
				if (!PublishImage(publish, "face" + number, face) ||
					!PublishImage(publish, "banner" + number, sheet.Part(0, icon_rows * icon_side, sheet.width, icon_side)))
					return false;
				for (u32 k = 0; k < ALLIANCE_POWER_COUNT; k++)
				{
					const s32 icon = icons[i * ALLIANCE_POWER_COUNT + k];
					if (icon < 0 || icon >= icons_in_row * icon_rows)
						continue;
					const Image part = sheet.Part(icon % icons_in_row * icon_side, icon / icons_in_row * icon_side, icon_side, icon_side);
					if (!PublishImage(publish, "power" + number + std::to_string(k), part))
						return false;
				}
			}
			return PublishNumbers(publish, "heroes", std::vector(names.begin(), names.end())) &&
				   PublishNumbers(publish, "powers", std::vector(powers.begin(), powers.end()));
		}

		constexpr Drawing HEROES = {GatherHeroes, DrawHeroes};

		// ---- Letters, and the parts of the game's display ----

		constexpr u32 FONTS = 0x9c46f4, FONT_SIZE = 0x1c18, FONT_COUNT = 2, FONT_LETTERS = 0x14, FONT_PICTURE = FONT_SIZE - 4;
		constexpr u32 HAS_SHEET = 0x955500;

		/// One letter of a font, by its character.
		struct Letter
		{
			s16 width, height, advance, offset;
			s32 rise; // from its top down to the line that the letters stand on
			float left, top, right, bottom; // in the picture, of which each side is 1
		};
		static_assert(sizeof(Letter) == 0x1c);

		using Letters = std::array<Letter, 128>;

		/// The picture of what the game keeps for a sheet.
		u32 SheetOf(const Memory& m, u32 pointer)
		{
			const u32 sheet = m.Object(pointer);
			return sheet && m.Read(sheet) == HAS_SHEET ? m.Object(sheet + 4) : 0;
		}

		bool GatherLetters(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			for (u32 i = 0; i < FONT_COUNT; i++)
			{
				const u32 font = FONTS + i * FONT_SIZE;
				if (!GatherPicture(m, SheetOf(m, font + FONT_PICTURE), data))
					return false;
				Append(data, &m.bytes[font + FONT_LETTERS], sizeof(Letters));
			}
			return GatherPicture(m, SheetOf(m, DISPLAY + 0x468), data);
		}

		/// A picture with letters of a font side by side, each in a cell of the same size.
		Image SideBySide(const Image& font, const Letters& letters, std::string_view characters, int in_row, int width, int height, int above)
		{
			const int rows = (static_cast<int>(characters.size()) + in_row - 1) / in_row;
			Image sheet = {in_row * width, rows * height, std::vector<u32>(in_row * width * rows * height)};
			for (int i = 0; i < static_cast<int>(characters.size()); i++)
			{
				const Letter& letter = letters[static_cast<u8>(characters[i]) % letters.size()];
				if (letter.width <= 0 || letter.height <= 0 || letter.width > width || letter.height > height || !(letter.left >= 0 && letter.left < 1) ||
					!(letter.top >= 0 && letter.top < 1))
					continue;
				const Image part = font.Part(std::lround(letter.left * font.width), std::lround(letter.top * font.height), letter.width, letter.height);
				const int top = std::clamp(above - letter.rise, 0, height - letter.height);
				for (int y = 0; y < part.height; y++)
					std::copy_n(&part.pixels[y * part.width], part.width, &sheet.pixels[(i / in_row * height + top + y) * sheet.width + i % in_row * width]);
			}
			return sheet;
		}

		bool DrawLetters(Bytes data, const Publish& publish)
		{
			struct Use
			{
				const char* name;
				std::string_view characters;
				int width, height, above;
			};
			// The larger letters are only capitals. The page has the same characters in the same order.
			static constexpr Use uses[FONT_COUNT] = {
				{"letters", " !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmnopqrstuvwxyz{|}~", 20, 20, 14},
				{"capitals", "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789,-./:", 32, 48, 38},
			};
			Reader r{data};
			for (const Use& use : uses)
			{
				const Image font = NextImage(r);
				const Letters letters = r.Next<Letters>();
				if (!PublishImage(publish, use.name, SideBySide(font, letters, use.characters, 16, use.width, use.height, use.above)))
					return false;
			}
			return PublishImage(publish, "display", NextImage(r));
		}

		constexpr Drawing LETTERS = {GatherLetters, DrawLetters};

		// ---- The map ----

		// The map is a surface of triangles over the ground that can be walked on. Each point has its place and how bright it is, which
		// makes the lines along the walls. A grid of squares, each four of the explored part's, has a strip of triangles for each.
		constexpr u32 SURFACE = 0x9c2fa8, GRID_SIDE = 41, MOST_POINTS = 0x4000, MOST_IN_STRIP = 0x1000;
		constexpr s32 GRID_SQUARE = 240;

#pragma pack(push, 1)
		struct MapPoint
		{
			s16 east, north;
			u8 light, unused;
		};
#pragma pack(pop)
		static_assert(sizeof(MapPoint) == 6);

		struct MapHead
		{
			s16 west, south; // of the grid, in squares
			u32 points, strips; // how many of them follow
			std::array<u32, FOG_WORDS> fog;
		};

		/// Before the numbers of the points of a strip.
		struct StripHead
		{
			u32 square, count;
		};

		/// Copies the strips of the squares that have something explored, and the points.
		bool GatherMap(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const u32 grid = m.Object(SURFACE + 0x14), points = m.Object(SURFACE + 0x10);
			if (!grid || !points)
				return false;
			MapHead head = {};
			head.west = m.Read<s16>(m.Read(SURFACE + 8));
			head.south = m.Read<s16>(m.Read(SURFACE + 12));
			for (u32 i = 0; i < FOG_WORDS; i++)
				head.fog[i] = m.Read(FOG_BITS + i * 4);
			Buffer strips;
			for (u32 square = 0; square < GRID_SIDE * GRID_SIDE; square++)
			{
				const u32 strip = m.Read(grid + square * 4);
				if (strip < 0x100000 || strip > MEMORY_SIZE - 0x10000)
					continue;
				const StripHead strip_head = {square, m.Read<u16>(strip)};
				if (strip_head.count > MOST_IN_STRIP)
					continue;
				Append(strips, &strip_head, sizeof(strip_head));
				Append(strips, &m.bytes[strip + 2], strip_head.count * sizeof(u16));
				for (u32 i = 0; i < strip_head.count; i++)
					head.points = std::max<u32>(head.points, m.Read<u16>(strip + 2 + i * 2) + 1);
				head.strips++;
			}
			if (!head.strips || head.points > MOST_POINTS || points > MEMORY_SIZE - MOST_POINTS * sizeof(MapPoint))
				return false;
			Append(data, &head, sizeof(head));
			Append(data, &m.bytes[points], head.points * sizeof(MapPoint));
			data.insert(data.end(), strips.begin(), strips.end());
			return true;
		}

		/// How much of the ground around a place the player has seen, as the game draws it.
		enum class Seen
		{
			No,
			Edge, // something near is not explored yet
			Yes,
		};

		Seen SeenAt(const MapHead& head, s32 x, s32 y)
		{
			const auto hidden = [&](s32 at_x, s32 at_y) {
				if (static_cast<u32>(at_x) >= FOG_SIDE || static_cast<u32>(at_y) >= FOG_SIDE) // also below 0
					return false;
				const u32 bit = at_y * FOG_SIDE + at_x;
				return (head.fog[bit / 32] >> bit % 32 & 1) != 0;
			};
			if (hidden(x, y))
				return Seen::No;
			constexpr s8 near_by[][2] = {{-1, 0}, {0, -1}, {1, 0}, {0, 1}, {-2, 0}, {0, -2}, {2, 0}, {0, 2}, {1, 1}, {-1, 1}, {1, -1}, {-1, -1}};
			return std::ranges::any_of(near_by, [&](const auto& n) { return hidden(x + n[0], y + n[1]); }) ? Seen::Edge : Seen::Yes;
		}

		struct Corner
		{
			float x, y;
			float light; // 0 to 255, and 0 where nothing is explored
			float edge; // 1 at the edge of what is explored, 0 inside
		};

		/// Fills a triangle, with everything in between its corners blended.
		void Fill(Image& image, const Corner& a, const Corner& b, const Corner& c)
		{
			const float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
			if (std::abs(area) < 0.01f)
				return;
			const int left = std::max(0, int(std::floor(std::min({a.x, b.x, c.x})))), right = std::min(image.width - 1, int(std::ceil(std::max({a.x, b.x, c.x}))));
			const int top = std::max(0, int(std::floor(std::min({a.y, b.y, c.y})))), bottom = std::min(image.height - 1, int(std::ceil(std::max({a.y, b.y, c.y}))));
			for (int y = top; y <= bottom; y++)
			{
				for (int x = left; x <= right; x++)
				{
					const float u = ((b.x - x) * (c.y - y) - (c.x - x) * (b.y - y)) / area;
					const float v = ((c.x - x) * (a.y - y) - (a.x - x) * (c.y - y)) / area;
					const float w = 1 - u - v;
					constexpr float least = -0.001f; // two triangles share a side, and no pixel on it is left out
					if (u < least || v < least || w < least)
						continue;
					const u32 alpha = static_cast<u32>(std::clamp(u * a.light + v * b.light + w * c.light, 0.0f, 255.0f));
					const float edge = std::clamp(u * a.edge + v * b.edge + w * c.edge, 0.0f, 1.0f);
					u32& pixel = image.pixels[y * image.width + x];
					if (alpha < pixel >> 24)
						continue; // where one floor is above another the brighter line counts
					// The game has white inside and a dark red at the edge.
					const u32 red = static_cast<u32>(255 - edge * (255 - 0xd0)), other = static_cast<u32>(255 - edge * (255 - 0x28));
					pixel = alpha << 24 | red << 16 | other << 8 | other;
				}
			}
		}

		/// Draws the explored part, with north up, as large as it is and with a small margin.
		bool DrawMap(Bytes data, const Publish& publish)
		{
			Reader r{data};
			const MapHead head = r.Next<MapHead>();
			const Bytes point_bytes = r.Take(head.points * sizeof(MapPoint));
			std::vector<MapPoint> points(head.points);
			std::memcpy(points.data(), point_bytes.data(), point_bytes.size());

			struct Triangle
			{
				Corner corners[3];
			};
			std::vector<Triangle> triangles;
			float west = 1e9f, east = -1e9f, south = 1e9f, north = -1e9f;
			for (u32 s = 0; s < head.strips; s++)
			{
				const StripHead strip = r.Next<StripHead>();
				const Bytes indices = r.Take(strip.count * sizeof(u16));
				const s32 column = strip.square / GRID_SIDE, row = strip.square % GRID_SIDE;
				Seen seen[3][3];
				for (s32 x = 0; x < 3; x++)
				{
					for (s32 y = 0; y < 3; y++)
						seen[x][y] = SeenAt(head, column * 2 + x, row * 2 + y);
				}
				Corner last[2] = {};
				for (u32 i = 0; i < strip.count; i++)
				{
					u16 index;
					std::memcpy(&index, &indices[i * sizeof(u16)], sizeof(index));
					const MapPoint& p = points[index];
					const auto third = [](s32 place, s32 first) { return place > first + 180 ? 2 : place > first + 60 ? 1 : 0; };
					const Seen here = seen[third(p.east, (column + head.west) * GRID_SQUARE)][third(p.north, (row + head.south) * GRID_SQUARE)];
					const Corner corner = {float(p.east), float(p.north), here == Seen::No ? 0.0f : float(p.light), here == Seen::Yes ? 0.0f : 1.0f};
					if (i >= 2 && (last[0].light || last[1].light || corner.light))
					{
						triangles.push_back({{last[0], last[1], corner}});
						for (const Corner& c : triangles.back().corners)
						{
							west = std::min(west, c.x);
							east = std::max(east, c.x);
							south = std::min(south, c.y);
							north = std::max(north, c.y);
						}
					}
					last[0] = last[1];
					last[1] = corner;
				}
			}
			if (triangles.empty())
				return false;
			constexpr float margin = 60, finest = 4, most_pixels = 1000;
			west -= margin;
			north += margin;
			const float width = east + margin - west, height = north - south + margin;
			const float step = std::max(finest, std::max(width, height) / most_pixels);
			Image image = {int(width / step) + 1, int(height / step) + 1, {}};
			image.pixels.resize(image.width * image.height);
			for (Triangle& t : triangles)
			{
				for (Corner& c : t.corners)
				{
					c.x = (c.x - west) / step;
					c.y = (north - c.y) / step;
				}
				Fill(image, t.corners[0], t.corners[1], t.corners[2]);
			}
			const std::vector<std::array<float, 5>> place = {{west, north, step, float(image.width), float(image.height)}};
			return PublishNumbers(publish, "mapat", place) && PublishImage(publish, "map", image);
		}

		constexpr Drawing MAP = {GatherMap, DrawMap};

		// ---- The goals ----

		/// Copies the place's name and the goals. The game puts numbers into some of them where they have %d.
		bool GatherGoals(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			if (!m.Read<u8>(LEVEL_PATH)) // no level
				return false;
			std::array<Goal, ALLIANCE_GOAL_COUNT> goals;
			const u32 count = OpenGoals(m, goals);
			const auto append = [&](std::string_view text) {
				const Line line = Copy<ALLIANCE_LINE>(text);
				Append(data, &line, sizeof(line));
			};
			append(TextAt(m, LEVEL_NAME, 64));
			for (u32 i = 0; i < count; i++)
			{
				const u32 numbers[] = {goals[i].state & HOW_MANY, m.Read<u8>(goals[i].row + GOAL_MOST) & HOW_MANY};
				append(TextAt(m, goals[i].row + GOAL_TITLE, GOAL_TEXT - GOAL_TITLE));
				std::string text(TextAt(m, goals[i].row + GOAL_TEXT, 160));
				size_t at = 0;
				for (const u32 number : numbers)
				{
					if ((at = text.find("%d", at)) == std::string::npos)
						break;
					text.replace(at, 2, std::to_string(number));
				}
				append(text);
			}
			return true;
		}

		bool DrawGoals(Bytes data, const Publish& publish)
		{
			std::vector<Line> lines(data.size() / sizeof(Line));
			std::memcpy(lines.data(), data.data(), lines.size() * sizeof(Line));
			return PublishNumbers(publish, "goals", lines);
		}

		constexpr Drawing GOAL_TEXTS = {GatherGoals, DrawGoals};

		constexpr Texture Drawn(const char* name, const Drawing& drawing)
		{
			return {name, 0, 0, 8, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &drawing};
		}

		// The page asks for the first two again when Unexplored changes, and for the third in each scene.
		constexpr Texture ULTIMATE_ALLIANCE_TEXTURES[] = {Drawn("map", MAP), Drawn("goals", GOAL_TEXTS), Drawn("heroes", HEROES), Drawn("letters", LETTERS)};
	} // namespace

	constexpr Panel UltimateAlliancePanel = {
		.read = ReadUltimateAlliance,
		.memory = ULTIMATE_ALLIANCE_TEXTURES,
		.switches = UltimateAllianceSwitches,
	};
} // namespace GamePanels

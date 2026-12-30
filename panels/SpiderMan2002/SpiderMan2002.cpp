// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Spider-Man, the game of the first film, the US disc in its version 2.01.

#include "panels/SpiderMan2002/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string_view>

namespace GamePanels
{
	namespace
	{
		constexpr u32 GAME = 0x50fdbc, CHARACTERS = 0x50b304, CAMERAS = 0x50fdb0;

		/// Set while a film, a menu, the pause or the end has the screen, and while a scene looks elsewhere.
		constexpr u32 IS_ELSEWHERE = 0x1ac;

		// ---- The parts of the display ----

		/// The interface, and what the script of the level adds to it. Both have their parts in a list.
		constexpr u32 INTERFACE = 0x64, SCRIPT = 0x68, PARTS = 0x18, PARTS_END = 0x1c, MOST_PARTS = 2048;
		constexpr u32 FLAGS = 0, SHOWN = 1, IS_DRAWN = 2, ACROSS = 0x3c, DOWN = 0x40, KIND = 0x160;
		constexpr u32 INTERFACE_KIND = 0x53bb10, SCRIPT_KIND = 0x546620, PICTURE_KIND = 0x561ca0, TEXTS_KIND = 0x5619a0, TEXT_KIND = 0x561b28;
		constexpr u32 HERO = 0x168, COMPASS = 0x184, ALTIMETER = 0x188, CLOCK = 0x164;
		constexpr u32 HERO_KIND = 0x53be00, COMPASS_KIND = 0x53c6d0, ALTIMETER_KIND = 0x53bf78, FOE_SHIELD_KIND = 0x53c0f0, FOE_KIND = 0x53c3e0, CLOCK_KIND = 0x546798;

		/// Not used by the game. It marks a picture that was taken off here.
		constexpr u32 TAKEN = 0x80000000;

		/// How well a text can be seen. Taken off here, it is as good as clear, and no other text has this value.
		constexpr u32 TEXT_LIGHT = 0xbc, FULL = 0x3f800000, FAINT = 1;
		constexpr u32 STRING = 0x16c;

		/// The picture of a part: its size, where it is, and its name.
		constexpr u32 PICTURE = 0x1c4, WIDTH = 8, HEIGHT = 0xc, DATA = 0x1c, NAME = 0x40, PIXELS = 0x80;

		u32 PictureOf(const Memory& m, u32 part) { return part ? m.Object(part + PICTURE) : 0; }

		u32 PartOf(const Memory& m, u32 owner, u32 at, u32 kind)
		{
			const u32 part = owner ? m.Object(owner + at) : 0;
			return part && m.Read(part + KIND) == kind ? part : 0;
		}

		struct Display
		{
			u32 game = 0, interface = 0, script = 0;
		};

		Display DisplayOf(const Memory& m)
		{
			Display all{m.Object(GAME)};
			all.interface = PartOf(m, all.game, INTERFACE, INTERFACE_KIND);
			all.script = PartOf(m, all.game, SCRIPT, SCRIPT_KIND);
			return all.interface && all.script ? all : Display{};
		}

		/// Calls what(part, kind) for each of the parts.
		template <typename What>
		void ForParts(const Memory& m, u32 owner, const What& what)
		{
			const u32 from = m.Object(owner + PARTS), to = m.Object(owner + PARTS_END);
			if (!from || to < from || to - from > MOST_PARTS * 4)
				return;
			for (u32 at = from; at < to; at += 4)
			{
				if (const u32 part = m.Object(at))
					what(part, m.Read(part + KIND));
			}
		}

		// ---- The goals of a level ----

		enum class Sign
		{
			None,
			Count, // what is counted
			Chased, // who flees
			Bar,
			Chaser, // Spider-Man on that bar
			Key,
			LitKey,
		};

		struct Goal
		{
			Sign sign = Sign::None;
			u32 key = 0;
		};

		Goal GoalOf(const Memory& m, u32 part)
		{
			struct Named
			{
				std::string_view name;
				Goal goal;
			};
			constexpr Named NAMES[] = {
				{"ib_vulturechase", {Sign::Chased}},
				{"e_chase_bar", {Sign::Bar}},
				{"e_chase_bar_spider", {Sign::Chaser}},
				{"a_green_on", {Sign::LitKey, 0}},
				{"a_green_off", {Sign::Key, 0}},
				{"b_blue_on", {Sign::LitKey, 1}},
				{"b_blue_off", {Sign::Key, 1}},
				{"c_yellow_on", {Sign::LitKey, 2}},
				{"c_yellow_off", {Sign::Key, 2}},
				{"d_red_on", {Sign::LitKey, 3}},
				{"d_red_off", {Sign::Key, 3}},
			};
			const u32 name = PictureOf(m, part) + NAME;
			for (const Named& n : NAMES)
			{
				if (m.Text(name, n.name))
					return n.goal;
			}
			return {(m.Read(name) & 0xffffff) == 0x5f6269 ? Sign::Count : Sign::None}; // "ib_"
		}

		/// The text with the number beside the picture of what is counted.
		u32 NumberOf(const Memory& m, u32 texts)
		{
			const float across = m.Read<float>(texts + ACROSS), down = m.Read<float>(texts + DOWN);
			if (!(across > 0.8f && across < 0.9f && down > 0.15f && down < 0.25f))
				return 0;
			const u32 from = m.Object(texts + PARTS);
			return from && m.Object(texts + PARTS_END) == from + 4 ? PartOf(m, from, 0, TEXT_KIND) : 0;
		}

		/// The number that a text has, or -1 when it is something else or longer than the page has room for.
		s32 NumberIn(const Memory& m, u32 text)
		{
			const u32 string = m.Read(text + STRING);
			s32 number = 0;
			for (u32 i = 0; i < 4; i++)
			{
				const u8 letter = m.Read<u8>(string + i);
				if (!letter)
					return i ? number : -1;
				if (letter < '0' || letter > '9')
					return -1;
				number = number * 10 + (letter - '0');
			}
			return -1;
		}

		std::vector<Switch> SpiderMan2002Switches(const Memory& m)
		{
			// The methods that draw a part, and one that does nothing.
			constexpr u32 ALL = ~0u, NOTHING = 0x42d068;
			constexpr Switch DRAWS[] = {
				{Bit(Item::Health) | Bit(Item::Ammunition), HERO_KIND + 0x8c, ALL, NOTHING, 0x347038},
				{Bit(Item::Compass), COMPASS_KIND + 0x8c, ALL, NOTHING, 0x3446d0},
				{Bit(Item::Altitude), ALTIMETER_KIND + 0x8c, ALL, NOTHING, 0x3453e0},
				{Bit(Item::Foe), FOE_SHIELD_KIND + 0x8c, ALL, NOTHING, 0x3469d8},
				{Bit(Item::Foe), FOE_KIND + 0x8c, ALL, NOTHING, 0x3461e0},
				{Bit(Item::Clock), CLOCK_KIND + 0x8c, ALL, NOTHING, 0x3b0970},
			};
			std::vector<Switch> switches = FixedSwitches(m, DRAWS);
			const u32 script = DisplayOf(m).script;
			if (switches.empty() || !script)
				return switches;
			ForParts(m, script, [&](u32 part, u32 kind) {
				if (kind == PICTURE_KIND && GoalOf(m, part).sign != Sign::None)
				{
					const u32 now = m.Read(part + FLAGS) & (TAKEN | IS_DRAWN);
					if (now == TAKEN || now == IS_DRAWN)
						switches.push_back({Bit(Item::Goal), part + FLAGS, TAKEN | IS_DRAWN, TAKEN, IS_DRAWN, now == TAKEN, part + KIND});
				}
				else if (const u32 text = kind == TEXTS_KIND ? NumberOf(m, part) : 0)
				{
					const u32 now = m.Read(text + TEXT_LIGHT);
					// Anything but a number that the page can show stays, or comes back.
					const u32 items = Bit(Item::Goal) | (NumberIn(m, text) < 0 ? Bit(Item::Other) : 0);
					if (now == FAINT || now == FULL)
						switches.push_back({items, text + TEXT_LIGHT, ALL, FAINT, FULL, now == FAINT, text + KIND});
				}
			});
			return switches;
		}

		// ---- The values ----

		constexpr u32 PLAYER = 0x134, BODY = 0x60, POSITION = 0x30, LIFE = 0xc8, LIFE_NOW = 8, LIFE_MOST = 0x10;
		constexpr u32 ABILITIES = 0xc0, LIST = 0x90, LIST_END = 0x94, ID = 0x18, WEB_ID = 0x1710767a, WEB_ID_2 = 0x89f61352, MOST_ABILITIES = 32;
		constexpr u32 WEB_NOW = 0x3b0, WEB_LEAST = 0x3b4, WEB_MOST = 0x3b8, PLACE = 0x48, FLOOR = 0x8a4, ROOF = 0x8a8;
		constexpr u32 FRAME = 0x164, FACE = 0x168, DARK_FACE = 0x16c, FLASH = 0x17c;
		constexpr u32 SHELL = 0x164, TARGET = 0x168, BITS = 0x100, GLOW = 3, IS_OFF = 0x64, TARGET_HEIGHT = 0x188;
		constexpr u32 FOE_FACE = 0x1c4, FOE_FRAME = 0x1c8, SHIELD_MOST = 0x1cc, SHIELD = 0x1d0, FOE_LIFE = 0x1d4, SIDE = 0x1d8;
		constexpr u32 DIGITS = 0x164, TIME = 0x19c, COLOUR = 0xb0;

		s32 Share(float value, float most)
		{
			return most > 0 && value > 0 ? s32(std::min(value / most, 1.0f) * 1000 + 0.5f) : 0;
		}

		s32 LifeOf(const Memory& m, u32 character)
		{
			const u32 life = character ? m.Object(character + LIFE) : 0;
			return life ? Share(static_cast<float>(m.Read<s32>(life + LIFE_NOW)), static_cast<float>(m.Read<s32>(life + LIFE_MOST))) : 0;
		}

		s32 WebOf(const Memory& m, u32 abilities)
		{
			const u32 from = m.Object(abilities + LIST), to = m.Object(abilities + LIST_END);
			if (!from || to < from || to - from > MOST_ABILITIES * 4)
				return 0;
			for (u32 at = from; at < to; at += 4)
			{
				const u32 web = m.Object(at);
				if (!web || m.Read(web + ID) != WEB_ID || m.Read(web + ID + 4) != WEB_ID_2)
					continue;
				const float least = m.Read<float>(web + WEB_LEAST);
				return Share(m.Read<float>(web + WEB_NOW) - least, m.Read<float>(web + WEB_MOST) - least);
			}
			return 0;
		}

		/// Which of the altimeter's cells from its top is lit, as the game rounds it.
		s32 CellOf(float height, float floor, float roof)
		{
			constexpr float CELLS = (128 + 32 - 14) / 6.0f;
			const float cell = (roof - height) / (roof - floor) * CELLS;
			return cell >= 0 ? s32(std::min(cell, SPIDER_2002_CELLS - 1.0f)) : 0;
		}

		/// Where the goal is from the way the camera looks, in tenths of a degree clockwise, or -1.
		s32 AngleTo(const Memory& m, u32 target, u32 position)
		{
			const u32 cameras = m.Object(CAMERAS), lens = cameras ? m.Object(cameras + 0x18) : 0, camera = lens ? m.Object(lens + 0x4c) : 0;
			const u32 matrix = camera ? m.Object(camera + 0x60) : 0;
			if (!matrix)
				return -1;
			const float x = m.Read<float>(target) - m.Read<float>(position), z = m.Read<float>(target + 8) - m.Read<float>(position + 8);
			const float right = x * m.Read<float>(matrix) + z * m.Read<float>(matrix + 8);
			const float ahead = x * m.Read<float>(matrix + 0x20) + z * m.Read<float>(matrix + 0x28);
			const float angle = std::atan2(right, ahead) * 1800 / std::numbers::pi_v<float>;
			return std::isfinite(angle) ? (s32(std::lround(angle)) + 3600) % 3600 : -1;
		}

		/// Whether the game has it on the screen, or would have without this.
		bool IsShown(const Memory& m, u32 part) { return m.Read(part + FLAGS) & SHOWN; }

		/// The foes that have a bar now, and those he looks after.
		template <typename What>
		void ForFoes(const Memory& m, u32 interface, const What& what)
		{
			u32 count = 0;
			ForParts(m, interface, [&](u32 part, u32 kind) {
				if ((kind == FOE_KIND || kind == FOE_SHIELD_KIND) && IsShown(m, part) && count < SPIDER_2002_FOES)
					what(part, kind, count++);
			});
		}

		/// Goes on with a number that stands for the pictures the page needs now, by their names.
		u32 AddPicture(const Memory& m, u32 scene, u32 part)
		{
			constexpr u32 LONGEST = 32;
			scene *= 31;
			if (const u32 picture = PictureOf(m, part))
			{
				for (u32 i = 0; i < LONGEST && m.Read<u8>(picture + NAME + i); i++)
					scene = scene * 31 + m.Read<u8>(picture + NAME + i);
			}
			return scene;
		}

		void ReadGoals(const Memory& m, u32 script, Frame& f, s32& parts, u32& scene)
		{
			// The bar's ends on the screen.
			constexpr float BAR_FROM = 0.371f, BAR_WIDE = 0.859375f - BAR_FROM;
			s32* out = &f[Points];
			out[SPIDER_2002_COUNT] = out[SPIDER_2002_CHASE] = -1;
			ForParts(m, script, [&](u32 part, u32 kind) {
				if (!IsShown(m, part))
					return;
				if (kind == TEXTS_KIND)
				{
					if (const u32 text = NumberOf(m, part); text && IsShown(m, text))
						out[SPIDER_2002_COUNT] = std::max(out[SPIDER_2002_COUNT], NumberIn(m, text));
				}
				else if (kind == PICTURE_KIND)
				{
					const Goal goal = GoalOf(m, part);
					if (goal.sign != Sign::None && goal.sign != Sign::Key && goal.sign != Sign::LitKey)
						scene = AddPicture(m, scene, part);
					if (goal.sign == Sign::Count)
						parts |= SPIDER_2002_HAS_COUNT;
					else if (goal.sign == Sign::Chaser)
						out[SPIDER_2002_CHASE] = Share(m.Read<float>(part + ACROSS) - BAR_FROM, BAR_WIDE);
					else if (goal.sign == Sign::Key || goal.sign == Sign::LitKey)
						out[SPIDER_2002_KEYS] |= (goal.sign == Sign::LitKey ? 0x11 : 1) << goal.key;
				}
			});
		}

		bool ReadSpiderMan2002(const Memory& m, Frame& f)
		{
			const auto [game, interface, script] = DisplayOf(m);
			if (!interface || m.Read(game + IS_ELSEWHERE) || !IsShown(m, interface))
				return false;
			const u32 hero = PartOf(m, interface, HERO, HERO_KIND), compass = PartOf(m, interface, COMPASS, COMPASS_KIND), altimeter = PartOf(m, interface, ALTIMETER, ALTIMETER_KIND);
			const u32 characters = m.Object(CHARACTERS), player = characters ? m.Object(characters + PLAYER) : 0;
			const u32 body = player ? m.Object(player + BODY) : 0, abilities = player ? m.Object(player + ABILITIES) : 0;
			if (!hero || !compass || !altimeter || !body || !abilities || !m.Object(player + LIFE))
				return false;

			s32* out = &f[Points];
			s32 parts = 0;
			if (IsShown(m, hero))
			{
				parts |= SPIDER_2002_HAS_HERO;
				if (const u32 dark = m.Object(hero + DARK_FACE); dark && IsShown(m, dark))
					parts |= SPIDER_2002_IS_DARK;
				out[SPIDER_2002_HEALTH] = LifeOf(m, player);
				out[SPIDER_2002_FLASH] = Share(m.Read<float>(hero + FLASH), 1);
				out[SPIDER_2002_WEB] = WebOf(m, abilities);
			}
			const u32 position = body + POSITION;
			if (IsShown(m, compass))
			{
				parts |= SPIDER_2002_HAS_COMPASS;
				out[SPIDER_2002_ANGLE] = AngleTo(m, compass + TARGET, position);
				// The dial that glows when he is there is one of the parts of its shell.
				const u32 shell = m.Object(compass + SHELL), form = shell ? m.Object(shell + 0x164) : 0, bits = form ? m.Object(form + BITS) : 0;
				if (const u32 glow = bits ? m.Object(bits + GLOW * 4) : 0; glow && !m.Read(glow + IS_OFF))
					parts |= SPIDER_2002_IS_THERE;
			}
			if (IsShown(m, altimeter))
			{
				const u32 place = m.Object(abilities + PLACE);
				const float floor = place ? m.Read<float>(place + FLOOR) : 0, roof = place ? m.Read<float>(place + ROOF) : 100;
				if (roof > floor)
				{
					parts |= SPIDER_2002_HAS_ALTIMETER;
					out[SPIDER_2002_CELL] = CellOf(m.Read<float>(position + 4), floor, roof);
					out[SPIDER_2002_GOAL_CELL] = CellOf(m.Read<float>(altimeter + TARGET_HEIGHT), floor, roof);
				}
			}
			if (const u32 clock = PartOf(m, script, CLOCK, CLOCK_KIND); clock && IsShown(m, clock))
			{
				parts |= SPIDER_2002_HAS_CLOCK;
				const auto digit = [&](u32 i) { return std::clamp(m.Read<s32>(clock + TIME + i * 4), 0, 9); };
				out[SPIDER_2002_TIME] = ((digit(0) * 6 + digit(1)) * 10 + digit(2)) * 10 + digit(3);
				if (const u32 first = m.Object(clock + DIGITS))
				{
					for (u32 i = 0; i < 3; i++)
						out[SPIDER_2002_TIME_COLOUR] = out[SPIDER_2002_TIME_COLOUR] << 8 | Share(m.Read<float>(first + COLOUR + i * 4), 1) * 255 / 1000;
				}
			}
			u32 scene = AddPicture(m, interface, m.Object(hero + FACE));
			ForFoes(m, interface, [&](u32 part, u32 kind, u32 i) {
				s32* foe = out + SPIDER_2002_FOES_FIRST + i * SPIDER_2002_FOE_VALUES;
				foe[SPIDER_2002_FOE_LOOK] = SPIDER_2002_FOE_SHOWN | (m.Read<s32>(part + SIDE) > 0 ? SPIDER_2002_FOE_LEFT : 0) | (kind == FOE_SHIELD_KIND ? SPIDER_2002_FOE_SHIELD : 0);
				foe[SPIDER_2002_FOE_HEALTH] = LifeOf(m, m.Object(part + FOE_LIFE));
				if (kind == FOE_SHIELD_KIND)
					foe[SPIDER_2002_FOE_EXTRA] = Share(m.Read<float>(part + SHIELD), m.Read<float>(part + SHIELD_MOST));
				scene = AddPicture(m, scene, m.Object(part + FOE_FACE));
			});
			ReadGoals(m, script, f, parts, scene);
			out[SPIDER_2002_PARTS] = parts;
			// The faces and signs are those of the level, and of the foes in it.
			f[Scene] = s32(scene << 1 & 0x7fffffff) | 1;
			return true;
		}

		// ---- The pictures ----

		/// Each picture has its data behind a head of its own, and then its palette.
		bool FindPicture(const Memory& m, u32 picture, Texture& texture)
		{
			const u32 data = picture ? m.Object(picture + DATA) : 0;
			if (!data || m.Read(picture + WIDTH) != u32(texture.width) || m.Read(picture + HEIGHT) != u32(texture.height))
				return false;
			texture.pixels = data + PIXELS;
			texture.palette = data + PIXELS + texture.width * texture.height * texture.depth / 8;
			return true;
		}

		/// One that a part of the interface keeps.
		template <u32 PART, u32 AT>
		bool FindOwn(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			const u32 interface = DisplayOf(m).interface, part = interface ? m.Object(interface + PART) : 0;
			return part && FindPicture(m, PictureOf(m, m.Object(part + AT)), texture);
		}

		/// The compass has its pictures some way after the altimeter's, which come with them.
		template <u32 AFTER>
		bool FindCompass(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			const u32 interface = DisplayOf(m).interface, altimeter = interface ? m.Object(interface + ALTIMETER) : 0;
			const u32 picture = altimeter ? PictureOf(m, m.Object(altimeter + 0x17c)) : 0;
			return picture && FindPicture(m, picture + AFTER, texture);
		}

		template <u32 AT, u32 INDEX>
		bool FindFoe(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			const u32 interface = DisplayOf(m).interface;
			u32 picture = 0;
			if (interface)
				ForFoes(m, interface, [&](u32 part, u32, u32 i) { picture = i == INDEX ? PictureOf(m, m.Object(part + AT)) : picture; });
			return FindPicture(m, picture, texture);
		}

		template <Sign SIGN>
		bool FindGoal(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			const u32 script = DisplayOf(m).script;
			u32 picture = 0;
			if (script)
				ForParts(m, script, [&](u32 part, u32 kind) {
					if (kind == PICTURE_KIND && IsShown(m, part) && GoalOf(m, part).sign == SIGN)
						picture = PictureOf(m, part);
				});
			return FindPicture(m, picture, texture);
		}

		template <u32 DIGIT>
		bool FindDigit(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			const u32 clock = PartOf(m, DisplayOf(m).script, CLOCK, CLOCK_KIND);
			return clock && FindPicture(m, PictureOf(m, m.Object(clock + DIGITS + DIGIT * 4)), texture);
		}

		constexpr Texture SPIDER_MAN_2002_TEXTURES[] = {
			{"frame", 256, 64, 8, Layout::Linear, 0, 0, 0x4dd24944, 0x48edc2e3, 0, FindOwn<HERO, FRAME>},
			{"foe frame", 256, 64, 8, Layout::Linear, 0, 0, 0xf085432f, 0xec0609cf, 0, FindFoe<FOE_FRAME, 0>},
			{"hero", 64, 64, 8, Layout::Linear, 0, 0, 0, 0, 0, FindOwn<HERO, FACE>},
			{"hero dark", 64, 64, 8, Layout::Linear, 0, 0, 0, 0, 0, FindOwn<HERO, DARK_FACE>},
			{"foe 0", 64, 64, 8, Layout::Linear, 0, 0, 0, 0, 0, FindFoe<FOE_FACE, 0>},
			{"foe 1", 64, 64, 8, Layout::Linear, 0, 0, 0, 0, 0, FindFoe<FOE_FACE, 1>},
			{"foe 2", 64, 64, 8, Layout::Linear, 0, 0, 0, 0, 0, FindFoe<FOE_FACE, 2>},
			{"count", 64, 64, 8, Layout::Linear, 0, 0, 0, 0, 0, FindGoal<Sign::Count>},
			{"chased", 128, 128, 8, Layout::Linear, 0, 0, 0, 0, 0, FindGoal<Sign::Chased>},
			{"chase", 256, 32, 4, Layout::Linear, 0, 0, 0x7eb5a0cd, 0x8d405de7, 0, FindGoal<Sign::Bar>},
			{"chaser", 64, 64, 4, Layout::Linear, 0, 0, 0, 0, 0, FindGoal<Sign::Chaser>},
			{"ring", 128, 128, 4, Layout::Linear, 0, 0, 0x340e63d8, 0x39648749, 0, FindCompass<0x18f0>},
			{"bubble", 128, 128, 8, Layout::Linear, 0, 0, 0x9d54a179, 0x4d7c3179, 0, FindCompass<0x1b60>},
			{"arrow", 128, 128, 4, Layout::Linear, 0, 0, 0x34ef231e, 0x1f9877c0, 0, FindCompass<0x1dd0>},
			{"glow", 64, 64, 4, Layout::Linear, 0, 0, 0x79b9de59, 0xca3af22b, 0, FindCompass<0x2120>},
			{"altimeter", 64, 128, 4, Layout::Linear, 0, 0, 0xcfc2b1c8, 0xf0f63179, 0, FindOwn<ALTIMETER, 0x17c>},
			{"altimeter low", 64, 32, 4, Layout::Linear, 0, 0, 0xb1f73bd2, 0x444b0a65, 0, FindOwn<ALTIMETER, 0x180>},
			{"0", 64, 64, 4, Layout::Linear, 0, 0, 0x039097cd, 0x38e88430, 0, FindDigit<0>},
			{"1", 64, 64, 4, Layout::Linear, 0, 0, 0x0f3faedf, 0x3968b665, 0, FindDigit<1>},
			{"2", 64, 64, 4, Layout::Linear, 0, 0, 0x4eb6452f, 0x123814ac, 0, FindDigit<2>},
			{"3", 64, 64, 4, Layout::Linear, 0, 0, 0x401d1885, 0xe28f85df, 0, FindDigit<3>},
			{"4", 64, 64, 4, Layout::Linear, 0, 0, 0xdce00f79, 0x56c28aa7, 0, FindDigit<4>},
			{"5", 64, 64, 4, Layout::Linear, 0, 0, 0x142cf1f3, 0x400071cd, 0, FindDigit<5>},
			{"6", 64, 64, 4, Layout::Linear, 0, 0, 0x7529b9de, 0x9baf84cb, 0, FindDigit<6>},
			{"7", 64, 64, 4, Layout::Linear, 0, 0, 0x95c69d7e, 0x0ce1920c, 0, FindDigit<7>},
			{"8", 64, 64, 4, Layout::Linear, 0, 0, 0x13fb9926, 0x54d635ce, 0, FindDigit<8>},
			{"9", 64, 64, 4, Layout::Linear, 0, 0, 0x72b8e466, 0x03ee4dbd, 0, FindDigit<9>},
		};
	} // namespace

	constexpr Panel SpiderMan2002Panel = {
		.read = ReadSpiderMan2002,
		.memory = SPIDER_MAN_2002_TEXTURES,
		.switches = SpiderMan2002Switches,
	};
} // namespace GamePanels

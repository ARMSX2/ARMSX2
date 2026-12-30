// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Champions of Norrath, the US and European discs.

#include "GamePanels/ChampionsOfNorrathFrame.h"
#include "GamePanels/Snowblind.h"

#include <algorithm>
#include <bit>

namespace GamePanels
{
	using namespace Snowblind;

	namespace
	{
		struct Program
		{
			Engine engine;
			const char* font;
			u32 world, camera, area; // the area's short name
			u32 no_picture, shop, loading; // menu and loading flags
			u32 no_gauges, scene, loading_screen, online; // bytes
			u32 player, players;
			u32 controls, button_bits; // which button casts each skill and the bits of all buttons
			u32 needed, potions; // experience at each level, and names of mana and health potions
			u32 prefixes, suffixes, language; // English (0) puts these words before and after the name
			u32 map_origin, map_width, map_height, map_cells;
			u32 signs, sign_count;
			u32 models, picture_names, picture_list;
			u32 left, windows; // player's gauges and the map's two windows
			float window_height;
		};

		constexpr Program US = {
			.engine = {0x6cb280, 0x483f8c, Listing::Pointers, 0x6d8fa0, 0x2000}, .font = "font.lmp",
			.world = 0x4844a0, .camera = 0x484f50, .area = 0x37f988,
			.no_picture = 0x483f18, .shop = 0x483f2c, .loading = 0x486680,
			.no_gauges = 0x484af8, .scene = 0x484318, .loading_screen = 0x4866cc, .online = 0x483829,
			.player = 0x408600, .players = 0x484538, .controls = 0x42e338, .button_bits = 0x46a9c8,
			.needed = 0x34b570, .potions = 0x422b48, .prefixes = 0x331e60, .suffixes = 0x332770, .language = 0x4844b4,
			.map_origin = 0x483e80, .map_width = 0x483ec0, .map_height = 0x483ec4, .map_cells = 0x3347c0,
			.signs = 0x6023c8, .sign_count = 0x4868b8, .models = 0x31f544, .picture_names = 0x483210, .picture_list = 0x486800,
			.left = 0x46a640, .windows = 0x46ccf0, .window_height = 224,
		};
		constexpr Program EUROPE = {
			.engine = {0x6de180, 0x35f22c, Listing::Pointers, 0x6ebea0, 0x2000}, .font = "pfont.lmp",
			.world = 0x392f44, .camera = 0x43f098, .area = 0x392f98,
			.no_picture = 0x35e840, .shop = 0x35e854, .loading = 0x459db8,
			.no_gauges = 0x43b9c0, .scene = 0x392e58, .loading_screen = 0x459e00, .online = 0x3460c1,
			.player = 0x41bc78, .players = 0x41bc68, .controls = 0x4431a0, .button_bits = 0x481748,
			.needed = 0x35e8a0, .potions = 0x436200, .prefixes = 0x345000, .suffixes = 0x345910, .language = 0x392f58,
			.map_origin = 0x347a58, .map_width = 0x347a8c, .map_height = 0x347a90, .map_cells = 0x347aa0,
			.signs = 0x615218, .sign_count = 0x615758, .models = 0x3326e4, .picture_names = 0x332610, .picture_list = 0x4f4e00,
			.left = 0x481170, .windows = 0x485040, .window_height = 256,
		};
		constexpr Program SPAIN = {
			.engine = {0x6e0080, 0x35fd2c, Listing::Pointers, 0x6edda0, 0x2000}, .font = "pfont.lmp",
			.world = 0x393a44, .camera = 0x440570, .area = 0x393a98,
			.no_picture = 0x35f340, .shop = 0x35f354, .loading = 0x45b3b8,
			.no_gauges = 0x43c4c0, .scene = 0x393958, .loading_screen = 0x45b400, .online = 0x346bc1,
			.player = 0x41c778, .players = 0x41c768, .controls = 0x444678, .button_bits = 0x482cc0,
			.needed = 0x35f3a0, .potions = 0x436d00, .prefixes = 0x345b00, .suffixes = 0x346410, .language = 0x393a58,
			.map_origin = 0x348558, .map_width = 0x34858c, .map_height = 0x348590, .map_cells = 0x3485a0,
			.signs = 0x617118, .sign_count = 0x617658, .models = 0x3331e4, .picture_names = 0x333110, .picture_list = 0x4f6d00,
			.left = 0x4827c0, .windows = 0x486f38, .window_height = 256,
		};

		constexpr u32 AREA_NAME = 16;
		constexpr u32 CAMERA_KIND = 0x34, CAMERA_TURN = 0x68; // it follows the player when its kind is 1

		// ---- The player ----

		constexpr u32 NAME_SIZE = 16;
		constexpr u32 LEVEL_BEFORE = 0x58, LEVEL = 0x59; // bytes: the first stays behind until the player has chosen what to learn
		constexpr u32 EXPERIENCE = 0x5c, HEALTH = 0xac, MAGIC = 0xc4, GOLD = 0xe8, WEIGHT = 0x134;
		constexpr u32 QUESTS = 0x4568, QUEST_SIZE = 0x40, QUEST_TEXT = 0x20, QUEST_COUNT = 0x5568, QUESTS_MOST = 64;
		constexpr u32 FIGURE = 0x5570, WORN = 0x5588; // pointers to what he wears: one for each of these places
		constexpr u32 RIGHT_HAND = 0, LEFT_HAND = 1, BOTH_HANDS = 2, SHIELD = 3, QUIVER = 8;
		constexpr u32 SKILLS = 0x55d8, SKILL_SIZE = 0x68, SKILL_NUMBER = 0x20, SKILL_BUTTONS = 0x5c1c;

		/// He carries three lists of things, and the last one has the potions.
		constexpr u32 THINGS = 0x148, LIST_SIZE = 0x1208, LIST_COUNT = 0x1200, THINGS_MOST = 64;
		constexpr u32 THING_SIZE = 0x48, THING_COUNT = 4, THING_STATE = 8, THING_PREFIX = 0x20, THING_SUFFIX = 0x21;
		constexpr u64 ONE_LOOK = u64(1) << 34; // of its state, for a weapon with one picture only
		constexpr u32 POTION_LIST = 2;

		/// A thing starts with a pointer to what is the same for all of its kind, which starts with a pointer to its name.
		constexpr u32 KIND_GROUP = 0x1d, KIND_FORM = 0x1e, KIND_PICTURE = 0x30, KIND_MODEL = 0x34, GROUP_WEAPONS = 0, FORM_BOW = 4;

		constexpr u32 FIGURE_PLACE = 0x10, FIGURE_TURN = 0x38, FIGURE_DEAD = 0x530;

		constexpr s32 LEVELS_MOST = 100, NO_LEVEL = 99999999; // what stands behind the last one

		constexpr u32 POTION_KINDS = 9; // pointers to the names of those for mana and then of those for health

		/// What a thing is called before and behind its name, by number.
		constexpr u32 PREFIX_SIZE = 40, SUFFIX_SIZE = 20, NOTHING = 0xff;

		// ---- The map ----

		/// The map is made of cells, and a cell is a part of the area's own picture of 32 by 16 such parts, turned or mirrored. The
		/// highest four bits say how far it is uncovered.
		constexpr s32 MAP_MOST = 216; // cells to a side, and from one row to the next
		constexpr float CELL = 120; // of the world's own unit
		constexpr u32 MAP_PICTURE = 0x6c;
		constexpr int CELL_PIXELS = 10;
		constexpr u32 COLUMN = 0x1f, MIRRORED = 0x20, UPSIDE_DOWN = 0x40, TURNED = 0x80; // in the first byte of a cell
		constexpr u32 ROW = 0xf; // in the second one

		constexpr u32 SIGN_SIZE = 28;
		constexpr const char* SIGN_PICTURES[] = {"crystal.tex", "portal.tex", "flatup.tex", "flatdown.tex", "flatleft.tex", "flatrght.tex",
			"laddup.tex", "ladddown.tex"};

		// ---- The disc ----

		/// The pictures of things are in one file on the disc, and its list is in memory: for each name the numbers there are of it,
		/// and where in the file each one is.
		constexpr u32 MODEL_SIZE = 16; // the names that most things take their picture's from, by number
		constexpr u32 PICTURE_NAME_SIZE = 12, PICTURE_SIZE = 10;
		constexpr u32 SECTORS_MOST = 0x7fff;

		/// The name of a thing, which is all of it up to a sign that starts a list of what it can do.
		std::string_view ThingName(const Memory& m, u32 thing)
		{
			const u32 kind = m.Object(thing);
			const std::string_view name = kind ? NameAt(m, m.Read(kind), 64) : std::string_view{};
			return name.substr(0, name.find('+'));
		}

		/// What he wears at one of the places, or 0.
		u32 Worn(const Program& p, const Memory& m, u32 place)
		{
			const u32 thing = m.Read(p.player + WORN + place * 4), at = thing - (p.player + THINGS);
			return thing > p.player && at < 3 * LIST_SIZE && at % LIST_SIZE < LIST_COUNT && !(at % LIST_SIZE % THING_SIZE) ? thing : 0;
		}

		u32 InRightHand(const Program& p, const Memory& m)
		{
			const u32 weapon = Worn(p, m, RIGHT_HAND);
			return weapon ? weapon : Worn(p, m, BOTH_HANDS);
		}

		/// What he has in the other hand, a weapon or a shield.
		u32 InLeftHand(const Program& p, const Memory& m)
		{
			const u32 weapon = Worn(p, m, LEFT_HAND);
			return weapon ? weapon : Worn(p, m, SHIELD);
		}

		/// What the numbers of a weapon's pictures end with: the game has them in the colours of what it is made of.
		u32 LookOf(const Program& p, const Memory& m, u32 thing, u32 kind)
		{
			constexpr u32 PREFIX_LOOK = 6, PREFIX_BOW_LOOK = 8, LOOKS = 18, BOW_COLOURED = 0x800000;
			const u32 prefix = p.prefixes + m.Read<u8>(thing + THING_PREFIX) * PREFIX_SIZE;
			const bool plain = m.Read<u8>(thing + THING_PREFIX) == NOTHING;
			s32 look = 1;
			if (NameAt(m, m.Read(kind), 64).find('+') != std::string_view::npos)
				look = (m.Read<s16>(kind + 0xe) + m.Read<s16>(kind + 0x10)) % static_cast<s32>(LOOKS);
			else if (!plain && m.Read(thing + THING_STATE) & BOW_COLOURED)
				look = m.Read<s8>(prefix + PREFIX_BOW_LOOK);
			else if (!plain && m.Read<u8>(kind + KIND_FORM) != FORM_BOW)
				look = m.Read<s8>(prefix + PREFIX_LOOK);
			return look > 0 ? look : 1;
		}

		/// Where the picture of a weapon or a shield is in the file of them, in sectors, or 0. The first one there is an amulet's.
		u32 PictureOf(const Program& p, const Memory& m, u32 thing)
		{
			const u32 kind = thing ? m.Object(thing) : 0, list = m.Object(p.picture_list);
			if (!kind || !list)
				return 0;
			const u32 own = m.Read(kind + KIND_PICTURE);
			std::string_view name = NameAt(m, own ? own : m.Read(p.models + m.Read<u16>(kind + KIND_MODEL) * MODEL_SIZE), 64);
			name = name.substr(0, name.find('.'));
			size_t letters = name.size();
			while (letters && name[letters - 1] >= '0' && name[letters - 1] <= '9')
				letters--;
			u32 number = 0;
			for (const char digit : name.substr(letters, 4))
				number = number * 10 + (digit - '0');
			const u64 state = m.Read<u64>(thing + THING_STATE);
			if (m.Read<u8>(kind + KIND_GROUP) == GROUP_WEAPONS && !(state & ONE_LOOK))
			{
				const u32 look = LookOf(p, m, thing, kind);
				number = ((state >> 11 & 0x1f) + 1) * (look < 10 ? 10 : 100) + look;
			}
			const std::string_view word = name.substr(0, letters);
			u32 first = 0, end = std::min(m.Read(p.picture_names), 1024u);
			while (first < end)
			{
				const u32 middle = (first + end) / 2, entry = list + middle * PICTURE_NAME_SIZE;
				const std::string_view here = NameAt(m, m.Read(entry + 4), 64);
				if (here < word)
					first = middle + 1;
				else if (here != word)
					end = middle;
				else
				{
					const u32 pictures = m.Read(entry), count = std::min(m.Read(entry + 8), 512u);
					for (u32 i = 0; pictures < MEMORY_SIZE && i < count; i++)
					{
						if (m.Read<u16>(pictures + i * PICTURE_SIZE) == number)
							return std::min<u32>(m.Read<u16>(pictures + i * PICTURE_SIZE + 2), SECTORS_MOST);
					}
					return 0;
				}
			}
			return 0;
		}

		struct Map
		{
			s32 width, height; // in cells
			float east, north; // the cell at the middle of the world
		};

		bool FindMap(const Program& p, const Memory& m, Map& map)
		{
			map = {m.Read<s32>(p.map_width), m.Read<s32>(p.map_height), m.Read<float>(p.map_origin), m.Read<float>(p.map_origin + 4)};
			const u32 world = m.Object(p.world);
			return world && m.Object(world + MAP_PICTURE) && map.width > 0 && map.width <= MAP_MOST && map.height > 0 &&
			       map.height <= MAP_MOST && Between(map.east, -MAP_MOST, MAP_MOST) && Between(map.north, -MAP_MOST, MAP_MOST);
		}

		u32 Cell(const Program& p, s32 x, s32 y) { return p.map_cells + (y * MAP_MOST + x) * 2; }

		void ReadMap(const Program& p, const Memory& m, u32 figure, Frame& f)
		{
			ChampionsOfNorrathFrame panel{f};
			Map map;
			const float x = m.Read<float>(figure + FIGURE_PLACE), y = m.Read<float>(figure + FIGURE_PLACE + 4);
			constexpr float far = MAP_MOST * CELL;
			if (!FindMap(p, m, map) || !Between(x, -far, far) || !Between(y, -far, far))
				return;
			const auto place = [](float at, float middle, s32 most) { return std::clamp(at / CELL + middle, 0.0f, float(most)); };
			panel.east() = static_cast<s32>(place(x, map.east, map.width) * SNOW_CELL);
			panel.north() = static_cast<s32>(place(y, map.north, map.height) * SNOW_CELL);
			// He turns counter-clockwise from the east, and the camera clockwise from the north.
			panel.facing() = (90 - m.Read<u16>(figure + FIGURE_TURN) * 360 / 0x10000 + 360) % 360;
			panel.view() = m.Read<u16>(m.Object(p.camera) + CAMERA_TURN) * 360 / 0x10000;

			// Every fourth row is enough to notice a change, as he sees far more than that at once.
			u64 sum = 0;
			for (s32 row = 0; row < map.height; row += 4)
			{
				u64 line = 0; // four sums side by side
				const u32 at = Cell(p, 0, row);
				for (s32 i = 0; i < (map.width + 3) / 4; i++)
					line += m.Read<u64>(at + i * 8) >> 12 & 0x000f000f000f000full;
				sum += (line & 0xffff) + (line >> 16 & 0xffff) + (line >> 32 & 0xffff) + (line >> 48);
			}
			panel.uncovered() = static_cast<s32>(sum) + 1;

			const u32 signs = std::min(m.Read(p.sign_count), 64u);
			u32 pictures[std::size(SIGN_PICTURES)] = {};
			for (u32 i = 0; i < signs && panel.nearby() < ChampionsOfNorrathFrame::MARKS; i++)
			{
				const u32 sign = p.signs + i * SIGN_SIZE, picture = m.Read(sign + 8);
				const float east = m.Read<float>(sign) / CELL + map.east, north = m.Read<float>(sign + 4) / CELL + map.north;
				if (!Between(east, 0, map.width - 1) || !Between(north, 0, map.height - 1) || !picture)
					continue;
				// The game shows a sign as strongly as the cell it is on.
				const u32 seen = m.Read<u8>(Cell(p, static_cast<s32>(east), static_cast<s32>(north)) + 1) >> 4;
				if (!seen)
					continue;
				for (u32 kind = 0; kind < std::size(SIGN_PICTURES); kind++)
				{
					if (!pictures[kind])
						pictures[kind] = Find(m, p.engine, "mapicons.lmp", SIGN_PICTURES[kind]);
					if (pictures[kind] != picture)
						continue;
					const u32 index = panel.nearby()++;
					panel.setKind(index, kind);
					panel.setClear(index, seen);
					panel.setMarkEast(index, static_cast<u32>(east * 16));
					panel.setMarkNorth(index, static_cast<u32>(north * 16));
					break;
				}
			}
		}

		template <const Program& p>
		bool ReadNorrath(const Memory& m, Frame& f)
		{
			ChampionsOfNorrathFrame panel{f};
			const auto set = [&m](u32 address) { return m.Read<u8>(address) != 0; };
			if (m.Read(p.no_picture) || m.Read(p.shop) || m.Read(p.loading) || set(p.no_gauges) || set(p.scene) || set(p.loading_screen) || set(p.online))
				return false;
			// Two and more share one screen, and there is no room for all of them here.
			const u32 figure = m.Object(p.player + FIGURE), camera = m.Object(p.camera);
			if (m.Read(p.players) != 1 || !m.Object(p.world) || !figure || !camera || m.Read(camera + CAMERA_KIND) != 1 || m.Read(figure + FIGURE_DEAD))
				return false;

			const float health = m.Read<float>(p.player + HEALTH), healthy = m.Read<float>(p.player + HEALTH + 4);
			const float magic = m.Read<float>(p.player + MAGIC), magical = m.Read<float>(p.player + MAGIC + 4);
			const float weight = m.Read<float>(p.player + WEIGHT), strength = m.Read<float>(p.player + WEIGHT + 4);
			const s32 before = m.Read<s8>(p.player + LEVEL_BEFORE), level = m.Read<s8>(p.player + LEVEL);
			constexpr float most = 99999;
			if (!Between(health, 0, most) || !Between(healthy, 1, most) || !Between(magic, 0, most) || !Between(magical, 0, most) ||
				!Between(weight, 0, most) || !Between(strength, 0, most) || before < 1 || level < before || level > LEVELS_MOST)
				return false;
			panel.health() = static_cast<s32>(health);
			panel.capacity() = static_cast<s32>(healthy);
			panel.magic() = static_cast<s32>(magic);
			panel.magicCap() = static_cast<s32>(magical);
			panel.burden() = static_cast<s32>(std::lround(weight * 10));
			panel.burdenCap() = static_cast<s32>(strength);
			panel.level() = level;
			panel.learning() = level > before;
			const s32 from = m.Read<s32>(p.needed + (before - 1) * 4), to = m.Read<s32>(p.needed + before * 4);
			if (to > from && to != NO_LEVEL)
			{
				panel.experienceCap() = to - from;
				panel.experience() = std::clamp(m.Read<s32>(p.player + EXPERIENCE) - from, 0, to - from);
			}
			panel.money() = std::max(m.Read<s32>(p.player + GOLD), 0);

			const u32 potions = p.player + THINGS + POTION_LIST * LIST_SIZE;
			for (u32 i = 0; i < std::min(m.Read(potions + LIST_COUNT), THINGS_MOST); i++)
			{
				const u32 kind = m.Object(potions + i * THING_SIZE), name = kind ? m.Read(kind) : 0;
				for (u32 potion = 0; potion < 2 * POTION_KINDS && name; potion++)
				{
					if (NameAt(m, m.Read(p.potions + potion * 4), 64) != NameAt(m, name, 64))
						continue;
					(potion < POTION_KINDS ? panel.manaPotions() : panel.healthPotions()) += m.Read<u16>(potions + i * THING_SIZE + THING_COUNT);
					break;
				}
			}
			const u32 quiver = Worn(p, m, QUIVER);
			panel.reserve() = quiver ? m.Read<u16>(quiver + THING_COUNT) : -1;

			for (u32 i = 0; i < SNOW_SKILLS; i++)
			{
				const s32 skill = m.Read<s16>(p.player + SKILLS + i * SKILL_SIZE + SKILL_NUMBER);
				if (skill > 0 && skill < static_cast<s32>(SNOW_SKILL_KINDS))
					panel.setSkill(i, skill);
			}
			for (u32 i = 0; i < 2; i++)
			{
				const s32 place = std::clamp<s32>(m.Read<s8>(p.player + SKILL_BUTTONS + i), -1, SNOW_SKILLS - 1) + 1;
				u32 button = 0;
				while (button < SNOW_BUTTON_KINDS && m.Read(p.button_bits + button * 4) != m.Read(p.controls + i * 4))
					button++;
				panel.setControls(2 * i, place);
				panel.setControls(2 * i + 1, button);
			}

			const u32 weapon = InRightHand(p, m), other = InLeftHand(p, m);
			panel.scene() = static_cast<s32>(PictureOf(p, m, weapon) << 15 | PictureOf(p, m, other));

			// A number for the area, and one for everything that the page has in words.
			const auto sum = [&m](u32 address, u32 size, u32 seed) { return Sum(m.bytes.subspan(address, size), seed); };
			panel.area() = static_cast<s32>(Sum(m.bytes.subspan(p.area, NameAt(m, p.area, AREA_NAME).size())));
			panel.quests() = static_cast<s32>(std::min(m.Read(p.player + QUEST_COUNT), QUESTS_MOST));
			u32 words = sum(p.player, NAME_SIZE, static_cast<u32>(panel.area()));
			for (const u32 thing : {weapon, other})
				words = sum(thing ? thing : p.player, thing ? THING_SUFFIX + 1 : 1, words);
			panel.wordCount() = static_cast<s32>(sum(p.player + QUESTS, panel.quests() * QUEST_SIZE, words));
			ReadMap(p, m, figure, f);
			return true;
		}

		/// The place of the first player's gauges across the screen, which nothing else is drawn by, and the size of the window that
		/// the map is seen through, in the middle of the screen and in its corner. A window without a size is what the game itself
		/// has when the player turns the map off. The map is uncovered all the same.
		template <const Program& p>
		std::vector<Switch> NorrathSwitches(const Memory& m)
		{
			constexpr u32 GAUGES = Bit(Item::Health) | Bit(Item::Magic) | Bit(Item::Rank);
			constexpr auto window = [](u32 number, float size) {
				return Switch{Bit(Item::Map), p.windows + number * 4, ~0u, 0, std::bit_cast<u32>(size)};
			};
			constexpr Switch WORDS[] = {{GAUGES, p.left, ~0u, 1000, 12}, window(0, 320), window(1, p.window_height), window(2, 120), window(3, 100)};
			return FixedSwitches(m, WORDS);
		}

		// ---- Pictures ----

		constexpr FilePicture PICTURES[] = {
			{"frame", "hud.lmp", "hud_statusbar00.tex"},
			{"red", "hud.lmp", "bar_red00.tex"},
			{"green", "hud.lmp", "bar_green00.tex"},
			{"blue", "hud.lmp", "bar_blue00.tex"},
			{"book", "hud.lmp", "spellbook.tex"},
			{"plate", "hud.lmp", "menulong.tex"},
			{"gold", "hud.lmp", "gold03.tex"},
			{"health", "icons.lmp", "counthealth.tex"},
			{"mana", "icons.lmp", "countmana.tex"},
			{"arrows", "icons.lmp", "countarrows.tex"},
			{"levelup", "icons.lmp", "levelup.tex"},
			{"leather", "interfac.lmp", "tilecenter.tex"},
			{"corner", "interfac.lmp", "tiletopleft.tex"},
			{"edge", "interfac.lmp", "tiletop.tex"},
			{"side", "interfac.lmp", "tileleft.tex"},
			{"crystal", "mapicons.lmp", "crystal.tex", false},
			{"portal", "mapicons.lmp", "portal.tex", false},
			{"stairs", "mapicons.lmp", "flatup.tex", false},
			{"ladder", "mapicons.lmp", "laddup.tex", false},
		};
		template <const Program& p>
		constexpr Drawing DISPLAY{
			[](Bytes memory, Buffer& data) { return GatherPictures(Memory{memory}, p.engine, PICTURES, data); },
			[](Bytes data, const Publish& publish) { return DrawPictures(data, PICTURES, publish); },
		};

		template <const Program& p>
		constexpr Drawing LETTERS{
			[](Bytes memory, Buffer& data) {
				const Memory m{memory};
				return GatherLetters(m, Find(m, p.engine, p.font, "gamefonta.fnt"), data);
			},
			DrawLetters,
		};

		/// The icon of each skill, by the skill's number. The game has a plain one for a skill that nobody casts.
		constexpr const char* SKILL_ICONS[SNOW_SKILL_KINDS] = {
			"blank",
			"wizardbeam",
			"blank",
			"blank",
			"diseasebolt",
			"diseaseshield",
			"diseasetrail",
			"firestorm",
			"fireflares",
			"blank",
			"blessed",
			"raiseskeleton",
			"lightningweapons",
			"heatweapons",
			"coldweapons",
			"undeadshield",
			"holybolt",
			"hammerofwrath",
			"coneoffire",
			"blank",
			"blindinglight",
			"repulseundead",
			"dismissundead",
			"shockoffrost",
			"blank",
			"blank",
			"blank",
			"blank",
			"blank",
			"blank",
			"blank",
			"root",
			"root",
			"criticalhit",
			"bash",
			"charge",
			"engulfingdarkness",
			"shock",
			"groundpound",
			"convertenemy",
			"convertundead",
			"cycloneattack",
			"harmtouch",
			"heatarrow",
			"coldarrow",
			"poisonarrow",
			"multishot",
			"explodingarrow",
			"blank",
			"bash",
			"minorhealing",
			"ancestralcall",
			"root",
			"criticalhit",
			"holyshield",
			"healing",
			"coneoffrost",
			"shockoffire",
			"froststorm",
			"lifetap",
			"blank",
			"blank",
		};

		template <const Program& p>
		bool GatherSkills(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			data.clear();
			bool any = false;
			for (const char* icon : SKILL_ICONS)
			{
				const u32 at = Find(m, p.engine, "icons.lmp", std::string("ic") + icon + ".tex");
				CopyPicture(m, at, data);
				any |= at != 0;
			}
			return any;
		}

		/// All of them in one picture, SNOW_SKILL_COLUMNS in a row.
		bool DrawSkills(Bytes data, const Publish& publish)
		{
			constexpr int SIZE = 32, ROWS = (SNOW_SKILL_KINDS + SNOW_SKILL_COLUMNS - 1) / SNOW_SKILL_COLUMNS;
			Image all(SIZE * SNOW_SKILL_COLUMNS, SIZE * ROWS);
			for (int i = 0; i < static_cast<int>(SNOW_SKILL_KINDS); i++)
			{
				const Image icon = Woven(TakePicture(data));
				if (!icon.width)
					return false;
				all.Paste(icon, 0, 0, SIZE, SIZE, i % SNOW_SKILL_COLUMNS * SIZE, i / SNOW_SKILL_COLUMNS * SIZE);
			}
			return publish("skills", all.width, all.height, -1, all.pixels);
		}
		template <const Program& p>
		constexpr Drawing SKILL_LIST{GatherSkills<p>, DrawSkills};

		template <const Program& p>
		bool GatherMap(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			Map map;
			if (!FindMap(p, m, map))
				return false;
			const u32 area = Sum(m.bytes.subspan(p.area, NameAt(m, p.area, AREA_NAME).size()));
			data.resize(sizeof(map) + sizeof(area) + size_t(map.width) * map.height * 2);
			std::memcpy(data.data(), &map, sizeof(map));
			std::memcpy(data.data() + sizeof(map), &area, sizeof(area));
			for (s32 row = 0; row < map.height; row++)
				std::memcpy(data.data() + sizeof(map) + sizeof(area) + size_t(row) * map.width * 2, memory.data() + Cell(p, 0, row), size_t(map.width) * 2);
			CopyPicture(m, m.Object(m.Object(p.world) + MAP_PICTURE), data);
			return true;
		}

		/// Makes a picture of the part of the map that he has uncovered, north up, with that part in steps of so many cells.
		bool DrawMap(Bytes data, const Publish& publish)
		{
			constexpr s32 STEP = 8, LEAST = 32, LARGE = 110;
			constexpr u32 STRENGTH = 6; // the game shows it as thin as a haze over its picture
			Map map;
			u32 area;
			std::memcpy(&map, data.data(), sizeof(map));
			std::memcpy(&area, data.data() + sizeof(map), sizeof(area));
			const Bytes cells = data.subspan(sizeof(map) + sizeof(area), size_t(map.width) * map.height * 2);
			data = data.subspan(sizeof(map) + sizeof(area) + cells.size());
			const Image parts = TakePicture(data);
			if (!parts.width)
				return false;
			const auto seen = [&](s32 x, s32 y) {
				return x < 0 || y < 0 || x >= map.width || y >= map.height ? 0 : cells[(size_t(y) * map.width + x) * 2 + 1] >> 4;
			};
			s32 west = map.width, east = 0, south = map.height, north = 0;
			for (s32 y = 0; y < map.height; y++)
			{
				for (s32 x = 0; x < map.width; x++)
				{
					if (!seen(x, y))
						continue;
					west = std::min(west, x);
					east = std::max(east, x + 1);
					south = std::min(south, y);
					north = std::max(north, y + 1);
				}
			}
			if (east <= west)
				west = 0, east = map.width, south = 0, north = map.height;
			const auto widen = [](s32& low, s32& high) {
				const s32 more = std::max(0, LEAST - (high - low));
				low = (low - more / 2 + STEP * 64) / STEP * STEP - STEP * 64;
				high = (high + more / 2 + STEP - 1 + STEP * 64) / STEP * STEP - STEP * 64;
			};
			widen(west, east);
			widen(south, north);
			const s32 columns = east - west, rows = north - south;
			// A large map in half the size, so that it does not need more than the page can show.
			const int skip = std::max(columns, rows) > LARGE ? 2 : 1, side = CELL_PIXELS / skip;
			Image picture(columns * side, rows * side);
			for (s32 row = 0; row < rows; row++)
			{
				for (s32 column = 0; column < columns; column++)
				{
					const s32 x = west + column, y = south + row;
					if (x < 0 || y < 0 || x >= map.width || y >= map.height)
						continue;
					const u8* cell = cells.data() + (size_t(y) * map.width + x) * 2;
					const int left = (cell[0] & COLUMN) * CELL_PIXELS, top = (cell[1] & ROW) * CELL_PIXELS;
					for (int v = 0; v < side; v++)
					{
						for (int u = 0; u < side; u++)
						{
							int px = u * skip, py = v * skip;
							if (cell[0] & MIRRORED)
								px = CELL_PIXELS - 1 - px;
							if (cell[0] & UPSIDE_DOWN)
								py = CELL_PIXELS - 1 - py;
							if (cell[0] & TURNED)
								std::swap(px, py);
							if (left + px >= parts.width || top + py >= parts.height)
								continue;
							// Between the middles of four cells, so that the edge of what he knows has no steps.
							const int across = 2 * u + 1 - side, down = 2 * v + 1 - side;
							const int nx = across < 0 ? -1 : 1, ny = down < 0 ? -1 : 1, wx = std::abs(across), wy = std::abs(down);
							const u32 light = (seen(x, y) * (2 * side - wx) + seen(x + nx, y) * wx) * (2 * side - wy) +
							                  (seen(x, y + ny) * (2 * side - wx) + seen(x + nx, y + ny) * wx) * wy;
							const u32 pixel = parts.pixels[size_t(top + py) * parts.width + left + px];
							const u32 alpha = std::min(255u, (pixel >> 24) * STRENGTH) * light / (4u * side * side * 15);
							// The first row is the southern one.
							picture.pixels[size_t(picture.height - 1 - (row * side + v)) * picture.width + column * side + u] = alpha << 24 | (pixel & 0xffffff);
						}
					}
				}
			}
			return publish("map", picture.width, picture.height, -1, picture.pixels) && PublishNumbers(publish, "map at",
																							std::vector<MapPlace>{{area, west * SNOW_CELL, south * SNOW_CELL, columns * SNOW_CELL, rows * SNOW_CELL}});
		}
		template <const Program& p>
		constexpr Drawing MAP{GatherMap<p>, DrawMap};

		/// The rows of the picture "words": his name, the area, what he has in his hands, and two for each quest, the last one first.
		template <const Program& p>
		bool GatherWords(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			if (!m.Object(p.world))
				return false;
			std::vector<Line> lines(SNOW_LINES);
			const auto write = [&](u32 line, std::string_view text) { text.copy(lines[line].text, sizeof(lines[line].text) - 1); };
			write(0, NameAt(m, p.player, NAME_SIZE));
			write(1, AreaText(m, p.engine, NameAt(m, p.area, AREA_NAME)));
			const auto thing = [&m](u32 at) {
				std::string name = at ? Text(m, p.engine, std::string(ThingName(m, at)) + "_name") : std::string();
				if (name.empty() || m.Read<u8>(p.language))
					return name;
				const u32 before = m.Read<u8>(at + THING_PREFIX), behind = m.Read<u8>(at + THING_SUFFIX);
				const std::string first = before == NOTHING ? "" : Text(m, p.engine, NameAt(m, m.Read(p.prefixes + before * PREFIX_SIZE), 32));
				const std::string last = behind == NOTHING ? "" : Text(m, p.engine, NameAt(m, m.Read(p.suffixes + behind * SUFFIX_SIZE), 32));
				return (first.empty() ? first : first + ' ') + name + (last.empty() ? last : ' ' + last);
			};
			write(2, thing(InRightHand(p, m)));
			write(3, thing(InLeftHand(p, m)));
			const u32 quests = std::min(m.Read(p.player + QUEST_COUNT), QUESTS_MOST);
			for (u32 i = 0; i < quests && SNOW_QUEST_LINE + i * 2 + 1 < SNOW_LINES; i++)
			{
				const u32 quest = p.player + QUESTS + (quests - 1 - i) * QUEST_SIZE;
				write(SNOW_QUEST_LINE + i * 2, Text(m, p.engine, NameAt(m, quest, QUEST_TEXT)));
				write(SNOW_QUEST_LINE + i * 2 + 1, Text(m, p.engine, NameAt(m, quest + QUEST_TEXT, QUEST_TEXT)));
			}
			const u8* first = reinterpret_cast<const u8*>(lines.data());
			data.assign(first, first + lines.size() * sizeof(Line));
			return true;
		}

		template <const Program& p>
		constexpr Drawing WORD_LIST{GatherWords<p>, DrawLines};

		/// The pictures of what he has in his hands.
		bool PublishThings(const SectorReader& read, s32 scene, const Publish& publish)
		{
			constexpr u32 SECTOR = 2048, SECTORS = 8;
			if (!scene)
				return true;
			const DiscFile file = FindFile(read, "BG/DATA/PICCACHE.DAT");
			if (!file.sector)
				return false;
			for (const auto& [name, at] : {std::pair("weapon", static_cast<u32>(scene) >> 15), std::pair("other", static_cast<u32>(scene) & SECTORS_MOST)})
			{
				if (!at || (at + SECTORS) * SECTOR > file.size)
					continue;
				Buffer bytes(SECTORS * SECTOR);
				if (!read(file.sector + at, bytes))
					return false;
				const Image picture = Woven(PictureInFile(bytes));
				if (!picture.width || !publish(name, picture.width, picture.height, -1, picture.pixels))
					return false;
			}
			return true;
		}

		// The page asks for the first two again.
		template <const Program& p>
		constexpr Texture TEXTURES[] = {
			Made("map", MAP<p>), Made("words", WORD_LIST<p>), Made("display", DISPLAY<p>), Made("letters", LETTERS<p>), Made("skills", SKILL_LIST<p>)};

		template <const Program& p>
		constexpr Panel PANEL{.read = ReadNorrath<p>, .memory = TEXTURES<p>, .disc = PublishThings, .switches = NorrathSwitches<p>};
	} // namespace

	constexpr Panel ChampionsOfNorrathPanel = PANEL<US>;
	constexpr Panel ChampionsOfNorrathEuropePanel = PANEL<EUROPE>;
	constexpr Panel ChampionsOfNorrathSpainPanel = PANEL<SPAIN>;
} // namespace GamePanels

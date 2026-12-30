// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Onimusha: Dawn of Dreams, both US discs. Their programs differ in a few words that nothing here needs, and the files are at the same place.

#include "GamePanels/OnimushaDawnFrame.h"
#include "panels/OnimushaDawn/Layout.h"
#include "GamePanels/OnimushaFiles.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <numbers>
#include <utility>

namespace GamePanels
{
	namespace
	{
		constexpr Extent FILES = {1627000, 96424, 0xe726bedb};
		constexpr u32 GAUGE_FILE = 44, GAUGES = 0x101280, MENU_FILE = 3917, TEXT_FILE = 3918, FIRST_MAP_FILE = 11995, FIRST_ICON_FILE = 2433;

		/// The things of the game have a kind and a number in it. Where each kind begins in the list of names, and in that of the icons.
		constexpr u16 NAMES[] = {0, 64, 128, 192, 256, 320, 352, 480, 608, 736, 992, 1056, 1120, 1184, 1248};
		constexpr u16 ICONS[] = {0, 64, 128, 192, 256, 320, 342, 470, 598, 726, 982, 1046, 1110, 1174, 1238};
		constexpr u32 SUPPLIES = 9, MAP_NAMES = 10;

		/// What the program does. The game takes its gauges away for films and talks, for its menus and the map, and in the hideouts, where one can
		/// move about without them.
		constexpr u32 FLAGS = 0x81cebc, NO_GAUGES = 0x02000000, MENU = 0x08000000, HIDEOUT = 0x2000, EVENT = 0x10000;
		constexpr u32 STEP = 0x8095a0, PLAY = 3; // of a stage: 0 to 2 while it loads
		constexpr u32 PLAYERS = 0x68b3d0, PLAYED = 0x8d6c1c; // two pointers, and which of them one plays
		/// Of a person in the scene.
		constexpr u32 PLACE = 0x20, ANGLE = 0xc2, WHO = 0x29d0;

		/// What the game keeps of each of its five heroes, behind a pointer, and what the things that they wear add to it.
		constexpr u32 RECORDS = 0x68bf18, ADDED = 0x921760, ADDED_SIZE = 0x200;
		struct Record
		{
			u16 health, most_health;
			u16 level;
			u16 magic, most_magic;
			u16 power, most_power; // for the change into an oni
			u16 unknown;
			u32 souls; // of all, with the first hero
			u32 unknown2;
			u32 experience, for_skills, rank;
			u32 flags;
			u32 more[7];
			u16 arm; // its place among the things
			u16 worn[9];
			u16 arm_kind;
			u8 rest[5];
			u8 added;
			u32 last;
		};
		static_assert(sizeof(Record) == 100 && offsetof(Record, experience) == 0x18 && offsetof(Record, flags) == 0x24 && offsetof(Record, arm) == 0x44 && offsetof(Record, arm_kind) == 0x58 && offsetof(Record, added) == 0x5f);
		constexpr u32 LEVELS = 0x4e0d04, LEVEL_SIZE = 12, HIGHEST = 100; // how much experience each level needs
		struct Added
		{
			u16 health, magic, power;
		};
		constexpr u32 ADDED_MOST = 0x1cc, ONE_HEALTH = 0x1d4, HAS_POWER = 0x800000;

		/// All things: twice how many and 1 if it is there, its level, and which it is. The weapons come first and what they wear, then what can
		/// be used up, and then a place for each of the others.
		constexpr u32 THINGS = 0x8dbb34, FIRST_THING = 0x9c;
		struct Thing
		{
			u8 count, level;
			u16 unknown, kind, more;
		};
		constexpr u32 FIRST_SUPPLY = 480, MOST_SUPPLIES = 70, FIRST_MAP = 582, NONE = 0xffff;
		constexpr u32 PURSE = 0x8dde4c;

		/// The game's gauges: one for the hero whom one plays, and one for the other. Each has the element of the weapon, from 0 to 7.
		constexpr u32 GAUGE = 0x8d6cc0, GAUGE_SIZE = 0x220, ELEMENT = 0xd7;
		constexpr u32 ORDER = 0x8d6eb9; // for the other one: 0 to 2, or 3 for what only that hero can do

		/// The game's map: a number, then for each map a row of bits for each row of its parts, and last how it lies on the ground.
		constexpr u32 MAP = 0x91a104, MAP_PARTS = 0x91a110, MAP_SCALE = 0x91c098, MAP_TURN = 0x91c0b4, MAP_AREA = 0x91c0b8;
		constexpr s32 MAPS = 63;
		constexpr u32 MAP_FILES = 0x65a140, MAP_THINGS = 0x65a270; // which file and which thing belong to each map
		constexpr u32 AREA = 0x7e6ac4;

		/// Turns a place around the middle of an area that turns itself. The angle stands in an object of that area.
		void TurnBack(const Memory& m, u32 object, u32 middle, float& x, float& z, s32& angle)
		{
			const float turned = m.Read<float>(m.Read(object) + 0x1bc), across = m.Read<float>(middle), down = m.Read<float>(middle + 8);
			if (!(std::abs(turned) < 1000))
				return;
			const float s = std::sin(turned), c = std::cos(turned), from_x = x - across, from_z = z - down;
			x = across + from_x * c - from_z * s;
			z = down + from_x * s + from_z * c;
			angle -= std::lround(turned * 2048 / std::numbers::pi_v<float>);
		}

		/// Where a person stands on the map's picture and where they look, as Layout.h says. 0 when they are not on it.
		s32 PlaceOnMap(const Memory& m, u32 person)
		{
			const u32 area = m.Read<u16>(AREA), form = m.Read(MAP_AREA);
			if (!form)
				return 0; // an area that is on no map
			const s32 turn = m.Read<s16>(MAP_TURN);
			float x = m.Read<float>(person + PLACE), z = m.Read<float>(person + PLACE + 8);
			s32 angle = m.Read<s16>(person + ANGLE) + 2048 + turn;
			if (area == 0xc50)
				TurnBack(m, 0x68bf28, 0x658740, x, z, angle);
			else if (area == 0x8c7)
				TurnBack(m, 0x68bfcc, 0x65d0c0, x, z, angle);
			else if (area == 0x562) // is somewhere else than its place on the map
			{
				x = 11401.35f + (x - 16084.5f) / 1098.3887f * 8077.714f;
				z = 13539.061f + (z - 16166.869f) / 797 * 7923.994f;
			}
			x -= m.Read<float>(form + 4);
			z -= m.Read<float>(form + 8);
			if (turn & 0x400)
				std::swap(x, z);
			x = m.Read<s16>(form + 0x14) + x * m.Read<float>(MAP_SCALE);
			z = m.Read<s16>(form + 0x16) + z * m.Read<float>(MAP_SCALE + 4);
			constexpr float right = 512, bottom = 448;
			if (!(x >= 0 && x < right && z >= 0 && z < bottom))
				return 0;
			return static_cast<s32>(1 | static_cast<u32>((-angle & 4095) * 360 / 4096) << 1 | static_cast<u32>(x * 4) << 10 | static_cast<u32>(z * 4) << 21);
		}

		bool ReadOnimushaDawn(const Memory& m, Frame& f)
		{
			OnimushaDawnFrame panel{f};
			const u32 flags = m.Read(FLAGS), played = m.Read<u8>(PLAYED), records = m.Read(RECORDS), things = m.Read(THINGS) + FIRST_THING;
			const bool hideout = (flags & (HIDEOUT | EVENT)) == HIDEOUT;
			if (m.Read<u8>(STEP) != PLAY || ((flags & NO_GAUGES) && !(flags & MENU) && !hideout) || played > 1 || !m.Read(THINGS))
				return false;
			const auto thing = [&](u32 number) { return number != NONE ? m.Read<Thing>(things + number * sizeof(Thing)) : Thing{}; };
			const auto count = [](const Thing& t) { return t.count & 1 ? t.count >> 1 : 0; };

			const s16 map = m.Read<s16>(MAP);
			const bool any = map >= 0 && map < MAPS;
			const u32 map_thing = any ? m.Read<u16>(MAP_THINGS + map * 2) : 0;
			const u32 file = any ? m.Read<u16>(MAP_FILES + map * 2) - FIRST_MAP_FILE : DAWN_NO_MAP;
			// Most maps have to be found first.
			const bool found = file < DAWN_NO_MAP && (map_thing == NONE || (map_thing >> 8 == MAP_NAMES && count(thing(FIRST_MAP + (map_thing & 255)))));
			panel.scene() = found ? file : DAWN_NO_MAP;
			panel.destination() = found && map_thing != NONE ? map_thing : 0;
			// The game does not look at the parts of one of the maps.
			for (u32 i = 0; found && map != 13 && i < DAWN_ROWS; i++)
				panel.visited(i) = m.Read(MAP_PARTS + map * DAWN_ROWS * 4 + i * 4);

			panel.held() = played;
			for (u32 i = 0; i < DAWN_HEROES; i++)
			{
				const u32 slot = played ^ i, shift = DAWN_WHO_SHIFT + slot * DAWN_WHO_BITS;
				const u32 person = m.Read(PLAYERS + slot * 4), who = m.Read<u8>(person + WHO);
				const u32 there = person ? m.Read<u8>(person) : 0;
				if (there < 2 || there > 3 || who >= DAWN_NOBODY)
				{
					if (i == 0)
						return false;
					panel.scene() |= DAWN_NOBODY << shift;
					continue;
				}
				const Record r = m.Read<Record>(records + who * sizeof(Record));
				const u32 added_at = ADDED + r.added * ADDED_SIZE;
				const Added added = m.Read<Added>(added_at + ADDED_MOST);
				const s32 most_health = m.Read(added_at + ONE_HEALTH) & 4 ? 1 : std::max<u16>(r.most_health + added.health, 1);
				const s32 most_magic = std::max<u16>(r.most_magic + added.magic, 1);
				const s32 most_power = r.flags & HAS_POWER ? std::max<u16>(r.most_power + added.power, 1) : 0;
				if (r.level == 0 || r.level > HIGHEST || r.arm_kind >> 8 != who || (r.arm_kind & 255) > 63)
					return false;
				const Thing arm = thing(r.arm);
				panel.gauge(i, 0) = std::min<s32>(r.health, most_health) | most_health << 16;
				panel.gauge(i, 1) = std::min<s32>(r.magic, most_magic) | most_magic << 16;
				panel.gauge(i, 2) = std::min<s32>(r.power, most_power) | most_power << 16;
				panel.setLevel(i, r.level);
				panel.setWeaponLevel(i, std::min<s32>(arm.level + 1, 99));
				panel.setElement(i, m.Read<u8>(GAUGE + i * GAUGE_SIZE + ELEMENT) & 7);
				if (found)
					panel.mapPosition(i) = PlaceOnMap(m, person);
				const u32 needed = r.level < HIGHEST ? m.Read(LEVELS + r.level * LEVEL_SIZE) : 0;
				panel.next(i) = needed > r.experience ? needed - r.experience : 0;
				panel.scene() |= (who | (r.arm_kind & 255) << 3) << shift;
			}
			panel.health() = panel.gauge(0, 0) & 0xffff;
			panel.capacity() = panel.gauge(0, 0) >> 16;

			std::array<std::pair<u32, u32>, MOST_SUPPLIES> supplies;
			u32 kinds = 0;
			for (u32 i = 0; i < MOST_SUPPLIES; i++)
			{
				const Thing t = thing(FIRST_SUPPLY + i);
				if (count(t) && t.kind >> 8 == SUPPLIES)
					supplies[kinds++] = {t.kind & 255, count(t)};
			}
			std::sort(supplies.begin(), supplies.begin() + kinds);
			for (u32 i = 0; i < std::min(kinds, DAWN_THINGS); i++)
				panel.setSupply(i, supplies[i].first | supplies[i].second << 8);

			// The gauge has whole thousands in a box and a bar for the rest.
			const u32 souls = m.Read<Record>(records).souls;
			panel.orbs() = std::min(souls / 1000, 999u);
			panel.experience() = souls % 1000;
			panel.money() = std::min(m.Read(PURSE), 999999999u);
			panel.style() = std::min<s32>(m.Read<u8>(ORDER), DAWN_ORDERS - 1);
			return true;
		}

		/// The game asks for each gauge whether it shows, and then calls what draws it. These are the calls: the gauges of both heroes, the souls,
		/// and the order for the other hero. The marks on the foe that one looks at are drawn in the same place and stay.
		std::vector<Switch> OnimushaDawnSwitches(const Memory& m)
		{
			constexpr u32 all = 0xffffffff;
			constexpr Switch words[] = {
				{Bit(Item::Health) | Bit(Item::Magic) | Bit(Item::Energy) | Bit(Item::Party), 0x2d70c8, all, 0, 0x0c0b5c48},
				{Bit(Item::Money), 0x2d70b4, all, 0, 0x0c0b62f0},
				{Bit(Item::Crew), 0x2d7090, all, 0, 0x0c0b608c},
			};
			return FixedSwitches(m, words);
		}

		// ---- The pictures, all from one archive on the disc ----

		/// The game's letters: a picture with cells of 16 by 16, and for each cell how much of it is empty on both sides.
		class Lettering
		{
		public:
			static constexpr int CELL = 16, HEIGHT = 18, WIDTH = 256, SPACE = 8;

			explicit Lettering(Bytes file)
				: m_sides(PartOfOnimusha(file, 0xa99)), m_texts(PartOfOnimusha(file, 0x28))
			{
				const Publish keep = [&](const char*, int wide, int high, int, const std::vector<u32>& pixels) {
					if (wide == 16 * CELL && high == 16 * CELL)
						m_letters = pixels;
					return true;
				};
				PublishOnimushaPicture(PartOfOnimusha(file, 0x200a80), 0, "letters", keep);
			}

			explicit operator bool() const { return !m_letters.empty() && m_sides.size() >= 256 * 4; }

			/// The name of a thing, or of an order, in the game's own code for letters.
			Bytes Name(u32 thing) const
			{
				// The fifth list has the names of all things. In the second one a text begins with what it is written like, in seven bytes.
				const u32 kind = thing >> 8;
				if (kind < std::size(NAMES))
					return Text(4, NAMES[kind] + (thing & 255), 0);
				return thing >= DAWN_ORDER_NAMES && thing < DAWN_ORDER_NAMES + 8 ? Text(1, FIRST_ORDER + (thing & 255), 7) : Bytes();
			}

			bool PublishLetters(const Publish& publish) const { return publish("letters", 16 * CELL, 16 * CELL, -1, m_letters); }

			/// Writes a text into a row of a picture that is WIDTH wide. Returns how wide it is.
			int Write(Bytes text, u32* row) const
			{
				int x = 0;
				for (size_t i = 1; i < text.size(); i += 2)
				{
					const u32 letter = text[i], sides = m_sides[letter * 4];
					const int left = sides >> 4, width = CELL - left - (sides & 15);
					if (letter == BLANK)
					{
						x += SPACE;
						continue;
					}
					if (x + width > WIDTH)
						break;
					const u32* const from = m_letters.data() + (letter / 16 * CELL * 16 + letter % 16) * CELL + left;
					for (int y = 0; y < CELL; y++)
						std::copy_n(from + y * 16 * CELL, width, row + (y + 1) * WIDTH + x);
					x += width;
				}
				return x;
			}

		private:
			static constexpr u8 SIGN = 0xe0, BLANK = 0x0e;
			static constexpr u32 FIRST_ORDER = 64;

			Bytes Text(u32 list, u32 number, u32 skipped) const
			{
				const size_t from = Word(list * sizeof(u32)), at = from + Word(from + number * sizeof(u32)) + skipped;
				if (at >= m_texts.size())
					return {};
				const Bytes text = Bytes(m_texts).subspan(at);
				size_t size = 0;
				while (size + 2 <= text.size() && text[size] == SIGN && text[size + 1] != 0xff)
					size += 2;
				return text.first(size);
			}

			u32 Word(size_t at) const
			{
				u32 value = 0;
				if (at + sizeof(value) <= m_texts.size())
					std::memcpy(&value, m_texts.data() + at, sizeof(value));
				return value;
			}

			Buffer m_sides, m_texts;
			std::vector<u32> m_letters;
		};

		/// The stone in the gauge has the colour of the weapon's element, and another form when it has none.
		bool PublishStones(Bytes gauge, const Publish& publish)
		{
			constexpr int WIDTH = 20, HEIGHT = 23, SHEET = 256, TOP = 40;
			constexpr struct
			{
				u8 left, colours;
			} stones[] = {{235, 16}, {214, 9}, {214, 10}, {214, 11}, {214, 12}, {214, 13}, {214, 14}, {214, 15}};
			std::vector<u32> cells(std::size(stones) * WIDTH * HEIGHT);
			for (size_t i = 0; i < std::size(stones); i++)
			{
				const Publish cut = [&](const char*, int wide, int high, int, const std::vector<u32>& pixels) {
					if (wide != SHEET || high != SHEET)
						return false;
					for (int y = 0; y < HEIGHT; y++)
						std::copy_n(&pixels[(TOP + y) * SHEET + stones[i].left], WIDTH, &cells[(y * std::size(stones) + i) * WIDTH]);
					return true;
				};
				if (!PublishOnimushaPicture(gauge, 0, "stones", cut, stones[i].colours))
					return false;
			}
			return publish("stones", WIDTH * static_cast<int>(std::size(stones)), HEIGHT, -1, cells);
		}

		bool PublishDawn(const SectorReader& read, s32 scene, const Publish& publish)
		{
			const OnimushaArchive files(read, FILES);
			const u32 map = scene & DAWN_NO_MAP;
			if (map != DAWN_NO_MAP)
			{
				const Buffer pictures = PartOfOnimusha(files.File(FIRST_MAP_FILE + map), 0xe0e8f);
				// The map is very dark in the game, which fills the whole screen with it.
				const Publish lighter = [&](const char* name, int wide, int high, int part, const std::vector<u32>& pixels) {
					std::vector<u32> light(pixels.size());
					std::ranges::transform(pixels, light.begin(), [](u32 pixel) {
						const auto more = [&](u32 shift) { return std::min((pixel >> shift & 255) * 7 / 4, 255u) << shift; };
						return 0xff000000 | more(16) | more(8) | more(0);
					});
					return publish(name, wide, high, part, light);
				};
				if (!PublishOnimushaPicture(pictures, 0, "ground", lighter) || !PublishOnimushaPicture(pictures, 1, "marks", publish))
					return false;
			}

			// The two weapons, all things that can be used up, and the names of these and of the maps.
			std::vector<u32> named;
			std::vector<u16> arms, things;
			std::vector<std::array<float, 1>> numbers;
			for (u32 i = 0; i < 2; i++)
			{
				const u32 who = scene >> (DAWN_WHO_SHIFT + i * DAWN_WHO_BITS) & 7, arm = scene >> (DAWN_WHO_SHIFT + i * DAWN_WHO_BITS + 3) & 63;
				named.push_back((who < DAWN_NOBODY ? who : 0) << 8 | arm);
				arms.push_back(FIRST_ICON_FILE + ICONS[named.back() >> 8] + arm);
			}
			const Lettering letters(files.File(TEXT_FILE));
			if (!letters)
				return false;
			for (u32 i = 0; i < 21; i++)
				named.push_back(MAP_NAMES << 8 | i);
			for (u32 i = 0; i < 8; i++)
				named.push_back(DAWN_ORDER_NAMES + i);
			for (u32 i = 0; i < NAMES[SUPPLIES + 1] - NAMES[SUPPLIES]; i++)
			{
				if (letters.Name(SUPPLIES << 8 | i).empty())
					continue;
				named.push_back(SUPPLIES << 8 | i);
				things.push_back(FIRST_ICON_FILE + ICONS[SUPPLIES] + i);
				numbers.push_back({float(named.back())});
			}
			std::vector<u32> sheet(named.size() * Lettering::HEIGHT * Lettering::WIDTH);
			std::vector<std::array<float, 2>> names;
			for (size_t i = 0; i < named.size(); i++)
				names.push_back({float(named[i]), float(letters.Write(letters.Name(named[i]), &sheet[i * Lettering::HEIGHT * Lettering::WIDTH]))});

			const Buffer gauge = PartOfOnimusha(files.File(GAUGE_FILE), GAUGES), menu = PartOfOnimusha(files.File(MENU_FILE), 0xd0e8f);
			constexpr const char* frames[] = {"frame0", "frame1"}; // the gauges have another colour for each hero
			for (u32 i = 0; i < DAWN_HEROES; i++)
			{
				if (!PublishOnimushaPicture(gauge, 0, frames[i], publish, named[i] >> 8))
					return false;
			}
			if (!PublishStones(gauge, publish))
				return false;
			constexpr struct
			{
				const char* name;
				u32 number;
			} signs[] = {{"signs", 0}, {"faces", 2}, {"cross", 4}, {"titles", 5}};
			for (const auto& sign : signs)
			{
				if (!PublishOnimushaPicture(menu, sign.number, sign.name, publish))
					return false;
			}
			return publish("names", Lettering::WIDTH, static_cast<int>(named.size()) * Lettering::HEIGHT, -1, sheet) && PublishNumbers(publish, "nameplaces", names) &&
				   letters.PublishLetters(publish) && PublishOnimushaIcons(files, arms, "arms", publish) && PublishOnimushaIcons(files, things, "things", publish) &&
				   PublishNumbers(publish, "thingnumbers", numbers);
		}
	} // namespace

	constexpr Panel OnimushaDawnPanel = {
		.read = ReadOnimushaDawn,
		.memory = {},
		.disc = PublishDawn,
		.switches = OnimushaDawnSwitches,
	};
} // namespace GamePanels

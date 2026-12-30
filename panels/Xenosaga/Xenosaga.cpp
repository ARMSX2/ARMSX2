// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Xenosaga Episode I: Der Wille zur Macht, the US disc.

#include "GamePanels/Enlarge.h"
#include "GamePanels/Panel.h"
#include "GamePanels/XenosagaFrame.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <string_view>

namespace GamePanels
{
	namespace
	{
		using Xeno = XenosagaFrame;

		// ---- The disc ----

		constexpr s32 FOES_AT = Xeno::PEOPLE_AT + Xeno::PEOPLE;
		constexpr s32 STATES_AT = FOES_AT + Xeno::FOES;
		constexpr s32 WEAPONS_AT = STATES_AT + Xeno::STATES;

		constexpr Extent FIGHT_PICTURES = {577769, 237696, 0xb4eaadaf}; // of the game's own display in a fight
		constexpr Extent MENU_PICTURES = {6728, 262224, 0x665925ad};
		constexpr Extent PLACES = {6994, 2660, 0x59b3cb56}; // the names that a saved game has for its place
		/// The part of the fight's program that has its names, and the address it is loaded to.
		constexpr Extent FIGHT_NAMES = {424, 65536, 0x3cfcd000};
		constexpr u32 FIGHT_NAMES_AT = 0xa3f000;

		template <typename T>
		T At(Bytes from, size_t at)
		{
			T value{};
			if (at <= from.size() && from.size() - at >= sizeof(T))
				std::memcpy(&value, from.data() + at, sizeof(T));
			return value;
		}

		/// What the game's pictures become in the memory of the GS: they are sent there as if they had 32 bits to a pixel, and used with 8 bits, with
		/// the palettes among them.
		class Drawn
		{
		public:
			/// One file of pictures. It has a list of blocks, each with a size, a place and where its pixels are.
			explicit Drawn(Bytes file)
				: m_words(WORDS)
			{
				const u32 count = At<u32>(file, 8), first = At<u32>(file, 12);
				for (u32 i = 0; i < std::min(count, 8u); i++)
				{
					const size_t block = size_t(first) + i * 20;
					const u32 width = At<u16>(file, block), high = At<u16>(file, block + 4), to = At<u32>(file, block + 8), from = At<u32>(file, block + 16);
					for (u32 y = 0; y < high; y++)
					{
						for (u32 x = 0; x < width; x++)
						{
							const size_t word = to + size_t(Position(x, y, WIDE / 2, 32));
							if (word < m_words.size())
								m_words[word] = At<u32>(file, size_t(from) + 32 + (size_t(y) * width + x) * 4);
						}
					}
				}
			}

			/// What to do with a part: nothing more, or make white letters of it that cover as much as they are light. A number above 0 is for so many rows that
			/// are twice as bright, as the game draws them, and for low health it draws the same digits with only their red.
			enum Way : s32
			{
				Red = -2,
				Light = -1,
				Plain = 0,
			};

			/// A part of the pictures with one of the palettes, as 0xAARRGGBB, and Xeno::LARGER times as large with smooth curves. What lies in one cell takes
			/// nothing from the next one.
			std::vector<u32> Part(s32 left, s32 top, s32 width, s32 high, u32 palette, s32 cell_width, s32 cell_high, s32 way) const
			{
				std::vector<u32> small;
				small.reserve(size_t(width) * high);
				for (s32 y = top; y < top + high; y++)
				{
					for (s32 x = left; x < left + width; x++)
					{
						const u32 at = Position(x, y, WIDE, 8), index = m_words[at / 4] >> at % 4 * 8 & 0xff;
						// The palette has its second and third eight colours of each 32 the other way round.
						const u32 entry = (index & ~0x18u) | (index & 8) << 1 | (index & 0x10) >> 1;
						const u32 colour = m_words[palette * 64 + Position(entry % 16, entry / 16, 64, 32)], solid = std::min(colour >> 24, 0x80u) * 255 / 128;
						const u32 bright = way == Red || y - top < way ? 2 : 1;
						const auto part = [&](u32 at) { return std::min((colour >> at & 0xff) * bright, 0xffu); };
						if (way == Light)
							small.push_back(std::min(std::max({part(0), part(8), part(16)}) * solid / LETTER, 0xffu) << 24 | 0xffffff);
						else
							small.push_back(solid << 24 | part(0) << 16 | (way == Red ? 0 : part(8) << 8 | part(16)));
					}
				}
				const Enlarge::Image image(width, high, small);
				std::vector<u32> large;
				large.reserve(small.size() * Xeno::LARGER * Xeno::LARGER);
				for (s32 y = 0; y < high * Xeno::LARGER; y++)
				{
					for (s32 x = 0; x < width * Xeno::LARGER; x++)
					{
						const s32 cell_left = x / Xeno::LARGER / cell_width * cell_width, cell_top = y / Xeno::LARGER / cell_high * cell_high;
						const auto at = image.At((x + .5f) / Xeno::LARGER - .5f, (y + .5f) / Xeno::LARGER - .5f, cell_left, cell_top,
							std::min(cell_left + cell_width, width), std::min(cell_top + cell_high, high));
						const float covers = std::max(at[3], 1e-6f);
						large.push_back(Enlarge::Pixel(at[0] / covers, at[1] / covers, at[2] / covers, Enlarge::Edge(at[3], Xeno::LARGER)));
					}
				}
				return large;
			}

		private:
			static constexpr s32 WIDE = 1024; // of the pictures with 8 bits
			static constexpr u32 LETTER = 0xd5; // how light the inside of a letter is
			static constexpr u32 WORDS = 256 * 1024 / 4;
			std::vector<u32> m_words;
		};

		/// The place of a letter of the game's texts in the picture of its letters, or -1 for one that it does not draw.
		s32 Letter(std::string_view text, size_t& i)
		{
			const u8 c = text[i++];
			if (c >= 0x80)
			{
				// Two bytes for one letter. Of these the names have only the dot in the middle.
				const u8 second = i < text.size() ? text[i++] : 0;
				return c == 0xa1 && second == 0xa6 ? 177 : -1;
			}
			if (c >= '0' && c <= '9')
				return 1 + c - '0';
			if (c >= 'A' && c <= 'Z')
				return 11 + c - 'A';
			if (c >= 'a' && c <= 'z')
				return 37 + c - 'a';
			switch (c)
			{
				case ' ': return 0;
				case '.': return 147;
				case '\'': return 152;
				case '/': return 175;
				case '#': return 191;
				case '-': return 195;
				default: return -1;
			}
		}

		/// Writes a name in the rows of the pictures "names" and "places".
		template <size_t N>
		void PutName(std::array<float, N>& row, size_t at, size_t parts, std::string_view text)
		{
			size_t letters = 0;
			for (size_t i = 0; i < text.size() && letters < parts * 3;)
			{
				if (const s32 letter = Letter(text, i); letter >= 0)
				{
					row[at + letters / 3] += static_cast<float>(letter << letters % 3 * 8);
					letters++;
				}
			}
		}

		/// Up to so many characters that end with a zero.
		std::string_view TextAt(Bytes from, size_t at, size_t most)
		{
			if (at >= from.size())
				return {};
			const auto* const first = reinterpret_cast<const char*>(from.data() + at);
			const auto* const end = first + std::min(most, from.size() - at);
			return {first, static_cast<size_t>(std::find(first, end, '\0') - first)};
		}

		/// How many states each of the game's seven lists has.
		constexpr u32 STATE_LISTS[] = {14, 11, 12, 8, 13, 3, 4};
		static_assert(std::accumulate(std::begin(STATE_LISTS), std::end(STATE_LISTS), 0u) == Xeno::STATES);

		bool PublishNames(const SectorReader& read, const Publish& publish)
		{
			const Buffer program = Read(read, FIGHT_NAMES), places = Read(read, PLACES);
			if (program.empty() || places.empty())
				return false;
			// Pointers to the names: of an attack or a weapon every third one, and none for the number 0 or for the first enemies.
			constexpr u32 ATTACKS = 0xa4183c, WEAPONS = 0xa40a8c, PEOPLE = 0xa4206c, FOES = 0xa41c54, STATES = 0xa42050, ZIGGY = 0xa420f0;
			using Name = std::array<float, Xeno::NAME_PARTS>;
			std::vector<Name> names;
			const auto add = [&](u32 pointer) {
				names.emplace_back();
				PutName(names.back(), 0, Xeno::NAME_PARTS, TextAt(program, size_t(At<u32>(program, pointer - FIGHT_NAMES_AT)) - FIGHT_NAMES_AT, 40));
			};
			names.emplace_back();
			for (u32 i = 1; i < Xeno::PEOPLE_AT; i++)
				add(ATTACKS + i * 12);
			// The name that one of them gets later takes the place of the first, who is nobody.
			add(ZIGGY);
			for (u32 i = 1; i < Xeno::PEOPLE; i++)
				add(PEOPLE + i * 4);
			for (u32 i = 0; i < Xeno::FOES; i++)
				add(FOES + (Xeno::FIRST_FOE + i) * 4);
			for (size_t list = 0; list < std::size(STATE_LISTS); list++)
			{
				const u32 pointers = At<u32>(program, STATES + list * 4 - FIGHT_NAMES_AT);
				for (u32 i = 0; i < STATE_LISTS[list]; i++)
					add(pointers + i * 4);
			}
			for (u32 i = 1; i <= Xeno::WEAPONS; i++)
				add(WEAPONS + i * 12);

			constexpr size_t PLACE_SIZE = 0x46;
			using Place = std::array<float, 1 + 2 * Xeno::PLACE_PARTS>;
			std::vector<Place> rows;
			for (size_t at = 0; at + PLACE_SIZE <= places.size(); at += PLACE_SIZE)
			{
				Place& row = rows.emplace_back();
				row[0] = At<s16>(places, at + 0x42);
				PutName(row, 1, Xeno::PLACE_PARTS, TextAt(places, at, 0x21));
				PutName(row, 1 + Xeno::PLACE_PARTS, Xeno::PLACE_PARTS, TextAt(places, at + 0x21, 0x21));
			}
			return PublishNumbers(publish, "names", names) && PublishNumbers(publish, "places", rows);
		}

		bool PublishXenosaga(const SectorReader& read, s32, const Publish& publish)
		{
			/// A part of a file's pictures, by its name for the page.
			struct Sheet
			{
				const char* name;
				s32 left, top, width, high;
				u32 palette;
				s32 cell_width, cell_high, way;
			};
			constexpr Sheet fight[] = {
				{"digits", 0, 144, 256, 112, 0x2e4, 256, 112, 29}, // with the names of the gauges, the buttons and the bars
				{"red", 0, 144, 120, 16, 0x2e4, 12, 16, Drawn::Red},
				{"states", 0, 0, 132, 96, 0x2e0, 22, 24, Drawn::Plain},
				{"ground", 768, 0, 64, 64, 0x2f4, 64, 64, Drawn::Plain}, // a quarter of the small map
				{"marks", 832, 0, 192, 128, 0x2e4, 192, 128, Drawn::Plain}, // what is on it: faces and event slots
				{"letters", 512, 0, 250, 180, 0x2d0, 10, 18, Drawn::Light},
			};
			const Buffer file = Read(read, FIGHT_PICTURES);
			if (file.empty())
				return false;
			const Drawn drawn(file);
			for (const Sheet& sheet : fight)
			{
				if (!publish(sheet.name, sheet.width * Xeno::LARGER, sheet.high * Xeno::LARGER, -1,
						drawn.Part(sheet.left, sheet.top, sheet.width, sheet.high, sheet.palette, sheet.cell_width, sheet.cell_high, sheet.way)))
					return false;
			}

			// The faces of the menu, two rows of six, in the order of the game's numbers from 1 on.
			struct Portrait
			{
				s32 column, row;
				u32 palette;
			};
			constexpr s32 FACE_WIDTH = 64, FACE_HEIGHT = 93;
			constexpr Portrait portraits[Xeno::FACES] = {{2, 0, 0x398}, {1, 0, 0x38c}, {0, 0, 0x38c}, {-1, 0, 0}, {1, 1, 0x39c}, {3, 0, 0x398},
				{0, 1, 0x39c}, {-1, 0, 0}, {-1, 0, 0}, {3, 1, 0x3a8}, {4, 0, 0x3ac}, {2, 1, 0x3a8}};
			const Buffer menu = Read(read, MENU_PICTURES);
			if (menu.empty())
				return false;
			const Drawn faces(menu);
			constexpr s32 WIDTH = FACE_WIDTH * Xeno::LARGER, HEIGHT = FACE_HEIGHT * Xeno::LARGER, COLUMNS = Xeno::FACES / 2;
			std::vector<u32> pixels(size_t(WIDTH * COLUMNS) * HEIGHT * 2);
			for (s32 i = 0; i < Xeno::FACES; i++)
			{
				const Portrait& from = portraits[i];
				if (from.column < 0)
					continue;
				const std::vector<u32> face = faces.Part(512 + from.column * FACE_WIDTH, from.row * FACE_HEIGHT, FACE_WIDTH, FACE_HEIGHT, from.palette, FACE_WIDTH, FACE_HEIGHT, Drawn::Plain);
				for (s32 y = 0; y < HEIGHT; y++)
					std::copy_n(face.begin() + y * WIDTH, WIDTH, pixels.begin() + (size_t(i / COLUMNS * HEIGHT + y) * COLUMNS + i % COLUMNS) * WIDTH);
			}
			return publish("faces", WIDTH * COLUMNS, HEIGHT * 2, -1, pixels) && PublishNames(read, publish);
		}

		// ---- The game ----

		constexpr u32 MODE = 0x33868c, FIELD = 2, FIGHT = 5; // one of these, a scene of its own, or one of its other programs
		constexpr u32 PLACE = 0x3386d0; // the number of the map, two bytes
		constexpr u32 MONEY = 0x4dbb68;
		constexpr u32 FRONT = 0x4a1858; // the three who fight, the number and the place of each with two bytes
		constexpr u32 AWAY = 0x4a184e, FRIENDS = 0x4a1850; // a bit for each who cannot be chosen now, and for each who has joined
		constexpr u32 PEOPLE = 0x4227c0, PERSON_SIZE = 0x180;
		constexpr u32 GROWTH = 0x425a18, GROWTH_SIZE = 0xa8; // what everyone has learned
		constexpr u32 FLAGS = 0x491824; // a bit for each thing that has happened
		constexpr u32 TABLES = 0x426f40, ACCESSORIES = TABLES + 0x2c; // the way from there to a table, 16 bytes each, with the number of its skill at the end
		constexpr u32 SKILLS = TABLES + 0x30; // the same for the skills, 8 bytes each: what kind it is, and what it does
		constexpr u32 ATTACKS = TABLES + 0xc, WEAPONS = TABLES + 0x1c; // the same for the attacks, 24 bytes each, and for the weapons, 32 bytes each

		// The rest is part of the fight's program, which stays in memory outside of fights.
		constexpr u32 UNITS = 0xa57240, HEROES = 3; // pointers to those, and then to five enemies
		constexpr u32 ACTING = 0xa57544, TARGET = 0xa57550;
		constexpr u32 TURNS = 0xa57c58; // pointers to everyone in their order, how many there are and which one is next, and who boosts
		constexpr u32 SLOT = 0xa5a2e4; // what the event of this turn is: nothing, critical hits, boost or points, always in this order
		constexpr u32 FIGHTING = 0xa5a218; // 1 before the results
		constexpr u32 MAP_OBJECT = 0xa5a2a8, HERO_OBJECTS = 0xa5a2b8, TURN_OBJECTS = 0xa5a2c8; // pointers to what draws the game's own display
		constexpr u32 MAP_OPEN = 0xa5a2f8, ALL_OPEN = 0x40;
		constexpr u32 DRAWS_MAP = 0xa28378, DRAWS_HERO = 0xa29bd8, DRAWS_TURN = 0xa28df8;
		constexpr u32 DRAWS_NOTHING = 0xa27278; // a function of the game that only returns
		constexpr u32 SPOTS = 0xa3dcf0; // where one can stand in a fight, 32 bytes each
		constexpr u32 STATE_ICONS = 0xa3f448; // pointers to a list for each of the STATE_LISTS

		/// The object that draws a part of the display, with the function that it calls for that, or 0.
		u32 Drawer(const Memory& m, u32 pointer, u32 draws)
		{
			const u32 object = m.Object(pointer), now = object ? m.Read(object + 0x18) : 0;
			return now == draws || now == DRAWS_NOTHING ? object : 0;
		}

		/// Whether the game shows its display for a fight.
		bool InFightNow(const Memory& m) { return m.Read<u16>(MODE) == FIGHT && m.Read(FIGHTING) == 1 && Drawer(m, MAP_OBJECT, DRAWS_MAP); }

		/// Someone who fights: what the game does with him, and his values.
		struct Unit
		{
			u32 pointer = 0, body = 0, values = 0;
			bool Stands(const Memory& m) const { return body && (m.Read(body) & 0x81) == 1; }
			bool IsFoe(const Memory& m) const { return m.Read(body) & 0x40; }
		};
		Unit UnitAt(const Memory& m, u32 pointer)
		{
			Unit unit{m.Object(pointer)};
			unit.body = unit.pointer ? m.Object(unit.pointer + 0x10) : 0;
			unit.values = unit.body ? m.Object(unit.body + 0x84) : 0;
			return unit.values ? unit : Unit{};
		}

		/// Whose face the game shows for somebody: his own, that of the one in the machine, or 0 for an enemy.
		u32 FaceOf(const Memory& m, u32 values)
		{
			const u32 pilot = m.Read<u16>(values + 0x1c) & 0x40 ? m.Object(values + 0x50) : 0;
			const s32 who = m.Read<s16>((pilot ? pilot : values) + 0x38);
			return who > 0 && who <= Xeno::FACES ? who : 0;
		}

		/// The skills that somebody has now, from his three accessories and his own three, or 0.
		std::array<s16, 6> SkillsOf(const Memory& m, u32 values)
		{
			const u32 accessories = TABLES + m.Read(ACCESSORIES);
			std::array<s16, 6> skills{};
			for (u32 i = 0; i < 3; i++)
			{
				const s16 worn = m.Read<s16>(values + 0x64 + i * 2);
				skills[i] = worn > 0 ? m.Read<s16>(accessories + (worn - 1) * 16 + 14) : 0;
				skills[i + 3] = m.Read<s16>(values + 0xa6 + i * 2);
			}
			return skills;
		}
		bool HasSkill(const Memory& m, u32 values, s16 skill)
		{
			const auto skills = SkillsOf(m, values);
			return std::find(skills.begin(), skills.end(), skill) != skills.end();
		}

		/// Adds what skills give to the most health and EP. The values of the menu are without it, those of a fight have it.
		void AddSkills(const Memory& m, u32 values, s32& most, s32& most_ether)
		{
			constexpr u16 RAISES = 0x8000, HEALTH = 0x100, ETHER = 0x80, PERCENT = 0x7f;
			for (const s16 number : SkillsOf(m, values))
			{
				const u32 skill = TABLES + m.Read(SKILLS) + (number - 1) * 8;
				if (number <= 0 || !(m.Read<u16>(skill) & RAISES))
					continue;
				const u16 what = m.Read<u16>(skill + 2);
				if (what & HEALTH)
					most = std::min(most + most * (what & PERCENT) / 100, 9999);
				if (what & ETHER)
					most_ether = std::min(most_ether + most_ether * (what & PERCENT) / 100, 99);
			}
		}

		/// Whether the story is so far that everyone calls him by his shorter name.
		bool IsZiggy(const Memory& m)
		{
			const auto happened = [&](u32 first, u32 last) {
				for (u32 i = first; i <= last; i++)
				{
					if (m.Read<u8>(FLAGS + i / 8) >> i % 8 & 1)
						return true;
				}
				return false;
			};
			return happened(108, 197) || happened(300, 400) || happened(500, 500);
		}

		/// Fills in what one of the party has. False when these are not his values.
		bool ReadMember(const Memory& m, u32 values, u32 who, u32 name, bool fights, Xeno data, s32 index)
		{
			constexpr s32 ZIGGURAT = 5;
			const s32 left = m.Read<s16>(values + 0x34), ether = m.Read<s16>(values + 0x36);
			s32 most = m.Read<s16>(values), most_ether = m.Read<s16>(values + 2);
			if (!fights)
				AddSkills(m, values, most, most_ether);
			const u32 growth = GROWTH + who * GROWTH_SIZE;
			if (most <= 0 || left < 0 || left > most || most_ether < 0 || ether < 0 || ether > most_ether)
				return false;
			const auto points = [&](u32 at) { return std::clamp(m.Read<s32>(growth + at), 0, 99999); };
			const auto small = [&](u32 at) { return u32(std::clamp<s32>(m.Read<s8>(values + at), 0, 15)); };
			data.setFace(index, who);
			data.setLevel(index, m.Read<u8>(PEOPLE + who * PERSON_SIZE + 0x14));
			data.setAction(index, small(0x3a));
			data.setBoosts(index, small(0x3c));
			data.setName(index, name == ZIGGURAT && IsZiggy(m) ? 0 : name);
			data.setHealth(index, left);
			data.setHealthMost(index, most);
			data.setEther(index, ether);
			data.setEtherMost(index, most_ether);
			data.setNext(index, std::clamp(m.Read<s32>(growth + 4), 0, 9999999));
			data.setExperience(index, std::clamp(m.Read<s32>(growth), 0, 99999999));
			data.setTechPoints(index, std::min(points(0xc), 9999));
			data.setEtherPoints(index, std::min(points(0x10), 9999));
			data.setSkillPoints(index, std::min(points(0x14), 9999));
			data.setGauge(index, std::clamp<s32>(m.Read<s8>(values + 0x3d) * 2, 0, 100));
			return true;
		}

		/// The state that the game shows on somebody's face now. It shows one after the other.
		void ReadState(const Memory& m, u32 object, Xeno data, s32 index)
		{
			const u32 body = object ? m.Object(object + 0x10) : 0;
			const u32 list = body ? m.Read(body + 0x78) : ~0u, bits = m.Read(body + 0x7c);
			u32 row = STATES_AT;
			for (u32 i = 0; i < std::size(STATE_LISTS); row += STATE_LISTS[i++])
			{
				const u32 icons = i == list ? m.Object(STATE_ICONS + list * 4) : 0;
				for (u32 k = 0; icons && k < STATE_LISTS[i]; k++)
				{
					const u32 icon = icons + k * 12, x = m.Read(icon + 4) / 22, y = m.Read(icon + 8) / 24;
					if (!(m.Read(icon) & bits))
						continue;
					if (x < 6 && y < 4)
					{
						data.setState(index, row + k);
						data.setIcon(index, y * 6 + x + 1);
					}
					return;
				}
			}
		}

		/// The mark of somebody on the game's small map, which is 128 dots wide and has the enemies in its upper half.
		bool ReadMark(const Memory& m, const Unit& unit, u32 target, Xeno data, u32 index)
		{
			const bool foe = unit.IsFoe(m);
			s32 spot = std::abs(m.Read<s16>(unit.values + 0x44));
			if (foe)
			{
				// The ones that are far away stand closer on the map.
				spot = spot == 35 ? 28 : spot;
				spot = spot == 32 || spot == 34 ? 30 : spot == 31 || spot == 33 ? 29 : spot;
			}
			if (spot > 35)
				return false;
			const float x = m.Read<float>(SPOTS + spot * 32), z = m.Read<float>(SPOTS + spot * 32 + 8);
			if (!(std::abs(x) < 1000 && std::abs(z) < 1000))
				return false;
			const s32 right = static_cast<s32>(56 - z * 128 / (foe ? 14 : 12)), down = foe ? static_cast<s32>(56 - x * 4) : 76 + static_cast<s32>(x * 8 - 8);
			const auto state = [&](u32 list, u32 bits) { return (m.Read<u16>(unit.values + 0xac + list * 2) & bits) != 0; };
			const u32 colour = state(2, 0x180) || state(6, 0x6000) ? 1 : state(0, 0x1000) || state(4, 0x800) ? 2 : 0; // faster, or slower
			if (right < 0 || right > 0xff || down < 0 || down > 0xff)
				return false;
			data.setMarkX(index, right);
			data.setMarkY(index, down);
			data.setMarkFoe(index, foe);
			data.setMarkColour(index, colour);
			data.setMarkTarget(index, unit.pointer == target);
			data.setMarkVisible(index, true);
			return true;
		}

		/// The attacks with their buttons as the game has them for one of the party: with one and with two buttons, and the techs that can follow each.
		void ReadAttacks(const Memory& m, u32 values, Xeno data, s32 index, u32 who)
		{
			constexpr u32 combos = Xeno::ATTACK_COUNT - Xeno::TECHS;
			const bool fights = data.inFight() == 1;
			bool usual = true;
			const u32 table = TABLES + m.Read(ATTACKS);
			u32 kinds = 0;
			for (u32 i = 0; i < Xeno::ATTACK_COUNT; i++)
			{
				const s32 number = m.Read<s16>(values + 0x76 + i * 2);
				const bool valid = number > 0 && number < Xeno::PEOPLE_AT;
				if (!fights && i < combos)
					usual &= valid && u32(number) == (who - 1) * combos + 1 + i;
				if (!valid)
					continue;
				if (fights)
					data.setAttack(i, data.attack(i) | number);
				else if (i >= combos)
					data.setTech(index, i - combos, number);
				kinds |= u32(m.Read<u8>(table + (number - 1) * 24 + 5) != 0) << i;
			}
			if (fights)
				data.setAttackKinds(data.attackKinds() | kinds);
			else
			{
				data.setTechKinds(index, kinds);
				data.setUsual(index, usual);
			}
		}

		/// One of three weapons with its rounds.
		void ReadWeapon(const Memory& m, u32 values, u32 which, Xeno data, bool machine)
		{
			const s32 number = m.Read<s16>(values + 0x5e + which * 2);
			const bool valid = number > 0 && number <= Xeno::WEAPONS;
			const bool loaded = valid && m.Read<u8>(TABLES + m.Read(WEAPONS) + (number - 1) * 32 + 0x10) != 0;
			const s32 name = valid ? WEAPONS_AT + number - 1 : 0;
			const s32 rounds = loaded ? std::clamp<s32>(m.Read<s16>(values + 0x70 + which * 2), 0, 99) + 1 : 0;
			if (machine)
			{
				data.setMachineName(which, name);
				data.setMachineRounds(which, rounds);
			}
			else
			{
				data.setWeaponName(name);
				data.setWeaponRounds(rounds);
			}
		}

		bool ReadFight(const Memory& m, Xeno data)
		{
			const u32 acting = m.Read(ACTING), target = m.Read(TARGET);
			constexpr s16 SEES_HEALTH = 0x41;
			bool sees = false;
			data.setInFight(1);
			data.setSelected(-1);
			for (u32 i = 0; i < HEROES; i++)
			{
				if (!m.Read(UNITS + i * 4))
					continue;
				const Unit unit = UnitAt(m, UNITS + i * 4);
				const u32 who = unit.values ? FaceOf(m, unit.values) : 0;
				const s32 index = data.members();
				if (!who || !ReadMember(m, unit.values, who, std::clamp<s32>(m.Read<s16>(unit.values + 0x38), 1, Xeno::PEOPLE - 1), true, data, index))
					return false;
				data.setFront(index, true);
				const bool machine = m.Read<u16>(unit.values + 0x1c) & 0x40;
				sees |= HasSkill(m, unit.values, SEES_HEALTH) || (machine && HasSkill(m, m.Read(unit.values + 0x50), SEES_HEALTH));
				ReadState(m, Drawer(m, HERO_OBJECTS + i * 4, DRAWS_HERO), data, index);
				if (unit.pointer == acting)
				{
					data.setSelected(index);
					if (machine)
					{
						for (u32 k = 0; k < Xeno::MACHINE_WEAPONS; k++)
							ReadWeapon(m, unit.values, k, data, true);
						data.setWeapon(Xeno::MACHINE);
					}
					else
					{
						constexpr u16 SHOOTS = 0x10; // he can use his second weapon with one button
						ReadAttacks(m, unit.values, data, index, who);
						if (m.Read<u16>(unit.values + 0x1c) & SHOOTS)
							ReadWeapon(m, unit.values, 1, data, false);
						else
							data.setWeapon(0);
					}
				}
				data.setMembers(index + 1);
			}
			if (data.members() == 0)
				return false;

			// The faces for the next turns move from place to place. Each has the number of its turn and its place.
			const u32 turns = m.Read(TURNS + 0x18), next = m.Read(TURNS + 0x1c), boost = m.Read(TURNS + 0x24);
			constexpr u32 MOST_TURNS = 6, LAST = Xeno::TURN_PLACES - 1, BOOSTING = 2;
			const auto put = [&](u32 place, const Unit& unit) {
				if (!unit.Stands(m))
					return;
				const u16 kind = m.Read<u16>(unit.values + 0x1c);
				const u32 face = FaceOf(m, unit.values);
				data.setTurn(place, data.turn(place) | (face ? face : Xeno::FACES + (kind & 0x4000 ? 1 : kind & 0x2000 ? 2 : 3)));
			};
			for (u32 i = 0; i < Xeno::TURN_PLACES; i++)
			{
				const u32 object = Drawer(m, TURN_OBJECTS + i * 4, DRAWS_TURN), body = object ? m.Object(object + 0x10) : 0;
				if (!body || (m.Read(body) & 4))
					continue;
				const u32 place = m.Read(body + 0x80), turn = m.Read(body + 0x7c);
				if (place > LAST || turns == 0 || turns > MOST_TURNS || turn >= MOST_TURNS)
					continue;
				if (place == LAST ? boost != BOOSTING : s32(place) >= s32(turns - next + 1) || (place == 0 && boost == BOOSTING))
					continue;
				put(place, UnitAt(m, place == LAST ? TURNS + 0x20 : TURNS + turn * 4));
			}
			// Before that the one who has asked for a boost stands in a ring. An enemy comes before one of the party.
			if (boost != BOOSTING)
				put(LAST, UnitAt(m, m.Read(TURNS + 0x10) ? TURNS + 0x10 : TURNS + 0x14));
			data.setEventSlot(std::min(m.Read(SLOT), 3u) + 1);

			// While the map opens or closes there is nobody on it.
			if (m.Read(MAP_OPEN) != ALL_OPEN)
				return true;
			for (u32 i = 0; i < Xeno::MARK_COUNT; i++)
			{
				const Unit unit = UnitAt(m, UNITS + i * 4);
				if (!unit.Stands(m))
					continue;
				if (!ReadMark(m, unit, target, data, i) || unit.pointer != target)
					continue;
				const s32 health = m.Read<s16>(unit.values + 0x34), number = m.Read<s16>(unit.values + 0x38);
				const u16 kind = m.Read<u16>(unit.values + 0x1c);
				if (unit.IsFoe(m))
				{
					data.setTargetName(number >= Xeno::FIRST_FOE && number < Xeno::FIRST_FOE + Xeno::FOES ? FOES_AT + number - Xeno::FIRST_FOE : 0);
					data.setTargetKind(kind & 0x4000 ? 1 : kind & 0x2000 ? 2 : 3);
				}
				else
				{
					data.setTargetName(Xeno::PEOPLE_AT + std::clamp<s32>(number, 0, Xeno::PEOPLE - 1));
					data.setTargetKind(0);
				}
				data.setTargetHealth(sees && health < 10000 ? std::max(health, 0) : -1);
			}
			return true;
		}

		bool ReadXenosaga(const Memory& m, Frame& f)
		{
			Xeno data{f};
			data.setMoney(std::clamp(m.Read<s32>(MONEY), 0, 999999999));
			data.setArea(m.Read<s16>(PLACE));
			if (InFightNow(m))
				return ReadFight(m, data);
			if (m.Read<u16>(MODE) != FIELD)
				return false;

			data.setSelected(-1);
			const auto add = [&](u32 who, bool front) {
				const u32 values = PEOPLE + who * PERSON_SIZE;
				const s32 index = data.members();
				if (who > Xeno::FACES || m.Read<u8>(values + 0x38) != who || !ReadMember(m, values, who, who, false, data, index))
					return false;
				data.setFront(index, front);
				ReadAttacks(m, values, data, index, who);
				data.setMembers(index + 1);
				return true;
			};
			u32 fight = 0;
			for (u32 i = 0; i < HEROES; i++)
			{
				const u32 who = m.Read<u16>(FRONT + i * 4);
				if (who == 0)
					continue;
				if (!add(who, true))
					return false;
				fight |= 1 << (who - 1);
			}
			const u32 others = m.Read<u16>(FRIENDS) & ~m.Read<u16>(AWAY) & ~fight;
			for (u32 who = 1; who <= Xeno::FACES && data.members() < Xeno::PARTY; who++)
			{
				if ((others >> (who - 1) & 1) && who != 4)
					add(who, false);
			}
			return data.members() > 0;
		}

		/// Everything of the display is an object that calls a function to draw itself. Here it calls one that does nothing.
		std::vector<Switch> XenosagaSwitches(const Memory& m)
		{
			std::vector<Switch> switches;
			if (!InFightNow(m))
				return switches;
			const auto add = [&](Item item, u32 pointer, u32 draws) {
				if (const u32 object = Drawer(m, pointer, draws))
					switches.push_back({Bit(item), object + 0x18, ~0u, DRAWS_NOTHING, draws, true});
			};
			for (u32 i = 0; i < HEROES; i++)
				add(Item::Party, HERO_OBJECTS + i * 4, DRAWS_HERO);
			add(Item::Turns, MAP_OBJECT, DRAWS_MAP);
			for (u32 i = 0; i < Xeno::TURN_PLACES; i++)
				add(Item::Turns, TURN_OBJECTS + i * 4, DRAWS_TURN);
			return switches;
		}
	} // namespace

	constexpr Panel XenosagaPanel = {
		.read = ReadXenosaga,
		.memory = {},
		.disc = PublishXenosaga,
		.switches = XenosagaSwitches,
	};
} // namespace GamePanels

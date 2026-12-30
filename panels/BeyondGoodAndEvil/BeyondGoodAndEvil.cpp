// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Beyond Good & Evil. The game is made of objects with scripts, and every object, text and sound has a number by which the game
// finds it. Two of the scripts have what the panel needs: the one of the display, and one for the whole world with all that is
// saved. The map of a place is a model for each floor, whose corners belong to pieces that are uncovered one after the other.

#include "GamePanels/BeyondGoodAndEvilFrame.h"
#include "panels/BeyondGoodAndEvil/Layout.h"
#include "GamePanels/ModelPicture.h"
#include "GamePanels/Panel.h"

namespace GamePanels
{
	namespace
	{
		// ---- The game's things by their numbers ----

		constexpr u32 LISTS = 0x72cd00; // 256 of them, each with its place and how many entries it has: a number and an address

		u32 Find(const Memory& m, u32 number)
		{
			const u32 list = LISTS + ((number + (number >> 8)) & 0xff) * 16, entries = m.Object(list);
			for (u32 i = 0, count = entries ? std::min(m.Read(list + 4), 1024u) : 0; i < count; i++)
			{
				if (m.Read(entries + i * 8) == number)
					return m.Object(entries + i * 8 + 4);
			}
			return 0;
		}

		/// The variables of a script.
		u32 Variables(const Memory& m, u32 script)
		{
			return script ? m.Object(script + 0x44) : 0;
		}

		/// The variables of an object's script.
		u32 VariablesOf(const Memory& m, u32 object)
		{
			const u32 extended = object ? m.Object(object + 0x18) : 0;
			return extended ? Variables(m, m.Object(extended + 4)) : 0;
		}

		constexpr u32 WORLD_SCRIPT = 0xb98900, DISPLAY_SCRIPT = 0x6c00ad99;

		// Of the script for the whole world. A list has how many entries it has before it.
		constexpr u32 PLACE = 4, CHARACTERS = 0x3e0, MOST_LIFE = 0x44c, LIFE = 0x480, MONEY = 0x4b0, THINGS = 0x5d0, FLAGS = 0x118c, MAP = 0x117c;
		constexpr u32 FLOORS = 0x418, NOTES = 0x3f14, PLACES = 0x3f20, PEARL_COUNT = 0x472c, PHOTOGRAPHS = 0x17f4;
		constexpr u32 PLACE_COUNT = 110, CHARACTER_COUNT = 12, THING_COUNT = 50, JADE = 8, PEARL_THING = 45, PEARL_DETECTOR = 19, ANIMAL_COUNT = 56;

		// Of the display's script.
		constexpr u32 HELD = 0x1c0, MODE = 0x204, ICONS = 0x6ec, PLAYED = 0x864, FRIEND = 0x86c, SHOWS = 0x8d4;

		// The game's texts: the names of the places and of the things, and what there is to do. The long text for that is 50 after the
		// short one.
		constexpr u32 PLACE_NAMES = 0x2600063e, THING_NAMES = 0x49018776, GOALS = 0x49018e23, GOAL_TEXTS = 50;

		/// The script of the display is only there in play, and shows nothing in films. It is in mode 1, in mode 2 while she looks
		/// through her camera, and in mode 4 in the game's menus.
		u32 DisplayOf(const Memory& m)
		{
			const u32 display = Variables(m, Find(m, DISPLAY_SCRIPT));
			return display && m.Read(display + MODE) != 4 && m.Read(display + SHOWS) ? display : 0;
		}

		/// The variables of the world and of the display, and whom the player moves. There is no world without all of them.
		struct Play
		{
			u32 world = 0, display = 0, played = 0;
		};
		Play PlayOf(const Memory& m)
		{
			const u32 world = Variables(m, m.Object(WORLD_SCRIPT)), display = DisplayOf(m), played = display ? m.Read(display + PLAYED) : 0;
			return display && played < CHARACTER_COUNT ? Play{world, display, played} : Play{};
		}

		// ---- The map ----

		struct Spot
		{
			float x, y;
		};

		/// What the script of the map knows about it.
		struct Floor
		{
			u32 map = 0; // the script's variables
			u32 number = 0, count = 0;
			u32 object = 0;
			u32 flags = 0; // the first piece's: whether she has been there
			bool all = false; // the whole map is known, and where she has not been is darker
			bool whole = false; // it is not made of pieces, as the one of the land outside
			float turn_x = 1, turn_y = 0; // the game shows the map turned by this
			Spot right{1, 0}, up{0, 1}, middle{}; // how the model of this floor lies among the other parts of the map

			Spot Seen(Spot at) const { return {at.x * turn_x - at.y * turn_y, at.x * turn_y + at.y * turn_x}; }
		};

		bool HasFlag(const Memory& m, u32 world, u32 flag)
		{
			return flag < 0x2000 && m.Read(world + FLAGS + flag / 32 * 4) >> flag % 32 & 1;
		}

		bool Knows(const Memory& m, u32 world, const Floor& f, u32 piece)
		{
			return f.all || HasFlag(m, world, f.flags + piece);
		}

		constexpr u32 PIECE_COUNT = 64;
		constexpr u32 GOAL_COUNT = 3; // that the game's map has room for

		/// The floor that somebody is on, or one without an object when there is nothing on the map yet.
		Floor FloorOf(const Memory& m, u32 world, u32 who)
		{
			Floor f;
			f.map = VariablesOf(m, m.Object(world + MAP));
			if (!f.map)
				return {};
			f.number = m.Read(world + FLOORS + who * 4);
			f.count = m.Read(f.map + 0x30);
			f.flags = m.Read(f.map + 4);
			f.all = m.Read(f.map + 0xc) == 1;
			const float turn = m.Read<float>(f.map + 0x1cb4);
			if (std::abs(turn) < 7)
			{
				f.turn_x = std::cos(turn);
				f.turn_y = std::sin(turn);
			}
			if (f.count > 16 || f.number >= f.count)
				return {};
			const u32 pieces = std::min(m.Read(f.map + 0x270), PIECE_COUNT);
			f.whole = f.all && !pieces;
			bool known = f.whole;
			for (u32 i = 0; i < pieces && !known; i++)
				known = m.Read(f.map + 0x37c + i * 4) == f.number && Knows(m, world, f, i);
			f.object = known ? m.Object(f.map + 0x38 + f.number * 4) : 0;
			const u32 look = f.object ? m.Object(f.object + 0x14) : 0;
			if (const u32 lies = look ? m.Object(look + 8) : 0)
			{
				const auto spot = [&](u32 at) { return Spot{m.Read<float>(lies + at), m.Read<float>(lies + at + 4)}; };
				f.right = spot(8);
				f.up = spot(0x18);
				f.middle = spot(0x38);
			}
			return f;
		}

		/// Turns a direction of the world as the place's part of the map is turned.
		Spot Turned(Spot at, u32 turn)
		{
			return turn == 1 ? Spot{at.y, -at.x} : turn == 2 ? Spot{-at.y, at.x} : at;
		}

		/// From a place in the world to one on the map, by the part of the map for this place.
		Spot OnMap(const Memory& m, const Floor& f, u32 part, Spot at)
		{
			const u32 middle = f.map + 0x5cc + part * 12;
			return Turned({at.x - m.Read<float>(middle), at.y - m.Read<float>(middle + 4)}, m.Read(f.map + 0x690 + part * 4));
		}

		constexpr u32 PART_COUNT = 16;

		/// Something that the game marks on its map.
		struct Mark
		{
			float x, y;
			u32 kind; // as the page knows it
		};
		constexpr u32 MACHINE = 0, GOAL = 1, PEARL = 2, PEARLS = 3;

		struct Marks
		{
			std::array<Mark, 10 + 32 + 40> marks;
			u32 count = 0;
		};

		/// The machines that save the game, what there is to do now, and with the detector for them the pearls that are left.
		Marks ReadMarks(const Memory& m, u32 world, const Floor& f)
		{
			Marks to;
			const auto add = [&](Spot at, u32 kind) {
				const Spot seen = f.Seen({at.x - f.middle.x, at.y - f.middle.y});
				// Where there are several pearls the game has a mark of its own.
				for (Mark& mark : std::span(to.marks).first(kind == PEARL ? to.count : 0))
				{
					if (mark.kind >= PEARL && mark.x == seen.x && mark.y == seen.y)
					{
						mark.kind = PEARLS;
						return;
					}
				}
				to.marks[to.count++] = {seen.x, seen.y, kind};
			};
			const auto place = [&](u32 at) { return Spot{m.Read<float>(at), m.Read<float>(at + 4)}; };
			const auto here = [&](u32 at) { return m.Read<float>(at + 8) == static_cast<float>(f.number); };
			for (u32 i = 0, count = std::min(m.Read(f.map + 0x1bf4), 10u); i < count; i++)
			{
				if (const u32 at = f.map + 0x1bfc + i * 12; here(at))
					add(place(at), MACHINE);
			}

			const u32 notes = VariablesOf(m, m.Object(world + NOTES)), goals = notes ? std::min(m.Read(notes + 0x596c), GOAL_COUNT) : 0;
			for (u32 i = 0, count = goals ? std::min(m.Read(f.map + 0x78c), 32u) : 0; i < count; i++)
			{
				const u32 goal = m.Read(f.map + 0x794 + i * 4), done = m.Read(f.map + 0x818 + i * 4), at = f.map + 0x89c + i * 12;
				bool current = false;
				for (u32 n = 0; n < goals; n++)
					current |= m.Read(notes + 0x5974 + n * 4) == goal;
				if (current && here(at) && HasFlag(m, world, goal + 0x6a4) && !HasFlag(m, world, goal + 0x6d6) && !(done && HasFlag(m, world, done)))
					add(place(at), GOAL);
			}

			// A pearl's number has its price in the hundreds. Some are only there when a flag is set, or, with 10000 more, when it is not.
			const auto allows = [&](u32 flag) { return !flag || (flag < 10000 ? HasFlag(m, world, flag) : !HasFlag(m, world, flag - 10000)); };
			const bool detector = m.Read<s32>(world + THINGS + (JADE * THING_COUNT + PEARL_DETECTOR) * 4) > 0;
			for (u32 i = 0, count = detector ? std::min(m.Read(f.map + 0x1648), 40u) : 0; i < count; i++)
			{
				const u32 word = f.map + i * 4, part = m.Read(word + 0x183c);
				if (m.Read(word + 0x18e0) == f.number && part < PART_COUNT && !HasFlag(m, world, m.Read(word + 0x1650) % 100 + 0xb54) && allows(m.Read(word + 0x16f4)) &&
					allows(m.Read(word + 0x1798)))
					add(OnMap(m, f, part, place(f.map + 0x1984 + i * 12)), PEARL);
			}
			return to;
		}

		/// Stands for how the map looks now.
		u32 StampOf(const Memory& m, u32 world, const Floor& f, const Marks& marks)
		{
			u32 values[3 + PIECE_COUNT / 32] = {f.map, f.number, f.object | f.all};
			for (u32 i = 0; i < PIECE_COUNT; i++)
				values[3 + i / 32] |= static_cast<u32>(HasFlag(m, world, f.flags + i)) << i % 32;
			const u32 stamp = Checksum({reinterpret_cast<const u8*>(values), sizeof(values)});
			return Checksum({reinterpret_cast<const u8*>(marks.marks.data()), marks.count * sizeof(Mark)}, stamp) >> 1 | 1;
		}

		// ---- The texts ----

		constexpr size_t LINE = 160;
		struct Line
		{
			char text[LINE];
		};

		/// One of a group of texts, in one line. What stands between two backslashes is a colour or a font.
		Line TextOf(const Memory& m, u32 group, u32 number)
		{
			Line line{};
			const u32 texts = Find(m, group), places = texts ? m.Object(texts + 8) : 0, from = texts ? m.Object(texts + 12) : 0;
			if (!places || !from || number >= std::min(m.Read(texts + 4), 1000u))
				return line;
			const u32 at = from + std::min(m.Read(places + number * 4), 0x100000u);
			size_t put = 0;
			bool coded = false;
			for (u32 i = 0; i < 400 && put < LINE - 1; i++)
			{
				const u8 c = m.Read<u8>(at + i);
				if (!c)
					break;
				if (c == '\\')
					coded = !coded;
				else if (!coded && (c >= 0x20 || (put && line.text[put - 1] != ' ')))
					line.text[put++] = static_cast<char>(c < 0x20 ? ' ' : c);
			}
			return line;
		}

		/// Calls `take(number, how many)` for each thing that somebody has. Those of a vehicle are its parts and its boosts.
		template <typename Take>
		void ReadThings(const Memory& m, u32 world, u32 who, const Take& take)
		{
			u32 taken = 0;
			for (u32 i = 0; i < THING_COUNT && taken < BeyondGoodAndEvilFrame::MOST_THINGS; i++)
			{
				const s32 count = m.Read<s32>(world + THINGS + (who * THING_COUNT + i) * 4);
				if (count <= 0 || i == PEARL_THING || !*TextOf(m, THING_NAMES, i).text)
					continue;
				taken++;
				take(i, static_cast<u32>(count));
			}
		}

		/// The place, a short and a long text for each thing to do, and then the names of what she has.
		std::vector<Line> ReadTexts(const Memory& m, u32 world, u32 who)
		{
			std::vector<Line> lines(1 + GOAL_COUNT * 2);
			const u32 place = m.Read(world + PLACE);
			for (u32 i = 0; i < PLACE_COUNT; i++)
			{
				if (m.Read(world + PLACES + i * 4) == place)
				{
					lines[0] = TextOf(m, PLACE_NAMES, i);
					break;
				}
			}
			if (const u32 notes = VariablesOf(m, m.Object(world + NOTES)))
			{
				for (u32 i = 0, count = std::min(m.Read(notes + 0x596c), GOAL_COUNT); i < count; i++)
				{
					const u32 goal = m.Read(notes + 0x5974 + i * 4);
					if (goal >= GOAL_TEXTS)
						continue;
					lines[1 + i * 2] = TextOf(m, GOALS, goal);
					lines[2 + i * 2] = TextOf(m, GOALS, goal + GOAL_TEXTS);
				}
			}
			ReadThings(m, world, who, [&](u32 thing, u32) { lines.push_back(TextOf(m, THING_NAMES, thing)); });
			return lines;
		}

		// ---- The frame ----

		bool ReadBeyondGoodAndEvil(const Memory& m, Frame& f)
		{
			BeyondGoodAndEvilFrame panel{f};
			const Play play = PlayOf(m);
			const u32 world = play.world, display = play.display, played = play.played;
			if (!world)
				return false;
			// Life counts in forties to a heart.
			const auto halves = [&](u32 list, u32 who) {
				const float value = m.Read<float>(world + list + who * 4);
				return value > 0 && value < 100000 ? static_cast<s32>(std::ceil(value / 20)) : 0;
			};
			const u32 companion = m.Read(display + FRIEND);
			panel.health() = halves(LIFE, played);
			panel.capacity() = halves(MOST_LIFE, played);
			if (panel.capacity() <= 0 || panel.capacity() > 100)
				return false;
			panel.health() = std::min(panel.health(), panel.capacity());
			panel.played() = played;
			panel.companion() = -1;
			if (companion < CHARACTER_COUNT)
			{
				panel.companion() = companion;
				panel.companionCapacity() = std::min(halves(MOST_LIFE, companion), 100);
				panel.companionHealth() = std::min(halves(LIFE, companion), panel.companionCapacity());
			}
			panel.money() = m.Read<s32>(world + MONEY);
			panel.pearls() = m.Read<s32>(world + PEARL_COUNT);
			// Each photograph has the number of its animal, and after these come others.
			for (u32 i = 0; i < ANIMAL_COUNT; i++)
				panel.animals() += m.Read(world + PHOTOGRAPHS + i * 4) != 0;

			panel.held() = m.Read<s32>(display + HELD);
			ReadThings(m, world, played, [&](u32 thing, u32 count) {
				// The game writes a thing's icon as a character of one of its two sheets.
				const u32 icon = m.Read(display + ICONS + thing * 4), sheet = icon >> 8 == 0xe0 ? 0x100 : 0;
				const u32 i = panel.bagRows()++;
				panel.setItemIcon(i, (icon & 0xff) | sheet);
				panel.setInHand(i, static_cast<s32>(thing) == panel.held());
				panel.setQuantity(i, std::min(count, 9999u));
			});

			const Floor floor = FloorOf(m, world, played);
			panel.storey() = floor.number;
			panel.floors() = floor.count;
			const u32 body = m.Object(world + CHARACTERS + played * 4), where = body ? m.Object(body + 0xc) : 0;
			if (floor.object && where)
			{
				// Each place that the map covers has its own middle on it, some are turned, and in some she is always at one spot.
				const u32 place = m.Read(world + PLACE);
				const Spot body{m.Read<float>(where + 0x30), m.Read<float>(where + 0x34)};
				Spot at = body;
				u32 turn = 0;
				for (u32 i = 0, count = std::min(m.Read(floor.map + 0x580), PART_COUNT); i < count; i++)
				{
					if (m.Read(floor.map + 0x588 + i * 4) != place)
						continue;
					const bool fixed = m.Read(floor.map + 0x6d4 + i * 4);
					at = fixed ? Spot{m.Read<float>(floor.map + 0x5cc + i * 12), m.Read<float>(floor.map + 0x5cc + i * 12 + 4)} : OnMap(m, floor, i, body);
					turn = fixed ? 0 : m.Read(floor.map + 0x690 + i * 4);
					break;
				}
				const Spot spot = floor.Seen({at.x - floor.middle.x, at.y - floor.middle.y});
				const Spot ahead = floor.Seen(Turned({-m.Read<float>(where + 0x10), -m.Read<float>(where + 0x14)}, turn));
				if (std::abs(spot.x) < 100000 && std::abs(spot.y) < 100000 && std::isfinite(ahead.x) && std::isfinite(ahead.y))
				{
					panel.east() = static_cast<s32>(spot.x * 16);
					panel.north() = static_cast<s32>(spot.y * 16);
					panel.facing() = static_cast<s32>(std::lround(std::atan2(ahead.x, ahead.y) * 57.29578f));
					panel.mapped() = StampOf(m, world, floor, ReadMarks(m, world, floor));
				}
			}
			u32 stamp = 0;
			for (const Line& line : ReadTexts(m, world, played))
				stamp = Checksum({reinterpret_cast<const u8*>(line.text), sizeof(line.text)}, stamp);
			panel.wordCount() = stamp >> 1 | 1;
			return true;
		}

		// ---- What the page takes from memory ----

		template <typename T>
		void Keep(const std::vector<T>& from, Buffer& data)
		{
			const u8* const first = reinterpret_cast<const u8*>(from.data());
			data.assign(first, first + from.size() * sizeof(T));
		}

		template <typename T>
		std::vector<T> Kept(Bytes data)
		{
			std::vector<T> to(data.size() / sizeof(T));
			std::memcpy(to.data(), data.data(), to.size() * sizeof(T));
			return to;
		}

		constexpr Drawing TEXTS{
			[](Bytes memory, Buffer& data) {
				const Memory m{memory};
				const Play play = PlayOf(m);
				if (!play.world)
					return false;
				Keep(ReadTexts(m, play.world, play.played), data);
				return true;
			},
			[](Bytes data, const Publish& publish) { return PublishNumbers(publish, "texts", Kept<Line>(data)); },
		};

		/// A corner of the map's model, with its colour, of which red is the lowest.
		struct Corner
		{
			float x, y, z;
			u32 color;
		};

		/// The colour of a corner as the game shows it, with how solid it is: a fifth brighter, and where she has not been less by
		/// the same for all. The second material's texture is black: it is the edge of the rooms. No corner has the colour 0.
		u32 Shown(u32 color, bool edge, bool dark)
		{
			u32 shown = std::max(color >> 24, 1u) << 24;
			const u32 less = dark ? 0x74 : 0;
			for (int k = 0; k < 24 && !edge; k += 8)
				shown |= std::min((std::max(color >> k & 0xff, less) - less) * 6 / 5, 255u) << k;
			return shown;
		}

		/// The uncovered pieces of the floor as triangles.
		std::vector<Corner> ReadFloor(const Memory& m, u32 world, const Floor& f)
		{
			constexpr u32 MOST = 4096;
			const u32 look = m.Object(f.object + 0x14), visual = look ? m.Object(look) : 0;
			const u32 model = visual ? m.Object(visual) : 0, colors = visual ? m.Object(visual + 0xc) : 0;
			const u32 extended = m.Object(f.object + 0x18), changes = extended ? m.Object(extended + 0x1c) : 0;
			const u32 pieces = changes ? m.Object(changes + 8) : 0;
			if (!model || !colors || (!f.whole && !pieces))
				return {};
			const u32 count = m.Read(model + 8), points = m.Object(model + 0xc), parts = m.Read(model + 0x24), part = m.Object(model + 0x28);
			const u32 numbers = f.whole ? 0 : m.Object(pieces + 0x208);
			if (count > MOST || m.Read(colors) < count || parts > 64 || !points || !part || (!f.whole && (!numbers || m.Read(pieces + 0x204) != count)))
				return {};
			std::vector<Corner> corners;
			for (u32 p = 0; p < parts; p++)
			{
				const bool edge = m.Read(part + p * 40 + 4) == 2;
				const u32 strip = m.Object(part + p * 40 + 28), length = strip ? std::min(m.Read(strip), MOST) : 0, order = strip ? m.Read(strip + 4) : 0;
				for (u32 i = 2; i < length && corners.size() < MOST * 3; i++)
				{
					// One with its uppermost bit set only begins a new strip.
					const u32 last = m.Read<u16>(order + i * 2);
					const u32 three[] = {m.Read<u16>(order + i * 2 - 4) & 0x7fffu, m.Read<u16>(order + i * 2 - 2) & 0x7fffu, last & 0x7fff};
					if (last & 0x8000 || std::max({three[0], three[1], three[2]}) >= count)
						continue;
					const u32 piece = f.whole ? 0 : m.Read<u8>(numbers + three[0]);
					if (!f.whole && (!piece || !Knows(m, world, f, piece - 1)))
						continue;
					const bool dark = !f.whole && !HasFlag(m, world, f.flags + piece - 1);
					for (const u32 n : three)
					{
						const u32 at = points + n * 16;
						const float x = m.Read<float>(at), y = m.Read<float>(at + 4);
						const Spot seen = f.Seen({x * f.right.x + y * f.up.x, x * f.right.y + y * f.up.y});
						corners.push_back({seen.x, seen.y, m.Read<float>(at + 8), Shown(m.Read(colors + 4 + n * 4), edge, dark)});
					}
				}
			}
			return corners;
		}

		struct MapLayout
		{
			float left, top, scale; // the map's place at the picture's upper left corner, and how many pixels one of its units has
			u32 stamp;
		};

		constexpr int MAP_WIDTH = 768, MAP_HEIGHT = 640, FINER = 2, MAP_EDGE = 6;

		/// Where the picture of the map lies on it, so that all of these are on it.
		MapLayout LayoutOf(const std::vector<Corner>& corners, u32 stamp)
		{
			float left = 1e9f, right = -1e9f, low = 1e9f, high = -1e9f;
			for (const Corner& c : corners)
			{
				left = std::min(left, c.x);
				right = std::max(right, c.x);
				low = std::min(low, c.y);
				high = std::max(high, c.y);
			}
			const float wide = right - left, tall = high - low;
			if (!(wide > 0 && tall > 0 && wide < 100000 && tall < 100000))
				return {};
			const float scale = std::min((MAP_WIDTH - 2 * MAP_EDGE) / wide, (MAP_HEIGHT - 2 * MAP_EDGE) / tall);
			return {(left + right - MAP_WIDTH / scale) / 2, (low + high + MAP_HEIGHT / scale) / 2, scale, stamp};
		}

		/// The triangles, after them the marks as corners without a colour, and one with the stamp. Nothing where the game has no map.
		bool GatherMap(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const Play play = PlayOf(m);
			const u32 world = play.world;
			if (!world)
				return false;
			const Floor floor = FloorOf(m, world, play.played);
			if (!floor.object)
				return true;
			std::vector<Corner> corners = ReadFloor(m, world, floor);
			if (corners.empty())
				return false;
			const Marks marks = ReadMarks(m, world, floor);
			for (const Mark& mark : std::span(marks.marks).first(marks.count))
				corners.push_back({mark.x, mark.y, static_cast<float>(mark.kind), 0});
			corners.push_back({0, 0, 0, StampOf(m, world, floor, marks)});
			Keep(corners, data);
			return true;
		}

		bool DrawMap(Bytes data, const Publish& publish)
		{
			if (data.empty())
				return PublishNumbers(publish, "layout", std::vector<MapLayout>()) && publish("map", MAP_WIDTH, 0, -1, {});
			std::vector<Corner> corners = Kept<Corner>(data);
			if (corners.size() < 4)
				return false;
			const u32 stamp = corners.back().color;
			corners.pop_back();
			const auto first = std::ranges::find(corners, 0u, &Corner::color);
			const std::vector<Corner> marks(first, corners.end());
			corners.erase(first, corners.end());
			const MapLayout layout = LayoutOf(corners, stamp);
			if (!(layout.scale > 0))
				return false;
			constexpr int width = MAP_WIDTH * FINER, height = MAP_HEIGHT * FINER;
			constexpr float NOTHING = -1e9f;
			std::vector<float> depth(width * height, NOTHING);
			std::vector<u32> colors(width * height);
			for (size_t i = 0; i + 2 < corners.size(); i += 3)
			{
				const Corner* const c = &corners[i];
				float x[3], y[3];
				for (int n = 0; n < 3; n++)
				{
					x[n] = (c[n].x - layout.left) * layout.scale * FINER;
					y[n] = (layout.top - c[n].y) * layout.scale * FINER;
				}
				Fill(x, y, width, height, [&](int px, int py, float a, float b, float d) {
					const int at = py * width + px;
					const float z = c[0].z * a + c[1].z * b + c[2].z * d;
					if (z < depth[at])
						return;
					depth[at] = z;
					u32 mixed = 0;
					for (int k : {24, 0, 8, 16}) // red is the lowest, and becomes the highest of the three
						mixed = mixed << 8 | static_cast<u32>((c[0].color >> k & 0xff) * a + (c[1].color >> k & 0xff) * b + (c[2].color >> k & 0xff) * d + 0.5f);
					colors[at] = mixed;
				});
			}
			std::vector<u32> picture(MAP_WIDTH * MAP_HEIGHT);
			for (int y = 0; y < MAP_HEIGHT; y++)
			{
				for (int x = 0; x < MAP_WIDTH; x++)
				{
					u32 solid = 0, sum[3] = {};
					for (int n = 0; n < FINER * FINER; n++)
					{
						const int at = (y * FINER + n / FINER) * width + x * FINER + n % FINER;
						if (depth[at] == NOTHING)
							continue;
						const u32 alpha = colors[at] >> 24;
						solid += alpha;
						for (int k = 0; k < 3; k++)
							sum[k] += (colors[at] >> k * 8 & 0xff) * alpha;
					}
					if (solid)
						picture[y * MAP_WIDTH + x] = solid / (FINER * FINER) << 24 | sum[2] / solid << 16 | sum[1] / solid << 8 | sum[0] / solid;
				}
			}
			// After the layout come the places of the marks on the picture and what they are.
			std::vector<MapLayout> layouts{layout};
			for (const Corner& mark : marks)
			{
				const float x = (mark.x - layout.left) * layout.scale, y = (layout.top - mark.y) * layout.scale;
				if (x >= 0 && x < MAP_WIDTH && y >= 0 && y < MAP_HEIGHT)
					layouts.push_back({x, y, mark.z, 0});
			}
			return PublishNumbers(publish, "layout", layouts) && publish("map", MAP_WIDTH, MAP_HEIGHT, -1, picture);
		}

		constexpr Drawing FLOOR_MAP{GatherMap, DrawMap};

		constexpr std::array<Texture, 2> MADE{{
			{.name = "texts", .width = 0, .height = 0, .depth = 4, .layout = Layout::Linear, .pixels = 0, .palette = 0, .drawing = &TEXTS},
			{.name = "map", .width = 0, .height = 0, .depth = 4, .layout = Layout::Linear, .pixels = 0, .palette = 0, .drawing = &FLOOR_MAP},
		}};

		// ---- The pictures on the disc ----

		/// Unpacks one block of LZO1X: bytes, and copies of what came before them. Empty when it is something else.
		Buffer UnpackBlock(Bytes from, size_t size)
		{
			Buffer to;
			to.reserve(size);
			size_t at = 0;
			const auto next = [&]() -> u32 { return at < from.size() ? from[at++] : 0; };
			// A length that does not fit into its byte goes on for as long as there are zeros.
			const auto length = [&](u32 bits, u32 most) {
				if (bits)
					return bits;
				while (at < from.size() && !from[at] && most < size)
				{
					most += 255;
					at++;
				}
				return most + next();
			};
			// How many bytes stood between the last two copies says what a small number means: 0 to 3, or 4 for a long run.
			u32 between = 0;
			const auto plain = [&](u32 count) {
				if (count > from.size() - at || count > size - to.size())
					return false;
				to.insert(to.end(), from.begin() + at, from.begin() + at + count);
				at += count;
				between = count;
				return true;
			};
			if (from.empty() || (from[0] > 17 && !plain(next() - 17)))
				return {};
			while (at < from.size())
			{
				const u32 first = next();
				u32 copied, back, last = first;
				if (first < 16 && !between)
				{
					if (!plain(length(first, 15) + 3))
						return {};
					between = 4;
					continue;
				}
				if (first < 16)
				{
					copied = between == 4 ? 3 : 2;
					back = (first >> 2) + (next() << 2) + (between == 4 ? 0x801 : 1);
				}
				else if (first < 64)
				{
					const bool far = first < 32;
					copied = length(first & (far ? 7 : 31), far ? 7 : 31) + 2;
					last = next();
					back = (far ? (first & 8) << 11 : 1) + (last >> 2) + (next() << 6);
					if (far && !back)
						return to.size() == size ? to : Buffer{};
					back += far ? 0x4000 : 0;
				}
				else
				{
					copied = (first >> 5) + 1;
					back = (first >> 2 & 7) + (next() << 3) + 1;
				}
				if (back > to.size() || copied > size - to.size())
					return {};
				for (; copied; copied--)
					to.push_back(to[to.size() - back]);
				if (!plain(last & 3))
					return {};
			}
			return {};
		}

		/// Unpacks a file: its size, and blocks that each have their two sizes before them.
		Buffer Unpack(Bytes from)
		{
			constexpr u32 MOST = 512000;
			Buffer to;
			for (size_t at = 4; from.size() >= at + 8;)
			{
				const u32 size = Word(&from[at]), packed = Word(&from[at + 4]);
				at += 8;
				if (!size)
					break;
				if (size > MOST || packed > from.size() - at)
					return {};
				const Buffer block = packed == size ? Buffer(from.begin() + at, from.begin() + at + size) : UnpackBlock(from.subspan(at, packed), size);
				if (block.empty())
					return {};
				to.insert(to.end(), block.begin(), block.end());
				at += packed;
			}
			return to;
		}

		/// The file with the pictures that the display always needs. It is made of blocks, each packed on its own.
		constexpr Extent PICTURES = {11858, 651264, 0x2d14863c};

		/// One of them as it is in the unpacked file: 16 or 256 colours, from the lowest row up.
		struct Sheet
		{
			const char* name;
			int width, height, depth;
			u32 pixels, palette;
			bool clear; // its colours have a fourth byte for how solid they are
		};
		constexpr Sheet LETTERS = {"letters", 256, 128, 4, 0x15f77, 0x42ed, false}, HEADLINE = {"headline", 256, 256, 4, 0x1ac57, 0x4321, false};
		constexpr Sheet THINGS_SHEET = {"things", 256, 256, 8, 0x28a73, 0x4401, true}, FACES = {"faces", 256, 256, 8, 0x38e07, 0x4805, true};

		struct Picture
		{
			int width = 0, height = 0;
			std::vector<u32> pixels;
		};

		Picture Decoded(Bytes file, const Sheet& s)
		{
			const size_t size = size_t(s.width) * s.height * s.depth / 8, entry = s.clear ? 4 : 3, colors = (size_t(1) << s.depth) * entry;
			if (file.size() < s.pixels + size || file.size() < s.palette + colors)
				return {};
			Picture to{s.width, s.height, std::vector<u32>(s.width * s.height)};
			for (int y = 0; y < s.height; y++)
			{
				for (int x = 0; x < s.width; x++)
				{
					const int at = (s.height - 1 - y) * s.width + x;
					const u32 n = s.depth == 8 ? file[s.pixels + at] : file[s.pixels + at / 2] >> (at % 2 ? 0 : 4) & 15;
					const u8* const c = &file[s.palette + n * entry];
					to.pixels[y * s.width + x] = u32(c[entry - 1]) << 24 | c[2] << 16 | c[1] << 8 | c[0];
				}
			}
			return to;
		}

		/// Where a character is on its sheet, in pixels. One with a width or a height below zero is drawn
		/// the other way round, as the 9 is a 6 on the sheet.
		struct Cut
		{
			float x, y, w, h;
		};

		constexpr u32 CHARACTERS_OF_A_SHEET = 256;

		/// The places of all characters of a sheet, by the font's own table in the unpacked file.
		std::vector<Cut> CutsOf(Bytes file, u32 table, u32 size, const Sheet& sheet)
		{
			constexpr u32 HEAD = 12, ENTRY = 20;
			std::vector<Cut> cuts(CHARACTERS_OF_A_SHEET);
			if (file.size() < table + size || std::memcmp(&file[table], "FONTDESC", 8))
				return {};
			for (u32 at = table + HEAD; at + ENTRY <= table + size; at += ENTRY)
			{
				const u32 number = Word(&file[at]);
				float edge[4];
				std::memcpy(edge, &file[at + 4], sizeof(edge));
				if (number >= cuts.size() || std::ranges::any_of(edge, [](float v) { return !(v >= -0.1f && v <= 1.1f); }))
					continue;
				// The game counts from the lower edge. One of the fonts begins a row above its sheet.
				const float left = std::min(edge[0], edge[2]) * sheet.width, right = std::max(edge[0], edge[2]) * sheet.width;
				const float top = (1 - std::max(edge[1], edge[3])) * sheet.height, low = (1 - std::min(edge[1], edge[3])) * sheet.height;
				cuts[number] = {left, top, edge[0] > edge[2] ? left - right : right - left, edge[1] > edge[3] ? top - low : low - top};
			}
			return cuts;
		}

		/// How the panel has a font: each character in a cell of its own, larger, white with smooth edges.
		struct Font
		{
			Sheet sheet;
			u32 table, size;
			std::string_view characters;
			int width, height; // of a cell, in the font's pixels
		};
		constexpr int LETTER_COLUMNS = 16, LARGER = 4;
		constexpr Font SMALL = {LETTERS, 0x19f7b, 3256, "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz.,:-/!?'&\"()\xef\xe9", 16, 24};
		constexpr Font LARGE = {HEADLINE, 0x22c5b, 3156, "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ.:-/!?'\"", 28, 36};

		bool PublishLetters(Bytes file, const Font& font, const Publish& publish)
		{
			const Picture from = Decoded(file, font.sheet);
			const std::vector<Cut> cuts = CutsOf(file, font.table, font.size, font.sheet);
			if (from.pixels.empty() || cuts.empty())
				return false;
			const int rows = (static_cast<int>(font.characters.size()) + LETTER_COLUMNS - 1) / LETTER_COLUMNS;
			const int width = LETTER_COLUMNS * font.width * LARGER, height = rows * font.height * LARGER;
			std::vector<u32> sheet(width * height, 0x00ffffff);
			for (size_t i = 0; i < font.characters.size(); i++)
			{
				const Cut& cut = cuts[static_cast<u8>(font.characters[i])];
				const int left = static_cast<int>(std::lround(cut.x)), top = static_cast<int>(std::lround(cut.y));
				const int w = std::min(static_cast<int>(std::lround(std::abs(cut.w))), font.width), h = std::min(static_cast<int>(std::lround(std::abs(cut.h))), font.height);
				const auto ink = [&](int x, int y) {
					x = cut.w < 0 ? w - 1 - x : x;
					y = cut.h < 0 ? h - 1 - y : y;
					return x < 0 || y < 0 || x >= w || y >= h || left + x < 0 || top + y < 0 || left + x >= from.width || top + y >= from.height ? 0.0f :
																													 static_cast<float>(from.pixels[(top + y) * from.width + left + x] & 0xff);
				};
				u32* const cell = &sheet[i / LETTER_COLUMNS * font.height * LARGER * width + i % LETTER_COLUMNS * font.width * LARGER];
				for (int y = 0; y < h * LARGER; y++)
				{
					for (int x = 0; x < w * LARGER; x++)
					{
						// Between the middles of four pixels, with the edge where the letter covers a half.
						const float fx = (x + 0.5f) / LARGER - 0.5f, fy = (y + 0.5f) / LARGER - 0.5f;
						const int px = static_cast<int>(std::floor(fx)), py = static_cast<int>(std::floor(fy));
						const float part_x = fx - px, part_y = fy - py;
						const float covered = (ink(px, py) * (1 - part_x) + ink(px + 1, py) * part_x) * (1 - part_y) +
						                      (ink(px, py + 1) * (1 - part_x) + ink(px + 1, py + 1) * part_x) * part_y;
						const float alpha = std::clamp((covered - 128) * 2.5f + 128, 0.0f, 255.0f);
						cell[y * width + x] = static_cast<u32>(alpha) << 24 | 0xffffff;
					}
				}
			}
			return publish(font.sheet.name, width, height, -1, sheet);
		}

		bool ReadBeyondGoodAndEvilDisc(const SectorReader& read, s32, const Publish& publish)
		{
			const Buffer file = Unpack(Read(read, PICTURES));
			std::vector<Cut> cuts = CutsOf(file, 0x38a77, 876, THINGS_SHEET);
			const std::vector<Cut> faces = CutsOf(file, 0x48e0b, 616, FACES);
			if (cuts.empty() || faces.empty())
				return false;
			cuts.insert(cuts.end(), faces.begin(), faces.end());
			for (Cut& cut : cuts)
				cut = {std::max(cut.x, 0.0f), std::max(cut.y, 0.0f), std::abs(cut.w), std::abs(cut.h)};
			const auto sheet = [&](const Sheet& s) {
				const Picture p = Decoded(file, s);
				return !p.pixels.empty() && publish(s.name, p.width, p.height, -1, p.pixels);
			};
			return PublishNumbers(publish, "cuts", cuts) && sheet(FACES) && sheet(THINGS_SHEET) && PublishLetters(file, SMALL, publish) &&
				   PublishLetters(file, LARGE, publish);
		}

		// ---- The game's own display ----

		/// The game has a list of the objects to draw, and makes it again when something asks for that. An object with bit 1 of its
		/// flags is in it already and is passed over, and here one with bit 13 is too, which the game never uses. Its other way to
		/// hide something is bit 21, which is left to its own scripts.
		///     andi v1, a0, 2        andi v1, a0, 0x2002
		std::vector<Switch> BeyondGoodAndEvilSwitches(const Memory& m)
		{
			constexpr u32 all = 0xffffffff, HIDE = 0x2000, OBJECT = 0xa0110270;
			constexpr Switch test[] = {{Bit(Item::Health), 0x1c8c1c, all, 0x30832002, 0x30830002}};
			std::vector<Switch> switches = FixedSwitches(m, test);
			const u32 drawn = m.Object(0x71efc0);
			if (switches.empty() || !drawn)
				return {};
			// The two rows of hearts, of which the second is that of the one who is with her.
			for (const u32 hearts : {0xbc65acu, 0xbc65a8u})
			{
				const u32 object = m.Object(hearts);
				if (!object || m.Read(object + 0x24) != OBJECT)
					return {};
				const bool off = m.Read(object + 4) & HIDE;
				switches.push_back({Bit(Item::Health), object + 4, HIDE, HIDE, 0, off, object + 0x14, {{{drawn + 8, all, 1}}}});
			}
			return switches;
		}
	} // namespace

	constexpr Panel BeyondGoodAndEvilPanel = {
		.read = ReadBeyondGoodAndEvil,
		.memory = MADE,
		.disc = ReadBeyondGoodAndEvilDisc,
		.switches = BeyondGoodAndEvilSwitches,
	};
} // namespace GamePanels

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Sly Cooper and the Thievius Raccoonus (US) and Sly Raccoon (Europe).

#include "GamePanels/SlyCooperFrame.h"
#include "panels/SlyCooper/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <string>

namespace GamePanels
{
	namespace
	{
		struct Program
		{
			u32 screen, leaving, stopped, place, level, progress, maps;
			u32 levels, row_size, worlds, names, name_count;
			u32 gates, moves, chosen, fonts, font_class;
			u32 classes; // The class tables move together.
			u32 draw, nothing, draw_clock, draw_boss;
			u32 tail, clock, boss; // The European counters have a larger text buffer before their values.
			u32 counters[10];
		};

		constexpr Program US = {
			0x275bc4, 0x275f84, 0x262c6c, 0x275bf0, 0x275710, 0x2623c0, 0x26fa6c,
			0x247b10, 0x2c, 0x274430, 0, 0,
			0x275fc8, 0x274f38, 0x274f74, 0x262268, 0x24a220,
			0, 0x1ab198, 0x1aa8a8, 0x1ab710, 0x1ac0e8,
			0, 0x26e760, 0x26e248,
			{0x26d0c8, 0x26d348, 0x26d5c8, 0x26d848, 0x26dac8, 0x26dd48, 0x26dfc8, 0x26e4e0, 0x272430, 0x2726b0}};
		constexpr Program EUROPE = {
			0x27f334, 0x27f704, 0x263ed4, 0x27f360, 0x27ee80, 0x2636f0, 0x274ddc,
			0x249190, 0xac, 0x27db80, 0x27ed80, 0x27ee8c,
			0x27f748, 0x27e688, 0x27e6c4, 0x263578, 0x24ca50,
			0x1500, 0x1abf98, 0x1ab6a0, 0x1ac528, 0x1acee0,
			0x310, 0x272360, 0x271828,
			{0x26f138, 0x26f6c8, 0x26fc58, 0x2701e8, 0x270778, 0x270d08, 0x271298, 0x271dd0, 0x2793c0, 0x279950}};

		constexpr u32 PLAYING = 3, MAP_OPEN = 7; // between them are the pause menu, and its opening and closing
		constexpr u32 IN_FILM = 2;
		constexpr u32 ON_TITLE = 1;

		// What the game saves has a block for each world, that of Paris first, and in it one for each level.
		constexpr u32 WORLD = 0x10, WORLD_SIZE = 0x44c, LEVEL_SIZE = 0x78;
		constexpr u32 LEVEL_BEST = 8, LEVEL_BOTTLES = 0x64;
		constexpr u32 WORLD_KEYS = 0x438, WORLD_VAULTS = 0x43c, WORLD_SPRINTS = 0x440, WORLD_FLAGS = 0x448;
		constexpr u32 WORLD_WON = 0x20;

		// The game's table of its levels: the number (the world in the upper byte), the name, and what there is to get, with the
		// same bits as in what it saves.
		constexpr u32 LEVEL_ROWS = 46;
		constexpr u32 ROW_NAME = 4, ROW_HAS = 8;
		constexpr u32 THINGS = THIEF_KEY | THIEF_VAULT | THIEF_SPRINT;

		constexpr u32 HIDEOUT = 4; // the number of the hideout among the levels of Paris

		// What the game writes at the edges of its screen are objects of one kind.
		constexpr u32 SHOWN = 0x250, VALUE = 0x264, OF_HOW_MANY = 0x268;
		constexpr u32 DRAWS = 0x24; // in the table of functions that each class of them has

		/// One that only some levels have.
		struct Extra
		{
			u32 functions;
			s32 sign; // the letter that its icon has in the level's own font
			bool has_most; // it counts up to something
			s32 most; // what that is when it is always the same, or 0
		};

		constexpr Extra EXTRAS[] = {
			{0x217f70, 'V', true, 0},
			{0x217fc0, 'N', true, 0},
			{0x2180b0, 'F', true, 0},
			{0x218010, 'N', false, 0},
			{0x218060, 'V', true, 0},
			{0x218100, 'd', true, 0},
			{0x218150, THIEF_HEALTH, true, 5},
			{0x2181a0, 'F', true, 5},
			{0x218240, 'V', true, 60},
			{0x218290, 'N', true, 60},
		};
		static_assert(std::size(EXTRAS) == std::size(US.counters));
		constexpr u32 CLOCK_FUNCTIONS = 0x218510, BOSS_FUNCTIONS = 0x2182e0;

		/// Fills in what the level counts of its own.
		void ReadExtras(const Program& p, const Memory& m, Frame& f)
		{
			u32 count = 0;
			const auto add = [&](s32 sign, s32 value, s32 most) {
				if (count >= THIEF_EXTRAS)
					return;
				SlyCooperFrame panel{f};
				panel.extraSign(count) = sign;
				panel.extraValue(count) = value;
				panel.extraMost(count) = most;
				count++;
			};
			for (u32 i = 0; i < std::size(EXTRAS); i++)
			{
				const Extra& e = EXTRAS[i];
				const u32 object = p.counters[i] + p.tail;
				const u32 value = m.Object(object + VALUE);
				if (!value || !m.Read(object + SHOWN))
					continue;
				const u32 most = e.has_most && !e.most ? m.Object(object + OF_HOW_MANY) : 0;
				const s32 now = m.Read<s32>(value), of = most ? m.Read<s32>(most) : e.most;
				if (now >= 0 && now <= 9999 && of >= 0 && of <= 9999)
					add(e.sign, now, of);
			}
			const u32 clock = p.clock + p.tail, boss = p.boss + p.tail;
			const float seconds = std::abs(m.Read<float>(clock + 0x268));
			if (m.Read(clock + SHOWN) && seconds < 6000)
				add(THIEF_CLOCK, static_cast<s32>(seconds * 10), 0);
			const float left = m.Read<float>(boss + 0x278);
			if (m.Read(boss + SHOWN) && left >= 0 && left <= 1)
				add(THIEF_BOSS, static_cast<s32>(std::ceil(left * 100)), std::clamp(m.Read<s32>(boss + 0x26c), 0, THIEF_BOSS_LIVES));
		}

		/// The best time of a sprint in tenths of a second, or 0 when it cannot be one.
		u32 BestTime(float seconds)
		{
			return seconds > 0 && seconds < 3600 ? static_cast<u32>(seconds * 10) : 0;
		}

		/// Whether the game's map shows a level, by the rules of the game's own function for that: the levels that the player has been
		/// to, and those behind the open doors of the world's middle level.
		bool IsOpen(u32 world, u32 level, bool visited, bool middle, bool gate)
		{
			if (visited || level < 2 || world == THIEF_WORLDS)
				return visited;
			const u32 first_behind_gate = world == 1 ? 6 : 5;
			return level < first_behind_gate ? middle : level < 8 && gate;
		}

		/// Fills in what is done in each world, and how much of the whole game that is, as the pause menu shows it.
		void ReadWorlds(const Program& p, const Memory& m, u32 saved, Frame& f)
		{
			SlyCooperFrame panel{f};
			u32 done = 0, all = 0;
			const auto count = [&](bool is_done) {
				done += is_done;
				all++;
			};
			for (u32 w = 1; w <= THIEF_WORLDS; w++)
			{
				const u32 world = saved + WORLD + w * WORLD_SIZE, flags = m.Read(world + WORLD_FLAGS);
				const bool middle = m.Read(world + LEVEL_SIZE) & THIEF_VISITED;
				const bool gate = middle && flags & m.Read(p.gates + w * 4);
				const auto amount = [&](u32 at) { return u32(std::clamp(m.Read<s32>(world + at), 0, 99)); };
				panel.setKnown(w - 1, flags & THIEF_KNOWN);
				panel.setGate(w - 1, gate);
				panel.setKeys(w - 1, amount(WORLD_KEYS));
				panel.setVaults(w - 1, amount(WORLD_VAULTS));
				panel.setSprints(w - 1, amount(WORLD_SPRINTS));
				count(flags & WORLD_WON);
				for (u32 l = 0; l < THIEF_LEVELS; l++)
				{
					const u32 level = world + l * LEVEL_SIZE, state = m.Read(level) & (THIEF_VISITED | THINGS);
					const u32 index = (w - 1) * THIEF_LEVELS + l;
					panel.setEarned(index, state);
					if (state & THIEF_SPRINT)
						panel.setBest(index, BestTime(m.Read<float>(level + LEVEL_BEST)));
					if (IsOpen(w, l, state & THIEF_VISITED, middle, gate))
						panel.setOpen(index, true);
				}
			}
			for (u32 row = 0; row < LEVEL_ROWS; row++)
			{
				const u32 at = p.levels + row * p.row_size, number = m.Read(at), has = m.Read(at + ROW_HAS) & THINGS;
				const u32 w = number >> 8, l = number & 0xff;
				if (w < 1 || w > THIEF_WORLDS || l >= THIEF_LEVELS)
					continue;
				const u32 index = (w - 1) * THIEF_LEVELS + l;
				panel.setOffered(index, panel.offered(index) | has);
				const u32 value = panel.earned(index);
				count(value & THIEF_VISITED);
				for (const u32 thing : {THIEF_KEY, THIEF_VAULT, THIEF_SPRINT})
				{
					if (has & thing)
						count(value & thing);
				}
			}
			if (done)
				panel.progress() = std::max<s32>(done * 100 / all, 1);
		}

		template <const Program& p>
		bool ReadSlyCooper(const Memory& m, Frame& f)
		{
			SlyCooperFrame panel{f};
			const u32 level = m.Object(p.level), saved = m.Object(p.progress), screen = m.Read(p.screen);
			if (!level || !saved || m.Read(p.leaving) != 0 || screen < PLAYING || screen > MAP_OPEN || m.Read(p.stopped) & IN_FILM ||
				m.Read(p.place) == ON_TITLE)
				return false;

			const u32 world = m.Read(saved + 0x19d8), room = m.Read(saved + 0x19dc);
			if (world > THIEF_WORLDS || room >= THIEF_LEVELS)
				return false;
			panel.scene() = world || room != HIDEOUT ? world : THIEF_HIDEOUT;
			panel.room() = room;

			panel.lives() = m.Read<s32>(saved + 0x19e0);
			panel.charms() = m.Read<s32>(saved + 0x19e4);
			panel.money() = m.Read<s32>(saved + 0x19e8);
			panel.bottles() = m.Read<s32>(saved + WORLD + world * WORLD_SIZE + room * LEVEL_SIZE + LEVEL_BOTTLES);
			panel.bottlesCap() = m.Read<s32>(level + 0x2300);
			if (panel.lives() < 0 || panel.lives() > 999 || panel.charms() < 0 || panel.charms() > 9 || panel.money() < 0 || panel.money() > 9999 ||
				panel.bottlesCap() < 0 || panel.bottlesCap() > 999 || panel.bottles() < 0 || panel.bottles() > panel.bottlesCap())
				return false;

			if (!m.Read(level + 0x2354))
				panel.money() = -1;

			// The moves on the triangle button: the player has them out of the vaults, and a level can forbid some.
			const u32 learned = m.Read(saved + 0x19f0) & m.Read(level + 0x235c);
			for (u32 i = 0; i < THIEF_MOVES; i++)
				panel.setLearned(i, (learned & m.Read(p.moves + i * 4)) != 0);
			const s32 chosen = m.Read<s32>(p.chosen);
			panel.selected() = chosen >= 0 && chosen < THIEF_MOVES && panel.learned(chosen) ? chosen : -1;

			ReadWorlds(p, m, saved, f);
			ReadExtras(p, m, f);
			return true;
		}

		/// The function that draws makes way for one that only returns a number, in the classes of the counters, of the clock, of a boss's
		/// bar and of what else a level counts.
		template <const Program& p>
		std::vector<Switch> SlyCooperSwitches(const Memory& m)
		{
			constexpr u32 draw = p.draw, nothing = p.nothing;
			std::vector<Switch> words = {
				{Bit(Item::Health), p.classes + 0x217e30 + DRAWS, ~0u, nothing, draw, true},
				{Bit(Item::Goal), p.classes + 0x217e80 + DRAWS, ~0u, nothing, draw, true},
				{Bit(Item::Score), p.classes + 0x217ed0 + DRAWS, ~0u, nothing, draw, true},
				{Bit(Item::Score), p.classes + 0x2181f0 + DRAWS, ~0u, nothing, draw, true}, // how much is done, in the pause menu
				{Bit(Item::Money), p.classes + 0x217f20 + DRAWS, ~0u, nothing, draw, true},
				{Bit(Item::Clock), p.classes + CLOCK_FUNCTIONS + DRAWS, ~0u, nothing, p.draw_clock, true},
				{Bit(Item::Foe), p.classes + BOSS_FUNCTIONS + DRAWS, ~0u, nothing, p.draw_boss, true},
			};
			for (const Extra& e : EXTRAS)
				words.push_back({Bit(Item::Goal), p.classes + e.functions + DRAWS, ~0u, nothing, draw, true});
			return FixedSwitches(m, words);
		}

		// ---- Pictures ----

		// The game keeps all of its pictures as it loads them, with the lowest row first, and describes each by its size, how many
		// bytes it has and where they are. A palette is described by where it is.

		/// What comes before the colours and pixels of a picture in the data that is copied.
		struct Copied
		{
			u32 width, height, depth; // all 0 for one that is not there
		};

		void Append(Buffer& data, const void* from, size_t size)
		{
			const size_t at = data.size();
			data.resize(at + size);
			std::memcpy(data.data() + at, from, size);
		}

		/// Copies a picture. False, with nothing added, when what describes it does not hold together.
		bool GatherPicture(const Memory& m, u32 bitmap, u32 palette, Buffer& data)
		{
			Copied picture = {m.Read<u16>(bitmap), m.Read<u16>(bitmap + 2), 0};
			const u32 size = m.Read(bitmap + 0xc), pixels = m.Object(bitmap + 0x10), colours = m.Object(palette + 8);
			const u32 area = picture.width * picture.height;
			if (!area || picture.width > 512 || picture.height > 512 || (size != area && size != area / 2) || !pixels || !colours)
				return false;
			picture.depth = size == area ? 8 : 4;
			const u32 colours_size = 4 << picture.depth;
			if (size > MEMORY_SIZE - pixels)
				return false;
			Append(data, &picture, sizeof(picture));
			Append(data, &m.bytes[colours], colours_size);
			Append(data, &m.bytes[pixels], size);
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
		};

		/// The next picture in copied data, the right way up. Without pixels when it is not there.
		Image NextImage(Reader& r)
		{
			const Copied from = r.Next<Copied>();
			Image image;
			if (!from.depth)
				return image;
			const Bytes palette = r.Take(4 << from.depth), pixels = r.Take(from.width * from.height * from.depth / 8);
			const Texture texture = {"", int(from.width), int(from.height), int(from.depth), Layout::Linear, 0, 0};
			Decode(texture, pixels, palette, [&](const char*, int width, int height, int, const std::vector<u32>& upside_down) {
				image = {width, height, {}};
				for (int y = height; y-- > 0;)
					image.pixels.insert(image.pixels.end(), upside_down.begin() + y * width, upside_down.begin() + (y + 1) * width);
				return true;
			});
			return image;
		}

		// ---- The maps ----

		// The map of a world is a flat picture in the game's space, and one more for each level that lies on it, in its colours. They
		// are objects like all others, each a rectangle of four corners that stands upright and faces the camera. Two of its axes
		// count: across, which the game counts from right to left, and up.

		constexpr u32 MAP_CLASS = 0x221020, PICTURE_CLASS = 0x217498, PLACE_CLASS = 0x2177c0;
		constexpr u32 PARTS_AT = 0x2f8, PART_SIZE = 0x34;

		u32 Object(const Memory& m, u32 pointer, u32 kind)
		{
			const u32 object = m.Object(pointer);
			return object && m.Read(object) == kind ? object : 0;
		}

		struct Rectangle
		{
			float across, up; // its middle
			float half_width, half_height;

			bool Holds() const
			{
				const auto fits = [](float v) { return std::abs(v) < 1e6f; };
				return fits(across) && fits(up) && half_width > 1 && half_width < 5000 && half_height > 1 && half_height < 5000;
			}
		};

		/// Where a picture of the map is, from the data that the game sends to draw it.
		Rectangle PlaceOf(const Memory& m, u32 object)
		{
			constexpr u32 corners = 0x104, four_corners = 0x6c04c026;
			const u32 mesh = m.Read(object + 0x238) == 1 ? m.Object(object + 0x240) : 0;
			if (!mesh || m.Read(mesh + corners) != four_corners)
				return {};
			return {-m.Read<float>(object + 0x144), m.Read<float>(object + 0x148), -m.Read<float>(mesh + corners + 12),
				m.Read<float>(mesh + corners + 8)};
		}

		/// Copies the picture on such an object.
		bool GatherPart(const Memory& m, u32 object, Buffer& data)
		{
			const u32 look = m.Object(m.Object(object + 0x23c) + 0xb8), texture = m.Object(look + 0x14);
			return GatherPicture(m, m.Object(m.Object(texture + 0xc)), m.Object(m.Object(texture + 0x10)), data);
		}

		/// Copies one world's map: for each of its parts the row of numbers for the page, and the pictures.
		bool GatherMap(const Program& p, const Memory& m, u32 world, Buffer& data)
		{
			const u32 map = Object(m, p.maps + world * 4, p.classes + MAP_CLASS);
			const u32 first = map ? Object(m, map + PARTS_AT + 4, p.classes + PICTURE_CLASS) : 0;
			// The picture of the whole world has those of the levels on it.
			const u32 whole = first ? Object(m, first + 0x18, p.classes + PICTURE_CLASS) : 0;
			const Rectangle all = whole ? PlaceOf(m, whole) : Rectangle();
			if (!all.Holds())
				return false;
			const size_t start = data.size();
			Append(data, &world, sizeof(world));
			std::array<std::array<float, 6>, THIEF_PARTS> places{};
			const size_t places_at = data.size();
			Append(data, &places, sizeof(places));
			if (!GatherPart(m, whole, data))
			{
				data.resize(start);
				return false;
			}
			for (u32 i = 0; i < THIEF_PARTS; i++)
			{
				const u32 slot = map + PARTS_AT + i * PART_SIZE;
				const u32 part = Object(m, slot + 0xc, p.classes + PICTURE_CLASS), mark = Object(m, slot + 0x14, p.classes + PLACE_CLASS);
				const Rectangle at = part ? PlaceOf(m, part) : Rectangle();
				if (!at.Holds() || !GatherPart(m, part, data))
				{
					constexpr Copied none = {};
					Append(data, &none, sizeof(none));
					continue;
				}
				const float left = at.across - all.across + all.half_width, down = all.up - at.up + all.half_height;
				const float wide = 500 / all.half_width, high = 500 / all.half_height;
				places[i] = {(left - at.half_width) * wide, (down - at.half_height) * high, (left + at.half_width) * wide,
					(down + at.half_height) * high};
				if (mark)
				{
					// This place is told in the space of the whole picture.
					places[i][4] = (m.Read<float>(mark + 0x48) + all.half_width) * wide;
					places[i][5] = (all.half_height - m.Read<float>(mark + 0x44)) * high;
				}
				for (float& v : places[i])
					v = v > -10000 && v < 10000 ? v : 0;
			}
			std::memcpy(data.data() + places_at, &places, sizeof(places));
			return true;
		}

		/// The map of the world that the player is in, or in the hideout those of all worlds.
		template <const Program& p>
		bool GatherMaps(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			data.reserve(3 << 20);
			for (u32 world = 1; world <= THIEF_WORLDS; world++)
				GatherMap(p, m, world, data);
			return !data.empty();
		}

		bool DrawMaps(Bytes data, const Publish& publish)
		{
			Reader r{data};
			while (!r.left.empty())
			{
				const char world = static_cast<char>('0' + r.Next<u32>());
				const auto places = r.Next<std::array<std::array<float, 6>, THIEF_PARTS>>();
				const Image whole = NextImage(r);
				if (!publish((std::string("world") + world).c_str(), whole.width, whole.height, -1, whole.pixels))
					return false;
				for (u32 i = 0; i < THIEF_PARTS; i++)
				{
					const Image part = NextImage(r);
					const std::string name = std::string("part") + world + "_" + std::to_string(i);
					if (!publish(name.c_str(), part.width, part.height, -1, part.pixels))
						return false;
				}
				if (!PublishNumbers(publish, (std::string("places") + world).c_str(), std::vector(places.begin(), places.end())))
					return false;
			}
			return true;
		}

		template <const Program& p>
		constexpr Drawing MAPS = {GatherMaps<p>, DrawMaps};

		// ---- Letters and icons ----

		// The game has its icons as letters of further fonts: the text's, the buttons', the counters', that of what there is to get, and
		// in some levels one more for what they have of their own.
		constexpr u32 FONT_COUNT = 5, ALWAYS_THERE = 4, MOST_LETTERS = 200;

		/// One letter of a font: its character, the style it is for, and where it is in the picture.
		struct Letter
		{
			u8 character, style;
			u16 x, y, width;
		};
		static_assert(sizeof(Letter) == 8);

		template <const Program& p>
		bool GatherFonts(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			for (u32 i = 0; i < FONT_COUNT; i++)
			{
				const u32 font = m.Object(p.fonts + i * 4), letters = m.Object(font + 0x7c), count = m.Read(font + 0x78);
				const u32 height = m.Read(font + 8);
				if (!font || m.Read(font + 0x4c) != p.font_class || !letters || count > MOST_LETTERS || height > 100 ||
					!GatherPicture(m, m.Object(font + 0x54), m.Object(font + 0x58), data))
					return i >= ALWAYS_THERE;
				Append(data, &height, sizeof(height));
				Append(data, &count, sizeof(count));
				Append(data, &m.bytes[letters], count * sizeof(Letter));
			}
			return true;
		}

		/// Copies a letter to a place in another picture that has room for it. What is outside of the font's picture is left out.
		void Put(const Image& from, const Letter& letter, int height, Image& to, int left, int top)
		{
			for (int y = 0; y < std::min(height, from.height - letter.y); y++)
			{
				for (int x = 0; x < std::min<int>(letter.width, from.width - letter.x); x++)
					to.pixels[(top + y) * to.width + left + x] = from.pixels[(letter.y + y) * from.width + letter.x + x];
			}
		}

		/// A letter that is a picture, and the name that it gets as one.
		struct Icon
		{
			char letter;
			const char* name;
		};

		struct FontUse
		{
			std::span<const Icon> icons;
			const char* sheet = nullptr; // the name of a picture with letters side by side
			const char* characters = "";
			int width = 0; // of each letter's place in it
			const char* gold = nullptr; // the name of the sheet in the colour that the game gives to the second number of two
		};

		constexpr int LETTERS_IN_ROW = 16;
		constexpr Icon BUTTONS[] = {{'l', "l2"}, {'r', "r2"}, {'T', "triangle"}, {'a', "mask"}};
		constexpr Icon COUNTERS[] = {{'L', "sly"}, {'?', "bottle"}, {'h', "sprint"}, {'i', "nosprint"}, {'T', "own_T"}};
		constexpr Icon THINGS_TO_GET[] = {{'C', "coin"}, {'K', "keys"}, {'k', "key"}, {'l', "nokey"}, {'v', "vault"}, {'w', "novault"}};
		constexpr Icon OWN_THINGS[] = {{'N', "own_N"}, {'F', "own_F"}, {'V', "own_V"}, {'d', "own_d"}, {'s', "own_s"}, {'b', "own_b"},
			{'m', "own_m"}, {'r', "boss0"}, {'s', "boss1"}, {'t', "boss2"}, {'u', "boss3"}, {'v', "boss4"}};
		constexpr FontUse FONT_USES[FONT_COUNT] = {
			{{}, "letters", "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789!?'.,:-/%", 36},
			{BUTTONS},
			{COUNTERS, "digits", "0123456789/%:.", 38, "gold"},
			{THINGS_TO_GET},
			{OWN_THINGS},
		};

		bool DrawFonts(Bytes data, const Publish& publish)
		{
			Reader r{data};
			for (const FontUse* font_use = FONT_USES; !r.left.empty(); font_use++)
			{
				const FontUse& use = *font_use;
				const Image font = NextImage(r);
				const int height = r.Next<s32>();
				const u32 count = r.Next<u32>();
				std::vector<Letter> letters(count);
				for (Letter& letter : letters)
					letter = r.Next<Letter>();
				const auto find = [&](char character) {
					const auto found = std::ranges::find_if(letters, [&](const Letter& l) { return l.character == u8(character) && l.style == 0; });
					return found == letters.end() ? Letter() : *found;
				};
				if (use.sheet)
				{
					const int all = static_cast<int>(std::string_view(use.characters).size()), rows = (all + LETTERS_IN_ROW - 1) / LETTERS_IN_ROW;
					Image sheet = {LETTERS_IN_ROW * use.width, rows * height, {}};
					sheet.pixels.resize(sheet.width * sheet.height);
					for (int i = 0; i < all; i++)
					{
						Letter letter = find(use.characters[i]);
						letter.width = std::min<u16>(letter.width, use.width);
						Put(font, letter, height, sheet, i % LETTERS_IN_ROW * use.width, i / LETTERS_IN_ROW * height);
					}
					if (!publish(use.sheet, sheet.width, sheet.height, -1, sheet.pixels))
						return false;
					if (use.gold)
					{
						// The black edge around each letter stays black.
						for (u32& p : sheet.pixels)
							p = (p & 0xff000000) | (p >> 16 & 255) * 0xb2 / 255 << 16 | (p >> 8 & 255) * 0xa8 / 255 << 8 | (p & 255) * 0x3d / 255;
						if (!publish(use.gold, sheet.width, sheet.height, -1, sheet.pixels))
							return false;
					}
				}
				for (const auto& [character, name] : use.icons)
				{
					const Letter letter = find(character);
					if (letter.width > font.width)
						continue;
					Image icon = {letter.width, height, {}};
					icon.pixels.resize(icon.width * icon.height);
					Put(font, letter, height, icon, 0, 0);
					if (!publish(name, icon.width, icon.height, -1, icon.pixels))
						return false;
				}
			}
			return true;
		}

		template <const Program& p>
		constexpr Drawing LETTERS = {GatherFonts<p>, DrawFonts};

		// ---- Names ----

		using Name = std::array<char, THIEF_NAME>;

		/// Copies the names of the worlds and then those of the levels, with Paris and the hideout at the end.
		template <const Program& p>
		bool GatherNames(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			std::array<Name, THIEF_WORLDS * (1 + THIEF_LEVELS) + 2> names{};
			const auto copy = [&](u32 pointer, Name& name) {
				if (p.names)
				{
					// Sly Raccoon uses an index into the current language's table of wide strings.
					const u32 table = m.Object(p.names), index = m.Read(pointer);
					if (!table || index >= m.Read(p.name_count) || index >= 4096)
						return;
					pointer = table + index * 4;
				}
				const u32 text = m.Object(pointer);
				for (u32 i = 0; text && i + 1 < THIEF_NAME; i++)
				{
					const u16 letter = p.names ? m.Read<u16>(text + i * 2) : m.Read<u8>(text + i);
					if (!letter)
						break;
					if (letter > 255)
					{
						name = {};
						return;
					}
					name[i] = static_cast<char>(letter);
				}
			};
			for (u32 w = 0; w < THIEF_WORLDS; w++)
				copy(p.worlds + (w + 1) * 4, names[w]);
			for (u32 row = 0; row < LEVEL_ROWS; row++)
			{
				const u32 at = p.levels + row * p.row_size, number = m.Read(at), w = number >> 8, l = number & 0xff;
				if (w >= 1 && w <= THIEF_WORLDS && l < THIEF_LEVELS)
					copy(at + ROW_NAME, names[THIEF_WORLDS + (w - 1) * THIEF_LEVELS + l]);
				else if (number == HIDEOUT - 1 || number == HIDEOUT)
					copy(at + ROW_NAME, names[names.size() - 2 + number - (HIDEOUT - 1)]);
			}
			Append(data, &names, sizeof(names));
			return names[0][0] != 0;
		}

		bool DrawNames(Bytes data, const Publish& publish)
		{
			std::vector<Name> names(data.size() / sizeof(Name));
			std::memcpy(names.data(), data.data(), names.size() * sizeof(Name));
			return PublishNumbers(publish, "names", names);
		}

		template <const Program& p>
		constexpr Drawing NAMES = {GatherNames<p>, DrawNames};

		constexpr Texture Drawn(const char* name, const Drawing& drawing)
		{
			return {name, 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &drawing};
		}

		// The page asks for the first again in each world.
		template <const Program& p>
		constexpr Texture SLY_COOPER_TEXTURES[] = {Drawn("maps", MAPS<p>), Drawn("letters", LETTERS<p>), Drawn("names", NAMES<p>)};

		template <const Program& p>
		constexpr Panel SLY = {
			.read = ReadSlyCooper<p>,
			.memory = SLY_COOPER_TEXTURES<p>,
			.switches = SlyCooperSwitches<p>,
		};
	} // namespace

	constexpr Panel SlyCooperPanel = SLY<US>;
	constexpr Panel SlyRaccoonPanel = SLY<EUROPE>;
} // namespace GamePanels

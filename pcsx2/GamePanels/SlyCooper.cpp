// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Sly Cooper and the Thievius Raccoonus, the US disc.

#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace GamePanels
{
	namespace
	{
		constexpr u32 SCREEN = 0x275bc4; // which of its screens the game is on
		constexpr u32 PLAYING = 3, MAP_OPEN = 7; // between them are the pause menu, and its opening and closing
		constexpr u32 LEAVING = 0x275f84; // not 0 from the wish to go to another level until that begins
		constexpr u32 STOPPED = 0x262c6c; // bits for what the player cannot do now
		constexpr u32 IN_FILM = 2; // open the pause menu
		constexpr u32 LEVEL = 0x275710; // the running level
		constexpr u32 PROGRESS = 0x2623c0; // what the game saves
		constexpr u32 WORLD_MAPS = 0x26fa6c; // a pointer for each world, the one of Paris first

		// What the game saves has a block for each world, that of Paris first, and in it one for each level.
		constexpr u32 WORLD = 0x10, WORLD_SIZE = 0x44c, LEVEL_SIZE = 0x78;
		constexpr u32 LEVEL_BEST = 8, LEVEL_BOTTLES = 0x64;
		constexpr u32 WORLD_KEYS = 0x438, WORLD_VAULTS = 0x43c, WORLD_SPRINTS = 0x440, WORLD_FLAGS = 0x448;
		constexpr u32 WORLD_WON = 0x20;

		// The game's table of its levels: the number (the world in the upper byte), the name, and what there is to get, with the
		// same bits as in what it saves.
		constexpr u32 LEVEL_TABLE = 0x247af0, LEVEL_ROW = 0x2c, LEVEL_ROWS = 46;
		constexpr u32 ROW_NUMBER = 0x20, ROW_NAME = 0x24, ROW_HAS = 0x28;
		constexpr u32 WORLD_NAMES = 0x274430;
		constexpr u32 THINGS = THIEF_KEY | THIEF_VAULT | THIEF_SPRINT;

		constexpr u32 HIDEOUT = 4; // the number of the hideout among the levels of Paris

		// What the game writes at the edges of its screen are objects of one kind.
		constexpr u32 SHOWN = 0x250, VALUE = 0x264, OF_HOW_MANY = 0x268;
		constexpr u32 DRAWS = 0x24; // in the table of functions that each class of them has

		/// One that only some levels have.
		struct Extra
		{
			u32 object, functions;
			char sign; // the letter that its icon has in the level's own font
			bool has_most; // it counts up to something
			s32 most; // what that is when it is always the same, or 0
		};

		constexpr Extra EXTRAS[] = {
			{0x26d348, 0x217fc0, 'N', true, 0},
			{0x26d5c8, 0x2180b0, 'F', true, 0},
			{0x26d848, 0x218010, 'N', false, 0},
			{0x26dac8, 0x218060, 'V', true, 0},
			{0x26dd48, 0x218100, 'd', true, 0},
			{0x26e4e0, 0x2181a0, 'F', true, 5},
			{0x272430, 0x218240, 'V', true, 60},
			{0x2726b0, 0x218290, 'N', true, 60},
		};
		constexpr u32 CLOCK = 0x26e760, CLOCK_FUNCTIONS = 0x218510;
		constexpr u32 BOSS = 0x26e248, BOSS_FUNCTIONS = 0x2182e0;

		/// Fills in what the level counts of its own.
		void ReadExtras(const Memory& m, Frame& f)
		{
			u32 count = 0;
			const auto add = [&](s32 sign, s32 value, s32 most) {
				if (count >= THIEF_EXTRAS)
					return;
				s32* const extra = &f[Points + THIEF_EXTRAS_AT + count++ * THIEF_EXTRA_SIZE];
				extra[0] = sign;
				extra[1] = value;
				extra[2] = most;
			};
			for (const Extra& e : EXTRAS)
			{
				const u32 value = m.Object(e.object + VALUE);
				if (!value || !m.Read(e.object + SHOWN))
					continue;
				const u32 most = e.has_most && !e.most ? m.Object(e.object + OF_HOW_MANY) : 0;
				const s32 now = m.Read<s32>(value), of = most ? m.Read<s32>(most) : e.most;
				if (now >= 0 && now <= 9999 && of >= 0 && of <= 9999)
					add(e.sign, now, of);
			}
			const float seconds = std::abs(m.Read<float>(CLOCK + 0x268));
			if (m.Read(CLOCK + SHOWN) && seconds < 6000)
				add(THIEF_CLOCK, static_cast<s32>(seconds * 10), 0);
			const float left = m.Read<float>(BOSS + 0x278);
			if (m.Read(BOSS + SHOWN) && left >= 0 && left <= 1)
				add(THIEF_BOSS, static_cast<s32>(std::ceil(left * 100)), std::clamp(m.Read<s32>(BOSS + 0x26c), 0, THIEF_BOSS_LIVES));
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
		void ReadWorlds(const Memory& m, u32 saved, Frame& f)
		{
			u32 done = 0, all = 0;
			const auto count = [&](bool is_done) {
				done += is_done;
				all++;
			};
			for (u32 w = 1; w <= THIEF_WORLDS; w++)
			{
				const u32 world = saved + WORLD + w * WORLD_SIZE, flags = m.Read(world + WORLD_FLAGS);
				const bool middle = m.Read(world + LEVEL_SIZE) & THIEF_VISITED;
				const bool gate = middle && flags & m.Read(0x275fc8 + w * 4);
				const auto amount = [&](u32 at) { return u32(std::clamp(m.Read<s32>(world + at), 0, 99)); };
				f[Points + THIEF_WORLDS_AT + w - 1] = s32((flags & THIEF_KNOWN) | (gate ? THIEF_GATE : 0) | amount(WORLD_KEYS) << 8 |
														   amount(WORLD_VAULTS) << 16 | amount(WORLD_SPRINTS) << 24);
				count(flags & WORLD_WON);
				for (u32 l = 0; l < THIEF_LEVELS; l++)
				{
					const u32 level = world + l * LEVEL_SIZE, state = m.Read(level) & (THIEF_VISITED | THINGS);
					u32& value = reinterpret_cast<u32&>(f[Points + (w - 1) * THIEF_LEVELS + l]);
					value = state;
					if (state & THIEF_SPRINT)
						value |= BestTime(m.Read<float>(level + LEVEL_BEST)) * THIEF_BEST;
					if (IsOpen(w, l, state & THIEF_VISITED, middle, gate))
						value |= THIEF_OPEN;
				}
			}
			for (u32 row = 0; row < LEVEL_ROWS; row++)
			{
				const u32 at = LEVEL_TABLE + row * LEVEL_ROW, number = m.Read(at + ROW_NUMBER), has = m.Read(at + ROW_HAS) & THINGS;
				const u32 w = number >> 8, l = number & 0xff;
				if (w < 1 || w > THIEF_WORLDS || l >= THIEF_LEVELS)
					continue;
				u32& value = reinterpret_cast<u32&>(f[Points + (w - 1) * THIEF_LEVELS + l]);
				value |= has * THIEF_HAS;
				count(value & THIEF_VISITED);
				for (const u32 thing : {THIEF_KEY, THIEF_VAULT, THIEF_SPRINT})
				{
					if (has & thing)
						count(value & thing);
				}
			}
			if (done)
				f[Progress] = done == all ? 100 : std::clamp<s32>(done * 100 / all, 1, 99);
		}

		bool ReadSlyCooper(const Memory& m, Frame& f)
		{
			const u32 level = m.Object(LEVEL), saved = m.Object(PROGRESS), screen = m.Read(SCREEN);
			if (!level || !saved || m.Read(LEAVING) != 0 || screen < PLAYING || screen > MAP_OPEN)
				return false;
			if (screen == PLAYING && m.Read(STOPPED) & IN_FILM)
				return false;

			const u32 world = m.Read(saved + 0x19d8), room = m.Read(saved + 0x19dc);
			if (world > THIEF_WORLDS || room >= THIEF_LEVELS)
				return false;
			f[Scene] = world || room != HIDEOUT ? world : THIEF_HIDEOUT;
			f[Room] = room;

			f[Lives] = m.Read<s32>(saved + 0x19e0);
			f[Charms] = m.Read<s32>(saved + 0x19e4);
			f[Money] = m.Read<s32>(saved + 0x19e8);
			f[Bottles] = m.Read<s32>(saved + WORLD + world * WORLD_SIZE + room * LEVEL_SIZE + LEVEL_BOTTLES);
			f[BottlesCap] = m.Read<s32>(level + 0x2300);
			if (f[Lives] < 0 || f[Lives] > 999 || f[Charms] < 0 || f[Charms] > 9 || f[Money] < 0 || f[Money] > 9999 ||
				f[BottlesCap] < 0 || f[BottlesCap] > 999 || f[Bottles] < 0 || f[Bottles] > f[BottlesCap])
				return false;

			if (!m.Read(level + 0x2354))
				f[Money] = -1;

			// The moves on the triangle button: the player has them out of the vaults, and a level can forbid some.
			const u32 learned = m.Read(saved + 0x19f0) & m.Read(level + 0x235c);
			for (u32 i = 0; i < THIEF_MOVES; i++)
				f[Powers] |= learned & m.Read(0x274f38 + i * 4) ? 1 << i : 0;
			const s32 chosen = m.Read<s32>(0x274f74);
			f[Selected] = chosen >= 0 && chosen < THIEF_MOVES && f[Powers] >> chosen & 1 ? chosen : -1;

			ReadWorlds(m, saved, f);
			ReadExtras(m, f);
			return true;
		}

		/// The function that draws makes way for one that only returns a number, in the classes of the four counters, of the clock, of a
		/// boss's bar and of what else a level counts.
		std::vector<Switch> SlyCooperSwitches(const Memory& m)
		{
			constexpr u32 draw = 0x1ab198, nothing = 0x1aa8a8;
			std::vector<Switch> words = {
				{Bit(Item::Health), 0x217e30 + DRAWS, ~0u, nothing, draw, true},
				{Bit(Item::Goal), 0x217e80 + DRAWS, ~0u, nothing, draw, true},
				{Bit(Item::Score), 0x217ed0 + DRAWS, ~0u, nothing, draw, true},
				{Bit(Item::Money), 0x217f20 + DRAWS, ~0u, nothing, draw, true},
				{Bit(Item::Clock), CLOCK_FUNCTIONS + DRAWS, ~0u, nothing, 0x1ab710, true},
				{Bit(Item::Foe), BOSS_FUNCTIONS + DRAWS, ~0u, nothing, 0x1ac0e8, true},
			};
			for (const Extra& e : EXTRAS)
				words.push_back({Bit(Item::Goal), e.functions + DRAWS, ~0u, nothing, draw, true});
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
			if (!bitmap || !palette || !area || area > 512 * 512 || (size != area && size != area / 2) || !pixels || !colours)
				return false;
			picture.depth = size == area ? 8 : 4;
			const u32 colours_size = 4 << picture.depth;
			if (size > MEMORY_SIZE - pixels || colours_size > MEMORY_SIZE - colours)
				return false;
			Append(data, &picture, sizeof(picture));
			Append(data, &m.bytes[colours], colours_size);
			Append(data, &m.bytes[pixels], size);
			return true;
		}

		/// Takes values out of copied data one after the other. Past the end they are 0, and `good` is false from there on.
		struct Reader
		{
			Bytes bytes;
			size_t at = 0;
			bool good = true;

			Bytes Take(size_t size)
			{
				good = good && size <= bytes.size() - at;
				const Bytes taken = good ? bytes.subspan(at, size) : Bytes();
				at += taken.size();
				return taken;
			}

			template <typename T>
			T Next()
			{
				T value{};
				const Bytes from = Take(sizeof(T));
				if (good)
					std::memcpy(&value, from.data(), sizeof(T));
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
			if ((from.depth != 4 && from.depth != 8) || from.width > 512 || from.height > 512)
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
			return look && texture && GatherPicture(m, m.Object(m.Object(texture + 0xc)), m.Object(m.Object(texture + 0x10)), data);
		}

		/// Copies one world's map: for each of its parts the row of numbers for the page, and the pictures.
		bool GatherMap(const Memory& m, u32 world, Buffer& data)
		{
			const u32 map = Object(m, WORLD_MAPS + world * 4, MAP_CLASS);
			const u32 first = map ? Object(m, map + PARTS_AT + 4, PICTURE_CLASS) : 0;
			// The picture of the whole world has those of the levels on it.
			const u32 whole = first ? Object(m, first + 0x18, PICTURE_CLASS) : 0;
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
				const u32 part = Object(m, slot + 0xc, PICTURE_CLASS), mark = Object(m, slot + 0x14, PLACE_CLASS);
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
		bool GatherMaps(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			data.reserve(3 << 20);
			for (u32 world = 1; world <= THIEF_WORLDS; world++)
				GatherMap(m, world, data);
			return !data.empty();
		}

		bool DrawMaps(Bytes data, const Publish& publish)
		{
			Reader r{data};
			while (r.good && r.at < data.size())
			{
				const char world = static_cast<char>('0' + r.Next<u32>());
				const auto places = r.Next<std::array<std::array<float, 6>, THIEF_PARTS>>();
				const Image whole = NextImage(r);
				if (whole.pixels.empty() || !publish((std::string("world") + world).c_str(), whole.width, whole.height, -1, whole.pixels))
					return false;
				for (u32 i = 0; i < THIEF_PARTS; i++)
				{
					const Image part = NextImage(r);
					const std::string name = std::string("part") + world + "_" + std::to_string(i);
					if (!part.pixels.empty() && !publish(name.c_str(), part.width, part.height, -1, part.pixels))
						return false;
				}
				if (!r.good || !PublishNumbers(publish, (std::string("places") + world).c_str(), std::vector(places.begin(), places.end())))
					return false;
			}
			return r.good;
		}

		constexpr Drawing MAPS = {GatherMaps, DrawMaps};

		// ---- Letters and icons ----

		// The game has its icons as letters of further fonts: the text's, the buttons', the counters', that of what there is to get, and
		// in some levels one more for what they have of their own.
		constexpr u32 FONTS = 0x262268, FONT_COUNT = 5, ALWAYS_THERE = 4, FONT_CLASS = 0x24a220, MOST_LETTERS = 200;

		/// One letter of a font: its character, the style it is for, and where it is in the picture.
		struct Letter
		{
			u8 character, style;
			u16 x, y, width;
		};
		static_assert(sizeof(Letter) == 8);

		bool GatherFonts(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			for (u32 i = 0; i < FONT_COUNT; i++)
			{
				const u32 font = m.Object(FONTS + i * 4), letters = m.Object(font + 0x7c), count = m.Read(font + 0x78), height = m.Read(font + 8);
				if (!font || m.Read(font + 0x4c) != FONT_CLASS || !letters || count > MOST_LETTERS ||
					!GatherPicture(m, m.Object(font + 0x54), m.Object(font + 0x58), data))
					return i >= ALWAYS_THERE;
				Append(data, &height, sizeof(height));
				Append(data, &count, sizeof(count));
				Append(data, &m.bytes[letters], count * sizeof(Letter));
			}
			return true;
		}

		/// Copies a letter to a place in another picture. What is outside of either is left out.
		void Put(const Image& from, const Letter& letter, int height, Image& to, int left, int top)
		{
			for (int y = 0; y < std::min(height, std::min(from.height - letter.y, to.height - top)); y++)
			{
				for (int x = 0; x < std::min<int>(letter.width, std::min(from.width - letter.x, to.width - left)); x++)
					to.pixels[(top + y) * to.width + left + x] = from.pixels[(letter.y + y) * from.width + letter.x + x];
			}
		}

		struct FontUse
		{
			const char* sheet; // the name of a picture with letters side by side, or null
			const char* characters;
			int width; // of each letter's place in it
			std::array<std::pair<char, const char*>, 9> icons; // letters that are pictures of their own
			const char* gold = nullptr; // the name of the sheet in the colour that the game gives to the second number of two
		};

		constexpr int LETTERS_IN_ROW = 16;
		constexpr FontUse FONT_USES[FONT_COUNT] = {
			{"letters", "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789!?'.,:-/%", 36, {}},
			{nullptr, "", 0, {{{'l', "l2"}, {'r', "r2"}, {'T', "triangle"}, {'a', "mask"}}}},
			{"digits", "0123456789/%:.", 38, {{{'L', "sly"}, {'?', "bottle"}, {'h', "sprint"}, {'i', "nosprint"}, {'T', "own_T"}}}, "gold"},
			{nullptr, "", 0, {{{'C', "coin"}, {'K', "keys"}, {'k', "key"}, {'l', "nokey"}, {'v', "vault"}, {'w', "novault"}}}},
			{nullptr, "", 0, {{{'N', "own_N"}, {'F', "own_F"}, {'V', "own_V"}, {'d', "own_d"},
									 {'r', "boss0"}, {'s', "boss1"}, {'t', "boss2"}, {'u', "boss3"}, {'v', "boss4"}}}},
		};

		bool DrawFonts(Bytes data, const Publish& publish)
		{
			Reader r{data};
			for (const FontUse& use : FONT_USES)
			{
				if (r.at == data.size() && &use == &FONT_USES[ALWAYS_THERE])
					break;
				const Image font = NextImage(r);
				const int height = r.Next<s32>();
				const u32 count = r.Next<u32>();
				std::vector<Letter> letters(std::min(count, MOST_LETTERS));
				for (Letter& letter : letters)
					letter = r.Next<Letter>();
				if (!r.good || font.pixels.empty() || height <= 0 || height > 100)
					return false;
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
					const Letter letter = name ? find(character) : Letter();
					if (!letter.width || letter.width > font.width)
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

		constexpr Drawing LETTERS = {GatherFonts, DrawFonts};

		// ---- Names ----

		using Name = std::array<char, THIEF_NAME>;

		/// Copies the names of the worlds and then those of the levels, with Paris and the hideout at the end.
		bool GatherNames(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			std::array<Name, THIEF_WORLDS * (1 + THIEF_LEVELS) + 2> names{};
			const auto copy = [&](u32 pointer, Name& name) {
				const u32 text = m.Object(pointer);
				// The last character stays 0.
				for (u32 i = 0; text && i + 1 < THIEF_NAME && (name[i] = m.Read<char>(text + i)); i++)
					;
			};
			for (u32 w = 0; w < THIEF_WORLDS; w++)
				copy(WORLD_NAMES + (w + 1) * 4, names[w]);
			for (u32 row = 0; row < LEVEL_ROWS; row++)
			{
				const u32 at = LEVEL_TABLE + row * LEVEL_ROW, number = m.Read(at + ROW_NUMBER), w = number >> 8, l = number & 0xff;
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

		constexpr Drawing NAMES = {GatherNames, DrawNames};

		constexpr Texture Drawn(const char* name, const Drawing& drawing)
		{
			return {name, 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &drawing};
		}

		// The page asks for the first again in each world.
		constexpr Texture SLY_COOPER_TEXTURES[] = {Drawn("maps", MAPS), Drawn("letters", LETTERS), Drawn("names", NAMES)};
	} // namespace

	constexpr Panel SLY_COOPER_PANEL = {
		.read = ReadSlyCooper,
		.memory = SLY_COOPER_TEXTURES,
		.switches = SlyCooperSwitches,
	};
} // namespace GamePanels

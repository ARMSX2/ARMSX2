// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// FlatOut 2, the US disc. The race, its drivers and the display are found through a few fixed pointers. The game loads all
// of its pictures by the names of their files, and keeps a list of them.

#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <optional>
#include <string_view>
#include <vector>

namespace GamePanels
{
	namespace
	{
		constexpr u32 GAME = 0x49dde4, RACE = 0x49f29c, DRIVERS = 0x41e028, TRACK = 0x4a264c;
		constexpr u32 MILES = 0x4ccc1c; // one of the player's options

		// In GAME, in RACE, in one of its entries, in a driver, in a car and in a display.
		constexpr u32 KIND = 0x6b0, STUNT = 0x6b4, NAMES = 0x7f8, NAMES_SIZE = 0x64;
		constexpr u32 LAPS = 0, ENTRIES = 4, OVER = 0x18, TIME = 0x20, ROUND = 0x28, ROUNDS = 0x30;
		constexpr u32 WHO = 0, DAMAGE = 0x2c, FINISHED = 0x38, OUT = 0x3c, LAST_HIT = 0x44, LAP = 0x48;
		constexpr u32 ATTEMPTS = 0x38, ATTEMPT_SIZE = 0x114; // in an entry of a stunt, for each round what was reached and the points
		constexpr u32 COLOUR = 0x4b0, DISPLAY = 0x4b8, SHOWS_DISPLAY = 0x4bc, CAR = 0x51c, NUMBER = 0x548, DRIVEN_BY = 0x54c, CLOCK = 0x590;
		constexpr u32 NAME = 0x5a4, HAS_MAP = 0x654, ANGLE = 0x6e4, FACE = 0xb58;
		constexpr u32 AHEAD = 0x1b0, STANDS = 0x1c0, NITRO = 0x5ac, ALL_NITRO = 0x5b0; // the last two in seconds
		constexpr u32 AIMED_AT = 0x178, SPEED_SHOWN = 0xb24, REVS_SHOWN = 0xb28, GEAR_SHOWN = 0xb2c;

		/// The game's own map of this course, on a square of the world, or 0. There is none in the arenas.
		u32 FindMap(const Memory& m)
		{
			const u32 track = m.Object(TRACK), map = track ? m.Object(track + 0x5098) : 0;
			return map && m.Read(map) == 1 ? map : 0;
		}

		/// The drivers of a race are in one list, and how they do in another one, with the first of them in front.
		struct Race
		{
			FlatOutEvent kind;
			u32 game, race, player, display;
			std::vector<u32> drivers, entries;
		};

		std::vector<u32> ReadList(const Memory& m, u32 list)
		{
			const u32 first = m.Object(list), end = m.Read(list + 4);
			std::vector<u32> all;
			for (u32 at = first; at && at < end && all.size() < FLATOUT_DRIVERS; at += 4)
				all.push_back(m.Object(at));
			return all;
		}

		/// The conditions under which the game draws its display, for one player who has all of the screen.
		std::optional<Race> FindRace(const Memory& m)
		{
			const u32 game = m.Object(GAME), drivers = m.Object(DRIVERS);
			Race r{m.Read<FlatOutEvent>(game + KIND), game, m.Object(RACE), 0, 0, {}, {}};
			const bool known = r.kind == FlatOutEvent::Race || r.kind == FlatOutEvent::Stunt || r.kind == FlatOutEvent::Derby;
			if (!game || !drivers || !r.race || !known || m.Read(r.race + OVER))
				return {};
			r.drivers = ReadList(m, drivers + 4);
			r.entries = ReadList(m, r.race + ENTRIES);
			constexpr u32 player = 1;
			u32 players = 0;
			for (const u32 driver : r.drivers)
			{
				if (!driver || !m.Object(driver + CAR))
					return {};
				if (m.Read(driver + DRIVEN_BY) == player && !players++)
					r.player = driver;
			}
			r.display = r.player ? m.Object(r.player + DISPLAY) : 0;
			constexpr s32 loading = -999999; // on his clock, until the display is drawn for the first time
			if (players != 1 || !r.display || !m.Read(r.player + SHOWS_DISPLAY) || m.Read<s32>(r.player + CLOCK) == loading)
				return {};
			// In a stunt the player is alone on the course, but there is a list of what all of them have reached.
			if (r.kind != FlatOutEvent::Stunt && r.entries.size() != r.drivers.size())
				return {};
			return r;
		}

		/// The dial, as the display has it: it stands still from the moment the driver flies out of his car.
		bool ReadDial(const Memory& m, const Race& r, Frame& f)
		{
			const u32 car = m.Object(r.player + CAR);
			const s32 speed = m.Read<s32>(r.display + SPEED_SHOWN), gear = m.Read<s32>(r.display + GEAR_SHOWN) - 1;
			const float revs = m.Read<float>(r.display + REVS_SHOWN), nitro = m.Read<float>(car + NITRO), all_nitro = m.Read<float>(car + ALL_NITRO);
			if (speed < 0 || speed > 999 || gear < -1 || gear > 8 || !(revs >= 0 && revs <= 1) || !(nitro >= 0 && all_nitro > 0))
				return false;
			f[Miles] = m.Read(MILES) == 1;
			f[Speed] = speed;
			f[Gear] = gear == 0 ? NEUTRAL : std::max(gear, 0);
			f[Revs] = static_cast<s32>(std::lround(revs * 10000));
			f[Nitrous] = static_cast<s32>(std::lround(std::min(nitro / all_nitro, 1.0f) * 1000));
			return true;
		}

		/// Where something is on the map, in 65535ths from its upper left corner, down in the lower half.
		struct Square
		{
			float left = 0, top = 0, right = 0, bottom = 0;

			bool IsSane() const
			{
				const float width = std::abs(right - left), height = std::abs(bottom - top);
				return std::abs(left) < 100000 && std::abs(top) < 100000 && width > 10 && width < 100000 && height > 10 && height < 100000;
			}
			s32 Pack(float x, float z) const
			{
				const auto part = [](float at) { return static_cast<u32>(at > 0 ? std::lround(std::min(at, 1.0f) * 65535) : 0); };
				return static_cast<s32>(part((x - left) / (right - left)) << 16 | part((z - top) / (bottom - top)));
			}
		};

		void ReadMap(const Memory& m, const Race& r, Frame& f)
		{
			const u32 map = m.Read(r.player + HAS_MAP) ? FindMap(m) : 0, picture = map ? m.Object(map + 0x10) : 0;
			const auto corner = [&](u32 at) { return m.Read<float>(map + at); };
			const Square square = {corner(0x250), corner(0x258), corner(0x25c), corner(0x264)};
			if (!picture || !square.IsSane())
				return;
			// The name of the picture's file stands for the course.
			u32 name = 0;
			for (u32 at = m.Read(picture + 0x1c), i = 0; i < 80 && m.Read<u8>(at + i); i++)
				name = name * 31 + m.Read<u8>(at + i);
			f[Scene] = static_cast<s32>(name & 0x7fffffff) | 1;
			const u32 car = m.Object(r.player + CAR);
			const float across = m.Read<float>(car + AHEAD) / (square.right - square.left);
			const float down = m.Read<float>(car + AHEAD + 8) / (square.bottom - square.top);
			if (const float degrees = std::atan2(across, -down) * 57.29578f; std::isfinite(degrees))
				f[Facing] = (static_cast<s32>(std::lround(degrees)) + 360) % 360;
			for (size_t i = 0; i < r.entries.size(); i++)
			{
				const u32 its = m.Object(r.drivers[m.Read(r.entries[i] + WHO)] + CAR);
				f[Points + i * FLATOUT_DRIVER_SIZE + FLATOUT_STANDS] = square.Pack(m.Read<float>(its + STANDS), m.Read<float>(its + STANDS + 8));
			}
		}

		/// The game has four bytes for each letter.
		void ReadName(const Memory& m, u32 name, s32* row)
		{
			for (u32 c = 0; c < FLATOUT_NAME * 4; c++)
			{
				const u32 letter = m.Read(name + c * 4);
				if (letter < 0x20 || letter > 0x7e)
					break;
				row[FLATOUT_NAMED + c / 4] |= static_cast<s32>(letter << c % 4 * 8);
			}
		}

		bool ReadDrivers(const Memory& m, const Race& r, Frame& f)
		{
			f[Cars] = static_cast<s32>(r.entries.size());
			const u32 aimed_at = m.Object(r.display + AIMED_AT);
			for (size_t i = 0; i < r.entries.size(); i++)
			{
				const u32 entry = r.entries[i], who = entry ? m.Read(entry + WHO) : ~0u;
				const float damage = m.Read<float>(entry + DAMAGE); // a wreck has 1 or more
				if (who >= r.drivers.size() || !(damage >= 0 && damage < 100))
					return false;
				const u32 driver = r.drivers[who], face = m.Read(driver + FACE);
				const bool own = driver == r.player;
				s32* row = &f[Points + i * FLATOUT_DRIVER_SIZE];
				ReadName(m, m.Read(driver + NAME), row);
				const s32 left = 100 - static_cast<s32>(std::min(damage, 1.0f) * 100);
				// The game keeps half of what the GS makes of a colour.
				const u32 colour = m.Read(driver + COLOUR);
				const auto part = [&](u32 shift) { return std::min((colour >> shift & 0xff) * 2, 0xffu); };
				row[FLATOUT_LOOKS] = static_cast<s32>(part(0) << 24 | part(8) << 16 | part(16) << 8) | left;
				row[FLATOUT_IS] = (own ? FLATOUT_OWN : 0) | (m.Read(entry + OUT) ? FLATOUT_OUT : 0) | (m.Read(entry + FINISHED) ? FLATOUT_FINISHED : 0) |
								  (driver == aimed_at || (own && r.kind == FlatOutEvent::Derby) ? FLATOUT_SEEN : 0) | static_cast<s32>(who << 8) |
								  (!own && face < 8 ? static_cast<s32>(face << 12) : 0);
				if (own)
				{
					f[Rank] = static_cast<s32>(i) + 1;
					f[Lap] = std::clamp(m.Read<s32>(entry + LAP), 0, 98) + 1;
				}
			}
			return f[Rank] != 0;
		}

		/// In milliseconds. Whoever hits nobody for this long is out of the derby.
		s32 TimeForAHit(const Memory& m, const Race& r, u32 entry)
		{
			constexpr u32 seconds = 0x4ceaa4;
			const s64 since = s64(m.Read<s32>(r.race + TIME)) - m.Read<s32>(entry + LAST_HIT);
			return static_cast<s32>(std::clamp<s64>(s64{m.Read(seconds)} * 1000 - since, 0, 99900));
		}

		bool ReadStunt(const Memory& m, const Race& r, Frame& f)
		{
			constexpr s32 high_jump = 3, far_jump = 9, timed = 10, most_rounds = 10;
			const s32 stunt = m.Read<s32>(r.game + STUNT), round = m.Read<s32>(r.race + ROUND), rounds = m.Read<s32>(r.race + ROUNDS);
			const float angle = m.Read<float>(r.player + ANGLE);
			if (stunt < 1 || stunt > 14 || round < 1 || rounds < round || rounds > most_rounds || !(angle >= 0 && angle <= 1.01f))
				return false;
			// What one of them has reached in a round, or -1 for a round that is not there.
			const auto reached = [&](u32 entry, s32 number) {
				const u32 attempt = entry + ATTEMPTS + (number - 1) * ATTEMPT_SIZE;
				if (number < 1)
					return -1;
				if (stunt == high_jump || stunt == far_jump)
				{
					const float how_far = m.Read<float>(attempt);
					// The game cuts off what it writes during the round, and rounds in its list.
					return how_far > 0 && how_far < 100000 ? static_cast<s32>(how_far * 100 + (number < round ? 0.5f : 0.0f)) : 0;
				}
				const s32 points = m.Read<s32>(attempt + 4);
				return std::clamp(stunt == timed ? points / 10 : points, 0, 9999999);
			};
			f[Aim] = stunt;
			f[Lap] = round;
			f[Laps] = rounds;
			f[Dial] = static_cast<s32>(angle * 1.4f * 57.29578f);
			f[Cars] = static_cast<s32>(r.entries.size());
			bool found = false;
			for (size_t i = 0; i < r.entries.size(); i++)
			{
				const u32 entry = r.entries[i], who = entry ? m.Read(entry + WHO) : ~0u;
				if (who >= FLATOUT_DRIVERS)
					return false;
				s32* row = &f[Points + i * FLATOUT_DRIVER_SIZE];
				ReadName(m, r.game + NAMES + who * NAMES_SIZE, row);
				// The game shows them after each round.
				row[FLATOUT_BEFORE] = reached(entry, round - 2);
				row[FLATOUT_LAST] = reached(entry, round - 1);
				const bool own = who + 1 == m.Read(r.player + NUMBER);
				row[FLATOUT_IS] = (own ? FLATOUT_OWN : 0) | static_cast<s32>(who << 8);
				if (own)
				{
					found = true;
					f[Score] = reached(entry, round);
				}
			}
			return found;
		}

		bool Read(const Memory& m, Frame& f)
		{
			const std::optional<Race> r = FindRace(m);
			if (!r || !ReadDial(m, *r, f))
				return false;
			f[Event] = static_cast<s32>(r->kind);
			f[LapTime] = std::clamp(m.Read<s32>(r->race + TIME), 0, 36000000);
			if (r->kind == FlatOutEvent::Stunt)
				return ReadStunt(m, *r, f);
			if (!ReadDrivers(m, *r, f))
				return false;
			f[Laps] = r->kind == FlatOutEvent::Race ? std::clamp(m.Read<s32>(r->race + LAPS), 1, 99) : 0;
			f[Lap] = std::min(f[Lap], f[Laps]);
			if (r->kind == FlatOutEvent::Derby)
				f[TimeLeft] = TimeForAHit(m, *r, r->entries[f[Rank] - 1]);
			ReadMap(m, *r, f);
			return true;
		}

		// ---- Pictures ------------------------------------------------------------------------------------------------------

		constexpr u32 PICTURES = 0x62f730; // the ring of all pictures that are loaded: the next one, the last one, the picture
		constexpr u32 FILE_NAME = 0x1c, WIDTH = 0x2c, HEIGHT = 0x30, PIXELS = 0x8c, PALETTE = 0x134, FORMAT = 0x154; // in a picture
		constexpr u32 FORMAT_8 = 0x13, FORMAT_4 = 0x14;

		/// The game's description of a picture, by the end of its file's name, or 0.
		u32 FindPicture(const Memory& m, std::string_view name)
		{
			u32 at = m.Object(PICTURES);
			for (int i = 0; i < 2000 && at && at != PICTURES; i++, at = m.Object(at))
			{
				const u32 picture = m.Object(at + 8), text = picture ? m.Read(picture + FILE_NAME) : 0;
				u32 length = 0;
				while (length < 100 && m.Read<u8>(text + length))
					length++;
				if (length >= name.size() && m.Text(text + length - name.size(), name))
					return picture;
			}
			return 0;
		}

		/// Where the pixels and the palette are. The game writes both with the address that goes past the cache.
		struct Source
		{
			s32 width = 0, height = 0, depth = 0;
			u32 pixels = 0, palette = 0;

			u32 Size() const { return static_cast<u32>(width * height * depth / 8); }
			u32 PaletteSize() const { return 4u << depth; }
			Layout Form() const { return depth == 8 ? Layout::Upload : Layout::Upload32; }
		};

		std::optional<Source> Describe(const Memory& m, u32 picture)
		{
			const u32 format = picture ? m.Read(picture + FORMAT) : 0;
			Source s;
			s.width = m.Read<s32>(picture + WIDTH);
			s.height = m.Read<s32>(picture + HEIGHT);
			s.depth = format == FORMAT_8 ? 8 : 4;
			s.pixels = m.Read(picture + PIXELS) & 0x1fffffff;
			s.palette = m.Read(picture + PALETTE) & 0x1fffffff;
			const auto fits = [](s32 size) { return size == 128 || size == 256 || size == 512; };
			const auto is_there = [&](u32 at, u32 size) { return at >= 0x100000 && at < m.bytes.size() && size <= m.bytes.size() - at; };
			if ((format != FORMAT_8 && format != FORMAT_4) || !fits(s.width) || !fits(s.height) || !is_there(s.pixels, s.Size()) ||
				!is_there(s.palette, s.PaletteSize()))
				return {};
			return s;
		}

		template <typename T>
		void Add(Buffer& data, const T& value)
		{
			const u8* bytes = reinterpret_cast<const u8*>(&value);
			data.insert(data.end(), bytes, bytes + sizeof(value));
		}

		void AddPicture(Bytes memory, const Source& s, Buffer& data)
		{
			data.insert(data.end(), memory.begin() + s.pixels, memory.begin() + s.pixels + s.Size());
			data.insert(data.end(), memory.begin() + s.palette, memory.begin() + s.palette + s.PaletteSize());
		}

		/// A picture as four numbers from 0 to 1 for each pixel: red, green and blue as far as they cover, and how much that is.
		struct Image
		{
			s32 width = 0, height = 0;
			std::vector<std::array<float, 4>> pixels;

			/// Between the pixels it goes along smooth curves. Beyond the part from left, top to right, bottom is nothing.
			std::array<float, 4> At(float x, float y, s32 left, s32 top, s32 right, s32 bottom) const
			{
				const s32 x0 = static_cast<s32>(std::floor(x)), y0 = static_cast<s32>(std::floor(y));
				const auto weights = [](float t) {
					return std::array{(1 - t) * (1 - t) * (1 - t) / 6, (3 * t * t * t - 6 * t * t + 4) / 6, (-3 * t * t * t + 3 * t * t + 3 * t + 1) / 6,
						t * t * t / 6};
				};
				const auto by_x = weights(x - x0), by_y = weights(y - y0);
				std::array<float, 4> sum{};
				for (s32 j = 0; j < 4; j++)
				{
					for (s32 i = 0; i < 4; i++)
					{
						const s32 from_x = x0 - 1 + i, from_y = y0 - 1 + j;
						if (from_x < left || from_y < top || from_x >= right || from_y >= bottom)
							continue;
						for (s32 c = 0; c < 4; c++)
							sum[c] += by_x[i] * by_y[j] * pixels[from_y * width + from_x][c];
					}
				}
				return sum;
			}
		};

		/// The picture that AddPicture has put there.
		std::optional<Image> Unpack(const Source& s, Bytes data)
		{
			if (data.size() != s.Size() + s.PaletteSize())
				return {};
			Image image{s.width, s.height, {}};
			const auto keep = [&](const char*, int, int, int, const std::vector<u32>& pixels) {
				for (const u32 p : pixels)
				{
					const float covers = (p >> 24) / 255.0f, part = covers / 255;
					image.pixels.push_back({(p >> 16 & 0xff) * part, (p >> 8 & 0xff) * part, (p & 0xff) * part, covers});
				}
				return true;
			};
			if (!Decode({"", s.width, s.height, s.depth, s.Form(), 0, 0}, data.first(s.Size()), data.subspan(s.Size()), keep))
				return {};
			return image;
		}

		/// The edge of something that is enlarged so many times, sharp again.
		float Edge(float covers, float larger) { return std::clamp((covers - 0.42f) * larger * 1.4f + 0.5f, 0.0f, 1.0f); }

		u32 Pixel(float red, float green, float blue, float covers)
		{
			const auto part = [](float value) { return static_cast<u32>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255)); };
			return part(covers) << 24 | part(red) << 16 | part(green) << 8 | part(blue);
		}

		// ---- The map ----

		bool GatherCourse(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const u32 map = FindMap(m);
			const std::optional<Source> source = Describe(m, map ? m.Object(map + 0x10) : 0);
			if (!source)
				return false;
			Add(data, *source);
			AddPicture(memory, *source, data);
			return true;
		}

		/// Only the part with something in it, as large as a screen needs it. "frame" says which part that is, in parts of the whole.
		bool DrawCourse(Bytes data, const Publish& publish)
		{
			struct Frame
			{
				float left, top, right, bottom;
			};
			constexpr s32 margin = 2, longest = 1100;
			Source source;
			if (data.size() < sizeof(source))
				return false;
			std::memcpy(&source, data.data(), sizeof(source));
			const std::optional<Image> image = Unpack(source, data.subspan(sizeof(source)));
			if (!image)
				return false;
			// The shadow around the road is less solid than the road.
			constexpr float road = 0.3f;
			s32 left = image->width, top = image->height, right = 0, bottom = 0;
			for (s32 i = 0; i < image->width * image->height; i++)
			{
				if (image->pixels[i][3] < road)
					continue;
				left = std::min(left, i % image->width);
				right = std::max(right, i % image->width + 1);
				top = std::min(top, i / image->width);
				bottom = std::max(bottom, i / image->width + 1);
			}
			if (right <= left)
				return false;
			left = std::max(left - margin, 0);
			top = std::max(top - margin, 0);
			right = std::min(right + margin, image->width);
			bottom = std::min(bottom + margin, image->height);
			const s32 larger = std::clamp(longest / std::max(right - left, bottom - top), 1, 10);
			const s32 across = (right - left) * larger, down = (bottom - top) * larger;
			std::vector<u32> course(across * down);
			for (s32 i = 0; i < across * down; i++)
			{
				const std::array<float, 4> at = image->At(
					(i % across + 0.5f) / larger - 0.5f + left, (i / across + 0.5f) / larger - 0.5f + top, 0, 0, image->width, image->height);
				// All of it lets the screen shine through, as much as the road does.
				constexpr float solid = 0.4f;
				const float light = Edge(at[1] / solid, larger);
				course[i] = Pixel(light, light, light, Edge(at[3] / solid, larger));
			}
			const float width = static_cast<float>(image->width), height = static_cast<float>(image->height);
			const std::vector<Frame> frame = {{left / width, top / height, right / width, bottom / height}};
			return PublishNumbers(publish, "frame", frame) && publish("course", across, down, -1, course);
		}

		// ---- The letters ----

		struct Lettering
		{
			const char* picture; // what the panel calls it
			std::string_view characters;
			s32 columns, width, height; // of a cell, in the font's pixels
			s32 larger; // how many times as large the picture is
			bool coloured; // in the game's colours, or white without the dark edge, to be coloured
		};
		constexpr std::string_view CAPITALS = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ:/!-+'?\xb0"; // the last one is for degrees
		constexpr Lettering GOLD_SHEET = {"gold", CAPITALS, 11, 40, 51, 3, true};
		constexpr Lettering CAPITALS_SHEET = {"capitals", CAPITALS, 11, 40, 51, 2, false};

		/// Where a letter is in the font's picture, in parts of it, and how it is set.
		struct Letter
		{
			float left, top, right, bottom;
			s16 before, width, advance, unused;
		};

		/// The font of the display's numbers, which has the captions too.
		u32 FindFont(const Memory& m)
		{
			constexpr u32 fonts = 0x49e9b4, count = 0x144, first = 4, size = 0x10;
			const u32 list = m.Object(fonts);
			for (u32 i = 0; list && i < std::min(m.Read(list + count), 20u); i++)
			{
				if (m.Text(m.Read(list + first + i * size), "HUDNumbers"))
					return m.Object(list + first + i * size + 8);
			}
			return 0;
		}

		template <const Lettering& look>
		bool GatherLetters(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const u32 font = FindFont(m), layer = font ? m.Object(font) : 0;
			const u32 letters = font ? m.Object(font + 8) : 0, table = font ? m.Object(font + 0x40) : 0;
			const std::optional<Source> source = Describe(m, layer ? m.Object(layer) : 0);
			if (!letters || !table || !source)
				return false;
			Add(data, *source);
			for (const char character : look.characters)
			{
				const u32 index = m.Read<u16>(table + static_cast<u8>(character) * 2);
				Add(data, index < m.Read(font + 0x38) ? m.Read<Letter>(letters + index * sizeof(Letter)) : Letter{});
			}
			AddPicture(memory, *source, data);
			return true;
		}

		template <const Lettering& look>
		bool DrawLetters(Bytes data, const Publish& publish)
		{
			constexpr s32 count = static_cast<s32>(look.characters.size()), k = look.larger;
			constexpr s32 across = look.columns * look.width * k, down = (count + look.columns - 1) / look.columns * look.height * k;
			constexpr size_t head = sizeof(Source) + count * sizeof(Letter);
			if (data.size() < head)
				return false;
			Source source;
			std::memcpy(&source, data.data(), sizeof(source));
			const std::optional<Image> image = Unpack(source, data.subspan(head));
			if (!image)
				return false;
			std::vector<u32> sheet(across * down, 0x00ffffff);
			for (s32 i = 0; i < count; i++)
			{
				Letter letter;
				std::memcpy(&letter, &data[sizeof(source) + i * sizeof(letter)], sizeof(letter));
				const auto pixel = [](float part, s32 size) { return part >= 0 && part <= 1 ? static_cast<s32>(std::lround(part * size)) : 0; };
				const s32 left = pixel(letter.left, source.width), top = pixel(letter.top, source.height);
				const s32 right = pixel(letter.right, source.width), bottom = pixel(letter.bottom, source.height);
				for (s32 y = 0; y < look.height * k; y++)
				{
					for (s32 x = 0; x < look.width * k; x++)
					{
						const std::array<float, 4> at =
							image->At((x + 0.5f) / k - 1.5f + left, (y + 0.5f) / k - 0.5f + top, left, top, right, bottom);
						u32& to = sheet[(i / look.columns * look.height * k + y) * across + i % look.columns * look.width * k + x];
						if (!look.coloured)
							to = Pixel(1, 1, 1, Edge(at[1], k));
						else if (at[3] > 0.01f)
							to = Pixel(at[0] / at[3], at[1] / at[3], at[2] / at[3], Edge(at[3], k));
					}
				}
			}
			return publish(look.picture, across, down, -1, sheet);
		}

		/// One of the game's pictures as it is.
		template <const std::string_view& file>
		bool FindFile(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			const std::optional<Source> source = Describe(m, FindPicture(m, file));
			if (!source)
				return false;
			texture.width = source->width;
			texture.height = source->height;
			texture.depth = source->depth;
			texture.layout = source->Form();
			texture.pixels = source->pixels;
			texture.palette = source->palette;
			return true;
		}

		constexpr std::string_view FACES = "overlay/ai_damage_meter.tga";
		constexpr Drawing COURSE = {GatherCourse, DrawCourse};
		template <const Lettering& look>
		inline constexpr Drawing SHEET = {GatherLetters<look>, DrawLetters<look>};
		constexpr Texture Drawn(const char* name, const Drawing& drawing)
		{
			return {.name = name, .depth = 4, .layout = Layout::Linear, .pixels = 0, .palette = 0, .drawing = &drawing};
		}

		constexpr Texture TEXTURES[] = {
			Drawn("course", COURSE),
			Drawn("gold", SHEET<GOLD_SHEET>),
			Drawn("capitals", SHEET<CAPITALS_SHEET>),
			{.name = "faces", .width = 256, .height = 256, .depth = 8, .layout = Layout::Upload, .pixels = 0, .palette = 0, .find = FindFile<FACES>},
		};

		// ---- The game's own display ----------------------------------------------------------------------------------------

		/// Where the parts of the display are, in units of a screen with 640 across. The game reads all of it from its disc for each
		/// event, and only the drawing goes by it.
		constexpr u32 LOOK = 0x4cf510;
		constexpr float BEYOND = 1200.0f; // from the sides, nothing shows so far away

		constexpr Switch Place(u32 items, u32 word, float hidden, float shown)
		{
			return {items, LOOK + word, ~0u, std::bit_cast<u32>(hidden), std::bit_cast<u32>(shown), true};
		}

		std::vector<Switch> Switches(const Memory& m)
		{
			constexpr u32 map = Bit(Item::Map), dial = Bit(Item::Speed), rank = Bit(Item::Rank), lap = Bit(Item::Lap);
			static constexpr Switch race[] = {
				Place(dial, 0x4, BEYOND, -145),
				Place(map, 0x1d4, -BEYOND, 6),
				Place(Bit(Item::Foe), 0xcc, -BEYOND, -5),
				// The two rows of plates behind the counts, as long as this says: two on the left and two on the right.
				Place(rank | lap, 0x22c, 130 - BEYOND, 130),
				Place(rank | lap, 0x230, 138 - BEYOND, 138),
				Place(rank | lap, 0x234, 130 - BEYOND, 130),
				Place(rank | lap, 0x238, 138 - BEYOND, 138),
				// The plate of a lap time is as long as what these leave less this, and so it stays as it is.
				Place(rank | lap, 0x27c, 22 + 2 * BEYOND, 22),
				Place(rank, 0x280, -BEYOND, 115),
				Place(rank, 0x288, -BEYOND, 124),
				Place(lap, 0x290, BEYOND, -122),
				Place(lap, 0x298, BEYOND, -130),
			};
			static constexpr Switch derby[] = {
				Place(dial, 0x2d0, BEYOND, -220), // with the damage of his car
				Place(map, 0x1ec, BEYOND, -40),
				Place(Bit(Item::Foe), 0xcc, -BEYOND, -5),
				Place(rank | lap, 0x24c, 140 - BEYOND, 140),
				Place(rank | lap, 0x250, 148 - BEYOND, 148),
				Place(rank | lap, 0x254, 140 - BEYOND, 140),
				Place(rank | lap, 0x258, 148 - BEYOND, 148),
				Place(rank | lap, 0x27c, 22 + 2 * BEYOND, 22),
				Place(rank, 0x2f8, -BEYOND, 125), // who remains
				Place(rank, 0x300, -BEYOND, 134),
				Place(lap, 0x308, BEYOND, -132), // the time for the next hit
				Place(lap, 0x310, BEYOND, -140),
			};
			// On the right are the buttons for the throw, with plates that stay.
			static constexpr Switch stunt[] = {
				Place(dial, 0x4, BEYOND, -145),
				Place(dial, 0x12c, -BEYOND, 2), // the angle
				Place(rank | lap, 0x23c, 170 - BEYOND, 170),
				Place(rank | lap, 0x240, 178 - BEYOND, 178),
				Place(rank | lap, 0x2b0, -BEYOND, 90),
				Place(rank | lap, 0x2b8, -BEYOND, 98),
				Place(rank | lap, 0x2c0, -BEYOND, 90),
				Place(rank | lap, 0x2c8, -BEYOND, 98),
			};
			// The slanted ends of the plates on the left are always there, but a picture of the display, and it has a width.
			const std::optional<Race> r = FindRace(m);
			const u32 end = r ? m.Object(r->display + 0x6c) : 0, size = end ? m.Object(end + 4) : 0;
			if (!size)
				return {};
			const auto with_ends = [&](std::span<const Switch> words) {
				std::vector<Switch> all(words.begin(), words.end());
				all.push_back({rank | lap, size, ~0u, 0, std::bit_cast<u32>(9.0f), false, size + 4});
				return FixedSwitches(m, all);
			};
			switch (r->kind)
			{
				case FlatOutEvent::Race:
					return with_ends(race);
				case FlatOutEvent::Derby:
					return with_ends(derby);
				case FlatOutEvent::Stunt:
				{
					// Some stunts have more in the upper left corner, such as cards or a target. That stays.
					const s32 number = m.Read<s32>(r->game + STUNT);
					const bool all = number != 1 && number != 6 && number != 8 && number != 11 && number != 14;
					return all ? with_ends(stunt) : FixedSwitches(m, std::span(stunt).first(2));
				}
			}
			return {};
		}
	} // namespace

	constexpr Panel FLATOUT_2_PANEL = {
		.read = Read,
		.memory = TEXTURES,
		.switches = Switches,
	};
} // namespace GamePanels

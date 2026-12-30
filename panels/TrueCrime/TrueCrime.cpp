// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// True Crime: New York City, the US disc.

#include "GamePanels/TrueCrimeFrame.h"
#include "panels/TrueCrime/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <numbers>
#include <string>

namespace GamePanels
{
	namespace
	{
		bool Within(float value, float low, float high) { return value >= low && value <= high; }

		/// A part of a whole, in thousandths.
		s32 Thousandths(float part) { return Within(part, -1000, 1000) ? static_cast<s32>(std::lround(std::clamp(part, 0.0f, 1.0f) * 1000)) : 0; }

		// ---- The map ----

		// In the game's world x goes east and z north, both in metres. The map of the pause menu has 0.218109 of its pixels to a metre.
		constexpr int CITY_WIDTH = 436, CITY_HEIGHT = 1475;

		/// The place on the map in sixteenths of a pixel, with the way to the right in the upper half, or -1 outside.
		s32 OnMap(float x, float z)
		{
			constexpr float SCALE = 0.218109f, LEFT = 195, TOP = 825; // where the middle of the world is
			const float right = (LEFT + x * SCALE) * 16, down = (TOP - z * SCALE) * 16;
			if (!Within(right, 0, CITY_WIDTH * 16) || !Within(down, 0, CITY_HEIGHT * 16))
				return -1;
			return static_cast<s32>(right) << 16 | static_cast<s32>(down);
		}

		// ---- What the game shows ----

		constexpr u32 PLAYER = 0x502420, GAME = 0x503398;
		constexpr u32 DISPLAY = 0x52ad80; // what the game's display goes by

		struct Spot
		{
			float x = 0, z = 0;
			float turned = 0; // in degrees clockwise from north
			bool valid = false;
		};

		/// Where somebody or something is. Its place can be one in something else, such as a car.
		Spot Find(const Memory& m, u32 object)
		{
			constexpr u32 AXES = 0x30, PLACE = 0x60, CARRIER = 0x18;
			constexpr int MOST = 4; // things one in the other
			using Three = std::array<float, 3>;
			const auto read = [&](u32 at) { return Three{m.Read<float>(at), m.Read<float>(at + 4), m.Read<float>(at + 8)}; };
			Three place = read(object + PLACE), ahead = read(object + AXES + 0x20);
			u32 in = m.Object(object + CARRIER);
			for (int i = 0; i < MOST && in; i++, in = m.Object(in + CARRIER))
			{
				Three moved = read(in + PLACE), turned = {};
				for (u32 axis = 0; axis < 3; axis++)
				{
					const Three along = read(in + AXES + axis * 0x10);
					for (u32 k = 0; k < 3; k++)
					{
						moved[k] += along[k] * place[axis];
						turned[k] += along[k] * ahead[axis];
					}
				}
				place = moved;
				ahead = turned;
			}
			Spot spot = {place[0], place[2]};
			spot.valid = Within(spot.x, -20000, 20000) && Within(spot.z, -20000, 20000) && Within(ahead[0], -2, 2) && Within(ahead[2], -2, 2);
			if (spot.valid)
				spot.turned = std::atan2(ahead[0], ahead[2]) * 180 / std::numbers::pi_v<float>;
			return spot;
		}

		/// How far a map is turned that has on top what the camera looks at. In a building the camera's direction is the building's own.
		s32 CameraTurn(const Memory& m, bool indoors)
		{
			constexpr u32 CAMERA = 0x57c410;
			return indoors ? KEEPS_TURN : TurnToward(m.Read<float>(CAMERA + 0x20), m.Read<float>(CAMERA + 0x28));
		}

		/// Text of the game as ASCII, four characters to a value, up to the last whole word that fits.
		void ReadText(const Memory& m, u32 at, s32* to, u32 values)
		{
			std::string text;
			for (u32 i = 0; i < values * 4 + 1; i++)
			{
				const u8 c = m.Read<u8>(at + i);
				if (!c)
					break;
				text += c >= ' ' && c < 127 ? static_cast<char>(c) : ' ';
			}
			if (text.size() > values * 4)
				text.resize(std::min<size_t>(text.rfind(' '), values * 4));
			for (size_t i = 0; i < text.size(); i++)
				to[i / 4] |= text[i] << i % 4 * 8;
		}

		/// The number of the pause map's picture for each kind of mark, from 1, or -1 for one that it has none for.
		constexpr s8 MARKS[] = {2, 3, 6, 7, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 12, 18, 19, 20, 21, 22, -1, -1, -1, -1, 26, 27};

		/// The marks that come and go, as in the pause menu. Those that stay are on the disc.
		void ReadMarks(const Memory& m, u32 mission, Frame& f)
		{
			TrueCrimeFrame panel{f};
			const auto add = [&](s32 icon, float x, float z) {
				const s32 at = OnMap(x, z);
				if (at < 0 || panel.nearby() == TRUE_CRIME_MARKS)
					return;
				panel.markPlace(panel.nearby()) = at;
				panel.markIcon(panel.nearby()) = icon;
				panel.nearby()++;
			};

			// The place that he has marked in the pause menu himself.
			constexpr s32 OWN = 17;
			if (m.Read(mission + 0x2280) == 1)
				add(OWN, m.Read<float>(mission + 0x2270), m.Read<float>(mission + 0x2278));

			// A list with a last entry that has no next one and stands for nothing.
			constexpr int MOST = 64;
			constexpr s32 CARS = 12;
			u32 node = m.Object(DISPLAY + 0x3c);
			for (int i = 0; i < MOST && node; i++, node = m.Object(node))
			{
				const u32 mark = m.Read(node) ? m.Object(node + 8) : 0;
				const u32 kind = mark ? m.Read(mark + 0x20) - 1 : ~0u;
				if (kind >= std::size(MARKS) || MARKS[kind] < 0 || (MARKS[kind] == CARS && !m.Read<u8>(m.Object(GAME) + 0x1081)))
					continue;
				// It goes with a person or a car, whose reference turns negative when there is none any more.
				const u32 whose = m.Object(mark);
				if (!whose)
					add(MARKS[kind], m.Read<float>(mark + 0x10), m.Read<float>(mark + 0x18));
				else if (const Spot spot = Find(m, whose); m.Read<s32>(whose + 4) >= 0)
					add(MARKS[kind], spot.x, spot.z);
			}

			constexpr s32 GOALS[] = {3, 2, 19};
			const u32 goal = m.Read(mission + 0xc40);
			if (goal < std::size(GOALS))
				add(GOALS[goal], m.Read<float>(mission + 0xc30), m.Read<float>(mission + 0xc38));
		}

		/// What he holds in one hand.
		struct Hand
		{
			s32 held = 0; // the number of its picture and 1, or 0
			s32 rounds = 0, room = 0;
		};
		Hand ReadHand(const Memory& m, u32 weapon)
		{
			constexpr u32 GUN = 2, OTHER = 3;
			constexpr s32 PICTURES = 63, WEAR = 12;
			const u32 kind = weapon ? m.Read(weapon + 0x324) : 0;
			const s32 picture = m.Read<s32>(weapon + 0x340);
			if ((kind != GUN && kind != OTHER) || picture < 0 || picture >= PICTURES)
				return {};
			Hand hand = {picture + 1, m.Read<s32>(weapon + (kind == GUN ? 0x3a0 : 0x39c)), kind == GUN ? m.Read<s32>(weapon + 0x364) : WEAR};
			hand.room = std::clamp(hand.room, 0, 999);
			hand.rounds = std::clamp(hand.rounds, 0, hand.room);
			return hand;
		}

		bool ReadTrueCrime(const Memory& m, Frame& f)
		{
			TrueCrimeFrame panel{f};
			const u32 player = m.Object(PLAYER), game = m.Object(GAME);
			// The game has an object for its display only while it shows one: not in films, while it loads and in its menus.
			if (!player || !game || !m.Object(DISPLAY + 0xc1c))
				return false;
			const u32 health = m.Object(player + 0xac), mission = m.Object(game + 0x2638), arms = m.Object(player + 0xa4), body = m.Object(player + 0x98);
			const float most = m.Read<float>(health + 8), now = m.Read<float>(health + 0x10);
			if (!health || !mission || !Within(most, 1, 100000) || !Within(now, -100000, 100000))
				return false;

			panel.capacity() = 1000;
			panel.health() = Thousandths(now / most);
			panel.staminaCap() = 1000;
			panel.stamina() = body ? Thousandths(m.Read<float>(body + 0xac) / 100) : 0;

			// He goes up a rank with points, and each has a number of them of its own.
			const u32 career = game + 0x1d0;
			constexpr s32 RANKS = 7;
			panel.money() = std::clamp(m.Read<s32>(career + 0x10), -99999999, 99999999);
			panel.rank() = std::clamp(m.Read<s32>(career + 0x30), 0, RANKS);
			panel.trueCrimeGood() = std::clamp(m.Read<s32>(career + 0x28), 0, 999999);
			panel.trueCrimeBad() = std::clamp(m.Read<s32>(career + 0x2c), 0, 999999);
			if (panel.rank() > 1)
			{
				constexpr u32 STEPS = 0x53e1e8;
				float before = 0;
				for (s32 i = panel.rank(); i < RANKS; i++)
					before += m.Read<float>(STEPS + i * 4);
				panel.progress() = Thousandths((m.Read<s32>(career + 0x24) - before) / m.Read<float>(STEPS + (panel.rank() - 1) * 4));
			}
			panel.wanted() = Thousandths(m.Read<float>(career + 8) / 60); // the complaints about him

			// The crime in each precinct, for which the map in the pause menu has four colours.
			constexpr u32 CRIME = 0x4d664c, LIMITS = 0x53e24c, SIZE = 16;
			for (u32 i = 0; i < TRUE_CRIME_PRECINCTS; i++)
			{
				const float crime = m.Read<float>(CRIME + i * SIZE);
				s32 colour = 0;
				while (colour < 3 && !(crime <= m.Read<float>(LIMITS + colour * 4)))
					colour++;
				(i < 10 ? panel.south() : panel.northCrime()) |= colour << i % 10 * 2;
			}

			// The game shows the car in place of him while he is in one. Each of its four sides can take a quarter.
			const u32 vehicle = m.Object(player + 0x18);
			if (vehicle && m.Read<u8>(vehicle + 8) == 2)
			{
				const float whole = m.Read<float>(vehicle + 0x330) / 4;
				if (Within(whole, 0.001f, 100000))
				{
					panel.vehicle() = m.Read(vehicle + 0x350) ? 2 : 1;
					constexpr u32 SIDES[] = {0x334, 0x340, 0x33c, 0x338}; // in front, behind, left and right
					for (u32 i = 0; i < std::size(SIDES); i++)
						panel.setDamage(i, Thousandths(1 - m.Read<float>(vehicle + SIDES[i]) / whole) / 4);
				}
			}

			// With nothing drawn the game shows the way he fights.
			constexpr u32 DRAWN = 2, BETWEEN = 3;
			u32 state = arms ? m.Read(arms + 0x7c) : 0;
			state = state == BETWEEN ? m.Read(arms + 0x78) : state;
			if (state == DRAWN)
			{
				const u32 weapon = m.Object(arms + 0x38);
				const Hand right = ReadHand(m, weapon), left = ReadHand(m, m.Object(arms + 0x3c));
				panel.held() = right.held;
				panel.clip() = right.rounds;
				panel.magazine() = right.room;
				if (right.held)
					ReadText(m, weapon + 0x310, panel.weaponName(), TRUE_CRIME_WEAPON_SIZE);
				panel.trueCrimeLeft() = left.held;
				panel.trueCrimeLeftClip() = left.rounds;
				panel.trueCrimeLeftRoom() = left.room;
			}
			if (body && !panel.held() && !panel.trueCrimeLeft())
			{
				constexpr s32 WAYS = 5;
				const s32 kind = m.Read<s32>(body + 0x10), way = kind < 6 ? kind : m.Read<s32>(body + 0x94);
				panel.trueCrimeStance() = way >= 0 && way < WAYS ? way + 1 : 0;
			}

			// In a building he is where the building is.
			panel.indoors() = m.Read(game + 0x2668) != 0;
			Spot spot = Find(m, player);
			if (panel.indoors())
				spot = {m.Read<float>(game + 0xc0), m.Read<float>(game + 0xc8), 0, spot.valid};
			const s32 at = spot.valid ? OnMap(spot.x, spot.z) : -1;
			panel.east() = at < 0 ? -1 : at >> 16;
			panel.north() = at < 0 ? -1 : at & 0xffff;
			// The game's small map has on top what the camera looks at, or the north for a player who has chosen that in the options. Its arrow
			// points the way of the camera as well, not the way he walks.
			constexpr u32 FIXED = 0x1164;
			const s32 turn = CameraTurn(m, panel.indoors());
			panel.facing() = (static_cast<s32>(std::lround(turn == KEEPS_TURN ? spot.turned : turn / -10.0f)) % 360 + 360) % 360;
			panel.turned() = m.Read<u8>(game + FIXED) ? 0 : turn;
			ReadMarks(m, mission, f);

			ReadText(m, DISPLAY + 0x4c, panel.task(), TRUE_CRIME_TASK_SIZE);
			return true;
		}

		// ---- The game's own display ----

		/// Moves what the panel draws to the right of the screen. The game makes the objects of its display anew whenever it comes back from a menu
		/// or a film, each from an entry in its file of menus, and has them in a table in the order of these entries.
		std::vector<Switch> TrueCrimeSwitches(const Memory& m)
		{
			constexpr u32 COUNT = 235, MENUS = 0x1d59240;
			struct Placed
			{
				u32 items, number, entry;
				u32 at; // where the object has its place from the left
				u32 shown, hidden; // a float, or a whole number for the edge of the map
			};
			constexpr Placed PLACES[] = {
				{Bit(Item::Weapon), 155, 0xe648, 0x30, 0xc1700000, 0x44800000}, // -15 and 1024
				{Bit(Item::Health) | Bit(Item::Money), 74, 0x1c39c, 0x30, 0x436f0000, 0x44800000}, // 239
				{Bit(Item::Energy), 97, 0x1895c, 0x30, 0x436f0000, 0x44800000},
				{Bit(Item::Stamina), 77, 0x1f838, 0x30, 0x43898000, 0x44800000}, // 275
				{Bit(Item::Rank), 117, 0x20d78, 0x30, 0x43460000, 0x44800000}, // 198
				{Bit(Item::Map), 0, 0x25e08, 0x24, 0x425c0000, 0x44800000}, // 55
				{Bit(Item::Map), 3, 0x2ab94, 0x24, 115, 1024},
				{Bit(Item::Map), 2, 0x2ac90, 0x24, 115, 1024},
				{Bit(Item::Map), 1, 0x2ad8c, 0x24, 115, 1024},
			};
			const u32 all = m.Object(m.Object(DISPLAY + 0xc1c) + 0x18), table = m.Object(all + 0x4c);
			std::vector<Switch> switches;
			if (!table || m.Read(all + 0x50) != COUNT)
				return switches;
			for (const Placed& placed : PLACES)
			{
				const u32 object = m.Object(table + placed.number * 4), entry = object + 0x14;
				const u32 now = m.Read(object + placed.at);
				if (object && m.Read(entry) == MENUS + placed.entry && (now == placed.shown || now == placed.hidden))
					switches.push_back({placed.items, object + placed.at, ~0u, placed.hidden, placed.shown, now == placed.hidden, entry});
			}
			return switches;
		}

		// ---- The files on the disc ----

		// All of them are in one large file. Places are sectors of the disc.
		constexpr Extent SHELL = {555965, 306876, 0x88a13ae5}; // the display with its pictures
		constexpr Extent WEAPONS = {553681, 79004, 0x00c5509c};
		constexpr Extent CITY = {553720, 298288, 0x1a9d446c}; // the map of the pause menu
		constexpr Extent CITY_MENU = {553866, 105648, 0x8934921e}; // its marks and the precincts
		constexpr Extent STATIONS = {557833, 8048, 0x9e88ee0b}; // of the subway
		constexpr Extent FONTS = {2502, 64064, 0x4a497cbc};
		constexpr Extent PROGRAM = {1534936, 2048, 0xb25a78a9}, HOME = {1535013, 2048, 0xe807e8f1}; // the parts with places on the map

		template <typename T>
		T At(Bytes bytes, size_t at)
		{
			T value{};
			if (at <= bytes.size() && bytes.size() - at >= sizeof(T))
				std::memcpy(&value, bytes.data() + at, sizeof(value));
			return value;
		}

		/// A colour of the PS2 as 0xAARRGGBB. An alpha of 128 is opaque.
		u32 Argb(u32 colour)
		{
			return std::min(colour >> 24, 128u) * 255 / 128 << 24 | (colour & 0xff) << 16 | (colour & 0xff00) | (colour >> 16 & 0xff);
		}

		/// In a palette of more than 16 colours the second and the third eight of every 32 have changed places.
		u32 Entry(u32 index) { return (index & ~0x18u) | (index & 8) << 1 | (index & 16) >> 1; }

		struct Picture
		{
			int width = 0, height = 0;
			std::vector<u32> pixels;
		};

		/// The game's own form of a picture: the depth, the size and the number of colours, then the colours, then the pixels row by row.
		Picture ReadPicture(Bytes file, size_t at)
		{
			constexpr u32 BYTES = 0x13, HALVES = 0x14, HEAD = 0x30;
			const u32 kind = At<u16>(file, at), colours = At<u16>(file, at + 6), pixels = HEAD + colours * 4;
			Picture picture = {At<u16>(file, at + 2), At<u16>(file, at + 4), {}};
			if ((kind != BYTES && kind != HALVES) || !picture.width || !picture.height || picture.width > 512 || picture.height > 512 || !colours || colours > 256)
				return {};
			picture.pixels.resize(size_t(picture.width) * picture.height);
			for (size_t i = 0; i < picture.pixels.size(); i++)
			{
				const u32 index = kind == BYTES ? At<u8>(file, at + pixels + i) : At<u8>(file, at + pixels + i / 2) >> (i & 1) * 4 & 15;
				picture.pixels[i] = Argb(At<u32>(file, at + HEAD + (kind == BYTES ? Entry(index) : index) * 4));
			}
			return picture;
		}

		struct Named
		{
			const char* name;
			u32 at;
		};

		bool PublishNamed(Bytes file, std::span<const Named> all, const Publish& publish)
		{
			return std::ranges::all_of(all, [&](const Named& named) {
				const Picture picture = ReadPicture(file, named.at);
				return !picture.pixels.empty() && publish(named.name, picture.width, picture.height, -1, picture.pixels);
			});
		}

		/// The pixels of a picture with 8 bits as they are in GS memory. They are packed: 64 by 32 of the GS's words of 32 bits have four pixels
		/// each, and there is a list of 256 such words, and for each place the number of one of them. The GS puts them together, so all of
		/// it goes by its order of pixels.
		Buffer Unpack(Bytes packed)
		{
			constexpr int WIDTH = 64, HEIGHT = 32;
			constexpr size_t PAGE = 8192, PACKED = 3072, LIST = 1024;
			const Buffer sent = InGraphics(packed, WIDTH);
			const auto word = [](int x, int y) { return size_t(Position(x, y, WIDTH, 32)) * 4; };
			Buffer pages(packed.size() / PACKED * PAGE);
			for (size_t page = 0; page < pages.size() / PAGE; page++)
			{
				const size_t from = page * PACKED;
				for (int y = 0; y < HEIGHT; y++)
				{
					for (int x = 0; x < WIDTH; x++)
					{
						const u32 number = Entry(At<u8>(sent, from + LIST + Position(x, y, 2 * WIDTH, 8)));
						const u32 four = At<u32>(sent, from + word(number % 16, number / 16));
						std::memcpy(&pages[page * PAGE + word(x, y)], &four, sizeof(four));
					}
				}
			}
			return pages;
		}

		/// Manhattan from the pause menu. It is in three parts, the first one in the north. The last one ends early, and the right side is empty.
		bool PublishCity(const SectorReader& read, const Publish& publish)
		{
			constexpr size_t PARTS[] = {0x80, 0x184c0, 0x30900}, HEAD = 0x30, COLOURS = 1024;
			constexpr int SIDE = 512;
			constexpr size_t PACKED = SIDE * SIDE / 8192 * 3072;
			const Buffer file = Read(read, CITY);
			std::vector<u32> city(size_t(CITY_WIDTH) * CITY_HEIGHT);
			for (size_t part = 0; part < std::size(PARTS); part++)
			{
				const size_t colours = PARTS[part] + HEAD;
				if (file.size() < colours + COLOURS + PACKED)
					return false;
				const Buffer pixels = Unpack(Bytes(file).subspan(colours + COLOURS, PACKED));
				for (int y = 0; y < std::min(SIDE, CITY_HEIGHT - static_cast<int>(part) * SIDE); y++)
				{
					for (int x = 0; x < CITY_WIDTH; x++)
					{
						const u32 colour = Argb(At<u32>(file, colours + Entry(At<u8>(pixels, Position(x, y, SIDE, 8))) * 4));
						city[(part * SIDE + y) * CITY_WIDTH + x] = colour;
					}
				}
			}
			return publish("city", CITY_WIDTH, CITY_HEIGHT, -1, city);
		}

		/// Publishes the characters from the space to the tilde as cells of one size, 19 in a row.
		bool PublishLetters(Bytes fonts, const Named& named, const Publish& publish)
		{
			constexpr int WIDTH = 128, ROWS = 512, COUNT = 95, COLUMNS = 19, CELL_WIDTH = 32, CELL_HEIGHT = 32;
			constexpr size_t LIST = 0x2c, COLOURS = 0x720, PACKED = COLOURS + 1024, SIZE = ROWS / 64 * 3072;
			const Bytes font = fonts.subspan(std::min<size_t>(named.at, fonts.size()));
			if (font.size() < PACKED + SIZE)
				return false;
			const Buffer pixels = Unpack(font.subspan(PACKED, SIZE));
			std::vector<u32> cells(size_t(COLUMNS) * CELL_WIDTH * (COUNT / COLUMNS) * CELL_HEIGHT);
			for (int i = 0; i < COUNT; i++)
			{
				const size_t at = LIST + i * 8;
				const int left = At<u16>(font, at), top = At<u16>(font, at + 2), width = At<u8>(font, at + 4);
				if (!i)
					continue; // the space
				if (left + width > WIDTH || top + CELL_HEIGHT > ROWS || width > CELL_WIDTH)
					return false;
				for (int y = 0; y < CELL_HEIGHT; y++)
				{
					for (int x = 0; x < width; x++)
					{
						// The letters are white with a dark edge, which would make them fat in one colour.
						const u32 colour = At<u32>(font, COLOURS + Entry(At<u8>(pixels, Position(left + x, top + y, WIDTH, 8))) * 4);
						const size_t cell = size_t(i / COLUMNS * CELL_HEIGHT + y) * COLUMNS * CELL_WIDTH + i % COLUMNS * CELL_WIDTH + x;
						cells[cell] = std::min(colour >> 24, 128u) * (colour & 0xff) / 128 << 24 | 0xffffff;
					}
				}
			}
			return publish(named.name, COLUMNS * CELL_WIDTH, COUNT / COLUMNS * CELL_HEIGHT, -1, cells);
		}

		/// The weapons and the ways to fight as cells of one size, in the order of the numbers that the game has for them. Each is packed: a byte below
		/// 128 stands before so many bytes and one more, and a higher one before a byte that comes 257 less so many times. The colours are in
		/// the display's file.
		bool PublishArms(Bytes shell, const SectorReader& read, const Publish& publish)
		{
			constexpr int WAYS = 5, KINDS = 63, WIDTH = 104, HEIGHT = 60, COLUMNS = 8, ROWS = 9;
			constexpr u32 COLOURS = 0xff20 + 0x30, CLEAR = 14;
			struct Table
			{
				u32 pictures; // a list of the ways to each picture's record from the start of the list
				u32 names; // the records with the numbers, one after the other
				int count, first;
			};
			constexpr Table TABLES[] = {{0x18a0, 0x18b4, WAYS, 0}, {0x129c8, 0x12ac4, KINDS, WAYS}};
			constexpr u32 NAME_SIZE = 0x24;
			const Buffer file = Read(read, WEAPONS);
			std::vector<u32> cells(size_t(WIDTH) * COLUMNS * HEIGHT * ROWS);
			for (const Table& table : TABLES)
			{
				for (int i = 0; i < table.count; i++)
				{
					const u32 picture = table.pictures + At<u32>(file, table.pictures + i * 4);
					const u32 number = At<u32>(file, table.names + i * NAME_SIZE + 0x10), width = At<u32>(file, picture + 0x10), height = At<u32>(file, picture + 0x20);
					if (number >= static_cast<u32>(table.count) || !width || width > WIDTH || !height || height > HEIGHT)
						return false;
					const int cell = table.first + number;
					size_t at = picture + 0x24 + size_t(At<u32>(file, picture + 0x30));
					for (u32 pixel = 0; pixel < width * height;)
					{
						const u32 head = At<u8>(file, at++), run = head < 128 ? head + 1 : 257 - head;
						for (u32 k = 0; k < run && pixel < width * height; k++, pixel++)
						{
							const u32 index = At<u8>(file, head < 128 ? at + k : at);
							const u32 x = pixel % width + (WIDTH - width) / 2, y = pixel / width;
							if (index != CLEAR)
								cells[(size_t(cell / COLUMNS) * HEIGHT + y) * WIDTH * COLUMNS + cell % COLUMNS * WIDTH + x] = Argb(At<u32>(shell, COLOURS + Entry(index) * 4));
						}
						at += head < 128 ? run : 1;
					}
				}
			}
			return publish("arms", WIDTH * COLUMNS, HEIGHT * ROWS, -1, cells);
		}

		/// The places on the map that are always there. The game has them as lists in its program, each for one kind, and the stations of the
		/// subway in a file of their own, where each place comes after its name.
		bool PublishPlaces(const SectorReader& read, const Publish& publish)
		{
			struct Kind
			{
				u32 at;
				int count, icon;
			};
			constexpr Kind KINDS[] = {{0x320, 7, 11}, {0x368, 6, 13}, {0x2f0, 12, 14}, {0x340, 10, 16}, {0x2a0, 20, 8}};
			constexpr int STATION = 10, OWN = 1;
			constexpr u32 PLACE = 0xa756fdeb, THREE_FLOATS = 0x30004;
			struct Place
			{
				s32 at, icon;
			};
			const Buffer file = Read(read, PROGRAM), home = Read(read, HOME), stations = Read(read, STATIONS);
			if (file.empty() || home.empty() || stations.empty())
				return false;
			std::vector<Place> places;
			for (size_t at = 4; at < stations.size(); at += 4)
			{
				if (At<u32>(stations, at) != PLACE || At<u32>(stations, at + 4) != THREE_FLOATS)
					continue;
				const size_t place = at - 4 + At<s32>(stations, at + 8);
				places.push_back({OnMap(At<float>(stations, place), At<float>(stations, place + 8)), STATION});
			}
			for (const Kind& kind : KINDS)
			{
				for (int i = 0; i < kind.count; i++)
					places.push_back({OnMap(At<s16>(file, kind.at + i * 4), At<s16>(file, kind.at + i * 4 + 2)), kind.icon});
			}
			places.push_back({OnMap(At<s16>(home, 0x368), At<s16>(home, 0x36a)), OWN});
			return PublishNumbers(publish, "places", places);
		}

		bool PublishTrueCrime(const SectorReader& read, s32, const Publish& publish)
		{
			// The marks have the numbers that the game gives them, and the precincts go from the south to the north.
			constexpr Named MARKS[] = {{"mark0", 0xd20}, {"mark1", 0x11e0}, {"mark2", 0x16a0}, {"mark3", 0x17e0}, {"mark6", 0x1b80}, {"mark7", 0x1c60}, {"mark8", 0x1d40},
				{"mark10", 0x21a0}, {"mark11", 0x2220}, {"mark12", 0x2520}, {"mark13", 0x2820}, {"mark14", 0x2b20}, {"mark16", 0x3120}, {"mark17", 0x3420}, {"mark18", 0x3520}, {"mark19", 0x3680},
				{"mark20", 0x37c0}, {"mark21", 0x3900}, {"mark22", 0x39e0}, {"mark26", 0x41a0}, {"mark27", 0x44a0}, {"precinct0", 0x11c60}, {"precinct1", 0x12200},
				{"precinct2", 0x12440}, {"precinct3", 0x12600}, {"precinct4", 0x127e0}, {"precinct5", 0x12a20}, {"precinct6", 0x12d20}, {"precinct7", 0x12f20},
				{"precinct8", 0x131e0}, {"precinct9", 0x13440}, {"precinct10", 0x13760}, {"precinct11", 0x138e0}, {"precinct12", 0x13ba0}, {"precinct13", 0x13e80},
				{"precinct14", 0x140e0}, {"precinct15", 0x142a0}, {"precinct16", 0x144a0}, {"precinct17", 0x147e0}, {"precinct18", 0x14a20}, {"precinct19", 0x14d60}};
			constexpr Named PICTURES[] = {{"person", 0x1c680}, {"health", 0x1d8a0}, {"arc", 0x1fb00}, {"stamina", 0x20860}, {"badge", 0x210a0},
				{"progress", 0x219a0}, {"rank1", 0x220c0}, {"rank2", 0x22260}, {"rank3", 0x225e0}, {"rank4", 0x22960}, {"rank5", 0x22ce0}, {"ring", 0x232e0},
				{"complaint", 0x24760}, {"car", 0x18c20}, {"bike", 0x19a60}, {"cardamage", 0x1ac20}, {"bikedamage", 0x1b8e0}, {"magazine", 0xeaa0}, {"rounds", 0xf380}};
			constexpr Named LETTERS[] = {{"bold", 0}, {"plain", 0x7720}};
			const Buffer shell = Read(read, SHELL), fonts = Read(read, FONTS), menu = Read(read, CITY_MENU);
			return PublishNamed(shell, PICTURES, publish) && PublishNamed(menu, MARKS, publish) && PublishArms(shell, read, publish) && PublishPlaces(read, publish) &&
				   std::ranges::all_of(LETTERS, [&](const Named& font) { return PublishLetters(fonts, font, publish); }) && PublishCity(read, publish);
		}
	} // namespace

	constexpr Panel TrueCrimePanel = {
		.read = ReadTrueCrime,
		.memory = {},
		.disc = PublishTrueCrime,
		.switches = TrueCrimeSwitches,
	};
} // namespace GamePanels

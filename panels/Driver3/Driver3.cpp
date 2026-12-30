// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Driv3r, the US disc.

#include "GamePanels/Driver3Frame.h"
#include "panels/Driver3/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <numbers>
#include <optional>

namespace GamePanels
{
	namespace
	{
		constexpr u32 WEAPON_GROUP = 4;

		bool Within(float value, float low, float high) { return value >= low && value <= high; }

		// ---- The maps ----

		// The game draws its map from flat triangles, 500 metres to a unit, and turns it by half a circle. In its world x goes east and z
		// south, both in metres. The panel's places are in decimetres from the middle of the picture.
		struct City
		{
			Extent file;
			float x, z; // the middle of the picture, in metres
			int width, height; // of one of its squares, eight in a row and eight rows, in pixels
		};
		constexpr City CITIES[] = {
			{{1255505, 110592, 0x925ca356}, -250, -150, 264, 248}, // Miami
			{{1255559, 135168, 0x3ac3944a}, 34, -47, 312, 168}, // Nice
			{{1255439, 135168, 0xd419f878}, 575, 209, 248, 224}, // Istanbul
		};
		constexpr int COLUMNS = 8, ROWS = 8;
		constexpr float METRES = 500; // to a unit of the map
		constexpr float PIXEL = 3; // metres

		// ---- What the game shows ----

		/// The game's display is a list of pictures and texts, each with a number for what it is.
		enum class Widget : s32
		{
			Damage = 0,
			Health = 1,
			Felony = 2,
			Clock = 12,
			Miles = 13,
			OtherHealth = 18, // one of these is in the middle at the top, with a name below it
			Name = 19,
			OtherDamage = 20,
			Blend = 21,
			Distance = 22,
			Kilometres = 24,
			MoreHealth = 27,
			MoreName = 29,
			LastHealth = 30,
			LastName = 32,
		};

		class Display
		{
		public:
			explicit Display(const Memory& m)
				: m(m)
			{
				constexpr u32 CLASS = 0x395ac8, READY = 1;
				const u32 found = m.Object(0x3dc3a4);
				if (!found || m.Read(found) != CLASS || m.Read(found + 4) != READY)
					return;
				values = m.Object(found + 0xc);
				map = m.Object(found + 0x10);
				if (values && map && m.Read(map) == 0x395b28 && m.Read(values + 4) == found + LIST)
					display = found;
			}

			explicit operator bool() const { return display; }

			/// Whether the game draws any of it. It does not in films, in its pause menu and while something is loaded.
			bool Drawn() const { return m.Read(display + 0x1e64) == 1 && !m.Read(display + 0x1ea4) && !m.Read(display + 0x1ea8); }

			/// The address of a widget, or 0.
			u32 Find(Widget number) const
			{
				for (u32 at = display + LIST + 0x20; at < display + LIST + 0x20 + Count() * SIZE; at += SIZE)
				{
					if (m.Read<s16>(at + 0x64) == static_cast<s32>(number))
						return at;
				}
				return 0;
			}

			/// Whether the game has a widget on its screen now. They come in groups that it can take away, and each has a byte of its own.
			bool Shows(u32 widget) const { return widget && m.Read<u8>(widget + 0x60) == 1 && Group(m.Read<u8>(widget + 0x62)); }
			bool Shows(Widget number) const { return Shows(Find(number)); }

			u32 Count() const { return std::min(m.Read(display + LIST + 0x1c24), 64u); }
			bool Group(u32 number) const { return m.Read(display + LIST + 0x1c28 + number * 4); }

			static constexpr u32 LIST = 0x1e0, SIZE = 0x70;
			u32 display = 0;
			u32 values = 0; // what the widgets show, which goes on while they are not there
			u32 map = 0;

		private:
			const Memory& m;
		};

		/// A fraction in thousandths, or -1 when it is none.
		s32 Thousandths(float part) { return Within(part, 0, 1.001f) ? static_cast<s32>(std::min(std::lround(part * 1000), 1000l)) : -1; }

		/// A direction on the map in degrees from the north to the east. The game counts from the south, against the clock.
		s32 Direction(float turned)
		{
			return ((180 - static_cast<s32>(std::lround(turned * 180 / std::numbers::pi_v<float>))) % 360 + 360) % 360;
		}

		/// Fills in the marks that the game has on its small map now.
		void ReadMarks(const Memory& m, const Display& display, const City& city, Frame& f)
		{
			Driver3Frame panel{f};
			// The number of a mark's kind. The police have the way they look with them, and the game gives them another picture while they are
			// after him.
			constexpr u32 POLICE = 3, WANTED = 4, GOAL = 5, FIRST = 0x2f0, SIZE = 0x30, MOST = 16;
			const u32 count = std::min(m.Read(display.map + 0x2e0), MOST);
			for (u32 i = 0; i < count; i++)
			{
				const u32 mark = display.map + FIRST + i * SIZE, kind = m.Read(mark), look = m.Read(mark + 0x24);
				const float x = m.Read<float>(mark + 0x10), z = m.Read<float>(mark + 0x18), turned = m.Read<float>(mark + 0x20);
				if (kind < POLICE || kind > GOAL || !Within(x, -5000, 5000) || !Within(z, -5000, 5000) || !Within(turned, -100, 100))
					continue;
				const float east = (x - city.x) * 10, north = (city.z - z) * 10;
				if (std::max(std::abs(east), std::abs(north)) > 32000)
					continue;
				const DriverMark is = kind == GOAL ? DriverMark::Goal : kind == WANTED || look & 1 ? DriverMark::Chasing : DriverMark::Police;
				panel.setMarkEast(panel.nearby(), std::lround(east));
				panel.setMarkNorth(panel.nearby(), std::lround(north));
				panel.setMarkKind(panel.nearby(), static_cast<s32>(is));
				panel.setMarkTurn(panel.nearby(), is == DriverMark::Goal ? 0 : Direction(turned));
				panel.nearby()++;
			}
		}

		/// The name below a gauge in the middle, when it is one that ASCII has.
		void ReadName(const Memory& m, const Display& display, Widget name, s32* to)
		{
			// The names are one after the other in a file and can begin at any letter.
			const u32 widget = display.Find(name), text = display.Shows(widget) ? m.Read(widget + 0x48) : 0;
			for (u32 i = 0; text && i < DRIVER_NAME_SIZE * 4; i++)
			{
				const u16 letter = m.Read<u16>(text + i * 2);
				if (!letter || letter > 126)
					break;
				to[i / 4] |= letter << i % 4 * 8;
			}
		}

		bool ReadDriver(const Memory& m, Frame& f)
		{
			Driver3Frame panel{f};
			const Display display(m);
			const u32 mission = m.Object(0x3dc27c);
			if (!display || !display.Drawn() || !mission || m.Read(mission) != 0x3776b8)
				return false;

			const u32 values = display.values;
			panel.capacity() = 1000;
			panel.health() = Thousandths(m.Read<float>(values + 0x10));
			panel.heat() = Thousandths(m.Read<float>(values + 0x14));
			const s32 damage = Thousandths(m.Read<float>(values + 0x18));
			if (panel.health() < 0 || panel.heat() < 0 || damage < 0)
				return false;
			panel.condition() = 1000 - damage;

			const auto shows = [&](Widget widget, DriverDisplay bit) { return display.Shows(widget) ? bit : 0; };
			panel.shown() = shows(Widget::Health, DRIVER_HEALTH) | shows(Widget::Felony, DRIVER_FELONY) | shows(Widget::Damage, DRIVER_DAMAGE) |
					   shows(Widget::Clock, DRIVER_CLOCK);

			panel.miles() = display.Shows(Widget::Miles);
			if (panel.miles() || display.Shows(Widget::Kilometres))
			{
				panel.vehicle() = 1;
				panel.speed() = std::clamp(m.Read<s32>(values + 0x34), 0, 999);
			}

			// The kind is -1 with nothing in his hands, and then the rounds are those of the last one.
			constexpr s32 WEAPONS = 9, NO_END = 999;
			const s32 weapon = m.Read<s32>(values + 0x38);
			if (weapon >= 0 && weapon < WEAPONS && display.Group(WEAPON_GROUP))
			{
				panel.held() = weapon + 1;
				panel.clip() = std::clamp(m.Read<s32>(values + 0x3c), 0, NO_END);
				const s32 spare = m.Read<s32>(values + 0x40);
				panel.reserve() = m.Read(values + 0x48) == 1 ? -1 : std::clamp(spare, 0, 9999);
			}

			if (panel.shown() & DRIVER_CLOCK)
			{
				const s32 minutes = m.Read<s32>(values + 0x54), seconds = m.Read<s32>(values + 0x58), rest = m.Read<s32>(values + 0x5c);
				if (minutes < 0 || minutes > 99 || seconds < 0 || seconds > 59 || rest < 0 || rest > 99)
					return false;
				panel.timeLeft() = (minutes * 60 + seconds) * 100 + rest;
				if (m.Read(values + 0x50))
					panel.timeLeft() = -panel.timeLeft();
			}

			// What a mission adds: how somebody else is, or how far away. The game shows one or two of them.
			struct Meter
			{
				Widget widget;
				u32 value;
				DriverMeter is;
				Widget name;
			};
			constexpr Meter METERS[] = {{Widget::OtherHealth, 0x1c, DriverMeter::Health, Widget::Name}, {Widget::MoreHealth, 0x20, DriverMeter::Health, Widget::MoreName},
				{Widget::LastHealth, 0x24, DriverMeter::Health, Widget::LastName}, {Widget::OtherDamage, 0x28, DriverMeter::Damage, Widget::Name},
				{Widget::Blend, 0x2c, DriverMeter::Level, Widget::Name}, {Widget::Distance, 0x30, DriverMeter::Middle, Widget::Name}};
			for (const Meter& meter : METERS)
			{
				const s32 level = display.Shows(meter.widget) ? Thousandths(m.Read<float>(values + meter.value)) : -1;
				if (level < 0 || panel.driverMeters() == DRIVER_METERS)
					continue;
				(panel.driverMeters() == 0 ? panel.firstMeter() : panel.secondMeter()) = static_cast<s32>(meter.is) << 16 | level;
				ReadName(m, display, meter.name, panel.meterName(panel.driverMeters()));
				panel.driverMeters()++;
			}

			// Around the map a light goes back and forth between red and blue while the police are after him.
			panel.chase() = m.Read(display.map + 0x2c8) != 0;

			// The number stands for the city by day and by night.
			const u32 city = (m.Read(mission + 0x14) + 1) / 2;
			// His mark on the map. In every update the game empties the kinds of all marks and writes them again, so a kind of 0 here says
			// nothing. The place is that of the update before then.
			const u32 own = display.map + 0x620 + std::min(m.Read(display.map + 0x2c), 3u) * 0x30;
			const float x = m.Read<float>(own + 0x10), z = m.Read<float>(own + 0x18), turned = m.Read<float>(own + 0x20);
			if (city < 1 || city > std::size(CITIES) || !Within(x, -5000, 5000) || !Within(z, -5000, 5000) || !Within(turned, -100, 100))
				return true;
			const City& map = CITIES[city - 1];
			panel.scene() = city;
			panel.east() = std::lround((x - map.x) * 10);
			panel.north() = std::lround((map.z - z) * 10);
			panel.facing() = Direction(turned);
			// The small map turns with whatever it follows, which has the map's first place, and it goes on there while the map is hidden.
			const float top = m.Read<float>(display.map + 0x610);
			panel.turned() = TurnToward(std::sin(top), -std::cos(top));
			panel.shown() |= DRIVER_MAP;
			ReadMarks(m, display, map, f);
			return true;
		}

		// ---- The game's own display ----

		/// Where the game puts its widgets, from the left, as the bits of a float: 0 to 1 is the width of its screen. It has several layouts for
		/// its kinds of missions, and each has a part of these at the same place. One without a number of its own goes by its picture.
		struct Placed
		{
			s32 number;
			s32 picture; // or -1
			u32 left;
			Item item;
		};
		constexpr Placed PLACES[] = {
			{-1, 18, 0x3d8ccccd, Item::Health}, {-1, 19, 0x3d8ccccd, Item::Energy}, {-1, 20, 0x3d8ccccd, Item::Heat},
			{1, -1, 0x3e233333, Item::Health}, {0, -1, 0x3e233333, Item::Energy}, {2, -1, 0x3e233333, Item::Heat}, {25, -1, 0x3e466666, Item::Energy},
			{3, -1, 0x3f533333, Item::Weapon}, {4, -1, 0x3f533333, Item::Weapon}, {9, -1, 0x3f533333, Item::Weapon}, {5, -1, 0x3f39999a, Item::Weapon},
			{6, -1, 0x3f39999a, Item::Weapon}, {7, -1, 0x3f39999a, Item::Weapon}, {8, -1, 0x3f39999a, Item::Weapon}, {10, -1, 0x3f39999a, Item::Weapon},
			{23, -1, 0x3f39999a, Item::Weapon}, {14, -1, 0x3f39999a, Item::Weapon}, {26, -1, 0x3f39999a, Item::Weapon},
			{12, -1, 0x3eb9999a, Item::Clock}, {13, -1, 0x3d99999a, Item::Speed}, {24, -1, 0x3d99999a, Item::Speed},
			{16, -1, 0x3edccccd, Item::Foe}, {18, -1, 0x3edf3333, Item::Foe}, {20, -1, 0x3edf3333, Item::Foe}, {21, -1, 0x3edf3333, Item::Foe},
			{22, -1, 0x3edf3333, Item::Foe}, {19, -1, 0x3eb9999a, Item::Foe}, {27, -1, 0x3eac0000, Item::Foe}, {28, -1, 0x3ea9999a, Item::Foe},
			{29, -1, 0x3e866666, Item::Foe}, {30, -1, 0x3f093333, Item::Foe}, {31, -1, 0x3f080000, Item::Foe}, {32, -1, 0x3eeccccd, Item::Foe},
			{15, -1, 0x3f39999a, Item::Map},
		};
		/// The frames of the bars and the marks on them have no number either, but a group.
		constexpr s32 FRAME = 4, TICK = 5;
		constexpr u32 FRAME_LEFT = 0x3e1e6666, TICK_LEFT = 0x3e400000;

		/// Moves what the panel draws to the right of the screen. The game only sets these places when it makes its display for a mission.
		std::vector<Switch> DriverSwitches(const Memory& m)
		{
			constexpr u32 OUTSIDE = 0x40000000; // 2
			const Display display(m);
			std::vector<Switch> switches;
			if (!display)
				return switches;
			const auto add = [&](Item item, u32 address, u32 shown, u32 object, u32 hidden = OUTSIDE) {
				const u32 now = m.Read(address);
				if (now == shown || now == hidden)
					switches.push_back({Bit(item), address, ~0u, hidden, shown, now == hidden, object});
			};
			for (u32 i = 0; i < display.Count(); i++)
			{
				const u32 widget = display.display + Display::LIST + 0x20 + i * Display::SIZE;
				const bool is_text = m.Read<u8>(widget + 0x61) == 2;
				const s32 number = m.Read<s16>(widget + 0x64), picture = is_text ? -1 : m.Read<s32>(widget + 0x38);
				const u32 group = m.Read<u8>(widget + 0x62);
				const u32 left = widget + (is_text ? 0x18 : 0x10);
				constexpr Item GROUPS[] = {Item::Other, Item::Energy, Item::Health, Item::Heat};
				if (number == -1 && (picture == FRAME || picture == TICK) && group < std::size(GROUPS))
					add(GROUPS[group], left, picture == FRAME ? FRAME_LEFT : TICK_LEFT, display.display);
				for (const Placed& placed : PLACES)
				{
					if (placed.number == number && (number != -1 || placed.picture == picture))
						add(placed.item, left, placed.left, display.display);
				}
			}
			// The small map has its place in the map itself: left, top, width and height. The game keeps it in two other places while its pause
			// menu has the map in full. It cuts off what is outside of the screen, for good, and gets the scale in the menu from the width.
			// So the map goes to the last line with next to no height, which leaves all other numbers as they are.
			constexpr u32 TOP = 0x3f288889, HIGH = 0x3e888888, LAST_LINE = 0x3f7ff972, NO_HEIGHT = 0x2f000000;
			for (const auto [place, object] : {std::pair(display.map + 0xc, display.map), std::pair(display.display + 0x1ec8, display.display),
					 std::pair(display.display + 0x1f38, display.display)})
			{
				add(Item::Map, place + 4, TOP, object, LAST_LINE);
				add(Item::Map, place + 12, HIGH, object, NO_HEIGHT);
			}
			return switches;
		}

		// ---- The files on the disc ----

		// Places in a file are sectors of the disc, as the game has all of its files in one large one without names.
		constexpr Extent OVERLAYS = {1255691, 122880, 0xc3ebcfa7}; // what the game draws over its picture
		constexpr Extent LOADING = {15180, 65536, 0x7356bd47}; // has the game's title
		constexpr Extent FONT = {1961, 163840, 0xa174a88b};

		template <typename T>
		T At(Bytes bytes, size_t at)
		{
			T value{};
			if (at <= bytes.size() && bytes.size() - at >= sizeof(T))
				std::memcpy(&value, bytes.data() + at, sizeof(value));
			return value;
		}

		/// The part of a file from the first place on where these four letters are, or nothing.
		Bytes From(Bytes file, std::string_view letters)
		{
			for (size_t at = 0; at + letters.size() <= file.size(); at += 16)
			{
				if (!std::memcmp(file.data() + at, letters.data(), letters.size()))
					return file.subspan(at);
			}
			return {};
		}

		/// The pictures of a file.
		class Pictures
		{
		public:
			explicit Pictures(Bytes file)
				: all(From(file, "TSC2"))
			{
				// Materials, then what they consist of, both with numbers that lead to the next, and at the end the pictures.
				const u32 materials = At<u16>(all, 4), references = At<u16>(all, 6), parts = At<u16>(all, 8);
				count = At<u16>(all, 10);
				table = 0x14 + materials * 16 + references * 4 + parts * 12;
			}

			struct Head
			{
				int kind = 0, width = 0, height = 0;
				u32 palette = 0, pixels = 0, packed = 0;
			};
			enum Kind
			{
				BYTES = 1, // 8 bits to a pixel
				HALVES = 2, // 4 bits
				PACKED = 4, // two pixels to a byte, see Unpack
			};

			std::optional<Head> Find(u32 number) const
			{
				const u32 at = number < count ? At<u32>(all, table + number * 4) : 0;
				const Head head = {At<u8>(all, at + 9), At<u16>(all, at + 12), At<u16>(all, at + 14), At<u32>(all, at + 28), At<u32>(all, at + 32),
					At<u32>(all, at + 36)};
				const bool sized = head.width >= 8 && head.width <= 256 && head.height >= 8 && head.height <= 512;
				return at && sized ? std::optional(head) : std::nullopt;
			}

			/// One of them, or nothing when it is not of a form that is known here.
			std::vector<u32> Read(u32 number) const
			{
				const std::optional<Head> head = Find(number);
				std::vector<u32> read;
				if (!head || head->pixels > all.size() || head->palette > all.size())
					return read;
				if (head->kind == PACKED)
					return Unpack(*head);
				if (head->kind == HALVES)
				{
					Decode(Texture{"", head->width, head->height, 4, Layout::Upload, 0, 0}, all.subspan(head->pixels), all.subspan(head->palette),
						[&](const char*, int, int, int, const std::vector<u32>& pixels) {
							read = pixels;
							return true;
						});
				}
				// Four of them are a pixel of 32 bits, as the game sends them to the GS. A row there is one of whole pages, or half of the only one.
				const size_t size = size_t(head->width) * head->height;
				const bool pages = head->width % 128 == 0 || (head->width == 64 && head->height <= 64);
				if (head->kind != BYTES || !pages || all.size() - head->pixels < size)
					return read;
				const Buffer sent = InGraphics(all.subspan(head->pixels, size), head->width / 2);
				read.resize(size);
				for (int i = 0; i < static_cast<int>(size); i++)
					read[i] = Colour(head->palette, At<u8>(sent, Position(i % head->width, i / head->width, head->width, 8)));
				return read;
			}

		private:
			/// In a palette of 256 colours the second and the third eight of every 32 have changed places.
			static u32 Entry(u32 index) { return (index & ~0x18u) | (index & 8) << 1 | (index & 16) >> 1; }

			/// A colour of the palette at this place, as 0xAARRGGBB. An alpha of 128 is opaque.
			u32 Colour(u32 palette, u32 index) const
			{
				const u32 colour = At<u32>(all, palette + Entry(index) * 4);
				return std::min(colour >> 24, 128u) * 255 / 128 << 24 | (colour & 0xff) << 16 | (colour & 0xff00) | (colour >> 16 & 0xff);
			}

			/// Two pixels share a byte. A first palette has the numbers of the two, and a second one the colours for these. The game
			/// has the GS turn the bytes into a picture of 8 bits by drawing them into a buffer of 32 bits, and so what lies side by
			/// side in one is not in the other.
			std::vector<u32> Unpack(const Head& head) const
			{
				constexpr u32 PALETTE = 1024;
				const int width = head.width, height = head.height;
				const size_t size = size_t(width) * height / 2;
				if (width != 256 || height % 128 || head.packed > all.size() || all.size() - head.packed < size || all.size() - head.pixels < PALETTE ||
					all.size() - head.palette < PALETTE)
					return {};
				const Buffer sent = InGraphics(all.subspan(head.packed, size), width / 2);
				std::vector<u32> pixels(size_t(width) * height);
				for (int y = 0; y < height; y++)
				{
					for (int x = 0; x < width; x++)
					{
						const int from = (x >> 1 & 0x1f) << 3 | ((y >> 1 ^ y >> 2) & 1) << 2 | x >> 6;
						const int row = (y >> 2) << 1 | (y & 1);
						const u32 pair = At<u8>(sent, Position(from, row, width, 8));
						const u32 index = At<u8>(all, head.palette + Entry(pair) * 4 + (x & 1) * 2);
						pixels[size_t(y) * width + x] = Colour(head.pixels, index);
					}
				}
				return pixels;
			}

			Bytes all;
			u32 count = 0, table = 0;
		};

		// ---- Drawing a map ----

		struct Corner
		{
			float x, z; // metres
			float u, v; // of the texture's size
		};
		struct Triangle
		{
			std::array<Corner, 3> corners;
			u16 picture;
		};

		/// Takes the triangles of a model out of the packets for the PS2's vector unit. A packet has places with three numbers of 16 bits,
		/// as many normals with a sign in the fourth number for a corner that ends no triangle, and places in a texture.
		void ReadModel(Bytes model, std::vector<Triangle>& triangles)
		{
			constexpr u32 PLACES = 0x69, NORMALS = 0x6e, TEXTURE = 0x65, DRAW = 0x14, DRAW_NEXT = 0x17, MOST_PARTS = 16;
			const u32 parts = At<u16>(model, 0x70), table = At<u32>(model, 0x74);
			const float scale_x = At<float>(model, 0x60) * METRES, scale_z = At<float>(model, 0x64) * METRES, scale_texture = At<float>(model, 0x6c);
			if (!Within(scale_x, 0, 100) || !Within(scale_z, 0, 100) || !Within(scale_texture, 0, 1))
				return;
			for (u32 part = 0; part < std::min(parts, MOST_PARTS); part++)
			{
				const u32 head = At<u32>(model, table + part * 12 + 8), size = At<u32>(model, head + 0x20) * 16, start = At<u32>(model, head + 0x24);
				const u16 picture = At<u16>(model, head + 12);
				if (!head || start > model.size() || size > model.size() - start)
					return;
				const Bytes data = model.subspan(start, size);
				std::array<Corner, 256> corners{};
				std::array<u8, 256> ends{};
				u32 count = 0;
				for (size_t at = 0; at + 4 <= data.size();)
				{
					const u32 code = At<u32>(data, at), command = code >> 24 & 0x7f, number = code >> 16 & 0xff;
					at += 4;
					if ((command & 0x60) == 0x60)
					{
						if (!number)
							return;
						for (u32 i = 0; i < number; i++)
						{
							if (command == PLACES)
							{
								corners[i].x = -At<s16>(data, at + i * 6) * scale_x;
								corners[i].z = At<s16>(data, at + i * 6 + 2) * scale_z;
							}
							else if (command == NORMALS)
							{
								ends[i] = !(At<u8>(data, at + i * 4 + 3) & 0x80);
							}
							else if (command == TEXTURE)
							{
								corners[i].u = At<s16>(data, at + i * 4) * scale_texture;
								corners[i].v = At<s16>(data, at + i * 4 + 2) * scale_texture;
							}
						}
						if (command == PLACES)
							count = number;
						at += (size_t(32u >> (command & 3)) * ((command >> 2 & 3) + 1) * number + 31) / 32 * 4;
					}
					else if (command == DRAW || command == DRAW_NEXT)
					{
						for (u32 i = 2; i < count; i++)
						{
							if (ends[i])
								triangles.push_back({{corners[i - 2], corners[i - 1], corners[i]}, picture});
						}
						count = 0;
					}
				}
			}
		}

		/// The colours of the map are a texture of 16 by 16 with 16 colours, four by four pixels of each, and a triangle points at one.
		/// The game sends it to the GS as a picture of 8 by 8 with 16 bits to a pixel. So it fills one half of every 32-bit word there.
		u32 Colour(Bytes textures, const Pictures::Head& head, const Triangle& t)
		{
			const auto place = [&](float Corner::*of) {
				const float middle = (t.corners[0].*of + t.corners[1].*of + t.corners[2].*of) / 3;
				return static_cast<int>((middle - std::floor(middle)) * 16) & 15;
			};
			const int half = Position(place(&Corner::u), place(&Corner::v), 128, 4);
			// Two rows of the picture that was sent share 16 words, in fours of which two belong to the first row and two to the second.
			const int word = half / 8, sent = (word & ~15) | (word & 2) << 2 | (word >> 1 & 6) | (word & 1);
			const u8 two = At<u8>(textures, head.pixels + sent * 2 + (half & 7) / 2);
			const u32 colour = At<u32>(textures, head.palette + (half & 1 ? two >> 4 : two & 15) * 4);
			return 0xff000000 | (colour & 0xff) << 16 | (colour & 0xff00) | (colour >> 16 & 0xff);
		}

		/// Fills the pixels of a wide by high picture whose middles are inside a triangle.
		void Fill(std::vector<u32>& to, int wide, int high, const std::array<float, 3>& x, const std::array<float, 3>& y, u32 colour)
		{
			const auto [top, bottom] = std::ranges::minmax(y);
			const int first = static_cast<int>(std::ceil(std::clamp(top - 0.5f, 0.0f, float(high))));
			const int last = static_cast<int>(std::floor(std::clamp(bottom - 0.5f, -1.0f, high - 1.0f)));
			for (int row = first; row <= last; row++)
			{
				float left = float(wide), right = -1;
				for (int i = 0; i < 3; i++)
				{
					const int j = (i + 1) % 3;
					const float from = y[i] - (row + 0.5f), until = y[j] - (row + 0.5f);
					if ((from < 0) == (until < 0))
						continue;
					const float at = x[i] + (x[j] - x[i]) * from / (from - until);
					left = std::min(left, at);
					right = std::max(right, at);
				}
				const int start = static_cast<int>(std::ceil(std::clamp(left - 0.5f, 0.0f, float(wide))));
				const int end = static_cast<int>(std::floor(std::clamp(right - 0.5f, -1.0f, wide - 1.0f)));
				if (start <= end)
					std::fill(to.begin() + row * wide + start, to.begin() + row * wide + end + 1, colour);
			}
		}

		/// A triangle in metres from the middle of the picture, to the east and to the south.
		struct Flat
		{
			std::array<float, 3> x, y;
			u32 colour;
		};

		/// Draws a part of the map from its upper left corner on. It is drawn twice as large first, so that edges come out smooth.
		std::vector<u32> Draw(const std::vector<Flat>& flats, float left, float top, int width, int height, float metres)
		{
			const int wide = 2 * width, high = 2 * height;
			std::vector<u32> large(size_t(wide) * high, 0xff000000), pixels(size_t(width) * height);
			for (const Flat& flat : flats)
			{
				std::array<float, 3> x, y;
				for (int c = 0; c < 3; c++)
				{
					x[c] = (flat.x[c] - left) * 2 / metres;
					y[c] = (flat.y[c] - top) * 2 / metres;
				}
				const auto [x0, x1] = std::ranges::minmax(x);
				const auto [y0, y1] = std::ranges::minmax(y);
				if (x1 > 0 && x0 < wide && y1 > 0 && y0 < high)
					Fill(large, wide, high, x, y, flat.colour);
			}
			for (int i = 0; i < width * height; i++)
			{
				// The mean of four, two channels at a time.
				const u32* from = &large[size_t(i / width) * 2 * wide + i % width * 2];
				u32 even = 0, odd = 0;
				for (const u32 c : {from[0], from[1], from[wide], from[wide + 1]})
				{
					even += c & 0xff00ff;
					odd += c >> 8 & 0xff;
				}
				pixels[i] = 0xff000000 | (even >> 2 & 0xff00ff) | (odd >> 2) << 8;
			}
			return pixels;
		}

		/// Publishes the city in squares, and the land around it as one picture.
		bool PublishSquares(const City& city, const std::vector<Flat>& flats, const Publish& publish)
		{
			constexpr int LAND = 512;
			constexpr float LAND_PIXEL = 20;
			if (!publish("land", LAND, LAND, -1, Draw(flats, -LAND / 2 * LAND_PIXEL, -LAND / 2 * LAND_PIXEL, LAND, LAND, LAND_PIXEL)))
				return false;
			for (int square = 0; square < COLUMNS * ROWS; square++)
			{
				const float left = (square % COLUMNS - COLUMNS / 2) * city.width * PIXEL, top = (square / COLUMNS - ROWS / 2) * city.height * PIXEL;
				if (!publish("map", city.width, city.height, square, Draw(flats, left, top, city.width, city.height, PIXEL)))
					return false;
			}
			return true;
		}

		struct Named
		{
			u32 number;
			const char* name;
		};

		bool PublishNamed(const Buffer& file, std::span<const Named> all, const Publish& publish)
		{
			const Pictures pictures(file);
			for (const Named& named : all)
			{
				const std::optional<Pictures::Head> head = pictures.Find(named.number);
				const std::vector<u32> pixels = pictures.Read(named.number);
				if (pixels.empty() || !publish(named.name, head->width, head->height, -1, pixels))
					return false;
			}
			return true;
		}

		/// Something on the map with a picture of its own: the name of a district, or the mark of a place to save at.
		struct Sign
		{
			float mark; // 1 for a mark, 0 for a name
			float east, north, wide, high; // in decimetres, the middle and the size
			float left, top, right, bottom; // where it is in the picture "names", in its pixels
		};

		/// Corrects the first and the last row of a name in the picture. The game's own are some rows off, and have a part of the next one.
		void FitRows(Sign& sign, const std::vector<u32>& pixels, int width, int height)
		{
			const int left = std::clamp(static_cast<int>(sign.left), 0, width), right = std::clamp(static_cast<int>(sign.right), 0, width);
			const auto has_letters = [&](int row) {
				const auto first = pixels.begin() + size_t(row) * width;
				return row >= 0 && row < height && std::any_of(first + left, first + right, [](u32 pixel) { return pixel >> 24 > 40; });
			};
			const int middle = static_cast<int>(sign.top + sign.bottom) / 2;
			int top = middle, bottom = middle;
			while (has_letters(top - 1))
				top--;
			while (has_letters(bottom))
				bottom++;
			sign.high *= (bottom - top) / std::max(sign.bottom - sign.top, 1.0f);
			sign.top = float(top);
			sign.bottom = float(bottom);
		}

		bool PublishCity(const SectorReader& read, const City& city, const Publish& publish)
		{
			constexpr u32 ROADS = 0, GROUND = 1, NAMES = 2, MOST_MODELS = 32;
			const Buffer file = Read(read, city.file);
			const Bytes pack = From(file, "MPAK"), textures = From(file, "TSC2");
			const Pictures pictures(file);
			if (At<u32>(pack, 0x14) <= NAMES || At<u32>(pack, 0x14) > MOST_MODELS)
				return false;
			std::vector<Flat> flats;
			std::vector<Sign> signs;
			u32 names = 0;
			for (const u32 model : {GROUND, ROADS, NAMES})
			{
				std::vector<Triangle> triangles;
				const u32 start = At<u32>(pack, 0x20 + model * 4);
				if (start >= pack.size())
					return false;
				ReadModel(pack.subspan(start), triangles);
				for (size_t i = 0; i < triangles.size(); i++)
				{
					const Triangle& t = triangles[i];
					const std::optional<Pictures::Head> head = pictures.Find(t.picture);
					if (!head)
						continue;
					if (head->kind == Pictures::HALVES && head->width == 16)
					{
						Flat& flat = flats.emplace_back();
						flat.colour = Colour(textures, *head, t);
						for (int c = 0; c < 3; c++)
						{
							flat.x[c] = t.corners[c].x - city.x;
							flat.y[c] = t.corners[c].z - city.z;
						}
						continue;
					}
					// Two triangles are one sign. Between them they have all of its corners, and so has each one alone.
					if (i + 1 == triangles.size() || triangles[i + 1].picture != t.picture)
						continue;
					i++;
					const auto [x0, x1] = std::ranges::minmax(t.corners, {}, &Corner::x);
					const auto [z0, z1] = std::ranges::minmax(t.corners, {}, &Corner::z);
					const auto [u0, u1] = std::ranges::minmax(t.corners, {}, &Corner::u);
					const auto [v0, v1] = std::ranges::minmax(t.corners, {}, &Corner::v);
					const bool mark = head->kind != Pictures::PACKED;
					if (!mark)
						names = t.picture;
					signs.push_back({mark ? 1.0f : 0.0f, ((x0.x + x1.x) / 2 - city.x) * 10, (city.z - (z0.z + z1.z) / 2) * 10, (x1.x - x0.x) * 10,
						(z1.z - z0.z) * 10, u0.u * head->width, v0.v * head->height, u1.u * head->width, v1.v * head->height});
				}
			}
			const std::optional<Pictures::Head> head = pictures.Find(names);
			const std::vector<u32> pixels = pictures.Read(names);
			for (Sign& sign : signs)
			{
				if (!sign.mark && !pixels.empty())
					FitRows(sign, pixels, head->width, head->height);
			}
			// The marks have their pictures around that one.
			const Named marks[] = {{names - 1, "safehouse"}, {names + 2, "police"}, {names + 4, "goal"}, {names + 7, "chaser"}};
			return !flats.empty() && !pixels.empty() && publish("names", head->width, head->height, -1, pixels) && PublishNumbers(publish, "signs", signs) &&
				   PublishNamed(file, marks, publish) && PublishSquares(city, flats, publish);
		}

		// ---- The letters, the title and the icons ----

		/// Publishes the characters that the panel writes with as cells of one size in a row.
		bool PublishLetters(const SectorReader& read, const Publish& publish)
		{
			constexpr std::string_view LETTERS = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:.,/%-'!?&()+abcdefghijklmnopqrstuvwxyz";
			constexpr int CELL = 38, HEIGHT = 40, MARGIN = 1, WIDTH = 256;
			const Buffer file = Read(read, FONT);
			const std::vector<u32> font = Pictures(file).Read(0);
			// The list of the letters follows on the pictures. It starts with a checksum and their number.
			constexpr size_t LIST = 0x25000, FIRST = 12, SIZE = 8;
			const Bytes list = Bytes(file).subspan(std::min(LIST, file.size()));
			std::vector<u32> cells(LETTERS.size() * CELL * HEIGHT);
			size_t found = 0;
			for (u32 i = 0; i < At<u16>(list, 4) && !font.empty(); i++)
			{
				const size_t at = FIRST + i * SIZE;
				const u32 code = At<u16>(list, at), place = At<u32>(list, at + 4);
				const size_t cell = code < 128 ? LETTERS.find(static_cast<char>(code)) : LETTERS.npos;
				const int width = At<u8>(list, at + 2), height = At<u8>(list, at + 3);
				const int left = place & 0xff, top = place >> 8 & 0x3fff, down = static_cast<int>(place >> 22) - 0x106;
				if (cell == LETTERS.npos || width > CELL - 2 * MARGIN || left + width > WIDTH || down < 0 || down + height > HEIGHT ||
					size_t(top + height) * WIDTH > font.size())
					continue;
				for (int y = 0; y < height; y++)
				{
					for (int x = 0; x < width; x++)
					{
						// The letters are white with a dark edge, which would make them fat in one colour.
						const u32 pixel = font[(top + y) * WIDTH + left + x];
						cells[((down + y) * LETTERS.size() + cell) * CELL + MARGIN + x] = (pixel >> 24) * (pixel & 0xff) / 255 << 24 | 0xffffff;
					}
				}
				found++;
			}
			return found == LETTERS.size() && publish("letters", CELL * static_cast<int>(LETTERS.size()), HEIGHT, -1, cells);
		}

		bool PublishDriver(const SectorReader& read, s32 scene, const Publish& publish)
		{
			// A weapon has the number of its picture for a name, which the game's display has too.
			constexpr Named ICONS[] = {{6, "weapon6"}, {7, "weapon7"}, {8, "weapon8"}, {9, "weapon9"}, {10, "weapon10"}, {11, "weapon11"}, {12, "weapon12"},
				{13, "weapon13"}, {14, "weapon14"}, {18, "health"}, {19, "damage"}, {20, "felony"}};
			constexpr Named TITLE[] = {{0, "title"}};
			if (scene < 1 || scene > static_cast<s32>(std::size(CITIES)))
				return true;
			return PublishNamed(Read(read, OVERLAYS), ICONS, publish) && PublishNamed(Read(read, LOADING), TITLE, publish) && PublishLetters(read, publish) &&
				   PublishCity(read, CITIES[scene - 1], publish);
		}
	} // namespace

	constexpr Panel Driver3Panel = {
		.read = ReadDriver,
		.memory = {},
		.disc = PublishDriver,
		.switches = DriverSwitches,
	};
} // namespace GamePanels

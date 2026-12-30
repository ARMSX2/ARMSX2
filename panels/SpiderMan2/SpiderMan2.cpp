// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Spider-Man 2, the US and European discs.

#include "GamePanels/MarkerFrame.h"
#include "GamePanels/SpiderMan2Frame.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <string>

namespace GamePanels
{
	namespace
	{
		/// The program's pointers and the tables of functions for the two parts of its display.
		struct Program
		{
			u32 display, menus, world, game, cheats, gauges, map;
		};
		constexpr Program US = {0x5e20c0, 0x5e20c4, 0x5e2710, 0x608314, 0x608940, 0x656da0, 0x656cd8};
		constexpr Program EUROPE = {0x5e2440, 0x5e2444, 0x5e2a90, 0x608694, 0x608cc0, 0x657120, 0x657058};

		struct Vector
		{
			float x, y, z;
		};

		Vector ReadVector(const Memory& m, u32 at) { return {m.Read<float>(at), m.Read<float>(at + 4), m.Read<float>(at + 8)}; }

		bool Within(float value, float low, float high) { return value >= low && value <= high; }

		/// Metres. North is -x and east is +z. This is the middle of the city and of its picture.
		constexpr float MIDDLE_X = 1050, MIDDLE_Z = 150;
		float EastOf(const Vector& at) { return (at.z - MIDDLE_Z) * 10; }
		float NorthOf(const Vector& at) { return (MIDDLE_X - at.x) * 10; }

		// ---- The game's own display ----

		// The display's object starts with pointers to its parts.
		constexpr u32 GAUGES = 0x0, MAP = 0xc, BANNER = 0x30;

		/// A part of the display, whose first byte says whether it is drawn.
		u32 Part(const Memory& m, u32 display, u32 which, u32 functions)
		{
			const u32 part = display ? m.Object(display + which) : 0;
			return part && m.Read(part + 4) == functions ? part : 0;
		}

		template <const Program& P>
		std::vector<Switch> SpiderMan2Switches(const Memory& m)
		{
			std::vector<Switch> switches;
			const u32 display = m.Object(P.display);
			if (const u32 gauges = Part(m, display, GAUGES, P.gauges))
				switches.push_back({.items = Bit(Item::Health) | Bit(Item::Energy), .address = gauges, .bits = 0xff, .hidden = 0, .shown = 1, .proof = gauges + 4});
			if (const u32 map = Part(m, display, MAP, P.map))
				switches.push_back({.items = Bit(Item::Map), .address = map, .bits = 0xff, .hidden = 0, .shown = 1, .proof = map + 4});
			return switches;
		}

		// ---- One reading ----

		/// Whether the game has its small map here: the story has got that far, and this is not the inside of a building.
		bool HasMap(const Program& p, const Memory& m, u32 game, u32 world, const Vector& at)
		{
			const u32 story = m.Object(game + 0x138), cheats = m.Object(p.cheats);
			if (!story || !(m.Read(story + 0x774) || (cheats && m.Read(cheats + 0x210))))
				return false;
			// The city's regions and the insides are boxes, with their middle and half of their size. An inside can lie within one of the
			// city's, and there the game still has its map.
			const u32 regions = m.Object(world + 0x1c4), list = regions ? m.Object(regions) : 0, count = list ? m.Read(regions + 0xc) : 0;
			bool is_inside = false;
			for (u32 i = 0; i < std::min(count, 1024u); i++)
			{
				const u32 region = m.Object(list + i * 4), box = region ? m.Object(region + 0x70) : 0;
				if (!box)
					continue;
				const Vector middle = ReadVector(m, box + 4), half = ReadVector(m, box + 0x18);
				if (!(std::abs(at.x - middle.x) <= half.x && std::abs(at.y - middle.y) <= half.y && std::abs(at.z - middle.z) <= half.z))
					continue;
				if (!(m.Read<u16>(region + 0x60) & 0x80))
					return true;
				is_inside = true;
			}
			return !is_inside;
		}

		/// How many metres the game's small map reaches, from high above the ground more than from the street. In a fight it is less.
		/// The game has this in a word of its own too, which stands still while the map is off its screen.
		float ReachOf(const Memory& m, u32 hero, float height)
		{
			const u32 region = m.Object(hero + 0x70);
			const float ground = region && m.Object(region + 0x70) ? m.Read<float>(region + 0xcc) : 0;
			return 1 / std::max(0.01f - (height - ground) * 0.000015f, 0.004f);
		}

		/// Fills in the marks on the game's small map, the nearest first.
		void ReadMarks(const Memory& m, u32 map, const Vector& at, float reach, Frame& f)
		{
			SpiderMan2Frame panel{f};
			const float highest = m.Read<float>(map + 0xc0);
			struct Mark
			{
				float away;
				s32 place, look;
			};
			std::vector<Mark> marks;
			const u32 first = m.Object(map + 8), last = m.Object(map + 0xc);
			for (u32 i = first; first && i < last && i < first + 256 * 4; i += 4)
			{
				const u32 mark = m.Object(i);
				// The game's drawing asks the same, and keeps its answer. That is an old one while the map is off its screen.
				if (!mark || !m.Read<u8>(mark + 0x20) || m.Read<u8>(mark + 0x23) || m.Read<float>(mark + 0x14) > highest)
					continue;
				u32 color;
				switch (m.Read(mark + 0x1c))
				{
					case 0: // somebody who needs him
						color = 0x3cb43c;
						break;
					case 2: // an enemy
						color = 0xd23b3b;
						break;
					case 3:
						color = 0xe6d040;
						break;
					case 10: // the player himself
						continue;
					default:
						color = 0xbebebe;
						break;
				}
				const Vector to = ReadVector(m, mark + 0x10);
				if (!Within(EastOf(to), -32767, 32767) || !Within(NorthOf(to), -32767, 32767))
					continue;
				const float away = std::hypot(to.x - at.x, to.z - at.z);
				// Most wait on the rim while they are farther away.
				const bool waits = m.Read<u8>(mark + 0x22);
				if (waits || away < reach)
					marks.push_back({away, Point(EastOf(to), NorthOf(to)), static_cast<s32>(color << 8 | MARKER_PLAIN | (waits ? 0 : MARKER_NEAR))});
			}
			std::ranges::stable_sort(marks, {}, &Mark::away);
			const u32 used = std::min<u32>(marks.size(), MARKER_COUNT);
			for (u32 i = 0; i < used; i++)
			{
				MarkerFrame{f}.place(i) = marks[i].place;
				MarkerFrame{f}.look(i) = marks[i].look;
			}
			panel.nearby() = used;
		}

		/// The gauge of the slow motion, which is one of the things that the hero has with him. In thousandths.
		s32 Reflexes(const Memory& m, u32 things)
		{
			const u32 first = things ? m.Object(things) : 0, last = things ? m.Object(things + 4) : 0;
			for (u32 i = first; first && i < last && i < first + 64 * 4; i += 4)
			{
				const u32 thing = m.Object(i);
				if (!thing || !m.Text(thing + 0x20, "SPIDERMANX"))
					continue;
				const u32 gauge = thing + 0x528, level = m.Read(gauge + 0x28);
				const float part = level < 3 ? m.Read<float>(gauge + 0x34) / m.Read<float>(gauge + 0x1c + 4 * level) : 0;
				return Within(part, 0, 1.01f) ? std::lround(part * 1000) : 0;
			}
			return 0;
		}

		template <const Program& P>
		bool ReadSpiderMan2(const Memory& m, Frame& f)
		{
			SpiderMan2Frame panel{f};
			const u32 display = m.Object(P.display), menus = m.Object(P.menus), world = m.Object(P.world), game = m.Object(P.game);
			const u32 map = Part(m, display, MAP, P.map), banner = display ? m.Object(display + BANNER) : 0;
			if (!map || !Part(m, display, GAUGES, P.gauges) || !menus || !world || !game || !banner)
				return false;
			// The game draws no gauges in a scene, while the title of a chapter is up, and in its menus, of which this is the
			// number of the open one.
			if (m.Read(game + 0x200) || m.Read<u8>(banner + 0x28) || m.Read<s32>(menus + 0x14) >= 0)
				return false;

			const u32 hero = m.Object(world + 0x1c8), body = hero ? m.Object(hero + 0x30) : 0;
			const u32 life = hero ? m.Object(hero + 0x94) : 0, actor = hero ? m.Object(hero + 0x90) : 0;
			const u32 legs = actor ? m.Object(actor + 0x44) : 0;
			if (!body || !life || !legs)
				return false;
			const s32 health = m.Read<s32>(life + 0x178), least = m.Read<s32>(life + 0x17c), most = m.Read<s32>(life + 0x180);
			if (least < 0 || most <= least || most > 100000 || health > most)
				return false;
			panel.capacity() = 1000;
			panel.health() = static_cast<s32>(std::max<s64>(s64{health} - least, 0) * 1000 / (most - least));

			// How far he is into winding up for a jump, between the least and the most that count.
			const float low = m.Read<float>(legs + 0x754), high = m.Read<float>(legs + 0x758);
			const float held = m.Read<u16>(legs + 0x15c6) & 0x10 ? 0 : m.Read<float>(legs + 0x15b8);
			const float wound = high > low ? (held - low) / (high - low) : 0;
			panel.charging() = Within(wound, 0, 1000) ? std::lround(std::min(wound, 1.0f) * 1000) : 0;
			panel.slowMotion() = Reflexes(m, m.Object(actor + 0x48));

			const Vector ahead = ReadVector(m, body + 0x20), at = ReadVector(m, body + 0x30);
			if (!Within(at.x, -30000, 30000) || !Within(at.y, -30000, 30000) || !Within(at.z, -30000, 30000))
				return false;
			const float facing = std::atan2(ahead.z, -ahead.x) * 180 / std::numbers::pi_v<float>;
			if (!Within(facing, -180, 180))
				return false;
			panel.east() = std::lround(EastOf(at));
			panel.north() = std::lround(NorthOf(at));
			panel.facing() = std::lround(facing);
			// The small map has at its top what the camera looks at, and the top of the picture when that is straight down.
			const u32 camera = m.Object(world + 0x1d8), view = camera ? m.Object(camera + 0x30) : 0;
			const Vector up = ReadVector(m, view + 0x10), looks = ReadVector(m, view + 0x20);
			panel.turned() = view ? TurnToward(looks.z - up.z * looks.y, up.x * looks.y - looks.x) : KEEPS_TURN;
			panel.indoors() = !HasMap(P, m, game, world, at);
			if (!panel.indoors())
				ReadMarks(m, map, at, ReachOf(m, hero, at.y), f);
			return true;
		}

		// ---- The city ----

		// The game has a flat shape for each block of its small map, on the disc in the block's pack. All of them together are
		// the city.

		/// A triangle of the map, in metres from the picture's upper left corner.
		struct Face
		{
			float height;
			std::array<float, 3> x, y;
			u32 color;
		};

		constexpr float METRES = 0.02f; // to one of the shapes' units

		// The picture has 2.25 metres to a pixel and comes in squares, in fact oblongs, of this many pixels. Each is drawn twice
		// as large first, so that the edges come out smooth.
		constexpr int COLUMNS = 8, ROWS = 8, WIDTH = 166, HEIGHT = 384;
		constexpr float PIXEL = 2.25f;

		/// Adds the triangles of one part of a shape. It is a list of commands for the vector unit's interface, which unpack
		/// differences from one corner to the next.
		void AddPart(Bytes data, std::vector<Face>& faces)
		{
			struct Corner
			{
				s32 x, y, z;
			};
			std::vector<Corner> places;
			std::vector<u32> colors;
			std::vector<u8> flags;
			std::array<s32, 3> sum{};
			bool sums = false;
			const auto close = [&]() {
				const size_t count = places.size();
				if (count <= colors.size() && count <= flags.size())
				{
					const auto height = [&](size_t i) { return places[i].y * METRES; };
					float lowest = std::numeric_limits<float>::max();
					for (size_t i = 0; i < count; i++)
						lowest = std::min(lowest, height(i));
					// High above the map there is a tint of all of it.
					for (size_t i = 2; i < count && lowest < 900; i++)
					{
						if (flags[i] & 0x80)
							continue;
						Face face{(height(i - 2) + height(i - 1) + height(i)) / 3, {}, {}, colors[i]};
						for (size_t k = 0; k < 3; k++)
						{
							const Corner& corner = places[i - 2 + k];
							face.x[k] = corner.z * METRES - MIDDLE_Z + COLUMNS * WIDTH * PIXEL / 2;
							face.y[k] = corner.x * METRES - MIDDLE_X + ROWS * HEIGHT * PIXEL / 2;
						}
						faces.push_back(face);
					}
				}
				places.clear();
				colors.clear();
				flags.clear();
			};

			size_t at = 0;
			while (at + 4 <= data.size())
			{
				const u32 code = Word(&data[at]), command = code >> 24 & 0x7f, count = (code >> 16 & 0xff) ? code >> 16 & 0xff : 256;
				at += 4;
				if ((command & 0x60) == 0x60)
				{
					const u32 numbers = (command >> 2 & 3) + 1, kind = command & 3, bytes = kind == 3 ? 0 : 4 >> kind;
					const size_t size = ((kind == 3 ? 2 : bytes * numbers) * count + 3) & ~size_t{3};
					if (size > data.size() - at) // what comes after the last command
						return;
					const u8* from = &data[at];
					const auto number = [&](u32 i) -> s32 {
						if (kind == 0)
							return static_cast<s32>(Word(from + i * 4));
						s16 half;
						std::memcpy(&half, from + i * 2 * (kind == 1), sizeof(half));
						return kind == 1 ? half : static_cast<s8>(from[i]);
					};
					// Two numbers place a texture, and run through the same sums.
					if (sums && kind != 3 && (numbers == 3 || numbers == 2))
					{
						for (u32 i = 0; i < count * numbers; i++)
						{
							s32& to = sum[i % numbers];
							to = static_cast<s32>(static_cast<u32>(to) + static_cast<u32>(number(i)));
							if (numbers == 3 && i % 3 == 2)
								places.push_back({sum[0], sum[1], sum[2]});
						}
					}
					else if (numbers == 4 && kind == 3)
					{
						for (u32 i = 0; i < count; i++)
						{
							// 128 is the whole of a colour for the GS.
							const u32 five = from[i * 2] | from[i * 2 + 1] << 8;
							const auto part = [&](u32 shift) { return std::min(255u, (five >> shift & 31) << 4); };
							colors.push_back(0xff000000 | part(0) << 16 | part(5) << 8 | part(10));
						}
					}
					else if (numbers == 1 && kind == 2)
						flags.insert(flags.end(), from, from + count);
					at += size;
				}
				else if (command == 0x20)
					at += 4;
				else if (command == 0x30)
				{
					if (at + 16 > data.size())
						return;
					std::memcpy(sum.data(), &data[at], sizeof(sum));
					at += 16;
				}
				else if (command == 0x31)
					at += 16;
				else if (command == 5)
					sums = (code & 3) == 2;
				else if (command == 0x14 || command == 0x15 || command == 0x17)
					close();
				else if (command == 0x50 || command == 0x51)
					at += size_t{(code & 0xffff) ? code & 0xffff : 0x10000} * 16;
			}
		}

		/// Adds the triangles of a block's shape. Each of its parts starts with the same two commands.
		void AddShape(Bytes data, std::vector<Face>& faces)
		{
			size_t start = data.size();
			for (size_t at = 0; at + 20 <= data.size(); at += 16)
			{
				if (Word(&data[at]) != 0x68010000 || Word(&data[at + 16]) != 0x64010001)
					continue;
				if (start < at)
					AddPart(data.subspan(start, at - start), faces);
				start = at;
			}
			if (start < data.size())
				AddPart(data.subspan(start), faces);
		}

		/// Fills the pixels whose middles are inside a triangle.
		void Fill(std::vector<u32>& to, int wide, int high, const std::array<float, 3>& x, const std::array<float, 3>& y, u32 color)
		{
			const auto [top, bottom] = std::ranges::minmax(y);
			const int first = static_cast<int>(std::ceil(std::clamp(top - 0.5f, 0.0f, float(high))));
			const int last = static_cast<int>(std::floor(std::clamp(bottom - 0.5f, -1.0f, high - 1.0f)));
			for (int row = first; row <= last; row++)
			{
				float left = std::numeric_limits<float>::max(), right = std::numeric_limits<float>::lowest();
				for (int i = 0; i < 3; i++)
				{
					const int j = (i + 1) % 3;
					const float from = y[i] - (row + 0.5f), until = y[j] - (row + 0.5f);
					if ((from < 0) == (until < 0))
						continue;
					const float across = x[i] + (x[j] - x[i]) * from / (from - until);
					left = std::min(left, across);
					right = std::max(right, across);
				}
				const int start = static_cast<int>(std::ceil(std::clamp(left - 0.5f, 0.0f, float(wide))));
				const int end = static_cast<int>(std::floor(std::clamp(right - 0.5f, -1.0f, wide - 1.0f)));
				if (start <= end)
					std::fill(to.begin() + row * wide + start, to.begin() + row * wide + end + 1, color);
			}
		}

		constexpr u32 SEA = 0xff000000; // as the shapes have their water

		bool PublishCity(const SectorReader& read, s32, const Publish& publish)
		{
			constexpr u32 SECTOR = 2048, PACK = 0x13000000, SHAPE = 0x11000000, SHAPES = 161;
			const DiscFile file = FindFile(read, "AMALGA.PAK");
			if (!file.sector)
				return false;
			const auto load = [&](u32 at, u32 size) {
				Buffer data;
				if (at > file.size || size > file.size - at)
					return data;
				const u32 skip = at % SECTOR;
				data.resize((skip + size + SECTOR - 1) / SECTOR * SECTOR);
				if (!read(file.sector + at / SECTOR, data))
					return Buffer();
				data.erase(data.begin(), data.begin() + skip);
				data.resize(size);
				return data;
			};

			const Buffer head = load(0, 0x8800);
			if (head.empty())
				return false;
			const u32 start = Word(&head[16]);
			std::vector<Face> faces;
			std::vector<std::string> found;
			for (size_t entry = 0x30; entry + 0x38 <= std::min<size_t>(start, head.size()) && Word(&head[entry + 28]) == PACK; entry += 0x38)
			{
				// The city's blocks have a letter and a number for a name.
				const char* name = reinterpret_cast<const char*>(&head[entry]);
				if (strnlen(name, 28) > 4)
					continue;
				const u32 pack = start + Word(&head[entry + 32]);
				const Buffer top = load(pack, 32);
				if (top.empty())
					return false;
				const u32 size = Word(&top[24]);
				if (size > 0x40000)
					continue;
				const Buffer list = load(pack, size);
				for (size_t at = 0; at + 40 <= list.size(); at += 8)
				{
					if (std::memcmp(&list[at], "MINIMAP_", 8) || Word(&list[at + 28]) != SHAPE)
						continue;
					const char* text = reinterpret_cast<const char*>(&list[at]);
					std::string shape(text, strnlen(text, 28));
					if (std::ranges::find(found, shape) != found.end())
						continue;
					const Buffer data = load(pack + size + Word(&list[at + 32]), Word(&list[at + 36]));
					if (data.empty())
						return false;
					AddShape(data, faces);
					found.push_back(std::move(shape));
				}
				if (!publish("", 0, 0, -1, {}))
					return false;
			}
			if (found.size() != SHAPES)
				return false;
			std::ranges::stable_sort(faces, {}, &Face::height);

			constexpr int wide = 2 * WIDTH, high = 2 * HEIGHT;
			std::vector<u32> large(wide * high), pixels(WIDTH * HEIGHT);
			for (int tile = 0; tile < COLUMNS * ROWS; tile++)
			{
				std::ranges::fill(large, SEA);
				const float left = tile % COLUMNS * wide, above = tile / COLUMNS * high;
				for (const Face& face : faces)
				{
					std::array<float, 3> x, y;
					for (int i = 0; i < 3; i++)
					{
						x[i] = face.x[i] * 2 / PIXEL - left;
						y[i] = face.y[i] * 2 / PIXEL - above;
					}
					if (std::ranges::max(x) > 0 && std::ranges::min(x) < wide)
						Fill(large, wide, high, x, y, face.color);
				}
				for (int i = 0; i < WIDTH * HEIGHT; i++)
				{
					const u32* from = &large[i / WIDTH * 2 * wide + i % WIDTH * 2];
					u32 pixel = 0xff000000;
					for (int shift = 0; shift < 24; shift += 8)
						pixel |= ((from[0] >> shift & 255) + (from[1] >> shift & 255) + (from[wide] >> shift & 255) + (from[wide + 1] >> shift & 255)) / 4 << shift;
					pixels[i] = pixel;
				}
				if (!publish("map", WIDTH, HEIGHT, tile, pixels))
					return false;
			}
			return true;
		}

		// ---- The gauges' picture ----

		/// The game has a table of the pictures of its display, with their names. Each has a list of what goes to the GS.
		bool FindSheet(Bytes memory, Texture& t)
		{
			const Memory m{memory};
			constexpr u32 ROW = 0x6bec2c;
			const u32 picture = m.Text(ROW, "i_igo_gauge") ? m.Object(ROW + 0x20) : 0;
			// 256 colours, and 256 by 256 pixels.
			if (!picture || m.Read(picture + 0x158) != 0x30000040 || m.Read(picture + 0x1d8) != 0x30001000)
				return false;
			t.palette = m.Object(picture + 0x15c);
			t.pixels = m.Object(picture + 0x1dc);
			return t.pixels.address && t.palette.address;
		}

		constexpr Texture SPIDER_MAN_2_TEXTURES[] = {
			{"gauge", 256, 256, 8, Layout::Linear, 0, 0, 0, 0, 0, FindSheet},
		};

		template <const Program& P>
		constexpr Panel PANEL = {
			.read = ReadSpiderMan2<P>,
			.memory = SPIDER_MAN_2_TEXTURES,
			.disc = PublishCity,
			.switches = SpiderMan2Switches<P>,
		};
	} // namespace

	constexpr Panel SpiderMan2Panel = PANEL<US>;
	constexpr Panel SpiderMan2EuropePanel = PANEL<EUROPE>;
} // namespace GamePanels

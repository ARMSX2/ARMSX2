// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Sly 3: Honor Among Thieves, the US and European discs.

#include "GamePanels/Sly3Frame.h"
#include "panels/Sly3/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <bit>
#include <limits>
#include <utility>
#include <vector>

namespace GamePanels
{
	namespace
	{
		// The gadget table and map plane, the class tables and the global variables move separately.
		struct Program
		{
			u32 tables, classes, globals;
			float left, top;
			bool latin1;
		};
		constexpr Program US{0, 0, 0, 1792, 1936, false};
		constexpr Program EUROPE{0x980, 0xa80, 0x1680, 1824, 1920, true};

		constexpr u32 PLAYER = 0x36f84c; // the character the player controls
		constexpr u32 STOPPED = 0x36f8c0; // 1 in a talk, a film, the pause menu and its pages
		constexpr u32 LEAVING = 0x4797c4; // not 0 from the wish to go to another area until it is loaded
		constexpr u32 AREA = 0x47989c;
		constexpr u32 JOB = 0x4794c4; // the job he is on, or 0
		constexpr u32 COINS = 0x468ddc;
		constexpr u32 WAYPOINTS = 0x478a40; // the first of the objects of this class, each of which has the next at 0x20

		// An object begins with a pointer to the functions of its class at 0xc.
		constexpr u32 GAUGE_CLASS = 0x3639b8, COUNTER_CLASS = 0x366f48, ART_CLASS = 0x3674d0;
		constexpr u32 WAYPOINT_CLASS = 0x369ea8, GOAL_CLASS = 0x358628, JOB_CLASS = 0x3587d8;

		u32 Object(const Memory& m, u32 pointer, u32 kind)
		{
			const u32 object = m.Object(pointer);
			return object && m.Read(object + 0xc) == kind ? object : 0;
		}

		/// The areas that the player walks through in the open. The others are the insides of buildings and places of single
		/// scenes, which have a roof where a map would have to show the ground.
		bool HasMap(u32 area)
		{
			return area == 3 || area == 8 || area == 15 || area == 23 || area == 31 || area == 35;
		}

		// ---- The game's texts ----

		/// Writes the text with this number to a place in Points, one byte per letter. Nothing for -1 and for a number without a text.
		void Write(const Program& p, const Memory& m, s32 number, s32* out, u32 size)
		{
			const u32 count = std::min(m.Read(p.globals + 0x47a2d4), 4000u), table = m.Object(p.globals + 0x47a2d8);
			u32 row = 0;
			while (row < count && m.Read(table + row * 8) != u32(number))
				row++;
			u32 from = row < count ? m.Object(table + row * 8 + 4) : 0;
			if (!from)
				return;
			for (u32 i = 0; i < size * 4; i++, from += 2)
			{
				u16 letter = m.Read<u16>(from);
				if (!letter)
					break;
				if (letter == 0x2018 || letter == 0x2019)
					letter = '\'';
				else if (letter == 0x201c || letter == 0x201d)
					letter = '"';
				if (letter < 0x20 || (letter > 0x7e && !(p.latin1 && letter >= 0xa0 && letter <= 0xff)))
					letter = ' ';
				out[i / 4] |= letter << i % 4 * 8;
			}
		}

		// ---- The player ----

		/// The classes of the characters he can be, in the order of SlyThief. There is a sixth, Penelope, who has no gauge in the game.
		constexpr u32 THIEVES[] = {0x35bc10, 0x352788, 0x35dc50, 0x3646c8, 0x35e930};

		/// The number and the price of the gadget on a button, and its name. The game's table has a row for each gadget.
		s32 ReadGadget(const Program& p, const Memory& m, u32 slot, s32* name)
		{
			constexpr s32 count = 67;
			const s32 gadget = m.Read<s32>(slot);
			if (gadget <= 0 || gadget >= count)
				return 0;
			const u32 row = p.tables + 0x343098 + gadget * 0x3c;
			const s32 kind = m.Read<s32>(row), price = m.Read<s32>(row + 12);
			// 1 works while its button is held and 2 at once. The others are not for a button.
			if ((kind != 1 && kind != 2) || price < 0 || price > 100)
				return 0;
			Write(p, m, m.Read<s32>(row + 28), name, SLY_GADGET_SIZE);
			return gadget | price << 8 | (kind == 1 ? 1 << 16 : 0);
		}

		/// The place of an object in the world, east, north and up.
		bool ReadPlace(const Memory& m, u32 object, std::array<float, 3>& place)
		{
			const u32 body = m.Object(object + 0x50);
			for (u32 i = 0; i < 3; i++)
			{
				place[i] = m.Read<float>(body + 0x70 + i * 4);
				if (!(std::abs(place[i]) < 32000))
					return false;
			}
			return body != 0;
		}

		// ---- The job and the waypoints ----

		/// What he has to do now: the goals of the job that are open and have a text. The game's own page of help lists them.
		void ReadGoals(const Program& p, const Memory& m, u32 job, Frame& f)
		{
			Sly3Frame panel{f};
			u32 goal = Object(m, job + 0x54, p.classes + GOAL_CLASS);
			for (int i = 0; goal && i < 100 && panel.goals() < s32(SLY_LINE_COUNT); i++, goal = Object(m, goal + 0x74, p.classes + GOAL_CLASS))
			{
				const s32 state = m.Read<s32>(goal + 0x44), text = m.Read<s32>(goal + 0x4c);
				if ((state == 1 || state == 2) && text >= 0)
					Write(p, m, text, panel.goal(panel.goals()++), SLY_LINE_SIZE);
			}
		}

		/// The waypoints that the game shows for a while when the player asks for them with L3, for this character.
		void ReadWaypoints(const Program& p, const Memory& m, u32 job, u32 character, Frame& f)
		{
			Sly3Frame panel{f};
			const auto add = [&](SlyMark mark, s32 kind) {
				u32 waypoint = Object(m, p.globals + WAYPOINTS, p.classes + WAYPOINT_CLASS);
				for (int i = 0; waypoint && i < 500 && panel.nearby() < s32(SLY_MARK_COUNT); i++, waypoint = Object(m, waypoint + 0x20, p.classes + WAYPOINT_CLASS))
				{
					std::array<float, 3> place;
					if (!(m.Read<u8>(waypoint + 0x2f) & 1) || m.Read<s32>(waypoint + 0x130) != kind ||
						!(m.Read(waypoint + 0x1a0) & character) || !ReadPlace(m, waypoint, place))
						continue;
					if (mark == SlyMark::Job)
					{
						// A job begins with the goal that its waypoint stands at.
						const u32 goal = Object(m, waypoint + 0x140, p.classes + GOAL_CLASS), starts = goal ? Object(m, goal + 0x6c, p.classes + JOB_CLASS) : 0;
						if (!starts)
							continue;
						if (panel.goals() < s32(SLY_LINE_COUNT))
							Write(p, m, m.Read<s32>(starts + 0x60), panel.goal(panel.goals()++), SLY_LINE_SIZE);
					}
					const u32 index = panel.nearby()++;
					panel.setMarkEast(index, std::lround(place[0]));
					panel.setMarkNorth(index, std::lround(place[1]));
					panel.markKind(index) = static_cast<s32>(mark);
				}
			};
			if (job)
				add(SlyMark::Goal, 1);
			else
				add(SlyMark::Job, 0);
			add(SlyMark::Safehouse, -1);
		}

		u32 FindGauge(const Program& p, const Memory& m, u32 player)
		{
			const u32 gauge = Object(m, player + 0x168, p.classes + GAUGE_CLASS);
			return gauge && m.Read(gauge + 0x13c) == player ? gauge : 0;
		}

		template <const Program& p>
		bool ReadSly3(const Memory& m, Frame& f)
		{
			Sly3Frame panel{f};
			const u32 player = m.Object(p.classes + PLAYER);
			if (m.Read(p.classes + STOPPED) != 0 || m.Read(p.globals + LEAVING) != 0)
				return false;
			const auto thief = std::ranges::find(THIEVES, m.Read(player + 0xc) - p.classes);
			const u32 gauge = FindGauge(p, m, player);
			// The game's own gauge has a state: 1 is away and 2 on the screen.
			if (thief == std::end(THIEVES) || !gauge || m.Read(gauge + 0x48) != 2)
				return false;
			panel.thief() = static_cast<s32>(thief - std::begin(THIEVES));

			panel.health() = m.Read<s32>(player + 0x16c);
			panel.capacity() = m.Read<s32>(player + 0x170);
			panel.magic() = m.Read<s32>(player + 0x174);
			panel.magicCap() = m.Read<s32>(player + 0x178);
			panel.money() = m.Read<s32>(p.globals + COINS);
			if (panel.capacity() <= 0 || panel.capacity() > 1000 || panel.health() < 0 || panel.health() > panel.capacity() || panel.magicCap() <= 0 ||
				panel.magicCap() > 1000 || panel.magic() < 0 || panel.magic() > panel.magicCap() || panel.money() < 0 || panel.money() > 999999)
				return false;
			const auto gadget = [&](u32 i) { return ReadGadget(p, m, player + 0x1250 + i * 12, panel.gadgetName(i)); };
			panel.gadgetL1() = gadget(0);
			panel.gadgetL2() = gadget(1);
			panel.gadgetR2() = gadget(2);

			std::array<float, 3> place;
			const u32 body = m.Object(player + 0x50);
			const float east = m.Read<float>(body + 0x40), north = m.Read<float>(body + 0x44);
			if (!ReadPlace(m, player, place) || !(std::abs(east) <= 1.01f) || !(std::abs(north) <= 1.01f))
				return false;
			panel.east() = static_cast<s32>(place[0]);
			panel.north() = static_cast<s32>(place[1]);
			panel.facing() = (static_cast<s32>(std::lround(std::atan2(east, north) * 57.29578f)) + 360) % 360;
			const u32 area = m.Read(p.globals + AREA);
			panel.scene() = HasMap(area) ? area : 0;

			const u32 job = Object(m, p.globals + JOB, p.classes + JOB_CLASS);
			if (job)
			{
				Write(p, m, m.Read<s32>(job + 0x60), panel.job(), SLY_JOB_SIZE);
				ReadGoals(p, m, job, f);
			}
			ReadWaypoints(p, m, job, m.Read(player + 0x164), f);
			return true;
		}

		/// The places on the screen of the gauge for health and gadget power and of the coins, two floats each. Far outside,
		/// nothing of them shows, whether the game has them up or not.
		template <const Program& p>
		std::vector<Switch> Sly3Switches(const Memory& m)
		{
			const u32 gauge = FindGauge(p, m, m.Object(p.classes + PLAYER)), counter = Object(m, p.globals + 0x479764, p.classes + COUNTER_CLASS);
			if (!counter)
				return {};
			constexpr u32 pie = Bit(Item::Health) | Bit(Item::Magic), coins = Bit(Item::Money);
			constexpr u32 away = std::bit_cast<u32>(4000.0f), x = std::bit_cast<u32>(p.left), y = std::bit_cast<u32>(p.top);
			const Switch words[] = {
				{pie, gauge + 0x8c, ~0u, away, x, true, gauge + 0xc},
				{pie, gauge + 0x90, ~0u, away, y, true, gauge + 0xc},
				{coins, counter + 0x8c, ~0u, away, x, true, counter + 0xc},
				{coins, counter + 0x90, ~0u, away, y, true, counter + 0xc},
			};
			return FixedSwitches(m, words);
		}

		// ---- The game's drawings ----

		// The game's display, its lettering and its icons are drawings: shapes made of strips of corners, each strip in one
		// colour. One pixel of a screen of 640 by 448 has UNIT of their units.
		constexpr float UNIT = 16;

		enum class StripKind : u8
		{
			Fan = 1, // triangles that share the first corner
			Strip, // triangles of three corners in a row
			Line,
		};

		struct Strip
		{
			StripKind kind;
			u8 layer; // the higher ones cover the lower ones
			std::array<u8, 4> colour; // red, green, blue and alpha, of which 0 takes away what is there
			std::vector<std::array<s16, 2>> corners;
		};

		using Shape = std::vector<Strip>;

		/// Reads values one after the other. One that would be past the end is 0, and then `good` is false from there on.
		struct Reader
		{
			Bytes bytes;
			size_t at = 0;
			bool good = true;

			template <typename T>
			T Next()
			{
				T value{};
				good = good && at <= bytes.size() && bytes.size() - at >= sizeof(T);
				if (good)
				{
					std::memcpy(&value, bytes.data() + at, sizeof(value));
					at += sizeof(value);
				}
				return value;
			}
		};

		/// A shape in the form it has on the disc and in what GatherArt copies.
		bool ReadShape(Reader& r, Shape& shape)
		{
			const u32 strips = r.Next<u16>();
			for (u32 i = 0; i < strips && r.good; i++)
			{
				Strip strip;
				const u32 corners = r.Next<u8>();
				strip.layer = r.Next<u8>();
				strip.kind = r.Next<StripKind>();
				r.Next<u16>();
				for (u32 c = 0; c < corners; c++)
				{
					strip.colour = r.Next<std::array<u8, 4>>();
					r.Next<u8>();
					strip.corners.push_back(r.Next<std::array<s16, 2>>());
				}
				shape.push_back(std::move(strip));
			}
			return r.good && !shape.empty();
		}

		/// Where a shape goes in a picture, as in the game's own table: two columns of a matrix, and a place in its pixels.
		struct Turn
		{
			float xx = 1, xy = 0, yx = 0, yy = 1, x = 0, y = 0;
			std::array<u8, 3> tint = {255, 255, 255};
		};

		/// A picture that is drawn FINE times as large in each direction and then made smaller, for smooth edges.
		class Canvas
		{
		public:
			Canvas(int width, int height)
				: m_width(width * FINE)
				, m_height(height * FINE)
				, m_pixels(m_width * m_height)
			{
			}

			/// Draws a shape with its origin at a place in the picture, each of its units `scale` pixels large.
			void Draw(const Shape& shape, const Turn& turn, float x, float y, float scale)
			{
				std::vector<const Strip*> strips;
				for (const Strip& strip : shape)
					strips.push_back(&strip);
				std::ranges::stable_sort(strips, {}, &Strip::layer);
				std::vector<Corner> to;
				for (const Strip* strip : strips)
				{
					to.clear();
					for (const auto& [cx, cy] : strip->corners)
						to.push_back({(x + (cx * turn.xx + cy * turn.yx + turn.x * UNIT) * scale) * FINE,
							(y + (cx * turn.xy + cy * turn.yy + turn.y * UNIT) * scale) * FINE});
					// The game takes 128 for a full alpha, and its drawings have 127 for that.
					const auto part = [&](int i) { return u32(strip->colour[i] * turn.tint[i] / 255); };
					const u32 colour = std::min(strip->colour[3] * 2 + 1, 255) << 24 | part(0) << 16 | part(1) << 8 | part(2);
					const u32 paint = strip->colour[3] ? colour : 0;
					for (size_t i = 0; i + 1 < to.size() && strip->kind == StripKind::Line; i++)
						Line(to[i], to[i + 1], 1.5f * UNIT * scale * FINE, paint);
					for (size_t i = 0; i + 2 < to.size() && strip->kind != StripKind::Line; i++)
						Fill(std::array<Corner, 3>{to[strip->kind == StripKind::Fan ? 0 : i], to[i + 1], to[i + 2]}, paint);
				}
			}

			std::vector<u32> Finish() const
			{
				const int width = m_width / FINE, height = m_height / FINE;
				std::vector<u32> image(width * height);
				for (int i = 0; i < width * height; i++)
				{
					u32 alpha = 0, red = 0, green = 0, blue = 0;
					for (int k = 0; k < FINE * FINE; k++)
					{
						const u32 p = m_pixels[(i / width * FINE + k / FINE) * m_width + i % width * FINE + k % FINE], a = p >> 24;
						alpha += a;
						red += (p >> 16 & 255) * a;
						green += (p >> 8 & 255) * a;
						blue += (p & 255) * a;
					}
					if (alpha)
						image[i] = alpha / (FINE * FINE) << 24 | red / alpha << 16 | green / alpha << 8 | blue / alpha;
				}
				return image;
			}

		private:
			static constexpr int FINE = 4;
			using Corner = std::array<float, 2>;

			/// Fills the pixels whose middles are inside a convex shape.
			template <size_t N>
			void Fill(const std::array<Corner, N>& corners, u32 paint)
			{
				float top = corners[0][1], bottom = top;
				for (const Corner& c : corners)
				{
					top = std::min(top, c[1]);
					bottom = std::max(bottom, c[1]);
				}
				const int last = static_cast<int>(std::ceil(std::clamp(bottom - 0.5f, 0.0f, float(m_height))));
				for (int row = static_cast<int>(std::ceil(std::clamp(top - 0.5f, 0.0f, float(m_height)))); row < last; row++)
				{
					float left = std::numeric_limits<float>::max(), right = std::numeric_limits<float>::lowest();
					for (size_t i = 0; i < N; i++)
					{
						const Corner &a = corners[i], &b = corners[(i + 1) % N];
						const float from = a[1] - (row + 0.5f), until = b[1] - (row + 0.5f);
						if ((from < 0) == (until < 0))
							continue;
						const float at = a[0] + (b[0] - a[0]) * from / (from - until);
						left = std::min(left, at);
						right = std::max(right, at);
					}
					const int start = static_cast<int>(std::ceil(std::clamp(left - 0.5f, 0.0f, float(m_width))));
					const int end = static_cast<int>(std::ceil(std::clamp(right - 0.5f, 0.0f, float(m_width))));
					for (int x = start; x < end; x++)
						Put(m_pixels[row * m_width + x], paint);
				}
			}

			void Line(const Corner& a, const Corner& b, float width, u32 paint)
			{
				const float x = b[0] - a[0], y = b[1] - a[1], length = std::hypot(x, y);
				if (length < 0.01f)
					return;
				const float dx = -y / length * width / 2, dy = x / length * width / 2;
				Fill(std::array<Corner, 4>{{{a[0] + dx, a[1] + dy}, {b[0] + dx, b[1] + dy}, {b[0] - dx, b[1] - dy}, {a[0] - dx, a[1] - dy}}}, paint);
			}

			static void Put(u32& pixel, u32 paint)
			{
				const u32 alpha = paint >> 24, below = pixel >> 24;
				if (alpha == 255 || !alpha || !below)
				{
					pixel = paint;
					return;
				}
				u32 mixed = std::max(alpha, below) << 24;
				for (const int shift : {0, 8, 16})
					mixed |= ((paint >> shift & 255) * alpha + (pixel >> shift & 255) * (255 - alpha)) / 255 << shift;
				pixel = mixed;
			}

			int m_width, m_height;
			std::vector<u32> m_pixels;
		};

		/// Draws shapes as large as they fit into the middle of a picture, or onto its lower edge, and publishes it.
		bool PublishShapes(const Publish& publish, const char* name, int width, int height, std::span<const std::pair<Shape, Turn>> parts,
			bool stands = false)
		{
			constexpr float margin = 2;
			constexpr float far = std::numeric_limits<float>::max();
			float left = far, top = far, right = -far, bottom = -far;
			for (const auto& [shape, turn] : parts)
			{
				for (const Strip& strip : shape)
				{
					for (const auto& [cx, cy] : strip.corners)
					{
						const float x = cx * turn.xx + cy * turn.yx + turn.x * UNIT, y = cx * turn.xy + cy * turn.yy + turn.y * UNIT;
						left = std::min(left, x);
						right = std::max(right, x);
						top = std::min(top, y);
						bottom = std::max(bottom, y);
					}
				}
			}
			if (!(right > left && bottom > top))
				return true;
			const float scale = std::min((width - 2 * margin) / (right - left), (height - 2 * margin) / (bottom - top));
			Canvas canvas(width, height);
			const float y = stands ? height - margin - bottom * scale : (height - (top + bottom) * scale) / 2;
			for (const auto& [shape, turn] : parts)
				canvas.Draw(shape, turn, (width - (left + right) * scale) / 2, y, scale);
			return publish(name, width, height, -1, canvas.Finish());
		}

		// ---- The drawings that are in memory in every area ----

		/// Copies a shape out of the packet that sends it to the VU, in the form it has on the disc. The packet has a table of the
		/// strips, a colour for each, and then the corners of one strip after the other.
		bool GatherShape(const Memory& m, u32 row, Buffer& data)
		{
			u32 tag = row && m.Read(row + 4) == 1 ? m.Object(row + 0x1c) : 0;
			std::vector<std::array<u8, 3>> table; // kind, corners and layer
			std::vector<u32> colours, corners;
			Buffer strips;
			u16 count = 0;
			const auto put = [](Buffer& to, const auto& value) {
				const size_t at = to.size();
				to.resize(at + sizeof(value));
				std::memcpy(to.data() + at, &value, sizeof(value));
			};
			const auto finish = [&]() {
				if (table.size() != colours.size())
					return false;
				size_t from = 0;
				for (size_t i = 0; i < table.size(); i++, count++)
				{
					const auto [kind, length, layer] = table[i];
					if (from + length > corners.size())
						return false;
					put(strips, std::array<u8, 5>{length, layer, kind, 1, 0});
					for (u32 c = 0; c < length; c++)
					{
						put(strips, colours[i]);
						put(strips, u8(0));
						put(strips, corners[from++]);
					}
				}
				table.clear();
				colours.clear();
				corners.clear();
				return true;
			};
			while (tag)
			{
				const u32 end = tag + 16 + (m.Read(tag) & 0xffff) * 16;
				for (u32 at = tag + 8; at < end;)
				{
					const u32 code = m.Read(at), command = code >> 24 & 0x7f, number = code >> 16 & 255;
					at += 4;
					if ((command & 0x60) == 0x60) // UNPACK
					{
						const u32 parts = (command >> 2 & 3) + 1, bits = 32 >> (command & 3), rows = number ? number : 256;
						if (parts == 3 && bits == 8)
						{
							if (!finish())
								return false;
							for (u32 i = 0; i < rows; i++)
								table.push_back(m.Read<std::array<u8, 3>>(at + i * 3));
						}
						else if (parts == 4 && bits == 8)
						{
							for (u32 i = 0; i < rows; i++)
								colours.push_back(m.Read(at + i * 4));
						}
						else if (parts == 2 && bits == 16)
						{
							for (u32 i = 0; i < rows; i++)
								corners.push_back(m.Read(at + i * 4));
						}
						at += (rows * parts * bits + 31) / 32 * 4;
					}
					else if (command == 0x20) // STMASK
						at += 4;
					else if (command == 0x30 || command == 0x31) // STROW, STCOL
						at += 16;
					else if (command >= 0x4a) // MPG, DIRECT and DIRECTHL
						return false;
				}
				const u32 kind = m.Read(tag) >> 28 & 7;
				if (kind == 6 || kind == 7) // the last
				{
					if (!finish() || !count)
						return false;
					put(data, count);
					data.insert(data.end(), strips.begin(), strips.end());
					return true;
				}
				if (kind != 1)
					return false;
				tag = end;
			}
			return false;
		}

		/// A drawing's row for its own part of this number.
		u32 ArtRow(const Memory& m, u32 art, u32 number)
		{
			const u32 table = m.Object(art + 0x44);
			return table && number < m.Read(art + 0x40) && number < 1000 ? table + number * 48 : 0;
		}

		// The game's two letterings: the one of its talks, and the heavy one of its titles.
		constexpr char LETTERS[] = "!\"$%&'()+,-./0123456789:?ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
		constexpr int LETTER_COUNT = sizeof(LETTERS) - 1, LETTER_COLUMNS = 13;
		constexpr int LETTER_ROWS = (LETTER_COUNT + LETTER_COLUMNS - 1) / LETTER_COLUMNS;

		constexpr struct
		{
			const char* name;
			u32 number; // of the lettering among the parts of its drawing
			int width, height; // of a letter's square
			float baseline, scale; // in the square, and pixels to a unit
		} LETTERINGS[] = {
			{"letters", 0, 76, 76, 60, 0.074f},
			{"titles", 2, 96, 76, 62, 0.094f},
		};

		// The people the player can be, in the order of SlyThief, and a coin. The Panda King's arms are a shape of their own.
		constexpr struct
		{
			const char* name;
			u32 number, front;
		} PEOPLE[] = {{"sly", 4}, {"bentley", 25}, {"murray", 49}, {"guru", 93}, {"panda", 105, 107}};
		constexpr int PERSON_SIZE = 400, COIN_SIZE = 96;

		template <const Program& p>
		bool GatherArt(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const u32 people = Object(m, p.globals + 0x4797bc, p.classes + ART_CLASS);
			const u32 coin = Object(m, p.globals + 0x479764, p.classes + COUNTER_CLASS);
			const u32 text = Object(m, p.globals + 0x4797b4, p.classes + ART_CLASS);
			for (const auto& person : PEOPLE)
			{
				if (!GatherShape(m, ArtRow(m, people, person.number), data) ||
					(person.front && !GatherShape(m, ArtRow(m, people, person.front), data)))
					return false;
			}
			if (!GatherShape(m, ArtRow(m, coin, 7), data))
				return false;
			for (const auto& lettering : LETTERINGS)
			{
				const u32 row = ArtRow(m, text, lettering.number), letters = row ? m.Object(row + 0x10) : 0, count = m.Read(row + 0xc);
				if (!letters || m.Read(row + 4) != 8 || count > 300)
					return false;
				for (int i = 0; i < LETTER_COUNT; i++)
				{
					u32 letter = 0;
					while (letter < count && m.Read(letters + letter * 12) != u32(LETTERS[i]))
						letter++;
					// Not every lettering has all of them. An empty shape stands for one that is not there.
					if (letter == count || !GatherShape(m, m.Object(letters + letter * 12 + 8), data))
						data.insert(data.end(), 2, 0);
				}
			}
			return true;
		}

		bool DrawArt(Bytes data, const Publish& publish)
		{
			Reader r{data};
			for (const auto& person : PEOPLE)
			{
				std::vector<std::pair<Shape, Turn>> parts(person.front ? 2 : 1);
				for (auto& [shape, turn] : parts)
				{
					if (!ReadShape(r, shape))
						return false;
				}
				if (!PublishShapes(publish, person.name, PERSON_SIZE, PERSON_SIZE, parts, true))
					return false;
			}
			std::array<std::pair<Shape, Turn>, 1> coin;
			if (!ReadShape(r, coin[0].first) || !PublishShapes(publish, "coin", COIN_SIZE, COIN_SIZE, coin))
				return false;
			for (const auto& lettering : LETTERINGS)
			{
				const int width = lettering.width, height = lettering.height;
				std::vector<u32> sheet(LETTER_COLUMNS * width * LETTER_ROWS * height);
				for (int i = 0; i < LETTER_COUNT; i++)
				{
					Shape shape;
					if (!ReadShape(r, shape))
					{
						if (!r.good)
							return false;
						continue;
					}
					Canvas canvas(width, height);
					canvas.Draw(shape, {}, 6, lettering.baseline, lettering.scale);
					const std::vector<u32> letter = canvas.Finish();
					for (int y = 0; y < height; y++)
						std::copy_n(letter.begin() + y * width, width, sheet.begin() + (i / LETTER_COLUMNS * height + y) * LETTER_COLUMNS * width + i % LETTER_COLUMNS * width);
				}
				if (!publish(lettering.name, LETTER_COLUMNS * width, LETTER_ROWS * height, -1, sheet))
					return false;
			}
			return true;
		}

		template <const Program& p>
		constexpr Drawing ART = {GatherArt<p>, DrawArt};

		/// The sign in the middle of the gauge of each one the player can be: the number of the shape in the gauge's drawing, and a
		/// name for the page. Each has a gauge of his own.
		constexpr struct
		{
			const char* name;
			u32 number;
		} SIGNS[] = {{"sign0", 11}, {"sign1", 11}, {"sign2", 11}, {"sign3", 10}, {"sign4", 10}};
		constexpr int SIGN_SIZE = 176;

		template <const Program& p>
		bool GatherSign(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const u32 player = m.Object(p.classes + PLAYER);
			const auto thief = std::ranges::find(THIEVES, m.Read(player + 0xc) - p.classes);
			const u32 gauge = player && thief != std::end(THIEVES) ? FindGauge(p, m, player) : 0;
			if (!gauge)
				return false;
			data.assign(1, static_cast<u8>(thief - std::begin(THIEVES)));
			return GatherShape(m, ArtRow(m, gauge, SIGNS[data[0]].number), data);
		}

		bool DrawSign(Bytes data, const Publish& publish)
		{
			Reader r{data, 1};
			std::array<std::pair<Shape, Turn>, 1> parts;
			return ReadShape(r, parts[0].first) && PublishShapes(publish, SIGNS[data[0]].name, SIGN_SIZE, SIGN_SIZE, parts);
		}

		template <const Program& p>
		constexpr Drawing SIGN = {GatherSign<p>, DrawSign};

		// ---- The gadgets' icons ----

		// The game loads them from the disc only when the player opens their page, so the panel takes them from there too: a page
		// for each of the three who have gadgets, and one that has the mask on the game's beacons.
		constexpr Extent SLY_PAGE = {825792, 30827, 0xebf71f0d}, BENTLEY_PAGE = {825824, 30512, 0xcc04a7bd};
		constexpr Extent MURRAY_PAGE = {805152, 20512, 0xed8bbb6e}, MASK_PAGE = {805216, 10808, 0x64487e05};

		/// One shape of an icon: where it starts in the unpacked page, and where it goes.
		struct Part
		{
			u32 at;
			Turn turn = {};
		};

		/// Up to six shapes make an icon. Its name is the gadget's number.
		struct Icon
		{
			const char* name;
			std::array<Part, 6> parts;
		};

		constexpr std::array<u8, 3> RED = {255, 110, 110}, GREEN = {90, 190, 110};

		constexpr Icon SLY_ICONS[] = {
			{"25", {{{33089}}}}, // smoke bomb
			{"26", {{{10625}}}}, // combat dodge
			{"29", {{{37455}}}}, // feral pounce
			{"30", {{{30026}}}}, // mega jump
			{"31", {{{15047, {0.8f, 0, 0, 0.8f, 203, 221}}, {16790, {0.648f, 0, 0, 0.648f, 184.68f, 205.36f}},
						{16790, {0.016f, -0.453f, 0.453f, 0.016f, 194.96f, 231.2f}}, {16790, {0.026f, 0.582f, -0.582f, 0.026f, 222.84f, 238.68f}},
						{17589, {0.8f, 0, 0, 0.8f, 203, 221}}}}}, // knockout dive
			{"32", {{{17913}}}}, // shadow power, both levels
			{"33", {{{27931}}}}, // thief reflexes
			{"35", {{{13109}}}}, // rocket boots
			{"36", {{{39775, {0.425f, 0, 0, 0.481f}}}}}, // treasure map
			{"38", {{{19215, {0.84f, 0, 0, 0.88f, 374.12f, 302.6f}}, {20624, {0.904f, 0, 0, 0.678f, 390.48f, 304.28f}}}}}, // disguises
			{"39", {{{19215, {0.84f, 0, 0, 0.88f, 374.12f, 302.6f, RED}}, {20624, {0.904f, 0, 0, 0.678f, 390.48f, 304.28f, RED}}}}},
			{"40", {{{19215, {0.84f, 0, 0, 0.88f, 374.12f, 302.6f, GREEN}}, {20624, {0.904f, 0, 0, 0.678f, 390.48f, 304.28f, GREEN}}}}},
		};

		constexpr Part Spark(u32 at, float cosine, float sine, float x, float y) { return {at, {cosine, sine, -sine, cosine, x, y}}; }

		constexpr Icon BENTLEY_ICONS[] = {
			{"6", {{{48545, {0.8f, 0, 0, 0.8f, 213, 141}}, Spark(24155, 0.311f, -0.132f, 225.24f, 157.4f)}}}, // trigger bomb
			{"7", {{{51041, {0.8f, 0, 0, 0.8f, 323, 141}}, {51384, {0.92f, 0, 0, 0.92f, 317.96f, 140.32f}}}}}, // fishing pole
			{"8", {{{14174}}}}, // alarm clock
			{"9", {{{17825, {0.8f, 0, 0, 0.8f, 545.4f, 145}}, {17982, {0.012f, -0.224f, 0.206f, -0.002f, 550.48f, 165.24f}},
					   {17982, {0.016f, -0.295f, 0.224f, -0.002f, 566.44f, 163.96f}}, {18957, {0.8f, 0, 0, 0.8f, 545.4f, 145}},
					   {19363, {0.196f, 0.015f, -0.042f, 0.195f, 543.96f, 132.48f}}, {22174, {0.8f, 0, 0, 0.8f, 545.4f, 145}}}}}, // adrenaline burst
			{"10", {{{37767}}}}, // health extractor
			{"12", {{{22693, {0.8f, 0, 0, 0.8f, 323, 221}}, Spark(23734, 0.358f, 0.208f, 340.4f, 205.84f),
						Spark(23734, 0.293f, 0.026f, 299.56f, 220.44f), Spark(23734, 0.38f, -0.139f, 316.2f, 241.68f)}}}, // insanity strike
			{"13", {{{26777, {0.8f, 0, 0, 0.8f, 433, 221}}, Spark(24155, 0.311f, -0.132f, 445.24f, 237.4f), {29293, {0.8f, 0, 0, 0.8f, 433, 221}}}}}, // grapple-cam
			{"14", {{{31244}}}}, // size destabilizer
			{"15", {{{22693, {0.8f, 0, 0, 0.8f, 265.95f, 302}}, Spark(23734, 0.358f, 0.208f, 283.35f, 286.84f),
						Spark(23734, 0.293f, 0.026f, 242.51f, 301.44f), Spark(23734, 0.38f, -0.139f, 259.15f, 322.68f),
						{24155, {0.4f, 0, 0, 0.4f, 262.99f, 290.44f}}}}}, // rage bomb
			{"16", {{{40996}}}}, // reduction bomb
		};

		constexpr Icon MURRAY_ICONS[] = {
			{"17", {{{29771, {0.8f, 0, 0, 0.8f, 223, 141}}, {30397, {0.692f, 0, 0, 0.692f, 223, 141}}, {30558, {0.8f, 0, 0, 0.8f, 223, 141}}}}}, // ball
			{"18", {{{9366, {0.8f, 0, 0, 0.8f, 363, 141}}, {13061, {-0.231f, 0.236f, 0.231f, 0.235f, 357.44f, 138.48f}},
						{16024, {0.8f, 0, 0, 0.8f, 363, 141}}}}}, // berserker charge
			{"20", {{{16378}}}}, // guttural roar
			{"21", {{{19603}}}}, // fists of flame
			{"22", {{{33603}}}}, // temporal lock
			{"23", {{{22547, {0.8f, 0, 0, 0.8f, 503, 220.95f}}, {13061, {-0.123f, 0.134f, 0.144f, 0.11f, 487.88f, 209.134f}}}}}, // raging inferno flop
			{"24", {{{27401}}}}, // diablo fire slam
		};

		constexpr Icon MASK[] = {{"beacon", {{{5067}}}}};
		constexpr int ICON_WIDTH = 176;

		/// The game packs its pages: a bit of each eighth byte says whether a byte follows as it is, or two that tell where in the
		/// last 8 KiB of what is unpacked the next bytes are, and how many.
		Buffer Unpack(Bytes packed)
		{
			constexpr u32 window = 0x2000;
			Reader r{packed};
			Buffer data;
			while (r.good)
			{
				u32 bits = r.Next<u8>();
				for (int i = 0; i < 8 && r.at < packed.size(); i++, bits >>= 1)
				{
					if (bits & 1)
					{
						data.push_back(r.Next<u8>());
						continue;
					}
					const u32 word = r.Next<u16>(), back = (data.size() - word) % window;
					for (u32 k = 0; k < (word >> 13) + 3; k++)
						data.push_back(data.size() >= (back ? back : window) ? data[data.size() - (back ? back : window)] : 0);
				}
				if (r.at >= packed.size())
					break;
			}
			return data;
		}

		bool PublishPage(const SectorReader& read, const Extent& extent, std::span<const Icon> icons, const Publish& publish)
		{
			const Buffer page = Unpack(Read(read, extent));
			for (const Icon& icon : icons)
			{
				std::vector<std::pair<Shape, Turn>> parts;
				for (const Part& part : icon.parts)
				{
					if (!part.at)
						break;
					// A shape begins with its number, its kind and two more that are the same in all of them.
					Reader r{page, part.at + 10};
					if (!ReadShape(r, parts.emplace_back(Shape(), part.turn).first))
						return false;
				}
				if (!PublishShapes(publish, icon.name, ICON_WIDTH, ICON_WIDTH, parts))
					return false;
			}
			return true;
		}

		bool PublishIcons(const SectorReader& read, s32, const Publish& publish)
		{
			return PublishPage(read, SLY_PAGE, SLY_ICONS, publish) && PublishPage(read, BENTLEY_PAGE, BENTLEY_ICONS, publish) &&
				   PublishPage(read, MURRAY_PAGE, MURRAY_ICONS, publish) && PublishPage(read, MASK_PAGE, MASK, publish);
		}

		// ---- The map ----

		// The game tells what is solid by trees of planes: some for the area itself, and some for each thing in it. The space in front
		// of a plane goes on in one branch and the space behind it in the other. The map is a picture of how high the first solid
		// point is that a line straight down from the sky meets.

		constexpr s32 EMPTY = -1, SOLID = -2;

		/// What comes first in the data that GatherMap copies: the part of the world that has waypoints, and how high they are.
		struct Bounds
		{
			float west, east, south, north;
			float level; // of the one in the middle by height
		};

		/// What comes before each thing's nodes, planes and corners, which are copied as the game has them: three words, eight and
		/// four for each. The pointers in the nodes count from the start of the game's memory.
		struct Copied
		{
			u32 nodes, planes, corners;
			u32 node, plane; // where the first ones were in memory
			u32 is_area; // the area itself, and not something that stands in it
			std::array<std::array<float, 4>, 4> body; // the directions of its own axes in the world, and its place
		};

		constexpr u32 NODE_SIZE = 12, PLANE_SIZE = 32, CORNER_SIZE = 16;
		constexpr u32 WORLD_BEHIND = 0x341dd0; // a plane in the program that has the whole world behind it, for some nodes of all things

		/// Copies one of a thing's solid parts. This runs while the game waits, so it only copies.
		bool GatherForm(const Memory& m, u32 form, bool is_area, Buffer& data)
		{
			const Copied thing = {m.Read(form + 0x78), m.Read(form + 0xa8), m.Read(form + 0xa0), m.Object(form + 0x84), m.Object(form + 0xac),
				is_area, m.Read<std::array<std::array<float, 4>, 4>>(form + 0x30)};
			// 0x1c is not 0 for what is no ground, such as the depth under China's mountains, where one falls.
			if (!thing.nodes || m.Read(form + 0x1c) != 0)
				return false;
			const std::pair<u32, u32> parts[] = {{thing.node, NODE_SIZE * std::min(thing.nodes, MEMORY_SIZE / NODE_SIZE)},
				{thing.plane, PLANE_SIZE * std::min(thing.planes, MEMORY_SIZE / PLANE_SIZE)},
				{m.Object(form + 0xa4), CORNER_SIZE * std::min(thing.corners, MEMORY_SIZE / CORNER_SIZE)}};
			size_t size = sizeof(thing);
			for (const auto& [from, length] : parts)
			{
				if (length > MEMORY_SIZE - from)
					return false;
				size += length;
			}
			constexpr size_t most = 12 << 20; // the largest area of the game takes 6 MiB
			size_t at = data.size();
			if (at + size > most)
				return false;
			data.resize(at + size);
			std::memcpy(&data[at], &thing, sizeof(thing));
			at += sizeof(thing);
			for (const auto& [from, length] : parts)
			{
				std::memcpy(&data[at], &m.bytes[from], length);
				at += length;
			}
			return true;
		}

		/// Copies the area's solid things, and where its waypoints are, also those that the player does not see yet: the map is to
		/// show as much of the world as he can get to. It does not say where they are.
		template <const Program& p>
		bool GatherMap(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			if (!HasMap(m.Read(p.globals + AREA)) || m.Read(p.globals + LEAVING) != 0)
				return false;
			Bounds bounds = {32000, -32000, 32000, -32000};
			std::vector<float> levels;
			u32 waypoint = Object(m, p.globals + WAYPOINTS, p.classes + WAYPOINT_CLASS);
			for (int i = 0; waypoint && i < 500; i++, waypoint = Object(m, waypoint + 0x20, p.classes + WAYPOINT_CLASS))
			{
				std::array<float, 3> place;
				if (!ReadPlace(m, waypoint, place))
					continue;
				bounds.west = std::min(bounds.west, place[0]);
				bounds.east = std::max(bounds.east, place[0]);
				bounds.south = std::min(bounds.south, place[1]);
				bounds.north = std::max(bounds.north, place[1]);
				levels.push_back(place[2]);
			}
			if (levels.empty())
				return false;
			std::ranges::sort(levels);
			bounds.level = levels[levels.size() / 2];
			data.reserve(8 << 20);
			data.resize(sizeof(bounds));
			std::memcpy(data.data(), &bounds, sizeof(bounds));

			// The first list has the area itself, and the second what stands in it. Only what is there now counts.
			const auto gather = [&](u32 list, bool is_area) {
				bool some = false;
				u32 thing = m.Object(list);
				for (int i = 0; thing && i < 4000; i++, thing = m.Object(thing + 0x20))
				{
					const u32 forms = m.Object(thing + 0xd4), count = forms && (m.Read<u8>(thing + 0x2f) & 1) ? m.Read(thing + 0xd0) : 0;
					for (u32 k = 0; k < std::min(count, 64u); k++)
						some |= GatherForm(m, forms + k * 0xd0, is_area, data);
				}
				return some;
			};
			if (!gather(p.globals + 0x4786e0, true))
				return false;
			gather(p.globals + 0x4786d4, false);
			return true;
		}

		using Vector = std::array<float, 3>;

		struct Node
		{
			s32 behind, front; // the next nodes, or EMPTY or SOLID
			std::array<float, 4> plane; // the direction in which it faces, and how far it is from the origin in it
		};

		/// Where a thing is in the world.
		struct Thing
		{
			std::array<Vector, 3> axes;
			Vector place, low, high;
			bool is_area;
		};

		struct Solid
		{
			Thing thing;
			std::vector<Node> nodes;

			/// Takes the next thing out of the data. False when it does not hold together.
			bool Unpack(Reader& r, u32 world_behind)
			{
				const Copied from = r.Next<Copied>();
				const size_t planes = r.at + size_t(from.nodes) * NODE_SIZE, corners = planes + size_t(from.planes) * PLANE_SIZE;
				nodes.resize(from.nodes);
				const auto next = [&](u32 pointer, s32 none) { return pointer ? s32((pointer - from.node) / NODE_SIZE) : none; };
				for (Node& node : nodes)
				{
					const u32 behind = r.Next<u32>(), front = r.Next<u32>(), pointer = r.Next<u32>();
					node = {next(behind, SOLID), next(front, EMPTY), {0, 0, 0, 1}};
					if (node.behind >= s32(from.nodes) || node.front >= s32(from.nodes))
						return false;
					if (pointer == world_behind)
						continue;
					const u32 plane = (pointer - from.plane) / PLANE_SIZE;
					if (plane >= from.planes)
						return false;
					std::memcpy(&node.plane, &r.bytes[planes + plane * PLANE_SIZE], sizeof(node.plane));
				}
				thing.is_area = from.is_area != 0;
				for (u32 i = 0; i < 9; i++)
					thing.axes[i / 3][i % 3] = from.body[i / 3][i % 3];
				std::copy_n(from.body[3].begin(), 3, thing.place.begin());
				thing.low.fill(std::numeric_limits<float>::max());
				thing.high.fill(std::numeric_limits<float>::lowest());
				r.at = corners;
				for (u32 i = 0; i < from.corners; i++)
				{
					const auto corner = r.Next<std::array<float, 4>>();
					for (u32 k = 0; k < 3; k++)
					{
						const float at = thing.place[k] + corner[0] * thing.axes[0][k] + corner[1] * thing.axes[1][k] + corner[2] * thing.axes[2][k];
						thing.low[k] = std::min(thing.low[k], at);
						thing.high[k] = std::max(thing.high[k], at);
					}
				}
				return r.good;
			}

			/// How far down a line from `from` to `to` the first solid point is, from 0 to 1, or 2 when there is none. Takes the
			/// nodes it has looked at from `left`, and all of them when more parts wait than in any area of the game.
			float First(const Vector& from, const Vector& to, s64& left) const
			{
				// Where a plane cuts the line, the part of it behind the cut waits.
				struct Part
				{
					s32 at;
					float start, end;
				};
				std::array<Part, 256> waiting;
				size_t count = 0;
				Part part = {0, 0, 1};
				while (left-- > 0)
				{
					if (part.at == SOLID)
						return part.start;
					if (part.at == EMPTY)
					{
						if (!count)
							return 2;
						part = waiting[--count];
						continue;
					}
					const Node& node = nodes[part.at];
					const auto distance = [&](const Vector& p) {
						return node.plane[0] * p[0] + node.plane[1] * p[1] + node.plane[2] * p[2] - node.plane[3];
					};
					const float high = distance(from), low = distance(to);
					const float first = high + (low - high) * part.start, last = high + (low - high) * part.end;
					const s32 near = first < 0 ? node.behind : node.front;
					if ((first < 0) != (last < 0))
					{
						if (count == waiting.size())
						{
							left = 0;
							return 2;
						}
						const float middle = std::clamp(high / (high - low), part.start, part.end);
						waiting[count++] = {first < 0 ? node.front : node.behind, middle, part.end};
						part.end = middle;
					}
					part.at = near;
				}
				return 2;
			}
		};

		constexpr float SKY = 30000, DEPTH = -12000;
		constexpr float NOTHING = DEPTH, UNKNOWN = 2 * SKY;

		/// How high the world is in the middle of each pixel, from the north-west on. Nothing when that takes far longer than for
		/// any area of the game, because the nodes make a circle.
		std::vector<float> Heights(const std::vector<Solid>& solids, const Bounds& bounds, int width, int height, float unit)
		{
			std::vector<float> heights(width * height, NOTHING), found;
			s64 left_to_look_at = 500000000;
			for (const Solid& solid : solids)
			{
				const Thing& t = solid.thing;
				const auto pixel = [&](float place, int most) { return static_cast<int>(std::clamp(place / unit, 0.0f, float(most))); };
				const int left = pixel(t.low[0] - bounds.west, width), right = pixel(t.high[0] - bounds.west + unit, width);
				const int top = pixel(bounds.north - t.high[1], height), bottom = pixel(bounds.north - t.low[1] + unit, height);
				// A balloon high over the roofs or the water is not on the map.
				const int column = pixel((t.low[0] + t.high[0]) / 2 - bounds.west, width - 1);
				const int row = pixel(bounds.north - (t.low[1] + t.high[1]) / 2, height - 1);
				const float below = heights[row * width + column];
				if (!t.is_area && t.low[2] > (below > NOTHING ? below : bounds.level) + 1200)
					continue;
				const int across = right - left, down = bottom - top;
				if (across <= 0 || down <= 0)
					continue;
				found.assign(across * down, UNKNOWN);
				const auto look = [&](int x, int y) {
					float& height_there = found[y * across + x];
					if (height_there != UNKNOWN)
						return height_there;
					// Both ends of the line in the space of the thing.
					Vector from, to;
					const float east = bounds.west + (left + x + 0.5f) * unit - t.place[0];
					const float north = bounds.north - (top + y + 0.5f) * unit - t.place[1];
					for (int k = 0; k < 3; k++)
					{
						const float flat = east * t.axes[k][0] + north * t.axes[k][1];
						from[k] = flat + (SKY - t.place[2]) * t.axes[k][2];
						to[k] = flat + (DEPTH - t.place[2]) * t.axes[k][2];
					}
					const float part = solid.First(from, to, left_to_look_at);
					return height_there = part <= 1 ? SKY + (DEPTH - SKY) * part : NOTHING;
				};
				// Most of the world is flat between the corners of a small square, which saves most of the lines.
				constexpr int side = 4;
				for (int y = 0; y < down; y += side)
				{
					for (int x = 0; x < across; x += side)
					{
						if (left_to_look_at <= 0)
							return {};
						const int last_x = std::min(x + side, across - 1), last_y = std::min(y + side, down - 1);
						const float a = look(x, y), b = look(last_x, y), c = look(x, last_y), d = look(last_x, last_y);
						const auto between = [&](int at_x, int at_y) {
							const float upper = a + (b - a) * (at_x - x) / std::max(1, last_x - x);
							const float lower = c + (d - c) * (at_x - x) / std::max(1, last_x - x);
							return upper + (lower - upper) * (at_y - y) / std::max(1, last_y - y);
						};
						const int middle_x = (x + last_x) / 2, middle_y = (y + last_y) / 2;
						const bool flat = std::abs(between(middle_x, middle_y) - look(middle_x, middle_y)) < unit / 2;
						for (int at_y = y; at_y < std::min(y + side, down); at_y++)
						{
							for (int at_x = x; at_x < std::min(x + side, across); at_x++)
							{
								float& height_there = heights[(top + at_y) * width + left + at_x];
								height_there = std::max(height_there, flat ? between(at_x, at_y) : look(at_x, at_y));
							}
						}
					}
				}
			}
			return heights;
		}

		/// Marks what is far above everything else and larger than any roof: the mountains and walls around the area, where nobody goes.
		std::vector<bool> FindScenery(const std::vector<float>& heights, int width, float above)
		{
			std::vector<bool> scenery(heights.size()), seen(heights.size());
			std::vector<u32> group;
			for (u32 start = 0; start < heights.size(); start++)
			{
				if (seen[start] || heights[start] < above)
					continue;
				group.assign(1, start);
				seen[start] = true;
				for (size_t i = 0; i < group.size(); i++)
				{
					const u32 at = group[i], x = at % width;
					const auto look = [&](u32 next) {
						if (!seen[next] && heights[next] >= above)
						{
							seen[next] = true;
							group.push_back(next);
						}
					};
					if (x > 0)
						look(at - 1);
					if (x + 1 < u32(width))
						look(at + 1);
					if (at >= u32(width))
						look(at - width);
					if (at + width < heights.size())
						look(at + width);
				}
				if (group.size() > heights.size() / 150)
				{
					for (const u32 at : group)
						scenery[at] = true;
				}
			}
			return scenery;
		}

		/// The place of the map in the world, for the page: its upper left corner, how much a pixel is there, and its size in pixels.
		struct MapPlace
		{
			float west, north, unit, width, height;
		};

		/// Draws the world from above like a blueprint: the higher, the lighter, with ink where it drops. Where there is nothing solid,
		/// such as on deep water, the page shows through.
		template <const Program& p>
		bool DrawMap(Bytes data, const Publish& publish)
		{
			Reader r{data};
			const Bounds marked = r.Next<Bounds>();
			std::vector<Solid> solids;
			Bounds bounds = {32000, -32000, 32000, -32000};
			while (r.good && r.at < data.size())
			{
				Solid solid;
				if (!solid.Unpack(r, p.tables + WORLD_BEHIND))
					return false;
				const Thing& t = solid.thing;
				if (t.is_area)
				{
					bounds.west = std::min(bounds.west, t.low[0]);
					bounds.east = std::max(bounds.east, t.high[0]);
					bounds.south = std::min(bounds.south, t.low[1]);
					bounds.north = std::max(bounds.north, t.high[1]);
				}
				// Small things are not for a map, and could be something that the player has to find.
				else if (std::max(t.high[0] - t.low[0], t.high[1] - t.low[1]) < 500)
					continue;
				solids.push_back(std::move(solid));
			}
			// An area can have far mountains, where nobody goes.
			constexpr float around = 6000;
			bounds = {std::max(bounds.west, marked.west - around), std::min(bounds.east, marked.east + around),
				std::max(bounds.south, marked.south - around), std::min(bounds.north, marked.north + around), marked.level};
			const float wide = bounds.east - bounds.west, high = bounds.north - bounds.south;
			if (!(wide > 1000 && high > 1000))
				return false;
			constexpr float most = 2400000; // pixels, of four bytes each
			const float unit = std::sqrt(wide * high / most);
			const int width = static_cast<int>(wide / unit), height = static_cast<int>(high / unit);
			const std::vector<float> heights = Heights(solids, bounds, width, height, unit);

			std::vector<float> sorted;
			for (size_t i = 0; i < heights.size(); i += 7)
			{
				if (heights[i] > NOTHING)
					sorted.push_back(heights[i]);
			}
			if (sorted.size() < 1000)
				return false;
			std::ranges::sort(sorted);
			const float low = sorted[sorted.size() / 20];
			const std::vector<bool> scenery = FindScenery(heights, width, bounds.level + 2500);
			sorted.clear();
			for (size_t i = 0; i < heights.size(); i += 7)
			{
				if (heights[i] > NOTHING && !scenery[i])
					sorted.push_back(heights[i]);
			}
			if (sorted.empty())
				return false;
			std::ranges::sort(sorted);
			const float top = std::max(low + 1, sorted[sorted.size() * 97 / 100]);

			constexpr int tones = 7;
			using Colour = std::array<float, 3>;
			constexpr Colour ground = {33, 82, 138}, roof = {176, 211, 238}, wall = {24, 56, 101}, ink = {5, 16, 40};
			std::vector<u32> image(width * height);
			for (int y = 0; y < height; y++)
			{
				for (int x = 0; x < width; x++)
				{
					const int at = y * width + x;
					const float here = heights[at];
					const float west = heights[at - (x > 0)], east = heights[at + (x + 1 < width)];
					const float north = heights[at - (y > 0) * width], south = heights[at + (y + 1 < height) * width];
					Colour colour = ink;
					if (here > NOTHING)
					{
						const float tone = std::floor(std::clamp((here - low) / (top - low), 0.0f, 0.999f) * tones) / (tones - 1);
						// The light comes from the north-west. A steep drop is no slope.
						const float slope = ((here - west) + (here - north) - (here - east) - (here - south)) / 2 / unit;
						const float light = std::abs(slope) < 4 ? 1 + 0.16f * std::clamp(slope, -1.0f, 1.0f) : 1;
						for (int i = 0; i < 3; i++)
							colour[i] = (scenery[at] ? wall[i] : ground[i] + (roof[i] - ground[i]) * tone) * light;
					}
					float drop = 0;
					for (const float other : {west, east, north, south})
						drop = std::max(drop, std::abs(here - other));
					const float line = std::clamp((drop - 5 * unit) / (8 * unit), 0.0f, 1.0f);
					u32 pixel = here > NOTHING ? 255 : static_cast<u32>(line * 255);
					for (int i = 0; i < 3; i++)
						pixel = pixel << 8 | static_cast<u32>(std::clamp(colour[i] + (ink[i] - colour[i]) * line, 0.0f, 255.0f));
					image[at] = pixel;
				}
			}
			const std::vector<MapPlace> place = {{bounds.west, bounds.north, unit, float(width), float(height)}};
			return PublishNumbers(publish, "place", place) && publish("map", width, height, -1, image);
		}

		template <const Program& p>
		constexpr Drawing MAP = {GatherMap<p>, DrawMap<p>};

		constexpr Texture Drawn(const char* name, const Drawing& drawing)
		{
			return {name, 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &drawing};
		}

		// The page asks for the first again in each area, and for the last when somebody else is played.
		template <const Program& p>
		constexpr Texture SLY_3_TEXTURES[] = {Drawn("map", MAP<p>), Drawn("letters", ART<p>), Drawn("sign", SIGN<p>)};

		template <const Program& p>
		constexpr Panel SLY = {
			.read = ReadSly3<p>,
			.memory = SLY_3_TEXTURES<p>,
			.disc = PublishIcons,
			.switches = Sly3Switches<p>,
		};
	} // namespace

	constexpr Panel Sly3Panel = SLY<US>;
	constexpr Panel Sly3EuropePanel = SLY<EUROPE>;
} // namespace GamePanels

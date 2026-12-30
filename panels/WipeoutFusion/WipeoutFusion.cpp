// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// WipEout Fusion, the US disc. The ships, the race and what the game's own display shows are at fixed addresses. The course
// is where one pointer leads to: the whole surface on which the ships fly, as triangles, and what lies on it.

#include "GamePanels/WipeoutFusionFrame.h"
#include "panels/WipeoutFusion/Layout.h"
#include "GamePanels/ModelPicture.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <numbers>
#include <optional>

namespace GamePanels
{
	namespace
	{
		// ---- The ships and the race ----

		// The first ship is the player's. A ship has its place in the race here, and its flight in an object of its own inside.
		constexpr u32 SHIPS = 0x2dbd20, SHIP_SIZE = 0xe90;
		constexpr u32 FLIGHT = 0x40, SPEED = 0x2d4, SHIELD = 0x3ec, TOP_SPEED = 0x770, FULL_SHIELD = 0x81c;
		constexpr u32 WEAPON = 0xce4, FLIGHT_POINTER = 0xd80, WHO = 0xda0, STATE = 0xda4, LAP = 0xda8, LAP_BEGAN = 0xdb0;
		constexpr u32 LAST_LAP = 0xdb4, BEST_LAP = 0xdb8, LAP_LESS = 0xdc0, PAUSED_AT = 0xdc4, LAP_TIMES = 0xdc8, RANK = 0xde8;
		constexpr u32 ROUNDS = 0xdf8;
		constexpr u32 RACING = 2, NOT_COUNTED = 0x20, WITHOUT_SHIELD = 0x2000; // in STATE

		constexpr u32 RACE = 0x3624c8; // bytes: the place, the course there, and from the sixth on the ships and the laps
		constexpr u32 PLACES = 8, COURSES = 6;
		constexpr u8 NO_LAPS = 0xff;
		constexpr u32 ELIMINATED = 0xf8; // in RACE: for each pilot a bit for each ship that this one has destroyed
		constexpr u32 EVENT = 0x3a4f58, SCREENS = 0x284a94, CLOCK = 0x28349c, PAUSED = 0x2834b4;
		constexpr u32 SHOWN_RANK = 0x282f40; // the one on the display, which the game renews twice a second

		constexpr u32 WEAPONS = 28; // in the game's list, the last one without a name

		// Zone counts in frames within a level.
		constexpr u32 ZONE_LEVEL = 0x3a4f54, ZONE_TIME = 0x3882f0, ZONE_FRAMES = 0x3a4f50, ZONE_SCORE = 0x282f38;
		constexpr u32 ZONE_FACTORS = 0x388468, ZONE_FACTOR = 0x388478;

		// In milliseconds for each course, and in seconds the times for the medals, the slowest first.
		constexpr u32 RECORDS = 0x393b70, RECORD_PLACE = 0x4b0, RECORD_COURSE = 0xc8, NEW_RECORD = 0x388728;
		constexpr u32 EVENTS = 0x399a68, EVENT_SIZE = 0xe0, MEDALS = 0x4c;

		// The challenges are in the same list, after the courses, in groups of six. The game has a bit for each one in which there was
		// gold, silver or bronze.
		constexpr u32 CHALLENGE = 0x3a4f54, CHALLENGE_GROUP = 0x3a4f50, FIRST_CHALLENGE = 120, CHALLENGES = 48, CHALLENGES_WON = 0x3a5890;
		constexpr u32 CHALLENGE_CLOCK = 0x284c04; // instead of the lap's, where the time is for all of the challenge

		/// The conditions under which the game draws its display, and that one player has all of the screen. The game's list of
		/// views has the camera's kind: from the start line, in the music player and after the race there is no display.
		bool HasDisplay(const Memory& m)
		{
			constexpr s8 to_the_grid = 5, music = 6, after_the_race = 10;
			const u32 view = m.Object(0x285478);
			if (!view || m.Read(view + 0x1dc) != SHIPS || m.Read(view + 0x120) || m.Read(view + 0x1f0) || m.Read(SCREENS) > 1)
				return false;
			const s8 camera = m.Read<s8>(view + 0x1c0);
			return !m.Read(0x29ab28) && !m.Read(0x29ab34) && m.Read(0x2848a8) && camera != to_the_grid && camera != music &&
			       camera != after_the_race;
		}

		/// Which of the 16 pilots flies a ship: two for each of the teams, in the game's order.
		s32 PilotOf(const Memory& m, u32 ship) { return m.Read(ship + WHO) >> 2 & 15; }

		/// The game's kinds of challenges, in its order.
		constexpr WipeoutAim AIMS[] = {WipeoutAim::Place, WipeoutAim::LapTime, WipeoutAim::Ships, WipeoutAim::Win, WipeoutAim::Laps, WipeoutAim::Time};

		/// What the game writes on its display that it takes to win the next medal in a challenge.
		void ReadAim(const Memory& m, Frame& f)
		{
			WipeoutFusionFrame panel{f};
			const u32 challenge = m.Read(CHALLENGE_GROUP) * 6 + m.Read(CHALLENGE), event = EVENTS + (FIRST_CHALLENGE + challenge) * EVENT_SIZE;
			if (challenge >= CHALLENGES || m.Read(event) >= std::size(AIMS))
				return;
			const WipeoutAim aim = AIMS[m.Read(event)];
			const auto won = [&](u32 medal) { return (m.Read<u64>(CHALLENGES_WON + medal * 8) >> challenge & 1) != 0; };
			panel.aim() = static_cast<s32>(aim);
			panel.medal() = won(2) ? 1 : 0;
			if (aim == WipeoutAim::Win || won(0) || won(1))
				panel.medal() = 2;
			const u32 count = std::min(m.Read(event + MEDALS + panel.medal() * 4), 3599u);
			panel.aimCount() = aim == WipeoutAim::LapTime || aim == WipeoutAim::Time ? count * 1000 : count;
			panel.eliminated() = std::popcount(m.Read(RACE + ELIMINATED + panel.pilot() * 4));
		}

		s32 LapTimeOr(s32 ms) { return ms > 0 && ms < 36000000 ? ms : NO_TIME; }

		// ---- The course ----

		constexpr u32 SECTION_SIZE = 0x6a0, POINT_SIZE = 16, FACE_SIZE = 32, SURFACE_SIZE = 16;
		constexpr u32 MOST_SECTIONS = 500, MOST_SURFACES = 31, MOST_POINTS = 32768, MOST_FACES = 40000, MOST_PADS = 1000;

		struct Course
		{
			u32 sections, section_count, surfaces, points, point_count, faces, face_count;
		};

		bool Fits(u32 address, u32 count, u32 size) { return address && u64(count) * size <= MEMORY_SIZE - address; }

		std::optional<Course> FindCourse(const Memory& m)
		{
			const u32 course = m.Object(0x282e70);
			if (!course)
				return std::nullopt;
			const Course c = {m.Object(course + 0xc), m.Read(course), m.Read(course + 0x10), m.Object(course + 0x2c),
				m.Read(course + 0x28), m.Object(course + 0x40), m.Read(course + 0x3c)};
			if (!c.section_count || c.section_count > MOST_SECTIONS || !c.surfaces || c.surfaces > MOST_SURFACES || c.point_count < 3 ||
				c.point_count > MOST_POINTS || !c.face_count || c.face_count > MOST_FACES || !Fits(c.sections, c.section_count, SECTION_SIZE) ||
				!Fits(c.points, c.point_count, POINT_SIZE) || !Fits(c.faces, c.face_count, FACE_SIZE))
				return std::nullopt;
			return c;
		}

		// The page shows one course and one pilot at a time, so these make the Scene.
		constexpr s32 SceneOf(u32 place, u32 course, s32 pilot) { return 1 + pilot * PLACES * COURSES + place * COURSES + course; }

		// ---- What the page shows ----

		bool ReadWipeoutFusion(const Memory& m, Frame& f)
		{
			WipeoutFusionFrame panel{f};
			if (!HasDisplay(m) || !FindCourse(m))
				return false;
			const u32 place = m.Read<u8>(RACE), course = m.Read<u8>(RACE + 1), ships = m.Read<u8>(RACE + 5);
			const u8 laps = m.Read<u8>(RACE + 6);
			if (place >= PLACES || course >= COURSES || !ships || ships > WipeoutFusionFrame::SHIPS)
				return false;
			const s32 event = m.Read<s32>(EVENT);
			const bool zone = event == static_cast<s32>(WipeoutEvent::Zone), trial = event == static_cast<s32>(WipeoutEvent::TimeTrial);

			const float speed = m.Read<float>(SHIPS + SPEED), top_speed = m.Read<float>(SHIPS + TOP_SPEED);
			const float shield = m.Read<float>(SHIPS + SHIELD), full = m.Read<float>(SHIPS + FULL_SHIELD);
			if (!(std::abs(speed) < 10000 && top_speed > 1 && top_speed < 10000 && shield < 1000 && shield > -1000 && full >= 1 && full < 1000))
				return false;
			// As the game writes them: without what is after the point.
			panel.speed() = static_cast<s32>(std::max(speed, 0.0f));
			panel.dialEnd() = std::lround(top_speed * WIPEOUT_GAUGE / 93);
			panel.health() = static_cast<s32>(std::max(shield, 0.0f));
			panel.capacity() = std::lround(full);
			const u32 weapon = m.Read(SHIPS + WEAPON);
			if (weapon < WEAPONS)
			{
				panel.held() = weapon + 1;
				panel.clip() = std::clamp(m.Read<s32>(SHIPS + ROUNDS), 0, 99);
			}
			panel.halted() = m.Read(PAUSED) != 0;

			panel.event() = event;
			panel.pilot() = PilotOf(m, SHIPS);
			panel.scene() = SceneOf(place, course, panel.pilot());
			// As the game counts them for its display.
			for (u32 i = 0; i < ships; i++)
			{
				const u32 state = m.Read(SHIPS + i * SHIP_SIZE + STATE);
				panel.cars() += state & RACING && (event == static_cast<s32>(WipeoutEvent::Challenge) || !(state & NOT_COUNTED));
			}
			panel.rank() = m.Read<s32>(SHOWN_RANK);
			if (panel.rank() < 1 || panel.rank() > static_cast<s32>(ships))
				panel.rank() = std::clamp(m.Read<s32>(SHIPS + RANK), 1, static_cast<s32>(ships));
			panel.lap() = m.Read<u8>(SHIPS + LAP);
			panel.laps() = laps == NO_LAPS ? 0 : laps;
			if (event == static_cast<s32>(WipeoutEvent::Challenge))
				ReadAim(m, f);
			const auto aim = static_cast<WipeoutAim>(panel.aim());
			const bool timed = aim == WipeoutAim::LapTime || aim == WipeoutAim::Time, ranked = ships > 1 && !timed && aim != WipeoutAim::Ships;
			panel.shown() = (ranked ? SHOWS_RANK : 0) | (panel.laps() && !timed ? SHOWS_LAP : 0) | (zone ? 0 : SHOWS_CLOCK | SHOWS_BEST);
			const s32 now = m.Read<s32>(panel.halted() ? SHIPS + PAUSED_AT : CLOCK);
			if (aim == WipeoutAim::Time)
				panel.lapTime() = std::clamp(m.Read<s32>(CHALLENGE_CLOCK), 0, 35999999);
			else if (panel.lap() > 0)
				panel.lapTime() = std::clamp(now - m.Read<s32>(SHIPS + LAP_BEGAN) - m.Read<s32>(SHIPS + LAP_LESS), 0, 35999999);
			panel.lastLap() = LapTimeOr(m.Read<s32>(SHIPS + LAST_LAP));
			panel.bestLap() = LapTimeOr(m.Read<s32>(SHIPS + BEST_LAP));
			for (u32 i = 0; i < WipeoutFusionFrame::LAP_TIMES; i++)
				panel.lapTimes(i) = s32(i) + 1 < panel.lap() ? LapTimeOr(m.Read<s32>(SHIPS + LAP_TIMES + i * 4)) : NO_TIME;
			if (trial)
			{
				const s32 record = m.Read<s32>(RECORDS + place * RECORD_PLACE + course * RECORD_COURSE), renewed = m.Read<s32>(NEW_RECORD);
				panel.lapRecord() = LapTimeOr(u32(renewed) < u32(record) ? renewed : record);
				const u32 medals = EVENTS + (place * COURSES + course) * EVENT_SIZE + MEDALS;
				const auto time = [&](u32 i) { return static_cast<s32>(std::min(m.Read(medals + i * 4), 3599u)) * 1000; };
				panel.bronzeTime() = time(0);
				panel.silverTime() = time(1);
				panel.goldTime() = time(2);
			}
			if (zone)
			{
				panel.level() = std::clamp(m.Read<s32>(ZONE_LEVEL), 0, 999);
				panel.score() = std::clamp(m.Read<s32>(ZONE_SCORE), 0, 999999999);
				panel.factor() = std::clamp(m.Read<s32>(ZONE_FACTORS + (m.Read(ZONE_FACTOR) & 3) * 4), 0, 99);
				panel.timeLeft() = std::clamp(m.Read<s32>(ZONE_TIME) - 16 * std::clamp(m.Read<s32>(ZONE_FRAMES), 0, 100000), 0, 999999) / 10;
			}

			for (u32 i = 0; i < ships; i++)
			{
				const u32 ship = SHIPS + i * SHIP_SIZE;
				const float x = m.Read<float>(ship + 0x30), z = m.Read<float>(ship + 0x38);
				const bool there = m.Read(ship + FLIGHT_POINTER) == ship + FLIGHT && std::abs(x) < 100000 && std::abs(z) < 100000;
				if (!there && !i)
					return false;
				if (!there)
					continue;
				const u32 at = panel.nearby()++;
				panel.shipEast(at) = std::lround(x * 10);
				panel.shipNorth(at) = std::lround(z * 10);
				const u32 state = m.Read(ship + STATE);
				// A ship without a shield slows down and burns, and is out of the race some seconds later.
				const bool out = !(state & RACING) || state & WITHOUT_SHIELD;
				panel.setShipRank(at, std::clamp(m.Read<s32>(ship + RANK), 0, 99));
				panel.setShipPilot(at, PilotOf(m, ship));
				panel.setShipOut(at, out);
			}
			panel.east() = panel.shipEast(0);
			panel.north() = panel.shipNorth(0);
			const float ahead_x = m.Read<float>(SHIPS + 0x20), ahead_z = m.Read<float>(SHIPS + 0x28);
			if (!(std::abs(ahead_x) <= 2 && std::abs(ahead_z) <= 2))
				return false;
			panel.facing() = (std::lround(std::atan2(ahead_x, ahead_z) * 180 / std::numbers::pi_v<float>) + 360) % 360;
			return true;
		}

		// ---- The map ----

		/// What the game keeps for each kind of surface, by the name that it has in the course's file.
		enum SurfaceKind : u8
		{
			WALL = 5,
			START = 7,
			PIT_LANE = 8,
			PIT_LANE_CHARGE = 9,
			INVISIBLE = 10,
			BARRIER = 12,
			LOOSE_LIGHT = 13,
			LOOSE = 14,
			LAVA = 15,
		};

		struct Pad
		{
			float x, y, z, ahead_x, ahead_z;
			u32 weapon; // or else it makes the ship faster
		};

		struct CourseHead
		{
			u32 points, faces, pads;
			std::array<u8, MOST_SURFACES + 1> kinds;
		};

		using Corner = std::array<float, 4>;
		using Face = std::array<u16, FACE_SIZE / 2>; // three corners and the surface, then what the map does not need

		template <typename T>
		void Append(Buffer& data, const T& value)
		{
			const u8* bytes = reinterpret_cast<const u8*>(&value);
			data.insert(data.end(), bytes, bytes + sizeof(value));
		}

		/// Copies the lists of points and faces as they are, as the game waits for this. DrawCourse has the time to look at each.
		bool GatherCourse(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const std::optional<Course> c = FindCourse(m);
			if (!c)
				return false;
			CourseHead head{c->point_count, c->face_count, 0, {}};
			for (u32 i = 0; i < c->surfaces; i++)
				head.kinds[i] = m.Read<u8>(0x35474c + i * SURFACE_SIZE);
			std::vector<Pad> pads;
			for (u32 i = 0; i < c->section_count; i++)
			{
				// How many of them there are in a section, and where the list of its objects is.
				const u32 section = c->sections + i * SECTION_SIZE;
				for (const u32 weapon : {0u, 1u})
				{
					const u32 list = m.Object(section + 0x128 + weapon * 4), count = std::min(m.Read(section + 0xf8 + weapon * 4), 64u);
					for (u32 k = 0; list && k < count && pads.size() < MOST_PADS; k++)
					{
						const u32 pad = m.Object(list + k * 4);
						if (pad)
							pads.push_back({m.Read<float>(pad + 0x30), m.Read<float>(pad + 0x34), m.Read<float>(pad + 0x38),
								m.Read<float>(pad + 0x20), m.Read<float>(pad + 0x28), weapon});
					}
				}
			}
			head.pads = static_cast<u32>(pads.size());
			data.clear();
			data.reserve(sizeof(head) + head.points * sizeof(Corner) + head.faces * sizeof(Face) + head.pads * sizeof(Pad));
			Append(data, head);
			const Bytes points = memory.subspan(c->points, head.points * sizeof(Corner));
			const Bytes faces = memory.subspan(c->faces, head.faces * sizeof(Face));
			data.insert(data.end(), points.begin(), points.end());
			data.insert(data.end(), faces.begin(), faces.end());
			for (const Pad& pad : pads)
				Append(data, pad);
			return true;
		}

		/// Where the picture of the course lies in the world: its upper left corner, how much a pixel is, and its size in pixels.
		struct MapPlace
		{
			float west, north, unit, width, height;
		};

		/// Draws the course from above: the higher, the lighter, with a bright line around it, also where one part goes over another.
		bool DrawCourse(Bytes data, const Publish& publish)
		{
			CourseHead head;
			if (data.size() < sizeof(head))
				return false;
			std::memcpy(&head, data.data(), sizeof(head));
			if (head.points > MOST_POINTS || head.faces > MOST_FACES || head.pads > MOST_PADS ||
				data.size() != sizeof(head) + head.points * sizeof(Corner) + head.faces * sizeof(Face) + head.pads * sizeof(Pad))
				return false;
			std::vector<Corner> corners(head.points);
			std::vector<Face> faces(head.faces);
			std::vector<Pad> pads(head.pads);
			const u8* from = data.data() + sizeof(head);
			std::memcpy(corners.data(), from, corners.size() * sizeof(Corner));
			from += corners.size() * sizeof(Corner);
			std::memcpy(faces.data(), from, faces.size() * sizeof(Face));
			from += faces.size() * sizeof(Face);
			if (!pads.empty())
				std::memcpy(pads.data(), from, pads.size() * sizeof(Pad));

			float west = 1e6f, east = -1e6f, south = 1e6f, north = -1e6f, low = 1e6f, high = -1e6f;
			std::erase_if(faces, [&](const Face& face) {
				const u8 kind = head.kinds[std::min<u32>(face[3], MOST_SURFACES)];
				if (face[3] >= MOST_SURFACES || kind == INVISIBLE || kind == LAVA)
					return true;
				for (int i = 0; i < 3; i++)
				{
					if (face[i] >= corners.size())
						return true;
					for (int k = 0; k < 3; k++)
					{
						if (!(std::abs(corners[face[i]][k]) < 50000))
							return true;
					}
				}
				for (int i = 0; i < 3; i++)
				{
					const Corner& c = corners[face[i]];
					west = std::min(west, c[0]);
					east = std::max(east, c[0]);
					south = std::min(south, c[2]);
					north = std::max(north, c[2]);
					low = std::min(low, c[1]);
					high = std::max(high, c[1]);
				}
				return false;
			});
			if (!(east - west > 100 && north - south > 100))
				return false;
			constexpr float most = 2400000; // pixels, of four bytes each
			constexpr int edge = 8;
			const float unit = std::sqrt((east - west) * (north - south) / most);
			const int width = static_cast<int>((east - west) / unit) + 2 * edge, height = static_cast<int>((north - south) / unit) + 2 * edge;
			west -= edge * unit;
			north += edge * unit;

			constexpr float nothing = -1e9f;
			std::vector<float> heights(width * height, nothing);
			std::vector<u8> kinds(heights.size());
			s64 left_to_look_at = 100000000;
			for (const Face& face : faces)
			{
				float x[3], y[3], h[3];
				for (int i = 0; i < 3; i++)
				{
					const Corner& c = corners[face[i]];
					x[i] = (c[0] - west) / unit;
					y[i] = (north - c[2]) / unit;
					h[i] = c[1];
				}
				left_to_look_at -= Fill(x, y, width, height, [&](int px, int py, float a, float b, float c) {
					const float here = h[0] * a + h[1] * b + h[2] * c;
					float& above = heights[py * width + px];
					if (here > above)
					{
						above = here;
						kinds[py * width + px] = head.kinds[face[3]];
					}
				});
				if (left_to_look_at < 0)
					return false;
			}

			using Tone = std::array<float, 3>;
			// The pads have the colours that they have in the game.
			constexpr Tone deep = {34, 52, 80}, light = {128, 152, 180}, wall = {18, 32, 56}, loose = {104, 88, 72}, pit = {206, 146, 30};
			constexpr u32 line = 0xffdcecfa, boost = 0xff2c7dff, weapon = 0xff19ff9c;
			std::vector<u32> image(heights.size());
			const auto mix = [](const Tone& a, const Tone& b, float part) {
				Tone tone;
				for (int i = 0; i < 3; i++)
					tone[i] = a[i] + (b[i] - a[i]) * part;
				return tone;
			};
			for (int y = 0; y < height; y++)
			{
				for (int x = 0; x < width; x++)
				{
					const int at = y * width + x;
					if (heights[at] == nothing)
						continue;
					Tone tone = mix(deep, light, (heights[at] - low) / std::max(high - low, 1.0f));
					switch (kinds[at])
					{
						case WALL:
						case BARRIER:
							tone = mix(tone, wall, 0.45f);
							break;
						case PIT_LANE:
						case PIT_LANE_CHARGE:
							tone = mix(tone, pit, 0.75f);
							break;
						case LOOSE:
						case LOOSE_LIGHT:
							tone = mix(tone, loose, 0.45f);
							break;
						case START:
							tone = {244, 248, 252};
							break;
					}
					image[at] = 0xff000000 | static_cast<u32>(tone[0]) << 16 | static_cast<u32>(tone[1]) << 8 | static_cast<u32>(tone[2]);
				}
			}
			// A pad has at least a size at which it shows on the whole course.
			for (const Pad& pad : pads)
			{
				if (!(std::abs(pad.ahead_x) <= 2 && std::abs(pad.ahead_z) <= 2))
					continue;
				const float x = (pad.x - west) / unit, y = (north - pad.z) / unit;
				const float across = std::max(9 / unit, 4.0f), along = std::max((pad.weapon ? 9 : 12) / unit, 4.0f);
				const float ax = pad.ahead_x * along, ay = -pad.ahead_z * along, bx = pad.ahead_z * across, by = pad.ahead_x * across;
				const float xs[2][3] = {{x - ax - bx, x + ax - bx, x + ax + bx}, {x - ax - bx, x + ax + bx, x - ax + bx}};
				const float ys[2][3] = {{y - ay - by, y + ay - by, y + ay + by}, {y - ay - by, y + ay + by, y - ay + by}};
				for (int i = 0; i < 2; i++)
				{
					Fill(xs[i], ys[i], width, height, [&](int px, int py, float, float, float) {
						// Not over a part of the course that is above it.
						const int at = py * width + px;
						if (heights[at] != nothing && heights[at] < pad.y + 25)
							image[at] = pad.weapon ? weapon : boost;
					});
				}
			}
			// The line is where there is nothing beside it, or something much lower.
			const float step = 14 + 4 * unit;
			std::vector<int> outline;
			for (int y = 1; y < height - 1; y++)
			{
				for (int x = 1; x < width - 1; x++)
				{
					const int at = y * width + x;
					if (heights[at] == nothing)
						continue;
					for (const int other : {at - 1, at + 1, at - width, at + width})
					{
						if (heights[at] - heights[other] > step)
						{
							outline.push_back(at);
							break;
						}
					}
				}
			}
			for (const int at : outline)
			{
				for (const int other : {at, at - 1, at + 1, at - width, at + width})
					image[other] = line;
			}
			const std::vector<MapPlace> place = {{west, north, unit, float(width), float(height)}};
			return PublishNumbers(publish, "place", place) && publish("course", width, height, -1, image);
		}

		// ---- The shapes of the game's display ----

		// The game draws its display from flat shapes: a strip or a fan of points, with the pieces of a shape one after the other.
		// The display's file ends with the shapes of the two gauges and the disc behind the weapon's icon, which has a pointer that the
		// panel leaves alone. So the gauges are found from there, also while the panel has taken them off the game's screen.
		constexpr u32 DISC_SHAPE = 0x285278, GAUGE_SIZE = 0x1000, WEAPON_SHAPES = 0x358cb8;
		constexpr u8 WEAPON_PIECES[WEAPONS] = {3, 4, 3, 4, 5, 1, 2, 7, 3, 5, 5, 8, 1, 2, 3, 3, 6, 2, 6, 3, 0, 5, 3, 3, 4, 4, 1, 0};
		constexpr u32 MOST_SHAPE_POINTS = 256;
		constexpr u32 GAUGE_POINTS = 2 * WIPEOUT_GAUGE;

		/// A corner of a piece as it goes around it, or for the two gauges one end of a line across: there one end follows the other.
		struct ShapePoint
		{
			float shape, piece, x, y;
		};

		/// Where the shape of the gauge for the speed is, with that for the shield after it, or 0.
		u32 FindGauges(const Memory& m)
		{
			const u32 disc = m.Object(DISC_SHAPE + 4), gauges = disc > 2 * GAUGE_SIZE ? disc - 2 * GAUGE_SIZE : 0;
			for (const u32 gauge : {gauges, gauges + GAUGE_SIZE})
			{
				if (!gauges || m.Read(gauge) != GAUGE_SIZE - 0x10 || m.Read(gauge + 4) != GAUGE_POINTS)
					return 0;
			}
			return gauges;
		}

		bool GatherPiece(const Memory& m, u32 piece, float shape, float number, Buffer& data)
		{
			const u32 count = m.Read(piece + 4), points = m.Object(piece + 0x10);
			const bool fan = m.Read(piece + 0xc) == 1, gauge = shape < WIPEOUT_ICONS;
			if (count < 3 || count > MOST_SHAPE_POINTS || !points || (gauge && count != GAUGE_POINTS))
				return false;
			for (u32 i = 0; i < count; i++)
			{
				// Around a strip it goes up on one side and back on the other.
				const u32 half = (count + 1) / 2, back = 2 * (count - 1 - i) + 1;
				const u32 at = points + 16 * (fan || gauge ? i : i < half ? 2 * i :
																			back);
				const ShapePoint p = {shape, number, m.Read<float>(at), m.Read<float>(at + 4)};
				if (!(std::abs(p.x) < 1000 && std::abs(p.y) < 1000))
					return false;
				Append(data, p);
			}
			return true;
		}

		bool GatherShapes(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			data.clear();
			if (!HasDisplay(m))
				return false;
			const u32 gauges = FindGauges(m);
			if (!gauges || !GatherPiece(m, gauges, WIPEOUT_SPEED_SHAPE, 0, data) ||
				!GatherPiece(m, gauges + GAUGE_SIZE, WIPEOUT_SHIELD_SHAPE, 0, data))
				return false;
			for (u32 i = 0; i < WEAPONS; i++)
			{
				u32 piece = m.Object(WEAPON_SHAPES + i * 8 + 4);
				for (u32 k = 0; piece && k < WEAPON_PIECES[i]; k++)
				{
					const u32 size = m.Read(piece);
					if (!GatherPiece(m, piece, WIPEOUT_ICONS + i, k, data) || size < 0x20)
						return false;
					piece += size;
				}
			}
			return true;
		}

		bool DrawShapes(Bytes data, const Publish& publish)
		{
			std::vector<ShapePoint> points(data.size() / sizeof(ShapePoint));
			if (points.empty())
				return false;
			std::memcpy(points.data(), data.data(), points.size() * sizeof(ShapePoint));
			return PublishNumbers(publish, "shapes", points);
		}

		// ---- The game's own display ----

		/// All of the display lies on the same glass, so it goes as a whole. What stays is the warning of a critical shield, which is a
		/// text of its own.
		std::vector<Switch> WipeoutSwitches(const Memory& m)
		{
			const u32 gauges = FindGauges(m), event = m.Read(EVENT), texts = m.Object(0x29d050);
			const bool known = event == u32(WipeoutEvent::Arcade) || event == u32(WipeoutEvent::League) || event == u32(WipeoutEvent::TimeTrial) ||
			                   event == u32(WipeoutEvent::Zone) || event == u32(WipeoutEvent::Challenge);
			if (!gauges || !known)
				return {};
			constexpr u32 all = 0xffffffff;
			// The page stays for a moment after a race. The results have the same letters, so without the display all of it goes with an
			// item that no page draws, which gives it back at once.
			const u32 items = Bit(Item::Speed) | Bit(Item::Rank) | Bit(Item::Lap) | Bit(Item::Times) | Bit(Item::Health) | Bit(Item::Weapon) |
			                  (HasDisplay(m) ? 0 : Bit(Item::Other));
			std::vector<Switch> words;
			words.reserve(100);
			const auto add = [&](u32 address, u32 bits, u32 hidden, u32 shown) { words.push_back({items, address, bits, hidden, shown}); };
			// The numbers of panes and of their edges. The game draws none when it is below 0.
			constexpr u32 sign = 0x80000000;
			add(0x285258, sign, sign, 0);
			add(0x2852a0, sign, sign, 0);
			// It leaves out a gauge without a shape.
			add(0x285280, all, 0, gauges);
			add(0x285268, all, 0, gauges + GAUGE_SIZE);
			// The weapon: the disc, the icons, and their names, which the first of the game's empty texts takes the place of.
			constexpr u32 empty_text = 374;
			constexpr u16 names[] = {575, 576, 567, 572, 566, 573, 574, 578, 579, 582, 584, 583, 585, 569, 570, 580, 568, 581, 571, 565, 1119, 588,
				587, 590, 589, 577, 586};
			add(DISC_SHAPE, all, 0, 1);
			for (u32 i = 0; i < WEAPONS; i++)
			{
				if (WEAPON_PIECES[i])
					add(WEAPON_SHAPES + i * 8, all, 0, WEAPON_PIECES[i]);
			}
			for (u32 i = 0; i < std::size(names); i++)
				add(0x248268 + i * 4, all, empty_text, names[i]);
			// Five fonts have only numbers. Each is a list of signs by their codes. With a later start all the numbers fall on signs that
			// the font does not have. In the first one there are none such in a row, so it gets those of the next font.
			constexpr u32 later = 0x500, zero = 0x300;
			for (u32 i = 0; i < 5; i++)
			{
				const u32 pointer = 0x282e4c + i * 4, font = m.Object(pointer), moved = i ? later : 0x1240 + later;
				if (!font)
					return {};
				const u32 own = m.Read<u16>(font + zero) == 1 ? font : font - moved;
				if (own > MEMORY_SIZE - moved - 0x1000 || m.Read<u16>(own + zero) != 1)
					return {};
				add(pointer, all, own + moved, own);
			}
			// Small numbers and times are in the font of the small letters, which has the place of each sign. The first place is empty.
			struct Sign
			{
				char sign;
				u8 place;
			};
			constexpr Sign signs[] = {{'0', 74}, {'1', 20}, {'2', 125}, {'3', 159}, {'4', 8}, {'5', 149}, {'6', 98}, {'7', 97}, {'8', 142},
				{'9', 48}, {':', 175}, {'.', 73}, {'-', 58}};
			const u32 letters = m.Object(0x285214);
			if (!letters)
				return {};
			for (const Sign& sign : signs)
				add(letters + sign.sign * 4, all, 0, sign.place);
			add(0x282f48, all, 0, 'x'); // before the factor of the zone
			// The captions: where each starts in the game's texts, and how long it is. They then start at their end.
			struct Caption
			{
				u16 number, start, length;
			};
			constexpr Caption captions[] = {
				{65, 5276, 4}, // gold
				{104, 5674, 4}, // laps
				{287, 7965, 5}, // level
				{496, 11881, 8}, // position
				{943, 19528, 12}, // eliminations
				{1087, 21976, 7}, // records
				{1088, 21984, 6}, // record
				{1089, 21991, 7}, // session
				{1090, 21999, 10}, // finish 1st
				{1106, 22182, 5}, // medal
			};
			for (const Caption& c : captions)
				add(texts + c.number * 4, all, c.start + c.length, c.start);
			// The rest of what it takes to win a challenge is printed with these formats, which nothing else has.
			add(0x282f70, all, 0, 0x3a7325); // "%s:"
			add(0x282f78, all, 0, 0x7325); // "%s"
			add(0x282f80, all, 0, 0x3030); // "00", behind the seconds
			add(0x282f88, all, 0, 0x25206425); // "%d %s"
			return FixedSwitches(m, words);
		}

		// ---- The other pictures ----

		constexpr Drawing COURSE = {GatherCourse, DrawCourse}, SHAPES = {GatherShapes, DrawShapes};

		constexpr Texture Drawn(const char* name, const Drawing& drawing)
		{
			return {name, 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &drawing};
		}

		// The page asks for the first one again with each course. The letters stay in graphics memory.
		constexpr Texture WIPEOUT_FUSION_TEXTURES[] = {
			Drawn("course", COURSE),
			Drawn("shapes", SHAPES),
			{"digits", 128, 64, 8, Layout::Local, 0x39cc00, 0x39c800, 0x793c467a, 0xafbc448a},
			{"letters", 256, 256, 8, Layout::Local, 0x3ad800, 0x3ad400, 0xd9e154e1, 0x5daa9e02},
		};

		/// The game shows the teams' emblems and the pilots' faces in its menus only, so they come from the disc.
		constexpr Extent EMBLEMS[] = {{910896, 18288, 0xb0873d4f}, {910905, 18288, 0x949cf7c4}, {910914, 18288, 0x56607175},
			{910923, 18288, 0xf3d68d56}, {910932, 18288, 0x67e692bf}, {910941, 18288, 0x0298580f}, {910950, 18288, 0x9c89e747},
			{910959, 18288, 0x4df8407b}};
		constexpr Extent FACES[] = {{910968, 67440, 0xf0bff612}, {911001, 67440, 0x12a3e390}, {911034, 67440, 0xcd67ca33},
			{911067, 67440, 0x15e411e0}, {911100, 67440, 0x64d73f2e}, {911133, 67440, 0x57786349}, {911166, 67440, 0x6c3dd9eb},
			{911199, 67440, 0x7cd17ed7}, {911232, 67440, 0x4149c284}, {911265, 67440, 0x6d39cbe5}, {911298, 67440, 0x4c9d7500},
			{911331, 67440, 0x524f227d}, {911364, 67440, 0xf958a8d1}, {911397, 67440, 0x72c98f5c}, {911430, 67440, 0xc9077345},
			{911463, 67440, 0x118ffd3f}};
		constexpr bool IsWide(u32 team) { return team == 4 || team == 6; } // these two emblems are twice as wide as the others

		bool PublishPilot(const SectorReader& read, s32 scene, const Publish& publish)
		{
			const u32 pilot = scene > 0 ? (scene - 1) / (PLACES * COURSES) : u32(std::size(FACES));
			if (pilot >= std::size(FACES))
				return false;
			const auto draw = [&](const char* name, const Extent& extent, int width, int height) {
				const u32 pixels = 0x300, palette = pixels + width * height + 0x70;
				const Buffer file = Read(read, extent);
				return !file.empty() && Decode({name, width, height, 8, Layout::Upload, 0, 0}, Bytes(file).subspan(pixels), Bytes(file).subspan(palette), publish);
			};
			const bool wide = IsWide(pilot / 2);
			return draw("emblem", EMBLEMS[pilot / 2], wide ? 256 : 128, wide ? 64 : 128) && draw("face", FACES[pilot], 256, 256);
		}
	} // namespace

	constexpr Panel WipeoutFusionPanel = {
		.read = ReadWipeoutFusion,
		.memory = WIPEOUT_FUSION_TEXTURES,
		.disc = PublishPilot,
		.switches = WipeoutSwitches,
	};
} // namespace GamePanels

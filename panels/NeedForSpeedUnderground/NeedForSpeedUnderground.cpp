// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Need for Speed: Underground, the US disc and the European one.

#include "GamePanels/NeedForSpeedUndergroundFrame.h"
#include "GamePanels/NeedForSpeed.h"

#include <cstdio>
#include <optional>

namespace GamePanels
{
	using namespace NeedForSpeed;

	namespace
	{
		constexpr u32 PLAYER = 0x500598, PLAYERS = 0x5005a8, RACE = 0x500698, CARS = 0x5003d8, DRIFTERS = 0x5006c0;
		constexpr u32 TRACK = 0x500704, PACKS = 0x503320;
		constexpr u32 MODE = 0x500418, CLOCK = 0x5043a0, FONTS = 0x502658;
		constexpr s32 NEVER = INT32_MAX; // a time that is not set
		constexpr u32 DISPLAY_KIND = 0x3ff5a0; // the functions of the display's record

		// What was chosen for the race.
		constexpr u32 SETTINGS = 0x46fac0, KIND = SETTINGS + 0x20, TIME_LIMIT = SETTINGS + 0x24, ONE_WAY = SETTINGS + 0x2c;
		constexpr u32 HAS_LAPS = SETTINGS + 0x30, KILOMETRES = SETTINGS + 0x11d, ONLINE = SETTINGS + 0x90;

		/// The game takes some kinds of races from either of two words.
		bool Either(const Memory& m, u32 a, u32 b) { return m.Read(a) != 0 || m.Read(b) != 0; }
		bool IsDrag(const Memory& m) { return Either(m, SETTINGS + 0x60, 0x500654); }
		bool IsDrift(const Memory& m) { return Either(m, SETTINGS + 0x64, 0x500650); }

		/// A run without an end, for which the game counts the laps only.
		bool IsFreeRun(const Memory& m) { return m.Read(KIND) == 1 && !m.Read(HAS_LAPS) && !m.Read(ONLINE); }

		struct Records
		{
			u32 player, car, display;
		};

		/// The records of the one player, while there is a display for him. Two of them would have half a screen each.
		std::optional<Records> FindPlayer(const Memory& m)
		{
			Records r{};
			r.player = m.Read(PLAYERS) == 1 ? m.Object(PLAYER) : 0;
			r.car = r.player ? m.Object(r.player + 4) : 0;
			r.display = r.player ? m.Object(r.player + 0x9a4) : 0;
			if (!r.car || !r.display || m.Read(r.car + 0x18) != r.player || m.Read(r.display + 0x50) != DISPLAY_KIND)
				return {};
			return r;
		}

		// How far a race is. Before these two are the films.
		constexpr u32 COUNT_DOWN = 3, ON = 4;

		/// By what the game itself goes when it works out for each frame which gauges are wanted.
		bool IsDriving(const Memory& m, const Records& r)
		{
			const u32 mode = m.Object(MODE), race = m.Object(RACE), state = race ? m.Read(race) : 0, view = m.Read(r.player + 0x60);
			constexpr u32 driving = 4;
			return mode && m.Read(mode) == driving && (state == COUNT_DOWN || state == ON) && (view == 0 || view == 6 || view == 7) &&
				   !m.Read(r.player + 0x58); // and the race is not over for him
		}

		bool ReadCar(const Memory& m, u32 car, Frame& f)
		{
			NeedForSpeedUndergroundFrame panel{f};
			const u32 model = m.Object(car + 0x20);
			const float speed = std::abs(m.Read<float>(car + 0x3d4)), revs = m.Read<float>(car + 0x3e0);
			const float red = m.Read<float>(model + 0x1f4), most = m.Read<float>(model + 0x1f8);
			const s32 gear = m.Read<s32>(car + 0x3d8);
			if (!model || !(speed < 200) || !(revs >= 0 && revs < 20000) || !(red > 0 && red <= most) || !(most <= 12000) || gear < 0 || gear > 8)
				return false;
			panel.miles() = m.Read<u8>(KILOMETRES) != 1;
			panel.speed() = static_cast<s32>(speed * (panel.miles() ? METRES_TO_MILES : METRES_TO_KILOMETRES));
			panel.gear() = gear == 0 ? 0 : gear == 1 ? NEUTRAL : gear - 1;
			panel.revs() = static_cast<s32>(revs);
			panel.redLine() = static_cast<s32>(red);
			panel.dialEnd() = static_cast<s32>(std::ceil(most / 1000)) * 1000;

			// Both in the clock's ticks. While he uses it, only the start of that is kept.
			const s32 bottle = m.Read<s32>(car + 0x3f0), since = m.Read<s32>(car + 0x3fc);
			const s64 left = s64(m.Read<s32>(car + 0x3f8)) - (since && since != NEVER ? s64(m.Read<s32>(CLOCK)) - since : 0);
			panel.nitrous() = -1;
			if (bottle > 0 && bottle != NEVER && !IsDrift(m))
				panel.nitrous() = static_cast<s32>(std::clamp<s64>(left * 1000 / bottle, 0, 1000));

			// The simulation, in its full form. Other cars have a simpler one.
			const u32 body = m.Read(car + 0x28) == 1 ? m.Object(car + 0x34) : 0, engine = body ? m.Object(body + 0x48) : 0;
			const float pressure = engine ? m.Read<float>(engine + 0xa4) : 0;
			panel.turbo() = engine && m.Read<float>(engine + 0xa8) > 0 && std::abs(pressure) <= 1.5f;
			if (panel.turbo())
				panel.boost() = std::lround(pressure * 1000);
			return true;
		}

		/// One of the cars in the race, by the game's order of them, or 0.
		u32 FindRacer(const Memory& m, u32 race, s32 index) { return m.Object(race + 0x530 + index * 4); }

		/// What has become of a car. While it is in the race this is 0.
		constexpr u32 OUTCOME = 0x10;
		constexpr s16 FINISHED = 1, OUT = 3;

		/// In how many seconds a car usually covers this many laps. The game has the time of a whole one and of each 256th.
		float UsualTime(const Memory& m, u32 course, float laps)
		{
			if (!(laps >= 0 && laps < 1000))
				return 0;
			const float whole = std::floor(laps), rest = laps - whole;
			const u32 part = static_cast<u32>(rest * 256), at = course + 4 + part * 8;
			const float speed = m.Read<float>(at);
			return whole * m.Read<float>(course) + m.Read<float>(at + 4) + (speed > 0 ? (rest - part / 256.0f) / speed : 0);
		}

		void AddRow(const Memory& m, u32 name, bool own, s32 gap, Frame& f)
		{
			NeedForSpeedUndergroundFrame panel{f};
			const u32 slot = panel.board()++;
			CopyName(m, name, f, slot);
			panel.gap(slot) = gap;
			panel.owner(slot) = own;
		}

		/// In a drift he is alone on the road, and the game has the points of all in a ring with the best one first.
		void ReadDrifters(const Memory& m, u32 own, Frame& f)
		{
			NeedForSpeedUndergroundFrame panel{f};
			panel.cars() = 0;
			for (u32 entry = m.Object(DRIFTERS); panel.board() < BOARD_ROWS && entry && entry != DRIFTERS; entry = m.Object(entry))
			{
				const float points = m.Read<float>(entry + 0x10);
				if (!(std::abs(points) < 100000000))
					return;
				const bool is_own = m.Read(entry + 8) == m.Read<u16>(own + 10);
				AddRow(m, m.Object(entry + 0x18), is_own, static_cast<s32>(points), f);
				panel.cars()++;
				if (is_own)
				{
					panel.rank() = panel.cars();
					panel.shown() |= SHOWS_RANK;
				}
			}
		}

		/// How far a car has come, in seconds as they are usual on this course. One that has finished goes on with the clock.
		float Progress(const Memory& m, u32 race, u32 racer)
		{
			const u32 course = m.Object(race + 0x574);
			if (m.Read<s16>(racer + OUTCOME) != FINISHED)
				return UsualTime(m, course, m.Read<float>(racer + 0x20));
			const s32 since = m.Read<s32>(CLOCK) - m.Read<s32>(race + 0x10) - m.Read<s32>(racer + 0x110);
			return UsualTime(m, course, m.Read<s8>(racer + 9)) + since / (TICKS * 1000.0f);
		}

		/// How far apart two cars are, in milliseconds.
		s32 Gap(const Memory& m, u32 race, u32 racer, u32 own)
		{
			if (!m.Object(race + 0x574) || m.Read<s16>(racer + OUTCOME) == OUT)
				return BOARD_NO_GAP;
			const float gap = Progress(m, race, own) - Progress(m, race, racer);
			return std::abs(gap) < 3600 ? static_cast<s32>(std::lround(gap * 1000)) : BOARD_NO_GAP;
		}

		void ReadRace(const Memory& m, const Records& r, Frame& f)
		{
			NeedForSpeedUndergroundFrame panel{f};
			const u32 race = m.Object(RACE), own = m.Object(r.car + 0x1c);
			const s32 entered = m.Read<s32>(race + 0x24), laps = m.Read<s32>(race + 0x540), lap = m.Read<s8>(own + 9);
			if (!race || !own || m.Read(own) != r.car || entered < 1 || entered > BOARD_ROWS)
				return;
			panel.cars() = entered;
			for (s32 i = 0; i < entered; i++)
			{
				if (const u32 racer = FindRacer(m, race, i); racer && m.Read<s16>(racer + OUTCOME) == OUT)
					panel.cars()--;
			}

			if (lap >= 0 && (IsFreeRun(m) || (laps > 0 && laps < 100)))
			{
				panel.shown() |= SHOWS_LAP;
				panel.lap() = std::min(lap + 1, IsFreeRun(m) ? 99 : laps);
				panel.laps() = IsFreeRun(m) ? 0 : laps;
			}

			// In a drift the points of his best lap stand where the times are in a race.
			if (IsDrift(m))
			{
				panel.shown() |= SHOWS_POINTS;
				const u32 points = m.Object(r.player + 0x9a8);
				const float best = points ? m.Read<float>(points + 0x34) : 0;
				panel.score() = std::abs(best) < 100000000 ? static_cast<s32>(best) : 0;
				ReadDrifters(m, r.car, f);
				return;
			}

			// The times of the laps, in the clock's ticks. Which of each player's records count depends on the race.
			const s32 first = m.Read<s8>(race + 0x54e), last = m.Read<s8>(race + 0x54f);
			if (first >= 0 && first <= 4 && last >= 0 && last <= 4)
			{
				const s32 start = m.Read<s32>(own + 0x24 + first * 4), best = m.Read<s32>(own + 0x60 + last * 4);
				const s32 limit = m.Read<s32>(TIME_LIMIT);
				const s32 since = start && start != NEVER ? std::max(m.Read<s32>(CLOCK) - start, 0) : 0;
				const bool counts_down = m.Read(KIND) == 2 && limit > 0 && limit != NEVER && !m.Read(ONLINE);
				panel.shown() |= SHOWS_CLOCK;
				panel.lapTime() = (counts_down ? std::max(limit - since, 0) : since) / TICKS;
				if (!IsDrag(m))
				{
					panel.shown() |= SHOWS_BEST;
					panel.bestLap() = best > 0 && best != NEVER ? best / TICKS : NO_TIME;
				}
			}

			const s32 rank = m.Read<s8>(own + 10);
			if (entered < 2 || rank < 1 || rank > entered)
				return;
			panel.shown() |= SHOWS_RANK;
			panel.rank() = rank;
			for (s32 i = 0; i < entered && !IsDrag(m); i++)
			{
				const u32 racer = FindRacer(m, race, i), car = racer ? m.Object(racer) : 0;
				if (!car)
					return;
				const u32 driver = m.Object(car + 0x14);
				AddRow(m, driver ? driver + 0x73c : 0, racer == own, Gap(m, race, racer, own), f);
			}
		}

		/// Which way a car heads, in degrees from the north. The game counts from the east, against the clock.
		s32 Heading(const Memory& m, u32 car) { return (450 - m.Read<u16>(car + 0x3b4) * 360 / 65536) % 360; }

		/// How far the small map is turned. It has on top the way his car goes, as the camera behind the car has it, and while he looks
		/// back what is behind him. While another camera is on, such as for a jump, the map stays as it was.
		s32 MapTurn(const Memory& m, const Records& r)
		{
			constexpr u32 views = 0x4d9c60, view_size = 0x60, cameras = 0x44, near_car = 1, behind_car = 17;
			const u32 view = views + m.Read<u8>(r.player + 0x18) * view_size, camera = m.Object(view + cameras);
			const u32 kind = camera && camera != view + cameras ? m.Read(camera + 8) : 0;
			const bool follows = kind == near_car || kind == behind_car, back = kind == behind_car && m.Read(camera + 0x48);
			if (!follows && m.Read(m.Object(RACE)) == ON)
				return KEEPS_TURN;
			const u32 ahead = follows ? m.Object(camera + 0x18) + 0x50 : r.car + 0x90;
			const float side = back ? -1.0f : 1.0f;
			return TurnToward(m.Read<float>(ahead) * side, m.Read<float>(ahead + 4) * side);
		}

		void ReadMap(const Memory& m, const Records& r, Frame& f)
		{
			NeedForSpeedUndergroundFrame panel{f};
			// All tracks on the disc have a map with the north on top. The game shows none in a drag.
			const u32 track = m.Object(TRACK), race = m.Object(RACE);
			if (!track || IsDrag(m) || m.Read<u16>(track + 0x6c) != m.Read(SETTINGS) || m.Read<u16>(track + 0x98))
				return;
			const float size = m.Read<float>(track + 0x94);
			const Square square{m.Read<float>(track + 0x8c), m.Read<float>(track + 0x90), size};
			const float east = m.Read<float>(r.car + 0x60), north = m.Read<float>(r.car + 0x64);
			if (!square.IsSane() || !IsPlace(east, north))
				return;
			panel.scene() = m.Read<u16>(track + 0x6c);
			panel.east() = square.East(east);
			panel.north() = square.North(north);
			panel.facing() = Heading(m, r.car);
			panel.turned() = MapTurn(m, r);

			// The course's name, behind the short one that the makers gave it.
			char name[COURSE_SIZE * 4 + 1] = {};
			u32 from = track;
			for (u32 i = 0; i < 24; i++)
			{
				if (m.Read<u8>(track + i) == '-' && m.Read<u8>(track + i + 1) == ' ')
					from = track + i + 2;
			}
			for (u32 i = 0; i < sizeof(name) - 1 && m.Read<u8>(from + i) >= 0x20 && m.Read<u8>(from + i) < 0x7f; i++)
				name[i] = static_cast<char>(m.Read<u8>(from + i));
			std::memcpy(panel.course(), name, COURSE_SIZE * 4);

			// What the game marks on its own map, which is there as soon as the race is on.
			if (m.Read(race) != ON)
				return;
			const auto mark = [&](float to_east, float to_north, RoadMark kind, u32 colour, s32 heading) {
				const s32 index = panel.nearby();
				AddMark(f, HEADING_COUNT, square, to_east, to_north, kind, colour, 0);
				if (panel.nearby() > index)
					panel.heading(index) = heading;
			};
			const u32 cars = m.Object(CARS); // the player's comes first
			const s32 last = cars ? std::clamp(m.Read<s32>(cars + 0x24), 0, 16) : 0;
			for (s32 i = cars ? std::clamp(m.Read<s32>(cars + 0x1c), 0, 16) : 0; i < last; i++)
			{
				const u32 car = m.Object(cars + 0x28 + i * 4);
				constexpr u32 blue = 0x0042ff;
				if (car && m.Read<s8>(car + 0x4d0) && m.Read(car + 0x8bc))
					mark(m.Read<float>(car + 0x60), m.Read<float>(car + 0x64), RoadMark::Rival, blue, Heading(m, car));
			}
			mark(m.Read<float>(race + 0x564), m.Read<float>(race + 0x568), RoadMark::Start, 0xffffff, -1);
			if (m.Read(ONE_WAY))
				mark(m.Read<float>(race + 0x56c), m.Read<float>(race + 0x570), RoadMark::Finish, 0xffffff, -1);
		}

		bool Read(const Memory& m, Frame& f)
		{
			const std::optional<Records> records = FindPlayer(m);
			if (!records || !IsDriving(m, *records) || !ReadCar(m, records->car, f))
				return false;
			if (m.Read(m.Object(RACE)) == ON)
				ReadRace(m, *records, f);
			ReadMap(m, *records, f);
			return true;
		}

		/// Each gauge has the bits that it shows for, which the game sets once and compares with those of the moment. It does that
		/// when the wanted bits have changed, and then for the gauges with a bit that differs from the last time. So with each
		/// switch both are made different: by a bit that no gauge has, and by the gauge's own.
		std::vector<Switch> Switches(const Memory& m)
		{
			struct Gauge
			{
				u32 items, place, high, bits;
			};
			const std::optional<Records> r = FindPlayer(m);
			if (!r)
				return {};
			constexpr u32 dial = Bit(Item::Speed);
			// The dial of a drag stays, for its light.
			const Gauge gauges[] = {
				{dial, 0x10, 0, 0x10000060}, {dial, 0x14, 0, 0x10000060}, // the turbo has a dial of its own
				{dial | (IsDrag(m) ? Bit(Item::Other) : 0), 0x20, 1, 0x40000}, // the nitrous
				{Bit(Item::Rank) | (IsDrag(m) ? Bit(Item::Times) : 0), 0x18, 0, 0x200},
				{Bit(Item::Lap) | Bit(Item::Times), 0x38, 0, 0x508},
				{Bit(Item::Rank), 0x3c, 0, 0x800000},
				{Bit(Item::Map), 0x34, 0, 1}, // only what is behind the map
			};
			constexpr u32 nobody = 0x40000000; // a bit that no gauge has and the game never sets
			std::vector<Switch> switches;
			for (const Gauge& g : gauges)
			{
				const u32 gauge = m.Object(r->display + g.place);
				if (!gauge)
					continue; // it has only those that go with the race
				const u32 word = gauge + 0x10 + g.high * 4, bits = m.Read(word);
				if ((bits != g.bits && bits != nobody) || m.Read(gauge + 0x10 + (g.high ^ 1) * 4))
					return {};
				const u32 last = r->display + g.high * 4, wanted = r->player + 0x4c0;
				switches.push_back({g.items, word, 0xffffffff, nobody, g.bits, bits == nobody, gauge + 8,
					{{{last, g.bits, ~m.Read(wanted + g.high * 4) & g.bits}, {wanted, nobody, nobody}}}});
			}
			// The map draws itself when it has found all of its pictures: with all of them there, only the panel says that it has not.
			if (const u32 map = m.Object(r->player + 0x54c); map && m.Read(map + 0xa0) == r->player)
			{
				const u32 found = m.Read(map + 0xbc);
				bool has_all = found <= 1 && (m.Object(map + 0x94) || !m.Read(ONE_WAY));
				for (const u32 picture : {0x78, 0x7c, 0x80, 0x84, 0x88})
					has_all = has_all && m.Object(map + picture);
				if (!has_all)
					return {};
				switches.push_back({Bit(Item::Map), map + 0xbc, 0xffffffff, 0, 1, found == 0, map + 0x78});
			}
			return switches;
		}

		// ---- Pictures ------------------------------------------------------------------------------------------------------

		/// The map of the track, with the course on it.
		constexpr Texture CITY = {"city", 256, 256, 4, Layout::Upload, 0, 0};
		constexpr u32 PIXELS = 256 * 256 / 2, PALETTE = 16 * 4;

		/// The game's description of a texture, by name, or 0. It is in a pack with the ones for the sky, in the list of all packs. Before
		/// a pack's table, which has a number and an address for each texture, is its size.
		u32 FindMap(const Memory& m)
		{
			char name[24];
			std::snprintf(name, sizeof(name), "TRACK%u_MAP", m.Read(SETTINGS) % 100000);
			u32 pack = m.Object(PACKS);
			for (int i = 0; i < 100 && pack && pack != PACKS; i++, pack = m.Object(pack))
			{
				const u32 header = m.Text(pack + 8, "TRACK") ? m.Object(pack + 0x70) : 0, table = header ? m.Object(header + 0x74) : 0;
				const u32 count = table ? std::min(m.Read(table - 4) / 8, 16u) : 0;
				for (u32 t = 0; t < count; t++)
				{
					if (const u32 entry = m.Object(table + t * 8 + 4); entry && m.Text(entry + 0xc, name))
						return entry;
				}
			}
			return 0;
		}

		bool GatherMap(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const u32 entry = FindMap(m), pixels = entry ? m.Object(entry + 0x70) : 0, palette = entry ? m.Object(entry + 0x74) : 0;
			if (!pixels || !palette || m.Read(entry + 0x44) != (256 << 16 | 256) || m.Read<u8>(entry + 0x4a) != 4 || memory.size() - pixels < PIXELS)
				return false;
			data.assign(memory.begin() + pixels, memory.begin() + pixels + PIXELS);
			data.insert(data.end(), memory.begin() + palette, memory.begin() + palette + PALETTE);
			return true;
		}

		/// The game lets its screen shine through. Here is nothing behind it.
		bool DrawMap(Bytes data, const Publish& publish)
		{
			return Decode(CITY, data.first(PIXELS), data.subspan(PIXELS),
				[&](const char* name, int width, int height, int tile, std::vector<u32> pixels) {
					for (u32& pixel : pixels)
						pixel |= 0xff000000;
					return publish(name, width, height, tile, pixels);
				});
		}

		constexpr Drawing MAP = {GatherMap, DrawMap};
		constexpr Font TEXTS = {FONTS, "conduitmditc_tt21i", "letters", FONT_CHARACTERS, 12, 20, 28, 3, 4};
		constexpr Font BOLD = {FONTS, "font_conduitmditctt38bi", "bold", FONT_CHARACTERS, 12, 44, 50, 10, 2};
		constexpr Font DIGITS = {FONTS, "lcd_let48", "digits", DIGIT_CHARACTERS, 6, 28, 38, 7, 4};
		constexpr Texture TEXTURES[] = {
			Drawn("city", MAP), Drawn("letters", LETTERS<TEXTS>), Drawn("bold", LETTERS<BOLD>), Drawn("digits", LETTERS<DIGITS>)};
	} // namespace

	constexpr Panel UndergroundPanel = {
		.read = Read,
		.memory = TEXTURES,
		.switches = Switches,
	};
} // namespace GamePanels

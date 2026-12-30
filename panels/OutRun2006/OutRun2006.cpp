// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// OutRun 2006: Coast 2 Coast, the European disc. The game's parts are at fixed addresses. Its pictures lie in groups that it puts
// anywhere, and a list says where.

#include "GamePanels/OutRun2006Frame.h"
#include "panels/OutRun2006/Layout.h"
#include "GamePanels/Enlarge.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <numbers>
#include <optional>
#include <vector>

namespace GamePanels
{
	namespace
	{
		constexpr u32 MODE = 0x443508, STATE = 0x443510, SHOWS = 0x5a39e8; // the last says whether it has its display on the screen
		constexpr u32 TIME_LEFT = 0x5c5f44, TIME = 0x5c5f48; // in pictures
		constexpr u32 TIME_STANDS = 0x5c5f9c, TIME_REACHED = 0x5c60a4; // in milliseconds, once it stands
		constexpr u32 SCORE = 0x5a3a18, HEARTS_WON = 0x58a534; // the last in ten thousandths
		constexpr u32 MISSION = 0x616238, PASSENGER = MISSION + 0x74, HEARTS = MISSION + 0x1fe8;
		constexpr u32 MILES = 0x588744; // one of the player's options
		constexpr u32 CARS_IN_RACE = 0x36bfd0, ALL_SECTIONS = 0x5d5da0;
		constexpr u32 RIVALS = 0x36bce0, RIVAL = 0x36bfd4, RIVAL_SIZE = 0xa0, RIVAL_SECTION = 0x3c, RIVAL_SCORE = 0x98; // the one to beat
		constexpr u32 RACE = 0x36f3b4, RACE_KIND = 0x20, RACE_SCORE = 0x36f3c0;
		constexpr u32 STAGES = 0x359ee8, STAGE_COUNT = 0x359ef0, STAGE_SIZE = 0x78;
		constexpr u32 STAGE_NAMES = 0x369518; // the picture of the name for each kind of stage
		constexpr u32 ROADS = 0x556e68; // that of the stage, and the piece after it

		// The cars: a pointer to each, and what the game does with them.
		constexpr u32 CARS = 0x557108, CAR_POINTERS = 0x3c, CAR_USED = 0x55cf40;
		constexpr u32 DIAL = 0x11, ROAD = 0x5c, WAY = 0x60, PART = 0x64, STAGE = 0x68, SLIDES = 0x162, SPEED = 0x1f8, GEAR = 0x208, REVS = 0x20c;
		constexpr u32 SECTION = 0x260, KIND = 0x2b4;
		constexpr u32 RANK = 0xc36, IN_SLIPSTREAM = 0xe68;

		constexpr s32 PLAYS = 16; // in STATE: from the countdown to the goal
		constexpr float PICTURES_PER_SECOND = 60.2f; // by the game's own reckoning

		s32 Milliseconds(s32 pictures) { return static_cast<s32>(std::clamp(pictures, 0, 1000000) / PICTURES_PER_SECOND * 1000); }

		/// The middle of a road, in points that are 8 metres apart, across and down as on a map.
		struct Way
		{
			u32 number = 0, points = 0, count = 0;

			std::array<float, 2> At(const Memory& m, u32 i) const { return {m.Read<float>(points + i * 16), m.Read<float>(points + i * 16 + 8)}; }
		};

		/// The road that the player is on: that of the stage, or behind its end the piece with both ways of the fork.
		struct Road
		{
			std::array<Way, 2> ways; // the second is empty where there is only one
			float left = 1e9f, top = 1e9f, right = -1e9f, bottom = -1e9f;

			void PutCar(OutRun2006Frame panel, u32 i, std::array<float, 2> at) const
			{
				const auto part = [](float x) { return static_cast<u32>(x > 0 ? std::lround(std::min(x, 1.0f) * 65535) : 0); };
				panel.setEast(i, part((at[0] - left) / (right - left)));
				panel.setSouth(i, part((at[1] - top) / (bottom - top)));
			}
		};

		/// The numbers of the two stages that follow one, or none for where there is nothing.
		std::array<std::optional<u32>, 2> Following(const Memory& m, u32 list, u32 count, u32 number)
		{
			constexpr u32 row = 8, left = 0x24, right = 0x28;
			const u32 stage = list + number * STAGE_SIZE;
			std::array<std::optional<u32>, 2> found;
			for (u32 i = 0; i < 2; i++)
			{
				const u32 next = m.Read(stage + (i ? right : left));
				if (next < count && m.Read(list + next * STAGE_SIZE + row) == m.Read(stage + row) + 1)
					found[i] = next;
			}
			return found;
		}

		bool HasFork(const Memory& m, u32 car)
		{
			const u32 list = m.Object(STAGES), count = m.Read(STAGE_COUNT), now = m.Read(car + STAGE);
			if (!list || count > OutRun2006Frame::STAGES || now >= count)
				return false;
			const auto next = Following(m, list, count, now);
			return next[0] && next[1];
		}

		std::optional<Road> FindRoad(const Memory& m, u32 car)
		{
			// Four ways are in the piece after a stage. The last two of them belong to the other stage beside this one.
			constexpr u32 last = 0xc, length = 0x30, first = 0x34, all_ways = 4;
			const u32 piece = m.Read(car + ROAD);
			const u32 road = piece < 2 ? m.Object(ROADS + piece * 4) : 0;
			if (!road || m.Read(road) != (piece ? all_ways : 1))
				return {};
			Road r;
			const bool both = piece && HasFork(m, car);
			for (u32 i = 0, n = 0; i < (piece ? 2 : 1); i++)
			{
				const u32 way = m.Object(road + 4 + i * 4);
				const Way w{m.Read(way), way + first, m.Read(way + length)};
				if (w.count < 50 || w.count > 2000 || w.count - m.Read(way + last) > 1)
					return {};
				if (!piece || both || w.number == m.Read(car + WAY))
					r.ways[n++] = w;
			}
			for (const Way& w : r.ways)
			{
				for (u32 i = 0; i < w.count; i++)
				{
					const auto [x, z] = w.At(m, i);
					if (!(std::abs(x) < 50000 && std::abs(z) < 50000))
						return {};
					r.left = std::min(r.left, x);
					r.right = std::max(r.right, x);
					r.top = std::min(r.top, z);
					r.bottom = std::max(r.bottom, z);
				}
			}
			// The same scale both ways, with the road in the middle.
			const float half = std::max(r.right - r.left, r.bottom - r.top) / 2, x = (r.left + r.right) / 2, z = (r.top + r.bottom) / 2;
			if (!(half >= 50))
				return {};
			r.left = x - half;
			r.right = x + half;
			r.top = z - half;
			r.bottom = z + half;
			return r;
		}

		/// The stages of a course are in one list, each with the numbers of the two that follow, or -1.
		void ReadStages(const Memory& m, u32 car, Frame& f)
		{
			OutRun2006Frame panel{f};
			constexpr u32 number = 4, row = 8, column = 0xc, kind = 0x1c, visited = 0x5a3ca8;
			const u32 list = m.Object(STAGES), count = m.Read(STAGE_COUNT);
			const s32 now = m.Read<s32>(car + STAGE);
			if (!list || !count || count > OutRun2006Frame::STAGES || now < 0 || now >= static_cast<s32>(count))
				return;
			u32 passed = 1u << now;
			for (u32 i = 0; i < count && m.Read(visited + i * 4) < count; i++)
				passed |= 1u << m.Read(visited + i * 4);
			for (u32 i = 0; i < count; i++)
			{
				const u32 stage = list + i * STAGE_SIZE;
				const auto next = Following(m, list, count, i);
				// The number of its name, among the pictures that show "Next" and the name.
				constexpr u32 first = 0x2c0048;
				const u32 name = m.Read(STAGE_NAMES + m.Read(stage + kind) * 4) - first;
				if (m.Read(stage + number) != i || m.Read(stage + row) > 14 || m.Read(stage + column) > 14)
					return;
				panel.setStageName(i, std::min(name, OUTRUN_NAMES));
				panel.setRow(i, m.Read(stage + row));
				panel.setColumn(i, m.Read(stage + column));
				panel.setNextLeft(i, next[0].value_or(OUTRUN_NOTHING));
				panel.setNextRight(i, next[1].value_or(OUTRUN_NOTHING));
				panel.setPassed(i, passed >> i & 1);
			}
			panel.laps() = static_cast<s32>(count);
			panel.room() = now;
			panel.lap() = m.Read<s32>(list + now * STAGE_SIZE + row) + 1;
		}

		/// Where he is on the road, and the others whom the game marks above their cars: those not far ahead or behind.
		void ReadRoad(const Memory& m, u32 car, Frame& f)
		{
			OutRun2006Frame panel{f};
			const s32 all = std::clamp(m.Read<s32>(CARS_IN_RACE), 1, 16);
			panel.cars() = all;
			std::fill_n(&panel.place(0), OutRun2006Frame::CARS, -1);
			const std::optional<Road> road = FindRoad(m, car);
			if (!road)
				return;
			u32 sum = m.Read<u8>(car + DIAL); // another car can have another dial
			for (const Way& w : road->ways)
			{
				sum = sum * 31 + w.count;
				for (u32 i = 0; i < w.count; i += 16)
					sum = sum * 31 + m.Read(w.points + i * 16);
			}
			panel.scene() = static_cast<s32>(sum & 0x7fffffff) | 1;
			// Each road is described for itself, while the cars are somewhere in the world. So it is the point that a car has come to.
			const auto way = [&](u32 its) -> const Way& {
				return road->ways[1].count && m.Read(its + WAY) == road->ways[1].number ? road->ways[1] : road->ways[0];
			};
			const auto place = [&](u32 its) { return way(its).At(m, std::min<u32>(m.Read<u16>(its + PART), way(its).count - 1)); };
			const u32 now = std::min<u32>(m.Read<u16>(car + PART), way(car).count - 2);
			const auto from = way(car).At(m, now), to = way(car).At(m, now + 1);
			panel.facing() = (static_cast<s32>(std::lround(std::atan2(to[0] - from[0], from[1] - to[1]) * (180 / std::numbers::pi_v<float>))) + 360) % 360;
			u32 shown = 0;
			road->PutCar(panel, shown++, place(car));
			for (s32 i = 1; i < all && shown < OutRun2006Frame::CARS; i++)
			{
				constexpr s32 ahead = 62, behind = 25; // half a kilometre and 200 metres
				const u32 its = (m.Read<u8>(CAR_USED + i) & 3) == 2 ? m.Object(CARS + i * CAR_POINTERS) : 0;
				const s32 away = its ? m.Read<s16>(its + SECTION) - m.Read<s16>(car + SECTION) : 1000;
				if (away <= ahead && away >= -behind && m.Read(its + ROAD) == m.Read(car + ROAD))
					road->PutCar(panel, shown++, place(its));
			}
		}

		/// What a race against rivals is about, or -1 in another kind of drive.
		s32 AimOf(const Memory& m, s32 mode)
		{
			const u32 race = mode == OUTRUN_RACE ? m.Object(RACE) : 0;
			const u32 kind = race ? m.Read(race + RACE_KIND) : ~0u;
			return !race ? -1 : kind <= 1 ? OUTRUN_FOR_PLACE : kind <= 3 ? OUTRUN_FOR_POINTS : kind == 6 ? OUTRUN_FOR_HEARTS : 0;
		}

		/// The rest of what the game knows of his rival, or 0.
		u32 Rival(const Memory& m)
		{
			const s32 rival = m.Read<s32>(RIVAL);
			const u32 rivals = m.Object(RIVALS);
			return rivals && rival >= 0 && rival < 16 ? rivals + rival * RIVAL_SIZE : 0;
		}

		/// The hearts, all of them and those of each stage, or the times of the stages.
		void ReadResults(const Memory& m, s32 mode, Frame& f)
		{
			OutRun2006Frame panel{f};
			panel.orbs() = panel.pilot() = -1;
			std::fill_n(&panel.won(0), OutRun2006Frame::WAY, OUTRUN_UNKNOWN);
			const s32 stages = std::min(panel.lap(), OutRun2006Frame::WAY);
			if (mode == OUTRUN_TRIAL)
			{
				constexpr u32 of_stages = 0x5c5f58, of_this = 0x5c5f4c; // in milliseconds, and in pictures
				for (s32 i = 0; i < stages; i++)
				{
					const s32 time = i + 1 < panel.lap() ? m.Read<s32>(of_stages + i * 4) : Milliseconds(m.Read<s32>(of_this));
					panel.won(i) = std::max(time, 0);
				}
			}
			if (mode == OUTRUN_HEARTS)
			{
				constexpr u32 of_stages = 0x589b2c, of_this = 0x589b44;
				panel.orbs() = std::max(m.Read<s32>(HEARTS_WON) / 10000, 0);
				panel.pilot() = 1;
				for (s32 i = 0; i < stages; i++)
					panel.won(i) = m.Read<s32>(i + 1 < panel.lap() ? of_stages + i * 4 : of_this);
			}
			if (mode == OUTRUN_MISSION)
			{
				constexpr u32 parts = 0xfc, last = 0x168, results = 0x20c, result_size = 0x74, most = 64;
				panel.orbs() = std::max(m.Read<s32>(HEARTS), 0);
				panel.pilot() = std::clamp(m.Read<s32>(PASSENGER), 0, 2);
				for (s32 i = 0; i <= std::min(m.Read<s32>(MISSION + last), OutRun2006Frame::WAY - 1); i++)
				{
					const u32 part = m.Read(MISSION + parts + i * 4);
					panel.won(i) = part < most ? m.Read<s32>(MISSION + results + part * result_size) : OUTRUN_UNKNOWN;
				}
			}
		}

		/// The score as the game shows it: without the bonuses that it still shows on their way there, and with a last digit that
		/// counts on while he drives on the road.
		s32 ShownScore(const Memory& m)
		{
			constexpr u32 driven = 0x5a3d24, bonuses = 0x5a3d40, bonus_size = 0x24, bonus_time = 4;
			constexpr s32 most = 99999999;
			const float digits = m.Read<float>(driven);
			s32 score = std::clamp(m.Read<s32>(SCORE), 0, most) + (digits >= 0 && digits < 1000000 ? static_cast<s32>(digits) % 10 : 0);
			for (u32 at = bonuses; at < bonuses + 10 * bonus_size; at += bonus_size)
			{
				if (m.Read<s32>(at + bonus_time) > 0)
					score -= std::clamp(m.Read<s32>(at), 0, most);
				score = std::max(score, 0);
			}
			return score;
		}

		bool Read(const Memory& m, Frame& f)
		{
			OutRun2006Frame panel{f};
			// The others are races between consoles, and kinds that nobody has seen here.
			constexpr u32 known = 1 << OUTRUN_SCORE | 1 << OUTRUN_HEARTS | 1 << OUTRUN_MISSION | 1 << OUTRUN_RACE | 1 << OUTRUN_TRIAL;
			const s32 mode = m.Read<s32>(MODE);
			const u32 car = m.Object(CARS);
			if (m.Read<s32>(STATE) != PLAYS || !m.Read(SHOWS) || mode < 0 || mode > 31 || !(known >> mode & 1) || !car || (m.Read<u8>(CAR_USED) & 3) != 2)
				return false;
			const float speed = m.Read<float>(car + SPEED);
			const s32 revs = m.Read<s32>(car + REVS), gear = m.Read<s32>(car + GEAR), left = m.Read<s32>(TIME_LEFT);
			if (!(speed >= 0 && speed < 1000) || revs < 0 || revs > 20000 || gear < 0 || gear > 7 || left < 0 || left > 60000)
				return false;
			panel.event() = mode;
			ReadStages(m, car, f);
			ReadRoad(m, car, f);
			panel.miles() = m.Read(MILES) != 0;
			panel.speed() = static_cast<s32>(panel.miles() ? speed * 0.6215f : speed);
			constexpr u32 gears = 0x10a0;
			const u32 kind = m.Object(car + KIND);
			panel.dialEnd() = kind && m.Read(kind + gears) == 5 ? 5 : 6;
			panel.gear() = std::clamp(gear, 1, 6);
			panel.revs() = std::min(revs, 10000);
			constexpr s32 along = 1500; // how far the car may slide aside
			panel.turbo() = m.Read<float>(car + IN_SLIPSTREAM) > 0.18f && std::abs(m.Read<s16>(car + SLIDES)) < along;
			panel.timeLeft() = static_cast<s32>(left / PICTURES_PER_SECOND + 0.34f);
			panel.lapTime() = m.Read(TIME_STANDS) ? m.Read<s32>(TIME_REACHED) : Milliseconds(m.Read<s32>(TIME));
			panel.rank() = m.Read<u8>(car + RANK) + 1;
			const u32 rival = Rival(m);
			panel.aim() = AimOf(m, mode);
			const bool counts = panel.aim() == OUTRUN_FOR_POINTS || panel.aim() == OUTRUN_FOR_HEARTS;
			const auto count = [&](u32 at) { // six points are a heart
				const s32 points = std::clamp(m.Read<s32>(at), 0, 99999999);
				return panel.aim() == OUTRUN_FOR_HEARTS ? (points + 5) / 6 : points;
			};
			panel.score() = mode == OUTRUN_SCORE ? ShownScore(m) : counts ? count(RACE_SCORE) : -1;
			panel.aimCount() = rival && counts ? count(rival + RIVAL_SCORE) : -1;
			ReadResults(m, mode, f);
			// How far he and the one to beat are on the whole way, which the game shows in a race.
			const s32 all = m.Read<s32>(ALL_SECTIONS);
			const bool race = panel.aim() >= 0 && all > 0 && all < 20000;
			const auto part = [&](s32 section) { return std::clamp(section * 1000 / all, 0, 1000); };
			panel.covered() = race ? part(m.Read<s16>(car + SECTION)) : -1;
			panel.foe() = race && rival ? part(std::clamp(m.Read<s32>(rival + RIVAL_SECTION), 0, all)) : -1;
			return true;
		}

		// ---- Pictures ----

		/// How the game describes one of its pictures. The indices are arranged for a transfer to the GS, and most are compressed.
		struct Source
		{
			s32 width, height; // of the transfer, which is half as wide and half as high as the picture
			s32 depth, size;
			u32 pixels, palette;
			bool compressed;

			s32 PaletteSize() const { return 4 << depth; }
			/// At worst each byte is copied, which takes nine bits.
			size_t Room() const { return compressed ? size * 9 / 8 + 16 : size; }
		};

		/// A picture by its number, of which the upper half says the group.
		std::optional<Source> Describe(const Memory& m, u32 number)
		{
			constexpr u32 groups = 0x523c30, group_size = 0x20, ready = 2;
			constexpr u8 squeezed = 0x80, indexed_8 = 0x13, indexed_4 = 0x14;
			const u32 at = groups + (number >> 16) * group_size, index = number & 0xffff;
			if (m.Read(at) != ready)
				return {};
			const u32 details = m.Object(at + 4), list = m.Object(at + 8);
			const u32 picture = details && list && index < m.Read(details + 8) ? m.Object(list + index * 4) : 0;
			if (!picture)
				return {};
			const u8 form = m.Read<u8>(picture + 0x2e);
			const s32 size = static_cast<s32>(std::min(m.Read(picture + 0xc), 0x8000u)) * 16;
			Source s{m.Read<u16>(picture + 0x28), m.Read<u16>(picture + 0x2a), form == indexed_8 ? 8 : 4, size, m.Read(picture),
				m.Read(picture + 4), (m.Read<u8>(picture + 0x2d) & squeezed) != 0};
			// The game expands what it uses into one of its slots, a little later, and leads the picture there. The slot knows the source.
			constexpr u32 slots = 0x359044;
			if (const u8 slot = m.Read<u8>(picture + 0x37); slot && !s.compressed)
			{
				s.pixels = m.Read(m.Object(slots) + slot * 16 + 4);
				s.compressed = true;
			}
			const auto fits = [](s32 size) { return size >= 8 && size <= 512 && std::has_single_bit(static_cast<u32>(size)); };
			const auto is_there = [&](u32 from, size_t size) { return from >= 0x100000 && from < m.bytes.size() && size <= m.bytes.size() - from; };
			if ((form != indexed_8 && form != indexed_4) || !fits(s.width) || !fits(s.height) ||
				s.size > s.width * s.height * s.depth / 2 || !is_there(s.pixels, s.Room()) || !is_there(s.palette, s.PaletteSize()))
				return {};
			return s;
		}

		/// Undoes the game's compression: a bit for each step says whether a byte is copied from the source, or some of what is there
		/// already. None when the source ends too early.
		Buffer Expand(Bytes from, size_t size)
		{
			Buffer to;
			to.reserve(size);
			size_t at = 0;
			u32 steps = 0;
			for (u32 left = 0; to.size() < size; left--)
			{
				if (!left)
				{
					if (at >= from.size())
						return {};
					steps = from[at++];
					left = 8;
				}
				const bool again = steps & 0x80;
				steps <<= 1;
				if (from.size() - at < (again ? 4u : 1u))
					return {};
				if (!again)
				{
					to.push_back(from[at++]);
					continue;
				}
				const u32 word = from[at] << 8 | from[at + 1], back = word >> 4;
				if (back > to.size())
					return {};
				const u32 times = back ? (word & 15) + 3 : ((word & 15) << 8 | from[at + 2]) + 16;
				for (u32 i = 0; i < times && to.size() < size; i++)
					to.push_back(back ? to[to.size() - back] : from[at + 3]);
				at += back ? 2 : 4;
			}
			return to;
		}

		/// The arrangement in GS memory after the transfer, read as a picture with its palette.
		std::optional<Enlarge::Image> Decode(const Source& s, Bytes pixels, Bytes palette)
		{
			const s32 sent_depth = s.depth * 4, width = s.width * 2, height = s.height * 2;
			const Buffer sent = s.compressed ? Expand(pixels, s.size) : Buffer(pixels.begin(), pixels.end());
			if (static_cast<s32>(sent.size()) < s.size || static_cast<s32>(palette.size()) < s.PaletteSize())
				return {};
			std::vector<s32> from(size_t(std::max(s.width, 64)) * std::max(s.height, 64) * 2, -1);
			for (s32 i = 0; i < s.width * s.height; i++)
			{
				if (const size_t at = Position(i % s.width, i / s.width, s.width, sent_depth); at < from.size())
					from[at] = i;
			}
			std::vector<u32> image(width * height);
			for (s32 i = 0; i < width * height; i++)
			{
				const s32 at = Position(i % width, i / width, width, s.depth);
				const s32 pixel = static_cast<size_t>(at / 4) < from.size() ? from[at / 4] : -1;
				const s32 half_bytes = pixel * 4 + at % 4;
				if (pixel < 0 || half_bytes * s.depth / 8 >= s.size)
					continue;
				u32 index = s.depth == 8 ? sent[half_bytes] : sent[half_bytes / 2] >> half_bytes % 2 * 4 & 15;
				if (s.depth == 8 && ((index & 0x18) == 8 || (index & 0x18) == 0x10))
					index ^= 0x18;
				const u32 c = Word(&palette[index * 4]);
				image[i] = std::min((c >> 24) * 255 / 128, 255u) << 24 | (c & 0xff) << 16 | (c & 0xff00) | (c >> 16 & 0xff);
			}
			return Enlarge::Image(width, height, image);
		}

		/// A part of one of the game's pictures.
		struct Cut
		{
			u32 number;
			s16 left, top, right, bottom;
		};

		/// Several of them beside and below each other, each at the upper left of its cell.
		struct Sheet
		{
			const char* name;
			std::span<const Cut> cuts;
			s32 columns, width, height; // of a cell
			s32 larger;
		};

		/// The number of the picture of the player's dial.
		u32 DialOf(const Memory& m)
		{
			constexpr u32 dials = 0x404a70;
			const u32 car = m.Object(CARS);
			return car ? m.Read(dials + m.Read<u8>(car + DIAL) * 4) : 0;
		}

		template <const Sheet& sheet>
		bool GatherSheet(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const auto add = [&](const void* from, size_t size) {
				const u8* bytes = static_cast<const u8*>(from);
				data.insert(data.end(), bytes, bytes + size);
			};
			u32 last = ~0u;
			bool any = false;
			for (const Cut& cut : sheet.cuts)
			{
				if (cut.number == last)
					continue;
				last = cut.number;
				const Source s = Describe(m, last ? last : DialOf(m)).value_or(Source{});
				add(&s, sizeof(s));
				if (!s.size)
					continue;
				any = true;
				add(&memory[s.pixels], s.Room());
				add(&memory[s.palette], s.PaletteSize());
			}
			return any;
		}

		template <const Sheet& sheet>
		bool DrawSheet(Bytes data, const Publish& publish)
		{
			constexpr s32 count = static_cast<s32>(sheet.cuts.size()), k = sheet.larger;
			constexpr s32 across = sheet.columns * sheet.width * k, down = (count + sheet.columns - 1) / sheet.columns * sheet.height * k;
			std::vector<u32> all(across * down, 0x00ffffff);
			std::optional<Enlarge::Image> image;
			u32 last = ~0u;
			for (s32 i = 0; i < count; i++)
			{
				const Cut& cut = sheet.cuts[i];
				if (cut.number != last)
				{
					Source s;
					if (data.size() < sizeof(s))
						return false;
					std::memcpy(&s, data.data(), sizeof(s));
					data = data.subspan(sizeof(s));
					last = cut.number;
					image.reset();
					if (s.size)
					{
						if (data.size() < s.Room() + s.PaletteSize())
							return false;
						image = Decode(s, data.first(s.Room()), data.subspan(s.Room(), s.PaletteSize()));
						data = data.subspan(s.Room() + s.PaletteSize());
						if (!image)
							return false;
					}
				}
				if (!image || cut.right > image->width || cut.bottom > image->height)
					continue;
				for (s32 y = 0; y < (cut.bottom - cut.top) * k; y++)
				{
					for (s32 x = 0; x < (cut.right - cut.left) * k; x++)
					{
						const std::array<float, 4> at = image->At((x + 0.5f) / k - 0.5f + cut.left, (y + 0.5f) / k - 0.5f + cut.top, cut.left, cut.top,
							cut.right, cut.bottom);
						if (at[3] > 0.01f)
							all[(i / sheet.columns * sheet.height * k + y) * across + i % sheet.columns * sheet.width * k + x] =
								Enlarge::Pixel(at[0] / at[3], at[1] / at[3], at[2] / at[3], Enlarge::Edge(at[3], k));
					}
				}
			}
			return publish(sheet.name, across, down, -1, all);
		}

		// The numbers from 0 to 9. The large ones are the time, and the others the speed, in the slipstream the blue ones.
		constexpr Cut LARGE[] = {{0x2c0008, 58, 0, 116, 60}, {0x2c0008, 0, 0, 58, 60}, {0x2c0009, 58, 0, 116, 60}, {0x2c0009, 0, 0, 58, 60},
			{0x2c000a, 58, 0, 116, 60}, {0x2c000a, 0, 0, 58, 60}, {0x2c000b, 58, 0, 116, 60}, {0x2c000b, 0, 0, 58, 60}, {0x2c0007, 58, 0, 116, 60},
			{0x2c0007, 0, 0, 58, 60}};
		template <u32 first, u32 second>
		constexpr Cut SPEED_NUMBERS[] = {{first, 68, 68, 102, 102}, {first, 34, 68, 68, 102}, {first, 0, 68, 34, 102}, {first, 68, 34, 102, 68},
			{first, 34, 34, 68, 68}, {first, 0, 34, 34, 68}, {first, 68, 0, 102, 34}, {second, 68, 0, 102, 34}, {second, 34, 0, 68, 34},
			{second, 0, 0, 34, 34}};
		// 0 to 9, ' and ".
		constexpr Cut SMALL[] = {{0x2c0005, 72, 48, 96, 72}, {0x2c0005, 48, 48, 72, 72}, {0x2c0005, 24, 48, 48, 72}, {0x2c0005, 0, 48, 24, 72},
			{0x2c0005, 96, 24, 120, 48}, {0x2c0005, 72, 24, 96, 48}, {0x2c0005, 48, 24, 72, 48}, {0x2c0005, 24, 24, 48, 48}, {0x2c0005, 0, 24, 24, 48},
			{0x2c0005, 96, 0, 120, 24}, {0x2c0005, 72, 0, 96, 24}, {0x2c0005, 48, 0, 72, 24}};
		// Total Time, Time, Score, Hearts, Position, Stage and its numbers from 1 to 5, km/h, mph, Slipstream, the heart, Rival, Lap Time, and You.
		constexpr Cut WORDS[] = {{0x2c004d, 0, 34, 126, 60}, {0x2c004c, 0, 26, 62, 52}, {0x2c004c, 0, 0, 72, 26}, {0x2c004d, 0, 86, 78, 112},
			{0x2b0059, 0, 0, 126, 26}, {0x2c004b, 0, 0, 70, 38}, {0x2c004b, 84, 76, 126, 114}, {0x2c004b, 42, 76, 84, 114}, {0x2c004b, 0, 76, 42, 114},
			{0x2c004b, 70, 38, 112, 76}, {0x2c004b, 70, 0, 112, 38}, {0x2c0011, 34, 0, 68, 34}, {0x2c0011, 0, 0, 34, 34}, {0x2c0069, 0, 0, 150, 38},
			{0x2c0030, 0, 0, 64, 64}, {0x2c0085, 0, 0, 50, 22}, {0x2c004d, 0, 60, 126, 86}, {0x2c004d, 80, 86, 122, 110}};
		/// The names of the stages with their icons, three to a picture from below.
		constexpr std::array<Cut, OUTRUN_NAMES> NAMES = [] {
			std::array<Cut, OUTRUN_NAMES> cuts{};
			constexpr u32 pictures[] = {0x5e, 0x5f, 0x60, 0x61, 0x62, 0x59, 0x5a, 0x5b, 0x5c, 0x5d};
			for (s16 i = 0; i < static_cast<s16>(OUTRUN_NAMES); i++)
			{
				const s16 top = static_cast<s16>(76 - i % 3 * 38);
				cuts[i] = {0x2c0000 | pictures[i / 3], 0, top, 126, static_cast<s16>(top + 38)};
			}
			return cuts;
		}();

		// The passengers, in the order of their numbers.
		constexpr Cut PASSENGERS[] = {{0x460051, 126, 0, 252, 126}, {0x2c003e, 0, 0, 126, 126}, {0x460051, 126, 126, 252, 252}};
		// The dial that goes with the car, whose number depends on it.
		constexpr Cut DIALS[] = {{0, 0, 0, 126, 126}};

		constexpr Sheet LARGE_SHEET = {"large", LARGE, 5, 58, 60, 3};
		constexpr Sheet SPEED_SHEET = {"speed", SPEED_NUMBERS<0x2c0011, 0x2c0010>, 5, 34, 34, 4};
		constexpr Sheet SLIPSTREAM_SHEET = {"slipstream", SPEED_NUMBERS<0x2c000f, 0x2c000e>, 5, 34, 34, 4};
		constexpr Sheet SMALL_SHEET = {"small", SMALL, 6, 24, 24, 3};
		constexpr Sheet WORDS_SHEET = {"words", WORDS, 3, 150, 64, 2};
		constexpr Sheet NAMES_SHEET = {"names", NAMES, 3, 126, 38, 2};
		constexpr Sheet PASSENGERS_SHEET = {"passengers", PASSENGERS, 3, 126, 126, 2};
		constexpr Sheet DIAL_SHEET = {"dial", DIALS, 1, 126, 126, 3};

		// ---- The road ----

		bool GatherRoad(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const u32 car = m.Object(CARS);
			const std::optional<Road> road = car ? FindRoad(m, car) : std::nullopt;
			if (!road)
				return false;
			const auto add = [&](std::array<float, 2> at) {
				const u8* bytes = reinterpret_cast<const u8*>(&at);
				data.insert(data.end(), bytes, bytes + sizeof(at));
			};
			for (const Way& w : road->ways)
			{
				if (&w != &road->ways[0] && w.count)
					add({-1, -1});
				for (u32 i = 0; i < w.count; i++)
				{
					const auto [x, z] = w.At(m, i);
					add({(x - road->left) / (road->right - road->left), (z - road->top) / (road->bottom - road->top)});
				}
			}
			return true;
		}

		/// The points of the road from its start to its end, across and down in parts of the map. -1 is between the two ways of a fork.
		bool DrawRoad(Bytes data, const Publish& publish)
		{
			std::vector<std::array<float, 2>> points(data.size() / sizeof(float) / 2);
			std::memcpy(points.data(), data.data(), points.size() * sizeof(points[0]));
			return PublishNumbers(publish, "road", points);
		}

		template <const Sheet& sheet>
		constexpr Drawing SHEET = {GatherSheet<sheet>, DrawSheet<sheet>};
		constexpr Drawing WAYS = {GatherRoad, DrawRoad};
		constexpr Texture Drawn(const char* name, const Drawing& drawing)
		{
			return {.name = name, .depth = 4, .layout = Layout::Linear, .pixels = 0, .palette = 0, .drawing = &drawing};
		}
		constexpr Texture TEXTURES[] = {
			Drawn("road", WAYS),
			Drawn("large", SHEET<LARGE_SHEET>),
			Drawn("speed", SHEET<SPEED_SHEET>),
			Drawn("slipstream", SHEET<SLIPSTREAM_SHEET>),
			Drawn("small", SHEET<SMALL_SHEET>),
			Drawn("words", SHEET<WORDS_SHEET>),
			Drawn("names", SHEET<NAMES_SHEET>),
			Drawn("passengers", SHEET<PASSENGERS_SHEET>),
			Drawn("dial", SHEET<DIAL_SHEET>),
		};

		// ---- The game's own display ----------------------------------------------------------------------------------------

		std::vector<Switch> Switches(const Memory& m)
		{
			// One function draws the display, with others for its parts. These are its calls to what draws a picture or a number. The
			// messages have calls of their own, and stay.
			constexpr u32 map = Bit(Item::Map), speed = Bit(Item::Speed), rank = Bit(Item::Rank), clock = Bit(Item::Clock);
			constexpr u32 times = Bit(Item::Times), score = Bit(Item::Score), hearts = Bit(Item::Crew);
			constexpr u32 picture = 0x0c0455da, number = 0x0c070f1a, small = 0x0c045eb0, stage_hearts = 0x0c06f648;
			constexpr auto call = [](u32 items, u32 address, u32 word) { return Switch{items, address, ~0u, 0, word, true}; };
			static constexpr Switch calls[] = {
				call(map, 0x1bd7e8, 0x0c06f890), // the course with its forks
				call(map, 0x1bd760, 0x0c06ff5e), // the line from the start to the goal
				// The speed and its unit, then the same in the slipstream.
				call(speed, 0x1bded0, number),
				call(speed, 0x1bdee8, picture),
				call(speed, 0x1bdf80, number),
				call(speed, 0x1bdf9c, picture),
				call(speed, 0x1be09c, 0x0c0454f6), // the revs
				call(speed, 0x1be114, picture), // the gears
				call(speed, 0x1be134, picture),
				call(speed, 0x1be15c, picture),
				call(clock, 0x1c022c, 0x0c06fffe),
				call(clock, 0x1c024c, 0x0c06fffe),
				call(times, 0x1bd504, 0x0c06fe96),
				call(times, 0x1bd6e4, 0x0c06fe96),
				call(times, 0x1bd5bc, 0x0c06fe96),
				// The times of the stages in a time trial: those that are done, and then the one that runs.
				call(times, 0x1c2aac, small),
				call(times, 0x1c2b08, small),
				call(times, 0x1c2b50, small),
				call(times, 0x1c2ba8, small),
				call(times, 0x1c2bd0, small),
				call(times, 0x1c2c04, small),
				call(times, 0x1c2c34, small),
				call(times, 0x1c2cac, number),
				call(times, 0x1c2e4c, small),
				call(times, 0x1c2ea4, small),
				call(times, 0x1c2eec, small),
				call(times, 0x1c2f3c, small),
				call(times, 0x1c2f6c, small),
				call(times, 0x1c2fe0, number),
				call(score, 0x1bf4ec, number),
				call(score, 0x1bf508, number),
				// The points or the hearts of both in a race against a rival.
				call(score, 0x1bd758, picture),
				call(score, 0x1bf19c, number),
				call(score, 0x1bf1b0, number),
				call(score, 0x1bf210, number),
				call(score, 0x1bf248, small),
				call(score, 0x1bf2dc, small),
				call(score, 0x1bf2f4, number),
				call(score, 0x1bf310, number),
				call(score, 0x1bf35c, small),
				call(score, 0x1bf378, number),
				call(score, 0x1bf390, number),
				call(score, 0x1bf3c8, small),
				// The captions above the numbers, one picture for all that a kind of event has.
				call(clock | times, 0x1bd4fc, picture),
				call(clock | times, 0x1bd5ac, picture),
				call(score, 0x1bd4cc, picture),
				call(clock | times | hearts, 0x1bd56c, picture),
				call(clock | times | hearts, 0x1bd67c, picture),
				call(clock, 0x1bd724, picture),
				call(rank, 0x1c032c, picture),
				call(rank, 0x1c0530, small),
				call(rank, 0x1c0558, small),
				call(rank, 0x1c05a4, small),
				call(rank, 0x1c05f0, small),
				call(rank, 0x1c0628, small),
				call(rank, 0x1c0664, small),
				call(rank, 0x1c068c, small),
				call(rank, 0x1c06c8, small),
				call(rank, 0x1c06f0, small),
				// The hearts, all of them and those of each stage.
				call(hearts, 0x1bdb68, picture),
				call(hearts, 0x1bdc6c, number),
				call(hearts, 0x1bdafc, stage_hearts),
				call(hearts, 0x1bdb2c, stage_hearts),
				call(hearts, 0x22a70c, picture),
				call(hearts, 0x22a728, picture),
				call(hearts, 0x22a74c, number),
				call(hearts, 0x22a680, stage_hearts),
			};
			return FixedSwitches(m, calls);
		}
	} // namespace

	constexpr Panel OutRun2006Panel = {
		.read = Read,
		.memory = TEXTURES,
		.switches = Switches,
	};
} // namespace GamePanels

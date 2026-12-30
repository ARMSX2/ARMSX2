// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Everybody's Golf 4, the Korean disc with English text, and Hot Shots Golf Fore! (US).

#include "panels/EverybodysGolf4/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>
#include <optional>
#include <tuple>
#include <utility>

namespace GamePanels
{
	namespace
	{
		struct Method
		{
			u32 table, draw;
		};

		// The displays have the same linked parts, but neither the programs nor their data move by a single offset.
		struct Disc
		{
			Method hole, height, wind, score, club, flight;
			u32 display, nothing, off, players_off, view;
			u32 course, hole_number, length, handicaps;
			u32 height_text, wind_speed, wind_from, camera;
			u32 yards_left, metres_left, range, clubs, shows_left, left_moment;
			u32 round, number, state, mode, shows_all_points, players;
			u32 cards, hole_of_round, holes_up;
			bool feet;
		};

		constexpr Disc KOREA = {
			{0x1838a0, 0x552ec0}, {0x183b70, 0x54ae60}, {0x1837b0, 0x557530},
			{0x183850, 0x553900}, {0x183800, 0x556730}, {0x183b20, 0x54c140},
			0x60d1f8, 0x1279c0, 0x60aaca, 0x60aa43, 0x60dca0,
			0x4824b0, 0x4824b4, 0x4823e8, 0x45c710,
			0x60d210, 0x60aab8, 0x60aab4, 0x4497c0,
			0x60a988, 0x60a98c, 0x60aa4c, 0x60db60, 0x46305f, 0x60aa58,
			0x60acd0, 0x1150, 0x129c, 0x463051, 0x463060, 0x4630a8,
			0x45b860, 0x60a7b4, 0x45c650, false};

		constexpr Disc USA = {
			{0x1f6420, 0x613230}, {0x1f6790, 0x607d00}, {0x1f6330, 0x618c40},
			{0x1f63d0, 0x613c80}, {0x1f6380, 0x617ea0}, {0x1f6740, 0x608fd0},
			0x6d0208, 0x12b540, 0x6cdaca, 0x6cda43, 0x6d0da0,
			0x53b120, 0x53b124, 0x53b058, 0x513390,
			0x6d0220, 0x6cdab8, 0x6cdab4, 0x500300,
			0x6cd988, 0x6cd98c, 0x6cda4c, 0x6d0c48, 0x51bc9f, 0x6cda58,
			0x6cdcd0, 0x1154, 0x12ac, 0x51bc91, 0x51bca0, 0x51bce8,
			0x5124e0, 0x6cd7b4, 0x5132d0, true};

		// ---- The parts of the display ----

		constexpr u32 FIRST = 0x20, NEXT = 0x28, MOST_PARTS = 64;
		constexpr u32 METHODS = 0x30, VISIBLE = 0x41, DRAW = 0x18;

		bool IsShown(const Memory& m, u32 part) { return part && m.Read<u8>(part + VISIBLE); }

		struct Parts
		{
			u32 hole = 0, height = 0, wind = 0, club = 0, flight = 0;
			std::array<u32, EVERYBODYS_GOLF_PLAYERS> players{};
			bool has_more_players = false; // on the screen than there are places for on the page
		};

		/// All parts, also those that are not on the screen now.
		template <const Disc& D>
		Parts PartsOf(const Memory& m)
		{
			Parts all;
			const u32 display = m.Object(D.display);
			u32 part = display ? m.Object(display + FIRST) : 0, players = 0;
			for (u32 i = 0; part && i < MOST_PARTS; i++, part = m.Object(part + NEXT))
			{
				switch (m.Read(part + METHODS))
				{
					case D.hole.table: all.hole = part; break;
					case D.height.table: all.height = part; break;
					case D.wind.table: all.wind = part; break;
					case D.club.table: all.club = part; break;
					case D.flight.table: all.flight = part; break;
					case D.score.table:
						if (players < EVERYBODYS_GOLF_PLAYERS)
							all.players[players++] = part;
						else
							all.has_more_players |= IsShown(m, part);
						break;
					default: break;
				}
			}
			return all;
		}

		template <const Disc& D>
		std::vector<Switch> GolfSwitches(const Memory& m)
		{
			// The US disc overlays code between menus and rounds. Only switch the verified draw methods,
			// and only to the game's empty method (jr ra, nop). Check both text offsets as well.
			if constexpr (&D == &USA)
			{
				if (m.Read(D.nothing) != 0x03e00008 || m.Read(D.nothing + 4) != 0 ||
					m.Read(D.hole.draw) != 0x27bdff40 || m.Read(D.height.draw) != 0x27bdfdb0 ||
					m.Read(D.wind.draw) != 0x27bdff70 || m.Read(D.score.draw) != 0x27bdfae0 ||
					m.Read(D.club.draw) != 0x27bdff20 || m.Read(D.flight.draw) != 0x27bdff20 ||
					m.Read(D.height.table + DRAW) != D.height.draw || m.Read(0x608c68) != 0xc4201384 || m.Read(0x608c80) != 0x0c0a8494 ||
					m.Read(D.flight.table + DRAW) != D.flight.draw || m.Read(0x6091a0) != 0xe6090050 ||
					m.Read(0x6095f8) != 0xc42013cc || m.Read(0x6095fc) != 0x0c0a8494 ||
					m.Read(0x609678) != 0xc42013cc || m.Read(0x60967c) != 0x0c0a8494)
					return {};
			}
			constexpr u32 ALL = ~0u;
			// One method draws all of the players, so with a third one the game has to draw them.
			const u32 players = Bit(Item::Score) | (PartsOf<D>(m).has_more_players ? Bit(Item::Other) : 0);
			// Fore's height method also draws the pin and aim markers. Its flight method updates the
			// distance at part + FLOWN. Keep both running and move just their text above the picture.
			// Each normally adds zero to its Y, including both the yards and feet paths.
			constexpr u32 above = std::bit_cast<u32>(-512.0f);
			constexpr Switch height = &D == &USA ?
				Switch{Bit(Item::Altitude), 0x6b1384, ALL, above, 0} :
				Switch{Bit(Item::Altitude), D.height.table + DRAW, ALL, D.nothing, D.height.draw};
			constexpr Switch flight = &D == &USA ?
				Switch{Bit(Item::Speed), 0x6b13cc, ALL, above, 0} :
				Switch{Bit(Item::Speed), D.flight.table + DRAW, ALL, D.nothing, D.flight.draw};
			const Switch draws[] = {
				{Bit(Item::Goal), D.hole.table + DRAW, ALL, D.nothing, D.hole.draw},
				height,
				{Bit(Item::Compass), D.wind.table + DRAW, ALL, D.nothing, D.wind.draw},
				{players, D.score.table + DRAW, ALL, D.nothing, D.score.draw},
				{Bit(Item::Weapon), D.club.table + DRAW, ALL, D.nothing, D.club.draw},
				flight,
			};
			return FixedSwitches(m, draws);
		}

		// ---- The round ----

		constexpr u32 VIEW_KIND = 0x90, VIEW_IS_FREE = 0xf6;
		constexpr u32 COURSE_SIZE = 152, HOLE_SIZE = 8, COURSES = 32, HOLES = 18;
		constexpr u32 WIND_IS_SECRET = 0x50, FLOWN = 0x50, HIDES_LEFT = 0x69;
		constexpr float YARDS = 1.0936f, FEET = 3.28084f;
		constexpr u32 EVERYONE = 0x40, NOW = 0x44, HAS_POINTS = 0x1cd, HAS_HIT = 0x1d0, IS_HITTING = 0x7f8;
		constexpr u32 MATCH = 1, TOURNAMENT = 2, VERSUS = 4, POINTS_ROUND = 7;
		constexpr u32 PLAYER_SIZE = 56, PLAYER_MOST = 8;
		constexpr u32 CARD_SIZE = 888, STROKES = 4, PAR_SO_FAR = 6, ON_HOLES = 4, ON_HOLE_SIZE = 40, IS_IN = 0x35c, POINTS = 0x364;
		constexpr u32 HOLES_UP_SIZE = 76;

		s32 Whole(float value) { return value > -1e6f && value < 1e6f ? s32(value) : 0; }

		/// What is left to the hole, as the game rounds it for the putter and for the other clubs.
		template <const Disc& D>
		std::pair<s32, s32> LeftOf(const Memory& m, bool putts)
		{
			const float yards = m.Read<float>(D.yards_left), metres = m.Read<float>(D.metres_left);
			if (!putts)
				return yards < 54.864f ? std::pair(Whole(yards * 10), s32(EVERYBODYS_GOLF_YARD_TENTHS)) : std::pair(Whole(yards), s32(EVERYBODYS_GOLF_YARDS));
			if constexpr (D.feet)
			{
				const float feet = metres * FEET;
				return feet < 10 ? std::pair(Whole(feet * 10), s32(EVERYBODYS_GOLF_FOOT_TENTHS)) : std::pair(Whole(feet), s32(EVERYBODYS_GOLF_FEET));
			}
			if (metres < 1)
				return {Whole(metres * 100), EVERYBODYS_GOLF_CENTIMETRES};
			return metres < 10 ? std::pair(Whole(metres * 10), s32(EVERYBODYS_GOLF_METRE_TENTHS)) : std::pair(Whole(metres), s32(EVERYBODYS_GOLF_METRES));
		}

		/// Where the wind blows to on the screen, in tenths of a degree clockwise from ahead.
		template <const Disc& D>
		s32 WindAngle(const Memory& m)
		{
			const float camera = std::atan2(m.Read<float>(D.camera + 0x20), m.Read<float>(D.camera + 0x28)) * 180 / std::numbers::pi_v<float>;
			const float angle = m.Read<float>(D.wind_from) - camera;
			return std::isfinite(angle) && std::abs(angle) < 1e4f ? (s32(std::lround(angle * 10)) % 3600 + 3600) % 3600 : 0;
		}

		template <const Disc& D>
		u32 PlayerOf(const Memory& m, u32 round, u32 number)
		{
			const u32 all = m.Object(round + EVERYONE), list = all ? m.Object(all + 8) : 0, count = all ? m.Read(all + 4) : 0;
			for (u32 i = 0; list && i < std::min(count, PLAYER_MOST); i++)
			{
				if (const u32 player = m.Object(list + i * 4); player && m.Read(player + D.number) == number)
					return player;
			}
			return 0;
		}

		template <const Disc& D>
		void ReadPlayer(const Memory& m, u32 part, u32 round, s32* out)
		{
			const u32 number = m.Read(part + 0x80), hole = m.Read(D.hole_of_round);
			if (number >= PLAYER_MOST || hole > HOLES)
				return;
			const u32 card = D.cards + number * CARD_SIZE, mode = m.Read<u8>(D.mode), now = m.Object(round + NOW);
			const bool is_now = now && m.Read(now + D.number) == number, is_in = m.Read<u8>(card + IS_IN);
			s32 look = EVERYBODYS_GOLF_IS_SHOWN | (is_now ? EVERYBODYS_GOLF_IS_NOW : 0) | (is_in ? EVERYBODYS_GOLF_IS_IN : 0);
			if (mode == MATCH || mode == VERSUS)
			{
				look |= EVERYBODYS_GOLF_IS_MATCH;
				out[EVERYBODYS_GOLF_SCORE] = m.Read<s32>(D.holes_up + number * HOLES_UP_SIZE);
			}
			else
			{
				out[EVERYBODYS_GOLF_SCORE] = m.Read<s16>(card + STROKES) - m.Read<s16>(card + PAR_SO_FAR);
				if (mode == TOURNAMENT && hole >= 2)
					out[EVERYBODYS_GOLF_RANK] = m.Read<s32>(part + 0xc0);
			}

			// One that waits has the number of the stroke that he plays next.
			const s32 strokes = m.Read<s16>(card + ON_HOLES + hole * ON_HOLE_SIZE);
			const u32 player = PlayerOf<D>(m, round, number), state = player ? m.Object(player + D.state) : 0;
			const bool plays_next = !is_now && !is_in && state && !m.Read<u8>(state + HAS_HIT) && !m.Read<u8>(player + IS_HITTING);
			out[EVERYBODYS_GOLF_STROKES] = strokes && plays_next ? strokes + 1 : strokes;

			// Those of the computer's players are not on the screen in a match.
			const u32 kind = m.Read(D.players + number * PLAYER_SIZE);
			const bool is_hidden = mode == VERSUS && !m.Read<u8>(D.shows_all_points) && !(kind & 8) && kind & 1;
			if (m.Read<u8>(round + HAS_POINTS) && !is_in && !is_hidden)
				look |= EVERYBODYS_GOLF_HAS_POINTS;
			out[EVERYBODYS_GOLF_POINTS] = m.Read<s32>(card + POINTS);
			out[EVERYBODYS_GOLF_LOOK] = look;
		}

		s32 SceneOf(const Memory& m, const Parts& parts, s32 last);

		template <const Disc& D>
		bool ReadGolf(const Memory& m, Frame& f)
		{
			const Parts parts = PartsOf<D>(m);
			const u32 round = m.Object(D.round), view = m.Object(D.view), clubs = m.Object(D.clubs), bag = clubs ? m.Object(clubs + 0x48) : 0;
			if (!parts.hole || !parts.club || !round || !view || !bag || m.Read<u8>(D.off) || m.Read<u8>(D.mode) == POINTS_ROUND)
				return false;
			if (m.Read(view + VIEW_KIND) == 2 && m.Read<u8>(view + VIEW_IS_FREE))
				return false;
			const u32 course = m.Read(D.course), hole = m.Read(D.hole_number), club = m.Read<u8>(bag + 0x41);
			if (course >= COURSES || hole < 1 || hole > HOLES || club >= EVERYBODYS_GOLF_CLUBS)
				return false;

			s32* out = &f[Points];
			s32 shown = 0;
			if (IsShown(m, parts.hole))
			{
				shown |= EVERYBODYS_GOLF_HAS_HOLE;
				out[EVERYBODYS_GOLF_HOLE] = s32(hole);
				const u32 at = course * COURSE_SIZE + hole * HOLE_SIZE;
				out[EVERYBODYS_GOLF_PAR] = m.Read<s32>(D.handicaps + 4 + at);
				// Only before the round goes on.
				out[EVERYBODYS_GOLF_HANDICAP] = m.Read<u8>(round + HAS_POINTS) ? 0 : m.Read<s32>(D.handicaps + at);
				out[EVERYBODYS_GOLF_LENGTH] = Whole(m.Read<float>(D.length) * YARDS + 0.99999f);
			}
			if (IsShown(m, parts.height))
			{
				shown |= EVERYBODYS_GOLF_HAS_HEIGHT;
				out[EVERYBODYS_GOLF_HEIGHT] = m.Read<s32>(D.height_text);
				out[EVERYBODYS_GOLF_HEIGHT + 1] = m.Read<s32>(D.height_text + 4);
			}
			if (IsShown(m, parts.wind))
			{
				shown |= EVERYBODYS_GOLF_HAS_WIND | (m.Read<u8>(parts.wind + WIND_IS_SECRET) ? EVERYBODYS_GOLF_WIND_IS_SECRET : 0);
				out[EVERYBODYS_GOLF_WIND] = m.Read<s32>(D.wind_speed);
				out[EVERYBODYS_GOLF_WIND_ANGLE] = WindAngle<D>(m);
			}
			const bool putts = club == EVERYBODYS_GOLF_PUTTER;
			const float scale = putts ? (D.feet ? FEET : 1.0f) : YARDS;
			if (IsShown(m, parts.club))
			{
				shown |= EVERYBODYS_GOLF_HAS_CLUB;
				out[EVERYBODYS_GOLF_CLUB] = s32(club);
				out[EVERYBODYS_GOLF_RANGE] = Whole(m.Read<float>(D.range) * scale + 0.5f);
				const u8 moment = m.Read<u8>(D.left_moment);
				if (!m.Read<u8>(m.Object(D.display) + HIDES_LEFT) && (m.Read<u8>(D.shows_left) || moment == 1 || moment == 2))
				{
					shown |= EVERYBODYS_GOLF_HAS_LEFT;
					std::tie(out[EVERYBODYS_GOLF_LEFT], out[EVERYBODYS_GOLF_LEFT_UNIT]) = LeftOf<D>(m, putts);
				}
			}
			if (IsShown(m, parts.flight))
			{
				shown |= EVERYBODYS_GOLF_HAS_FLIGHT;
				out[EVERYBODYS_GOLF_FLIGHT] = Whole(m.Read<float>(parts.flight + FLOWN) * scale * 100);
			}
			for (u32 i = 0; i < EVERYBODYS_GOLF_PLAYERS; i++)
			{
				if (!IsShown(m, parts.players[i]) || m.Read<u8>(D.players_off))
					continue;
				ReadPlayer<D>(m, parts.players[i], round, out + EVERYBODYS_GOLF_PLAYERS_FIRST + i * EVERYBODYS_GOLF_PLAYER_VALUES);
				shown |= EVERYBODYS_GOLF_HAS_PLAYERS;
			}
			if (!shown)
				return false;
			out[EVERYBODYS_GOLF_PARTS] = shown;
			f[Scene] = SceneOf(m, parts, f[Scene]);
			return true;
		}

		// ---- The pictures ----

		constexpr u32 MARK_BITS = 10;

		/// The texture of one of a part's pictures.
		u32 PictureOf(const Memory& m, u32 part, u32 at)
		{
			const u32 picture = part ? m.Object(part + at) : 0, holder = picture ? m.Object(picture + 0xc) : 0;
			return holder ? m.Object(holder + 8) : 0;
		}

		/// A texture has a list of what goes to the GS: its picture in one transfer or two, and then its palette.
		bool FindSent(const Memory& m, u32 picture, int wide, u32 transfer, u32 palette, Texture& texture)
		{
			constexpr u32 IS_DATA = 3, TRANSFER_SIZE = 0x80, DATA = 0x70;
			const u32 sent = picture ? m.Object(picture + 0xc) : 0, list = sent ? m.Read(sent + 8) & 0x0fffffff : 0;
			if (!list || m.Read<s32>(picture + 0x30) != wide || m.Read<s32>(picture + 0x34) != texture.height)
				return false;
			const u32 pixels = list + transfer * TRANSFER_SIZE + DATA, colours = list + palette * TRANSFER_SIZE + DATA;
			if (m.Read(pixels) >> 28 != IS_DATA || m.Read(colours) >> 28 != IS_DATA)
				return false;
			texture.pixels = m.Object(pixels + 4);
			texture.palette = m.Object(colours + 4);
			return texture.pixels.address && texture.palette.address;
		}

		/// Tells a picture of 64 rows from others that may come to the same place: a few bits of where it is and of its palette. Nothing
		/// while the game does not have it.
		std::optional<u32> MarkOf(const Memory& m, u32 picture, int wide, u32 palette)
		{
			constexpr u32 COLOURS = 8, APART = 0x7c;
			Texture sent{"", wide, 64, 8, Layout::Sheet, 0, 0};
			if (!FindSent(m, picture, wide, 0, palette, sent))
				return std::nullopt;
			u32 mark = sent.pixels.address;
			for (u32 i = 0; i < COLOURS; i++)
				mark = mark * 31 + m.Read(sent.palette.address + 4 + i * APART);
			return (mark * 0x9e3779b1) >> (32 - MARK_BITS);
		}

		/// The clubs are those of who plays, and the faces those of the players. Each has some bits of the scene, whether it is on the
		/// screen or not. Those of one that the game does not have now, as between two holes, stay as in the last scene.
		s32 SceneOf(const Memory& m, const Parts& parts, s32 last)
		{
			const std::optional<u32> marks[] = {MarkOf(m, PictureOf(m, parts.club, 0x50), 192, 2), MarkOf(m, PictureOf(m, parts.players[0], 0x50), 64, 1),
				MarkOf(m, PictureOf(m, parts.players[1], 0x50), 64, 1)};
			u32 scene = 1u << std::size(marks) * MARK_BITS; // never 0, which is no scene
			for (u32 i = 0; i < std::size(marks); i++)
				scene |= marks[i].value_or(u32(last) >> i * MARK_BITS & ((1u << MARK_BITS) - 1)) << i * MARK_BITS;
			return s32(scene);
		}

		template <const Disc& D>
		bool FindFont(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			return FindSent(m, PictureOf(m, PartsOf<D>(m).hole, 0x50), 512, 0, 1, texture);
		}

		template <const Disc& D, u32 PLAYER, u32 AT>
		bool FindPlayer(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			return FindSent(m, PictureOf(m, PartsOf<D>(m).players[PLAYER], AT), texture.width, 0, 1, texture);
		}

		/// The wood and the iron come first, and then the putter.
		template <const Disc& D, u32 TRANSFER>
		bool FindClub(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			return FindSent(m, PictureOf(m, PartsOf<D>(m).club, 0x50), 192, TRANSFER, 2, texture);
		}

		template <const Disc& D>
		constexpr Texture GOLF_TEXTURES[] = {
			{"font", 512, 512, 4, Layout::Sheet, 0, 0, 0, 0, 0, FindFont<D>},
			{"ring", 128, 64, 8, Layout::Sheet, 0, 0, 0, 0, 0, FindPlayer<D, 0, 0x54>},
			{"face 0", 64, 64, 8, Layout::Upload32, 0, 0, 0, 0, 0, FindPlayer<D, 0, 0x50>},
			{"face 1", 64, 64, 8, Layout::Upload32, 0, 0, 0, 0, 0, FindPlayer<D, 1, 0x50>},
			{"clubs", 128, 64, 8, Layout::Sheet, 0, 0, 0, 0, 0, FindClub<D, 0>},
			{"putter", 64, 64, 8, Layout::Upload32, 0, 0, 0, 0, 0, FindClub<D, 1>},
		};

		template <const Disc& D>
		constexpr Panel GOLF_PANEL = {
			.read = ReadGolf<D>,
			.memory = GOLF_TEXTURES<D>,
			.switches = GolfSwitches<D>,
			.side_by_side = true, // a picture that is gone for a while keeps its part of the last scene
		};
	} // namespace

	constexpr Panel EverybodysGolf4Panel = GOLF_PANEL<KOREA>;
	constexpr Panel HotShotsGolfForePanel = GOLF_PANEL<USA>;
} // namespace GamePanels

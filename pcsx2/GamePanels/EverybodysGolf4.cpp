// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Everybody's Golf 4, the Korean disc with English text.

#include "GamePanels/Panel.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <tuple>
#include <utility>

namespace GamePanels
{
	namespace
	{
		// ---- The parts of the display ----

		/// The display and the first of its parts, each of which leads to the next.
		constexpr u32 DISPLAY = 0x60d1f8, FIRST = 0x20, NEXT = 0x28, MOST_PARTS = 64;

		/// Each part has the table of its methods, and says whether it is on the screen.
		constexpr u32 METHODS = 0x30, VISIBLE = 0x41;
		constexpr u32 HOLE_PART = 0x1838a0, HEIGHT_PART = 0x183b70, WIND_PART = 0x1837b0, PLAYER_PART = 0x183850, CLUB_PART = 0x183800, FLIGHT_PART = 0x183b20;

		/// The method that draws, and one that does nothing.
		constexpr u32 DRAW = 0x18, NOTHING = 0x1279c0;

		bool IsShown(const Memory& m, u32 part) { return part && m.Read<u8>(part + VISIBLE); }

		struct Parts
		{
			u32 hole = 0, height = 0, wind = 0, club = 0, flight = 0;
			std::array<u32, EVERYBODYS_GOLF_PLAYERS> players{};
			bool has_more_players = false; // on the screen than there are places for on the page
		};

		/// All parts, also those that are not on the screen now.
		Parts PartsOf(const Memory& m)
		{
			Parts all;
			const u32 display = m.Object(DISPLAY);
			u32 part = display ? m.Object(display + FIRST) : 0, players = 0;
			for (u32 i = 0; part && i < MOST_PARTS; i++, part = m.Object(part + NEXT))
			{
				switch (m.Read(part + METHODS))
				{
					case HOLE_PART: all.hole = part; break;
					case HEIGHT_PART: all.height = part; break;
					case WIND_PART: all.wind = part; break;
					case CLUB_PART: all.club = part; break;
					case FLIGHT_PART: all.flight = part; break;
					case PLAYER_PART:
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

		std::vector<Switch> GolfSwitches(const Memory& m)
		{
			constexpr u32 ALL = ~0u;
			// One method draws all of the players, so with a third one the game has to draw them.
			const u32 players = Bit(Item::Score) | (PartsOf(m).has_more_players ? Bit(Item::Other) : 0);
			const Switch draws[] = {
				{Bit(Item::Goal), HOLE_PART + DRAW, ALL, NOTHING, 0x552ec0},
				{Bit(Item::Altitude), HEIGHT_PART + DRAW, ALL, NOTHING, 0x54ae60},
				{Bit(Item::Compass), WIND_PART + DRAW, ALL, NOTHING, 0x557530},
				{players, PLAYER_PART + DRAW, ALL, NOTHING, 0x553900},
				{Bit(Item::Weapon), CLUB_PART + DRAW, ALL, NOTHING, 0x556730},
				{Bit(Item::Speed), FLIGHT_PART + DRAW, ALL, NOTHING, 0x54c140},
			};
			return FixedSwitches(m, draws);
		}

		// ---- The round ----

		/// Set while the display is off, for instance during the score card.
		constexpr u32 IS_OFF = 0x60aaca, ARE_PLAYERS_OFF = 0x60aa43;
		constexpr u32 VIEW = 0x60dca0, VIEW_KIND = 0x90, VIEW_IS_FREE = 0xf6;

		constexpr u32 COURSE = 0x4824b0, HOLE = 0x4824b4, LENGTH = 0x4823e8;
		constexpr u32 HANDICAPS = 0x45c710, PARS = HANDICAPS + 4, COURSE_SIZE = 152, HOLE_SIZE = 8, COURSES = 32, HOLES = 18;
		constexpr u32 HEIGHT_TEXT = 0x60d210, WIND = 0x60aab8, WIND_FROM = 0x60aab4, WIND_IS_SECRET = 0x50, CAMERA = 0x4497c0;
		constexpr u32 YARDS_LEFT = 0x60a988, METRES_LEFT = 0x60a98c, RANGE = 0x60aa4c, CLUBS = 0x60db60, FLOWN = 0x50;
		constexpr u32 HIDES_LEFT = 0x69, SHOWS_LEFT = 0x46305f, LEFT_MOMENT = 0x60aa58;
		constexpr float YARDS = 1.0936f;

		constexpr u32 ROUND = 0x60acd0, EVERYONE = 0x40, NOW = 0x44, NUMBER = 0x1150, HAS_POINTS = 0x1cd, STATE = 0x129c, HAS_HIT = 0x1d0, IS_HITTING = 0x7f8;
		constexpr u32 MODE = 0x463051, MATCH = 1, TOURNAMENT = 2, VERSUS = 4, POINTS_ROUND = 7, SHOWS_ALL_POINTS = 0x463060;
		constexpr u32 PLAYERS = 0x4630a8, PLAYER_SIZE = 56, PLAYER_MOST = 8;

		/// What each player has done in the round.
		constexpr u32 CARDS = 0x45b860, CARD_SIZE = 888, STROKES = 4, PAR_SO_FAR = 6, ON_HOLES = 4, ON_HOLE_SIZE = 40, IS_IN = 0x35c, POINTS = 0x364;
		constexpr u32 HOLE_OF_ROUND = 0x60a7b4, HOLES_UP = 0x45c650, HOLES_UP_SIZE = 76;

		s32 Whole(float value) { return value > -1e6f && value < 1e6f ? s32(value) : 0; }

		/// What is left to the hole, as the game rounds it for the putter and for the other clubs.
		std::pair<s32, s32> LeftOf(const Memory& m, bool putts)
		{
			const float yards = m.Read<float>(YARDS_LEFT), metres = m.Read<float>(METRES_LEFT);
			if (!putts)
				return yards < 54.864f ? std::pair(Whole(yards * 10), s32(EVERYBODYS_GOLF_YARD_TENTHS)) : std::pair(Whole(yards), s32(EVERYBODYS_GOLF_YARDS));
			if (metres < 1)
				return {Whole(metres * 100), EVERYBODYS_GOLF_CENTIMETRES};
			return metres < 10 ? std::pair(Whole(metres * 10), s32(EVERYBODYS_GOLF_METRE_TENTHS)) : std::pair(Whole(metres), s32(EVERYBODYS_GOLF_METRES));
		}

		/// Where the wind blows to on the screen, in tenths of a degree clockwise from ahead.
		s32 WindAngle(const Memory& m)
		{
			const float camera = std::atan2(m.Read<float>(CAMERA + 0x20), m.Read<float>(CAMERA + 0x28)) * 180 / std::numbers::pi_v<float>;
			const float angle = m.Read<float>(WIND_FROM) - camera;
			return std::isfinite(angle) && std::abs(angle) < 1e4f ? (s32(std::lround(angle * 10)) % 3600 + 3600) % 3600 : 0;
		}

		u32 PlayerOf(const Memory& m, u32 round, u32 number)
		{
			const u32 all = m.Object(round + EVERYONE), list = all ? m.Object(all + 8) : 0, count = all ? m.Read(all + 4) : 0;
			for (u32 i = 0; list && i < std::min(count, PLAYER_MOST); i++)
			{
				if (const u32 player = m.Object(list + i * 4); player && m.Read(player + NUMBER) == number)
					return player;
			}
			return 0;
		}

		void ReadPlayer(const Memory& m, u32 part, u32 round, s32* out)
		{
			const u32 number = m.Read(part + 0x80), hole = m.Read(HOLE_OF_ROUND);
			if (number >= PLAYER_MOST || hole > HOLES)
				return;
			const u32 card = CARDS + number * CARD_SIZE, mode = m.Read<u8>(MODE), now = m.Object(round + NOW);
			const bool is_now = now && m.Read(now + NUMBER) == number, is_in = m.Read<u8>(card + IS_IN);
			s32 look = EVERYBODYS_GOLF_IS_SHOWN | (is_now ? EVERYBODYS_GOLF_IS_NOW : 0) | (is_in ? EVERYBODYS_GOLF_IS_IN : 0);
			if (mode == MATCH || mode == VERSUS)
			{
				look |= EVERYBODYS_GOLF_IS_MATCH;
				out[EVERYBODYS_GOLF_SCORE] = m.Read<s32>(HOLES_UP + number * HOLES_UP_SIZE);
			}
			else
			{
				out[EVERYBODYS_GOLF_SCORE] = m.Read<s16>(card + STROKES) - m.Read<s16>(card + PAR_SO_FAR);
				if (mode == TOURNAMENT && hole >= 2)
					out[EVERYBODYS_GOLF_RANK] = m.Read<s32>(part + 0xc0);
			}

			// One that waits has the number of the stroke that he plays next.
			const s32 strokes = m.Read<s16>(card + ON_HOLES + hole * ON_HOLE_SIZE);
			const u32 player = PlayerOf(m, round, number), state = player ? m.Object(player + STATE) : 0;
			const bool plays_next = !is_now && !is_in && state && !m.Read<u8>(state + HAS_HIT) && !m.Read<u8>(player + IS_HITTING);
			out[EVERYBODYS_GOLF_STROKES] = strokes && plays_next ? strokes + 1 : strokes;

			// Those of the computer's players are not on the screen in a match.
			const u32 kind = m.Read(PLAYERS + number * PLAYER_SIZE);
			const bool is_hidden = mode == VERSUS && !m.Read<u8>(SHOWS_ALL_POINTS) && !(kind & 8) && kind & 1;
			if (m.Read<u8>(round + HAS_POINTS) && !is_in && !is_hidden)
				look |= EVERYBODYS_GOLF_HAS_POINTS;
			out[EVERYBODYS_GOLF_POINTS] = m.Read<s32>(card + POINTS);
			out[EVERYBODYS_GOLF_LOOK] = look;
		}

		s32 SceneOf(const Memory& m, const Parts& parts, s32 last);

		bool ReadGolf(const Memory& m, Frame& f)
		{
			const Parts parts = PartsOf(m);
			const u32 round = m.Object(ROUND), view = m.Object(VIEW), clubs = m.Object(CLUBS), bag = clubs ? m.Object(clubs + 0x48) : 0;
			if (!parts.hole || !parts.club || !round || !view || !bag || m.Read<u8>(IS_OFF) || m.Read<u8>(MODE) == POINTS_ROUND)
				return false;
			if (m.Read(view + VIEW_KIND) == 2 && m.Read<u8>(view + VIEW_IS_FREE))
				return false;
			const u32 course = m.Read(COURSE), hole = m.Read(HOLE), club = m.Read<u8>(bag + 0x41);
			if (course >= COURSES || hole < 1 || hole > HOLES || club >= EVERYBODYS_GOLF_CLUBS)
				return false;

			s32* out = &f[Points];
			s32 shown = 0;
			if (IsShown(m, parts.hole))
			{
				shown |= EVERYBODYS_GOLF_HAS_HOLE;
				out[EVERYBODYS_GOLF_HOLE] = s32(hole);
				const u32 at = course * COURSE_SIZE + hole * HOLE_SIZE;
				out[EVERYBODYS_GOLF_PAR] = m.Read<s32>(PARS + at);
				// Only before the round goes on.
				out[EVERYBODYS_GOLF_HANDICAP] = m.Read<u8>(round + HAS_POINTS) ? 0 : m.Read<s32>(HANDICAPS + at);
				out[EVERYBODYS_GOLF_LENGTH] = Whole(m.Read<float>(LENGTH) * YARDS + 0.99999f);
			}
			if (IsShown(m, parts.height))
			{
				shown |= EVERYBODYS_GOLF_HAS_HEIGHT;
				out[EVERYBODYS_GOLF_HEIGHT] = m.Read<s32>(HEIGHT_TEXT);
				out[EVERYBODYS_GOLF_HEIGHT + 1] = m.Read<s32>(HEIGHT_TEXT + 4);
			}
			if (IsShown(m, parts.wind))
			{
				shown |= EVERYBODYS_GOLF_HAS_WIND | (m.Read<u8>(parts.wind + WIND_IS_SECRET) ? EVERYBODYS_GOLF_WIND_IS_SECRET : 0);
				out[EVERYBODYS_GOLF_WIND] = m.Read<s32>(WIND);
				out[EVERYBODYS_GOLF_WIND_ANGLE] = WindAngle(m);
			}
			const bool putts = club == EVERYBODYS_GOLF_PUTTER;
			if (IsShown(m, parts.club))
			{
				shown |= EVERYBODYS_GOLF_HAS_CLUB;
				out[EVERYBODYS_GOLF_CLUB] = s32(club);
				out[EVERYBODYS_GOLF_RANGE] = Whole(m.Read<float>(RANGE) * (putts ? 1 : YARDS) + 0.5f);
				const u8 moment = m.Read<u8>(LEFT_MOMENT);
				if (!m.Read<u8>(m.Object(DISPLAY) + HIDES_LEFT) && (m.Read<u8>(SHOWS_LEFT) || moment == 1 || moment == 2))
				{
					shown |= EVERYBODYS_GOLF_HAS_LEFT;
					std::tie(out[EVERYBODYS_GOLF_LEFT], out[EVERYBODYS_GOLF_LEFT_UNIT]) = LeftOf(m, putts);
				}
			}
			if (IsShown(m, parts.flight))
			{
				shown |= EVERYBODYS_GOLF_HAS_FLIGHT;
				out[EVERYBODYS_GOLF_FLIGHT] = Whole(m.Read<float>(parts.flight + FLOWN) * (putts ? 1 : YARDS) * 100);
			}
			for (u32 i = 0; i < EVERYBODYS_GOLF_PLAYERS; i++)
			{
				if (!IsShown(m, parts.players[i]) || m.Read<u8>(ARE_PLAYERS_OFF))
					continue;
				ReadPlayer(m, parts.players[i], round, out + EVERYBODYS_GOLF_PLAYERS_FIRST + i * EVERYBODYS_GOLF_PLAYER_VALUES);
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

		bool FindFont(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			return FindSent(m, PictureOf(m, PartsOf(m).hole, 0x50), 512, 0, 1, texture);
		}

		template <u32 PLAYER, u32 AT>
		bool FindPlayer(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			return FindSent(m, PictureOf(m, PartsOf(m).players[PLAYER], AT), texture.width, 0, 1, texture);
		}

		/// The wood and the iron come first, and then the putter.
		template <u32 TRANSFER>
		bool FindClub(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			return FindSent(m, PictureOf(m, PartsOf(m).club, 0x50), 192, TRANSFER, 2, texture);
		}

		constexpr Texture GOLF_TEXTURES[] = {
			{"font", 512, 512, 4, Layout::Sheet, 0, 0, 0, 0, 0, FindFont},
			{"ring", 128, 64, 8, Layout::Sheet, 0, 0, 0, 0, 0, FindPlayer<0, 0x54>},
			{"face 0", 64, 64, 8, Layout::Upload32, 0, 0, 0, 0, 0, FindPlayer<0, 0x50>},
			{"face 1", 64, 64, 8, Layout::Upload32, 0, 0, 0, 0, 0, FindPlayer<1, 0x50>},
			{"clubs", 128, 64, 8, Layout::Sheet, 0, 0, 0, 0, 0, FindClub<0>},
			{"putter", 64, 64, 8, Layout::Upload32, 0, 0, 0, 0, 0, FindClub<1>},
		};
	} // namespace

	constexpr Panel EVERYBODYS_GOLF_4_PANEL = {
		.read = ReadGolf,
		.memory = GOLF_TEXTURES,
		.switches = GolfSwitches,
		.side_by_side = true, // a picture that is gone for a while keeps its part of the last scene
	};
} // namespace GamePanels

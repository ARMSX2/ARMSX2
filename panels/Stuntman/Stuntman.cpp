// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Stuntman, the US disc. The scene that is played is one object with a list of everything that its script is made of, and the
// parts of the display are in it. Where they stand on the screen is fixed data that the game only reads.

#include "GamePanels/StuntmanFrame.h"
#include "panels/Stuntman/Layout.h"
#include "GamePanels/Enlarge.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string_view>
#include <vector>

namespace GamePanels
{
	using Enlarge::Edge;
	using Enlarge::Image;
	using Enlarge::Pixel;

	namespace
	{
		constexpr u32 GAME = 0x266130, CAR = 0x267464, COUNTDOWN = 0x266580, SHOWS_DISPLAY = 0x26b71c, SCREEN = 0x26b754;
		constexpr u32 LEVEL = 0x315118, OWN_LEVEL = 0x315120; // the level's number, and whether it is one that a player has built
		constexpr u32 LEVELS = 0x269b70, LEVEL_SIZE = 0x54, LEVEL_FLAGS = 8, WITHOUT_CLOCK = 2;
		constexpr u32 NEEDED = 0x27b260, CAREER_LEVELS = 20;
		constexpr u32 NAMES = 0x266e38;

		// The tables of functions of the objects that the display is made from.
		constexpr u32 IS_SCENE = 0x27afe8, IS_SCORE = 0x27b768, IS_TASK = 0x27b5f0;
		constexpr u32 CARS[] = {0x2889f0, 0x286218}; // a car, and one in an arena that the player has built
		constexpr u32 SCREENS[] = {0x283868, 0x283cb0, 0x284100}; // the screens of a film, of an arena that the player has built, and of a driving game

		// In the scene, in its score, in its clock and in what counts down.
		constexpr u32 CLOCK = 4, PARTS = 0x18, IS_PLAYED = 0x30, NAMED_CAR = 0x48, PART_LIST = 0x4c, KIND = 0x2d4, NUMBER = 0x2e8;
		constexpr u32 STUNTS = 0x2fc, STUNT_LIST = 0x300, REACHED = 0x304, SIGNS = 0x1790;
		constexpr u32 STARTED = 4, NOW = 8, LIMIT = 0x10;
		constexpr u32 COUNTS = 0, COUNT_SHOWS = 4, FRAMES_LEFT = 0x14;
		constexpr u32 STUNT_SIZE = 0x10, SHARE = 0, STATE = 0xc;
		constexpr u32 DAMAGE = 0x1a8, SPEED = 0x1e0, GAS = 0x334, BRAKE = 0x338; // in a car

		constexpr u32 MOST_PARTS = 600;
		constexpr s32 FRAMES = 60; // to a second

		enum class Kind : u32
		{
			Career = 1,
			DrivingGame = 2,
			OwnArena = 3, // what the player has built
		};

		struct Take
		{
			u32 at, car, clock;
			Kind kind;
		};

		template <size_t N>
		bool IsOneOf(const Memory& m, u32 object, const u32 (&classes)[N])
		{
			return std::ranges::find(classes, m.Read(object)) != std::end(classes);
		}

		/// The conditions under which the game draws its display. What it does is a stack of screens, and the scene that is played is the
		/// last of them until a menu or the message after a failed take lies on it. A replay is a scene that nobody plays. Behind the poster
		/// the scene already runs for a second.
		std::optional<Take> FindTake(const Memory& m)
		{
			const u32 game = m.Object(GAME), scene = game ? m.Object(game + 0x9c) : 0, car = m.Object(CAR), screen = m.Object(SCREEN);
			if (!IsOneOf(m, screen + 0x10, SCREENS) || m.Read(scene) != IS_SCENE || !m.Read(scene + IS_PLAYED) || !IsOneOf(m, car, CARS) || !m.Read(SHOWS_DISPLAY))
				return {};
			const Take t = {scene, car, m.Object(scene + CLOCK), m.Read<Kind>(scene + KIND)};
			if (m.Read<s32>(t.clock + NOW) < FRAMES)
				return {};
			if (t.kind != Kind::Career && t.kind != Kind::DrivingGame && t.kind != Kind::OwnArena)
				return {};
			return t;
		}

		/// As the game writes a time: the last of the 60 frames of a second is .99.
		s32 Hundredths(s64 frames)
		{
			const s32 all = static_cast<s32>(std::clamp<s64>(frames, 0, 359999)), part = all % FRAMES;
			return all / FRAMES * 100 + (part == FRAMES - 1 ? 99 : part * 5 / 3);
		}

		s32 Thousandths(float part) { return part > 0 ? static_cast<s32>(std::lround(std::min(part, 1.0f) * 1000)) : 0; }

		bool ReadCar(const Memory& m, const Take& t, Frame& f)
		{
			StuntmanFrame panel{f};
			constexpr float miles = 2.2374f; // an hour, for a metre a second
			const float speed = std::abs(m.Read<float>(t.car + SPEED)) * miles, gas = m.Read<float>(t.car + GAS), brake = m.Read<float>(t.car + BRAKE);
			if (!(speed >= 0 && speed < 100000) || !std::isfinite(gas) || !std::isfinite(brake))
				return false;
			panel.miles() = 1;
			panel.speed() = std::min(static_cast<s32>(speed), 999);
			// The two bows of the dial. Backwards is less than no gas, and the game has it on the bow of the brake.
			const auto pressed = [](float pedal) { return Thousandths((pedal - 0.1f) / 0.9f); };
			panel.throttle() = pressed(gas);
			panel.brake() = std::min(pressed(brake) + pressed(-gas), 1000);
			// The game shows the damage of the car that the scene names, if it does.
			const u32 handle = m.Object(t.at + NAMED_CAR), car = handle ? m.Object(handle) : 0;
			const float damage = m.Read<float>(car + DAMAGE);
			if (IsOneOf(m, car, CARS) && damage >= 0)
			{
				panel.shown() |= STUNTMAN_DAMAGE;
				panel.condition() = 1000 - Thousandths(damage);
			}
			return true;
		}

		/// Frames since "Action".
		s64 Elapsed(const Memory& m, const Take& t) { return s64{m.Read<s32>(t.clock + NOW)} - m.Read<s32>(t.clock + STARTED); }

		void ReadTimes(const Memory& m, const Take& t, Frame& f)
		{
			StuntmanFrame panel{f};
			const u32 level = m.Read(LEVEL), left = m.Object(COUNTDOWN);
			const bool without = !m.Read(OWN_LEVEL) && level < 100 && m.Read(LEVELS + level * LEVEL_SIZE + LEVEL_FLAGS) & WITHOUT_CLOCK;
			if (!without)
			{
				const s64 limit = m.Read<s32>(t.clock + LIMIT), gone = Elapsed(m, t);
				panel.shown() |= STUNTMAN_CLOCK;
				panel.lapTime() = Hundredths(limit ? limit - gone : gone) * 10;
			}
			if (left && m.Read(left + COUNTS) && m.Read(left + COUNT_SHOWS))
			{
				panel.shown() |= STUNTMAN_COUNTDOWN;
				panel.timeLeft() = Hundredths(m.Read<s32>(left + FRAMES_LEFT));
			}
		}

		bool ReadStunts(const Memory& m, const Take& t, Frame& f)
		{
			StuntmanFrame panel{f};
			constexpr u32 scored = 2, scoring = 4, missed = 8, active = 0x10;
			const u32 count = m.Read(t.at + STUNTS), list = count ? m.Object(t.at + STUNT_LIST) : 0, level = m.Read(LEVEL);
			const s32 reached = m.Read<s32>(t.at + REACHED);
			if (!count)
				return true;
			if (!list || count > StuntmanFrame::STUNTS || reached < 0 || reached > 100 || level >= CAREER_LEVELS)
				return false;
			panel.stuntmanStunts() = static_cast<s32>(count);
			panel.stuntmanNeeded() = std::clamp(m.Read<s32>(NEEDED + level * 4), 0, 100);
			panel.score() = reached;
			for (u32 i = 0; i < count; i++)
			{
				const u32 stunt = list + i * STUNT_SIZE, state = m.Read(stunt + STATE), share = m.Read(stunt + SHARE);
				if (share > 100)
					return false;
				const u32 look = state & (scored | scoring) ? StuntmanFrame::DONE : state & missed ? StuntmanFrame::MISSED : state & active ? StuntmanFrame::ACTIVE : 0;
				panel.setShare(i, share);
				panel.setState(i, look);
			}
			// Every stunt has a part of the script that scores it, and that one names the sign in the street. The sign gets a number when
			// the display shows it for the first time.
			const u32 parts = m.Object(t.at + PART_LIST);
			for (u32 i = 0; i < std::min(m.Read(t.at + PARTS), MOST_PARTS); i++)
			{
				const u32 part = m.Object(parts + i * 4), score = m.Object(part + 0x14);
				if (m.Read(score) != IS_SCORE)
					continue;
				const u32 stunt = m.Read(score + 0x20), handle = m.Object(score + 0x1c), task = m.Object(handle);
				if (stunt >= count || m.Read(task) != IS_TASK || !m.Read(task + 0x30))
					continue;
				const u32 looks = m.Read(task + 0x28);
				const u32 icon = m.Read(task + 0x48);
				if (icon >= STUNTMAN_ICONS)
					continue;
				panel.setIcon(stunt, panel.icon(stunt) | (icon + 1));
				panel.setMirrored(stunt, panel.mirrored(stunt) || (looks & 4));
				panel.setUpright(stunt, panel.upright(stunt) || (looks & 8));
			}
			return true;
		}

		/// The sign in the upper right corner: what comes next, or what became of it.
		void ReadSign(const Memory& m, const Take& t, Frame& f)
		{
			StuntmanFrame panel{f};
			constexpr u32 signs = 4; // the number of the file with their pictures
			const u32 at = t.at + SIGNS + 8;
			const s32 state = m.Read<s32>(at + 0x14);
			// The next sign is already there before the game shows it, and has no number until then.
			if (!m.Read(at + 0xc) || m.Read(at + 0x18) != signs || state < -1 || state > 1)
				return;
			const u32 icon = m.Read(at + 0x1c);
			if (icon >= STUNTMAN_ICONS)
				return;
			panel.setSignIcon(icon + 1);
			panel.setSignMirrored(m.Read(at + 4));
			panel.setSignUpright(m.Read(at));
			panel.setSignState(state < 0 ? StuntmanFrame::MISSED : state ? StuntmanFrame::DONE : StuntmanFrame::ACTIVE);
		}

		/// Laps, gates or tokens, which the driving games write on the screen.
		void ReadGame(const Memory& m, const Take& t, Frame& f)
		{
			StuntmanFrame panel{f};
			constexpr u32 TESTS = 0x314080;
			const auto number = [&](u32 at) { return std::clamp(m.Read<s32>(TESTS + at), 0, 999); };
			switch (static_cast<StuntmanTest>(m.Read(TESTS)))
			{
				case StuntmanTest::Tokens:
					panel.gate() = number(0x10);
					panel.gates() = number(0xc);
					break;
				case StuntmanTest::Gates:
					panel.gate() = number(0x30);
					panel.gates() = number(0x34);
					panel.stuntmanPenalty() = number(0x38);
					break;
				case StuntmanTest::Laps:
					panel.laps() = number(0x14);
					panel.lap() = std::min(number(0x20), panel.laps());
					panel.gate() = number(0x24);
					panel.gates() = number(0x1c);
					panel.bestLap() = Hundredths(m.Read<s32>(TESTS + 0x28)) * 10;
					panel.stuntmanLap() = Hundredths(Elapsed(m, t) - m.Read<s32>(TESTS + 0x2c)) * 10; // the moment on the clock at which the lap began
					break;
				default:
					return;
			}
			panel.event() = m.Read<s32>(TESTS);
		}

		/// By the game's own number of a scene, from FIRST_NUMBER on: the place of its name in the game's list, or -1, which scene of
		/// the film or which driving game it is, and whose poster it has.
		struct Title
		{
			s8 name;
			u8 number;
			StuntmanPoster poster;
		};
		constexpr u32 FIRST_NUMBER = 8;
		constexpr Title TITLES[] = {
			{-1, 1, StuntmanPoster::DrivingGames}, {-1, 2, StuntmanPoster::DrivingGames}, {-1, 3, StuntmanPoster::DrivingGames}, // precision
			{-1, 4, StuntmanPoster::DrivingGames}, {-1, 5, StuntmanPoster::DrivingGames},
			{-1, 1, StuntmanPoster::DrivingGames}, {-1, 2, StuntmanPoster::DrivingGames}, {-1, 3, StuntmanPoster::DrivingGames}, // speed
			{-1, 4, StuntmanPoster::DrivingGames}, {-1, 5, StuntmanPoster::DrivingGames}, {-1, 6, StuntmanPoster::DrivingGames},
			{-1, 1, StuntmanPoster::DrivingGames}, {-1, 2, StuntmanPoster::DrivingGames}, {-1, 3, StuntmanPoster::DrivingGames}, // stunts
			{5, 1, StuntmanPoster::Show1}, {9, 2, StuntmanPoster::Show2}, {14, 3, StuntmanPoster::Show3}, {18, 4, StuntmanPoster::Show4},
			{23, 5, StuntmanPoster::Show5},
			{0, 1, StuntmanPoster::London}, {1, 2, StuntmanPoster::London}, {2, 3, StuntmanPoster::London}, {3, 4, StuntmanPoster::London},
			{4, 5, StuntmanPoster::London},
			{6, 1, StuntmanPoster::Louisiana}, {7, 2, StuntmanPoster::Louisiana}, {8, 3, StuntmanPoster::Louisiana},
			{10, 1, StuntmanPoster::Bangkok}, {11, 2, StuntmanPoster::Bangkok}, {12, 3, StuntmanPoster::Bangkok}, {13, 4, StuntmanPoster::Bangkok},
			{15, 1, StuntmanPoster::Switzerland}, {16, 2, StuntmanPoster::Switzerland}, {-1, 0, StuntmanPoster::None}, {17, 3, StuntmanPoster::Switzerland},
			{19, 1, StuntmanPoster::Egypt}, {20, 2, StuntmanPoster::Egypt}, {21, 3, StuntmanPoster::Egypt}, {22, 4, StuntmanPoster::Egypt},
			{24, 1, StuntmanPoster::Monaco}, {25, 2, StuntmanPoster::Monaco}, {26, 3, StuntmanPoster::Monaco}, {27, 4, StuntmanPoster::Monaco},
			{28, 5, StuntmanPoster::Monaco},
			{-1, 0, StuntmanPoster::Constructor}, {-1, 7, StuntmanPoster::DrivingGames},
		};

		void ReadTitle(const Memory& m, const Take& t, Frame& f)
		{
			StuntmanFrame panel{f};
			const u32 number = m.Read(t.at + NUMBER) - FIRST_NUMBER;
			if (number >= std::size(TITLES))
				return;
			const Title& title = TITLES[number];
			panel.scene() = static_cast<s32>(title.poster);
			panel.level() = title.number;
			const u32 name = title.name < 0 ? 0 : m.Read(NAMES + title.name * 4);
			for (u32 i = 0; name && i < StuntmanFrame::NAME_SIZE * 4 - 1; i++)
			{
				const u8 letter = m.Read<u8>(name + i);
				if (letter < 0x20 || letter > 0x7e)
					break;
				panel.setLetter(i, letter);
			}
		}

		bool ReadStuntman(const Memory& m, Frame& f)
		{
			const std::optional<Take> t = FindTake(m);
			if (!t || !ReadCar(m, *t, f) || !ReadStunts(m, *t, f))
				return false;
			ReadTimes(m, *t, f);
			ReadSign(m, *t, f);
			if (t->kind == Kind::DrivingGame)
				ReadGame(m, *t, f);
			ReadTitle(m, *t, f);
			return true;
		}

		// ---- Pictures ------------------------------------------------------------------------------------------------------

		// The game's archive on the disc is one file, and these are files in it.
		constexpr Extent SIGN_FILE = {1570, 147624, 0x7ae54588}, DISPLAY_FILE = {1643, 225348, 0xdc6cdd57};
		constexpr Extent LETTER_FILE = {409803, 203920, 0x8633dfc1}, LETTER_TABLE = {409266, 2048, 0x5f598115};
		constexpr Extent POSTERS[] = {{189301, 263600, 0x67bb4a2b}, {189172, 263600, 0x70fa513c}, {188905, 263600, 0x0d5a7cd5}, {188776, 263600, 0x4b85ddb3},
			{189043, 263600, 0xa5523ee8}, {189559, 263600, 0xff73f352}, {188002, 263600, 0x8625eb23}, {188131, 263600, 0xde0964c4},
			{188260, 263600, 0x6f73ae76}, {188389, 263600, 0x3fac75e6}, {188518, 263600, 0x35af815f}, {189430, 263600, 0x305ae4b4},
			{188647, 263600, 0x3ac88659}};
		static_assert(std::size(POSTERS) == static_cast<size_t>(StuntmanPoster::Constructor));

		/// The rows of a picture with a byte for each pixel, which the game sends to the GS as one of half the width and height with
		/// four bytes for each. Some are narrower than the GS's own pages, which Layout::Upload does not take.
		Buffer Rows(Bytes sent, int width, int height)
		{
			Buffer rows(sent.size());
			for (int y = 0; y < height; y++)
			{
				const int swap = (y + 2) / 4 % 2 * 4, line = ((y & ~3) / 2 + y % 2) % 8;
				for (int x = 0; x < width; x++)
					rows[y * width + x] = sent[(y & ~15) * width + (x & ~15) * 2 + line * width * 2 + (x + swap) % 8 * 4 + y / 2 % 2 + x / 4 % 4 / 2 * 2];
			}
			return rows;
		}

		/// A picture of 256 colours in one of these files, whose checksum says that it is there.
		std::optional<Image> Unpack(Bytes file, u32 pixels, u32 palette, int width, int height, std::vector<u32>* as_it_is = nullptr)
		{
			Image image;
			const auto keep = [&](const char*, int w, int h, int, const std::vector<u32>& colours) {
				if (as_it_is)
					*as_it_is = colours;
				else
					image = Image(w, h, colours);
				return true;
			};
			const size_t size = size_t(width) * height;
			if (file.size() < pixels + size || file.size() < palette + 1024 ||
				!Decode({"", width, height, 8, Layout::Linear, 0, 0}, Rows(file.subspan(pixels, size), width, height), file.subspan(palette, 1024), keep))
				return {};
			return image;
		}

		/// Where a character or a sign is in its picture, and how far below the upper edge of its cell it begins.
		struct Cut
		{
			s32 left, top, width, height, down = 0;
		};

		/// Publishes parts of a picture as cells of one size in a row, so many times as large. Letters become white, to be coloured, and
		/// how light a pixel was says how solid it is.
		bool PublishCells(const Publish& publish, const char* name, const Image& from, const std::vector<Cut>& cuts, s32 width, s32 height, s32 larger)
		{
			const s32 row = static_cast<s32>(cuts.size()) * width * larger;
			std::vector<u32> cells(size_t(row) * height * larger, 0x00ffffff);
			for (size_t i = 0; i < cuts.size(); i++)
			{
				const Cut& cut = cuts[i];
				for (s32 y = 0; y < height * larger; y++)
				{
					for (s32 x = 0; x < width * larger; x++)
					{
						const std::array<float, 4> at = from.At((x + 0.5f) / larger - 0.5f + cut.left, (y + 0.5f) / larger - 0.5f + cut.top - cut.down, cut.left,
							cut.top, cut.left + cut.width, cut.top + cut.height);
						cells[size_t(y) * row + i * width * larger + x] = Pixel(1, 1, 1, Edge(at[1], larger));
					}
				}
			}
			return publish(name, row, height * larger, -1, cells);
		}

		bool PublishLetters(const SectorReader& read, const Publish& publish)
		{
			constexpr u32 PIXELS = 0x20b00, PALETTE = 0x20700, FIRST = 0x24, ENTRY = 8;
			constexpr s32 WIDTH = 24, HEIGHT = 32, ABOVE = 6; // a cell, and the rows of the font's lines above it
			const Buffer file = Read(read, LETTER_FILE), table = Read(read, LETTER_TABLE);
			const std::optional<Image> image = Unpack(file, PIXELS, PALETTE, 256, 256);
			if (!image || table.empty())
				return false;
			std::vector<Cut> cuts(STUNTMAN_LETTERS.size());
			for (size_t at = FIRST; at + ENTRY <= table.size(); at += ENTRY)
			{
				const u32 head = Word(&table[at]), place = Word(&table[at + 4]);
				const size_t cell = (head & 0xffff) < 128 ? STUNTMAN_LETTERS.find(static_cast<char>(head & 0xff)) : std::string_view::npos;
				if (cell != std::string_view::npos)
					cuts[cell] = {s32(place & 0xff), s32(place >> 8 & 0xff), s32(place >> 16 & 0xff), s32(place >> 24), s32(head >> 24) - ABOVE};
			}
			return PublishCells(publish, "letters", *image, cuts, WIDTH, HEIGHT, 2);
		}

		/// The signs, each in the three colours that the game gives them: what comes next, what was done and what was missed. The game
		/// draws them upside down, unless a sign says otherwise.
		bool PublishSigns(Bytes file, const Publish& publish)
		{
			constexpr u32 PIXELS = 0x2000, PALETTES = 0x1d000;
			constexpr s32 SIDE = 64, LARGER = 2, CELL = SIDE * LARGER, ROW = STUNTMAN_ICONS * CELL;
			constexpr std::array<std::array<float, 3>, 3> COLOURS = {{{1, 0.9f, 0}, {0.1f, 0.85f, 0.1f}, {1, 0.15f, 0.1f}}};
			std::vector<u32> cells(size_t(ROW) * CELL * COLOURS.size());
			for (u32 i = 0; i < STUNTMAN_ICONS; i++)
			{
				const std::optional<Image> sign = Unpack(file, PIXELS + i * SIDE * SIDE, PALETTES + i * 1024, SIDE, SIDE);
				if (!sign)
					return false;
				for (s32 y = 0; y < CELL; y++)
				{
					for (s32 x = 0; x < CELL; x++)
					{
						const std::array<float, 4> at = sign->At((x + 0.5f) / LARGER - 0.5f, (CELL - y - 0.5f) / LARGER - 0.5f, 0, 0, SIDE, SIDE);
						const float light = at[3] > 0.01f ? at[0] / at[3] : 0;
						for (size_t c = 0; c < COLOURS.size(); c++)
							cells[(c * CELL + y) * ROW + i * CELL + x] = Pixel(light * COLOURS[c][0], light * COLOURS[c][1], light * COLOURS[c][2], Edge(at[3], LARGER));
					}
				}
			}
			return publish("signs", ROW, CELL * static_cast<s32>(COLOURS.size()), -1, cells);
		}

		/// The digits of the clock and of the dial, and the car from above, once in white lines and once filled with red.
		bool PublishDisplay(Bytes file, const Publish& publish)
		{
			constexpr s32 CLOCK_WIDTH = 16, CLOCK_HEIGHT = 22, DIAL_WIDTH = 32, DIAL_HEIGHT = 36, CAR_WIDTH = 128, CAR_HEIGHT = 64, LARGER = 4;
			const std::optional<Image> clock = Unpack(file, 0x8d80, 0x34580, CLOCK_WIDTH, 256), dial = Unpack(file, 0xad80, 0x34980, DIAL_WIDTH, 512);
			if (!clock)
				return false; // no such file, and else all of it is there
			std::vector<Cut> hours, speeds;
			for (s32 i = 0; i < 11; i++)
				hours.push_back({0, i * CLOCK_HEIGHT, CLOCK_WIDTH, CLOCK_HEIGHT});
			for (s32 i = 0; i < 10; i++)
				speeds.push_back({0, i * DIAL_HEIGHT, DIAL_WIDTH, DIAL_HEIGHT});
			if (!PublishCells(publish, "clock", *clock, hours, CLOCK_WIDTH, CLOCK_HEIGHT, LARGER) ||
				!PublishCells(publish, "digits", *dial, speeds, DIAL_WIDTH, DIAL_HEIGHT, LARGER))
				return false;
			struct Look
			{
				const char* name;
				u32 pixels, palette;
			};
			for (const Look& look : {Look{"wreck", 0x24180, 0x35980}, Look{"car", 0x26180, 0x35d80}})
			{
				const std::optional<Image> car = Unpack(file, look.pixels, look.palette, CAR_WIDTH, CAR_HEIGHT);
				std::vector<u32> large(size_t(CAR_WIDTH) * CAR_HEIGHT * LARGER * LARGER);
				for (s32 i = 0; i < static_cast<s32>(large.size()); i++)
				{
					const s32 row = CAR_WIDTH * LARGER;
					const std::array<float, 4> at = car->At((i % row + 0.5f) / LARGER - 0.5f, (i / row + 0.5f) / LARGER - 0.5f, 0, 0, CAR_WIDTH, CAR_HEIGHT);
					if (at[3] > 0.01f)
						large[i] = Pixel(at[0] / at[3], at[1] / at[3], at[2] / at[3], Edge(at[3], LARGER));
				}
				if (!publish(look.name, CAR_WIDTH * LARGER, CAR_HEIGHT * LARGER, -1, large))
					return false;
			}
			return true;
		}

		bool PublishPoster(const SectorReader& read, s32 scene, const Publish& publish)
		{
			constexpr u32 PIXELS = 0x180, PALETTE = 0x40180;
			constexpr s32 SIDE = 512;
			if (scene < 1 || scene > static_cast<s32>(std::size(POSTERS)))
				return true;
			const Buffer file = Read(read, POSTERS[scene - 1]);
			std::vector<u32> poster;
			return Unpack(file, PIXELS, PALETTE, SIDE, SIDE, &poster) && publish("poster", SIDE, SIDE, -1, poster);
		}

		bool PublishStuntman(const SectorReader& read, s32 scene, const Publish& publish)
		{
			return PublishPoster(read, scene, publish) && PublishLetters(read, publish) && PublishSigns(Read(read, SIGN_FILE), publish) &&
				   PublishDisplay(Read(read, DISPLAY_FILE), publish);
		}

		// ---- The game's own display ----------------------------------------------------------------------------------------

		/// How far from the left each part of the display stands. The game only reads these numbers, and at 1000 all of it is outside.
		constexpr Switch Left(Item item, u32 address, u32 shown) { return {Bit(item), address, ~0u, 1000, shown, true}; }

		/// The first letter of what the driving games write. Without it they write nothing.
		constexpr Switch Text(u32 address, char first) { return {Bit(Item::Lap), address, 0xff, 0, static_cast<u8>(first), true}; }

		std::vector<Switch> StuntmanSwitches(const Memory& m)
		{
			static constexpr Switch words[] = {
				Left(Item::Clock, 0x266434, 0x16), // the clock
				Left(Item::Clock, 0x266538, 0x16), // what counts down, above it
				Left(Item::Speed, 0x266454, 0x17b),
				Left(Item::Energy, 0x2664d0, 0x209), // the car with its damage
				Left(Item::Score, 0x266508, 0xe),
				Text(0x287728, 'T'), Text(0x287740, 'G'), Text(0x287758, 'L'), Text(0x287770, 'T'), Text(0x287790, 'F'), Text(0x2877a8, 'F'),
			};
			return FixedSwitches(m, words);
		}
	} // namespace

	constexpr Panel StuntmanPanel = {
		.read = ReadStuntman,
		.memory = {},
		.disc = PublishStuntman,
		.switches = StuntmanSwitches,
	};
} // namespace GamePanels

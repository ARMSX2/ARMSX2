// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Call of Duty 3, the US and European discs. The compass has lists of
// what it shows, with the places on it that the game has worked out for this frame, and the page takes those: it cannot know more
// than the compass does.

#include "GamePanels/CallOfDuty3Frame.h"
#include "panels/CallOfDuty3/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <numbers>

namespace GamePanels
{
	namespace
	{
		// The two programs move the globals, method tables, draw functions and picture records in separate groups.
		struct Program
		{
			u32 data, tables, draw, sheet, nothing;
		};
		constexpr Program US = {0, 0, 0, 0, 0x1e124c};
		constexpr Program EUROPE = {0x80, 0x60, 0x20, 0x1780, 0x1e1264};

		constexpr u32 GAUGES = 0x49d7f8, GAUGES_ON = 0x4b7298;
		constexpr u32 FILM = 0x49d854; // the game draws none of its gauges while this is set
		constexpr u32 MOMENT = 0x4b8050; // the last state of the game's world that has come to the display
		// Of the mission, in milliseconds. The display has a time of its own, which still is that of the last mission for a moment when
		// another one has been loaded.
		constexpr u32 TIME = 0x47a06c;
		// The mission runs for a second behind the picture that is there while it loads, and only then does its first film begin.
		constexpr s32 STARTS = 2000;
		constexpr u32 PLAYER = 0x4a5cc0, PLAYER_STATE = 0x200, PLAYER_VEHICLE = 0x1b0;
		constexpr u32 HEADING = 0x4b91f4; // where he looks, in degrees counterclockwise

		// Of his state.
		constexpr u32 STATE_POSE = 0x2c, STATE_FLAGS = 0xd0, STATE_LOADED = 0x290, STATE_WEAPONS = 0x400, STATE_SEAT = 0x4f8;
		constexpr u32 FLAG_SEATED = 0x100000, SEAT_OF_TANK = 2;

		// The objects in the game's world, by a number with their place in this list and a count of those that had it before.
		constexpr u32 OBJECTS = 0x473280, OBJECT_COUNT = 0x540;

		constexpr u32 CHOSEN_WEAPON = 0x4c2728; // before he has it in his hands
		constexpr u32 WEAPONS = 0x4a26e4, WEAPON_COUNT = 0x4a26dc, WEAPON_NAMES = 0x4bb31c, WEAPON_NAME_SIZE = 0xc4;

		// The objects that draw the gauges. Each says first whether it is there, and its class is a table of functions.
		constexpr u32 COMPASS = 4, DRIVE_MAP = 8, POSE = 0xc, ROUNDS = 0x14, TANK = 0x20, GRENADES = 0x28;
		constexpr u32 COMPASS_CLASS = 0x575e38;
		constexpr u32 COMPASS_GLASS = 0x84, COMPASS_TURNED = 0x8c, COMPASS_AWAY = 0x90, COMPASS_SOLID = 0x162c;
		constexpr u32 FOES_SHOWN = 0x4832a4, DRIVES_BY_MAP = 0x483334;
		constexpr u32 DRIVE_MAP_CLASS = 0x575de8;

		/// A list of the compass. In each entry come the place, how solid it is and whether it shows, and for those that turn
		/// where they look.
		struct List
		{
			u32 at, size, count, flags;
		};
		constexpr List GOAL_MARKS{0x111c, 0x24, 36, 0}, FOES{0x514, 0x28, 32, 0x20}, TANKS{0xd98, 0x24, 25, 0x20}, FRIENDS{0x94, 0x24, 32, 0x20};

		constexpr u32 GOALS = 0x4b9714, GOAL_SIZE = 0xa4, GOAL_COUNT = 36, GOAL_FIRST = 16; // the rest are parts of these
		constexpr u32 GOAL_NEXT = 0x1c, GOAL_TEXT = 0x24;

		template <const Program& P>
		u32 Object(const Memory& m, u32 number)
		{
			const u32 at = P.data + OBJECTS + (number & 0xfff) * 8;
			return (number & 0xfff) < OBJECT_COUNT && m.Read(at + 4) == number >> 12 ? m.Object(at) : 0;
		}

		/// Whether the game shows the compass now, with its dial or with a map in place of that.
		bool HasCompass(const Memory& m, u32 compass) { return m.Read(compass) && !m.Read(compass + COMPASS_AWAY); }

		// A picture of the display has a description, which leads to the palette and the pixels.
		constexpr u32 PICTURE_PALETTE = 0xa4, PICTURE_PIXELS = 0xb8, PICTURE_FORMAT = 0x18;

		/// Its depth and size, which the GS knows as powers of 2 by these bits.
		bool HasFormat(const Memory& m, u32 picture, int width, int height, int depth)
		{
			const u64 format = m.Read<u64>(picture + PICTURE_FORMAT);
			return (format >> 20 & 0x3f) == (depth == 8 ? 0x13 : 0x14) && 1 << (format >> 26 & 15) == width && 1 << (format >> 30 & 15) == height;
		}

		// Three missions have a map of the roads, which takes the place of the compass while he drives. It is one picture of the
		// whole mission, of which the game shows a part around him, turned so that ahead is up.
		constexpr int MAP_SIZE = 256;
		constexpr u32 MAP_PALETTE = 256 * 4, MAP_PACKED = 128 * 32 * 4;

		struct RoadMap
		{
			u32 palette = 0, packed = 0; // where the colours and the pixels are
			s32 scene = 0; // stands for the mission
			float right = 0, down = 0, turned = 0; // where he is, as parts of the map's size, and how far the game turns it, clockwise
		};

		/// The map that the game shows now, or one without places. Its two parts are ready to be sent to the GS, with the size of the
		/// transfer in front of them.
		template <const Program& P>
		RoadMap FindRoadMap(const Memory& m, u32 gauges)
		{
			const u32 shown = m.Object(gauges + DRIVE_MAP);
			if (!shown || m.Read(shown + 8) != P.tables + DRIVE_MAP_CLASS || !m.Read(shown))
				return {};
			const u32 image = m.Object(shown + 0xc), picture = image ? m.Object(image + 0xe4) : 0;
			const u32 palette = picture ? m.Object(picture + PICTURE_PALETTE) : 0, packed = picture ? m.Object(picture + PICTURE_PIXELS) : 0;
			constexpr u32 head = 0x60, size = 0x30;
			if (!palette || !packed || !HasFormat(m, picture, MAP_SIZE, MAP_SIZE, 8) || m.Read(palette + size) != 16 || m.Read(palette + size + 4) != 16 ||
				m.Read(packed + size) != 128 || m.Read(packed + size + 4) != 32 || packed > m.bytes.size() - head - MAP_PACKED)
				return {};
			// The corners of the part that it shows, before it is turned.
			const float left = m.Read<float>(shown + 0x30), right = m.Read<float>(shown + 0x38);
			const float top = m.Read<float>(shown + 0x40), bottom = m.Read<float>(shown + 0x44), turned = m.Read<float>(shown + 0x54);
			const float edge = m.Read<float>(shown + 0x1c);
			if (!(left >= 0 && left < right && right <= 1 && top >= 0 && top < bottom && bottom <= 1) || !(std::fabs(turned) < 100) || !(std::fabs(edge) < 1e6f))
				return {};
			return {palette + head, packed + head, static_cast<s32>(edge) | 1, (left + right) / 2, (top + bottom) / 2, turned};
		}

		template <const Program& P>
		void ReadList(const Memory& m, u32 compass, const List& list, Frame& f)
		{
			CallOfDuty3Frame panel{f};
			const float x = m.Read<float>(m.Object(compass + COMPASS_GLASS) + 0x14), y = m.Read<float>(m.Object(compass + COMPASS_GLASS) + 0x18);
			const float solid = m.Read<float>(compass + COMPASS_SOLID), heading = m.Read<float>(P.data + HEADING);
			for (u32 i = 0; i < list.count && panel.nearby() < static_cast<s32>(DUTY_MARK_MOST); i++)
			{
				const u32 mark = compass + list.at + i * list.size, flags = list.flags ? m.Read(mark + list.flags) : 0;
				const float right = m.Read<float>(mark) - x, down = m.Read<float>(mark + 4) - y, seen = m.Read<float>(mark + 8) * solid;
				if (!m.Read(mark + 0xc) || !(std::fabs(right) < 100) || !(std::fabs(down) < 100) || !(seen > 0) || (&list == &FOES && !(flags & 2)))
					continue;
				const u32 index = panel.nearby()++;
				u32 kind = &list == &FOES ? DUTY_FOE : &list == &TANKS ? (flags & 2 ? DUTY_FOE_TANK : DUTY_FRIEND_TANK) : DUTY_FRIEND;
				if (&list == &GOAL_MARKS)
				{
					kind = m.Read(mark + 0x1c) ? DUTY_GOAL_ABOVE : m.Read(mark + 0x20) ? DUTY_GOAL_BELOW : DUTY_GOAL;
					// A ring around a new goal grows and fades again and again.
					const float ring = m.Read<float>(mark + 0x10), wide = m.Read<float>(mark + 0x14);
					if (m.Read(mark + 0x18) && ring > 0 && wide > 0 && wide < 10)
					{
						panel.setRing(index, static_cast<u32>(std::min(ring, 1.0f) * 15));
						panel.setAngleOrDiameter(index, static_cast<u32>(wide * 100));
					}
				}
				else if (const float turned = heading - m.Read<float>(mark + 0x14); std::fabs(turned) < 1000 && !(&list == &FRIENDS && flags & 0x20))
					panel.setAngleOrDiameter(index, static_cast<u32>(std::lround(turned + 1080)) % 360);
				// The game does not fade foes: they are there or not.
				panel.setSolid(index, static_cast<u32>(&list == &FOES ? 15 : std::min(seen, 1.0f) * 15));
				panel.setRight(index, std::lround(right * 16));
				panel.setDown(index, std::lround(down * 16));
				panel.setKind(index, kind);
			}
		}

		/// The weapon that the game's gauges are about, or 0 while he has none in his hands.
		template <const Program& P>
		u32 WeaponInHand(const Memory& m, u32 state)
		{
			const auto has = [&](u32 number) { return number < 64 && m.Read(state + STATE_WEAPONS + number / 32 * 4) >> number % 32 & 1; };
			const u32 chosen = m.Read(P.data + CHOSEN_WEAPON), in_hand = m.Read<u8>(Object<P>(m, m.Read(m.Object(P.data + MOMENT) + 0x90)) + 3);
			const u32 number = has(chosen) ? chosen : in_hand;
			return number <= m.Read(P.data + WEAPON_COUNT) ? number : 0;
		}

		/// What the disc says about a weapon.
		template <const Program& P>
		u32 Kind(const Memory& m, u32 weapon) { return m.Object(m.Object(P.data + WEAPONS) + weapon * 4); }

		/// The other gun that he carries.
		template <const Program& P>
		u32 OtherWeapon(const Memory& m, u32 state, u32 in_hand)
		{
			const u32 all = std::min(m.Read(P.data + WEAPON_COUNT), 63u);
			for (u32 i = 1; i <= all; i++)
			{
				const u32 kind = i != in_hand && m.Read(state + STATE_WEAPONS + i / 32 * 4) >> i % 32 & 1 ? Kind<P>(m, i) : 0;
				if (kind && !m.Read(kind + 0xac) && m.Read(kind + 0xb4) == 1)
					return i;
			}
			return 0;
		}

		/// The address of a weapon's name, or 0.
		template <const Program& P>
		u32 NameOf(const Memory& m, u32 weapon) { return weapon ? m.Object(P.data + WEAPON_NAMES + weapon * WEAPON_NAME_SIZE) : 0; }

		template <const Program& P>
		void ReadWeapons(const Memory& m, u32 gauges, u32 state, Frame& f)
		{
			CallOfDuty3Frame panel{f};
			panel.clip() = panel.reserve() = panel.grenades() = panel.special() = -1;
			const u32 rounds = m.Object(gauges + ROUNDS), grenades = m.Object(gauges + GRENADES);
			panel.held() = static_cast<s32>(WeaponInHand<P>(m, state));
			if (const u32 kind = panel.held() ? Kind<P>(m, panel.held()) : 0; kind && rounds && m.Read(rounds) && !m.Read(rounds + 0x20))
			{
				// The game leaves the numbers of the last gun while he throws something or looks through his glasses.
				const u32 slot = m.Read(kind + 0xb4);
				if (m.Read(kind + 0xac) != 1 && slot != 7 && (m.Read(kind + 0xb0) != 8 || m.Read(kind + 0x720)))
				{
					panel.clip() = std::clamp(m.Read<s32>(rounds + 0x18), -1, 999);
					panel.reserve() = std::clamp(m.Read<s32>(rounds + 0x1c), -1, 999);
					panel.magazine() = std::clamp(m.Read<s32>(kind + 0x5c4), 0, 999);
				}
			}
			if (grenades && m.Read(grenades) && !m.Read(grenades + 0x28))
			{
				panel.grenades() = std::clamp(m.Read<s32>(grenades + 0x20), 0, 999);
				panel.special() = std::clamp(m.Read<s32>(grenades + 0x24), 0, 999);
				panel.kit() = m.Read(grenades + 0x2c) == 1;
			}
		}

		struct Goal
		{
			u32 at;
			bool part; // of the one before
		};

		/// The goals in the order of the game's list.
		template <const Program& P>
		std::vector<Goal> ReadGoals(const Memory& m)
		{
			std::vector<Goal> all;
			for (u32 i = 0; i < GOAL_FIRST; i++)
			{
				u32 goal = P.data + GOALS + i * GOAL_SIZE;
				if (const u32 state = m.Read(goal); state != 1 && !(state >= 3 && state <= 5))
					continue;
				for (u32 n = 0; goal && n < GOAL_COUNT; n++, goal = m.Object(goal + GOAL_NEXT))
				{
					if (m.Read<u8>(goal + GOAL_TEXT))
						all.push_back({goal, n > 0});
				}
			}
			// It has no room for more, and the last ones are the new ones.
			if (all.size() > DUTY_GOALS)
				all.erase(all.begin(), all.end() - DUTY_GOALS);
			return all;
		}

		template <const Program& P>
		bool ReadCallOfDuty3(const Memory& m, Frame& f)
		{
			CallOfDuty3Frame panel{f};
			const u32 gauges = m.Object(P.data + GAUGES), moment = m.Object(P.data + MOMENT), player = m.Object(m.Object(P.data + PLAYER) + 4), compass = gauges ? m.Object(gauges + COMPASS) : 0;
			const u32 state = player ? m.Object(player + PLAYER_STATE) : 0;
			if (!state || !compass || m.Read(compass + 8) != P.tables + COMPASS_CLASS || !m.Read(P.data + GAUGES_ON) || m.Read(P.data + FILM) ||
				m.Read<s32>(P.data + TIME) < STARTS || m.Read<s32>(moment + 0x120) <= 0)
				return false;

			const float turned = m.Read<float>(compass + COMPASS_TURNED);
			// It fades when he stands still for ten seconds. The dial stays on the page then, and what is on it goes, as in the game.
			const bool there = HasCompass(m, compass), drives = m.Read(P.data + DRIVES_BY_MAP) == 1;
			const RoadMap map = there && drives ? FindRoadMap<P>(m, gauges) : RoadMap{};
			panel.radar() = map.packed ? 2 : there && !drives && std::fabs(turned) < 10000 ? 1 : 0;
			if (map.packed)
			{
				panel.scene() = map.scene;
				panel.east() = static_cast<s32>(std::lround(map.right * DUTY_MAP));
				panel.north() = static_cast<s32>(std::lround(map.down * DUTY_MAP));
			}
			if (panel.radar())
			{
				panel.facing() = static_cast<s32>(std::lround(map.packed ? map.turned * float(1800 / std::numbers::pi) : turned * 10)) % 3600;
				ReadList<P>(m, compass, GOAL_MARKS, f);
				if (m.Read(P.data + FOES_SHOWN) == 1)
					ReadList<P>(m, compass, FOES, f);
				ReadList<P>(m, compass, TANKS, f);
				// On the map the game has no friends, only him.
				if (!map.packed)
					ReadList<P>(m, compass, FRIENDS, f);
			}

			const bool seated = m.Read(state + STATE_FLAGS) & FLAG_SEATED;
			if (seated)
			{
				panel.clip() = panel.reserve() = panel.grenades() = panel.special() = -1;
				const u32 gauge = m.Object(gauges + TANK), tank = m.Read(state + STATE_SEAT) == SEAT_OF_TANK ? Object<P>(m, m.Read(player + PLAYER_VEHICLE)) : 0;
				const s32 whole = tank && m.Read(tank + 0x20c) ? m.Read<s32>(tank + 0x2fc) : 0, left = tank ? m.Read<s32>(tank + 0x2f8) : 0;
				if (gauge && m.Read(gauge) && whole > 0)
				{
					panel.vehicle() = 1;
					panel.condition() = static_cast<s32>(std::clamp(float(left) / float(whole), 0.0f, 1.0f) * 1000);
				}
			}
			else
			{
				ReadWeapons<P>(m, gauges, state, f);
				const u32 pose = m.Read(state + STATE_POSE);
				panel.pose() = pose & 1 ? 3 : pose & 2 ? 2 : 1;
			}

			panel.weapons() = static_cast<s32>(seated ? 0 : OtherWeapon<P>(m, state, panel.held()));
			u32 number = Checksum(m.bytes.subspan((P.data + CHOSEN_WEAPON) & ~3u, 0), panel.held() | panel.weapons() << 8);
			const std::vector<Goal> goals = ReadGoals<P>(m);
			for (size_t i = 0; i < goals.size(); i++)
			{
				number = Checksum(m.bytes.subspan(goals[i].at + GOAL_TEXT, DUTY_LINE), number + goals[i].part);
				const u32 state_of = m.Read(goals[i].at);
				panel.setGoalState(i, state_of == 3 ? DUTY_DONE : state_of == 5 ? DUTY_FAILED : state_of == 4 ? DUTY_NOW : 0u);
			}
			panel.goals() = static_cast<s32>(number >> 1 | 1);
			return true;
		}

		// All pictures of the display but the map are loaded once and stay.
		enum : u32
		{
			SHEET_DIAL,
			SHEET_GLASS,
			SHEET_MARKS,
			SHEET_POSES,
			SHEET_GRENADES,
			SHEET_BOXES,
			SHEET_PLATE,
			SHEET_TITLE,
			SHEET_LETTERS,
			SHEET_COUNT,
		};
		struct Sheet
		{
			const char* name;
			int columns, width, height;
		};
		constexpr Sheet SHEETS[SHEET_COUNT] = {
			{"dial", 1, 128, 128},
			{"glass", 1, 128, 128},
			{"marks", 8, 32, 32}, // a DutyMark each, and the ring
			{"poses", 3, 64, 64},
			{"grenades", 3, 32, 64}, // of the two sides, and with smoke
			{"boxes", 3, 16, 16},
			{"plate", 1, 128, 32},
			{"title", 1, 512, 256},
			{"letters", 1, 512, 256},
		};

		struct Piece
		{
			u32 sheet, cell, at;
			int width, height, depth;
		};
		constexpr Piece PIECES[] = {
			{SHEET_DIAL, 0, 0x1cd7e90, 128, 128, 8},
			{SHEET_GLASS, 0, 0x1cd8cd0, 128, 128, 8},
			{SHEET_MARKS, DUTY_FRIEND, 0x1cd8010, 16, 16, 4},
			{SHEET_MARKS, DUTY_FOE, 0x1cd77e0, 16, 16, 4},
			{SHEET_MARKS, DUTY_FRIEND_TANK, 0x1cd6d60, 32, 32, 4},
			{SHEET_MARKS, DUTY_FOE_TANK, 0x1cd8d90, 32, 32, 4},
			{SHEET_MARKS, DUTY_GOAL, 0x1cd7a10, 32, 32, 4},
			{SHEET_MARKS, DUTY_GOAL_ABOVE, 0x1cd72a0, 32, 32, 4},
			{SHEET_MARKS, DUTY_GOAL_BELOW, 0x1cd7060, 32, 32, 4},
			{SHEET_MARKS, DUTY_RING, 0x1cd7120, 32, 32, 4},
			{SHEET_POSES, 0, 0x1cd8190, 64, 64, 4},
			{SHEET_POSES, 1, 0x1cd8a90, 64, 64, 4},
			{SHEET_POSES, 2, 0x1cd80d0, 64, 64, 4},
			{SHEET_GRENADES, 0, 0x1cd89d0, 32, 32, 4},
			{SHEET_GRENADES, 1, 0x1cd7ad0, 32, 64, 4},
			{SHEET_GRENADES, 2, 0x1cd8250, 32, 64, 4},
			{SHEET_BOXES, 0, 0x1cd86d0, 16, 16, 4},
			{SHEET_BOXES, 1, 0x1cd7b90, 16, 16, 8},
			{SHEET_BOXES, 2, 0x1cd78a0, 16, 16, 4},
			{SHEET_PLATE, 0, 0x1cd6a60, 128, 32, 8},
			{SHEET_TITLE, 0, 0x1cd7660, 512, 256, 4},
			{SHEET_LETTERS, 0, 0x1cd6ca0, 512, 256, 4},
		};

		size_t PaletteSize(const Piece& p) { return size_t(4) << p.depth; }
		size_t PixelSize(const Piece& p) { return size_t(p.width) * p.height * p.depth / 8; }

		// The two fonts, whose sheets are among the pictures. For each letter from the space on: its place on the sheet, its size,
		// how far it is put from where the pen stands, and how far the pen goes.
		constexpr u32 TITLE_FONT = 0x1cdf7e8, LETTER_FONT = 0x1cdd130, FONT_LETTERS = 8, FIRST_LETTER = 0x20, LETTER_COUNT = 224;
		using Letter = std::array<s32, 7>;
		using Font = std::array<Letter, LETTER_COUNT>;

		template <const Program& P>
		bool GatherPictures(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			data.clear();
			const auto put = [&](u32 at, size_t size) {
				if (!at || at > m.bytes.size() - size)
					return false;
				data.insert(data.end(), m.bytes.begin() + at, m.bytes.begin() + at + size);
				return true;
			};
			for (const Piece& p : PIECES)
			{
				if (!HasFormat(m, p.at - P.sheet, p.width, p.height, p.depth) ||
					!put(m.Object(p.at - P.sheet + PICTURE_PALETTE), PaletteSize(p)) || !put(m.Object(p.at - P.sheet + PICTURE_PIXELS), PixelSize(p)))
					return false;
			}
			return put(m.Object(TITLE_FONT - P.sheet + FONT_LETTERS), sizeof(Font)) && put(m.Object(LETTER_FONT - P.sheet + FONT_LETTERS), sizeof(Font));
		}

		bool DrawPictures(Bytes data, const Publish& publish)
		{
			std::array<std::vector<u32>, SHEET_COUNT> pictures;
			for (const Piece& p : PIECES)
			{
				if (data.size() < PaletteSize(p) + PixelSize(p))
					return false;
				const Sheet& sheet = SHEETS[p.sheet];
				const int row = sheet.columns * sheet.width;
				std::vector<u32>& to = pictures[p.sheet];
				to.resize(row * sheet.height);
				const Texture texture{"", p.width, p.height, p.depth, Layout::Linear, 0, 0};
				const auto place = [&](const char*, int width, int height, int, const std::vector<u32>& pixels) {
					const int x = static_cast<int>(p.cell) * sheet.width + (sheet.width - width) / 2, y = (sheet.height - height) / 2;
					for (int line = 0; line < height; line++)
						std::copy_n(&pixels[line * width], width, &to[(y + line) * row + x]);
					return true;
				};
				if (!Decode(texture, data.subspan(PaletteSize(p), PixelSize(p)), data.first(PaletteSize(p)), place))
					return false;
				data = data.subspan(PaletteSize(p) + PixelSize(p));
			}
			// The letters without their shadow, to be drawn in any colour.
			for (const u32 sheet : {SHEET_TITLE, SHEET_LETTERS})
			{
				for (u32& pixel : pictures[sheet])
					pixel = ((pixel >> 24) * (pixel >> 8 & 0xff) / 255) << 24 | 0xffffff;
			}
			for (u32 i = 0; i < SHEET_COUNT; i++)
			{
				if (!publish(SHEETS[i].name, SHEETS[i].columns * SHEETS[i].width, SHEETS[i].height, -1, pictures[i]))
					return false;
			}
			for (const char* name : {"titleAt", "lettersAt"})
			{
				std::vector<Letter> letters(LETTER_COUNT);
				if (data.size() < sizeof(Font))
					return false;
				std::memcpy(letters.data(), data.data(), sizeof(Font));
				data = data.subspan(sizeof(Font));
				if (!PublishNumbers(publish, name, letters))
					return false;
			}
			return true;
		}

		template <const Program& P>
		constexpr Drawing PICTURES{GatherPictures<P>, DrawPictures};

		template <const Program& P>
		bool GatherMap(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const u32 gauges = m.Object(P.data + GAUGES);
			if (!gauges)
				return false;
			// Where he does not drive by one there is nothing to wait for: a mission's map comes with its number.
			const RoadMap map = m.Read(P.data + DRIVES_BY_MAP) == 1 ? FindRoadMap<P>(m, gauges) : RoadMap{};
			data.clear();
			if (map.packed)
			{
				data.insert(data.end(), m.bytes.begin() + map.palette, m.bytes.begin() + map.palette + MAP_PALETTE);
				data.insert(data.end(), m.bytes.begin() + map.packed, m.bytes.begin() + map.packed + MAP_PACKED);
			}
			return true;
		}

		/// The map is packed to a quarter, and the game has the GS unpack it by drawing. What is sent is 128 by 32 pixels of 32
		/// bits, each of which is four indices of the map. In every 32 columns the first 16 are palettes of 8 by 2 such pixels, and the
		/// others are a picture of 4 bits that says which one of a palette comes where. Each palette is for 16 by 8 pixels.
		bool DrawMap(Bytes data, const Publish& publish)
		{
			if (data.empty())
				return true;
			if (data.size() < MAP_PALETTE + MAP_PACKED)
				return false;
			constexpr int columns = 128, rows = 32, page = 64;
			const auto sent = [&](int x, int y) {
				u32 pixel;
				std::memcpy(&pixel, data.data() + MAP_PALETTE + (y * columns + x) * 4, 4);
				return pixel;
			};

			// Which one comes where, as two pages of GS memory, with the number of each as its colour.
			std::array<std::vector<u32>, columns / page> numbers;
			std::array<u32, 16> count;
			for (u32 i = 0; i < count.size(); i++)
				count[i] = i << 16;
			const Bytes counting{reinterpret_cast<const u8*>(count.data()), sizeof(count)};
			for (int i = 0; i < columns / page; i++)
			{
				std::vector<u32> part(page * rows);
				for (int k = 0; k < page * rows; k++)
					part[k] = sent(i * page + k % page, k / page);
				const auto keep = [&](const char*, int, int, int, const std::vector<u32>& pixels) {
					numbers[i] = pixels;
					return true;
				};
				if (!Decode({"", 128, 128, 4, Layout::Upload32, 0, 0}, {reinterpret_cast<const u8*>(part.data()), part.size() * 4}, counting, keep))
					return false;
			}

			std::vector<u32> pixels(128 * 128);
			for (int y = 0; y < 128; y++)
			{
				for (int x = 0; x < 128; x++)
				{
					const u32 number = numbers[y / 64][(32 + y % 32 + (y & 32) * 2) * 128 + x] & 15;
					const int right = x / 16, down = y / 8;
					const int column = (down & 1 ? 0 : 8) + down / 4 * 32;
					const int row = 14 - (right & 1) * 2 - (right & 2) * 4 + (right & 4) * 4 - (down & 2) * 2;
					pixels[y * 128 + x] = sent(column + number % 8, row + number / 8);
				}
			}
			const Bytes unpacked{reinterpret_cast<const u8*>(pixels.data()), pixels.size() * 4};
			return Decode({"map", MAP_SIZE, MAP_SIZE, 8, Layout::Upload32, 0, 0}, unpacked, data.first(MAP_PALETTE), publish);
		}

		template <const Program& P>
		constexpr Drawing ROAD_MAP{GatherMap<P>, DrawMap};

		/// The lines of text for the page: the weapon in his hands, the other one, and the goals. One that is a part of the goal
		/// before it starts with a tab.
		struct Line
		{
			char text[DUTY_LINE];
		};

		Line ReadLine(const Memory& m, u32 text, bool part = false)
		{
			Line line{};
			u32 put = 0;
			if (part)
				line.text[put++] = '\t';
			for (; text && put < sizeof(line.text) - 1; put++)
			{
				const u8 code = m.Read<u8>(text++);
				if (!code)
					break;
				line.text[put] = static_cast<char>(code < 0x20 ? 0x20 : code);
			}
			return line;
		}

		template <const Program& P>
		bool GatherLines(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const u32 player = m.Object(m.Object(P.data + PLAYER) + 4), state = player ? m.Object(player + PLAYER_STATE) : 0;
			if (!state)
				return false;
			const u32 in_hand = WeaponInHand<P>(m, state);
			std::vector<Line> lines{ReadLine(m, NameOf<P>(m, in_hand)), ReadLine(m, NameOf<P>(m, OtherWeapon<P>(m, state, in_hand)))};
			for (const Goal& goal : ReadGoals<P>(m))
				lines.push_back(ReadLine(m, goal.at + GOAL_TEXT, goal.part));
			const u8* first = reinterpret_cast<const u8*>(lines.data());
			data.assign(first, first + lines.size() * sizeof(Line));
			return true;
		}

		bool DrawLines(Bytes data, const Publish& publish)
		{
			std::vector<Line> lines(data.size() / sizeof(Line));
			std::memcpy(lines.data(), data.data(), lines.size() * sizeof(Line));
			return PublishNumbers(publish, "lines", lines);
		}

		template <const Program& P>
		constexpr Drawing LINES{GatherLines<P>, DrawLines};

		constexpr Texture Drawn(const char* name, const Drawing& drawing)
		{
			Texture t{name, 0, 0, 4, Layout::Linear, 0, 0};
			t.drawing = &drawing;
			return t;
		}

		template <const Program& P>
		constexpr std::array<Texture, 3> DUTY_TEXTURES{Drawn("dial", PICTURES<P>), Drawn("lines", LINES<P>), Drawn("map", ROAD_MAP<P>)};

		// The function that draws is replaced in the table of each class by one that does nothing. What a gauge shows is worked out in
		// another one, which still runs.

		template <const Program& P>
		std::vector<Switch> DutySwitches(const Memory& m)
		{
			constexpr u32 weapon = Bit(Item::Weapon) | Bit(Item::Ammunition), all = ~0u;
			// The same function draws the marks on the dial and on the map. What the page has no picture for stays with the game.
			const u32 gauges = m.Object(P.data + GAUGES), compass = gauges ? m.Object(gauges + COMPASS) : 0;
			const bool drives = m.Read(P.data + DRIVES_BY_MAP) == 1;
			const bool there = compass && HasCompass(m, compass) && (!drives || FindRoadMap<P>(m, gauges).packed);
			const u32 marks = Bit(drives ? Item::Map : Item::Compass) | (there ? 0 : Bit(Item::Other));
			const std::array<Switch, 7> fixed{{
				{marks, P.tables + COMPASS_CLASS + 0x24, all, P.nothing, P.draw + 0x1a3e3c, true},
				{drives ? marks : Bit(Item::Map), P.tables + DRIVE_MAP_CLASS + 0x24, all, P.nothing, P.draw + 0x1a6ce4, true},
				{weapon, P.tables + 0x57612c, all, P.nothing, P.draw + 0x1a06a0, true}, // the rounds
				{weapon, P.tables + 0x57603c, all, P.nothing, P.draw + 0x1a1f30, true}, // the name of a weapon that he takes
				{weapon, P.tables + 0x5760dc, all, P.nothing, P.draw + 0x1a0ea4, true}, // grenades
				{Bit(Item::Health), P.tables + 0x5762bc, all, P.nothing, P.draw + 0x19f22c, true}, // how he stands
				{Bit(Item::Health), P.tables + 0x575fec, all, P.nothing, P.draw + 0x1a2248, true}, // the health of a tank
			}};
			return FixedSwitches(m, fixed);
		}

		template <const Program& P>
		constexpr Panel PANEL = {.read = ReadCallOfDuty3<P>, .memory = DUTY_TEXTURES<P>, .switches = DutySwitches<P>};
	} // namespace

	constexpr Panel CallOfDuty3Panel = PANEL<US>;
	constexpr Panel CallOfDuty3EuropePanel = PANEL<EUROPE>;
} // namespace GamePanels

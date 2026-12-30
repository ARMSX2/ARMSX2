// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Battlefield 2: Modern Combat, the US and European discs. Each program has pointers to
// what its display shows, to the soldier who is played, and to the lists of all soldiers and vehicles. A soldier or a vehicle
// has a bit that says whether the game's radar shows it now, and only those get into a frame.

#include "GamePanels/ModernCombatFrame.h"
#include "panels/ModernCombat/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string>

namespace GamePanels
{
	namespace
	{
		struct Program
		{
			u32 player, session, display, boost, goals;
			u32 vehicle_kinds, soldier_kinds, radar_class, radar_wider, weapon_shown, texture_class, fonts;
			u32 radar_left, health, weapon, score, clock, rank;
			u32 draw_health, draw_weapon, draw_score, draw_clock, draw_rank, nothing, flying;
		};
		constexpr Program US = {
			0x623404, 0x64493c, 0x644940, 0x644f90, 0x645374, 0x646668, 0x645898, 0x669ab8, 0x637eec, 0x75d00c, 0x6524a0, 0x734c78,
			0x734ce8, 0x66a74c, 0x66a954, 0x669f64, 0x66a6a4, 0x66a85c, 0x346b18, 0x350158, 0x328af0, 0x3446f0, 0x34e5b8, 0x320568, 0x328ba8,
		};
		constexpr Program EUROPE = {
			0x623414, 0x6448fc, 0x644900, 0x644f50, 0x645334, 0x646628, 0x645858, 0x669a78, 0x637eac, 0x75d08c, 0x652460, 0x734cf8,
			0x734d68, 0x66a70c, 0x66a914, 0x669f24, 0x66a664, 0x66a81c, 0x3469d0, 0x350010, 0x328948, 0x3445a8, 0x34e470, 0x3201e0, 0x328a00,
		};

		constexpr u32 WORLD = 0x6231c8; // of the game's lists
		constexpr u32 DISPLAY_GAUGES = 0x60c, DISPLAY_ON = 0x5c0, DISPLAY_OPEN = 0x608; // a bit for each gauge that shows
		constexpr u32 OPEN_MAP = 0x40;
		constexpr u32 DISPLAY_MENU = 0x4ec, DISPLAY_PAUSED = 0x318; // both are 1 in the menu of the pause, which has no gauges
		constexpr u32 CAR = 0x630, CAR_WEAPON = 0x634, CAR_ROUNDS = 0x638; // which vehicle of the display's list he is in, and its weapon

		// Of the game's radar.
		constexpr u32 RADAR = 0x40;
		constexpr u32 RADAR_MAP = 0x18, RADAR_TURNED = 0x94, RADAR_MIDDLE = 0x2a0, RADAR_REACH = 0x314;
		constexpr u32 RADAR_MARKS = 0x31c, RADAR_MARK_SIZE = 0x1c, RADAR_MARK_COUNT = 32, RADAR_MARKS_USED = 0x69c;
		constexpr u32 RADAR_AREAS = 0x6a0, RADAR_AREA_SIZE = 0x10, RADAR_AREA_COUNT = 10, RADAR_AREAS_USED = 0x740;
		constexpr float MAP_PIXEL = 4; // metres
		constexpr float RADAR_SHOWN = 0.6f; // how much of its reach the game shows; what is farther away is on the edge of that
		constexpr s32 MAP_END = 256 * 16 - 1; // in sixteenths of a pixel

		constexpr u32 SOLDIER = 0x2c, RIDES = 0x34, PLAYED = 0x50, SIDE = 0x54, REWARD = 0x134; // of a player
		constexpr u32 SOLDIER_KIND = 0x1d8, SOLDIER_POSE = 0x1e0, SOLDIER_HEALTH = 0x110, SOLDIER_CAPACITY = 0x4e0;
		constexpr u32 SOLDIER_WEAPON = 0x208, SOLDIER_WEAPONS = 0x218, SOLDIER_STATE = 0x458;
		constexpr u32 STATE_DEAD = 42, STATE_ON_RADAR = 60; // bits

		constexpr u32 VEHICLE_FLAGS = 0x90, VEHICLE_LISTED = 1 << 4; // the display has only those with this bit

		// How far a list is followed at most. The largest battles have about half as many.
		constexpr u32 MOST_LISTED = 64;

		constexpr u32 KITS = 5;

		u32 Side(const Memory& m, u32 player) { return m.Read(player + SIDE) >> 6 & 0xff; }

		/// What the disc says about a kind of soldier or vehicle. Each has its number in a list.
		u32 Kind(const Memory& m, u32 what, u32 lists)
		{
			const u32 list = m.Object(lists), first = m.Object(list + 0x28), last = m.Object(list + 0x2c), number = m.Read<u16>(what + 4);
			if (!what || !list || !first || number >= (last - first) / 4)
				return 0;
			const u32 entry = m.Object(first + number * 4);
			return entry ? m.Object(entry) : 0;
		}

		/// The radar's circle, in pixels of the map.
		struct Circle
		{
			float x, y, reach;
		};

		struct Mark
		{
			u32 kind, type = 0, fade = 15, side = 0, heading = 0, colour = 0;
		};

		/// Puts one mark into the frame, on the circle's edge if it is farther away: the game does not tell more either.
		bool PutMark(Frame& f, const Circle& circle, float x, float y, Mark mark, bool only_inside = false)
		{
			ModernCombatFrame panel{f};
			if (!std::isfinite(x) || !std::isfinite(y) || panel.nearby() >= static_cast<s32>(COMBAT_MARK_MOST))
				return false;
			x = x / MAP_PIXEL - circle.x;
			y = y / MAP_PIXEL - circle.y;
			const float away = std::hypot(x, y);
			const bool beyond = away > circle.reach;
			if (beyond)
			{
				if (only_inside)
					return false;
				x *= circle.reach / away;
				y *= circle.reach / away;
			}
			const auto place = [](float value) { return static_cast<u32>(std::clamp(std::lround(value * 16), 0L, static_cast<long>(MAP_END))); };
			const u32 index = panel.nearby()++;
			panel.setMarkX(index, place(circle.x + x));
			panel.setMarkY(index, place(circle.y + y));
			panel.setMarkKind(index, mark.kind);
			panel.setMarkType(index, mark.type);
			panel.setBeyond(index, beyond);
			panel.setFade(index, mark.fade);
			panel.setSide(index, mark.side);
			if (mark.kind == COMBAT_ARROW)
				panel.setColour(index, mark.colour);
			else
				panel.setHeading(index, mark.heading);
			return true;
		}

		u32 Faded(float how_much)
		{
			return static_cast<u32>(how_much >= 0 && how_much <= 1 ? how_much * 15 : how_much > 1 ? 15 : 0);
		}

		/// The marks of goals and the like, which the game puts on its radar itself.
		void ReadOwnMarks(const Memory& m, u32 radar, const Circle& circle, Frame& f)
		{
			const u32 used = m.Read(radar + RADAR_MARKS_USED);
			for (u32 i = 0; i < RADAR_MARK_COUNT; i++)
			{
				const u32 mark = radar + RADAR_MARKS + i * RADAR_MARK_SIZE, kind = m.Read<u8>(mark + 3) & 7;
				// It grows with the number in its first half, so that a new one is not there yet.
				if (!(used >> i & 1) || !m.Read<u16>(mark))
					continue;
				u32 place = mark + 8;
				if (m.Read<u8>(mark + 3) & 8)
				{
					// It goes with an object.
					const u32 object = m.Read(mark + 0x14) ? m.Object(mark + 0x18) : 0, frame = object ? m.Object(object + 0x60) : 0;
					if (!frame)
						continue;
					place = frame + 0x30;
				}
				Mark icon{COMBAT_ARROW};
				if (kind == 0 || kind == 5)
					icon.colour = 0x0f0;
				else if (kind == 3)
					icon.colour = m.Read<u8>(mark + 4) >> 4 << 8 | m.Read<u8>(mark + 5) >> 4 << 4 | m.Read<u8>(mark + 6) >> 4;
				else if (kind == 1)
					icon.kind = COMBAT_BLIP;
				else if (const u32 gate = m.Read<u8>(mark + 2); kind == 4 && gate >= 1 && gate <= 4)
					icon = {COMBAT_GATE, gate};
				else
					continue;
				PutMark(f, circle, m.Read<float>(place), m.Read<float>(place + 8), icon);
			}
		}

		template <const Program& P>
		void ReadVehicles(const Memory& m, u32 side, const Circle& circle, Frame& f)
		{
			const u32 list = m.Object(m.Object(m.Object(WORLD) + 0x30) + 0x34);
			u32 node = list ? m.Object(list) : 0;
			for (u32 n = 0; node && node != list && n < MOST_LISTED; n++, node = m.Object(node))
			{
				const u32 vehicle = m.Object(node + 8), shown = m.Read(vehicle + 0x280), frame = m.Object(vehicle + 0x60);
				if (!vehicle || !(shown & 8) || !frame)
					continue;
				const u32 kind = Kind(m, m.Object(vehicle + 0x15c), P.vehicle_kinds), type = kind ? m.Read(kind + 0x1c) : 0;
				if (type < 1 || type > COMBAT_TYPES)
					continue;
				// It is on the side of the first one alive in it.
				u32 whose = COMBAT_NOBODYS;
				const u32 seats = m.Object(vehicle + 0xf0), end = m.Object(vehicle + 0xf4);
				for (u32 seat = seats; seats && seat < end && seat < seats + COMBAT_SEATS * 4; seat += 4)
				{
					const u32 place = m.Object(seat), soldier = m.Object(place + 0x14c), player = m.Object(place + 0x148);
					if (!place || !soldier || !player || m.Read<u64>(soldier + SOLDIER_STATE) >> STATE_DEAD & 1 || !(m.Read(player + SIDE) >> 5 & 1))
						continue;
					whose = Side(m, player) == side ? COMBAT_FRIENDS : COMBAT_FOES;
					break;
				}
				if (shown & 4)
					whose = COMBAT_CHOSEN;
				const float turned = std::atan2(m.Read<float>(frame + 0x20), -m.Read<float>(frame + 0x28)) * 57.29578f;
				const u32 facing = std::isfinite(turned) ? static_cast<u32>(std::lround(turned + 360)) % 360 : 0;
				PutMark(f, circle, m.Read<float>(frame + 0x30), m.Read<float>(frame + 0x38),
					{COMBAT_VEHICLE, type, Faded(m.Read<float>(vehicle + 0x284)), whose, facing}, type == COMBAT_FIXED_GUN || type == COMBAT_FIXED_GUN + 1);
			}
		}

		void ReadSoldiers(const Memory& m, u32 player, u32 side, const Circle& circle, Frame& f)
		{
			const u32 list = m.Object(m.Object(m.Object(WORLD) + 0x20) + 0xc);
			u32 node = list ? m.Object(list) : 0;
			for (u32 n = 0; node && node != list && n < MOST_LISTED; n++, node = m.Object(node))
			{
				const u32 other = m.Object(node + 8), soldier = other ? m.Object(other + SOLDIER) : 0;
				if (!soldier || other == player || m.Read(other + RIDES) || !(m.Read(other + SIDE) >> 5 & 1))
					continue;
				const u64 state = m.Read<u64>(soldier + SOLDIER_STATE);
				if (state >> STATE_DEAD & 1 || !(state >> STATE_ON_RADAR & 1))
					continue;
				const u32 whose = Side(m, other) == side ? COMBAT_FRIENDS : COMBAT_FOES;
				PutMark(f, circle, m.Read<float>(soldier + 0xa0), m.Read<float>(soldier + 0xa8),
					{COMBAT_SOLDIER, 0, Faded(m.Read<float>(soldier + 0x460)), whose});
			}
		}

		/// The weapons he has with him, as the game shows them when he takes another one.
		template <const Program& P>
		bool ReadWeapons(const Memory& m, u32 soldier, Frame& f)
		{
			ModernCombatFrame panel{f};
			const u32 first = m.Object(soldier + SOLDIER_WEAPONS), end = m.Object(soldier + SOLDIER_WEAPONS + 4);
			const u32 in_hand = m.Read(m.Object(soldier + SOLDIER_WEAPON) + 4);
			for (u32 i = 0; first && i < COMBAT_WEAPON_MOST && first + i * 4 < end; i++)
			{
				const u32 weapon = m.Object(first + i * 4), rounds = weapon ? m.Object(weapon + 0xc) : 0, kind = rounds ? m.Object(rounds + 0xc) : 0;
				const u32 picture = m.Read(weapon + 0x10);
				if (!kind || picture >= COMBAT_PICTURES || (i != in_hand && !m.Read<u8>(P.weapon_shown + panel.kit() * COMBAT_WEAPON_MOST + i)))
					continue;
				const s32 size = m.Read<s32>(kind + 0x2c), loads = m.Read<s32>(kind + 0x30);
				s32 loaded = m.Read<s32>(rounds + 0x58), spare = m.Read<s32>(rounds + 0x5c);
				// One that takes a single round shows them all together, and one with a single load has no others.
				if (size == 1)
					loaded += spare;
				if (size == 1 || loads < 2)
					spare = -1;
				if (loaded > 999 || spare > 9999)
					return false;
				if (i == in_hand)
				{
					panel.selected() = panel.weapons();
					panel.clip() = std::max(loaded, -1);
					panel.reserve() = std::max(spare, -1);
				}
				const u32 index = panel.weapons()++;
				panel.setPicture(index, picture);
				panel.setLoaded(index, loaded < 0 ? COMBAT_NO_ROUNDS : loaded);
				panel.setSpare(index, spare < 0 ? COMBAT_NO_SPARE : spare);
			}
			return true;
		}

		/// The name of a picture, which a page finds it by.
		s32 NameNumber(Bytes name)
		{
			return static_cast<s32>(Checksum(name) >> 8 | 1);
		}

		/// The text between two pointers, which is up to 63 characters long.
		Bytes Text(const Memory& m, u32 at)
		{
			const u32 first = m.Read(at), end = m.Read(at + 4);
			if (first < 0x100000 || end <= first || end - first > 63 || end > m.bytes.size())
				return {};
			return m.bytes.subspan(first, end - first);
		}

		/// The vehicle or the fixed gun that he uses, with who sits in it. The display has a list with the same, but that is full only for
		/// a part of every frame. Only the weapon is the display's.
		template <const Program& P>
		bool ReadRide(const Memory& m, u32 ride, u32 display, Frame& f)
		{
			ModernCombatFrame panel{f};
			const u32 kind = Kind(m, m.Object(ride + 0x15c), P.vehicle_kinds);
			if (!kind)
				return false;
			const s32 weapon = m.Read<s32>(display + CAR_WEAPON), rounds = m.Read<s32>(display + CAR_ROUNDS);
			panel.held() = weapon >= 0 && weapon < static_cast<s32>(COMBAT_PICTURES) ? weapon : -1;
			panel.clip() = panel.held() >= 0 && rounds >= 0 && rounds <= 9999 ? rounds : -1;
			panel.reserve() = -1;
			// A fixed gun has no name, and the game shows no picture, seats or damage of it.
			const Bytes name = Text(m, kind + 0xc);
			if (name.empty())
				return true;
			const float health = m.Read<float>(ride + 0xc0);
			if (!(health >= 0 && health <= 100))
				return false;
			panel.vehicle() = NameNumber(name);
			panel.condition() = static_cast<s32>(std::lround(health * 10));
			const u32 seats = m.Object(ride + 0xf0), end = m.Object(ride + 0xf4);
			for (u32 i = 0; seats && i < COMBAT_SEATS && seats + i * 4 < end; i++)
			{
				const u32 seat = m.Object(seats + i * 4);
				panel.setSeat(i, seat && m.Read(seat + 0x148) ? 2 : 1);
			}
			return true;
		}

		/// Stands for his rank and name, the goals and the areas that the radar shows, which are pictures for the page.
		u32 GoalsNumber(const Memory& m, u32 goals, u32 radar, u32 name)
		{
			const u32 count = std::min(m.Read(goals + 4), COMBAT_GOALS), used = m.Read(radar + RADAR_AREAS_USED);
			u32 number = Checksum(m.bytes.subspan(name + 0x70, 8), used);
			for (u32 i = 0; i < count; i++)
				number = Checksum(m.bytes.subspan(goals + 8 + i * 12, 8), number); // without the word that says whether it is done
			for (u32 i = 0; i < RADAR_AREA_COUNT; i++)
			{
				if (used >> i & 1)
					number = Checksum(m.bytes.subspan(radar + RADAR_AREAS + i * RADAR_AREA_SIZE + 4, 8), number);
			}
			return number >> 1 | 1;
		}

		/// The gauge of how the battle goes, which comes up only for a while, and the time that it counts down.
		void ReadEffort(const Memory& m, u32 gauge, Frame& f)
		{
			ModernCombatFrame panel{f};
			if (!gauge)
				return;
			if (m.Read<float>(gauge + 0xd0) > 0)
			{
				const u32 ours = m.Read(gauge + 0x60), theirs = m.Read(gauge + 0x5c), wedges = m.Read(gauge + 0x70);
				const u32 mode = m.Read(gauge + 0xd8) ? m.Read(gauge + 0xd8) : m.Read(gauge + 0x64);
				if (m.Read<float>(gauge + 0x58) > 0 && ours <= 1000 && theirs <= 1000)
				{
					// In some missions the ring is full with 10, in the others the two sides share it.
					const bool full = mode >= 2 && mode <= 4;
					const u32 part = full ? std::min(ours, 10u) * 10 : ours + theirs ? ours * 100 / (ours + theirs) : 50;
					panel.setShowRing(true);
					panel.setShowFoes(!full);
					panel.setRingPercent(part);
				}
				if (m.Read<float>(gauge + 0x6c) > 0 && wedges <= 6)
				{
					panel.setShowWedges(true);
					panel.setWedges(6 - wedges);
				}
			}
			const u32 owner = m.Object(gauge + 0x7c), clock = m.Object(gauge + 0x80);
			if (!owner || !clock || !m.Read(owner + 4))
				return;
			const float left = m.Read<float>(clock + (m.Read(clock + 0x14) & 8 ? 0xc : 8));
			if (left > 0 && left < 6000)
				panel.timeLeft() = static_cast<s32>(left * 100);
		}

		template <const Program& P>
		bool ReadModernCombat(const Memory& m, Frame& f)
		{
			ModernCombatFrame panel{f};
			const u32 display = m.Object(P.display), player = m.Object(P.player), world = m.Object(WORLD), session = m.Object(P.session);
			if (!display || !player || !world || !session || m.Read(session + 0x2c))
				return false;
			if (m.Read(display + DISPLAY_ON) != 1 && (m.Read(display + DISPLAY_MENU) != 1 || m.Read(display + DISPLAY_PAUSED) != 1))
				return false;
			const u32 gauges = m.Object(display + DISPLAY_GAUGES), radar = gauges ? m.Object(gauges + RADAR) : 0;
			const u32 soldier = m.Object(player + SOLDIER), reward = m.Object(player + REWARD), boost = m.Object(P.boost);
			const Bytes level = Text(m, m.Object(world + 0x2c) + 0x30);
			if (!radar || m.Read(radar + 0x14) != P.radar_class || !soldier || !reward || !boost || level.empty())
				return false;
			panel.scene() = NameNumber(level);

			const float health = m.Read<float>(soldier + SOLDIER_HEALTH), capacity = m.Read<float>(soldier + SOLDIER_CAPACITY);
			if (!(capacity >= 1 && capacity <= 1000) || !(health > 0 && health <= capacity * 1.01f))
				return false;
			panel.capacity() = 1000;
			panel.health() = std::clamp(static_cast<s32>(std::lround(health / capacity * 1000)), 1, 1000);
			const u32 kind = Kind(m, m.Object(soldier + SOLDIER_KIND), P.soldier_kinds), kit = kind ? m.Read(kind + 0x8c) : KITS + 1;
			if (kit > KITS)
				return false;
			panel.kit() = static_cast<s32>(kit);
			const u32 pose = m.Read(m.Object(m.Object(soldier + SOLDIER_POSE) + 0x24) + 0x20);
			panel.pose() = pose < 4 ? static_cast<s32>(pose == 3 ? 2 : pose) : 0;
			panel.held() = panel.selected() = -1;
			// While he uses a vehicle or a fixed gun, the game shows that one's weapon and none of his own.
			const u32 ride = m.Object(player + RIDES);
			const bool rides = ride && m.Read(ride + VEHICLE_FLAGS) & VEHICLE_LISTED;
			// The display looks up in every frame what he is in, and says "none" until it has found it. When he changes his seat he is in
			// none for a moment, and the display does not know it yet. In both cases the next reading is soon enough.
			if (rides != (m.Read<s32>(display + CAR) >= 0))
				return false;
			if (!(rides ? ReadRide<P>(m, ride, display, f) : ReadWeapons<P>(m, soldier, f)))
				return false;

			// The mission is there before the page with its orders goes, but its time does not run.
			const float played = m.Read<float>(player + PLAYED);
			if (!(played > 0 && played < 36000))
				return false;
			panel.played() = static_cast<s32>(played);
			panel.score() = m.Read<s32>(reward + 0xc);
			if (panel.score() < 0 || panel.score() > 99999999)
				return false;
			if (const u32 factor = m.Read(reward + 0x14); m.Read<float>(reward) > 0 && factor >= 1 && factor <= 9)
				panel.factor() = static_cast<s32>(factor);
			const float points = m.Read<float>(boost + 4);
			panel.boost() = points >= 0 ? static_cast<s32>(std::min(points, 125.0f) * 40) : 0;

			ReadEffort(m, m.Object(gauges + 0x30), f);

			const u32 goals = m.Object(P.goals);
			if (goals)
			{
				panel.goals() = static_cast<s32>(GoalsNumber(m, goals, radar, m.Object(gauges + 0x2c)));
				for (u32 i = 0; i < std::min(m.Read(goals + 4), COMBAT_GOALS); i++)
					panel.setFinished(i, m.Read(goals + 8 + i * 12 + 8) != 0);
			}

			const float x = m.Read<float>(radar + RADAR_MIDDLE) / MAP_PIXEL, y = m.Read<float>(radar + RADAR_MIDDLE + 8) / MAP_PIXEL;
			const float turned = m.Read<float>(radar + RADAR_TURNED) * -57.29578f, wider = m.Read<float>(P.radar_wider);
			const float reach = (wider > 0 ? wider : m.Read<float>(radar + RADAR_REACH)) * RADAR_SHOWN / MAP_PIXEL;
			if (!(m.Read(display + DISPLAY_OPEN) & OPEN_MAP) || !(x >= 0 && x <= 256) || !(y >= 0 && y <= 256) || !(std::fabs(turned) < 100000) ||
				!(reach >= 1 && reach <= 128))
				return true;
			panel.east() = static_cast<s32>(std::lround(x * 16));
			panel.north() = static_cast<s32>(std::lround(y * 16));
			panel.facing() = (static_cast<s32>(std::lround(turned)) % 360 + 360) % 360;
			panel.radar() = static_cast<s32>(std::lround(reach * 16));
			const Circle circle{x, y, reach};
			const u32 side = Side(m, player);
			ReadOwnMarks(m, radar, circle, f);
			ReadVehicles<P>(m, side, circle, f);
			ReadSoldiers(m, player, side, circle, f);
			return true;
		}

		// Every picture that the game has loaded is in a tree by its name. An entry leads to a texture and, when several share one, to
		// its part of it. The texture's data are what the game sends to the GS: a packet for each page, and one for the palette.
		constexpr u32 PICTURES_AT = 0xac, PICTURE_COUNT = 1500;
		constexpr u32 PACKET_HEAD = 0x50, PACKET_WORDS = 0x40, MOST_DATA = 0x50000;

		/// What becomes one square of a picture of this file's own.
		struct Piece
		{
			u32 sheet, cell, texture;
			s32 left, top, right, bottom;
		};

		struct Sheet
		{
			const char* name;
			int columns, rows, width, height;
		};

		enum SheetNumber : u32
		{
			SHEET_MAP,
			SHEET_WEAPONS,
			SHEET_VEHICLES,
			SHEET_SIGNS,
			SHEET_FILLS, // the signs without their dark edges, to be drawn over them in a colour
			SHEET_WEDGES,
			SHEET_GRID,
			SHEET_RING,
			SHEET_RULER,
			SHEET_BAND,
			SHEET_LETTERS,
			SHEET_COUNT,
		};

		constexpr int LETTER_WIDTH = 24, LETTER_HEIGHT = 26, LETTER_LINE = 18, LETTER_COUNT = 96, LETTER_COLUMNS = 16;

		constexpr std::array<Sheet, SHEET_COUNT> SHEETS{{
			{"map", 1, 1, 256, 256},
			{"weapons", 8, COMBAT_PICTURES / 8, 80, 34},
			{"vehicles", 4, 8, 56, 30},
			{"signs", 8, 6, 36, 36},
			{"fills", 8, 6, 36, 36},
			{"wedges", 7, 1, 128, 128},
			{"grid", 1, 1, 140, 140},
			{"ring", 1, 1, 140, 140},
			{"ruler", 1, 1, 168, 44},
			{"band", 2, 1, 256, 96},
			{"letters", LETTER_COLUMNS, LETTER_COUNT / LETTER_COLUMNS, LETTER_WIDTH, LETTER_HEIGHT},
		}};

		/// The pictures that are the same in every mission, by the game's names for them.
		struct Named
		{
			std::string_view name;
			u32 sheet, cell;
		};

		constexpr Named NAMED[] = {
			{"Symbols/Kiticon_assault", SHEET_SIGNS, 0},
			{"Symbols/Kiticon_engineer", SHEET_SIGNS, 1},
			{"Symbols/Kiticon_sniper", SHEET_SIGNS, 2},
			{"Symbols/Kiticon_specops", SHEET_SIGNS, 3},
			{"Symbols/Kiticon_support", SHEET_SIGNS, 4},
			{"Hud/Stand", SHEET_SIGNS, 5},
			{"Hud/Crouch", SHEET_SIGNS, 6},
			{"Hud/Prone", SHEET_SIGNS, 7},
			{"Hud/Swim", SHEET_SIGNS, 8},
			{"Hud/Minimap/pointything", SHEET_SIGNS, 9},
			{"hud/GPS_BLIP.tga", SHEET_SIGNS, 10},
			{"hud/Minimap/MAP_outer_marker.tga", SHEET_SIGNS, 11},
			{"hud/Minimap/MAP_outer_marker_next.tga", SHEET_SIGNS, 12},
			{"hud/Minimap/MAP_inner_marker.tga", SHEET_SIGNS, 13},
			{"hud/Minimap/MAP_finish_marker.tga", SHEET_SIGNS, 14},
			{"hud/Minimap/Frustum.tga", SHEET_SIGNS, 15},
			// From 16 on come the signs of the vehicles.
			{"Hud/vehiclecirclefill", SHEET_SIGNS, 32},
			{"Hud/vehiclecircle", SHEET_SIGNS, 33},
			{"Hud/multiply_x", SHEET_SIGNS, 34},
			{"Hud/2", SHEET_SIGNS, 36},
			{"Hud/3", SHEET_SIGNS, 37},
			{"Hud/4", SHEET_SIGNS, 38},
			{"Hud/5", SHEET_SIGNS, 39},
			{"Hud/6", SHEET_SIGNS, 40},
			{"Hud/7", SHEET_SIGNS, 41},
			{"Hud/8", SHEET_SIGNS, 42},
			{"Hud/9", SHEET_SIGNS, 43},
			{"hud/Battleometer/task0.tga", SHEET_WEDGES, 0},
			{"hud/Battleometer/task1.tga", SHEET_WEDGES, 1},
			{"hud/Battleometer/task2.tga", SHEET_WEDGES, 2},
			{"hud/Battleometer/task3.tga", SHEET_WEDGES, 3},
			{"hud/Battleometer/task4.tga", SHEET_WEDGES, 4},
			{"hud/Battleometer/task5.tga", SHEET_WEDGES, 5},
			{"hud/Battleometer/task6.tga", SHEET_WEDGES, 6},
			{"Hud/BoostBar/MapBorder", SHEET_GRID, 0},
			{"Hud/BoostBar/EnhancementBar", SHEET_RING, 0},
			{"Hud/bar", SHEET_RULER, 0},
			{"Pause_Composite7.tga", SHEET_BAND, 0},
			{"Pause_Composite9.tga", SHEET_BAND, 1},
		};
		constexpr u32 VEHICLE_SIGNS = 16;
		constexpr std::string_view VEHICLE_FOLDER = "vehicles/", LETTERS_NAME = "EAFont/Univer24.tga";

		// A letter's record in the game's font: the character, its size and place in the texture, where it goes, and how far the next one is.
		constexpr u32 FONT_ENTRY = 0x114, LETTER_SIZE = 16;

		/// What the emulator's thread copies, one after the other: these counts, the pieces, how wide each letter is, the numbers of the
		/// vehicles' names, and for each texture its size and data.
		struct Copied
		{
			u32 pieces, textures;
			std::array<float, LETTER_COUNT> wide;
			std::array<s32, 32> vehicles;
			std::array<s8, LETTER_COUNT * 2> put; // where a letter goes in its square
		};

		struct TextureHead
		{
			u32 width, height, size;
		};

		class Collector
		{
		public:
			Collector(const Memory& m, u32 texture_class)
				: m(m)
				, texture_class(texture_class)
			{
			}

			/// Notes a picture of the game. False when it is none.
			bool Add(u32 handle, u32 sheet, u32 cell)
			{
				const u32 texture = handle ? m.Object(handle) : 0;
				const u32 width = m.Read<u16>(texture), height = m.Read<u16>(texture + 2), data = m.Object(texture + 0xc), size = m.Read(texture + 0x10);
				if (!texture || m.Read(texture + 8) != texture_class || !data || width < 8 || width > 512 || height < 8 || height > 512 ||
					size < PACKET_HEAD * 2 || size > MOST_DATA || data > m.bytes.size() - size)
					return false;
				Piece piece{sheet, cell, 0, 0, 0, static_cast<s32>(width), static_cast<s32>(height)};
				if (const u32 parts = m.Object(handle + 4))
				{
					const u32 part = m.Object(parts) + m.Read(handle + 8) * 0x20;
					piece.left = m.Read<s32>(part);
					piece.top = m.Read<s32>(part + 4);
					piece.right = m.Read<s32>(part + 8);
					piece.bottom = m.Read<s32>(part + 0xc);
				}
				if (piece.left < 0 || piece.top < 0 || piece.right <= piece.left || piece.bottom <= piece.top || piece.right > static_cast<s32>(width) ||
					piece.bottom > static_cast<s32>(height))
					return false;
				piece.texture = Texture(texture, width, height, data, size);
				pieces.push_back(piece);
				return true;
			}

			u32 Texture(u32 texture, u32 width, u32 height, u32 data, u32 size)
			{
				const auto known = std::find(textures.begin(), textures.end(), texture);
				if (known != textures.end())
					return static_cast<u32>(known - textures.begin());
				textures.push_back(texture);
				const TextureHead head{width, height, size};
				const u8* from = reinterpret_cast<const u8*>(&head);
				bytes.insert(bytes.end(), from, from + sizeof(head));
				bytes.insert(bytes.end(), m.bytes.begin() + data, m.bytes.begin() + data + size);
				return static_cast<u32>(textures.size()) - 1;
			}

			const Memory& m;
			const u32 texture_class;
			std::vector<Piece> pieces;
			std::vector<u32> textures;
			Buffer bytes;
		};

		/// The game's list of pictures for the weapons, by their numbers.
		void AddWeapons(const Memory& m, u32 gauges, Collector& to)
		{
			const u32 head = m.Object(m.Object(gauges + 0x14) + 0x24);
			std::vector<u32> open{head ? m.Object(head + 4) : 0};
			for (u32 n = 0; !open.empty() && n < COMBAT_PICTURES * 2; n++)
			{
				const u32 node = open.back();
				open.pop_back();
				if (!node)
					continue;
				open.push_back(m.Object(node + 8));
				open.push_back(m.Object(node + 0xc));
				to.Add(m.Object(node + 0x14), SHEET_WEAPONS, m.Read(node + 0x10));
			}
		}

		/// The letters of the font, whose texture is one of the game's pictures.
		void AddLetters(const Memory& m, u32 fonts, u32 handle, Collector& to, Copied& copied)
		{
			const u32 font = m.Object(m.Object(fonts) + FONT_ENTRY + 4), count = std::min<u32>(m.Read<u16>(font + 10), 256);
			const u32 letters = font + m.Read(font + 0x14);
			if (!font)
				return;
			for (u32 i = 0; i < count; i++)
			{
				const u32 letter = letters + i * LETTER_SIZE, code = m.Read<u16>(letter) - 0x20u;
				if (code >= LETTER_COUNT)
					continue;
				copied.wide[code] = m.Read<u8>(letter + 14);
				copied.put[code * 2] = m.Read<s8>(letter + 9);
				copied.put[code * 2 + 1] = m.Read<s8>(letter + 10);
				const s32 width = m.Read<u8>(letter + 2), height = m.Read<u8>(letter + 3), left = m.Read<u16>(letter + 4), top = m.Read<u16>(letter + 6);
				if (!width || !height || !to.Add(handle, SHEET_LETTERS, code))
					continue;
				Piece& piece = to.pieces.back();
				if (left + width > piece.right || top + height > piece.bottom)
					to.pieces.pop_back();
				else
					piece.left = left, piece.top = top, piece.right = left + width, piece.bottom = top + height;
			}
		}

		template <const Program& P>
		bool GatherPictures(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const u32 display = m.Object(P.display), gauges = display ? m.Object(display + DISPLAY_GAUGES) : 0;
			const u32 radar = gauges ? m.Object(gauges + RADAR) : 0, renderer = gauges ? m.Object(gauges + 4) : 0;
			const u32 head = renderer ? m.Object(renderer + PICTURES_AT) : 0;
			if (!radar || !head || m.Read(radar + 0x14) != P.radar_class)
				return false;
			Collector to(m, P.texture_class);
			Copied copied{};
			if (!to.Add(m.Object(radar + RADAR_MAP), SHEET_MAP, 0))
				return false;
			AddWeapons(m, gauges, to);
			for (u32 i = 1; i <= COMBAT_TYPES; i++)
				to.Add(m.Object(radar + 0x30 + i * 4), SHEET_SIGNS, VEHICLE_SIGNS + i);
			std::vector<u32> open{m.Object(head + 4)};
			u32 vehicles = 0;
			for (u32 n = 0; !open.empty() && n < PICTURE_COUNT; n++)
			{
				const u32 node = open.back();
				open.pop_back();
				if (!node)
					continue;
				open.push_back(m.Object(node + 8));
				open.push_back(m.Object(node + 0xc));
				const Bytes text = Text(m, node + 0x10);
				const std::string_view name(reinterpret_cast<const char*>(text.data()), text.size());
				const u32 handle = m.Object(node + 0x20);
				if (name.starts_with(VEHICLE_FOLDER) && vehicles < copied.vehicles.size() && to.Add(handle, SHEET_VEHICLES, vehicles))
					copied.vehicles[vehicles++] = NameNumber(text);
				else if (name == LETTERS_NAME)
					AddLetters(m, P.fonts, handle, to, copied);
				else if (const auto named = std::ranges::find(NAMED, name, &Named::name); named != std::end(NAMED))
					to.Add(handle, named->sheet, named->cell);
			}
			copied.pieces = static_cast<u32>(to.pieces.size());
			copied.textures = static_cast<u32>(to.textures.size());
			const auto put = [&](const void* from, size_t size) {
				const u8* first = static_cast<const u8*>(from);
				data.insert(data.end(), first, first + size);
			};
			data.clear();
			data.reserve(sizeof(copied) + to.pieces.size() * sizeof(Piece) + to.bytes.size());
			put(&copied, sizeof(copied));
			put(to.pieces.data(), to.pieces.size() * sizeof(Piece));
			data.insert(data.end(), to.bytes.begin(), to.bytes.end());
			return true;
		}

		/// Turns what the game sends to the GS for one texture into its colours.
		std::vector<u32> Unpacked(const TextureHead& head, Bytes data)
		{
			// The packets first, so that the last one is known as the palette.
			std::vector<Bytes> packets;
			for (size_t at = 0x10; at + PACKET_HEAD < data.size();)
			{
				const size_t size = (Word(&data[at + PACKET_WORDS]) & 0x7fff) * 16;
				at += PACKET_HEAD;
				if (size > data.size() - at)
					break;
				packets.push_back(data.subspan(at, size));
				at += size;
			}
			if (packets.size() < 2)
				return {};
			const Bytes colours = packets.back();
			packets.pop_back();
			const int depth = colours.size() == 1024 ? 8 : 4;
			if (depth == 4 && colours.size() != 64)
				return {};
			Buffer palette(colours.begin(), colours.end());
			if (depth == 4)
			{
				// It is sent as two rows of 16 pixels of 16 bits, and used as two rows of 8 of 32.
				Buffer sent(256);
				for (int i = 0; i < 32; i++)
					std::memcpy(&sent[Position(i % 16, i / 16, 64, 16) * 2], &colours[i * 2], 2);
				for (int i = 0; i < 16; i++)
					std::memcpy(&palette[i * 4], &sent[Position(i % 8, i / 8, 64, 32) * 4], 4);
			}
			const int width = static_cast<int>(head.width), height = static_cast<int>(head.height), page_width = 128, page_height = depth == 4 ? 128 : 64;
			const int across = (width + page_width - 1) / page_width, down = (height + page_height - 1) / page_height;
			if (packets.size() < static_cast<size_t>(across * down))
				return {};
			std::vector<u32> picture(width * height);
			for (int i = 0; i < across * down; i++)
			{
				const int left = i % across * page_width, top = i / across * page_height;
				GamePanels::Texture page{"", std::min(page_width, width), std::min(page_height, height), depth, Layout::Upload, 0, 0};
				const bool good = Decode(page, packets[i], palette, [&](const char*, int w, int h, int, const std::vector<u32>& pixels) {
					for (int y = 0; y < std::min(h, height - top); y++)
						std::copy_n(&pixels[y * w], std::min(w, width - left), &picture[(top + y) * width + left]);
					return true;
				});
				if (!good)
					return {};
			}
			return picture;
		}

		/// Where the map has yellow and black stripes the mission does not go. They stay, but much darker, so that the ground stands out.
		void DimStripes(std::vector<u32>& map)
		{
			for (u32& pixel : map)
			{
				const u32 red = pixel >> 16 & 0xff, green = pixel >> 8 & 0xff, blue = pixel & 0xff;
				const bool black = red + green + blue < 30, yellow = red > blue + 40 && green > blue + 40;
				if (black)
					pixel = 0;
				else if (yellow)
					pixel = 0x20ffff00;
			}
		}

		/// Which part of the map the mission goes to: left, top, right and bottom in its pixels.
		std::array<float, 4> Ground(const std::vector<u32>& map)
		{
			int left = 255, top = 255, right = 0, bottom = 0;
			for (int i = 0; i < static_cast<int>(map.size()); i++)
			{
				if (map[i] >> 24 < 0x40)
					continue;
				left = std::min(left, i % 256);
				right = std::max(right, i % 256);
				top = std::min(top, i / 256);
				bottom = std::max(bottom, i / 256);
			}
			return right > left && bottom > top ? std::array{float(left), float(top), right + 1.f, bottom + 1.f} : std::array{0.f, 0.f, 256.f, 256.f};
		}

		bool DrawPictures(Bytes data, const Publish& publish)
		{
			Copied copied;
			if (data.size() < sizeof(copied))
				return false;
			std::memcpy(&copied, data.data(), sizeof(copied));
			data = data.subspan(sizeof(copied));
			if (copied.pieces > data.size() / sizeof(Piece))
				return false;
			std::vector<Piece> pieces(copied.pieces);
			std::memcpy(pieces.data(), data.data(), pieces.size() * sizeof(Piece));
			data = data.subspan(pieces.size() * sizeof(Piece));

			std::array<std::vector<u32>, SHEET_COUNT> pictures;
			for (u32 i = 0; i < copied.textures; i++)
			{
				TextureHead head;
				if (data.size() < sizeof(head))
					return false;
				std::memcpy(&head, data.data(), sizeof(head));
				data = data.subspan(sizeof(head));
				if (head.size > data.size())
					return false;
				const std::vector<u32> texture = Unpacked(head, data.first(head.size));
				data = data.subspan(head.size);
				if (texture.empty())
					continue;
				for (const Piece& piece : pieces)
				{
					if (piece.texture != i || piece.sheet >= SHEET_COUNT)
						continue;
					const Sheet& sheet = SHEETS[piece.sheet];
					if (piece.cell >= static_cast<u32>(sheet.columns * sheet.rows))
						continue;
					std::vector<u32>& to = pictures[piece.sheet];
					to.resize(sheet.columns * sheet.width * sheet.rows * sheet.height);
					// In the middle of its square, and a letter where the font has it.
					const int width = std::min(piece.right - piece.left, sheet.width), height = std::min(piece.bottom - piece.top, sheet.height);
					int x = (sheet.width - width) / 2, y = (sheet.height - height) / 2;
					if (piece.sheet == SHEET_LETTERS)
					{
						x = std::clamp(copied.put[piece.cell * 2] + 1, 0, sheet.width - width);
						y = std::clamp(copied.put[piece.cell * 2 + 1] + LETTER_LINE, 0, sheet.height - height);
					}
					else if (piece.sheet == SHEET_BAND)
						y = 0;
					const int row = sheet.columns * sheet.width;
					x += static_cast<int>(piece.cell) % sheet.columns * sheet.width;
					y += static_cast<int>(piece.cell) / sheet.columns * sheet.height;
					for (int line = 0; line < height; line++)
						std::copy_n(&texture[(piece.top + line) * head.width + piece.left], width, &to[(y + line) * row + x]);
				}
			}

			if (pictures[SHEET_MAP].empty())
				return false;
			DimStripes(pictures[SHEET_MAP]);
			for (const u32 pixel : pictures[SHEET_SIGNS])
				pictures[SHEET_FILLS].push_back(((pixel >> 24) * (pixel >> 8 & 0xff) / 255) << 24 | 0xffffff);
			for (u32 i = 0; i < SHEET_COUNT; i++)
			{
				const Sheet& sheet = SHEETS[i];
				if (!pictures[i].empty() && !publish(sheet.name, sheet.columns * sheet.width, sheet.rows * sheet.height, -1, pictures[i]))
					return false;
			}
			std::vector<std::array<float, 1>> wide;
			for (const float value : copied.wide)
				wide.push_back({value});
			std::vector<std::array<s32, 1>> vehicles;
			for (const s32 value : copied.vehicles)
				vehicles.push_back({value});
			return PublishNumbers(publish, "wide", wide) && PublishNumbers(publish, "names", vehicles) &&
				   PublishNumbers(publish, "ground", std::vector{Ground(pictures[SHEET_MAP])});
		}

		template <const Program& P>
		constexpr Drawing PICTURES{GatherPictures<P>, DrawPictures};

		/// The lines of text for the page: his rank, his name and the goals of the mission.
		struct Line
		{
			char text[COMBAT_LINE];
		};

		/// A corner of an area to look at, in pixels of the map.
		struct Corner
		{
			float area, x, y;
		};

		constexpr u32 AREA_CORNERS = 48;

		/// A text of 16-bit characters, without those that are not in Latin-1.
		Line ReadLine(const Memory& m, u32 text)
		{
			Line line{};
			if (text < 0x100000)
				return line;
			for (u32 i = 0, put = 0; put < sizeof(line.text) - 1; i++)
			{
				const u16 code = m.Read<u16>(text + i * 2);
				if (!code)
					break;
				if (code < 0x100)
					line.text[put++] = static_cast<char>(code < 0x20 ? 0x20 : code);
			}
			return line;
		}

		template <const Program& P>
		bool GatherGoals(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const u32 display = m.Object(P.display), gauges = display ? m.Object(display + DISPLAY_GAUGES) : 0;
			const u32 radar = gauges ? m.Object(gauges + RADAR) : 0, name = gauges ? m.Object(gauges + 0x2c) : 0, goals = m.Object(P.goals);
			if (!radar || !name || !goals || m.Read(radar + 0x14) != P.radar_class)
				return false;
			std::vector<Line> lines{ReadLine(m, m.Read(name + 0x70)), ReadLine(m, m.Read(name + 0x74))};
			for (u32 i = 0; i < std::min(m.Read(goals + 4), COMBAT_GOALS); i++)
				lines.push_back(ReadLine(m, m.Read(goals + 8 + i * 12)));
			std::vector<Corner> corners;
			const u32 used = m.Read(radar + RADAR_AREAS_USED);
			for (u32 i = 0; i < RADAR_AREA_COUNT; i++)
			{
				const u32 area = radar + RADAR_AREAS + i * RADAR_AREA_SIZE, points = m.Object(area + 4);
				for (u32 k = 0; points && used >> i & 1 && k < std::min(m.Read(area + 8), AREA_CORNERS); k++)
					corners.push_back({float(i), m.Read<float>(points + k * 8) / MAP_PIXEL, m.Read<float>(points + k * 8 + 4) / MAP_PIXEL});
			}
			data.assign({static_cast<u8>(lines.size()), 0, 0, 0});
			const u8* first = reinterpret_cast<const u8*>(lines.data());
			data.insert(data.end(), first, first + lines.size() * sizeof(Line));
			first = reinterpret_cast<const u8*>(corners.data());
			data.insert(data.end(), first, first + corners.size() * sizeof(Corner));
			return true;
		}

		bool DrawGoals(Bytes data, const Publish& publish)
		{
			if (data.size() < 4 || data.size() - 4 < data[0] * sizeof(Line))
				return false;
			std::vector<Line> lines(data[0]);
			data = data.subspan(4);
			std::memcpy(lines.data(), data.data(), lines.size() * sizeof(Line));
			data = data.subspan(lines.size() * sizeof(Line));
			// One that is nowhere, so that the page does not keep the areas from before when there are no more.
			std::vector<Corner> corners(1 + data.size() / sizeof(Corner), Corner{-1, 0, 0});
			std::memcpy(corners.data() + 1, data.data(), (corners.size() - 1) * sizeof(Corner));
			return PublishNumbers(publish, "lines", lines) && PublishNumbers(publish, "areas", corners);
		}

		template <const Program& P>
		constexpr Drawing GOAL_LINES{GatherGoals<P>, DrawGoals};

		constexpr Texture Drawn(const char* name, const Drawing& drawing)
		{
			Texture t{name, 0, 0, 4, Layout::Linear, 0, 0};
			t.drawing = &drawing;
			return t;
		}

		template <const Program& P>
		constexpr std::array<Texture, 2> COMBAT_TEXTURES{Drawn("map", PICTURES<P>), Drawn("lines", GOAL_LINES<P>)};

		// The gauges are objects of classes, and a class has a table of its functions in the program's data. The one that draws is
		// replaced by one that does nothing, or by the part of it that has nothing to do with the gauge. The radar still has to run, for
		// it notes who can be seen, so it draws beyond the screen's edge and without any colour.
		template <const Program& P>
		std::vector<Switch> CombatSwitches(const Memory& m)
		{
			constexpr u32 all = 0xffffffff;
			const Switch fixed[] = {
				{Bit(Item::Health), P.health, all, P.nothing, P.draw_health, true},
				{Bit(Item::Weapon) | Bit(Item::Ammunition), P.weapon, all, P.nothing, P.draw_weapon, true},
				{Bit(Item::Score), P.score, all, P.flying, P.draw_score, true},
				{Bit(Item::Clock), P.clock, all, P.nothing, P.draw_clock, true},
				{Bit(Item::Rank), P.rank, all, P.nothing, P.draw_rank, true},
				{Bit(Item::Map), P.radar_left, all, 0x44480000, 0x42dc0000, true},
			};
			return FixedSwitches(m, fixed);
		}

		template <const Program& P>
		constexpr Panel PANEL = {.read = ReadModernCombat<P>, .memory = COMBAT_TEXTURES<P>, .switches = CombatSwitches<P>};
	} // namespace

	constexpr Panel ModernCombatPanel = PANEL<US>;
	constexpr Panel ModernCombatEuropePanel = PANEL<EUROPE>;
} // namespace GamePanels

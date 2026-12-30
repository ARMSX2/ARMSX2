// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Ace Combat 5: The Unsung War, the US disc. The whole game is one program, so its functions and its fixed data stay in
// place. Everything else is found from one pointer.

#include "GamePanels/AceCombat5Frame.h"
#include "panels/AceCombat5/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>
#include <vector>

namespace GamePanels
{
	namespace
	{
		constexpr float PI = std::numbers::pi_v<float>;

		/// The game's world is a square with this side around its origin. x grows to the east and z to the south.
		constexpr float WORLD = 524288;

		// A mission has a list of squadrons, the player's first, and each has a list of its members. These are the sizes of
		// their records.
		constexpr u32 SQUADRON = 0x140, MEMBER = 0x410;

		struct Squadron
		{
			u32 side; // 0 the player's own, 1 friends, 3 neutral, the others foes
			bool there; // whether it is on the map already
			u32 members, count;
		};

		/// What the game draws the player's cockpit from.
		struct Cockpit
		{
			u32 display = 0; // the numbers it shows, or 0 while the game shows no cockpit
			u32 plane; // the player's record as a member of a squadron
			u32 weapons; // everything that has been fired
			u32 squadrons, count;
		};

		Squadron SquadronAt(const Memory& m, const Cockpit& c, u32 index)
		{
			const u32 at = c.squadrons + index * SQUADRON;
			const u32 members = m.Object(at + 0xe4), count = m.Read(at + 0xe8);
			constexpr u32 most = 64;
			return {m.Read<u8>(at + 0x115), (m.Read(at + 0xf0) & 2) != 0, members, members && count <= most ? count : 0};
		}

		/// What a member has a pointer to a pointer to, or 0: its type, which starts with its name, and its part in the mission.
		constexpr u32 TYPE = 0x160, PART = 0x164;

		u32 RecordOf(const Memory& m, u32 link)
		{
			const u32 record = m.Object(link);
			return record ? m.Object(record) : 0;
		}

		u32 TypeOf(const Memory& m, u32 member)
		{
			return RecordOf(m, member + TYPE);
		}

		Cockpit FindCockpit(const Memory& m)
		{
			// The table of the game's modes, then which of them runs and its step. This one is a mission being flown.
			const u32 system = m.Object(0x4432ac), state = system ? m.Object(system + 0x4c60) : 0;
			if (!state || m.Read(state) != 0x3c7f88 || m.Read<u8>(state + 8) != 1 || m.Read<u8>(state + 9) != 0x12)
				return {};
			// One of the game's modes has two players on one screen. The panel has room for one.
			const u32 mission = m.Object(system + 0x4c74);
			const u32 player = mission && m.Read<u8>(mission + 0x9c0f7) == 1 ? m.Object(mission + 0x9be2c) : 0;
			const u32 list = player ? m.Object(player + 0x1adc) : 0, squadrons = list ? m.Object(list) : 0;
			const u32 plane = squadrons ? m.Object(squadrons + 0xe4) : 0, display = player + 0x1230;
			// The game decides for every picture whether it has a cockpit, and leaves it out with this bit.
			constexpr u8 hidden = 4;
			if (!plane || m.Read(display + 0x454) != plane || (m.Read<u8>(display + 0x4da) & hidden) || !(m.Read(plane + 0x198) & 1))
				return {};
			return {display, plane, m.Object(player + 0x1acc), squadrons, m.Read<u8>(list + 0x20)};
		}

		/// A place on the radar or on the map, in tenths of the game's pixels from its middle.
		struct Spot
		{
			float right, up;
		};

		/// What the radar shows now, or the map that the game puts in its place while the player holds a button.
		struct View
		{
			float x, z; // the middle
			float turn; // clockwise from north, what is up
			float scale; // tenths of a pixel for each unit of the world
			float sides, above, below; // how far it shows
			bool map;

			Spot At(float px, float pz) const
			{
				const float east = (px - x) * scale, north = (z - pz) * scale;
				return {east * std::cos(turn) - north * std::sin(turn), east * std::sin(turn) + north * std::cos(turn)};
			}

			/// Whether any of a mark there is to be seen. They are up to 14 pixels wide.
			bool Shows(const Spot& s) const
			{
				constexpr float half = 70;
				return std::abs(s.right) < sides + half && s.up < above + half && s.up > -below - half;
			}
		};

		struct Mark
		{
			Spot spot;
			SkyMark kind;
			u32 turn; // in 16ths clockwise from up
			s32 bits;

			float Distance() const { return std::hypot(spot.right, spot.up); }
			void Write(AceCombat5Frame panel, u32 index) const
			{
				panel.setRight(index, std::lround(spot.right));
				panel.setUp(index, std::lround(spot.up));
				panel.setKind(index, static_cast<s32>(kind));
				panel.setTurn(index, turn);
				panel.setOnGround(index, bits & SKY_GROUND);
				panel.setChosen(index, bits & SKY_CHOSEN);
				panel.setGoal(index, bits & SKY_GOAL);
			}
		};

		/// Whether this part of the world is one the radar sees nothing of. The game has a bit for each of 16 by 16 squares.
		bool IsHidden(const Memory& m, u32 display, float x, float z)
		{
			const auto square = [](float at) { return static_cast<u32>(std::clamp((at + WORLD / 2) * 16 / WORLD, 0.0f, 15.0f)); };
			const u32 rows = m.Object(display + 0x428);
			return rows && (m.Read<u16>(rows + square(z) * 2) >> square(x) & 1);
		}

		/// The numbers of types that are no machines but something on the radar: jamming, and a frame without a machine in
		/// it. The ones between the first and the last are areas and lines.
		constexpr u16 FIRST_SIGN = 0x1f6, JAMMING = 0x1f8, EMPTY_FRAME = 0x1fe;

		/// The foes whose damage shows, and who wait on the rim when they are far away. Side 2 are others that are not friends.
		constexpr bool IsFoe(u32 side) { return side == 4 || side == 5; }

		SkyMark KindOf(const Memory& m, u32 member, u32 side, u32 type)
		{
			if (side == 1)
				return SkyMark::Friend;
			if (side == 0 || side == 3)
				return SkyMark::Wingman;
			if (!IsFoe(side))
				return SkyMark::Foe;
			// The colour changes with the damage, in percent.
			const s32 most = m.Read<u8>(type + 0x62), damage = most ? 100 - m.Read<s16>(member + 0x31c) * 100 / most : 0;
			return damage > 70 ? SkyMark::BrokenFoe : damage > 0 ? SkyMark::HurtFoe : SkyMark::Foe;
		}

		/// Some types are hard to see. Behind the player there is a cone where the radar misses them, and at its edge the game
		/// fades them out over 20 degrees. They count as seen while they show for the most part.
		bool IsSeen(const Memory& m, u32 member, u32 type, u32 plane, float x, float z)
		{
			const float angle = m.Read<u8>(type + 0x6a);
			if (angle == 0 || m.Read<u8>(member + 0x1e1))
				return true;
			const float turn = m.Read<float>(plane + 0x204);
			const float dx = x - m.Read<float>(plane + 0x1f0), dz = z - m.Read<float>(plane + 0x1f8);
			const float behind = (dx * std::sin(turn) + dz * std::cos(turn)) / std::hypot(dx, dz);
			return std::acos(std::clamp(behind, -1.0f, 1.0f)) * 180 / PI > angle + 10;
		}

		/// The marks, as the game's own functions for the radar and for the map choose them.
		std::vector<Mark> MarksOf(const Memory& m, const Cockpit& c, const View& view)
		{
			// The radar is round behind its frame, a little larger than the frame is high.
			constexpr float round = 898.9f, farthest = 61440;
			const u32 chosen = m.Read(c.display + 0x450);
			std::vector<Mark> marks, beyond;
			bool foe_in_view = false;
			for (u32 i = 0; i < c.count; i++)
			{
				const Squadron s = SquadronAt(m, c, i);
				if (!s.there)
					continue;
				for (u32 n = 0; n < s.count; n++)
				{
					const u32 member = s.members + n * MEMBER, type = TypeOf(m, member), flags = m.Read(member + 0x198);
					// 2 is for one that is there. Of the player's own side the first is himself.
					if (!type || !(flags & 2) || (s.side == 0 && n == 0))
						continue;
					// Some are never on a radar, and others not now. Then there are a few marks of the game's own, which are not machines.
					const bool framed = m.Read<u8>(type + 0x67) & 0x20;
					const u16 number = m.Read<u16>(type + 0x60);
					if ((s.side != 0 && ((flags & 0x2000) || (!framed && (m.Read<u8>(type + 0x65) == 3 || (flags & 0x10000))))) ||
						(number >= FIRST_SIGN && number < EMPTY_FRAME))
						continue;
					const float x = m.Read<float>(member + 0x1f0), z = m.Read<float>(member + 0x1f8);
					const float facing = m.Read<float>(member + 0x204);
					if (!(std::abs(x) < WORLD && std::abs(z) < WORLD && std::abs(facing) < 10) || IsHidden(m, c.display, x, z))
						continue;

					const SkyMark kind = KindOf(m, member, s.side, type);
					const Spot spot = view.At(x, z);
					const bool armed = IsFoe(s.side);
					const bool within = view.map || std::hypot(spot.right, spot.up) <= round;
					if (!within)
					{
						if (armed && std::hypot(spot.right, spot.up) < farthest * view.scale)
							beyond.push_back({spot, SkyMark::Beyond, static_cast<u32>(kind), 0});
						continue;
					}
					if (!IsSeen(m, member, type, c.plane, x, z))
						continue;
					foe_in_view |= armed && (std::abs(spot.right) < view.sides || (spot.up < SKY_REACH && spot.up > -view.below));
					if (!view.Shows(spot))
						continue;
					if (framed)
						marks.push_back({spot, SkyMark::Frame, static_cast<u32>(number == EMPTY_FRAME ? SkyMark::Wingman : kind), 0});
					if (number == EMPTY_FRAME)
						continue;
					// A target of the mission has a ring until it is done with. In the arcade mode its type says so.
					const u32 part = RecordOf(m, member + PART);
					const bool goal = !framed && ((armed && part && (m.Read<u8>(part + 0x19) & 1) && !(flags & 0x1000)) ||
									  (m.Read<u8>(c.display + 0x18) == 1 && m.Read<u8>(type + 0x71)));
					// What a type does not say is known by which of its records are there.
					const u8 sort = m.Read<u8>(type + 0x65);
					const bool flies = sort ? sort == 1 : m.Read(member + 0x2a4) || (!m.Read(member + 0x2a8) && m.Read(member + 0x2ac));
					marks.push_back({spot, kind, static_cast<u32>(std::lround((-facing - view.turn) * 8 / PI)),
						(flies ? 0 : SKY_GROUND) | (member == chosen && s.side != 0 ? SKY_CHOSEN : 0) | (goal ? SKY_GOAL : 0)});
				}
			}
			if (view.map)
				return marks;

			// Without a foe on the radar the three nearest are on its rim.
			if (!foe_in_view)
			{
				std::ranges::sort(beyond, {}, &Mark::Distance);
				beyond.resize(std::min<size_t>(beyond.size(), 3));
				for (Mark& mark : beyond)
				{
					mark.spot = {std::clamp(mark.spot.right, -view.sides, view.sides), std::clamp(mark.spot.up, -view.below, view.above)};
					marks.push_back(mark);
				}
			}
			return marks;
		}

		/// Adds what flies towards somebody and is on the radar.
		void AddMissiles(const Memory& m, const Cockpit& c, const View& view, std::vector<Mark>& marks)
		{
			if (!c.weapons || view.map)
				return;
			// Missiles have a list of 16, with a bit for each that flies, and so have four kinds of special weapons. Of those the
			// game has loaded up to four, by number.
			struct Kind
			{
				u8 number;
				u32 flying, first, size;
			};
			constexpr std::array<Kind, 5> kinds = {{{0, 0x600, 0xf0, 0x50}, {1, 0x1820, 0x1850, 0x60}, {11, 0x10990, 0x109c0, 0x60},
				{14, 0x11670, 0x116a0, 0x60}, {15, 0x12350, 0x12380, 0x60}}};
			const float height = m.Read<float>(c.plane + 0x1f4);
			for (const Kind& kind : kinds)
			{
				bool loaded = kind.number == 0;
				for (u32 i = 0; i < 4; i++)
					loaded |= m.Read<u8>(c.weapons + 0x182c8 + i) == kind.number;
				const u32 flying = loaded ? m.Read(c.weapons + kind.flying) : 0;
				for (u32 i = 0; i < 16; i++)
				{
					if (!(flying >> i & 1))
						continue;
					const u32 at = c.weapons + kind.first + i * kind.size;
					const float x = m.Read<float>(at), y = m.Read<float>(at + 4), z = m.Read<float>(at + 8);
					const float to_x = m.Read<float>(at + 0x20), to_z = m.Read<float>(at + 0x28);
					const Spot spot = view.At(x, z);
					// The game measures these with the height.
					if (!(std::hypot(spot.right, spot.up, (y - height) * view.scale) <= SKY_REACH) || !std::isfinite(to_x + to_z) || !view.Shows(spot))
						continue;
					marks.push_back({spot, SkyMark::Missile, static_cast<u32>(std::lround((std::atan2(to_x, -to_z) - view.turn) * 8 / PI)), 0});
				}
			}
		}

		/// What a radar of the foes sees, also in tenths of the game's pixels.
		struct Ring
		{
			Spot middle;
			float radius;

			void Write(AceCombat5Frame panel, u32 index) const
			{
				// Of a very large one only the edge nearest to the middle of the radar is kept, on a smaller circle.
				constexpr float most = 9000;
				float part = 0.1f;
				if (radius > most)
				{
					const float distance = std::hypot(middle.right, middle.up);
					part *= distance > 0 ? std::max(distance - radius + most, 0.0f) / distance : 0;
				}
				panel.setRight(index, std::lround(middle.right * part));
				panel.setUp(index, std::lround(middle.up * part));
				panel.setRadius(index, std::lround(std::min(radius, most) / 10));
			}
		};

		/// The circles that the player has to go around in some missions.
		std::vector<Ring> RingsOf(const Memory& m, const Cockpit& c, const View& view)
		{
			const u32 circles = m.Read<u8>(c.display + 0x19) ? 0 : m.Object(c.display), lists = circles ? m.Object(circles) : 0;
			const u32 head = lists ? m.Object(lists) : 0, places = lists ? m.Object(lists + 4) : 0;
			const u32 sizes = circles ? m.Object(circles + 0xc) : 0;
			constexpr u32 most = 256;
			const float scale = view.map ? view.scale : view.scale * SKY_RINGS / SKY_REACH, sides = view.map ? view.sides : SKY_RINGS;
			const u32 count = head && places && sizes ? std::min<u32>(m.Read<u16>(head), most) : 0;
			std::vector<Ring> rings;
			for (u32 i = 0; i < count; i++)
			{
				const u32 place = m.Object(places + i * 0x10);
				const float x = place ? m.Read<float>(place) : WORLD, z = place ? m.Read<float>(place + 4) : WORLD;
				const float radius = m.Read<float>(sizes + i * 4) * scale;
				if (!(std::abs(x) < WORLD && std::abs(z) < WORLD && radius > 0 && radius < WORLD))
					continue;
				Spot spot = view.At(x, z);
				spot = {spot.right * scale / view.scale, spot.up * scale / view.scale};
				if (std::abs(spot.right) - radius < sides && spot.up - radius < view.above && spot.up + radius > -view.below)
					rings.push_back({spot, radius});
			}
			return rings;
		}

		/// Whether the mission has one of these signs now.
		bool HasSign(const Memory& m, const Cockpit& c, u16 first, u16 last)
		{
			for (u32 i = 0; i < c.count; i++)
			{
				const Squadron s = SquadronAt(m, c, i);
				for (u32 n = 0; n < s.count; n++)
				{
					const u32 member = s.members + n * MEMBER, type = TypeOf(m, member);
					const u16 number = type ? m.Read<u16>(type + 0x60) : 0;
					if (number >= first && number <= last && (m.Read(member + 0x198) & 3) == 3)
						return true;
				}
			}
			return false;
		}

		/// What the radar shows now, or nothing when its numbers are wild.
		std::optional<View> ViewOf(const Memory& m, const Cockpit& c)
		{
			const float x = m.Read<float>(c.display + 0xa0), z = m.Read<float>(c.display + 0xa8), heading = -m.Read<float>(c.display + 0xbc);
			// A quarter, a half or all of the world, and 0 without the map. In between it grows.
			const float part = m.Read<float>(c.display + 0x470), reach = m.Read<float>(c.display + 0x47c);
			if (!(part >= 0 && part <= 0.5f && reach > 1000 && reach < WORLD))
				return {};
			if (part == 0)
				return View{x, z, heading, SKY_REACH / reach, SKY_SIDE, SKY_AHEAD, SKY_BEHIND, false};
			// It never shows more than the world.
			const float inside = (0.5f - part) * WORLD;
			return View{std::clamp(x, -inside, inside), std::clamp(z, -inside, inside), 0, SKY_MAP / (part * WORLD), SKY_MAP, SKY_MAP, SKY_MAP, true};
		}

		/// All that is to be drawn on it. The page has room for so many marks and circles together.
		struct Radar
		{
			std::vector<Mark> marks;
			std::vector<Ring> rings;

			static constexpr size_t ROOM = AceCombat5Frame::CONTACTS;
			bool Fits() const { return marks.size() + rings.size() <= ROOM; }
		};

		Radar RadarOf(const Memory& m, const Cockpit& c, const View& view)
		{
			Radar radar{MarksOf(m, c, view), RingsOf(m, c, view)};
			AddMissiles(m, c, view, radar.marks);
			return radar;
		}

		void ReadRadar(const Memory& m, const Cockpit& c, Frame& f)
		{
			AceCombat5Frame panel{f};
			const std::optional<View> found = ViewOf(m, c);
			if (!found)
				return;
			const View& view = *found;
			if (view.map)
			{
				panel.mapSide() = std::lround(2 * SKY_MAP / view.scale);
				panel.mapEast() = std::lround(view.x);
				panel.mapNorth() = std::lround(-view.z);
			}
			panel.reach() = std::lround(m.Read<float>(c.display + 0x47c));
			panel.jammed() = HasSign(m, c, JAMMING, JAMMING);

			// The mission's area, which the player must not leave, is a little smaller than what the game has here.
			constexpr float margin = 4096;
			const auto side = [&](u32 at, float inwards, float from, float sign) {
				const float value = (m.Read<float>(c.display + at) + inwards - from) * sign * view.scale;
				return std::isfinite(value) ? static_cast<s32>(std::clamp<float>(value, -SKY_FAR, SKY_FAR)) : SKY_FAR;
			};
			panel.setWest(side(4, margin, view.x, 1));
			panel.setEastEdge(side(0xc, -margin, view.x, 1));
			panel.setSouth(side(0x10, -margin, view.z, -1));
			panel.setNorthEdge(side(8, margin, view.z, -1));

			// If there are too many, the marks that are farthest away are left out.
			Radar radar = RadarOf(m, c, view);
			std::ranges::stable_sort(radar.marks, {}, &Mark::Distance);
			panel.rings() = std::min(radar.rings.size(), Radar::ROOM);
			panel.nearby() = std::min(radar.marks.size(), Radar::ROOM - panel.rings());
			for (s32 i = 0; i < panel.nearby(); i++)
				radar.marks[i].Write(panel, i);
			for (s32 i = 0; i < panel.rings(); i++)
				radar.rings[i].Write(panel, panel.nearby() + i);
		}

		/// Where a display has the two pointers of its pictures: the plane, a missile and the special weapon.
		constexpr u32 PLANE_SYMBOL = 0x2b4, MISSILE_SYMBOL = 0x2e4, SPECIAL_SYMBOL = 0x284;

		/// The same for the mission's map, or 0. There is room for four, and a mission chooses one.
		u32 MapPicture(const Memory& m, u32 display)
		{
			const u32 pictures = m.Object(display + 0x430), which = pictures ? m.Read<u8>(pictures + 0x1b8) : 0;
			return pictures && which < 4 ? pictures + 0x6c + which * 0x30 : 0;
		}

		/// Fills in a picture that the game describes with two pointers, to its pixels and to its colours. Both start with
		/// their size, and before that of the pixels is a name.
		bool FindPicture(const Memory& m, u32 pointers, Texture& texture)
		{
			const u32 pixels = m.Object(pointers), palette = m.Object(pointers + 4);
			if (!pixels || !palette || !m.Text(pixels - 0x10, "GIM"))
				return false;
			// The formats of 8 and of 4 bits as the GS numbers them.
			const u8 format = m.Read<u8>(pixels + 3);
			const u32 width = m.Read<u16>(pixels + 0xc), height = m.Read<u16>(pixels + 0xe);
			const u32 colours = m.Read<u16>(palette + 0xc) * m.Read<u16>(palette + 0xe);
			if ((format != 0x13 && format != 0x14) || colours != (format == 0x13 ? 256 : 16) || width == 0 || width > 256 || width % 8 ||
				height == 0 || height > 256)
				return false;
			texture.width = width;
			texture.height = height;
			texture.depth = format == 0x13 ? 8 : 4;
			texture.pixels = pixels + 0x10;
			texture.palette = palette + 0x10;
			return true;
		}

		/// A number that stands for the pictures the page uses now. The next mission has others, often in the same place, and so
		/// has the same mission with another plane.
		s32 PicturesOf(const Memory& m, u32 display)
		{
			u32 sum = 0;
			for (const u32 pointers : {MapPicture(m, display), display + PLANE_SYMBOL, display + MISSILE_SYMBOL, display + SPECIAL_SYMBOL})
			{
				const u32 pixels = pointers ? m.Object(pointers) : 0;
				if (!pixels)
					continue;
				// The largest has 256 by 256.
				constexpr u32 samples = 32, most = 0x10000;
				const u32 size = std::min(u32(m.Read<u16>(pixels + 0xc)) * m.Read<u16>(pixels + 0xe), most);
				for (u32 i = 0; i < samples; i++)
					sum = sum * 31 + m.Read(pixels + 0x10 + (size / samples & ~3u) * i);
			}
			return static_cast<s32>(sum & 0x7fffffff);
		}

		bool ReadAceCombat5(const Memory& m, Frame& f)
		{
			AceCombat5Frame panel{f};
			const Cockpit c = FindCockpit(m);
			const u32 type = c.display ? TypeOf(m, c.plane) : 0;
			if (!type)
				return false;
			const u32 display = c.display;
			const s32 health = m.Read<s16>(c.plane + 0x31c), most = m.Read<u8>(type + 0x62);
			const float x = m.Read<float>(display + 0xa0), y = m.Read<float>(display + 0xa4), z = m.Read<float>(display + 0xa8);
			const float heading = -m.Read<float>(display + 0xbc), speed = m.Read<float>(display + 0xc4);
			const float seconds = m.Read<float>(display + 0x14);
			const u8 missiles = m.Read<u8>(display + 0x11e), special = m.Read<u8>(display + 0x11f), chosen = m.Read<u8>(display + 0x120);
			const s32 rounds = m.Read<s16>(display + 0x11c);
			// Where the display says he is he was a few pictures ago at most.
			constexpr float moved = 512;
			if (health <= 0 || health > most || !(std::abs(x) < WORLD && std::abs(y) < WORLD && std::abs(z) < WORLD) ||
				!(std::hypot(m.Read<float>(c.plane + 0x1f0) - x, m.Read<float>(c.plane + 0x1f8) - z) < moved) || !(std::abs(heading) <= 2 * PI) ||
				!(speed >= 0 && speed < 100000) || !(seconds >= 0 && seconds < 360000) || chosen > 1 || rounds < 0)
				return false;

			panel.health() = health;
			panel.capacity() = most;
			panel.east() = std::lround(x);
			panel.north() = std::lround(-z);
			// The game cuts its numbers off instead of rounding them, and says 360 for north.
			const float degrees = heading * 180 / PI;
			panel.facing() = static_cast<s32>(degrees <= 0 ? degrees + 360 : degrees);
			// The option for metric units.
			const u32 system = m.Object(0x4432ac);
			const bool metric = m.Read<u8>(system) & 2;
			panel.miles() = !metric;
			panel.speed() = static_cast<s32>(speed / 1.3f * (metric ? 1 : 0.621371f));
			panel.altitude() = static_cast<s32>(y * 400 / 2048 * (metric ? 1 : 3.2808f));
			panel.timeLeft() = static_cast<s32>(seconds * 100);
			constexpr s32 endless = 10000; // and more
			panel.clip() = rounds >= endless ? -1 : rounds;
			panel.reserve() = missiles;
			panel.special() = special;
			panel.selected() = chosen;
			panel.warnings() = m.Read(display + 0x464) & (SKY_MISSILE | SKY_WARNING | SKY_CAUTION | SKY_STALL | SKY_PULL_UP);

			// The whole squadron's points.
			const Squadron own = SquadronAt(m, c, 0);
			for (u32 i = 0; i < own.count; i++)
				panel.score() += m.Read(own.members + i * MEMBER + 0x318);
			panel.arcade() = m.Read<u8>(display + 0x18) == 1;
			if (panel.arcade())
			{
				const u32 pilot = m.Object(c.plane + 0x170);
				for (u32 i = 0; pilot && i < 3; i++)
					panel.downed() += m.Read<u8>(pilot + 0x2010 + i);
				panel.targets() = m.Read<u8>(display + 0x20);
			}
			else if (!(m.Read<u8>(display + 0x4da) & 1))
			{
				const u8 orders = m.Read<u8>(display + 0x36c + 0x1d);
				// Without any order the game writes the first one too.
				const WingOrder order = orders & 1 ? WingOrder::Attack : orders & 2 ? WingOrder::Cover : orders & 4 ? WingOrder::Disperse : WingOrder::Attack;
				panel.setOrder(static_cast<s32>(order));
				panel.setSpecialWeapons((orders & 0x10) != 0);
			}

			// The name of the special weapon.
			for (u32 i = 0; i < 4 * SKY_NAME_SIZE; i++)
			{
				const u8 letter = m.Read<u8>(display + 0x4e3 + i);
				if (letter < ' ' || letter > '~')
					break;
				panel.weapon()[i / 4] |= letter << (i % 4 * 8);
			}
			// Each pylon that still has something says how far it is loaded. They are used in turn.
			const u32 pylons = std::min<u32>(chosen ? m.Read<u8>(display + 0x4d8) : 2, 4), next = m.Read<u8>(display + 0x126);
			for (u32 i = 0; i < 4; i++)
			{
				u32 percent = SKY_NO_PYLON;
				if (i < pylons)
				{
					const bool has = (i + pylons - next % pylons) % pylons < (chosen ? special : missiles);
					const float part = m.Read<float>(display + 0x90 + i * 4);
					percent = has && part > 0 ? std::lround(std::min(part, 1.0f) * 100) : 0;
				}
				panel.setPylon(i, percent);
			}
			ReadRadar(m, c, f);
			panel.scene() = PicturesOf(m, display);
			return true;
		}
		/// The whole world from above. North is up.
		bool FindMap(Bytes bytes, Texture& texture)
		{
			const Memory m{bytes};
			const u32 display = FindCockpit(m).display, pointers = display ? MapPicture(m, display) : 0;
			return pointers && FindPicture(m, pointers, texture);
		}

		template <u32 AT>
		bool FindSymbol(Bytes bytes, Texture& texture)
		{
			const Memory m{bytes};
			const u32 display = FindCockpit(m).display;
			return display && FindPicture(m, display + AT, texture);
		}

		/// Whether the radar or the map has something that the page does not draw: signs for an area, a line or a direction, and
		/// what the page has no room for.
		bool HasMore(const Memory& m, const Cockpit& c)
		{
			const std::optional<View> view = ViewOf(m, c);
			return (view && !RadarOf(m, c, *view).Fits()) || HasSign(m, c, FIRST_SIGN, JAMMING - 1) || HasSign(m, c, JAMMING + 1, EMPTY_FRAME - 1);
		}

		/// The words that keep the gauges on the game's screen are calls in the function that draws the whole display. All of
		/// them get the list of what is to be drawn in a1 and give it back in v0 with something added. Without the call the list
		/// goes on as it is. Each item also has a colour of its own, but that does not do: while the plane is hit or a missile
		/// comes, everything has the same other colour.
		std::vector<Switch> AceCombat5Switches(const Memory& m)
		{
			constexpr u32 without = 0x00a0102d; // v0 = a1
			constexpr u32 map = Bit(Item::Map), weapons = Bit(Item::Weapon) | Bit(Item::Ammunition);
			constexpr Switch calls[] = {
				{map, 0x134330, ~0u, without, 0x0c04e494}, // the radar
				{map, 0x134348, ~0u, without, 0x0c04f9be}, // the map in its place
				{Bit(Item::Speed), 0x1340ec, ~0u, without, 0x0c04d534}, // each with its scale
				{Bit(Item::Altitude), 0x13410c, ~0u, without, 0x0c04d7b0},
				{Bit(Item::Compass), 0x134154, ~0u, without, 0x0c04da9a},
				{Bit(Item::Score), 0x1340dc, ~0u, without, 0x0c04d4de},
				{Bit(Item::Goal), 0x1340ac, ~0u, without, 0x0c0506b2},
				{Bit(Item::Clock), 0x1340fc, ~0u, without, 0x0c04d64a},
				{weapons | Bit(Item::Health), 0x134120, ~0u, without, 0x0c04f8c0}, // the list, with the damage below
				{weapons, 0x13439c, ~0u, without, 0x0c04f78e}, // what hangs on the pylons
				{Bit(Item::Health), 0x13438c, ~0u, without, 0x0c04f6f6}, // the plane between them
				{Bit(Item::Party), 0x134224, ~0u, without, 0x0c050288},
			};
			std::vector<Switch> switches = FixedSwitches(m, calls);
			const Cockpit c = FindCockpit(m);
			if (c.display && HasMore(m, c))
			{
				for (Switch& s : switches)
					s.items |= s.items == map ? Bit(Item::Other) : 0;
			}
			return switches;
		}

		constexpr Texture ACE_COMBAT_5_TEXTURES[] = {
			{"map", 256, 256, 8, Layout::Linear, 0, 0, 0, 0, 0, FindMap},
			{"plane", 48, 48, 8, Layout::Linear, 0, 0, 0, 0, 0, FindSymbol<PLANE_SYMBOL>},
			{"missile", 32, 36, 8, Layout::Linear, 0, 0, 0, 0, 0, FindSymbol<MISSILE_SYMBOL>},
			{"special", 32, 36, 8, Layout::Linear, 0, 0, 0, 0, 0, FindSymbol<SPECIAL_SYMBOL>},
		};
	} // namespace

	constexpr Panel AceCombat5Panel = {
		.read = ReadAceCombat5,
		.memory = ACE_COMBAT_5_TEXTURES,
		.switches = AceCombat5Switches,
	};
} // namespace GamePanels

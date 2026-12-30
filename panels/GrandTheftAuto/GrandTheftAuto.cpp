// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Grand Theft Auto III, Vice City and San Andreas, both in two revisions, and Liberty City Stories, the US discs, and for Europe
// Vice City and San Andreas, the latter in two revisions too.

#include "GamePanels/GrandTheftAutoFrame.h"
#include "GamePanels/MarkerFrame.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace GamePanels
{
	namespace
	{
		/// The game's camera. It has three views, of which one is in use. The offsets are from the camera, those of a view for
		/// the first of them.
		struct Camera
		{
			u32 address;
			u32 film; // set while a film runs, when the game has no radar
			u32 active, size; // the number of the view in use, and how far it is from one view to the next
			u32 mode, looking, target, before;
			bool flat; // seen from above the radar does not turn
		};

		// The Grand Theft Auto games share an engine. Offsets are from the player object except where noted.
		struct City
		{
			u32 clock, minute, player, money;
			u32 table, table_offset; // the player object's method table, which tells it from freed memory
			u32 health, armour;
			u32 wanted_holder, wanted; // the holder is a pointer; without one the stars are in the player object
			u32 car, aboard;
			u32 driver, velocity, body; // from the vehicle object
			Camera camera;
			bool san_andreas;
			bool numbers; // the game prints health and armour, without the fraction; the others have a bar for each
		};

		constexpr City LIBERTY_CITY = {0x4166e4, 0x4166e8, 0x510380, 0x51042c, 0x412080, 0x50, 0x300, 0x304,
			0x560, 0x18, 0x354, 0x358, 0x1d0, 0x94, 0x22c,
			{0x4e2df0, 0x4f1913, 0x8a4, 0x29c, 0xd0, 0x13c, 0x214, 0x124, true}, false, true};
		constexpr City VICE_CITY = {0x4ba778, 0x4ba77c, 0x5d13c0, 0x5d1460, 0x4b3370, 0x40, 0x368, 0x36c,
			0x610, 0x20, 0x3bc, 0x3c0, 0x1a8, 0x6c, 0x204,
			{0x5baf10, 0x5baf75, 0x6e, 0x1cc, 0x19c, 0x1b8, 0x340, 0x310, false}, false, true};
		// The other two programs of Vice City have the same objects. The European one draws them for a higher screen.
		constexpr City VICE_CITY_EARLIER = {0x4b09f8, 0x4b09fc, 0x5c6ec0, 0x5c6f60, 0x4a95f0, 0x40, 0x368, 0x36c,
			0x610, 0x20, 0x3bc, 0x3c0, 0x1a8, 0x6c, 0x204,
			{0x5b0a10, 0x5b0a75, 0x6e, 0x1cc, 0x19c, 0x1b8, 0x340, 0x310, false}, false, true};
		constexpr City VICE_CITY_EUROPE = {0x4bb978, 0x4bb97c, 0x5d25c0, 0x5d2660, 0x4b4470, 0x40, 0x368, 0x36c,
			0x610, 0x20, 0x3bc, 0x3c0, 0x1a8, 0x6c, 0x204,
			{0x5bc110, 0x5bc175, 0x6e, 0x1cc, 0x19c, 0x1b8, 0x340, 0x310, false}, false, true};
		// The camera has the same form in all revisions.
		constexpr Camera SanAndreasCamera(u32 address)
		{
			return {address, address + 0x3d, 0x59, 0x238, 0x180, 0x19c, 0x390, 0x31c, false};
		}
		constexpr City SAN_ANDREAS = {0x66b7ac, 0x66b7b0, 0x7095d0, 0x7096b8, 0x65bdb0, 0, 0x580, 0x588,
			0x4b8, 0x2c, 0x5cc, 0x4a5, 0x468, 0x44, 0x4c8, SanAndreasCamera(0x6fe530), true};
		constexpr City SAN_ANDREAS_3 = {0x66bf2c, 0x66bf30, 0x70a160, 0x70a248, 0x65c530, 0, 0x580, 0x588,
			0x4b8, 0x2c, 0x5cc, 0x4a5, 0x468, 0x44, 0x4c8, SanAndreasCamera(0x6ff090), true};
		/// The European San Andreas has the same code as the US one, and each revision has all of its data this much farther on than
		/// the US revision that it goes with.
		constexpr u32 EUROPE = 0x100;
		constexpr City Moved(City c, u32 by)
		{
			for (u32* address : {&c.clock, &c.minute, &c.player, &c.money, &c.table, &c.camera.address, &c.camera.film})
				*address += by;
			return c;
		}
		constexpr City SAN_ANDREAS_EUROPE = Moved(SAN_ANDREAS, EUROPE), SAN_ANDREAS_EUROPE_2 = Moved(SAN_ANDREAS_3, EUROPE);
		constexpr City LIBERTY_STORIES = {0x3d9b74, 0x3d9b80, 0x408e40, 0x408f00, 0x3cb278, 0x5c, 0x4b8, 0x4bc,
			0, 0x810, 0x534, 0x538, 0x1f8, 0x70, 0x268,
			{0x43bbf0, 0x43bcd4, 0x10c, 0x2b0, 0x260, 0x27c, 0x494, 0x400, false}, false};

		/// The list of markers on a city's radar: a fixed number of entries, of which some are in use. The offsets are from
		/// an entry, and 0 where a game has no such value. San Andreas packs the small values into bits; see ReadEntry.
		struct Radar
		{
			struct Pool
			{
				u32 pointer, size; // to the game's list of such objects, and the size of one
			};

			u32 list, count, size;
			u32 bright, used, near, hidden, display, icon;
			u32 extent; // how large a marker without an icon is
			u32 icons; // the game has this many, counting the 0 that stands for none
			Pool vehicles, people, objects;
			u32 pickups; // San Andreas
			u32 mission, script; // where among the script's variables the mission flag is, and where they start
			bool script_moves; // script is a pointer to them
			bool heights; // the shape of a marker without an icon says whether it is above or below the player
			bool half; // the game draws the colours below at half their brightness
			u32 area; // which set of interiors the game shows, 0 for outdoors
			u32 colours[9][2]; // the colours that have a number, bright and dim
		};

		constexpr Radar LIBERTY_CITY_RADAR = {0x509c30, 32, 0x30, 0x22, 0x23, 0, 0, 0x2a, 0x2c, 0x28, 21,
			{0x41685c, 0x650}, {0x416858, 0x5b0}, {0x416868, 0x1e0}, 0, 0x415fdc, 0x4a06a0, false, false, false, 0,
			{{0x712b49, 0x7f0000}, {0x5fa06a, 0x007f00}, {0x80a7f3, 0x00007f}, {0xe1e1e1, 0x7f7f7f}, {0xffff00, 0x7f7f00},
				{0xff00ff, 0x7f007f}, {0x00ffff, 0x007f7f}}};
		constexpr Radar ViceCityRadar(u32 list, u32 pools, u32 mission, u32 script)
		{
			return {list, 75, 0x38, 0x26, 0x27, 0x28, 0, 0x32, 0x34, 0x30, 40,
				{pools + 4, 0x650}, {pools, 0x700}, {pools + 0x10, 0x1a0}, 0, mission, script, false, true, false, 0,
				{{0x712b49, 0x7f0000}, {0x5fa06a, 0x007f00}, {0x80a7f3, 0x00007f}, {0xe1e1e1, 0x7f7f7f}, {0xffff00, 0x7f7f00},
					{0xff00ff, 0x7f007f}, {0x00ffff, 0x007f7f}}};
		}
		constexpr Radar VICE_CITY_RADAR = ViceCityRadar(0x5cb660, 0x4ba924, 0x4ba2f0, 0x555880);
		constexpr Radar VICE_CITY_EARLIER_RADAR = ViceCityRadar(0x5c1160, 0x4b0b9c, 0x4b0570, 0x54b580);
		constexpr Radar VICE_CITY_EUROPE_RADAR = ViceCityRadar(0x5cc860, 0x4bbb24, 0x4bb4f0, 0x556a80);
		constexpr Radar LIBERTY_STORIES_RADAR = {0x3f6360, 75, 0x50, 0x32, 0x33, 0x34, 0x42, 0x3e, 0x40, 0x3c, 62,
			{0x3d5aec, 0x780}, {0x3d5ae8, 0xcd0}, {0x3d5af8, 0x220}, 0, 0x3d9c10, 0x3cf0f4, true, true, true, 0,
			{{0xff484d, 0x7f0000}, {0x5fa06a, 0x007f00}, {0x484dff, 0x00007f}, {0xe1e1e1, 0x7f7f7f}, {0xffff00, 0x7f7f00},
				{0xff00ff, 0x7f007f}, {0x00ffff, 0x007f7f}, {0x7f007f, 0x7f007f}}};

		// All revisions of San Andreas have the same entries at different addresses. Colour 7 is that of a friend or a foe.
		constexpr Radar SanAndreasRadar(u32 list, u32 pools, u32 pickups, u32 mission, u32 script, u32 area)
		{
			return {list, 175, 0x28, 0, 0, 0, 0, 0, 0, 0x1c, 64, {pools + 4, 0xa80}, {pools, 0x810}, {pools + 0xc, 0x19c}, pickups,
				mission, script, false, true, false, area,
				{{0xb4191d, 0x680f11}, {0x36682c, 0x26471f}, {0xaccbf1, 0x1419c8}, {0xe1e1e1, 0x969696}, {0xe2c063, 0x906210},
					{0xb4191d, 0x680f11}, {0xaccbf1, 0x1419c8}, {0x1419c8, 0xb4191d}, {0xe2c063, 0xe2c063}}};
		}
		constexpr Radar SAN_ANDREAS_RADAR =
			SanAndreasRadar(0x701f00, 0x66b918, 0x803170, 0x66b510, 0x6b1ff0, 0x66b868);
		constexpr Radar SAN_ANDREAS_3_RADAR =
			SanAndreasRadar(0x702a80, 0x66c098, 0x803d00, 0x66bc90, 0x6b2770, 0x66bfe8);
		constexpr Radar Moved(Radar r, u32 by)
		{
			for (u32* address : {&r.list, &r.vehicles.pointer, &r.people.pointer, &r.objects.pointer, &r.pickups, &r.mission, &r.script, &r.area})
				*address += by;
			return r;
		}
		constexpr Radar SAN_ANDREAS_EUROPE_RADAR = Moved(SAN_ANDREAS_RADAR, EUROPE);
		constexpr Radar SAN_ANDREAS_EUROPE_2_RADAR = Moved(SAN_ANDREAS_3_RADAR, EUROPE);

		/// San Andreas weapons whose magazine holds one round, from weapon.dat. The game shows only the total for them.
		bool LoadsOneRound(u32 weapon)
		{
			switch (weapon)
			{
				case 16: // grenade
				case 17: // tear gas
				case 18: // molotov
				case 25: // shotgun
				case 33: // country rifle
				case 34: // sniper rifle
				case 35: // rocket launcher
				case 36: // heat-seeking launcher
				case 39: // satchel charge
					return true;
				default:
					return false;
			}
		}

		/// What an entry of a radar's list says, before its place is known.
		struct Entry
		{
			enum Kind : u32
			{
				Vehicle = 1,
				Person = 2,
				Object = 3,
				Place = 4,
				Contact = 5, // a place that is off the radar during a mission
				Pickup = 7,
			};

			u32 kind, handle, colour, icon;
			s32 size;
			bool shown, bright, near;
			u32 place; // the address of its position, for the kinds that have a fixed one
			u32 door; // the way into the building it is in, or 0
		};

		struct Position
		{
			float x, y, z;
		};

		Position ReadPosition(const Memory& m, u32 addr)
		{
			return {m.Read<float>(addr), m.Read<float>(addr + 4), m.Read<float>(addr + 8)};
		}

		// In San Andreas an object that stands upright can do without a matrix, and has its place and its angle instead.
		Position PlaceOf(const City& c, const Memory& m, u32 object)
		{
			const u32 matrix = c.san_andreas ? m.Object(object + 0x14) : object;
			return ReadPosition(m, matrix ? matrix + 0x30 : object + 4);
		}

		/// The direction an object faces, the camera too.
		Position AheadOf(const City& c, const Memory& m, u32 object)
		{
			if (const u32 matrix = c.san_andreas ? m.Object(object + 0x14) : object)
				return ReadPosition(m, matrix + 0x10);
			const float angle = m.Read<float>(object + 0x10);
			return {-std::sin(angle), std::cos(angle), 0};
		}

		/// How far the game's radar is turned clockwise, in tenths of a degree: what the camera looks at is at the top. The games
		/// that keep this angle work it out only when they draw the radar, which they do not while the panel has it.
		s32 ReadTurn(const City& c, const Memory& m)
		{
			const Camera& k = c.camera;
			const u32 active = m.Read<u8>(k.address + k.active);
			if (active > 2 || m.Read<u8>(k.film))
				return KEEPS_TURN;

			const u32 view = k.address + active * k.size;
			const s16 mode = m.Read<s16>(view + k.mode);
			constexpr s16 from_above = 1, behind_person = 4, from_eyes = 16, behind_car = 18, behind_boat = 22, person_from_above = 37;
			if (k.flat && (mode == from_above || mode == person_from_above))
				return 0;

			// While the player holds a button to look to a side or back, the radar stays as it was.
			constexpr u32 back = 0, ahead = 3;
			const bool can_look = mode == behind_person || mode == from_eyes || mode == behind_car || mode == behind_boat;
			const u32 looking = can_look ? m.Read(view + k.looking) : ahead;
			Position to = AheadOf(c, m, k.address);
			if (looking != ahead)
			{
				const u32 target = m.Object(view + k.target);
				if (!target)
					return KEEPS_TURN;
				if (mode == from_eyes || (c.san_andreas && looking == back))
				{
					to = AheadOf(c, m, target);
				}
				else
				{
					const Position place = PlaceOf(c, m, target), before = ReadPosition(m, view + k.before);
					to = {place.x - before.x, place.y - before.y, 0};
				}
			}
			return TurnToward(to.x, to.y);
		}

		Entry ReadEntry(const City& c, const Radar& r, const Memory& m, u32 at)
		{
			Entry e{};
			e.colour = m.Read(at);
			e.size = m.Read<s16>(at + r.extent);
			if (!c.san_andreas)
			{
				const u16 display = m.Read<u16>(at + r.display);
				e.kind = m.Read(at + 4);
				e.handle = m.Read(at + 8);
				e.place = at + 0xc;
				e.icon = m.Read<u16>(at + r.icon);
				e.bright = m.Read<u8>(at + r.bright);
				e.near = r.near && m.Read<u8>(at + r.near);
				// 1 is an arrow in the world only, 2 a place on the radar only, 3 both.
				e.shown = m.Read<u8>(at + r.used) && (display == 2 || display == 3) && !(r.hidden && m.Read<u8>(at + r.hidden));
				return e;
			}

			const u8 flags = m.Read<u8>(at + 0x25), more = m.Read<u8>(at + 0x26);
			e.kind = (more >> 2) & 15;
			e.handle = m.Read(at + 4);
			e.place = at + 8;
			e.door = m.Object(at + 0x20);
			e.icon = m.Read<u8>(at + 0x24);
			e.bright = flags & 1;
			e.near = flags & 4;
			e.shown = (flags & 2) && (more & 2);
			// A place can be marked as a friend's or a foe's, whatever its colour. On anything else a bit tells the two apart.
			const bool place = e.kind == Entry::Place || e.kind == Entry::Contact;
			if (place && (flags >> 6))
			{
				e.colour = 7;
				e.bright = (flags >> 6) == 1;
			}
			else if (e.colour == 7)
				e.bright = !place && (flags & 8);
			return e;
		}

		/// The object a handle stands for, or 0. A handle is an index and a number that changes when its place is used again.
		u32 FindObject(const Memory& m, const Radar::Pool& pool, u32 handle)
		{
			const u32 list = m.Object(pool.pointer);
			const u32 objects = list ? m.Object(list) : 0, numbers = list ? m.Object(list + 4) : 0;
			const u32 index = handle >> 8;
			if (!objects || !numbers || index >= std::min(m.Read(list + 8), 0x1000u) ||
				m.Read<u8>(numbers + index) != (handle & 0xff))
				return 0;
			const u32 object = objects + index * pool.size;
			return object <= MEMORY_SIZE - 0x1000 ? object : 0;
		}

		/// Moves a position inside a building in San Andreas to the building's door, as the game does. The interiors are
		/// somewhere else in the world.
		void MoveOutside(const Memory& m, u32 door, Position& p)
		{
			const u32 linked = m.Object(door + 0x38);
			const u32 inside = linked ? linked : door;
			if (!m.Read<u8>(inside + 0x32))
				return;
			const Position exit = ReadPosition(m, inside + 0x20);
			p.x += (m.Read<float>(door + 8) + m.Read<float>(door + 0x10)) / 2 - exit.x;
			p.y += (m.Read<float>(door + 0xc) + m.Read<float>(door + 0x14)) / 2 - exit.y;
			p.z += m.Read<float>(door + 0x18) - exit.z;
		}

		/// Where the marker is now. False when what it was on is gone.
		bool FindPosition(const City& c, const Radar& r, const Memory& m, const Entry& e, Position& p)
		{
			u32 door = e.door;
			u32 object = 0;
			switch (e.kind)
			{
				case Entry::Vehicle:
					object = FindObject(m, r.vehicles, e.handle);
					break;
				case Entry::Person:
					object = FindObject(m, r.people, e.handle);
					if (!object)
						return false;
					door = c.san_andreas ? m.Object(object + 0x7cc) : 0;
					// Someone in a vehicle is where the vehicle is.
					if (const u32 car = m.Object(object + c.car); car && (m.Read<u8>(object + c.aboard) & 1))
						object = car;
					break;
				case Entry::Object:
					object = FindObject(m, r.objects, e.handle);
					break;
				case Entry::Place:
				case Entry::Contact:
					p = ReadPosition(m, e.place);
					break;
				case Entry::Pickup:
				{
					constexpr u32 count = 620, size = 32;
					const u32 pickup = r.pickups + (e.handle & 0xffff) * size;
					if (!r.pickups || (e.handle & 0xffff) >= count || m.Read<u16>(pickup + 0x1a) != e.handle >> 16)
						return false;
					p = {m.Read<s16>(pickup + 0x10) / 8.0f, m.Read<s16>(pickup + 0x12) / 8.0f, m.Read<s16>(pickup + 0x14) / 8.0f};
					return true;
				}
				default:
					return false;
			}
			if (e.kind <= Entry::Object)
			{
				if (!object)
					return false;
				p = PlaceOf(c, m, object);
			}
			if (door)
				MoveOutside(m, door, p);
			return true;
		}

		/// Whether San Andreas keeps an icon on the radar while the player is in a building.
		bool ShowsIndoors(u32 icon)
		{
			switch (icon)
			{
				case 0: // none
				case 1:
				case 2: // the player
				case 3:
				case 4: // north
				case 25: // the casinos
				case 44:
				case 36: // the schools
				case 41: // the player's own waypoint
				case 52: // money
					return true;
				default:
					return false;
			}
		}

		/// Fills in what the game would draw on its radar now. MARKER_COUNT fit: those that always show go first, then those
		/// that only show when near, each from the nearest on.
		void ReadMarkers(const City& c, const Radar& r, const Memory& m, u32 player, const Position& from, Frame& f)
		{
			// The panel's map ends this many metres from the player at its widest.
			constexpr float widest = 660;
			const u32 script = r.script_moves ? m.Object(r.script) : r.script;
			const u32 flag = m.Read(r.mission);
			const bool on_mission = flag && flag < 0x100000 && m.Read(script + flag) == 1;
			const bool indoors = c.san_andreas && (m.Read(r.area) || m.Read<u8>(player + 0x2f));

			static_assert(MarkerFrame::COUNT == MARKER_COUNT);
			MarkerFrame markers{f};
			std::array<float, MARKER_COUNT> ranks;
			u32 used = 0;
			for (u32 i = 0; i < r.count; i++)
			{
				const Entry e = ReadEntry(c, r, m, r.list + i * r.size);
				Position p{};
				if (!e.shown || e.icon >= r.icons || (e.kind == Entry::Contact && on_mission) ||
					(indoors && !ShowsIndoors(e.icon)) || !FindPosition(c, r, m, e, p) ||
					!(std::abs(p.x) < 50000 && std::abs(p.y) < 50000 && std::abs(p.z) < 50000))
					continue;
				const float distance = std::hypot(p.x - from.x, p.y - from.y);
				if (e.near && distance > widest)
					continue;

				const float rank = e.near ? distance + 1e6f : distance;
				u32 at = std::min(used, MARKER_COUNT);
				while (at && ranks[at - 1] > rank)
					at--;
				if (at == MARKER_COUNT)
					continue;
				used = std::min(used + 1, MARKER_COUNT);
				std::copy_backward(ranks.begin() + at, ranks.begin() + used - 1, ranks.begin() + used);
				const auto values = f.begin() + Points;
				std::copy_backward(values + at * MARKER_SIZE, values + (used - 1) * MARKER_SIZE, values + used * MARKER_SIZE);

				// A colour without a number is the colour itself, with its alpha last.
				u32 colour = e.colour < std::size(r.colours) ? r.colours[e.colour][e.bright ? 0 : 1] : e.colour >> 8;
				if (r.half)
					colour = colour >> 1 & 0x7f7f7f;
				markers.setPlain(at, e.icon == 0);
				if (e.icon)
					markers.setIcon(at, e.icon);
				else
				{
					const MarkerForm form = r.heights && from.z < p.z - 2 ? MarkerForm::Above :
					                        r.heights && from.z > p.z + 4 ? MarkerForm::Below :
					                                                        MarkerForm::Square;
					markers.setSize(at, std::clamp(e.size, 0, 15));
					markers.setForm(at, static_cast<s32>(form));
				}
				// Nothing on the maps is farther out than this, but a vehicle can leave them.
				const auto decimetres = [](float v) { return std::clamp(v * 10, -32768.0f, 32767.0f); };
				ranks[at] = rank;
				markers.setEast(at, std::lround(decimetres(p.x)));
				markers.setNorth(at, std::lround(decimetres(p.y)));
				markers.setColour(at, colour);
				markers.setNear(at, e.near);
			}
			GrandTheftAutoFrame{f}.setNearby(used);
		}

		bool ReadCity(const City& c, const Radar& r, const Memory& m, Frame& f)
		{
			const u32 p = m.Object(c.player);
			if (!p || m.Read(p + c.table_offset) != c.table)
				return false;

			GrandTheftAutoFrame data{f};
			data.setHour(m.Read<u8>(c.clock));
			data.setMinute(m.Read<u8>(c.minute));
			const float health = m.Read<float>(p + c.health);
			const float armour = m.Read<float>(p + c.armour);
			if (data.hour() > 23 || data.minute() > 59 || !(health >= 0 && health < 10000 && armour >= 0 && armour < 10000))
				return false;
			data.setHealth(c.numbers ? static_cast<s32>(health) : std::lround(health));
			data.setArmour(c.numbers ? static_cast<s32>(armour) : std::lround(armour));
			data.setMoney(m.Read<s32>(c.money));

			u32 holder = p;
			if (c.san_andreas)
			{
				// The player's block of extra data follows its pointer, and the player object points back at it.
				if (m.Read(p + c.wanted_holder) != c.player + 4)
					return false;
				holder = m.Object(c.player + 4);
			}
			else if (c.wanted_holder)
				holder = m.Object(p + c.wanted_holder);
			if (!holder)
				return false;
			data.setWanted(m.Read<s32>(holder + c.wanted));
			if (data.wanted() < 0 || data.wanted() > 6)
				return false;

			data.setClip(-1);
			if (c.san_andreas)
			{
				// Slots 2 to 9 hold everything the game counts rounds for. Reserve is -1 for a weapon with one number.
				const u8 slot = m.Read<u8>(p + 0x758);
				if (slot >= 2 && slot <= 9)
				{
					const u32 weapon = p + 0x5e0 + 28 * slot;
					const u32 clip = m.Read(weapon + 8), total = m.Read(weapon + 12);
					const u32 type = m.Read(weapon);
					// The flamethrower's fuel is shown in tenths.
					const u32 unit = type == 37 ? 10 : 1;
					const bool single = LoadsOneRound(type);
					if (clip <= total && total < 100000)
					{
						data.setClip(single ? total : clip / unit);
						data.setReserve(single ? -1 : (total - clip) / unit);
					}
				}
			}

			// The pointer to the last vehicle can outlive leaving it, so the vehicle's driver is checked too.
			const u32 car = m.Object(p + c.car);
			const bool driving = (m.Read<u8>(p + c.aboard) & 1) && car && m.Read(car + c.driver) == p;
			const u32 entity = driving ? car : p;
			const u32 transform = c.san_andreas ? m.Object(entity + 0x14) : entity;
			if (!transform)
				return false;
			const Position at = ReadPosition(m, transform + 0x30);
			if (!(std::abs(at.x) < 50000 && std::abs(at.y) < 50000))
				return false;
			data.setEast(std::lround(at.x * 10));
			data.setNorth(std::lround(at.y * 10));
			// The second row of the matrix points forwards.
			const float ahead_x = m.Read<float>(transform + 0x10), ahead_y = m.Read<float>(transform + 0x14);
			if (std::abs(ahead_x) < 2 && std::abs(ahead_y) < 2)
				data.setFacing(std::lround(std::atan2(ahead_x, ahead_y) * 57.29578f));
			data.setTurned(ReadTurn(c, m));
			ReadMarkers(c, r, m, p, at, f);

			if (driving)
			{
				const float vx = m.Read<float>(car + c.velocity), vy = m.Read<float>(car + c.velocity + 4);
				const float body = m.Read<float>(car + c.body);
				if (std::abs(vx) < 10 && std::abs(vy) < 10 && body >= -10000 && body <= 100000)
				{
					data.setVehicle(1);
					// Metres per 20 ms physics step, to km/h.
					data.setSpeedKmh(std::lround(std::sqrt(vx * vx + vy * vy) * 180));
					data.setCondition(std::lround(body));
				}
			}
			return true;
		}

		template <const City& CITY, const Radar& RADAR>
		bool ReadCity(const Memory& m, Frame& f)
		{
			return ReadCity(CITY, RADAR, m, f);
		}

		// The words that keep the gauges on the screens of these games. Most are part of the program, and nobody else writes them.
		// - A height or a place far away takes a gauge off the screen.
		// - A text that only one gauge is written with writes nothing without its first letter.
		// - In front of a gauge there is an instruction that all ways to it pass, with a jump to what comes after the gauge. The
		//   game takes nearly all of these jumps itself at times, and with another instruction it always does.
		// The games also have a state for some of the gauges. It does not do: when a number changes, the game brings the gauge
		// back and draws it at once.
		constexpr Switch LIBERTY_CITY_SWITCHES[] = {
			{Bit(Item::Money), 0x4146f0, 0xff, 0, '$'},
			{Bit(Item::Clock), 0x3fda58, 0xff, 0, '%'},
			{Bit(Item::Health), 0x2d00b8, ~0u, 0x1000007b, 0x50200009},
			{Bit(Item::Health), 0x2d0330, ~0u, 0x10000073, 0x45010073}, // the armour
			{Bit(Item::Wanted), 0x2d0550, ~0u, 0x10000045, 0x2402005d},
			{Bit(Item::Map), 0x2d1850, ~0u, 0x10000037, 0x14a30006},
		};
		constexpr Switch VICE_CITY_SWITCHES[] = {
			{Bit(Item::Money), 0x4b78b0, 0xff, 0, '$'},
			{Bit(Item::Health), 0x2d9ddc, ~0u, 0x1000010e, 0x1040010e}, // with the armour
			{Bit(Item::Wanted), 0x2da24c, ~0u, 0x100000a6, 0x106000a6},
			{Bit(Item::Map), 0x2dbb5c, ~0u, 0x1000006a, 0x1460006a},
		};
		constexpr Switch VICE_CITY_EARLIER_SWITCHES[] = {
			{Bit(Item::Money), 0x4adb28, 0xff, 0, '$'},
			{Bit(Item::Health), 0x2d1f08, ~0u, 0x1000010e, 0x1040010e},
			{Bit(Item::Wanted), 0x2d2378, ~0u, 0x1000007d, 0x1060007d},
			{Bit(Item::Map), 0x2d3934, ~0u, 0x1000006a, 0x1460006a},
		};
		constexpr Switch VICE_CITY_EUROPE_SWITCHES[] = {
			{Bit(Item::Money), 0x4b8ab0, 0xff, 0, '$'},
			{Bit(Item::Health), 0x2dad7c, ~0u, 0x1000010e, 0x1040010e},
			{Bit(Item::Wanted), 0x2db1ec, ~0u, 0x100000a6, 0x106000a6},
			{Bit(Item::Map), 0x2dcafc, ~0u, 0x1000006e, 0x1460006e},
		};
		constexpr Switch LIBERTY_STORIES_SWITCHES[] = {
			{Bit(Item::Money), 0x3d66c8, 0xff, 0, '$'},
			{Bit(Item::Health), 0x2407f0, ~0u, 0x100000a2, 0x104000a2}, // with the armour
			{Bit(Item::Wanted), 0x240aa4, ~0u, 0x10000040, 0x10400040},
			{Bit(Item::Map), 0x241e1c, ~0u, 0x1000005a, 0x1440005a},
		};

		/// San Andreas has its data at the same distance from each other in all revisions.
		constexpr std::array<Switch, 7> SanAndreasSwitches(u32 by)
		{
			constexpr u32 far_away = 0x447a0000; // 1000, on a screen that is 448 high
			return {{{Bit(Item::Health), 0x663bd0 + by, ~0u, far_away, 0x428fbbbc}, {Bit(Item::Health), 0x663bd8 + by, ~0u, far_away, 0x42333334},
				{Bit(Item::Money), 0x666d50 + by, 0xff, 0, '$'}, {Bit(Item::Money), 0x666d58 + by, 0xff, 0, '-'}, // below 0
				{Bit(Item::Ammunition), 0x666d38 + by, 0xff, 0, '%'}, {Bit(Item::Ammunition), 0x666d40 + by, 0xff, 0, '%'},
				{Bit(Item::Ammunition), 0x666d48 + by, 0xff, 0, '%'}}};
		}

		std::vector<Switch> LibertyCitySwitches(const Memory& m)
		{
			return FixedSwitches(m, LIBERTY_CITY_SWITCHES);
		}

		/// The clock's word is 1, or 0 before the game has set up its display.
		std::vector<Switch> WithClock(const Memory& m, std::vector<Switch> switches, u32 clock)
		{
			if (!switches.empty() && m.Read(clock) <= 1)
				switches.push_back({Bit(Item::Clock), clock, ~0u, 0, 1});
			return switches;
		}

		template <const auto& SWITCHES, u32 CLOCK>
		std::vector<Switch> ViceCitySwitches(const Memory& m)
		{
			return WithClock(m, FixedSwitches(m, SWITCHES), CLOCK);
		}

		std::vector<Switch> LibertyStoriesSwitches(const Memory& m)
		{
			return WithClock(m, FixedSwitches(m, LIBERTY_STORIES_SWITCHES), 0x3da078);
		}

		/// \param by how far the data is from where the first revision has it
		/// \param button L1 of the first controller
		std::vector<Switch> SanAndreasSwitches(const City& c, const Memory& m, u32 by, u32 button)
		{
			std::vector<Switch> switches = WithClock(m, FixedSwitches(m, SanAndreasSwitches(by)), 0x66bca0 + by);
			if (switches.empty())
				return {};
			// The panel has the rounds only while the player is on foot.
			const u32 player = m.Object(c.player);
			if (player && (m.Read<u8>(player + c.aboard) & 1))
			{
				for (Switch& s : switches)
					s.items |= s.items == Bit(Item::Ammunition) ? Bit(Item::Other) : 0;
			}

			// The stars are 5 while they are there, 1 to 4 while they come and go, and 0 without them. In state 2 the game fades
			// them in by a count and leaves the state alone. From far below 0 the count does not get anywhere.
			constexpr u32 there = 5, coming = 2, below_zero = 0x80000000;
			const u32 stars = 0x66bc8c + by, count = 0x66bc88 + by;
			const bool stopped = m.Read(count) & below_zero;
			const u32 state = m.Read(stars);
			// The count and the radar's byte share their words with numbers that change, so these say nothing about them. The
			// addresses are the program's own, and it is the same one as long as its first instruction is.
			constexpr u32 program = 0x100000;
			if (state <= there)
				switches.push_back({Bit(Item::Wanted) | (state ? 0 : Bit(Item::Other)), count, below_zero, below_zero, 0, stopped, program});
			if (state && state <= there)
				switches.push_back({Bit(Item::Wanted), stars, ~0u, coming, there, stopped});

			// A script writes 1 when it wants no map, and 0 again. Any other number is none as well, so 2 says who wrote it.
			constexpr u32 no_map = 2;
			const u32 map = m.Read<u8>(0x66bca8 + by), trip = m.Read(0x66bbb4 + by);
			// The player's statistics, which show while the button is held, and the offer to skip a trip go with the map.
			const bool kept = m.Read<u16>(button) || trip == 1 || trip == 4;
			if (map == 0 || map == no_map)
				switches.push_back({Bit(Item::Map) | (kept ? Bit(Item::Other) : 0), 0x66bca8 + by, 0xff, no_map, 0, map == no_map, program});
			return switches;
		}

		template <const City& CITY, u32 BY, u32 BUTTON>
		std::vector<Switch> SanAndreasSwitches(const Memory& m)
		{
			return SanAndreasSwitches(CITY, m, BY, BUTTON);
		}

		constexpr Texture LIBERTY_STORIES_TEXTURES[] = {
			// Through the engine's own sprite: a pointer to a texture, whose first word points to its raster, whose first
			// word points to the indices.
			{"font1", 256, 256, 4, Layout::Upload, {0x40845c, 0, 3}, {0x40845c, 0x8000, 3}, 0xb536fb2f},
			{"hudnumbers", 128, 64, 8, Layout::Upload, {0x433e1c, 0, 3}, {0x433e1c, 0x2000, 3}, 0xb8ce2f00},
		};

		bool SetIcon(Texture& t, u32 pixels, u32 palette, u32 depth)
		{
			t.pixels = pixels;
			t.palette = palette;
			t.depth = static_cast<int>(depth);
			return pixels >= 0x100000 && palette >= 0x100000 && !((pixels | palette) & 3) && (depth == 4 || depth == 8);
		}

		// These read an icon's description. It takes the place of the pointers in the texture that led to it.
		bool FindIcon(Bytes memory, Texture& t)
		{
			const u32 at = Follow(memory, t.pixels);
			if (!at || memory.size() < 24 || at > memory.size() - 24)
				return false;
			const u8* raster = memory.data() + at;
			// The arrow among them is larger. No marker has it.
			return Word(raster + 12) == ICON_SIZE && Word(raster + 16) == ICON_SIZE &&
			       SetIcon(t, Word(raster + 4), Word(raster + 8), Word(raster + 20));
		}

		bool FindLibertyStoriesIcon(Bytes memory, Texture& t)
		{
			const u32 at = Follow(memory, t.pixels);
			if (!at || memory.size() < 8 || at > memory.size() - 8)
				return false;
			// 6 bits each: the width and the height as powers of two, and the depth. The palette follows the indices.
			const u32 pixels = Word(memory.data() + at), form = Word(memory.data() + at + 4);
			const u32 depth = (form >> 12) & 63;
			t.layout = (form & (1 << 24)) ? Layout::Upload : Layout::Linear;
			return (1 << (form & 31)) == ICON_SIZE && (1 << ((form >> 6) & 31)) == ICON_SIZE &&
			       SetIcon(t, pixels, pixels + ICON_SIZE * ICON_SIZE * depth / 8, depth);
		}

		constexpr Icons LIBERTY_CITY_ICONS = {0x3fba20, 21, 3, Layout::Linear, FindIcon};
		constexpr Icons VICE_CITY_ICONS = {0x4422d0, 40, 3, Layout::Upload, FindIcon};
		constexpr Icons VICE_CITY_EARLIER_ICONS = {0x4386e0, 40, 3, Layout::Upload, FindIcon};
		constexpr Icons VICE_CITY_EUROPE_ICONS = {0x4433d0, 40, 3, Layout::Upload, FindIcon};
		constexpr Icons SAN_ANDREAS_ICONS = {0x703a70, 64, 2, Layout::Upload, FindIcon};
		constexpr Icons SAN_ANDREAS_3_ICONS = {0x7045f0, 64, 2, Layout::Upload, FindIcon};
		constexpr Icons SAN_ANDREAS_EUROPE_ICONS = {0x703a70 + EUROPE, 64, 2, Layout::Upload, FindIcon};
		constexpr Icons SAN_ANDREAS_EUROPE_2_ICONS = {0x7045f0 + EUROPE, 64, 2, Layout::Upload, FindIcon};
		constexpr Icons LIBERTY_STORIES_ICONS = {0x388fc8, 62, 3, Layout::Upload, FindLibertyStoriesIcon};

		/// A square texture in one of a city's two files of them. The checksum is that of its indices and then its palette.
		struct Sheet
		{
			const char* name; // null ends the list
			bool hud; // in the file of the game's own gauges, not in the fonts
			int size, depth;
			u32 crc;
		};

		/// Where the discs keep the street map, as one small texture for each square, and the lettering. All of it is found by the
		/// names of the files and textures, since each region and pressing has its files at other sectors.
		struct CityDisc
		{
			Layout layout;
			const char* directory; // of the archive with the squares. Without one the archive starts with it
			u32 squares, crc; // how many the map has, and the checksum of all of them in the order of their numbers
			Sheet sheets[4];
		};

		constexpr CityDisc LIBERTY_CITY_DISC = {Layout::Linear, "MODELS/GTA3.DIR", 64, 0xd4ca4bf2,
			{{"font1", false, 512, 4, 0xf92417af}, {"radar_north", true, 16, 4, 0x18335c80}, {"radardisc", true, 64, 4, 0x4a6e41b2}}};
		constexpr CityDisc VICE_CITY_DISC = {Layout::Upload, "MODELS/GTA3.DIR", 64, 0x136c1a35,
			{{"font1", false, 512, 4, 0x2fd2ea40}, {"font2", false, 512, 4, 0x8c6c8496}, {"radar_north", true, 16, 4, 0xf769316c},
				{"radardisc", true, 64, 8, 0xa80d6874}}};
		constexpr CityDisc SAN_ANDREAS_DISC = {Layout::Upload, nullptr, 144, 0x4530cdde,
			{{"font1", false, 512, 4, 0x5bedab6b}, {"font2", false, 512, 4, 0x69241754}, {"radar_north", true, 16, 4, 0x2e437bee}}};

		/// A texture in a file of them, a texture dictionary of the RenderWare engine.
		struct Raster
		{
			std::string_view name;
			Bytes indices, palette;

			u32 Crc(u32 seed = 0) const { return Checksum(palette, Checksum(indices, seed)); }
		};

		/// Finds a square texture by its name, or the first one when that is empty. Nothing when the file does not hold together.
		Raster FindRaster(Bytes file, std::string_view name, int size, int depth, Layout layout)
		{
			// The file is a row of chunks, each with 12 bytes in front: a kind, a size and a version. In that of a texture lie, as chunks
			// too, its platform, its name, that of its mask, its form, and the indices and the palette with 80 bytes before each.
			constexpr size_t first = 28, header = 12, to_name = 44, to_indices = 192, gap = 80;
			const size_t row = layout == Layout::Upload ? std::max(128 / depth, size) : size; // as Decode has it
			const size_t indices = row * size * depth / 8, palette = size_t(4) << depth;
			for (size_t at = first; at + to_name <= file.size(); at += header + Word(&file[at + 4]))
			{
				const size_t name_size = Word(&file[at + to_name - 8]), mask = at + to_name + name_size;
				if (mask + header > file.size())
					break;
				const std::string_view padded(reinterpret_cast<const char*>(&file[at]) + to_name, name_size);
				const std::string_view here = padded.substr(0, padded.find('\0'));
				if (!name.empty() && here != name)
					continue;
				const size_t start = at + to_name + name_size + Word(&file[mask + 4]) + to_indices;
				if (start + indices + gap + palette > file.size())
					break;
				return {here, file.subspan(start, indices), file.subspan(start + indices + gap, palette)};
			}
			return {};
		}

		/// A file of the disc. What cannot be read of it is 0, and what is taken from it then has another checksum.
		Buffer ReadFile(const SectorReader& read, const DiscFile& file)
		{
			constexpr u32 most = 1 << 20;
			Buffer bytes(std::min(file.size, most));
			read(file.sector, bytes);
			return bytes;
		}

		/// The list of the files in an archive that starts with it, after four letters and the number of files.
		Buffer ReadDirectory(const SectorReader& read, u32 archive)
		{
			constexpr u32 most = 0x10000;
			Buffer bytes(8);
			read(archive, bytes);
			bytes.resize(8 + std::min(Word(&bytes[4]), most) * 32);
			read(archive, bytes);
			bytes.erase(bytes.begin(), bytes.begin() + 8);
			return bytes;
		}

		/// Loads the map, whose squares are files of their own in the archive that starts at this sector and has this directory.
		bool PublishStreets(const CityDisc& disc, const SectorReader& read, u32 archive, const Buffer& files, const Publish& publish)
		{
			// 32 bytes for a file: its place and its size, both in sectors, and its name. Liberty City has the names in capitals.
			constexpr u32 entry_size = 32, square_sectors = 5, square_size = square_sectors * 2048;
			std::vector<u32> sectors;
			for (size_t at = 0; at + entry_size <= files.size(); at += entry_size)
			{
				const std::string_view name(reinterpret_cast<const char*>(&files[at + 8]), 5);
				if (Word(&files[at + 4]) == square_sectors && (name == "radar" || name == "RADAR"))
					sectors.push_back(archive + Word(&files[at]));
			}
			// In the order in which they lie on the disc. If there are more or fewer than there should be, the checksum is another one.
			std::sort(sectors.begin(), sectors.end());
			sectors.resize(disc.squares);

			Buffer data(disc.squares * square_size);
			std::vector<Raster> squares(disc.squares);
			for (size_t i = 0; i < sectors.size(); i++)
			{
				const std::span<u8> file = std::span(data).subspan(i * square_size, square_size);
				read(sectors[i], file);
				const Raster square = FindRaster(file, {}, 128, 4, disc.layout);
				// The number follows "radar" in the texture's name.
				u32 number = 0;
				for (const char digit : square.name.substr(std::min<size_t>(square.name.size(), 5)))
					number = 10 * number + (digit - '0');
				if (number < squares.size())
					squares[number] = square;
			}
			u32 crc = 0;
			for (const Raster& square : squares)
				crc = square.Crc(crc);
			if (crc != disc.crc)
				return false;
			for (size_t i = 0; i < squares.size(); i++)
			{
				if (!Decode({"map", 128, 128, 4, disc.layout, 0, 0}, squares[i].indices, squares[i].palette, publish, static_cast<int>(i)))
					return false;
			}
			return true;
		}

		bool PublishCity(const CityDisc& disc, const SectorReader& read, const Publish& publish)
		{
			// The names first, and then the files in the order in which they lie on the disc.
			const DiscFile fonts_file = FindFile(read, "MODELS/FONTS.TXD"), hud_file = FindFile(read, "MODELS/HUD.TXD");
			const DiscFile list = disc.directory ? FindFile(read, disc.directory) : DiscFile(), archive = FindFile(read, "MODELS/GTA3.IMG");
			const Buffer fonts = ReadFile(read, fonts_file), hud = ReadFile(read, hud_file);
			const Buffer files = disc.directory ? ReadFile(read, list) : ReadDirectory(read, archive.sector);
			if (!PublishStreets(disc, read, archive.sector, files, publish))
				return false;
			for (const Sheet& sheet : disc.sheets)
			{
				if (!sheet.name)
					break;
				const Raster raster = FindRaster(sheet.hud ? hud : fonts, sheet.name, sheet.size, sheet.depth, disc.layout);
				if (raster.Crc() != sheet.crc ||
					!Decode({sheet.name, sheet.size, sheet.size, sheet.depth, disc.layout, 0, 0}, raster.indices, raster.palette, publish))
					return false;
			}
			return true;
		}

		template <const CityDisc& DISC>
		bool PublishCity(const SectorReader& read, s32, const Publish& publish)
		{
			return PublishCity(DISC, read, publish);
		}

		/// Liberty City Stories has its squares one after the other among other records, each a texture without a dictionary
		/// around it. Its lettering comes from memory. The disc has 63 squares; the one missing is open water.
		bool PublishLibertyStories(const SectorReader& read, s32, const Publish& publish)
		{
			constexpr u32 record_size = 10240, pixels = 64, palette = pixels + 8192, name_at = 0x2098;
			const Buffer data = Read(read, {1238879, 0xa2000, 0x3065fb2a});
			for (size_t start = 0; start + record_size <= data.size(); start += 2048)
			{
				const Bytes record = Bytes(data).subspan(start, record_size);
				const u8* name = record.data() + name_at;
				if (std::memcmp(name, "radar", 5) || std::memcmp(record.data(), "xet\0", 4))
					continue;
				int id = 0;
				for (int i = 5; i < 8 && name[i] >= '0' && name[i] <= '9'; i++)
					id = 10 * id + (name[i] - '0');
				if (!Decode({"map", 128, 128, 4, Layout::Upload, 0, 0}, record.subspan(pixels), record.subspan(palette), publish, id))
					return false;
				start += record_size - 2048;
			}
			return !data.empty();
		}
	} // namespace

	constexpr Panel LibertyCityPanel = {ReadCity<LIBERTY_CITY, LIBERTY_CITY_RADAR>, {}, {},
		PublishCity<LIBERTY_CITY_DISC>, &LIBERTY_CITY_ICONS, LibertyCitySwitches};
	constexpr Panel ViceCityPanel = {ReadCity<VICE_CITY, VICE_CITY_RADAR>, {}, {},
		PublishCity<VICE_CITY_DISC>, &VICE_CITY_ICONS, ViceCitySwitches<VICE_CITY_SWITCHES, 0x4bae94>};
	constexpr Panel ViceCityEarlierPanel = {ReadCity<VICE_CITY_EARLIER, VICE_CITY_EARLIER_RADAR>, {}, {},
		PublishCity<VICE_CITY_DISC>, &VICE_CITY_EARLIER_ICONS, ViceCitySwitches<VICE_CITY_EARLIER_SWITCHES, 0x4b1114>};
	constexpr Panel ViceCityEuropePanel = {ReadCity<VICE_CITY_EUROPE, VICE_CITY_EUROPE_RADAR>, {}, {},
		PublishCity<VICE_CITY_DISC>, &VICE_CITY_EUROPE_ICONS, ViceCitySwitches<VICE_CITY_EUROPE_SWITCHES, 0x4bc094>};
	constexpr Panel SanAndreasPanel = {ReadCity<SAN_ANDREAS, SAN_ANDREAS_RADAR>, {}, {},
		PublishCity<SAN_ANDREAS_DISC>, &SAN_ANDREAS_ICONS, SanAndreasSwitches<SAN_ANDREAS, 0, 0x700b48>};
	constexpr Panel SanAndreas3Panel = {ReadCity<SAN_ANDREAS_3, SAN_ANDREAS_3_RADAR>, {}, {},
		PublishCity<SAN_ANDREAS_DISC>, &SAN_ANDREAS_3_ICONS, SanAndreasSwitches<SAN_ANDREAS_3, 0x780, 0x7016c8>};
	constexpr Panel SanAndreasEuropePanel = {ReadCity<SAN_ANDREAS_EUROPE, SAN_ANDREAS_EUROPE_RADAR>, {}, {},
		PublishCity<SAN_ANDREAS_DISC>, &SAN_ANDREAS_EUROPE_ICONS, SanAndreasSwitches<SAN_ANDREAS_EUROPE, EUROPE, 0x700b48 + EUROPE>};
	constexpr Panel SanAndreasEurope2Panel = {ReadCity<SAN_ANDREAS_EUROPE_2, SAN_ANDREAS_EUROPE_2_RADAR>, {}, {},
		PublishCity<SAN_ANDREAS_DISC>, &SAN_ANDREAS_EUROPE_2_ICONS,
		SanAndreasSwitches<SAN_ANDREAS_EUROPE_2, 0x780 + EUROPE, 0x7016c8 + EUROPE>};
	constexpr Panel LibertyStoriesPanel = {ReadCity<LIBERTY_STORIES, LIBERTY_STORIES_RADAR>, LIBERTY_STORIES_TEXTURES, {},
		PublishLibertyStories, &LIBERTY_STORIES_ICONS, LibertyStoriesSwitches};
} // namespace GamePanels

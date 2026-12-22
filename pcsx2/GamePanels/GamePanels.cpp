// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/GamePanels.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace GamePanels
{
	namespace
	{
		constexpr u32 MEMORY_SIZE = 0x2000000;

		struct Memory
		{
			std::span<const u8> bytes;

			template <typename T = u32>
			T Read(u32 addr) const
			{
				T value{};
				if (addr <= bytes.size() && bytes.size() - addr >= sizeof(T))
					std::memcpy(&value, bytes.data() + addr, sizeof(value));
				return value;
			}

			/// The pointer at addr, or 0 when it cannot be one. The structures read through it fit in the 4 KiB kept
			/// free at the end of memory.
			u32 Object(u32 addr) const
			{
				const u32 p = Read(addr);
				return p >= 0x100000 && p <= MEMORY_SIZE - 0x1000 && !(p & 3) ? p : 0;
			}

			/// Whether this text and the zero after it are at addr.
			bool Text(u32 addr, std::string_view text) const
			{
				return addr <= bytes.size() && bytes.size() - addr > text.size() &&
					   !std::memcmp(bytes.data() + addr, text.data(), text.size()) && !bytes[addr + text.size()];
			}
		};

		/// Two signed offsets in screen order, x to the right and y down.
		s32 Point(float x, float y)
		{
			return static_cast<s32>((u32(u16(std::lround(x))) << 16) | u16(std::lround(y)));
		}

		// The Grand Theft Auto games share an engine. Offsets are from the player object except where noted.
		struct City
		{
			u32 clock, minute, player, money;
			u32 table, table_offset; // the player object's method table, which tells it from freed memory
			u32 health, armour;
			u32 wanted_holder, wanted; // the holder is a pointer; without one the stars are in the player object
			u32 car, aboard;
			u32 driver, velocity, body; // from the vehicle object
			bool san_andreas;
		};

		constexpr City LIBERTY_CITY = {0x4166e4, 0x4166e8, 0x510380, 0x51042c, 0x412080, 0x50, 0x300, 0x304,
			0x560, 0x18, 0x354, 0x358, 0x1d0, 0x94, 0x22c, false};
		constexpr City VICE_CITY = {0x4ba778, 0x4ba77c, 0x5d13c0, 0x5d1460, 0x4b3370, 0x40, 0x368, 0x36c,
			0x610, 0x20, 0x3bc, 0x3c0, 0x1a8, 0x6c, 0x204, false};
		constexpr City SAN_ANDREAS = {0x66b7ac, 0x66b7b0, 0x7095d0, 0x7096b8, 0x65bdb0, 0, 0x580, 0x588,
			0x4b8, 0x2c, 0x5cc, 0x4a5, 0x468, 0x44, 0x4c8, true};
		constexpr City SAN_ANDREAS_3 = {0x66bf2c, 0x66bf30, 0x70a160, 0x70a248, 0x65c530, 0, 0x580, 0x588,
			0x4b8, 0x2c, 0x5cc, 0x4a5, 0x468, 0x44, 0x4c8, true};
		constexpr City LIBERTY_STORIES = {0x3d9b74, 0x3d9b80, 0x408e40, 0x408f00, 0x3cb278, 0x5c, 0x4b8, 0x4bc,
			0, 0x810, 0x534, 0x538, 0x1f8, 0x70, 0x268, false};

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
		constexpr Radar VICE_CITY_RADAR = {0x5cb660, 75, 0x38, 0x26, 0x27, 0x28, 0, 0x32, 0x34, 0x30, 40,
			{0x4ba928, 0x650}, {0x4ba924, 0x700}, {0x4ba934, 0x1a0}, 0, 0x4ba2f0, 0x555880, false, true, false, 0,
			{{0x712b49, 0x7f0000}, {0x5fa06a, 0x007f00}, {0x80a7f3, 0x00007f}, {0xe1e1e1, 0x7f7f7f}, {0xffff00, 0x7f7f00},
				{0xff00ff, 0x7f007f}, {0x00ffff, 0x007f7f}}};
		constexpr Radar LIBERTY_STORIES_RADAR = {0x3f6360, 75, 0x50, 0x32, 0x33, 0x34, 0x42, 0x3e, 0x40, 0x3c, 62,
			{0x3d5aec, 0x780}, {0x3d5ae8, 0xcd0}, {0x3d5af8, 0x220}, 0, 0x3d9c10, 0x3cf0f4, true, true, true, 0,
			{{0xff484d, 0x7f0000}, {0x5fa06a, 0x007f00}, {0x484dff, 0x00007f}, {0xe1e1e1, 0x7f7f7f}, {0xffff00, 0x7f7f00},
				{0xff00ff, 0x7f007f}, {0x00ffff, 0x007f7f}, {0x7f007f, 0x7f007f}}};

		// Both revisions of San Andreas have the same entries at different addresses. Colour 7 is that of a friend or a foe.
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
				// In San Andreas an object that stands upright can do without a matrix.
				const u32 transform = c.san_andreas ? m.Object(object + 0x14) : object;
				p = ReadPosition(m, transform ? transform + 0x30 : object + 4);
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
				u32 look = e.icon;
				if (!look)
				{
					const MarkerForm form = r.heights && from.z < p.z - 2 ? MarkerForm::Above :
					                        r.heights && from.z > p.z + 4 ? MarkerForm::Below :
					                                                        MarkerForm::Square;
					look = MARKER_PLAIN | std::clamp(e.size, 0, 15) << 2 | static_cast<u32>(form);
				}
				// Nothing on the maps is farther out than this, but a vehicle can leave them.
				const auto decimetres = [](float v) { return std::clamp(v * 10, -32768.0f, 32767.0f); };
				ranks[at] = rank;
				values[at * MARKER_SIZE] = Point(decimetres(p.x), decimetres(p.y));
				values[at * MARKER_SIZE + 1] = static_cast<s32>(colour << 8 | (e.near ? MARKER_NEAR : 0) | look);
			}
			f[Nearby] = used;
		}

		bool ReadCity(const City& c, const Radar& r, const Memory& m, Frame& f)
		{
			const u32 p = m.Object(c.player);
			if (!p || m.Read(p + c.table_offset) != c.table)
				return false;

			f[Hour] = m.Read<u8>(c.clock);
			f[Minute] = m.Read<u8>(c.minute);
			const float health = m.Read<float>(p + c.health);
			const float armour = m.Read<float>(p + c.armour);
			if (f[Hour] > 23 || f[Minute] > 59 || !(health >= 0 && health < 10000 && armour >= 0 && armour < 10000))
				return false;
			f[Health] = std::lround(health);
			f[Armour] = std::lround(armour);
			f[Money] = m.Read<s32>(c.money);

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
			f[Wanted] = m.Read<s32>(holder + c.wanted);
			if (f[Wanted] < 0 || f[Wanted] > 6)
				return false;

			f[Clip] = -1;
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
						f[Clip] = single ? total : clip / unit;
						f[Reserve] = single ? -1 : (total - clip) / unit;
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
			f[East] = std::lround(at.x * 10);
			f[North] = std::lround(at.y * 10);
			// The second row of the matrix points forwards.
			const float ahead_x = m.Read<float>(transform + 0x10), ahead_y = m.Read<float>(transform + 0x14);
			if (std::abs(ahead_x) < 2 && std::abs(ahead_y) < 2)
				f[Facing] = std::lround(std::atan2(ahead_x, ahead_y) * 57.29578f);
			ReadMarkers(c, r, m, p, at, f);

			if (driving)
			{
				const float vx = m.Read<float>(car + c.velocity), vy = m.Read<float>(car + c.velocity + 4);
				const float body = m.Read<float>(car + c.body);
				if (std::abs(vx) < 10 && std::abs(vy) < 10 && body >= -10000 && body <= 100000)
				{
					f[Vehicle] = 1;
					// Metres per 20 ms physics step, to km/h.
					f[Speed] = std::lround(std::sqrt(vx * vx + vy * vy) * 180);
					f[Condition] = std::lround(body);
				}
			}
			return true;
		}

		template <const City& CITY, const Radar& RADAR>
		bool ReadCity(const Memory& m, Frame& f)
		{
			return ReadCity(CITY, RADAR, m, f);
		}

		bool ReadGodOfWar2(const Memory& m, Frame& f)
		{
			const float health = m.Read<float>(0x2d8748), capacity = m.Read<float>(0x2d874c);
			const float magic = m.Read<float>(0x2d8750), magic_cap = m.Read<float>(0x2d8754);
			const u32 orbs = m.Read(0x2d8760);
			// The display never goes below 1. The player's own health does, and then the game is over.
			const u32 display = m.Object(0x2d8734);
			const float own = display ? m.Read<float>(display - 0x388) : 0;
			if (!m.Object(0x2d85e4) || !(own > 0) ||
				!(capacity > 0 && capacity <= 10000 && health >= 0 && health <= capacity) ||
				!(magic_cap >= 0 && magic_cap <= 10000 && magic >= 0 && magic <= magic_cap) || orbs > 99999999)
				return false;
			f[Health] = std::lround(health);
			f[Capacity] = std::lround(capacity);
			f[Magic] = std::lround(magic);
			f[MagicCap] = std::lround(magic_cap);
			f[Money] = orbs;
			f[Eyes] = m.Read<u8>(0x335876);
			f[Feathers] = m.Read<u8>(0x335877);
			// -1 until the story gives the player the rage meter.
			const float rage = m.Read<float>(0x335848);
			f[Rage] = (m.Read(0x335834) & 0x200) && rage >= 0 && rage <= 100 ? std::lround(rage) : -1;
			return true;
		}

		/// The object that draws the camouflage index, or 0 where the game has none. The game keeps its running objects
		/// in a ring, each with a pointer to the next at 0x10 and one to its name at 0x38. The ring starts and ends at a
		/// node in the part of the program that never leaves memory. The code of the gauge itself is loaded with each
		/// area, at a different address.
		u32 SnakeEaterCamouflageGauge(const Memory& m)
		{
			constexpr u32 ring = 0x213810;
			constexpr int longest = 256; // 17 objects is the most seen
			u32 object = m.Object(ring + 0x10);
			for (int i = 0; i < longest && object && object != ring; i++)
			{
				if (m.Text(m.Read(object + 0x38), "NewCamoufGauge"))
					return object;
				object = m.Object(object + 0x10);
			}
			return 0;
		}

		bool ReadSnakeEater(const Memory& m, Frame& f)
		{
			const u32 p = m.Object(0x1d5b38);
			if (!p || !m.Object(0x1d74a0) || !m.Read(0x1d7444))
				return false;
			f[Health] = m.Read<s16>(p + 0x684);
			f[Capacity] = m.Read<s16>(p + 0x686);
			f[Stamina] = m.Read<s16>(p + 0xa4a);
			f[StaminaCap] = m.Read<s16>(p + 0xa4c);
			if (f[Health] < 0 || f[Capacity] <= 0 || f[Health] > f[Capacity] || f[Stamina] < 0 ||
				f[StaminaCap] <= 0 || f[Stamina] > f[StaminaCap])
				return false;
			f[Uniform] = m.Read<s8>(p + 0x67e);
			f[Face] = m.Read<s8>(p + 0x67f);
			// -101 when the game shows no index: an area without the gauge, the gauge switched off (0x44), a radio call or
			// the survival viewer (the status bit the gauge tests before it draws).
			const u32 gauge = SnakeEaterCamouflageGauge(m);
			const bool covered = (m.Read(0x24ec90) | m.Read(0x24ec94)) & 8;
			const bool shown = gauge && !m.Read(gauge + 0x44) && !covered;
			const s32 tenths = m.Read<s32>(0x1d7448);
			f[Camo] = shown && tenths >= -1000 && tenths <= 1000 ? tenths / 10 : -101;
			return true;
		}

		/// Where Armored Core 3 keeps the player's machine, and in it the pointers to the parts it is fitted with.
		constexpr u32 CORE = 0x4f50a0, FITTED = CORE + 0x778;

		/// Adds the weapon that a fitted part is, if the part names its kind and a weapon's record has a possible count.
		void AddWeapon(const Memory& m, Frame& f, Mount mount, u32 part, u32 left, u32 most, bool in_hand)
		{
			// A part starts with its name and its kind, 18 characters each. The longest kind of weapon has 16.
			std::array<char, 18> kind;
			for (u32 i = 0; i < kind.size(); i++)
			{
				kind[i] = m.Read<char>(part + 18 + i);
				if (kind[i] < ' ' || kind[i] > '~')
					return;
			}
			if (kind[0] == ' ' || kind[16] != ' ' || kind[17] != ' ' || most > 9999 || left > most ||
				u32(f[Weapons] + 1) * WEAPON_SIZE > POINT_COUNT)
				return;
			if (in_hand)
				f[Selected] = f[Weapons];
			const u32 at = Points + f[Weapons]++ * WEAPON_SIZE;
			f[at] = left << 16 | most;
			f[at + 1] = static_cast<s32>(mount);
			std::memcpy(&f[at + 2], kind.data(), 16);
		}

		/// Fills in the weapons as the game's cockpit lists them. Four records have the ones that count rounds, whatever
		/// they are: each says where its weapon is mounted, and the part fitted there has the weapon's kind.
		void ReadArmoredCore3Weapons(const Memory& m, Frame& f)
		{
			constexpr u32 records = CORE + 0x8c0, record_size = 0x80, count = 4;
			// The place in FITTED of the part on each mount. A pair for both backs has a record for each, and the game lists
			// the left one. Arms that are weapons themselves are fitted as the arms. The game passes over number 5, which a
			// record without a weapon and the right one of a pair have.
			constexpr u32 none = 0;
			constexpr std::array<u32, 7> places = {13, 10, 11, 8, 10, none, 2};
			const u32 in_hand = m.Read<u8>(CORE + 0x1d);

			f[Selected] = -1;
			for (u32 i = 0; i < count; i++)
			{
				const u32 record = records + i * record_size;
				const u8 mount = m.Read<u8>(record + 6);
				const u32 place = mount < places.size() ? places[mount] : none;
				const u32 part = place != none ? m.Object(FITTED + place * 4) : 0;
				const u32 most = m.Read<u16>(record + 0x1a);
				if (!part || most == 0)
					continue;
				// The part and the record both have the weapon's number.
				const bool arms = static_cast<Mount>(mount) == Mount::BothArms;
				const u32 number = arms ? m.Read<u8>(part + 0x11c) : m.Read<u16>(part + 0x104);
				if (number == m.Read(record))
					AddWeapon(m, f, static_cast<Mount>(mount), part, m.Read<u16>(record + 0x18), most, i == in_hand);
			}

			// The left arm is used by a button of its own and is never in hand. A gun there has its record elsewhere. The
			// game counts nothing for a blade or a shield.
			constexpr u8 gun = 3, empty = 4;
			constexpr u32 gun_record = 0x5080f0;
			const u32 part = m.Object(FITTED + 12 * 4);
			const u8 type = m.Read<u8>(CORE + 0xb42);
			if (!part || type >= empty)
				return;
			if (type != gun)
				AddWeapon(m, f, Mount::LeftArm, part, 0, 0, false);
			else if (const u32 most = m.Read<u16>(gun_record + 0x1a);
				most && m.Read(gun_record) == m.Read<u8>(part + 0x101))
				AddWeapon(m, f, Mount::LeftArm, part, m.Read<u16>(gun_record + 0x18), most, false);
		}

		bool ReadArmoredCore3(const Memory& m, Frame& f)
		{
			// The cockpit keeps the charge it shows; the generator's record has the capacity.
			const u32 armour = m.Read(0x4b823c), heat = m.Read(0x4b824c);
			const u32 charge = m.Read(0x4b826c), limit = m.Read(0x4f5bf0);
			if (m.Read(0x4b8238) != 1 || armour == 0 || armour > 99999 || heat > 9999 ||
				limit == 0 || limit > 1000000 || charge > limit)
				return false;
			f[Health] = armour;
			f[Heat] = heat;
			f[Energy] = (charge * 100 + limit / 2) / limit;
			f[Charging] = m.Read<float>(0x4b8264) < 0;
			ReadArmoredCore3Weapons(m, f);
			return true;
		}

		bool ReadKatamari(const Memory& m, Frame& f)
		{
			// What the game is doing: 0 while a level is played, 9 on the title, 4 in the King's introduction to a level, 2
			// from the results to the choice of the next level, where the second one is 2 as well. Then whether the level
			// has ended, which is set during the scenes that follow the first steps, and the frames it has been played.
			if (m.Read<u8>(0x54ea86) != 0 || m.Read<u8>(0x54ea87) != 0 || m.Read<u8>(0x561192) != 0 ||
				m.Read(0x54eab4) == 0)
				return false;
			const float mm = m.Read<float>(0x4c2f00);
			const float size = m.Read<float>(0x9889c8);
			// The level's description has the size the ball starts with, in centimetres.
			const u32 level = m.Object(0x54ea9c);
			const float start = level ? m.Read<float>(level + 0x38) : 0;
			const float x = m.Read<float>(0x988de0), y = m.Read<float>(0x988de4), z = m.Read<float>(0x988de8);
			// The size is stored three times, in two units.
			if (!(mm >= 1 && mm < 10000000 && size > 0 && std::abs(mm - size * 10) < 1 && m.Read(0x9889cc) == u32(mm)) ||
				!(start > 0 && start < 1000000) ||
				!(std::abs(x) < 1e8f && std::abs(y) < 1e8f && std::abs(z) < 1e8f))
				return false;
			f[Diameter] = std::lround(mm * 100);
			f[StartDiameter] = std::lround(start * 1000);
			const u32 objects = m.Read<u16>(0x4c2ee6);
			// The camera's direction to the right, along the ground.
			const float right_x = m.Read<float>(0x54eac0), right_z = m.Read<float>(0x54eae0);
			if (objects > 2048 || !(std::abs(right_x * right_x + right_z * right_z - 1) < 0.02f))
				return true;

			// The nearest loose objects at about the ball's height, nearest first, in hundredths of its diameter. They are
			// turned so that what the camera looks at is up.
			constexpr u32 most = 32;
			std::array<float, most> distances;
			float farthest = 400 * size * size;
			u32 used = 0;
			for (u32 i = 0; i < objects; i++)
			{
				const u32 object = m.Object(0x4c2f04 + i * 16);
				if (!object || (m.Read<u8>(object + 5) & 2))
					continue;
				const float dx = m.Read<float>(object + 0x80) - x, dz = m.Read<float>(object + 0x88) - z;
				const float d = dx * dx + dz * dz;
				if (!(d < farthest && std::abs(m.Read<float>(object + 0x84) - y) < 2 * size &&
						m.Read<float>(object + 0x8c) == 1))
					continue;
				u32 at = std::min(used, most - 1);
				for (; at && distances[at - 1] > d; at--)
				{
					distances[at] = distances[at - 1];
					f[Points + at] = f[Points + at - 1];
				}
				distances[at] = d;
				f[Points + at] = Point((dx * right_x + dz * right_z) * 100 / size, (dx * right_z - dz * right_x) * 100 / size);
				used = std::min(most, used + 1);
				if (used == most)
					farthest = distances.back();
			}
			f[Nearby] = used;
			return true;
		}

		bool ReadBurnout3(const Memory& m, Frame& f)
		{
			const u32 count = m.Read(0x64d384);
			const u32 player = m.Object(0x64d388);
			if (player != 0x64d3b0 || !count || count > 6 || count > m.Read(0x64d380))
				return false;
			const float x = m.Read<float>(player + 0x30), z = m.Read<float>(player + 0x38);
			const float dx = m.Read<float>(player + 0x20), dz = m.Read<float>(player + 0x28);
			const float speed = m.Read<float>(player + 0x54);
			const float length = std::sqrt(dx * dx + dz * dz);
			// The speed is checked against the copy the game's own gauge uses.
			if (!(std::abs(x) < 100000 && std::abs(z) < 100000 && length > 0.25f && length < 1.01f) ||
				!(speed >= 0 && speed < 250 && std::abs(speed - m.Read<float>(0x57bbac)) < 3))
				return false;
			f[Speed] = std::lround(speed * 100);

			// The other cars in decimetres, turned so that the player drives up the screen.
			for (u32 i = 1; i < count; i++)
			{
				const u32 car = m.Object(0x64d388 + i * 4);
				if (car != 0x652350 + (i - 1) * 0x2460)
					continue;
				const float rx = m.Read<float>(car + 0x30) - x, rz = m.Read<float>(car + 0x38) - z;
				if (rx * rx + rz * rz < 3000 * 3000)
				{
					f[Points + f[Nearby]++] =
						Point((rz * dx - rx * dz) * 10 / length, -(rx * dx + rz * dz) * 10 / length);
				}
			}
			return true;
		}

		struct Profile
		{
			std::string_view serial;
			u32 crc;
			Game game;
			bool (*read)(const Memory&, Frame&);
		};

		constexpr Profile PROFILES[] = {
			{"SLUS-20062", 0x5E115FB6, Game::LibertyCity, ReadCity<LIBERTY_CITY, LIBERTY_CITY_RADAR>},
			{"SLUS-20552", 0x248E6126, Game::ViceCity, ReadCity<VICE_CITY, VICE_CITY_RADAR>},
			{"SLUS-20946", 0x399A49CA, Game::SanAndreas, ReadCity<SAN_ANDREAS, SAN_ANDREAS_RADAR>},
			{"SLUS-20946", 0x2C6BE434, Game::SanAndreas3, ReadCity<SAN_ANDREAS_3, SAN_ANDREAS_3_RADAR>},
			{"SLUS-21423", 0x7EA439F5, Game::LibertyStories, ReadCity<LIBERTY_STORIES, LIBERTY_STORIES_RADAR>},
			{"SCUS-97481", 0x2F123FD8, Game::GodOfWar2, ReadGodOfWar2},
			{"SLUS-21359", 0x053D2239, Game::SnakeEater, ReadSnakeEater},
			{"SLUS-20435", 0xFDB4D261, Game::ArmoredCore3, ReadArmoredCore3},
			{"SLUS-21008", 0xFA7E3081, Game::Katamari, ReadKatamari},
			{"SLUS-21050", 0xBEBF8793, Game::Burnout3, ReadBurnout3},
		};
	} // namespace

	Game Identify(std::string_view serial, u32 crc)
	{
		for (const Profile& profile : PROFILES)
		{
			if (profile.crc == crc && profile.serial == serial)
				return profile.game;
		}
		return Game::None;
	}

	Frame Sample(Game game, std::span<const u8> memory, bool hardcore)
	{
		Frame frame{};
		if (hardcore)
			return frame;
		for (const Profile& profile : PROFILES)
		{
			if (profile.game != game)
				continue;
			// A reader that gives up half way must not leave values behind.
			if (memory.size() < MEMORY_SIZE || !profile.read(Memory{memory.first(MEMORY_SIZE)}, frame))
				frame = {};
			else
				frame[Valid] = 1;
			frame[Id] = static_cast<s32>(game);
		}
		return frame;
	}
} // namespace GamePanels

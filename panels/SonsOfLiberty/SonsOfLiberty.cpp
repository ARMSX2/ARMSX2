// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Metal Gear Solid 2: Sons of Liberty and Substance.

#include "GamePanels/SonsOfLibertyFrame.h"
#include "panels/SonsOfLiberty/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <numbers>
#include <optional>

namespace GamePanels
{
	namespace
	{
		/// Where the part of the program that never leaves memory has its variables. The rest of the program, with the radar and
		/// the player, is loaded anew for each area, at other addresses. Its objects are found by their names.
		struct Edition
		{
			u32 tasks; // the lists of what runs, by when in a frame it runs
			u32 game; // of the pointer to what a saved game keeps
			u32 player; // of the pointer to the player's task
			u32 status; // four words with bits for what goes on
			u32 paused; // what the game waits for, with a bit for each
			u32 loading;
			u32 ending; // two words that count while the player dies
			u32 gauges; // of the pointer to the first gauge
			u32 magazine; // the rounds in it, after the ones that it holds
			u32 gear; // the names of the weapons
			u32 marks; // of the pointer to the first mark for the radar
			u32 centre; // of the radar in the world
			u32 maps; // of the pointer to the map, the parts of it the player is in, and which others show from there
			u32 more; // how much farther the numbers are in what a saved game keeps
			u32 packs, first_pack; // how many packs of pictures there are, and the pointer to the first of them
			u32 palette; // of the lettering in GS memory
			float along, height; // vertical radius of the radar in world units and in pixels
		};
		constexpr Edition SONS_OF_LIBERTY_EDITION = {0x1b9d50, 0x191910, 0x1ecc98, 0x17f48c, 0x1e6928, 0x18feb0, 0x17f4e0, 0x1c6b30,
			0x1919e8, 0x191fe8, 0x18faa8, 0x1b8140, 0x191730, 0, 0x190b20, 0x1e6510, 0x3fe400, 52 / 0.0058852504f, 52};
		constexpr Edition EUROPE = {0x1b9d30, 0x18f6d4, 0x1ecf98, 0x17d20c, 0x1e6c38, 0x18dc80, 0x17d260, 0x1c6b10,
			0x18f7b0, 0x18fe38, 0x18d870, 0x1b8120, 0x18f4f0, 0, 0x18e8f0, 0x1e6820, 0x200400, 10000, 60};
		constexpr Edition SUBSTANCE_EDITION = {0x1bc6a0, 0x1931d8, 0x1f1898, 0x180bc0, 0x1eac58, 0x191600, 0x180c18, 0x1c9520,
			0x1932d8, 0x193988, 0x1911f8, 0x1baa80, 0x193000, 8, 0x192330, 0x1ea830, 0x3fe400, 52 / 0.0058852504f, 52};

		/// The numbers of weapons and items, and from the weapons' names on, the weapons' bits, the items' names and bits, and the
		/// pointers to how many of each he has and can carry.
		constexpr u32 WEAPON_COUNT = 22, ITEM_COUNT = 41, UNIFORM = 6;
		/// The pictures of the items come after those of the weapons, of which some have more than one.
		constexpr u32 FIRST_ITEM = 27;
		constexpr u32 WEAPON_BITS = 0x58, ITEM_NAMES = 0xb0, ITEM_BITS = 0x158, COUNTS = 0x1fc;

		/// Two gauges of the player's task.
		constexpr u32 LIFE = 0x2b0, GRIP = 0x320;

		bool IsTask(const Memory& m, u32 task, std::string_view name) { return task && m.Text(m.Read(task + 0x28), name); }

		/// The lists with the radar and all that shows the weapon and the item, and with what the radar has others do for it.
		constexpr u32 DISPLAY = 10, HELPERS = 6;

		/// The task of this name in a list, or 0 without one. When checking both window styles,
		/// distinguish a missing style from one with two owners.
		u32 FindTask(const Memory& m, const Edition& e, std::string_view name, u32 list = DISPLAY, bool* duplicate = nullptr)
		{
			constexpr u32 list_size = 100;
			constexpr int longest = 256; // 85 is the most seen in any of the lists
			u32 task = m.Object(e.tasks + list * list_size);
			u32 found = 0;
			for (int i = 0; i < longest && task; i++, task = m.Object(task))
			{
				if (!IsTask(m, task, name))
					continue;
				if (&e != &EUROPE)
					return task;
				if (found)
				{
					if (duplicate)
						*duplicate = true;
					return 0;
				}
				found = task;
			}
			return task ? 0 : found;
		}

		/// Copies a name of the game's, or leaves zeros when it is none.
		void AddName(const Memory& m, s32* to, u32 from)
		{
			std::array<char, GEAR_NAME> name{};
			for (u32 i = 0; i < name.size(); i++)
			{
				const char c = m.Read<char>(from + i);
				if (!c)
					break;
				if (c < ' ' || c > '~')
					return;
				name[i] = c;
			}
			std::memcpy(to, name.data(), name.size());
		}

		/// One weapon or item: its name, how many he has and at most, or 0 where the game shows no count.
		void AddGear(const Memory& m, SonsOfLibertyFrame panel, u32 index, u32 name, u32 left, u32 most)
		{
			AddName(m, panel.gearName(index), m.Read(name));
			panel.setLeft(index, left);
			panel.setMost(index, most);
		}

		/// The game has another picture for a weapon with a suppressor, and for the edge of the blade that he uses.
		u32 WeaponPicture(u32 weapon, u32 bits)
		{
			switch (weapon)
			{
				case 2: // USP
					return bits & 0x80 ? 24 : weapon;
				case 3: // SOCOM
					return bits & 0x10 ? 22 : weapon;
				case 13: // HF.BLADE
					return bits & 8 ? 26 : 25;
				case 15: // AKS-74U
					return bits & 0x20 ? 23 : weapon;
				default:
					return weapon;
			}
		}

		bool ReadGear(const Memory& m, const Edition& e, u32 game, Frame& f)
		{
			SonsOfLibertyFrame panel{f};
			const u32 weapon = m.Read<u16>(game + 0xfc), item = m.Read<u16>(game + 0xfe);
			if (weapon >= WEAPON_COUNT || item >= ITEM_COUNT)
				return false;
			const auto count = [&m, &e](u32 which, u32 number) -> u32 {
				const u32 counts = m.Object(e.gear + COUNTS + which * 4);
				return counts ? m.Read<u16>(counts + number * 2) : 0;
			};
			panel.held() = WeaponPicture(weapon, m.Read<u16>(game + 0x10c));
			panel.equipped() = item == UNIFORM && (m.Read<u16>(game + 0x10c) & 0x40) ? FIRST_ITEM + ITEM_COUNT : item ? FIRST_ITEM + item : 0;
			const u32 weapon_bits = m.Read(e.gear + WEAPON_BITS + weapon * 4), item_bits = m.Read(e.gear + ITEM_BITS + item * 4);
			constexpr u32 has_magazine = 8, no_count = 0x8000, no_item_count = 8;
			if (weapon)
				AddGear(m, panel, 0, e.gear + weapon * 4, count(0, weapon), weapon_bits & no_count ? 0 : count(1, weapon));
			if (weapon_bits & has_magazine)
			{
				panel.clip() = std::max(m.Read<s32>(e.magazine + 4), 0);
				panel.magazine() = std::clamp(m.Read<s32>(e.magazine), 0, 999);
				panel.clip() = std::min(panel.clip(), panel.magazine());
			}
			// The game writes the level of the card, and how many dog tags there are.
			constexpr u32 card = 18, dog_tags = 33;
			if (item)
			{
				const u32 most = count(3, item);
				const bool counts = item != card && item != dog_tags && most != 1 && !(item_bits & no_item_count);
				AddGear(m, panel, 1, e.gear + ITEM_NAMES + item * 4, count(2, item), counts ? most : 0);
			}
			return true;
		}

		/// A gauge's value, as a part of what it shows when full. None when it does not hold together.
		std::optional<s32> GaugeValue(const Memory& m, u32 numbers)
		{
			const s32 value = m.Read<s16>(numbers), most = m.Read<s16>(numbers + 2), least = m.Read<s16>(numbers + 4);
			if (most <= least)
				return {};
			return std::clamp((value - least) * 1000 / (most - least), 0, 1000);
		}

		/// The list of what the game has as bars at the upper left. The player's life comes first, with his breath below it while
		/// that counts. The others are his grip, and the life of someone he fights or has to look after.
		void ReadGauges(const Memory& m, const Edition& e, u32 life, Frame& f)
		{
			SonsOfLibertyFrame panel{f};
			constexpr u16 hidden = 1, weak = 0x10, has_breath = 0x20;
			panel.weak() = (m.Read<u16>(life + 0x26) & weak) != 0;
			if (m.Read<u16>(life + 0x26) & has_breath)
			{
				if (const std::optional<s32> breath = GaugeValue(m, life + 0x28))
				{
					panel.breath() = *breath;
					panel.breathCap() = 1000;
				}
			}
			constexpr int longest = 16;
			u32 gauge = m.Object(e.gauges);
			for (int i = 0; i < longest && gauge && panel.others() < static_cast<s32>(MOST_OTHERS); i++, gauge = m.Object(gauge + 0x3c))
			{
				if (gauge == life || (m.Read<u16>(gauge + 0x26) & hidden))
					continue;
				const std::optional<s32> value = GaugeValue(m, gauge + 0x18);
				if (!value)
					continue;
				const u32 index = panel.others()++;
				AddName(m, panel.gaugeName(index), gauge);
				panel.level(index) = *value;
				// Red, green and blue are four bytes apart.
				for (u32 end = 0; end < 2; end++)
				{
					const u32 color = gauge + 0x49 + end;
					(end ? panel.fullColour(index) : panel.emptyColour(index)) = m.Read<u8>(color) << 16 | m.Read<u8>(color + 4) << 8 | m.Read<u8>(color + 8);
				}
			}
		}

		/// Horizontal radius of the radar in world units and in pixels. Only the European radar is square.
		constexpr float ACROSS = 10000, WIDTH = 60;

		struct Spot
		{
			float x, z;
		};

		struct View
		{
			float x, y, z, sine, cosine;

			/// Where a place is on the radar, from its middle to the right and down, in the world's unit.
			Spot From(float to_x, float to_z) const
			{
				const float dx = to_x - x, dz = to_z - z;
				return {dx * cosine + dz * sine, dz * cosine - dx * sine};
			}
		};

		/// The part of the line from a to b that is on the radar. False when none of it is.
		bool Clip(Spot& a, Spot& b, float along)
		{
			float from = 0, until = 1;
			const Spot d = {b.x - a.x, b.z - a.z};
			for (const auto& [start, change, edge] : {std::array{a.x, d.x, ACROSS}, std::array{a.z, d.z, along}})
			{
				for (const float side : {-1.0f, 1.0f})
				{
					// How far the start is beyond this side, and how much farther the end is.
					const float beyond = side * start - edge, more = side * change;
					if (more == 0 && beyond > 0)
						return false;
					if (more > 0)
						until = std::min(until, -beyond / more);
					else if (more < 0)
						from = std::max(from, -beyond / more);
				}
			}
			if (!(from <= until))
				return false;
			const Spot start = a;
			a = {start.x + d.x * from, start.z + d.z * from};
			b = {start.x + d.x * until, start.z + d.z * until};
			return true;
		}

		void Place(SonsOfLibertyFrame panel, u32 index, Spot at)
		{
			panel.setRight(index, std::lround(at.x / RADAR_STEP));
			panel.setDown(index, std::lround(at.z / RADAR_STEP));
		}

		/// A longer list of marks is none.
		constexpr int MOST_MARKS = 256;

		/// The marks of the radar are the game's own list, which it keeps whether the radar shows or not.
		void ReadMarks(const Memory& m, const Edition& e, u32 radar, const View& view, u32 mode, Frame& f)
		{
			SonsOfLibertyFrame panel{f};
			constexpr u16 in_use = 1, has_cone = 2, makes_noise = 4, own_length = 8, leads = 0x10, sensed = 0x100, always = 0x200;
			constexpr u32 people = 8, things = 0x10, ways = 0x10000;
			const s32 turned = m.Read<s16>(radar + 0x742);
			u32 mark = m.Object(e.marks);
			for (int i = 0; i < MOST_MARKS && mark && panel.nearby() < static_cast<s32>(MOST_BLIPS); i++, mark = m.Object(mark))
			{
				const u16 bits = m.Read<u16>(mark + 4), kind = m.Read<u16>(mark + 10);
				const u32 place = m.Object(mark + 0x20);
				if (!place)
					continue;
				const Spot at = view.From(m.Read<float>(place), m.Read<float>(place + 8));
				if (std::abs(at.x) >= ACROSS || std::abs(at.z) >= e.along)
				{
					// Where he has to go has an arrow at the radar's edge while it is further away.
					if ((bits & leads) && (mode & ways))
					{
						const float x = at.x / ACROSS * WIDTH, z = at.z / e.along * e.height, length = std::hypot(x, z);
						const u32 index = panel.nearby()++;
						Place(panel, index, {x / length * ACROSS, z / length * e.along});
						panel.setAway(index, true);
					}
					continue;
				}
				if (!(at.x == at.x && at.z == at.z) || !(bits & in_use) || kind > 3)
					continue;
				if (kind && !(mode & (bits & sensed ? things : people)) && (bits & sensed || !(bits & always)))
					continue;
				// How far above or below him it is, and how much of that makes its colours darker and its cone go away.
				const float level = (m.Read<float>(place + 4) - view.y) * m.Read<float>(mark + 0x1c) + m.Read<float>(mark + 0x18);
				const bool elsewhere = !(std::abs(level * m.Read<float>(mark + 0x10)) < 1);
				u32 angle = m.Read<u16>(mark + 8) >> 8;
				if (!angle && m.Read<u16>(mark + 8) >> 2)
					angle = 1;
				const bool cone = (bits & has_cone) && angle && angle <= 16 && std::abs(level) <= 1 && (!(bits & sensed) ? mode & people : mode & things);
				const float length = bits & own_length ? m.Read<float>(mark + 0x14) : 6000;
				const u32 index = panel.nearby()++;
				Place(panel, index, at);
				panel.setKind(index, kind);
				panel.setFound(index, bits & sensed);
				panel.setAlways(index, !(bits & sensed) && (bits & always));
				panel.setElsewhere(index, elsewhere);
				panel.setHeard(index, bits & makes_noise);
				panel.setSees(index, cone);
				panel.setDirection(index, m.Read<u16>(mark + 6) + turned);
				panel.setAngle(index, angle);
				// The old encoding includes the high two bits of an out-of-range angle in the length.
				const u32 reach = length > 0 && length < 50000 ? u32(length / RADAR_STEP) : 0;
				panel.setReach(index, reach | (angle >> 6));
			}
		}

		constexpr u32 PART_SIZE = 0x5c, MOST_PARTS = 31;

		/// The parts that the area's map is made of.
		struct Map
		{
			u32 parts = 0, count = 0;
		};

		Map FindMap(const Memory& m, const Edition& e)
		{
			const u32 map = m.Object(e.maps), header = map ? m.Object(map) : 0, parts = header ? m.Object(map + 4) : 0;
			return parts ? Map{parts, std::min<u32>(m.Read<u16>(header + 2), MOST_PARTS)} : Map{};
		}

		/// The parts of the map that show from where the player is, with a bit for each, the first one lowest.
		u32 PartsShown(const Memory& m, const Edition& e)
		{
			const u32 inside = m.Read(e.maps + 4);
			u32 shown = 0;
			for (u32 i = 0; i < MOST_PARTS; i++)
			{
				if (inside & 0x40000000 >> i)
					shown |= inside | m.Read(e.maps + 0x10 + i * 4);
			}
			u32 parts = 0;
			for (u32 i = 0; i < MOST_PARTS; i++)
				parts |= (shown & 0x40000000 >> i ? 1u : 0) << i;
			return parts;
		}

		/// A wall belongs to another floor when it ends well below him or begins well above him.
		bool OnOtherFloor(float below, float above, float y) { return above < y - 1250 || below > y + 500; }

		/// Doors and other walls that move or go away are not part of the map's own data.
		void ReadDoors(const Memory& m, const Edition& e, const View& view, Frame& f)
		{
			SonsOfLibertyFrame panel{f};
			const Map map = FindMap(m, e);
			const s32 room = SonsOfLibertyFrame::RECORDS - panel.nearby();
			constexpr int longest = 512;
			constexpr u32 not_drawn = 0x808, locked = 0x2000000;
			for (u32 part = 0; part < map.count; part++)
			{
				const u32 list = panel.roomsShown() >> part & 1 ? m.Object(map.parts + part * PART_SIZE + 0x58) : 0;
				u32 wall = list && m.Read(list + 12) ? m.Object(list) : 0;
				for (int i = 0; i < longest && wall && panel.doors() < room; i++, wall = m.Object(wall + 4))
				{
					const u32 bits = m.Read(wall);
					if (bits & not_drawn)
						continue;
					std::array<s32, 8> ends;
					for (u32 k = 0; k < ends.size(); k++)
						ends[k] = m.Read<s32>(wall + 0x20 + k * 4);
					Spot a = view.From(ends[0], ends[2]), b = view.From(ends[4], ends[6]);
					if (!Clip(a, b, e.along))
						continue;
					const bool elsewhere = OnOtherFloor(ends[1], float(ends[1]) + ends[3], view.y) && OnOtherFloor(ends[5], float(ends[5]) + ends[7], view.y);
					const u32 index = panel.nearby() + panel.doors()++;
					Place(panel, index, a);
					panel.setLocked(index, bits & locked);
					panel.setDoorElsewhere(index, elsewhere);
					panel.setEndRight(index, std::lround(b.x / RADAR_STEP));
					panel.setEndDown(index, std::lround(b.z / RADAR_STEP));
				}
			}
		}

		void ReadRadar(const Memory& m, const Edition& e, u32 game, Frame& f)
		{
			SonsOfLibertyFrame panel{f};
			panel.phase() = m.Read<u16>(game + 0x112);
			const u32 radar = FindTask(m, e, "radar.c");
			if (!radar)
				return;
			// What it has decided to show in this frame, from the state of the game, the player's options and what he wears.
			const u32 mode = m.Read(radar + 0x720), phase = m.Read(radar + 0x73c);
			constexpr u32 walls = 2, marks = 0x1c;
			if (phase > static_cast<u32>(AlertPhase::Jammed) || (phase ? !mode : !(mode & (walls | marks))))
				return;
			panel.phase() = phase;
			// The bar below the word for the phase.
			if (const u32 bar = m.Object(radar + 0x708))
			{
				const float width = m.Read<float>(bar + 0x84) / 120;
				if (width >= 0 && width <= 1)
					panel.alarm() = std::lround(width * 1000);
			}
			const float x = m.Read<float>(e.centre), y = m.Read<float>(e.centre + 4), z = m.Read<float>(e.centre + 8);
			if (!(std::abs(x) < 1e6f && std::abs(y) < 1e6f && std::abs(z) < 1e6f))
				return;
			const s32 turned = m.Read<s16>(radar + 0x742) & 0xfff;
			const float angle = turned * std::numbers::pi_v<float> / 2048;
			panel.radar() = RADAR_ON | (mode & walls ? RADAR_WALLS : 0u) | (mode & marks ? RADAR_MARKS : 0u);
			panel.east() = std::lround(x);
			panel.north() = -std::lround(z);
			panel.height() = std::lround(y);
			panel.facing() = turned;
			const View view = {x, y, z, std::sin(angle), std::cos(angle)};
			if (mode & marks)
				ReadMarks(m, e, radar, view, mode, f);
			if (mode & walls)
			{
				panel.roomsShown() = PartsShown(m, e);
				ReadDoors(m, e, view, f);
			}
		}

		bool ReadPlay(const Memory& m, Frame& f, const Edition& e)
		{
			SonsOfLibertyFrame panel{f};
			const u32 saved = m.Object(e.game), game = saved + e.more, player = m.Object(e.player);
			// The windows for weapons and items stop the game as well, but his gauges stay.
			constexpr u32 window = 4, no_gauges = 8, film = 0x40000000;
			if (!saved || !IsTask(m, player, "raiden.c") || (m.Read(e.paused) & ~window) || m.Read(e.loading) || m.Read(e.ending) ||
				m.Read(e.ending + 4) || ((m.Read(e.status + 8) | m.Read(e.status + 12)) & no_gauges) ||
				((m.Read(e.status) | m.Read(e.status + 4)) & film))
				return false;
			panel.health() = m.Read<s16>(game + 0xf2);
			panel.capacity() = m.Read<s16>(game + 0xf4);
			if (panel.health() < 0 || panel.capacity() <= 0 || panel.capacity() > 9999 || panel.health() > panel.capacity() || !ReadGear(m, e, game, f))
				return false;
			// A number made from the name of the area, and where its map is and how large: missions can share an area.
			const Map map = FindMap(m, e);
			panel.scene() = static_cast<s32>((m.Read(game + 0xb4) ^ map.parts >> 2 ^ m.Read<u16>(map.parts + 0x50) << 16) & 0x7fffffff);
			ReadGauges(m, e, player + LIFE, f);
			ReadRadar(m, e, game, f);
			return true;
		}

		bool ReadSonsOfLiberty(const Memory& m, Frame& f) { return ReadPlay(m, f, SONS_OF_LIBERTY_EDITION); }
		bool ReadSonsOfLibertyEurope(const Memory& m, Frame& f) { return ReadPlay(m, f, EUROPE); }
		bool ReadSubstance(const Memory& m, Frame& f) { return ReadPlay(m, f, SUBSTANCE_EDITION); }

		/// Whether the radar has clouds of gas on it, around a bomb or for another reason.
		bool ShowsGas(const Memory& m, const Edition& e, u32 mode)
		{
			constexpr int longest = 64;
			constexpr u32 bombs = 0x20000, others = 0x40000;
			const u32 sensor = FindTask(m, e, "bomb_sensor.c", HELPERS);
			u32 cloud = sensor ? m.Object(sensor + 0x44) : 0;
			for (int i = 0; i < longest && cloud; i++, cloud = m.Object(cloud + 4))
			{
				if (mode & (m.Read<u8>(cloud + 0x3c8) ? others : bombs))
					return true;
			}
			return false;
		}

		struct Box
		{
			std::string_view task;
			u32 blinking, items;
			u32 countdown, checksum;
		};

		/// The European program loads the item and weapon code with the area. Check the named task's own update
		/// function before using the US offsets. The two US programs have the same hit test, button test and
		/// countdown loop, including the field they decrement. The checksums include both loads of the
		/// status word at its European address.
		bool MatchesBox(const Memory& m, u32 task, const Box& box)
		{
			const u32 update = m.Object(task + 4);
			if (!update)
				return false;
			const bool weapon = box.items & Bit(Item::Ammunition);
			const u32 hit = update + (weapon ? 0x84 : 0x9c);
			u32 crc = Checksum(m.bytes.subspan(update, weapon ? 0x24 : 0x28));
			crc = Checksum(m.bytes.subspan(hit, 0x38), crc);
			crc = Checksum(m.bytes.subspan(hit + 0x84, 0x2c), crc);
			return Checksum(m.bytes.subspan(update + box.countdown, 24), crc) == box.checksum;
		}

		std::vector<Switch> FindSwitches(const Memory& m, const Edition& e)
		{
			std::vector<Switch> switches;
			const auto marked = [&m, &switches](u32 items, u32 address, u32 bits, u32 hidden, u32 shown) {
				const u32 value = m.Read(address) & bits;
				if (value == shown || value == hidden)
					switches.push_back({items, address, bits, hidden, shown, value == hidden});
			};
			// The game gives these their places once, when it makes them. 1200 and 1024 are to the right of its screen, which is
			// 512 wide, and still within what the GS can count to.
			constexpr u32 far_float = 0x44960000, far_right = 1024, all = 0xffffffff;
			if (const u32 player = m.Object(e.player); IsTask(m, player, "raiden.c"))
			{
				if (&e != &EUROPE || m.Text(player + LIFE, "LIFE"))
					marked(Bit(Item::Health), player + LIFE + 0x20, 0xffff, far_right, 16);
				if (&e != &EUROPE || m.Text(player + GRIP, "GRIP Lv1") || m.Text(player + GRIP, "GRIP Lv2") || m.Text(player + GRIP, "GRIP Lv3"))
					marked(Bit(Item::Health), player + GRIP + 0x20, 0xffff, far_right, 16);
			}
			if (const u32 radar = FindTask(m, e, "radar.c"))
			{
				// The page does not have the gas that he can smell with a sensor, so the game's radar stays while that shows.
				const u32 map = Bit(Item::Map) | (ShowsGas(m, e, m.Read(radar + 0x720)) ? Bit(Item::Other) : 0);
				// Its window has the word for the phase, the bars and the noise on it. Walls and fields of view come from a program
				// of the VU, within a rectangle of the screen that goes with them each frame. From column 1 to column 0 it is empty.
				if (const u32 window = m.Object(radar + 0x6f0))
					marked(map, window + 0x48, all, far_float, 0x43bc0000);
				marked(map, radar + 0x650, all, 1, 496 << 16 | 376);
				// Each mark has a picture of its own, and so has the ring for a sound: a list of points for the GS, for every other
				// frame. With the register XYZ3 (0xd) in place of XYZ2 (5) it takes them and draws nothing.
				const auto picture = [&](u32 object, u32 hidden, u32 shown) {
					for (const u32 frame : {0x34, 0x38})
					{
						if (const u32 packet = object ? m.Object(object + frame) : 0)
							marked(map, packet + 0x38, all, hidden, shown);
					}
				};
				picture(m.Object(radar + 0x704), 0xd1, 0x51);
				u32 mark = m.Object(e.marks);
				for (int i = 0; i < MOST_MARKS && mark; i++, mark = m.Object(mark))
					picture(m.Object(mark + 0x24), 0x0fddddd1, 0x0f5555d1);
			}
			// For half a second after a change the box for the weapon or the item blinks: a number counts down, and while its third
			// bit is set, or the game would set it now, there is no box. Kept at 7 it stays away, and without the panel it is
			// back by itself. The windows to choose in do not go by it. The game has two kinds of each, by the player's options.
			constexpr u32 item = Bit(Item::Weapon), weapon = item | Bit(Item::Ammunition);
			constexpr Box boxes[] = {{"wp_chng2.c", 0x1b8, weapon, 0x2f4, 0xd3444965}, {"it_chng2.c", 0x258, item, 0x30c, 0x84b543c4},
				{"wp_chng1.c", 0xcc, weapon, 0x2e8, 0xfb286d0b}, {"it_chng1.c", 0x118, item, 0x300, 0xd53910c3}};
			const size_t before_boxes = switches.size();
			u32 buttons = 0, verified = 0;
			bool duplicate = false;
			for (const Box& box : boxes)
			{
				if (const u32 task = FindTask(m, e, box.task, DISPLAY, &duplicate))
				{
					const u32 input = m.Object(task + 0x30);
					if (&e == &EUROPE)
					{
						const u32 kind = box.items == weapon ? Bit(Item::Ammunition) : item;
						if (!input || (buttons && input != buttons) || (verified & kind) || !MatchesBox(m, task, box))
						{
							switches.resize(before_boxes);
							return switches;
						}
						verified |= kind;
					}
					switches.push_back({.items = box.items, .address = task + box.blinking, .bits = 7, .hidden = 7, .shown = 0});
					buttons = input;
				}
			}
			// Both windows use the same hit flag. Leave it and both windows alone unless the pair agrees.
			if (&e == &EUROPE && (duplicate || verified != weapon))
			{
				switches.resize(before_boxes);
				return switches;
			}
			// From a hit on the game shows both boxes whatever that number is, until he presses one of their buttons: one that he
			// was holding already opens no window then. While he holds neither, the bit for that does nothing else, so it can go.
			// It must not come back, because he could be holding one by then.
			constexpr u16 for_either_box = 3;
			if (buttons && !(m.Read<u16>(buttons + 2) & for_either_box))
				switches.push_back({.items = Bit(Item::Weapon), .address = e.status + 8, .bits = 0x1000000, .hidden = 0, .shown = 0});
			return switches;
		}

		std::vector<Switch> SonsOfLibertySwitches(const Memory& m) { return FindSwitches(m, SONS_OF_LIBERTY_EDITION); }
		std::vector<Switch> SonsOfLibertyEuropeSwitches(const Memory& m) { return FindSwitches(m, EUROPE); }
		std::vector<Switch> SubstanceSwitches(const Memory& m) { return FindSwitches(m, SUBSTANCE_EDITION); }

		/// A piece of a wall, as the page gets it: both ends from above, where it begins and how high it is, and the part of the
		/// map it belongs to.
		struct Wall
		{
			std::array<float, 8> numbers; // x, z, height of the lower and the upper edge at one end, and the same at the other
			float part;
		};

		/// All walls of the map. It is made of parts, a part of cubes, a cube of chains of up to a dozen points.
		template <const Edition& e>
		bool GatherWalls(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const Map map = FindMap(m, e);
			constexpr size_t most = 16384;
			constexpr u32 not_drawn = 0x800;
			std::vector<Wall> walls;
			for (u32 part = 0; part < map.count; part++)
			{
				const u32 at = map.parts + part * PART_SIZE, cubes = m.Object(at + 0x54);
				for (u32 cube = cubes; cube && cube < cubes + m.Read<u16>(at + 0x50) * 0x34; cube += 0x34)
				{
					const std::array<s32, 3> origin = {m.Read<s32>(cube), m.Read<s32>(cube + 4), m.Read<s32>(cube + 8)}; // x, z, y
					const u32 chains = m.Object(cube + 0x20);
					for (u32 chain = chains; chain && chain < chains + m.Read<u16>(cube + 0x14) * 0x20; chain += 0x20)
					{
						const u32 points = m.Object(chain + 0x10), header = m.Object(chain + 0x1c), room = m.Read(chain + 0x18) * 2;
						const u32 count = header ? m.Read(header) : 0;
						if ((m.Read(chain + 0x14) & not_drawn) || !points || count > room || room > 256)
							continue;
						const auto end = [&](u32 i, float* to) {
							const u32 from = points + i * 8;
							to[0] = m.Read<s16>(from) + origin[0];
							to[1] = m.Read<s16>(from + 4) + origin[1];
							to[2] = m.Read<s16>(from + 2) + origin[2];
							to[3] = to[2] + m.Read<s16>(from + 6);
						};
						for (u32 i = 1; i < count && walls.size() < most; i++)
						{
							Wall& wall = walls.emplace_back();
							end(i - 1, &wall.numbers[0]);
							end(i, &wall.numbers[4]);
							wall.part = part;
						}
					}
				}
			}
			if (walls.empty())
				return false;
			data.resize(walls.size() * sizeof(Wall));
			std::memcpy(data.data(), walls.data(), data.size());
			return true;
		}

		bool DrawWalls(Bytes data, const Publish& publish)
		{
			std::vector<Wall> walls(data.size() / sizeof(Wall));
			std::memcpy(walls.data(), data.data(), walls.size() * sizeof(Wall));
			return PublishNumbers(publish, "walls", walls);
		}

		/// Pictures out of one of the game's packs, side by side in one of ours. The game finds them by numbers made from their
		/// names. 0 leaves a cell free.
		struct Sheet
		{
			const char* name;
			u32 pack;
			std::span<const u32> pictures;
			int columns, width, height; // the size of a cell
		};

		/// The weapons, and from FIRST_ITEM on the items.
		constexpr u32 GEAR_PICTURES[] = {
			0, 0x0d5c59, 0x045e2e, 0x015e24, 0xfb5e19, 0x765e20, 0xfd94fc, 0xc297a8, 0xcd8f9f, 0x665de4, 0x60c1dc, //
			0x4297aa, 0x445de9, 0x565df8, 0x275de5, 0x075ddd, 0xbb5e0b, 0xd95df5, 0x3ece56, 0x469624, 0x445de9, 0x965e35, //
			0x069765, 0xcd4756, 0xf5c5d6, 0x565df8, 0xa691ef, // SOCOM, AKS-74U and USP with a suppressor, and the blade's two edges
			0, 0x6ca7fe, 0xa0bf95, 0x1d946c, 0xc497aa, 0x1d946c, 0xe59194, 0xc15ddf, 0xc15e23, 0x585e0d, 0x258f25, //
			0x268f25, 0x805e10, 0x805e28, 0xa0bf95, 0xa1a46e, 0x7bbf37, 0x00c495, 0xf85ddb, 0xaa5e24, 0x205dfa, 0xa1a46e, //
			0x7cbf37, 0x7dbf37, 0x80bf37, 0xa75ddd, 0x7ebf37, 0x7fbf37, 0, 0xf35dc2, 0x83bdbe, 0xa1a46e, 0x585de1, //
			0x7b5de9, 0x785e0d, 0x938dc3, 0x46997c, 0x45997c, 0x45997c, 0x45997c, 0x45997c, //
			0xe69194, // the uniform with something in it
		};
		static_assert(std::size(GEAR_PICTURES) == FIRST_ITEM + ITEM_COUNT + 1);
		constexpr u32 NOISE_PICTURES[] = {0xce0182, 0xce0183, 0xce0184};
		constexpr Sheet GEAR = {"gear", 0x899c71, GEAR_PICTURES, 8, 100, 48};
		constexpr Sheet NOISE = {"noise", 0x715d80, NOISE_PICTURES, 3, 120, 104};

		/// Where a picture is in its pack, as the game tells the GS.
		struct Cell
		{
			u32 x, y, width, height;
			u64 texture; // a TEX0 of the GS

			u32 Bits(u32 first, u32 count) const { return static_cast<u32>(texture >> first) & ((1u << count) - 1); }
		};

		constexpr u32 PACK_BASE = 0x2000 * 256; // where the game puts any pack in GS memory

		template <const Edition& e, const Sheet& sheet>
		bool GatherSheet(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			u32 pack = 0;
			for (u32 i = 0; i < std::min(m.Read(e.packs), 128u) && !pack; i++)
			{
				const u32 one = m.Object(e.first_pack + i * 4);
				if (one && m.Read(one + 0x328) == sheet.pack)
					pack = one;
			}
			const u32 header = pack ? m.Object(pack + 0x334) : 0, records = pack ? m.Object(pack + 0x338) : 0;
			const u32 image = pack ? m.Object(pack + 0x33c) : 0, size = pack ? m.Read(pack + 0x348) : 0;
			constexpr u32 most = 0x100000, record_size = 0xa0;
			if (!header || !records || !image || size > most || image > memory.size() || memory.size() - image < size)
				return false;
			const u32 count = std::min(m.Read(header + 0x10), 256u);
			std::vector<Cell> cells(sheet.pictures.size());
			for (size_t i = 0; i < cells.size(); i++)
			{
				u32 record = records;
				while (sheet.pictures[i] && record < records + count * record_size && m.Read(record + 0x10) != sheet.pictures[i])
					record += record_size;
				if (!sheet.pictures[i] || record == records + count * record_size)
					continue;
				Cell& cell = cells[i];
				cell.texture = m.Read<u64>(record + 0x50);
				const float across = static_cast<float>(1 << cell.Bits(26, 4)), along = static_cast<float>(1 << cell.Bits(30, 4));
				// The game's corners are in the middle of a pixel.
				const std::array at = {m.Read<float>(record) * across - .5f, m.Read<float>(record + 4) * along - .5f,
					m.Read<float>(record + 8) * across + 1, m.Read<float>(record + 12) * along + 1};
				if (!std::all_of(at.begin(), at.end(), [](float v) { return v > -.5f && v < 1024.5f; }))
					return false;
				cell.x = std::lround(at[0]);
				cell.y = std::lround(at[1]);
				cell.width = std::lround(at[2]);
				cell.height = std::lround(at[3]);
			}
			data.resize(cells.size() * sizeof(Cell) + size);
			std::memcpy(data.data(), cells.data(), cells.size() * sizeof(Cell));
			std::memcpy(data.data() + cells.size() * sizeof(Cell), memory.data() + image, size);
			return true;
		}

		template <const Sheet& sheet>
		bool DrawSheet(Bytes data, const Publish& publish)
		{
			std::vector<Cell> cells(sheet.pictures.size());
			std::memcpy(cells.data(), data.data(), cells.size() * sizeof(Cell));
			const Bytes image = data.subspan(cells.size() * sizeof(Cell));

			// The game sends a pack as a picture of 32 bits, one page (64 by 32 pixels) wide. This is where in the pack each such
			// pixel of a page of GS memory comes from.
			constexpr int page_width = 64, page_height = 32;
			std::array<u32, page_width * page_height> sent;
			for (int i = 0; i < page_width * page_height; i++)
				sent[Position(i % page_width, i / page_width, page_width, 32)] = i;
			bool inside = true;
			const auto byte = [&](u64 address) -> u8 {
				const u64 at = address - PACK_BASE;
				const u64 from = (at / 4 / sent.size() * sent.size() + sent[at / 4 % sent.size()]) * 4 + at % 4;
				inside &= address >= PACK_BASE && from < image.size();
				return inside ? image[from] : 0;
			};

			const int width = sheet.columns * sheet.width, rows = (static_cast<int>(cells.size()) + sheet.columns - 1) / sheet.columns;
			std::vector<u32> pixels(width * rows * sheet.height);
			for (size_t i = 0; i < cells.size(); i++)
			{
				const Cell& cell = cells[i];
				if (!cell.width)
					continue;
				const u32 format = cell.Bits(20, 6);
				constexpr u32 by_8 = 0x13, by_4 = 0x14; // bits to a pixel
				if ((format != by_8 && format != by_4) || cell.width > static_cast<u32>(sheet.width) || cell.height > static_cast<u32>(sheet.height))
					return false;
				const int depth = format == by_8 ? 8 : 4;
				std::array<u32, 256> colours;
				for (int k = 0; k < 1 << depth; k++)
				{
					// A palette is 16 pixels wide, and its second and its third 8 colours of every 32 are swapped.
					const int entry = static_cast<int>(cell.Bits(56, 5)) * 16 + k;
					const int at = Position((entry & 7) + ((entry & 16) >> 1), (entry >> 5) * 2 + ((entry >> 3) & 1), page_width, 32);
					const u64 from = cell.Bits(37, 14) * u64(256) + at * 4;
					colours[k] = std::min(255, byte(from + 3) * 2) << 24 | byte(from) << 16 | byte(from + 1) << 8 | byte(from + 2);
				}
				const int left = static_cast<int>(i) % sheet.columns * sheet.width + (sheet.width - cell.width) / 2;
				const int top = static_cast<int>(i) / sheet.columns * sheet.height + (sheet.height - cell.height) / 2;
				for (u32 y = 0; y < cell.height; y++)
				{
					for (u32 x = 0; x < cell.width; x++)
					{
						const u64 at = Position(cell.x + x, cell.y + y, cell.Bits(14, 6) * page_width, depth);
						const u8 indices = byte(cell.Bits(0, 14) * u64(256) + at * depth / 8);
						pixels[(top + y) * width + left + x] = colours[depth == 8 ? indices : indices >> 4 * (at & 1) & 15];
					}
				}
			}
			return inside && publish(sheet.name, width, rows * sheet.height, -1, pixels);
		}

		constexpr int LETTERS_WIDTH = 384, LETTERS_STRIDE = 512;
		template <const Edition& e>
		constexpr Drawing WALLS = {GatherWalls<e>, DrawWalls};
		template <const Edition& e, const Sheet& sheet>
		constexpr Drawing SHEET = {GatherSheet<e, sheet>, DrawSheet<sheet>};
		// The game's lettering has a place of its own in GS memory, beside the pictures that it draws into.
		template <const Edition& e>
		constexpr Texture TEXTURES[] = {
			{"walls", 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &WALLS<e>},
			{"type", LETTERS_WIDTH, 64, 4, Layout::HighHalf, 0x300000, e.palette, 0x282613e2, 0x436177e4, LETTERS_STRIDE},
			{"gear", 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &SHEET<e, GEAR>},
			{"noise", 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &SHEET<e, NOISE>},
		};
	} // namespace

	constexpr Panel SonsOfLibertyPanel = {.read = ReadSonsOfLiberty, .memory = TEXTURES<SONS_OF_LIBERTY_EDITION>, .switches = SonsOfLibertySwitches};
	constexpr Panel SonsOfLibertyEuropePanel = {
		.read = ReadSonsOfLibertyEurope, .memory = TEXTURES<EUROPE>, .switches = SonsOfLibertyEuropeSwitches};
	constexpr Panel SubstancePanel = {.read = ReadSubstance, .memory = TEXTURES<SUBSTANCE_EDITION>, .switches = SubstanceSwitches};
} // namespace GamePanels

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Spider-Man 3, the US and European discs.

#include "GamePanels/MarkerFrame.h"
#include "GamePanels/SpiderMan3Frame.h"
#include "panels/SpiderMan3/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <numbers>

namespace GamePanels
{
	namespace
	{
		/// The game's classes, by the address of their tables of functions, which is the first word of every object.
		enum class Class : u32
		{
			FlowSystem = 0x51ab30,
			CameraSystem = 0x51b930,
			Entity = 0x51d7c0,
			CombatInfo = 0x5255f0,
			EntityInstance = 0x527220,
			PositionInfo = 0x529340,
			MapSystem = 0x52acf0,
			TaskSystem = 0x52c620,
			UpgradeSystem = 0x52c9a0,
			AdrenalineInfo = 0x52d1c0,
			MappedEntity = 0x52f440,
			MapStyle = 0x52f540,
			MapLook = 0x52f660,
			Mission = 0x52fa30,
			Task = 0x531c20,
			PlayerSystem = 0x533850,
			PlayerInfo = 0x5342c0,
			TileSystem = 0x53ea40,
			TileBuilding = 0x53ec70,
			TileChunk = 0x53f000,
			TileShape = 0x53f400,
			TileBuildings = 0x53f850,
			MovieSystem = 0x540760,
			LoadingSystem = 0x5409b0,
			TextureInfo = 0x541520,
			GuiInfo = 0x549000,
			GuiMenu = 0x549060,
			GuiText = 0x54a230,
			GuiPicture = 0x54a290,
			LocalizedText = 0x54e270,
			Texture = 0x555870,
		};

		/// The object the pointer at this address leads to, or 0 when it is not one of this class.
		u32 Object(const Memory& m, u32 pointer, Class wanted)
		{
			const u32 object = m.Object(pointer);
			return object && m.Read(object) == static_cast<u32>(wanted) ? object : 0;
		}

		/// The game's systems have a number each.
		enum class System : u32
		{
			Camera = 5,
			Flow = 9,
			Map = 36,
			Tasks = 44,
			Upgrades = 46,
			Player = 53,
			Loading = 56,
			Movie = 58,
			Tiles = 66,
		};

		u32 FindSystem(const Memory& m, System number, Class wanted)
		{
			// The program has a pointer to one of the systems, and each system has the table of all of them.
			const u32 any = m.Object(0x7c3a88);
			const u32 table = any ? m.Object(any + 0x14) : 0;
			return table ? Object(m, table + static_cast<u32>(number) * 4, wanted) : 0;
		}

		/// One of the game's lists of pointers. Empty when there is none, or when it is longer than it can be.
		struct List
		{
			List(const Memory& m, u32 pointer, u32 most)
			{
				const u32 list = m.Object(pointer);
				if (!list || m.Read(list + 8) > most)
					return;
				items = m.Object(list + 0x10);
				count = items ? m.Read(list + 8) : 0;
			}

			u32 At(u32 index) const { return items + index * 4; }

			u32 items = 0, count = 0;
		};

		u32 FindPlayer(const Memory& m)
		{
			const u32 players = FindSystem(m, System::Player, Class::PlayerSystem);
			return players ? Object(m, players + 0x30, Class::Entity) : 0;
		}

		/// The game's own gauges, which are the first of the player's menus.
		u32 FindGauges(const Memory& m, u32 player)
		{
			const u32 gui = player ? Object(m, player + 0x64, Class::GuiInfo) : 0;
			const List menus(m, gui ? gui + 0xc : 0, 64);
			return menus.count ? Object(m, menus.At(0), Class::GuiMenu) : 0;
		}

		struct Vector
		{
			float x, y, z;
		};

		Vector ReadVector(const Memory& m, u32 at) { return {m.Read<float>(at), m.Read<float>(at + 4), m.Read<float>(at + 8)}; }

		bool Within(float value, float low, float high) { return value >= low && value <= high; }

		/// Metres. North is +x and west is +y in the city, which has its middle here. This is also the middle of its picture.
		constexpr float MIDDLE_X = 6131, MIDDLE_Y = 2420;

		/// The place of an entity, in decimetres east and north of the city's middle.
		float EastOf(const Vector& at) { return (MIDDLE_Y - at.y) * 10; }
		float NorthOf(const Vector& at) { return (at.x - MIDDLE_X) * 10; }

		/// Where an entity's position is kept, or 0.
		u32 PositionOf(const Memory& m, u32 entity) { return entity ? Object(m, entity + 0x18, Class::PositionInfo) : 0; }

		// ---- The markers ----

		constexpr u32 STYLES = 62;

		/// The styles of the game's markers that differ in their icon, by their place in its list. The others share the icon
		/// of one of these: 2, 4 and 16 have that of 11, for instance.
		constexpr u8 ICON_STYLES[] = {0, 1, 5, 6, 10, 11, 12, 14, 15, 19, 25, 28, 33, 49, 51, 57, 60};

		/// The list of styles, or an empty one when it is not as long as it always is.
		List Styles(const Memory& m, u32 map)
		{
			const List styles(m, map + 0x5c, STYLES);
			return styles.count == STYLES ? styles : List(m, 0, 0);
		}

		/// Fills in the markers of the game's own small map, the ones that wait on its rim first and then the nearest first.
		void ReadMarkers(const Memory& m, u32 map, u32 player, const Vector& at, const Vector& eye, Frame& f)
		{
			SpiderMan3Frame panel{f};
			struct Mark
			{
				float order;
				s32 place, look, distance;
			};
			std::array<Mark, WAYMARK_COUNT> marks;
			u32 used = 0;
			const List styles = Styles(m, map), all(m, map + 0x60, 512);
			for (u32 i = 0; i < all.count; i++)
			{
				const u32 mapped = Object(m, all.At(i), Class::MappedEntity);
				if (!mapped || !m.Read<u8>(mapped + 0x14)) // whether it shows on the small map now
					continue;
				const u32 style = Object(m, mapped + 0xc, Class::MapStyle), instance = Object(m, mapped + 0x10, Class::EntityInstance);
				const u32 entity = instance ? Object(m, instance + 0x10, Class::Entity) : 0, position = PositionOf(m, entity);
				if (!style || !position || entity == player)
					continue;
				// The names of the districts are markers too, without an icon.
				const u32 icon = m.Read(style + 0x48);
				const auto same = std::find_if(std::begin(ICON_STYLES), std::end(ICON_STYLES), [&](u8 number) {
					const u32 other = styles.count ? Object(m, styles.At(number), Class::MapStyle) : 0;
					return other && m.Read(other + 0x48) == icon;
				});
				const Vector to = ReadVector(m, position + 0xc);
				if (same == std::end(ICON_STYLES) || !Within(EastOf(to), -32767, 32767) || !Within(NorthOf(to), -32767, 32767) ||
					!Within(to.z, -32767, 32767))
					continue;

				const bool near = !m.Read<u8>(style + 0x30);
				u32 look = near ? MARKER_NEAR : 0;
				for (u32 part = 0; part < 3; part++)
				{
					const float value = m.Read<float>(style + 0x10 + part * 4);
					look |= Within(value, 0, 1) ? static_cast<u32>(std::lround(value * 255)) << (24 - part * 8) : 0;
				}
				const Mark mark = {std::hypot(to.x - at.x, to.y - at.y) + (near ? 100000.0f : 0.0f), Point(EastOf(to), NorthOf(to)),
					static_cast<s32>(look | *same), static_cast<s32>(std::lround(std::hypot(to.x - eye.x, to.y - eye.y, to.z - eye.z)))};
				u32 place = used;
				while (place && marks[place - 1].order > mark.order)
					place--;
				if (place == WAYMARK_COUNT)
					continue;
				used = std::min(used + 1, WAYMARK_COUNT);
				std::move_backward(marks.begin() + place, marks.begin() + used - 1, marks.begin() + used);
				marks[place] = mark;
			}
			for (u32 i = 0; i < used; i++)
			{
				MarkerFrame{f}.place(i) = marks[i].place;
				MarkerFrame{f}.look(i) = marks[i].look;
				panel.distance(i) = marks[i].distance;
			}
			panel.nearby() = used;
		}

		// ---- The mission ----

		/// Fills in what the player has to do now, as the page of the pause menu about the mission has it.
		void ReadGoal(const Memory& m, Frame& f)
		{
			SpiderMan3Frame panel{f};
			const u32 tasks = FindSystem(m, System::Tasks, Class::TaskSystem);
			if (!tasks)
				return;
			// A mission can be a part of another one. The page is about the one farthest down.
			u32 mission = 0;
			const List running(m, tasks + 0x2c, 256);
			for (u32 i = 0; i < running.count; i++)
			{
				const u32 other = Object(m, running.At(i), Class::Mission);
				if (other && m.Read(other + 0x58) != m.Read(tasks + 0x48) &&
					(!mission || m.Read<s32>(mission + 0x4c) < m.Read<s32>(other + 0x4c)))
					mission = other;
			}
			const List goals(m, mission ? mission + 0x40 : 0, 256);
			for (u32 i = 0; i < goals.count; i++)
			{
				const u32 task = Object(m, goals.At(i), Class::Task);
				const u32 name = task ? Object(m, task + 0x38, Class::LocalizedText) : 0, text = name ? m.Object(name + 0x14) : 0;
				if (!text || m.Read(task + 0x10) != 1) // 0 is still to come and 2 is done
					continue;
				for (u32 at = 0; at < WAYMARK_TEXT_SIZE * 4; at++)
				{
					const u8 letter = m.Read<u8>(text + at);
					if (!letter)
						break;
					panel.goal()[at / 4] |= (letter >= ' ' && letter <= '~' ? letter : ' ') << (at % 4 * 8);
				}
				return;
			}
		}

		// ---- One reading ----

		bool ReadSpiderMan3(const Memory& m, Frame& f)
		{
			SpiderMan3Frame panel{f};
			const u32 player = FindPlayer(m);
			const u32 map = FindSystem(m, System::Map, Class::MapSystem), flow = FindSystem(m, System::Flow, Class::FlowSystem);
			const u32 movie = FindSystem(m, System::Movie, Class::MovieSystem);
			const u32 loading = FindSystem(m, System::Loading, Class::LoadingSystem);
			const u32 upgrades = FindSystem(m, System::Upgrades, Class::UpgradeSystem);
			if (!player || !map || !flow || !movie || !loading || !upgrades)
				return false;

			// The game's own gauges are there, and not hidden, as they are in films.
			const u32 gauges = FindGauges(m, player);
			if (!gauges || (m.Read(gauges + 0xc) & 9) != 1)
				return false;
			// The small map and the markers are off in the menus and in scenes, how often the game is paused, and whether a
			// film or a loading screen is up.
			if (!m.Read<u8>(map + 0x29) || !m.Read<u8>(map + 0x2b) || m.Read(flow + 0x34) || m.Read<u8>(movie + 0x30) ||
				m.Read<u8>(loading + 0x8c))
				return false;
			// In the black suit the game has other gauges, which are not known here.
			const u32 info = Object(m, player + 0x24, Class::PlayerInfo);
			if (!info || m.Read<u8>(info + 0xe8))
				return false;

			// How long the bar of health is, of the longest it can become, which is twice as long as at the start. Then how
			// much of the bar is left, and up to where that comes back by itself.
			const u32 combat = Object(m, player + 0x48, Class::CombatInfo);
			const float length = combat ? m.Read<float>(combat + 0x14) : 0;
			const float health = combat ? m.Read<float>(combat + 0x18) : 0, healing = combat ? m.Read<float>(combat + 0x1c) : 0;
			const u32 power = Object(m, player + 0x6c, Class::AdrenalineInfo);
			const float adrenaline = power ? m.Read<float>(power + 0xc) / m.Read<float>(power + 0x10) : -1;
			if (!Within(length, 0.01f, 1.01f) || !Within(health, 0, 1.01f) || !Within(healing, 0, 1.01f) || !Within(adrenaline, 0, 1.01f))
				return false;
			panel.capacity() = std::lround(length * 1000);
			panel.health() = std::lround(health * 1000);
			panel.healing() = std::lround(healing * 1000);
			panel.adrenaline() = std::lround(adrenaline * 1000);

			// The player's points are among the numbers kept with him. The upgrades have the key of each.
			float points = -1, experience = -1, next = -1;
			const List numbers(m, player + 0x7c, 1024);
			for (u32 i = 0; i < numbers.count; i++)
			{
				const u32 number = m.Object(numbers.At(i));
				const u32 key = number ? m.Read(number + 0xc) : 0;
				if (key && key == m.Read(upgrades + 0x2c))
					points = m.Read<float>(number + 0x10);
				if (key && key == m.Read(upgrades + 0x30))
					experience = m.Read<float>(number + 0x10);
				if (key && key == m.Read(upgrades + 0x34))
					next = m.Read<float>(number + 0x10);
			}
			if (!Within(points, 0, 99999) || !Within(experience, 0, 1e9f) || !Within(next, 1, 1e9f))
				return false;
			panel.heroPoints() = std::lround(points);
			panel.progress() = std::lround(std::min(experience / next, 1.0f) * 1000);

			// The camera, of which there are two.
			const u32 cameras = FindSystem(m, System::Camera, Class::CameraSystem);
			const u32 camera = cameras ? Object(m, cameras + (m.Read<u8>(cameras + 0x19) ? 0x48 : 0x1c), Class::Entity) : 0;
			const u32 position = PositionOf(m, player), view = PositionOf(m, camera);
			if (!position || !view)
				return false;
			const Vector at = ReadVector(m, position + 0xc), eye = ReadVector(m, view + 0xc);
			for (const Vector& v : {at, eye})
			{
				if (!Within(v.x, -30000, 30000) || !Within(v.y, -30000, 30000) || !Within(v.z, -30000, 30000))
					return false;
			}
			// The small map has at its top what the camera looks at. The game goes by what is to the right of the picture, which is
			// level even when the camera looks straight down.
			const Vector right = ReadVector(m, view + 0x18), looks = {-right.y, right.x, 0};
			panel.turned() = TurnToward(-looks.y, looks.x);
			// On a wall he looks up or down it, and then the camera's direction has to do.
			Vector ahead = ReadVector(m, position + 0x24);
			if (!(std::hypot(ahead.x, ahead.y) > 0.2f))
				ahead = looks;
			const float facing = std::atan2(-ahead.y, ahead.x) * 180 / std::numbers::pi_v<float>;
			if (!Within(facing, -180, 180))
				return false;
			panel.east() = std::lround(EastOf(at));
			panel.north() = std::lround(NorthOf(at));
			panel.facing() = std::lround(facing);
			panel.indoors() = !m.Read<u8>(map + 0x28);
			ReadMarkers(m, map, player, at, eye, f);
			ReadGoal(m, f);
			return true;
		}

		// ---- The game's own display ----

		// The gauges have this many parts, and these are the ones of what the panel draws, the first part lowest. The others
		// are the combo counter with what it says, an effect, and the timer of the black suit.
		constexpr u32 PARTS = 53;
		constexpr u64 DRAWN_PARTS = 0xd9e1ffffffd7f;

		/// Every part has flags, of which the lowest says whether it is drawn. The small map has no such flag but a place on
		/// the screen, which can be beside it.
		std::vector<Switch> SpiderMan3Switches(const Memory& m)
		{
			// The menu, each of its parts and the look of the map have a number that stands for their name.
			constexpr u32 NAME = 8;
			std::vector<Switch> switches;
			switches.reserve(PARTS);
			const u32 gauges = FindGauges(m, FindPlayer(m));
			const List parts(m, gauges + 0x14, PARTS);
			const bool found = gauges && m.Read(gauges + NAME) == 0x5b99a683 && parts.count == PARTS;
			for (u32 i = 0; found && i < PARTS; i++)
			{
				if (!(DRAWN_PARTS >> i & 1))
					continue;
				const u32 part = m.Object(parts.At(i));
				const Class kind = static_cast<Class>(part ? m.Read(part) : 0);
				// Two other flags change while the menu comes in and goes.
				if ((kind != Class::GuiPicture && kind != Class::GuiText) || m.Read(part + 0x3c) != gauges || m.Read(part + 0xc) & ~0x2041u)
					continue;
				switches.push_back({
					.items = Bit(Item::Health) | Bit(Item::Adrenaline) | Bit(Item::HeroPoints),
					.address = part + 0xc,
					.bits = 1,
					.hidden = 0,
					.shown = 1,
					.proof = part + NAME,
				});
			}

			constexpr float ON_SCREEN = 500, BESIDE_IT = 5000;
			const u32 map = FindSystem(m, System::Map, Class::MapSystem), look = map ? Object(m, map + 0x38, Class::MapLook) : 0;
			if (!look || m.Read(look + NAME) != 0x5d6d6cc6)
				return switches;
			const Vector place = ReadVector(m, look + 0xa8);
			if ((place.x == ON_SCREEN || place.x == BESIDE_IT) && place.y == 90 && place.z == 90)
			{
				switches.push_back({Bit(Item::Map), look + 0xa8, ~0u, std::bit_cast<u32>(BESIDE_IT), std::bit_cast<u32>(ON_SCREEN),
					place.x == BESIDE_IT});
			}
			return switches;
		}

		// ---- The map ----

		// The game draws its small map from the city's houses, each as a block with a flat roof, and so does this.

		/// The roof of a house, or a part of one: four corners around a place, before they are turned, in metres.
		struct Roof
		{
			float x, y, top, turn;
			std::array<float, 4> along, across;
		};

		constexpr float RADIANS = 2 * std::numbers::pi_v<float> / 65536;

		constexpr size_t MOST_ROOFS = 20000; // the city has 8,192

		/// Copies the roofs of one chunk of the city. False when it does not hold together.
		bool GatherChunk(const Memory& m, u32 chunk, std::vector<Roof>& roofs)
		{
			const u32 column = m.Read(chunk + 0xc), row = m.Read(chunk + 0x10), count = m.Read(chunk + 0x14);
			const u32 list = m.Object(chunk + 0x18), tiles = list ? m.Object(list + 0x10) : 0;
			const List pieces(m, chunk + 0x1c, 4096);
			if (column >= 64 || row >= 64 || count > 4096 || !tiles)
				return false;
			// The chunks are 300 metres long and wide, and every second column is half a chunk farther west.
			const float x = 300.0f * column - 16, y = 300.0f * row + (column & 1 ? 150 : 0) - 16;
			const auto placed = [&](u32 numbers) { // from three of 16 bits
				return Vector{x + m.Read<u16>(numbers) / 128.0f, y + m.Read<u16>(numbers + 2) / 128.0f, m.Read<u16>(numbers + 4) / 64.0f - 100};
			};
			const auto turned = [&](u32 number) { return m.Read<u16>(number) * RADIANS - std::numbers::pi_v<float>; };
			const auto house = [&](const Vector& at, float turn, u32 sizes) {
				const float w = m.Read<u8>(sizes) * 2.5f, h = m.Read<u8>(sizes + 1) * 5.0f, d = m.Read<u8>(sizes + 2) * 2.5f;
				roofs.push_back({at.x, at.y, at.z + h, turn, {-w, w, w, -w}, {-d, -d, d, d}});
			};
			for (u32 i = 0; i < count && roofs.size() <= MOST_ROOFS; i++)
			{
				const u32 tile = tiles + i * 12, number = m.Read<u16>(tile);
				const u32 piece = number < pieces.count ? m.Object(pieces.At(number)) : 0;
				switch (static_cast<Class>(piece ? m.Read(piece) : 0))
				{
					case Class::TileBuilding:
						house(placed(tile + 6), turned(tile + 4), piece + 0xd);
						break;
					case Class::TileBuildings:
					{
						const u32 houses = m.Object(piece + 0x10), size = m.Read(piece + 0x18);
						if (!houses || size > 1024)
							return false;
						for (u32 at = houses; at < houses + size * 20; at += 20)
							house(placed(at + 2), turned(at), at + 0xd);
						break;
					}
					case Class::TileShape:
					{
						// A few buildings have a shape of their own, made of strips of triangles.
						const Vector low = ReadVector(m, piece + 0x18), high = ReadVector(m, piece + 0x24), at = placed(tile + 6);
						for (const Vector& v : {low, high})
						{
							if (!Within(v.x, -1000, 1000) || !Within(v.y, -1000, 1000) || !Within(v.z, -1000, 1000))
								return false;
						}
						u32 corner = m.Object(piece + 0x10);
						const u32 lengths = m.Object(piece + 0x30), strips = m.Read<u16>(piece + 0x34);
						if (!corner || !lengths || strips > 256)
							return false;
						const auto part = [&](u32 number, float from, float to) { return from + m.Read<u16>(number) / 65535.0f * (to - from); };
						for (u32 strip = 0; strip < strips && roofs.size() <= MOST_ROOFS; strip++)
						{
							const u32 length = m.Read<u16>(lengths + strip * 2);
							if (length < 3 || length > 1024)
								return false;
							for (u32 k = 0; k + 2 < length; k++)
							{
								Roof roof = {at.x, at.y, at.z + low.z, turned(tile + 4), {}, {}};
								for (u32 c = 0; c < 4; c++)
								{
									const u32 from = corner + (k + std::min(c, 2u)) * 6;
									roof.along[c] = part(from, low.x, high.x);
									roof.across[c] = part(from + 2, low.y, high.y);
									roof.top = std::max(roof.top, at.z + part(from + 4, low.z, high.z));
								}
								roofs.push_back(roof);
							}
							corner += length * 6;
						}
						break;
					}
					default: // a street, a park, a tree
						break;
				}
			}
			return roofs.size() <= MOST_ROOFS;
		}

		bool GatherCity(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const u32 tiles = FindSystem(m, System::Tiles, Class::TileSystem);
			// The city is 33 chunks long and 15 wide. The insides of buildings are worlds of their own, and smaller.
			constexpr u32 CHUNKS = 33 * 15;
			const List chunks(m, tiles ? tiles + 0x18 : 0, CHUNKS);
			if (chunks.count != CHUNKS)
				return false;
			std::vector<Roof> roofs;
			roofs.reserve(10000);
			for (u32 i = 0; i < CHUNKS; i++)
			{
				if (!m.Read(chunks.At(i))) // the sea
					continue;
				const u32 chunk = Object(m, chunks.At(i), Class::TileChunk);
				if (!chunk || !GatherChunk(m, chunk, roofs))
					return false;
			}
			if (roofs.empty())
				return false;
			data.resize(roofs.size() * sizeof(Roof));
			std::memcpy(data.data(), roofs.data(), data.size());
			return true;
		}

		// The picture has 2 metres to a pixel and comes in squares, in fact oblongs, of this many pixels. Each is drawn twice
		// as large first, so that the edges of the roofs come out smooth.
		constexpr int COLUMNS = 8, ROWS = 8, WIDTH = 154, HEIGHT = 394;

		/// Fills the pixels of a wide by high picture whose middles are inside a convex shape.
		void Fill(std::vector<u8>& to, int wide, int high, const std::array<float, 4>& x, const std::array<float, 4>& y, u8 shade)
		{
			const auto [top, bottom] = std::minmax_element(y.begin(), y.end());
			const int first = static_cast<int>(std::ceil(std::clamp(*top - 0.5f, 0.0f, float(high))));
			const int last = static_cast<int>(std::floor(std::clamp(*bottom - 0.5f, -1.0f, high - 1.0f)));
			for (int row = first; row <= last; row++)
			{
				float left = std::numeric_limits<float>::max(), right = std::numeric_limits<float>::lowest();
				for (int i = 0; i < 4; i++)
				{
					const int j = (i + 1) & 3;
					const float from = y[i] - (row + 0.5f), until = y[j] - (row + 0.5f);
					if ((from < 0) == (until < 0))
						continue;
					const float at = x[i] + (x[j] - x[i]) * from / (from - until);
					left = std::min(left, at);
					right = std::max(right, at);
				}
				const int start = static_cast<int>(std::ceil(std::clamp(left - 0.5f, 0.0f, float(wide))));
				const int end = static_cast<int>(std::floor(std::clamp(right - 0.5f, -1.0f, wide - 1.0f)));
				if (start <= end)
					std::fill(to.begin() + row * wide + start, to.begin() + row * wide + end + 1, shade);
			}
		}

		bool DrawCity(Bytes data, const Publish& publish)
		{
			std::vector<Roof> roofs(data.size() / sizeof(Roof));
			std::memcpy(roofs.data(), data.data(), roofs.size() * sizeof(Roof));
			std::stable_sort(roofs.begin(), roofs.end(), [](const Roof& a, const Roof& b) { return a.top < b.top; });
			// The corners become places in the picture at twice its size, where a pixel is a metre.
			for (Roof& roof : roofs)
			{
				const float s = std::sin(roof.turn), c = std::cos(roof.turn);
				for (int i = 0; i < 4; i++)
				{
					const float x = roof.x + roof.along[i] * c - roof.across[i] * s, y = roof.y + roof.along[i] * s + roof.across[i] * c;
					roof.along[i] = COLUMNS * WIDTH + MIDDLE_Y - y;
					roof.across[i] = ROWS * HEIGHT + MIDDLE_X - x;
				}
			}

			constexpr int wide = 2 * WIDTH, high = 2 * HEIGHT;
			std::vector<u8> large(wide * high);
			std::vector<u32> pixels(WIDTH * HEIGHT);
			for (int tile = 0; tile < COLUMNS * ROWS; tile++)
			{
				// 0 is the ground. The roofs are the lighter the higher they are, up to 200 metres.
				std::fill(large.begin(), large.end(), u8(0));
				for (const Roof& roof : roofs)
				{
					std::array<float, 4> x = roof.along, y = roof.across;
					for (int i = 0; i < 4; i++)
					{
						x[i] -= tile % COLUMNS * wide;
						y[i] -= tile / COLUMNS * high;
					}
					Fill(large, wide, high, x, y, static_cast<u8>(127 + 128 * std::clamp((roof.top - 10) / 190, 0.0f, 1.0f)));
				}
				for (int i = 0; i < WIDTH * HEIGHT; i++)
				{
					const u8* from = &large[i / WIDTH * 2 * wide + i % WIDTH * 2];
					u32 red = 0, green = 0, blue = 0;
					for (const u8 shade : {from[0], from[1], from[wide], from[wide + 1]})
					{
						red += shade ? shade : 53;
						green += shade ? shade : 49;
						blue += shade ? shade : 47;
					}
					pixels[i] = 0xff000000 | (red / 4) << 16 | (green / 4) << 8 | blue / 4;
				}
				if (!publish("map", WIDTH, HEIGHT, tile, pixels))
					return false;
			}
			return true;
		}

		constexpr Drawing CITY = {GatherCity, DrawCity};

		// ---- The icons ----

		/// Finds the icon of one of ICON_STYLES, whose number is in place of the address. The game loads an icon when a marker
		/// needs it.
		bool FindIcon(Bytes memory, Texture& t)
		{
			const Memory m{memory};
			const u32 map = FindSystem(m, System::Map, Class::MapSystem);
			const List styles = Styles(m, map);
			const u32 style = map && styles.count ? Object(m, styles.At(t.pixels.address), Class::MapStyle) : 0;
			const u32 info = style ? Object(m, style + 0x48, Class::TextureInfo) : 0;
			const u32 texture = info ? Object(m, info + 0x2c, Class::Texture) : 0;
			const u32 palette = texture ? Object(m, texture + 0x40, Class::Texture) : 0;
			// 64 by 64 with 16 colours.
			if (!palette || m.Read<u16>(texture + 0x58) != 64 || m.Read<u16>(texture + 0x5a) != 64 || m.Read<u8>(texture + 0x5c) != 0x14)
				return false;
			t.pixels = m.Object(texture + 0x44);
			t.palette = m.Object(palette + 0x44);
			return t.pixels.address && t.palette.address;
		}

		constexpr Texture Icon(const char* name, u32 style)
		{
			return {name, 64, 64, 4, Layout::Upload32, style, 0, 0, 0, 0, FindIcon};
		}

		constexpr Texture SPIDER_MAN_3_TEXTURES[] = {
			{"map", 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &CITY},
			Icon("icon0", 0),
			Icon("icon1", 1),
			Icon("icon5", 5),
			Icon("icon6", 6),
			Icon("icon10", 10),
			Icon("icon11", 11),
			Icon("icon12", 12),
			Icon("icon14", 14),
			Icon("icon15", 15),
			Icon("icon19", 19),
			Icon("icon25", 25),
			Icon("icon28", 28),
			Icon("icon33", 33),
			Icon("icon49", 49),
			Icon("icon51", 51),
			Icon("icon57", 57),
			Icon("icon60", 60),
		};
	} // namespace

	constexpr Panel SpiderMan3Panel = {
		.read = ReadSpiderMan3,
		.memory = SPIDER_MAN_3_TEXTURES,
		.switches = SpiderMan3Switches,
	};
} // namespace GamePanels

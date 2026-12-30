// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Sonic Unleashed, the US and European discs.

#include "panels/SonicUnleashed/Layout.h"
#include "GamePanels/ModelPicture.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <optional>
#include <string>

namespace GamePanels
{
	namespace
	{
		struct Program
		{
			u32 manager, displayer, mission, medals, textures, fills;
			u32 map, map_name, draw_map, nothing;
			u32 paused;
		};
		constexpr Program US = {0x875ed0, 0x7a63a0, 0x876ef8, 0x8922f0, 0x89b424, 0x3caab4, 0x8739a0, 0x814290, 0x4e5e40, 0x4e48b0, 0xcbefc4};
		constexpr Program EUROPE = {0x875f50, 0x7a6420, 0x876f78, 0x892370, 0x89b4a4, 0x3cab04, 0x873a20, 0x814310, 0x4e5eb0, 0x4e4920, 0};

		// ---- The game's own display ----

		/// The display, with its own name in it, behind the manager of all of the game's windows.
		constexpr u32 DISPLAY = 0x50, NAME = 0x880;

		/// Its parts are the scenes of a project: one for the gauges and the clock, and one for the medals of a temple. The scenes
		/// are the values of a tree with their names as keys, in which each name is twice. The first in order is on the screen.
		constexpr u32 PROJECTS = 0x86c, MEDALS_PROJECT = 0x854;
		constexpr u32 ROOT = 0x14, LEFT = 0, RIGHT = 4, KEY = 0xc, VALUE = 0x14, INSTANCE = 0xac, LAYER = 0xc;
		constexpr u32 MOST_NODES = 128, MOST_DEEP = 24;

		/// In the layer of a scene. The game hides a scene with 1 and draws one that has 0. It draws nothing with any other number either,
		/// and never uses one, so 2 is what the panel hides it with. It looks at this only when one of the marks is clear.
		constexpr u32 HIDE = 0x28, SHOWN = 0, HIDDEN_HERE = 2, OPACITY = 0x47, DONE = 0x7c, DONE_MARKS = 0x80001;

		/// The full parts of the gauges are drawn by the program itself. This is its branch around that, here always taken.
		template <const Program& P>
		constexpr Switch FILLS[] = {{Bit(Item::Energy), P.fills, 0xffffffff, 0x1000008c, 0x1060008c}};

		/// The round map, or nothing where there is none, with its function for drawing. The other one does nothing.
		constexpr u32 MAP_HIDDEN = 0x24, MAP_DRAW = 0x44;

		struct Part
		{
			std::string_view name;
			u32 items;
			s32 shows; // an UnleashedPart, or 0 for one that only goes along
		};

		constexpr u32 DAY = Bit(Item::Money) | Bit(Item::Energy);
		constexpr Part PARTS[] = {
			{"cp_rec_time", Bit(Item::Clock), UNLEASHED_CLOCK},
			{"cp_rank_time", Bit(Item::Rank), UNLEASHED_TARGET},
			{"cp_sonic_count", Bit(Item::Party), UNLEASHED_LIVES},
			{"mission_counter", Bit(Item::Goal), UNLEASHED_MISSION},
			{"m_ring_counter", Bit(Item::Goal), UNLEASHED_MISSION},
			{"cp_ring_counter", DAY, UNLEASHED_BOOST},
			{"cp_boost_base", DAY, 0},
			{"cp_boost_line", DAY, 0},
			{"ef_boost_cell01", DAY, 0},
			{"ef_boost_cell02", DAY, 0},
			{"ef_boost_cell03", DAY, 0},
			{"ef_boost_cell04", DAY, 0},
			{"ef_boost_cell05", DAY, 0},
			{"ef_boost_cell06", DAY, 0},
			{"vital_mp_base", Bit(Item::Energy), UNLEASHED_HEALTH},
			{"vital_mp_base_ef", Bit(Item::Energy), 0},
			{"vital_mp_base_ef02", Bit(Item::Energy), 0},
		};
		constexpr Part MEDAL_PARTS[] = {
			{"cp_smedal_count", Bit(Item::Score), UNLEASHED_MEDALS},
			{"cp_mmedal_count", Bit(Item::Score), UNLEASHED_MEDALS},
		};

		template <const Program& P>
		u32 DisplayOf(const Memory& m)
		{
			const u32 manager = m.Object(P.manager), display = manager ? m.Object(manager + DISPLAY) : 0;
			return display && m.Read(display + NAME) == P.displayer ? display : 0;
		}

		/// Calls `found(part, layer, holder)` for each part that the project has, with the address of the word that leads to the layer.
		template <typename Found>
		void Scenes(const Memory& m, u32 project, std::span<const Part> parts, const Found& found)
		{
			u32 waiting[MOST_DEEP], deep = 0, seen = 0, node = project ? m.Object(project + ROOT) : 0;
			while ((node || deep) && seen++ < MOST_NODES)
			{
				for (; node && deep < MOST_DEEP; node = m.Object(node + LEFT))
					waiting[deep++] = node;
				if (node)
					return; // no tree is as deep
				node = waiting[--deep];
				for (const Part& part : parts)
				{
					if (!m.Text(m.Read(node + KEY), part.name))
						continue;
					const u32 value = m.Object(node + VALUE), scene = value ? m.Object(value) : 0;
					const u32 instance = scene ? m.Object(scene + INSTANCE) : 0;
					if (const u32 layer = instance ? m.Object(instance + LAYER) : 0)
						found(part, layer, instance + LAYER);
				}
				node = m.Object(node + RIGHT);
			}
		}

		/// The same for all of the display. Each name counts once.
		template <typename Found>
		void AllScenes(const Memory& m, u32 display, const Found& found)
		{
			u32 done = 0;
			const auto once = [&](const Part& part, u32 layer, u32 holder) {
				const u32 bit = part.items == Bit(Item::Score) ? u32(&part - MEDAL_PARTS) + std::size(PARTS) : u32(&part - PARTS);
				if (!(done >> bit & 1))
					found(part, layer, holder);
				done |= 1u << bit;
			};
			const u32 projects = m.Object(display + PROJECTS);
			Scenes(m, projects ? m.Object(projects) : 0, PARTS, once);
			Scenes(m, m.Object(display + MEDALS_PROJECT), MEDAL_PARTS, once);
		}

		template <const Program& P>
		u32 MapOf(const Memory& m)
		{
			const u32 map = m.Object(P.map);
			return map && m.Read(map) == P.map_name ? map : 0;
		}

		template <const Program& P>
		std::vector<Switch> UnleashedSwitches(const Memory& m)
		{
			const u32 display = DisplayOf<P>(m);
			if (!display)
				return {};
			std::vector<Switch> switches = FixedSwitches(m, FILLS<P>);
			if (switches.empty())
				return {}; // not this program
			AllScenes(m, display, [&](const Part& part, u32 layer, u32 holder) {
				const u32 hide = m.Read(layer + HIDE);
				if (hide == SHOWN || hide == HIDDEN_HERE)
					switches.push_back({part.items, layer + HIDE, 0xffffffff, HIDDEN_HERE, SHOWN, hide == HIDDEN_HERE, holder,
						{{{layer + DONE, DONE_MARKS, 0}}}});
			});
			if (const u32 map = MapOf<P>(m))
			{
				const Switch draw[] = {{Bit(Item::Map), map + MAP_DRAW, 0xffffffff, P.nothing, P.draw_map, false, map}};
				const std::vector<Switch> drawn = FixedSwitches(m, draw);
				switches.insert(switches.end(), drawn.begin(), drawn.end());
			}
			return switches;
		}

		// ---- The values ----

		/// The display is open from the start of a stage to its goal. The pause menu lies over it.
		constexpr u32 OPEN = 0xa45;

		constexpr u32 LIVES = 0xa54, MEDAL = 0xa58, RINGS = 0xae4, ENERGY = 0xb08, TAKEN = 0xb0c, ENERGY_MOST = 0xb1c, ENERGY_CELL = 0xb20;
		constexpr u32 HEALTH = 0xb94, UNLEASH = 0xb98, TIME = 0xc04, TARGET = 0xc08, TARGETS = 0xc0c;

		/// The models of the map, one entry each: the floor of the place he is in, the ring, and his arrow. An entry has the model
		/// and its matrix, which for the floor puts him in the middle of the ring.
		constexpr u32 MODELS = 0x2a0, MODEL_SIZE = 0x20, MODEL = 8, MATRIX = 0x14;
		enum MapModel : u32
		{
			FLOOR,
			RING,
			ARROW,
		};
		constexpr float MAP_SCALE = 0.04f;

		/// In a model: the middle and the radius of all of it, and its meshes.
		constexpr u32 MIDDLE_X = 0, MIDDLE_Z = 8, RADIUS = 0xc, MESHES = 0x18, MESH_LIST = 0x1c, MOST_MESHES = 16;
		constexpr float MOST_RADIUS = 4000;

		/// In thousandths. A value that is not a number is nothing.
		s32 Share(float share)
		{
			return share > 0 ? s32(std::min(share, 1.0f) * 1000 + 0.5f) : 0;
		}

		/// In thousandths of a second, which the game does not round.
		s32 Time(float seconds)
		{
			return seconds > 0 ? s32(std::min(seconds, 5999.999f) * 1000) : 0;
		}

		/// As the game works out how much of the boost is there: what is being used up is taken off already.
		float Boost(const Memory& m, u32 display)
		{
			const float most = m.Read<float>(display + ENERGY_MOST), energy = m.Read<float>(display + ENERGY);
			if (!(most > 0))
				return 0;
			const float taken = std::max(std::min(m.Read<float>(display + TAKEN), most - energy), 0.0f);
			return (energy - taken) / most;
		}

		struct Model
		{
			u32 object;
			float across, up; // the first axis on the screen
			float x, y; // where it is there
		};

		std::optional<Model> ModelOf(const Memory& m, u32 map, MapModel which)
		{
			const u32 entry = map + MODELS + which * MODEL_SIZE, object = m.Object(entry + MODEL), matrix = m.Object(entry + MATRIX);
			if (!object || !matrix)
				return std::nullopt;
			const Model model{object, m.Read<float>(matrix), m.Read<float>(matrix + 4), m.Read<float>(matrix + 0x30), m.Read<float>(matrix + 0x34)};
			const float size = std::hypot(model.across, model.up);
			if (!(std::abs(size - MAP_SCALE) < MAP_SCALE * 0.1f) || !(std::abs(model.x) < 1000) || !(std::abs(model.y) < 1000))
				return std::nullopt;
			return model;
		}

		/// Clockwise on the screen, in tenths of a degree.
		s32 Turn(const Model& model)
		{
			return s32(std::lround(std::atan2(-model.up, model.across) * (1800 / 3.14159265f)));
		}

		template <const Program& P>
		bool ReadMap(const Memory& m, Frame& f)
		{
			const u32 map = MapOf<P>(m);
			if (!map || m.Read(map + MAP_HIDDEN))
				return false;
			const std::optional<Model> floor = ModelOf(m, map, FLOOR), ring = ModelOf(m, map, RING), arrow = ModelOf(m, map, ARROW);
			if (!floor || !ring || !arrow)
				return false;
			const float radius = m.Read<float>(floor->object + RADIUS);
			if (!(radius > 1 && radius < MOST_RADIUS))
				return false;
			// From the place on the screen back to the one on the floor, whose second axis points down there.
			const float x = ring->x - floor->x, y = ring->y - floor->y, scale = 1 / (MAP_SCALE * MAP_SCALE);
			const float across = (x * floor->across + y * floor->up) * scale, down = (x * floor->up - y * floor->across) * scale;
			const float right = across - m.Read<float>(floor->object + MIDDLE_X), below = down - m.Read<float>(floor->object + MIDDLE_Z);
			if (!(std::abs(right) < 10 * MOST_RADIUS) || !(std::abs(below) < 10 * MOST_RADIUS))
				return false;
			f[East] = s32(std::lround(right * 100));
			f[North] = s32(std::lround(below * 100));
			f[MapSide] = s32(std::lround(radius * 100));
			f[Turned] = Turn(*floor);
			f[Points + UNLEASHED_RING_TURN] = Turn(*ring);
			f[Points + UNLEASHED_ARROW_TURN] = Turn(*arrow);
			return true;
		}

		/// Each stage has pictures of its own, in the upper half, and each part of it a floor of its own, in the lower one. While the map
		/// is away for a moment the floor stays the last one.
		template <const Program& P>
		s32 SceneOf(const Memory& m, u32 display, bool has_map, s32 last)
		{
			const auto mixed = [](u32 value) { return value * 0x9e3779b1; };
			const u32 map = MapOf<P>(m), stage = mixed(display * 31 ^ map) >> 17 | 1;
			const u32 floor = has_map ? mixed(m.Read(map + MODELS + MODEL)) >> 16 : u32(last) >> 16 == stage ? last & 0xffff : 0;
			return s32(stage << 16 | floor);
		}

		/// On the European disc follow the main task to its menu. Bit 0 is set when the game pauses.
		template <const Program& P>
		bool Paused(const Memory& m)
		{
			if constexpr (P.paused)
				return m.Read(P.paused) != 0;
			const u32 task = m.Object(P.manager + 8);
			const u32 menu = task ? m.Object(task + 0x50) : 0;
			return menu && (m.Read<u8>(menu + 4) & 1);
		}

		template <const Program& P>
		bool ReadUnleashed(const Memory& m, Frame& f)
		{
			const u32 display = DisplayOf<P>(m);
			if (!display || m.Read<u8>(display + OPEN) != 1 || Paused<P>(m))
				return false;
			s32 parts = 0;
			AllScenes(m, display, [&](const Part& part, u32 layer, u32) {
				const u32 hide = m.Read(layer + HIDE);
				if ((hide == SHOWN || hide == HIDDEN_HERE) && m.Read<u8>(layer + OPACITY))
					parts |= part.shows;
			});
			s32* out = &f[Points];
			const bool has_map = ReadMap<P>(m, f);
			if (has_map)
				parts |= UNLEASHED_MAP;
			if (!parts)
				return false;
			f[Scene] = SceneOf<P>(m, display, has_map, f[Scene]);
			out[UNLEASHED_TIME] = Time(m.Read<float>(display + TIME));
			// The last ten seconds of a mission blink in red.
			if (m.Read(P.mission + 8) == 1 && out[UNLEASHED_TIME] < 10'000 && (parts & UNLEASHED_CLOCK))
				parts |= UNLEASHED_HURRY;
			out[UNLEASHED_PARTS] = parts;
			// The best medal that he can still get. When all are gone the last time stays.
			const u32 medal = std::min(m.Read(display + MEDAL), 3u);
			out[UNLEASHED_MEDAL] = s32(medal);
			out[UNLEASHED_TARGET_TIME] = Time(medal == 3 ? m.Read<float>(display + TARGETS + 8) : m.Read<float>(display + TARGET));
			out[UNLEASHED_LIFE_COUNT] = std::clamp(m.Read<s32>(display + LIVES), 0, 99);
			out[UNLEASHED_COUNT] = std::clamp(m.Read<s32>(P.mission), 0, 999);
			out[UNLEASHED_GOAL] = std::clamp(m.Read<s32>(P.mission + 4), 0, 999);
			out[UNLEASHED_RINGS] = std::clamp(m.Read<s32>(display + RINGS), 0, 999);
			const float cells = m.Read<float>(display + ENERGY_MOST) / m.Read<float>(display + ENERGY_CELL);
			out[UNLEASHED_CELLS] = cells >= 1 ? s32(std::min(cells + 0.5f, 6.0f)) : 1;
			out[UNLEASHED_ENERGY] = Share(Boost(m, display));
			out[UNLEASHED_VITAL] = Share(m.Read<float>(display + HEALTH));
			out[UNLEASHED_RAGE] = Share(m.Read<float>(display + UNLEASH));
			out[UNLEASHED_SUNS] = m.Read<u8>(P.medals);
			out[UNLEASHED_MOONS] = m.Read<u8>(P.medals + 1);
			return true;
		}

		// ---- The map's models as pictures ----

		/// Copies a model: its middle and radius, and then each mesh with its size in front.
		template <const Program& P>
		bool GatherModel(Bytes memory, MapModel which, Buffer& data)
		{
			const Memory m{memory};
			const u32 map = MapOf<P>(m), object = map ? m.Object(map + MODELS + which * MODEL_SIZE + MODEL) : 0;
			const u32 meshes = object ? m.Read(object + MESHES) : 0, list = object ? m.Object(object + MESH_LIST) : 0;
			if (!list || !meshes || meshes > MOST_MESHES)
				return false;
			const auto copy = [&](u32 from, u32 size) { data.insert(data.end(), memory.begin() + from, memory.begin() + from + size); };
			data.clear();
			for (const u32 at : {MIDDLE_X, MIDDLE_Z, RADIUS})
				copy(object + at, 4);
			for (u32 i = 0; i < meshes; i++)
			{
				const u32 mesh = m.Object(list + i * 8 + 4), size = mesh ? m.Read(mesh + 4) : 0, packets = mesh ? m.Object(mesh + 8) : 0;
				if (!packets || !size || size > 0x4000 || packets + size * 16 > memory.size())
					return false;
				copy(mesh + 4, 4);
				copy(packets, size * 16);
			}
			return true;
		}

		struct Corner
		{
			float x, y, z;
			std::array<float, 4> colour; // red, green, blue and how solid it is, up to 1
		};
		using Strip = std::vector<Corner>;

		/// The strips of a mesh, which is what is sent to the vector unit: for each strip its places, its colours and more.
		std::vector<Strip> StripsOf(Bytes mesh)
		{
			std::vector<Strip> strips;
			Strip strip;
			for (size_t at = 0; at + 4 <= mesh.size();)
			{
				const u32 word = Word(&mesh[at]), code = word >> 24 & 0x6f, count = word >> 16 & 0xff;
				const u32 each = code == 0x6c ? 16 : code == 0x68 ? 12 : code == 0x6e || code == 0x65 ? 4 : 0;
				at += 4;
				if (at + each * count > mesh.size())
					return {};
				const u8* from = mesh.data() + at;
				at += each * count;
				if (code == 0x68)
				{
					strip.assign(count, {});
					for (u32 i = 0; i < count; i++)
						std::memcpy(&strip[i].x, from + i * 12, 12);
				}
				else if (code == 0x6e && count && count == strip.size())
				{
					for (u32 i = 0; i < count * 4; i++)
						strip[i / 4].colour[i % 4] = std::min(from[i] / 128.0f, 1.0f);
					strips.push_back(std::move(strip));
					strip.clear();
				}
			}
			return strips;
		}

		/// Draws the meshes from above, one over the other. The rim of a floor is light, so black counts as clear there.
		class FromAbove
		{
		public:
			FromAbove(int size, float x, float z, float scale)
				: m_size(size * FINER)
				, m_x(x)
				, m_z(z)
				, m_scale(scale * FINER)
				, m_pixels(m_size * m_size)
			{
			}

			void Draw(const std::vector<Strip>& strips, bool light)
			{
				for (const Strip& strip : strips)
				{
					for (size_t i = 0; i + 3 <= strip.size() && m_left > 0; i++)
					{
						const Corner* p = &strip[i];
						float x[3], y[3];
						for (int k = 0; k < 3; k++)
						{
							x[k] = (p[k].x - m_x) * m_scale + m_size / 2.0f;
							y[k] = (p[k].z - m_z) * m_scale + m_size / 2.0f;
						}
						m_left -= Fill(x, y, m_size, m_size, [&](int px, int py, float a, float b, float c) {
							std::array<float, 4> colour;
							std::array<u8, 4>& under = m_pixels[py * m_size + px];
							for (int k = 0; k < 4; k++)
								colour[k] = p[0].colour[k] * a + p[1].colour[k] * b + p[2].colour[k] * c;
							const float solid = light ? std::max({colour[0], colour[1], colour[2]}) : colour[3];
							for (int k = 0; k < 4; k++)
							{
								const float over = k == 3 ? solid : colour[k] * (light ? 1 : solid);
								under[k] = u8(std::clamp(over * 255 + under[k] * (1 - solid) + 0.5f, 0.0f, 255.0f));
							}
						});
					}
				}
			}

			std::vector<u32> Pixels() const
			{
				const int size = m_size / FINER;
				std::vector<u32> image(size * size);
				for (size_t i = 0; i < image.size(); i++)
				{
					u32 sum[4] = {};
					for (int k = 0; k < FINER * FINER; k++)
					{
						const int x = int(i) % size * FINER + k % FINER, y = int(i) / size * FINER + k / FINER;
						for (int c = 0; c < 4; c++)
							sum[c] += m_pixels[y * m_size + x][c];
					}
					const u32 solid = sum[3];
					const auto share = [&](u32 c) { return std::min(sum[c] * 255 / solid, 255u); };
					if (solid)
						image[i] = solid / (FINER * FINER) << 24 | share(0) << 16 | share(1) << 8 | share(2);
				}
				return image;
			}

		private:
			static constexpr int FINER = 2; // so many fine pixels to a pixel, each way

			int m_size;
			float m_x, m_z, m_scale;
			s64 m_left = 200'000'000; // pixels to look at, for a model that is none
			std::vector<std::array<u8, 4>> m_pixels; // multiplied with how solid they are
		};

		/// The meshes of a copied model, or none when it does not hold together.
		std::vector<std::vector<Strip>> MeshesOf(Bytes data)
		{
			std::vector<std::vector<Strip>> meshes;
			for (size_t at = 12; at < data.size();)
			{
				const size_t size = size_t(Word(&data[at])) * 16;
				at += 4;
				if (size > data.size() - at)
					return {};
				meshes.push_back(StripsOf(data.subspan(at, size)));
				if (meshes.back().empty())
					return {};
				at += size;
			}
			return meshes;
		}

		/// A square around the middle of the floor, with its radius from there to each side.
		bool DrawFloor(Bytes data, const Publish& publish)
		{
			if (data.size() < 12)
				return false;
			float middle[3];
			std::memcpy(middle, data.data(), sizeof(middle));
			const auto [x, z, radius] = middle;
			const std::vector<std::vector<Strip>> meshes = MeshesOf(data);
			if (meshes.empty() || !(radius > 1 && radius < MOST_RADIUS))
				return false;
			const int size = std::clamp(int(radius * 8), 64, 1024);
			FromAbove picture(size, x, z, size / (2 * radius));
			for (size_t i = 0; i < meshes.size(); i++)
				picture.Draw(meshes[i], i > 0);
			return publish("floor", size, size, -1, picture.Pixels());
		}

		constexpr int RING_SIZE = 512;
		constexpr float RING_RADIUS = 24;

		bool DrawRing(Bytes data, const Publish& publish)
		{
			std::vector<std::vector<Strip>> meshes = MeshesOf(data);
			if (meshes.empty())
				return false;
			// They lie above each other.
			std::ranges::stable_sort(meshes, {}, [](const std::vector<Strip>& mesh) { return mesh.front().front().y; });
			FromAbove picture(RING_SIZE, 0, 0, RING_SIZE / (2 * RING_RADIUS));
			for (const std::vector<Strip>& mesh : meshes)
				picture.Draw(mesh, false);
			return publish("ring", RING_SIZE, RING_SIZE, -1, picture.Pixels());
		}

		template <const Program& P>
		constexpr Drawing FLOOR_DRAWING = {[](Bytes memory, Buffer& data) { return GatherModel<P>(memory, FLOOR, data); }, DrawFloor};
		template <const Program& P>
		constexpr Drawing RING_DRAWING = {[](Bytes memory, Buffer& data) { return GatherModel<P>(memory, RING, data); }, DrawRing};

		// ---- The other pictures ----

		/// The game has all textures in one ring, each with its name, of which it keeps so many letters.
		constexpr u32 NEXT = 4, DATA = 0xc, SIZE = 0x10, FILE_NAME = 0x18, NAME_LETTERS = 15, MOST_TEXTURES = 1000;

		/// Two different ones can have the same name, so the checksum is what counts. The colours are in front of the pixels.
		template <const Program& P>
		bool FindUnleashed(Bytes memory, Texture& texture)
		{
			const Memory m{memory};
			const std::string file = (std::string(texture.name) + ".svr").substr(0, NAME_LETTERS);
			const u32 colours = texture.depth == 32 ? 0 : 4u << texture.depth, pixels = u32(texture.width * texture.height * texture.depth / 8);
			u32 at = m.Object(P.textures + NEXT);
			for (u32 i = 0; i < MOST_TEXTURES && at && at != P.textures; i++, at = m.Object(at + NEXT))
			{
				const u32 data = m.Object(at + DATA);
				if (!m.Text(at + FILE_NAME, file) || !data || m.Read(at + SIZE) < colours + pixels || data + colours + pixels > memory.size())
					continue;
				const Bytes own = memory.subspan(data + colours, pixels), palette = memory.subspan(data, colours);
				const u32 sum = Checksum(own);
				if (texture.layout == Layout::Upload ? Checksum(palette, sum) != texture.pixel_crc :
				                                       sum != texture.pixel_crc || Checksum(palette) != texture.palette_crc)
					continue;
				texture.pixels = data + colours;
				texture.palette = colours ? data : 0;
				return true;
			}
			return false;
		}

		template <const Program& P>
		constexpr Texture UNLEASHED_TEXTURES[] = {
			// By day.
			{"cp_sonic_00", 64, 64, 4, Layout::Linear, 0, 0, 0x85c34caf, 0xd964459c, 0, FindUnleashed<P>},
			{"cp_sonic_03", 64, 64, 8, Layout::Linear, 0, 0, 0x61d0a7d7, 0x9dd6e82c, 0, FindUnleashed<P>},
			{"cp_sonic_04", 64, 64, 8, Layout::Linear, 0, 0, 0x12648021, 0xf9a4da3a, 0, FindUnleashed<P>},
			{"cp_sonic_06", 128, 64, 4, Layout::Linear, 0, 0, 0x9174f3f5, 0x99e5dc64, 0, FindUnleashed<P>},
			{"cp_sonic_10", 256, 128, 8, Layout::Upload, 0, 0, 0x20fc8f90, 0x00000000, 0, FindUnleashed<P>},
			{"cp_sonic_16", 32, 32, 4, Layout::Linear, 0, 0, 0x835f0f28, 0x77cc4340, 0, FindUnleashed<P>},
			// By night.
			{"cp_evil_04", 64, 64, 8, Layout::Linear, 0, 0, 0x23856406, 0x6b92288d, 0, FindUnleashed<P>},
			{"cp_evil_05", 64, 64, 4, Layout::Linear, 0, 0, 0x2ad973e2, 0x83d87eb3, 0, FindUnleashed<P>},
			{"cp_ev_guage00", 64, 64, 8, Layout::Linear, 0, 0, 0x9f2e7066, 0xf36ffbf5, 0, FindUnleashed<P>},
			{"cp_ev_guage01", 64, 64, 8, Layout::Linear, 0, 0, 0x473aeb36, 0x32d17fc0, 0, FindUnleashed<P>},
			// In a temple.
			{"cp_sonic_03", 64, 64, 8, Layout::Linear, 0, 0, 0x4fd357de, 0xbeac3edc, 0, FindUnleashed<P>},
			{"ecp_medal_num01", 64, 64, 4, Layout::Linear, 0, 0, 0x8b6e6e37, 0xc894077b, 0, FindUnleashed<P>},
			{"ecp_medal_num02", 32, 32, 4, Layout::Linear, 0, 0, 0xd90bba6c, 0x6ce57cbd, 0, FindUnleashed<P>},
			{"ui_sun_medals", 128, 64, 8, Layout::Upload, 0, 0, 0x6cc762cb, 0x00000000, 0, FindUnleashed<P>},
			{"ui_moon_medals", 128, 64, 8, Layout::Upload, 0, 0, 0x00993b7d, 0x00000000, 0, FindUnleashed<P>},
			{.name = "floor", .width = 0, .height = 0, .depth = 0, .layout = Layout::Linear, .pixels = 0, .palette = 0, .drawing = &FLOOR_DRAWING<P>},
			{.name = "ring", .width = 0, .height = 0, .depth = 0, .layout = Layout::Linear, .pixels = 0, .palette = 0, .drawing = &RING_DRAWING<P>},
		};

		template <const Program& P>
		constexpr Panel PANEL = {
			.read = ReadUnleashed<P>,
			.memory = UNLEASHED_TEXTURES<P>,
			.switches = UnleashedSwitches<P>,
			.side_by_side = true,
		};
	} // namespace

	constexpr Panel SonicUnleashedPanel = PANEL<US>;
	constexpr Panel SonicUnleashedEuropePanel = PANEL<EUROPE>;
} // namespace GamePanels

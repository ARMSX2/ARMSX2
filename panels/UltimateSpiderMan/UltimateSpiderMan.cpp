// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Ultimate Spider-Man, the US disc.

#include "GamePanels/MarkerFrame.h"
#include "GamePanels/UltimateSpiderManFrame.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace GamePanels
{
	namespace
	{
		/// The program's own pointers.
		constexpr u32 WORLD = 0x66c5cc, GAME = 0x698fa4, DISPLAY = 0x69bbfc, MENUS = 0x69bc00, ACTORS = 0x747c58;

		struct Vector
		{
			float x, y, z;
		};

		Vector ReadVector(const Memory& m, u32 at) { return {m.Read<float>(at), m.Read<float>(at + 4), m.Read<float>(at + 8)}; }

		bool Within(float value, float low, float high) { return value >= low && value <= high; }

		/// Metres. North is -z and east is -x. This is the middle of the picture of the city.
		constexpr float MIDDLE_X = -350, MIDDLE_Z = 200;
		float EastOf(const Vector& at) { return (MIDDLE_X - at.x) * 10; }
		float NorthOf(const Vector& at) { return (MIDDLE_Z - at.z) * 10; }

		/// Everybody with a gauge, by the picture in it. The numbers go to the panel, where 0 is nobody.
		enum Person : u8
		{
			Nobody,
			Peter,
			SpiderMan,
			Venom,
			Beetle,
			Carnage,
			Wolverine,
			Rhino,
			Sable,
			Goblin,
			Shocker,
			ElectroWithoutSuit,
			Electro,
		};

		// ---- The game's own display ----

		// The display's object starts with pointers to its parts, the gauges among them. Each kind of gauge has a list of looks.
		constexpr u32 MAP = 0x4, FOE = 0x8, HERO = 0xc, PARTNER = 0x10;
		constexpr Person HEROES[] = {SpiderMan, SpiderMan, SpiderMan, SpiderMan, Venom, Peter};
		constexpr Person FOES[] = {SpiderMan, Venom, Beetle, Carnage, Wolverine, Rhino, Sable, Goblin, Shocker, ElectroWithoutSuit, Electro,
			Nobody}; // the last one was not finished
		constexpr Person PARTNERS[] = {Sable, SpiderMan, Wolverine};

		/// The calls that draw the gauges, and the jump that leaves the map out.
		constexpr u32 DRAW_GAUGE = 0x0c0e203f;
		constexpr Switch SWITCHES[] = {
			{Bit(Item::Foe), 0x37df20, ~0u, 0, DRAW_GAUGE},
			{Bit(Item::Health), 0x37df34, ~0u, 0, DRAW_GAUGE},
			{Bit(Item::Party), 0x37df48, ~0u, 0, DRAW_GAUGE},
			{Bit(Item::Map), 0x3845a8, ~0u, 0x100000a0, 0x14400003},
		};

		std::vector<Switch> UltimateSpiderManSwitches(const Memory& m) { return FixedSwitches(m, SWITCHES); }

		// ---- One reading ----

		struct Gauge
		{
			bool shown = false, weak = false;
			Person who = Nobody;
			s32 health = 0; // in thousandths
		};

		Gauge ReadGauge(const Memory& m, u32 display, u32 which, std::span<const Person> looks)
		{
			const u32 gauge = m.Object(display + which), look = gauge ? m.Read(gauge + 0x38) : 0;
			if (!gauge || look >= looks.size() || !m.Read(gauge + 0x54))
				return {};
			// It knows its owner by a number, of which the lowest bits are the place in a list.
			const u32 number = m.Read(gauge + 0x30), list = m.Object(ACTORS), row = list + (number & 0x3fff) * 8;
			if (!number || !list || (number & 0x3fff) >= 0x2800 || m.Read(row + 4) != number)
				return {};
			const u32 owner = m.Object(row), life = owner ? m.Object(owner + 0x68) : 0;
			if (!life)
				return {};
			const float health = m.Read<float>(life + 0x200), least = m.Read<float>(life + 0x204), most = m.Read<float>(life + 0x208);
			const float part = (health - least) / (most - least);
			if (!(most > least) || !Within(part, -1000, 1.01f))
				return {};
			// The yellow level takes the green one's place while he loses health by himself.
			const u32 yellow = m.Object(gauge + 0x44);
			return {true, yellow && (m.Read<u8>(yellow + 0x10) & 4), looks[look], static_cast<s32>(std::lround(std::clamp(part, 0.0f, 1.0f) * 1000))};
		}

		/// The colours of the marks on the game's small map by their kind. The first is the player's own.
		constexpr u32 MARKS[] = {0x527ab7, 0xe6d03f, 0x962826, 0x6d31c7, 0x6d31c7, 0xe589eb, 0xc936a8, 0xd9ed6c, 0xefd841, 0x60571a,
			0x74c5c4, 0xe57918, 0xe57918, 0x24dd26, 0x24dd26, 0xd53b3b, 0xd53b3b, 0x20d2ce, 0x20d2ce, 0xd1baba};

		/// Fills in the marks on the game's small map, the nearest first.
		void ReadMarks(const Memory& m, u32 map, const Vector& at, Frame& f)
		{
			UltimateSpiderManFrame panel{f};
			struct Mark
			{
				float away;
				u32 at;
				Vector place;
			};
			std::vector<Mark> marks;
			const u32 first = m.Object(map + 0x360), last = m.Object(map + 0x364);
			for (u32 i = first; first && i < last && i < first + 256 * 4; i += 4)
			{
				const u32 mark = m.Object(i);
				if (!mark || !m.Read<u8>(mark + 0x24))
					continue;
				const Vector to = ReadVector(m, mark + 0x14);
				const float away = std::hypot(to.x - at.x, to.y - at.y, to.z - at.z);
				if (Within(EastOf(to), -32767, 32767) && Within(NorthOf(to), -32767, 32767) && std::isfinite(away))
					marks.push_back({away, mark, to});
			}
			std::ranges::stable_sort(marks, {}, &Mark::away);
			// The game's drawing asks the same, and keeps its answer. That is an old one while the map is off its screen. It takes
			// this many with the player's own, and more only when they are near. The far ones wait on the map's edge.
			constexpr size_t MOST = 11;
			constexpr float CLOSE = 200;
			const float highest = m.Read<float>(map + 0x3a8);
			u32 used = 0;
			for (size_t i = 0; i < marks.size() && used < MARKER_COUNT && (i < MOST || marks[i].away <= CLOSE); i++)
			{
				const Mark& mark = marks[i];
				const u32 kind = m.Read(mark.at + 0x20);
				if (!kind || kind >= std::size(MARKS) || m.Read<u8>(mark.at + 0x26) || mark.place.y > highest)
					continue;
				MarkerFrame{f}.place(used) = Point(EastOf(mark.place), NorthOf(mark.place));
				MarkerFrame{f}.setColour(used, MARKS[kind]);
				MarkerFrame{f}.setPlain(used, true);
				used++;
			}
			panel.nearby() = used;
		}

		bool ReadUltimateSpiderMan(const Memory& m, Frame& f)
		{
			UltimateSpiderManFrame panel{f};
			const u32 display = m.Object(DISPLAY), menus = m.Object(MENUS), world = m.Object(WORLD), game = m.Object(GAME);
			const u32 map = display ? m.Object(display + MAP) : 0;
			if (!map || m.Read(map + 0x3b4) != 0x70eac0 || !menus || !world || !game)
				return false;
			// The game draws no gauges on its title, in a scene, while it loads, and in its menus, of which this is the number of
			// the open one.
			if (m.Read(game + 0x58) || m.Read(game + 0x178) || m.Read(world + 0x3ac) || m.Read<s32>(menus + 8) >= 0)
				return false;

			const u32 hero = m.Object(world + 0x234), body = hero ? m.Object(hero + 0x14) : 0;
			const Gauge own = ReadGauge(m, display, HERO, HEROES);
			if (!body || !own.shown)
				return false;
			panel.capacity() = 1000;
			panel.health() = own.health;
			panel.face() = own.who;
			panel.weak() = own.weak;
			if (const Gauge foe = ReadGauge(m, display, FOE, FOES); foe.shown)
			{
				panel.foe() = foe.who;
				panel.foeHealth() = foe.health;
				panel.foeCapacity() = 1000;
			}
			if (const Gauge partner = ReadGauge(m, display, PARTNER, PARTNERS); partner.shown)
			{
				panel.partner() = partner.who;
				panel.partnerHealth() = partner.health;
				panel.partnerCapacity() = 1000;
			}

			const Vector ahead = ReadVector(m, body + 0x20), at = ReadVector(m, body + 0x30);
			if (!Within(EastOf(at), -32767, 32767) || !Within(NorthOf(at), -32767, 32767))
				return false;
			const float facing = std::atan2(-ahead.x, -ahead.z) * 180 / std::numbers::pi_v<float>;
			if (!Within(facing, -180, 180))
				return false;
			panel.east() = std::lround(EastOf(at));
			panel.north() = std::lround(NorthOf(at));
			panel.facing() = std::lround(facing);
			// The small map has at its top what the camera looks at, and the top of the picture when that is straight down.
			const u32 camera = m.Object(world + 0x238), view = camera ? m.Object(camera + 0x14) : 0;
			const Vector up = ReadVector(m, view + 0x10), looks = ReadVector(m, view + 0x20);
			panel.turned() = view ? TurnToward(up.x * looks.y - looks.x, up.z * looks.y - looks.z) : KEEPS_TURN;
			// The game takes its map away in some missions, and in the regions inside of buildings.
			const u32 region = m.Object(hero + 0x48);
			panel.indoors() = !m.Read(map + 0x3a4) || (region && (m.Read(region + 0x50) & 0x40100));
			if (!panel.indoors())
				ReadMarks(m, map, at, f);
			return true;
		}

		// ---- The disc ----

		// Everything is in packs in one file. A pack is cut into blocks, which are compressed each for itself with LZO1X.

		constexpr u32 BLOCK = 0x8000, BLOCK_HEAD = 0x40, PACK_MOST = 0x1000000;

		/// Unpacks one block to exactly the size of `to`.
		bool Unpack(Bytes from, std::span<u8> to)
		{
			size_t in = 0, out = 0;
			bool good = true;
			const auto next = [&]() -> u32 {
				if (in < from.size())
					return from[in++];
				good = false;
				return 0;
			};
			const auto longer = [&](u32 count, u32 more) {
				if (count)
					return count;
				u32 byte;
				while ((byte = next()) == 0 && good)
					more += 255;
				return more + byte;
			};
			const auto literals = [&](size_t count) {
				if (count > from.size() - in || count > to.size() - out)
					return good = false;
				std::memcpy(&to[out], &from[in], count);
				in += count;
				out += count;
				return true;
			};
			const auto again = [&](size_t back, size_t count) {
				if (back > out || count > to.size() - out)
					return good = false;
				for (; count; count--, out++)
					to[out] = to[out - back];
				return true;
			};

			// How many bytes were copied as they are before this command: up to 3, or 4 for more.
			u32 before = 0, code = next();
			if (code > 17)
			{
				literals(code - 17);
				before = std::min(code - 17, 4u);
				code = next();
			}
			for (; good; code = next())
			{
				u32 after = code;
				if (code < 16 && !before)
				{
					literals(longer(code, 15) + 3);
					before = 4;
					continue;
				}
				if (code < 16)
				{
					const u32 back = (code >> 2) + (next() << 2);
					again(before == 4 ? back + 0x801 : back + 1, before == 4 ? 3 : 2);
				}
				else if (code >= 64)
				{
					const u32 back = (code >> 2 & 7) + (next() << 3) + 1;
					again(back, (code >> 5) + 1);
				}
				else
				{
					const bool far = code < 32;
					const u32 count = far ? longer(code & 7, 7) : longer(code & 31, 31);
					after = next();
					after |= next() << 8;
					const u32 back = after >> 2 | (far ? (code & 8) << 11 : 0);
					if (far && !back)
						return good && out == to.size();
					again(far ? back + 0x4000 : back + 1, count + 2);
				}
				before = after & 3;
				literals(before);
			}
			return false;
		}

		/// The game knows its things by this number for their name.
		constexpr u32 Number(std::string_view name)
		{
			u32 number = 0;
			for (const char c : name)
				number = number * 33 + static_cast<u8>(c);
			return number;
		}

		/// A pack as it is on the disc, or nothing.
		Buffer LoadPack(const SectorReader& read, const DiscFile& file, u32 pack, u32 size)
		{
			constexpr u32 SECTOR = 2048;
			if (pack % SECTOR || pack > file.size || size > file.size - pack || size > PACK_MOST)
				return {};
			Buffer packed((size + SECTOR - 1) / SECTOR * SECTOR);
			return read(file.sector + pack / SECTOR, packed) ? packed : Buffer();
		}

		/// One picture of a pack, or nothing.
		Buffer FindPicture(const Buffer& packed, u32 name)
		{
			constexpr u32 MAGIC = 0x436c466e;
			const u32 whole = packed.size() < BLOCK_HEAD ? 0 : Word(&packed[40]);
			if (!whole || whole > PACK_MOST)
				return {};
			Buffer data(whole);
			std::vector<bool> done(packed.size() / BLOCK + 1);
			// Unpacks the blocks that a part of the pack is in.
			const auto have = [&](u32 from, u32 count) {
				if (from > whole || count > whole - from)
					return false;
				for (u32 block = 0; block * BLOCK + BLOCK_HEAD <= packed.size(); block++)
				{
					const u8* head = &packed[block * BLOCK];
					const u32 bytes = Word(head + 24), place = Word(head + 44);
					if (Word(head) != MAGIC || bytes > whole || place > whole - bytes)
						return false;
					if (done[block] || place >= from + count || place + bytes <= from)
						continue;
					const size_t start = block * BLOCK + BLOCK_HEAD;
					if (!Unpack(Bytes(packed).subspan(start, std::min<size_t>(BLOCK - BLOCK_HEAD, packed.size() - start)), std::span(data).subspan(place, bytes)))
						return false;
					done[block] = true;
				}
				return true;
			};

			if (!have(0, 48))
				return {};
			// The pack's list has a row for each picture: the number of its name, its size with a 1 below it, and its place.
			const u32 top = Word(&data[28]);
			if (!have(0, top))
				return {};
			for (u32 at = 48; at + 12 <= top; at += 4)
			{
				const u32 kind = Word(&data[at + 4]), place = top + Word(&data[at + 8]), bytes = kind >> 8;
				if (Word(&data[at]) != name || (kind & 0xff) != 1 || bytes < 0x100 || !have(place, bytes) ||
					std::memcmp(&data[place], "TIM2", 4))
					continue;
				return Buffer(data.begin() + place, data.begin() + place + bytes);
			}
			return {};
		}

		struct Image
		{
			u32 width = 0, height = 0;
			std::vector<u32> pixels;
		};

		/// The game's pictures have 16 or 256 colours, with 3 or 4 bytes for each.
		Image Decode(Bytes data)
		{
			if (data.size() < 0x100)
				return {};
			const u32 width = Word(&data[0x94]) & 0xffff, height = Word(&data[0x94]) >> 16;
			const u32 start = 0x80 + (Word(&data[0x8c]) & 0xffff), bits = data[0x93] == 5 ? 8 : 4, parts = (data[0x92] & 15) == 2 ? 3 : 4;
			if (!width || !height || width > 256 || height > 256)
				return {};
			const u32 size = width * height * bits / 8, colors = start + size;
			if (colors + (parts << bits) > data.size())
				return {};
			Image image{width, height, std::vector<u32>(width * height)};
			for (u32 i = 0; i < width * height; i++)
			{
				u32 color = bits == 8 ? data[start + i] : data[start + i / 2] >> (i % 2 * 4) & 15;
				if (bits == 8) // the GS wants the second and the third eight of each 32 the other way round
					color = (color & ~0x18) | (color & 8) << 1 | (color & 16) >> 1;
				const u8* from = &data[colors + color * parts];
				const u32 alpha = parts == 4 ? std::min(255, from[3] * 2) : 255;
				image.pixels[i] = alpha << 24 | from[0] << 16 | from[1] << 8 | from[2];
			}
			return image;
		}

		/// The portraits, in the order of Person: the name of the picture, and the number of a pack that has it.
		struct Portrait
		{
			const char* name;
			u32 picture, pack;
		};

		constexpr Portrait PORTRAITS[] = {
			{"peter", Number("i_hg_peter_icon"), 0x92cbc372},
			{"spiderman", Number("i_hg_spiderman_icon"), 0x003a261a},
			{"venom", Number("i_hg_venom_icon"), 0x0fd47256},
			{"beetle", Number("i_hg_beetle_icon"), 0x69836d94},
			{"carnage", Number("i_hg_carnage_icon"), 0x10c83fba},
			{"wolverine", Number("i_hg_wolverine_icon"), 0x0d02266c},
			{"rhino", Number("i_hg_rhino_icon"), 0xb2705383},
			{"sable", Number("i_hg_sable_icon"), 0x0fd47256},
			{"goblin", Number("i_hg_goblin_icon"), 0xfc534056},
			{"shocker", Number("i_hg_shocker_icon"), 0x46e5cc41},
			{"electro_nosuit", Number("i_hg_electro_nosuit_icon"), 0xd81816cd},
			{"electro", Number("i_hg_electro_icon"), 0x7821a050},
		};

		// The city's blocks are 200 metres wide, and every other row starts half of one further east. Their packs have two
		// letters for a name, for the row and the column, and a picture of the block for the game's small map, whose name is the
		// pack's own number.
		constexpr char FIRST_ROW = 'B', FIRST_COLUMN = 'C';
		constexpr int ROWS = 19, SIDE = 64, WIDE = 864, HIGH = ROWS * SIDE, BLOCKS = 152;

		// The city goes to the panel in this many pieces.
		constexpr int COLUMNS = 4, LINES = 4, WIDTH = WIDE / COLUMNS, HEIGHT = HIGH / LINES;

		constexpr u32 SEA = 0xff17314c; // as it is far from the city

		/// Of a pack in the list of all of them.
		u32 PlaceOf(const u8* row) { return Word(row + 8); }

		bool PublishUltimateSpiderMan(const SectorReader& read, s32, const Publish& publish)
		{
			constexpr u32 SECTOR = 2048, FIRST = 0x38, ROW = 0x50, HEAD = 0x10000;
			const DiscFile file = FindFile(read, "PACKS/AMALGA.PAK");
			Buffer head(HEAD);
			if (!file.sector || file.size < HEAD || !read(file.sector, head))
				return false;
			const u32 start = Word(&head[24]), rows = std::min<u32>(Word(&head[32]), HEAD - FIRST) / ROW;
			if (start % SECTOR || start > file.size)
				return false;

			std::vector<const u8*> packs;
			for (u32 i = 0; i < rows; i++)
				packs.push_back(&head[FIRST + i * ROW]);
			// In the order in which they lie on the disc, because going back there takes long.
			std::ranges::stable_sort(packs, {}, PlaceOf);

			std::vector<u32> city(WIDE * HIGH, SEA);
			int found = 0;
			for (const u8* row : packs)
			{
				const u32 number = Word(row);
				const char* name = reinterpret_cast<const char*>(row + 0x30);
				const int line = name[0] - FIRST_ROW, column = name[1] - FIRST_COLUMN;
				const bool is_block = !name[2] && line >= 0 && line < ROWS && column >= 0 && column <= 'O' - FIRST_COLUMN;
				if (!is_block && std::ranges::find(PORTRAITS, number, &Portrait::pack) == std::end(PORTRAITS))
					continue;
				// What it takes on the disc, without what the pack is unpacked to.
				const u32 size = Word(row + 24);
				const Buffer pack = LoadPack(read, file, start + PlaceOf(row), size);
				if (!publish("", 0, 0, -1, {}))
					return false;
				for (const Portrait& p : PORTRAITS)
				{
					if (p.pack != number)
						continue;
					const Image image = Decode(FindPicture(pack, p.picture));
					if (image.pixels.empty() || !publish(p.name, image.width, image.height, -1, image.pixels))
						return false;
				}
				const Image image = is_block ? Decode(FindPicture(pack, number)) : Image();
				if (image.pixels.empty())
					continue;
				found++;
				const int left = column * SIDE + (line % 2 ? 0 : SIDE / 2);
				for (int y = 0; y < SIDE; y++)
				{
					for (int x = 0; x < SIDE && left + x < WIDE; x++)
						city[(line * SIDE + y) * WIDE + left + x] = image.pixels[y * image.height / SIDE * image.width + x * image.width / SIDE];
				}
			}
			if (found != BLOCKS)
				return false;
			std::vector<u32> pixels(WIDTH * HEIGHT);
			for (int tile = 0; tile < COLUMNS * LINES; tile++)
			{
				for (int y = 0; y < HEIGHT; y++)
				{
					const auto from = city.begin() + (tile / COLUMNS * HEIGHT + y) * WIDE + tile % COLUMNS * WIDTH;
					std::copy(from, from + WIDTH, pixels.begin() + y * WIDTH);
				}
				if (!publish("map", WIDTH, HEIGHT, tile, pixels))
					return false;
			}
			return true;
		}
	} // namespace

	constexpr Panel UltimateSpiderManPanel = {
		.read = ReadUltimateSpiderMan,
		.disc = PublishUltimateSpiderMan,
		.switches = UltimateSpiderManSwitches,
	};
} // namespace GamePanels

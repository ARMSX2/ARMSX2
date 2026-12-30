// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Fatal Frame III: The Tormented (US) and Project Zero 3 (Europe).

#include "GamePanels/FatalFrame3Frame.h"
#include "panels/FatalFrame3/Layout.h"
#include "GamePanels/Enlarge.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <numbers>
#include <string>

namespace GamePanels
{
	namespace
	{
		// ---- The disc ----

		// The US disc has fixed sectors. On the European disc these are entries of ZERO3.FHD.
		struct File
		{
			Extent us;
			u32 entry;
			u32 translated_size = 0;
		};
		constexpr u32 ARCHIVE = 300390;
		constexpr File MAPS{{ARCHIVE + 0xe6ca8, 262272, 0x0ff04a73}, 4871}; // the sheets of all floors, one after the other
		constexpr File ROOMS_FILE{{ARCHIVE + 0x34d, 1532, 0x5eb61b26}, 3849};
		constexpr File ORIGINS_FILE{{ARCHIVE + 0x34e, 592, 0x91702a76}, 3850};
		constexpr File THINGS{{ARCHIVE + 0xe03a0, 2732688, 0xa776334a}, 42}; // the pictures of all things in the bag
		constexpr File PAPER{{ARCHIVE + 0xe6c94, 34064, 0xbeae6fc8}, 4861}; // what the game's map lies on
		constexpr File STATUS{{ARCHIVE + 0xe789e, 42384, 0x68421542}, 4555};
		constexpr File MENU{{ARCHIVE + 0xe788a, 40928, 0x383f847e}, 4550, 41056};
		constexpr File WALL{{ARCHIVE + 0xe79fe, 150704, 0x0e168375}, 4672, 152208};
		constexpr File DISPLAY{{ARCHIVE + 0x1ce, 298192, 0x23ff3990}, 2760}; // the pictures of the game's own gauges
		constexpr File LETTERS{{ARCHIVE + 0x127, 232192, 0x93f24c1c}, 2758, 234112};
		constexpr File TEXTS{{ARCHIVE + 0x28b, 344414, 0xbe811b14}, 2769, 354938};

		/// One part of a floor's map: which rooms are where, and the pictures that they are parts of.
		struct MapSheet
		{
			u8 floor, part;
			u32 list, list_size, pictures, pictures_size;
		};
		constexpr MapSheet MAP_SHEETS[] = {
			{0, 1, 0, 608, 2048, 5760},
			{0, 4, 8192, 1248, 10240, 12272},
			{1, 1, 22528, 624, 24576, 6096},
			{1, 2, 30720, 816, 32768, 6656},
			{1, 3, 40960, 1072, 43008, 7200},
			{1, 4, 51200, 816, 53248, 11328},
			{2, 0, 65536, 2032, 67584, 10960},
			{2, 1, 79872, 3216, 83968, 14320},
			{2, 2, 98304, 2096, 102400, 9808},
			{2, 3, 112640, 2128, 116736, 12176},
			{2, 4, 129024, 1392, 131072, 9728},
			{3, 0, 141312, 1824, 143360, 9456},
			{3, 1, 153600, 1296, 155648, 8448},
			{3, 2, 165888, 848, 167936, 6752},
			{3, 3, 176128, 672, 178176, 6000},
			{3, 4, 184320, 608, 186368, 6416},
			{4, 0, 194560, 912, 196608, 6416},
			{4, 1, 204800, 880, 206848, 6496},
			{4, 2, 215040, 624, 217088, 5760},
			{4, 4, 223232, 928, 225280, 6928},
			{5, 0, 233472, 1376, 235520, 7312}, // from here on it is the house that they live in
			{6, 0, 243712, 1056, 245760, 6800},
			{7, 0, 253952, 656, 256000, 6272},
		};

		/// For each thing of the bag the sector of its picture within THINGS, and the number of its name.
		struct Thing
		{
			u16 sector;
			u8 name;
		};
		constexpr Thing BAG[TORMENTED_THINGS] = {
			{261, 0}, {281, 1}, {301, 2}, {320, 3}, {339, 4}, {359, 5}, {377, 6}, {395, 7}, {0, 11}, {0, 12}, {1088, 35}, {412, 9},
			{524, 41}, {524, 42}, {22, 13}, {39, 14}, {57, 15}, {39, 18}, {244, 22}, {204, 23}, {114, 25}, {188, 26}, {229, 27}, {447, 37},
			{626, 48}, {731, 56}, {745, 57}, {760, 58}, {845, 64}, {868, 65}, {1327, 85}, {1108, 86}, {1150, 87}, {1134, 89}, {910, 67},
			{925, 68}, {940, 69}, {955, 70}, {997, 73}, {1019, 74}, {1036, 75}, {1054, 76}, {1069, 77}, {429, 36}, {563, 45}, {608, 47},
			{487, 39}, {783, 60}, {810, 61}, {643, 49}, {659, 50}, {675, 51}, {691, 52}, {505, 40}, {581, 46}, {891, 66}, {978, 72},
			{1168, 78}, {1187, 79}, {1187, 116}, {1279, 38}, {464, 80}, {1207, 81}, {1231, 82}, {1255, 83}, {1303, 84}, {1231, 113},
			{1231, 113}, {1303, 115},
		};

		template <typename T>
		T At(Bytes from, size_t at)
		{
			T value{};
			if (at <= from.size() && from.size() - at >= sizeof(T))
				std::memcpy(&value, from.data() + at, sizeof(T));
			return value;
		}

		Bytes Cut(Bytes from, size_t at, size_t size = -1)
		{
			return at < from.size() ? from.subspan(at, std::min(size, from.size() - at)) : Bytes{};
		}

		/// One block of a packed file. It has bytes, and references to the last 4096 of them, which start out as 0.
		void Unpack(Bytes from, Buffer& to, size_t end)
		{
			std::array<u8, 4096> last{};
			u32 next = 0xfee;
			const auto put = [&](u8 value) {
				to.push_back(value);
				last[next] = value;
				next = (next + 1) & 0xfff;
			};
			for (size_t i = 0; to.size() < end && i < from.size();)
			{
				const u8 kinds = from[i++];
				for (u32 bit = 0; bit < 8 && to.size() < end; bit++)
				{
					if (kinds >> bit & 1)
					{
						if (i >= from.size())
							return;
						put(from[i++]);
						continue;
					}
					if (from.size() - i < 2)
						return;
					const u32 start = from[i] | (from[i + 1] & 0xf0) << 4, count = (from[i + 1] & 0xf) + 3;
					i += 2;
					for (u32 k = 0; k < count && to.size() < end; k++)
						put(last[(start + k) & 0xfff]);
				}
			}
		}

		/// A file of the game, unpacked if it is packed, up to about so many bytes.
		Buffer Unpacked(Bytes file, size_t most = 1 << 20)
		{
			constexpr u32 PACKED = 0x5353454c; // LESS
			if (At<u32>(file, 4) != PACKED)
				return Buffer(file.begin(), file.end());
			const size_t size = std::min<size_t>(At<u32>(file, 0), most);
			const u32 block = At<u32>(file, 8), blocks = At<u32>(file, 12);
			size_t from = At<u32>(file, 16);
			const u32 table = At<u32>(file, 20);
			if (block == 0 || block > 1 << 20 || blocks > 64)
				return {};
			Buffer bytes;
			bytes.reserve(size);
			for (u32 i = 0; i < blocks && bytes.size() < size; i++)
			{
				const bool packed = At<u16>(file, table + i * 4) != 0;
				const size_t end = std::min(size, bytes.size() + block);
				const u32 length = At<u16>(file, table + i * 4 + 2);
				const Bytes part = Cut(file, from, length ? length : end - bytes.size());
				if (packed)
					Unpack(part, bytes, end);
				else
					bytes.insert(bytes.end(), part.begin(), part.begin() + std::min(part.size(), end - bytes.size()));
				if (bytes.size() != end)
					return {};
				from += (part.size() + 15) & ~size_t(15);
			}
			return bytes;
		}

		struct Archive
		{
			const SectorReader& read;
			DiscFile data{};
			Buffer index{};

			Buffer Load(const File& file) const
			{
				if (index.empty())
					return Read(read, file.us);
				const u32 sector = At<u32>(index, 0x10fbc + file.entry * 4);
				const u32 size = file.translated_size ? file.translated_size : file.us.size;
				if (u64(sector) * 2048 + size > data.size || sector > ~data.sector)
					return {};
				if (!file.translated_size)
					return Read(read, {data.sector + sector, size, file.us.crc});
				// The English text and three sheets were repacked. The index gives the byte count above the packed flag.
				if ((At<u32>(index, 0x970c + file.entry * 4) >> 1) != size)
					return {};
				Buffer bytes(size);
				if (!read(data.sector + sector, bytes))
					return {};
				return bytes;
			}
		};

		/// One file of a sheet by its name, or nothing.
		Bytes FileOf(Bytes sheet, std::string_view name)
		{
			const u32 count = std::min(At<u32>(sheet, 8), 32u), base = At<u32>(sheet, 12);
			for (u32 i = 0; i < count; i++)
			{
				const Bytes entry = Cut(sheet, 16 + i * 32, 32);
				if (entry.size() == 32 && name.size() < 24 && !std::memcmp(entry.data(), name.data(), name.size()) && !entry[name.size()])
					return Cut(sheet, size_t(base) + At<u32>(entry, 24), At<u32>(entry, 28));
			}
			return {};
		}

		/// Where a part of a floor lies on the map of all of it. The game divides the world by 4 and turns north up.
		constexpr float MAP_UNIT = 4;

		/// The texts of the list of a sheet are 16 bytes each.
		std::string_view TextOf(Bytes list, u32 at)
		{
			const Bytes text = Cut(list, size_t(At<u32>(list, 8)) + at, 16);
			const auto* const first = reinterpret_cast<const char*>(text.data());
			return {first, static_cast<size_t>(std::find(first, first + text.size(), '\0') - first)};
		}

		/// A part of a picture that lies somewhere on the map.
		struct Laid
		{
			std::string_view name, picture;
			std::array<s32, 4> part{}; // left, top, width and height in the picture
			s32 x = 0, y = 0, number = 0; // the number is a door's
			s32 scale_x = 1024, scale_y = 1024, turned = 0, solid = 0;
		};

		/// Reads the list of a sheet: names, pictures and parts of them, and then where each part lies in the first picture of the film that
		/// the list stands for.
		std::vector<Laid> ReadList(Bytes list)
		{
			struct Part
			{
				s32 id;
				Laid laid;
			};
			std::vector<std::pair<s32, std::string_view>> pictures;
			std::vector<Part> parts;
			const Bytes words = Cut(list, At<u32>(list, 4));
			const size_t count = words.size() / 4;
			const auto word = [&](size_t i) { return At<s32>(words, i * 4); };

			// Records of a kind, how many numbers follow, and these.
			size_t i = 0;
			while (i + 1 < count && word(i + 1) >= 0 && word(i + 1) < 32 && !(word(i) == 2 && word(i + 1) == 0))
			{
				const s32 kind = word(i), size = word(i + 1);
				const size_t v = i + 2;
				if (kind == 0 && size == 2)
					pictures.emplace_back(word(v + 1), TextOf(list, word(v)));
				else if (kind == 4 && size == 11)
				{
					Laid laid;
					laid.name = TextOf(list, word(v + 7));
					const auto picture = std::ranges::find(pictures, word(v + 1), &std::pair<s32, std::string_view>::first);
					if (picture != pictures.end())
						laid.picture = picture->second;
					laid.part = {word(v + 2), word(v + 3), word(v + 4), word(v + 5)};
					parts.push_back({word(v), laid});
				}
				i = v + size;
			}

			// Then, after a few numbers of the film's own, what happens in its first picture.
			constexpr s32 PLACE = 16;
			while (i + 2 < count && !(word(i) == PLACE && word(i + 1) == 1 && word(i + 2) >= 1000))
				i++;
			std::vector<Laid> laid;
			bool known = false;
			while (i + 1 < count && word(i) > 2 && word(i + 1) >= 0 && word(i + 1) <= 8 && laid.size() < 512)
			{
				const size_t v = i + 2;
				switch (word(i))
				{
					case PLACE:
					{
						const auto part = std::ranges::find(parts, word(v), &Part::id);
						known = part != parts.end();
						if (known)
							laid.push_back(part->laid);
						break;
					}
					case 9:
						if (known)
							laid.back().x = word(v), laid.back().y = word(v + 1), laid.back().number = word(v + 2);
						break;
					case 10:
						if (known)
							laid.back().scale_x = word(v), laid.back().scale_y = word(v + 1);
						break;
					case 11:
						if (known)
							laid.back().solid = word(v);
						break;
					case 12:
						if (known)
							laid.back().turned = word(v);
						break;
				}
				i = v + word(i + 1);
			}
			return laid;
		}

		/// The number of the room that a part of a sheet belongs to, in the game's table of rooms, or -1. The names look like "R Rs205_r5_c".
		s32 RoomOf(Bytes rooms, std::string_view name)
		{
			const size_t digits = name.find_first_of("0123456789", 2), rest = name.find("_r");
			if (!name.starts_with("R ") || digits == name.npos || rest == name.npos || rest < digits)
				return -1;
			s32 area = 0, number = 0;
			std::from_chars(name.data() + digits, name.data() + rest, area);
			std::from_chars(name.data() + rest + 2, name.data() + name.size(), number);
			for (u32 i = 0; i < TORMENTED_ROOMS; i++)
			{
				const Bytes row = Cut(rooms, 32 + i * 12, 12);
				if (At<u16>(row, 0) == area && At<u8>(row, 2) == number)
					return i;
			}
			return -1;
		}

		bool PublishMaps(const Archive& archive, const Publish& publish)
		{
			const Buffer maps = archive.Load(MAPS), rooms = archive.Load(ROOMS_FILE), origins = archive.Load(ORIGINS_FILE);
			if (maps.empty() || rooms.empty() || origins.empty())
				return false;

			/// A part of a room's outline: the place in the pictures "walls" and "floors", and that on the map.
			struct Piece
			{
				float floor, room, left, top, width, height, x, y;
			};
			/// A sign on the map: its upper left corner, around which it is turned, and the rooms that it touches, or -1. Doors have a number.
			struct Sign
			{
				float floor, kind, number, x, y, width, height, turned;
				std::array<float, TORMENTED_SIGN_ROOMS> rooms;
			};
			std::vector<Piece> pieces;
			std::vector<Sign> signs;

			// The pictures of all sheets in one, side by side in rows.
			constexpr s32 WIDTH = 512;
			std::vector<u32> walls, floors;
			s32 next_x = 0, next_y = 0, row_height = 0;
			bool has_signs = false;
			for (const MapSheet& sheet : MAP_SHEETS)
			{
				const Buffer list = Unpacked(Cut(maps, sheet.list, sheet.list_size)), pictures = Unpacked(Cut(maps, sheet.pictures, sheet.pictures_size));
				float origin_x = 0, origin_y = 0;
				for (u32 i = 0; i < 28; i++)
				{
					const Bytes row = Cut(origins, 32 + i * 20, 20);
					if (At<u16>(row, 0) == sheet.floor && At<u16>(row, 2) == sheet.part)
						origin_x = At<float>(row, 4), origin_y = At<float>(row, 8);
				}

				struct Placed
				{
					std::string_view name;
					s32 x, y, width, height;
				};
				std::vector<Placed> placed;
				const size_t first_piece = pieces.size(), first_sign = signs.size();
				for (const Laid& laid : ReadList(list))
				{
					if (laid.solid == 0)
						continue;
					const auto [left, top, width, height] = laid.part;
					const s32 room = RoomOf(rooms, laid.name);
					if (room < 0)
					{
						constexpr std::pair<std::string_view, s32> kinds[] = {{"R door", TORMENTED_DOOR}, {"R savepoint", TORMENTED_SAVE_POINT}, {"R exit", TORMENTED_EXIT}};
						const auto kind = std::ranges::find(kinds, laid.name, &std::pair<std::string_view, s32>::first);
						if (kind == std::end(kinds))
							continue;
						const float wide = float(width) * laid.scale_x / 1024, high = float(height) * laid.scale_y / 1024;
						signs.push_back({float(sheet.floor), float(kind->second), float(laid.number), laid.x + origin_x, laid.y + origin_y, wide, high, float(laid.turned), {-1, -1, -1, -1}});
						continue;
					}
					auto there = std::ranges::find(placed, laid.picture, &Placed::name);
					if (there == placed.end())
					{
						const Bytes picture = FileOf(pictures, std::string(laid.picture) + ".tm2");
						const s32 wide = At<u16>(picture, 0x24), high = At<u16>(picture, 0x26);
						// Four bits a dot. 0 is outside of the rooms, 1 their floor, and the others are the walls.
						const size_t size = (size_t(wide) * high + 1) / 2;
						const Bytes dots = Cut(picture, 0x40, size);
						if (At<u8>(picture, 0x23) != 4 || wide > WIDTH || size == 0 || dots.size() != size)
							return false;
						if (next_x + wide > WIDTH)
							next_x = 0, next_y += row_height, row_height = 0;
						if (next_y + high > s32(walls.size() / WIDTH))
						{
							walls.resize(size_t(next_y + high) * WIDTH);
							floors.resize(walls.size());
						}
						for (s32 i = 0; i < wide * high; i++)
						{
							const u32 dot = dots[i / 2] >> (i % 2 * 4) & 0xf, to = (next_y + i / wide) * WIDTH + next_x + i % wide;
							walls[to] = dot > 1 ? 0xffffffff : 0x00ffffff;
							floors[to] = dot == 1 ? 0xffffffff : 0x00ffffff;
						}
						placed.push_back({laid.picture, next_x, next_y, wide, high});
						there = placed.end() - 1;
						next_x += wide;
						row_height = std::max(row_height, high);
					}
					if (left < 0 || top < 0 || width <= 0 || height <= 0 || width > there->width || height > there->height ||
						left > there->width - width || top > there->height - height)
						continue;
					pieces.push_back({float(sheet.floor), float(room), float(there->x + left), float(there->y + top), float(width), float(height), laid.x + origin_x, laid.y + origin_y});
				}

				// The game shows a sign as soon as one of the rooms that it touches is on the map.
				for (size_t i = first_sign; i < signs.size(); i++)
				{
					Sign& sign = signs[i];
					const bool across = sign.turned == 90;
					const float wide = across ? sign.height : sign.width, high = across ? sign.width : sign.height, x = across ? sign.x - wide : sign.x;
					auto next = sign.rooms.begin();
					for (size_t k = first_piece; k < pieces.size() && next != sign.rooms.end(); k++)
					{
						const Piece& piece = pieces[k];
						if (x < piece.x + piece.width && piece.x < x + wide && sign.y < piece.y + piece.height && piece.y < sign.y + high &&
							std::find(sign.rooms.begin(), next, piece.room) == next)
							*next++ = piece.room;
					}
				}
				if (!has_signs)
				{
					has_signs = PublishTim2(FileOf(pictures, "mapicon.tm2"), "signs", publish);
					if (!has_signs)
						return false;
				}
			}
			const s32 high = next_y + row_height;
			return publish("walls", WIDTH, high, -1, walls) && publish("floors", WIDTH, high, -1, floors) && PublishNumbers(publish, "rooms", pieces) &&
				   PublishNumbers(publish, "marks", signs);
		}

		/// A picture of the game's, for changing it before it goes to the page.
		struct Shot
		{
			s32 width = 0, height = 0;
			std::vector<u32> pixels;
		};
		Shot Developed(Bytes tim2)
		{
			Shot shot;
			PublishTim2(tim2, "", [&](const char*, int width, int height, int, const std::vector<u32>& pixels) {
				shot = {width, height, pixels};
				return true;
			});
			return shot;
		}

		/// The letters of the game's texts, three times as large, with smooth curves and sharp edges.
		bool PublishLetters(const Archive& archive, const Publish& publish)
		{
			constexpr s32 CELL = 24, COLUMNS = 21, ROWS = 6, LARGER = TORMENTED_LETTER / CELL;
			const Buffer file = Unpacked(archive.Load(LETTERS), 0x18000);
			const Shot from = Developed(Cut(file, At<u32>(file, 16)));
			if (from.width < CELL * COLUMNS || from.height < CELL * ROWS)
				return false;
			const Enlarge::Image image(from.width, from.height, from.pixels);
			constexpr s32 WIDTH = CELL * COLUMNS * LARGER, HEIGHT = CELL * ROWS * LARGER;
			std::vector<u32> pixels(WIDTH * HEIGHT);
			for (s32 y = 0; y < HEIGHT; y++)
			{
				for (s32 x = 0; x < WIDTH; x++)
				{
					const s32 left = x / TORMENTED_LETTER * CELL, top = y / TORMENTED_LETTER * CELL;
					const auto at = image.At((x + .5f) / LARGER - .5f, (y + .5f) / LARGER - .5f, left, top, left + CELL, top + CELL);
					pixels[y * WIDTH + x] = Enlarge::Pixel(1, 1, 1, Enlarge::Edge(at[3], LARGER));
				}
			}
			return publish("letters", WIDTH, HEIGHT, -1, pixels);
		}

		/// The names of the places, then those of the rooms in the order of their table, and those of the things. Each has a row with three of
		/// the game's letters to a number.
		bool PublishNames(const Archive& archive, const Publish& publish)
		{
			constexpr u32 PLACES = 0, ROOM_NAMES = 122, ITEMS = 86; // of the lists in the file with all texts
			const Buffer texts = archive.Load(TEXTS), rooms = archive.Load(ROOMS_FILE);
			if (texts.empty() || rooms.empty())
				return false;
			using Name = std::array<float, TORMENTED_NAME_PARTS>;
			std::vector<Name> names;
			const auto add = [&](u32 list, u32 number) {
				const Bytes text = Cut(texts, At<u32>(texts, size_t(At<u32>(texts, list * 4)) + number * 4));
				Name name{};
				for (u32 i = 0; i < TORMENTED_NAME_PARTS * 3 && i < text.size() && text[i] != 0xff; i++)
					name[i / 3] += static_cast<float>(text[i] << i % 3 * 8);
				names.push_back(name);
			};
			for (u32 i = 0; i < TORMENTED_PLACES; i++)
				add(PLACES, i);
			for (u32 i = 0; i < TORMENTED_ROOMS; i++)
				add(ROOM_NAMES, At<u16>(rooms, 32 + i * 12 + 6));
			for (const Thing& thing : BAG)
				add(ITEMS, thing.name);
			return PublishNumbers(publish, "names", names);
		}

		/// The pictures of all things in squares, TORMENTED_THING_COLUMNS in a row.
		bool PublishThings(const Archive& archive, const Publish& publish)
		{
			constexpr s32 SIDE = TORMENTED_THING, FROM = 256, WIDTH = SIDE * TORMENTED_THING_COLUMNS;
			constexpr s32 HEIGHT = SIDE * ((TORMENTED_THINGS + TORMENTED_THING_COLUMNS - 1) / TORMENTED_THING_COLUMNS);
			const Buffer files = archive.Load(THINGS);
			if (files.empty())
				return false;
			std::vector<u32> pixels(WIDTH * HEIGHT);
			for (u32 i = 0; i < TORMENTED_THINGS; i++)
			{
				const Shot from = Developed(Unpacked(Cut(files, BAG[i].sector * 2048)));
				if (from.width != FROM || from.height != FROM)
					return false;
				const Enlarge::Image image(FROM, FROM, from.pixels);
				for (s32 y = 0; y < SIDE; y++)
				{
					for (s32 x = 0; x < SIDE; x++)
					{
						// The mean of the dots that come together in this one.
						std::array<float, 4> sum{};
						const s32 left = x * FROM / SIDE, right = (x + 1) * FROM / SIDE, top = y * FROM / SIDE, bottom = (y + 1) * FROM / SIDE;
						for (s32 v = top; v < bottom; v++)
						{
							for (s32 u = left; u < right; u++)
							{
								for (s32 c = 0; c < 4; c++)
									sum[c] += image.pixels[v * FROM + u][c];
							}
						}
						const float covers = std::max(sum[3], 1e-6f);
						pixels[(i / TORMENTED_THING_COLUMNS * SIDE + y) * WIDTH + i % TORMENTED_THING_COLUMNS * SIDE + x] =
							Enlarge::Pixel(sum[0] / covers, sum[1] / covers, sum[2] / covers, sum[3] / ((right - left) * (bottom - top)));
					}
				}
			}
			return publish("things", WIDTH, HEIGHT, -1, pixels);
		}

		bool PublishArchive(const Archive& archive, const Publish& publish)
		{
			struct Sheet
			{
				const File& file;
				const char *name, *picture;
			};
			constexpr Sheet sheets[] = {
				{WALL, "wall", "cm_base_01.tm2"},
				{STATUS, "status", "status_cmn.tm2"},
				{PAPER, "paper", "mapbg.tm2"},
				{MENU, "words", "tpmn2_menu.tm2"},
			};
			for (const Sheet& sheet : sheets)
			{
				if (!PublishTim2(FileOf(Unpacked(archive.Load(sheet.file)), sheet.picture), sheet.name, publish))
					return false;
			}
			// The pictures of the display lie one behind the other, after a list of their places.
			constexpr u32 LENSES = 35;
			const Buffer display = Unpacked(archive.Load(DISPLAY));
			if (!PublishTim2(Cut(display, At<u32>(display, 16 + LENSES * 4)), "lenses", publish))
				return false;
			return PublishMaps(archive, publish) && PublishLetters(archive, publish) && PublishNames(archive, publish) && PublishThings(archive, publish);
		}

		bool PublishFatalFrame3(const SectorReader& read, s32, const Publish& publish)
		{
			return PublishArchive({read}, publish);
		}

		bool PublishProjectZero3(const SectorReader& read, s32, const Publish& publish)
		{
			const DiscFile directory = FindFile(read, "ZERO3.FHD");
			Archive archive{read, FindFile(read, "IMG_BD.BIN")};
			// Header and all size and sector entries, up to the file names.
			constexpr u32 length = 0x1886c;
			if (!directory.sector || directory.size < length || !archive.data.sector)
				return false;
			archive.index = Read(read, {directory.sector, length, 0x5ba11bb2});
			return !archive.index.empty() && PublishArchive(archive, publish);
		}

		// ---- The game ----

		struct Program
		{
			u32 mode, who, points, player, event;
			u32 people, counts, place, rooms, doors, door_states;
			u32 kind, abilities, stone, film, camera, candle, parts;
		};
		constexpr Program US = {
			0x325260, 0x325270, 0x325278, 0x32529c, 0x3252a5,
			0x32cf20, 0x326cb0, 0x3eec30, 0x36e640, 0x36b28c, 0x390ca4,
			0x3e5350, 0x370e68, 0x3e5238, 0x3e50b8, 0x3e5244, 0x36ffd8, 0x322fc0};
		constexpr Program EUROPE = {
			0x327550, 0x327560, 0x327568, 0x32758c, 0x327595,
			0x32f4a0, 0x328fe0, 0x3f16d0, 0x370fb0, 0x36dbe4, 0x39374c,
			0x3e7df0, 0x373820, 0x3e7cd8, 0x3e7b58, 0x3e7ce4, 0x372960, 0x3252b0};

		constexpr u32 PLAYING = 0x40000, PERSON_SIZE = 0x350;
		constexpr u32 FIRST_AREA = 101; // of the manor: those before are in the house
		constexpr s32 HOUSE_FLOORS = 3; // from its number of a floor to that of the sheet
		constexpr u32 OBSCURA = 8; // among the things: the camera of the dreams
		constexpr u32 LENS_SIZE = 22, LENSES_AT = 14, STORE_AT = 4, SPIRIT_AT = 0x48, FUNCTIONS_AT = 0x69;

		// The event bit is set while the game plays a scene of its own.
		template <const Program& p>
		bool ReadFatalFrame3(const Memory& m, Frame& f)
		{
			FatalFrame3Frame panel{f};
			if (m.Read(p.mode) != PLAYING || (m.Read<u8>(p.event) & 1))
				return false;
			const u32 who = m.Read<u8>(p.who), player = m.Object(p.player);
			if (who > 2 || player != p.people + who * PERSON_SIZE)
				return false;
			const s32 health = m.Read<s32>(player + 0xf8), capacity = m.Read<s32>(player + 0x100);
			if (capacity <= 0 || capacity > 100000 || health < 0 || health > capacity)
				return false;
			panel.pilot() = who;
			panel.health() = health;
			panel.capacity() = capacity;

			const float x = m.Read<float>(player + 0x10), z = m.Read<float>(player + 0x18), turn = m.Read<float>(player + 0x54);
			const s32 floor = m.Read<s32>(p.place + 4);
			const u32 rooms = m.Object(p.rooms), room = m.Object(p.place + 8);
			panel.room() = -1;
			panel.storey() = -1;
			if (rooms && m.Read(rooms + 8) == TORMENTED_ROOMS && m.Read(rooms + 12) == 12 && floor >= 0 && floor < s32(TORMENTED_FLOORS) &&
				std::abs(x) < 100000 && std::abs(z) < 100000 && std::abs(turn) < 100)
			{
				panel.storey() = floor;
				panel.east() = std::lround(x / MAP_UNIT * 10);
				panel.north() = std::lround(-z / MAP_UNIT * 10);
				panel.facing() = (std::lround(turn * 180 / std::numbers::pi_v<float>) % 360 + 360) % 360;
				const u32 row = room - rooms - 32;
				if (room > rooms && row % 12 == 0 && row / 12 < TORMENTED_ROOMS)
				{
					panel.room() = row / 12;
					// The house has the numbers of the manor's floors here, and sheets of its own on the disc.
					if (m.Read<u16>(room) < FIRST_AREA)
						panel.storey() = std::min<s32>(floor + HOUSE_FLOORS, TORMENTED_FLOORS - 1);
					panel.area() = std::min<u32>(m.Read<u8>(room + 5), TORMENTED_PLACES);
				}
				for (u32 i = 0; i < TORMENTED_ROOMS; i++)
				{
					// The game has a room on the map from the first visit on, or once it has shown it there.
					const u8 known = m.Read<u8>(rooms + 32 + i * 12 + 10);
					if (known & 0x10)
						panel.setRoomState(i, known & 1 ? 2 : known & 2 ? 1 : 0);
				}
				const u32 doors = m.Object(p.doors), count = m.Read(doors + 8), size = m.Read(doors + 12);
				for (u32 i = 0; doors && size == 0x40 && i < std::min(count, 200u); i++)
				{
					const u32 number = TormentedDoor(m.Read<u16>(doors + 32 + i * size + 14)), state = m.Read(p.door_states + i * 4);
					// Known once it has been tried. One of two sides that is locked makes the door a locked one.
					if (number < TORMENTED_DOORS && (state & 8))
						panel.setDoorState(number, panel.doorState(number) | (state & 7 ? 2 : 1));
				}
			}

			for (u32 i = 0; i < TORMENTED_THINGS; i++)
				panel.setQuantity(i, std::clamp<s32>(m.Read<s16>(p.counts + (who * TORMENTED_THINGS + i) * 2), 0, 255));
			panel.score() = std::clamp(m.Read<s32>(p.points), 0, 99999999);

			// Only the camera of the dreams has films, lenses and what each of the three can do with it.
			panel.held() = panel.tormentedFlash() = panel.tormentedStone() = -1;
			if (m.Read<s16>(p.counts + (who * TORMENTED_THINGS + OBSCURA) * 2) > 0 && m.Read<u8>(p.kind) == 0)
			{
				panel.held() = std::min<u32>(m.Read<u8>(p.film), 4);
				if (who == 0 && m.Read<u8>(p.abilities))
					panel.tormentedFlash() = m.Read<u16>(player + 0x268);
				if (who == 1 && m.Read<u8>(p.abilities + 2))
					panel.tormentedStone() = static_cast<s32>(std::fmin(std::fmax(m.Read<float>(p.stone), 0.f), 1.f) * 1000);
				if (who != 1)
				{
					// There is one place for a lens, and later there are three.
					const u32 slots = m.Read<s8>(p.camera + FUNCTIONS_AT) ? 3 : 1;
					panel.setLensSlots(slots);
					for (u32 i = 0; i < 3; i++)
					{
						const s32 lens = i < slots ? m.Read<s8>(p.camera + who * LENS_SIZE + LENSES_AT + i) : -1;
						panel.setLens(i, lens >= 0 && lens < 9 ? lens : 15);
					}
					// How much the orbs beside a lens can hold goes by the level of the camera's store.
					constexpr u8 STORES[][4] = {{2, 3, 4, 5}, {}, {1, 3, 5, 7}};
					panel.tormentedOrbs() = STORES[who][std::min<u32>(m.Read<u8>(p.camera + who * LENS_SIZE + STORE_AT), 3)];
					panel.tormentedSpirit() = std::clamp(m.Read<s32>(p.camera + SPIRIT_AT + who * 8), 0, panel.tormentedOrbs() * 100);
				}
			}
			const u32 candle = m.Object(p.candle);
			if (candle && m.Read(candle + 0x10) && m.Read(candle + 0x14))
			{
				const float left = m.Read<float>(candle + 0x1c);
				panel.tormentedCandle() = left > 70 ? 4 : left > 30 ? 3 : left > 10 ? 2 : left > 0 ? 1 : 0;
			}
			return true;
		}

		/// All parts of the game's display are in one table of the program that nothing writes to, 32 bytes each. One of these is how solid
		/// the part is, which the game multiplies with how far the gauge has faded in.
		template <const Program& p>
		std::vector<Switch> FatalFrame3Switches(const Memory& m)
		{
			constexpr u32 PART_SIZE = 32, SOLID = 0x1c;
			struct Gauge
			{
				Item item;
				u32 first, last;
			};
			// What the finder shows for aiming stays: its circle, the marks in it, the light above it and all that a photo brings.
			constexpr Gauge gauges[] = {
				{Item::Health, 0, 11}, // Miku's bar for the stone has one frame with that for health
				{Item::Ammunition, 12, 29}, // the flashes, and the digits for the film too
				{Item::Ammunition, 62, 66}, // the film
				{Item::Ammunition, 241, 246}, // and its name
				{Item::Weapon, 193, 216}, // the lenses with their orbs
			};
			constexpr auto words = [&] {
				constexpr u32 count = [&] {
					u32 sum = 0;
					for (const Gauge& gauge : gauges)
						sum += gauge.last - gauge.first + 1;
					return sum;
				}();
				std::array<Switch, count> all{};
				u32 next = 0;
				for (const Gauge& gauge : gauges)
				{
					for (u32 i = gauge.first; i <= gauge.last; i++)
						all[next++] = {Bit(gauge.item), p.parts + i * PART_SIZE + SOLID, 0xff, 0, 0x80};
				}
				return all;
			}();
			return FixedSwitches(m, words);
		}
	} // namespace

	constexpr Panel FatalFrame3Panel = {
		.read = ReadFatalFrame3<US>,
		.memory = {},
		.disc = PublishFatalFrame3,
		.switches = FatalFrame3Switches<US>,
	};
	constexpr Panel ProjectZero3Panel = {
		.read = ReadFatalFrame3<EUROPE>,
		.memory = {},
		.disc = PublishProjectZero3,
		.switches = FatalFrame3Switches<EUROPE>,
	};
} // namespace GamePanels

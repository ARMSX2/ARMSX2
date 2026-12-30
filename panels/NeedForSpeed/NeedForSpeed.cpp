// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Need for Speed: Underground 2 and Need for Speed: Most Wanted, the US discs and the European ones. The programs of a game have the same code
// and their values at other addresses.

#include "GamePanels/NeedForSpeedFrame.h"
#include "GamePanels/NeedForSpeed.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <map>
#include <numbers>
#include <optional>
#include <string_view>
#include <vector>

namespace GamePanels
{
	using namespace NeedForSpeed;

	namespace NeedForSpeed
	{
		// In the font's table: 16 bytes for each character. Its code, its size, its place in the texture, and how far it is
		// moved from the pen's place and from the top of the line.
		static constexpr u32 LETTER_SIZE = 16, LETTER_TABLE = 0x80, MOST_LETTERS = 500;

		bool GatherLetters(const Font& font, Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const u32 list = Follow(memory, font.list) + font.list.address;
			u32 at = m.Object(list);
			for (int i = 0; i < 20 && at && at != list && !m.Text(m.Object(at + 0x1c), font.name); i++)
				at = m.Object(at);
			if (!at || !m.Text(m.Object(at + 0x1c), font.name))
				return false;
			const auto& [table_name, form_texture, form_size, form_pixels] = font.form;
			const u32 texture = m.Object(at + form_texture), table = m.Object(at + form_texture + 4), count = table ? m.Read<u16>(table + 10) : 0;
			const u32 pixels = texture ? m.Object(texture + form_pixels) : 0, palette = texture ? m.Object(texture + form_pixels + 4) : 0;
			const u32 look = texture + form_size, width = m.Read<u16>(look), height = m.Read<u16>(look + 2), depth = m.Read<u8>(look + 6);
			const u32 size = width * height * depth / 8;
			if (!pixels || !palette || m.Read(table) != table_name || count > MOST_LETTERS || (depth != 4 && depth != 8) ||
				(width != 128 && width != 256 && width != 512) || height < 64 || height > 512 || height % 64 || memory.size() - pixels < size)
				return false;

			const auto add = [&](u32 from, u32 bytes) { data.insert(data.end(), memory.begin() + from, memory.begin() + from + bytes); };
			add(look, 8); // its size and its depth
			for (const char character : font.characters)
			{
				u32 letter = table + LETTER_TABLE;
				const u32 end = letter + count * LETTER_SIZE;
				while (letter < end && m.Read<u16>(letter) != static_cast<u8>(character))
					letter += LETTER_SIZE;
				if (letter < end)
					add(letter, LETTER_SIZE);
				else
					data.insert(data.end(), LETTER_SIZE, 0); // the font does not have it
			}
			add(pixels, size);
			add(palette, 4 << depth);
			return true;
		}

		void Enlarge(const Area<const float>& ink, s32 k, s32 move, s32 lower, const Area<u32>& to)
		{
			const auto of_shape = [&](s32 x, s32 y) { return x < 0 || y < 0 || x >= ink.width || y >= ink.height ? 0 : ink.first[y * ink.stride + x]; };
			for (s32 y = 0; y < to.height; y++)
			{
				for (s32 x = 0; x < to.width; x++)
				{
					const float across_at = (x + 0.5f) / k - 0.5f - move, down_at = (y + 0.5f) / k - 0.5f - lower;
					const s32 x0 = static_cast<s32>(std::floor(across_at)), y0 = static_cast<s32>(std::floor(down_at));
					if (x0 < -2 || y0 < -2 || x0 > ink.width || y0 > ink.height)
						continue;
					const auto weights = [](float t) {
						return std::array{(1 - t) * (1 - t) * (1 - t) / 6, (3 * t * t * t - 6 * t * t + 4) / 6,
							(-3 * t * t * t + 3 * t * t + 3 * t + 1) / 6, t * t * t / 6};
					};
					const auto by_x = weights(across_at - x0), by_y = weights(down_at - y0);
					float covered = 0;
					for (s32 j = 0; j < 4; j++)
					{
						for (s32 l = 0; l < 4; l++)
							covered += by_y[j] * by_x[l] * of_shape(x0 - 1 + l, y0 - 1 + j);
					}
					const float edge = k == 1 ? covered : std::clamp((covered - 0.42f) * k * 1.4f + 0.5f, 0.0f, 1.0f);
					to.first[y * to.stride + x] |= static_cast<u32>(std::lround(edge * 255)) << 24;
				}
			}
		}

		bool DrawLetters(const Font& font, Bytes data, const Publish& publish)
		{
			const u32 letters = static_cast<u32>(font.characters.size()), head = 8 + letters * LETTER_SIZE;
			const u32 size = data.size() < head ? 0 : Word(&data[0]), depth = size ? data[6] : 0, width = size & 0xffff, height = size >> 16;
			const u32 bytes = width * height * depth / 8;
			if (!size || data.size() != head + bytes + (4 << depth))
				return false;
			// How much of each pixel is letter. An outline is black.
			std::vector<float> ink;
			const Texture texture = {"font", static_cast<int>(width), static_cast<int>(height), static_cast<int>(depth), Layout::Upload, 0, 0};
			const auto keep = [&](const char*, int, int, int, const std::vector<u32>& pixels) {
				for (const u32 pixel : pixels)
					ink.push_back(static_cast<float>(pixel >> 24) * static_cast<float>(pixel >> 8 & 0xff) / (255.0f * 255));
				return true;
			};
			if (!Decode(texture, data.subspan(head, bytes), data.subspan(head + bytes), keep))
				return false;

			const s32 k = font.larger, across = font.columns * font.width * k;
			const s32 down = (static_cast<s32>(letters) + font.columns - 1) / font.columns * font.height * k;
			std::vector<u32> sheet(across * down, 0x00ffffff);
			for (u32 i = 0; i < letters; i++)
			{
				const u8* letter = &data[8 + i * LETTER_SIZE];
				const s32 w = letter[2], h = letter[3], left = letter[4] | letter[5] << 8, top = letter[6] | letter[7] << 8;
				const s32 move = std::max<s32>(static_cast<s8>(letter[9]), 0), lower = static_cast<s8>(letter[10]) - font.top;
				if (left + w > static_cast<s32>(width) || top + h > static_cast<s32>(height))
					continue;
				u32* cell = &sheet[i / font.columns * font.height * k * across + i % font.columns * font.width * k];
				Enlarge({&ink[top * width + left], static_cast<s32>(width), w, h}, k, move, lower, {cell, across, font.width * k, font.height * k});
			}
			return publish(font.picture, across, down, -1, sheet);
		}

		/// Bytes, and copies of what came before. A flag says which of the two is next, and another one how a copy is written.
		static bool UnpackCopies(Bytes from, size_t size, Buffer& to)
		{
			size_t at = 0;
			u32 copies = 1, longer = 1;
			const auto next = [&]() { return at < from.size() ? from[at++] : u8(0); };
			while (to.size() < size)
			{
				if (at >= from.size())
					return false;
				if (copies == 1)
					copies = next() | 0x100;
				if (longer == 1)
					longer = next() | 0x100;
				if (copies & 1)
				{
					const u32 a = next(), b = next();
					const u32 count = longer & 1 ? (a >> 4 << 8 | b) + 3 : (a & 31) + 3;
					const u32 back = longer & 1 ? (a & 15) + 1 : (a >> 5 << 8 | b) + 17;
					if (back > to.size() || to.size() + count > size)
						return false;
					for (u32 i = 0; i < count; i++)
						to.push_back(to[to.size() - back]);
					longer >>= 1;
				}
				else
				{
					to.push_back(next());
				}
				copies >>= 1;
			}
			return true;
		}

		/// Huffman's codes for bytes. One of them stands for a run of the last byte, for one that has no code, or for the end.
		static bool UnpackCodes(Bytes from, size_t size, Buffer& to)
		{
			size_t bit = 0;
			const auto bits = [&](u32 count) {
				u32 value = 0;
				for (; count; count--, bit++)
					value = value << 1 | (bit / 8 < from.size() ? from[bit / 8] >> (7 - bit % 8) & 1 : 0);
				return value;
			};
			const auto number = [&]() {
				u32 length = 2;
				while (length < 20 && !bits(1))
					length++;
				return bits(length) + (1u << length) - 4;
			};
			if (bits(16) != 0x30fb || bits(24) != size)
				return false;
			const u32 other = bits(8);

			// How many codes there are of each length, until none is left over.
			std::array<u32, 16> counts{};
			u32 lengths = 0, used = 0, all = 0;
			do
			{
				if (lengths == counts.size())
					return false;
				counts[lengths] = number();
				used = used * 2 + counts[lengths];
				all += counts[lengths++];
				if (used > 1u << lengths || all > 256)
					return false;
			} while (used != 1u << lengths);

			// The bytes in the order of their codes, each as how many of those not yet named it is behind the last one.
			std::array<bool, 256> named{};
			std::array<u8, 256> bytes{};
			u8 last = 255;
			for (u32 i = 0; i < all; i++)
			{
				u32 skip = number() + 1;
				if (skip > 256 - i)
					return false;
				while (skip)
					skip -= !named[++last];
				named[last] = true;
				bytes[i] = last;
			}

			while (bit / 8 < from.size())
			{
				u32 code = 0, first = 0, index = 0, length = 0;
				for (; length < lengths; length++)
				{
					code = code << 1 | bits(1);
					if (code - first < counts[length])
						break;
					index += counts[length];
					first = (first + counts[length]) << 1;
				}
				if (length == lengths)
					return false;
				const u8 byte = bytes[index + code - first];
				if (byte != other)
				{
					to.push_back(byte);
				}
				else if (const u32 run = number())
				{
					if (to.empty() || run > size)
						return false;
					to.insert(to.end(), run, u8(to.back()));
				}
				else if (bits(1))
				{
					return to.size() == size;
				}
				else
				{
					to.push_back(bits(8));
				}
				if (to.size() > size)
					return false;
			}
			return false;
		}

		bool Unpack(Bytes from, size_t size, Buffer& to)
		{
			constexpr u32 copies = 0x5a4c444a, codes = 0x46465548;
			if (from.size() < PACKED_HEAD || size > 1 << 24)
				return false;
			to.clear();
			to.reserve(size);
			const u32 kind = Word(&from[0]);
			from = from.subspan(PACKED_HEAD);
			return kind == copies ? UnpackCopies(from, size, to) : kind == codes && UnpackCodes(from, size, to);
		}

		Buffer ReadFile(const SectorReader& read, u32 name)
		{
			struct Entry
			{
				u32 name, volume, sector, all_sector, size, checksum;
			};
			const DiscFile list = FindFile(read, "NFS/ZDIR.BIN");
			Buffer table(list.size);
			if (list.size < sizeof(Entry) || list.size > 1 << 20 || !read(list.sector, table))
				return {};
			for (size_t at = 0; at + sizeof(Entry) <= table.size(); at += sizeof(Entry))
			{
				Entry entry;
				std::memcpy(&entry, &table[at], sizeof(entry));
				if (entry.name != name)
					continue;
				char volume[24];
				std::snprintf(volume, sizeof(volume), "NFS/ZZDATA%u.BIN", entry.volume % 100);
				const DiscFile files = FindFile(read, volume);
				if (!files.size || entry.size == 0 || entry.size > 8 << 20 || u64(entry.sector) * 2048 + entry.size > files.size)
					return {};
				Buffer file(entry.size);
				return read(files.sector + entry.sector, file) ? file : Buffer();
			}
			return {};
		}

		/// The part of the file with this number, which can be in a part of a part.
		static Bytes FindPart(Bytes file, u32 number, int deeper = 4)
		{
			while (file.size() >= 8)
			{
				const u32 kind = Word(&file[0]), size = Word(&file[4]);
				constexpr u32 has_parts = 0x80000000;
				if (size > file.size() - 8)
					return {};
				const Bytes part = file.subspan(8, size);
				if (kind == number)
					return part;
				if (const Bytes inner = kind & has_parts && deeper ? FindPart(part, number, deeper - 1) : Bytes(); !inner.empty())
					return inner;
				file = file.subspan(8 + size);
			}
			return {};
		}

		Buffer ReadTexture(Bytes file, u32 name, int width, int height, int depth)
		{
			struct Entry
			{
				u32 name, at, packed, size, unused[2];
			};
			// Each is in blocks, which say where they belong.
			struct Block
			{
				u32 mark, size, packed, at, unused[2];
			};
			constexpr u32 list = 0x33310003, mark = 0x55441122;
			const size_t pixels = size_t(width) * height * depth / 8, wanted = pixels + (size_t(4) << depth);
			for (Bytes entries = FindPart(file, list); entries.size() >= sizeof(Entry); entries = entries.subspan(sizeof(Entry)))
			{
				Entry entry;
				std::memcpy(&entry, &entries[0], sizeof(entry));
				if (entry.name != name)
					continue;
				if (entry.at > file.size() || entry.packed > file.size() - entry.at || entry.size < wanted || entry.size > 1 << 20)
					return {};
				Buffer whole(entry.size), block;
				for (Bytes from = file.subspan(entry.at, entry.packed); from.size() > sizeof(Block);)
				{
					Block head;
					std::memcpy(&head, &from[0], sizeof(head));
					if (head.mark != mark || head.packed <= sizeof(Block) || head.packed > from.size() || head.at > whole.size() ||
						head.size > whole.size() - head.at || !Unpack(from.subspan(sizeof(Block), head.packed - sizeof(Block)), head.size, block))
						return {};
					std::ranges::copy(block, whole.begin() + head.at);
					from = from.subspan(head.packed);
				}
				whole.resize(wanted); // the palette follows the pixels, and then the texture's description
				return whole;
			}
			return {};
		}

		constexpr u32 SIGN_PALETTE = 16 * 4;

		bool GatherSigns(const SignSheet& sheet, Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			const u32 size = sheet.size, bytes = size * size / 2;
			for (const Sign& sign : sheet.signs)
			{
				const u32 at = sign.description + sheet.moved, pixels = m.Object(at + 0x44), palette = m.Object(at + 0x48);
				const bool is_there = m.Text(at + 0x4d, sign.name) && m.Read(at + 0x1c) == (size << 16 | size) && m.Read<u8>(at + 0x22) == 4;
				// Both are smaller than what there always is after such an address.
				if (!is_there || !pixels || !palette)
					return false;
				data.insert(data.end(), memory.begin() + pixels, memory.begin() + pixels + bytes);
				data.insert(data.end(), memory.begin() + palette, memory.begin() + palette + SIGN_PALETTE);
			}
			return !data.empty();
		}

		bool DrawSigns(const SignSheet& signs, Bytes data, const Publish& publish)
		{
			const s32 size = signs.size, cell = size * signs.larger, across = SIGN_COLUMNS * cell;
			const u32 bytes = size * size / 2;
			const Texture texture = {"sign", size, size, 4, Layout::Upload, 0, 0};
			const s32 count = static_cast<s32>(data.size() / (bytes + SIGN_PALETTE)), rows = (count * 2 + SIGN_COLUMNS - 1) / SIGN_COLUMNS;
			std::vector<u32> sheet(across * cell * rows, 0x00ffffff);
			for (s32 i = 0; i < count; i++, data = data.subspan(bytes + SIGN_PALETTE))
			{
				std::vector<float> white, whole;
				const auto keep = [&](const char*, int, int, int, const std::vector<u32>& pixels) {
					for (const u32 pixel : pixels)
					{
						whole.push_back(static_cast<float>(pixel >> 24) / 255);
						white.push_back(whole.back() * static_cast<float>(pixel >> 8 & 0xff) / 255);
					}
					return true;
				};
				if (!Decode(texture, data.first(bytes), data.subspan(bytes, SIGN_PALETTE), keep))
					return false;
				const auto draw = [&](const std::vector<float>& ink, s32 place) {
					u32* to = &sheet[place / SIGN_COLUMNS * cell * across + place % SIGN_COLUMNS * cell];
					Enlarge({ink.data(), size, size, size}, signs.larger, 0, 0, {to, across, cell, cell});
				};
				draw(white, i);
				draw(whole, count + i);
			}
			return count && publish(signs.picture, across, cell * rows, -1, sheet);
		}
	} // namespace NeedForSpeed

	namespace
	{
		/// The map of a race has the course in white, and nothing else that is as bright. The box around it goes to the page in the
		/// form that a course of the later games has: a row for the finish, which stands for a course that is whole, and one for a
		/// road, here from one corner to the other. Nothing for a map without a course.
		bool PublishCourse(const Publish& publish, const std::vector<u32>& city, s32 width)
		{
			constexpr u32 white = 240;
			s32 left = width, top = width, right = -1, bottom = -1;
			for (s32 y = 0; y < width; y++)
			{
				for (s32 x = 0; x < width; x++)
				{
					const u32 pixel = city[y * width + x];
					if (std::min({pixel & 255, pixel >> 8 & 255, pixel >> 16 & 255}) < white)
						continue;
					left = std::min(left, x);
					right = std::max(right, x);
					top = std::min(top, y);
					bottom = std::max(bottom, y);
				}
			}
			const auto part = [&](s32 pixel) { return (static_cast<float>(pixel) / width - 0.5f) * ROAD_MAP; };
			const std::vector<std::array<float, 4>> rows = {{0, 0, 0, 1}, {part(left), -part(bottom + 1), part(right + 1), -part(top)}};
			return right < left || PublishNumbers(publish, "course", rows);
		}

		// ---- Underground 2 ------------------------------------------------------------------------------------------------

		namespace Underground2
		{
			/// Where a program has its values.
			struct Program
			{
				u32 state; // what the game is doing
				u32 mode; // 1 is the career
				u32 track; // its number, and then what the race on it is like
				u32 options; // the unit, and whether the small map turns in races and around the city
				u32 goal; // the place on the map that he has chosen, and whether he has
				u32 bank;
				u32 pursuit; // whether he has to stay close to somebody
				u32 way, way_state, roads; // to the goal
				u32 packs; // the textures it has loaded
				u32 minimap, drifters, clock;
				u32 track_data; // the pointers to the track's description and to its turnings
				u32 cars, player, manager, race; // pointers to records
				u32 display_kind; // the functions of the display's record

				constexpr u32 RaceKind() const { return track + 0x14; }
				constexpr u32 OneWay() const { return track + 0x18; }
				constexpr u32 Players() const { return track + 0x24; }
			};
			constexpr Program US = {
				.state = 0x5216f4, .mode = 0x510d50, .track = 0x548600, .options = 0x4fb4e8, .goal = 0x4fb430, .bank = 0x4f9a64, .pursuit = 0x4f3518,
				.way = 0x4ae460, .way_state = 0x4acd84, .roads = 0x52e0dc, .packs = 0x56fa58, .minimap = 0x5711dc, .drifters = 0x571f38,
				.clock = 0x5725e0, .track_data = 0x573458, .cars = 0x5737e0, .player = 0x573848, .manager = 0x5738f0, .race = 0x573a28,
				.display_kind = 0x475758,
			};
			constexpr Program EUROPE = {
				.state = 0x5174f4, .mode = 0x506b50, .track = 0x53e400, .options = 0x4f12e8, .goal = 0x4f1230, .bank = 0x4ef864, .pursuit = 0x4e9318,
				.way = 0x4a4260, .way_state = 0x4a2b84, .roads = 0x523edc, .packs = 0x565858, .minimap = 0x566fec, .drifters = 0x567d50,
				.clock = 0x5683f8, .track_data = 0x569210, .cars = 0x569598, .player = 0x569600, .manager = 0x5696a8, .race = 0x5697e0,
				.display_kind = 0x46b890,
			};

			/// The game's memory, and the places in it that depend on the program.
			struct Guest : Memory
			{
				const Program& at;
			};

			constexpr s32 NEVER = INT32_MAX; // a time that is not set

			/// The game takes some kinds of races from either of two words.
			bool Either(const Guest& m, u32 a, u32 b) { return m.Read(a) != 0 || m.Read(b) != 0; }
			bool IsDrift(const Guest& m) { return Either(m, m.at.track + 0x44, m.at.race - 0x24); }
			bool IsShortTrack(const Guest& m) { return Either(m, m.at.track + 0x58, m.at.race - 0x1c); }
			bool IsPointsRace(const Guest& m) { return m.Read(m.at.RaceKind()) == 7; }

			/// The display of a drag has a dial of its own, with a light for the moment to shift, in place of the usual one.
			bool IsDrag(const Guest& m, u32 display) { return !m.Object(display + 0x10) && m.Object(display + 0x2c); }

			struct Records
			{
				u32 player, car, display, result;
			};

			/// The records of the one player, while he drives.
			std::optional<Records> FindPlayer(const Guest& m)
			{
				// What the game is doing: 6 is the city, with its races and films. Two players would have half a screen each.
				if (m.Read(m.at.state) != 6 || m.Read(m.at.Players()) != 1)
					return {};
				Records r{};
				r.player = m.Object(m.at.player);
				r.car = r.player ? m.Object(r.player + 4) : 0;
				r.display = r.player ? m.Object(r.player + 0x9c0) : 0;
				if (!r.car || !r.display || m.Read(r.car + 0x18) != r.player || m.Read(r.display + 0x7c) != m.at.display_kind)
					return {};
				r.result = m.Object(r.car + 0x1c);
				if (!r.result || m.Read(r.result) != r.car)
					return {};
				// The game works out what it displays from its state, for each frame. This is set whenever he drives, also
				// with every gauge turned off in the options, and not in films, menus and messages.
				constexpr u32 driving = 0x40000;
				const u32 manager = m.Object(m.at.manager);
				if (!(m.Read(r.player + 0x260) & driving) || !manager || m.Read(manager) != 4)
					return {};
				return r;
			}

			bool ReadCar(const Guest& m, u32 car, Frame& f)
			{
				NeedForSpeedFrame panel{f};
				const u32 dial = m.Object(car + 0x998), model = m.Object(car + 0x20);
				const float speed = std::abs(m.Read<float>(car + 0x448)), revs = m.Read<float>(dial ? dial + 0x58 : car + 0x458);
				const float red = m.Read<float>(model + 0x1f4), most = m.Read<float>(model + 0x1f8);
				const s32 gear = m.Read<s32>(car + 0x44c);
				if (!model || !(speed < 200) || !(revs >= 0 && revs < 20000) || !(red > 0 && red < 20000) || !(most > 0 && most < 20000) ||
					gear < 0 || gear > 8)
					return false;
				panel.miles() = m.Read<u8>(m.at.options) != 1;
				panel.speed() = static_cast<s32>(speed * (panel.miles() ? METRES_TO_MILES : METRES_TO_KILOMETRES));
				panel.gear() = gear == 0 ? 0 : gear == 1 ? NEUTRAL : gear - 1;
				panel.revs() = static_cast<s32>(revs);
				panel.redLine() = static_cast<s32>(red);
				// The game has four dials.
				panel.dialEnd() = most >= 9000 && red >= 8500 ? 10000 : most >= 8000 && red >= 7500 ? 9000 : most >= 7000 && red >= 6500 ? 8000 : 7000;
				if (red > panel.dialEnd())
					return false;

				// Both in the clock's ticks. While he uses it, only the start of that is kept.
				const s32 bottle = m.Read<s32>(car + 0x46c), since = m.Read<s32>(car + 0x478);
				const s64 left = s64(m.Read<s32>(car + 0x474)) - (since && since != NEVER ? s64(m.Read<s32>(m.at.clock)) - since : 0);
				panel.nitrous() = -1;
				if (bottle > 0 && bottle != NEVER && !IsDrift(m) && !IsShortTrack(m))
					panel.nitrous() = static_cast<s32>(std::clamp<s64>(left * 1000 / bottle, 0, 2000));

				// The simulation, in its full form. Other cars have a simpler one.
				const u32 body = m.Read(car + 0x28) == 1 ? m.Object(car + 0x34) : 0, engine = body ? m.Object(body + 0x48) : 0;
				const float pressure = engine ? m.Read<float>(engine + 0x9c) : 0;
				panel.turbo() = engine && m.Read<float>(engine + 0x98) > 0 && std::abs(pressure) <= 1.5f;
				if (panel.turbo())
					panel.boost() = std::lround(pressure * 1000);
				return true;
			}

			s32 Milliseconds(s32 ticks) { return ticks > 0 && ticks != NEVER ? ticks / TICKS : NO_TIME; }

			/// Points count in a drift, not who is in front. The game has a list of all drivers there with the best one first.
			s32 RankInADrift(const Guest& m, u32 car)
			{
				u32 entry = m.Object(m.at.drifters);
				for (s32 rank = 1; rank <= 8 && entry && entry != m.at.drifters; rank++, entry = m.Object(entry))
				{
					if (m.Read(entry + 8) == m.Read<u16>(car + 10))
						return rank;
				}
				return 0;
			}

			/// The rank, laps and times of a race, and the table of its cars.
			void ReadRace(const Guest& m, const Records& r, Frame& f)
			{
				NeedForSpeedFrame panel{f};
				const u32 race = m.Object(m.at.race), kind = m.Read(m.at.RaceKind());
				if (!race || !kind)
					return;
				const s32 cars = m.Read<s32>(race + 0x24), rank = IsDrift(m) ? RankInADrift(m, r.car) : m.Read<s8>(r.result + 10);
				if (cars > 1 && cars <= 8 && rank >= 1 && rank <= cars)
				{
					panel.shown() |= SHOWS_RANK;
					panel.rank() = rank;
					panel.cars() = cars;
				}
				const s32 laps = m.Read<s32>(race + 0xbe8), lap = m.Read<s8>(r.result + 9);
				const float covered = m.Read<float>(r.result + 0x14);
				panel.covered() = -1;
				if (m.Read(m.at.OneWay()) != 0)
				{
					if (covered < 10)
						panel.covered() = static_cast<s32>(std::clamp(covered, 0.0f, 1.0f) * 100);
				}
				else if (laps > 0 && laps < 100 && lap >= 0 && lap < 100 && !IsPointsRace(m))
				{
					panel.shown() |= SHOWS_LAP;
					panel.lap() = std::min(lap + 1, laps);
					panel.laps() = laps;
				}
				const s32 first = m.Read<s8>(race + 0xbf6), last = m.Read<s8>(race + 0xbf7);
				if (first < 0 || first > 4 || last < 0 || last > 4)
					return;
				panel.shown() |= SHOWS_CLOCK;
				const s32 start = m.Read<s32>(r.result + 0x30 + first * 4);
				panel.lapTime() = start && start != NEVER ? std::max(Milliseconds(m.Read<s32>(m.at.clock) - start), 0) : 0;
				if (panel.laps() > 1)
				{
					panel.shown() |= SHOWS_BEST;
					panel.bestLap() = Milliseconds(m.Read<s32>(r.result + 0x6c + last * 4));
				}

				// The game's own table, which it keeps up only while it shows it. In a drift it has points instead of times.
				const u32 board = m.Object(r.display + 0x38);
				constexpr u32 table = 0x800000;
				if (!board || !(m.Read(board + 0x18) & table) || IsDrift(m))
					return;
				const s32 rows = std::min({m.Read<s32>(board + 0x170), panel.cars(), BOARD_ROWS});
				for (s32 i = 0; i < rows; i++)
				{
					const u32 index = m.Read(board + 0x158 + i * 4), row = board + 0x20 + index * 0x34;
					if (index >= 6 || m.Read<s32>(row) != i + 1)
						break;
					const u32 slot = panel.board()++;
					CopyName(m, row + 12, f, slot);
					// It has no time for one who is out, nor in the races that are about something else.
					const u32 racer = m.Object(race + 0xbd0 + i * 4);
					panel.gap(slot) = IsPointsRace(m) || !racer || m.Read<u16>(racer + 0x10) ? BOARD_NO_GAP : m.Read<s32>(row + 8) / TICKS;
					panel.owner(slot) = i + 1 == panel.rank();
				}
			}

			/// The number of the map that the game has loaded, which is that of the track. Its races show their course in it.
			u32 MapNumber(const Guest& m, u32 track)
			{
				const u32 number = m.Read(m.at.track);
				return number >= 1000 && number < 10000 && m.Read<u16>(track + 0x8a) == number ? number : 0;
			}

			/// A car in the race or in the city that the game's map shows, or 0.
			u32 FindRival(const Guest& m, u32 id)
			{
				const u32 cars = m.Object(m.at.cars);
				const s32 count = cars ? std::clamp(m.Read<s32>(cars + 0x18), 0, 24) : 0;
				for (s32 i = 0; i < count; i++)
				{
					const u32 car = m.Object(cars + 0x1c + i * 4);
					if (car && m.Read<u16>(car + 10) == id)
						return m.Read<u8>(car + 0x570) && !m.Read(car + 0x9c8) ? car : 0;
				}
				return 0;
			}

			/// The way over the game's network of roads to the goal that the player has chosen. A road is a row of points, and at
			/// some of them a turning leads to a point of another road, each for one direction. The game keeps the first and the
			/// last point, and of what is between them only the turnings it comes by, with a bit on those to take. Empty when the
			/// points do not lead there.
			std::vector<Spot> FollowRoute(const Guest& m)
			{
				const u32 route = m.at.way;
				constexpr u32 point_size = 0x38, turning_size = 0x20;
				struct Point
				{
					s32 road, index;
					bool operator==(const Point&) const = default;
				};
				struct Turning
				{
					Point from, to;
					u32 kind;
					bool Turns() const { return kind >> 23 & 1; } // the way goes on against the order of the points, or with it again
				};
				const u32 turnings = m.Object(m.at.track_data + 4), turning_count = m.Read(m.at.track_data + 8);
				const s32 passed = m.Read<s8>(route + 0xb9);
				if (m.Read(m.at.way_state) != 2 || !turnings || turning_count > 0x2000 || passed < 0 || passed > 64)
					return {};

				const auto road = [&](s32 number) { return number >= 0 && number < 0x800 ? m.Object(m.at.roads + number * 4) : 0; };
				const auto address = [&](Point p) { return road(p.road) + 0x8c + p.index * point_size; };
				const auto exists = [&](Point p) { return road(p.road) && p.index >= 0 && p.index < m.Read<s16>(road(p.road) + 0x34); };
				const auto point = [&](u32 pointer) {
					const s32 number = pointer ? static_cast<s32>(m.Read(pointer + 0xc) & 0x7ff) : -1;
					return Point{number, static_cast<s32>(pointer - road(number) - 0x8c) / static_cast<s32>(point_size)};
				};
				const auto turning = [&](u32 number) {
					const u32 at = turnings + number * turning_size;
					return Turning{{m.Read<s16>(at + 10), m.Read<s16>(at + 6)}, {m.Read<s16>(at + 8), m.Read<s16>(at + 4)}, m.Read(at + 12)};
				};
				const Point start = point(m.Object(route)), goal = point(m.Object(route + 4));
				if (!exists(start) || !exists(goal))
					return {};

				// The direction it starts in is not kept.
				for (const bool forward : {false, true})
				{
					std::vector<Spot> way;
					Point at = start;
					bool with = forward;
					s32 next = 0;
					for (int step = 0; step < 1000 && exists(at); step++)
					{
						way.push_back({m.Read<float>(address(at)), m.Read<float>(address(at) + 4)});
						std::optional<Turning> taken;
						for (; next < passed && !taken; next++)
						{
							const u16 entry = m.Read<u16>(route + 0x38 + next * 2);
							const Turning t = turning(entry & 0x1fff);
							if ((entry & 0x1fff) >= turning_count || t.from != at)
								break;
							if (entry & 0x2000)
								taken = t;
						}
						if (!taken && next == passed && at == goal)
							return way;
						// Where a road ends in another one, the game does not count it as a turning.
						for (u32 i = 0; i < 2 && !taken; i++)
						{
							const u32 number = m.Read<u16>(address(at) + 0x1c + i * 2);
							const Turning t = number < turning_count ? turning(number) : Turning{};
							if (number < turning_count && (t.kind & 15) == 2 && with != static_cast<bool>(t.kind >> 18 & 1))
								taken = t;
						}
						if (taken)
						{
							with ^= taken->Turns();
							at = taken->to;
						}
						else
						{
							at.index += with ? 1 : -1;
						}
					}
				}
				return {};
			}

			/// The part of it that is still ahead of the player, with as many points as there is room for.
			void ReadRoute(const Guest& m, const Square& map, float east, float north, Frame& f)
			{
				NeedForSpeedFrame panel{f};
				std::vector<Spot> way = FollowRoute(m);
				if (way.size() < 2 || !std::ranges::all_of(way, [](const Spot& p) { return IsPlace(p.east, p.north); }))
					return;
				size_t nearest = 0;
				Spot place = way[0];
				for (size_t i = 0; i + 1 < way.size(); i++)
				{
					const Spot on = Spot::Nearest({east, north}, way[i], way[i + 1]);
					if (on.Distance({east, north}) < place.Distance({east, north}))
					{
						nearest = i;
						place = on;
					}
				}
				way.erase(way.begin(), way.begin() + nearest);
				way[0] = place;
				const std::vector<Spot> thin = Thin(way, RoadFrame::ROUTE_POINTS);
				panel.route() = static_cast<s32>(thin.size());
				for (size_t i = 0; i < thin.size(); i++)
					panel.routePoint(i) = map.Pack(thin[i].east, thin[i].north);
			}

			/// How far the small map is turned. The player chooses in the game's options whether it turns with his car or has the north
			/// on top, once for races and once for driving around.
			s32 MapTurn(const Guest& m, u32 car)
			{
				constexpr u8 turns = 2;
				const float heading = m.Read<u16>(car + 0x424) * std::numbers::pi_v<float> / 32768;
				return m.Read<u8>(m.at.options + (m.Read(m.at.RaceKind()) ? 1 : 2)) == turns ? TurnToward(std::cos(heading), std::sin(heading)) : 0;
			}

			/// Where he is on the map, and what the game marks on its own.
			void ReadMap(const Guest& m, u32 car, Frame& f)
			{
				NeedForSpeedFrame panel{f};
				// A drag has no map. Around the city there always is one, but the game makes it anew when there are other signs to show, and
				// has none for a frame. That only takes the signs away.
				const u32 minimap = m.Object(m.at.minimap), track = m.Object(m.at.track_data);
				if (!minimap && m.Read(m.at.RaceKind()))
					return;
				const Square map{m.Read<float>(track + 0xac), m.Read<float>(track + 0xb0), m.Read<float>(track + 0xb4)};
				const float east = m.Read<float>(car + 0x50), north = m.Read<float>(car + 0x54);
				if (!map.IsSane() || !IsPlace(east, north) || !(panel.scene() = static_cast<s32>(MapNumber(m, track))))
					return;
				panel.east() = map.East(east);
				panel.north() = map.North(north);
				// It counts from the east, against the clock.
				panel.facing() = (450 - m.Read<u16>(car + 0x424) * 360 / 65536) % 360;
				panel.turned() = MapTurn(m, car);

				// In the kinds' own numbers. The rest are the player and the line where a race starts, which the map's picture has.
				constexpr RoadMark kinds[] = {RoadMark::Rival, RoadMark::Rival, RoadMark::Showcase, RoadMark::SafeHouse, RoadMark::Paint,
					RoadMark::Body, RoadMark::Audio, RoadMark::Performance, RoadMark::CarLot, RoadMark::Circuit, RoadMark::Drag,
					RoadMark::StreetX, RoadMark::Drift, RoadMark::Sprint, RoadMark::League, RoadMark::OffRoad};
				constexpr u32 first = 3, player = 4, first_place = 5, first_event = 12, last = 18;
				static_assert(std::size(kinds) == last - first + 1);
				const bool guided = m.Read(m.at.goal + 12) != 0;
				if (guided && !panel.board())
					ReadRoute(m, map, east, north, f);
				const s32 most = panel.board() ? BOARD_AT / MARKER_SIZE : panel.route() ? ROUTE_AT / MARKER_SIZE : MARKER_COUNT;
				const float goal_east = m.Read<float>(m.at.goal), goal_north = m.Read<float>(m.at.goal + 4);
				const bool chase = m.Read(m.at.mode) == 1 && m.Read(m.at.pursuit) != 0; // then the others are not on the map

				u32 item = minimap ? m.Object(minimap) : 0;
				for (int i = 0; i < 110 && item && item != minimap; i++, item = m.Object(item))
				{
					const u32 look = m.Object(item + 0x1c), kind = look ? m.Read(look + 4) : 0;
					const u32 image = look ? m.Object(look) : 0, drawn = image ? m.Object(image + 0x2c) : 0;
					// The game puts away here what it does not show now.
					constexpr float away = 512;
					if (kind < first || kind == player || kind > last || !drawn || m.Read<float>(drawn + 0x20) == away)
						continue;
					u32 colour = 0; // blue comes first
					for (int c = 2; c >= 0; c--)
						colour = colour << 8 | std::clamp(m.Read<s32>(drawn + c * 4), 0, 255);
					if (kind < first_place)
					{
						if (const u32 rival = chase ? 0 : FindRival(m, m.Read(item + 8)))
							AddMark(f, most, map, m.Read<float>(rival + 0x50), m.Read<float>(rival + 0x54), kinds[kind - first], colour, 0);
						continue;
					}
					const float item_east = m.Read<float>(item + 12), item_north = m.Read<float>(item + 16);
					u32 flags = kind >= first_event && m.Read(image + 0x24) == 0xb90f50bb ? ROAD_DONE : 0; // the name of a cross
					if (guided && std::abs(item_east - goal_east) < 2 && std::abs(item_north - goal_north) < 2)
						flags |= ROAD_GOAL;
					AddMark(f, most, map, item_east, item_north, kinds[kind - first], colour, flags);
				}
			}

			template <const Program& P>
			bool Read(const Memory& memory, Frame& f)
			{
				NeedForSpeedFrame panel{f};
				const Guest m{memory, P};
				const std::optional<Records> records = FindPlayer(m);
				if (!records || !ReadCar(m, records->car, f))
					return false;
				panel.money() = m.Read(m.at.mode) == 1 ? m.Read<s32>(m.at.bank) : -1;
				if (panel.money() < -1 || panel.money() > 99'999'999)
					return false;
				ReadRace(m, *records, f);
				ReadMap(m, records->car, f);
				return true;
			}

			/// Each gauge has the bits that it shows for, which the game sets once and then only compares with those of the moment.
			/// It does that when a bit has changed since the last time. So with each switch the gauge's bits among the last ones are
			/// made different, and a bit that no gauge has among the wanted ones. The game writes both anew in its next frame.
			template <const Program& P>
			std::vector<Switch> Switches(const Memory& memory)
			{
				const Guest m{memory, P};
				struct Gauge
				{
					u32 items, place, high, bits;
				};
				constexpr u32 dial = Bit(Item::Speed);
				// The page has no table of the points in a drift.
				const u32 table = Bit(Item::Rank) | (IsDrift(m) ? Bit(Item::Other) : 0);
				const u32 player = m.Read(m.at.Players()) == 1 ? m.Object(m.at.player) : 0, display = player ? m.Object(player + 0x9c0) : 0;
				if (!display || m.Read(display + 0x7c) != m.at.display_kind)
					return {};
				// The dial of a drag stays, for its light.
				const Gauge gauges[] = {
					{dial, 0x10, 0, 0x10000060}, {dial, 0x14, 0, 0x10000060}, // the turbo has a dial of its own
					{dial, 0x20, 1, 0x40000}, // the nitrous
					{Bit(Item::Rank) | (IsDrag(m, display) ? Bit(Item::Times) : 0), 0x18, 0, 0x200},
					{Bit(Item::Lap) | Bit(Item::Times), 0x34, 0, 0x508},
					{table, 0x38, 0, 0x800000},
					{Bit(Item::Money), 0x78, 1, 0x80000},
					{Bit(Item::Map), 0x54, 0, 1},
				};
				constexpr u32 nobody = 0x40000000; // a bit that no gauge has and the game never sets
				std::vector<Switch> switches;
				for (const Gauge& g : gauges)
				{
					const u32 gauge = m.Object(display + g.place);
					if (!gauge)
						continue; // it has only those that go with the race
					const u32 word = gauge + 0x10 + g.high * 4, bits = m.Read(word);
					if ((bits != g.bits && bits != nobody) || m.Read(gauge + 0x10 + (g.high ^ 1) * 4))
						return {};
					const u32 last = display + g.high * 4, wanted = player + 0x260;
					switches.push_back({g.items, word, 0xffffffff, nobody, g.bits, bits == nobody, gauge + 8,
						{{{last, g.bits, ~m.Read(wanted + g.high * 4) & g.bits}, {wanted, nobody, nobody}}}});
				}
				return switches;
			}

			/// The city with its roads. The game keeps it in memory while it shows its small map.
			constexpr Texture CITY = {"city", 512, 512, 8, Layout::Upload, 0, 0};
			constexpr u32 PIXELS = 512 * 512, PALETTE = 256 * 4;

			template <const Program& P>
			bool GatherMap(Bytes memory, Buffer& data)
			{
				const Memory m{memory};
				char name[16];
				std::snprintf(name, sizeof(name), "TRACKMAP%u", m.Read(P.track) % 100000);
				const u32 entry = FindPackedTexture(m, P.packs, name);
				if (!entry || m.Read(entry + 0x44) != (512 << 16 | 512) || m.Read<u8>(entry + 0x4a) != 8)
					return false;
				const u32 pixels = m.Object(entry + 0x70), palette = m.Object(entry + 0x74);
				if (!pixels || !palette || memory.size() - pixels < PIXELS)
					return false;
				data.assign(memory.begin() + pixels, memory.begin() + pixels + PIXELS);
				data.insert(data.end(), memory.begin() + palette, memory.begin() + palette + PALETTE);
				return true;
			}

			/// The game draws it without its alpha, which is 0.
			bool DrawMap(Bytes data, const Publish& publish)
			{
				return Decode(CITY, data.first(PIXELS), data.subspan(PIXELS),
					[&](const char* name, int width, int height, int tile, std::vector<u32> pixels) {
						for (u32& pixel : pixels)
							pixel |= 0xff000000;
						return publish(name, width, height, tile, pixels) && PublishCourse(publish, pixels, width);
					});
			}

			template <const Program& P>
			constexpr Drawing MAP = {GatherMap<P>, DrawMap};
			template <const Program& P>
			constexpr Texture TEXTURES[] = {{"city", 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &MAP<P>}};
			template <const Program& P>
			constexpr Panel PANEL = {.read = Read<P>, .memory = TEXTURES<P>, .switches = Switches<P>};
		} // namespace Underground2

		// ---- Most Wanted --------------------------------------------------------------------------------------------------

		namespace MostWanted
		{
			/// How much farther on than the US program another one has its values, the functions of its gauges and those of its player.
			struct Moved
			{
				u32 values = 0, gauges = 0, player = 0;
			};
			constexpr Moved US = {}, BLACK = {0, 0x10, 0x10}, EUROPE = {0x300, 0x190, 0x2a0}, EUROPE_2 = {0x600, 0x4a8, 0x5b0};

			/// The game's memory. The addresses here are those of the US program. What pointers lead to is read as it is.
			struct Program : Memory
			{
				const Moved& moved;

				template <typename T = u32>
				T Own(u32 address) const
				{
					return Read<T>(address + moved.values);
				}
				u32 OwnObject(u32 address) const { return Object(address + moved.values); }
			};
			constexpr u32 PROFILE = 0x56f0ec, RACE = 0x570dfc;

			/// The game's records of its own gauges. It gives them their values for every frame, also while they are not to be
			/// seen, so all that the panel shows of the car and the race comes from there.
			struct Gauge
			{
				u32 place; // of its address in the record of the display
				u32 functions; // the address of its functions, for each a different one
				u32 bits; // what it shows for
				bool high = false; // which half of its 64 bits these are

				/// A bit in the same half that no gauge has and the game never sets.
				constexpr u32 Nobody() const { return high ? 0x10000000 : 1; }
			};
			constexpr Gauge SPEED = {0x2e4, 0x4e1908, 0x8000000}, REVS = {0x2e8, 0x4e18d8, 2}, TURBO = {0x300, 0x4e1048, 0x80020000};
			constexpr Gauge BOTTLE = {0x308, 0x4e1998, 0x80000800}, SLOW = {0x30c, 0x4e1968, 0x40000}, HEAT = {0x2fc, 0x4e22d8, 0x40004000};
			constexpr Gauge RACE_DATA = {0x31c, 0x4e1858, 0x4000000}, TABLE = {0x320, 0x4e17e8, 0x18}, SMALL_MAP = {0x344, 0x4e1a98, 0x40010000};
			constexpr Gauge CHASE = {0x324, 0x4e1168, 0x100000}, COST = {0x2f4, 0x4e22a0, 0x1000}, MILESTONES = {0x328, 0x4e1768, 4, true};

			/// The display of a drag has this dial in place of the usual one, a light for the moment to shift, and no map or table.
			constexpr Gauge DRAG_REVS = {0x2ec, 0x4e0f80, 2};

			/// One of them, or 0 when it is not there. In a game that everything is won in, the milestones write over others.
			u32 Find(const Program& m, u32 display, const Gauge& g)
			{
				const u32 gauge = m.Object(display + g.place), half = gauge + 0x10 + g.high * 4, bits = gauge ? m.Read(half) : 0;
				return gauge && m.Read(gauge + 0x24) == g.functions + m.moved.gauges && (bits == g.bits || bits == g.Nobody()) && !m.Read(half ^ 4) ? gauge : 0;
			}

			bool IsDrag(const Program& m, u32 display) { return !m.Object(display + REVS.place) && m.Object(display + DRAG_REVS.place); }

			struct Records
			{
				u32 player, display;
			};

			/// The records of the one player, while there is a display for him.
			std::optional<Records> FindPlayer(const Program& m)
			{
				const u32 players = m.OwnObject(0x5754e0), first = m.Own(0x5754e8) == 1 && players ? m.Object(players) : 0;
				if (!first || m.Read(first + 4) != 0x4fc610 + m.moved.player)
					return {};
				const u32 player = first - 0xb0, access = m.Object(player + 0xfc), display = access ? m.Object(access) : 0;
				if (!display || m.Read(display + 0x10) != display || m.Read(display + 0x14) != 0x4e1ac0 + m.moved.gauges)
					return {};
				return Records{player, display};
			}

			/// The part of an object that is for one of its uses, by the number of that. 0 when it has none.
			u32 Part(const Program& m, u32 object, u32 number)
			{
				const u32 list = m.Object(object), begin = list ? m.Object(list + 4) : 0, end = list ? m.Object(list + 8) : 0;
				for (u32 at = begin; at < end && at < begin + 100 * 8; at += 8)
				{
					if (m.Read(at) == number)
						return m.Object(at + 4);
				}
				return 0;
			}

			/// Where one of the cars is, and which way it heads. All have a list of their own by what they are.
			struct Car
			{
				float east, north, height, east_ahead, north_ahead;
			};

			std::optional<Car> FindCar(const Program& m, u32 car)
			{
				// The world's first axis goes to the south, its third one to the east.
				const u32 body = m.Object(car + 0xe0), move = body ? m.Object(body + 0xa0) : 0, state = move ? m.Object(move) : 0;
				const Car c{m.Read<float>(state + 0x18), -m.Read<float>(state + 0x10), m.Read<float>(state + 0x14),
					m.Read<float>(state + 0xa8), -m.Read<float>(state + 0xa0)};
				return state && IsPlace(c.east, c.north) ? std::optional(c) : std::nullopt;
			}

			bool ReadCar(const Program& m, u32 display, Frame& f)
			{
				NeedForSpeedFrame panel{f};
				const u32 speed_gauge = Find(m, display, SPEED), profile = m.OwnObject(PROFILE);
				const u32 revs_gauge = Find(m, display, IsDrag(m, display) ? DRAG_REVS : REVS), options = profile ? m.Object(profile + 0x1c) : 0;
				if (!speed_gauge || !revs_gauge || !options)
					return false;
				const u32 engine = revs_gauge + (IsDrag(m, display) ? 0x64 : 0x5c);
				const float speed = std::abs(m.Read<float>(speed_gauge + 0x50)), revs = m.Read<float>(engine);
				const float red = m.Read<float>(engine + 4), most = m.Read<float>(engine + 8);
				const s32 gear = m.Read<s32>(engine + 12);
				if (!(speed < 200) || !(revs >= 0 && revs < 20000) || !(red > 0 && red < 20000) || !(most > 0 && most < 20000) ||
					gear < 0 || gear > 9)
					return false;
				panel.miles() = m.Read<u8>(options + 0x44) != 1;
				panel.speed() = static_cast<s32>(speed * (panel.miles() ? METRES_TO_MILES : METRES_TO_KILOMETRES));
				panel.gear() = gear == 0 ? 0 : gear == 1 ? NEUTRAL : gear - 1;
				panel.revs() = static_cast<s32>(revs);
				panel.redLine() = static_cast<s32>(red);
				panel.dialEnd() = most < 7000 ? 7000 : most < 8000 ? 8000 : most < 9000 ? 9000 : 10000;
				if (red > panel.dialEnd())
					return false;

				const auto part = [&](const Gauge& which, u32 value) {
					const u32 gauge = Find(m, display, which);
					const float full = gauge ? m.Read<float>(gauge + value) : -1;
					return full >= 0 ? static_cast<s32>(std::min(full, 1.0f) * 1000) : -1;
				};
				panel.nitrous() = part(BOTTLE, 0x40);
				panel.slowMotion() = part(SLOW, 0x40);
				// In pounds per square inch, up to 20 of them.
				const u32 turbo = m.Read(display + 0x2e0) ? Find(m, display, TURBO) : 0;
				const float pressure = turbo ? m.Read<float>(turbo + 0x44) / 20 : 0;
				panel.turbo() = turbo && std::abs(pressure) <= 1.5f;
				if (panel.turbo())
					panel.boost() = std::lround(pressure * 1000);
				return true;
			}

			/// Which kind of race it is, in the game's own numbers, or -1 outside of one.
			enum Kind : s32
			{
				NO_RACE = -1,
				SPRINT = 0,
				CIRCUIT = 1,
				DRAG = 2,
				KNOCKOUT = 3,
				TOLLBOOTH = 4,
				SPEED_TRAPS = 5,
			};

			/// The text that a description in the game's database has under a key, or else the one it is derived from.
			/// 0 when none of them has it.
			u32 FindText(const Program& m, u32 description, u32 key)
			{
				for (int i = 0; i < 10 && description; i++, description = m.Object(description + 0x10))
				{
					const u32 entries = m.Object(description), size = m.Read(description + 8) ? std::min(m.Read(description + 4), 512u) : 0;
					for (u32 e = 0; e < size && entries; e++)
					{
						const u32 entry = entries + e * 12;
						const u8 form = m.Read<u8>(entry + 11);
						constexpr u8 list = 0x02, relative = 0x10, here = 0x20;
						if (m.Read(entry) != key || (form & list))
							continue;
						// It can begin at any address.
						if (form & here)
							return m.Read(entry + 4);
						return m.Read(m.Read(entry + 4) + (form & relative ? m.Read(description + 0x18) : 0));
					}
				}
				return 0;
			}

			s32 FindRace(const Program& m)
			{
				const u32 status = m.OwnObject(RACE), race = status ? m.Object(status + 0x1c40) : 0;
				if (!race || m.Read(status + 0x1c38) != 1)
					return NO_RACE;
				if (const u32 own = m.Object(race))
					return m.Read<s8>(own + 0x2b);
				const u32 event = m.Object(race + 4), text = event ? FindText(m, m.Object(event + 4), 0x0f6bcde1) : 0;
				constexpr std::string_view names[] = {"p2p", "circuit", "drag", "knockout", "tollbooth", "speedtrap", "checkpointrace",
					"cashgrab", "challenge", "speedtrapjump", "milestonejump"};
				for (s32 i = 0; i < static_cast<s32>(std::size(names)) && text; i++)
				{
					if (m.Text(text, names[i]))
						return i;
				}
				return NO_RACE;
			}

			void ReadRace(const Program& m, u32 display, Frame& f)
			{
				NeedForSpeedFrame panel{f};
				const s32 kind = FindRace(m);
				const u32 data = kind >= 0 ? Find(m, display, RACE_DATA) : 0;
				if (!data)
					return;
				const s32 cars = m.Read<s32>(data + 0x40), laps = m.Read<s32>(data + 0x44), rank = m.Read<s32>(data + 0x48);
				const s32 lap = m.Read<s32>(data + 0x4c);
				const float time = m.Read<float>(data + 0x50), covered = m.Read<float>(data + 0x58);
				panel.covered() = -1;
				if (kind == TOLLBOOTH)
				{
					const s32 passed = m.Read<s32>(data + 0x5c), all = m.Read<s32>(data + 0x60);
					if (all > 0 && all < 100 && passed >= 0 && passed <= all)
					{
						panel.gate() = passed;
						panel.gates() = all;
					}
				}
				else if (rank >= 1 && rank <= cars && cars <= 8)
				{
					panel.shown() |= SHOWS_RANK;
					panel.rank() = rank;
					panel.cars() = cars;
				}
				if (kind == SPRINT || kind == TOLLBOOTH || kind == SPEED_TRAPS || IsDrag(m, display))
				{
					panel.covered() = static_cast<s32>(std::clamp(covered, 0.0f, 100.0f));
				}
				else if (lap >= 1 && lap <= laps && laps < 100)
				{
					panel.shown() |= SHOWS_LAP;
					panel.lap() = lap;
					panel.laps() = laps;
				}
				// In a race to the tollbooths it is what is left.
				if (time >= 0 && time < 36000)
				{
					panel.shown() |= SHOWS_CLOCK;
					panel.lapTime() = std::lround(time * 1000);
				}

				const u32 table = kind == TOLLBOOTH || IsDrag(m, display) ? 0 : Find(m, display, TABLE);
				const s32 rows = table ? std::min(m.Read<s32>(table + 0x40), 4) : 0, own = m.Read<s32>(table + 0x48);
				const float length = m.Read<float>(m.OwnObject(RACE) + 0x4768) * (panel.miles() ? 3.2808f : 1);
				if (rows < 2 || own < 0 || own >= rows || !(length >= 0 && length < 1000000))
					return;
				const auto row = [&](s32 i) { return table + 0x50 + i * 0x80; };
				for (s32 i = 0; i < rows; i++)
				{
					const u32 slot = panel.board()++;
					CopyName(m, row(i), f, slot);
					// The game has other words for one who is out, and speeds in the race of the speed traps.
					const float gap = (m.Read<float>(row(own) + 0x10) - m.Read<float>(row(i) + 0x10)) * length / 100;
					const bool out = m.Read(row(i) + 0x78) || m.Read(row(i) + 0x7c);
					panel.gap(slot) = kind == SPEED_TRAPS || out || !(std::abs(gap) < 1000000) ? BOARD_NO_GAP : static_cast<s32>(std::lround(gap));
					panel.owner(slot) = i == own;
				}
			}

			void ReadChase(const Program& m, u32 display, Frame& f)
			{
				NeedForSpeedFrame panel{f};
				const u32 heat = Find(m, display, HEAT);
				// The first is what it was before he changed cars, or 0.
				const float level = !heat ? 0 : m.Read<float>(heat + 0x44) > 0 ? m.Read<float>(heat + 0x44) : m.Read<float>(heat + 0x48);
				panel.heat() = level > 0 && level < 20 ? static_cast<s32>(level * 1000) : 0;

				const u32 chase = Find(m, display, CHASE);
				if (!chase || !m.Read(chase + 0x40))
					return;
				const float caught = m.Read<float>(chase + 0x4c), time = m.Read<float>(chase + 0x58);
				const float left = m.Read<float>(chase + 0x5c), whole = m.Read<float>(chase + 0x60);
				const s32 all = m.Read<s32>(chase + 0x64) - (m.Read(chase + 0x74) != 0), wrecked = m.Read<s32>(chase + 0x68);
				const s32 damaged = m.Read<s32>(chase + 0x6c);
				const float backup = m.Read<float>(chase + 0x50);
				if (!(std::abs(caught) <= 1.01f) || !(time >= 0 && time < 360000) || all < 0 || all > 999 || wrecked < 0 || wrecked > 9999 ||
					damaged < 0 || damaged > 9999)
					return;
				panel.chase() = caught <= -1 ? ROAD_COOLDOWN : ROAD_CHASE;
				panel.chaseTime() = std::lround(time * 1000);
				panel.police() = all;
				panel.wrecked() = wrecked;
				panel.damaged() = damaged;
				if (backup > 0 && backup < 3600)
					panel.backup() = static_cast<s32>(backup * 1000);
				panel.caught() = std::clamp(static_cast<s32>(caught * 1000), -1000, 1000);
				if (panel.chase() == ROAD_COOLDOWN && whole > 0 && left >= 0)
					panel.hidden() = static_cast<s32>(std::clamp(1 - left / whole, 0.0f, 1.0f) * 1000);
				panel.bounty() = std::max(m.Read<s32>(chase + 0x78), 0);
				// The game works the cost out from its counts and shows it for a while when it has grown.
				const u32 cost = Find(m, display, COST);
				panel.cost() = cost ? std::max(m.Read<s32>(cost + 0x44), 0) : 0;

				// What he can reach in a chase. The names are numbers that the game makes from texts, in the order of the kinds.
				const u32 board = Find(m, display, MILESTONES);
				constexpr u32 names[] = {0xcdf36fc2, 0x33fa23a, 0x5392e4fd, 0x2377e50d, 0x4fc942ca, 0xfd989a3a, 0xeb45f99d, 0x850a64bc, 0xa61cac24};
				const s32 rows = board && m.Read(board + 0x40) ? m.Read<s32>(board + 0x4c) : 0;
				for (s32 i = 0; i < rows && rows <= NeedForSpeedFrame::MILESTONES; i++)
				{
					const u32 row = board + 0x58 + i * 0x18, number = m.Read(row + 16);
					const auto kind = static_cast<RoadMilestone>(number);
					const float goal = m.Read<float>(row + 8), done = m.Read<float>(row + 12);
					if (number >= std::size(names) || m.Read(row + 4) != names[number] || !(goal > 0 && goal < 100000000) || !(std::abs(done) < 100000000))
						continue;
					const bool is_time = kind == RoadMilestone::Evasion || kind == RoadMilestone::Length;
					const float so_far = kind == RoadMilestone::Evasion && done == 0 ? std::max(goal - time, 0.0f) : std::clamp(done, 0.0f, goal);
					const u32 slot = panel.milestones()++;
					panel.setMilestone(slot, number);
					panel.setReached(slot, m.Read(row + 20));
					panel.progress(slot) = std::lround(so_far * (is_time ? 1000 : 1));
					panel.target(slot) = std::lround(goal * (is_time ? 1000 : 1));
				}
			}

			/// The description of the track, by its number.
			u32 FindTrack(const Program& m)
			{
				const s32 number = m.Own<s16>(0x59f6c8), count = std::clamp(m.Own<s32>(0x58b214), 0, 64);
				const u32 tracks = m.OwnObject(0x58b210);
				for (s32 i = 0; i < count && tracks; i++)
				{
					if (m.Read<s16>(tracks + i * 0x120 + 0x8a) == number)
						return tracks + i * 0x120;
				}
				return 0;
			}

			constexpr u32 PIECES = 0x56e1b4, PIECES_ACROSS = 8, PIECE_COUNT = PIECES_ACROSS * PIECES_ACROSS;

			/// The map's pieces, which the game keeps packed until it needs them, or 0 while it does not have all of them.
			u32 FindPieces(const Program& m)
			{
				const u32 pieces = m.OwnObject(PIECES);
				return pieces && m.Read(pieces) == PIECE_COUNT ? pieces : 0;
			}

			/// Which map it is: each race has its own.
			s32 MapNumber(const Program& m)
			{
				const u32 pieces = FindPieces(m);
				u32 number = 2166136261;
				for (u32 i = 0; pieces && i < 64; i++)
				{
					const u8 letter = m.Read<u8>(pieces + 8 + i);
					if (!letter)
						return static_cast<s32>(number >> 1 | 1);
					number = (number ^ letter) * 16777619;
				}
				return 0;
			}

			/// How far the small map is turned. The player chooses in the game's options whether it turns with his car or has the north
			/// on top, once for races and once for driving around. The game itself starts with the one for races.
			s32 MapTurn(const Program& m, const Car& car)
			{
				const u32 options = m.Object(m.OwnObject(PROFILE) + 0x1c), game = m.OwnObject(RACE);
				const bool racing = game && m.Read(game + 0x1c40);
				return m.Read<u8>(options + (racing ? 0x45 : 0x46)) ? TurnToward(car.east_ahead, car.north_ahead) : 0;
			}

			void ReadMap(const Program& m, const Records& r, Frame& f)
			{
				NeedForSpeedFrame panel{f};
				const u32 track = FindTrack(m), own = m.Object(r.player + 0xa0);
				const std::optional<Car> car = own && Find(m, r.display, SMALL_MAP) ? FindCar(m, own - 0x50) : std::nullopt;
				// The game counts from the map's lower edge here.
				const float size = m.Read<float>(track + 0xb4);
				const Square map{m.Read<float>(track + 0xac), m.Read<float>(track + 0xb0) + size, size};
				const s32 number = MapNumber(m);
				if (!track || !car || !map.IsSane() || !number)
					return;
				panel.scene() = number;
				panel.east() = map.East(car->east);
				panel.north() = map.North(car->north);
				if (car->east_ahead || car->north_ahead)
					panel.facing() = (static_cast<s32>(std::lround(std::atan2(car->east_ahead, car->north_ahead) * 57.29578f)) + 360) % 360;
				panel.turned() = MapTurn(m, *car);

				// What is far away fades on the game's own map, until there is nothing left at this part of its width.
				const auto is_near = [&](float east, float north) { return std::hypot(east - car->east, north - car->north) < size * 0.23f; };
				const s32 most = panel.board() ? BOARD_AT / MARKER_SIZE : panel.milestones() ? MILESTONE_AT / MARKER_SIZE : MARKER_COUNT;
				// The colours are those of the pictures on the game's map.
				const u32 drawn = Find(m, r.display, SMALL_MAP);
				const auto colour = [&](u32 place) {
					const u32 image = drawn ? m.Object(drawn + place) : 0, look = image ? m.Object(image + 0x2c) : 0;
					u32 mixed = look ? 0 : 0xffffff;
					for (int c = 2; c >= 0 && look; c--)
						mixed = mixed << 8 | std::clamp(m.Read<s32>(look + c * 4), 0, 255); // blue comes first
					return mixed;
				};

				// The cars, in two lists: those of the race and those of the police, which the game shows in a chase only.
				const auto cars = [&](u32 list, RoadMark kind, u32 shade) {
					const u32 first = m.OwnObject(list);
					const s32 count = first ? std::clamp(m.Own<s32>(list + 8), 0, 40) : 0;
					for (s32 i = 0; i < count; i++)
					{
						const u32 other = m.Object(first + i * 4), base = other - 0x130;
						if (!other || !m.Read(base + 0x224))
							continue;
						RoadMark mark = kind;
						if (kind == RoadMark::Police)
						{
							const u32 mind = Part(m, other, 0x143b80);
							if (!mind || !m.Read(mind + 0x3c))
								continue;
							if (m.Read(base + 0x1d8) == m.Own(0x5772f8))
								mark = RoadMark::Helicopter;
						}
						if (const std::optional<Car> c = FindCar(m, base); c && is_near(c->east, c->north))
							AddMark(f, most, map, c->east, c->north, mark, shade, 0);
					}
				};
				if (panel.chase())
					cars(0x574c20, RoadMark::Police, 0x4f7dff); // where the game goes from blue to red and back
				if (FindRace(m) >= 0)
					cars(0x574be8, RoadMark::Rival, colour(0xe8));

				// The places. The game's filter goes by their kinds' own bits.
				struct Look
				{
					u32 kind;
					RoadMark mark;
				};
				constexpr Look looks[] = {{1, RoadMark::Sprint}, {2, RoadMark::Circuit}, {3, RoadMark::Drag}, {4, RoadMark::Knockout},
					{5, RoadMark::Tollbooth}, {6, RoadMark::SpeedTrap}, {7, RoadMark::Blacklist}, {8, RoadMark::SafeHouse}, {9, RoadMark::CarLot},
					{10, RoadMark::Shop}, {11, RoadMark::HidingPlace}, {12, RoadMark::PursuitBreaker}, {13, RoadMark::Camera},
					{14, RoadMark::Camera}, {15, RoadMark::Checkpoint}};
				const u32 game = m.OwnObject(0x570f10), icons = game ? m.Object(game + 0x2f0) : 0;
				const s32 count = icons ? std::clamp(m.Read<s32>(game + 0x2ec), 0, 200) : 0;
				const u32 options = m.Object(m.OwnObject(PROFILE) + 0x1c), filter = m.Read(options + 0x48);
				struct Icon
				{
					u32 kind;
					float east, north, off;
					bool goal;
				};
				std::vector<Icon> shown;
				for (s32 i = 0; i < count; i++)
				{
					const u32 icon = m.Object(icons + i * 4), kind = icon ? m.Read<u16>(icon) : 0, flags = m.Read<u16>(icon + 2);
					constexpr u32 there = 3, goal = 0x80;
					if (kind < 1 || kind > std::size(looks) || (flags & there) != there || !(filter & m.Own(0x56e1f4 + kind * 20)))
						continue;
					const float east = m.Read<float>(icon + 0x10), off = std::hypot(east - car->east, m.Read<float>(icon + 0x18) - car->height);
					if (off < 100000)
						shown.push_back({kind, east, m.Read<float>(icon + 0x14), off, (flags & goal) != 0});
				}
				// The game's map has room for eight of each kind and takes the nearest ones, but measures that to the east and in
				// height only.
				std::ranges::stable_sort(shown, {}, &Icon::off);
				std::array<u32, std::size(looks) + 1> taken{};
				for (const Icon& i : shown)
				{
					if (taken[i.kind]++ < 8 && (i.goal || is_near(i.east, i.north)))
						AddMark(f, most, map, i.east, i.north, looks[i.kind - 1].mark, colour(0x110 + i.kind * 0x20), i.goal ? ROAD_GOAL : 0);
				}
			}

			template <const Moved& MOVED>
			bool Read(const Memory& memory, Frame& f)
			{
				NeedForSpeedFrame panel{f};
				const Program m{memory, MOVED};
				const std::optional<Records> records = FindPlayer(m);
				// It has some gauges in every case while there is a display, and none in the menus, films and messages.
				constexpr u32 always = 0x10000000;
				if (!records || !(m.Read(records->display + 0x30) & always) || !ReadCar(m, records->display, f))
					return false;
				panel.money() = -1;
				ReadRace(m, records->display, f);
				ReadChase(m, records->display, f);
				ReadMap(m, *records, f);
				return true;
			}

			/// Each gauge has its bits, as in the game before. The game compares those of the moment with the last ones in each frame.
			template <const Moved& MOVED>
			std::vector<Switch> Switches(const Memory& memory)
			{
				const Program m{memory, MOVED};
				struct Items
				{
					u32 items;
					const Gauge& gauge;
				};
				const std::optional<Records> records = FindPlayer(m);
				if (!records)
					return {};
				// When the police chase him in a race, the page has the chase in the place of the table.
				const u32 chase = Find(m, records->display, CHASE);
				const u32 table = Bit(Item::Rank) | (chase && m.Read(chase + 0x40) && FindRace(m) >= 0 ? Bit(Item::Other) : 0);
				constexpr u32 dial = Bit(Item::Speed);
				const Items gauges[] = {{dial, SPEED}, {dial, REVS}, {dial, TURBO}, {dial, BOTTLE}, {dial, SLOW},
					{Bit(Item::Rank) | Bit(Item::Lap) | Bit(Item::Times), RACE_DATA}, {table, TABLE}, {Bit(Item::Heat), HEAT},
					{Bit(Item::Wanted), CHASE}, {Bit(Item::Wanted), MILESTONES}, {Bit(Item::Map), SMALL_MAP}};
				std::vector<Switch> switches;
				for (const Items& i : gauges)
				{
					if (!m.Read(records->display + i.gauge.place))
						continue; // in a drag; the dial that it has there stays, for its light
					const u32 gauge = Find(m, records->display, i.gauge), bits = i.gauge.bits;
					const u32 half = i.gauge.high * 4, last = records->display + 0x30 + half;
					if (!gauge)
						return {};
					switches.push_back({i.items, gauge + 0x10 + half, 0xffffffff, i.gauge.Nobody(), bits, m.Read(gauge + 0x10 + half) == i.gauge.Nobody(),
						gauge + 0x24,
						{{{last, bits, ~m.Read(last) & bits}}}});
				}
				return switches;
			}

			// ---- Its map ---------------------------------------------------------------------------------------------------

			constexpr u32 PIECE_SIZE = 128, PIECE_PALETTE = 0x300, PIECE_PIXELS = 0x380, PIECE_BYTES = PIECE_PIXELS + PIECE_SIZE * PIECE_SIZE / 2;

			/// Copies the packed pieces, one after the other. In one of their two forms the size is without the head.
			template <const Moved& MOVED>
			bool GatherMap(Bytes memory, Buffer& data)
			{
				const Program m{{memory}, MOVED};
				const u32 pieces = FindPieces(m);
				for (u32 i = 0; i < PIECE_COUNT && pieces; i++)
				{
					const u32 piece = m.Object(pieces + 0x48 + i * 4), packed = piece ? m.Read(piece + 12) : 0, size = PACKED_HEAD + packed;
					if (m.Read(piece + 8) != PIECE_BYTES || packed == 0 || packed > PIECE_BYTES * 2 || memory.size() - piece < size)
						return false;
					data.insert(data.end(), memory.begin() + piece, memory.begin() + piece + size);
				}
				return pieces != 0;
			}

			/// The map of a race is a part cut out of the city's, with steps in its rim and nothing around it. That gets the colour that
			/// is most common along the cut, and the last stretch before it runs into that.
			void FillAround(std::vector<u32>& city, s32 width)
			{
				// The dark rims of the roads are nothing as well, but they are narrow.
				constexpr s32 narrow = 32, stretch = 24;
				std::vector<u8> inside(city.size(), 0); // how far it is to the part around, up to the stretch and one more
				for (const auto& [step, line] : {std::pair(1, width), std::pair(width, 1)})
				{
					for (s32 i = 0; i < width; i++)
					{
						for (s32 at = 0, end = 0; at < width; at = end + 1)
						{
							const auto pixel = [&](s32 n) { return i * line + n * step; };
							for (end = at; end < width && !(city[pixel(end)] & 0xf8f8f8); end++)
								;
							for (s32 n = at; n < end && end - at < narrow; n++)
								inside[pixel(n)] = stretch + 1;
							if (end < width)
								inside[pixel(end)] = stretch + 1;
						}
					}
				}
				// Down the map and up again, each pixel from the three before it. No cut is so short that one would need those beside it.
				for (const s32 way : {1, -1})
				{
					for (s32 row = 1; row < width; row++)
					{
						const s32 y = way > 0 ? row : width - 1 - row;
						for (s32 x = 0; x < width; x++)
						{
							u8& own = inside[y * width + x];
							for (s32 from = std::max(x - 1, 0); from <= std::min(x + 1, width - 1); from++)
								own = std::min<u8>(own, inside[(y - way) * width + from] + 1);
						}
					}
				}
				std::map<u32, u32> colours;
				for (size_t i = 0; i < city.size(); i++)
				{
					if (inside[i] == 1)
						colours[city[i]]++;
				}
				if (colours.empty())
					return;
				const u32 ground = std::ranges::max_element(colours, {}, [](const auto& c) { return c.second; })->first;
				for (size_t i = 0; i < city.size(); i++)
				{
					const s32 part = std::max(inside[i] - 1, 0);
					u32 mixed = 0xff000000;
					for (int c = 0; c < 24; c += 8)
						mixed |= ((city[i] >> c & 255) * part + (ground >> c & 255) * (stretch - part)) / stretch << c;
					city[i] = mixed;
				}
			}

			bool DrawMap(Bytes data, const Publish& publish)
			{
				constexpr u32 width = PIECES_ACROSS * PIECE_SIZE;
				constexpr Texture texture = {"piece", PIECE_SIZE, PIECE_SIZE, 4, Layout::Upload, 0, 0};
				std::vector<u32> city(width * width);
				for (u32 i = 0; i < PIECE_COUNT; i++)
				{
					const u32 packed = data.size() < PACKED_HEAD ? 0 : Word(&data[12]);
					if (!packed || packed > data.size() - PACKED_HEAD)
						return false;
					Buffer piece;
					if (!Unpack(data.first(PACKED_HEAD + packed), PIECE_BYTES, piece))
						return false;
					data = data.subspan(PACKED_HEAD + packed);
					const Bytes whole = piece;
					const auto place = [&](const char*, int, int, int, const std::vector<u32>& pixels) {
						for (u32 y = 0; y < PIECE_SIZE; y++)
						{
							u32* row = &city[(i / PIECES_ACROSS * PIECE_SIZE + y) * width + i % PIECES_ACROSS * PIECE_SIZE];
							for (u32 x = 0; x < PIECE_SIZE; x++)
								row[x] = pixels[y * PIECE_SIZE + x] | 0xff000000;
						}
						return true;
					};
					if (!Decode(texture, whole.subspan(PIECE_PIXELS), whole.subspan(PIECE_PALETTE, 16 * 4), place))
						return false;
				}
				FillAround(city, width);
				return publish("city", width, width, -1, city) && PublishCourse(publish, city, width);
			}

			template <const Moved& MOVED>
			constexpr Drawing MAP = {GatherMap<MOVED>, DrawMap};
			template <const Moved& MOVED>
			constexpr Texture TEXTURES[] = {{"city", 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &MAP<MOVED>}};
			template <const Moved& MOVED>
			constexpr Panel PANEL = {.read = Read<MOVED>, .memory = TEXTURES<MOVED>, .switches = Switches<MOVED>};
		} // namespace MostWanted
	} // namespace

	constexpr Panel Underground2Panel = Underground2::PANEL<Underground2::US>;
	constexpr Panel Underground2EuropePanel = Underground2::PANEL<Underground2::EUROPE>;
	constexpr Panel MostWantedPanel = MostWanted::PANEL<MostWanted::US>;
	constexpr Panel MostWantedBlackPanel = MostWanted::PANEL<MostWanted::BLACK>;
	constexpr Panel MostWantedEuropePanel = MostWanted::PANEL<MostWanted::EUROPE>;
	constexpr Panel MostWantedEurope2Panel = MostWanted::PANEL<MostWanted::EUROPE_2>;
} // namespace GamePanels

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// The Godfather: The Game, the US and European discs.

#include "GamePanels/GodfatherFrame.h"
#include "panels/Godfather/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

namespace GamePanels
{
	namespace
	{
		constexpr u32 FAMILY_COUNT = 5, FAMILY_WEAPONS = 11, FAMILY_MARKS = 15;

		constexpr u32 GAME_STATE = 0x5c0640, PLAYING = 16;
		constexpr u32 CAMERAS = 0x5994cc, DISPLAY = 0x5994d0, PLAYERS = 0x59a260, WALLET = 0x59a264, STATISTICS = 0x59978c;
		constexpr s32 HOODS = 11;
		constexpr u32 FAMILIES = 0x59b71c, NEIGHBORHOODS = 0x59a25c, MISSIONS = 0x59a258;

		// The game's display: why it is away, its texts, and some of its parts.
		constexpr u32 HIDDEN = 0x74, PAUSED = 0x78, ROOT = 0x3d8, GAUGES = 0x3dc, SMALL_MAP = 0x3e0, HEALTH_BAR = 0x3e8, HEALING_BAR = 0x3ec;
		constexpr u32 WEAPON_NAME = 0x88, WEAPON = 0x95, ROUNDS = 0xa0, SPARE = 0xa8, TIME = 0x10c, STREET = 0x1a4, CROSSING = 0x1ac, PLACE = 0x1b4, FLOOR = 0x1bc;

		// It is a tree of parts with names. Each is drawn with all that is in it when bit 0 of its flags is set.
		constexpr u32 PART_NAME = 4, PART_FIRST = 0x14, PART_NEXT = 0x18, PART_FLAGS = 0x1c;
		constexpr u32 BAR_FULL = 0x5c, BAR_VALUE = 0x60;

		/// The part with this name in another one, or 0.
		u32 PartOf(const Memory& m, u32 whole, std::string_view name)
		{
			u32 part = whole ? m.Object(whole + PART_FIRST) : 0;
			for (int i = 0; part && i < 64; i++)
			{
				if (m.Text(m.Read(part + PART_NAME), name))
					return part;
				part = m.Object(part + PART_NEXT);
			}
			return 0;
		}

		bool IsThere(const Memory& m, u32 part)
		{
			return part && m.Read(part + PART_FLAGS) & 1;
		}

		// The small map: what it marks, and where it has him.
		constexpr u32 MARKS = 0x2c, MARK_SIZE = 0x2c, MARK_COUNT = 128, HERE = 0x16e4;

		// An object of the game is known by a place inside it.
		u32 Whole(const Memory& m, u32 address, u32 inside)
		{
			const u32 p = m.Object(address);
			return p > inside + 0x100000 ? p - inside : 0;
		}

		u32 PlayerOf(const Memory& m)
		{
			return Whole(m, m.Object(m.Object(PLAYERS) + 4), 0x1340);
		}

		/// A number of the game's table of them, which is sorted by their keys.
		float Statistic(const Memory& m, u32 key)
		{
			const u32 table = m.Object(m.Object(STATISTICS) + 0x28), rows = table ? m.Object(table + 0x20) : 0;
			u32 low = 0, high = rows ? std::min(m.Read(table + 8), 1000u) : 0;
			while (low < high)
			{
				const u32 middle = (low + high) / 2, found = m.Read(rows + middle * 0x14);
				if (found == key)
					return m.Read<float>(rows + middle * 0x14 + 8);
				(found < key ? low : high) = found < key ? middle + 1 : middle;
			}
			return 0;
		}

		/// How many points a level takes. The game has a line for it, with a point for each change of its slope.
		float PointsFor(const Memory& m, u32 key, float level)
		{
			const u32 table = m.Object(m.Object(STATISTICS) + 0x28), rows = table ? m.Object(table + 0x1c) : 0;
			for (u32 i = 0, count = rows ? std::min(m.Read(table + 4), 200u) : 0; i < count; i++)
			{
				if (m.Read(rows + i * 12) != key)
					continue;
				const u32 points = std::min(m.Read(rows + i * 12 + 4), 200u), line = m.Object(rows + i * 12 + 8);
				const auto x = [&](u32 n) { return m.Read<float>(line + n * 8); };
				const auto y = [&](u32 n) { return m.Read<float>(line + n * 8 + 4); };
				u32 n = 1;
				while (n < points && x(n) < level)
					n++;
				if (n >= points)
					return y(points - 1);
				const float part = x(n) > x(n - 1) ? (level - x(n - 1)) / (x(n) - x(n - 1)) : 0;
				return y(n - 1) + (y(n) - y(n - 1)) * std::clamp(part, 0.0f, 1.0f);
			}
			return 0;
		}

		/// Which of five levels it is by these limits.
		s32 LevelOf(const Memory& m, u32 limits, float value)
		{
			s32 level = 0;
			while (level < 4 && value >= m.Read<float>(limits + level * 4))
				level++;
			return level;
		}

		/// What the map marks. The picture's place on the sheet of signs is in the mark's description, with how large it is.
		struct Mark
		{
			float x, y; // in pixels of the map
			u32 cut; // the place in the picture "signs": 8 bits each for left, top, width and height
			u32 color;
		};

		constexpr float MAP_SCALE = 0.3392f, MAP_X = 1241.48096f, MAP_Y = 995.125f;

		/// The marks that stay where they are, or those that are bound to somebody.
		template <typename Take>
		void ReadMarks(const Memory& m, u32 map, bool moving, const Take& take)
		{
			enum : u32
			{
				BOUND = 2,
			};
			for (u32 i = 0; i + 1 < MARK_COUNT; i++) // the last one is the player
			{
				const u32 at = map + MARKS + i * MARK_SIZE, kind = m.Read<u8>(at + 0x28) & 1 ? m.Object(at + 0x24) : 0;
				if (!kind || ((m.Read(kind + 0x28) & BOUND) != 0) != moving)
					continue;
				const float x = m.Read<float>(at + 0x18) * MAP_SCALE + MAP_X, y = m.Read<float>(at + 0x20) * MAP_SCALE + MAP_Y;
				if (!(x >= 0 && x < 2048 && y >= 0 && y < 1536))
					continue;
				u32 cut = 0;
				for (u32 n = 0; n < 4; n++)
				{
					const float part = m.Read<float>(kind + 0xc + n * 4) * 256;
					cut = cut << 8 | (part >= 0 && part < 256 ? static_cast<u32>(part + 0.5f) : 0);
				}
				const u32 color = m.Read(kind + 0x2c); // red is the lowest
				take(Mark{x, y, cut, (color & 0xff00ff00) | (color & 0xff) << 16 | (color >> 16 & 0xff)});
			}
		}

		// ---- The texts ----

		constexpr size_t LINE = 120;
		struct Line
		{
			char text[LINE];
		};

		/// A text of the display: where it is, and how long. Its colours are in it as words in brackets, which are left out.
		Line ReadText(const Memory& m, u32 at, char first = 0)
		{
			Line line{};
			size_t put = 0;
			if (first)
				line.text[put++] = first;
			const u32 from = m.Read(at), length = from >= 0x100000 ? std::min<u32>(m.Read<u16>(at + 4), 255) : 0;
			bool coded = false;
			for (u32 i = 0; i < length && put < LINE - 1; i++)
			{
				const u8 c = m.Read<u8>(from + i);
				if (!c)
					break;
				if (coded || (c == '[' && m.Read<u8>(from + i + 1) == 'c' && m.Read<u8>(from + i + 2) == '='))
					coded = c != ']';
				else
					line.text[put++] = static_cast<char>(c < 0x20 ? 0x20 : c);
			}
			return line;
		}

		// What he carries, in the order of the game's places for it.
		constexpr u32 CARRIED = 0x1558, CARRIED_SIZE = 0x14, WEAPON_TEXT = 0xe0;

		u32 WeaponAt(const Memory& m, u32 player, u32 place)
		{
			return Whole(m, player + CARRIED + 0x10 + place * CARRIED_SIZE, 0x38);
		}

		/// The building and the floor, or the street and the one that crosses it, the weapon in his hands, the time, a name for each
		/// of his weapons, and what there is to do: first a sign for whether it is done and then its text.
		std::vector<Line> ReadTexts(const Memory& m, u32 display, u32 player)
		{
			const u32 missions = m.Object(MISSIONS), corner = PartOf(m, m.Object(display + GAUGES), "hudcontrol_minimap");
			// The texts of the small map stay in memory when they are no longer on the screen.
			const auto shown = [&](std::string_view part, u32 at, std::string_view other, u32 at_other) {
				if (IsThere(m, PartOf(m, corner, part)))
					return ReadText(m, display + at);
				return IsThere(m, PartOf(m, corner, other)) ? ReadText(m, display + at_other) : Line{};
			};
			std::vector<Line> lines{shown("Venue_Name", PLACE, "On_Street", STREET), shown("Current_Floor", FLOOR, "Cross_Street", CROSSING),
				ReadText(m, display + WEAPON_NAME), ReadText(m, display + TIME)};
			for (u32 place = 0; place < FAMILY_WEAPONS; place++)
			{
				const u32 weapon = WeaponAt(m, player, place);
				lines.push_back(weapon ? ReadText(m, weapon + WEAPON_TEXT) : Line{});
			}
			if (!missions)
				return lines;
			const u32 list = m.Read(missions + 0xca0) & 1, count = std::min<u32>(m.Read<u16>(missions + 0xc90 + list * 2), 8);
			for (u32 i = 0; i < count; i++)
			{
				const u32 goal = missions + (list ? 0x668 : 0x28) + i * 0x40;
				lines.push_back(ReadText(m, goal, m.Read<u16>(goal + 0x14) & 8 ? '+' : '-'));
			}
			return lines;
		}

		bool ReadGodfather(const Memory& m, Frame& f)
		{
			GodfatherFrame panel{f};
			const u32 display = m.Object(DISPLAY), player = PlayerOf(m), root = display ? m.Object(display + ROOT) : 0;
			const u32 map = display ? m.Object(display + SMALL_MAP) : 0, health = display ? m.Object(display + HEALTH_BAR) : 0;
			const u32 healing = display ? m.Object(display + HEALING_BAR) : 0, way = player ? m.Object(player + 0x6c) : 0;
			const u32 wallet = m.Object(WALLET), families = m.Object(FAMILIES), hoods = m.Object(NEIGHBORHOODS);
			if (m.Read(GAME_STATE) != PLAYING || !root || !map || !health || !healing || !way || !wallet || !families || !hoods)
				return false;
			// Nothing in films, in the game's menu, and while it loads.
			if (m.Read(display + HIDDEN) || m.Read(display + PAUSED) || !IsThere(m, root))
				return false;

			const u32 gauges = m.Object(display + GAUGES), corner = PartOf(m, gauges, "hudcontrol_minimap");
			if (!gauges || !corner)
				return false;
			// The script of a mission takes some of it away.
			panel.shown() = (IsThere(m, PartOf(m, gauges, "hudcontrol_playerhealth")) ? FAMILY_GAUGES : 0) | (IsThere(m, corner) ? FAMILY_MAP : 0);
			panel.capacity() = m.Read<s32>(health + BAR_FULL);
			panel.health() = m.Read<s32>(health + BAR_VALUE);
			panel.healing() = m.Read<s32>(healing + BAR_VALUE);
			if (panel.capacity() <= 0 || panel.capacity() > 100000 || panel.health() < 0 || panel.health() > panel.capacity())
				return false;
			panel.healing() = std::clamp(panel.healing(), panel.health(), panel.capacity());
			panel.money() = m.Read<s32>(wallet + 0x1c);

			constexpr u32 LEVEL = 0xc96ba6eb, RESPECT = 0x2ee9cb06, LEVEL_LINE = 0x7394b51c, WHOLE_CITY = 0x41b35eff;
			// The number of stripes on his shield. The highest rank has as many as the one before it.
			panel.rank() = std::clamp(m.Read<s32>(player + 0x1094), 0, 5) + (Statistic(m, WHOLE_CITY) > 0 ? 1 : 0);
			const float level = Statistic(m, LEVEL), from = PointsFor(m, LEVEL_LINE, level - 1), to = PointsFor(m, LEVEL_LINE, level);
			panel.level() = level >= 0 && level < 1000 ? static_cast<s32>(level) : 0;
			panel.progress() = to > from ? static_cast<s32>(std::clamp((Statistic(m, RESPECT) - from) / (to - from), 0.0f, 1.0f) * 1000) : 1000;

			// His place on the map, in sixteenths of its pixels.
			const float x = m.Read<float>(map + HERE), z = m.Read<float>(map + HERE + 8);
			if (!(std::abs(x) < 10000 && std::abs(z) < 10000))
				return false;
			panel.east() = static_cast<s32>((x * MAP_SCALE + MAP_X) * 16);
			panel.north() = static_cast<s32>((z * MAP_SCALE + MAP_Y) * 16);
			const float right = m.Read<float>(way + 0x30), down = m.Read<float>(way + 0x38);
			panel.facing() = std::isfinite(right) && std::isfinite(down) ? static_cast<s32>(std::lround(std::atan2(right, -down) * 57.29578f)) : 0;

			// The small map has at its top what the camera looks at. The game works that out when it draws the map, which it does not while
			// the panel has it.
			const u32 camera = m.Object(m.Object(m.Object(CAMERAS) + 0xc) + 4);
			panel.turned() = camera ? TurnToward(m.Read<float>(camera + 0x30), -m.Read<float>(camera + 0x38)) : KEEPS_TURN;

			panel.room() = m.Read<s32>(hoods + 0x3d0);
			if (panel.room() < 0 || panel.room() >= HOODS)
				panel.room() = -1;
			// What the police think of him has five signs beside the small map, and there is a bar while they are after him.
			for (const std::string_view sign : {"CrimewatchLevel1", "CrimewatchLevel2", "CrimewatchLevel3", "CrimewatchLevel4", "CrimewatchLevel5"})
				panel.heat() += IsThere(m, PartOf(m, corner, sign));
			const u32 chase = PartOf(m, corner, "pursuit_meter"), full = chase ? m.Read(chase + BAR_FULL) : 0;
			panel.chase() = IsThere(m, chase) && full ? static_cast<s32>(std::min<u64>(u64(m.Read(chase + BAR_VALUE)) * 1000 / full, 1000)) : -1;
			panel.indoors() = IsThere(m, PartOf(m, corner, "Venue_Name"));

			for (u32 i = 0; i < FAMILY_COUNT; i++)
			{
				const u32 family = families + 0x60 + i * 0x18;
				panel.setVendetta(i, LevelOf(m, families + 0x10, m.Read<float>(family)));
				panel.setActive(i, m.Read<float>(family + 0xc) > 0);
			}

			panel.held() = m.Read<u8>(display + WEAPON);
			panel.clip() = std::clamp(m.Read<s32>(display + ROUNDS), 0, 99);
			panel.reserve() = std::clamp(m.Read<s32>(display + SPARE), 0, 999);
			panel.selected() = -1;
			for (u32 place = 0; place < FAMILY_WEAPONS; place++)
			{
				const u32 weapon = WeaponAt(m, player, place);
				if (!weapon)
					continue;
				const u32 number = m.Read<u8>(weapon + 0xdd), store = m.Object(weapon + 0x1d0), kind = m.Read(weapon + 0x1f4);
				const bool gun = m.Read<u8>(weapon + 0xd8) == 1;
				const u32 count = std::min(gun && store && kind < 8 ? m.Read(weapon + 0x1e8) + m.Read(store + kind * 4) :
															   m.Read(player + CARRIED + 0x18 + place * CARRIED_SIZE), 0xffffu);
				panel.setWeaponNumber(place, number);
				panel.setCount(place, count);
				panel.setGun(place, gun);
				panel.setCarried(place, true);
				if (number && static_cast<s32>(number) == panel.held())
					panel.selected() = place;
			}

			u32 marks = 0, stamp = 0;
			ReadMarks(m, map, true, [&](const Mark& mark) {
				if (marks >= FAMILY_MARKS)
					return;
				panel.setMarkX(marks, static_cast<s32>(mark.x * 16));
				panel.setMarkY(marks, static_cast<s32>(mark.y * 16));
				panel.cut(marks) = mark.cut;
				panel.colour(marks) = mark.color;
				marks++;
			});
			panel.nearby() = marks;
			ReadMarks(m, map, false, [&](const Mark& mark) { stamp = Checksum({reinterpret_cast<const u8*>(&mark), sizeof(mark)}, stamp); });
			for (const Line& line : ReadTexts(m, display, player))
				stamp = Checksum({reinterpret_cast<const u8*>(line.text), sizeof(line.text)}, stamp);
			panel.wordCount() = stamp >> 1 | 1;
			return true;
		}

		// ---- What the page takes from memory ----

		template <typename T>
		void Keep(const std::vector<T>& from, Buffer& data)
		{
			const u8* const first = reinterpret_cast<const u8*>(from.data());
			data.assign(first, first + from.size() * sizeof(T));
		}

		template <typename T>
		std::vector<T> Kept(Bytes data)
		{
			std::vector<T> to(data.size() / sizeof(T));
			std::memcpy(to.data(), data.data(), to.size() * sizeof(T));
			return to;
		}

		constexpr Drawing TEXTS{
			[](Bytes memory, Buffer& data) {
				const Memory m{memory};
				const u32 display = m.Object(DISPLAY), player = PlayerOf(m);
				if (!display || !player)
					return false;
				Keep(ReadTexts(m, display, player), data);
				return true;
			},
			[](Bytes data, const Publish& publish) { return PublishNumbers(publish, "texts", Kept<Line>(data)); },
		};

		constexpr Drawing PLACES{
			[](Bytes memory, Buffer& data) {
				const Memory m{memory};
				const u32 display = m.Object(DISPLAY), map = display ? m.Object(display + SMALL_MAP) : 0;
				if (!map)
					return false;
				std::vector<Mark> marks(1); // a first one, so that there is always something
				ReadMarks(m, map, false, [&](const Mark& mark) { marks.push_back(mark); });
				Keep(marks, data);
				return true;
			},
			[](Bytes data, const Publish& publish) { return PublishNumbers(publish, "places", Kept<Mark>(data)); },
		};

		constexpr std::array<Texture, 2> MADE{{
			{.name = "texts", .width = 0, .height = 0, .depth = 4, .layout = Layout::Linear, .pixels = 0, .palette = 0, .drawing = &TEXTS},
			{.name = "places", .width = 0, .height = 0, .depth = 4, .layout = Layout::Linear, .pixels = 0, .palette = 0, .drawing = &PLACES},
		}};

		// ---- The pictures on the disc ----

		/// Unpacks a part of a file, which is made of bytes and of copies of what came before them. Empty when it is something else.
		Buffer Unpack(Bytes from)
		{
			constexpr u32 HEAD = 5, MOST = 1 << 20;
			if (from.size() < HEAD || from[0] != 0x10 || from[1] != 0xfb)
				return {};
			const u32 size = from[2] << 16 | from[3] << 8 | from[4];
			Buffer to;
			if (size > MOST)
				return to;
			to.reserve(size);
			size_t at = HEAD;
			const auto next = [&]() -> u32 { return at < from.size() ? from[at++] : 0; };
			while (at < from.size())
			{
				const u32 first = next();
				u32 plain = first & 3, copied = 0, back = 0;
				if (first < 0x80)
				{
					back = ((first & 0x60) << 3 | next()) + 1;
					copied = (first >> 2 & 7) + 3;
				}
				else if (first < 0xc0)
				{
					const u32 second = next();
					plain = second >> 6;
					back = ((second & 0x3f) << 8 | next()) + 1;
					copied = (first & 0x3f) + 4;
				}
				else if (first < 0xe0)
				{
					const u32 second = next();
					back = ((first & 0x10) << 12 | second << 8 | next()) + 1;
					copied = ((first & 0xc) << 6 | next()) + 5;
				}
				else if (first < 0xfc)
				{
					plain = ((first & 0x1f) << 2) + 4;
				}
				if (plain > from.size() - at || to.size() + plain + copied > size || back > to.size() + plain)
					return {};
				to.insert(to.end(), from.begin() + at, from.begin() + at + plain);
				at += plain;
				for (; copied; copied--)
					to.push_back(to[to.size() - back]);
				if (first >= 0xfc)
					break;
			}
			return to.size() == size ? to : Buffer{};
		}

		/// The archive's directory has one row of offset, size and name hash for each file.
		DiscFile InArchive(DiscFile archive, Bytes directory, u32 name)
		{
			const u32 end = Word(&directory[12]);
			if (end > directory.size() || Word(directory.data()) != 0x484749c2)
				return {};
			for (u32 at = 16; at + 12 <= end; at += 12)
			{
				if (Word(&directory[at + 8]) != name)
					continue;
				const u32 offset = Word(&directory[at]), size = Word(&directory[at + 4]);
				if (offset % 2048 || offset > archive.size || size > archive.size - offset)
					return {};
				return {archive.sector + offset / 2048, size};
			}
			return {};
		}

		/// The eight pictures of the map lie between the file's directory and its last part.
		constexpr u32 MAP_PARTS[] = {0x800, 0x9800, 0x12800, 0x21000, 0x2a000, 0x35800, 0x3f800, 0x47000};

		/// One of a part's textures.
		struct Entry
		{
			std::string_view name;
			int width = 0, height = 0, depth = 0;
			u32 data = 0; // where it begins
		};

		Entry EntryAt(Bytes part, u32 index)
		{
			constexpr u32 FIRST = 0xa0, SIZE = 0x100, BASE = 0x80;
			const u32 at = FIRST + index * SIZE;
			if (part.size() < at + SIZE)
				return {};
			const char* const name = reinterpret_cast<const char*>(&part[at + 0x20]);
			const auto number = [&](u32 offset) { return Word(&part[at + offset]); };
			return {std::string_view(name, strnlen(name, 32)), static_cast<int>(number(0x94)), static_cast<int>(number(0x98)),
				static_cast<int>(number(0x9c)), BASE + number(0x8c)};
		}

		/// Decodes a texture that is ready to be sent to the GS. Its palette is the first block of graphics memory and its pixels
		/// begin with the block after that, so that the last block of them is sent on its own.
		bool DecodeSent(Bytes part, const Entry& e, const char* name, const Publish& publish)
		{
			constexpr int PAGE_SENT = 64;
			constexpr u32 HEAD = 0x90, TAIL_HEAD = 0x50, BLOCK = 256, PAGE = 8192;
			const u32 blocks = e.depth == 8 ? 4 : 1; // that the palette takes
			const u32 pages = static_cast<u32>((e.width + 127) / 128 * ((e.height + (e.depth == 8 ? 63 : 127)) / (e.depth == 8 ? 64 : 128)));
			const u32 from = e.data + HEAD, tail = from + pages * PAGE + TAIL_HEAD;
			if (!pages || part.size() < tail + blocks * BLOCK)
				return false;
			Buffer graphics = InGraphics(part.subspan(from, pages * PAGE), PAGE_SENT);
			const Buffer last = InGraphics(part.subspan(tail, blocks * BLOCK), e.depth == 8 ? 16 : 8); // a square of 1 or of 4 blocks
			graphics.insert(graphics.end(), last.begin(), last.end());
			const Texture texture = {name, e.width, e.height, e.depth, Layout::Local, 0, 0};
			return Decode(texture, Bytes(graphics).subspan(blocks * BLOCK), graphics, publish);
		}

		/// Decodes a texture that the game keeps as it is, with its palette before it.
		bool DecodePlain(Bytes part, const Entry& e, const char* name, const Publish& publish)
		{
			const size_t palette = size_t(4) << (e.depth == 8 ? 8 : 4), pixels = size_t(e.width) * e.height * e.depth / 8;
			if (part.size() < e.data + palette + pixels)
				return false;
			// Its colours are in their own order, and Decode expects that of the GS.
			Buffer colours(part.begin() + e.data, part.begin() + e.data + palette);
			for (u32 i = 0; palette == 1024 && i < 256; i++)
				std::memcpy(&colours[((i & ~24) | (i & 8) << 1 | (i & 16) >> 1) * 4], &part[e.data + i * 4], 4);
			return Decode({name, e.width, e.height, e.depth, Layout::Linear, 0, 0}, part.subspan(e.data + palette, pixels), colours, publish);
		}

		// ---- The map ----

		// The map of the pause menu is made of pictures side by side, on a ground of one colour.
		constexpr u32 LAND = 0xff47503a;
		constexpr int MAP_WIDTH = 2048, MAP_HEIGHT = 1536, TILE = 256;

		/// Where one of them goes, in 128 pixels of the map.
		struct Piece
		{
			u8 number, x, y;
		};
		constexpr Piece PIECES[] = {{40, 4, 0}, {39, 6, 0}, {38, 8, 0}, {37, 4, 1}, {36, 10, 1}, {35, 2, 2}, {34, 4, 2}, {33, 8, 2}, {32, 10, 2},
			{31, 1, 3}, {30, 10, 3}, {29, 0, 4}, {28, 2, 4}, {27, 8, 4}, {26, 2, 5}, {25, 0, 6}, {24, 2, 6}, {23, 7, 6}, {22, 9, 6}, {21, 2, 7},
			{5, 5, 7}, {4, 6, 7}, {20, 10, 7}, {19, 11, 7}, {18, 13, 7}, {17, 15, 7}, {16, 5, 8}, {15, 10, 8}, {14, 12, 8}, {13, 11, 9},
			{12, 13, 9}, {11, 15, 9}, {10, 5, 10}, {9, 13, 10}, {8, 5, 9}, {7, 3, 7}, {6, 15, 8}};

		/// Four gaps have a part of a picture, drawn out: a tunnel, two bridges and their streets. Its pixel for one of the map's is
		/// at x * the first number + y * the second + the third, and then the same for its rows.
		struct Stretch
		{
			u8 number;
			std::array<int, 4> area; // from the left, the top, to the right and the bottom, in pixels of the map
			std::array<float, 6> place;
		};
		constexpr Stretch STRETCHES[] = {
			{12, {1536, 1152, 1664, 1280}, {0.1547f, 0, -236.579f, 0, 0.9844f, -1133.41f}},
			{19, {1536, 895, 1664, 1023}, {0.05f, 0, 43.8f, 0, 0.9844f, -880.035f}},
			{5, {512, 896, 642, 1024}, {0.1498f, 0.0092f, -72.31f, -0.0014f, 0.9937f, -895.037f}},
			{4, {1280, 1184, 1408, 1218}, {0.2344f, 0, 180.985f, 0, 1, -896.6f}},
		};

		struct Picture
		{
			int width = 0, height = 0;
			std::vector<u32> pixels;
		};

		bool PublishMap(Bytes file, const Publish& publish, u32 skipped = 0)
		{
			if (file.empty())
				return false;
			std::array<Picture, 44> pictures;
			for (size_t i = 0; i < std::size(MAP_PARTS); i++)
			{
				const Buffer part = Unpack(file.subspan(MAP_PARTS[i] - skipped));
				for (u32 index = 0;; index++)
				{
					// The number of a picture and then "_maps". Small ones are signs, which come after all others.
					const Entry e = EntryAt(part, index);
					int number = 0;
					for (const char c : e.name.substr(0, e.name.find('_')))
						number = number * 10 + c - '0';
					if (e.width < 128 || number < 0 || number >= static_cast<int>(pictures.size()))
						break;
					Picture& picture = pictures[number];
					const auto keep = [&](const char*, int width, int height, int, const std::vector<u32>& pixels) {
						picture = {width, height, pixels};
						return true;
					};
					if (!DecodeSent(part, e, "", keep))
						return false;
				}
			}
			// The whole city in one, for a look from far away. Its lower quarter is empty.
			constexpr int WHOLE = 43;
			const Picture& whole = pictures[WHOLE];
			if (!publish("city", whole.width, whole.height * 3 / 4, -1, {whole.pixels.begin(), whole.pixels.begin() + whole.pixels.size() * 3 / 4}))
				return false;

			std::vector<u32> map(MAP_WIDTH * MAP_HEIGHT, LAND);
			for (const Stretch& s : STRETCHES)
			{
				const Picture& from = pictures[s.number];
				for (int y = s.area[1]; y < s.area[3]; y++)
				{
					for (int x = s.area[0]; x < s.area[2]; x++)
					{
						const int u = static_cast<int>(x * s.place[0] + y * s.place[1] + s.place[2]);
						const int v = static_cast<int>(x * s.place[3] + y * s.place[4] + s.place[5]);
						if (u >= 0 && u < from.width && v >= 0 && v < from.height)
							map[y * MAP_WIDTH + x] = from.pixels[v * from.width + u];
					}
				}
			}
			for (const Piece& p : PIECES)
			{
				const Picture& from = pictures[p.number];
				for (int y = 0; y < from.height; y++)
					std::copy_n(&from.pixels[y * from.width], from.width, &map[(p.y * 128 + y) * MAP_WIDTH + p.x * 128]);
			}
			for (int tile = 0; tile < MAP_WIDTH / TILE * (MAP_HEIGHT / TILE); tile++)
			{
				std::vector<u32> square(TILE * TILE);
				const u32* const first = &map[tile / (MAP_WIDTH / TILE) * TILE * MAP_WIDTH + tile % (MAP_WIDTH / TILE) * TILE];
				for (int y = 0; y < TILE; y++)
					std::copy_n(first + y * MAP_WIDTH, TILE, &square[y * TILE]);
				if (!publish("map", TILE, TILE, tile, square))
					return false;
			}
			return true;
		}

		// ---- The letters ----

		/// One of the game's fonts: the place of its table, and its texture, which has so many rows for a line.
		struct Font
		{
			const char* picture; // what the panel calls it
			u32 table;
			std::string_view characters;
			int width, height; // of a cell, in the font's pixels
		};
		constexpr int LETTER_COLUMNS = 16, LARGER = 4;
		constexpr Font CONDENSED = {"letters", 0x39b0,
			"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz.,:;/+-%&'!?()$\"", 14, 24};
		constexpr Font HEADLINE = {"headline", 0x54a0, "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ.,:/+-%&'!?()$", 20, 20};

		/// Draws the font's letters larger, each in a cell of its own, white with smooth edges.
		bool PublishLetters(const Font& font, Bytes tables, const Picture& texture, const Publish& publish)
		{
			constexpr u32 LETTER = 24, FIRST = 0x434;
			if (tables.size() < font.table + FIRST || Word(&tables[font.table]) != 0x464f4e54)
				return false;
			const u32 count = Word(&tables[font.table + 8]) >> 16;
			const int rows = (static_cast<int>(font.characters.size()) + LETTER_COLUMNS - 1) / LETTER_COLUMNS;
			const int width = LETTER_COLUMNS * font.width * LARGER, height = rows * font.height * LARGER;
			std::vector<u32> sheet(width * height, 0x00ffffff);
			for (size_t i = 0; i < font.characters.size(); i++)
			{
				u32 at = font.table + FIRST;
				const u32 end = at + count * LETTER;
				const auto number = [&](u32 index) { return static_cast<int>(static_cast<s16>(tables[at + index * 2] | tables[at + index * 2 + 1] << 8)); };
				if (tables.size() < end)
					return false;
				while (at < end && number(0) != font.characters[i])
					at += LETTER;
				if (at == end)
					continue;
				const int w = number(1), h = number(2), right = std::max(number(4), 0), down = number(5), left = number(6) / 16, top = number(7) / 16;
				if (left < 0 || top < 0 || left + w > texture.width || top + h > texture.height || right + w > font.width || down < 0 || down + h > font.height)
					return false;
				const auto ink = [&](int x, int y) {
					return x < 0 || y < 0 || x >= w || y >= h ? 0.0f : static_cast<float>(texture.pixels[(top + y) * texture.width + left + x] >> 24);
				};
				u32* const cell = &sheet[i / LETTER_COLUMNS * font.height * LARGER * width + i % LETTER_COLUMNS * font.width * LARGER];
				for (int y = -LARGER; y < (h + 1) * LARGER; y++)
				{
					for (int x = -LARGER; x < (w + 1) * LARGER; x++)
					{
						const int to_x = right * LARGER + x, to_y = down * LARGER + y;
						if (to_x < 0 || to_y < 0 || to_x >= font.width * LARGER || to_y >= font.height * LARGER)
							continue;
						// Between the middles of four pixels, with the edge where the letter covers a half.
						const float fx = (x + 0.5f) / LARGER - 0.5f, fy = (y + 0.5f) / LARGER - 0.5f;
						const int px = static_cast<int>(std::floor(fx)), py = static_cast<int>(std::floor(fy));
						const float part_x = fx - px, part_y = fy - py;
						const float covered = (ink(px, py) * (1 - part_x) + ink(px + 1, py) * part_x) * (1 - part_y) +
											  (ink(px, py + 1) * (1 - part_x) + ink(px + 1, py + 1) * part_x) * part_y;
						const float alpha = std::clamp((covered - 128) * 2.5f + 128, 0.0f, 255.0f);
						cell[to_y * width + to_x] = static_cast<u32>(alpha) << 24 | 0xffffff;
					}
				}
			}
			return publish(font.picture, width, height, -1, sheet);
		}

		bool ReadGodfatherDisc(const SectorReader& read, s32, const Publish& publish)
		{
			const DiscFile archive = FindFile(read, "GODFATH1.VIV");
			Buffer directory(64 * 1024);
			if (archive.size < directory.size() || !read(archive.sector, directory))
				return false;
			const DiscFile menu = InArchive(archive, directory, 0x2c792f84);
			if (menu.size != 2801664)
				return false;

			// The parts of the menu file are packed on their own and begin at a whole sector.
			const Buffer signs = Unpack(Read(read, {menu.sector + 13, 39264, 0x0faa7fd6}));
			const Buffer letters = Unpack(Read(read, {menu.sector + 33, 16706, 0xa5796c7b}));
			const Buffer frames = Unpack(Read(read, {menu.sector + 1172, 64140, 0x6e8f1b62}));
			const Buffer tables = Unpack(Read(read, {menu.sector + 1299, 66540, 0x71adc554}));
			Picture font;
			const auto keep = [&](const char*, int width, int height, int, const std::vector<u32>& pixels) {
				font = {width, height, pixels};
				return true;
			};
			if (!DecodePlain(signs, EntryAt(signs, 0), "signs", publish) || !DecodeSent(frames, EntryAt(frames, 0), "frames", publish) ||
				!DecodePlain(letters, EntryAt(letters, 0), "", keep) || !PublishLetters(CONDENSED, tables, font, publish) ||
				!DecodePlain(signs, EntryAt(signs, 3), "", keep) || !PublishLetters(HEADLINE, tables, font, publish))
				return false;

			const DiscFile map = InArchive(archive, directory, 0x62b800c6);
			if (map.size == 350208)
				return PublishMap(Read(read, {map.sector, map.size, 0x8428acd3}), publish);
			// The European file is a sector longer. Accept only the same eight packed pictures.
			if (map.size != 352256)
				return false;
			return PublishMap(Read(read, {map.sector + 1, 0x53800, 0xe3a97c3e}), publish, 2048);
		}
		// ---- The game's own display ----

		/// The game leaves out a part and all in it while bit 7 of its flags is set, until it has been worked out for the first time.
		/// Here it does so for bit 15 too, which it never uses. Bit 0 says whether a part is there, and its scripts go by that.
		///
		///     lbu  v0, 0x1c(s0)     lhu  v0, 0x1c(s0)
		///     dsrl v0, v0, 7        andi v0, v0, 0x8080
		///     bnel v0, zero, past
		template <u32 DrawTest>
		std::vector<Switch> GodfatherSwitches(const Memory& m)
		{
			constexpr u32 all = 0xffffffff, HIDE = 0x8000;
			constexpr u32 own = Bit(Item::Health) | Bit(Item::Money), weapon = Bit(Item::Weapon) | Bit(Item::Ammunition);
			constexpr Switch test[] = {
				{own, DrawTest, all, 0x9602001c, 0x9202001c},
				{own, DrawTest + 4, all, 0x30428080, 0x000211fa},
			};
			std::vector<Switch> switches = FixedSwitches(m, test);
			const u32 display = m.Object(DISPLAY), gauges = display ? m.Object(display + GAUGES) : 0;
			const u32 person = PartOf(m, gauges, "hudcontrol_playerhealth"), weapons = PartOf(m, gauges, "hudcontrol_weapons");
			// What the first two have besides stays: what he has taken in a bank, and what he picks up.
			const std::pair<u32, u32> parts[] = {
				{own, PartOf(m, person, "healthContainer")},
				{own, PartOf(m, person, "money_text")},
				{own, PartOf(m, person, "rankPlayer")},
				{weapon, PartOf(m, weapons, "weaponDisplay")},
				{weapon, PartOf(m, weapons, "weaponDisplayIcon")},
				{Bit(Item::Map), PartOf(m, gauges, "hudcontrol_minimap")},
			};
			if (switches.empty())
				return {};
			for (const auto& [items, part] : parts)
			{
				if (!part)
					return {};
				switches.push_back({items, part + PART_FLAGS, HIDE, HIDE, 0, true, part + PART_NAME});
			}
			return switches;
		}

		// Only the test in the drawing code moved. Both programs keep the display and game state in the same places.
		template <u32 DrawTest>
		constexpr Panel PANEL = {
			.read = ReadGodfather,
			.memory = MADE,
			.disc = ReadGodfatherDisc,
			.switches = GodfatherSwitches<DrawTest>,
		};
	} // namespace

	constexpr Panel GodfatherPanel = PANEL<0x3ad7f8>;
	constexpr Panel GodfatherEuropePanel = PANEL<0x3ad838>;
} // namespace GamePanels

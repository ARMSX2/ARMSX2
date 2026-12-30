// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Magna Carta: Tears of Blood, the US disc. It runs on an engine whose objects name their class, and whose classes and functions
// are loaded once, at the start of the game, and to the same addresses each time.

#include "GamePanels/MagnaCartaFrame.h"
#include "panels/MagnaCarta/Layout.h"
#include "GamePanels/Enlarge.h"
#include "GamePanels/Panel.h"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string_view>
#include <tuple>
#include <vector>

namespace GamePanels
{
	using Enlarge::Edge;
	using Enlarge::Image;
	using Enlarge::Pixel;

	namespace
	{
		constexpr u32 DATA = 0x55433c; // the object with all of the game's lists
		constexpr u32 NAMES = 0x56c0b0, NAME_COUNT = 0x56c0b4; // the engine's table of names

		// Every object has its state, what it belongs to, the number of its name, and its class. A state says at ITS_NAME which one it is.
		constexpr u32 STATE = 0xc, OUTER = 0x18, NAME = 0x20, CLASS = 0x24;

		// Classes.
		constexpr u32 LISTS = 0x9ac2a0, MAGI = 0x9af8a0, FIELD_DISPLAY = 0x9ae460, FIGHT_DISPLAY = 0x9aebe0, STATUS = 0x9abee0, PARTY = 0x9abfa0;
		constexpr u32 CHI = 0x9aee20, WINDOW_LIST = 0x9aa0e0, PLAYER = 0xda3540, TEXTURE = 0x9fe190, EVENTS = 0x9ac420;

		constexpr u32 NOBODY = ~0u;

		struct Playing
		{
			u32 lists, magi, party, windows, display;
			bool fight;
		};

		u32 Is(const Memory& m, u32 object, u32 of) { return object && m.Read(object + CLASS) == of ? object : 0; }

		/// A text of the game, without the end of one that is too long.
		std::string_view Text(const Memory& m, u32 at, size_t most)
		{
			if (!at || at >= m.bytes.size())
				return {};
			const std::string_view text(reinterpret_cast<const char*>(m.bytes.data()) + at, std::min<size_t>(most, m.bytes.size() - at));
			return text.substr(0, text.find('\0'));
		}

		std::string_view NameOf(const Memory& m, u32 object)
		{
			const u32 name = object ? m.Read(object + NAME) : 0, table = m.Object(NAMES);
			return table && name && name < m.Read(NAME_COUNT) ? Text(m, m.Object(table + name * 4) + 8, 64) : std::string_view();
		}

		/// Whether the player walks around, or fights. A state is only named, not numbered: there are more than forty.
		bool Shows(std::string_view state, bool fight)
		{
			constexpr std::string_view walks[] = {"Adventure", "NormalMode", "DetectMode", "RestMode", "Detected", "Menu"};
			constexpr std::string_view over[] = {"GameClear", "GameOver", "GameTie", "GameEscape", "Event"};
			const std::string_view of = fight ? "MrtsBattleState" : "MrtsFieldState";
			if (!state.starts_with(of))
				return false;
			const std::string_view which = state.substr(of.size());
			return fight ? std::ranges::find(over, which) == std::end(over) : std::ranges::find(walks, which) != std::end(walks);
		}

		std::optional<Playing> Find(const Memory& m)
		{
			constexpr u32 IS_FILM = 2, DRAWS = 1, DRAWS_FIGHT = 0x800, DRAWS_WINDOWS = 0x8000;
			enum Mode : u8
			{
				FIELD = 1,
				FIGHT = 2,
			};
			Playing p{};
			p.lists = Is(m, m.Object(DATA), LISTS);
			p.magi = p.lists ? Is(m, m.Object(p.lists + 0x7d4), MAGI) : 0;
			p.party = p.lists ? Is(m, m.Object(p.lists + 0x330), PARTY) : 0;
			const u32 info = p.magi ? m.Object(p.magi + 0x21c) : 0, player = info ? Is(m, m.Object(info + 0x358), PLAYER) : 0;
			p.windows = info ? Is(m, m.Object(info + 0x34c), WINDOW_LIST) : 0;
			const u8 mode = p.magi ? m.Read<u8>(p.magi + 0x24b) : 0;
			p.fight = mode == FIGHT;
			p.display = player ? Is(m, m.Object(player + 0x414), p.fight ? FIGHT_DISPLAY : FIELD_DISPLAY) : 0;
			if (!p.party || !p.windows || !p.display || (mode != FIELD && mode != FIGHT))
				return {};
			const u32 state = m.Object(p.magi + STATE), events = Is(m, m.Object(p.magi + 0x57c), EVENTS);
			if (!Shows(NameOf(m, state ? m.Object(state + 4) : 0), p.fight) || !events || m.Read(events + 0x118) & IS_FILM)
				return {};
			if (!(m.Read(p.display + 0x484) & DRAWS) || !(m.Read(p.windows + 0x74) & DRAWS_WINDOWS) || (p.fight && !(m.Read(p.display + 0x76c) & DRAWS_FIGHT)))
				return {};
			return p;
		}

		/// What the game knows of somebody who is with the party.
		u32 FindStatus(const Memory& m, const Playing& p, u32 who)
		{
			constexpr u32 most = 64;
			const u32 list = m.Object(p.lists + 0x220), count = std::min(m.Read(p.lists + 0x224), most);
			for (u32 i = 0; list && i < count; i++)
			{
				const u32 status = Is(m, m.Object(list + i * 4), STATUS);
				if (status && m.Read(status + 0x2c) == who)
					return status;
			}
			return 0;
		}

		/// In the order of the game's own menu: first those who fight.
		bool ReadParty(const Memory& m, const Playing& p, Frame& f)
		{
			MagnaCartaFrame panel{f};
			constexpr u32 fighters = 3;
			s32 count = 0;
			for (const bool fights : {true, false})
			{
				for (u32 i = 0; i < MAGNA_MEMBERS; i++)
				{
					const u32 who = m.Read(p.party + 0x34 + i * 4);
					bool found = false;
					for (u32 j = 0; j < fighters; j++)
						found |= m.Read(p.party + 0x60 + j * 4) == i;
					if (who == NOBODY || found != fights)
						continue;
					const u32 status = FindStatus(m, p, who);
					const s32 level = status ? m.Read<s32>(status + 0xa8) : 0, health = m.Read<s32>(status + 0xac), most = m.Read<s32>(status + 0x34);
					if (level < 1 || level > 0xff || health < 0 || most < 1 || most > 0x7fff)
						return false;
					const s32 gained = std::clamp(m.Read<s32>(status + 0xbc), 0, 100);
					panel.identity(count) = static_cast<s32>(who);
					panel.setLevel(count, panel.level(count) | level);
					panel.setGained(count, panel.gained(count) | gained);
					panel.setFights(count, panel.fights(count) || fights);
					panel.setMost(count, most);
					panel.setHealth(count, std::min(health, most)); // it can be too high until the game's menu is opened
					count++;
				}
			}
			panel.members() = count;
			return count > 0;
		}

		/// Four letters to a value, up to the first thing that is no letter.
		void WriteText(std::string_view text, s32* to, u32 size)
		{
			for (size_t i = 0; i < std::min<size_t>(text.size(), size * 4) && text[i] >= 0x20 && text[i] <= 0x7e; i++)
				to[i / 4] |= text[i] << i % 4 * 8;
		}

		/// The name of the place, which the game's menu has: a list says to which place a part of the world belongs, and another one what
		/// that is called.
		void ReadPlace(const Memory& m, const Playing& p, Frame& f)
		{
			constexpr u32 most = 1000, FIELD_SIZE = 0x10, PLACE_SIZE = 0x40;
			const u32 field = m.Read(p.party + 0x30), fields = m.Object(p.lists + 0xac), places = m.Object(p.lists + 0xa0);
			u32 place = NOBODY;
			for (u32 i = 0; fields && i < std::min(m.Read(p.lists + 0xb0), most) && place == NOBODY; i++)
			{
				if (m.Read(fields + i * FIELD_SIZE + 4) == field)
					place = m.Read(fields + i * FIELD_SIZE + 8);
			}
			for (u32 i = 0; places && place != NOBODY && i < std::min(m.Read(p.lists + 0xa4), most); i++)
			{
				if (m.Read(places + i * PLACE_SIZE) == place)
					return WriteText(Text(m, m.Object(places + i * PLACE_SIZE + 0x28), 32), MagnaCartaFrame{f}.place(), MAGNA_TEXT_SIZE);
			}
		}

		void ReadChi(const Memory& m, const Playing& p, Frame& f)
		{
			MagnaCartaFrame panel{f};
			// Where nobody fights, as in a town, there is none of any element.
			constexpr u32 NOW = 0x2c, MOST = 0x4c;
			const u32 chi = Is(m, m.Object(p.magi + 0x3ec), CHI);
			bool any = p.fight;
			for (u32 i = 0; chi && i < MAGNA_ELEMENTS; i++)
			{
				const float value = m.Read<float>(chi + NOW + i * 4);
				any |= value > 0 || m.Read<float>(chi + MOST + i * 4) > 0;
				if (value > 0)
					panel.setChi(i, static_cast<s32>(std::min(value, 14.0f)));
			}
			if (!any)
				panel.magnaChi() = -1;
		}

		/// Clockwise from the upper edge of the map's picture, in degrees, for a direction of the engine: 65536 to a circle, clockwise from
		/// the right.
		s32 Heading(u32 yaw) { return static_cast<s32>(((yaw + 0x4000 & 0xffff) * 360 + 0x8000) >> 16) % 360; }

		void ReadMap(const Memory& m, const Playing& p, Frame& f)
		{
			MagnaCartaFrame panel{f};
			constexpr u32 LOCATION = 0xd0, YAW = 0xe0, MARK_SIZE = 0x20;
			constexpr s32 SIDE = 127 * 16, SEEN = 73 * 16; // of the picture and of what the game shows of it, in sixteenths of its dots
			const u32 picture = Is(m, m.Object(p.display + 0x4a8), TEXTURE), plug = m.Object(p.magi + 0x3b0), pawn = plug ? m.Object(plug + 0x1ec) : 0;
			const u32 turn = m.Read<u8>(p.display + 0x51c);
			const float width = m.Read<float>(p.display + 0x4e0), height = m.Read<float>(p.display + 0x4e4);
			if (!picture || !pawn || turn > 3)
				return;
			// In a menu or a shop the game hides the map, but keeps it. The picture is alone in its package, and that is named by a number.
			s32 number = 0;
			for (const char digit : NameOf(m, m.Object(picture + OUTER)))
			{
				if (digit < '0' || digit > '9' || number > 99999)
					return;
				number = number * 10 + digit - '0';
			}
			const auto place = [&](u32 at) -> std::optional<std::pair<s32, s32>> {
				const float x = (m.Read<float>(at) - m.Read<float>(p.display + 0x4d8)) / width * SIDE;
				const float y = (m.Read<float>(at + 4) - m.Read<float>(p.display + 0x4dc)) / height * SIDE;
				if (!(std::abs(x) < 8 * SIDE) || !(std::abs(y) < 8 * SIDE))
					return {};
				return std::pair{static_cast<s32>(std::lround(x)), static_cast<s32>(std::lround(y))};
			};
			const auto here = place(pawn + LOCATION);
			if (!here)
				return;
			panel.scene() = number;
			panel.magnaTurn() = static_cast<s32>(turn);
			std::tie(panel.east(), panel.north()) = *here;
			panel.facing() = Heading(m.Read(pawn + YAW));
			const u32 marks = m.Object(p.display + 0x4ac), count = std::min(m.Read(p.display + 0x4b0), 256u);
			for (u32 i = 0; marks && i < count && panel.nearby() < s32{MAGNA_MARKS}; i++)
			{
				const u32 mark = marks + i * MARK_SIZE, object = m.Object(mark + 4);
				const auto there = place(object ? object + LOCATION : mark + 8);
				const u32 kind = m.Read<u8>(mark);
				if (!there || kind >= MAGNA_KINDS || std::abs(there->first - here->first) > SEEN || std::abs(there->second - here->second) > SEEN)
					continue;
				const u32 index = panel.nearby()++;
				panel.setMarkEast(index, there->first);
				panel.setMarkNorth(index, there->second);
				panel.setMarkKind(index, kind);
				panel.setHeading(index, Heading(m.Read(object ? object + YAW : mark + 0x18)));
			}
		}

		/// The skill that a fighter would use next, and the style that it belongs to. The game has both in the window of the one who is chosen.
		void ReadSkill(const Memory& m, const Playing& p, u32 fighter, u32 index, MagnaCartaFrame panel)
		{
			constexpr u32 STYLES = 3, SKILLS = 0x548, SKILLS_SIZE = 0x70, NEXT = 0x3c, LEARNED_SIZE = 0xc, STYLE_SIZE = 0x64, ELEMENT_SIZE = 0x4c, CONFUSED = 0x6c8;
			if (m.Object(p.magi + 0x3b0) == fighter)
				panel.setChosen(index, true);
			const u32 character = m.Object(fighter + 0x20c), status = character ? Is(m, m.Object(character + 0x60), STATUS) : 0;
			const u32 style = status ? m.Read(status + 0x98) : STYLES;
			if (style >= STYLES)
				return;
			// Three styles are ready for a fight, and are named by their places in the list of those that the fighter has learned.
			const u32 learned = m.Object(status + 0xe4), place = m.Read(status + 0x9c + style * 4);
			const u32 number = learned && place < std::min(m.Read(status + 0xe8), 64u) ? m.Read(learned + place * LEARNED_SIZE) : NOBODY;
			const u32 styles = m.Object(p.lists + 0x40), count = std::min(m.Read(p.lists + 0x44), 512u);
			for (u32 i = 0; styles && number != NOBODY && i < count; i++)
			{
				if (m.Read(styles + i * STYLE_SIZE) == number)
				{
					WriteText(Text(m, m.Object(styles + i * STYLE_SIZE + 4), 32), panel.style(index), MAGNA_NAME_SIZE);
					break;
				}
			}
			const u32 skill = fighter + SKILLS + style * SKILLS_SIZE + NEXT, element = m.Read(skill + 0x20);
			if (m.Read(skill) == NOBODY || element < 1 || element > MAGNA_ELEMENTS)
				return;
			WriteText(Text(m, m.Object(skill + 4), 32), panel.skill(index), MAGNA_NAME_SIZE);
			panel.setElement(index, element);
			const u32 elements = m.Object(p.lists + 0x64);
			if (!elements || m.Read(p.lists + 0x68) != MAGNA_ELEMENTS || m.Read<float>(fighter + CONFUSED) != -1.0f)
				return;
			panel.setKnown(index, true);
			for (u32 i = 0; i < 3; i++)
			{
				if (m.Read(elements + (element - 1) * ELEMENT_SIZE + 0x20 + i * 4))
					panel.setButtons(index, panel.buttons(index) | (1 << i));
			}
		}

		void ReadFighters(const Memory& m, const Playing& p, Frame& f)
		{
			MagnaCartaFrame panel{f};
			const u32 team = m.Object(p.magi + 0x390), list = team ? m.Object(team + 0x38) : 0, count = list ? std::min(m.Read(team + 0x3c), 8u) : 0;
			for (u32 i = 0; i < std::min<u32>(panel.members(), MAGNA_FIGHTERS); i++)
			{
				const u32 who = panel.who(i);
				for (u32 j = 0; panel.fights(i) && j < count; j++)
				{
					const u32 fighter = m.Object(list + j * 4), character = fighter ? m.Object(fighter + 0x20c) : 0;
					const u32 status = character ? Is(m, m.Object(character + 0x60), STATUS) : 0;
					if (status && m.Read(status + 0x2c) == who)
					{
						ReadSkill(m, p, fighter, i, panel);
						break;
					}
				}
			}
		}

		/// The gauges of a fight, as far as the game has them on its screen then.
		void ReadFight(const Memory& m, const Playing& p, Frame& f)
		{
			MagnaCartaFrame panel{f};
			constexpr u32 GAUGES = 0x540;
			constexpr float FULL = 186; // the length of a full gauge
			const auto part = [&](u32 at) {
				const float value = m.Read<float>(p.display + GAUGES + at);
				return value > 0 ? static_cast<s32>(std::lround(std::min(value / FULL, 1.0f) * 1000)) : 0;
			};
			panel.magnaLead() = part(0x10);
			panel.magnaFoeLead() = part(0x14);
			panel.magnaLeadCost() = part(0x18);
			panel.magnaFoeLeadCost() = part(0x1c);
		}

		bool ReadMagnaCarta(const Memory& m, Frame& f)
		{
			MagnaCartaFrame panel{f};
			const std::optional<Playing> p = Find(m);
			if (!p || !ReadParty(m, *p, f))
				return false;
			panel.inFight() = p->fight;
			panel.money() = std::max(m.Read<s32>(p->lists + 0x7ec), 0);
			ReadChi(m, *p, f);
			if (p->fight)
			{
				ReadFight(m, *p, f);
				ReadFighters(m, *p, f);
			}
			else
			{
				ReadPlace(m, *p, f);
				ReadMap(m, *p, f);
			}
			return true;
		}

		// ---- Pictures ------------------------------------------------------------------------------------------------------

		// One archive on the disc has a file for each package of the engine. In it are blocks, each with its size before and after packing.
		constexpr u32 ARCHIVE = 756734, FILES = 4099, FILE_NAMES = 180969; // its sector, and that of the list of names in it
		constexpr Extent SIGN_FILE = {769482, 53173, 0xa7b23307}, FACE_FILE = {772425, 45435, 0xe346833f}, WALL_FILE = {826285, 61736, 0x25243fa3}, PLATE_FILE = {769444, 19307, 0x6d22ff7b};
		constexpr u32 ENGINE_FILE = 747339; // its sector

		Buffer Unpack(Bytes file)
		{
			constexpr u32 most = 0x8000;
			Buffer data;
			for (size_t at = 0; at + 8 <= file.size();)
			{
				const u32 size = Word(&file[at]), packed = Word(&file[at + 4]);
				if (!packed)
					break;
				if (size > most || packed > file.size() - at - 8)
					return {};
				const size_t start = data.size();
				data.resize(start + size);
				uLongf unpacked = size;
				if (uncompress(data.data() + start, &unpacked, &file[at + 8], packed) != Z_OK || unpacked != size)
					return {};
				at += 8 + packed;
			}
			return data;
		}

		/// A picture with a byte for each dot and a palette of 256 colours, which are red, green, blue and 255. The first one stands for
		/// nothing.
		std::vector<u32> Colours(Bytes package, u32 pixels, u32 palette, s32 width, s32 height)
		{
			const size_t size = size_t(width) * height;
			if (package.size() < pixels + size || package.size() < palette + 1024)
				return {};
			std::vector<u32> colours;
			for (size_t i = 0; i < size; i++)
			{
				const u8 index = package[pixels + i];
				const u8* colour = &package[palette + index * 4];
				colours.push_back(index ? 0xff000000 | colour[0] << 16 | colour[1] << 8 | colour[2] : 0);
			}
			return colours;
		}

		/// Publishes a part of a picture so many times as large, with sharp edges.
		void Draw(const Image& from, s32 left, s32 top, s32 width, s32 height, s32 larger, std::vector<u32>& to, s32 row, s32 x0, s32 y0)
		{
			for (s32 y = 0; y < height * larger; y++)
			{
				for (s32 x = 0; x < width * larger; x++)
				{
					const std::array<float, 4> at = from.At((x + 0.5f) / larger - 0.5f + left, (y + 0.5f) / larger - 0.5f + top, left, top, left + width, top + height);
					if (at[3] > 0.01f)
						to[size_t(y0 + y) * row + x0 + x] = Pixel(at[0] / at[3], at[1] / at[3], at[2] / at[3], Edge(at[3], larger));
				}
			}
		}

		/// The game adds some pictures to what is behind them, so that black is nothing.
		void AddLight(std::vector<u32>& colours)
		{
			for (u32& c : colours)
			{
				const u32 red = c >> 16 & 0xff, green = c >> 8 & 0xff, blue = c & 0xff, most = std::max({red, green, blue});
				c = most ? most << 24 | red * 255 / most << 16 | green * 255 / most << 8 | blue * 255 / most : 0;
			}
		}

		bool PublishFaces(const SectorReader& read, const Publish& publish)
		{
			constexpr s32 WIDTH = 79, HEIGHT = 68, LARGER = 3, ROW = MAGNA_FACES * WIDTH * LARGER;
			struct Piece
			{
				u8 who;
				s16 left, top, height, down;
			};
			// The last two are in two pieces.
			constexpr Piece PIECES[] = {{0, 0, 1, HEIGHT, 0}, {1, 80, 1, HEIGHT, 0}, {4, 0, 70, HEIGHT, 0}, {6, 160, 70, HEIGHT, 0}, {7, 80, 139, HEIGHT, 0},
				{8, 160, 139, HEIGHT, 0}, {9, 160, 1, HEIGHT, 0}, {10, 80, 70, HEIGHT, 0}, {11, 0, 139, HEIGHT, 0}, {5, 0, 208, 47, 0}, {5, 160, 209, 21, 47},
				{12, 80, 208, 47, 0}, {12, 161, 232, 21, 47}};
			const Buffer package = Unpack(Read(read, FACE_FILE));
			const std::vector<u32> colours = Colours(package, 0x6b9, 0x278, 256, 256);
			if (colours.empty())
				return false;
			const Image image(256, 256, colours);
			std::vector<u32> faces(size_t(ROW) * HEIGHT * LARGER);
			for (const Piece& piece : PIECES)
				Draw(image, piece.left, piece.top, WIDTH, piece.height, LARGER, faces, ROW, piece.who * WIDTH * LARGER, piece.down * LARGER);
			return publish("faces", ROW, HEIGHT * LARGER, -1, faces);
		}

		bool PublishSigns(const SectorReader& read, const Publish& publish)
		{
			constexpr s32 SIDE = 256, LARGER = 3, LIGHTS = 128;
			const Buffer package = Unpack(Read(read, SIGN_FILE));
			const std::vector<u32> colours = Colours(package, 0x9873, 0xf91, SIDE, SIDE);
			std::vector<u32> lights = Colours(package, 0x17d9, 0x78b, LIGHTS, LIGHTS);
			if (colours.empty() || lights.empty())
				return false;
			std::vector<u32> signs(size_t(SIDE) * SIDE * LARGER * LARGER);
			Draw(Image(SIDE, SIDE, colours), 0, 0, SIDE, SIDE, LARGER, signs, SIDE * LARGER, 0, 0);
			AddLight(lights);
			return publish("signs", SIDE * LARGER, SIDE * LARGER, -1, signs) && publish("lights", LIGHTS, LIGHTS, -1, lights);
		}

		bool PublishWall(const SectorReader& read, const Publish& publish)
		{
			std::vector<u32> wall = Colours(Unpack(Read(read, WALL_FILE)), 0x6be, 0x279, 256, 256);
			for (u32& colour : wall)
				colour |= 0xff000000;
			return !wall.empty() && publish("wall", 256, 256, -1, wall);
		}

		/// What lies behind each of the party in the game's menu: brown for those who fight, grey for the others.
		bool PublishPlates(const SectorReader& read, const Publish& publish)
		{
			constexpr s32 LEFT = 118, TOP = 139, WIDTH = 137, HEIGHT = 72, LARGER = 4;
			const std::vector<u32> colours = Colours(Unpack(Read(read, PLATE_FILE)), 0x6ba, 0x279, 256, 256);
			if (colours.empty())
				return false;
			std::vector<u32> plates(size_t(WIDTH) * HEIGHT * LARGER * LARGER);
			Draw(Image(256, 256, colours), LEFT, TOP, WIDTH, HEIGHT, LARGER, plates, WIDTH * LARGER, 0, 0);
			return publish("plates", WIDTH * LARGER, HEIGHT * LARGER, -1, plates);
		}

		/// The engine's own lettering, whose table has five numbers for each character: its place, its size and how far it is to the next one.
		bool PublishLetters(const SectorReader& read, const Publish& publish)
		{
			constexpr u32 TABLE = 0x393a9, PIXELS = 0x6a102, SECTOR = 2048, ENTRY = 20;
			constexpr s32 SIDE = 256, WIDTH = 24, HEIGHT = 26, LARGER = 3, FIRST = ' ', COLUMNS = 24;
			const auto part = [&](u32 at, u32 size, u32 crc) {
				const u32 from = at / SECTOR, to = (at + size + SECTOR - 1) / SECTOR;
				Buffer data = Read(read, {ENGINE_FILE + from, (to - from) * SECTOR, crc});
				return data.empty() ? data : Buffer(data.begin() + at % SECTOR, data.begin() + at % SECTOR + size);
			};
			const Buffer table = part(TABLE, 128 * ENTRY, 0x21430c2a), pixels = part(PIXELS, SIDE * SIDE, 0xf7d4ce5a);
			if (table.empty() || pixels.empty())
				return false;
			std::vector<u32> colours;
			for (const u8 light : pixels)
				colours.push_back(static_cast<u32>(std::lround(std::sqrt(light / 255.0f) * 255)) << 24 | 0xffffff); // the thin strokes are faint
			const Image image(SIDE, SIDE, colours);
			constexpr s32 ROWS = (static_cast<s32>(MAGNA_LETTERS.size()) + COLUMNS - 1) / COLUMNS, CELL = WIDTH * LARGER, LINE = HEIGHT * LARGER, ROW = COLUMNS * CELL;
			std::vector<u32> letters(size_t(ROW) * ROWS * LINE);
			for (s32 i = 0; i < static_cast<s32>(MAGNA_LETTERS.size()); i++)
			{
				const u8* entry = &table[(FIRST + i) * ENTRY];
				Draw(image, Word(entry), Word(entry + 4), std::min<s32>(Word(entry + 8), WIDTH), HEIGHT, LARGER, letters, ROW, i % COLUMNS * CELL, i / COLUMNS * LINE);
			}
			return publish("letters", ROW, ROWS * LINE, -1, letters);
		}

		/// The small map of a part of the world, by the number of its package. The names in the archive are in order.
		bool PublishMap(const SectorReader& read, s32 number, const Publish& publish)
		{
			constexpr u32 NAME_SIZE = 48, SECTOR = 2048;
			constexpr s32 SIDE = 128, LARGER = 5;
			char name[16];
			std::snprintf(name, sizeof(name), "%08d.lin", number);
			const auto number_at = [&](u32 sector, u32 at, std::array<u8, 48>& to) {
				std::array<u8, SECTOR * 2> bytes;
				if (!read(ARCHIVE + sector + at / SECTOR, bytes))
					return false;
				std::memcpy(to.data(), &bytes[at % SECTOR], to.size());
				return true;
			};
			std::array<u8, 48> entry;
			u32 low = 1, high = FILES;
			while (low < high)
			{
				const u32 middle = (low + high) / 2;
				if (!number_at(FILE_NAMES, middle * NAME_SIZE, entry))
					return false;
				if (std::memcmp(entry.data(), name, 12) < 0)
					low = middle + 1;
				else
					high = middle;
			}
			if (!number_at(FILE_NAMES, low * NAME_SIZE, entry) || std::memcmp(entry.data(), name, 12) || !number_at(0, 8 + low * 8, entry))
				return false;
			const u32 at = Word(entry.data()), size = Word(entry.data() + 4);
			if (at % SECTOR || size > 0x10000)
				return false;
			Buffer file((size + SECTOR - 1) / SECTOR * SECTOR);
			if (!read(ARCHIVE + at / SECTOR, file))
				return false;
			file.resize(size);
			// The package ends with the picture, its size and ten bytes. Its palette is behind the number of its colours.
			const Buffer package = Unpack(file);
			const u32 pixels = package.size() < SIDE * SIDE + 0x600 ? 0 : static_cast<u32>(package.size()) - 10 - SIDE * SIDE;
			u32 palette = 0;
			for (u32 i = 0x200; pixels && !palette && i < 0x300; i++)
			{
				const auto solid = [&] {
					for (u32 colour = 0; colour < 256; colour++)
					{
						if (package[i + 2 + colour * 4 + 3] != 0xff)
							return false;
					}
					return true;
				};
				if (package[i] == 0x40 && package[i + 1] == 4 && solid())
					palette = i + 2;
			}
			if (!palette)
				return false;
			std::vector<u32> colours = Colours(package, pixels, palette, SIDE, SIDE), map(size_t(SIDE) * SIDE * LARGER * LARGER);
			AddLight(colours);
			const Image image(SIDE, SIDE, colours);
			for (s32 y = 0; y < SIDE * LARGER; y++)
			{
				for (s32 x = 0; x < SIDE * LARGER; x++)
				{
					const std::array<float, 4> c = image.At((x + 0.5f) / LARGER - 0.5f, (y + 0.5f) / LARGER - 0.5f, 0, 0, SIDE, SIDE);
					if (c[3] > 0.01f)
						map[size_t(y) * SIDE * LARGER + x] = Pixel(c[0] / c[3], c[1] / c[3], c[2] / c[3], c[3]);
				}
			}
			return publish("map", SIDE * LARGER, SIDE * LARGER, -1, map);
		}

		bool PublishMagnaCarta(const SectorReader& read, s32 scene, const Publish& publish)
		{
			const bool map = scene <= 0 || PublishMap(read, scene, publish);
			return PublishLetters(read, publish) && PublishFaces(read, publish) && PublishSigns(read, publish) && PublishWall(read, publish) &&
				   PublishPlates(read, publish) && map;
		}

		// ---- The game's own display ----------------------------------------------------------------------------------------

		/// The function that draws the display calls one function for each part of it and says where on the screen it goes. The code is data of
		/// the engine, and a place in it is the number of a float after 0x1e. Here it becomes 1000, which is to the right of the picture. A jump
		/// over the call would not do: when the engine collects its garbage it reads all code from its start to its end, and what is left of
		/// the call then stands for anything.
		std::vector<Switch> MagnaCartaSwitches(const Memory& m)
		{
			constexpr u32 FIELD = 0x1012a70, FIGHT = 0xfdfd60; // the code of the two displays
			static constexpr Switch words[] = {
				{Bit(Item::Map), FIELD + 0x20, 0xffffffff, 0x447a0000, 0x43eb0000, true},
				{Bit(Item::Energy), FIELD + 0x78, 0xffffffff, 0x1e447a00, 0x1e000000, true},
				{Bit(Item::Party), FIGHT + 0x134, 0x00ffffff, 0x00447a00, 0x0043be00, true},
				{Bit(Item::Energy), FIGHT + 0x150, 0xffffffff, 0x3f39447a, 0x3f390000, true},
			};
			return FixedSwitches(m, words);
		}
	} // namespace

	constexpr Panel MagnaCartaPanel = {
		.read = ReadMagnaCarta,
		.memory = {},
		.disc = PublishMagnaCarta,
		.switches = MagnaCartaSwitches,
	};
} // namespace GamePanels

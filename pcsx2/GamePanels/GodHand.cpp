// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// God Hand, the US disc. Its program keeps the names of its functions and variables; the ones here are its own.

#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace GamePanels
{
	namespace
	{
		constexpr u32 PLAYER = 0x747a94; // Getplayer
		constexpr u32 PLAYER_METHODS = 0x41d220; // the table of his class
		constexpr u32 CORE_SAVE = 0x569b70; // points at what the game keeps of him from one area to the next
		constexpr u32 TENSION = 0x5cb000; // g_HeatSys

		// Words of Sys with a bit for each thing that is on or stopped. The game's display goes by these when it draws itself.
		constexpr u32 NO_DISPLAY = 0x747a2c, STATE = 0x747a24, KEEPS_PLAYING = 0x747a34, ONLY_MESSAGES = 0x747a80;

		constexpr u32 LOADING = 0x3c2554; // a byte that is not 0 while "Now Loading" is on the screen, also when he is there already

		// The parts of the game's display (Cockpit) have fixed places.
		constexpr u32 GAUGES = 0x4644e0, RADAR = 0x464760, WHEEL = 0x464f20, GOLD = 0x465b60;
		constexpr u32 METHODS = 0x80; // in each part, the table of its class

		constexpr u32 MOVES = 114; // how many there are
		constexpr u32 WHEEL_MOVES = 31, NOTHING = 31;
		constexpr u32 MOST_ORBS = 6;

		// Where the levels end, in the game's points. The last has no number there but says DIE.
		constexpr s32 LEVELS[HAND_LEVELS] = {1000, 3000, 4000, 5000};

		// What a move from the wheel costs, in the order of the game's numbers for them.
		constexpr u8 COSTS[WHEEL_MOVES] = {1, 1, 1, 1, 1, 2, 3, 1, 2, 3, 2, 1, 2, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 2, 3, 1, 1, 1, 2, 1, 2};

		// The names of the moves on the wheel, each a picture of its own: plain above, and lit below. They are one after the
		// other, but not in the order of their numbers.
		constexpr u32 LABELS = 0x8f03b0, LABEL_SIZE = 0x2440, LABELS_CRC = 0xa48a6267;
		constexpr u32 LABEL_PIXELS = 0x40, LABEL_PALETTE = 0x2040; // in each
		constexpr u8 LABEL_PLACES[WHEEL_MOVES] = {0, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 17, 16, 18, 20, 21, 22, 23, 24, 25, 26, 30,
			27, 19, 28, 29, 1};

		/// The place on the wheel of the move that is up for choice, or -1 while the wheel is closed.
		s32 ChoiceOnWheel(const Memory& m, const s32* wheel)
		{
			// The game makes a list of the moves that he can do now, by their pictures, and shows it from the one after the first.
			const s32 count = m.Read<s16>(WHEEL + 0x3b2), first = m.Read<s16>(WHEEL + 0x422);
			if (m.Read<s16>(WHEEL + 0x41e) != 2 || count > static_cast<s32>(HAND_WHEEL_SIZE) || first < 0 || first >= count)
				return -1;
			const u32 place = (m.Read(WHEEL + 0x2a8 + (first + 1) % count * 4) - LABELS) / LABEL_SIZE;
			for (u32 i = 0; i < HAND_WHEEL_SIZE; i++)
			{
				if (wheel[i] >= 0 && LABEL_PLACES[wheel[i] & 0xff] == place)
					return i;
			}
			return -1;
		}

		/// The marks that the game has worked out for its own radar.
		void ReadRadar(const Memory& m, Frame& f)
		{
			constexpr float radius = 38, east = 455, north = 65; // of the radar on the game's screen
			constexpr u32 blinking = 4; // the drawing turns it into the kind before
			const u32 count = m.Read(RADAR + 0x49c);
			if (count > 64)
				return;
			for (u32 i = 0; i < std::min(count, HAND_MOST_MARKS); i++)
			{
				const u32 at = RADAR + 0x9c + i * 16;
				u32 kind = m.Read<u8>(at + 12);
				float right = m.Read<float>(at), ahead = m.Read<float>(at + 4);
				// It draws each mark five times over, so that a faint one is stronger than its colour says.
				const float gap = 1 - std::min(m.Read<u8>(at + 11) / 128.0f, 1.0f);
				u32 strength = std::lround(63 * (1 - gap * gap * gap * gap * gap));
				if (kind == HAND_RIM || kind == HAND_GOAL_RIM)
				{
					const float turn = right; // clockwise from ahead of him
					right = std::sin(turn);
					ahead = std::cos(turn);
					strength = 63;
				}
				else
				{
					right = (right - east) / radius;
					ahead = (north - ahead) / radius;
				}
				if (kind == blinking)
					kind--;
				if (kind > HAND_GOAL_RIM || !(std::abs(right) <= 1.02f && std::abs(ahead) <= 1.02f))
					continue;
				f[Points + HAND_MARKS + f[Nearby]++] = static_cast<u32>(std::lround(right * 1000)) << 21 |
					(static_cast<u32>(std::lround(ahead * 1000)) & 0x7ff) << 10 | strength << 4 | kind;
			}
		}

		bool ReadGodHand(const Memory& m, Frame& f)
		{
			const u32 player = m.Object(PLAYER), save = m.Object(CORE_SAVE);
			if (m.Read(player + 0x214) != PLAYER_METHODS)
				return false;
			if (m.Read(NO_DISPLAY) >> 31 || (m.Read(ONLY_MESSAGES) & 0x2000000) || ((m.Read(STATE) & 8) && !(m.Read(KEEPS_PLAYING) & 0x800)))
				return false;

			// The second is set from the moment he goes on after a defeat, a little before the game loads.
			if (m.Read<u8>(LOADING) || (m.Read(STATE) & 0x4000000))
				return false;

			const s32 health = m.Read<s32>(save + 0x84), capacity = m.Read<s32>(save + 0x80);
			// Without health he still lies there for some seconds with the game's gauges on, until it asks whether to go on.
			if (health < 0 || health > capacity || capacity <= 0 || capacity > 1000)
				return false;
			if (m.Read<s16>(player + 0x54a) != health || m.Read<s16>(player + 0x548) != capacity)
				return false;
			const float tension = m.Read<float>(TENSION + 4), most = m.Read<float>(TENSION), needed = m.Read<float>(TENSION + 12);
			if (!(tension >= 0 && tension <= most && most <= 1000 && needed >= 0 && needed <= most))
				return false;
			const s32 gold = m.Read<s32>(save + 0x20), points = m.Read<s16>(save + 0x1c);
			if (gold < 0 || gold > 999999 || points < 0)
				return false;
			const u32 room = m.Read<u8>(save + 0x156);
			if (room > MOST_ORBS)
				return false;

			f[Health] = health;
			f[Capacity] = capacity;
			f[Tension] = std::lround(tension);
			f[TensionCap] = std::lround(most);
			f[TensionNeeded] = std::lround(needed);
			f[Unleashed] = m.Read<u8>(TENSION + 0x10) != 0;
			f[Money] = gold;
			f[OrbsCap] = room;
			for (u32 i = 0; i < room; i++)
				f[Orbs] += m.Read<u8>(save + 0xa8 + i) != 0;

			const u32 level = std::min<u32>(std::upper_bound(LEVELS, LEVELS + HAND_LEVELS, points) - LEVELS, HAND_LEVELS - 1);
			const s32 from = level ? LEVELS[level - 1] : 0;
			f[Level] = level + 1;
			f[Progress] = std::min((points - from) * 1000 / (LEVELS[level] - from), 1000);

			s32* const values = &f[Points];
			std::fill_n(values, HAND_MARKS, -1);
			// The first list is the chain on one button; the others hold one move each.
			for (u32 list = 0; list < HAND_LISTS; list++)
			{
				const u32 at = save + 0x1b0 + list * 0x24, count = m.Read(at + 0x20);
				if (count > HAND_CHAIN)
					return false;
				for (u32 i = 0; i < std::min(count, list ? 1 : HAND_CHAIN); i++)
				{
					const u32 move = m.Read(at + i * 4);
					if (move >= MOVES)
						return false;
					values[list ? HAND_CHAIN + list - 1 : i] = move;
				}
			}
			for (u32 i = 0; i < HAND_WHEEL_SIZE; i++)
			{
				const u32 move = m.Read<u8>(save + 0x98 + i);
				if (move > NOTHING)
					return false;
				if (move != NOTHING)
					values[HAND_WHEEL + i] = COSTS[move] << 8 | move;
			}
			f[Selected] = ChoiceOnWheel(m, values + HAND_WHEEL);
			ReadRadar(m, f);
			return true;
		}

		// The names of the moves, and after them those on the wheel: texts in the numbers of the game's letters. The list they
		// are in stays at one place.
		constexpr u32 TEXTS = 0x947110, TEXTS_SIZE = 0x2424, TEXTS_CRC = 0x0835001a, FIRST_NAME = 78, FIRST_WHEEL_NAME = 209;

		bool GatherNames(Bytes memory, Buffer& data)
		{
			const Bytes texts = memory.subspan(TEXTS, TEXTS_SIZE);
			data.assign(texts.begin(), texts.end());
			return Checksum(data) == TEXTS_CRC;
		}

		/// A letter in ASCII, or 0 for one that no name has.
		char Letter(u32 number)
		{
			if (number >= 54 && number < 64)
				return static_cast<char>('0' + number - 54);
			if (number >= 64 && number < 90)
				return static_cast<char>('A' + number - 64);
			if (number >= 90 && number < 116)
				return static_cast<char>('a' + number - 90);
			return number == 53 ? ' ' : number == 31 ? '-' : number == 35 ? '!' : 0;
		}

		bool PublishNames(Bytes data, const Publish& publish)
		{
			const Memory texts{data};
			std::vector<std::array<char, HAND_NAME>> names(MOVES + WHEEL_MOVES);
			for (u32 i = 0; i < names.size(); i++)
			{
				u32 at = texts.Read(4 + (i < MOVES ? FIRST_NAME + i : FIRST_WHEEL_NAME + i - MOVES) * 8);
				constexpr u16 colour = 0xb602;
				if (texts.Read<u16>(at) == colour) // before a name on the wheel, with the number of the colour after it
					at += 4;
				// The last character stays 0.
				for (u32 k = 0; k + 1 < HAND_NAME; k++)
				{
					if (!(names[i][k] = Letter(texts.Read<u16>(at + k * 2))))
						break;
				}
			}
			return PublishNumbers(publish, "moves", names);
		}

		constexpr Drawing NAMES = {GatherNames, PublishNames};

		// The game's letters, 16 to a row. Each pixel has two bits for each of two letters: one with an even number in the upper
		// ones, and the next one in the lower ones.
		constexpr u32 LETTERS = 0x936c10, LETTERS_SIZE = 0x10000, LETTERS_CRC = 0x4066d5c6;
		constexpr int LETTER = 32, LETTERS_IN_ROW = 16, LETTERS_WIDTH = LETTER * LETTERS_IN_ROW, LETTERS_HEIGHT = 256;

		bool GatherLetters(Bytes memory, Buffer& data)
		{
			const Bytes pixels = memory.subspan(LETTERS, LETTERS_SIZE);
			data.assign(pixels.begin(), pixels.end());
			return Checksum(data) == LETTERS_CRC;
		}

		bool PublishLetters(Bytes data, const Publish& publish)
		{
			constexpr Texture both = {"letters", LETTERS_WIDTH, LETTERS_HEIGHT, 4, Layout::Pages, 0, 0};
			constexpr u32 shades[] = {0, 0x80ffffff, 0x60ffffff, 0x40ffffff};
			std::vector<u32> sheet(LETTERS_WIDTH * LETTERS_HEIGHT);
			for (int odd = 0; odd < 2; odd++)
			{
				// This layout has the second half of a palette 64 colours after the first.
				std::array<u32, 64 + 8> palette{};
				for (u32 i = 0; i < 16; i++)
					palette[i / 8 * 64 + i % 8] = shades[odd ? i & 3 : i >> 2];
				const Bytes colours{reinterpret_cast<const u8*>(palette.data()), sizeof(palette)};
				const bool decoded = Decode(both, data, colours, [&](const char*, int, int, int, const std::vector<u32>& pixels) {
					for (int i = 0; i < LETTERS_WIDTH * LETTERS_HEIGHT; i++)
					{
						const int letter = (i / LETTERS_WIDTH / LETTER * LETTERS_IN_ROW + i % LETTERS_WIDTH / LETTER) * 2 + odd;
						const int row = letter / LETTERS_IN_ROW * LETTER + i / LETTERS_WIDTH % LETTER;
						if (row < LETTERS_HEIGHT)
							sheet[row * LETTERS_WIDTH + letter % LETTERS_IN_ROW * LETTER + i % LETTER] = pixels[i];
					}
					return true;
				});
				if (!decoded)
					return false;
			}
			return publish("letters", LETTERS_WIDTH, LETTERS_HEIGHT, -1, sheet);
		}

		constexpr Drawing LETTER_SHEET = {GatherLetters, PublishLetters};

		bool GatherLabels(Bytes memory, Buffer& data)
		{
			const Bytes labels = memory.subspan(LABELS, LABEL_SIZE * WHEEL_MOVES);
			data.assign(labels.begin(), labels.end());
			return Checksum(data) == LABELS_CRC;
		}

		bool PublishLabels(Bytes data, const Publish& publish)
		{
			for (u32 i = 0; i < WHEEL_MOVES; i++)
			{
				const std::string name = "wheel" + std::to_string(i);
				const Texture label = {name.c_str(), 128, 64, 8, Layout::Linear, 0, 0};
				const u32 at = LABEL_PLACES[i] * LABEL_SIZE;
				if (data.size() < at + LABEL_SIZE ||
					!Decode(label, data.subspan(at + LABEL_PIXELS), data.subspan(at + LABEL_PALETTE), publish))
					return false;
			}
			return true;
		}

		constexpr Drawing WHEEL_LABELS = {GatherLabels, PublishLabels};

		constexpr Texture Drawn(const char* name, const Drawing& drawing)
		{
			return {name, 0, 0, 8, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &drawing};
		}

		// The game keeps them all in main memory from the start on.
		constexpr Texture GOD_HAND_TEXTURES[] = {
			Drawn("moves", NAMES),
			Drawn("letters", LETTER_SHEET),
			Drawn("labels", WHEEL_LABELS),
			{"numbers", 128, 128, 8, Layout::Upload, 0x983230, 0x987330, 0x86b5e66b},
			{"die", 128, 128, 8, Layout::Upload, 0x98f2f0, 0x9933f0, 0xc87ba360},
			{"buttons", 128, 128, 8, Layout::Upload, 0x9aee50, 0x9b2f50, 0xc8978a1f},
			{"ring", 128, 128, 8, Layout::Upload, 0x9c8630, 0x9cc730, 0x2269b101},
			{"radar", 128, 256, 8, Layout::Upload, 0xa0cab0, 0xa14bb0, 0x455cb619},
			{"skulls", 128, 64, 8, Layout::Linear, 0x993830, 0x995830, 0x1c0ecc36, 0xd6dadf78},
			{"skulls2", 128, 64, 8, Layout::Linear, 0x995c70, 0x997c70, 0x3009572c, 0x8f74ad7f},
			{"gold", 128, 64, 8, Layout::Linear, 0x9980b0, 0x99a0b0, 0xaacc92a9, 0x89814d37},
			{"level", 128, 128, 4, Layout::Linear, 0x9b57d0, 0x9b77d0, 0x0bd92f9d, 0xf8ce1589},
			{"orbs", 32, 32, 8, Layout::Linear, 0x9f66d0, 0x9f6ad0, 0x9b37d7a2, 0x428f3f7f},
		};

		/// A picture of the pause menu as the disc has it: a finished transfer to the GS, one page of its memory wide.
		struct Screen
		{
			const char* name;
			Extent file;
			u32 pixels, palette;
		};
		constexpr int SCREEN = 512;
		constexpr Screen SCREENS[] = {
			{"roulette", {502858, 302880, 0x1296ae68}, 0x9a20, 0x49b20},
			{"techniques", {505471, 418912, 0x37b9999b}, 0x1d100, 0x5d200},
		};

		bool PublishScreens(const SectorReader& read, s32, const Publish& publish)
		{
			// All of them or none, so that the page is of one piece.
			std::array<Buffer, std::size(SCREENS)> files;
			for (u32 i = 0; i < files.size(); i++)
			{
				files[i] = Read(read, SCREENS[i].file);
				if (files[i].empty())
					return false;
			}
			for (u32 i = 0; i < files.size(); i++)
			{
				const Screen& screen = SCREENS[i];
				const Buffer& file = files[i];
				// The palette's rows have to be 64 colours apart for this layout.
				std::array<u32, 15 * 64 + 16> palette{};
				for (u32 row = 0; row < 16; row++)
					std::memcpy(&palette[row * 64], &file[screen.palette + row * 64], 64);
				const Bytes colours{reinterpret_cast<const u8*>(palette.data()), sizeof(palette)};
				const Texture picture = {screen.name, SCREEN, SCREEN, 8, Layout::Pages, 0, 0};
				if (!Decode(picture, Bytes{file}.subspan(screen.pixels), colours, publish))
					return false;
			}
			return true;
		}

		/// The game leaves out a part of its display whose byte at 0x78 is not 0. Only the drawing goes by it, and the game never
		/// sets it for these parts. The wheel stays, for the player turns it there.
		std::vector<Switch> GodHandSwitches(const Memory& m)
		{
			struct Part
			{
				u32 items, address, methods;
			};
			constexpr Part parts[] = {
				{Bit(Item::Health) | Bit(Item::Adrenaline) | Bit(Item::Rank) | Bit(Item::Magic), GAUGES, 0x41e620},
				{Bit(Item::Map), RADAR, 0x41e6c8},
				{Bit(Item::Money), GOLD, 0x41e668},
			};
			std::vector<Switch> words;
			for (const Part& part : parts)
			{
				if (m.Read(part.address + METHODS) != part.methods)
					return {};
				words.push_back({part.items, part.address + 0x78, 0xff, 1, 0});
			}
			return FixedSwitches(m, words);
		}
	} // namespace

	constexpr Panel GOD_HAND_PANEL = {
		.read = ReadGodHand,
		.memory = GOD_HAND_TEXTURES,
		.disc = PublishScreens,
		.switches = GodHandSwitches,
	};
} // namespace GamePanels

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// God Hand, the US and European discs. Its program keeps the names of its functions and variables; the ones here are its own.

#include "GamePanels/GodHandFrame.h"
#include "panels/GodHand/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace GamePanels
{
	namespace
	{
		struct Program
		{
			u32 player, player_methods, save, tension;
			u32 no_display, state, keeps_playing, only_messages, loading;
			u32 gauges, radar, wheel, gold, gauge_methods, radar_methods, gold_methods;
			u32 labels, texts, texts_size, texts_crc, letters, letters_crc;
			u32 common_pictures, level_pictures;
		};

		constexpr Program US = {
			0x747a94, 0x41d220, 0x569b70, 0x5cb000, 0x747a2c, 0x747a24, 0x747a34, 0x747a80, 0x3c2554,
			0x4644e0, 0x464760, 0x464f20, 0x465b60, 0x41e620, 0x41e6c8, 0x41e668,
			0x8f03b0, 0x947110, 0x2424, 0x0835001a, 0x936c10, 0x4066d5c6, 0, 0,
		};
		constexpr Program EUROPE = {
			0x74ce14, 0x421aa0, 0x56e970, 0x5cfe00, 0x74cdac, 0x74cda4, 0x74cdb4, 0x74ce00, 0x3c6d54,
			0x4692e0, 0x469560, 0x469d20, 0x46a960, 0x422ea0, 0x422f48, 0x422ee8,
			0x8f1bb0, 0x948b20, 0x242c, 0x6b2529c4, 0x938620, 0x72be4b33, 0x1a10, 0x1f50,
		};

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
		constexpr u32 LABEL_SIZE = 0x2440, LABELS_CRC = 0xa48a6267;
		constexpr u32 LABEL_PIXELS = 0x40, LABEL_PALETTE = 0x2040; // in each
		constexpr u8 LABEL_PLACES[WHEEL_MOVES] = {0, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 17, 16, 18, 20, 21, 22, 23, 24, 25, 26, 30,
			27, 19, 28, 29, 1};

		/// The place on the wheel of the move that is up for choice, or -1 while the wheel is closed.
		template <const Program& P>
		s32 ChoiceOnWheel(const Memory& m, GodHandFrame panel)
		{
			// The game makes a list of the moves that he can do now, by their pictures, and shows it from the one after the first.
			const s32 count = m.Read<s16>(P.wheel + 0x3b2), first = m.Read<s16>(P.wheel + 0x422);
			if (m.Read<s16>(P.wheel + 0x41e) != 2 || count > static_cast<s32>(HAND_WHEEL_SIZE) || first < 0 || first >= count)
				return -1;
			const u32 place = (m.Read(P.wheel + 0x2a8 + (first + 1) % count * 4) - P.labels) / LABEL_SIZE;
			for (u32 i = 0; i < HAND_WHEEL_SIZE; i++)
			{
				if (panel.cost(i) >= 0 && LABEL_PLACES[panel.wheelMove(i)] == place)
					return i;
			}
			return -1;
		}

		/// The marks that the game has worked out for its own radar.
		template <const Program& P>
		void ReadRadar(const Memory& m, Frame& f)
		{
			GodHandFrame panel{f};
			constexpr float radius = 38, east = 455, north = 65; // of the radar on the game's screen
			constexpr u32 blinking = 4; // the drawing turns it into the kind before
			const u32 count = m.Read(P.radar + 0x49c);
			if (count > 64)
				return;
			for (u32 i = 0; i < std::min(count, HAND_MOST_MARKS); i++)
			{
				const u32 at = P.radar + 0x9c + i * 16;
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
				const u32 index = panel.nearby()++;
				panel.setRight(index, std::lround(right * 1000));
				panel.setAhead(index, std::lround(ahead * 1000));
				panel.setStrength(index, strength);
				panel.setKind(index, kind);
			}
		}

		template <const Program& P>
		bool ReadGodHand(const Memory& m, Frame& f)
		{
			GodHandFrame panel{f};
			const u32 player = m.Object(P.player), save = m.Object(P.save);
			if (m.Read(player + 0x214) != P.player_methods)
				return false;
			if (m.Read(P.no_display) >> 31 || (m.Read(P.only_messages) & 0x2000000) || ((m.Read(P.state) & 8) && !(m.Read(P.keeps_playing) & 0x800)))
				return false;

			// The second is set from the moment he goes on after a defeat, a little before the game loads.
			if (m.Read<u8>(P.loading) || (m.Read(P.state) & 0x4000000))
				return false;

			const s32 health = m.Read<s32>(save + 0x84), capacity = m.Read<s32>(save + 0x80);
			// Without health he still lies there for some seconds with the game's gauges on, until it asks whether to go on.
			if (health < 0 || health > capacity || capacity <= 0 || capacity > 1000)
				return false;
			if (m.Read<s16>(player + 0x54a) != health || m.Read<s16>(player + 0x548) != capacity)
				return false;
			const float tension = m.Read<float>(P.tension + 4), most = m.Read<float>(P.tension), needed = m.Read<float>(P.tension + 12);
			if (!(tension >= 0 && tension <= most && most <= 1000 && needed >= 0 && needed <= most))
				return false;
			const s32 gold = m.Read<s32>(save + 0x20), points = m.Read<s16>(save + 0x1c);
			if (gold < 0 || gold > 999999 || points < 0)
				return false;
			const u32 room = m.Read<u8>(save + 0x156);
			if (room > MOST_ORBS)
				return false;

			panel.health() = health;
			panel.capacity() = capacity;
			panel.tension() = std::lround(tension);
			panel.tensionCap() = std::lround(most);
			panel.tensionNeeded() = std::lround(needed);
			panel.unleashed() = m.Read<u8>(P.tension + 0x10) != 0;
			panel.money() = gold;
			panel.orbsCap() = room;
			for (u32 i = 0; i < room; i++)
				panel.orbs() += m.Read<u8>(save + 0xa8 + i) != 0;

			const u32 level = std::min<u32>(std::upper_bound(LEVELS, LEVELS + HAND_LEVELS, points) - LEVELS, HAND_LEVELS - 1);
			const s32 from = level ? LEVELS[level - 1] : 0;
			panel.level() = level + 1;
			panel.progress() = std::min((points - from) * 1000 / (LEVELS[level] - from), 1000);

			std::fill_n(&panel.chain(0), HAND_CHAIN, -1);
			std::fill_n(&panel.button(0), HAND_LISTS - 1, -1);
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
					(list ? panel.button(list - 1) : panel.chain(i)) = move;
				}
			}
			for (u32 i = 0; i < HAND_WHEEL_SIZE; i++)
			{
				const u32 move = m.Read<u8>(save + 0x98 + i);
				if (move > NOTHING)
					return false;
				panel.setWheelMove(i, move == NOTHING ? 0xff : move);
				panel.setCost(i, move == NOTHING ? -1 : COSTS[move]);
			}
			panel.selected() = ChoiceOnWheel<P>(m, panel);
			ReadRadar<P>(m, f);
			return true;
		}

		// The names of the moves, and after them those on the wheel: texts in the numbers of the game's letters. The list they
		// are in stays at one place.
		constexpr u32 FIRST_NAME = 78, FIRST_WHEEL_NAME = 209;

		template <const Program& P>
		bool GatherNames(Bytes memory, Buffer& data)
		{
			const Bytes texts = memory.subspan(P.texts, P.texts_size);
			data.assign(texts.begin(), texts.end());
			return Checksum(data) == P.texts_crc;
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

		template <const Program& P>
		constexpr Drawing NAMES = {GatherNames<P>, PublishNames};

		// The game's letters, 16 to a row. Each pixel has two bits for each of two letters: one with an even number in the upper
		// ones, and the next one in the lower ones.
		constexpr u32 LETTERS_SIZE = 0x10000;
		constexpr int LETTER = 32, LETTERS_IN_ROW = 16, LETTERS_WIDTH = LETTER * LETTERS_IN_ROW, LETTERS_HEIGHT = 256;

		template <const Program& P>
		bool GatherLetters(Bytes memory, Buffer& data)
		{
			const Bytes pixels = memory.subspan(P.letters, LETTERS_SIZE);
			data.assign(pixels.begin(), pixels.end());
			return Checksum(data) == P.letters_crc;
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

		template <const Program& P>
		constexpr Drawing LETTER_SHEET = {GatherLetters<P>, PublishLetters};

		template <const Program& P>
		bool GatherLabels(Bytes memory, Buffer& data)
		{
			const Bytes labels = memory.subspan(P.labels, LABEL_SIZE * WHEEL_MOVES);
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

		template <const Program& P>
		constexpr Drawing WHEEL_LABELS = {GatherLabels<P>, PublishLabels};

		constexpr Texture Drawn(const char* name, const Drawing& drawing)
		{
			return {name, 0, 0, 8, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &drawing};
		}

		// The game keeps them all in main memory from the start on.
		template <const Program& P>
		constexpr Texture GOD_HAND_TEXTURES[] = {
			Drawn("moves", NAMES<P>),
			Drawn("letters", LETTER_SHEET<P>),
			Drawn("labels", WHEEL_LABELS<P>),
			{"numbers", 128, 128, 8, Layout::Upload, P.common_pictures + 0x983230, P.common_pictures + 0x987330, 0x86b5e66b},
			{"die", 128, 128, 8, Layout::Upload, P.common_pictures + 0x98f2f0, P.common_pictures + 0x9933f0, 0xc87ba360},
			{"buttons", 128, 128, 8, Layout::Upload, P.common_pictures + 0x9aee50, P.common_pictures + 0x9b2f50, 0xc8978a1f},
			{"ring", 128, 128, 8, Layout::Upload, P.level_pictures + 0x9c8630, P.level_pictures + 0x9cc730, 0x2269b101},
			{"radar", 128, 256, 8, Layout::Upload, 0xa0cab0, 0xa14bb0, 0x455cb619},
			{"skulls", 128, 64, 8, Layout::Linear, P.common_pictures + 0x993830, P.common_pictures + 0x995830, 0x1c0ecc36, 0xd6dadf78},
			{"skulls2", 128, 64, 8, Layout::Linear, P.common_pictures + 0x995c70, P.common_pictures + 0x997c70, 0x3009572c, 0x8f74ad7f},
			{"gold", 128, 64, 8, Layout::Linear, P.common_pictures + 0x9980b0, P.common_pictures + 0x99a0b0, 0xaacc92a9, 0x89814d37},
			{"level", 128, 128, 4, Layout::Linear, P.level_pictures + 0x9b57d0, P.level_pictures + 0x9b77d0, 0x0bd92f9d, 0xf8ce1589},
			{"orbs", 32, 32, 8, Layout::Linear, P.level_pictures + 0x9f66d0, P.level_pictures + 0x9f6ad0, 0x9b37d7a2, 0x428f3f7f},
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

		template <const Program& P>
		bool PublishScreens(const SectorReader& read, s32, const Publish& publish)
		{
			// All of them or none, so that the page is of one piece.
			std::array<Buffer, std::size(SCREENS)> files;
			std::vector<AfsFile> entries;
			if constexpr (&P == &EUROPE)
				entries = AfsFiles(read, "_DATA.AFS");
			for (u32 i = 0; i < files.size(); i++)
			{
				Extent file = SCREENS[i].file;
				if constexpr (&P == &EUROPE)
				{
					// Several entries share this name. Their sizes distinguish the two menu pictures.
					const auto found = std::ranges::find_if(entries, [&](const AfsFile& e) { return e.name == "idsu" && e.size == file.size; });
					if (found == entries.end())
						return false;
					file.sector = found->sector;
				}
				files[i] = Read(read, file);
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
		template <const Program& P>
		std::vector<Switch> GodHandSwitches(const Memory& m)
		{
			struct Part
			{
				u32 items, address, methods;
			};
			constexpr Part parts[] = {
				{Bit(Item::Health) | Bit(Item::Adrenaline) | Bit(Item::Rank) | Bit(Item::Magic), P.gauges, P.gauge_methods},
				{Bit(Item::Map), P.radar, P.radar_methods},
				{Bit(Item::Money), P.gold, P.gold_methods},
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

		template <const Program& P>
		constexpr Panel PANEL = {
			.read = ReadGodHand<P>,
			.memory = GOD_HAND_TEXTURES<P>,
			.disc = PublishScreens<P>,
			.switches = GodHandSwitches<P>,
		};
	} // namespace

	constexpr Panel GodHandPanel = PANEL<US>;
	constexpr Panel GodHandEuropePanel = PANEL<EUROPE>;
} // namespace GamePanels

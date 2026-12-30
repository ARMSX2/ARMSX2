// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Downhill Domination, the US and European discs.

#include "GamePanels/DownhillDominationFrame.h"
#include "panels/DownhillDomination/Layout.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace GamePanels
{
	namespace
	{
		// ---- The race and its riders ----

		struct Program
		{
			u32 players, riders, full_boost, race, health, display, pictures;
			bool translated;
		};
		constexpr Program US = {0x4b2828, 0x2af2c0, 0x29d770, 0x4b26ac, 0x2e98, 0x3b23c0, 0x621320, false};
		constexpr Program EUROPE = {0x4dcb28, 0x2d94c0, 0x2c7610, 0x4dc9ac, 0x2e9c, 0x3dc640, 0x64f8a0, true};

		/// The player is the first. A rider has a kind from 1 on, and 0 is a place that nobody has.
		constexpr u32 RIDER_SIZE = 0x7bd0, RIDER_COUNT = 0x501a8, MOST_RIDERS = 10;
		constexpr u32 STATUS = 0x4098, STANDS = 1 << 2, VELOCITY = 0x4180, WEAPON = 0x6390, SCORE = 0x661c,
					  BOOST = 0x663c, DESCENT = 0x7a40, KIND = 0x7a5c, FINISHED = 0x7a68, SLOT = 0x797c, PLACE = 0x798c, BOTTLES = 0x7adc;
		constexpr u32 FRAMES = 0x43eec8, FINISH_FRAMES = 0x43eedc;

		/// The kind of the race. One has no weapon's name on the screen, and in another the points are the sum of five.
		constexpr u32 WITHOUT_WEAPONS = 14, WITH_FIVE_SCORES = 15, SCORES = 0x7ac8, SCORE_COUNT = 5;

		/// From units of the game to miles an hour, and the most that its two digits show.
		constexpr float MILES = 0.6818182f * 0.625f, MOST_SPEED = 99;

		// ---- The game's own display ----

		/// The player's display has an object for each of its three groups. That starts with the group's model, and the byte after it says
		/// whether it shows now, which the game sets anew for every frame.
		constexpr u32 RIDER = 0x1164, METER = 0x1168, ATTACK = 0x1170, COURSE = 0x1178, VISIBLE = 4;

		/// A model's first word has its kind in the lowest bits. The kind 9 is not drawn: the game does so with its digits.
		constexpr u32 METER_MODEL = 0x7d040001, ATTACK_MODEL = 0x7d440001, COURSE_MODEL = 0x7eb80001, NOT_DRAWN = 8;

		/// The names of the weapons, and how the last of them goes with its number.
		constexpr struct
		{
			u32 address;
			char text[5];
		} NAMES[] = {{0x29ca48, "Punc"}, {0x29ca50, "Kick"}, {0x29ca58, "Chec"}, {0x29ca60, "Stic"}, {0x29ca68, "%s%d"}, {0x29ca70, "Bott"}};

		/// The model of a group that the game shows at the moment, or 0.
		u32 Shows(const Memory& m, u32 group, u32 model)
		{
			const u32 object = m.Object(group), at = object ? m.Object(object) : 0;
			return at && (m.Read(at) | NOT_DRAWN) == (model | NOT_DRAWN) ? at : 0;
		}

		template <const Program& P>
		std::vector<Switch> DownhillSwitches(const Memory& m)
		{
			constexpr u32 ALL = 0xffffffff;
			const u32 meter = Shows(m, P.display + METER, METER_MODEL), attack = Shows(m, P.display + ATTACK, ATTACK_MODEL),
					  course = Shows(m, P.display + COURSE, COURSE_MODEL);
			if (!meter || !attack || !course)
				return {};
			constexpr u32 IN_METER = Bit(Item::Speed) | Bit(Item::Clock) | Bit(Item::Score) | Bit(Item::Health) | Bit(Item::Energy);
			std::vector<Switch> words = {{IN_METER, meter, ALL, METER_MODEL | NOT_DRAWN, METER_MODEL, true},
				{Bit(Item::Weapon), attack, ALL, ATTACK_MODEL | NOT_DRAWN, ATTACK_MODEL, true},
				{Bit(Item::Map) | Bit(Item::Rank), course, ALL, COURSE_MODEL | NOT_DRAWN, COURSE_MODEL, true}};
			if constexpr (P.translated)
			{
				// The translations are shared with other screens. Take the branch around just the weapon label, as in race 14.
				words.push_back({Bit(Item::Weapon), 0x17baf0, ALL, 0x1000004d, 0x1064004d, true});
			}
			else
			{
				for (const auto& name : NAMES)
					words.push_back({Bit(Item::Weapon), name.address, ALL, 0, Word(reinterpret_cast<const u8*>(name.text)), true});
			}
			return FixedSwitches(m, words);
		}

		// ---- One reading ----

		/// How much of a whole there is, in thousandths. A value that is not a number is nothing.
		s32 Share(float part, float whole)
		{
			return part > 0 && whole > 0 ? s32(std::min(part / whole, 1.0f) * 1000 + 0.5f) : 0;
		}

		s32 SpeedOf(const Memory& m, u32 rider)
		{
			if (m.Read(rider + STATUS) & STANDS)
				return 0;
			const float x = m.Read<float>(rider + VELOCITY), y = m.Read<float>(rider + VELOCITY + 4), z = m.Read<float>(rider + VELOCITY + 8);
			const float speed = std::sqrt(x * x + y * y + z * z) * MILES;
			return speed >= 1 ? s32(std::lrint(std::min(speed, MOST_SPEED))) : 0;
		}

		/// The points that the game shows.
		float ScoreOf(const Memory& m, const Program& p)
		{
			const u32 RIDERS = p.riders, RACE = p.race;
			if (m.Read(RACE) != WITH_FIVE_SCORES)
				return m.Read<float>(RIDERS + SCORE);
			float score = 0;
			for (u32 i = 0; i < SCORE_COUNT; i++)
				score += m.Read<float>(RIDERS + SCORES + i * 4);
			return score;
		}

		/// In Europe the clock runs at 50 Hz and the speed depends on the language. Read the digits on the computer.
		/// It prepares the next set while the old one is still showing and switches digits when the countdown reaches its threshold.
		void ReadDigits(const Memory& m, DownhillDominationFrame panel)
		{
			constexpr u32 d = EUROPE.display;
			const bool pending = m.Read<s32>(d + 0x1290) > m.Read<u8>(d + 0x1354);
			const auto pair = [&](u32 offset) { return m.Read<u8>(d + offset) + 10 * m.Read<u8>(d + offset + 1); };
			panel.speed() = pair(pending ? 0x1344 : 0x1347);
			const u32 clock = pending ? 0x134a : 0x134f;
			panel.seconds() = pair(clock) + 60 * pair(clock + 2);
		}

		constexpr u32 LANGUAGE = 0x4e7a2c, TEXT_LANGUAGE = 0x2c7e30, TEXTS = 0x41ee90, FIRST_WEAPON = 0x12f;

		/// The game has five tables of names and uses the first for any missing table.
		void ReadName(const Memory& m, DownhillDominationFrame panel, u32 weapon)
		{
			const u32 language = m.Read(TEXT_LANGUAGE);
			const u32 table = language < 5 ? m.Object(TEXTS + language * 4) : 0;
			const u32 name = m.Object((table ? table : m.Object(TEXTS)) + (FIRST_WEAPON + weapon) * 4);
			if (name)
			{
				const auto text = m.bytes.subspan(name, 12);
				const auto end = std::ranges::find(text, 0);
				std::memcpy(panel.weaponName(), text.data(), end - text.begin());
			}
		}

		template <const Program& P>
		bool ReadDownhill(const Memory& m, Frame& f)
		{
			DownhillDominationFrame panel{f};
			constexpr u32 PLAYERS = P.players, RIDERS = P.riders, RACE = P.race;
			const auto shows = [&m](u32 group) {
				const u32 object = m.Object(P.display + group);
				return object && m.Read<u8>(object + VISIBLE) == 1;
			};
			const u32 riders = m.Read(RIDERS + RIDER_COUNT), weapon = m.Read(RIDERS + WEAPON), place = m.Read(RIDERS + PLACE);
			if (m.Read(PLAYERS) != 1 || m.Read(P.display + RIDER) != RIDERS || !shows(METER) || !shows(ATTACK) ||
				!shows(COURSE) || riders > MOST_RIDERS || place < 1 || place > riders || weapon >= DOWNHILL_WEAPONS)
				return false;
			if constexpr (P.translated)
			{
				ReadDigits(m, panel);
				if (m.Read(RACE) != WITHOUT_WEAPONS)
					ReadName(m, panel, weapon);
				panel.scene() = m.Read(LANGUAGE);
			}
			else
			{
				panel.speed() = SpeedOf(m, RIDERS);
				// His own time stands still once he has arrived.
				const bool finished = m.Read<u8>(RIDERS + FINISHED) != 0;
				const u32 frames = m.Read(finished ? FINISH_FRAMES + std::min(m.Read(RIDERS + SLOT), MOST_RIDERS - 1) * 4 : FRAMES);
				panel.seconds() = frames / 60 % 3600;
			}
			const float score = ScoreOf(m, P);
			panel.score() = score > 0 ? s32(std::min(score, 999999.0f)) : 0;
			panel.health() = Share(m.Read<float>(RIDERS + P.health), m.Read<float>(RIDERS + P.health + 4));
			panel.boost() = Share(m.Read<float>(RIDERS + BOOST), float(m.Read(P.full_boost)));
			panel.weapon() = m.Read(RACE) == WITHOUT_WEAPONS ? -1 : s32(weapon);
			panel.bottles() = std::clamp(s32(m.Read(RIDERS + BOTTLES)), 0, 99);
			panel.place() = place;
			panel.riders() = riders;
			for (u32 i = 0; i < riders; i++)
			{
				const u32 rider = RIDERS + i * RIDER_SIZE;
				const bool there = m.Read(rider + KIND) != 0;
				panel.descent(i) = there ? Share(m.Read<float>(rider + DESCENT), 1) : -1;
			}
			return true;
		}

		// ---- The digits and the letters ----

		/// The game's table of pictures: where the commands are that send each, and the pixels after them. The display's are the first of
		/// them on every course.
		constexpr u32 ROW = 16, COMMANDS = 0x80, LETTER_ROW = 16;
		constexpr u32 LETTER_SIDE = 64, LETTER_BYTES = LETTER_SIDE * LETTER_SIDE / 2, DIGIT_SIDE = 128, DIGIT_BYTES = DIGIT_SIDE * DIGIT_SIDE / 2;

		template <const Program& P>
		bool GatherSigns(Bytes memory, Buffer& data)
		{
			// MPH, KPH and Italian K.P.O. share the same place on their respective sheets.
			constexpr u32 checksums[] = {0xf3a819a3, 0x94afd241, 0x06439254};
			const u32 language = P.translated ? Word(&memory[LANGUAGE]) : 1;
			const u32 unit = language == 1 ? 0 : language == 5 ? 2 : 1;
			const u32 digit_row = P.translated ? 19 : 17;
			data.clear();
			for (const auto& [row, size] : {std::pair{LETTER_ROW + unit, LETTER_BYTES}, {digit_row, DIGIT_BYTES}})
			{
				const u32 commands = Word(&memory[P.pictures + row * ROW]);
				if (commands > memory.size() - COMMANDS - size)
					return false;
				const Bytes pixels = memory.subspan(commands + COMMANDS, size);
				data.insert(data.end(), pixels.begin(), pixels.end());
			}
			return Checksum({data.data(), LETTER_BYTES}) == checksums[unit] && Checksum({data.data() + LETTER_BYTES, DIGIT_BYTES}) == 0xad81983d;
		}

		/// They are small and have one colour each, so here they grow to this many times their size with smooth edges.
		constexpr int LARGER = 5;

		bool DrawSigns(Bytes data, const Publish& publish)
		{
			constexpr struct
			{
				const char* name;
				bool letters;
				u8 x, y, width, height;
				bool turned = false;
			} SIGNS[] = {{"d0", false, 85, 49, 24, 42}, {"d1", false, 2, 3, 7, 42}, {"d2", false, 12, 3, 24, 42}, {"d3", false, 38, 3, 23, 42},
				{"d4", false, 63, 3, 24, 42}, {"d5", false, 90, 3, 24, 42}, {"d6", false, 56, 49, 24, 42, true}, {"d7", false, 2, 49, 24, 42},
				{"d8", false, 29, 49, 24, 42}, {"d9", false, 56, 49, 24, 42}, {"colon", false, 115, 59, 5, 18}, {"mph", true, 2, 2, 61, 19},
				{"pts", true, 3, 43, 50, 19}};
			const Buffer letters = InGraphics(data.first(LETTER_BYTES), LETTER_SIDE / 2), digits = InGraphics(data.last(DIGIT_BYTES), DIGIT_SIDE / 2);
			return std::ranges::all_of(SIGNS, [&](const auto& sign) {
				// The pictures are upside down, and the one of its colours that shows is not the same in both.
				const int side = sign.letters ? LETTER_SIDE : DIGIT_SIDE;
				const u8 ink = sign.letters ? 1 : 2;
				const auto inked = [&](int x, int y) {
					if (x < 0 || y < 0 || x >= sign.width || y >= sign.height)
						return 0.0f;
					if (sign.turned)
						x = sign.width - 1 - x, y = sign.height - 1 - y;
					const u32 at = Position(sign.x + x, side - 1 - sign.y - y, side, 4);
					return ((sign.letters ? letters : digits)[at / 2] >> at % 2 * 4 & 15) == ink ? 1.0f : 0.0f;
				};
				const int width = sign.width * LARGER, height = sign.height * LARGER;
				std::vector<u32> pixels(width * height);
				for (int y = 0; y < height; y++)
				{
					for (int x = 0; x < width; x++)
					{
						const float across = (x + 0.5f) / LARGER - 0.5f, down = (y + 0.5f) / LARGER - 0.5f;
						const int left = int(std::floor(across)), top = int(std::floor(down));
						const float right = across - left, below = down - top;
						const float ink_there = (inked(left, top) * (1 - right) + inked(left + 1, top) * right) * (1 - below) +
												(inked(left, top + 1) * (1 - right) + inked(left + 1, top + 1) * right) * below;
						pixels[y * width + x] = u32(std::clamp((ink_there - 0.5f) * LARGER + 0.5f, 0.0f, 1.0f) * 255) << 24 | 0xffffff;
					}
				}
				return publish(sign.name, width, height, -1, pixels);
			});
		}

		template <const Program& P>
		constexpr Drawing SIGNS = {GatherSigns<P>, DrawSigns};
		template <const Program& P>
		constexpr Texture DOWNHILL_TEXTURES[] = {{"signs", 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &SIGNS<P>}};

		template <const Program& P>
		constexpr Panel PANEL = {
			.read = ReadDownhill<P>,
			.memory = DOWNHILL_TEXTURES<P>,
			.switches = DownhillSwitches<P>,
		};
	} // namespace

	constexpr Panel DownhillDominationPanel = PANEL<US>;
	constexpr Panel DownhillDominationEuropePanel = PANEL<EUROPE>;
} // namespace GamePanels

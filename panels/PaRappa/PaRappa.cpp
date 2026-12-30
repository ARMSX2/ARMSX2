// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// PaRappa the Rapper 2, US and Europe.

#include "GamePanels/PaRappaFrame.h"
#include "GamePanels/Panel.h"

namespace GamePanels
{
	namespace
	{
		struct Program
		{
			u32 play, counters, task, update, ready, subtitles_only, models, pictures;
		};
		constexpr Program US{0x189300, 0x1c5e030, 0x3a5ed0, 0x10d700, 0x191130, 0x3865c4, 0x194250, 0x1a5780};
		constexpr Program EUROPE{0x189880, 0x1c5c030, 0x3a2b50, 0x10d098, 0x191a90, 0x383244, 0x194bb0, 0x1a6bc0};
		constexpr u32 MODE = 0x334, SINGLE = 2, VERSUS = 4;

		template <const Program& p>
		bool ReadPaRappa(const Memory& m, Frame& f)
		{
			PaRappaFrame panel{f};
			// Task 5 schedules the digits and the models that carry them. The task's entry point survives its end.
			const u32 mode = m.Read(p.play + MODE);
			if ((mode != SINGLE && mode != VERSUS) || m.Read(p.task + 4) != 1 || m.Read(p.task + 0x14) != p.update ||
				m.Read(p.ready) != 1 || m.Read(p.subtitles_only) != 0)
				return false;

			if (mode == SINGLE)
			{
				// The strip slides two units per frame. Draw the same 24 columns even between two ratings.
				const u32 position = m.Read(p.counters + 0x50);
				if (position > 240 || m.Read(p.counters + 4))
					return false;
				panel.rank() = position * 96 / 240;
			}

			panel.members() = mode == SINGLE ? 1 : 2;
			for (s32 i = 0; i < panel.members(); i++)
			{
				const u32 player = p.play + 0x18 + i * 0xb8;
				const u32 change = m.Read(p.counters + 0x10 + i * 4);
				if (m.Object(p.counters + i * 4) != player || change > 1)
					return false;

				// Five places, with a sign instead of the first digit during the last phrase's gain or loss.
				const s64 score = change ? m.Read<s32>(player + 0x18) : m.Read<s64>(player + 0x20);
				if (change ? score < -9999 || score > 9999 : score < 0 || score > 99999)
					return false;
				(i ? panel.secondScore() : panel.score()) = static_cast<s32>(score);
				panel.shown() |= change << i;
				if (mode == VERSUS)
				{
					// The counter's own animation follows the score up to 500 points.
					const u32 fill = m.Read(p.counters + 0x60 + i * 4);
					if (fill > 833)
						return false;
					panel.counter(i) = fill;
				}
			}
			return true;
		}

		template <const Program& p>
		std::vector<Switch> PaRappaSwitches(const Memory& m)
		{
			// Each list enables models by setting a bit. Repeat its first meter instead of enabling the counters.
			// The button track, subtitles and meters keep their own entries.
			const u32 mode = m.Read(p.play + MODE);
			const u32 single = mode == SINGLE ? Bit(Item::Rank) | Bit(Item::Score) : Bit(Item::Other);
			const u32 versus = mode == VERSUS ? Bit(Item::Score) : Bit(Item::Other);
			const Switch words[] = {
				{single, p.models, ~0u, 1, 0},
				{versus, p.models + 0x18, ~0u, 1, 8},
				{versus, p.models + 0x1c, ~0u, 1, 9},
			};
			return FixedSwitches(m, words);
		}

		// Two adjacent transfers of 32-bit pixels contain the lettering and its palettes.
		constexpr u32 PICTURE_BYTES = 0x10040;
		template <const Program& p>
		bool GatherLetters(Bytes memory, Buffer& data)
		{
			if (memory.size() < p.pictures + PICTURE_BYTES || Word(memory.data() + p.pictures + 0x8000) != 0x324d4954)
				return false;
			const Bytes source = memory.subspan(p.pictures, PICTURE_BYTES);
			data.assign(source.begin(), source.end());
			return true;
		}

		bool DrawLetters(Bytes data, const Publish& publish)
		{
			if (Checksum(data) != 0x3a9bcac0)
				return false;
			const Buffer pixels = InGraphics(data.first(0x8000), 64), colours = InGraphics(data.last(0x2000), 64);
			// The digit sheet has three shades of the colour chosen for the score.
			constexpr int width = 12 * 13, height = 24;
			std::vector<u32> digits(width * height);
			for (int y = 0; y < height; y++)
			{
				for (int x = 0; x < width; x++)
				{
					const int at = Position(x, y, 256, 4);
					const u32 shade = pixels[0x4800 + at / 2] >> (at % 2 * 4) & 15;
					digits[y * width + x] = (shade * 85 << 24) | 0xffffff;
				}
			}
			constexpr Texture rating{"rating", 128, 128, 8, Layout::Local, 0, 0};
			return publish("digits", width, height, -1, digits) &&
				Decode(rating, Bytes(pixels).subspan(0xc00), Bytes(colours).subspan(0x200), publish);
		}

		template <const Program& p>
		constexpr Drawing LETTERS{GatherLetters<p>, DrawLetters};
		template <const Program& p>
		constexpr Texture TEXTURES[] = {{"letters", 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &LETTERS<p>}};
	} // namespace

	constexpr Panel PaRappa2Panel = {.read = ReadPaRappa<US>, .memory = TEXTURES<US>, .switches = PaRappaSwitches<US>};
	constexpr Panel PaRappa2EuropePanel = {.read = ReadPaRappa<EUROPE>, .memory = TEXTURES<EUROPE>, .switches = PaRappaSwitches<EUROPE>};
} // namespace GamePanels

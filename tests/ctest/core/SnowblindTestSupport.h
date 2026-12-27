// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What the tests of three panels share whose games are made with one engine.

#pragma once

#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"
#include "GamePanels/Snowblind.h"

#include <map>

namespace GamePanelTest
{
	/// The game's memory with room for texts and pictures behind each other, and the engine's lists of them.
	struct SnowblindMemory : GuestMemory
	{
		Snowblind::Engine engine;
		u32 next = 0x01000000;

		explicit SnowblindMemory(const Snowblind::Engine& engine)
			: engine(engine)
		{
		}

		u32 Text(std::string_view text)
		{
			const u32 at = next;
			for (const char c : text)
				Put<char>(next++, c);
			next = (next + 16) & ~15u;
			return at;
		}

		/// A text in the player's language. The game finds it through a sum of its name.
		void Say(std::string_view name, std::u16string_view text)
		{
			u32 sum = 0;
			for (const char c : name)
			{
				sum += static_cast<u32>(static_cast<s8>(c));
				sum += sum << 10;
				sum ^= static_cast<u32>(static_cast<s32>(sum) >> 6);
			}
			sum += sum << 3;
			sum ^= static_cast<u32>(static_cast<s32>(sum) >> 11);
			const u32 mask = engine.text_count - 1;
			u32 at = sum & mask;
			for (u32 taken = 1; taken; at = taken ? (at + 1) & mask : at)
				std::memcpy(&taken, &Bytes()[engine.texts + at * 4], 4);
			const u32 start = Text(name);
			Put<u32>(engine.texts + at * 4, start);
			next = (start + static_cast<u32>(name.size()) + 2) & ~1u;
			for (const char16_t c : text)
			{
				Put<char16_t>(next, c);
				next += 2;
			}
			next = (next + 2 + 15) & ~15u;
		}

		/// A list of transfers with one for the palette and one for the pixels, or several that have no more than this many bytes,
		/// and the description that leads to it.
		u32 Picture(int width, int height, int depth, bool packed, const std::vector<u8>& pixels, int sent_width, int sent_height, size_t most = 0x7fff0)
		{
			const u32 start = next;
			Put<u16>(start, static_cast<u16>(width));
			Put<u16>(start + 2, static_cast<u16>(height));
			Put<u32>(start + 0x10, start + 0x80);
			next = start + 0x80;
			const auto send = [&](const std::vector<u8>& data, u32 format, u32 w, u32 h) {
				Put<u64>(next, 0x1000000000008004);
				Put<u64>(next + 8, 0xe);
				const std::array<u64, 8> registers = {u64(1) << 48 | u64(format) << 56, 0x50, 0, 0x51, u64(h) << 32 | w, 0x52, 0, 0x53};
				Put(next + 16, registers);
				next += 16 + sizeof(registers);
				for (size_t from = 0; from < data.size(); from += most)
				{
					const size_t part = std::min(most, data.size() - from);
					Put<u64>(next, u64(2) << 58 | 0x8000 | (part + 15) / 16);
					next += 16;
					std::memcpy(&Bytes()[next], data.data() + from, part);
					next += static_cast<u32>((part + 15) / 16 * 16);
				}
			};
			send(LinearPalette(depth), 0, depth == 4 ? 8 : 16, depth == 4 ? 2 : 16);
			send(pixels, packed ? 0 : depth == 4 ? 0x14 :
												   0x13,
				sent_width, sent_height);
			return start;
		}
		u32 Picture(int width, int height, int depth = 4)
		{
			const int across = (width + 7) / 8 * 8;
			return Picture(width, height, depth, false, LinearPixels(across, height, depth), across, height);
		}

		/// A loaded file with these parts, which have to be in the order of their names. Returns its entry in the list of files.
		u32 File(std::string_view name, const std::map<std::string, u32>& parts)
		{
			const bool names = engine.listing == Snowblind::Listing::Names;
			u32 count;
			std::memcpy(&count, &Bytes()[engine.file_count], 4);
			const u32 entry = engine.files + count * (names ? 0x40 : 0x28);
			for (u32 i = 0; i < name.size(); i++)
				Put<char>(entry + i, name[i]);
			std::vector<std::pair<u32, u32>> rows;
			for (const auto& [part, at] : parts)
				rows.emplace_back(names ? 0 : Text(part), at);
			if (names)
				next += 16; // it does not have to begin where its list does
			Put<u32>(entry + (names ? 0x30 : 0x10), next);
			Put<u32>(engine.file_count, count + 1);
			if (names)
				next = (next + 0xff) & ~0xffu;
			Put<u16>(next, static_cast<u16>(parts.size()));
			next += 4;
			u32 i = 0;
			for (const auto& [part, at] : parts)
			{
				if (names)
				{
					for (u32 c = 0; c < part.size(); c++)
						Put<char>(next + c, part[c]);
					Put<u32>(next + 0x38, at);
					next += 0x40;
				}
				else
				{
					Put(next, std::array{rows[i].first, rows[i].second});
					next += 12;
				}
				i++;
			}
			next = (next + 15) & ~15u;
			return entry;
		}
	};
} // namespace GamePanelTest

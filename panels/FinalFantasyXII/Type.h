// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GamePanels/Panel.h"

namespace GamePanels::Ivalice
{
	// The alphabet starts at game character 20h. The Portuguese translation
	// uses several of the umlaut slots for letters with tildes.
	constexpr std::u16string_view ALPHABET =
		u"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
		u"ÀÁÂÃÆÇÈÉÊËÌÍÎÏÑÒÓÔÕŒÙÚÛÜàáâãæçèéêëìíîïñòóôõœùúûüß"
		u"0123456789-«»·¡¿_°~`!? #$%^ */_ ";
	constexpr char16_t Character(u8 byte)
	{
		if (byte == 4)
			return ' ';
		if (byte >= 0x20 && byte < 0xa5)
			return ALPHABET[byte - 0x20];
		constexpr std::u16string_view END = u"-=,.;:\\'\"()[]<>{}|";
		if (byte >= 0xa5 && byte < 0xa5 + END.size())
			return END[byte - 0xa5];
		return 0;
	}

	// A line break can separate two messages in one log entry. Formatting
	// commands each take three arguments, including colour and speaker.
	enum class End { Missing, Break, Done };
	inline End Text(const Memory& m, u32& at, s32* dest, size_t bytes)
	{
		std::string result;
		for (int i = 0; i < 384; i++)
		{
			const u8 byte = m.Read<u8>(at++);
			if (!byte || byte == 2)
			{
				std::memcpy(dest, result.data(), result.size());
				return result.empty() ? End::Missing : (byte == 2 ? End::Break : End::Done);
			}
			if (byte == 0xf)
			{
				const u8 command = m.Read<u8>(at);
				if (command != 0x29 && command != 0x3c)
					break;
				at += 3;
				continue;
			}
			const u32 c = Character(byte);
			if (!c || result.size() + (c < 128 ? 1 : 2) > bytes)
				break;
			if (c >= 128)
				result.push_back(static_cast<char>(0xc0 | (c >> 6)));
			result.push_back(static_cast<char>(c < 128 ? c : 0x80 | (c & 63)));
		}
		return End::Missing;
	}

	constexpr u32 FONT_PIXELS = 0x2b00, FONT_SIZE = FONT_PIXELS + 640 * 226 / 2;
	inline bool GatherType(Bytes bytes, Buffer& data)
	{
		const Memory m{bytes};
		const u32 font = m.Object(0x576f60);
		if (!font || font + FONT_SIZE > bytes.size() || m.Read(font) != 0x324d4954 ||
			m.Read(font + 0x24) != 0x00e20280 || m.Read<u16>(font + 0x1c) != FONT_PIXELS - 16 ||
			m.Object(font + 0x4c) != font + 0x60)
			return false;
		data.assign(bytes.data() + font, bytes.data() + font + FONT_SIZE);
		return true;
	}

	inline bool DrawType(Bytes data, const Publish& publish)
	{
		if (data.size() != FONT_SIZE)
			return false;
		std::vector<u32> image(640 * 226);
		for (size_t i = 0; i < image.size(); i++)
		{
			const u32 level = (data[FONT_PIXELS + i / 2] >> (i % 2 * 4)) & 15;
			image[i] = level * 0x11000000u | 0xffffff;
		}
		std::vector<Letter> letters;
		for (u32 i = 0; i <= 0xb6 - 0x20; i++)
		{
			const char16_t c = Character(i + 0x20);
			if (!c || c == ' ' || c == '_')
				continue;
			const u32 rect = Word(data.data() + 0x60 + 8 * i);
			const u32 x = rect & 1023, y = (rect >> 10) & 1023, w = (rect >> 20) & 31, h = (rect >> 25) & 31;
			if (x + w > 640 || y + h > 226)
				return false;
			const u32 advance = Word(data.data() + 0x64 + 8 * i) & 31;
			if (advance && w && h)
				letters.push_back({float(c), float(x), float(y), float(w), float(h), 0, 0, float(advance + 1)});
		}
		return PublishLetters(publish, "type", 640, 226, image, letters);
	}

	inline constexpr Drawing TYPE{GatherType, DrawType};
} // namespace GamePanels::Ivalice

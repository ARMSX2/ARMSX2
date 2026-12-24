// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Makes files as the Onimusha games have them.

#pragma once

#include "GamePanelArtTestSupport.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <string>
#include <utility>

namespace GamePanelTest
{
	inline void Append(std::vector<u8>& bytes, u32 value)
	{
		const u8* const p = reinterpret_cast<const u8*>(&value);
		bytes.insert(bytes.end(), p, p + sizeof(value));
	}

	/// The head of a packed file whose content has this size, and then what is given.
	inline std::vector<u8> OnimushaPacked(size_t size, std::span<const u8> packed)
	{
		std::vector<u8> file;
		for (const u32 word : {0x304b5043u, static_cast<u32>(packed.size() + 16), static_cast<u32>(size), 0u})
			Append(file, word);
		file.insert(file.end(), packed.begin(), packed.end());
		return file;
	}

	/// A packed file with this content, of which nothing is made shorter.
	inline std::vector<u8> OnimushaPacked(std::span<const u8> content)
	{
		std::vector<u8> packed;
		for (size_t i = 0; i < content.size(); i++)
		{
			if (i % 8 == 0)
				packed.push_back(0xff);
			packed.push_back(content[i]);
		}
		return OnimushaPacked(content.size(), packed);
	}

	/// A file with numbered parts.
	inline std::vector<u8> OnimushaLinked(const std::vector<std::pair<u32, std::vector<u8>>>& parts)
	{
		std::vector<u8> file;
		Append(file, 0x4b4e494c);
		Append(file, static_cast<u32>(parts.size()));
		size_t at = 8 + parts.size() * 16;
		for (const auto& [number, part] : parts)
		{
			for (const u32 word : {number, static_cast<u32>(at), static_cast<u32>(part.size()), 0u})
				Append(file, word);
			at += part.size();
		}
		for (const auto& [number, part] : parts)
			file.insert(file.end(), part.begin(), part.end());
		return file;
	}

	/// A file with made-up pictures, each with colours of its own.
	struct OnimushaSize
	{
		int width, height, depth;
	};
	inline std::vector<u8> OnimushaPictures(const std::vector<OnimushaSize>& sizes)
	{
		std::vector<std::vector<u8>> parts;
		for (const OnimushaSize& s : sizes)
			parts.push_back(LinearPixels(s.width, s.height, s.depth));
		for (const OnimushaSize& s : sizes)
			parts.push_back(LinearPalette(s.depth));
		std::vector<u8> file;
		Append(file, 0x334d494f);
		Append(file, 0);
		file.insert(file.end(), {0, 0, 0, u8(sizes.size()), u8(sizes.size()), 0, 0, 0});
		size_t at = 16 + parts.size() * 16;
		for (size_t i = 0; i < parts.size(); i++)
		{
			const OnimushaSize& s = sizes[i % sizes.size()];
			Append(file, static_cast<u32>(at));
			Append(file, static_cast<u32>(parts[i].size()));
			file.insert(file.end(), {u8(std::countr_zero(u32(s.width))), u8(std::countr_zero(u32(s.height))), u8(s.depth == 8 ? 0x13 : 0x14), 0, 0, 0, 0, 0});
			at += parts[i].size();
		}
		for (const std::vector<u8>& part : parts)
			file.insert(file.end(), part.begin(), part.end());
		return file;
	}

	/// Writes a picture as the console's film decoder takes it.
	class OnimushaStill
	{
	public:
		OnimushaStill(u32 width, u32 height, u32 flags = 0)
		{
			for (const u32 word : {0x6d757069u, 0u, width | height << 16, 1u})
				Append(m_bytes, word);
			Bits(flags, 8);
		}

		OnimushaStill& Bits(u32 value, u32 count)
		{
			for (u32 i = count; i-- > 0;)
			{
				if (m_free == 0)
				{
					m_bytes.push_back(0);
					m_free = 8;
				}
				m_bytes.back() |= (value >> i & 1) << --m_free;
			}
			return *this;
		}

		/// A block that only has its first number, as the difference to the one before: -1, 0 or 1 for each of the two kinds.
		OnimushaStill& Light(int difference) { return difference ? Bits(0, 2).Bits(difference > 0, 1) : Bits(4, 3); }
		OnimushaStill& Colour(int difference) { return difference ? Bits(1, 2).Bits(difference > 0, 1) : Bits(0, 2); }
		OnimushaStill& End() { return Bits(2, 2); }

		/// All blocks of one square without a change.
		OnimushaStill& Same()
		{
			for (int i = 0; i < 4; i++)
				Light(0).End();
			for (int i = 0; i < 2; i++)
				Colour(0).End();
			return *this;
		}

		const std::vector<u8>& Bytes() const { return m_bytes; }

	private:
		std::vector<u8> m_bytes;
		u32 m_free = 0;
	};

	/// The list of an archive with files of these sizes, one behind the other from the sector after it on.
	inline std::vector<u8> OnimushaList(const std::vector<size_t>& sizes)
	{
		std::vector<u8> list;
		Append(list, 0x534641);
		Append(list, static_cast<u32>(sizes.size()));
		size_t at = (8 + sizes.size() * 8 + 2047) / 2048 * 2048;
		for (const size_t size : sizes)
		{
			Append(list, static_cast<u32>(at));
			Append(list, static_cast<u32>(size));
			at += (size + 2047) / 2048 * 2048;
		}
		return list;
	}

	/// Puts the list at its sector, and one of its files where it says.
	inline void OnimushaPut(Disc& disc, u32 sector, const std::vector<u8>& list, u32 number, const std::vector<u8>& file)
	{
		disc.Add(sector, list.size()) = list;
		u32 at;
		std::memcpy(&at, &list[8 + number * 8], sizeof(at));
		std::vector<u8>& placed = disc.Add(sector + at / 2048, (file.size() + 2047) / 2048 * 2048);
		std::copy(file.begin(), file.end(), placed.begin());
	}

	/// A disc whose archive has these files, and nothing for the others.
	inline Disc OnimushaDisc(u32 sector, u32 list_size, u32 list_checksum, const std::vector<std::pair<u32, std::vector<u8>>>& files)
	{
		std::vector<size_t> sizes((list_size - 12) / 8);
		for (const auto& [number, file] : files)
			sizes[number] = file.size();
		std::vector<u8> list = OnimushaList(sizes);
		list.resize(list_size);
		ForceChecksum(list, list_checksum);
		Disc disc;
		for (const auto& [number, file] : files)
			OnimushaPut(disc, sector, list, number, file);
		return disc;
	}

	template <typename T>
	void Set(std::vector<u8>& bytes, size_t at, T value)
	{
		std::memcpy(&bytes[at], &value, sizeof(value));
	}

	/// What a disc has published.
	inline std::string NamesOf(const Collector& out)
	{
		std::string names;
		for (const Picture& p : out.pictures)
			names += p.name + " ";
		return names;
	}
	inline const Picture& Named(const Collector& out, std::string_view name)
	{
		return *std::ranges::find(out.pictures, name, &Picture::name);
	}
	inline std::vector<float> NumbersOf(const Picture& picture)
	{
		std::vector<float> values;
		for (size_t i = 0; i + 1 < picture.pixels.size(); i += 2)
			values.push_back(std::bit_cast<float>(picture.pixels[i] << 16 | (picture.pixels[i + 1] & 0xffff)));
		return values;
	}
} // namespace GamePanelTest

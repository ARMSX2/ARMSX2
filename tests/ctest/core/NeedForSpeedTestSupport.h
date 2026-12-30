// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What the tests for the games of Need for Speed have in common: the programs of a game, the later ones' files on the disc, and what is on
// their maps.

#pragma once

#include "GamePanelArtTestSupport.h"
#include "GamePanelTestSupport.h"
#include "GamePanels/NeedForSpeed.h"

#include <bit>
#include <map>

namespace GamePanelTest
{
	/// A program of a game, and the places from which on it has what the US one has at others.
	struct Edition
	{
		const char* name;
		Game game;
		std::vector<std::pair<u32, u32>> moved; // from an address of the US program to its own

		/// Where the program has what the US one has at this address.
		u32 Own(u32 address) const
		{
			const auto after = std::ranges::upper_bound(moved, address, {}, &std::pair<u32, u32>::first);
			return address - std::prev(after)->first + std::prev(after)->second;
		}
	};
	inline std::string NameOfEdition(const testing::TestParamInfo<Edition>& info) { return info.param.name; }

	class EachEdition : public testing::TestWithParam<Edition>
	{
	protected:
		const Game GAME = GetParam().game;
		u32 Own(u32 address) const { return GetParam().Own(address); }
	};

	inline void PutText(GuestMemory& mem, u32 address, const char* text) { std::strcpy(reinterpret_cast<char*>(&mem.Bytes()[address]), text); }

	struct Mark
	{
		s32 east, north;
		RoadMark kind;
		u32 colour;
		s32 heading;
		bool operator==(const Mark&) const = default;
	};

	inline std::vector<Mark> Marks(const Frame& f)
	{
		std::vector<Mark> marks;
		for (s32 i = 0; i < f[Nearby]; i++)
		{
			const u32 look = static_cast<u32>(f[Points + i * 2 + 1]);
			marks.push_back({PointX(f[Points + i * 2]), PointY(f[Points + i * 2]), static_cast<RoadMark>(look & 0x1f), look >> 8,
				f[Points + HEADING_AT + i]});
		}
		return marks;
	}

	inline std::map<std::string, Picture> PicturesOf(Game game, const GuestMemory& mem)
	{
		std::vector<Snapshot> shots = TexturesInMemory(game, AllParts(game));
		CaptureMain(shots, mem.Bytes());
		Collector collector;
		PublishTextures(shots, collector.Sink());
		std::map<std::string, Picture> pictures;
		for (Picture& picture : collector.pictures)
			pictures[picture.name] = std::move(picture);
		return pictures;
	}

	/// The numbers that a picture stands for, by four.
	inline std::vector<std::array<float, 4>> Numbers(const Picture& picture)
	{
		std::vector<std::array<float, 4>> rows(picture.pixels.size() / 8);
		for (size_t i = 0; i < rows.size() * 4; i++)
			rows[i / 4][i % 4] = std::bit_cast<float>(picture.pixels[i * 2] << 16 | (picture.pixels[i * 2 + 1] & 0xffff));
		return rows;
	}

	inline u32 NameNumber(const std::string& name)
	{
		u32 number = 0xffffffff;
		for (const char c : name)
			number = number * 33 + static_cast<u8>(c);
		return number;
	}

	inline void Append(std::vector<u8>& to, std::initializer_list<u32> words)
	{
		for (const u32 word : words)
		{
			for (int shift = 0; shift < 32; shift += 8)
				to.push_back(static_cast<u8>(word >> shift));
		}
	}

	/// Packs without any copies: a flag for each eight bytes.
	inline std::vector<u8> PackBytes(std::span<const u8> bytes)
	{
		std::vector<u8> out;
		out.insert(out.end(), {'J', 'D', 'L', 'Z', 2, 16, 0, 0});
		Append(out, {static_cast<u32>(bytes.size()), 0});
		for (size_t i = 0; i < bytes.size(); i++)
		{
			if (i % 8 == 0)
				out.push_back(0);
			if (i == 0)
				out.push_back(0); // the other flags, which only copies use up
			out.push_back(bytes[i]);
		}
		return out;
	}

	/// A file with textures. Those with the same contents have them only once, for a file must not be too large.
	inline std::vector<u8> TexturePack(const std::map<std::string, std::vector<u8>>& textures)
	{
		std::vector<u8> entries, blocks;
		std::map<std::vector<u8>, std::pair<u32, u32>> places;
		const u32 first = static_cast<u32>(8 + 8 + textures.size() * 24);
		for (const auto& [name, data] : textures)
		{
			const u32 size = static_cast<u32>(data.size());
			if (!places.contains(data))
			{
				const std::vector<u8> packed = PackBytes(data);
				const u32 all = static_cast<u32>(packed.size() + 24);
				places[data] = {first + static_cast<u32>(blocks.size()), all};
				Append(blocks, {0x55441122, size, all, 0, 0, 0});
				blocks.insert(blocks.end(), packed.begin(), packed.end());
			}
			const auto& [at, all] = places[data];
			Append(entries, {NameNumber(name), at, all, size, 0, 0});
		}
		std::vector<u8> file;
		Append(file, {0xb3310000, static_cast<u32>(8 + entries.size()), 0x33310003, static_cast<u32>(entries.size())});
		file.insert(file.end(), entries.begin(), entries.end());
		file.insert(file.end(), blocks.begin(), blocks.end());
		return file;
	}

	inline constexpr u32 DIRECTORY = 20, INNER_DIRECTORY = 21, LIST_SECTOR = 30, FILES_SECTOR = 40;

	/// The groups of pictures on the way to one, each with another group in front of the next one. The address of the last one is that
	/// of the first and 0x200 for each name.
	inline void PutGroups(GuestMemory& mem, u32 pointer, u32 at, u32 children, std::initializer_list<u32> names)
	{
		mem.Put(pointer, at);
		mem.Put<u32>(at + 0x18, 5);
		for (const u32 name : names)
		{
			const u32 other = at + 0x100, next = at + 0x200;
			mem.Put<u32>(at + children, 2);
			mem.Put(at + children + 4, other);
			mem.Put(other, next);
			mem.Put<u32>(other + 0x10, 0x1234);
			for (const u32 group : {other, next})
				mem.Put<u32>(group + 0x18, 5);
			mem.Put(next + 0x10, name);
			mem.Put<u32>(next + 0x1c, 0x42000000);
			at = next;
		}
	}

	/// An entry of a directory on a disc.
	inline size_t AddEntry(std::vector<u8>& to, size_t at, std::string_view name, u32 sector, u32 size, bool directory)
	{
		const size_t length = (33 + name.size() + 1) & ~size_t(1);
		to[at] = static_cast<u8>(length);
		std::memcpy(&to[at + 2], &sector, 4);
		std::memcpy(&to[at + 10], &size, 4);
		to[at + 25] = directory ? 2 : 0;
		to[at + 32] = static_cast<u8>(name.size());
		std::ranges::copy(name, to.begin() + at + 33);
		return at + length;
	}

	inline Disc WithFiles(const std::map<std::string, std::vector<u8>>& files)
	{
		std::vector<u8> list, all;
		for (const auto& [name, data] : files)
		{
			Append(list, {NameNumber(name), 0, static_cast<u32>(all.size() / 2048), 0, static_cast<u32>(data.size()), 0});
			all.insert(all.end(), data.begin(), data.end());
			all.resize((all.size() + 2047) / 2048 * 2048);
		}
		Disc disc;
		std::vector<u8>& volume = disc.Add(16, 2048);
		volume[0] = 1;
		std::ranges::copy(std::string_view("CD001"), volume.begin() + 1);
		AddEntry(volume, 156, std::string_view("\0", 1), DIRECTORY, 2048, true);
		AddEntry(disc.Add(DIRECTORY, 2048), 0, "NFS", INNER_DIRECTORY, 2048, true);
		std::vector<u8>& inner = disc.Add(INNER_DIRECTORY, 2048);
		const size_t next = AddEntry(inner, 0, "ZDIR.BIN;1", LIST_SECTOR, static_cast<u32>(list.size()), false);
		AddEntry(inner, next, "ZZDATA0.BIN;1", FILES_SECTOR, static_cast<u32>(all.size()), false);
		disc.Add(LIST_SECTOR, list.size()) = list;
		disc.Add(FILES_SECTOR, all.size()) = all;
		return disc;
	}
} // namespace GamePanelTest

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/GamePanelArt.h"
#include "GamePanels/GranTurismo4.h"

#include "GS/GSTables.h"

#include <algorithm>
#include <cstring>
#include <zlib.h>

namespace GamePanels
{
	namespace
	{
		using Bytes = std::span<const u8>;
		using Buffer = std::vector<u8>;

		u32 Checksum(Bytes bytes, u32 seed = 0)
		{
			return crc32(seed, bytes.data(), static_cast<uInt>(bytes.size()));
		}

		u32 Word(const u8* p)
		{
			u32 value;
			std::memcpy(&value, p, sizeof(value));
			return value;
		}

		/// Where the GS keeps a pixel of a texture that starts at address 0, counted in pixels of its depth.
		int Position(int x, int y, int width, int depth)
		{
			const int page_width = depth >= 16 ? 64 : 128;
			const int page_height = 65536 / depth / page_width;
			const int page = (y / page_height) * std::max(1, width / page_width) + x / page_width;
			switch (depth)
			{
				case 4:
					return (page * 32 + blockTable4.lookup(x / 32, y / 16)) * 512 + columnTable4[y % 16][x % 32];
				case 8:
					return (page * 32 + blockTable8.lookup(x / 16, y / 16)) * 256 + columnTable8[y % 16][x % 16];
				case 16:
					return (page * 32 + blockTable16.lookup(x / 16, y / 8)) * 128 + columnTable16[y % 8][x % 16];
				default:
					return (page * 32 + blockTable32.lookup(x / 8, y / 8)) * 64 + columnTable32[y % 8][x % 8];
			}
		}

		constexpr int PAGE_WIDTH = 64; // of 32-bit pixels

		/// The indices from one row to the next. The transfer that carries an Upload texture is at least one block of GS
		/// memory wide, which is 32 indices of 4 bits or 16 of 8.
		int RowLength(const Texture& t)
		{
			return t.layout == Layout::Upload ? std::max(128 / t.depth, t.width) : std::max(t.stride, t.width);
		}

		size_t PixelBytes(const Texture& t)
		{
			if (t.layout == Layout::Pages)
			{
				// 8 KiB each, 128 indices wide.
				const int height = t.depth == 8 ? 64 : 128;
				return size_t((t.width + 127) / 128) * ((t.height + height - 1) / height) * 8192;
			}
			return size_t(RowLength(t)) * t.height * (t.layout == Layout::High ? 32 : t.depth) / 8;
		}

		// The width of a palette where it is a picture of its own.
		int PaletteWidth(const Texture& t) { return t.depth == 8 ? 16 : 8; }

		size_t PaletteBytes(const Texture& t)
		{
			// Between the rows of a palette sent as part of a wider picture lie other palettes.
			const int width = PaletteWidth(t), rows = (1 << t.depth) / width;
			return t.layout == Layout::Pages ? ((rows - 1) * PAGE_WIDTH + width) * 4 : size_t(4) << t.depth;
		}

		// These places are constants of the identified program. Where a game loads its textures at a different address
		// each time, the place goes through one of its pointers.
		constexpr Texture LIBERTY_STORIES_TEXTURES[] = {
			// Through the engine's own sprite: a pointer to a texture, whose first word points to its raster, whose first
			// word points to the indices.
			{"font1", 256, 256, 4, Layout::Upload, {0x40845c, 0, 3}, {0x40845c, 0x8000, 3}, 0xb536fb2f},
			{"hudnumbers", 128, 64, 8, Layout::Upload, {0x433e1c, 0, 3}, {0x433e1c, 0x2000, 3}, 0xb8ce2f00},
		};
		// The game reuses the palettes' places in GS memory, so the originals are read from main memory.
		constexpr Texture GOD_OF_WAR_2_TEXTURES[] = {
			{"meter", 256, 96, 8, Layout::High, 0x1a9c00, {0x459a70, 0xd30}, 0x03b79865, 0x71fb102f},
			{"eye", 64, 64, 8, Layout::High, 0x1d0200, {0x459b30, 0xd0}, 0x38f298af, 0x9c4143e0},
		};
		// The sheet of the game's gauges is always in main memory. Its copy in GS memory loses parts to other pictures.
		constexpr Texture SNAKE_EATER_TEXTURES[] = {
			{"type", 512, 128, 4, Layout::Pages, 0x7e8480, 0x7fc480, 0xf3db8eb2, 0xb1c836d2},
		};
		constexpr Texture ARMORED_CORE_3_TEXTURES[] = {
			// In the file of the cockpit's pictures, which the game loads for each mission and keeps a pointer to.
			{"cockpit", 256, 256, 8, Layout::Linear, {0x5bdfc4, 0xb0}, {0x5bdfc4, 0x100b0}, 0xeef693f5, 0x13dc19cc},
		};
		constexpr Texture KATAMARI_TEXTURES[] = {
			{"letters", 256, 128, 4, Layout::Local, 0x3d8000, 0x3f0000, 0x5ff8b8cf, 0xb99ed6c0},
		};
		// These move about in GS memory during a race, so they are read as the game keeps them for the transfer.
		constexpr Texture BURNOUT_3_TEXTURES[] = {
			{"speedo", 64, 32, 8, Layout::Upload, 0x742690, 0x742ee0, 0xb3b21645},
			{"tread", 64, 64, 4, Layout::Upload, 0x691790, 0x693810, 0x41e61cc7},
		};
		constexpr Texture GRAN_TURISMO_4_TEXTURES[] = {
			{"outline", 0, 0, 4, Layout::Linear, 0x0, 0x0, 0, 0, 0, FindGranTurismo4Outline},
		};

		/// The number that the pointers of a place lead to, or 0 when one of them leads out of memory.
		u32 Follow(Bytes memory, const Place& place)
		{
			u64 from = place.pointer;
			for (int step = 0; step < place.steps; step++)
			{
				if (from > memory.size() || memory.size() - from < sizeof(u32))
					return 0;
				from = Word(memory.data() + from);
				if (from < 0x100000 || (from & 3))
					return 0;
			}
			return static_cast<u32>(from);
		}

		/// The icons a city's game draws on its radar, by number. The game keeps them all in main memory while it runs.
		struct Icons
		{
			u32 table; // of a pointer for each icon
			int count;
			int steps; // the pointers from the table to the icon's description, counting the table's own
			Layout layout;
			bool (*find)(Bytes memory, Texture& texture);
		};

		bool SetIcon(Texture& t, u32 pixels, u32 palette, u32 depth)
		{
			t.pixels = pixels;
			t.palette = palette;
			t.depth = static_cast<int>(depth);
			return pixels >= 0x100000 && palette >= 0x100000 && !((pixels | palette) & 3) && (depth == 4 || depth == 8);
		}

		// These read an icon's description. It takes the place of the pointers in the texture that led to it.
		bool FindIcon(Bytes memory, Texture& t)
		{
			const u32 at = Follow(memory, t.pixels);
			if (!at || memory.size() < 24 || at > memory.size() - 24)
				return false;
			const u8* raster = memory.data() + at;
			// The arrow among them is larger. No marker has it.
			return Word(raster + 12) == ICON_SIZE && Word(raster + 16) == ICON_SIZE &&
			       SetIcon(t, Word(raster + 4), Word(raster + 8), Word(raster + 20));
		}

		bool FindLibertyStoriesIcon(Bytes memory, Texture& t)
		{
			const u32 at = Follow(memory, t.pixels);
			if (!at || memory.size() < 8 || at > memory.size() - 8)
				return false;
			// 6 bits each: the width and the height as powers of two, and the depth. The palette follows the indices.
			const u32 pixels = Word(memory.data() + at), form = Word(memory.data() + at + 4);
			const u32 depth = (form >> 12) & 63;
			t.layout = (form & (1 << 24)) ? Layout::Upload : Layout::Linear;
			return (1 << (form & 31)) == ICON_SIZE && (1 << ((form >> 6) & 31)) == ICON_SIZE &&
			       SetIcon(t, pixels, pixels + ICON_SIZE * ICON_SIZE * depth / 8, depth);
		}

		constexpr Icons LIBERTY_CITY_ICONS = {0x3fba20, 21, 3, Layout::Linear, FindIcon};
		constexpr Icons VICE_CITY_ICONS = {0x4422d0, 40, 3, Layout::Upload, FindIcon};
		constexpr Icons SAN_ANDREAS_ICONS = {0x703a70, 64, 2, Layout::Upload, FindIcon};
		constexpr Icons SAN_ANDREAS_3_ICONS = {0x7045f0, 64, 2, Layout::Upload, FindIcon};
		constexpr Icons LIBERTY_STORIES_ICONS = {0x388fc8, 62, 3, Layout::Upload, FindLibertyStoriesIcon};

		/// Consecutive sectors of a supported disc.
		struct Extent
		{
			u32 sector, size, crc;
		};

		Buffer Read(const SectorReader& read, const Extent& extent)
		{
			Buffer bytes(extent.size);
			if (!read(extent.sector, bytes) || Checksum(bytes) != extent.crc)
				return {};
			return bytes;
		}

		/// One texture on the disc. Its places count from the start of the extent, and the extent's checksum covers it.
		struct DiscPicture
		{
			Extent extent;
			Texture texture;
		};

		// The panel's background, a wall and a border of one of the game's levels. In memory only while that level is.
		constexpr DiscPicture GOD_OF_WAR_2_PICTURES[] = {
			{{967172, 0x1800, 0x81fd1160}, {"stone", 128, 64, 4, Layout::Linear, 424, 4584}},
			{{967019, 0x1800, 0x6722d0a0}, {"frieze", 128, 64, 4, Layout::Linear, 296, 4456}},
		};

		/// A square texture inside one of a city's two files.
		struct Sheet
		{
			const char* name; // null ends the list
			bool hud; // in the file of the game's own gauges, not in the fonts
			int size, depth;
			u32 pixels, palette;
		};

		// Where the Grand Theft Auto discs keep the street map, as one small texture per square, and the lettering.
		struct CityDisc
		{
			enum class Map
			{
				Records, // one after the other
				Archive, // scattered; the extent is the archive's directory
				Named, // among other records, each a texture without a dictionary around it
			} map;
			Extent streets;
			Layout layout;
			Extent fonts, hud;
			Sheet sheets[4];
		};

		constexpr u32 TILE_RECORD = 10240;

		constexpr CityDisc LIBERTY_CITY_DISC = {CityDisc::Map::Records, {1208023, 0xa0000, 0x6f26ec09}, Layout::Linear,
			{1039415, 296236, 0x1e30c490}, {1040334, 98520, 0x82e0b77a},
			{{"font1", false, 512, 4, 0x11c, 0x2016c}, {"radar_north", true, 16, 4, 0xa7f4, 0xa8c4},
				{"radardisc", true, 64, 4, 0xe890, 0xf0e0}}};
		constexpr CityDisc VICE_CITY_DISC = {CityDisc::Map::Records, {378560, 0xa0000, 0xa4037dbe}, Layout::Upload,
			{47160, 263096, 0xfd2342d9}, {47289, 104088, 0x04510d54},
			{{"font1", false, 512, 4, 0x202e0, 0x40330}, {"font2", false, 512, 4, 0x118, 0x20168},
				{"radar_north", true, 16, 4, 0x1417c, 0x142cc}, {"radardisc", true, 64, 8, 0x16cb8, 0x17d08}}};
		constexpr CityDisc SAN_ANDREAS_DISC = {CityDisc::Map::Archive, {950925, 600000, 0x1ae2c377}, Layout::Upload,
			{24442, 263088, 0x9d23c942}, {24582, 56468, 0xd6ded5fb},
			{{"font1", false, 512, 4, 0x114, 0x20164}, {"font2", false, 512, 4, 0x202d8, 0x40328},
				{"radar_north", true, 16, 4, 0xd7f0, 0xd940}}};
		constexpr CityDisc SAN_ANDREAS_3_DISC = {CityDisc::Map::Archive, {950927, 600000, 0x5dbc718a}, Layout::Upload,
			{24444, 263088, 0x9d23c942}, {24584, 56468, 0xd6ded5fb},
			{{"font1", false, 512, 4, 0x114, 0x20164}, {"font2", false, 512, 4, 0x202d8, 0x40328},
				{"radar_north", true, 16, 4, 0xd7f0, 0xd940}}};
		// Its lettering comes from memory. The disc has 63 squares; the one missing is open water.
		constexpr CityDisc LIBERTY_STORIES_DISC = {CityDisc::Map::Named, {1238879, 0xa2000, 0x3065fb2a}, Layout::Upload,
			{}, {}, {}};

		/// The map squares' records in one buffer, or an empty one.
		Buffer ReadStreets(const CityDisc& disc, const SectorReader& read)
		{
			Buffer data = Read(read, disc.streets);
			if (disc.map != CityDisc::Map::Archive || data.empty())
				return data;

			// Directory entries are 32 bytes: sector, size in sectors, name.
			constexpr u32 entry_size = 32, header_size = 8;
			constexpr u32 tiles_crc = 0xfe299e20;
			const Buffer directory = std::move(data);
			const u32 entries = Word(directory.data() + 4);
			if (entries > (directory.size() - header_size) / entry_size)
				return {};
			std::vector<u32> sectors;
			for (u32 i = 0; i < entries; i++)
			{
				const u8* entry = directory.data() + header_size + entry_size * i;
				if (!std::memcmp(entry + 8, "radar", 5) && Word(entry + 4) == TILE_RECORD / 2048)
					sectors.push_back(disc.streets.sector + Word(entry));
			}
			// In disc order, which is not the map's. Each record has its square's name.
			std::sort(sectors.begin(), sectors.end());
			data.assign(sectors.size() * TILE_RECORD, 0);
			for (size_t i = 0; i < sectors.size(); i++)
			{
				if (!read(sectors[i], std::span(data).subspan(i * TILE_RECORD, TILE_RECORD)))
					return {};
			}
			return Checksum(data) == tiles_crc ? data : Buffer();
		}

		bool PublishStreets(const CityDisc& disc, const SectorReader& read, const Publish& publish)
		{
			const bool named = disc.map == CityDisc::Map::Named;
			const Buffer data = ReadStreets(disc, read);
			for (size_t start = 0; start + TILE_RECORD <= data.size(); start += 2048)
			{
				const Bytes record = Bytes(data).subspan(start, TILE_RECORD);
				const u8* name = record.data() + (named ? 0x2098 : 72);
				if (std::memcmp(name, "radar", 5) || (named && std::memcmp(record.data(), "xet\0", 4)))
					continue;
				int id = 0;
				for (int i = 5; i < 8 && name[i] >= '0' && name[i] <= '9'; i++)
					id = 10 * id + (name[i] - '0');

				// Names are padded to 4 bytes, so a number of three digits moves the picture on by 4.
				const u32 pixels = named ? 64 : disc.layout == Layout::Linear ? 0x11c : id >= 100 ? 0x118 : 0x114;
				const u32 palette = pixels + (named ? 8192 : 8272);
				const Texture texture{"map", 128, 128, 4, disc.layout, pixels, palette};
				if (!Decode(texture, record.subspan(pixels), record.subspan(palette), publish, id))
					return false;
				start += TILE_RECORD - 2048;
			}
			return !data.empty();
		}

		bool PublishCity(const CityDisc& disc, const SectorReader& read, const Publish& publish)
		{
			if (!PublishStreets(disc, read, publish))
				return false;
			if (!disc.sheets[0].name)
				return true;

			const Buffer fonts = Read(read, disc.fonts), hud = Read(read, disc.hud);
			if (fonts.empty() || hud.empty())
				return false;
			for (const Sheet& sheet : disc.sheets)
			{
				if (!sheet.name)
					break;
				const Bytes file = sheet.hud ? hud : fonts;
				const Texture texture{sheet.name, sheet.size, sheet.size, sheet.depth, disc.layout, sheet.pixels, sheet.palette};
				if (!Decode(texture, file.subspan(sheet.pixels), file.subspan(sheet.palette), publish))
					return false;
			}
			return true;
		}

		template <const CityDisc& DISC>
		bool PublishCity(const SectorReader& read, const Publish& publish)
		{
			return PublishCity(DISC, read, publish);
		}

		/// Where one game's pictures come from.
		struct Recipe
		{
			Game game;
			std::span<const Texture> memory;
			bool (*disc)(const SectorReader& read, const Publish& publish) = nullptr;
			std::span<const DiscPicture> pictures = {};
			const Icons* icons = nullptr;
		};

		constexpr Recipe RECIPES[] = {
			{Game::LibertyCity, {}, PublishCity<LIBERTY_CITY_DISC>, {}, &LIBERTY_CITY_ICONS},
			{Game::ViceCity, {}, PublishCity<VICE_CITY_DISC>, {}, &VICE_CITY_ICONS},
			{Game::SanAndreas, {}, PublishCity<SAN_ANDREAS_DISC>, {}, &SAN_ANDREAS_ICONS},
			{Game::SanAndreas3, {}, PublishCity<SAN_ANDREAS_3_DISC>, {}, &SAN_ANDREAS_3_ICONS},
			{Game::LibertyStories, LIBERTY_STORIES_TEXTURES, PublishCity<LIBERTY_STORIES_DISC>, {}, &LIBERTY_STORIES_ICONS},
			{Game::GodOfWar2, GOD_OF_WAR_2_TEXTURES, nullptr, GOD_OF_WAR_2_PICTURES},
			{Game::SnakeEater, SNAKE_EATER_TEXTURES, nullptr},
			{Game::ArmoredCore3, ARMORED_CORE_3_TEXTURES, nullptr},
			{Game::Katamari, KATAMARI_TEXTURES, nullptr},
			{Game::Burnout3, BURNOUT_3_TEXTURES, nullptr},
			{Game::GranTurismo4, GRAN_TURISMO_4_TEXTURES, nullptr},
		};

		const Recipe* FindRecipe(Game game)
		{
			const auto it = std::find_if(std::begin(RECIPES), std::end(RECIPES), [&](const Recipe& r) { return r.game == game; });
			return it == std::end(RECIPES) ? nullptr : it;
		}
	} // namespace

	bool Decode(const Texture& t, Bytes pixels, Bytes palette, const Publish& publish, int tile)
	{
		if (palette.size() < PaletteBytes(t) || pixels.size() < PixelBytes(t))
			return false;

		const int colours = 1 << t.depth;
		std::array<u32, 256> table;
		for (int i = 0; i < colours; i++)
		{
			// In a palette of 256 the GS swaps the second and the third 8 of every 32 colours.
			int from = colours == 256 ? (i & ~24) | ((i & 8) << 1) | ((i & 16) >> 1) : i;
			const int stride = PaletteWidth(t);
			if (t.layout == Layout::Local)
				from = Position(from % stride, from / stride, stride, 32);
			else if (t.layout == Layout::Pages)
				from = from / stride * PAGE_WIDTH + from % stride;
			// An alpha of 128 is opaque.
			const u8* c = palette.data() + from * 4;
			table[i] = (std::min(255u, c[3] * 2u) << 24) | (c[0] << 16) | (c[1] << 8) | c[2];
		}

		// The game sends an Upload texture as a picture of half the width and half the height with four indices to a
		// pixel, and a Pages texture as a 32-bit picture. sent[] gives the place in the file of each such pixel of GS
		// memory.
		const int width = RowLength(t);
		const int sent_width = t.layout == Layout::Pages ? PAGE_WIDTH : width / 2;
		const int sent_depth = t.layout == Layout::Pages ? 32 : t.depth * 4;
		const int group = sent_depth / t.depth; // indices to a pixel
		std::vector<int> sent;
		if (t.layout == Layout::Upload || t.layout == Layout::Pages)
		{
			sent.resize(PixelBytes(t) * 8 / sent_depth);
			for (int i = 0; i < static_cast<int>(sent.size()); i++)
				sent[Position(i % sent_width, i / sent_width, sent_width, sent_depth)] = i;
		}

		std::vector<u32> image(t.width * t.height);
		for (int y = 0; y < t.height; y++)
		{
			for (int x = 0; x < t.width; x++)
			{
				int p = y * width + x;
				if (t.layout != Layout::Linear)
					p = Position(x, y, width, t.layout == Layout::High ? 32 : t.depth);
				if (!sent.empty())
					p = sent[p / group] * group + p % group;
				const int index = t.layout == Layout::High ? pixels[p * 4 + 3] :
								  t.depth == 4             ? (pixels[p / 2] >> (4 * (p & 1))) & 15 :
															 pixels[p];
				image[y * t.width + x] = table[index];
			}
		}
		return publish(t.name, t.width, t.height, tile, image);
	}

	Parts AllParts(Game game)
	{
		const Recipe* recipe = FindRecipe(game);
		if (!recipe)
			return 0;
		const Parts textures = ((1u << (recipe->memory.size() + (recipe->icons ? 1 : 0))) - 1) * (DISC_PART << 1);
		return textures | (recipe->disc || !recipe->pictures.empty() ? DISC_PART : 0);
	}

	Snapshot::Snapshot(const Texture& texture, Parts part)
		: texture(texture)
		, part(part)
		, pixels(PixelBytes(texture))
		, palette(PaletteBytes(texture))
	{
	}

	std::vector<Snapshot> TexturesInMemory(Game game, Parts wanted)
	{
		std::vector<Snapshot> shots;
		if (const Recipe* recipe = FindRecipe(game))
		{
			Parts part = DISC_PART;
			for (const Texture& texture : recipe->memory)
			{
				part <<= 1;
				if (wanted & part)
					shots.emplace_back(texture, part);
			}
			// The icons are one part, as none of them comes or goes on its own.
			part <<= 1;
			for (int i = 0; recipe->icons && (wanted & part) && i < recipe->icons->count; i++)
			{
				const Icons& icons = *recipe->icons;
				Texture icon{"marks", ICON_SIZE, ICON_SIZE, 4, icons.layout, {icons.table + i * 4, 0, icons.steps}, 0};
				icon.tile = i;
				icon.find = icons.find;
				shots.emplace_back(icon, part);
			}
		}
		return shots;
	}

	namespace
	{
		bool PixelsInGraphics(const Texture& t) { return t.layout == Layout::Local || t.layout == Layout::High; }
		bool PaletteInGraphics(const Texture& t) { return t.layout == Layout::Local; }

		bool Copy(Bytes memory, const Place& place, Buffer& to)
		{
			u64 from = Follow(memory, place);
			if (!from && place.steps)
				return false;
			from += place.address;
			if (from > memory.size() || memory.size() - from < to.size())
				return false;
			std::memcpy(to.data(), memory.data() + from, to.size());
			return true;
		}
	} // namespace

	bool NeedsGraphicsMemory(const std::vector<Snapshot>& shots)
	{
		return std::any_of(shots.begin(), shots.end(), [](const Snapshot& shot) { return PixelsInGraphics(shot.texture); });
	}

	void CaptureMain(std::vector<Snapshot>& shots, Bytes memory)
	{
		for (Snapshot& shot : shots)
		{
			if (shot.texture.find)
			{
				shot.captured = shot.texture.find(memory, shot.texture);
				if (!shot.captured)
					continue;
				shot.pixels.resize(PixelBytes(shot.texture));
				shot.palette.resize(PaletteBytes(shot.texture));
			}
			if (!PixelsInGraphics(shot.texture))
				shot.captured &= Copy(memory, shot.texture.pixels, shot.pixels);
			if (!PaletteInGraphics(shot.texture))
				shot.captured &= Copy(memory, shot.texture.palette, shot.palette);
		}
	}

	void CaptureGraphics(std::vector<Snapshot>& shots, Bytes memory)
	{
		for (Snapshot& shot : shots)
		{
			if (PixelsInGraphics(shot.texture))
				shot.captured &= Copy(memory, shot.texture.pixels, shot.pixels);
			if (PaletteInGraphics(shot.texture))
				shot.captured &= Copy(memory, shot.texture.palette, shot.palette);
		}
	}

	Parts PublishTextures(const std::vector<Snapshot>& shots, const Publish& publish)
	{
		Parts published = 0;
		for (const Snapshot& shot : shots)
		{
			const Texture& t = shot.texture;
			bool matches = false;
			if (!shot.captured)
				continue;
			if (t.find)
				matches = true;
			else if (t.layout == Layout::Upload)
				matches = Checksum(shot.palette, Checksum(shot.pixels)) == t.pixel_crc;
			else if (t.layout == Layout::High)
			{
				// Only the top byte is this texture's. The game keeps other pictures in the lower three.
				Buffer plane(shot.pixels.size() / 4);
				for (size_t i = 0; i < plane.size(); i++)
					plane[i] = shot.pixels[4 * i + 3];
				matches = Checksum(plane) == t.pixel_crc && Checksum(shot.palette) == t.palette_crc;
			}
			else
				matches = Checksum(shot.pixels) == t.pixel_crc && Checksum(shot.palette) == t.palette_crc;

			if (!matches)
				continue;
			if (!Decode(t, shot.pixels, shot.palette, publish, t.tile))
				break;
			published |= shot.part;
		}
		return published;
	}

	bool PublishDisc(Game game, const SectorReader& read, const Publish& publish)
	{
		const Recipe* recipe = FindRecipe(game);
		if (!recipe || (!recipe->disc && recipe->pictures.empty()))
			return false;
		if (recipe->disc && !recipe->disc(read, publish))
			return false;
		for (const DiscPicture& picture : recipe->pictures)
		{
			const Buffer data = Read(read, picture.extent);
			const Texture& t = picture.texture;
			if (data.empty() ||
				!Decode(t, Bytes(data).subspan(t.pixels.address), Bytes(data).subspan(t.palette.address), publish))
				return false;
		}
		return true;
	}
} // namespace GamePanels

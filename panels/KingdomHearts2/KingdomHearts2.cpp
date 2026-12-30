// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Kingdom Hearts II Final Mix+.

#include "GamePanels/KingdomHearts2Frame.h"
#include "GamePanels/Panel.h"

#include <algorithm>
#include <bit>
#include <numbers>

namespace GamePanels
{
	namespace
	{
		// The game's own display is made of objects. Each starts with its class and has these flags, by which it is drawn.
		constexpr u32 SORA = 0x3485ec, FRIENDS[] = {0x3485f4, 0x3485f0}, RADAR = 0x34ae80; // the upper friend first
		constexpr u32 SORA_CLASS = 0x34a920, FRIEND_CLASS = 0x34a848, RADAR_CLASS = 0x34af08;
		constexpr u32 FLAGS = 0xc;
		constexpr u32 UNDRAWN = 2, ABSENT = 0x40, IN_FILM = 0x100; // a film sets all three, and an empty place in the party the second

		// The pieces of Sora's gauge, which the game leaves out one by one until the story has explained them.
		constexpr u32 HEALTH_PIECE = 0x1bcc, MAGIC_PIECE = 0x28ac, DRIVE_PIECE = 0x2d80;

		// A character, and what it has.
		constexpr u32 CHARACTER = 0x34, UNIT = 0x48c, MODEL = 0x7b0, PLACE = 0x540, DIRECTION = 0x550;
		constexpr u32 UNIT_CHARACTER = 0x25c;

		constexpr u32 FIGHTING = 0x8000; // of the word that says how the enemies stand to him

		/// Whether somebody plays: the start of what a save has is in memory then.
		bool Plays(const Memory& m) { return m.Text(0x32bb30, "KH2J:"); }

		/// The character that a gauge of this class belongs to, or 0 when the game does not show it.
		u32 ShownCharacter(const Memory& m, u32 pointer, u32 type)
		{
			const u32 gauge = m.Object(pointer);
			if (!gauge || m.Read(gauge) != type || (m.Read(gauge + FLAGS) & (ABSENT | IN_FILM)))
				return 0;
			const u32 character = m.Object(gauge + CHARACTER), unit = character ? m.Object(character + UNIT) : 0;
			return unit && m.Read(unit + UNIT_CHARACTER) == character ? character : 0;
		}

		/// What is left of the time in which magic comes back, in thousandths, or 0 while there is some.
		s32 Recharge(const Memory& m, u32 unit)
		{
			const float left = m.Read<float>(unit + 0x1bc), all = m.Read<float>(unit + 0x1c0);
			return all > 0 && left >= 0 && left <= all ? std::max(1l, std::lround(left / all * 1000)) : 0;
		}

		/// The gauge under his health: the drive he has gathered, or the time that is left of a form or of a friend he has called.
		bool ReadDrive(const Memory& m, u32 unit, Frame& f)
		{
			KingdomHearts2Frame panel{f};
			enum { NONE, DRIVE, FORM, SUMMON, ALONE };
			const u32 state = m.Read<u8>(unit + 0x1af);
			if (state == NONE || state == ALONE)
				return true;
			panel.changed() = state;
			if (state == DRIVE)
			{
				const u32 percent = m.Read<u8>(unit + 0x1b0), number = m.Read<u8>(unit + 0x1b1), most = m.Read<u8>(unit + 0x1b2);
				panel.energy() = percent * 10;
				panel.level() = number;
				panel.condition() = most && number == most;
				return percent <= 100 && number <= most && most <= 9;
			}
			const u32 parts = m.Read<u8>(unit + 0x1b3);
			const float left = m.Read<float>(unit + 0x1b4), all = m.Read<float>(unit + 0x1b8);
			if (state > SUMMON || !parts || parts > 9 || !(all > 0 && all < 1e6f && left >= 0 && left <= all))
				return false;
			const float part = all / parts;
			// While all of it is left the game shows the last part as full.
			const s32 whole = std::min(static_cast<s32>(left / part), s32(parts) - 1);
			panel.level() = whole;
			panel.energy() = std::clamp<s32>(std::lround((left / part - whole) * 1000), 0, 1000);
			return true;
		}

		// The map is a TIM2 file: a header, 16 colours for its pixels, and the colours after them.
		constexpr u32 MAP_SIDE = 512, MAP_HEADER = 0x40, MAP_PIXELS = MAP_SIDE * MAP_SIDE / 2, MAP_BYTES = MAP_HEADER + MAP_PIXELS + 64;

		u32 FindMap(const Memory& m, u32 radar)
		{
			const u32 file = m.Object(radar + 0xba0);
			const bool there = file && file + MAP_BYTES <= m.bytes.size() && m.Read(file) == 0x324d4954 && m.Read(file + 0x24) == (MAP_SIDE << 16 | MAP_SIDE);
			return there ? file : 0;
		}

		/// Tells the maps apart, by a few of their pixels. The game puts them all in the same place.
		s32 Stamp(const Memory& m, u32 file)
		{
			u32 stamp = Checksum(m.bytes.subspan(file + MAP_HEADER + MAP_PIXELS, 64));
			for (u32 at = MAP_SIDE * 4; at < MAP_PIXELS; at += MAP_SIDE * 8)
				stamp = Checksum(m.bytes.subspan(file + MAP_HEADER + at, MAP_SIDE / 2), stamp);
			return static_cast<s32>(stamp | 1);
		}

		/// The room's map, and where the leader is on it. Nothing while the game does not show it.
		bool ReadRadar(const Memory& m, Frame& f)
		{
			KingdomHearts2Frame panel{f};
			const u32 radar = m.Object(RADAR), leader = m.Object(0x34e948);
			const bool open = m.Read<u8>(0x1c61af4) && !m.Read<u8>(0x1c61af5) && (m.Read(0x32fcd4) & 8); // the last is an option
			if (!radar || !leader || !open || m.Read(radar) != RADAR_CLASS || !m.Read<u8>(radar + 0xbd0) || (m.Read(radar + FLAGS) & (ABSENT | IN_FILM)) ||
				(m.Read(0x34f240) & FIGHTING) || m.Read(0x1c61958) == 2)
				return true;
			const u32 map = FindMap(m, radar);
			if (!map)
				return true;
			const float scale = m.Read<float>(radar + 0xbb4); // of the world to a pixel
			const float x = m.Read<float>(leader + PLACE), z = m.Read<float>(leader + PLACE + 8);
			const float dx = m.Read<float>(leader + DIRECTION), dz = m.Read<float>(leader + DIRECTION + 8);
			if (!(scale > 1 && scale < 1000 && std::abs(x) < 1e5f && std::abs(z) < 1e5f && std::abs(dx) <= 1.01f && std::abs(dz) <= 1.01f))
				return false;
			panel.radar() = 1;
			panel.room() = Stamp(m, map);
			panel.east() = std::lround(x / scale * 10);
			panel.north() = std::lround(z / scale * 10);
			panel.facing() = (std::lround(std::atan2(dx, dz) * 180 / std::numbers::pi_v<float>) + 360) % 360;
			return true;
		}

		bool ReadKingdomHearts2(const Memory& m, Frame& f)
		{
			KingdomHearts2Frame panel{f};
			// The second is there for the main menu, the pause and the boxes that explain something.
			if (!Plays(m) || m.Read(0x32ba04) != 0)
				return false;
			const u32 sora = ShownCharacter(m, SORA, SORA_CLASS);
			if (!sora)
				return false;
			const u32 gauge = m.Object(SORA), unit = m.Object(sora + UNIT);
			const auto has = [&](u32 piece) { return !(m.Read(gauge + piece + FLAGS) & ABSENT); };
			panel.health() = m.Read<s32>(unit);
			panel.capacity() = m.Read<s32>(unit + 4);
			panel.magic() = m.Read<s32>(unit + 0x180);
			panel.magicCap() = m.Read<s32>(unit + 0x184);
			if (panel.capacity() <= 0 || panel.capacity() > 255 || panel.health() < 0 || panel.health() > panel.capacity() || panel.magicCap() < 0 || panel.magicCap() > 255 || panel.magic() < 0 ||
				panel.magic() > panel.magicCap())
				return false;
			panel.charging() = Recharge(m, unit);
			panel.shown() = (has(HEALTH_PIECE) ? 1 : 0) | (has(MAGIC_PIECE) ? 2 : 0);
			if (has(DRIVE_PIECE) && !ReadDrive(m, unit, f))
				return false;

			u32 faces = m.Object(sora + MODEL);
			for (u32 i = 0; i < std::size(FRIENDS); i++)
			{
				const u32 character = ShownCharacter(m, FRIENDS[i], FRIEND_CLASS);
				if (!character)
					continue;
				const u32 his = m.Object(character + UNIT);
				const u32 health = m.Read(his), most = m.Read(his + 4), magic = m.Read(his + 0x180), magic_most = m.Read(his + 0x184);
				if (!most || most > 0x7fff || health > most || magic_most > 0x7fff || magic > magic_most)
					return false;
				const u32 index = panel.members()++;
				panel.setFriendHealth(index, health);
				panel.setFriendCapacity(index, most);
				panel.setFriendMagic(index, magic);
				panel.setFriendMagicCap(index, magic_most);
				panel.friendNumber(index) = i;
				faces = faces * 31 + m.Object(character + MODEL);
			}
			panel.face() = static_cast<s32>(faces);
			panel.setWorld(m.Read<u8>(0x32bae0));
			panel.setArea(m.Read<u8>(0x32bae1));
			return ReadRadar(m, f);
		}

		// The pieces that the gauges draw, each an object of its own inside them. The effects come and go.
		constexpr u32 SORA_PIECES[] = {0x40, 0x1a30, 0x1bcc, 0x1d68, 0x1f04, 0x20a0, 0x223c, 0x23d8, 0x2574, 0x2710, 0x28ac, 0x2a48, 0x2be4, 0x2d80, 0x2f1c,
			0x30b8, 0x3260, 0x33b0, 0x3600, 0x3850, 0x3aa0};
		constexpr u32 FRIEND_PIECES[] = {0x40, 0x394, 0x530, 0x6cc, 0x868, 0xa10, 0xc60, 0xeb0, 0x1100, 0x1350};
		constexpr u32 EFFECTS = 0x394, EFFECT_SIZE = 0x198, EFFECT_COUNT = 10, EFFECT_CLASS = 0x347e60;

		/// The game itself sets this flag only together with the one for films, so on its own it can only be from here.
		std::vector<Switch> KingdomHearts2Switches(const Memory& m)
		{
			std::vector<Switch> switches;
			const auto add = [&](u32 items, u32 gauge, u32 piece) {
				if (!(m.Read(piece + FLAGS) & IN_FILM))
					switches.push_back({items, piece + FLAGS, UNDRAWN, UNDRAWN, 0, true, gauge});
			};
			const auto find = [&](u32 pointer, u32 type) {
				const u32 object = m.Object(pointer);
				return object && m.Read(object) == type && object < MEMORY_SIZE - 0x4000 ? object : 0;
			};
			if (const u32 gauge = find(SORA, SORA_CLASS))
			{
				constexpr u32 items = Bit(Item::Health) | Bit(Item::Magic) | Bit(Item::Energy);
				for (const u32 piece : SORA_PIECES)
					add(items, gauge, gauge + piece);
				for (u32 i = 0; i < EFFECT_COUNT; i++)
				{
					const u32 effect = gauge + EFFECTS + i * EFFECT_SIZE;
					if (m.Read(effect) == EFFECT_CLASS)
						add(items, gauge, effect);
				}
			}
			for (const u32 pointer : FRIENDS)
			{
				if (const u32 gauge = find(pointer, FRIEND_CLASS))
				{
					for (const u32 piece : FRIEND_PIECES)
						add(Bit(Item::Party), gauge, gauge + piece);
				}
			}
			if (const u32 radar = find(RADAR, RADAR_CLASS))
				add(Bit(Item::Map), radar, radar);
			return switches;
		}

		// ---- The pictures ----

		constexpr u32 PALETTE_BYTES = 256 * 4;

		void Append(Buffer& data, Bytes bytes) { data.insert(data.end(), bytes.begin(), bytes.end()); }

		/// Nothing in a room without a map. Once there is one the frame's Room changes, and the page asks again.
		bool GatherMap(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			if (!Plays(m))
				return false;
			const u32 radar = m.Object(RADAR), file = radar && m.Read(radar) == RADAR_CLASS ? FindMap(m, radar) : 0;
			data.clear();
			if (file)
				Append(data, memory.subspan(file, MAP_BYTES));
			return true;
		}

		/// The numbers of the picture "extent" are the middle of what is on the map, from the picture's own, and its size.
		bool PublishExtent(const Publish& publish, const std::vector<u32>& pixels, u32 land)
		{
			int left = MAP_SIDE, top = MAP_SIDE, right = 0, bottom = 0;
			for (int i = 0; i < int(pixels.size()); i++)
			{
				if (pixels[i] == land)
					continue;
				const int x = i % MAP_SIDE, y = i / MAP_SIDE;
				left = std::min(left, x);
				right = std::max(right, x + 1);
				top = std::min(top, y);
				bottom = std::max(bottom, y + 1);
			}
			if (right <= left)
				return false;
			std::vector<u32> image;
			for (const float number : {(left + right - s32(MAP_SIDE)) / 2.0f, (top + bottom - s32(MAP_SIDE)) / 2.0f, float(right - left), float(bottom - top)})
			{
				const u32 bits = std::bit_cast<u32>(number);
				image.push_back(0xff000000 | bits >> 16);
				image.push_back(0xff000000 | (bits & 0xffff));
			}
			return publish("extent", 2, 4, -1, image);
		}

		/// The first colour is the map's ground, which goes on around it.
		bool DrawMap(Bytes data, const Publish& publish)
		{
			if (data.empty())
				return publish("area", MAP_SIDE, 0, -1, {});
			const u32 type = data[0x23];
			if (type != 4 && type != 6)
				return false;
			const Bytes palette = data.last(64);
			const u32 land = 0xff000000 | palette[0] << 16 | palette[1] << 8 | palette[2];
			const Texture t{"area", MAP_SIDE, MAP_SIDE, 4, type == 6 ? Layout::Upload32 : Layout::Linear, 0, 0};
			return Decode(t, data.subspan(MAP_HEADER, MAP_PIXELS), palette, [&](const char* name, int w, int h, int tile, const std::vector<u32>& pixels) {
				// The game draws it half open, over the scene.
				std::vector<u32> whole = pixels;
				for (u32& pixel : whole)
					pixel |= 0xff000000;
				return PublishExtent(publish, whole, land) && publish("land", 1, 1, -1, {land}) && publish(name, w, h, tile, whole);
			});
		}

		constexpr Drawing AREA = {GatherMap, DrawMap};

		// A picture of the game's own kind: these offsets are from the start of its header.
		constexpr u32 IMAGE = 0x44474d49, IMAGE_HEADER = 0x40, ARRANGED = 7;

		u32 ImageBytes(u32 w, u32 h) { return IMAGE_HEADER + w * h + PALETTE_BYTES; }

		/// The picture with a character's face, which is in the archive of its movements.
		u32 FindFace(const Memory& m, u32 character)
		{
			const u32 archive = m.Object(character + MODEL);
			if (!archive || m.Read(archive) != 0x01524142 || m.Read(archive + 4) > 16)
				return 0;
			for (u32 i = 0; i < m.Read(archive + 4); i++)
			{
				const u32 entry = archive + 16 + i * 16;
				if (m.Read<u16>(entry) == 0x18 && m.Read(entry + 4) == 0x65636166) // "face"
				{
					const u32 image = m.Object(entry + 8);
					return image && m.Read<u16>(image + 0x26) == 0x13 ? image : 0;
				}
			}
			return 0;
		}

		struct FaceSize
		{
			u32 w, h;
		};
		constexpr FaceSize SORAS{256, 128}, FRIENDS_FACE{48, 48};
		constexpr u8 FACELESS = 1;

		/// The faces of those the game shows now. In the place of a friend who is away all is 0, and in that of one without a face the
		/// first byte is FACELESS.
		bool GatherFaces(Bytes memory, Buffer& data)
		{
			const Memory m{memory};
			data.clear();
			const u32 pointers[] = {SORA, FRIENDS[0], FRIENDS[1]};
			for (u32 i = 0; i < std::size(pointers); i++)
			{
				const FaceSize size = i ? FRIENDS_FACE : SORAS;
				const u32 bytes = ImageBytes(size.w, size.h);
				const u32 character = ShownCharacter(m, pointers[i], i ? FRIEND_CLASS : SORA_CLASS);
				const u32 image = character ? FindFace(m, character) : 0;
				const bool there = image && m.Read(image) == IMAGE && m.Read(image + 0x1c) == (size.h << 16 | size.w) &&
								   m.Read(image + 0x10) == bytes - PALETTE_BYTES && image + bytes <= memory.size();
				if (there)
					Append(data, memory.subspan(image, bytes));
				else if (i)
				{
					data.resize(data.size() + bytes);
					data[data.size() - bytes] = character ? FACELESS : 0;
				}
				else
					return false;
			}
			return true;
		}

		/// A colour of the game's sheets in the light of another: 0x80 leaves it as it is.
		u32 Lit(u32 pixel, u32 light)
		{
			u32 lit = pixel & 0xff000000;
			for (int shift = 0; shift < 24; shift += 8)
				lit |= std::min(255u, (pixel >> shift & 255) * (light >> shift & 255) / 128) << shift;
			return lit;
		}

		struct Cut
		{
			int left, top, right, bottom;
		};

		/// Publishes a part of a sheet, in a light that goes from one colour to the other.
		bool PublishCut(const Publish& publish, const char* name, const std::vector<u32>& sheet, int width, const Cut& cut, u32 from = 0x808080,
			u32 to = 0x808080, bool sideways = false)
		{
			const int w = cut.right - cut.left, h = cut.bottom - cut.top;
			std::vector<u32> image(w * h);
			for (int i = 0; i < w * h; i++)
			{
				const int at = sideways ? i % w : i / w, all = std::max(1, (sideways ? w : h) - 1);
				u32 light = 0;
				for (int shift = 0; shift < 24; shift += 8)
					light |= ((from >> shift & 255) * (all - at) + (to >> shift & 255) * at) / all << shift;
				image[i] = Lit(sheet[(cut.top + i / w) * width + cut.left + i % w], light);
			}
			return publish(name, w, h, -1, image);
		}

		/// Sora's sheet has his face as it is, while he is hit, and when little of his health is left. A friend is red when he is down.
		bool DrawFaces(Bytes data, const Publish& publish)
		{
			constexpr struct
			{
				const char *name, *down;
			} names[] = {{}, {"friend0", "down0"}, {"friend1", "down1"}};
			for (u32 i = 0; i < std::size(names); i++)
			{
				const FaceSize size = i ? FRIENDS_FACE : SORAS;
				const Bytes image = data.first(ImageBytes(size.w, size.h));
				data = data.subspan(image.size());
				if (Word(image.data()) != IMAGE)
				{
					// The one who had this place before is not to be seen in it.
					if (image[0] == FACELESS && (!publish(names[i].name, size.w, 0, -1, {}) || !publish(names[i].down, size.w, 0, -1, {})))
						return false;
					continue;
				}
				const Texture t{"", int(size.w), int(size.h), 8, Word(image.data() + 0x3c) == ARRANGED ? Layout::Upload32 : Layout::Linear, 0, 0};
				if (!Decode(t, image.subspan(IMAGE_HEADER, size.w * size.h), image.last(PALETTE_BYTES),
						[&](const char*, int w, int h, int, const std::vector<u32>& sheet) {
							if (i)
								return PublishCut(publish, names[i].name, sheet, w, {0, 0, w, h}) &&
									   PublishCut(publish, names[i].down, sheet, w, {0, 0, w, h}, 0x802018, 0x802018);
							return PublishCut(publish, "sora0", sheet, w, {0, 0, 70, 95}) && PublishCut(publish, "sora1", sheet, w, {70, 0, 140, 95}) &&
								   PublishCut(publish, "sora2", sheet, w, {142, 0, 212, 95});
						}))
					return false;
			}
			return true;
		}

		constexpr Drawing FACES = {GatherFaces, DrawFaces};

		// The sheet of the display, and the keyblade that stands for the leader on the map.
		constexpr u32 SHEET = 0x3d46e0, SHEET_SIDE = 256, SHEET_BYTES = IMAGE_HEADER + SHEET_SIDE * SHEET_SIDE + PALETTE_BYTES;
		constexpr u32 KEY = 0x34ac40, KEY_WIDTH = 64, KEY_HEIGHT = 16, KEY_BYTES = KEY_WIDTH * KEY_HEIGHT / 2 + 64;

		bool GatherSheet(Bytes memory, Buffer& data)
		{
			if (SHEET + SHEET_BYTES > memory.size() || Word(&memory[SHEET]) != IMAGE)
				return false;
			data.clear();
			Append(data, memory.subspan(SHEET, SHEET_BYTES));
			Append(data, memory.subspan(KEY, KEY_BYTES));
			return true;
		}

		/// The parts of the sheet in the colours that the game's display gives them.
		bool DrawSheet(Bytes data, const Publish& publish)
		{
			constexpr struct
			{
				const char* name;
				Cut cut;
				u32 from = 0x808080, to = 0x808080;
				bool sideways = false;
			} parts[] = {
				{"arcBack", {0, 59, 44, 103}},
				{"arc", {47, 61, 89, 103}},
				{"ringBack", {0, 104, 22, 126}},
				{"ringHealth", {25, 105, 46, 126}},
				{"ringMagic", {49, 105, 70, 126}},
				{"tail", {214, 148, 217, 158}, 0x94e707, 0x23bd01},
				{"drive", {1, 36, 39, 59}, 0xf7971c, 0xf7971c},
				{"drivePlate", {39, 36, 104, 59}, 0x3b1f00, 0x3b1f00},
				{"driveFill", {105, 36, 153, 54}, 0xf0641e, 0xfff00a, true},
				{"form", {1, 170, 39, 182}, 0xaaaa6e, 0xaaaa6e},
				{"formPlate", {39, 36, 104, 59}, 0x3c3c14, 0x3c3c14},
				{"formFill", {105, 36, 153, 54}, 0xf0f0c8, 0x787850, true},
				{"summon", {127, 174, 165, 186}, 0xaaaa6e, 0xaaaa6e},
				{"max", {181, 34, 214, 47}},
				{"mp", {157, 36, 181, 48}, 0x4d81c8, 0x4d81c8},
				{"mpLow", {157, 36, 181, 48}, 0xc84c61, 0xc84c61},
				{"mpFill", {216, 38, 217, 47}},
				{"heart", {190, 100, 221, 132}},
			};
			constexpr Cut digits[] = {{1, 17, 18, 36}, {18, 17, 31, 36}, {32, 17, 51, 36}, {51, 17, 69, 36}, {69, 17, 87, 36}, {87, 17, 105, 36},
				{105, 17, 123, 36}, {124, 17, 140, 36}, {140, 17, 159, 36}, {159, 17, 178, 36}};

			const Bytes pixels = data.subspan(IMAGE_HEADER, SHEET_SIDE * SHEET_SIDE), palette = data.subspan(IMAGE_HEADER + pixels.size(), PALETTE_BYTES);
			const Bytes key = data.last(KEY_BYTES);
			if (Checksum(pixels) != 0x861b94b9 || Checksum(palette) != 0x7b991d4d || Checksum(key.last(64), Checksum(key.first(KEY_BYTES - 64))) != 0xc44c7bd6)
				return false;
			const Texture t{"", SHEET_SIDE, SHEET_SIDE, 8, Layout::Upload32, 0, 0};
			return Decode(t, pixels, palette,
					   [&](const char*, int w, int, int, const std::vector<u32>& sheet) {
						   for (const auto& part : parts)
						   {
							   if (!PublishCut(publish, part.name, sheet, w, part.cut, part.from, part.to, part.sideways))
								   return false;
						   }
						   for (u32 i = 0; i < std::size(digits); i++)
						   {
							   // An empty gauge has a blue number.
							   const char drive[] = {'n', char('0' + i), 0}, form[] = {'f', char('0' + i), 0};
							   if (!PublishCut(publish, drive, sheet, w, digits[i], i ? 0xfff00a : 0x0af0ff, i ? 0xf0641e : 0x1e64f0) ||
								   !PublishCut(publish, form, sheet, w, digits[i], 0x787850, 0xf0f0dc))
								   return false;
						   }
						   return true;
					   }) &&
				   Decode({"", KEY_WIDTH, KEY_HEIGHT, 4, Layout::Linear, 0, 0}, key.first(KEY_BYTES - 64), key.last(64),
					   [&](const char*, int w, int, int, const std::vector<u32>& sheet) { return PublishCut(publish, "key", sheet, w, {11, 0, 22, 16}); });
		}

		constexpr Drawing DISPLAY = {GatherSheet, DrawSheet};

		// The page asks for the map again in every room, and for the faces when they change.
		constexpr Texture KINGDOM_HEARTS_2_TEXTURES[] = {
			{"area", 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &AREA},
			{"faces", 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &FACES},
			{"display", 0, 0, 4, Layout::Linear, 0, 0, 0, 0, 0, nullptr, -1, &DISPLAY},
		};
	} // namespace

	constexpr Panel KingdomHearts2Panel = {
		.read = ReadKingdomHearts2,
		.memory = KINGDOM_HEARTS_2_TEXTURES,
		.switches = KingdomHearts2Switches,
	};
} // namespace GamePanels

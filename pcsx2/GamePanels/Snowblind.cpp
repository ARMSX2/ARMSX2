// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/Snowblind.h"

#include <algorithm>

namespace GamePanels::Snowblind
{
	namespace
	{
		/// An entry of the list of loaded files begins with the file's name.
		struct FileList
		{
			u32 size, start, flags; // of an entry, and where it has the address of the file and FILE_SINGLE
			u32 part, address; // the size of an entry of the file's own list, and where it has the address of the part
		};
		constexpr FileList LISTINGS[] = {{0x28, 0x10, 0x14, 12, 4}, {0x40, 0x30, 0, 64, 0x38}};
		constexpr u32 FILE_SINGLE = 1; // the file is one thing and has no list
		constexpr u32 FILES_MOST = 256, PART_NAME = 56;

		constexpr u32 TEXT_MOST = 1000; // characters

		constexpr int PICTURE_MOST = 2048; // pixels to a side
		constexpr u32 TAGS_MOST = 16; // of a picture's list of transfers
		constexpr u32 TRANSFERS = 0x10; // the pointer to that list, which counts from the start of a file on the disc

		/// What CopyPicture writes in front of the palette and the pixels.
		struct Copied
		{
			u16 width, height;
			u16 sent_width, sent_height; // of the transfer
			u16 depth;
			u16 packed; // whether the indices were sent as a picture of 32 bits
			u32 bytes; // of the pixels
		};

		size_t PaletteBytes(int depth) { return size_t(4) << depth; }

		int Order(std::string_view a, std::string_view b) { return a < b ? -1 : a > b; }
	} // namespace

	std::string_view NameAt(const Memory& m, u32 address, size_t most)
	{
		if (address >= m.bytes.size())
			return {};
		const std::string_view text(reinterpret_cast<const char*>(m.bytes.data()) + address, std::min(most, m.bytes.size() - address));
		return text.substr(0, text.find('\0'));
	}

	u32 Sum(Bytes bytes, u32 seed)
	{
		return std::max(1u, Checksum(bytes, seed));
	}

	u32 Find(const Memory& m, const Engine& engine, std::string_view file, std::string_view part)
	{
		const FileList& list = LISTINGS[static_cast<u32>(engine.listing)];
		const bool names = engine.listing == Listing::Names;
		const u32 files = std::min(m.Read(engine.file_count), FILES_MOST);
		for (u32 i = 0; i < files; i++)
		{
			const u32 entry = engine.files + i * list.size;
			if (!m.Text(entry, file))
				continue;
			u32 start = m.Object(entry + list.start);
			if (!start || (list.flags && m.Read(entry + list.flags) & FILE_SINGLE))
				return 0;
			if (names)
				start = (start + 0xff) & ~0xffu;
			// The parts are in the order of their names.
			u32 first = 0, end = m.Read<u16>(start);
			while (first < end)
			{
				const u32 middle = (first + end) / 2, at = start + 4 + middle * list.part;
				const int order = Order(part, NameAt(m, names ? at : m.Read(at), PART_NAME));
				if (!order)
					return m.Object(at + list.address);
				if (order < 0)
					end = middle;
				else
					first = middle + 1;
			}
			return 0;
		}
		return 0;
	}

	std::string Text(const Memory& m, const Engine& engine, std::string_view name)
	{
		// The game shifts to the right with the sign.
		const auto mixed = [](u32 sum, int bits) { return sum ^ static_cast<u32>(static_cast<s32>(sum) >> bits); };
		u32 sum = 0;
		for (const char c : name)
		{
			sum += static_cast<u32>(static_cast<s8>(c));
			sum += sum << 10;
			sum = mixed(sum, 6);
		}
		sum += sum << 3;
		sum = mixed(sum, 11);
		std::string text;
		for (u32 i = 0; i < engine.text_count && !name.empty(); i++)
		{
			const u32 at = m.Read(engine.texts + ((sum + i) & (engine.text_count - 1)) * 4);
			if (at < 0x100000 || at >= MEMORY_SIZE)
				break;
			if (!m.Text(at, name))
				continue;
			// The text follows the name, in UTF-16.
			for (u32 c = (at + static_cast<u32>(name.size()) + 2) & ~1u; text.size() < TEXT_MOST; c += 2)
			{
				u16 letter = m.Read<u16>(c);
				if (!letter)
					break;
				// Some texts of both Dark Alliances have their letters counted from the space on, from one of these two numbers.
				for (const u32 space : {0xc000u, 0xf800u})
				{
					if (letter - space < 0x60)
						letter = static_cast<u16>(letter - space + ' ');
				}
				if (letter < 0x100)
					text += static_cast<char>(letter);
				else
					text += letter == 0x2019 ? '\'' : letter == 0x201c || letter == 0x201d ? '"' :
					                                                                         ' ';
			}
			break;
		}
		return text;
	}

	std::string AreaText(const Memory& m, const Engine& engine, std::string_view name)
	{
		// The game looks for them in this way too, down to two letters.
		std::string text;
		for (; name.size() > 1 && text.empty(); name.remove_suffix(1))
			text = Text(m, engine, name);
		return text;
	}

	void Image::Paste(const Image& from, int left, int top, int w, int h, int x, int y)
	{
		for (int row = 0; row < h; row++)
		{
			for (int column = 0; column < w; column++)
			{
				const int fx = left + column, fy = top + row, tx = x + column, ty = y + row;
				if (fx >= 0 && fy >= 0 && fx < from.width && fy < from.height && tx >= 0 && ty >= 0 && tx < width && ty < height)
					pixels[size_t(ty) * width + tx] = from.pixels[size_t(fy) * from.width + fx];
			}
		}
	}

	namespace
	{
		/// The picture has its description at address and its list of transfers at the other one, which is 0 without a picture.
		void CopyPicture(const Memory& m, u32 address, u32 transfers, Buffer& data)
		{
			constexpr u32 TARGET = 0x50, SIZE = 0x52, PACKED = 0, IMAGE = 2, FORMAT_32 = 0, FORMAT_8 = 0x13, FORMAT_4 = 0x14;
			Copied copied{};
			u32 palette = 0;
			std::vector<Bytes> pixels; // a large picture is in several parts
			u32 missing = 0;
			const u32 width = m.Read<u16>(address), height = m.Read<u16>(address + 2);
			u64 at = transfers, target = 0, size = 0;
			for (u32 tag = 0; at && tag < TAGS_MOST && at < m.bytes.size(); tag++)
			{
				const u64 head = m.Read<u64>(static_cast<u32>(at));
				const u32 count = head & 0x7fff, kind = head >> 58 & 3;
				at += 16;
				if (kind == PACKED && count <= TAGS_MOST)
				{
					for (u32 i = 0; i < count; i++)
					{
						const u32 pair = static_cast<u32>(at) + i * 16, number = m.Read(pair + 8);
						if (number == TARGET)
							target = m.Read<u64>(pair);
						else if (number == SIZE)
							size = m.Read<u64>(pair);
					}
				}
				else if (kind == IMAGE)
				{
					// The palette comes first.
					const u32 w = size & 0xfff, h = size >> 32 & 0xfff, format = target >> 56 & 0x3f;
					if (!palette)
					{
						if (format != FORMAT_32 || (w * h != 16 && w * h != 256) || count * 16 < w * h * 4)
							break;
						copied.depth = w * h == 16 ? 4 : 8;
						palette = static_cast<u32>(at);
					}
					else
					{
						if (pixels.empty())
						{
							copied.packed = format == FORMAT_32;
							if (!copied.packed && format != (copied.depth == 4 ? FORMAT_4 : FORMAT_8))
								break;
							copied.sent_width = static_cast<u16>(w);
							copied.sent_height = static_cast<u16>(h);
							missing = copied.bytes = (w * h * (copied.packed ? 32 : copied.depth) + 7) / 8;
						}
						const u32 here = std::min(missing, count * 16);
						if (!here || at + here > m.bytes.size())
							break;
						pixels.push_back(m.bytes.subspan(at, here));
						missing -= here;
						if (!missing)
							break;
					}
				}
				else
					break;
				at += u64(count) * 16;
			}
			const int across = copied.sent_width * (copied.packed ? 2 : 1), down = copied.sent_height * (copied.packed ? 16 / std::max<int>(copied.depth, 4) : 1);
			if (pixels.empty() || missing || !height || across > PICTURE_MOST || down > PICTURE_MOST || static_cast<int>(width) > across)
			{
				copied = {};
			}
			else
			{
				// Some have a line or two less than they say.
				copied.width = static_cast<u16>(width);
				copied.height = static_cast<u16>(std::min<int>(height, PICTURE_MOST));
			}
			const u8* head = reinterpret_cast<const u8*>(&copied);
			data.insert(data.end(), head, head + sizeof(copied));
			if (copied.width)
			{
				const auto add = [&](Bytes part) { data.insert(data.end(), part.begin(), part.end()); };
				add(m.bytes.subspan(palette, PaletteBytes(copied.depth)));
				for (const Bytes part : pixels)
					add(part);
			}
		}
	} // namespace

	void CopyPicture(const Memory& m, u32 address, Buffer& data)
	{
		CopyPicture(m, address, address ? m.Object(address + TRANSFERS) : 0, data);
	}

	Image PictureInFile(Bytes file)
	{
		const Memory m{file};
		Buffer data;
		CopyPicture(m, 0, m.Read(TRANSFERS), data);
		Bytes copy = data;
		return TakePicture(copy);
	}

	Image TakePicture(Bytes& data)
	{
		Copied copied;
		if (data.size() < sizeof(copied))
		{
			data = {};
			return {};
		}
		std::memcpy(&copied, data.data(), sizeof(copied));
		data = data.subspan(sizeof(copied));
		if (!copied.width || data.size() < PaletteBytes(copied.depth) + copied.bytes)
			return {};
		const Bytes palette = data.first(PaletteBytes(copied.depth));
		Bytes pixels = data.subspan(palette.size(), copied.bytes);
		data = data.subspan(palette.size() + copied.bytes);

		Texture texture{"", copied.sent_width, copied.sent_height, copied.depth, Layout::Linear, 0, 0};
		Buffer pages;
		if (copied.packed)
		{
			// Decode wants whole pages of a picture that does not end with one.
			const int across = (copied.sent_width + 63) / 64 * 64, down = (copied.sent_height + 31) / 32 * 32;
			pages.resize(size_t(across) * down * 4);
			for (int y = 0; y < copied.sent_height; y++)
				std::memcpy(pages.data() + size_t(y) * across * 4, pixels.data() + size_t(y) * copied.sent_width * 4, size_t(copied.sent_width) * 4);
			pixels = pages;
			texture.width = across * 2;
			texture.height = down * 16 / copied.depth;
			texture.layout = Layout::Upload32;
		}
		else if (copied.depth == 4 && copied.sent_width & 1)
		{
			// Every second row begins in the middle of a byte, and Decode wants each at the start of one.
			const size_t across = copied.sent_width + 1u;
			pages.resize(across * copied.sent_height / 2);
			for (size_t y = 0, at = 0; y < copied.sent_height; y++)
			{
				for (size_t x = 0; x < copied.sent_width; x++, at++)
					pages[(y * across + x) / 2] |= (pixels[at / 2] >> at % 2 * 4 & 15) << x % 2 * 4;
			}
			pixels = pages;
			texture.width = static_cast<int>(across);
		}
		Image image(copied.width, copied.height);
		const auto keep = [&](const char*, int width, int height, int, const std::vector<u32>& all) {
			Image whole;
			whole.width = width;
			whole.height = std::min<int>(height, copied.packed ? copied.sent_height * 16 / copied.depth : copied.sent_height);
			whole.pixels = all;
			image.Paste(whole, 0, 0, copied.width, copied.height, 0, 0);
			return true;
		};
		return Decode(texture, pixels, palette, keep) ? image : Image{};
	}

	Image Woven(const Image& fields)
	{
		Image image(fields.width, fields.height);
		const int half = fields.height / 2;
		for (int y = 0; y < fields.height; y++)
			image.Paste(fields, 0, y & 1 ? half + y / 2 : y / 2, fields.width, 1, 0, y);
		return image;
	}

	bool GatherPictures(const Memory& m, const Engine& engine, std::span<const FilePicture> wanted, Buffer& data)
	{
		data.clear();
		bool any = false;
		for (const FilePicture& picture : wanted)
		{
			const u32 at = Find(m, engine, picture.file, picture.part);
			CopyPicture(m, at, data);
			any |= at != 0;
		}
		return any;
	}

	bool DrawPictures(Bytes data, std::span<const FilePicture> wanted, const Publish& publish)
	{
		bool all = true;
		for (const FilePicture& picture : wanted)
		{
			const Image image = TakePicture(data);
			if (!image.width)
				all = false;
			else if (const Image whole = picture.fields ? Woven(image) : image; !publish(picture.name, whole.width, whole.height, -1, whole.pixels))
				return false;
		}
		return all;
	}

	namespace
	{
		/// One character of a font: its code, where it is in the picture, how far below the line's top it starts, how far the next
		/// one is from it, and where its exceptions from that begin.
		struct Glyph
		{
			s16 code, left, right, top, bottom, down, advance, pairs;
		};
		constexpr u32 GLYPHS_MOST = 512;
		constexpr int FIRST_LETTER = ' ', LETTERS = 256 - FIRST_LETTER;
	} // namespace

	bool GatherLetters(const Memory& m, u32 font, Buffer& data)
	{
		const u32 glyphs = font ? m.Object(font + 8) : 0, count = m.Read<u16>(font);
		if (!glyphs || !count || count > GLYPHS_MOST || u64(glyphs) + count * sizeof(Glyph) > m.bytes.size())
			return false;
		data.clear();
		CopyPicture(m, m.Object(font + 0x10), data);
		data.insert(data.end(), m.bytes.begin() + glyphs, m.bytes.begin() + glyphs + count * sizeof(Glyph));
		return true;
	}

	bool DrawLetters(Bytes data, const Publish& publish)
	{
		constexpr const char* BUTTONS[] = {
			"circle", "triangle", "square", "cross", "left", "right", "up", "down", "L1", "L2", "R1", "R2"};
		static_assert(std::size(BUTTONS) == SNOW_BUTTON_KINDS);
		constexpr int FIRST_BUTTON = '{';
		const Image font = Woven(TakePicture(data));
		if (!font.width)
			return false;
		std::vector<Glyph> glyphs(data.size() / sizeof(Glyph));
		std::memcpy(glyphs.data(), data.data(), glyphs.size() * sizeof(Glyph));
		Image letters(LETTER_WIDTH * LETTER_COLUMNS, LETTER_HEIGHT * LETTERS / LETTER_COLUMNS);
		for (const Glyph& glyph : glyphs)
		{
			const int width = glyph.right - glyph.left, height = glyph.bottom - glyph.top, cell = glyph.code - FIRST_LETTER;
			if (width <= 0 || width > 64 || height <= 0 || height > 64)
				continue;
			const u32 button = static_cast<u32>(glyph.code - FIRST_BUTTON);
			if (button < std::size(BUTTONS))
			{
				Image picture(width, height);
				picture.Paste(font, glyph.left, glyph.top, width, height, 0, 0);
				if (!publish(BUTTONS[button], picture.width, picture.height, -1, picture.pixels))
					return false;
			}
			else if (cell >= 0 && cell < LETTERS && glyph.down >= 0)
			{
				letters.Paste(font, glyph.left, glyph.top, std::min(width, LETTER_WIDTH), std::min(height, LETTER_HEIGHT - glyph.down),
					cell % LETTER_COLUMNS * LETTER_WIDTH, cell / LETTER_COLUMNS * LETTER_HEIGHT + glyph.down);
			}
		}
		// The letters have a black rim, which would take their colour on the page.
		for (u32& pixel : letters.pixels)
			pixel = (pixel >> 24) * (pixel >> 8 & 255) / 255 << 24 | 0xffffff;
		return publish("letters", letters.width, letters.height, -1, letters.pixels);
	}

	bool DrawLines(Bytes data, const Publish& publish)
	{
		std::vector<Line> lines(data.size() / sizeof(Line));
		std::memcpy(lines.data(), data.data(), lines.size() * sizeof(Line));
		return PublishNumbers(publish, "words", lines);
	}
} // namespace GamePanels::Snowblind

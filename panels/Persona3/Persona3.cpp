// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Persona 3 FES, US disc.

#include "GamePanels/Panel.h"
#include "GamePanels/Persona3Frame.h"

namespace GamePanels
{
	namespace
	{
		constexpr u32 DISPLAY = 0x7ce2f4, RESOURCES = 0x7ce304;
		constexpr u32 COUNT = 0x5a50, FADE = 0x5a5c, DURATION = 0x5a60, STRIDE = 0x1690;

		void ReadName(const Memory& m, Persona3Frame data, u32 row, u32 id)
		{
			// The Answer assigns two of the same slots to different characters.
			if (m.Read(0x7cdfa4))
				id = id == 1 ? 3 : id == 9 ? 0 : id;
			if (id == 1)
				return;
			const u32 name = m.Object(0x5e37d0 + id * 4);
			if (!name)
				return;
			for (u32 i = 0; i < Persona3Frame::LETTERS; i++)
			{
				const u8 c = m.Read<u8>(name + i);
				if (c < 32 || c > 126)
					break;
				data.setLetter(row, i, c);
			}
		}

		bool ReadPersona3(const Memory& m, Frame& f)
		{
			const u32 display = m.Object(DISPLAY);
			if (!display || !(m.Read(display) & 0x80))
				return false;
			const u32 count = m.Read(display + COUNT);
			if (!count || count > Persona3Frame::PARTY)
				return false;
			// Each row fades in over six ticks, starting two ticks after the one below it.
			const u32 duration = (count - 1) * 2 + 6, fade = m.Read(display + FADE);
			if (m.Read(display + DURATION) != duration || fade <= duration - 6 || fade > duration)
				return false;

			Persona3Frame data{f};
			data.setMembers(count);
			data.setSelected(-1);
			u32 seen = 0;
			for (u32 i = 0; i < count; i++)
			{
				const u32 row = display + i * STRIDE;
				const u32 id = m.Read<u16>(row + 0x14);
				if (!id || id > 10 || (seen & (1u << id)) || (i == 0 && id != 1))
					return false;
				seen |= 1u << id;

				// The face, the battle readout and the underlying character must agree.
				const u32 flags = m.Read(row + 0x30);
				const u32 character = id == 1 ? 0x836224 : 0x834014 + (id - 2) * 0x364;
				if (!(flags & 1) || m.Read<u16>(row + 0x34) != id || m.Read<u16>(character + 2) != id)
					return false;
				const u32 hp = m.Read(row + 0x20), sp = m.Read(row + 0x24);
				const u32 max_hp = m.Read(row + 0x868), max_sp = m.Read(row + 0x870);
				if (!max_hp || max_hp > 999 || hp > max_hp || !max_sp || max_sp > 999 || sp > max_sp ||
					hp != m.Read<u16>(character + 8) || sp != m.Read<u16>(character + 10))
					return false;

				data.setLineup(data.lineup() | (id << (i * 4)));
				data.setHealth(i, hp);
				data.setMaxHealth(i, max_hp);
				data.setSpirit(i, sp);
				data.setMaxSpirit(i, max_sp);
				ReadName(m, data, i, id);
				if (flags & 0x10)
					data.setSelected(i);
			}
			return true;
		}

		// Sprite zero in each portrait set is the face. The second image is its outline.
		bool FirstTexture(const Memory& m, u32 sprites, Texture& texture)
		{
			if (!sprites)
				return false;
			const u32 table = m.Object(sprites + 8);
			const u32 sheet = table ? m.Object(table) : 0;
			if (!sheet || m.Object(sheet) != sheet || m.Read<s32>(sheet + 12) != texture.width ||
				m.Read<s32>(sheet + 16) != texture.height || m.Read<s32>(sheet + 20) != texture.depth)
				return false;
			const u32 pixels = m.Object(sheet + 4), palette = m.Object(sheet + 8);
			if (!pixels || !palette)
				return false;
			texture.pixels = pixels;
			texture.palette = palette;
			return true;
		}

		template <u32 row>
		bool Portrait(Bytes bytes, Texture& texture)
		{
			const Memory m{bytes};
			const u32 display = m.Object(DISPLAY), assets = m.Object(RESOURCES);
			if (!display || !assets || row >= m.Read(display + COUNT))
				return false;
			const u32 id = m.Read<u16>(display + STRIDE * row + 0x14);
			if (id == 1)
				return FirstTexture(m, m.Object(assets + 0x24), texture);
			const u32 count = m.Read(assets + 0x44);
			if (count >= Persona3Frame::PARTY)
				return false;
			for (u32 i = 0; i < count; i++)
			{
				if (m.Read(assets + 0x48 + 4 * i) == id)
					return FirstTexture(m, m.Object(assets + 0x38 + 4 * i), texture);
			}
			return false;
		}

		bool Digits(Bytes bytes, Texture& texture)
		{
			const Memory m{bytes};
			const u32 assets = m.Object(RESOURCES);
			return assets && FirstTexture(m, m.Object(assets + 0x1c), texture);
		}

		constexpr Texture TEXTURES[] = {
			{"digits", 128, 64, 4, Layout::Upload, 0, 0, 0x11d19b25, 0, 0, Digits},
			{"face0", 128, 128, 8, Layout::Upload, 0, 0, 0, 0, 0, Portrait<0>},
			{"face1", 128, 128, 8, Layout::Upload, 0, 0, 0, 0, 0, Portrait<1>},
			{"face2", 128, 128, 8, Layout::Upload, 0, 0, 0, 0, 0, Portrait<2>},
			{"face3", 128, 128, 8, Layout::Upload, 0, 0, 0, 0, 0, Portrait<3>},
		};
	} // namespace

	constexpr Panel Persona3Panel = {.read = ReadPersona3, .memory = TEXTURES};
} // namespace GamePanels

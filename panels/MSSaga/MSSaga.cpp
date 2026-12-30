// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// MS Saga: A New Dawn, US disc.

#include "GamePanels/MSSagaFrame.h"
#include "GamePanels/Panel.h"

#include <iterator>

namespace GamePanels
{
	namespace
	{
		// Names can be changed. The game leaves the previous spelling after the zero.
		bool Name(const Memory& m, u32 at, u32 size, s32* words)
		{
			for (u32 j = 0; j < size; j++)
			{
				const u8 c = m.Read<u8>(at + j);
				if (!c)
					return j != 0;
				if (c < 32 || c > 126)
					return false;
				reinterpret_cast<char*>(words)[j] = static_cast<char>(c);
			}
			return true;
		}

		bool ReadMSSaga(const Memory& m, Frame& f)
		{
			MSSagaFrame data{f};
			const s32 credit = m.Read<s32>(0x1fdd000);
			if (credit < 0)
				return false;
			data.setCredit(credit);

			// Switch exchanges two indices. Each record names the pilot whose suit is in use.
			u32 slots = 0, pilots = 0;
			for (u32 i = 0; i < MSSagaFrame::PARTY; i++)
			{
				const u32 slot = m.Read<u8>(0x1fddb89 + i);
				if (slot == 0xff)
					break;
				if (slot >= MSSagaFrame::PARTY || (slots & (1u << slot)))
					return false;
				slots |= 1u << slot;
				const u32 member = 0x1fddb90 + slot * 12;
				const u32 who = m.Read<u8>(member);
				if (who >= 11 || (pilots & (1u << who)))
					return false;
				pilots |= 1u << who;
				const u32 pilot = 0x1fde880 + who * 120, suit = 0x1fdeda8 + who * 124;
				const u32 level = m.Read<u8>(pilot + 14);
				const u32 hp = m.Read(member + 4), max_hp = m.Read<u16>(suit + 22);
				const u32 tp = m.Read<u16>(member + 2), max_tp = m.Read<u16>(pilot + 20);
				if (!level || level > 99 || !max_hp || hp > max_hp || !max_tp || tp > max_tp)
					return false;
				if (!Name(m, pilot, 12, data.pilot(i)) || !Name(m, suit, 18, data.suit(i)))
					return false;
				data.setHealth(i, hp);
				data.setHealthMax(i, max_hp);
				data.setTechnique(i, tp);
				data.setTechniqueMax(i, max_tp);
				data.setLevel(i, level);
				// Suit EN in the formation menu, including the value after a swap.
				data.setEnergy(i, m.Read<u8>(suit + 21));
				data.setPortrait(i, slot);
				data.setLineup(data.lineup() | ((who + 1) << (slot * 4)));
				data.setMembers(i + 1);
			}
			return data.members() > 0;
		}

		template <u32 entry>
		bool Raster(Bytes bytes, Texture& t)
		{
			const Memory m{bytes};
			const u32 raster = m.Object(entry);
			if (!raster || m.Object(raster) != raster || m.Read<u16>(entry - 4) != t.width ||
				m.Read<u16>(entry - 2) != t.height ||
				m.Read<s32>(raster + 12) != t.width ||
				m.Read<s32>(raster + 16) != t.height || m.Read<s32>(raster + 20) != t.depth)
				return false;
			const u32 pixels = m.Object(raster + 4), palette = m.Object(raster + 8);
			if (!pixels || !palette)
				return false;
			t.pixels = pixels;
			t.palette = palette;
			return true;
		}

		// The party menu keeps one raster per slot. Only use a portrait we can match
		// to its pilot, even if the game is still replacing the previous set.
		template <u32 slot>
		bool Portrait(Bytes bytes, Texture& t)
		{
			const Memory m{bytes};
			constexpr u32 checksums[] = {
				0x197460be, 0xc91ca6ba, 0xc009b655, 0x866ca4f7, 0, 0, 0, 0x5e597b7b, 0, 0x7a4bc77c, 0,
			};
			const u32 who = m.Read<u8>(0x1fddb90 + slot * 12);
			if (who >= std::size(checksums) || !checksums[who])
				return false;
			t.pixel_crc = checksums[who];
			return Raster<0x730fe4 + slot * 20>(bytes, t);
		}

		constexpr Texture MENU[] = {
			{"face0", 64, 64, 8, Layout::Upload, 0, 0, 0, 0, 0, Portrait<0>},
			{"face1", 64, 64, 8, Layout::Upload, 0, 0, 0, 0, 0, Portrait<1>},
			{"face2", 64, 64, 8, Layout::Upload, 0, 0, 0, 0, 0, Portrait<2>},
			{"face3", 64, 64, 8, Layout::Upload, 0, 0, 0, 0, 0, Portrait<3>},
			{"face4", 64, 64, 8, Layout::Upload, 0, 0, 0, 0, 0, Portrait<4>},
			{"face5", 64, 64, 8, Layout::Upload, 0, 0, 0, 0, 0, Portrait<5>},
			{"pilot", 256, 256, 4, Layout::Upload, 0, 0, 0x38869d6f, 0, 0, Raster<0x730a08>},
			{"suit", 256, 256, 4, Layout::Upload, 0, 0, 0xc3d00ac3, 0, 0, Raster<0x730b34>},
			{"digits", 64, 64, 4, Layout::Upload, 0, 0, 0x86b1e89f, 0, 0, Raster<0x7314a8>},
			{"plate", 256, 128, 4, Layout::Upload, 0, 0, 0x8ee665cf, 0, 0, Raster<0x7314bc>},
			{"wall", 512, 512, 4, Layout::Upload, 0, 0, 0xbb87251f, 0, 0, Raster<0x73155c>},
			{"level", 32, 32, 4, Layout::Upload, 0, 0, 0xc9263251, 0, 0, Raster<0x73150c>},
		};
	} // namespace

	constexpr Panel MSSagaPanel = {.read = ReadMSSaga, .memory = MENU};
} // namespace GamePanels

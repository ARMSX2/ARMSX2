// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "GamePanels/FinalFantasyXIIFrame.h"
#include "GamePanels/Panel.h"

#include <algorithm>

namespace GamePanels
{
	namespace
	{
		constexpr u32 WINDOW = 0x5761ca, PARTY = 0x57d5b0;
		constexpr u32 FIRST = PARTY + 0x1c, STEP = 0xb0;
		constexpr u32 GUEST = 2, HIDDEN = 0x40, GAMBIT = 0x80, ACTION = 0x2000;

		// The field display keeps its last party during a cutscene or in the menu.
		// Wait for its visible rows and the leader pointer to agree again.
		bool ReadParty(const Memory& m, Frame& f)
		{
			const u32 count = m.Read<u16>(PARTY + 4), regular = m.Read<u16>(PARTY + 6);
			const u32 leader = m.Read<u16>(PARTY + 0x14);
			if (m.Read<u16>(WINDOW) || !(m.Read(PARTY) & 1) || !regular || regular > 3 ||
				count < regular || count > regular + 1 || count != m.Read(PARTY + 8) ||
				leader >= count || m.Object(PARTY + 0x18) != FIRST + leader * STEP)
				return false;

			FinalFantasyXIIFrame data{f};
			data.setMembers(count);
			data.setLeader(leader);
			u32 seen = 0;
			for (u32 i = 0; i < count; i++)
			{
				const u32 row = FIRST + i * STEP;
				const u32 flags = m.Read(row), handle = m.Read(row + 4), actor = m.Read<u16>(row + 0x58);
				const bool guest = flags & GUEST;
				if (!handle || (flags & HIDDEN) || guest != (i >= regular) || actor > 15 ||
					(!guest && actor > 6) || (seen & (1u << actor)))
					return false;
				if (i == leader && (handle != m.Read(PARTY + 12) || actor != m.Read(PARTY + 16)))
					return false;
				seen |= 1u << actor;

				const u32 hp = m.Read(row + 0x18), capacity = m.Read(row + 0x20);
				const u32 mp = m.Read(row + 0x24), max_mp = m.Read(row + 0x28);
				if (!capacity || capacity > 99999 || hp > capacity || max_mp > 9999 || mp > max_mp)
					return false;
				data.setActor(i, actor);
				data.setGuest(i, guest);
				data.setGambit(i, flags & GAMBIT);
				data.setHp(i, hp);
				data.setCapacity(i, capacity);
				data.setMp(i, mp);
				if (guest)
					data.setScene(actor + 1);

				// A completed action can leave its name up after its timer is gone.
				const u32 ticks = m.Read(row + 0x34), duration = m.Read(row + 0x38);
				const bool timed = (flags & ACTION) && m.Read<u16>(row + 0x54) < 0x21f && duration;
				data.setCharge(i, timed ? static_cast<s32>(std::min(ticks, duration) * 1000ull / duration) : -1);
			}
			return true;
		}

		// The last of these four faces changes with the guest. The game
		// supplies a separate palette for it, next to the regular one.
		bool Portraits(Bytes bytes, Texture&)
		{
			const Memory m{bytes};
			const u32 file = m.Object(0x57c1cc);
			return file && m.Text(0x57c1b8, "partytop_8_c") && m.Read(file) == 0x324d4954 &&
				m.Read<u16>(file + 0x1c) == 0x320 && m.Read(file + 0x24) == 0x01000100 &&
				m.Object(0x57c1c8) == file + 0x10330;
		}

		constexpr Texture IMAGES[] = {
			{"faces", 256, 48, 8, Layout::Linear, {0x57c1cc, 0x330}, {0x57c1c8, 0}, 0xa17b24b7, 0xd9f1e58f},
			{"others", 256, 48, 8, Layout::Linear, {0x57c1cc, 0x3330}, {0x57c1c8, 0}, 0, 0, 0, Portraits},
			{"guest", 256, 48, 8, Layout::Linear, {0x57c1cc, 0x3330}, {0x57c1c8, 0x400}, 0x4509deb2, 0xf5bd63d1},
			{"digits", 256, 28, 4, Layout::Linear, {0x57c19c, 0x2720}, {0x57c19c, 0x8620}, 0x5005b289, 0x6e45ca1e},
		};
	} // namespace

	constexpr Panel FinalFantasyXIIPanel = {.read = ReadParty, .memory = IMAGES};
} // namespace GamePanels

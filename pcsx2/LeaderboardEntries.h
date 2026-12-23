// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"

#include "rc_client.h"

#include <span>

namespace Achievements
{
	/// The entry of a leaderboard's full list to ask the server for next, counted from 1, or 0 when the list
	/// is complete. `blocks` are the answers so far, in order. The server may send fewer entries than it was
	/// asked for, so a short answer does not end the list. The count in the last answer does, and so does an
	/// answer without entries, because the server can count one that it does not send.
	inline u32 NextLeaderboardEntry(std::span<rc_client_leaderboard_entry_list_t* const> blocks)
	{
		u32 received = 0;
		for (const rc_client_leaderboard_entry_list_t* block : blocks)
			received += block->num_entries;
		if (!blocks.empty() && (blocks.back()->num_entries == 0 || received >= blocks.back()->total_entries))
			return 0;
		return received + 1;
	}
} // namespace Achievements

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"

#include "rc_client.h"

#include <span>

namespace Achievements
{
	/// The entry of a leaderboard's full list to ask the server for next, counted from 1. `blocks` are the
	/// answers so far, in order.
	inline u32 NextLeaderboardEntry(std::span<rc_client_leaderboard_entry_list_t* const> blocks)
	{
		u32 received = 0;
		for (const rc_client_leaderboard_entry_list_t* block : blocks)
			received += block->num_entries;
		return received + 1;
	}
} // namespace Achievements

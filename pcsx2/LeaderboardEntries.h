// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"

#include "rc_client.h"

#include <cstdint>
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

	/// The request whose answer the leaderboard page waits for, if any. rcheevos has only a few slots for requests that
	/// can be aborted. With none free it still sends the request but returns no handle for it, so its handles do not
	/// tell whether an answer is on its way, nor do they stop every answer the page no longer wants.
	class LeaderboardRequest
	{
	public:
		bool IsPending() const { return m_pending != 0; }

		/// Starts to wait for a new request instead of any other. The result goes to rcheevos as the callback's userdata.
		void* Begin()
		{
			m_pending = ++m_last;
			return reinterpret_cast<void*>(m_pending);
		}

		void Forget() { m_pending = 0; }

		/// Called with the userdata of each answer. False for one that the page does not wait for.
		bool End(const void* userdata)
		{
			if (m_pending == 0 || reinterpret_cast<uintptr_t>(userdata) != m_pending)
				return false;
			m_pending = 0;
			return true;
		}

	private:
		uintptr_t m_last = 0;
		uintptr_t m_pending = 0;
	};
} // namespace Achievements

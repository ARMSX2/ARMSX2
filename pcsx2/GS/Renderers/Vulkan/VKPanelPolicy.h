// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GS/PanelRequest.h"

namespace PanelSync
{
	// Graphics thread only. Remember whether we changed the chain separately from
	// its actual image count. Drivers may return more images than requested.
	struct PanelQueue
	{
		static constexpr unsigned Images = 5;
		bool changed = false;
		bool failed = false;

		static bool Matches(bool strict_fifo, unsigned images)
		{
			return strict_fifo && images >= Images;
		}

		template <typename MatchesChain, typename Rebuild>
		bool Update(PanelRequest& request, bool recovering, bool eligible, unsigned maximum,
			MatchesChain matches, Rebuild rebuild)
		{
			const auto ticket = request.Read();
			const bool wanted = PanelRequest::Wanted(ticket);
			if (wanted && !recovering && eligible && !failed && (!maximum || maximum >= Images))
			{
				bool valid = matches();
				if (!valid && !PanelRequest::Ready(ticket) && request.Read() == ticket)
				{
					changed = true;
					valid = rebuild(true) && matches();
					failed = !valid;
				}
				if (valid && (PanelRequest::Ready(ticket) || request.Confirm(ticket)))
					return true;
			}

			if (wanted && request.Read() == ticket)
				request.Invalidate();
			if (recovering || !changed)
				return true;

			changed = false;
			return rebuild(false);
		}
	};

	inline void InvalidatePresentation()
	{
#ifdef __ANDROID__
		request.Invalidate();
#endif
	}
} // namespace PanelSync

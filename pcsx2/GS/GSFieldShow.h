// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Defs.h"

#include "GS/GSRegs.h"
#include "GS/GSVector.h"

#include <algorithm>
#include <cstdlib>

/// Decides when a field is merged and presented. GS front thread, in command order.
///
/// The vsync packet carries the display registers of the coming scanout. A game that swaps buffers by register has drawn
/// the picture by then, so its field is shown at the packet. A game that shows one fixed buffer copies the picture into
/// it after the packet, so its field waits until the copy covers the buffer and the GIF packet that holds it has ended,
/// or until the next packet when no copy comes.
class GSFieldShow
{
public:
	/// GS memory pages, both ends included. `last` is not wrapped, so it may lie past the end of memory.
	struct Pages
	{
		int first;
		int last;
	};

	struct Field
	{
		u32 field;
		/// The shown buffer is another one, or was drawn to, since the last show.
		bool new_picture;
		/// A display register has another value than in the field before.
		bool registers_changed;
	};

	/// Whether a draw puts colour, not only alpha, into a buffer shown as display_psm.
	static constexpr bool WritesShownColour(u32 fbmsk, u32 psm, u32 display_psm)
	{
		if (Is16Bit(display_psm))
			return (~fbmsk & 0x00F8F8F8) != 0;
		// Half of a 32 bit pixel is red and green, or blue and alpha: the upper byte by itself is how alpha is reached.
		if (Is16Bit(psm))
			return (~fbmsk & 0x000038F8) != 0;
		return (~fbmsk & 0x00FFFFFF) != 0;
	}

	void Reset() { *this = {}; }

	/// A vsync packet. The field before it has been shown. Returns true when the new field is to be shown now, which
	/// is always when may_wait is false.
	bool OnPacket(u32 field, const Pages* shown, u32 count, bool registers_changed, bool may_wait)
	{
		const bool swapped = !IsSameBuffer(shown, count);

		// Drawing that went on after a complete copy: the picture is not finished when the copy is. Two whole copies in a
		// field are something else, a late frame and the next one, and do not come in one field after another.
		if (m_drawn_after_copy && (!m_complete || m_drew_on_before))
			m_late_drawing = true;
		else if (m_complete && m_followed)
			m_late_drawing = false; // the game went on drawing elsewhere and drew nothing over this copy
		if (m_complete || m_drawn_after_copy)
			m_drew_on_before = m_drawn_after_copy;

		if (m_touched)
			m_waits = true;
		else if (swapped)
			m_waits = m_late_drawing = false;

		std::copy_n(shown, count, m_shown);
		m_count = count;
		m_drawn = {};
		m_touched = m_complete = m_drawn_after_copy = m_copy_ended = m_followed = false;
		m_field.field = field;
		m_field.new_picture |= swapped;
		m_field.registers_changed = registers_changed;
		m_due = true;
		m_may_wait = may_wait;
		return !may_wait || !m_waits || count == 0;
	}

	/// The field has not been shown.
	bool IsWaiting() const { return m_due; }

	/// The field has not been shown, or was drawn to after its show.
	bool IsDue() const { return m_due || (m_may_wait && m_touched_since_show); }

	/// A GIF packet has ended, or nothing more is queued. Returns true when the field is to be shown: its copy is complete.
	/// The end of the copy's packet is a point in the game's own timing, where a draw that follows may come any time later.
	bool OnPacketEnd()
	{
		m_copy_ended |= m_complete;
		return m_due && m_complete && !m_late_drawing;
	}

	/// A draw. Returns true when the field is to be shown before it: the copy is complete and the draw goes elsewhere.
	/// What is drawn into the shown buffer after the copy's packet ended is drawn over the copy.
	/// A copy has a texture; a flat fill is only a change to the picture. `again` is for a draw that was reported before,
	/// while it was still being put together.
	bool OnDraw(const Pages& pages, bool colour, bool textured, bool again)
	{
		if (!IsShown(pages))
		{
			m_followed |= m_complete;
			return OnPacketEnd();
		}
		if (!colour)
			return false;

		if (m_copy_ended && !again)
		{
			m_copy_ended = m_complete = false;
			m_drawn_after_copy = true;
			m_drawn = {};
		}
		if (textured)
		{
			m_drawn = m_drawn.last < 0 ? pages : Pages{std::min(m_drawn.first, pages.first), std::max(m_drawn.last, pages.last)};
			m_complete = std::all_of(m_shown, m_shown + m_count,
				[this](const Pages& s) { return m_drawn.first <= s.first && m_drawn.last >= s.last; });
		}
		Touch();
		return false;
	}

	/// A transfer into GS memory. Transfers are never taken for a whole picture: they come in blocks, in any order.
	void OnTransfer(const Pages& pages)
	{
		if (IsShown(pages))
			Touch();
	}

	/// The game swapped buffers and the field's packet did not have the new one. The field was shown; what is drawn from
	/// here on says nothing about a copy.
	void OnLateSwap()
	{
		m_count = 0;
		m_touched = m_touched_since_show = m_field.new_picture = false;
	}

	/// The field, to be shown. It is not due any more.
	Field Take()
	{
		const Field field = m_field;
		m_field.new_picture = false;
		m_due = m_touched_since_show = false;
		m_copy_ended |= m_complete;
		return field;
	}

	/// Some of the pages are on show.
	bool IsShown(const Pages& p) const
	{
		const auto meets = [&p](const Pages& s, int wrap) { return p.first + wrap <= s.last && p.last + wrap >= s.first; };
		return std::any_of(m_shown, m_shown + m_count,
			[&meets](const Pages& s) { return meets(s, 0) || meets(s, MEMORY_PAGES) || meets(s, -MEMORY_PAGES); });
	}

private:
	static constexpr int MEMORY_PAGES = 512;

	static constexpr bool Is16Bit(u32 psm) { return (psm & 0xF) == PSMCT16 || (psm & 0xF) == PSMCT16S; }

	/// Another line or column offset into the same buffer is not a swap.
	bool IsSameBuffer(const Pages* shown, u32 count) const
	{
		if (count == 0)
			return m_count == 0;
		return std::all_of(shown, shown + count, [this](const Pages& now) {
			return std::any_of(m_shown, m_shown + m_count,
				[&now](const Pages& s) { return std::abs(now.first - s.first) * 2 <= now.last - now.first; });
		});
	}

	void Touch() { m_touched = m_touched_since_show = m_field.new_picture = true; }

	Pages m_shown[2] = {};
	u32 m_count = 0;
	Field m_field = {};

	/// The game draws its pictures into the buffer on show.
	bool m_waits = false;
	bool m_due = false;
	bool m_may_wait = false;

	/// This field: what its textured draws covered, and whether that is the whole shown buffer.
	Pages m_drawn = {0, -1};
	bool m_touched = false;
	bool m_touched_since_show = false;
	bool m_complete = false;
	bool m_copy_ended = false;
	bool m_drawn_after_copy = false;
	/// After the complete copy the game drew elsewhere.
	bool m_followed = false;
	/// The last field with a copy was drawn to after it.
	bool m_drew_on_before = false;
	/// The game draws over its copies: a complete one is not taken for the finished picture, until a field shows that it
	/// stopped or the game swaps.
	bool m_late_drawing = false;
};

// The one the GS runs by, in GS.cpp. MTGS thread.

/// A draw into `r` of FRAME, or a transfer into `r` of BITBLTBUF's destination, is about to run. The draw's field may be
/// shown before it returns.
void GSNoteDraw(const GIFRegFRAME& FRAME, const GSVector4i& r, bool textured, u32 display_psm);
void GSNoteTransfer(const GIFRegBITBLTBUF& BITBLTBUF, const GSVector4i& r);
/// The display registers and CSR of the vsync packet before the last one. A game that swaps buffers draws into the one
/// that was on show then, which is what the draw-time tests of "the display buffer" look for.
const GSPrivRegSet& GSGetRegistersBefore();
/// The registers a GS dump records at a vsync: those of the field that ends there, as GSGetRegistersBefore().
GSPrivRegSet GSGetDumpRegisters();

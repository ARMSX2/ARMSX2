// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Defs.h"

#include "GS/GSRegs.h"
#include "GS/GSVector.h"

#include <algorithm>
#include <cstdlib>
#include <utility>
#include <vector>

/// Decides when a field is merged and presented. GS front thread, in command order.
///
/// The vsync packet carries the display registers of the coming scanout. A game that swaps buffers by register has drawn
/// the picture by then, so its field is shown at the packet. A game that shows one fixed buffer copies the picture into
/// it after the packet, so its field waits until the copy covers the buffer and the GIF packet that holds it has ended,
/// or until the next packet when no copy comes.
///
/// A packet that the game's data sent inside the vblank is provisional: the vblank handler can still write display
/// registers, and they are this field's. A provisional packet waits for OnRegisters() and the registers the field has when
/// the vblank ends only when the handler changed a display register after its packet in one of the last eight fields. Such
/// a field is not shown before then even when the packet puts another buffer on show, whose other registers may still
/// come, or when its copy is complete: judged against buffers the handler may still change, a copy is no evidence. Any
/// other provisional field is shown as a packet sent before the vblank would be. What is drawn while a field is
/// provisional is noted: if the registers changed after the packet, it is judged again against them, and a field that was
/// shown already is shown again, as a new picture only where its buffers are not those it was shown with or were drawn to
/// after that show. The vblank end also brings the field's FIELD, which a swap after the packet can change.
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
	/// is always when may_wait is false, unless the packet is provisional and waits for its vblank end.
	bool OnPacket(u32 field, const Pages* shown, u32 count, bool registers_changed, bool may_wait, bool provisional = false)
	{
		// Drawing that went on after a complete copy: the picture is not finished when the copy is. Two whole copies in a
		// field are something else, a late frame and the next one, and do not come in one field after another.
		if (m_drawn_after_copy && (!m_complete || m_drew_on_before))
			m_late_drawing = true;
		else if (m_complete && m_followed)
			m_late_drawing = false; // the game went on drawing elsewhere and drew nothing over this copy
		if (m_complete || m_drawn_after_copy)
			m_drew_on_before = m_drawn_after_copy;

		// What the field starts from, kept so that OnRegisters() can start it again.
		m_start = {m_touched, m_touched_since_show, m_waits, m_late_drawing, m_field.new_picture, m_count};
		std::copy_n(m_shown, m_count, m_start.shown);

		m_field.field = field;
		m_due = true;
		m_may_wait = may_wait;
		m_provisional = provisional;
		m_shown_early = false;
		m_notes.clear();
		Start(shown, count, registers_changed);
		m_fields_since_amended = std::min(m_fields_since_amended + 1, AMEND_MEMORY);
		m_holds = provisional && m_fields_since_amended < AMEND_MEMORY;
		return (!may_wait || !m_waits || count == 0) && !m_holds;
	}

	/// The vblank of a provisional field has ended. `amended`: its display registers changed after the packet, to these;
	/// what was drawn since is judged again against them. Returns true when the field is to be shown now: it waited for
	/// this, or it was shown with the registers of the packet and is shown again.
	bool OnRegisters(u32 field, const Pages* shown, u32 count, bool registers_changed, bool amended, u32 display_psm)
	{
		if (!m_provisional)
			return false;
		m_provisional = m_holds = false;
		m_field.field = field;
		if (amended)
			m_fields_since_amended = 0;
		if (!amended)
		{
			m_notes.clear();
			return m_due && (!m_may_wait || !m_waits || m_count == 0 || (m_complete && m_copy_ended && !m_late_drawing));
		}

		Start(shown, count, registers_changed);
		// Shown already: it is new against that show, and what was drawn before it was in it.
		const size_t shown_notes = m_shown_early ? m_early_notes : 0;
		if (m_shown_early)
			m_field.new_picture = !IsSameBuffer(m_early_shown, m_early_count, shown, count);
		bool show = false;
		for (size_t i = 0; i < m_notes.size(); i++)
		{
			const Note& note = m_notes[i];
			const bool new_picture = m_field.new_picture;
			switch (note.kind)
			{
				case Note::Draw:
					show |= OnDraw(note.pages, WritesShownColour(note.fbmsk, note.psm, display_psm), note.textured, note.again);
					break;
				case Note::Transfer:
					OnTransfer(note.pages);
					break;
				case Note::PacketEnd:
					show |= EndOfPacket();
					break;
			}
			if (i < shown_notes)
				m_field.new_picture = new_picture;
		}
		m_notes.clear();
		if (std::exchange(m_shown_early, false))
		{
			m_due = true;
			return true;
		}
		return m_due && (show || !m_may_wait || !m_waits || m_count == 0);
	}

	/// The packet was provisional and its vblank has not ended.
	bool IsProvisional() const { return m_provisional; }

	/// The field is not shown before its copy is complete, as far as the buffers on show so far tell.
	bool WaitsForCopy() const { return m_may_wait && m_waits && m_count != 0; }

	/// The field has not been shown.
	bool IsWaiting() const { return m_due; }

	/// The field has not been shown, or was drawn to after its show.
	bool IsDue() const { return m_due || (m_may_wait && m_touched_since_show); }

	/// A GIF packet has ended, or nothing more is queued. Returns true when the field is to be shown: its copy is complete.
	/// The end of the copy's packet is a point in the game's own timing, where a draw that follows may come any time later.
	bool OnPacketEnd()
	{
		if (m_provisional)
			m_notes.push_back({Note::PacketEnd});
		const bool show = EndOfPacket();
		return show && !m_holds;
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
			return EndOfPacket();
		}
		if (!colour)
			return false;

		if (m_copy_ended && !again)
		{
			m_copy_ended = m_complete = false;
			m_drawn_after_copy = true;
			m_drawn = NOTHING_DRAWN;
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

	/// A draw of FRAME's format and mask into a buffer shown as display_psm, as OnDraw(). A provisional field notes it too.
	bool OnDrawOf(const Pages& pages, u32 fbmsk, u32 psm, u32 display_psm, bool textured, bool again)
	{
		if (m_provisional)
			m_notes.push_back({Note::Draw, pages, fbmsk, psm, textured, again});
		const bool show = OnDraw(pages, WritesShownColour(fbmsk, psm, display_psm), textured, again);
		return show && !m_holds;
	}

	/// A transfer into GS memory. Transfers are never taken for a whole picture: they come in blocks, in any order.
	void OnTransfer(const Pages& pages)
	{
		if (m_provisional)
			m_notes.push_back({Note::Transfer, pages});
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
		if (m_provisional)
		{
			m_shown_early = true;
			std::copy_n(m_shown, m_count, m_early_shown);
			m_early_count = m_count;
			m_early_notes = m_notes.size();
		}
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
	/// No page drawn yet: any draw replaces it rather than extending it.
	static constexpr Pages NOTHING_DRAWN = {0, -1};

	static constexpr bool Is16Bit(u32 psm) { return (psm & 0xF) == PSMCT16 || (psm & 0xF) == PSMCT16S; }

	/// Another line or column offset into the same buffer is not a swap.
	static bool IsSameBuffer(const Pages* before, u32 before_count, const Pages* shown, u32 count)
	{
		if (count == 0)
			return before_count == 0;
		return std::all_of(shown, shown + count, [before, before_count](const Pages& now) {
			return std::any_of(before, before + before_count,
				[&now](const Pages& s) { return std::abs(now.first - s.first) * 2 <= now.last - now.first; });
		});
	}

	/// The field's own part of OnPacket(): what depends on the buffers it shows.
	void Start(const Pages* shown, u32 count, bool registers_changed)
	{
		const bool swapped = !IsSameBuffer(m_start.shown, m_start.count, shown, count);
		m_waits = m_start.waits;
		m_late_drawing = m_start.late_drawing;
		m_touched_since_show = m_start.touched_since_show;
		if (m_start.touched)
			m_waits = true;
		else if (swapped)
			m_waits = m_late_drawing = false;

		std::copy_n(shown, count, m_shown);
		m_count = count;
		m_drawn = NOTHING_DRAWN;
		m_touched = m_complete = m_drawn_after_copy = m_copy_ended = m_followed = false;
		m_field.new_picture = m_start.new_picture || swapped;
		m_field.registers_changed = registers_changed;
	}

	void Touch() { m_touched = m_touched_since_show = m_field.new_picture = true; }

	bool EndOfPacket()
	{
		m_copy_ended |= m_complete;
		return m_due && m_complete && !m_late_drawing;
	}

	/// What was drawn or sent while the field was provisional.
	struct Note
	{
		enum Kind : u8
		{
			Draw,
			Transfer,
			PacketEnd,
		};
		Kind kind;
		Pages pages = {};
		u32 fbmsk = 0;
		u32 psm = 0;
		bool textured = false;
		bool again = false;
	};

	/// The state OnPacket() started the field from.
	struct StartState
	{
		bool touched = false;
		bool touched_since_show = false;
		bool waits = false;
		bool late_drawing = false;
		bool new_picture = false;
		u32 count = 0;
		Pages shown[2] = {};
	};

	Pages m_shown[2] = {};
	u32 m_count = 0;
	Field m_field = {};

	/// The game draws its pictures into the buffer on show.
	bool m_waits = false;
	bool m_due = false;
	bool m_may_wait = false;
	bool m_provisional = false;
	/// The provisional field waits for its vblank end.
	bool m_holds = false;
	/// Packets since the vblank handler last changed a display register after its packet, up to AMEND_MEMORY. Every packet
	/// counts, provisional or not.
	static constexpr u32 AMEND_MEMORY = 8;
	u32 m_fields_since_amended = AMEND_MEMORY;
	/// The provisional field was shown before its vblank ended, with these buffers.
	bool m_shown_early = false;
	Pages m_early_shown[2] = {};
	u32 m_early_count = 0;
	/// The notes the early show already showed.
	size_t m_early_notes = 0;
	StartState m_start;
	std::vector<Note> m_notes;

	/// This field: what its textured draws covered, and whether that is the whole shown buffer.
	Pages m_drawn = NOTHING_DRAWN;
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

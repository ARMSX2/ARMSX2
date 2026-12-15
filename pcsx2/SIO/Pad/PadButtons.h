// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// One pad's buttons, between the host that presses them and the guest that reads them.
//
// The host writes when its events arrive: at the EE's vsync on the desktop, at any moment on Android. The guest
// reads the pad about once a vblank of the IOP's clock, and in real time those reads are far apart whenever a
// frame takes long, so a press and its release can both arrive between two of them. A console reads its pad every
// 16.7 ms of real time and sees any tap a hand can make.
//
// So a press waits until a read has shown it:
//  - A button pressed since the last read reads as down, also when it has been let go again.
//  - If the last read showed that button down from an earlier press, the read shows it up, and the next one shows
//    it down. Without the read in between the guest would take the two presses for one.
//  - Any other button reads as it is now. A press the guest has read ends when the host releases it.
// One press a button waits at most: presses with no read between them are one press.

#pragma once

#include "common/Pcsx2Types.h"

#include <atomic>

class PadButtons
{
public:
	// ---- The host's side. Any thread. ----

	void Set(u32 bit, bool down)
	{
		const u64 mask = 1ull << bit;
		Update([mask, down](State& s) {
			if (!down)
			{
				s.down &= ~mask;
			}
			else if (!(s.down & mask))
			{
				s.down |= mask;
				s.unread |= mask;
			}
		});
	}

	bool IsDown(u32 bit) const { return (m_state.load(std::memory_order_acquire).down >> bit) & 1; }
	/// A press of this button waits for a read.
	bool IsUnread(u32 bit) const { return (m_state.load(std::memory_order_acquire).unread >> bit) & 1; }
	/// What the host holds now, active low as the pad sends it.
	u32 HostState() const { return ~static_cast<u32>(m_state.load(std::memory_order_acquire).down); }

	/// Drops the presses no read has shown. What is held stays down.
	void ForgetUnread()
	{
		Update([](State& s) { s.unread = 0; });
	}

	// ---- The guest's side. ----

	/// The guest reads the buttons: what it sees, active low.
	u32 Read()
	{
		return ~static_cast<u32>(Update([](State& s) {
			const u64 again = s.unread & s.shown;
			s.shown = (s.down | s.unread) & ~again;
			s.unread = again;
		}).shown);
	}

private:
	// Sets of buttons, one bit each, active high. In one word, so that a read and the host's event are always one
	// after the other. 21 bits are enough: the DualShock 2 has the most, 18.
	struct State
	{
		u64 down : 21; // the host holds it
		u64 unread : 21; // pressed, and no read has shown that press
		u64 shown : 21; // the last read had it down
		u64 unused : 1;
	};
	static_assert(sizeof(State) == sizeof(u64));
	static_assert(std::atomic<State>::is_always_lock_free);

	template <typename Fn>
	State Update(Fn&& fn)
	{
		State old_state = m_state.load(std::memory_order_relaxed);
		State new_state;
		do
		{
			new_state = old_state;
			fn(new_state);
		} while (!m_state.compare_exchange_weak(old_state, new_state, std::memory_order_acq_rel, std::memory_order_relaxed));
		return new_state;
	}

	std::atomic<State> m_state{State{}};
};

// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "SIO/Pad/PadBase.h"

#include "Common.h"
#include "R3000A.h"

PadBase::PadBase(u8 unifiedSlot, size_t ejectTicks)
{
	this->unifiedSlot = unifiedSlot;
	this->ejectTicks = ejectTicks;
}

PadBase::~PadBase() = default;

void PadBase::SoftReset()
{
	commandBytesReceived = 1;
}

void PadBase::FullReset()
{
	this->isInConfig = false;
	this->currentMode = Pad::Mode::DIGITAL;
}

u32 PadBase::PollButtons()
{
	if (commandBytesReceived == 3)
	{
		// A guest that has not polled for a tenth of a second was not reading the pad (a load, an IOP reboot). A tap
		// made in that time is gone on the console, and must not turn up when the polls start again.
		const u64 now = psxRegs.cycle;
		if (now - lastPollCycle > PSXCLK / 10)
			buttons.ForgetUnread();
		lastPollCycle = now;
		polledButtons = buttons.Read();
	}
	return polledButtons;
}

bool PadBase::Freeze(StateWrapper& sw)
{
	if (!sw.DoMarker("PadBase"))
		return false;

	// Protected PadBase members
	sw.Do(&unifiedSlot);
	sw.Do(&isInConfig);
	sw.Do(&currentMode);
	sw.Do(&currentCommand);
	sw.Do(&commandBytesReceived);
	return !sw.HasError();
}

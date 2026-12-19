// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "CDVD/CDVD.h"
#include "Common.h"
#include "R3000A.h"
#include "IopHw.h"

#include <gtest/gtest.h>

TEST(CdvdSeek, BackwardSeekDiscardsReadAhead)
{
	const auto saved_drive = cdvd;
	const auto saved_regs = psxRegs;
	cdvd = {};
	cdvd.Ready = 0x40; // Drive ready
	cdvd.DiscType = CDVD_TYPE_PS2CD;
	cdvd.Spinning = true;
	cdvd.Speed = 1;
	cdvd.BlockSize = 2048;
	cdvd.CurrentSector = 1;
	cdvd.nextSectorsBuffered = 4;
	psxRegs = {};
	psxRegs.interrupt = 1 << IopEvt_CdvdSectorReady;
	psxRegs.eCycle[IopEvt_CdvdSectorReady] = 1;

	// Standby seeks to sector zero, just before the buffered range.
	cdvdWrite(0x04, 0x02);
	EXPECT_NE(psxRegs.interrupt & (1 << IopEvt_Cdvd), 0);
	EXPECT_EQ(cdvd.nextSectorsBuffered, 0);
	EXPECT_NE(psxRegs.interrupt & (1 << IopEvt_CdvdSectorReady), 0);
	EXPECT_GT(psxRegs.eCycle[IopEvt_CdvdSectorReady], 1);

	psxRegs = saved_regs;
	cdvd = saved_drive;
}

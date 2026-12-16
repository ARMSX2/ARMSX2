// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Common.h"
#include "Gif_Unit.h"
#include "Hw.h"

#include <gtest/gtest.h>

namespace
{
	constexpr u32 Finish = 1u << 1;
	constexpr u32 GsInterrupt = 1u << INTC_GS;

	class GsFinish : public ::testing::Test
	{
		const tGS_CSR saved_csr = CSRreg;
		const tGS_IMR saved_imr = GSIMR;
		const GS_FINISH saved_finish = gifUnit.gsFINISH;
		const u32 saved_stat = psHu32(INTC_STAT);
		const u32 saved_mask = psHu32(INTC_MASK);

	protected:
		void SetUp() override
		{
			CSRreg.Reset();
			GSIMR.reset();
			gifUnit.gsFINISH.Reset();
			psHu32(INTC_STAT) = 0;
			psHu32(INTC_MASK) = 0;
		}

		void TearDown() override
		{
			CSRreg = saved_csr;
			GSIMR = saved_imr;
			gifUnit.gsFINISH = saved_finish;
			psHu32(INTC_STAT) = saved_stat;
			psHu32(INTC_MASK) = saved_mask;
		}

		void ArmFinish()
		{
			alignas(16) u8 packet[16] = {};
			packet[8] = GIF_A_D_REG_FINISH;
			Gif_HandlerAD(packet);
		}
	};

	TEST_F(GsFinish, AcknowledgementBeforeCompletionStillDeliversOnce)
	{
		gsWrite32(GS_IMR, 0);
		ArmFinish();
		gsWrite32(GS_CSR, Finish);
		EXPECT_EQ(gsRead32(GS_CSR) & Finish, 0u);
		EXPECT_EQ(psHu32(INTC_STAT) & GsInterrupt, 0u);

		Gif_FinishIRQ();
		EXPECT_EQ(gsRead32(GS_CSR) & Finish, Finish);
		EXPECT_EQ(psHu32(INTC_STAT) & GsInterrupt, GsInterrupt);

		psHu32(INTC_STAT) = 0;
		Gif_FinishIRQ();
		EXPECT_EQ(psHu32(INTC_STAT) & GsInterrupt, 0u);

		gsWrite32(GS_CSR, Finish);
		EXPECT_FALSE(gifUnit.gsFINISH.gsFINISHFired);
		Gif_FinishIRQ();
		EXPECT_EQ(gsRead32(GS_CSR) & Finish, 0u);
		EXPECT_EQ(psHu32(INTC_STAT) & GsInterrupt, 0u);
	}

	TEST_F(GsFinish, MaskSuppressesInterruptButNotStatus)
	{
		// Acknowledge the previous result while the next FINISH is in flight.
		gsWrite32(GS_IMR, 0);
		ArmFinish();
		Gif_FinishIRQ();
		ASSERT_EQ(gsRead32(GS_CSR) & Finish, Finish);
		psHu32(INTC_STAT) = 0;

		gsWrite32(GS_IMR, Finish << 8);
		ArmFinish();
		gsWrite32(GS_CSR, Finish);
		EXPECT_EQ(gsRead32(GS_CSR) & Finish, 0u);
		Gif_FinishIRQ();
		EXPECT_EQ(gsRead32(GS_CSR) & Finish, Finish);
		EXPECT_EQ(psHu32(INTC_STAT) & GsInterrupt, 0u);
	}
} // namespace

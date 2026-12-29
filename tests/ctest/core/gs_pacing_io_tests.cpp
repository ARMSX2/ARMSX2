// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Common.h"
#include "Config.h"
#include "GS.h"
#include "GSPace.h"
#include "Gif_Unit.h"
#include "IPU/IPU.h"
#include "R5900.h"
#include "VMManager.h"
#include "Vif_Dma.h"
#include "ps2/HwInternal.h"

#include <cstdlib>
#include <gtest/gtest.h>
#ifdef __linux__
#include <unistd.h>
#endif

#if defined(__linux__) && GTEST_HAS_DEATH_TEST && defined(PCSX2_RECOMPILER_TESTS)
namespace
{
	// Run in child processes because the handlers use the machine's event queue.
	void SeedHolds()
	{
		VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f);
		EmuConfig.Speedhacks.DynamicPacing = true;
		GSPace::OnBoot();
		GSPace::SeedHoldsForTest();
	}

	int CheckGifWrite(bool restart)
	{
		SeedHolds();
		constexpr u32 gif_bit = 1u << DMAC_GIF;
		constexpr u32 start = 1u << 8;
		psHu32(DMAC_STAT) = 0;
		gifch.chcr._u32 = start;
		gifch.qwc = 0;
		gif.gspath3done = true;

		// Keep the next transfer queued. Its STR must survive the old completion.
		dmacRegs.ctrl.DMAE = false;
		hwWrite32<0x0a>(D2_CHCR, restart ? start : 0);
		// VIF1 and FINISH remain held.
		if (GSPace::HeldSignalsForTest() != 5 || ((cpuRegs.interrupt | cpuRegs.dmastall) & gif_bit))
			return 1;
		if (bool(gifch.chcr.STR) != restart)
			return 2;
		if (bool(psHu32(DMAC_STAT) & gif_bit) != restart)
			return 3;
		return 0;
	}

	TEST(GsPacingIO, RestartCompletesHeldGifBeforeStartingNewTransfer)
	{
		EXPECT_EXIT(std::_Exit(CheckGifWrite(true)), ::testing::ExitedWithCode(0), "");
	}

	TEST(GsPacingIO, ForceStopCancelsHeldGifWithoutCompletion)
	{
		EXPECT_EXIT(std::_Exit(CheckGifWrite(false)), ::testing::ExitedWithCode(0), "");
	}

	int CheckVifRegisterWrite()
	{
		SeedHolds();
		EmuConfig.Gamefixes.DMABusyHack = true;
		constexpr u32 vif_bit = 1u << DMAC_VIF1;
		psHu32(DMAC_STAT) = 0;
		psHu32(DMAC_ENABLER) = 0;
		dmacRegs.ctrl._u32 = 1;
		vif1ch.chcr._u32 = 0x101;
		vif1ch.qwc = 0;
		vif1.done = true;
		hwWrite32<0x09>(D1_TADR, 0x1000);
		if (GSPace::HeldSignalsForTest() != 6 || ((cpuRegs.interrupt | cpuRegs.dmastall) & vif_bit))
			return 1;
		if (vif1ch.chcr.STR || !(psHu32(DMAC_STAT) & vif_bit))
			return 2;
		return vif1ch.tadr == 0x1000 ? 0 : 3;
	}

	// The DMA busy fix ends a running DMA before the store counts, also one that only waits for the GS.
	TEST(GsPacingIO, DmaBusyFixCompletesHeldVif1BeforeRegisterWrite)
	{
		EXPECT_EXIT(std::_Exit(CheckVifRegisterWrite()), ::testing::ExitedWithCode(0), "");
	}

	int CheckGifRegisterWrite()
	{
		alarm(20); // a store that does not end ends the process
		SeedHolds();
		EmuConfig.Gamefixes.DMABusyHack = true;
		constexpr u32 gif_bit = 1u << DMAC_GIF;
		psHu32(DMAC_STAT) = 0;
		psHu32(DMAC_ENABLER) = 0;
		dmacRegs.ctrl._u32 = 1;
		gifch.chcr._u32 = 0x101;
		gifch.qwc = 0;
		gif.gspath3done = true;
		hwWrite32<0x0a>(D2_TADR, 0x1000);
		if (GSPace::HeldSignalsForTest() != 5 || ((cpuRegs.interrupt | cpuRegs.dmastall) & gif_bit))
			return 1;
		if (gifch.chcr.STR || !(psHu32(DMAC_STAT) & gif_bit))
			return 2;
		return gifch.tadr == 0x1000 ? 0 : 3;
	}

	TEST(GsPacingIO, DmaBusyFixCompletesHeldGifBeforeRegisterWrite)
	{
		EXPECT_EXIT(std::_Exit(CheckGifRegisterWrite()), ::testing::ExitedWithCode(0), "");
	}

	int CheckMovie()
	{
		SeedHolds();
		if (!GSPace::PacingOn() || GSPace::HeldSignalsForTest() != 7)
			return 1;
		FMVstarted = true;
		GSPace::OnVSyncStart(0);
		if (GSPace::PacingOn() || GSPace::HeldSignalsForTest() != 0)
			return 2;
		// The game still has to get the ends that were held.
		constexpr u32 channels = (1u << DMAC_VIF1) | (1u << DMAC_GIF);
		if ((cpuRegs.interrupt & channels) != channels || (cpuRegs.dmastall & channels))
			return 3;
		FMVstarted = false;
		GSPace::OnVSyncStart(0);
		return GSPace::PacingOn() ? 0 : 4;
	}

	// God of War's vblank handler selects a gameplay buffer in movies until the upload of the next picture has ended. An end that is held back
	// to the next vblank leaves that buffer on the screen.
	TEST(GsPacingIO, MoviesAreNotPaced)
	{
		EXPECT_EXIT(std::_Exit(CheckMovie()), ::testing::ExitedWithCode(0), "");
	}

	int CheckRegisterPolls()
	{
		SeedHolds();
		psHu32(INTC_STAT) = 0;
		cpuRegs.cycle = 0x100000010ull;
		auto advances = [](auto read) {
			cpuRegs.lastEventCycle = cpuRegs.cycle - 9;
			cpuRegs.nextEventCycle = cpuRegs.cycle + 100;
			read();
			return cpuRegs.cycle == cpuRegs.nextEventCycle;
		};
		if (advances([] { gsRead32(GS_SIGLBLID); }))
			return 1;
		if (!advances([] { gsRead8(GS_CSR); }) || !advances([] { gsRead16(GS_CSR); }) ||
			!advances([] { gsRead32(GS_CSR); }) || !advances([] { gsRead64(GS_CSR); }))
			return 2;
		if (!advances([] { hwRead32<0x09>(D1_CHCR); }) || !advances([] { hwRead32<0x0a>(D2_CHCR); }))
			return 3;
		cpuRegs.nextEventCycle = cpuRegs.cycle - 1;
		const u64 before = cpuRegs.cycle;
		gsRead32(GS_CSR);
		return cpuRegs.cycle == before ? 0 : 4;
	}

	TEST(GsPacingIO, HeldRegisterPollsAdvanceOnlyToFutureEvents)
	{
		EXPECT_EXIT(std::_Exit(CheckRegisterPolls()), ::testing::ExitedWithCode(0), "");
	}
} // namespace
#endif

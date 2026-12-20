// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "CDVD/CDVD.h"
#include "CDVD/CDVD_internal.h"
#include "DebugTools/Debug.h"
#include "DebugTools/PineEntry.h"
#include "DebugTools/PineTrace.h"
#include "IopGte.h"
#include "IopHw.h"
#include "IopMem.h"
#include "IopThread/IopThreadMode.h"
#include "R3000A.h"
#include "R5900.h"
#include "SIO/Pad/Pad.h"
#include "SIO/Sio.h"
#include "SIO/Sio2.h"
#include "VMManager.h"
#include "common/MemorySettingsInterface.h"
#include "ps2/HwInternal.h"

#include <cstdio>
#include <cstdlib>
#include <gtest/gtest.h>

#if defined(PCSX2_DEVBUILD) && GTEST_HAS_DEATH_TEST
namespace
{
	void IssueRead(u8 command, u8 blocks)
	{
		// Feed the command decoder a ready drive. The no-disc backend always
		// fails the subsequent read, so there is no sector data in this test.
		cdvd = {};
		cdvd.Ready = CDVD_DRIVE_READY;
		cdvd.DiscType = command == N_DVD_READ ? CDVD_TYPE_PS2DVD : CDVD_TYPE_PS2CD;
		cdvd.MaxSector = 10000;
		const u8 params[] = {7, 0, 0, 0, blocks, 0, 0, 0, 1, 3, 0};
		for (u8 param : params)
			cdvdWrite(0x05, param);
		cdvdWrite(0x04, command);
		if (!blocks)
		{
			EXPECT_EQ(cdvd.Error, 0x21);
			EXPECT_FALSE(cdvd.Reading);
			return;
		}
		EXPECT_TRUE(cdvd.Reading);
		EXPECT_EQ(cdvd.ReadErr, -1);
	}

	void Prepare()
	{
		VMManager::Internal::SetStateForTests(VMState::Paused);
		PineDebug::Entry::ConfigureRunner(false);
		EmuConfig.Trace.Enabled = false;
		EmuConfig.CdvdVerboseReads = false;
		EmuConfig.HostFs = EmuConfig.DEV9.EthEnable = EmuConfig.DEV9.HddEnable = false;
		EmuConfig.AutosaveOnShutdown = false;
		EmuConfig.AutosaveIntervalMinutes = 0;
		for (auto& card : EmuConfig.Mcd)
			card.Enabled = false;
		IopThread::s_mode = IopThreadMode::Off;
		cpuRegs.cycle = 100;
		psxRegs.cycle = 17;
		psxRegs.pc = 0x80001000;
	}

	void TraceCommands()
	{
		CDVDsys_ChangeSource(CDVD_SourceType::NoDisc);
		constexpr std::string_view names[]{"iop.disc"};
		ASSERT_TRUE(PineTrace::Begin(names, 8));
		IssueRead(N_CD_READ, 0);
		IssueRead(N_CD_READ, 2);
		IssueRead(N_CD_READ_CDDA, 3);
		IssueRead(N_DVD_READ, 4);
		PineTrace::End();
		const auto events = PineTrace::Events();
		ASSERT_EQ(events.size(), 3u);
		EXPECT_STREQ(events[0].text, "eeCycle=100 CDRead sector=7 blocks=2 size=2048 speed=4x CLV");
		EXPECT_STREQ(events[1].text, "eeCycle=100 CdAudioRead sector=7 blocks=3 size=2352 speed=4x CLV");
		EXPECT_STREQ(events[2].text, "eeCycle=100 DvdRead sector=7 blocks=4 size=2064 speed=4x CLV");
		for (const auto& event : events)
		{
			EXPECT_EQ(event.channel, 35u);
			EXPECT_TRUE(event.cpu_thread && event.has_context && event.iop);
			EXPECT_EQ(event.cycle, 17u);
			EXPECT_EQ(event.pc, 0x80001000u);
		}
		EXPECT_EQ(PineTrace::Counts()[35].seen, 3u);
		EXPECT_FALSE(EmuConfig.CdvdVerboseReads);
	}

	void TraceOnePortAtATime()
	{
		Pad::LoadConfig(MemorySettingsInterface{});
		ConsoleLogging.eeConsole.Enabled = false;
		ConsoleLogging.iopConsole.Enabled = false;
		constexpr struct
		{
			std::string_view name;
			const char* text;
		} cases[] = {
			{"iop.memcards", "card port=0 bytes=2"},
			{"iop.cop2", "CTC2 word=48c20800"},
			{"ee.console", "OK"},
			{"iop.console", "eeCycle=100 OK"},
			{"ee.consoleBytes", "eeCycle=100 lf 4f4b0a"},
			{"iop.consoleBytes", "eeCycle=100 lf 4f4b0a"},
		};
		for (const auto& c : cases)
		{
			SCOPED_TRACE(c.name);
			mcds[0][0].autoEjectTicks = 1;
			g_Sio2.SetCmd(0, 2 << 8);
			const std::string_view selection[]{c.name};
			ASSERT_TRUE(PineTrace::Begin(selection, 8));
			g_Sio2.Write(0x81);
			g_Sio2.Write(0x5a);
			psxRegs.code = 0x48c20800;
			psxRegs.GPR.r[2] = 77;
			psxRegs.CP2C.r[1] = 0;
			gteCTC2();
			for (char byte : std::string_view("OK\n"))
			{
				hwWrite8<0x0f>(SIO_TXFIFO, byte);
				IopMemory::iopHwWrite8_Page3(0x1f80380c, byte);
			}
			PineTrace::End();
			EXPECT_EQ(psxRegs.CP2C.r[1], 77u);
			EXPECT_FALSE(EmuConfig.Mcd[0].Enabled);
			ASSERT_EQ(PineTrace::Events().size(), 1u);
			const auto& event = PineTrace::Events()[0];
			EXPECT_EQ(c.name, PineTrace::Channels()[event.channel].name);
			EXPECT_STREQ(event.text, c.text);
			for (size_t i = 0; i < PineTrace::Counts().size(); ++i)
				EXPECT_EQ(PineTrace::Counts()[i].seen, i == event.channel ? 1u : 0u);
			EXPECT_FALSE(PineTrace::Active());
		}
	}

	void Exercise(void (*run)())
	{
		Prepare();
		run();
		const auto* result = ::testing::UnitTest::GetInstance()->current_test_info()->result();
		for (int i = 0; i < result->total_part_count(); ++i)
		{
			const auto& part = result->GetTestPartResult(i);
			if (part.failed())
				std::fprintf(stderr, "line %d %s\n", part.line_number(), part.message());
		}
		std::_Exit(::testing::Test::HasFailure() ? 1 : 0);
	}

	TEST(PineSourceProof, DiscRequestsRequireAcceptedParametersButNoReadCompletion)
	{
		GTEST_FLAG_SET(death_test_style, "threadsafe");
		EXPECT_EXIT(Exercise(TraceCommands), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineSourceProof, IsolateSerialGeometryAndConsoleEvents)
	{
		GTEST_FLAG_SET(death_test_style, "threadsafe");
		EXPECT_EXIT(Exercise(TraceOnePortAtATime), ::testing::ExitedWithCode(0), "");
	}
}
#endif

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineTrace.h"

#include "DebugTools/Debug.h"
#include "DebugTools/PineEntry.h"
#include "IopMem.h"
#include "IopThread/IopThreadMode.h"
#include "R3000A.h"
#include "R5900.h"
#include "VMManager.h"
#include "ps2/HwInternal.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <set>
#include <thread>

namespace
{
	using namespace PineTrace;

	TEST(PineTrace, EveryFilterHasAnExplicitProducerStatus)
	{
		ASSERT_EQ(Channels().size(), 36u);
		std::set<std::string_view> names;
		for (const Channel& channel : Channels())
		{
			ASSERT_TRUE(names.insert(channel.name).second);
			ASSERT_NE(channel.coverage, nullptr);
			EXPECT_NE(*channel.coverage, '\0');
#ifndef PCSX2_DEVBUILD
			EXPECT_STREQ(channel.reason, "notBuilt");
#endif
		}
		constexpr std::string_view counter[]{"ee.counters"};
		EXPECT_FALSE(Begin(counter));
	}

#if defined(PCSX2_DEVBUILD) && GTEST_HAS_DEATH_TEST
	// Each child emulates a fresh runner. Its storage policy and trace settings
	// must not change the parent test process.
	void Prepare()
	{
		VMManager::Internal::SetStateForTests(VMState::Paused);
		PineDebug::Entry::ConfigureRunner(false);
		EmuConfig.Trace.Enabled = false;
		EmuConfig.HostFs = EmuConfig.DEV9.EthEnable = EmuConfig.DEV9.HddEnable = false;
		EmuConfig.AutosaveOnShutdown = false;
		EmuConfig.AutosaveIntervalMinutes = 0;
		for (auto& card : EmuConfig.Mcd)
			card.Enabled = false;
		IopThread::s_mode = IopThreadMode::Off;
		Cpu = &intCpu;
		psxCpu = &psxInt;
	}

	void Source()
	{
		constexpr std::string_view names[]{"ee.counters", "iop.counters", "misc.sif"};
		const auto old = EmuConfig.Trace;
		const bool enabled = TraceLogging.EE.Counters.Enabled;
		ASSERT_TRUE(Begin(names));
		ASSERT_TRUE(Active());
		EXPECT_FALSE(Begin(names));
		cpuRegs.pc = 0x100004;
		cpuRegs.cycle = 0x123456789ull;
		psxRegs.pc = 0x11000;
		psxRegs.cycle = 77;
		EECNT_LOG("count=%08x", 0x12);
		PSXCNT_LOG(Color_Red, "counter %d", 3);
		DMA_LOG("unselected");
		SIF_LOG("transfer");
		EXPECT_TRUE(Events().empty());
		End();
		EXPECT_FALSE(Active());
		EECNT_LOG("after");
		ASSERT_EQ(Events().size(), 3u);
		const auto& ee = Events()[0];
		const auto& iop = Events()[1];
		EXPECT_EQ(ee.sequence, 1u);
		EXPECT_EQ(iop.sequence, 2u);
		EXPECT_STREQ(Channels()[ee.channel].name, "ee.counters");
		EXPECT_STREQ(Channels()[iop.channel].name, "iop.counters");
		EXPECT_STREQ(ee.text, "count=00000012");
		EXPECT_STREQ(iop.text, "counter 3");
		EXPECT_TRUE(ee.cpu_thread && ee.has_context && !ee.iop);
		EXPECT_TRUE(iop.cpu_thread && iop.has_context && iop.iop);
		EXPECT_EQ(ee.pc, cpuRegs.pc);
		EXPECT_EQ(ee.cycle, cpuRegs.cycle);
		EXPECT_EQ(iop.pc, psxRegs.pc);
		EXPECT_EQ(iop.cycle, psxRegs.cycle);
		EXPECT_FALSE(Events()[2].has_context);
		EXPECT_EQ(EmuConfig.Trace, old);
		EXPECT_EQ(TraceLogging.EE.Counters.Enabled, enabled);
		EXPECT_FALSE(TraceActive(EE.Counters));
		Reset();
		EXPECT_TRUE(Events().empty());
	}

	void Limits()
	{
		constexpr std::string_view names[]{"ee.counters", "iop.counters", "misc.sif"};
		ASSERT_TRUE(Begin(names, 2));
		EECNT_LOG("first");
		PSXCNT_LOG("next");
		PSXCNT_LOG("overflow");
		EECNT_LOG("overflow");
		EECNT_LOG("overflow");
		End();
		ASSERT_EQ(Events().size(), 2u);
		ASSERT_EQ(Counts().size(), Channels().size());
		EXPECT_EQ(Counts()[Events()[0].channel].seen, 3u);
		EXPECT_EQ(Counts()[Events()[0].channel].dropped, 2u);
		EXPECT_EQ(Counts()[Events()[1].channel].seen, 2u);
		EXPECT_EQ(Counts()[Events()[1].channel].dropped, 1u);
		size_t quiet = 0;
		for (const auto& count : Counts())
			quiet += count.selected && !count.seen;
		EXPECT_EQ(quiet, 1u);
		ASSERT_TRUE(Begin(names));
		for (u32 i = 0; i < 16386; ++i)
			EECNT_LOG("tick");
		End();
		ASSERT_EQ(Events().size(), 16384u);
		EXPECT_EQ(Counts()[Events()[0].channel].dropped, 2u);
		EXPECT_LE(Events().size_bytes(), 4u * 1024 * 1024);
	}

	void Redaction()
	{
		constexpr std::string_view names[]{"ee.counters", "iop.cdvd"};
		ASSERT_TRUE(Begin(names));
		EECNT_LOG("raw %s", "/private/secret");
		EECNT_LOG("escaped\n\t\x01\xff");
		EECNT_LOG("xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"
		          "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"
		          "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx");
		CDVD_LOG("cdvdRead%d(Key%d) %x", 1, 2, 0xcafe);
		End();
		ASSERT_EQ(Events().size(), 4u);
		for (const Event& event : Events())
		{
			const std::string_view text(event.text);
			EXPECT_LT(text.size(), sizeof(event.text));
			EXPECT_EQ(text.find("secret"), text.npos);
			EXPECT_EQ(text.find("cafe"), text.npos);
			for (const unsigned char c : text)
				EXPECT_TRUE(c >= ' ' && c < 127);
		}
		EXPECT_EQ(Counts()[Events()[0].channel].redacted, 1u);
		EXPECT_EQ(Counts()[Events()[0].channel].truncated, 1u);
		EXPECT_EQ(Counts()[Events()[3].channel].redacted, 1u);
	}

	void Owner()
	{
		constexpr std::string_view names[]{"ee.counters"};
		ASSERT_TRUE(Begin(names));
		std::thread producer([] { EECNT_LOG("other"); });
		producer.join();
		End();
		ASSERT_EQ(Events().size(), 1u);
		EXPECT_FALSE(Events()[0].cpu_thread);
		EXPECT_FALSE(Events()[0].has_context);
		ASSERT_TRUE(Begin(names));
		Reset();
		EXPECT_FALSE(Active());
		EXPECT_FALSE(TraceActive(EE.Counters));
	}

	void Exclusions()
	{
		constexpr std::string_view valid[]{"ee.counters"};
		constexpr std::string_view missing[]{"ee.cop1"};
		constexpr std::string_view unknown[]{"ee.unknown"};
		constexpr std::string_view duplicate[]{"iop.bios", "iop.bios"};
		EXPECT_FALSE(Begin(missing));
		EXPECT_FALSE(Begin(unknown));
		EXPECT_FALSE(Begin(duplicate));
		EXPECT_FALSE(Begin({}));
		EXPECT_FALSE(Begin(valid, 0));
		EXPECT_FALSE(Begin(valid, 16385));
		EmuConfig.HostFs = true;
		EXPECT_FALSE(Begin(valid));
		EmuConfig.HostFs = false;
		VMManager::Internal::SetStateForTests(VMState::Running);
		EXPECT_FALSE(Begin(valid));
		VMManager::Internal::SetStateForTests(VMState::Paused);
		ASSERT_TRUE(Begin(valid));
		Reset();
	}

	void EachChannel()
	{
		EmuConfig.Cpu.Recompiler.EnableEECache = true;
		cpuRegs.cycle = 22;
		const auto channels = Channels();
		for (size_t i = 0; i < channels.size(); ++i)
		{
			const std::string_view name[]{channels[i].name};
			SCOPED_TRACE(channels[i].name);
			if (channels[i].reason)
			{
				EXPECT_FALSE(Begin(name));
				continue;
			}
			ASSERT_TRUE(Begin(name));
			macTrace(EE.Bios)("ee.bios");
			MEM_LOG("ee.memory");
			VifCodeLog("ee.vifcode");
			MSKPATH3_LOG("ee.mskpath3");
			COP0_LOG("ee.cop0");
			VUM_LOG("ee.cop2");
			CACHE_LOG("ee.cache");
			HW_LOG("ee.knownhw");
			UnknownHW_LOG("ee.unknownhw");
			DMA_LOG("ee.dmahw");
			IPU_LOG("ee.ipu");
			EECNT_LOG("ee.counters");
			SPR_LOG("ee.spr");
			VIF_LOG("ee.vif");
			GIF_LOG("ee.gif");
			PSXBIOS_LOG("iop.bios");
			PSXCPU_LOG("iop.r3000a");
			PSXMEM_LOG("iop.memory");
			PSXHW_LOG("iop.knownhw");
			PSXUnkHW_LOG("iop.unknownhw");
			PSXDMA_LOG("iop.dmahw");
			PSXCNT_LOG("iop.counters");
			CDVD_LOG("Buffering sector");
			MDEC_LOG("iop.mdec");
			SIF_LOG("misc.sif");
			for (const char value : std::string_view("OK\n"))
			{
				ConsoleByte(false, value);
				ConsoleByte(true, value);
			}
			DiscRead(DiscCommand::CD, 1, 2, 2048, 4, false);
			End();
			ASSERT_EQ(Events().size(), 1u);
			EXPECT_EQ(Events()[0].channel, i);
			const char* expected = channels[i].name;
			if (name[0] == "iop.cdvd")
				expected = "Buffering sector";
			if (name[0] == "ee.console")
				expected = "OK";
			if (name[0] == "iop.console")
				expected = "eeCycle=22 OK";
			if (name[0] == "iop.disc")
				expected = "eeCycle=22 CDRead sector=1 blocks=2 size=2048 speed=4x CLV";
			EXPECT_STREQ(Events()[0].text, expected);
			EXPECT_EQ(Counts()[i].seen, 1u);
			EXPECT_TRUE(Counts()[i].selected);
		}
	}

	void Guard()
	{
		constexpr std::string_view firmware[]{"ee.bios"};
		int side_effect = 0;
		ASSERT_TRUE(Begin(firmware));
		BIOS_LOG("payload %d", ++side_effect);
		EECNT_LOG("inactive %d", ++side_effect);
		macTrace(EE.Bios)("Bios call: %s (%x)", "private", 0x14);
		End();
		EXPECT_EQ(side_effect, 0);
		ASSERT_EQ(Events().size(), 1u);
		EXPECT_STREQ(Events()[0].text, "Bios call: ? (14)");
		psxCpu = nullptr;
		constexpr std::string_view imports[]{"iop.bios"};
		constexpr std::string_view instructions[]{"iop.r3000a"};
		EXPECT_FALSE(Begin(imports));
		EXPECT_FALSE(Begin(instructions));
	}

	void Firmware()
	{
		constexpr std::string_view names[]{"ee.bios"};
		ASSERT_TRUE(Begin(names));
		macTrace(EE.Bios)("Bios call: %s (%x)", R5900::bios[7], 7u);
		macTrace(EE.Bios)("Bios call: %s (%x)", reinterpret_cast<const char*>(1), 7u);
		macTrace(EE.Bios)("Bios call: %s (%x)", R5900::bios[7], 6u);
		macTrace(EE.Bios)("Bios call: %s (%x)", R5900::bios[7], 0x107u);
		End();
		ASSERT_EQ(Events().size(), 4u);
		EXPECT_STREQ(Events()[0].text, "Bios call: ExecPS2 (7)");
		EXPECT_STREQ(Events()[1].text, "Bios call: ? (7)");
		EXPECT_STREQ(Events()[2].text, "Bios call: ? (6)");
		EXPECT_STREQ(Events()[3].text, "[redacted]");
		EXPECT_EQ(Counts()[Events()[0].channel].redacted, 3u);
	}

	void DiscBytes()
	{
		constexpr std::string_view names[]{"iop.cdvd", "ee.cache", "iop.knownhw"};
		EmuConfig.Cpu.Recompiler.EnableEECache = true;
		ASSERT_TRUE(Begin(names));
		CDVD_LOG("CD2 Read: %x", 0xab);
		CDVD_LOG("cdvdWrite17(SDataIn) %x", 0xab);
		CACHE_LOG("Write back at %zx", size_t(0xab));
		PSXHW_LOG("HwRead8 from Cdvd [segment 0x1f40], addr 0x%02x = 0x%02x", 0x20, 0xab);
		End();
		ASSERT_EQ(Events().size(), 4u);
		for (const Event& event : Events())
			EXPECT_STREQ(event.text, "[redacted]");
	}

	void ConsolePorts()
	{
		constexpr std::string_view names[]{"ee.console", "iop.console"};
		ConsoleLogging.eeConsole.Enabled = false;
		ConsoleLogging.iopConsole.Enabled = false;
		cpuRegs.pc = 0x100010;
		cpuRegs.cycle = 0x100000001ull;
		psxRegs.pc = 0x40;
		psxRegs.cycle = 101;
		ASSERT_TRUE(Begin(names));
		for (const char byte : std::string_view("OK\r\nError: /private/secret\n"))
			hwWrite8<0x0f>(SIO_TXFIFO, byte);
		for (const char byte : std::string_view("READY\r\nkey=private\n"))
			IopMemory::iopHwWrite8_Page3(0x1f80380c, byte);
		End();
		ASSERT_EQ(Events().size(), 4u);
		const Event& ee = Events()[0];
		const Event& iop = Events()[2];
		EXPECT_STREQ(ee.text, "OK");
		EXPECT_STREQ(Events()[1].text, "ERROR [redacted]");
		EXPECT_STREQ(iop.text, "eeCycle=4294967297 READY");
		EXPECT_STREQ(Events()[3].text, "eeCycle=4294967297 [redacted]");
		EXPECT_EQ(ee.sequence, 1u);
		EXPECT_EQ(iop.sequence, 3u);
		EXPECT_TRUE(ee.has_context && !ee.iop && iop.has_context && iop.iop);
		EXPECT_EQ(ee.pc, cpuRegs.pc);
		EXPECT_EQ(ee.cycle, cpuRegs.cycle);
		EXPECT_EQ(iop.pc, psxRegs.pc);
		EXPECT_EQ(iop.cycle, psxRegs.cycle);
		EXPECT_EQ(Counts()[ee.channel].redacted, 1u);
		EXPECT_EQ(Counts()[iop.channel].redacted, 1u);
		EXPECT_FALSE(ConsoleLogging.eeConsole.Enabled);
		EXPECT_FALSE(ConsoleLogging.iopConsole.Enabled);
		EXPECT_EQ(psxHu8(0x1f80380c), '\n');
	}

	void ConsoleLimits()
	{
		constexpr std::string_view names[]{"ee.console"};
		ASSERT_TRUE(Begin(names, 3));
		for (const char byte : std::string_view("OKAY\nOK\0private\n", 16))
			ConsoleByte(false, byte);
		for (u32 i = 0; i < 10000; ++i)
			ConsoleByte(false, 'x');
		for (const char byte : std::string_view("OK\nOK\n"))
			ConsoleByte(false, byte);
		End();
		ASSERT_EQ(Events().size(), 3u);
		for (const auto& event : Events())
			EXPECT_STREQ(event.text, "[redacted]");
		const auto count = Counts()[Events()[0].channel];
		EXPECT_EQ(count.seen, 4u);
		EXPECT_EQ(count.dropped, 1u);
		EXPECT_EQ(count.truncated, 1u);
		EXPECT_EQ(count.redacted, 3u);
		ASSERT_TRUE(Begin(names));
		ConsoleByte(false, 'O');
		End();
		ASSERT_EQ(Events().size(), 1u);
		EXPECT_STREQ(Events()[0].text, "[redacted]");
		EXPECT_EQ(Counts()[Events()[0].channel].truncated, 1u);
		ASSERT_TRUE(Begin(names));
		ConsoleByte(false, 'K');
		ConsoleByte(false, '\n');
		End();
		ASSERT_EQ(Events().size(), 1u);
		EXPECT_STREQ(Events()[0].text, "[redacted]");
	}

	void ConsolePrivacy()
	{
		constexpr std::string_view names[]{"ee.knownhw", "iop.knownhw"};
		ASSERT_TRUE(Begin(names));
		HW_LOG("%-12s @ 0x%08X/%-16s %s %s", "HwWrite8", SIO_TXFIFO, "SIO_TXFIFO", "<-", "0xab");
		PSXHW_LOG("%-12s @ 0x%08X/%-16s %s %s", "HwWrite8", 0x1f80380cu, "STDOUT", "<-", "0xcd");
		End();
		ASSERT_EQ(Events().size(), 2u);
		for (const auto& event : Events())
		{
			EXPECT_STREQ(event.text, "[redacted]");
			EXPECT_EQ(Counts()[event.channel].redacted, 1u);
		}
	}

	void VerboseReads()
	{
		constexpr std::string_view names[]{"iop.disc"};
		EmuConfig.CdvdVerboseReads = false;
		cpuRegs.cycle = 99;
		psxRegs.cycle = 15;
		ASSERT_TRUE(Begin(names));
		DiscRead(DiscCommand::Audio, 20, 5, 2352, 2, false);
		DiscRead(DiscCommand::DVD, 42, 3, 2048, 4, true);
		End();
		ASSERT_EQ(Events().size(), 2u);
		EXPECT_STREQ(Events()[0].text, "eeCycle=99 CdAudioRead sector=20 blocks=5 size=2352 speed=2x CLV");
		EXPECT_STREQ(Events()[1].text, "eeCycle=99 DvdRead sector=42 blocks=3 size=2048 speed=4x CAV");
		EXPECT_TRUE(Events()[0].has_context && Events()[0].iop);
		EXPECT_EQ(Events()[0].cycle, psxRegs.cycle);
		EXPECT_FALSE(EmuConfig.CdvdVerboseReads);
	}

	void Exercise(void (*check)())
	{
		Prepare();
		check();
		std::_Exit(::testing::Test::HasFailure() ? 1 : 0);
	}

	TEST(PineTrace, CapturesSelectedSourcesWithoutChangingSinks)
	{
		EXPECT_EXIT(Exercise(Source), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineTrace, CountsLossAndQuietChannels)
	{
		EXPECT_EXIT(Exercise(Limits), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineTrace, BoundedAsciiWithoutDynamicTextOrDiscKeys)
	{
		EXPECT_EXIT(Exercise(Redaction), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineTrace, DoesNotReadCpuStateFromAnotherThread)
	{
		EXPECT_EXIT(Exercise(Owner), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineTrace, RequiresIsolatedPausedVmAndSupportedSelection)
	{
		EXPECT_EXIT(Exercise(Exclusions), ::testing::ExitedWithCode(0), "");
	}
	TEST(PineTrace, SelectsEachAvailableMacroIndependently)
	{
		EXPECT_EXIT(Exercise(EachChannel), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineTrace, SkipsUnsafeFirmwareReadsAndHonorsEngine)
	{
		EXPECT_EXIT(Exercise(Guard), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineTrace, FirmwareNamesRequireTheCorrectStaticTableEntry)
	{
		EXPECT_EXIT(Exercise(Firmware), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineTrace, DiscAndCachePrivateFieldsStayPrivate)
	{
		EXPECT_EXIT(Exercise(DiscBytes), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineTrace, BothConsolePortsPreserveSinksAndStampTheTerminator)
	{
		EXPECT_EXIT(Exercise(ConsolePorts), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineTrace, OversizeAndUnfinishedLinesNeverLeakAcrossCaptures)
	{
		EXPECT_EXIT(Exercise(ConsoleLimits), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineTrace, HardwareChannelsCannotRevealConsoleBytes)
	{
		EXPECT_EXIT(Exercise(ConsolePrivacy), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineTrace, VerboseDiscRequestsCarryMetadataWithoutEnablingTheSink)
	{
		EXPECT_EXIT(Exercise(VerboseReads), ::testing::ExitedWithCode(0), "");
	}
#endif
} // namespace

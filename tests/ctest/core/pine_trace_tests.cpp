// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineTrace.h"

#include "DebugTools/Debug.h"
#include "DebugTools/PineEntry.h"
#include "Gif_Unit.h"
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

#include <gtest/gtest.h>

#include <array>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <thread>

namespace
{
	using namespace PineTrace;

	TEST(PineTrace, EveryFilterHasAnExplicitProducerStatus)
	{
		ASSERT_EQ(Channels().size(), 38u);
		EXPECT_STREQ(Channels()[36].name, "ee.consoleBytes");
		EXPECT_STREQ(Channels()[37].name, "iop.consoleBytes");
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
		EmuConfig.Cpu.Recompiler.EnableEECache = false;
		constexpr std::string_view missing[]{"ee.cache"};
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
			GifTagLog("ee.giftag");
			macTrace(EE.DMAC)("ee.dmac");
			MEMCARDS_LOG("iop.memcards");
			macTrace(IOP.PAD)("iop.pad");
			macTrace(IOP.COP2)("iop.cop2");
			macTrace(IOP.DMAC)("iop.dmac");
			EEIssue(0x1000, 0x24020001);
			EEIssue(0x1004, 0x44840800);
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
			if (name[0] == "ee.consoleBytes" || name[0] == "iop.consoleBytes")
				expected = "eeCycle=22 lf 4f4b0a";
			if (name[0] == "iop.disc")
				expected = "eeCycle=22 CDRead sector=1 blocks=2 size=2048 speed=4x CLV";
			if (name[0] == "ee.r5900" || name[0] == "ee.cop1")
				EXPECT_TRUE(std::string_view(Events()[0].text).starts_with(
					name[0] == "ee.r5900" ? "instruction 24020001 " : "instruction 44840800 "));
			else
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

	void ConsoleBytes()
	{
		constexpr std::string_view names[]{"ee.consoleBytes", "iop.consoleBytes", "ee.console", "iop.console"};
		ConsoleLogging.eeConsole.Enabled = false;
		ConsoleLogging.iopConsole.Enabled = false;
		cpuRegs.cycle = 99;
		cpuRegs.pc = 0x1000;
		psxRegs.pc = 0x500;
		psxRegs.cycle = 77;
		ASSERT_TRUE(Begin(names));
		hwWrite8<0x0f>(SIO_TXFIFO, 'O');
		cpuRegs.cycle = 100;
		cpuRegs.pc += 4;
		for (const char byte : std::string_view("K\r\n"))
			hwWrite8<0x0f>(SIO_TXFIFO, byte);
		for (const u8 byte : std::array<u8, 5>{0, 0xff, '%', '\\', '"'})
			IopMemory::iopHwWrite8_Page3(0x1f80380c, byte);
		hwWrite8<0x0f>(SIO_TXFIFO, 0x1b);
		cpuRegs.cycle = 101;
		psxRegs.cycle = 78;
		IopMemory::iopHwWrite8_Page3(0x1f80380c, '\n');
		End();
		const auto events = Events();
		ASSERT_EQ(events.size(), 8u);
		for (size_t i = 0; i < events.size(); ++i)
		{
			EXPECT_EQ(events[i].sequence, i + 1);
			EXPECT_TRUE(events[i].has_context && events[i].cpu_thread);
		}
		EXPECT_EQ(events[0].channel, 36u);
		EXPECT_EQ(events[0].pc, 0x1000u);
		EXPECT_EQ(events[0].cycle, 99u);
		EXPECT_STREQ(events[0].text, "eeCycle=99 cr 4f4b0d");
		EXPECT_STREQ(events[1].text, "OK");
		EXPECT_EQ(events[1].cycle, 100u);
		EXPECT_STREQ(events[2].text, "eeCycle=100 lf 0a");
		EXPECT_EQ(events[3].channel, 37u);
		EXPECT_TRUE(events[3].iop);
		EXPECT_EQ(events[3].pc, 0x500u);
		EXPECT_EQ(events[3].cycle, 77u);
		EXPECT_STREQ(events[3].text, "eeCycle=100 more 00ff255c22");
		EXPECT_STREQ(events[4].text, "eeCycle=100 end 1b");
		EXPECT_STREQ(events[5].text, "eeCycle=101 lf 0a");
		EXPECT_EQ(events[5].cycle, 78u);
		EXPECT_STREQ(events[6].text, "eeCycle=101 [redacted]");
		EXPECT_STREQ(events[7].text, "[redacted]");
		EXPECT_EQ(Counts()[36].seen, 3u);
		EXPECT_EQ(Counts()[37].seen, 2u);
		EXPECT_EQ(Counts()[36].truncated, 0u);
		EXPECT_EQ(Counts()[37].redacted, 0u);
		EXPECT_FALSE(ConsoleLogging.eeConsole.Enabled);
		EXPECT_FALSE(ConsoleLogging.iopConsole.Enabled);
	}

	void ConsoleByteLimits()
	{
		constexpr std::string_view names[]{"ee.consoleBytes"};
		EmuConfig.HostFs = true;
		EXPECT_FALSE(Begin(names));
		EmuConfig.HostFs = false;
		cpuRegs.cycle = UINT64_MAX;
		ConsoleByte(false, 'x');
		ASSERT_TRUE(Begin(names, 1));
		std::thread worker([] { ConsoleByte(false, 'x'); });
		worker.join();
		ConsoleByte(true, 'x');
		for (u32 i = 0; i < 129; ++i)
			ConsoleByte(false, 0xaa);
		ConsoleByte(false, '\n');
		End();
		ASSERT_EQ(Events().size(), 1u);
		EXPECT_EQ(std::string(Events()[0].text), "eeCycle=18446744073709551615 more " + std::string(128, 'a'));
		EXPECT_EQ(Counts()[36].seen, 3u);
		EXPECT_EQ(Counts()[36].dropped, 2u);
		EXPECT_EQ(Counts()[36].truncated, 0u);
		EXPECT_EQ(Counts()[37].seen, 0u);
		ASSERT_TRUE(Begin(names));
		ConsoleByte(false, 'z');
		Reset();
		EXPECT_TRUE(Events().empty());
		ConsoleByte(false, 'x');
		ASSERT_TRUE(Begin(names));
		End();
		EXPECT_TRUE(Events().empty());
		ASSERT_TRUE(Begin(names));
		for (u32 i = 0; i < 64; ++i)
			ConsoleByte(false, 0x00);
		End();
		ASSERT_EQ(Events().size(), 1u);
		EXPECT_EQ(std::string(Events()[0].text), "eeCycle=18446744073709551615 end " + std::string(128, '0'));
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

	void TagAcceptance()
	{
		constexpr std::string_view names[]{"ee.giftag"};
		ASSERT_TRUE(Begin(names));
		Gif_Path path;
		path.Init(GIF_PATH_2, 256, 32);
		std::memset(path.buffer, 0, 32);
		path.buffer[0] = 1;
		path.buffer[1] = 0x80;
		path.buffer[7] = 0x10;
		bool done = false;
		path.curSize = 16;
		path.ExecuteGSPacket(done);
		ASSERT_FALSE(done);
		path.curSize = 32;
		path.ExecuteGSPacket(done);
		ASSERT_TRUE(done);
		End();
		ASSERT_EQ(Events().size(), 1u);
		EXPECT_STREQ(Events()[0].text, "path=2 format=0 loops=1 regs=1 eop=1");
	}

	void DmaAndGeometry()
	{
		constexpr std::string_view names[]{"ee.dmac", "iop.dmac", "iop.cop2"};
		ASSERT_TRUE(Begin(names));
		hwWrite32<0x08>(D0_CHCR, 0x100);
		psxDmaInterrupt(4);
		psxDmaInterrupt2(0);
		psxRegs.code = 0x48c20800;
		psxRegs.GPR.r[2] = 77;
		gteCTC2();
		End();
		ASSERT_EQ(Events().size(), 4u);
		EXPECT_STREQ(Events()[0].text, "queue channel=0");
		EXPECT_STREQ(Events()[1].text, "interrupt check bank=1 index=4");
		EXPECT_STREQ(Events()[2].text, "interrupt check bank=2 index=0");
		EXPECT_STREQ(Events()[3].text, "CTC2 word=48c20800");
		EXPECT_EQ(psxRegs.CP2C.r[1], 77u);
	}

	void SerialRequests()
	{
		constexpr std::string_view names[]{"iop.memcards", "iop.pad"};
		Pad::LoadConfig(MemorySettingsInterface{});
		mcds[0][0].autoEjectTicks = 1;
		g_Sio2.SetCmd(0, 2 << 8);
		g_Sio2.SetCmd(1, 2 << 8);
		ASSERT_TRUE(Begin(names));
		g_Sio2.Write(0x01);
		g_Sio2.Write(0x42);
		g_Sio2.Write(0x81);
		g_Sio2.Write(0x5a);
		End();
		ASSERT_EQ(Events().size(), 2u);
		EXPECT_STREQ(Events()[0].text, "pad port=0 bytes=2");
		EXPECT_STREQ(Events()[1].text, "card port=0 bytes=2");
		EXPECT_FALSE(EmuConfig.Mcd[0].Enabled);
	}

	void InstructionClasses()
	{
		constexpr std::string_view names[]{"ee.r5900", "ee.cop1"};
		ASSERT_TRUE(Begin(names, 4));
		EXPECT_TRUE(EEInstructions());
		EEIssue(0x1000, 0x40026000); // MFC0
		EEIssue(0x1004, 0x48020000); // QMFC2
		EEIssue(0x1008, 0xbc000000); // CACHE
		EEIssue(0x100c, 0xd8000000); // LQC2
		EEIssue(0x1010, 0x24020001); // ADDIU
		EEIssue(0x1014, 0x44840800); // MTC1
		EEIssue(0x1018, 0xc4000000); // LWC1
		EEIssue(0x101c, 0xe4000000); // SWC1
		EEIssue(0x1020, 0);
		End();
		EXPECT_FALSE(EEInstructions());
		ASSERT_EQ(Events().size(), 4u);
		for (const Event& event : Events())
		{
			EXPECT_EQ(event.pc, 0x100c + event.sequence * 4);
			EXPECT_STREQ(Channels()[event.channel].name, event.sequence == 1 ? "ee.r5900" : "ee.cop1");
		}
		EXPECT_EQ(Counts()[Events()[0].channel].dropped, 1u);
	}

	void InstructionSites()
	{
		constexpr std::string_view names[]{"ee.r5900", "ee.cop1", "ee.counters"};
		constexpr std::string_view other[]{"ee.counters"};
		constexpr u32 sites[]{0x1000, 0x1fffffc};
		EXPECT_FALSE(SetSites(sites));
		ASSERT_TRUE(Begin(other));
		EXPECT_FALSE(SetSites(sites));
		End();
		ASSERT_TRUE(Begin(names, 3));
		EXPECT_FALSE(SetSites({}));
		EXPECT_FALSE(SetSites(std::array<u32, 1>{2}));
		EXPECT_FALSE(SetSites(std::array<u32, 1>{0x2000000}));
		EXPECT_FALSE(SetSites(std::array<u32, 2>{4, 4}));
		EXPECT_FALSE(SetSites(std::array<u32, 2>{4, 0}));
		ASSERT_TRUE(SetSites(sites));

		cpuRegs.pc = 0x8000;
		for (u32 i = 1; i < 32; ++i)
			cpuRegs.GPR.r[i].UD[0] = 0x1234567800000000ull + i;
		cpuRegs.GPR.r[8].UL[0] = 0x80000008;
		fpuRegs.fpr[9].SetWord(0x41200000);
		constexpr u32 sw = 0xad090014, swc1 = 0xe509fff0;
		EXPECT_FALSE(ObserveEE(0x1004, sw));
		EXPECT_TRUE(ObserveEE(0x1000, sw));
		EXPECT_TRUE(ObserveEE(0x1fffffc, swc1));
		EEIssue(0x80001000, sw);
		EEIssue(0x1004, swc1);
		EEIssue(0x1000, sw);
		EECNT_LOG("counter");
		EEIssue(0x1fffffc, swc1);
		EXPECT_EQ(IssueThrough(), 3u);
		End();
		EXPECT_EQ(IssueThrough(), UINT32_MAX);
		ASSERT_EQ(Events().size(), 3u);
		EXPECT_EQ(Events()[0].pc, 0x1000u);
		EXPECT_EQ(Events()[0].channel, 5u);
		EXPECT_EQ(Counts()[5].seen, 1u);
		EXPECT_TRUE(std::string_view(Events()[0].text).ends_with(" addr=8000001c"));
		EXPECT_STREQ(Events()[1].text, "counter");
		EXPECT_EQ(Events()[2].pc, 0x1fffffcu);
		EXPECT_EQ(Events()[2].channel, 7u);
		EXPECT_EQ(Counts()[7].seen, 1u);
		EXPECT_STREQ(Events()[2].text,
			"instruction e509fff0 SWC1 rs=80000008 rt=00000009 r2=00000002 r4=00000004 r5=00000005"
			" r6=00000006 r7=00000007 r16=00000010 r17=00000011 r18=00000012 r29=0000001d"
			" r31=0000001f addr=7ffffff8 fpr=41200000");

		constexpr std::string_view cop[]{"ee.cop1"};
		ASSERT_TRUE(Begin(cop));
		EXPECT_TRUE(ObserveEE(0x1004, swc1));
		std::array<u32, 65> many{};
		for (u32 i = 0; i < many.size(); ++i)
			many[i] = i * 4;
		EXPECT_FALSE(SetSites(many));
		ASSERT_TRUE(SetSites(std::span(many).first(64)));
		many[0] = 4;
		EXPECT_TRUE(ObserveEE(0, swc1));
		EXPECT_FALSE(ObserveEE(0, sw));
		EXPECT_FALSE(ObserveEE(256, swc1));
		Reset();
		ASSERT_TRUE(Begin(cop));
		EEIssue(256, swc1);
		End();
		ASSERT_EQ(Events().size(), 1u);
		EXPECT_STREQ(Events()[0].text, "instruction e509fff0 SWC1");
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

	TEST(PineTrace, ConsoleBytesPreserveBothPortsAndFirstByteContext)
	{
		EXPECT_EXIT(Exercise(ConsoleBytes), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineTrace, ConsoleByteQuotaCountsDroppedChunksAndResetClearsFragments)
	{
		EXPECT_EXIT(Exercise(ConsoleByteLimits), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineTrace, HardwareChannelsCannotRevealConsoleBytes)
	{
		EXPECT_EXIT(Exercise(ConsolePrivacy), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineTrace, VerboseDiscRequestsCarryMetadataWithoutEnablingTheSink)
	{
		EXPECT_EXIT(Exercise(VerboseReads), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineTrace, DefersIncompleteGraphicsTagsUntilAccepted)
	{
		EXPECT_EXIT(Exercise(TagAcceptance), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineTrace, CapturesDmaRequestsAndGeometryHelpers)
	{
		EXPECT_EXIT(Exercise(DmaAndGeometry), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineTrace, SerialRequestsExcludePadAndCardPayloads)
	{
		EXPECT_EXIT(Exercise(SerialRequests), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineTrace, InstructionClassesExcludeOtherCoprocessorsAndCache)
	{
		EXPECT_EXIT(Exercise(InstructionClasses), ::testing::ExitedWithCode(0), "");
	}

	TEST(PineTrace, InstructionSitesFilterIssueAndCaptureStoreOperands)
	{
		EXPECT_EXIT(Exercise(InstructionSites), ::testing::ExitedWithCode(0), "");
	}
#endif
} // namespace

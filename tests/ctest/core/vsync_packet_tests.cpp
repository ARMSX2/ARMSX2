// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// The vsync packet waits for the first thing the EE sends the GS after the vblank starts, so that it carries the
// display registers the game sets in its vblank handler. And the calls any thread posts to the GS thread, and what the EE
// reads back without a wait for it. On the real GS thread, with the null renderer.

#include "Common.h"
#include "Config.h"
#include "Counters.h"
#include "GS.h"
#include "GS/GSFieldShow.h"
#include "GS/GSLateReads.h"
#include "GS/GSPerfMon.h"
#include "GS/GSState.h"
#include "GS/Renderers/Common/GSRenderer.h"
#include "Gif_Unit.h"
#include "GSPace.h"
#include "IPU/IPU.h"
#include "MTGS.h"
#include "PerformanceMetrics.h"
#include "StubHostTasks.h"
#include "VMManager.h"
#include "Vif.h"
#include "Vif_Dma.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace
{
	class VsyncPacket : public ::testing::Test
	{
	protected:
		void SetUp() override
		{
			m_renderer = EmuConfig.GS.Renderer;
			m_queue_size = EmuConfig.GS.VsyncQueueSize;
			m_synchronous = EmuConfig.GS.SynchronousMTGS;
			EmuConfig.GS.SynchronousMTGS = false;
			m_resources = EmuFolders::Resources;
			EmuConfig.GS.Renderer = GSRendererType::Null;
			EmuFolders::Resources = ARMSX2_SOURCE_RESOURCES;
			std::memset(PS2MEM_GS, 0, Ps2MemSize::GSregs);
			ASSERT_TRUE(MTGS::WaitForOpen());
			MTGS::ResetGS(true);
			MTGS::WaitGS(false);
			Write(GS_PMODE, 3);
			Write(GS_DISPFB1, 0x10);
			Write(GS_DISPFB2, 0x10);
			gsTakeRegistersWritten();
		}

		void TearDown() override
		{
			if (MTGS::IsOpen())
				MTGS::WaitForClose();
			MTGS::ShutdownThread();
			std::memset(PS2MEM_GS, 0, Ps2MemSize::GSregs);
			EmuFolders::Resources = m_resources;
			EmuConfig.GS.VsyncQueueSize = m_queue_size;
			EmuConfig.GS.SynchronousMTGS = m_synchronous;
			EmuConfig.GS.Renderer = m_renderer;
		}

		static void Write(u32 reg, u64 value) { gsWrite64_page_00(reg, value); }

		// A path 3 packet with nothing in it.
		static void SendData() { Gif_AddBlankGSPacket(16, GIF_PATH_3); }

		static void Settle() { std::this_thread::sleep_for(std::chrono::milliseconds(20)); }

		// What the GS thread has for DISPFB1 and DISPFB2 once everything sent has run.
		static std::pair<u32, u32> ShownBuffers()
		{
			const GSPrivRegSet& regs = *g_gs_renderer->m_regs;
			return {regs.DISP[0].DISPFB.FBP, regs.DISP[1].DISPFB.FBP};
		}

		GSRendererType m_renderer = GSRendererType::Auto;
		int m_queue_size = 0;
		bool m_synchronous = false;
		std::string m_resources;
	};
} // namespace

TEST_F(VsyncPacket, WaitsForDataAndCarriesBothRegistersOfASwap)
{
	MTGS::PostVsyncStart(true);
	Settle();
	// Counted as queued, and not in the ring.
	EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 1);
	EXPECT_EQ(ShownBuffers(), std::make_pair(0u, 0u));

	Write(GS_DISPFB1, 0x80);
	Settle();
	EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 1);
	Write(GS_DISPFB2, 0x80);

	SendData();
	MTGS::WaitGS(false);
	EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 0);
	EXPECT_EQ(ShownBuffers(), std::make_pair(0x80u, 0x80u));
}

TEST_F(VsyncPacket, IsAheadOfTheDataItWaitedFor)
{
	MTGS::PostVsyncStart(true);
	Write(GS_DISPFB1, 0x80);
	SendData();
	u32 seen = 0;
	MTGS::RunOnGSThread([&seen]() { seen = g_gs_renderer->m_regs->DISP[0].DISPFB.FBP; });
	Write(GS_DISPFB1, 0x10);
	MTGS::WaitGS(false);
	EXPECT_EQ(seen, 0x80u);
	EXPECT_EQ(ShownBuffers().first, 0x80u);
}

// Input is polled between the vblank and the game's handler, and each event posts a call.
TEST_F(VsyncPacket, APostedCallPassesItBy)
{
	MTGS::PostVsyncStart(true);
	std::atomic<int> calls{0};
	for (int i = 0; i < 3; i++)
		MTGS::RunOnGSThread([&calls]() { calls.fetch_add(1); });
	for (int i = 0; i < 100 && calls.load() < 3; i++)
		Settle();
	EXPECT_EQ(calls.load(), 3);
	EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 1);
	EXPECT_EQ(ShownBuffers().first, 0u);

	Write(GS_DISPFB1, 0x80);
	SendData();
	MTGS::WaitGS(false);
	EXPECT_EQ(ShownBuffers().first, 0x80u);
}

// In the asynchronous mode the EE takes a copy that the GS thread made, never the memory that the GS thread writes
// meanwhile. Without a copy it waits for the GS thread to make one.
TEST_F(VsyncPacket, AnAsynchronousDownloadIsMadeByTheGsThread)
{
	const auto saved = EmuConfig.GS;
	const vifStruct saved_vif = vif1;
	for (const bool reopen : {false, true})
	{
		SCOPED_TRACE(reopen ? "the GS opens in the mode" : "the mode is switched on");
		EmuConfig.GS.HWDownloadMode = reopen ? GSHardwareDownloadMode::Asynchronous : GSHardwareDownloadMode::Enabled;
		MTGS::WaitForClose();
		ASSERT_TRUE(MTGS::WaitForOpen());
		MTGS::ResetGS(true);
		if (!reopen)
		{
			// Twice: the second time the copy is there already.
			for (const auto mode : {GSHardwareDownloadMode::Asynchronous, GSHardwareDownloadMode::Enabled, GSHardwareDownloadMode::Asynchronous})
			{
				EmuConfig.GS.HWDownloadMode = mode;
				MTGS::ApplySettings();
			}
		}
		vif1.BITBLTBUF._u64 = 1ull << 16; // SBP 0, SBW 1, PSMCT32
		vif1.TRXPOS._u64 = 0;
		vif1.TRXREG._u64 = 8 | (2ull << 32); // 8 x 2 pixels
		vif1.GSLastDownloadSize = 4;
		// The EE has not waited for this when it reads. A reset that the game asked for forgets the copies.
		MTGS::RunOnGSThread([]() {
			g_gs_renderer->m_env.BITBLTBUF.U64 = 1ull << 16;
			g_gs_renderer->m_env.TRXPOS.U64 = 0;
			g_gs_renderer->m_env.TRXREG.U64 = 8 | (2ull << 32);
			g_gs_renderer->m_env.TRXDIR.XDIR = 1;
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
			GSLateReads::Clear();
			std::memset(g_gs_renderer->m_mem.m_vm8, 0x55, 0x2000);
		});
		alignas(16) u32 pixels[16];
		std::memset(pixels, 0xAA, sizeof(pixels));
		MTGS::InitAndReadFIFO(reinterpret_cast<u8*>(pixels), 4);
		for (const u32 pixel : pixels)
			EXPECT_EQ(pixel, 0x55555555u);
	}
	vif1 = saved_vif;
	EmuConfig.GS = saved;
}

// With a copy the EE goes on at once, however far behind the GS thread is, also when it takes the read in pieces. And a
// read of less than a quadword has nothing for it.
TEST_F(VsyncPacket, AnAsynchronousDownloadWithACopyWaitsForNobody)
{
	const auto saved = EmuConfig.GS;
	const vifStruct saved_vif = vif1;
	EmuConfig.GS.HWDownloadMode = GSHardwareDownloadMode::Asynchronous;
	MTGS::ApplySettings();
	vif1.BITBLTBUF._u64 = 1ull << 16; // SBP 0, SBW 1, PSMCT32
	vif1.TRXPOS._u64 = 0;
	vif1.TRXREG._u64 = 4 | (4ull << 32); // 4 x 4 pixels
	std::atomic<bool> go{false};
	bool waited = false;
	MTGS::RunOnGSThread([&]() {
		GSLateReads::Read copy = {{vif1.BITBLTBUF._u64}, {vif1.TRXPOS._u64}, {vif1.TRXREG._u64}};
		copy.field = g_FrameCount - 1;
		copy.drawn = true;
		copy.bytes.assign(64, 0x33);
		GSLateReads::Publish(std::move(copy));
	});
	MTGS::WaitGS(false);
	MTGS::RunOnGSThread([&]() {
		for (int i = 0; i < 100 && !go.load(); i++)
			Settle();
		waited = !go.load();
	});
	alignas(16) u32 pixels[16] = {};
	vif1.GSLastDownloadSize = 0;
	MTGS::InitAndReadFIFO(reinterpret_cast<u8*>(pixels), 0);
	vif1.GSLastDownloadSize = 4;
	MTGS::InitAndReadFIFO(reinterpret_cast<u8*>(pixels), 1);
	vif1.GSLastDownloadSize = 3;
	MTGS::InitAndReadFIFO(reinterpret_cast<u8*>(pixels + 4), 3);
	go = true;
	for (const u32 pixel : pixels)
		EXPECT_EQ(pixel, 0x33333333u);
	MTGS::WaitGS(false);
	EXPECT_FALSE(waited);
	vif1 = saved_vif;
	EmuConfig.GS = saved;
}

// GS multi-threading is off only where the EE reads the memory that the back thread writes. The software renderer never does
// that: its downloads wait for the GS thread, also when the settings name a hardware renderer.
TEST_F(VsyncPacket, TheSplitIsOffOnlyWhereTheEEReadsLiveGsMemory)
{
	const auto saved = EmuConfig.GS;
	EmuConfig.GS.BackThread = true;
	const auto split_with = [](GSRendererType settings, GSHardwareDownloadMode mode, bool switch_to_software) {
		EmuConfig.GS.Renderer = settings;
		EmuConfig.GS.HWDownloadMode = mode;
		MTGS::WaitForClose();
		EXPECT_TRUE(MTGS::WaitForOpen());
		if (switch_to_software)
			MTGS::SetSoftwareRendering(true, EmuConfig.GS.InterlaceMode, false);
		MTGS::WaitGS(false);
		EXPECT_EQ(GSIsHardwareRenderer(), !switch_to_software);
		return static_cast<bool>(g_gs_front);
	};
	EXPECT_TRUE(split_with(GSRendererType::NullHW, GSHardwareDownloadMode::Asynchronous, true));
	EXPECT_TRUE(split_with(GSRendererType::NullHW, GSHardwareDownloadMode::Unsynchronized, true));
	EXPECT_TRUE(split_with(GSRendererType::Null, GSHardwareDownloadMode::Asynchronous, false));
	EXPECT_FALSE(split_with(GSRendererType::Null, GSHardwareDownloadMode::Unsynchronized, false));
	EmuConfig.GS = saved;
}

// Where it was stopped for the downloads it is not reported as on, and it starts when the downloads change.
TEST_F(VsyncPacket, TheSplitStartsOnceTheEENoLongerReadsLiveGsMemory)
{
	const auto saved = EmuConfig.GS;
	EmuConfig.GS.BackThread = true;
	EmuConfig.GS.HWDownloadMode = GSHardwareDownloadMode::Unsynchronized;
	MTGS::WaitForClose();
	ASSERT_TRUE(MTGS::WaitForOpen());
	MTGS::WaitGS(false);
	EXPECT_FALSE(g_gs_front);
	EXPECT_FALSE(GSConfig.BackThreadResolved);

	EmuConfig.GS.HWDownloadMode = GSHardwareDownloadMode::Enabled;
	MTGS::ApplySettings();
	MTGS::WaitGS(false);
	EXPECT_TRUE(g_gs_front);
	EXPECT_TRUE(GSConfig.BackThreadResolved);
	EmuConfig.GS = saved;
}

#ifdef PCSX2_RECOMPILER_TESTS
TEST_F(VsyncPacket, FastForwardRestoresLiveSettingsWithoutLosingThePendingSwap)
{
	const auto saved = EmuConfig.GS;
	const auto state = VMManager::GetState();
	const auto mode = VMManager::GetLimiterMode();
	const float speed = VMManager::GetTargetSpeed();
	VMManager::Internal::SetStateForTests(VMState::Running);
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f, true);
	EmuConfig.GS.HWDownloadMode = GSHardwareDownloadMode::Asynchronous;
	EmuConfig.GS.VsyncQueueSize = 0;
	EmuConfig.GS.UpscaleMultiplier = 3.0f;
	EmuConfig.GS.FastForwardResolution = FastForwardResolutionMode::Native;
	EmuConfig.GS.LsfgEnabled = true;
	EmuConfig.GS.UserHacks_HalfPixelOffset = GSHalfPixelOffset::Native;
	MTGS::ApplySettings();
	MTGS::WaitGS(false);
	EXPECT_EQ(GSConfig.UpscaleMultiplier, 3.0f);

	const bool pacing = EmuConfig.Speedhacks.DynamicPacing;
	for (const bool dynamic : {false, true})
	{
		SCOPED_TRACE(dynamic);
		EmuConfig.Speedhacks.DynamicPacing = dynamic;
		EmuConfig.GS.HWDownloadMode = dynamic ? GSHardwareDownloadMode::Enabled : GSHardwareDownloadMode::Asynchronous;
		GSPace::OnBoot();
		MTGS::PostVsyncStart(true);
		VMManager::SetLimiterMode(LimiterModeType::Unlimited);
		const u32 buffer = dynamic ? 0x90 : 0x80;
		Write(GS_DISPFB1, buffer);
		SendData();
		MTGS::WaitGS(false);
		EXPECT_EQ(ShownBuffers().first, buffer);
		EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 0);
		EXPECT_EQ(GSConfig.UpscaleMultiplier, 1.0f);
		EXPECT_FALSE(GSConfig.LsfgEnabled);
		EXPECT_EQ(GSConfig.UserHacks_HalfPixelOffset, GSHalfPixelOffset::Native);
		VMManager::SetLimiterMode(LimiterModeType::Nominal);
		GSPace::OnShutdown();
	}
	EmuConfig.Speedhacks.DynamicPacing = pacing;

	VMManager::SetLimiterMode(LimiterModeType::Unlimited);
	EmuConfig.GS.UpscaleMultiplier = 1.5f;
	MTGS::ApplySettings();
	MTGS::WaitGS(false);
	EXPECT_EQ(GSConfig.UpscaleMultiplier, 1.0f);
	VMManager::SetLimiterMode(LimiterModeType::Nominal);
	MTGS::WaitGS(false);
	EXPECT_EQ(GSConfig.UpscaleMultiplier, 1.5f);
	EXPECT_TRUE(GSConfig.LsfgEnabled);

	EmuConfig.GS = saved;
	VMManager::Internal::SetStateForTests(state);
	VMManager::Internal::SetLimiterForTests(mode, speed);
}

TEST_F(VsyncPacket, ATransferMarkDoesNotSendTheNextFieldBeforeItsSwap)
{
	const bool pacing = EmuConfig.Speedhacks.DynamicPacing;
	const auto mode = VMManager::GetLimiterMode();
	const float speed = VMManager::GetTargetSpeed();
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f);
	EmuConfig.Speedhacks.DynamicPacing = true;
	GSPace::OnBoot();
	EXPECT_TRUE(GSPace::PacingOn());

	const int unread_before = gifUnit.gifPath[GIF_PATH_3].readAmount.load();
	SendData();
	MTGS::PostVsyncStart(true);
	MTGS::SendPaceMark(1);
	MTGS::PaceWake();
	for (int i = 0; i < 100 && !GSPace::PassedMarkForTest(); i++)
		Settle();
	EXPECT_EQ(GSPace::PassedMarkForTest(), 1u);
	EXPECT_EQ(gifUnit.gifPath[GIF_PATH_3].readAmount.load(), unread_before);
	EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 1);
	EXPECT_EQ(ShownBuffers().first, 0u);

	Write(GS_DISPFB1, 0x80);
	SendData();
	MTGS::WaitGS(false);
	EXPECT_EQ(ShownBuffers().first, 0x80u);
	EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 0);
	GSPace::OnShutdown();
	EmuConfig.Speedhacks.DynamicPacing = pacing;
	VMManager::Internal::SetLimiterForTests(mode, speed);
}

TEST_F(VsyncPacket, PacketEndingAtTheRingBoundaryKeepsThePreviousDisplayRegisters)
{
	EmuConfig.GS.VsyncQueueSize = 2;
	MTGS::PostVsyncStart(false);
	MTGS::WaitGS(false);
	ASSERT_TRUE(g_gs_renderer->m_regs->PMODE.EN1);

	// Leave one slot for the callback, one for the tag, fifteen for display
	// registers and the final slot for CSR, IMR and SIGLBLID.
	const u32 fill = (MTGS::RingBufferSize - 18 - MTGS::WritePositionForTest()) & MTGS::RingBufferMask;
	for (u32 i = 0; i < fill; ++i)
		SendData();
	MTGS::WaitGS(false);
	ASSERT_EQ(MTGS::WritePositionForTest(), MTGS::RingBufferSize - 18);

	// Observe the worker's current registers after the EE writes the packet
	// but before the worker consumes it. PMODE follows the ring in memory.
	std::atomic<bool> ready{false};
	std::atomic<bool> enabled{false};
	MTGS::RunOnGSThread([&]() {
		while (!ready.load(std::memory_order_acquire))
			std::this_thread::yield();
		enabled = g_gs_renderer->m_regs->PMODE.EN1;
	});
	MTGS::PostVsyncStart(false);
	ready.store(true, std::memory_order_release);
	MTGS::WaitGS(false);
	EXPECT_TRUE(enabled.load());
	EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 0);
}
#endif

TEST_F(VsyncPacket, ZeroQueueWaitsForEarlierWorkWithoutSendingTheDeferredField)
{
	EmuConfig.GS.VsyncQueueSize = 0;
	for (int i = 0; i < 8; ++i)
	{
		MTGS::PostVsyncStart(true);
		EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 1);
		MTGS::PostVsyncStart(false);
		EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 0);
	}
	MTGS::PostVsyncStart(true);
	MTGS::WaitForClose();
	EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 0);
}

TEST_F(VsyncPacket, GoesAtOnceWhenItMayNotWait)
{
	MTGS::PostVsyncStart(false);
	Write(GS_DISPFB1, 0x80);
	MTGS::WaitGS(false);
	EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 0);
	EXPECT_EQ(ShownBuffers().first, 0x10u);
}

TEST_F(VsyncPacket, GoesBeforeADrain)
{
	MTGS::PostVsyncStart(true);
	MTGS::WaitGS(false);
	EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 0);
	EXPECT_EQ(ShownBuffers().first, 0x10u);
}

TEST_F(VsyncPacket, GoesBeforeASavestate)
{
	MTGS::PostVsyncStart(true);
	freezeData fd = {};
	MTGS::FreezeData data = {&fd, 0};
	MTGS::Freeze(FreezeAction::Size, data);
	EXPECT_EQ(data.retval, 0);
	EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 0);
	EXPECT_EQ(ShownBuffers().first, 0x10u);
}

// CSR.RESET clears the registers: the packet has those of before.
TEST_F(VsyncPacket, GoesBeforeTheGameResetsTheGS)
{
	MTGS::PostVsyncStart(true);
	gsWrite64_page_01(GS_CSR, 0x200);
	MTGS::WaitGS(false);
	EXPECT_EQ(ShownBuffers().first, 0x10u);
}

TEST_F(VsyncPacket, IsForgottenWithTheRing)
{
	MTGS::PostVsyncStart(true);
	MTGS::ResetGS(true);
	MTGS::WaitGS(false);
	EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 0);
	EXPECT_EQ(ShownBuffers().first, 0u);
}

TEST_F(VsyncPacket, AFieldWithNoDataGoesAtTheNextVblank)
{
	MTGS::PostVsyncStart(true);
	Write(GS_DISPFB1, 0x80);
	MTGS::PostVsyncStart(true);
	Write(GS_DISPFB1, 0x10);
	Settle();
	EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 1);
	EXPECT_EQ(ShownBuffers().first, 0x80u);
}

TEST_F(VsyncPacket, MovieKeepsTheCompletedPictureAcrossTemporaryDisplayWrites)
{
	const bool was_playing = std::exchange(FMVstarted, true);
	const bool advanced = EmuConfig.GS.AdvancedFrameDisplay;
	EmuConfig.GS.AdvancedFrameDisplay = false;
	Write(GS_PMODE, 2);
	Write(GS_DISPFB2, 120);

	// The movie uses one buffer. The game's vblank handler also selects a gameplay
	// buffer while it uploads the next picture, then restores the movie buffer.
	for (int i = 0; i < 4; i++)
	{
		gsPostVsyncStart();
		Write(GS_DISPFB2, 232);
		if (i & 1)
			gsVblankEnd();
		SendData();
		Write(GS_DISPFB2, 120);
		MTGS::WaitGS(false);
		EXPECT_EQ(ShownBuffers().second, 120u);
		EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 0);
	}

	FMVstarted = false;
	gsPostVsyncStart();
	Write(GS_DISPFB2, 232);
	SendData();
	MTGS::WaitGS(false);
	EXPECT_EQ(ShownBuffers().second, 232u);
	EmuConfig.GS.AdvancedFrameDisplay = advanced;
	FMVstarted = was_playing;
}

// A swap in the vblank handler and nothing sent: the packet goes when the vblank ends. Without a swap it waits on.
TEST_F(VsyncPacket, GoesAtTheVblankEndAfterARegisterWrite)
{
	gsPostVsyncStart();
	gsVblankEnd();
	Settle();
	EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 1);

	Write(GS_DISPFB1, 0x80);
	gsVblankEnd();
	Settle();
	EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 0);
	EXPECT_EQ(ShownBuffers().first, 0x80u);
}

// A swap that missed its field's packet does not send the next one early: that would miss the next swap too.
TEST_F(VsyncPacket, ALateSwapDoesNotHurryTheNextPacket)
{
	gsPostVsyncStart();
	SendData();
	gsVblankEnd();
	Write(GS_DISPFB1, 0x80);

	gsPostVsyncStart();
	gsVblankEnd();
	Settle();
	EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 1);
	Write(GS_DISPFB1, 0x100);
	SendData();
	MTGS::WaitGS(false);
	EXPECT_EQ(ShownBuffers().first, 0x100u);
}

// After the vblank, a swap is the next field's.
TEST_F(VsyncPacket, ASwapAfterThePacketAndTheVblankIsInTheNextOne)
{
	MTGS::PostVsyncStart(true);
	SendData();
	MTGS::VblankEnd();
	Write(GS_DISPFB1, 0x80);
	SendData();
	MTGS::WaitGS(false);
	EXPECT_EQ(ShownBuffers().first, 0x10u);
	MTGS::PostVsyncStart(true);
	SendData();
	MTGS::WaitGS(false);
	EXPECT_EQ(ShownBuffers().first, 0x80u);
}

// The EE can wait for the GS thread inside the vblank, for a readback, a full ring or the host. The GS thread does not
// wait for the vblank's end, so nothing stalls, and the field still gets what the handler writes after the wait.
TEST_F(VsyncPacket, AWaitInTheVblankLeavesTheFieldItsRegisters)
{
	gsPostVsyncStart();
	Write(GS_PMODE, 2);
	SendData();
	MTGS::WaitGS(false);
	EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 0);
	Write(GS_PMODE, 3);
	Write(GS_DISPFB1, 0x80);
	Write(GS_DISPFB2, 0x80);
	gsVblankEnd();
	MTGS::WaitGS(false);
	EXPECT_EQ(ShownBuffers(), std::make_pair(0x80u, 0x80u));
	EXPECT_EQ(g_gs_renderer->m_regs->PMODE.EN1, 1u);
}

// The vblank handler turns a circuit off, clears a buffer, then swaps, all before the vblank ends. The scanout that
// follows the vblank shows the swap; the transfer between the writes does not end the field's registers.
TEST_F(VsyncPacket, ASwapInTheVblankAfterATransferIsInItsField)
{
	gsPostVsyncStart();
	Write(GS_PMODE, 2);
	SendData();
	Write(GS_PMODE, 3);
	Write(GS_DISPFB1, 0x80);
	Write(GS_DISPFB2, 0x80);
	gsVblankEnd();
	MTGS::WaitGS(false);
	EXPECT_EQ(ShownBuffers(), std::make_pair(0x80u, 0x80u));
	EXPECT_EQ(g_gs_renderer->m_regs->PMODE.EN1, 1u);
}

// The GS thread takes the registers of the vblank end at the first packet end after the EE got there, before the
// command that brings them in order, which comes after everything the game sent in the vblank.
TEST_F(VsyncPacket, TheVblankEndReachesTheFieldBeforeItsCommand)
{
	std::atomic<bool> gate{false};
	MTGS::RunOnGSThread([&gate]() {
		while (!gate.load(std::memory_order_acquire))
			std::this_thread::yield();
	});
	gsPostVsyncStart();
	Write(GS_PMODE, 2);
	SendData();
	u32 seen = 0;
	MTGS::RunOnGSThread([&seen]() { seen = g_gs_renderer->m_regs->DISP[0].DISPFB.FBP; });
	Write(GS_PMODE, 3);
	Write(GS_DISPFB1, 0x80);
	Write(GS_DISPFB2, 0x80);
	gsVblankEnd();
	gate.store(true, std::memory_order_release);
	MTGS::WaitGS(false);
	EXPECT_EQ(seen, 0x80u);
	EXPECT_EQ(ShownBuffers(), std::make_pair(0x80u, 0x80u));
}

// A game that does not wait for the vblank draws a picture and swaps inside it. The GS thread is behind the EE: the
// field keeps the buffer of its packet until the picture is drawn, and has the new one from there on, before the command.
TEST_F(VsyncPacket, TheVblankEndWaitsForTheDataBeforeTheSwap)
{
	const auto shown = []() { return g_gs_renderer->m_regs->DISP[0].DISPFB.FBP; };
	std::atomic<bool> gate{false};
	MTGS::RunOnGSThread([&gate]() {
		while (!gate.load(std::memory_order_acquire))
			std::this_thread::yield();
	});
	gsPostVsyncStart();
	SendData();
	u32 half_drawn = 0, drawn = 0, next = 0;
	MTGS::RunOnGSThread([&]() { half_drawn = shown(); });
	SendData();
	MTGS::RunOnGSThread([&]() { drawn = shown(); });
	Write(GS_DISPFB1, 0x80);
	Write(GS_DISPFB2, 0x80);
	SendData(); // the start of the picture after it
	MTGS::RunOnGSThread([&]() { next = shown(); });
	gsVblankEnd();
	gate.store(true, std::memory_order_release);
	MTGS::WaitGS(false);
	EXPECT_EQ(half_drawn, 0x10u);
	EXPECT_EQ(drawn, 0x80u);
	EXPECT_EQ(next, 0x80u);
	EXPECT_EQ(ShownBuffers(), std::make_pair(0x80u, 0x80u));
}

#ifdef PCSX2_RECOMPILER_TESTS
// A handler that sends its data and then writes PMODE: the field has a register write, as with the write before the data,
// once, and the next field has none.
TEST_F(VsyncPacket, AWriteAfterTheDataInTheVblankCountsForItsField)
{
	const auto fields_written = []() {
		MTGS::WaitGS(false);
		return PerformanceMetrics::GetRegisterWriteFieldsForTest();
	};
	const auto run_field = [](bool before, bool after) {
		MTGS::PostVsyncStart(true);
		if (before)
			Write(GS_PMODE, 2);
		SendData();
		if (after)
			Write(GS_PMODE, 3);
		MTGS::VblankEnd();
	};
	for (const auto& [before, after] : {std::pair{true, false}, std::pair{false, true}, std::pair{true, true}, std::pair{false, false}})
	{
		SCOPED_TRACE(testing::Message() << before << after);
		const u64 start = fields_written();
		run_field(before, after);
		EXPECT_EQ(fields_written() - start, (before || after) ? 1u : 0u);
		run_field(false, false);
		EXPECT_EQ(fields_written() - start, (before || after) ? 1u : 0u);
	}
}

// The speed counts each field once as the EE passes it: a packet sent at once, one that waits for the field's data, and
// one that goes with the next field's.
TEST_F(VsyncPacket, EachFieldCountsOnceForTheSpeed)
{
	const u64 start = PerformanceMetrics::GetFieldsPassedForTest();
	MTGS::PostVsyncStart(false);
	MTGS::PostVsyncStart(true);
	SendData();
	MTGS::PostVsyncStart(true);
	MTGS::PostVsyncStart(true);
	SendData();
	MTGS::WaitGS(false);
	EXPECT_EQ(PerformanceMetrics::GetFieldsPassedForTest() - start, 4u);
}
#endif

// The GS thread is a field behind: the EE has ended the next vblank too before the GS thread reaches the first field's
// packet. Each field still takes its own vblank end at its packet, not with its command.
TEST_F(VsyncPacket, AGSThreadAFieldBehindTakesEachVblankEndBeforeItsCommand)
{
	std::atomic<bool> gate{false};
	MTGS::RunOnGSThread([&gate]() {
		while (!gate.load(std::memory_order_acquire))
			std::this_thread::yield();
	});
	u32 seen[2] = {};
	for (u32 i = 0; i < 2; i++)
	{
		gsPostVsyncStart();
		Write(GS_PMODE, 2);
		SendData();
		MTGS::RunOnGSThread([&seen, i]() { seen[i] = g_gs_renderer->m_regs->DISP[0].DISPFB.FBP; });
		Write(GS_PMODE, 3);
		Write(GS_DISPFB1, i ? 0x100 : 0x80);
		gsVblankEnd();
	}
	gate.store(true, std::memory_order_release);
	MTGS::WaitGS(false);
	EXPECT_EQ(seen[0], 0x80u);
	EXPECT_EQ(seen[1], 0x100u);
}

// Duplicate skipping keeps the fields with a new picture, and every fourth field of a picture that stays. Frame Skip N
// presents one in every N + 1 of those, whatever the game's frame rate and whichever field it starts on.
TEST_F(VsyncPacket, FrameSkipCountsOnlyTheFieldsDuplicateSkippingKeeps)
{
	const u64 display = (2559ull << 32) | (447ull << 44) | (3ull << 23);
	gsWrite64_page_00(GS_DISPLAY1, display);
	gsWrite64_page_00(GS_DISPLAY2, display);
	MTGS::RunOnGSThread([]() { GSConfig.SkipDuplicateFrames = true; });

	u32 shown = 0;
	const auto run_field = [&shown](bool new_picture) {
		if (new_picture)
		{
			shown ^= 140;
			Write(GS_DISPFB1, (10 << 9) | shown); // 640 pixels wide, 32 bits
			Write(GS_DISPFB2, (10 << 9) | shown);
		}
		MTGS::PostVsyncStart(false);
	};

	// A field is told from a repeat once the statistics have seen the game swap buffers, which takes half a second.
	const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(10);
	while (PerformanceMetrics::GetInternalFPSMethod() != PerformanceMetrics::InternalFPSMethod::GSPrivilegedRegister)
	{
		ASSERT_LT(std::chrono::steady_clock::now(), give_up);
		run_field(true);
		MTGS::WaitGS(false);
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	}

	constexpr int kept = 60; // whole rounds of every setting
	constexpr int stays = 0;
	for (const int fields_a_picture : {1, 2, 3, 4, stays})
	{
		const int period = (fields_a_picture == stays) ? 4 : fields_a_picture;
		const auto run_fields = [&](int first, int count) {
			for (int i = first; i < first + count; i++)
				run_field(i == 0 || (fields_a_picture != stays && i % fields_a_picture == 0));
			MTGS::WaitGS(false);
		};
		for (int frame_skip = 0; frame_skip <= 5; frame_skip++)
		{
			for (int before = 1; before <= period; before++)
			{
				GSSetManualFrameSkip(0);
				run_fields(0, before);
				GSSetManualFrameSkip(frame_skip);
				const int start = g_perfmon.GetFrame(); // counts presents
				run_fields(before, kept * period);
				EXPECT_EQ(g_perfmon.GetFrame() - start, kept / (frame_skip + 1))
					<< fields_a_picture << " fields a picture, Frame Skip " << frame_skip << " set after " << before;
			}
		}
	}
	GSSetManualFrameSkip(0);
}

TEST_F(VsyncPacket, ReportsARegisterWriteOnce)
{
	EXPECT_FALSE(gsTakeRegistersWritten());
	Write(GS_DISPFB1, 0x10);
	EXPECT_TRUE(gsTakeRegistersWritten());
	EXPECT_FALSE(gsTakeRegistersWritten());
}

#ifdef PCSX2_RECOMPILER_TESTS
// CSR's FIELD changes a few scanlines after the vblank starts. A packet that goes before that has the new value already.
TEST_F(VsyncPacket, HasTheFieldOfTheNextScanout)
{
	const auto shown_field = []() {
		MTGS::WaitGS(false);
		return static_cast<u32>(g_gs_renderer->m_regs->CSR.U32[0] >> 13) & 1;
	};
	const auto field = []() { return (GSCSRr >> 13) & 1; };

	// Interlaced: the field alternates.
	*(u32*)PS2GS_BASE(GS_SMODE1) = 0x4000;
	*(u32*)PS2GS_BASE(GS_SYNCV) = 1;
	for (int i = 0; i < 4; i++)
	{
		SCOPED_TRACE(i);
		const u32 before = field();
		SetFieldSwapDueForTest(true);
		MTGS::PostVsyncStart(true);
		if (i & 1)
		{
			CSRreg.SwapField();
			SetFieldSwapDueForTest(false);
		}
		EXPECT_EQ(shown_field(), before ^ 1);
		if (!(i & 1))
			CSRreg.SwapField();
	}

	// Progressive: it is always 1.
	*(u32*)PS2GS_BASE(GS_SMODE1) = 0;
	for (int i = 0; i < 2; i++)
	{
		SetFieldSwapDueForTest(true);
		MTGS::PostVsyncStart(true);
		EXPECT_EQ(shown_field(), 1u);
		CSRreg.SwapField();
	}
	SetFieldSwapDueForTest(false);
}

// A packet that goes before the game's swap has the picture of the field before. Where a buffer holds a single field, it
// keeps the FIELD it was drawn for. A swap after the packet but inside the vblank is the field's own.
TEST_F(VsyncPacket, APictureOfASingleFieldKeepsItsField)
{
	const auto field = []() { return (GSCSRr >> 13) & 1; };
	u32 buffer = 0x10;
	enum class Swap
	{
		BeforeData,
		InTheVblank,
		Late,
	};
	const auto run_field = [&](Swap swap, bool csr_first, bool swaps = true) {
		SetFieldSwapDueForTest(true);
		MTGS::PostVsyncStart(true);
		if (csr_first)
		{
			CSRreg.SwapField();
			SetFieldSwapDueForTest(false);
		}
		if (swaps)
			buffer ^= 0x90;
		if (swap == Swap::BeforeData)
			Write(GS_DISPFB1, buffer);
		SendData();
		if (swap == Swap::Late)
			MTGS::VblankEnd();
		if (swap != Swap::BeforeData)
			Write(GS_DISPFB1, buffer);
		if (!csr_first)
		{
			CSRreg.SwapField();
			SetFieldSwapDueForTest(false);
		}
		MTGS::VblankEnd();
		MTGS::WaitGS(false);
		return static_cast<u32>(g_gs_renderer->m_regs->CSR.U32[0] >> 13) & 1;
	};

	*(u32*)PS2GS_BASE(GS_SMODE1) = 0x4000;
	*(u32*)PS2GS_BASE(GS_SYNCV) = 1;
	for (const bool csr_first : {false, true})
	{
		SCOPED_TRACE(csr_first);
		*(u32*)PS2GS_BASE(GS_SMODE2) = 3; // interlaced, a field in each buffer
		u32 before = field();
		EXPECT_EQ(run_field(Swap::BeforeData, csr_first), before ^ 1);
		run_field(Swap::Late, csr_first); // the first swap that is late is not foreseen
		for (int i = 0; i < 4; i++)
		{
			before = field();
			EXPECT_EQ(run_field(Swap::Late, csr_first), before) << i;
		}
		before = field();
		EXPECT_EQ(run_field(Swap::BeforeData, csr_first), before ^ 1);

		// One late swap and none after it, as when a game starts to copy: that one picture, and no other.
		run_field(Swap::Late, csr_first);
		before = field();
		EXPECT_EQ(run_field(Swap::Late, csr_first, false), before);
		for (int i = 0; i < 4; i++)
		{
			before = field();
			EXPECT_EQ(run_field(Swap::Late, csr_first, false), before ^ 1) << i;
		}

		// Swaps written after the data but inside the vblank: each picture is shown in its field, as a swap before the data.
		for (int i = 0; i < 4; i++)
		{
			before = field();
			EXPECT_EQ(run_field(Swap::InTheVblank, csr_first), before ^ 1) << i;
		}

		// The same right after a late swap: the packet went before the swap, with the FIELD of a late one, and the
		// vblank end puts it right.
		run_field(Swap::Late, csr_first);
		for (int i = 0; i < 2; i++)
		{
			before = field();
			EXPECT_EQ(run_field(Swap::InTheVblank, csr_first), before ^ 1) << i;
		}

		// Both fields in each buffer: any FIELD goes with any of them, and it alternates.
		*(u32*)PS2GS_BASE(GS_SMODE2) = 1;
		for (int i = 0; i < 4; i++)
		{
			before = field();
			EXPECT_EQ(run_field(Swap::Late, csr_first), before ^ 1) << i;
		}
	}
	SetFieldSwapDueForTest(false);
}
#endif

// A field that waits for its copy keeps its place in the queue until the copy is shown or the game draws something else.
TEST_F(VsyncPacket, CountsUntilTheCopyIsShown)
{
	Write(GS_DISPFB1, 10 << 9); // 640 pixels wide, 32 bits
	Write(GS_DISPFB2, 10 << 9);
	const u64 display = (2559ull << 32) | (447ull << 44) | (3ull << 23);
	gsWrite64_page_00(GS_DISPLAY1, display);
	gsWrite64_page_00(GS_DISPLAY2, display);

	const auto draw = [](u32 fbp) {
		GIFRegFRAME frame = {};
		frame.FBP = fbp;
		frame.FBW = 10;
		GSNoteDraw(frame, GSVector4i(0, 0, 640, 448), true, PSMCT32);
	};
	EmuConfig.GS.VsyncQueueSize = 2;
	int counts[3][3] = {};
	const auto field = [&](bool copy, int* count, bool may_wait = true) {
		// Keep the ring from draining between the field and its draws.
		std::atomic<bool> queued{false};
		MTGS::RunOnGSThread([&queued]() {
			while (!queued.load(std::memory_order_acquire))
				std::this_thread::yield();
		});
		MTGS::PostVsyncStart(may_wait);
		MTGS::SendVsync();
		MTGS::RunOnGSThread([&draw, copy, count]() {
			count[0] = MTGS::GetCurrentVsyncQueueSize();
			if (copy)
				draw(0);
			count[1] = MTGS::GetCurrentVsyncQueueSize();
			draw(140);
			count[2] = MTGS::GetCurrentVsyncQueueSize();
		});
		queued.store(true, std::memory_order_release);
		MTGS::WaitGS(false);
	};
	field(true, counts[0]); // the first copy is not expected: shown at the packet
	field(true, counts[1]);
	field(false, counts[2]);
	for (const int(&c)[3] : counts)
	{
		const bool waited = &c != &counts[0];
		EXPECT_EQ(c[0], waited);
		EXPECT_EQ(c[1], waited);
		EXPECT_EQ(c[2], 0);
	}
	EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 0);

	// A drain before any draw releases the queue slot even when a copy is expected.
	MTGS::PostVsyncStart(true);
	EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 1);
	MTGS::WaitGS(false);
	EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 0);

	// A packet sent without the wait says so: its field is shown there, whatever the game does.
	for (int i = 0; i < 2; i++)
	{
		int count[3] = {};
		field(true, count, false);
		EXPECT_EQ(count[0], 0) << i;
	}
}

// The last draw of the picture before is still in the vertex buffer when a copying game's field starts. It is not the
// field's own, and the end of the first GIF packet says nothing. Still there at the end of the second, it tells that no
// copy has come, and the field gives up its place in the queue.
TEST_F(VsyncPacket, ADrawFromBeforeThePacketFreesTheQueueAtTheSecondPacketEnd)
{
	Write(GS_DISPFB1, 10 << 9); // 640 pixels wide, 32 bits
	Write(GS_DISPFB2, 10 << 9);
	const u64 display = (2559ull << 32) | (447ull << 44) | (3ull << 23);
	gsWrite64_page_00(GS_DISPLAY1, display);
	gsWrite64_page_00(GS_DISPLAY2, display);
	EmuConfig.GS.VsyncQueueSize = 2;

	// GS thread: a GIF packet with a sprite over the whole buffer, which stays in the vertex buffer until another draw.
	const auto draw = [](u32 fbp) {
		GIFReg frame = {}, scissor = {}, test = {}, zbuf = {}, mode = {}, prim = {}, corner = {};
		frame.FRAME.FBP = fbp;
		frame.FRAME.FBW = 10;
		scissor.SCISSOR.SCAX1 = 639;
		scissor.SCISSOR.SCAY1 = 447;
		test.TEST.ZTE = 1;
		test.TEST.ZTST = ZTST_ALWAYS;
		zbuf.ZBUF.ZMSK = 1;
		mode.PRMODECONT.AC = 1;
		prim.PRIM.PRIM = GS_SPRITE;
		corner.XYZ.X = 640 << 4;
		corner.XYZ.Y = 448 << 4;
		const std::pair<u8, u64> regs[] = {{GIF_A_D_REG_FRAME_1, frame.U64}, {GIF_A_D_REG_SCISSOR_1, scissor.U64},
			{GIF_A_D_REG_TEST_1, test.U64}, {GIF_A_D_REG_ZBUF_1, zbuf.U64}, {GIF_A_D_REG_XYOFFSET_1, 0},
			{GIF_A_D_REG_PRMODECONT, mode.U64}, {GIF_A_D_REG_PRIM, prim.U64}, {GIF_A_D_REG_XYZ2, 0},
			{GIF_A_D_REG_XYZ2, corner.U64}};
		alignas(16) GIFPackedReg packet[1 + std::size(regs)] = {};
		GIFTag tag = {};
		tag.NLOOP = static_cast<u32>(std::size(regs));
		tag.EOP = 1;
		tag.FLG = GIF_FLG_PACKED;
		tag.NREG = 1;
		tag.REGS = GIF_REG_A_D;
		std::memcpy(&packet[0], &tag, sizeof(tag));
		for (size_t i = 0; i < std::size(regs); i++)
		{
			packet[1 + i].A_D.ADDR = regs[i].first;
			packet[1 + i].A_D.DATA = regs[i].second;
		}
		GSgifTransfer(reinterpret_cast<const u8*>(packet), static_cast<u32>(std::size(packet)));
		GSPacketEnd();
	};

	// A game that draws into the buffer on show: its fields wait for a copy.
	for (int i = 0; i < 2; i++)
	{
		MTGS::PostVsyncStart(true);
		SendData();
		MTGS::RunOnGSThread([&draw]() { draw(0); });
		MTGS::WaitGS(false);
	}

	// Keep the ring from draining before all of the field is in it: a drained ring frees the queue too.
	std::atomic<bool> gate{false};
	MTGS::RunOnGSThread([&gate]() {
		while (!gate.load(std::memory_order_acquire))
			std::this_thread::yield();
	});
	int counts[2] = {-1, -1};
	bool pending = false;
	MTGS::RunOnGSThread([&draw]() { draw(140); });
	MTGS::PostVsyncStart(true);
	for (int& count : counts)
	{
		SendData();
		MTGS::RunOnGSThread([&count]() { count = MTGS::GetCurrentVsyncQueueSize(); });
	}
	MTGS::RunOnGSThread([&pending]() { pending = g_gs_renderer->HasPendingDraw(); });
	gate.store(true, std::memory_order_release);
	MTGS::WaitGS(false);
	EXPECT_EQ(counts[0], 1);
	EXPECT_EQ(counts[1], 0);
	EXPECT_TRUE(pending);
}

// The EE stops at a vblank while `size` packets are unfinished, the one that waits included.
TEST_F(VsyncPacket, TheQueueIsAsDeepAsItWas)
{
	for (const int size : {0, 1, 2, 3})
	{
		SCOPED_TRACE(size);
		EmuConfig.GS.VsyncQueueSize = size;

		std::atomic<bool> gate{false};
		MTGS::RunOnGSThread([&gate]() {
			while (!gate.load(std::memory_order_acquire))
				std::this_thread::yield();
		});
		for (int i = 0; i < size; i++)
		{
			MTGS::PostVsyncStart(true);
			SendData();
		}
		EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), size);

		std::atomic<bool> opened{false};
		std::thread opener([&]() {
			Settle();
			opened.store(true, std::memory_order_release);
			gate.store(true, std::memory_order_release);
		});
		MTGS::PostVsyncStart(true);
		EXPECT_TRUE(opened.load(std::memory_order_acquire));
		opener.join();
		MTGS::WaitGS(false);
		EXPECT_EQ(MTGS::GetCurrentVsyncQueueSize(), 0);
	}
}

#ifdef PCSX2_RECOMPILER_TESTS
namespace
{
	// The test's own thread is the CPU thread here. A task another thread hands it waits for RunCpuThreadTasks().
	class PostedCall : public VsyncPacket
	{
	protected:
		void SetUp() override
		{
			VsyncPacket::SetUp();
			StubHost::TakeCpuThreadTasks();
			VMManager::Internal::SetCPUThreadForTests(true);
		}

		void TearDown() override
		{
			VMManager::Internal::SetCPUThreadForTests(false);
			StubHost::TakeCpuThreadTasks();
			VsyncPacket::TearDown();
		}

		static void RunCpuThreadTasks()
		{
			for (const StubHost::CpuThreadTask& task : StubHost::TakeCpuThreadTasks())
			{
				EXPECT_FALSE(task.block) << "the thread that posted would wait for the CPU thread";
				task.function();
			}
		}
	};
} // namespace

// Workers post while the CPU thread fills the ring with game data and calls of its own.
TEST_F(PostedCall, FromOtherThreadsAllArriveInOrder)
{
	constexpr int THREADS = 3;
	constexpr int CALLS = 2000;
	const int unread_before = gifUnit.gifPath[GIF_PATH_3].readAmount.load();
	// Written on the GS thread.
	int arrived[THREADS] = {};
	int out_of_order = 0;
	int own = 0;

	std::atomic<int> posting{THREADS};
	std::vector<std::thread> workers;
	for (int thread = 0; thread < THREADS; thread++)
	{
		workers.emplace_back([&, thread]() {
			for (int i = 0; i < CALLS; i++)
			{
				MTGS::RunOnGSThread([&, thread, i]() {
					out_of_order += (arrived[thread] != i);
					arrived[thread]++;
				});
			}
			posting.fetch_sub(1);
		});
	}

	int own_posted = 0;
	while (posting.load() != 0)
	{
		SendData();
		MTGS::RunOnGSThread([&own]() { own++; });
		own_posted++;
		RunCpuThreadTasks();
	}
	for (std::thread& worker : workers)
		worker.join();
	RunCpuThreadTasks();
	MTGS::WaitGS(false);

	for (const int count : arrived)
		EXPECT_EQ(count, CALLS);
	EXPECT_EQ(out_of_order, 0);
	EXPECT_EQ(own, own_posted);
	EXPECT_EQ(gifUnit.gifPath[GIF_PATH_3].readAmount.load(), unread_before);
}

// A page posts what has to wait until it is no longer being drawn.
TEST_F(PostedCall, FromTheGSThreadRunsAfterTheCallThatPostedIt)
{
	bool posting = false;
	bool ran = false;
	bool ran_inside = false;
	u32 moved = 0;
	MTGS::RunOnGSThread([&]() {
		posting = true;
		const u32 before = MTGS::WritePositionForTest();
		MTGS::RunOnGSThread([&]() {
			ran = true;
			ran_inside = posting;
		});
		moved = MTGS::WritePositionForTest() - before;
		posting = false;
	});
	MTGS::WaitGS(false);
	EXPECT_EQ(moved, 0u) << "the GS thread wrote to the ring";
	EXPECT_FALSE(ran);

	RunCpuThreadTasks();
	MTGS::WaitGS(false);
	EXPECT_TRUE(ran);
	EXPECT_FALSE(ran_inside);
}

TEST_F(PostedCall, FromAnotherThreadIsDroppedOnceTheGSIsClosed)
{
	const auto held = std::make_shared<int>();
	bool ran = false;
	const auto post = [&]() {
		std::thread([&]() { MTGS::RunOnGSThread([&ran, held]() { ran = true; }); }).join();
	};
	post(); // the CPU thread closes the GS before it gets to this one
	MTGS::WaitForClose();
	post();
	RunCpuThreadTasks();
	EXPECT_EQ(held.use_count(), 1);

	ASSERT_TRUE(MTGS::WaitForOpen());
	MTGS::WaitGS(false);
	EXPECT_FALSE(ran);
}

// The CPU thread's own calls go into the ring at once, and wait there for the GS to open.
TEST_F(PostedCall, FromTheCpuThreadWaitsForTheGSToOpen)
{
	MTGS::WaitForClose();
	bool ran = false;
	MTGS::RunOnGSThread([&ran]() { ran = true; });
	EXPECT_TRUE(StubHost::TakeCpuThreadTasks().empty());

	ASSERT_TRUE(MTGS::WaitForOpen());
	MTGS::WaitGS(false);
	EXPECT_TRUE(ran);
}
#endif

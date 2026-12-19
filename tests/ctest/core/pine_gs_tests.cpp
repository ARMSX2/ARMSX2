// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineGS.h"
#include "DebugTools/Debug.h"
#include "DebugTools/PineMachine.h"
#include "DebugTools/PineRegister.h"
#include "Counters.h"
#include "GS.h"
#include "Gif_Unit.h"
#include "Hw.h"
#include "MTVU.h"
#include "VMManager.h"

#include <gtest/gtest.h>

#include <cstring>

#ifdef PCSX2_RECOMPILER_TESTS
namespace
{
	class PineGSTest : public ::testing::Test
	{
	protected:
		const VMState m_state = VMManager::GetState();
		std::array<u8, Ps2MemSize::GSregs> m_saved;

		void SetUp() override
		{
			std::memcpy(m_saved.data(), PS2MEM_GS, m_saved.size());
			VMManager::Internal::SetStateForTests(VMState::Paused);
			PineDebug::Reset();
			PineDebug::AdoptPausedVM();
		}

		void TearDown() override
		{
			PineDebug::Reset();
			VMManager::Internal::SetStateForTests(m_state);
			std::memcpy(PS2MEM_GS, m_saved.data(), m_saved.size());
		}
	};

	TEST_F(PineGSTest, RequiresOwnedPause)
	{
		EXPECT_EQ(PineGS::Capture().unavailable, nullptr);
		VMManager::Internal::SetStateForTests(VMState::Running);
		EXPECT_STREQ(PineGS::Capture().unavailable, "running");
		VMManager::Internal::SetStateForTests(VMState::Paused);
		PineDebug::Reset();
		EXPECT_STREQ(PineGS::Capture().unavailable, "unowned");
	}

	TEST_F(PineGSTest, AllPrivilegedSlotsMatchTheDebuggerWithoutPadding)
	{
		auto& debug = DebugInterface::get(BREAKPOINT_EE);
		std::memset(PS2MEM_GS, 0xa5, Ps2MemSize::GSregs);
		constexpr u64 pattern = 0xfedcba9876543200ULL;
		for (u32 i = 0; i < std::size(R5900::GS_REG_PRIV_ADDR); i++)
			gsWrite64_generic(GS_PMODE | R5900::GS_REG_PRIV_ADDR[i], pattern + i);

		std::array<u8, Ps2MemSize::GSregs> before;
		std::memcpy(before.data(), PS2MEM_GS, before.size());
		const auto snapshot = PineGS::Capture();
		ASSERT_EQ(snapshot.unavailable, nullptr);
		ASSERT_EQ(snapshot.values.size(), debug.getRegisterCount(EECAT_GSPRIV));
		EXPECT_EQ(debug.getRegisterSize(EECAT_GSPRIV), 64);
		for (u32 i = 0; i < snapshot.values.size(); i++)
		{
			SCOPED_TRACE(i);
			const auto id = PineRegister::Id(BREAKPOINT_EE, "GS", i);
			ASSERT_TRUE(id);
			const auto info = PineRegister::Describe(BREAKPOINT_EE, *id);
			EXPECT_STREQ(info.name, debug.getRegisterName(EECAT_GSPRIV, i));
			EXPECT_EQ(info.bits, 64u);
			EXPECT_STREQ(info.reason, "mmio");
			EXPECT_EQ(snapshot.values[i].lo, pattern + i);
			EXPECT_EQ(snapshot.values[i].lo, debug.getRegister(EECAT_GSPRIV, i).lo);
			EXPECT_EQ(snapshot.values[i].hi, 0u);
			EXPECT_FALSE(PineRegister::Id(BREAKPOINT_IOP, "GS", i));
			const std::array<u8, 8> bytes{};
			EXPECT_FALSE(PineRegister::Store(BREAKPOINT_EE, *id, bytes));
		}
		EXPECT_EQ(std::memcmp(before.data(), PS2MEM_GS, before.size()), 0);
	}

	TEST_F(PineGSTest, PreservesCurrentFieldWhenNextVsyncWouldFlipIt)
	{
		gsWrite64_generic(GS_SMODE1, 0x4000);
		gsWrite64_generic(GS_SYNCV, 1);
		gsWrite64_generic(GS_CSR, 0x1122334455660003ULL);
		const bool saved_due = rcntGetNextFieldCSR(false) != CSRreg._u32;
		SetFieldSwapDueForTest(true);
		const auto snapshot = PineGS::Capture();
		const u32 next = rcntGetNextFieldCSR(false);
		SetFieldSwapDueForTest(saved_due);
		ASSERT_EQ(snapshot.unavailable, nullptr);
		EXPECT_EQ(snapshot.values[15].lo, 0x1122334455660003ULL);
		EXPECT_EQ(next, 0x55662003u);
		EXPECT_EQ(CSRreg._u64, snapshot.values[15].lo);

		CSRreg.SwapField();
		const auto after = PineGS::Capture();
		EXPECT_EQ(after.values[15].lo, 0x1122334455662003ULL);
		EXPECT_EQ(snapshot.values[15].lo, 0x1122334455660003ULL);
	}

	TEST_F(PineGSTest, PendingSignalsAndFinishStayPending)
	{
		gsWrite64_generic(GS_CSR, 1);
		gsWrite64_generic(GS_SIGLBLID, 0x1122334455667788ULL);
		const auto signal = gifUnit.gsSIGNAL;
		const auto finish = gifUnit.gsFINISH;
		gifUnit.gsSIGNAL = {{0x1234, UINT32_MAX}, true};
		gifUnit.gsFINISH = {false, true};
		constexpr u32 flags = VU_Thread::InterruptFlagSignal | VU_Thread::InterruptFlagLabel | VU_Thread::InterruptFlagFinish;
		const auto previous = vu1Thread.mtvuInterrupts.exchange(flags);
		const auto label = vu1Thread.gsLabel.exchange(0xffffffff0000abcdULL);

		const auto snapshot = PineGS::Capture();
		EXPECT_EQ(vu1Thread.mtvuInterrupts.exchange(previous), flags);
		EXPECT_EQ(vu1Thread.gsLabel.exchange(label), 0xffffffff0000abcdULL);
		EXPECT_TRUE(gifUnit.gsSIGNAL.queued);
		EXPECT_EQ(gifUnit.gsSIGNAL.data[0], 0x1234u);
		EXPECT_TRUE(gifUnit.gsFINISH.gsFINISHPending);
		EXPECT_FALSE(gifUnit.gsFINISH.gsFINISHFired);
		gifUnit.gsSIGNAL = signal;
		gifUnit.gsFINISH = finish;

		ASSERT_EQ(snapshot.unavailable, nullptr);
		EXPECT_EQ(snapshot.values[15].lo, 1u);
		EXPECT_EQ(snapshot.values[18].lo, 0x1122334455667788ULL);
	}
} // namespace
#endif

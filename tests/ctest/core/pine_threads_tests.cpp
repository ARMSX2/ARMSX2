// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/BiosDebugData.h"
#include "DebugTools/PineRetire.h"
#include "MemoryTypes.h"
#include "VMManager.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstring>
#include <memory>

namespace
{
	class PineThreads : public ::testing::Test
	{
	protected:
		const VMState m_state = VMManager::GetState();
		const BiosDebugInformation m_bios = CurrentBiosInformation;
		EEVM_MemoryAllocMess* const m_ee = eeMem;
		IopVM_MemoryAllocMess* const m_iop = iopMem;
		static constexpr u32 EE_TABLE = 0x18ff8;
		static constexpr u32 IOP_MANAGER = 0x18000;
		static constexpr u32 IOP_THREAD = 0x3000;

		void SetUp() override
		{
			eeMem = new EEVM_MemoryAllocMess;
			iopMem = new IopVM_MemoryAllocMess;
			std::memset(eeMem->Main, 0, 0x30000);
			std::memset(iopMem->Main, 0, Ps2MemSize::ExposedIopRam);
			CurrentBiosInformation = {};
			VMManager::Internal::SetStateForTests(VMState::Paused);
		}

		void TearDown() override
		{
			VMManager::Internal::SetStateForTests(m_state);
			CurrentBiosInformation = m_bios;
			delete eeMem;
			delete iopMem;
			eeMem = m_ee;
			iopMem = m_iop;
		}

		static void Write(u8* memory, u32 address, u32 value)
		{
			std::memcpy(memory + address, &value, sizeof(value));
		}

		static void EEKernel(u32 offset)
		{
			// The signed low half in addiu brings the base back into the preceding page.
			Write(eeMem->Main, offset, ThreadListInstructions[0]);
			Write(eeMem->Main, offset + 20, 0x3c028002);
			Write(eeMem->Main, offset + 24, 0x24429000);
			EEInternalThread current{};
			current.status = static_cast<int>(ThreadStatus::THS_RUN);
			current.entry = 0x100000;
			current.stackMem = 0x120000;
			current.stackSize = 0x4000;
			current.regCtx = 0x121000;
			current.currentPriority = 9;
			std::memcpy(eeMem->Main + EE_TABLE + sizeof(current), &current, sizeof(current));
		}

		static void IOPKernel(u32 offset, u16 version)
		{
			Write(iopMem->Main, offset + 8, version);
			std::memcpy(iopMem->Main + offset + 12, "thbase\0", 8);
			Write(iopMem->Main, offset + 0x20, 0x2000);
			Write(iopMem->Main, 0x2000, 0x3c020002);
			Write(iopMem->Main, 0x2004, 0x24428000);
			Write(iopMem->Main, 0x2008, 0x03e00008);
			Write(iopMem->Main, IOP_MANAGER + (version > 0x101 ? 0x430 : 0x42c), IOP_THREAD);
			Write(iopMem->Main, IOP_THREAD + 8, 0x00017f01);
			Write(iopMem->Main, IOP_THREAD + 0xc, 0x00010001);
			Write(iopMem->Main, IOP_THREAD + 0x10, 0x9000);
			Write(iopMem->Main, IOP_THREAD + 0x38, 0x1000);
			Write(iopMem->Main, IOP_THREAD + 0x3c, 0x8000);
			Write(iopMem->Main, IOP_THREAD + 0x40, 0x2000);
			Write(iopMem->Main, 0x908c, 0x1200);
		}
	};

	TEST_F(PineThreads, ColdEECheckpointIgnoresStaleDiscovery)
	{
		CurrentBiosInformation.eeThreadListAddr = UINT32_MAX;
		EEKernel(0x4000);
		const auto threads = getEEThreads();
		ASSERT_EQ(threads.size(), 1u);
		EXPECT_EQ(threads.front()->TID(), 1u);
		EXPECT_EQ(threads.front()->Priority(), 9u);
		EXPECT_EQ(threads.front()->EntryPoint(), 0x100000u);
		Write(eeMem->Main, 0x4000, 0);
		EXPECT_TRUE(getEEThreads().empty());
	}

	TEST_F(PineThreads, RejectsAmbiguousKernelAndInvalidEEState)
	{
		EEKernel(0x4000);
		EEKernel(0x4100);
		EXPECT_TRUE(getEEThreads().empty());
		Write(eeMem->Main, 0x4100, 0);
		Write(eeMem->Main, EE_TABLE + 8, 0x712);
		EXPECT_TRUE(getEEThreads().empty());
		Write(eeMem->Main, EE_TABLE + 8, 0);
		Write(eeMem->Main, 0x4018, 0x24429003);
		EXPECT_TRUE(getEEThreads().empty());
	}

	TEST_F(PineThreads, ActiveEEIdentityAndSavedFramesRequireDifferentEvidence)
	{
		using namespace PineRetire::Internal;
		EEKernel(0x4000);
		const auto table = LocateTable();
		constexpr u32 sp = 0x123000;
		EEInternalThread other{};
		other.entry = 0x110000;
		other.stackMem = 0x130000;
		other.stackSize = 0x4000;
		other.status = static_cast<int>(ThreadStatus::THS_READY);
		other.regCtx = 0x140000;
		const auto put = [&] { std::memcpy(eeMem->Main + EE_TABLE + 2 * sizeof(other), &other, sizeof(other)); };
		put();
		EXPECT_EQ(CurrentThread(table, sp).id, 1u);
		EXPECT_TRUE(getEEThreads().empty());
		other.regCtx = 0x131000;
		put();
		EXPECT_EQ(getEEThreads().size(), 2u);
		other.status = static_cast<int>(ThreadStatus::THS_RUN);
		put();
		EXPECT_EQ(CurrentThread(table, sp).id, UINT32_MAX);
		EXPECT_TRUE(getEEThreads().empty());
		other.status = static_cast<int>(ThreadStatus::THS_READY);
		put();
		Write(eeMem->Main, EE_TABLE + sizeof(other) + offsetof(EEInternalThread, entry), 0);
		EXPECT_EQ(CurrentThread(table, sp).id, UINT32_MAX);
		EXPECT_TRUE(getEEThreads().empty());
	}

	TEST_F(PineThreads, ColdIOPCheckpointDecodesBothManagerVersions)
	{
		for (const u16 version : {0x101, 0x102})
		{
			std::memset(iopMem->Main, 0, 0x20000);
			IOPKernel(0x100, version);
			CurrentBiosInformation.iopThreadListAddr = 0x1f800000;
			const auto threads = getIOPThreads();
			ASSERT_EQ(threads.size(), 1u);
			EXPECT_EQ(threads.front()->TID(), 1u);
			EXPECT_EQ(threads.front()->PC(), 0x1200u);
			Write(iopMem->Main, 0x120, UINT32_MAX);
			EXPECT_TRUE(getIOPThreads().empty());
		}
	}

	TEST_F(PineThreads, DormantIOPThreadHasNoSavedPc)
	{
		IOPKernel(0x100, 0x102);
		std::memcpy(iopMem->Main + 0x4000, iopMem->Main + IOP_THREAD, 0x44);
		Write(iopMem->Main, IOP_THREAD + 0x24, 0x4000);
		Write(iopMem->Main, 0x4008, 0x00027f01);
		Write(iopMem->Main, 0x400c, 0x10);
		Write(iopMem->Main, 0x4010, 0);
		Write(iopMem->Main, 0x8c, 0xdeadbeef);
		const auto threads = getIOPThreads();
		ASSERT_EQ(threads.size(), 2u);
		EXPECT_EQ(threads[1]->PC(), 0u);
	}

	TEST_F(PineThreads, RejectsAmbiguousExportsAndInvalidIOPLinks)
	{
		IOPKernel(0x100, 0x102);
		IOPKernel(0x200, 0x102);
		EXPECT_TRUE(getIOPThreads().empty());
		Write(iopMem->Main, 0x200, 0x41e00000);
		ASSERT_EQ(getIOPThreads().size(), 1u);
		for (const u32 link : {IOP_THREAD, 0x1f800000u, UINT32_MAX, Ps2MemSize::ExposedIopRam - 4})
		{
			Write(iopMem->Main, IOP_THREAD + 0x24, link);
			EXPECT_TRUE(getIOPThreads().empty());
		}
		Write(iopMem->Main, IOP_THREAD + 0x24, 0);
		Write(iopMem->Main, IOP_THREAD + 0x10, 0x1f800000);
		EXPECT_TRUE(getIOPThreads().empty());
		Write(iopMem->Main, IOP_THREAD + 0x10, 0x9000);
		Write(iopMem->Main, IOP_THREAD + 8, 0x00017f02);
		EXPECT_TRUE(getIOPThreads().empty());
	}

	TEST_F(PineThreads, RequiresStoppedGuest)
	{
		EEKernel(0x4000);
		IOPKernel(0x100, 0x102);
		VMManager::Internal::SetStateForTests(VMState::Running);
		EXPECT_TRUE(getEEThreads().empty());
		EXPECT_TRUE(getIOPThreads().empty());
	}
} // namespace

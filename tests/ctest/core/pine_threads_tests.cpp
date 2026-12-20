// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Catalog/Json.h"
#include "DebugTools/BiosDebugData.h"
#include "DebugTools/PineMachine.h"
#include "DebugTools/PineRetire.h"
#include "IopMem.h"
#include "MemoryTypes.h"
#include "R3000A.h"
#include "R5900.h"
#include "VMManager.h"
#include "vtlb.h"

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

	class PineFrames : public PineThreads
	{
	protected:
		using Page = vtlb_private::VTLBVirtual;
		Page* const old_map = vtlb_private::vtlbdata.vmap;
		const uptr* const old_iop_map = psxMemRLUT;
		static inline Page pages[vtlb_private::VTLB_VMAP_ITEMS];
		uptr iop_pages[128]{};
		const u32 ee_pc = cpuRegs.pc, iop_pc = psxRegs.pc;
		const u32 ee_sp = cpuRegs.GPR.n.sp.UL[0], ee_ra = cpuRegs.GPR.n.ra.UL[0];
		const u32 iop_sp = psxRegs.GPR.n.sp, iop_ra = psxRegs.GPR.n.ra;
		std::string at;

		void SetUp() override
		{
			PineThreads::SetUp();
			std::memset(eeMem->Main + 0x100000, 0, 0x30000);
			for (u32 pc = 0; pc < 0x130000; pc += 4096)
				pages[pc >> 12] = Page::fromPointer(reinterpret_cast<uptr>(eeMem->Main + pc), pc);
			vtlb_private::vtlbdata.vmap = pages;
			iop_pages[0] = reinterpret_cast<uptr>(iopMem->Main);
			psxMemRLUT = iop_pages;
			PineDebug::Reset();
			PineDebug::AdoptPausedVM();
			rapidjson::Document state;
			ASSERT_TRUE(Catalog::ParseJson(PineDebug::Describe(true), &state));
			at = state["at"].GetString();
		}

		void TearDown() override
		{
			PineDebug::Reset();
			cpuRegs.pc = ee_pc;
			cpuRegs.GPR.n.sp.UL[0] = ee_sp;
			cpuRegs.GPR.n.ra.UL[0] = ee_ra;
			psxRegs.pc = iop_pc;
			psxRegs.GPR.n.sp = iop_sp;
			psxRegs.GPR.n.ra = iop_ra;
			psxMemRLUT = old_iop_map;
			vtlb_private::vtlbdata.vmap = old_map;
			PineThreads::TearDown();
		}

		rapidjson::Document Stack(const char* fields)
		{
			rapidjson::Document reply;
			const auto response = PineDebug::Execute(R"({"op":"stack","at":")" + at + R"(",)" + fields + "}", true);
			EXPECT_TRUE(Catalog::ParseJson(response, &reply)) << response;
			return reply;
		}

		static void EEProgram()
		{
			EEKernel(0x4000);
			Write(eeMem->Main, 0x100000, 0x27bdffe0); // addiu sp, sp, -32
			Write(eeMem->Main, 0x100008, 0x0c040400); // jal 00101000
			Write(eeMem->Main, 0x101000, 0x27bdfff0); // addiu sp, sp, -16
			Write(eeMem->Main, 0x101004, 0xafbf000c); // sw ra, 12(sp)
			Write(eeMem->Main, 0x101008, 0x24020007);
		}
	};

	TEST_F(PineFrames, SleepingEEUsesItsSavedStackAndChecksTheCall)
	{
		EEProgram();
		EEInternalThread other{};
		other.status = static_cast<int>(ThreadStatus::THS_WAIT);
		other.resumeAddr = 0x101008;
		other.regCtx = 0x125000;
		other.entry = 0x100000;
		other.stackMem = 0x124000;
		other.stackSize = 0x4000;
		std::memcpy(eeMem->Main + EE_TABLE + 2 * sizeof(other), &other, sizeof(other));
		EEInternalCtx context{};
		context.gpr[28] = u128::From32(0x127000);
		context.gpr[30] = u128::From32(0x100010);
		std::memcpy(eeMem->Main + other.regCtx, &context, sizeof(context));
		Write(eeMem->Main, 0x12700c, 0x100010);
		const auto request = R"("cpu":"ee","tid":2,"limit":4)";
		auto result = Stack(request);
		ASSERT_TRUE(result["ok"].GetBool());
		EXPECT_EQ(result["source"], "saved");
		EXPECT_EQ(result["thread"].GetUint(), 2u);
		ASSERT_EQ(result["frames"].Size(), 2u);
		const auto& frame = result["frames"][0];
		EXPECT_EQ(frame["pc"], "00101008");
		EXPECT_EQ(frame["word"], "24020007");
		EXPECT_EQ(frame["save"], "0012700c");
		EXPECT_EQ(frame["callWord"], "0c040400");
		EXPECT_EQ(frame["callerSp"], "00127010");
		EXPECT_EQ(result["frames"][1]["pc"], "00100010");
		Write(eeMem->Main, 0x100008, 0x0c040800);
		result = Stack(request);
		ASSERT_EQ(result["frames"].Size(), 1u);
		EXPECT_EQ(result["reason"], "targetMismatch");

		other.regCtx = 0x125ff0;
		std::memcpy(eeMem->Main + EE_TABLE + 2 * sizeof(other), &other, sizeof(other));
		std::memcpy(eeMem->Main + other.regCtx, &context, sizeof(context));
		EXPECT_EQ(Stack(request)["context"], "00125ff0");
		pages[0x126] = {};
		EXPECT_EQ(Stack(request)["error"], "unavailable");
		pages[0x126] = Page::fromPointer(reinterpret_cast<uptr>(eeMem->Main + 0x126000), 0x126000);
		pages[0x125] = {};
		EXPECT_EQ(Stack(request)["error"], "unavailable");
	}

	TEST_F(PineFrames, SleepingIopUsesSavedRegistersAndRejectsDormant)
	{
		IOPKernel(0x100, 0x102);
		std::memcpy(iopMem->Main + 0x4000, iopMem->Main + IOP_THREAD, 0x44);
		Write(iopMem->Main, IOP_THREAD + 0x24, 0x4000);
		Write(iopMem->Main, 0x4008, 0x00027f01);
		Write(iopMem->Main, 0x400c, 0x04);
		Write(iopMem->Main, 0x4010, 0xa000);
		Write(iopMem->Main, 0x403c, 0xa000);
		Write(iopMem->Main, 0xa074, 0xbf00);
		Write(iopMem->Main, 0xa07c, 0x1010);
		Write(iopMem->Main, 0xa08c, 0x5000);
		Write(iopMem->Main, 0x1008, 0x0c001400);
		Write(iopMem->Main, 0x4ff8, 0x03e00008);
		Write(iopMem->Main, 0x5000, 0x03e00008);
		const auto request = R"("cpu":"iop","tid":2)";
		auto result = Stack(request);
		ASSERT_TRUE(result["ok"].GetBool());
		EXPECT_EQ(result["source"], "saved");
		ASSERT_EQ(result["frames"].Size(), 2u);
		EXPECT_EQ(result["frames"][0]["sp"], "0000bf00");
		EXPECT_EQ(result["frames"][0]["call"], "00001008");
		Write(iopMem->Main, 0x400c, 0x10);
		EXPECT_EQ(Stack(request)["error"], "unavailable");
	}

	TEST_F(PineFrames, LivePrologueChangesCallerRelativeOffsets)
	{
		EEProgram();
		const auto request = R"("cpu":"ee","limit":1)";
		cpuRegs.pc = 0x101000;
		cpuRegs.GPR.n.sp.UL[0] = 0x123010;
		cpuRegs.GPR.n.ra.UL[0] = 0x100010;
		auto reply = Stack(request);
		ASSERT_TRUE(reply["ok"].GetBool());
		EXPECT_EQ(reply["source"], "live");
		EXPECT_FALSE(reply.HasMember("context"));
		EXPECT_EQ(reply["thread"].GetUint(), 1u);
		EXPECT_TRUE(reply["more"].GetBool());
		EXPECT_EQ(reply["frames"][0]["phase"], "before");
		EXPECT_EQ(reply["frames"][0]["size"].GetUint(), 0u);
		EXPECT_EQ(reply["frames"][0]["callerSp"], "00123010");

		cpuRegs.pc += 4;
		cpuRegs.GPR.n.sp.UL[0] -= 16;
		reply = Stack(request);
		EXPECT_EQ(reply["frames"][0]["phase"], "allocated");
		EXPECT_EQ(reply["frames"][0]["size"].GetUint(), 16u);
		EXPECT_EQ(reply["frames"][0]["callerSp"], "00123010");
		EXPECT_FALSE(reply["frames"][0].HasMember("save"));
		cpuRegs.pc += 4;
		Write(eeMem->Main, 0x12300c, 0x100030);
		Write(eeMem->Main, 0x100028, 0x0c040400);
		reply = Stack(request);
		EXPECT_EQ(reply["reason"], "returnMismatch");
		EXPECT_FALSE(reply["more"].GetBool());
		Write(eeMem->Main, 0x12300c, 0x100010);
		Write(eeMem->Main, 0x100008, 0x0320f809); // jalr ra, t9
		reply = Stack(request);
		EXPECT_EQ(reply["frames"][0]["evidence"], "indirect");
		EXPECT_FALSE(reply["frames"][0].HasMember("target"));
		Write(eeMem->Main, 0x10000c, 0x03e00008);
		EXPECT_EQ(Stack(request)["reason"], "branchInSlot");
		Write(eeMem->Main, 0x10000c, 0);
		Write(eeMem->Main, 0x101008, 0x27bd0010);
		cpuRegs.pc += 4;
		cpuRegs.GPR.n.sp.UL[0] += 16;
		reply = Stack(request);
		EXPECT_EQ(reply["frames"][0]["phase"], "restored");
		EXPECT_EQ(reply["frames"][0]["callerSp"], "00123010");
		EXPECT_FALSE(reply["frames"][0].HasMember("save"));
	}

	TEST_F(PineFrames, RecursiveReturnPcUsesDistinctStackFrames)
	{
		EEProgram();
		Write(eeMem->Main, 0x101008, 0x0c040400);
		cpuRegs.pc = 0x101010;
		cpuRegs.GPR.n.sp.UL[0] = 0x123000;
		cpuRegs.GPR.n.ra.UL[0] = 0x101010;
		Write(eeMem->Main, 0x12300c, 0x101010);
		Write(eeMem->Main, 0x12301c, 0x100010);
		const auto request = R"("cpu":"ee","tid":1)";
		auto reply = Stack(request);
		ASSERT_TRUE(reply["ok"].GetBool());
		ASSERT_EQ(reply["frames"].Size(), 3u);
		EXPECT_EQ(reply["frames"][0]["pc"], reply["frames"][1]["pc"]);
		EXPECT_EQ(reply["frames"][1]["sp"], "00123010");
		EXPECT_EQ(reply["frames"][1]["save"], "0012301c");
		EXPECT_EQ(reply["frames"][2]["pc"], "00100010");
		EXPECT_TRUE(reply["estimated"].GetBool());
		cpuRegs.GPR.n.sp.UL[0] += 16;
		reply = Stack(request);
		EXPECT_EQ(reply["frames"].Size(), 2u);
	}

	TEST_F(PineFrames, NoFrameFromMisalignedOrComputedStack)
	{
		EEProgram();
		cpuRegs.pc = 0x101004;
		cpuRegs.GPR.n.sp.UL[0] = 0x123000;
		cpuRegs.GPR.n.ra.UL[0] = 0x100010;
		const auto request = R"("cpu":"ee")";
		Write(eeMem->Main, 0x101000, 0x27bdffff);
		auto bad = Stack(request);
		ASSERT_TRUE(bad["ok"].GetBool());
		EXPECT_EQ(bad["reason"], "stackAdjustment");
		EXPECT_EQ(bad["frames"].Size(), 1u);
		EXPECT_FALSE(bad["frames"][0].HasMember("callerSp"));
		Write(eeMem->Main, 0x101000, 0x27bdfff0);
		Write(eeMem->Main, 0x101004, 0x03a8e821); // addu sp, sp, t0
		cpuRegs.pc += 4;
		bad = Stack(request);
		EXPECT_EQ(bad["reason"], "stackAdjustment");
		EXPECT_EQ(bad["frames"].Size(), 1u);
		EXPECT_FALSE(bad["frames"][0].HasMember("callerSp"));
	}

	TEST_F(PineFrames, CurrentIopDoesNotInventThreadOrPrologue)
	{
		const auto request = R"("cpu":"iop")";
		psxRegs.pc = 0x600;
		psxRegs.GPR.n.sp = 0x9f00;
		psxRegs.GPR.n.ra = 0x1010;
		auto reply = Stack(request);
		ASSERT_TRUE(reply["ok"].GetBool());
		EXPECT_FALSE(reply.HasMember("thread"));
		EXPECT_EQ(reply["reason"], "unverifiedThread");
		IOPKernel(0x100, 0x102);
		reply = Stack(request);
		EXPECT_EQ(reply["thread"].GetUint(), 1u);
		EXPECT_EQ(reply["reason"], "missingPrologue");
		ASSERT_EQ(reply["frames"].Size(), 1u);
		EXPECT_FALSE(reply["frames"][0].HasMember("entry"));
		EXPECT_FALSE(reply["frames"][0].HasMember("size"));
		EXPECT_EQ(Stack(R"("cpu":"iop","tid":9)")["error"], "unavailable");
		psxRegs.pc = 0x5000;
		Write(iopMem->Main, 0x1008, 0x0c001400);
		Write(iopMem->Main, 0x4ff8, 0x03e00008);
		reply = Stack(request);
		ASSERT_EQ(reply["frames"].Size(), 2u);
		EXPECT_EQ(reply["frames"][0]["evidence"], "direct");
		EXPECT_EQ(reply["frames"][0]["phase"], "leaf");
	}

	TEST_F(PineFrames, RejectsUnmappedOrRemappedSavedSlot)
	{
		EEProgram();
		cpuRegs.pc = 0x101008;
		cpuRegs.GPR.n.sp.UL[0] = 0x123000;
		cpuRegs.GPR.n.ra.UL[0] = 0x100010;
		Write(eeMem->Main, 0x12100c, 0x100010);
		pages[0x123] = Page::fromPointer(reinterpret_cast<uptr>(eeMem->Main + 0x121000), 0x123000);
		const auto request = R"("cpu":"ee")";
		EXPECT_EQ(Stack(request)["reason"], "unmappedSave");
		pages[0x123] = {};
		EXPECT_EQ(Stack(request)["reason"], "unmappedSave");
	}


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

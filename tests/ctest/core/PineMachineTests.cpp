// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Catalog/Json.h"
#include "DebugTools/Breakpoints.h"
#include "DebugTools/PineMachine.h"
#include "MemoryTypes.h"
#include "R3000A.h"
#include "R5900.h"
#include "VMManager.h"
#include "vtlb.h"

#include <gtest/gtest.h>

#include <cstring>
#include <memory>

namespace
{
	using rapidjson::Document;

	Document Parse(const std::string& text)
	{
		Document doc;
		EXPECT_TRUE(Catalog::ParseJson(text, &doc)) << text;
		return doc;
	}

	TEST(PineMachineSchema, OnlyRecognizedFieldsAndBoundedRanges)
	{
		for (const auto* request : {
				 R"({"op":"pause","at":"1.2"})",
				 R"({"op":"sample","cpu":"ee"})",
				 R"({"op":"registers","at":"1.2","cpu":"vu0"})",
				 R"({"op":"read","at":"1.2","ranges":[]})",
				 R"({"op":"read","at":"1.2","ranges":[["ee.ram","ffffffff",2]]})",
				 R"({"op":"read","at":"1.2","ranges":[["ee.ram","00000000",4096],["ee.ram","00000000",1]]})",
				 R"({"op":"read","at":"1.2","ranges":[["ee.va","00000000",4]]})",
				 R"({"op":"write","at":"1.2","writes":[[["ee.ram","00000000",4],"ff","ff"]]})",
				 R"({"op":"write","at":"1.2","writes":[[["ee.ram","00000000",1],"FF","ff"]]})",
				 R"({"op":"write","at":"1.2","writes":[[["ee.ram","00000000",0],"",""]]})",
				 R"({"op":"search","at":"1.2","range":["ee.ram","00000000",10],"bytes":"abc","limit":1})",
				 R"({"op":"setRegister","at":"1.2","cpu":"iop","index":0,"expected":"00000000","value":"deadbeef"})",
				 R"({"op":"step","at":"1.2","cpu":"ee","kind":"run"})",
				 R"({"op":"watchpoint","at":"1.2","cpu":"ee","action":"add","range":["iop.ram","00000100",4],"access":"write"})"})
			EXPECT_FALSE(PineDebug::ValidRequest(Parse(request))) << request;
	}

	TEST(PineMachineBreakpoints, SkipOnceOnAliasedPcAndClearBothCpus)
	{
		const u32 saved_ee = cpuRegs.pc;
		const u32 saved_iop = psxRegs.pc;
		cpuRegs.pc = 0x80001000;
		psxRegs.pc = 0x2000;
		CBreakPoints::SetSkipFirst(BREAKPOINT_EE, cpuRegs.pc);
		CBreakPoints::SetSkipFirst(BREAKPOINT_IOP, psxRegs.pc);
		EXPECT_NE(CBreakPoints::CheckSkipFirst(BREAKPOINT_EE, cpuRegs.pc), 0u);
		EXPECT_NE(CBreakPoints::CheckSkipFirst(BREAKPOINT_IOP, psxRegs.pc), 0u);
		CBreakPoints::ClearSkipFirst();
		EXPECT_EQ(CBreakPoints::CheckSkipFirst(BREAKPOINT_EE, cpuRegs.pc), 0u);
		EXPECT_EQ(CBreakPoints::CheckSkipFirst(BREAKPOINT_IOP, psxRegs.pc), 0u);
		CBreakPoints::SetSkipFirst(BREAKPOINT_IOP, 0);
		cpuRegs.pc = saved_ee;
		psxRegs.pc = saved_iop;
	}

	class PineMachine : public ::testing::Test
	{
	protected:
		static inline u32 s_ee_address;
		static inline u32 s_ee_words;
		static inline u32 s_iop_words;
		R5900cpu m_ee = {};
		R3000Acpu m_iop = {};
		const VMState m_state = VMManager::GetState();
		R5900cpu* const m_old_cpu = Cpu;
		R3000Acpu* const m_old_iop_cpu = psxCpu;
		EEVM_MemoryAllocMess* const m_ee_ram = eeMem;
		IopVM_MemoryAllocMess* const m_iop_ram = iopMem;
		const u128 m_register = cpuRegs.GPR.r[2].UQ;
		const u32 m_ee_pc = cpuRegs.pc;
		const u32 m_iop_pc = psxRegs.pc;
		vtlb_private::VTLBVirtual* const m_old_map = vtlb_private::vtlbdata.vmap;
		vtlb_private::VTLBVirtual m_page;
		std::string m_at;

		void SetUp() override
		{
			s_ee_address = s_ee_words = s_iop_words = 0;
			m_ee.Clear = [](u32 address, u32 words) {
				s_ee_address = address;
				s_ee_words = words;
			};
			m_iop.Clear = [](u32, u32 words) { s_iop_words = words; };
			Cpu = &m_ee;
			psxCpu = &m_iop;
			eeMem = new EEVM_MemoryAllocMess;
			iopMem = new IopVM_MemoryAllocMess;
			std::memset(eeMem->Main, 0x55, 4096);
			std::memset(iopMem->Main, 0x77, 4096);
			cpuRegs.GPR.r[2].UQ = {};
			std::memset(eeMem->Main + 0x20, 0, 16);
			m_page = vtlb_private::VTLBVirtual::fromPointer(reinterpret_cast<uptr>(eeMem->Main), 0);
			vtlb_private::vtlbdata.vmap = &m_page;
			VMManager::Internal::SetStateForTests(VMState::Paused);
			PineDebug::Reset();
			PineDebug::AdoptPausedVM();
			m_at = Parse(PineDebug::Describe(true))["at"].GetString();
		}

		void TearDown() override
		{
			PineDebug::Reset();
			VMManager::Internal::SetStateForTests(m_state);
			cpuRegs.GPR.r[2].UQ = m_register;
			cpuRegs.pc = m_ee_pc;
			psxRegs.pc = m_iop_pc;
			vtlb_private::vtlbdata.vmap = m_old_map;
			Cpu = m_old_cpu;
			psxCpu = m_old_iop_cpu;
			delete eeMem;
			delete iopMem;
			eeMem = m_ee_ram;
			iopMem = m_iop_ram;
		}

		Document Send(const std::string& fields, bool disposable = true) const
		{
			return Parse(PineDebug::Execute("{\"at\":\"" + m_at + "\"," + fields + "}", disposable));
		}
	};

	TEST_F(PineMachine, PhysicalReadsSearchAndDisassembly)
	{
		auto result = Send(R"("op":"read","ranges":[["ee.ram","00000001",2],["iop.ram","00000000",3]])");
		ASSERT_TRUE(result["ok"].GetBool());
		EXPECT_STREQ(result["bytes"][0].GetString(), "5555");
		EXPECT_STREQ(result["bytes"][1].GetString(), "777777");
		EXPECT_EQ(Send(R"("op":"read","ranges":[["ee.ram","10000000",1]])")["error"], "unmapped");
		result = Send(R"("op":"search","range":["iop.ram","00000000",4],"bytes":"7777","limit":2)");
		ASSERT_EQ(result["matches"].Size(), 2u);
		EXPECT_EQ(result["matches"][1], "00000001");
		EXPECT_TRUE(result["more"].GetBool());

		eeMem->Main[0] = 0x12;
		iopMem->Main[0] = 0x34;
		result = Send(R"("op":"disasm","cpu":"ee","addr":"00000000","count":1)");
		EXPECT_EQ(result["instructions"][0]["word"], "55555512");
		result = Send(R"("op":"disasm","cpu":"iop","addr":"00000000","count":1)");
		EXPECT_EQ(result["instructions"][0]["word"], "77777734");
	}

	TEST_F(PineMachine, RejectsEntireWriteBeforeFirstEffect)
	{
		const char* write = R"("op":"write","n":1,"writes":[[["ee.ram","00000001",1],"55","00"],[["iop.ram","00000001",1],"55","00"]])";
		EXPECT_EQ(Send(write, false)["error"], "denied");
		EXPECT_EQ(Send(write)["error"], "mismatch");
		EXPECT_EQ(Send(R"("op":"write","n":2,"writes":[[["ee.ram","00000000",2],"5555","0000"],[["ee.ram","00000001",1],"55","11"]])")["error"], "conflict");
		EXPECT_EQ(eeMem->Main[1], 0x55);
		EXPECT_EQ(iopMem->Main[1], 0x77);
		EXPECT_EQ(s_ee_words, 0u);
		EXPECT_FALSE(PineDebug::Dirty());
	}

	TEST_F(PineMachine, ClearsEveryTouchedInstructionAndChecksUndo)
	{
		const char* write = R"("op":"write","n":4,"writes":[[["ee.ram","00000007",2],"5555","aabb"],[["iop.ram","00000001",1],"77","cc"]])";
		auto result = Send(write);
		ASSERT_TRUE(result["ok"].GetBool());
		EXPECT_EQ(result["edit"].GetUint(), 4u);
		EXPECT_TRUE(PineDebug::Dirty());
		EXPECT_EQ(eeMem->Main[7], 0xaa);
		EXPECT_EQ(eeMem->Main[8], 0xbb);
		EXPECT_EQ(s_ee_address, 4u);
		EXPECT_EQ(s_ee_words, 2u);
		EXPECT_EQ(s_iop_words, 1u);
		const char* undo = R"("op":"undo","n":5,"edit":4)";
		EXPECT_EQ(Send(undo)["error"], "stale");
		m_at = result["at"].GetString();
		EXPECT_EQ(Send(write)["error"], "conflict");
		iopMem->Main[1] = 0;
		EXPECT_EQ(Send(undo)["error"], "conflict");
		EXPECT_EQ(eeMem->Main[7], 0xaa);
		iopMem->Main[1] = 0xcc;
		ASSERT_TRUE(Send(undo)["ok"].GetBool());
		EXPECT_EQ(eeMem->Main[7], 0x55);
		EXPECT_EQ(iopMem->Main[1], 0x77);
		EXPECT_FALSE(PineDebug::Dirty());
	}

	TEST_F(PineMachine, RegisterOrderAndDirtyAfterResume)
	{
		auto result = Send(R"("op":"setRegister","n":1,"cpu":"ee","index":2,"expected":"00000000000000000000000000000000","value":"123456789abcdef000000000000000ff")");
		ASSERT_TRUE(result["ok"].GetBool());
		EXPECT_EQ(cpuRegs.GPR.r[2].UD[0], 0xffu);
		EXPECT_EQ(cpuRegs.GPR.r[2].UD[1], 0x123456789abcdef0ULL);
		m_at = result["at"].GetString();
		result = Send(R"("op":"registers","cpu":"ee")");
		EXPECT_EQ(result["groups"][0]["registers"][2]["value"], "123456789abcdef000000000000000ff");
		PineDebug::OnPauseChanged(false);
		PineDebug::OnPauseChanged(true);
		EXPECT_EQ(Send(R"("op":"registers","cpu":"ee")")["error"], "stale");
		m_at = Parse(PineDebug::Describe(true))["at"].GetString();
		EXPECT_FALSE(Send(R"("op":"undo","n":2,"edit":1)")["ok"].GetBool());
		EXPECT_EQ(cpuRegs.GPR.r[2].UD[0], 0xffu);
		EXPECT_TRUE(PineDebug::Dirty());
		PineDebug::Cleanup();
		EXPECT_TRUE(PineDebug::Dirty());
		PineDebug::Reset();
		EXPECT_FALSE(PineDebug::Dirty());
	}

	TEST_F(PineMachine, UserPauseSupersedesDebugger)
	{
		PineDebug::AdoptPausedVM();
		PineDebug::OnPauseChanged(true);
		m_at = Parse(PineDebug::Describe(true))["at"].GetString();
		EXPECT_EQ(Send(R"("op":"resume","n":1)")["state"], "stopped");
		PineDebug::Cleanup();
		EXPECT_EQ(VMManager::GetState(), VMState::Paused);
		PineDebug::Reset();
		EXPECT_NE(Parse(PineDebug::Describe(true))["at"].GetString(), m_at);
	}

	TEST_F(PineMachine, GuardedProgramCounterAndUndo)
	{
		psxRegs.pc = 0x1000;
		const char* move = R"("op":"setPC","cpu":"iop","n":1,"expected":"00001000","value":"00000010")";
		EXPECT_EQ(Send(move, false)["error"], "denied");
		EXPECT_EQ(Send(R"("op":"setPC","cpu":"iop","n":1,"expected":"00000000","value":"00000010")")["error"], "mismatch");
		EXPECT_EQ(Send(R"("op":"setPC","cpu":"iop","n":1,"expected":"00001000","value":"00000011")")["error"], "invalid");
		EXPECT_EQ(Send(R"("op":"setPC","cpu":"iop","n":1,"expected":"00001000","value":"1f800000")")["error"], "unmapped");
		EXPECT_EQ(psxRegs.pc, 0x1000u);
		auto result = Send(move);
		ASSERT_TRUE(result["ok"].GetBool());
		EXPECT_TRUE(PineDebug::Dirty());
		EXPECT_EQ(psxRegs.pc, 0x10u);
		m_at = result["at"].GetString();
		psxRegs.pc = 0x18;
		EXPECT_EQ(Send(R"("op":"undo","n":2,"edit":1)")["error"], "conflict");
		EXPECT_EQ(psxRegs.pc, 0x18u);
		psxRegs.pc = 0x10;
		ASSERT_TRUE(Send(R"("op":"undo","n":3,"edit":1)")["ok"].GetBool());
		EXPECT_EQ(psxRegs.pc, 0x1000u);
		EXPECT_FALSE(PineDebug::Dirty());
	}

	TEST_F(PineMachine, BreakpointOptionsDoNotApplyToRemoveOrRunTo)
	{
		EXPECT_EQ(Send(R"("op":"breakpoint","action":"remove","n":1,"cpu":"ee","addr":"00000004","condition":"1")")["error"], "invalid");
		EXPECT_EQ(Send(R"("op":"breakpoint","action":"add","n":1,"cpu":"ee","addr":"00000004","temporary":true,"maxHits":2)")["error"], "invalid");
		EXPECT_EQ(Send(R"("op":"breakpoint","action":"add","n":1,"cpu":"ee","addr":"00000004","maxHits":true)")["error"], "invalid");
		EXPECT_EQ(Send(R"("op":"runTo","n":1,"cpu":"ee","addr":"00000004","temporary":true)")["error"], "invalid");
		EXPECT_EQ(Send(R"("op":"runTo","n":1,"cpu":"ee","addr":"00000004")", false)["error"], "denied");
		EXPECT_EQ(Send(R"("op":"runTo","n":1,"cpu":"ee","addr":"00000004")")["error"], "unsupported");
	}

#ifdef PCSX2_DEVBUILD
	TEST_F(PineMachine, ConditionalPointStopsOnlyOnMatchAndDisablesAtLimit)
	{
		Cpu = &intCpu;
		cpuRegs.pc = 0x20;
		const char* add = R"("op":"breakpoint","n":1,"cpu":"ee","addr":"00000020","action":"add","condition":"(v0 & 0xff) == 0x40","maxHits":1)";
		EXPECT_EQ(Send(R"("op":"breakpoint","n":1,"cpu":"ee","addr":"00000020","action":"add","condition":"[0x1f800000]")")["error"], "invalid");
		ASSERT_TRUE(Send(add)["ok"].GetBool());
		EXPECT_FALSE(CheckEEDebugStop(cpuRegs.pc));
		cpuRegs.GPR.r[2].UL[0] = 0x140;
		ASSERT_TRUE(CheckEEDebugStop(cpuRegs.pc));
		EXPECT_TRUE(CBreakPoints::GetPineTriggered());
		PineDebug::OnPauseChanged(true);
		m_at = Parse(PineDebug::Describe(true))["at"].GetString();
		const auto result = Send(R"("op":"breakpoints","cpu":"ee")");
		ASSERT_FALSE(result["points"].Empty());
		const auto& point = result["points"][result["points"].Size() - 1];
		EXPECT_EQ(point["condition"], "(v0 & 0xff) == 0x40");
		EXPECT_EQ(point["hits"].GetUint(), 1u);
		EXPECT_EQ(point["maxHits"].GetUint(), 1u);
		EXPECT_FALSE(point["enabled"].GetBool());
		EXPECT_FALSE(CheckEEDebugStop(cpuRegs.pc));
	}

	TEST_F(PineMachine, TemporaryPointsExpireAtNextPause)
	{
		Cpu = &intCpu;
		cpuRegs.pc = 0x24;
		EXPECT_EQ(Send(R"("op":"runTo","n":1,"cpu":"ee","addr":"00000024")")["error"], "unavailable");
		const char* add = R"("op":"breakpoint","n":1,"cpu":"ee","addr":"00000024","action":"add","temporary":true,"condition":"v0 != 0")";
		ASSERT_TRUE(Send(add)["ok"].GetBool());
		EXPECT_TRUE(CBreakPoints::IsTempBreakPoint(BREAKPOINT_EE, 0x24));
		EXPECT_FALSE(CheckEEDebugStop(cpuRegs.pc));
		cpuRegs.GPR.r[2].UL[0] = 1;
		ASSERT_TRUE(CheckEEDebugStop(cpuRegs.pc));
		PineDebug::OnPauseChanged(true);
		EXPECT_FALSE(CBreakPoints::IsTempBreakPoint(BREAKPOINT_EE, 0x24));
	}

	TEST_F(PineMachine, WatchConditionsAndHitCount)
	{
		Cpu = &intCpu;
		cpuRegs.pc = 0x28;
		const u32 store = 0xac020040;
		std::memcpy(eeMem->Main + cpuRegs.pc, &store, sizeof(store));
		ASSERT_TRUE(Send(R"("op":"watchpoint","n":1,"cpu":"ee","action":"add","access":"write","range":["ee.ram","00000040",4],"condition":"v0 != 0","maxHits":1)")["ok"].GetBool());
		EXPECT_FALSE(CheckEEDebugStop(cpuRegs.pc));
		cpuRegs.GPR.r[2].UL[0] = 1;
		ASSERT_TRUE(CheckEEDebugStop(cpuRegs.pc));
		PineDebug::OnPauseChanged(true);
		m_at = Parse(PineDebug::Describe(true))["at"].GetString();
		const auto result = Send(R"("op":"breakpoints","cpu":"ee")");
		ASSERT_FALSE(result["watches"].Empty());
		const auto& watch = result["watches"][result["watches"].Size() - 1];
		EXPECT_EQ(watch["condition"], "v0 != 0");
		EXPECT_EQ(watch["hits"].GetUint(), 1u);
		EXPECT_EQ(watch["maxHits"].GetUint(), 1u);
		EXPECT_FALSE(watch["enabled"].GetBool());
		EXPECT_FALSE(CheckEEDebugStop(cpuRegs.pc));
	}


	TEST_F(PineMachine, RemovesOnlyOwnedInterpreterWatches)
	{
		Cpu = &intCpu;
		const char* watch = R"("op":"watchpoint","n":1,"cpu":"ee","action":"add","access":"write","range":["ee.ram","00000010",4])";
		const size_t count = CBreakPoints::GetNumMemchecks();
		ASSERT_TRUE(Send(watch)["ok"].GetBool());
		EXPECT_EQ(Send(watch)["error"], "conflict");
		EXPECT_EQ(CBreakPoints::GetNumMemchecks(), count + 1);
		const auto result = Send(R"("op":"breakpoints","cpu":"ee")");
		EXPECT_TRUE(result["watches"][result["watches"].Size() - 1]["owned"].GetBool());
		CBreakPoints::SetBreakpointTriggered(true, BREAKPOINT_EE, true, MEMCHECK_WRITE, 0x10);
		PineDebug::OnPauseChanged(true);
		const auto state = Parse(PineDebug::Describe(true));
		EXPECT_EQ(state["reason"], "watchpoint");
		EXPECT_EQ(state["phase"], "beforeAccess");
		EXPECT_EQ(state["access"], "write");
		EXPECT_EQ(state["addr"], "00000010");
		PineDebug::OnPauseChanged(true);
		PineDebug::Cleanup();
		EXPECT_EQ(CBreakPoints::GetNumMemchecks(), count);
	}
#endif
} // namespace

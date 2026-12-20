// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Catalog/Json.h"
#include "DebugTools/Breakpoints.h"
#include "DebugTools/PineMachine.h"
#include "DebugTools/PineStep.h"
#include "DebugTools/PineTrace.h"
#include "IopMem.h"
#include "IopThread/IopThreadVm.h"
#include "MemoryTypes.h"
#include "R3000A.h"
#include "R5900.h"
#include "VMManager.h"
#include "vtlb.h"

#include "fmt/format.h"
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
				 R"({"op":"translate","at":"1.2","cpu":"ee","addr":"00000000","size":0})",
				 R"({"op":"translate","at":"1.2","cpu":"ee","addr":"00000000","size":4194305})",
				 R"({"op":"translate","at":"1.2","cpu":"ee","addr":"ffffffff","size":2})",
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

	TEST(PineMachineSchema, SlotIsASeparateStepKind)
	{
		EXPECT_TRUE(PineDebug::ValidRequest(Parse(R"({"op":"step","at":"1.2","cpu":"ee","kind":"slot"})")));
		EXPECT_TRUE(PineDebug::ValidRequest(Parse(R"({"op":"step","at":"1.2","cpu":"iop","kind":"slot","ms":20})")));
		EXPECT_FALSE(PineDebug::ValidRequest(Parse(R"({"op":"step","at":"1.2","cpu":"iop","kind":"slot","addr":"00000004"})")));
	}

	TEST(PineMachineSchema, PointSamplesBindContinuationToPublication)
	{
		const auto valid = [](const std::string& fields) {
			return PineDebug::ValidRequest(Parse(R"({"op":"samplePoints",)" + fields + "}"));
		};
		EXPECT_TRUE(valid(R"("cpu":"ee","offset":0,"limit":24)"));
		EXPECT_TRUE(valid(R"("cpu":"iop","offset":255,"limit":1,"publication":4294967295)"));
		for (const auto* fields : {
				 R"("cpu":"vu0","offset":0,"limit":1)",
				 R"("cpu":"ee","offset":0,"limit":1,"at":"1.1")",
				 R"("cpu":"ee","offset":0,"limit":0)",
				 R"("cpu":"ee","offset":0,"limit":25)",
				 R"("cpu":"ee","offset":0,"limit":1,"publication":1)",
				 R"("cpu":"ee","offset":1,"limit":1)",
				 R"("cpu":"ee","offset":1,"limit":1,"publication":0)",
				 R"("cpu":"ee","offset":1,"limit":1,"publication":4294967296)",
				 R"("cpu":"ee","offset":256,"limit":1,"publication":1)"})
			EXPECT_FALSE(valid(fields)) << fields;
	}

	TEST(PineMachineSchema, HistoryOffsetsRequireAnObservedGeneration)
	{
		const auto valid = [](const std::string& query) {
			return PineDebug::ValidRequest(Parse(R"({"op":"moduleHistory","at":"2.1",)" + query + "}"));
		};
		EXPECT_TRUE(valid(R"("cpu":"iop","offset":0,"limit":32)"));
		EXPECT_TRUE(valid(R"("cpu":"iop","offset":2,"limit":1,"generation":1)"));
		EXPECT_FALSE(valid(R"("cpu":"iop","offset":0,"limit":33)"));
		EXPECT_FALSE(valid(R"("cpu":"ee","offset":0,"limit":1)"));
		EXPECT_FALSE(valid(R"("cpu":"iop","offset":2,"limit":1)"));
		EXPECT_FALSE(valid(R"("cpu":"iop","offset":0,"limit":1,"generation":1)"));
		EXPECT_FALSE(valid(R"("cpu":"iop","offset":1,"limit":1,"generation":0)"));
	}

	TEST(PineMachineSchema, CurrentLibrariesHaveStoppedIOPPages)
	{
		const auto valid = [](const std::string& query) {
			return PineDebug::ValidRequest(Parse(R"({"op":"libraries","at":"2.1",)" + query + "}"));
		};
		EXPECT_TRUE(valid(R"("cpu":"iop","offset":0,"limit":32)"));
		EXPECT_FALSE(valid(R"("cpu":"iop","offset":0,"limit":33)"));
		EXPECT_FALSE(valid(R"("cpu":"ee","offset":0,"limit":1)"));
		EXPECT_FALSE(valid(R"("cpu":"iop","offset":257,"limit":1)"));
		EXPECT_FALSE(valid(R"("cpu":"iop","offset":0,"limit":1,"generation":1)"));
	}

	TEST(PineMachineSchema, AccessPhase)
	{
		const std::string watch = R"({"op":"watchpoint","at":"1.2","cpu":"ee","action":"add","range":["ee.ram","00000100",4],)";
		EXPECT_TRUE(PineDebug::ValidRequest(Parse(watch + R"("access":"both","afterAccess":true})")));
		EXPECT_FALSE(PineDebug::ValidRequest(Parse(watch + R"("access":"write","change":true,"afterAccess":true})")));
		EXPECT_FALSE(PineDebug::ValidRequest(Parse(watch + R"("access":"read","afterAccess":1})")));
	}

	TEST(PineMachineSchema, BoundedRun)
	{
		const auto valid = [](const std::string& args) {
			return PineDebug::ValidRequest(Parse(R"({"op":"run","at":"1.2",)" + args + "}"));
		};
		EXPECT_TRUE(valid(R"("frames":2,"ms":100,"channels":["ee.bios","iop.counters"],"traceLimit":4096)"));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"channels":["ee.bios","ee.bios"])"));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"channels":[])"));
		std::string all = R"("frames":2,"ms":100,"channels":[)";
		for (const auto& channel : PineTrace::Channels())
			all += fmt::format("\"{}\",", channel.name);
		EXPECT_FALSE(valid(all + "\"extra\"]"));
		all.back() = ']';
		EXPECT_TRUE(valid(all));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"channels":["ee.bios"],"traceLimit":16385)"));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"channels":[0])"));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"traceLimit":1)"));
		EXPECT_TRUE(valid(R"("frames":2,"ms":100,"channels":["ee.cop1"],"traceSites":[4,12])"));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"channels":["ee.cop1"],"traceSites":[4,4])"));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"channels":["ee.cop1"],"traceSites":[2])"));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"traceSites":[4])"));
		EXPECT_TRUE(valid(R"("frames":5,"ms":100,"packets":[0,2],"sources":true,"shots":[0,1,2,3,4],"draw":[8,4,1,1,["state"]],"series":[])"));
		EXPECT_TRUE(valid(R"("frames":5,"ms":100,"packets":[0,2],"sources":true,"shots":[0,1,2,3,4],"draw":[8,4,1,1,["state"]],"series":[[0,9,0,0,0]],"omitGroup":true)"));
		EXPECT_FALSE(valid(R"("frames":5,"ms":100,"packets":[0,2],"sources":true,"shots":[0,1,2,3,4],"draw":[8,4,1,1,["state"]],"series":[[0,9]],"omitGroup":true)"));
		EXPECT_FALSE(valid(R"("frames":5,"ms":100,"packets":[0,2],"sources":true,"shots":[0,1,2,3,4],"draw":[8,4,1,1,["state"]],"series":[[0,8,0,0,0]],"omitGroup":true)"));
		EXPECT_FALSE(valid(R"("frames":5,"ms":100,"packets":[0,2],"sources":true,"shots":[0,1,2,3,4],"draw":[8,4,1,1,["state"]],"series":[],"omitGroup":true)"));
		EXPECT_FALSE(valid(R"("frames":5,"ms":100,"packets":[0,2],"sources":true,"shots":[0,1,2,3,4],"draw":[8,4,1,1,["state"]],"series":[[0,9,0,0,0]])"));
		EXPECT_TRUE(valid(R"("frames":2,"ms":100,"draw":[0,3,0,2,["state","frame"]])"));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"draw":[1,3,1,2,["frame"]])"));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"draw":[1,32,0,1,["state","frame"]])"));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"draw":[1,1,0,1,["state","state"]])"));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"draw":[1,1,0,1,["../bad"]])"));
		EXPECT_TRUE(valid(R"("frames":2,"ms":100,"shots":[0,1])"));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"shots":[1,1])"));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"shots":[2])"));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"shots":[])"));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"shots":[1,0])"));
		EXPECT_TRUE(valid(R"("frames":2,"ms":100,"packets":[1,1])"));
		EXPECT_TRUE(valid(R"("frames":1,"ms":100,"packets":[0,1],"sources":true,"shots":[0],"draw":[10,1,0,1,["state"]],"omitDraw":true)"));
		EXPECT_TRUE(valid(R"("frames":3,"ms":100,"packets":[0,3],"sources":true,"shots":[0,1,2],"draw":[8,4,0,1,["state"]],"omitGroup":true)"));
		EXPECT_FALSE(valid(R"("frames":3,"ms":100,"packets":[0,3],"sources":true,"shots":[1,2],"draw":[8,4,0,1,["state"]],"omitGroup":true)"));
		EXPECT_FALSE(valid(R"("frames":3,"ms":100,"packets":[0,3],"sources":true,"shots":[0,1,2],"draw":[8,1,0,1,["state"]],"omitGroup":true)"));
		EXPECT_FALSE(valid(R"("frames":3,"ms":100,"packets":[0,3],"sources":true,"shots":[0,1,2],"draw":[8,4,0,1,["state"]],"omitGroup":true,"omitDraw":true)"));
		EXPECT_TRUE(valid(R"("frames":2,"ms":100,"packets":[0,1],"sources":true)"));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"packets":[1,1],"sources":true)"));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"sources":true)"));
		EXPECT_FALSE(valid(R"("frames":1,"ms":100,"packets":[0,1],"shots":[0],"draw":[10,1,0,1,["state"]],"omitDraw":true)"));
		EXPECT_FALSE(valid(R"("frames":1,"ms":100,"packets":[0,1],"sources":true,"draw":[10,1,0,1,["state"]],"omitDraw":true)"));
		EXPECT_FALSE(valid(R"("frames":1,"ms":100,"packets":[0,1],"sources":true,"shots":[0],"draw":[10,2,0,1,["state"]],"omitDraw":true)"));
		EXPECT_FALSE(valid(R"("frames":1,"ms":100,"packets":[0,1],"sources":true,"shots":[0],"draw":[10,1,0,1,["texture"]],"omitDraw":true)"));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"packets":[0,1],"sources":true,"shots":[0],"draw":[10,1,0,1,["state"]],"omitDraw":true)"));
		EXPECT_TRUE(valid(R"("frames":2,"ms":100,"packets":[0,2],"sources":true,"shots":[1],"draw":[10,1,0,1,["state"]],"omitDraw":true)"));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"packets":[0,2],"sources":true,"shots":[0,1],"draw":[10,1,0,1,["state"]],"omitDraw":true)"));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"packets":[0,2],"sources":true,"shots":[1],"draw":[10,1,1,1,["state"]],"omitDraw":true)"));
		EXPECT_FALSE(valid(R"("frames":3,"ms":100,"packets":[0,3],"sources":true,"shots":[2],"draw":[10,1,0,1,["state"]],"omitDraw":true)"));
		EXPECT_TRUE(valid(R"("frames":2,"ms":100,"packets":[1,1],"vuMemory":true)"));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"vuMemory":true)"));
		EXPECT_TRUE(valid(R"("frames":2,"ms":100,"packets":[0,1],"vuMemory":true,"vuLaunch":[0,1])"));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"packets":[0,1],"vuLaunch":[0,1])"));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"packets":[1,2])"));
		EXPECT_FALSE(valid(R"("frames":2,"ms":100,"packets":[4294967295,1])"));
		EXPECT_TRUE(valid(R"("frames":600,"ms":120000,"snap":[0,10,40,600])"));
		EXPECT_TRUE(valid(R"("frames":1,"ms":1,"watch":[[["ee.ram","00000004",4]],"stop"],"reads":true)"));
		for (const char* args : {R"("frames":0,"ms":1)", R"("frames":601,"ms":1)", R"("frames":1,"ms":120001)",
				 R"("frames":1,"ms":0)", R"("frames":1,"ms":1,"snap":[0,0])", R"("frames":1,"ms":1,"snap":[2])",
				 R"("frames":1,"ms":1,"reads":true)", R"("frames":1,"ms":1,"extra":1)",
				 R"("frames":1,"ms":1,"watch":[[["iop.ram","00000004",4]],"stop"])",
				 R"("frames":1,"ms":1,"watch":[[["ee.ram","00000002",4]],"stop"])",
				 R"("frames":1,"ms":1,"watch":[[["ee.ram","00000004",2]],"stop"])",
				 R"("frames":1,"ms":1,"watch":[[["ee.ram","00000004",65536],["ee.ram","00000004",4]],"stop"])"})
			EXPECT_FALSE(valid(args)) << args;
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
		const u64 m_ee_cycle = cpuRegs.cycle;
		const u64 m_iop_cycle = psxRegs.cycle;
		const uptr* const m_old_iop_map = psxMemRLUT;
		static inline uptr s_iop_pages[0x10000] = {};
		vtlb_private::VTLBVirtual* const m_old_map = vtlb_private::vtlbdata.vmap;
		// Invalid operands can index any page, even though the test maps only page zero.
		static inline vtlb_private::VTLBVirtual s_pages[vtlb_private::VTLB_VMAP_ITEMS];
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
			s_iop_pages[0] = reinterpret_cast<uptr>(iopMem->Main);
			psxMemRLUT = s_iop_pages;
			std::memset(eeMem->Main, 0x55, 4096);
			std::memset(iopMem->Main, 0x77, 4096);
			cpuRegs.GPR.r[2].UQ = {};
			std::memset(eeMem->Main + 0x20, 0, 16);
			s_pages[0] = vtlb_private::VTLBVirtual::fromPointer(reinterpret_cast<uptr>(eeMem->Main), 0);
			vtlb_private::vtlbdata.vmap = s_pages;
			VMManager::Internal::SetStateForTests(VMState::Paused);
			PineDebug::Reset();
			PineDebug::AdoptPausedVM();
			m_at = Parse(PineDebug::Describe(true))["at"].GetString();
		}

		void TearDown() override
		{
			PineDebug::SetPauseHandoff(nullptr);
			PineDebug::Reset();
			VMManager::Internal::SetStateForTests(m_state);
			cpuRegs.GPR.r[2].UQ = m_register;
			cpuRegs.pc = m_ee_pc;
			psxRegs.pc = m_iop_pc;
			cpuRegs.cycle = m_ee_cycle;
			psxRegs.cycle = m_iop_cycle;
			psxMemRLUT = m_old_iop_map;
			vtlb_private::vtlbdata.vmap = m_old_map;
			s_pages[0] = {};
			s_iop_pages[0] = 0;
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

		void CheckCycles(const char* cpu, u64 expected) const
		{
			SCOPED_TRACE(cpu);
			const auto result = Send(fmt::format(R"("op":"registers","cpu":"{}")", cpu));
			ASSERT_TRUE(result["ok"].GetBool());
			ASSERT_TRUE(result.HasMember("cycles") && result["cycles"].IsString());
			EXPECT_EQ(result["cycles"].GetString(), std::to_string(expected));
			ASSERT_TRUE(result.HasMember("cycleEpoch") && result["cycleEpoch"].IsUint());
			EXPECT_EQ(std::to_string(result["cycleEpoch"].GetUint()), m_at.substr(0, m_at.find('.')));
		}
	};

	TEST_F(PineMachine, WorkerCapabilitiesOnlyPromiseSerializedStops)
	{
		const auto saved = IopThread::GetMode();
		const auto skew = IopThread::LockstepSkewSetting();
		Cpu = &intCpu;
		psxCpu = &psxInt;
		psxRegs.pc = 4;
		std::memset(iopMem->Main, 0, 16);
		for (const auto mode : {IopThreadMode::Off, IopThreadMode::Lockstep, IopThreadMode::Threaded})
		{
			for (const s64 lag : {0, 128})
			{
				IopThread::s_mode = mode;
				IopThread::SetLockstepSkew(lag);
				const auto reply = PineDebug::Describe(true);
				const bool serial = mode == IopThreadMode::Off || (mode == IopThreadMode::Lockstep && !lag);
				const auto name = mode == IopThreadMode::Off ? "off" : mode == IopThreadMode::Lockstep ? "lockstep" : "threaded";
				EXPECT_NE(reply.find(fmt::format(R"("iopThread":"{}")", name)), std::string::npos);
#ifdef PCSX2_DEVBUILD
				for (const char* cap : {"iop.traps", "iop.afterAccess", "iop.change", R"("step")"})
					EXPECT_EQ(reply.find(cap) != std::string::npos, serial) << cap;
#endif
				EXPECT_EQ(PineStep::Begin(BREAKPOINT_IOP, PineStep::Kind::Into), serial);
				PineStep::Reset();
				if (mode != IopThreadMode::Off)
				{
					EXPECT_FALSE(PineStep::Begin(BREAKPOINT_IOP, PineStep::Kind::Slot));
					PineStep::Reset();
				}
			}
		}
		IopThread::SetLockstepSkew(skew);
		IopThread::s_mode = saved;
	}

	TEST_F(PineMachine, PendingSlotRevalidatesOwnerEnginePairLinkAndCanRetry)
	{
		using namespace PineStep;
		const auto cpu = BREAKPOINT_EE;
		const u32 jal = 0x0c000030;
		const auto ra = cpuRegs.GPR.r[31].UQ;
		cpuRegs.pc = 0x20;
		EXPECT_FALSE(Begin(cpu, Kind::Slot));
		std::memcpy(eeMem->Main + 0x20, &jal, 4);
		ASSERT_TRUE(Begin(cpu, Kind::Slot));
		ASSERT_FALSE(Enter(cpuRegs.pc));
		Suspend(cpu, 0xc0);
		End();
		EXPECT_EQ(SlotWord(), 0u);
		EXPECT_FALSE(Begin(BREAKPOINT_IOP, Kind::Into));
		EXPECT_FALSE(Begin(cpu, Kind::Slot));
		EXPECT_FALSE(Begin(cpu, Kind::Over));
		cpuRegs.pc += 4;
		EXPECT_FALSE(Begin(cpu, Kind::Into));
		cpuRegs.pc -= 4;
		Cpu = &intCpu;
		EXPECT_FALSE(Begin(cpu, Kind::Into));
		Cpu = &m_ee;
		cpuRegs.GPR.r[31].UD[1] ^= 1;
		EXPECT_FALSE(Begin(cpu, Kind::Into));
		cpuRegs.GPR.r[31].UQ = ra;
		std::memcpy(eeMem->Main + 0x1020, eeMem->Main + 0x20, 8);
		s_pages[0] = vtlb_private::VTLBVirtual::fromPointer(reinterpret_cast<uptr>(eeMem->Main + 4096), 0);
		EXPECT_FALSE(Begin(cpu, Kind::Into));
		s_pages[0] = vtlb_private::VTLBVirtual::fromPointer(reinterpret_cast<uptr>(eeMem->Main), 0);
		for (const auto offset : {0x20, 0x24})
		{
			eeMem->Main[offset] ^= 1;
			EXPECT_FALSE(Begin(cpu, Kind::Into));
			eeMem->Main[offset] ^= 1;
		}
		for (const auto* command : {
				 R"("op":"step","n":1,"cpu":"iop","kind":"into")",
				 R"("op":"step","n":1,"cpu":"ee","kind":"over")",
				 R"("op":"setPC","n":1,"cpu":"ee","expected":"00000024","value":"00000020")",
				 R"("op":"write","n":1,"writes":[[["ee.ram","00000024",1],"00","ff"]])"})
			EXPECT_EQ(Send(command)["error"], "conflict");
		EXPECT_TRUE(Send(R"("op":"registers","cpu":"ee")")["ok"].GetBool());
		EXPECT_TRUE(Begin(cpu, Kind::Into));
		End();
		EXPECT_TRUE(Stopped());
		EXPECT_TRUE(Pending(cpu));
		ASSERT_TRUE(Begin(cpu, Kind::Into));
		ASSERT_FALSE(Enter(cpuRegs.pc));
		cpuRegs.pc = Successor();
		EXPECT_TRUE(Finish());
		EXPECT_EQ(Get().slot, 0x24u);
		EXPECT_FALSE(Pending(cpu));
		End();
	}

	TEST_F(PineMachine, SlotRefusesInterceptedImportBeforeLink)
	{
		const u32 code[] = {0x0c000008, 0x24000005};
		psxRegs.pc = 0x20;
		std::memcpy(iopMem->Main + 0x20, code, sizeof(code));
		EXPECT_FALSE(PineStep::Begin(BREAKPOINT_IOP, PineStep::Kind::Slot));
		EXPECT_FALSE(PineStep::Active(BREAKPOINT_IOP));
		EXPECT_EQ(psxRegs.pc, 0x20u);
	}

	TEST_F(PineMachine, HandOffPauseOnResumeAndDisconnectWithoutRestartingWorkers)
	{
		static int claims;
		claims = 0;
		PineDebug::SetPauseHandoff([] {
			++claims;
			return true;
		});
		auto result = Send(R"("op":"resume")", false);
		ASSERT_TRUE(result["ok"].GetBool());
		EXPECT_EQ(result["state"], "stopped");
		EXPECT_EQ(result["reason"], "external");
		EXPECT_EQ(VMManager::GetState(), VMState::Paused);
		EXPECT_FALSE(PineDebug::OwnsPause());
		EXPECT_EQ(Send(R"("op":"resume")", false)["error"], "stale");
		m_at = result["at"].GetString();
		EXPECT_EQ(Send(R"("op":"resume")", false)["at"], m_at.c_str());
		PineDebug::Cleanup();
		EXPECT_EQ(claims, 1);
		PineDebug::AdoptPausedVM();
		PineDebug::Cleanup();
		EXPECT_EQ(claims, 2);
		EXPECT_FALSE(PineDebug::OwnsPause());
		EXPECT_EQ(VMManager::GetState(), VMState::Paused);
	}

	TEST_F(PineMachine, ResolvesContiguousVirtualRamAtOneStop)
	{
		using Page = vtlb_private::VTLBVirtual;
		const auto ee = R"("op":"translate","cpu":"ee","addr":"80000ffe","size":4)";
		const auto iop = R"("op":"translate","cpu":"iop","addr":"a0200020","size":4)";
		ASSERT_TRUE(PineDebug::ValidRequest(Parse(std::string(R"({"at":"1.1",)") + ee + "}")));
		s_pages[0x80000] = Page::fromPointer(reinterpret_cast<uptr>(eeMem->Main + 4096), 0x80000000);
		s_pages[0x80001] = Page::fromPointer(reinterpret_cast<uptr>(eeMem->Main + 8192), 0x80001000);
		auto reply = Send(ee, false);
		s_pages[0x80001] = Page::fromPointer(reinterpret_cast<uptr>(eeMem->Main), 0x80001000);
		auto hole = Send(ee);
		s_pages[0x80000] = {};
		s_pages[0x80001] = {};
		ASSERT_TRUE(reply["ok"].GetBool());
		EXPECT_EQ(reply["addr"], "00001ffe");
		EXPECT_EQ(reply["space"], "ee.ram");
		EXPECT_EQ(reply["size"].GetUint(), 4u);
		EXPECT_EQ(hole["error"], "unmapped");
		EXPECT_EQ(Send(R"("op":"translate","cpu":"ee","addr":"10000000","size":1)")["error"], "unmapped");
		EXPECT_EQ(Send(iop)["error"], "unmapped");
		s_iop_pages[0x20] = s_iop_pages[0];
		s_iop_pages[0x1f] = s_iop_pages[0] + 0x1f0000;
		reply = Send(iop, false);
		auto seam = Send(R"("op":"translate","cpu":"iop","addr":"801fffff","size":2)");
		s_iop_pages[0x20] = s_iop_pages[0x1f] = 0;
		ASSERT_TRUE(reply["ok"].GetBool());
		EXPECT_EQ(reply["space"], "iop.ram");
		EXPECT_EQ(reply["addr"], "00000020");
		EXPECT_EQ(seam["error"], "unmapped");
		EXPECT_EQ(Send(R"("op":"translate","cpu":"iop","addr":"bf801000","size":1)")["error"], "unmapped");
		PineDebug::OnPauseChanged(true);
		EXPECT_EQ(Send(iop)["error"], "stale");
	}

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

	TEST_F(PineMachine, RejectsUnpublishedAppendAndStaleReload)
	{
		const auto fields = R"("op":"read","ranges":[["ee.ram","00000000",4],["ee.ram","00000004",3]],"sequence":["ee.ram","00000008",4])";
		auto put = [](u32 offset, u32 value) { std::memcpy(eeMem->Main + offset, &value, 4); };
		put(8, 1);
		put(0, 1);
		eeMem->Main[4] = 0x11;
		EXPECT_EQ(Send(fields)["error"], "incomplete");
		eeMem->Main[5] = 0x22;
		eeMem->Main[6] = 0x33;
		put(8, 2);
		auto done = Send(fields);
		ASSERT_TRUE(done["ok"].GetBool());
		EXPECT_EQ(done["sequence"].GetUint(), 2u);
		EXPECT_EQ(done["bytes"][0], "01000000");
		EXPECT_EQ(done["bytes"][1], "112233");
		put(0, 0);
		EXPECT_EQ(Send(fields)["bytes"][0], "00000000");
		EXPECT_EQ(Send(R"("op":"read","ranges":[["ee.ram","00000000",4],["ee.ram","08000000",1]])")["error"], "unmapped");
		PineDebug::Reset();
		PineDebug::AdoptPausedVM();
		EXPECT_EQ(Send(R"("op":"write","n":1,"writes":[[["ee.ram","00000000",4],"00000000","02000000"]])")["error"], "stale");
		EXPECT_EQ(eeMem->Main[0], 0);
	}

	TEST_F(PineMachine, AppendDuringReadRequiresPublishedHeaderAndEntirePayload)
	{
		for (const bool iop : {false, true})
		{
			const char* space = iop ? "iop.ram" : "ee.ram";
			auto* ram = iop ? iopMem->Main : eeMem->Main;
			std::string expected;
			for (u32 count = 1; count <= 100; count++)
			{
				SCOPED_TRACE(fmt::format("{} record {}", space, count));
				const auto read = fmt::format(
					R"("op":"read","ranges":[["{0}","00000000",4],["{0}","00000008",{1}]],"sequence":["{0}","00000004",4])",
					space, count * 3);
				u32 sequence = 2 * count - 1;
				std::memcpy(ram + 4, &sequence, 4);
				std::memcpy(ram, &count, 4);
				auto* record = ram + 8 + 3 * (count - 1);
				const u8 data[] = {static_cast<u8>(count), static_cast<u8>(count * 13), static_cast<u8>(255 - count)};
				const u32 split = count % 3;
				std::memcpy(record, data, split);
				const auto partial = Send(read);
				ASSERT_FALSE(partial["ok"].GetBool());
				ASSERT_EQ(partial["error"], "incomplete");
				ASSERT_FALSE(partial.HasMember("bytes"));

				std::memcpy(record + split, data + split, 3 - split);
				sequence++;
				std::memcpy(ram + 4, &sequence, 4);
				expected += fmt::format("{:02x}{:02x}{:02x}", data[0], data[1], data[2]);
				const auto retry = Send(read);
				ASSERT_TRUE(retry["ok"].GetBool());
				ASSERT_EQ(retry["sequence"].GetUint(), sequence);
				ASSERT_EQ(retry["bytes"].Size(), 2u);
				ASSERT_EQ(retry["bytes"][0].GetString(), fmt::format("{:02x}000000", count));
				ASSERT_EQ(retry["bytes"][1].GetString(), expected);
			}
		}
	}

	TEST_F(PineMachine, MixedWritesRetryAfterReloadOverlapAndMismatch)
	{
		u32 n = 0;
		for (u32 i = 0; i < 100; i++)
		{
			SCOPED_TRACE(i);
			const u32 addr = 0x100 + i;
			const u8 ee = i + 1;
			const u8 iop = 255 - i;
			eeMem->Main[addr] = ee;
			iopMem->Main[addr] = iop;
			const auto first = fmt::format(R"([["ee.ram","{:08x}",1],"{:02x}","{:02x}"])", addr, ee, iop);
			const auto second = fmt::format(R"([["iop.ram","{:08x}",1],"{:02x}","{:02x}"])", addr, iop, ee);
			const auto write = [&](const std::string& batch) {
				return Send(fmt::format(R"("op":"write","n":{},"writes":[{}])", ++n, batch));
			};
			const auto batch = first + "," + second;
			PineDebug::Reset();
			PineDebug::AdoptPausedVM();
			s_ee_words = s_iop_words = 0;
			const auto unchanged = [&] {
				EXPECT_EQ(eeMem->Main[addr], ee);
				EXPECT_EQ(iopMem->Main[addr], iop);
				EXPECT_EQ(s_ee_words, 0u);
				EXPECT_EQ(s_iop_words, 0u);
				EXPECT_FALSE(PineDebug::Dirty());
			};
			ASSERT_EQ(write(batch)["error"], "stale");
			unchanged();
			m_at = Parse(PineDebug::Describe(true))["at"].GetString();
			ASSERT_EQ(write(batch + "," + (i % 2 ? first : second))["error"], "conflict");
			unchanged();
			ASSERT_EQ(write(first + fmt::format(R"(,[["iop.ram","{:08x}",1],"00","{:02x}"])", addr, ee))["error"], "mismatch");
			unchanged();
			const auto retry = write(batch);
			ASSERT_TRUE(retry["ok"].GetBool());
			ASSERT_EQ(retry["edit"].GetUint(), n);
			ASSERT_EQ(eeMem->Main[addr], iop);
			ASSERT_EQ(iopMem->Main[addr], ee);
			ASSERT_EQ(s_ee_words, 1u);
			ASSERT_EQ(s_iop_words, 1u);
			m_at = retry["at"].GetString();
			const auto undo = Send(fmt::format(R"("op":"undo","n":{},"edit":{})", n + 1, n));
			n++;
			ASSERT_TRUE(undo["ok"].GetBool());
			ASSERT_EQ(eeMem->Main[addr], ee);
			ASSERT_EQ(iopMem->Main[addr], iop);
			ASSERT_FALSE(PineDebug::Dirty());
			m_at = undo["at"].GetString();
		}
	}

	TEST_F(PineMachine, TrialNeedsApprovedInputAndNonAmbiguousControls)
	{
		const std::string sha(64, '0');
		const auto load = R"("op":"load","n":1,"input":")" + sha + R"(","image":[],"pad":)";
		EXPECT_EQ(Send(load + "[]")["error"], "wrongImage");
		EXPECT_EQ(Send(load + R"([[1,1,"-"],[1,1,"cross"]])")["error"], "invalid");
		for (const char* state : {"cross:2", "cross:96+right:77 1 2 3 4", "- 0 127 128 255", "l2:255+r2:0"})
			EXPECT_EQ(Send(load + R"([[2,1,")" + state + R"("]])")["error"], "wrongImage") << state;
		for (const char* state : {"cross:", "cross:256", "cross:-1", "cross:1x", "cross:1:2", "cross+cross",
				 "cross:2+cross:1", "cross+", "+cross", "up++down", "- 0 1 2", "- 1 2 3 4 5", "- 1 2 3 256",
				 "- 1 2 3 4x", "- 1 2 3 4#5", "- 1 2 3 -1", "- 1 2 3 4+up", "- 1 2 3 4:5"})
			EXPECT_EQ(Send(load + R"([[2,1,")" + state + R"("]])")["error"], "invalid") << state;
		EXPECT_EQ(Send(load + R"([[2,1,"start+cross"]])")["error"], "wrongImage");
		const auto edit = R"("op":"edit","n":1,"image":")" + sha + R"(","writes":[[["ee.ram","00000000",4],"55555555","01000000"]],)";
		EXPECT_EQ(Send(edit + R"("event":1,"code":true)")["error"], "invalid");
		EXPECT_EQ(Send(edit + R"("event":0)")["error"], "invalid");
		EXPECT_EQ(Send(edit + R"("event":1)")["error"], "unavailable");
		EXPECT_EQ(eeMem->Main[0], 0x55);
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

	TEST_F(PineMachine, CyclesPreserveUnsignedPrecisionForEachProcessor)
	{
		const auto description = Parse(PineDebug::Describe(false));
		bool advertised = false;
		for (const auto& cap : description["caps"].GetArray())
			advertised |= cap == "cycles64";
		EXPECT_TRUE(advertised);

		cpuRegs.cycle = UINT64_MAX;
		psxRegs.cycle = (u64{1} << 53) + 1;
		CheckCycles("ee", UINT64_MAX);
		CheckCycles("iop", (u64{1} << 53) + 1);
		EXPECT_EQ(cpuRegs.cycle, UINT64_MAX);
		EXPECT_EQ(psxRegs.cycle, (u64{1} << 53) + 1);
	}

	TEST_F(PineMachine, CyclesKeepEpochAcrossLowWordRollover)
	{
		cpuRegs.cycle = UINT32_MAX;
		psxRegs.cycle = UINT32_MAX - 2;
		CheckCycles("ee", UINT32_MAX);
		CheckCycles("iop", UINT32_MAX - 2);
		const std::string epoch = m_at.substr(0, m_at.find('.'));
		PineDebug::OnPauseChanged(false);
		VMManager::Internal::SetStateForTests(VMState::Running);
		EXPECT_EQ(Send(R"("op":"registers","cpu":"iop")")["error"], "stale");
		cpuRegs.cycle += 34;
		psxRegs.cycle += 4;
		VMManager::Internal::SetStateForTests(VMState::Paused);
		PineDebug::OnPauseChanged(true);
		EXPECT_EQ(Send(R"("op":"registers","cpu":"ee")")["error"], "stale");
		m_at = Parse(PineDebug::Describe(true))["at"].GetString();
		EXPECT_EQ(m_at.substr(0, m_at.find('.')), epoch);
		CheckCycles("ee", (u64{1} << 32) + 33);
		CheckCycles("iop", (u64{1} << 32) + 1);
	}

	TEST_F(PineMachine, CyclesUseNewEpochAfterReload)
	{
		cpuRegs.cycle = (u64{7} << 32) + 5;
		psxRegs.cycle = (u64{2} << 32) + 3;
		CheckCycles("ee", cpuRegs.cycle);
		CheckCycles("iop", psxRegs.cycle);
		const std::string epoch = m_at.substr(0, m_at.find('.'));
		PineDebug::Reset();
		cpuRegs.cycle = 5;
		psxRegs.cycle = 3;
		PineDebug::AdoptPausedVM();
		EXPECT_EQ(Send(R"("op":"registers","cpu":"iop")")["error"], "stale");
		m_at = Parse(PineDebug::Describe(true))["at"].GetString();
		EXPECT_NE(m_at.substr(0, m_at.find('.')), epoch);
		CheckCycles("ee", 5);
		CheckCycles("iop", 3);
	}

	TEST_F(PineMachine, ReportsGsAvailabilityWithoutReadingHandlers)
	{
		const auto result = Send(R"("op":"registers","cpu":"ee")");
		ASSERT_TRUE(result["ok"].GetBool());
		const auto& groups = result["groups"];
		ASSERT_EQ(groups.Size(), 7u);
		const auto& gs = groups[6];
		EXPECT_EQ(gs["name"], "GS");
		if (gs.HasMember("unavailable"))
		{
			EXPECT_EQ(gs["unavailable"], "cpuThread");
			EXPECT_TRUE(gs["registers"].Empty());
			return;
		}
		ASSERT_EQ(gs["registers"].Size(), 19u);
		for (const auto& item : gs["registers"].GetArray())
		{
			EXPECT_EQ(item["value"].GetStringLength(), 16u);
			EXPECT_EQ(item["readOnly"], "mmio");
			EXPECT_FALSE(item.HasMember("mask"));
		}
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

	TEST_F(PineMachine, FullRegisterMaskAndUndo)
	{
		const auto saved = psxRegs.GPR.n.hi;
		psxRegs.GPR.n.hi = 0x11224488;
		const auto result = Send(R"("op":"registers","cpu":"iop")");
		ASSERT_TRUE(result["ok"].GetBool());
		const auto& bank = result["groups"][0]["registers"];
		const u32 index = bank[33]["name"] == "hi" || bank[33]["name"] == "HI" ? 33 : 34;
		EXPECT_EQ(bank[index]["value"], "11224488");
		EXPECT_TRUE(bank[index].HasMember("mask"));
		EXPECT_FALSE(Send(R"("op":"setRegister","cpu":"iop","group":"GPR","index":32,"expected":"00000000","value":"00000040","n":1)")["ok"].GetBool());
		const auto change = Send(std::string(R"("op":"setRegister","cpu":"iop","group":"GPR","expected":"11224488","value":"12345678","n":2,"index":)") + std::to_string(index));
		ASSERT_TRUE(change["ok"].GetBool());
		EXPECT_EQ(psxRegs.GPR.n.hi, 0x12345678u);
		m_at = change["at"].GetString();
		ASSERT_TRUE(Send(R"("op":"undo","n":3,"edit":2)")["ok"].GetBool());
		EXPECT_EQ(psxRegs.GPR.n.hi, 0x11224488u);
		psxRegs.GPR.n.hi = saved;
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
	TEST_F(PineMachine, InstalledIopPointOnlyOwnsPauseAfterEffectiveHit)
	{
		psxCpu = &psxInt;
		psxRegs.pc = 0x24;
		std::memset(iopMem->Main + psxRegs.pc, 0, 4);
		ASSERT_TRUE(Send(R"("op":"breakpoint","n":1,"cpu":"iop","addr":"00000024","action":"add","enabled":false)")["ok"].GetBool());
		const auto list = Send(R"("op":"breakpoints","cpu":"iop")");
		ASSERT_EQ(list["points"].Size(), 1u);
		EXPECT_TRUE(list["points"][0]["owned"].GetBool());
		EXPECT_FALSE(list["points"][0]["enabled"].GetBool());
		EXPECT_FALSE(CheckIOPDebugStop());
		ASSERT_TRUE(Send(R"("op":"breakpoint","n":2,"cpu":"iop","addr":"00000024","action":"replace","previous":"00000024","enabled":true)")["ok"].GetBool());
		PineDebug::OnPauseChanged(false);
		ASSERT_FALSE(PineDebug::OwnsPause());
		ASSERT_TRUE(CheckIOPDebugStop());
		PineDebug::OnPauseChanged(true);
		EXPECT_TRUE(PineDebug::OwnsPause());
		PineDebug::OnPauseChanged(true);
		EXPECT_FALSE(PineDebug::OwnsPause());
		m_at = Parse(PineDebug::Describe(true))["at"].GetString();
		EXPECT_EQ(Send(R"("op":"write","n":3,"writes":[[["iop.ram","00000000",1],"77","aa"]])")["error"], "denied");
		EXPECT_EQ(iopMem->Main[0], 0x77);
		PineDebug::Cleanup();
		EXPECT_FALSE(CBreakPoints::IsPineBreakpoint(BREAKPOINT_IOP, 0x24));
		EXPECT_EQ(VMManager::GetState(), VMState::Paused);
	}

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

	TEST_F(PineMachine, ReplaceOwnedPointAndReadBoundedLog)
	{
		Cpu = &intCpu;
		cpuRegs.pc = 0x24;
		ASSERT_TRUE(Send(R"("op":"breakpoint","n":1,"cpu":"ee","addr":"00000024","action":"add","enabled":false)")["ok"].GetBool());
		EXPECT_FALSE(CheckEEDebugStop(cpuRegs.pc));
		const auto initial = Send(R"("op":"breakpoints","cpu":"ee")");
		ASSERT_TRUE(Send(R"("op":"breakpoint","n":2,"cpu":"ee","addr":"00000024","action":"replace","previous":"00000024","description":"test","maxHits":1,"log":true,"format":"{{x}} {pc} {v0} {1.5}","continue":true)")["ok"].GetBool());
		const auto current = Send(R"("op":"breakpoints","cpu":"ee")");
		ASSERT_TRUE(initial.HasMember("revision") && current.HasMember("revision"));
		EXPECT_NE(current["revision"], initial["revision"]);
		EXPECT_EQ(current["revision"].GetStringLength(), 64u);
		EXPECT_FALSE(CheckEEDebugStop(cpuRegs.pc));
		EXPECT_FALSE(CheckEEDebugStop(cpuRegs.pc));
		const auto log = Send(R"("op":"pointLog","offset":0,"limit":8)");
		ASSERT_TRUE(log["ok"].GetBool());
		ASSERT_EQ(log["rows"].Size(), 1u);
		const auto& row = log["rows"][0];
		EXPECT_EQ(row["pc"], "00000024");
		EXPECT_EQ(row["values"][0], "0000000000000024");
		ASSERT_TRUE(row.HasMember("kinds"));
		EXPECT_EQ(row["kinds"][0], "u64");
		EXPECT_EQ(row["kinds"][2], "f64");
		EXPECT_EQ(row["values"][2], "3ff8000000000000");
		EXPECT_EQ(log["offset"].GetUint(), 0u);
		const auto tail = Send(R"("op":"breakpoints","cpu":"ee","offset":1,"limit":1)");
		EXPECT_NE(tail["revision"], current["revision"]);
		EXPECT_EQ(tail["offset"].GetUint(), 1u);
		EXPECT_EQ(tail["total"].GetUint(), 1u);
		EXPECT_EQ(tail["revision"], Send(R"("op":"breakpoints","cpu":"ee")")["revision"]);
		EXPECT_EQ(log["dropped"].GetUint(), 0u);
		EXPECT_FALSE(Send(R"("op":"breakpoint","n":3,"cpu":"ee","addr":"00000028","action":"replace","previous":"00000024","format":"{x","log":true)")["ok"].GetBool());
		const auto list = Send(R"("op":"breakpoints","cpu":"ee")");
		ASSERT_EQ(list["points"].Size(), 1u);
		const auto& point = list["points"][0];
		EXPECT_EQ(point["addr"], "00000024");
		EXPECT_EQ(point["description"], "test");
		EXPECT_EQ(point["hits"].GetUint(), 1u);
		EXPECT_FALSE(point["enabled"].GetBool());
	}

	TEST_F(PineMachine, BoundedStepAndPointOptions)
	{
		for (const char* options : {R"("ms":0)", R"("ms":120001)", R"("frames":0)", R"("frames":601)", R"("extra":2)"})
			EXPECT_FALSE(Send(std::string(R"("op":"step","n":1,"cpu":"ee","kind":"into",)") + options)["ok"].GetBool());
		for (const char* options : {R"("format":"{pc}")", R"("log":1)", R"("continue":true,"temporary":true)", R"("previous":"00000024")"})
			EXPECT_FALSE(Send(std::string(R"("op":"breakpoint","n":1,"cpu":"ee","action":"add","addr":"00000024",)") + options)["ok"].GetBool());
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

	TEST_F(PineMachine, PointSampleFreezesBothListsWhileCountersAdvance)
	{
		Cpu = &intCpu;
		cpuRegs.pc = 0x28;
		const u32 store = 0xac020040;
		std::memcpy(eeMem->Main + cpuRegs.pc, &store, sizeof(store));
		ASSERT_TRUE(Send(R"("op":"breakpoint","n":1,"cpu":"ee","action":"add","addr":"00000024","continue":true,"log":true)")["ok"].GetBool());
		ASSERT_TRUE(Send(R"("op":"watchpoint","n":2,"cpu":"ee","action":"add","access":"write","range":["ee.ram","00000040",4],"continue":true,"log":true)")["ok"].GetBool());
		const auto stopped = Send(R"("op":"breakpoints","cpu":"ee")");
		VMManager::Internal::SetStateForTests(VMState::Running);
		PineDebug::OnPauseChanged(false);
		cpuRegs.cycle = UINT64_MAX;
		const char* start = R"({"op":"samplePoints","cpu":"ee","offset":0,"limit":1})";
		const auto first = Parse(PineDebug::Execute(start, true));
		ASSERT_TRUE(first["ok"].GetBool());
		EXPECT_FALSE(first.HasMember("at"));
		EXPECT_EQ(first["cpu"], "ee");
		EXPECT_EQ(first["cycle"], "18446744073709551615");
		EXPECT_EQ(first["revision"], stopped["revision"]);
		EXPECT_EQ(first["total"].GetUint(), 2u);
		EXPECT_TRUE(first["more"].GetBool());
		EXPECT_EQ(first["points"], stopped["points"]);
		EXPECT_TRUE(first["watches"].Empty());
		const auto next = [&](const char* cpu, u32 offset) {
			return Parse(PineDebug::Execute(fmt::format(
				R"({{"op":"samplePoints","cpu":"{}","offset":{},"limit":1,"publication":{}}})",
				cpu, offset, first["publication"].GetUint()), true));
		};
		cpuRegs.cycle = 1;
		EXPECT_FALSE(CheckEEDebugStop(cpuRegs.pc));
		const auto sample = Parse(PineDebug::Execute(R"({"op":"sample"})", true));
		EXPECT_GT(sample["publication"].GetUint(), first["publication"].GetUint());
		EXPECT_EQ(next("iop", 1)["error"], "stale");
		EXPECT_EQ(next("ee", 3)["error"], "stale");
		const auto tail = next("ee", 1);
		ASSERT_TRUE(tail["ok"].GetBool());
		for (const char* key : {"epoch", "frame", "cycle", "cpu", "publication", "total", "revision"})
			EXPECT_EQ(tail[key], first[key]) << key;
		EXPECT_TRUE(tail["points"].Empty());
		EXPECT_EQ(tail["watches"], stopped["watches"]);
		EXPECT_FALSE(tail["more"].GetBool());
		const auto fresh = Parse(PineDebug::Execute(R"({"op":"samplePoints","cpu":"ee","offset":0,"limit":2})", true));
		ASSERT_TRUE(fresh["ok"].GetBool());
		EXPECT_EQ(fresh["watches"][0]["hits"].GetUint(), 1u);
		EXPECT_NE(fresh["revision"], first["revision"]);
		EXPECT_EQ(next("ee", 1)["error"], "stale");
		EXPECT_EQ(VMManager::GetState(), VMState::Running);
	}

	TEST_F(PineMachine, PointSamplesExpireOnCleanupAndReset)
	{
		const auto live = Parse(PineDebug::Describe(false));
		for (const auto& cap : live["caps"].GetArray())
			EXPECT_NE(cap, "samplePoints");
		psxRegs.cycle = (u64{1} << 53) + 1;
		const char* start = R"({"op":"samplePoints","cpu":"iop","offset":0,"limit":1})";
		EXPECT_EQ(Parse(PineDebug::Execute(start, false))["error"], "denied");
		const auto first = Parse(PineDebug::Execute(start, true));
		ASSERT_TRUE(first["ok"].GetBool());
		EXPECT_EQ(first["cycle"], "9007199254740993");
		EXPECT_EQ(first["cpu"], "iop");
		PineDebug::Reset();
		ASSERT_TRUE(CBreakPoints::AddPinePoint(BREAKPOINT_IOP, 0x100, 0, MEMCHECK_INVALID, true));
		const auto second = Parse(PineDebug::Execute(start, true));
		CBreakPoints::RemovePinePoint(BREAKPOINT_IOP, 0x100, 0, true);
		ASSERT_TRUE(second["ok"].GetBool());
		EXPECT_NE(first["epoch"], second["epoch"]);
		EXPECT_NE(first["publication"], second["publication"]);
		const auto next = fmt::format(R"({{"op":"samplePoints","cpu":"iop","offset":1,"limit":1,"publication":{}}})",
			second["publication"].GetUint());
		EXPECT_TRUE(Parse(PineDebug::Execute(next, true))["ok"].GetBool());
		PineDebug::Cleanup();
		EXPECT_EQ(Parse(PineDebug::Execute(next, true))["error"], "stale");
	}

	TEST_F(PineMachine, TemporaryPointsCountTowardPublicationQuota)
	{
		m_ee.Reset = [] {};
		for (u32 i = 1; i <= 257; ++i)
			CBreakPoints::AddBreakPoint(BREAKPOINT_EE, i * 4, true);
		const auto result = Parse(PineDebug::Execute(R"({"op":"samplePoints","cpu":"ee","offset":0,"limit":1})", true));
		for (u32 i = 1; i <= 257; ++i)
			CBreakPoints::RemoveBreakPoint(BREAKPOINT_EE, i * 4);
		EXPECT_EQ(result["error"], "quota");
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

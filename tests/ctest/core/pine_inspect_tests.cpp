// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "Catalog/Json.h"
#include "DebugTools/PineInspect.h"
#include "DebugTools/DebugInterface.h"
#include "DebugTools/SymbolGuardian.h"
#include "IopMem.h"
#include "MemoryTypes.h"
#include "R3000A.h"
#include "VMManager.h"
#include "VUmicro.h"
#include "ps2/BiosTools.h"
#include "vtlb.h"

#include <gtest/gtest.h>

#include <cstring>

namespace
{
	using rapidjson::Document;

	Document Decode(const std::string& text)
	{
		Document result;
		EXPECT_TRUE(Catalog::ParseJson(text, &result)) << text;
		return result;
	}

	TEST(PineInspectSchema, RejectsMalformedAndOverLimitRequests)
	{
		for (const auto* input : {
				 R"({"op":"readLocal","at":"1.1","range":["vu0.data","00000fff",2]})",
				 R"({"op":"readLocal","at":"1.1","range":["vu1.data","00000000",4097]})",
				 R"({"op":"readLocal","at":"1.1","range":["ee.scratch","ffffffff",1]})",
				 R"({"op":"readLocal","at":"1.1","range":["ee.scratch","00000000",0]})",
				 R"({"op":"readLocal","at":"1.1","range":["ee.va","00000000",4]})",
				 R"({"op":"readLocal","at":"1.1","range":["vu0.micro"]})",
				 R"({"op":"variables","at":"1.1","cpu":"ee","scope":"global","limit":65,"query":""})",
				 R"({"op":"modules","at":"1.1","cpu":"vu1","limit":1})",
				 R"({"op":"assemble","cpu":"ee","addr":"00000000","lines":["nop"]})",
				 R"({"op":"assemble","at":"1.1","cpu":"ee","addr":"00000001","lines":["nop"]})",
				 R"({"op":"assemble","at":"1.1","cpu":"ee","addr":"fffffffc","lines":["nop","nop"]})",
				 R"({"op":"assemble","at":"1.1","cpu":"ee","addr":"00000000","lines":[]})",
				 R"({"op":"assemble","at":"1.1","cpu":"ee","addr":"00000000","lines":[123]})",
				 R"({"op":"assemble","at":"1.1","cpu":"ee","addr":"00000000","lines":["nop\nnop"]})",
				 R"({"op":"function","at":"1.1","cpu":"iop","addr":"00000000","count":257})",
				 R"({"op":"evaluate","at":"1.1","cpu":"ee","expr":"x","extra":true})",
				 R"({"op":"evaluate","at":"1.1","cpu":"ee","expr":false})"})
		{
			const auto request = Decode(input);
			EXPECT_FALSE(PineDebug::ValidInspect(request)) << input;
			EXPECT_EQ(Decode(PineDebug::InspectExtra(request))["error"], "invalid");
		}
	}

#ifdef PCSX2_RECOMPILER_TESTS
	class PineInspect : public ::testing::Test
	{
	protected:
		const VMState m_state = VMManager::GetState();
		const uptr* const m_map = psxMemRLUT;
		uptr m_pages[128] = {};
		IopVM_MemoryAllocMess* const m_memory = iopMem;
		const u32 m_modules = CurrentBiosInformation.iopModListAddr;
		const u32 m_reg = psxRegs.GPR.r[2];
		const u32 m_sp = psxRegs.GPR.r[29];
		const u32 m_pc = psxRegs.pc;
		ccc::SymbolSourceHandle m_source;

		void SetUp() override
		{
			VMManager::Internal::SetStateForTests(VMState::Paused);
			iopMem = new IopVM_MemoryAllocMess;
			m_pages[0] = reinterpret_cast<uptr>(iopMem->Main);
			psxMemRLUT = m_pages;
			std::memset(iopMem->Main, 0, 4096);
			psxRegs.pc = 0x108;
			psxRegs.GPR.r[2] = 0x12345678;
			psxRegs.GPR.r[29] = 0x200;
		}

		void TearDown() override
		{
			if (m_source.valid())
			{
				R3000SymbolGuardian.ReadWrite([&](ccc::SymbolDatabase& db) {
					db.destroy_symbols_from_source(m_source, true);
					db.symbol_sources.mark_symbol_for_destruction(m_source, &db);
					db.destroy_marked_symbols();
				});
			}
			psxMemRLUT = m_map;
			delete iopMem;
			iopMem = m_memory;
			psxRegs.pc = m_pc;
			psxRegs.GPR.r[2] = m_reg;
			psxRegs.GPR.r[29] = m_sp;
			CurrentBiosInformation.iopModListAddr = m_modules;
			VMManager::Internal::SetStateForTests(m_state);
		}

		void Store(u32 addr, u32 word)
		{
			std::memcpy(iopMem->Main + addr, &word, sizeof(word));
		}

		Document Send(const std::string& fields)
		{
			return Decode(PineDebug::InspectExtra(Decode("{\"at\":\"1.1\"," + fields + "}")));
		}
	};

	TEST_F(PineInspect, AssemblesAllLinesAtTheirOwnAddressesWithoutWriting)
	{
		auto result = Send(R"("op":"assemble","cpu":"iop","addr":"00000100","lines":["addiu v0, zero, -1","bne $v0, $0, 0x100","nop","jr ra"])");
		ASSERT_TRUE(result["ok"].GetBool());
		EXPECT_EQ(result["bytes"], "ffff0224feff4014000000000800e003");
		EXPECT_EQ(result["words"][1], "1440fffe");
		EXPECT_EQ(iopMem->Main[0x100], 0);
		result = Send(R"("op":"assemble","cpu":"iop","addr":"00000100","lines":["nop","bad.op"])");
		EXPECT_EQ(result["error"], "invalid");
		EXPECT_EQ(result["addr"], "00000104");
		EXPECT_FALSE(result.HasMember("words"));
		result = Send(R"("op":"assemble","cpu":"ee","addr":"00000000","lines":["daddiu v0,zero,1"])");
		ASSERT_TRUE(result["ok"].GetBool());
		EXPECT_EQ(result["words"][0], "64020001");
	}

	TEST_F(PineInspect, RejectsUnsafeOrAmbiguousOperands)
	{
		for (const auto* line : {"daddiu v0,zero,1", "lq v0,0(sp)", "addiu ra,ra,0x10000", "j 0x10000000", "j 3",
				 "beq r2,r3,0x400000", "addiu a,r0,1", "jal [0x10]", "sll t0,t1,0x20", "lw r1,1(x)", "jr $32"})
		{
			auto reply = Send(std::string(R"("op":"assemble","cpu":"iop","addr":"00000000","lines":[")") + line + R"("])");
			EXPECT_FALSE(reply["ok"].GetBool()) << line;
		}
	}

	TEST_F(PineInspect, ConditionsAreRestrictedToRegistersAndConstants)
	{
		auto& cpu = DebugInterface::get(BREAKPOINT_IOP);
		EXPECT_EQ(PineDebug::EvaluateCondition(cpu, "(sp & 0xff) == 0"), 1u);
		EXPECT_EQ(PineDebug::EvaluateCondition(cpu, "r29 != 200"), 0u);
		EXPECT_FALSE(PineDebug::EvaluateCondition(cpu, "[sp]"));
		EXPECT_FALSE(PineDebug::EvaluateCondition(cpu, "guest_symbol"));
		EXPECT_FALSE(PineDebug::EvaluateCondition(cpu, "1 / 0"));
	}

	TEST_F(PineInspect, RegisterExpressionsAndMappedLoads)
	{
		Store(0x204, 0xdeadbeef);
		auto result = Send(R"("op":"evaluate","cpu":"iop","expr":"[sp + 4, 4] ^ $v0")");
		ASSERT_TRUE(result["ok"].GetBool());
		EXPECT_EQ(result["value"], "00000000cc99e897");
		result = Send(R"json("op":"evaluate","cpu":"iop","expr":"pc + 2 * 0d10 + (1 << 4) + ($29 & 0xff)")json");
		ASSERT_TRUE(result["ok"].GetBool());
		EXPECT_EQ(result["value"], "000000000000012c");
		for (const auto* expr : {"[0x1f801000]", "[0xffffffff,2]", "1 / 0", "1 % 0", "[0,3]", "1 << 40", "(1+2", "$35",
				 "1 1", "--------------------------1", "1 +", "0xfffffffffffffffff", "1 >> -1"})
		{
			auto reply = Send(std::string(R"("op":"evaluate","cpu":"iop","expr":")") + expr + "\"");
			EXPECT_FALSE(reply["ok"].GetBool()) << expr;
		}
		VMManager::Internal::SetStateForTests(VMState::Running);
		EXPECT_EQ(Send(R"("op":"evaluate","cpu":"iop","expr":"pc")")["error"], "stale");
	}

	TEST_F(PineInspect, LazyPredicatesUseHitRegistersAndRejectMalformedCode)
	{
		auto& cpu = DebugInterface::get(BREAKPOINT_IOP);
		auto point = PineDebug::CompilePoint(cpu, "PC == 108 ? (SP >= 200 && $2 == $V0) : pc == 10c ? [sp] : 0");
		ASSERT_TRUE(point);
		EXPECT_EQ(point(cpu, 0x108), 1u);
		Store(0x200, 7);
		EXPECT_EQ(point(cpu, 0x10c), 7u);
		psxRegs.GPR.r[29] = 0x1f801000;
		EXPECT_EQ(point(cpu, 0x110), 0u);
		EXPECT_FALSE(point(cpu, 0x10c));
		EXPECT_EQ(PineDebug::EvaluatePoint(cpu, "!0 && (1 || [sp]) && !(0 && (1 / 0))"), 1u);
		EXPECT_EQ(PineDebug::EvaluatePoint(cpu, "1 < 2 && 2 <= 2 && 4 > 2 && 1+2*3 == 7"), 1u);
		EXPECT_EQ(PineDebug::EvaluatePoint(cpu, "(s8 == fp) && ($HI == hi) && (LO == lo)"), 1u);
		for (const auto* expr : {"1 ? 3", "1 ? : 0", "0 && (", "0 && unknown", "1 || $32", "1 ||", "0 && 1 /"})
			EXPECT_FALSE(PineDebug::CompilePoint(cpu, expr)) << expr;
	}

	TEST_F(PineInspect, CheckedReadsRequireAlignmentAndRespectExecutionBudget)
	{
		auto& cpu = DebugInterface::get(BREAKPOINT_IOP);
		Store(0, 0xabcdef01);
		EXPECT_EQ(PineDebug::EvaluatePoint(cpu, "[0,8]"), 0xabcdef01u);
		EXPECT_EQ(PineDebug::EvaluatePoint(cpu, "[0x80000002,2]"), 0xabcdu);
		EXPECT_EQ(PineDebug::EvaluatePoint(cpu, "[1,1]"), 0xefu);
		for (const auto* expr : {"[1,2]", "[2]", "[4,8]", "[0,0]", "[4.0]", "[0,4.0]", "[0x1f801000]"})
			EXPECT_FALSE(PineDebug::EvaluatePoint(cpu, expr)) << expr;
		std::string expr = "[4]";
		for (int i = 1; i < 16; i++)
			expr += "+[4]";
		EXPECT_EQ(PineDebug::EvaluatePoint(cpu, expr), 0u);
		EXPECT_FALSE(PineDebug::EvaluatePoint(cpu, expr + "+[4]"));
		EXPECT_EQ(PineDebug::EvaluatePoint(cpu, "0 && (" + expr + "+[4])"), 0u);
		expr = "1";
		for (int i = 1; i <= 64; i++)
			expr += "+1";
		EXPECT_FALSE(PineDebug::CompilePoint(cpu, expr));
	}

	TEST_F(PineInspect, RelativeOperandUsesSelectedProcessorAndSignedOffset)
	{
		auto& cpu = DebugInterface::get(BREAKPOINT_IOP);
		auto& ee = DebugInterface::get(BREAKPOINT_EE);
		Store(0x108, 0x8fa2fffc); // lw v0,-4(sp)
		Store(0x1fc, 0x87654321);
		EXPECT_EQ(PineDebug::EvaluatePoint(cpu, "load"), 0x1fcu);
		EXPECT_EQ(PineDebug::EvaluatePoint(cpu, "[target]"), 0x87654321u);
		EXPECT_FALSE(PineDebug::EvaluatePoint(cpu, "store"));
		Store(0x108, 0xafa2fe00); // sw v0,-512(sp)
		EXPECT_EQ(PineDebug::EvaluatePoint(cpu, "store"), 0u);
		EXPECT_FALSE(PineDebug::EvaluatePoint(cpu, "load"));
		Store(0x108, 0);
		EXPECT_FALSE(PineDebug::EvaluatePoint(cpu, "target"));
		Store(0x10c, 0x8fa2fffc);
		auto point = PineDebug::CompilePoint(cpu, "load");
		ASSERT_TRUE(point);
		EXPECT_EQ(point(cpu, 0x10c), 0x1fcu);
		EXPECT_FALSE(point(cpu, 0x1f801000));
		EXPECT_EQ(point(cpu, 0x1f801000, {0, true, false}), 0u);
		EXPECT_FALSE(point(cpu, 0x10c, {0x1fc, false, true}));
		auto event = PineDebug::CompilePoint(cpu, "target == store && [target] == 87654321");
		ASSERT_TRUE(event);
		EXPECT_EQ(event(cpu, 0, {0x800001fc, false, true}), 1u);
		EXPECT_FALSE(event(cpu, 0, {0x1f801000, false, true}));

		const auto sp = ee.getRegister(EECAT_GPR, 29);
		const auto pc = ee.getPC();
		auto* old_map = vtlb_private::vtlbdata.vmap;
		auto* old_ram = eeMem;
		eeMem = new EEVM_MemoryAllocMess;
		auto page = vtlb_private::VTLBVirtual::fromPointer(reinterpret_cast<uptr>(eeMem->Main), 0);
		vtlb_private::vtlbdata.vmap = &page;
		std::memcpy(eeMem->Main, iopMem->Main + 0x10c, 4);
		ee.setPc(0);
		ee.setRegister(EECAT_GPR, 29, u128::From32(0x400));
		EXPECT_EQ(PineDebug::EvaluatePoint(ee, "load"), 0x3fcu);
		EXPECT_EQ(point(cpu, 0x10c), 0x1fcu);
		ee.setPc(pc);
		ee.setRegister(EECAT_GPR, 29, sp);
		vtlb_private::vtlbdata.vmap = old_map;
		delete eeMem;
		eeMem = old_ram;
	}

	TEST_F(PineInspect, FloatingRegistersUseEeBitsAndFiniteArithmetic)
	{
		auto& cpu = DebugInterface::get(BREAKPOINT_IOP);
		for (const auto* expr : {"f0", "$f31", "f32", "1.5 % 2", "1.0 << 1", "~.25", "2 / 0.0", "1.0e999"})
			EXPECT_FALSE(PineDebug::EvaluatePoint(cpu, expr)) << expr;
		auto& ee = DebugInterface::get(BREAKPOINT_EE);
		const auto saved = ee.getRegister(EECAT_FPR, 2);
		ee.setRegister(EECAT_FPR, 2, u128::From32(0xbfc00000));
		auto result = Send(R"("op":"evaluate","cpu":"ee","expr":"$f2 + 2.5")");
		auto point = PineDebug::CompilePoint(ee, "f2 < -.5 && F2 * 2 == -3.0");
		EXPECT_EQ(PineDebug::EvaluatePoint(ee, "f2 < -.5 && F2 * 2 == -3.0"), 1u);
		ee.setRegister(EECAT_FPR, 2, u128::From32(0x7fffffff));
		EXPECT_EQ(PineDebug::EvaluatePoint(ee, "f2 > 3.5e38"), 1u);
		ee.setRegister(EECAT_FPR, 2, saved);
		ASSERT_TRUE(point);
		ASSERT_TRUE(result["ok"].GetBool());
		EXPECT_EQ(result["value"], "3ff0000000000000");
		EXPECT_EQ(result["kind"], "f64");
	}

	TEST_F(PineInspect, AnalyzesStaticTransfersWithinTheRequestedWindow)
	{
		Store(0x100, 0x0c000200);
		Store(0x108, 0x1440fffd);
		Store(0x110, 0x03e00008);
		auto reply = Send(R"("op":"function","cpu":"iop","addr":"00000100","count":5)");
		ASSERT_TRUE(reply["ok"].GetBool());
		const auto& edges = reply["edges"];
		ASSERT_EQ(edges.Size(), 3u);
		EXPECT_EQ(edges[0]["kind"], "call");
		EXPECT_EQ(edges[0]["target"], "00000800");
		EXPECT_EQ(edges[1]["target"], "00000100");
		EXPECT_EQ(edges[2]["kind"], "return");
		EXPECT_EQ(edges[2]["register"], 31u);
		EXPECT_EQ(Send(R"("op":"function","cpu":"iop","addr":"10000000","count":5)")["error"], "unmapped");
	}

	TEST_F(PineInspect, RebuildsLoadcoreRootFromGuestRamAfterAStateLoad)
	{
		CurrentBiosInformation.iopModListAddr = 0;
		Store(0x3f0, 0x680);
		Store(0x648, 0x49497350);
		Store(0x64c, 0x64616f6c);
		Store(0x670, 0x200);
		Store(0x204, 0x300);
		std::memcpy(iopMem->Main + 0x300, "example", 7);
		const auto request = R"("op":"modules","cpu":"iop","limit":2)";
		auto result = Send(request);
		ASSERT_TRUE(result["ok"].GetBool());
		ASSERT_EQ(result["modules"].Size(), 1u);
		EXPECT_EQ(result["modules"][0]["name"], "example");
		EXPECT_EQ(CurrentBiosInformation.iopModListAddr, 0u);
		Store(0x3f0, 0x1f801000);
		EXPECT_EQ(Send(request)["error"], "unavailable");
	}

	TEST_F(PineInspect, FollowsBoundedFirmwareModuleList)
	{
		CurrentBiosInformation.iopModListAddr = 0x100;
		Store(0x100, 0x200);
		Store(0x204, 0x300);
		Store(0x208, 0x1203);
		Store(0x210, 0x800);
		std::memcpy(iopMem->Main + 0x300, "test", 4);
		const auto request = R"("op":"modules","cpu":"iop","limit":64)";
		auto result = Send(request);
		ASSERT_TRUE(result["ok"].GetBool());
		ASSERT_EQ(result["modules"].Size(), 1u);
		EXPECT_EQ(result["modules"][0]["name"], "test");
		EXPECT_EQ(result["modules"][0]["entry"], "00000800");
		EXPECT_EQ(result["modules"][0]["node"], "00000200");
		Store(0x200, 0x400);
		auto next = Send(R"("op":"modules","cpu":"iop","offset":1,"limit":1)");
		ASSERT_TRUE(next["ok"].GetBool());
		ASSERT_EQ(next["modules"].Size(), 1u);
		EXPECT_EQ(next["modules"][0]["node"], "00000400");
		EXPECT_EQ(next["total"].GetUint(), 2u);
		EXPECT_FALSE(next["more"].GetBool());
		Store(0x200, 0x200);
		EXPECT_EQ(Send(request)["error"], "incomplete");
		Store(0x200, 0);
		Store(0x204, 0x1f801000);
		EXPECT_EQ(Send(request)["error"], "unmapped");
		Store(0x204, 0x300);
		std::memset(iopMem->Main + 0x300, 'a', 256);
		EXPECT_EQ(Send(request)["error"], "incomplete");
	}

	TEST_F(PineInspect, ScratchAndVectorMemoryUseLocalOffsets)
	{
		auto* const old_memory = eeMem;
		auto* const old_micro = VU0.Micro;
		eeMem = new EEVM_MemoryAllocMess;
		eeMem->Scratch[0x3fff] = 0x77;
		u8 data[VU0_PROGSIZE] = {};
		VU0.Micro = data;
		data[0xfff] = 0x23;
		auto scratch = Send(R"("op":"readLocal","range":["ee.scratch","00003fff",1])");
		auto micro = Send(R"("op":"readLocal","range":["vu0.micro","00000fff",1])");
		delete eeMem;
		eeMem = old_memory;
		VU0.Micro = old_micro;
		EXPECT_EQ(scratch["bytes"], "77");
		EXPECT_EQ(micro["bytes"], "23");
	}

	TEST_F(PineInspect, StoppedExpressionsBindPlainQualifiedAndMangledNamesTogether)
	{
		R3000SymbolGuardian.ReadWrite([&](ccc::SymbolDatabase& db) {
			auto source = db.get_symbol_source("PineExpressionFixture");
			ASSERT_TRUE(source.success());
			m_source = *source;
			auto fn = db.functions.create_symbol("fixture::test", 0x100, m_source);
			auto global = db.global_variables.create_symbol("inspectGlobal", 0x300, m_source);
			ASSERT_TRUE(fn.success() && global.success());
			(*fn)->set_mangled_name("_ZN7fixture4testEv");
			(*global)->set_mangled_name("_Z13inspectGlobal");
		});
		Store(0x300, 0x888);
		auto reply = Send(R"("op":"evaluate","cpu":"iop","expr":"fixture::test==_ZN7fixture4testEv?[sp+_Z13inspectGlobal-sp]:0")");
		ASSERT_TRUE(reply["ok"].GetBool());
		EXPECT_EQ(reply["value"], "0000000000000888");
		EXPECT_FALSE(PineDebug::CompilePoint(DebugInterface::get(BREAKPOINT_IOP), "inspectGlobal"));
	}

	TEST_F(PineInspect, ResolvesTypedGlobalsAndCurrentFrameLocations)
	{
		R3000SymbolGuardian.ReadWrite([&](ccc::SymbolDatabase& db) {
			auto source = db.get_symbol_source("PineInspectFixture");
			ASSERT_TRUE(source.success());
			m_source = *source;
			auto fn = db.functions.create_symbol("inspectFixture", 0x100, m_source);
			auto local = db.local_variables.create_symbol("inspectLocal", m_source);
			auto param = db.parameter_variables.create_symbol("inspectParam", m_source);
			auto global = db.global_variables.create_symbol("inspectGlobal", 0x300, m_source);
			ASSERT_TRUE(fn.success() && local.success() && param.success() && global.success());
			(*fn)->set_size(0x40);
			(*fn)->stack_frame_size = 0x20;
			auto type = std::make_unique<ccc::ast::BuiltIn>();
			type->bclass = ccc::ast::BuiltInClass::UNSIGNED_32;
			type->size_bytes = 4;
			(*global)->set_type(std::move(type));
			ccc::RegisterStorage reg;
			reg.dbx_register_number = 2;
			reg.is_by_reference = false;
			(*local)->storage = reg;
			(*local)->set_size(4);
			(*local)->live_range = ccc::AddressRange(0x100, 0x110);
			ccc::StackStorage stack;
			stack.stack_pointer_offset = -4;
			(*param)->storage = stack;
			(*param)->set_size(4);
			(*fn)->set_local_variables(std::vector{(*local)->handle()}, db);
			(*fn)->set_parameter_variables(std::vector{(*param)->handle()}, db);
		});

		Store(0x21c, 0xc0ffee);
		Store(0x300, 0x12345678);
		auto result = Send(R"("op":"variables","cpu":"iop","query":"INSPECT","scope":"global","limit":1)");
		ASSERT_TRUE(result["ok"].GetBool());
		ASSERT_EQ(result["variables"].Size(), 1u);
		EXPECT_EQ(result["variables"][0]["type"], "32-bit unsigned integer");
		EXPECT_EQ(result["variables"][0]["bytes"], "78563412");
		result = Send(R"("op":"variables","cpu":"iop","query":"","scope":"parameter","limit":1)");
		ASSERT_TRUE(result["ok"].GetBool());
		ASSERT_EQ(result["variables"].Size(), 1u);
		EXPECT_EQ(result["variables"][0]["addr"], "0000021c");
		EXPECT_EQ(result["variables"][0]["bytes"], "eeffc000");

		const auto locals = R"("op":"variables","cpu":"iop","query":"","scope":"local","limit":1)";
		result = Send(locals);
		ASSERT_TRUE(result["ok"].GetBool());
		ASSERT_EQ(result["variables"].Size(), 1u);
		EXPECT_EQ(result["variables"][0]["bytes"], "78563412");
		psxRegs.pc = 0x110;
		result = Send(locals);
		ASSERT_TRUE(result["ok"].GetBool());
		EXPECT_FALSE(result["variables"][0]["live"].GetBool());
		EXPECT_FALSE(result["variables"][0].HasMember("bytes"));

		result = Send(R"("op":"assemble","cpu":"iop","addr":"00001000","lines":["jal inspectFixture"])");
		ASSERT_TRUE(result["ok"].GetBool());
		EXPECT_EQ(result["words"][0], "0c000040");
	}
#endif
} // namespace

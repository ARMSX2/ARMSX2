// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "harness/JitTestHarness.h"

#include "Catalog/Json.h"
#include "Config.h"
#include "DebugTools/PineModules.h"
#include "DebugTools/SymbolGuardian.h"
#include "IopBios.h"
#include "IopMem.h"
#include "R3000A.h"
#include "ps2/BiosTools.h"

#include <gtest/gtest.h>
#include <string_view>

using namespace recompiler_tests;
using namespace mips;

namespace
{
	namespace Modules = PineDebug::Modules;
	constexpr u32 entry = RecompilerTestEnvironment::kProgramPc;
	constexpr u32 park = RecompilerTestEnvironment::kParkingPc;
	constexpr u32 table = RecompilerTestEnvironment::kScratchAddr;
	constexpr u32 code = table + 0x4000;
	constexpr u32 exports = table + 0xfe0;
	constexpr u32 other = table + 0x100;
	constexpr u32 core = table + 0x200;
	constexpr u32 head = table + 0x300;

	class PineModule : public ::testing::Test
	{
	protected:
		const bool old_symbols = EmuConfig.DebuggerAnalysis.GenerateSymbolsForIRXExports;
		const u32 old_list = CurrentBiosInformation.iopModListAddr;
		const u32 old_boot = iopMemRead32(0x3f0);
		u32 generation = 0;

		rapidjson::Document Libraries(u32 offset = 0, u32 limit = 32)
		{
			rapidjson::Document page;
			EXPECT_TRUE(Catalog::ParseJson(Modules::Libraries(offset, limit), &page));
			return page;
		}

		static void Library(u32 address, u32 link, std::string_view name, u32 version = 0x0102)
		{
			iopMemWrite32(address, link);
			iopMemWrite32(address + 4, 0);
			iopMemWrite32(address + 8, version);
			for (u32 i = 0; i < 8; ++i)
				iopMemWrite8(address + 12 + i, i < name.size() ? name[i] : 0);
			iopMemWrite32(address + 20, code);
			iopMemWrite32(address + 24, 0);
		}

		static void LinkLibraries()
		{
			Library(head, 0, "sysmem");
			Library(core, head, "loadcore");
			Library(table, core, "testirx");
			iopMemWrite32(exports, table);
			iopMemWrite32(exports + 4, head);
		}

		rapidjson::Document Page(u32 offset = 0, u32 limit = 32)
		{
			rapidjson::Document page;
			EXPECT_TRUE(Catalog::ParseJson(Modules::Page(offset, limit, offset ? generation : 0), &page));
			if (page.HasMember("generation"))
				generation = page["generation"].GetUint();
			return page;
		}

		void SetUp() override
		{
			Modules::Reset();
			iopMemWrite32(0x3f0, table + 0x1000);
			iopMemWrite32(exports, 0);
			iopMemWrite32(exports + 4, 0);
			iopMemWrite32(table + 0xff0, 0);
		}

		void TearDown() override
		{
			Modules::Reset();
			R3000SymbolGuardian.ClearIrxModules();
			EmuConfig.DebuggerAnalysis.GenerateSymbolsForIRXExports = old_symbols;
			CurrentBiosInformation.iopModListAddr = old_list;
			iopMemWrite32(0x3f0, old_boot);
		}

		void Prepare(JitTestHarness& h)
		{
			for (u32 index : {6u, 7u})
			{
				const u32 pc = entry + (index - 6) * 0x80;
				h.WriteU32(pc - 0x20, 0x41e00000);
				h.WriteBytes(pc - 0x14, "loadcore", 8);
				h.LoadProgramAt(pc, {J(park), ADDIU(reg::zero, reg::zero, static_cast<s16>(index))});
			}
			h.SetGpr(reg::a0, table);
			h.WriteU32(table, 0x41c00000);
			h.WriteU32(table + 4, 0);
			h.WriteU32(table + 8, 0x0102);
			h.WriteBytes(table + 12, "testirx", 8);
			h.WriteU32(table + 20, code);
			h.WriteU32(table + 24, 0);
		}
	};

	TEST_F(PineModule, LiveExportPagesDoNotEnableObservation)
	{
		LinkLibraries();
		iopMemWrite32(exports, table | 0x80000000);
		iopMemWrite32(core, head | 0xa0000000);
		auto first = Libraries(0, 1);
		ASSERT_TRUE(first["ok"].GetBool());
		EXPECT_EQ(first["source"], "loadcore");
		EXPECT_EQ(first["exports"], "ok");
		EXPECT_EQ(first["total"].GetUint(), 3u);
		EXPECT_EQ(first["next"].GetUint(), 1u);
		EXPECT_TRUE(first["more"].GetBool());
		ASSERT_EQ(first["libraries"].Size(), 1u);
		const auto& row = first["libraries"][0];
		EXPECT_EQ(row["name"], "testirx");
		EXPECT_EQ(row["table"], "80020000");
		EXPECT_EQ(row["functionsSha256"], "b8a70bc80602373434236dbda906f37800b344569f69edf88960a8ca23270a6a");
		auto rest = Libraries(1);
		ASSERT_EQ(rest["libraries"].Size(), 2u);
		EXPECT_EQ(rest["libraries"][0]["name"], "loadcore");
		EXPECT_EQ(rest["libraries"][1]["name"], "sysmem");
		EXPECT_FALSE(rest["more"].GetBool());
		EXPECT_FALSE(Libraries(0, 33)["ok"].GetBool());
		EXPECT_FALSE(Libraries(0, 0)["ok"].GetBool());
		EXPECT_EQ(Modules::Observer(), 0u);
	}

	TEST_F(PineModule, ExportChainsFailAsAWhole)
	{
		auto reject = [&](const char* reason) {
			auto page = Libraries();
			ASSERT_TRUE(page["ok"].GetBool());
			EXPECT_STREQ(page["exports"].GetString(), reason);
			EXPECT_TRUE(page["libraries"].Empty());
			EXPECT_EQ(page["total"].GetUint(), 0u);
		};
		LinkLibraries();
		iopMemWrite32(core, table | 0x80000000);
		reject("incomplete");
		iopMemWrite32(core, head + 1);
		reject("incomplete");
		iopMemWrite32(core, 0x1f801040);
		reject("unmapped");
		iopMemWrite32(core, 0);
		reject("incomplete");
		LinkLibraries();
		iopMemWrite32(head + 20, 0x1f801040);
		reject("incomplete");
		LinkLibraries();
		iopMemWrite32(table, other);
		Library(other, core, "testirx");
		auto aliases = Libraries();
		ASSERT_TRUE(aliases["ok"].GetBool());
		EXPECT_EQ(aliases["total"].GetUint(), 4u);
		iopMemWrite32(other + 8, 0x20103);
		auto distinct = Libraries();
		ASSERT_TRUE(distinct["ok"].GetBool());
		ASSERT_EQ(distinct["libraries"].Size(), 4u);
		EXPECT_EQ(distinct["libraries"][1]["major"].GetUint(), 1u);
		EXPECT_EQ(distinct["libraries"][1]["minor"].GetUint(), 3u);
		CurrentBiosInformation.iopModListAddr = exports + 16;
		iopMemWrite32(0x3f0, 0);
		reject("unavailable");
	}

	TEST_F(PineModule, RejectOverlappingExportsAndMalformedNames)
	{
		LinkLibraries();
		iopMemWrite8(head + 19, 'X'); // Nonzero padding after the name terminator.
		auto malformed = Libraries();
		EXPECT_EQ(malformed["exports"], "incomplete");
		EXPECT_TRUE(malformed["libraries"].Empty());

		LinkLibraries();
		// The next table would reuse the first function as its link
		// and the terminator as its caller pointer.
		iopMemWrite32(table, table + 20);
		Library(table + 20, core, "overlap");
		auto overlap = Libraries();
		EXPECT_EQ(overlap["exports"], "incomplete");
		EXPECT_TRUE(overlap["libraries"].Empty());
	}

	TEST_F(PineModule, CoexistingVersionsRequireTheirOwnLiveTable)
	{
		LinkLibraries();
		Modules::Enable();
		const auto observer = Modules::Observer();
		Modules::Observe(observer, table, Modules::ReadLibrary(table, true), false);
		Library(other, 0x41c00000, "testirx", 0x20103);
		Modules::Observe(observer, other, Modules::ReadLibrary(other, true), false);
		auto pending = Page();
		ASSERT_EQ(pending["events"].Size(), 4u);
		EXPECT_TRUE(pending["events"][0]["listed"].GetBool());
		EXPECT_EQ(pending["events"][1]["kind"], "upgrade");
		EXPECT_TRUE(pending["events"][1]["candidate"].GetBool());
		EXPECT_FALSE(pending["events"][1]["listed"].GetBool());

		iopMemWrite32(other, table);
		iopMemWrite32(exports, other);
		auto linked = Page();
		ASSERT_EQ(linked["events"].Size(), 4u);
		EXPECT_TRUE(linked["events"][0]["listed"].GetBool());
		EXPECT_TRUE(linked["events"][1]["listed"].GetBool());
		Modules::Observe(observer, other, Modules::ReadLibrary(table, false), true);
		auto stale = Page();
		ASSERT_EQ(stale["events"].Size(), 5u);
		EXPECT_FALSE(stale["events"][4].HasMember("previous"));
		EXPECT_TRUE(stale["events"][0]["listed"].GetBool());
		EXPECT_TRUE(stale["events"][1]["listed"].GetBool());

		Modules::Observe(observer, other | 0x80000000, Modules::ReadLibrary(other, false), true);
		iopMemWrite32(exports, table);
		auto released = Page();
		ASSERT_EQ(released["events"].Size(), 6u);
		EXPECT_EQ(released["events"][5]["previous"].GetUint(), 2u);
		EXPECT_TRUE(released["events"][0]["listed"].GetBool());
		EXPECT_FALSE(released["events"][1]["listed"].GetBool());
	}

	TEST_F(PineModule, AttemptNeedsExactMembershipAndStaleReleaseDoesNotInvalidateIt)
	{
		LinkLibraries();
		Modules::Enable();
		const auto observer = Modules::Observer();
		Modules::Observe(observer, table | 0xa0000000, Modules::ReadLibrary(table, true), false);
		auto first = Page();
		ASSERT_TRUE(first.HasMember("exports"));
		ASSERT_EQ(first["events"].Size(), 3u);
		EXPECT_EQ(first["exports"], "ok");
		EXPECT_EQ(first["events"][0]["kind"], "register");
		EXPECT_TRUE(first["events"][0]["listed"].GetBool());
		EXPECT_EQ(first["events"][1]["kind"], "librarySeen");
		EXPECT_TRUE(first["events"][1]["listed"].GetBool());
		Library(other, 0x41c00000, "testirx");
		Modules::Observe(observer, other, Modules::ReadLibrary(other, false), true);
		auto stale = Page();
		EXPECT_TRUE(stale["events"][0]["listed"].GetBool());
		EXPECT_FALSE(stale["events"][3]["listed"].GetBool());
		EXPECT_FALSE(stale["events"][3].HasMember("previous"));
		iopMemWrite32(exports, core);
		auto absent = Page();
		ASSERT_EQ(absent["events"].Size(), 5u);
		EXPECT_FALSE(absent["events"][0]["listed"].GetBool());
		EXPECT_FALSE(absent["events"][0]["candidate"].GetBool());
		EXPECT_EQ(absent["events"][4]["kind"], "libraryMissing");
		EXPECT_EQ(absent["events"][4]["previous"].GetUint(), 1u);
		iopMemWrite32(exports, table);
		auto returned = Page();
		ASSERT_EQ(returned["events"].Size(), 6u);
		EXPECT_FALSE(returned["events"][0]["listed"].GetBool());
		EXPECT_EQ(returned["events"][5]["kind"], "librarySeen");
		EXPECT_TRUE(returned["events"][5]["listed"].GetBool());
	}

	TEST_F(PineModule, ListingDuringObservationPreservesAnInterveningRemoval)
	{
		LinkLibraries();
		Modules::Enable();
		auto first = Page();
		ASSERT_EQ(first["events"].Size(), 3u);
		iopMemWrite32(exports, core);
		auto between = Libraries(0, 1);
		EXPECT_EQ(between["total"].GetUint(), 2u);
		iopMemWrite32(exports, table);
		auto after = Page();
		ASSERT_EQ(after["events"].Size(), 5u);
		EXPECT_FALSE(after["events"][0]["listed"].GetBool());
		EXPECT_EQ(after["events"][3]["kind"], "libraryMissing");
		EXPECT_EQ(after["events"][4]["kind"], "librarySeen");
	}

	TEST_F(PineModule, DamagedChainExpiresProofWithoutRegeneratingHistory)
	{
		LinkLibraries();
		Modules::Enable();
		auto first = Page();
		ASSERT_TRUE(first.HasMember("exports"));
		ASSERT_EQ(first["events"].Size(), 3u);
		iopMemWrite32(head, head);
		auto gap = Page();
		ASSERT_EQ(gap["events"].Size(), 6u);
		EXPECT_EQ(gap["exports"], "incomplete");
		EXPECT_FALSE(gap["events"][0]["listed"].GetBool());
		EXPECT_EQ(gap["events"][3]["kind"], "libraryGap");
		EXPECT_EQ(Page()["events"].Size(), 6u);
		iopMemWrite32(head, 0);
		auto again = Page();
		ASSERT_EQ(again["events"].Size(), 9u);
		EXPECT_FALSE(again["events"][0]["listed"].GetBool());
		EXPECT_TRUE(again["events"][6]["listed"].GetBool());
		for (u32 i = 0; i < 512; ++i)
			Modules::Observe(Modules::Observer(), other, Modules::Library{"fixture", 1, 0, {}}, true);
		EXPECT_EQ(Page()["oldest"].GetUint(), 10u);
		EXPECT_EQ(Page()["oldest"].GetUint(), 10u);
	}

	TEST_F(PineModule, MalformedUpgradeCannotReplaceValidSymbols)
	{
		EmuConfig.DebuggerAnalysis.GenerateSymbolsForIRXExports = true;
		for (auto mode : {JitTestHarness::Mode::InterpOnly, JitTestHarness::Mode::JitOnly})
		{
			JitTestHarness h(mode);
			Prepare(h);
			h.Run();
			ASSERT_TRUE(R3000SymbolGuardian.SymbolStartingAtAddress(code).address.valid());
			h.WriteU32(table + 8, 0x0103);
			h.WriteU32(table + 20, code + 4);
			h.WriteU32(table + 24, 0x1f801040);
			h.WriteU32(table + 28, 0);
			h.SetPc(entry);
			h.RunResume();
			EXPECT_TRUE(R3000SymbolGuardian.SymbolStartingAtAddress(code).address.valid());
			EXPECT_FALSE(R3000SymbolGuardian.SymbolStartingAtAddress(code + 4).address.valid());
			R3000SymbolGuardian.ClearIrxModules();
		}
	}

	TEST_F(PineModule, ExportAttemptsUpgradeReleaseAndReset)
	{
		for (auto mode : {JitTestHarness::Mode::InterpOnly, JitTestHarness::Mode::JitOnly})
		{
			for (bool symbols : {false, true})
			{
				SCOPED_TRACE(symbols);
				EmuConfig.DebuggerAnalysis.GenerateSymbolsForIRXExports = symbols;
				Modules::Reset();
				JitTestHarness h(mode);
				Prepare(h);
				h.Run();
				EXPECT_EQ(R3000SymbolGuardian.SymbolStartingAtAddress(code).address.valid(), symbols);
				Modules::Enable();
				auto late = Page();
				EXPECT_TRUE(late["partial"].GetBool());
				ASSERT_TRUE(late["events"].Empty());
				h.SetPc(entry);
				h.RunResume();
				auto registered = Page();
				ASSERT_EQ(registered["events"].Size(), 1u);
				const auto& first = registered["events"][0];
				EXPECT_EQ(first["kind"], "register");
				EXPECT_EQ(first["name"], "testirx");
				EXPECT_EQ(first["major"].GetUint(), 1u);
				EXPECT_EQ(first["minor"].GetUint(), 2u);
				EXPECT_EQ(first["count"].GetUint(), 1u);
				ASSERT_TRUE(first.HasMember("functionsSha256"));
				EXPECT_EQ(first["functionsSha256"], "b8a70bc80602373434236dbda906f37800b344569f69edf88960a8ca23270a6a");
				EXPECT_TRUE(first["candidate"].GetBool());

				h.WriteU32(table + 8, 0x0103);
				h.WriteU32(table + 20, code + 4);
				h.SetPc(entry);
				h.RunResume();
				auto upgrade = Page();
				ASSERT_EQ(upgrade["events"].Size(), 2u);
				EXPECT_FALSE(upgrade["events"][0]["candidate"].GetBool());
				EXPECT_EQ(upgrade["events"][1]["kind"], "upgrade");
				EXPECT_EQ(upgrade["events"][1]["previous"].GetUint(), first["seq"].GetUint());
				EXPECT_TRUE(upgrade["events"][1]["candidate"].GetBool());
				EXPECT_FALSE(R3000SymbolGuardian.SymbolStartingAtAddress(code).address.valid());
				EXPECT_EQ(R3000SymbolGuardian.SymbolStartingAtAddress(code + 4).address.valid(), symbols);
				EXPECT_FALSE(R5900SymbolGuardian.SymbolStartingAtAddress(code + 4).address.valid());

				h.SetPc(entry + 0x80);
				h.RunResume();
				auto released = Page();
				ASSERT_EQ(released["events"].Size(), 3u);
				EXPECT_FALSE(released["events"][1]["candidate"].GetBool());
				EXPECT_EQ(released["events"][2]["kind"], "release");
				EXPECT_FALSE(R3000SymbolGuardian.SymbolStartingAtAddress(code + 4).address.valid());
				h.SetPc(entry);
				h.RunResume();
				R3000SymbolGuardian.ClearIrxModules();
				auto cleared = Page();
				ASSERT_EQ(cleared["events"].Size(), 5u);
				EXPECT_FALSE(cleared["events"][3]["candidate"].GetBool());
				EXPECT_EQ(cleared["events"][4]["kind"], "symbolsCleared");
				h.SetPc(entry);
				h.RunResume();
				Modules::IopReset();
				auto reset = Page();
				ASSERT_EQ(reset["events"].Size(), 7u);
				EXPECT_FALSE(reset["events"][5]["candidate"].GetBool());
				EXPECT_EQ(reset["events"][6]["kind"], "iopReset");
				Modules::Reset();
				Modules::Enable();
				auto next = Page();
				EXPECT_NE(next["generation"].GetUint(), reset["generation"].GetUint());
				EXPECT_TRUE(next["events"].Empty());
				R3000SymbolGuardian.ClearIrxModules();
			}
		}
	}

	TEST_F(PineModule, ChangedTableDoesNotRegainItsIdentity)
	{
		EmuConfig.DebuggerAnalysis.GenerateSymbolsForIRXExports = false;
		Modules::Enable();
		JitTestHarness h(JitTestHarness::Mode::JitOnly);
		Prepare(h);
		h.Run();
		h.WriteU32(table + 20, code + 4);
		auto changed = Page();
		ASSERT_EQ(changed["events"].Size(), 2u);
		EXPECT_FALSE(changed["events"][0]["candidate"].GetBool());
		EXPECT_EQ(changed["events"][1]["kind"], "tableChanged");
		h.WriteU32(table + 20, code);
		EXPECT_FALSE(Page()["events"][0]["candidate"].GetBool());
		h.SetPc(entry);
		h.RunResume();
		h.SetPc(entry + 0x80);
		h.SetGpr(reg::a0, 0x1f801040);
		h.RunResume();
		auto invalid = Page();
		ASSERT_EQ(invalid["events"].Size(), 4u);
		EXPECT_FALSE(invalid["events"][2]["candidate"].GetBool());
		EXPECT_FALSE(invalid["events"][3].HasMember("name"));
		EXPECT_FALSE(Modules::ReadLibrary(table + 1, true));
		EXPECT_FALSE(Modules::ReadLibrary(0xfffffff0, true));
		h.WriteU32(table, 0x41e00000);
		EXPECT_FALSE(Modules::ReadLibrary(table, true));
		h.WriteU32(table, 0x41c00000);
		for (u32 i = 0; i <= 256; ++i)
			h.WriteU32(table + 20 + 4 * i, code);
		EXPECT_FALSE(Modules::ReadLibrary(table, true));
		h.WriteU32(table + 20 + 4 * 256, 0);
		ASSERT_TRUE(Modules::ReadLibrary(table, true));
		EXPECT_TRUE(Modules::ReadLibrary(table | 0x80000000, true));
	}

	TEST_F(PineModule, FirmwareSnapshotsTrackRemovalReuseAndGaps)
	{
		Modules::Enable();
		constexpr u32 root = table + 0xff0;
		CurrentBiosInformation.iopModListAddr = root;
		iopMemWrite32(root, table);
		for (u32 i = 0; i < 40; i += 4)
			iopMemWrite32(table + i, 0);
		iopMemWrite32(table + 8, 0x102);
		iopMemWrite32(table + 16, code);
		iopMemWrite32(table + 24, code);
		iopMemWrite32(table + 28, 64);
		auto first = Page();
		ASSERT_EQ(first["events"].Size(), 1u);
		EXPECT_EQ(first["events"][0]["kind"], "moduleSeen");
		EXPECT_EQ(first["events"][0]["dataSize"].GetUint(), 0u);
		EXPECT_EQ(first["events"][0]["bssSize"].GetUint(), 0u);
		iopMemWrite32(root, 0);
		auto absent = Page();
		ASSERT_EQ(absent["events"].Size(), 2u);
		EXPECT_FALSE(absent["events"][0]["candidate"].GetBool());
		EXPECT_EQ(absent["events"][1]["kind"], "moduleMissing");
		iopMemWrite32(root, table);
		iopMemWrite32(table + 8, 0x103);
		auto next = Page(3);
		ASSERT_EQ(next["events"].Size(), 1u);
		EXPECT_EQ(next["events"][0]["version"].GetUint(), 0x103u);
		iopMemWrite32(table, table);
		auto gap = Page();
		ASSERT_EQ(gap["events"].Size(), 4u);
		EXPECT_EQ(gap["firmware"], "incomplete");
		EXPECT_EQ(gap["events"][3]["kind"], "moduleGap");
		iopMemWrite32(table, 0);
		iopMemWrite32(table + 28, 0xffffffff);
		EXPECT_EQ(Page()["firmware"], "unmapped");
		iopMemWrite32(table + 28, 64);
		iopMemWrite32(table + 4, 0x1f801040);
		EXPECT_EQ(Page()["firmware"], "unmapped");
	}

	TEST_F(PineModule, ModuleRemovalExpiresExportsEvenWhenCodeRemainsReadable)
	{
		Modules::Enable();
		EmuConfig.DebuggerAnalysis.GenerateSymbolsForIRXExports = false;
		JitTestHarness h(JitTestHarness::Mode::InterpOnly);
		Prepare(h);
		constexpr u32 node = table + 0x2000;
		for (u32 i = 0; i < 40; i += 4)
			h.WriteU32(node + i, 0);
		h.WriteU32(node + 24, code);
		h.WriteU32(node + 28, 64);
		h.WriteU32(table + 0xff0, node);
		h.Run();
		auto first = Page();
		ASSERT_EQ(first["events"].Size(), 2u);
		ASSERT_TRUE(first["events"][0]["candidate"].GetBool());
		h.WriteU32(table + 0xff0, 0);
		auto removed = Page();
		ASSERT_EQ(removed["events"].Size(), 4u);
		EXPECT_FALSE(removed["events"][0]["candidate"].GetBool());
		EXPECT_FALSE(removed["events"][1]["candidate"].GetBool());
		EXPECT_EQ(removed["events"][2]["kind"], "tableExpired");
		EXPECT_EQ(removed["events"][2]["previous"].GetUint(), 1u);
		EXPECT_TRUE(Modules::ReadLibrary(table, true));
	}

	TEST_F(PineModule, EvictedSnapshotCannotShiftEveryPage)
	{
		Modules::Enable();
		CurrentBiosInformation.iopModListAddr = table + 0xff0;
		iopMemWrite32(table + 0xff0, table);
		for (u32 i = 0; i < 40; i += 4)
			iopMemWrite32(table + i, 0);
		ASSERT_EQ(Page()["events"].Size(), 1u);
		const u32 observer = Modules::Observer();
		for (u32 i = 0; i < 512; ++i)
			Modules::Observe(observer, code, Modules::Library{"fixture", 1, 0, {}}, true);
		auto first = Page(0, 1);
		ASSERT_EQ(first["oldest"].GetUint(), 2u);
		auto second = Page(first["next"].GetUint(), 1);
		EXPECT_EQ(second["oldest"].GetUint(), 2u);
		EXPECT_EQ(second["events"][0]["seq"].GetUint(), 3u);
		Modules::Reset();
		Modules::Enable();
		Modules::Observe(observer, code, Modules::Library{"fixture", 1, 0, {}}, true);
		EXPECT_EQ(Page()["events"].Size(), 1u);
	}

	TEST_F(PineModule, OldPagesReportLoss)
	{
		Modules::Enable();
		CurrentBiosInformation.iopModListAddr = 0;
		for (u32 i = 0; i < 515; ++i)
			Modules::IopReset();
		auto page = Page(0, 2);
		ASSERT_EQ(page["events"].Size(), 2u);
		EXPECT_EQ(page["lost"].GetUint(), 3u);
		EXPECT_EQ(page["oldest"].GetUint(), 4u);
		EXPECT_EQ(page["next"].GetUint(), 6u);
		EXPECT_TRUE(page["more"].GetBool());
		EXPECT_EQ(Page(6)["events"][0]["seq"].GetUint(), 6u);
		EXPECT_EQ(Page(1)["error"], "stale");
		Modules::Reset();
		Modules::Enable();
		EXPECT_EQ(Page(6)["error"], "stale");
		EXPECT_EQ(Page(0, 33)["error"], "invalid");
	}
}

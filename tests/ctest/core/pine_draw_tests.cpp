// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineDraw.h"

#include "gs/gs_write_stamp_drivers.h"

#include "GS/GSDrawingContext.h"
#include "GS/Renderers/Common/GSVertex.h"
#include "GS/Renderers/Common/GSDevice.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstring>
#include <future>
#include <memory>

namespace
{
	using namespace PineDraw;
	constexpr std::string_view target[]{"target"};

	struct Copy
	{
		u32 calls = 0;
		bool fail = false;
		static bool Read(void* source, u8* dest, u32 pitch)
		{
			auto* self = static_cast<Copy*>(source);
			self->calls++;
			std::memset(dest, 0x79, pitch);
			return !self->fail;
		}
	};

	class PineDrawTest : public ::testing::Test
	{
	protected:
		void TearDown() override { Cancel(); }
	};

	TEST_F(PineDrawTest, RequiresOneMatchingSoftwareSubmission)
	{
		constexpr std::string_view names[]{"state"};
		const Internal::Window window{1, 1, 0, 1, true};
		EXPECT_FALSE(Internal::Begin(window, names, 4096, 4, 0, 1, true));
		Cancel();
		GSDrawingContext context{};
		for (u32 queues = 0; queues < 3; queues++)
		{
			ASSERT_TRUE(Internal::Begin(window, names, 4096, 4, 0, 1, false));
			Draw(5, 0, 1, 1, 3, &context);
			EXPECT_FALSE(OmitSubmission(5));
			Draw(6, 0, 1, 1, 3, &context);
			for (u32 i = 0; i < queues; i++)
				EXPECT_EQ(OmitSubmission(6), i == 0);
			FinishDraw();
			auto capture = End();
			EXPECT_EQ(capture.complete, queues == 1);
			EXPECT_EQ(capture.omitted, queues == 1 ? 6u : UINT64_MAX);
			EXPECT_FALSE(OmitSubmission(6));
		}
		ASSERT_TRUE(Internal::Begin({1, 1, 0, 1}, names, 4096, 4, 0, 1, false));
		Draw(6, 0, 1, 1, 3, &context);
		EXPECT_FALSE(OmitSubmission(6));
		FinishDraw();
		EXPECT_TRUE(End().complete);
	}

	TEST_F(PineDrawTest, OmitGroupRequiresEverySoftwareSubmissionOnce)
	{
		constexpr std::string_view names[]{"state"};
		const Internal::Window window{1, 3, 0, 1, true};
		EXPECT_FALSE(Internal::Begin(window, names, 4096, 4, 0, 1, true));
		GSDrawingContext context{};
		for (u32 mode = 0; mode < 4; ++mode)
		{
			ASSERT_TRUE(Internal::Begin(window, names, 4096, 4, 0, 1, false));
			for (u32 serial = 6; serial <= 8; ++serial)
			{
				Draw(serial, 0, 1, 1, 3, &context);
				if (mode == 3 && serial == 7)
					EXPECT_FALSE(OmitSubmission(6));
				if (mode != 1 || serial != 7)
					EXPECT_EQ(OmitSubmission(serial), mode == 0 || serial == 6 || (mode == 2 && serial == 7));
				if (mode == 2 && serial == 7)
					EXPECT_FALSE(OmitSubmission(serial));
				FinishDraw();
			}
			auto capture = End();
			EXPECT_EQ(capture.complete, mode == 0);
			EXPECT_EQ(capture.omitted, mode == 0 ? 6u : UINT64_MAX);
		}
	}

	TEST_F(PineDrawTest, SeriesBindsSubmittedMembersAndFieldOrder)
	{
		constexpr std::string_view names[]{"state"};
		constexpr u32 schedule[] = {0, 3, 6};
		constexpr u16 indices[]{0, 1, 2};
		GSVertex vertices[3]{};
		GSDrawingContext context{};
		for (u32 fault = 0; fault <= 3; ++fault)
		{
			ASSERT_TRUE(Internal::Begin({2, 2, 1, 1, true}, names, 8192, 9, 0, 1, false));
			ASSERT_TRUE(BeginSeries(3, schedule));
			Field(10, 0, 1);
			for (u32 first : {3u, 6u})
			{
				Stream(1, vertices, sizeof(vertices));
				for (u32 i = first; i <= first + 1; ++i)
				{
					const u32 prim = fault == 1 && i == 6 ? 0 : 4;
					Draw(9 + i, 0, 1, prim, 3, &context, indices, vertices, 3);
					if (fault != 2 || i != 7)
						EXPECT_EQ(OmitSubmission(9 + i), fault != 1 || i < 6);
					if (fault == 3 && i == 7)
						EXPECT_FALSE(OmitSubmission(9 + i));
					FinishDraw();
				}
				Field(10 + first, 0, 1);
			}
			const auto result = End();
			EXPECT_EQ(result.complete, fault == 0);
			EXPECT_FALSE(result.series.empty());
		}
	}

	TEST_F(PineDrawTest, SeriesRequiresEvidenceForAnUnsubmittedMember)
	{
		constexpr std::string_view names[]{"state"};
		constexpr u32 schedule[]{1, 3};
		constexpr u16 indices[]{0, 1, 2};
		GSVertex vertices[3]{};
		GSDrawingContext context{};
		for (bool omit : {false, true})
		{
			ASSERT_TRUE(Internal::Begin({0, 2, 0, 1, omit}, names, 8192, 0, 0, 0, false));
			ASSERT_TRUE(BeginSeries(2, omit ? std::span<const u32>(schedule) : std::span<const u32>()));
			for (u32 i = 1; i <= 4; ++i)
			{
				Draw(i, 0, 0, 4, 3, &context, indices, vertices, 3);
				ASSERT_TRUE(Selected());
				EXPECT_EQ(OmitSubmission(i, i == 4), omit && i != 4);
				FinishDraw();
				if ((i & 1) == 0)
					Field(i, 0, 0);
			}
			const auto result = End();
			EXPECT_TRUE(result.complete);
			const std::string log(result.series.begin(), result.series.end());
			EXPECT_NE(log.find(R"(["cull",1,4])"), std::string::npos);
			EXPECT_EQ(log.find(R"(["omit",1,4])"), std::string::npos);
		}
	}

	TEST_F(PineDrawTest, BoundsProductsBeforeStarting)
	{
		constexpr std::string_view both[]{"target", "frame"};
		constexpr std::string_view duplicate[]{"state", "state"};
		constexpr std::string_view unknown[]{"../state"};
		EXPECT_TRUE(Valid(7, 31, 0, 1, both));
		EXPECT_FALSE(Valid(7, 32, 0, 1, both));
		EXPECT_FALSE(Valid(0, 1, 0, 0, both));
		EXPECT_FALSE(Valid(0, 0, 0, 1, target));
		EXPECT_FALSE(Valid(UINT32_MAX, 2, 0, 1, target));
		EXPECT_FALSE(Valid(0, 1, UINT32_MAX, 2, target));
		EXPECT_FALSE(Valid(0, UINT32_MAX, 0, 1, both));
		EXPECT_FALSE(Valid(0, 1, 0, 1, duplicate));
		EXPECT_FALSE(Valid(0, 1, 0, 1, unknown));
		EXPECT_FALSE(Valid(0, 1, 0, 1, {}));
		EXPECT_FALSE(Begin(0, 1, 0, 1, target));
	}

	TEST_F(PineDrawTest, AdjacentWindowsUseAbsoluteSerials)
	{
		for (u32 start : {0u, 2u})
		{
			Copy copy;
			ASSERT_TRUE(Internal::Begin({start, 2, 0, 1}, target, 16, 200, 30, 4, false));
			for (u32 i = 0; i < 5; ++i)
			{
				Draw(201 + i, 30, 7 + i, 0, 0, nullptr);
				EXPECT_EQ(Selected(), i >= start && i < start + 2);
				Internal::Image("target", 2, 1, "rgba8", 0, Copy::Read, &copy);
				Internal::Image("target", 2, 1, "rgba8", 0, Copy::Read, &copy);
				FinishDraw();
			}
			const auto result = End();
			ASSERT_EQ(result.products.size(), 2u);
			EXPECT_TRUE(result.complete);
			EXPECT_EQ(copy.calls, 2u);
			EXPECT_EQ(result.firstDraw, 200u);
			EXPECT_EQ(result.firstTransfer, 4u);
			EXPECT_EQ(result.firstFrame, 30u);
			for (u32 i = 0; i < 2; ++i)
			{
				const Product& p = result.products[i];
				EXPECT_EQ(p.draw, 201u + start + i);
				EXPECT_EQ(p.offset, start + i);
				EXPECT_EQ(p.frame, 30u);
				EXPECT_EQ(p.transfer, 7u + start + i);
				EXPECT_EQ(p.bytes.size(), 8u);
				EXPECT_STREQ(p.status, "ok");
			}
		}
	}

	TEST_F(PineDrawTest, VsyncPacketsSelectFramesEvenWhenPresentCounterDoesNotAdvance)
	{
		constexpr std::string_view names[]{"target", "frame"};
		Copy copy;
		ASSERT_TRUE(Internal::Begin({0, 2, 1, 1}, names, 8, 0, 10, 0, false));
		Draw(1, 10, 0, 0, 0, nullptr);
		EXPECT_FALSE(Selected());
		FinishDraw();
		Field(1, 10, 0);
		Internal::Image("frame", 1, 1, "rgba8", 0, Copy::Read, &copy);
		Draw(2, 10, 0, 0, 0, nullptr);
		EXPECT_TRUE(Selected());
		Internal::Image("target", 1, 1, "rgba8", 0, Copy::Read, &copy);
		FinishDraw();
		Field(2, 10, 1);
		Internal::Image("frame", 1, 1, "rgba8", 0, Copy::Read, &copy);
		const auto result = End();
		ASSERT_EQ(result.products.size(), 3u);
		EXPECT_FALSE(result.complete);
		EXPECT_TRUE(result.products[0].bytes.empty());
		EXPECT_EQ(result.products[1].draw, 2u);
		EXPECT_EQ(result.products[2].offset, 1u);
		EXPECT_EQ(result.products[2].transfer, 1u);
		EXPECT_EQ(copy.calls, 2u);
	}

	TEST_F(PineDrawTest, QuotaCheckedBeforeReadback)
	{
		ASSERT_TRUE(Internal::Begin({0, 3, 0, 1}, target, 8, 0, 0, 0, true));
		Copy copy;
		for (u32 i = 1; i <= 3; ++i)
		{
			Draw(i, 0, 0, 0, 0, nullptr);
			Internal::Image("target", i == 1 ? UINT32_MAX : 2, 1, "rgba8", 0, Copy::Read, &copy);
			FinishDraw();
		}
		const auto result = End();
		ASSERT_EQ(result.products.size(), 3u);
		EXPECT_EQ(copy.calls, 1u);
		EXPECT_FALSE(result.complete);
		EXPECT_STREQ(result.products[0].status, "quota");
		EXPECT_STREQ(result.products[1].status, "ok");
		EXPECT_STREQ(result.products[2].status, "quota");
	}

	TEST_F(PineDrawTest, FailedCopiesNeverPublishPartialBytes)
	{
		constexpr std::string_view names[]{"target", "hwConfig", "texture", "transfer"};
		ASSERT_TRUE(Internal::Begin({0, 1, 0, 1}, names, 8, 0, 0, 0, false));
		Draw(1, 0, 0, 0, 0, nullptr);
		Copy copy{0, true};
		Internal::Image("target", 2, 1, "rgba8", 0, Copy::Read, &copy);
		FinishDraw();
		const auto result = End();
		ASSERT_EQ(result.products.size(), 4u);
		EXPECT_FALSE(result.complete);
		EXPECT_STREQ(result.products[0].status, "readFailed");
		EXPECT_STREQ(result.products[1].status, "software");
		EXPECT_STREQ(result.products[2].status, "notTextured");
		EXPECT_STREQ(result.products[3].status, "noTransfer");
		for (const Product& p : result.products)
			EXPECT_TRUE(p.bytes.empty());
	}

	TEST_F(PineDrawTest, CancelClearsWindowAndPendingFrame)
	{
		constexpr std::string_view names[]{"frame"};
		ASSERT_TRUE(Internal::Begin({0, 1, 0, 1}, names, 8, 1, 1, 0, true));
		ASSERT_FALSE(Internal::Begin({0, 1, 0, 1}, target, 8, 1, 1, 0, true));
		Field(2, 1, 0);
		Cancel();
		Copy copy;
		Internal::Image("frame", 1, 1, "rgba8", 0, Copy::Read, &copy);
		EXPECT_FALSE(Active());
		EXPECT_FALSE(Selected());
		EXPECT_EQ(copy.calls, 0u);
		EXPECT_TRUE(End().products.empty());
	}

	TEST_F(PineDrawTest, RawSwizzledSamplesKeepIndicesDepthAndAlpha)
	{
		constexpr std::string_view names[]{"target", "texture", "alpha", "depth"};
		auto mem = std::make_unique<GSLocalMemory>();
		mem->WritePixel32(11, 9, 0xab341289, 0, 1);
		mem->WritePixel4(31, 4, 0x0e, 128, 2);
		mem->WritePixel16Z(25, 2, 0x4321, 256, 1);
		ASSERT_TRUE(Internal::Begin({0, 1, 0, 1}, names, 13, 0, 0, 0, false));
		Draw(1, 0, 0, 16, 2, nullptr);
		Local("target", *mem, 0, 1, PSMCT32, 1, 1, 11, 9);
		Local("texture", *mem, 128, 2, PSMT4, 1, 1, 31, 4);
		Local("alpha", *mem, 0, 1, PSMCT32, 1, 1, 11, 9);
		Local("depth", *mem, 256, 1, PSMZ16, 1, 1, 25, 2);
		FinishDraw();
		const auto result = End();
		ASSERT_EQ(result.products.size(), 4u);
		EXPECT_TRUE(result.complete);
		EXPECT_STREQ(result.products[0].format, "u32le");
		EXPECT_EQ(result.products[0].bytes, (std::vector<u8>{0x89, 0x12, 0x34, 0xab}));
		EXPECT_EQ(result.products[1].psm, static_cast<u32>(PSMT4));
		EXPECT_EQ(result.products[1].bytes, (std::vector<u8>{14, 0, 0, 0}));
		EXPECT_STREQ(result.products[2].format, "r8");
		EXPECT_EQ(result.products[2].bytes, (std::vector<u8>{0xab}));
		EXPECT_EQ(result.products[3].bytes, (std::vector<u8>{0x21, 0x43, 0, 0}));
	}

	TEST_F(PineDrawTest, InvalidPixelModesAndOutOfBoundsRectsCannotAliasValidData)
	{
		constexpr std::string_view names[]{"target", "texture", "alpha", "depth"};
		auto mem = std::make_unique<GSLocalMemory>();
		ASSERT_TRUE(Internal::Begin({0, 1, 0, 1}, names, 32, 0, 0, 0, false));
		Draw(1, 0, 0, 16, 2, nullptr);
		Local("target", *mem, 0, 1, 63, 1, 1);
		Local("texture", *mem, 0, 1, PSMCT32, 1, 1, 0, 2048);
		Local("alpha", *mem, 0, 1, PSMCT24, 1, 1);
		Local("depth", *mem, 0, 1, PSMZ16, 2, 1, 2047, 0);
		FinishDraw();
		const auto result = End();
		ASSERT_EQ(result.products.size(), 4u);
		for (const Product& p : result.products)
		{
			EXPECT_STREQ(p.status, "unsupported");
			EXPECT_TRUE(p.bytes.empty());
			EXPECT_EQ(p.width, 0u);
		}
	}

	TEST_F(PineDrawTest, JsonProductsUseOnlySelectedDrawAndField)
	{
		constexpr std::string_view names[]{"state", "drawStats", "hwConfig", "frameStats"};
		ASSERT_TRUE(Internal::Begin({1, 1, 1, 1}, names, 1024, 50, 3, 8, true));
		Field(51, 3, 9);
		GSDrawingContext context{};
		context.ZBUF.U64 = 0x100000000ull;
		Draw(52, 4, 11, 1, 42, &context);
		GSHWDrawConfig config{};
		config.nverts = 24;
		Config(config);
		config.nverts = 51;
		Config(config);
		FinishDraw();
		Field(53, 4, 12);
		const auto result = End();
		ASSERT_EQ(result.products.size(), 4u);
		EXPECT_TRUE(result.complete);
		constexpr std::string_view fragments[]{"\"zbuf\":4294967296", "\"indices\":42", "\"vertices\":24", "\"draws\":2,\"transfers\":3"};
		for (u32 i = 0; i < result.products.size(); ++i)
		{
			const Product& p = result.products[i];
			EXPECT_STREQ(p.format, "json");
			EXPECT_EQ(p.offset, 1u);
			EXPECT_EQ(p.draw, i == 3 ? 53u : 52u);
			ASSERT_FALSE(p.bytes.empty());
			const std::string_view json(reinterpret_cast<const char*>(p.bytes.data()), p.bytes.size());
			EXPECT_NE(json.find(fragments[i]), std::string_view::npos);
		}
	}

	TEST_F(PineDrawTest, RejectedAndMismatchedCompositesCannotReuseAnOldImage)
	{
		constexpr std::string_view names[]{"frame"};
		Copy copy;
		ASSERT_TRUE(Internal::Begin({0, 1, 0, 3}, names, 12, 40, 30, 0, true));
		Field(41, 30, 1, 0);
		RejectFrame();
		Internal::Image("frame", 1, 1, "rgba8", UINT32_MAX, Copy::Read, &copy);
		Field(42, 31, 2, 1);
		Frame(nullptr, 0);
		Field(43, 32, 3, 0);
		Internal::Image("frame", 1, 1, "rgba8", UINT32_MAX, Copy::Read, &copy);
		const auto result = End();
		ASSERT_EQ(result.products.size(), 3u);
		EXPECT_STREQ(result.products[0].status, "readFailed");
		EXPECT_STREQ(result.products[1].status, "readFailed");
		EXPECT_STREQ(result.products[2].status, "ok");
		EXPECT_EQ(copy.calls, 1u);
	}

	TEST_F(PineDrawTest, CancelDetachesAnInFlightReadbackBeforeItReturns)
	{
		using namespace std::chrono_literals;
		struct Blocked
		{
			std::promise<void> entered, release;
			static bool Read(void* source, u8* dest, u32 pitch)
			{
				auto& pending = *static_cast<Blocked*>(source);
				pending.entered.set_value();
				pending.release.get_future().wait();
				std::memset(dest, 0xff, pitch);
				return true;
			}
		} copy;
		ASSERT_TRUE(Internal::Begin({0, 1, 0, 1}, target, 4, 0, 0, 0, true));
		Draw(1, 0, 0, 0, 0, nullptr);
		auto gs = std::async(std::launch::async, [&] {
			Internal::Image("target", 1, 1, "rgba8", UINT32_MAX, Blocked::Read, &copy);
		});
		EXPECT_EQ(copy.entered.get_future().wait_for(2s), std::future_status::ready);
		auto cancel = std::async(std::launch::async, [] { Cancel(); });
		const bool detached = cancel.wait_for(1s) == std::future_status::ready;
		EXPECT_TRUE(detached);
		if (detached)
		{
			EXPECT_TRUE(Internal::Begin({0, 1, 0, 1}, target, 4, 1, 0, 0, true));
			Draw(2, 0, 0, 0, 0, nullptr);
		}
		copy.release.set_value();
		gs.get();
		cancel.get();
		if (detached)
		{
			Copy fresh;
			Internal::Image("target", 1, 1, "rgba8", UINT32_MAX, Copy::Read, &fresh);
			const auto result = End();
			ASSERT_EQ(result.products.size(), 1u);
			EXPECT_EQ(result.products[0].bytes, std::vector<u8>(4, 0x79));
		}
	}

	class PineDrawHardware : public GSHWDrawHarness::Fixture
	{
	protected:
		void TearDown() override
		{
			Cancel();
			Fixture::TearDown();
		}

		void Triangle(u32 fbp, bool skip)
		{
			GSHWDrawHarness::Packet p;
			Environment(p, fbp, PSMCT32);
			if (skip)
			{
				GIFReg r{};
				r.TEST.ZTE = 1;
				r.TEST.ZTST = ZTST_NEVER;
				p.Reg(GIF_A_D_REG_TEST_1, r);
			}
			p.Vertex(12 * 16, 30 * 16, 1, 0, 0);
			p.Vertex(268 * 16, 18 * 16, 2, 0, 0);
			p.Vertex(48 * 16, 225 * 16, 3, 0, 0);
			GIFRegPRIM prim{};
			prim.PRIM = GS_TRIANGLELIST;
			p.Send(*m_gs, prim);
		}
	};

	TEST_F(PineDrawHardware, AdjacentWindowsPreserveDeviceSubmissions)
	{
		BringUp();
		Triangle(0, false);
		ASSERT_EQ(m_device->m_draws, 1u);
		const auto control = m_device->m_verts;
		const auto topology = m_device->m_topology;
		const bool dumping = GSConfig.DumpGSData;
		constexpr std::string_view names[]{"state", "hwConfig", "drawStats"};
		const u64 origin = m_gs->s_n;
		for (u32 start : {0u, 1u})
		{
			ASSERT_TRUE(Internal::Begin({start, 1, 0, 1}, names, 4096, m_gs->s_n, 0, 0, true));
			Triangle(0x80, false);
			Triangle(0, false);
			const auto result = End();
			ASSERT_EQ(result.products.size(), 3u);
			EXPECT_TRUE(result.complete);
			for (const Product& p : result.products)
			{
				EXPECT_EQ(p.offset, start);
				EXPECT_EQ(p.draw, origin + 3 * start + 1);
				EXPECT_STREQ(p.status, "ok") << p.name;
			}
			EXPECT_EQ(m_device->m_draws, 3u + 2 * start);
			EXPECT_EQ(m_device->m_topology, topology);
			ASSERT_EQ(m_device->m_verts.size(), control.size());
			for (size_t i = 0; i < control.size(); ++i)
				EXPECT_EQ(m_device->m_verts[i].XYZ.U64, control[i].XYZ.U64);
			EXPECT_EQ(static_cast<bool>(GSConfig.DumpGSData), dumping);
		}
	}

	TEST_F(PineDrawHardware, UploadImageSurvivesSkippedDraw)
	{
		BringUp();
		constexpr std::string_view names[]{"transfer", "target", "hwConfig"};
		ASSERT_TRUE(Internal::Begin({0, 1, 0, 1}, names, 4096, m_gs->s_n, 0, m_gs->s_transfer_n, true));
		GSWriteStamps::Upload upload(*m_gs, 0x3000, 1, PSMCT32, 17, 6, 4, 1);
		upload.Data(1);
		Triangle(0, true);
		const auto result = End();
		ASSERT_EQ(result.products.size(), 3u);
		EXPECT_EQ(m_device->m_draws, 0u);
		EXPECT_STREQ(result.products[0].status, "ok");
		EXPECT_EQ(result.products[0].transfer, result.firstTransfer + 1);
		EXPECT_EQ(result.products[0].bytes, std::vector<u8>(16, 0xff));
		EXPECT_STREQ(result.products[1].status, "noSurface");
		EXPECT_STREQ(result.products[2].status, "unavailable");
	}
} // namespace

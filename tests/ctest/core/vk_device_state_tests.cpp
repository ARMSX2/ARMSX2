// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What GSDeviceVK records after something interrupts it: a command buffer submitted in the middle of a present, a
// descriptor set the driver cannot give, a changed setting, draws held until later ones are recorded, a render pass that
// ends on a draw that reads its target. Each draw has to be recorded with the state it was asked for with.

#include "FakeVulkanDriver.h"
#include "GS/Renderers/Common/GSHeadlessPresent.h"
#include "GS/Renderers/Vulkan/VKShaderCache.h"

namespace
{
	using FakeVulkan::state;

	class VkDeviceState : public FakeVulkan::DeviceTest
	{
	protected:
		void SetUp() override
		{
			DeviceTest::SetUp();
			if (!IsSkipped() && !VKShaderCache::WarmShaderCompiler())
				GTEST_SKIP() << "No GLSL compiler library.";
		}
	};

	/// A headless present of a 512x448 picture on a 640x480 screen, opened after a draw into a 256x256 target.
	class VkPresentRestart : public VkDeviceState
	{
	protected:
		void OpenPresent()
		{
			GSHeadless::SetEnabled(true);
			Open({.name = "Plain", .extensions = {"VK_KHR_push_descriptor"}});
			ASSERT_TRUE(m_opened);
			g_gs_device->ResizeWindow(640, 480, 1.0f);
			m_picture = g_gs_device->CreateRenderTarget(512, 448, GSTexture::Format::Color);
			m_target = g_gs_device->CreateRenderTarget(256, 256, GSTexture::Format::Color);
			ASSERT_TRUE(m_picture && m_target);
			g_gs_device->StretchRect(m_picture, m_target, GSVector4(0.0f, 0.0f, 256.0f, 256.0f), ShaderConvert::COPY, Nearest);
			ASSERT_EQ(g_gs_device->BeginPresent(false), GSDevice::PresentResult::OK);
		}

		void Present()
		{
			g_gs_device->PresentRect(m_picture, GSVector4(0.0f, 0.0f, 1.0f, 1.0f),
				GSVector4(0.0f, 0.0f, 640.0f, 480.0f), PresentShader::COPY, Nearest);
		}

		void ExpectPresentState(const FakeVulkan::Draw& draw)
		{
			ASSERT_TRUE(draw.state.viewport && draw.state.scissor);
			EXPECT_EQ(draw.state.viewport->width, 640.0f);
			EXPECT_EQ(draw.state.viewport->height, 480.0f);
			EXPECT_EQ(draw.state.scissor->offset.x, 0);
			EXPECT_EQ(draw.state.scissor->offset.y, 0);
			EXPECT_EQ(draw.state.scissor->extent.width, 640u);
			EXPECT_EQ(draw.state.scissor->extent.height, 480u);
			EXPECT_EQ(draw.state.texture.imageView, static_cast<GSTextureVK*>(m_picture)->GetView());
			EXPECT_NE(draw.state.pipeline, VkPipeline(VK_NULL_HANDLE));
		}

		void TearDown() override
		{
			if (g_gs_device && m_picture)
				g_gs_device->Recycle(m_picture);
			if (g_gs_device && m_target)
				g_gs_device->Recycle(m_target);
			DeviceTest::TearDown();
			GSHeadless::SetEnabled(false);
		}

		GSTexture* m_picture = nullptr;
		GSTexture* m_target = nullptr;
	};

	/// A device that times the GPU, and enough command buffers on it to use each one's queries again.
	class VkGpuTimer : public VkDeviceState
	{
	protected:
		void TimeCommandBuffers(FakeVulkan::Gpu gpu)
		{
			gpu.timestamps = true;
			Open(std::move(gpu));
			ASSERT_TRUE(m_opened);
			ASSERT_TRUE(g_gs_device->SetGPUTimingEnabled(true));
			// The one that is open now has no timestamp at its start.
			constexpr u32 TIMED = 32;
			for (u32 i = 0; i <= TIMED; i++)
				GSDeviceVK::GetInstance()->ExecuteCommandBuffer(true, "test");
			EXPECT_EQ(state.unreset_timestamps, 0u);
			EXPECT_NEAR(g_gs_device->GetAndResetAccumulatedGPUTime(), TIMED * 0.001f, 0.0001f);
		}
	};
} // namespace

// The upload of the draw's own vertices finds the ring full and submits what is recorded, after the draw has bound
// its texture.
TEST_F(VkPresentRestart, ADrawTheFullVertexRingInterruptsKeepsThePresentsState)
{
	ASSERT_NO_FATAL_FAILURE(OpenPresent());
	const u32 submits = state.submits;
	while (state.submits == submits)
	{
		state.draws.clear();
		Present();
	}
	ASSERT_EQ(state.draws.size(), 1u);
	ExpectPresentState(state.draws[0]);
}

// A texture upload submits between two draws of the present. The second does not set the viewport itself.
TEST_F(VkPresentRestart, TheNextDrawKeepsThePresentsState)
{
	ASSERT_NO_FATAL_FAILURE(OpenPresent());
	Present();
	GSDeviceVK::GetInstance()->ExecuteCommandBufferAndRestartPresent(false, "test");
	state.draws.clear();
	Present();
	ASSERT_EQ(state.draws.size(), 1u);
	ExpectPresentState(state.draws[0]);
}

// The overlay clips each of its draws. One that clips as the last draw before the restart did still has to.
TEST_F(VkPresentRestart, AClipSetAgainAfterTheRestartIsRecorded)
{
	ASSERT_NO_FATAL_FAILURE(OpenPresent());
	GSDeviceVK* const dev = GSDeviceVK::GetInstance();
	const GSVector4i clip(16, 32, 200, 100);
	dev->SetScissor(clip);
	Present();
	dev->ExecuteCommandBufferAndRestartPresent(false, "test");
	dev->SetScissor(clip);
	ASSERT_TRUE(dev->ApplyUtilityState());
	const FakeVulkan::CommandBuffer& cb = state.command_buffers[dev->GetCurrentCommandBuffer()];
	ASSERT_TRUE(cb.viewport && cb.scissor);
	EXPECT_EQ(cb.viewport->width, 640.0f);
	EXPECT_EQ(cb.scissor->offset.x, 16);
	EXPECT_EQ(cb.scissor->offset.y, 32);
	EXPECT_EQ(cb.scissor->extent.width, 184u);
	EXPECT_EQ(cb.scissor->extent.height, 68u);
}

namespace
{
	/// One draw counted in the stencil buffer (GSHWDrawConfig::stencil_counter). Returns how many resolve draws, the
	/// only ones without indices, were recorded.
	size_t DrawStencilCounter()
	{
		GSTexture* const rt = g_gs_device->CreateRenderTarget(256, 256, GSTexture::Format::Color);
		GSVertex vertices[6] = {};
		const u16 indices[6] = {0, 1, 2, 3, 4, 5};
		GSHWDrawConfig config = {};
		config.rt = rt;
		config.verts = vertices;
		config.indices = indices;
		config.nverts = 6;
		config.nindices = 6;
		config.indices_per_prim = 3;
		config.topology = GSHWDrawConfig::Topology::Triangle;
		config.drawarea = GSVector4i(0, 0, 256, 256);
		config.scissor = config.drawarea;
		config.colormask.wrgba = 0x7;
		config.stencil_counter = {.minus_start = 3, .step = {8, 8, 8}, .enable = true};
		state.draws.clear();
		g_gs_device->RenderHW(config);
		g_gs_device->Recycle(rt);
		return state.draws.size();
	}
} // namespace

TEST_F(VkDeviceState, TheStencilCountersResolveIsNotDrawnWithoutItsTextures)
{
	// No push descriptors: the resolve's two textures come from a set of the frame's pool.
	Open({.name = "Plain", .extensions = {"VK_KHR_driver_properties"}});
	ASSERT_TRUE(m_opened);
	ASSERT_EQ(DrawStencilCounter(), 1u);
	EXPECT_NE(state.draws[0].state.set, VkDescriptorSet(VK_NULL_HANDLE));

	state.refused_layout_bindings = 2;
	EXPECT_EQ(DrawStencilCounter(), 0u);
	EXPECT_EQ(state.refusals, 2u);
}

namespace
{
	/// Draws with second draws of the same triangles, or sprites, which wait for the draws after them (GSRowEmitter.h),
	/// on a driver that takes a run of draws in one call. A first draw samples m_first, a second one m_second.
	class VkHeldTwins : public VkDeviceState
	{
	protected:
		void OpenTargets()
		{
			Open({.name = "Plain", .extensions = {"VK_KHR_push_descriptor"}, .run_entry = true});
			ASSERT_TRUE(m_opened);
			m_rt = g_gs_device->CreateRenderTarget(256, 256, GSTexture::Format::Color);
			m_ds = g_gs_device->CreateDepthStencil(256, 256);
			for (GSTexture*& tex : {std::ref(m_first), std::ref(m_second)})
			{
				tex = g_gs_device->CreateTexture(16, 16, 1, GSTexture::Format::Color);
				const std::vector<u32> texels(16 * 16);
				ASSERT_TRUE(tex && tex->Update(GSVector4i(0, 0, 16, 16), texels.data(), 16 * sizeof(u32)));
			}
			ASSERT_TRUE(m_rt && m_ds);
		}

		/// `clip` is the width of the pair's scissor, which tells the pairs apart.
		void DrawPair(int clip, GSHWDrawConfig::VSExpand expand = GSHWDrawConfig::VSExpand::None)
		{
			GSVertex vertices[3] = {};
			vertices[0].XYZ.X = static_cast<u16>(clip);
			const u16 indices[3] = {0, 1, 2};
			for (const bool second : {false, true})
			{
				GSHWDrawConfig config = {};
				config.rt = m_rt;
				config.ds = m_ds;
				config.tex = second ? m_second : m_first;
				config.verts = vertices;
				config.indices = indices;
				config.nverts = 3;
				config.nindices = 3;
				config.indices_per_prim = 3;
				config.topology = GSHWDrawConfig::Topology::Triangle;
				config.vs.expand = expand;
				config.drawarea = GSVector4i(0, 0, 256, 256);
				config.scissor = GSVector4i(0, 0, clip, 256);
				config.colormask.wrgba = 0xF;
				config.depth.ztst = second ? ZTST_GEQUAL : ZTST_GREATER;
				config.depth.zwe = !second;
				GSRowDeviceCache cache = {};
				g_gs_device->DrawRow(config, cache);
			}
		}

		void ExpectDraw(size_t i, GSTexture* tex, u32 clip)
		{
			ASSERT_LT(i, state.indexed_draws.size());
			const FakeVulkan::CommandBuffer& cb = state.indexed_draws[i].state;
			EXPECT_EQ(cb.texture.imageView, static_cast<GSTextureVK*>(tex)->GetView()) << "draw " << i;
			ASSERT_TRUE(cb.scissor) << "draw " << i;
			EXPECT_EQ(cb.scissor->extent.width, clip) << "draw " << i;
		}

		void TearDown() override
		{
			for (GSTexture* tex : {m_rt, m_ds, m_first, m_second})
			{
				if (g_gs_device && tex)
					g_gs_device->Recycle(tex);
			}
			DeviceTest::TearDown();
		}

		GSTexture* m_rt = nullptr;
		GSTexture* m_ds = nullptr;
		GSTexture* m_first = nullptr;
		GSTexture* m_second = nullptr;
	};
} // namespace

TEST_F(VkHeldTwins, TheSecondDrawsShareOneCallOfTheRunEntry)
{
	ASSERT_NO_FATAL_FAILURE(OpenTargets());
	for (int i = 0; i < 4; i++)
		DrawPair(16 + i);
	GSDeviceVK::GetInstance()->EndRenderPass();

	// The first draws went ahead, then every second one in its order, each with its own state.
	ASSERT_EQ(state.indexed_draws.size(), 8u);
	for (u32 i = 0; i < 4; i++)
	{
		ExpectDraw(i, m_first, 16 + i);
		ExpectDraw(4 + i, m_second, 16 + i);
	}
	const u32 run = state.indexed_draws[4].run;
	EXPECT_NE(run, 0u);
	for (u32 i = 5; i < 8; i++)
		EXPECT_EQ(state.indexed_draws[i].run, run) << "draw " << i;
}

// The run entry does not take sprites the vertex program expands. One held after draws that did go in a run binds its
// texture again, although it is the one those draws sampled.
TEST_F(VkHeldTwins, ASecondDrawWithItsOwnCallsAfterARunBindsItsTexture)
{
	ASSERT_NO_FATAL_FAILURE(OpenTargets());
	ASSERT_TRUE(g_gs_device->Features().vs_expand);
	DrawPair(16);
	DrawPair(17);
	DrawPair(18, GSHWDrawConfig::VSExpand::Sprite);
	GSDeviceVK::GetInstance()->EndRenderPass();

	ASSERT_EQ(state.indexed_draws.size(), 6u);
	for (u32 i = 0; i < 3; i++)
	{
		ExpectDraw(i, m_first, 16 + i);
		ExpectDraw(3 + i, m_second, 16 + i);
	}
	EXPECT_NE(state.indexed_draws[4].run, 0u);
	EXPECT_EQ(state.indexed_draws[5].run, 0u);
}

namespace
{
	/// Draws that read their target in the render pass, on a driver that is told so before each of them.
	class VkDeclaredLoop : public VkDeviceState
	{
	protected:
		static FakeVulkan::Gpu Turnip()
		{
			return {.name = "Turnip Adreno (TM) 650",
				.vendor_id = GpuVendorID::Qualcomm,
				.driver_id = VK_DRIVER_ID_MESA_TURNIP,
				.driver_info = "Mesa 27.0.0-devel (git-axfl3-001)",
				.extensions = {"VK_KHR_push_descriptor", "VK_KHR_driver_properties",
					"VK_EXT_attachment_feedback_loop_layout", "VK_EXT_attachment_feedback_loop_dynamic_state"},
				.features = {"attachmentFeedbackLoopLayout", "attachmentFeedbackLoopDynamicState"},
				.run_entry = true};
		}

		void OpenTargets(FakeVulkan::Gpu gpu)
		{
			Open(std::move(gpu));
			ASSERT_TRUE(m_opened);
			for (GSTexture*& rt : m_targets)
				ASSERT_TRUE(rt = g_gs_device->CreateRenderTarget(256, 256, GSTexture::Format::Color));
		}

		/// A draw into the first or the second target. One that does not read keeps the open pass on its target.
		void Draw(u32 target, bool reads)
		{
			GSVertex vertices[3] = {};
			const u16 indices[3] = {0, 1, 2};
			GSHWDrawConfig config = {};
			config.rt = m_targets[target];
			config.verts = vertices;
			config.indices = indices;
			config.nverts = 3;
			config.nindices = 3;
			config.indices_per_prim = 3;
			config.topology = GSHWDrawConfig::Topology::Triangle;
			config.drawarea = GSVector4i(0, 0, 256, 256);
			config.scissor = config.drawarea;
			config.colormask.wrgba = 0xF;
			config.ps.fbmask = reads;
			config.road.rt_loop = reads;
			config.road.carry_rt = true;
			g_gs_device->RenderHW(config);
		}

		const FakeVulkan::CommandBuffer& Recorded(size_t i) const { return state.indexed_draws.at(i).state; }

		void TearDown() override
		{
			for (GSTexture* rt : m_targets)
			{
				if (g_gs_device && rt)
					g_gs_device->Recycle(rt);
			}
			DeviceTest::TearDown();
		}

		std::array<GSTexture*, 2> m_targets = {};
	};
} // namespace

// The driver makes a draw wait for the GPU while a loop is declared, and its run entry takes none. The draws of a pass
// whose pipelines have no loop to declare do not write the value, so the pass before has to leave none.
TEST_F(VkDeclaredLoop, APassAfterAReaderHasNoLoopDeclared)
{
	ASSERT_NO_FATAL_FAILURE(OpenTargets(Turnip()));
	Draw(0, true);
	for (u32 i = 0; i < 4; i++)
		Draw(1, false);
	GSDeviceVK::GetInstance()->EndRenderPass();

	ASSERT_EQ(state.indexed_draws.size(), 5u);
	EXPECT_EQ(Recorded(0).loop, VkImageAspectFlags(VK_IMAGE_ASPECT_COLOR_BIT));
	for (u32 i = 1; i < 5; i++)
	{
		EXPECT_EQ(Recorded(i).loop, 0u) << "draw " << i;
		EXPECT_FALSE(Recorded(i).untiled) << "draw " << i;
		EXPECT_NE(state.indexed_draws[i].run, 0u) << "draw " << i;
	}
	EXPECT_EQ(state.loop_sets_forbidden, 0u);
}

// The driver stops tiling a pass only where a draw finds a loop that changed. Told the value it already has, it would
// tile the pass, and the draws would read old memory. So a pass cannot open on the value the last one ended on.
TEST_F(VkDeclaredLoop, EveryPassWithAReaderIsUntiled)
{
	ASSERT_NO_FATAL_FAILURE(OpenTargets(Turnip()));
	GSDeviceVK* const dev = GSDeviceVK::GetInstance();
	for (u32 pass = 0; pass < 4; pass++)
	{
		Draw(pass & 1, true);
		Draw(pass & 1, true);
	}
	// A submit in the middle of the pass, which goes on in the next command buffer.
	dev->ExecuteCommandBufferAndRestartRenderPass(false, nullptr);
	Draw(1, true);
	Draw(0, false);
	dev->EndRenderPass();

	ASSERT_EQ(state.indexed_draws.size(), 10u);
	for (u32 i = 0; i < 9; i++)
	{
		EXPECT_EQ(Recorded(i).loop, VkImageAspectFlags(VK_IMAGE_ASPECT_COLOR_BIT)) << "draw " << i;
		EXPECT_TRUE(Recorded(i).untiled) << "draw " << i;
	}
	EXPECT_EQ(Recorded(9).loop, 0u);
	EXPECT_FALSE(Recorded(9).untiled);
	EXPECT_EQ(state.loop_sets_forbidden, 0u);
}

// One write for each draw whose pipeline has the loop, and one more only where a pass ends on a reader.
TEST_F(VkDeclaredLoop, OnlyAPassThatEndsOnAReaderWritesAtItsEnd)
{
	ASSERT_NO_FATAL_FAILURE(OpenTargets(Turnip()));
	GSDeviceVK* const dev = GSDeviceVK::GetInstance();
	Draw(0, false);
	dev->EndRenderPass();
	EXPECT_EQ(state.loop_sets, 0u);

	Draw(0, true);
	Draw(0, false);
	dev->EndRenderPass();
	EXPECT_EQ(state.loop_sets, 2u);

	Draw(0, true);
	dev->EndRenderPass();
	EXPECT_EQ(state.loop_sets, 4u);

	Draw(0, false);
	dev->EndRenderPass();
	EXPECT_EQ(state.loop_sets, 4u);
}

// Without the dynamic state the pipelines declare the loop, and the driver has no function to set it with.
TEST_F(VkDeclaredLoop, WithoutTheDynamicStateNothingIsSet)
{
	FakeVulkan::Gpu gpu = Turnip();
	gpu.extensions.erase("VK_EXT_attachment_feedback_loop_dynamic_state");
	gpu.features.erase("attachmentFeedbackLoopDynamicState");
	gpu.missing_functions = {"vkCmdSetAttachmentFeedbackLoopEnableEXT"};
	ASSERT_NO_FATAL_FAILURE(OpenTargets(std::move(gpu)));
	Draw(0, true);
	Draw(1, false);
	GSDeviceVK::GetInstance()->EndRenderPass();
	ASSERT_EQ(state.indexed_draws.size(), 2u);
	EXPECT_EQ(state.loop_sets, 0u);
}

TEST_F(VkGpuTimer, TheCommandBufferResetsItsQueries)
{
	ASSERT_NO_FATAL_FAILURE(TimeCommandBuffers({.name = "Plain", .extensions = {"VK_KHR_push_descriptor"}}));
	EXPECT_GT(state.command_query_resets, 0u);
	EXPECT_EQ(state.host_query_resets, 0u);
}

// A reset in the command buffer waits for all work before it, the previous submit's included. The drivers that can take
// it from the CPU get none.
TEST_F(VkGpuTimer, TheCpuResetsTheQueriesWhereTheDriverCan)
{
	ASSERT_NO_FATAL_FAILURE(TimeCommandBuffers({.name = "Plain",
		.extensions = {"VK_KHR_push_descriptor", "VK_EXT_host_query_reset"},
		.features = {"hostQueryReset"}}));
	EXPECT_EQ(state.command_query_resets, 0u);
	EXPECT_GT(state.host_query_resets, 0u);
}

// A late read is polled once a field. Whether its copy is done has to come from the driver then: without a window, or
// while the same picture is presented again, nothing else asks for the fences before the command buffers run out.
TEST_F(VkDeviceState, ADownloadIsReadyAsSoonAsItsSubmissionIsFinished)
{
	Open({.name = "Plain", .extensions = {"VK_KHR_push_descriptor"}});
	ASSERT_TRUE(m_opened);
	GSDeviceVK* const dev = GSDeviceVK::GetInstance();
	std::unique_ptr<GSTexture> target(dev->CreateRenderTarget(64, 64, GSTexture::Format::Color, false));
	std::unique_ptr<GSDownloadTexture> download = dev->CreateDownloadTexture(64, 64, GSTexture::Format::Color);
	ASSERT_TRUE(target && download);
	const GSVector4i rect(0, 0, 64, 64);
	dev->ClearRenderTarget(target.get(), 0xFF102030u);

	state.gpu_finishes = false;
	download->CopyFromTexture(rect, target.get(), rect, 0);
	EXPECT_FALSE(download->Poll()) << "not submitted yet";
	dev->ExecuteCommandBuffer(false, "test");
	EXPECT_FALSE(download->Poll()) << "submitted, and the GPU is at it";
	state.unfinished.clear();
	EXPECT_TRUE(download->Poll()) << "finished";
	EXPECT_EQ(state.timeouts, 0u);

	dev->Recycle(target.release());
}

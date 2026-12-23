// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What GSDeviceVK records after something interrupts it: a command buffer submitted in the middle of a present, a
// descriptor set the driver cannot give, a changed setting. Each draw has to be recorded with the state it was
// asked for with.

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
			g_gs_device->PresentRect(m_picture, GSVector4(0.0f, 0.0f, 1.0f, 1.0f), nullptr,
				GSVector4(0.0f, 0.0f, 640.0f, 480.0f), PresentShader::COPY, 0.0f, Nearest);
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

// GS.cpp clears the sampler cache when anisotropic filtering changes. A draw that then asks for the sampler the last
// draw had must get it.
TEST_F(VkDeviceState, ADrawKeepsItsSamplerWhenAnisotropicFilteringChanges)
{
	Open({.name = "Plain", .extensions = {"VK_KHR_push_descriptor"}});
	ASSERT_TRUE(m_opened);
	GSDeviceVK* const dev = GSDeviceVK::GetInstance();
	const auto sampler = [&]() {
		dev->PSSetSampler(GSHWDrawConfig::SamplerSelector::Linear());
		EXPECT_TRUE(dev->ApplyTFXState());
		return state.command_buffers[dev->GetCurrentCommandBuffer()].texture.sampler;
	};

	ASSERT_TRUE(state.samplers.contains(sampler()));
	ASSERT_EQ(state.samplers.at(sampler()).magFilter, VK_FILTER_LINEAR);
	g_gs_device->ClearSamplerCache();
	dev->InvalidateCachedState();
	ASSERT_TRUE(state.samplers.contains(sampler()));
	EXPECT_EQ(state.samplers.at(sampler()).magFilter, VK_FILTER_LINEAR);
}

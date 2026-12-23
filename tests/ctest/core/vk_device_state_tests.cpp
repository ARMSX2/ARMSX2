// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What GSDeviceVK records after something interrupts it: a command buffer submitted in the middle of a present, a
// descriptor set the driver cannot give, a changed setting. Each draw has to be recorded with the state it was
// asked for with.

#include "FakeVulkanDriver.h"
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
} // namespace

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

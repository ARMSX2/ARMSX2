// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A GSDeviceVK on a window of the fake Vulkan driver, with frame generation switched on.

#pragma once

#include "FakeVulkanDriver.h"
#include "GS/Renderers/Vulkan/GSLsfg.h"
#include "GS/Renderers/Vulkan/VKShaderCache.h"

#include "common/FileSystem.h"

#include "imgui.h"

#include <string>
#include <vector>

#include <unistd.h>

class VkFrameGeneration : public FakeVulkan::DeviceTest
{
protected:
	void SetUp() override
	{
		DeviceTest::SetUp();
		if (!IsSkipped() && !VKShaderCache::WarmShaderCompiler())
			GTEST_SKIP() << "No GLSL compiler library.";
		ImGui::CreateContext();
		ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
		ImGui::GetIO().DisplaySize = ImVec2(640.0f, 480.0f);
		ImGui::GetIO().IniFilename = nullptr;
	}

	void TearDown() override
	{
		DeviceTest::TearDown();
		GSConfig.LsfgEnabled = false;
		GSConfig.LsfgDllPath = {};
		if (!m_dll.empty())
			FileSystem::DeleteFilePath(m_dll.c_str());
		if (ImGui::GetCurrentContext())
			ImGui::DestroyContext();
	}

	/// The player's Lossless.dll. This much passes for one: a DOS header that points to a PE signature.
	virtual std::vector<u8> Dll()
	{
		std::vector<u8> bytes(0x44);
		bytes[0] = 'M';
		bytes[1] = 'Z';
		bytes[0x3C] = 0x40;
		bytes[0x40] = 'P';
		bytes[0x41] = 'E';
		return bytes;
	}

	/// What frame generation needs of a GPU.
	static FakeVulkan::Gpu Plain()
	{
		return {.name = "Plain",
			.extensions = {"VK_KHR_swapchain", "VK_KHR_push_descriptor", "VK_KHR_vulkan_memory_model", "VK_EXT_robustness2"},
			.features = {"vulkanMemoryModel", "nullDescriptor"}};
	}

	/// A device on a window, with frame generation switched on or off.
	void OpenOnWindow(bool generate, u32 multiplier = 2, FakeVulkan::Gpu gpu = Plain())
	{
		if (generate)
		{
			const std::vector<u8> bytes = Dll();
			m_dll = ::testing::TempDir() + "frame_generation_test." + std::to_string(getpid()) + ".dll";
			ASSERT_TRUE(FileSystem::WriteBinaryFile(m_dll.c_str(), bytes.data(), bytes.size()));
		}
		GSConfig.LsfgEnabled = generate;
		GSConfig.LsfgMultiplier = static_cast<u8>(multiplier);
		GSConfig.LsfgDllPath = m_dll;

		WindowInfo window;
		window.type = WindowInfo::Type::Wayland;
		window.display_connection = window.window_handle = this;
		window.surface_width = 640;
		window.surface_height = 480;
		Open(std::move(gpu), ARMSX2_SOURCE_RESOURCES, window);
		ASSERT_TRUE(m_opened);
		FakeVulkan::state.presents.clear();
	}

	/// One present: a new picture of the game, or the picture before again.
	void Present(bool new_picture = true)
	{
		ImGui::NewFrame();
		const GSDevice::PresentResult result = g_gs_device->BeginPresent(false);
		if (result != GSDevice::PresentResult::OK)
			ImGui::EndFrame();
		ASSERT_EQ(result, GSDevice::PresentResult::OK);
		g_gs_device->NotePresentHasNewFrame();
		if (new_picture)
			g_gs_device->NotePresentHasNewPicture();
		g_gs_device->EndPresent();
	}

	/// The pictures one present puts on the window: the game's, and the generated ones before it. None is held for a GPU
	/// that has not finished them.
	size_t Pictures()
	{
		const size_t before = FakeVulkan::state.presents.size();
		Present();
		g_gs_device->PresentHeld(GSDevice::FOREVER);
		return FakeVulkan::state.presents.size() - before;
	}

	std::string m_dll;
};

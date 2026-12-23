// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What a window sees of GSDeviceVK's presents while frame generation makes some of the pictures. The Vulkan driver is
// the fake one, and the interpolator is a stand-in that makes one picture between every two and draws nothing.

#include "FakeVulkanDriver.h"
#include "GS/Renderers/Vulkan/GSLsfg.h"
#include "GS/Renderers/Vulkan/VKShaderCache.h"

#include "FrameGen.h"
#include "LosslessDll.h"

#include "common/FileSystem.h"

#include "imgui.h"

#include <unistd.h>

namespace Vulkan
{
	FrameGen::FrameGen(MemoryAllocator& memory_allocator_, GSDeviceVK* device_)
		: memory_allocator(memory_allocator_)
		, gs_device(device_)
	{
	}
	FrameGen::~FrameGen() = default;
	void FrameGen::Process(const Device&, vk::CommandBuffer, VkImage, VkImageView, VkExtent2D, VkFormat, VkExtent2D) {}
	size_t FrameGen::WantedGenerations(size_t capacity) { return std::min<size_t>(capacity, 1); }
	size_t FrameGen::GeneratedFrameCount() const { return 1; }
	const char* FrameGen::UnavailableReason() const { return ""; }
	void FrameGen::GenerateInto(const Device&, vk::CommandBuffer, VkImage, VkImageView, size_t) {}
} // namespace Vulkan

namespace VideoCore::FrameGen
{
	bool DllHasLsfg4(const std::string&) { return false; }
	DllContents InspectDll(const std::string&) { return {}; }
} // namespace VideoCore::FrameGen

namespace
{
	using FakeVulkan::state;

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

		/// A device on a window, with frame generation switched on or off.
		void OpenOnWindow(bool generate)
		{
			if (generate)
			{
				// What a file has to have to pass for a Lossless.dll: a DOS header that points to a PE signature.
				std::vector<u8> bytes(0x44);
				bytes[0] = 'M';
				bytes[1] = 'Z';
				bytes[0x3C] = 0x40;
				bytes[0x40] = 'P';
				bytes[0x41] = 'E';
				m_dll = ::testing::TempDir() + "vk_frame_generation_tests." + std::to_string(getpid()) + ".dll";
				ASSERT_TRUE(FileSystem::WriteBinaryFile(m_dll.c_str(), bytes.data(), bytes.size()));
			}
			GSConfig.LsfgEnabled = generate;
			GSConfig.LsfgMultiplier = 2;
			GSConfig.LsfgDllPath = m_dll;

			WindowInfo window;
			window.type = WindowInfo::Type::Wayland;
			window.display_connection = window.window_handle = this;
			window.surface_width = 640;
			window.surface_height = 480;
			Open({.name = "Plain",
					 .extensions = {"VK_KHR_swapchain", "VK_KHR_push_descriptor", "VK_KHR_vulkan_memory_model",
						 "VK_EXT_robustness2"},
					 .features = {"vulkanMemoryModel", "nullDescriptor"}},
				ARMSX2_SOURCE_RESOURCES, window);
			ASSERT_TRUE(m_opened);
			state.presents.clear();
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

		std::string m_dll;
	};
} // namespace

TEST_F(VkFrameGeneration, AGeneratedPictureIsPresentedBeforeEachOfTheGames)
{
	ASSERT_NO_FATAL_FAILURE(OpenOnWindow(true));
	u32 acquires = 0;
	state.on_present = [&] { acquires = state.acquires; };
	for (u32 i = 1; i <= 4; i++)
	{
		ASSERT_NO_FATAL_FAILURE(Present());
		EXPECT_TRUE(GSLsfg::IsActive());
		ASSERT_EQ(state.presents.size(), i * 2);
		// The game's picture was drawn into an image that was acquired before the one for the generated picture.
		const u32 images = static_cast<u32>(state.swap_chain_images.size());
		EXPECT_EQ(state.presents[i * 2 - 2].image, (acquires - 1) % images);
		EXPECT_EQ(state.presents[i * 2 - 1].image, (acquires - 2) % images);
		EXPECT_EQ(state.acquires, acquires + 1) << "the next image was not acquired after the present";
	}
}

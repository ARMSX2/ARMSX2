// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What a window sees of GSDeviceVK's presents while frame generation makes some of the pictures. The Vulkan driver is
// the fake one, and the interpolator is a stand-in that makes one picture between every two and draws nothing.

#include "FakeVulkanDriver.h"
#include "GS/PanelRecord.h"
#include "GS/PanelSync.h"
#include "GS/Renderers/Vulkan/GSLsfg.h"
#include "GS/Renderers/Vulkan/VKShaderCache.h"
#include "VMManager.h"

#include "FrameGen.h"
#include "LosslessDll.h"

#include "common/FileSystem.h"

#include "imgui.h"

#include <chrono>
#include <thread>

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

	/// What has to be the same with frame generation (true) and without it.
	class VkWindowPresent : public VkFrameGeneration, public ::testing::WithParamInterface<bool>
	{
	protected:
		/// Presents a picture, or the one before again, and says whether the GPU had finished the submission of the
		/// present before by the time the game's picture went to the window.
		bool PresentBeforeWasDone(bool new_picture)
		{
			const GSDeviceVK* const dev = GSDeviceVK::GetInstance();
			const u64 before = std::exchange(m_submission, dev->GetCurrentFenceCounter());
			u64 completed = 0;
			state.on_present = [&] { completed = dev->GetCompletedFenceCounter(); };
			Present(new_picture);
			state.on_present = {};
			EXPECT_EQ(GSLsfg::IsActive(), GetParam());
			return completed >= before;
		}

		u64 m_submission = 0;
	};
	INSTANTIATE_TEST_SUITE_P(, VkWindowPresent, ::testing::Bool(),
		[](const auto& info) { return info.param ? "FrameGeneration" : "Plain"; });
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

// The GS thread waits for the picture before from the fifth in a row that the GPU did not finish in time, and no longer
// once the GPU has kept up again.
TEST_P(VkWindowPresent, WaitsForThePictureBeforeWhileTheGpuIsBehind)
{
	ASSERT_NO_FATAL_FAILURE(OpenOnWindow(GetParam()));
	PresentBeforeWasDone(true);
	for (int stretch = 0; stretch < 2; stretch++)
	{
		state.gpu_finishes = false;
		PresentBeforeWasDone(true);
		for (int i = 1; i <= 12; i++)
			EXPECT_EQ(PresentBeforeWasDone(true), i >= 5) << "picture " << i << " of stretch " << stretch;

		state.gpu_finishes = true;
		state.unfinished.clear();
		for (int i = 0; i < 8; i++)
			PresentBeforeWasDone(true);
	}
}

// A game that draws every second field: the picture before is shown again right after it, and the GPU cannot have
// finished it by then. One picture in four runs late.
TEST_P(VkWindowPresent, DoesNotWaitForAPictureThatIsShownAgain)
{
	ASSERT_NO_FATAL_FAILURE(OpenOnWindow(GetParam()));
	state.gpu_finishes = false;
	for (int i = 0; i < 32; i++)
	{
		if (i % 4 != 3)
		{
			state.unfinished.clear();
			GSDeviceVK::GetInstance()->ScanForCommandBufferCompletion();
		}
		PresentBeforeWasDone(true);
		EXPECT_FALSE(PresentBeforeWasDone(false)) << "picture " << i;
	}
}

// The driver says that the window no longer takes the swap chain's images.
TEST_P(VkWindowPresent, AChainThatIsOutOfDateIsMadeAgainAtTheNextPresent)
{
	ASSERT_NO_FATAL_FAILURE(OpenOnWindow(GetParam()));
	ASSERT_NO_FATAL_FAILURE(Present());
	const u32 chains = state.swap_chains;
	u32 acquires = 0;
	state.on_present = [&] { acquires = state.acquires; };
	state.present_result = VK_ERROR_OUT_OF_DATE_KHR;
	ASSERT_NO_FATAL_FAILURE(Present());
	EXPECT_EQ(state.acquires, acquires) << "an image was taken from the chain that is out of date";
	EXPECT_EQ(state.swap_chains, chains);
	state.present_result = VK_SUCCESS;
	ASSERT_NO_FATAL_FAILURE(Present());
	EXPECT_EQ(state.swap_chains, chains + 1);
}

// The answer to a present of a window that was turned, and of one that only composes differently now.
TEST_P(VkWindowPresent, OnlyATurnedWindowGetsANewChainWhenItIsSuboptimal)
{
	ASSERT_NO_FATAL_FAILURE(OpenOnWindow(GetParam()));
	ASSERT_NO_FATAL_FAILURE(Present());
	const u32 chains = state.swap_chains;
	state.present_result = VK_SUBOPTIMAL_KHR;
	ASSERT_NO_FATAL_FAILURE(Present());
	ASSERT_NO_FATAL_FAILURE(Present());
	EXPECT_EQ(state.swap_chains, chains);
	state.surface_transform = VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR;
	ASSERT_NO_FATAL_FAILURE(Present());
	state.present_result = VK_SUCCESS;
	ASSERT_NO_FATAL_FAILURE(Present());
	EXPECT_EQ(state.swap_chains, chains + 1);
}

// The pictures are asked for a few refreshes ahead of now, so the period has to be the screen's present one.
TEST_F(VkFrameGeneration, ReadsTheRefreshPeriodAgainWhenTheScreensRateChanges)
{
	ASSERT_NO_FATAL_FAILURE(OpenOnWindow(true));
	// The device asks for this extension only on Android.
	const_cast<GSDeviceVK::OptionalExtensions&>(GSDeviceVK::GetInstance()->GetOptionalExtensions()).vk_google_display_timing = true;

	// Presents until the first picture of a present has a time, which takes presents that come regularly, and gives how
	// far ahead that time was before that present and after it.
	const auto ahead = [this]() -> std::pair<s64, s64> {
		const auto now = [] {
			return std::chrono::duration_cast<std::chrono::nanoseconds>(
				std::chrono::steady_clock::now().time_since_epoch()).count();
		};
		for (int i = 0; i < 100; i++)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
			const size_t first = state.presents.size();
			const s64 before = now();
			Present();
			const s64 after = now();
			if (first < state.presents.size() && state.presents[first].time)
			{
				const s64 time = static_cast<s64>(state.presents[first].time->desiredPresentTime);
				return {time - before, time - after};
			}
		}
		ADD_FAILURE() << "No picture had a time.";
		return {};
	};

	EXPECT_GE(ahead().first, static_cast<s64>(3 * state.refresh_ns));
	ahead();
	EXPECT_EQ(state.refresh_reads, 1u);

	state.refresh_ns /= 2;
	PanelSync::display_changes.fetch_add(1, std::memory_order_relaxed);
	EXPECT_LE(ahead().second, static_cast<s64>(3 * state.refresh_ns));
	EXPECT_EQ(state.refresh_reads, 2u);
}

#ifdef PCSX2_RECOMPILER_TESTS
// Frame generation that runs has a FIFO chain, and the frame limiter does not follow the screen. Its switch stays on
// where it cannot run. The chain is then the player's mailbox one again, and the limiter follows.
TEST_F(VkFrameGeneration, PanelSyncStaysOutOnlyWhileFrameGenerationCanRun)
{
	const Pcsx2Config::GSOptions options = EmuConfig.GS;
	EmuConfig.GS.PanelSync = true;
	EmuConfig.GS.LsfgEnabled = true;
	PanelSync::display_rate = 60.0f;
	VMManager::Internal::SetStateForTests(VMState::Running);
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f);

	const auto present = [this] {
		Present();
		// On Android the swap chain writes this itself.
		PanelSync::record.present_mode = state.present_mode;
		return PanelSync::Eligible();
	};
	const auto gpu = [](bool supported) { GSLsfg::NoteRendererCapability(true, supported, {}); };

	ASSERT_NO_FATAL_FAILURE(OpenOnWindow(true));
	gpu(true);
	EXPECT_EQ(present(), PanelSync::Reason::PresentMode);
	EXPECT_TRUE(GSLsfg::IsActive());

	const struct
	{
		const char* name;
		std::function<void()> stop, start;
	} cases[] = {
		{"no Lossless.dll", [] { GSConfig.LsfgDllPath = {}; }, [this] { GSConfig.LsfgDllPath = m_dll; }},
		{"a GPU that is not supported", [&] { gpu(false); }, [&] { gpu(true); }},
		{"a GPU that was lost while it ran", GSLsfg::NoteDeviceLost, GSLsfg::ForgetDeviceLost},
	};
	for (const auto& [name, stop, start] : cases)
	{
		SCOPED_TRACE(name);
		stop();
		EXPECT_EQ(present(), PanelSync::Reason::None);
		EXPECT_FALSE(GSLsfg::IsActive());
		start();
		EXPECT_EQ(present(), PanelSync::Reason::PresentMode);
		EXPECT_TRUE(GSLsfg::IsActive());
	}

	VMManager::Internal::SetStateForTests(VMState::Shutdown);
	PanelSync::record.present_mode = -1;
	PanelSync::display_rate = 0.0f;
	EmuConfig.GS = options;
}
#endif

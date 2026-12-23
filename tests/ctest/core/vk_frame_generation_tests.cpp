// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What a window sees of GSDeviceVK's presents while frame generation makes some of the pictures. The Vulkan driver is
// the fake one, and the interpolator is a stand-in that makes as many pictures as it may and draws nothing.

#include "FrameGenerationTest.h"
#include "GS/PanelRecord.h"
#include "GS/PanelSync.h"
#include "VMManager.h"

#include "FrameGen.h"
#include "LosslessDll.h"

#include <chrono>
#include <thread>

static u32 s_interpolators_made;

namespace Vulkan
{
	FrameGen::FrameGen(MemoryAllocator& memory_allocator_, GSDeviceVK* device_)
		: memory_allocator(memory_allocator_)
		, gs_device(device_)
	{
		s_interpolators_made++;
	}
	FrameGen::~FrameGen() = default;
	void FrameGen::Process(const Device&, vk::CommandBuffer, VkImage, VkImageView, VkExtent2D, VkFormat, VkExtent2D) {}
	size_t FrameGen::WantedGenerations(size_t capacity) { return capacity; }
	size_t FrameGen::GeneratedFrameCount() const { return LSFG_MAX_GENERATIONS; }
	const char* FrameGen::UnavailableReason() const { return ""; }
	void FrameGen::GenerateInto(const Device&, vk::CommandBuffer, VkImage, VkImageView, size_t, u32) {}
} // namespace Vulkan

namespace VideoCore::FrameGen
{
	bool DllHasLsfg4(const std::string&) { return false; }
	DllContents InspectDll(const std::string&) { return {}; }
} // namespace VideoCore::FrameGen

namespace
{
	using FakeVulkan::state;

	/// At each multiplier.
	class VkFrameGenerationFailure : public VkFrameGeneration, public ::testing::WithParamInterface<u32>
	{
	protected:
		void ExpectToGoOn();
		void Refuse(VkResult& call, bool recorded);

		u32 m_timeouts = 0; ///< waits that ended in vain while it failed
	};
	INSTANTIATE_TEST_SUITE_P(, VkFrameGenerationFailure, ::testing::Values(2u, 3u, 4u),
		[](const auto& info) { return "x" + std::to_string(info.param); });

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

// What must hold after frame generation failed in the middle of a present: it goes on, nothing waits in vain, and no
// image is kept from the window.
void VkFrameGenerationFailure::ExpectToGoOn()
{
	for (int i = 0; i < 12; i++)
	{
		EXPECT_EQ(Pictures(), GetParam()) << "present " << i << " after it";
		EXPECT_EQ(state.held_images.size(), 1u);
	}
	EXPECT_EQ(state.timeouts, m_timeouts);
	EXPECT_EQ(state.signalled_twice, 0u);
	EXPECT_EQ(state.late_fences_reused, 0u);
}

// The window gives an image for a generated picture, and the screen goes on showing that image.
TEST_P(VkFrameGenerationFailure, AnImageThatIsNotReadyInTime)
{
	ASSERT_NO_FATAL_FAILURE(OpenOnWindow(true, GetParam()));
	ASSERT_NO_FATAL_FAILURE(Present());
	state.late_image = true;
	EXPECT_EQ(Pictures(), 1u);
	m_timeouts = 1;
	ExpectToGoOn();
}

// The driver refuses a call of the commands for the generated pictures. The game's own picture is presented.
// When the interpolator had recorded its commands by then, another one takes its place.
void VkFrameGenerationFailure::Refuse(VkResult& call, bool recorded)
{
	ASSERT_NO_FATAL_FAILURE(OpenOnWindow(true, GetParam()));
	for (int i = 0; i < 12; i++)
		EXPECT_EQ(Pictures(), GetParam());
	state.on_submit = [&call] { call = VK_ERROR_OUT_OF_DEVICE_MEMORY; };
	EXPECT_EQ(Pictures(), 1u);
	state.on_submit = {};
	EXPECT_EQ(call, VK_SUCCESS) << "not called";
	s_interpolators_made = 0;
	ExpectToGoOn();
	EXPECT_EQ(s_interpolators_made, recorded ? 1u : 0u);
}

TEST_P(VkFrameGenerationFailure, CommandsThatCannotBegin)
{
	Refuse(state.next_begin, false);
}

TEST_P(VkFrameGenerationFailure, CommandsThatCannotEnd)
{
	Refuse(state.next_end, true);
}

TEST_P(VkFrameGenerationFailure, CommandsThatAreNotTaken)
{
	Refuse(state.next_submit, true);
}

// The GPU is lost in the commands for the generated pictures. The device notices at its own next submission, and by then
// frame generation is still active, which is how GSRenderer knows what to blame (GSLsfg::NoteDeviceLost).
TEST_F(VkFrameGeneration, IsStillActiveWhenTheGpuItLostIsNoticed)
{
	ASSERT_NO_FATAL_FAILURE(OpenOnWindow(true));
	ASSERT_NO_FATAL_FAILURE(Present());
	s_interpolators_made = 0;
	state.on_submit = [] { state.next_submit = VK_ERROR_DEVICE_LOST; };
	ASSERT_NO_FATAL_FAILURE(Present());
	state.on_submit = {};
	state.next_submit = VK_ERROR_DEVICE_LOST;
	ASSERT_NO_FATAL_FAILURE(Present());
	EXPECT_EQ(g_gs_device->BeginPresent(false), GSDevice::PresentResult::DeviceLost);
	EXPECT_TRUE(GSLsfg::IsActive());
	EXPECT_EQ(s_interpolators_made, 0u) << "it was started again on the lost device";
}

// The window no longer takes the chain's images. The chain is made again, and the slots of frame generation are not.
TEST_P(VkFrameGenerationFailure, PicturesTheWindowDoesNotTake)
{
	ASSERT_NO_FATAL_FAILURE(OpenOnWindow(true, GetParam()));
	ASSERT_NO_FATAL_FAILURE(Present());
	state.present_result = VK_ERROR_OUT_OF_DATE_KHR;
	ASSERT_NO_FATAL_FAILURE(Present());
	state.present_result = VK_SUCCESS;
	ExpectToGoOn();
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

// A window that is turned, on a GPU without push descriptors: every generated picture is drawn turned, with a descriptor
// set of its own from the slot's pool. An overlay has sets from that pool too, but there is one only now and then.
TEST_F(VkFrameGeneration, DrawsEveryGeneratedPictureTurned)
{
	FakeVulkan::Gpu gpu = Plain();
	gpu.extensions.erase("VK_KHR_push_descriptor");
	ASSERT_NO_FATAL_FAILURE(OpenOnWindow(true, 2, gpu));
	state.surface_transform = VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR;
	g_gs_device->ResizeWindow(0, 0, 1.0f);

	GSTexture* no_circuits[3] = {};
	GSVector4 rects[3] = {};
	g_gs_device->Merge(no_circuits, rects, rects, nullptr, GSVector2i(512, 448), GSRegPMODE{}, GSRegEXTBUF{}, 0);
	ASSERT_TRUE(g_gs_device->GetCurrent());
	const auto present = [](bool overlay) {
		ImGui::NewFrame();
		if (overlay)
			ImGui::GetForegroundDrawList()->AddRectFilled(ImVec2(10.0f, 10.0f), ImVec2(90.0f, 90.0f), IM_COL32_WHITE);
		ASSERT_EQ(g_gs_device->BeginPresent(false), GSDevice::PresentResult::OK);
		g_gs_device->NotePresentHasNewFrame();
		g_gs_device->NotePresentGeometry(GSVector4i(0, 0, 512, 448), GSVector4(0.0f, 0.0f, 640.0f, 480.0f), true, true);
		state.draws.clear();
		state.indexed_draws.clear();
		g_gs_device->EndPresent();
	};
	ASSERT_NO_FATAL_FAILURE(present(false));
	// More presents than a pool has sets, for each of the slots, and then some with an overlay on both pictures.
	const size_t without_overlay = 256 * state.swap_chain_images.size() + 10;
	for (size_t i = 0; i < without_overlay + 10; i++)
	{
		const bool overlay = i >= without_overlay;
		ASSERT_NO_FATAL_FAILURE(present(overlay));
		ASSERT_EQ(state.draws.size(), 1u) << "present " << i;
		ASSERT_EQ(state.indexed_draws.size(), overlay ? 2u : 0u) << "present " << i;
	}
	EXPECT_EQ(state.freed_sets_bound, 0u);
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
// It is switched on and could run, and the game runs on another renderer. With no game, the settings screen says nothing
// about the renderer.
TEST_F(VkFrameGeneration, SaysThatItCannotRunOnAnotherRenderer)
{
	ASSERT_NO_FATAL_FAILURE(OpenOnWindow(true));
	const struct
	{
		RenderAPI running;
		GSLsfg::Unavailable reason;
		const char* text;
	} cases[] = {
		{RenderAPI::Vulkan, GSLsfg::Unavailable::Available, "LSFG: starting"},
		{RenderAPI::OpenGL, GSLsfg::Unavailable::NotVulkan, "LSFG: unavailable"},
		{RenderAPI::None, GSLsfg::Unavailable::Available, "LSFG: starting"},
	};
	for (const auto& [running, reason, text] : cases)
	{
		SCOPED_TRACE(static_cast<int>(running));
		GSSetCurrentRenderAPIForTest(running);
		EXPECT_EQ(GSLsfg::GetUnavailableReason(), reason);
		EXPECT_EQ(GSLsfg::GetStatusText(), text);
		EXPECT_EQ(GSLsfg::StatusIsProblem(), reason != GSLsfg::Unavailable::Available);
	}
}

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
	const auto gpu = [](bool supported) { GSLsfg::NoteRendererCapability(supported, {}); };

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

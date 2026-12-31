// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// What a window sees of GSDeviceVK's presents while frame generation makes some of the pictures. The Vulkan driver is
// the fake one, and the interpolator is a stand-in that makes as many pictures as it may and draws nothing.

#include "FrameGenerationTest.h"
#include "GS/PanelRecord.h"
#include "GS/PanelSync.h"
#include "PerformanceMetrics.h"
#include "VMManager.h"

#include "FrameGen.h"
#include "LosslessDll.h"

#include "common/HostSys.h"
#include "common/Timer.h"

#include <chrono>
#include <thread>

static u32 s_interpolators_made;
static u32 s_interpolator_stops; ///< times it was told that pictures will be missing
static u32 s_warmup_pictures;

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
	size_t FrameGen::WantedGenerations(size_t capacity)
	{
		s_interpolator_stops += capacity == 0;
		if (capacity && s_warmup_pictures)
		{
			s_warmup_pictures--;
			return 0;
		}
		return capacity;
	}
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

namespace
{
	/// A game that draws every second field: it draws into m_back while the window shows m_front, twice. The GPU finishes a
	/// submission when something waits for it, or when FinishGpu() says so.
	class VkHeldPresent : public VkFrameGeneration
	{
	protected:
		/// The first picture has been presented, and the GPU is at it.
		void OpenGame(bool generate = false, u32 multiplier = 2)
		{
			FakeVulkan::Gpu gpu = Plain();
			gpu.timestamps = true;
			ASSERT_NO_FATAL_FAILURE(OpenOnWindow(generate, multiplier, std::move(gpu)));
			for (GSTexture** const tex : {&m_front, &m_back})
				ASSERT_TRUE(*tex = g_gs_device->CreateRenderTarget(256, 256, GSTexture::Format::Color));
			state.gpu_finishes = false;
			Draw(m_front);
			Show(true);
			ASSERT_EQ(state.presents.size(), 1u);
			ASSERT_EQ(state.indexed_draws_submitted, 1u);
		}

		void TearDown() override
		{
			state.on_present = {};
			for (GSTexture* const tex : {m_front, m_back})
			{
				if (g_gs_device && tex)
					g_gs_device->Recycle(tex);
			}
			EXPECT_EQ(state.signalled_twice, 0u);
			EXPECT_EQ(state.begun_after_submit, 0u);
			VkFrameGeneration::TearDown();
		}

		static void FinishGpu() { state.unfinished.clear(); }

		/// One triangle of the game.
		static void Draw(GSTexture* target, GSTexture* source = nullptr)
		{
			GSVertex vertices[3] = {};
			const u16 indices[3] = {0, 1, 2};
			GSHWDrawConfig config = {};
			config.rt = target;
			config.tex = source;
			config.ps.tfx = source ? 1 : 4;
			config.verts = vertices;
			config.indices = indices;
			config.nverts = 3;
			config.nindices = 3;
			config.indices_per_prim = 3;
			config.topology = GSHWDrawConfig::Topology::Triangle;
			config.drawarea = GSVector4i(0, 0, 256, 256);
			config.scissor = config.drawarea;
			config.colormask.wrgba = 0xF;
			g_gs_device->RenderHW(config);
			g_gs_device->FlushDeferredDraws();
		}

		static void MergeField(GSTexture* front, bool presented = true)
		{
			GSTexture* shown[3] = {front, nullptr, nullptr};
			if (presented)
				g_gs_device->RecordPresentAhead(shown);
			GSVector4 source[2] = {GSVector4(0.0f, 0.0f, 1.0f, 1.0f), GSVector4::zero()};
			GSVector4 screen[3] = {GSVector4(0.0f, 0.0f, 256.0f, 256.0f), GSVector4::zero(), GSVector4::zero()};
			const GSDevice::MergeTopBand top_band[2] = {};
			GSRegPMODE pmode = {};
			pmode.EN1 = 1;
			g_gs_device->Merge(shown, source, screen, top_band, GSVector2i(256, 256), pmode, GSRegEXTBUF(), 0);
		}

		/// Shows m_front.
		void Show(bool new_picture)
		{
			MergeField(m_front);
			Present(new_picture);
		}

		/// The next picture, on m_front from here on.
		void ShowNext()
		{
			std::swap(m_front, m_back);
			Show(true);
		}

		/// For each present from here on: how many of the game's draws were submitted by then.
		std::vector<u32>& WatchPresents()
		{
			state.on_present = [this] { m_draws_at_present.push_back(state.indexed_draws_submitted); };
			return m_draws_at_present;
		}

		GSTexture* m_front = nullptr;
		GSTexture* m_back = nullptr;
		std::vector<u32> m_draws_at_present;
	};
} // namespace

// Android returns from a present when the GPU has finished the one before. Made at once, the second present of a picture
// would keep the GS thread from the next picture until the GPU has drawn this one.
TEST_F(VkHeldPresent, TheSecondFieldIsPresentedOnceTheGpuHasThePicture)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	const std::vector<u32>& presents = WatchPresents();
	const u32 submits = state.submits;
	Show(false);
	EXPECT_TRUE(g_gs_device->IsPresentHeld());
	Draw(m_back);
	EXPECT_EQ(state.submits, submits);
	EXPECT_TRUE(presents.empty());

	FinishGpu();
	std::this_thread::sleep_for(std::chrono::milliseconds(1));
	Draw(m_back);
	EXPECT_FALSE(g_gs_device->IsPresentHeld());
	EXPECT_EQ(presents, std::vector<u32>{1u}) << "not without the draws of the next picture";

	ShowNext();
	EXPECT_EQ(presents, (std::vector<u32>{1u, 3u}));
}

// The next picture is recorded before the GPU has finished this one: the field between goes first. The GPU never has more
// than this picture and the next, where its presents do not wait either.
TEST_F(VkHeldPresent, TheSecondFieldGoesBeforeTheNextPicture)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	const std::vector<u32>& presents = WatchPresents();
	std::vector<u32> expected;
	for (u32 i = 0; i < 20; i++)
	{
		Show(false);
		Draw(m_back);
		ASSERT_TRUE(g_gs_device->IsPresentHeld());
		ShowNext();
		if (i >= 8)
			EXPECT_EQ(state.unfinished.size(), 1u);
		expected.insert(expected.end(), {i + 1, i + 2});
		ASSERT_EQ(presents, expected);
	}
}

// The GS thread has no work.
TEST_F(VkHeldPresent, IsMadeWhenTheThreadLooks)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	Show(false);
	g_gs_device->PresentHeld(0);
	EXPECT_EQ(state.presents.size(), 1u);
	g_gs_device->PresentHeld(1);
	EXPECT_EQ(state.presents.size(), 2u);
	EXPECT_TRUE(state.unfinished.empty()) << "presented before the GPU had the picture before";
	g_gs_device->PresentHeld(1);
	EXPECT_EQ(state.presents.size(), 2u);
}

// Something waits for the GS thread to have no work left.
TEST_F(VkHeldPresent, IsMadeAtOnceWhenAskedFor)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	Show(false);
	g_gs_device->PresentHeld(GSDevice::FOREVER);
	EXPECT_EQ(state.presents.size(), 2u);
	EXPECT_EQ(state.unfinished.size(), 1u) << "Vulkan's present is what may wait";
}

// All of the next picture is drawn before the field between is shown. The GPU gets it when it has nothing else.
TEST_F(VkHeldPresent, TheDrawsBeforeTheFieldFollowIt)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	const std::vector<u32>& presents = WatchPresents();
	Draw(m_back);
	Show(false);
	EXPECT_EQ(state.indexed_draws_submitted, 1u);
	g_gs_device->PresentHeld(1);
	EXPECT_EQ(presents, std::vector<u32>{1u});
	EXPECT_EQ(state.indexed_draws_submitted, 2u);
	ShowNext();
	EXPECT_EQ(presents, (std::vector<u32>{1u, 2u}));
}

// A game that reads back submits its draws in parts. While the GPU is still at the picture before, that would only make the
// held present first, and wait in it.
TEST_F(VkHeldPresent, IsNotMadeForAReadbackGamesKick)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	GSDeviceVK::GetInstance()->ExecuteCommandBufferForReadback();
	Draw(m_front);
	Show(true);
	const size_t presents = state.presents.size();
	Show(false);
	const u32 submits = state.submits;
	for (u32 i = 0; i < 400; i++)
		Draw(m_back);
	EXPECT_EQ(state.submits, submits);
	EXPECT_EQ(state.presents.size(), presents);
}

// The window's text needs a letter it did not have, in the present after a held one.
TEST_F(VkHeldPresent, NewGlyphsAreWrittenOutsideThePresentsPass)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	u32 letter = 0;
	const auto show = [&] {
		MergeField(m_front);
		ImGui::NewFrame();
		ASSERT_EQ(g_gs_device->BeginPresent(false), GSDevice::PresentResult::OK);
		const char text[2] = {static_cast<char>('A' + letter++), 0};
		ImGui::GetForegroundDrawList()->AddText(ImVec2(0.0f, 0.0f), 0xFFFFFFFFu, text);
		g_gs_device->EndPresent();
	};
	show();
	const u32 copies = state.copies;
	show(); // into the same commands
	Draw(m_back);
	std::swap(m_front, m_back);
	show(); // and after them
	EXPECT_GT(state.copies, copies);
	EXPECT_EQ(state.copies_in_pass, 0u);
}

// A stream ring that grows while a field is recorded is bound anew for the draws that follow too.
TEST_F(VkHeldPresent, TheDrawsAfterItBindTheVerticesAgain)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	Draw(m_back);
	const std::map<VkCommandBuffer, u32> before = state.vertex_binds;
	Show(false);
	u32 bound_again = 0;
	for (const auto& [cmd, binds] : state.vertex_binds)
		bound_again += before.contains(cmd) && binds > before.at(cmd);
	// Its own commands may be new or used before; the pending ones were bound when they began.
	EXPECT_GE(bound_again, 1u);
	EXPECT_GE(state.vertex_binds[GSDeviceVK::GetInstance()->GetCurrentCommandBuffer()],
		before.at(GSDeviceVK::GetInstance()->GetCurrentCommandBuffer()) + 1);
}

// Valkyrie Profile 2 draws both fields of a picture into buffers of their own, and shows one of them twice.
TEST_F(VkHeldPresent, TheLastOfSeveralFieldsIsPresented)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	Draw(m_front);
	Draw(m_back);
	Show(true);
	const std::vector<u32>& presents = WatchPresents();
	const u32 acquires = state.acquires;
	for (u32 i = 0; i < 3; i++)
	{
		std::swap(m_front, m_back);
		Show(true);
		EXPECT_TRUE(g_gs_device->IsPresentHeld());
	}
	EXPECT_TRUE(presents.empty());
	EXPECT_EQ(state.acquires, acquires);
	g_gs_device->PresentHeld(GSDevice::FOREVER);
	EXPECT_EQ(presents, std::vector<u32>{3u});
}

TEST_F(VkHeldPresent, NothingIsHeldWhenTheGpuKeepsUp)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	FinishGpu();
	const u32 submits = state.submits;
	Show(false);
	EXPECT_FALSE(g_gs_device->IsPresentHeld());
	EXPECT_EQ(state.presents.size(), 2u);
	EXPECT_EQ(state.submits, submits + 1);
}

// The GPU has finished the picture by the time it is presented again, but not the draws pending then by the time theirs is.
// Those went with the second field once, and are kept from it after that.
TEST_F(VkHeldPresent, AFieldGoesWithoutTheDrawsTheGpuIsSlowWith)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	const std::vector<u32>& presents = WatchPresents();
	std::vector<u32> expected;
	for (u32 i = 0; i < 12; i++)
	{
		FinishGpu();
		Draw(m_back);
		Show(false);
		EXPECT_FALSE(g_gs_device->IsPresentHeld());
		const u32 drawn = i * 2 + 2;
		EXPECT_EQ(state.indexed_draws_submitted, drawn) << "the draws have to be with the GPU either way";
		Draw(m_back);
		ShowNext();
		expected.insert(expected.end(), {i == 0 ? drawn : drawn - 1, drawn + 1});
		ASSERT_EQ(presents, expected);
	}
}

// With a GPU that has them done in time, they stay in one submission.
TEST_F(VkHeldPresent, AFieldGoesWithTheDrawsTheGpuIsFastWith)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	for (u32 i = 0; i < 12; i++)
	{
		FinishGpu();
		Draw(m_back);
		const u32 submits = state.submits;
		Show(false);
		EXPECT_EQ(state.submits, submits + 1);
		FinishGpu();
		Draw(m_back);
		ShowNext();
		EXPECT_EQ(state.submits, submits + 2);
	}
}

// The picture on show must have what the game drew into it.
TEST_F(VkHeldPresent, ADrawIntoThePictureGoesFirst)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	const std::vector<u32>& presents = WatchPresents();
	Draw(m_front);
	Show(false);
	EXPECT_EQ(presents, std::vector<u32>{2u});
}

// The next picture samples the one on show: its layout is what those draws left.
TEST_F(VkHeldPresent, ADrawThatReadsThePictureGoesFirst)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	const std::vector<u32>& presents = WatchPresents();
	Draw(m_back, m_front);
	Show(false);
	EXPECT_EQ(presents, std::vector<u32>{2u});
}

// Drawn into again after a field that is held: that one goes first, then the draw.
TEST_F(VkHeldPresent, ADrawIntoTheHeldPictureGoesAfterIt)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	const std::vector<u32>& presents = WatchPresents();
	Show(false);
	Draw(m_front);
	Show(true);
	EXPECT_EQ(presents, (std::vector<u32>{1u, 2u}));
}

// A field that was merged and not presented left its picture in the target that the next is merged into.
// The software renderer's picture.
TEST_F(VkHeldPresent, AnUploadOfThePictureGoesFirst)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	const u32 submits = state.submits;
	const std::vector<u32> pixels(256 * 256);
	ASSERT_TRUE(m_front->Update(GSVector4i(0, 0, 256, 256), pixels.data(), 256 * sizeof(u32)));
	Show(true);
	EXPECT_FALSE(g_gs_device->IsPresentHeld());
	EXPECT_EQ(state.submits, submits + 1);
}

TEST_F(VkHeldPresent, AMergeThatWasNotPresentedGoesFirst)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	Draw(m_back);
	MergeField(m_front, false);
	EXPECT_EQ(g_gs_device->BeginPresent(true), GSDevice::PresentResult::FrameSkipped);
	const std::vector<u32>& presents = WatchPresents();
	Show(false);
	EXPECT_EQ(presents, std::vector<u32>{2u});
}

// A readback of the picture on show changes its layout.
TEST_F(VkHeldPresent, AReadbackOfThePictureGoesFirst)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	Draw(m_back);
	const std::unique_ptr<GSDownloadTexture> download =
		g_gs_device->CreateDownloadTexture(256, 256, GSTexture::Format::Color);
	ASSERT_TRUE(download);
	const GSVector4i all(0, 0, 256, 256);
	download->CopyFromTexture(all, m_front, all, 0);
	const std::vector<u32>& presents = WatchPresents();
	Show(false);
	EXPECT_EQ(presents, std::vector<u32>{2u});
}

// Something submits in the middle of the next picture, as a readback does.
TEST_F(VkHeldPresent, GoesBeforeASubmitOfThePendingDraws)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	const std::vector<u32>& presents = WatchPresents();
	Show(false);
	Draw(m_back);
	GSDeviceVK::GetInstance()->ExecuteCommandBuffer(false);
	EXPECT_EQ(presents, std::vector<u32>{1u});
	EXPECT_EQ(state.indexed_draws_submitted, 2u);
	EXPECT_FALSE(g_gs_device->IsPresentHeld());
}

// And in the middle of the field, with another one held before it or not.
TEST_F(VkHeldPresent, SurvivesASubmitBeforeItsPresent)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	for (const bool held : {false, true})
	{
		const size_t presents = state.presents.size();
		if (held)
			Show(false);
		Draw(m_back);
		MergeField(m_front);
		GSDeviceVK::GetInstance()->ExecuteCommandBuffer(false);
		Present(false);
		EXPECT_EQ(state.presents.size(), presents + 1) << held;
	}
	EXPECT_EQ(state.indexed_draws_submitted, 3u);
}

// Uploads for the next picture go on after the ones that went with the held present.
TEST_F(VkHeldPresent, UploadsGoOnAfterIt)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	const std::vector<u32> texels(64 * 64);
	const auto upload = [&texels] {
		GSTexture* const tex = g_gs_device->CreateTexture(64, 64, 1, GSTexture::Format::Color);
		ASSERT_TRUE(tex);
		EXPECT_TRUE(tex->Update(GSVector4i(0, 0, 64, 64), texels.data(), 64 * sizeof(u32)));
		g_gs_device->Recycle(tex);
	};
	for (u32 i = 0; i < 3; i++)
	{
		Show(false);
		upload();
		Draw(m_back);
		FinishGpu();
		g_gs_device->PresentHeld(1);
		ASSERT_FALSE(g_gs_device->IsPresentHeld());
		upload();
		Draw(m_back);
		ShowNext();
	}
	EXPECT_EQ(state.presents.size(), 7u);
}

// The window changes while its image waits for the present.
TEST_F(VkHeldPresent, GoesBeforeTheWindowChanges)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	Show(false);
	g_gs_device->ResizeWindow(800, 600, 1.0f);
	EXPECT_EQ(state.presents.size(), 2u);
	EXPECT_FALSE(g_gs_device->IsPresentHeld());
	Show(false);
	EXPECT_EQ(state.presents.size(), 3u);
}

// The held field runs outside the timestamps of the draws. Each timestamp of this GPU is a microsecond after the last.
TEST_F(VkHeldPresent, IsPartOfTheGpuTime)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	ASSERT_TRUE(g_gs_device->SetGPUTimingEnabled(true));
	for (u32 i = 0; i < 8; i++) // the command buffers that were open have no timestamps
		GSDeviceVK::GetInstance()->ExecuteCommandBuffer(true);
	Draw(m_front);
	Show(true);
	g_gs_device->GetAndResetAccumulatedGPUTime();
	Show(false);
	ASSERT_TRUE(g_gs_device->IsPresentHeld());
	GSDeviceVK::GetInstance()->ExecuteCommandBuffer(true);
	// The picture, 1. The field, written between the two of its command buffer, 1 and 3.
	EXPECT_NEAR(g_gs_device->GetAndResetAccumulatedGPUTime(), 0.005f, 0.0001f);
	EXPECT_EQ(state.unreset_timestamps, 0u);
}

// A field that is left out after its merge, as with the speed limiter off, by itself and after a held one.
TEST_F(VkHeldPresent, AFieldThatIsNotPresentedKeepsTheOrder)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	const std::vector<u32>& presents = WatchPresents();
	Draw(m_back);
	MergeField(m_front);
	EXPECT_EQ(g_gs_device->BeginPresent(true), GSDevice::PresentResult::FrameSkipped);
	EXPECT_FALSE(g_gs_device->IsPresentHeld());
	EXPECT_EQ(state.indexed_draws_submitted, 1u);
	Draw(m_back);
	ShowNext();
	EXPECT_EQ(presents, std::vector<u32>{3u});

	Show(false);
	MergeField(m_front);
	EXPECT_EQ(g_gs_device->BeginPresent(true), GSDevice::PresentResult::FrameSkipped);
	EXPECT_TRUE(g_gs_device->IsPresentHeld());
	Draw(m_back);
	ShowNext();
	EXPECT_EQ(presents, (std::vector<u32>{3u, 3u, 4u}));
}

// The field after a held one is left out before anything of it is recorded, as a duplicate is.
TEST_F(VkHeldPresent, ASkippedFieldLeavesItHeld)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	Show(false);
	const u32 submits = state.submits;
	MergeField(m_front, false);
	EXPECT_EQ(g_gs_device->BeginPresent(true), GSDevice::PresentResult::FrameSkipped);
	EXPECT_TRUE(g_gs_device->IsPresentHeld());
	EXPECT_EQ(state.submits, submits);
	EXPECT_EQ(state.presents.size(), 1u);
}

// Fields that are left out say nothing about how long the GPU takes for the draws pending then.
TEST_F(VkHeldPresent, SkippedFieldsDoNotMakeTheGpuLookSlow)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	FinishGpu();
	for (u32 i = 0; i < 8; i++)
	{
		Draw(m_back);
		GSTexture* const shown[3] = {m_front, nullptr, nullptr};
		g_gs_device->RecordPresentAhead(shown);
		EXPECT_EQ(g_gs_device->BeginPresent(true), GSDevice::PresentResult::FrameSkipped);
	}
	const u32 submits = state.submits;
	Show(false);
	EXPECT_EQ(state.submits, submits + 1);
}

// A target the pending draws used and the game has given up. The field runs before those draws.
TEST_F(VkHeldPresent, TakesNoTextureOfThePendingDrawsFromThePool)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	GSTexture* const scratch = g_gs_device->CreateRenderTarget(128, 128, GSTexture::Format::Color);
	Draw(scratch);
	g_gs_device->Recycle(scratch);
	MergeField(m_front);
	GSTexture* const during = g_gs_device->CreateRenderTarget(128, 128, GSTexture::Format::Color);
	EXPECT_NE(during, scratch);
	g_gs_device->Recycle(during);
	Present(false);
}

// A picture of two buffers, one for each field, is one picture. The GPU finishes it in time for the next one, so the GS
// thread never waits for it. Three presents of their own would use up the command buffers and wait there.
TEST_F(VkHeldPresent, APictureOfTwoBuffersCountsOnce)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	const GSDeviceVK* const dev = GSDeviceVK::GetInstance();
	for (u32 i = 0; i < 20; i++)
	{
		FinishGpu();
		Draw(m_front);
		Draw(m_back);
		const u64 picture = dev->GetCurrentFenceCounter();
		Show(true);
		for (u32 field = 0; field < 2; field++)
		{
			std::swap(m_front, m_back);
			Show(true);
			ASSERT_LT(dev->GetCompletedFenceCounter(), picture) << "picture " << i << ", field " << field;
		}
	}
}

// With the GPU behind, a present of a new picture waits for the one before, as it does for a game of one buffer a picture.
TEST_F(VkHeldPresent, APictureOfTwoBuffersIsWaitedForWhenTheGpuIsBehind)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	const GSDeviceVK* const dev = GSDeviceVK::GetInstance();
	u64 before = 0;
	for (u32 i = 0; i < 20; i++)
	{
		Draw(m_front);
		Draw(m_back);
		const u64 picture = dev->GetCurrentFenceCounter();
		Show(true);
		if (i >= 8)
			EXPECT_GE(dev->GetCompletedFenceCounter(), before);
		std::swap(m_front, m_back);
		Show(true);
		EXPECT_LT(dev->GetCompletedFenceCounter(), picture);
		before = picture;
	}
}

namespace
{
	/// The same game, with frame generation. The GPU has not finished the first picture and its generated ones.
	class VkHeldPicture : public VkHeldPresent, public ::testing::WithParamInterface<u32>
	{
	protected:
		void OpenGame()
		{
			s_interpolator_stops = 0;
			ASSERT_NO_FATAL_FAILURE(VkHeldPresent::OpenGame(true, GetParam()));
			ASSERT_TRUE(GSLsfg::IsGenerating());
		}

		/// The next picture, and the pictures that the window got meanwhile.
		size_t Next(bool gpu_keeps_up)
		{
			const size_t before = state.presents.size();
			Draw(m_back);
			if (gpu_keeps_up)
				FinishGpu();
			ShowNext();
			return state.presents.size() - before;
		}

		static bool Look()
		{
			g_gs_device->PresentHeld(1);
			return g_gs_device->IsPresentHeld();
		}
	};
	INSTANTIATE_TEST_SUITE_P(, VkHeldPicture, ::testing::Values(2u, 3u, 4u),
		[](const auto& info) { return "x" + std::to_string(info.param); });
} // namespace

// All pictures of a present are finished together, and Android returns from a present when the one before is finished. So
// the ones after the first would keep the GS thread from the next picture.
TEST_P(VkHeldPicture, IsPresentedOnceTheGpuHasIt)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	EXPECT_EQ(state.presents.size(), 1u);
	EXPECT_TRUE(g_gs_device->IsPresentHeld());
	Draw(m_back);
	EXPECT_EQ(state.presents.size(), 1u);

	FinishGpu();
	std::this_thread::sleep_for(std::chrono::milliseconds(1));
	Draw(m_back);
	EXPECT_FALSE(g_gs_device->IsPresentHeld());
	ASSERT_EQ(state.presents.size(), GetParam());
	EXPECT_EQ(state.held_images.size(), 1u) << "the next image was not acquired after the present";
	EXPECT_EQ(Next(true), 1u);
	for (int i = 0; i < 12; i++)
		EXPECT_EQ(Next(true), GetParam()) << "the rest of the picture before, and the first of this one";
}

TEST_P(VkHeldPicture, IsPresentedWhenTheThreadLooks)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	EXPECT_FALSE(Look());
	EXPECT_EQ(state.presents.size(), GetParam());
	EXPECT_TRUE(state.unfinished.empty()) << "presented before the GPU had it";
}

// The window learns that a picture is finished from a submission that the present makes. After others it would have to
// wait for those too.
TEST_P(VkHeldPicture, GoesBeforeASubmit)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	const std::vector<u32>& presents = WatchPresents();
	Draw(m_back);
	GSDeviceVK::GetInstance()->ExecuteCommandBuffer(false);
	EXPECT_EQ(presents, std::vector<u32>(GetParam() - 1, 1u));
	EXPECT_EQ(state.indexed_draws_submitted, 2u);
	EXPECT_FALSE(g_gs_device->IsPresentHeld());
}

TEST_P(VkHeldPicture, GoesBeforeTheNextPicture)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	const std::vector<u32>& presents = WatchPresents();
	EXPECT_EQ(Next(false), GetParam());
	std::vector<u32> expected(GetParam() - 1, 1u);
	expected.push_back(2u);
	EXPECT_EQ(presents, expected) << "not after the next picture's draws";
	EXPECT_TRUE(g_gs_device->IsPresentHeld());
}

// The second field of the picture. There is nothing to generate between a picture and itself, and where the picture still
// waits for the GPU, the field is shown in its place.
TEST_P(VkHeldPicture, ASecondFieldTakesItsPlace)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	const u32 image = *state.held_images.begin();
	ASSERT_EQ(state.held_images.size(), GetParam() - 1);
	for (int fields = 0; fields < 2; fields++)
	{
		Show(false);
		EXPECT_TRUE(g_gs_device->IsPresentHeld());
		EXPECT_EQ(state.presents.size(), 1u);
	}
	Draw(m_back);
	EXPECT_FALSE(Look());
	ASSERT_EQ(state.presents.size(), GetParam());
	if (GetParam() == 2)
		EXPECT_EQ(state.presents.back().image, image);
	EXPECT_EQ(state.held_images.size(), 1u);
	EXPECT_EQ(Next(true), 1u);
	for (int i = 0; i < 12; i++)
		EXPECT_EQ(Next(true), GetParam());
	EXPECT_EQ(s_interpolator_stops, 0u);
}

TEST_P(VkHeldPicture, ASecondFieldIsPresentedAloneWhenTheGpuKeepsUp)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	for (int i = 0; i < 12; i++)
	{
		FinishGpu();
		const size_t before = state.presents.size();
		Show(false);
		FinishGpu();
		EXPECT_EQ(state.presents.size() - before, GetParam()) << "the rest of the picture, and the field";
		EXPECT_FALSE(g_gs_device->IsPresentHeld());
		EXPECT_EQ(Next(true), 1u);
	}
}

// The commands are submitted while the field is merged. What is left of it is presented in the picture's place.
TEST_P(VkHeldPicture, ASubmitInTheMiddleOfTheSecondField)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	MergeField(m_front);
	GSDeviceVK::GetInstance()->ExecuteCommandBuffer(false);
	EXPECT_TRUE(g_gs_device->IsPresentHeld());
	ASSERT_NO_FATAL_FAILURE(Present(false));
	EXPECT_EQ(state.presents.size(), GetParam() + 1);
	EXPECT_EQ(state.held_images.size(), 1u);
	EXPECT_EQ(Next(true), 1u);
}

// A generated picture must not make the game's own ones late.
TEST_P(VkHeldPicture, NoneIsGeneratedForAWhileWhenTheGpuIsBehind)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	const auto rest = [this] {
		Next(true);
		// Two that are late are not enough.
		Next(false);
		Next(false);
		EXPECT_TRUE(GSLsfg::IsGenerating());
		Next(false);
		EXPECT_FALSE(GSLsfg::IsGenerating());
		u32 pictures = 0;
		while (!GSLsfg::IsGenerating() && pictures < 1000)
		{
			EXPECT_EQ(Next(true), 1u);
			pictures++;
		}
		return pictures;
	};
	for (const u32 pictures : {30u, 60u, 120u, 240u, 480u, 960u, 960u})
		EXPECT_EQ(rest(), pictures);
	EXPECT_EQ(s_interpolator_stops, 7u);
	for (int i = 0; i < 240; i++)
		Next(true);
	EXPECT_EQ(rest(), 30u);
}

TEST_P(VkHeldPicture, AChangedTargetRetriesDuringARest)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	for (const u16 target : {60, 0})
	{
		for (int i = 0; i < 3; i++)
			Next(false);
		ASSERT_FALSE(GSLsfg::IsGenerating());
		Next(true);
		EXPECT_FALSE(GSLsfg::IsGenerating());
		GSConfig.LsfgTargetRate = target;
		Next(true);
		EXPECT_TRUE(GSLsfg::IsGenerating());
	}
}

// A shader chain, or anything else that submits the picture's draws before its present, makes the held present wait there.
TEST_P(VkHeldPicture, ThePictureIsLateWhenItsDrawsAreSubmittedBeforeItsPresent)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	for (int i = 0; i < 3; i++)
	{
		EXPECT_TRUE(GSLsfg::IsGenerating());
		Draw(m_back);
		std::swap(m_front, m_back);
		MergeField(m_front);
		GSDeviceVK::GetInstance()->ExecuteCommandBuffer(false);
		ASSERT_NO_FATAL_FAILURE(Present());
	}
	EXPECT_FALSE(GSLsfg::IsGenerating());
}

// A game that reads back in the middle of every picture waits there for the generated ones too. That is no harm while it runs
// at full speed.
TEST_P(VkHeldPicture, AWaitInTheMiddleOfAPictureCountsBelowFullSpeed)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f);
	const auto pictures = [this](double speed) {
		PerformanceMetrics::Clear();
		const Common::Timer::Value start = Common::Timer::GetCurrentValue();
		const u64 start_ticks = GetCPUTicks();
		for (int field = 0; field < 120; field++)
		{
			const double seconds = field / (VMManager::GetFrameRate() * speed);
			PerformanceMetrics::OnFieldPassed(start_ticks + static_cast<u64>(seconds * static_cast<double>(GetTickFrequency())));
			PerformanceMetrics::Update(false, false, start + Common::Timer::ConvertSecondsToValue(seconds));
		}
		EXPECT_NEAR(PerformanceMetrics::GetSpeed(), speed * 100.0, 1.0);
		for (int i = 0; i < 12; i++)
		{
			Draw(m_back);
			GSDeviceVK::GetInstance()->ExecuteCommandBuffer(false);
			FinishGpu();
			ShowNext();
		}
	};
	pictures(1.0);
	EXPECT_TRUE(GSLsfg::IsGenerating());
	pictures(0.9);
	EXPECT_FALSE(GSLsfg::IsGenerating());
	VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 0.0f);
	PerformanceMetrics::Clear();
}

// The GPU has the time of all of a picture's fields, whether they can be recorded on their own or not.
TEST_P(VkHeldPicture, ASecondFieldDoesNotSayThatTheGpuIsBehind)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	for (int i = 0; i < 12; i++)
	{
		// The next picture's draws read the one on the screen.
		Draw(m_back, m_front);
		Show(false);
		FinishGpu();
		ShowNext();
	}
	EXPECT_TRUE(GSLsfg::IsGenerating());
}

// The software renderer's pictures.
TEST_P(VkHeldPicture, GeneratesForUploadedPictures)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	const std::vector<u32> pixels(256 * 256);
	for (int i = 0; i < 12; i++)
	{
		FinishGpu();
		const size_t before = state.presents.size();
		ASSERT_TRUE(m_front->Update(GSVector4i(0, 0, 256, 256), pixels.data(), 256 * sizeof(u32)));
		Show(true);
		EXPECT_EQ(state.presents.size() - before, GetParam());
	}
}

// Then a second field is held as it is without frame generation.
TEST_P(VkHeldPicture, ASecondFieldIsHeldWhileNoneIsGenerated)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	for (int i = 0; i < 3; i++)
		Next(false);
	ASSERT_FALSE(GSLsfg::IsGenerating());
	const size_t before = state.presents.size();
	Show(false);
	EXPECT_TRUE(g_gs_device->IsPresentHeld());
	EXPECT_EQ(state.presents.size(), before);
	EXPECT_FALSE(Look());
	EXPECT_EQ(state.presents.size(), before + 1);
}

// The window has all of its images back when it changes, and frame generation goes on.
TEST_P(VkHeldPicture, GoesBeforeTheWindowChanges)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	for (const bool field : {false, true})
	{
		const size_t before = state.presents.size();
		if (field)
			Show(false);
		ASSERT_TRUE(g_gs_device->IsPresentHeld());
		g_gs_device->ResizeWindow(320, 240, 1.0f);
		EXPECT_FALSE(g_gs_device->IsPresentHeld());
		EXPECT_EQ(state.presents.size(), before + GetParam() - 1);
		Draw(m_back);
		ShowNext();
		EXPECT_TRUE(g_gs_device->IsPresentHeld());
	}
}

TEST_P(VkHeldPicture, GoesBeforeFrameGenerationIsSwitchedOff)
{
	ASSERT_NO_FATAL_FAILURE(OpenGame());
	Show(false);
	GSConfig.LsfgEnabled = false;
	Show(false);
	EXPECT_EQ(state.presents.size(), 1u);
	EXPECT_EQ(Next(false), GetParam()) << "the rest of the picture, and the next one";
	EXPECT_FALSE(GSLsfg::IsActive());
	EXPECT_EQ(state.held_images.size(), 1u);
}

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
		g_gs_device->NotePresentHasNewPicture();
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

namespace GSLsfg
{
	u64 test_time_ns;
}

namespace
{
	// Time moves only at a submit or a simulated wait. A failed fence poll and the
	// next submit can be separated by a blocking present or image acquisition.
	class VkTimedPicture : public VkHeldPicture
	{
	protected:
		void SetUp() override
		{
			VkHeldPicture::SetUp();
			GSLsfg::test_time_ns = 1'000'000'000;
			ASSERT_NO_FATAL_FAILURE(OpenGame());
			const_cast<GSDeviceVK::OptionalExtensions&>(GSDeviceVK::GetInstance()->GetOptionalExtensions()).vk_google_display_timing = true;
		}

		void TearDown() override
		{
			state.on_present = {};
			GSLsfg::test_time_ns = 0;
			s_warmup_pictures = 0;
			GSConfig.LsfgTargetRate = 0;
			VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 0.0f);
			PerformanceMetrics::Clear();
			VkHeldPicture::TearDown();
		}

		void RunAtFullSpeed()
		{
			VMManager::Internal::SetLimiterForTests(LimiterModeType::Nominal, 1.0f);
			PerformanceMetrics::Clear();
			const auto start = Common::Timer::GetCurrentValue();
			const u64 ticks = GetCPUTicks();
			for (int i = 0; i < 120; i++)
			{
				const double t = i / static_cast<double>(VMManager::GetFrameRate());
				PerformanceMetrics::OnFieldPassed(ticks + static_cast<u64>(t * GetTickFrequency()));
				PerformanceMetrics::Update(i % 2 == 0, false, start + Common::Timer::ConvertSecondsToValue(t));
			}
			ASSERT_NEAR(PerformanceMetrics::GetSpeed(), 100.0, 1.0);
		}
	};
	INSTANTIATE_TEST_SUITE_P(, VkTimedPicture, ::testing::Values(2u, 3u, 4u),
		[](const auto& info) { return "x" + std::to_string(info.param); });
} // namespace

TEST_P(VkTimedPicture, ChecksTheAgeWhenItPollsTheFence)
{
	RunAtFullSpeed();
	for (int i = 0; i < 4; i++)
	{
		GSLsfg::test_time_ns += 40'000'000;
		Next(true);
	}
	for (int i = 0; i < 8; i++)
	{
		GSLsfg::test_time_ns += 30'000'000;
		bool waited = false;
		state.on_present = [&] {
			if (!std::exchange(waited, true))
				GSLsfg::test_time_ns += 10'000'000;
		};
		Next(false);
		state.on_present = {};
		ASSERT_TRUE(GSLsfg::IsGenerating());
	}
	for (int i = 0; i < 3; i++)
	{
		GSLsfg::test_time_ns += 40'000'000;
		Next(false);
	}
	EXPECT_FALSE(GSLsfg::IsGenerating());
}

TEST_P(VkTimedPicture, KeepsTheGridAcrossATransientRefreshReadFailure)
{
	for (int i = 0; i < 30; i++)
	{
		GSLsfg::test_time_ns += 40'000'000;
		if (i == 25)
			state.refresh_ns = 0;
		Next(true);
		if (i > 0)
			EXPECT_TRUE(state.presents.back().time);
	}
	EXPECT_EQ(state.refresh_reads, 2u);
}

TEST_P(VkTimedPicture, LeavesRoomForTheNextPictureAndKeepsTimesInOrder)
{
	// The chain has exactly enough images for one group. At a lower display
	// rate a long lead would hold the previous group into the next one.
	for (int i = 0; i < 10; i++)
	{
		GSLsfg::test_time_ns += i == 5 ? 5'000'000 : 20'000'000 * GetParam();
		Next(true);
		const auto& time = state.presents.back().time;
		if (i == 0)
			continue;
		ASSERT_TRUE(time);
		if (i > 1)
		{
			const auto& real = state.presents[state.presents.size() - 2].time;
			ASSERT_TRUE(real);
			EXPECT_GT(time->desiredPresentTime, real->desiredPresentTime);
		}
		if (i < 5)
			EXPECT_LE(time->desiredPresentTime - GSLsfg::test_time_ns, 40'000'000 + state.refresh_ns);
	}
}

TEST_P(VkTimedPicture, AnEarlyPollDoesNotHideALaterMiss)
{
	RunAtFullSpeed();
	for (int i = 0; i < 4; i++)
	{
		GSLsfg::test_time_ns += 40'000'000;
		Next(true);
	}
	for (int i = 0; i < 3; i++)
	{
		GSLsfg::test_time_ns += 20'000'000;
		GSLsfg::NoteGpuBehind();
		GSLsfg::test_time_ns += 20'000'000;
		GSLsfg::NoteGpuBehind();
		Next(true);
	}
	EXPECT_FALSE(GSLsfg::IsGenerating());
}

TEST_P(VkTimedPicture, PicksUpARefreshChangeAfterAnEarlyDisplayNotification)
{
	state.refresh_ns = 10'000'000;
	PanelSync::display_changes.fetch_add(1, std::memory_order_relaxed);
	for (int i = 0; i < 16; i++)
	{
		GSLsfg::test_time_ns += 84'000'000;
		Next(true);
		if (i == 1)
			state.refresh_ns /= 2;
	}
	ASSERT_TRUE(state.presents.back().time);
	EXPECT_EQ(state.presents.back().time->desiredPresentTime, GSLsfg::test_time_ns + 3 * state.refresh_ns);
	EXPECT_EQ(state.refresh_reads, 2u);
}

TEST_P(VkTimedPicture, ReadsTheRefreshPeriodAgainWhenTheScreensRateChanges)
{
	// A long enough interval for the full three refreshes of initial lead.
	state.refresh_ns = 10'000'000;
	for (int i = 0; i < 2; i++)
	{
		for (int j = 0; j < 2; j++)
		{
			GSLsfg::test_time_ns += 22'000'000 * GetParam();
			Next(true);
		}
		ASSERT_TRUE(state.presents.back().time);
		EXPECT_EQ(state.presents.back().time->desiredPresentTime, GSLsfg::test_time_ns + 3 * state.refresh_ns);
		EXPECT_EQ(state.refresh_reads, i + 1u);
		state.refresh_ns /= 2;
		PanelSync::display_changes.fetch_add(1, std::memory_order_relaxed);
	}
}

TEST_P(VkTimedPicture, LeavesTimeForScanoutWhenTheCompositorReportsLatePictures)
{
	const auto get_past = vkGetPastPresentationTimingGOOGLE;
	vkGetPastPresentationTimingGOOGLE = [](VkDevice, VkSwapchainKHR, u32* count, VkPastPresentationTimingGOOGLE* past) {
		for (u32 i = 0; i < *count; i++)
			past[i] = {i, 1, 2 * state.refresh_ns, 0, 0};
		return VK_SUCCESS;
	};
	// Repeated windows of late reports must not grow the queue without bound.
	for (int i = 0; i < 50; i++)
	{
		GSLsfg::test_time_ns += 20'000'000 * GetParam();
		Next(true);
	}
	vkGetPastPresentationTimingGOOGLE = get_past;
	ASSERT_TRUE(state.presents.back().time);
	const u64 lead = state.presents.back().time->desiredPresentTime - GSLsfg::test_time_ns;
	EXPECT_GT(lead, 2 * state.refresh_ns);
	EXPECT_LE(lead, 40'000'000 + state.refresh_ns);
}

TEST_P(VkTimedPicture, SkipsGenerationWhileGamePicturesFillTheDisplay)
{
	for (int i = 0; i < 8; i++)
	{
		GSLsfg::test_time_ns += 16'666'667;
		const size_t presented = Next(true);
		if (i > 3)
		{
			EXPECT_EQ(presented, 1u);
			EXPECT_FALSE(GSLsfg::IsPresentHeld());
			const auto& time = state.presents.back().time;
			ASSERT_TRUE(time);
			EXPECT_LE(time->desiredPresentTime - GSLsfg::test_time_ns, 2 * state.refresh_ns);
		}
	}
	state.refresh_ns = 4'000'000;
	PanelSync::display_changes.fetch_add(1, std::memory_order_relaxed);
	for (int i = 0; i < 4; i++)
	{
		GSLsfg::test_time_ns += 16'666'667;
		Next(true);
	}
	EXPECT_TRUE(GSLsfg::IsPresentHeld());
	EXPECT_TRUE(state.presents.back().time);
}

TEST_P(VkTimedPicture, MeasuresTheGameDuringARestBeforeRetrying)
{
	RunAtFullSpeed();
	GSConfig.LsfgTargetRate = 60;
	const auto now = Common::Timer::GetCurrentValue() + Common::Timer::ConvertSecondsToValue(2.0);
	const auto picture = [this, now](int fields, bool ready = true) {
		for (int i = 0; i < fields; i++)
			PerformanceMetrics::Update(i == 0, false, now);
		GSLsfg::test_time_ns += fields * 16'666'667;
		Next(ready);
	};
	for (int i = 0; i < 5; i++)
		picture(2);
	for (int i = 0; i < 3; i++)
		picture(2, false);
	ASSERT_FALSE(GSLsfg::IsGenerating());
	for (int i = 0; i < 30; i++)
		picture(2);
	ASSERT_TRUE(GSLsfg::IsGenerating());
	// The adaptive pacer can spend the whole retry warming up. Start
	// judging the cost when the first interpolated picture goes out.
	s_warmup_pictures = 35;
	for (int i = 0; i < 36; i++)
		picture(2);
	ASSERT_TRUE(GSLsfg::IsPresentHeld());
	// At the slower rate the GPU finishes before each poll, but the game
	// now needs an extra field for three of every six pictures.
	for (int i = 0; i < 6; i++)
		picture(2 + i % 2);
	ASSERT_FALSE(GSLsfg::IsGenerating());
	// Switching targets interrupts this rest. Retry immediately and use
	// the pictures already measured to check the new target.
	for (int i = 0; i < 15; i++)
		picture(2);
	GSConfig.LsfgTargetRate = 0;
	picture(2);
	ASSERT_TRUE(GSLsfg::IsGenerating());
	for (int i = 0; i < 6; i++)
		picture(2 + i % 2);
	ASSERT_FALSE(GSLsfg::IsGenerating());
	// A real change of game rate persists without generation.
	for (int i = 0; i < 30; i++)
		picture(3);
	ASSERT_TRUE(GSLsfg::IsGenerating());
	for (int i = 0; i < 12; i++)
		picture(3);
	EXPECT_TRUE(GSLsfg::IsGenerating());
}

TEST_P(VkTimedPicture, AWaitThatCostsGamePicturesCountsEvenAtFullSpeed)
{
	state.refresh_ns = 4'000'000;
	RunAtFullSpeed();
	const auto now = Common::Timer::GetCurrentValue() + Common::Timer::ConvertSecondsToValue(2.0);
	const auto picture = [this, now](int fields, bool wait) {
		for (int i = 0; i < fields; i++)
			PerformanceMetrics::Update(i == 0, false, now);
		GSLsfg::test_time_ns += fields * 16'666'667;
		Draw(m_back);
		if (wait)
			GSDeviceVK::GetInstance()->ExecuteCommandBuffer(false);
		FinishGpu();
		ShowNext();
	};
	for (int i = 0; i < 6; i++)
		picture(1, false);
	for (int i = 0; i < 3; i++)
		picture(2, true);
	ASSERT_NEAR(PerformanceMetrics::GetSpeed(), 100.0, 1.0);
	EXPECT_FALSE(GSLsfg::IsGenerating());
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

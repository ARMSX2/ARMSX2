// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Late reads (GSHardwareDownloadMode::Asynchronous): the EE takes what it reads from a copy of GS memory, and the
// GPU's download of the same pixels goes into that copy some fields later. Several downloads are under way at a time.
// A download is thrown away when the game has written to its pages since it was queued. These tests pin that a
// download which goes into the copy does not count as such a write for the ones queued after it, and that a write of
// the game does.

#include "gs_hw_draw_harness.h"

#include "GS/GSLocalMemory.h"
#include "GS/GSPerfMon.h"
#include "GS/Renderers/HW/GSTextureCache.h"

using namespace GSHWDrawHarness;

namespace
{
	constexpr int FIELDS_BEHIND = 2; // how many fields after its copy the GPU has finished a download

	// Its pixels are the number of the field in which it was made.
	class NumberedDownload final : public GSDownloadTexture
	{
	public:
		NumberedDownload(u32 width, u32 height, GSTexture::Format format)
			: GSDownloadTexture(width, height, format)
			, m_pixels(static_cast<size_t>(width) * height)
		{
		}

		void DoCopyFromTexture(const GSVector4i& drc, GSTexture* stex, const GSVector4i& src, u32 src_level, bool use_transfer_pitch) override
		{
			m_current_pitch = GetTransferPitch(use_transfer_pitch ? static_cast<u32>(drc.width()) : m_width, 1);
			m_field = g_perfmon.GetFrame();
			std::fill(m_pixels.begin(), m_pixels.end(), static_cast<u32>(m_field));
			m_needs_flush = true;
		}
		bool Map(const GSVector4i& read_rc) override
		{
			m_map_pointer = reinterpret_cast<const u8*>(m_pixels.data());
			return true;
		}
		void Unmap() override { m_map_pointer = nullptr; }
		void Flush() override { m_needs_flush = false; }
		bool Poll() override { return g_perfmon.GetFrame() >= m_field + FIELDS_BEHIND; }
#ifdef PCSX2_DEVBUILD
		void SetDebugName(std::string_view name) override {}
#endif

	private:
		std::vector<u32> m_pixels;
		int m_field = 0;
	};

	class NumberedDownloadDevice final : public CaptureDevice
	{
	public:
		std::unique_ptr<GSDownloadTexture> CreateDownloadTexture(u32 width, u32 height, GSTexture::Format format) override
		{
			return std::make_unique<NumberedDownload>(width, height, format);
		}
	};

	class LateRead : public Fixture
	{
	protected:
		static constexpr u32 kBP = 0x1180;
		static constexpr u32 kBW = 10;

		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<NumberedDownloadDevice>(); }

		void SetUp() override
		{
			Fixture::SetUp();
			GSConfig.UpscaleMultiplier = 1.0f;
			GSConfig.HWDownloadMode = GSHardwareDownloadMode::Asynchronous;
			BringUp();
			ASSERT_TRUE(m_gs->IsAsyncReadbackReady());
		}

		// A field in which the game draws the whole frame and then reads the given rectangles.
		void Field(std::initializer_list<GSVector4i> reads)
		{
			Packet p;
			Environment(p, kBP / 32, PSMCT32);
			p.Vertex(0, 0, 0, 0, 0);
			p.Vertex(640 << 4, 448 << 4, 0, 0, 0);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			p.Send(*m_gs, prim);
			for (const GSVector4i& r : reads)
				g_texture_cache->InvalidateLocalMem(m_gs->m_mem.GetOffset(kBP, kBW, PSMCT32), r);
		}

		void EndField()
		{
			g_perfmon.EndFrame(false);
			g_texture_cache->ProcessPendingDownloads();
		}

		/// The field that the pixel comes from which the EE would read now.
		int SeenFrom(int x, int y) { return static_cast<int>(m_gs->GetAsyncReadbackMemory().ReadPixel32(x, y, kBP, kBW)); }
	};

	TEST_F(LateRead, EveryFieldSeesTheNewestFinishedDownload)
	{
		for (int i = 0; i < 12; i++)
		{
			const int field = g_perfmon.GetFrame();
			Field({GSVector4i(16, 16, 32, 32)});
			EndField();
			if (i >= FIELDS_BEHIND)
				EXPECT_EQ(SeenFrom(20, 20), field + 1 - FIELDS_BEHIND) << "field " << i;
		}
	}

	TEST_F(LateRead, TheSecondReadOfAFieldIsNotLostToTheFirst)
	{
		for (int i = 0; i < 12; i++)
		{
			const int field = g_perfmon.GetFrame();
			Field({GSVector4i(16, 16, 32, 32), GSVector4i(400, 300, 416, 316)});
			EndField();
			if (i >= FIELDS_BEHIND)
			{
				EXPECT_EQ(SeenFrom(20, 20), field + 1 - FIELDS_BEHIND) << "field " << i;
				EXPECT_EQ(SeenFrom(404, 304), field + 1 - FIELDS_BEHIND) << "field " << i;
			}
		}
	}

	TEST_F(LateRead, AWriteOfTheGameIsNotReplacedByAnOlderDownload)
	{
		constexpr u32 WRITTEN = 0x00123456;
		GIFRegTEX0 frame = {};
		frame.TBP0 = kBP;
		frame.TBW = kBW;
		frame.PSM = PSMCT32;

		Field({GSVector4i(16, 16, 32, 32)});
		m_gs->GetAsyncReadbackMemory().WritePixel32(20, 20, WRITTEN, kBP, kBW);
		m_gs->MarkAsyncReadbackPagesWrittenLocked(frame, GSVector4i(16, 16, 32, 32));
		for (int i = 0; i < FIELDS_BEHIND + 2; i++)
			EndField();
		EXPECT_EQ(SeenFrom(20, 20), static_cast<int>(WRITTEN));

		// A download queued after the write is newer.
		const int field = g_perfmon.GetFrame();
		Field({GSVector4i(16, 16, 32, 32)});
		for (int i = 0; i < FIELDS_BEHIND; i++)
			EndField();
		EXPECT_EQ(SeenFrom(20, 20), field);
	}
} // namespace

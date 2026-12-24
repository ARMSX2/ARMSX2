// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Pins what GSTextureCache::Target::Update uploads when the EE has written into a render target's
// memory: for every dirty rectangle the texels reaching the update texture are that rectangle's
// local memory, unswizzled to RGBA8, and the target's alpha range follows the alpha bytes of the
// rectangles that were read.
//
// The test does not care how the texels get there (its textures take a mapping or an Update() call);
// it checks the texels the update texture holds when it is copied into the target. A rectangle the
// dirty list names must arrive complete and at the right place, a rectangle that is not block aligned
// must still read its whole blocks for the alpha range, and a colour format that has no alpha must not
// be scanned for it.

#include "gs_hw_draw_harness.h"

#include "GS/Renderers/HW/GSTextureCache.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>
#include <vector>

using namespace GSHWDrawHarness;

namespace
{
	constexpr u32 kFrameBP = 0;
	constexpr int kFrameW = 640;
	constexpr int kFrameH = 448;

	struct Staging
	{
		std::vector<GSVector4i> writes;
		size_t fail_at = 0;
		bool fail_all = false;
	};

	/// A texture in RAM that keeps what is uploaded into it, through Update() or through a mapping.
	/// Rows are padded the way a device pads its upload pitch, so a caller that assumes the pitch
	/// is width * 4 lands in the wrong place. Contents start as 0xCD so a texel nobody wrote reads
	/// as a mismatch.
	class RecordingTexture final : public GSTexture
	{
	public:
		RecordingTexture(Usage usage, int width, int height, int levels, Format format, Staging& staging)
			: m_staging(staging)
		{
			m_usage = usage;
			m_size = GSVector2i(width, height);
			m_mipmap_levels = levels;
			m_format = format;
			// Only Color is read back; the other formats get the widest texel so a write cannot overrun.
			m_texel_size = (format == Format::Color) ? 4 : 8;
			m_stride = ((static_cast<size_t>(width) * m_texel_size + 31) & ~static_cast<size_t>(31)) + 32;
			m_bytes.assign(m_stride * static_cast<size_t>(height), 0xCD);
		}

		static bool Is(const GSTexture* tex) { return tex->GetNativeHandle() == &s_tag; }

		u32 Texel(int x, int y) const
		{
			u32 v;
			std::memcpy(&v, &m_bytes[static_cast<size_t>(y) * m_stride + static_cast<size_t>(x) * 4], sizeof(v));
			return v;
		}

		void* GetNativeHandle() const override { return &s_tag; }
		void Unmap() override {}
		void GenerateMipmap() override {}
#ifdef PCSX2_DEVBUILD
		void SetDebugName(std::string_view) override {}
#endif

	protected:
		bool DoUpdate(const GSVector4i& r, const void* data, int pitch, int layer) override
		{
			if (GetUsage() == GSTexture::Texture)
			{
				if (!r.rintersect(GetRect()).eq(r) || pitch < r.width() * 4 || static_cast<size_t>(pitch) * r.height() > 9 * 1024 * 1024)
				{
					ADD_FAILURE() << "Invalid target staging upload";
					return false;
				}
				m_staging.writes.push_back(r);
				if (m_staging.fail_all || m_staging.writes.size() == m_staging.fail_at)
					return false;
			}

			for (int y = 0; y < r.height(); y++)
			{
				std::memcpy(&m_bytes[static_cast<size_t>(r.top + y) * m_stride + static_cast<size_t>(r.left) * m_texel_size],
					static_cast<const u8*>(data) + static_cast<size_t>(y) * static_cast<size_t>(pitch),
					static_cast<size_t>(r.width()) * m_texel_size);
			}
			// No staging write may touch the row padding, even on a clipped edge.
			if (GetUsage() == GSTexture::Texture)
			{
				for (int y = r.top; y < r.bottom; y++)
				{
					const u8* row = m_bytes.data() + static_cast<size_t>(y) * m_stride;
					EXPECT_TRUE(std::all_of(row + GetWidth() * m_texel_size, row + m_stride, [](u8 b) { return b == 0xcd; }));
				}
			}
			return true;
		}

		bool DoMap(GSMap& m, const GSVector4i* r, int layer) override
		{
			const GSVector4i rc = r ? *r : GetRect();
			m.bits = &m_bytes[static_cast<size_t>(rc.top) * m_stride + static_cast<size_t>(rc.left) * m_texel_size];
			m.pitch = static_cast<int>(m_stride);
			return true;
		}

	private:
		Staging& m_staging;
		static inline char s_tag = 0;
		size_t m_texel_size = 4;
		size_t m_stride = 0;
		std::vector<u8> m_bytes;
	};

	/// Keeps the texels of every update texture at the moment the cache copies it into a target.
	class RecordingDevice final : public CaptureDevice
	{
	public:
		struct Upload
		{
			GSVector4i dst; // where in the target, in target pixels (scaled)
			std::vector<u32> texels; // the source rectangle, row by row
			int width = 0;
		};

		bool fail_texture = false;
		bool fail_target = false;
		int fail_target_height = 0;
		int depth_copies = 0;
		int page_copies = 0;

		void DoDrawMultiStretchRects(const MultiStretchRect* rects, u32 count, GSTexture* dst, ShaderConvertSelector shader) override
		{
			if (count && rects[0].src->GetUsage() != GSTexture::Texture)
				++page_copies;
			CaptureDevice::DoDrawMultiStretchRects(rects, count, dst, shader);
		}
		Staging m_staging;
		std::vector<Upload> m_uploads;

		// At native scale the copy is 1:1 and the device serves it as a CopyRect.
		void DoCopyRect(GSTexture* sTex, GSTexture* dTex, const GSVector4i& r, u32 destX, u32 destY) override
		{
			const GSVector4i destination(static_cast<int>(destX), static_cast<int>(destY),
				static_cast<int>(destX) + r.width(), static_cast<int>(destY) + r.height());
			Record(sTex, r, destination);
			if (RecordingTexture::Is(sTex) && RecordingTexture::Is(dTex) &&
				sTex->GetFormat() == GSTexture::Format::Color && dTex->GetFormat() == GSTexture::Format::Color)
			{
				const auto* source = static_cast<const RecordingTexture*>(sTex);
				std::vector<u32> pixels;
				pixels.reserve(static_cast<size_t>(r.width()) * r.height());
				for (int y = r.top; y < r.bottom; y++)
					for (int x = r.left; x < r.right; x++)
						pixels.push_back(source->Texel(x, y));
				dTex->Update(destination, pixels.data(), r.width() * sizeof(u32));
			}
		}

	protected:
		using CaptureDevice::DoStretchRect;

		GSTexture* CreateSurface(GSTexture::Usage usage, int width, int height, int levels, GSTexture::Format format) override
		{
			if (usage == GSTexture::Texture ? fail_texture : (fail_target || height == fail_target_height))
				return nullptr;
			return new RecordingTexture(usage, width, height, levels, format, m_staging);
		}

		void DoStretchRect(GSTexture* sTex, const GSVector4& sRect, GSTexture* dTex, const GSVector4& dRect,
			ShaderConvertSelector shader, Filter filter) override
		{
			const float w = static_cast<float>(sTex->GetWidth());
			const float h = static_cast<float>(sTex->GetHeight());
			Record(sTex,
				GSVector4i(static_cast<int>(std::lround(sRect.x * w)), static_cast<int>(std::lround(sRect.y * h)),
					static_cast<int>(std::lround(sRect.z * w)), static_cast<int>(std::lround(sRect.w * h))),
				GSVector4i(static_cast<int>(std::lround(dRect.x)), static_cast<int>(std::lround(dRect.y)),
					static_cast<int>(std::lround(dRect.z)), static_cast<int>(std::lround(dRect.w))));
		}

	private:
		void Record(GSTexture* sTex, const GSVector4i& src_rect, const GSVector4i& dst_rect)
		{
			if (sTex->GetFormat() == GSTexture::Format::DepthStencil)
				depth_copies++;
			// The update texture is the one plain colour texture that is the source of a copy.
			if (!RecordingTexture::Is(sTex) || sTex->GetUsage() != GSTexture::Texture || sTex->GetFormat() != GSTexture::Format::Color)
				return;

			const RecordingTexture* src = static_cast<const RecordingTexture*>(sTex);
			Upload up;
			up.dst = dst_rect;
			up.width = src_rect.width();
			up.texels.reserve(static_cast<size_t>(up.width) * src_rect.height());
			for (int y = src_rect.top; y < src_rect.bottom; y++)
			{
				for (int x = src_rect.left; x < src_rect.right; x++)
					up.texels.push_back(src->Texel(x, y));
			}
			m_uploads.push_back(std::move(up));
		}
	};

	/// The colour the test puts at (x, y) of the target's memory. Alpha runs between `alpha_lo`
	/// and `alpha_hi` over the picture; one pixel can be given its own alpha.
	struct Picture
	{
		u32 alpha_lo = 0x10;
		u32 alpha_hi = 0x70;
		int spike_x = -1;
		int spike_y = -1;
		u32 spike_alpha = 0;

		u32 At(int x, int y) const
		{
			const u32 r = static_cast<u32>(x * 5 + y * 3) & 0xff;
			const u32 g = static_cast<u32>(x * 7 + y * 11 + 1) & 0xff;
			const u32 b = static_cast<u32>(x ^ (y * 13)) & 0xff;
			u32 a = alpha_lo + static_cast<u32>(x * 3 + y * 5) % (alpha_hi - alpha_lo + 1);
			if (x == spike_x && y == spike_y)
				a = spike_alpha;
			return r | (g << 8) | (b << 16) | (a << 24);
		}
	};

	class GSTargetUpdate : public Fixture, public ::testing::WithParamInterface<float>
	{
	protected:
		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<RecordingDevice>(); }

		RecordingDevice& Device() { return *static_cast<RecordingDevice*>(m_device); }

		/// A frame target of `psm` covering the whole 640x448 frame, with the picture in local memory
		/// and nothing dirty.
		GSTextureCache::Target* Scene(u32 psm, const Picture& pic)
		{
			GSConfig.UpscaleMultiplier = GetParam();
			BringUp();

			Packet p;
			Environment(p, kFrameBP / 32, psm);
			p.Vertex(0, 0, 0, 0, 0);
			p.Vertex(kFrameW << 4, kFrameH << 4, 0, 0, 0);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			p.Send(*m_gs, prim);

			GSTextureCache::Target* const t =
				g_texture_cache->GetExactTarget(kFrameBP, 10, GSTextureCache::RenderTarget, kFrameBP);
			if (!t)
				return nullptr;

			for (int y = 0; y < kFrameH; y++)
			{
				for (int x = 0; x < kFrameW; x++)
					g_gs_renderer->m_mem.WritePixel32(x, y, pic.At(x, y), t->m_TEX0.TBP0, t->m_TEX0.TBW);
			}

			t->m_dirty.clear();
			return t;
		}

		static void MarkDirty(GSTextureCache::Target* t, GSVector4i rect, bool alpha)
		{
			RGBAMask mask = {};
			mask._u32 = alpha ? 0xf : 0x7;
			t->m_dirty.Mark(GSDirtyRect(rect, t->m_TEX0.PSM, t->m_TEX0.TBW, mask, false), t->m_TEX0.PSM, t->m_TEX0.TBW);
		}

		/// Every texel the update texture carried for `rects` is the picture's pixel at that place.
		void ExpectPicture(const GSTextureCache::Target* t, std::vector<GSVector4i> rects, const Picture& pic)
		{
			auto& ups = Device().m_uploads;
			ASSERT_EQ(ups.size(), rects.size());

			// The order the dirty list is walked in is not what is being pinned.
			auto by_position = [](const GSVector4i& a, const GSVector4i& b) {
				return a.top != b.top ? a.top < b.top : a.left < b.left;
			};
			std::sort(rects.begin(), rects.end(), by_position);
			std::vector<RecordingDevice::Upload*> sorted;
			for (auto& up : ups)
				sorted.push_back(&up);
			const float scale = t->m_scale;
			auto target_rect = [scale](const RecordingDevice::Upload* up) {
				return GSVector4i(static_cast<int>(std::lround(up->dst.x / scale)), static_cast<int>(std::lround(up->dst.y / scale)),
					static_cast<int>(std::lround(up->dst.z / scale)), static_cast<int>(std::lround(up->dst.w / scale)));
			};
			std::sort(sorted.begin(), sorted.end(), [&](const RecordingDevice::Upload* a, const RecordingDevice::Upload* b) {
				return by_position(target_rect(a), target_rect(b));
			});

			for (size_t i = 0; i < rects.size(); i++)
			{
				const GSVector4i got = target_rect(sorted[i]);
				ASSERT_TRUE(got.eq(rects[i])) << "rect " << i << " went to (" << got.x << "," << got.y << "," << got.z << ","
											  << got.w << ") instead of (" << rects[i].x << "," << rects[i].y << "," << rects[i].z
											  << "," << rects[i].w << ")";
				ASSERT_EQ(sorted[i]->width, rects[i].width());

				int bad = 0;
				for (int y = 0; y < rects[i].height() && bad < 3; y++)
				{
					for (int x = 0; x < rects[i].width() && bad < 3; x++)
					{
						const u32 want = pic.At(rects[i].left + x, rects[i].top + y);
						const u32 have = sorted[i]->texels[static_cast<size_t>(y) * static_cast<size_t>(sorted[i]->width) + static_cast<size_t>(x)];
						if (have != want)
						{
							ADD_FAILURE() << "rect " << i << " texel (" << rects[i].left + x << "," << rects[i].top + y << ") is "
										  << std::hex << have << ", memory holds " << want;
							bad++;
						}
					}
				}
			}
		}

		/// The alpha range of the whole blocks the rectangles read.
		static std::pair<u32, u32> AlphaOfBlocks(u32 psm, const std::vector<GSVector4i>& rects, const Picture& pic)
		{
			const GSVector2i bs = GSLocalMemory::m_psm[psm].bs;
			u32 lo = 255, hi = 0;
			for (const GSVector4i& r : rects)
			{
				const GSVector4i blocks = r.ralign<Align_Outside>(bs);
				for (int y = blocks.top; y < blocks.bottom; y++)
				{
					for (int x = blocks.left; x < blocks.right; x++)
					{
						const u32 a = pic.At(x, y) >> 24;
						lo = std::min(lo, a);
						hi = std::max(hi, a);
					}
				}
			}
			return {lo, hi};
		}
	};

	TEST_P(GSTargetUpdate, FeedbackDoesNotExposeAnOldFrameOnUploadFailure)
	{
		auto* const t = Scene(PSMCT32, Picture{});
		ASSERT_NE(t, nullptr);
		m_priv_regs->EXTBUF.EXBP = t->m_TEX0.TBP0;
		m_priv_regs->EXTBUF.EXBW = t->m_TEX0.TBW;
		MarkDirty(t, GSVector4i(32, 8, 96, 40), true);
		Staging& staging = Device().m_staging;
		staging.writes.clear();
		staging.fail_at = 1;
		float scale = 0;
		EXPECT_EQ(m_gs->GetFeedbackOutput(scale), nullptr);
		ASSERT_EQ(staging.writes.size(), 1u);
		EXPECT_FALSE(t->m_dirty.empty());

		staging.fail_at = 0;
		EXPECT_EQ(m_gs->GetFeedbackOutput(scale), t->m_texture);
		EXPECT_TRUE(t->m_dirty.empty());
		EXPECT_EQ(scale, GetParam());
	}

	TEST_P(GSTargetUpdate, SecondRectangleFailureLeavesBothForRetry)
	{
		const Picture pic;
		auto* const t = Scene(PSMCT32, pic);
		ASSERT_NE(t, nullptr);
		const std::vector<GSVector4i> rects = {GSVector4i(32, 8, 96, 40), GSVector4i(256, 192, 328, 232)};
		for (const GSVector4i& r : rects)
			MarkDirty(t, r, true);
		ASSERT_EQ(t->m_dirty.size(), 2u);
		t->m_alpha_min = t->m_alpha_max = 64;
		t->m_alpha_range = false;
		Device().m_uploads.clear();
		Staging& staging = Device().m_staging;
		staging.writes.clear();
		staging.fail_at = 2;
		EXPECT_FALSE(t->Update());

		EXPECT_EQ(staging.writes.size(), 2u);
		EXPECT_TRUE(Device().m_uploads.empty());
		EXPECT_EQ(t->m_alpha_min, 64);
		EXPECT_EQ(t->m_alpha_max, 64);
		EXPECT_FALSE(t->m_alpha_range);
		ASSERT_EQ(t->m_dirty.size(), 2u);

		staging.fail_at = 0;
		ASSERT_TRUE(t->Update());
		EXPECT_TRUE(t->m_dirty.empty());
		ExpectPicture(t, rects, pic);
		EXPECT_EQ(t->m_alpha_min, static_cast<int>(pic.alpha_lo));
		EXPECT_EQ(t->m_alpha_max, static_cast<int>(pic.alpha_hi));
	}

	TEST_P(GSTargetUpdate, AllocationFailuresPreserveScaledTarget)
	{
		Picture pic;
		pic.alpha_hi = 0xf0;
		auto* const t = Scene(PSMCT32, pic);
		ASSERT_NE(t, nullptr);
		const GSVector4i rect(32, 8, 96, 40);
		MarkDirty(t, rect, true);
		t->m_alpha_min = t->m_alpha_max = 64;
		t->m_rt_alpha_scale = true;
		GSTexture* const original = t->m_texture;
		Device().m_uploads.clear();
		Device().PurgePool();
		Device().fail_texture = true;
		EXPECT_FALSE(t->Update());
		EXPECT_TRUE(t->m_rt_alpha_scale);
		EXPECT_FALSE(t->m_dirty.empty());

		Device().fail_texture = false;
		Device().fail_target = true;
		EXPECT_FALSE(t->Update());
		EXPECT_EQ(t->m_texture, original);
		EXPECT_TRUE(t->m_rt_alpha_scale);
		EXPECT_EQ(t->m_alpha_max, 64);
		EXPECT_FALSE(t->m_dirty.empty());
		EXPECT_TRUE(Device().m_uploads.empty());

		Device().fail_target = false;
		ASSERT_TRUE(t->Update());
		EXPECT_FALSE(t->m_rt_alpha_scale);
		EXPECT_TRUE(t->m_dirty.empty());
		ExpectPicture(t, {rect}, pic);
	}

	// One block-aligned rectangle in the middle of the target.
	TEST_P(GSTargetUpdate, OneRectangleArrivesWhole)
	{
		const Picture pic;
		GSTextureCache::Target* const t = Scene(PSMCT32, pic);
		ASSERT_NE(t, nullptr);

		const GSVector4i rect(64, 32, 192, 96);
		MarkDirty(t, rect, true);
		const int prev_min = t->m_alpha_min;
		const int prev_max = t->m_alpha_max;
		Device().m_uploads.clear();
		t->Update();

		ExpectPicture(t, {rect}, pic);
		const auto alpha = AlphaOfBlocks(PSMCT32, {rect}, pic);
		EXPECT_EQ(static_cast<u32>(t->m_alpha_min), std::min(static_cast<u32>(prev_min), alpha.first));
		EXPECT_EQ(static_cast<u32>(t->m_alpha_max), std::max(static_cast<u32>(prev_max), alpha.second));
		EXPECT_TRUE(t->m_dirty.empty());
	}

	// A rectangle that starts and ends inside blocks: the texels that arrive are the rectangle, and
	// the alpha range is over the whole blocks that were read to produce them.
	TEST_P(GSTargetUpdate, RectangleInsideBlocksReadsWholeBlocksForAlpha)
	{
		Picture pic;
		pic.alpha_lo = 0x20;
		pic.alpha_hi = 0x60;
		// Inside the block that the rectangle clips: the alpha range has to include it.
		pic.spike_x = 65;
		pic.spike_y = 33;
		pic.spike_alpha = 0x04;
		GSTextureCache::Target* const t = Scene(PSMCT32, pic);
		ASSERT_NE(t, nullptr);

		const GSVector4i rect(67, 35, 133, 93);
		MarkDirty(t, rect, true);
		const int prev_min = t->m_alpha_min;
		const int prev_max = t->m_alpha_max;
		Device().m_uploads.clear();
		t->Update();

		ExpectPicture(t, {rect}, pic);
		const auto alpha = AlphaOfBlocks(PSMCT32, {rect}, pic);
		EXPECT_EQ(alpha.first, 0x04u);
		EXPECT_EQ(static_cast<u32>(t->m_alpha_min), std::min(static_cast<u32>(prev_min), alpha.first));
		EXPECT_EQ(static_cast<u32>(t->m_alpha_max), std::max(static_cast<u32>(prev_max), alpha.second));
	}

	// Several rectangles of different shapes, one of them with alpha above 0x80: each arrives whole
	// at its own place, the alpha range covers all of them, and the target does not keep the
	// alpha-halving shortcut.
	TEST_P(GSTargetUpdate, SeveralRectanglesEachArriveWhole)
	{
		Picture pic;
		pic.spike_x = 300;
		pic.spike_y = 200;
		pic.spike_alpha = 0xf0;
		GSTextureCache::Target* const t = Scene(PSMCT32, pic);
		ASSERT_NE(t, nullptr);

		const std::vector<GSVector4i> rects = {
			GSVector4i(0, 0, 64, 32),
			GSVector4i(256, 192, 328, 232),
			GSVector4i(8, 400, 616, 408),
			GSVector4i(400, 40, 416, 360),
		};
		for (const GSVector4i& r : rects)
			MarkDirty(t, r, true);
		ASSERT_EQ(t->m_dirty.size(), rects.size());
		const int prev_min = t->m_alpha_min;
		const int prev_max = t->m_alpha_max;
		Device().m_uploads.clear();
		t->Update();

		ExpectPicture(t, rects, pic);
		const auto alpha = AlphaOfBlocks(PSMCT32, rects, pic);
		EXPECT_EQ(alpha.second, 0xf0u);
		EXPECT_EQ(static_cast<u32>(t->m_alpha_min), std::min(static_cast<u32>(prev_min), alpha.first));
		EXPECT_EQ(static_cast<u32>(t->m_alpha_max), std::max(static_cast<u32>(prev_max), alpha.second));
		EXPECT_FALSE(t->m_rt_alpha_scale);
	}

	// The whole target as one rectangle is the largest read the function does, and with every alpha
	// at or below 0x80 the target takes the alpha-halving shortcut.
	TEST_P(GSTargetUpdate, WholeTargetWithLowAlphaTakesTheShortcut)
	{
		const Picture pic;
		GSTextureCache::Target* const t = Scene(PSMCT32, pic);
		ASSERT_NE(t, nullptr);
		const GSVector4i all(0, 0, kFrameW, kFrameH);
		ASSERT_TRUE(t->m_valid.eq(all)) << "the scene's target is not the whole frame";
		// The scene's sprite has alpha 0x80, which already left the shortcut on. Clear it so that what
		// Update decides is what the test sees.
		t->m_rt_alpha_scale = false;

		MarkDirty(t, all, true);
		Device().m_uploads.clear();
		t->Update();

		ExpectPicture(t, {all}, pic);
		// One rectangle over the whole valid area replaces the alpha range instead of widening it.
		const auto alpha = AlphaOfBlocks(PSMCT32, {all}, pic);
		EXPECT_EQ(static_cast<u32>(t->m_alpha_min), alpha.first);
		EXPECT_EQ(static_cast<u32>(t->m_alpha_max), alpha.second);
		EXPECT_TRUE(t->m_rt_alpha_scale);
	}

	TEST_P(GSTargetUpdate, WholeTargetWithHighAlphaDoesNot)
	{
		Picture pic;
		pic.spike_x = 5;
		pic.spike_y = 7;
		pic.spike_alpha = 0xc0;
		GSTextureCache::Target* const t = Scene(PSMCT32, pic);
		ASSERT_NE(t, nullptr);
		const GSVector4i all(0, 0, kFrameW, kFrameH);
		ASSERT_TRUE(t->m_valid.eq(all));

		MarkDirty(t, all, true);
		Device().m_uploads.clear();
		t->Update();

		ExpectPicture(t, {all}, pic);
		EXPECT_EQ(t->m_alpha_max, 0xc0);
		EXPECT_FALSE(t->m_rt_alpha_scale);
	}

	// A rectangle that dirtied only colour channels does not touch the alpha range.
	TEST_P(GSTargetUpdate, ColourOnlyRectangleLeavesTheAlphaRangeAlone)
	{
		Picture pic;
		pic.spike_x = 70;
		pic.spike_y = 40;
		pic.spike_alpha = 0xff;
		GSTextureCache::Target* const t = Scene(PSMCT32, pic);
		ASSERT_NE(t, nullptr);

		const GSVector4i rect(64, 32, 192, 96);
		MarkDirty(t, rect, false);
		const int prev_min = t->m_alpha_min;
		const int prev_max = t->m_alpha_max;
		Device().m_uploads.clear();
		t->Update();

		ExpectPicture(t, {rect}, pic);
		EXPECT_EQ(t->m_alpha_min, prev_min);
		EXPECT_EQ(t->m_alpha_max, prev_max);
	}

	// A 24-bit target has no alpha to scan: the texels still arrive (the fourth byte is whatever
	// memory holds), and the alpha range stays where the format fixed it.
	TEST_P(GSTargetUpdate, TwentyFourBitTargetIsNotScannedForAlpha)
	{
		Picture pic;
		pic.alpha_lo = 0x01;
		pic.alpha_hi = 0xfe;
		GSTextureCache::Target* const t = Scene(PSMCT24, pic);
		ASSERT_NE(t, nullptr);
		ASSERT_FALSE(t->HasValidAlpha());

		const GSVector4i rect(64, 32, 192, 96);
		MarkDirty(t, rect, true);
		const int prev_min = t->m_alpha_min;
		const int prev_max = t->m_alpha_max;
		Device().m_uploads.clear();
		t->Update();

		ExpectPicture(t, {rect}, pic);
		EXPECT_EQ(t->m_alpha_min, prev_min);
		EXPECT_EQ(t->m_alpha_max, prev_max);
	}

	// The same over the whole valid area, the case that would replace the alpha range instead of
	// widening it: with no alpha read there is nothing to replace it with, and it stays.
	TEST_P(GSTargetUpdate, TwentyFourBitTargetUploadedWholeKeepsItsAlphaRange)
	{
		Picture pic;
		pic.alpha_lo = 0x01;
		pic.alpha_hi = 0xfe;
		GSTextureCache::Target* const t = Scene(PSMCT24, pic);
		ASSERT_NE(t, nullptr);
		ASSERT_FALSE(t->HasValidAlpha());
		const GSVector4i all(0, 0, kFrameW, kFrameH);
		ASSERT_TRUE(t->m_valid.eq(all));

		MarkDirty(t, all, true);
		const int prev_min = t->m_alpha_min;
		const int prev_max = t->m_alpha_max;
		Device().m_uploads.clear();
		t->Update();

		ExpectPicture(t, {all}, pic);
		EXPECT_EQ(t->m_alpha_min, prev_min);
		EXPECT_EQ(t->m_alpha_max, prev_max);
		EXPECT_LE(t->m_alpha_min, t->m_alpha_max);
	}

	class GSExactDirtyUpload : public Fixture
	{
	protected:
		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<RecordingDevice>(); }

		void CheckMergeRetry(bool direct, bool explicit_region = false)
		{
			GSConfig.UpscaleMultiplier = 1.0f;
			BringUp();
			GIFRegTEX0 layout = {};
			layout.TBW = 2;
			layout.PSM = PSMCT32;
			const GSVector4i rect(0, 0, 128, 32);
			const auto input = [&](u32 bp, u32 pixel) {
				layout.TBP0 = bp;
				auto* t = GSTextureCache::Target::Create(layout, 128, 32, 1, GSTextureCache::RenderTarget, true);
				if (t)
				{
					t->UpdateValidity(rect);
					t->m_valid_rgb = t->m_valid_alpha_high = t->m_valid_alpha_low = true;
					RGBAMask mask = {};
					mask._u32 = 0xf;
					t->m_dirty.Mark(GSDirtyRect(rect, PSMCT32, 2, mask, false), PSMCT32, 2);
					g_gs_renderer->m_mem.WritePixel32(4, 7, pixel, bp, 2);
				}
				return t;
			};

			// The cache visits the newest input first.
			auto* second = input(128, 0xd0abcdef);
			auto* first = input(64, 0xe0123456);
			ASSERT_NE(first, nullptr);
			ASSERT_NE(second, nullptr);
			GSTextureCache::Source src(layout, GIFRegTEXA{});
			src.m_target = true;
			src.m_from_target = first;
			src.m_target_direct = src.m_shared_texture = direct;
			src.m_texture = first->m_texture;
			src.m_unscaled_size = first->GetUnscaledSize();
			if (explicit_region)
				src.m_region.SetY(8, 32);
			if (!direct)
			{
				// Model a converted source: its texture is its own and is counted with the sources'.
				auto* copy = input(512, 0);
				ASSERT_NE(copy, nullptr);
				src.m_texture = copy->m_texture;
				ASSERT_TRUE(GSTextureCache::SourceTakesTargetTexture(&src, copy));
				copy->m_texture = nullptr;
				g_texture_cache->RemoveTarget(copy);
			}

			auto* original = src.m_texture;
			const auto charge = g_texture_cache->GetTargetMemoryUsage();
			layout.TBP0 = 0;
			const GSVector2i size(128, 128);
			const auto create = [&] {
				return g_texture_cache->CreateTarget(layout, size, size, 1, GSTextureCache::RenderTarget,
					true, 0, false, false, true, GSVector4i::zero(), &src);
			};
			auto& staging = static_cast<RecordingDevice*>(m_device)->m_staging;
			staging.fail_at = 2;
			ASSERT_EQ(create(), nullptr);
			ASSERT_EQ(staging.writes.size(), 2u);
			EXPECT_EQ(g_texture_cache->GetExactTarget(0, 2, GSTextureCache::RenderTarget, 0), nullptr);
			ASSERT_EQ(g_texture_cache->GetExactTarget(64, 2, GSTextureCache::RenderTarget, 64), first);
			ASSERT_EQ(g_texture_cache->GetExactTarget(128, 2, GSTextureCache::RenderTarget, 128), second);
			EXPECT_EQ(src.m_from_target, first);
			EXPECT_EQ(src.m_texture, original);
			EXPECT_TRUE(src.GetRegionRect().eq(GSVector4i(0, explicit_region ? 8 : 0, 128, 32)));
			EXPECT_FALSE(second->m_dirty.empty());
			EXPECT_EQ(g_texture_cache->GetTargetMemoryUsage(), charge);

			staging.fail_at = 0;
			auto* dst = create();
			ASSERT_NE(dst, nullptr);
			EXPECT_EQ(src.m_from_target, dst);
			EXPECT_EQ(src.m_texture, direct ? dst->m_texture : original);
			EXPECT_EQ(src.m_shared_texture, direct);
			EXPECT_EQ(src.m_texture == dst->m_texture, direct);
			const int y = direct ? 32 : 0;
			EXPECT_TRUE(src.GetRegionRect().eq(GSVector4i(0, y + (explicit_region ? 8 : 0), 128, y + 32)));
			const auto* pixels = static_cast<const RecordingTexture*>(dst->m_texture);
			EXPECT_EQ(pixels->Texel(4, 39), 0xe0123456u);
			EXPECT_EQ(pixels->Texel(4, 71), 0xd0abcdefu);
		}

		void CheckUpload(u32 source_bp, u32 source_bw, const GSVector4i& write, size_t expected_words)
		{
			GSConfig.UpscaleMultiplier = 1.0f;
			BringUp();
			GIFRegTEX0 layout = {};
			layout.TBP0 = 0x2fa0;
			layout.TBW = 4;
			layout.PSM = PSMCT32;
			const GSVector4i valid(0, 0, 256, 256);
			auto* target = g_texture_cache->CreateTarget(layout, GSVector2i(256, 256),
				GSVector2i(256, 256), 1.0f, GSTextureCache::RenderTarget, true, 0, false, false, false);
			ASSERT_NE(target, nullptr);
			target->m_valid = valid;
			target->m_drawn_since_read = valid;
			target->m_valid_rgb = true;
			target->m_dirty.clear();

			constexpr u32 unchanged = 0xdeadbeef;
			constexpr u32 written = 0x90123456;
			std::vector<u32> before(256 * 256, unchanged);
			ASSERT_TRUE(target->m_texture->Update(valid, before.data(), 256 * sizeof(u32)));
			const GSOffset source = GSOffset::fromKnownPSM(source_bp, source_bw, PSMCT32);
			std::set<u32> written_words;
			for (int y = write.top; y < write.bottom; y++)
				for (int x = write.left; x < write.right; x++)
				{
					g_gs_renderer->m_mem.WritePixel32(x, y, written, source_bp, source_bw);
					written_words.insert(source.pa(x, y));
				}

			// The write as the renderer reports it, then the actual unswizzle/upload path.
			g_texture_cache->InvalidateVideoMem(g_gs_renderer->m_mem.GetOffset(source_bp, source_bw, PSMCT32), write);
			ASSERT_FALSE(target->m_dirty.empty());
			auto& device = *static_cast<RecordingDevice*>(m_device);
			device.m_uploads.clear();
			target->Update(true);
			EXPECT_TRUE(target->m_dirty.empty());
			ASSERT_FALSE(device.m_uploads.empty());

			const GSOffset receiver = GSOffset::fromKnownPSM(layout.TBP0, layout.TBW, PSMCT32);
			const auto* texture = static_cast<const RecordingTexture*>(target->m_texture);
			size_t changed = 0;
			for (int y = 0; y < 256; y++)
				for (int x = 0; x < 256; x++)
				{
					const bool hit = written_words.contains(receiver.pa(x, y));
					changed += hit;
					ASSERT_EQ(texture->Texel(x, y), hit ? written : unchanged) << x << "," << y;
				}
			EXPECT_EQ(changed, expected_words);
		}
	};

	TEST_F(GSExactDirtyUpload, DirectSourceSurvivesFailedSecondMerge)
	{
		CheckMergeRetry(true);
	}

	TEST_F(GSExactDirtyUpload, DirectSourceKeepsCroppedRegionOnRetry)
	{
		CheckMergeRetry(true, true);
	}

	TEST_F(GSExactDirtyUpload, ConvertedSourceSurvivesFailedSecondMerge)
	{
		CheckMergeRetry(false);
	}

	TEST_F(GSExactDirtyUpload, FailedMoveStopsBeforeUsingStaleLocalMemory)
	{
		GSConfig.UpscaleMultiplier = 1.0f;
		GSConfig.HWDownloadMode = GSHardwareDownloadMode::Enabled;
		BringUp();
		GIFRegTEX0 layout = {};
		layout.TBW = 2;
		layout.PSM = PSMCT32;
		const GSVector4i rect(0, 0, 128, 32);
		auto* src = GSTextureCache::Target::Create(layout, 128, 32, 1, GSTextureCache::RenderTarget, true);
		ASSERT_NE(src, nullptr);
		src->UpdateValidity(rect);
		src->m_valid_rgb = true;
		src->m_drawn_since_read = rect;
		RGBAMask mask = {};
		mask._u32 = 0xf;
		src->m_dirty.Mark(GSDirtyRect(GSVector4i(0, 0, 32, 16), PSMCT32, 2, mask, false), PSMCT32, 2);
		layout.TBP0 = 512;
		auto* dst = GSTextureCache::Target::Create(layout, 128, 32, 1, GSTextureCache::RenderTarget, true);
		ASSERT_NE(dst, nullptr);
		dst->UpdateValidity(rect);
		auto& mem = g_gs_renderer->m_mem;
		mem.WritePixel32(96, 0, 0x12345678, 0, 2);
		mem.WritePixel32(96, 0, 0xdeadbeef, 512, 2);
		auto& staging = static_cast<RecordingDevice*>(m_device)->m_staging;
		staging.fail_all = true;
		Packet p;
		GIFReg r = {};
		r.BITBLTBUF.SBW = r.BITBLTBUF.DBW = 2;
		r.BITBLTBUF.DBP = 512;
		p.Reg(GIF_A_D_REG_BITBLTBUF, r);
		r.U64 = 0;
		p.Reg(GIF_A_D_REG_TRXPOS, r);
		r.TRXREG.RRW = 128;
		r.TRXREG.RRH = 32;
		p.Reg(GIF_A_D_REG_TRXREG, r);
		r.U64 = 0;
		r.TRXDIR.XDIR = 2;
		p.Reg(GIF_A_D_REG_TRXDIR, r);
		p.Send(*m_gs, GIFRegPRIM{});
		EXPECT_EQ(staging.writes.size(), 2u);
		EXPECT_EQ(src->readbacks_since_draw, 0);
		EXPECT_TRUE(src->m_drawn_since_read.eq(rect));
		EXPECT_FALSE(src->m_dirty.empty());
		EXPECT_EQ(mem.ReadPixel32(96, 0, 512, 2), 0xdeadbeefu);
		EXPECT_EQ(static_cast<RecordingTexture*>(dst->m_texture)->Texel(0, 0), 0xcdcdcdcdu);
		staging.fail_all = false;
		p.Send(*m_gs, GIFRegPRIM{});
		EXPECT_TRUE(src->m_dirty.empty());
		EXPECT_EQ(staging.writes.size(), 3u);
	}

	TEST_F(GSExactDirtyUpload, FailedReadbackStopsCpuBlit)
	{
		GSConfig.HWDownloadMode = GSHardwareDownloadMode::Enabled;
		GSConfig.UserHacks_DisableDepthSupport = false;
		GSConfig.UpscaleMultiplier = 1.0f;
		BringUp();
		auto& device = *static_cast<RecordingDevice*>(m_device);
		device.m_staging.fail_all = true;
		auto& mem = g_gs_renderer->m_mem;
		for (const u32 bp : {0u, 256u, 512u, 768u})
		{
			SCOPED_TRACE(bp);
			const bool depth = (bp & 256) != 0;
			// Read the second page row through its own base pointer.
			const int top = bp >= 512 ? 32 : 0;
			const u32 psm = depth ? PSMZ32 : PSMCT32;
			const GSVector4i rect(0, 0, 128, top + 32);
			auto* t = GSTextureCache::Target::Create(GIFRegTEX0::Create(bp, 2, psm), 128, top + 32, 1,
				depth ? GSTextureCache::DepthStencil : GSTextureCache::RenderTarget, true);
			ASSERT_NE(t, nullptr);
			t->UpdateValidity(rect);
			t->m_valid_rgb = true;
			t->m_drawn_since_read = rect;
			RGBAMask mask = {};
			mask._u32 = 0xf;
			t->m_dirty.Mark(GSDirtyRect(GSVector4i(0, top, 32, top + 16), psm, 2, mask, false), psm, 2);
			auto& env = m_gs->m_env;
			env.BITBLTBUF.SBP = bp + (top ? 64 : 0);
			env.BITBLTBUF.SBW = env.BITBLTBUF.DBW = 2;
			env.BITBLTBUF.SPSM = psm;
			env.BITBLTBUF.DPSM = PSMCT32;
			env.BITBLTBUF.DBP = 1024;
			env.TRXREG.RRW = 128;
			env.TRXREG.RRH = 32;
			env.TRXPOS.U64 = 0;
			env.TRXDIR.XDIR = 2;
			mem.WritePixel32(96, 0, 0xdeadbeef, 1024, 2);
			const auto writes = device.m_staging.writes.size();
			m_gs->GSState::Move();
			EXPECT_EQ(device.m_staging.writes.size(), writes + 1);
			EXPECT_EQ(mem.ReadPixel32(96, 0, 1024, 2), 0xdeadbeefu);
			EXPECT_TRUE(t->m_drawn_since_read.eq(rect));
			EXPECT_EQ(t->readbacks_since_draw, 0);
			EXPECT_FALSE(t->m_dirty.empty());
		}
	}

	TEST_F(GSExactDirtyUpload, CachedAliasSurvivesAlphaReplacementAndFailedMerge)
	{
		GSConfig.UpscaleMultiplier = 1.0f;
		BringUp();
		const auto type = GSTextureCache::RenderTarget;
		const GSVector4i rect(0, 0, 128, 32);
		auto layout = GIFRegTEX0::Create(64, 2, PSMCT32);
		layout.TW = 6;
		layout.TH = 5;
		auto* second = GSTextureCache::Target::Create(GIFRegTEX0::Create(128, 2, PSMCT32), 128, 32, 1, type, true);
		auto* first = GSTextureCache::Target::Create(layout, 128, 32, 1, type, true);
		ASSERT_NE(first, nullptr);
		ASSERT_NE(second, nullptr);
		for (auto* t : {first, second})
		{
			t->UpdateValidity(rect);
			t->m_used = t->m_valid_rgb = t->m_valid_alpha_high = t->m_valid_alpha_low = true;
		}
		first->m_rt_alpha_scale = true;
		first->m_alpha_max = 64;
		const auto lookup = [&] {
			return g_texture_cache->LookupSource(true, layout, GIFRegTEXA{}, GIFRegCLAMP{}, GSVector4i(0, 0, 64, 32),
				nullptr, false, false, GIFRegFRAME{});
		};
		auto* cached = lookup();
		ASSERT_NE(cached, nullptr);
		ASSERT_TRUE(cached->m_target_direct && cached->m_shared_texture);
		ASSERT_EQ(cached->m_from_target, first);
		auto* original = first->m_texture;
		ASSERT_EQ(cached->m_texture, original);

		RGBAMask mask = {};
		mask._u32 = 0xf;
		for (auto* t : {first, second})
			t->m_dirty.Mark(GSDirtyRect(GSVector4i(64, 0, 128, 32), PSMCT32, 2, mask, false), PSMCT32, 2);
		g_gs_renderer->m_mem.WritePixel32(68, 7, 0xe0123456, 64, 2);

		const GSVector2i size(128, 128);
		const auto create = [&](GSTextureCache::Source* src) {
			return g_texture_cache->CreateTarget(GIFRegTEX0::Create(0, 2, PSMCT32), size, size, 1, type,
				true, 0, false, false, true, GSVector4i::zero(), src);
		};
		auto& staging = static_cast<RecordingDevice*>(m_device)->m_staging;
		staging.fail_at = 2;
		ASSERT_EQ(create(nullptr), nullptr);
		ASSERT_EQ(staging.writes.size(), 2u);
		ASSERT_NE(first->m_texture, original);
		ASSERT_FALSE(first->m_rt_alpha_scale);
		auto* retry = lookup();
		ASSERT_EQ(retry, cached);
		EXPECT_EQ(retry->m_texture, first->m_texture);

		staging.fail_at = 0;
		auto* dst = create(retry);
		ASSERT_NE(dst, nullptr);
		EXPECT_EQ(retry->m_from_target, dst);
		EXPECT_EQ(retry->m_texture, dst->m_texture);
		EXPECT_TRUE(retry->GetRegionRect().eq(GSVector4i(0, 32, 64, 64)));
	}

	TEST_F(GSExactDirtyUpload, FailedPreloadKeepsOverlappingRows)
	{
		GSConfig.UpscaleMultiplier = 1.0f;
		BringUp();
		const auto type = GSTextureCache::RenderTarget;
		auto* input = GSTextureCache::Target::Create(GIFRegTEX0::Create(128, 2, PSMCT32), 128, 32, 1, type, true);
		ASSERT_NE(input, nullptr);
		input->UpdateValidity(GSVector4i(0, 0, 128, 32));
		input->m_valid_rgb = true;
		RGBAMask mask = {};
		mask._u32 = 0xf;
		input->m_dirty.Mark(GSDirtyRect(input->m_valid, PSMCT32, 2, mask, false), PSMCT32, 2);

		// The newer target overlaps the first row of pages in the proposed destination.
		auto* old = GSTextureCache::Target::Create(GIFRegTEX0::Create(0, 2, PSMCT24), 128, 64, 1, type, true);
		ASSERT_NE(old, nullptr);
		const GSVector4i full(0, 0, 128, 64);
		old->UpdateValidity(full);
		old->m_valid_rgb = true;
		old->m_drawn_since_read = full;
		const auto end = old->EndBlock();
		const GSVector2i size(128, 128);
		const auto create = [&] {
			return g_texture_cache->CreateTarget(GIFRegTEX0::Create(64, 2, PSMCT32), size, size, 1, type,
				true, 0, false, false, true);
		};
		auto& staging = static_cast<RecordingDevice*>(m_device)->m_staging;
		staging.fail_at = 1;
		ASSERT_EQ(create(), nullptr);
		ASSERT_EQ(staging.writes.size(), 1u);
		EXPECT_TRUE(old->m_valid.eq(full));
		EXPECT_TRUE(old->m_drawn_since_read.eq(full));
		EXPECT_EQ(old->EndBlock(), end);

		staging.fail_at = 0;
		ASSERT_NE(create(), nullptr);
		EXPECT_EQ(staging.writes.size(), 2u);
		EXPECT_TRUE(old->m_valid.eq(GSVector4i(0, 0, 128, 32)));
		EXPECT_TRUE(old->m_drawn_since_read.eq(old->m_valid));
		EXPECT_LT(old->EndBlock(), 64u);
	}

	TEST_F(GSExactDirtyUpload, FailedPreloadKeepsHigherTargetAtOriginalBase)
	{
		GSConfig.UpscaleMultiplier = 1.0f;
		GSConfig.UserHacks_TextureInsideRt = GSTextureInRtMode::InsideTargets;
		BringUp();
		const auto type = GSTextureCache::RenderTarget;
		auto* input = GSTextureCache::Target::Create(GIFRegTEX0::Create(64, 2, PSMCT32), 128, 32, 1, type, true);
		ASSERT_NE(input, nullptr);
		input->UpdateValidity(GSVector4i(0, 0, 128, 32));
		input->m_valid_rgb = true;
		RGBAMask mask = {};
		mask._u32 = 0xf;
		input->m_dirty.Mark(GSDirtyRect(input->m_valid, PSMCT32, 2, mask, false), PSMCT32, 2);

		auto* old = GSTextureCache::Target::Create(GIFRegTEX0::Create(160, 2, PSMCT24), 128, 64, 1, type, true);
		ASSERT_NE(old, nullptr);
		const GSVector4i full(0, 0, 128, 64);
		old->UpdateValidity(full);
		old->m_valid_rgb = true;
		old->m_drawn_since_read = full;
		auto* original = old->m_texture;
		const u32 pixel = 0x12345678;
		ASSERT_TRUE(original->Update(GSVector4i(4, 39, 5, 40), &pixel, sizeof(pixel)));
		const GSVector2i size(128, 128);
		const GSVector2i valid(72, 104);
		ASSERT_EQ(GSLocalMemory::GetEndBlockAddress(0, 2, PSMCT32, GSVector4i::loadh(valid)), 224u);
		const auto create = [&] {
			return g_texture_cache->CreateTarget(GIFRegTEX0::Create(0, 2, PSMCT32), size, valid, 1, type,
				true, 0, false, false, true);
		};
		auto& device = *static_cast<RecordingDevice*>(m_device);
		auto& staging = device.m_staging;
		// Allow the 128-row destination, then reject the replacement for the 64-row input.
		device.fail_target_height = 64;
		ASSERT_EQ(create(), nullptr);
		EXPECT_TRUE(staging.writes.empty());
		EXPECT_EQ(static_cast<u32>(old->m_TEX0.TBP0), 160u);
		EXPECT_EQ(old->m_texture, original);
		EXPECT_TRUE(old->m_valid.eq(full));
		EXPECT_TRUE(old->m_drawn_since_read.eq(full));

		device.fail_target_height = 0;
		staging.fail_at = 1;
		ASSERT_EQ(create(), nullptr);
		ASSERT_EQ(staging.writes.size(), 1u);
		EXPECT_EQ(static_cast<u32>(old->m_TEX0.TBP0), 160u);
		EXPECT_TRUE(old->m_valid.eq(full));
		EXPECT_EQ(old->m_texture, original);
		EXPECT_EQ(static_cast<RecordingTexture*>(old->m_texture)->Texel(4, 39), pixel);

		staging.fail_at = 0;
		ASSERT_NE(create(), nullptr);
		EXPECT_EQ(static_cast<u32>(old->m_TEX0.TBP0), 224u);
		EXPECT_TRUE(old->m_valid.eq(GSVector4i(0, 0, 128, 32)));
		EXPECT_TRUE(old->m_drawn_since_read.eq(old->m_valid));
		EXPECT_EQ(static_cast<RecordingTexture*>(old->m_texture)->Texel(4, 7), pixel);
	}

	TEST_F(GSExactDirtyUpload, FailedAlignedMergeRetainsBothInputs)
	{
		GSConfig.UserHacks_TextureInsideRt = GSTextureInRtMode::InsideTargets;
		GSConfig.UpscaleMultiplier = 1.0f;
		BringUp();
		auto& staging = static_cast<RecordingDevice*>(m_device)->m_staging;
		auto* dst = GSTextureCache::Target::Create(GIFRegTEX0::Create(0, 2, PSMCT32), 128, 128, 1, GSTextureCache::RenderTarget, true);
		ASSERT_NE(dst, nullptr);
		dst->UpdateValidity(GSVector4i(0, 0, 128, 128));
		dst->m_last_draw = 1;
		for (u32 bp : {64u, 128u})
		{
			auto* t = GSTextureCache::Target::Create(GIFRegTEX0::Create(bp, 2, PSMCT32), 128, 32, 1, GSTextureCache::RenderTarget, true);
			ASSERT_NE(t, nullptr);
			t->UpdateValidity(GSVector4i(0, 0, 128, 32));
			t->m_drawn_since_read = t->m_valid;
			t->m_last_draw = 2;
			t->m_valid_rgb = true;
			RGBAMask mask = {};
			mask._u32 = 0xf;
			t->m_dirty.Mark(GSDirtyRect(t->m_valid, PSMCT32, 2, mask, false), PSMCT32, 2);
		}
		staging.fail_at = 2;
		g_texture_cache->CombineAlignedInsideTargets(dst);
		ASSERT_EQ(staging.writes.size(), 2u);
		ASSERT_EQ(g_texture_cache->GetDst(GSTextureCache::RenderTarget).size(), 3u);
		EXPECT_TRUE(dst->m_drawn_since_read.rempty());
		staging.fail_at = 0;
		g_texture_cache->CombineAlignedInsideTargets(dst);
		EXPECT_EQ(staging.writes.size(), 3u);
		EXPECT_EQ(g_texture_cache->GetDst(GSTextureCache::RenderTarget).size(), 1u);
		EXPECT_TRUE(dst->m_drawn_since_read.eq(GSVector4i(0, 32, 128, 96)));
	}

	TEST_F(GSExactDirtyUpload, PageMoveWaitsForBothUploads)
	{
		GSConfig.UpscaleMultiplier = 1.0f;
		BringUp();
		auto& device = *static_cast<RecordingDevice*>(m_device);
		auto* src = GSTextureCache::Target::Create(GIFRegTEX0::Create(0, 1, PSMCT32), 64, 64, 1, GSTextureCache::RenderTarget, true);
		auto* dst = GSTextureCache::Target::Create(GIFRegTEX0::Create(512, 1, PSMCT32), 64, 64, 1, GSTextureCache::RenderTarget, true);
		ASSERT_NE(src, nullptr);
		ASSERT_NE(dst, nullptr);
		for (auto* t : {src, dst})
		{
			t->UpdateValidity(GSVector4i(0, 0, 64, 64));
			RGBAMask mask = {};
			mask._u32 = 0xf;
			t->m_dirty.Mark(GSDirtyRect(GSVector4i(0, 0, 64, 32), PSMCT32, 1, mask, false), PSMCT32, 1);
		}
		const auto move = [](int y) { return g_texture_cache->PageMove(0, 512, 1, PSMCT32, 0, y, 0, 0, 64, 32); };
		device.m_staging.fail_at = 1;
		EXPECT_FALSE(move(0));
		EXPECT_EQ(device.page_copies, 0);
		ASSERT_FALSE(src->m_dirty.empty());
		device.m_staging.fail_at = 2;
		EXPECT_FALSE(move(32));
		EXPECT_EQ(device.page_copies, 0);
		EXPECT_FALSE(src->m_dirty.empty());
		EXPECT_FALSE(dst->m_dirty.empty());
		device.m_staging.fail_at = 0;
		EXPECT_TRUE(move(0));
		EXPECT_EQ(device.page_copies, 1);
		EXPECT_TRUE(src->m_dirty.empty());
		EXPECT_TRUE(dst->m_dirty.empty());
	}

	TEST_F(GSExactDirtyUpload, FailedFormatChangeKeepsSharedTexture)
	{
		GSConfig.UpscaleMultiplier = 1.0f;
		BringUp();
		auto& device = *static_cast<RecordingDevice*>(m_device);
		for (int height : {24, 32})
		{
			// Partial height goes through CreateCompatible, full height through ResizeTexture.
			SCOPED_TRACE(height);
			const auto layout = GIFRegTEX0::Create(height == 24 ? 64 : 256, 2, PSMCT32);
			const auto type = GSTextureCache::RenderTarget;
			auto* t = GSTextureCache::Target::Create(layout, 128, 32, 1, type, true);
			ASSERT_NE(t, nullptr);
			const GSVector4i valid(0, 0, 128, height);
			t->UpdateValidity(valid);
			t->m_valid_rgb = true;
			GSTextureCache::Source src(layout, GIFRegTEXA{});
			src.m_target = src.m_target_direct = src.m_shared_texture = true;
			src.m_from_target = t;
			src.m_texture = t->m_texture;
			src.m_unscaled_size = t->GetUnscaledSize();
			auto converted = layout;
			converted.PSM = PSMCT16;
			bool failed = false;
			const auto lookup = [&] {
				return g_texture_cache->LookupDrawTarget(converted, GSVector2i(128, 64), 1, type, true,
					0, false, true, true, valid, false, false, false, &src, nullptr, -1, &failed);
			};

			device.PurgePool();
			device.fail_target = true;
			const auto charge = g_texture_cache->GetTargetMemoryUsage();
			EXPECT_EQ(lookup(), nullptr);
			device.fail_target = false;
			EXPECT_TRUE(failed);
			EXPECT_TRUE(src.m_shared_texture);
			EXPECT_TRUE(src.m_target_direct);
			EXPECT_EQ(src.m_texture, t->m_texture);
			EXPECT_TRUE(t->m_valid.eq(valid));
			EXPECT_EQ(static_cast<u32>(t->m_TEX0.PSM), PSMCT32);
			EXPECT_EQ(g_texture_cache->GetTargetMemoryUsage(), charge);
			if (!src.m_shared_texture && src.m_texture == t->m_texture)
			{
				// Keep a failing test from recycling the same texture twice.
				src.m_shared_texture = true;
				continue;
			}

			ASSERT_EQ(lookup(), t);
			EXPECT_FALSE(failed);
			EXPECT_FALSE(src.m_shared_texture);
			EXPECT_FALSE(src.m_target_direct);
			EXPECT_NE(src.m_texture, t->m_texture);
			EXPECT_TRUE(t->m_valid.eq(GSVector4i(0, 0, 128, height * 2)));
			EXPECT_EQ(static_cast<u32>(t->m_TEX0.PSM), PSMCT16);
		}
	}

	TEST_F(GSExactDirtyUpload, FailedPaletteConversionPublishesNothing)
	{
		GSConfig.UpscaleMultiplier = 1.0f;
		BringUp();
		auto& device = *static_cast<RecordingDevice*>(m_device);
		auto* t = GSTextureCache::Target::Create(GIFRegTEX0::Create(0, 1, PSMCT32), 64, 32, 1, GSTextureCache::RenderTarget, true);
		ASSERT_NE(t, nullptr);
		t->UpdateValidity(GSVector4i(0, 0, 64, 32));
		t->m_used = true;
		t->m_rt_alpha_scale = true;
		t->m_alpha_max = 64;
		GSVector2i offset(9, 9);
		float scale = 7;
		const auto lookup = [&] { return g_texture_cache->LookupPaletteSource(0, PSMCT32, 1, offset, &scale, GSVector2i(16, 16)); };
		device.PurgePool();
		device.fail_target = true;
		const auto charge = g_texture_cache->GetTargetMemoryUsage();
		EXPECT_EQ(lookup(), nullptr);
		EXPECT_EQ(offset.x, 9);
		EXPECT_EQ(scale, 7);
		EXPECT_TRUE(t->m_rt_alpha_scale);
		EXPECT_EQ(g_texture_cache->GetTargetMemoryUsage(), charge);
		device.fail_target = false;
		auto* tex = lookup();
		EXPECT_EQ(tex, t->m_texture);
		EXPECT_FALSE(t->m_rt_alpha_scale);
		EXPECT_EQ(offset.x, 0);
		EXPECT_EQ(scale, 1);
	}

	TEST_F(GSExactDirtyUpload, ClippedUploadAtScratchLimitAndFailedLastRow)
	{
		GSConfig.UpscaleMultiplier = 1.0f;
		BringUp();
		auto& device = *static_cast<RecordingDevice*>(m_device);
		GIFRegTEX0 layout = {};
		// A one-page stride makes only the first and last corners unique even though
		// this synthetic rectangle covers more pixels than local memory can hold.
		layout.TBW = 1;
		layout.PSM = PSMCT32;
		auto* const t = GSTextureCache::Target::Create(layout, 1599, 1569, 1.0f, GSTextureCache::RenderTarget, true);
		ASSERT_NE(t, nullptr);
		auto& mem = g_gs_renderer->m_mem;
		for (u32 i = 0; i < GSLocalMemory::m_vmsize / sizeof(u32); i++)
			mem.vm32()[i] = 0x40000000 | i;
		mem.WritePixel32(64, 32, 0x08123456, 0, 1);
		mem.WritePixel32(1598, 1568, 0xf0654321, 0, 1);
		RGBAMask mask = {};
		mask._u32 = 0xf;
		// 1535 pixels round up to a 6144-byte pitch. Exactly 1536 rows fit.
		for (int height : {1528, 1536, 1537})
		{
			SCOPED_TRACE(height);
			t->m_valid = GSVector4i(64, 32, 1599, 32 + height);
			t->m_dirty.Mark(GSDirtyRect(t->m_valid, PSMCT32, 1, mask, false), PSMCT32, 1);
			device.m_uploads.clear();
			Staging& staging = device.m_staging;
			staging.writes.clear();
			if (height == 1537)
			{
				staging.fail_at = 2;
				EXPECT_FALSE(t->Update(true));
				ASSERT_EQ(staging.writes.size(), 2u);
				EXPECT_TRUE(device.m_uploads.empty());
				EXPECT_FALSE(t->m_dirty.empty());
				EXPECT_EQ(t->m_alpha_max, 0x40);
				staging.writes.clear();
				staging.fail_at = 0;
			}
			ASSERT_TRUE(t->Update(true));
			EXPECT_TRUE(t->m_dirty.empty());
			ASSERT_EQ(staging.writes.size(), height > 1536 ? 2u : 1u);
			EXPECT_TRUE(staging.writes.front().eq(GSVector4i(0, 0, 1535, std::min(height, 1536))));
			ASSERT_EQ(device.m_uploads.size(), 1u);
			const auto& up = device.m_uploads.front();
			EXPECT_TRUE(up.dst.eq(t->m_valid));
			ASSERT_EQ(up.texels.size(), 1535u * height);
			size_t index = 0;
			for (int y = 32; y < 32 + height; y++)
			{
				for (int x = 64; x < 1599; x++)
				{
					if (up.texels[index++] != mem.ReadPixel32(x, y, 0, 1))
						FAIL() << "Staged colour differs at (" << x << ", " << y << ")";
				}
			}
			EXPECT_EQ(up.texels.front(), 0x08123456u);
			EXPECT_EQ(t->m_alpha_min, 8);
			if (height > 1536)
			{
				EXPECT_TRUE(staging.writes.back().eq(GSVector4i(0, 1536, 1535, 1537)));
				EXPECT_EQ(up.texels.back(), 0xf0654321u);
				EXPECT_EQ(t->m_alpha_max, 0xf0);
			}
		}
	}

	TEST_F(GSExactDirtyUpload, DepthCopyWaitsForBlockAlignedStrips)
	{
		GSConfig.UpscaleMultiplier = 1.0f;
		BringUp();
		GSConfig.UserHacks_DisableDepthSupport = false;
		auto& device = *static_cast<RecordingDevice*>(m_device);
		GIFRegTEX0 layout = {};
		layout.TBW = 31;
		layout.PSM = PSMZ32;
		auto& mem = g_gs_renderer->m_mem;
		for (u32 i = 0; i < GSLocalMemory::m_vmsize / sizeof(u32); i++)
			mem.vm32()[i] = i;
		auto* const t = GSTextureCache::Target::Create(layout, 1984, 1192, 1.0f, GSTextureCache::DepthStencil, true);
		ASSERT_NE(t, nullptr);
		t->m_valid = GSVector4i(0, 0, 1984, 1192);
		RGBAMask mask = {};
		mask._u32 = 0xf;
		t->m_dirty.Mark(GSDirtyRect(t->m_valid, PSMZ32, 31, mask, false), PSMZ32, 31);
		g_texture_cache->SetTemporaryZ(device.CreateDepthStencil(1984, 1192));
		ASSERT_NE(g_texture_cache->GetTemporaryZ(), nullptr);
		g_texture_cache->SetTemporaryZInfo(0, 0, 0, GSVector2i(1984, 1192), {}, GSVector4i::zero());
		Staging& staging = device.m_staging;
		staging.writes.clear();
		staging.fail_at = 2;
		EXPECT_FALSE(t->Update());
		EXPECT_EQ(device.depth_copies, 0);
		EXPECT_TRUE(device.m_uploads.empty());
		EXPECT_FALSE(t->m_dirty.empty());

		staging.writes.clear();
		staging.fail_at = 0;
		ASSERT_TRUE(t->Update());
		ASSERT_EQ(staging.writes.size(), 2u);
		EXPECT_TRUE(staging.writes.front().eq(GSVector4i(0, 0, 1984, 1184)));
		EXPECT_TRUE(staging.writes.back().eq(GSVector4i(0, 1184, 1984, 1192)));
		ASSERT_EQ(device.m_uploads.size(), 1u);
		const auto& texels = device.m_uploads.front().texels;
		ASSERT_EQ(texels.size(), 1984u * 1192u);
		size_t index = 0;
		for (int y = 0; y < 1192; y++)
		{
			for (int x = 0; x < 1984; x++)
			{
				if (texels[index++] != mem.ReadPixel32Z(x, y, 0, 31))
					FAIL() << "Staged depth differs at (" << x << ", " << y << ")";
			}
		}
		EXPECT_EQ(device.depth_copies, 1);
		EXPECT_TRUE(t->m_dirty.empty());
		g_texture_cache->InvalidateTemporaryZ();
	}

	TEST_F(GSExactDirtyUpload, DifferentWidthPhysicalProjectionUploadsOnly1536WrittenWords)
	{
		CheckUpload(0x2eb8, 2, GSVector4i(0, 0, 128, 128), 1536);
	}

	TEST_F(GSExactDirtyUpload, NonPageAlignedSingleBlockSourceUploadsOnly256WrittenWords)
	{
		CheckUpload(0x2fb8, 1, GSVector4i(0, 0, 16, 16), 256);
	}

	INSTANTIATE_TEST_SUITE_P(Scales, GSTargetUpdate, ::testing::Values(1.0f, 2.0f));
} // namespace

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A draw inside a larger target can have its depth buffer at another offset from the depth target's start than its frame
// has from the colour target's. It is then drawn with a temporary depth buffer laid out as the colour target, filled from
// the depth target before the draw and copied back after it. These tests check where the copies land.

#include "gs_hw_draw_harness.h"

#include "GS/Renderers/HW/GSTextureCache.h"

#include <algorithm>
#include <cmath>
#include <map>

using namespace GSHWDrawHarness;

namespace
{
	constexpr u32 kFBP = 0x40;
	constexpr u32 kZBP = 0x100;
	constexpr u32 kNarrowFBP = 0x200;

	constexpr u32 kCleared = 0; // the farthest depth
	constexpr u32 kDrawn = 0xffffffff;

	/// The pixels a sprite covers at a scale. The renderer moves the vertices half a pixel right and down, so the first pixel
	/// is the one at or after the edge (GSTextureCache::ScaleNativeToDevice).
	GSVector4i Covered(const GSVector4& sprite, float scale)
	{
		return GSVector4i((sprite * GSVector4(scale)).ceil());
	}

	/// Keeps the copies between two textures, in the pixels of each. A depth texture has pixels: the copies move them, and a
	/// sprite that writes depth leaves kDrawn.
	class CopyDevice final : public CaptureDevice
	{
	public:
		struct Copy
		{
			const GSTexture* from;
			const GSTexture* to;
			GSVector4i from_rect;
			GSVector4i to_rect;
		};
		std::vector<Copy> copies;
		u32 drawn_over_cleared = 0; ///< pixels of draws that found a depth nothing was copied to

		std::vector<u32>& Pixels(GSTexture* tex)
		{
			std::vector<u32>& pixels = m_pixels[tex];
			const size_t size = static_cast<size_t>(tex->GetWidth()) * tex->GetHeight();
			if (tex->GetState() == GSTexture::State::Cleared || pixels.size() != size)
			{
				pixels.assign(size, kCleared);
				tex->SetState(GSTexture::State::Dirty);
			}
			return pixels;
		}

		void DoRenderHW(GSHWDrawConfig& config) override
		{
			if (config.ds && config.depth.zwe)
			{
				GSVector4i sprite(INT_MAX, INT_MAX, INT_MIN, INT_MIN);
				for (u32 i = 0; i < config.nverts; i++)
					sprite = sprite.runion(GSVector4i(config.verts[i].XYZ.X, config.verts[i].XYZ.Y).xyxy());
				const GSVector4i area = Covered(GSVector4(sprite) / GSVector4(16.0f), GSConfig.UpscaleMultiplier)
											.rintersect(config.scissor)
											.rintersect(config.ds->GetRect());
				std::vector<u32>& pixels = Pixels(config.ds);
				for (int y = area.y; y < area.w; y++)
				{
					for (int x = area.x; x < area.z; x++)
					{
						u32& pixel = pixels[y * config.ds->GetWidth() + x];
						drawn_over_cleared += pixel == kCleared;
						pixel = kDrawn;
					}
				}
			}
			CaptureDevice::DoRenderHW(config);
		}

		void DoCopyRect(GSTexture* sTex, GSTexture* dTex, const GSVector4i& r, u32 destX, u32 destY) override
		{
			const GSVector4i to = GSVector4i(destX, destY, destX + r.width(), destY + r.height());
			copies.push_back({sTex, dTex, r, to});
			MovePixels(sTex, GSVector4(r), dTex, to);
			CaptureDevice::DoCopyRect(sTex, dTex, r, destX, destY);
		}

	protected:
		using CaptureDevice::DoStretchRect;
		void DoStretchRect(GSTexture* sTex, const GSVector4& sRect, GSTexture* dTex, const GSVector4& dRect,
			ShaderConvertSelector shader, Filter filter) override
		{
			if (sTex)
			{
				const GSVector4 from = sRect * GSVector4(sTex->GetSize()).xyxy();
				copies.push_back({sTex, dTex, GSVector4i(from + GSVector4(0.5f)), GSVector4i(dRect)});
				MovePixels(sTex, from, dTex, GSVector4i(dRect));
			}
			CaptureDevice::DoStretchRect(sTex, sRect, dTex, dRect, shader, filter);
		}

	private:
		/// Nearest sampling, clamped to the source as the sampler does.
		void MovePixels(GSTexture* sTex, const GSVector4& from, GSTexture* dTex, const GSVector4i& to)
		{
			if (!sTex->IsDepthStencil() || !dTex->IsDepthStencil())
				return;
			const std::vector<u32> source = Pixels(sTex);
			std::vector<u32>& pixels = Pixels(dTex);
			const GSVector4i area = to.rintersect(dTex->GetRect());
			const double step_x = static_cast<double>(from.z - from.x) / to.width();
			const double step_y = static_cast<double>(from.w - from.y) / to.height();
			for (int y = area.y; y < area.w; y++)
			{
				const int sy = std::clamp(static_cast<int>(from.y + (y - to.y + 0.5) * step_y), 0, sTex->GetHeight() - 1);
				for (int x = area.x; x < area.z; x++)
				{
					const int sx = std::clamp(static_cast<int>(from.x + (x - to.x + 0.5) * step_x), 0, sTex->GetWidth() - 1);
					pixels[y * dTex->GetWidth() + x] = source[sy * sTex->GetWidth() + sx];
				}
			}
		}

		std::map<const GSTexture*, std::vector<u32>> m_pixels;
	};

	struct Draw
	{
		u32 fbp = kFBP;
		u32 zbp = kZBP;
		u32 fbw = 10;
		int width = 640;
		int height = 448;
		bool write_z = true;
	};

	class GSTemporaryDepth : public Fixture
	{
	protected:
		void SetUp() override
		{
			Fixture::SetUp();
			GSConfig.UpscaleMultiplier = Scale();
			GSConfig.UserHacks_TextureInsideRt = GSTextureInRtMode::InsideTargets;
			BringUp();
		}

		virtual float Scale() const { return 1.0f; }
		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<CopyDevice>(); }
		CopyDevice& Device() { return *static_cast<CopyDevice*>(m_device); }

		/// A depth-tested sprite from the top left corner of its frame, left in the vertex buffer.
		void Queue(const Draw& d)
		{
			Packet p;
			Registers(p, d);
			p.Vertex(0, 0, 1, 0, 0);
			p.Vertex(d.width * 16, d.height * 16, 1, 0, 0);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			p.Queue(*m_gs, prim);
		}
		static void Registers(Packet& p, const Draw& d)
		{
			Environment(p, d.fbp, PSMCT32);
			GIFReg r = {};
			r.SCISSOR.SCAX1 = 639;
			r.SCISSOR.SCAY1 = std::max(d.height, 448) - 1;
			p.Reg(GIF_A_D_REG_SCISSOR_1, r);

			r.U64 = 0;
			r.FRAME.FBP = d.fbp;
			r.FRAME.FBW = d.fbw;
			r.FRAME.PSM = PSMCT32;
			p.Reg(GIF_A_D_REG_FRAME_1, r);

			r.U64 = 0;
			r.ZBUF.ZBP = d.zbp;
			r.ZBUF.PSM = PSMZ32;
			r.ZBUF.ZMSK = !d.write_z;
			p.Reg(GIF_A_D_REG_ZBUF_1, r);

			r.U64 = 0;
			r.TEST.ZTE = 1;
			r.TEST.ZTST = d.write_z ? ZTST_GEQUAL : ZTST_ALWAYS;
			p.Reg(GIF_A_D_REG_TEST_1, r);
		}
		void Send(const Draw& d)
		{
			Queue(d);
			m_gs->FlushPrim(GS_INVALID);
		}

		GSTextureCache::Target* DepthTarget() { return g_texture_cache->GetExactTarget(kZBP << 5, 10, GSTextureCache::DepthStencil, kZBP << 5); }

		/// The last copy, which has to be the temporary buffer's into the depth target.
		void ExpectCopiedBack(const GSTexture* temporary, const GSVector2i& from, const GSVector2i& to)
		{
			ASSERT_FALSE(Device().copies.empty()) << "nothing was copied";
			const CopyDevice::Copy& c = Device().copies.back();
			EXPECT_EQ(c.from, temporary);
			EXPECT_EQ(c.to, DepthTarget()->m_texture);
			EXPECT_EQ(c.from_rect.x, from.x);
			EXPECT_EQ(c.from_rect.y, from.y);
			EXPECT_EQ(c.to_rect.x, to.x);
			EXPECT_EQ(c.to_rect.y, to.y);
			EXPECT_EQ(c.to_rect.width(), c.from_rect.width());
			EXPECT_EQ(c.to_rect.height(), c.from_rect.height());
		}

		/// Gives every pixel of the depth target a depth of its own.
		void NumberTheDepths()
		{
			GSTexture* const tex = DepthTarget()->m_texture;
			m_numbered = tex->GetSize();
			std::vector<u32>& pixels = Device().Pixels(tex);
			for (int y = 0; y < m_numbered.y; y++)
				for (int x = 0; x < m_numbered.x; x++)
					pixels[y * m_numbered.x + x] = Number(x, y);
			Device().drawn_over_cleared = 0;
		}

		/// Every pixel NumberTheDepths gave a depth still has it, except those of `drawn`.
		void ExpectOnlyDrawn(const GSVector4i& drawn)
		{
			GSTexture* const tex = DepthTarget()->m_texture;
			ASSERT_GE(tex->GetWidth(), m_numbered.x);
			ASSERT_GE(tex->GetHeight(), m_numbered.y);
			const std::vector<u32>& pixels = Device().Pixels(tex);
			const GSVector4i area = Covered(GSVector4(drawn), Scale());
			u32 wrong = 0;
			GSVector4i where(INT_MAX, INT_MAX, INT_MIN, INT_MIN);
			for (int y = 0; y < m_numbered.y; y++)
			{
				for (int x = 0; x < m_numbered.x; x++)
				{
					const bool inside = x >= area.x && x < area.z && y >= area.y && y < area.w;
					if (pixels[y * tex->GetWidth() + x] == (inside ? kDrawn : Number(x, y)))
						continue;
					wrong++;
					where = where.runion(GSVector4i(x, y, x + 1, y + 1));
				}
			}
			EXPECT_EQ(wrong, 0u) << "pixels of the depth target are wrong, between " << where.x << "," << where.y << " and "
								 << where.z << "," << where.w;
			EXPECT_EQ(Device().drawn_over_cleared, 0u) << "a draw tested its depth against pixels nothing was copied to";
		}

	private:
		static u32 Number(int x, int y) { return static_cast<u32>(y * 8192 + x + 1); }
		GSVector2i m_numbered;
	};

	// 31 pages into a depth buffer ten pages wide: one page across and three rows of 32 pixels down.
	constexpr u32 kOffsetZBP = kZBP + 31;
	const GSVector2i kDepthAt(64, 96);

	TEST_F(GSTemporaryDepth, DepthGoesBackWhereItCameFrom)
	{
		Send({});
		ASSERT_NE(DepthTarget(), nullptr);
		Device().copies.clear();

		Draw d;
		d.zbp = kOffsetZBP;
		d.width = 576;
		d.height = 100;
		Send(d);
		const GSTexture* const temporary = g_texture_cache->GetTemporaryZ();
		ASSERT_NE(temporary, nullptr);
		ASSERT_EQ(Device().copies.size(), 1u);
		EXPECT_EQ(Device().copies[0].from, DepthTarget()->m_texture);
		EXPECT_EQ(Device().copies[0].from_rect.x, kDepthAt.x);
		EXPECT_EQ(Device().copies[0].from_rect.y, kDepthAt.y);
		EXPECT_EQ(Device().copies[0].to_rect.x, 0);
		EXPECT_EQ(Device().copies[0].to_rect.y, 0);

		// A draw with its depth at the target's start has no use for the temporary buffer.
		d.zbp = kZBP;
		Send(d);
		EXPECT_EQ(g_texture_cache->GetTemporaryZ(), nullptr);
		ExpectCopiedBack(temporary, GSVector2i(0, 0), kDepthAt);
	}

	// 1.1 puts the buffer's start inside a pixel of the depth target.
	TEST(GSTemporaryDepthLayout, PixelsCoveredInPartAreIncluded)
	{
		const GSTextureCache::TempZLayout layout = {kDepthAt, GSVector2i(0, 64)};
		const GSVector4i r(kDepthAt.x + 3, kDepthAt.y + 5, kDepthAt.x + 18, kDepthAt.y + 32);
		for (const float scale : {0.5f, 0.75f, 1.0f, 1.1f, 1.25f, 1.5f, 1.75f, 2.0f})
		{
			const auto [target, temporary] = layout.ToPixels(r, scale);
			EXPECT_EQ(target.x, static_cast<int>(std::floor(r.x * scale))) << scale;
			EXPECT_EQ(target.y, static_cast<int>(std::floor(r.y * scale))) << scale;
			EXPECT_EQ(target.z, static_cast<int>(std::ceil(r.z * scale))) << scale;
			EXPECT_EQ(target.w, static_cast<int>(std::ceil(r.w * scale))) << scale;
			EXPECT_EQ(target.x - temporary.x, static_cast<int>(64 * scale)) << scale;
			EXPECT_EQ(target.y - temporary.y, static_cast<int>(32 * scale)) << scale;
			EXPECT_EQ(temporary.width(), target.width()) << scale;
			EXPECT_EQ(temporary.height(), target.height()) << scale;
		}
	}

	/// The colour target is a column one page wide and the depth target ten: a page number is not at the same place in both.
	/// The frame starts two pages down the column.
	class GSTemporaryDepthNarrowFrame : public GSTemporaryDepth
	{
	protected:
		Draw m_draw;

		void SetUp() override
		{
			GSTemporaryDepth::SetUp();
			Send({});
			m_draw.fbp = kNarrowFBP;
			m_draw.fbw = 1;
			m_draw.width = 64;
			m_draw.write_z = false;
			Send(m_draw);
			ASSERT_NE(DepthTarget(), nullptr);
			DepthTarget()->m_drawn_since_read = GSVector4i::zero();
			Device().copies.clear();

			m_draw.write_z = true;
			m_draw.fbp = kNarrowFBP + 2;
			m_draw.zbp = kOffsetZBP;
			m_draw.height = 32;
		}

		const GSVector2i m_frame_at{0, 64};
	};

	TEST_F(GSTemporaryDepthNarrowFrame, TheDepthIsPutWhereTheFrameIs)
	{
		Send(m_draw);
		ASSERT_EQ(Device().copies.size(), 1u);
		const CopyDevice::Copy& c = Device().copies[0];
		EXPECT_EQ(c.to, g_texture_cache->GetTemporaryZ());
		EXPECT_EQ(GSVector2i(c.from_rect.x, c.from_rect.y), kDepthAt);
		EXPECT_EQ(GSVector2i(c.to_rect.x, c.to_rect.y), m_frame_at);
	}

	TEST_F(GSTemporaryDepthNarrowFrame, OneDrawsDepthGoesBackWhereItCameFrom)
	{
		Queue(m_draw);
		Queue({}); // draws the first with the next one's registers known
		const GSTexture* const temporary = g_texture_cache->GetTemporaryZ();
		ASSERT_NE(temporary, nullptr);
		ExpectCopiedBack(temporary, m_frame_at, kDepthAt);
		EXPECT_TRUE(DepthTarget()->m_drawn_since_read.eq(GSVector4i(kDepthAt.x, kDepthAt.y, kDepthAt.x + 64, kDepthAt.y + 32)));
	}

	TEST_F(GSTemporaryDepthNarrowFrame, TwoDrawsDepthGoesBackWhereItCameFrom)
	{
		Send(m_draw);
		const GSTexture* const temporary = g_texture_cache->GetTemporaryZ();
		ASSERT_NE(temporary, nullptr);
		const size_t before = Device().copies.size();
		Queue(m_draw);
		Queue({});
		ASSERT_EQ(g_texture_cache->GetTemporaryZ(), temporary);
		ASSERT_EQ(Device().copies.size(), before + 1);
		ExpectCopiedBack(temporary, m_frame_at, kDepthAt);
	}

	// The whole width of the frame was copied in for the first draw, though it covers half of it.
	TEST_F(GSTemporaryDepthNarrowFrame, TheBufferServesEveryDrawInTheFrame)
	{
		Draw first = m_draw;
		first.width = 32;
		Send(first);
		const GSTexture* const temporary = g_texture_cache->GetTemporaryZ();
		ASSERT_NE(temporary, nullptr);
		ASSERT_EQ(Device().copies.size(), 1u);
		EXPECT_EQ(Device().copies[0].from_rect.width(), 65);
		Send(m_draw);
		EXPECT_EQ(g_texture_cache->GetTemporaryZ(), temporary);
		EXPECT_EQ(Device().copies.size(), 1u);
	}

	/// The same at each scale: the copies in and back leave everything the draws did not touch as it was.
	class GSTemporaryDepthKeepsTheRest : public GSTemporaryDepthNarrowFrame, public ::testing::WithParamInterface<float>
	{
	protected:
		float Scale() const override { return GetParam(); }

		GSVector4i DrawnBy(const Draw& d) const
		{
			return GSVector4i(kDepthAt.x, kDepthAt.y, kDepthAt.x + d.width, kDepthAt.y + d.height);
		}
	};
	INSTANTIATE_TEST_SUITE_P(Scales, GSTemporaryDepthKeepsTheRest, ::testing::Values(0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f));

	TEST_P(GSTemporaryDepthKeepsTheRest, OneDraw)
	{
		NumberTheDepths();
		Queue(m_draw);
		Queue({});
		ExpectOnlyDrawn(DrawnBy(m_draw));
	}

	// At a fractional scale its right and bottom edges lie inside a pixel.
	TEST_P(GSTemporaryDepthKeepsTheRest, OneDrawThatEndsInsideAPixel)
	{
		NumberTheDepths();
		Draw d = m_draw;
		d.width = 63;
		d.height = 31;
		Queue(d);
		Queue({});
		ExpectOnlyDrawn(DrawnBy(d));
	}

	TEST_P(GSTemporaryDepthKeepsTheRest, TwoDraws)
	{
		NumberTheDepths();
		Send(m_draw);
		Queue(m_draw);
		Queue({});
		ExpectOnlyDrawn(DrawnBy(m_draw));
	}

	// The next frame's registers were written before something other than them ended the first draw. Only the first draw's own
	// area is copied in then, and the buffer is kept.
	TEST_P(GSTemporaryDepthKeepsTheRest, ASecondDrawOutsideTheFirst)
	{
		NumberTheDepths();
		Draw first = m_draw;
		first.width = 32;
		first.height = 16;
		Queue(first);
		Packet p;
		Registers(p, {});
		p.Queue(*m_gs, {});
		m_gs->Flush(GSState::GSFlushReason::UPLOADDIRTYTEX);
		ASSERT_NE(g_texture_cache->GetTemporaryZ(), nullptr);
		Queue(m_draw);
		Queue({});
		ExpectOnlyDrawn(DrawnBy(m_draw));
	}

	// A draw without depth gives the colour target more rows. The next draw gives as many to the depth target and to the
	// temporary buffer, which holds the depth of the draws before.
	TEST_P(GSTemporaryDepthKeepsTheRest, TheTargetsGrowBetweenTheDraws)
	{
		NumberTheDepths();
		Send(m_draw);
		Draw taller = m_draw;
		taller.fbp = kNarrowFBP;
		taller.write_z = false;
		for (const int height : {512, 576})
		{
			taller.height = height;
			Send(taller);
			ASSERT_NE(g_texture_cache->GetTemporaryZ(), nullptr);
			Send(m_draw);
			ASSERT_EQ(DepthTarget()->GetUnscaledHeight(), height);
		}
		Queue(m_draw);
		Queue({});
		ExpectOnlyDrawn(DrawnBy(m_draw));
	}

	// The renderer gives the depth target the colour target's scale after the buffer was filled.
	TEST_P(GSTemporaryDepthKeepsTheRest, TheDepthTargetChangesItsScale)
	{
		Send(m_draw);
		ASSERT_NE(g_texture_cache->GetTemporaryZ(), nullptr);
		GSTextureCache::Target* const ds = DepthTarget();
		ASSERT_EQ(ds->GetUnscaledSize(), GSVector2i(640, 448));
		ds->m_scale = 1.0f;
		ds->ResizeTexture(640 * 3, 448 * 3);
		ds->m_scale = 3.0f;
		ds->m_unscaled_size = GSVector2i(640, 448);

		g_texture_cache->ResizeTemporaryZ(ds);
		EXPECT_EQ(g_texture_cache->GetTemporaryZ()->GetSize(), GSVector2i(640 * 3, 448 * 3));
		EXPECT_EQ(Device().copies.back().to, g_texture_cache->GetTemporaryZ());
		EXPECT_TRUE(Device().copies.back().to_rect.eq(GSVector4i(0, 0, 640 * 3, 448 * 3)));
	}

	// 481 rows and 641 columns are no whole number of pixels at a fractional scale. The last row is drawn to.
	TEST_P(GSTemporaryDepthKeepsTheRest, TargetsThatEndInsideAPixel)
	{
		g_texture_cache->GetTargetSize(kFBP << 5, 10, PSMCT32, 641, 481); // the size the next draws give their targets
		Draw d;
		Send(d);
		ASSERT_GE(DepthTarget()->GetUnscaledWidth(), 641);
		ASSERT_GE(DepthTarget()->GetUnscaledHeight(), 481);
		NumberTheDepths();
		Device().copies.clear();

		d.zbp = kOffsetZBP;
		d.width = 640 - kDepthAt.x;
		d.height = 481 - kDepthAt.y;
		Queue(d);
		Queue({});
		ExpectOnlyDrawn(DrawnBy(d));
	}
} // namespace

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A draw inside a larger target can have its depth buffer at another offset from the depth target's start than its frame
// has from the colour target's. It is then drawn with a temporary depth buffer laid out as the colour target, filled from
// the depth target before the draw and copied back after it. These tests check where the copies land.

#include "gs_hw_draw_harness.h"

#include "GS/Renderers/HW/GSTextureCache.h"

using namespace GSHWDrawHarness;

namespace
{
	constexpr u32 kFBP = 0x40;
	constexpr u32 kZBP = 0x100;
	constexpr u32 kNarrowFBP = 0x200;

	/// Keeps the copies between two textures, in the pixels of each.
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

	protected:
		using CaptureDevice::DoStretchRect;
		void DoStretchRect(GSTexture* sTex, const GSVector4& sRect, GSTexture* dTex, const GSVector4& dRect,
			ShaderConvertSelector shader, Filter filter) override
		{
			if (sTex)
				copies.push_back({sTex, dTex, GSVector4i(sRect * GSVector4(sTex->GetSize()).xyxy() + GSVector4(0.5f)), GSVector4i(dRect)});
			CaptureDevice::DoStretchRect(sTex, sRect, dTex, dRect, shader, filter);
		}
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
			GSConfig.UpscaleMultiplier = 1.0f;
			GSConfig.UserHacks_TextureInsideRt = GSTextureInRtMode::InsideTargets;
			BringUp();
		}

		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<CopyDevice>(); }
		CopyDevice& Device() { return *static_cast<CopyDevice*>(m_device); }

		/// A depth-tested sprite from the top left corner of its frame, left in the vertex buffer.
		void Queue(const Draw& d)
		{
			Packet p;
			Environment(p, d.fbp, PSMCT32);
			GIFReg r = {};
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

			p.Vertex(0, 0, 1, 0, 0);
			p.Vertex(d.width * 16, d.height * 16, 1, 0, 0);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			p.Queue(*m_gs, prim);
		}
		void Send(const Draw& d)
		{
			Queue(d);
			m_gs->FlushPrim();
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
} // namespace

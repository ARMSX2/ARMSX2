// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A render target can hold its alpha doubled, so that the PS2's 0x80 is 1.0 to the blend unit
// (GSTextureCache::Target::m_rt_alpha_scale). Converting a target is a copy of it with
// ShaderConvert::RTA_CORRECTION. These tests run draws over a target that holds its alpha plainly, and
// check that a draw which reads the alpha finds it converted, and that a target is only marked as
// converted when every pixel of it was converted or written that way.

#include "gs_hw_draw_harness.h"

#include <set>
#include <utility>

using namespace GSHWDrawHarness;

namespace
{
	constexpr u32 kFBP = 0x40;

	/// Remembers which textures hold converted alpha.
	class AlphaScaleDevice final : public CaptureDevice
	{
	public:
		void DoRenderHW(GSHWDrawConfig& config) override
		{
			m_drew_into_converted = m_converted.contains(config.rt);
			m_sampled_converted = m_converted.contains(config.ps.tex_is_fb ? config.rt : config.tex);
			m_sampled_target = config.tex == config.rt;
			CaptureDevice::DoRenderHW(config);
		}

		bool IsConverted(const GSTexture* t) const { return m_converted.contains(t); }

		u32 m_conversions = 0;
		bool m_drew_into_converted = false;
		bool m_sampled_converted = false;
		bool m_sampled_target = false;

	protected:
		using CaptureDevice::DoStretchRect;
		void DoStretchRect(GSTexture* sTex, const GSVector4& sRect, GSTexture* dTex, const GSVector4& dRect,
			ShaderConvertSelector shader, Filter filter) override
		{
			if (shader.Shader() == ShaderConvert::RTA_CORRECTION)
			{
				m_conversions++;
				m_converted.insert(dTex);
			}
			CaptureDevice::DoStretchRect(sTex, sRect, dTex, dRect, shader, filter);
		}

	private:
		std::set<const GSTexture*> m_converted;
	};

	struct Draw
	{
		bool blend = false; ///< (Cs - Cd) * Ad + Cd
		bool keep_colour = false; ///< Cd, alpha written
		u32 fbmsk = 0;
		u32 scanmsk = 0;
		u32 ztst = ZTST_ALWAYS;
		int height = 448;
		bool alpha_test = false;
		bool date = false;
		u32 afail = AFAIL_KEEP;
		bool sample_self = false; ///< the target is the texture as well
		int sample_below = 0; ///< from so many rows below the pixel
	};

	class GSTargetAlphaScale : public Fixture
	{
	protected:
		void SetUp() override
		{
			Fixture::SetUp();
			GSConfig.UpscaleMultiplier = 1.0f;
			// The blend unit does the blending, not the shader.
			GSConfig.AccurateBlendingUnit = AccBlendLevel::Minimum;
			BringUp();
		}

		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<AlphaScaleDevice>(); }
		AlphaScaleDevice& Device() { return *static_cast<AlphaScaleDevice*>(m_device); }

		/// A 640x448 target whose alpha runs from 0 to 0x80 and is held as it is.
		GSTextureCache::Target* PlainTarget()
		{
			Send({});
			GSTextureCache::Target* const t = g_texture_cache->GetExactTarget(kFBP << 5, 10, GSTextureCache::RenderTarget, kFBP << 5);
			if (t)
			{
				t->m_rt_alpha_scale = false;
				t->m_alpha_min = 0;
				t->m_alpha_max = 0x80;
				t->m_alpha_range = true;
				t->m_alpha_known = {};
				t->m_alpha_rects.Clear();
			}
			return t;
		}

		void Send(const Draw& d)
		{
			Packet p;
			Environment(p, kFBP, PSMCT32);
			GIFReg r = {};
			r.FRAME.FBP = kFBP;
			r.FRAME.FBW = 10;
			r.FRAME.PSM = PSMCT32;
			r.FRAME.FBMSK = d.fbmsk;
			p.Reg(GIF_A_D_REG_FRAME_1, r);

			r.U64 = 0;
			r.TEST.ZTE = 1;
			r.TEST.ZTST = d.ztst;
			r.TEST.ATE = d.alpha_test;
			r.TEST.ATST = ATST_GEQUAL;
			r.TEST.AREF = 0x40;
			r.TEST.AFAIL = d.afail;
			r.TEST.DATE = d.date;
			p.Reg(GIF_A_D_REG_TEST_1, r);

			r.U64 = 0;
			r.SCANMSK.MSK = d.scanmsk;
			p.Reg(GIF_A_D_REG_SCANMSK, r);

			// (A - B) * C + D: 0 is the source colour, 1 the target's, and 2 none. C = 1 is the target's alpha.
			r.U64 = 0;
			r.ALPHA.A = d.keep_colour ? 1 : 0;
			r.ALPHA.B = 1;
			r.ALPHA.C = 1;
			r.ALPHA.D = 1;
			p.Reg(GIF_A_D_REG_ALPHA_1, r);

			if (d.sample_self)
			{
				r.U64 = 0;
				r.TEX0.TBP0 = kFBP << 5;
				r.TEX0.TBW = 10;
				r.TEX0.PSM = PSMCT32;
				r.TEX0.TW = 10;
				r.TEX0.TH = 9;
				r.TEX0.TCC = 1;
				r.TEX0.TFX = TFX_DECAL;
				p.Reg(GIF_A_D_REG_TEX0_1, r);
			}

			// Four corners as two triangles: the alpha differs from corner to corner.
			for (const GSVector2i& at : {GSVector2i(0, 0), GSVector2i(640, 0), GSVector2i(0, d.height), GSVector2i(640, 0),
					 GSVector2i(0, d.height), GSVector2i(640, d.height)})
				p.VertexRGBA(at.x * 16, at.y * 16, 1, at.x * 16, (at.y + d.sample_below) * 16, 0x40, 0x60, 0x20, at.x ? 0x60 : 0x20);

			GIFRegPRIM prim = {};
			prim.PRIM = GS_TRIANGLELIST;
			prim.IIP = 1;
			prim.TME = d.sample_self;
			prim.FST = 1;
			prim.ABE = d.blend || d.keep_colour;
			const u32 before = m_device->m_draws;
			p.Send(*m_gs, prim);
			ASSERT_EQ(m_device->m_draws, before + 1) << "the draw never reached the backend";
		}

		/// The draw blends by the target's alpha in the blend unit, and finds it converted.
		void ExpectBlendReadsConvertedAlpha()
		{
			EXPECT_EQ(m_device->m_blend.src_factor, GSDevice::DST_ALPHA);
			EXPECT_EQ(m_device->m_blend.dst_factor, GSDevice::INV_DST_ALPHA);
			EXPECT_EQ(Device().m_conversions, 1u);
			EXPECT_TRUE(Device().m_drew_into_converted) << "the blend read half of the alpha";
		}

		/// The target is not marked as converted unless its texture was.
		void ExpectMarkIsTrue(const GSTextureCache::Target* t)
		{
			EXPECT_FALSE(t->m_rt_alpha_scale && !Device().IsConverted(t->m_texture)) << "marked as converted, and is not";
			EXPECT_EQ(m_device->m_ps.rta_correction, t->m_rt_alpha_scale ? 1u : 0u);
		}
	};

	TEST_F(GSTargetAlphaScale, ABlendOverTheWholeTargetReadsConvertedAlpha)
	{
		GSTextureCache::Target* const t = PlainTarget();
		ASSERT_NE(t, nullptr);
		Draw d;
		d.blend = true;
		Send(d);
		ExpectBlendReadsConvertedAlpha();
		EXPECT_TRUE(t->m_rt_alpha_scale);

		// It is converted now, and the next blend takes it as it is.
		Send(d);
		EXPECT_EQ(Device().m_conversions, 1u);
		EXPECT_TRUE(Device().m_drew_into_converted);

		// The same blend over a target that is plain again: what the first one did is not remembered as done.
		ASSERT_EQ(PlainTarget(), t);
		Send(d);
		EXPECT_EQ(Device().m_conversions, 2u);
		EXPECT_TRUE(Device().m_drew_into_converted);
	}

	TEST_F(GSTargetAlphaScale, ABlendOverHalfTheTargetReadsConvertedAlpha)
	{
		ASSERT_NE(PlainTarget(), nullptr);
		Draw d;
		d.blend = true;
		d.height = 224;
		Send(d);
		ExpectBlendReadsConvertedAlpha();
	}

	// With the alpha write masked the old alpha also stays in the target after the draw.
	TEST_F(GSTargetAlphaScale, ABlendThatKeepsTheAlphaConvertsIt)
	{
		GSTextureCache::Target* const t = PlainTarget();
		ASSERT_NE(t, nullptr);
		Draw d;
		d.blend = true;
		d.fbmsk = 0xFF000000;
		Send(d);
		ExpectBlendReadsConvertedAlpha();
		ExpectMarkIsTrue(t);
	}

	// A draw that samples its own target takes a copy of it first, and the copy holds the alpha as the target held it
	// then.
	TEST_F(GSTargetAlphaScale, ABlendThatSamplesItsOwnTargetReadsTheCopysAlphaAsItIs)
	{
		for (const int height : {448, 224})
		{
			SCOPED_TRACE(height);
			ASSERT_NE(PlainTarget(), nullptr);
			Device().m_conversions = 0;
			Draw d;
			d.blend = true;
			d.sample_self = true;
			d.height = height;
			Send(d);
			ExpectBlendReadsConvertedAlpha();
			EXPECT_FALSE(Device().m_sampled_converted);
			EXPECT_EQ(m_device->m_ps.rta_source_correction, 0u) << "the texture's alpha is halved";
		}
	}

	// The upper half drawn from the lower half needs no copy: the target itself is the texture. When the blend converts it,
	// the converted one is.
	TEST_F(GSTargetAlphaScale, ABlendThatSamplesItsOwnTargetInPlaceReadsTheConvertedTarget)
	{
		GSTextureCache::Target* const t = PlainTarget();
		ASSERT_NE(t, nullptr);
		Draw d;
		d.blend = true;
		d.sample_self = true;
		d.height = 224;
		d.sample_below = 224;
		Send(d);
		ExpectBlendReadsConvertedAlpha();
		EXPECT_TRUE(Device().m_sampled_target) << "the draw samples a texture that was given back";
		EXPECT_EQ(m_device->m_ps.rta_source_correction, 1u) << "the texture's alpha is doubled";

		// Converted already: the same draw again finds nothing to convert.
		Send(d);
		EXPECT_EQ(Device().m_conversions, 1u);
		EXPECT_TRUE(Device().m_sampled_target);
		EXPECT_EQ(m_device->m_ps.rta_source_correction, 1u);
	}

	// A draw that writes every pixel's alpha writes it converted, and the target needs no conversion.
	TEST_F(GSTargetAlphaScale, ADrawThatReplacesEveryAlphaMarksTheTarget)
	{
		for (const bool keep_colour : {false, true})
		{
			SCOPED_TRACE(keep_colour ? "alpha only" : "colour and alpha");
			GSTextureCache::Target* const t = PlainTarget();
			ASSERT_NE(t, nullptr);
			Draw d;
			d.keep_colour = keep_colour;
			Send(d);
			EXPECT_TRUE(t->m_rt_alpha_scale);
			EXPECT_EQ(m_device->m_ps.rta_correction, 1u);
			EXPECT_EQ(Device().m_conversions, 0u);
		}
	}

	// A draw that leaves some of the old alpha in place does not mark the target as converted.
	TEST_F(GSTargetAlphaScale, ADrawThatLeavesSomeAlphaDoesNotMarkTheTarget)
	{
		const std::pair<const char*, Draw> draws[] = {
			{"every other row", {.scanmsk = 2}},
			{"the other rows", {.scanmsk = 3}},
			{"alpha only, every other row", {.keep_colour = true, .scanmsk = 2}},
			{"alpha only, every other row, failed pixels write the frame", {.keep_colour = true, .scanmsk = 2, .afail = AFAIL_FB_ONLY}},
			{"depth test", {.ztst = ZTST_GEQUAL}},
			{"alpha masked", {.fbmsk = 0xFF000000}},
			{"half of the target", {.height = 224}},
			{"alpha test", {.alpha_test = true}},
			{"alpha only, alpha test", {.keep_colour = true, .alpha_test = true}},
			{"destination alpha test", {.date = true}},
			{"alpha only, destination alpha test", {.keep_colour = true, .date = true}},
		};
		for (const auto& [name, d] : draws)
		{
			SCOPED_TRACE(name);
			GSTextureCache::Target* const t = PlainTarget();
			ASSERT_NE(t, nullptr);
			Send(d);
			ExpectMarkIsTrue(t);
		}
	}
} // namespace

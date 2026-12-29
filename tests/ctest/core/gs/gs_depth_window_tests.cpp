// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A 32-bit depth buffer that counts from a base (GSDepthWindow.h). First the choice of the base by itself, then what the
// renderer hands the device: depths a float32 can tell apart, and plain depth for anything but a depth test.

#include "gs_hw_draw_harness.h"

#include "GS/Renderers/HW/GSDepthWindow.h"

using namespace GSHWDrawHarness;

namespace
{
	/// The base after two frames that drew `lo` to `hi`.
	u32 BaseAfter(u32 lo, u32 hi)
	{
		GSDepthWindow w;
		for (int i = 0; i < 2; i++)
		{
			w.Add(lo, hi);
			w.Clear();
		}
		return w.Base();
	}

	/// Whether a float32 holds every whole number up to `z` exactly.
	bool Exact(u32 z) { return z <= (1u << 24); }
} // namespace

TEST(GSDepthWindow, NarrowBandsGetABaseThatMakesThemExact)
{
	// Crash Twinsanity and The King of Fighters 2002 UM, as their dumps draw them.
	for (const auto& [lo, hi] : {std::pair<u32, u32>{0xfffc8b05, 0xfffd6e65}, {0xffff8439, 0xffffb8a1}})
	{
		const u32 base = BaseAfter(lo, hi);
		ASSERT_NE(base, 0u);
		EXPECT_GE(lo - base, GSDepthWindow::MARGIN);
		EXPECT_TRUE(Exact(hi - base));
	}
}

TEST(GSDepthWindow, ShoxKeepsTheLogoAndTheBarrierApart)
{
	const u32 base = BaseAfter(0x3ffff5b4, 0x40800000);
	const u32 barrier = 1073798773, logo = 1073798822;
	EXPECT_EQ(static_cast<float>(barrier), static_cast<float>(logo)); // the bug
	EXPECT_EQ(static_cast<float>(logo - base) - static_cast<float>(barrier - base), 49.0f);
}

TEST(GSDepthWindow, NoBaseWhereItWouldNotHelp)
{
	EXPECT_EQ(BaseAfter(0, 0xffffff), 0u); // a 24-bit range
	EXPECT_EQ(BaseAfter(1, 0xffffffff), 0u); // all of it
	EXPECT_EQ(BaseAfter(0x01644104, 0xffffffff), 0u); // Battlefield 2: wide
	EXPECT_EQ(BaseAfter(0xffffffff, 0xffffffff), 0u); // one depth only: a flat overlay
	EXPECT_EQ(GSDepthWindow().Base(), 0u); // nothing drawn yet
}

TEST(GSDepthWindow, TheLastTwoFramesBothCount)
{
	GSDepthWindow w;
	w.Add(0x40000000, 0x40100000);
	w.Clear();
	w.Add(0x41000000, 0x41100000);
	w.Clear();
	EXPECT_LT(w.Base(), 0x40000000u);
	EXPECT_NE(w.Base(), 0u);
	// Clears with nothing drawn between them change nothing.
	const u32 base = w.Base();
	w.Clear();
	w.Clear();
	EXPECT_EQ(w.Base(), base);
	// One frame that goes down to 0 takes the base away.
	w.Add(0, 0x41100000);
	w.Clear();
	EXPECT_EQ(w.Base(), 0u);
}

namespace
{
	class DepthBaseDevice final : public CaptureDevice
	{
	public:
		std::vector<std::pair<const GSTexture*, u32>> m_copied; ///< copies made without the base: of what, and its base
		const GSTexture* m_ds = nullptr;
		u32 m_draw_base = 0;
		const GSTexture* m_tex = nullptr;
		u32 m_tex_base = 0;

		void DoRenderHW(GSHWDrawConfig& config) override
		{
			CaptureDevice::DoRenderHW(config);
			m_ds = config.ds;
			m_draw_base = config.ds ? config.ds->GetDepthBase() : 0;
			m_tex = config.tex;
			m_tex_base = config.tex ? config.tex->GetDepthBase() : 0;
			if (config.ds)
				config.ds->SetState(GSTexture::State::Dirty);
			if (config.rt)
				config.rt->SetState(GSTexture::State::Dirty);
		}

	protected:
		void DoCopyDepthWithoutBase(GSTexture* sTex, GSTexture* dTex, u32 base) override
		{
			m_copied.emplace_back(sTex, base);
			dTex->SetState(GSTexture::State::Dirty);
		}
	};

	class GSDepthBase : public Fixture
	{
	protected:
		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<DepthBaseDevice>(); }
		DepthBaseDevice* Dev() { return static_cast<DepthBaseDevice*>(m_device); }

		void Up(bool feature = true)
		{
			GSConfig.UpscaleMultiplier = 1.0f;
			BringUp();
			m_device->MutableFeatures().depth_base = feature;
		}

		/// A triangle that tests GEQUAL and writes depth in a Z32 buffer.
		void Draw(u32 z0, u32 z1, u32 z2, u32 zpsm = PSMZ32, bool textured_by_depth = false)
		{
			Packet p;
			Environment(p, 0, PSMCT32);
			if (textured_by_depth)
				Texture(p, ZBP * GS_BLOCKS_PER_PAGE, PSMZ32);
			GIFReg r = {};
			r.ZBUF.ZBP = textured_by_depth ? 0x180 : ZBP;
			r.ZBUF.PSM = zpsm;
			p.Reg(GIF_A_D_REG_ZBUF_1, r);
			r.U64 = 0;
			r.TEST.ZTE = 1;
			r.TEST.ZTST = ZTST_GEQUAL;
			p.Reg(GIF_A_D_REG_TEST_1, r);
			p.Vertex(10 * 16, 16 * 16, z0, 0, 0);
			p.Vertex(200 * 16, 20 * 16, z1, 190 * 16, 0);
			p.Vertex(30 * 16, 180 * 16, z2, 0, 160 * 16);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_TRIANGLELIST;
			prim.TME = textured_by_depth;
			prim.FST = textured_by_depth;
			p.Send(*m_gs, prim);
		}

		GSTexture* Depth()
		{
			for (GSTextureCache::Target* t : g_texture_cache->GetDst(GSTextureCache::DepthStencil))
			{
				if (t->m_TEX0.TBP0 == ZBP * GS_BLOCKS_PER_PAGE)
					return t->m_texture;
			}
			return nullptr;
		}

		void Clear() { g_gs_device->ClearDepth(Depth(), 0.0f); }

		/// One frame of Shox's depths, then the clear of the next.
		void Learn()
		{
			Draw(0x3ffff5b4, 0x40000100, 0x40800000);
			ASSERT_NE(Depth(), nullptr);
			Clear();
		}

		static constexpr u32 ZBP = 0x100;
	};
} // namespace

TEST_F(GSDepthBase, DepthsReachTheDeviceExact)
{
	Up();
	Learn();
	Draw(1073798773, 1073798822, 1073798823);
	const u32 base = Dev()->m_draw_base;
	ASSERT_NE(base, 0u);
	ASSERT_EQ(m_device->m_verts.size(), 3u);
	EXPECT_EQ(m_device->m_verts[0].XYZ.Z, 1073798773 - base);
	EXPECT_EQ(m_device->m_verts[1].XYZ.Z, 1073798822 - base);
	EXPECT_LT(static_cast<float>(m_device->m_verts[1].XYZ.Z), static_cast<float>(m_device->m_verts[2].XYZ.Z));
	EXPECT_TRUE(Dev()->m_copied.empty());
}

// Shox's depth target is thrown away and made again every frame.
TEST_F(GSDepthBase, TheRangeOutlivesTheTarget)
{
	Up();
	Learn();
	g_texture_cache->InvalidateVideoMemType(GSTextureCache::DepthStencil, ZBP * GS_BLOCKS_PER_PAGE);
	ASSERT_EQ(Depth(), nullptr);
	Draw(1073798773, 1073798822, 1073798823);
	EXPECT_NE(Dev()->m_draw_base, 0u);
}

TEST_F(GSDepthBase, OrdinaryDepthsAreLeftAlone)
{
	Up();
	for (int frame = 0; frame < 3; frame++)
	{
		Draw(0x1000, 0x20000, 0xffffff);
		EXPECT_EQ(Dev()->m_draw_base, 0u);
		EXPECT_EQ(m_device->m_verts[2].XYZ.Z, 0xffffffu);
		Clear();
	}
}

TEST_F(GSDepthBase, ADeviceThatCannotTakeItOutGetsNone)
{
	Up(false);
	Learn();
	Draw(1073798773, 1073798822, 1073798823);
	EXPECT_EQ(Dev()->m_draw_base, 0u);
	EXPECT_EQ(m_device->m_verts[0].XYZ.Z, 1073798773u);
}

TEST_F(GSDepthBase, ADrawBelowTheBaseGetsPlainDepth)
{
	Up();
	Learn();
	Draw(1073798773, 1073798822, 1073798823);
	const u32 base = Dev()->m_draw_base;
	ASSERT_NE(base, 0u);
	Draw(0x100, 0x40000000, 0x40000000);
	ASSERT_EQ(Dev()->m_copied.size(), 1u);
	EXPECT_EQ(Dev()->m_copied[0], (std::pair<const GSTexture*, u32>(Depth(), base)));
	EXPECT_EQ(Dev()->m_draw_base, 0u);
	EXPECT_EQ(m_device->m_verts[0].XYZ.Z, 0x100u);

	// And stays without one for a while, so that it does not come and go every frame.
	for (u32 frame = 1; frame < GSDepthWindow::PAUSE; frame++)
	{
		Clear();
		Draw(1073798773, 1073798822, 1073798823);
		ASSERT_EQ(Dev()->m_draw_base, 0u) << frame;
	}
	Clear();
	Draw(1073798773, 1073798822, 1073798823);
	EXPECT_NE(Dev()->m_draw_base, 0u);
}

// Depth 0 drawn flat, as a game's partial clear does, is 0 in the buffer whatever the base.
TEST_F(GSDepthBase, AFlatZeroKeepsTheBase)
{
	Up();
	Learn();
	Draw(1073798773, 1073798822, 1073798823);
	const u32 base = Dev()->m_draw_base;
	Draw(0, 0, 0);
	EXPECT_TRUE(Dev()->m_copied.empty());
	EXPECT_EQ(Depth()->GetDepthBase(), base);
	EXPECT_EQ(m_device->m_verts[0].XYZ.Z, 0u);
}

// The buffer keeps its base, so that a later pass over the same triangles still finds equal depths.
TEST_F(GSDepthBase, DepthReadAsATextureIsAPlainCopy)
{
	Up();
	Learn();
	Draw(1073798773, 1073798822, 1073798823);
	const u32 base = Dev()->m_draw_base;
	ASSERT_NE(base, 0u);
	Draw(0x40000000, 0x40000100, 0x40000200, PSMZ32, true);
	ASSERT_EQ(Dev()->m_copied.size(), 1u);
	EXPECT_EQ(Dev()->m_copied[0], (std::pair<const GSTexture*, u32>(Depth(), base)));
	ASSERT_NE(Dev()->m_tex, nullptr);
	EXPECT_NE(Dev()->m_tex, Depth());
	EXPECT_EQ(Dev()->m_tex_base, 0u);
	EXPECT_EQ(Depth()->GetDepthBase(), base);
}

TEST_F(GSDepthBase, ABufferSampledManyTimesAFrameGoesWithout)
{
	Up();
	Learn();
	Draw(1073798773, 1073798822, 1073798823);
	ASSERT_NE(Depth()->GetDepthBase(), 0u);
	for (u32 i = 0; i <= GSDepthWindow::MAX_SAMPLED; i++)
		Draw(0x40000000, 0x40000100, 0x40000200, PSMZ32, true);
	Clear();
	Draw(1073798773, 1073798822, 1073798823);
	EXPECT_EQ(Dev()->m_draw_base, 0u);
}

TEST_F(GSDepthBase, ATwentyFourBitDrawGetsPlainDepth)
{
	Up();
	Learn();
	Draw(1073798773, 1073798822, 1073798823);
	ASSERT_NE(Dev()->m_draw_base, 0u);
	Draw(0x1000, 0x2000, 0x3000, PSMZ24);
	EXPECT_EQ(Dev()->m_draw_base, 0u);
	EXPECT_EQ(m_device->m_verts[0].XYZ.Z, 0x1000u);
}

TEST_F(GSDepthBase, ADepthCopyTakesTheBaseAlong)
{
	Up();
	Learn();
	Draw(1073798773, 1073798822, 1073798823);
	GSTexture* const ds = Depth();
	const u32 base = ds->GetDepthBase();
	ASSERT_NE(base, 0u);
	GSTexture* const copy = g_gs_device->CreateDepthStencil(ds->GetSize(), false);
	g_gs_device->CopyRect(ds, copy, ds->GetRect(), 0, 0);
	EXPECT_EQ(copy->GetDepthBase(), base);
	EXPECT_EQ(ds->GetDepthBase(), base);
	EXPECT_TRUE(Dev()->m_copied.empty());

	// A buffer that already holds plain depth is given plain depth, and the source keeps its base.
	GSTexture* const plain = g_gs_device->CreateDepthStencil(ds->GetSize(), false);
	plain->SetState(GSTexture::State::Dirty);
	g_gs_device->CopyRect(ds, plain, ds->GetRect(), 0, 0);
	EXPECT_EQ(ds->GetDepthBase(), base);
	EXPECT_EQ(plain->GetDepthBase(), 0u);
	EXPECT_EQ(Dev()->m_copied.size(), 1u);

	g_gs_device->Recycle(copy);
	g_gs_device->Recycle(plain);
}

// A draw that tests depth in its shader reads a colour copy of the buffer. Its own depths are relative to the base.
TEST_F(GSDepthBase, TheColourCopyForAShaderTestHasTheSameBase)
{
	Up();
	Learn();
	Draw(1073798773, 1073798822, 1073798823);
	GSTexture* const ds = Depth();
	const u32 base = ds->GetDepthBase();
	ASSERT_NE(base, 0u);
	g_gs_device->BeginDSAsRT(ds, ds->GetRect());
	EXPECT_TRUE(Dev()->m_copied.empty());
	EXPECT_EQ(ds->GetDepthBase(), base);
	g_gs_device->EndDSAsRT();
}

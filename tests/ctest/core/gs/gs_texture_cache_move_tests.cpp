// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Pins that a GS->GS move into an existing render target stays on the GPU when the moved block is
// wider than that target's texture but still inside the destination buffer width.
//
// A game that first moves a small block to some address gets a target sized for that block. When
// it later moves a wider block to the same address, the texture cache has to grow the target. It
// used to grow it only in height, so a wider block made GSTextureCache::Move refuse. The renderer
// then did the move on the CPU, which reads the source target back and waits for the GPU.
//
// Also pins that a target is not grown under a draw the render pass scheduler still holds back: the
// old texture stays until that draw has sampled it.

#include "gs_hw_draw_harness.h"

#include "GS/Renderers/HW/GSTextureCache.h"

#include <optional>
#include <set>

using namespace GSHWDrawHarness;

namespace
{
	// A 1280x448 16-bit frame (buffer width 20) and a 128-wide scratch buffer after it.
	constexpr u32 kSceneBP = 0x8c0;
	constexpr u32 kSceneBW = 20;
	constexpr int kSceneW = 1280;
	constexpr int kSceneH = 448;
	constexpr u32 kScratchBP = 0x3fbd;
	constexpr u32 kScratchBW = 2;

	class GSTextureCacheMove : public Fixture
	{
	protected:
		// One untextured sprite over the whole scene, so a target exists at kSceneBP.
		void DrawScene() { DrawSprite(kSceneBP, kSceneBW, kSceneW, kSceneH); }

		// A sprite over the top left w x h pixels of the 16-bit frame at bp: one colour, or the 64x32 texture at tbp.
		void DrawSprite(u32 bp, u32 bw, int w, int h, std::optional<u32> tbp = std::nullopt)
		{
			Packet p;
			GIFReg r = {};

			r.U64 = 0;
			p.Reg(GIF_A_D_REG_XYOFFSET_1, r);

			r.U64 = 0;
			r.SCISSOR.SCAX1 = w - 1;
			r.SCISSOR.SCAY1 = h - 1;
			p.Reg(GIF_A_D_REG_SCISSOR_1, r);

			r.U64 = 0;
			r.FRAME.FBP = bp / 32;
			r.FRAME.FBW = bw;
			r.FRAME.PSM = PSMCT16;
			p.Reg(GIF_A_D_REG_FRAME_1, r);

			r.U64 = 0;
			r.ZBUF.ZBP = 0x100;
			r.ZBUF.PSM = PSMZ16;
			r.ZBUF.ZMSK = 1;
			p.Reg(GIF_A_D_REG_ZBUF_1, r);

			r.U64 = 0;
			r.TEST.ZTE = 1;
			r.TEST.ZTST = ZTST_ALWAYS;
			p.Reg(GIF_A_D_REG_TEST_1, r);

			r.U64 = 0;
			r.PRMODECONT.AC = 1;
			p.Reg(GIF_A_D_REG_PRMODECONT, r);

			r.U64 = 0;
			r.RGBAQ.R = 0x40;
			r.RGBAQ.G = 0x60;
			r.RGBAQ.B = 0x20;
			r.RGBAQ.A = 0x80;
			r.RGBAQ.Q = 1.0f;
			p.Reg(GIF_A_D_REG_RGBAQ, r);

			if (tbp)
			{
				r.U64 = 0;
				r.TEX0.TBP0 = *tbp;
				r.TEX0.TBW = 1;
				r.TEX0.PSM = PSMCT16;
				r.TEX0.TW = 6;
				r.TEX0.TH = 5;
				r.TEX0.TCC = 1;
				r.TEX0.TFX = TFX_DECAL;
				p.Reg(GIF_A_D_REG_TEX0_1, r);
			}

			p.Vertex(0, 0, 0, 0, 0);
			p.Vertex(w << 4, h << 4, 0, w << 4, h << 4);

			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			prim.TME = tbp.has_value();
			prim.FST = 1;
			p.Send(*m_gs, prim);
		}

		bool MoveFromScene(int sx, int sy, int w, int h)
		{
			return g_texture_cache->Move(kSceneBP, kSceneBW, PSMCT16, sx, sy, kScratchBP, kScratchBW, PSMCT16, 0, 0, w, h);
		}

		GSTextureCache::Target* Scratch()
		{
			return g_texture_cache->GetExactTarget(kScratchBP, kScratchBW, GSTextureCache::RenderTarget, kScratchBP);
		}

		void WiderMoveStaysOnTheGPU()
		{
			BringUp();
			DrawScene();
			ASSERT_NE(g_texture_cache->GetExactTarget(kSceneBP, kSceneBW, GSTextureCache::RenderTarget, kSceneBP), nullptr);

			// The first move creates the scratch target, sized for a 40x20 block.
			ASSERT_TRUE(MoveFromScene(1170, 412, 40, 20));
			GSTextureCache::Target* const scratch = Scratch();
			ASSERT_NE(scratch, nullptr);
			const float scale = scratch->m_scale;
			ASSERT_LT(scratch->m_texture->GetWidth(), static_cast<int>(68 * scale));

			// 68 pixels is wider than that texture but inside the buffer width of 128.
			EXPECT_TRUE(MoveFromScene(1169, 412, 68, 34));

			GSTextureCache::Target* const grown = Scratch();
			ASSERT_NE(grown, nullptr);
			EXPECT_GE(grown->m_texture->GetWidth(), static_cast<int>(68 * scale));
			EXPECT_GE(grown->m_texture->GetHeight(), static_cast<int>(34 * scale));
		}
	};

	TEST_F(GSTextureCacheMove, WiderBlockGrowsTheTargetAtNativeScale)
	{
		GSConfig.UpscaleMultiplier = 1.0f;
		WiderMoveStaysOnTheGPU();
	}

	TEST_F(GSTextureCacheMove, WiderBlockGrowsTheTargetUpscaled)
	{
		GSConfig.UpscaleMultiplier = 2.0f;
		WiderMoveStaysOnTheGPU();
	}

	// The move must not grow a target past its buffer width: that block belongs to other memory.
	TEST_F(GSTextureCacheMove, BlockWiderThanTheBufferIsRefused)
	{
		BringUp();
		DrawScene();
		ASSERT_TRUE(MoveFromScene(1170, 412, 40, 20));
		GSTextureCache::Target* const scratch = Scratch();
		ASSERT_NE(scratch, nullptr);
		const int width_before = scratch->m_texture->GetWidth();

		EXPECT_FALSE(MoveFromScene(1000, 100, 160, 34));
		ASSERT_EQ(Scratch(), scratch);
		EXPECT_EQ(scratch->m_texture->GetWidth(), width_before);
	}

	/// A texture that takes itself off the device's list of live ones when it is deleted.
	class LiveTexture final : public GSTexture
	{
	public:
		LiveTexture(Usage usage, int width, int height, int levels, Format format, std::set<const GSTexture*>& live)
			: m_live(live)
		{
			m_usage = usage;
			m_size = GSVector2i(width, height);
			m_mipmap_levels = levels;
			m_format = format;
			m_live.insert(this);
		}
		~LiveTexture() override { m_live.erase(this); }

		void* GetNativeHandle() const override { return nullptr; }
		void Unmap() override {}
		void GenerateMipmap() override {}
#ifdef PCSX2_DEVBUILD
		void SetDebugName(std::string_view) override {}
#endif

	protected:
		bool DoUpdate(const GSVector4i&, const void*, int, int) override { return true; }
		bool DoMap(GSMap&, const GSVector4i*, int) override { return false; }

	private:
		std::set<const GSTexture*>& m_live;
	};

	class LiveTextureDevice final : public CaptureDevice
	{
	public:
		struct Drawn
		{
			const GSTexture* tex;
			bool alive;
		};
		std::vector<Drawn> drawn;

		void DoRenderHW(GSHWDrawConfig& config) override
		{
			drawn.push_back({config.tex, m_live.contains(config.tex)});
			CaptureDevice::DoRenderHW(config);
		}

		bool IsLive(const GSTexture* tex) const { return m_live.contains(tex); }

	protected:
		GSTexture* CreateSurface(GSTexture::Usage usage, int width, int height, int levels, GSTexture::Format format) override
		{
			return new LiveTexture(usage, width, height, levels, format, m_live);
		}

	private:
		std::set<const GSTexture*> m_live;
	};

	class GSTextureCacheMoveHeldDraws : public GSTextureCacheMove
	{
	protected:
		static constexpr u32 kSmallBP = 0x3000;
		static constexpr u32 kFrameBP = 0x3400;

		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<LiveTextureDevice>(); }
		LiveTextureDevice& Device() { return *static_cast<LiveTextureDevice*>(m_device); }

		/// A target of one page at kSmallBP that a one-colour sprite has cleared.
		GSTextureCache::Target* ClearedTarget()
		{
			DrawSprite(kSmallBP, 1, 64, 64);
			GSTextureCache::Target* const t = g_texture_cache->GetExactTarget(kSmallBP, 1, GSTextureCache::RenderTarget, kSmallBP);
			EXPECT_TRUE(t && t->m_texture->GetState() == GSTexture::State::Cleared);
			return t;
		}
	};

	// Growing a cleared target copies nothing, so no copy draws the queue before the old texture goes.
	TEST_F(GSTextureCacheMoveHeldDraws, ADrawThatSamplesTheTargetIsDrawnBeforeItsTextureIsDeleted)
	{
		GSConfig.CoalesceRenderPasses = true;
		BringUp();
		DrawScene();
		GSTextureCache::Target* const small = ClearedTarget();
		ASSERT_NE(small, nullptr);
		const GSTexture* const old_texture = small->m_texture;

		g_gs_device->FlushDeferredDraws();
		Device().drawn.clear();
		DrawSprite(kFrameBP, 1, 64, 32, kSmallBP);
		ASSERT_TRUE(Device().drawn.empty()) << "the draw was not held back";

		ASSERT_TRUE(g_texture_cache->Move(kSceneBP, kSceneBW, PSMCT16, 0, 0, kSmallBP, 1, PSMCT16, 0, 0, 64, 300));
		ASSERT_NE(small->m_texture, old_texture);
		EXPECT_FALSE(Device().IsLive(old_texture));
		g_gs_device->FlushDeferredDraws();
		ASSERT_EQ(Device().drawn.size(), 1u);
		EXPECT_EQ(Device().drawn[0].tex, old_texture);
		EXPECT_TRUE(Device().drawn[0].alive) << "the held draw sampled a deleted texture";
	}

	// Draws that do not use the texture stay together in the queue.
	TEST_F(GSTextureCacheMoveHeldDraws, ADrawThatDoesNotSampleTheTargetStaysHeld)
	{
		GSConfig.CoalesceRenderPasses = true;
		BringUp();
		GSTextureCache::Target* const small = ClearedTarget();
		ASSERT_NE(small, nullptr);
		const GSTexture* const old_texture = small->m_texture;

		g_gs_device->FlushDeferredDraws();
		Device().drawn.clear();
		DrawSprite(kFrameBP, 1, 64, 32, 0x3800);
		ASSERT_TRUE(Device().drawn.empty()) << "the draw was not held back";

		ASSERT_TRUE(small->ResizeTexture(64, 320, false));
		EXPECT_FALSE(Device().IsLive(old_texture));
		EXPECT_TRUE(Device().drawn.empty());
	}
} // namespace

// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A GSRendererHW on the deviceless None backend, fed GIF packets through the renderer's own parser,
// with the last draw's GSHWDrawConfig kept for the test to read. No graphics API is touched: the
// texture cache hands out RAM-backed stub textures and every CPU-side pass runs for real.
//
// The same bring-up as gs_sprite_pass_order_tests.cpp, shared so a test that needs to see what the
// backend is handed does not have to copy it. Tests using it ride gs_vertex_tests, which links
// StubHost.cpp and the whole PCSX2 library.

#pragma once

#include <gtest/gtest.h>

#include "GS/GS.h"
#include "GS/GSState.h"
#include "GS/Renderers/Common/GSRenderer.h"
#include "GS/Renderers/HW/GSRendererHW.h"
#include "GS/Renderers/Null/GSDeviceNone.h"

#include <cstring>
#include <memory>
#include <set>
#include <vector>

namespace GSHWDrawHarness
{
	/// A GIF packet under construction: A+D register writes, then PACKED vertex records. The
	/// vertex records are {UV, XYZ2}, or {STQ, XYZ2} if built with VertexST(); a primitive without a
	/// texture ignores the UV.
	class Packet
	{
	public:
		void Reg(u8 addr, const GIFReg& r)
		{
			GIFPackedReg packed = {};
			packed.A_D.DATA = r.U64;
			packed.A_D.ADDR = addr;
			m_regs.push_back(packed);
		}

		// Positions and UVs are raw 1/16 units, which is how the vertex buffer holds them.
		void Vertex(int x, int y, u32 z, int u, int v)
		{
			GIFPackedReg uv = {};
			uv.U32[0] = static_cast<u32>(u);
			uv.U32[1] = static_cast<u32>(v);
			m_verts.push_back(uv);

			GIFPackedReg xyz = {};
			xyz.U32[0] = static_cast<u32>(x);
			xyz.U32[1] = static_cast<u32>(y);
			xyz.U32[2] = z;
			m_verts.push_back(xyz);
		}

		// A vertex with its own colour: {RGBAQ, UV, XYZ2}. A strip whose alpha varies from vertex to
		// vertex keeps the blend's As per fragment, where a flat alpha is turned into the fixed factor.
		void VertexRGBA(int x, int y, u32 z, int u, int v, u8 r, u8 g, u8 b, u8 a)
		{
			GIFPackedReg rgba = {};
			rgba.U32[0] = r;
			rgba.U32[1] = g;
			rgba.U32[2] = b;
			rgba.U32[3] = a;
			m_verts.push_back(rgba);
			m_rgba = true;

			Vertex(x, y, z, u, v);
		}

		// S, T and Q as floats. A packed STQ holds Q back for the next RGBAQ, and none follows, so the
		// vertex keeps the Q of the last RGBAQ written.
		void VertexST(int x, int y, u32 z, float s, float t, float q)
		{
			GIFPackedReg st = {};
			std::memcpy(&st.U32[0], &s, sizeof(s));
			std::memcpy(&st.U32[1], &t, sizeof(t));
			std::memcpy(&st.U32[2], &q, sizeof(q));
			m_verts.push_back(st);
			m_st = true;

			GIFPackedReg xyz = {};
			xyz.U32[0] = static_cast<u32>(x);
			xyz.U32[1] = static_cast<u32>(y);
			xyz.U32[2] = z;
			m_verts.push_back(xyz);
		}

		void Send(GSState& gs, const GIFRegPRIM& prim)
		{
			Queue(gs, prim);
			gs.FlushPrim(GS_INVALID);
		}

		/// Leaves the draw in the vertex buffer, as a GIF packet does: the next draw flushes it.
		void Queue(GSState& gs, const GIFRegPRIM& prim)
		{
			std::vector<GIFPackedReg> buf;

			if (!m_regs.empty())
			{
				GIFTag tag = {};
				tag.NLOOP = static_cast<u32>(m_regs.size());
				tag.EOP = m_verts.empty() ? 1 : 0;
				tag.FLG = GIF_FLG_PACKED;
				tag.NREG = 1;
				tag.REGS = GIF_REG_A_D;
				buf.push_back(AsPackedReg(tag));
				buf.insert(buf.end(), m_regs.begin(), m_regs.end());
			}

			if (!m_verts.empty())
			{
				GIFTag tag = {};
				const u32 regs_per_vertex = m_rgba ? 3 : 2;
				tag.NLOOP = static_cast<u32>(m_verts.size() / regs_per_vertex);
				tag.EOP = 1;
				tag.PRE = 1;
				tag.PRIM = static_cast<u32>(prim.U64 & 0x7FF);
				tag.FLG = GIF_FLG_PACKED;
				tag.NREG = regs_per_vertex;
				tag.REGS = m_rgba ?
					(static_cast<u64>(GIF_REG_RGBA) | (static_cast<u64>(GIF_REG_UV) << 4) | (static_cast<u64>(GIF_REG_XYZ2) << 8)) :
					(static_cast<u64>(m_st ? GIF_REG_STQ : GIF_REG_UV) | (static_cast<u64>(GIF_REG_XYZ2) << 4));
				buf.push_back(AsPackedReg(tag));
				buf.insert(buf.end(), m_verts.begin(), m_verts.end());
			}

			gs.Transfer<3>(reinterpret_cast<const u8*>(buf.data()), static_cast<u32>(buf.size()));
		}

	private:
		static GIFPackedReg AsPackedReg(const GIFTag& tag)
		{
			GIFPackedReg r = {};
			std::memcpy(&r, &tag, sizeof(r));
			return r;
		}

		std::vector<GIFPackedReg> m_regs;
		std::vector<GIFPackedReg> m_verts;
		bool m_st = false;
		bool m_rgba = false;
	};

	/// The None backend with the last submitted draw kept. Not final: a test that needs to see more of
	/// what the device is handed derives from it and returns the derived device from
	/// Fixture::NewDevice().
	class CaptureDevice : public GSDeviceNone
	{
	public:
		void DoRenderHW(GSHWDrawConfig& config) override
		{
			m_draws++;
			m_verts.assign(config.verts, config.verts + config.nverts);
			m_cb_ps = config.cb_ps;
			m_cb_vs = config.cb_vs;
			m_ps = config.ps;
			m_topology = config.topology;
			m_destination_alpha = config.destination_alpha;
			m_require_one_barrier = config.require_one_barrier;
			m_require_full_barrier = config.require_full_barrier;
			m_blend = config.blend;
			m_blend_multi_pass = config.blend_multi_pass;
			m_colormask = config.colormask;
			m_depth = config.depth;
			m_alpha_test = config.alpha_test;
			m_logic_op_split = config.logic_op_split;
			m_date_copy = config.date_copy;
		}

		/// The feature bits the renderer reads per draw, for a test that puts the device on a road
		/// the None profile does not describe. Set after BringUp().
		FeatureSupport& MutableFeatures() { return m_features; }

		// What the device claims to be. The back thread only engages behind a Vulkan device, so a
		// test that needs the pipelined front parser has this say Vulkan.
		RenderAPI GetRenderAPI() const override { return m_api; }

		RenderAPI m_api = RenderAPI::None;
		u32 m_draws = 0;
		std::vector<GSVertex> m_verts;
		GSHWDrawConfig::PSConstantBuffer m_cb_ps;
		GSHWDrawConfig::VSConstantBuffer m_cb_vs;
		GSHWDrawConfig::PSSelector m_ps;
		GSHWDrawConfig::Topology m_topology = GSHWDrawConfig::Topology::Triangle;
		GSHWDrawConfig::DestinationAlphaMode m_destination_alpha = GSHWDrawConfig::DestinationAlphaMode::Off;
		bool m_require_one_barrier = false;
		bool m_require_full_barrier = false;
		GSHWDrawConfig::BlendState m_blend;
		GSHWDrawConfig::BlendMultiPass m_blend_multi_pass = {};
		GSHWDrawConfig::ColorMaskSelector m_colormask;
		GSHWDrawConfig::DepthStencilSelector m_depth;
		GSHWDrawConfig::AlphaTestMode m_alpha_test = GSHWDrawConfig::AlphaTestMode::NONE;
		u32 m_logic_op_split = 0;
		u8 m_date_copy = 0;
	};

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

	/// Keeps, for every draw it is handed, its textures and whether they were still alive then. For a draw that was
	/// held back (GSConfig.CoalesceRenderPasses) that is when it is let go.
	class LiveTextureDevice final : public CaptureDevice
	{
	public:
		struct Drawn
		{
			const GSTexture* tex;
			const GSTexture* pal;
			bool tex_alive;
			bool pal_alive;
		};
		std::vector<Drawn> drawn;

		void DoRenderHW(GSHWDrawConfig& config) override
		{
			drawn.push_back({config.tex, config.pal, m_live.contains(config.tex), m_live.contains(config.pal)});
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

	class Renderer final : public GSRendererHW
	{
	};

	class Fixture : public ::testing::Test
	{
	protected:
		void SetUp() override
		{
			m_saved_config = GSConfig;

			// The renderer reads GSConfig in its constructor, so a test that wants a different value
			// sets it before calling BringUp().
			GSConfig.Renderer = GSRendererType::VK;
			GSConfig.UpscaleMultiplier = 2.0f;
			GSConfig.HWDownloadMode = GSHardwareDownloadMode::Disabled;
			GSConfig.BackThreadResolved = false;
			GSConfig.CoalesceRenderPasses = false; // so DoRenderHW runs inside the draw, not later
			GSConfig.UserHacks_MergePPSprite = false;
			GSConfig.UserHacks_AlignSpriteX = false;
			GSConfig.UserHacks_RoundSprite = 0;
			GSConfig.UserHacks_HalfPixelOffset = GSHalfPixelOffset::Off;
			GSConfig.UserHacks_AutoFlush = GSHWAutoFlushLevel::Disabled;
			GSConfig.UserHacks_ForceEvenSpritePosition = false;
			GSConfig.UserHacks_DrawBuffering = false;
			GSConfig.Dithering = 0;
			GSConfig.HWMipmap = false;
		}

		virtual std::unique_ptr<CaptureDevice> NewDevice() { return std::make_unique<CaptureDevice>(); }

		void BringUp()
		{
			auto device = NewDevice();
			device->m_api = m_device_api;
			m_device = device.get();
			g_gs_device = std::move(device);
			ASSERT_TRUE(g_gs_device->Create(GSVSyncMode::Disabled, false));

			m_priv_regs = std::make_unique<GSPrivRegSet>();
			std::memset(m_priv_regs.get(), 0, sizeof(GSPrivRegSet));

			auto renderer = std::make_unique<Renderer>();
			m_gs = renderer.get();
			g_gs_renderer = std::move(renderer);

			// The texture cache reaches the renderer through the g_gs_renderer global rather than
			// through the object it is handed, so this one has to BE the installed renderer.
			ASSERT_EQ(GSRendererHW::GetInstance(), m_gs);

			g_gs_renderer->SetRegsMem(reinterpret_cast<u8*>(m_priv_regs.get()));
			g_gs_renderer->ResetPCRTC();
		}

		void TearDown() override
		{
			m_gs = nullptr;
			m_device = nullptr;
			if (g_gs_renderer)
			{
				g_gs_renderer->Destroy();
				g_gs_renderer.reset();
			}
			if (g_gs_device)
			{
				g_gs_device->Destroy();
				g_gs_device.reset();
			}
			GSConfig = m_saved_config;
		}

		/// A 640x448 frame at `fbp` with no depth test, no alpha test and no blending, and one
		/// vertex colour for the batch.
		static void Environment(Packet& p, u32 fbp, u32 frame_psm, u32 fbmask = 0)
		{
			GIFReg r = {};

			r.U64 = 0;
			p.Reg(GIF_A_D_REG_XYOFFSET_1, r);

			r.U64 = 0;
			r.SCISSOR.SCAX1 = 639;
			r.SCISSOR.SCAY1 = 447;
			p.Reg(GIF_A_D_REG_SCISSOR_1, r);

			r.U64 = 0;
			r.FRAME.FBP = fbp;
			r.FRAME.FBW = 10;
			r.FRAME.PSM = frame_psm;
			r.FRAME.FBMSK = fbmask;
			p.Reg(GIF_A_D_REG_FRAME_1, r);

			r.U64 = 0;
			r.ZBUF.ZBP = 0x100;
			r.ZBUF.PSM = PSMZ32;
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
			r.COLCLAMP.CLAMP = 1;
			p.Reg(GIF_A_D_REG_COLCLAMP, r);

			r.U64 = 0;
			r.RGBAQ.R = 0x40;
			r.RGBAQ.G = 0x60;
			r.RGBAQ.B = 0x20;
			r.RGBAQ.A = 0x80;
			r.RGBAQ.Q = 1.0f;
			p.Reg(GIF_A_D_REG_RGBAQ, r);
		}

		/// Nearest-neighbour sampling of a 512x512 texture at block `tbp`.
		static void Texture(Packet& p, u32 tbp, u32 tex_psm)
		{
			GIFReg r = {};

			r.U64 = 0;
			r.TEX0.TBP0 = tbp;
			r.TEX0.TBW = 8;
			r.TEX0.PSM = tex_psm;
			r.TEX0.TW = 9;
			r.TEX0.TH = 9;
			r.TEX0.TCC = 1;
			r.TEX0.TFX = TFX_DECAL;
			p.Reg(GIF_A_D_REG_TEX0_1, r);

			r.U64 = 0;
			p.Reg(GIF_A_D_REG_TEX1_1, r);

			r.U64 = 0;
			r.CLAMP.WMS = CLAMP_CLAMP;
			r.CLAMP.WMT = CLAMP_CLAMP;
			p.Reg(GIF_A_D_REG_CLAMP_1, r);
		}

		std::unique_ptr<GSPrivRegSet> m_priv_regs;
		Pcsx2Config::GSOptions m_saved_config;
		RenderAPI m_device_api = RenderAPI::None;
		Renderer* m_gs = nullptr;
		CaptureDevice* m_device = nullptr;
	};
} // namespace GSHWDrawHarness

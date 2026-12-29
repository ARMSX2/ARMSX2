// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// A game may clear a buffer again before anything has written to it. Local memory remembers which pages still hold the
// word a clear filled them with (GSLocalMemory::FillPage), so that the second clear writes nothing, and so that a depth
// target made over memory cleared to zero is not loaded from it.
//
// Both rest on one promise: a page that is known to hold a word holds it. The tests put every kind of writer between two
// clears and compare all of local memory with the same clears done pixel by pixel, and compare a target made over cleared
// memory with one that was loaded.

#include "gs_write_stamp_drivers.h"

#include "GS/GSXXH.h"
#include "GS/Renderers/HW/GSBurstMemo.h"
#include "GS/Renderers/HW/GSTextureCache.h"

#include <fmt/format.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <vector>

using namespace GSWriteStamps;

namespace
{
	constexpr u32 kAll = 0xFFFFFFFFu;
	constexpr u32 kLow24 = 0x00FFFFFFu;

	bool PageIs(const GSLocalMemory& mem, u32 page, u32 word, u32 bits)
	{
		const u32* const p = reinterpret_cast<const u32*>(mem.m_vm8 + page * GS_PAGE_SIZE);
		return std::all_of(p, p + GS_PAGE_SIZE / 4, [word, bits](u32 w) { return ((w ^ word) & bits) == 0; });
	}

	/// The pages that are known to hold a word they do not hold.
	std::vector<u32> WrongPages(const GSLocalMemory& mem)
	{
		std::vector<u32> pages;
		for (u32 page = 0; page < GS_MAX_PAGES; page++)
		{
			const auto [bits, word] = mem.KnownFill(page);
			if (!PageIs(mem, page, word, bits))
				pages.push_back(page);
		}
		return pages;
	}

	class GSPageFill : public ::testing::Test
	{
	protected:
		void SetUp() override
		{
			m_mem = std::make_unique<GSLocalMemory>();
			for (u32 i = 0; i < GSLocalMemory::m_vmsize / 4; i++)
				m_mem->vm32()[i] = static_cast<u32>(m_rng());
		}

		std::unique_ptr<GSLocalMemory> m_mem;
		std::mt19937_64 m_rng{20261224};
	};

	TEST_F(GSPageFill, AFreshMemoryIsNotKnownToHoldAnything)
	{
		GSLocalMemory fresh; // all zero, but no fill said so
		EXPECT_FALSE(fresh.PageHolds(0, 0, kAll));
		EXPECT_FALSE(fresh.PageHolds(511, 0, 1));
	}

	TEST_F(GSPageFill, TheSameFillAgainWritesNothing)
	{
		EXPECT_TRUE(m_mem->FillPage(7, 0x12345678, kAll));
		EXPECT_TRUE(PageIs(*m_mem, 7, 0x12345678, kAll));
		const u64 seq = m_mem->WriteSeq();
		EXPECT_FALSE(m_mem->FillPage(7, 0x12345678, kAll));
		EXPECT_FALSE(m_mem->FillPage(7, 0xFF345678, kLow24)); // the same in the bits it writes
		EXPECT_EQ(m_mem->WriteSeq(), seq);
	}

	TEST_F(GSPageFill, AFillOfOtherBitsIsWritten)
	{
		std::vector<u32> top(GS_PAGE_SIZE / 4);
		const u32* const p = m_mem->vm32() + 9 * (GS_PAGE_SIZE / 4);
		std::copy_n(p, top.size(), top.begin());

		// The top byte is not known after a 24-bit fill, and is what it was before.
		EXPECT_TRUE(m_mem->FillPage(9, 0, kLow24));
		EXPECT_TRUE(m_mem->PageHolds(9, 0, kLow24));
		EXPECT_FALSE(m_mem->PageHolds(9, 0, kAll));
		for (size_t i = 0; i < top.size(); i++)
			ASSERT_EQ(p[i], top[i] & 0xFF000000u);

		// Filled on its own, it is known beside the others.
		EXPECT_TRUE(m_mem->FillPage(9, 0x80000000u, 0xFF000000u));
		EXPECT_TRUE(m_mem->PageHolds(9, 0x80000000u, kAll));
		EXPECT_FALSE(m_mem->PageHolds(9, 0, kAll));
		EXPECT_TRUE(PageIs(*m_mem, 9, 0x80000000u, kAll));
		EXPECT_FALSE(m_mem->FillPage(9, 0x80000000u, kAll));
	}

	TEST_F(GSPageFill, AMarkOfThePageForgetsTheFill)
	{
		m_mem->FillPage(20, 0, kAll);
		m_mem->FillPage(21, 0, kAll);
		m_mem->MarkPageRangeWritten(20, 1);
		EXPECT_FALSE(m_mem->PageHolds(20, 0, kAll));
		EXPECT_TRUE(m_mem->PageHolds(21, 0, kAll));
		// Nor does a fill of some bits bring back what was known of the others.
		m_mem->FillPage(20, 0, kLow24);
		EXPECT_FALSE(m_mem->PageHolds(20, 0, kAll));

		m_mem->MarkAllPagesWritten();
		EXPECT_FALSE(m_mem->PageHolds(21, 0, kAll));
	}

	TEST_F(GSPageFill, ARectangleHoldsAWordIfEveryPageOfItDoes)
	{
		const GSOffset off = m_mem->GetOffset(510 * 32, 2, PSMCT32); // runs off the end of memory
		for (const u32 page : {510u, 511u, 0u, 1u})
		{
			EXPECT_FALSE(m_mem->PagesHold(off, GSVector4i(0, 0, 128, 64), 0, kAll)) << page;
			m_mem->FillPage(page, 0, kAll);
		}
		EXPECT_TRUE(m_mem->PagesHold(off, GSVector4i(0, 0, 128, 64), 0, kAll));
		EXPECT_TRUE(m_mem->PagesHold(off, GSVector4i(5, 5, 6, 6), 0, kAll));
		EXPECT_FALSE(m_mem->PagesHold(off, GSVector4i(0, 0, 128, 65), 0, kAll));
		EXPECT_FALSE(m_mem->PagesHold(off, GSVector4i(0, 0, 128, 64), 1, kAll));
		EXPECT_FALSE(m_mem->PagesHold(off, GSVector4i(0, 0, 0, 0), 0, kAll)) << "an empty rectangle has no page set";
	}

	// Fills, uploads, moves and readbacks at random over few pages, against a memory whose fills are always written.
	TEST_F(GSPageFill, RandomWritersLeaveWhatTheyWouldLeaveWithoutTheKnowledge)
	{
		GSLocalMemory naive;
		std::memcpy(naive.m_vm8, m_mem->m_vm8, GSLocalMemory::m_vmsize);
		constexpr u32 kPages = 12;
		constexpr u32 kFirst = GS_MAX_PAGES - 6;
		constexpr u32 kWords[] = {0, 0, 0x80000000u, 0x00FF00FFu, kAll};
		constexpr u32 kBits[] = {kAll, kAll, kLow24, 0xFF000000u, 0x80008000u, 0x7FFF7FFFu};
		constexpr u32 kPsms[] = {PSMCT32, PSMCT24, PSMCT16, PSMCT16S, PSMT8, PSMT4, PSMT8H, PSMT4HL, PSMT4HH, PSMZ32, PSMZ24, PSMZ16, PSMZ16S};
		const auto random = [this](u32 n) { return static_cast<u32>(m_rng() % n); };
		u32 skipped = 0, written = 0;
		std::vector<u8> data(64 * 64 * 4);

		for (int i = 0; i < 20000; i++)
		{
			const u32 bp = ((kFirst + random(kPages)) % GS_MAX_PAGES) * 32 + (random(4) ? 0 : random(32));
			const int x = random(2) ? 0 : static_cast<int>(random(64)), y = random(2) ? 0 : static_cast<int>(random(32));
			const int w = 1 + static_cast<int>(random(64)), h = 1 + static_cast<int>(random(32));
			const u32 op = random(16);
			if (op < 12)
			{
				const u32 page = (kFirst + random(kPages)) % GS_MAX_PAGES;
				const u32 word = kWords[random(std::size(kWords))], bits = kBits[random(std::size(kBits))];
				(m_mem->FillPage(page, word, bits) ? written : skipped)++;
				u32* const p = naive.vm32() + page * (GS_PAGE_SIZE / 4);
				for (u32 j = 0; j < GS_PAGE_SIZE / 4; j++)
					p[j] = (p[j] & ~bits) | (word & bits);
			}
			else if (op < 14)
			{
				const u32 psm = kPsms[random(std::size(kPsms))];
				const GSLocalMemory::psm_t& ps = GSLocalMemory::m_psm[psm];
				GIFRegBITBLTBUF blit = {};
				blit.DBP = bp;
				blit.DBW = 2;
				blit.DPSM = psm;
				GIFRegTRXPOS pos = {};
				pos.DSAX = x;
				pos.DSAY = y;
				GIFRegTRXREG reg = {};
				reg.RRW = w;
				reg.RRH = h;
				std::generate(data.begin(), data.end(), [&]() { return static_cast<u8>(m_rng()); });
				for (GSLocalMemory* const mem : {m_mem.get(), &naive})
				{
					int tx = x, ty = y;
					ps.wi(*mem, tx, ty, data.data(), (w * h * ps.trbpp + 7) / 8, blit, pos, reg);
				}
				m_mem->MarkPagesWritten(m_mem->GetOffset(bp, 2, psm), GSVector4i(x, y, x + w, y + h));
			}
			else if (op == 14)
			{
				GIFRegBITBLTBUF blit = {};
				blit.SBP = random(GS_MAX_BLOCKS);
				blit.SBW = 2;
				blit.DBP = bp;
				blit.DBW = 2;
				blit.SPSM = blit.DPSM = kPsms[random(std::size(kPsms))];
				GIFRegTRXPOS pos = {};
				pos.DSAX = x;
				pos.DSAY = y;
				GIFRegTRXREG reg = {};
				reg.RRW = w;
				reg.RRH = h;
				m_mem->Move(blit, pos, reg);
				naive.Move(blit, pos, reg);
			}
			else
			{
				const bool is_16bit = random(2);
				const GSVector4i r(x, y, x + w, y + h);
				std::generate(data.begin(), data.end(), [&]() { return static_cast<u8>(m_rng()); });
				for (GSLocalMemory* const mem : {m_mem.get(), &naive})
				{
					if (is_16bit)
						mem->WritePixel16(data.data(), w * 2, mem->GetOffset(bp, 2, PSMCT16), r);
					else
						mem->WritePixel32(data.data(), w * 4, mem->GetOffset(bp, 2, PSMZ32), r, (i & 1) ? kAll : kLow24);
				}
			}

			if ((i % 64) == 0)
			{
				ASSERT_EQ(std::memcmp(m_mem->m_vm8, naive.m_vm8, GSLocalMemory::m_vmsize), 0) << "step " << i;
				ASSERT_TRUE(WrongPages(*m_mem).empty()) << "step " << i << ": " << Watch::Describe(WrongPages(*m_mem));
			}
		}
		EXPECT_EQ(std::memcmp(m_mem->m_vm8, naive.m_vm8, GSLocalMemory::m_vmsize), 0);
		EXPECT_GT(skipped, 1000u);
		EXPECT_GT(written, 1000u);
	}

	// ---------------------------------------------------------------------------------------------------------------
	// Clears through the renderer
	// ---------------------------------------------------------------------------------------------------------------

	/// A readback in which every byte is 0x11.
	class DownloadOfOnes final : public GSDownloadTexture
	{
	public:
		DownloadOfOnes(u32 width, u32 height, GSTexture::Format format)
			: GSDownloadTexture(width, height, format)
			, m_buffer(GetBufferSize(width, height, format), 0x11)
		{
		}
		void DoCopyFromTexture(const GSVector4i& drc, GSTexture*, const GSVector4i&, u32, bool use_transfer_pitch) override
		{
			m_current_pitch = GetTransferPitch(use_transfer_pitch ? static_cast<u32>(drc.width()) : m_width, 1);
			m_needs_flush = false;
		}
		bool Map(const GSVector4i&) override
		{
			m_map_pointer = m_buffer.data();
			return true;
		}
		void Unmap() override { m_map_pointer = nullptr; }
		void Flush() override {}
#ifdef PCSX2_DEVBUILD
		void SetDebugName(std::string_view) override {}
#endif

	private:
		std::vector<u8> m_buffer;
	};

	/// Counts what is copied into targets from textures the CPU filled, which is how a target is loaded.
	class LoadDevice final : public CaptureDevice
	{
	public:
		int m_loads = 0;
		std::vector<std::pair<const GSTexture*, const GSTexture*>> m_copies;

		std::unique_ptr<GSDownloadTexture> CreateDownloadTexture(u32 width, u32 height, GSTexture::Format format) override
		{
			return std::make_unique<DownloadOfOnes>(width, height, format);
		}
		// As on a real device, a target that is drawn to is no longer clear.
		void DoRenderHW(GSHWDrawConfig& config) override
		{
			CaptureDevice::DoRenderHW(config);
			if (config.rt)
				config.rt->SetState(GSTexture::State::Dirty);
			if (config.ds)
				config.ds->SetState(GSTexture::State::Dirty);
		}
		void DoDrawMultiStretchRects(const MultiStretchRect* rects, u32 count, GSTexture* dst, ShaderConvertSelector shader) override
		{
			Copy(rects[0].src, dst);
		}
		void DoCopyRect(GSTexture* src, GSTexture* dst, const GSVector4i& r, u32 x, u32 y) override { Copy(src, dst); }

	protected:
		using CaptureDevice::DoStretchRect;
		void DoStretchRect(GSTexture* src, const GSVector4&, GSTexture* dst, const GSVector4&, ShaderConvertSelector, Filter) override
		{
			Copy(src, dst);
		}

	private:
		void Copy(const GSTexture* src, GSTexture* dst)
		{
			m_loads += src->GetUsage() == GSTexture::Texture;
			m_copies.emplace_back(src, dst);
			dst->SetState(GSTexture::State::Dirty);
		}
	};

	constexpr int kW = 640;
	constexpr u32 kBW = 10;

	/// A colour or a depth buffer, and what a clear writes there.
	struct Buffer
	{
		u32 page;
		u32 psm;
		u32 value;
		u32 fbmsk = 0; ///< colour only

		std::string Name() const { return fmt::format("{}_{:x}_{:x}_{:x}", GSUtil::GetPSMName(psm), page, value, fbmsk); }
	};

	class GSStillClear : public SwPrimFixture
	{
	protected:
		std::unique_ptr<CaptureDevice> NewDevice() override { return std::make_unique<LoadDevice>(); }
		int& Loads() { return static_cast<LoadDevice*>(m_device)->m_loads; }

		void SetUp() override
		{
			SwPrimFixture::SetUp();
			GSConfig.PreloadFrameWithGSData = true; // a new target takes what local memory holds
		}

		void BringUpRandom()
		{
			BringUp();
			FillRandom();
			m_gs->m_mem.MarkAllPagesWritten();
		}

		static void Registers(Packet& p, u32 fbp, u32 frame_psm, u32 fbmsk, u32 zbp, u32 depth_psm, u32 ztst, u32 colour, int h)
		{
			GIFReg r = {};
			r.U64 = 0;
			p.Reg(GIF_A_D_REG_XYOFFSET_1, r);
			r.U64 = 0;
			r.SCISSOR.SCAX1 = kW - 1;
			r.SCISSOR.SCAY1 = h - 1;
			p.Reg(GIF_A_D_REG_SCISSOR_1, r);
			r.U64 = 0;
			r.FRAME.FBP = fbp;
			r.FRAME.FBW = kBW;
			r.FRAME.PSM = frame_psm;
			r.FRAME.FBMSK = fbmsk;
			p.Reg(GIF_A_D_REG_FRAME_1, r);
			r.U64 = 0;
			r.ZBUF.ZBP = zbp;
			r.ZBUF.PSM = depth_psm & 0xf;
			p.Reg(GIF_A_D_REG_ZBUF_1, r);
			r.U64 = 0;
			r.TEST.ZTE = 1;
			r.TEST.ZTST = ztst;
			p.Reg(GIF_A_D_REG_TEST_1, r);
			r.U64 = 0;
			r.PRMODECONT.AC = 1;
			p.Reg(GIF_A_D_REG_PRMODECONT, r);
			r.U64 = 0;
			r.COLCLAMP.CLAMP = 1;
			p.Reg(GIF_A_D_REG_COLCLAMP, r);
			r.U64 = 0;
			r.RGBAQ.U32[0] = colour;
			r.RGBAQ.Q = 1.0f;
			p.Reg(GIF_A_D_REG_RGBAQ, r);
		}

		/// One sprite of one colour and one depth over both buffers. One of the two is cleared to 0, which is what sends
		/// the clear to local memory.
		static void Clear(GSState& gs, const Buffer& colour, const Buffer& depth, int h)
		{
			Packet p;
			Registers(p, colour.page, colour.psm, colour.fbmsk, depth.page, depth.psm, ZTST_ALWAYS, colour.value, h);
			p.Vertex(0, 0, depth.value, 0, 0);
			p.Vertex(kW << 4, h << 4, depth.value, 0, 0);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_SPRITE;
			p.Send(gs, prim);
		}

		/// A triangle inside the buffers, tested against the depth that is there.
		static void DrawTriangle(GSState& gs, u32 fbp, u32 frame_psm, u32 zbp, u32 depth_psm, int h)
		{
			Packet p;
			Registers(p, fbp, frame_psm, 0, zbp, depth_psm, ZTST_GEQUAL, 0x40302010, h);
			p.Vertex(100 << 4, 20 << 4, 100, 0, 0);
			p.Vertex(300 << 4, 30 << 4, 200, 0, 0);
			p.Vertex(200 << 4, (h - 20) << 4, 300, 0, 0);
			GIFRegPRIM prim = {};
			prim.PRIM = GS_TRIANGLELIST;
			p.Send(gs, prim);
		}

		/// What the clear leaves, pixel by pixel, in a memory of its own.
		static void ClearModel(GSLocalMemory& mem, const Buffer& b, bool is_depth, int h)
		{
			const GSLocalMemory::psm_t& ps = GSLocalMemory::m_psm[b.psm];
			for (int y = 0; y < h; y++)
			{
				for (int x = 0; x < kW; x++)
				{
					const u32 old = (mem.*ps.rp)(x, y, b.page * 32, kBW);
					u32 v = b.value;
					if (!is_depth && ps.bpp == 16)
					{
						// The mask and the colour have 8 bits a channel.
						const auto pack = [](u32 c) { return ((c >> 16) & 0x8000) | ((c >> 9) & 0x7C00) | ((c >> 6) & 0x3E0) | ((c >> 3) & 0x1F); };
						v = (pack(v) & ~pack(b.fbmsk)) | (old & pack(b.fbmsk));
					}
					else if (!is_depth)
					{
						v = (v & ~b.fbmsk) | (old & b.fbmsk);
					}
					(mem.*ps.wp)(x, y, v, b.page * 32, kBW);
				}
			}
		}

		/// Clears, and compares all of local memory with the pixel by pixel clear of what it held.
		void ClearAndCompare(const Buffer& colour, const Buffer& depth, int h, const std::string& what)
		{
			std::memcpy(m_model.m_vm8, m_gs->m_mem.m_vm8, GSLocalMemory::m_vmsize);
			ClearModel(m_model, colour, false, h);
			ClearModel(m_model, depth, true, h);
			const Watch watch(m_gs->m_mem);
			Clear(g_gs_front ? static_cast<GSState&>(*g_gs_front) : *m_gs, colour, depth, h);
			if (g_gs_front)
				g_gs_front->DrainBackQueue();
			ExpectCovered(watch, what.c_str());
			ExpectModel(what);
		}

		void ExpectModel(const std::string& what)
		{
			std::vector<u32> wrong;
			for (u32 page = 0; page < GS_MAX_PAGES; page++)
			{
				if (std::memcmp(m_gs->m_mem.m_vm8 + page * GS_PAGE_SIZE, m_model.m_vm8 + page * GS_PAGE_SIZE, GS_PAGE_SIZE) != 0)
					wrong.push_back(page);
			}
			EXPECT_TRUE(wrong.empty()) << what << ": wrong pages " << Watch::Describe(wrong);
			EXPECT_TRUE(WrongPages(m_gs->m_mem).empty()) << what << ": not what it is known to hold: " << Watch::Describe(WrongPages(m_gs->m_mem));
		}

		GSTextureCache::Target* DepthAt(u32 page)
		{
			return g_texture_cache->GetExactTarget(page * 32, kBW, GSTextureCache::DepthStencil, page * 32);
		}
		GSTextureCache::Target* ColourAt(u32 page)
		{
			return g_texture_cache->GetExactTarget(page * 32, kBW, GSTextureCache::RenderTarget, page * 32);
		}

		GSLocalMemory m_model;
	};

	constexpr Buffer kFrame = {0x90, PSMCT32, 0}; // short of the palette that Tile() reads
	constexpr Buffer kDepth = {0x0, PSMZ24, 0};

	TEST_F(GSStillClear, AClearOfWhatIsStillClearWritesNothing)
	{
		BringUpRandom();
		ClearAndCompare(kFrame, kDepth, 448, "first clear");
		const Watch watch(m_gs->m_mem);
		ClearAndCompare(kFrame, kDepth, 448, "second clear");
		EXPECT_TRUE(watch.MarkedPages().empty()) << Watch::Describe(watch.MarkedPages());
	}

	// Only what was written since is written again.
	TEST_F(GSStillClear, AClearWritesThePagesThatWereWrittenSince)
	{
		BringUpRandom();
		ClearAndCompare(kFrame, kDepth, 448, "first clear");
		Upload up(*m_gs, kDepth.page * 32, kBW, PSMZ24, 64, 32, 64, 32);
		up.Data(static_cast<u32>(Upload::Size(PSMZ24, 64, 32) / 16));
		const Watch watch(m_gs->m_mem);
		ClearAndCompare(kFrame, kDepth, 448, "second clear");
		EXPECT_EQ(watch.MarkedPages(), std::vector<u32>{kDepth.page + 11});
	}

	TEST_F(GSStillClear, AClearAfterAnyWriterClearsAgain)
	{
		// Everything below writes into the depth buffer, at the start of memory.
		const std::pair<const char*, std::function<void()>> writers[] = {
			{"upload of a block", [this]() {
				 Upload up(*m_gs, 3 * 32 + 5, 1, PSMCT32, 0, 0, 8, 8);
				 up.Data(16);
			 }},
			{"upload of the top bytes", [this]() {
				 Upload up(*m_gs, 0, kBW, PSMT8H, 70, 40, 100, 50);
				 up.Data(static_cast<u32>(Upload::Size(PSMT8H, 100, 50) / 16));
			 }},
			{"upload in slices", [this]() {
				 Upload up(*m_gs, 0, 1, PSMCT32, 0, 0, 64, 128);
				 up.Data(512);
				 up.CutSlice();
				 up.Data(1536);
			 }},
			{"move", [this]() {
				 GIFRegBITBLTBUF blit = {};
				 blit.SBP = 0x3800;
				 blit.SBW = blit.DBW = kBW;
				 blit.SPSM = blit.DPSM = PSMCT32;
				 GIFRegTRXPOS pos = {};
				 pos.DSAX = 33;
				 pos.DSAY = 17;
				 GIFRegTRXREG reg = {};
				 reg.RRW = 200;
				 reg.RRH = 30;
				 m_gs->m_mem.Move(blit, pos, reg);
			 }},
			{"sprite on the CPU", [this]() {
				 UseHack("OI_DBZBTGames");
				 SpriteDraw(*m_gs, 0, 0, 16, 16, 0);
				 GSConfig.BeforeDrawFunctionId = -1;
				 m_gs->UpdateRenderFixes();
			 }},
			{"points on the CPU", [this]() {
				 UseHack("OI_PointListPalette");
				 Packet p;
				 Environment(p, 0, PSMCT32);
				 p.Vertex(10 << 4, 5 << 4, 0, 0, 0);
				 p.Vertex(30 << 4, 9 << 4, 0, 0, 0);
				 p.Vertex(63 << 4, 32 << 4, 0, 0, 0); // on the edge of the draw, in the next page
				 GIFRegPRIM prim = {};
				 prim.PRIM = GS_POINTLIST;
				 p.Send(*m_gs, prim);
				 GSConfig.BeforeDrawFunctionId = -1;
				 m_gs->UpdateRenderFixes();
			 }},
			{"tile through the rasteriser", [this]() {
				 m_gs->GetSwPrimState().palette_block_copy = false;
				 Tile(0);
			 }},
			{"tile through the palette block copy", [this]() {
				 m_gs->GetSwPrimState().palette_block_copy = true;
				 Tile(0);
			 }},
			{"loaded state", [this]() {
				 freezeData fd = {};
				 ASSERT_EQ(m_gs->Freeze(&fd, true), 0);
				 std::vector<u8> state(static_cast<size_t>(fd.size));
				 fd.data = state.data();
				 ASSERT_EQ(m_gs->Freeze(&fd, false), 0);
				 // The memory of another moment, wherever it stands in the state.
				 for (size_t i = 0; i + 4096 < state.size(); i++)
				 {
					 if (std::memcmp(&state[i], m_gs->m_mem.m_vm8, 4096) == 0)
					 {
						 std::memset(&state[i], 0x5A, 4096);
						 break;
					 }
				 }
				 ASSERT_EQ(m_gs->Defrost(&fd), 0);
			 }},
		};
		for (const auto& [name, write] : writers)
		{
			for (const u32 psm : {PSMZ24, PSMZ32, PSMZ16})
			{
				const Buffer depth = {0, psm, 0};
				BringUpRandom();
				ClearAndCompare(kFrame, depth, 448, fmt::format("{}: first clear", name));
				const Watch watch(m_gs->m_mem);
				write();
				EXPECT_FALSE(watch.ChangedPages().empty()) << name << " wrote nothing, depth " << GSUtil::GetPSMName(psm);
				EXPECT_TRUE(WrongPages(m_gs->m_mem).empty()) << name << ": " << Watch::Describe(WrongPages(m_gs->m_mem));
				ClearAndCompare(kFrame, depth, 448, fmt::format("{}: second clear", name));
				TearDown();
				SetUp();
			}
		}
	}

	// The second tile continues the run the first one armed, without Draw(), and writes into a page of its own.
	TEST_F(GSStillClear, AClearAfterATileThatContinuesACopyRun)
	{
		for (const u32 psm : {PSMZ24, PSMZ32, PSMZ16})
		{
			const Buffer depth = {0, psm, 0};
			GSBurstMemo::SetForcedOff(true); // a run starts only while the burst memo is off or rests
			BringUpRandom();
			GSBurstMemo::SetForcedOff(false);
			m_gs->GetSwPrimState().palette_block_copy = true;
			ClearAndCompare(kFrame, depth, 448, "first clear");
			Tile(0, 16);
			const u64 continued = m_gs->CopyRunCopies();
			const Watch watch(m_gs->m_mem);
			Tile(0, 80);
			EXPECT_EQ(m_gs->CopyRunCopies(), continued + 1) << "the tile did not continue a run";
			EXPECT_EQ(watch.ChangedPages(), std::vector<u32>{1});
			EXPECT_TRUE(WrongPages(m_gs->m_mem).empty()) << Watch::Describe(WrongPages(m_gs->m_mem));
			ClearAndCompare(kFrame, depth, 448, "second clear");
			TearDown();
			SetUp();
		}
	}

	// The same tile over the same cleared page twice: the second time the burst memo puts back what the first one wrote.
	TEST_F(GSStillClear, AClearAfterABurstTheMemoReplays)
	{
		for (const u32 psm : {PSMZ24, PSMZ32, PSMZ16})
		{
			// The part of the page a clear leaves alone has to be the same both times, which a clear keeps it.
			const Buffer depth = {0, psm, 0};
			BringUpRandom();
			std::memset(m_gs->m_mem.m_vm8, 0xAA, GS_PAGE_SIZE);
			m_gs->m_mem.MarkPageRangeWritten(0, 1);
			m_gs->GetSwPrimState().palette_block_copy = true;
			GSBurstMemo::ResetStats();
			const auto clear = [&]() {
				if (psm == PSMZ24) // put the top bytes back, which the tile wrote
				{
					std::memset(m_gs->m_mem.m_vm8, 0xAA, GS_PAGE_SIZE);
					m_gs->m_mem.MarkPageRangeWritten(0, 1);
				}
				ClearAndCompare(kFrame, depth, 448, "clear");
			};
			clear();
			Tile(0);
			clear();
			EXPECT_EQ(GSBurstMemo::GlobalStats().hit_draws, 0u);
			const Watch watch(m_gs->m_mem);
			Tile(0);
			EXPECT_EQ(GSBurstMemo::GlobalStats().hit_draws, 1u) << "the memo did not replay the tile, depth " << GSUtil::GetPSMName(psm);
			EXPECT_EQ(watch.ChangedPages(), std::vector<u32>{0});
			EXPECT_TRUE(WrongPages(m_gs->m_mem).empty()) << Watch::Describe(WrongPages(m_gs->m_mem));
			ClearAndCompare(kFrame, depth, 448, "last clear");
			TearDown();
			SetUp();
		}
	}

	// A frame in a format of 8 or 4 bits, or in one that does not exist, is not cleared in local memory. The depth buffer
	// of the same draw is. (A draw into a PSMT4 frame does not get as far as a clear of local memory.)
	TEST_F(GSStillClear, AFrameInAnyOtherFormatIsNotClearedInLocalMemory)
	{
		for (const u32 psm : {u32(PSMT8H), u32(PSMT4HL), u32(PSMT4HH), u32(PSMT8), 0x05u, 0x0Bu, 0x3Fu})
		{
			for (const u32 colour : {0u, 0x80123456u})
			{
				const std::string what = fmt::format("format {:02x}, colour {:08x}", psm, colour);
				BringUpRandom();
				std::memcpy(m_model.m_vm8, m_gs->m_mem.m_vm8, GSLocalMemory::m_vmsize);
				Clear(*m_gs, {kFrame.page, psm, colour}, kDepth, 448);
				u32 cleared = 0;
				std::vector<u32> written;
				for (u32 page = 0; page < GS_MAX_PAGES; page++)
				{
					if (std::memcmp(m_gs->m_mem.m_vm8 + page * GS_PAGE_SIZE, m_model.m_vm8 + page * GS_PAGE_SIZE, GS_PAGE_SIZE) == 0)
						continue;
					if (page < 140 && PageIs(m_gs->m_mem, page, 0, kLow24))
						cleared++;
					else
						written.push_back(page);
				}
				EXPECT_EQ(cleared, 140u) << what << ": the draw was not a clear of local memory";
				EXPECT_TRUE(written.empty()) << what << ": wrote pages " << Watch::Describe(written);
				EXPECT_TRUE(WrongPages(m_gs->m_mem).empty()) << what << ": " << Watch::Describe(WrongPages(m_gs->m_mem));
				TearDown();
				SetUp();
			}
		}
	}

	// A target drawn after the clear is newer than local memory. Read back, it writes there; not read back, memory is
	// still clear and only the target has to go.
	TEST_F(GSStillClear, AClearAfterADrawAndItsReadback)
	{
		for (const bool readback : {false, true})
		{
			GSConfig.HWDownloadMode = GSHardwareDownloadMode::Enabled;
			BringUpRandom();
			ClearAndCompare(kFrame, kDepth, 448, "first clear");
			DrawTriangle(*m_gs, kFrame.page, kFrame.psm, kDepth.page, kDepth.psm, 448);
			ASSERT_NE(DepthAt(kDepth.page), nullptr);
			ASSERT_NE(ColourAt(kFrame.page), nullptr);
			if (readback)
			{
				const Watch watch(m_gs->m_mem);
				m_gs->ReadbackTextureCache();
				EXPECT_FALSE(watch.ChangedPages().empty()) << "nothing was read back";
			}
			ClearAndCompare(kFrame, kDepth, 448, "second clear");
			EXPECT_EQ(DepthAt(kDepth.page), nullptr) << "the drawn depth outlived the clear";
			EXPECT_EQ(ColourAt(kFrame.page), nullptr) << "the drawn frame outlived the clear";
			TearDown();
			SetUp();
		}
	}

	TEST_F(GSStillClear, WithTheSplitTheBackThreadClears)
	{
		GSConfig.BackThread = true;
		GSConfig.BackThreadResolved = true;
		m_device_api = RenderAPI::Vulkan;
		BringUpRandom();
		ASSERT_TRUE(m_gs->IsBackThreadRunning());
		g_gs_front = std::make_unique<GSFrontState>(m_gs);
		g_gs_front->SetRegsMem(reinterpret_cast<u8*>(m_priv_regs.get()));
		g_gs_front->ResetPCRTC();

		ClearAndCompare(kFrame, kDepth, 448, "first clear");
		{
			const Watch watch(m_gs->m_mem);
			ClearAndCompare(kFrame, kDepth, 448, "second clear");
			EXPECT_TRUE(watch.MarkedPages().empty()) << Watch::Describe(watch.MarkedPages());
		}
		Upload up(*g_gs_front, kDepth.page * 32, kBW, PSMZ24, 64, 32, 64, 32);
		up.Data(static_cast<u32>(Upload::Size(PSMZ24, 64, 32) / 16));
		g_gs_front->DrainBackQueue();
		ClearAndCompare(kFrame, kDepth, 448, "third clear");
	}

	// Two clears of one address in every pair of formats, masks and values, also where the buffer runs off the end of
	// memory, and with a last page that is not whole. The other buffer of the draw is cleared to 0 elsewhere. All of it is
	// done twice, the first time with what is known forgotten before every clear, so that each one writes.
	TEST_F(GSStillClear, ClearsInOtherFormatsAndMasksLeaveTheSameMemory)
	{
		constexpr u32 kPage = GS_MAX_PAGES - 15;
		const Buffer colours[] = {
			{kPage, PSMCT32, 0}, {kPage, PSMCT32, 0x80123456}, {kPage, PSMCT32, 0, 0xFF000000}, {kPage, PSMCT32, 0x80123456, 0xFF000000},
			{kPage, PSMCT32, 0x80123456, 0x00FFFFFF}, {kPage, PSMCT32, 0, 0x00FFFFFF}, {kPage, PSMCT32, 0, 0x00FFFF00}, {kPage, PSMCT24, 0},
			{kPage, PSMCT24, 0x123456}, {kPage, PSMCT16, 0}, {kPage, PSMCT16, 0xFF7BADE7}, {kPage, PSMCT16, 0, 0x80000000},
			{kPage, PSMCT16S, 0}, {kPage, PSMCT16S, 0xFF7BADE7, 0x0000F800}};
		const Buffer depths[] = {{kPage, PSMZ32, 0}, {kPage, PSMZ32, 0x89ABCDEF}, {kPage, PSMZ24, 0}, {kPage, PSMZ24, 0xFFFFFF},
			{kPage, PSMZ16, 0}, {kPage, PSMZ16, 0xFFFF}, {kPage, PSMZ16S, 0}};

		std::vector<std::pair<Buffer, Buffer>> clears;
		for (const Buffer& b : colours)
			clears.push_back({b, {0x80, PSMZ16, 0}});
		for (const Buffer& b : depths)
			clears.push_back({{0x80, GSLocalMemory::m_psm[b.psm].bpp == 16 ? PSMCT16 : PSMCT32, 0}, b});

		std::vector<u64> memories;
		u64 marks_when_written = 0;
		for (const bool known : {false, true})
		{
			BringUpRandom();
			const u64 seq = m_gs->m_mem.WriteSeq();
			u64 forgotten = 0;
			size_t step = 0;
			for (const int h : {128, 127})
			{
				for (const auto& a : clears)
				{
					for (const auto& b : clears)
					{
						for (const auto& clear : {a, b, a})
						{
							if (!known)
							{
								m_gs->m_mem.MarkAllPagesWritten();
								forgotten++;
							}
							Clear(*m_gs, clear.first, clear.second, h);
							const u64 hash = GSXXH3_64bits(m_gs->m_mem.m_vm8, GSLocalMemory::m_vmsize);
							if (!known)
							{
								memories.push_back(hash);
								continue;
							}
							ASSERT_EQ(hash, memories[step]) << "clear " << step << ", " << h << " rows: " << a.first.Name() << " " << a.second.Name() << " then "
															<< b.first.Name() << " " << b.second.Name();
							ASSERT_TRUE(WrongPages(m_gs->m_mem).empty()) << step << ": " << Watch::Describe(WrongPages(m_gs->m_mem));
							step++;
						}
					}
				}
			}
			const u64 marks = m_gs->m_mem.WriteSeq() - seq - forgotten;
			if (!known)
				marks_when_written = marks;
			else
				EXPECT_LT(marks, marks_when_written * 3 / 4) << "hardly any clear found its pages still clear";
			TearDown();
			SetUp();
		}
	}

	// The check that pcsx2-gsrunner -verify-hash-memo makes at every frame: a page does hold what it is known to hold.
	TEST_F(GSStillClear, TheFrameCheckFindsAPageThatDoesNotHoldItsWord)
	{
		BringUpRandom();
		GSTextureCache::SetHashMemoVerify(true);
		m_gs->m_mem.FillPage(5, 0, kLow24);
		g_texture_cache->VerifyWriteStamps(m_gs->m_mem);
		EXPECT_EQ(GSTextureCache::GetHashMemoVerifyReport().wrong_fills, 0u);
		m_gs->m_mem.m_vm8[5 * GS_PAGE_SIZE + 4003] ^= 0x10; // a top byte, which the fill left alone
		g_texture_cache->VerifyWriteStamps(m_gs->m_mem);
		EXPECT_EQ(GSTextureCache::GetHashMemoVerifyReport().wrong_fills, 0u);
		m_gs->m_mem.m_vm8[5 * GS_PAGE_SIZE + 4000] ^= 0x10;
		g_texture_cache->VerifyWriteStamps(m_gs->m_mem);
		EXPECT_EQ(GSTextureCache::GetHashMemoVerifyReport().wrong_fills, 1u);
		GSTextureCache::SetHashMemoVerify(false);
	}

	// ---------------------------------------------------------------------------------------------------------------
	// Targets over cleared memory
	// ---------------------------------------------------------------------------------------------------------------

	/// Everything a target says about itself that a load of zeros could have changed.
	std::string Describe(const GSTextureCache::Target* t)
	{
		if (!t)
			return "no target";
		return fmt::format("bp {:x} bw {} psm {:x} valid {},{},{},{} rgb {} alpha {}{} range {}-{} varies {} known {:02x}={:02x} scaled {} "
						   "32 bits {} last draw {} dirty {} drawn {},{},{},{} size {}x{} end {:x}",
			static_cast<u32>(t->m_TEX0.TBP0), static_cast<u32>(t->m_TEX0.TBW), static_cast<u32>(t->m_TEX0.PSM), t->m_valid.x, t->m_valid.y,
			t->m_valid.z, t->m_valid.w, t->m_valid_rgb, t->m_valid_alpha_high, t->m_valid_alpha_low, t->m_alpha_min, t->m_alpha_max,
			t->m_alpha_range, t->m_alpha_known.bits, t->m_alpha_known.value, t->m_rt_alpha_scale, t->m_32_bits_fmt, t->m_last_draw,
			t->m_dirty.size(), t->m_drawn_since_read.x, t->m_drawn_since_read.y, t->m_drawn_since_read.z, t->m_drawn_since_read.w,
			t->m_unscaled_size.x, t->m_unscaled_size.y, t->EndBlock());
	}

	struct Formats
	{
		u32 colour, depth;
	};

	class GSStillClearTarget : public GSStillClear, public ::testing::WithParamInterface<Formats>
	{
	protected:
		/// Clears both buffers, lets a few draws pass elsewhere, does `between`, and draws into both. Returns the loads.
		int ClearThenDraw(const std::function<void()>& between)
		{
			const Buffer colour = {0x100, GetParam().colour, 0}, depth = {0x0, GetParam().depth, 0};
			BringUpRandom();
			Clear(*m_gs, colour, depth, 448);
			for (int i = 0; i < 3; i++)
				DrawTriangle(*m_gs, 0x180, PSMCT32, 0x1C0, PSMZ32, 128);
			between();
			Loads() = 0;
			DrawTriangle(*m_gs, colour.page, colour.psm, depth.page, depth.psm, 448);
			return Loads();
		}
	};

	// The depth buffer is not loaded, and has the marks it has when it is. The frame is loaded either way.
	TEST_P(GSStillClearTarget, ADepthBufferOverClearedMemoryIsNotLoadedAndSaysTheSame)
	{
		for (const float scale : {1.0f, 2.0f})
		{
			GSConfig.UpscaleMultiplier = scale;
			const int loads_when_loaded = ClearThenDraw([this]() { m_gs->m_mem.MarkAllPagesWritten(); });
			const std::string colour_loaded = Describe(ColourAt(0x100)), depth_loaded = Describe(DepthAt(0x0));
			TearDown();
			SetUp();
			GSConfig.UpscaleMultiplier = scale;
			const int loads_when_known = ClearThenDraw([]() {});
			EXPECT_EQ(Describe(ColourAt(0x100)), colour_loaded);
			EXPECT_EQ(Describe(DepthAt(0x0)), depth_loaded);
			EXPECT_NE(depth_loaded, "no target");
			EXPECT_NE(colour_loaded, "no target");
			EXPECT_EQ(loads_when_loaded, 2) << "neither buffer was loaded, so this compares nothing";
			EXPECT_EQ(loads_when_known, 1);
			TearDown();
			SetUp();
		}
	}

	// A write into one block of each buffer after the clear: both are loaded.
	TEST_P(GSStillClearTarget, ADepthBufferOverMemoryWrittenSinceIsLoaded)
	{
		const int loads = ClearThenDraw([this]() {
			for (const u32 page : {0x100u, 0x0u})
			{
				Upload up(*m_gs, (page + 25) * 32, 1, PSMCT32, 0, 0, 8, 8);
				up.Data(16);
			}
		});
		EXPECT_EQ(loads, 2);
	}

	// The buffers are cleared 256 rows high and then drawn into 448 rows high: the target is loaded, zeros and all.
	TEST_P(GSStillClearTarget, ADepthBufferTallerThanTheClearIsLoaded)
	{
		const Buffer colour = {0x100, GetParam().colour, 0}, depth = {0x0, GetParam().depth, 0};
		for (const int rows : {256, 448})
		{
			BringUpRandom();
			Clear(*m_gs, colour, depth, rows);
			for (int i = 0; i < 3; i++)
				DrawTriangle(*m_gs, 0x180, PSMCT32, 0x1C0, PSMZ32, 128);
			Loads() = 0;
			DrawTriangle(*m_gs, colour.page, colour.psm, depth.page, depth.psm, 448);
			EXPECT_EQ(Loads(), rows == 448 ? 1 : 2) << rows;
			TearDown();
			SetUp();
		}
	}

	INSTANTIATE_TEST_SUITE_P(Formats, GSStillClearTarget,
		::testing::Values(Formats{PSMCT32, PSMZ32}, Formats{PSMCT32, PSMZ24}, Formats{PSMCT24, PSMZ24}, Formats{PSMCT24, PSMZ32},
			Formats{PSMCT16, PSMZ16}, Formats{PSMCT16S, PSMZ16S}),
		[](const auto& info) { return fmt::format("{}_{}", GSUtil::GetPSMName(info.param.colour), GSUtil::GetPSMName(info.param.depth)); });

	/// A target with the whole of it dirty, over memory the test fills.
	class GSStillClearUpdate : public GSStillClear
	{
	protected:
		GSTextureCache::Target* Scene(int type, u32 psm)
		{
			BringUpRandom();
			GIFRegTEX0 TEX0 = {};
			TEX0.TBP0 = 0;
			TEX0.TBW = kBW;
			TEX0.PSM = psm;
			GSTextureCache::Target* const t = g_texture_cache->CreateTarget(TEX0, GSVector2i(640, 448), GSVector2i(640, 448), 1.0f, type);
			if (t)
				t->m_dirty.clear();
			Loads() = 0;
			return t;
		}

		void Fill(u32 word, u32 bits)
		{
			for (u32 page = 0; page < 140; page++)
				m_gs->m_mem.FillPage(page, word, bits);
		}

		int LoadsOf(GSTextureCache::Target* t, u32 channels, const GSVector4i& r = GSVector4i(0, 0, 640, 448))
		{
			Loads() = 0;
			RGBAMask mask = {};
			mask._u32 = channels;
			t->m_dirty.Mark(GSDirtyRect(r, t->m_TEX0.PSM, t->m_TEX0.TBW, mask, false), t->m_TEX0.PSM, t->m_TEX0.TBW);
			EXPECT_TRUE(t->Update());
			EXPECT_TRUE(t->m_dirty.empty());
			return Loads();
		}
	};

	// The bits of the depth format are the ones that have to be zero.
	TEST_F(GSStillClearUpdate, TheTopByteCountsWhereItIsRead)
	{
		struct Case
		{
			u32 psm, channels, bits;
			int loads;
		};
		const Case cases[] = {
			{PSMZ24, 0x7, kLow24, 0},
			{PSMZ32, 0xF, kLow24, 1},
			{PSMZ32, 0x7, kLow24, 1}, // depth is loaded whole, whatever is dirty of it
			{PSMZ32, 0xF, kAll, 0},
			{PSMZ16, 0xF, 0x7FFF7FFF, 1},
			{PSMZ16, 0xF, kAll, 0},
			{PSMZ16S, 0xF, kAll, 0},
		};
		for (const Case& c : cases)
		{
			GSTextureCache::Target* const t = Scene(GSTextureCache::DepthStencil, c.psm);
			ASSERT_NE(t, nullptr);
			g_gs_device->ClearDepth(t->m_texture, 0.0f);
			Fill(0, c.bits);
			EXPECT_EQ(LoadsOf(t, c.channels), c.loads) << GSUtil::GetPSMName(c.psm) << " channels " << c.channels << " bits " << std::hex << c.bits;
			TearDown();
			SetUp();
		}
	}

	TEST_F(GSStillClearUpdate, ATargetThatIsNotClearIsLoaded)
	{
		GSTextureCache::Target* const t = Scene(GSTextureCache::DepthStencil, PSMZ32);
		ASSERT_NE(t, nullptr);
		Fill(0, kAll);

		t->m_texture->SetState(GSTexture::State::Dirty);
		EXPECT_EQ(LoadsOf(t, 0xF), 1) << "drawn to";
		g_gs_device->InvalidateRenderTarget(t->m_texture);
		EXPECT_EQ(LoadsOf(t, 0xF), 1) << "undefined";
		g_gs_device->ClearDepth(t->m_texture, 0.5f);
		EXPECT_EQ(LoadsOf(t, 0xF), 1) << "cleared to something else";
		g_gs_device->ClearDepth(t->m_texture, 0.0f);
		EXPECT_EQ(LoadsOf(t, 0xF), 0);

		g_gs_device->ClearDepth(t->m_texture, 0.0f);
		Fill(0x01000000, kAll);
		EXPECT_EQ(LoadsOf(t, 0xF), 1) << "memory filled with something else";
	}

	// What is loaded has to be zero to its last page. The rest of the target does not matter.
	TEST_F(GSStillClearUpdate, ATargetThatReachesPastTheClearedPagesIsLoaded)
	{
		for (const u32 psm : {PSMZ32, PSMZ16})
		{
			const int page_rows = GSLocalMemory::m_psm[psm].pgs.y;
			for (const u32 cleared : {1u, 10u, 60u, 69u})
			{
				GSTextureCache::Target* const t = Scene(GSTextureCache::DepthStencil, psm);
				ASSERT_NE(t, nullptr);
				const std::string what = fmt::format("{} with {} pages cleared", GSUtil::GetPSMName(psm), cleared);
				for (u32 page = 0; page < cleared; page++)
					m_gs->m_mem.FillPage(page, 0, kAll);
				const auto loads = [&](const GSVector4i& r) {
					g_gs_device->ClearDepth(t->m_texture, 0.0f);
					return LoadsOf(t, 0xF, r);
				};
				EXPECT_EQ(loads(GSVector4i(0, 0, 640, 448)), 1) << what;
				// The rows of pages that are cleared whole, and one row of pixels more.
				const int rows = static_cast<int>(cleared / kBW) * page_rows;
				if (rows > 0)
				{
					EXPECT_EQ(loads(GSVector4i(0, 0, 640, rows)), 0) << what;
					EXPECT_EQ(loads(GSVector4i(0, 0, 640, rows + 1)), 1) << what;
				}
				TearDown();
				SetUp();
			}
		}
	}

	// A temporary depth buffer laid out over the target follows what is loaded into it, zeros included.
	TEST_F(GSStillClearUpdate, TheTemporaryDepthBufferIsRefreshed)
	{
		GSTextureCache::Target* const t = Scene(GSTextureCache::DepthStencil, PSMZ32);
		ASSERT_NE(t, nullptr);
		GSTexture* const temporary = g_gs_device->CreateDepthStencil(640, 448);
		ASSERT_NE(temporary, nullptr);
		g_texture_cache->SetTemporaryZ(temporary);
		g_texture_cache->SetTemporaryZInfo(0, 0, 0, GSVector2i(640, 448), {}, GSVector4i(0, 0, 640, 448));
		g_gs_device->ClearDepth(t->m_texture, 0.0f);
		Fill(0, kAll);
		auto& copies = static_cast<LoadDevice*>(m_device)->m_copies;
		copies.clear();
		EXPECT_EQ(LoadsOf(t, 0xF), 0);
		ASSERT_EQ(copies.size(), 1u);
		EXPECT_EQ(copies[0], std::pair(static_cast<const GSTexture*>(t->m_texture), static_cast<const GSTexture*>(temporary)));
		g_texture_cache->InvalidateTemporaryZ();
	}
} // namespace

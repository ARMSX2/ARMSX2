// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "GS/GS.h"
#include "GS/GSPerfMon.h"
#include "GS/GSLocalMemory.h"
#include "GS/GSVertexKick.h"
#include "GS/GSVertexKickKernel.h"
#include "GS/GSBackQueue.h"
#include "Placement/WaitPolicy.h"
#include "GS/GSDrawingContext.h"
#include "GS/GSDrawingEnvironment.h"
#include "GS/Renderers/Common/GSVertex.h"
#include "GS/Renderers/Common/GSVertexTrace.h"
#include "GS/Renderers/Common/GSDevice.h"
#include "GS/GSVector.h"
#include "GSAlignedClass.h"

#include "common/Threading.h"

#include <array>
#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

class GSDumpBase;

class GSState : public GSAlignedClass<32>
{
	// GSVertexTrace::Update consumes the per-buffer fused FindMinMax accumulator
	// (m_vertex->fmm_*) directly.
	friend class GSVertexTrace;
	// The front parser object delegates protected queries/seams to
	// the back renderer through a GSState*.
	friend class GSFrontState;

public:
	/// shared_chan aims this object at another GSState's channel — the front
	/// parser object of the two-object split passes the back object's channel so
	/// its records land in the consumed ring. Default (nullptr) uses this
	/// object's own channel storage.
	/// `is_front_parser` suppresses the asynchronous-readback shadow allocation: the front
	/// object of the pipelined split reaches the back's shadow through m_mem_target, so its
	/// own copy would be written once and never read. It cannot be inferred here — the
	/// derived constructor only repoints m_mem_target after this one returns.
	GSState(GSBackQueue::Channel* shared_chan = nullptr, bool is_front_parser = false);
	virtual ~GSState();

	// Channel/back-thread visibility for the front-object lifecycle
	// in GS.cpp (create the front only when the back thread actually engaged).
	GSBackQueue::Channel* GetBackChannel() { return m_chan; }
	bool IsBackThreadRunning() const { return m_chan->consumer_running; }

	// External sync points (settings apply, screenshot-to-memory) that
	// touch renderer/device state from the MTGS thread must drain queued records
	// first — the back thread may otherwise be mid-draw on the same GSDevice.
	void DrainBackQueue();
	/// Whether DrainBackQueue() would return at once. For the same thread.
	bool IsBackQueueDrained() const;

	/// Stops the back thread after draining it. Called by GS.cpp when the split cannot engage
	/// after all; with no front object the renderer then parses and draws single-threaded.
	void StopBackThread();

	static constexpr int GetSaveStateSize(int version);

private:
	// RESTRICT prevents multiple loads of the same part of the register when accessing its bitfields (the compiler is happy to know that memory writes in-between will not go there)

	typedef void (GSState::*GIFPackedRegHandler)(const GIFPackedReg* RESTRICT r);

	GIFPackedRegHandler m_fpGIFPackedRegHandlers[16] = {};
	GIFPackedRegHandler m_fpGIFPackedRegHandlerXYZ[8][4] = {};

	void CheckFlushes();
	// Whether the register handler asks CheckFlushes, before the vertex is kicked. Where it can be that the primitive is not
	// drawn, the kick asks, which knows its position: for a point, and for a line whose coverage is lost. Draw buffering
	// reorders draws, and never looked past such a primitive.
	template <u32 prim> bool AsksBeforeKick() const;
	template <u32 prim> bool LineCoverageLost() const;
	bool SkipsLineWithoutCoverage(u32 skip);
	bool LineSmoothsTriangles();
	bool PointLeavesDrawOpen(u32 skip);
	bool UndrawnLeavesDrawOpen();
	bool PendingDrawReadsItsTarget() const;

	void GIFPackedRegHandlerNull(const GIFPackedReg* RESTRICT r);
	void GIFPackedRegHandlerRGBA(const GIFPackedReg* RESTRICT r);
	template <bool KeepGifQ> void GIFPackedRegHandlerSTQ(const GIFPackedReg* RESTRICT r);
	void GIFPackedRegHandlerUV(const GIFPackedReg* RESTRICT r);
	void GIFPackedRegHandlerUV_Hack(const GIFPackedReg* RESTRICT r);
	template<u32 prim, u32 adc, bool auto_flush> void GIFPackedRegHandlerXYZF2(const GIFPackedReg* RESTRICT r);
	template<u32 prim, u32 adc, bool auto_flush> void GIFPackedRegHandlerXYZ2(const GIFPackedReg* RESTRICT r);
	void GIFPackedRegHandlerFOG(const GIFPackedReg* RESTRICT r);
	void GIFPackedRegHandlerA_D(const GIFPackedReg* RESTRICT r);
	void GIFPackedRegHandlerNOP(const GIFPackedReg* RESTRICT r);

	typedef void (GSState::*GIFRegHandler)(const GIFReg* RESTRICT r);

	GIFRegHandler m_fpGIFRegHandlers[256] = {};
	GIFRegHandler m_fpGIFRegHandlerXYZ[8][4] = {};

	typedef void (GSState::*GIFPackedRegHandlerC)(const GIFPackedReg* RESTRICT r, u32 size);

	GIFPackedRegHandlerC m_fpGIFPackedRegHandlersC[2] = {};
	GIFPackedRegHandlerC m_fpGIFPackedRegHandlerSTQRGBAXYZF2[8] = {};
	GIFPackedRegHandlerC m_fpGIFPackedRegHandlerSTQRGBAXYZ2[8] = {};

	template<int i> void ApplyTEX0(GIFRegTEX0& TEX0);
	void ApplyPRIM(u32 prim);

	void GIFRegHandlerNull(const GIFReg* RESTRICT r);
	void GIFRegHandlerPRIM(const GIFReg* RESTRICT r);
	template <bool KeepGifQ> void GIFRegHandlerRGBAQ(const GIFReg* RESTRICT r);
	void GIFRegHandlerST(const GIFReg* RESTRICT r);
	void GIFRegHandlerUV(const GIFReg* RESTRICT r);
	void GIFRegHandlerUV_Hack(const GIFReg* RESTRICT r);
	template<u32 prim, u32 adc, bool auto_flush> void GIFRegHandlerXYZF2(const GIFReg* RESTRICT r);
	template<u32 prim, u32 adc, bool auto_flush> void GIFRegHandlerXYZ2(const GIFReg* RESTRICT r);
	template<int i> void GIFRegHandlerTEX0(const GIFReg* RESTRICT r);
	template<int i> void GIFRegHandlerCLAMP(const GIFReg* RESTRICT r);
	void GIFRegHandlerFOG(const GIFReg* RESTRICT r);
	void GIFRegHandlerNOP(const GIFReg* RESTRICT r);
	template<int i> void GIFRegHandlerTEX1(const GIFReg* RESTRICT r);
	template<int i> void GIFRegHandlerTEX2(const GIFReg* RESTRICT r);
	template<int i> void GIFRegHandlerXYOFFSET(const GIFReg* RESTRICT r);
	void GIFRegHandlerPRMODECONT(const GIFReg* RESTRICT r);
	void GIFRegHandlerPRMODE(const GIFReg* RESTRICT r);
	void GIFRegHandlerTEXCLUT(const GIFReg* RESTRICT r);
	void GIFRegHandlerSCANMSK(const GIFReg* RESTRICT r);
	template<int i> void GIFRegHandlerMIPTBP1(const GIFReg* RESTRICT r);
	template<int i> void GIFRegHandlerMIPTBP2(const GIFReg* RESTRICT r);
	void GIFRegHandlerTEXA(const GIFReg* RESTRICT r);
	void GIFRegHandlerFOGCOL(const GIFReg* RESTRICT r);
	void GIFRegHandlerTEXFLUSH(const GIFReg* RESTRICT r);
	template<int i> void GIFRegHandlerSCISSOR(const GIFReg* RESTRICT r);
	template<int i> void GIFRegHandlerALPHA(const GIFReg* RESTRICT r);
	void GIFRegHandlerDIMX(const GIFReg* RESTRICT r);
	void GIFRegHandlerDTHE(const GIFReg* RESTRICT r);
	void GIFRegHandlerCOLCLAMP(const GIFReg* RESTRICT r);
	template<int i> void GIFRegHandlerTEST(const GIFReg* RESTRICT r);
	void GIFRegHandlerPABE(const GIFReg* RESTRICT r);
	template<int i> void GIFRegHandlerFBA(const GIFReg* RESTRICT r);
	template<int i> void GIFRegHandlerFRAME(const GIFReg* RESTRICT r);
	template<int i> void GIFRegHandlerZBUF(const GIFReg* RESTRICT r);
	void GIFRegHandlerBITBLTBUF(const GIFReg* RESTRICT r);
	void GIFRegHandlerTRXPOS(const GIFReg* RESTRICT r);
	void GIFRegHandlerTRXREG(const GIFReg* RESTRICT r);
	void GIFRegHandlerTRXDIR(const GIFReg* RESTRICT r);
	void GIFRegHandlerHWREG(const GIFReg* RESTRICT r);

	template<bool auto_flush, bool sprites_only> void SetPrimHandlers();

	struct GSTransferBuffer
	{
		int x = 0, y = 0;
		int w = 0, h = 0;
		int start = 0, end = 0, total = 0;
		u8* buff = nullptr;
		GSVector4i rect = GSVector4i::zero();
		GIFRegBITBLTBUF m_blit = {};
		GIFRegTRXPOS m_pos = {};
		GIFRegTRXREG m_reg = {};
		bool write = false;

		GSTransferBuffer();
		~GSTransferBuffer();

		void Init(GIFRegTRXPOS& TRXPOS, GIFRegTRXREG& TRXREG, const GIFRegBITBLTBUF& blit, bool is_write);
		bool Update(int tw, int th, int bpp, int& len);

	} m_tr;

	// GSHardwareDownloadMode::Asynchronous shadow of local memory.
	//
	// Completed GPU downloads are swizzled in here instead of directly becoming the EE
	// thread's view of live GS memory. That stops a frame-old download from racing with
	// the next frame's writes and exposing a half-old/half-new result. Every access is
	// CPU-only and under m_async_readback_mutex — it must NEVER become a GPU wait.
	//
	// Deviation from the upstream port: allocated on demand (a second GSLocalMemory is a
	// 4MB wrapped mapping, and the two-object split would otherwise pay for two of them
	// even though this mode is opt-in). Never freed once allocated, because the EE thread
	// may be inside a shadow read while the GS thread turns the mode off.
	std::unique_ptr<GSLocalMemory> m_async_readback_mem;
	std::mutex m_async_readback_mutex;
	std::atomic<bool> m_async_readback_ready{false};
	std::array<u64, GS_MAX_PAGES> m_async_readback_page_generations = {};
	u64 m_async_readback_generation = 0;

	/// Bumps the generation of every page in `rect`. Caller must hold m_async_readback_mutex.
	void MarkAsyncReadbackPagesWritten(const GSOffset& offset, const GSVector4i& rect);

	/// Allocates + seeds the shadow if this object doesn't have one yet. GS thread only.
	bool EnsureAsyncReadbackMemory();

protected:
	// One qword of a tag through the per-descriptor handler table, which is the
	// path Transfer takes for TYPE_UNKNOWN.
	//
	// Two callers. GIFPackedRegHandlerLayout uses it to walk a tag record by
	// record while m_dirty_gs_regs is live, because the flush point the fused
	// arm collapses into one call is only exact once the flag has cleared -- so
	// this is a shipped path, not a test hook. And the differential suite
	// (tests/ctest/core/gs/gs_kick_kernel_tests.cpp) replays a whole tag a qword
	// at a time and compares that against the fused handler for the same layout;
	// that replay is the oracle every fused layout is checked against, and the
	// handler table it needs is private.
	void ReplayPackedQword(u32 reg, const GIFPackedReg* RESTRICT r)
	{
		(this->*m_fpGIFPackedRegHandlers[reg & 0xF])(r);
	}

	// Unpublishes the fused handlers of the layouts beyond the two contiguous
	// triples, so Transfer replays their tags a qword at a time. The differential
	// suite drives one GIF packet through Transfer twice, once with them and once
	// without, and that is the only way to compare SetTag, the dispatch and the
	// handler as one thing. Nothing in the emulator calls this either;
	// UpdateVertexKick publishes them again on the next prim change.
	void UnpublishLayoutHandlers()
	{
		for (GIFPackedRegHandlerC& e : m_fpGIFPackedRegHandlersLayoutC)
			e = nullptr;
		m_kick_published_prim = 0xFF;
	}

	// Executor-owned HOST->LOCAL write cursor (advanced by wi() across transfer
	// slices; mirrored back into m_tr.x/y inline for savestate coherence).
	int m_exec_tr_x = 0;
	int m_exec_tr_y = 0;

	static constexpr int INVALID_ALPHA_MINMAX = 500;
	static constexpr int MAX_DRAW_BUFFERS = 3;

	GSVertex m_v = {};
	float m_q = 1.0f;
	GSVector4i m_xyof = {};
	int  m_used_buffers_idx = 0;
	int m_current_buffer_idx = 0;
	bool m_recent_buffer_switch = false;
	// The primitive type whose kick handlers UpdateVertexKick last published into the handler tables, or 0xFF when
	// the tables hold none (ResetHandlers empties them). ApplyPRIM skips the republish when the type is unchanged.
	u8 m_kick_published_prim = 0xFF;

	// Definitions hoisted to GSBackQueue.h (DRAW record payload types).
	using GSVertexBuff = GSBackQueue::VertexBuff;
	using GSIndexBuff = GSBackQueue::IndexBuff;

	// Zeroed, so the constructor's first ResetDrawBuffers() frees nothing.
	GSVertexBuff m_vertex_buffers[MAX_DRAW_BUFFERS] = {};
	GSVertexBuff* m_vertex = nullptr;

	GSIndexBuff m_index_buffers[MAX_DRAW_BUFFERS] = {};

	GSIndexBuff* m_index;

	// Draw-time staging snapshot of the live vertex/index arrays, for the draws
	// that must read the vertices while the backend also writes them. Contents are
	// write-then-consume: fully overwritten before every use, so they are never
	// preserved across a reallocation. Their capacity is deliberately NOT tied to
	// m_vertex/m_index — on the pipelined split m_vertex points at pooled node
	// arrays grown by the *front* object, which can be far larger than anything
	// this object ever allocated — so EnsureDrawStaging sizes them at the point of
	// use, from what is actually about to be staged, and only ever upwards.
	GSVertexBuff m_draw_vertex = {};

	struct
	{
		u16* buff;
		u32 tail;
	} m_draw_index = {};

	// Allocated element counts of the two staging arrays above (0 = not allocated;
	// they stay unallocated in sessions that never stage a draw).
	u32 m_draw_vertex_alloc = 0;
	u32 m_draw_index_alloc = 0;

	void EnsureDrawStaging(u32 vertex_count, u32 index_count);

	struct GSDrawBufferEnv
	{
		GSDrawingEnvironment m_env;
		int m_backed_up_ctx = 0;
		u32 m_dirty_regs = 0;
		GSVector4i draw_rect = GSVector4i::zero();
		// draw_rect asked on the native pixel grid, whatever the upscale (see
		// GSVertexKernels::PrimNativeDrawRect). Read by CheckOverlapVertsSlow and by
		// nothing else -- draw_rect above keeps the shipped rounding because it
		// reaches the texture cache. Equal to draw_rect at native resolution, by
		// construction rather than by a branch. Only maintained while
		// GSConfig.UserHacks_DrawBuffering is set, which is the only way the
		// heuristic that reads it is reachable.
		GSVector4i native_draw_rect = GSVector4i::zero();
		bool related_draw = false;
	};

	GSDrawBufferEnv m_env_buffers[MAX_DRAW_BUFFERS] = {};

	void UpdateContext();
	void UpdateScissor();

	void UpdateVertexKick();

	/// The most vertices a draw buffer slot may hold: 64 times a draw's own vertex limit (65,532 for most classes), so
	/// only a runaway reaches it. GrowVertexBuffer fails loudly there instead of allocating.
	static constexpr u32 MAX_VERTEX_CAPACITY = 1u << 22;
	void GrowVertexBuffer();
	bool IsAutoFlushDraw(u32 prim, int& tex_layer);
	template <bool check_shuffle> bool IsAutoFlushDrawImpl(u32 prim, int& tex_layer);
	template<u32 prim> void HandleAutoFlush();
	bool EarlyDetectShuffle(u32 prim);
	void CheckCLUTValidity(u32 prim);
	bool CheckOverlapVertsSlow(u32 n);

	void ApplyDepthClamp(u32& z);
	GSLimit24BitDepth GetDepthClampMode() const;

	static __fi void ApplyDepthClampMode(GSLimit24BitDepth mode, u32& z)
	{
		if (mode == GSLimit24BitDepth::PrioritizeUpper)
			z = ((z >> 8) & ~0xFF) | (z & 0xFF);
		else if (mode == GSLimit24BitDepth::PrioritizeLower)
			z &= 0x00FFFFFF;
	}

	// Batch cursor: caches the hot vertex/index buffer fields in locals so they live
	// in registers across a fused packed-handler batch instead of round-tripping
	// through m_vertex/m_index per vertex. Store() must run before ANY call that can
	// flush, grow or switch draw buffers (Flush, GrowVertexBuffer,
	// CheckOverlapVertsSlow, HandleAutoFlush — GrowVertexBuffer reads tail for the
	// preserved-copy size), and Load() again after. buff/maxcount are only ever
	// changed by those callees, so Store() never writes them back.
	struct VertexKickCursor
	{
		GSVertexBuff* vb;
		GSIndexBuff* ib;
		GSVertex* vbuff;
		u16* ibuff;
		u32 head, tail, next, xy_tail, maxcount, itail;

		// Deferred draw_rect accumulation: accepted prims union their (already
		// subpixel-shifted, exclusive) rects here; Store() folds the result into
		// temp_draw_rect with one scissor clamp. Exact because rintersect is
		// monotone and idempotent, so clamping once over the union equals the
		// per-prim clamp-then-union chain, and because a draw's first prim (which
		// replaces temp_draw_rect instead of unioning) can only be the first
		// accumulated after a seam — the index buffer only empties behind
		// flush seams.
		GSVector4i acc_rect;
		u32 acc_state; // 0 = empty, 1 = union into temp_draw_rect, 2 = replace it
		GSVector4i* temp_rect;
		const GSVector4i* scissor_in;

		// The same accumulation on the native pixel grid, for the draw-buffering
		// overlap heuristic. Shares acc_state: every accepted prim contributes to
		// both, an empty native rect contributing the union's identity element
		// rather than nothing, so "did this chunk accumulate, and does it replace or
		// union" has one answer. Only tracked when draw buffering is on
		// (track_native, i.e. GSState::m_track_native_draw_rect); the rect is dead
		// state otherwise, and at the native grid it would be a second copy of the
		// same number.
		GSVector4i native_acc_rect;
		GSVector4i* temp_native_rect;
		bool track_native;

		__fi void Load(GSState& s)
		{
			vb = s.m_vertex;
			ib = s.m_index;
			vbuff = vb->buff;
			ibuff = ib->buff;
			head = vb->head;
			tail = vb->tail;
			next = vb->next;
			xy_tail = vb->xy_tail;
			maxcount = vb->maxcount;
			itail = ib->tail;
			acc_state = 0;
			temp_rect = &s.temp_draw_rect;
			scissor_in = &s.m_context->scissor.in;
			temp_native_rect = &s.temp_native_draw_rect;
			track_native = s.m_track_native_draw_rect;
		}

		__fi void Store() const
		{
			vb->head = head;
			vb->tail = tail;
			vb->next = next;
			vb->xy_tail = xy_tail;
			ib->tail = itail;

			if (acc_state != 0)
			{
				const GSVector4i merged = (acc_state == 2) ? acc_rect : temp_rect->runion(acc_rect);
				*temp_rect = merged.rintersect(*scissor_in);

				if (track_native)
				{
					const GSVector4i nat = (acc_state == 2) ? native_acc_rect : temp_native_rect->runion(native_acc_rect);
					*temp_native_rect = nat.rintersect(*scissor_in);
				}
			}
		}
	};

	// Pre-adjusted scissor bounds for the scalar-outcode cull (GSVertexKick.h),
	// re-derived when the cull rect changes. band = triangle/sprite native-res
	// space, raw = point/line 12.4 space. m_cull_bounds_src is the cull rect the
	// bounds were derived from (poison-initialized so the first update always
	// refreshes).
	GSVector4i m_cull_bounds_src = GSVector4i::cxpr(-2, -2, -2, -2);
	GSVertexKernels::CullBounds m_cull_bounds_band = {};
	GSVertexKernels::CullBounds m_cull_bounds_raw = {};

	void RefreshKickMirror();

	// One kick-mirror entry for a vertex of `primclass`. Which coordinate space
	// the outcode compares in, and how wide a band is, both follow the cull grid
	// (GSVertexKick.h): bands against the banded bounds at native, raw 12.4
	// against the plain cull rect everywhere else. primclass is a constant at the
	// hot call site, so the selection folds away there.
	__fi GSVertexKernels::CullMirrorEntry MakeKickMirror(int primclass, int wx, int wy) const
	{
		const bool rounded = (primclass == GS_TRIANGLE_CLASS || primclass == GS_SPRITE_CLASS);
		const int shift = !rounded ? 0 :
		                             ((primclass == GS_SPRITE_CLASS) ? m_cull_grid.sprite_shift : m_cull_grid.shift);

		if (shift == 4)
			return GSVertexKernels::MakeCullMirrorEntry<true>(wx, wy, m_cull_bounds_band, 4);

		// A rounded class with no grid packs TrimKey bands (shift 0). Point and line
		// never read the bands; pack them at the native width.
		return GSVertexKernels::MakeCullMirrorEntry<false>(wx, wy, m_cull_bounds_raw, rounded ? shift : 4,
			m_cull_grid.band_bias_x, m_cull_grid.band_bias_y);
	}

	// The cull grid the current config asks for.
	static GSVertexKernels::CullGrid ConfigCullGrid();

	// The cull grid this object's engine samples on. The hardware renderer's depends on the upscale
	// and the half-pixel-offset mode, so it is ConfigCullGrid(); the software renderer is always
	// native; the front parser culls for whichever engine is behind it. UpdateSettings re-applies
	// it on every settings change, so no input of the grid can change without the grid following.
	virtual GSVertexKernels::CullGrid EngineCullGrid() const { return ConfigCullGrid(); }

public:
	// The cull grid a scale and a half-pixel-offset mode ask for. Pure and public
	// so gs_vertex_tests can pin the mode decisions without standing up a GS.
	// `native_scale_targets`: some targets may render at scale 1 while the rest render at `scale`
	// (native scaling, native palette draws), so the grid has to hold both sets of sample points.
	static GSVertexKernels::CullGrid CullGridFor(float scale, GSHalfPixelOffset hpo, bool native_scale_targets = false);

protected:

	template <u32 prim, bool auto_flush> void VertexKick(u32 skip, const void* payload = nullptr);
	template <u32 prim, bool auto_flush> void VertexKickDirect(u32 skip, u32 xraw, u32 yraw, const GSVector4i& v0, const GSVector4i& v1, VertexKickCursor& c, const void* payload = nullptr);

	// The two fused packed-vertex handlers and the two batch shapes behind them.
	// They sit here rather than with the other GIF handlers because the
	// differential suite (tests/ctest/core/gs/gs_kick_kernel_tests.cpp) drives both
	// batch shapes through a GSState-derived probe and compares the results.
	template<u32 prim, bool auto_flush> void GIFPackedRegHandlerSTQRGBAXYZF2(const GIFPackedReg* RESTRICT r, u32 size);
	template<u32 prim, bool auto_flush> void GIFPackedRegHandlerSTQRGBAXYZ2(const GIFPackedReg* RESTRICT r, u32 size);
	// Every fused layout but the two contiguous triples above goes through one
	// handler: they differ only in where the record's descriptors sit and which of
	// them it omits, and that is a template parameter of the parse.
	template<u32 prim, GSVertexKernels::PackedLayout layout, bool auto_flush>
	void GIFPackedRegHandlerLayout(const GIFPackedReg* RESTRICT r, u32 size);
	template<u32 prim, GSVertexKernels::PackedLayout layout> void KickPackedBatchLegacy(const GIFPackedReg* RESTRICT r, u32 count);
	template<u32 prim, GSVertexKernels::PackedLayout layout, bool auto_flush> void KickPackedBatchKernel(const GIFPackedReg* RESTRICT r, u32 count);
	template<u32 prim, GSVertexKernels::PackedLayout layout> void KickPackedOneStaged(const GIFPackedReg* RESTRICT rv);
	template<u32 prim, GSVertexKernels::PackedLayout layout> void KickPackedStagedRun(const GIFPackedReg* RESTRICT r, u32 count);
	void SnapshotDrawEnvironment();
	void SnapshotDrawEnvironmentForChunk();
	template<u32 prim, GSVertexKernels::PackedLayout layout> void KickPackedOneLegacy(const GIFPackedReg* RESTRICT rv, u64 uvfog, GSLimit24BitDepth depth_clamp);
	template<u32 prim> bool KickKernelApplies();
	// Which (prim, layout) pairs have a fused handler.
	//
	// NOT every pair that could exist. A pair costs its handler, its staged loop,
	// its per-vertex batch and -- if it takes the kernel -- RunChunk, the driver and
	// the seam kick: about 24 KB of .text for a triangle-strip pair in an SD865
	// build, with VertexKick inlined into three of them. Instantiating all twelve
	// cost 256 KB, and the two titles that paid for it on the SD865 run none of
	// them.
	//
	// So the set is the one the corpus asks for, counted as vertices a vsync per
	// tag layout over its 24 dumps, which also counts the layouts SetTag does not
	// name. A pair is listed where it lowers the instructions and cycles a vsync
	// of a title that sends it. Not listed: gow2's triangle-strip {ST, XYZ2}
	// (about 2,700 vertices a vsync); gow2's strips sent as {XYZ2} alone (3,700),
	// where a fused handler saved 0.44 M instructions a vsync on the SD865 but no
	// cycles, because a one-register record already costs one dispatch a vertex;
	// dirge's {XYZF2} alone (about 14,000, split between triangle lists and
	// strips); and records that carry several vertices, such as gow2's
	// {RGBAQ, UV, XYZ2, UV, XYZ2, ...}. Everything not below keeps a null in the
	// table, and Transfer replays the tag a qword at a time -- which is exact, and
	// is what the tag got before SetTag learned to name it.
	template <u32 prim, GSVertexKernels::PackedLayout layout>
	static constexpr bool LayoutHandlerExists()
	{
		if constexpr (prim == GS_TRIANGLESTRIP)
		{
			// outrun-a/-b and mgs3's NOP-padded triple, 13,900 handler calls
			// across the corpus; spiderman3's and stuntman's {RGBAQ, XYZ2},
			// 13,560; the UV triple, which is the whole triangle stream of
			// both Baldur's Gate: Dark Alliance titles; gow2's NOP-padded
			// triple with XYZ2, 8,400 vertices a vsync and 14% of its packed
			// qwords; and sotc's and flatout2's {RGBAQ, XYZF2}, 4,100 and
			// 1,600 vertices a vsync.
			return layout == GSVertexKernels::PackedLayout::NopTripleXYZF2 ||
				   layout == GSVertexKernels::PackedLayout::PairRGBAQXYZ2 ||
				   layout == GSVertexKernels::PackedLayout::UvTripleXYZF2 ||
				   layout == GSVertexKernels::PackedLayout::NopTripleXYZ2 ||
				   layout == GSVertexKernels::PackedLayout::PairRGBAQXYZF2;
		}
		else if constexpr (prim == GS_SPRITE)
		{
			// spiderman3's whole sprite stream: {ST, XYZ2} 25,368 calls and
			// {UV, XYZ2} 1,796; and Call of Duty 3's {UV, XYZF2}, about 21,000
			// vertices a vsync that went through the per-qword replay before.
			return layout == GSVertexKernels::PackedLayout::PairSTQXYZ2 ||
				   layout == GSVertexKernels::PackedLayout::PairUVXYZ2 ||
				   layout == GSVertexKernels::PackedLayout::PairUVXYZF2;
		}
		else
		{
			return false;
		}
	}

	// And which of those enter the two-pass kernel, which is the expensive half:
	// RunChunk, its driver and its seam kick are about 9 KB of .text a pair.
	//
	// Every triangle-strip pair enters it, and so does every sprite pair.
	// Sprites are auto_flush = true at both GameDB levels and under the
	// software renderer, so their chunks are routed: the chunk routing asks the
	// autoflush predicate without its shuffle test, which is exact, because the
	// shuffle test can only turn a true answer false, so a chunk for which the
	// rest of the predicate is false is false for every vertex in it.
	template <u32 prim, GSVertexKernels::PackedLayout layout>
	static constexpr bool LayoutUsesKernel()
	{
		return (prim == GS_TRIANGLESTRIP || prim == GS_SPRITE) && LayoutHandlerExists<prim, layout>();
	}

	// The fused handler for a (prim, layout) pair, or null when the corpus shows
	// no traffic for it. A null entry makes Transfer replay the tag a qword at a
	// time, which is exact.
	template<u32 prim, GSVertexKernels::PackedLayout layout, bool auto_flush>
	static constexpr GIFPackedRegHandlerC LayoutHandlerOrNull();
	// The latched Q a tag with an ST descriptor leaves behind, with the two
	// fix-ups GIFPackedRegHandlerSTQ applies.
	void StoreLatchedQ(const GIFPackedReg* RESTRICT stq);

	// Which arm the two fused handlers take. Nothing in the emulator writes this:
	// it is not a settings key and not an env gate, it exists so the differential
	// suite can drive one register run through both arms and compare every byte
	// the kick leaves behind.
	static bool s_fused_kick_use_kernel;


	// following functions need m_vt to be initialized

	GSVertexTrace m_vt;
	/// Set by every GetAlphaMinMax(). The hardware renderer clears it before a derivation it records, so that a read of
	/// the draw's alpha range not made through its typed accessor makes the recorded state key the range's values.
	bool m_alpha_read_raw = false;
	GSVertexTrace::VertexAlpha& GetAlphaMinMax()
	{
		m_alpha_read_raw = true;
		if (!m_vt.m_alpha.valid)
			CalcAlphaMinMax(0, INVALID_ALPHA_MINMAX);
		return m_vt.m_alpha;
	}
	struct TextureMinMaxResult
	{
		enum UsesBoundary
		{
			USES_BOUNDARY_LEFT   = 1 << 0,
			USES_BOUNDARY_TOP    = 1 << 1,
			USES_BOUNDARY_RIGHT  = 1 << 2,
			USES_BOUNDARY_BOTTOM = 1 << 3,
			USES_BOUNDARY_U = USES_BOUNDARY_LEFT | USES_BOUNDARY_RIGHT,
			USES_BOUNDARY_V = USES_BOUNDARY_TOP | USES_BOUNDARY_BOTTOM,
		};
		GSVector4i coverage; ///< Part of the texture used
		u8 uses_boundary;    ///< Whether or not the usage touches the left, top, right, or bottom edge (and therefore needs wrap modes preserved)
	};
	TextureMinMaxResult GetTextureMinMax(GIFRegTEX0 TEX0, GIFRegCLAMP CLAMP, bool linear, bool clamp_to_tsize);
	bool TryAlphaTest(u32& fm, u32& zm);
	bool IsFlatShaded();
	bool IsOpaque();
	bool IsMipMapDraw();
	bool IsMipMapActive();
	bool IsCoverageAlpha();
	bool IsCoverageAlphaFixedOne();
	bool AA1LineCoverageFromPixelRuns();
	bool AA1LineCoverageFromPixelRunsLive(bool tme, bool tcc);
	/// Whether an antialiased line with these registers does not carry its coverage, because its texture brings an alpha.
	/// The texture function replaces the vertex's alpha with it, or mixes the two.
	bool AA1LineCoverageLost(bool tme, bool tcc) const { return tme && tcc && LineCoverageIsVertexAlpha(); }
	virtual bool IsCoverageAlphaSupported();
	// Whether the engine builds the console's own S, T and Q planes for the current draw
	// (GSVertexQDivide.h GSUseConsolePlane). Then the texel rounding in DrawRecordTail
	// must not touch the vertices: the console's plane is the same at every Z, and the
	// rounding only fires under a constant one. Software renderer on ARM64 only.
	virtual bool BuildsConsolePlane() { return false; }
	/// True when the renderer resolves this draw's S, T and Q itself and the front
	/// end's texel rounding (GSState.cpp) must leave the GIF's words alone.
	virtual bool SkipsTexelRounding() { return BuildsConsolePlane(); }
	// Which auto-flush rule ResetHandlers arms: the software renderer's setting, which is on or off, or the
	// hardware renderers', which can also narrow the split to sprites. Virtual so that a test can name the level.
	// ResetHandlers runs from the GSState constructor, where this is the base's answer, so a class that overrides
	// it calls ResetHandlers() again in its own constructor.
	virtual GSHWAutoFlushLevel GetAutoFlushLevel() const;
	// Back half of the split front's kick-time coverage-alpha query
	// (HW only): cached-ctx/alpha-minmax from this object's last executed draw,
	// the caller's live ALPHA passed in.
	virtual bool IsRTWrittenLive(const GIFRegALPHA& ALPHA);
	void CalcAlphaMinMax(const int tex_min, const int tex_max);
	void CorrectATEAlphaMinMax(const u32 atst, const int aref);

	// Utility functions for getting position/texture coordinates.
	GSVector4 GetXYWindow(const GSVertex& v);
	template<bool fst>
	GSVector4 GetTexCoordsImpl(const GSVertex& v, float q);

	// Utility functions to detect and get corners of quads.
	template<u32 primclass, bool tme = false, bool fst = false>
	static bool GetQuadCornersImpl(const GSVertex* v, const u16* i, GSVertex& vout0, GSVertex& vout1);
	bool GetQuadCorners(const GSVertex* v, const u16* i, GSVertex& vout0, GSVertex& vout1);

	// Utility functions to get window/texture coordinates of a quad.
	template<u32 primclass>
	void GetQuadBBoxWindowImpl(const GSVertex& v0, const GSVertex& v1, GSVector4& xyout);
	template<u32 primclass, bool tme = false, bool fst = false>
	void GetQuadBBoxWindowImpl(const GSVertex& v0, const GSVertex& v1, GSVector4& xyout, GSVector4& texout, bool keep_tex_order = true);
	void GetQuadBBoxWindow(const GSVertex& v0, const GSVertex& v1, GSVector4& xyout, GSVector4& texout, bool keep_tex_order = true);

	// Adjusts a quad so that it contains exactly the centers of the pixels that the GS would rasterize.
	static void GetQuadRasterizedPoints(GSVector4& xy, GSVector4& tex, bool keep_order = true);

public:
	enum EEGS_TransferType
	{
		EE_to_GS,
		GS_to_GS,
		GS_to_EE,
		Clear
	};

	struct GSUploadQueue
	{
		GIFRegBITBLTBUF blit;
		u64 draw;
		GSVector4i rect;
		EEGS_TransferType transfer_type;
	};

	enum NoGapsType
	{
		Uninitialized = 0,
		GapsFound,
		SpriteNoGaps,
		FullCover,
	};

	// Transfer<3> reads the packets of all three GIF paths, which the GIF unit has put in order, so only the last
	// slot is used. The other three are part of the savestate.
	GIFPath m_path[4] = {};
	const GIFRegPRIM* PRIM = nullptr;
	GSPrivRegSet* m_regs = nullptr;
	// What the current draw reads of m_regs, captured when it was flushed (FlushPrim). Draw-time
	// code reads this, never m_regs, because under the split the draw runs after MTGS may have
	// written the next frame's registers.
	GSBackQueue::DrawPrivRegs m_draw_priv = {};
	/// Set by a renderer between a copy that arms a run and the first draw that does not continue it, so that the
	/// draw executor asks ContinueCopyRun() only then.
	bool m_copy_run_armed = false;
	GSLocalMemory m_mem;
	GSDrawingEnvironment m_env = {};
	GSDrawingEnvironment m_prev_env = {};
	GSDrawingEnvironment m_temp_env = {};
	const GSDrawingEnvironment* m_draw_env = &m_env;
	GSDrawingContext* m_context = nullptr;
	GSVector4i temp_draw_rect;
	// temp_draw_rect on the native pixel grid. Tracks temp_draw_rect at every write
	// site so the two cannot drift; read only by CheckOverlapVertsSlow, through
	// m_env_buffers[i].native_draw_rect.
	GSVector4i temp_native_draw_rect;
	// Owned by the renderer, which opens and closes it on the present path. The transfer
	// and ReadFIFO packets that fill it are produced on the parse path, which is the front
	// object under the split — hence GetDumpSink() rather than a bare m_dump read. Both
	// paths run on the MTGS thread, so the front writes straight into the back's dump.
	std::unique_ptr<GSDumpBase> m_dump;
	GSDumpBase* GetDumpSink() const { return m_mem_target->m_dump.get(); }
	bool m_scissor_invalid = false;
	bool m_quad_check_valid = false;
	bool m_quad_check_valid_shuffle = false;
	bool m_are_quads = false;
	bool m_are_quads_shuffle = false;
	bool m_nativeres = false;
	// The sample-point grid the per-prim cull rounds onto (GSVertexKick.h). Set
	// from config beside m_nativeres, which keeps its own, narrower meaning: the
	// scale is exactly 1. The software engine pins this native the same way it
	// pins m_nativeres.
	GSVertexKernels::CullGrid m_cull_grid = GSVertexKernels::MakeCullGrid(4, 4);
	// Whether the vertex kick maintains the native-grid draw rect beside the
	// shipped one. Only where it can differ: draw buffering on, and a grid that is
	// not the native one. At the native grid the two rects are the same value by
	// construction, so tracking there is pure cost -- measured at +1.1% to +3.8% of
	// GS-thread CPU on the three drawBuffering dumps in the corpus.
	bool m_track_native_draw_rect = false;

	// Set them together: forgetting the second is a silent cost above native and a
	// silently stale rect below it.
	__fi void SetCullGrid(const GSVertexKernels::CullGrid& grid)
	{
		m_cull_grid = grid;
		m_track_native_draw_rect = GSConfig.UserHacks_DrawBuffering && grid.shift != 4;
	}
	bool m_mipmap = false;
	bool m_texflush_flag = false;
	// This engine draws the alpha stencil counter through the blend unit, so IsAutoFlushDraw leaves the
	// counter unsplit (GSFastStencilShadow.h). Engine identity, never a config key: only GSRendererHW's
	// constructor sets it, from its device's fast_stencil_shadow bit, and the software engine keeps
	// splitting at whatever level its own key gives. A member because the predicate runs per primitive.
	bool m_unsplit_stencil_counter = false;
	bool m_isPackedUV_HackFlag = false;
	bool m_channel_shuffle = false;
	bool m_using_temp_z = false;
	bool m_temp_z_full_copy = false;
	bool m_in_target_draw = false;
	bool m_channel_shuffle_finish = false;
	// What GetAutoFlushLevel() answered when ResetHandlers last armed the parse
	// handlers. Read by IsAutoFlushDraw, so the predicate and the handler table are
	// decided by one value at one moment; reading the virtual per primitive would be
	// a call on the vertex path, and reading GSConfig would put the two back out of
	// step. Lands in the padding after the bool run above, so no member moves.
	GSHWAutoFlushLevel m_autoflush_level = GSHWAutoFlushLevel::Disabled;

	u32 m_target_offset = 0;
	u8 m_scanmask_used = 0;
	// A primitive that is not drawn left the pending draw open although the registers differed from the draw's
	// (UndrawnLeavesDrawOpen).
	bool m_draw_open_past_undrawn = false;
	u32 m_dirty_gs_regs = 0;
	int m_backed_up_ctx = 0;
	std::vector<GSUploadQueue> m_draw_transfers;
	NoGapsType m_primitive_covers_without_gaps;
	/// Whether the union of this draw's sprites covers m_r, under both of the pixel conventions
	/// the tree rasterises with. Deliberately NOT folded into m_primitive_covers_without_gaps:
	/// widening that value tells the render-target-alpha-scale sites the draw overwrites the whole
	/// target and moves pixels on titles that have nothing to do with this rule. One reader only,
	/// GSRendererHW::CalculateAlphaRange.
	bool m_primitive_union_covers_rect = false;
	GSVector4i m_r = {};
	GSVector4i m_r_no_scissor = {};

	// Per-object serial counters. With the split on, the front assigns
	// draw/transfer order and carries serials in records; the back installs them
	// at execution, so its TC/heuristic reads see the executing draw's serial, not
	// the front's runahead position.
	u64 s_n = 0;
	u64 s_last_transfer_draw_n = 0;
	u64 s_transfer_n = 0;

	GSPerfMon m_perfmon_frame; // The counters at the last vsync.
	GSPerfMon m_perfmon_draw;  // The counters after the last draw, kept up while SaveDrawStats is on.

	// Lines that smooth triangles (LineSmoothsTriangles). Written when such a line comes and never for a triangle.
	struct EdgeLines
	{
		// s_n and the indices of the pending draw at the last line that was left out.
		u64 draw = ~0ull;
		u32 indices = 0;

		// The vertices of the last triangles before a line that had no edge of them, three a triangle. Not an array: that
		// would put the members after it, which every kick reads, out of the reach of one load.
		u64 missed_draw = ~0ull;
		std::vector<GSVertex> missed;
	};
	EdgeLines m_edge_lines;

	static constexpr u32 STATE_VERSION = 9;

	#define PRIM_REG_MASK 0x7FF
	#define MIPTBP_REG_MASK ((1ULL << 60) - 1ULL)
	#define CLAMP_REG_MASK ((1ULL << 44) - 1ULL)
	#define TEX1_REG_MASK 0xFFF001803FDULL
	#define XYOFFSET_REG_MASK 0x0000FFFF0000FFFFULL
	#define TEXA_REG_MASK 0xFF000080FFULL
	#define FOGCOL_REG_MASK 0xFFFFFF
	#define SCISSOR_REG_MASK 0x7FF07FF07FF07FFULL
	#define ALPHA_REG_MASK 0xFF000000FFULL
	#define DIMX_REG_MASK 0x7777777777777777ULL
	#define FRAME_REG_MASK 0xFFFFFFFF3F3F01FFULL
	#define ZBUF_REG_MASK 0x10F0001FFULL
	#define TEST_REG_MASK 0x7FFFF

	enum REG_DIRTY
	{
		DIRTY_REG_ALPHA,
		DIRTY_REG_CLAMP,
		DIRTY_REG_COLCLAMP,
		DIRTY_REG_DIMX,
		DIRTY_REG_DTHE,
		DIRTY_REG_FBA,
		DIRTY_REG_FOGCOL,
		DIRTY_REG_FRAME,
		DIRTY_REG_MIPTBP1,
		DIRTY_REG_MIPTBP2,
		DIRTY_REG_PABE,
		DIRTY_REG_PRIM,
		DIRTY_REG_SCANMSK,
		DIRTY_REG_SCISSOR,
		DIRTY_REG_TEST,
		DIRTY_REG_TEX0,
		DIRTY_REG_TEX1,
		DIRTY_REG_TEXA,
		DIRTY_REG_XYOFFSET,
		DIRTY_REG_ZBUF
	};

	enum GSFlushReason
	{
		UNKNOWN = 1 << 0,
		RESET = 1 << 1,
		CONTEXTCHANGE = 1 << 2,
		CLUTCHANGE = 1 << 3,
		GSTRANSFER = 1 << 4,
		UPLOADDIRTYTEX = 1 << 5,
		UPLOADDIRTYFRAME = 1 << 6,
		UPLOADDIRTYZBUF = 1 << 7,
		LOCALTOLOCALMOVE = 1 << 8,
		DOWNLOADFIFO = 1 << 9,
		SAVESTATE = 1 << 10,
		LOADSTATE = 1 << 11,
		AUTOFLUSH = 1 << 12,
		VSYNC  = 1 << 13,
		GSREOPEN = 1 << 14,
		VERTEXCOUNT = 1 << 15,
	};

	GSFlushReason m_state_flush_reason = UNKNOWN;

	enum PRIM_OVERLAP
	{
		PRIM_OVERLAP_UNKNOW,
		PRIM_OVERLAP_YES,
		PRIM_OVERLAP_NO
	};

	PRIM_OVERLAP m_prim_overlap = PRIM_OVERLAP_UNKNOW;
	std::vector<size_t> m_drawlist;
	std::vector<GSVector4i> m_drawlist_bbox;

	// Definition hoisted to GSBackQueue.h (PCRTC_SYNC record payload type).
	using GSPCRTCRegs = GSBackQueue::GSPCRTCRegs;

	GSPCRTCRegs PCRTCDisplays;

public:
	/// Returns the appropriate directory for draw dumping.
	static std::string GetDrawDumpPath(const char* format, ...);

	/// Expands dither matrix, suitable for software renderer.
	static void ExpandDIMX(GSVector4i* dimx, const GIFRegDIMX DIMX);

	/// Returns a string representing the flush reason.
	static const char* GetFlushReasonString(GSFlushReason reason);

	void ResetHandlers();
	void ResetPCRTC();

	GSVideoMode GetVideoMode();

	bool isinterlaced();
	bool isReallyInterlaced();

	virtual void Reset(bool hardware_reset);
	virtual void UpdateSettings(const Pcsx2Config::GSOptions& old_config);

	void ResetDrawBuffers();
	void ResetDrawBufferIdx();
	void FlushBuffers(bool flush_base_only = false, bool use_flush_reason = false, GSFlushReason flush_reason = GSFlushReason::CONTEXTCHANGE);
	void PushBuffer();
	void SetDrawBufferEnv();
	// The environment a buffered draw was built with. With draw buffering off the
	// draw's only copy is m_prev_env (see SetDrawBufferEnv).
	__fi const GSDrawingEnvironment& BufferEnv(int i) const
	{
		return GSConfig.UserHacks_DrawBuffering ? m_env_buffers[i].m_env : m_prev_env;
	}
	void SetDrawBuffDirty();
	bool CanBufferNewDraw();
	void Flush(GSFlushReason reason);
	void FlushDraw(GSFlushReason reason, u32 unused_prim);
	u32 CalcMask(int exp, int max_exp);
	/// Tells the field's show where the draw in the vertex buffer goes (GSNoteDraw).
	void NotePendingDraw();
	bool HasPendingDraw() const { return m_index->tail > 0; }
	void FlushPrim(u32 unused_prim);
	bool TestDrawChanged();
	__fi void FlushWrite()
	{
		if (m_tr.write)
			FlushWriteSlow();
	}
	void FlushWriteSlow();
	virtual void Draw() = 0;
	/// Called by the draw executor before the vertex trace. A renderer that can stand in for Draw() with
	/// what it recorded when an earlier draw asked for the same thing (the hardware renderer's burst memo,
	/// GSRendererHWBurstMemo.cpp) does so and returns true; the executor then skips the vertex trace, the
	/// texel rounding and Draw(), and keeps its own bookkeeping.
	virtual bool SkipMemoizedDraw() { return false; }
	/// Called by the draw executor in place of its tail while m_copy_run_armed is set: a renderer that
	/// executes the draw as the next copy of a run of copies (the hardware renderer's copy runs,
	/// GSRendererHWCopyRuns.cpp) does all the tail would have done and returns true.
	virtual bool ContinueCopyRun() { return false; }
	virtual void PurgeTextureCache(bool sources, bool targets, bool hash_cache);
	virtual void ReadbackTextureCache();
	/// Writes into local memory what the hardware renderer holds for it apart from its targets (moved depth
	/// words, GSTextureCache::MaterialiseHeldPages), for anything that takes local memory as it stands.
	virtual void MaterialiseHeldLocalMemory() {}
	virtual void InvalidateVideoMem(const GIFRegBITBLTBUF& BITBLTBUF, const GSVector4i& r) {}
	/// False if a required upload failed and local memory cannot be consumed.
	virtual bool InvalidateLocalMem(const GIFRegBITBLTBUF& BITBLTBUF, const GSVector4i& r, bool clut = false) { return true; }

	/// True when this renderer's draws clear SCANMSK in the parse environment (the GSC_IRem hook).
	/// The split front asks the back, and repeats the clear on its own environment.
	virtual bool DrawClearsScanMask() const { return false; }

	/// The GS writes the coverage of an antialiased line's pixels as their alpha. True when this renderer hands the
	/// coverage to the pixel program as the vertex's alpha: the hardware renderer, unless the vertex shader expands the
	/// lines (HWAA1). The split front asks the back.
	virtual bool LineCoverageIsVertexAlpha() const { return false; }

	/// True when a local-to-local move can be taken by a GameDB move hook, which leaves TRXDIR at
	/// 2 where the ordinary move sets it to 3.
	virtual bool HasMoveHook() const { return false; }

	virtual void Move();

	// The front/back seam: the front builds a self-contained
	// record, the Exec*Record executor consumes it — inline, or on the back
	// thread when the split is on. The executor owns the HOST->LOCAL write
	// cursor across transfer slices.
	void ExecTransferRecord(const GSBackQueue::TransferRecord& rec);
	void SubmitMove();
	void ExecMoveRecord(const GSBackQueue::MoveRecord& rec);
	void SubmitClutLoad(const GIFRegTEX0& TEX0, const GIFRegTEXCLUT& TEXCLUT);
	void ExecClutLoadRecord(const GSBackQueue::ClutLoadRecord& rec);
	void ExecDrawRecord(const GSBackQueue::DrawRecord& rec);
	GSBackQueue::DrawPrivRegs CaptureDrawPrivRegs();
	void DrawRecordTail(u64 draw_serial);
	void SubmitPcrtcSync();
	void ExecPcrtcSyncRecord(const GSBackQueue::PcrtcSyncRecord& rec);

	// True only on the front parser object of the split: its seam functions build
	// records and push them to the back thread. Everywhere else they skip the
	// record round-trip and call the executor tails against live state.
	bool m_back_records = false;
	// Front parser object only: whether the last draw it flushed was a line (GSFrontState::CoverageAlphaRefusedLive).
	// True until the first flush, so nothing is assumed about draws the back ran before the front existed.
	bool m_last_flush_line = true;

	// The front<->back channel (record ring + wake semaphore + pool
	// arenas/free rings, GSBackQueue.h). The back renderer object owns it; the
	// front parser object's m_chan points at the back object's channel. The destructor frees
	// m_chan_storage's pooled arrays — only ever this object's own storage, so
	// a front pointing elsewhere frees nothing it doesn't own.
	GSBackQueue::Channel m_chan_storage;
	GSBackQueue::Channel* m_chan = &m_chan_storage;

	// The object owning local memory, the CLUT palette, and the
	// texture cache for this session. Without the split: this. On the front
	// parser object it points at the back renderer, so the drained seams
	// (readbacks, savestates) reach the authoritative m_mem/TC while every
	// register decision stays front-side. Only ever dereferenced after a drain.
	GSState* m_mem_target = this;

	// Set on the back renderer when a front parser object exists.
	// The draw executor then aims m_draw_env/PRIM/m_context around the tail
	// itself (on a single object FlushDraw owns that aiming, and the front's
	// carry-over rebuild depends on FlushDraw's restore happening after).
	bool m_split_back = false;

	// The inverse of m_mem_target: the object holding the authoritative parse
	// state (env, vertex, transfer cursor). On the back renderer under the split
	// it points at the front; everywhere else it is this. Used where the back
	// needs the state a savestate would record — the GS dump's initial freeze.
	GSState* m_parse_target = this;

	// Draw-node pool. Acquire is front-side (free ring first, then arena growth
	// up to the ring capacity, then backpressure); Release runs on the back
	// thread after DrawRecordTail.
	GSBackQueue::DrawNode* AcquireDrawNode();
	void ReleaseDrawNode(GSBackQueue::DrawNode* node);

	// Transfer payload pool (split only; otherwise GSTransferBuffer keeps its
	// own allocation). m_tr.buff aliases the
	// current node's 4MB buffer; RotateTransferPayload runs at transfer Init and
	// swaps to a fresh node once records reference the current one.
	// AdoptTransferBuffer (run by the staging object at construction) hands
	// m_tr's original buffer to the channel as node 0 (the dtor nulls m_tr.buff
	// before the arena walk so it isn't freed twice).
	GSBackQueue::PayloadNode* m_tr_payload_node = nullptr;
	bool m_tr_payload_referenced = false;
	void AdoptTransferBuffer();
	GSBackQueue::PayloadNode* AcquirePayloadNode();
	void RotateTransferPayload();
	void ExecReleasePayloadRecord(const GSBackQueue::ReleasePayloadRecord& rec);

	// The back thread, started by the back renderer object's constructor.
	// The vsync is not queued: present runs on the MTGS thread after a drain,
	// so the back thread never touches the GSDevice on present paths (and for SW,
	// at all). The split engages only for Vulkan, Metal and SW renderers — a GL device is
	// context-bound to the MTGS thread and HW draws would issue GL calls from the
	// wrong thread (GSBackThreadPolicy.h).
	std::thread m_back_thread;
	std::atomic<bool> m_back_thread_exit{false};

	void StartBackThread();
	void BackThreadLoop();
	void ExecRecordSlot(const GSBackQueue::RecordSlot& slot);

	// Pushes a record built in place: `fill` writes it straight into the ring slot. A draw record is 1,664 bytes, so
	// building it on the stack and copying it into the slot cost a third of the record's copying.
	template <typename T, typename Fill>
	void PushRecordInPlace(GSBackQueue::RecordType type, Fill&& fill)
	{
		// One producer: the ring is single-producer, and the MTGS thread is the only one allowed.
		pxAssert(std::this_thread::get_id() == m_chan->drain_thread);
		for (;;)
		{
			GSBackQueue::RecordSlot* slot = m_chan->ring.BeginPush();
			if (slot)
			{
				slot->type = type;
				fill(*slot->As<T>());
				m_chan->ring.CommitPush();
				m_chan->sema.NotifyOfWork();
				break;
			}
			// Ring full: wait until the back has retired a batch, as the GS back group waits.
			Placement::SpinIn group(Placement::WaitGroup::GSBack);
			m_chan->space.Wait([this]() {
				return GSBackQueue::RecordRing::Capacity() - m_chan->ring.Size() >= GSBackQueue::Channel::kRingRefill;
			}, Placement::WaitSpins(Placement::WaitGroup::GSBack));
		}
	}

	template <typename T>
	void PushRecord(GSBackQueue::RecordType type, const T& rec)
	{
		PushRecordInPlace<T>(type, [&rec](T& dst) { std::memcpy(&dst, &rec, sizeof(T)); });
	}

	static GSVector4i GetTEX0Rect(const GSDrawingContext& prev_ctx);
	void CheckWriteOverlap(bool req_write, bool req_read);
	void Write(const u8* mem, int len);
	void Read(u8* mem, int len);
	void InitReadFIFO(u8* mem, int len);

	void WriteCSR(u32 csr) { m_regs->CSR.U32[1] = csr; }
	void ReadFIFO(u8* mem, int size);
	void ReadLocalMemoryUnsync(u8* mem, int qwc, GIFRegBITBLTBUF BITBLTBUF, GIFRegTRXPOS TRXPOS, GIFRegTRXREG TRXREG);

	// Asynchronous-readback shadow. Every accessor routes through m_mem_target so the front
	// parser object and the back renderer object always agree on the one authoritative shadow.
	GSLocalMemory& GetAsyncReadbackMemory() { return *m_mem_target->m_async_readback_mem; }
	std::mutex& GetAsyncReadbackMutex() { return m_mem_target->m_async_readback_mutex; }
	bool IsAsyncReadbackReady() const
	{
		return m_mem_target->m_async_readback_ready.load(std::memory_order_acquire);
	}
	/// Snapshot of the per-page write generations, taken when a GPU download is queued.
	std::array<u64, GS_MAX_PAGES> CaptureAsyncReadbackPageGenerations();
	/// False when any page covered by (TEX0, rect) was written after `generations` was taken,
	/// i.e. a CPU upload or local->local move superseded the in-flight download.
	bool AreAsyncReadbackPagesCurrent(const std::array<u64, GS_MAX_PAGES>& generations,
		const GIFRegTEX0& TEX0, const GSVector4i& rect);
	/// Marks (TEX0, rect) written. Caller must already hold GetAsyncReadbackMutex().
	void MarkAsyncReadbackPagesWrittenLocked(const GIFRegTEX0& TEX0, const GSVector4i& rect);
	/// Re-seeds the whole shadow from live local memory (boot, savestate load, mode enable).
	void SyncAsyncReadbackMemory();

	template<int index> void Transfer(const u8* mem, u32 size);
	int Freeze(freezeData* fd, bool sizeonly);
	int Defrost(const freezeData* fd);

	u8* GetRegsMem() const { return reinterpret_cast<u8*>(m_regs); }
	void SetRegsMem(u8* basemem) { m_regs = reinterpret_cast<GSPrivRegSet*>(basemem); }

	void DumpDrawInfo(bool dump_regs, bool dump_verts, bool dump_transfers);
	void DumpVertices(const std::string& filename);
	void DumpTransferList(const std::string& filename);
	void DumpTransferImages();
	
	template<bool shuffle_check>
	bool TrianglesAreQuadsImpl();
	bool TrianglesAreQuads(bool shuffle_check = false);
	template <u32 primclass>
	PRIM_OVERLAP GetPrimitiveOverlapDrawlistImpl(bool save_drawlist = false, bool save_bbox = false,
		float bbox_scale = 1.0f, u32* max_size = nullptr);
	PRIM_OVERLAP GetPrimitiveOverlapDrawlist(bool save_drawlist = false, bool save_bbox = false,
		float bbox_scale = 1.0f, u32* max_size = nullptr);
	PRIM_OVERLAP PrimitiveOverlap(bool save_drawlist = false);
	bool SpriteDrawWithoutGaps();
	bool SpriteUnionCoversDrawRect();
	/// Sets m_primitive_covers_without_gaps, and m_primitive_union_covers_rect unless `union_cover`
	/// is false: that flag has one reader on the GPU road, and the sprite-union test behind it is
	/// the costly part for a draw of many sprites.
	void CalculatePrimitiveCoversWithoutGaps(bool union_cover = true);
	GIFRegTEX0 GetTex0Layer(u32 lod);
	template <u32 primclass>
	void RewriteVerticesIfLargeSTImpl(const GSVector4& large_val, bool check_clamp_mode);
	void RewriteVerticesIfLargeST(const GSVector4& large_val, bool check_clamp_mode);

	// Side table for the two-pass kernel: the window position and the cull
	// metadata of every vertex in a chunk, as two parallel arrays (see
	// GSVertexKickKernel::Buffers). Members rather than kernel locals so pass
	// one's stores and pass two's loads reach them off a register base instead of
	// the frame.
	//
	// The fused handlers of the layouts beyond the two contiguous triples, indexed by
	// (GIFPath::type - GIFPath::TYPE_NOPSTQRGBAXYZF2). A null entry means the
	// layout is recognised but nothing fuses it for the live prim, and Transfer
	// replays its descriptors one qword at a time -- which is exact, and is what
	// keeps four layouts from having to be instantiated for the prims that never
	// carry them.
	//
	// A SECOND ARRAY rather than four more entries in m_fpGIFPackedRegHandlersC,
	// for exactly the reason the comment below gives: growing that array moves
	// every member declared after it, and those are the ones the whole front end
	// reads on every vertex. Measured -- four extra entries there shifted the
	// object offsets the fused handlers use by 0x40 and changed 1,600
	// instructions across them, buying nothing.
	GIFPackedRegHandlerC m_fpGIFPackedRegHandlersLayoutC[GIF_REG_COMPLEX_COUNT - 2] = {};
	// The same, per prim, as SetPrimHandlers built them; UpdateVertexKick
	// publishes the live prim's column into the table above.
	GIFPackedRegHandlerC m_fpGIFPackedRegHandlerLayout[GIF_REG_COMPLEX_COUNT - 2][8] = {};

	// The live tag's descriptor offsets, copied out of the GIFPath by Transfer
	// just before it calls one of those. The handler signature is fixed by the
	// table it is called through, and the two contiguous triple layouts never read
	// this, so it costs one 16-byte copy per NOP-padded or two-register tag and
	// nothing at all on the shipped path.
	GIFPackedLayout m_packed_layout = {3, 0, 1, 2};

	// Whether the parse leaves a zero or NaN-looking Q as the GIF wrote it, instead of
	// the long-standing fix-ups (Q == +0 to FLT_MIN or 1.0, a NaN to FLT_MAX). Decided by
	// the renderer before it calls ResetHandlers; the front parser takes the back's.
	bool m_keep_gif_q = false;

	// The packed parse's constants for that choice, built by ResetHandlers. A member so
	// the per-vertex parse loads them off `this` with no test of the flag.
	GSVertexKernels::PackedParseConsts m_parse_consts;

	// The draw record's two environments as the pipelined split's back object holds them: on the front parser
	// object, what it last sent (it sends only the 64-byte blocks that differ from these); on the back object, those
	// blocks applied, from which it installs m_prev_env and m_env in full. Behind the kernel's scratch, for the same
	// reason the scratch is behind everything else: only the record touches them.
	GSDrawingEnvironment m_rec_env[2] = {};
	// Front side: m_rec_env holds what the back holds. False until the first draw record, which carries everything.
	bool m_rec_env_valid = false;

};

// The front parser object of the two-object pipelined split. Owns all parse
// state (env, vertex kick, draw buffering,
// transfer staging, CLUT decision) and emits records into the back renderer's
// channel; the back object executes them on the back thread, installing record
// state into its own members. The front never draws, and reaches the
// authoritative local memory / texture cache only through m_mem_target after a
// drain. Created by GS.cpp only when the back thread engaged (GS multi-threading on).
class GSFrontState final : public GSState
{
public:
	GSFrontState(GSState* back);
	~GSFrontState() override;

	void Draw() override;

	// Kick-time coverage-alpha query. Mixed live/stale semantics (see the
	// implementation); needs last-flushed-draw state that only exists after
	// that draw EXECUTED, so it drains the back queue, unless this object's
	// own registers refuse first — memoized per (draw epoch, live ALPHA) so
	// at most one drain per AA1 draw.
	bool IsCoverageAlphaSupported() override;

	// The back object's grid: this object culls the primitives the back will draw.
	GSVertexKernels::CullGrid EngineCullGrid() const override { return m_back->m_cull_grid; }

	bool LineCoverageIsVertexAlpha() const override { return m_back->LineCoverageIsVertexAlpha(); }

	// Once per frame, after the (drained) vsync executed on the back object:
	// re-mirror present-side state the back mutated (Merge's scanmask
	// decrement) so next frame's front digestion sees what a single object
	// would have.
	void MirrorPostVsyncState();

private:
	GSState* m_back;

	bool CoverageAlphaRefusedLive() const;
	bool CoverageAlphaAfterDrain();

	// IsCoverageAlphaSupported memo (see above).
	u64 m_cov_epoch = ~0ULL;
	u64 m_cov_alpha = 0;
	bool m_cov_answer = false;
};

extern std::unique_ptr<GSFrontState> g_gs_front;

// We put this in the header because of Multi-ISA.
inline void GSState::ExpandDIMX(GSVector4i* dimx, const GIFRegDIMX DIMX)
{
	dimx[1] = GSVector4i(DIMX.DM00, 0, DIMX.DM01, 0, DIMX.DM02, 0, DIMX.DM03, 0);
	dimx[0] = dimx[1].xxzzlh();
	dimx[3] = GSVector4i(DIMX.DM10, 0, DIMX.DM11, 0, DIMX.DM12, 0, DIMX.DM13, 0);
	dimx[2] = dimx[3].xxzzlh();
	dimx[5] = GSVector4i(DIMX.DM20, 0, DIMX.DM21, 0, DIMX.DM22, 0, DIMX.DM23, 0);
	dimx[4] = dimx[5].xxzzlh();
	dimx[7] = GSVector4i(DIMX.DM30, 0, DIMX.DM31, 0, DIMX.DM32, 0, DIMX.DM33, 0);
	dimx[6] = dimx[7].xxzzlh();
}

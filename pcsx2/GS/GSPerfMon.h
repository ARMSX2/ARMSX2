// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Defs.h"

#include <ctime>
#include <string>

class GSPerfMon
{
public:
	enum counter_t
	{
		Prim,
		Draw,
		DrawCalls,
		Readbacks,
		Swizzle,
		Unswizzle,
		Fillrate,
		SyncPoint,
		Barriers,
		RenderPasses,
		TextureCopiesROV, // Overlaps with regular texture copies.
		DrawCallsROV, // Overlaps with regular draw calls.
		BarriersROV, // Overlaps with regular barriers.

		// Texture cache lookup outcomes (HW only). Appended last so the aliased
		// slots below keep their existing indices.
		TCTargetHit,
		TCTargetMiss,
		TCSourceHit,
		TCSourceMiss,
		HashCacheHit,
		HashCacheMiss,

		// Actual pipeline binds emitted to the device (post-dedupe), not requests. On
		// tiler drivers a bind re-dirties far more than the pipeline, so this is the
		// per-draw CPU proxy the mobile renderer work steers by.
		PipelineSwitches,

		// Host waits on GPU completion that the GS thread paid OUT OF TURN -- a readback's
		// submit-and-wait, an explicit sync. The command-buffer ring's own recycle wait is NOT
		// one: that is healthy backpressure, and counting it would hide the number this exists
		// to expose.
		//
		// It exists because ONE of these per frame serializes the whole pipeline: a frame with
		// any of them runs at cpu + gpu, a frame with none at max(cpu, gpu), and the count above
		// one does not matter. So the acceptance metric for readback work is literally "is this
		// zero in steady state", which no other counter can answer -- Readbacks counts copies
		// that reach the device, and a copy is not the same thing as a wait.
		GpuBlockingWaits,

		// Summed renderArea of the frame's render passes, in pixels. On a tiler that is the frame's
		// tile load-and-store bill: a pass pays for every pixel of its render area whether anything
		// drew there or not, so the area is what a pass costs and the count is not. Exactly the
		// population `RenderPasses` counts -- same two functions, both directions of the pair -- so
		// the mean area per pass is a valid division and a title's pass structure is readable from
		// stats.json without reconstructing it from a draw stream.
		RenderPassAreaPixels,

		// Draws that read their texture on the native pixel grid because a sprite minifies a
		// GS-memory texture under a nearest sampler (GSNativeTexelGridPolicy.h). The road is
		// narrow by design and the census is the question it exists to answer: how many draws a
		// frame, in how many titles, actually take it. Always zero at native scale.
		NativeTexelGridDraws,

		// Draws whose snapped sprites sample no further than their last native pixel
		// (PSSelector::sprite_edge_clamp). Always zero at native scale.
		SpriteEdgeClampDraws,

		// Draws on the CPU sprite road written by the palette block copy rather than the
		// rasterizer (GSRendererHWMultiISA.cpp). Exists so a run can show the copy was reached.
		SwPaletteBlockCopies,

		CounterLast,

		// Reused counters for HW.
		TextureCopies = Fillrate,
		TextureUploads = SyncPoint,

		CounterLastHW = CounterLast,
		CounterLastSW = SyncPoint + 1
	};

protected:
	/// Everything counted since Reset(). Update() leaves them alone, so the difference of two readings is what
	/// happened between them, whenever they were taken.
	double m_counters[CounterLast] = {};
	/// m_counters at the last Update(), where the frames the next averages cover begin.
	double m_window_start[CounterLast] = {};
	/// Averages per drawn frame, as of the last Update().
	double m_stats[CounterLast] = {};
	int m_frame = 0;
	clock_t m_lastframe = 0;
	int m_count = 0;
	/// Every primitive since the start, never reset: what the thread placement sampler reads as the game's GS load.
	/// Written by the one thread that draws, read with a relaxed load from another.
	u64 m_prims_total = 0;
	/// Every GpuBlockingWaits since the start, never reset: what auto-tune reads per window. Same threads as above.
	u64 m_gpu_waits_total = 0;

public:
	GSPerfMon();

	void Reset();

	void SetFrame(int frame) { m_frame = frame; }
	int GetFrame() { return m_frame; }
	void EndFrame(bool frame_only);

	void Put(counter_t c, double val)
	{
		m_counters[c] += val;
		if (c == Prim)
			__atomic_store_n(&m_prims_total, m_prims_total + static_cast<u64>(val), __ATOMIC_RELAXED);
		else if (c == GpuBlockingWaits)
			__atomic_store_n(&m_gpu_waits_total, m_gpu_waits_total + static_cast<u64>(val), __ATOMIC_RELAXED);
	}
	u64 PrimsTotal() const { return __atomic_load_n(&m_prims_total, __ATOMIC_RELAXED); }
	u64 GpuWaitsTotal() const { return __atomic_load_n(&m_gpu_waits_total, __ATOMIC_RELAXED); }
	double GetCounter(counter_t c) { return m_counters[c]; }
	double Get(counter_t c) { return m_stats[c]; }
	void Update();

	GSPerfMon operator-(const GSPerfMon& other);

	void Dump(const std::string& filename, bool hw);
};

extern GSPerfMon g_perfmon;

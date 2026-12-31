// SPDX-License-Identifier: GPL-3.0-or-later
// Microbenchmark ids for thorflow_bench(id, args, res). Shared by the DSP library and the Android client.
// Every timing result is (ticks of the 19.2 MHz qtimer, core pcycles) measured on the DSP around the timed loop.
#pragma once

enum tf_bench_id {
  // res: [hvx units (qurt_hvx_get_units), hvx mode, vtcm total, vtcm avail, preemption caps, rc query vtcm,
  //       total layout pages (page_size, count) x2, avail layout pages x2]
  TFB_INFO = 0,
  // args: [mode 0 drop / 1 service setup / 2 DCVS on perf mode]; res: [rc hvx, rc dcvs]
  TFB_POWER = 1,
  // args: [iterations]; scalar dependent loop. res: [ticks, pcycles, iterations]
  TFB_CLOCK = 2,
  // args: [0 independent / 1 dependent, iterations]; res: [ticks, pcycles, vector ops]
  TFB_HVX = 3,
  // args: [mode 0 unaligned scattered / 1 aligned scattered / 2 unaligned sequential, loads, image bytes,
  //        cold (1 = invalidate the image from the caches first), where (0 = DDR, 1 = VTCM)]
  // res: [ticks, pcycles, loads, checksum]
  TFB_LOADS = 4,
  // args: [bytes, reps, method 0 memcpy / 1 HVX loop / 2 HVX loop + l2fetch, dst (0 = DDR, 1 = VTCM), cold]
  // res: [ticks of the best rep, pcycles of the best rep, ticks median, bytes]
  TFB_COPY = 5,
  // args: [bytes (0 = query only), timeout us]; holds the VTCM in the session. res: [rc, acquire ticks, size, ptr != 0]
  TFB_VTCM_ACQUIRE = 6,
  // res: [rc, release ticks]
  TFB_VTCM_RELEASE = 7,
  // args: [form 0 vh / 1 vw / 2 Ww, pattern (TFG_*), gathers, lag (loads of results this many gathers later; 0 = none
  //        until the end), image bytes, seed]
  // res: [ticks, pcycles, gathers, elements, checksum, mismatches against a scalar reference (first 64 gathers)]
  TFB_GATHER = 8,
  // args: [form 0 vh / 1 vw, pattern, scatters, image bytes, seed]; res: [ticks, pcycles, scatters, elements]
  TFB_SCATTER = 9,
  // args: [threads, kind 0 cache vector loop / 1 1 MB image walk / 2 gather loop / 3 empty dispatch, hold_hvx,
  //        reps, work units, tasks (0 = default), gather pattern (kind 2), gather form (kind 2)]
  // res: [median ticks per rep, best ticks, threads used, hvx fail, mean lock ticks, sum busy ticks of median rep,
  //       pool init ticks, pool destroy ticks]
  TFB_THREADS = 10,
  // args: [n]; res: [qurt_hvx_lock ticks, try_lock rc, ...] for n locks/unlocks from the calling thread
  TFB_HVXLOCK = 11,
  // args: [tf_power mode bits (1 | corner << 4 | sleep << 8 | bus max << 9)]: re-vote the open engine's power
  // (its own client context). res: [rc hvx, rc dcvs, ticks]
  TFB_ENGINE_POWER = 12,
  // args: [mode 0 round-robin / 1 consecutive / 2 round-robin pairs / 3 consecutive pairs, iterations];
  // three-source vrmpy accumulate order. res: [pcycles, ticks, vrmpy]
  TFB_ACCORDER = 13,
};

// Gather/scatter address patterns (elements are esize bytes: 2 for vh/Ww, 4 for vw).
enum tf_gather_pattern {
  TFG_SEQ = 0,       // contiguous elements, consecutive gathers walk the image
  TFG_WARP_HWC8 = 1, // bilinear-warp-like on a 480-wide HWC image with 8 U8 channels: consecutive pixels of a row,
                     //   smooth displacement up to +-37 px horizontally and +-12 px vertically, element = 2 or 4
                     //   channels of the texel
  TFG_WARP_PLANAR = 2, // the same displacement on a planar U8 480-wide plane: element = the texel pair (x, x+1)
  TFG_RANDOM = 3,    // uniform random offsets in the image
  TFG_COLUMN = 4,    // element j in row j (stride 3840 bytes): one image column
  TFG_SAME = 5,      // every element reads the same address
  TFG_SHIFT_HWC8 = 6, // TFG_WARP_HWC8's fetch order under a pure translation (no duplicate texels within a gather)
  TFG_WARP_PAIRS = 7, // planar "pair image" (2 bytes per pixel: I[x], I[x+1]), 4 channels, the warp displacement,
                      //   element = one texel pair at an even offset (use with the halfword forms)
};

// The generated frame's timestamps in the engine (TFE_PIPE_FRAME): the TAG_TSTEP records of a frame parameter file
// (tf_flow_pack.py --timesteps) parsed into a table, and the choice of one per call. No HVX and no engine types beyond
// fc::MotionParams, so this compiles on the host too (tstep_host_test.cpp).
//
// What a timestamp changes (timestep.py): gamma's pass0 warp coefficients (Pass0Params.ka / kb),
// delta5's coarse-sampling coefficients (Delta5Params.ks[4]) and the motion heads' grid multipliers (fc::MotionParams
// Mg[4], with their shift Rg and pre-shift gpre). Every other field of a record's MotionParams must equal the chain blob's
// own (it describes the same level): ts_motion_compatible() checks that, so a record cannot change a level's geometry.
#pragma once
#include <stdint.h>
#include <string.h>

#include "motion_hvx.h"   // fc::MotionParams

enum { TAG_TSTEP = 34, TS_MAX = 8, TS_LEVELS = 7, TS_DELTA_LEVELS = 3 };

struct TsLevel {                   // one level of a TAG_TSTEP record (224 bytes, tf_flow_pack.py TS_LEVEL_BYTES)
  int32_t ka, kb;                  // gamma's pass0: A (prev, by m.xy) and B (cur, by m.zw), Q15
  int32_t ks[4];                   // delta5's volumes 0..3 (0 at levels without delta5), Q15
  int32_t nheads, da2;             // the G chain's heads (2 at levels 0-1) and whether Da2 exists (level 2)
  fc::MotionParams mp[3];          // G chain heads 0, 1; Da2's head (zero where absent)
};
static_assert(sizeof(TsLevel) == 224, "TsLevel layout");

struct TsTable {
  int n;
  uint32_t num[TS_MAX], den[TS_MAX];
  TsLevel lv[TS_MAX][TS_LEVELS];
};

// The call's timestamp from frun's flags: bits 8..15 numerator, 16..23 denominator (tf_engine_abi.h TFR_TS); den 0 =
// none given (the parameter file's own T = 1/2 values).
inline void ts_from_flags(int flags, uint32_t& num, uint32_t& den) {
  num = ((uint32_t)flags >> 8) & 255u;
  den = ((uint32_t)flags >> 16) & 255u;
}

// -1: no timestamp given (den 0) or 1/2 without a record (the blob's own values); >= 0: the record; -2: refused (not
// in the table, or not a fraction in (0, 1)). Fractions match by value (2/4 finds 1/2).
inline int ts_find(const TsTable* t, uint32_t num, uint32_t den) {
  if (den == 0) return -1;
  if (num == 0 || num >= den) return -2;
  for (int i = 0; t && i < t->n; i++)
    if ((uint64_t)num * t->den[i] == (uint64_t)t->num[i] * den) return i;
  return 2 * num == den ? -1 : -2;
}

// rec may differ from the blob's MotionParams only in Mg[4], Rg and gpre (in the kernel's ranges)
inline bool ts_motion_compatible(const fc::MotionParams& rec, const fc::MotionParams& blob) {
  return rec.w == blob.w && rec.h == blob.h && rec.wm == blob.wm && rec.hm == blob.hm && rec.skip == blob.skip &&
         rec.Rs == blob.Rs && rec.Ms == blob.Ms && rec.Rg >= 1 && rec.Rg <= 15 && rec.gpre >= 0 && rec.gpre <= 14;
}

inline bool ts_coef_ok(int32_t k) { return k >= 1 && k <= 32767; }

// The geometry a record must match: per level, the G chain's head count, whether Da2 exists, and the blob's
// MotionParams (null where absent).
struct TsShape {
  int nheads[TS_LEVELS], da2[TS_LEVELS];
  const fc::MotionParams* mp[TS_LEVELS][3];
};

// One TAG_TSTEP payload into the table. 0, or a negative reason (-1 size / header, -2 fraction or duplicate, -3 table
// full, -4 a coefficient out of range, -5 heads / Da2 disagree with the blob, -6 a MotionParams incompatible with the
// blob's, -7 a MotionParams where the level has no such head).
inline int ts_add_record(TsTable& t, const TsShape& s, const uint8_t* p, uint32_t bytes) {
  if (bytes != 16 + TS_LEVELS * sizeof(TsLevel)) return -1;
  uint32_t h[4];
  memcpy(h, p, 16);
  const uint32_t num = h[0], den = h[1];
  if (h[2] != TS_LEVELS || h[3] != 0) return -1;
  if (num == 0 || num >= den || den > 255) return -2;
  for (int i = 0; i < t.n; i++)
    if ((uint64_t)num * t.den[i] == (uint64_t)t.num[i] * den) return -2;
  if (t.n >= TS_MAX) return -3;
  TsLevel* lv = t.lv[t.n];
  memcpy(lv, p + 16, TS_LEVELS * sizeof(TsLevel));
  fc::MotionParams zero;
  memset(&zero, 0, sizeof zero);
  for (int L = 0; L < TS_LEVELS; L++) {
    const TsLevel& r = lv[L];
    if (!ts_coef_ok(r.ka) || !ts_coef_ok(r.kb)) return -4;
    for (int v = 0; v < 4; v++)
      if (L < TS_DELTA_LEVELS ? !ts_coef_ok(r.ks[v]) : r.ks[v] != 0) return -4;
    if (r.nheads != s.nheads[L] || r.da2 != s.da2[L]) return -5;
    for (int k = 0; k < 3; k++) {
      if (s.mp[L][k]) {
        if (!ts_motion_compatible(r.mp[k], *s.mp[L][k])) return -6;
      } else if (memcmp(&r.mp[k], &zero, sizeof zero) != 0) {
        return -7;
      }
    }
  }
  t.num[t.n] = num; t.den[t.n] = den;
  t.n++;
  return 0;
}

// The licence line is at the end, so the line numbers this file's logging passes stay as they were.
// SPDX-License-Identifier: GPL-3.0-or-later

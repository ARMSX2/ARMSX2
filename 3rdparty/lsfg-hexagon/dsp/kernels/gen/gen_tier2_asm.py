#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generator for hand-scheduled Hexagon V73 HVX kernels of LSFG Stage 3 (256_generate): gen_asm.h.

Uses hvx_sched.py to pack straight-line zero-spill V73 packets:

  python3 dsp/kernels/gen/gen_tier2_asm.py > dsp/kernels/gen_asm.h   (--stats: packet counts only)
  1. gen_addr_fast14_blk / gen_addr_general_blk:
       32-pixel warp addresses + unsigned-range OOB check + aligned +128B border layout + vdmpy address
       synthesis (zero m2 multiplies in fast14 mode!), storing 16 offsets + 8 packed fractions into VTCM.
  2. gen_gather_only_blk:
       Prologue helper issuing the first chunk's 24 gathers (16 RGBA8 + 8 outdb logits) from 16 stored offsets.
  3. gen_synth_half_blk / gen_synth_ts_blk (+ _gather software-pipelined variants):
       Consumes 24 gathered vectors -> packed-Vh logit bilinear + packed-Vh exp_neg_q14 + 32-entry vlut16
       reciprocal + 1-step halfword NR normalization -> streaming 4-tap vmpa RGBA8 bilinear + Q6 blend -> RGBA8,
       while simultaneously issuing the NEXT chunk's 24 gathers spread behind the arithmetic (spread=3)!
"""
from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import hvx_sched as hs  # noqa: E402
from hvx_sched import Block, Ptr, S, best, merge  # noqa: E402

# Extend hvx_sched with verified Hexagon V73 unit rules (proven with clang-18 -mv73):
hs.KINDS["vlut"] = (2, 0, 1, 1, 1, 0, 0)  # vlut16: 2 HVX units + sh + pe + 1 mem slot (blocks co-issue with vgather!)
hs.KINDS["qalu"] = (2, 0, 0, 0, 0, 0, 0)  # q = and/or/not: 2 HVX units
hs.SLOW.add("vlut")

CLOB = [f"v{i}" for i in range(32)]
SPREAD = 3


class GBlock(Block):
    """Block extended with V73 halfword softmax, unsigned compare, predicate logic, and vlut16 helpers."""

    def cmp_gt_uw(self, a, b):
        q = S(self._id("q"), "q")
        return self.op("alu", f"{q} = vcmp.gt({a}.uw,{b}.uw)", [q], [a, b])

    def cmp_eq_h(self, a, b):
        q = S(self._id("q"), "q")
        return self.op("alu", f"{q} = vcmp.eq({a}.h,{b}.h)", [q], [a, b])

    def mux(self, q, a, b, d=None):
        d = d or self.v()
        return self.op("alu", f"{d} = vmux({q},{a},{b})", [d], [q, a, b])

    def subs_h(self, a, b, d=None):
        return self.a2(".h = vsub({a}.h,{b}.h):sat", a, b, d)

    def mpy_h_s1_rnd_sat(self, a, b, d=None):
        return self.a2(".h = vmpy({a}.h,{b}.h):<<1:rnd:sat", a, b, d, kind="m1")

    def asl_w(self, a, r, d=None):
        d = d or self.v()
        return self.op("sh", f"{d}.w = vasl({a}.w,{r})", [d], [a])

    def asl_h(self, a, r, d=None):
        d = d or self.v()
        return self.op("sh", f"{d}.h = vasl({a}.h,{r})", [d], [a])

    def asr_hv(self, a, sh, d=None):
        d = d or self.v()
        return self.op("sh", f"{d}.h = vasr({a}.h,{sh}.h)", [d], [a, sh])

    def asl_hv(self, a, sh, d=None):
        d = d or self.v()
        return self.op("sh", f"{d}.h = vasl({a}.h,{sh}.h)", [d], [a, sh])

    def cl0_uh(self, a, d=None):
        d = d or self.v()
        return self.op("sh", f"{d}.uh = vcl0({a}.uh)", [d], [a])

    def vlut16(self, idx, tab, bank_reg, d=None):
        d = d or self.pair()
        return self.op("vlut", f"{d}.h = vlut16({idx}.b,{tab}.h,{bank_reg})", [d], [idx, tab])

    def vlut16_or(self, acc, idx, tab, bank_reg):
        return self.op("vlut", f"{acc}.h |= vlut16({idx}.b,{tab}.h,{bank_reg})", [acc], [acc, idx, tab], acc=acc)

    def asr_hub_rnd_sat(self, u, v, r, d=None):
        d = d or self.v()
        return self.op("sh", f"{d}.ub = vasr({u}.h,{v}.h,{r}):rnd:sat", [d], [u, v])


def emit(name, args, g, ins, pre, outs="", extra=(), sregs=(), dregs=(), spread=0, **kw):
    try:
        packets, lines, how = best(
            g,
            windows=(25, 45, 75, 110, 160),
            limits=(32, 31, 30, 29, 28, 27, 26, 24, 22, 20),
            sregs=sregs,
            dregs=dregs,
            spread=spread,
            **kw,
        )
    except SystemExit as ex:
        raise SystemExit(f"[{name}] {ex}")
    regs = {f"r{i}" for i in sregs} | {f"r{i + j}" for i in dregs for j in (0, 1)} | set(extra)
    body = [f'"{{ {x} }}\\n"' for x in pre] + [f'"{x}\\n"' for x in lines]
    clob = CLOB + ["q0", "q1", "q2", "q3"] + sorted(regs, key=lambda r: (r[0] != "r", len(r), r)) + ["memory"]
    return (
        f"// {sum(o.n for p in packets for o in p)} instructions in {len(lines)} packets (schedule {how})\n"
        f"inline void {name}({args}) {{\n  __asm__ volatile(\n      "
        + "\n      ".join(body)
        + f"\n      : {outs}\n      : {ins}\n      : "
        + ", ".join(f'"{c}"' for c in clob)
        + ");\n}\n"
    ), len(lines)


# ------------------------------------------------------------------------------------------------ Block 1: Address + OOB
def gen_addr(fast14: bool):
    """32 pixels of warp addressing for all 4 hypotheses.

    Inputs:
      gdh[0..7]  : pre-scaled Q8 displacements dx[0],dy[0], dx[1],dy[1], dx[2],dy[2], dx[3],dy[3] (Vw)
      stv (S+8)  : [0] base_y (y<<8), [1] win_y0, [2] win_len (win_y1-win_y0), [3] db_y0, [4] db_len,
                   [5] row_oob (in/out), [6] base_x ((x0+0..31)<<8), [7] ry_q16 (general only),
                   [8] win_b0, [9] win_b_len, [10] db_b0, [11] db_b_len
                   ([1..4]: the previous image's windows, samples k = 0, 2; [8..11]: the current image's, k = 1, 3)
      ta (T+8)   : [0] 0x00FF00FF (fxy mask), [1] 1023 (fast14) / 4095 (general),
                   [2] 32, [3] 30, [4] 32+img_w, [5] img_h, [6] R, [7] R-1,
                   [8] ow+1, [9] oh, [10] R_db, [11] R_db-1, [12] 1,
                   [13] 384 (fast14) / 128 (general), [14] 2048 (general), [15] rx_q16 (general)
    Outputs:
      go (go+8)  : [0..7] img o00,o01 for k=0..3; [8..15] db lo0,lo1 for k=0..3
      fr (fr+4)  : [0..3] packed fxy_img[0..3] (lo=fx, hi=fy), [4..7] fx15_01, fy15_01, fx15_23, fy15_23
      stv[5]     : updated row_oob
    """
    g = GBlock()

    def T(i):
        return g.load("%[ta]", i - 8)

    def SV(i):
        return g.load("%[stv]", i - 8)

    base_y = SV(0)
    base_x = SV(6)
    oob0 = SV(5)
    oob1 = g.zero()
    one = T(12)

    # Zero-qalu exact unsigned-range map_row (2 alu units for OOB instead of 3!):
    def map_row(iy, vh, vw0, vwlen, vr, vmask, oob_acc):
        in_img = g.cmp_gt_uw(vh, iy)
        in_win = g.cmp_gt_uw(vwlen, g.sub_w(iy, vw0))
        oob_acc = g.mux(in_img, g.mux(in_win, oob_acc, one), oob_acc)
        row = g.mux(in_win, g.and_(iy, vmask), vr)
        return row, oob_acc

    # Pass A: Image addresses + packed fxy fractions for all 4 hypotheses
    win_y0 = SV(1)
    win_len = SV(2)
    win_b0 = SV(8)
    win_b_len = SV(9)
    m255h, c32, c30, c_wmax = T(0), T(2), T(3), T(4)
    img_h, vR, vRmask = T(5), T(6), T(7)

    sx_v, sy_v = [], []
    for k in range(4):
        sx = g.add_w(base_x, g.load("%[gdh]", 2 * k + 0))
        sy = g.add_w(base_y, g.load("%[gdh]", 2 * k + 1))
        sx_v.append(sx)
        sy_v.append(sy)

        ix0 = g.asr_w(sx, "r5")   # >> 8
        iy0 = g.asr_w(sy, "r5")   # >> 8
        # Pack fx (low halfword) and fy (high halfword) into ONE vector! (Saves 4 vand + 4 vst + 4 vld!)
        g.store("%[fr]", k - 4, g.and_(g.she_h(sy, sx), m255h))

        cx0 = g.min_w(g.max_w(g.add_w(ix0, c32), c30), c_wmax)
        if (k & 1) == 0:
            r0, oob0 = map_row(iy0, img_h, win_y0, win_len, vR, vRmask, oob0)
            r1, oob0 = map_row(g.add_w(iy0, one), img_h, win_y0, win_len, vR, vRmask, oob0)
        else:
            r0, oob1 = map_row(iy0, img_h, win_b0, win_b_len, vR, vRmask, oob1)
            r1, oob1 = map_row(g.add_w(iy0, one), img_h, win_b0, win_b_len, vR, vRmask, oob1)
        o00 = g.dmpy_hr(g.she_h(r0, cx0), "%[irsw4]")
        o01 = g.dmpy_hr(g.she_h(r1, cx0), "%[irsw4]")
        g.store("%[go]", 2 * k + 0 - 8, o00)
        g.store("%[go]", 2 * k + 1 - 8, o01)

    # Pass B: Logit addresses + packed Q15 fractions
    db_y0 = SV(3)
    db_len = SV(4)
    db_b0 = SV(10)
    db_b_len = SV(11)
    m_frac, ow1, oh, vRdb, vRdbm = T(1), T(8), T(9), T(10), T(11)
    c13 = T(13)
    if not fast14:
        c2048 = T(14)
        rx_q28 = T(15)
        ry_q28 = SV(7)

    lfx_pair, lfy_pair = [], []
    for k in range(4):
        sx, sy = sx_v[k], sy_v[k]
        if fast14:
            # Exact algebraic factoring: ((sx << 2) - 1536) == (sx - 384) * 4
            # -> lix0 = (sx - 384) >> 10, fx_q15 = ((sx - 384) & 1023) << 5! (ZERO <<2 shifts!)
            lx = g.sub_w(sx, c13)
            ly = g.sub_w(sy, c13)
        else:
            # Exact 32x32->hi32 matching stock gen_hvx.h bit-for-bit for ALL arbitrary ratios (e.g. 202/1080)!
            lx = g.sub_w(g.mulhi32(g.asl_w(g.add_w(sx, c13), "r5"), rx_q28), c2048)
            ly = g.sub_w(g.mulhi32(g.asl_w(g.add_w(sy, c13), "r5"), ry_q28), c2048)

        lix0 = g.asr_w(lx, "r6")  # >> 10 (fast14) or >> 12 (general)
        liy0 = g.asr_w(ly, "r6")
        lfx_pair.append(g.and_(lx, m_frac))
        lfy_pair.append(g.and_(ly, m_frac))

        lix1 = g.add_w(lix0, one)
        lx_ok = g.cmp_gt_uw(ow1, lix1)
        lc = g.mux(lx_ok, lix1, ow1)
        if (k & 1) == 0:
            lr0, oob0 = map_row(liy0, oh, db_y0, db_len, vRdb, vRdbm, oob0)
            lr1, oob0 = map_row(g.add_w(liy0, one), oh, db_y0, db_len, vRdb, vRdbm, oob0)
        else:
            lr0, oob1 = map_row(liy0, oh, db_b0, db_b_len, vRdb, vRdbm, oob1)
            lr1, oob1 = map_row(g.add_w(liy0, one), oh, db_b0, db_b_len, vRdb, vRdbm, oob1)
        lo0 = g.dmpy_hr(g.she_h(lr0, lc), "%[dbrsw4]")
        lo1 = g.dmpy_hr(g.she_h(lr1, lc), "%[dbrsw4]")
        g.store("%[go]", 8 + 2 * k + 0 - 8, lo0)
        g.store("%[go]", 8 + 2 * k + 1 - 8, lo1)

        if k in (1, 3):
            p_idx = k >> 1
            g.store("%[fr]", 4 + 2 * p_idx - 4, g.asl_h(g.she_h(lfx_pair[1], lfx_pair[0]), "r8"))
            g.store("%[fr]", 5 + 2 * p_idx - 4, g.asl_h(g.she_h(lfy_pair[1], lfy_pair[0]), "r8"))
            lfx_pair.clear()
            lfy_pair.clear()

    g.store("%[stv]", 5 - 8, g.or_(oob0, oob1))
    return g


def emit_gen_addr(fast14: bool):
    name = "gen_addr_fast14_blk" if fast14 else "gen_addr_general_blk"
    args = ("const HVX_Vector* gdh, HVX_Vector* stv, const HVX_Vector* ta, "
            "HVX_Vector* go, HVX_Vector* fr, int32_t irsw4, int32_t dbrsw4")
    ins = ('[gdh] "r"(gdh), [stv] "r"(stv + 8), [ta] "r"(ta + 8), [go] "r"(go + 8), '
           '[fr] "r"(fr + 4), [irsw4] "r"(irsw4), [dbrsw4] "r"(dbrsw4)')
    if fast14:
        pre = ["r5 = #8; r6 = #10; r8 = #5"]
        extra = ["r5", "r6", "r8"]
    else:
        pre = ["r5 = #8; r6 = #12; r8 = #3"]
        extra = ["r5", "r6", "r8"]
    return emit(name, args, gen_addr(fast14), ins, pre, extra=extra)


# ------------------------------------------------------------------------------------------------ Block 2: Gather stream
def gen_gathers(four_vec):
    g = GBlock()
    go, gn = Ptr("%[go]"), Ptr("%[gn]")
    bp = g.memw("%[gb]", 0)   # prev_ring
    bc = g.memw("%[gb]", 4)   # cur_ring
    for k in range(4):
        base = bc if (k & 1) else bp
        o00 = g.load_step(go)
        o01 = g.load_step(go)
        g.gather_to(base, "m0", o00, gn)
        g.gather_to(base, "m0", g.add_w(o00, four_vec), gn)
        g.gather_to(base, "m0", o01, gn)
        g.gather_to(base, "m0", g.add_w(o01, four_vec), gn)
    for k in range(4):
        bd = g.memw("%[gb]", 8 + 4 * k)
        lo0 = g.load_step(go)
        lo1 = g.load_step(go)
        g.gather_to(bd, "m1", lo0, gn)
        g.gather_to(bd, "m1", lo1, gn)
    return g


def emit_gen_gather_only():
    g = GBlock()
    four_vec = g.load("%[ts]", 12 - 8)
    g2 = gen_gathers(four_vec)
    for o in g2.ops:
        o.idx = len(g.ops)
        g.ops.append(o)
    args = "const HVX_Vector* ts, const HVX_Vector* go, const uint32_t gb[8], HVX_Vector* gn"
    ins = '[ts] "r"(ts + 8), [gb] "r"(gb)'
    outs = '[go] "+r"(go), [gn] "+r"(gn)'
    pre = ["r0 = memw(%[gb]+#24); r1 = memw(%[gb]+#28)", "m0 = r0", "m1 = r1"]
    return emit("gen_gather_only_blk", args, g, ins, pre, outs, extra=["r0", "r1", "m0", "m1"], sregs=(2, 3, 4))


# ------------------------------------------------------------------------------------------------ Block 3: Synth (+ Gather)
def gen_synth(t_half: bool, with_gathers: bool):
    """Consume 24 gathered vectors -> logits + softmax -> streaming 4-tap RGBA8 bilinear + Q6 blend -> RGBA8.

    Table ts (Ts+8):
      [0] c2_b (bytes 2), [1] -10640 (Vh), [2] 29012 (Vh), [3] 2047 (Vh),
      [4] 178 (Vh), [5] 915 (Vh), [6] 3934 (Vh), [7] 11357 (Vh), [8] 16380 (Vh),
      [9] 0x8000 (Vh), [10] t_pair ([t1_q15, t2_q15], if !t_half), [11] lut32_shuf (vlut16 table),
      [12] 4 (Vw, if with_gathers)
    Fractions fr (fr+4):
      [0..3] fxy_img[0..3] (lo=fx, hi=fy), [4..7] fx15_01, fy15_01, fx15_23, fy15_23
    """
    g = GBlock()

    def Ts(i):
        return g.load("%[ts]", i - 8)

    def Q(i):
        return ("%[gda]", i - 8) if i < 16 else ("%[gdb]", i - 24)

    zero = g.zero()

    # 1. Packed-Vh bilinear logit interpolation for (0,1) and (2,3) -> l_01, l_23 (signed Q10 Vh)
    def logit_pair(p_idx):
        w0_a = g.load(*Q(16 + 4 * p_idx + 0))
        w1_a = g.load(*Q(16 + 4 * p_idx + 1))
        w0_b = g.load(*Q(16 + 4 * p_idx + 2))
        w1_b = g.load(*Q(16 + 4 * p_idx + 3))
        fx15 = g.load("%[fr]", 4 + 2 * p_idx - 4)
        fy15 = g.load("%[fr]", 5 + 2 * p_idx - 4)
        t00 = g.she_h(w0_b, w0_a)
        t10 = g.sho_h(w0_b, w0_a)
        t01 = g.she_h(w1_b, w1_a)
        t11 = g.sho_h(w1_b, w1_a)
        v0 = g.add_h(t00, g.mpy_h_s1_rnd_sat(g.subs_h(t10, t00), fx15))
        v1 = g.add_h(t01, g.mpy_h_s1_rnd_sat(g.subs_h(t11, t01), fx15))
        return g.add_h(v0, g.mpy_h_s1_rnd_sat(g.subs_h(v1, v0), fy15))

    l_01 = logit_pair(0)
    l_23 = logit_pair(1)

    # 2. Overflow-safe max across 4 hypotheses (duplicated in both halfwords of each pixel word)
    m_pair = g.max_h(l_01, l_23)
    m_max = g.max_h(g.she_h(m_pair, m_pair), g.sho_h(m_pair, m_pair))

    # 3. Packed-Vh exp_neg_q14(l - m) for both pairs!
    c_min, c_lge, c_2047 = Ts(1), Ts(2), Ts(3)
    c4, c3, c2, c1, c0 = Ts(4), Ts(5), Ts(6), Ts(7), Ts(8)

    def exp_pair(lv):
        dx = g.max_h(g.subs_h(lv, m_max), c_min)
        z = g.add_h(g.add_h(dx, dx), g.mpy_h_s1_rnd_sat(dx, c_lge))
        k_sh = g.sub_h(zero, g.asr_h(z, "r10"))      # -(z >> 11) in [0, 15]
        u = g.asl_h(g.and_(z, c_2047), "r11")        # (z & 2047) << 4 in [0, 32752]
        p = g.add_h(g.mpy_h_s1_rnd_sat(c4, u), c3)
        p = g.add_h(g.mpy_h_s1_rnd_sat(p, u), c2)
        p = g.add_h(g.mpy_h_s1_rnd_sat(p, u), c1)
        p = g.add_h(g.mpy_h_s1_rnd_sat(p, u), c0)
        return g.asr_hv(p, k_sh)

    wt_01 = exp_pair(l_01)
    wt_23 = exp_pair(l_23)
    if not t_half:
        tp = Ts(10)
        wt_01 = g.mpy_h_s1_rnd_sat(wt_01, tp)
        wt_23 = g.mpy_h_s1_rnd_sat(wt_23, tp)

    # 4. Halfword 32-entry vlut16 reciprocal + 1-step NR -> Q14 weights a_01, a_23!
    s02_13 = g.add_h(wt_01, wt_23)
    denom = g.add_h(g.she_h(s02_13, s02_13), g.sho_h(s02_13, s02_13))
    is_z = g.cmp_eq_h(denom, zero)
    lz = g.cl0_uh(denom)
    x_u16 = g.asl_hv(denom, lz)
    idx_b = g.lsr_uh(g.xor(x_u16, Ts(9)), "r12")     # ((x_u16 ^ 0x8000) >> 10) in [0..31] in even bytes!
    lut_t = Ts(11)
    y0_p = g.vlut16(idx_b, lut_t, "r5")              # bank 0 (r5 = 0, Rt8 in r0..r7!)
    g.vlut16_or(y0_p, idx_b, lut_t, "r6")            # bank 1 (r6 = 1, Rt8 in r0..r7!)
    y0 = y0_p.lo                                     # even-byte lookups -> 64 halfwords!
    xy = g.mulhi_uh(x_u16, y0)
    err = g.sub_h(zero, xy)                          # (65536 - xy) mod 65536
    y1 = g.mulhi_uh(y0, err)                         # Q14 reciprocal in [16384, 32767]!

    a_01 = g.mux(is_z, zero, g.mulhi_uh(g.asl_hv(wt_01, lz), y1))
    a_23 = g.mux(is_z, zero, g.mulhi_uh(g.asl_hv(wt_23, lz), y1))

    # 5. Streaming 4-tap RGBA8 bilinear -> Q6 blend (reads ONLY 4 packed fxy vectors!)
    c2_b = Ts(0)
    acc_rb, acc_ga = None, None
    for k in range(4):
        fxy = g.load("%[fr]", k - 4)                 # [fx, 0, fy, 0] bytes per pixel word!
        fxy_b = g.she_b(fxy, fxy)                    # [fx, fx, fy, fy] bytes per pixel word!
        wp = g.pair()
        g.she_h(fxy_b, fxy_b, d=wp.hi)               # [fx, fx, fx, fx] bytes!
        g.not_(wp.hi, d=wp.lo)                       # [255-fx, 255-fx, 255-fx, 255-fx]!

        top_p = g.pair()
        g.load(*Q(4 * k + 0), d=top_p.lo)
        g.load(*Q(4 * k + 1), d=top_p.hi)
        w0 = g.mpa_ub(top_p, wp)
        g.addacc_ub(w0, top_p.lo, c2_b)

        bot_p = g.pair()
        g.load(*Q(4 * k + 2), d=bot_p.lo)
        g.load(*Q(4 * k + 3), d=bot_p.hi)
        w1 = g.mpa_ub(bot_p, wp)
        g.addacc_ub(w1, bot_p.lo, c2_b)

        top_rb = g.lsr_uh(w0.lo, "r8")   # >> 2
        bot_rb = g.lsr_uh(w1.lo, "r8")
        top_ga = g.lsr_uh(w0.hi, "r8")
        bot_ga = g.lsr_uh(w1.hi, "r8")

        fy_dup = g.asl_h(g.sho_h(fxy, fxy), "r9")    # [fy<<7, fy<<7] halfwords!
        crb = g.add_h(top_rb, g.mpy_h_s1_rnd_sat(g.sub_h(bot_rb, top_rb), fy_dup))
        cga = g.add_h(top_ga, g.mpy_h_s1_rnd_sat(g.sub_h(bot_ga, top_ga), fy_dup))

        av = a_01 if k < 2 else a_23
        ak = g.she_h(av, av) if (k & 1) == 0 else g.sho_h(av, av)
        prb = g.mpy_h_s1_rnd_sat(crb, ak)
        pga = g.mpy_h_s1_rnd_sat(cga, ak)
        acc_rb = prb if acc_rb is None else g.add_h(acc_rb, prb)
        acc_ga = pga if acc_ga is None else g.add_h(acc_ga, pga)

    out_rgba = g.asr_hub_rnd_sat(acc_ga, acc_rb, "r7")    # >> 5 rnd sat -> RGBA8! (r7 = 5, Rt8 in r0..r7!)
    g.store("%[out]", 0, out_rgba)

    if with_gathers:
        g_head = GBlock()
        four_vec = g_head.load("%[ts]", 12 - 8)
        g_gat = gen_gathers(four_vec)
        gat_ops = g_head.ops + g_gat.ops
        g = merge(g.ops, gat_ops)
    return g


def emit_gen_synth(t_half: bool, with_gathers: bool):
    name = "gen_synth_" + ("half" if t_half else "ts") + ("_gather" if with_gathers else "") + "_blk"
    args = "const HVX_Vector* ts, const HVX_Vector* gd, const HVX_Vector* fr, HVX_Vector* out"
    ins = '[ts] "r"(ts + 8), [gda] "r"(gd + 8), [gdb] "r"(gd + 24), [fr] "r"(fr + 4), [out] "r"(out)'
    outs = ""
    pre = [
        "r5 = #0; r6 = #1; r7 = #5; r8 = #2",
        "r9 = #7; r10 = #11; r11 = #4; r12 = #10",
    ]
    extra = ["r5", "r6", "r7", "r8", "r9", "r10", "r11", "r12"]
    sregs = ()
    if with_gathers:
        args += ", const HVX_Vector* go, const uint32_t gb[8], HVX_Vector* gn"
        ins += ', [gb] "r"(gb)'
        outs = '[go] "+r"(go), [gn] "+r"(gn)'
        pre += ["r0 = memw(%[gb]+#24); r1 = memw(%[gb]+#28)", "m0 = r0", "m1 = r1"]
        extra += ["r0", "r1", "m0", "m1"]
        sregs = (2, 3, 4)
    return emit(name, args, gen_synth(t_half, with_gathers), ins, pre, outs, extra,
                sregs=sregs, spread=SPREAD if with_gathers else 0)


BLOCKS = {
    "gen_addr_fast14": lambda: emit_gen_addr(True),
    "gen_addr_general": lambda: emit_gen_addr(False),
    "gen_gather_only": emit_gen_gather_only,
    "gen_synth_half": lambda: emit_gen_synth(True, False),
    "gen_synth_half_gather": lambda: emit_gen_synth(True, True),
    "gen_synth_ts": lambda: emit_gen_synth(False, False),
    "gen_synth_ts_gather": lambda: emit_gen_synth(False, True),
}


def main():
    out = [
        "// SPDX-License-Identifier: GPL-3.0-or-later",
        "// Generated by kernels/gen/gen_tier2_asm.py -- do not edit; regenerate.",
        "#pragma once",
        "#include <stdint.h>",
        "#ifdef __hexagon__",
        "#include <hexagon_types.h>",
        "namespace tf_gen_asm {",
    ]
    stats = {}
    for name, fn in BLOCKS.items():
        text, n = fn()
        stats[name] = n
        out.append(text)
    out += ["}  // namespace tf_gen_asm", "#endif", ""]
    if "--stats" in sys.argv:
        for k, v in stats.items():
            print(f"  {k:24s}: {v:3d} packets")
    else:
        sys.stdout.write("\n".join(out))


if __name__ == "__main__":
    main()

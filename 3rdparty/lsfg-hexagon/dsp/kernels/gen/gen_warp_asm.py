#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generator of the packed HVX blocks of the flow engine's warping passes (kernels/warp_asm.h): pass0 and delta5, one chunk of
32 pixels a call (pass0_hvx.h and delta5_hvx.h call them and describe the pipeline; pass0_twin.py and delta5_twin.py are the
arithmetic), and the motion pass, a row a call (motion_hvx.h, twin_conv.twin_motion). hvx_sched.py schedules them and explains why this is not left to the compiler.

  $python -X utf8 gen_warp_asm.py > warp_asm.h          (--stats: the packet counts only)

Two ways to issue a chunk's gathers, both here, because only a device can say which is faster there (debug bits 1024 and 65536,
tf_flow.cpp): "direct", from the position blocks, back to back; or "spread": the position blocks only store the gathers' offset
vectors and the arithmetic block of the chunk before issues them, SPREAD packets apart, between its own instructions (names
with _store and _gather). The threads share one gather unit: back to back 32-48 gathers hold the thread while it is busy, spread
out they run behind the arithmetic, whose own loads from VTCM then queue behind them.

Quantities written "xy" hold x in the low and y in the high halfword of every word.
"""
from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from hvx_sched import Block, Half, Ptr, best, merge  # noqa: E402

CLOB = [f"v{i}" for i in range(32)]
SPREAD = 3


def emit(name, args, g, ins, pre, outs="", extra=(), sregs=(), dregs=(), spread=0, **kw):
    packets, lines, how = best(g, sregs=sregs, dregs=dregs, spread=spread, **kw)
    regs = {f"r{i}" for i in sregs} | {f"r{i + j}" for i in dregs for j in (0, 1)} | set(extra)
    body = [f'"{{ {x} }}\\n"' for x in pre] + [f'"{x}\\n"' for x in lines]
    clob = CLOB + ["q0", "q1", "q2", "q3"] + sorted(regs, key=lambda r: (r[0] != "r", len(r), r)) + ["memory"]
    return (f"// {sum(o.n for p in packets for o in p)} instructions in {len(lines)} packets (schedule {how})\n"
            f"inline void {name}({args}) {{\n  __asm__ volatile(\n      " + "\n      ".join(body) + f"\n      : {outs}\n      : {ins}\n      : "
            + ", ".join(f'"{c}"' for c in clob) + ");\n}\n"), len(lines)


def weights(g, f):
    """A fraction vector xy -> the vertical byte weights (pair: 255 - fy, fy in every byte) and fx << 8 in every halfword."""
    wp = g.pair()
    fyy = g.sho_h(f, f)
    g.she_b(fyy, fyy, d=wp.hi)
    g.not_(wp.hi, d=wp.lo)
    fxx = g.she_h(f, f)
    return wp, g.lalign(fxx, fxx, "#1")          # (a pixel's top byte is 0)


def horizontal(g, a, b, fx8):
    """a + floor((b - a) fx / 256) for halfwords a, b: the high half of an unsigned product, less 256 fx where b < a."""
    q = g.cmp_gt_uh(a, b)
    m = g.mulhi_uh(g.sub_h(b, a), fx8)
    x = g.add_h(a, m)
    g.condsub_h(q, x, fx8)
    return x


# ------------------------------------------------------------------------------------------------ delta5
def d5_mix():
    """Warped features (lerps of 32 gathered words a pixel) -> 36 correlations -> the four outputs of 32 pixels.
    Table t (vectors): [k] m_k, [9 + k] 16 C_k, [18] bytes 8, [19] bytes 0xF0, [20] halfwords 8192, [21 + c] B_c. bp: the
    neighbourhoods' first texels: [0] / [1] cur's two planes, [2] / [3] prev's."""
    g = Block()

    def T(i):
        return g.load("%[ta]" if i < 16 else "%[tb]", i - 8 if i < 16 else i - 24)

    def Q(i):   # gathered word vector i of the chunk
        return ("%[qa]", i - 8) if i < 16 else ("%[qb]", i - 24)
    eight, hi4 = T(18), T(19)
    acc = [T(21 + c) for c in range(4)]
    one = [None]
    ptr = [Ptr("%[p0]"), Ptr("%[p1]")]

    def lerp(v):   # -> (Wh[2], Wl[2]) of volume v
        wp, fx8 = weights(g, g.load("%[f]", v))
        Wh, Wl = [], []
        for p in range(2):
            lr = []
            for c in range(2):
                a = g.pair()
                g.load(*Q(8 * v + 2 * c + p), d=a.lo)
                g.load(*Q(8 * v + 4 + 2 * c + p), d=a.hi)
                x = g.mpa_ub(a, wp)
                g.addacc_ub(x, a.lo, eight)
                lr.append(x)
            X = [horizontal(g, lr[0].lo, lr[1].lo, fx8), horizontal(g, lr[0].hi, lr[1].hi, fx8)]
            Wh.append(g.sho_b(X[1], X[0]))
            Wl.append(g.and_(g.she_b(X[1], X[0]), hi4))
        return Wh, Wl
    for j in range(2):
        W = [lerp(j), lerp(j + 2)]
        if one[0] is None:
            one[0] = T(20)
        for k in range(9):
            if k == 0:
                for p in range(2):
                    g.set_ptr(ptr[p], "%[bp]", 4 * (2 * j + p))
            F = [g.loadu_step(ptr[p], "%[rs8]" if k % 3 == 2 else "#4") for p in range(2)]
            m, C = T(k), T(9 + k)
            c = []
            for s in range(2):
                Wh, Wl = W[s]
                Sh = g.rmpy(Wh[0], F[0])
                g.rmpy(Wh[1], F[1], acc=Sh)
                Sl = g.rmpy(Wl[0], F[0])
                g.rmpy(Wl[1], F[1], acc=Sl)
                g.aslacc_w(Sl, Sh, "r5")
                c.append(g.add_w(g.mpye_wuh(Sl, m), C))
            pk = g.min_uh(g.asr_wuh_sat(c[1], c[0], "r6"), one[0])
            for i in range(2):
                d = g.memd("%[rt]", ((9 * j + k) * 4 + 2 * i) * 4)
                g.dmpy_hr(pk, Half(d, False), acc=acc[2 * i])
                g.dmpy_hr(pk, Half(d, True), acc=acc[2 * i + 1])
    o = g.asr_hub_sat(g.sho_h(acc[3], acc[1]), g.sho_h(acc[2], acc[0]), "r7")
    g.store("%[o]", 0, o)
    return g


def d5_gathers():
    """The next chunks' gathers, from the offsets the position blocks stored (go, in order): 16 coarse samples (4 a volume:
    base gb[v]) into gc, 32 feature words (4 taps of 2 planes a volume: bases gb[4 + 2 (v & 1) + plane]) into gf."""
    g = Block()
    off, gc, gf = Ptr("%[go]"), Ptr("%[gc]"), Ptr("%[gf]")
    for v in range(4):
        b = g.memw("%[gb]", 4 * v)
        for _ in range(4):
            g.gather_to(b, "m1", g.load_step(off), gc)
    for v in range(4):
        b = [g.memw("%[gb]", 4 * (4 + 2 * (v & 1) + p)) for p in range(2)]
        for _ in range(4):
            o = g.load_step(off)
            for p in range(2):
                g.gather_to(b[p], "m0", o, gf)
    return g


def emit_d5_mix(gathers=False, spread=SPREAD):
    g = d5_mix()
    if gathers:
        g = merge(g.ops, d5_gathers().ops)
    args = "const HVX_Vector* t, const HVX_Vector* q, const HVX_Vector* f, const int32_t* rt, const uint32_t bp[4], int rs, void* o"
    ins = '[ta] "r"(t + 8), [tb] "r"(t + 24), [qa] "r"(q + 8), [qb] "r"(q + 24), [f] "r"(f), [rt] "r"(rt), [bp] "r"(bp), [rs8] "r"(rs - 8), [o] "r"(o)'
    outs = '[p0] "=&r"(p0), [p1] "=&r"(p1)'
    pre = ["r5 = #8; r6 = #9; r7 = #3"]
    extra = ["r5", "r6", "r7"]
    if gathers:
        args += ", const HVX_Vector* go, const uint32_t gb[10], HVX_Vector* gc, HVX_Vector* gf"
        ins += ', [gb] "r"(gb)'
        outs += ', [go] "+r"(go), [gc] "+r"(gc), [gf] "+r"(gf)'
        pre += ["r0 = memw(%[gb]+#32); r1 = memw(%[gb]+#36)", "m0 = r0", "m1 = r1"]
        extra += ["m0", "m1"]
    text, n = emit("d5_mix_gather_blk" if gathers else "d5_mix_blk", args, g, ins, pre, outs, extra, sregs=(2, 3, 4) if gathers else (), dregs=(0, 8, 10),
                   spread=spread if gathers else 0)
    return text.replace(") {\n  __asm__", ") {\n  uint32_t p0, p1;\n  __asm__", 1), n


def d5_coarse(ts, direct):
    """The coarse samples of the four volumes at p + k up(p): 16 gathers (direct) or their offsets stored; the fractions stored.
    Table t (vectors): [0] 0x8000 halfwords, [1] 0x00FF00FF, [2] rx | ry << 16, [3] wc | hc << 16, [4] 4 (words), [5] the coarse
    row stride, [6] i * 256 rx. Scalars: lo (the chunk's x constant), cy (the row's), bb (its whole texels), cs4 = 4 | stride
    << 16; ts: k0..k3 = the timestamp's multipliers, else (s + 1) >> 1."""
    g = Block()

    def T(i):
        return g.load("%[t]", i - 4)
    flip, m255, rr, chi, four, cs = T(0), T(1), T(2), T(3), T(4), T(5)
    zero = g.zero()
    cyx = g.pair()
    g.add_w(T(6), g.splat("%[lo]"), d=cyx.lo)
    g.splat("%[cy]", d=cyx.hi)
    bb = g.splat("%[bb]")
    for v in range(4):
        s = g.xor(g.loadu(f"%[u{v}]"), flip)
        d = g.mul_hr_rnd(s, f"%[k{v}]") if ts else g.avg_h_rnd(s, zero)
        t = g.add_ww(g.mpy_hus(d, rr), cyx)
        xc = g.sho_h(t.hi, t.lo)
        g.store("%[f]", v, g.and_(xc, m255))
        ip = g.min_h(g.max_h(g.add_h(g.asr_h(xc, "r5"), bb), zero), chi)
        o0 = g.dmpy_hr(ip, "%[cs4]")
        o1, o2 = g.add_w(o0, four), g.add_w(o0, cs)
        for i, o in enumerate((o0, o1, o2, g.add_w(o1, cs))):
            if direct:
                g.gather(f"%[b{v}]", "m0", o, "%[o]", 4 * v + i - 8)
            else:
                g.store("%[o]", 4 * v + i - 8, o)
    return g


def emit_d5_coarse(ts=False, direct=True):
    ins = ", ".join([f'[u{v}] "r"(u[{v}])' for v in range(4)]
                    + ['[t] "r"(t + 4)', '[lo] "r"(lo)', '[cy] "r"(cy)', '[bb] "r"(bb)', '[cs4] "r"(cs4)', '[f] "r"(f)', '[o] "r"(o + 8)']
                    + ([f'[b{v}] "r"(gb[{v}])' for v in range(4)] + ['[mu] "r"(gb[9])'] if direct else [])
                    + ([f'[k{v}] "r"(k[{v}])' for v in range(4)] if ts else []))
    return emit("d5_coarse" + ("" if direct else "_store") + ("_ts_blk" if ts else "_blk"),
                "const HVX_Vector* t, const uint16_t* const u[4], int lo, int cy, int bb, int cs4, HVX_Vector* f, HVX_Vector* o"
                + (", const uint32_t gb[10]" if direct else "") + (", const int32_t k[4]" if ts else ""), d5_coarse(ts, direct), ins,
                ["r5 = #8; m0 = %[mu]" if direct else "r5 = #8"], extra=["r5", "m0"] if direct else ["r5"])


def d5_taps(direct):
    """The displacements from the gathered coarse samples and the warped features' footprints: 32 gathers (direct) or the offsets
    of their 16 texels (each gathered from two planes) stored; the fractions stored. Table t: [7] 256 halfwords, [8] ~3, [1] 0x00FF00FF,
    [9] i, [10] / [11] the corner's lower / upper limits, [4] 4, [12] the feature row stride."""
    g = Block()

    def T(i):
        return g.load("%[t]", i - 4) if i < 12 else g.load("%[t2]", i - 12)
    h256, m4, m255, flo, fhi, four, rs = T(7), T(8), T(1), T(10), T(11), T(4), T(12)
    pxy = g.add_h(T(9), g.splat("%[pxy]"))
    for v in range(4):
        f = g.load("%[f]", v)
        wy = g.sho_h(f, g.sub_h(h256, f))
        q = [g.load("%[c]", 4 * v + i - 8) for i in range(4)]
        lx, ly, rx, ry = (g.and_(g.dmpy_hh(sh(q[a + 2], q[a]), wy), m4) for a in range(2) for sh in (g.she_h, g.sho_h))
        tx = g.mpyie_wuh(g.sub_w(rx, lx), f)
        g.aslacc_w(tx, lx, "r5")
        ty = g.mpyie_wuh(g.sub_w(ry, ly), f)
        g.aslacc_w(ty, ly, "r5")
        m = g.round_wh(ty, tx)
        g.store("%[fo]", v, g.and_(m, m255))
        ip = g.min_h(g.max_h(g.add_h(g.asr_h(m, "r5"), pxy), flo), fhi)
        o0 = g.dmpy_hr(ip, "%[rs4]")
        o1, o2 = g.add_w(o0, four), g.add_w(o0, rs)
        for i, o in enumerate((o0, o1, o2, g.add_w(o1, rs))):
            if direct:
                for p in range(2):
                    j = 8 * v + 2 * i + p
                    g.gather(f"%[b{2 * (v & 1) + p}]", "m0", o, "%[o]" if j < 16 else "%[o2]", j - 8 if j < 16 else j - 24)
            else:
                g.store("%[o]", 4 * v + i - 8, o)
    return g


def emit_d5_taps(direct=True):
    ins = '[t] "r"(t + 4), [t2] "r"(t + 12), [pxy] "r"(pxy), [rs4] "r"(rs4), [f] "r"(f), [c] "r"(c + 8), [fo] "r"(fo), [o] "r"(o + 8)'
    if direct:
        ins += ', [o2] "r"(o + 24), [mu] "r"(gb[8]), ' + ", ".join(f'[b{v}] "r"(gb[{4 + v}])' for v in range(4))
    return emit("d5_taps" + ("_blk" if direct else "_store_blk"),
                "const HVX_Vector* t, const HVX_Vector* c, const HVX_Vector* f, int pxy, int rs4, HVX_Vector* fo, HVX_Vector* o"
                + (", const uint32_t gb[10]" if direct else ""), d5_taps(direct), ins, ["r5 = #8; m0 = %[mu]" if direct else "r5 = #8"],
                extra=["r5", "m0"] if direct else ["r5"])


# ------------------------------------------------------------------------------------------------ pass0
def p0_taps(ts, direct):
    """pass0's two warps of a chunk: the gathers of cur's 4 x 4 texels (B, by mzw) and of prev's 2 x 2 (A, by mxy), 2 planes each
    (direct), or their offsets stored; the two fractions stored. Table t (vectors): [0] 0x8000 halfwords, [1] 0x00FF00FF, [2] i, [3] / [4] A's corner limits,
    [5] / [6] B's, [7] 4 (words), [8] the row stride, [9] -1. ts: k0 / k1 = the timestamp's multipliers of A and B, else (s + 1) >> 1."""
    g = Block()

    def T(i):
        return g.load("%[t]", i - 4)
    flip, m255, four, rs = T(0), T(1), T(7), T(8)
    zero = g.zero()
    pxy = g.add_h(T(2), g.splat("%[pxy]"))
    for v in range(2):
        s = g.xor(g.loadu(f"%[u{v}]"), flip)
        d = g.mul_hr_rnd(s, f"%[k{v}]") if ts else g.avg_h_rnd(s, zero)
        g.store("%[f]", v, g.and_(d, m255))
        at = g.add_h(pxy, T(9)) if v else pxy      # B's footprint starts one texel up and left
        ip = g.min_h(g.max_h(g.add_h(g.asr_h(d, "r5"), at), T(3 + 2 * v)), T(4 + 2 * v))
        row = g.dmpy_hr(ip, "%[rs4]")
        n = 4 if v else 2
        for r in range(n):
            o = row
            for c in range(n):
                k = 4 * r + c if v else 16 + 2 * r + c
                if direct:
                    for q in range(2):
                        j = 2 * k + q
                        g.gather(f"%[b{2 * v + q}]", "m0", o, ("%[oa]", "%[ob]", "%[oc]")[j // 16], j % 16 - 8)
                else:
                    g.store("%[oa]" if k < 16 else "%[ob]", k % 16 - 8, o)
                if c + 1 < n:
                    o = g.add_w(o, four)
            if r + 1 < n:
                row = g.add_w(row, rs)
    return g


def emit_p0_taps(ts=False, direct=True):
    ins = ", ".join([f'[u{v}] "r"(u{v})' for v in range(2)]
                    + ['[t] "r"(t + 4)', '[pxy] "r"(pxy)', '[rs4] "r"(rs4)', '[f] "r"(f)', '[oa] "r"(o + 8)', '[ob] "r"(o + 24)']
                    + ([f'[b{v}] "r"(gb[{v}])' for v in range(4)] + ['[oc] "r"(o + 40)', '[mu] "r"(gb[4])'] if direct else [])
                    + ([f'[k{v}] "r"(k[{v}])' for v in range(2)] if ts else []))
    return emit("p0_taps" + ("" if direct else "_store") + ("_ts_blk" if ts else "_blk"),
                "const HVX_Vector* t, const void* u0, const void* u1, int pxy, int rs4, HVX_Vector* f, HVX_Vector* o"
                + (", const uint32_t gb[5]" if direct else "") + (", const int32_t k[2]" if ts else ""), p0_taps(ts, direct), ins,
                ["r5 = #8; m0 = %[mu]" if direct else "r5 = #8"], extra=["r5", "m0"] if direct else ["r5"])


def p0_corr():
    """A's texel and cur's nine, 8 channels, -> the nine correlations of 32 pixels in P4 (planes 0-3, 4-7, 8). With V the exact
    vertical lerp of bytes and X = Vl + floor((Vr - Vl) fx / 256), the pass's 12-bit value floor(T / 4096) is X >> 4.
    Table t (vectors): [k] m_k, [9 + k] c_k + 2^15."""
    g = Block()

    def T(i):
        return g.load("%[ta]" if i < 16 else "%[tb]", i - 8 if i < 16 else i - 24)

    def Q(i):
        return (("%[qa]", "%[qb]", "%[qc]")[i // 16], i % 16 - 8)
    zero = g.zero()

    def vert(i0, i1, wp):
        x = g.pair()
        g.load(*Q(i0), d=x.lo)
        g.load(*Q(i1), d=x.hi)
        y = g.mpa_ub(x, wp)
        g.addacc_ub(y, x.lo, zero)
        return y

    def twelve(a, b, fx8):
        return g.lsr_uh(horizontal(g, a, b, fx8), "r5")
    wp, fx8 = weights(g, g.load("%[f]", 0))
    A = []
    for p in range(2):
        l, r = vert(32 + p, 36 + p, wp), vert(34 + p, 38 + p, wp)
        A += [twelve(l.lo, r.lo, fx8), twelve(l.hi, r.hi, fx8)]
    wp, fx8 = weights(g, g.load("%[f]", 1))
    out = []
    for dy in range(3):
        Sm = [None] * 3
        for p in range(2):
            V = [vert(8 * dy + 2 * c + p, 8 * (dy + 1) + 2 * c + p, wp) for c in range(4)]
            for h in range(2):
                for dx in range(3):
                    l, r = (V[dx].hi, V[dx + 1].hi) if h else (V[dx].lo, V[dx + 1].lo)
                    m = g.dmpy_hh(A[2 * p + h], twelve(l, r, fx8))
                    Sm[dx] = m if Sm[dx] is None else g.add_w(Sm[dx], m)
        for dx in range(3):
            t = 3 * dy + dx
            out.append(g.add_w(g.mpye_wuh(Sm[dx], T(t)), T(9 + t)))
            if t in (3, 7):   # four sums' high halfwords, saturated to bytes: bytes t - 3 .. t of every pixel word
                c = out[t - 3:t + 1]
                g.store("%[o0]" if t == 3 else "%[o1]", 0, g.asr_hub_sat(g.sho_h(c[3], c[1]), g.sho_h(c[2], c[0]), "r6"))
    g.store("%[o2]", 0, g.asr_hub_sat(zero, g.sho_h(zero, out[8]), "r6"))
    return g


def p0_gathers():
    """The next chunk's 40 gathers from the stored offsets: cur's 16 texels (bases gb[2], gb[3]: its two planes), then prev's 4."""
    g = Block()
    off, dst = Ptr("%[go]"), Ptr("%[gd]")
    for n, first in ((16, 2), (4, 0)):
        b = [g.memw("%[gb]", 4 * (first + p)) for p in range(2)]
        for _ in range(n):
            o = g.load_step(off)
            for p in range(2):
                g.gather_to(b[p], "m0", o, dst)
    return g


def emit_p0_corr(gathers=False, spread=SPREAD):
    g = p0_corr()
    args = "const HVX_Vector* t, const HVX_Vector* q, const HVX_Vector* f, void* o, int op"
    ins = ('[ta] "r"(t + 8), [tb] "r"(t + 24), [qa] "r"(q + 8), [qb] "r"(q + 24), [qc] "r"(q + 40), [f] "r"(f), [o0] "r"(o), '
           '[o1] "r"((uint8_t*)o + op), [o2] "r"((uint8_t*)o + 2 * op)')
    outs, pre, extra = "", ["r5 = #4; r6 = #0"], ["r5", "r6"]
    if gathers:
        g = merge(g.ops, p0_gathers().ops)
        args += ", const HVX_Vector* go, const uint32_t gb[5], HVX_Vector* gd"
        ins += ', [gb] "r"(gb)'
        outs = '[go] "+r"(go), [gd] "+r"(gd)'
        pre += ["r0 = memw(%[gb]+#16)", "m0 = r0"]
        extra += ["m0"]
    return emit("p0_corr_gather_blk" if gathers else "p0_corr_blk", args, g, ins, pre, outs, extra, sregs=(0, 1, 2, 3) if gathers else (),
                spread=spread if gathers else 0)


# ------------------------------------------------------------------------------------------------ the motion pass
def mo_row(skip):
    """64 pixels of the motion pass (motion_hvx.h motion_row: fc::MotionParams, twin_conv.twin_motion), both halves: dm = conv + 2 x the
    coarser motion (saturating), the mask at p + k dm (bilinear, border clamp) and the two products. Table t (vectors): [0] 0x8000
    halfwords, [1] Ms, [2 + c] Mg[c] >> 16, [6 + c] Mg[c] & 0xFFFF (halfwords), [10] / [11] 32768 wm + 32768 / 32768 hm - 32768,
    [12] wm | (hm - 1) << 16, [13] 0 | 1 << 16, [14] 64, [15] by.
    Exact rewrites of motion_row's steps: g = round(dm M 2^gpre / 2^(32 + Rg)) from the two 16-bit halves of M (floors compose);
    the texel position in packed halfwords (twice the Q15 position: the whole part high, a Q16 fraction low; + 1 in x, the pair
    image's border entry); the vertical lerp v = 256 t + ((b - t) fy + 64 >> 7) and the horizontal one v0 + ((v1 - v0) fx16 + 2^15
    >> 16), both modulo 2^16."""
    g = Block()
    P = {c: Ptr(f"%[{c}]") for c in ("r0", "r1", "r2", "r3", "s0", "s1", "s2", "s3", "o0", "o1", "o2", "o3", "f0", "bx")}

    def T(i):
        return g.load("%[t]", i - 8)
    flip, zero = T(0), g.zero()
    f0, bx = g.load_step(P["f0"]), g.load_step(P["bx"])
    for hh in range(2):
        dm, pos = [], []
        for c in (2 * hh, 2 * hh + 1):
            x = g.xor(g.load_step(P[f"r{c}"]), flip)
            if skip:
                y = g.xor(g.load_step(P[f"s{c}"]), flip)
                x = g.adds_h(x, g.adds_h(y, y))
            dm.append(x)
            hi, lo = g.mpy_hh(x, T(2 + c)), g.mpy_hus(x, T(6 + c))
            w = []
            for a, b in ((hi.lo, lo.lo), (hi.hi, lo.hi)):
                g.asracc_w(a, b, "r5")                           # floor(dm M / 2^16)
                w.append(g.asr_w(a, "r3"))
            gc = g.adds_h(g.asr_wh_rnd_sat(w[1], w[0], "r7"), T(15) if c & 1 else bx)
            p2 = g.mpy_hr(gc, "%[hm2]" if c & 1 else "%[wm2]")   # twice grid x size
            off = T(11 if c & 1 else 10)
            pos.append([g.add_w(p2.lo, off), g.add_w(p2.hi, off)])
        lim, oney = T(12), T(13)
        ot, ob, fr = g.pair(), g.pair(), []
        for e in range(2):   # even pixels, odd pixels
            x2, y2 = pos[0][e], pos[1][e]
            ip = g.sho_h(y2, x2)
            fr.append(g.she_h(y2, x2))                           # Q16 fractions xy
            g.dmpy_hr(g.min_h(g.max_h(ip, zero), lim), "%[as4]", d=ot.hi if e else ot.lo)
            g.dmpy_hr(g.min_h(g.max_h(g.add_h(ip, oney), zero), lim), "%[as4]", d=ob.hi if e else ob.lo)
        m0, m1 = g.gather_hw("%[ap]", "m0", ot, "%[gd]", 2 * hh), g.gather_hw("%[ap]", "m0", ob, "%[gd]", 2 * hh + 1)
        tv, bv = g.load("%[gd]", 2 * hh, after=m0), g.load("%[gd]", 2 * hh + 1, after=m1)
        fy = g.avg_uh(g.sho_h(fr[1], fr[0]), zero)               # Q15, natural pixel order
        fx16 = g.she_h(fr[1], fr[0])
        t, b = g.zxt_ub(tv), g.zxt_ub(bv)                        # (left texels, right texels) as halfwords
        c64 = T(14)
        V = []
        for tq, bq in ((t.lo, b.lo), (t.hi, b.hi)):
            m = g.mpy_hh(g.sub_h(bq, tq), fy)
            x = g.asr_wh(g.add_w(m.hi, c64), g.add_w(m.lo, c64), "r3")
            V.append(g.add_h(x, g.lalign(tq, tq, "#1")))
        m = g.mpy_uh(g.sub_h(V[1], V[0]), fx16)
        f1 = g.add_h(V[0], g.round_uwuh(m.hi, m.lo))
        g.condsub_h(g.cmp_gt_uh(V[0], V[1]), f1, fx16)
        Ms = T(1)
        for i, c in enumerate((2 * hh, 2 * hh + 1)):
            y = dm[i]
            for f in (f0, f1):
                n = g.mpy_hus(y, f)
                y = g.asr_wh_rnd_sat(g.mulhi32(n.hi, Ms), g.mulhi32(n.lo, Ms), "r2")
            g.store_step(P[f"o{c}"], g.xor(y, flip))
    return g


def emit_mo_row(skip):
    packets, lines, how = best(mo_row(skip), limits=(32, 31, 30, 29, 28, 27, 26, 25, 24, 22, 20))
    names = [f"r{c}" for c in range(4)] + ([f"s{c}" for c in range(4)] if skip else []) + [f"o{c}" for c in range(4)]
    decl = "".join(f"  {'' if n[0] == 'o' else 'const '}uint16_t* {n} = {n[0]}[{n[1]}];\n" for n in names)
    outs = ", ".join(f'[{n}] "+r"({n})' for n in names + ["f0", "bx"])
    ins = '[t] "r"(t + 8), [wm2] "r"(k[0]), [hm2] "r"(k[1]), [as4] "r"(k[2]), [ap] "r"(ap), [gd] "r"(gd), [k] "r"(k)'
    pre = ["r5 = memw(%[k]+#20); r7 = memw(%[k]+#24)", "m0 = r5; r2 = memw(%[k]+#16)", "loop0(1f,r7)", "r5 = #16; r3 = #7; r7 = memw(%[k]+#12)"]
    body = [f'"{{ {x} }}\\n"' for x in pre] + ['"1:\\n"'] + [f'"{x}\\n"' for x in lines[:-1]] + [f'"{lines[-1]}:endloop0\\n"']
    clob = CLOB + ["q0", "q1", "q2", "q3", "r2", "r3", "r5", "r7", "m0", "lc0", "sa0", "memory"]
    return (f"// {sum(o.n for p in packets for o in p)} instructions in {len(lines)} packets a 64-pixel block (schedule {how}); k: 2 wm and 2 hm (both halfwords),\n"
            "// 2 | 2 aps << 16, the grid product's last shift, Rs, the pair image's bytes - 1, the number of blocks\n"
            f"inline void {'mo_row_skip' if skip else 'mo_row'}(const HVX_Vector* t, const uint16_t* const r[4], " + ("const uint16_t* const s[4], " if skip else "")
            + f"const uint16_t* f0, const uint16_t* bx, uint16_t* const o[4], const int32_t k[7], const uint16_t* ap, HVX_Vector* gd) {{\n{decl}"
            + "  __asm__ volatile(\n      " + "\n      ".join(body) + f"\n      : {outs}\n      : {ins}\n      : " + ", ".join(f'"{c}"' for c in clob) + ");\n}\n"), len(lines)


BLOCKS = {"d5_coarse": lambda: emit_d5_coarse(), "d5_coarse_ts": lambda: emit_d5_coarse(True), "d5_taps": emit_d5_taps, "d5_mix": emit_d5_mix,
          "d5_coarse_store": lambda: emit_d5_coarse(False, False), "d5_coarse_store_ts": lambda: emit_d5_coarse(True, False),
          "d5_taps_store": lambda: emit_d5_taps(False), "d5_mix_gather": lambda: emit_d5_mix(True),
          "p0_taps": lambda: emit_p0_taps(), "p0_taps_ts": lambda: emit_p0_taps(True), "p0_corr": emit_p0_corr,
          "p0_taps_store": lambda: emit_p0_taps(False, False), "p0_taps_store_ts": lambda: emit_p0_taps(True, False),
          "p0_corr_gather": lambda: emit_p0_corr(True), "mo_row_skip": lambda: emit_mo_row(True), "mo_row": lambda: emit_mo_row(False)}


def header() -> tuple:
    out = ["// SPDX-License-Identifier: GPL-3.0-or-later", "// Generated by kernels/gen_warp_asm.py -- do not edit; regenerate.", "#pragma once", "#include <stdint.h>",
           "#ifdef __hexagon__", "#include <hexagon_types.h>", "namespace warp {"]
    stats = {}
    for name, f in BLOCKS.items():
        text, stats[name] = f()
        out.append(text)
    return "\n".join(out + ["}  // namespace warp", "#endif", ""]), stats


def main():
    text, stats = header()
    if "--stats" in sys.argv:
        for s in stats.items():
            print(*s)
    else:
        sys.stdout.write(text)


if __name__ == "__main__":
    main()

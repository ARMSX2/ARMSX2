"""Generator of hand-scheduled Hexagon V73 HVX-128B inline assembly for BacterIA:
  - `bac_blk_g3_p1_nb4_u8` / `nb2`: 12->4 (GI=3, M-folded c1) 3x3 conv + ReLU -> P4 U8
  - `bac_blk_g4_p1_nb4_u8` / `nb2`: 16->4 (GI=4, c2/c3) 3x3 conv + ReLU -> P4 U8
  - `bac_c4_1x1_blk_u8`:            16->5 1x1 conv + requant + clamp + 5x spread vgather LUTs (w4 + h_next)

Reuses lsfg-hexagon's proven Hexagon V73 VLIW packet model (`hvx_sched.py`) and
linear-scan register allocator, using a single indirect plane-pointer array `p[3*GI]`
so each inline-asm block uses only 5 GPR inputs (zero compiler register pressure / spills).
"""
from __future__ import annotations

import sys
from pathlib import Path

GEN_DIR = Path(__file__).resolve().parent
OUT_DIR = GEN_DIR.parent

sys.path.insert(0, str(GEN_DIR))
import hvx_sched  # noqa: E402
import gen_conv_asm as gca  # noqa: E402


def build_bac_conv_p1(GI: int, NB: int, L: dict):
    """Build one 4-output-channel pass (NP=1, GI in {3, 4}, NB in {2, 4}) for 32*NB pixels.
    Inputs:
      %[p] : const uint8_t* const p[3*GI] (3 rows x GI planes at pixel x0, 128B aligned)
      %[o] : uint8_t* (output P4 plane at pixel x0, 128B aligned)
      %[w] : const int32_t* (weights starting at output group q: 4 * 9 * 4 int32s)
      %[t] : const HVX_Vector* (splat table for output group q: [0..3]=bias, [4..7]=M)
      %[R] : int (right shift R)
    Uses 2 alternating address registers (r3, r4) to prefetch p[gi] from %[p] without stalling.
    """
    ops, cnt = [], [0]

    def T(kind="t"):
        cnt[0] += 1
        return (kind, cnt[0])

    # Load 4 channel biases from %[t]+#0..3 into acc[0..3][0], copy to k=1..NB-1
    for j in range(4):
        a0 = gca.acc_reg(j, 0, NB)
        ops.append(gca.Op("vload", f"{{0}} = vmem(%[t]+#{j})", [a0], [], L["tload"]))
        for k in range(1, NB):
            a = gca.acc_reg(j, k, NB)
            ops.append(gca.Op("alu", "{0} = {1}", [a], [a0], L["alu"]))

    for gi in range(3 * GI):
        dy, g = divmod(gi, GI)
        ap = T("a")
        ops.append(gca.Op("sload", f"{{0}} = memw(%[p]+#{gi * 4})", [ap], [], L["sload"]))
        A = []
        for i in range(NB + 2):
            t = T()
            ops.append(gca.Op("vload", f"{{0}} = vmem({{1}}+#{i - 1})", [t], [ap], L["vload"]))
            A.append(t)
        for dx in (1, 0, 2):
            W = []
            for j in range(4):
                s = T("s")
                off = (j * 9 + 3 * dy + dx) * 16 + g * 4
                ops.append(gca.Op("sload", f"{{0}} = memw(%[w]+#{off})", [s], [], L["sload"]))
                W.append(s)
            if dx == 1:
                X = A[1:NB + 1]
            else:
                X = []
                for k in range(NB):
                    t = T()
                    if dx == 0:
                        ops.append(gca.Op("perm", "{0} = vlalign({1},{2},#4)", [t], [A[k + 1], A[k]], L["perm"]))
                    else:
                        ops.append(gca.Op("perm", "{0} = valign({1},{2},#4)", [t], [A[k + 2], A[k + 1]], L["perm"]))
                    X.append(t)
            for j in range(4):
                for k in range(NB):
                    a = gca.acc_reg(j, k, NB)
                    ops.append(gca.Op("vrmpy", "{0}.w += vrmpy({1}.ub,{2}.b)", [a], [a, X[k], W[j]], L["vrmpy"],
                                      fargs=[a, X[k], W[j]]))

    # Exact requantization & P4 pack (bit-identical to bacteria_hvx.h & conv_asm_core.h)
    Ms = {}
    for j in range(4):
        tm = T()
        ops.append(gca.Op("vload", f"{{0}} = vmem(%[t]+#{4 + j})", [tm], [], L["tload"]))
        Ms[j] = tm

    for k in range(NB):
        hi = {}
        for j in range(4):
            a = gca.acc_reg(j, k, NB)
            p = T("p")
            ops.append(gca.Op("mpy2", "{0} = vmpye({1}.w,{2}.uh)", [p], [a, Ms[j]], L["mpy"]))
            ops.append(gca.Op("mpy2", "{0} += vmpyo({1}.w,{2}.h)", [p], [p, a, Ms[j]], L["mpy"], fargs=[p, a, Ms[j]]))
            hi[j] = ("hi", p)
        x, y, bv = T(), T(), T()
        ops.append(gca.Op("shift", "{0}.h = vasr({1}.w,{2}.w,r7):rnd:sat", [x], [hi[2], hi[0]], L["shift"]))
        ops.append(gca.Op("shift", "{0}.h = vasr({1}.w,{2}.w,r7):rnd:sat", [y], [hi[3], hi[1]], L["shift"]))
        ops.append(gca.Op("shift", "{0}.ub = vasr({1}.h,{2}.h,r6):sat", [bv], [y, x], L["shift"]))
        ops.append(gca.Op("vstore", f"vmem(%[o]+#{k}) = {{0}}", [], [bv], 1))

    for i, o in enumerate(ops):
        o.idx = i
    return ops


def emit_bac_conv_p1(GI: int, NB: int, L: dict) -> str:
    apool = ["r3", "r4"]
    ops = gca.allocate(build_bac_conv_p1(GI, NB, L), apool=apool)
    packets = gca.schedule(ops)
    nv = sum(o.kind == "vrmpy" for o in ops)
    name = f"bac_blk_g{GI}_p1_nb{NB}_u8"
    lines = ['      "{ r6 = #0; r7 = %[R] }\\n"']
    lines += ['      "{ ' + "; ".join(o.text for o in p) + ' }\\n"' for p in packets if p]
    ins = ['[p] "r"(p)', '[o] "r"(o)', '[w] "r"(w)', '[t] "r"(t)', '[R] "r"(R)']
    clob = ", ".join(f'"{r}"' for r in gca.ACC + gca.POOL + gca.SPOOL + ["r3", "r4", "r6", "r7"]) + ', "memory"'
    head = (f"// {name}: {nv} vrmpy, {len(packets)} packets ({sum(1 for p in packets if not p)} empty); "
            f"{nv / len(packets):.2f} vrmpy/pkt\n")
    return head + (f"inline void {name}(const uint8_t* const* p, uint8_t* o, const int32_t* w, "
                   f"const HVX_Vector* t, int R) {{\n  __asm__ volatile(\n" + "\n".join(lines) +
                   f"\n      :\n      : {', '.join(ins)}\n      : {clob});\n}}\n")


def build_c4_1x1_nb2():
    """Hand-scheduled HVX block for BacterIA c4 (16->5 1x1 conv + requant + 5x LUT gathers)
    for 2 vectors = 64 quarter-pixels per call (zero stack spills, spread gathers!).
    Operands:
      %[p0..p3] : 4 input P4 planes of relu3 at pixel x0 (128B aligned, 2 vectors each)
      %[w]      : int32_t[20] packed weights [o][g] (o=0..4, g=0..3)
      %[t]      : HVX_Vector[14]:
                   [0..4]  bias[0..4]
                   [5..9]  M[0..4]
                   [10]    round_add = 1 << (R - 1)
                   [11]    128
                   [12]    255
                   [13]    0 (or vxor)
      %[sig]    : uint32_t addr of sig_lut_w in VTCM
      %[tanh]   : uint32_t addr of tanh_lut_w in VTCM
      %[gd]     : HVX_Vector* (10 gather target slots in VTCM: [0..4] chunk0, [5..9] chunk1)
      %[R]      : int shift R
    Writes gd[0..9] (gathers complete) and caller packs w4 (64B) & h_next (256B), OR pack directly here!
    Even better: pack w4_lo/hi and h_next[0..1] right inside the block (wait on Mem deps = LAT 14 hidden between chunks!).
    """
    g = hvx_sched.Block()
    zero = g.zero()
    c_rnd = g.load("%[t]", 10)
    c128 = g.load("%[t]", 11)
    c255 = g.load("%[t]", 12)

    # Load 4 input planes x 2 chunks (8 vectors)
    X = [[g.load(f"%[p{pl}]", k) for pl in range(4)] for k in range(2)]

    # Preload 5 biases and 5 multipliers from %[t]
    B = [g.load("%[t]", o) for o in range(5)]
    M = [g.load("%[t]", 5 + o) for o in range(5)]

    # Compute 5 outputs x 2 chunks -> 10 spread gathers into gd[0..9]
    mems = [[None] * 5 for _ in range(2)]
    for o in range(5):
        ws = [g.memw("%[w]", (o * 4 + pl) * 4) for pl in range(4)]
        for k in range(2):
            acc = g.mov(B[o])
            for pl in range(4):
                g.op("m1", f"{acc}.w += vrmpy({X[k][pl]}.ub,{ws[pl]}.b)", [acc], [acc, X[k][pl], ws[pl]], acc=acc)
            hi = g.mulhi32(acc, M[o])
            qv = g.asr_w(g.add_w(hi, c_rnd), "r7")
            code = g.min_w(g.max_w(g.add_w(qv, c128), zero), c255)
            off = g.op("sh", f"{g.v()}.w = vasl({code}.w,r5)", None, [code])  # r5 = 2
            # Wait: capture return of op cleanly:
            pass
    return g


def build_c4_1x1_nb2_clean():
    """Cleanly emit c4 16->5 1x1 conv + LUT gathers + pack for 64 qpixels (2 chunks of 32).
    Note: vmem immediate range is -8..+7, so %[t] points to t+8 (indices -8..+4)
    and %[gd] points to gd+5 (slots -5..+4). m0 holds region length 1023.
    """
    g = hvx_sched.Block()
    zero = g.zero()
    c_rnd = g.load("%[t]", 10 - 8)
    c128 = g.load("%[t]", 11 - 8)
    c255 = g.load("%[t]", 12 - 8)

    X = [[g.load(f"%[p{pl}]", k) for pl in range(4)] for k in range(2)]
    B = [g.load("%[t]", o - 8) for o in range(5)]
    M = [g.load("%[t]", 5 + o - 8) for o in range(5)]

    mems = [[None] * 5 for _ in range(2)]
    for o in range(5):
        ws = [g.memw("%[w]", (o * 4 + pl) * 4) for pl in range(4)]
        lut_reg = "%[sig]" if o == 0 else "%[tanh]"
        for k in range(2):
            acc = g.mov(B[o])
            for pl in range(4):
                g.op("m1", f"{acc}.w += vrmpy({X[k][pl]}.ub,{ws[pl]}.b)", [acc], [acc, X[k][pl], ws[pl]], acc=acc)
            hi = g.mulhi32(acc, M[o])
            qv = g.asr_w(g.add_w(hi, c_rnd), "r7")
            code = g.min_w(g.max_w(g.add_w(qv, c128), zero), c255)
            off = g.v()
            g.op("sh", f"{off}.w = vasl({code}.w,r5)", [off], [code])
            m = hvx_sched.Mem()
            slot = 5 * k + o - 5
            g.op("gather", f"vtmp.w = vgather({lut_reg},m0,{off}.w).w; vmem(%[gd]+#{slot}) = vtmp.new",
                 [m], [off], n=2)
            mems[k][o] = m

    # Consume gathers -> pack h_next (chunk 0 & chunk 1) + pack w4 (64 bytes in low half of vector)
    w4_v = []
    for k in range(2):
        w4_v.append(g.load("%[gd]", 5 * k + 0 - 5, after=mems[k][0]))
        h0 = g.load("%[gd]", 5 * k + 1 - 5, after=mems[k][1])
        h1 = g.load("%[gd]", 5 * k + 2 - 5, after=mems[k][2])
        h2 = g.load("%[gd]", 5 * k + 3 - 5, after=mems[k][3])
        h3 = g.load("%[gd]", 5 * k + 4 - 5, after=mems[k][4])
        # Pack 4 byte-in-word vectors [h0, h1, h2, h3] into 1 P4 word vector via vasl/vor
        s1 = g.v(); g.op("sh", f"{s1}.w = vasl({h1}.w,r6)", [s1], [h1])   # r6 = 8
        s2 = g.v(); g.op("sh", f"{s2}.w = vasl({h2}.w,r4)", [s2], [h2])   # r4 = 16
        s3 = g.v(); g.op("sh", f"{s3}.w = vasl({h3}.w,r3)", [s3], [h3])   # r3 = 24
        hn = g.or_(g.or_(h0, s1), g.or_(s2, s3))
        g.store("%[hn]", k, hn)

    # Pack w4_v[0] (32 words -> 32 bytes) and w4_v[1] (32 words -> 32 bytes) into bytes [0..63] of gd[0] (imm -5)
    wh = g.v()
    g.op("alu", f"{wh}.h = vpacke({w4_v[1]}.w,{w4_v[0]}.w)", [wh], [w4_v[1], w4_v[0]])
    wb = g.v()
    g.op("alu", f"{wb}.b = vpacke({zero}.h,{wh}.h)", [wb], [zero, wh])
    g.store("%[gd]", -5, wb)
    return g


def emit_c4_1x1_nb2() -> str:
    g = build_c4_1x1_nb2_clean()
    packets, lines, how = hvx_sched.best(g, sregs=(8, 9, 10, 11, 12, 13, 14, 15), spread=2)
    pre = [
        '"{ r3 = #24; r4 = #16; r5 = #2; r6 = #8 }\\n"',
        '"{ r7 = %[R]; m0 = %[mu] }\\n"',
    ]
    body = pre + [f'"{x}\\n"' for x in lines]
    ins = [
        '[p0] "r"(p0)', '[p1] "r"(p1)', '[p2] "r"(p2)', '[p3] "r"(p3)',
        '[w] "r"(w)', '[t] "r"(t + 8)', '[sig] "r"(sig_addr)', '[tanh] "r"(tanh_addr)',
        '[mu] "r"(1023)', '[gd] "r"(gd + 5)', '[hn] "r"(hn)', '[R] "r"(R)',
    ]
    clob = [f"v{i}" for i in range(32)] + ["q0", "q1", "q2", "q3", "m0"] + [f"r{i}" for i in range(3, 16)] + ["memory"]
    head = f"// bac_c4_1x1_nb2_u8: {sum(o.n for p in packets for o in p)} ops in {len(lines)} packets (schedule {how}, 64 qpixels)\n"
    return head + (
        "inline void bac_c4_1x1_nb2_u8(const uint8_t* p0, const uint8_t* p1, const uint8_t* p2, const uint8_t* p3,\n"
        "                              const int32_t* w, const HVX_Vector* t, uint32_t sig_addr, uint32_t tanh_addr,\n"
        "                              HVX_Vector* gd, uint8_t* hn, int R) {\n  __asm__ volatile(\n      "
        + "\n      ".join(body)
        + "\n      :\n      : " + ", ".join(ins)
        + "\n      : " + ", ".join(f'"{c}"' for c in clob) + ");\n}\n"
    )


def main():
    L = gca.LATS["L2"]
    parts = [
        "// SPDX-License-Identifier: MIT",
        "// Generated by gen_bac_asm.py using lsfg-hexagon's hvx_sched.py VLIW scheduler.",
        "// BacterIA run4 weights/architecture: Copyright (c) 2026 hy300leosquizz-ctrl (ZeroFG) [MIT].",
        "#pragma once",
        "#include <stdint.h>",
        "#ifdef __hexagon__",
        "#include <hexagon_types.h>",
        "namespace tf_bac {",
    ]
    for GI in (3, 4):
        for NB in (4, 2):
            code = emit_bac_conv_p1(GI, NB, L)
            print(code.splitlines()[0])
            parts.append(code)
    c4_code = emit_c4_1x1_nb2()
    print(c4_code.splitlines()[0])
    parts.append(c4_code)
    parts += ["}  // namespace tf_bac", "#endif", ""]
    out_p = OUT_DIR / "bac_conv_asm.h"
    out_p.write_text("\n".join(parts), encoding="utf-8", newline="\n")
    print(f"Wrote {out_p} ({out_p.stat().st_size} bytes)")


if __name__ == "__main__":
    main()

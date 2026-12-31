#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Generator for hand-scheduled zero-gather Hexagon V73 HVX BacterIA blend kernel (`bac_blend_asm.h`).

Replaces vgather(exp_lut_w) + 32-bit vmpyie + Wuw_vmpy with:
  - 6-bank register-resident vlut16 over exp_lut[0..95] (exact: exp_lut[96..255] == 0 identically!)
  - Zero-vgather: NEVER stalls the in-flight VTCM gather pipeline from Stage 3 gen_synth_*_gather_blk!
  - Exact 16-bit uint16 division-by-255 identity: (x + 128 + (x >> 8)) >> 8 == (x * 257 + 32768) >> 16 for ALL x in 0..65025!
  - Single-instruction vmpa RGBA8 blend (zero vzxt, zero 4x vmpyi) + vshuffe byte repack!
"""
from __future__ import annotations

from pathlib import Path

import hvx_sched as hs
from hvx_sched import Block, best

# Verified Hexagon V73 unit rules (probed with clang-18 -mv73):
hs.KINDS["vlut"] = (2, 0, 1, 1, 1, 0, 0)
hs.KINDS["mpyi_h"] = (1, 2, 0, 0, 0, 0, 0)
hs.KINDS["unpk"] = (2, 0, 0, 1, 0, 0, 0)
hs.KINDS["shuff2"] = (2, 0, 0, 1, 0, 0, 0)
hs.SLOW.update({"vlut", "mpyi_h", "unpk", "shuff2"})

CLOB = [f"v{i}" for i in range(32)]


class BBlock(Block):
    def absdiff_ub(self, a, b, d=None):
        return self.a2(".ub = vabsdiff({a}.ub,{b}.ub)", a, b, d)

    def avg_ub_rnd(self, a, b, d=None):
        return self.a2(".ub = vavg({a}.ub,{b}.ub):rnd", a, b, d)

    def max_ub(self, a, b, d=None):
        return self.a2(".ub = vmax({a}.ub,{b}.ub)", a, b, d)

    def min_ub(self, a, b, d=None):
        return self.a2(".ub = vmin({a}.ub,{b}.ub)", a, b, d)

    def lsr_uw(self, a, r, d=None):
        d = d or self.v()
        return self.op("sh", f"{d}.uw = vlsr({a}.uw,{r})", [d], [a])

    def ror(self, a, r, d=None):
        d = d or self.v()
        return self.op("pe", f"{d} = vror({a},{r})", [d], [a])

    def unpack_ub(self, a, d=None):
        d = d or self.pair()
        return self.op("unpk", f"{d}.uh = vunpack({a}.ub)", [d], [a])

    def shuffvdd(self, u, v, r, d=None):
        d = d or self.pair()
        return self.op("shuff2", f"{d} = vshuff({u},{v},{r})", [d], [u, v])

    def vlut16(self, idx, tab, bank_reg, d=None):
        d = d or self.pair()
        return self.op("vlut", f"{d}.h = vlut16({idx}.b,{tab}.h,{bank_reg})", [d], [idx, tab])

    def vlut16_or(self, acc, idx, tab, bank_reg):
        return self.op("vlut", f"{acc}.h |= vlut16({idx}.b,{tab}.h,{bank_reg})", [acc], [acc, idx, tab], acc=acc)

    def mpyi_h(self, a, b, d=None):
        return self.a2(".h = vmpyi({a}.h,{b}.h)", a, b, d, kind="mpyi_h")


def build_bac_blend32():
    """In-place 32-pixel BacterIA HUD blend reading prev/cur from aligned VTCM ring and w_up from aligned U8 VTCM row.

    Table bt[0..7]:
      [0] 0x00FFFFFF (mask_rgb)
      [1] 0xFF000000 (mask_a)
      [2] splat_b(96) (clamp index so 96..255 -> bank 6 -> exact 0 in 6-bank vlut16!)
      [3] splat_h(128) (div255 rounding bias)
      [4] exp_lut vlut16 table t01 (entries 0..31, duplicated halfwords)
      [5] exp_lut vlut16 table t23 (entries 32..63, duplicated halfwords)
      [6] exp_lut vlut16 table t45 (entries 64..95, duplicated halfwords)
    """
    g = BBlock()

    va = g.load("%[prev]", 0)
    vb = g.load("%[cur]", 0)
    pix_p = g.pair()
    g.load("%[out]", 0, d=pix_p.lo)     # vm (LSFG synthesized 32 pixels)
    g.avg_ub_rnd(va, vb, d=pix_p.hi)    # avg = (va + vb + 1) >> 1

    m_rgb = g.load("%[bt]", 0)
    m_a = g.load("%[bt]", 1)
    c96_b = g.load("%[bt]", 2)
    c128_h = g.load("%[bt]", 3)
    t01 = g.load("%[bt]", 4)
    t23 = g.load("%[bt]", 5)
    t45 = g.load("%[bt]", 6)

    # 1. Exact dm = max(|R_a-R_b|, |G_a-G_b|, |B_a-B_b|), clamped to 96 and duplicated into even bytes 4i+0, 4i+2
    dab = g.and_(g.absdiff_ub(va, vb), m_rgb)
    d1 = g.lsr_uw(dab, "r8")            # r8 = 8
    d2 = g.lsr_uw(dab, "r9")            # r9 = 16
    dm = g.max_ub(g.max_ub(dab, d1), d2)
    dm_c = g.min_ub(dm, c96_b)
    idx = g.she_h(dm_c, dm_c)           # even bytes 4i+0, 4i+2 = min(dm[i], 96)

    # 2. Exact 6-bank vlut16 over exp_lut[0..95] (ZERO vgather! r0..r5 = 0..5!)
    gp = g.vlut16(idx, t01, "r0")
    g.vlut16_or(gp, idx, t01, "r1")
    g.vlut16_or(gp, idx, t23, "r2")
    g.vlut16_or(gp, idx, t23, "r3")
    g.vlut16_or(gp, idx, t45, "r4")
    g.vlut16_or(gp, idx, t45, "r5")
    gate_h = gp.lo                      # [gate0, gate0, gate1, gate1, ..., gate31, gate31]

    # 3. Unpack 32 uint8 w_up values at (wup_128, rot) -> [w0, w0, w1, w1, ..., w31, w31]
    w128 = g.load("%[wup]", 0)
    w_rot = g.ror(w128, "%[rot]")
    u16 = g.unpack_ub(w_rot)
    wup_h = g.shuffvdd(u16.lo, u16.lo, "r6").lo   # r6 = -2 => lo = [w0,w0, w1,w1, ..., w31,w31]

    # Use all three source bytes for the decision. The input alpha was masked out in dab.
    same = hs.S(g._id("q"), "q")
    zero = g.xor(dab, dab)
    g.op("alu", f"{same} = vcmp.eq({dab}.w,{zero}.w)", [same], [dab, zero])
    extra = g.lsr_uh(wup_h, "r4")
    strong = g.a2(".ub = vadd({a}.ub,{b}.ub):sat", wup_h, extra)
    selected = g.v()
    g.op("alu", f"{selected} = vmux({same},{strong},{wup_h})", [selected], [same, strong, wup_h])

    # 4. Exact w_eff = (selected * gate * 257 + 32768) >> 16 == (x + 128 + (x >> 8)) >> 8 (0/65026 diffs!)
    xh = g.mpyi_h(selected, gate_h)
    w_eff = g.lsr_uh(g.add_h(g.add_h(xh, c128_h), g.lsr_uh(xh, "r8")), "r8")

    # 5. Replicate w_eff & (255 - w_eff) across all 4 bytes of each pixel word -> single vmpa RGBA8 blend!
    wp = g.pair()
    g.she_b(w_eff, w_eff, d=wp.hi)      # [w_i, w_i, w_i, w_i]
    g.not_(wp.hi, d=wp.lo)              # [255-w_i, 255-w_i, 255-w_i, 255-w_i]
    num_p = g.mpa_ub(pix_p, wp)         # lo = num_rb (64 uint16), hi = num_ga (64 uint16)

    # 6. Exact div255 for both RB and GA pairs -> vshuffe repack -> preserve original alpha!
    out_rb = g.lsr_uh(g.add_h(g.add_h(num_p.lo, c128_h), g.lsr_uh(num_p.lo, "r8")), "r8")
    out_ga = g.lsr_uh(g.add_h(g.add_h(num_p.hi, c128_h), g.lsr_uh(num_p.hi, "r8")), "r8")
    blended = g.she_b(out_ga, out_rb)
    res = g.or_(g.and_(blended, m_rgb), g.and_(pix_p.lo, m_a))
    g.store("%[out]", 0, res)
    return g


def main() -> None:
    g = build_bac_blend32()
    packets, lines, how = best(
        g,
        windows=(25, 45, 75, 110),
        limits=(32, 30, 28, 26, 24, 20),
        qregs=(0,),
    )
    pre = [
        "r0 = #0; r1 = #1; r2 = #2; r3 = #3",
        "r4 = #4; r5 = #5; r6 = #-2; r8 = #8",
        "r9 = #16",
    ]
    extra = ["r0", "r1", "r2", "r3", "r4", "r5", "r6", "r8", "r9"]
    clob = CLOB + extra + ["q0", "memory"]
    body = [f'"{{ {x} }}\\n"' for x in pre] + [f'"{x}\\n"' for x in lines]
    fn = (
        f"// {sum(o.n for p in packets for o in p)} instructions in {len(lines)} packets (schedule {how})\n"
        "inline void bac_blend32_vtcm_blk(HVX_Vector* out_v, const HVX_Vector* prev_v, const HVX_Vector* cur_v,\n"
        "                                 const HVX_Vector* wup_128, int rot_bytes, const HVX_Vector* bt) {\n"
        "  __asm__ volatile(\n      "
        + "\n      ".join(body)
        + '\n      :\n      : [out] "r"(out_v), [prev] "r"(prev_v), [cur] "r"(cur_v), '
        '[wup] "r"(wup_128), [rot] "r"(rot_bytes), [bt] "r"(bt)\n      : '
        + ", ".join(f'"{c}"' for c in clob)
        + ");\n}\n"
    )
    hdr = (
        "// SPDX-License-Identifier: MIT\n"
        "// Generated by gen_bac_blend_asm.py -- hand-scheduled zero-gather Hexagon V73 HVX BacterIA blend kernel.\n"
        "#pragma once\n"
        "#ifdef __hexagon__\n"
        "#include <hexagon_types.h>\n"
        "namespace tf_bac_asm {\n\n"
        + fn
        + "\n}  // namespace tf_bac_asm\n"
        "#endif\n"
    )
    out = Path(__file__).resolve().parent.parent / "bac_blend_asm.h"
    out.write_bytes(hdr.replace("\r\n", "\n").encode("utf-8"))
    print(f"Generated {out}: {len(lines)} packets ({sum(o.n for p in packets for o in p)} insns, schedule {how})")


if __name__ == "__main__":
    main()

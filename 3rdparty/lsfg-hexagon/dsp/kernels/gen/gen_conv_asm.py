# SPDX-License-Identifier: GPL-3.0-or-later
"""generator of hand-scheduled HVX inline asm for the 3x3 conv rows (kernels/conv_asm_core.h).

Why: the C++ compiler's schedule of conv3x3_row ran at 0.52 vrmpy a cycle against the 0.9 its own packet count allows.
It hoists the loads of later input groups and the 72-144 weights, runs out of registers and spills vectors to the stack
(L2, tens of cycles a reload); its choice between unaligned loads and aligned loads + valign flips with unrelated
edits (2x apart); and the requantisation compiled to one multiply a packet behind a branch per store. Here one
inline-asm block computes one 32 NB-pixel block of every output channel of a row (all passes of 4 channels: the 9
taps x GI input groups, the exact requantisation, the stores), list-scheduled into packets by this script with
explicit registers, so nothing spills and the schedule cannot drift between builds. The assembler checks every packet.

Packet model (V73, measured with the assembler's own checks, kernels/NOTES): <= 4 instructions; slots 2/3: vrmpy (one
multiply unit each), vsplat (one), vmpye / vmpyo / vmpyi (BOTH multiply units: alone among multiplies); <= 2 memory ops
(<= 1 vector load, <= 1 vector store); <= 1 permute (valign, vlalign, vdeal); <= 1 shift (vasr, vasl), and none
beside a double multiply; ALU (vadd, vxor, copies) <= 2.

  $python -X utf8 gen_conv_asm.py [lat_vload lat_sload lat_mpy] > conv_asm_core.h
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import hvx_sched  # noqa: E402

ACC = [f"v{i}" for i in range(16)]           # accumulators: acc[j][k] = v(4 k + j) ... see acc_reg
POOL = [f"v{i}" for i in range(16, 32)]      # temporaries
SPOOL = [f"r{i}" for i in range(8, 16)]      # scalar temporaries (weights, bias, multipliers); r5-r7 hold the
CONSTS = ["r5", "r6", "r7"]                  # shift amounts 8, 0, R (vasr / vasl take Rt8 = r0-r7 only)


class Op:
    def __init__(self, kind, fmt, writes=(), reads=(), lat=1, fargs=None):
        self.kind, self.fmt, self.writes, self.reads, self.lat = kind, fmt, list(writes), list(reads), lat
        self.fargs = list(fargs) if fargs is not None else self.writes + self.reads
        self.idx = -1


def acc_reg(j, k, NB):
    return f"v{j * NB + k}"


def build(GI, NP, NB, OUT16, U16IN, L, FOLD=False, NJ=4, NEG=False):
    """Program order of one block. Symbolic temporaries: ('t', n) single vector, ('p', n) a pair, ('s', n) scalar.
    FOLD: a 9-channel input whose 9th channel is folded into one more plane per row (word x = c8[x-1], c8[x], c8[x+1],
    0): after the GI groups of each row one aligned tap with the folded weights (ConvPrep.wf, operand wf)."""
    GP = GI + (1 if FOLD else 0)       # planes (pointer operands) per input row
    ops, cnt = [], [0]

    def T(kind="t"):
        cnt[0] += 1
        return (kind, cnt[0])
    flip = None
    zero = None
    for q in range(NP):
        first = {}
        if not U16IN:   # U8 accumulators start at the bias: the pass's splat table (vector j), loaded once, copied
            for j in range(NJ):
                a0 = acc_reg(j, 0, NB)
                ops.append(Op("vload", f"{{0}} = vmem(%[t{q}]+#{j})", [a0], [], L["tload"]))
                first[a0] = True
                for k in range(1, NB):
                    a = acc_reg(j, k, NB)
                    ops.append(Op("alu", "{0} = {1}", [a], [a0], L["alu"]))
                    first[a] = True
        for gi in range(3 * GP):
            dy, g = divmod(gi, GP)
            if g == GI:   # the folded plane: one aligned tap, weights wf[q][dy][j]
                X = []
                for k in range(NB):
                    t = T()
                    ops.append(Op("vload", f"{{0}} = vmem(%[p{gi}]+#{k})", [t], [], L["vload"]))
                    X.append(t)
                W = []
                for j in range(NJ):
                    s = T("s")
                    ops.append(Op("sload", f"{{0}} = memw(%[wf]+#{((q * 3 + dy) * 4 + j) * 4})", [s], [], L["sload"]))
                    W.append(s)
                for j in range(NJ):
                    for k in range(NB):
                        a = acc_reg(j, k, NB)
                        ops.append(Op("vrmpy", "{0}.w += vrmpy({1}.ub,{2}.b)", [a], [a, X[k], W[j]], L["vrmpy"],
                                      fargs=[a, X[k], W[j]]))
                continue
            A = []
            for i in range(NB + 2):
                t = T()
                ops.append(Op("vload", f"{{0}} = vmem(%[p{gi}]+#{i - 1})", [t], [], L["vload"]))
                A.append(t)
            for dx in (1, 0, 2):
                W = []
                for j in range(NJ):
                    s = T("s")
                    off = ((4 * q + j) * 9 + 3 * dy + dx) * 16 + g * 4
                    ops.append(Op("sload", f"{{0}} = memw(%[w]+#{off})", [s], [], L["sload"]))
                    W.append(s)
                if dx == 1:
                    X = A[1:NB + 1]
                else:
                    X = []
                    for k in range(NB):
                        t = T()
                        if dx == 0:
                            ops.append(Op("perm", "{0} = vlalign({1},{2},#4)", [t], [A[k + 1], A[k]], L["perm"]))
                        else:
                            ops.append(Op("perm", "{0} = valign({1},{2},#4)", [t], [A[k + 2], A[k + 1]], L["perm"]))
                        X.append(t)
                for j in range(NJ):
                    for k in range(NB):
                        a = acc_reg(j, k, NB)
                        if a not in first:
                            first[a] = True
                            ops.append(Op("vrmpy", "{0}.w = vrmpy({1}.ub,{2}.b)", [a], [X[k], W[j]], L["vrmpy"]))
                        else:
                            ops.append(Op("vrmpy", "{0}.w += vrmpy({1}.ub,{2}.b)", [a], [a, X[k], W[j]], L["vrmpy"],
                                          fargs=[a, X[k], W[j]]))
        # requantisation of this pass
        Ms, Bs = {}, {}

        def splat_params(j):   # the multiplier (and for a U16 input the bias) of channel j, splat when first needed
            if j in Ms:
                return
            tm = T()
            ops.append(Op("vload", f"{{0}} = vmem(%[t{q}]+#{4 + j})", [tm], [], L["tload"]))
            Ms[j] = tm
            if U16IN:   # (sum << 8) + bias
                tb = T()
                ops.append(Op("vload", f"{{0}} = vmem(%[t{q}]+#{j})", [tb], [], L["tload"]))
                Bs[j] = tb
        if OUT16 and flip is None:   # 0x80008000 in every word: table vector 8 (U16 shapes have one pass)
            flip = T()
            ops.append(Op("vload", "{0} = vmem(%[t1]+#0)", [flip], [], L["tload"]))
        hi = {}
        # U8: pixel vector by pixel vector (one store needs all 4 channels); U16: channel by channel (one store needs
        # two pixel vectors of one channel)
        order = [(j, k) for j in range(NJ) for k in range(NB)] if OUT16 else [(j, k) for k in range(NB) for j in range(NJ)]
        for (j, k) in order:
            splat_params(j)
            a = acc_reg(j, k, NB)
            if U16IN:
                ops.append(Op("shift", "{0}.w = vasl({1}.w,r5)", [a], [a], L["shift"]))
                ops.append(Op("alu", "{0}.w = vadd({1}.w,{2}.w)", [a], [a, Bs[j]], L["alu"]))
            p = T("p")
            ops.append(Op("mpy2", "{0} = vmpye({1}.w,{2}.uh)", [p], [a, Ms[j]], L["mpy"]))
            ops.append(Op("mpy2", "{0} += vmpyo({1}.w,{2}.h)", [p], [p, a, Ms[j]], L["mpy"], fargs=[p, a, Ms[j]]))
            hi[(j, k)] = p
            if not OUT16 and j == 3:
                x, y, bv = T(), T(), T()
                ops.append(Op("shift", "{0}.h = vasr({1}.w,{2}.w,r7):rnd:sat", [x], [("hi", hi[(2, k)]), ("hi", hi[(0, k)])], L["shift"]))
                ops.append(Op("shift", "{0}.h = vasr({1}.w,{2}.w,r7):rnd:sat", [y], [("hi", hi[(3, k)]), ("hi", hi[(1, k)])], L["shift"]))
                ops.append(Op("shift", "{0}.ub = vasr({1}.h,{2}.h,r6):sat", [bv], [y, x], L["shift"]))
                ops.append(Op("vstore", f"vmem(%[o{q}]+#{k}) = {{0}}", [], [bv], 1))
            if OUT16 and k % 2 == 1:
                v, d, e = T(), T(), T()
                ops.append(Op("shift", "{0}.h = vasr({1}.w,{2}.w,r7):rnd:sat", [v], [("hi", hi[(j, k)]), ("hi", hi[(j, k - 1)])], L["shift"]))
                ops.append(Op("perm", "{0}.h = vdeal({1}.h)", [d], [v], L["perm"]))
                ops.append(Op("alu", "{0} = vxor({1},{2})", [e], [d, flip], L["alu"]))
                ops.append(Op("vstore", f"vmem(%[o{j}]+#{k // 2}) = {{0}}", [], [e], 1))
                if NEG:   # channel j + 2 = 65536 - code of channel j (S finding 1: the motion conv's zw half)
                    if zero is None:
                        zero = T()
                        ops.append(Op("alu", "{0} = vxor({1},{2})", [zero], [], L["alu"], fargs=[zero, zero, zero]))
                    n = T()
                    ops.append(Op("alu", "{0}.h = vsub({1}.h,{2}.h)", [n], [zero, e], L["alu"]))
                    ops.append(Op("vstore", f"vmem(%[o{j + 2}]+#{k // 2}) = {{0}}", [], [n], 1))
    for i, o in enumerate(ops):
        o.idx = i
    return ops


def build_taps(taps, nptr, NP, NB, L, skip=()):
    """a "taps" conv block (B's alpha taps_row arithmetic, U8 P4 out): taps = [(pointer index, shift)] with
    shift -1 (the tap reads pixel x - 1 of its plane: aligned loads + vlalign) or 0, tap t's weight for output channel
    o at p.w[(o * 9 + t) * 4] (group 0). skip: output channels of every pass known to be 0 (not computed; their
    requantised byte is 0: the pack takes a zero vector)."""
    ops, cnt = [], [0]

    def T(kind="t"):
        cnt[0] += 1
        return (kind, cnt[0])
    zero = None
    for q in range(NP):
        live = [j for j in range(4) if (4 * q + j) not in skip]
        for j in live:                                   # accumulators start at the bias (splat table vector j)
            a0 = acc_reg(j, 0, NB)
            ops.append(Op("vload", f"{{0}} = vmem(%[t{q}]+#{j})", [a0], [], L["tload"]))
            for k in range(1, NB):
                ops.append(Op("alu", "{0} = {1}", [acc_reg(j, k, NB)], [a0], L["alu"]))
        loaded = {}
        for ti, (pi, sh) in enumerate(taps):
            need_prev = any(p == pi and s == -1 for p, s in taps)
            if pi not in loaded:                         # the pointer's vectors (and the one before if a tap shifts)
                A = {}
                for i in range(-1 if need_prev else 0, NB):
                    t = T()
                    ops.append(Op("vload", f"{{0}} = vmem(%[p{pi}]+#{i})", [t], [], L["vload"]))
                    A[i] = t
                loaded[pi] = A
            A = loaded[pi]
            if sh == 0:
                X = [A[k] for k in range(NB)]
            else:
                X = []
                for k in range(NB):
                    t = T()
                    ops.append(Op("perm", "{0} = vlalign({1},{2},#4)", [t], [A[k], A[k - 1]], L["perm"]))
                    X.append(t)
            W = []
            for j in live:
                s = T("s")
                ops.append(Op("sload", f"{{0}} = memw(%[w]+#{((4 * q + j) * 9 + ti) * 16})", [s], [], L["sload"]))
                W.append(s)
            for jj, j in enumerate(live):
                for k in range(NB):
                    a = acc_reg(j, k, NB)
                    ops.append(Op("vrmpy", "{0}.w += vrmpy({1}.ub,{2}.b)", [a], [a, X[k], W[jj]], L["vrmpy"],
                                  fargs=[a, X[k], W[jj]]))
        Ms = {}
        for j in live:
            tm = T()
            ops.append(Op("vload", f"{{0}} = vmem(%[t{q}]+#{4 + j})", [tm], [], L["tload"]))
            Ms[j] = tm
        if len(live) < 4 and zero is None:
            zero = T()
            ops.append(Op("alu", "{0} = vxor({1},{2})", [zero], [], L["alu"], fargs=[zero, zero, zero]))
        for k in range(NB):
            hi = {}
            for j in live:
                p = T("p")
                a = acc_reg(j, k, NB)
                ops.append(Op("mpy2", "{0} = vmpye({1}.w,{2}.uh)", [p], [a, Ms[j]], L["mpy"]))
                ops.append(Op("mpy2", "{0} += vmpyo({1}.w,{2}.h)", [p], [p, a, Ms[j]], L["mpy"], fargs=[p, a, Ms[j]]))
                hi[j] = ("hi", p)
            for j in range(4):
                if j not in hi:
                    hi[j] = zero
            x, y, bv = T(), T(), T()
            ops.append(Op("shift", "{0}.h = vasr({1}.w,{2}.w,r7):rnd:sat", [x], [hi[2], hi[0]], L["shift"]))
            ops.append(Op("shift", "{0}.h = vasr({1}.w,{2}.w,r7):rnd:sat", [y], [hi[3], hi[1]], L["shift"]))
            ops.append(Op("shift", "{0}.ub = vasr({1}.h,{2}.h,r6):sat", [bv], [y, x], L["shift"]))
            ops.append(Op("vstore", f"vmem(%[o{q}]+#{k}) = {{0}}", [], [bv], 1))
    for i, o in enumerate(ops):
        o.idx = i
    return ops


def emit_taps(name, taps, nptr, NP, NB, L, skip=()):
    ops = allocate(build_taps(taps, nptr, NP, NB, L, skip))
    packets = schedule(ops)
    nv = sum(o.kind == "vrmpy" for o in ops)
    lines = ['      "{ r5 = #8; r6 = #0; r7 = %[R] }\\n"']
    lines += ['      "{ ' + "; ".join(o.text for o in p) + ' }\\n"' for p in packets if p]
    ins = [f'[p{i}] "r"(p[{i}])' for i in range(nptr)] + [f'[o{i}] "r"(o[{i}])' for i in range(NP)]
    ins += ['[w] "r"(w)', '[R] "r"(R)'] + [f'[t{q}] "r"(t + {8 * q})' for q in range(NP)]
    clob = ", ".join(f'"{r}"' for r in ACC + POOL + SPOOL + CONSTS) + ', "memory"'
    head = f"// {name}: {nv} vrmpy, {len(packets)} packets ({sum(1 for p in packets if not p)} empty)\n"
    return head + (f"inline void {name}(const uint8_t* const p[{nptr}], uint8_t* const o[{NP}], const int32_t* w, "
                   f"const HVX_Vector* t, int R) {{\n  __asm__ volatile(\n" + "\n".join(lines) +
                   f"\n      :\n      : {', '.join(ins)}\n      : {clob});\n}}\n")


BETA0_ROWS_AT = 2     # the next tap row's loads go after shift 3 dy + this one's correlations
BETA0_DEPTH = 1      # shift k's mix goes after shift k + this one's correlations
BETA0_APOOL = ["r0", "r1", "r2", "r3"]   # addresses valign also takes (Rt8); r4 = sh, r5 = 8, r6 = mb, r7 = ma


def beta0_table_ref(i):
    """vmem operand of table vector i: three base pointers t + 8, t + 24, t + 40 vectors (immediates reach -8..7)."""
    return f"%[t{i // 16}]", i % 16 - 8


def build_beta0(L):
    """B's beta0 (beta_hvx.h beta0_row<1>, beta_twin.beta0_int) for one 32-pixel block.
    Operands: x2 / x1 (frame n-2 / n-1 at pixel x0 of row y, plane 0), pl (plane bytes), c (cur at row y - 1, pixel
    x0 - 1, plane 0), rs (row bytes), t0..t2 (table + 8, 24, 40 vectors; the table: [0..7] the mix bias splats, [8]
    8192 halfwords, [12 + 4 k + 2 v] m(v, k), [13 + 4 k + 2 v] C(v, k)), rt (the mix weight pairs in [k][c] order),
    o0 / o1; r4 = sh (0..15: the packing shift takes Rt & 15), r7 = ma, r6 = mb: the mix shift ms = ma + mb in two
    steps, ma <= 15 (words -> halfwords, Rt & 15), mb <= 7 (halfwords -> bytes, Rt & 7).
    Same arithmetic as B's, fewer instructions: an unaligned row is aligned loads + valign by the address (vmemu takes
    both memory slots, the permute unit and leaves a packet three instructions); the correlation's shift, the
    saturation to halfwords and the clamp at 0 are one vasr(Vw, Vw, Rt):sat to unsigned halfwords (usat16(x >> sh) of
    each word, then min 8192 = B's clamp(sat16(x >> sh), 0, 8192)); the output's shift, clamp and byte packing are the
    conv's three-instruction P4 pack: usat8(sat16(a >> ma) >> mb) = clamp(a >> ms, 0, 255) (floor shifts compose;
    a halfword saturated at +-32768 still maps to 255 / 0 after a shift of at most 7)."""
    ops, cnt = [], [0]

    def T(kind="t"):
        cnt[0] += 1
        return (kind, cnt[0])

    def op(kind, fmt, w, r, lat, fargs=None):
        ops.append(Op(kind, fmt, w, r, lat, fargs))
    salu = L.get("salu", 1)

    def tload(dst, i):
        base, imm = beta0_table_ref(i)
        op("vload", "{0} = vmem(" + base + f"+#{imm})", [dst], [], L["tload"])
    one = T()
    tload(one, 8)
    for c in range(8):
        tload(f"v{c}", c)
    X = {}
    for v, xs in ((0, "%[x2]"), (1, "%[x1]")):
        for p in range(2):
            a = T("a")
            op("salu", "{0} = add(" + xs + (",%[pl])" if p else ",#0)"), [a], [], salu, fargs=[a])
            b0, b1, x = T(), T(), T()
            op("vload", "{0} = vmem({1}+#0)", [b0], [a], L["vload"])
            op("vload", "{0} = vmem({1}+#1)", [b1], [a], L["vload"])
            op("perm", "{0} = valign({1},{2},{3})", [x], [b1, b0, a], L["perm"])
            X[(v, p)] = x
    crow = [None]
    taps = {}

    def rows(dy):   # the 3 x 2 shifted cur vectors of tap row dy
        cs = T("s")
        if dy == 0:
            op("salu", "{0} = add(%[c],#0)", [cs], [], salu, fargs=[cs])
        else:
            op("salu", "{0} = add({1},%[rs])", [cs], [crow[0]], salu)
        crow[0] = cs
        for p in range(2):
            a = T("a")
            op("salu", "{0} = add({1}," + ("%[pl])" if p else "#0)"), [a], [cs], salu)
            b0, b1, b2, V, V2 = T(), T(), T(), T(), T()
            op("vload", "{0} = vmem({1}+#0)", [b0], [a], L["vload"])
            op("vload", "{0} = vmem({1}+#1)", [b1], [a], L["vload"])
            op("vload", "{0} = vmem({1}+#2)", [b2], [a], L["vload"])
            op("perm", "{0} = valign({1},{2},{3})", [V], [b1, b0, a], L["perm"])
            op("perm", "{0} = valign({1},{2},{3})", [V2], [b2, b1, a], L["perm"])
            t1, t2 = T(), T()
            op("perm", "{0} = valign({1},{2},#4)", [t1], [V2, V], L["perm"])
            op("perm", "{0} = valign({1},{2},r5)", [t2], [V2, V], L["perm"])
            taps[(dy, p, 0)], taps[(dy, p, 1)], taps[(dy, p, 2)] = V, t1, t2

    def corr_k(k):   # the packed, clamped correlations of shift k (two per word: v = 0 even, v = 1 odd halfwords)
        dy, dx = divmod(k, 3)
        hs = []
        for v in range(2):
            S, m, Cv = T(), T(), T()
            op("vrmpy", "{0}.uw = vrmpy({1}.ub,{2}.ub)", [S], [X[(v, 0)], taps[(dy, 0, dx)]], L["vrmpy"])
            op("vrmpy", "{0}.uw += vrmpy({1}.ub,{2}.ub)", [S], [S, X[(v, 1)], taps[(dy, 1, dx)]], L["vrmpy"],
               fargs=[S, X[(v, 1)], taps[(dy, 1, dx)]])
            tload(m, 12 + 4 * k + 2 * v)
            tload(Cv, 13 + 4 * k + 2 * v)
            op("mpy2a", "{0}.w = vmpye({1}.w,{2}.uh)", [S], [S, m], L["mpy"])
            op("alu", "{0}.w = vadd({1}.w,{2}.w)", [S], [S, Cv], L["alu"])
            hs.append(S)
        pk = T()
        op("shift", "{0}.uh = vasr({1}.w,{2}.w,r4):sat", [pk], [hs[1], hs[0]], L["shift"])
        op("alu", "{0}.uh = vmin({1}.uh,{2}.uh)", [pk], [pk, one], L["alu"])
        return pk

    def mix(k, pk):   # acc[c] += pk . (wq[c][k], wq[c][9 + k])
        for i in range(4):
            d = T("d")
            op("sload", f"{{0}} = memd(%[rt]+#{(8 * k + 2 * i) * 4})", [d], [], L["sload"])
            for h2, tok in ((0, ("lo", d)), (1, ("hi", d))):
                a = f"v{2 * i + h2}"
                op("vrmpy", "{0}.w += vdmpy({1}.h,{2}.h):sat", [a], [a, pk, tok], L["vrmpy"], fargs=[a, pk, tok])
    # program order software-pipelined: shift k's correlations before shift k - D's mix, the next tap row early
    rows(0)
    pks = {}
    D = BETA0_DEPTH
    for k in range(9 + D):
        if k < 9:
            pks[k] = corr_k(k)
            if k % 3 == BETA0_ROWS_AT and k // 3 < 2:
                rows(k // 3 + 1)
        if k >= D:
            mix(k - D, pks[k - D])
    for q in range(2):   # P4 pack: byte j of pixel word = clamp(acc[4 q + j] >> (ma + mb), 0, 255)
        x, y, bv = T(), T(), T()
        op("shift", "{0}.h = vasr({1}.w,{2}.w,r7):sat", [x], [f"v{4 * q + 2}", f"v{4 * q}"], L["shift"])
        op("shift", "{0}.h = vasr({1}.w,{2}.w,r7):sat", [y], [f"v{4 * q + 3}", f"v{4 * q + 1}"], L["shift"])
        op("shift", "{0}.ub = vasr({1}.h,{2}.h,r6):sat", [bv], [y, x], L["shift"])
        op("vstore", f"vmem(%[o{q}]+#0) = {{0}}", [], [bv], 1)
    for i, o in enumerate(ops):
        o.idx = i
    return ops


def emit_beta0(name, L):
    ops = allocate(build_beta0(L), vpool=[f"v{i}" for i in range(8, 32)], spool=[f"r{i}" for i in range(8, 16)],
                   fifo=True, apool=BETA0_APOOL)
    packets = schedule(ops)
    nm = sum(o.kind in ("vrmpy", "mpy2a") for o in ops)
    lines = ['      "{ r4 = zxtb(%[shms]); r7 = extractu(%[shms],#8,#8); r6 = lsr(%[shms],#16); r5 = #8 }\\n"']
    lines += ['      "{ ' + "; ".join(o.text for o in p) + ' }\\n"' for p in packets if p]
    ins = ['[x2] "r"(x2)', '[x1] "r"(x1)', '[pl] "r"(pl)', '[c] "r"(c)', '[rs] "r"(rs)', '[t0] "r"(t + 8)',
           '[t1] "r"(t + 24)', '[t2] "r"(t + 40)', '[rt] "r"(rt)', '[shms] "r"(sh | ma << 8 | mb << 16)', '[o0] "r"(o0)',
           '[o1] "r"(o1)']
    clob = ", ".join(f'"{r}"' for r in ACC + POOL + [f"r{i}" for i in range(0, 16)]) + ', "memory"'
    head = (f"// {name}: {nm} multiply ops, {len(ops)} instructions, {len(packets)} packets "
            f"({sum(1 for p in packets if not p)} empty)\n")
    return head + (f"inline void {name}(const uint8_t* x2, const uint8_t* x1, int pl, const uint8_t* c, int rs, "
                   f"const HVX_Vector* t, const int32_t* rt, int sh, int ma, int mb, uint8_t* o0, uint8_t* o1) {{\n"
                   f"  __asm__ volatile(\n" + "\n".join(lines) +
                   f"\n      :\n      : {', '.join(ins)}\n      : {clob});\n}}\n")


def allocate(ops, vpool=None, spool=None, fifo=False, apool=None):
    """Linear scan over the program order: symbolic temporaries -> physical registers (pairs even-aligned)."""
    def key(r):
        return r[1] if isinstance(r, tuple) and r[0] in ("hi", "lo") else r
    last = {}
    for o in ops:
        for r in o.reads:
            last[key(r)] = o.idx
    free_v = list(vpool or POOL)
    free_s = list(spool or SPOOL)
    free_a = list(apool or ["r0", "r1", "r2", "r3", "r4"])
    phys = {}
    releases = []
    for o in ops:
        keep = []
        for (after, regs, pool) in releases:
            if after < o.idx:
                pool.extend(regs)
            else:
                keep.append((after, regs, pool))
        releases = keep
        for w in o.writes:
            if not isinstance(w, tuple) or w in phys:
                continue
            if w[0] == "s":
                if not free_s:
                    raise SystemExit(f"out of scalar registers at op {o.idx}")
                r = free_s.pop(0)
                phys[w] = r
                releases.append((last.get(w, o.idx), [r], free_s))
            elif w[0] == "d":   # an even-aligned scalar pair (memd)
                ev = [int(x[1:]) for x in free_s]   # release order: the pair freed longest ago first
                n = next((n for n in ev if n % 2 == 0 and n + 1 in ev), None)
                if n is None:
                    raise SystemExit(f"out of scalar pairs at op {o.idx}")
                free_s.remove(f"r{n}")
                free_s.remove(f"r{n + 1}")
                phys[w] = (f"r{n + 1}:{n}", f"r{n}", f"r{n + 1}")
                releases.append((last.get(w, o.idx), [f"r{n}", f"r{n + 1}"], free_s))
            elif w[0] == "a":   # an address that valign also takes (Rt8: r0-r4 here)
                if not free_a:
                    raise SystemExit(f"out of address registers at op {o.idx}")
                r = free_a.pop(0)
                phys[w] = r
                releases.append((last.get(w, o.idx), [r], free_a))
            elif w[0] == "t":
                if not free_v:
                    raise SystemExit(f"out of vector registers at op {o.idx} ({o.fmt})")
                # prefer a register whose pair partner is taken (keeps whole pairs free for the multiplies)
                fs = set(free_v)
                r = free_v[0] if fifo else next((x for x in free_v if f"v{int(x[1:]) ^ 1}" not in fs), free_v[0])
                free_v.remove(r)
                phys[w] = r
                releases.append((last.get(w, o.idx), [r], free_v))
            else:   # pair
                ev = sorted(int(x[1:]) for x in free_v)
                pair = next((n for n in ev if n % 2 == 0 and n + 1 in ev), None)
                if pair is None:
                    live = {k: (v, last.get(k), next(x.fmt for x in ops if x.idx == last.get(k, -1))) for k, v in phys.items()
                            if k[0] != "s" and last.get(k, -1) >= o.idx}
                    raise SystemExit(f"out of vector pairs at op {o.idx} ({o.fmt}); free {free_v}; live {live}")
                free_v.remove(f"v{pair}")
                free_v.remove(f"v{pair + 1}")
                phys[w] = (f"v{pair + 1}:{pair}", f"v{pair}", f"v{pair + 1}")
                releases.append((last.get(w, o.idx), [f"v{pair}", f"v{pair + 1}"], free_v))

    def name(r):
        if isinstance(r, tuple) and r[0] == "hi":
            return phys[r[1]][2]
        if isinstance(r, tuple) and r[0] == "lo":
            return phys[r[1]][1]
        if isinstance(r, tuple):
            p = phys[r]
            return p[0] if isinstance(p, tuple) else p
        return r

    def regs(r):   # the physical registers a token touches
        if isinstance(r, tuple) and r[0] == "hi":
            return [phys[r[1]][2]]
        if isinstance(r, tuple) and r[0] == "lo":
            return [phys[r[1]][1]]
        if isinstance(r, tuple):
            p = phys[r]
            return [p[1], p[2]] if isinstance(p, tuple) else [p]
        return [r]
    for o in ops:
        o.text = o.fmt.format(*[name(r) for r in o.fargs])
        o.preg_w = [x for r in o.writes for x in regs(r)]
        o.preg_r = [x for r in o.reads for x in regs(r)]
    return ops


SCHED_KINDS = {"vload": "vld", "sload": "sld", "vrmpy": "m1", "splat": "splat", "mpy2": "m2", "mpy2a": "m2", "vstore": "vst", "perm": "pe",
               "shift": "sh", "alu": "alu", "salu": "salu"}


class PhysReg:
    """A physical register as hvx_sched's dependency unit."""
    def __init__(self, name):
        self.name = name

    def units(self):
        return [self]


def schedule(ops, windows=(40, 80, 130)):
    """The allocated ops in packets: hvx_sched's packet model and latencies (an earlier model kept shifts and vector
    ALU operations out of the 64-bit multiplies' packets, which the assembler allows: 412 -> 365 packets an 8 -> 8 block of 128
    pixels against a floor of 352)."""
    regs, g = {}, hvx_sched.Block()
    for o in ops:
        w = [regs.setdefault(x, PhysReg(x)) for x in o.preg_w]
        r = [regs.setdefault(x, PhysReg(x)) for x in o.preg_r]
        acc = None
        if "+=" in o.text and w:
            acc = PhysReg("")
            acc.units = lambda w=w: w
        g.op(SCHED_KINDS[o.kind], o.text, w, r, acc=acc)
    return min((hvx_sched.schedule(g.ops, None, win, 99) for win in windows), key=len)


def emit(GI, NP, NB, OUT16, U16IN, L, suffix="", FOLD=False, NEG=False):
    ops = allocate(build(GI, NP, NB, OUT16, U16IN, L, FOLD, NJ=2 if NEG else 4, NEG=NEG))
    packets = schedule(ops)
    nv = sum(o.kind == "vrmpy" for o in ops)
    GP = GI + (1 if FOLD else 0)
    lines = ['      "{ r5 = #8; r6 = #0; r7 = %[R] }\\n"']
    lines += ['      "{ ' + "; ".join(o.text for o in p) + ' }\\n"' for p in packets if p]
    tag = f"g{GI}{'f' if FOLD else ''}_p{NP}_nb{NB}_{'u16' if OUT16 else 'u8'}{'_hi' if U16IN else ''}{'_neg' if NEG else ''}{suffix}"
    nouts = 4 if OUT16 else NP
    ins = [f'[p{gi}] "r"(p[{gi}])' for gi in range(3 * GP)]
    ins += [f'[o{i}] "r"(o[{i}])' for i in range(nouts)]
    ins += ['[w] "r"(w)', '[R] "r"(R)'] + [f'[t{q}] "r"(t + {8 * q})' for q in range(NP if not OUT16 else 2)]
    if FOLD:
        ins.append('[wf] "r"(wf)')
    clob = ", ".join(f'"{r}"' for r in ACC + POOL + SPOOL + CONSTS) + ', "memory"'
    head = (f"// conv_blk_{tag}: {nv} vrmpy, {len(packets)} packets ({sum(1 for p in packets if not p)} empty); "
            f"{nv / len(packets):.2f} vrmpy a packet\n")
    return head + (f"inline void conv_blk_{tag}(const uint8_t* const p[{3 * GP}], uint8_t* const o[{nouts}], const int32_t* w, "
                   f"{'const int32_t* wf, ' if FOLD else ''}const HVX_Vector* t, int R) {{\n  __asm__ volatile(\n" + "\n".join(lines) +
                   f"\n      :\n      : {', '.join(ins)}\n      : {clob});\n}}\n")


LATS = {   # latency sets in packets (the device decides which schedule is fastest)
    "L1": {"vload": 2, "sload": 2, "mpy": 2, "perm": 1, "shift": 1, "alu": 1, "vrmpy": 1, "tload": 4},
    "L2": {"vload": 4, "sload": 3, "mpy": 3, "perm": 2, "shift": 2, "alu": 1, "vrmpy": 2, "tload": 6},
    "L3": {"vload": 6, "sload": 3, "mpy": 4, "perm": 2, "shift": 2, "alu": 1, "vrmpy": 2, "tload": 10},
    "L4": {"vload": 4, "sload": 3, "mpy": 3, "perm": 2, "shift": 2, "alu": 1, "vrmpy": 2, "tload": 6, "acc_alu": 1},
}
SHAPES = ((2, 2, False, False), (1, 1, False, False), (2, 1, True, True), (1, 1, True, True))


def main():
    args = sys.argv[1:]
    lab = bool(args) and args[0] == "--lab"     # every set suffixed (_L1, _L2, ...): kernels/conv_asm_lab.h
    sets = (args[1:] if lab else args) or ["L2"]
    out = ["// SPDX-License-Identifier: GPL-3.0-or-later", "// Generated by kernels/gen_conv_asm.py -- do not edit; regenerate.",
           "// latency sets (packets): " + "; ".join(f"{s} {LATS[s]}" for s in sets),
           "#pragma once", "#include <stdint.h>", "#ifdef __hexagon__", "namespace fc {"]
    for i, s in enumerate(sets):
        for GI, NP, OUT16, U16IN in SHAPES:
            for NB in (4, 2):
                out.append(emit(GI, NP, NB, OUT16, U16IN, LATS[s], "" if (i == 0 and not lab) else "_" + s))
        for NB in (4, 2):   # conv1 of G / Da: pass0's 9 channels (2 groups + the folded 9th) -> 8
            out.append(emit(2, 2, NB, False, False, LATS[s], "" if (i == 0 and not lab) else "_" + s, FOLD=True))
        for NB in (4, 2):   # the motion conv (8 -> 4, high-byte in, U16) with channels 2, 3 = 65536 - 0, 1
            out.append(emit(2, 1, NB, True, True, LATS[s], "" if (i == 0 and not lab) else "_" + s, NEG=True))
        sfx = "" if (i == 0 and not lab) else "_" + s
        a0 = [(0, -1), (0, 0), (1, -1), (1, 0)]                          # B's alpha0: s2d rows j - 1, j (taps x-1, x)
        a2 = [t for dy in range(3) for t in ((2 * dy, -1), (2 * dy + 1, 0), (2 * dy, 0))]   # alpha2: odd plane x-1, even, odd
        for NB in (4, 2):
            out.append(emit_taps(f"alpha0_blk_nb{NB}{sfx}", a0, 2, 1, NB, LATS[s]))
            out.append(emit_taps(f"alpha0_blk_c1zero_nb{NB}{sfx}", a0, 2, 1, NB, LATS[s], skip={1}))
            out.append(emit_taps(f"alpha2_blk_nb{NB}{sfx}", a2, 6, 2, NB, LATS[s]))
        out.append(emit_beta0(f"beta0_blk{sfx}", LATS[s]))
    out += ["}  // namespace fc", "#endif", ""]
    sys.stdout.write("\n".join(out))


if __name__ == "__main__":
    main()

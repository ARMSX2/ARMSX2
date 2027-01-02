# SPDX-License-Identifier: GPL-3.0-or-later
"""A small scheduler for straight-line HVX code (Hexagon V73, 128-byte vectors): the kernels of the flow engine that the
C++ compiler packs badly (gen_warp_asm.py) are written once in Python as a list of instructions on virtual registers and
come out as one inline-asm block with explicit registers and packets.

Why: compiled from intrinsics the same instructions took 1.6-2.4 times the packets (rolled loops, vectors and scalar
constants spilled to the stack, a third of the instruction slots on address arithmetic), and a thread issues one packet
every two cycles whatever is in it. gen_conv_asm.py did the same for the convolutions; this one schedules first and
allocates registers afterwards, and knows the whole packet model below.

The packet model, each rule tried on the assembler: at most 4 instructions; the HVX units are two multipliers,
one shifter, one permuter. vrmpy / vdmpy / vmpy>>16 take one multiplier, widening and word multiplies (vmpa, vmpye, vmpyie,
vmpy to a pair, vadd of bytes to a pair) both; vasr / vasl / vround the shifter; valign the permuter; every other vector
operation (add, min, logic, compare, vshuffe / vshuffo, vsplat excepted) any free unit, a pair operation two; an aligned vector
load or store any free unit too; vmemu the permuter and both memory slots; a gather both memory slots and no unit. Memory
slots: 2, one vector load and one vector store.

Registers may be written more than once (accumulators): dependencies follow program order. A pair's halves can be written
and read on their own.
"""
from __future__ import annotations


class V:
    """A vector register: alone, or one half of a Pair."""
    def __init__(self, n, pair=None, half=0):
        self.n, self.pair, self.half = n, pair, half

    def units(self):
        return [self]

    def __format__(self, spec):
        return f"<{self.n}>"


class Pair:
    def __init__(self, n):
        self.n = n
        self.lo, self.hi = V(f"{n}l", self, 0), V(f"{n}h", self, 1)

    def units(self):
        return [self.lo, self.hi]

    def __format__(self, spec):
        return f"<{self.n}>"


class S:
    """A scalar register (kind s), an even pair (kind d; .lo / .hi), or a predicate (kind q)."""
    def __init__(self, n, kind):
        self.n, self.kind = n, kind

    def units(self):
        return [self]

    def __format__(self, spec):
        return f"<{self.n}>"


class Ptr:
    """A C operand the block changes (a stepped pointer): not ours to allocate; a step is ready in the next packet."""
    def __init__(self, text):
        self.text = text

    def units(self):
        return [self]

    def __eq__(self, o):
        return isinstance(o, Ptr) and o.text == self.text

    def __hash__(self):
        return hash(self.text)

    def __format__(self, spec):
        return self.text


class Mem:
    """A memory vector written by one instruction and read by another of the same block (a gather's target)."""
    def units(self):
        return [self]


class Half:
    """A scalar pair's half, as an operand."""
    def __init__(self, d, hi):
        self.d, self.hi = d, hi

    def units(self):
        return [self.d]

    def __format__(self, spec):
        return f"<{self.d.n}{'H' if self.hi else 'L'}>"


# kind: (units, multipliers, shifter, permuter, memory slots, vector loads, vector stores)
KINDS = {
    "alu": (1, 0, 0, 0, 0, 0, 0), "alu2": (2, 0, 0, 0, 0, 0, 0),
    "m1": (1, 1, 0, 0, 0, 0, 0), "m2": (2, 2, 0, 0, 0, 0, 0),
    "sh": (1, 0, 1, 0, 0, 0, 0), "pe": (1, 0, 0, 1, 0, 0, 0),
    "vld": (1, 0, 0, 0, 1, 1, 0), "vldu": (1, 0, 0, 1, 2, 1, 0), "vst": (1, 0, 0, 0, 1, 0, 1),
    "sld": (0, 0, 0, 0, 1, 0, 0), "salu": (0, 0, 0, 0, 0, 0, 0), "gather": (0, 0, 0, 0, 2, 0, 1),
    "splat": (1, 1, 0, 0, 0, 0, 0),
}
# Packets between a result and its reader that cost no stall (measured on hexagon-sim --timing with four threads, every pair of
# kinds): it is the reader that decides. Any-unit operations and accumulators take a result from the packet before; the
# multipliers', the shifter's and the permuter's other operands need one packet in between; a loaded vector one more.
LAT = {"fast": 1, "slow": 2, "load": 1, "sload": 2, "gather": 14}
SLOW = {"m1", "m2", "sh", "pe", "gather"}


class Op:
    __slots__ = ("kind", "text", "w", "r", "acc", "idx", "n")

    def __init__(self, kind, text, w, r, acc=None, n=1):
        self.kind, self.text, self.acc, self.n = kind, text, acc, n
        self.w = [u for x in w for u in x.units()]
        self.r = [u for x in r for u in x.units()]


class Block:
    """Collects instructions in program order. Methods return the register they write."""

    _n = 0   # register names are unique over all blocks: streams of two blocks can be merged

    def __init__(self):
        self.ops = []

    def _id(self, p):
        Block._n += 1
        return f"{p}{Block._n}"

    def v(self):
        return V(self._id("v"))

    def pair(self):
        return Pair(self._id("w"))

    def op(self, kind, text, w, r, acc=None, n=1):
        o = Op(kind, text, w, r, acc, n)
        o.idx = len(self.ops)
        self.ops.append(o)
        return w[0] if w else None

    # ---- memory. Addresses are C operands ("%[p]") with an immediate in vectors
    def load(self, base, imm=0, d=None, after=None):   # after: the Mem a gather of this block writes
        d = d or self.v()
        return self.op("vld", f"{d} = vmem({base}+#{imm})", [d], [after] if after else [])

    def loadu(self, base, imm=0, d=None):
        d = d or self.v()
        return self.op("vldu", f"{d} = vmemu({base}+#{imm})", [d], [])

    def store(self, base, imm, x):
        self.op("vst", f"vmem({base}+#{imm}) = {x}", [], [x])

    def load_step(self, ptr):   # and the pointer to the next vector
        d = self.v()
        return self.op("vld", f"{d} = vmem({ptr}++#1)", [d, ptr], [ptr])

    def loadu_step(self, ptr, step):   # unaligned, and the pointer stepped by an immediate or a register ("#4", "%[rs8]") in bytes
        d = self.v()
        return self.op("vldu", f"{d} = vmemu({ptr}+#0); {ptr} = add({ptr},{step})", [d, ptr], [ptr], n=2)

    def set_ptr(self, ptr, base, off):
        self.op("sld", f"{ptr} = memw({base}+#{off})", [ptr], [])

    def zero(self):
        z = self.v()
        return self.op("alu", f"{z} = vxor({z},{z})", [z], [])

    def memw(self, base, off):
        r = S(self._id("s"), "s")
        return self.op("sld", f"{r} = memw({base}+#{off})", [r], [])

    def gather_to(self, base, mu, off, ptr):   # into the vector at ptr, stepped
        self.op("gather", f"vtmp.w = vgather({base},{mu},{off}.w).w; vmem({ptr}++#1) = vtmp.new", [ptr], [off, base, ptr], n=2)

    def store_step(self, ptr, x):
        self.op("vst", f"vmem({ptr}++#1) = {x}", [ptr], [x, ptr])

    def gather_hw(self, base, mu, off, dst, imm):   # 64 halfwords by a pair of word offsets (even elements: the low vector); -> Mem
        m = Mem()
        self.op("gather", f"vtmp.h = vgather({base},{mu},{off}.w).h; vmem({dst}+#{imm}) = vtmp.new", [m], [off], n=2)
        return m

    def memd(self, base, off):
        d = S(self._id("d"), "d")
        return self.op("sld", f"{d} = memd({base}+#{off})", [d], [])

    def gather(self, base, mu, off, dst, imm):
        self.op("gather", f"vtmp.w = vgather({base},{mu},{off}.w).w; vmem({dst}+#{imm}) = vtmp.new", [], [off], n=2)

    def splat(self, reg, d=None):
        d = d or self.v()
        return self.op("splat", f"{d} = vsplat({reg})", [d], [])

    # ---- any unit
    def a2(self, fmt, a, b, d=None, kind="alu"):
        d = d or self.v()
        return self.op(kind, f"{d}" + fmt.format(a=f"{a}", b=f"{b}"), [d], [a, b])

    def add_w(self, a, b, d=None): return self.a2(".w = vadd({a}.w,{b}.w)", a, b, d)
    def sub_w(self, a, b, d=None): return self.a2(".w = vsub({a}.w,{b}.w)", a, b, d)
    def add_h(self, a, b, d=None): return self.a2(".h = vadd({a}.h,{b}.h)", a, b, d)
    def adds_h(self, a, b, d=None): return self.a2(".h = vadd({a}.h,{b}.h):sat", a, b, d)
    def avg_uh(self, a, b, d=None): return self.a2(".uh = vavg({a}.uh,{b}.uh)", a, b, d)
    def sub_h(self, a, b, d=None): return self.a2(".h = vsub({a}.h,{b}.h)", a, b, d)
    def and_(self, a, b, d=None): return self.a2(" = vand({a},{b})", a, b, d)
    def xor(self, a, b, d=None): return self.a2(" = vxor({a},{b})", a, b, d)
    def or_(self, a, b, d=None): return self.a2(" = vor({a},{b})", a, b, d)
    def min_h(self, a, b, d=None): return self.a2(".h = vmin({a}.h,{b}.h)", a, b, d)
    def max_h(self, a, b, d=None): return self.a2(".h = vmax({a}.h,{b}.h)", a, b, d)
    def min_w(self, a, b, d=None): return self.a2(".w = vmin({a}.w,{b}.w)", a, b, d)
    def max_w(self, a, b, d=None): return self.a2(".w = vmax({a}.w,{b}.w)", a, b, d)
    def min_uh(self, a, b, d=None): return self.a2(".uh = vmin({a}.uh,{b}.uh)", a, b, d)
    def avg_h_rnd(self, a, b, d=None): return self.a2(".h = vavg({a}.h,{b}.h):rnd", a, b, d)
    def she_h(self, u, v, d=None): return self.a2(".h = vshuffe({a}.h,{b}.h)", u, v, d)    # (v.h[2i], u.h[2i])
    def sho_h(self, u, v, d=None): return self.a2(".h = vshuffo({a}.h,{b}.h)", u, v, d)    # (v.h[2i+1], u.h[2i+1])
    def she_b(self, u, v, d=None): return self.a2(".b = vshuffe({a}.b,{b}.b)", u, v, d)
    def sho_b(self, u, v, d=None): return self.a2(".b = vshuffo({a}.b,{b}.b)", u, v, d)

    def not_(self, a, d=None):
        d = d or self.v()
        return self.op("alu", f"{d} = vnot({a})", [d], [a])

    def mov(self, a, d=None):
        d = d or self.v()
        return self.op("alu", f"{d} = {a}", [d], [a])

    def cmp_gt_uh(self, a, b):
        q = S(self._id("q"), "q")
        return self.op("alu", f"{q} = vcmp.gt({a}.uh,{b}.uh)", [q], [a, b])

    def condsub_h(self, q, x, a):   # x -= a where q
        return self.op("alu", f"if ({q}) {x}.h -= {a}.h", [x], [x, q, a])

    def add_ww(self, a, b, d=None):   # pairs
        d = d or self.pair()
        return self.op("alu2", f"{d}.w = vadd({a}.w,{b}.w)", [d], [a, b])

    def zxt_ub(self, a, d=None):
        d = d or self.pair()
        return self.op("alu2", f"{d}.uh = vzxt({a}.ub)", [d], [a])

    def add_hh(self, a, b, d=None):
        d = d or self.pair()
        return self.op("alu2", f"{d}.h = vadd({a}.h,{b}.h)", [d], [a, b])

    # ---- one multiplier
    def rmpy(self, a, b, acc=None):
        if acc is not None:
            return self.op("m1", f"{acc}.uw += vrmpy({a}.ub,{b}.ub)", [acc], [acc, a, b], acc=acc)
        d = self.v()
        return self.op("m1", f"{d}.uw = vrmpy({a}.ub,{b}.ub)", [d], [a, b])

    def dmpy_hh(self, a, b, acc=None):
        if acc is not None:
            return self.op("m2", f"{acc}.w += vdmpy({a}.h,{b}.h):sat", [acc], [acc, a, b], acc=acc)   # (the sum takes both)
        d = self.v()
        return self.op("m1", f"{d}.w = vdmpy({a}.h,{b}.h):sat", [d], [a, b])

    def dmpy_hr(self, a, r, acc=None, d=None):
        rr = [r] if hasattr(r, "units") else []
        if acc is not None:
            return self.op("m1", f"{acc}.w += vdmpy({a}.h,{r}.h):sat", [acc], [acc, a, *rr], acc=acc)
        d = d or self.v()
        return self.op("m1", f"{d}.w = vdmpy({a}.h,{r}.h):sat", [d], [a, *rr])

    def mulhi_uh(self, a, b): return self.a2(".uh = vmpy({a}.uh,{b}.uh):>>16", a, b, None, "m1")
    def mul_hr_rnd(self, a, r):
        d = self.v()
        return self.op("m1", f"{d}.h = vmpy({a}.h,{r}.h):<<1:rnd:sat", [d], [a])

    # ---- both multipliers
    def mpa_ub(self, a, b, d=None):
        d = d or self.pair()
        return self.op("m2", f"{d}.h = vmpa({a}.ub,{b}.ub)", [d], [a, b])

    def addacc_ub(self, d, a, b):   # pair.h += a.ub + b.ub
        return self.op("m2", f"{d}.h += vadd({a}.ub,{b}.ub)", [d], [d, a, b], acc=d)

    def mpy_ub(self, a, b):
        d = self.pair()
        return self.op("m2", f"{d}.uh = vmpy({a}.ub,{b}.ub)", [d], [a, b])

    def mpy_hus(self, a, b, d=None):
        d = d or self.pair()
        return self.op("m2", f"{d}.w = vmpy({a}.h,{b}.uh)", [d], [a, b])

    def mpy_uh(self, a, b, acc=None):
        if acc is not None:
            return self.op("m2", f"{acc}.uw += vmpy({a}.uh,{b}.uh)", [acc], [acc, a, b], acc=acc)
        d = self.pair()
        return self.op("m2", f"{d}.uw = vmpy({a}.uh,{b}.uh)", [d], [a, b])

    def mpye_wuh(self, a, b, d=None): return self.a2(".w = vmpye({a}.w,{b}.uh)", a, b, d, "m2")     # (a.w x b.uh even) >> 16
    def mpyie_wuh(self, a, b, d=None): return self.a2(".w = vmpyie({a}.w,{b}.uh)", a, b, d, "m2")   # low 32 bits

    def mpy_hh(self, a, b, d=None):
        d = d or self.pair()
        return self.op("m2", f"{d}.w = vmpy({a}.h,{b}.h)", [d], [a, b])

    def mpy_hr(self, a, r, d=None):
        d = d or self.pair()
        return self.op("m2", f"{d}.w = vmpy({a}.h,{r}.h)", [d], [a])

    def mulhi32(self, a, m):   # the high words of the exact 64-bit products a.w x m.w
        p = self.pair()
        self.op("m2", f"{p} = vmpye({a}.w,{m}.uh)", [p], [a, m])
        self.op("m2", f"{p} += vmpyo({a}.w,{m}.h)", [p], [p, a, m], acc=p)
        return p.hi

    # ---- shifter
    def asracc_w(self, acc, a, r):
        return self.op("sh", f"{acc}.w += vasr({a}.w,{r})", [acc], [acc, a], acc=acc)

    def asr_wh_rnd_sat(self, u, v, r, d=None):
        d = d or self.v()
        return self.op("sh", f"{d}.h = vasr({u}.w,{v}.w,{r}):rnd:sat", [d], [u, v])

    def round_uwuh(self, u, v, d=None):
        d = d or self.v()
        return self.op("sh", f"{d}.uh = vround({u}.uw,{v}.uw):sat", [d], [u, v])

    def asr_h(self, a, r, d=None):
        d = d or self.v()
        return self.op("sh", f"{d}.h = vasr({a}.h,{r})", [d], [a])

    def asr_w(self, a, r, d=None):
        d = d or self.v()
        return self.op("sh", f"{d}.w = vasr({a}.w,{r})", [d], [a])

    def lsr_uh(self, a, r, d=None):
        d = d or self.v()
        return self.op("sh", f"{d}.uh = vlsr({a}.uh,{r})", [d], [a])

    def aslacc_w(self, acc, a, r):
        return self.op("sh", f"{acc}.w += vasl({a}.w,{r})", [acc], [acc, a], acc=acc)

    def asr_wuh_sat(self, u, v, r, d=None):
        d = d or self.v()
        return self.op("sh", f"{d}.uh = vasr({u}.w,{v}.w,{r}):sat", [d], [u, v])

    def asr_wh(self, u, v, r, d=None):   # no saturation
        d = d or self.v()
        return self.op("sh", f"{d}.h = vasr({u}.w,{v}.w,{r})", [d], [u, v])

    def asr_hub_sat(self, u, v, r, d=None):
        d = d or self.v()
        return self.op("sh", f"{d}.ub = vasr({u}.h,{v}.h,{r}):sat", [d], [u, v])

    def round_wh(self, u, v, d=None):
        d = d or self.v()
        return self.op("sh", f"{d}.h = vround({u}.w,{v}.w):sat", [d], [u, v])

    # ---- permuter
    def align(self, u, v, r, d=None):
        d = d or self.v()
        return self.op("pe", f"{d} = valign({u},{v},{r})", [d], [u, v])

    def lalign(self, u, v, r, d=None):
        d = d or self.v()
        return self.op("pe", f"{d} = vlalign({u},{v},{r})", [d], [u, v])


class Fail(Exception):
    pass


def deps_of(ops, lat):
    """{op: [(earlier op, packets between them)]}."""
    last, readers, deps = {}, {}, {}
    for o in ops:
        d = {}

        def need(p, dist):
            if p is not o:
                d[p.idx] = max(d.get(p.idx, 0), dist)
        for u in o.r:
            if u in last:
                w = last[u]
                if isinstance(u, Mem):
                    need(w, lat["gather"])
                    continue
                if isinstance(u, Ptr) and w.kind != "sld":
                    need(w, 1)
                    continue
                if w.kind in ("sld", "salu"):
                    need(w, lat["sload"] if w.kind == "sld" else 1)
                    continue
                d1 = lat["slow"] if o.kind in SLOW and not (o.acc is not None and u in o.acc.units()) else lat["fast"]
                need(w, d1 + (lat["load"] if w.kind in ("vld", "vldu") else 0))
        for u in o.w:
            for rd in readers.get(u, ()):
                need(rd, 0)
            if u in last:
                need(last[u], 1)
        for u in o.r:
            readers.setdefault(u, []).append(o)
        for u in o.w:
            last[u] = o
            readers[u] = []
        deps[o.idx] = d
    return deps


def merge(*streams):
    """Independent instruction streams (lists of Op) interleaved in program order, each advancing evenly, as one Block."""
    items = [((i + 0.5) / len(ops), n, i, o) for n, ops in enumerate(streams) for i, o in enumerate(ops)]
    g = Block()
    for _, _, _, o in sorted(items, key=lambda t: t[:3]):
        o.idx = len(g.ops)
        g.ops.append(o)
    return g


def schedule(ops, lat=None, window=60, limit=30, caps=None, spread=0):
    """Packets (lists of ops). window: how far past the oldest waiting op it looks; limit: vector registers live at once;
    caps: the same for predicates (q) and scalar registers (s, d). spread: packets between two gathers (the gather unit is shared by the
    threads and takes 3-13 cycles each: issued back to back they hold the thread, spread out they run behind the arithmetic)."""
    caps = {"v": limit, "q": 4, "s": 99, "d": 99, **(caps or {})}

    def cls(u):
        return "v" if isinstance(u, V) else u.kind if isinstance(u, S) else None
    lat = {**LAT, **(lat or {})}
    deps = deps_of(ops, lat)
    succ = {o.idx: [] for o in ops}
    for i, d in deps.items():
        for p, dist in d.items():
            succ[p].append((i, dist))
    height = {}
    for o in reversed(ops):
        height[o.idx] = max((dist + height[s] for s, dist in succ[o.idx]), default=0)
    uses = {}
    for o in ops:
        for u in set(o.r) | set(o.w):
            if cls(u):
                uses.setdefault(u, set()).add(o.idx)
    live, where, packets, left, last_gather = set(), {}, [], list(ops), -99
    while left:
        pk = len(packets)
        cur, use, n = [], [0] * 7, 0
        cap = (4, 2, 1, 1, 2, 1, 1)
        oldest = left[0].idx
        for o in sorted(left[:window], key=lambda o: (-height[o.idx], o.idx)):
            if n + o.n > 4:
                continue
            if o.kind == "gather" and pk < last_gather + spread:
                continue
            k = KINDS[o.kind]
            if any(use[i] + k[i] > cap[i] for i in range(7)):
                continue
            if o.kind == "vldu" and n + o.n > 3 or any(c.kind == "vldu" for c in cur) and n + o.n > 3:
                continue
            if any(p not in where or where[p] + dist > pk for p, dist in deps[o.idx].items()):
                continue
            new = {u for u in o.w if cls(u) and u not in live}
            if new and o.idx != oldest:
                done = {u for u in set(o.r) | set(o.w) if cls(u) and u in live and uses[u] <= {o.idx} | set(where)}
                over = False
                for c in {cls(u) for u in new}:
                    n_c = sum(cls(u) == c for u in live) + sum(cls(u) == c for u in new) - sum(cls(u) == c for u in done)
                    over = over or n_c > caps[c]
                if over:
                    continue
            for i in range(7):
                use[i] += k[i]
            n += o.n
            cur.append(o)
            where[o.idx] = pk
            if o.kind == "gather":
                last_gather = pk
            live |= new
        for o in cur:
            left.remove(o)
        live = {u for u in live if not uses[u] <= set(where)}
        packets.append(cur)
        if len(packets) > 30 * len(ops):
            raise Fail("stuck")
    return packets


def allocate(packets, vregs=range(32), sregs=(), dregs=(), qregs=(0, 1, 2, 3)):
    """Physical registers over the schedule: {register object or name: text}."""
    first, last = {}, {}
    for t, p in enumerate(packets):
        for o in p:
            for u in o.r:
                last[u] = t
            for u in o.w:
                first.setdefault(u, t)
                last[u] = max(last.get(u, t), t)
    items = {}   # allocation unit -> (first, last, size)
    for u in first:
        if not isinstance(u, (V, S)):
            continue
        key = u.pair if isinstance(u, V) and u.pair is not None else u
        f, l = first[u], last[u]
        if key in items:
            f, l = min(f, items[key][0]), max(l, items[key][1])
        items[key] = (f, l)
    for u in last:
        if isinstance(u, (V, S)) and u not in first:
            raise Fail(f"{u.n} is read but never written")
    names, busy = {}, {}   # physical -> last packet in use

    def free(r, f):   # a register read in packet f for the last time may be written in packet f
        return busy.get(r, -1) <= f
    order = sorted(items.items(), key=lambda kv: (kv[1][0], 0 if isinstance(kv[0], Pair) else 1))
    for key, (f, l) in order:
        l = max(l, f + 1)   # written in f, never read: still its own in f
        if isinstance(key, Pair):
            c = [(max(busy.get(f"v{r}", -1), busy.get(f"v{r + 1}", -1)), r) for r in vregs if r % 2 == 0 and r + 1 in vregs
                 and free(f"v{r}", f) and free(f"v{r + 1}", f)]
            if not c:
                raise Fail(f"no vector pair free at packet {f}")
            r = max(c)[1]
            busy[f"v{r}"] = busy[f"v{r + 1}"] = l
            names[key.n] = f"v{r + 1}:{r}"
            names[key.lo.n], names[key.hi.n] = f"v{r}", f"v{r + 1}"
        elif isinstance(key, V):
            c = [r for r in vregs if free(f"v{r}", f)]
            if not c:
                raise Fail(f"no vector register free at packet {f}")
            # one whose partner is busy longest keeps whole pairs free
            r = max(c, key=lambda r: (busy.get(f"v{r ^ 1}", -1) > f, busy.get(f"v{r}", -1)))
            busy[f"v{r}"] = l
            names[key.n] = f"v{r}"
        else:
            pool = {"s": [(f"r{r}",) for r in sregs], "d": [(f"r{r + 1}", f"r{r}") for r in dregs], "q": [(f"q{r}",) for r in qregs]}[key.kind]
            c = [p for p in pool if all(free(x, f) for x in p)]
            if not c:
                raise Fail(f"no {key.kind} register free at packet {f}")
            p = min(c, key=lambda p: max(busy.get(x, -1) for x in p))
            for x in p:
                busy[x] = l
            names[key.n] = p[0] if len(p) == 1 else f"{p[0]}:{p[1][1:]}"
            if len(p) == 2:
                names[key.n + "H"], names[key.n + "L"] = p
    return names


def render(packets, names):
    import re
    out = []
    for p in packets:
        if p:
            out.append("{ " + "; ".join(re.sub(r"<(\w+)>", lambda m: names[m.group(1)], o.text) for o in p) + " }")
    return out


def best(block, lats=(None,), windows=(20, 30, 45, 60, 90, 130, 200), limits=(32, 31, 30, 29, 28, 27, 26, 24), spread=0, **alloc):
    """The shortest schedule that can be given registers: (packets, lines)."""
    found = None
    for lat in lats:
        for w in windows:
            for lim in limits:
                try:
                    p = schedule(block.ops, lat, w, lim, {"d": len(alloc.get("dregs", ())), "s": len(alloc.get("sregs", ()))}, spread)
                    if found and len(p) >= found[0]:
                        continue
                    nm = allocate(p, **alloc)
                except Fail:
                    continue
                found = (len(p), p, nm, (w, lim))
                break
    if not found:
        raise SystemExit("no schedule could be given registers")
    return found[1], render(found[1], found[2]), found[3]

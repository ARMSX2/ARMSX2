# PINE inspection and execution controls

Start with [the session protocol](../PINE.md). Each request includes `op` and
`i`. Queries omit `n`. The controls documented here include `n` and require
debugger mode.
**Include the current stop token `at` on every request here except `info`,
`sample` and `samplePoints`.** Those three omit it and also work while running
when the session is free. A running machine or an outdated token gives
`stale` on a stopped query. Obtain the current token from `info`.

Below, field lists give the additional members of the JSON object. A trailing
`?` marks an optional member. Omit unused members. The examples assume
the indicated request numbers, control numbers and stops.

- `cpu` is `"ee"` (Emotion Engine) or `"iop"` (I/O Processor).
- Sizes, counts, indices, offsets in lists, epoch numbers, publication
  numbers and frame numbers are unsigned 32-bit JSON integers. Indices
  and page offsets start at zero. Bounds are inclusive. Cycle counters
  are **decimal strings** to preserve all 64 bits.
- Addresses, instruction words and checksums such as `crc` are strings of
  eight lowercase hex digits. Register values are hex strings with the most
  significant digit first, padded to their full width. Byte strings use two
  lowercase hex digits per byte in increasing memory order. For example,
  the instruction word `2402ffff` occupies the bytes `ffff0224`.
  SHA-256 digests use 64 lowercase hex digits.
- A RAM range is `[space,addr,size]`, with a physical byte offset and a
  positive byte count. It must fit completely in `ee.ram` or `iop.ram`
  (normally 32 MiB and 2 MiB, respectively). Address arithmetic must not wrap.
  Use `translate` before passing a virtual address to a physical operation.

## Machine state

| Query | Additional fields | Success payload |
| --- | --- | --- |
| `info` | none | Current machine description, configuration and identity below |
| `sample` | none | `epoch, frame, publication, ageMs`. A fresh sample increments the publication number and reports zero age |
| `samplePoints` | `cpu, offset, limit, publication?` | A frozen [point list](#listing-points) with `cpu, epoch, frame, cycle, publication`. Debugger mode only |

`info` returns `epoch, frame, state, mode, iopThread, caps, config, serial, crc`.
During a checkpoint trial, `frame` counts from the start of the trial. The machine
description includes the same capability strings and optional `channels`
as the session greeting. `state` is `running` or `stopped`. A stopped machine
adds `at` and [stop details](#stop-details). `mode` is `live` or `debugger`.
`iopThread` is `off`, `lockstep` or `threaded`. The `config` object has
`ee` and `iop`, each `arm64` or `interpreter`.

`elfSha256` appears when the booted executable has a digest. A debugger
with checkpoint input also gets `input`. An active trial adds the load
reference `ref` and base digest `image`. The runner adds `runtime` with
strings `binary, source, bios, iopThread, renderer, cycleRate`, integers
`api, cycleSkip` and booleans `fastmem, cache, vu0, vu1, mtvu, gsSplit,
dynamicRate`. Renderer values are `null`, `nullhw`, `software` and `hardware`.

## Memory and instructions

| Query | Additional fields | Success payload |
| --- | --- | --- |
| `translate` | `cpu, addr, size` (1–4194304 bytes) | `space, addr, size` for a single contiguous RAM mapping of the virtual span. Device handlers and discontinuities give `unmapped` |
| `read` | `ranges` (1–32 RAM ranges, at most 4096 bytes combined), `sequence?` | `bytes` is an array of byte strings in request order. With a marker, also returns integer `sequence` |
| `readLocal` | `range` (one local range, 1–4096 bytes) | `bytes` is a single byte string |
| `search` | `range` (up to 4194304 bytes), `bytes` (1–256 bytes), `limit` (1–256) | `matches` is an ascending array of physical offsets, including overlapping matches. Boolean `more` indicates another match |
| `disasm` | `cpu, addr, count` (1–128 words) | `instructions` is an array of `{addr, word, text}` starting at the aligned physical offset |
| `assemble` | `cpu, addr, lines` (1–64 strings) | `words` is an array of instruction words and `bytes` is their concatenated little-endian encoding. No memory changes |
| `function` | `cpu, addr, count` (1–256 words) | Static transfers and symbol information for an aligned physical window, detailed below |

Use the `read.sequence` capability for a guest producer that publishes an odd counter
while updating and an even counter when complete. Supply `sequence` as an
additional aligned four-byte RAM range. An odd or changing marker gives
`incomplete`. A failed range prevents the whole read.

`readLocal` uses the range layout with a local byte offset. The spaces are
`ee.scratch` (16384 bytes), `vu0.data` and `vu0.micro` (4096 each), and
`vu1.data` and `vu1.micro` (16384 each). Threaded vector unit 1 makes the
last two spaces `unsupported`.

`assemble` uses the aligned starting program counter (PC) and advances it
by four per line. Each line is one instruction, 1–128 bytes of printable
ASCII or horizontal tabs. Use lowercase mnemonics and register names.
Immediate operands accept integer [expressions](#expressions) and symbols,
without register reads or memory operands in the expression. Specify absolute
branch and jump targets. An encoding error returns `invalid` with the failing
`addr` and no partial output.

```json
{"i":4,"op":"assemble","at":"1.1","cpu":"iop","addr":"00000100","lines":["addiu v0,zero,-1","bne $v0,$0,0x100","nop"]}
```

```json
{"i":4,"ok":true,"words":["2402ffff","1440fffe","00000000"],"bytes":"ffff0224feff401400000000"}
```

`function` returns `count, opcodeHash, edges`. To reproduce the hash, start
with zero and compute `h = (31 * h + (word >> 26)) mod 2^32` for each
unsigned word in the requested window. Each edge has `pc, word, kind`
(`call`, `jump`, `return` or `branch`)
and either a direct `target` or a source `register` index. Relative branches
also have boolean `likely`. A function symbol covering `addr` adds
`name, mangled, entry, size, noReturn, stackFrame?` to the reply. Sizes
are bytes and `noReturn` is boolean.

## Registers and threads

- `registers` takes `cpu` and returns `pc, cycles, cycleEpoch, groups`.
  Compare cycles within one processor and epoch. Each group has `name`
  and a `registers` array. An empty group can have an `unavailable` reason.
  Each register has `name, value` and either a `readOnly` reason string or
  a `mask` of potentially writable bits. Actual write access depends on
  the debugger mode and current stop. Use the position in the group as
  `index` for [register edits](#guarded-edits).
- `threads` takes `cpu` and returns `threads`, an array of 1–256 objects with
  `id, pc, entry, status, priority, wait, waitId`. The running thread uses
  the live PC. Other threads use the saved PC. An empty or oversized list
  gives `unavailable`. Status codes are 0 invalid, 1 running, 2 ready,
  4 waiting, 8 suspended, 12 waiting and suspended, 16 dormant. Wait codes
  0–7 mean none, semaphore, sleep, delay, event flag, mailbox, variable
  pool and fixed pool, respectively.
- `stack` takes `cpu, tid?, limit?`. Omit the thread ID for the running
  thread. The limit is 1–64 frames, default 64. An unusable requested
  context gives `unavailable`. Successful replies have `estimated:true`,
  `source` (`live` or `saved`), `ra`, `frames`, `reason` and boolean `more`.
  A verified thread adds `thread, status, stackBase, stackSize, context?`
  with the saved context address when used.

The stack starts at the selected PC. Each frame has `pc, sp, phase, evidence`.
Possible phases are `unknown`, `before`, `allocated`, `leaf` and `restored`.
Call evidence is `unknown`, `direct` or `indirect`. The unwinder adds
`word, entry, label, size, callerSp, save, link, call, callWord, slotWord,
target` individually as it finds them. `size` is a byte count, `label` is
text and the other optional fields are hex words. The final frame can be
partial. The possible values of `reason` are `unverifiedThread`,
`unmappedPc`, `missingPrologue`, `stackBounds`, `unmappedFrame`,
`stackAdjustment`, `invalidSave`, `unmappedSave`, `returnMismatch`,
`returnUnavailable`, `unmappedCall`, `notCall`, `branchInSlot`,
`targetMismatch`, `budget`, `cycle` and `limit`. Only `limit` sets `more`.

## Expressions

`evaluate` takes `cpu, expr`. Supply 1–256 printable ASCII bytes. Horizontal
tabs are also accepted. The result `value` is a 16-digit hex string. An
integer result omits `kind`. For `"kind":"f64"`, interpret the bits as a
binary64 floating-point number. A parse or evaluation failure gives `invalid`.

- Integers are unsigned 64-bit with wrapping arithmetic. **Bare integers
  are hexadecimal.** Use `0x` for explicit hex, `0d` for decimal or `0b`
  for binary. Use a decimal point for floating literals such as `1.5e-2`.
  Mixed arithmetic and comparisons promote to binary64. Bit operations,
  shifts and remainder require integers. Division by zero, shifts of 64
  or more and nonfinite results fail.
- Register references ignore case. Use `r0` through `r31`, `$0` through
  `$31`, or names such as `sp`, `$v0`, `s8`, `fp`, `pc`, `hi` and `lo`.
  Wide integer registers contribute the low 64 bits. EE `f0` through `f31`
  give floating values. Prefer `0x` to disambiguate hex from register names.
- `[address]` reads four bytes from a virtual RAM address.
  `[address,width]` accepts 1, 2, 4 or 8 bytes, naturally aligned, and
  zero-extends the little-endian result. Both arguments are expressions.
  `target` is the virtual address of a load or store at the PC, or the
  access address on a watch hit. `load` and `store` require the matching
  direction. For example, `[load,2]` reads the halfword there.
- Stopped evaluation and assembly can resolve unambiguous function, global
  and label names. Names may contain ASCII letters, digits, underscores
  and dots, and may use `::` for scope. Point expressions
  exclude symbols. The debugger checks point expressions at installation
  unless they reference `target`, `load` or `store`. It evaluates them
  again at the hit using the instruction PC.

Use parentheses for grouping. Precedence runs from highest to lowest below.
Binary operators associate left to right. Logical operators and the ternary
operator evaluate only the needed operands. Zero is false.

```text
+ - ~ !       unary
* / %
+ -
<< >>
< <= > >=
== !=
&
^
|
&&
||
? :
```

The evaluator allows 128 tokens, 24 parser levels, 192 compiled operations,
32 stacked values and 16 executed reads per expression. Decoding a memory
instruction for its address can consume one read.

```json
{"i":5,"op":"evaluate","at":"1.1","cpu":"ee","expr":"sp != 0 ? [sp + 0d16,4] : 0"}
```

## Symbols and modules

For `symbols` and `variables`, supply a string `query` of up to 128 bytes
(empty matches all names) and a `limit` of 1–64. Both return boolean `more`
without a continuation cursor. Narrow the query to refine the results.

- `symbols` takes `cpu, query, limit` and matches a case-sensitive substring.
  The `symbols` array contains `{addr, size, kind, name}` with `kind` equal
  to `function`, `global` or `label`.
- `variables` takes `cpu, scope, query, limit` and matches a case-insensitive
  substring of the first 192 name bytes. Scope is `global`, `local` or
  `parameter`. The last two use the current function and add `function`
  and, if known, `callerSP`. Missing scope information gives `unavailable`.
  The scan stops at the limit or 16384 candidates, so `more` can mean
  unexamined candidates.

Each `variables` row has `name, type, size, storage, available`. A known
live interval adds `begin, end, live`, with exclusive end. Storage is
`register` with optional register index `register`, `stack` with signed
decimal string `offset` relative to the caller's stack pointer, or
`global`. Memory rows may include `addr`. Boolean `available` reports
whether the row includes `bytes`. Reading a value requires an active
variable with known nonzero size and readable storage, up to 64 bytes
in RAM or one general register (16 bytes EE, 4 bytes IOP).

| Query | Additional fields | Success payload |
| --- | --- | --- |
| `modules` | `cpu, limit` (1–64), `offset?` (0–255, default 0) | `source, offset, total, more, modules` |
| `libraries` | `cpu:"iop", offset` (0–256), `limit` (1–32) | `source:"loadcore", exports, offset, total, next, more, libraries` |
| `moduleHistory` | `cpu:"iop", offset, limit` (1–32), `generation?` | `source:"loadcore", firmware, exports, partial:true, generation, oldest, lost, next, more, events` |

For `modules`, advance `offset` by the number of rows returned while `more`
is true. EE uses `source:"symbols"` and rows `{name, addr?, size}`. IOP
uses `source:"firmware"` and rows `{node, name, version, entry, gp, addr,
textSize, dataSize, bssSize}`. Versions and sizes are integers.

A library row has `table, name, major, minor`. If function addresses
are present it also has `count, functionsSha256` for their little-endian
word sequence. `libraries` returns the current list. Use `next` as the
next offset. Inspect the `exports` and, where present, `firmware` status
strings even on success. Values other than `ok` (such as `unavailable`,
`unmapped` or `incomplete`) indicate gaps.

`moduleHistory` enables observation. Start with `offset:0` and omit
`generation`. Subsequent requests supply the returned positive `generation`
and use `next` as the nonzero `offset`, including when polling again
after a later stop. These offsets are **event sequence numbers**. The
server keeps the newest 512 events, reports the first retained number in
`oldest` and counts discarded events in `lost`. Restart from zero on
`stale`. A `libraries` query also updates observations while history is
active. The history is partial and `candidate` and `listed` can change.

Each event has `seq, kind, candidate` and may link to a prior sequence in
`previous`. It can carry IOP module fields, library fields plus boolean
`listed`, or `address?` and `invalid?` for an unresolved event. Kinds are
`register`, `release`, `upgrade`, `moduleSeen`, `moduleMissing`, `moduleGap`,
`librarySeen`, `libraryMissing`, `libraryGap`, `tableChanged`, `tableExpired`,
`iopReset` and `symbolsCleared`.

## Guarded edits

Controls in this chapter require a debugger-owned stop except for `undo`
and removing an owned point. Check `caps` first. During a checkpoint trial
use the trial protocol for edits and execution. Ordinary edits, point
changes and stepping are unavailable there.

| Control | Additional fields | Conditions |
| --- | --- | --- |
| `write` | `writes` | Array of 1–16 `[range,expectedBytes,replacementBytes]` triples, up to 256 bytes combined. Both byte strings must exactly fill the RAM range. No overlapping ranges in one space |
| `setRegister` | `cpu, group?, index, expected, value` | Group defaults to `GPR`. Use the exact register width for both hex strings. Every bit outside the returned `mask` must stay unchanged |
| `setPC` | `cpu, expected, value` | Both PCs must be aligned. The destination must map to a full RAM instruction. A pending branch or delay slot can make redirection `unsafe` |
| `undo` | `edit` | Positive integer from the active edit reply. Checks that the edited values still match before restoring the originals |

Both processors expose `GPR` indices 0–34. Index 0 is constant, 32 uses
`setPC`, 33 is `hi` and 34 is `lo`. General registers are 128 bits on EE
and 32 on IOP, except the 32-bit PC. EE also exposes `CP0`, `FPR`, `FCR`
and `VU0i` (0–31, 32 bits), `VU0f` (0–32, 128 bits) and `GS` (0–18,
64 bits). Query `registers` at the same stop for write permissions.
Read-only targets can give `unsupported`. Protected bit changes or busy
vector state can give `unsafe`.

The server validates the full edit before writing. Wrong expected contents
give `mismatch`. An overlap, a second outstanding edit or a failed undo
comparison gives `conflict`. A successful edit returns `edit` equal to its
`n` and a **new** `at`. Undo returns another new `at`. Resuming execution
expires ordinary undo and leaves the modified machine disposable. Undo
before executing to restore the previous contents.

```json
{"i":6,"op":"write","n":2,"at":"1.1","writes":[[["ee.ram","00102000",4],"01000000","02000000"]]}
```

```json
{"i":6,"ok":true,"n":2,"next":3,"edit":2,"at":"1.2"}
```

```json
{"i":7,"op":"undo","n":3,"at":"1.2","edit":2}
```

## Breakpoints and watchpoints

Check for `ee.traps` or `iop.traps` for the chosen processor. The limit
is 64 owned points across both processors, including temporary ones.
The following controls return the unchanged `at` on success.

- `breakpoint` takes `cpu, action, addr`. Use an aligned virtual instruction
  address mapping to RAM. Duplicate instruction locations, including
  equivalent EE aliases, conflict.
- `watchpoint` takes `cpu, action, range, access`. Use a physical range
  of 1–65536 bytes in that processor's RAM and `read`, `write` or `both`.
  Watch ranges on the same processor cannot overlap.

`action` is `add`, `replace` or `remove`. Only `replace` requires and
accepts `previous`, the old address or range. Specify the entire replacement
policy, including values that should survive. Removal accepts no policy
fields and requires the matching target and, for a watch, matching access.
Only owned points can be replaced or removed.

### Optional policy fields for add and replace

| Field | Type and default | Behavior |
| --- | --- | --- |
| `enabled` | boolean, true | Disabled points remain in the list |
| `condition` | string, omitted | Nonzero [expression](#expressions) matches. Use 1–256 printable ASCII bytes |
| `maxHits` | integer, 0 | Disable after this many matches since enabling. Zero means unlimited |
| `log` | boolean, false | Record matching hits in `pointLog` |
| `continue` | boolean, false | Continue after a match. Predicate or log evaluation faults still stop |
| `format` | string, empty | Requires `log:true` if supplied. Up to eight `{expression}` fields. Use `{{` and `}}` for literal braces |
| `description` | string, empty | Client label retained in listings |
| `temporary` | boolean, false | Breakpoints only. True removes the point at the next pause, regardless of cause. Incompatible with positive `maxHits` or `continue:true` |
| `change` | boolean, false | Only for `access:"write"`. True requires the processor's `.change` capability and a verified change to the watched bytes after a store |
| `afterAccess` | boolean, false | Watches only. True requires the processor's `.afterAccess` capability. Observe completed accesses including identical writes. Cannot combine with `change:true` |

Policy strings allow ASCII space through `~`, up to 256 bytes.
An ordinary watch triggers before the access. A change watch ignores
unverifiable changes. An `afterAccess` watch stops on an unverifiable
access with `accessFault`. A false condition skips counting and logging.
A failed predicate stops without incrementing hit counts. Log fields are
evaluated after counting a match.

Replacing a policy at the same target and access retains total hits.
Re-enabling resets the count since enabling. Changing the address, range
or access resets both counts. Counters saturate at 4294967295.

```json
{"i":8,"n":4,"op":"watchpoint","at":"1.3","cpu":"ee","action":"add","range":["ee.ram","00102000",4],"access":"write","change":true,"condition":"v0 != 0","maxHits":3,"log":true,"format":"pc={pc} address={store}"}
```

### Installing a saved profile

`armProfile` takes `cpu, serial, crc, elfSha256, guard, points`. Both
processors must have empty point lists. Match `serial` (up to 128 bytes),
`crc` and `elfSha256` against the booted executable reported by `info`.
`guard` is a client-supplied nonzero 64-digit lowercase hex tag. The
server echoes this tag and checks the executable and per-point digests
independently.

Supply 1–16 objects in `points`. Each contains `sha256`, the optional
policy fields above and either `addr` or `range, access`. Omit `op`,
`action`, `cpu` and request metadata inside the array. A profile requires
`log:true` for `continue:true`. Use nonoverlapping physical spans, including
instruction locations, totaling at most 262144 bytes. An instruction's
aligned offset must also fetch the same physical bytes as a virtual PC.
Hash the raw bytes of that instruction (four bytes) or the whole watched
range. Identity or digest mismatch gives `wrongImage`. Installation is
all-or-nothing and success returns `at, guard, armed` with the point count.

### Listing points

The stopped query `breakpoints` takes `cpu` and optionally **both**
`offset` (0–256) and `limit` (1–24). Defaults are 0 and 24.
`samplePoints` requires `cpu, offset, limit` with offset 0–255 and limit
1–24. Start at zero without `publication`. Each first page replaces
the previous frozen list. For subsequent pages, include the same
positive `publication` and `cpu` with a nonzero offset. Restart at zero
on `stale`. A sample cannot be taken during active bounded execution.

Both queries return `offset, total, more, revision, points, watches`.
Pagination counts breakpoints first and watches second in one sequence.
Advance by the **sum** of both array lengths while `more` is true.
`revision` is a SHA-256 digest of the entire list, including counters.
Restart a stopped listing if the revision changes. A list beyond the
256-point capture limit gives `quota`.

- Common row fields are `addr, enabled, owned, hits, sinceEnabled, maxHits,
  conditional`. The counts are integers and the flags are booleans.
- Owned rows add `log, continue, format, description` and, if conditional,
  `condition`.
- `points` rows include `temporary`. `watches` rows include `size, access,
  change, afterAccess`. Reconstruct a watch range from the CPU's RAM
  space, `addr` and `size`.

### Hit log

The stopped query `pointLog` takes `offset` (0–64) and `limit` (1–16).
It returns `offset, total, dropped, rows` across both processors. The
first 64 logged events are retained and later events increment `dropped`.
Reading leaves rows in place. Paging ends when the offset plus the
returned row count reaches `total`.

Each row has `seq, cpu, cycle, pc, start, total, predicateFault, format,
kinds, values`. Sequence numbers start at one. Here `start` is the point
address and `total` is its hit count. The server returns the format string
and parallel arrays in placeholder order. Each kind is `u64`, `f64` or
`unavailable` and its value is 16 hex digits or the string `unavailable`.
Faults attempt to log even with logging disabled. Watch rows add exclusive
`end`, the actual access `addr`, `access` (`read` or `write`) and the
[access fields](#access-fields). The row's `pc` identifies the instruction.

## Bounded execution

`step` takes `cpu, kind`. `runTo` takes `cpu, addr`. Both controls accept
optional `frames` (1–600, default 600) and `ms` (1–120000, default 5000).
Execution can stop on a point from either processor before the requested
operation completes. Check the actual `reason` on every reply. Successful
completion adds `target`, the final PC of the requested processor.

| Step kind | Behavior |
| --- | --- |
| `into` | Execute one instruction including any executed branch delay slot |
| `over` | On a linking instruction, track nested calls to the matching return. Otherwise step into |
| `out` | Verify the current caller first, then track calls until returning to that caller with its stack pointer restored |
| `slot` | Split a supported branch before its delay slot. A slot skipped by the branch produces no pending slot |

Check `step` and the processor's trap capability. Stepping requires the IOP
thread off or in lockstep without skew. An unverified caller, an unsafe
instruction pair or an unsupported execution boundary can give
`unavailable`. Changing threads, altered call sites or exceeding the
32-frame tracking capacity can make a return uncertain.

`slot` additionally requires `step.slot`, an isolated runner with the IOP
thread off, and no trial, outstanding edit or owned points. Splitting
makes the machine disposable. While `reason` is `pendingSlot`, inspect the
stop normally. To execute the pending instruction, send `step` with
`kind:"into"` on that CPU or `resume` to continue running afterward.
Other mutations conflict. Closing ends the session.

`runTo` requires a mapped, aligned virtual instruction address distinct
from the current PC, including EE aliases. It uses a temporary breakpoint
or an existing enabled, unconditional, stopping point at the destination.
The stopped reply adds `runTo` (requested address), `reached` (boolean)
and `persistent` (true if it reached a reused permanent point).
**A successful reply can have `reached:false`.**

```json
{"i":9,"n":5,"op":"runTo","at":"1.3","cpu":"ee","addr":"00101000","frames":60,"ms":3000}
```

After execution starts, a limit, cancellation, expiry or incomplete
step can return `ok:false` with `effect:"advanced"`, stop details and a
new `at`. In particular `uncertain` gives `incomplete` and reaching a
frame limit without a hit or step gives `timeout`. An exception can
itself be a successful step stop. Use the session recovery rules if the
outcome is pending or unknown.

## Stop details

For `state:"stopped"`, `at` identifies the stop and `reason` selects the
additional fields below. A stop's `pc` is the reported program counter.

| Reason | Additional fields |
| --- | --- |
| `pause`, `external` | None. The debugger owns a `pause`. An `external` stop belongs to another source |
| `entry` | `cpu:"ee", pc, word, entryCrc, cycle, engine` (`arm64` or `interpreter`). Optional pair `bootBefore, bootAfter` |
| `breakpoint` | `cpu, pc` |
| `watchpoint`, `accessFault` | `cpu, pc, access, addr, phase`. When a trigger record is present, also `instruction` and the access fields below |
| `predicateFault` | `cpu, pc` and the watch fields for a watch. A condition or format operand failed |
| `step`, `uncertain`, `exception`, `pendingSlot` | `cpu, pc, from, word, slot, after, linkRegister, linkBefore, linkAfter`. Exceptions add `cause, epc`. A pending slot adds `slotWord, successor` |

Step details describe the last instruction or branch pair under inspection.
`from` and `word` identify the instruction. `slot` is the executed delay
slot address or `"none"`. `after` equals `pc`. The link register index
defaults to 31 for a non-linking instruction. Its before and after values
use the full general register width.

### Access fields

Use `instruction` for the instruction PC of a watch stop. After a committed
access, the stopped PC can already be the successor. `access` is `read`
or `write`. The record describes the actual access with physical `addr`,
virtual `va`, byte count `size` and one of these phases.

- `beforeAccess` describes a prospective access. With no trigger record
  the stop omits `instruction`, `va` and `size`.
- `afterAccess` adds `word, nextPc, change, old, new, registerBytes?`.
  Boolean `change` identifies the watch policy. `old` and `new` give the
  transferred memory span as byte strings. `registerBytes` gives the
  participating general register bytes when available, 4 bytes on IOP
  and 8 or 16 on EE.
- `accessFault` adds `word, nextPc, change`. The server could not verify
  the transfer and omits committed byte evidence.

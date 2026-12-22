# PINE trials and evidence

Use a disposable debugger session to replay a checkpoint, change one input
at a time and collect evidence. See [PINE](../PINE.md) for authentication,
request numbers, timeouts and recovery. See [operations](PINE-operations.md)
for `info`, memory inspection and ordinary edits.

1. Read `info`. Check `caps` for each feature and get the checkpoint digest
   from `input`. Start at a pause owned by the controller.
2. Send `load` to start at frame zero. Use the returned `at` in the next
   control. Each `load`, `run`, `edit` and `undo` takes `i`, `op`, `n` and
   `at` plus the fields below. Always take the next stop token from the reply.
3. Send `run` and inspect the resulting stop. Download the manifest named
   by `ref` and its files with `stat` and `get`. Save them **before closing
   the session**. They can contain game data, memory and private console output.

The examples are independent. Substitute the current identifiers, digests,
addresses and expected bytes. Addresses and instruction words use eight
lowercase hex digits. Byte strings use two lowercase hex digits per byte
in memory order. Digests use 64 lowercase hex digits for SHA-256.
All trial ranges have the form `["ee.ram",address,byteCount]` in the
Emotion Engine (EE) main memory. Start and positive length must be multiples
of four. The whole range must fit in 32 MiB.

Jump to [run options](#run-to-a-frame-boundary-or-a-store),
[edits](#edit-and-undo), [downloads](#download-evidence),
[manifests](#manifest-fields), [memory and execution](#memory-and-execution-evidence),
[graphics packets](#graphics-packets), [shots](#shots),
[draw products](#draw-products) or [omissions and series](#omissions-and-series).

## Load a checkpoint

```json
{"i":3,"op":"load","n":2,"at":"1.1","input":"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef","image":[],"pad":[[0,1,"start"],[2,1,"-"]]}
```

| Required field | Meaning |
| --- | --- |
| `input` | SHA-256 of the checkpoint bytes registered at startup. A different digest gives `wrongImage`. |
| `image` | Array of 0–16 nonoverlapping code ranges, at most 16 MiB total. Use `[]` for observation alone. Both kinds of trial edit require a nonempty image. |
| `pad` | Array of 0–256 rows `[frame,padNumber,state]`, strictly increasing by frame then pad number. Frames are 0–1800 and pads are 1–8. |

All pads start neutral. Each row replaces the held state until the next
row for that pad. A state string contains `-` for no buttons or distinct
button names joined with `+`. The names are `up right down left triangle
circle cross square select start l1 l2 r1 r2 l3 r3`. A button may include
a decimal pressure from 0 to 255, default 255. Optionally append all four
decimal stick bytes in left X, left Y, right X, right Y order, each 0–255
and defaulting to 127. For example, `cross:96+right 255 127 127 127`.
Separate tokens with spaces, tabs or carriage returns. The state string
can use up to 1024 bytes. Comments and script commands are invalid.

The reply contains `at`, `serial`, `crc`, `image` and `ref`. Here `image`
is the SHA-256 of the loaded bytes concatenated in request order. This
digest stays the trial's identity across edits. `info` repeats it and the
load reference. Each load resets the frame counter, advances the epoch
and clears points and edits. During a trial use `run` to advance. Other
controls are limited to `load`, `edit`, `undo` and `close`. Inspection remains
available while stopped.

Each image range must map directly to the same physical address and match
the registered executable's original text. Alternatively, every word in
the range must match an instruction verified at a previous store stop
on the same input before execution with an active edit. Eligible words are the
store and, when reported, its preceding `prior` word. To discover a range,
load with `image: []`, watch in `"stop"` mode with `calls: true`, then reload
with the verified range. Overlapping ranges give `conflict`. A failed
reload or failed validation after restoring memory can return
`effect: "discarded"` and shut down the disposable machine.

## Run to a frame boundary or a store

```json
{"i":4,"op":"run","n":3,"at":"2.1","frames":60,"ms":15000,"snap":[0,60],"watch":[[["ee.ram","00123400",4]],"stop"],"calls":true}
```

Set `frames` to 1–600 vertical sync intervals and `ms` to 1–120000
milliseconds. The deadline includes queueing and publishing evidence.
Follow the session's pending-result and lease rules for long runs.
A loaded trial can reach frame 1800 in total. A standalone `run` is also
possible before `load`, with `input` reported as `"unknown"` in the manifest.
Remove any debugger points first or the run returns `conflict`.

The success reply contains `at`, cumulative `frame`, `ref` and `reason`.
The reason is `frames` at the limit or `store` after a matching store.
The latter adds `hit` and sometimes `prior` as described below. A stop can
occur before the first vertical sync. Even on success, check manifest
`complete` and the requested records. An early store may leave later
snapshots missing. A failure after execution started can return
`effect: "advanced"`, a fresh `at` and an optional `ref` for partial evidence.

Run options combine freely subject to their dependencies, the storage
budget and the special [omission and series](#omissions-and-series) rules.
Offsets are relative to this run. Frame boundaries include both ends.
Graphics fields count vertical sync packets from zero, including skipped
presents, so their last offset is `frames - 1`.

| Optional field | Constraint and effect |
| --- | --- |
| `snap` | Capability `scan`. Array of 1–4 strictly increasing boundaries from 0 through `frames`. Zero captures memory before execution. |
| `watch` | Capability `store32`. `[ranges,mode]` with 1–16 ranges totaling at most 65536 bytes. `"log"` records matching EE store word (SW) instructions. `"stop"` also pauses after the first matching store, even if the value stayed the same. |
| `reads`, `calls` | Booleans, default false. Both require `watch`. `reads` (capability `reads32`) adds matching load word (LW) instructions without stopping on reads. `calls` records observed calls, returns and breaks in the call chain. |
| `channels` | Capability `trace`. Nonempty array of distinct available names from `info.channels`, using 1–32 ASCII letters, digits or dots per name. Skip entries with `unavailable`. |
| `traceLimit` | Requires `channels`. Shared record limit 1–16384, default 16384. |
| `traceSites` | Requires `ee.r5900` or `ee.cop1` in `channels`. Array of 1–64 strictly increasing **JSON integers**, aligned to four bytes, below 33554432. Filters EE instruction issue by program counter and adds register details. |
| `packets` | `[firstField,count]` with positive count and end at or before `frames`. Captures graphics transfers and events. |
| `sources` | Only `true`. Requires `packets` starting at field 0. Tracks submitted vertex origins. |
| `vuMemory` | Boolean, default false. Requires `packets`. Adds vector unit 1 (VU1) data memory events. |
| `vuLaunch` | Requires `vuMemory: true`. `[first,count]`, counting launches from zero inside the packet window. Positive count, sum at most 250000. Only filters VU1 memory events. Excludes an execution already in progress when the window opened. |
| `shots` | Array of 1–16 strictly increasing field offsets in the run. Captures composited images. |
| `draw` | `[firstDraw,drawCount,firstField,fieldCount,names]`. See [draw products](#draw-products). |

Use the advertised capabilities for the active configuration. Watches
and trial edits need the EE interpreter or ARM64 recompiler with cache
simulation and the separate input/output processor (IOP) thread off.
Packet capture needs interpreted VU1 with its worker thread off.
Vertex sources also require draw buffering off. Graphics capture needs
an open Graphics Synthesizer (GS) with its back thread off. Shots require
a display renderer. Draw products additionally require an isolated runner
with GS dumping off. Tracing needs a development runner with the IOP
thread off.

## Edit and undo

For this example, assume a load with a nonempty image and a subsequent
store stop with `hit.id` 73, `hit.addr` equal to `00123400` and `hit.new`
equal to `01000000`. The edit changes the stored word from 1 to 2.

```json
{"i":7,"op":"edit","n":4,"at":"2.2","image":"abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789","event":73,"writes":[[["ee.ram","00123400",4],"01000000","02000000"]]}
```

Pass the **load reply's** `image`, a `writes` array and exactly one of
`event` or `code`. Each write is `[range,expectedBytes,replacementBytes]`.
Both strings must encode exactly the range length. Supply 1–16 disjoint
writes totaling at most 256 bytes. The server checks every expected value
before changing memory and verifies the result. A changed image can give
`wrongImage`, a byte or event mismatch gives `mismatch`, and an overlapping
or second outstanding edit gives `conflict`.

* **Data** (`edit32`). Immediately after a `store` stop, pass its positive
  `hit.id` as `event`. Supply one four-byte write to `hit.addr` with
  `hit.new` as the expected bytes. The address must lie outside the guarded
  image and executable text and differ from the store's program counter.
  Resuming consumes the stop. Dispatching code at the edited data word
  trips a guard.
* **Code** (`code: true`). Each write must fit wholly in one image range.
  Original and replacement instructions must use canonical encodings of
  ADDIU, DADDIU, SLTI, SLTIU, ANDI, ORI, XORI, LUI, MOVZ, MOVN, ADDU, SUBU,
  DADDU, DSUBU, AND, OR, XOR, NOR, SLT, SLTU or the 32-bit and 64-bit
  logical and arithmetic shifts, including NOP. As a special replacement,
  capability `code.stub` permits an eight-byte write containing JR RA and its
  NOP delay slot (`0800e00300000000`). Its preceding instruction must map
  directly and be neither a branch nor DI. The Goemon translation workaround
  must be off. At execution the return must target mapped RAM outside the pair.

The edit reply gives `at`, `ref` and `edit` equal to the request's `n`.
To restore bytes send `undo` with that `edit` number and the current `at`.
The reply gives `at` and `ref`. Undo checks the replacement bytes and
image again. Data edits expire for undo as soon as execution resumes.
Code edits can be undone after execution. Undo leaves elapsed execution
intact. Reload to repeat from the original state.

## Download evidence

```json
{"i":8,"op":"stat","ref":"00000000000000010000abcdef0123456789abcdef012345"}
```

```json
{"i":9,"op":"get","ref":"00000000000000010000abcdef0123456789abcdef012345","offset":"0","count":32768}
```

These queries take no `at` or `n`. Treat references as opaque. The accepted
alphabet is ASCII letters, digits, `_` and `-`, length 1–48. Unknown
references give `unavailable`. An expired reference can give `expired`.
Close, revocation or lease expiry purges evidence, even if a control
reply remains recoverable.

1. `stat` returns `kind`, decimal string `size` in bytes and `sha` over the
   exact file bytes. A control's `ref` names a JSON file of kind `manifest`.
2. `get` takes a canonical unsigned 64-bit decimal string `offset` and
   integer `count` from 1 through 32768. It echoes `offset` and gives
   `data` in standard padded Base64 plus boolean `eof`. Decode **each
   chunk separately**. Advance by decoded bytes until `eof` is true.
   At the exact file size, including zero, the result is empty with
   `eof: true`. A larger offset gives `invalid`.
3. Verify byte length and SHA-256 before parsing. Manifest `files` lists
   attachments as objects with `id`, `kind`, `size`, `sha`, `role` and
   integer `ordinal`. Use `id` as the next `ref` and identify files by the
   pair `(role,ordinal)`. Ordinal defaults to zero in the descriptions below.

Each session can hold 512 jobs and 1024 MiB combined, or 256 MiB on
Android. A job allows a 1 MiB manifest and up to 256 attachments of at
most 128 MiB each. A run reserves space before execution and returns
`quota` if it cannot fit. Add 32 MiB plus 256 bytes per snapshot, 32 MiB
each for watch events, shots and draw products, 64 MiB for packets and
248 bytes per allowed trace record. Publication releases unused space.

## Manifest fields

All manifests include `schema: 1`, `v: 1`, `op`, `kind` equal to the operation,
`n`, `request` without `i`, `instance`, `epoch`, `input`, `at`, `frame`,
`valid` (an array covering EE memory), `config`, `complete`, `reason` and
`files`. Parse JSON integers losslessly. Some register values need all
64 bits. Cycle counts, nanosecond timestamps and absolute graphics serials
are decimal strings unless otherwise specified.

| When | Additional fields |
| --- | --- |
| All | `config.ee` and `config.iop` are `interpreter` or `arm64`. Runner `runtime` records `binary`, `source`, `bios`, `fastmem`, `cache`, `vu0`, `vu1`, `mtvu`, `iopThread`, `gsSplit`, `renderer`, numeric `api`, string `cycleRate`, `cycleSkip` and `dynamicRate`. |
| Loaded trials | `image` is the base digest and `digest` is the guarded image digest after a change or at run start. Subsequent operations give `load` as the load manifest reference. Includes `padPlan`, `padReceipt` and `elfSha256` when available. |
| Load, edit, undo | `reason` is `done`. Includes `serial`, `crc`, `executable`, `entry`, `overlays` set to `unknown` and `text` as a range or `[]`. |
| Edit, undo | `before` and `after` are image digests. `writes` follows the direction of the actual change. `verified` is true and `disposition` is `applied` or `restored`. An event edit links the producing `run` by reference. |
| Run | `start` is the initial stop token. `first` is the starting frame, `frames` the requested count and `frame` the actual stop. Half-open `bounds` includes the partial field on an early stop. `startNs` and `endNs` use a monotonic clock. `edit`, when present, is a manifest reference. |
| Run options | `coverage` lists enabled observations. `snap` defaults to `[]`, `reads` and `calls` to false. `watch`, `packets`, `vuMemory` and `vuLaunch` describe the selected windows when applicable. The full plan remains in `request`. |

`padPlan` repeats the load's pad rows. Check `padReceipt.supported` before
using the cumulative receipt. With support, it reports `frame`, `loadSeq`,
`controlled` (pad 1 is bit 0), `interrupted`, `overflow`, `latches`, `polls`
and `droppedPolls`. Each latch has `frame`, `seq`, `pad`, `cycle`, `state`,
`active`, a `polls` count and, if polled, `firstPollFrame` and
`firstPollCycle`. Up to 8192 poll rows contain
`[zeroBasedLatchIndex,frame,cycle,replyHex]`. These are controller command
0x42 replies starting at the mode byte, up to 20 bytes each. The latch's
count advances at the fourth reply byte. A short reply can appear in the
poll rows without advancing that count. A held state alone cannot establish
that the game polled it.

## Memory and execution evidence

Each captured boundary produces a `snapshot` file of kind `ram` containing
32 MiB in physical address order and a `validity` file of kind `mapping`.
Both use the requested boundary as ordinal. The mapping is a JSON object
with `range`, `backing` set to `ee-main`, `offset` zero and `generation`
equal to the epoch.

### Watch events

The `events` file of kind `events` contains one JSON object per line.
Each has a one-based `id`, `source` set to `ee`, `seq` equal to `id`,
`parents` referencing earlier rows, `thread` (`T<number>.<generation>` or
`unknown`), `cycle` and `kind`. Accesses cover completed, aligned SW
and optionally LW instructions mapped to main memory, including aliases.
Other store widths and direct memory transfers fall outside this watch.

| Kind | Additional fields |
| --- | --- |
| `store` | `hit` with `id`, `pc`, `word`, `addr`, `old`, `new` and `call`. The successful store stop repeats this object in the reply. |
| `load` | `pc`, `word`, `addr`, `value`, `occurrence` zero and `call`. |
| Both accesses | `va` is the virtual address, `addr` the physical one. `after` is the successor program counter. Also includes `generation`, `mask` set to `ffffffff`, `stack` of call row IDs, `continuous` indicating a nonempty stack, `slot` and `branch` (branch address or `none`). |
| `call`, `return` | `pc`, `word`, `target`, `link` and `sp`. Calls cover observed JAL and linking JALR instructions. The chain can extend 32 calls deep. |
| `gap` | `reason` for losing the observed chain, for example a thread change or unmatched jump. |

**Use `hit.id` for an edit.** It counts observed stores from one before
range filtering, independently of the row ID. `old`, `new` and `value` are
four bytes in memory order. `call` is the caller instruction address or
`unknown`. With `calls`, an access can carry `context` containing `sp`,
`status`, `cause`, `epc`, `stack` (base address), `size`, `reason` and optional
`scheduled` and `invalid` thread numbers. An immediately preceding verified
ADDIU can appear as `prior` on the store row and stop reply.

Manifest `counts` includes `seen`, `filtered`, `retained`, `lost`, `overflow`,
`firstGap` (zero when absent), `unjoined` and `ambiguous`. Capacity loss
also produces a top-level `firstGap` object with `source`, `seq` and
`reason`. The limits are 250000 records and 32 MiB of complete lines.
Check for explicit call-chain gaps even when no records were lost.

### Evidence after editing

With `cleanPage`, the server guards the page after a trial store stop.
Make the event edit while stopped, then include its address in the very
next run's `watch` and set `reads: true`. A broken guard can reject the
edit as `unsafe`. Omitting the monitored read plan drops the guard.
The optional manifest `page` describes the interval through the first LW
of the word. Check `observed`, `clean` and `gap` before inferring that
the load saw the edit without an intervening write to that word. The
guard can allow known disjoint stores on the page. An unclassified write
anywhere on the page can break the proof.

* `producer` is the store occurrence. Other fields are `edited`, `addr`,
  `value` in memory order, `pageSize`, `method` (`interpreter`,
  `arm64.fastmem` or `arm64.softmem`) and `aliases` for fast memory.
* An observation includes `pc`, `loaded` in memory order and `cycle`.
  A gap includes `reason` and optionally `faultOffset`.

After a code edit or its undo, `codeRef` identifies the change and
`execution` contains one row per affected instruction, in write order.
Each row gives `addr`, `expected`, `dispatched`, `completed` and completed
`visits`. Dispatched rows include `pc`, `word`, `cycle`, `compiled`,
`translation` (zero for the interpreter), `slot` and for JR RA,
`returnAddress`. A completed row adds `successor`. The details describe
the first execution. A run can finish with unvisited code. Require
`executedAll` and an empty `codeGap` to establish that every word completed
as expected.

### Trace records

Manifest `trace` has one object per selected channel with `index`, `name`,
`coverage`, `seen`, `dropped`, `truncated` and `redacted`. Any dropped,
truncated or redacted output makes the run incomplete. The `trace` file
of kind `events` is binary. Each 248-byte record has little-endian integers.

| Byte offset | Type | Meaning |
| --- | --- | --- |
| 0 | u32 | Sequence starting at 1 across all selected channels |
| 4 | u32 | Channel `index` in the catalog |
| 8 | u32 | Bit 0 indicates the CPU thread, bit 1 valid context, bit 2 IOP context |
| 12 | u32 | Program counter when context is valid |
| 16 | u64 | Cycle in that CPU's clock domain when context is valid |
| 24 | 224 bytes | Diagnostic text up to the first zero byte |

Read each channel's `coverage` before interpreting text. Instruction
channels report issue, which can precede an exception. A `traceSites`
filter leaves other channels unchanged. The `ee.consoleBytes` and
`iop.consoleBytes` channels can include sensitive guest bytes.

## Graphics packets

```json
{"i":10,"op":"run","n":5,"at":"2.3","frames":2,"ms":10000,"packets":[0,2],"sources":true,"vuMemory":true,"vuLaunch":[0,1],"shots":[1]}
```

The `stream` file of kind `stream` concatenates consumed graphics transfers
in byte order. The `packet` file of kind `events` has one JSON object per
line. Limits are 32 MiB each and 250000 events. Manifest `graphics` gives
`fields`, `seen`, `retained`, `lost`, `unjoined` bytes, `ambiguous` draws,
`firstGap`, `overflow` and `complete`. A complete window may still have
unjoined bytes or ambiguous draws.

Each row has a one-based `id` in this file, `source` (`ee`, `vu1` or
`gs`), one-based `seq` within that source, zero-based `field` within the
packet window, `parents` referencing earlier packet rows and `kind`.
An EE row may also include `accessThrough`, the length of the watch event
prefix already retained. Check the final watch counts for loss before
relying on it. Offsets and sizes are byte counts. Paths 1–3 are the
graphics interface paths, 4 is its FIFO and 0 means unknown.

| Kind | Fields and interpretation |
| --- | --- |
| `chain` | `path`, `addr`, `type`, `control`, `reference`. |
| `copy` | `path`, `pos`, `size`, `backing` (`ee.ram`, `ee.spr`, `vu1` or `unknown`), `addr` within that backing and `chain` (event ID or zero). A DIRECT copy adds `cmd`, `part`. |
| `move` | `fromPath`, `from`, `path`, `pos`, `size`, `delta` into the parent. |
| `upload` | `micro`, `backing`, `addr`, `size`, `dest`, `part`, `cmd`, `chain`. An EE memory upload with site tracing can add `issueThrough` (trace prefix length) and `sourceSha` over the uploaded bytes. |
| `launch`, `micro` | A launch gives `pc` and `sha` over all 16 KiB of VU1 program memory. Apply its child `micro` rows by `offset` with 512 hex-encoded `bytes` each. The first launch supplies every chunk, later launches only changed chunks. |
| `vuLoad`, `vuStore` | `pc`, `word`, aligned `addr`, four-hex-digit `mask`, `value` as 16 bytes. Bit 0 selects the lowest address. Unselected bytes are zero-filled. |
| `kick` | `pc`, `addr`. A parent can link to the observed launch. |
| `span` | `packet`, `offset` in stream, `path`, `pos`, `size`, `delta` into parent and `joined`. Follow parents through moves to a copy only when the source is known. |
| `tag` | `offset` in stream and 16-byte `raw` hex. Up to four parent spans can supply a tag. |
| `vertices` | `xyz` holds up to 64 `[streamOffset,x,y]` coordinate writes, including suppressed and repeated coordinates. |
| `draw` | `draw` serial, `prim`, 16-digit hex `scissor` and `xyoffset`, index `count`, stream `end` and `ancestry`. |
| `indices` | Child of a draw. `first` is the starting index position. `vertices` holds up to 48 `[slot,x,y,z]` rows. Only `ancestry: "submitted"` adds a fifth element, the verified stream offset. Treat `"candidates"` as ambiguous. |
| `field`, `gap` | Stream `offset` at field end or at a discontinuity. A gap adds `reason`. |

## Shots

`shotOrigin` gives the initial `[draw,transfer]` serials. Each `shots`
entry carries `offset`, `field` (parity), `draw`, `transfer`, `renderer`,
`api`, `status`, `width`, `height` and `src` as a source rectangle
`[left,top,right,bottom]` with exclusive right and bottom edges. Display
registers `pmode`, `smode2` and both entries of `dispfb` and `display` use
16-digit hex. Composition details are `interlaced`, `newPicture`,
`registersChanged`, `deferred`, `interlaceMode` and `interlaceField`.

An `ok` shot has a `shot` file of kind `image` with ordinal equal to the
field offset. It contains tightly packed RGBA8 pixels, four bytes per
pixel with no header. Other statuses include `missing`, `skipped`, `empty`,
`failed` and `quota`. Missing pixels make the run incomplete.

## Draw products

```json
{"i":11,"op":"run","n":6,"at":"2.4","frames":2,"ms":10000,"draw":[0,3,0,2,["state","drawStats","frameStats"]]}
```

In `[firstDraw,drawCount,firstField,fieldCount,names]`, use zero-based
offsets from the start of the run. The draw counter continues across
fields. The exclusive draw end must be at most 2³². The field count must
be positive and fit inside the run. Select distinct names from the table.
Include at least one. Each per-draw name requires a positive draw count
and allocates `drawCount` products. Each per-field name allocates
`fieldCount`. The total must be at most 32. The field window also filters
draws, so a requested draw outside that window gives `outsideFrame`.

| Names | Scope | Output |
| --- | --- | --- |
| `state` | Draw | JSON integers `prim`, `frame`, `zbuf`, `tex0`, `test`, `alpha`, `scissor`, `xyoffset`, `clamp`. Here `frame` is a GS register. |
| `drawStats` | Draw | JSON `indices`, `drawCalls`, `readbacks`, `barriers`, `gpuWaits`. |
| `hwConfig` | Draw | Hardware JSON `vertices`, `indices`, `topology`, `x0`, `y0`, `x1`, `y1`, `destinationAlpha`. |
| `target`, `texture`, `depth`, `alpha` | Draw | Color target, sampled texture, depth or alpha pixels. |
| `transfer` | Draw | Destination of the latest applicable EE upload immediately before the draw. |
| `frame` | Field | Composited texture. |
| `frameStats` | Field | JSON `draws`, `transfers`, `primitives`, `gpuWaits`. |

Manifest `draw` gives `origin` as `[draw,frame,transfer]`, `renderer`,
`effects`, `complete` and `products`. Graphics counters can survive loads.
The first draw has serial `origin[0] + 1` after decimal conversion.
Readback can flush deferred work or wait for rendering.

Each product gives `name`, `format`, `status`, `draw`, `frame`, `transfer`,
`offset`, `width`, `height` and `psm` (pixel storage mode or 4294967295
when unspecified). Look up role `product` by the **zero-based product
array index**, even if earlier products failed. A successful product has
`status: "ok"` and kind `json` for format `json` or kind `image` for packed
pixels. Formats are `r8` (one byte), `rgba8` (four bytes) or `u32le` (one
little-endian word per raw sample, preserving palette indices and depth).
An unavailable product may have format `none` and no file. Check `status`
for causes such as `noSurface`, `notTextured`, `software`, `noTransfer`,
`readFailed`, `unsupported`, `quota`, `missing` or `unavailable`.

## Omissions and series

Use these modes at frame zero after a load with no active edit. They
require the software renderer with zero extra rasterizer threads.
Include only the required run fields, `packets`, `sources: true`, `shots`,
`draw` and the mode fields below. Write `F` for `frames`. **After starting
an omission, reload before another execution or edit**, including after
an incomplete result.

| Mode fields | Required selection |
| --- | --- |
| `omitDraw: true` | F is 1–2. Use `packets: [0,F]`, `shots: [F-1]`, `draw: [D,1,0,1,["state"]]`. |
| `omitGroup: true` alone | F is 2–4. Use `packets: [0,F]`, shots of every field and `draw: [D,C,0,1,["state"]]` with C at least 2. |
| `series: []` | Observe a group and later candidates without omitting. Use the series selection below. |
| `series` plus `omitGroup: true` | Use the same series selection with an explicit schedule. |

For a series use `packets: [0,P]` with P from 1 through 4 and
`draw: [D,C,S,1,["state"]]` with C at least 2, S below P and F at least
S + 2. Include shots of every field if F is at most 16. Otherwise include
at least the first P fields. All normal product and shot limits apply.

To schedule omissions, split F unsigned integers in field order into
arrays of 128, shortening only the last block as needed. Use zero to
skip a field. Entries before S must be zero. At S use D + 1. Each
nonzero entry is the **one-based** first draw relative to the run.
Each group contains C consecutive draws. Groups must increase without
overlap and the last member must fit in an unsigned 32-bit integer.

```json
{"i":13,"op":"run","n":8,"at":"3.1","frames":5,"ms":10000,"packets":[0,2],"sources":true,"shots":[0,1,2,3,4],"draw":[8,4,1,1,["state"]],"series":[[0,9,0,0,0]],"omitGroup":true}
```

The example requests omission of relative draw serials 9–12 in field 1.
To collect a baseline, remove `omitGroup` and use `series: []`. A candidate
matches a member's primitive, index count and TEX0 bits 20–33. Candidates
must have at most 192 indices. A match alone never schedules an omission.
Scheduled groups must match in order and the initial group must submit
every member.

Manifest `draw.omitted` gives the absolute serial or `none` for one draw.
`draw.omittedSet` lists absolute serials for the initial group, or an
empty array if unconfirmed. For a series, read role `series` of kind
`events`, one JSON array per line. Field numbers start at zero here.

* `["draw",field,serial,prim,count,tex0,xyoffset,scissor,positions]`
  records a candidate with a relative one-based numeric serial, 16-digit
  hex registers and indexed positions packed as X in the low 16 bits and
  Y in the high 16 bits.
* `["omit",field,serial]` records an omission. `["cull",field,serial]`
  identifies a member that produced no rasterizer work.
* `["field",field,draws,transfers,bytes,sha]` closes the field. Counts
  are relative to the run origin. The byte count and SHA-256 over ordered
  transfer and indexed draw data cover that field alone.

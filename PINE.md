# PINE wire protocol

ARMSX2 accepts existing PINE requests and versioned debugger requests on the
same byte stream. A client can send an ordinary command as its first frame.
There is no upgrade handshake, second port or unsolicited event stream.

- [Ordinary commands (00–1d)](#ordinary-commands)
- [Debugger frames (1e)](#debugger-frames)
- [Opening a session](#opening-a-session) and [recovering a control reply](#recovering-a-control-reply)
- [Inspection, memory edits, breakpoints and stepping](docs/PINE-operations.md)
- [Checkpoint trials, tracing, graphics and evidence downloads](docs/PINE-trials.md)

## Connecting

Enable the listener in the emulator settings. The default slot is 28011.

```ini
[EmuCore]
EnablePINE = true
PINESlot = 28011
```

| Host | Stream endpoint |
| --- | --- |
| Windows, Android | TCP `127.0.0.1`, port equal to the slot (1–65535) |
| macOS | Unix socket `$TMPDIR/pcsx2.sock` |
| Other Unix | Unix socket `$XDG_RUNTIME_DIR/pcsx2.sock` |

The Unix fallback directory is `/tmp` when the variable is unset. For a
nondefault slot append a dot and its decimal value, e.g. `pcsx2.sock.28012`.
The socket mode is `0600`. On Android, `adb -s DEVICE forward tcp:28012 tcp:28011`
makes the default device slot available on the workstation at `127.0.0.1:28012`.

**Use only on trusted machines.** Ordinary commands allow unauthenticated
memory writes, settings changes and file operations. Debugger credentials
protect only opcode `1e`. The stream carries data and credentials in clear
text. Verify the endpoint before connecting and use a private tunnel for
remote access. Paths sent in commands refer to the emulator host.

Ordinary PINE is always built. For debugging, configure CMake with
`-DENABLE_PINE_DEBUGGER=ON` or Android Gradle with `-Parmsx2.pineDebugger=true`.
The CMake default is on for single-configuration Debug and Devel builds and
off otherwise. This option is independent of `ENABLE_QT_DEBUGGER`. Setting it
to `OFF` compiles out the debugger and its probes.

## Framing

Each direction begins every frame with a little-endian unsigned 32-bit
**total byte count including the four length bytes**. Read exactly four bytes
and then exactly `length - 4` more. One socket read can split a frame or
contain several. The server processes one request at a time per socket and
sends one reply in order. There is no padding.

| Direction | Bytes following the length | Maximum total |
| --- | --- | --- |
| Request | One or more command bytes with their arguments | 650000 |
| Reply | One status byte and the results | 450000 |

The server disconnects for a request length below 4 or above 650000.
An empty payload, a bad opcode, truncated arguments or an unavailable command
can produce the entire failure reply `05 00 00 00 ff`. A successful envelope
has status `00`. Check the payload for operation errors even after `00`.

Six ordinary connections share the listener. Send the first byte within five
seconds of connecting and later frames within five minutes of the last
reply. Once a frame starts, finish it within five seconds. The server allows
two seconds to write a reply. When a debugger grant is possible there are
two additional reserved connections. They accept only debugger frames,
require a complete initial authentication frame within one second and
allow 30 seconds of subsequent idle time. Excess connections can be closed.

## Ordinary commands

Each command is a one-byte opcode (hex below) followed by exactly its
arguments. A batch concatenates commands without a count. Success
concatenates results in the same order, with no per-command headers.
`–` means zero bytes. All unsigned integers `u8`, `u16`, `u32` and `u64`
are little-endian, with widths in bits.

* `S` in a request is a `u32` byte count followed by that many string bytes.
  Send UTF-8 without a terminator. An empty string takes four bytes.
* `S` in a reply is a `u32` byte count **including** the trailing zero,
  followed by the bytes and that zero. An empty string takes five bytes.
* `J` is a reply `S` containing JSON. Properties listed below describe
  normal replies. Check for `ok:false` and diagnostic fields on failure.

| Hex | Operation | Arguments in order | Result |
| --- | --- | --- | --- |
| `00`, `01`, `02`, `03` | Read memory | `u32 address` | One of `u8`, `u16`, `u32`, `u64` respectively |
| `04`, `05`, `06`, `07` | Write memory | `u32 address` then the corresponding `u8`, `u16`, `u32` or `u64` value | – |
| `08` | Emulator version | – | `S` build identification |
| `09` | Save state | `u8 slot` | – |
| `0a` | Load state | `u8 slot` | – |
| `0b` | Game title | – | `S` |
| `0c` | Disc ID | – | `S` serial |
| `0d` | UUID | – | `S` disc CRC, eight lowercase hex digits |
| `0e` | Game version | – | `S` disc version |
| `0f` | Machine status | – | `u32` running 0, paused 1, other 2 |
| `10` | Statistics | – | `J` performance counters and cached graphics information |
| `11` | Get setting | `S section, S key` | `S` stored value, empty if absent |
| `12` | Set base setting and apply | `S section, S key, S value` | `J` with `restart_required` |
| `13` | Advance one frame | – | – |
| `14` | Graphics dump | `u32 frames, S path` | `J` with `queued, stopped, frames, path, reason` |
| `15` | Get effective setting | `S section, S key` | `J` with `section, key, persisted, effective, known, differs` |
| `16` | UI screenshot | `S path, u32 settle_frames` | `J` with `ok, path, width, height` |
| `17` | Open UI page | `S page` | `J` with `ok, page` |
| `18` | Wait for presentations | `u32 frames, u32 timeout_ms` | `J` with `ok, timed_out, present_count` |
| `19` | Set pad | `S command` | `J` with `ok` |
| `1a` | Play pad script | `u8 action, u8 source, S data` | `J` with `ok` |
| `1b` | Record pads | `u8 action, u8 mask, S path` | `J` with `ok` |
| `1c` | Pad status | – | `J` with script and recording status |
| `1d` | Thread placement | `S command` | `J` command result |

For example, sending `06 00 00 00 0f 0f` to a paused machine returns
`0d 00 00 00 00 01 00 00 00 01 00 00 00`. A single 32-bit read at address
`00100000` is `09 00 00 00 02 00 00 10 00`. If the word is `24021234`
the reply is `09 00 00 00 00 34 12 02 24`.

Memory operations use the Emotion Engine's virtual addresses. An individual
failed access reads as zero or silently drops the write. Save is asynchronous
and a load error may be reported through the emulator UI. A graphics dump
with zero frames stops recording. An empty path requests automatic naming.
A queued dump completes on later vertical syncs. UI screenshots accept at
most 3600 settling frames. Open a page by name, e.g. `settings`. An unknown
name returns a list in `pages`. UI wait requires headless presentation and
uses 30000 ms when the timeout is zero. UI commands depend on host support.

Pad numbers are 1–8. Send e.g. `1 cross:96+right 127 127 127 127` or
`1 release`. Use `-` for no buttons. Optional stick bytes are left X, left Y,
right X, right Y. Script lines prefix the command with a nondecreasing
vertical sync number starting at zero. `N end` ends playback at frame N.
Action 0 stops, 1 starts on the next vertical sync and 2 arms for state
load. Include all fields even for stop. Script source 0 is inline text,
1 is a path. Recording mask bit 0 selects pad 1 and zero selects all
configured DualShock 2 pads. See [PadScript.h](pcsx2/SIO/Pad/PadScript.h)
and the [command-line client](tools/gsctl.py) for examples.

Thread placement accepts space-separated text such as `window`, `trace on`,
`trace off`, `mask ee f0`, `helpers 0f`, `wait all sleep`, `controller hold`
or `controller run`. Masks are hexadecimal. Thread names are `ee`, `gs`,
`gsback`, `vu1` and `iop`. The wait policy is `spin` or `sleep`. Use `clear`
to remove overrides. See [ThreadObserver.cpp](pcsx2/Placement/ThreadObserver.cpp)
for wait groups and the window report.

### Batch limits and exclusivity

The decoder checks all commands and argument lengths before execution.
There are at most 130000 commands. Allow five bytes for the reply header
and status, exact widths for scalars, the actual version and UUID string
sizes, and at least five bytes per other string. In a multi-command batch
that can mutate state, reserve another `8192 + 6 × argument_bytes` for each
variable string result (32768 instead of 8192 for statistics). Argument
bytes include length fields and exclude the opcode. Mutation here means
`04–07`, `09–0a`, `12–14`, `16–17`, `19–1b` or `1d`.

Execution is ordered but a batch has no rollback. UI waits can split a batch
across CPU jobs. A runtime failure, disconnect or machine change can leave
earlier commands in effect. Keep writes separate from large replies.

Version-only batches can run independently. Other batches are excluded
while a debugger owns the machine, another ordinary batch is active or
hardcore mode forbids access. A valid staged descriptor, a pending executable
entry stop or a disposable machine also blocks ordinary mutations. Complete
pending saves before opening a debugging session.

## Debugger frames

`1e` always occupies an entire request. After the four-byte total length,
send `1e 01` and one UTF-8 JSON object. A successful envelope contains
`00 01` and one UTF-8 JSON reply. The second byte is protocol version 1.
There is **no string length or trailing zero**. In both directions the total
is `6 + JSON byte count`, with 1–65536 JSON bytes. A debugger compiled out,
unknown version, invalid envelope or unparseable request can return the
ordinary five-byte `ff` failure. A valid debugger error uses `00 01` with
`"ok":false`.

A request needs a positive `i` and a nonempty, case-sensitive string `op`.
Use only the members defined for the operation. Omit optional fields when
unused. The following restrictions apply to **requests**.

- Values are unsigned decimal 32-bit integers, booleans, strings, arrays
  and objects. Signs (including `-0`), fractions, exponents and null are invalid.
- Each string or key has at most 1024 decoded UTF-8 bytes and no NUL.
  Duplicate keys are invalid. Each array or object has at most 256 entries.
- The maximum nesting depth is 12 containers including the root. Numbered
  controls allow 10 containers and 16384 JSON bytes including `i`.
- Addresses and words use eight lowercase hexadecimal digits, most
  significant first. Byte strings use two lowercase digits per byte in
  memory order. A stored word `12345678` reads as `78563412`. SHA-256
  digests use 64 lowercase digits. Cycle counts use decimal strings.

For example, the 19 bytes of `{"i":1,"op":"ping"}` follow
`19 00 00 00 1e 01`. On an ordinary connection to an enabled debugger
before authentication, expect a reply like this one.

```json
{"i":1,"ok":false,"error":"denied","effect":"none"}
```

A minimal Python 3 exchange on a connected stream socket `sock` follows.
Use a timeout and discard the socket if the exchange fails partway through.

```python
import json
import struct

def receive(sock, count):
    data = bytearray()
    while len(data) < count:
        chunk = sock.recv(count - len(data))
        if not chunk:
            raise EOFError("PINE disconnected")
        data.extend(chunk)
    return data

def debug(sock, request):
    body = json.dumps(request, separators=(",", ":"), allow_nan=False).encode()
    if len(body) > (16384 if "n" in request else 65536):
        raise ValueError("request too large")
    sock.sendall(struct.pack("<IBB", len(body) + 6, 0x1e, 1) + body)
    size, = struct.unpack("<I", receive(sock, 4))
    if not 5 <= size <= 65542:
        raise ValueError("invalid reply length")
    data = receive(sock, size - 4)
    if data == b"\xff":
        raise ValueError("PINE rejected frame")
    if data[:2] != b"\x00\x01":
        raise ValueError("unexpected reply header")
    reply = json.loads(data[2:].decode("utf-8"))
    if reply["i"] != request["i"]:
        raise ValueError("reply out of sequence")
    return reply
```

## Opening a session

1. Start a running or paused machine. Disable achievements hardcore mode
   and finish frame advance, graphics dumps, input recording and pad
   scripts. A local debugger, pending save or competing job can give `busy`.
2. Generate a fresh random `instance` (16 bytes) and secret `key` (32 bytes).
   Encode both as lowercase hex. Stage `pine-debug.json` with those two
   string members in the emulator's settings directory (normally `inis`
   under its data root). Android uses the app-private `files/pine` directory.
   Windows supports ordinary PINE but currently cannot grant debugger access.
3. Connect and send `hello`. Keep the credentials private and available
   for reconnection. The first successful grant removes the descriptor.
   One controller can authenticate at most two sockets with the same pair.
   Each socket starts its own `i` sequence.

The descriptor may also contain `disposable` (boolean, default false) and
`endpoint` (informational string). No other fields are allowed. Both the
directory and the regular file must belong to the emulator's effective user.
The directory must deny group and other writes. The file must be 1–2048
bytes with mode `0600` and one hard link. The final directory and file
cannot be symbolic links. The host can stage the file before connecting
as in this Python example. `directory` is the trusted directory path.

```python
import os
import secrets

credentials = dict(instance=secrets.token_hex(16), key=secrets.token_hex(32))
path = os.path.join(directory, "pine-debug.json")
with os.fdopen(os.open(path, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600), "w") as f:
    json.dump(dict(credentials, disposable=False), f)
```

On a fresh socket send `debug(sock, dict(i=1, op="hello", **credentials))`.
Only `i, op, instance, key` go on the wire. A successful greeting includes
`i, ok:true, v:1, role:"control", instance, next, mode, state, caps`. A live
machine also reports `iopThread` (`off`, `lockstep` or `threaded`). Read `caps`
as a set of strings. Check the individual feature, including CPU-specific
support such as `ee.traps` and `iop.traps`. Ignore unrecognized reply fields
and capabilities.

| Mode | Access |
| --- | --- |
| `live` | Inspect, pause, resume and close |
| `debugger` | Disposable machine with additional controls, trials and evidence according to `caps` |
| `recovery` | Expired grant, `state:"closed"` and `caps:["result"]` |

For `debugger` set `disposable:true` in the **file** and use an isolated
machine. Disable all memory cards, DEV9 Ethernet and hard disk, host file
access, periodic autosave and save on shutdown. Arcade mode is excluded.
The emulator rechecks isolation during the session. A dirty disposable
machine can shut down when control ends.

For a headless disposable target, build with `-DENABLE_EERUNNER=ON` and
the debugger enabled. With a configured BIOS, run
`pcsx2-eerunner --serve --iso <disc-or-ELF> --renderer null`. The runner
stops at executable entry or, with `--savestate <file>`, at the supplied
checkpoint. It owns that initial pause for the controller. Use the
capabilities of the chosen renderer when requesting graphics evidence.

## Machine state and numbering

A successful greeting or `info` reports `state:"running"` or
`state:"stopped"`. A stopped machine includes `at` and
[stop details](docs/PINE-operations.md#stop-details). A greeting during a
running job can report `running`. Use `info` when the job finishes.
Treat `at` as an opaque token tied to this instance. It consists of two
decimal unsigned 32-bit counters separated by a dot, without leading zeroes.
Use the most recent returned token after a stop, edit or reload. If a
request gets `stale`, refresh with `info` and reconsider the operation.

| Number | Scope | Rule |
| --- | --- | --- |
| `i` | One socket, all debugger requests | Start at 1 and increment by one per accepted envelope, including operation failures. An incorrect `i` gets `sequence` without advancing it. Reconnect before wrap. |
| `n` | Controller, shared by both sockets | Only for controls. Start with `hello.next` (1 on a new grant). Admission spends the number even if execution fails. Use the returned `next` when present. |

Every JSON reply echoes `i` and includes boolean `ok`. Numbered replies
can include `n` and the next expected `next` while authenticated. A rejection
before admission leaves `next` unchanged. Serialize controls across both
sockets. Only one machine job runs at a time. A competing job can get `busy`.

| Request | Additional fields beyond `i, op` | Behavior |
| --- | --- | --- |
| `ping` | none | Refresh the lease, returns `leaseMs:30000` |
| `info` | none | Read current machine, capabilities and identity |
| `pause` | `n` | Stop a running machine and return its state and token. Already stopped gives `busy` |
| `resume` | `n, at` | Release a controller-owned pause. A pause owned elsewhere can leave the machine stopped. Check the returned state |
| `close` | `n` | Clean up and revoke the grant. Success reports `state:"closed"` |
| `result`, `cancel` | `target, request` | Look up or request cancellation of a numbered control |

The other numbered controls are `write`, `setRegister`, `setPC`, `undo`,
`breakpoint`, `watchpoint`, `armProfile`, `step`, `runTo`, `load`, `edit` and
`run`. All require debugger mode and `at`. Inspection queries, `pointLog`,
`stat` and `get` omit `n`. See [operations](docs/PINE-operations.md) and
[trials](docs/PINE-trials.md) for schemas, limits and additional state guards.

## Recovering a control reply

Save each control body before sending it. If a response is lost, reconnect
with the same credentials or use the second authenticated socket. Look up
the original `n` with `target`. The nested `request` is the full original
control including `n`, **omitting only `i`**. For example, after a lost
`{"i":2,"op":"pause","n":1}` reply on one socket, follow `hello` on a fresh
socket with this query.

```json
{"i":2,"op":"result","target":1,"request":{"op":"pause","n":1}}
```

| `status` | Meaning |
| --- | --- |
| `unknown` | No admission recorded for this number. Recheck the session and retry the identical control with the same `n` if still appropriate |
| `pending` | Admitted, no final reply yet. Poll `result` |
| `done` | `reply` contains the recorded result including `n`, without socket `i` or `next`. Check its own `ok` |

Resending the same control under a new `i` and the same `n` returns the
recorded result or `pending`. A different body for a used number gives
`conflict`. Skipping a number gives `sequence`. Never assign a new `n` to a
control just because its reply was lost. `cancel` uses the same lookup
fields and returns `unknown`, `requested` or `tooLate`. Follow `requested`
with `result` to determine the actual outcome.

An error has `ok:false`, an `error` code and normally an `effect`. Use
`none` for no effect, `advanced` for execution that moved the machine,
`discarded` for a lost machine and `unknown` for an unresolved effect.
A control still executing after about five seconds can return the error
`pending` with `effect:"unknown"`. Reconcile it with `result`. A query
timeout has no control receipt. Other errors include `invalid` (schema),
`unsupported` (feature), `denied` (access), `expired`, `cancelled`, `timeout`,
`quota` and operation-specific guard or machine errors.

The controller journal holds up to 512 controls and 16 MiB of serialized
requests and replies, reserving 65000 bytes for the next reply at admission.
One additional `close` is allowed at quota and cannot be cancelled.

The lease lasts 30 seconds. Send `ping` well before it expires, using the
second socket during long jobs. Ordinary authenticated requests renew the
lease while idle. Losing the last authenticated socket shortens the
remaining lease to at most five seconds. On expiry, the server purges
artifacts, unwinds work, removes session points and releases its clean
pause. For up to 60 seconds after expiry, the original credentials can
recover receipts via `result`. Successful `close` revokes access immediately,
including recovery. A policy change or emulator shutdown can also revoke
access. Download evidence before ending the session.

## Implementation and tests

The [frame decoder](pcsx2/PineWire.h), [listener](pcsx2/PINE.cpp) and
[session manager](pcsx2/DebugTools/PineSession.cpp) define the byte layout,
dispatch and receipt rules. The [core tests](tests/ctest/core) include
wire truncation, session ownership, replay and stop guard cases.

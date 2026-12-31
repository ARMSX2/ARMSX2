# VU1 in a web view

On systems where only the web engine may generate code, VU1 can run in a hidden web view (`pcsx2/VuWeb.h`). The page there
loads `bin/resources/vu1web/engine.wasm`, a translator from VU1 programs to WebAssembly. This folder is its source.

| File | What it does |
| --- | --- |
| `serve.cpp` | Takes the messages of the VU thread apart and answers them (`pcsx2/VuWebLink.h`) |
| `runtime.cpp` | Keeps the translated programs and runs them |
| `graph.cpp` | Finds the blocks of a program and the order they go in |
| `wasmgen.cpp` | Writes the WebAssembly of a program |
| `model.cpp` | The exact VU math, for what the generated code can't settle |
| `unpack.cpp` | VIF unpacks |
| `fmac_simd.h` | The steps of an FMAC in WebAssembly SIMD |
| `common/` | Small stand-ins for the headers of the same name in the main `common/` folder |

`-Itools/vu1web` comes first on the command line, so the shared files find the stand-ins. `pxAssert` does nothing there.

## When it runs

The VU thread uses the page while Fast VU1 Math is on and the XGKICK gamefix is off. The iOS app starts it only without
JIT and with the VU1 recompiler off.

What the page doesn't answer, the VU thread runs itself. It waits 5 seconds for an answer. After a failure the page is
loaded again, up to five times, but only once when it stopped answering. After that the web view stays off until the game
is started again or Fast VU1 Math is turned off and on.

## Building

`engine.wasm` is in the repository because the normal builds don't have a WebAssembly compiler. Build it with
[wasi-sdk 29](https://github.com/WebAssembly/wasi-sdk/releases/tag/wasi-sdk-29):

    tools/vu1web/build.sh <wasi-sdk folder>

The same source and SDK give the same file. The one in the repository has this SHA-256; change it here when you replace
the file:

    bfcf2da0aa7a274d413ed0b7c85e4d08be3e0e9f7506cdf2462c3e87fa6b5ccf

## When to rebuild

The app doesn't notice an old `engine.wasm`: VU1 then behaves differently in the web view than on the VU thread.

Rebuild it after a change to:

- anything in this folder
- `pcsx2/VuWebLink.h`, the format of the messages and of the VU thread's ring
- `pcsx2/EeFpuModel.h` and `pcsx2/VuEfuModel.h`
- `pcsx2/arm64/VuPackedAdd.cpp` and `.h`
- `pcsx2/arm64/vuaot/`: `VuAotPipe`, `VuAotDecode` and `VuAotMvuTrace.h`

Some code is a copy, because the original needs the rest of the emulator. Carry a change over by hand first, then rebuild:

- FMAC, divide and EFU math in `pcsx2/FPU.cpp` and `pcsx2/VUops.cpp` goes to `model.cpp`
- the portable unpack in `pcsx2/Vif_Unpack.cpp` goes to `unpack.cpp`

## Licences

`engine.wasm` also holds parts of wasi-libc and of LLVM's libc++ and compiler-rt. Both are listed in
`bin/docs/ThirdPartyLicenses.html`.

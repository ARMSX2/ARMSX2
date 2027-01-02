# lsfg-hexagon for ARMSX2

The Android build compiles the host library from [lsfg-hexagon v0.2.2](https://github.com/daniel-h-0/lsfg-hexagon/tree/984b772a1bc525eb90775a46e47ee87dd926b3db).
The corresponding DSP source and build script are included here. See [LICENSE](LICENSE)
and [third-party notices](THIRD_PARTY_NOTICES.md). Trailing whitespace is trimmed in
license texts and the generated header `dsp/kernels/gen_asm.h`.

The Android asset `platforms/android/app/src/main/assets/libthorflow_skel.so` is the Hexagon v73
binary from the [same release](https://github.com/daniel-h-0/lsfg-hexagon/releases/tag/v0.2.2).
Its SHA-256 is `ad59bdfded60484eb8ea1eecf1bc043fa0bb38a4f1bbadf2fef9c8660cdda772`.
It runs on the cDSP. The Android linker only loads the ARM64 host code as part of emucore.

To build the DSP library separately on Linux, install Clang 18 with the Hexagon target,
LLD and GNU binutils. From this directory run

```sh
CLANG=clang++-18 LLD=ld.lld-18 ./build_dsp.sh out
sha256sum out/libthorflow_skel.so
```

When updating, review the host and DSP changes together, check the asset against the release
and update the digest in `LsfgNpu.kt`. ARMSX2 verifies the DSP file in its private directory
before use. The user must import a compatible Lossless.dll separately.

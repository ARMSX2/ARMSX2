#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Builds the DSP side of the engine, libthorflow_skel.so (Hexagon v73, HVX 128 B), with an ordinary Clang and LLD:
#   CLANG=clang++-18 ./build_dsp.sh [out dir]
# The Clang must have the Hexagon target (clang++-18 --print-targets). No vendor SDK is used: the system's functions are
# declared in dsp/sys and found by the DSP's loader, and no runtime library is linked. The same sources and tools give the
# same file. LLD and READELF name other tools than the defaults.
set -euo pipefail
CLANG=${CLANG:-clang++-18}
LLD=${LLD:-$("$CLANG" -print-prog-name=ld.lld)}
READELF=${READELF:-readelf}
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=$(mkdir -p "${1:-$HERE/out}" && cd "${1:-$HERE/out}" && pwd)
WORK=$(mktemp -d "$OUT/build.XXXXXX"); trap 'rm -rf "$WORK"' EXIT
FLAGS=(--target=hexagon-unknown-none-elf -mv73 -mhvx -mhvx-length=128B -G0 -fpic -O2 -fdata-sections -fvisibility=hidden
       -fno-stack-protector -fno-unwind-tables -fno-asynchronous-unwind-tables -fno-ident -fno-builtin-memmove -nostdlibinc
       -I"$HERE/dsp/sys" -I"$HERE/dsp" -I"$HERE/dsp/kernels" -Wall -Wno-unused-function ${EXTRA:-})
cd "$HERE/dsp"   # (names without a folder of this machine)
OBJS=()
for f in tf_*.cpp thorflow_dsp.cpp thorflow_skel.c runtime.c; do
  LANG_FLAGS=(-x c++ -std=c++17 -nostdinc++ -fno-exceptions -fno-rtti -fno-threadsafe-statics)
  [[ $f == *.c ]] && LANG_FLAGS=(-x c -std=c11)
  "$CLANG" "${FLAGS[@]}" "${LANG_FLAGS[@]}" -c -o "$WORK/${f%.*}.o" "$f"
  OBJS+=("$WORK/${f%.*}.o")
done
SO="$OUT/libthorflow_skel.so"
# The DSP's loader protects each segment by itself: two of them, each on its own 4 KB pages, in memory and in the file.
# (found by https://github.com/LibreStatic/lightforge-hvx, docs/cdsp-spike.md)
"$LLD" -shared -soname libthorflow_skel.so -Bsymbolic --strip-all --threads=1 --hash-style=sysv -z max-page-size=4096 -z norelro --no-rosegment \
  -z separate-loadable-segments -o "$SO" "${OBJS[@]}"
# Everything the library takes from the DSP's process is in this list, and nothing else
"$READELF" -W --dyn-syms "$SO" | awk '$7 == "UND" && $8 != "" { print $8 }' | sort -u > "$WORK/imports"
if grep -vxFf "$HERE/dsp/sys/imports.txt" "$WORK/imports"; then
  echo "the library needs the above, which dsp/sys/imports.txt does not name" >&2; rm -f "$SO"; exit 1
fi
echo "$(wc -l < "$WORK/imports") functions from the DSP's process"
sha256sum "$SO"

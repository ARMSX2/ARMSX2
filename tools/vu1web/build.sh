#!/bin/bash
# SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
# SPDX-License-Identifier: GPL-3.0+

# Builds bin/resources/vu1web/engine.wasm, the VU1 translator the web view runs, with wasi-sdk 29. See README.md.
# tools/vu1web/build.sh <wasi-sdk folder> [output]
set -e
if [[ -z $1 || ! -x $1/bin/clang++ ]]; then
	echo "Usage: $0 <wasi-sdk folder> [output]" >&2
	exit 1
fi
sdk=$(cd "$1" && pwd)
root=$(cd "$(dirname "$0")/../.." && pwd)
out=${2:-$root/bin/resources/vu1web/engine.wasm}
[[ $out == /* ]] || out=$PWD/$out

version=$(head -n 1 "$sdk/VERSION" 2>/dev/null || true)
if [[ $version != 29 && $version != 29.* ]]; then
	echo "Warning: this is wasi-sdk ${version:-of an unknown version}, not 29. engine.wasm will differ." >&2
fi

cd "$root"
obj=$(mktemp -d)
trap 'rm -r "$obj"' EXIT
for s in tools/vu1web/*.cpp pcsx2/arm64/{VuPackedAdd,vuaot/VuAot{Pipe,Decode}}.cpp; do
	"$sdk/bin/clang++" --target=wasm32-wasip1 -std=c++20 -O2 -msimd128 -fno-exceptions -w -Itools/vu1web -Ipcsx2 -Ipcsx2/arm64 -c $s -o "$obj/$(basename $s).o" &
	pids+=($!)
done
for p in "${pids[@]}"; do wait $p; done
"$sdk/bin/clang++" --target=wasm32-wasip1 -mexec-model=reactor "$obj"/*.o -Wl,-s,--export-table,--growable-table -o "$out"

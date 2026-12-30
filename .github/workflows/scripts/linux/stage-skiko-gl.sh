#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
# SPDX-License-Identifier: GPL-3.0+

# Skiko resolves desktop GL symbols at load time, even on Vulkan. Some KMS
# systems ship only EGL and GLES. Keep GLVND off the emulator's search path.
set -euo pipefail
native=${1:?UI directory}/native
libs=${2:?GLVND library directory}
skiko=$native/libskiko-linux-arm64.so
mkdir "$native/gl"
cp "${3:?GLVND copyright file}" "$native/gl/copyright"
for name in libGL.so.1 libGLX.so.0 libGLdispatch.so.0; do
    cp -L "$libs/$name" "$native/gl/"
done
patchelf --set-rpath '$ORIGIN' "$native/gl/libGL.so.1"
patchelf --set-rpath '$ORIGIN' "$native/gl/libGLX.so.0"
patchelf --set-rpath '$ORIGIN/gl' "$skiko"
(cd "$native" && sha256sum libskiko-linux-arm64.so | cut -d' ' -f1 | tr -d '\n' >libskiko-linux-arm64.so.sha256)

resolved=$(ldd -r "$skiko")
for name in libGL.so.1 libGLX.so.0 libGLdispatch.so.0; do
    grep -F "$name => $(realpath "$native/gl")/$name " <<<"$resolved"
done
if grep -E 'not found|undefined symbol' <<<"$resolved"; then
    exit 1
fi

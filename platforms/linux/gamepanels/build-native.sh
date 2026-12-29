#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
# SPDX-License-Identifier: GPL-3.0+
#
# Builds libarmsx2_gamepanels.so from the unmodified upstream Android gamepanel
# Kotlin sources using GraalVM Native Image (no JVM needed at runtime).

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUT_DIR="${1:-$SCRIPT_DIR/build/native}"
NATIVE_IMAGE="${NATIVE_IMAGE:-${GRAALVM_HOME:+$GRAALVM_HOME/bin/native-image}}"
if [[ -z "${NATIVE_IMAGE:-}" ]]; then
    NATIVE_IMAGE="$(command -v native-image || true)"
fi
if [[ -z "$NATIVE_IMAGE" || ! -x "$NATIVE_IMAGE" ]]; then
    echo "error: GraalVM native-image not found; set GRAALVM_HOME or NATIVE_IMAGE" >&2
    exit 1
fi

GRADLEW="$SCRIPT_DIR/../../android/gradlew"
(
    cd "$SCRIPT_DIR"
    if [[ -n "${GRAALVM_HOME:-}" ]]; then
        export JAVA_HOME="$GRAALVM_HOME"
    fi
    "$GRADLEW" --no-daemon -PwithNativeEntry=true run --args="--self-test" fatJar
)

mkdir -p "$OUT_DIR"
JAR="$SCRIPT_DIR/build/libs/armsx2-gamepanels.jar"

"$NATIVE_IMAGE" \
    --shared \
    -march=compatibility \
    -O2 \
    -o "$OUT_DIR/libarmsx2_gamepanels" \
    -cp "$JAR"

ls -lh "$OUT_DIR"/libarmsx2_gamepanels.*

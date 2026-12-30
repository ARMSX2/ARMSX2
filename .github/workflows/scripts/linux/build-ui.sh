#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
# SPDX-License-Identifier: GPL-3.0+

# Build before CMake so the host uses the same JDK's JNI headers.
set -euo pipefail
archive="${RUNNER_TEMP:?}/graalvm-linux-arm64.tar.gz"
export JAVA_HOME="$RUNNER_TEMP/graalvm"
if [[ ! -f "$archive" ]]; then
    curl -fL --retry 3 -o "$archive" \
        https://github.com/graalvm/graalvm-ce-builds/releases/download/graal-25.6.5.1/graalvm-community-jdk-25i6-25.0.5.1_linux-aarch64_bin.tar.gz
fi
echo "d8e6edf0009bb5d70c6a670eb030d36aa804795427306434c0f7f63c01435307  $archive" | sha256sum -c -
mkdir "$JAVA_HOME"
tar -xzf "$archive" -C "$JAVA_HOME" --strip-components=1
# Release the Gradle compiler heap before Native Image starts.
export GRADLE_OPTS="-Dorg.gradle.daemon=false -Dorg.gradle.project.kotlin.compiler.execution.strategy=in-process"
platforms/linux/package.sh "${1:?output UI directory}"
echo "JAVA_HOME=$JAVA_HOME" >> "${GITHUB_ENV:?}"

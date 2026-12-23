#!/bin/bash
# SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
# SPDX-License-Identifier: GPL-3.0+

# Makes the ui directory that goes beside armsx2-sdl: a trimmed Java runtime, the program's jars, the app's resources and
# the fonts. JAVA_HOME has to be a JDK 25 for aarch64 Linux.
#
#   package.sh <directory to make>

set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${1:?usage: package.sh <directory to make>}
: "${JAVA_HOME:?set JAVA_HOME to a JDK 25}"
if [ -e "$out" ] && [ ! -e "$out/jvm.options" ]; then
	echo "$out exists and is not a ui directory" >&2
	exit 1
fi

"$here/../android/gradlew" -p "$here" collectJars collectFonts
app=$here/../android/app/src/main
new=$(realpath -m "$out").new
rm -rf "${new:?}"
mkdir -p "$new/lib"

# The modules the jars name, and those reached by name only: TLS for covers and news, and the zip file system.
modules=$("$JAVA_HOME/bin/jdeps" --multi-release 25 --ignore-missing-deps --print-module-deps --class-path "$here/build/ui-lib/*" "$here"/build/ui-lib/*.jar | tail -1)
"$JAVA_HOME/bin/jlink" --add-modules "$modules,jdk.crypto.ec,jdk.zipfs,jdk.unsupported" --strip-debug --no-header-files --no-man-pages \
	--generate-cds-archive --output "$new/jre"
rm -f "$new/jre/lib/server/classes_nocoops.jsa" # For heaps of 32 GB and more.

cp "$here"/build/ui-lib/*.jar "$new/lib/"
# Skia's library lies unpacked; its jar held nothing else.
mkdir "$new/native"
(cd "$new/native" && "$JAVA_HOME/bin/jar" xf "$new"/lib/skiko-awt-runtime-*.jar libskiko-linux-arm64.so)
rm "$new"/lib/skiko-awt-runtime-*.jar
cp -r "$app/res" "$app/assets" "$new/"
# Launcher icons, and themes and texts Android reads by itself.
rm -rf "$new"/res/mipmap* "$new"/res/values* "$new"/res/xml
cp -r "$here/build/ui-fonts" "$new/fonts"
cp "$here/jvm.options" "$here/make-aot-cache.sh" "$new/"

rm -rf "${out:?}"
mv "$new" "$out"
du -sh "$out" "$out"/*

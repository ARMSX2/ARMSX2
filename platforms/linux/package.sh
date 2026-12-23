#!/bin/bash
# SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
# SPDX-License-Identifier: GPL-3.0+

# Makes the ui directory that goes beside armsx2-sdl: a trimmed Java runtime, the program's jars, the app's resources and
# the fonts. JAVA_HOME has to be a JDK 25 for aarch64 Linux.
#
#   package.sh <directory to make, which must not exist yet>

set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${1:?usage: package.sh <directory to make>}
: "${JAVA_HOME:?set JAVA_HOME to a JDK 25}"
if [ -e "$out" ]; then
	echo "$out exists already" >&2
	exit 1
fi

"$here/../android/gradlew" -p "$here" collectJars collectFonts
app=$here/../android/app/src/main
mkdir -p "$out/lib" "$out/native" "$out/res"
out=$(cd "$out" && pwd)

# The modules the jars name, and those reached by name only: TLS for covers and news, and the zip file system.
modules=$("$JAVA_HOME/bin/jdeps" --multi-release 25 --ignore-missing-deps --print-module-deps --class-path "$here/build/ui-lib/*" "$here"/build/ui-lib/*.jar | tail -1)
"$JAVA_HOME/bin/jlink" --add-modules "$modules,jdk.crypto.ec,jdk.zipfs,jdk.unsupported" --strip-debug --no-header-files --no-man-pages \
	--generate-cds-archive --output "$out/jre"
# The class archive for heaps of 32 GB and more.
(cd "$out/jre/lib/server" && rm classes_nocoops.jsa)

for jar in "$here"/build/ui-lib/*.jar; do
	case $jar in
		# Skia's library lies unpacked; its jar holds nothing else.
		*/skiko-awt-runtime-*) (cd "$out/native" && "$JAVA_HOME/bin/jar" xf "$jar" libskiko-linux-arm64.so) ;;
		*) cp "$jar" "$out/lib/" ;;
	esac
done
# Not the launcher icons, themes and texts, which Android reads by itself.
cp -r "$app"/res/drawable* "$app"/res/font "$app"/res/raw "$out/res/"
cp -r "$app/assets" "$out/"
cp -r "$here/build/ui-fonts" "$out/fonts"
cp "$here/jvm.options" "$here/make-aot-cache.sh" "$out/"
du -sh "$out"

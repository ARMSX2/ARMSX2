#!/bin/bash
# SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
# SPDX-License-Identifier: GPL-3.0+

# Builds the Linux UI as a GraalVM shared library beside Skiko, the app resources and fonts.
#
#   package.sh <directory to make, which must not exist yet>

set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${1:?usage: package.sh <directory to make>}
: "${JAVA_HOME:?set JAVA_HOME to GraalVM JDK 25}"
if [ -e "$out" ]; then
	echo "$out exists already" >&2
	exit 1
fi

"$here/../android/gradlew" -p "$here" collectJars collectFonts collectNotices
app=$here/../android/app/src/main
mkdir -p "$out/native" "$out/res"
out=$(cd "$out" && pwd)

config=$here/build/native-image
python3 "$here/tools/native_metadata.py" "$here/build/ui-lib" "$config"
classpath=()
export LC_ALL=C
for jar in "$here"/build/ui-lib/*.jar; do
	case $jar in
		# Skia's library lies unpacked; its jar holds nothing else.
		*/skiko-awt-runtime-*) (cd "$out/native" && "$JAVA_HOME/bin/jar" xf "$jar" libskiko-linux-arm64.so) ;;
		*) classpath+=("$jar") ;;
	esac
done
# Not the launcher icons, themes and texts, which Android reads by itself.
cp -r "$app"/res/drawable* "$app"/res/font "$app"/res/raw "$out/res/"
cp -r "$app/assets" "$out/"
cp -r "$here/build/ui-fonts" "$out/fonts"
cp -r "$here/build/ui-notices" "$out/notices"
mkdir "$out/notices/graalvm"
# LICENSE_NATIVEIMAGE.txt can be a symlink into the build JDK.
cp -rL "$JAVA_HOME"/{LICENSE.txt,LICENSE_NATIVEIMAGE.txt,THIRD_PARTY_LICENSE.txt,legal} "$out/notices/graalvm/"
python3 "$here/tools/jar_notices.py" "$here/build/ui-lib" "$out/notices"
(
	cd "$out"
	IFS=:
	"$JAVA_HOME/bin/native-image" -J-Xmx7g --parallelism=5 -Ob -march=compatibility \
		--enable-native-access=ALL-UNNAMED --shared -Djava.awt.headless=true -cp "${classpath[*]}" \
		-H:ConfigurationFileDirectories="$config,$here/native-image" -o libui
)
du -sh "$out"

#!/bin/bash
# SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
# SPDX-License-Identifier: GPL-3.0+

# Run the Linux screen tests as native code, in a fresh process for each test.
set -euo pipefail
cd "$(dirname "$0")"
: "${JAVA_HOME:?set JAVA_HOME to GraalVM JDK 25}"
../android/gradlew -p . nativeTestInputs
out=$PWD/build/native-test
mkdir -p "$out/native" "$out/pictures"
python3 tools/native_metadata.py build/ui-lib "$out/metadata"
runtime=("$PWD"/build/ui-lib/skiko-awt-runtime-linux-arm64-*.jar)
(cd "$out/native" && "$JAVA_HOME/bin/jar" xf "${runtime[0]}" libskiko-linux-arm64.so)
cp=$(cat build/native-test.classpath)
"$JAVA_HOME/bin/java" -cp "$cp" tools/NativeTests.java "$out" build/classes/kotlin/test
"$JAVA_HOME/bin/javac" -cp "$cp" -d "$out" "$out/RunTest.java"
"$JAVA_HOME/bin/native-image" -J-Xmx7g --parallelism=5 -Ob -march=compatibility \
    --enable-native-access=ALL-UNNAMED -Djava.awt.headless=true -cp "$out:$cp" \
    -H:ConfigurationFileDirectories="$out/metadata,$PWD/native-image" -o "$out/test-ui" RunTest
failed=0
while read -r test; do
    echo "Running $test"
    if timeout 180 "$out/test-ui" -Xmx512m -Dskiko.library.path="$out/native" -Dtest.pictures="$out/pictures" \
        -Dtest.app="$PWD/../android/app/src" -Dtest.fonts="$PWD/build/ui-fonts" "$test"; then
        echo "PASS $test"
    else
        echo "FAIL $test" >&2
        failed=1
    fi
done < "$out/tests"
exit "$failed"

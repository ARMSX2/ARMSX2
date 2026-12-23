#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
# SPDX-License-Identifier: GPL-3.0+

# Configure the Android project once, so that Gradle downloads its plugins before the build starts.
# When the plugin server does not answer, wait and ask again: about ten minutes in all.
# Run in platforms/android.
set -uo pipefail

wait_s="${GRADLE_RETRY_WAIT:-60}"
for try in 1 2 3 4 5 6 7 8; do
	if ./gradlew --refresh-dependencies help -q; then
		exit 0
	fi
	echo "::warning::Gradle could not set up the project (try $try of 8)"
	[ "$try" = 8 ] || sleep "$wait_s"
done
exit 1

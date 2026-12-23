#!/bin/sh
# SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
# SPDX-License-Identifier: GPL-3.0+

# Makes ui.aot, Java's record of the classes the UI uses, loaded and linked: with it the UI starts in a fraction of the
# time. Run it on the machine the program is used on, after every update of the ui directory, with the program closed.
#
# It starts the program once. Go through the pages you use, start a game, open its menu, then exit the program from its
# own menu. The cache is made after that.

set -eu
ui=$(cd "$(dirname "$0")" && pwd -P)
program=${1:-$(dirname "$ui")/armsx2-sdl}
case $program in /*) ;; *) program=$PWD/$program ;; esac
[ $# -gt 0 ] && shift

cd "$ui"
rm -f ui.aot ui.aotconf
cp jvm.options jvm.options.saved
trap 'cd "$ui" && mv -f jvm.options.saved jvm.options && rm -f ui.aotconf ui.args' EXIT INT TERM
{
	grep -v 'AOTCache=' "$ui/jvm.options.saved"
	echo "-XX:AOTMode=record"
	echo "-XX:AOTConfiguration=@UI@/ui.aotconf"
	echo "-Darmsx2.recording=true"
} > "$ui/jvm.options"
"$program" "$@" || true
if [ ! -s "$ui/ui.aotconf" ]; then
	echo "no recording was made: exit the program from its own menu" >&2
	exit 1
fi

# The class path has to be the program's: the jars in name order.
path=$(LC_ALL=C ls "$ui"/lib/*.jar | tr '\n' ':')
grep -v -e '^#' -e '^$' -e 'AOTCache=' "$ui/jvm.options.saved" | sed "s|@UI@|$ui|g" > "$ui/ui.args"
"$ui/jre/bin/java" "@$ui/ui.args" -XX:AOTMode=create "-XX:AOTConfiguration=$ui/ui.aotconf" "-XX:AOTCache=$ui/ui.aot" -cp "${path%:}"
ls -l "$ui/ui.aot"

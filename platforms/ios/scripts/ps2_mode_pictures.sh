#!/bin/zsh
# ps2_mode_pictures.sh — draws PS2 Mode's five scenes at set times into PNGs, for comparing with the real BIOS or after a change
# SPDX-License-Identifier: GPL-3.0+
#
#   scripts/ps2_mode_pictures.sh <booted simulator> <folder> [<width>x<height>] ["<steps>"]
#
# The app must be installed there with a BIOS set. It draws them itself, frame by frame, in the look of the
# console and with no games played. A language other than English has to be put back first. The steps are
# seconds since the boot and a button, clock=<yyyy-MM-ddTHH:mm:ss>, or the name of a picture.
set -e
simulator=$1 folder=${2:a} size=${3:-1440x1080}
steps=${4:-"0 clock=2026-01-01T12:00:00,3 boot,14.3 menu,15 triangle,19 version,20 circle,22 cross,25 r1,28 browser,29 circle,35 down,35.5 cross,40 system-configuration"}
last=$folder/${${steps##* }%.png}.png
mkdir -p $folder
[[ ! -e $last ]] || { echo "$last is there already; give an empty folder"; exit 1; }
xcrun simctl terminate $simulator com.armsx2.ios 2>/dev/null || true
SIMCTL_CHILD_ARMSX2_PS2_PICTURES=$steps SIMCTL_CHILD_ARMSX2_PS2_PICTURES_TO=$folder SIMCTL_CHILD_ARMSX2_PS2_PICTURES_SIZE=$size \
  xcrun simctl launch $simulator com.armsx2.ios -ps2.mode.active YES -ps2.browserArt 0 -ps2.browserColor 0 -ps2.aspectMode 0 -ps2.browser.askLeave '<false/>' -ps2.sysconf.list '<false/>' -ps2.history '<data></data>' \
    -ps2.dateNotation '<integer>0</integer>' -ps2.timeNotation '<true/>'
for second in {1..90}; do
  [[ -e $last ]] && break
  sleep 1
done
xcrun simctl terminate $simulator com.armsx2.ios
[[ -e $last ]] || { echo "no $last after 90 s"; exit 1; }
ls $folder

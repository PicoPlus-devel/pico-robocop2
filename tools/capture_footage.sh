#!/usr/bin/env bash
# Takes the pictures tools/mkartwork.py lays out from your own ROM set (the
# set is not part of this project, so neither are pictures of the game):
#
#   tools/capture_footage.sh <romroot> <outdir>
#
# <romroot> holds the folder ROBOCOP2 as on the SD card. The host harness
# plays the attract mode, then the game with the input of tools/screenshots.sh;
# each picture is a 320x240 PPM. The frames were chosen with robocop2
# (Euro/Asia v0.10); another version may show something else at the same
# frame. To change a part of the artwork, copy another frame over its name.
#
# From pico-robocop's tools/capture_footage.sh.
set -euo pipefail
cd "$(dirname "$0")/.."

[ $# -eq 2 ] || { sed -n 2,12p "$0"; exit 1; }
roms=$1
out=$2
work="$out/frames"
mkdir -p "$work"

[ -x hosttest/r2_host ] || hosttest/build.sh
./hosttest/r2_host "$roms" robocop2 2761 20 "$work" --coin 1000 --start 1100 --play 1200 > /dev/null 2>&1

grab() { cp "$work/$1" "$out/$2.ppm"; echo "$1 -> $out/$2.ppm"; }
grab frame_00960.ppm title   # theme 0 badge: the RoboCop 2 logo
grab frame_00440.ppm figure  # theme 0 badge: RoboCop with his pistol, from the introduction
grab frame_02760.ppm left    # theme 1: the bikers
grab frame_01500.ppm middle  # theme 1: RoboCop and the street gang
grab frame_01920.ppm right   # theme 1: the gunmen

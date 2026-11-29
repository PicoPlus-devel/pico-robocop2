#!/usr/bin/env bash
# Makes the screenshots of the README (docs/screenshots/*.png) from your own
# ROM set with the host harness:
#
#   hosttest/build.sh
#   tools/screenshots.sh <romroot>      # the folder with ROBOCOP2
#
# The title of the attract mode, then the game played with scripted input (a
# coin, start, then mostly right, shooting and jumping). The 320x240 picture,
# doubled to 640x480. The frames were chosen with robocop2 (Euro/Asia v0.10).
#
# From pico-robocop's tools/screenshots.sh.
set -euo pipefail
cd "$(dirname "$0")/.."
ROMROOT=${1:?usage: tools/screenshots.sh <romroot>}
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
mkdir -p docs/screenshots
./hosttest/r2_host "$ROMROOT" robocop2 2761 60 "$OUT/run" --coin 1000 --start 1100 --play 1200 > /dev/null 2>&1
shot() { # <frame> <name>
  local f
  f=$(printf '%s/run/frame_%05d' "$OUT" "$1")
  python3 hosttest/ppm2png.py --x2 "$f.ppm" > /dev/null
  mv "$f.png" "docs/screenshots/$2.png"
}
shot 960 robocop2-title
shot 1500 robocop2-street
shot 1920 robocop2-gunmen
shot 2760 robocop2-bikers
ls -l docs/screenshots

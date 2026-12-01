#!/usr/bin/env bash
# Build the host harnesses:
#   hosttest/r2_host    - the RoboCop 2 core (CPUs, sound board, video, ROM loader)
#
# The core in robocop2/ has no Pico dependencies; this compiles it for Linux
# with ASan. Drop -fsanitize=address (and use -O2) for timing measurements:
#   OPT="-O2" hosttest/build.sh
# With SDL2 installed (libsdl2-dev), r2_host also gets live mode (--live,
# hosttest/host_sdl.c): a window, sound and the keyboard.
set -euo pipefail
cd "$(dirname "$0")/.."

SDL=()
if pkg-config --exists sdl2 2>/dev/null; then
  SDL=(-DHOST_SDL=1 $(pkg-config --cflags sdl2))
  SDL_LIBS=$(pkg-config --libs sdl2)
  echo "SDL2 $(pkg-config --modversion sdl2) found: r2_host with live mode (--live)"
else
  SDL_LIBS=
  echo "SDL2 not found: r2_host without live mode (install libsdl2-dev for --live)"
fi

OPT=${OPT:--O1 -g -fsanitize=address -fno-omit-frame-pointer}
COMMON=(
  $OPT -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare
  -D_DEFAULT_SOURCE -DR2_M68K_PROFILE=1 ${DEFS:-}
  -I robocop2 -I robocop2/musashi -I third_party/miniz -I pico_shared
  -DMINIZ_NO_STDIO -DMINIZ_NO_TIME -DMINIZ_NO_ARCHIVE_APIS -DMINIZ_NO_DEFLATE_APIS
  -DMINIZ_NO_ZLIB_APIS -DMINIZ_NO_ZLIB_COMPATIBLE_NAMES
)
CFLAGS=("${COMMON[@]}" -std=c11)
# Musashi's generated code is not warning-free
MUSASHI_FLAGS=(-Wno-unused-variable -Wno-unused-function -Wno-unused-but-set-variable -Wno-implicit-fallthrough)

C_SRC=(
  robocop2/r2.c
  robocop2/r2_deco146.c
  robocop2/r2_sets.c
  robocop2/r2_load.c
  robocop2/r2_video.c
  robocop2/r2_sound.c
  robocop2/r2_input.c
  robocop2/romload.c
  robocop2/r2_flash.c
  pico_shared/flashstore_core.c
  robocop2/h6280.c
  robocop2/ym2203.c
  robocop2/ym_ssg.c
  robocop2/ym2151.c
  robocop2/oki6295.c
  third_party/miniz/miniz.c
)
MUSASHI=(
  robocop2/musashi/m68kcpu.c
  robocop2/musashi/m68kops.c
)

mkdir -p hosttest/obj
OBJS=()
for f in "${C_SRC[@]}"; do
  o="hosttest/obj/$(basename "$f" .c).o"
  gcc "${CFLAGS[@]}" -c "$f" -o "$o"
  OBJS+=("$o")
done
for f in "${MUSASHI[@]}"; do
  o="hosttest/obj/$(basename "$f" .c).o"
  gcc "${CFLAGS[@]}" "${MUSASHI_FLAGS[@]}" -c "$f" -o "$o"
  OBJS+=("$o")
done
gcc "${CFLAGS[@]}" "${SDL[@]}" -c hosttest/r2_host.c -o hosttest/obj/r2_host.o
HOSTOBJ=(hosttest/obj/r2_host.o)
if [ ${#SDL[@]} -gt 0 ]; then
  gcc "${CFLAGS[@]}" "${SDL[@]}" -c hosttest/host_sdl.c -o hosttest/obj/host_sdl.o
  HOSTOBJ+=(hosttest/obj/host_sdl.o)
fi
gcc "${COMMON[@]}" "${HOSTOBJ[@]}" "${OBJS[@]}" $SDL_LIBS -lm -o hosttest/r2_host
echo "built hosttest/r2_host"

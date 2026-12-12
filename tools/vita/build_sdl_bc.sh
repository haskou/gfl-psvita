#!/bin/sh
# Build the pinned, locally patched library without modifying SDK libraries.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
SRC="${1:-$ROOT/research/SDL}"
OUT="${2:-$ROOT/build/sdl-bc}"
: "${VITASDK:?set VITASDK to the installed VitaSDK directory}"
EXPECTED=98d1f3a45aae568ccd6ed5fec179330f47d4d356
if [ "$(git -C "$SRC" rev-parse HEAD)" != "$EXPECTED" ]; then
    echo "Expected official SDL release-2.32.8 at $EXPECTED" >&2
    exit 1
fi
TMP=$(mktemp -d)
trap 'rm -rf -- "$TMP"' EXIT HUP INT TERM
mkdir -p "$TMP/src" "$OUT"
git -C "$SRC" archive HEAD | tar -x -C "$TMP/src"
(cd "$TMP/src" && git apply "$ROOT/runtime/patches/sdl-2.32.8-vita-bc.patch")
cmake -S "$TMP/src" -B "$TMP/build" -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
    -DCMAKE_BUILD_TYPE=Release -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TEST=OFF
cmake --build "$TMP/build" --parallel "${GFLVN_JOBS:-4}"
cp "$TMP/build/libSDL2.a" "$OUT/"
cp "$TMP/src/LICENSE.txt" "$OUT/SDL-LICENSE.txt"

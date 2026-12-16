#!/bin/sh
# Runtime-only GFLVN0002 release build. Put user data in ux0:data/GirlsFrontline.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
OUT="${1:-$ROOT/build/vita-test}"
BC="${2:-$ROOT/build/sdl-bc/libSDL2.a}"
ART="${3:-$ROOT/runtime/sce_sys}"
: "${VITASDK:?set VITASDK to the installed VitaSDK directory}"
PATH="$VITASDK/bin:$PATH"
export PATH
WORK=$(mktemp -d)
trap 'rm -rf -- "$WORK"' EXIT HUP INT TERM
mkdir -p "$OUT" "$WORK/licenses" "$WORK/sce_sys/livearea/contents"
# Copy artwork only. A supplied param.sfo (or executable) must never override
# the test app's title ID, version, or category.
cp "$ART/icon0.png" "$WORK/sce_sys/"
for file in pic0.png; do
    if [ -f "$ART/$file" ]; then cp "$ART/$file" "$WORK/sce_sys/"; fi
done
for file in bg.png startup.png template.xml ql-bg0.png ql-startup.png; do
    if [ -f "$ART/livearea/contents/$file" ]; then
        cp "$ART/livearea/contents/$file" "$WORK/sce_sys/livearea/contents/"
    fi
done
[ -f "$WORK/sce_sys/livearea/contents/template.xml" ]
cmake -S "$ROOT/runtime" -B "$WORK/build" -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
    -DCMAKE_BUILD_TYPE=Release -DGFLVN_VITA_TEST_APP=ON -DGFLVN_BC_SDL2="$BC"
cmake --build "$WORK/build" --parallel "${GFLVN_JOBS:-4}"
sh "$ROOT/tools/vita/check_console_thread_symbols.sh" "$WORK/build/gflvn"
cp "$ROOT/LICENSE" "$ROOT/THIRD_PARTY_NOTICES.md" "$ROOT/runtime/OFL.txt" "$ROOT/runtime/APACHE-2.0.txt" "$WORK/licenses/"
if [ -f "$(dirname -- "$BC")/SDL-LICENSE.txt" ]; then
    cp "$(dirname -- "$BC")/SDL-LICENSE.txt" "$WORK/licenses/"
fi
vita-mksfoex -d ATTRIBUTE2=12 -s TITLE_ID=GFLVN0002 -s APP_VER=00.12 -s STITLE="GFL Story External" "GFL Story External" "$WORK/param.sfo"
vita-pack-vpk -s "$WORK/param.sfo" -b "$WORK/build/gflvn.self" "$OUT/GFLVN0002-v0.12.0.vpk" \
    -a "$ROOT/runtime/ui/data-pack-required.png=ui/data-pack-required.png" \
    -a "$ROOT/runtime/fonts=fonts" -a "$WORK/sce_sys=sce_sys" -a "$WORK/licenses=licenses"
cp "$WORK/build/gflvn.self" "$OUT/eboot.bin"
# Retain the linked ELF for auditing heap globals and imported console symbols.
cp "$WORK/build/gflvn" "$OUT/gflvn.elf"

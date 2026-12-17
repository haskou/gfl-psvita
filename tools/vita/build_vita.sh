#!/bin/sh
# Cross-builds the Vita .vpk. Run INSIDE the gflvn-vita image from repo root:
#   docker run --rm -v "$PWD:/src" gflvn-build-vita /src/tools/vita/build_vita.sh
set -eu
cd /src

STAGE=$(mktemp -d /tmp/gflvn-vpk.XXXXXX)
trap 'rm -rf "$STAGE"' EXIT INT TERM
mkdir -p "$STAGE/fonts" "$STAGE/licenses"

# Optional prebuilt data, including BC variants from vita_bc.py.
PACK=${1:-$STAGE}
BC=${2:-}
if [ "$PACK" = "$STAGE" ]; then
    cp assets/manifest.json assets/chapters.json "$STAGE/"
    python3 tools/packaging/build_pack.py "$STAGE"
fi
for name in manifest.json chapters.json pack_index.json data.gfpak; do
    test -s "$PACK/$name" || { echo "Missing $PACK/$name" >&2; exit 1; }
done
if [ -n "$BC" ]; then
    cp "$(dirname "$BC")/SDL-LICENSE.txt" "$STAGE/licenses/"
fi
cp runtime/fonts/*.ttf "$STAGE/fonts/"
cp LICENSE THIRD_PARTY_NOTICES.md "$STAGE/licenses/"
cp runtime/OFL.txt runtime/APACHE-2.0.txt "$STAGE/licenses/"

cmake -B /build -S runtime -DCMAKE_BUILD_TYPE=Release -DGFLVN_BC_SDL2="$BC" \
    -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" > /dev/null
make -C /build -j"$(nproc)"
sh /src/tools/vita/check_console_thread_symbols.sh /build/gflvn

vita-mksfoex -d ATTRIBUTE2=12 -s TITLE_ID=GFLVN0001 -s APP_VER="00.12" "Girl's Frontline" /build/param.sfo
vita-pack-vpk -s /build/param.sfo -b /build/gflvn.self /build/gflvn.vpk \
    -a "$PACK/manifest.json=manifest.json" \
    -a "$PACK/chapters.json=chapters.json" \
    -a "$PACK/data.gfpak=data.gfpak" \
    -a "$PACK/pack_index.json=pack_index.json" \
    -a "$STAGE/fonts=fonts" \
    -a "$STAGE/licenses=licenses" \
    -a "/src/runtime/sce_sys=sce_sys"

python3 -c 'import sys, zipfile; z=zipfile.ZipFile(sys.argv[1]); bad=z.testzip(); assert bad is None, bad' /build/gflvn.vpk

echo "vpk: /build/gflvn.vpk"
mkdir -p /src/build/release
cp /build/gflvn.vpk /src/build/release/gflvn.vpk
sha256sum /src/build/release/gflvn.vpk

# Vita 0.12.0

The full English VPK uses **GFLVN0001** and reads its story pack directly
from the installation. Installing over a prior build replaces that application.
Back up `ux0:data/GFLVN0001/` before updating. The player reads the previous
`progress.json` and keeps started and read scenes alongside your favorites.
The separate `resume.json` holds one automatic checkpoint. Continue restores
the latest dialogue page or choice and the current branch. Music restarts
from the beginning of the track. The backlog starts fresh. Starting another
scene replaces the checkpoint at its first dialogue or choice. Completing
the scene clears its checkpoint. Press R in a story to toggle a favorite.

## Reader settings

Open **Settings** on the title screen. Press Up or Down to select a row,
then Left or Right to adjust it. Touch controls work too. Circle saves the
changes to `progress.json` and returns to the title. Square resets all
seven settings without changing reading progress or favorites.

| Setting | Range | Default |
| --- | --- | --- |
| Dialogue size | 16–28 px in 2 px steps | 20 px |
| Text speed | Slow, Normal, Fast, Instant | Normal |
| Auto speed | 1×–10× | 1× |
| Music | 0–100% | 50% |
| Sound effects | 0–100% | 50% |
| High contrast | White dialogue on an opaque black panel | Off |
| Reduce motion | Skip flashes, shakes, fades and moving particles | Off |

When the dialogue size changes, Continue opens the page containing the
saved position. A few words may repeat at the top. The saved position
stays put until you advance. An older checkpoint without a text offset uses the saved page
number until the first new checkpoint is written.

## Search and playback

Press Triangle or touch Search to filter the current list. Circle clears the
filter before returning to the parent menu. In a story, Triangle toggles auto.
Cross or a tap skips a scripted wait or transition. Start returns to the menu.

The title screen uses LiveArea art unless a 960×544 `title.jpg` is present
in `ux0:data/GFLVN0001/`. The optional `startup/` subfolder accepts
`splash.png`, `op.gfop`, `op.ogg` and `title.ogg`. Supply your own files.
See `tools/packaging/prepare_startup.py --help` for video conversion.
English is the default. A pack marked `zh-CN` selects Simplified Chinese.
The language follows the pack.

## Troubleshooting on hardware

Create an empty file in `ux0:data/GFLVN0001/` and restart the app to enable
a switch. Remove it and relaunch to disable it.

| File | Effect |
| --- | --- |
| `disable-bc` | Load original images for comparison if native textures show artifacts. |
| `profile-assets` | Include per-image read, decode, upload and wait times in console output. |
| `performance-mode` | Request CPU/GPU/bus/XBAR clocks of 444/222/222/111 MHz at launch. This is optional and may increase battery use. |

For a freeze report, record the scene, last visible line and action, then
capture the console through VitaDeck or CatLog if available. Compare the same
scene with and without native textures. Look for `story-slow-frame`,
`story-slow-event` and `first-story-frame`. Scripted fades intentionally
take time. Console logging uses an asynchronous queue and creates no log file.

## Rebuild with native textures

Start with the Docker image from the README and a local English pack. Use
the four matching files from your previous VPK in `build/reference/`, or
generate them from a complete import with the first two commands below.

```sh
python3 tools/packaging/build_pack.py build/reference
cp assets/manifest.json assets/chapters.json build/reference/
python3 -m pip install 'Pillow>=12'
python3 -m tools.packaging.popular_bc --pack build/reference --out build/bc --mib 240
git clone --branch release-2.32.8 --depth 1 https://github.com/libsdl-org/SDL.git research/SDL
docker run --rm -v "$PWD:/src" gflvn-build-vita sh tools/vita/build_sdl_bc.sh
docker run --rm -v "$PWD:/src" gflvn-build-vita sh tools/vita/build_vita.sh /src/build/bc /src/build/sdl-bc/libSDL2.a
```

The texture budget is extra storage in the pack, independent of the runtime
cache limit. Selection counts each image once per scene and skips costly
padding. Check `build/bc/dxt-audit.json` for individual sizes. The output is
`build/release/gflvn.vpk`. Without the patched SDL library, the player
continues using the original images.

## Optional external-data build

After building the patched library, run
`docker run --rm -v "$PWD:/src" gflvn-build-vita sh tools/vita/build_vita_test.sh`.
This separate runtime uses **GFLVN0002**, the same ID as the RE fork.
Installing it can replace an existing RE installation. It expects
`manifest.json`, `chapters.json`, `pack_index.json` and `data.gfpak` together
in `ux0:data/GirlsFrontline/` and keeps its progress there. The bundled
GFLVN0001 edition does not need these extra files.

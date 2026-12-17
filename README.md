# Girls' Frontline Story Player for PS Vita

**0.12.0** · [Vita setup](docs/vita.md) · [Controls](#controls) · [Build from source](#requirements) · [Report a freeze](#report-a-freeze)

Read Girls' Frontline stories on PlayStation Vita at 960 × 544. Browse
chapters, search the current list, follow dialogue choices and replay scenes
with music, character portraits and effects. The player remembers which
scenes you've started or finished.

![Story selection in the English 0.12.0 build, with search, read markers and Vita button hints](docs/story-selection.png)

## Playing on Vita

- **Full build (GFLVN0001)** — Install your VPK with VitaShell. It includes
  the story pack. Back up `ux0:data/GFLVN0001/` before upgrading.
- **External-data build (GFLVN0002)** — Install the player separately and
  supply a matching [external pack](docs/vita.md#optional-external-data-build).
  This edition shares its title ID with the RE fork and can replace it.
- **Language** — The data pack selects English or Simplified Chinese.
  The bundled English build uses the original GFLVN0001 save location.

The source checkout excludes the story pack. To build your own VPK, use
game data you have permission to use. Redistributing a VPK with game data
requires permission from the relevant rights holders.

## What’s new since v0.11.0

### Reader settings

Open **Settings** from the title screen to preview dialogue sizes from 16 to
28 px. Choose a text speed, including instant display, and set auto playback
from 1× to 10×. Music and effects have separate volume controls. High contrast
makes dialogue white on black. Reduce motion skips flashes, screen shake and
other animated effects.

![Reader settings with a live dialogue preview](docs/reader-settings.png)

### Continue and favorites

- **Continue** resumes the last unfinished scene at its saved dialogue page
  or choice. Opening a scene from the chapter list starts it from the beginning.
- Press R in a story to add or remove a favorite. Find saved scenes under
  **Favorites** on the title screen.

### Playback and performance

- Search animated menus with Triangle or a tap. Circle clears the filter.
- Skip a transition with Cross or return to the menu with Start.
- Read long dialogue across multiple pages and scroll through a cached script.
- The player preloads backgrounds, portraits and audio during dialogue.
  [Native texture builds](docs/vita.md#rebuild-with-native-textures) can use
  BC1/BC3 for frequently shown art and retain the original images as fallbacks.

Thanks to **[ATSPwang618](https://github.com/ATSPwang618/gfl-psvita-RE/tree/c82e7ab6049ae03b786d16cfb44e58613bbd8da3)**
for the RE fork. This version integrates its SDL2 GXM patch, menu rendering,
pagination, Chinese import tools, font and audio buffering, sprite fallback
and VitaDeck/CatLog diagnostics. See [third-party notices](THIRD_PARTY_NOTICES.md)
for full credits.

## Testing

The English test VPK passed integrity checks for all 3,582 original scenes
and 283 additional native textures. Four scenes completed automated playback
on desktop. Native tests cover restoring a branch and dialogue page,
loading earlier progress, changing font size and saving settings. We still need to verify long sessions, suspend and resume,
and native texture rendering on physical Vita hardware.

### Report a freeze

[Open an issue](https://github.com/haskou/gfl-psvita/issues/new) with the
build, device, chapter, last visible line and action that triggered the freeze.
Mention whether the music continued and whether Start still opened the menu.
If you can reproduce it, try the same scene with
[`disable-bc` enabled](docs/vita.md#troubleshooting-on-hardware) and include
any VitaDeck or CatLog output.

## Repository layout

```text
src/gflvn/           Python avgtxt parser, asset resolver, and IR exporter
runtime/             Shared C++/SDL2 desktop and Vita player
runtime/sce_sys/     Vita icon and LiveArea resources
tools/               Import, extraction, chapter, packaging, and build tools
tools/docker/        Reproducible extraction and VitaSDK environments
tests/               Python and native C++ regression tests
assets/              Generated scenes/media; ignored by Git
research/            Local upstream data/reference clones; ignored by Git
```

## Requirements

- Python 3.10 or newer
- Docker, for Unity asset extraction and Vita cross-compilation
- A legal source of the Girls' Frontline client data
- For a full English import, local clones at:

```sh
git clone https://github.com/gf-data-tools/gf-data-us.git research/gf-data-us
git clone https://github.com/shiropantsu/gfStory-en.git research/gfStory-en
```

The importer also supports the older
[`Dimbreath/GirlsFrontlineData`](https://github.com/Dimbreath/GirlsFrontlineData)
layout as a fallback.

Install the local Python package with:

```sh
python3 -m pip install -e .
```

## Importing the story corpus

Build the extraction environment once:

```sh
docker build -t gflvn-tools tools/docker/
```

Import all supported scripts and download their referenced bundles:

```sh
python3 tools/importers/import_chapter.py --all
docker run --rm -v "$PWD:/work" -w /work gflvn-tools \
  python3 tools/importers/extract_assets.py
python3 tools/importers/build_chapter_tree.py
```

The pipeline writes generated content to `assets/`. Re-running it is
incremental: existing images/audio are reused, and obsolete scene JSON files
are removed during a complete import.

Useful partial commands:

```sh
python3 tools/importers/import_chapter.py '-1-*'       # one filename family
python3 tools/importers/import_chapter.py --manifest   # rebuild current manifest scenes
python3 tools/importers/fetch_bundles.py --region us --find avgpicprefabs
```

Event logos and posters can optionally be prepared from a local directory of
`<event>/logo.*` and `<event>/poster.*` pairs:

```sh
python3 -m pip install Pillow
python3 tools/importers/import_event_art.py /path/to/event-art
python3 tools/importers/build_chapter_tree.py
```

## Building

### PlayStation Vita

For a standard build with original images, run the commands below. For
BC1/BC3 support, build the Docker image first, then follow the
[native texture instructions](docs/vita.md#rebuild-with-native-textures).

```sh
docker build -t gflvn-build-vita -f tools/docker/Dockerfile.vita tools/docker/
docker run --rm -v "$PWD:/src" gflvn-build-vita /src/tools/vita/build_vita.sh
```

The result is `build/release/gflvn.vpk` with title ID `GFLVN0001`. The VPK contains
only a handful of installation entries: scenes, PNGs, and OGGs are stored in
one seekable `data.gfpak`, avoiding thousands of slow small-file writes in
VitaShell. The pack is read directly at runtime and is not unpacked again on
first launch.

### Desktop

Install the SDL2, SDL2_image, SDL2_mixer, and SDL2_ttf development packages,
then run:

```sh
cmake -S runtime -B build/desktop -DCMAKE_BUILD_TYPE=Release
cmake --build build/desktop --parallel
./build/desktop/gflvn assets
```

Set `GFLVN_AUTO=1` for an automated smoke run.

## Controls

| Action | Desktop | PS Vita |
|---|---|---|
| Advance / confirm | click, Space, Enter, or X | Cross or tap |
| Hide / show story UI | — | Circle |
| Back to menu | Escape | Start during a story; Circle in menus |
| Adjust a setting | Arrow keys | D-pad or tap arrows |
| Reset settings | R | Square |
| Save settings and return | Escape | Circle or tap Save & back |
| Toggle favorite in a story | B | R or tap Favorite |
| Open history | L | Square or Select |
| Toggle auto mode | A | Triangle |
| Mark chapter read/unread | S | Square |
| Search a menu | F or click Search | Triangle or tap Search |
| Clear search filter | Escape | Circle |
| Skip a transition | X, Space, Enter or click | Cross or tap |
| Navigate | arrow keys | D-pad |
| Fast menu navigation | hold arrow key | hold D-pad |

The on-screen footer shows context-specific controls in chapter selection.

## Tests

Run the Python suite from the repository root. After the desktop build,
run the native tests with CTest.

```sh
python3 tests/run.py
ctest --test-dir build/desktop --output-on-failure
```

Pure parser/runtime metadata tests run in a fresh clone. Corpus acceptance
tests report `SKIP` until their ignored `research/` or `assets/` prerequisites
exist. With a complete local import they additionally verify all 3,582 scenes,
chapter reachability, asset resolution, Vita-sized sprites, and pack inputs.

GitHub Actions runs the Python suite, builds the desktop player and runs
the native tests on pushes and pull requests.

## Data and implementation references

- [`gf-data-tools/gf-data-us`](https://github.com/gf-data-tools/gf-data-us):
  current English text and resource metadata.
- [`Dimbreath/GirlsFrontlineData`](https://github.com/Dimbreath/GirlsFrontlineData):
  legacy text mirror supported by the importer.
- [`shiropantsu/gfStory-en`](https://github.com/shiropantsu/gfStory-en):
  presentation and chapter-structure reference. It is consumed only from a
  user-provided local clone and is not vendored here.

## Licensing

This unofficial fan project is independent of MICA Team, Sunborn and Darkwinter.
Original source code is available under the [MIT License](LICENSE).
Third-party components, fonts, game materials, names, and trademarks retain
their own terms; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

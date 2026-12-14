# Girls’ Frontline Story Player · PS Vita

[简体中文](README.md) | **English**

This project is a refactored version of [haskou/gfl-psvita](https://github.com/haskou/gfl-psvita), an unofficial story player for Girls’ Frontline. Python tools convert `avgtxt` into portable scene JSON, and a C++ / SDL2 runtime plays it on PS Vita and desktop. The repository does not supply the original game or a story data pack. Use data you have the right to use.

## v1.0: What changed from upstream

Baseline: [haskou/gfl-psvita `dadbb04`](https://github.com/haskou/gfl-psvita/tree/dadbb0429b360bde12cbdccef9866524212dae41) · [source diff](https://github.com/ATSPwang618/gfl-psvita-RE/compare/dadbb0429b360bde12cbdccef9866524212dae41...v1.0).
Upstream already provided `avgtxt` → JSON conversion, the 960×544 SDL2 player, hierarchical story selection, progress and read state, backlog, autoplay, choices, and a seekable `data.gfpak`. This project builds on those features rather than introducing them.

| Area | Changes in this refactor |
|---|---|
| Installation and data | A standalone `GFLVN0002` runtime VPK reads external data from `ux0:data/GirlsFrontline/` and displays a bilingual notice for missing or mismatched files. The separate local `GFLVN0001` packaging path remains available. |
| Chinese support and UI | Chinese import and packing tools, fonts and pagination; redesigned title and lists, no search box, lightweight selection transitions, control hints on the main screens, and a gray loading screen. Optional title art, fading splash, skippable OP, and looping title music. |
| Vita performance | BC1/BC3 (DXT1/DXT5) for compatible textures with image fallback; cached list backgrounds, on-demand pagination, buffered fonts, decoded SFX reuse, and branch-aware audio read-ahead. Unfinished prefetches and cold decoding can still stall. |
| Diagnostics and budgets | Asynchronous CatLog/VitaDeck logs without Vita log files. One-time 444/222/222/111 MHz clock requests and the +109 MiB MAIN mode; no extra CDRAM. |
| Project organization | Separate runtime, import and packaging tools; bilingual guides and screenshots. Builds on the existing GitHub Actions with native regression tests and startup-media backup checks. |

**Validation scope:** VitaDeck logging and story loads were observed on hardware in earlier test builds. The release package has build and desktop regression coverage, not full-corpus or full hardware performance acceptance. Game story data is not included.

## Screenshots

![Main menu showing the title art, story categories, and button hints](docs/screenshots/story-menu.jpg)

| Vita home bubble | LiveArea launch screen |
| --- | --- |
| ![Girls’ Frontline Story Player bubble on the Vita home screen](docs/screenshots/home-bubble.jpg) | ![Girls’ Frontline Story Player LiveArea](docs/screenshots/livearea.jpg) |

| Opening screen | Chinese dialogue |
| --- | --- |
| ![Girls’ Frontline opening screen](docs/screenshots/opening.jpg) | ![Chinese dialogue with character art and button hints](docs/screenshots/dialogue.jpg) |

## Run on Vita

1. Install `GFLVN0002-v1.0.vpk` from the [v1.0 Release](https://github.com/ATSPwang618/gfl-psvita-RE/releases/tag/v1.0) (Vita version `01.00`, bubble title `少女前线故事版`).
2. Put `manifest.json`, `chapters.json`, `pack_index.json`, and `data.gfpak` from the same local build of the data pack directly in **`ux0:data/GirlsFrontline/`**. Do not add another directory level.
3. Optionally add a 960×544 `title.jpg` there and copy [`data/startup/`](data/startup/) to `ux0:data/GirlsFrontline/startup/` to enable the splash, OP, and title music. See the [technical guide](docs/guides/vita.en.md) for filenames, conversion, and upgrade notes.

If `GFLVN0002` already looks for data in that directory, replace the VPK without copying the story pack again. The separate `GFLVN0001` packaging workflow uses different install and save locations.

Missing, malformed, or mismatched pack files bring up a bilingual startup notice. Press Circle to quit, copy the files to the displayed path, and relaunch.

The local reference package at `data/GFLVN0001/` comes from the upstream project [haskou/gfl-psvita](https://github.com/haskou/gfl-psvita) and is used only for local builds and data import. It is not uploaded to this repository or bundled in the new VPK.

## Controls

| Screen | PS Vita |
|---|---|
| Main menu / lists | D-pad to select, × to confirm, ○ to go back where available, □ to toggle read status for an eligible entry |
| Story | × to advance, □ for history, △ for auto, ○ to hide or restore the UI, START to return to the menu |
| Story choices | D-pad to select, × to confirm, START to return to the menu |
| History / script | D-pad to scroll, ○ to close; tap the story toolbar to open the script |
| OP | Tap the front screen or press ○ to skip; the opening still is not skippable |

Confirming a story shows a gray “Loading story…” screen until the first story frame is ready.

The footer shows the controls available on the current screen and hides with the story UI. On desktop, use the arrow keys, Enter / X, Esc, S (read state), L (history), and A (auto).

## Build and develop

- [Technical guide](docs/guides/vita.en.md): Vita and desktop builds, local imports, startup media, DXT, and troubleshooting.
- From the repository root, run `python -m pip install -e .` and `python tests/run.py`. Tests requiring local corpus assets report `SKIP` when those inputs are unavailable; a passing suite is not full-corpus or hardware validation.

At boot the runtime requests **444 / 222 / 222 / 111 MHz** for CPU / GPU / BUS / XBAR once. It does not continuously reset clocks, allowing PSVshell to override them. Verify actual clocks on hardware.

## Live logs and memory

A bounded background queue emits `[GFLVN]` console records for an existing CatLog → VitaDeck setup. Boot, pack validation, clocks, memory, and story loading stages are logged without enabling disk logs. The app does not connect to or wait for a network receiver.

The VPK requests `ATTRIBUTE2=12` (+109 MiB MAIN mode) with a 320 MiB newlib heap. This does not enlarge CDRAM or turn all MAIN memory into a texture cache. See [setup and verification limits](docs/guides/vita.en.md#6-vitadeck-logs-and-expanded-memory).

## Repository layout

```text
runtime/                  C++ / SDL2 runtime, fonts, LiveArea, and patches
src/gflvn/                Python story parser and scene conversion
tools/
├── importers/            Story, asset, event art, and chapter tree imports
├── packaging/            Data packs, startup media, and BC texture conversion
├── vita/                 VitaSDK, patched SDL2, and VPK builds
└── docker/               Container environments for extraction and builds
tests/
├── unit/                 Python unit tests
├── runtime/              Runtime, input, and package contract checks
├── corpus/               Acceptance checks that require local assets
└── golden/               Test fixtures
docs/
├── guides/               Maintained Chinese and English technical guides
├── screenshots/          Images used on this page
└── history/              Archived development plans
data/                     Startup media backup; local GFLVN0001 reference pack is ignored
assets/                   Generated assets (ignored by Git)
research/                 Local upstream sources (ignored by Git)
build/                    Build outputs and validation logs (ignored by Git)
```

Original project code is licensed under [MIT](LICENSE). Game assets, content shown in screenshots, names, and trademarks remain the property of their respective rights holders. See the [third-party notices](THIRD_PARTY_NOTICES.md) for components and fonts.

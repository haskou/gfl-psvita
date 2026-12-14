# Builds, data layout, and diagnostics

[简体中文](vita.zh-CN.md) | **English** · [Back to README](../../README.en.md)

## 1. Installation and data layout

The standalone build uses install ID `GFLVN0002` and version `01.00`. The VPK contains only the runtime, fonts, notices, LiveArea files, and the data-pack notice. After installation, put the four required files from your locally generated pack in the data directory:

```text
ux0:data/GirlsFrontline/
├── manifest.json      # Language, asset IDs, and paths
├── chapters.json      # Categories, chapters, stories, and parts
├── pack_index.json    # Offsets and lengths for entries in the pack
├── data.gfpak         # Scenes, images, and audio; read without extraction
├── progress.json     # Created by the player: read and started states
├── title.jpg         # Optional 960×544 JPEG
└── startup/          # Optional
    ├── splash.png    # 960×544 PNG; 3 s fade in, 4 s hold, 3 s fade out
    ├── op.gfop       # Opening video frames; skip with front touch or ○
    ├── op.ogg        # Opening soundtrack
    └── title.ogg     # Loops in the menu; stops on entering a story
```

If `GFLVN0002` already uses `GirlsFrontline`, replace the VPK without recopying the pack. If a previous test installation still uses `ux0:data/GFLVN0002/`, back it up and rename the whole directory only if the destination does not exist; keep `progress.json`. If both directories exist, compare backups instead of overwriting either. Do not modify `ux0:app/GFLVN0002/` or the original `GFLVN0001` installation.

At launch, the runtime checks JSON metadata, pack size, index ranges, and chapter references. Failures show a bilingual notice bundled in the VPK before startup media plays. The check does not read the entire `data.gfpak` and cannot detect all asset corruption.

## 2. Build the runtime

Run commands from the repository root. Vita builds use VitaSDK, CMake, Git, and SDL dependencies on Linux / WSL. Set `VITASDK` to your actual SDK path:

```sh
export VITASDK=/opt/vitasdk
sh tools/vita/build_sdl_bc.sh research/SDL build/sdl-bc
sh tools/vita/build_vita_test.sh build/vita-test build/sdl-bc/libSDL2.a
```

The SDL source must be `release-2.32.8` at `98d1f3a45aae568ccd6ed5fec179330f47d4d356`. The script exports that exact commit and applies the [BC patch](../../runtime/patches/sdl-2.32.8-vita-bc.patch) in a temporary directory without changing the checkout or system SDK. The output is `build/vita-test/GFLVN0002-v1.0.vpk`. An optional third argument selects a custom `sce_sys` directory. Only its artwork and template are copied; the script generates `param.sfo`.

Desktop builds require development packages for SDL2, SDL2_image, SDL2_mixer, and SDL2_ttf. Desktop can read loose assets or a local pack, but does not use Vita's compressed GXM upload path.

```sh
cmake -S runtime -B build/desktop -DCMAKE_BUILD_TYPE=Release
cmake --build build/desktop --parallel
./build/desktop/gflvn build/chinese/pack
```

The compatibility workflow in `tools/docker/Dockerfile.vita` and `tools/vita/build_vita.sh` builds `GFLVN0001` with user-generated `assets/` data packed into `app0:`. Its progress is kept at `ux0:data/GFLVN0001/`. This is not the standalone upgrade path.

## 3. Build a story pack from local assets

The local reference package at `data/GFLVN0001/` comes from the upstream project [haskou/gfl-psvita](https://github.com/haskou/gfl-psvita) and is used only for local builds and data import. It is not uploaded to this repository or bundled in the new VPK.

Use Python 3.10 or later and run `python -m pip install -e .` first. These commands read an existing local four-file reference pack and write only to `build/`:

```sh
python tools/importers/import_chinese.py --source research/gf-data-ch --english research/gf-data-us \
  --package data/GFLVN0001 --out build/chinese
python tools/packaging/build_chinese_pack.py --reference data/GFLVN0001 \
  --scenes build/chinese/scenes --out build/chinese/pack
```

The local reference package `data/GFLVN0001/` is ignored by Git. The input paths are configurable. The prior import used `gf-data-tools/gf-data-ch` at `c6c763ca71e6f8450232fbd30e26900c51d2c09b` and `gf-data-tools/gf-data-us` at `301855a36bde4c265f3ede01a9d5fa7dff128354`. See `build/chinese/localization-audit.json` for matching, structural differences, and asset checks. One previous run compiled 3,582 scenes with differences in the event-type sequence of 93 scenes; that does not establish full textual or presentation equivalence.

For English, prepare local copies of `research/gf-data-us` and optionally `research/gfStory-en`. Run `tools/importers/import_chapter.py --all` (it may download referenced bundles), then `tools/importers/extract_assets.py` in the environment from `tools/docker/Dockerfile`, followed by `tools/importers/build_chapter_tree.py`. `tools/importers/import_event_art.py` imports local event logos and posters. See `--help` for each script. A full import can remove obsolete generated scenes; do not store hand-authored data in its output directory.

## 4. Optional startup media and BC1/BC3

Use the media from [`data/startup/`](../../data/startup/). The [Startup media backup workflow](https://github.com/ATSPwang618/gfl-psvita-RE/actions/workflows/startup-backup.yml) runs when relevant changes are pushed to `master` and can also run manually. Artifacts are retained for 30 days. Extract `startup-backup.zip`, verify the files against `SHA256SUMS`, then copy `startup/` to the Vita data directory. Git retains the media independently of artifact expiration. To prepare your own media, supply FFmpeg with an MP4 with audio, a 960×544 PNG, and an Ogg track you have the right to use:

```sh
python tools/packaging/prepare_startup.py --video opening.mp4 --splash splash.png \
  --title-music title.ogg --out build/startup
```

Copy the four generated files into `startup/` on Vita. GFOP indexes individual 640×360 JPEG frames; the soundtrack is separate. Missing optional files are skipped. Desktop validation does not establish Vita decoding performance or audio/video sync.

DXT conversion is optional and limited to a sample set. Keep the original images and use Pillow with DXT1 / DXT5 DDS writing support:

```sh
python tools/packaging/vita_bc.py --pack build/chinese/pack --out build/chinese/bc-pack \
  bg_8 bg_27 spr_npc-helian_0 spr_npc-kyruger_0 spr_m4a1_0 spr_m4a1_3 event_continuum_turbulence_poster
```

BC1 / BC3 blocks use Vita swizzle order and retain logical dimensions. Patched SDL2 uploads them via GXM, with PNG/JPEG fallback when a BC asset is absent or cannot load. For example, 1024×1024 BC1 occupies 512 KiB in texture blocks, versus 4 MiB for RGBA8888. Alignment and padding can make the savings smaller, and BC files may be larger than the original PNGs on disk. See `dxt-audit.json` for the generated results. When switching packs, use all four required files from the same build.

The runtime requests CPU 444, GPU 222, BUS 222, and XBAR 111 MHz once at boot, logging each return code and clock readback to the console. It does not reset clocks during gameplay, menu transitions, or resume, and never edits plugin settings. Follow the [upstream PSVshell instructions](https://github.com/Electry/PSVshell) for installation and controls; an enabled plugin can use a profile for `GFLVN0002`. Only the build and call placement have been verified here. Plugin overrides and suspend/resume need hardware testing.

## 5. Runtime behavior and troubleshooting

- **Lists:** An SDL render target caches the visible list. The roughly 90 ms selection transition and button hints are drawn in the foreground. Posters and logos refresh about 150 ms after navigation stops, not on each repeat. Ordinary drawing is the fallback if render targets are unavailable.
- **Stories:** After a story is confirmed, the runtime presents a gray loading screen before reading and preparing the script. The first scene frame replaces it without a fixed delay. The parser emits events for the player. Missing sprites can fall back to an alias or another expression for the same character; narrator lines without stage entries do not force sprites onto the stage. Dialogue pagination uses the drawing viewport, and empty dialogue does not stop later events.
- **Diagnostics:** Create an empty `profile-assets` marker in `ux0:data/GirlsFrontline/` and restart to stream detailed asset timings to VitaDeck. No local log files are written. For a DXT A/B check, use an empty `disable-bc` marker and compare the same scene with the same logging settings.
- **Verification:** `python tests/run.py` runs the standalone suites and skips cases missing local corpus inputs. `GFLVN_AUTO=1` enables desktop scene smoke tests. Record desktop builds, VPK structure, emulator tests, and hardware tests separately.

[Screenshots](../../README.en.md#screenshots) · [Third-party notices and ownership](../../THIRD_PARTY_NOTICES.md)

## 6. VitaDeck logs and expanded memory

### Live console logs

This version follows the Tsukihime project's design with an independent C++ implementation: the main thread submits bounded records and a worker calls `sceClibPrintf`. It opens no network socket or log file. Configure CatLog on Vita and VitaDeck on the computer using those tools' instructions, then filter for `[GFLVN]`. The app does not change plugin settings, IP addresses, or `tai/config.txt`, and bundles no plugin.

Story playback reports `story-slow-event` and `story-slow-frame` for samples of 50 ms or more, rate-limited by kind. Normal input waiting is excluded; scripted effects may intentionally take time. Frame samples split drawing, presentation, and cache trimming. For additional read/decode/upload/wait timings, enable `profile-assets` as above.

Default logs include boot, pack checks, requested/read-back clocks, free MAIN/CDRAM, intro, menu and story milestones, music loading, missing assets, and errors. `startup-end` marks the end of the intro phase; `menu-open` / `menu-first-frame` time each list through first presentation, while `menu-select` / `menu-back` record confirmation and back actions. `scene-end` distinguishes completion, return to the menu, and quitting. Scrolling does not log every movement. `scene-read`, `scene-prepare`, and `first-story-frame` distinguish loading phases, not progress percentages. Enable `profile-assets` as described above for detailed asset timing.

The queue holds at most 128 records, each below 900 console bytes, preserving UTF-8 boundaries and removing control characters. The producer does not wait for the sink; a full queue or lock contention drops records. Exit counters include `dropped` and `write_failures`. Shutdown drains for a bounded time, so a stuck receiver should not hang the app. Last records before a crash are not guaranteed, and no per-frame logging is added.

### Shared story performance (00.23)

Story entry no longer paginates the entire script. Dialogue is paginated once when its event is reached; the script viewer lays out its own scrollable index once on demand. The typewriter reuses page layout and the last measured reveal width, and skips unchanged frames when the scene is static. Cold packed sound effects are read into memory before decoding (up to 8 MiB of encoded data per read); a separate decoded cache targets 8 MiB / 48 entries and never evicts a playing effect. Active chunks can temporarily exceed those cache targets. Music behavior and scripted effect timing are unchanged.

Compare `scene-prepare` and `first-story-frame` on the same scene. `story-slow-frame` now splits `stage_ms` and `ui_ms`; `sfx-load` reports cold/cached status (`profile-assets` includes fast cache hits). Report script effects separately from asset stalls.

### Font I/O and text metrics (00.24)

The two bundled fonts are buffered once at startup (about 8.6 MiB of MAIN total); each size has an independent cursor over the shared bytes. This moves glyph file reads out of scrolling and story rendering without changing glyphs or sizing. `font-source` identifies memory/file mode; `dialogue-paginate-slow` and `text-raster-slow` show slow pagination, glyph rasterization and texture uploads separately. These events go to VitaDeck only.

### Packed audio read-ahead (00.25)

Playback looks ahead at most 64 events on the current branch and stops before an unresolved choice. Two bounded slots pre-read one music file (up to 4 MiB) and one sound effect (up to 512 KiB) with independent pack handles. Only the main thread decodes and plays audio; playback order and the foreground fallback are unchanged. `music-ready` splits the remaining read/wait time from decoder setup; `sfx-load` reports `prefetched` and `wait_ms`. An unfinished matching read may still be waited on. SFX decode cost is not removed.

### +109 MiB MAIN mode

Both Vita packaging paths set DWORD `ATTRIBUTE2=12` (`0x0C`) to request expanded MAIN memory. Strong C globals configure a 320 MiB newlib heap, 4 MiB Sony libc heap, and 2 MiB main-thread stack. This leaves headroom for native mappings, threads, and services rather than reserving the entire 365 MiB pool as a heap. CDRAM and the 48 MiB image cache budget are unchanged.

`newlib_heap_bytes` is a configured size. `free_main_bytes` describes separately available memory blocks and excludes the heap already reserved by newlib; it is not the remaining malloc budget. SFO and ELF settings can be verified on the host, but actual allocation, plugin delivery, and suspend/resume need hardware testing. If the system cannot allocate the heap, startup can fail before main, outside the app's logging coverage.

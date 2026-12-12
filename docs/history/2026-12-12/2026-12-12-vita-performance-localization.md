# Vita performance and localization Implementation Plan

**Goal:** Reduce avoidable input and render stalls, import Chinese, and verify a native compressed-texture path.

**Architecture:** Keep SDL renderer and existing pack format. Localization emits distinct local derived content. An opt-in SDL2 backend extension accepts Vita-layout BC blocks without expanding them to RGBA.

**Tech Stack:** C++17, SDL2, SDL2_ttf, Python, VitaSDK/GXM.

**Spec:** [original scope note](2026-12-12-vita-performance-localization-spec.md)

## Global Constraints

No remote writes. Do not alter the original package, modify saves or commit game data. Preserve font/color/clip and progress semantics; owner thread alone uploads textures. Report host, cross-build and hardware evidence separately.

## Slices

- [x] Add failing runtime regressions, then bounded text/layout and texture caching, menu event wait, and opt-in diagnostics/nearby prefetch. Run regression tests and host build.
- [x] Add failing import and wrap tests. Implement source-ID mapping, script compilation, missing-reference reporting and isolated output; validate against local package and pinned source.
- [x] Test BC texture import size/layout/fallback with synthetic fixtures. Cross-build a pinned SDL2 Vita backend extension and test candidate textures before bulk conversion; leave original images as fallback.

- [ ] Compare DXT on/off on Vita: texture colors, alpha, cold/warm load, and frame latency. Do not bulk convert before this gate.

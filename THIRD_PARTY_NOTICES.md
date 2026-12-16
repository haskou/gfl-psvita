# Third-party notices

The MIT license in [`LICENSE`](LICENSE) applies to this project's original
source code. It does not relicense third-party components, fonts, game data,
artwork, names, logos, or trademarks.

## nlohmann/json

`runtime/nlohmann/json.hpp` contains JSON for Modern C++ 3.11.3 by Niels
Lohmann and contributors. It is distributed under the MIT License; its
copyright and license notices are embedded in the header.

Source: <https://github.com/nlohmann/json>

## Noto Sans

`runtime/fonts/NotoSans-Regular.ttf` is distributed under the SIL Open Font
License 1.1. The license is included in `runtime/OFL.txt`.

Source: <https://github.com/notofonts/latin-greek-cyrillic>

## Noto Sans Simplified Chinese

`runtime/fonts/NotoSansHans-Regular.ttf` is Copyright 2014 Adobe Systems
Incorporated and is distributed under the Apache License 2.0. Its license
notice is embedded in the font; the complete license is included in
`runtime/APACHE-2.0.txt`.

## Girls' Frontline

Girls' Frontline names, logos, artwork, audio, story text, and other game
materials are property of their respective rights holders. They are not
covered by this project's MIT license. This is an unofficial fan project and
is not affiliated with or endorsed by MICA Team, Sunborn, or Darkwinter.

The extraction pipeline expects users to obtain game data themselves. The
`assets/` directory and generated VPK files are intentionally excluded from
version control.

## Girls' Frontline Vita RE

Thanks to **ATSPwang618** for the MIT-licensed
[gfl-psvita-RE](https://github.com/ATSPwang618/gfl-psvita-RE/tree/c82e7ab6049ae03b786d16cfb44e58613bbd8da3)
fork, including contributions credited to Tsukihime632. This integration
adapts its SDL2 GXM texture patch, conversion tools, memory and audio work,
menu rendering, pagination, missing sprite handling, localization, startup
support, console diagnostics, external data checks and regression tests.
The original commits are preserved in Git history. The MIT terms and
copyright notice are in LICENSE.

BC-enabled builds use a modified SDL 2.32.8 with the fork's BC1/BC3 upload
patch. See SDL-LICENSE.txt in the package for the original SDL license.

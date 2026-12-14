# Vita console logging and enlarged MAIN memory

Approved scope: bounded asynchronous console output for VitaDeck/CatLog; ATTRIBUTE2=12 (+109 MiB MAIN mode), with a real enlarged newlib heap. Keep existing clocks, install identity, saves, game assets and plugin configuration unchanged. Local changes only; no push.

Implementation sequence:
1. Add regression guards and portable native queue tests before implementation.
2. Add a fixed-capacity, nonblocking producer queue; only its detached worker calls sceClibPrintf. Bound shutdown, sanitize UTF-8 records, track drops and output errors; no socket or file transport.
3. Route SDL logs and existing console diagnostics into the logger. Record startup, data validation, requested/read-back clocks, memory, scene parse/pagination/first-frame and music loading without per-frame spam.
4. Set ATTRIBUTE2=12 in both Vita packaging paths. Export strong, retained 320 MiB newlib / 4 MiB Sony libc / 2 MiB main stack globals; retain headroom for native allocations and separate CDRAM.
5. Run Python and native stress tests, desktop and Vita builds, inspect actual SFO/ELF symbols and packaged art. Test missing-data and story-load logs offscreen; do not equate these checks with VitaDeck/device acceptance.
6. Update bilingual documentation with CatLog setup boundaries, dropped-log behavior, memory limits and hardware caveats.

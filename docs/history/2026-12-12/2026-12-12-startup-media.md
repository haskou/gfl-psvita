# Startup Media Implementation Plan

**Goal:** Add user-supplied LiveArea art, a startup still, a touch-skippable OP and title music to the isolated GFLVN0002 test build.

**Architecture:** Keep user media separate from the VPK and original pack (except local LiveArea artwork). Encode the OP as rate-controlled indexed JPEG frames and Ogg audio offline. Stream one bounded frame at a time, with absolute playback deadlines and clean mixer hand-off. Rebuild SFO identity instead of taking the supplied metadata wholesale.

**Tech Stack:** Python, FFmpeg, C++17, SDL2_image, SDL2_mixer, VitaSDK.

- [ ] Test binary video format and package layout; implement the local preparation tool.
- [ ] Wire splash, OP, and title music lifecycle; preserve touch/menu behavior and missing-file fallback.
- [ ] Build and validate desktop/Vita artifacts, check the actual media, and report hardware limitations.

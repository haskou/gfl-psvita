#!/usr/bin/env python3
"""Prepare local GFLVN0002 startup media. Requires FFmpeg on PATH."""
import argparse
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path

MAX_FRAME_BYTES = 512 * 1024
MAX_FRAMES = 10_000


def write_video(stream, frames, rate_num, rate_den):
    """Write GFOP v1: little-endian frame rate and absolute JPEG offsets."""
    if not (1 <= len(frames) <= MAX_FRAMES and 1 <= rate_den <= 1001 and rate_den <= rate_num <= 60 * rate_den):
        raise ValueError("invalid video rate or frame count")
    offset = 16 + (len(frames) + 1) * 4
    offsets = [offset]
    for frame in frames:
        length = frame.stat().st_size if isinstance(frame, Path) else len(frame)
        if not 0 < length <= MAX_FRAME_BYTES:
            raise ValueError(f"invalid frame length: {length}")
        offset += length
        if offset >= 2_000_000_000:
            raise ValueError("video exceeds the runtime seek limit")
        offsets.append(offset)
    stream.write(struct.pack("<4sIII", b"GFOP", rate_num, rate_den, len(frames)))
    stream.write(struct.pack(f"<{len(offsets)}I", *offsets))
    for frame in frames:
        if isinstance(frame, Path):
            with frame.open("rb") as jpeg:
                shutil.copyfileobj(jpeg, stream)
        else:
            stream.write(frame)


def prepare(video, splash, title_music, output):
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output) as tmp:
        temp = Path(tmp)
        def run(*args):
            subprocess.run(["ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "error",
                            *map(str, args)], check=True)

        run("-i", video, "-an", "-vf", "fps=24000/1001,scale=640:360:force_original_aspect_ratio=decrease:flags=lanczos,pad=640:360:(ow-iw)/2:(oh-ih)/2,setsar=1", "-c:v", "mjpeg", "-threads", "2", "-q:v", "6", temp / "%05d.jpg")
        run("-i", video, "-map", "0:a:0", "-vn", "-af", "aresample=44100:async=1:first_pts=0", "-ac", "2", "-c:a", "libvorbis", "-q:a", "4", temp / "op.ogg")
        with (temp / "op.gfop").open("wb") as stream:
            write_video(stream, sorted(temp.glob("*.jpg")), 24000, 1001)
        shutil.copyfile(splash, temp / "splash.png")
        shutil.copyfile(title_music, temp / "title.ogg")
        for name in ("splash.png", "op.gfop", "op.ogg", "title.ogg"):
            (temp / name).replace(output / name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("video", "splash", "title-music", "out"):
        parser.add_argument("--" + arg, required=True, type=Path)
    args = parser.parse_args()
    prepare(args.video, args.splash, args.title_music, args.out)

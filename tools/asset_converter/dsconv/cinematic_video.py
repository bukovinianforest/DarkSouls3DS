"""Pre-rendered cutscene frames -> a DSV1 frame pack the runtime shows in place of the world draw.

The Azahar-only pre-render build (config dev_prerender=1) renders a cutscene in fixed 1/30 s steps,
each frame after the full view has streamed in, and writes the top screen as
`<frames>/c<cut>-<index>.ppm` (400x240, upright). This module packs the requested cuts into one file
that the console streams from the SD card (src/gameplay/cutscene/cinematic_video.h):

  header   64 bytes, HEADER below (little endian)
  clips    clip_count x CLIP: cut, first table entry, frame count, 0
  table    frame_count x u16: the image each frame shows; consecutive frames that differ in at most
           `dup_pixels` pixels from the image they would share show the same image
  images   from images_offset (4 KiB aligned), image_stride apart: image_bytes of PICA ETC1 data,
           the tile rows [image_offset, texture_bytes) of a 256x512 ETC1 texture

Texture layout: the present pass of the screen-dither shader (src/engine/renderer/screen_dither_3ds.cpp)
samples u = (clip x + 1) * 240/512 and v = (clip y + 1) * 400/1024 of a 256x512 texture. The tilted
projection (world_projection_3ds.h) puts screen rows on clip x (top = +1) and screen columns on clip y
(left = +1), and tex3ds stores image row 0 at v = 1. So image column c shows screen row 239 - c and image
row 112 + x shows screen column x: the screen rotated a quarter turn clockwise in rows 112..511, whose
ETC1 tiles are the last 50 tile rows of the texture.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import re
import struct
import subprocess
import sys
import tempfile
import zlib
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np
from PIL import Image

from . import formats as F
from .textures import t3x_payload_offset

MAGIC = b"DSV1"
VERSION = 1
HEADER = struct.Struct("<4sIIIIIIHHIIIIIIII")  # 64 bytes
CLIP = struct.Struct("<IIII")
SCREEN_W, SCREEN_H = 400, 240
TEX_W, TEX_H = 256, 512
TEXTURE_BYTES = TEX_W * TEX_H // 2          # ETC1: 4 bits per texel
FIRST_ROW = TEX_H - SCREEN_W                 # 112: image rows above the screen stay unused
IMAGE_OFFSET = FIRST_ROW * TEX_W // 2        # 14336: tile rows 14..63
IMAGE_BYTES = TEXTURE_BYTES - IMAGE_OFFSET   # 51200
FPS = 30
DUP_PIXELS = 96                              # 0.1 % of the screen
DUP_LEVEL = 6                                # a pixel differs above this channel difference
FRAME_NAME = re.compile(r"c(\d+)-(\d{4})\.ppm$")
assert HEADER.size == 64 and IMAGE_OFFSET % 1024 == 0


class VideoError(Exception):
    pass


def texture_image(screen: np.ndarray) -> np.ndarray:
    """256x512 RGB image whose ETC1 texture shows `screen` (240x400x3, upright) on the top screen."""
    if screen.shape != (SCREEN_H, SCREEN_W, 3):
        raise VideoError(f"frame is {screen.shape[1]}x{screen.shape[0]}, not {SCREEN_W}x{SCREEN_H}")
    out = np.zeros((TEX_H, TEX_W, 3), np.uint8)
    # out[112 + x, c] = screen[239 - c, x]: a quarter turn clockwise.
    out[FIRST_ROW:, :SCREEN_H] = np.rot90(screen, k=-1)
    return out


def read_frames(frames: Path, cuts: list[int]) -> dict[int, list[Path]]:
    found: dict[int, dict[int, Path]] = {c: {} for c in cuts}
    for p in frames.iterdir():
        m = FRAME_NAME.match(p.name)
        if m and int(m[1]) in found:
            found[int(m[1])][int(m[2])] = p
    out = {}
    for cut in cuts:
        idx = found[cut]
        if not idx:
            raise VideoError(f"no frames of cut {cut} in {frames}")
        if sorted(idx) != list(range(len(idx))):
            missing = sorted(set(range(max(idx) + 1)) - set(idx))[:8]
            raise VideoError(f"cut {cut}: frames are not contiguous from 0 (missing {missing})")
        out[cut] = [idx[i] for i in range(len(idx))]
    return out


def load_screen(path: Path) -> np.ndarray:
    img = Image.open(path)
    if img.size != (SCREEN_W, SCREEN_H):
        raise VideoError(f"{path.name}: {img.size[0]}x{img.size[1]}, not {SCREEN_W}x{SCREEN_H}")
    return np.asarray(img.convert("RGB"))


def same_image(a: np.ndarray, b: np.ndarray, dup_pixels: int) -> bool:
    differ = np.abs(a.astype(np.int16) - b.astype(np.int16)).max(axis=2) > DUP_LEVEL
    return int(differ.sum()) <= dup_pixels


def tex3ds_etc1(tex3ds: Path, image: np.ndarray, work: Path, name: str, quality: str) -> bytes:
    png, t3x = work / f"{name}.png", work / f"{name}.t3x"
    Image.fromarray(image).save(png)
    proc = subprocess.run([str(tex3ds), "-f", "etc1", "-q", quality, "-z", "none", "-o", str(t3x), str(png)],
                          capture_output=True, text=True)
    if proc.returncode != 0 or not t3x.exists():
        raise VideoError(f"tex3ds failed for {name}: {proc.stderr.strip() or proc.stdout.strip()}")
    data = t3x.read_bytes()
    header = F.parse_t3x_header(data)
    if (header["width"], header["height"], header["format"], header["mip_levels"]) != (TEX_W, TEX_H, F.GPU_ETC1, 1):
        raise VideoError(f"tex3ds output for {name} is {header}")
    payload = data[t3x_payload_offset(data):]
    if len(payload) != TEXTURE_BYTES:
        raise VideoError(f"tex3ds payload for {name} is {len(payload)} bytes")
    png.unlink()
    t3x.unlink()
    return payload[IMAGE_OFFSET:]


def build(frames: Path, scene: int, cuts: list[int], encode, dup_pixels: int = DUP_PIXELS) -> tuple[bytes, dict]:
    """Pack `cuts` of `frames`. `encode(image 512x256x3, name) -> IMAGE_BYTES` (tex3ds_etc1 in production)."""
    if not cuts or len(set(cuts)) != len(cuts):
        raise VideoError("cuts must be distinct and non-empty")
    files = read_frames(frames, cuts)
    images: list[np.ndarray] = []   # unique screens, in play order
    table: list[int] = []
    clips = []
    for cut in cuts:
        first, kept = len(table), None
        for path in files[cut]:
            screen = load_screen(path)
            if kept is None or not same_image(kept, screen, dup_pixels):
                images.append(screen)
                kept = screen
            table.append(len(images) - 1)
        clips.append((cut, first, len(table) - first, len(set(table[first:]))))
    if len(images) > 0xFFFF:
        raise VideoError("more than 65535 images")
    encoded = encode([texture_image(s) for s in images])
    if any(len(e) != IMAGE_BYTES for e in encoded):
        raise VideoError("encoder returned an image of the wrong size")
    table_offset = HEADER.size + CLIP.size * len(clips)
    images_offset = (table_offset + 2 * len(table) + 4095) & ~4095
    meta = b"".join(CLIP.pack(c[0], c[1], c[2], 0) for c in clips) + struct.pack(f"<{len(table)}H", *table)
    fields = [MAGIC, VERSION, scene, FPS, len(clips), len(table), len(images), TEX_W, TEX_H, F.GPU_ETC1,
              TEXTURE_BYTES, IMAGE_OFFSET, IMAGE_BYTES, IMAGE_BYTES, table_offset, images_offset]
    crc = zlib.crc32(HEADER.pack(*fields, 0)[:60] + meta)
    head = HEADER.pack(*fields, crc) + meta
    blob = head + bytes(images_offset - len(head)) + b"".join(encoded)
    report = dict(scene=scene, fps=FPS, frames=len(table), images=len(images), bytes=len(blob),
                  image_bytes=IMAGE_BYTES, images_offset=images_offset, dup_pixels=dup_pixels,
                  clips=[dict(cut=c[0], first=c[1], frames=c[2], images=c[3], seconds=c[2] / FPS) for c in clips],
                  sha256=hashlib.sha256(blob).hexdigest())
    return blob, report


def parse(blob: bytes) -> dict:
    """Inverse of build() for tests and checks: header fields, clips, table (images stay in `blob`)."""
    if len(blob) < HEADER.size:
        raise VideoError("pack shorter than its header")
    (magic, version, scene, fps, clip_count, frame_count, image_count, tw, th, fmt, texture_bytes, image_offset,
     image_bytes, image_stride, table_offset, images_offset, crc) = HEADER.unpack_from(blob)
    if magic != MAGIC or version != VERSION:
        raise VideoError("not a DSV1 pack")
    meta_end = table_offset + 2 * frame_count
    if zlib.crc32(blob[:60] + blob[HEADER.size:meta_end]) != crc:
        raise VideoError("metadata CRC mismatch")
    clips = [CLIP.unpack_from(blob, HEADER.size + i * CLIP.size)[:3] for i in range(clip_count)]
    table = list(struct.unpack_from(f"<{frame_count}H", blob, table_offset))
    if len(blob) != images_offset + image_count * image_stride:
        raise VideoError("image data size mismatch")
    return dict(scene=scene, fps=fps, clips=clips, table=table, image_count=image_count, size=(tw, th), format=fmt,
                texture_bytes=texture_bytes, image_offset=image_offset, image_bytes=image_bytes,
                image_stride=image_stride, images_offset=images_offset)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--frames", type=Path, required=True, help="directory of c<cut>-<index>.ppm frames")
    ap.add_argument("--scene", type=int, required=True)
    ap.add_argument("--cuts", required=True, help="comma separated cut ids, in play order")
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--report", type=Path)
    ap.add_argument("--tex3ds", type=Path, required=True)
    ap.add_argument("--quality", default="high", choices=["low", "medium", "high"])
    ap.add_argument("--jobs", type=int, default=8)
    ap.add_argument("--dup-pixels", type=int, default=DUP_PIXELS)
    a = ap.parse_args(argv)
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)

        def encode(images):
            with ThreadPoolExecutor(a.jobs) as pool:
                return list(pool.map(lambda iv: tex3ds_etc1(a.tex3ds, iv[1], work, f"i{iv[0]:05d}", a.quality),
                                     enumerate(images)))
        try:
            blob, report = build(a.frames, a.scene, [int(c) for c in a.cuts.split(",")], encode, a.dup_pixels)
        except VideoError as e:
            print(f"cinematic_video: {e}", file=sys.stderr)
            return 1
    a.out.parent.mkdir(parents=True, exist_ok=True)
    a.out.write_bytes(blob)
    if a.report:
        a.report.write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps({k: v for k, v in report.items() if k != "clips"}))
    return 0


if __name__ == "__main__":
    sys.exit(main())

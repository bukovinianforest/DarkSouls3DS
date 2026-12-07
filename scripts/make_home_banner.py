#!/usr/bin/env python3
"""HOME Menu banner (.bnr) for the private CIA: the title screen's look on the banner card.

    tools/.venv/bin/python scripts/make_home_banner.py --template BNR --logo LOGO_PNG --game-dir DIR \
        --out banner.bnr [--preview banner.png]

The banner is a CBMD container holding an LZ11-compressed CGFX scene and a CWAV jingle. Like
N64to3DS's artwork.py, this keeps a working template's model and jingle and only replaces its
256x128 RGBA4 texture (PICA200 8x8 Morton tiles, top row first).

The texture follows the title screen (src/ui/title_screen.cpp): black background, the converted
title logo (title pack logo.png, from menu "Title"), and the name's "3DS" spaced like "D E M A K E"
in the original DSFont24, muted grey. Logo and font are derived game data: the banner stays local,
like the original icon.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import struct
import sys
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools" / "asset_converter"))
from dsconv.ui import ccm as ccmmod  # noqa: E402
from dsconv.ui.ui_textures import FONT_CCM, FONT_TPF, TextureSet  # noqa: E402

WIDTH, HEIGHT = 256, 128
MUTED = (180, 180, 180)  # title_screen.cpp `muted`
SUBTITLE = "3 D S"
_BAYER4 = ((0, 8, 2, 10), (12, 4, 14, 6), (3, 11, 1, 9), (15, 7, 13, 5))


# ------------------------------------------------------------------------------------------ texture

def rounded_card(x0: float, y0: float, x1: float, y1: float, radius: float, supersample: int = 4) -> np.ndarray:
    """Coverage (0..1) of a rounded rectangle on the banner grid."""
    s = supersample
    ys, xs = np.mgrid[0:HEIGHT * s, 0:WIDTH * s]
    px, py = (xs + 0.5) / s, (ys + 0.5) / s
    dx = np.maximum(np.maximum(x0 + radius - px, px - (x1 - radius)), 0)
    dy = np.maximum(np.maximum(y0 + radius - py, py - (y1 - radius)), 0)
    inside = (px >= x0) & (px <= x1) & (py >= y0) & (py <= y1) & (dx * dx + dy * dy <= radius * radius)
    return inside.reshape(HEIGHT, s, WIDTH, s).mean(axis=(1, 3))


def font_glyphs(game_dir: Path, text: str, line_height: int) -> list[tuple[np.ndarray | None, int, int]]:
    """(alpha mask, left, advance) per character, from DSFont24 as ui_extract.fonts resamples it."""
    table = ccmmod.load(game_dir / FONT_CCM)
    pages = TextureSet(game_dir, (FONT_TPF,))
    names = ccmmod.page_texture_names(table.page_count)
    stems = {n.split("_")[-1]: n for n in pages.names()}
    k = line_height / table.line_height
    out = []
    for ch in text:
        g = table.glyph(ord(ch))
        if g is None:
            raise ValueError(f"DSFont24 has no glyph for {ch!r}")
        advance = round(g.advance * k)
        if ch == " " or g.width <= 0:
            out.append((None, 0, advance))
            continue
        tex = pages.get(stems.get(names[g.page], names[g.page]))
        x0, y0 = round(g.u0 * tex.width), round(g.v0 * tex.height)
        x1, y1 = round(g.u1 * tex.width), round(g.v1 * tex.height)
        cell = Image.fromarray(np.ascontiguousarray(tex.rgba[y0:y1, x0:x1]))
        cell = cell.resize((max(1, round(cell.width * k)), line_height), Image.LANCZOS)
        out.append((np.asarray(cell, dtype=np.float32)[..., 3] / 255.0, round(g.left * k), advance))
    return out


def compose(logo_png: Path, game_dir: Path) -> np.ndarray:
    rgb = np.zeros((HEIGHT, WIDTH, 3), np.float32)
    alpha = rounded_card(4, 6, WIDTH - 4, HEIGHT - 6, 12)
    inner = rounded_card(5.5, 7.5, WIDTH - 5.5, HEIGHT - 7.5, 10.5)
    rim = np.clip(alpha - inner, 0, 1) * 0.45
    rgb += rim[..., None] * np.array(MUTED, np.float32)

    logo = Image.open(logo_png).convert("RGBA")
    logo = logo.crop(logo.getbbox())
    w = 224
    logo = logo.resize((w, round(logo.height * w / logo.width)), Image.LANCZOS)
    lx, ly = (WIDTH - logo.width) // 2, 34
    la = np.asarray(logo, np.float32)
    region = rgb[ly:ly + logo.height, lx:lx + logo.width]
    a = la[..., 3:4] / 255.0
    region[:] = region * (1 - a) + la[..., :3] * a  # logo.png is premultiplied over black

    glyphs = font_glyphs(game_dir, SUBTITLE, 15)
    width = sum(adv for _, _, adv in glyphs)
    x, y = (WIDTH - width) // 2, ly + logo.height + 12
    for mask, left, adv in glyphs:
        if mask is not None:
            h, gw = mask.shape
            gx = x + left
            region = rgb[y:y + h, gx:gx + gw]
            region[:] = region * (1 - mask[..., None]) + np.array(MUTED, np.float32) * mask[..., None]
        x += adv
    out = np.zeros((HEIGHT, WIDTH, 4), np.uint8)
    out[..., :3] = np.clip(rgb + 0.5, 0, 255).astype(np.uint8)
    out[..., 3] = np.clip(alpha * 255 + 0.5, 0, 255).astype(np.uint8)
    return out


# ------------------------------------------------------------------------------------------ CBMD

def lz11_decompress(source: bytes) -> bytes:
    if not source or source[0] != 0x11:
        raise ValueError("not LZ11 data")
    size, pos = source[1] | (source[2] << 8) | (source[3] << 16), 4
    if size == 0:
        size, pos = struct.unpack_from("<I", source, 4)[0], 8
    out = bytearray()
    while len(out) < size:
        flags = source[pos]
        pos += 1
        for bit in range(8):
            if len(out) >= size:
                break
            if not flags & (0x80 >> bit):
                out.append(source[pos])
                pos += 1
                continue
            first = source[pos]
            indicator = first >> 4
            if indicator == 0:
                length = (((first & 0xF) << 4) | (source[pos + 1] >> 4)) + 0x11
                distance = (((source[pos + 1] & 0xF) << 8) | source[pos + 2]) + 1
                pos += 3
            elif indicator == 1:
                length = (((first & 0xF) << 12) | (source[pos + 1] << 4) | (source[pos + 2] >> 4)) + 0x111
                distance = (((source[pos + 2] & 0xF) << 8) | source[pos + 3]) + 1
                pos += 4
            else:
                length = indicator + 1
                distance = (((first & 0xF) << 8) | source[pos + 1]) + 1
                pos += 2
            if distance > len(out):
                raise ValueError("LZ11 back-reference before the start of the data")
            for _ in range(length):
                out.append(out[-distance])
    return bytes(out[:size])


def lz11_compress(data: bytes) -> bytes:
    size = len(data)
    if size >= 1 << 24:
        raise ValueError("LZ11 data too large")
    out = bytearray((0x11, size & 0xFF, (size >> 8) & 0xFF, (size >> 16) & 0xFF))
    recent: dict[bytes, list[int]] = {}

    def remember(position: int) -> None:
        if position + 3 <= size:
            bucket = recent.setdefault(data[position:position + 3], [])
            bucket.append(position)
            if len(bucket) > 32:
                del bucket[:16]

    pos = 0
    while pos < size:
        flag_index = len(out)
        out.append(0)
        flags = 0
        for bit in range(8):
            if pos >= size:
                break
            best_length = best_distance = 0
            if pos + 3 <= size:
                limit = min(0x10110, size - pos)
                for candidate in reversed(recent.get(data[pos:pos + 3], ())):
                    distance = pos - candidate
                    if distance > 0x1000:
                        break
                    length = 3
                    while length < limit and data[candidate + length] == data[pos + length]:
                        length += 1
                    if length > best_length:
                        best_length, best_distance = length, distance
                        if length == limit:
                            break
            if best_length >= 3:
                d, length = best_distance - 1, best_length
                if length <= 0x10:
                    out += bytes((((length - 1) << 4) | (d >> 8), d & 0xFF))
                elif length <= 0x110:
                    value = length - 0x11
                    out += bytes((value >> 4, ((value & 0xF) << 4) | (d >> 8), d & 0xFF))
                else:
                    value = length - 0x111
                    out += bytes((0x10 | (value >> 12), (value >> 4) & 0xFF, ((value & 0xF) << 4) | (d >> 8), d & 0xFF))
                flags |= 0x80 >> bit
                for position in range(pos, pos + length):
                    remember(position)
                pos += length
            else:
                out.append(data[pos])
                remember(pos)
                pos += 1
        out[flag_index] = flags
    return bytes(out)


def _morton(x: int, y: int) -> int:
    value = 0
    for i in range(3):
        value |= ((x >> i) & 1) << (2 * i) | ((y >> i) & 1) << (2 * i + 1)
    return value


def encode_rgba4_tiled(rgba: np.ndarray) -> bytes:
    """PICA200 RGBA4 in 8x8 Morton tiles, top row first, ordered-dithered colour."""
    out = bytearray(WIDTH * HEIGHT * 2)
    for y in range(HEIGHT):
        for x in range(WIDTH):
            threshold = (_BAYER4[y & 3][x & 3] + 0.5) / 16.0
            r, g, b = (min(15, int(int(rgba[y, x, c]) * 15 / 255 + threshold)) for c in range(3))
            a = (int(rgba[y, x, 3]) * 15 + 127) // 255
            index = (((y // 8) * (WIDTH // 8) + x // 8) * 64 + _morton(x & 7, y & 7)) * 2
            struct.pack_into("<H", out, index, (r << 12) | (g << 8) | (b << 4) | a)
    return bytes(out)


def banner_texture_offset(cgfx: bytes) -> int:
    """Offset of the 256x128 RGBA4 image data in the template's CGFX."""
    position = cgfx.find(b"TXOB")
    while position >= 0:
        kind = struct.unpack_from("<I", cgfx, position - 4)[0]
        height, width = struct.unpack_from("<II", cgfx, position + 0x14)
        pica_format, data_size = struct.unpack_from("<I", cgfx, position + 0x30)[0], struct.unpack_from("<I", cgfx, position + 0x40)[0]
        relative = struct.unpack_from("<i", cgfx, position + 0x44)[0]
        if kind == 0x20000011 and (width, height) == (WIDTH, HEIGHT) and pica_format == 4 and data_size == WIDTH * HEIGHT * 2:
            data = position + 0x44 + relative
            if 0 < data and data + data_size <= len(cgfx):
                return data
        position = cgfx.find(b"TXOB", position + 4)
    raise ValueError("the banner template has no 256x128 RGBA4 texture")


def build_banner(template: bytes, rgba: np.ndarray) -> bytes:
    if template[:4] != b"CBMD":
        raise ValueError("the banner template is not a CBMD file")
    offsets = struct.unpack_from("<14I", template, 0x08)
    audio = struct.unpack_from("<I", template, 0x84)[0]
    if offsets[0] != 0x88 or any(offsets[1:]) or not 0x88 < audio < len(template):
        raise ValueError("unexpected banner template layout (several CGFX scenes or no audio)")
    cgfx = bytearray(lz11_decompress(template[0x88:audio]))
    data = banner_texture_offset(bytes(cgfx))
    cgfx[data:data + WIDTH * HEIGHT * 2] = encode_rgba4_tiled(rgba)
    compressed = lz11_compress(bytes(cgfx))
    if lz11_decompress(compressed) != bytes(cgfx):
        raise ValueError("LZ11 round trip failed")
    header = bytearray(template[:0x88])
    audio_offset = (0x88 + len(compressed) + 0x1F) & ~0x1F
    struct.pack_into("<I", header, 0x84, audio_offset)
    return bytes(header) + compressed + bytes(audio_offset - 0x88 - len(compressed)) + template[audio:]


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n", 1)[0])
    ap.add_argument("--template", type=Path, required=True, help="working CBMD banner (e.g. DaedalusX64 banner.bnr)")
    ap.add_argument("--logo", type=Path, required=True, help="title pack logo.png")
    ap.add_argument("--game-dir", type=Path, required=True, help="local game directory (DSFont24)")
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--preview", type=Path, help="write the 256x128 texture as PNG")
    args = ap.parse_args()
    rgba = compose(args.logo, args.game_dir)
    template = args.template.read_bytes()
    banner = build_banner(template, rgba)
    args.out.write_bytes(banner)
    if args.preview:
        Image.fromarray(rgba).save(args.preview)
    sha = lambda b: hashlib.sha256(b).hexdigest()  # noqa: E731
    print(json.dumps({"banner": str(args.out), "bytes": len(banner), "sha256": sha(banner),
                      "template_sha256": sha(template), "logo_sha256": sha(args.logo.read_bytes()),
                      "texture_rgba_sha256": sha(rgba.tobytes())}, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())

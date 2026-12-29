"""The closing credits: the game's own film of them as one tall picture that scrolls, and its music.

    python -m dsconv.credits --game-dir <DSR> --out <data root> [--ffmpeg <ffmpeg with a Bink decoder>]

movww/frpg_goodending.bik (1920x1080, 30 frames a second) fades the logo in and out and then moves the text up by four
rows a frame, without a change of its own. So the film is a strip: rows 1000 to 1003 of every frame, one under another. A
video of it would take hundreds of megabytes; the strip takes three. ui/credits/credits.cst holds it with the logo in one
palette (src/ui/credits_roll.h), ui/credits/credits.dsb the first sound track as a stream. The output holds game data and
stays local.
"""
from __future__ import annotations

import argparse
import json
import shutil
import struct
import subprocess
import zlib
from pathlib import Path

import numpy as np
from PIL import Image

FILM = "movww/frpg_goodending.bik"
WIDTH, HEIGHT, RATE = 1920, 1080, 30
BAND, STEP = 1000, 4                        # the rows the strip is read from, and the scroll of a frame
LEFT, SPAN = 110, 1480                      # the columns that hold text; they fill the screen's width
OUT_WIDTH, OUT_HEIGHT = 400, 240
LOGO_FRAME, LOGO_FULL, LOGO_LEAVES, LOGO_GONE = 150, 130, 180, 310      # frames
LOGO_ROWS = (360, 740)                      # rows of the film the logo lies in
HEADER = struct.Struct("<4sHHIIIIIffffffII")  # credits_roll.h Header
MAGIC, VERSION = b"DSCR", 1


def frames(ffmpeg: str, film: Path, crop: str, *options: str) -> np.ndarray:
    raw = subprocess.run([ffmpeg, "-v", "error", *options, "-i", str(film), "-vf", f"{crop},format=rgb24", "-f", "rawvideo", "-"],
                         check=True, capture_output=True).stdout
    return np.frombuffer(raw, np.uint8)


def join(band: np.ndarray) -> np.ndarray:
    """The strip of a film whose rows move up by STEP a frame; `band`: (frames, 2 * STEP, width, 3)."""
    now, then = band[:-1, STEP:].astype(np.int16), band[1:, :STEP].astype(np.int16)
    off = np.abs(now - then).mean(axis=(1, 2, 3))
    if off.max() > 6:
        raise ValueError(f"the credits do not scroll evenly: frame {int(off.argmax())}")
    return band[:, :STEP].reshape(-1, band.shape[2], 3)


def rgb565(palette: np.ndarray) -> np.ndarray:
    """Greys stay grey: green has one bit more than red and blue."""
    r, g, b = (palette[:, k].astype(np.uint32) for k in range(3))
    r5, g6, b5 = (r * 31 + 127) // 255, (g * 63 + 127) // 255, (b * 31 + 127) // 255
    grey = np.abs(palette.astype(np.int16) - palette[:, :1]).max(axis=1) < 10
    g6 = np.where(grey, r5 * 63 // 31, g6)
    b5 = np.where(grey, r5, b5)
    return (r5 << 11 | g6 << 5 | b5).astype("<u2")


def pack(strip: Image.Image, logo: Image.Image, scale: float, count: int) -> bytes:
    both = Image.new("RGB", (OUT_WIDTH, strip.height + logo.height))
    both.paste(logo, (0, 0))
    both.paste(strip, (0, logo.height))
    small = both.quantize(255, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    colours = np.frombuffer(bytes(small.getpalette()), np.uint8).reshape(-1, 3)
    palette = np.zeros((256, 3), np.uint8)
    palette[1:1 + len(colours)] = colours[:255]         # 0: nothing is there
    pixels = np.asarray(small) + 1
    pixels[np.asarray(both).max(axis=2) < 12] = 0
    top = (HEIGHT - OUT_HEIGHT * scale) / 2             # the screen shows the middle of the film's picture
    logo_top = (OUT_HEIGHT - logo.height) // 2
    body = rgb565(palette).tobytes() + pixels.astype(np.uint8).tobytes()
    return HEADER.pack(MAGIC, VERSION, OUT_WIDTH, strip.height, logo.height, logo_top, len(body), 0,
                       count / RATE, STEP * RATE / scale, (top - BAND) / scale,
                       LOGO_FULL / RATE, LOGO_LEAVES / RATE, LOGO_GONE / RATE, zlib.crc32(body), 0) + body


def picture(ffmpeg: str, film: Path) -> bytes:
    band = frames(ffmpeg, film, f"crop={WIDTH}:{2 * STEP}:0:{BAND}").reshape(-1, 2 * STEP, WIDTH, 3)
    scale = SPAN / OUT_WIDTH
    strip = join(band)
    inked = np.flatnonzero((strip.max(axis=2) > 40).sum(axis=0) > 3)
    if inked[0] < LEFT or inked[-1] >= LEFT + SPAN:
        raise ValueError(f"credits text outside the columns kept: {inked[0]}..{inked[-1]}")
    strip = Image.fromarray(strip[:, LEFT:LEFT + SPAN]).resize((OUT_WIDTH, round(len(strip) / scale)), Image.LANCZOS)
    first, last = LOGO_ROWS
    logo = frames(ffmpeg, film, f"select=eq(n\\,{LOGO_FRAME}),crop={WIDTH}:{last - first}:0:{first}", "-t", "6")
    logo = Image.fromarray(logo[:WIDTH * (last - first) * 3].reshape(last - first, WIDTH, 3))
    logo = logo.resize((OUT_WIDTH, round((last - first) * OUT_WIDTH / WIDTH)), Image.LANCZOS)
    return pack(strip, logo, scale, len(band))


def music(ffmpeg: str, film: Path, out: Path, cache: Path | None) -> dict:
    from . import ambience as AM, sound as SD
    raw = subprocess.run([ffmpeg, "-v", "error", "-i", str(film), "-map", "0:a:0", "-ac", "2", "-ar", str(SD.SAMPLE_RATE),
                          "-f", "s16le", "-"], check=True, capture_output=True).stdout
    pcm = np.frombuffer(raw, "<i2").reshape(-1, 2)
    emitter = (1, 0, AM.SHAPE_POINT, np.zeros(3), np.zeros(3), np.eye(3), 1.0, 0.0, 0.0, "credits")
    return AM.write_streams(out, [emitter], [("credits", len(pcm), AM.encode_stream(pcm, cache))])


def convert(game: Path, out: Path, ffmpeg: str, cache: Path | None = None) -> dict:
    folder = out / "ui" / "credits"
    folder.mkdir(parents=True, exist_ok=True)
    data = picture(ffmpeg, game / FILM)
    (folder / "credits.cst").write_bytes(data)
    sound = music(ffmpeg, game / FILM, folder / "credits.dsb", cache)
    return {"picture_bytes": len(data), "rows": HEADER.unpack_from(data)[3], "seconds": sound["seconds"], "music_bytes": sound["data_bytes"]}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--game-dir", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--ffmpeg", default=shutil.which("ffmpeg"))
    parser.add_argument("--cache", type=Path)
    args = parser.parse_args()
    if not args.ffmpeg:
        parser.error("the credits need ffmpeg: give --ffmpeg")
    print(json.dumps(convert(args.game_dir, args.out, args.ffmpeg, args.cache)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

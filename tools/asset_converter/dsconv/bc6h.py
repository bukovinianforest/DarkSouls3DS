"""BC6H (unsigned) blocks -> float RGB.

texture2ddecoder gives 8 bits per channel and clips everything above 1.0; the numbered light cubes reach several times
that (mean 1.8 in Blighttown), so characters would come out far too dark.
"""
from __future__ import annotations

import struct

import numpy as np

# mode -> (endpoints are deltas, two subsets, endpoint bits, delta bits (r, g, b), layout). The layout lists the block's
# bits after the mode field in stream order: "rw0-9" = bits 0..9 of red endpoint w; d = the partition number.
_MODES = {
    0b00: (1, 1, 10, (5, 5, 5),
        "gy4 by4 bz4 rw0-9 gw0-9 bw0-9 rx0-4 gz4 gy0-3 gx0-4 bz0 gz0-3 bx0-4 bz1 by0-3 ry0-4 bz2 rz0-4 "
        "bz3 d0-4"),
    0b01: (1, 1, 7, (6, 6, 6),
        "gy5 gz4 gz5 rw0-6 bz0 bz1 by4 gw0-6 by5 bz2 gy4 bw0-6 bz3 bz5 bz4 rx0-5 gy0-3 gx0-5 gz0-3 bx0-5 "
        "by0-3 ry0-5 rz0-5 d0-4"),
    0b00010: (1, 1, 11, (5, 4, 4),
        "rw0-9 gw0-9 bw0-9 rx0-4 rw10 gy0-3 gx0-3 gw10 bz0 gz0-3 bx0-3 bw10 bz1 by0-3 ry0-4 bz2 rz0-4 bz3 "
        "d0-4"),
    0b00110: (1, 1, 11, (4, 5, 4),
        "rw0-9 gw0-9 bw0-9 rx0-3 rw10 gz4 gy0-3 gx0-4 gw10 gz0-3 bx0-3 bw10 bz1 by0-3 ry0-3 bz0 bz2 rz0-3 "
        "gy4 bz3 d0-4"),
    0b01010: (1, 1, 11, (4, 4, 5),
        "rw0-9 gw0-9 bw0-9 rx0-3 rw10 by4 gy0-3 gx0-3 gw10 bz0 gz0-3 bx0-4 bw10 by0-3 ry0-3 bz1 bz2 rz0-3 "
        "bz4 bz3 d0-4"),
    0b01110: (1, 1, 9, (5, 5, 5),
        "rw0-8 by4 gw0-8 gy4 bw0-8 bz4 rx0-4 gz4 gy0-3 gx0-4 bz0 gz0-3 bx0-4 bz1 by0-3 ry0-4 bz2 rz0-4 "
        "bz3 d0-4"),
    0b10010: (1, 1, 8, (6, 5, 5),
        "rw0-7 gz4 by4 gw0-7 bz2 gy4 bw0-7 bz3 bz4 rx0-5 gy0-3 gx0-4 bz0 gz0-3 bx0-4 bz1 by0-3 ry0-5 "
        "rz0-5 d0-4"),
    0b10110: (1, 1, 8, (5, 6, 5),
        "rw0-7 bz0 by4 gw0-7 gy5 gy4 bw0-7 gz5 bz4 rx0-4 gz4 gy0-3 gx0-5 gz0-3 bx0-4 bz1 by0-3 ry0-4 bz2 "
        "rz0-4 bz3 d0-4"),
    0b11010: (1, 1, 8, (5, 5, 6),
        "rw0-7 bz1 by4 gw0-7 by5 gy4 bw0-7 bz5 bz4 rx0-4 gz4 gy0-3 gx0-4 bz0 gz0-3 bx0-5 by0-3 ry0-4 bz2 "
        "rz0-4 bz3 d0-4"),
    0b11110: (0, 1, 6, (6, 6, 6),
        "rw0-5 gz4 bz0 bz1 by4 gw0-5 gy5 by5 bz2 gy4 bw0-5 gz5 bz3 bz5 bz4 rx0-5 gy0-3 gx0-5 gz0-3 bx0-5 "
        "by0-3 ry0-5 rz0-5 d0-4"),
    0b00011: (0, 0, 10, (10, 10, 10),
        "rw0-9 gw0-9 bw0-9 rx0-9 gx0-9 bx0-9"),
    0b00111: (1, 0, 11, (9, 9, 9),
        "rw0-9 gw0-9 bw0-9 rx0-8 rw10 gx0-8 gw10 bx0-8 bw10"),
    0b01011: (1, 0, 12, (8, 8, 8),
        "rw0-9 gw0-9 bw0-9 rx0-7 rw11 rw10 gx0-7 gw11 gw10 bx0-7 bw11 bw10"),
    0b01111: (1, 0, 16, (4, 4, 4),
        "rw0-9 gw0-9 bw0-9 rx0-3 rw15 rw14 rw13 rw12 rw11 rw10 gx0-3 gw15 gw14 gw13 gw12 gw11 gw10 bx0-3 "
        "bw15 bw14 bw13 bw12 bw11 bw10"),
}
_PARTITIONS = [0xcccc, 0x8888, 0xeeee, 0xecc8, 0xc880, 0xfeec, 0xfec8, 0xec80, 0xc800, 0xffec, 0xfe80, 0xe800, 0xffe8,
               0xff00, 0xfff0, 0xf000, 0xf710, 0x008e, 0x7100, 0x08ce, 0x008c, 0x7310, 0x3100, 0x8cce, 0x088c, 0x3110,
               0x6666, 0x366c, 0x17e8, 0x0ff0, 0x718e, 0x399c]
_ANCHORS = [15] * 16 + [15, 2, 8, 2, 2, 8, 8, 15, 2, 8, 2, 2, 8, 8, 2, 2]      # the second subset's short index
_WEIGHTS = {3: [0, 9, 18, 27, 37, 46, 55, 64], 4: [0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64]}


def _fields(layout: str) -> list[tuple]:
    out = []
    for word in layout.split():
        if word[0] == "d":
            out += [("d", 0, i) for i in range(5)]
            continue
        first, _, last = word[2:].partition("-")
        out += [(word[0], "wxyz".index(word[1]), i) for i in range(int(first), int(last or first) + 1)]
    return out


_MODES = {k: (*v[:4], _fields(v[4])) for k, v in _MODES.items()}


def _unquantise(v: int, bits: int) -> int:
    if bits >= 15 or v == 0:
        return v
    return 0xffff if v == (1 << bits) - 1 else ((v << 16) + 0x8000) >> bits


def decode_block(block: bytes) -> np.ndarray:
    """(16, 3) half floats as uint16, row by row."""
    v = int.from_bytes(block, "little")
    mode, at = (v & 3, 2) if v & 3 < 2 else (v & 31, 5)
    out = np.zeros((16, 3), np.uint16)
    if mode not in _MODES:
        return out                                                              # reserved modes are black
    delta, split, bits, delta_bits, fields = _MODES[mode]
    ends, partition = {c: [0, 0, 0, 0] for c in "rgb"}, 0
    for c, i, bit in fields:
        x = v >> at & 1
        at += 1
        if c == "d":
            partition |= x << bit
        else:
            ends[c][i] |= x << bit
    mask, colour = (1 << bits) - 1, []
    for c, n in zip("rgb", delta_bits):
        w, *rest = ends[c]
        if delta:
            rest = [w + (q - (1 << n) if q >> (n - 1) & 1 else q) & mask for q in rest]
        colour.append([_unquantise(q, bits) for q in (w, *rest)])
    index_bits = 3 if split else 4
    for i in range(16):
        subset = _PARTITIONS[partition] >> i & 1 if split else 0
        n = index_bits - (i == 0 or (split and i == _ANCHORS[partition]))
        k = _WEIGHTS[index_bits][v >> at & ((1 << n) - 1)]
        at += n
        for c in range(3):
            a, b = colour[c][2 * subset], colour[c][2 * subset + 1]
            out[i, c] = ((a * (64 - k) + b * k + 32 >> 6) * 31) >> 6
    return out


def decode(data: bytes, width: int, height: int) -> np.ndarray:
    """(height, width, 3) float32."""
    out = np.zeros((height, width, 3), np.uint16)
    across = (width + 3) // 4
    for i in range(across * ((height + 3) // 4)):
        y, x = divmod(i, across)
        part = out[4 * y:4 * y + 4, 4 * x:4 * x + 4]
        part[:] = decode_block(data[16 * i:16 * i + 16]).reshape(4, 4, 3)[:part.shape[0], :part.shape[1]]
    return out.view(np.float16).astype(np.float32)


def decode_cube(dds: bytes, first_mip: int = 0) -> list[list[np.ndarray]]:
    """mip levels from `first_mip` on, each the faces +X -X +Y -Y +Z -Z (h, w, 3) float32 RGB."""
    height, width = struct.unpack_from("<II", dds, 12)
    mips = max(1, struct.unpack_from("<I", dds, 28)[0])
    if dds[84:88] != b"DX10" or struct.unpack_from("<I", dds, 128)[0] not in (94, 95):
        raise ValueError("expected an unsigned BC6H DX10 cube map")
    levels: list[list[np.ndarray]] = [[] for _ in range(max(1, mips - first_mip))]
    first_mip = mips - len(levels)
    at = 148
    for _face in range(6):
        w, h = width, height
        for level in range(mips):
            size = ((w + 3) // 4) * ((h + 3) // 4) * 16
            if level >= first_mip:
                levels[level - first_mip].append(decode(dds[at:at + size], w, h))
            at += size
            w, h = max(1, w // 2), max(1, h // 2)
    return levels

"""Menu and font textures of the original game, decoded to RGBA (first mip only).

Sources (all read-only, under the game directory given on the command line):

- `menu/menu_0..5.tpf.dcx`: the textures `menu/menu.drb` refers to by name (TEXI);
- `menu/ENGLISH/menu_local.tpf.dcx`: English versions of the textures that carry text (they replace
  the copies in menu_N);
- `font/english/DSFont24.tpf.dcx`: the glyph pages of the menu font.

`menu.drb` addresses texels in the PTDE texture size. DSR's menu textures are twice that size in both
directions; `drb_scale()` returns the factor found by comparing the two (every sprite rectangle in
menu.drb fits in the top-left half of its DSR texture).
"""
from __future__ import annotations

import struct
from dataclasses import dataclass
from pathlib import Path

import numpy as np
import texture2ddecoder as t2d
from PIL import Image

MENU_TPFS = tuple(f"menu/menu_{i}.tpf.dcx" for i in range(6))
MENU_LOCAL_TPF = "menu/ENGLISH/menu_local.tpf.dcx"
FONT_TPF = "font/english/DSFont24.tpf.dcx"
FONT_CCM = "font/english/DSFont24.ccm.dcx"
MENU_DRB = "menu/menu.drb"


class TextureError(ValueError):
    pass


def _decode_dxt3(raw: bytes, w: int, h: int) -> np.ndarray:
    bw, bh = (w + 3) // 4, (h + 3) // 4
    b = np.frombuffer(raw, np.uint8)[: bw * bh * 16].reshape(bh * bw, 16)
    alpha = b[:, :8].copy().view("<u8")[:, 0]
    a = ((alpha[:, None] >> (4 * np.arange(16, dtype=np.uint64))) & 0xF).astype(np.uint8) * 17
    c = b[:, 8:].copy()
    c0 = c[:, 0:2].view("<u2")[:, 0].astype(np.int32)
    c1 = c[:, 2:4].view("<u2")[:, 0].astype(np.int32)
    idx = c[:, 4:8].view("<u4")[:, 0]

    def rgb(v):
        return np.stack([((v >> 11) & 31) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31], -1)

    p0, p1 = rgb(c0), rgb(c1)
    pal = np.stack([p0, p1, (2 * p0 + p1) // 3, (p0 + 2 * p1) // 3], 1)  # DXT3 colour is always 4-colour
    sel = ((idx[:, None] >> (2 * np.arange(16, dtype=np.uint32))) & 3).astype(np.int64)
    px = np.take_along_axis(pal, sel[:, :, None].repeat(3, 2), 1).astype(np.uint8)
    rgba = np.concatenate([px, a[:, :, None]], -1).reshape(bh, bw, 4, 4, 4)
    return rgba.transpose(0, 2, 1, 3, 4).reshape(bh * 4, bw * 4, 4)[:h, :w]


@dataclass
class DdsInfo:
    width: int
    height: int
    fourcc: str
    mips: int


def dds_info(data: bytes) -> DdsInfo:
    if data[:4] != b"DDS ":
        raise TextureError("not a DDS")
    h, w = struct.unpack_from("<II", data, 12)
    mips = struct.unpack_from("<I", data, 28)[0]
    return DdsInfo(w, h, data[84:88].decode("latin1"), max(1, mips))


def decode_dds(data: bytes) -> np.ndarray:
    """First mip of a DXT1/DXT3/DXT5 DDS as an (h, w, 4) uint8 RGBA array."""
    info = dds_info(data)
    w, h = info.width, info.height
    bpb = 8 if info.fourcc == "DXT1" else 16
    size = max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * bpb
    raw = data[128:128 + size]
    if len(raw) < size:
        raise TextureError("DDS data truncated")
    if info.fourcc == "DXT3":
        return np.ascontiguousarray(_decode_dxt3(raw, w, h))
    if info.fourcc == "DXT1":
        bgra = t2d.decode_bc1(raw, w, h)
    elif info.fourcc == "DXT5":
        bgra = t2d.decode_bc3(raw, w, h)
    else:
        raise TextureError(f"unsupported DDS format {info.fourcc!r}")
    return np.frombuffer(bgra, np.uint8).reshape(h, w, 4)[:, :, [2, 1, 0, 3]].copy()


@dataclass
class SourceTexture:
    name: str
    tpf: str            # path relative to the game directory
    width: int
    height: int
    fourcc: str
    rgba: np.ndarray

    def image(self) -> Image.Image:
        return Image.fromarray(self.rgba, "RGBA")


class TextureSet:
    """Lazily decoded textures by name. English localised copies win over menu_N copies."""

    def __init__(self, game_dir: Path, tpfs: tuple[str, ...] = MENU_TPFS + (MENU_LOCAL_TPF,)):
        from soulstruct.containers import TPF
        self.game_dir = Path(game_dir)
        self._where: dict[str, tuple[str, object]] = {}
        self.missing_tpfs: list[str] = []
        for rel in tpfs:  # later entries replace earlier ones: menu_local last
            p = self.game_dir / rel
            if not p.exists():
                self.missing_tpfs.append(rel)
                continue
            for tex in TPF.from_path(p).textures:
                self._where[tex.stem] = (rel, tex)
        self._cache: dict[str, SourceTexture] = {}

    def names(self) -> list[str]:
        return sorted(self._where)

    def has(self, name: str) -> bool:
        return name in self._where

    def get(self, name: str) -> SourceTexture:
        if name not in self._cache:
            if name not in self._where:
                raise TextureError(f"texture {name!r} not found in {', '.join(MENU_TPFS)} / {MENU_LOCAL_TPF}")
            rel, tex = self._where[name]
            info = dds_info(tex.data)
            self._cache[name] = SourceTexture(name, rel, info.width, info.height, info.fourcc, decode_dds(tex.data))
        return self._cache[name]


def drb_scale(drb_extent: tuple[int, int], texture: SourceTexture) -> int:
    """menu.drb texel coordinates -> DSR texel coordinates. 2 when every rectangle fits in the PTDE
    size (half the DSR size), else 1."""
    ex, ey = drb_extent
    if ex <= texture.width // 2 + 4 and ey <= texture.height // 2 + 4:
        return 2
    return 1

"""Atlas building for the UI skin: resampling, packing with extruded padding, PICA200 pixel formats and
tiling, and the quality measures used to choose a format.

Everything here is deterministic: the same images in give the same bytes out (stable sort keys, no
hashing of unordered containers, integer rounding).

Tiling matches the runtime's `tiledOffset8` (src/ui/ui_icons.cpp): 8x8 tiles, Morton order inside a
tile, image row 0 in memory row 0, sampled with v = 1 - y / height. The order was checked on Azahar
for the existing UI atlas; flipping it samples the atlas upside down (the bug fixed there).
"""
from __future__ import annotations

from dataclasses import dataclass

import numpy as np
from PIL import Image

from .. import formats

# Formats the runtime can upload (GPU_TEXCOLOR values) and their bytes per texel.
FORMATS = {
    "RGBA5551": (formats.GPU_RGBA5551, 2),
    "RGB565": (formats.GPU_RGB565, 2),
    "RGBA4": (formats.GPU_RGBA4, 2),
    "LA8": (formats.GPU_LA8, 2),
    "LA4": (formats.GPU_LA4, 1),
    "ETC1": (formats.GPU_ETC1, 0),  # 4 bits per texel; encoded by tex3ds (ui_convert.tex3ds_encode)
}


class AtlasError(ValueError):
    pass


# --- resampling --------------------------------------------------------------------------------

def resample(rgba: np.ndarray, size: tuple[int, int]) -> np.ndarray:
    """Area-filtered resize of an (h, w, 4) uint8 image in premultiplied alpha, so transparent texels
    do not darken the edges. Returns uint8 RGBA (straight alpha)."""
    w, h = max(1, int(size[0])), max(1, int(size[1]))
    if rgba.shape[1] == w and rgba.shape[0] == h:
        return rgba.copy()
    f = rgba.astype(np.float32) / 255.0
    pm = np.concatenate([f[..., :3] * f[..., 3:4], f[..., 3:4]], -1)
    chans = []
    for c in range(4):
        im = Image.fromarray(pm[..., c], "F")
        filt = Image.BOX if w <= rgba.shape[1] and h <= rgba.shape[0] else Image.BILINEAR
        chans.append(np.asarray(im.resize((w, h), filt), np.float32))
    out = np.clip(np.stack(chans, -1), 0.0, 1.0)
    a = out[..., 3:4]
    rgb = np.where(a > 1e-6, out[..., :3] / np.maximum(a, 1e-6), 0.0)
    return (np.concatenate([np.clip(rgb, 0, 1), a], -1) * 255.0 + 0.5).astype(np.uint8)


def extrude(rgba: np.ndarray, pad: int) -> np.ndarray:
    """The image with `pad` texels on every side copied from its edge texels (no bleeding of other
    sprites under bilinear filtering; transparent edges stay transparent)."""
    if pad <= 0:
        return rgba
    return np.pad(rgba, ((pad, pad), (pad, pad), (0, 0)), mode="edge")


# --- packing -----------------------------------------------------------------------------------

@dataclass
class PackItem:
    key: str
    width: int   # without padding
    height: int
    x: int = -1  # top-left of the sprite itself (inside its padding)
    y: int = -1


def pack(items: list[PackItem], page_w: int, page_h: int, pad: int) -> bool:
    """Retain accepted shelf layouts; try free rectangles only when both shelves fail."""
    order = sorted(items, key=lambda i: (-(i.height + 2 * pad), -(i.width + 2 * pad), i.key))
    x = y = shelf = 0
    for it in order:
        w, h = it.width + 2 * pad, it.height + 2 * pad
        if w > page_w or h > page_h:
            return False
        if x + w > page_w:
            x, y, shelf = 0, y + shelf, 0
        if y + h > page_h:
            # Reuse gaps in older shelves before asking the caller for a larger page.
            # The Asylum soul icon exposes next-fit fragmentation with room still free.
            return (_pack_existing_shelves(order, page_w, page_h, pad) or
                    _pack_free_rectangles(items, page_w, page_h, pad))
        it.x, it.y = x + pad, y + pad
        x += w
        shelf = max(shelf, h)
    return True


def _pack_free_rectangles(items: list[PackItem], page_w: int, page_h: int, pad: int, reserved=()) -> bool:
    """Offline MaxRects short-side fit, no rotation/resampling or padding changes.

    Old shelf packing can strand space between shelves. Use bounded deterministic
    orderings to fit additional source icons in the same Old 3DS texture budget.
    Pillow/the existing dependencies supply no rectangle packer; no runtime code or
    external dependency is needed for this integer-only fallback.
    """
    def contains(a, b):
        x, y, w, h = a
        bx, by, bw, bh = b
        return x <= bx and y <= by and bx + bw <= x + w and by + bh <= y + h

    def subtract(free, rect):
        x, y, w, h = rect
        remaining = []
        for rx, ry, rw, rh in free:
            if x >= rx + rw or x + w <= rx or y >= ry + rh or y + h <= ry:
                remaining.append((rx, ry, rw, rh))
                continue
            if x > rx: remaining.append((rx, ry, x - rx, rh))
            if x + w < rx + rw: remaining.append((x + w, ry, rx + rw - x - w, rh))
            if y > ry: remaining.append((rx, ry, rw, y - ry))
            if y + h < ry + rh: remaining.append((rx, y + h, rw, ry + rh - y - h))
        unique = sorted(set(remaining))
        return [r for r in unique if not any(other != r and contains(other, r) for other in unique)]

    initial = [(0, 0, page_w, page_h)]
    for rect in reserved:
        if rect[2] <= 0 or rect[3] <= 0 or not contains((0,0,page_w,page_h),rect):
            raise AtlasError('reserved sprite rectangle escaped page bounds')
        initial = subtract(initial, rect)

    orders = (
        sorted(items, key=lambda i: (-max(i.width, i.height), -i.width * i.height, i.key)),
        sorted(items, key=lambda i: (-i.width * i.height, -i.height, -i.width, i.key)),
    )
    for order in orders:
        free = list(initial)
        placed = []
        for item in order:
            w, h = item.width + 2 * pad, item.height + 2 * pad
            candidates = [r for r in free if r[2] >= w and r[3] >= h]
            if not candidates:
                break
            x, y, _, _ = min(candidates, key=lambda r:
                (min(r[2] - w, r[3] - h), max(r[2] - w, r[3] - h), r[1], r[0], r[2], r[3]))
            occupied = (x, y, w, h)
            free = subtract(free, occupied)
            placed.append((item, occupied))
        else:
            # Validate padded rectangles before exposing coordinates to the asset writer.
            for n, (item, rect) in enumerate(placed):
                if not contains((0, 0, page_w, page_h), rect):
                    raise AtlasError("free-rectangle packing escaped page bounds")
                x, y, w, h = rect
                if any(x < a + aw and x + w > a and y < b + bh and y + h > b
                       for _, (a, b, aw, bh) in placed[:n]):
                    raise AtlasError("free-rectangle packing overlapped padded sprites")
            for item, (x, y, _, _) in placed:
                item.x, item.y = x + pad, y + pad
            return True
    return False


def pack_around(items: list[PackItem], page_w: int, page_h: int, pad: int, reserved) -> bool:
    """Keep existing padded sprite rectangles fixed; pack additions in their gaps."""
    return _pack_free_rectangles(items,page_w,page_h,pad,reserved)


def _pack_existing_shelves(order: list[PackItem], page_w: int, page_h: int, pad: int) -> bool:
    """Deterministic best-fit shelves; bounded offline fallback, same padding and page budget."""
    shelves = []  # [y, height, occupied width]
    bottom = 0
    for item in order:
        w, h = item.width + 2 * pad, item.height + 2 * pad
        if w > page_w or h > page_h:
            return False
        candidates = [s for s in shelves if h <= s[1] and s[2] + w <= page_w]
        if candidates:
            shelf = min(candidates, key=lambda s: (page_w - s[2] - w, s[0]))
        else:
            if bottom + h > page_h:
                return False
            shelf = [bottom,h,0]
            shelves.append(shelf)
            bottom += h
        item.x, item.y = shelf[2] + pad, shelf[0] + pad
        shelf[2] += w
    return True


def pack_smallest(items: list[PackItem], max_w: int, max_h: int, pad: int) -> tuple[int, int]:
    """The smallest power-of-two page (by area, then width) up to max_w x max_h that holds every item."""
    sizes = sorted(((w, h) for w in (8 << i for i in range(8)) for h in (8 << i for i in range(8))
                    if w <= max_w and h <= max_h), key=lambda s: (s[0] * s[1], s[0]))
    for w, h in sizes:
        if pack(items, w, h, pad):
            return w, h
    total = sum((i.width + 2 * pad) * (i.height + 2 * pad) for i in items)
    raise AtlasError(f"{len(items)} sprites ({total} texels with padding) do not fit in {max_w}x{max_h}")


def compose(items: list[PackItem], images: dict[str, np.ndarray], page_w: int, page_h: int, pad: int,
            background=(0, 0, 0, 0)) -> np.ndarray:
    page = np.zeros((page_h, page_w, 4), np.uint8)
    page[...] = background
    for it in items:
        img = extrude(images[it.key], pad)
        page[it.y - pad:it.y - pad + img.shape[0], it.x - pad:it.x - pad + img.shape[1]] = img
    return page


# --- pixel formats -----------------------------------------------------------------------------

def _q(v: np.ndarray, bits: int) -> np.ndarray:
    m = (1 << bits) - 1
    return (v.astype(np.uint32) * m + 127) // 255


def _e(v: np.ndarray, bits: int) -> np.ndarray:
    m = (1 << bits) - 1
    return (v.astype(np.uint32) * 255 + m // 2) // m


def luminance(rgba: np.ndarray) -> np.ndarray:
    r, g, b = (rgba[..., i].astype(np.uint32) for i in range(3))
    return ((r * 77 + g * 150 + b * 29 + 128) >> 8).astype(np.uint8)


def encode(rgba: np.ndarray, fmt: str) -> np.ndarray:
    """Linear (row-major) texels of an (h, w, 4) uint8 image in `fmt`: uint16 or uint8 array (h, w)."""
    r, g, b, a = (rgba[..., i] for i in range(4))
    if fmt == "RGBA4":
        return ((_q(r, 4) << 12) | (_q(g, 4) << 8) | (_q(b, 4) << 4) | _q(a, 4)).astype(np.uint16)
    if fmt == "RGB565":
        return ((_q(r, 5) << 11) | (_q(g, 6) << 5) | _q(b, 5)).astype(np.uint16)
    if fmt == "RGBA5551":
        return ((_q(r, 5) << 11) | (_q(g, 5) << 6) | (_q(b, 5) << 1) | (a >= 128)).astype(np.uint16)
    if fmt == "LA8":
        return ((luminance(rgba).astype(np.uint32) << 8) | a).astype(np.uint16)
    if fmt == "LA4":
        return ((_q(luminance(rgba), 4) << 4) | _q(a, 4)).astype(np.uint8)
    raise AtlasError(f"unknown format {fmt}")


def decode(texels: np.ndarray, fmt: str) -> np.ndarray:
    """Inverse of `encode` (what the GPU samples), as (h, w, 4) uint8 RGBA."""
    t = texels.astype(np.uint32)
    if fmt == "RGBA4":
        ch = [_e((t >> s) & 15, 4) for s in (12, 8, 4, 0)]
    elif fmt == "RGB565":
        ch = [_e(t >> 11, 5), _e((t >> 5) & 63, 6), _e(t & 31, 5), np.full_like(t, 255)]
    elif fmt == "RGBA5551":
        ch = [_e(t >> 11, 5), _e((t >> 6) & 31, 5), _e((t >> 1) & 31, 5), (t & 1) * 255]
    elif fmt == "LA8":
        ch = [t >> 8, t >> 8, t >> 8, t & 255]
    elif fmt == "LA4":
        l = _e(t >> 4, 4)
        ch = [l, l, l, _e(t & 15, 4)]
    else:
        raise AtlasError(f"unknown format {fmt}")
    return np.stack(ch, -1).astype(np.uint8)


# --- tiling ------------------------------------------------------------------------------------

_MX = np.array([0x00, 0x01, 0x04, 0x05, 0x10, 0x11, 0x14, 0x15], np.int64)
_MY = np.array([0x00, 0x02, 0x08, 0x0A, 0x20, 0x22, 0x28, 0x2A], np.int64)


def tiled_offsets(width: int, height: int) -> np.ndarray:
    """(h, w) array: texel index in tiled memory of image texel (x, y). Same formula as tiledOffset8."""
    if width % 8 or height % 8:
        raise AtlasError(f"texture size {width}x{height} is not a multiple of 8")
    y, x = np.mgrid[0:height, 0:width].astype(np.int64)
    return (y & ~7) * width + (x & ~7) * 8 + _MX[x & 7] + _MY[y & 7]


def tile(texels: np.ndarray) -> np.ndarray:
    h, w = texels.shape
    out = np.zeros(h * w, texels.dtype)
    out[tiled_offsets(w, h).ravel()] = texels.ravel()
    return out


def untile(flat: np.ndarray, width: int, height: int) -> np.ndarray:
    return flat[tiled_offsets(width, height)]


def texture_bytes(rgba: np.ndarray, fmt: str) -> bytes:
    """What the runtime copies into the C3D_Tex: encoded, tiled, little-endian."""
    t = tile(encode(rgba, fmt))
    return t.astype(t.dtype.newbyteorder("<")).tobytes()


# --- quality -----------------------------------------------------------------------------------

def psnr(reference: np.ndarray, test: np.ndarray, mask: np.ndarray | None = None) -> float:
    """PSNR (dB) over the visible result: both composited over mid grey with their own alpha, so
    errors in fully transparent texels do not count. `mask` (h, w bool): only those texels (e.g. the
    packed sprites, not the empty rest of a page)."""
    def over(img):
        f = img.astype(np.float64) / 255.0
        return f[..., :3] * f[..., 3:4] + 0.5 * (1 - f[..., 3:4])
    err = (over(reference) - over(test)) ** 2
    if mask is not None:
        if not mask.any():
            return 99.0
        err = err[mask]
    mse = float(np.mean(err))
    return 99.0 if mse <= 1e-12 else float(10 * np.log10(1.0 / mse))


def evaluate(rgba: np.ndarray, candidates=("RGBA4", "RGBA5551", "RGB565", "LA4", "LA8"),
             mask: np.ndarray | None = None) -> dict[str, float]:
    return {f: round(psnr(rgba, decode(encode(rgba, f), f), mask), 2) for f in candidates}

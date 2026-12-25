"""Texture extraction (TPF/DDS) and conversion to PICA200 textures via tex3ds.

Decoding: texture2ddecoder (BC1/BC3/BC5/BC6H/BC7). Output: ETC1 (4 bpp) or ETC1A4 (8 bpp) .t3x
with optional mipmaps; tex3ds also performs the Morton tiling the PICA200 expects.
Resolution is chosen per texture from the world-space density it actually needs (see `choose_size`).
"""
from __future__ import annotations

import hashlib
import io
import logging
import math
import shutil
import struct
import subprocess
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np
import texture2ddecoder as t2d
from PIL import Image
from soulstruct.containers import Binder, TPF

from . import formats as F
from .profiles import Profile

_LOG = logging.getLogger(__name__)
CONVERTER_TEXTURE_VERSION = 4
# ETC1A4 edge colour. tex3ds stores RGB 0 under 8-bit alpha 0 at every level, so bilinear samples at
# alpha-test and source-over edges pull towards black. For maps that only alpha-tested or alpha-blended
# materials sample, every 16-byte ETC1A4 unit keeps the production 4-bit alpha half (coverage identical
# at every mip level) and takes its ETC1 colour half from a second encoding of the same pixels, in which
# each invisible texel (tex3ds keeps alpha >> 4; 0 decodes as alpha 0) carries the RGB of the nearest
# visible texel and alpha is 255. The policy string is part of those textures' cache keys.
EDGE_FILL_POLICY = "etc1a4-edge-nearest-v1"
_EDGE_NEIGHBOURS = ((0, -1), (0, 1), (-1, 0), (1, 0), (-1, -1), (-1, 1), (1, -1), (1, 1))  # (dy, dx), ties

DXGI_BC1 = (70, 71, 72)
DXGI_BC3 = (76, 77, 78)
DXGI_BC5 = (82, 83, 84)
DXGI_BC6H = (94, 95, 96)
DXGI_BC7 = (97, 98, 99)


class TextureError(RuntimeError):
    pass


@dataclass
class TextureSource:
    name: str               # lower-case stem
    origin: str             # human-readable container path
    loader: object          # callable returning DDS bytes
    fingerprint: str        # identifies the source bytes for caching


def decode_dds(dds: bytes) -> tuple[np.ndarray, str]:
    """Decode mip 0 of a DDS file to an (h, w, 4) uint8 RGBA array (or float32 RGB for BC6H)."""
    if dds[:4] != b"DDS ":
        raise TextureError("not a DDS file")
    height, width = struct.unpack_from("<II", dds, 12)
    fourcc = dds[84:88]
    offset = 128
    if fourcc == b"DX10":
        dxgi = struct.unpack_from("<I", dds, 128)[0]
        offset = 148
    else:
        dxgi = {b"DXT1": 71, b"DXT3": 74, b"DXT5": 77, b"ATI2": 83, b"BC5U": 83}.get(fourcc)
        if dxgi is None:
            raise TextureError(f"unsupported DDS fourcc {fourcc!r}")
    bw, bh = max(1, (width + 3) // 4), max(1, (height + 3) // 4)
    if dxgi in DXGI_BC1:
        if len(dds) < offset + bw * bh * 8:
            raise TextureError("truncated BC1 pixels")
        raw, fmt = t2d.decode_bc1(dds[offset:offset + bw * bh * 8], width, height), "BC1"
    elif dxgi in DXGI_BC3:
        raw, fmt = t2d.decode_bc3(dds[offset:offset + bw * bh * 16], width, height), "BC3"
    elif dxgi in DXGI_BC5:
        raw, fmt = t2d.decode_bc5(dds[offset:offset + bw * bh * 16], width, height), "BC5"
    elif dxgi in DXGI_BC7:
        raw, fmt = t2d.decode_bc7(dds[offset:offset + bw * bh * 16], width, height), "BC7"
    elif dxgi in DXGI_BC6H:
        raise TextureError("BC6H must be decoded with decode_bc6h_faces")
    else:
        raise TextureError(f"unsupported DXGI format {dxgi}")
    bgra = np.frombuffer(raw, dtype=np.uint8).reshape(height, width, 4)
    rgba = bgra[..., [2, 1, 0, 3]].copy()
    if dxgi in DXGI_BC1:
        # texture2ddecoder's BC1 RGB decoder sets alpha=255 even for DXT1's
        # three-colour selector 3. Recover the source punch-through bit, never
        # infer transparency from black RGB (opaque black remains opaque).
        blocks = np.frombuffer(dds, dtype=np.dtype([('c0', '<u2'), ('c1', '<u2'), ('index', '<u4')]),
                               count=bw * bh, offset=offset).reshape(bh, bw)
        selectors = (blocks['index'][..., None] >> (np.arange(16, dtype=np.uint32) * 2)) & 3
        transparent = (blocks['c0'] <= blocks['c1'])[..., None] & (selectors == 3)
        alpha = (~transparent).astype(np.uint8).reshape(bh, bw, 4, 4).transpose(0, 2, 1, 3)
        rgba[:, :, 3] = alpha.reshape(bh * 4, bw * 4)[:height, :width] * 255
    return rgba, fmt


def _half_to_float(h: np.ndarray) -> np.ndarray:
    return h.view(np.float16).astype(np.float32)


def decode_bc6h_cubemap(dds: bytes) -> list[np.ndarray]:
    """Decode the 6 mip-0 faces of a BC6H cube map into float32 (h, w, 3) arrays (+X,-X,+Y,-Y,+Z,-Z)."""
    height, width = struct.unpack_from("<II", dds, 12)
    mips = max(1, struct.unpack_from("<I", dds, 28)[0])
    if dds[84:88] != b"DX10" or struct.unpack_from("<I", dds, 128)[0] not in DXGI_BC6H:
        raise TextureError("expected a BC6H DX10 cube map")
    signed = struct.unpack_from("<I", dds, 128)[0] == 96
    faces = []
    off = 148
    for _face in range(6):
        w, h = width, height
        for level in range(mips):
            size = max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * 16
            if level == 0:
                raw = t2d.decode_bc6(dds[off:off + size], w, h)
                arr = np.frombuffer(raw, dtype=np.uint8).reshape(h, w, 4)
                faces.append(arr)
            off += size
            w, h = max(1, w // 2), max(1, h // 2)
    return faces


class TextureLibrary:
    """Index of every texture reachable for a map: area TPF binders, loose TPFs and object binders."""

    def __init__(self):
        self.sources: dict[str, TextureSource] = {}
        self._binder_cache: dict[Path, Binder] = {}

    def add_tpf_bytes(self, tpf_bytes: bytes, origin: str, fingerprint: str):
        tpf = TPF.from_bytes(tpf_bytes)
        for tex in tpf.textures:
            name = tex.stem.lower()
            if name in self.sources:
                continue
            data = bytes(tex.data)
            fp = hashlib.blake2b(data, digest_size=12).hexdigest()
            self.sources[name] = TextureSource(name, origin, (lambda d=data: d), fp)

    def add_binder(self, bhd: Path):
        binder = Binder.from_path(bhd)
        for entry in binder.entries:
            self.add_tpf_bytes(entry.data, f"{bhd.name}:{entry.name}", "")

    def add_loose_tpf(self, path: Path):
        self.add_tpf_bytes(_read_tpf_bytes(path), path.name, "")

    def get(self, name: str) -> TextureSource | None:
        return self.sources.get(name.lower())


def _read_tpf_bytes(path: Path) -> bytes:
    from soulstruct.dcx import decompress
    raw = path.read_bytes()
    if raw[:4] == b"DCX\0":
        return decompress(raw)[0]
    return raw


def next_pow2(v: float) -> int:
    return 1 << max(0, math.ceil(math.log2(max(1.0, v))))


def choose_size(orig_w: int, orig_h: int, px_per_uv: float, kind: int, profile: Profile,
                *, alpha_test: bool = False) -> tuple[int, int]:
    """Pick a power-of-two size from the density the texture needs on screen.

    `px_per_uv` = profile density (px/m) * metres covered by one UV unit, measured on the geometry.
    The aspect ratio of the original is kept; the result never exceeds the original resolution.
    """
    if kind == F.TEX_LIGHTMAP:
        lo, hi = profile.lightmap_min, profile.lightmap_max
    else:
        lo, hi = profile.diffuse_min, profile.diffuse_max
        if alpha_test:
            # Area/density alone underestimates cutouts: transparent texels are
            # not geometry, while the surviving leaf silhouette needs detail.
            # Do not apply this to opaque, lightmap or alpha-blended materials.
            lo = min(hi, max(lo, profile.cutout_min))
    longest = max(orig_w, orig_h)
    target = min(next_pow2(px_per_uv), hi, longest)
    target = max(target, min(lo, longest))
    scale = target / longest
    w = max(8, min(1024, next_pow2(orig_w * scale)))
    h = max(8, min(1024, next_pow2(orig_h * scale)))
    # next_pow2 can round both up past the target; clamp the longest side back.
    while max(w, h) > max(target, 8):
        w, h = max(8, w // 2), max(8, h // 2)
    return w, h


# Free video memory goes to the textures seen most: a map's textures together, what each added KB must cover, and the
# density past which the screen shows no more (a texel per pixel 2.4 m from the eye: 240 lines, 43 degrees).
SHARP_TOTAL, SHARP_M2_PER_KB, SHARP_PX_PER_M = 3_300_000, 8.0, 128.0


def sharpen(jobs: list, seen: dict, profile: Profile) -> list:
    """`seen`: diffuse texture -> (m2 it covers, metres of one UV unit). Doubles the sides of the texture that covers the
    most surface per added byte while the rules above hold; never past the original or the profile's largest size.
    Returns the jobs that changed."""
    def cost(job, w, h):
        levels = 1 + (int(math.log2(min(w, h) // 8)) if profile.mipmaps and min(w, h) >= 16 else 0)
        return t3x_gpu_bytes(w, h, F.GPU_ETC1A4 if job.has_alpha else F.GPU_ETC1, levels)
    room, changed = SHARP_TOTAL - sum(cost(j, j.width, j.height) for j in jobs), {}
    while True:
        best = None
        for index, job in enumerate(jobs):
            area, metres = seen.get(job.name, (0.0, 0.0))
            w, h = 2 * job.width, 2 * job.height
            if max(w, h) > min(profile.diffuse_max, next_pow2(SHARP_PX_PER_M * metres)) or \
                    w > job.image.shape[1] or h > job.image.shape[0]:
                continue
            more = cost(job, w, h) - cost(job, job.width, job.height)
            if more <= room and area >= SHARP_M2_PER_KB * more / 1024 and (best is None or area / more > best[0]):
                best = area / more, index, more
        if best is None:
            return [jobs[i] for i in sorted(changed)]
        job = jobs[best[1]]
        room -= best[2]
        job.width, job.height = 2 * job.width, 2 * job.height
        changed[best[1]] = True


def t3x_gpu_bytes(w: int, h: int, fmt: int, mips: int) -> int:
    bpp = {F.GPU_ETC1: 4, F.GPU_ETC1A4: 8, F.GPU_RGBA8: 32, F.GPU_RGB565: 16, F.GPU_RGBA4: 16, F.GPU_L8: 8}[fmt]
    total = 0
    for _ in range(mips):
        total += w * h * bpp // 8
        w, h = max(8, w // 2), max(8, h // 2)
    return total


def edge_fill_rgb(rgba: np.ndarray) -> np.ndarray:
    """Alpha-255 copy of `rgba` whose invisible texels take the RGB of the nearest visible texel.

    Rings of 8-neighbours on the wrapped grid (world diffuse maps sample with GPU_REPEAT); a tie takes the
    first neighbour in a fixed order. Deterministic and never averaged; visible texels keep their RGB, so a
    colour does not cross the midline between two islands of an atlas.
    """
    rgb = rgba[..., :3].copy()
    known = (rgba[..., 3] >> 4) > 0
    if known.any():
        while not known.all():
            ring = np.zeros_like(known)
            for dy, dx in _EDGE_NEIGHBOURS:
                take = ~known & ~ring & np.roll(known, (-dy, -dx), axis=(0, 1))
                if take.any():
                    rgb[take] = np.roll(rgb, (-dy, -dx), axis=(0, 1))[take]
                    ring |= take
            known |= ring
    out = np.empty_like(rgba)
    out[..., :3] = rgb
    out[..., 3] = 255
    return out


def t3x_payload_offset(data: bytes) -> int:
    """Offset of the uncompressed level data (tex3ds -z none) after header, subtextures and size word."""
    off = 5 + 12 * struct.unpack_from("<H", data, 0)[0]
    if len(data) < off + 4 or data[off] != 0:
        raise TextureError("t3x payload is compressed or truncated")
    if off + 4 + (data[off + 1] | data[off + 2] << 8 | data[off + 3] << 16) != len(data):
        raise TextureError("t3x payload size mismatch")
    return off + 4


def etc1a4_splice(alpha_src: bytes, colour_src: bytes) -> bytes:
    """ETC1A4 .t3x whose units take the 4-bit alpha half from `alpha_src`, the ETC1 half from `colour_src`."""
    off = t3x_payload_offset(alpha_src)
    if F.parse_t3x_header(alpha_src)["format"] != F.GPU_ETC1A4 or len(alpha_src) != len(colour_src) or \
            alpha_src[:off] != colour_src[:off] or (len(alpha_src) - off) % 16:
        raise TextureError("ETC1A4 splice needs two encodings with one header and layout")
    units = np.frombuffer(alpha_src, "<u8", offset=off).reshape(-1, 2).copy()
    units[:, 1] = np.frombuffer(colour_src, "<u8", offset=off).reshape(-1, 2)[:, 1]
    return alpha_src[:off] + units.tobytes()


@dataclass
class TextureJob:
    name: str
    kind: int
    width: int
    height: int
    has_alpha: bool
    mipmaps: bool
    quality: str
    image: np.ndarray = field(repr=False, default=None)
    cache_key: str = ""
    edge_fill: bool = False


@dataclass
class TextureResult:
    name: str
    file: str
    width: int
    height: int
    gpu_format: int
    mip_levels: int
    has_alpha: bool
    kind: int
    gpu_bytes: int
    cached: bool
    original_size: tuple[int, int] = (0, 0)
    source_format: str = ""
    edge_fill: str = ""            # EDGE_FILL_POLICY when the colour halves were replaced
    production_sha256: str = ""    # sha256 of the production encoding those alpha halves come from


def untile(texels: np.ndarray, width: int, height: int) -> np.ndarray:
    """[height, width, channels] of a level in the console's order: 8x8 tiles in Z order, as tex3ds writes them."""
    y, x = np.mgrid[0:height, 0:width]
    z = sum(((x >> k & 1) << 2 * k) | ((y >> k & 1) << 2 * k + 1) for k in range(3))
    return texels.reshape(height * width, -1)[((y >> 3) * (width >> 3) + (x >> 3)) * 64 + z]


def mip_filter(tex3ds: Path, png: Path, img: Image.Image) -> str:
    """The sharp filter, unless it overshoots: tex3ds then wraps a channel round (0 becomes 255), which leaves blue and
    red specks in the smaller levels and holes in cut-out edges."""
    raw = png.with_suffix(".mips.t3x")
    proc = subprocess.run([str(tex3ds), "-f", "rgba8", "-z", "none", "-m", "lanczos", "-o", str(raw), str(png)],
                          capture_output=True, text=True)
    if proc.returncode != 0 or not raw.exists():
        raise TextureError(f"tex3ds failed for {png.name}: {proc.stderr.strip() or proc.stdout.strip()}")
    data = raw.read_bytes()
    raw.unlink()
    at, width, height = t3x_payload_offset(data) + img.width * img.height * 4, img.width // 2, img.height // 2
    level = img.convert("RGBA")
    while at + width * height * 4 <= len(data) and min(width, height) >= 8:
        level = level.resize((width, height), Image.Resampling.BOX)
        got = untile(np.frombuffer(data, np.uint8, width * height * 4, at), width, height)[..., ::-1].astype(int)
        if np.abs(got - np.asarray(level).astype(int)).max() > 100:  # 20 or 30 where it does not wrap
            return "box"
        at, width, height = at + width * height * 4, width // 2, height // 2
    return "lanczos"


class Tex3dsConverter:
    def __init__(self, tex3ds: Path, cache_dir: Path, jobs: int = 4):
        self.tex3ds = tex3ds
        self.cache_dir = cache_dir
        self.cache_dir.mkdir(parents=True, exist_ok=True)
        self.jobs = jobs

    def _run(self, job: TextureJob, out_dir: Path) -> TextureResult:
        fmt_name = "etc1a4" if job.has_alpha else "etc1"
        gpu_fmt = F.GPU_ETC1A4 if job.has_alpha else F.GPU_ETC1
        cached_file = self.cache_dir / f"{job.cache_key}.t3x"
        hit = cached_file.exists()
        production = self.cache_dir / f"{job.cache_key}.production.t3x"
        if job.edge_fill and not job.has_alpha:
            raise TextureError(f"edge fill needs an ETC1A4 texture: {job.name}")
        if not hit:
            img = Image.fromarray(job.image, "RGBA")
            if (img.width, img.height) != (job.width, job.height):
                img = img.resize((job.width, job.height), Image.Resampling.LANCZOS)
            if not job.edge_fill:
                self._encode(job, fmt_name, img, cached_file, "")
            else:
                colour = self.cache_dir / f"{job.cache_key}.colour.t3x"
                self._encode(job, fmt_name, img, production, ".production")
                self._encode(job, fmt_name, Image.fromarray(edge_fill_rgb(np.asarray(img)), "RGBA"), colour, ".colour")
                spliced = etc1a4_splice(production.read_bytes(), colour.read_bytes())
                colour.unlink()
                tmp = self.cache_dir / f"{job.cache_key}.splice.tmp"
                tmp.write_bytes(spliced)
                tmp.replace(cached_file)
        header = F.parse_t3x_header(cached_file.read_bytes()[:16])
        if (header["width"], header["height"]) != (job.width, job.height) or header["format"] != gpu_fmt:
            raise TextureError(f"tex3ds output mismatch for {job.name}: {header}")
        file_stem = f"{job.name}"[:31]
        shutil.copyfile(cached_file, out_dir / f"{file_stem}.t3x")
        result = TextureResult(job.name, file_stem, job.width, job.height, gpu_fmt, header["mip_levels"],
                               job.has_alpha, job.kind, t3x_gpu_bytes(job.width, job.height, gpu_fmt,
                                                                      header["mip_levels"]), hit)
        if job.edge_fill:
            result.edge_fill = EDGE_FILL_POLICY
            if production.exists():
                result.production_sha256 = hashlib.sha256(production.read_bytes()).hexdigest()
        return result

    def _encode(self, job: TextureJob, fmt_name: str, img: Image.Image, out: Path, tag: str):
        png = self.cache_dir / f"{job.cache_key}{tag}.png"
        img.save(png)
        cmd = [str(self.tex3ds), "-f", fmt_name, "-q", job.quality, "-z", "none", "-o", str(out)]
        if job.mipmaps:
            cmd += ["-m", mip_filter(self.tex3ds, png, img)]
        cmd.append(str(png))
        proc = subprocess.run(cmd, capture_output=True, text=True)
        png.unlink(missing_ok=True)
        if proc.returncode != 0 or not out.exists():
            raise TextureError(f"tex3ds failed for {job.name}: {proc.stderr.strip() or proc.stdout.strip()}")

    def convert_all(self, jobs: list[TextureJob], out_dir: Path) -> list[TextureResult]:
        out_dir.mkdir(parents=True, exist_ok=True)
        with ThreadPoolExecutor(max_workers=self.jobs) as pool:
            return list(pool.map(lambda j: self._run(j, out_dir), jobs))


def make_cache_key(source: TextureSource | None, name: str, w: int, h: int, alpha: bool, mips: bool,
                   quality: str, image_hash: str = "", edge_fill: str = "") -> str:
    parts = [name, source.fingerprint if source else image_hash, str(w), str(h), str(alpha), str(mips), quality,
             str(CONVERTER_TEXTURE_VERSION)] + ([edge_fill] if edge_fill else [])
    return hashlib.blake2b("|".join(parts).encode(), digest_size=10).hexdigest()


def image_has_alpha(img: np.ndarray, threshold: int = 200) -> bool:
    return bool((img[..., 3] < threshold).mean() > 0.002)


def dense_strands(img: np.ndarray, width: int, height: int) -> np.ndarray:
    """A fur's picture for a cutout. The game blends it: a layer of strands lets part of what is behind through, and the
    layers over each other close. As a cutout of a smaller picture the strands blur into a grey below the threshold, and a
    reduced model has fewer layers: the animal shows holes to the sky. So there the cover is raised until one layer
    draws what two layers of the share with strands would."""
    seen = float((img[..., 3] > 32).mean())
    shrink = lambda w, h: np.asarray(Image.fromarray(img[..., 3]).resize((max(1, w), max(1, h)), Image.Resampling.BOX))
    if seen - float((shrink(width // 4, height // 4) > 127).mean()) < 0.28:
        return img
    gain = min(12.0, 128.0 / max(1.0, float(np.quantile(shrink(width, height), (1 - seen) ** 2))))
    out = img.copy()
    out[..., 3] = np.clip(img[..., 3].astype(np.float32) * max(1.0, gain) + 0.5, 0, 255).astype(np.uint8)
    return out


def is_uniform(img: np.ndarray) -> tuple[bool, np.ndarray]:
    rgb = img[..., :3].reshape(-1, 3).astype(np.int16)
    mean = rgb.mean(axis=0)
    return bool(np.abs(rgb - mean).max() <= 3), mean

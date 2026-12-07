"""Builds the original-UI skin for the 3DS from the game's own menu files.

    python -m dsconv.ui.ui_convert --game-dir "<Dark Souls Remastered>" --out <dir>

Writes into <dir> (default: assets/generated/ui, ignored by git):

- `ui_original.dsu`: the skin (DSU1, layout below and in docs/FORMAT.md);
- `ui_original_report.json`: provenance of every sprite, icon, placement and colour, page sizes and
  bytes, the format comparison (PSNR per candidate format), gaps;
- `preview/`: each page as the GPU will sample it (after format conversion), for inspection.

The output contains material derived from copyrighted game files: it stays on the local machine and is
never bundled with the source (see docs/ORIGINAL_UI_ASSETS.md).

DSU1 version 1 (little-endian; the project's FileHeader, section table and meta CRC):

  INFO 32 B  u32 manifest version, u16 virtual width, u16 virtual height, char[24] generator
  PAGE 20 B  u16 width, u16 height, u8 GPU_TEXCOLOR, u8 bytes per texel (0: 4 bpp), u16 0,
             u32 file offset, u32 size, u32 CRC-32 of the texel blob (tiled, ready for C3D_Tex)
  SPRT 40 B  char[24] name, u8 page, u8 flags (1 additive), u16 x, y, w, h (texels), u16 0, u32 tint
  FONT 12 B  u8 id, u8 line height, u8 page, u8 0, u16 first code, u16 last code,
             u16 first glyph, u16 glyph count
  GLYP 12 B  u16 code, u16 x, u16 y, u8 w, u8 h, i8 left, u8 0, u16 advance (1/16 pixel)
  ICON 12 B  u8 item space (1 goods, 2 weapon, 3 armor, 4 ring, 5 weapon model), u8 size class
             ('t', 'b', 'c'), u16 sprite index, u32 id, u16 source icon id, u16 0
  PLAC 32 B  char[24] name, i16 x, y, w, h (screen pixels)
  COLR 28 B  char[24] name, u32 colour
Colours are packed like C2D_Color32 (r | g << 8 | b << 16 | a << 24).
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import struct
import subprocess
import tempfile
import zlib
from pathlib import Path

import numpy as np
from PIL import Image

from .. import formats
from . import ui_atlas as atlas
from .ui_extract import MANIFEST, SPACES, Extracted, Extractor, load_manifest

SKIN_MAGIC = formats.fourcc("DSU1")
SKIN_VERSION = 1
INFO = struct.Struct("<IHH24s")
PAGE = struct.Struct("<HHBBHIII")
SPRT = struct.Struct("<24sBBHHHHHI")  # tint 4-aligned (offset 36)
FONT = struct.Struct("<BBBBHHHH")
GLYP = struct.Struct("<HHHBBbBH")
ICON = struct.Struct("<BBHIHH")
PLAC = struct.Struct("<24shhhh")
COLR = struct.Struct("<24sI")
GENERATOR = "dsconv.ui.ui_convert 1"


def c2d(rgba) -> int:
    r, g, b, a = (int(v) & 0xFF for v in rgba)
    return r | (g << 8) | (b << 16) | (a << 24)


def name24(s: str) -> bytes:
    b = s.encode("ascii")
    if len(b) > 23:
        raise ValueError(f"name {s!r} longer than 23 bytes")
    return b + b"\0" * (24 - len(b))


class Built:
    def __init__(self):
        self.data = b""
        self.pages: list[dict] = []
        self.page_images: dict[str, np.ndarray] = {}
        self.sprite_rects: dict[str, tuple[int, int, int, int, int]] = {}
        self.used: dict[str, np.ndarray] = {}  # page -> (h, w) bool, texels covered by packed images
        self.report: dict = {}


def build(x: Extracted, manifest: dict) -> Built:
    """Packs the extracted images into pages and serialises the skin. Deterministic."""
    out = Built()
    page_cfg = {p["name"]: p for p in manifest["pages"]}
    page_index = {p["name"]: i for i, p in enumerate(manifest["pages"])}
    for s in x.sprites:
        if s.page not in page_cfg:
            raise atlas.AtlasError(f"sprite {s.id}: unknown page {s.page!r}")

    # One atlas rectangle per distinct image on a page (identical sprites share it).
    images: dict[str, np.ndarray] = {}
    sprite_key: dict[str, str] = {}
    for s in x.sprites:
        key = f"{s.page}:" + hashlib.sha1(s.image.tobytes() + struct.pack("<II", *s.image.shape[:2])).hexdigest()
        images.setdefault(key, s.image)
        sprite_key[s.id] = key
    glyph_key: dict[tuple[int, int], str] = {}
    for g in x.glyphs:
        if g.image is not None:
            key = f"alpha:glyph:{g.font}:{g.code}"
            images[key] = g.image
            glyph_key[(g.font, g.code)] = key

    rects: dict[str, tuple[int, int, int, int]] = {}
    blobs: list[bytes] = []
    page_entries = []
    for name, cfg in page_cfg.items():
        items = [atlas.PackItem(k, img.shape[1], img.shape[0]) for k, img in sorted(images.items())
                 if k.startswith(name + ":")]
        if not items:
            w = h = 8
            page = np.zeros((8, 8, 4), np.uint8)
        else:
            w, h = atlas.pack_smallest(items, cfg["max"][0], cfg["max"][1], cfg["padding"])
            atlas.pack(items, w, h, cfg["padding"])
            page = atlas.compose(items, images, w, h, cfg["padding"])
            used = np.zeros((h, w), bool)
            for it in items:
                rects[it.key] = (it.x, it.y, it.width, it.height)
                used[it.y:it.y + it.height, it.x:it.x + it.width] = True
            out.used[name] = used
        fmt = cfg["format"]
        blob = tex3ds_encode(page, fmt) if fmt == "ETC1" else atlas.texture_bytes(page, fmt)
        if blob is None:  # no tex3ds: the page's fallback format
            fmt = cfg["fallback"]
            blob = atlas.texture_bytes(page, fmt)
        gpu, bpp = atlas.FORMATS[fmt]
        blobs.append(blob)
        out.page_images[name] = page
        page_entries.append((w, h, gpu, bpp, blob))
        out.pages.append({"name": name, "format": fmt, "requested": cfg["format"], "width": w, "height": h,
                          "bytes": len(blob),
                          "sprites": len(items), "why": cfg.get("why", "")})

    cw = formats.ContainerWriter(SKIN_MAGIC, SKIN_VERSION)
    gen = GENERATOR.encode("ascii")
    vw, vh = manifest["virtual_screen"]
    cw.add_section("INFO", INFO.pack(manifest["version"], vw, vh, gen + b"\0" * (24 - len(gen))), 1)
    blob_idx = [cw.add_blob(b) for _, _, _, _, b in page_entries]
    # PAGE needs the blob offsets, which depend on the section sizes: PAGE's size is fixed, so lay out
    # with zero offsets first, then fill them in.
    cw.add_section("PAGE", b"\0" * (PAGE.size * len(page_entries)), len(page_entries))

    sprt = bytearray()
    sprite_index: dict[str, int] = {}
    for i, s in enumerate(x.sprites):
        px, py, pw, ph = rects[sprite_key[s.id]]
        sprt += SPRT.pack(name24(s.id), page_index[s.page], 1 if s.additive else 0, px, py, pw, ph, 0, c2d(s.tint))
        sprite_index[s.id] = i
        out.sprite_rects[s.id] = (page_index[s.page], px, py, pw, ph)
    cw.add_section("SPRT", bytes(sprt), len(x.sprites))

    font_b, glyph_b = bytearray(), bytearray()
    n_glyphs = 0
    for f in x.fonts:
        gl = [g for g in x.glyphs if g.font == f.id]
        font_b += FONT.pack(f.id, f.line_height, page_index["alpha"], 0, f.first, f.last, n_glyphs, len(gl))
        for g in gl:
            if g.image is None:
                gx = gy = gw = gh = 0
            else:
                gx, gy, gw, gh = rects[glyph_key[(g.font, g.code)]]
            glyph_b += GLYP.pack(g.code, gx, gy, gw, gh, max(-128, min(127, g.left)), 0, g.advance16)
        n_glyphs += len(gl)
    cw.add_section("FONT", bytes(font_b), len(x.fonts))
    cw.add_section("GLYP", bytes(glyph_b), n_glyphs)

    icon_b = bytearray()
    for ic in x.icons:
        icon_b += ICON.pack(SPACES[ic.space], ord(ic.size), sprite_index[ic.sprite], ic.id, ic.icon_id, 0)
    cw.add_section("ICON", bytes(icon_b), len(x.icons))
    cw.add_section("PLAC", b"".join(PLAC.pack(name24(p.id), p.x, p.y, p.w, p.h) for p in x.places), len(x.places))
    cw.add_section("COLR", b"".join(COLR.pack(name24(k), c2d(v)) for k, v in sorted(x.colors.items())),
                   len(x.colors))

    _, _, blob_offsets, _ = cw.layout()
    page_sec = next(s for s in cw.sections if s.tag == "PAGE")
    page_sec.payload = b"".join(
        PAGE.pack(w, h, gpu, bpp, 0, blob_offsets[bi], len(b), zlib.crc32(b) & 0xFFFFFFFF)
        for (w, h, gpu, bpp, b), bi in zip(page_entries, blob_idx))
    out.data = cw.build()
    return out


# --- format comparison --------------------------------------------------------------------------

def tex3ds_path() -> Path | None:
    for c in (os.environ.get("TEX3DS"), shutil.which("tex3ds"),
              (os.environ.get("DEVKITPRO", "") + "/tools/bin/tex3ds") if os.environ.get("DEVKITPRO") else None):
        if c and Path(c).is_file():
            return Path(c)
    return None


def decode_3ds_etc1(raw: bytes, width: int, height: int, alpha: bool) -> np.ndarray:
    """3DS ETC1/ETC1A4 texels -> RGBA. Layout: 8x8 tiles in the order of every other format, each
    holding four 4x4 blocks (top-left, top-right, bottom-left, bottom-right); a block is a
    little-endian u64 (byte-reversed standard ETC1), preceded for ETC1A4 by a u64 of 4-bit alphas
    (texel x, y at nibble x * 4 + y). Checked by round trip in `evaluate_etc1` (a wrong layout gives
    noise, i.e. a PSNR near 10 dB)."""
    import texture2ddecoder as t2d
    bs = 16 if alpha else 8
    out = np.zeros((height, width, 4), np.uint8)
    off = 0
    for ty in range(0, height, 8):
        for tx in range(0, width, 8):
            for by, bx in ((0, 0), (0, 4), (4, 0), (4, 4)):
                blk = raw[off:off + bs]
                off += bs
                a = None
                if alpha:
                    av = int.from_bytes(blk[:8], "little")
                    a = np.array([[((av >> (4 * (x * 4 + y))) & 15) * 17 for x in range(4)] for y in range(4)], np.uint8)
                    blk = blk[8:]
                std = blk[::-1]
                px = np.frombuffer(t2d.decode_etc1(std, 4, 4), np.uint8).reshape(4, 4, 4)[:, :, [2, 1, 0, 3]].copy()
                if a is not None:
                    px[..., 3] = a
                else:
                    px[..., 3] = 255
                out[ty + by:ty + by + 4, tx + bx:tx + bx + 4] = px
    return out


def tex3ds_run(page: np.ndarray, fmt: str) -> bytes | str:
    """3DS texels of `page` in ETC1 / ETC1A4 from tex3ds (devkitPro), or an error message."""
    exe = tex3ds_path()
    if not exe:
        return "tex3ds not found (set TEX3DS or DEVKITPRO)"
    h, w = page.shape[:2]
    with tempfile.TemporaryDirectory() as tmp:
        src, dst = Path(tmp) / "page.png", Path(tmp) / "page.bin"
        Image.fromarray(page, "RGBA").save(src)
        r = subprocess.run([str(exe), "-f", fmt.lower(), "-q", "high", "-z", "none", "-r", "-o", str(dst), str(src)],
                           capture_output=True, text=True)
        if r.returncode != 0 or not dst.exists():
            return f"tex3ds failed: {r.stderr.strip()[:200]}"
        raw = dst.read_bytes()
    expect = w * h // 2 * (2 if fmt.upper() == "ETC1A4" else 1)
    if len(raw) == expect + 4 and raw[0] == 0:  # tex3ds' "uncompressed" header: 0x00 + 24-bit size
        raw = raw[4:]
    elif len(raw) == expect + 8 and raw[0] == 0x80:
        raw = raw[8:]
    if len(raw) != expect:
        return f"tex3ds wrote {len(raw)} bytes, expected {expect}"
    return raw


def tex3ds_encode(page: np.ndarray, fmt: str) -> bytes | None:
    raw = tex3ds_run(page, fmt)
    return raw if isinstance(raw, bytes) else None


def evaluate_etc1(page: np.ndarray, alpha: bool, mask: np.ndarray | None = None) -> dict:
    fmt = "ETC1A4" if alpha else "ETC1"
    raw = tex3ds_run(page, fmt)
    if isinstance(raw, str):
        return {"evaluated": False, "reason": raw}
    h, w = page.shape[:2]
    dec = decode_3ds_etc1(raw, w, h, alpha)
    # tex3ds may store rows bottom-up; take the orientation that matches, and say which.
    up = atlas.psnr(page, dec, mask)
    flipped = atlas.psnr(page, dec[::-1], mask)
    return {"evaluated": True, "format": fmt, "psnr_db": round(max(up, flipped), 2),
            "rows": "top-down" if up >= flipped else "bottom-up", "bytes": len(raw), "tool": "tex3ds -q high"}


def compare_formats(built: Built, manifest: dict) -> dict:
    res = {}
    for p in manifest["pages"]:
        img = built.page_images[p["name"]]
        mask = built.used.get(p["name"])
        opaque = bool(mask is not None and (img[..., 3][mask] == 255).all())
        cands = ("RGB565", "RGBA4", "RGBA5551", "LA8") if opaque else ("RGBA4", "RGBA5551", "LA8", "LA4")
        # what the page actually holds (ETC1 is encoded by tex3ds, compared below)
        chosen = next(q["format"] for q in built.pages if q["name"] == p["name"])
        r = {"psnr_db": atlas.evaluate(img, cands, mask), "chosen": chosen, "opaque": opaque,
             "measured_over": "packed texels only"}
        r["etc1"] = evaluate_etc1(img, alpha=not opaque, mask=mask)
        h, w = img.shape[:2]
        r["bytes"] = {f: w * h * atlas.FORMATS[f][1] for f in cands}
        if r["etc1"].get("evaluated"):
            r["bytes"][r["etc1"]["format"]] = r["etc1"]["bytes"]
        res[p["name"]] = r
    return res


def write_report(path: Path, x: Extracted, built: Built, manifest_path: Path, game_dir: Path, fmt_cmp: dict):
    def sha(p: Path) -> str:
        return hashlib.sha256(p.read_bytes()).hexdigest() if p.exists() else "missing"

    from .ui_textures import FONT_CCM, FONT_TPF, MENU_DRB, MENU_LOCAL_TPF, MENU_TPFS
    inputs = {rel: sha(game_dir / rel) for rel in (MENU_DRB, *MENU_TPFS, MENU_LOCAL_TPF, FONT_TPF, FONT_CCM,
                                                   "param/GameParam/GameParam.parambnd.dcx")}
    rep = {
        "generator": GENERATOR,
        "skin": {"magic": "DSU1", "version": SKIN_VERSION, "bytes": len(built.data),
                 "sha256": hashlib.sha256(built.data).hexdigest()},
        "manifest": {"path": str(manifest_path.name), "sha256": sha(manifest_path)},
        "inputs_sha256": inputs,
        "pages": built.pages,
        "texture_bytes": sum(p["bytes"] for p in built.pages),
        "format_comparison": fmt_cmp,
        "sprites": [{"id": s.id, "page": s.page, "rect": built.sprite_rects[s.id][1:], "additive": s.additive,
                     "tint": list(s.tint), "source": s.source} for s in x.sprites],
        "icons": [{"space": i.space, "id": i.id, "size": i.size, "sprite": i.sprite, "iconId": i.icon_id,
                   "source": i.source} for i in x.icons],
        "fonts": [{"id": f.id, "name": f.name, "line_height": f.line_height, "chars": [f.first, f.last],
                   "source": "font/english/DSFont24.ccm.dcx + DSFont24.tpf.dcx"} for f in x.fonts],
        "places": [{"id": p.id, "rect": [p.x, p.y, p.w, p.h], "source": p.source} for p in x.places],
        "colors": {k: list(v) for k, v in sorted(x.colors.items())},
        "missing": x.missing,
        "gaps": x.gaps,
    }
    path.write_text(json.dumps(rep, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    return rep


def write_previews(dir_: Path, built: Built, manifest: dict):
    dir_.mkdir(parents=True, exist_ok=True)
    for p in manifest["pages"]:
        img = built.page_images[p["name"]]
        fmt = next(q["format"] for q in built.pages if q["name"] == p["name"])
        if fmt == "ETC1":
            raw = tex3ds_encode(img, "ETC1")
            dec = decode_3ds_etc1(raw, img.shape[1], img.shape[0], False)
        else:
            dec = atlas.decode(atlas.encode(img, fmt), fmt)
        Image.fromarray(dec, "RGBA").save(dir_ / f"page_{p['name']}_{fmt}.png")


def convert(game_dir: Path, out_dir: Path, manifest_path: Path = MANIFEST, strict: bool = True,
            compare: bool = True) -> dict:
    manifest = load_manifest(manifest_path)
    x = Extractor(game_dir, manifest).run(strict=strict)
    built = build(x, manifest)
    out_dir.mkdir(parents=True, exist_ok=True)
    (out_dir / "ui_original.dsu").write_bytes(built.data)
    fmt_cmp = compare_formats(built, manifest) if compare else {}
    write_previews(out_dir / "preview", built, manifest)
    return write_report(out_dir / "ui_original_report.json", x, built, manifest_path, game_dir, fmt_cmp)


def main(argv=None):
    ap = argparse.ArgumentParser(description="Build the original-UI skin (ui_original.dsu) from the game files.")
    ap.add_argument("--game-dir", required=True, type=Path, help="Dark Souls Remastered directory (read only)")
    ap.add_argument("--out", type=Path, default=Path(__file__).resolve().parents[4] / "assets/generated/ui",
                    help="output directory (default: assets/generated/ui, ignored by git)")
    ap.add_argument("--manifest", type=Path, default=MANIFEST)
    ap.add_argument("--partial", action="store_true",
                    help="leave out entries that do not resolve instead of failing (they are listed in the report)")
    ap.add_argument("--no-compare", action="store_true", help="skip the format comparison (and tex3ds)")
    a = ap.parse_args(argv)
    rep = convert(a.game_dir, a.out, a.manifest, strict=not a.partial, compare=not a.no_compare)
    print(f"ui_original.dsu: {rep['skin']['bytes']} bytes, pages "
          + ", ".join(f"{p['name']} {p['width']}x{p['height']} {p['format']}" for p in rep["pages"])
          + f", {len(rep['sprites'])} sprites, {len(rep['icons'])} icons, {len(rep['places'])} places")
    if rep["missing"]:
        print(f"missing ({len(rep['missing'])}): see ui_original_report.json")
    for g in rep["gaps"]:
        print("gap:", g)


if __name__ == "__main__":
    main()

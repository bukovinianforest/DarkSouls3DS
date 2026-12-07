"""ETC1A4 edge colour (synthetic pixels only, no game data): coverage and visible blocks stay bit-exact."""
import hashlib
import os
import struct
from pathlib import Path
from types import SimpleNamespace

import numpy as np
import pytest

from dsconv import formats as F
from dsconv import textures as T
from dsconv.pipeline import edge_fill_textures

ROOT = Path(__file__).resolve().parents[2]


def _tex3ds():
    candidates = [Path(os.environ["DEVKITPRO"]) / "tools/bin/tex3ds"] if os.environ.get("DEVKITPRO") else []
    candidates += [ROOT / "third_party/devkitpro/tools/bin/tex3ds", Path("/opt/devkitpro/tools/bin/tex3ds")]
    for p in candidates:
        if p.is_file():
            return p
    pytest.skip("tex3ds absent")


def _card(size=64):
    """Soft-edged opaque disc on a transparent background plus an island touching the right edge."""
    y, x = np.mgrid[0:size, 0:size]
    img = np.zeros((size, size, 4), np.uint8)
    a = np.clip((size * 0.3 - np.hypot(x - size * 0.4, y - size * 0.45)) * 64, 0, 255).astype(np.uint8)
    img[..., 0], img[..., 1], img[..., 2], img[..., 3] = 40 + (x * 3) % 200, 180, 20 + (y * 2) % 100, a
    img[a == 0, :3] = 0                                   # production: RGB 0 under alpha 0
    img[2:6, size - 3:, :] = (200, 30, 30, 255)
    return img


def test_edge_fill_rgb_copies_nearest_visible_texel():
    img = np.zeros((6, 8, 4), np.uint8)
    img[1, 1] = (10, 20, 30, 255)
    img[4, 6] = (200, 100, 50, 16)        # tex3ds keeps alpha >> 4: 16 -> 1, visible
    img[4, 2] = (1, 2, 3, 15)             # 15 -> 0: invisible, RGB replaced
    out = T.edge_fill_rgb(img)
    assert (out[..., 3] == 255).all()
    assert tuple(out[1, 1, :3]) == (10, 20, 30) and tuple(out[4, 6, :3]) == (200, 100, 50)
    assert tuple(out[1, 2, :3]) == (10, 20, 30) and tuple(out[4, 7, :3]) == (200, 100, 50)
    assert tuple(out[4, 0, :3]) == (200, 100, 50)        # REPEAT: x = 0 neighbours x = 7
    assert {tuple(c) for c in out[..., :3].reshape(-1, 3)} == {(10, 20, 30), (200, 100, 50)}  # no averages
    assert (T.edge_fill_rgb(img) == out).all()
    assert (T.edge_fill_rgb(np.zeros((8, 8, 4), np.uint8))[..., :3] == 0).all()


def _t3x(units, fmt=F.GPU_ETC1A4):
    payload = np.asarray(units, "<u8").tobytes()
    return struct.pack("<HBBB", 1, 0, fmt, 0) + bytes(12) + bytes([0]) + len(payload).to_bytes(3, "little") + payload


def test_etc1a4_splice_halves_and_layout_checks():
    a = _t3x([[1, 10], [2, 20], [3, 30], [4, 40]])
    b = _t3x([[9, 50], [9, 60], [9, 70], [9, 80]])
    assert T.etc1a4_splice(a, b) == _t3x([[1, 50], [2, 60], [3, 70], [4, 80]])
    with pytest.raises(T.TextureError):
        T.etc1a4_splice(a, b[:-16])
    with pytest.raises(T.TextureError):
        T.etc1a4_splice(_t3x([[1, 10]] * 4, F.GPU_ETC1), _t3x([[1, 10]] * 4, F.GPU_ETC1))


def test_cache_key_unchanged_outside_scope():
    old = hashlib.blake2b("|".join(["n", "h", "8", "8", "True", "True", "medium", "3"]).encode(), digest_size=10).hexdigest()
    assert T.make_cache_key(None, "n", 8, 8, True, True, "medium", "h") == old
    assert T.make_cache_key(None, "n", 8, 8, True, True, "medium", "h", T.EDGE_FILL_POLICY) != old


def test_scope_only_alpha_test_and_blend_diffuse():
    def key(blend, diffuse="", lightmap="", diffuse2=""):
        return SimpleNamespace(blend=blend, diffuse=diffuse, lightmap=lightmap, diffuse2=diffuse2)
    keys = [key(F.BLEND_ALPHATEST, "leaf"), key(F.BLEND_ALPHA, "glass"), key(F.BLEND_ALPHATEST, "shared"),
            key(F.BLEND_OPAQUE, "shared"), key(F.BLEND_ADD, "glow"), key(F.BLEND_ALPHA, "layer", diffuse2="leaf2"),
            key(F.BLEND_ALPHATEST, "lm", lightmap="lm"), key(F.BLEND_ALPHATEST, "__white")]
    assert edge_fill_textures(keys) == {"leaf", "glass", "layer"}


def _block_visible(alpha, w, h):
    """Per level-0 ETC1A4 unit (8x8 tiles, four 4x4 blocks each, memory rows = PNG rows): all texels visible."""
    vis = (alpha >> 4) > 0
    out = []
    for ty in range(h // 8):
        for tx in range(w // 8):
            for sub in range(4):
                sy, sx = divmod(sub, 2)
                y0, x0 = ty * 8 + sy * 4, tx * 8 + sx * 4
                out.append(bool(vis[y0:y0 + 4, x0:x0 + 4].all()))
    return np.array(out)


def test_edge_fill_keeps_alpha_halves_and_visible_blocks(tmp_path):
    exe, img = _tex3ds(), _card()
    conv = T.Tex3dsConverter(exe, tmp_path / "cache", 2)
    jobs = [T.TextureJob(f"card{e}", F.TEX_DIFFUSE, 64, 64, True, True, "medium", img, f"k{e}", bool(e)) for e in (0, 1)]
    base_r, fixed_r = conv.convert_all(jobs, tmp_path / "out")
    base, fixed = (tmp_path / "out/card0.t3x").read_bytes(), (tmp_path / "out/card1.t3x").read_bytes()
    assert fixed_r.edge_fill == T.EDGE_FILL_POLICY and not base_r.edge_fill
    assert fixed_r.production_sha256 == hashlib.sha256(base).hexdigest()
    off = T.t3x_payload_offset(base)
    assert len(base) == len(fixed) and base[:off] == fixed[:off] and fixed_r.gpu_bytes == base_r.gpu_bytes
    ub = np.frombuffer(base, "<u8", offset=off).reshape(-1, 2)
    uf = np.frombuffer(fixed, "<u8", offset=off).reshape(-1, 2)
    assert (ub[:, 0] == uf[:, 0]).all()                   # coverage: every level, bit-exact
    level0 = 64 * 64 // 16
    visible = _block_visible(img[..., 3], 64, 64)
    assert (ub[:level0][visible, 1] == uf[:level0][visible, 1]).all()   # fully visible blocks unchanged
    assert (ub[:, 1] != uf[:, 1]).any()
    again = conv.convert_all(jobs[1:], tmp_path / "again")[0]
    assert again.cached and (tmp_path / "again/card1.t3x").read_bytes() == fixed

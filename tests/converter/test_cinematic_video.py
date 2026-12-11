"""DSV1 cinematic video packs (dsconv.cinematic_video): layout, frame table, duplicates, orientation."""
import os
import struct
import zlib
from pathlib import Path

import numpy as np
import pytest
from PIL import Image
from dsconv import cinematic_video as V


def screen(seed, size=(V.SCREEN_H, V.SCREEN_W)):
    return np.random.default_rng(seed).integers(0, 256, size + (3,), dtype=np.uint8)


def write(frames: Path, cut: int, index: int, img: np.ndarray):
    Image.fromarray(img).save(frames / f'c{cut}-{index:04d}.ppm')


def fake_encode(images):
    """One IMAGE_BYTES record per image: its CRC repeated, so tests can tell images apart."""
    return [struct.pack('<I', zlib.crc32(im.tobytes())) * (V.IMAGE_BYTES // 4) for im in images]


@pytest.fixture
def frames(tmp_path):
    d = tmp_path / 'frames'
    d.mkdir()
    a, b, c = screen(1), screen(2), screen(3)
    near_c = c.copy()
    near_c[0, :V.DUP_PIXELS] = 255 - near_c[0, :V.DUP_PIXELS]   # exactly dup_pixels differ: same image
    far_c = c.copy()
    far_c[0, :V.DUP_PIXELS + 1] = 255 - far_c[0, :V.DUP_PIXELS + 1]
    for i, img in enumerate([a, b, b]):
        write(d, 30, i, img)
    for i, img in enumerate([c, near_c, c, far_c]):
        write(d, 35, i, img)
    write(d, 20, 0, a)  # a cut that is not packed
    return d


def test_header_clips_and_table(frames):
    blob, report = V.build(frames, 100100, [30, 35], fake_encode)
    p = V.parse(blob)
    assert p['scene'] == 100100 and p['fps'] == 30 and p['format'] == 12
    assert p['size'] == (256, 512) and p['texture_bytes'] == 65536
    assert p['image_offset'] == 14336 and p['image_bytes'] == p['image_stride'] == 51200
    assert p['clips'] == [(30, 0, 3), (35, 3, 4)]
    # Cut 30: a, b, b -> 0 1 1. Cut 35 never shares an image with cut 30, and a frame within
    # dup_pixels of the kept image reuses it while one pixel more makes a new image.
    assert p['table'] == [0, 1, 1, 2, 2, 2, 3]
    assert p['image_count'] == 4 and report['images'] == 4 and report['frames'] == 7
    assert p['images_offset'] % 4096 == 0 and len(blob) == p['images_offset'] + 4 * 51200
    assert [c['images'] for c in report['clips']] == [2, 2]


def test_images_follow_play_order(frames):
    blob, _ = V.build(frames, 100100, [30, 35], fake_encode)
    p = V.parse(blob)
    want = [screen(1), screen(2), screen(3)]
    for i, img in enumerate(want):
        rec = blob[p['images_offset'] + i * 51200:][:4]
        assert rec == struct.pack('<I', zlib.crc32(V.texture_image(img).tobytes()))


def test_metadata_crc_matches_runtime_rule(frames):
    blob, _ = V.build(frames, 100100, [30, 35], fake_encode)
    crc = struct.unpack_from('<I', blob, 60)[0]
    meta_end = 64 + 16 * 2 + 2 * 7
    # src/gameplay/cutscene/cinematic_video.cpp: crc32(header[0:60]) chained over clips and table.
    assert zlib.crc32(blob[64:meta_end], zlib.crc32(blob[:60])) == crc
    bad = bytearray(blob)
    bad[64 + 16 + 8] ^= 1
    with pytest.raises(V.VideoError):
        V.parse(bytes(bad))


def test_orientation_quarter_turn():
    s = np.zeros((V.SCREEN_H, V.SCREEN_W, 3), np.uint8)
    s[0, 0] = (255, 0, 0)        # top left of the screen
    s[0, 399] = (0, 255, 0)      # top right
    s[239, 0] = (0, 0, 255)      # bottom left
    t = V.texture_image(s)
    assert t.shape == (512, 256, 3)
    # Image row 112 + x shows screen column x; image column c shows screen row 239 - c.
    assert tuple(t[112, 239]) == (255, 0, 0)
    assert tuple(t[511, 239]) == (0, 255, 0)
    assert tuple(t[112, 0]) == (0, 0, 255)
    assert not t[:112].any() and not t[:, 240:].any()


def test_rejects_gaps_and_sizes(tmp_path):
    d = tmp_path / 'f'
    d.mkdir()
    write(d, 30, 0, screen(1))
    write(d, 30, 2, screen(2))
    with pytest.raises(V.VideoError, match='contiguous'):
        V.build(d, 100100, [30], fake_encode)
    with pytest.raises(V.VideoError, match='no frames'):
        V.build(d, 100100, [35], fake_encode)
    e = tmp_path / 'e'
    e.mkdir()
    write(e, 30, 0, screen(1, (200, 400)))
    with pytest.raises(V.VideoError):
        V.build(e, 100100, [30], fake_encode)
    with pytest.raises(V.VideoError):
        V.build(d, 100100, [30, 30], fake_encode)


def tex3ds_path():
    root = os.environ.get('DEVKITPRO') or str(Path(__file__).resolve().parents[2] / 'third_party/devkitpro')
    p = Path(root) / 'tools/bin/tex3ds'
    return p if p.exists() else None


@pytest.mark.skipif(tex3ds_path() is None, reason='tex3ds not installed')
def test_tex3ds_keeps_the_unused_rows_out(tmp_path):
    # A real ETC1 encode: the image bytes are the last 50 tile rows, and a black top part
    # (rows 0..111, never sampled) is exactly what was dropped.
    img = V.texture_image(screen(7))
    data = V.tex3ds_etc1(tex3ds_path(), img, tmp_path, 'x', 'low')
    assert len(data) == V.IMAGE_BYTES

"""Ambience (converter --sound): MSB region geometry, block contexts that decode a stream from any block
exactly as from its start, and the converted ambience.dsb."""
import math
import struct
from types import SimpleNamespace

import numpy as np
import pytest

from conftest import ROOT
from dsconv import ambience as AM
from dsconv import formats as F
from dsconv import sound as SD

GAMEPLAY_MAP = ROOT / "assets" / "generated" / "gameplay" / "low" / "sdmc" / "3ds" / "DarkSouls3DS" / "maps" / "m18_01_00_00"


def test_region_geometry():
    box = SimpleNamespace(translate=(1.0, 2.0, 3.0), rotate=(0.0, 0.0, 0.0),
                          shape=type("BoxShape", (), {"width": 6.0, "height": 4.0, "depth": 2.0})())
    shape, centre, half, rot = AM.emitter_geometry(box)
    assert shape == AM.SHAPE_BOX and np.allclose(centre, [1, 4, -3]) and np.allclose(half, [3, 2, 1]) and np.allclose(rot, np.eye(3))
    tilted = SimpleNamespace(translate=(0.0, 0.0, 0.0), rotate=(20.0, 0.0, 0.0), shape=box.shape)
    _, centre, _, rot = AM.emitter_geometry(tilted)
    assert np.allclose(rot @ rot.T, np.eye(3), atol=1e-9) and abs(np.linalg.det(rot) - 1) < 1e-9
    assert math.isclose(np.linalg.norm(centre), 2.0, rel_tol=1e-9) and centre[1] < 2.0   # the up axis tilted
    sphere = SimpleNamespace(translate=(0.0, 1.0, 5.0), rotate=(0.0, 0.0, 0.0), shape=type("SphereShape", (), {"radius": 0.6})())
    shape, centre, half, _ = AM.emitter_geometry(sphere)
    assert shape == AM.SHAPE_SPHERE and np.allclose(centre, [0, 1, -5]) and math.isclose(half[0], 0.6)


def test_block_contexts_decode_like_the_whole_stream():
    rng = np.random.default_rng(5)
    t = np.arange(AM.BLOCK_FRAMES * 14 * 3 + 500) / SD.SAMPLE_RATE
    pcm = np.clip(np.rint((0.3 * np.sin(2 * np.pi * 330 * t) + rng.normal(0, 0.02, len(t))) * 32767), -32768, 32767)
    pcm = pcm.astype(np.int16)[:, None]
    coefs, data, recon = AM.encode_stream(pcm, None)
    whole = SD.dsp_decode(coefs[0], data[0], len(pcm))
    assert np.array_equal(whole, np.asarray(recon[0][:len(pcm)], np.int16))
    b = 2                                           # decode block 2 alone from its context
    f0 = b * AM.BLOCK_FRAMES
    h1, h2 = recon[0][f0 * 14 - 1], recon[0][f0 * 14 - 2]
    part = SD.dsp_decode(coefs[0], data[0][f0 * 8:(f0 + AM.BLOCK_FRAMES) * 8], AM.BLOCK_FRAMES * 14, h1, h2)
    assert np.array_equal(part, whole[f0 * 14:(f0 + AM.BLOCK_FRAMES) * 14])


def test_converted_ambience():
    path = GAMEPLAY_MAP / "ambience.dsb"
    if not path.exists():
        pytest.skip("gameplay set not converted with --sound")
    from dsconv.validate import validate_ambience_bytes
    data = path.read_bytes()
    assert validate_ambience_bytes(data)["errors"] == []
    c = F.read_container(data, F.AMBIENCE_MAGIC, F.AMBIENCE_VERSION)
    emitters = c.section("AEMT", F.AMBIENT_EMITTER)
    streams = c.section("ASTR", F.AMBIENT_STREAM)
    ctx = c.section("ACTX", F.AMBIENT_CONTEXT)
    names = {s[-2].split(b"\0")[0].decode() for s in streams}
    assert names == {"fry.wav", "wet.wav", "turtorial.wav", "wind.wav"}
    assert sorted(e[0] for e in emitters) == [180000002, 180000003, 180000003, 180000003, 180000004, 180100001]
    # block 1 of the first stereo stream, channel 1: its context reproduces the decode from block 0
    st = next(s for s in streams if s[4] == 2)
    off, n, nb, ch, first = st[0], st[2], st[3], st[4], st[7]
    coefs1 = np.array(st[24:40], np.int16)
    bf = AM.BLOCK_FRAMES
    block0_ch1 = data[off + bf * 8: off + 2 * bf * 8]
    block1_ch1 = data[off + 2 * bf * 8 + bf * 8: off + 2 * bf * 8 + 2 * bf * 8]
    first_two = SD.dsp_decode(coefs1, block0_ch1 + block1_ch1, 2 * bf * 14)
    ps, h1, h2, _ = ctx[first + 1 * ch + 1]
    assert ps == block1_ch1[0] and (h1, h2) == (int(first_two[bf * 14 - 1]), int(first_two[bf * 14 - 2]))
    alone = SD.dsp_decode(coefs1, block1_ch1, bf * 14, h1, h2)
    assert np.array_equal(alone, first_two[bf * 14:])
    # a damaged predictor is reported
    bad = bytearray(data)
    bad[off] ^= 0x10
    assert any("predictor" in e for e in validate_ambience_bytes(bytes(bad))["errors"])

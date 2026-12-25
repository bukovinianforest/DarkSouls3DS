"""Sound bank (converter --sound): FSB4 MPEG unpadding, FEV events and definitions, DSP-ADPCM, the
TAE sound -> event name rules, and the converted sounds.dsb."""
import struct
import zlib

import numpy as np
import pytest

from conftest import ROOT
from dsconv import formats as F
from dsconv import sound as SD

GAMEPLAY_MAP = ROOT / "assets" / "generated" / "gameplay" / "low" / "sdmc" / "3ds" / "DarkSouls3DS" / "maps" / "m18_01_00_00"


def mpeg_frame(version_bits=3, bitrate_index=10, rate_index=0, pad=0):
    """A Layer III frame header plus zero payload of the frame's size."""
    h = (0x7FF << 21) | (version_bits << 19) | (1 << 17) | (1 << 16) | (bitrate_index << 12) | (rate_index << 10) | (pad << 9)
    br = SD._MPEG_BITRATES[1 if version_bits == 3 else 2][bitrate_index]
    sr = SD._MPEG_RATES[version_bits][rate_index]
    size = (144000 if version_bits == 3 else 72000) * br // sr + pad
    return struct.pack(">I", h) + b"\x11" * (size - 4)


def test_unpad_mpeg1_and_mpeg2():
    f1, f2 = mpeg_frame(), mpeg_frame(pad=1)
    padded = f1 + b"\0" * (-len(f1) % 4) + f2 + b"\0" * (-len(f2) % 4) + b"\xff\xfb\0\0" + b"\0" * 20
    assert SD.unpad_mpeg(padded) == f1 + f2       # padding and the dead stub at the end are dropped
    g = mpeg_frame(version_bits=2, bitrate_index=8)  # MPEG-2, 22050 Hz
    assert len(g) == 72000 * 64 // 22050
    assert SD.unpad_mpeg(g + b"\0\0" + g) == g + g


def test_fsb4_headers():
    data = b"ABCDEFGH" * 3
    hdr = struct.pack("<H30sIIIIIIhhhHffIhh", 80, b"one.wav", 1152, 24, 0, 1151, 0x10100220, 44100, 255, 128, 128, 1,
                      1.0, 10000.0, 0, 0, 0)
    blob = struct.pack("<4sIIIII", b"FSB4", 1, len(hdr), len(data), 0x40000, 0x40) + b"\0" * 24 + hdr + data
    (s,) = SD.read_fsb4(blob)
    assert (s.name, s.length, s.freq, s.channels, s.data) == ("one.wav", 1152, 44100, 1, data)
    with pytest.raises(ValueError):
        SD.read_fsb4(b"FSB5" + blob[4:])


def test_dsp_adpcm_round_trip():
    t = np.arange(SD.SAMPLE_RATE) / SD.SAMPLE_RATE
    pcm = np.rint(0.5 * 32767 * np.sin(2 * np.pi * 440 * t)).astype(np.int16)
    coefs, data = SD.dsp_encode(pcm)
    assert coefs.shape == (16,) and len(data) == ((len(pcm) + 13) // 14) * 8
    dec = SD.dsp_decode(coefs, data, len(pcm))
    err = pcm.astype(float) - dec
    assert 10 * np.log10((pcm.astype(float) ** 2).mean() / (err ** 2).mean()) > 40
    assert data[0] >> 4 < 8 and data[0] & 15 <= 12


def test_event_name_rules():
    floors = {1, 2, 11}
    # floor sounds: base id names material 1; one candidate per floor material, then the base as fallback
    assert SD._event_names(8, 1001, floors, 56) == [(1, "c000001001"), (2, "c000001002"), (11, "c000001011"),
                                                     (0xFFFF, "c000001001")]
    assert SD._event_names(8, 1000, floors, 56)[4:] == SD._event_names(8, 1001, floors, 56)
    assert SD._event_names(8, 3000, {0, 20}, 56) == [(20, "c000003019"), (0xFFFF, "c000003000"),
                                                   (20, "c000003020"), (0xFFFF, "c000003001")]
    assert SD._event_names(9, 400, floors, 56) == [(0xFFFF, "c000000456"), (0xFFFF, "c000000400")]
    assert SD._event_names(9, 400, floors, 0) == [(0xFFFF, "c000000400")]
    assert SD._event_names(3, 854000001, floors, 56) == [(0xFFFF, "o854000001")]
    assert SD._event_names(1, 8000, floors, 56) == [(0xFFFF, "c000008000")]
    assert SD._event_names(7, 1, floors, 56) == []                                 # voices: not resolved
    assert SD.floor_material(111) == 11 and SD.floor_material(1) == 1


def test_real_fev(game_dir):
    pr = SD.read_fev((game_dir / "sound" / "frpg_m18.fev").read_bytes())
    ev = pr.events["c000001011"]                     # footsteps on bone in the asylum
    name, waves = pr.defs[ev.defs[0]]
    assert name == "asioto-hone" and len(waves) == 4 and {w.bank for w in waves} == {"frpg_m18"}
    assert 0 < ev.volume <= 1 and ev.min_distance < ev.max_distance
    door = pr.events["o854000001"]
    assert pr.defs[door.defs[0]][0] == "o854000001"  # an object event plays the definition of its name
    s = SD.read_fsb4((game_dir / "sound" / "frpg_m18.fsb").read_bytes())[waves[0].index]
    pcm = SD.decode_sample(s)
    assert pcm.shape == (s.length, 1) and np.abs(pcm).max() > 0.1


def test_definition_list_may_begin_with_another_projects_sound():
    """frpg_m12, frpg_m13 and others: the first definition is not in a folder of the project's own name, and a path
    that opens no list may stand before it."""
    text = lambda v: struct.pack("<I", len(v) + 1) + v.encode() + b"\0"
    wave = struct.pack("<II", 0, 100) + text("a.wav") + text("bank") + struct.pack("<II", 7, 1000)
    listed = [text(f"/{folder}/{name}") + struct.pack("<II", 0, 1) + wave for folder, name in (("frpg_main", "one"), ("frpg_x", "two"))]
    data = (b"FEV1" + bytes(12) + text("frpg_x") + struct.pack("<I", 0) + text("/frpg_x/stray") +
            struct.pack("<I", len(listed)) + b"".join(listed))
    project = SD.read_fev(data)
    assert [(name, [(w.bank, w.index) for w in waves]) for name, waves in project.defs] == [("one", [("bank", 7)]), ("two", [("bank", 7)])]


def test_source_event_alternatives_do_not_duplicate_keys(tmp_path, monkeypatch):
    def event(name, volume=.5, defs=None):
        return SD.FevEvent(name, volume, 1., 40., [0] if defs is None else defs)
    names = ["c000000456", "c000000400", "c000006312", "c000006256",
             "c000001001", "c000001020", "c000003001", "c000003020", "s000007701"]
    events = {n: event(n) for n in names}
    events["c000000456"].volume = .2
    events["c000006312"].defs = []  # An empty material-specific event cannot mask a playable literal.
    project = SD.FevProject(events, [("source", [SD.FevWave("bank/test.wav", "test", 0, 1)])])
    (tmp_path / "test.fev").write_bytes(b"source fixture")
    (tmp_path / "test.fsb").write_bytes(b"source fixture")
    monkeypatch.setattr(SD, "read_fev", lambda _: project)
    monkeypatch.setattr(SD, "read_fsb4", lambda _: [SD.FsbSample("test", 14, 22050, 1, 0, b"payload")])
    monkeypatch.setattr(SD, "decode_sample", lambda _: np.zeros((14, 1), np.float32))
    monkeypatch.setattr(SD, "dsp_encode", lambda _: (np.zeros(16, np.int16), bytes(8)))
    path = tmp_path / "sounds.dsb"
    report = SD.build_sound_bank(tmp_path, ["test"], {(9, 400), (9, 6256), (8, 1000), (8, 3000), (5, 7701)},
                                 {0, 1, 20}, 56, path)
    rows = list(F.read_container(path.read_bytes(), F.SOUND_MAGIC, F.SOUND_VERSION).section("SEVT", F.SOUND_EVENT))
    keys = [(e[0], e[3], e[2]) for e in rows]
    assert len(set(keys)) == len(keys) == 9 and report["missing_count"] == 0
    assert next(e[6] for e in rows if e[0] == 9 and e[3] == 400) == pytest.approx(.2)
    assert (9, 6256, 0xffff) in keys and (8, 1000, 20) in keys and (8, 3000, 0xffff) in keys
    assert report["literal_armor_events"] == [(9, 6256, "c000006256")]
    assert report["floor_family_bases"] == [1000, 3000]
    # An existing playable ordinary route takes precedence over the family fallback.
    events["c000001000"] = event("c000001000", .3)
    events["c000001019"] = event("c000001019", .4)
    SD.build_sound_bank(tmp_path, ["test"], {(8, 1000)}, {1, 20}, 56, path)
    rows = list(F.read_container(path.read_bytes(), F.SOUND_MAGIC, F.SOUND_VERSION).section("SEVT", F.SOUND_EVENT))
    assert len(rows) == 3
    assert {e[2]: round(e[6], 2) for e in rows} == {1: .3, 20: .4, 0xffff: .3}


def test_converted_bank():
    path = GAMEPLAY_MAP / "sounds.dsb"
    if not path.exists():
        pytest.skip("gameplay set not converted with --sound")
    from dsconv.validate import validate_sound_bytes
    data = path.read_bytes()
    r = validate_sound_bytes(data)
    assert r["errors"] == [] and r["stats"]["events"] >= 20
    c = F.read_container(data, F.SOUND_MAGIC, F.SOUND_VERSION)
    keys = {(e[0], e[3], e[2]) for e in c.section("SEVT", F.SOUND_EVENT)}
    assert (8, 1001, 1) in keys and (8, 1001, 0xFFFF) in keys and (3, 854000001, 0xFFFF) in keys
    assert (9, 400, 0xFFFF) in keys                  # the knight's armor rustle (material 56)
    tae = SD.tae_sounds_of((GAMEPLAY_MAP / "chars" / "c0000" / "c0000.dsa").read_bytes())
    assert (8, 1001) in tae and (1, 8000) in tae and (9, 400) in tae
    # a damaged sample range is reported
    bad = bytearray(data)
    off = c.sections["SSMP"][0]
    struct.pack_into("<I", bad, off, 4)                # misaligned offset
    hdr = list(F.FILE_HEADER.unpack_from(bad, 0))
    hdr[7] = zlib.crc32(bytes(bad[F.FILE_HEADER.size:hdr[6]])) & 0xFFFFFFFF
    F.FILE_HEADER.pack_into(bad, 0, *hdr)
    assert any("sample 0" in e for e in validate_sound_bytes(bytes(bad))["errors"])


def test_requested_source_bank_fallback(tmp_path, monkeypatch):
    cue = "o610000001"
    definitions = [("o6200start", [SD.FevWave("bank/test.wav", "test", 0, 100)])]
    primary = SD.FevProject({}, definitions)
    fallback = SD.FevProject({cue: SD.FevEvent(cue, .6, 2.125, 20., [0])}, definitions)
    for name in ("test", "frpg_m16"):
        (tmp_path / f"{name}.fev").write_bytes(name.encode())
    (tmp_path / "test.fsb").write_bytes(b"source fixture")
    monkeypatch.setattr(SD, "read_fev", lambda b: primary if b == b"test" else fallback)
    monkeypatch.setattr(SD, "read_fsb4", lambda _: [SD.FsbSample("test", 14, 22050, 1, 0, b"payload")])
    monkeypatch.setattr(SD, "decode_sample", lambda _: np.zeros((14, 1), np.float32))
    monkeypatch.setattr(SD, "dsp_encode", lambda _: (np.zeros(16, np.int16), bytes(8)))
    path = tmp_path / "sounds.dsb"
    report = SD.build_sound_bank(tmp_path, ["test"], {(3, 610000001)}, {1}, 56, path)
    assert report["missing_count"] == 0 and report["fev"] == ["test", "frpg_m16"]
    rows = list(F.read_container(path.read_bytes(), F.SOUND_MAGIC, F.SOUND_VERSION).section("SEVT", F.SOUND_EVENT))
    assert len(rows) == 1 and rows[0][6] == pytest.approx(.6)
    primary.events[cue] = SD.FevEvent(cue, .3, 2., 25., [0])
    SD.build_sound_bank(tmp_path, ["test"], {(3, 610000001)}, {1}, 56, path)
    rows = list(F.read_container(path.read_bytes(), F.SOUND_MAGIC, F.SOUND_VERSION).section("SEVT", F.SOUND_EVENT))
    assert rows[0][6] == pytest.approx(.3)
    primary.events[cue].defs = []  # Original global catalogs can contain empty stubs.
    SD.build_sound_bank(tmp_path, ["test"], {(3, 610000001)}, {1}, 56, path)
    rows = list(F.read_container(path.read_bytes(), F.SOUND_MAGIC, F.SOUND_VERSION).section("SEVT", F.SOUND_EVENT))
    assert rows[0][6] == pytest.approx(.6)
    report = SD.build_sound_bank(tmp_path, ["test"], set(), {1}, 56, path)
    assert report["fev"] == ["test"]  # Unrequested source banks stay unopened.


def test_a_streamed_bank_marks_the_samples_read_ahead(tmp_path):
    coefs = np.zeros(16, np.int16)
    samples = [(coefs, bytes([i]) * 8, 14) for i in range(3)]
    events = [SD.BankEvent(3, 0xFFFF, 7, 1.0, 1.0, 10.0, [(0, 100), (2, 100)])]
    SD.write_bank(tmp_path / "s.dsb", events, samples, ["a", "b", "c"], streamed=True, ahead={2})
    c = F.read_container((tmp_path / "s.dsb").read_bytes(), F.SOUND_MAGIC, F.SOUND_VERSION)
    assert c.section("SINF", F.SOUND_INFO)[0][4] == F.SOUND_BANK_STREAMED
    assert [s[4] for s in c.section("SSMP", F.SOUND_SAMPLE)] == [0, 0, F.SOUND_SAMPLE_KEEP]
    SD.write_bank(tmp_path / "r.dsb", events, samples, ["a", "b", "c"])
    c = F.read_container((tmp_path / "r.dsb").read_bytes(), F.SOUND_MAGIC, F.SOUND_VERSION)
    assert c.section("SINF", F.SOUND_INFO)[0][4] == 0 and not any(s[4] for s in c.section("SSMP", F.SOUND_SAMPLE))

"""Gargoyle sound bank: cue extraction, the bank contents on a real bundle, and the Burg main bank split."""
import os
import struct
from pathlib import Path

import pytest

from dsconv import formats as F, pipeline
from dsconv.gameplay import gargoyle_sounds as G
from dsconv.validate import validate_sound_bytes

ROOT = Path(__file__).resolve().parents[2]
GAME = Path(os.environ.get("DS_SOURCE_ROOT", ROOT / "content" / "Dark Souls Remastered"))
MAPS = os.environ.get("DS_BUNDLE_MAPS")


def tiny_dsa(events):
    w = F.ContainerWriter(F.CHAR_MAGIC, F.CHAR_VERSION)
    w.add_section("EVNT", b"".join(F.TAE_EVENT.pack(t, 0, 1, len(p), 0, p.ljust(16, b"\0")) for t, p in events),
                  len(events))
    return w.build()


def test_gargoyle_cues_reads_tae(tmp_path):
    a, b = tmp_path / "a.dsa", tmp_path / "b.dsa"
    a.write_bytes(tiny_dsa([(128, struct.pack("<2i", 1, 535000000)), (129, struct.pack("<4i", 1, 8000, 4, -1)),
                            (130, struct.pack("<4i", 5, 7, -1, -1)), (131, struct.pack("<4i", 1, 99, 4, -1))]))
    b.write_bytes(tiny_dsa([(128, struct.pack("<2i", 1, 535000000)), (128, struct.pack("<2i", 1, 888888888))]))
    assert G.gargoyle_cues([a, b]) == {(1, 535000000), (1, 8000), (5, 7), (1, 888888888)}
    assert G.gargoyle_cues([]) == set()


def test_build_bank_contents(tmp_path):
    if not (GAME / "DarkSoulsRemastered.exe").exists() or not MAPS:
        pytest.skip("needs DS_SOURCE_ROOT and DS_BUNDLE_MAPS")
    from dsconv import formats
    map_dir = Path(MAPS) / "m10_01_00_00"
    report = G.build(GAME, map_dir, tmp_path / "gargoyle_sounds.dsb", tmp_path / "gs.json")
    data = (tmp_path / "gargoyle_sounds.dsb").read_bytes()
    assert validate_sound_bytes(data)["errors"] == []
    events = {(r[0], r[3]) for r in formats.read_container(data, formats.SOUND_MAGIC, formats.SOUND_VERSION)
              .section("SEVT", formats.SOUND_EVENT)}
    for key in ((1, 535000000), (5, 535099999), (1, 888888888), (3, 130300002)):
        assert key in events
    # Owner 2026-12-11: the whole gargoyle bank (bell included) is encoded at 16 kHz.
    c = formats.read_container(data, formats.SOUND_MAGIC, formats.SOUND_VERSION)
    assert c.section("SINF", formats.SOUND_INFO)[0][3] == 16000
    assert {r[3] for r in c.section("SSMP", formats.SOUND_SAMPLE)} == {16000}
    # Ruling R1: every cue is kept; the real memory gate is the roof run of Task 13 (fallback 1 there: keep only played cues).
    assert report["bytes"] == len(data) < 400_000
    assert (tmp_path / "gs.json").is_file()


def test_main_bank_has_no_c5350():
    tae = {(1, 4200), (1, 535000000), (1, 535000123), (5, 535099999), (1, 888888888), (3, 130300002), (3, 120000004)}
    fevs = ["frpg_m10", "frpg_c5350", "frpg_c5352", "frpg_main"]
    cues, kept = pipeline.main_bank_cues("m10_01_00_00", tae, fevs)
    assert cues == {(1, 4200), (3, 120000004)}
    assert kept == ["frpg_m10", "frpg_main"]
    assert not any(535000000 <= i <= 535099999 or i == 130300002 for _t, i in cues)
    # other maps keep their cues untouched
    assert pipeline.main_bank_cues("m18_01_00_00", tae, fevs) == (tae, fevs)


def test_sample_rate_is_recorded_and_written(tmp_path):
    import inspect
    import numpy as np
    from dsconv import sound as SD
    assert G.record()["sample_rate"] == 16000
    # Every other bank keeps the default rate.
    assert inspect.signature(SD.build_sound_bank).parameters["sample_rate"].default == SD.SAMPLE_RATE == 22050
    path = tmp_path / "b.dsb"
    SD.write_bank(path, [SD.BankEvent(1, 0xFFFF, 10, 1.0, 1, 15, [(0, 100)])],
                  [(np.zeros(16, dtype=np.int16), bytes([0, 1, 0, 0, 0, 0, 0, 0]), 14)], ["s"], sample_rate=16000)
    c = F.read_container(path.read_bytes(), F.SOUND_MAGIC, F.SOUND_VERSION)
    assert c.section("SINF", F.SOUND_INFO)[0][3] == 16000 and c.section("SSMP", F.SOUND_SAMPLE)[0][3] == 16000
    assert validate_sound_bytes(path.read_bytes())["errors"] == []

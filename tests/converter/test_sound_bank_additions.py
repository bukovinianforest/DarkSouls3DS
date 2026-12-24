from pathlib import Path

import numpy as np
import pytest
from dsconv import sound as S, formats as F

ROOT = Path(__file__).resolve().parents[2]


def bank(path, events, value):
    # Valid silent DSP-ADPCM block; no game files needed for this ownership test.
    S.write_bank(path, events, [(np.zeros(16, dtype=np.int16), bytes([0, value, 0, 0, 0, 0, 0, 0]), 14)], ['sample'])
    return path.read_bytes()


def semantic_events(data):
    c = F.read_container(data, F.SOUND_MAGIC, F.SOUND_VERSION)
    variants = c.section('SVAR', F.SOUND_VARIANT)
    samples = c.section('SSMP', F.SOUND_SAMPLE)
    audio = c.section('SDAT')[0]
    result = {}
    for e in c.section('SEVT', F.SOUND_EVENT):
        refs = []
        for i, weight in variants[e[4]:e[4]+e[5]]:
            s = samples[i]
            refs.append((weight, s[2:], audio[s[0]:s[0]+s[1]]))
        result[(e[0], e[2], e[3])] = (e[:4]+e[5:], refs)
    return result


def test_source_additions_keep_existing_events_and_samples(tmp_path):
    original = bank(tmp_path/'old.dsb', [S.BankEvent(1, 0xffff, 10, .8, 1, 15, [(0, 100)])], 1)
    additions = bank(tmp_path/'extra.dsb', [S.BankEvent(1, 0xffff, 10, .2, 3, 30, [(0, 10)]),
                                           S.BankEvent(1, 0xffff, 8100, .7, 2, 20, [(0, 100)])], 2)
    merged, report = S.add_missing_bank_events(original, additions)
    before, after, extra = map(semantic_events, (original, merged, additions))
    assert after[(1, 0xffff, 10)] == before[(1, 0xffff, 10)]
    assert after[(1, 0xffff, 8100)] == extra[(1, 0xffff, 8100)]
    assert report['added_keys'] == [(1, 0xffff, 8100)]
    repeated, repeat_report = S.add_missing_bank_events(merged, additions)
    assert repeated == merged and repeat_report['added_keys'] == []
    with pytest.raises(ValueError):
        S.add_missing_bank_events(original[:-1], additions)


def test_sound_additions_maps_filter(tmp_path, monkeypatch) -> None:
    """An addition with "maps" reaches only those maps; entries without the field go to every map."""
    monkeypatch.syspath_prepend(str(ROOT / "tools"))
    from build_system.ports import audio
    monkeypatch.setattr(audio, "_player_armor", lambda game: 0)
    monkeypatch.setattr(S, "build_sound_bank",
                        lambda _d, _f, cues, _fl, _a, path, _c=None: path.write_bytes(repr(sorted(cues)).encode()))
    monkeypatch.setattr(S, "add_missing_bank_events", lambda data, extra: (data + b"|" + extra, {}))
    bundle = tmp_path / "bundle"
    for m in audio.MAPS:
        (bundle / "maps" / m).mkdir(parents=True)
        (bundle / "maps" / m / "sounds.dsb").write_bytes(b"base")
    record = {"additions": [
        {"name": "all", "fevs": ["f"], "cues": [[1, 1]], "floors": [], "player_armor": False},
        {"name": "one", "maps": ["m10_02_00_00"], "fevs": ["f"], "cues": [[3, 200000]], "floors": [], "player_armor": False}]}
    audio.additions(tmp_path, record, bundle, tmp_path / "out")
    got = {m: (tmp_path / "out/maps" / m / "sounds.dsb").read_bytes() for m in audio.MAPS}
    assert got["m10_02_00_00"] == b"base|[(1, 1)]|[(3, 200000)]"
    assert got["m18_01_00_00"] == got["m10_01_00_00"] == b"base|[(1, 1)]"

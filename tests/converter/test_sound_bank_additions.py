import os
import struct
import sys
from pathlib import Path

import numpy as np
import pytest
from dsconv import map_sounds as M, sound as S, formats as F
from dsconv.validate import validate_sound_bytes

ROOT = Path(__file__).resolve().parents[2]
GAME = Path(os.environ.get("DS_SOURCE_ROOT", ROOT / "content" / "Dark Souls Remastered"))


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


def test_stream_bank_marks_and_changes_nothing_else(tmp_path):
    silence = [(np.zeros(16, dtype=np.int16), bytes(8 * n), 14 * n) for n in (1, 3, 9)]
    S.write_bank(tmp_path/'bank.dsb', [S.BankEvent(1, 0xffff, 10, .8, 1, 15, [(0, 10), (1, 90)]),
                                       S.BankEvent(1, 0xffff, 11, .8, 1, 15, [(2, 100)])], silence, ['a', 'b', 'c'])
    data = (tmp_path/'bank.dsb').read_bytes()
    marked = S.stream_bank(data, {(1, 10), (1, 11)}, 64)
    assert validate_sound_bytes(marked)['errors'] == []
    old, new = (F.read_container(d, F.SOUND_MAGIC, F.SOUND_VERSION) for d in (data, marked))
    assert [new.section(t) == old.section(t) for t in ('SINF', 'SEVT', 'SVAR', 'SSMP', 'SDAT')] == [False, True, True, False, True]
    assert new.section('SINF', F.SOUND_INFO)[0][4] == F.SOUND_BANK_STREAMED
    # The likelier variant of sound 10 is read ahead; sound 11 has no room beside it.
    assert [s[4] for s in new.section('SSMP', F.SOUND_SAMPLE)] == [0, F.SOUND_SAMPLE_KEEP, 0]


def test_every_map_gets_the_sounds_its_models_ask_for(tmp_path):
    """The recipe's three maps, from the game's sound files: a model that names a sound is enough, no list per map."""
    if not (GAME / 'DarkSoulsRemastered.exe').exists():
        pytest.skip('needs DS_SOURCE_ROOT')
    sys.path.insert(0, str(ROOT / 'tools'))
    from build_system.ports import audio
    packs = {'c0000': [(1, 8000), (8, 1001)], 'wp_a29': [(1, 5100)], 'wp_a43': [(1, 5001), (8, 5201)],
             'wp_a46': [(1, 10400), (1, 10600)], 'wp_a217': [(5, 22200)]}
    # An enemy with a sound of its own project, an object and the Bell Gargoyles, whose sounds are in gargoyle_sounds.dsb.
    others = {'chars/c2560/c2560': (1, 256000000), 'objs/o1208/o1208': (3, 120800001), 'chars/c5350/c5350': (1, 535001001)}

    def model(path, sounds):
        w = F.ContainerWriter(F.CHAR_MAGIC, F.CHAR_VERSION)
        w.add_section('EVNT', b''.join(F.TAE_EVENT.pack(128, 0, 1, 8, 0, struct.pack('<2i8x', *s)) for s in sounds), len(sounds))
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(w.build())
    for name in audio.MAPS:
        folder = tmp_path / 'bundle' / 'maps' / name
        for pack, sounds in packs.items():
            model(folder / 'chars' / 'c0000' / f'{pack}.dsa', sounds)
        for path, sound in others.items():
            model(folder / f'{path}.dsa', [sound])
        w = F.ContainerWriter(F.COLLISION_MAGIC, F.COLLISION_VERSION)
        w.add_section('CTRI', b''.join(F.COLL_TRIANGLE.pack(0, 1, 2, 0, m, 0) for m in (1, 103)), 2)
        (folder / 'collision.dsc').write_bytes(w.build())
        frames = (10 if name == 'm18_01_00_00' else 1) * S.SAMPLE_RATE // 14   # the Asylum: a cue of the opening film
        S.write_bank(folder / 'sounds.dsb', [S.BankEvent(1, 0xffff, 10, .8, 1, 15, [(0, 100)])],
                     [(np.zeros(16, dtype=np.int16), bytes(8 * frames), 14 * frames)], ['sample'])
    report = audio.map_sounds(GAME, tmp_path / 'bundle', tmp_path / 'out')
    for name in audio.MAPS:
        old = (tmp_path / 'bundle' / 'maps' / name / 'sounds.dsb').read_bytes()
        new = (tmp_path / 'out' / 'maps' / name / 'sounds.dsb').read_bytes()
        assert validate_sound_bytes(new)['errors'] == []
        c = F.read_container(new, F.SOUND_MAGIC, F.SOUND_VERSION)
        have = {(e[0], e[3]) for e in c.section('SEVT', F.SOUND_EVENT)}
        assert {s for sounds in packs.values() for s in sounds} <= have, name
        # The Asylum's bank lies in linear memory and has no room for them.
        rest = set() if name == 'm18_01_00_00' else set(others.values())
        assert have & set(others.values()) == rest - ({(1, 535001001)} if name == audio.BURG else set()), name
        assert len(report[name]['left_out']) == (3 if name == 'm18_01_00_00' else 0)
        assert {1, 3} <= {e[2] for e in c.section('SEVT', F.SOUND_EVENT) if e[3] == 5201}, name
        assert semantic_events(old)[(1, 0xffff, 10)] == semantic_events(new)[(1, 0xffff, 10)]
        # Read while playing, but for the bank with the opening film's long cues.
        streamed = c.section('SINF', F.SOUND_INFO)[0][4] & F.SOUND_BANK_STREAMED
        ahead = [s[-1] for s in c.section('SSMP', F.SOUND_SAMPLE) if s[4] & F.SOUND_SAMPLE_KEEP]
        assert (bool(streamed), len(ahead)) == ((False, 0) if name == 'm18_01_00_00' else (True, 1)), name
def test_a_finished_bank_gets_what_the_event_script_plays(tmp_path, monkeypatch):
    if not (GAME / 'sound').is_dir():
        pytest.skip('needs DS_SOURCE_ROOT')
    before = bank(tmp_path/'sounds.dsb', [S.BankEvent(5, 0xffff, 193, .8, 1, 15, [(0, 100)])], 1)
    oath = (5, 123456789)                                    # common event 840, at the player
    monkeypatch.setattr(M, 'script_sounds', lambda events: {oath, (5, 193)})
    report = M.add_script_sounds(GAME, 'm10_01_00_00', tmp_path)
    after = semantic_events((tmp_path/'sounds.dsb').read_bytes())
    assert report['added'] == [(5, 0xffff, 123456789)] and not report['missing']
    assert set(after) == {(5, 0xffff, 193), (5, 0xffff, 123456789)}
    assert after[(5, 0xffff, 193)] == semantic_events(before)[(5, 0xffff, 193)]
    assert M.add_script_sounds(GAME, 'm10_01_00_00', tmp_path)['added'] == []

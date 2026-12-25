import hashlib
from pathlib import Path
from types import SimpleNamespace

import numpy as np
import pytest

from dsconv import music, ambience as AM, sound as SD, formats as F
from dsconv.validate import validate_ambience_bytes


def test_music_exact_split_and_determinism(tmp_path, monkeypatch):
    # Non-block-aligned source loop (also not aligned to 14-sample ADPCM frames).
    sample = SD.FsbSample('music.wav', 3011, 22050, 2, 0, b'', 337, 2999)
    source = np.sin(np.arange(sample.length)[:, None] * np.array([[.01, .02]])).astype(np.float32) * .4
    event = SimpleNamespace(sound_id=180100001)
    fev = SimpleNamespace(name='m180100001', volume=.469894)
    monkeypatch.setattr(music, 'resolve_music', lambda *a: (event, fev, sample, {}))
    monkeypatch.setattr(SD, 'decode_sample', lambda s: source)
    out = tmp_path/'music.dsb'
    report = music.build_music(None, tmp_path, [], out, tmp_path/'cache')
    data = out.read_bytes()
    assert report['intro_samples'] == 337 and report['loop_samples'] == 2663
    assert validate_ambience_bytes(data)['errors'] == []
    c = F.read_container(data, F.AMBIENCE_MAGIC, F.AMBIENCE_VERSION)
    st = c.section('ASTR', F.AMBIENT_STREAM)
    assert [s[2] for s in st] == [337, 2663]
    assert st[0][8:40] == st[1][8:40]  # channel coefficients never change during queueing
    assert all(s[6] == 0 for s in st)
    music.build_music(None, tmp_path, [], out, tmp_path/'cache')
    assert out.read_bytes() == data
    music.build_music(None, tmp_path, [], out, None)
    assert out.read_bytes() == data  # cache not part of content identity


def test_reject_ambiguous_music(tmp_path):
    ev = SimpleNamespace(entity_id=1813800, sound_type=6)
    with pytest.raises(ValueError, match='expected one'):
        music.resolve_music(SimpleNamespace(sounds=[ev, ev]), tmp_path, [], 1813800)


def test_shared_predictors_decode():
    x = (np.sin(np.arange(4000)*.03)*12000).astype(np.int16)
    coef, _ = SD.dsp_encode(x)
    rec = []
    actual, data = SD.dsp_encode(x[339:], coefficients=coef, reconstruction=rec)
    assert np.array_equal(coef, actual)
    assert np.array_equal(SD.dsp_decode(coef, data, len(x)-339), rec[:len(x)-339])
    with pytest.raises(ValueError):
        SD.dsp_encode(x, coefficients=np.full(16, np.nan))


def test_original_boss_music_source():
    root = Path(__file__).resolve().parents[2]/'content/Dark Souls Remastered'
    if not root.exists():
        pytest.skip('original game unavailable')
    from soulstruct.darksouls1r.maps import MSB
    msb = MSB.from_path(root/'map/MapStudio/m18_01_00_00.msb')
    event, fev, sample, hashes = music.resolve_music(msb, root/'sound', ['frpg_sm18'], 1813800)
    assert event.sound_id == 180100001 and fev.name == 'm180100001'
    assert sample.name == 'm180100001.wav'
    assert (sample.length, sample.freq, sample.channels) == (5824512, 44100, 2)
    assert (sample.loop_start, sample.loop_end) == (267324, 5824510)
    assert hashes['frpg_sm18.fev'] == hashlib.sha256((root/'sound/frpg_sm18.fev').read_bytes()).hexdigest()


def test_a_map_takes_its_music_from_the_projects_that_name_it(tmp_path, monkeypatch):
    assert music.map_projects("m10_00_00_00") == ["frpg_sm10", "frpg_m10", "frpg_main"]
    assert "fdlc_sm12" in music.map_projects("m12_01_00_00")
    sounds = [SimpleNamespace(entity_id=e, sound_type=t) for e, t in ((1003800, 6), (1003801, 6), (1003000, 0), (-1, 6))]
    (tmp_path / "music_1.dsb").write_bytes(b"old")

    def build(msb, folder, projects, out, cache, entity):
        if entity == 1003801:
            raise ValueError("no event")
        out.write_bytes(b"track")
        return {"entity": entity}
    monkeypatch.setattr(music, "build_music", build)
    report = music.build_map_music(SimpleNamespace(sounds=sounds), tmp_path, "m10_00_00_00", tmp_path)
    assert list(report["tracks"]) == [1003800] and report["missing"] == {1003801: "no event"}
    assert [p.name for p in tmp_path.glob("music_*.dsb")] == ["music_1003800.dsb"]

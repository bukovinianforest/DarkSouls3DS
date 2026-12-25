"""Places with a short looping wave (MSB sound type 3), the entities of ambient regions, and the sounds a map's objects
take from the project of its area's streams. Needs the game folder."""
import math
import struct

import numpy as np
import pytest

from dsconv import ambience as AM
from dsconv import formats as F
from dsconv import map_sounds as MS
from dsconv import sound as SD
from dsconv.validate import validate_ambience_bytes

FEVS = {"m12_00_00_00": ["frpg_m12", "frpg_sm12", "frpg_main"],
        "m12_01_00_00": ["fdlc_m12", "fdlc_sm12", "frpg_m12", "frpg_sm12", "frpg_main", "fdlc_main"],
        "m17_00_00_00": ["frpg_m17", "frpg_sm17", "frpg_main"], "m18_01_00_00": ["frpg_m18", "frpg_sm18", "frpg_main"]}


def fake_stream(_pcm, _cache):
    return np.zeros((1, 16), np.int16), [bytes(8)], [np.zeros(14, np.int16)]


def ambience(game_dir, map_id, out, monkeypatch, **options):
    """The map's ambience with one silent frame for every stream: encoding them takes minutes."""
    from soulstruct.darksouls1r.maps import MSB

    from dsconv.gamedir import map_file
    monkeypatch.setattr(AM, "encode_stream", fake_stream)
    monkeypatch.setattr(AM, "to_rate", lambda pcm, rate: np.zeros((14, 1), np.int16))
    monkeypatch.setattr(SD, "decode_sample", lambda s: None)
    report = AM.build_ambience(MSB.from_path(game_dir / map_file(map_id)), game_dir / "sound", FEVS[map_id], out, **options)
    data = out.read_bytes()
    assert validate_ambience_bytes(data)["errors"] == []
    return report, F.read_container(data, F.AMBIENCE_MAGIC, F.AMBIENCE_VERSION)


def test_events_give_their_stop_distance_and_definition_volume(game_dir):
    project = SD.read_fev((game_dir / "sound" / "frpg_m12.fev").read_bytes())
    assert len(project.volumes) == len(project.defs)
    bird, insect, wind = (project.events[n] for n in ("o120000020", "o120000011", "a120000001"))
    assert (bird.max_distance, bird.stop_distance) == (24, 19) and insect.stop_distance == 9 and wind.stop_distance == 20
    volume = lambda e: project.volumes[e.defs[0]]
    assert math.isclose(volume(insect), .198, abs_tol=1e-3) and math.isclose(volume(bird), .483, abs_tol=1e-3)
    # An event keeps its own when the next one begins.
    common = SD.read_fev((game_dir / "sound" / "frpg_main.fev").read_bytes()).events
    assert (common["s000008401"].stop_distance, common["s000007800"].stop_distance) == (20, 40)


def test_the_forest_has_its_insects_birds_and_frogs(game_dir, tmp_path, monkeypatch):
    report, c = ambience(game_dir, "m12_00_00_00", tmp_path / "a.dsb", monkeypatch, scripted=True)
    places = c.section("APLC", F.AMBIENT_PLACE)
    assert len(places) == report["places"] == 107 and report["missing"] == []
    assert report["place_sounds"] == [*range(120000011, 120000019), *range(120000020, 120000024), *range(120000030, 120000033)]
    assert {p[1] for p in places} == {-1} and {round(p[6]) for p in places} == {9, 19}
    assert sum(p[5] > 0 for p in places) == 12 and {p[5] for p in places} <= {0, 4}      # spheres
    assert "AENT" not in c.sections                                                      # no region has an entity


def test_oolacile_has_two_places_its_script_switches(game_dir, tmp_path, monkeypatch):
    report, c = ambience(game_dir, "m12_01_00_00", tmp_path / "a.dsb", monkeypatch, scripted=True)
    places = c.section("APLC", F.AMBIENT_PLACE)
    assert len(places) == 102
    # One entry of the map file has no region.
    assert report["missing"] == ["a120000011: no region or definition"]
    assert sorted((p[1], p[0]) for p in places if p[1] > 0) == [(1213810, 120199999), (1213811, 120199999)]


def test_regions_keep_the_entity_the_script_knows(game_dir, tmp_path, monkeypatch):
    _, c = ambience(game_dir, "m17_00_00_00", tmp_path / "a.dsb", monkeypatch, scripted=True)
    entities = [e for e, in c.section("AENT", struct.Struct("<i"))]
    assert len(entities) == len(c.section("AEMT", F.AMBIENT_EMITTER)) and entities.count(1703500) == 1


@pytest.mark.parametrize("map_id", ["m12_00_00_00", "m18_01_00_00"])
def test_a_map_without_an_event_script_keeps_its_file(game_dir, tmp_path, monkeypatch, map_id):
    report, c = ambience(game_dir, map_id, tmp_path / "a.dsb", monkeypatch)
    assert report["places"] == 0 and set(c.sections) == {"AINF", "AEMT", "ASTR", "ACTX"}


def bank(game_dir, map_id, models, sounds, out):
    report = SD.build_sound_bank(game_dir / "sound", MS.projects(map_id, models), sounds, {1}, 0, out, None, SD.LONG_SECONDS,
                                 streamed=True)
    c = F.read_container(out.read_bytes(), F.SOUND_MAGIC, F.SOUND_VERSION)
    samples = c.section("SSMP", F.SOUND_SAMPLE)
    variants = c.section("SVAR", F.SOUND_VARIANT)
    return report, {(e[0], e[3]): [samples[variants[e[4] + k][0]] for k in range(e[5])] for e in c.section("SEVT", F.SOUND_EVENT)}


def test_gates_and_long_cries_are_in_the_bank(game_dir, tmp_path, monkeypatch):
    """The two gates of the forest are in the project of the area's streams; both waves are longer than the six
    seconds of a bank that stays in memory."""
    monkeypatch.setattr(SD, "dsp_encode", lambda pcm: (np.zeros(16, np.int16), bytes((len(pcm) + 13) // 14 * 8)))
    gates = {(3, 211000001), (3, 211100001)}
    report, events = bank(game_dir, "m12_00_00_00", set(), gates, tmp_path / "s.dsb")
    seconds = {k: max(s[2] / s[3] for s in v) for k, v in events.items()}
    assert set(events) == gates and report["skipped_long"] == []
    assert all(6 < s < 8 for s in seconds.values())

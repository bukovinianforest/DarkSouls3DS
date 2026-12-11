"""Bell Gargoyles from the original MSB/EMEVD/PARAM: identities, join landing, fog walls, headers."""
import os
from pathlib import Path
import pytest
from dsconv.gameplay import bell_gargoyles as B
from dsconv import fog_gates, object_collision

ROOT = Path(__file__).resolve().parents[2]
GAME = Path(os.environ.get('DS_SOURCE_ROOT', ROOT/'content/Dark Souls Remastered'))


@pytest.fixture(scope='module')
def source():
    if not (GAME/'map/MapStudio/m10_01_00_00.msb').exists():
        pytest.skip('set DS_SOURCE_ROOT to the original DSR source')
    return B.extract(GAME)


def test_identities_and_generated_header(source):
    parts = source['parts']
    assert {int(k): (v['part'], v['npc'], v['think']) for k, v in parts.items()} == {
        1010800: ('c5350_0000', 535000, 535000),
        1010801: ('c5350_0001', 535001, 535001),
        1010802: ('c5350_0002', 535000, 535000)}
    assert source['souls'] == 10000
    assert source['join_ratio'] == pytest.approx(0.6)
    # 7001 is the only clip with a vertical root track: 20.8 m from the tower to the roof.
    assert source['landing'][1] == pytest.approx(parts[1010801]['position'][1] - 20.81, abs=.01)
    assert B.header(source) == (ROOT/'src/gameplay/boss/bell_gargoyle_source_tables.h').read_text()


def test_fog_walls_and_header(source, tmp_path):
    assert [(f['entity'], f['part'], f['vfx_entity'], f['vfx']) for f in source['fogs']] == [
        (1011990, 'o1403_0000', 1011991, 81003), (1011992, 'o1404_0000', 1011993, 81004)]
    # Collision barriers and VFX are bound to the same removal event (11010001 sets flag 3).
    assert {(e, n) for e, n, _, ev in object_collision.EVENT_BARRIERS if ev == 11010001} == {
        (1011990, 'o1403_0000'), (1011992, 'o1404_0000')}
    assert {(1011991, 81003), (1011993, 81004)} <= set(fog_gates.BINDINGS['m10_01_00_00'])
    assert len(fog_gates.BINDINGS['m10_01_00_00']) <= fog_gates.MAX_GATES
    assert B.fog_header(GAME, tmp_path) == (ROOT/'src/gameplay/boss/bell_gargoyle_fog_source.h').read_text()


def test_bell_lever_and_header(source):
    b = B.bell_extract(GAME)
    # ObjActParam 1202 by model (MSB param -1), ObjAct 11010700 = EMEVD 11010700's own flag.
    assert (b['lever'], b['objact'], b['param'], b['dummy']) == (1011110, 11010700, 1202, 191)
    assert (b['player_clip'], b['object_clip'], b['valid_distance'], b['player_angle']) == (8000, 0, 0.9, 45)
    # The action point stands in front of the lever, facing it (+z in runtime coordinates).
    lever, stand, facing = b['lever_position'], b['stand'], b['facing']
    assert facing == pytest.approx([0, 0, 1], abs=1e-3)
    assert lever[2] - stand[2] == pytest.approx(1.18, abs=.01) and stand[1] == pytest.approx(lever[1])
    # EMEVD 11015170: the bell object sound three times, 0.5-2.0 s apart; the map bank carries it.
    assert (b['bell'], b['sound'], b['sound_repeats'], b['sound_wait']) == (1011111, (3, 130300002), 3, (0.5, 2.0))
    assert B.SOUNDS == {(3, 130300002)}
    assert (b['cutscene'], b['cutscene_both'], b['second_bell'], b['both_bells']) == (100100, 100105, 11400200, 11500200)
    assert B.bell_header(b, B.bell_cutscene_extract(GAME)) == \
        (ROOT/'src/gameplay/progression/parish_bell_source.h').read_text()


def test_bell_cutscene_source(source):
    c = B.bell_cutscene_extract(GAME)
    # REMO scn100100: three cuts; the player in cuts 20 and 30, the bell o1303 in all three. The lever
    # o1202 is a cut-20 root that never moves (checked inside the extract), so it stays static map geometry.
    assert c['cuts'] == [20, 30, 35] and c['poses'] == [0b11, 0b11, 0b10]
    assert sorted(zip(c['roots'], (t.cut_id for t in c['tracks']))) == [
        ('c0000_0000', 20), ('c0000_0000', 30), ('o1303', 20), ('o1303', 30), ('o1303', 35)]
    assert all(t.entity_id == (B.BELL_OBJECT if t.root_name == 'o1303' else 0) for t in c['tracks'])
    # Camera cut lengths 101/231/201 frames at 30 fps; every cut draws some display group.
    assert sorted(c['samples']) == [101, 101, 201, 231, 231]
    assert all(any(g) for g in c['groups'])
    # REMO coordinates are the runtime's on m10: the bell root sits on its MSB part.
    bell = next(t for t in c['tracks'] if t.root_name == 'o1303' and t.cut_id == 35)
    assert bell.frames[0].root_position == pytest.approx(B.bell_extract(GAME)['bell_position'], abs=.1)

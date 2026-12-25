"""Breakable props table and the generated source tables (original MSB / GameParam / TAE)."""
import os
from pathlib import Path

import pytest

from dsconv import breakables as B

ROOT = Path(__file__).resolve().parents[2]
GAME = Path(os.environ.get('DS_SOURCE_ROOT', ROOT / 'content/Dark Souls Remastered'))
HEADER = ROOT / 'src/gameplay/props/breakable_source_tables.h'


@pytest.fixture(scope='module')
def game():
    if not (GAME / 'map/MapStudio/m10_01_00_00.msb').exists():
        pytest.skip('set DS_SOURCE_ROOT to the original DSR source')
    from dsconv.gameparam import scan_gameparam
    tables, _ = scan_gameparam(GAME)
    return {'params': tables['ObjectParam'].rows, 'cache': {}}


def table(game, map_name):
    from soulstruct.darksouls1r.maps import MSB
    if map_name not in game['cache']:
        msb = MSB.from_path(GAME / f'map/MapStudio/{map_name}.msb')
        map_id = B.MAP_IDS[map_name]
        game['cache'][map_name] = B.breakable_table(msb, game['params'], map_id, obj_dir=GAME / 'obj',
                                                    area_events=B.area_fev_events(GAME, map_id))
    return game['cache'][map_name]


def test_counts_per_map(game):        # 407-1, 25, 86-5
    assert len(table(game, 'm10_01_00_00')) == 406
    assert len(table(game, 'm10_02_00_00')) == 25
    assert len(table(game, 'm18_01_00_00')) == 81


def test_rule_values(game):
    t = {e.entity_id: e for e in table(game, 'm10_01_00_00')}
    assert t[1011502].model == 1155 and t[1011502].defense == 0 and t[1011502].hp == 1
    assert 1011010 not in t and 1011000 in t and 1011103 in t
    a = {e.entity_id for e in table(game, 'm18_01_00_00')}
    assert not a & B.EXCLUDED_ENTITIES
    assert all(e.model not in (8510, 8511) for e in table(game, 'm18_01_00_00'))
    # MSB object order is the save-bit order: the table follows it.
    from soulstruct.darksouls1r.maps import MSB
    msb = MSB.from_path(GAME / 'map/MapStudio/m10_01_00_00.msb')
    order = {p.name: i for i, p in enumerate(msb.objects)}
    idx = [order[e.part_name] for e in table(game, 'm10_01_00_00')]
    assert idx == sorted(idx)


def test_flags_and_sound(game):
    a = table(game, 'm18_01_00_00')
    assert (B.FLAG_PLAYER_COLLIDE, B.FLAG_CHR_HIT, B.FLAG_CAM_HIT) == (1, 2, 4)
    assert sum(e.flags & B.FLAG_PLAYER_COLLIDE != 0 for e in a) == 4   # o8400 x2, o8403 x2
    assert all(e.sound_event == e.model * 100000 for e in a if e.sound_event)
    assert all(e.sound_event for e in a)                               # every area model has its FEV event
    t = table(game, 'm10_01_00_00')
    assert {e.flags for e in t if e.model in (1000, 1001, 1321)} == {B.FLAG_CHR_HIT}   # camHit 0
    assert all(e.flags & B.FLAG_CHR_HIT for e in t)


def test_geometry(game):
    for e in table(game, 'm10_01_00_00') + table(game, 'm18_01_00_00'):
        assert all(h > 0 for h in e.box_half)
        q = e.rotation_q
        assert abs(sum(v * v for v in q) - 1) < 1e-6
    barrel = next(e for e in table(game, 'm10_01_00_00') if e.entity_id == 1011000)
    assert barrel.position == pytest.approx([59.19, 17.09, 123.30], abs=.02)   # runtime basis: z mirrored


def test_source_tables(game):
    d = B.source_data(GAME)
    assert d['atk_pc'][304] == 1 and d['atk_pc'][310] == 1 and d['atk_pc'][313] == 1
    assert d['atk_npc'][223250] == 200 and d['atk_npc'][5110] == 100 and d['atk_npc'][5000] == 0
    assert max(d['atk_pc'].values()) <= 100 and sum(1 for v in d['atk_npc'].values() if v == 100) == 1074
    anims = [a for a, _s, _e in d['roll_windows']]
    assert anims == [698, 700, 701, 702, 703, 710, 711, 712, 713, 720, 721, 722, 723, 735, 736, 737, 738,
                     740, 741, 742, 743, 900, 1790]
    w = {a: (s, e) for a, s, e in d['roll_windows']}
    assert w[700] == pytest.approx((0.1333, 0.4333), abs=1e-3) and w[1790] == pytest.approx((0, 0.4), abs=1e-3)
    bone, pos = d['dummy8']
    assert bone == 17 and pos == pytest.approx([0, 1.286, 0.2132], abs=2e-3)
    assert d['roll_radius'] == pytest.approx(0.7)


def test_source_tables_generated_match(game, tmp_path):
    d = B.source_data(GAME)
    out = tmp_path / 'breakable_source_tables.h'
    B.write_source_tables(out, d['atk_pc'], d['atk_npc'], d['roll_windows'], d['dummy8'], d['roll_radius'])
    assert out.read_text() == HEADER.read_text()
    assert B.source_tables_text(d['atk_pc'], d['atk_npc'], d['roll_windows'], d['dummy8'], d['roll_radius']) == out.read_text()


def test_map_numbers():
    assert B.map_number("m10_00_00_00") == 1000 and B.map_number("m12_00_00_01") == 1200
    assert B.area_fev(1201) == "fdlc_m12" and B.area_fev(1402) == "frpg_m14"
    for name in ("m99_00_00_00", "m10", "o1000"):
        with pytest.raises(ValueError):
            B.map_number(name)


def test_the_event_script_keeps_its_own_objects(game):
    from soulstruct.darksouls1r.maps import MSB
    every = table(game, 'm10_02_00_00')
    left = B.breakable_table(MSB.from_path(GAME / 'map/MapStudio/m10_02_00_00.msb'), game['params'], 1002,
                             obj_dir=GAME / 'obj', scripted=frozenset({every[0].part_name}))
    assert [e.part_name for e in left] == [e.part_name for e in every[1:]]

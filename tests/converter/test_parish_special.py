"""Parish special roster from the original MSB/PARAM: every ordinary Balder Knight placement."""
import os
from pathlib import Path
import pytest
from dsconv.gameplay import parish_special as P

ROOT = Path(__file__).resolve().parents[2]


def test_parish_balders_and_generated_header(tmp_path):
    game = Path(os.environ.get('DS_SOURCE_ROOT', ROOT/'content/Dark Souls Remastered'))
    if not (game/'map/MapStudio/m10_01_00_00.msb').exists():
        pytest.skip('set DS_SOURCE_ROOT to the original DSR source')
    d = P.extract(game, tmp_path)
    balders = {a['msb_part']: a for a in d['actors'] if a['model'] == 'c2560'}
    # c2560_0000 (entity 1010900) is the Black Phantom tendency variant and stays out.
    assert sorted(balders) == ['c2560_0001', 'c2560_0003', 'c2560_0004', 'c2560_0005',
                               'c2560_0006', 'c2560_0007', 'c2560_0008']
    think = {'c2560_0001': 256002, 'c2560_0003': 256008, 'c2560_0004': 256002, 'c2560_0005': 256007,
             'c2560_0006': 256003, 'c2560_0007': 256000, 'c2560_0008': 256002}
    for part, actor in balders.items():
        assert actor['npc_param'] == P.BALDER_NPC[part]
        assert actor['think_param'] == think[part]
        assert set(actor['attacks']) == P.BALDER_ATTACKS[actor['npc_param']]
        assert actor['source_entity'] == -1
        assert actor['spawn_policy'] == 'MSB placement, no source death event (returns after a rest)'
    # Placements that share an NpcParam share one rated AtkParam set: the roster did not add rows.
    assert len(d['attacks']) == len({a['id'] for a in d['attacks']}) == 44
    assert P.header(d) == (ROOT/'src/gameplay/progression/parish_special_tables.h').read_text()

"""Numeric source extraction is deterministic and preserves source melee and firebomb bindings."""
from pathlib import Path
import os
import pytest
from dsconv.gameplay.burg_encounters import extract, header, save_key, PARTS


def test_burg_melee_source_and_rewards(tmp_path):
    root=Path(__file__).resolve().parents[2]
    game=Path(os.environ.get('DS_SOURCE_ROOT', root/'content/Dark Souls Remastered'))
    if not (game/'map/MapStudio/m10_01_00_00.msb').exists():
        pytest.skip('original DSR source unavailable')
    data=extract(game,tmp_path/'first')
    again=extract(game,tmp_path/'second')
    assert data==again
    assert header(data).encode()==(root/'src/gameplay/progression/burg_encounter_tables.h').read_bytes()
    assert len(data['actors'])==len(PARTS)
    assert {x['msb_part'] for x in data['actors']}==set(PARTS)
    assert len({save_key(x) for x in PARTS})==len(PARTS)
    from dsconv.gameparam import scan_gameparam
    tables,_=scan_gameparam(game)
    for actor in data['actors']:
        assert actor['source_entity']=={'c2550_0042':1010200, 'c2550_0016':6010, 'c2500_0006':1010111}.get(actor['msb_part'], -1)
        assert actor['save_key']==(actor['source_entity'] if actor['source_entity']>0 else save_key(actor['msb_part']))
        assert actor['goal']==tables['NpcThinkParam'].rows[actor['think_param']]['battleGoalID']
        assert actor['souls']==tables['NpcParam'].rows[actor['npc_param']]['getSoul']
        assert actor['hp']==tables['NpcParam'].rows[actor['npc_param']]['hp']
        assert 0<len(actor['attacks'])<=11
        if actor['model']=='c2540':
            assert 3008 in actor['attacks']
            if actor['offset']:assert 13008 not in actor['attacks']
            assert 3010+actor['offset'] in actor['attacks']
        # Empty MSB draw groups are legitimate; preserve the four source words.
        assert len(actor['draw_groups'])==4
        assert all(0<=word<=0xffffffff for word in actor['draw_groups'])
    ambush=data['ambush']
    assert (ambush['entity'],ambush['event'],ambush['wake_region'],ambush['nest_trigger'],ambush['nest_region'],ambush['command'])==(
        1010111,11015112,1012122,1012121,1012120,10)
    axe=next(x for x in data['actors'] if x['msb_part']=='c2540_0015')
    assert axe['display_mask']==2 and axe['offset']==10000 and axe['goal']==254001
    assert [(x['lot'],x['flag'],x['item'],x['count']) for x in data['treasures']]==[
        (1010440,51010440,400,1),(1010070,51010070,401,1),(1010130,51010130,1401000,1),(1010160,51010160,147,1),
        (1010260,51010260,294,4),
        # Parish: Mystery Key, Large Soul, Knight Shield, Basement Key, Halberd, Nameless Soldier soul, Fire Keeper Soul.
        (1010000,51010000,2017,1),(1010280,51010280,401,1),(1010300,51010300,1451000,1),(1010140,51010140,2001,1),
        (1010520,51010520,1100000,1),(1010500,51010500,403,1),(1010050,51010050,396,1)]
    # Lot 1010040 (Humanity) waits for jar 1011502 in EMEVD 11010400; it must not be a plain pickup.
    assert 1010040 not in {x['lot'] for x in data['treasures']}

    bomb=data['firebomb']
    assert (bomb['clip'],bomb['dummy'],bomb['judge'],bomb['behavior'])==(3008,1,180,225400180)
    assert (bomb['bullet'],bomb['child'],bomb['attack'])==(25400,25402,25400)
    assert bomb['time']==pytest.approx(1.4666666984558105)
    assert (bomb['speed'],bomb['gravity'])==(10,10)
    assert bomb['blast_radius']==pytest.approx(.4) and bomb['blast_max_radius']==pytest.approx(1.4)
    attack=next(a for a in data['attacks'] if a['id']==25400)
    assert (attack['physical'],attack['fire'],attack['stamina'],attack['unblockable'])==(0,140,40,False)
    actor=next(a for a in data['actors'] if a['msb_part']=='c2540_0000')
    assert (actor['npc_param'],actor['think_param'],actor['goal'],actor['display_mask'])==(254012,254002,254002,1)

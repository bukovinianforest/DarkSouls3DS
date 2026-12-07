"""Native facts are pinned to the local DSR EXE and original parameter/TAE rows."""
import hashlib
import json
import os
import struct
from pathlib import Path
import pytest
from dsconv.gameplay.melee_equipment import extract, header
from dsconv.gameplay.native_damage import extract as native
from dsconv.character import parse_tae_ds1


ROOT=Path(__file__).resolve().parents[2]


@pytest.fixture(scope='module')
def game():
    p=Path(os.environ.get('DSR_GAME_DIR',ROOT/'content/Dark Souls Remastered'))
    if not (p/'DarkSoulsRemastered.exe').is_file():pytest.skip('original DSR data not supplied')
    return p


def test_native_resource_constants_and_table(game):
    facts=native(game/'DarkSoulsRemastered.exe')['resources']
    s=facts['stamina']
    assert s['base_regen']==45 and s['minimum']==-50 and s['tae_rate_event']==225
    assert s['default_percent']==100
    assert s['locomotion_exhaustion_seconds']==3
    assert 'kSprintExhaustionSeconds=3.000000000f' in (ROOT/'src/gameplay/combat/equipment_source_tables.h').read_text()
    assert s['heavy_multiplier']==pytest.approx(.8) and s['overloaded_multiplier']==pytest.approx(.7)
    assert 'trunc(delta)' in s['accumulator']
    assert facts['movement']['class_rows']==[16,0,5,10,15]
    assert facts['movement']['supported_classes']==[1,2,3,4]
    assert facts['poise']['base_recovery_seconds']==5 and facts['poise']['reset_hold_flag']==71
    guard=facts['guard']['actions']
    assert guard==[[0]*12,[0,1,3,3,4,1,3,3,1,3,4,3],
                  [0,1,1,3,3,1,3,3,1,3,4,3],[0,1,1,3,3,1,3,3,1,3,4,3],
                  [0,1,1,1,3,1,3,3,1,3,4,3]]
    regions={r['name']:r for r in facts['functions']}
    assert regions['guard_action_table']['rva']==0x2dc2a0
    assert regions['guard_action_query']['rva']==0x38cc27
    assert facts['guard']['active_flag']==3 and facts['guard']['active_mask']==2
    assert regions['guard_active_flag']['sha256']=='fc7812fe613912a7de37cbcd1fedc477bce6b0409aee4ea3625297fc0b128276'
    assert regions['guard_break_damage']['rva']==0x2dd220
    breaking=facts['guard']['break_damage']
    assert breaking['thresholds']=={'4':[130,140,200],'6':[115,125,155],'7':[115,125,155]}
    assert breaking['default_threshold']==-1000 and breaking['weapon_motion_offset']==0xe3
    assert regions['poise_update']['sha256']=='4f22078cfecec2ed38e5c2f7562ccc7aca31be4131e2487d81a0fd728348dec7'
    assert regions['weight_class']['rva']==0x2dff10


def test_exported_equipment_resources_are_source_values(game):
    data=extract(game)
    assert data==extract(game)
    assert data==json.loads((ROOT/'data/gameplay/asylum/melee_equipment.json').read_text())
    assert header(data)==(ROOT/'src/gameplay/combat/equipment_source_tables.h').read_text()
    assert data['knight']['poise']==46
    assert data['knight']['poise_recovery']==3.2804994583129883
    delay=5
    for a in data['armor']:delay*=1+a['poise_recovery']
    assert delay==pytest.approx(3.2805)
    weapons={r['id']:r for r in data['equipment']}
    assert weapons[202000]['base_poise']==20
    assert weapons[1452000]['guard_level']==4 and weapons[1452000]['guard_motion']==0
    for id in (1452000,1454000):
        assert weapons[id]['motion']==48
        assert data['knight']['stats']['baseStr']>=weapons[id]['required_strength']
        assert data['knight']['stats']['baseDex']>=weapons[id]['required_dexterity']
    assert [r['clips'] for r in data['roll_classes']]==[
        [700,701,702,703],[710,711,712,713],[720,721,722,723],[730,731,732,733]]
    attacks={r['id']:r for r in data['npc_attacks']}
    assert (attacks[250000]['poise'],attacks[250000]['damage_level'])==(10,1)
    assert (attacks[223201]['poise'],attacks[223201]['damage_level'])==(20,1)
    assert (attacks[223202]['poise'],attacks[223202]['damage_level'])==(60,6)
    for s in data['sources']:
        assert hashlib.sha256((game/s['file']).read_bytes()).hexdigest()==s['sha256']


def test_original_tae_regen_and_load_variants(game):
    from soulstruct.containers import Binder
    entry=next(e for e in Binder.from_path(game/'chr/c0000.anibnd.dcx').entries
               if e.name.replace('\\','/').rsplit('/',1)[-1]=='a00.tae')
    clips=parse_tae_ds1(entry.data)
    for base in (700,710,720,730):
        for i in range(base,base+4):
            rate=[e for e in clips[i] if e.type==225]
            assert len(rate)==1 and rate[0].start==0 and rate[0].params[0]==0
            iframe=[e for e in clips[i] if e.type==0 and struct.unpack_from('<i',e.params)[0]==8]
            if base==730:assert not iframe
            else:
                assert len(iframe)==1 and iframe[0].start==0 and iframe[0].end==pytest.approx(11/30)
    for i in (1,100):
        rate=[e for e in clips[i] if e.type==225]
        assert len(rate)==1 and rate[0].params[0]==20
        active=[e for e in clips[i] if e.type==0 and struct.unpack_from('<i',e.params)[0]==3]
        assert len(active)==1 and active[0].start==0
    for i,time in ((140,10/30),(141,27/30),(142,49/30)):
        rate=[e for e in clips[i] if e.type==225]
        assert [e.params[0] for e in rate]==[0,20]
        assert rate[0].end==pytest.approx(time) and rate[1].start==pytest.approx(time)

"""Pinned native completion facts used by the existing Hollow GOAL adapter."""
import os
from pathlib import Path
import pytest
from dsconv.gameplay.native_damage import extract


def test_original_common_attack_queries():
    root=Path(os.environ.get('DSR_GAME_DIR','content/Dark Souls Remastered'))
    if not root.is_dir():pytest.skip('original DSR source not supplied')
    first=extract(root/'DarkSoulsRemastered.exe')
    assert first==extract(root/'DarkSoulsRemastered.exe')
    facts=first['common_attack']
    assert facts['tae0_flag']==23 and facts['hit_branch_rva']==0x60c243
    assert facts['distance_enum']=={'-1':'Near','-2':'Middle','-3':'Far','-4':'Out','-5':'FLT_MAX'}
    assert [(q['name'],q['rva']) for q in facts['queries']][:3]==[
        ('distance_enum',0x52c060),('distance',0x5b2a30),('target_angle',0x5c7470)]
    assert len(facts['queries'])==6
    assert 'end-of-clip' in facts['port_constraints'] and 'move-cancel' in facts['unsupported']
    load=first['action_gradient']['equipment_load']
    assert load['constants']=={'base':40.0,'per_endurance':1.0,'light':.25,'medium':.5,'limit':1.0}
    assert [q['rva'] for q in load['queries']]==[0x3611e0,0x362c80,0x2dfeb0,0x2dff70]
    assert load['player_vtable_offset']==0x580 and load['endurance_offset']==0x50


def test_unknown_executable_rejected(tmp_path):
    unknown=tmp_path/'unknown.exe';unknown.write_bytes(b'MZ unreviewed executable')
    with pytest.raises(ValueError,match='unreviewed DSR executable'):
        extract(unknown)

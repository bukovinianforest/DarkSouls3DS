import json
from pathlib import Path
from types import SimpleNamespace
import pytest
from dsconv.player_body import bindings,header,NAKED_PARTS
from dsconv.player import shared_body_tpfs

def test_visibility_contract_source_groups(monkeypatch):
 from soulstruct.flver import FLVER
 def fake(data):
  names=json.loads(data)
  return SimpleNamespace(meshes=[SimpleNamespace(material=SimpleNamespace(name=n)) for n in names])
 monkeypatch.setattr(FLVER,'from_bytes',fake)
 armor=[dict(part='HD_A_9550',hides=[]),dict(part='BD_A_9550',hides=[40]),dict(part='AM_A_9550',hides=[]),dict(part='LG_M_9550',hides=[])]
 parts=[(n,json.dumps(['body','#40#']).encode(),None) for base in NAKED_PARTS for n in (base,base+'_M')]
 parts+=[('WP_A_0204',b'not-a-flver','R_Weapon')]
 rows,groups=bindings(parts,armor)
 assert len(rows)==16 and len(groups)<=18
 assert len({g['bit'] for g in groups})==len(groups)
 for x in rows:
  base=x['part'][:-2] if x['part'].endswith('_M') else x['part']
  assert x['hidden_by']&(1<<NAKED_PARTS.index(base))
  if x['source_flag']==40:assert x['hidden_by']&2
  assert x['hollow']==x['part'].endswith('_M')
 assert 'kBodyBits' in header(groups)


def test_selected_armor_defenses_match_existing_native_binding():
 from dsconv.gameplay.equipment_loadout import header as equipment_header
 # Exact row layout preserves neutral/strike/slash/thrust ordering.
 data={'armor':[dict(id=390000,slot=4,weight=4.2,defense=[14,13.3,16.24,13.72,6,8,5],poise=8,recovery=-.1,durability=400)],'rings':[]}
 h=equipment_header(data)
 assert '{390000,4,' in h and '13.300000000f,16.240000000f' in h


def test_sacrifice_source_binding_and_generated_support(game_dir):
 from dsconv.gameplay.equipment_loadout import extract, header
 data=extract(game_dir)
 ring=next(r for r in data['rings'] if r['id']==126)
 assert (ring['effect'],ring['state'],ring['supported'],ring['break_on_remove']) == (2130,159,True,False)
 assert ring['weight']==0 and ring['hp']==ring['stamina']==ring['load']==1
 assert ring['defense']==[1,1,1,1]
 target=Path(__file__).resolve().parents[2]/'src/gameplay/combat/loadout_source_tables.h'
 assert target.read_text()==header(data)

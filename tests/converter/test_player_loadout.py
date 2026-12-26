import json
from pathlib import Path
from types import SimpleNamespace
import pytest
from dsconv.player_body import bindings,header,NAKED_PARTS
from dsconv.player import shared_body_tpfs

def _fake_flver(monkeypatch):
 from soulstruct.flver import FLVER
 monkeypatch.setattr(FLVER,'from_bytes',lambda data:SimpleNamespace(
  meshes=[SimpleNamespace(material=SimpleNamespace(name=n)) for n in json.loads(data)]))

def test_visibility_contract_source_groups(monkeypatch):
 """A naked mesh belongs to its slot (worn: hidden) and to the invisibleFlag its material names, when a
 piece can set that flag; the undead body is a group of its own; the weapon part is no body mesh."""
 _fake_flver(monkeypatch)
 armor=[dict(part='HD_A_9550',hides=[],id=1,slot=1,bit=0),dict(part='BD_A_9550',hides=[40],id=2,slot=2,bit=1),
        dict(part='AM_A_9550',hides=[],id=3,slot=3,bit=2),dict(part='LG_M_9550',hides=[],id=4,slot=4,bit=3)]
 parts=[(n,json.dumps(['body','#40#','#41#']).encode(),None) for base in NAKED_PARTS for n in (base,base+'_M')]
 parts+=[('WP_A_0204',b'not-a-flver','R_Weapon')]
 rows,groups=bindings(parts,armor)
 assert len(rows)==24 and len({g['bit'] for g in groups})==len(groups)==16
 for x in rows:
  base=x['part'][:-2] if x['part'].endswith('_M') else x['part']
  assert x['slot']==NAKED_PARTS.index(base)+1
  assert x['flag']==(40 if x['mesh']==1 else -1)      # no piece sets flag 41
  assert x['hollow']==x['part'].endswith('_M')
 text=header(dict(groups=groups,armor=[dict(p,armor=p['id']) for p in armor],pack_armor=[]))
 assert 'kBodyBits' in text


def test_naked_parts_keep_their_bits_whatever_the_hair(monkeypatch):
 # The head is in every hair variant: a hood that hides hair must not change the bits of the body parts.
 _fake_flver(monkeypatch)
 armor=[dict(part='HD_A_9550',hides=[4],bit=0),dict(part='BD_A_9550',hides=[],bit=1),
        dict(part='AM_A_9550',hides=[],bit=2),dict(part='LG_M_9550',hides=[],bit=3)]
 parts=[(n,json.dumps(['body']).encode(),None) for base in NAKED_PARTS for n in (base,base+'_M')]
 hair=[(n,json.dumps(['#4#']).encode(),None) for n in ('HR_M_0001','HR_M_0001_M')]
 bald={x['part']:x['bit'] for x in bindings(parts,armor)[0]}
 haired={x['part']:x['bit'] for x in bindings(parts+hair,armor)[0]}
 assert {p:haired[p] for p in bald}==bald and len(set(bald.values()))==8
 assert not {haired['HR_M_0001'],haired['HR_M_0001_M']}&set(bald.values())


def test_selected_armor_defenses_match_existing_native_binding():
 from dsconv.gameplay.equipment_loadout import header as equipment_header
 # Exact row layout preserves neutral/strike/slash/thrust ordering.
 data={'armor':[dict(id=390000,slot=4,weight=4.2,defense=[14,13.3,16.24,13.72,6,8,5],poise=8,recovery=-.1,durability=400,worn=None)],'rings':[],'critical_rate':1.3,'bow_range_rate':.65,'eye_heal':30,'eye_drains':[dict(weapon=450000,effect=6720,heal=7,seconds=.5)]}
 h=equipment_header(data)
 assert '{390000,4,4.2' in h and '14.0f,13.3f,16.24f,13.72f,6.0f,8.0f,5.0f' in h


def test_sacrifice_source_binding_and_generated_support(game_dir):
 from dsconv.gameplay.equipment_loadout import extract, header
 data=extract(game_dir)
 ring=next(r for r in data['rings'] if r['id']==126)
 assert (ring['effect'],ring['state'],ring['supported'],ring['break_on_remove']) == (2130,159,True,False)
 assert ring['weight']==0 and ring['worn'] is None        # its effect is the death rule, not a rate
 target=Path(__file__).resolve().parents[2]/'src/gameplay/combat/loadout_source_tables.h'
 assert target.read_text()==header(data)


def test_rings_with_a_rule_of_the_engine(game_dir):
 """116, 117, 124, 128 and 138 have no numbers the armor code applies; what the port does with them hangs on these rows."""
 from dsconv.gameplay.equipment_loadout import extract
 data=extract(game_dir);rings={r['id']:r for r in data['rings']}
 assert all(rings[i]['supported'] for i in (116,117,124,128,138))
 assert {i:rings[i]['effect'] for i in (116,117,124,128,138)}=={116:2060,117:36,124:2111,128:2121,138:2200}
 assert (rings[116]['state'],rings[128]['state'])==(194,115)
 assert rings[124]['sight']==70 and sum(r['sight'] for r in rings.values())==70
 assert data['critical_rate']==pytest.approx(1.3)


def test_rings_of_items2_have_native_rules(game_dir):
 """119 Hawk (bowDistRate 65, state 168), 142 Evil Eye (2241 heals 30, state 199, three drain weapons), 145 (maxDurability 10)."""
 from dsconv.gameplay.equipment_loadout import extract
 data=extract(game_dir);rings={r['id']:r for r in data['rings']}
 assert all(rings[i]['supported'] for i in (119,142,145))
 assert (rings[119]['effect'],rings[119]['state'],rings[142]['effect'],rings[142]['state'],rings[145]['effect'])==(2080,168,2240,199,2270)
 assert data['bow_range_rate']==pytest.approx(.65) and data['eye_heal']==30
 assert {(d['weapon'],d['effect'],d['heal']) for d in data['eye_drains']}=={(450000,6720,7),(703000,6990,5),(856000,6730,10),(857000,6730,10)}
 assert {i for i,r in rings.items() if not r['supported']}=={102,103,130,137,139,141,144}

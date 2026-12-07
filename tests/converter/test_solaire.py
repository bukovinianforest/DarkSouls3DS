"""Only the first Solaire meeting's real source/resources; no route matrix."""
import json
import os
from pathlib import Path
import pytest
from dsconv.gameplay.solaire import extract,TALK_STATES,combat_header
from dsconv import formats as F
from dsconv.validate import validate_character_bytes
from dsconv.dialogue_voice import voice_ids
from dsconv.gameplay.humanoid_equipment import header


@pytest.fixture(scope='module')
def source(tmp_path_factory):
    game=Path(os.environ.get('DS_SOURCE_ROOT','content/Dark Souls Remastered'))
    if not game.is_dir():pytest.skip('local DSR source required')
    out=tmp_path_factory.mktemp('solaire-source')
    return extract(game,out),out


def test_first_meeting_source_commands_and_gift(source):
    data,out=source
    assert (data['entity'],data['npc'],data['chara_init'],data['idle'])==(6001,6000,6000,7845)
    assert tuple(c['state'] for c in data['talk']['conversations'])==TALK_STATES
    assert data['gift']==dict(lot=1000,item=100,count=1,flag=50000000)
    assert len(voice_ids((out/'solaire.odlg').read_bytes()))==32
    assert data['effects'][34]==[(11010591,1)]


def test_mandatory_treasure_and_source_threshold(source):
    data,_=source
    facts=data['combat']
    assert facts['threshold']==0.8999999761581421 and facts['souls']==1000
    assert [r['lot'] for r in facts['lots']]==list(range(6000,6009))
    assert [r['get_item_flag'] for r in facts['lots']]==[50006000]*4+[50006001]*3+[50000000,50006002]
    assert [r['slots'][0]['item'] for r in facts['lots']]==[160000,161000,162000,163000,206000,1472000,1365000,100,500]
    assert [r['clip'] for r in facts['death']]==[6000,6100,6001,6101,6010,6110,6011,6111,6030,6130,6031,6131,6020,6120,6021,6121,6055,6155]
    repo=Path(__file__).resolve().parents[2]
    assert combat_header(facts)==(repo/'src/gameplay/progression/solaire_loot_source.h').read_text()


def test_original_appearance_placement_and_exported_bindings():
    folder=os.environ.get('DS_SOLAIRE_ASSET')
    if not folder:pytest.skip('converted Solaire source resources required')
    out=Path(folder);report=json.loads((out/'chars/solaire-resources.json').read_text())
    assert report['source_equipment']==dict(zip(('equip_Helm','equip_Armer','equip_Gaunt','equip_Leg'),(160002,161002,162002,163002)))
    assert [q['part'] for q in report['armor_meshes']]==['HD_M_9280','BD_M_9280','AM_M_9280','LG_M_9280']
    assert [w['part'] for w in report['weapons']]==['WP_A_0231','WP_A_1511']
    assert report['placement']['draw_parent']=='h1114B1'
    assert report['placement']['draw_groups']==[1,0,0,1966080]
    repo=Path(__file__).resolve().parents[2]
    assert header(report['equipment'],entity=6001)==(repo/'src/gameplay/combat/solaire_source_tables.h').read_text()
    path=out/'chars/n6001/n6001.dsa';blob=path.read_bytes()
    assert not validate_character_bytes(blob,path.parent)['errors']
    c=F.read_container(blob,F.CHAR_MAGIC,F.CHAR_VERSION)
    ids={r[0] for r in c.section('ANIM',F.CHAR_ANIM)}
    assert {7845,6000,6100,6001,6101,6020,6120,2000,233000,234000,200,500}<=ids
    assert len(c.section('INST',F.CHAR_INSTANCE))==1

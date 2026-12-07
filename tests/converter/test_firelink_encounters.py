from pathlib import Path
import json
import os
import pytest
from dsconv.gameplay.firelink_encounters import extract, header, PARTS
from dsconv.gameplay import burg_encounters as burg
from dsconv.gameplay.oscar_dialogue import HEADER
from dsconv.dialogue_voice import voice_ids
from dsconv import formats as F
from dsconv.validate import validate_character_bytes


@pytest.fixture(scope='module')
def source(tmp_path_factory):
    game=os.environ.get('DS_SOURCE_ROOT')
    if not game:pytest.skip('actual DSR source required')
    out=tmp_path_factory.mktemp('firelink-source')
    return extract(Path(game),out),out


def test_source_identities_and_no_added_placements(source):
    data,_=source
    assert tuple(a['msb_part'] for a in data['actors'])==PARTS
    assert [a['source_entity'] for a in data['actors']]==[1020160,1020161,1020163,1020165,1020166,1020190,-1]
    assert len({a['save_key'] for a in data['actors']})==7
    rat=data['actors'][-1]
    assert (rat['model'],rat['npc_param'],rat['think_param'],rat['goal'],rat['hp'])==('c1201',120100,120100,120100,80)
    assert rat['attacks']==[3000,3001,3002,3003]
    assert data['merchant']['entity']==6240 and data['merchant']['model']=='c2510'


def test_shop_is_real_param_range(source):
    data,_=source
    assert [s['row'] for s in data['shop']]==list(range(1200,1221))
    assert (data['shop'][0]['item'],data['shop'][0]['price'])==(270,300)
    assert (data['shop'][7]['quantity'],data['shop'][7]['flag'])==(4,11017190)
    assert (data['shop'][11]['quantity'],data['shop'][11]['flag'])==(1,11027020)
    assert all(s['quantity']==-1 for i,s in enumerate(data['shop']) if i not in (7,11))


def test_current_generated_header_matches_source(source):
    data,_=source
    root=Path(__file__).resolve().parents[2]
    assert (root/'src/gameplay/progression/firelink_encounter_tables.h').read_text()==header(data)
    assert header(data)==header(json.loads(json.dumps(data)))


def test_odlg_capacity_and_source_voices(source):
    _,out=source
    data=(out/'merchant.odlg').read_bytes()
    assert HEADER.unpack_from(data)[2]<=64
    # Greeting/Talk plus the five already exported source farewell branches.
    # The frozen c18deb5fc42c1bd1 bank has these same24 voices (not only the
    # original three conversation states'11 voices).
    assert len(voice_ids(data))==24


def test_burg_converter_default_unchanged(tmp_path):
    game=os.environ.get('DS_SOURCE_ROOT')
    if not game:pytest.skip('actual DSR source required')
    data=burg.extract(Path(game),tmp_path)
    root=Path(__file__).resolve().parents[2]
    assert burg.header(data)==(root/'src/gameplay/progression/burg_encounter_tables.h').read_text()


def test_converted_models_and_real_attack_windows(source):
    data,_=source
    folder=os.environ.get('DS_FIRELINK_ASSET')
    if not folder:pytest.skip('converted Firelink assets required')
    root=Path(folder)
    for model in ('c2540','c2550','c1201','c2510'):
        path=root/'chars'/model/(model+'.dsa')
        blob=path.read_bytes()
        assert not validate_character_bytes(blob,path.parent)['errors']
        container=F.read_container(blob,F.CHAR_MAGIC,F.CHAR_VERSION)
        animations=container.section('ANIM',F.CHAR_ANIM)
        available={a[0] for a in animations}
        assert {0,2200,2250}<=available
        for npc in (n for n in data['actors'] if n['model']==model):
            assert set(npc['attacks'])<=available
        if model=='c1201':
            # Generic target capsule comes from NpcParam. No fabricated ragdoll mapper.
            assert 'BDV1' not in container.sections
            assert len(container.section('ATK1',F.CHAR_ATTACK))>=4

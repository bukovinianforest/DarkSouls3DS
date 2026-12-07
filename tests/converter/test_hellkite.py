"""Focused real-source bridge dependencies. No whole-game acceptance matrix."""
import os
import json
from pathlib import Path
import pytest
from dsconv.gameplay import hellkite as H
from dsconv import formats as F
from dsconv.validate import validate_character_bytes

@pytest.fixture(scope='module')
def source(tmp_path_factory):
    game=Path(os.environ.get('DS_SOURCE_ROOT','content/Dark Souls Remastered'))
    if not game.is_dir():pytest.skip('local DSR required')
    return H.extract(game,tmp_path_factory.mktemp('hellkite-source'))

def test_source_episode_bindings(source):
    d=source;assert len(d['actors'])==12
    dragons=[a for a in d['actors'] if a['model']=='c3430']
    assert {(a['entity'],a['npc_param'],a['think_param'],a['think']['battleGoalID']) for a in dragons}=={
        (1010300,343000,343000,343000),(1010302,343000,343000,343000)}
    assert d['events'][11010790]['rest']=='RestartOnRest'
    assert d['events'][11010791]['rest']=='ContinueOnRest'
    calls=d['events'][11010791]['calls']
    assert any(c['name']=='WaitFrames' and c['args']['frames']==395 for c in calls)
    assert any(c['name']=='ForceAnimation' and c['args'].get('animation_id')==7005 for c in calls)
    assert {a['msb_part'] for a in d['actors']}==set(H.BRIDGE_PARTS+H.LOWER_PARTS+H.DRAGON_PARTS)
    assert d['fire_object']['entity']==1011060 and d['fire_object']['meshes']==0
    assert len(d['fire_object']['dummies'])==114

def test_source_fire_and_motion(source):
    d=source;assert d['fire_behavior']['refId']==5200 and d['fire_behavior']['refType']==0
    assert d['fire_attack']['hit0_Radius']==1.5 and d['fire_attack']['atkFire']==150
    assert d['effective_fire']['atkFire']==187.5
    assert abs(d['clips'][7005]['duration']-395/30)<1e-6
    for clip in H.CLIPS:assert d['clips'][clip]['root_frames']>1 and d['clips'][clip]['root_sha256']
    assert H.header(d)==(Path(__file__).resolve().parents[2]/'src/gameplay/boss/hellkite_source_tables.h').read_text()

def test_bundle_preservation_and_capacity():
    root=os.environ.get('DS_BRIDGE_BUNDLE')
    if not root:pytest.skip('matching bridge bundle required')
    root=Path(root)/'maps/m10_01_00_00';models=list(root.glob('chars/*/*.dsa'))+list(root.glob('objs/*/*.dsa'))
    assert len(models)==22
    world=0
    for p in models:
        c=F.read_container(p.read_bytes(),F.CHAR_MAGIC,F.CHAR_VERSION)
        world+=len(c.section('INST',F.CHAR_INSTANCE))
    assert world+1<=72
    for model in ('c2550','c1201','c3430'):
        p=root/f'chars/{model}/{model}.dsa';blob=p.read_bytes()
        assert not validate_character_bytes(blob,p.parent)['errors']
        c=F.read_container(blob,F.CHAR_MAGIC,F.CHAR_VERSION);ids={r[0] for r in c.section('ANIM',F.CHAR_ANIM)}
        if model=='c2550':
            assert {2050,2500,9930,2510,500,23000,23001,23002,23003,7000}<=ids
            instances={r[0].split(b'\0',1)[0].decode():r[9] for r in c.section('INST',F.CHAR_INSTANCE)}
            assert instances['c2550_0010']==1010130
            assert set(H.BRIDGE_PARTS)<=instances.keys()
        if model=='c3430':
            assert set(H.CLIPS)==ids
            assert 10 in {r[0] for r in c.section('DMY1',F.CHAR_DUMMY)}

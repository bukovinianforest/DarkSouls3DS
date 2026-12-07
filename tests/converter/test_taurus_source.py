"""Taurus source bindings and actual converted bytes, not invented combat fixtures."""
from pathlib import Path
import os,json,struct,hashlib
import numpy as np
import pytest
from dsconv.gameplay.taurus import extract,header
from dsconv import formats as F
from dsconv.validate import validate_character_bytes

@pytest.fixture(scope='module')
def source(tmp_path_factory):
 game=os.environ.get('DS_SOURCE_ROOT')
 if not game:pytest.skip('DS_SOURCE_ROOT required for actual DSR audit')
 return extract(Path(game),tmp_path_factory.mktemp('taurus-source'))

@pytest.fixture(scope='module')
def converted():
 root=os.environ.get('DS_TAURUS_ASSET')
 if not root:pytest.skip('DS_TAURUS_ASSET required for actual c2250')
 path=Path(root);data=path.read_bytes();return data,F.read_container(data,F.CHAR_MAGIC,F.CHAR_VERSION),path.parent

def test_identity_events_reward(source):
 assert (source['entity'],source['model'],source['npc_id'],source['think_id'],source['goal'])==(1010700,'c2250',225000,225000,225000)
 assert source['drop_name']=="Demon's Greataxe"
 assert source['npc']['hp']==1215 and source['npc']['getSoul']==0
 assert source['area']['bonusSoul_single']==3000
 calls=source['events'][11015382]
 assert any(c['name']=='ForceAnimation' and c['args']['animation_id']==9061 for c in calls)
 assert any(c['name']=='SetStandbyAnimationSettings' and c['args']['standby_animation']==9001 for c in calls)
 assert any(c['name']=='CharacterInsideRegion' and c['args']['region']==1012701 for c in calls)
 assert any(c['name']=='KillBoss' and c['args']['game_area_param_id']==1010700 for c in source['events'][11010901])
 assert [(x['item'],x['base_point']) for x in source['lot']['slots']]==[(None,95),(751000,5)]
 assert 'kRetry' in header(source)

def test_conversion_has_original_windows_skeleton_and_valid_ranges(source,converted):
 data,s,folder=converted;assert not validate_character_bytes(data,folder)['errors']
 available={a[0] for a in s.section('ANIM',F.CHAR_ANIM)}
 assert {0,200,500,602,603,701,2200,2250,9001,9061,*range(3000,3014)}<=available
 events=s.section('EVNT',F.TAE_EVENT)
 for anim in s.section('ANIM',F.CHAR_ANIM):
  original=source['tae'][str(anim[0])] if str(anim[0]) in source['tae'] else source['tae'][anim[0]]
  # DSA event payload is deliberately bounded by its established format.
  got=events[anim[7]:anim[7]+anim[8]]
  assert [(e[0],e[1],e[2]) for e in got]==[(e['type'],e['start'],e['end']) for e in original]
  for a,b in zip(got,original):assert a[5][:a[4]]==bytes.fromhex(b['params'])[:a[4]]
 assert s.section('BDV1')[1]>0 and s.section('DMY1')[1]>0 and s.section('ATK1')[1]>0
 from collections import Counter
 from soulstruct.containers import Binder
 from soulstruct.flver import FLVER
 binder=Binder.from_path(Path(os.environ['DS_SOURCE_ROOT'])/'chr/c2250.chrbnd.dcx')
 flver=FLVER.from_bytes(next(e.data for e in binder.entries if e.name.endswith('.flver')))
 bones=s.section('BONE',F.CHAR_BONE)
 # The original FLVER itself contains two bones named ?????; preserve identity/count.
 assert Counter(b[-1].split(b'\0')[0] for b in bones)==Counter(b.name.encode('ascii','replace')[:23] for b in flver.bones)
 for i,b in enumerate(bones):assert b[0]<i

def test_entrance_endpoint_is_source_root_motion(source,converted):
 _,s,_=converted;anims=s.section('ANIM',F.CHAR_ANIM);i=next(i for i,a in enumerate(anims) if a[0]==9061)
 first,count=s.section('RMIX',F.CHAR_ROOT_MOTION)[i];samples=s.section('RMOT',F.ROOT_MOTION_SAMPLE)
 assert count>1
 x,y,z,_=samples[first+count-1];yaw=source['yaw'];home=source['position']
 import math
 expected=[home[0]+math.cos(yaw)*x+math.sin(yaw)*z,home[1]+y,home[2]-math.sin(yaw)*x+math.cos(yaw)*z]
 assert np.allclose(source['retry'],expected,atol=2e-6)
 assert y<0 and abs(y)>10 # actual source descent; not a stand-in attack or arbitrary placement

def test_player_extension_preserves_existing_geometry_and_clips(converted):
 from dsconv.animation_patch import append_animations
 base=os.environ.get('DS_BASE_PLAYER_ASSET')
 if not base:pytest.skip('DS_BASE_PLAYER_ASSET required for incoming mesh preservation regression')
 # The freshly converted player has the three actual source clips. Its mesh is not used.
 fresh=Path(os.environ['DS_CONVERTED_PLAYER_ASSET']).read_bytes()
 old=Path(base).read_bytes();merged=append_animations(old,fresh,(233800,233801,233810))
 assert merged==append_animations(old,fresh,(233800,233801,233810))
 a=F.read_container(old,F.CHAR_MAGIC,F.CHAR_VERSION);b=F.read_container(merged,F.CHAR_MAGIC,F.CHAR_VERSION)
 for tag in a.sections:
  if tag not in ('ANIM','KEYS','EVNT','RMIX','RMOT'):assert a.section(tag)==b.section(tag)
 for tag in ('ANIM','KEYS','EVNT','RMIX','RMOT'):assert b.section(tag)[0].startswith(a.section(tag)[0])
 assert {v[0] for v in b.section('ANIM',F.CHAR_ANIM)}-{v[0] for v in a.section('ANIM',F.CHAR_ANIM)}=={233800,233801,233810}
 assert not validate_character_bytes(merged,Path(base).parent)['errors']
 with pytest.raises(ValueError,match='new unique'):append_animations(old,fresh,(0,))


def test_tower_markers_have_explicit_source_emevd_anchors(source):
 for clip,marker,destination in ((3008,710,1012740),(3009,700,1012741)):
  events=source['tae'].get(str(clip),source['tae'].get(clip))
  assert any(e['type']==231 and int.from_bytes(bytes.fromhex(e['params'])[:4],'little')==marker for e in events)
  calls=source['events'].get('11015386',source['events'].get(11015386))
  assert any(c['name']=='Move' and c['args']['destination']==destination and c['args']['short_move'] for c in calls)

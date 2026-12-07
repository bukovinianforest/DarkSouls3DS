from pathlib import Path
from types import SimpleNamespace
import pytest
from dsconv import formats as F
from dsconv.gameplay.critical_resources import append_motions,bind_alignment_dummy
from dsconv.gameplay.critical_attacks import extract,header,receiver_motions


def character(ident=0,bone_name='static-root'):
    w=F.ContainerWriter(F.CHAR_MAGIC,F.CHAR_VERSION)
    bone=F.CHAR_BONE.pack(-1,-1,1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,0,0,0,1,F.fixed_str(bone_name,24))
    w.add_section('BONE',bone,1)
    w.add_section('ANIM',F.CHAR_ANIM.pack(ident,2,0,30,1/30,.01,0,0,1,F.fixed_str('source.hkx',16)),1)
    w.add_section('KEYS',bytes(F.ANIM_KEY.size*2),2)
    w.add_section('EVNT',F.TAE_EVENT.pack(304,0,1/30,8,0,b'\0'*16),1)
    w.add_section('RMIX',F.CHAR_ROOT_MOTION.pack(0,2),1)
    w.add_section('RMOT',F.ROOT_MOTION_SAMPLE.pack(0,0,0,0)+F.ROOT_MOTION_SAMPLE.pack(0,0,1,0),2)
    w.add_section('VDAT',b'preserved-original-mesh',1)
    return w.build()


def test_append_preserves_original_sections_and_offsets():
    baseline=character();extra=character(233400)
    result=append_motions(baseline,extra)
    old=F.read_container(baseline,F.CHAR_MAGIC,F.CHAR_VERSION)
    data=F.read_container(result,F.CHAR_MAGIC,F.CHAR_VERSION)
    assert data.section('VDAT')==old.section('VDAT')
    assert data.section('BONE')==old.section('BONE')
    assert data.section('ANIM')[0].startswith(old.section('ANIM')[0])
    assert data.section('KEYS')[0].startswith(old.section('KEYS')[0])
    assert data.section('ANIM',F.CHAR_ANIM)[1][6:9]==(F.ANIM_KEY.size*2,1,1)
    assert data.section('RMIX',F.CHAR_ROOT_MOTION)==[(0,2),(2,2)]
    assert result==append_motions(baseline,extra)


def test_append_fails_closed():
    with pytest.raises(ValueError,match='existing clip'):append_motions(character(),character())
    with pytest.raises(ValueError,match='skeleton'):append_motions(character(),character(233400,'different-root'))
    with pytest.raises(ValueError,match='dummy'):append_motions(character(),character(233400),extra_dummies=(230,))


def test_source_alignment_root_not_missing_attachment():
    root=SimpleNamespace(name='static-root',parent_bone_index=-1)
    dummy=SimpleNamespace(reference_id=230,parent_bone_index=0,attach_bone_index=-1,translate=[0,0,-.58857011795])
    original=character();data=bind_alignment_dummy(original,SimpleNamespace(bones=[root],dummies=[dummy]))
    row=F.read_container(data,F.CHAR_MAGIC,F.CHAR_VERSION).section('DMY1',F.CHAR_DUMMY)[0]
    assert row[:2]==(230,0)
    assert row[2:]==pytest.approx((0,0,.58857011795))
    assert data==bind_alignment_dummy(data,SimpleNamespace(bones=[root],dummies=[dummy]))
    dummy.attach_bone_index=0
    with pytest.raises(ValueError,match='ownership'):bind_alignment_dummy(original,SimpleNamespace(bones=[root],dummies=[dummy]))


def test_receivers_do_not_change_boss_bindings():
    assert receiver_motions('c2500',(0,3000))==(0,3000,2500,12500,9930,19930,2510,12510)
    assert receiver_motions('c2792',(0,3000))==(0,3000,2500,9930,2510)
    assert receiver_motions('c2250',(0,3000))==(0,3000)


def test_local_source_critical_identity(game_dir):
    data=extract(game_dir)
    assert {r['id'] for r in data['throws']}=={1,12500,12540,12550,12792,12793,13460}
    assert all(r['DefChrId']!=2250 for r in data['throws'])
    boar=next(r for r in data['throws'] if r['id']==13460)
    assert (boar['defSorbDmyId'],boar['atkSorbDmyId'],boar['isSkipSphereCast'])==(230,0,1)
    assert {m['attack'] for m in data['motions']}=={2300500,2301500,2000500,2800500}
    assert all(m['physical_correction']==200 and m['critical_rate']==0 and m['stamina']==20
               for m in data['motions'] if m['weapon'] in (201000,202000,203000,211000))
    target=Path(__file__).parents[2]/'src/gameplay/combat/critical_source_tables.h'
    assert target.read_text()==header(data)

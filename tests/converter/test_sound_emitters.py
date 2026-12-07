from types import SimpleNamespace as NS
import struct
import numpy as np
from dsconv import formats as F, sound as SD


def data_for(events, dummy=True):
    w=F.ContainerWriter(F.CHAR_MAGIC,F.CHAR_VERSION)
    inv=np.eye(4);inv[:3,3]=[-10,-20,-30]
    bone=F.CHAR_BONE.pack(-1,0,*inv[:3,:].reshape(-1),0,0,0,0,0,0,1,F.fixed_str('Root',24))
    w.add_section('BONE',bone,1)
    w.add_section('EVNT',b''.join(F.TAE_EVENT.pack(t,0,1,len(p),0,p.ljust(16,b'\0')) for t,p in events),len(events))
    if dummy:w.add_section('DMY1',F.CHAR_DUMMY.pack(1,0,0.1,0.2,0.3),1)
    w.add_section('VDAT',b'unchanged geometry',1)
    return w.build()


def source(ref=4, parent=0, attach=0):
    return NS(bones=[NS(name='Root')],dummies=[NS(reference_id=ref,attach_bone_index=attach,parent_bone_index=parent,translate=[1,2,3])])


def test_all_ds1_sound_types_and_truncated_payloads():
    d=data_for([(128,struct.pack('<2i',1,10)),(129,struct.pack('<4i',8,20,4,-1)),
                (130,struct.pack('<4i',1,30,-1,-1)),(129,struct.pack('<2i',1,999)),
                (131,struct.pack('<4i',1,40,4,-1)),(130,struct.pack('<4i',-1,50,4,-1))])
    assert SD.tae_sounds_of(d)=={(1,10),(8,20),(1,30)}


def test_append_emitter_preserves_existing_indices_geometry_and_events():
    d=data_for([(129,struct.pack('<4i',8,20,4,1))])
    result,report=SD.bind_sound_dummies(d,source())
    a=F.read_container(d,F.CHAR_MAGIC,F.CHAR_VERSION);b=F.read_container(result,F.CHAR_MAGIC,F.CHAR_VERSION)
    assert report=={'requested':[4],'added':[4],'unavailable':[]}
    assert b.section('DMY1',F.CHAR_DUMMY)[0]==a.section('DMY1',F.CHAR_DUMMY)[0]
    assert b.section('DMY1',F.CHAR_DUMMY)[1]==(4,0,11,22,27)
    assert b.section('VDAT')==a.section('VDAT') and b.section('EVNT')==a.section('EVNT')
    assert SD.bind_sound_dummies(result,source())[0]==result
    assert SD.bind_sound_dummies(d,source())[0]==result


def test_standalone_object_emitters_and_world_parent():
    d=data_for([(129,struct.pack('<4i',3,853000001,4,1))],dummy=False)
    result,report=SD.bind_sound_dummies(d,source(parent=-1))
    assert report['added']==[4]
    c=F.read_container(result,F.CHAR_MAGIC,F.CHAR_VERSION)
    assert c.section('DMY1',F.CHAR_DUMMY)==[(4,0,1,2,-3)]


def test_unavailable_emitters_are_reported_without_fabrication():
    d=data_for([(129,struct.pack('<4i',1,10,4,1))])
    for flver in [source(ref=9),source(attach=-1),source(parent=3)]:
        result,report=SD.bind_sound_dummies(d,flver)
        assert result==d and report['unavailable'] and not report['added']
    flver=source();flver.dummies*=2
    result,report=SD.bind_sound_dummies(d,flver)
    assert result==d and 'ambiguous' in report['unavailable'][0]['reason']

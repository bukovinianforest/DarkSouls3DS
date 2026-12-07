"""Append reviewed critical motions, retaining every pre-existing character section byte.

The existing character converter remains the sole HKX/TAE/coordinate encoder.
This merger rejects different skeletons and duplicate motion IDs. It does not
re-convert map geometry, textures, equipment, combat tables or existing clips.
"""
from .. import formats as F


def bind_alignment_dummy(data, flver, reference=230):
    """c0000's source throw dummy has attach=-1 and a separate static root.

    It is not a missing weapon/character bone. Export it on that same unanimated
    FLVER root, preserving the source parent transform. No heuristic hand/body
    dummy remapping is allowed.
    """
    import numpy as np
    c=F.read_character(data)
    matches=[d for d in flver.dummies if d.reference_id==reference]
    if len(matches)!=1:raise ValueError('source alignment dummy is ambiguous')
    dummy=matches[0]
    if dummy.attach_bone_index!=-1 or not 0<=dummy.parent_bone_index<len(flver.bones):
        raise ValueError('unreviewed alignment dummy ownership')
    parent=flver.bones[dummy.parent_bone_index]
    if parent.parent_bone_index!=-1:raise ValueError('alignment parent is not the source static root')
    bones=c.section('BONE',F.CHAR_BONE)
    indices=[i for i,b in enumerate(bones) if b[-1]==F.fixed_str(parent.name,24)]
    if len(indices)!=1 or bones[indices[0]][0]!=-1 or bones[indices[0]][1]!=-1:
        raise ValueError('alignment root must be exported, independent and unanimated')
    index=indices[0];inverse=np.eye(4);inverse[:3,:]=np.asarray(bones[index][2:14]).reshape(3,4)
    bind=np.linalg.inv(inverse)
    local=np.asarray(list(dummy.translate),dtype=float)*np.array([1,1,-1])
    position=bind[:3,:3]@local+bind[:3,3]
    if not np.isfinite(position).all():raise ValueError('invalid source alignment point')
    dummies=c.section('DMY1',F.CHAR_DUMMY,required=False)
    row=F.CHAR_DUMMY.unpack(F.CHAR_DUMMY.pack(reference,index,*map(float,position)))
    existing=[r for r in dummies if r[0]==reference]
    if existing:
        if existing!=[row]:raise ValueError('alignment dummy conflicts with existing source data')
        return data
    dummies.append(row);payload=b''.join(F.CHAR_DUMMY.pack(*r) for r in dummies)
    writer=F.ContainerWriter(F.CHAR_MAGIC,c.version)
    for tag in c.sections:
        writer.add_section(tag,payload,len(dummies)) if tag=='DMY1' else writer.add_section(tag,*c.section(tag))
    if 'DMY1' not in c.sections:writer.add_section('DMY1',payload,len(dummies))
    return writer.build()


def append_motions(base_bytes, converted_bytes, *, extra_dummies=()):
    # Either DSA version; the base keeps its own (wearable bundles are version 2).
    base=F.read_character(base_bytes)
    extra=F.read_character(converted_bytes)
    if base.section('BONE')!=extra.section('BONE'):
        raise ValueError('critical motions require the identical source skeleton/bone order')
    old=base.section('ANIM',F.CHAR_ANIM);new=extra.section('ANIM',F.CHAR_ANIM)
    if set(a[0] for a in old)&set(a[0] for a in new):
        raise ValueError('critical motion append would replace an existing clip')
    if not new:raise ValueError('critical conversion produced no motions')
    keys,kcount=base.section('KEYS');add_keys,add_kcount=extra.section('KEYS')
    events,ecount=base.section('EVNT');add_events,add_ecount=extra.section('EVNT')
    anim=[]
    for a in new:
        row=list(a);row[6]+=len(keys);row[7]+=ecount;anim.append(F.CHAR_ANIM.pack(*row))
    replacements={'ANIM':(base.section('ANIM')[0]+b''.join(anim),len(old)+len(new)),
                  'KEYS':(keys+add_keys,kcount+add_kcount),
                  'EVNT':(events+add_events,ecount+add_ecount)}
    root=base.section('RMOT')[0] if 'RMOT' in base.sections else b''
    add_root=extra.section('RMOT')[0] if 'RMOT' in extra.sections else b''
    old_index=base.section('RMIX',F.CHAR_ROOT_MOTION) if 'RMIX' in base.sections else [(0,0)]*len(old)
    new_index=extra.section('RMIX',F.CHAR_ROOT_MOTION) if 'RMIX' in extra.sections else [(0,0)]*len(new)
    root_count=len(root)//F.ROOT_MOTION_SAMPLE.size
    replacements['RMIX']=(b''.join(F.CHAR_ROOT_MOTION.pack(f,n) for f,n in old_index)+
                          b''.join(F.CHAR_ROOT_MOTION.pack(f+root_count if n else 0,n) for f,n in new_index),len(old)+len(new))
    replacements['RMOT']=(root+add_root,(len(root)+len(add_root))//F.ROOT_MOTION_SAMPLE.size)
    if extra_dummies:
        old_dummy=base.section('DMY1',F.CHAR_DUMMY) if 'DMY1' in base.sections else []
        if 'DMY1' not in extra.sections:raise ValueError('critical dummy section missing from converted resource')
        new_dummy=extra.section('DMY1',F.CHAR_DUMMY)
        existing={r[0]:r for r in old_dummy};append=[]
        for ident in extra_dummies:
            matches=[r for r in new_dummy if r[0]==ident]
            if len(matches)!=1:raise ValueError(f'critical dummy {ident} is not uniquely bound')
            if ident in existing:
                if existing[ident]!=matches[0]:raise ValueError('critical dummy would change an existing binding')
            else:append.append(matches[0])
        replacements['DMY1']=(b''.join(F.CHAR_DUMMY.pack(*r) for r in old_dummy+append),len(old_dummy)+len(append))
    writer=F.ContainerWriter(F.CHAR_MAGIC,base.version)
    for tag in base.sections:
        writer.add_section(tag,*(replacements.pop(tag) if tag in replacements else base.section(tag)))
    for tag,section in replacements.items():writer.add_section(tag,*section)
    result=writer.build();check=F.read_character(result)
    for tag in base.sections:
        if tag not in ('ANIM','KEYS','EVNT','RMIX','RMOT','DMY1') and check.section(tag)!=base.section(tag):
            raise ValueError(f'critical conversion changed unrelated {tag}')
    return result

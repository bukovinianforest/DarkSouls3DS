"""Append verified converted clips while preserving an existing DSA mesh and old clips.

Requires byte-identical skeleton and quantization metadata. Does not re-quantize
vertices, rebuild textures, retime existing clips or change the DSA1 format.
"""
from pathlib import Path
import argparse
import struct
import zlib

import numpy as np

from . import formats as F

def append_animations(base: bytes, converted: bytes, ids: tuple[int, ...]) -> bytes:
    a=F.read_character(base)
    b=F.read_character(converted)
    for tag in ('INFO','BONE'):
        if a.section(tag)!=b.section(tag):raise ValueError(f'animation patch requires identical {tag}')
    anims=list(a.section('ANIM',F.CHAR_ANIM))
    existing={v[0] for v in anims};incoming={v[0]:(i,v) for i,v in enumerate(b.section('ANIM',F.CHAR_ANIM))}
    if len(set(ids))!=len(ids) or existing.intersection(ids):raise ValueError('only new unique clip IDs may be appended')
    keys=bytearray(a.section('KEYS')[0]);events=bytearray(a.section('EVNT')[0]);motion=bytearray(a.section('RMOT')[0]);indices=list(a.section('RMIX',F.CHAR_ROOT_MOTION))
    ntracks=a.section('INFO',F.CHAR_INFO)[0][2]
    new_keys=b.section('KEYS')[0];new_events=b.section('EVNT')[0]
    if ('RMOT' in b.sections)!=('RMIX' in b.sections):raise ValueError('incomplete converted root motion sections')
    # Source HKX clips without extracted motion produce neither section. Keep
    # that absence as a zero-count index, never synthesize a stationary track.
    new_motion=b.section('RMOT')[0] if 'RMOT' in b.sections else b''
    new_indices=b.section('RMIX',F.CHAR_ROOT_MOTION) if 'RMIX' in b.sections else [(0,0)]*len(incoming)
    for clip in sorted(ids):
        if clip not in incoming:raise ValueError(f'converted source clip {clip} absent')
        i,row=incoming[clip];record=list(row);size=row[1]*ntracks*F.ANIM_KEY.size
        payload=new_keys[row[6]:row[6]+size]
        if len(payload)!=size:raise ValueError('converted clip key range')
        record[6]=len(keys);keys.extend(payload)
        record[7]=len(events)//F.TAE_EVENT.size
        event_bytes=new_events[row[7]*F.TAE_EVENT.size:(row[7]+row[8])*F.TAE_EVENT.size]
        if len(event_bytes)!=row[8]*F.TAE_EVENT.size:raise ValueError('converted event range')
        events.extend(event_bytes);anims.append(record)
        first,count=new_indices[i];sample_bytes=new_motion[first*F.ROOT_MOTION_SAMPLE.size:(first+count)*F.ROOT_MOTION_SAMPLE.size]
        if len(sample_bytes)!=count*F.ROOT_MOTION_SAMPLE.size:raise ValueError('converted root motion range')
        indices.append((len(motion)//F.ROOT_MOTION_SAMPLE.size,count));motion.extend(sample_bytes)
    replacement={'ANIM':(b''.join(F.CHAR_ANIM.pack(*v) for v in anims),len(anims)),
                 'KEYS':(bytes(keys),len(keys)//F.ANIM_KEY.size),'EVNT':(bytes(events),len(events)//F.TAE_EVENT.size),
                 'RMIX':(b''.join(F.CHAR_ROOT_MOTION.pack(*v) for v in indices),len(indices)),
                 'RMOT':(bytes(motion),len(motion)//F.ROOT_MOTION_SAMPLE.size)}
    writer=F.ContainerWriter(F.CHAR_MAGIC,a.version)
    for tag in a.sections:
        payload,count=replacement.get(tag,a.section(tag));writer.add_section(tag,payload,count)
    return writer.build()

def remove_animations(base: bytes, ids) -> bytes:
    """Drop clips by id: their ANIM rows and the KEYS, EVNT and root-motion ranges no kept clip uses.

    Every kept clip keeps its record fields, keys, events and root-motion samples byte for byte, in
    the original order; ranges shared by kept clips (HKX aliases) stay shared. Every other section is
    copied verbatim. The inverse of append_animations for the player's class packs.
    """
    drop=set(ids)
    if not drop:return base
    a=F.read_character(base)
    anims=a.section('ANIM',F.CHAR_ANIM)
    missing=drop-{v[0] for v in anims}
    if missing:raise ValueError(f'clips to remove absent: {sorted(missing)}')
    ntracks=a.section('INFO',F.CHAR_INFO)[0][2]
    keys,events=a.section('KEYS')[0],a.section('EVNT')[0]
    if ('RMOT' in a.sections)!=('RMIX' in a.sections):raise ValueError('incomplete root motion sections')
    root='RMIX' in a.sections
    indices=a.section('RMIX',F.CHAR_ROOT_MOTION) if root else [(0,0)]*len(anims)
    motion=a.section('RMOT')[0] if root else b''
    out_anims,out_indices=[],[]
    out_keys,out_events,out_motion=bytearray(),bytearray(),bytearray()
    key_at,event_at,root_at={},{},{}

    def place(store,table,data,first,size):
        span=(first,size)
        if span not in table:table[span]=len(store);store.extend(data[first:first+size])
        return table[span]
    for row,(first,count) in zip(anims,indices):
        if row[0] in drop:continue
        record=list(row)
        record[6]=place(out_keys,key_at,keys,row[6],row[1]*ntracks*F.ANIM_KEY.size)
        record[7]=place(out_events,event_at,events,row[7]*F.TAE_EVENT.size,row[8]*F.TAE_EVENT.size)//F.TAE_EVENT.size
        sample=place(out_motion,root_at,motion,first*F.ROOT_MOTION_SAMPLE.size,count*F.ROOT_MOTION_SAMPLE.size)
        out_anims.append(record);out_indices.append((sample//F.ROOT_MOTION_SAMPLE.size,count))
    replacement={'ANIM':(b''.join(F.CHAR_ANIM.pack(*v) for v in out_anims),len(out_anims)),
                 'KEYS':(bytes(out_keys),len(out_keys)//F.ANIM_KEY.size),
                 'EVNT':(bytes(out_events),len(out_events)//F.TAE_EVENT.size)}
    if root:
        replacement['RMIX']=(b''.join(F.CHAR_ROOT_MOTION.pack(*v) for v in out_indices),len(out_indices))
        replacement['RMOT']=(bytes(out_motion),len(out_motion)//F.ROOT_MOTION_SAMPLE.size)
    writer=F.ContainerWriter(F.CHAR_MAGIC,a.version)
    for tag in a.sections:
        payload,count=replacement.get(tag,a.section(tag));writer.add_section(tag,payload,count)
    return writer.build()

def _quaternion_product(a, b):
    x1,y1,z1,w1=np.moveaxis(a,-1,0);x2,y2,z2,w2=np.moveaxis(b,-1,0)
    return np.stack([w1*x2+x1*w2+y1*z2-z1*y2,w1*y2-x1*z2+y1*w2+z1*x2,
                     w1*z2+x1*y2-y1*x2+z1*w2,w1*w2-x1*x2-y1*y2-z1*z2],-1)

def _track_reach(bones, rotations, translations, tracks: int):
    """Per track: how far the farthest joint below its bone lies from it in one pose (m)."""
    turn,place=np.zeros((len(bones),4)),np.zeros((len(bones),3))
    reach=np.zeros(tracks)
    for i,bone in enumerate(bones):
        parent,track=bone[0],bone[1]
        q=rotations[track] if track>=0 else np.array((0,0,0,1.))
        p=translations[track] if track>=0 else np.zeros(3)
        if parent<0:turn[i],place[i]=q,p
        else:
            u,w=turn[parent][:3],turn[parent][3]
            t=2*np.cross(u,p)
            turn[i],place[i]=_quaternion_product(turn[parent],q),place[parent]+p+w*t+np.cross(u,t)
        j=i
        while j>=0:
            if bones[j][1]>=0:reach[bones[j][1]]=max(reach[bones[j][1]],np.linalg.norm(place[i]-place[j]))
            j=bones[j][0]
    return reach

def thin_animations(base: bytes, fps: float, still: float, ids=None) -> bytes:
    """Fewer keys for clips that are held in memory but seldom seen (the player's reactions); `ids`: only these.

    Every clip above `fps` keys a second is sampled again at that rate over the same length; a bone whose turning
    moves nothing below it by more than `still` metres keeps its mean pose (a constant channel takes no rows in memory,
    CompactClipKeys). Clips that come out with the same keys share them. Events, root motion and lengths stay as they
    are. External clips have no keys here and pass unchanged."""
    a=F.read_character(base)
    tracks=a.section('INFO',F.CHAR_INFO)[0][2]
    bones=a.section('BONE',F.CHAR_BONE)
    keys=a.section('KEYS')[0]
    out,places,rows=bytearray(),{},[]
    for row in a.section('ANIM',F.CHAR_ANIM):
        row=list(row);frames,scale=row[1],row[5]
        if row[2]&F.ANIM_EXTERNAL:rows.append(row);continue
        if ids is not None and row[0] not in ids:
            data=bytes(keys[row[6]:row[6]+frames*tracks*F.ANIM_KEY.size])
            if data not in places:places[data]=len(out);out.extend(data)
            row[6]=places[data];rows.append(row);continue
        raw=np.frombuffer(keys,'<i2',frames*tracks*8,row[6]).reshape(frames,tracks,8).astype(np.float64)
        turn=raw[...,:4]/32767.0
        turn/=np.maximum(np.linalg.norm(turn,axis=-1,keepdims=True),1e-9)
        for f in range(1,frames):turn[f][(turn[f]*turn[f-1]).sum(-1)<0]*=-1
        place=raw[...,4:7]
        if frames>2 and row[3]>fps*1.05:
            count=int(np.ceil(row[4]*fps-1e-3))+1
            at=np.linspace(0,frames-1,count);first=np.minimum(at.astype(int),frames-2);part=(at-first)[:,None,None]
            turn=turn[first]*(1-part)+turn[first+1]*part;place=place[first]*(1-part)+place[first+1]*part
            turn/=np.linalg.norm(turn,axis=-1,keepdims=True)
            row[1],row[3]=count,(count-1)/row[4]
        mean=turn.sum(0);mean/=np.maximum(np.linalg.norm(mean,axis=-1,keepdims=True),1e-9)
        angle=2*np.arccos(np.clip(np.abs((turn*mean).sum(-1)),0,1)).max(0)
        reach=_track_reach(bones,mean,place[0]*scale,tracks)
        fixed=angle*(reach+0.05)<still
        turn[:,fixed]=mean[fixed]
        middle=place.mean(0);fixed=np.linalg.norm(place-middle,axis=-1).max(0)*scale<still/2
        place[:,fixed]=middle[fixed]
        store=np.zeros((row[1],tracks,8),'<i2')
        store[...,:4]=np.rint(turn*32767);store[...,4:7]=np.rint(place)
        data=store.tobytes()
        if data not in places:places[data]=len(out);out.extend(data)
        row[6]=places[data];rows.append(row)
    replacement={'ANIM':(b''.join(F.CHAR_ANIM.pack(*r) for r in rows),len(rows)),
                 'KEYS':(bytes(out),len(out)//F.ANIM_KEY.size)}
    writer=F.ContainerWriter(F.CHAR_MAGIC,a.version)
    for tag in a.sections:
        payload,count=replacement.get(tag,a.section(tag));writer.add_section(tag,payload,count)
    return writer.build()

def strike_judge(kind: int, params: bytes, plain: bool) -> int | None:
    """BehaviorJudgeID of an event that opens a strike: TAE1, or in a clip without one the body action TAE307 of a
    left-hand attack (type 2), a kick (8) or a fist (16)."""
    if len(params)<12:return None
    _,action,judge=struct.unpack_from('<3i',params)
    if kind==1:return judge
    return judge if kind==307 and not plain and action in (2,8,16) else None


def strike_events(base: bytes, shift: dict[int,int]) -> bytes:
    """Store the strikes of the clips in `shift` as plain attack events, their judge moved by the clip's number."""
    c=F.read_character(base)
    anims,events=c.section('ANIM',F.CHAR_ANIM),[list(e) for e in c.section('EVNT',F.TAE_EVENT)]
    for row in anims:
        if row[0] not in shift:continue
        span=range(row[7],row[7]+row[8]);plain=any(events[i][0]==1 for i in span)
        for i in span:
            kind,start,end,size,_,params=events[i]
            judge=strike_judge(kind,params[:size],plain)
            if judge is not None:events[i]=[1,start,end,12,0,struct.pack('<3i',0,0,judge+shift[row[0]]).ljust(16,b'\0')]
    writer=F.ContainerWriter(F.CHAR_MAGIC,c.version)
    for tag in c.sections:
        payload,count=c.section(tag)
        writer.add_section(tag,b''.join(F.TAE_EVENT.pack(*e) for e in events) if tag=='EVNT' else payload,count)
    return writer.build()


def add_external(base: bytes, donor: bytes, ids) -> bytes:
    """Add clips of `donor` (one with the same skeleton) without their keys: a record flagged ANIM_EXTERNAL, its events
    and root motion. key_offset holds the CRC-32 of the donor's keys, which `validate` and the runtime compare nothing
    against: the runtime binds the clip of the same id and length."""
    a,b=F.read_character(base),F.read_character(donor)
    if a.section('INFO',F.CHAR_INFO)[0][1:3]!=b.section('INFO',F.CHAR_INFO)[0][1:3] or a.section('BONE')!=b.section('BONE'):
        raise ValueError('external clips need the skeleton of their donor')
    tracks=b.section('INFO',F.CHAR_INFO)[0][2]
    anims,events=list(a.section('ANIM',F.CHAR_ANIM)),bytearray(a.section('EVNT')[0])
    roots=list(a.section('RMIX',F.CHAR_ROOT_MOTION)) if 'RMIX' in a.sections else [(0,0)]*len(anims)
    motion=bytearray(a.section('RMOT')[0]) if 'RMOT' in a.sections else bytearray()
    rows={r[0]:(i,r) for i,r in enumerate(b.section('ANIM',F.CHAR_ANIM))}
    keys,more,indices,samples=b.section('KEYS')[0],b.section('EVNT')[0],b.section('RMIX',F.CHAR_ROOT_MOTION),b.section('RMOT')[0]
    if {r[0] for r in anims}&set(ids):raise ValueError('external clip exists already')
    for ident in ids:
        i,row=rows[ident];record=list(row)
        record[2]|=F.ANIM_EXTERNAL
        record[6]=zlib.crc32(keys[row[6]:row[6]+row[1]*tracks*F.ANIM_KEY.size])
        record[7]=len(events)//F.TAE_EVENT.size
        events+=more[row[7]*F.TAE_EVENT.size:(row[7]+row[8])*F.TAE_EVENT.size]
        first,count=indices[i]
        roots.append((len(motion)//F.ROOT_MOTION_SAMPLE.size,count))
        motion+=samples[first*F.ROOT_MOTION_SAMPLE.size:(first+count)*F.ROOT_MOTION_SAMPLE.size]
        anims.append(record)
    replacement={'ANIM':(b''.join(F.CHAR_ANIM.pack(*v) for v in anims),len(anims)),
                 'EVNT':(bytes(events),len(events)//F.TAE_EVENT.size),
                 'RMIX':(b''.join(F.CHAR_ROOT_MOTION.pack(*v) for v in roots),len(roots)),
                 'RMOT':(bytes(motion),len(motion)//F.ROOT_MOTION_SAMPLE.size)}
    writer=F.ContainerWriter(F.CHAR_MAGIC,a.version)
    for tag in [*a.sections,*(t for t in ('RMIX','RMOT') if t not in a.sections)]:
        payload,count=replacement.get(tag) or a.section(tag);writer.add_section(tag,payload,count)
    return writer.build()


def append_hkx_alias(base: bytes, alias: int, source: int, source_events) -> bytes:
    """Import a proven HKX-only alias, sharing existing keys/root samples.

    The caller resolves the original TAE ImportsHKX relation. Local alias TAE
    events are mandatory; full-animation imports use a different contract.
    """
    container=F.read_character(base)
    anims=list(container.section('ANIM',F.CHAR_ANIM))
    if alias<0 or any(a[0]==alias for a in anims):raise ValueError('new unique alias ID required')
    matches=[i for i,a in enumerate(anims) if a[0]==source]
    if len(matches)!=1:raise ValueError('unique motion source required')
    index=matches[0];record=list(anims[index]);events=bytearray(container.section('EVNT')[0])
    record[0]=alias;record[7]=len(events)//F.TAE_EVENT.size;record[8]=len(source_events)
    for event in source_events:
        events.extend(F.TAE_EVENT.pack(event.type,event.start,event.end,len(event.params),0,event.params[:16].ljust(16,b'\0')))
    anims.append(record)
    replacement={'ANIM':(b''.join(F.CHAR_ANIM.pack(*a) for a in anims),len(anims)),
                 'EVNT':(bytes(events),len(events)//F.TAE_EVENT.size)}
    if 'RMIX' in container.sections:  # without it no clip of the character moves its root
        roots=list(container.section('RMIX',F.CHAR_ROOT_MOTION));roots.append(roots[index])
        replacement['RMIX']=(b''.join(F.CHAR_ROOT_MOTION.pack(*r) for r in roots),len(roots))
    writer=F.ContainerWriter(F.CHAR_MAGIC,F.CHAR_VERSION)
    for tag in container.sections:
        payload,count=replacement.get(tag,container.section(tag));writer.add_section(tag,payload,count)
    return writer.build()

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--base',type=Path,required=True);p.add_argument('--converted',type=Path,required=True);p.add_argument('--out',type=Path,required=True);p.add_argument('--ids',type=int,nargs='+',required=True);a=p.parse_args()
    a.out.parent.mkdir(parents=True,exist_ok=True);a.out.write_bytes(append_animations(a.base.read_bytes(),a.converted.read_bytes(),tuple(a.ids)))
if __name__=='__main__':main()

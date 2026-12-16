"""Append verified converted clips while preserving an existing DSA mesh and old clips.

Requires byte-identical skeleton and quantization metadata. Does not re-quantize
vertices, rebuild textures, retime existing clips or change the DSA1 format.
"""
from pathlib import Path
import argparse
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
    roots=list(container.section('RMIX',F.CHAR_ROOT_MOTION));roots.append(roots[index])
    replacement={'ANIM':(b''.join(F.CHAR_ANIM.pack(*a) for a in anims),len(anims)),
                 'EVNT':(bytes(events),len(events)//F.TAE_EVENT.size),
                 'RMIX':(b''.join(F.CHAR_ROOT_MOTION.pack(*r) for r in roots),len(roots))}
    writer=F.ContainerWriter(F.CHAR_MAGIC,F.CHAR_VERSION)
    for tag in container.sections:
        payload,count=replacement.get(tag,container.section(tag));writer.add_section(tag,payload,count)
    return writer.build()

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--base',type=Path,required=True);p.add_argument('--converted',type=Path,required=True);p.add_argument('--out',type=Path,required=True);p.add_argument('--ids',type=int,nargs='+',required=True);a=p.parse_args()
    a.out.parent.mkdir(parents=True,exist_ok=True);a.out.write_bytes(append_animations(a.base.read_bytes(),a.converted.read_bytes(),tuple(a.ids)))
if __name__=='__main__':main()

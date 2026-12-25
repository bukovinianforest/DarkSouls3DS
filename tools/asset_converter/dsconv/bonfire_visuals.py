"""Bounded bonfire adaptation using the original FXR1 flame texture and colour.

This is not an FXR interpreter. Only referenced Particle2D records and constant
colour curves are read. Atlas playback, quad size and one continuous emitter
are port policies; native particle placement/blending/UV goals remain unknown.
"""
from __future__ import annotations
import hashlib
import math
import struct
from pathlib import Path
import numpy as np

FLAME_RECORD = struct.Struct('<3fII3fHH4BII')
assert FLAME_RECORD.size == 48


def flame_source(data: bytes) -> dict:
    def unpack(fmt, at):
        size = struct.calcsize(fmt)
        if at < 0 or at + size > len(data):
            raise ValueError('FXR1 reference outside file')
        return struct.unpack_from(fmt, data, at)
    if data[:4] != b'FXR\0' or len(data) > 4*1024*1024:
        raise ValueError('unsupported FXR1 header')
    endian, main, table, count = unpack('<IQII', 4)
    if endian != 0x10000 or main != 48 or count > len(data)//8:
        raise ValueError('requires little-endian wide FXR1')
    pointers = set(unpack('<'+'Q'*count, table))
    found = []
    for p in sorted(pointers):
        at = p-32
        if at < 48 or at % 4 or at+416 > len(data):
            continue
        subtype, size, resources = unpack('<IIQ', at)
        if subtype != 71 or not 416 <= size <= len(data)-at or resources != 0:
            continue
        if not {at+16, at+24, at+32} <= pointers:
            continue
        if unpack('<i', at+64)[0] != 61617:
            continue
        color=[]; lifetime=0
        for offset in (352,368,384,400):
            kind, ref=unpack('<QQ', at+offset)
            if kind == 24:
                values=unpack('<f',ref)
            elif kind == 4:
                n=unpack('<I',ref)[0]
                if not 1 <= n <= 64: raise ValueError('invalid FXR curve length')
                times=unpack('<'+'f'*n, ref+4)
                values=unpack('<'+'f'*n,ref+4+4*n)
                if any(not math.isfinite(t) or t<0 for t in times) or list(times)!=sorted(times):
                    raise ValueError('invalid FXR curve times')
                lifetime=max(lifetime,max(times))
            else:
                raise ValueError(f'unsupported flame colour curve {kind}')
            if any(not math.isfinite(v) or not 0<=v<=1 for v in values):
                raise ValueError('invalid FXR colour')
            if offset != 400 and max(values)-min(values)>1e-6:
                raise ValueError('animated flame RGB needs native evaluator')
            color.append(max(values))
        if not 0 < lifetime <= 10: raise ValueError('invalid source flame lifetime')
        found.append(dict(action_offset=at,texture=61617,color=color,lifetime=lifetime))
    if len(found)!=1: raise ValueError(f'expected one referenced s61617 particle, got {len(found)}')
    return found[0]


def convert(game_root: Path, map_id: str, out_dir: Path, tex3ds: Path, cache: Path) -> tuple[list[tuple], dict]:
    from soulstruct.containers import Binder, TPF
    from soulstruct.darksouls1r.maps import MSB
    from .gameplay.sources import Sources
    from .gameplay import event_data as E
    from . import coords, textures as T
    from .gamedir import map_file
    src=Sources.open(game_root)
    binder=Binder.from_path(src.path('sfx/FRPG_SfxBnd_CommonEffects.ffxbnd.dcx'))
    effect=next(e.data for e in binder.entries if e.name.endswith('f0090000.ffx'))
    source=flame_source(effect)
    tpf=next(e.data for e in binder.entries if e.name.endswith('s61617.tpf'))
    texture=TPF.from_bytes(tpf).textures[0]
    image,fmt=T.decode_dds(texture.data)
    if image.shape != (2048,2048,4): raise ValueError('unexpected flame atlas layout')
    # Actual image is an 8x8 atlas. Keep cells independent during reduction;
    # whole-atlas mipmaps would mix adjacent animation frames.
    from PIL import Image
    atlas=np.empty((256,256,4),dtype=np.uint8)
    for y in range(8):
        for x in range(8):
            atlas[y*32:(y+1)*32,x*32:(x+1)*32]=np.asarray(Image.fromarray(image[y*256:(y+1)*256,x*256:(x+1)*256]).resize((32,32),Image.Resampling.LANCZOS))
    name='bonfire_flame'
    job=T.TextureJob(name,0,256,256,True,False,'medium',atlas)
    job.cache_key=hashlib.sha256(texture.data+b'm64-cell32-v1').hexdigest()
    result=T.Tex3dsConverter(tex3ds,cache,1).convert_all([job],out_dir)[0]
    if result.gpu_bytes!=65536: raise ValueError('unexpected flame texture footprint')
    msb=MSB.from_path(src.path(map_file(map_id)))
    # m12_00_00_01 has no script of its own; the block's only one registers the same bonfire entity.
    script=map_id if (Path(game_root)/f'event/{map_id}.emevd.dcx').exists() else f'{map_id[:9]}_00'
    ev=E.load_script(src,f'event/{script}.emevd.dcx',script)
    bindings={}
    calls=list(ev.event(0).calls)
    if map_id=='m10_01_00_00':
        # Burg registers its fires in constructor-invoked event 11010008.
        if not any(i.event_id==11010008 and i.caller==0 for i in ev.instances):
            raise ValueError('Burg bonfire registration constructor binding changed')
        calls+=ev.event(11010008).calls
    for call in calls:
        if call.name!='RegisterBonfire': continue
        obj=call.args['obj'];flag=call.args['bonfire_flag']
        if obj in bindings and bindings[obj]!=flag: raise ValueError('ambiguous bonfire flag')
        bindings[obj]=flag
    colors=[round(255*c) for c in source['color']]
    records=[];objects=[];unsupported=[]
    for obj,flag in sorted(bindings.items()):
        part=next(p for p in msb.objects if p.entity_id==obj)
        if part.model.name!='o0200': # the Kiln's o8310: this flame was measured on o0200 only
            unsupported.append(dict(name=part.name,entity=obj,flag=flag));continue
        pos=tuple(float(x) for x in coords.game_point_to_runtime(part.translate))
        records.append((*pos,obj,flag,.70,1.10,source['lifetime'],8,8,*colors,90000,61617))
        objects.append(dict(name=part.name,entity=obj,flag=flag,position=pos))
    if len(records)>8: raise ValueError('too many bonfire emitters')
    report=dict(source=source,source_files=src.manifest(),effect_sha256=hashlib.sha256(effect).hexdigest(),texture_sha256=hashlib.sha256(texture.data).hexdigest(),objects=objects,
                policy='one upright additive billboard; 8x8 inferred atlas at source alpha lifetime; quad 0.70x1.10m is port policy; no fabricated local light',gpu_bytes=result.gpu_bytes)
    if unsupported: report['unsupported_objects']=unsupported
    return records,report

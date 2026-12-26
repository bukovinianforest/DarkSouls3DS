"""Source-resource adapter for Firebomb 292 / Black Firebomb 297.

This finite bake is deliberately not a general FXR interpreter. Source textures,
meshes, emitter counts, lifetimes and keyed colour/size are retained. Random
sampling and motion integration are deterministic port policies. Unsupported
screen distortion/light/spline layers are listed, never replaced with a proxy.
"""
from pathlib import Path
import hashlib
import json
import math
import random
import struct
import numpy as np
from .bomb_fxr import Reader, value

HEADER=struct.Struct('<4s7I2f26f')
RECORD=struct.Struct('<9f4BHH4B')
VERTEX=struct.Struct('<3f4B2f')
FPS=30
FRAMES=76
TEXTURES=(991,801,1046,20016,20031,1055,20030,50153)


def _field(f,key,t=0,r=.5,default=0):
    return value(f.get(key,{'kind':28}),t,r,default)


def bake(reader,variant):
    rng=random.Random(22819+40*variant);particles=[];unsupported=[]
    for layer in reader.layers():
        a=layer['action'];f=a['fields'];kind=a['kind']
        if any(isinstance(x,dict) and x.get('kind')==8 for x in f.values()):
            unsupported.append(dict(action=a['at'],texture=f.get('TextureID'),reason='Float3 spline tangent semantics unverified'));continue
        life=f.get('Duration',layer['duration'])*f.get('DurationMult',1)
        interval=layer['interval'];count=1 if interval==0 else min(layer['cap'],math.ceil(layer['duration']/interval-1e-5)*layer['multiplier'])
        emitter=layer.get('emitter',{});ef=emitter.get('fields',{});move=layer.get('movement',{}).get('fields',{})
        for i in range(count):
            rand=rng.random();born=layer['delay']+(i//layer['multiplier'])*interval
            azimuth=rng.uniform(0,2*math.pi);spread=math.radians(_field(ef,'EmitterDegree',r=rand))
            polar=math.acos(1-rng.random()*(1-math.cos(spread)))
            direction=np.array([math.sin(polar)*math.cos(azimuth),math.cos(polar),math.sin(polar)*math.sin(azimuth)])
            pos=np.zeros(3)
            if emitter.get('kind')==32:pos=np.array([rng.uniform(-.5,.5)*_field(ef,'EmitterSize'+c,r=rand)for c in 'XYZ'])
            elif emitter.get('kind')==31:pos=direction*_field(ef,'EmitterRadius',r=rand)*rng.random()**(1/3)
            speed=_field(ef,'EmitterSpeed',r=rand);gravity=_field(move,'Gravity',r=rand)
            particles.append(dict(f=f,kind=kind,born=born,life=life+f.get('LifetimeVariance',0)*rand,r=rand,pos=pos,velocity=direction*speed,gravity=gravity))
    frames=[]
    for fi in range(FRAMES):
        rows=[];time=fi/FPS
        for p in particles:
            t=time-p['born']
            if t<0 or t>=p['life']:continue
            f=p['f'];r=p['r'];particle=p['kind']!=59
            # Gravity pulls down, as in map_effects: the fire's own is negative (it rises), the splinters' positive.
            pos=p['pos']+p['velocity']*t-np.array([0,p['gravity']*.5*t*t,0])
            scale=[];rot=[];base_x=1
            for c in 'XYZ':
                base='Scale1'+c if particle else 'Scale'+c
                s=_field(f,base,t if not particle else 0,r,base_x)
                if c=='X':base_x=s
                scale.append(s*_field(f,'Scale2'+c,t,r,1) if particle else s)
                rot.append(_field(f,'Rot'+c,0,r)+_field(f,'RotSpeed'+c,0,r)*t)
            colour=[]
            for c in 'RGBA':
                v=_field(f,'Color1'+c,0,r,1)*_field(f,'Color2'+c,t,r,1) if particle else _field(f,'Color'+c,t,r,1)
                colour.append(round(max(0,min(1,v))*255))
            tex=f.get('TextureID',801);cols=f.get('AnimFrameSliceCountPerRow',1);total=f.get('AnimFrameTotalCount',1)
            frame=int(_field(f,'AnimFrameInitial',0,r)+_field(f,'AnimFrameTimeline',t,r))%max(1,total)
            # Left-handed source to runtime reflection; emitter is world-Y up.
            pos[2]*=-1;rot[0]*=-1;rot[1]*=-1
            rows.append(RECORD.pack(*pos,*scale,*rot,*colour,TEXTURES.index(tex),frame,f['BlendMode'],1 if p['kind']==108 else 0,cols,math.ceil(total/max(1,cols))))
        frames.append(rows)
    return frames,dict(layers=len(reader.layers()),particles=len(particles),max_visible=max(map(len,frames)),unsupported=unsupported,
        limitations=['FXR107 screen radial blur and FXR24 dynamic light are not implemented',
        'source random ranges use a fixed seed; cone distribution and ballistic integration are port policies',
        'movement55 drag and movement84 phase/wobble are not interpreted',
        'blend0 mapped to additive; blend2 to source-over; no refraction/specular FX shader'])


def convert(game_root:Path,out_dir:Path,tex3ds:Path,cache:Path):
    from soulstruct.containers import Binder,TPF
    from PIL import Image
    from . import textures as T
    from .flver_reader import read_flver
    from .flver_import import load_model
    from .character import parse_tae_ds1
    out_dir.mkdir(parents=True,exist_ok=True);cache.mkdir(parents=True,exist_ok=True)
    source=game_root/'sfx/FRPG_SfxBnd_CommonEffects.ffxbnd.dcx'
    bank=Binder.from_path(source);entries={Path(e.name.replace('\\','/')).name:e.data for e in bank.entries};used={}
    def read(name):
        data=entries[name];used[name]=hashlib.sha256(data).hexdigest();return data
    jobs=[];textures=[]
    layouts={991:(1,1),801:(1,1),1046:(1,1),20016:(8,4),20031:(8,8),1055:(1,1),20030:(8,5),50153:(8,8)}
    for ident in TEXTURES:
        texture=TPF.from_bytes(read(f's{ident:05}.tpf')).textures[0];image,_=T.decode_dds(texture.data)
        cols,rows=layouts[ident];h,w=image.shape[:2]
        # Source atlases can contain padded unused rows. Cell size follows width/columns.
        cell=w//cols;source_rows=h//cell
        size=128 if cols==1 else 256;target_cell=size//cols
        target=np.zeros((size,size,4),dtype=np.uint8)
        for y in range(source_rows):
            for x in range(cols):
                if (y+1)*target_cell>size:raise ValueError('atlas rows exceed bounded target')
                target[y*target_cell:(y+1)*target_cell,x*target_cell:(x+1)*target_cell]=np.asarray(Image.fromarray(image[y*cell:(y+1)*cell,x*cell:(x+1)*cell]).resize((target_cell,target_cell),Image.Resampling.LANCZOS))
        job=T.TextureJob(f'bomb_{ident}',0,size,size,True,False,'medium',target);job.cache_key=hashlib.sha256(texture.data+b'bomb-cell-v1').hexdigest();jobs.append(job)
        textures.append(dict(id=ident,width=w,height=h,columns=cols,source_rows=source_rows,output=size))
    converted=T.Tex3dsConverter(tex3ds,cache/'textures',1).convert_all(jobs,out_dir)
    meshes=[]
    for ident in (992,801):
        model=load_model(read_flver(read(f's{ident:05}.flver'),from_bytes=True),f's{ident:05}')
        if model.skipped or len(model.meshes)!=1:raise ValueError('unsupported bomb mesh binding')
        m=model.meshes[0];vertices=[]
        for index in m.triangles[:,[0,2,1]].reshape(-1):
            pos=m.positions[index].copy();pos[2]*=-1
            colour=np.clip(np.rint(m.colors[index]*255),0,255).astype(np.uint8)
            vertices.append(VERTEX.pack(*pos,*colour,float(m.uv0[index][0]),1-float(m.uv0[index][1])))
        meshes.append(vertices)
    # Source c0000 dummy orientation, transformed to runtime basis. DMY1 already
    # carries its bone and position; this stores only its missing local axes.
    player=Binder.from_path(game_root/'chr/c0000.chrbnd.dcx')
    flver=read_flver(next(e.data for e in player.entries if e.name.endswith('.flver')),from_bytes=True)
    dummy=next(d for d in flver.dummies if d.reference_id==17)
    forward=np.array(dummy.forward,dtype=float,copy=True);up=np.array(dummy.upward,dtype=float,copy=True)
    forward/=np.linalg.norm(forward);up/=np.linalg.norm(up);right=np.cross(up,forward);right/=np.linalg.norm(right);up=np.cross(forward,right)
    orient=np.eye(3,4);orient[:,:3]=np.column_stack((right,up,forward));reflect=np.diag([1,1,-1]);orient[:,:3]=reflect@orient[:,:3]@reflect
    anibnd=Binder.from_path(game_root/'chr/c0000.anibnd.dcx');tae=next(e.data for e in anibnd.entries if e.name.replace('\\','/').endswith('/a00.tae'))
    events=parse_tae_ds1(tae)[7550];held=[e for e in events if e.type==114 and struct.unpack_from('<i',e.params)[0]==226]
    if len(held)!=1 or struct.unpack_from('<h',held[0].params,6)[0]!=17:raise ValueError('held item source cue changed')
    props=[]
    for variant in range(2):
        actions=[a for a in Reader(read(f'f{22619+40*variant:07}.ffx')).actions() if a['kind']==61]
        if len(actions)!=1 or actions[0]['fields']['ModelID']!=992:raise ValueError('held source model changed')
        fields=actions[0]['fields'];props += [_field(fields,'Scale1'+c,default=1) for c in 'XYZ']+[_field(fields,'Color'+c,default=1) for c in 'RGBA']
    allframes=[];reports=[]
    for variant in range(2):
        frames,report=bake(Reader(read(f'f{22819+variant*40:07}.ffx')),variant);allframes+=frames;reports.append(report)
    offsets=[0];records=[]
    for frame in allframes:records+=frame;offsets.append(len(records))
    payload=struct.pack('<'+'I'*len(offsets),*offsets)+b''.join(meshes[0]+meshes[1])+b''.join(records)
    import zlib
    header=HEADER.pack(b'BFX1',1,FRAMES,len(TEXTURES),len(meshes[0]),len(meshes[1]),len(records),zlib.crc32(payload),held[0].start,held[0].end,*orient.reshape(-1),*props)
    (out_dir/'bombs.bfx').write_bytes(header+payload)
    report=dict(source=str(source),source_sha256=hashlib.sha256(source.read_bytes()).hexdigest(),files=used,textures=textures,variants=reports,
                gpu_textures=sum(x.gpu_bytes for x in converted),mesh_vertices=list(map(len,meshes)),records=len(records),bytes=len(header+payload),dummy_bone=dummy.attach_bone_index)
    (out_dir/'bomb-presentation-manifest.json').write_text(json.dumps(report,indent=2));return report

if __name__=='__main__':
    import argparse
    p=argparse.ArgumentParser();p.add_argument('game',type=Path);p.add_argument('output',type=Path);p.add_argument('--tex3ds',type=Path,required=True);p.add_argument('--cache',type=Path,required=True)
    a=p.parse_args();print(json.dumps(convert(a.game,a.output,a.tex3ds,a.cache),indent=2))

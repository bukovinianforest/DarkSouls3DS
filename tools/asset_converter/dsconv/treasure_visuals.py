"""Original treasure/own-bloodstain core billboards, not a general FX interpreter.

Runtime bindings: Obj/ChrShineTreasureSlot use 99000 + lotItem_Rarity;
the owner's BloodStainMan slot uses 96. See private executable provenance.
The finite subset retains action59/texture1036, color, size and alpha loop.
Particles, streaks, native depth bias and the second depth-dependent core are
explicitly omitted. Nothing here creates a gameplay item or a persistent flag.
"""
from pathlib import Path
import hashlib
import json
import math
import numpy as np
from .bomb_fxr import Reader, value


def near_core(r):
    found=[]
    seen=set()
    def walk(c):
        if c['at'] in seen:return
        seen.add(c['at'])
        for n in c['nodes']:
            kind=r.integer(n)
            if kind not in (37,38):continue
            ident=r.integer(n+8);child=r.node(n)
            if kind==37 and ident==2117:
                walk(r.node(child['nodes'][0]));continue
            if kind==37 and ident==2101:
                a=r.action(r.node(child['nodes'][4]))
                if a and a['kind']==59 and a['fields']['TextureID']==1036 and a['fields']['DS1R_Unk12']==0:
                    placement=child['nodes'][5]
                    if r.integer(placement+8)!=35:raise ValueError('unknown core placement')
                    if any(r.integer(x)!=7 or r.read('f',x+8)[0]!=0 for x in r.node(placement)['nodes']):
                        raise ValueError('core placement changed')
                    found.append(a)
            walk(child)
    walk(r.container(r.integer(8)+120))
    if len(found)!=1:raise ValueError('near core is not unique')
    f=found[0]['fields']
    if (f['OrientationMode'],f['BlendMode'],f['AnimFrameSliceCountPerRow'],f['AnimFrameTotalCount'])!=(1,0,1,1):
        raise ValueError('unsupported core shader/atlas')
    for key in ('RotX','RotY','RotZ','AnimFrameInitial','AnimFrameTimeline','UVShiftX','UVShiftY'):
        if f[key]['kind']!=28:raise ValueError('unexpected core motion')
    for key in ('ColorR','ColorG','ColorB','ColorA'):
        c=f[key]
        if c['kind']!=16 or len(c['times'])!=3 or c['times'][0]!=0 or not math.isclose(c['times'][1]*2,c['times'][2]):
            raise ValueError('unsupported looping core curve')
        if key!='ColorA' and len(set(c['values']))!=1:raise ValueError('nonconstant core color')
    if f['ColorA']['values'][0]!=f['ColorA']['values'][2]:raise ValueError('nonperiodic core alpha')
    return found[0], [value(f['ScaleX']),value(f['ScaleY'])]+[value(f['Color'+c]) for c in 'RGB']+list(f['ColorA']['values'][:2])+[f['ColorA']['times'][-1]]


def dummy_binding(flver):
    from .character import mat4
    d=next((d for d in flver.dummies if d.reference_id==90),None)
    if d is None:return None
    if d.attach_bone_index<0:raise ValueError('unattached treasure dummy')
    bind=[mat4(list(t),r[:,:],list(s)) for t,r,s in flver.get_bone_tree().get_bone_armature_space_transforms()]
    p=np.r_[list(d.translate),1.0]
    if d.parent_bone_index>=0:p=bind[d.parent_bone_index]@p
    local=np.linalg.inv(bind[d.attach_bone_index])@p
    return flver.bones[d.attach_bone_index].name,local[:3]


def object_point(binders,flver,clip):
    # Static MSB corpses use their authored default pose. Reuse the same HKX
    # decoder/transform convention as the character converter, without changing DSA.
    from soulstruct.havok.fromsoft.darksouls1r import AnimationHKX,SkeletonHKX
    from .character import _anim_id,mat4
    bone,local=dummy_binding(flver)
    sk=next(e for e in binders.anibnd.entries if 'skeleton' in e.name.lower()).to_binary_file(SkeletonHKX).skeleton
    bones=sk.bones;names=[b.name for b in bones];ref=sk.get_reference_poses()
    entry=next(e for e in binders.anibnd.entries if _anim_id(e.name)==clip and e.name.lower().endswith('.hkx'))
    ac=entry.to_binary_file(AnimationHKX).animation_container
    ic=ac if ac.is_interleaved else ac.to_interleaved_container()
    frames=ic.interleaved_data;track=ac.get_track_bone_indices()
    points=[]
    for frame in frames:
        poses=[ref[n] for n in names]
        for i,t in enumerate(track):
            if t>=0:poses[t]=frame[i]
        world={}
        def matrix(i):
            if i in world:return world[i]
            p=poses[i];m=mat4(list(p.translation),p.rotation.to_matrix3()[:,:],list(p.scale))
            if bones[i].parent is not None:m=matrix(names.index(bones[i].parent.name))@m
            world[i]=m;return m
        points.append((matrix(names.index(bone))@np.r_[local,1])[:3])
    if not np.allclose(points,points[0],atol=1e-5,rtol=0):raise ValueError('animated treasure anchor needs runtime sampling')
    return points[0]


def convert(game,out,tex3ds,cache,scope,header):
    from soulstruct.containers import Binder,TPF
    from soulstruct.darksouls1r.maps import MSB
    from . import textures as T,coords
    from .flver_reader import read_flver
    from .animated_objects import load_object_binders
    from .gameparam import scan_gameparam
    from .gameplay.item_data import read_lot
    out.mkdir(parents=True,exist_ok=True);cache.mkdir(parents=True,exist_ok=True)
    sources={}
    def read_path(p):
        b=p.read_bytes();sources[str(p)]=hashlib.sha256(b).hexdigest();return b
    entries={Path(e.name.replace('\\','/')).name:e.data for e in Binder.from_bytes(read_path(game/'sfx/FRPG_SfxBnd_CommonEffects.ffxbnd.dcx')).entries}
    def read(name):
        b=entries[name];sources[name]=hashlib.sha256(b).hexdigest();return b
    wrappers=[read(f'f{x:07}.ffx') for x in (99000,99002,99003)]
    if any(x[:56]+x[60:]!=wrappers[0][:56]+wrappers[0][60:] for x in wrappers):raise ValueError('rarity wrappers differ')
    for b in wrappers:
        r=Reader(b);c=r.node(r.container(r.integer(8)+120)['nodes'][0]);call=r.node(c['nodes'][8])
        if r.integer(c['nodes'][8]+8)!=14 or r.integer(call['nodes'][0]+8)!=99001:raise ValueError('treasure wrapper changed')
    cores=[near_core(Reader(read(f'f{x:07}.ffx'))) for x in (99001,96)]
    tables,param_report=scan_gameparam(game)
    lots=[]
    for ident in sorted(scope['lots']):
        row=read_lot(tables,ident)
        if row is None or row.rarity not in (0,1,2,3):raise ValueError(f'unsupported lot rarity: {ident}')
        lots.append((ident,row.rarity))
    objects={};poses={};maps={};anchors=[];unsupported_anchors=[]
    for record in scope['static']:
        ident=record['map'];name=f'm{ident//100:02}_{ident%100:02}_00_00'
        if ident not in maps:maps[ident]=MSB.from_bytes(read_path(game/f'map/MapStudio/{name}.msb'))
        msb=maps[ident];p=next(p for p in msb.objects if p.name==record['part'])
        t=next(t for t in msb.treasures if t.treasure_part==p)
        source_flag=read_lot(tables,t.item_lot_1).flag
        if t.item_lot_1!=record['lot'] or (record['flag'] and source_flag!=record['flag']):raise ValueError('support/source treasure mismatch')
        model=p.model.name
        if model not in objects:
            binders=load_object_binders(game/'obj',model);read_path(game/f'obj/{model}.objbnd.dcx')
            objects[model]=(binders,read_flver(binders.flver,from_bytes=True))
        binders,flver=objects[model]
        clip=p.default_animation;key=(model,clip)
        fallback=dummy_binding(flver) is None
        if fallback:
            if model!='o0110':
                unsupported_anchors.append(dict(record,model=model,reason='No verified object missing-dummy binding'))
                continue
            # ObjShineTreasureSlot initializes the output with object world matrix:
            # 0x140318dd2 -> 0x14020a5e0; transpose 0x140094940. Lookup90
            # 0x140226f50 returns zero WITHOUT writing on miss; 0x1400d7d10
            # takes that matrix's translation. No guessed dummy or height offset.
            point=coords.to_runtime_points(np.zeros((1,3)),*coords.msb_matrix(p.translate,p.rotate,p.scale))[0]
            binding='original-missing-dummy-object-transform'
        else:
            if key not in poses:poses[key]=object_point(binders,flver,clip)
            if record.get('opened_flag'):
                from .character import _anim_id
                for e in binders.anibnd.entries:
                    other=_anim_id(e.name)
                    if other is None or not e.name.lower().endswith('.hkx'):continue
                    if (model,other) not in poses:poses[model,other]=object_point(binders,flver,other)
                    if not np.allclose(poses[key],poses[model,other],atol=1e-5,rtol=0):raise ValueError('chest dummy moves across clips')
            linear,translation=coords.msb_matrix(p.translate,p.rotate,p.scale)
            point=coords.to_runtime_points(np.array([poses[key]]),linear,translation)[0]
            binding='original-dummy90-default-pose'
        anchors.append(dict(record,flag=source_flag,clip=clip,position=point.tolist(),binding=binding))
    # Names/offsets only; character payloads remain byte-identical.
    dummies=[]
    for model in ('c0000','c1201','c2250','c2500','c2510','c2540','c2550','c2750','c2792','c3430'):
        b=Binder.from_bytes(read_path(game/f'chr/{model}.chrbnd.dcx'))
        f=read_flver(next(e.data for e in b.entries if e.name.lower().endswith('.flver')),from_bytes=True)
        binding=dummy_binding(f)
        if binding:
            bone,point=binding;point=point*coords.MIRROR
            for alias in (model,)+ (('n6001','n6270','n6070') if model=='c0000' else ()):
                dummies.append(dict(model=alias,bone=bone,local=point.tolist()))
    t=TPF.from_bytes(read('s01036.tpf')).textures[0];pixels,_=T.decode_dds(t.data)
    h,w=pixels.shape[:2]
    if (w,h)!=(128,128):raise ValueError(f'core source dimensions changed: {w}x{h}')
    job=T.TextureJob('treasure_1036',0,w,h,True,False,'medium',pixels)
    job.cache_key=hashlib.sha256(t.data+b'treasure-core-v1').hexdigest()
    tex=T.Tex3dsConverter(tex3ds,cache/'textures',1).convert_all([job],out)
    def f(x):
        s=format(float(x),'.9g');return s+('.0' if '.' not in s and 'e' not in s else '')+'f'
    text=['// Generated by dsconv.treasure_visuals from local original data. Numeric finite subset.','#pragma once','#include <cstdint>','namespace ds::visuals::treasure_source {',
          'struct Core { float width,height,r,g,b,alpha_low,alpha_high,period; };','constexpr Core kCores[]={']
    text += ['{'+','.join(map(f,c[1]))+'},' for c in cores]
    text += ['};','struct Lot { uint32_t id; uint8_t rarity; };','constexpr Lot kLots[]={']+[f'{{{lot},{r}}},' for lot,r in lots]+['};',
          'struct Anchor { uint32_t map,lot,flag,opened_flag; const char* part; float position[3]; };','constexpr Anchor kAnchors[]={']
    text += ['{'+f'{a["map"]},{a["lot"]},{a["flag"]},{a.get("opened_flag",0)},"{a["part"]}",{{'+','.join(map(f,a['position']))+'}},' for a in anchors]
    text += ['};','struct Dummy { const char* model; const char* bone; float local[3]; };','constexpr Dummy kDummies[]={']
    text += ['{"'+a['model']+'","'+a['bone']+'",{'+','.join(map(f,a['local']))+'}},' for a in dummies]
    text += ['};',f'constexpr unsigned kMaxStatic={max(sum(a["map"]==m for a in anchors) for m in maps)};',
             'constexpr float kRecoveryOffsetY=0.10000000149f; // Original 0x14040ffd7 / float 0x1416b2264.','} // namespace ds::visuals::treasure_source','']
    header.parent.mkdir(parents=True,exist_ok=True);header.write_text('\n'.join(text))
    report=dict(sources=sources,core_actions=[c[0] for c in cores],lots=lots,anchors=anchors,unsupported_anchors=unsupported_anchors,dummies=dummies,
        gpu_textures=sum(t.gpu_bytes for t in tex),parameter_source=param_report,
        limitations=['Original near-LOD action59 core only: particles, streak/lensflare, model901 and depth-dependent second core omitted',
        'Source mode0 uses SRC_ALPHA/ONE; native soft-depth and negative render-depth bias omitted',
        'Corpse MSB default pose dummy90 baked offline; moving enemy dummy90 sampled from existing pose when available',
        'After corpse removal/reload the existing saved world-drop anchor is used without an invented offset',
        'Core alpha phase uses map presentation time; no gameplay lifetime or persistent flags'])
    (out/'treasure-source-manifest.json').write_text(json.dumps(report,indent=2,default=str))
    return dict(anchors=len(anchors),lots=len(lots),dummies=len(dummies),gpu_textures=report['gpu_textures'])


if __name__=='__main__':
    import argparse
    p=argparse.ArgumentParser();p.add_argument('game',type=Path);p.add_argument('output',type=Path)
    for name in ('tex3ds','cache','scope','header'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();print(json.dumps(convert(a.game,a.output,a.tex3ds,a.cache,json.loads(a.scope.read_text()),a.header)))

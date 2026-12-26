"""Numeric source core/weapon attachments for the finite resin presentation.

Reuses texture1036 and the shared additive core pass. The selected action59 is
connected to the FXR root/state graph; this is not a complete FXR interpreter.
The port's gameplay coating lifetime owns visibility. Other particle layers,
state evaluators, depth softness and the native fade-out tail are not emulated.

The weapon-buff spells have no such core: their FXR holds particle layers only. They borrow the resin core
sprite in the colour of their own brightest particle layer (SPELL_COLORS), a port approximation.
"""
from pathlib import Path
import argparse
import json
import math
import numpy as np
from .bomb_fxr import Reader, value
from .flver_reader import read_flver
from .gameplay.sources import Sources
from .gameplay.weapon_coating import extract as gameplay_bindings
from .gameplay.weapon_class_source import rig_model
from .gameparam import scan_gameparam
from .player import weapon_parts, held_part_rotations
from .character import mat4
from .coords import MIRROR


MAX_POINTS=8  # quads of one coated weapon (port limit)
# Magic id -> RGB of the brightest constant particle colour of its FXR (20278, 20279, 20284, 20255, 20257).
SPELL_COLORS = {3100: (0.501960814, 0.749019623, 1.0), 3110: (0.431372553, 0.572549045, 1.0),
                3120: (0.431372553, 0.572549045, 1.0), 5900: (1.0, 0.737254918, 0.368627459),
                5910: (0.792156875, 0.749019623, 1.0)}


def core(r):
    root=r.integer(8)
    if r.integer(root)!=133:raise ValueError('unsupported resin FXR root')
    found=[];seen=set()
    def walk(c, path):
        if c['at'] in seen:return
        seen.add(c['at'])
        for index,n in enumerate(c['nodes']):
            kind=r.integer(n)
            if kind not in (37,38):continue
            ident=r.integer(n+8);child=r.node(n);route=path+[dict(index=index,kind=kind,id=ident)]
            if kind==37 and ident==2101:
                nodes=child['nodes'];a=r.action(r.node(nodes[4]))
                if a and a['kind']==59:
                    if not math.isclose(r.node(nodes[0]),-1/60,abs_tol=1e-8) or r.node(nodes[3])!=0:
                        raise ValueError('unreviewed core lifetime/delay')
                    placement=nodes[5]
                    if r.integer(placement+8)!=35 or any(r.integer(x)!=7 or r.read('f',x+8)[0]!=0
                            for x in r.node(placement)['nodes']):
                        raise ValueError('unreviewed core placement')
                    found.append(dict(action=a,path=route))
            walk(child,route)
    for at in (80,120):walk(r.container(root+at),[dict(root=at)])
    states=r.integer(root+160);count=r.integer(root+168)
    if count!=2:raise ValueError('unreviewed resin state graph')
    for i in range(count):
        ep,ap=r.read('QQ',states+i*24);ne,na=r.read('II',states+i*24+16)
        if ne!=(1 if i==0 else 0) or na!=1:raise ValueError('unreviewed resin state actions')
        if ne:
            target,node=r.read('QQ',ep)
            if target!=states+24 or r.integer(node)!=136:raise ValueError('unreviewed resin transition')
        if r.integer(ap)!=(14 if i==0 else 5):raise ValueError('unreviewed resin action type')
        walk(r.container(ap+8),[dict(state=i,action=0,kind=r.integer(ap))])
    if len(found)!=1:raise ValueError('resin core must be uniquely connected')
    a=found[0]['action'];f=a['fields']
    if (f['TextureID'],f['OrientationMode'],f['BlendMode'],f['AnimFrameSliceCountPerRow'],
        f['AnimFrameTotalCount'],f['DS1R_Unk12'])!=(1036,1,0,1,1,0):
        raise ValueError('unsupported resin core shader/atlas')
    for k in ('RotX','RotY','RotZ','AnimFrameInitial','AnimFrameTimeline','UVShiftX','UVShiftY'):
        if f[k]['kind']!=28:raise ValueError('unreviewed resin core motion')
    for k in ('ColorR','ColorG','ColorB','ColorA'):
        c=f[k]
        if c['kind']!=4 or c['times']!=(0.,np.float32(.1)) or len(c['values'])!=2:
            raise ValueError('unreviewed resin core curve')
        if k!='ColorA' and c['values'][0]!=c['values'][1]:raise ValueError('nonconstant core color')
    if f['ColorA']['values']!=(0.,1.):raise ValueError('unreviewed resin alpha')
    return dict(width=value(f['ScaleX']),height=value(f['ScaleY']),
                rgb=[value(f['Color'+c])for c in 'RGB'],fade=f['ColorA']['times'][-1],
                path=found[0]['path'])


def spread(points):
    """At most MAX_POINTS of the coating dummies, each next one the farthest from those taken, in source
    order. A great axe or a halberd has up to 27; every point is an additive quad on the Old 3DS."""
    if len(points)<=MAX_POINTS:return points
    p=np.asarray(points);taken=[int(np.argmax(np.linalg.norm(p-p.mean(0),axis=1)))]
    while len(taken)<MAX_POINTS:
        taken.append(int(np.argmax(np.min([np.linalg.norm(p-p[i],axis=1)for i in taken],axis=0))))
    return [points[i]for i in sorted(taken)]


def extract(game):
    from soulstruct.containers import Binder
    data=gameplay_bindings(game);src=Sources.open(Path(game));tables,_=scan_gameparam(src.root)
    b=Binder.from_path(src.path('sfx/FRPG_SfxBnd_CommonEffects.ffxbnd.dcx'))
    cores=[]
    for item in data['items']:
        if item['hidden'] or item.get('poison'):   # the weapon is not drawn, and nothing glows; Rotten Pine Resin's FXR 22726 is not reviewed: no glow
            continue
        if item['spell']:
            base=next(c for c in cores if c['goods']==311)
            cores.append(dict(base,goods=item['goods'],fxr=item['fxr'],rgb=list(SPELL_COLORS[item['goods']]),path=[]))
            continue
        entry=next(e for e in b.entries if e.name.replace('\\','/').endswith(f'/f{item["fxr"]:07d}.ffx'))
        cores.append(dict(goods=item['goods'],fxr=item['fxr'],**core(Reader(entry.data))))
    anchors=[]
    models={}
    for weapon in data['weapons']:
        # A whip bends: its points hang on its own bones, which no rigid anchor can follow. The resin works, unseen.
        if rig_model(weapon):continue
        model=tables['EquipParamWeapon'].rows[weapon]['equipModelId']
        if model in models:
            anchors.append(dict(anchors[models[model]],weapon=weapon));continue
        models[model]=len(anchors)
        parts,info=weapon_parts(tables['EquipParamWeapon'].rows,[(weapon,'R_Weapon')],src.root/'parts')
        name=parts[0][0];rotation=np.asarray(held_part_rotations(parts,info,tables['EquipParamWeapon'].rows)[name])
        b=Binder.from_path(src.path(f'parts/{name}.partsbnd.dcx'))
        f=read_flver(next(e.data for e in b.entries if e.name.replace('\\','/').endswith(f'/{name}.flver')),from_bytes=True)
        bind=[mat4(list(t),r[:,:],list(s))for t,r,s in f.get_bone_tree().get_bone_armature_space_transforms()]
        points=[]
        for d in f.dummies:
            if d.reference_id!=206:continue
            if d.attach_bone_index!=-1:raise ValueError('animated weapon-local dummy requires a reviewed pose binding')
            point=np.r_[list(d.translate),1.]
            if d.parent_bone_index>=0:point=bind[d.parent_bone_index]@point
            points.append((MIRROR*(rotation@point[:3])).tolist())
        if not points:raise ValueError(f'weapon {weapon}: no coating dummy')
        anchors.append(dict(weapon=weapon,bone='R_Weapon',dummy=206,points=spread(points)))
    return dict(schema=1,cores=cores,anchors=anchors,sources=src.manifest(),
                gameplay_sources=data['sources'],scope=__doc__)


def header(d):
    def f(x):
        s=format(float(x),'.9g');return s+('.0'if'.'not in s and 'e'not in s else'')+'f'
    text=['// Generated by dsconv.weapon_coating_visuals. Numeric finite source subset.',
          '#pragma once','#include <cstdint>','namespace ds::visuals::weapon_fx_source {',
          'struct Core {uint32_t goods;float width,height,r,g,b,fade;};','inline constexpr Core kCores[]={']
    for c in d['cores']:text.append('    {'+str(c['goods'])+','+','.join(f(x)for x in [c['width'],c['height'],*c['rgb'],c['fade']])+'},')
    text+=['};','inline const Core* core(uint32_t goods){for(const auto& c:kCores)if(c.goods==goods)return &c;return nullptr;}',
           f'inline constexpr unsigned kMaxPoints={MAX_POINTS};',
           'struct Anchors {uint32_t weapon;unsigned count;float points[kMaxPoints][3];};','inline constexpr Anchors kAnchors[]={']
    for a in d['anchors']:text.append('    {'+str(a['weapon'])+','+str(len(a['points']))+',{'+','.join('{'+','.join(map(f,p))+'}'for p in a['points'])+'}},')
    text+=['};','inline const Anchors* anchors(uint32_t weapon){for(const auto& a:kAnchors)if(a.weapon==weapon)return &a;return nullptr;}',
           '} // namespace ds::visuals::weapon_fx_source','']
    return '\n'.join(text)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--game',type=Path,required=True)
    p.add_argument('--header',type=Path,required=True);p.add_argument('--audit',type=Path,required=True);a=p.parse_args()
    d=extract(a.game);a.header.write_text(header(d));a.audit.write_text(json.dumps(d,indent=2)+'\n')

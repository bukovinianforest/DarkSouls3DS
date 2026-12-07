"""Private source inventory for the first Hellkite bridge encounter.

No guessed trigger, damage area, replacement actor or generic clip is emitted.
The original executable is read only and never distributed.
"""
from pathlib import Path
import argparse
import hashlib
import json
import struct
from .sources import Sources, binder_entry_name
from . import event_data as E, npc_data as N
from .. import coords
from ..gameparam import scan_gameparam, npc_display_mask

MAP = 'm10_01_00_00'
BRIDGE_PARTS = tuple(f'c2550_{i:04}' for i in (11,12,13,14,15,43,44))
LOWER_PARTS = ('c1201_0000','c1201_0001','c1201_0002')
DRAGON_PARTS = ('c3430_0000','c3430_0001')
CLIPS = (7005,7006,7012)


def clean(value):
    if isinstance(value, bytes):return value.hex()
    if isinstance(value, dict):return {k:clean(v) for k,v in value.items()}
    if isinstance(value, (list,tuple)):return [clean(v) for v in value]
    return value


def extract(game: Path, out: Path):
    from soulstruct.darksouls1r.maps import MSB
    from soulstruct.containers import Binder
    from soulstruct.flver import FLVER
    from ..character import parse_tae_ds1, _root_motion
    import soulstruct.havok
    from soulstruct.havok.fromsoft.darksouls1r import AnimationHKX
    src=Sources.open(game);tables,_=scan_gameparam(game)
    for rel in ('param/GameParam/GameParam.parambnd.dcx','paramdef/paramdef.paramdefbnd.dcx'):
        src.path(rel)
    msb=MSB.from_path(src.path(f'map/MapStudio/{MAP}.msb'))
    script=E.load_script(src,f'event/{MAP}.emevd.dcx',MAP)
    facts={p['msb_part']:p for p in N.character_placements(msb)}
    actors=[]
    for name in (*BRIDGE_PARTS,*LOWER_PARTS,*DRAGON_PARTS):
        p=next(p for p in msb.characters if p.name==name)
        row=dict(facts[name]);row.update(position_runtime=list(coords.game_point_to_runtime(p.translate)),
            yaw_runtime_rad=coords.game_yaw_to_runtime(p.rotate.y),
            draw_groups=[sum(1<<(b%32) for b in p.draw_groups.enabled_bits if b//32==i) for i in range(4)],
            npc=clean(tables['NpcParam'].rows[p.character_id]),think=clean(tables['NpcThinkParam'].rows[p.ai_id]))
        actors.append(row)
    regions=[]
    for r in msb.regions:
        if 1012300<=r.entity_id<=1012340:
            regions.append(dict(entity=r.entity_id,name=r.name,position=list(coords.game_point_to_runtime(r.translate)),
                yaw=coords.game_yaw_to_runtime(r.rotate.y),shape=type(r.shape).__name__,
                dimensions={k:float(getattr(r.shape,k)) for k in ('width','depth','height','radius') if hasattr(r.shape,k)}))
    obj=next(p for p in msb.objects if p.entity_id==1011060)
    flver=FLVER.from_bytes(next(e.data for e in Binder.from_path(src.path('obj/o1060.objbnd.dcx')).entries
        if binder_entry_name(e).endswith('.flver')))
    from ..character import mat4
    import numpy as np
    bones=[mat4(list(t),r[:,:],list(s)) for t,r,s in flver.get_bone_tree().get_bone_armature_space_transforms()]
    linear,translation=coords.msb_matrix(obj.translate,obj.rotate)
    def dummy_direction(d, vector):
        parent=bones[d.parent_bone_index][:3,:3] if d.parent_bone_index>=0 else np.eye(3)
        v=coords.MIRROR*(linear @ parent @ np.asarray(list(vector),dtype=float))
        return (v/np.linalg.norm(v)).tolist()
    object_facts=dict(part=obj.name,entity=obj.entity_id,position=list(coords.game_point_to_runtime(obj.translate)),
        rotation=list(obj.rotate),meshes=len(flver.meshes),bones=[dict(name=b.name,parent=b.parent_bone_index,
        translate=list(b.translate),rotate=list(b.rotate),scale=list(b.scale)) for b in flver.bones],
        dummies=[dict(ref=d.reference_id,parent=d.parent_bone_index,attach=d.attach_bone_index,
            translate=list(d.translate),forward=list(d.forward),up=list(d.upward),
            world_forward=dummy_direction(d,d.forward),
            world_right=dummy_direction(d,np.cross(list(d.upward),list(d.forward))),
            world=list(coords.to_runtime_points(np.array([bones[d.parent_bone_index][:3,:3] @
                np.array(list(d.translate))+bones[d.parent_bone_index][:3,3]]),linear,translation)[0]))
            for d in flver.dummies])
    binder=Binder.from_path(src.path('chr/c3430.anibnd.dcx'))
    tae=parse_tae_ds1(next(e.data for e in binder.entries if binder_entry_name(e).endswith('.tae')))
    clips={}
    for clip in CLIPS:
        entry=next(e for e in binder.entries if binder_entry_name(e)==f'a00_{clip:04}.hkx')
        ac=entry.to_binary_file(AnimationHKX).animation_container;motion=_root_motion(ac)
        if motion is None:raise ValueError(f'Hellkite source root motion missing: {clip}')
        clips[clip]=dict(duration=float(ac.hkx_animation.duration),root_frames=len(motion),
            root_start=motion[0].tolist(),root_end=motion[-1].tolist(),root_sha256=hashlib.sha256(motion.tobytes()).hexdigest(),
            events=[dict(type=e.type,start=e.start,end=e.end,params=e.params[:12].hex()) for e in tae[clip]])
    for rel in ('chr/c3430.chrbnd.dcx','chr/c3430.chrtpfbdt'):src.path(rel)
    d=dict(map=MAP,actors=actors,regions=regions,fire_object=object_facts,clips=clips,
        events={i:dict(rest=script.event(i).rest,calls=[c.to_dict() for c in script.event(i).calls])
            for i in (11010899,11010790,11010791,11010780,11010784,11010200,11010900,11015302)},
        fire_behavior=clean(tables['BehaviorParam'].rows[5200]),fire_attack=clean(tables['AtkParam_Npc'].rows[5200]),
        dragon_behaviors={i:clean(r) for i,r in tables['BehaviorParam'].rows.items() if r['variationId']==34300},
        sources=src.manifest())
    d['native']=native_facts(src.path('DarkSoulsRemastered.exe'))
    npc=tables['NpcParam'].rows[343000]
    d['effects']={i:clean(tables['SpEffectParam'].rows[i]) for i in
        (npc[f'spEffectID{k}'] for k in range(8)) if i>0}
    d['effective_fire']=dict(d['fire_attack'])
    import math
    for field,rate in (('atkPhys','physicsAttackPowerRate'),('atkMag','magicAttackPowerRate'),
                       ('atkFire','fireAttackPowerRate'),('atkThun','thunderAttackPowerRate'),('atkStam','staminaAttackRate')):
        d['effective_fire'][field]*=math.prod(r[rate] for r in d['effects'].values())
    d['sources']=src.manifest()
    out.mkdir(parents=True,exist_ok=True)
    (out/'hellkite-source.json').write_text(json.dumps(d,indent=2)+'\n')
    (out/'hellkite_source_tables.h').write_text(header(d))
    return d


def native_facts(path):
    from .native_damage import SUPPORTED_SHA256
    blob=path.read_bytes()
    if hashlib.sha256(blob).hexdigest()!=SUPPORTED_SHA256:raise ValueError('unreviewed Hellkite executable')
    nt=struct.unpack_from('<I',blob,60)[0];opt=struct.unpack_from('<H',blob,nt+20)[0]
    sections=[struct.unpack_from('<4I',blob,nt+24+opt+i*40+8) for i in range(struct.unpack_from('<H',blob,nt+6)[0])]
    def raw(rva,size):
        for _,start,n,offset in sections:
            if start<=rva and rva+size<=start+n:return blob[offset+rva-start:offset+rva-start+size]
        raise ValueError('unmapped Hellkite source RVA')
    constants={hex(r):struct.unpack('<f',raw(r,4))[0] for r in
        (0x12ada08,0x12ae308,0x12d9d3c,0x12ada00,0x1332068,0x16b2270,0x12deed4,0x1332064,0x12deed0)}
    functions={name:dict(rva=a,end=b,sha256=hashlib.sha256(raw(a,b-a)).hexdigest()) for name,a,b in
        (('dispatch',0x3b7b00,0x3b7e40),('entry7005',0x3ba250,0x3ba280),
         ('dummy_times',0x3b83d0,0x3b8dc0),('paths',0x3b8df0,0x3b9b00),('update',0x3b7e50,0x3b821d))}
    if raw(0x3ba26e,5)!=bytes.fromhex('ba50140000'):raise ValueError('Hellkite7005 behavior5200 dispatch changed')
    return dict(executable_sha256=SUPPORTED_SHA256,functions=functions,constants=constants)


def header(d):
    f=lambda x:f'{float(x):.9f}f'
    lines=['// Generated by dsconv.gameplay.hellkite; original MSB/TAE/AtkParam/pinned native facts.',
        '#pragma once','#include "engine/math3d.h"','#include "gameplay/combat/equipment_source_tables.h"',
        'namespace ds::gameplay::hellkite_source {',
        'constexpr uint32_t kEntity=1010300,kFlyby=1010302,kFlybySeen=11010790,kEntrySeen=11010791,kDead=11010900;',
        'constexpr float kEntrySeconds='+f(d['clips'][7005]['duration'])+';',
        'constexpr float kBreathTime='+f(next(e['start'] for e in d['clips'][7005]['events'] if e['type']==231 and bytes.fromhex(e['params'])[:4]==struct.pack('<i',70)))+';',
        'constexpr float kRadius='+f(d['fire_attack']['hit0_Radius'])+';',
        'constexpr float kFront=40.f,kBack=10.f,kSpeed=25.f,kHeight=9.54f,kRowDelay=.5f,kSideDelay=.2f,kSideHold=5.f;',
        'struct Dummy { Vec3 point,right,forward; uint16_t ref; };','inline const Dummy kDummies[]={']
    for p in d['fire_object']['dummies']:
        lines.append('{'+','.join('{'+','.join(map(f,p[k]))+'}' for k in ('world','world_right','world_forward'))+','+str(p['ref'])+'},')
    lines+=['};','struct Region { uint32_t id; Vec3 point; float yaw,width,height,depth; };','inline const Region kRegions[]={']
    for r in d['regions']:
        q=r['dimensions'];lines.append('{%d,{%s},%s,%s,%s,%s},'%(r['entity'],','.join(map(f,r['position'])),f(r['yaw']),f(q['width']),f(q['height']),f(q['depth'])))
    a=d['effective_fire'];lines+=['};','constexpr combat_source::NpcAttack kFire={5200,%s,%s,%s,%s,%s,%s,%d,%s,%d};'%(
        f(a['atkPhys']),f(a['atkStam']),str(bool(a['disableGuard'])).lower(),f(a['atkMag']),f(a['atkFire']),f(a['atkThun']),a['atkAttribute'],f(a['atkSuperArmor']),a['dmgLevel'])]
    lines+=['struct FireGuard { uint32_t npc; float cut; };','constexpr FireGuard kGuards[]={']
    for a in d['actors']:
        if a['model']=='c3430':continue
        lines.append('{%d,%s},'%(a['npc_param'],f(a['npc']['fireGuardCutRate'])))
    return '\n'.join(lines+['};','inline float fireGuard(uint32_t npc) { for(const auto& g:kGuards)if(g.npc==npc)return g.cut;return 0; }',
        '} // namespace ds::gameplay::hellkite_source',''])


def convert(game: Path, out: Path, cache: Path, tex3ds: Path, data):
    from .. import character as C, textures as T
    from ..profiles import PROFILES
    from ..validate import validate_character_bytes
    tables,_=scan_gameparam(game)
    actors=[a for a in data['actors'] if a['model']=='c3430']
    instances=[(a['msb_part'],a['position_runtime'],a['yaw_runtime_rad'],tuple(a['draw_groups']),
        a['entity'],npc_display_mask(a['npc'])) for a in actors]
    # Export only reachable encounter attacks. Full-fight rows include dummy70
    # with no attached bone and are not licensed by these three source clips.
    judges={struct.unpack_from('<3i',bytes.fromhex(e['params']))[2]
        for clip in data['clips'].values() for e in clip['events'] if e['type']==1}
    behaviors={i:r for i,r in tables['BehaviorParam'].rows.items()
        if r['variationId']==34300 and r['behaviorJudgeId'] in judges}
    combat=dict(npc_param_id=343000,npc_row=tables['NpcParam'].rows[343000],
        behavior_rows=behaviors,atk_rows=tables['AtkParam_Npc'].rows,export_ragdoll=False,extra_dummy_refs={10})
    dest=out/'chars/c3430'
    result=C.convert_character(game/'chr','c3430',instances,dest,T.Tex3dsConverter(tex3ds,cache/'textures',4),
        PROFILES['low'],CLIPS,combat=combat)
    validation=validate_character_bytes((dest/'c3430.dsa').read_bytes(),dest)
    if validation['errors']:raise ValueError(validation)
    report=dict(stats=result.stats,validation=validation,clips=CLIPS,
        dsa_bytes=(dest/'c3430.dsa').stat().st_size)
    (out/'hellkite-conversion.json').write_text(json.dumps(report,indent=2,default=str)+'\n')
    return report


def bridge_assets(game: Path, out: Path, cache: Path, tex3ds: Path, baseline: Path):
    """Reuse the established append-only RC3.1 extension, retaining alley INST.

    The bridge adds placements to c2550, never replaces another event owner's
    placements or any delivered clip/mesh. New rats use normal conversion.
    """
    from . import burg_encounters as B, burg_restoration as R
    import shutil
    data=B.extract(game,out/'bridge-source')
    source=baseline/f'maps/{MAP}/chars/c2550/c2550.dsa'
    dest=out/'chars/c2550/c2550.dsa';dest.parent.mkdir(parents=True,exist_ok=True)
    if dest.exists():dest.chmod(0o644)
    shutil.copy2(source,dest)
    report=R.extend_model(game,source,dest,out/'donors/c2550',cache,tex3ds,data,'c2550')
    lower=B.convert_assets(game,out,cache,tex3ds,data,models=('c1201',))
    (out/'bridge-source/burg_encounter_tables.h').write_text(B.header(data))
    (out/'bridge-extension.json').write_text(json.dumps(dict(c2550=report,lower=lower),indent=2,default=str)+'\n')
    return report


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('game','out'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--cache',type=Path);p.add_argument('--tex3ds',type=Path)
    p.add_argument('--baseline',type=Path)
    a=p.parse_args();d=extract(a.game,a.out)
    if a.tex3ds:
        if not a.cache:p.error('--tex3ds requires --cache')
        convert(a.game,a.out,a.cache,a.tex3ds,d)
        if a.baseline:bridge_assets(a.game,a.out,a.cache,a.tex3ds,a.baseline)

if __name__=='__main__':main()

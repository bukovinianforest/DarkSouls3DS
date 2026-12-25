"""Original AI world bindings/think parameters, independent of rendering and DSA.

DSAP/1 accompanies original.dai. All placements use the existing coordinate conversion.
"""
from pathlib import Path
import argparse
import hashlib
import json
import math
import struct
import zlib

from . import coords
from .gamedir import map_file
from .gameparam import scan_gameparam

HEADER=struct.Struct('<4s15I')
THINK=struct.Struct('<IIII33f')
BINDING=struct.Struct('<32s32s16s8I8f12i')
REGION=struct.Struct('<32sII16f')
# The literal IDs are AI_EXCEL_THINK_PARAM_TYPE__* from original ai_define.lua.
EXCEL=('maxBackhomeDist','backhomeDist','backhomeBattleDist','nonBattleActLife','BattleStartDist',
       'bMoveOnHearSound','CannotMoveAction','battleGoalID','BackHome_LookTargetTime','BackHome_LookTargetDist',
       'BackHomeLife_OnHitEnemyWall','callHelp_IsCall','callHelp_IsReply','callHelp_MyPeerId',
       'callHelp_CallPeerId','callHelp_DelayTime','callHelp_CallActionId','callHelp_ReplyBehaviorType',
       'callHelp_ForgetTimeByArrival','callHelp_MinWaitTime','callHelp_MaxWaitTime','callHelp_ReplyActionId',
       'thinkAttr_doAdmirer')
SENSE=('eye_dist','eye_angX','eye_angY','ear_dist','nose_dist','SightTargetForgetTime')
ALIASES={'CannotMoveAction':'idAttackCannotMove','BackHomeLife_OnHitEnemyWall':'BackHomeLife_OnHitEneWal',
         'callHelp_ReplyActionId':'callHelp_ActionAnimId'}
SHAPES={'PointShape':0,'CircleShape':1,'SphereShape':2,'CylinderShape':3,'RectShape':4,'BoxShape':5}

def weapon_category(rows, weapon):
    # EquipParam upgrade levels follow the established asylum.py reinforce_level rule.
    row=rows.get(weapon) or rows.get(weapon-weapon%100) if weapon>=0 else None
    if row is None:return -1
    # PARAMDEF WEAPON_CATEGORY -> ai_define.lua WEP_CATE_*. Melee is native None.
    return {8:4,10:2,11:3,12:1}.get(int(row['weaponCategory']),0)


def fixed(s,n):
    b=s.encode('utf-8')
    if len(b)>=n:raise ValueError(f'AI binding identifier too long: {s}')
    return b.ljust(n,b'\0')


def build(game:Path,out:Path):
    from soulstruct.darksouls1r.maps import MSB
    tables,_=scan_gameparam(game)
    sources={}
    def sourced(path):
        sources[path.relative_to(game).as_posix()]=hashlib.sha256(path.read_bytes()).hexdigest()
        return path
    sourced(game/'param/GameParam/GameParam.parambnd.dcx');sourced(game/'paramdef/paramdef.paramdefbnd.dcx')
    thinks=[]
    for rid,r in sorted(tables['NpcThinkParam'].rows.items()):
        keys=[ALIASES.get(k,k) for k in EXCEL]
        mask=sum(1<<i for i,k in enumerate(keys) if k in r)
        values=[float(r[k]) for k in ('nearDist','midDist','farDist','outDist')]+[float(r[k]) if k in r else 0.0 for k in keys]+[float(r[k]) for k in SENSE]
        if not all(math.isfinite(v) for v in values):raise ValueError('nonfinite think profile')
        thinks.append(THINK.pack(rid,int(r['logicId']),int(r['battleGoalID']),mask,*values))
    bindings=[];regions=[];missing=[];maps=[]
    import numpy as np
    for path in sorted((game/'map/MapStudio').glob('*.msb')):
        map_id=path.stem
        if not (game/'script'/(map_id+'.luabnd.dcx')).is_file():continue
        msb=MSB.from_path(sourced(game/map_file(map_id)));maps.append(map_id)
        for c in msb.characters:
            npc=tables['NpcParam'].rows.get(int(c.character_id));think=tables['NpcThinkParam'].rows.get(int(c.ai_id))
            if not npc or not think or not c.model:
                missing.append(dict(map=map_id,part=c.name,npc=c.character_id,think=c.ai_id));continue
            init=tables['CharaInitParam'].rows.get(int(c.player_id)) if int(c.player_id)>0 else None
            right=int(init['equip_Wep_Right']) if init else -1;left=int(init['equip_Wep_Left']) if init else -1
            p=coords.game_point_to_runtime(c.translate)
            ids=(int(c.entity_id)&0xffffffff,int(c.character_id),int(c.ai_id),int(think['battleGoalID']),
                 int(think['logicId']),int(c.player_id)&0xffffffff,int(npc['animIdOffset']),int(npc['teamType']))
            floats=(npc['hp'],npc['stamina'],npc['hitRadius'],npc['hitHeight'],*map(float,p),coords.game_yaw_to_runtime(c.rotate.y))
            extra=tuple(int(npc[f'spEffectID{i}']) for i in range(8))+(right,left,weapon_category(tables['EquipParamWeapon'].rows,right),weapon_category(tables['EquipParamWeapon'].rows,left))
            bindings.append(BINDING.pack(fixed(map_id,32),fixed(c.name,32),fixed(c.model.name,16),*ids,*floats,*extra))
        for r in msb.regions:
            if r.entity_id<=0:continue
            shape=SHAPES.get(type(r.shape).__name__)
            if shape is None:raise ValueError(f'unsupported MSB shape: {type(r.shape).__name__}')
            rotation,position=coords.msb_matrix(r.translate,r.rotate)
            # Convert runtime world delta back to original region-local axes, preserving XZY rotation.
            inverse=rotation.T @ np.diag(coords.MIRROR)
            dims=tuple(float(getattr(r.shape,k,0)) for k in ('radius','width','depth','height'))
            values=(*map(float,coords.game_point_to_runtime(position)),*map(float,inverse.reshape(-1)),*dims)
            if not all(math.isfinite(v) for v in values):raise ValueError('nonfinite AI region')
            regions.append(REGION.pack(fixed(map_id,32),int(r.entity_id),shape,*values))
    t=b''.join(thinks);b=b''.join(bindings);r=b''.join(regions);payload=t+b+r
    header=HEADER.pack(b'DSAP',1,64,64+len(payload),len(thinks),len(bindings),len(regions),64,64+len(t),64+len(t)+len(b),THINK.size,BINDING.size,REGION.size,zlib.crc32(payload),0,0)
    out.mkdir(parents=True,exist_ok=True);binary=header+payload;(out/'original.aip').write_bytes(binary)
    manifest=dict(format='DSAP/1',sha256=hashlib.sha256(binary).hexdigest(),maps=maps,think_count=len(thinks),binding_count=len(bindings),region_count=len(regions),missing_bindings=missing,sources=sources,excel_fields={str(i+1):k for i,k in enumerate(EXCEL)})
    (out/'profiles.json').write_text(json.dumps(manifest,indent=2,sort_keys=True)+'\n');return manifest


def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--game',required=True,type=Path);p.add_argument('--out',required=True,type=Path)
    a=p.parse_args();m=build(a.game.resolve(),a.out.resolve());print(json.dumps({k:v for k,v in m.items() if k not in ('sources','missing_bindings','excel_fields')},indent=2))


if __name__=='__main__':main()

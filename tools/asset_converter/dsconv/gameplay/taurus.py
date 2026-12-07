"""Taurus encounter facts from MSB/EMEVD/GameParam/TAE; original motion/AI stays original."""
from pathlib import Path
import argparse,json,struct,math
from .sources import Sources,binder_entry_name,fmg_tables
from . import npc_data as N,event_data as E,item_data as I
from .melee_equipment import defense
from ..gameparam import scan_gameparam,npc_display_mask
from .. import coords
MAP='m10_01_00_00'
ENTITY=1010700

def extract(game:Path,out:Path):
 from soulstruct.darksouls1r.maps import MSB
 from soulstruct.containers import Binder
 from ..character import parse_tae_ds1
 src=Sources.open(game);tables,_=scan_gameparam(game)
 names,_=fmg_tables(src)
 src.path('chr/enemyCommon.esd.dcx');src.path('chr/c0000.esd.dcx')
 for f in ('param/GameParam/GameParam.parambnd.dcx','paramdef/paramdef.paramdefbnd.dcx'):src.path(f)
 msb=MSB.from_path(src.path(f'map/MapStudio/{MAP}.msb'));part=next(p for p in msb.characters if p.entity_id==ENTITY)
 npc=tables['NpcParam'].rows[part.character_id];think=tables['NpcThinkParam'].rows[part.ai_id];script=E.load_script(src,f'event/{MAP}.emevd.dcx',MAP)
 if (part.model.name,part.character_id,part.ai_id,think['battleGoalID'])!=('c2250',225000,225000,225000):raise ValueError('Taurus identity changed')
 windows=N.tae_attack_windows(src,'c2250',tables,npc['behaviorVariationId'])
 tae=parse_tae_ds1(next(e.data for e in Binder.from_path(src.path('chr/c2250.anibnd.dcx')).entries if binder_entry_name(e).endswith('.tae')))
 for f in ('chr/c2250.chrbnd.dcx','chr/c2250.chrtpfbdt'):src.path(f)
 def clean(row):return {k:v.hex() if isinstance(v,bytes) else v for k,v in dict(row).items()}
 attacks={}
 for events in windows['attack_windows'].values():
  for e in events:
   if e['ref_type']==0:
    a=tables['AtkParam_Npc'].rows[e['ref_id']];attacks[e['ref_id']]=clean(a)
 regions=[]
 for r in msb.regions:
  if r.entity_id in (1012701,1012890,1012896,1012897,1012898,1012740,1012741,1012742,1012743,1012744,1012745):
   shape=r.shape;regions.append(dict(id=r.entity_id,name=r.name,position=list(coords.game_point_to_runtime(r.translate)),rotation=list(r.rotate),shape=type(shape).__name__,dimensions={k:float(getattr(shape,k)) for k in ('width','depth','height','radius') if hasattr(shape,k)}))
 events={eid:[c.to_dict() for c in script.event(eid).calls] for eid in (11010901,11015380,11015382,11015383,11015384,11015385,11015386)}
 lua=next(e for e in Binder.from_path(src.path(f'script/{MAP}.luabnd.dcx')).entries if binder_entry_name(e)=='225000_battle.lua')
 import hashlib
 source_lua=dict(name='225000_battle.lua',sha256=hashlib.sha256(lua.data).hexdigest(),bytes=len(lua.data))
 from ..character import _root_motion
 import soulstruct.havok
 from soulstruct.havok.fromsoft.darksouls1r import AnimationHKX
 motion_binder=Binder.from_path(src.path('chr/c2250.anibnd.dcx'))
 entrance=next(e for e in motion_binder.entries if binder_entry_name(e)=='a00_9061.hkx').to_binary_file(AnimationHKX)
 root=_root_motion(entrance.animation_container)
 if root is None:raise ValueError('Taurus entrance root motion missing')
 x,y,z,_=root[-1];yaw=coords.game_yaw_to_runtime(part.rotate.y);home=coords.game_point_to_runtime(part.translate)
 retry=[home[0]+math.cos(yaw)*x+math.sin(yaw)*z,home[1]+y,home[2]-math.sin(yaw)*x+math.cos(yaw)*z]

 area=clean(tables['GameAreaParam'].rows[ENTITY]);effects={i:clean(tables['SpEffectParam'].rows[i]) for i in set(npc[f'spEffectID{x}'] for x in range(8)) if i>0}
 data=dict(drop_name=names["Weapon_name"][751000],retry=retry,map=MAP,entity=ENTITY,part=part.name,model=part.model.name,npc_id=part.character_id,think_id=part.ai_id,goal=think['battleGoalID'],npc=clean(npc),think=clean(think),defense=defense(npc,True),position=list(coords.game_point_to_runtime(part.translate)),yaw=coords.game_yaw_to_runtime(part.rotate.y),draw_groups=[sum(1<<(b%32) for b in part.draw_groups.enabled_bits if b//32==i) for i in range(4)],mask=npc_display_mask(npc),windows=windows,attacks=attacks,effects=effects,area=area,lot=I.read_lot(tables,npc['itemLotId_1']).to_dict(),regions=regions,events=events,lua=source_lua,tae={c:[dict(type=e.type,start=e.start,end=e.end,params=e.params.hex()) for e in es] for c,es in tae.items()},sources=src.manifest())
 out.mkdir(parents=True,exist_ok=True);(out/'taurus.json').write_text(json.dumps(data,indent=2)+'\n');(out/'225000_battle.luac').write_bytes(lua.data);return data

def header(d):
 n=d['npc'];t=d['think'];f=lambda x:f'{float(x):.9f}f';ls=['// Generated from local DSR MSB, EMEVD and GameParam by dsconv.gameplay.taurus.','#pragma once','#include "gameplay/combat/equipment_source_tables.h"','namespace ds::gameplay::taurus_source {',f'constexpr uint32_t kEntity={d["entity"]},kDefeated=11010901,kEntranceSeen=11015382,kBattle=11015383,kMusic=11015384;',f'constexpr uint32_t kSouls={d["area"]["bonusSoul_single"]};',f'constexpr float kHp={f(n["hp"])},kRadius={f(n["hitRadius"])},kHeight={f(n["hitHeight"])},kTurnRate={f(n["turnVellocity"]*3.141592653589793/180)};', 'constexpr float kRetry[3]={'+','.join(map(f,d['retry']))+'};', 'constexpr float kHome[3]={'+','.join(map(f,d['position']))+'};',f'constexpr float kYaw={f(d["yaw"])};', 'constexpr combat_source::NpcVariant kProfile={1010700,225000,225000,225000,0,'+f(n['hp'])+',{'+','.join(map(f,d['defense']))+'},'+f(t['eye_dist'])+','+f(t['eye_angY'])+',true,'+','.join(f(n[k]) for k in ('stamina','staminaRecoverBaseVel','physGuardCutRate','staminaGuardDef'))+',false,0,'+f(n['superArmorDurability'])+','+f(n['superArmorRecoverCorrection'])+'};','constexpr combat_source::NpcAttack kAttacks[]={']
 for aid,a in sorted(d['attacks'].items()):ls.append('{%d,%s,%s,%s,%s,%s,%s,%d,%s,%d},'%(aid,f(a['atkPhys']),f(a['atkStam']),str(bool(a['disableGuard'])).lower(),f(a['atkMag']),f(a['atkFire']),f(a['atkThun']),a['atkAttribute'],f(a['atkSuperArmor']),a['dmgLevel']))
 return '\n'.join(ls+['};','} // namespace ds::gameplay::taurus_source',''])

def convert(game:Path,map_dir:Path,cache:Path,tex3ds:Path,d):
 from .. import character as C,textures as T
 from ..profiles import PROFILES
 from ..validate import validate_character_bytes
 tables,_=scan_gameparam(game)
 available=set(d['windows']['clips']);clips={0,200,201,202,203,500,602,603,604,605,701,2000,2200,2250,9001,9061,*range(3000,3014)}
 if not clips<=available:raise ValueError(f'missing source clips {clips-available}')
 combat=dict(npc_param_id=d['npc_id'],npc_row=tables['NpcParam'].rows[d['npc_id']],behavior_rows=tables['BehaviorParam'].rows,atk_rows=tables['AtkParam_Npc'].rows)
 instances=[(d['part'],d['position'],d['yaw'],tuple(d['draw_groups']),d['entity'],d['mask'])]
 dest=map_dir/'chars/c2250';r=C.convert_character(game/'chr','c2250',instances,dest,T.Tex3dsConverter(tex3ds,cache/'textures',4),PROFILES['low'],tuple(sorted(clips)),combat=combat)
 v=validate_character_bytes((dest/'c2250.dsa').read_bytes(),dest)
 if v['errors']:raise ValueError(v)
 return dict(stats=r.stats,validation=v,clips=sorted(clips))

def main():
 p=argparse.ArgumentParser();p.add_argument('--game',type=Path,required=True);p.add_argument('--out',type=Path,required=True);p.add_argument('--header',type=Path);p.add_argument('--map-dir',type=Path);p.add_argument('--cache',type=Path);p.add_argument('--tex3ds',type=Path);a=p.parse_args();d=extract(a.game,a.out)
 if a.header:a.header.parent.mkdir(parents=True,exist_ok=True);a.header.write_text(header(d))
 if a.map_dir:
  r=convert(a.game,a.map_dir,a.cache,a.tex3ds,d);(a.out/'conversion.json').write_text(json.dumps(r,indent=2,default=str)+'\n')
if __name__=='__main__':main()

"""Source-bound player parry and MoveParam backstep facts; no runtime heuristics."""
import argparse,json,struct
from pathlib import Path
from soulstruct.containers import Binder
from ..gameparam import scan_gameparam
from ..character import parse_tae_ds1
from .sources import Sources,binder_entry_name
from .weapon_class_source import CLASS_GROUPS,ENABLED_GROUPS,PARRY_WEAPONS,WEAPONS,class_weapons,resolve_import,source_clip

# Shields with a parry row before stage 1, in row order; their rows stay byte-identical.
SHIELD_GROUP=48   # weapon_class_source CLASS_GROUPS key of the shields
LEGACY_PARRY=(1452000,1454000,1456000,1401000,1406000,1410000,1450000,1408000,1404000)

def parry_items(enabled=ENABLED_GROUPS):
 """Items with a kParryShields row: the pre-stage-1 shields, then every enableParry item
 (weapon_class_source.PARRY_WEAPONS) of the enabled classes that is not a pre-stage-1 item, ascending
 id, then (task 9) the pre-stage-1 parry weapons, which only now can be held in the left hand
 (Bandit's Knife, Scimitar), ascending id. Appending keeps every existing row in place. Rows are keyed
 by item id; the runtime parries with the left-hand item. A pre-stage-1 shield without a parry row
 (Sunlight Shield) keeps none: it was always left-hand, so its behaviour stays as before stage 1."""
 from ..player import PLAYER_EQUIPMENT
 legacy={w for w,_,_ in PLAYER_EQUIPMENT}|set(LEGACY_PARRY)
 parry=[w for g in enabled for w in class_weapons(g) if w in PARRY_WEAPONS and w not in LEGACY_PARRY]
 return (LEGACY_PARRY+tuple(sorted(w for w in parry if w not in legacy))+
         tuple(sorted(w for w in parry if w in legacy and WEAPONS[w].motion!=SHIELD_GROUP)))

def extract(game):
 src=Sources.open(game);src.path('chr/c0000.esd.dcx');src.path('chr/enemyCommon.esd.dcx')
 src.path('param/GameParam/GameParam.parambnd.dcx');src.path('paramdef/paramdef.paramdefbnd.dcx')
 tables,_=scan_gameparam(game);b=Binder.from_path(src.path('chr/c0000.anibnd.dcx'))
 tae=parse_tae_ds1(next(e.data for e in b.entries if binder_entry_name(e)=='a48.tae'))
 ev=[e for e in tae[5100] if e.type==1];assert len(ev)==1
 assert struct.unpack_from('<3i',ev[0].params)==(64,0,450)
 b=tables['BehaviorParam_PC'].rows[104800450];a=tables['AtkParam_Pc'].rows[b['refId']]
 assert (b['variationId'],b['refType'],b['behaviorJudgeId'],b['refId'])==(4800,0,450,4800450)
 assert (a['hit0_DmyPoly1'],a['hit0_DmyPoly2'],a['hitSourceType'])==(131,-1,1)
 assert not any(a[k] for k in ('atkPhys','atkMag','atkFire','atkThun','atkPhysCorrection'))
 shields=[];bindings=[]
 taes={}
 def group_tae(group):
  if group not in taes:taes[group]=parse_tae_ds1(next(e.data for e in Binder.from_path(src.path('chr/c0000.anibnd.dcx')).entries if binder_entry_name(e)==f'a{group:02d}.tae'))
  return taes[group]
 for i in parry_items():
  row=tables['EquipParamWeapon'].rows[i]
  variation=row['behaviorVariationId']
  if row['wepmotionCategory']==48:
   assert (row['enableParry'],row['wepmotionCategory'],row['wepmotionOneHandId'])==(1,48,0)
   group=row['spAtkcategory'] or row['wepmotionCategory']
   assert group in (48,91)
   clip=group*10000+5100
   assert variation in (4800,4801)
  else:
   # Parry weapons (daggers, Scimitar, Rapier): own 5100 clip in the class or special group; the
   # zero-damage contact sphere of their AtkParam row equals the shield's (dummy 131, radius 0.55).
   assert row['enableParry']==1 and WEAPONS[i].motion==row['wepmotionCategory']
   clip=resolve_import(source_clip(i,5100));group=clip//10000
  source_tae=tae if group==48 else group_tae(group)
  hits=[e for e in source_tae[clip%10000] if e.type==1];success=[e for e in source_tae[clip%10000] if e.type==0 and struct.unpack_from('<i',e.params)[0]==18]
  assert len(hits)==len(success)==1 and struct.unpack_from('<3i',hits[0].params)==(64,0,450)
  behavior=100000000+variation*1000+450
  binding=tables['BehaviorParam_PC'].rows[behavior]
  # These supported shields share a48/5100 and its zero-damage contact sphere,
  # but the small-shield behavior has its own stamina debit.
  if row['wepmotionCategory']==48:
   assert (binding['variationId'],binding['refType'],binding['behaviorJudgeId'],binding['refId'])==(variation,0,450,b['refId'])
  else:
   assert (binding['variationId'],binding['refType'],binding['behaviorJudgeId'])==(variation,0,450)
   own=tables['AtkParam_Pc'].rows[binding['refId']]
   assert all(own[k]==a[k] for k in ('hit0_DmyPoly1','hit0_DmyPoly2','hitSourceType','hit0_Radius'))
   assert not any(own[k] for k in ('atkPhys','atkMag','atkFire','atkThun','atkPhysCorrection'))
  bindings.append(dict(shield=i,behavior=behavior,stamina=binding['stamina'],clip=clip,start=hits[0].start,end=hits[0].end,success_start=success[0].start,success_end=success[0].end))
  shields.append(i)
 cancel=[e for e in tae[5100] if e.type==0 and struct.unpack_from('<i',e.params)[0]==18];assert len(cancel)==1
 return dict(parry=dict(clip=485100,behavior=104800450,attack=b['refId'],stamina=b['stamina'],dummy=131,
  radius=a['hit0_Radius'],start=ev[0].start,end=ev[0].end,success_start=cancel[0].start,success_end=cancel[0].end,shields=shields,bindings=bindings),
  backsteps=[dict(move=i,clip=tables['MoveParam'].rows[i]['stepMove']) for i in (0,5,10,15,16)],sources=src.manifest())
def header(data):
 p=data['parry'];f=lambda x:format(float(x),'.9f')+'f'
 s=['// Generated by dsconv.gameplay.context_actions from local original DSR resources.','#pragma once','#include <cstdint>','namespace ds::gameplay::context_source {']
 for name in ('clip','behavior','attack','dummy'):s.append(f'constexpr uint32_t kParry{name.title()}={p[name]};')
 for name in ('stamina','radius','start','end','success_start','success_end'):s.append(f'constexpr float kParry'+''.join(t.title() for t in name.split('_'))+'='+f(p[name])+';')
 s+=['struct ParryShield {uint32_t shield,behavior;float stamina;uint32_t clip;float start,end,success_start,success_end;};','constexpr ParryShield kParryShields[]={']
 s+=['    {'+str(r['shield'])+','+str(r['behavior'])+','+f(r['stamina'])+','+str(r['clip'])+','+','.join(f(r[k]) for k in ('start','end','success_start','success_end'))+'},' for r in p['bindings']]
 s+=['};','constexpr const ParryShield* parryShield(uint32_t id) {',
     '    for(const auto& row:kParryShields)if(row.shield==id)return &row;',
     '    return nullptr;','}',
     'constexpr uint32_t kBacksteps[]={'+','.join(str(r['clip']) for r in data['backsteps'])+'};','}']
 return '\n'.join(s)+'\n'
def main():
 a=argparse.ArgumentParser();a.add_argument('game',type=Path);a.add_argument('--json',type=Path,required=True);a.add_argument('--header',type=Path,required=True);p=a.parse_args();d=extract(p.game);p.json.write_text(json.dumps(d,indent=2)+'\n');p.header.write_text(header(d))
if __name__=='__main__':main()

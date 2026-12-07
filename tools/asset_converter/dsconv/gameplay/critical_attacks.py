"""Reviewed DS1 straight-sword backstabs; source identities, never guessed multipliers."""
import argparse
import hashlib
import json
import struct
from pathlib import Path
from soulstruct.containers import Binder
from ..gameparam import scan_gameparam
from ..character import parse_tae_ds1,tae_full_imports_ds1
from .sources import Sources, binder_entry_name
from .native_damage import SUPPORTED_SHA256


def receiver_motions(model, motions):
    required={'c2500':(2500,12500,9930,19930,2510,12510),'c2540':(2500,9930,2510),'c2550':(2500,9930,2510),'c2792':(2500,9930,2510)}.get(model,())
    return tuple(dict.fromkeys((*motions,*required)))


def extract(game):
    src = Sources.open(game)
    exe = src.path('DarkSoulsRemastered.exe')
    if hashlib.sha256(exe.read_bytes()).hexdigest() != SUPPORTED_SHA256:
        raise ValueError('critical action needs a reviewed native executable')
    src.path('param/GameParam/GameParam.parambnd.dcx')
    src.path('paramdef/paramdef.paramdefbnd.dcx')
    src.path('chr/c0000.esd.dcx')
    tables, _ = scan_gameparam(src.root)
    throws = []
    for rid in (1, 12500, 12540, 12550, 12792, 12793, 13460):
        row = dict(tables['ThrowParam'].rows[rid])
        anchors = (0, 230) if rid == 13460 else (230, 0)
        if (row['AtkChrId'], row['atkAnimId'], row['throwType'], row['AtkEnableState'],
            row['atkSorbDmyId'], row['defSorbDmyId']) != (0, 3400, 0, 1, *anchors):
            raise ValueError(f'unreviewed backstab row {rid}')
        if ((row['isSkipSphereCast'],row['dmyHasChrDirType']) != ((1,1) if rid==13460 else (0,0)) or
                any(row[k] for k in ('isSkipWepCate','escHp','selfEscCycleTime','selfEscCycleCnt'))):
            raise ValueError(f'unreviewed backstab admission {rid}')
        throws.append(dict(id=rid, **{k:v for k,v in row.items() if not isinstance(v, bytes)}))
    bnd = Binder.from_path(src.path('chr/c0000.anibnd.dcx'))
    tae = parse_tae_ds1(next(e.data for e in bnd.entries if binder_entry_name(e)=='a23.tae'))
    events = [e for e in tae[3400] if e.type==304]
    if len(events)!=1 or len(events[0].params)<8:
        raise ValueError('straight-sword backstab requires one source TAE304')
    event=events[0]
    channel, index, judge=struct.unpack_from('<Hhi',event.params)
    if (channel,index,judge)!=(240,0,500):
        raise ValueError('unreviewed native throw event arguments')
    def critical_event(weapon, logical, judge):
        clip=weapon['wepmotionCategory']*10000+logical
        seen=set()
        while True:
            if clip in seen:raise ValueError('cyclic critical import')
            seen.add(clip)
            raw=next(e.data for e in bnd.entries if binder_entry_name(e)==f'a{clip//10000:02}.tae')
            imp=tae_full_imports_ds1(raw).get(clip%10000)
            if imp is not None:clip=imp;continue
            events=[e for e in parse_tae_ds1(raw)[clip%10000] if e.type==304]
            if len(events)!=1 or struct.unpack_from('<Hhi',events[0].params)!=(240,0,judge):
                raise ValueError('unreviewed critical event')
            return clip,events[0]
    motions=[]
    for wid in (201000,202000,203000,103000,400000,211000):
        weapon=tables['EquipParamWeapon'].rows[wid]
        clip,event=critical_event(weapon,3400,500)
        behavior=[(bid,b) for bid,b in tables['BehaviorParam_PC'].rows.items()
                  if b['variationId']==weapon['behaviorVariationId'] and b['behaviorJudgeId']==judge]
        if len(behavior)!=1:raise ValueError('ambiguous critical behavior')
        bid,b=behavior[0];a=tables['AtkParam_Pc'].rows[b['refId']]
        if weapon['wepmotionCategory'] not in (20,23,28) or b['refType']!=0 or a['throwFlag']!=2:
            raise ValueError('unsupported critical weapon/attack')
        if any(a[k] for k in ('atkMag','atkFire','atkThun')):
            raise ValueError('unreviewed additional critical modifier/channel')
        motions.append(dict(weapon=wid,clip=clip,behavior=bid,attack=b['refId'],judge=judge,
            stamina=b['stamina'],physical_correction=a['atkPhysCorrection'],physical_add=a['atkPhys'],
            attribute=a['atkAttribute'],throw_flag=a['throwFlag'],critical_rate=weapon['throwAtkRate'],
            start=event.start,end=event.end,channel=channel,index=index))
    ripostes=[]
    for rid in (2,22500,22540,22550,22792,22793):
        row=dict(tables['ThrowParam'].rows[rid])
        if (row['AtkChrId'],row['atkAnimId'],row['throwType'],row['AtkEnableState'],row['defSorbDmyId'])!=(0,3201,8,1,0):
            raise ValueError(f'unreviewed riposte row {rid}')
        ripostes.append(dict(id=rid,**{k:v for k,v in row.items() if not isinstance(v,bytes)}))
    critical=[e for e in tae[3201] if e.type==304]
    if len(critical)!=1 or struct.unpack_from('<Hhi',critical[0].params)!=(240,0,510):
        raise ValueError('unreviewed riposte contact')
    riposte_motions=[]
    for wid in (201000,202000,203000,103000,400000,211000):
        weapon=tables['EquipParamWeapon'].rows[wid]
        clip,event=critical_event(weapon,3201,510)
        candidates=[(i,b) for i,b in tables['BehaviorParam_PC'].rows.items()
                    if b['variationId']==weapon['behaviorVariationId'] and b['behaviorJudgeId']==510]
        if len(candidates)!=1:raise ValueError('ambiguous riposte behavior')
        bid,b=candidates[0];a=tables['AtkParam_Pc'].rows[b['refId']]
        if b['refType']!=0 or a['throwFlag']!=2 or any(a[k] for k in ('atkMag','atkFire','atkThun')):
            raise ValueError('unreviewed riposte damage path')
        riposte_motions.append(dict(weapon=wid,clip=clip,critical_rate=weapon['throwAtkRate'],behavior=bid,attack=b['refId'],judge=510,
            stamina=b['stamina'],physical_correction=a['atkPhysCorrection'],physical_add=a['atkPhys'],
            attribute=a['atkAttribute'],start=event.start,end=event.end))
    return dict(throws=throws,motions=motions,ripostes=ripostes,riposte_motions=riposte_motions,sources=src.manifest(),
        native=dict(exe_sha256=SUPPORTED_SHA256,tae304_handler_rva=0x33f320,
                    critical_weapon_rate_rva=0x2d82ec,critical_weapon_rate_end_rva=0x2d8315))


def header(data):
    lines=['// Generated by dsconv.gameplay.critical_attacks from reviewed local DSR resources.',
           '#pragma once','#include <cstdint>','namespace ds::gameplay::critical_source {',
           'struct Throw {uint32_t id,model,victim;float distance,min_angle,max_angle,above,below,target_angle;uint16_t dummy;uint8_t turn,cast_top,cast_low;uint16_t victim_dummy;bool skip_cast;};',
           'inline constexpr Throw kBackstabs[]={']
    def f(x):return format(float(x),'.9g')+('f' if '.' in format(float(x),'.9g') else '.0f')
    def throw_lines(rows):
      result=[]
      for r in rows:
        vals=[str(r[k]) for k in ('id','DefChrId','defAnimId')]
        vals += [f(r[k]) for k in ('Dist','DiffAngMin','DiffAngMax','upperYRange','lowerYRange','diffAngMyToDef')]
        vals += [str(r[k]) for k in ('atkSorbDmyId','isTurnAtker','sphereCastRadiusRateTop','sphereCastRadiusRateLow','defSorbDmyId')]
        vals.append('true' if r['isSkipSphereCast'] else 'false')
        result.append('    {'+','.join(vals)+'},')
      return result
    lines+=throw_lines(data['throws'])
    lines+=['};','inline constexpr Throw kRipostes[]={']+throw_lines(data['ripostes'])
    lines += ['};','struct Motion {uint32_t weapon,clip,behavior,attack;float stamina,physical_correction,physical_add;uint8_t attribute;float hit_start,hit_end;float rate;};','inline constexpr Motion kMotions[]={']
    def motion_lines(rows):
      result=[]
      for m in rows:
        vals=[str(m[k]) for k in ('weapon','clip','behavior','attack')]
        vals += [f(m[k]) for k in ('stamina','physical_correction','physical_add')]
        vals += [str(m['attribute']),f(m['start']),f(m['end']),f((100+m['critical_rate'])*0.01)]
        result.append('    {'+','.join(vals)+'},')
      return result
    lines+=motion_lines(data['motions'])
    lines+=['};','inline constexpr Motion kRiposteMotions[]={']+motion_lines(data['riposte_motions'])
    return '\n'.join(lines+['};','} // namespace ds::gameplay::critical_source',''])


def main():
    p=argparse.ArgumentParser();p.add_argument('game',type=Path);p.add_argument('--json',required=True,type=Path);p.add_argument('--header',required=True,type=Path)
    args=p.parse_args();data=extract(args.game)
    args.json.write_text(json.dumps(data,indent=2)+'\n');args.header.write_text(header(data))

if __name__=='__main__':main()

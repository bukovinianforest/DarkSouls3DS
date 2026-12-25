"""Backstabs and ripostes of the player: ThrowParam rows by victim, the attack of each weapon's clip.

Who can be thrown, and when (KB gameplay_semantics "critical.victim"): a ThrowParam row of the player (AtkChrId 0) names the
victim's model (DefChrId); throwType 0 needs nothing of the victim, throwType 8 the throwCondition 2 of SpEffect 30. Only the
clip 2100 gives that effect, for its first 1.83 s (humans 1.57 s), and a parried character plays 2100: an attack of type 64
that lands in a window of TAE 0 flag 5 is received as type 5 (native 0x37ABC0), and the state machines answer it with 2100.
Models without a row (c2791, c3491, c3501 and all bosses but c5370) cannot be thrown."""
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
from .weapon_class_source import CLASS_GROUPS, CRITICALS, ENABLED_GROUPS, SHIELD_GROUPS, class_weapons

# Weapons with criticals before stage 1, in row order; their rows stay byte-identical.
LEGACY_CRITICAL_WEAPONS = (201000, 202000, 203000, 103000, 400000, 211000)


def critical_weapons(enabled=ENABLED_GROUPS):
    """Weapons that get backstab/riposte rows: the pre-stage-1 six, then every weapon of the enabled
    classes that is not a pre-stage-1 item (player.PLAYER_EQUIPMENT keeps its rows unchanged) and
    has criticals in weapon_class_source.CRITICALS, ascending id. Two-hit criticals give two rows
    each (weapon_critical); only the unknown a26_3201 second-event form is a gap."""
    from ..player import PLAYER_EQUIPMENT
    legacy = {wid for wid, _, _ in PLAYER_EQUIPMENT} | set(LEGACY_CRITICAL_WEAPONS)
    new = sorted(w for g in enabled if g not in SHIELD_GROUPS for w in class_weapons(g) if w not in legacy and w in CRITICALS)
    return LEGACY_CRITICAL_WEAPONS + tuple(new)


def player_anibnd(game):
    return Binder.from_path(Sources.open(game).path('chr/c0000.anibnd.dcx'))


def critical_hits(events, judge):
    """The reviewed TAE304 ThrowAttackBehavior events of one backstab/riposte clip, in time order:
    one event (240, 0, judge), or the two-hit form (240, 0, judge) then (240, 0, judge+1) with the
    second starting after the first ends (axes, hammers, ultra greatswords; KB gameplay_semantics 69).
    None: the two-hit form whose second event's first byte is 0 instead of 240 (a26_3201, judge 511).
    The TAE304 handler (RVA 0x33f320) forwards that byte to thunk 0x14310600b in protected code, so its
    meaning is unknown and the critical is a recorded gap. Any other shape raises."""
    events=sorted(events,key=lambda e:e.start)
    args=[struct.unpack_from('<Hhi',e.params) for e in events]
    if len(events)==1 and args[0]==(240,0,judge):return events
    if (len(events)==2 and args[0]==(240,0,judge) and args[1][1:]==(0,judge+1) and
            events[0].end<=events[1].start):
        if args[1][0]==240:return events
        if args[1][0]==0:return None
    raise ValueError(f'unreviewed critical event shape {args}')


def critical_event(bnd, weapon, logical, judge, allow_gap=False):
    """(resolved clip, its reviewed TAE304 events or None for the recorded gap) of a weapon's backstab
    (3400) / riposte (3201), in its special group when that has the clip (weapon_class_source, override
    rule) else in its wepmotionCategory group, following full imports (critical_hits).
    allow_gap returns the raw TAE304 events of the recorded gap instead of None (the fact table)."""
    clip=weapon['wepmotionCategory']*10000+logical
    special=weapon['spAtkcategory']
    if special and logical in next(parse_tae_ds1(e.data) for e in bnd.entries if binder_entry_name(e)==f'a{special}.tae'):
        clip=special*10000+logical
    seen=set()
    while True:
        if clip in seen:raise ValueError('cyclic critical import')
        seen.add(clip)
        raw=next(e.data for e in bnd.entries if binder_entry_name(e)==f'a{clip//10000:02}.tae')
        imp=tae_full_imports_ds1(raw).get(clip%10000)
        if imp is not None:clip=imp;continue
        events=[e for e in parse_tae_ds1(raw)[clip%10000] if e.type==304]
        hits=critical_hits(events,judge)
        return clip,sorted(events,key=lambda e:e.start) if hits is None and allow_gap else hits


def weapon_critical(tables, bnd, wid, logical, judge):
    """The kMotions (3400, judge 500) or kRiposteMotions (3201, judge 510) rows of one weapon, one per
    TAE304 hit (hit 0, then hit 1 of a two-hit critical, judge+1), or None for a recorded gap
    (critical_hits). Same checks per hit as the reviewed straight-sword rows: one BehaviorParam_PC row
    of the weapon's variation, refType 0, AtkParam_Pc throwFlag 2, physical only."""
    weapon=tables['EquipParamWeapon'].rows[wid]
    if weapon['wepmotionCategory'] not in CLASS_GROUPS or weapon['wepmotionCategory'] in SHIELD_GROUPS:
        raise ValueError('unsupported critical weapon class')
    clip,events=critical_event(bnd,weapon,logical,judge)
    if events is None:return None
    rows=[]
    for hit,event in enumerate(events):
        hit_judge=struct.unpack_from('<Hhi',event.params)[2]
        behavior=[(bid,b) for bid,b in tables['BehaviorParam_PC'].rows.items()
                  if b['variationId']==weapon['behaviorVariationId'] and b['behaviorJudgeId']==hit_judge]
        if len(behavior)!=1:raise ValueError('ambiguous critical behavior')
        bid,b=behavior[0];a=tables['AtkParam_Pc'].rows[b['refId']]
        if b['refType']!=0 or a['throwFlag']!=2:raise ValueError('unsupported critical weapon/attack')
        # One correction serves all four damage channels.
        if any(a[k] for k in ('atkMag','atkFire','atkThun')) or \
                len({a[f'atk{c}Correction'] for c in ('Phys','Mag','Fire','Thun')})!=1:
            raise ValueError('unreviewed additional critical modifier/channel')
        rows.append(dict(weapon=wid,clip=clip,behavior=bid,attack=b['refId'],judge=hit_judge,hit=hit,
            stamina=b['stamina'],physical_correction=a['atkPhysCorrection'],physical_add=a['atkPhys'],
            attribute=a['atkAttribute'],throw_flag=a['throwFlag'],critical_rate=weapon['throwAtkRate'],
            start=event.start,end=event.end))
    if wid in CRITICALS:
        known={c.logical:c for c in CRITICALS[wid]}[logical]
        if (known.clip,known.judges,known.behaviors,known.attacks)!=(
                clip,tuple(r['judge'] for r in rows),tuple(r['behavior'] for r in rows),tuple(r['attack'] for r in rows)):
            raise ValueError(f'{wid}/{logical}: critical row differs from weapon_class_source.CRITICALS')
    return rows


# Victims by model number, checked against ThrowParam by extract(). 0: humans.
BACKSTAB_MODELS = (0, 2060, 2280, 2390, 2400, 2410, 2500, 2510, 2520, 2530, 2540, 2550, 2560, 2640, 2650, 2660, 2690, 2700, 2790,
                   2792, 2793, 2794, 2795, 2800, 2810, 2811, 2820, 2840, 2900, 2920, 3330, 3460, 4090, 4130, 4150, 4160)
RIPOSTE_MODELS = (0, 2060, 2390, 2400, 2410, 2500, 2510, 2520, 2530, 2540, 2550, 2560, 2640, 2660, 2690, 2700, 2790, 2792, 2793,
                  2794, 2795, 2800, 2810, 2820, 2840, 2900, 2920, 4130, 4150, 4160, 5370)
PARRY_ONLY_MODELS = (2570, 2591, 3460, 3461, 3471)       # parried like the others (TAE 0 flag 5, clip 2100), no row to riposte
PARRIED, BACKSTABBED, RIPOSTED = 2100, 2500, 2510
WEAK_EFFECT = 30                             # SpEffect of the clip 2100: throwCondition 2
NO_THROW_EFFECTS = (35, 39, 4170, 4611)      # throwCondition 1: no throw while the clip of a hard fall holds one


def victim_clips(model: str) -> tuple[int, ...]:
    """The clips an enemy model (cNNNN) plays as the victim of a backstab, a parry and a riposte."""
    number = int(model[1:]) if model[:1] == 'c' and model[1:].isdigit() else -1
    return ((BACKSTABBED,) if number in BACKSTAB_MODELS else ()) + ((PARRIED, RIPOSTED) if number in RIPOSTE_MODELS else ()) + \
        ((PARRIED,) if number in PARRY_ONLY_MODELS else ())


def receiver_motions(model, motions):
    """`motions` and the victim's clips, also those of the animation sets (offsets of 10000) the list has reactions of."""
    sets = {0} | {m // 10000 * 10000 for m in motions if m % 10000 == 2000}
    return tuple(dict.fromkeys((*motions, *(s + c for c in victim_clips(model) for s in sorted(sets)))))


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
    def victims(kind):
        return {rid: row for rid, row in sorted(tables['ThrowParam'].rows.items())
                if row['AtkChrId'] == 0 and row['throwType'] == kind and row['atkAnimId']}
    for kind, models in ((0, BACKSTAB_MODELS), (8, RIPOSTE_MODELS)):
        if tuple(sorted(row['DefChrId'] for row in victims(kind).values())) != models:
            raise ValueError(f'ThrowParam names other victims of throw type {kind}')
    weak = tables['SpEffectParam'].rows[WEAK_EFFECT]
    if weak['throwCondition'] != 2:
        raise ValueError('SpEffect 30 no longer opens its character for a riposte')
    if tuple(sorted(i for i, r in tables['SpEffectParam'].rows.items() if r['throwCondition'] == 1)) != NO_THROW_EFFECTS:
        raise ValueError('other SpEffects forbid throws')
    for rid, row in victims(0).items():
        row = dict(row)
        anchors = (0, 230) if rid == 13460 else (245 if rid == 12700 else 230, 0)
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
    motions=[];riposte_motions=[];gaps=[]
    for wid in critical_weapons():
        for logical,judge,rows in ((3400,500,motions),(3201,510,riposte_motions)):
            found=weapon_critical(tables,bnd,wid,logical,judge)
            if found is None:
                gaps.append(dict(weapon=wid,logical_clip=logical,
                                 reason='two-hit critical: second TAE304 first byte 0, not 240 (meaning unknown)'));continue
            rows.extend(found)
    for m in motions:m.update(channel=channel,index=index)
    ripostes=[]
    for rid,row in victims(8).items():
        row=dict(row)
        if (row['atkAnimId'],row['AtkEnableState'],row['defSorbDmyId'],row['isSkipSphereCast'],row['isSkipWepCate'])!=(3201,1,0,0,0):
            raise ValueError(f'unreviewed riposte row {rid}')
        ripostes.append(dict(id=rid,**{k:v for k,v in row.items() if not isinstance(v,bytes)}))
    critical=[e for e in tae[3201] if e.type==304]
    if len(critical)!=1 or struct.unpack_from('<Hhi',critical[0].params)!=(240,0,510):
        raise ValueError('unreviewed riposte contact')
    for m in riposte_motions:
        for key in ('throw_flag',):m.pop(key)
    return dict(throws=throws,motions=motions,ripostes=ripostes,riposte_motions=riposte_motions,critical_gaps=gaps,sources=src.manifest(),
        native=dict(exe_sha256=SUPPORTED_SHA256,tae304_handler_rva=0x33f320,
                    critical_weapon_rate_rva=0x2d82ec,critical_weapon_rate_end_rva=0x2d8315))


def header(data):
    lines=['// Generated by dsconv.gameplay.critical_attacks from reviewed local DSR resources.',
           '#pragma once','#include <cstdint>','namespace ds::gameplay::critical_source {',
           'struct Throw {uint32_t id,model,victim;float distance,min_angle,max_angle,above,below,target_angle;uint16_t dummy;uint8_t turn,cast_top,cast_low;uint16_t victim_dummy;bool skip_cast;};',
           '// What a parried character plays, the SpEffect of that clip that lets it be riposted, those that forbid every throw.',
           f'inline constexpr uint32_t kParriedClip={PARRIED},kWeakEffect={WEAK_EFFECT},kNoThrowEffects[]={{{",".join(map(str,NO_THROW_EFFECTS))}}};',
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
    lines += ['};','// hit: TAE304 event of the clip (0 = judge 500/510; 1 = judge 501/511 of a two-hit critical, row right after hit 0).',
              'struct Motion {uint32_t weapon,clip,behavior,attack;float stamina,physical_correction,physical_add;uint8_t attribute;float hit_start,hit_end;float rate;uint8_t hit;};','inline constexpr Motion kMotions[]={']
    def motion_lines(rows):
      result=[]
      for m in rows:
        vals=[str(m[k]) for k in ('weapon','clip','behavior','attack')]
        vals += [f(m[k]) for k in ('stamina','physical_correction','physical_add')]
        vals += [str(m['attribute']),f(m['start']),f(m['end']),f((100+m['critical_rate'])*0.01),str(m['hit'])]
        result.append('    {'+','.join(vals)+'},')
      return result
    lines+=motion_lines(data['motions'])
    lines+=['};','inline constexpr Motion kRiposteMotions[]={']+motion_lines(data['riposte_motions'])
    return '\n'.join(lines+['};','} // namespace ds::gameplay::critical_source',''])


def dump_json(data):
    """Deterministic JSON of extract() (sorted keys)."""
    return json.dumps(data,indent=2,sort_keys=True)+'\n'


def main():
    p=argparse.ArgumentParser();p.add_argument('game',type=Path);p.add_argument('--json',required=True,type=Path);p.add_argument('--header',required=True,type=Path)
    args=p.parse_args();data=extract(args.game)
    args.json.write_text(dump_json(data));args.header.write_text(header(data))

if __name__=='__main__':main()

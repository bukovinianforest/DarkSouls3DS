"""Source-owned Hellkite perch choices and append-only animation extension.

EMEVD owns the perch. The 343000 Lua GOAL is the separate ground phase.
All decompiled scripts, original bytes and converted assets remain private.
"""
from pathlib import Path
import argparse
import hashlib
import json
import math
import re
import struct
from .sources import Sources, binder_entry_name
from . import event_data as E
from .hellkite import clean
from .native_damage import read_supported, SUPPORTED_SHA256
from ..gameparam import scan_gameparam

CLIPS = (7004, 7008, 7009, 7011)
# Reviewed dispatch3b7c80 -> these setup functions -> common dummy/path builders.
# clip: setup RVA, front constant RVA, back constant RVA (None means xorps zero), attack
SETUPS = {7004: (0x3ba210, 0x12ada08, None, 5190),
          7008: (0x3ba290, 0x132c8d8, None, 5210),
          7009: (0x3ba2d0, 0x133206c, 0x12bddcc, 5220),
          7011: (0x3ba310, 0x12ae314, 0x12c3ee0, 5230)}


def extract(game):
    from soulstruct.containers import Binder
    from ..character import parse_tae_ds1
    src = Sources.open(game)
    script = E.load_script(src, 'event/m10_01_00_00.emevd.dcx', 'm10_01_00_00')
    binder = Binder.from_path(src.path('chr/c3430.anibnd.dcx'))
    tae = parse_tae_ds1(next(e.data for e in binder.entries if binder_entry_name(e).endswith('.tae')))
    src.path('param/GameParam/GameParam.parambnd.dcx')
    src.path('paramdef/paramdef.paramdefbnd.dcx')
    tables, _ = scan_gameparam(game)
    _, _, raw = read_supported(src.path('DarkSoulsRemastered.exe'))
    frames = {}
    for call in script.event(11010805).calls:
        if call.name != 'WaitFrames':
            continue
        match = re.search(r'right=(\d+)', ' '.join(call.guards))
        if not match:
            raise ValueError('unbound perch duration')
        frames[int(match[1])] = call.args['frames']
    choice_range = E.find(script.event(11015302).calls, 'EnableRandomFlagInRange')[0].args['flag_range']
    choices = []
    for event in (11010805, 11010800):
        for i in script.instances_of(event):
            a = i.args
            choices.append(dict(slot=i.slot, event=event, condition=a['flag'],
                                first=a['first_flag']-choice_range[0], last=a['last_flag']-choice_range[0],
                                clip=a['animation_id']))
    # Source constructor order is the arbitration witness; conflicting simultaneous
    # predicates are not silently assigned a guessed winner by the runtime.
    choices.sort(key=lambda c: (c['condition'], c['first']))
    effects = [tables['SpEffectParam'].rows[v] for k, v in tables['NpcParam'].rows[343000].items()
               if k.startswith('spEffectID') and v > 0]
    def attack(row_id):
        a = dict(tables['AtkParam_Npc'].rows[row_id])
        for field, rate in (('atkPhys','physicsAttackPowerRate'), ('atkMag','magicAttackPowerRate'),
                            ('atkFire','fireAttackPowerRate'), ('atkThun','thunderAttackPowerRate'),
                            ('atkStam','staminaAttackRate')):
            a[field] *= math.prod(e[rate] for e in effects)
        return clean(a)
    actions = []
    for clip in CLIPS:
        rva, front, back, row = SETUPS[clip]
        signals = [e for e in tae[clip] if e.type == 231 and struct.unpack_from('<I',e.params)[0] in (60,80,90,100)]
        windows = [e for e in tae[clip] if e.type == 1]
        if len(signals) != 1 or len(windows) != 1:
            raise ValueError('perch event count changed')
        judge = struct.unpack_from('<3I',windows[0].params)[2]
        behavior = next(v for v in tables['BehaviorParam'].rows.values()
                        if v['variationId'] == 34300 and v['behaviorJudgeId'] == judge)
        if behavior['refType'] != 0:
            raise ValueError('perch direct attack is not an AtkParam')
        actions.append(dict(clip=clip, frames=frames[clip], trigger=signals[0].start,
                            signal=struct.unpack_from('<I',signals[0].params)[0],
                            front=struct.unpack('<f',raw(front,4))[0],
                            back=struct.unpack('<f',raw(back,4))[0] if back else 0,
                            fire=attack(row), direct=attack(behavior['refId']), direct_id=behavior['refId'], judge=judge,
                            setup_rva=rva, setup_sha256=hashlib.sha256(raw(rva,0x30)).hexdigest(),
                            front_rva=front, back_rva=back,
                            events=[dict(type=e.type,start=e.start,end=e.end,params=e.params[:16].hex()) for e in tae[clip]]))
    events = (11010899,11010791,11015302,11010805,11010800,11015303,11015304,
              11015307,11015308,11010850,11010782,11010200,11010100)
    return dict(actions=actions, choices=choices, idle_frames=frames[7006],
                tickets=choice_range[1]-choice_range[0]+1,
                ground_wait=E.find(script.event(11015304).calls,'Wait')[0].args['seconds'],
                events={i:dict(rest=script.event(i).rest,calls=[c.to_dict() for c in script.event(i).calls]) for i in events},
                executable_sha256=SUPPORTED_SHA256,sources=src.manifest())


def header(d):
    f = lambda x: f'{float(x):.9f}f'
    def attack(a):
        return '{%d,%s,%s,%s,%s,%s,%s,%d,%s,%d}' % (a['id'],f(a['atkPhys']),f(a['atkStam']),
            str(bool(a['disableGuard'])).lower(),f(a['atkMag']),f(a['atkFire']),f(a['atkThun']),
            a['atkAttribute'],f(a['atkSuperArmor']),a['dmgLevel'])
    lines = ['// Generated by dsconv.gameplay.hellkite_repeat from pinned local source.',
             '#pragma once', '#include "hellkite_source_tables.h"',
             '#include "gameplay/core/event_choice.h"', 'namespace ds::gameplay::hellkite_source {',
             'struct Breath { uint32_t clip; float trigger,front,back,radius; combat_source::NpcAttack attack; float radial_range=0,radial_divisor=1,radial_time_scale=1; };',
             'inline constexpr Breath kEntryBreath{7005,kBreathTime,kFront,kBack,kRadius,kFire};',
             'inline constexpr Breath kPerchBreaths[]={']
    for a in d['actions']:
        row = dict(a['fire'], id=SETUPS[a['clip']][3])
        lines.append('{%d,%s,%s,%s,%s,%s},' % (a['clip'],f(a['trigger']),f(a['front']),f(a['back']),f(row['hit0_Radius']),attack(row)))
    lines += ['};', 'inline constexpr combat_source::NpcAttack kPerchDirect[]={']
    for a in d['actions']:
        row=dict(a['direct'],id=a['direct_id'])
        lines.append(attack(row)+',')
    lines += ['};', 'inline constexpr EventChoice kPerchChoices[]={']
    for c in d['choices']:
        lines.append('{%d,%d,%d,%d,%d},' % (1 << (c['condition']-11015350),c['first'],c['last'],
                     c['clip'],next((a['frames'] for a in d['actions'] if a['clip']==c['clip']),d['idle_frames'] if c['clip']==7006 else 0)))
    lines += ['};', f'constexpr unsigned kPerchTickets={d["tickets"]};',
              'constexpr float kGroundWait='+f(d['ground_wait'])+';',
              'inline const Breath* breath(uint32_t clip) {',
              ' if(clip==7005)return &kEntryBreath;',
              ' for(const auto& b:kPerchBreaths)if(b.clip==clip)return &b;', ' return nullptr;',
              '}', 'inline const combat_source::NpcAttack* attack(uint32_t id) {',
              ' if(id==kFire.id)return &kFire;',
              ' for(const auto& b:kPerchBreaths)if(b.attack.id==id)return &b.attack;',
              ' for(const auto& a:kPerchDirect)if(a.id==id)return &a;', ' return nullptr;',
              '}', '} // namespace ds::gameplay::hellkite_source', '']
    return '\n'.join(lines)


def extend(game, base, output, work, tex3ds, facts):
    from .. import character as C, formats as F, textures as T
    from ..profiles import PROFILES
    from ..animation_patch import append_animations
    from ..validate import validate_character_bytes
    from .burg_restoration import _semantics
    if output.exists() or work.exists():
        raise ValueError('new output and work paths required')
    work.mkdir(parents=True); output.parent.mkdir(parents=True,exist_ok=True)
    old_blob=base.read_bytes(); old=F.read_character(old_blob)
    tables,_=scan_gameparam(game)
    old_judges={r[0] for r in old.section('ATK1',F.CHAR_ATTACK)}
    judges=old_judges | {a['judge'] for a in facts['actions']}
    behaviors={i:r for i,r in tables['BehaviorParam'].rows.items()
               if r['variationId']==34300 and r['behaviorJudgeId'] in judges}
    combat=dict(npc_param_id=343000,npc_row=tables['NpcParam'].rows[343000],behavior_rows=behaviors,
                atk_rows=tables['AtkParam_Npc'].rows,export_ragdoll=False,extra_dummy_refs={10})
    result=C.convert_character(game/'chr','c3430',[],work/'donor',
        T.Tex3dsConverter(tex3ds,work/'textures',2),PROFILES['low'],CLIPS,combat=combat)
    donor_blob=(work/'donor/c3430.dsa').read_bytes(); donor=F.read_character(donor_blob)
    extended=F.read_character(append_animations(old_blob,donor_blob,CLIPS))
    after=_semantics(donor)
    for judge,value in _semantics(old).items():
        if after.get(judge)!=value:raise ValueError('old attack changed')
    writer=F.ContainerWriter(F.CHAR_MAGIC,F.CHAR_VERSION)
    for tag in extended.sections:
        payload,count=(donor if tag in ('DMY1','ATK1') else extended).section(tag)
        writer.add_section(tag,payload,count)
    blob=writer.build(); validation=validate_character_bytes(blob)
    if validation['errors']:raise ValueError(validation)
    output.write_bytes(blob)
    child=F.read_character(blob)
    changed={'ANIM','EVNT','KEYS','RMIX','RMOT','DMY1','ATK1'}
    for tag in old.sections:
        if tag not in changed and old.section(tag)!=child.section(tag):raise ValueError('unrelated section changed: '+tag)
    report=dict(parent_sha256=hashlib.sha256(old_blob).hexdigest(),sha256=hashlib.sha256(blob).hexdigest(),
                bytes_before=len(old_blob),bytes_after=len(blob),added_clips=CLIPS,validation=validation,
                sections={tag:len(child.section(tag)[0])-len(old.section(tag)[0]) for tag in changed},stats=result.stats)
    (work/'manifest.json').write_text(json.dumps(report,indent=2,default=str)+'\n')
    return report


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('game','out'):p.add_argument('--'+name,type=Path,required=True)
    for name in ('base','asset','work','tex3ds'):p.add_argument('--'+name,type=Path)
    a=p.parse_args();d=extract(a.game);a.out.mkdir(parents=True,exist_ok=True)
    (a.out/'source.json').write_text(json.dumps(d,indent=2)+'\n')
    (a.out/'hellkite_repeat_source.h').write_text(header(d))
    if a.base:
        print(json.dumps(extend(a.game,a.base,a.asset,a.work,a.tex3ds,d),indent=2,default=str))

if __name__=='__main__':main()

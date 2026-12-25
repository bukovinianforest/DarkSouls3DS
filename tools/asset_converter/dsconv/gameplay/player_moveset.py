"""Reviewed Knight player hand actions and body-kick source bindings.

Portable input chords are a runtime policy. No input timing or damage constants
are inferred here: ESD, TAE, PC equipment rows and pinned native constants only.
"""
from pathlib import Path
import argparse,ast,json,struct
from soulstruct.containers import Binder
from soulstruct.darksouls1r.ezstate.esd import ChrESD
from soulstruct.base.ezstate.esd.esd_type import ESDType
from .sources import Sources,binder_entry_name
from .native_damage import extract as native_damage
from ..character import parse_tae_ds1
from ..gameparam import scan_gameparam

# kKicks is keyed by clip (moveset_source::kick): one row per body-kick clip of a motion group. Its
# behavior/attack name the group's representative weapon; the runtime reads only the clip's dummy,
# radius and TAE307 window from it, damage and stamina come from each weapon's own kPlayerMotions row.
# Pre-stage-1 rows keep their weapon (a23: Broadsword 202000, variation 2301; a20: Bandit's Knife
# 103000, variation 2001; the greatsword and great axe/hammer classes their first shipped weapon) and their
# order; other groups use their lowest weapon id.
KICK_GROUP_ORDER = (23, 20)
KICK_REPRESENTATIVE = {23: 202000, 20: 103000, 25: 310000, 32: 751000, 35: 852000}


def kick_rows(tables, tae, groups):
    """kKicks rows of the shipped weapons of the given motion groups (weapon_class_source).

    A weapon's 3100/4100 (source_clip: its special group first) is a body kick when the
    import-resolved clip (melee_equipment.PlayerTae) has no TAE1 attack and exactly one TAE307
    (0, 8, 410/420); every weapon that plays the clip must then bind that judge to an AtkParam_Pc body
    sphere (hitSourceType 1, dummy 5, no HP channel), and all of them must agree on what the
    clip-keyed row carries (dummy, radius, knockback, dmgLevel), else ValueError. `weapons` maps each
    weapon to its own (BehaviorParam_PC, AtkParam_Pc) ids. a27/a28 3100/4100 are TAE1 attacks: no row
    (their weapons attack through kPlayerMotions). A clip no weapon has (a42_4100) has no row."""
    from .weapon_class_source import WEAPONS, class_weapons, source_clip
    order=[g for g in KICK_GROUP_ORDER if g in groups]+sorted(g for g in groups if g not in KICK_GROUP_ORDER)
    clips=[]                                   # (clip, logical, judge) in row order
    users={}
    for special in (False,True):               # the motion groups' clips first, then the special groups'
        for group in order:
            for logical,judge in ((3100,410),(4100,420)):
                for wid in sorted(class_weapons(group)):
                    clip=source_clip(wid,logical)
                    if clip is None or (clip//10000!=group)!=special:continue
                    if clip not in users:clips.append((clip,logical,judge));users[clip]=[]
                    users[clip].append(wid)
    rows=[]
    for clip,logical,judge in clips:
        weapons=users[clip];group=clip//10000
        resolved,source=tae.resolved(group,logical)
        if any(e.type==1 for e in source):continue
        events=[e for e in source if e.type==307]
        if len(events)!=1 or struct.unpack_from('<3i',events[0].params)!=(0,8,judge):raise ValueError('unreviewed source body kick')
        per_weapon={};shapes=set()
        for wid in weapons:
            behavior_id=100000000+WEAPONS[wid].variation*1000+judge;behavior=tables['BehaviorParam_PC'].rows[behavior_id]
            if behavior['refType']!=0:raise ValueError('kick must bind AtkParam_Pc')
            attack=tables['AtkParam_Pc'].rows[behavior['refId']]
            if attack['hitSourceType']!=1 or attack['hit0_DmyPoly1']!=5 or attack['hit0_DmyPoly2']!=-1:raise ValueError('kick body dummy changed')
            if any(attack[f'atk{q}'] or attack[f'atk{q}Correction'] for q in ('Phys','Mag','Fire','Thun')):raise ValueError('kick HP channel changed')
            per_weapon[wid]=(behavior_id,int(behavior['refId']))
            shapes.add((attack['hit0_Radius'],attack['knockbackDist'],attack['dmgLevel']))
        if len(shapes)!=1:raise ValueError(f'kick clip {clip}: weapons disagree {sorted(shapes)}')
        wid=KICK_REPRESENTATIVE.get(group,weapons[0]);behavior_id,_=per_weapon[wid]
        behavior=tables['BehaviorParam_PC'].rows[behavior_id];attack=tables['AtkParam_Pc'].rows[behavior['refId']]
        rows.append(dict(logical=logical,clip=clip,resolved=resolved,judge=judge,behavior=behavior_id,
                         attack=behavior['refId'],stamina=behavior['stamina'],dummy=5,radius=attack['hit0_Radius'],
                         start=events[0].start,end=events[0].end,knockback=attack['knockbackDist'],
                         damage_level=attack['dmgLevel'],guard_attack_correction=attack['guardAtkRateCorrection'],
                         weapons=per_weapon))
    return rows


def extract(game):
    from .melee_equipment import PlayerTae
    from .weapon_class_source import ENABLED_GROUPS, RANGED_GROUPS
    src=Sources.open(game);native=native_damage(src.path('DarkSoulsRemastered.exe'))
    esd=ChrESD.from_path(src.path('chr/c0000.esd.dcx'));tables,_=scan_gameparam(game)
    src.path('param/GameParam/GameParam.parambnd.dcx');src.path('paramdef/paramdef.paramdefbnd.dcx')
    b=Binder.from_path(src.path('chr/c0000.anibnd.dcx'))
    # Header rows: the enabled classes only (Task 11 enables more); the pre-stage-1 rows first.
    kicks=kick_rows(tables,PlayerTae(b),tuple(g for g in ENABLED_GROUPS if g not in RANGED_GROUPS))
    states={}
    for ident in (52,53,112,113,107,109,110,114,115,116,185,188,199,203):
        st=esd.state_machines[1][ident];commands=[]
        for c in st.enter_commands+st.exit_commands:
            c.args=[bytes(a) for a in c.args];commands.append(c.to_esp(ESDType.CHR).strip())
        states[ident]=commands
    for state,clip in ((52,3100),(53,3600),(112,4100),(113,4600)):
        if not any(f'anim_id={clip},' in c for c in states[state]):raise ValueError('context ESD action changed')
    weapons=[]
    for ident in (202000,201000,203000,103000,400000):
        w=tables['EquipParamWeapon'].rows[ident]
        if (w['wepmotionCategory'],w['wepmotionOneHandId'],w['wepmotionBothHandId'],w['bothHandEquipable'])!=(w['wepmotionCategory'],0,10,1):raise ValueError('Knight hand families changed')
        weapons.append(dict(id=ident,one_hand_base=0,two_hand_base=10,motion=w['wepmotionCategory'],special=w['spAtkcategory']))
    return dict(kicks=kicks,states=states,weapons=weapons,requirement_curve=native['requirement_curve'],sources=src.manifest())

def header(d):
    q=d['requirement_curve'];f=lambda a:f'{float(a):.9f}f'
    lines=['// Generated by dsconv.gameplay.player_moveset from local original DSR data.','#pragma once','#include <cstdint>','namespace ds::gameplay::moveset_source {',f'constexpr float kTwoHandStrength={f(q["two_hand_strength"])},kRequirementLimit={f(q["max_deficit_percent"])},kRequirementTarget={f(q["target_percent"])};','struct Kick {uint32_t clip,behavior,attack,dummy;float radius,start,end,knockback;uint8_t damage_level;};','constexpr Kick kKicks[]={']
    for k in d['kicks']:lines.append(' {%d,%d,%d,%d,%s,%s,%s,%s,%d},'%(k['clip'],k['behavior'],k['attack'],k['dummy'],f(k['radius']),f(k['start']),f(k['end']),f(k['knockback']),k['damage_level']))
    lines+=['};','inline const Kick* kick(uint32_t clip){for(const auto& k:kKicks)if(k.clip==clip)return &k;return nullptr;}','}']
    return '\n'.join(lines)+'\n'

def main():
    p=argparse.ArgumentParser();p.add_argument('--game-dir',type=Path,required=True);p.add_argument('--out',type=Path,required=True);p.add_argument('--header',type=Path,required=True);a=p.parse_args();d=extract(a.game_dir);a.out.write_text(json.dumps(d,indent=2,sort_keys=True)+'\n');a.header.write_text(header(d))
if __name__=='__main__':main()

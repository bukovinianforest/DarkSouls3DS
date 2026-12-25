"""Oscar's source c0000 equipment/motions; not a substitute NPC combat executor.

Reuses the existing player-part assembly and character format. Exporting this
resource does not enable entity6024 or assign guessed humanoid combat stats.
"""
import ast
import json
import struct
from pathlib import Path
from .sources import Sources, binder_entry_name
from ..gameparam import scan_gameparam
from .. import character as C, player as P

# Reviewed c0000 machine1 ordinary straight-sword states. Category resolution
# and NPC_ATK admission remain distinct runtime work; do not flatten all normal
# requests into a3000, particularly after a roll or a weapon-mode switch.
ATTACK_STATES = {46: (1,3000), 47: (1,3000), 48: (1,3001), 49: (1,3002),
                 89: (1,3300), 88: (1,3301), 107: (-1,4000), 108: (-1,4000),
                 109: (-1,4001), 110: (-1,4002), 114: (-1,4301), 115: (-1,4300)}
NORMAL_TRANSITIONS = ((46,48),(48,49),(49,48),(89,48),(88,48),
                      (107,109),(109,110),(110,109),(114,109),(115,109))
MOTION_CLIPS = (3000,3001,3002,3300,3301,3600,
                4000,4001,4002,4300,4301,4600)
BASE_CLIPS = (0,1,100,110,140,141,142,200,201,202,203,500,700,701,702,703,
              710,711,712,713,720,721,722,723,730,731,732,733,2000,6065,
              30,40,86,91,695,5,104,150,151,152,9000,2100,9010) # source backstab, parry and riposte receiving
SOLAIRE_DEATH_CLIPS = (6000,6100,6001,6101,6010,6110,6011,6111,6030,6130,6031,6131,6020,6120,6021,6121,6055,6155)


def action_resources(src, tables, weapon_id=209008):
    from soulstruct.darksouls1r.ezstate.esd import ChrESD
    from soulstruct.base.ezstate.esd.esd_type import ESDType
    from soulstruct.containers import Binder
    esd = ChrESD.from_path(src.path('chr/c0000.esd.dcx'))
    from soulstruct.base.ezstate.esd.ezl_parser import decompile
    states = []
    for ident, expected in ATTACK_STATES.items():
        motions = []
        for cmd in esd.state_machines[1][ident].enter_commands:
            cmd.args = [bytes(a) for a in cmd.args]
            expr = ast.parse(cmd.to_esp(ESDType.CHR).strip()).body[0].value
            if not isinstance(expr,ast.Call) or not isinstance(expr.func,ast.Name):
                continue
            if expr.func.id != 'ChangeGeneralAnimCategorized':
                continue
            args = {k.arg: ast.literal_eval(k.value) for k in expr.keywords}
            motions.append(args)
        if len(motions)!=1 or (motions[0]['anim_category'],motions[0]['anim_id'])!=expected:
            raise ValueError(f'Oscar source ESD attack state {ident} changed')
        states.append(dict(machine=1,state=ident,**motions[0]))
    transitions=[]
    for origin,target in NORMAL_TRANSITIONS:
        pending=[(c,[]) for c in esd.state_machines[1][origin].conditions]
        matches=[]
        while pending:
            condition,parents=pending.pop()
            predicate=decompile(bytes(condition.test_ezl),ESDType.CHR)
            path=parents+[predicate]
            if condition.next_state_id==target and 'IsChainAtkRequest(0)' in predicate:
                matches.append(path)
            pending.extend((c,path) for c in condition.subconditions)
        if len(matches)!=1:
            raise ValueError(f'Oscar source normal-chain transition {origin}->{target} changed')
        transitions.append(dict(machine=1,origin=origin,target=target,predicates=matches[0]))
    switches=[]
    for ident,clip,commit in ((185,40,None),(188,86,1),(199,91,3),(203,30,None)):
        state=esd.state_machines[1][ident]
        commands=[]
        for cmd in state.enter_commands+state.exit_commands:
            cmd.args=[bytes(a) for a in cmd.args]
            commands.append(cmd.to_esp(ESDType.CHR).strip())
        if f'ChangeUpperBodyAnimCategorized(2, {clip}, 4, 0.05, 0, 1)' not in commands:
            raise ValueError(f'Oscar source equipment animation {ident} changed')
        actual=[c for c in commands if c.startswith('SwitchEquippedWeapon(')]
        if actual!=([f'SwitchEquippedWeapon({commit})'] if commit is not None else []):
            raise ValueError(f'Oscar source hand-mode commit {ident} changed')
        switches.append(dict(machine=1,state=ident,clip=clip,commit=commit,commands=commands))
    binder = Binder.from_path(src.path('chr/c0000.anibnd.dcx'))
    tae = next(e for e in binder.entries if binder_entry_name(e)=='a23.tae')
    events = C.parse_tae_ds1(tae.data)
    full, hkx = C.tae_full_imports_ds1(tae.data), C.tae_hkx_imports_ds1(tae.data)
    weapon = tables['EquipParamWeapon'].rows[weapon_id-weapon_id%100]
    if (weapon['wepmotionCategory'],weapon['spAtkcategory'])!=(23,0):
        raise ValueError('Oscar source Astora motion binding changed')
    clips = []
    for clip in MOTION_CLIPS:
        if clip not in events or clip in full or clip in hkx:
            raise ValueError(f'Oscar motion {clip} requires an unreviewed TAE import')
        clips.append(dict(id=230000+clip,tae_group=23,local_id=clip,
            attack_windows=[dict(start=e.start,end=e.end,params=e.params.hex())
                            for e in events[clip] if e.type==1],
            combo_windows=[dict(start=e.start,end=e.end,params=e.params.hex())
                           for e in events[clip] if e.type==23]))
    return dict(states=states,transitions=transitions,switches=switches,clips=clips,
                status='source motions exported; NPC_ATK request/mode/cancel executor not implied')


def combat_resources(tables, motions, weapon_id=209008):
    """Oscar's selected RH sword motions use PC behavior and weapon dummy refs.

    Export raw source geometry/bindings only. ATK1's additive physical field is
    not total weapon damage; reinforcement, scaling and defenses are evaluated
    by gameplay. This resource must not enable an unfinished humanoid executor.
    """
    weapon = tables['EquipParamWeapon'].rows[weapon_id-weapon_id%100]
    variation = int(weapon['behaviorVariationId'])
    by_judge = {}
    for rid, row in tables['BehaviorParam_PC'].rows.items():
        if int(row['variationId']) != variation:
            continue
        judge = int(row['behaviorJudgeId'])
        if judge in by_judge:
            raise ValueError(f'Oscar duplicate PC behavior judge {judge}')
        by_judge[judge] = (rid, row)
    behaviors, attacks, bindings = {}, {}, []
    for clip in motions['clips']:
        for event in clip['attack_windows']:
            params = bytes.fromhex(event['params'])
            if len(params) != 12:
                raise ValueError('Oscar source TAE1 layout changed')
            flags, unknown, judge = struct.unpack('<3i', params)
            if flags != 0 or unknown != 0 or judge not in by_judge:
                raise ValueError(f'Oscar unreviewed TAE1 binding: {params.hex()}')
            rid, row = by_judge[judge]
            aid = int(row['refId'])
            if row['refType'] != 0 or aid not in tables['AtkParam_Pc'].rows:
                raise ValueError(f'Oscar BehaviorParam_PC {rid} must name AtkParam_Pc')
            behaviors[rid] = row
            attacks[aid] = tables['AtkParam_Pc'].rows[aid]
            bindings.append(dict(clip=clip['id'], start=event['start'], end=event['end'],
                                 judge=judge, behavior=rid, attack=aid,
                                 stamina=row['stamina'], attack_row=dict(attacks[aid])))
    if not bindings:
        raise ValueError('Oscar has no reviewed source attack windows')
    dummy_part=f'WP_A_{int(weapon["equipModelId"]):04d}'
    combat = dict(behavior_variation=variation, behavior_rows=behaviors, atk_rows=attacks,
                  dummy_part=dummy_part, export_ragdoll=False)
    report = dict(behavior_table='BehaviorParam_PC', attack_table='AtkParam_Pc',
                  weapon=weapon_id, behavior_variation=variation, dummy_part=dummy_part,
                  bindings=bindings, status='raw attack geometry; total humanoid damage not implied')
    return combat, report


def convert_oscar(game_dir: Path, out_dir: Path, cache: Path, tex3ds: Path, *, anim_ids=None, entity=6024):
    from .. import textures as T
    from ..profiles import PROFILES
    from ..validate import validate_character_bytes
    from .npc_data import character_placements
    from soulstruct.darksouls1r.maps import MSB
    src=Sources.open(game_dir);tables,_=scan_gameparam(src.root)
    for rel in ('param/GameParam/GameParam.parambnd.dcx','paramdef/paramdef.paramdefbnd.dcx'):
        src.path(rel)
    bindings={6024:('m18_01_00_00',6021,'c0000_0003'),
              6270:('m10_02_00_00',6270,'c0000_0018'),
              6001:('m10_01_00_00',6000,'c0000_0002')}
    if entity not in bindings:raise ValueError('unreviewed source humanoid actor')
    map_name,init_id,part=bindings[entity]
    msb=MSB.from_path(src.path(f'map/MapStudio/{map_name}.msb'))
    actor=next(p for p in character_placements(msb) if p['entity']==entity)
    if (actor['msb_part'],actor['model'],actor['chara_init'])!=(part,'c0000',init_id):
        raise ValueError('Oscar source placement changed')
    if entity==6001:
        # Preserve the MSB's float placement, rather than the general audit's
        # rounded JSON coordinates. This is a separate NPC, never the avatar.
        from ..coords import game_point_to_runtime,game_yaw_to_runtime
        source=next(p for p in msb.characters if p.entity_id==entity)
        actor['position_runtime']=list(game_point_to_runtime(tuple(source.translate)))
        actor['yaw_runtime_rad']=game_yaw_to_runtime(source.rotate.y)
    weapon_id=int(tables['CharaInitParam'].rows[init_id]['equip_Wep_Right'])
    motions=action_resources(src,tables,weapon_id)
    combat, combat_report=combat_resources(tables,motions,weapon_id)
    from .humanoid_equipment import extract as equipment_profile, header as equipment_header
    equipment=equipment_profile(src,tables,combat_report['bindings'],init_id=init_id)
    armor_ids,weapons=P.resolve_equipment(tables,('class',init_id))
    # A reinforcement suffix changes parameters, not the source mesh. Keep the
    # original +6 equipment IDs in the report; resolve only their part resources.
    base_armor=tuple(a if a in tables['EquipParamProtector'].rows else a-a%100 for a in armor_ids)
    names,hidden,armor=P.armor_parts(tables['EquipParamProtector'].rows,base_armor,src.root/'parts')
    held,weapon_report=P.weapon_parts(tables['EquipParamWeapon'].rows,weapons,src.root/'parts')
    binders=P.load_player_binders(src.root/'chr',src.root/'parts',names,held)
    # c0000's explicit TAE imports retain the requested animation identity.
    # Only this assembly loads the additional a1x archive; existing Knight
    # resources and their converter selection remain unchanged.
    from soulstruct.containers import Binder
    extra=src.path('chr/c0000_a1x.anibnd.dcx')
    binders.anibnd.entries+=Binder.from_path(extra).entries
    tae={int(binder_entry_name(e)[1:3]):e for e in binders.anibnd.entries
         if binder_entry_name(e).startswith('a') and binder_entry_name(e).endswith('.tae')}
    binders.animation_sources={};binders.event_sources={}
    base_clips=BASE_CLIPS+(SOLAIRE_DEATH_CLIPS if entity==6001 else ())
    for ident in base_clips:
        current=ident;seen=set()
        while True:
            if current in seen:raise ValueError('Oscar cyclic source TAE import')
            seen.add(current);entry=tae[current//10000]
            full=C.tae_full_imports_ds1(entry.data).get(current%10000)
            hkx=C.tae_hkx_imports_ds1(entry.data).get(current%10000)
            if full is not None:
                current=full;binders.event_sources[ident]=current;continue
            binders.animation_sources[ident]=hkx if hkx is not None else current
            break
    binders.game_root=src.root
    binders.part_local_rotations={q['part']:((1,0,0),(0,-1,0),(0,0,-1)) for q in weapon_report
        if q['bone']=='L_Weapon' and tables['EquipParamWeapon'].rows[q['weapon']-q['weapon']%100]['weaponCategory']==12}
    if entity==6001:
        binders.part_local_rotations=P.held_part_rotations(held,weapon_report,tables['EquipParamWeapon'].rows)
    clips=tuple(anim_ids) if anim_ids is not None else base_clips+tuple(r['id'] for r in motions['clips'])+((7845,) if entity==6001 else ())
    available={C._anim_id(binder_entry_name(e)) for e in binders.anibnd.entries if binder_entry_name(e).endswith('.hkx')}
    missing=[c for c in clips if binders.animation_sources.get(c,c) not in available]
    if missing:raise ValueError(f'Oscar required HKX missing: {missing}')
    # Record all binders actually loaded by the reused assembler, including
    # common body/FaceGen textures. No previous map or player assets are rebuilt.
    src.path('chr/c0000.chrbnd.dcx')
    for rel in P.PLAYER_ANIBNDS:
        if (src.root/'chr'/rel).is_file():src.path('chr/'+rel)
    for name in (*P.BASE_PARTS,*names,*(p[0] for p in held)):
        src.path(f'parts/{name}.partsbnd.dcx')
    for rel in ('parts/Common_Body.tpf.dcx','parts/Common_Body.tpf','facegen/FaceGen.fgbnd'):
        if (src.root/rel).is_file():src.path(rel)
    from ..material_source import material_paths
    for material in material_paths(src.root):
        src.path(str(material.relative_to(src.root)))
    alias=f'n{entity}'
    groups=(0xffffffff,)*4
    if entity==6001:
        # c0000_0002 has no own draw bits: visibility is inherited from
        # h1114B1, exactly as the source MSB draw-parent binding specifies.
        groups=tuple(sum(1<<(b%32) for b in source.draw_parent.draw_groups.enabled_bits if b//32==i) for i in range(4))
        actor['draw_groups']=list(groups)
    instance=(actor['msb_part'],actor['position_runtime'],actor['yaw_runtime_rad'],groups,entity,0xffffffff)
    target=out_dir/alias;target.mkdir(parents=True,exist_ok=True)
    converter=T.Tex3dsConverter(tex3ds,cache/'textures',4)
    result=C.convert_character(None,alias,[instance],target,converter,PROFILES['low'],clips,
                               binders=binders,hidden_parts=hidden,min_texture_px=64,combat=combat)
    valid=validate_character_bytes((target/(alias+'.dsa')).read_bytes(),target)
    if valid['errors']:raise ValueError(valid)
    report=dict(placement=actor,resource_alias=alias,source_model='c0000',
                source_equipment=dict(zip(P.ARMOR_SLOTS,armor_ids)),armor_meshes=armor,weapons=weapon_report,
                motions=motions,combat=combat_report,equipment=equipment,stats=result.stats,validation=valid,sources=src.manifest(),
                unsupported=['native FaceGen/body proportion morphs','unreviewed post-evasion ESD attack context','NPC_ATK PushR source dispatch'],
                runtime_admission='compiled actor/GOAL/equipment adapter and progression own activation; resource export does not enable an actor')
    stem={6024:'oscar',6270:'crestfallen',6001:'solaire'}[entity]
    (out_dir/(stem+'-resources.json')).write_text(json.dumps(report,indent=2,default=str)+'\n')
    (out_dir/('humanoid_source_tables.h' if entity==6024 else stem+'_source_tables.h')).write_text(equipment_header(equipment,entity=entity))
    return report


def main():
    import argparse
    p=argparse.ArgumentParser()
    for name in ('game-dir','out','cache','tex3ds'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();convert_oscar(a.game_dir,a.out,a.cache,a.tex3ds)

if __name__=='__main__':main()

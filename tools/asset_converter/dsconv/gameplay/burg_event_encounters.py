"""Reviewed source contracts for the eight conditional upper-Burg actors.

This inventory does not enable placements. Standby cancellation, object combat,
trajectory/contact, rest persistence and resource admission must be bound by the
runtime before these actors can leave burg_population.UNSUPPORTED.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import math
import struct
from pathlib import Path

from . import burg_encounters as B, event_data as E, native_damage
from .sources import Sources, binder_entry_name
from ..character import _anim_id, _root_motion, parse_tae_ds1
from ..gameparam import scan_gameparam

PARTS = {
    'c2500_0001': 1010250, 'c2500_0008': 1010251,
    'c2500_0025': 1010260, 'c2500_0026': 1010261,
    'c2500_0027': 1010262, 'c2500_0021': 1010263,
    'c2540_0007': 1010102, 'c2550_0020': 1010103,
}
PROGRAM_SHA256 = {
    11015250: '3d10925fbaabfc4cb827b4a045079650a42d09009609e2e4106d20c736278350',
    11015110: '81fcb43b052dc4d02aeb13aa37a5778029a50299a1599f4a460de602c4853e90',
    11010120: '6ade80a52b769c03a2ccd699435d8e6854ef6e76eb5dbe491cf336854d7f4be5',
}
ENEMY_ESD_SHA256 = '7efdd88a657cd2d759ac3e1deed79fe48dc176df4651523d0834711f09ea7b8a'
RESET_WITNESSES = (
    ('active_group_tables', 0x4f2452, 0x4f2684, 'e0097722a86c2f0f1b699db4e3eded2266d2e5c067005945f4bf1db3b063f98c'),
    ('flag_block', 0x4f28d0, 0x4f2a8a, '274611422fef41804a9bcba354f645a2cd59a4458b8faf26392a7dab3fe8c18b'),
    ('clear_rest', 0x4f1270, 0x4f131a, '1962d03d539dd027208e40748f018cb6917d08b893cc397836364a5e70a4274f'),
    ('clear_map', 0x4f1170, 0x4f123a, '7b5aefce86a72f05d6ab20c6e9d8e67b4d3fea4531458f14a5a5a1414f857bc7'),
    ('rest_request', 0x371040, 0x371054, 'aa222038b9215c816ee27225a694f238e411ce7fe3d30a994501790d1602fff7'),
    ('bonfire_request', 0x4ccba2, 0x4ccbde, '648f14c1a5ad2da9f9ae72225f984cb44c32f0f7384757aae1d01c5ce13f5236'),
    ('move_map_reset', 0x3cf070, 0x3cf0b4, '0b1a74258dc90f0e8c7199ee9897edf75c38af29e2e982a5c82752c50e1a37ed'),
    ('rest_dispatch', 0x7c7ec0, 0x7c7f4f, '7a0cc457fba600bd5902183aa3edfb91cbef0b0cb7cc4f36f1e8676c558806ff'),
    ('restart_events', 0x7c7220, 0x7c7250, '6c703f05be3c328bd8234dd64da9e6dd5a89d8aefb3665b4b001ef7159da421f'),
)
STANDBY_WITNESSES = (
    ('msb_initialize', 0x3847a0, 0x384830, 'acf0854db2452e719369e8367668e5d835bd2d4da54de3215b3e0f8d99d1800d'),
    ('settings_allocate', 0x384940, 0x3849bd, '994d3716fe71be62f1e366d6086f3371fe81cb6209521e67a4df2c19cce52432'),
    ('settings_replace', 0x384840, 0x3848b1, 'f70e54080f89a19e3f36d82215fa12f38ba95c72f0f5e78772c662e55499b66a'),
    ('damage_query', 0x384a20, 0x384a30, 'c279d6bb697952055b8d7b5b61968c33e473f9a5cdddabded9ea3141d2e0e3a5'),
    ('cancel_query', 0x384a40, 0x384a50, '3fa049cba2909d370db5e06c5d220e77ee82bb6ccc7c1a1a0a67bcd092f26fd8'),
    ('death_query', 0x384a60, 0x384a70, '9891cb650402cdb280112ea7c89a5d82300b0c89cd1887d212460c543769dcab'),
    ('consume_change', 0x384a80, 0x384ab1, 'ff7a4ea4f35fa899e6c9f90fe449ba171e6c2fb85a1964fe01ff60c1f96994b4'),
    ('command121', 0x390aae, 0x390ac1, '0f3dbc090d676ef31c844a6e760c39a9512d3252be12ce6afb671706ff1b18bd'),
)


def _code_witnesses(raw, bindings, kind):
    witnesses = []
    for name, start, end, expected in bindings:
        digest = hashlib.sha256(raw(start, end - start)).hexdigest()
        if digest != expected:
            raise ValueError(f'unreviewed Burg {kind} witness: {name}')
        witnesses.append(dict(name=name, rva=start, end_rva=end, sha256=digest))
    return witnesses


def native_reset_source(path):
    """Pin the reviewed reset paths; export no general EMEVD interpreter."""
    _, _, raw = native_damage.read_supported(path)
    witnesses = _code_witnesses(raw, RESET_WITNESSES, 'event reset')
    return dict(executable_sha256=native_damage.SUPPORTED_SHA256, witnesses=witnesses,
                group=1, map_row_bytes=0xa8, section_descriptor_bytes=16,
                bits_per_section=1000, section_storage_bytes=128,
                rest_clears_sections=[5, 6], map_reset_clears_sections=[5, 6],
                group_table_owner_offset=0x40,
                group0=dict(owner_offset=0x28,rest_clears_sections=[5],map_reset_clears_sections=[4,5]),
                scope='Reviewed group0/1 tables; not other groups or original save serialization',
                rest_owner='FrpgEventConditionBonfire -> rest request -> event restart',
                map_owner='MoveMapStep -> map reset')


def native_standby_source(path):
    """Distinguish MSB damage fallback, cancellation and change acknowledgment."""
    _, _, raw = native_damage.read_supported(path)
    witnesses = _code_witnesses(raw, STANDBY_WITNESSES, 'standby')
    # Native command121 clears the standby change-request bit. Its installed
    # decompiler name (SetIsMagicInUse) is misleading and is not a magic policy.
    index = raw(0x391648 + 121, 1)[0]
    target = struct.unpack('<I', raw(0x391560 + index * 4, 4))[0]
    if target != 0x390aae:
        raise ValueError('unreviewed standby acknowledgment dispatch')
    query_targets = {query: struct.unpack('<I', raw(0x38de80 + (query - 201) * 4, 4))[0]
                     for query in (250, 251, 252, 255, 286)}
    if query_targets != {250: 0x38ce09, 251: 0x38ce23, 252: 0x38ce3a,
                         255: 0x38ce4b, 286: 0x38ce5c}:
        raise ValueError('unreviewed standby query dispatch')
    return dict(executable_sha256=native_damage.SUPPORTED_SHA256, witnesses=witnesses,
                MSB_type_data_offsets=dict(default_animation=0x38, damage_animation=0x3c),
                settings_offsets=dict(standby=0, damage=4, cancel=8, death=12, transition=16, changed=20),
                initial_animation_fields=-1, acknowledgment_command=dict(bank=1, command=121, value=0),
                query_targets=query_targets,
                scope='Settings/query and request ownership; not a full ESD or physics implementation')


def completion_policy(event):
    """Only the eight reviewed event slots are eligible for this contract."""
    if event not in (11010120, 11015110) and event not in range(11015250, 11015256):
        raise ValueError(f'unreviewed Burg completion flag {event}')
    section = event // 1000 % 10
    return dict(flag=event, section=section, reset_on_rest=section in (5, 6),
                reset_on_map_reload=section in (5, 6),
                persist_completion=section == 0,
                # Event restart and completion-flag reset are separate operations.
                restart_program_on_rest=True)


def program(script, event_id):
    event = script.event(event_id)
    calls = [{k: v for k, v in c.to_dict().items() if k != 'line'} for c in event.calls]
    instances = [dict(slot=i.slot, args=i.args, caller=i.caller, guards=i.guards)
                 for i in script.instances_of(event_id)]
    return dict(rest=event.rest, parameters=event.params, calls=calls, instances=instances)


def require_program(event_id, value):
    """Refuse changed branch/order/slot bindings, not just changed action IDs."""
    digest = hashlib.sha256(json.dumps(value, sort_keys=True, separators=(',', ':')).encode()).hexdigest()
    if digest != PROGRAM_SHA256[event_id]:
        raise ValueError(f'unreviewed Burg event {event_id}: {digest}')


def barrel_vfx(instructions):
    # DS1 instruction 2006[04] is object, dummypoly, SFX. The installed
    # Soulstruct stub calls its last two arguments vfx_id/dummy_id in reverse.
    # Read the binary argument order; never repair it by swapping arbitrary EVS.
    rows = [i.args_list for i in instructions if (i.category, i.index) == (2006, 4)]
    if rows != [[1011102, 1, 100100]]:
        raise ValueError('unreviewed rolling object VFX/dummy binding')
    return dict(object=rows[0][0], dummy=rows[0][1], effect=rows[0][2])


def clip_source(src, model, clip_ids):
    from soulstruct.containers import Binder
    from soulstruct.havok.fromsoft.darksouls1r import AnimationHKX
    binder = Binder.from_path(src.path(f'chr/{model}.anibnd.dcx'))
    tae = parse_tae_ds1(next(e.data for e in binder.entries if binder_entry_name(e).endswith('.tae')))
    result = []
    for clip in clip_ids:
        matches = [e for e in binder.entries if binder_entry_name(e).endswith('.hkx')
                   and _anim_id(binder_entry_name(e)) == clip]
        if len(matches) != 1 or clip not in tae:
            raise ValueError(f'{model}/{clip}: missing/ambiguous source animation')
        ac = matches[0].to_binary_file(AnimationHKX).animation_container
        motion = _root_motion(ac)
        result.append(dict(model=model, clip=clip, duration=float(ac.hkx_animation.duration),
                           root_space='runtime model space relative to first source sample',
                           root=None if motion is None else motion.tolist(),
                           action_flags=[dict(flag=struct.unpack_from('<i', e.params)[0],
                                              start=e.start, end=e.end)
                                         for e in tae[clip] if e.type == 0 and len(e.params) >= 4],
                           effects=[dict(effect=struct.unpack_from('<i', e.params)[0], start=e.start, end=e.end)
                                    for e in tae[clip] if e.type == 66 and len(e.params) >= 4]))
    return result


def extract(game: Path, out: Path):
    from soulstruct.darksouls1r.events import EMEVD
    from soulstruct.darksouls1r.maps import MSB
    src = Sources.open(game)
    event_path = src.path(f'event/{B.MAP}.emevd.dcx')
    script = E.load_script(src, f'event/{B.MAP}.emevd.dcx', B.MAP)
    programs = {i: program(script, i) for i in PROGRAM_SHA256}
    for i, value in programs.items():
        require_program(i, value)
    raw = EMEVD.from_path(event_path)
    vfx = barrel_vfx(raw.events[11010120].instructions)
    msb = MSB.from_path(src.path(f'map/MapStudio/{B.MAP}.msb'))
    tables, _ = scan_gameparam(game)
    for name in ('param/GameParam/GameParam.parambnd.dcx', 'paramdef/paramdef.paramdefbnd.dcx',
                 'chr/enemyCommon.esd.dcx'):
        src.path(name)
    reset = native_reset_source(src.path('DarkSoulsRemastered.exe'))
    standby = native_standby_source(src.path('DarkSoulsRemastered.exe'))
    if src.used['chr/enemyCommon.esd.dcx'] != ENEMY_ESD_SHA256:
        raise ValueError('unreviewed enemy standby ESD')
    actors = B.extract(game, out / 'npc', parts=tuple(PARTS), treasure_parts=(),
                       source_goals={'c2500': (250000,), 'c2540': (254001,), 'c2550': (255001,)})
    # B is also used for ordinary population. This explicitly requested subset
    # must not inherit its generic ordinary-placement provenance label.
    for actor in actors['actors']:
        actor['spawn_policy'] = 'conditional Burg event; runtime admission pending'
    (out / 'npc' / 'burg-encounters.json').write_text(json.dumps(actors, indent=2) + '\n')
    placements = []
    for part, entity in PARTS.items():
        p = next(p for p in msb.characters if p.name == part)
        expected_default = 9013 if part.startswith('c2500') else -1
        if p.entity_id != entity or p.default_animation != expected_default or p.damage_animation != -1:
            raise ValueError(f'{part}: unreviewed source placement')
        placements.append(dict(part=part, entity=entity, model=p.model.name,
                               position=[float(p.translate.x), float(p.translate.y), -float(p.translate.z)],
                               rotation_degrees=list(p.rotate), scale=list(p.scale),
                               yaw=-math.radians(p.rotate.y), default_animation=p.default_animation,
                               damage_animation=p.damage_animation))
    hanging = []
    for instance in script.instances_of(11015250):
        calls = script.resolved(instance)
        distance = next(c.args for c in calls if c.name == 'EntityWithinDistance')
        character = next(c.args['character'] for c in calls if c.name == 'DisableCharacterCollision')
        hanging.append(dict(slot=instance.slot, event=11015250 + instance.slot, entity=character,
                            target=distance['other_entity'], radius=distance['radius'],
                            delay=next(c.args['seconds'] for c in calls if c.name == 'Wait'),
                            standby=9013, cancel=9060))
    clips = [row for model, ids in (('c2500', (9013, 9060)), ('c2540', (3000,)), ('c2550', (3006,)))
             for row in clip_source(src, model, ids)]
    objects = []
    for entity in (1011103, 1011102):
        p = next(p for p in msb.objects if p.entity_id == entity)
        src.path(f'obj/{p.model.name}.objbnd.dcx')
        row = tables['ObjectParam'].rows[int(p.model.name[1:])]
        objects.append(dict(part=p.name, model=p.model.name, entity=entity,
                            position=[float(p.translate.x), float(p.translate.y), -float(p.translate.z)],
                            rotation_degrees=list(p.rotate), scale=list(p.scale),
                            yaw=-math.radians(p.rotate.y),
                            param={k: row[k] for k in ('hp', 'defense', 'isChrHit', 'isCamHit', 'isDamageNoHit',
                                                      'isBreakByPlayerCollide', 'isAnimBreak', 'isMoveObj')}))
    hazard = next(c.args.copy() for c in script.event(11010120).calls if c.name == 'CreateHazard')
    behavior = tables['BehaviorParam'].rows[hazard['behavior_param_id']]
    if behavior['refType'] != 0 or behavior['refId'] != 5020:
        raise ValueError('unreviewed rolling hazard attack binding')
    attack = tables['AtkParam_Npc'].rows[behavior['refId']]
    hazard['attack'] = {k: attack[k] for k in ('atkPhys', 'atkMag', 'atkFire', 'atkThun', 'atkStam',
                                              'atkSuperArmor', 'atkObj', 'dmgLevel', 'disableGuard',
                                              'isDisableNoDamage', 'atkAttribute', 'knockbackDist')}
    completions = [completion_policy(i) for i in (11010120, 11015110, *range(11015250, 11015256))]
    data = dict(schema=3, map=B.MAP, runtime_enabled=False, programs=programs, hanging=hanging,
                placements=placements, clips=clips, objects=objects, hazard=hazard, vfx=vfx,
                native_reset=reset, native_standby=standby, completions=completions,
                sources=src.manifest(), npc_sources=actors['sources'])
    out.mkdir(parents=True, exist_ok=True)
    (out / 'source.json').write_text(json.dumps(data, indent=2) + '\n')
    return data


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('game', type=Path)
    parser.add_argument('out', type=Path)
    args = parser.parse_args()
    data = extract(args.game, args.out)
    print(f"Reviewed {len(data['placements'])} placements, {len(data['programs'])} programs; runtime admission pending")

"""Source-local Parish Fang Boar and greatsword Black Knight combat resources."""
import argparse
import json
import re
import struct
from pathlib import Path
from tempfile import TemporaryDirectory

import numpy as np

from soulstruct.flver import FLVER
from soulstruct.darksouls1r.maps import MSB

from .. import character as C, coords, formats as F, textures
from ..gameparam import scan_gameparam
from ..profiles import PROFILES
from ..validate import validate_character_bytes
from . import burg_encounters as B, event_data, item_data
from .asylum_return import starting_profile, _rate
from .critical_resources import bind_alignment_dummy
from .sources import Sources

# c2560_0004..0008: the remaining ordinary Balder Knights (MSB entity -1, no source event). 0006..0008 stand
# on the church entrance floor, 0004/0005 on the upper church floors. 0000 (entity 1010900) belongs to the
# Black Phantom tendency event and stays out.
BALDERS = ('c2560_0001', 'c2560_0003', 'c2560_0004', 'c2560_0005', 'c2560_0006', 'c2560_0007', 'c2560_0008')
PARTS = ('c3460_0000', 'c2793_0000', *BALDERS, 'c2570_0000')
GOALS = {'c3460': (346000,), 'c2793': (279001,), 'c2560': (256000, 256002), 'c2570': (257001,)}
FAMILY = {'c3460': (3000, 3009), 'c2793': (3000, 3014)}
# Reviewed source attack clips per placement: TAE attack windows in the NpcParam animIdOffset family.
# Balder NpcParam 256002 (rapier) has animIdOffset 20000, 256000 (longsword) offset 0.
BALDER_ATTACKS = {256002: set(range(23000, 23006)), 256000: set(range(3000, 3007))}
BALDER_NPC = {'c2560_0001': 256002, 'c2560_0003': 256000, 'c2560_0004': 256002, 'c2560_0005': 256002,
              'c2560_0006': 256000, 'c2560_0007': 256000, 'c2560_0008': 256002}
ATTACKS = {'c3460_0000': set(range(3000, 3010)) - {3003}, 'c2793_0000': set(range(3000, 3015)),
           **{part: BALDER_ATTACKS[npc] for part, npc in BALDER_NPC.items()},
           'c2570_0000': set(range(13000, 13006))}
# Source event 11010860 slots: the defeated tower knight (event lot) and Berenike Knight
# (NpcParam lot) never return.
DEATH_SLOTS = {'c2793_0000': (2, {'character': 1010351, 'left': 1, 'item_lot': 27900100}),
               'c2570_0000': (3, {'character': 1010320, 'left': 0, 'item_lot': 0})}
# Standalone binders whose NpcParam offset selects a motion family inside the same archive.
OFFSET_MODELS = ('c2560', 'c2570')
LOCOMOTION = (0, 200, 201, 202, 203, 2000, 2004, 2200, 2250, 701, 702, 703)


def extract(game, out):
    with TemporaryDirectory(dir=out) as scratch:
        d = B.extract(game, Path(scratch), parts=PARTS, treasure_parts=(), source_goals=GOALS, local_attack_ranges=FAMILY)
    tables, _ = scan_gameparam(game)
    src = Sources.open(game)
    msb = MSB.from_path(src.path(f'map/MapStudio/{B.MAP}.msb'))
    events = event_data.load_script(src, f'event/{B.MAP}.emevd.dcx', B.MAP)
    slots = {}
    for part, (slot, args) in DEATH_SLOTS.items():
        if events.instance(11010860, slot).args != args:
            raise ValueError(f'{part}: unexpected source death slot')
        slots[part] = args
    source_actors = []
    attacks = {a['id']: a for a in d['attacks']}
    # AtkParam id -> the NpcParam whose spEffect rates were applied to it. Placements that share an
    # NpcParam row share its rated attacks; a second, different owner would need its own rows.
    enabled_attacks = {}
    for actor in d['actors']:
        model = actor['model']
        p = next(p for p in msb.characters if p.name == actor['msb_part'])
        actor.update(position_runtime=list(coords.game_point_to_runtime(p.translate)),
                     yaw_runtime_rad=coords.game_yaw_to_runtime(p.rotate.y))
        npc = tables['NpcParam'].rows[actor['npc_param']]
        effects = [tables['SpEffectParam'].rows[npc[f'spEffectID{i}']]
                   for i in range(8) if npc[f'spEffectID{i}'] > 0]
        actor = starting_profile(actor, effects)
        boar = model == 'c3460'
        part = actor['msb_part']
        lot_id = slots.get(part, {}).get('item_lot') or npc['itemLotId_1']
        actor['lots'] = [item_data.read_lot(tables, i).to_dict() for i in item_data.lot_chain(tables, lot_id)]
        actor['spawn_policy'] = ('Permanent MSB placement with source event death' if boar or part in slots
                                 else 'MSB placement, no source death event (returns after a rest)')
        if part in BALDER_NPC and actor['npc_param'] != BALDER_NPC[part]:
            raise ValueError(f'{part}: unexpected Balder NpcParam')
        windows = d['models'][model]['windows']['attack_windows']
        ids = {w['ref_id'] for clip in actor['attacks'] for w in windows[clip] if w['ref_type'] == 0}
        shared = {i for i in ids if i in enabled_attacks}
        if (set(actor['attacks']) != ATTACKS[part] or
                any(enabled_attacks[i] != actor['npc_param'] for i in shared)):
            raise ValueError(f'{part}: unexpected attack family')
        if boar:
            # The long-range threat action precedes the charge. It has its own original
            # HKX/TAE and no attack or projectile window.
            actor['attacks'] = sorted([*actor['attacks'], 3003])
        for ident in ids - shared:
            enabled_attacks[ident] = actor['npc_param']
            row = attacks[ident]
            for field, rate in zip(('physical','magic','fire','lightning','stamina'),
                                   ('physicsAttackPowerRate','magicAttackPowerRate','fireAttackPowerRate',
                                    'thunderAttackPowerRate','staminaAttackRate')):
                for effect in effects:
                    row[field] = _rate(row[field], effect, rate)
        source_actors.append(actor)
    d.update(actors=source_actors, attacks=[a for i,a in attacks.items() if i in enabled_attacks])
    return d


def header(d):
    result = B.header(d, namespace='parish_special')
    result = re.sub(r'struct Firebomb[^\n]*\nconstexpr Firebomb[^\n]*\n', '', result)
    result = re.sub(r'struct Treasure[^\n]*\nconstexpr Treasure kTreasures\[\]=\{\n\};\n', '', result)
    result = result.replace('dsconv.gameplay.burg_encounters;', 'dsconv.gameplay.parish_special;')
    return re.sub(r'(?<!inline )constexpr ', 'inline constexpr ', result)


def convert(game, map_dir, cache, tex3ds, d):
    tables, _ = scan_gameparam(game)
    texture_converter = textures.Tex3dsConverter(tex3ds, cache/'textures', 4)
    report = {}
    for model in dict.fromkeys(a['model'] for a in d['actors']):
        actors = [a for a in d['actors'] if a['model'] == model]
        actor = actors[0]
        npc = tables['NpcParam'].rows[actor['npc_param']]
        # One DSA holds every placement of a model: one CMB1 body and one behaviour variation.
        for other in actors[1:]:
            row = tables['NpcParam'].rows[other['npc_param']]
            if any(row[k] != npc[k] for k in ('hp', 'teamType', 'weight', 'turnVellocity', 'hitRadius',
                                              'hitHeight', 'hitYOffset', 'behaviorVariationId')):
                raise ValueError(f'{model}: placements differ in source body or behaviour variation')
        available = set(d['models'][model]['windows']['clips'])
        attacks = {c for a in actors for c in a['attacks']}
        # The c3460/c2793 binders use local motion IDs. c2793's own 3000..3014
        # are the greatsword motions. Its NpcParam offset applies to c2790's shared archive.
        clips = ({0,200,201,202,203,500,701,702,703,2000,2004,2200,2100,2250,2500,2510,9910}
                 & available) | attacks
        if model in OFFSET_MODELS:
            from .npc_animation_dependencies import required_clips
            clips |= {a['offset'] + c for a in actors for c in LOCOMOTION if a['offset'] + c in available}
            clips |= set(required_clips(d, model)) & available
        windows = d['models'][model]['windows']['attack_windows']
        judges = {w['behavior_judge'] for clip in attacks for w in windows.get(clip, [])}
        behaviors = {i:r for i,r in tables['BehaviorParam'].rows.items()
                     if r['variationId'] == npc['behaviorVariationId'] and r['behaviorJudgeId'] in judges}
        combat = dict(npc_param_id=actor['npc_param'], npc_row=npc, behavior_rows=behaviors,
                      atk_rows=tables['AtkParam_Npc'].rows, export_ragdoll=False)
        fixed, aliases, tae = {}, {}, {}
        if model in OFFSET_MODELS:
            # A TAE entry without its own HKX imports another clip's motion and keeps its events
            # (c2570 13005 -> 3005): convert the motion source, then alias it.
            from soulstruct.containers import Binder
            from .sources import binder_entry_name
            anibnd = Binder.from_path(Sources.open(game).path(f'chr/{model}.anibnd.dcx'))
            raw = next(e.data for e in anibnd.entries if binder_entry_name(e).endswith('.tae'))
            hkx = {int(binder_entry_name(e)[1:3]) * 10000 + int(binder_entry_name(e)[4:8])
                   for e in anibnd.entries if re.fullmatch(r'a\d\d_\d{4}\.hkx', binder_entry_name(e))}
            imports = C.tae_hkx_imports_ds1(raw)
            aliases = {c: imports[c] for c in clips if c not in hkx and c in imports}
            if any(s not in hkx for s in aliases.values()):
                raise ValueError(f'{model}: alias without a source motion')
            tae = C.parse_tae_ds1(raw)
            # Hit dummies on the model-space "fixed dummy" root (attach bone -1), as c3430.
            _, _, entry, _ = C._load_binders(game/'chr', model)
            fixed = {x.reference_id: x.parent_bone_index for x in FLVER.from_bytes(entry.data).dummies
                     if x.attach_bone_index < 0}
            combat['fixed_dummy_bones'] = fixed
        dest = map_dir/'chars'/model
        instances = [(a['msb_part'], a['position_runtime'], a['yaw_runtime_rad'],
                      tuple(a['draw_groups']), a['source_entity'], a['display_mask']) for a in actors]
        motions = (clips - set(aliases)) | set(aliases.values())
        result = C.convert_character(game/'chr', model, instances, dest, texture_converter,
                                     PROFILES['low'], sorted(motions), combat=combat)
        path = dest/f'{model}.dsa'
        blob = path.read_bytes()
        if aliases:
            from ..animation_patch import append_hkx_alias
            for alias, source in sorted(aliases.items()):
                blob = append_hkx_alias(blob, alias, source, tae[alias])
            path.write_bytes(blob)
        clips = clips | motions
        if model == 'c3460':
            _, _, entry, _ = C._load_binders(game/'chr', model)
            flver = FLVER.from_bytes(entry.data)
            blob = bind_alignment_dummy(blob, flver, 230)
            dummy = next(x for x in flver.dummies if x.reference_id == 230)
            for direction, expected in ((dummy.forward, [0, 0, 1]), (dummy.upward, [0, 1, 0])):
                v = coords.game_point_to_runtime(direction)
                if not np.allclose(v / np.linalg.norm(v), expected, atol=1e-5):
                    raise ValueError('unreviewed defender alignment direction')

            path.write_bytes(blob)
        validation = validate_character_bytes(blob, dest)
        if validation['errors']:
            raise ValueError(validation['errors'])
        c = F.read_character(blob)
        bones = list(c.section('BONE', F.CHAR_BONE))
        for x in c.section('DMY1', F.CHAR_DUMMY):
            if x[0] in fixed and (bones[x[1]][0] != -1 or bones[x[1]][1] != -1):
                raise ValueError(f'{model}: fixed dummy parent is animated')
        anim = {row[0]:row for row in c.section('ANIM',F.CHAR_ANIM)}
        events = c.section('EVNT',F.TAE_EVENT)
        mapped = {row[0]:row for row in c.section('ATK1',F.CHAR_ATTACK)}
        if set(anim) != clips:
            raise ValueError(f'{model}: missing requested source motions')
        for clip in sorted(attacks):
            row = anim[clip]
            actual = [e for e in events[row[7]:row[7]+row[8]] if e[0]==1]
            source = windows.get(clip, [])
            if len(actual) != len(source):
                raise ValueError(f'{model}: missing TAE attack window in {clip}')
            for e, w in zip(actual, source):
                judge = struct.unpack_from('<i',e[5],8)[0]
                if (judge != w['behavior_judge'] or abs(e[1]-w['start_s'])>.00006 or
                        abs(e[2]-w['end_s'])>.00006 or mapped[judge][2]!=w['ref_id'] or not mapped[judge][4]):
                    raise ValueError(f'{model}: incomplete source contact in {clip}')
        if model == 'c2793':
            tex = c.section('TEXT', F.TEXTURE_ENTRY)
            materials = c.section('MATL', F.MATERIAL)
            batches = c.section('SBAT', F.SKIN_BATCH)
            sword = [i for i, m in enumerate(materials) if tex[m[0]][0].rstrip(b'\0') == b'c2793_wp_a_0221'
                    and m[9].rstrip(b'\0') == b'#01#' and m[7] == 2 and actor['display_mask'] & 2]
            if len(sword) != 1 or not any(b[0] == sword[0] and b[3] and b[5] for b in batches):
                raise ValueError('missing visible greatsword mesh on c2793')
        if model == 'c3460':
            row=anim[3003]
            threat_events=events[row[7]:row[7]+row[8]]
            if any(e[0] in (1,2) for e in threat_events) or sum(e[0]==96 for e in threat_events)!=2:
                raise ValueError('unreviewed boar threat animation')
        report[model] = dict(stats=result.stats, validation=validation, clips=sorted(clips),
                             contact_judges=sorted(judges), instances=[a['msb_part'] for a in actors],
                             positions=[a['position_runtime'] for a in actors])
    return report


def main():
    p = argparse.ArgumentParser()
    for arg in ('game','out','header','map-dir','cache','tex3ds'):
        p.add_argument('--'+arg, required=True, type=Path)
    a=p.parse_args()
    a.out.mkdir(parents=True,exist_ok=True)
    d=extract(a.game,a.out)
    a.header.write_text(header(d))
    r=convert(a.game,a.map_dir,a.cache,a.tex3ds,d)
    (a.out/'special-conversion.json').write_text(json.dumps(r,indent=2,default=str)+'\n')


if __name__=='__main__':
    main()

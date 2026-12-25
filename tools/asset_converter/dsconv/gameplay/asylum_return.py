"""Two source return-visit Black Knights; reuse existing character and encounter readers."""
from pathlib import Path
import argparse
import copy
import hashlib
import json
import math
import re
import shutil

from . import burg_encounters as B, event_data as E, item_data as I
from .sources import Sources
from .leveling import f32
from ..gameparam import scan_gameparam
from .. import formats as F
from ..validate import validate_character_bytes

MAP = 'm18_01_00_00'
PARTS = ('c2792_0000', 'c2792_0001')
ENTITIES = (1810200, 1810213)


def _rate(value, effect, field):
    rate = effect[field]
    if not math.isfinite(rate) or rate <= 0:
        raise ValueError(f'unsupported starting NPC rate {field}={rate}')
    return f32(value * rate)


def starting_profile(actor, effects):
    """Materialize static NG source rates into the existing float combat profile.

    This is not a dynamic SpEffect dispatcher or a claim about every native
    conditional/rounding path. Other encounter converters retain their contracts.
    """
    actor = copy.deepcopy(actor)
    actor['base_profile'] = {k: actor[k] for k in ('hp', 'stamina', 'defense')}
    channels = ('physicsDiffenceRate',) * 4 + ('magicDiffenceRate', 'fireDiffenceRate', 'thunderDiffenceRate')
    for effect in effects:
        actor['hp'] = _rate(actor['hp'], effect, 'maxHpRate')
        actor['stamina'] = _rate(actor['stamina'], effect, 'maxStaminaRate')
        actor['defense'] = [_rate(v, effect, k) for v, k in zip(actor['defense'], channels)]
    actor['hp'] = int(actor['hp'])  # Existing ordinary NPC initial-HP convention.
    return actor


def extract(game: Path, out: Path):
    d = B.extract(game, out, map_id=MAP, parts=PARTS, treasure_parts=(), source_goals={'c2792': (279000,)})
    src = Sources.open(game)
    tables, _ = scan_gameparam(game)
    src.path('paramdef/paramdef.paramdefbnd.dcx')
    src.path('param/GameParam/GameParam.parambnd.dcx')
    event = E.load_script(src, f'event/{MAP}.emevd.dcx', MAP)
    activation = event.event(11810350)
    if activation.rest != 'RestartOnRest':
        raise ValueError('return activation rest policy changed')
    for entity in ENTITIES:
        for name in ('DisableCharacter', 'EnableCharacter'):
            if not any(c.name == name and c.args.get('character') == entity for c in activation.calls):
                raise ValueError('return source activation binding changed')
    if not any(c.name == 'FlagEnabled' and c.args.get('flag') == 11810000 for c in activation.calls):
        raise ValueError('return departure flag changed')
    npc = tables['NpcParam'].rows[279070]
    burg = tables['NpcParam'].rows[279000]
    differences = {k for k in npc if npc[k] != burg[k]}
    if differences != {'getSoul', 'spEffectID4', 'GameClearSpEffectID'}:
        raise ValueError(f'Asylum/Burg model combat variant changed: {differences}')
    if npc['behaviorVariationId'] != 27900 or npc['getSoul'] != 1200:
        raise ValueError('return NPC behavior/reward changed')
    effect_ids = [npc[f'spEffectID{i}'] for i in range(8) if npc[f'spEffectID{i}'] > 0]
    if effect_ids != [5364, 7010, 71110]:
        raise ValueError('return static effect set changed')
    effects = [tables['SpEffectParam'].rows[i] for i in effect_ids]
    actors = []
    for slot, actor in enumerate(d['actors']):
        if (actor['entity'], actor['msb_part'], actor['npc_param'], actor['think_param'], actor['offset']) != (ENTITIES[slot], PARTS[slot], 279070, 279000, 0):
            raise ValueError('return source placement/variant changed')
        instance = event.instance(11810850, slot)
        if instance.args != {'character': actor['entity'], 'item_lot': 27907000}:
            raise ValueError('return death slot changed')
        calls = event.resolved(instance)
        if not any(c.name == 'AwardItemLot' and c.args == {'item_lot': 27907000, 'host_only': True} for c in calls):
            raise ValueError('return source immediate reward changed')
        actor = starting_profile(actor, effects)
        actor['no_respawn'] = True  # Event-slot persistence, independent of NpcParam naming.
        actor['defeat_flag'] = 11810850 + slot
        actor['lots'] = [I.read_lot(tables, lot).to_dict() for lot in (27907000, 27907001)]
        actor['spawn_policy'] = 'EMEVD11810350 return visit; persistent death11810850 slot' + str(slot)
        actors.append(actor)
    d['actors'] = actors
    d['attacks'] = [a for a in d['attacks'] if 279000 <= a['id'] <= 279099]
    for attack in d['attacks']:
        for field, rate in zip(('physical', 'magic', 'fire', 'lightning', 'stamina'),
                              ('physicsAttackPowerRate', 'magicAttackPowerRate', 'fireAttackPowerRate', 'thunderAttackPowerRate', 'staminaAttackRate')):
            for effect in effects:
                attack[field] = _rate(attack[field], effect, rate)
    d['source_effects'] = {str(i): dict(e) for i, e in zip(effect_ids, effects)}
    d['activation'] = None
    d['excluded'] = ['Stray Demon and other return actors have separate contracts; no generic MSB activation.']
    d['return_events'] = {str(i): dict(rest=event.event(i).rest, calls=[c.to_dict() for c in event.event(i).calls]) for i in (11810350, 11810850)}
    d['numeric_policy'] = 'Static NG rates in source slot order, float32 profile channels, integer initial HP; existing damage/guard owners. Complete dynamic/native conditional rounding is not claimed.'
    d['visit_policy'] = 'Port completed first journey11810000+successful Firelink11020001; no actors in pending first departure.'
    d['sources'] += src.manifest()
    (out / 'asylum-return.json').write_text(json.dumps(d, indent=2, default=lambda v: v.hex() if isinstance(v, bytes) else str(v)) + '\n')
    return d


def header(data):
    result = B.header(data, namespace='asylum_return_source')
    result = re.sub(r'struct Firebomb[^\n]*\nconstexpr Firebomb[^\n]*\n', '', result)
    result = re.sub(r'struct Treasure[^\n]*\nconstexpr Treasure kTreasures\[\]=\{\n\};\n', '', result)
    result = result.replace('// Generated by dsconv.gameplay.burg_encounters;', '// Generated by dsconv.gameplay.asylum_return;')
    entries = ',\n'.join('{%du,%du,{%s}}' % (a['entity'], a['defeat_flag'], ','.join(f'{float(v):.9f}f' for v in a['position_runtime'])) for a in data['actors'])
    result = result.replace('} // namespace ds::gameplay::asylum_return_source',
        'struct Death { uint32_t entity,flag; float home[3]; };\n'
        'constexpr Death kDeaths[]={\n' + entries + '\n};\n'
        '} // namespace ds::gameplay::asylum_return_source')
    return re.sub(r'(?<!inline )constexpr ', 'inline constexpr ', result)


def reuse_character(data, source: Path, destination: Path):
    """Keep every shared mesh/key/root/TAE byte; replace only map-local INST."""
    if source.resolve() == destination.resolve() or destination.exists():
        raise ValueError('character overlay must use a new destination')
    original = F.read_character(source.read_bytes())
    instances = original.section('INST', F.CHAR_INSTANCE)
    if len(instances) != 1 or instances[0][0].split(b'\0')[0] != b'c2792_0000' or instances[0][-2] != 1010350:
        raise ValueError('expected reviewed Burg c2792 source instance')
    writer = F.ContainerWriter(original.magic, original.version)
    payload = b''.join(F.CHAR_INSTANCE.pack(F.fixed_str(a['msb_part'], 32), *a['position_runtime'], a['yaw_runtime_rad'],
        *a['draw_groups'], a['entity'], a['display_mask'] | 0x80000000) for a in data['actors'])
    for tag in original.sections:
        writer.add_section(tag, payload, len(data['actors'])) if tag == 'INST' else writer.add_section(tag, *original.section(tag))
    destination.parent.mkdir(parents=True, exist_ok=True)
    for texture in source.parent.glob('*.t3x'):
        shutil.copy2(texture, destination.parent / texture.name)
    raw = writer.build()
    result = validate_character_bytes(raw, destination.parent)
    if result['errors']:
        raise ValueError(result)
    destination.write_bytes(raw)
    return dict(source=str(source), source_sha256=hashlib.sha256(source.read_bytes()).hexdigest(),
        destination=str(destination), sha256=hashlib.sha256(raw).hexdigest(), bytes=len(raw),
        changed_sections=['INST'], validation=result)


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--game-dir', type=Path, required=True)
    p.add_argument('--out', type=Path, required=True)
    p.add_argument('--header', type=Path, required=True)
    p.add_argument('--source-character', type=Path)
    p.add_argument('--character-output', type=Path)
    a = p.parse_args()
    d = extract(a.game_dir, a.out)
    a.header.write_text(header(d))
    if a.source_character:
        if not a.character_output:
            p.error('--source-character requires --character-output')
        result = reuse_character(d, a.source_character, a.character_output)
        (a.out / 'character-overlay.json').write_text(json.dumps(result, indent=2) + '\n')


if __name__ == '__main__':
    main()

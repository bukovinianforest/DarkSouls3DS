"""Bows, crossbows and their ammunition: src/gameplay/character/bow_source_tables.h from the game's own rows.

A stance is one way to fire a launcher (chr/c0000 ESD machine 1). A bow needs both hands: draw 5500 (state 65),
hold 5510 (66), release 4000 (67). A crossbow aims, shoots and reloads in one go: both hands 5500 / 4000 / 5520
(65, 67, 68), right hand 5502 / 3000 / 5522 (69-71), left hand 5501 / 5000 / 5521 (72-74); without bolts 5510,
5512 or 5511 (62-64). Below the required stats the shot is the clip 30 above (SetStatsNotMetAnimID).
A shot is a TAE2 event (dummy, 30, judge) of the firing clip; the ammunition's BehaviorParam_PC row
100000000 + variation * 1000 + judge names its Bullet. The launcher's own Bullet 200 only carries shooter effects.
"""
import argparse
import json
import struct
from pathlib import Path

from ..gameparam import scan_gameparam
from .melee_equipment import PlayerTae
from .sources import Sources
from .weapon_class_source import (BOW_GROUP, RANGED_GROUPS, WEAPONS, class_weapons, resolve_import,
                                  source_clip)

ARROWS = tuple(range(2000000, 2009000, 1000))
BOLTS = tuple(range(2100000, 2105000, 1000))
BOW_EMPTY = 7510                      # c0000: a bow without arrows
# stance -> (draw, hold, fire, reload, empty) logical clips and the judge of its shots
BOW_STANCES = {'both': (5500, 5510, 4000, None, None, 300)}
CROSSBOW_STANCES = {'both': (5500, None, 4000, 5520, 5510, 300), 'right': (5502, None, 3000, 5522, 5512, 300),
                    'left': (5501, None, 5000, 5521, 5511, 400)}
STANCES = ('both', 'right', 'left')
BULLET_MOTION = ('initVellocity', 'accelInRange', 'maxVellocity', 'gravityInRange', 'dist', 'accelOutRange',
                 'gravityOutRange', 'life', 'hitRadius')
CHANNELS = ('Phys', 'Mag', 'Fire', 'Thun')


def clean(row):
    return {k: v for k, v in row.items() if isinstance(v, (int, float, str))}


def muzzles(src):
    """TAE2 dummy -> hand bone of c0000's dummies that a shot can leave from."""
    from soulstruct.containers import Binder
    from soulstruct.flver import FLVER
    flver = FLVER.from_bytes(next(e.data for e in Binder.from_path(src.path('chr/c0000.chrbnd.dcx')).entries
                                  if e.name.lower().endswith('.flver')))
    found = {}
    for d in flver.dummies:
        if d.reference_id in (2, 45, 46, 55, 56):
            if d.reference_id in found:
                raise ValueError(f'c0000 dummy {d.reference_id} is not unique')
            found[d.reference_id] = flver.bones[d.attach_bone_index].name
    if found != {2: 'L_Weapon', 45: 'R_Weapon', 55: 'R_Weapon', 46: 'L_Weapon', 56: 'L_Weapon'}:
        raise ValueError(f'c0000 muzzle dummies changed: {found}')
    return found


def shots(tae, clip, judge):
    """[(time, dummy)] of a firing clip."""
    motion, events = tae.resolved(clip // 10000, clip % 10000)
    if motion != resolve_import(clip):
        raise ValueError(f'{clip}: TAE import chain differs from weapon_class_source')
    fired = []
    for e in events:
        if e.type != 2:
            continue
        dummy, word, shot_judge, last = struct.unpack('<4i', e.params)
        if (word, shot_judge, last) != (30, judge, 0):
            raise ValueError(f'{clip}: unreviewed TAE2 {dummy, word, shot_judge, last}')
        fired.append((e.start, dummy))
    if not 1 <= len(fired) <= 3:
        raise ValueError(f'{clip}: {len(fired)} shots')
    return sorted(fired)


def launcher(tables, tae, wid):
    facts, row = WEAPONS[wid], tables['EquipParamWeapon'].rows[wid]
    bow = facts.motion == BOW_GROUP
    if bow == bool(row['boltSlotEquipable']) or bow != bool(row['arrowSlotEquipable']):
        raise ValueError(f'{wid}: ammunition slot does not follow its class')
    stances = {}
    for name, (draw, hold, fire, reload, empty, judge) in (BOW_STANCES if bow else CROSSBOW_STANCES).items():
        clip = lambda logical: 0 if logical is None else source_clip(wid, logical)
        behavior = tables['BehaviorParam_PC'].rows[100000000 + facts.variation * 1000 + judge]
        if (behavior['refType'], behavior['refId']) != (1, 200):
            raise ValueError(f'{wid}: BehaviorParam_PC {facts.variation}/{judge} is not the shooter proxy')
        stances[name] = dict(draw=clip(draw), hold=clip(hold), fire=clip(fire), weak_fire=clip(fire + 30),
                             reload=clip(reload), empty=BOW_EMPTY if bow else clip(empty), judge=judge,
                             stamina=behavior['stamina'],
                             shots=shots(tae, clip(fire), judge), weak_shots=shots(tae, clip(fire + 30), judge))
        if None in stances[name].values():
            raise ValueError(f'{wid}: {name} lacks a clip {stances[name]}')
    return dict(id=wid, bow=bow, ammo='great_arrow' if bow and row['isDragonSlayer'] else 'arrow' if bow else 'bolt',
                range_rate=row['bowDistRate'], stances=stances)


def ammunition(tables, wid):
    row = tables['EquipParamWeapon'].rows[wid]
    rows = [tables['BehaviorParam_PC'].rows.get(100000000 + row['behaviorVariationId'] * 1000 + judge) for judge in (300, 400)]
    behavior = rows[0]
    if behavior['refType'] != 1 or (rows[1] and (rows[1]['refType'], rows[1]['refId']) != (1, behavior['refId'])):
        raise ValueError(f'{wid}: ammunition must reference one Bullet')
    bullet = tables['Bullet'].rows[behavior['refId']]
    attack = tables['AtkParam_Pc'].rows[bullet['atkId_Bullet']]
    correction = {attack[f'atk{c}Correction'] for c in CHANNELS}
    if (bullet['isPenetrate'] or bullet['isPenetrateMap'] or bullet['HitBulletID'] >= 0 or bullet['numShoot'] != 1 or
            bullet['homingAngle'] or bullet['shootAngle'] or not attack['isArrowAtk'] or len(correction) != 1 or
            any(attack[f'atk{c}'] for c in CHANNELS)):
        raise ValueError(f'{wid}: unreviewed Bullet {behavior["refId"]}')
    effects = [row[k] for k in ('spEffectBehaviorId0', 'spEffectBehaviorId1', 'spEffectBehaviorId2') if row[k] >= 0]
    if len(effects) > 1:
        raise ValueError(f'{wid}: several hit effects {effects}')
    return dict(id=wid, kind='bolt' if wid in BOLTS else 'great_arrow' if row['isDragonSlayer'] else 'arrow',
                behavior=100000000 + row['behaviorVariationId'] * 1000 + 300, bullet=behavior['refId'],
                attack=bullet['atkId_Bullet'], damage=[row[f'attackBase{c}'] for c in ('Physics', 'Magic', 'Fire', 'Thunder')],
                correction=correction.pop(), attribute=attack['atkAttribute'], unblockable=bool(attack['disableGuard']),
                stamina=row['attackBaseStamina'] * attack['atkStamCorrection'] / 100,
                poise=row['saWeaponDamage'] * attack['atkSuperArmorCorrection'] / 100, damage_level=attack['dmgLevel'],
                stamina_correction=attack['atkStamCorrection'], effect=max([0, *effects]),
                motion={k: bullet[k] for k in BULLET_MOTION})


def extract(game):
    src = Sources.open(game)
    for path in ('param/GameParam/GameParam.parambnd.dcx', 'paramdef/paramdef.paramdefbnd.dcx', 'chr/c0000.esd.dcx',
                 'chr/c0000.anibnd.dcx'):
        src.path(path)
    tables, _ = scan_gameparam(src.root)
    tae = PlayerTae.open(game)
    guns = [launcher(tables, tae, w) for w in sorted(w for g in RANGED_GROUPS for w in class_weapons(g))]
    return dict(schema=4, source_files=src.manifest(), launchers=guns,
                ammunition=[ammunition(tables, w) for w in ARROWS + BOLTS], muzzles=muzzles(src))


KIND = {'arrow': 'Arrow', 'great_arrow': 'GreatArrow', 'bolt': 'Bolt'}


def header(d):
    number = lambda v: f'{float(v):.9g}' if '.' in f'{float(v):.9g}' or 'e' in f'{float(v):.9g}' else f'{float(v):.1f}'
    floats = lambda values: ','.join(number(v) + 'f' for v in values)

    def shot_list(fired):
        return '%d,{%s}' % (len(fired), ','.join('{%sf,%d}' % (number(t), dummy) for t, dummy in fired))

    lines = [
        '// Generated by dsconv.gameplay.player_bow. See data/gameplay/asylum/player_bow.json.',
        '#pragma once', '#include <cstdint>', 'namespace ds::gameplay::bow_source {',
        'constexpr uint32_t kWeapon=1200000, kAmmo=2000000;  // Short Bow, the plain arrow',
        '// A greatbow (EquipParamWeapon isDragonSlayer) shoots great arrows only.',
        'enum class AmmoKind : uint8_t { Arrow, GreatArrow, Bolt };', 'constexpr unsigned kAmmoKinds=3;',
        '// The lowest id of each kind: the choice of a new game.',
        'inline constexpr uint32_t kFirstAmmo[kAmmoKinds] = {%s};' % ','.join(
            str(min(a['id'] for a in d['ammunition'] if a['kind'] == k)) for k in KIND),
        '// Ammunition: its EquipParamWeapon damage and hit effect, and the Bullet and AtkParam_Pc of its shot.',
        'struct Ammo { uint32_t id,behavior,bullet,attack; AmmoKind kind; float physical,element[3],correction,stamina,poise; '
        'uint8_t attribute,damage_level; bool unblockable; uint32_t effect; float speed,acceleration,max_speed,gravity,range,'
        'far_acceleration,far_gravity,lifetime,radius; };',
        'inline constexpr Ammo kAmmoTypes[] = {']
    for a in d['ammunition']:
        if a['stamina_correction'] != 100:
            raise ValueError('ammunition stamina correction')
        lines.append('    {%d,%d,%d,%d,AmmoKind::%s,%s,{%s},%s,%d,%d,%s,%d,%s},' % (
            a['id'], a['behavior'], a['bullet'], a['attack'], KIND[a['kind']], floats(a['damage'][:1]), floats(a['damage'][1:]),
            floats((a['correction'], a['stamina'], a['poise'])), a['attribute'], a['damage_level'],
            'true' if a['unblockable'] else 'false', a['effect'], floats(a['motion'][k] for k in BULLET_MOTION)))
    lines += [
        '};', 'inline const Ammo* ammo(uint32_t id) { for(const auto& a:kAmmoTypes)if(a.id==id)return &a; return nullptr; }',
        '// One way to fire a launcher. Clip 0: the stance has none (a bow never reloads, a crossbow is not held drawn).',
        '// Shots: TAE2 time and c0000 dummy.',
        'struct Shot { float time; uint8_t dummy; };',
        'struct Stance { uint32_t draw,hold,fire,weak_fire,reload,empty; float stamina; '
        'uint8_t shots; Shot shot[3]; uint8_t weak_shots; Shot weak_shot[3]; };',
        '// range: the share of the ammunition\'s range (100 + bowDistRate). stance: both hands, right hand, left hand.',
        'struct Launcher { uint32_t id; bool bow; AmmoKind ammo; float range; Stance stance[3]; };',
        'inline constexpr Launcher kLaunchers[] = {']
    for g in d['launchers']:
        lines.append('    {%d,%s,AmmoKind::%s,%sf,{' % (g['id'], 'true' if g['bow'] else 'false', KIND[g['ammo']],
                                                        number(1 + g['range_rate'] / 100)))
        for name in STANCES:
            s = g['stances'].get(name)
            lines.append('        {},' if s is None else '        {%s,%s,%s,%s},' % (
                ','.join(str(s[k]) for k in ('draw', 'hold', 'fire', 'weak_fire', 'reload', 'empty')),
                floats([s['stamina']]), shot_list(s['shots']), shot_list(s['weak_shots'])))
        lines.append('    }},')
    lines += ['};', '// Base weapon ids only (weaponBase).',
              'inline const Launcher* launcher(uint32_t id) { for(const auto& l:kLaunchers)if(l.id==id)return &l; return nullptr; }',
              '} // namespace ds::gameplay::bow_source', '']
    return '\n'.join(lines)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--game-dir', type=Path, required=True)
    ap.add_argument('--out', type=Path, default=Path('data/gameplay/asylum/player_bow.json'))
    ap.add_argument('--header', type=Path, default=Path('src/gameplay/character/bow_source_tables.h'))
    args = ap.parse_args()
    data = extract(args.game_dir)
    args.out.write_text(json.dumps(data, indent=2, sort_keys=True) + '\n')
    args.header.write_text(header(data))


if __name__ == '__main__':
    main()

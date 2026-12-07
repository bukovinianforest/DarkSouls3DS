"""Pinned source facts for the supported Short Bow/Standard Arrow path.

Bow and ammo BehaviorParam references are exported separately. Native proxy-effect
execution is not implied by the direct ammo -> Bullet reference.
"""
import argparse
import json
import struct
from pathlib import Path
from .sources import Sources, fmg_tables
from ..gameparam import scan_gameparam
from ..character import parse_tae_ds1
from .native_damage import extract as native_damage
from .melee_equipment import graph_value


def extract(game):
    from soulstruct.containers import Binder
    from soulstruct.flver import FLVER
    src = Sources.open(game)
    src.path('param/GameParam/GameParam.parambnd.dcx')
    src.path('paramdef/paramdef.paramdefbnd.dcx')
    src.path('chr/c0000.esd.dcx')
    src.path('chr/c0000_a4x.anibnd.dcx')
    src.path('parts/WP_A_1300.partsbnd.dcx')
    flver = FLVER.from_bytes(next(e.data for e in Binder.from_path(src.path('chr/c0000.chrbnd.dcx')).entries
                                 if e.name.lower().endswith('.flver')))
    muzzle = [d for d in flver.dummies if d.reference_id == 2]
    if (len(muzzle) != 1 or not 0 <= muzzle[0].attach_bone_index < len(flver.bones) or
            flver.bones[muzzle[0].attach_bone_index].name != 'L_Weapon'):
        raise ValueError('source c0000 muzzle dummy 2 / L_Weapon binding changed')
    muzzle = muzzle[0]
    tables, _ = scan_gameparam(src.root)
    native = native_damage(src.path('DarkSoulsRemastered.exe'))
    names, _ = fmg_tables(src)
    tae = parse_tae_ds1(next(e.data for e in Binder.from_path(src.path('chr/c0000.anibnd.dcx')).entries
                            if e.name.replace('\\', '/').endswith('/a44.tae')))
    events = {}
    for clip in (4000, 4030):
        shoot = [e for e in tae[clip] if e.type == 2]
        if len(shoot) != 1 or struct.unpack('<4i', shoot[0].params) != (2, 30, 300, 0):
            raise ValueError('Short Bow TAE2 binding changed')
        cancel = [e.start for e in tae[clip] if e.type == 0 and struct.unpack_from('<i', e.params)[0] == 4]
        if len(cancel) != 1:
            raise ValueError('Short Bow cancel window changed')
        events[str(440000 + clip)] = dict(time=shoot[0].start, end=shoot[0].end,
                                        words=[2, 30, 300, 0], cancel=cancel[0])
    clean = lambda row: {k: v for k, v in row.items() if isinstance(v, (int, float, str))}
    behavior = tables['BehaviorParam_PC'].rows[104400300]
    if (behavior['variationId'], behavior['behaviorJudgeId'], behavior['refType'], behavior['refId']) != (4400, 300, 1, 200):
        raise ValueError('Short Bow BehaviorParam_PC binding changed')
    chain = []
    bid = behavior['refId']
    while bid >= 0:
        if len(chain) == 4:
            raise ValueError('unexpected Short Bow proxy chain')
        row = tables['Bullet'].rows[bid]
        chain.append(dict(id=bid, row=clean(row)))
        bid = row['HitBulletID']
    if [r['id'] for r in chain] != [200, 201, 202, 203]:
        raise ValueError('Short Bow proxy chain changed')
    arrow = tables['EquipParamWeapon'].rows[2000000]
    aid = 100000000 + arrow['behaviorVariationId'] * 1000 + behavior['behaviorJudgeId']
    ammo_behavior = tables['BehaviorParam_PC'].rows[aid]
    if (aid, ammo_behavior['refType'], ammo_behavior['refId']) != (101000300, 1, 500):
        raise ValueError('unsupported Standard Arrow behavior binding')
    projectile = tables['Bullet'].rows[ammo_behavior['refId']]
    if projectile['isPenetrate'] or projectile['isPenetrateMap']:
        raise ValueError('supported player arrow must be non-penetrating against bodies and map')
    attack = tables['AtkParam_Pc'].rows[projectile['atkId_Bullet']]
    if projectile['atkId_Bullet'] != 2000 or not attack['isArrowAtk']:
        raise ValueError('unsupported player arrow attack')
    ammo_types=[]
    for ammo_id in (2000000,2001000,2002000,2006000):
        row=tables['EquipParamWeapon'].rows[ammo_id]
        behavior_id=100000000+int(row['behaviorVariationId'])*1000+300
        binding=tables['BehaviorParam_PC'].rows[behavior_id]
        if binding['refType']!=1:raise ValueError('supported ammunition must reference a Bullet')
        bullet=tables['Bullet'].rows[binding['refId']]
        atk=tables['AtkParam_Pc'].rows[bullet['atkId_Bullet']]
        if (bullet['isPenetrate'] or bullet['isPenetrateMap'] or not atk['isArrowAtk'] or
            any(row[k] for k in ('attackBaseMagic','attackBaseFire','attackBaseThunder')) or
            any(atk[k] for k in ('atkMag','atkFire','atkThun'))):
            raise ValueError(f'ammunition {ammo_id} needs unsupported elemental/penetration behavior')
        ammo_types.append(dict(id=ammo_id,name=names['Weapon_name'][ammo_id],row=clean(row),
            behavior_id=behavior_id,behavior=clean(binding),bullet_id=int(binding['refId']),bullet=clean(bullet),attack=clean(atk)))
    init = tables['CharaInitParam'].rows[3001]
    curve = native['requirement_curve']
    strength = int(init['baseStr'] * curve['two_hand_strength'])
    graph = tables['CalcCorrectGraph'].rows[tables['EquipParamWeapon'].rows[1200000]['correctType']]
    return dict(schema=3, source_files=src.manifest(), weapon=1200000, ammo=2000000,ammo_types=ammo_types,
                muzzle=dict(ref=2, attach='L_Weapon', parent=flver.bones[muzzle.parent_bone_index].name if muzzle.parent_bone_index>=0 else None,
                            position=[float(v) for v in muzzle.translate]),
                ammo_name=names['Weapon_name'][2000000], events=events,
                bow=clean(tables['EquipParamWeapon'].rows[1200000]),
                arrow=clean(arrow), ammo_behavior_id=aid, ammo_behavior=clean(ammo_behavior),
                requirement_curve=curve,
                knight=dict(strength=strength, dexterity=init['baseDex'],
                            strength_correction=graph_value(graph, strength)/100,
                            dexterity_correction=graph_value(graph, init['baseDex'])/100),
                behavior=clean(behavior), proxy_chain=chain,
                effects={str(r['row']['spEffectIDForShooter']): clean(tables['SpEffectParam'].rows[r['row']['spEffectIDForShooter']])
                         for r in chain},
                projectile=dict(id=ammo_behavior['refId'], row=clean(projectile)), attack=clean(attack),
                notes=['ESD machine 1 states 65/66/67: draw 5500, hold 5510, release 4000; SetStatsNotMetAnimID 4030.',
                       'ESD state 68 / 5520 belongs to category 46, not Short Bow category 44.',
                       'Ammo BehaviorParam_PC 101000300 directly references Bullet 500; full native proxy effect execution remains unsupported.',
                       'Default requirement penalty is extracted from pinned native function 0x1402d91d0.',
                       'DS1 TAE2 first word is DummyPolyID: source c0000 dummy 2, attached to L_Weapon.',
                       'TAE2 second word 30 is preserved; its native meaning is not executed.'])


def header(d):
    b = d['projectile']['row']
    a = d['attack']
    lines=[
        '// Generated by dsconv.gameplay.player_bow. See data/gameplay/asylum/player_bow.json.',
        '#pragma once', '#include <cstdint>', 'namespace ds::gameplay::bow_source {',
        'constexpr uint32_t kWeapon=1200000, kAmmo=2000000;',
        f"constexpr uint32_t kMuzzle={d['muzzle']['ref']};",
        f"constexpr uint32_t kAmmoBehavior={d['ammo_behavior_id']}, kBullet={d['projectile']['id']}, kAttack={b['atkId_Bullet']};",
        f"constexpr unsigned kStrength={d['knight']['strength']};",
        f"constexpr float kStrengthCorrection={d['knight']['strength_correction']!r}f;",
        f"constexpr float kReqLimit={d['requirement_curve']['max_deficit_percent']!r}f, kReqTarget={d['requirement_curve']['target_percent']!r}f;",
        'constexpr uint32_t kDraw=445500, kHold=445510, kFire=444000, kWeakFire=444030, kEmpty=7510;',
        f"constexpr float kStamina={float(d['behavior']['stamina'])!r}f;",
        f"constexpr float kArrowPhysical={float(d['arrow']['attackBasePhysics'])!r}f;",
        f"constexpr float kStaminaDamage={float(d['arrow']['attackBaseStamina']+d['bow']['attackBaseStamina'])*a['atkStamCorrection']/100!r}f;",
        f"constexpr float kCorrection={float(a['atkPhysCorrection'])!r}f, kPhysicalAdd={float(a['atkPhys'])!r}f;",
        f"constexpr uint8_t kAttribute={a['atkAttribute']};",
        f"constexpr bool kUnblockable={'true' if a['disableGuard'] else 'false'};",
        f"constexpr float kFireTime={d['events']['444000']['time']!r}f, kWeakFireTime={d['events']['444030']['time']!r}f;",
        f"constexpr float kCancel={d['events']['444000']['cancel']!r}f, kWeakCancel={d['events']['444030']['cancel']!r}f;",
        '// Direct ammunition BehaviorParam_PC -> Bullet. Proxy effect lifetimes not interpreted.',
        *[f'constexpr float k{name}={float(b[key])!r}f;' for name, key in (
            ('Speed','initVellocity'),('Acceleration','accelInRange'),('MaxSpeed','maxVellocity'),
            ('Gravity','gravityInRange'),('Range','dist'),('FarAcceleration','accelOutRange'),
            ('FarGravity','gravityOutRange'),('Lifetime','life'),('Radius','hitRadius'))],
        'struct Ammo { uint32_t id,behavior,bullet,attack; const char* name; float physical,correction,add,stamina_damage; uint8_t attribute; bool unblockable; float speed,acceleration,max_speed,gravity,range,far_acceleration,far_gravity,lifetime,radius; };',
        'constexpr Ammo kAmmoTypes[] = {']
    for ammo in d['ammo_types']:
        ar=ammo['row'];at=ammo['attack'];p=ammo['bullet']
        numbers=[ar['attackBasePhysics'],at['atkPhysCorrection'],at['atkPhys'],
                 (ar['attackBaseStamina']+d['bow']['attackBaseStamina'])*at['atkStamCorrection']/100]
        motion=[p[k] for k in ('initVellocity','accelInRange','maxVellocity','gravityInRange','dist',
                               'accelOutRange','gravityOutRange','life','hitRadius')]
        floats=lambda a:','.join(f'{float(v)!r}f' for v in a)
        lines.append('    {%d,%d,%d,%d,%s,%s,%d,%s,%s},'%(ammo['id'],ammo['behavior_id'],ammo['bullet_id'],
            p['atkId_Bullet'],json.dumps(ammo['name']),floats(numbers),at['atkAttribute'],
            'true' if at['disableGuard'] else 'false',floats(motion)))
    lines+=['};','inline const Ammo* ammo(uint32_t id) { for(const auto& a:kAmmoTypes)if(a.id==id)return &a; return nullptr; }',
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

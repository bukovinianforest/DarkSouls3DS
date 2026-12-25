"""Weapon and armor upgrade tables from local game data: src/gameplay/progression/upgrade_source_tables.h.

An upgraded id is row + level: a weapon row is base + infusion * 100, armor has the base row only.
Sources: EquipParamWeapon / EquipParamProtector (originEquip*, materialSetId, reinforceTypeId,
baseChangeCategory, basicPrice), ReinforceParamWeapon / ReinforceParamProtector (row reinforceTypeId +
level) and EquipMtrlSetParam (row materialSetId of the item + materialSetId of the reinforce row).
The rules over these tables are in equipment_upgrade.h, with their native addresses.

Numbers only: ids, rates (hundredths), counts. The generator raises when the data stops fitting the
compact form (origin pattern, one material per set, rates with two decimals).
CLI: python -m dsconv.gameplay.equipment_upgrade --game-dir ... --header .../upgrade_source_tables.h
"""
from __future__ import annotations

import argparse
from pathlib import Path

from ..gameparam import scan_gameparam
from .weapon_class_extract import obtainable, origins

LEVELS = 16
RESET_MATERIAL_SET = 1000   # literal of the reset step in native 0x530C20
WEAPON_RATES = ('physicsAtkRate', 'magicAtkRate', 'fireAtkRate', 'thunderAtkRate', 'staminaAtkRate',
                'correctStrengthRate', 'correctAgilityRate', 'correctMagicRate', 'correctFaithRate',
                'magicGuardCutRate', 'fireGuardCutRate', 'thunderGuardCutRate', 'staminaGuardDefRate')
WEAPON_NEUTRAL = ('saWeaponAtkRate', 'physicsGuardCutRate', 'poisonGuardResistRate', 'diseaseGuardResistRate',
                  'bloodGuardResistRate', 'curseGuardResistRate')
PROTECTOR_RATES = ('physicsDefRate', 'magicDefRate', 'fireDefRate', 'thunderDefRate', 'resistPoisonRate')
PROTECTOR_NEUTRAL = ('slashDefRate', 'blowDefRate', 'thrustDefRate')
SAME_AS_BASE = ('equipModelId', 'behaviorVariationId', 'spAtkcategory', 'wepmotionCategory', 'weight', 'properStrength',
                'properAgility', 'properMagic', 'properFaith', 'attackBaseStamina', 'physGuardCutRate',
                'magGuardCutRate', 'fireGuardCutRate', 'thunGuardCutRate', 'staminaGuardDef', 'saWeaponDamage',
                'poisonGuardResist', 'residentSpEffectId', 'residentSpEffectId1', 'residentSpEffectId2')


def hundredths(value):
    result = round(float(value) * 100)
    if abs(result / 100 - float(value)) > 1e-5 or not 0 <= result < 65536:
        raise ValueError(f'rate {value} has more than two decimals')
    return result


def max_level(origin):
    """Highest level of a row (native 0x530C20: +1 exists while originEquipWep[level + 1] >= 0), -1 for none."""
    level = -1
    while level + 1 < len(origin) and origin[level + 1] >= 0:
        level += 1
    if any(x >= 0 for x in origin[level + 1:]):
        raise ValueError('origin levels are not contiguous')
    return level


def check_origins(row_id, origin, top):
    """originEquipWep[L]: the row's source up to level 5, then the row's own +5 (6..10) and +10 (11..15)."""
    for level in range(1, top + 1):
        expected = origin[0] if level <= 5 else row_id + (5 if level <= 10 else 10)
        if origin[level] != expected:
            raise ValueError(f'{row_id}: unreviewed origin {origin[level]} at level {level}')


def reachable_rows(tables):
    """EquipParamWeapon rows (id % 100 == 0) an obtainable base weapon reaches by upgrades."""
    weapons = tables['EquipParamWeapon'].rows
    rows = {i: origins(r) for i, r in weapons.items() if i % 100 == 0}
    by_origin = {}
    for i, o in rows.items():
        if o[0] >= 0:
            by_origin.setdefault(o[0], []).append(i)
    found, pending = set(), sorted(obtainable(tables))
    while pending:
        row = pending.pop()
        if row in found:
            continue
        found.add(row)
        top = max_level(rows[row])
        for level in range(0, max(top, 0) + 1, 5):
            pending += by_origin.get(row + level, [])
    return sorted(found), rows


def material_set(tables, set_id):
    """(goods id, count) of an EquipMtrlSetParam row; None for a set without materials."""
    row = tables['EquipMtrlSetParam'].rows[set_id]
    items = [(int(row[f'materialId0{i}']), int(row[f'itemNum0{i}'])) for i in range(1, 6) if row[f'materialId0{i}'] > 0]
    if len(items) > 1 or any(not 0 < n < 256 or goods > 65535 for goods, n in items):
        raise ValueError(f'EquipMtrlSetParam {set_id}: more than one material')
    return items[0] if items else None


def extract(game):
    tables, _ = scan_gameparam(Path(game))
    weapons = tables['EquipParamWeapon'].rows
    reinforce = tables['ReinforceParamWeapon'].rows
    rows, row_origins = reachable_rows(tables)
    weapon_rows, used, sets = [], set(), {RESET_MATERIAL_SET}
    for rid in rows:
        row, base, origin = weapons[rid], weapons[rid // 1000 * 1000], row_origins[rid]
        changed = [f for f in SAME_AS_BASE if row[f] != base[f]]
        if changed:
            raise ValueError(f'{rid}: infusion changes {changed}')
        top = max_level(origin)
        check_origins(rid, origin, top)
        for level in range(max(top, 0) + 1):
            r = reinforce[row['reinforceTypeId'] + level]
            if any(r[f] != 1 for f in WEAPON_NEUTRAL):
                raise ValueError(f'ReinforceParamWeapon {row["reinforceTypeId"] + level}: unread rate')
            used.add(row['reinforceTypeId'] + level)
            if row['materialSetId'] >= 0:
                sets.add(row['materialSetId'] + r['materialSetId'])
        weapon_rows.append(dict(
            id=rid, origin=max(origin[0], 0), max_level=top, category=row['baseChangeCategory'],
            attack=[row[k] for k in ('attackBasePhysics', 'attackBaseMagic', 'attackBaseFire', 'attackBaseThunder')],
            scaling=[row[k] for k in ('correctStrength', 'correctAgility', 'correctMagic', 'correctFaith')],
            graph=row['correctType'], humanity=bool(row['isLuckCorrect']), keep=bool(row['disableBaseChangeReset']), enhance=bool(row['isEnhance']),
            reinforce=row['reinforceTypeId'], materials=row['materialSetId'], souls=row['basicPrice']))
    protectors, protector_used = [], set()
    armor = tables['EquipParamProtector'].rows
    armor_reinforce = tables['ReinforceParamProtector'].rows
    for pid, row in sorted(armor.items()):
        if not 10000 <= pid < 900000:   # the bare body parts and NPC-only outfits are not items
            continue
        origin = [int(row['originEquipPro' + (str(i) if i else '')]) for i in range(LEVELS)]
        top = max_level(origin)
        if any(origin[level] != pid for level in range(top + 1)):
            raise ValueError(f'{pid}: unreviewed protector origin')
        for level in range(max(top, 0) + 1):
            r = armor_reinforce[row['reinforceTypeId'] + level]
            if any(r[f] != 1 for f in PROTECTOR_NEUTRAL):
                raise ValueError(f'ReinforceParamProtector {row["reinforceTypeId"] + level}: unread rate')
            protector_used.add(row['reinforceTypeId'] + level)
            if row['materialSetId'] >= 0:
                sets.add(row['materialSetId'] + r['materialSetId'])
        protectors.append(dict(id=pid, max_level=top, reinforce=row['reinforceTypeId'], materials=row['materialSetId'],
                               souls=row['basicPrice']))
    options = {}
    for r in weapon_rows:
        if r['origin'] and r['origin'] != r['id']:
            options[r['origin']] = options.get(r['origin'], 0) + 1
    from .melee_equipment import graph_value
    graph = tables['CalcCorrectGraph'].rows[1]
    return dict(
        weapons=weapon_rows, protectors=protectors, max_options=max(options.values()) + 2,
        graph1=[graph_value(graph, i) / 100 for i in range(100)],
        reinforce=[dict(id=i, rates=[hundredths(reinforce[i][f]) for f in WEAPON_RATES], materials=reinforce[i]['materialSetId'])
                   for i in sorted(used)],
        protector_reinforce=[dict(id=i, rates=[hundredths(armor_reinforce[i][f]) for f in PROTECTOR_RATES],
                                  materials=armor_reinforce[i]['materialSetId']) for i in sorted(protector_used)],
        materials=[dict(id=i, item=material_set(tables, i)) for i in sorted(sets)])


def header(data):
    flag = lambda x: 'true' if x else 'false'
    nums = lambda v: ','.join(str(int(x)) for x in v)
    out = ['// GENERATED by dsconv.gameplay.equipment_upgrade from local DSR GameParam. Numbers only.', '#pragma once',
           '#include <cstdint>', 'namespace ds::gameplay::upgrade_source {',
           '// One EquipParamWeapon row (base + infusion * 100). origin: the id it is made from (its own id for a base row,',
           '// 0 when it is never made). attack: physical, magic, fire, lightning. scaling: STR, DEX, INT, FTH in tenths.',
           '// materials: EquipMtrlSetParam base row, -1 for a row without levels. keep: disableBaseChangeReset. enhance: resins take.',
           'struct WeaponRow { uint32_t id, origin; uint16_t attack[4], scaling[4], reinforce, souls; int16_t materials; int8_t max_level; uint8_t category, graph; bool humanity, keep, enhance; };',
           f'constexpr unsigned kMaxOptions = {data["max_options"]};   // most upgrades one weapon id offers',
           'inline constexpr WeaponRow kWeaponRows[] = {']
    for r in data['weapons']:
        tenths = [round(float(x) * 10) for x in r['scaling']]
        if any(abs(t / 10 - float(x)) > 1e-4 for t, x in zip(tenths, r['scaling'])):
            raise ValueError(f"{r['id']}: scaling with more than one decimal")
        out.append(f"    {{{r['id']},{r['origin']},{{{nums(r['attack'])}}},{{{nums(tenths)}}},{r['reinforce']},{r['souls']},{r['materials']},"
                   f"{r['max_level']},{r['category']},{r['graph']},{flag(r['humanity'])},{flag(r['keep'])},{flag(r['enhance'])}}},")
    out += ['};', '// ReinforceParamWeapon in hundredths: ' + ', '.join(WEAPON_RATES) + '.',
            'enum WeaponRate : uint8_t { AttackPhysical, AttackMagic, AttackFire, AttackLightning, AttackStamina, ScaleStrength, ScaleDexterity, '
            'ScaleIntelligence, ScaleFaith, GuardMagic, GuardFire, GuardLightning, GuardStability, kWeaponRateCount };',
            'struct WeaponReinforce { uint16_t id, rate[kWeaponRateCount]; uint8_t materials; };',
            'inline constexpr WeaponReinforce kWeaponReinforce[] = {']
    out += [f"    {{{r['id']},{{{nums(r['rates'])}}},{r['materials']}}}," for r in data['reinforce']]
    out += ['};', '// One EquipParamProtector row; armor has no infusions.',
            'struct ProtectorRow { uint32_t id; uint16_t reinforce, souls; int16_t materials; int8_t max_level; };',
            'inline constexpr ProtectorRow kProtectorRows[] = {']
    out += [f"    {{{r['id']},{r['reinforce']},{r['souls']},{r['materials']},{r['max_level']}}}," for r in data['protectors']]
    out += ['};', '// ReinforceParamProtector in hundredths: ' + ', '.join(PROTECTOR_RATES) + '.',
            'struct ProtectorReinforce { uint16_t id, rate[5]; uint8_t materials; };',
            'inline constexpr ProtectorReinforce kProtectorReinforce[] = {']
    out += [f"    {{{r['id']},{{{nums(r['rates'])}}},{r['materials']}}}," for r in data['protector_reinforce']]
    out += ['};', '// EquipMtrlSetParam: every set these rows use has one material at most (goods 0: none).',
            'struct MaterialSet { uint16_t id, goods; uint8_t count; };', 'inline constexpr MaterialSet kMaterialSets[] = {']
    out += [f"    {{{r['id']},{r['item'][0] if r['item'] else 0},{r['item'][1] if r['item'] else 0}}}," for r in data['materials']]
    out += ['};', '// CalcCorrectGraph 1 by attribute value (graph 0 is leveling_source::kScaling).', 'inline constexpr float kScaling1[100] = {']
    out += ['    ' + ','.join(f'{v:.9f}f' for v in data['graph1'][i:i + 8]) + ',' for i in range(0, 100, 8)]
    out += ['};', '} // namespace ds::gameplay::upgrade_source', '']
    return '\n'.join(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--game-dir', type=Path, required=True)
    ap.add_argument('--header', type=Path, default=Path('src/gameplay/progression/upgrade_source_tables.h'))
    args = ap.parse_args()
    args.header.write_text(header(extract(args.game_dir)))


if __name__ == '__main__':
    main()

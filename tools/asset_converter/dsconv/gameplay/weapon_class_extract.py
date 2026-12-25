"""Generate weapon_class_data.py: numeric facts of every obtainable player weapon, from local game data.

The class packs, the equipment rows and the upgrade tables all start from these facts. Sources:
- EquipParamWeapon rows with id % 1000 == 0 (a base weapon) of the motion groups below that an item
  source reaches: ItemLotParam, ShopLineupParam, a player CharaInitParam row, or an upgrade whose
  origin is another obtainable weapon (originEquipWep*, the boss-soul and ascension paths);
- c0000.anibnd a<group>.tae: the clip list of every group those weapons use, and its imports (type-1
  full imports, HKX-only imports; dsconv.character);
- BehaviorParam_PC / AtkParam_Pc and TAE304 events for the backstab and the riposte, in the
  wepmotionCategory group (critical_attacks.critical_hits).

Only numbers are written: ids, flags, stats. CLI:
    python -m dsconv.gameplay.weapon_class_extract --game-dir ... --out .../weapon_class_data.py
"""
from __future__ import annotations

import argparse
import re
import struct
import textwrap
from pathlib import Path

# Motion groups with a working mechanic in the port; 41 (catalysts) is another system. No weapon has group 45,
# which the action script treats like 44.
MELEE_GROUPS = (20, 23, 25, 26, 27, 28, 29, 30, 32, 33, 35, 36, 38, 42)
WHIP_GROUP = 43                   # attacks like a melee weapon; no backstab or riposte (variation 4300 has no judge 500/510)
RANGED_GROUPS = (44, 46)          # bows, crossbows
SHIELD_GROUPS = (47, 48)
# A lantern (EquipParamWeapon.lanternWep: the Skull Lantern) belongs to the catalysts' group by its motions, but
# it is held in the left hand and raised by the small shields' guard (guardmotionCategory 2), and lights then:
# the port holds it as one of them.
LANTERN_GROUP = 48
GROUPS = MELEE_GROUPS + (WHIP_GROUP,) + RANGED_GROUPS + SHIELD_GROUPS
LOT_WEAPON = 0                    # ItemLotParam lotItemCategory of a weapon
SHOP_WEAPON = 0                   # ShopLineupParam equipType of a weapon
PLAYER_INIT_ROWS = (2000, 4000)   # CharaInitParam rows of the player's classes and gifts
FACT_FIELDS = ('wepmotionCategory', 'spAtkcategory', 'behaviorVariationId', 'equipModelId', 'properStrength',
               'properAgility', 'properMagic', 'properFaith', 'attackBasePhysics', 'attackBaseMagic',
               'attackBaseFire', 'attackBaseThunder', 'correctStrength', 'correctAgility', 'correctType',
               'enableGuard', 'enableParry', 'leftHandEquipable', 'bothHandEquipable', 'wepmotionOneHandId',
               'throwAtkRate')


def origins(row):
    """The originEquipWep* ids of a row (what it reverts to), level 0 first; -1 = none."""
    names = sorted((k for k in row if k.startswith('originEquipWep')), key=lambda k: int(k[14:] or 0))
    return [int(row[k]) for k in names]


def obtainable(tables):
    """Base weapon ids an item source reaches (see the module docstring)."""
    weapons = tables['EquipParamWeapon'].rows
    found = set()
    for row in tables['ItemLotParam'].rows.values():
        for i in range(1, 9):
            if row[f'lotItemCategory0{i}'] == LOT_WEAPON and row[f'lotItemId0{i}'] > 0:
                found.add(int(row[f'lotItemId0{i}']) // 1000 * 1000)
    for row in tables['ShopLineupParam'].rows.values():
        if row['equipType'] == SHOP_WEAPON and row['equipId'] > 0:
            found.add(int(row['equipId']) // 1000 * 1000)
    for rid, row in tables['CharaInitParam'].rows.items():
        if PLAYER_INIT_ROWS[0] <= rid < PLAYER_INIT_ROWS[1]:
            for key, value in row.items():
                if (key.startswith('equip_Wep') or key.startswith('equip_Subwep')) and value > 0:
                    found.add(int(value) // 1000 * 1000)
    while True:
        forged = {wid // 1000 * 1000 for wid, row in weapons.items()
                  if any(o > 0 and o // 1000 * 1000 in found for o in origins(row))}
        if forged <= found:
            return {wid for wid in found if wid in weapons}
        found |= forged


def group_tables(bnd, groups):
    """({group: clip ids}, full imports, HKX-only imports) of the groups and of every group their
    imports reach, from c0000.anibnd."""
    from ..character import parse_tae_ds1, tae_full_imports_ds1, tae_hkx_imports_ds1
    from .sources import binder_entry_name
    raw = {}
    for entry in bnd.entries:
        match = re.fullmatch(r'a(\d+)\.tae', binder_entry_name(entry).lower())
        if match:
            raw[int(match[1])] = bytes(entry.data)
    clips, full, hkx = {}, {}, {}
    pending = sorted(groups)
    while pending:
        group = pending.pop(0)
        if group in clips or group not in raw:
            continue
        clips[group] = tuple(sorted(parse_tae_ds1(raw[group])))
        full.update({group * 10000 + k: v for k, v in tae_full_imports_ds1(raw[group]).items()})
        hkx.update({group * 10000 + k: v for k, v in tae_hkx_imports_ds1(raw[group], skip_empty=True).items()})
    return clips, full, hkx


def criticals(tables, bnd, wid):
    """((logical, clip, judges, behaviors, attacks), ...) of a melee weapon's backstab and riposte."""
    from .critical_attacks import critical_event
    weapon = tables['EquipParamWeapon'].rows[wid]
    behaviors = {b['behaviorJudgeId']: (bid, b) for bid, b in tables['BehaviorParam_PC'].rows.items()
                 if b['variationId'] == weapon['behaviorVariationId']}
    result = []
    for logical, judge in ((3400, 500), (3201, 510)):
        clip, events = critical_event(bnd, weapon, logical, judge, allow_gap=True)
        judges = tuple(struct.unpack_from('<Hhi', e.params)[2] for e in events)
        rows = [behaviors[j] for j in judges]
        result.append((logical, clip, judges, tuple(bid for bid, _ in rows), tuple(int(b['refId']) for _, b in rows)))
    return tuple(result)


def number(value):
    value = float(value)
    return int(value) if value.is_integer() else round(value, 6)


def extract(game):
    from ..gameparam import scan_gameparam
    from soulstruct.containers import Binder
    tables, _ = scan_gameparam(Path(game))
    weapons = tables['EquipParamWeapon'].rows
    names = obtainable(tables)
    group_of = {w: LANTERN_GROUP if weapons[w]['lanternWep'] else weapons[w]['wepmotionCategory'] for w in names}
    groups = {g: tuple(sorted(w for w in names if group_of[w] == g)) for g in GROUPS}
    facts = {w: (g, *(number(weapons[w][k]) for k in FACT_FIELDS[1:])) for g in GROUPS for w in groups[g]}
    bnd = Binder.from_path(Path(game) / 'chr/c0000.anibnd.dcx')
    used = set(GROUPS) | {f[1] for f in facts.values() if f[1]}
    clips, full, hkx = group_tables(bnd, used)
    crits = {w: criticals(tables, bnd, w) for g in MELEE_GROUPS for w in groups[g]}
    return dict(groups=groups, facts=facts, clips=clips, full=full, hkx=hkx, criticals=crits)


def module(data):
    def table(name, note, rows):
        return [f'# {note}', f'{name} = {{', *rows, '}']

    def wrap(text, indent):
        return textwrap.fill(text, 118, initial_indent=indent, subsequent_indent=indent + '    ')

    lines = ['"""Generated by dsconv.gameplay.weapon_class_extract from local original DSR resources; do not edit.',
             '', 'Numbers only (ids, flags, stats). weapon_class_source gives them types and rules."""', '']
    lines += table('CLASS_GROUPS', 'motion group -> obtainable base weapon ids',
                   [wrap(f'{g}: {w!r},', '    ') for g, w in data['groups'].items()])
    lines += table('GROUP_CLIPS', 'TAE group -> clip ids it lists',
                   [wrap(f'{g}: {c!r},', '    ') for g, c in sorted(data['clips'].items())])
    for name, key, note in (('FULL_IMPORTS', 'full', 'clip -> clip whose motion and events it plays'),
                            ('HKX_IMPORTS', 'hkx', 'clip -> clip whose motion it plays with its own events')):
        lines += table(name, note, [wrap(', '.join(f'{k}: {v}' for k, v in sorted(data[key].items())) + ',', '    ')])
    lines += table('WEAPONS', 'weapon id -> WeaponFacts fields',
                   [f'    {w}: {f!r},' for w, f in sorted(data['facts'].items())])
    lines += table('CRITICALS', 'weapon id -> Critical fields (backstab, riposte)',
                   [wrap(f'{w}: {c!r},', '    ') for w, c in sorted(data['criticals'].items())])
    return '\n'.join(lines) + '\n'


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--game-dir', type=Path, required=True)
    parser.add_argument('--out', type=Path, default=Path(__file__).with_name('weapon_class_data.py'))
    args = parser.parse_args()
    args.out.write_text(module(extract(args.game_dir)))


if __name__ == '__main__':
    main()

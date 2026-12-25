"""Durability of weapons and armour (durability_source_tables.h): durabilityMax, fixPrice and whether a row can be repaired.
Weapon rows that equal the row of their base weapon (id - id % 1000: the infusions share its numbers) are left out.
"""
from __future__ import annotations

import argparse
from pathlib import Path

from ..gameparam import scan_gameparam
from .sources import Sources

NO_REPAIR = 1  # EquipParamWeapon disableRepair (bit 3 of byte +0x102, native repair menu)
AMMO = 2       # weaponCategory 13 and 14: arrows and bolts, never in the repair menu
AMMO_CATEGORIES = (13, 14)


def row_of(r: dict, weapon: bool) -> tuple[int, int, int]:
    """(durabilityMax, fixPrice, flags) of one param row."""
    flags = (NO_REPAIR if r["disableRepair"] else 0) | (AMMO if r["weaponCategory"] in AMMO_CATEGORIES else 0) if weapon else 0
    return int(r["durabilityMax"]), int(r["fixPrice"]), flags


def weapon_base(row_id: int) -> int:
    return row_id - row_id % 1000


def lookup(kept: dict, row_id: int, weapon: bool):
    """What durability.h does: the stored row of id / 100 * 100, else (weapons) that of its base weapon."""
    if not weapon and row_id in kept:
        return kept[row_id]
    row = row_id // 100 * 100
    if row in kept:
        return kept[row]
    return kept.get(weapon_base(row)) if weapon else None


def build(rows: dict, weapon: bool) -> dict[int, tuple[int, int, int]]:
    full = {i: row_of(r, weapon) for i, r in rows.items()}
    for i, r in rows.items():
        # The initial durability of every row is its maximum: the table keeps only the maximum.
        assert r["durability"] == r["durabilityMax"], i
        assert i % 100 == 0 or (not weapon and i == 1), i  # armour row 1 is the empty slot
        assert 0 <= r["durabilityMax"] < 65536 and 0 <= r["fixPrice"] < 2 ** 31, i
    kept = {}
    for i, v in full.items():
        if weapon and weapon_base(i) != i:
            assert weapon_base(i) in full, i  # the rule needs the base row
            if full[weapon_base(i)] == v:
                continue
        kept[i] = v
    for i, v in full.items():  # every row, kept or not, resolves to its own values
        assert lookup(kept, i, weapon) == v, i
    return kept


def extract(game_dir: Path) -> dict:
    src = Sources.open(Path(game_dir))
    tables, report = scan_gameparam(src.root)
    weapons, armour = tables["EquipParamWeapon"].rows, tables["EquipParamProtector"].rows
    return dict(schema=1, weapons=build(weapons, True), armour=build(armour, False), weapon_rows=len(weapons),
               armour_rows=len(armour), sources=src.manifest(), param_report=report)


def header(d: dict) -> str:
    out = ["// Generated from local DSR by dsconv.gameplay.durability.", "#pragma once", "#include <cstdint>",
           "namespace ds::gameplay::durability_source {",
           "// One row: durabilityMax (the item is new with it), fixPrice (repair base price) and flags. The initial durability",
           f"// equals durabilityMax in all {d['weapon_rows']} weapon and {d['armour_rows']} armour rows. Ids are param rows (multiples of 100, plus armour row 1);",
           "// an upgrade level is the id % 100 and does not change the numbers.",
           "// Weapons: the table holds a row only when it differs from the row of id - id % 1000 (the base weapon the infusions",
           "// share); find_weapon() falls back to that row. Armour: every row.",
           "constexpr uint16_t kNoRepair = 1;  // disableRepair",
           "constexpr uint16_t kAmmo = 2;      // weaponCategory 13 or 14 (arrows, bolts)",
           "struct Row { uint32_t id; uint16_t max; uint16_t flags; int32_t price; };"]
    for name, key in (("Weapons", "weapons"), ("Armour", "armour")):
        out.append(f"inline constexpr Row k{name}[]={{")
        out += [f"    {{{i},{m},{f},{p}}}," for i, (m, p, f) in sorted(d[key].items())]
        out.append("};")
    out += ["inline const Row* search(const Row* rows, unsigned count, uint32_t id) {", "    unsigned lo=0,hi=count;",
            "    while(lo<hi) {const unsigned mid=(lo+hi)/2;if(rows[mid].id==id)return &rows[mid];if(rows[mid].id<id)lo=mid+1;else hi=mid;}",
            "    return nullptr;", "}",
            "inline const Row* find_weapon(uint32_t id) {",
            "    const uint32_t row=id/100*100;",
            "    if(const Row* r=search(kWeapons,sizeof(kWeapons)/sizeof(kWeapons[0]),row))return r;",
            "    return search(kWeapons,sizeof(kWeapons)/sizeof(kWeapons[0]),row-row%1000);",
            "}",
            "inline const Row* find_armour(uint32_t id) {",
            "    if(const Row* r=search(kArmour,sizeof(kArmour)/sizeof(kArmour[0]),id))return r;",
            "    return search(kArmour,sizeof(kArmour)/sizeof(kArmour[0]),id/100*100);", "}",
            "} // namespace ds::gameplay::durability_source", ""]
    return "\n".join(out)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--game-dir", type=Path, required=True)
    parser.add_argument("--header", type=Path, required=True)
    a = parser.parse_args()
    data = extract(a.game_dir)
    a.header.write_text(header(data))
    print(len(data["weapons"]), "of", data["weapon_rows"], "weapon rows,", len(data["armour"]), "of", data["armour_rows"], "armour rows")

"""What a weapon does to special kinds of enemies (weapon_versus_tables.h): EquipParamWeapon rates and NpcParam natures.
Native sources: SHA-256 7316a495985cf987d04843a629cd251f607ffa72b03ece25511dc69bc53dc71a, damage 0x326AD0,
hit record 0x526A80, versus divine 0x3878D1 (antSaintDamageRate > 1).
"""
from __future__ import annotations

import argparse
import os
import sys
from pathlib import Path

from ..gameparam import scan_gameparam
from .sources import Sources

REPO = Path(__file__).resolve().parents[4]
OUT = REPO / "src" / "gameplay" / "combat" / "weapon_versus_tables.h"
GHOST, DEMON, SAINT, WEAK_A, WEAK_B, UNDYING = 1, 2, 4, 8, 16, 32
UNDYING_STATE = 143  # SpEffectParam.stateInfo of an enemy that rises again
FLAGS = (("isGhost", GHOST), ("isDemon", DEMON), ("isWeakSaint", SAINT), ("isWeakA", WEAK_A), ("isWeakB", WEAK_B))


def weapon_rows(rows: dict) -> list[tuple]:
    out = []
    for i in sorted(rows):
        r = rows[i]
        rates = (float(r["antiDemonDamageRate"]), float(r["antSaintDamageRate"]),
                 float(r["antWeakA_DamageRate"]), float(r["antWeakB_DamageRate"]))
        ghost = int(r["isVersusGhostWep"]) == 1
        if ghost or any(v != 1.0 for v in rates):
            out.append((i, *rates, ghost))
    return out


def npc_rows(npcs: dict, effects: dict) -> list[tuple[int, int]]:
    out = []
    for i in sorted(npcs):
        r = npcs[i]
        nature = sum(bit for key, bit in FLAGS if r[key])
        for n in range(8):
            e = effects.get(r[f"spEffectID{n}"])
            if e is not None and e["stateInfo"] == UNDYING_STATE:
                nature |= UNDYING
        if nature:
            out.append((i, nature))
    return out


def extract(game_dir: Path) -> dict:
    src = Sources.open(Path(game_dir))
    tables, _ = scan_gameparam(src.root)
    return dict(weapons=weapon_rows(tables["EquipParamWeapon"].rows),
                npcs=npc_rows(tables["NpcParam"].rows, tables["SpEffectParam"].rows))


def _f(v: float) -> str:
    text = "%.9g" % v
    return text + ("f" if "." in text else ".0f")


def header(d: dict) -> str:
    out = ["// Generated from local DSR by dsconv.gameplay.weapon_versus.",
           "// Native sources: SHA-256 7316a495985cf987d04843a629cd251f607ffa72b03ece25511dc69bc53dc71a, damage 0x326AD0,",
           "// hit record 0x526A80, versus divine 0x3878D1 (antSaintDamageRate > 1).",
           "#pragma once", "#include <algorithm>", "#include <cstdint>", "#include <iterator>",
           "namespace ds::gameplay::weapon_versus {",
           "// Kinds of enemy a weapon can have a rate against. NpcParam isGhost, isDemon, isWeakSaint, isWeakA, isWeakB;",
           "// Undying: one of the standing effects spEffectID0..7 has stateInfo 143.",
           "enum Nature : uint8_t { Ghost=1, Demon=2, Saint=4, WeakA=8, WeakB=16, Undying=32 };",
           "// EquipParamWeapon rates (antiDemon, antSaint, antWeakA, antWeakB) and isVersusGhostWep. Only rows where one rate",
           "// is not 1.0 or the flag is set. The upgrade level is id % 100 and is not in the table.",
           "struct Weapon { uint32_t id; float demon, saint, weak_a, weak_b; bool ghost; };",
           "inline constexpr Weapon kWeapons[]={"]
    out += [f"    {{{i},{_f(a)},{_f(b)},{_f(c)},{_f(e)},{'true' if g else 'false'}}}," for i, a, b, c, e, g in d["weapons"]]
    out += ["};", "// NpcParam rows with a nature, as Nature bits.", "struct Npc { uint32_t id; uint8_t nature; };",
            "inline constexpr Npc kNpcs[]={"]
    out += [f"    {{{i},{n}}}," for i, n in d["npcs"]]
    out += ["};",
            "// Row of a weapon id, upgrade level removed; nullptr when every rate is 1.0 and it is no ghost weapon.",
            "inline const Weapon* weapon(uint32_t id) {",
            "    const uint32_t row=id-id%100;",
            "    const Weapon* end=std::end(kWeapons);",
            "    const Weapon* it=std::lower_bound(std::begin(kWeapons),end,row,[](const Weapon& w,uint32_t v){return w.id<v;});",
            "    return it!=end && it->id==row ? it : nullptr;", "}",
            "// Nature bits of an NpcParam row, 0 when it has none.",
            "inline uint8_t nature(uint32_t npc) {",
            "    const Npc* end=std::end(kNpcs);",
            "    const Npc* it=std::lower_bound(std::begin(kNpcs),end,npc,[](const Npc& n,uint32_t v){return n.id<v;});",
            "    return it!=end && it->id==npc ? it->nature : uint8_t(0);", "}",
            "} // namespace ds::gameplay::weapon_versus", ""]
    return "\n".join(out)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--game-dir", type=Path, default=Path(os.environ.get("DS_SOURCE_ROOT", REPO / "content" / "Dark Souls Remastered")))
    ap.add_argument("--out", type=Path, default=OUT)
    ap.add_argument("--check", action="store_true", help="compare with --out instead of writing it")
    a = ap.parse_args(argv)
    d = extract(a.game_dir)
    text = header(d)
    if a.check:
        if not a.out.exists() or a.out.read_text() != text:
            print(f"{a.out} is out of date", file=sys.stderr)
            return 1
        print(f"{a.out} is up to date")
        return 0
    a.out.write_text(text)
    print(len(d["weapons"]), "weapon rows,", len(d["npcs"]), "npc rows")
    return 0


if __name__ == "__main__":
    sys.exit(main())

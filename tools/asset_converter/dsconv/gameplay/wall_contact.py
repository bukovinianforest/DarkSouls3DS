"""Which part of the player's weapon a wall stops: `src/gameplay/combat/wall_source_tables.h` from the owner's local game.

An attack (AtkParam_Pc) has up to four volumes between the weapon's dummy points; each names the part of the weapon it
stands for (hitN_hitType: 0 the tip or ordinary, 1 the middle, 2 the root). Nearly every swing carries, besides the
blade, a small "root" volume by the hilt; plunging attacks, jump attacks and kicks have none. That the root is what
makes a weapon bounce off a wall is a HYPOTHESIS from these data: the native reader lies in protected code (the bounce
itself is 0x358DE0, a contact without one 0x31B680).

    python -m dsconv.gameplay.wall_contact --game-dir <game> [--output src/gameplay/combat/wall_source_tables.h]
"""
from __future__ import annotations

import argparse
from pathlib import Path

from .impact import used_player_attacks

ROOT = 2
NO_MAP = 2                  # AtkParam mapHitType: the attack does not meet the map (native 0x3C7CC0: layer 0x19)
ENDS = (110, 100)           # the ends of the converted blade volume (character.py: a is dummy 110, b dummy 100)
OWN = (120, 130)            # points the converted weapon does not hold


def roots(row: dict) -> list[tuple[int, int, int]]:
    """(dummy, dummy, radius in centimetres) of the attack's root volumes; a sphere names its dummy twice."""
    if int(row["mapHitType"]) == NO_MAP or int(row["hitSourceType"]) != 0:
        return []
    out = []
    for i in range(4):
        first, second = int(row[f"hit{i}_DmyPoly1"]), int(row[f"hit{i}_DmyPoly2"])
        radius = round(float(row[f"hit{i}_Radius"]) * 100)
        if int(row[f"hit{i}_hitType"]) == ROOT and first >= 0 and radius > 0:
            second = first if second < 0 else second
            if not {first, second} <= {*ENDS, *OWN} or radius > 255:
                raise ValueError(f"root volume {first}..{second} of {radius} cm")
            out.append((first, second, radius))
    return out


def millimetres(point) -> tuple[int, int, int]:
    """A dummy point in the weapon bone's space of the runtime (Z mirrored)."""
    x, y, z = (float(v) for v in point)
    return round(x * 1000), round(y * 1000), round(-z * 1000)


def render(attacks, models) -> str:
    lines = ["// Generated from local DSR by dsconv.gameplay.wall_contact.", "#pragma once", "#include <cstdint>",
             "namespace ds::gameplay::wall_source {",
             "// The \"root\" volumes (AtkParam_Pc hitN_hitType 2) of the player's attacks, ascending: between two dummy points of the",
             "// weapon (0: 110, 1: 100, 2: 120, 3: 130), radius in centimetres.",
             "struct Root { uint32_t attack:24, from:4, to:4; uint8_t radius_cm; };", "inline constexpr Root kRoots[] = {"]
    code = {ref: i for i, ref in enumerate((*ENDS, *OWN))}
    lines += [f"    {{{a},{code[p]},{code[q]},{r}}}," for a, p, q, r in attacks] + ["};"]
    lines += ["// Weapon model (WP_A_<model>): dummy points 120 and 130 in millimetres from the weapon's bone.",
              "struct Model { uint16_t model; int16_t points[2][3]; };", "inline constexpr Model kModels[] = {"]
    lines += [f"    {{{m},{{{{{','.join(map(str, p))}}},{{{','.join(map(str, q))}}}}}}}," for m, p, q in models] + ["};"]
    return "\n".join(lines + ["}  // namespace ds::gameplay::wall_source", ""])


def model_points(game: Path, models) -> list[tuple]:
    from soulstruct.containers import Binder
    from soulstruct.flver import FLVER
    out = []
    for model in sorted(models):
        path = game / "parts" / f"WP_A_{model:04d}.partsbnd.dcx"
        entry = next((e for e in Binder.from_path(path).entries if e.name.lower().endswith(f"wp_a_{model:04d}.flver")),
                     None) if path.exists() else None
        if entry is None or not entry.data:
            continue
        points = {}
        for d in FLVER.from_bytes(bytes(entry.data)).dummies:
            points.setdefault(int(d.reference_id), d.translate)
        if set(OWN) <= points.keys():
            out.append((model, *(millimetres(points[ref]) for ref in OWN)))
    return out


def main(argv=None) -> int:
    from ..gameparam import scan_gameparam
    ap = argparse.ArgumentParser(description="the part of a weapon that a wall stops")
    ap.add_argument("--game-dir", type=Path, required=True)
    ap.add_argument("--output", type=Path,
                    default=Path(__file__).resolve().parents[4] / "src/gameplay/combat/wall_source_tables.h")
    args = ap.parse_args(argv)
    tables = {name: t.rows for name, t in scan_gameparam(args.game_dir)[0].items()}
    header = Path(__file__).resolve().parents[4] / "src/gameplay/combat/equipment_source_tables.h"
    used = used_player_attacks(header.read_text())
    attacks = [(i, *volume) for i in sorted(used) if i in tables["AtkParam_Pc"] for volume in roots(tables["AtkParam_Pc"][i])]
    models = model_points(args.game_dir, {int(r["equipModelId"]) for r in tables["EquipParamWeapon"].values()})
    args.output.write_text(render(attacks, models))
    print(args.output, len(attacks), "root volumes,", len(models), "models")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

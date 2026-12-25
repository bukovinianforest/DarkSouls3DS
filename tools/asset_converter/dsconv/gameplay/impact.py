"""How hard a blow pushes and what it bounces off: `src/gameplay/combat/impact_source_tables.h` from the owner's local game.

A blow slides the one it staggers (AtkParam knockbackDist, cut by NpcParam knockbackRate) and bounces off a guard that is
at least as strong as it is (attacker: AtkParam guardAtkRate, or guardAtkRateCorrection percent of the weapon's
attackBaseRepel; defender: guardBreakRate of its guard's AtkParam row, or guardBreakCorrection percent of the shield's
guardBaseRepel; without a guard NpcParam defFlickPower). Native readers: docs/runtime/combat-reactions.md.

    python -m dsconv.gameplay.impact --game-dir <game> [--output src/gameplay/combat/impact_source_tables.h]
"""
from __future__ import annotations

import argparse
import re
import struct
from pathlib import Path

GUARD_FLAG = 3              # TAE event 0, flag 3 "guarding": its second argument is the guard's BehaviorJudgeID
FIRE = 2                    # AtkParam spAttribute
NPC_BEHAVIOR = 200000000    # BehaviorParam row = this + variation * 1000 + judge


def attacks(rows: dict, rate: str) -> list[tuple[int, int, int, int]]:
    """(row, pushes centimetres, percent or strength, 1 for fire) of the rows that differ from (0, 100, 0)."""
    out = []
    for i, r in sorted(rows.items()):
        cm, strength, fire = round(float(r["knockbackDist"]) * 100), int(r[rate]), int(int(r["spAttribute"]) == FIRE)
        if (cm, strength, fire) != (0, 100, 0):
            if not 0 <= cm < 1 << 16 or not 0 <= strength < 1 << 15:
                raise ValueError(f"AtkParam {i}: push {cm} cm, strength {strength} do not fit")
            out.append((i, cm, strength, fire))
    return out


def used_player_attacks(equipment_header: str) -> set[int]:
    """AtkParam_Pc rows of the port's moves (equipment_source_tables.h: PlayerMotion and PlayerBullet, column `attack`)."""
    out = set()
    for name, column in (("kPlayerMotions", 2), ("kPlayerBullets", 6)):
        block = equipment_header.split(f"{name}[] = {{", 1)[1].split("\n};", 1)[0]
        out |= {int(line.split(",")[column]) for line in block.splitlines() if line.strip().startswith("{")}
    return out


def weapons(rows: dict) -> list[tuple[int, int, int]]:
    """(id // 1000, attack, guard) of every weapon family; upgrades and infusions never change them."""
    out: dict[int, tuple[int, int]] = {}
    for i, r in sorted(rows.items()):
        value = (int(r["attackBaseRepel"]), int(r["guardBaseRepel"]))
        if out.setdefault(i // 1000, value) != value:
            raise ValueError(f"EquipParamWeapon {i}: repel differs within its family")
    return [(k, *v) for k, v in sorted(out.items())]


def guard_judges(clips: dict[int, list]) -> set[int]:
    """BehaviorJudgeIDs of the guards of one character's clips (character.parse_tae_ds1)."""
    out = set()
    for events in clips.values():
        for e in events:
            if e.type == 0 and len(e.params) >= 12:
                flag, _, judge = struct.unpack_from("<ifi", e.params)
                if flag == GUARD_FLAG and judge > 0:
                    out.add(judge)
    return out


def npcs(npc: dict, behaviors: dict, atk: dict, judges: dict[int, set[int]]) -> list[tuple[int, int, int, int]]:
    """(NpcParam row, guard strength, strength without a guard, percent of a push it does not feel), all-zero rows left out.
    `judges`: character model number -> its guard judges."""
    out = []
    for i, r in sorted(npc.items()):
        strengths = set()
        for judge in judges.get(i // 100, set()) | judges.get(int(r["behaviorVariationId"]) // 10, set()):
            b = behaviors.get(NPC_BEHAVIOR + int(r["behaviorVariationId"]) * 1000 + judge)
            if b is not None and int(b["refType"]) == 0 and int(b["refId"]) in atk:
                strengths.add(int(atk[int(b["refId"])]["guardBreakRate"]))
        row = (max(strengths, default=0), int(r["defFlickPower"]), int(r["knockbackRate"]))
        if any(row):
            out.append((i, *row))
    return out


def render(npc_attacks, player_attacks, weapon_rows, npc_rows, slide) -> str:
    def table(kind, name, rows):
        return [f"inline constexpr {kind} {name}[] = {{"] + ["    {" + ",".join(map(str, r)) + "}," for r in rows] + ["};"]
    lines = ["// Generated from local DSR by dsconv.gameplay.impact.", "#pragma once", "#include <cstdint>",
             "namespace ds::gameplay::impact_source {",
             "// AtkParam_Npc / AtkParam_Pc rows other than (0, 100, 0), ascending: push in centimetres; strength against a",
             "// guard (guardAtkRate) or percent of the weapon's attackBaseRepel (guardAtkRateCorrection); fire: spAttribute 2.",
             "struct Attack { uint32_t id; uint16_t push_cm, strength:15, fire:1; };"]
    lines += table("Attack", "kNpcAttacks", npc_attacks) + table("Attack", "kPlayerAttacks", player_attacks)
    lines += ["// EquipParamWeapon family (id / 1000): attackBaseRepel, guardBaseRepel.",
              "struct Weapon { uint16_t family; uint8_t attack, guard; };"] + table("Weapon", "kWeapons", weapon_rows)
    lines += ["// NpcParam rows with any of: guardBreakRate of the guard's AtkParam row, defFlickPower, knockbackRate (percent off).",
              "struct Npc { uint32_t id; uint8_t guard, body, steady; };"] + table("Npc", "kNpcs", npc_rows)
    lines += ["// KnockBackParam row 1 (every protector's knockbackParamId): seconds at full speed, seconds of slowing down, by the",
              "// number the reaction's ESD state gives.",
              "struct Slide { float hold, fade; };"]
    lines += ["inline constexpr Slide kSlides[] = {"]
    lines += [f"    {{{_float(hold)},{_float(fade)}}},  // {n} {name}" for n, (name, hold, fade) in enumerate(slide)] + ["};"]
    return "\n".join(lines + ["}  // namespace ds::gameplay::impact_source", ""])


def _float(v: float) -> str:
    text = "%.9g" % v
    return text + ("f" if "." in text else ".0f")


SLIDES = ("damage_Min", "damage_S", "damage_M", "damage_L", "damage_BlowS", "damage_BlowM", "damage_Strike",
          "damage_Uppercut", "damage_Push", "damage_Breath", "damage_HeadShot", "guard_S", "guard_L", "guard_LL",
          "guardBrake")


def slides(row: dict) -> list[tuple[str, float, float]]:
    return [(n, float(row[n + "_ContTime"]), float(row[n + "_DecTime"])) for n in SLIDES]


def model_judges(game: Path) -> dict[int, set[int]]:
    """Model number (c2500: 2500) -> the judges its guard clips name."""
    from soulstruct.containers import Binder

    from ..character import parse_tae_ds1
    out: dict[int, set[int]] = {}
    for path in sorted((game / "chr").glob("c*.anibnd.dcx")):
        match = re.fullmatch(r"c(\d{4})\.anibnd\.dcx", path.name)
        if not match or match[1] == "0000":
            continue
        found: set[int] = set()
        for entry in Binder.from_path(path).entries:
            if entry.name.lower().endswith(".tae"):
                found |= guard_judges(parse_tae_ds1(bytes(entry.data)))
        if found:
            out[int(match[1])] = found
    return out


def main(argv=None) -> int:
    from ..gameparam import scan_gameparam
    ap = argparse.ArgumentParser(description="tables of pushes and bounces")
    ap.add_argument("--game-dir", type=Path, required=True)
    ap.add_argument("--output", type=Path,
                    default=Path(__file__).resolve().parents[4] / "src/gameplay/combat/impact_source_tables.h")
    args = ap.parse_args(argv)
    tables = {name: t.rows for name, t in scan_gameparam(args.game_dir)[0].items()}
    used = used_player_attacks(args.output.with_name("equipment_source_tables.h").read_text())
    player = {i: r for i, r in tables["AtkParam_Pc"].items() if i in used}
    text = render(attacks(tables["AtkParam_Npc"], "guardAtkRate"), attacks(player, "guardAtkRateCorrection"),
                  weapons(tables["EquipParamWeapon"]),
                  npcs(tables["NpcParam"], tables["BehaviorParam"], tables["AtkParam_Npc"], model_judges(args.game_dir)),
                  slides(tables["KnockBackParam"][1]))
    args.output.write_text(text)
    print(args.output, len(text.splitlines()), "lines")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

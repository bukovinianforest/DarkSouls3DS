"""What enemies hear and smell: noise of the player's clips, listeners, the armor that is loud (hearing_source_tables.h).

The native contract is reviewed in hearing.py and docs/HEARING.md. A listener without a sight target keeps the last sound
for SoundTargetForgetTime (native 0x61A720 stores it, 0x6191D0 turns "sound and no sight target" into AI state 1), and
common_logic_func.lua answers state 1 with NpcThinkParam.goalAction_ToCaution: 1 turns to the sound, 2 walks and 3 runs to
2.5 m from it when it is farther than 3 m, 4 starts a goal of its own (Hawkeye Gough), 0 does nothing.

A target nearer than NpcThinkParam.nose_dist and both bodies' radii is found whatever stands between and wherever the enemy
looks (native 0x615D80, its first branch). The fight itself starts within BattleStartDist.
"""
from __future__ import annotations

import argparse
import struct
from pathlib import Path

from ..character import parse_tae_ds1
from ..gameparam import scan_gameparam
from .equipment_loadout import ARMOR
from .hearing import TAE_TYPE, native_source
from .sources import Sources, binder_entry_name


def extract(game_dir: Path) -> dict:
    from soulstruct.containers import Binder
    src = Sources.open(Path(game_dir))
    native = native_source(src.path("DarkSoulsRemastered.exe"))
    ranges = {t["id"]: t for t in native["types"]}
    tables, report = scan_gameparam(src.root)
    bind = Binder.from_path(src.path("chr/c0000.anibnd.dcx"))
    tae = next(e for e in bind.entries if binder_entry_name(e) == "a00.tae")
    clips = []
    for clip, events in sorted(parse_tae_ds1(bytes(tae.data)).items()):
        noise = [(e.start, e.end, struct.unpack_from("<i", e.params)[0]) for e in events if e.type == TAE_TYPE]
        noise = [n for n in noise if ranges[n[2]]["base_range"] > 0]
        if len(noise) > 1:
            raise ValueError(f"a00_{clip:04}: two noises in one clip")
        clips += [dict(clip=clip, start=s, end=e, type=t) for s, e, t in noise]
    listeners, skipped = [], []
    for ident, row in sorted(tables["NpcThinkParam"].rows.items()):
        if row["ear_dist"] and row["goalAction_ToCaution"] in (1, 2, 3):
            if (row["ear_angX"], row["ear_angY"]) != (90, 180):  # only the spherical branch of 0x621410 is reviewed
                skipped.append(ident)
                continue
            listeners.append(dict(think=ident, action=row["goalAction_ToCaution"], cut=row["ear_soundcut_dist"],
                                  ear=row["ear_dist"], forget=row["SoundTargetForgetTime"]))
    noses = [dict(think=i, reach=min(r["nose_dist"], r["BattleStartDist"])) for i, r in sorted(tables["NpcThinkParam"].rows.items())
             if min(r["nose_dist"], r["BattleStartDist"]) > 0]
    loud = [i for i in ARMOR if tables["EquipParamProtector"].rows[i]["defenseMaterial"] in native["armor_materials"]
            and tables["EquipParamProtector"].rows[i]["bodyEquip"]]
    effects = tables["SpEffectParam"].rows
    quiet = [dict(ring=i, cut=effects[r["refId"]]["hearingSearchEnemyCut"]) for i, r in sorted(tables["EquipParamAccessory"].rows.items())
             if r["refId"] in effects and effects[r["refId"]]["hearingSearchEnemyCut"]]
    # Who takes the Alluring Skull for a target (stateInfo 176) is every NpcParam row without an effect that ignores it.
    # The rows of one model agree but for 352005, which no map places.
    npcs = tables["NpcParam"].rows
    shy = {i for i, r in effects.items() if r["fakeTargetIgnoreUndead"]}
    deaf = {i: any(r[k] in shy for k in r if k.startswith("spEffectID")) for i, r in npcs.items()}
    lured = sorted({i // 100 for i, no in deaf.items() if not no and i != 352005})
    if any(deaf[i] for i in npcs if i // 100 in lured) or not any(deaf.values()):
        raise ValueError("the rows of one model differ in what draws them")
    return dict(schema=1, types=native["types"], lured=lured, decay=native["constants"]["range_decay_per_manager_tick"],
                armor_rate=native["constants"]["armor_rate"], forget_rate=native["constants"]["forget_frame_multiplier"],
                clips=clips, listeners=listeners, noses=noses, skipped=skipped, loud=sorted(loud), quiet=quiet, sources=src.manifest(), param_report=report)


def header(d: dict) -> str:
    def f(value) -> str:
        s = format(float(value), ".9g")
        return s + ("" if "." in s or "e" in s else ".0") + "f"

    def lines(items: list[str], width: int = 6) -> list[str]:
        return ["    " + "".join(items[i:i + width]) for i in range(0, len(items), width)]

    types = {t["id"]: t for t in d["types"]}
    out = ["// Generated from local DSR by dsconv.gameplay.hearing_tables.", "#pragma once", "#include <cstdint>",
           "namespace ds::gameplay::hearing_source {",
           "// Native noise types: metres and seconds. The range decays by kDecay per tick of the native manager.",
           "struct Type { float range,life; };",
           f"inline constexpr Type kTypes[{max(types) + 1}]={{" + ",".join("{%s,%s}" % (f(types[i]["base_range"]), f(types[i]["life"])) if i in types
                                                                             else "{0,0}" for i in range(max(types) + 1)) + "};",
           f"inline constexpr float kDecay={f(d['decay'])},kLoudArmor={f(d['armor_rate'])},kForgetSecondsPerFrame={f(d['forget_rate'])};",
           "// TAE 229 of the player's a00 clips: seconds of the clip during which it is heard. Weapon groups repeat them.",
           "struct Clip { uint16_t clip; uint8_t type; float start,end; };", "inline constexpr Clip kClips[]={",
           *lines([f"{{{c['clip']},{c['type']},{f(c['start'])},{f(c['end'])}}}," for c in d["clips"]], 5), "};",
           "// NpcThinkParam. action: goalAction_ToCaution (1 turns to the sound, 2 walks, 3 runs to it); cut and ear are",
           "// metres and centimetres, forget frames.",
           "struct Listener { uint32_t think; uint8_t action,cut; uint16_t ear,forget; };", "inline constexpr Listener kListeners[]={",
           *lines([f"{{{r['think']},{r['action']},{r['cut']},{r['ear']},{r['forget']}}}," for r in d["listeners"]]), "};",
           "// Who finds its target without seeing it: the smaller of nose_dist and BattleStartDist, metres.",
           "struct Nose { uint32_t think; uint16_t reach; };", "inline constexpr Nose kNoses[]={",
           *lines([f"{{{r['think']},{r['reach']}}}," for r in d["noses"]], 10), "};",
           "// Chest pieces whose material makes every noise louder.",
           "inline constexpr uint32_t kLoudArmorPieces[]={", *lines([f"{i}," for i in d["loud"]], 10), "};",
           "// Rings that take percent of every noise (SpEffectParam.hearingSearchEnemyCut).",
           "struct Quiet { uint32_t ring; uint8_t cut; };",
           "inline constexpr Quiet kQuietRings[]={" + ",".join(f"{{{q['ring']},{q['cut']}}}" for q in d["quiet"]) + "};",
           "// NpcParam rows / 100 of those an Alluring Skull draws (no SpEffect with fakeTargetIgnoreUndead).",
           "inline constexpr uint16_t kLured[]={", *lines([f"{i}," for i in d["lured"]], 20), "};",
           "} // namespace ds::gameplay::hearing_source", ""]
    return "\n".join(out)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--game-dir", type=Path, required=True)
    parser.add_argument("--header", type=Path, required=True)
    a = parser.parse_args()
    data = extract(a.game_dir)
    a.header.write_text(header(data))
    print(len(data["clips"]), "clips,", len(data["listeners"]), "listeners,", len(data["loud"]), "loud pieces,", data["quiet"], "skipped", data["skipped"])

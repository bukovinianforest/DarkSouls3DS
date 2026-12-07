"""Source-verified enemyCommon ESD animation actions, without a general ESD interpreter.

python -m dsconv.gameplay.npc_actions --game-dir /path/to/DSR
"""
from __future__ import annotations
import argparse
import ast
import json
import struct
from pathlib import Path

from .sources import Sources, binder_entry_name
from ..character import parse_tae_ds1
from ..gameparam import scan_gameparam, load_paramdefs


def extract(game: Path) -> dict:
    from soulstruct.containers import Binder
    from soulstruct.darksouls1r.ezstate.esd import ChrESD
    src = Sources.open(game)
    esd = ChrESD.from_path(src.path("chr/enemyCommon.esd.dcx"))
    def commands(items):
        for c in items:
            c.args = [bytes(a) for a in c.args]
    def condition(c):
        commands(c.pass_commands)
        for child in c.subconditions:
            condition(child)
    for state in esd.state_machines[1].values():
        commands(state.enter_commands + state.exit_commands + state.ongoing_commands)
        for c in state.conditions:
            condition(c)
    tree = ast.parse(esd.to_esp(1))
    states = {n.name: n for n in tree.body if isinstance(n, ast.ClassDef)}
    def method(state, name):
        return next(n for n in states[f"State_{state}"].body if isinstance(n, ast.FunctionDef) and n.name == name)
    def returns(node, target):
        return any(isinstance(n, ast.Return) and isinstance(n.value, ast.Name) and
                   n.value.id == f"State_{target}" for n in ast.walk(node))
    for state, clip in ((149, 3200), (150, 3210), (151, 3220)):
        calls = [n for n in ast.walk(method(state, "enter")) if isinstance(n, ast.Call) and
                 isinstance(n.func, ast.Name) and n.func.id == "ChangeGeneralAnim"]
        expected = {"anim_id": clip, "layer_index": 6, "blend": 0.1, "is_loop": 0}
        if len(calls) != 1 or {k.arg: ast.literal_eval(k.value) for k in calls[0].keywords} != expected:
            raise ValueError(f"enemyCommon state {state}: animation binding changed")
    startup = method(149, "test").body
    if ast.unparse(startup[-2].test) != "IsGeneralAnimEnd(0) and GetStateChangeType(154)" or not returns(startup[-2], 151):
        raise ValueError("enemyCommon: blocked heal transition differs")
    if ast.unparse(startup[-1].test) != "IsGeneralAnimEnd(0)" or not returns(startup[-1], 150):
        raise ValueError("enemyCommon: normal heal transition differs")
    for state in (150, 151):
        tail = method(state, "test").body[-1]
        if not isinstance(tail, ast.If) or ast.unparse(tail.test) != "IsGeneralAnimEnd(0)" or not returns(tail, 0):
            raise ValueError(f"enemyCommon state {state}: completion differs")
    if not any(isinstance(n, ast.If) and ast.unparse(n.test) == "GetAIActionType() == 3200" and returns(n, 149)
               for n in ast.walk(tree)):
        raise ValueError("AI action 3200 no longer enters state 149")
    bnd = Binder.from_path(src.path("chr/c2550.anibnd.dcx"))
    tae = parse_tae_ds1(bytes(next(e for e in bnd.entries if binder_entry_name(e).endswith(".tae")).data))
    effects = [(clip, e) for clip in (3200, 3210, 3220) for e in tae[clip] if e.type == 302]
    if len(effects) != 1 or effects[0][0] != 3210:
        raise ValueError("c2550 heal effect count/animation differs")
    event = effects[0][1]
    effect_id = struct.unpack_from("<i", event.params)[0]
    if effect_id != 5460 or abs(event.start - 1.5) > 1e-6:
        raise ValueError("c2550 heal effect or timestamp differs")
    src.path("param/GameParam/GameParam.parambnd.dcx")
    src.path("paramdef/paramdef.paramdefbnd.dcx")
    tables, _ = scan_gameparam(src.root)
    effect = tables["SpEffectParam"].rows[effect_id]
    required = {"changeHpRate": -40.0, "changeHpPoint": 0, "effectEndurance": 0.0,
                "motionInterval": 0.0, "maxHpRate": 1.0, "hpRecoverRate": 1.0, "stateInfo": 0}
    if any(effect[k] != v for k, v in required.items()):
        raise ValueError("SpEffect 5460 is no longer the verified instant 40%-max-HP effect")
    blocked = sorted(i for i, r in tables["SpEffectParam"].rows.items() if r["stateInfo"] == 154)
    if blocked != [3151]:
        raise ValueError("state 154 source effects changed")
    definition = next(d for d in load_paramdefs(src.root).values() if "SP_EFFECT" in d.param_type)
    hp_description = next(f.description for f in definition.fields.values() if f.name == "changeHpRate")
    return {"schema": 1, "model": "c2550", "goal": 255001, "request": 3200,
            "esd": {"machine": 1, "startup_state": 149, "success_state": 150, "blocked_state": 151,
                    "completion_state": 0, "blend": 0.1, "blocked_state_type": 154, "blocked_effect": 3151},
            "clips": {"startup": 3200, "success": 3210, "blocked": 3220},
            "event": {"type": 302, "effect": effect_id, "time": event.start, "end": event.end},
            "effect": {**required, "heal_fraction": -effect["changeHpRate"] / 100,
                       "paramdef_description": hp_description},
            "sources": src.manifest(),
            "limitations": ["No general SpEffect engine or dynamic 3151 application.",
                            "Native throw, layered-chain and ESD cancellation priority remain unsupported."]}


def header(data: dict) -> str:
    c, e, s = data["clips"], data["event"], data["esd"]
    return """// Generated by dsconv.gameplay.npc_actions; do not edit values by hand.
#pragma once
#include "npc_action.h"
namespace ds::gameplay::npc_action_source {
inline constexpr NpcActionProfile kHeavyHeal{%d,%d,%d,%d,%d,%.9gf,%.9gf,%.9gf};
inline constexpr uint32_t kHealBlockedEffect=%d;
} // namespace ds::gameplay::npc_action_source
""" % (data["request"], c["startup"], c["success"], c["blocked"], e["effect"],
       e["time"], data["effect"]["heal_fraction"], s["blend"], s["blocked_effect"])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game-dir", type=Path, required=True)
    parser.add_argument("--json", type=Path, default=Path("data/gameplay/asylum/npc_actions.json"))
    parser.add_argument("--header", type=Path, default=Path("src/gameplay/ai/npc_action_source_tables.h"))
    args = parser.parse_args()
    data = extract(args.game_dir)
    for path, text in ((args.json, json.dumps(data, ensure_ascii=False, indent=2, sort_keys=True) + "\n"),
                       (args.header, header(data))):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
    print(f"Verified enemyCommon 149 -> 150/151; clip 3210 effect 5460 at {data['event']['time']}s")


if __name__ == "__main__":
    main()

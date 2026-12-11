"""Characters of a map (MSB) with their NpcParam, NpcThinkParam and CharaInitParam rows, the AI
script names, and attack windows from the TAE.

Reuses: `coords` for runtime positions, `gameparam.npc_display_mask` for the equipment mask,
`character.parse_tae_ds1` for the TAE, and the BehaviorParam lookup rule of `combat_data`
(rows whose own `variationId` equals the NpcParam behaviorVariationId; a TAE type-1 event names a row
by its behaviorJudgeId, event i32[2]).
"""
from __future__ import annotations

import struct

from .. import coords
from ..character import _anim_id, parse_tae_ds1
from ..gameparam import npc_display_mask
from .sources import Sources, binder_entry_name

NPC_FIELDS = ("hp", "stamina", "getSoul", "teamType", "behaviorVariationId", "humanityLotId", "itemLotId_1",
              "itemLotId_2", "itemLotId_3", "itemLotId_4", "itemLotId_5", "itemLotId_6", "nameId", "hitRadius",
              "hitHeight", "weight", "turnVellocity", "spEffectID0", "spEffectID1", "spEffectID2", "spEffectID3",
              "spEffectID4", "spEffectID5", "spEffectID6", "spEffectID7")
THINK_FIELDS = ("logicId", "battleGoalID", "nearDist", "midDist", "farDist", "outDist", "eye_dist", "ear_dist",
                "nose_dist", "eye_angX", "eye_angY", "BattleStartDist", "maxBackhomeDist", "backhomeDist",
                "backhomeBattleDist", "SightTargetForgetTime", "SoundTargetForgetTime", "disablePathMove",
                "enableNaviFlg_Ladder", "enableNaviFlg_Door", "enableNaviFlg_Hole")
INIT_EQUIP = ("equip_Wep_Right", "equip_Subwep_Right", "equip_Wep_Left", "equip_Subwep_Left", "equip_Helm",
              "equip_Armer", "equip_Gaunt", "equip_Leg", "equip_Arrow", "equip_Bolt", "equip_SubArrow",
              "equip_SubBolt", "equip_Accessory01", "equip_Accessory02", "equip_Accessory03", "equip_Accessory04")
INIT_STATS = ("soulLv", "baseVit", "baseWil", "baseEnd", "baseStr", "baseDex", "baseMag", "baseFai", "baseLuc",
              "baseDurability", "npcPlayerType", "npcPlayerDrawType")
TAE_BULLET = 2                       # TAE event type BulletBehavior: i32 dummy poly, i32, i32 behaviorJudgeId (verified c5350)
TAE_ATTACK = 1                       # TAE event type of an attack behaviour (behaviorJudgeId at i32[2])
LUA_50_MAGIC = b"\x1bLuaP"           # compiled Lua 5.0 chunk


def _r(v, n=3):
    return round(float(v), n)


def character_placements(msb) -> list[dict]:
    out = []
    for c in msb.characters:
        t = [float(v) for v in c.translate]
        rt = coords.game_point_to_runtime(t)
        out.append({
            "msb_part": c.name, "entity": c.entity_id if c.entity_id > 0 else None,
            "model": c.model.name if c.model else None,
            "npc_param": c.character_id, "think_param": c.ai_id, "talk_id": c.talk_id or None,
            "chara_init": c.player_id if c.player_id > 0 else None, "platoon": c.platoon_id or None,
            "default_animation": c.default_animation if c.default_animation >= 0 else None,
            "damage_animation": c.damage_animation if c.damage_animation >= 0 else None,
            "patrol_regions": [r.name for r in (c.patrol_regions or []) if r is not None],
            "draw_parent": c.draw_parent.name if c.draw_parent else None,
            "position_msb": [_r(v) for v in t], "yaw_msb_deg": _r(c.rotate.y, 2),
            "position_runtime": [_r(v) for v in rt], "yaw_runtime_rad": _r(coords.game_yaw_to_runtime(c.rotate.y), 5),
        })
    return out


def npc_facts(tables: dict, npc_id: int) -> dict | None:
    r = tables["NpcParam"].rows.get(npc_id)
    if r is None:
        return None
    d = {k: r[k] for k in NPC_FIELDS if k in r}
    d["item_lots"] = [d.pop(f"itemLotId_{i}") for i in range(1, 7)]
    d["item_lots"] = [x for x in d["item_lots"] if x > 0]
    d["sp_effects"] = [x for x in (d.pop(f"spEffectID{i}") for i in range(8)) if x > 0]
    d["display_mask"] = npc_display_mask(r)
    return {k: (_r(v, 4) if isinstance(v, float) else v) for k, v in d.items()}


def think_facts(tables: dict, think_id: int) -> dict | None:
    r = tables["NpcThinkParam"].rows.get(think_id)
    return None if r is None else {k: (_r(r[k], 4) if isinstance(r[k], float) else r[k]) for k in THINK_FIELDS if k in r}


def chara_init_facts(tables: dict, init_id: int) -> dict | None:
    r = tables["CharaInitParam"].rows.get(init_id)
    if r is None:
        return None
    return {"equipment": {k: r[k] for k in INIT_EQUIP if r.get(k, -1) not in (-1, 0)},
            "stats": {k: r[k] for k in INIT_STATS if k in r}}


def ai_scripts(src: Sources, map_id: str) -> dict[int, dict]:
    """{battle goal id: entry} of the map's luabnd. Detailed bytecode/decompilation and runtime pack
    are exported separately by dsconv.ai_scripts; this source-table view keeps binding identities."""
    from soulstruct.containers import Binder
    rel = f"script/{map_id}.luabnd.dcx"
    out = {}
    for e in Binder.from_path(src.path(rel)).entries:
        name = binder_entry_name(e)
        if name.endswith("_battle.lua"):
            data = bytes(e.data)
            out[int(name.split("_")[0])] = {"file": rel, "entry": name, "bytes": len(data),
                                            "format": "Lua 5.0 bytecode" if data.startswith(LUA_50_MAGIC) else "unknown"}
    return out


def tae_attack_windows(src: Sources, model: str, tables: dict, behavior_variation: int) -> dict:
    """{animation id: [{start, end, judge, behavior_param, ref_type, ref_id}]} of TAE type-1 events, and
    the animation ids that have a clip in the anibnd."""
    from soulstruct.containers import Binder
    rel = f"chr/{model}.anibnd.dcx"
    anibnd = Binder.from_path(src.path(rel))
    tae_entry = next(e for e in anibnd.entries if binder_entry_name(e).lower().endswith(".tae"))
    tae = parse_tae_ds1(bytes(tae_entry.data))
    clips = sorted({a for a in (_anim_id(binder_entry_name(e)) for e in anibnd.entries
                                if binder_entry_name(e).lower().endswith(".hkx")) if a is not None})
    behaviours = {int(r["behaviorJudgeId"]): (rid, r) for rid, r in tables["BehaviorParam"].rows.items()
                  if int(r["variationId"]) == behavior_variation}
    windows = {}
    for anim, events in sorted(tae.items()):
        for ev in events:
            if ev.type != TAE_ATTACK or len(ev.params) < 12:
                continue
            judge = struct.unpack_from("<3i", ev.params)[2]
            rid, row = behaviours.get(judge, (None, None))
            windows.setdefault(anim, []).append({
                "start_s": _r(ev.start, 4), "end_s": _r(ev.end, 4), "behavior_judge": judge,
                "behavior_param": rid, "ref_type": int(row["refType"]) if row else None,
                "ref_id": int(row["refId"]) if row else None})
    return {"file": rel, "tae_entry": binder_entry_name(tae_entry), "tae_animations": sorted(tae),
            "clips": clips, "attack_windows": windows}


def tae_bullet_windows(src: Sources, model: str, tables: dict, behavior_variation: int) -> dict:
    """{animation id: [{start_s, end_s, dummy, behavior_judge, behavior_param, ref_type, ref_id}]} of TAE
    type-2 (BulletBehavior) events; the judge names a BehaviorParam row of the variation like type 1."""
    from soulstruct.containers import Binder
    anibnd = Binder.from_path(src.path(f"chr/{model}.anibnd.dcx"))
    tae_entry = next(e for e in anibnd.entries if binder_entry_name(e).lower().endswith(".tae"))
    tae = parse_tae_ds1(bytes(tae_entry.data))
    behaviours = {int(r["behaviorJudgeId"]): (rid, r) for rid, r in tables["BehaviorParam"].rows.items()
                  if int(r["variationId"]) == behavior_variation}
    windows = {}
    for anim, events in sorted(tae.items()):
        for ev in events:
            if ev.type != TAE_BULLET or len(ev.params) < 12:
                continue
            dummy, _, judge = struct.unpack_from("<3i", ev.params)
            rid, row = behaviours.get(judge, (None, None))
            windows.setdefault(anim, []).append({
                "start_s": _r(ev.start, 4), "end_s": _r(ev.end, 4), "dummy": dummy, "behavior_judge": judge,
                "behavior_param": rid, "ref_type": int(row["refType"]) if row else None,
                "ref_id": int(row["refId"]) if row else None})
    return windows

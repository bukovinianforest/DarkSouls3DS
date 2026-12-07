"""Undead Asylum progression graph: areas, connections and progression nodes.

Every node and connection lists the evidence it rests on (an event instruction, a talk state command,
an MSB entry or a param row); `build_progression` looks each one up and stops with `ExtractionError`
when it is not in the files. What the files cannot say is labelled:

- the area layout (which room connects to which, through which door or fog) is INFERRED from entity
  positions, the developer names of regions and the event logic; the map geometry is not analysed;
- node effects that rely on an engine rule (an event's own flag, lot chains, MSB ObjAct flags) name
  the rule (`asylum.RULES`).

Graph semantics (what `validate.py` checks): a node can fire when the player can reach its area and
its conditions hold (flags on / off, items held); firing applies `sets` / `clears`, awards
`reward_lots` (each lot of a chain once, skipped when its item flag is on) and makes a non-repeatable
node unavailable (its `once_flag`, or remembered as fired). Region triggers are modelled as choices:
the player may avoid a region, which over-approximates what the game allows.
"""
from __future__ import annotations

from . import dialogue_data as D  # noqa: F401  (documented dependency of the talk evidence)
from . import event_data as E
from . import item_data as I
from .asylum import (ASYLUM_DEMON, EXIT_FLAG, HOLLOW_OSCAR, MAP, OSCAR, STRAY_DEMON, Context, ExtractionError,
                     entity_record, need, need_esd, obj_act_of, prov, s_esd, s_ev, s_msb, s_param)

SEMANTICS = (
    "The player is in one area at a time and moves along edges whose conditions hold (flags_on all on, "
    "flags_off all off, items all held, and one `requires_any` group when given). A node is available in its "
    "`area` (or any of `areas`; none: anywhere) when its conditions hold and, unless repeatable, it has not fired "
    "and its `once_flag` is off. Firing applies `sets` then `clears`, awards `reward_lots` (each row of a lot "
    "chain once, skipped while its item flag is on, which the award sets) and moves the respawn point to "
    "`respawn_at`. A `forced` node fires as soon as it is available where the player is (region and load "
    "triggers); other nodes are the player's choice. Dying returns the player to the respawn point and applies "
    "the `map_load` nodes; a `rest` node does the same at its bonfire. Items are not consumed (UNKNOWN for keys "
    "in these files). After the goal the search continues at the goal's area so that return-visit nodes are "
    "checked; the trip back from Firelink Shrine is outside this map.")
OSCAR_ALIVE = [1073, 1061, 1062, 1074]   # t181602 state 6 talk gate: all off
OSCAR_RANGE = (1060, 1074)               # DisableFlagRange in 11810520 / 531 / 532


def _range_except(keep: int) -> list[int]:
    return [f for f in range(OSCAR_RANGE[0], OSCAR_RANGE[1] + 1) if f != keep]


# --------------------------------------------------------------------------------------------
# Areas and connections (INFERRED layout)

AREAS = {  # id: (anchor entities, note)
    "cell": ([1812100, 1811600, 1811103], "start cell (game start region 1812100, cell key corpse 1811600)"),
    "cell_corridor": ([1811100, 1811101, 1811102, 1811140], "cell row; ladder 1811140 up to the courtyard"),
    "courtyard": ([1811960, 1812021], "first bonfire 1811960; outer side of the inner-lock door"),
    "hall": ([1812996, 1812990, 1811111, 1811110, 1811115, ASYLUM_DEMON, 1812400], "boss hall (ground floor)"),
    "east_wing": ([1811961, 1813120], "escape route behind side door 1811115; second bonfire 1811961"),
    "upper_east": ([1812600], "upper floor before the CP1 light wall 1811700"),
    "oscar_stairs": ([1812601, 1812120, 1812121, 1812020, 1811215, 1811106], "after the CP1 light wall: rolling-ball stairs, "
                     "inner side of the inner-lock door 1811105, F2 East door 1811106"),
    "oscar_cell": ([OSCAR, 1811210], "Oscar's cell behind the breakable wall 1811210"),
    "upper_west": ([1812998], "upper floor behind the F2 East door, before the boss fog 1811990"),
    "balcony": ([1812350, 1812997], "balcony over the hall (boss fog side)"),
    "exit_corridor": ([1812200, 6450], "behind the big door 1811110"),
    "cliff": ([1812000, 1812001], "cliff edge exit region 1812000 and crow nest 1812001"),
    "basement": ([1812890, 1812896, STRAY_DEMON], "under the hall floor (return visit)"),
}
START_AREA = "cell"

# (id, from, to, two_way, via entity, requires, requires_any, evidence, note)
EDGES = [
    ("cell_door", "cell", "cell_corridor", True, 1811103, {"flags_on": [11810103]}, None,
     [("ev", 11810100, 3, "EnableFlag", {"flag": 11810103})], "cell door 1811103 open"),
    ("ladder_1811140", "cell_corridor", "courtyard", True, 1811140, {}, None,
     [("ev", 0, None, "RegisterLadder", {"obj": 1811140})], "ladder"),
    ("front_gate", "courtyard", "hall", True, 1811111, {}, [{"flags_on": [11810112]}, {"flags_on": [16]}],
     [("ev", 11810111, None, "EnableFlag", {"flag": 11810112}), ("ev", 11810311, None, "DisableFlag", {"flag": 11810112}),
      ("ev", 11810001, None, "ForceAnimation", {"entity": 1811111, "animation_id": 1})],
     "front gate open: opened by the player (11810112) until the first encounter closes it; opened again by the boss defeat"),
    ("side_door_open", "hall", "east_wing", True, 1811115, {"flags_on": [11810311], "flags_off": [11810312]}, None,
     [("ev", 11810311, None, "ForceAnimation", {"entity": 1811115, "animation_id": 1}),
      ("ev", 11810312, None, "ForceAnimation", {"entity": 1811115, "animation_id": 3})],
     "side door 1811115: opened when the first encounter starts, closed by the escape"),
    ("side_door_after_boss", "hall", "east_wing", True, 1811115, {"flags_on": [16, 11810312]}, None,
     [("ev", 11810001, None, "ForceAnimation", {"entity": 1811115, "animation_id": 1})], "side door reopened by the defeat after an escape"),
    ("east_stairs", "east_wing", "upper_east", True, None, {}, None, [], "stairs (layout only)"),
    ("light_wall_cp1", "upper_east", "oscar_stairs", True, 1811700, {"flags_on": [11810090]}, None,
     [("ev", 11810090, 0, "DisableObject", {"obj": 1811700})], "CP1 light wall passed (slot flag 11810090)"),
    ("oscar_wall", "oscar_stairs", "oscar_cell", True, 1811210, {"flags_on": [11810201]}, None,
     [("ev", 11810200, 1, "ObjectDestroyed", {"obj": 1811210})], "wall 1811210 destroyed (slot flag 11810201)"),
    ("inner_lock_door", "oscar_stairs", "courtyard", True, 1811105, {"flags_on": [11810105]}, None,
     [("ev", 11810100, 5, "EnableFlag", {"flag": 11810105})], "inner-lock door 1811105 open"),
    ("f2_east_door", "oscar_stairs", "upper_west", True, 1811106, {"flags_on": [11810106]}, None,
     [("ev", 11810100, 6, "EnableFlag", {"flag": 11810106})], "F2 East door 1811106 open"),
    ("boss_fog_in", "upper_west", "balcony", False, 1811990, {}, None,
     [("ev", 11815390, None, "ActionButton", {"anchor_entity": 1812998})], "through the boss fog (action button 10010403)"),
    ("boss_fog_out", "balcony", "upper_west", False, 1811990, {}, [{"flags_on": [16]}, {"flags_off": [11810314]}],
     [("ev", 11810310, None, "EnableObject", {"obj": 1811990}), ("ev", 11810001, None, "DisableObject", {"obj": 1811990})],
     "back through the fog position: only when there is no fog (before the entrance, or after the defeat)"),
    ("balcony_drop", "balcony", "hall", False, None, {}, None, [], "drop from the balcony (layout only)"),
    ("exit_door", "hall", "exit_corridor", True, 1811110, {"flags_on": [11810110]}, None,
     [("ev", 11810110, None, "EnableFlag", {"flag": 11810110})], "big door 1811110 open"),
    ("to_cliff", "exit_corridor", "cliff", True, None, {}, None, [], "corridor to the cliff (layout only)"),
    ("floor_collapse", "hall", "basement", False, 1811200, {"flags_on": [11810220]}, None,
     [("ev", 11810220, None, "EnableFlag", {"flag": 11810220})], "hall floor collapsed (return visit)"),
    ("ladder_1811141", "basement", "courtyard", True, 1811141, {"flags_on": [11810900]}, None,
     [("ev", 11810900, None, "RegisterLadder", {"obj": 1811141})],
     "ladder registered after the Stray Demon dies; its top end is a reading of the ladder position (INFERRED)"),
]


# --------------------------------------------------------------------------------------------
# Nodes

def N(nid, kind, area, label, evidence, *, requires=None, requires_any=None, sets=(), clears=(), reward_lots=(),
      objects=(), once_flag=None, repeatable=False, required=False, phase="first_visit", goal=False, areas=None,
      trigger=None, assumptions=(), rule=None, forced=False, respawn_at=None):
    return {"id": nid, "kind": kind, "area": area, "areas": areas, "label": label, "phase": phase,
            "required": required, "goal": goal, "forced": forced, "respawn_at": respawn_at,
            "trigger": trigger, "requires": requires or {},
            "requires_any": requires_any or [], "sets": list(sets), "clears": list(clears),
            "reward_lots": list(reward_lots), "objects": list(objects), "once_flag": once_flag,
            "repeatable": repeatable, "_evidence": evidence, "_assumptions": list(assumptions), "_rule": rule}


REST_ASSUMPTIONS = ["RegisterBonfire's bonfire_flag is INFERRED to record the lit state (engine behaviour)",
                    "resting sets the respawn point to the bonfire and reloads the map events like a death "
                    "(engine behaviour, INFERRED)"]


def obj(entity, aspect, value, when=None):
    """Object or character state a node leaves behind: aspect is animation / enabled / activation / obj_act /
    destroyed / alive / position."""
    d = {"entity": entity, "aspect": aspect, "value": value}
    if when:
        d["when"] = when
    return d


NODES = [
    N("opening_cutscene", "cutscene", "cell", "CONFIRMED",
      [("ev", 0, None, "PlayCutscene", {"cutscene_id": 180101}), ("ev", 0, None, "EnableFlag", {"flag": 11810002}),
       ("ev", 0, None, "SetRespawnPoint", {"respawn_point": 1812900})],
      requires={"flags_off": [11810002]}, sets=[11810002], once_flag=11810002, required=True, forced=True,
      respawn_at="cell", trigger={"type": "map_load", "condition": "inside UNDEAD_ASYLUM and 11810002 off; moves the player to region 1812011"}),
    N("pick_dungeon_cell_key", "pickup", "cell", "CONFIRMED", [("treasure", 1811600, 1810000)],
      requires={"flags_off": [EXIT_FLAG]}, reward_lots=[1810000], once_flag=51810000, required=True,
      trigger={"type": "treasure", "object": 1811600},
      assumptions=["the corpse object 1811600 is disabled once 11810000 is on (event 11810350)"]),
    N("open_cell_door", "obj_act", "cell", "CONFIRMED",
      [("ev", 11810100, 3, "ObjectActivated", {}), ("ev", 11810100, 3, "EnableFlag", {"flag": 11810103}), ("objact", 1811103)],
      requires={"items": [["goods", 2010]]}, sets=[11810103], once_flag=11810103, required=True,
      objects=[obj(1811103, "obj_act", "done")], trigger={"type": "obj_act", "object": 1811103, "obj_act_id": 11810103},
      assumptions=["the ObjActParam 8540 pass flag 11810100 is not modelled: it belongs to door 1811100, whose "
                   "activation the constructor disables"]),
    N("rest_bonfire_courtyard", "rest", "courtyard", "INFERRED", [("ev", 0, None, "RegisterBonfire", {"obj": 1811960})],
      sets=[11810992], repeatable=True, respawn_at="courtyard", trigger={"type": "bonfire", "object": 1811960},
      assumptions=REST_ASSUMPTIONS),
    N("open_front_gate", "obj_act", "courtyard", "CONFIRMED",
      [("ev", 11810111, None, "ObjectActivated", {"obj_act_id": 11810111}), ("ev", 11810111, None, "EnableFlag", {"flag": 11810112}),
       ("objact", 1811111)],
      requires={"flags_off": [11810112, 16, 11810312, 61810105]}, sets=[11810112], repeatable=True,
      objects=[obj(1811111, "obj_act", "done")], trigger={"type": "obj_act", "object": 1811111, "obj_act_id": 11810111},
      assumptions=["activation is off after the escape (11810312 disables it), with 61810105 or 16 (constructor)"]),
    N("first_encounter", "boss_trigger", "hall", "CONFIRMED",
      [("ev", 11810311, None, "CharacterInsideRegion", {"region": 1812996}), ("ev", 11810311, None, "EnableFlag", {"flag": 11810315}),
       ("ev", 11810311, None, "DisableFlag", {"flag": 11810112}), ("ev", 11810310, None, "EnableFlag", {"flag": 11810314}),
       ("ev", 11810310, None, "ForceAnimation", {"entity": ASYLUM_DEMON, "animation_id": 9060})],
      requires={"flags_off": [16, 11810315, 11810311]}, sets=[11810311, 11810315, 11810314], clears=[11810112],
      once_flag=11810311, required=True, rule="event_flag", forced=True,
      objects=[obj(1811111, "animation", 3), obj(1811115, "animation", 1), obj(1811990, "enabled", True), obj(ASYLUM_DEMON, "animation", 9060)],
      trigger={"type": "region", "region": 1812996}),
    N("reload_before_escape", "map_load", None, "CONFIRMED",
      [("ev", 0, None, "DisableFlag", {"flag": 11810310}), ("ev", 0, None, "DisableFlag", {"flag": 11810314})],
      requires={"flags_off": [11810312], "flags_on": [11810314]}, clears=[11810310, 11810314], repeatable=True,
      trigger={"type": "map_load", "condition": "death or reload while 11810312 is off"},
      assumptions=["the boss entrance (11810310) replays after a reload before the escape; 11810311 does not "
                   "(its own flag stays on)"]),
    N("escape_first_encounter", "boss_trigger", "east_wing", "CONFIRMED",
      [("ev", 11810312, None, "PlayerStandingOnCollision", {"collision": 1813120}),
       ("ev", 11810312, None, "EnableFlag", {"flag": 11810312}), ("ev", 11810312, None, "DisableFlag", {"flag": 11810315}),
       ("ev", 11810312, None, "SetRespawnPoint", {"respawn_point": 1812961})],
      requires={"flags_on": [11810315], "flags_off": [16]}, sets=[11810312], clears=[11810315], once_flag=11810312,
      required=True, forced=True, respawn_at="east_wing", objects=[obj(1811115, "animation", 3), obj(1811111, "activation", "off")],
      trigger={"type": "collision", "collision": 1813120}),
    N("defeat_asylum_demon_first_encounter", "boss", "hall", "CONFIRMED",
      [("ev", 11810300, None, "FlagDisabled", {"flag": 11810090}), ("ev", 11810300, None, "EnableFlag", {"flag": 50001660}),
       ("ev", 11810300, None, "DisableFlag", {"flag": 50000081}), ("ev", 11810300, None, "DisableFlag", {"flag": 50001661}),
       ("ev", 11810001, None, "EnableFlag", {"flag": 16}), ("common", 970, 21, "AwardItemLot", {"item_lot": 2660})],
      requires={"flags_off": [16, 11810090], "flags_on": [11810311]}, sets=[16, 50001660], clears=[50000081, 50001661],
      reward_lots=[2660, 9000], once_flag=16, rule="lot_chain",
      objects=[obj(1811111, "animation", 1), obj(1811990, "enabled", False), obj(1811111, "activation", "off")],
      trigger={"type": "boss_defeat", "character": ASYLUM_DEMON},
      assumptions=["defeat before the CP1 light wall was passed (11810090 off)"]),
    N("rest_bonfire_east", "rest", "east_wing", "INFERRED", [("ev", 0, None, "RegisterBonfire", {"obj": 1811961})],
      sets=[11810984], repeatable=True, respawn_at="east_wing", trigger={"type": "bonfire", "object": 1811961},
      assumptions=REST_ASSUMPTIONS),
    N("pass_light_wall_cp1", "fog", "upper_east", "CONFIRMED",
      [("ev", 11810090, 0, "ActionButton", {"prompt_text": 10010403}), ("ev", 11810090, 0, "DisableObject", {"obj": 1811700})],
      sets=[11810090], once_flag=11810090, required=True, rule="event_flag", objects=[obj(1811700, "enabled", False)],
      trigger={"type": "action_button", "regions": [1812600, 1812601], "object": 1811700}),
    N("rolling_ball", "trap", "oscar_stairs", "CONFIRMED",
      [("ev", 11810211, None, "CharacterInsideRegion", {"region": 1812120}), ("ev", 11810211, None, "CreateHazard", {"obj": 1811215})],
      sets=[11810211], once_flag=11810211, rule="event_flag", forced=True, objects=[obj(1811215, "enabled", False), obj(1811216, "enabled", True)],
      trigger={"type": "region", "region": 1812120}),
    N("break_oscar_wall", "breakable", "oscar_stairs", "INFERRED", [("ev", 11810200, 1, "ObjectDestroyed", {"obj": 1811210})],
      sets=[11810201], once_flag=11810201, required=True, rule="slot_flag",
      objects=[obj(1811210, "enabled", False), obj(1811211, "destroyed", True)], trigger={"type": "object_destroyed", "object": 1811210},
      assumptions=["what destroys wall 1811210 (the rolling ball or the player) is not stated; event 11810200 only "
                   "waits for ObjectDestroyed", "slot flag 11810201 is on once the event ends (event_flag rule)"]),
    N("oscar_first_talk", "talk", "oscar_cell", "CONFIRMED",
      [("esd", 10, "TalkToPlayer", {"talk_param_id": 12000000}), ("esd", 11, "SetFlagState", {"flag": 71810050})],
      requires={"flags_off": [71810050] + OSCAR_ALIVE}, sets=[71810050], once_flag=71810050,
      trigger={"type": "talk", "character": OSCAR, "talk_states": [10, 11, 20]}),
    N("oscar_accept", "talk", "oscar_cell", "CONFIRMED",
      [("esd", 20, "OpenGenericDialog", {"text_id": 10020040}), ("esd", 19, "SetFlagState", {"flag": 71810051}),
       ("esd", 21, "TalkToPlayer", {"talk_param_id": 12000100}), ("esd", 18, "SetFlagState", {"flag": 11810590}),
       ("common", 911, 8, "AwardItemLot", {"item_lot": 1082})],
      requires={"flags_on": [71810050], "flags_off": [71810051, 71810052] + OSCAR_ALIVE}, sets=[71810051, 11810590],
      reward_lots=[1082], once_flag=11810590,
      trigger={"type": "talk", "character": OSCAR, "talk_states": [20, 19, 21, 18], "dialog_button": 1}),
    N("oscar_second_gift", "talk", "oscar_cell", "CONFIRMED",
      [("esd", 14, "TalkToPlayer", {"talk_param_id": 12000120}), ("esd", 27, "SetFlagState", {"flag": 11810591}),
       ("common", 911, 9, "AwardItemLot", {"item_lot": 1080})],
      requires={"flags_on": [11810590], "flags_off": [11810591] + OSCAR_ALIVE}, sets=[11810591], reward_lots=[1080],
      once_flag=11810591, rule="lot_chain",
      trigger={"type": "talk", "character": OSCAR, "talk_states": [14, 27],
               "condition": "follows oscar_accept in the same conversation when the item menu closes within 5 m"}),
    N("oscar_farewell", "talk", "oscar_cell", "CONFIRMED",
      [("esd", 28, "TalkToPlayer", {"talk_param_id": 12000140}), ("esd", 24, "SetFlagState", {"flag": 71810053})],
      requires={"flags_on": [11810591], "flags_off": [71810053] + OSCAR_ALIVE}, sets=[71810053], once_flag=71810053,
      trigger={"type": "talk", "character": OSCAR, "talk_states": [28, 24]}),
    N("oscar_refuse", "talk", "oscar_cell", "CONFIRMED",
      [("esd", 22, "SetFlagState", {"flag": 71810052}), ("esd", 22, "SetFlagState", {"flag": 11810592}),
       ("esd", 23, "TalkToPlayer", {"talk_param_id": 12000200})],
      requires={"flags_on": [71810050], "flags_off": [71810051, 71810052] + OSCAR_ALIVE}, sets=[71810052, 11810592],
      once_flag=11810592, trigger={"type": "talk", "character": OSCAR, "talk_states": [20, 22, 23], "dialog_button": [0, 2]}),
    N("oscar_scripted_death", "npc_death", None, "CONFIRMED",
      [("ev", 11810530, 0, "Kill", {"character": OSCAR}), ("ev", 11810530, 0, "FlagEnabled", {"flag": 1060}),
       ("ev", 11810530, 0, "CharacterInsideRegion", {"region": 1812121}),
       ("ev", 11810530, 0, "CharacterInsideRegion", {"region": 1812990}), ("ev", 11810520, 0, "EnableFlag", {"flag": 1073})],
      areas=["oscar_stairs", "hall"], requires={"flags_on": [1060]},
      requires_any=[{"flags_on": [11810590]}, {"flags_on": [11810591]}, {"flags_on": [11810592]}],
      sets=[1073, 11810530, 11810520], clears=_range_except(1073), once_flag=11810530, rule="event_flag", forced=True,
      objects=[obj(OSCAR, "alive", False)], trigger={"type": "region", "regions": [1812121, 1812990]}),
    N("kill_oscar", "npc_death", "oscar_cell", "CONFIRMED",
      [("ev", 11810520, 0, "HealthRatio", {"character": OSCAR}), ("ev", 11810520, 0, "EnableFlag", {"flag": 1073})],
      requires={"flags_off": OSCAR_ALIVE}, sets=[1073, 11810520], clears=_range_except(1073), once_flag=11810520,
      rule="slot_flag", objects=[obj(OSCAR, "alive", False)], trigger={"type": "health_zero", "character": OSCAR}),
    N("loot_oscar_corpse", "pickup", "oscar_cell", "INFERRED",
      [("param", "NpcParam", 6020, "itemLotId_1", 6020), ("ev", 11810520, 0, "DropMandatoryTreasure", {"character": OSCAR})],
      requires={"flags_on": [1073]}, reward_lots=[6020], rule="lot_chain", trigger={"type": "corpse", "character": OSCAR},
      assumptions=["the NpcParam item lot drops where Oscar dies (engine behaviour); later loads call "
                   "DropMandatoryTreasure(6023)", "Oscar dies in his cell (he does not move in these files)"]),
    N("open_inner_lock_door", "obj_act", "oscar_stairs", "CONFIRMED",
      [("ev", 11810100, 5, "ObjectActivated", {}), ("ev", 11810100, 5, "EnableFlag", {"flag": 11810105}),
       ("ev", 11810120, None, "AddSpecialEffect", {"special_effect": 4150}), ("objact", 1811105)],
      sets=[11810105, 61810105], once_flag=11810105, rule="event_flag", objects=[obj(1811105, "obj_act", "done")],
      trigger={"type": "obj_act", "object": 1811105, "obj_act_id": 11810105,
               "condition": "SpEffect 4150 from region 1812020 (inside), or 1812021 once 11810105 is on"},
      assumptions=["61810105 is the MSB ObjAct flag of door 1811105, INFERRED to be set by the engine when the action "
                   "completes"]),
    N("open_f2_east_door", "obj_act", "oscar_stairs", "CONFIRMED",
      [("ev", 11810100, 6, "ObjectActivated", {}), ("ev", 11810100, 6, "EnableFlag", {"flag": 11810106}), ("objact", 1811106)],
      requires={"items": [["goods", 2012]]}, sets=[11810106], once_flag=11810106, required=True,
      objects=[obj(1811106, "obj_act", "done")], trigger={"type": "obj_act", "object": 1811106, "obj_act_id": 11810106}),
    N("enter_boss_fog", "fog", "upper_west", "CONFIRMED",
      [("ev", 11815390, None, "ActionButton", {"prompt_text": 10010403, "anchor_entity": 1812998}),
       ("ev", 11815390, None, "Move", {"destination": 1812301})],
      requires={"flags_off": [16]}, repeatable=True,
      objects=[obj(1811115, "animation", 3), obj(1811111, "animation", 3, {"flags_on": [11810112]}), obj(ASYLUM_DEMON, "position", "region 1812301")],
      trigger={"type": "action_button", "region": 1812998, "object": 1811990}),
    N("defeat_asylum_demon", "boss", "hall", "CONFIRMED",
      [("ev", 11810001, None, "CharacterDead", {}), ("ev", 11810001, None, "EnableFlag", {"flag": 16}),
       ("ev", 11810001, None, "KillBoss", {"game_area_param_id": ASYLUM_DEMON}),
       ("common", 970, 21, "AwardItemLot", {"item_lot": 2660}), ("common", 970, 21, "AwardItemLot", {"item_lot": 9000})],
      requires={"flags_off": [16], "flags_on": [11810090]}, sets=[16], reward_lots=[2660, 9000], once_flag=16, required=True,
      rule="lot_chain",
      objects=[obj(1811111, "animation", 1), obj(1811115, "animation", 1, {"flags_on": [11810312]}), obj(1811990, "enabled", False),
               obj(1811111, "activation", "off")],
      trigger={"type": "boss_defeat", "character": ASYLUM_DEMON}),
    N("open_exit_door", "obj_act", "hall", "CONFIRMED",
      [("ev", 11810110, None, "ObjectActivated", {"obj_act_id": 11810110}), ("ev", 11810110, None, "EnableFlag", {"flag": 11810110}),
       ("objact", 1811110)],
      requires={"items": [["goods", 2011]]}, sets=[11810110], once_flag=11810110, required=True,
      objects=[obj(1811110, "obj_act", "done")], trigger={"type": "obj_act", "object": 1811110, "obj_act_id": 11810110}),
    N("exit_to_firelink", "exit", "cliff", "CONFIRMED",
      [("ev", EXIT_FLAG, None, "CharacterInsideRegion", {"region": 1812000}),
       ("ev", EXIT_FLAG, None, "PlayCutscene", {"cutscene_id": 180125}), ("ev", EXIT_FLAG, None, "EnableFlag", {"flag": EXIT_FLAG})],
      requires={"flags_off": [EXIT_FLAG]}, sets=[EXIT_FLAG], once_flag=EXIT_FLAG, required=True, goal=True, forced=True,
      trigger={"type": "region", "region": 1812000}),
    # return visit (after 11810000; travelling back from Firelink Shrine is outside this map)
    N("pick_peculiar_doll", "pickup", "cell", "CONFIRMED",
      [("treasure", 1811650, 1810080), ("ev", 11810350, None, "EnableTreasure", {"obj": 1811650})],
      requires={"flags_on": [EXIT_FLAG]}, reward_lots=[1810080], once_flag=51810080, phase="return_visit",
      trigger={"type": "treasure", "object": 1811650}),
    N("hollow_oscar_appears", "npc_state", None, "CONFIRMED",
      [("ev", 11810531, 0, "EnableCharacter", {"character": HOLLOW_OSCAR}), ("ev", 11810531, 0, "EnableFlag", {"flag": 1061})],
      requires={"flags_on": [1073, EXIT_FLAG]}, sets=[1061, 11810531], clears=_range_except(1061), once_flag=11810531,
      phase="return_visit", forced=True, rule="event_flag", objects=[obj(HOLLOW_OSCAR, "enabled", True)], trigger={"type": "flags"}),
    N("kill_hollow_oscar", "npc_death", "oscar_cell", "CONFIRMED",
      [("ev", 11810532, 0, "EnableFlag", {"flag": 1062}), ("param", "NpcParam", 6021, "itemLotId_1", 7020)],
      requires={"flags_on": [1061]}, sets=[1062, 11810532], clears=_range_except(1062), reward_lots=[7020],
      once_flag=11810532, phase="return_visit", rule="event_flag", trigger={"type": "health_zero", "character": HOLLOW_OSCAR},
      assumptions=["the NpcParam item lot drop is engine behaviour"]),
    N("hall_floor_collapse", "trigger", "hall", "CONFIRMED",
      [("ev", 11810220, None, "CharacterInsideRegion", {"region": 1812400}), ("ev", 11810220, None, "EnableFlag", {"flag": 11810220})],
      requires={"flags_on": [EXIT_FLAG]}, sets=[11810220], once_flag=11810220, phase="return_visit", forced=True,
      objects=[obj(1811200, "enabled", False), obj(1811201, "destroyed", True)], trigger={"type": "region", "region": 1812400},
      assumptions=["on the next load the event clears 11810220 and restores the floor objects"]),
    N("defeat_stray_demon", "boss", "basement", "CONFIRMED",
      [("ev", 11810900, None, "CharacterDead", {"character": STRAY_DEMON}), ("ev", 11810900, None, "KillBoss", {"game_area_param_id": STRAY_DEMON}),
       ("common", 970, 22, "AwardItemLot", {"item_lot": 9000}), ("param", "NpcParam", 223000, "itemLotId_1", 22300000)],
      requires={"flags_on": [EXIT_FLAG]}, sets=[11810900], reward_lots=[9000, 9030, 22300000], once_flag=11810900,
      phase="return_visit", rule="event_flag", trigger={"type": "boss_defeat", "character": STRAY_DEMON},
      assumptions=["the NpcParam item lot drop is engine behaviour", "invincible until 11810000 (event 11810320)"]),
]

FLAG_ALIASES = {
    16: "asylum_demon_defeated", 11810000: "asylum_exit_done", 11810002: "opening_cutscene_done",
    51810000: "dungeon_cell_key_lot", 11810103: "cell_door_opened", 11810112: "front_gate_opened",
    11810311: "first_encounter_started_event", 11810314: "boss_entrance_done", 11810315: "first_encounter_active",
    11810312: "first_encounter_escaped", 11810310: "boss_entrance_event", 11810090: "light_wall_cp1_passed",
    11810201: "oscar_wall_broken", 11810105: "inner_lock_door_opened", 61810105: "inner_lock_door_obj_act",
    11810106: "f2_east_door_opened", 11810110: "exit_door_opened", 11810211: "rolling_ball_done",
    11810992: "bonfire_courtyard", 11810984: "bonfire_east", 50000080: "lot_1080_6020_taken",
    50000081: "lot_1081_taken", 50000082: "lot_1082_taken", 50001660: "lot_2660_taken", 50001661: "lot_2661_taken",
    50007020: "lot_7020_taken", 51810080: "peculiar_doll_lot", 11810220: "hall_floor_collapsed",
    11810900: "stray_demon_defeated", 11810530: "oscar_scripted_death_event", 11810520: "oscar_death_event",
    11810531: "hollow_oscar_event", 11810532: "hollow_oscar_death_event", 11810301: "reward_flags_initialised",
}


# --------------------------------------------------------------------------------------------
# Build

def _evidence(ctx: Context, spec) -> dict:
    kind = spec[0]
    if kind in ("ev", "common"):
        _, eid, slot, instr, args = spec
        script = ctx.ev if kind == "ev" else ctx.common
        c = need(script, eid, instr, slot=slot, **args)
        return s_ev(script, eid, slot, c)
    if kind == "esd":
        _, state, cmd, args = spec
        need_esd(ctx, state, cmd, **args)
        d = s_esd(state)
        d["instruction"] = cmd
        return d
    if kind == "objact":
        oa, pid, how = obj_act_of(ctx, spec[1])
        d = s_msb("ObjAct", oa.name)
        if how:
            d["rule"] = how                 # the ObjActParam row (requirement) comes from a rule
        return d
    if kind == "treasure":
        _, part, lot = spec
        for t in I.treasures(ctx.msb):
            if t["part_entity"] == part and lot in t["lots"]:
                return s_msb("Treasure", t["msb_event"], part)
        raise ExtractionError(f"no MSB treasure on {part} with lot {lot}")
    if kind == "param":
        _, table, row, field, value = spec
        if ctx.row(table, row)[field] != value:
            raise ExtractionError(f"{table}[{row}].{field} is {ctx.row(table, row)[field]}, expected {value}")
        return s_param(table, row, field)
    raise ValueError(spec)


def flag_index(ctx: Context) -> dict[int, dict]:
    """{flag: {writers, readers}} over the map script, common (both with their instances resolved) and
    the map's talk scripts."""
    idx: dict[int, dict] = {}

    def add(flag, role, rec):
        idx.setdefault(flag, {"writers": [], "readers": []})[role].append(rec)

    for script in (ctx.ev, ctx.common):
        started = {i.event_id for i in script.instances} | {0, 50}
        for eid, ev in script.events.items():
            insts = script.instances_of(eid)
            for slot, calls in ([(None, ev.calls)] if not insts else [(i.slot, script.resolved(i)) for i in insts]):
                for f, v, c in E.flag_writes(calls):
                    add(f, "writers", {"script": script.name, "event": eid, "slot": slot, "value": v, "evs_line": c.line,
                                       "event_started": eid in started})
                for f, v, c in E.flag_reads(calls):
                    add(f, "readers", {"script": script.name, "event": eid, "slot": slot, "value": v, "evs_line": c.line})
    for tid, t in ctx.talk.items():
        for sid, c in t.commands("SetFlagState"):
            add(int(c.args["flag"]), "writers", {"script": f"t{tid}", "state": sid, "value": int(c.args["state"])})
        for s in t.states.values():
            for tr in s.transitions:
                for f, v in tr.flags:
                    add(f, "readers", {"script": f"t{tid}", "state": s.state_id, "value": v})
    return idx


def _lot_table(ctx: Context, lot_ids) -> dict:
    out = {}
    for lot in sorted(set(lot_ids)):
        chain = I.lot_chain(ctx.tables, lot) or [lot]
        rows = []
        for x in chain:
            r = I.read_lot(ctx.tables, x)
            if r is None:
                rows.append({"lot": x, "exists": False, "flag": None, "items": []})
            else:
                rows.append({"lot": x, "exists": True, "flag": r.flag if r.flag > 0 else None,
                             "items": [[s.category, s.item_id, s.count] for s in r.items()]})
        out[str(lot)] = {"chain": rows, "rule": "lot_chain" if len(chain) > 1 else None,
                         "provenance": prov("CONFIRMED", [s_param("ItemLotParam", x) for x in chain],
                                            rule="lot_chain" if len(chain) > 1 else None)}
    return out


def build_progression(ctx: Context) -> dict:
    nodes = []
    for n in NODES:
        n = dict(n)
        sources = [_evidence(ctx, e) for e in n.pop("_evidence")]
        rules = [n.pop("_rule")] + [src["rule"] for src in sources if "rule" in src]
        if any(len(I.lot_chain(ctx.tables, lot) or [lot]) > 1 for lot in n["reward_lots"]):
            rules.append("lot_chain")
        n["provenance"] = prov(n.pop("label"), sources, n.pop("_assumptions"), rules)
        n["label"] = n["provenance"]["label"]
        nodes.append(n)
    edges = []
    for eid, a, b, two_way, via, req, req_any, ev, note in EDGES:
        edges.append({"id": eid, "from": a, "to": b, "two_way": two_way,
                      "via": entity_record(ctx, via) if via else None, "requires": req, "requires_any": req_any or [],
                      "note": note, "label": "INFERRED",
                      "provenance": prov("INFERRED", [_evidence(ctx, e) for e in ev] or
                                         [s_msb("entity", str(AREAS[x][0][0])) for x in (a, b)],
                                         ["which areas this connects is a reading of the layout; the condition is "
                                          "taken from the cited events" if ev else
                                          "layout only: the sources are the anchor entities of the two areas"])})
    areas = [{"id": k, "anchors": [entity_record(ctx, e) for e in anchors], "note": note,
              "provenance": prov("INFERRED", [s_msb("entity", str(e)) for e in anchors],
                                 ["area membership from positions and developer region names"])}
             for k, (anchors, note) in AREAS.items()]
    initial_calls = [need(ctx.ev, 11810300, "EnableFlag", flag=f) for f in (50000081, 50001661, 11810301)]
    common_1060 = next(eid for eid, e in ctx.common.events.items() if E.find(e.calls, "EnableFlag", flag=1060))
    preset = need(ctx.common, common_1060, "EnableFlag", flag=1060)
    initial = {"area": START_AREA, "flags_on": [1060, 50000081, 50001661, 11810301], "items": [],
               "provenance": prov("CONFIRMED", [s_ev(ctx.ev, 11810300, None, c) for c in initial_calls] +
                                  [s_ev(ctx.common, common_1060, None, preset)],
                                  ["state after the first load of a new game (NG+ flag 705 off): event 11810300 "
                                   "pre-sets the reward flags, common sets 1060 when 1060..1089 are all off",
                                   "the player's starting equipment (CharaInitParam of the chosen class) is not "
                                   "modelled; no node needs it"])}
    used = {f for n in nodes for k in ("flags_on", "flags_off") for f in n["requires"].get(k, [])}
    used |= {f for n in nodes for g in n["requires_any"] for k in ("flags_on", "flags_off") for f in g.get(k, [])}
    used |= {f for n in nodes for f in n["sets"] + n["clears"]}
    used |= {f for e in edges for k in ("flags_on", "flags_off") for f in e["requires"].get(k, [])}
    used |= {f for e in edges for g in e["requires_any"] for k in ("flags_on", "flags_off") for f in g.get(k, [])}
    used |= set(initial["flags_on"])
    lots = _lot_table(ctx, [l for n in nodes for l in n["reward_lots"]])
    used |= {r["flag"] for l in lots.values() for r in l["chain"] if r["flag"]}
    idx = flag_index(ctx)
    obj_act_flags = {oa.obj_act_flag: oa.obj_act_part.entity_id for oa in ctx.msb.obj_acts
                     if oa.obj_act_flag and oa.obj_act_part is not None}
    bonfire_flags = {c.args["bonfire_flag"]: c.args["obj"] for c in E.find(ctx.ev.event(0).calls, "RegisterBonfire")}
    slot_flags = {E.slot_flag(i.event_id, i.slot): (i.event_id, i.slot) for i in ctx.ev.instances if i.slot}
    flags = []
    for f in sorted(used):
        rec = idx.get(f, {"writers": [], "readers": []})
        lot_of = [int(k) for k, l in lots.items() for r in l["chain"] if r["flag"] == f]
        implicit = []
        if f in ctx.ev.events:
            implicit.append({"rule": "event_flag", "event": f})
        if f in slot_flags:
            implicit.append({"rule": "slot_flag", "event": slot_flags[f][0], "slot": slot_flags[f][1]})
        if lot_of:
            implicit.append({"rule": "item_lot_award", "lots": lot_of})
        if f in obj_act_flags:
            implicit.append({"rule": "msb_obj_act_flag", "object": obj_act_flags[f]})
        if f in bonfire_flags:
            implicit.append({"rule": "register_bonfire", "object": bonfire_flags[f]})
        cleared_only = all(w["value"] == 0 for w in rec["writers"]) and rec["writers"]
        flags.append({"flag": f, "alias": FLAG_ALIASES.get(f), "writers": rec["writers"], "readers": rec["readers"],
                      "lot_flag_of": lot_of, "implicit_writers": implicit,
                      "note": None if (rec["writers"] and not cleared_only) or implicit else
                              ("only cleared by the scripts" if cleared_only else
                               "no writer in m18_01, common or the map's talk scripts")})
    started = {i.event_id for i in ctx.ev.instances} | {0, 50}
    unstarted = sorted(eid for eid in ctx.ev.events if eid not in started)
    return {"start_area": START_AREA, "goal": next(n["id"] for n in nodes if n["goal"]), "initial": initial,
            "areas": areas, "edges": edges, "nodes": nodes, "lots": lots, "flags": flags,
            "unstarted_events": [{"event": e, "provenance": prov("CONFIRMED", [s_ev(ctx.ev, e)],
                                                                 ["defined in the map script, never started"])} for e in unstarted],
            "semantics": SEMANTICS}

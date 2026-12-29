"""Enemy placements of any map as data: MSB characters with their NpcParam, NpcThinkParam, attacks, projectiles and item
lots, written to `<map>/encounters.dse` (formats: ENCOUNTER_*), and the enemy models those placements need.

The three hand-written maps keep their C++ tables (`burg_encounters` and its users); every other map loads this file. The
rows hold ids, flags and numbers only. Models, attack volumes and events stay in the characters' own `.dsa` files.

What is placed: NpcParam `npcType` 0 of team 0 or 1, the bosses of BOSSES, the characters with a talk script (flag SPEAKER)
and the assembled humans (flag HUMAN, module people). Other bosses (`npcType` 1) are counted in the report and left out, as
are the Vagrants (c3490, c3491): no event script names their entities, they appear through the online item drops.

A boss is a character the script gives a health bar (2003[11]) or a kill reward (2003[12]); its row in section BOSS has
the flag and the souls of that reward, its name's text id and its turn rate. Its attacks, phases, parts and arena come
from its Lua goal, its clips and the map's event script, so a new boss is a line in BOSSES once the runtime has the goals
and commands these use. A character without AI that belongs to a fight (the cut tail c5261) is a PROP.

Presence at the first visit comes from the map's event script. `initial_state` runs every event the constructors start up
to its first wait, with every flag off, one living host player and nothing destroyed, and records what the script does to
each character. A character the script leaves disabled is written with HIDDEN, one it hangs in place (no gravity or
collision) with HELD; the runtime does not place the first and keeps the second inert. DisableAI alone (the character
waits for a region or an attack) is recorded as WAITS and the character acts by its own perception. The events that end
these states belong to the event interpreter, which also places the HIDDEN ones marked EVENTED: an event of the map can
make them appear (`map_events.enabled_characters`), so they get a model and an instance, as far as the runtime's
enemy count allows.

Every character wears the effects of its NpcParam row for good, one of them the strength of the area (`standing_rates`).
Health, stamina and defence are written multiplied; attacks are shared between characters of unlike strength, so they stay
plain and section RATE says by what to multiply them.
"""
from __future__ import annotations

import ast
import json
import operator
import re
import struct
from collections import Counter, defaultdict
from pathlib import Path

from . import event_data as E, item_data as I, map_events as M, npc_data as N, people as H, talk_scripts, talkers
from .burg_encounters import save_key
from .critical_attacks import victim_clips
from .leveling import f32
from .melee_equipment import defense
from .part_volumes import part_volumes
from .sources import Sources, binder_entry_name
from soulstruct.flver import FLVER

from .. import coords, emevd as V, formats as F, ring_body
from ..gamedir import map_file
from ..gameparam import npc_display_mask, scan_gameparam
from ..pipeline import _draw_groups

VAGRANTS = ("c3490", "c3491")
HUMAN, ANCHOR = "c0000", "c1000"
HIDDEN, HELD, WAITS, NO_RESPAWN, ADMIRER, SHOOTS, EVENTED, BOSS, PROP, PERSON, SPEAKER, FRIENDLY, HELPER, FLIES, DROPS, NAV_EDGE, NAV_LARGE, NAV_HOLE, NAV_WALL, \
    SOFT_FALL, NO_FALL, WAYS, SETTLES, BODILESS = (1 << i for i in range(24))
FALLING = (7060, 7061, 7062)             # off a ledge of its way: starts, falls, lands (enemyCommon.esd 0:123-125); only c2910
                                         # and c3490 have these clips, every other creature falls in the one it plays
# A skeleton of a living necromancer (one of its standing effects has stateInfo 143, enemyCommon.esd): falls apart, lies, rises,
# lies for good.
REVIVAL, UNDYING_STATE = (6100, 6110, 6120, 6130), 143
# Entities of the fights the runtime was checked with -> dummies their Lua goal observes (AddObserveChrDmySphere).
BOSSES: dict[int, tuple[int, ...]] = {
    1000800: (120,), 1000801: (), 1010750: (),
    1400800: (*range(120, 124), *range(130, 134), *range(140, 144)),
    1320700: (), 1320800: (), 1320801: (),
    1200010: (), 1200800: (), 1200801: (), 1500800: (3, 4, 30, 40),
    1510800: (), 1510801: (), 1510810: (), 1510811: (), 1510650: (), 1100160: (),
    1600500: (),                            # the undead dragon in the valley of the drakes; no health bar
    1100170: (), 1100171: (), 1100172: (),  # the undead dragon of the Painted World, in halves; no health bar
    1510450: (), 1510452: (), 1510451: (), 1510453: (),  # the gargoyles of Anor Londo and their tails; no health bar
    **{e: () for e in range(1300800, 1300815)},  # Pinwheel and the images of it
    1310800: (),
    **{e: () for e in range(1600800, 1600805)},  # the Four Kings: 1600800 is the health they share
    1700700: tuple(range(130, 145)), 1700800: tuple(range(130, 145)), 1700801: (),
    1410400: (), 1410600: (),
    1410700: (), **{e: () for k in (1410710, 1410720) for e in range(k, k + 5)},  # the Centipede Demon, its arms and tails
    1410800: (), 1410801: (), 1410802: (),  # the Bed of Chaos: arms, body, and the bug the fight is about
    1800800: (),
    1210800: (), 1210801: (), 1210802: (),  # the Sanctuary Guardian and the two that come after Artorias
    1210810: (), 1210811: (), 1210812: (),  # their tails, once cut
    1210820: (), 1210840: (),               # Artorias, Manus
    1810810: (),                            # the Stray Demon under the Asylum's hall, on the second visit
    1210400: (), 1210401: (), 1210402: (), 1210410: ()}  # Kalameet: passing over, the fight, on the bridge; the tail
# On a side of their own without a talk, led by the script alone: the wolf Sif at Manus (its sign is a wolf that howls, no
# summon sign), that wolf, Sif among the phantoms of the Chasm, and the cat that shows the way there. With their flags.
STAGED = {1210500: HIDDEN | HELPER, 1210501: 0, 1210502: 0, 6760: 0}
ORDINARY_NPCS = {332002}                 # npcType 1 as well: the five Pinwheels on the way to Nito
ORDINARY = {"c3421"}                     # npcType 1, but no fight of its own: 29 pairs of dragon legs stand in the lava of m14_01
NO_GOAL = 11000                          # NpcThinkParam.battleGoalID of the characters without an AI script
BOSS_BONES, BOSS_TRIANGLES = 160, 10000  # a larger model goes through model_reduction
HEAVY_TRIANGLES = 12000                  # any other character from here on too: the Fair Lady has 36,382
MAX_PLACED = 208  # kMaxEnemyAi (runtime/actor_state.h)
LOCOMOTION = (0, 200, 201, 202, 203, 500)
REACTIONS = (2000, 2004, 2050, 2200, 2250)
STEPS = (701, 702, 703)
GUARD = 9910
ROLL = 700   # GOAL_COMMON_ApproachStep of the skeletons' scripts (290000…, 340000): a roll forward that strikes
ROLLERS = ("c2900", "c3400")
FIRST_ATTACK, LAST_ATTACK = 3000, 3014   # the native attack family a Lua attack goal can name
LAST_BOSS_ATTACK = 3029
# Turns in place and the other lengths of a step, on top of the common clips: a goal names any of them (c3320, c4100).
BOSS_CLIPS = (*range(600, 606), 700, *range(710, 714), *range(720, 724))
GOAL_CLIPS = {"c5200": (8200, 8210)}  # further ones a goal names: 520000_battle.lua grows an arm and the tail again
REQUEST, REQUEST_CLIPS = (2004, 6), {
    **{c: (a,) for c, a in ((90, 1620), (1000, 8000), (1001, 8000), (1002, 8010), (1003, 8020), (1004, 8030), (1005, 8040),
                            (1006, 8050), (1007, 8060), (1100, 3400), (1200, 2200), (1303, 7001), (1304, 7006))},
    1300: (7000, 7007), 1301: (7002, 7003, 7004, 7005)}  # EzstateAIRequest -> clip, chr/enemyCommon.esd machine 0; as gameplay/events/boss_requests.h
KNEEL_REQUEST, KNEEL_CLIPS = 1500, {7000, 7001, 7002, 7003}  # an ordinary enemy's, states 119-122: kKneel in boss_requests.h
HEALTH_BAR, KILL_BOSS, KILL, SET_FLAG = (2003, 11), (2003, 12), (2004, 4), (2003, 2)
DEATH_STATE, CHARACTER_STATE, ADD_EFFECT = (4, 0), (2004, 5), (2004, 8)
MAX_ATTACKS = 15
# Clips a hand-written map's own file of the model leaves out. An enemy that lists one is refused as a whole.
MODULE_LACKS = {"c2500": frozenset({3009})}   # strikes nobody
SPAWN_LIMITS = (1403000, 1403001, 1403002)
STANCE_CATEGORY = 100  # SpEffectParam.spCategory of the effects that switch a character's animation set
WET_STATE = 122        # SpEffectParam.stateInfo: asleep unless its character stands on the floors of a water or a swamp
WALKING = (1, 3, 4, 9)     # NpcParam.moveType: neither still (0) nor an insect that may sit on a wall (2)
FLYING = (5, 6, 7, 8, 10)  # NpcParam.moveType: no gravity (native 0x349900, SHA-256 7316a495...)
TAE_EFFECTS, TAE_DRAW_MASK = (66, 67, 302), 233
# What the effects a character wears for good multiply (standing_rates): ENCOUNTER_RATE_FIELDS -> SpEffectParam.
RATE_FIELDS = dict(
    health=("maxHpRate",), stamina=("maxStaminaRate",),
    attack=("physicsAttackPowerRate", "magicAttackPowerRate", "fireAttackPowerRate", "thunderAttackPowerRate"),
    attack_stamina=("staminaAttackRate",),
    defense=("physicsDiffenceRate", "magicDiffenceRate", "fireDiffenceRate", "thunderDiffenceRate"),
    taken=("magicDamageCutRate", "fireDamageCutRate", "thunderDamageCutRate"))
NO_RATES = {k: [1.0] * n for k, n in F.ENCOUNTER_RATE_FIELDS.items()}
UNREVIEWED_RATES = ("slashDamageCutRate", "blowDamageCutRate", "thrustDamageCutRate", "neutralDamageCutRate",
                    "physicsAttackRate", "magicAttackRate", "fireAttackRate", "thunderAttackRate", "haveSoulRate")
UNREVIEWED_ADDS = (*(f"{c}{k}" for k in ("AttackPower", "Diffence") for c in ("physics", "magic", "fire", "thunder")),
                   "bGameClearBonus")
LOOT_CATEGORY = {"none": 0, "weapon": 0, "protector": 1, "accessory": 2, "goods": 3}
PRESENCE = {"DisableCharacter": ("hidden", True), "EnableCharacter": ("hidden", False),
            "Kill": ("dead", True), "DisableAI": ("ai_off", True), "EnableAI": ("ai_off", False),
            "DisableGravity": ("no_gravity", True), "EnableGravity": ("no_gravity", False),
            "DisableCharacterCollision": ("no_collision", True), "EnableCharacterCollision": ("no_collision", False)}


class _Wait(Exception):
    """The event reached its first wait, or returned."""


class _FirstVisit:
    """Runs events up to their first wait on a new game, or on one with some flags already on. A test it cannot decide
    skips its block and is counted."""

    TRUE = {"Host", "Singleplayer", "FlagDisabled", "ThisEventFlagDisabled", "ThisEventSlotFlagDisabled",
            "CharacterAlive", "ObjectNotDestroyed"}
    FALSE = {"Client", "Multiplayer", "FlagEnabled", "ThisEventFlagEnabled", "ThisEventSlotFlagEnabled",
             "CharacterDead", "ObjectDestroyed"}
    COMPARE = {"ValueEqual": operator.eq, "ValueNotEqual": operator.ne, "ValueLessThan": operator.lt,
               "ValueGreaterThan": operator.gt, "ValueLessThanOrEqual": operator.le, "ValueGreaterThanOrEqual": operator.ge}

    def __init__(self, evs: str, flags=()):
        self.functions = {n.name: n for n in ast.parse(evs).body if isinstance(n, ast.FunctionDef)}
        self.state: dict[int, dict[str, bool]] = defaultdict(dict)
        self.flags: dict[int, bool] = dict.fromkeys(flags, True)
        self.running = 0                              # id of the event, which is its flag too
        self.conditions: dict[str, bool | None] = {}  # condition groups of the running event
        self.undecided: Counter = Counter()

    def run(self) -> "_FirstVisit":
        for name in ("Preconstructor", "Constructor"):
            if name in self.functions:
                self.event(name, {})
        return self

    def event(self, name: str, args: dict) -> None:
        node = self.functions.get(name)
        if node is None:
            return
        saved, self.conditions = (self.conditions, self.running), {}
        self.running = int(digits) if (digits := name.rpartition("_")[2]).isdigit() else 0
        try:
            self.block(node.body, args)
        except _Wait:
            pass
        self.conditions, self.running = saved

    def value(self, node: ast.AST, args: dict):
        if isinstance(node, ast.Name):
            return args.get(node.id, node.id)
        if isinstance(node, (ast.Tuple, ast.List)):
            return [self.value(e, args) for e in node.elts]
        try:
            return ast.literal_eval(node)
        except ValueError:
            return None

    def test(self, node: ast.AST, args: dict) -> bool | None:
        if isinstance(node, ast.UnaryOp) and isinstance(node.op, ast.Not):
            v = self.test(node.operand, args)
            return None if v is None else not v
        if isinstance(node, ast.Name):
            return self.conditions.get(node.id)
        if isinstance(node, ast.Call) and isinstance(node.func, ast.Name):
            name = node.func.id
            if name in ("FlagEnabled", "FlagDisabled") and node.args:
                on = self.flags.get(self.value(node.args[0], args), False)
                return on if name == "FlagEnabled" else not on
            if name in ("ThisEventFlagEnabled", "ThisEventFlagDisabled"):
                return self.flags.get(self.running, False) == (name == "ThisEventFlagEnabled")
            if name in self.COMPARE:
                left, right = (self.value(k.value, args) for k in node.keywords[:2]) if len(node.keywords) == 2 else (None, None)
                both = isinstance(left, (int, float)) and isinstance(right, (int, float))
                return self.COMPARE[name](left, right) if both else None
            if name.startswith("FlagRange") and node.args:
                span = self.value(node.args[0], args)
                if not (isinstance(span, list) and len(span) == 2 and all(isinstance(x, int) for x in span)):
                    return None
                on = [self.flags.get(f, False) for f in range(span[0], span[1] + 1)]
                return {"FlagRangeAllDisabled": not any(on), "FlagRangeAnyEnabled": any(on),
                        "FlagRangeAllEnabled": all(on), "FlagRangeAnyDisabled": not all(on)}.get(name)
            return True if name in self.TRUE else False if name in self.FALSE else None
        return None

    def block(self, body: list, args: dict) -> None:
        for node in body:
            if isinstance(node, ast.Return):
                raise _Wait
            if isinstance(node, ast.If):
                v = self.test(node.test, args)
                if v is None:
                    self.undecided[ast.unparse(node.test)] += 1
                    continue
                self.block(node.body if v else node.orelse, args)
                continue
            if not (isinstance(node, ast.Expr) and isinstance(node.value, ast.Call)):
                continue
            call = node.value
            if isinstance(call.func, ast.Attribute):
                group = getattr(call.func.value, "id", "")
                if call.func.attr == "Await":
                    raise _Wait
                if call.func.attr == "Add" and call.args:
                    v, old = self.test(call.args[0], args), self.conditions.get(group, "unset")
                    if old != "unset":
                        v = _all(old, v) if group.startswith(("AND", "MAIN")) else _any(old, v)
                    self.conditions[group] = v
                continue
            if isinstance(call.func, ast.Name):
                self.call(call, args)

    def call(self, call: ast.Call, args: dict) -> None:
        name = call.func.id
        if name in ("End", "Restart") or name.startswith("Wait"):
            raise _Wait
        first = self.value(call.args[0], args) if call.args else None
        if name.startswith("Event_"):
            node = self.functions.get(name)
            if node is None:
                return
            params = [a.arg for a in node.args.args if a.arg != "_"]
            inner = {p: self.value(a, args) for p, a in zip(params, call.args[1:])}
            inner.update({k.arg: self.value(k.value, args) for k in call.keywords})
            self.event(name, inner)
        elif name in ("EnableFlag", "DisableFlag"):
            self.flags[first] = name == "EnableFlag"
        elif name in PRESENCE:
            if first is None and call.keywords:
                first = self.value(call.keywords[0].value, args)
            key, value = PRESENCE[name]
            if isinstance(first, int):
                self.state[first][key] = value


def _all(a, b):
    return False if a is False or b is False else None if a is None or b is None else True


def _any(a, b):
    return True if a is True or b is True else None if a is None or b is None else False


def initial_state(evs: str, flags=()) -> _FirstVisit:
    return _FirstVisit(evs, flags).run()


def gate_flags(state: dict) -> int:
    if state.get("hidden") or state.get("dead"):
        return HIDDEN
    if state.get("no_gravity") or state.get("no_collision"):
        return HELD
    return WAITS if state.get("ai_off") else 0


def exclusion(model: str, npc: dict | None, think: dict | None, talk_id: int, speaks: bool = False, ordinary: bool = False) -> str | None:
    """Why a placement has no row in this file, or None. `speaks`: its talk script is one the runtime can run."""
    if model == ANCHOR:
        return "bonfire or talk anchor"
    if npc is None or think is None:
        return "no NpcParam or NpcThinkParam row"
    if model in VAGRANTS:
        return "vagrant (online item drop)"
    ordinary = ordinary or int(npc["npcType"]) == 0 or model in ORDINARY
    if int(npc["npcType"]) == 1 and not ordinary and not speaks:        # Nito in his tomb speaks: the covenant's one
        return "boss"
    if not speaks and (not ordinary or int(npc["teamType"]) not in (0, 1) or talk_id > 0):
        return "talking or allied NPC"
    return None


def boss_events(events: dict, instances: list) -> tuple[dict[int, dict], dict[int, int]]:
    """Entity -> name text, defeat flag and requested clips of every character with a health bar or a kill reward, and
    entity -> defeat flag of the characters that a boss's death takes along."""
    out = defaultdict(lambda: dict(name=-1, flag=0, clips=set(), bar=False, kill=False))
    requests, taken = defaultdict(set), {}
    for inst in instances:
        lines = events[inst.event].resolved(inst.args)
        # The event that gives the reward ends for good: it sets the game-wide flag of the boss, or its own flag is it.
        defeat = next((i.int(0) for i in lines if i.kind == SET_FLAG and i.args[4] and i.int(0) < 10000),
                      inst.event + inst.slot)
        if any(i.kind == KILL_BOSS for i in lines):
            taken.update({i.int(0): defeat for i in lines if i.kind == KILL})
        for i in lines:
            if i.kind == HEALTH_BAR:
                out[i.int(4)].update(bar=True, name=struct.unpack_from("<h", i.args, 10)[0])
            elif i.kind == KILL_BOSS:
                out[i.int(0)].update(kill=True, flag=defeat)
            elif i.kind == REQUEST:
                requests[i.int(0)].add(i.int(4))
    for entity, ids in requests.items():
        if entity in out:
            out[entity]["clips"] = {clip for r in ids for clip in REQUEST_CLIPS.get(r, ())}
    return dict(out), taken


def kneeling(events: dict, instances: list) -> set[int]:
    """The enemies a script puts on their knees."""
    return {i.int(0) for inst in instances for i in events[inst.event].resolved(inst.args)
            if i.kind == REQUEST and i.int(4) == KNEEL_REQUEST}


def single_deaths(events: dict, instances: list) -> dict[int, int]:
    """Entity -> flag of the characters that die once without a boss's reward: their event waits for the death, alone or as
    one end of several (the Basin's hydra dies with its seven necks too), and with its own flag on it hides them from the
    start."""
    out = {}
    for inst in instances:
        lines = events[inst.event].resolved(inst.args)
        dead = {i.int(4) for i in lines if i.kind == DEATH_STATE and i.args[8]}
        hidden = {i.int(0) for i in lines if i.kind == CHARACTER_STATE and not i.args[4]}
        out.update({entity: inst.event + inst.slot for entity in dead & hidden})
    return out


SCRIPT_BEHAVIORS = {(2005, 9), (2003, 5)}      # an object that hurts, a shot without a character: the row at 12


def script_behaviors(events: dict, instances: list, tables: dict) -> list[tuple[int, int, int, int]]:
    """(BehaviorParam row, its AtkParam_Npc row or 0, its Bullet row or 0, 1: hurts enemies too) of what the event script
    itself hurts with. A dangerous object has no side (native 0x4D0320)."""
    wanted = {i.int(12) for inst in instances for i in events[inst.event].resolved(inst.args) if i.kind in SCRIPT_BEHAVIORS}
    out = []
    for ident in sorted(wanted):
        row = tables["BehaviorParam"].rows.get(ident)
        kind, ref = (int(row["refType"]), int(row["refId"])) if row else (-1, 0)
        if kind == 0 and ref in tables["AtkParam_Npc"].rows:
            out.append((ident, ref, 0, 1))
        elif kind == 1 and ref in tables["Bullet"].rows:
            out.append((ident, 0, ref, int(bool(tables["Bullet"].rows[ref]["isHitBothTeam"]))))
    return out


def mutes(events: dict, instances: list, effects: dict) -> dict[int, list[tuple[int, int]]]:
    """Entity -> the effects its events give it that end a group of its attacks, and the group.

    Native 0x349350 (SHA-256 7316a495...), for the model c3530 alone: a behaviour whose judge id has these hundreds
    becomes row 5 of BehaviorParam, which does nothing, when addBehaviorJudgeId_add is 0. It always is."""
    out = defaultdict(set)
    for inst in instances:
        for i in events[inst.event].resolved(inst.args):
            row = effects.get(i.int(4)) if i.kind == ADD_EFFECT else None
            if row and 0 <= int(row["addBehaviorJudgeId_condition"]) < 10 and not row["addBehaviorJudgeId_add"]:
                out[i.int(0)].add((i.int(4), int(row["addBehaviorJudgeId_condition"])))
    return {k: sorted(v) for k, v in out.items()}


def given_effects(events: dict, instances: list) -> dict[int, set[int]]:
    """Entity -> the effects that the event script gives it."""
    out = defaultdict(set)
    for inst in instances:
        for i in events[inst.event].resolved(inst.args):
            if i.kind == ADD_EFFECT:
                out[i.int(0)].add(i.int(4))
    return out


def heals(sources: dict, effects: dict) -> list[tuple[int, float, float, float]]:
    """The effects of the clips (TAE 66, 67) that mend their character: effect, share of its maximum health at a time,
    seconds from one time to the next, and seconds that the effect lasts once its clip no longer gives it."""
    given = {struct.unpack_from("<i", e.params)[0] for s in sources.values() for events in s["tae"].values() for e in events
             if e.type in TAE_EFFECTS and len(e.params) >= 4}
    return [(i, -float(r["changeHpRate"]) / 100, float(r["motionInterval"]), float(r["effectEndurance"]))
            for i in sorted(given) if (r := effects.get(i)) and float(r["changeHpRate"]) < 0 < float(r["motionInterval"])
            and float(r["effectEndurance"]) > 0]


def spawners(msb, keys: dict[str, int]) -> list[dict]:
    """The MSB spawner events whose characters are all in the roster (`keys`: part -> key).

    Native 0x34A8A0 and 0x34AA20. The counter of `limit` exists for the entities 1403000 to 1403002 alone."""
    out = []
    for e in msb.spawners:
        parts = [p.name for p in e.spawn_parts if p is not None]
        if not parts or any(p not in keys for p in parts):
            continue
        entity = max(0, int(e.entity_id))
        places = [(*map(float, coords.game_point_to_runtime(list(r.translate))), float(coords.game_yaw_to_runtime(r.rotate.y)),
                   float(getattr(r.shape, "radius", 0)), float(getattr(r.shape, "height", 0)))
                  for r in e.spawn_regions if r is not None]
        out.append(dict(entity=entity, limit=int(e.limit_count) if entity in SPAWN_LIMITS else -1, most=int(e.max_count),
                        least_new=int(e.min_spawner_count), most_new=int(e.max_spawner_count), least_wait=float(e.min_interval),
                        most_wait=float(e.max_interval), initial=int(e.initial_spawn_count), places=places,
                        keys=[keys[p] for p in parts]))
    return out


def model_source(src: Sources, model: str) -> dict:
    """Playable clip ids of a character, their TAE events, and `aliases`: ids whose motion is another clip's.

    A TAE entry without its own HKX can import another clip's motion and keep its own events (ImportsHKX).
    """
    from ..character import _anim_id, _load_binders, motion_archives, parse_tae_ds1, tae_hkx_imports_ds1
    for name in (f"{model}.chrbnd.dcx", *motion_archives(model)):
        if (src.root / "chr" / name).is_file():
            src.path(f"chr/{name}")
    binders = _load_binders(src.root / "chr", model)
    entries = binders[1].entries
    hkx = {_anim_id(binder_entry_name(e)) for e in entries if binder_entry_name(e).lower().endswith(".hkx")} - {None}
    files = [e for e in entries if binder_entry_name(e).lower().endswith(".tae")]
    tae, imports = {}, {}
    for e in files:
        # Several TAE files number their clips within their group: a03.tae holds 30000..39999.
        group = re.fullmatch(r"a(\d+)\.tae", binder_entry_name(e).lower())
        base = int(group.group(1)) * 10000 if group and len(files) > 1 else 0
        tae.update({base + k: v for k, v in parse_tae_ds1(bytes(e.data)).items()})
        imports.update({base + k: base + v for k, v in tae_hkx_imports_ds1(bytes(e.data), skip_empty=True).items()})
    aliases = {k: v for k, v in imports.items() if k not in hkx and v in hkx}
    flver = FLVER.from_bytes(binders[2].data)
    return {"clips": hkx | set(aliases), "tae": tae, "aliases": aliases, "dummies": list(flver.dummies),
            "meshes": len(flver.meshes) or len(ring_body.rings(flver)), "bodiless": not flver.meshes}


def ways(npc: dict, think: dict) -> int:
    """What a character may walk on (native 0x606B90) and how a fall hurts it (0x2DD920); KB gameplay_semantics 295, 296."""
    names = {NAV_EDGE: "Edge", NAV_LARGE: "LargeSpace", NAV_HOLE: "Hole", NAV_WALL: "InSideWall"}
    return WAYS | sum(bit for bit, name in names.items() if think[f"enableNaviFlg_{name}"]) | \
        {0: 0, 75: SOFT_FALL, 100: NO_FALL}[int(npc["fallDamageDump"])]


def resolved(base: int, offset: int, clips: set[int]) -> int | None:
    """The runtime's lookup (actorAnimationId): the variant's own clip, else the base clip."""
    return offset + base if offset + base in clips else base if base in clips else None


def stances(source: dict, npc: dict, effects: dict, scripted=()) -> tuple[list[dict], list[int]]:
    """The animation sets of an enemy and the clips that switch them; none when no effect of it moves its clips.

    An effect's animIdOffset stands instead of the NpcParam one: the crossbow Hollows (NpcParam 20000) go between 10000
    and 20000 this way (crossbow_variant_source.h). An effect without an offset gives the NpcParam set back. `scripted`: the
    effects its map's event script gives it (Sif limps by one). An effect that is awake only in water (`wet`: native
    0x408430, SHA-256 7316a495...) is no part of the group: the frog-rays (NpcParam 341000) carry theirs for good.
    """
    group = {i for i, row in effects.items() if int(row["spCategory"]) == STANCE_CATEGORY}
    base, carried = int(npc["animIdOffset"]), [int(npc[f"spEffectID{k}"]) for k in range(8)]
    initial = [e for e in carried if e in group]
    given = defaultdict(set, {e: set() for e in scripted if e in group})
    for clip, events in source["tae"].items():
        for e in events:
            if e.type in TAE_EFFECTS and len(e.params) >= 4 and (i := struct.unpack_from("<i", e.params)[0]) in group:
                given[i].add(clip)
    wet = [e for e in carried if e in effects and int(effects[e]["stateInfo"]) == WET_STATE and int(effects[e]["animIdOffset"])]
    found = sorted({*initial, *given, *wet})
    if not any(int(effects[i]["animIdOffset"]) for i in found):
        return [], []
    if len(initial) > 1:
        raise ValueError(f"two effects of the exclusive group at once: {initial}")
    return ([dict(effect=i, offset=int(effects[i]["animIdOffset"]) or base, initial=int(i in initial), wet=int(i in wet)) for i in found],
            sorted({c for clips in given.values() for c in clips}))


def stance_attacks(source: dict, sets: list[dict], switches: list[int], first: list[int]) -> list[int]:
    """Attack clips of every set of an enemy: the switching ones, each set's own, then the plain ones they fall back to."""
    family, clips = range(FIRST_ATTACK, LAST_ATTACK + 1), source["clips"]
    offsets = dict.fromkeys(s["offset"] for s in sorted(sets, key=lambda s: -s["initial"]))
    own = [o + i for o in offsets for i in family if o + i in clips]
    switching = [c for c in switches if c in clips and c % 10000 in family]
    plain = [c for o in offsets for i in family if (c := resolved(i, o, clips)) is not None]
    return sorted(list(dict.fromkeys([*switching, *own, *first, *plain]))[:MAX_ATTACKS])


def attack_clips(source: dict, offset: int, behaviors: dict, tables: dict,
                 last: int = LAST_ATTACK, rolls: bool = False) -> tuple[list[int], list[dict], list[str], list[int]]:
    """Attack clips a goal may name: those whose TAE opens an AtkParam window or fires a supported bullet, their shots, why the
    others are none, and these others: a step back, a cry, the lizard that digs itself in (c3300, 3000)."""
    found, shots, rejected, quiet = [], [], [], []
    for logical in (*((ROLL,) if rolls else ()), *range(FIRST_ATTACK, last + 1)):
        clip = resolved(logical, offset, source["clips"])
        if clip is None:
            continue
        hits, fired = [], []
        for e in source["tae"].get(clip, ()):
            if e.type not in (N.TAE_ATTACK, N.TAE_BULLET) or len(e.params) < 12:
                continue
            row = behaviors.get(struct.unpack_from("<3i", e.params)[2])
            if row is not None and e.type == N.TAE_ATTACK and int(row["refType"]) == 0:
                hits.append(row)
            elif row is not None and e.type == N.TAE_BULLET and int(row["refType"]) == 1:
                fired.append((e, row))
        # A splash or a cloud that hurts nobody does not make a bite a shot.
        harmful = [f for f in fired if int(f[1]["refId"]) in tables["Bullet"].rows and
                   0 < projectile(tables, int(f[1]["refId"]))["attack"] in tables["AtkParam_Npc"].rows]
        if fired and not hits and not harmful:
            rejected.append(f"{clip}: no damaging Bullet {int(fired[0][1]['refId'])}")
            quiet.append(clip)
            continue
        for event, row in harmful:
            dummy, _, judge = struct.unpack_from("<3i", event.params)
            shot = {"clip": clip, "judge": judge, "bullet": int(row["refId"]), "dummy": dummy}
            if shot not in shots:
                shots.append(shot)
        if harmful or hits:
            found.append(clip)
        else:
            rejected.append(f"{clip}: no attack window")
            quiet.append(clip)
    return found, shots, rejected, quiet


def strikes(behaviors: dict, tables: dict) -> bool:
    """False for the serpents (c5330): their nine blows name AtkParam_Npc rows the game does not have. They only talk."""
    return any(int(r["refType"]) == 0 and int(r["refId"]) in tables["AtkParam_Npc"].rows for r in behaviors.values())


def bullet_attacks(tables: dict, bullet_id: int) -> set[int]:
    """The attacks of a bullet, of the child it leaves and of that one's (HitBulletID)."""
    out = set()
    for _ in range(3):
        b = tables["Bullet"].rows.get(bullet_id)
        if b is None:
            break
        out.add(int(b["atkId_Bullet"]))
        bullet_id = int(b["HitBulletID"])
    return out - {0, -1}


def projectile(tables: dict, bullet_id: int) -> dict:
    """One Bullet row as the runtime's ProjectileSpec; an impact child (HitBulletID) becomes its blast."""
    rows = tables["Bullet"].rows
    b = rows[bullet_id]
    child = rows.get(int(b["HitBulletID"]))
    attack = int(b["atkId_Bullet"])
    if child is not None and int(child["atkId_Bullet"]) in tables["AtkParam_Npc"].rows and \
            (attack <= 0 or attack not in tables["AtkParam_Npc"].rows):  # row 0 is an empty attack
        attack = int(child["atkId_Bullet"])
    blast = child if child is not None and float(child["hitRadius"]) > 0 else None
    spread = float(b["hitRadiusMax"]) > float(b["hitRadius"])
    return dict(bullet=bullet_id, attack=attack, child=int(b["HitBulletID"]) if blast is not None else 0,
                speed=b["initVellocity"], acceleration=b["accelInRange"], max_speed=b["maxVellocity"],
                gravity=b["gravityInRange"], range=b["dist"], far_acceleration=b["accelOutRange"],
                far_gravity=b["gravityOutRange"], lifetime=b["life"],
                radius=b["hitRadiusMax"] if spread else b["hitRadius"], launch_pitch=b["shootAngleXZ"],
                blast_radius=blast["hitRadius"] if blast else 0.0,
                blast_max_radius=max(float(blast["hitRadiusMax"]), float(blast["hitRadius"])) if blast else 0.0,
                blast_spread=blast["spreadTime"] if blast else 0.0, blast_lifetime=blast["life"] if blast else 0.0,
                homing=b["homingAngle"], penetrate=bool(b["isPenetrate"]))


def attack_row(aid: int, a: dict) -> dict:
    return dict(id=aid, physical=a["atkPhys"], stamina=a["atkStam"], unblockable=bool(a["disableGuard"]),
                magic=a["atkMag"], fire=a["atkFire"], lightning=a["atkThun"], attribute=a["atkAttribute"],
                poise=a["atkSuperArmor"], damage_level=a["dmgLevel"], undodged=bool(a["isDisableNoDamage"]))


def standing_rates(npc: dict, effects: dict) -> dict[str, list[float]]:
    """What the effects a character wears for good (NpcParam.spEffectID0..7) multiply; empty: nothing.

    Every enemy and every assembled human wears all eight from its birth (native 0x369570, SHA-256 7316a495...). One of
    them, of the family 7001 to 7015, is the strength of the area; the others belong to the kind: a black phantom (7100),
    a summoned helper (7700). The product is a 32-bit float; a health or stamina rate not above zero is left out
    (0x406B70, 0x402C00)."""
    worn = [effects[e] for k in range(8) if (e := int(npc[f"spEffectID{k}"])) > 0 and e in effects]
    out = {}
    for name, keys in RATE_FIELDS.items():
        out[name] = []
        for key in keys:
            rate = 1.0
            for e in worn:
                if e[key] > 0 or name not in ("health", "stamina"):
                    rate = f32(rate * f32(e[key]))
            out[name].append(rate)
    for e in worn:
        if any(e[k] != 1 for k in UNREVIEWED_RATES) or any(e[k] for k in UNREVIEWED_ADDS):
            raise ValueError(f"an unreviewed standing effect: {[npc[f'spEffectID{k}'] for k in range(8)]}")
    return {} if out == NO_RATES else out


def npc_defense(npc: dict) -> list[float]:
    """Defence against neutral, strike, slash and thrust blows, magic, fire and lightning. The three kinds of blow are
    percent on top of the physical one (native 0x2DB150)."""
    return [f32(f32(f32(100 + kind) * f32(.01)) * npc["def_phys"]) for kind in (0, npc["def_blow"], npc["def_slash"], npc["def_thrust"])] + \
        [float(npc[k]) for k in ("def_mag", "def_fire", "def_thunder")]


def whole(base: float, rate: float, least: int = 0) -> int:
    """A maximum of the original: the product cut to a whole number (0x320C77 stamina; 0x3208AC health, never below 1)."""
    return max(least, int(f32(f32(base) * rate)))


def extract(game: Path, map_id: str, every_boss: bool = False) -> dict:
    """Everything `write` and `convert_models` need, plus what was left out and why."""
    from soulstruct.darksouls1r.maps import MSB
    src = Sources.open(game)
    tables, _ = scan_gameparam(src.root)
    src.path("paramdef/paramdef.paramdefbnd.dcx"), src.path("param/GameParam/GameParam.parambnd.dcx")
    msb = MSB.from_path(src.path(map_file(map_id)))
    script_map = f"{map_id[:6]}_00_00"  # block variants (m12_00_00_01) share their block's event script
    script = E.load_script(src, f"event/{script_map}.emevd.dcx", script_map)
    states = M.first_states(src.root)
    first = initial_state(script.evs, states)
    events = V.load(V.script_path(src.root, map_id))
    starts = V.instances(events)
    evented, played = M.enabled_characters(events, starts), M.character_clips(events, starts)
    for entity in kneeling(events, starts):
        played.setdefault(entity, set()).update(KNEEL_CLIPS)
    points = M.character_dummies(events, starts)
    signs = M.summon_signs(events, starts)
    fights, taken = boss_events(events, starts)
    single = single_deaths(events, starts)
    muted, scripted = mutes(events, starts, tables["SpEffectParam"].rows), given_effects(events, starts)
    first_ones = {p.name: k < e.initial_spawn_count for e in msb.spawners for k, p in enumerate(e.spawn_parts) if p is not None}
    later = initial_state(script.evs, states | {f for f in [*taken.values(), *(v["flag"] for v in fights.values())] if f})
    npcs, thinks = tables["NpcParam"].rows, tables["NpcThinkParam"].rows
    areas = tables["GameAreaParam"].rows
    behaviors: dict[int, dict[int, dict]] = defaultdict(dict)
    for rid, row in tables["BehaviorParam"].rows.items():
        behaviors[int(row["variationId"])][int(row["behaviorJudgeId"])] = dict(row, _id=rid)
    facts = {p["msb_part"]: p for p in N.character_placements(msb)}
    talks = talk_scripts.people(src, script_map, facts.values())
    goals = H.battle_goals(src, script_map)
    people = H.residents(src.root, map_id, facts, npcs, talks) if map_id in H.RESIDENTS else None
    rule = H.RESIDENTS.get(map_id, H.Residents())
    sources, actors, excluded, rejected, keys = {}, [], defaultdict(list), {}, {}
    projectiles, attack_ids, rates = {}, set(), {}
    for p in msb.characters:
        npc, think, f = npcs.get(int(p.character_id)), thinks.get(int(p.ai_id)), facts[p.name]
        entity = int(p.entity_id) if p.entity_id > 0 else 0
        if people is not None and entity not in people:
            excluded["of the hand-written module"].append(p.name)
            continue
        boss, talk = entity in BOSSES or every_boss and entity in fights, int(f["talk_id"] or 0)
        why = "invader (not part of the port)" if entity in H.INVADERS else \
            None if boss or entity in rule.also or entity in STAGED else "boss" if entity in fights else H.exclusion(f, npc, talks, signs) if p.model.name == HUMAN and npc and think \
            else exclusion(p.model.name, npc, think, talk, talk in talks, int(p.character_id) in ORDINARY_NPCS)
        if why:
            excluded[why].append(p.name)
            continue
        # A map with a hand-written module keeps the numbers it was tuned with, its people too.
        own, armour = (standing_rates(npc, tables["SpEffectParam"].rows), npc_defense(npc)) if people is None else ({}, defense(npc, True))
        if own:
            rates[int(p.character_id)] = own
        own = own or NO_RATES
        if p.model.name == HUMAN:
            row = person(p, f, npc, think, H.human(tables, f["chara_init"], npc, H.goal_requests(goals, int(think["battleGoalID"]))))
            flags = HIDDEN | HELPER if entity in signs else gate_flags(first.state.get(entity, {}))
            row["flags"] |= flags | ways(npc, think) | FRIENDLY * (int(npc["teamType"]) == H.FRIENDLY_TEAM) | EVENTED * bool(flags & HIDDEN) | SPEAKER * (talk in talks)
            row.update(talk=talk if talk in talks else 0, event_clips=sorted(played.get(entity, ())),
                       lots=[I.read_lot(tables, i).to_dict() for i in I.lot_chain(tables, int(npc["itemLotId_1"]))])
            keys[row["key"]] = p.name
            actors.append(row)
            continue
        model, offset = p.model.name, int(npc["animIdOffset"])
        if model not in sources:
            sources[model] = model_source(src, model)
        source = sources[model]
        if not source["meshes"]:
            excluded["no mesh, drawn by effects only"].append(p.name)
            continue
        variation = int(npc["behaviorVariationId"])
        clips, shots, bad, quiet = attack_clips(source, offset, behaviors[variation], tables,
                                                 LAST_BOSS_ATTACK if boss else LAST_ATTACK, model in ROLLERS)
        sets, switches = stances(source, npc, tables["SpEffectParam"].rows, scripted.get(entity, ()))
        for o in {s["offset"] for s in sets} - {offset}:
            more, other_shots, other_bad, _ = attack_clips(source, o, behaviors[variation], tables)
            clips, bad = clips + [c for c in more if c not in clips], bad + other_bad
            shots += [x for x in other_shots if x not in shots]
        if sets:
            clips = stance_attacks(source, sets, switches, clips)
        if clips and not shots and not strikes(behaviors[variation], tables):
            bad, clips = bad + ["none of its AtkParam_Npc rows exists"], []
        elif not sets and not boss:
            if people is not None:
                quiet = [c for c in quiet if c not in MODULE_LACKS.get(model, ())]
            clips = sorted((clips + quiet)[:MAX_ATTACKS])  # its script plays them like any other: without them it waits for nothing
        if bad:
            rejected[f"{model}+{offset}"] = bad
        for s in shots:
            projectiles.setdefault(s["bullet"], projectile(tables, s["bullet"]))
        for row in behaviors[variation].values():
            if int(row["refType"]) == 0:
                attack_ids.add(int(row["refId"]))
        key = entity or save_key(p.name, map_id)
        if key in keys:
            raise ValueError(f"{map_id}: {p.name} and {keys[key]} share the save key {key}")
        keys[key] = p.name
        guard = [e for e in source["tae"].get(GUARD, ()) if e.type == 0 and len(e.params) >= 12
                 and struct.unpack_from("<3i", e.params) == (3, 0, 500)]
        flags = gate_flags(first.state.get(entity, {})) | STAGED.get(entity, 0) if entity else 0
        if flags & HIDDEN and not gate_flags(later.state.get(entity, {})) & HIDDEN:
            flags &= ~HIDDEN                           # it takes a dead boss's place: until then the script hides it
        if not first_ones.get(p.name, True):
            flags |= HIDDEN | EVENTED                  # its spawner brings it
        flags |= NO_RESPAWN * bool(npc["disableRespawn"]) | ADMIRER * bool(think["thinkAttr_doAdmirer"])
        flags |= BODILESS * source["bodiless"]
        flags |= FLIES * (int(npc["moveType"]) in FLYING)
        flags |= ways(npc, think) | SETTLES * (int(npc["moveType"]) in WALKING and not flags & (HIDDEN | HELD) and not boss)
        flags |= DROPS * (model[0] == "c" and not flags & (FLIES | BOSS))
        flags |= SPEAKER * (talk in talks) | FRIENDLY * (entity in rule.also or entity in STAGED and not flags & HELPER or talk in talks and int(npc["teamType"]) == H.FRIENDLY_TEAM)
        # The state of an NPC's story decides on every visit whether it is here: the runtime asks the map's script.
        # A spawner brings back whoever the script put away (the Four Kings).
        flags |= SHOOTS * bool(shots) | EVENTED * (bool(flags & HIDDEN) and (entity in evented or talk in talks or p.name in first_ones))
        fight = fights.get(entity, dict(name=-1, flag=taken.get(entity, single.get(entity, 0)), clips=set())) if boss else None
        if boss:
            flags |= BOSS | PROP * (int(think["battleGoalID"]) == NO_GOAL)
        actors.append(dict(
            part=p.name, model=model, entity=entity or -1, key=key, mask=npc_display_mask(npc), souls=int(npc["getSoul"]),
            npc=int(p.character_id), think=int(p.ai_id), goal=int(think["battleGoalID"]), offset=offset, flags=flags,
            undying=any(e["stateInfo"] == UNDYING_STATE for k in range(8) if (e := tables["SpEffectParam"].rows.get(npc[f"spEffectID{k}"]))),
            idle_clip=resolved(f["default_animation"], offset, source["clips"]) or f["default_animation"] if f["default_animation"] else 0,
            hp=float(whole(npc["hp"], own["health"][0], 1)),
            defense=[f32(x * own["defense"][max(0, i - 3)]) for i, x in enumerate(armour)],
            eye=float(think["eye_dist"]), fov=float(think["eye_angY"]),
            stamina=float(whole(npc["stamina"], own["stamina"][0])), stamina_regen=float(npc["staminaRecoverBaseVel"]),
            guard=float(npc["physGuardCutRate"]), guard_stability=float(npc["staminaGuardDef"]),
            poise=float(npc["superArmorDurability"]), poise_recovery=float(npc["superArmorRecoverCorrection"]),
            radius=float(npc["hitRadius"]), height=float(npc["hitHeight"]),
            guard_start=guard[0].start if guard else 0.0, guard_end=guard[0].end if guard else 0.0,
            event_clips=sorted(played.get(entity, ())) if entity else [], attacks=clips[:MAX_ATTACKS], shots=shots, variation=variation,
            stances=sets, switches=switches, event_dummies=sorted(points.get(entity, ())) if entity else [],
            # Native 0x3FD370: itemLotId_1 alone, with every consecutive row after it.
            lots=[I.read_lot(tables, i).to_dict() for i in I.lot_chain(tables, int(npc["itemLotId_1"]))],
            position=f["position_runtime"], yaw=f["yaw_runtime_rad"],
            boss=fight and dict(name=fight["name"], flag=fight["flag"], turn=float(npc["turnVellocity"]),
                                souls=int(areas[entity]["bonusSoul_single"]) if entity in areas and fight["flag"] else 0),
            requests=sorted(fight["clips"]) if boss else [], observed=BOSSES.get(entity, ()), npc_row=dict(npc),
            draw_groups=_draw_groups(p), human=None, talk=talk if talk in talks else 0))
    used = script_behaviors(events, starts, tables)
    attack_ids.update(attack for _, attack, _, _ in used if attack)
    for _, _, bullet, _ in used:
        if bullet:
            projectiles.setdefault(bullet, projectile(tables, bullet))
    attack_ids.update(a for x in projectiles.values() for a in (x["attack"], *bullet_attacks(tables, x["bullet"])))
    room = MAX_PLACED - sum(not a["flags"] & (HIDDEN | BOSS) for a in actors)
    for a in sorted((a for a in actors if a["flags"] & EVENTED and not a["flags"] & (BOSS | PERSON | SPEAKER)), key=lambda a: a["key"])[max(0, room):]:
        a["flags"] &= ~EVENTED
        excluded["no room for a hidden enemy"].append(a["part"])
    places = [dict(talk=f["talk_id"], position=f["position_runtime"], yaw=f["yaw_runtime_rad"], name=H.PLACE_NAMES[f["talk_id"]])
              for f in facts.values() if f["model"] == ANCHOR and f["talk_id"] in rule.places]
    if {a["talk"] for a in places} != rule.places:
        raise ValueError(f"{map_id}: a speaking place is not on the map")
    rows = tables["AtkParam_Npc"].rows
    return dict(map=map_id, places=places, actors=sorted(actors, key=lambda a: a["key"]),
                attacks=[attack_row(i, rows[i]) for i in sorted(attack_ids) if i in rows],
                spawners=spawners(msb, {part: key for key, part in keys.items()}),
                mutes=[(k, *m) for k in sorted(muted) if k in BOSSES and k in keys for m in muted[k]], rates=rates,
                heals=heals(sources, tables["SpEffectParam"].rows), behaviors_used=used,
                projectiles=[projectiles[k] for k in sorted(projectiles)], excluded=dict(excluded), rejected=rejected,
                undecided=dict(first.undecided), sources=src.manifest(), clips=sources, tables=tables,
                behaviors=dict(behaviors))


def person(p, f: dict, npc: dict, think: dict, human: dict) -> dict:
    """The row of an assembled human; what its NpcParam leaves at zero comes from the human's own section."""
    return dict(part=p.name, model=H.alias(p.entity_id), entity=p.entity_id, key=p.entity_id, mask=H.display_mask(human), souls=int(npc["getSoul"]),
                npc=int(p.character_id), think=int(p.ai_id), goal=int(think["battleGoalID"]), offset=0,
                flags=PERSON | NO_RESPAWN * bool(npc["disableRespawn"]) | ADMIRER * bool(think["thinkAttr_doAdmirer"]),
                idle_clip=f["default_animation"] or 0, hp=1.0, defense=[0.0] * 7, eye=float(think["eye_dist"]),
                fov=float(think["eye_angY"]), stamina=0.0, stamina_regen=0.0, guard=0.0, guard_stability=0.0, poise=0.0,
                poise_recovery=0.0, radius=H.HUMAN_RADIUS, height=H.HUMAN_HEIGHT, guard_start=0.0, guard_end=1.0, shots=[],
                attacks=[], variation=0, stances=[], switches=[], event_dummies=[], position=f["position_runtime"],
                yaw=f["yaw_runtime_rad"], boss=None, requests=[], observed=(), npc_row=dict(npc), draw_groups=_draw_groups(p),
                human=human)


def talk_ids(d: dict) -> list[int]:
    return sorted({a["talk"] for a in d["actors"] + d["places"] if a["talk"]})


def pack(d: dict) -> bytes:
    npcs, attacks, slots, lots, shots, sets, bosses = [], [], [], [], [], [], []
    humans = [H.pack_human(a["key"], a["human"]) for a in d["actors"] if a["human"]]
    speakers = [F.ENCOUNTER_SPEAKER.pack(a["key"], a["talk"], F.fixed_str(H.name(a["key"]), 32)) for a in d["actors"] if a["talk"]]
    places = [F.ENCOUNTER_ANCHOR.pack(a["talk"], *a["position"], a["yaw"], F.fixed_str(a["name"], 32)) for a in d["places"]]
    for a in d["actors"]:
        if a["boss"]:
            bosses.append(F.ENCOUNTER_BOSS.pack(a["key"], a["boss"]["flag"], a["boss"]["souls"], a["boss"]["name"],
                                                a["boss"]["turn"]))
        sets += [F.ENCOUNTER_STANCE.pack(a["key"], s["effect"], s["offset"], s["initial"] | 2 * s["wet"]) for s in a["stances"]]
        npcs.append(F.ENCOUNTER_NPC.pack(
            F.fixed_str(a["part"], 16), F.fixed_str(a["model"], 8), a["entity"], a["key"], a["mask"], a["souls"], a["npc"],
            a["think"], a["goal"], a["offset"], a["idle_clip"], a["flags"], len(a["attacks"]),
            *(a["attacks"] + [0] * (MAX_ATTACKS - len(a["attacks"]))), a["hp"], *a["defense"], a["eye"], a["fov"],
            a["stamina"], a["stamina_regen"], a["guard"], a["guard_stability"], a["poise"],
            a["poise_recovery"], a["radius"], a["height"], a["guard_start"], a["guard_end"]))
        for lot in a["lots"]:
            lots.append(F.ENCOUNTER_LOT.pack(a["key"], lot["lot"], lot["get_item_flag"] or 0, len(slots), len(lot["slots"]),
                                            lot["rarity"]))
            slots += [F.ENCOUNTER_SLOT.pack(LOOT_CATEGORY[s["category"]], s["item"] or 0, s["count"], s["base_point"],
                                            s["slot_flag"] or 0) for s in lot["slots"]]
    for a in d["attacks"]:
        attacks.append(F.ENCOUNTER_ATTACK.pack(a["id"], a["physical"], a["stamina"], a["magic"], a["fire"], a["lightning"],
                                               a["poise"], a["unblockable"], a["attribute"], a["damage_level"], a["undodged"]))
    for b in d["projectiles"]:
        shots.append(F.ENCOUNTER_SHOT.pack(*(b[k] for k in F.ENCOUNTER_SHOT_FIELDS)))
    spawns = []
    for e in d["spawners"]:
        if len(e["places"]) > 4 or len(e["keys"]) > 32:
            raise ValueError(f"spawner {e['entity']}: {len(e['places'])} places and {len(e['keys'])} characters, the record holds 4 and 32")
        spawns.append(F.ENCOUNTER_SPAWNER.pack(
            *(e[k] for k in ("entity", "limit", "most", "least_new", "most_new", "least_wait", "most_wait", "initial")),
            len(e["places"]), len(e["keys"]), *(v for q in e["places"] for v in q), *(0.0,) * (24 - 6 * len(e["places"])),
            *e["keys"], *(0,) * (32 - len(e["keys"]))))
    w = F.ContainerWriter(F.ENCOUNTER_MAGIC, F.ENCOUNTER_VERSION)
    for tag, rows in (("NPCS", npcs), ("ATKN", attacks), ("SHOT", shots), ("LOTS", lots), ("SLOT", slots), ("STNC", sets),
                      ("BOSS", bosses), ("HUMN", humans), ("SPKR", speakers), ("ANCH", places), ("SPWN", spawns),
                      ("MUTE", [F.ENCOUNTER_MUTE.pack(*m) for m in d["mutes"]]),
                      ("RATE", [F.ENCOUNTER_RATES.pack(npc, *(v for k in F.ENCOUNTER_RATE_FIELDS for v in d["rates"][npc][k]))
                                for npc in sorted(d["rates"])]),
                      ("HEAL", [F.ENCOUNTER_HEAL.pack(*h) for h in d["heals"]]),
                      ("BHVR", [F.ENCOUNTER_BEHAVIOR.pack(*b) for b in d["behaviors_used"]])):
        w.add_section(tag, b"".join(rows), len(rows))
    return w.build()


def placed(d: dict) -> list[dict]:
    """The actors the runtime places: a hidden one only when an event can show it."""
    return [a for a in d["actors"] if not a["flags"] & HIDDEN or a["flags"] & EVENTED]


def model_clips(d: dict, model: str, extra=()) -> list[int]:
    """The clips the runtime can play on the placed actors of a model."""
    clips = d["clips"][model]["clips"]
    out = {GUARD, 500 if 500 in clips else 0}
    victim = victim_clips(model)
    for a in placed(d):
        if a["model"] == model:
            for offset in {a["offset"], *(s["offset"] for s in a["stances"])}:
                own = (*BOSS_CLIPS, *range(FIRST_ATTACK, LAST_BOSS_ATTACK + 1), *a["requests"], *GOAL_CLIPS.get(model, ())) if a["boss"] else ()
                out.update(resolved(b, offset, clips) for b in (*LOCOMOTION, *REACTIONS, *STEPS, *victim, *a["event_clips"], *own, *extra,
                                                                    *(FALLING if a["flags"] & DROPS else ()),
                                                                    *(REVIVAL if a.get("undying") else ())))
            out.update(a["attacks"])
            out.add(a["idle_clip"])
    return sorted(c for c in out if c in clips)


def attack_volumes(source: dict, clips: list[int], behaviors: dict[int, dict], atk_rows: dict) -> tuple[dict, dict, list]:
    """BehaviorParam and AtkParam_Npc rows the exported clips use, without hit slots the model cannot place."""
    judges = {struct.unpack_from("<3i", e.params)[2] for c in clips for e in source["tae"].get(c, ())
              if e.type in (N.TAE_ATTACK, N.TAE_BULLET) and len(e.params) >= 12}
    used = {int(r["_id"]): r for j, r in behaviors.items() if j in judges}
    refs, rows, dropped = {int(d.reference_id) for d in source["dummies"]}, {}, []
    for rid, r in list(used.items()):
        aid = int(r["refId"])
        if int(r["refType"]) != 0:
            continue
        if aid not in atk_rows:
            dropped.append(f"behavior {rid}: no AtkParam_Npc {aid}")
            del used[rid]
            continue
        row = rows[aid] = dict(atk_rows[aid])
        for h in range(4):
            points = [int(row[f"hit{h}_DmyPoly{k}"]) for k in (1, 2)]
            if float(row[f"hit{h}_Radius"]) > 0 and any(p >= 0 and p not in refs for p in points):
                dropped.append(f"attack {aid} hit {h}: no dummy {[p for p in points if p >= 0 and p not in refs]}")
                row[f"hit{h}_Radius"] = 0.0
    return used, rows, dropped


def merged_behaviors(model: str, actors: list[dict], behaviors: dict, atk_rows: dict) -> tuple[int, dict, dict]:
    """One behavior set for a model file: the commonest placed variation, with the judges only another one has.
    Another variation may differ in damage (its placements then hit with the commonest one's), never in hit shape."""
    count = Counter(a["variation"] for a in actors).most_common()
    main, rows, merged = count[0][0], dict(behaviors[count[0][0]]), {}
    for variation, placements in count[1:]:
        merged[variation] = dict(placements=placements, damage_of=main)
        for judge, row in behaviors[variation].items():
            own = rows.get(judge)
            if own is None:
                rows[judge] = dict(row, variationId=main)  # the export reads one variation
                continue
            a, b = (atk_rows.get(int(r["refId"]), {}) if int(r["refType"]) == 0 else dict(ref=r["refId"]) for r in (own, row))
            if any(a[f] != b.get(f) for f in a if f.startswith(("hit", "ref"))):
                raise ValueError(f"{model}: variations {main} and {variation} differ in the hits of judge {judge}")
    return main, rows, merged


def convert_models(game: Path, map_dir: Path, cache: Path, tex3ds: Path, d: dict, models=None, jobs: int = 4,
                   player: Path | None = None) -> dict:
    from soulstruct.containers import Binder
    from .. import character as C, textures as T
    from ..animation_patch import append_hkx_alias
    from ..model_reduction import Reduction
    from ..profiles import PROFILES
    from ..validate import validate_character_bytes
    converter = T.Tex3dsConverter(tex3ds, cache / "textures", jobs)
    report = {}
    people = {a["model"]: a for a in placed(d) if a["human"]}
    if any(m in people for m in models or people):
        source, donor = H.Source(Sources.open(game), d["tables"]), ((player or map_dir.parents[1] / "chars/c0000") / "c0000.dsa").read_bytes()
        for model in models or sorted(people):
            if model in people:
                report[model] = H.convert(source, people[model], map_dir / "chars" / model, converter, donor)
    for model in models or sorted({a["model"] for a in placed(d)}):
        if model in people:
            continue
        actors, source = [a for a in placed(d) if a["model"] == model], d["clips"][model]
        variation, rows, merged = merged_behaviors(model, actors, d["behaviors"], d["tables"]["AtkParam_Npc"].rows)
        clips = model_clips(d, model)
        aliases = {c: source["aliases"][c] for c in clips if c in source["aliases"]}
        motions = sorted((set(clips) - set(aliases)) | set(aliases.values()))
        behaviors, attacks, dropped = attack_volumes(source, clips, rows, d["tables"]["AtkParam_Npc"].rows)
        out = map_dir / "chars" / model
        instances = [(a["part"], a["position"], a["yaw"], tuple(a["draw_groups"]), a["entity"], a["mask"]) for a in actors]
        known = {int(x.reference_id) for x in source["dummies"]}
        points = {ref for a in actors for ref in a["event_dummies"]} & known
        shots = [s for a in actors for s in a["shots"] if s["dummy"] >= 0]
        muzzles = {s["dummy"] for s in shots}
        unknown = muzzles - known
        dropped += [f"shot from dummy {ref}, which the model has not" for ref in sorted(unknown)]
        boss = next((a for a in actors if a["boss"]), None)
        combat = dict(behavior_variation=variation, behavior_rows=behaviors, atk_rows=attacks, export_ragdoll=False,
                      first_duplicate_dummy=True,
                      extra_dummy_refs=(muzzles & known) | points |
                      {ref for a in actors for ref in a["observed"]},
                      fixed_dummy_root=True, skip_missing_points=True,
                      # A bullet that does not turn to its target leaves along its muzzle (enemy_bullets.py, `aimed`).
                      directed_dummies=points | {s["dummy"] for s in shots if not d["tables"]["Bullet"].rows[s["bullet"]]["lockShootLimitAng"]},
                      fixed_dummy_bones={int(x.reference_id): x.parent_bone_index for x in source["dummies"]
                                         if x.attach_bone_index < 0})
        if boss:
            combat.update(npc_param_id=boss["npc"], npc_row=boss["npc_row"])
            if not boss["flags"] & PROP or boss["boss"]["flag"]:  # one that can be hurt
                binder = Binder.from_path(game / "chr" / f"{model}.chrbnd.dcx")
                combat.update(export_ragdoll=True)
                if any(e.name.lower().endswith(".hkxpwv") for e in binder.entries):  # else no body belongs to a part
                    combat.update(volume_flags=[p["group"] | p["collision_mask"] << 8 for p in part_volumes(
                        binder, f"{model}.hkx", d["tables"]["RagdollParam"])])
        path = out / f"{model}.dsa"

        def convert(reduce=None):
            return C.convert_character(game / "chr", model, instances, out, converter, PROFILES["low"], tuple(motions),
                                       combat=combat, skin_filter=reduce, dense_fur=True)
        fit, reduction = Reduction(BOSS_BONES, BOSS_TRIANGLES), {}
        result = convert(fit.capture)
        if result.stats["triangles"] > (BOSS_TRIANGLES if boss else HEAVY_TRIANGLES) or \
                boss and result.stats["bones"] > BOSS_BONES:
            fit.decide(path.read_bytes())
            result = convert(fit.apply)
            path.write_bytes(fit.finish(path.read_bytes()))
            reduction = fit.report
        blob = path.read_bytes()
        for alias, motion in sorted(aliases.items()):
            blob = append_hkx_alias(blob, alias, motion, source["tae"][alias])
        path.write_bytes(blob)
        validation = validate_character_bytes(blob, out)
        report[model] = dict(bytes=len(blob), clips=len(clips), placed=len(actors), aliases=aliases, dropped=dropped,
                             variations=merged, reduction=reduction,
                             errors=validation["errors"], stats=result.stats)
    return report


def summary(d: dict) -> dict:
    names = {HIDDEN: "hidden", HELD: "held", WAITS: "waits", EVENTED: "evented"}
    gates = defaultdict(list)
    for a in d["actors"]:
        for bit, name in names.items():
            if a["flags"] & bit:
                gates[name].append(a["part"])
    return dict(map=d["map"], enemies=len(d["actors"]), placed=len(placed(d)),
                models=dict(Counter(a["model"] for a in placed(d))), gates=dict(gates), excluded=d["excluded"],
                bosses={a["entity"]: a["model"] for a in d["actors"] if a["boss"]},
                spawners={e["entity"]: len(e["keys"]) for e in d["spawners"]}, mutes=d["mutes"], heals=d["heals"],
                rejected_attacks=d["rejected"], undecided_tests=d["undecided"], attacks=len(d["attacks"]),
                projectiles=len(d["projectiles"]), sources=d["sources"])


def main(argv=None) -> int:
    import argparse
    ap = argparse.ArgumentParser(description="encounters.dse and the enemy models of one map")
    ap.add_argument("--game-dir", type=Path, required=True)
    ap.add_argument("--map", required=True)
    ap.add_argument("--map-dir", type=Path, required=True, help="converted map: maps/<map>")
    ap.add_argument("--cache", type=Path)
    ap.add_argument("--tex3ds", type=Path)
    ap.add_argument("--player", type=Path, help="shared player folder (chars/c0000), when it is not in this data root yet")
    ap.add_argument("--models", nargs="*", help="only these models (default: every placed one)")
    ap.add_argument("--every-boss", action="store_true",
                    help="place the bosses that are not in BOSSES yet too, to see what each still lacks")
    ap.add_argument("--data-only", action="store_true", help="encounters.dse without the models")
    ap.add_argument("--report", type=Path)
    args = ap.parse_args(argv)
    d = extract(args.game_dir, args.map, args.every_boss)
    args.map_dir.mkdir(parents=True, exist_ok=True)
    (args.map_dir / "encounters.dse").write_bytes(pack(d))
    report = summary(d)
    if not args.data_only:
        if not (args.cache and args.tex3ds):
            ap.error("the models need --cache and --tex3ds")
        report["converted"] = convert_models(args.game_dir, args.map_dir, args.cache, args.tex3ds, d, args.models,
                                             player=args.player)
        report["speech"] = talkers.speech(args.game_dir, args.map, args.map_dir,
                                          talk_ids(d), args.cache)
    if args.report:
        args.report.write_text(json.dumps(report, indent=1, default=str) + "\n")
    print(json.dumps({k: report[k] for k in ("map", "enemies", "placed", "models", "undecided_tests")}))
    return 1 if any(m["errors"] for m in report.get("converted", {}).values()) else 0


if __name__ == "__main__":
    raise SystemExit(main())

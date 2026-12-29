"""The event script of any map as data: `<map>/events.dsq` (formats: EVENT_*, readers in src/gameplay/events).

The hand-written maps keep their C++ events and run only the part of this file that concerns their people (people.RESIDENTS);
every other map runs all of it. It holds the EMEVD tables with their raw
argument bytes, every event start the script can reach (`emevd.instances`), and what the instructions name: regions,
objects with their dummies, clips and moving parts, ObjActs with their ObjActParam rows, ladders, switchable map
collision, visual effects, the messages and boss names shown and the flags that are forgotten with the map or at a rest.
The messages are game text, so the file stays local like every converted asset.

    python -m dsconv.gameplay.map_events --game-dir <DSR> --map m10_00_00_00 --map-dir <data>/maps/m10_00_00_00

Which instructions run is the runtime's own table (gameplay/events/event_support.h); nothing is left out here.
"""
from __future__ import annotations

import argparse
import json
import math
import struct
from collections import Counter, defaultdict
from pathlib import Path
from types import SimpleNamespace

import numpy as np

from .. import breakables as B, coords, emevd as V, formats as F, lifts as L, map_zones, scripted_objects as SO
from ..gamedir import map_file
from ..object_collision import UnsupportedShape
from . import npc_data as N, people, talk_scripts, world_flags

EVENT_TEXT, NAME_FMG = "Event_text", "NPC_name"
PROMPTS = {(3, 5): 24, (3, 18): 24, (3, 19): 24, (2007, 1): 0, (2007, 3): 0, (2007, 4): 0}
TENDENCY = (3, 11)
SUMMON_SIGN = (2003, 25)            # sign kind, character, region, flag when called, flag when sent away
TRAVEL = (2002, 4)                             # PlayCutsceneAndMoveSpecificPlayer
CHARACTER_STATE, SET_FLAG, TEST_FLAG = (2004, 5), (2003, 2), (3, 0)
# Skip the next lines, whose number is the first argument.
SKIPS = {(1000, 1), (1000, 3), (1000, 5), (1000, 7), (1003, 1), (1003, 3), (1003, 5), (1003, 7), (1005, 1), (1005, 2)}
CONDITIONS_BELOW = 1000                        # categories 0..11 add one condition
WAITS = {(1001, 0), (1001, 1), (1001, 2), (2003, 1), (2003, 18), (2003, 44), (2003, 46)}  # may add a timer to MAIN
OPENS_DEG, OPENS_M = 5.0, 0.05                 # as animated_objects: the pose leaves the closed place


def online_flags(events: dict, instances: list) -> set[int]:
    """Flags only events of the online world tendency turn on (Gravelord phantoms): always off here."""
    setters = defaultdict(list)
    for inst in instances:
        lines = events[inst.event].resolved(inst.args)
        tendency = any(i.kind == TENDENCY for i in lines)
        for i in lines:
            if i.kind == SET_FLAG and i.args[4]:
                setters[i.int(0)].append(tendency)
    return {flag for flag, by in setters.items() if all(by)}


def enabled_characters(events: dict, instances: list) -> set[int]:
    """Character entities some event of this map can make appear without the online world tendency."""
    online, out = online_flags(events, instances), set()
    for inst in instances:
        lines = events[inst.event].resolved(inst.args)
        if any(i.kind == TENDENCY or i.kind == TEST_FLAG and i.args[1] and i.int(4) in online for i in lines):
            continue
        out.update(i.int(0) for i in lines if i.kind == CHARACTER_STATE and i.args[4])
    return out


def summon_signs(events: dict, instances: list) -> set[int]:
    """Characters whose white summon sign some event of this map places. The other sign kinds are invasions."""
    return {i.int(4) for inst in instances for i in events[inst.event].resolved(inst.args)
            if i.kind == SUMMON_SIGN and i.int(0) == 0}


def character_clips(events: dict, instances: list) -> dict[int, set[int]]:
    """Character entity -> clips the script plays on it."""
    out = defaultdict(set)
    for inst in instances:
        for i in events[inst.event].resolved(inst.args):
            if i.kind in V.CLIPS:
                at, clips = V.CLIPS[i.kind]
                out[i.int(at)].update(c for o in clips if (c := i.int(o)) >= 0)
    return dict(out)


def character_dummies(events: dict, instances: list) -> dict[int, set[int]]:
    """Character entity -> its dummy points an action button or a move of the script names."""
    out = defaultdict(set)
    for inst in instances:
        for i in events[inst.event].resolved(inst.args):
            if i.kind in V.DUMMIES:
                entity, at, code = V.DUMMIES[i.kind]
                if (ref := struct.unpack_from("<" + code, i.args, at)[0]) >= 0:
                    out[i.int(entity)].add(ref)
    return dict(out)


def condition_slots(event: V.Event) -> int:
    return sum(i.category < CONDITIONS_BELOW or i.kind in WAITS for i in event.instructions)


def region(r) -> tuple:
    linear, _ = coords.msb_matrix((0, 0, 0), r.rotate)
    x, z = linear[:, 0] * coords.MIRROR, linear[:, 2] * coords.MIRROR
    shape = r.shape
    kind = type(shape).__name__
    if kind == "BoxShape":
        code, size = F.EVENT_REGION_BOX, (shape.width, shape.height, shape.depth)
    elif kind == "SphereShape":
        code, size = F.EVENT_REGION_SPHERE, (shape.radius, 0, 0)
    elif kind == "CylinderShape":
        code, size = F.EVENT_REGION_CYLINDER, (shape.radius, shape.height, 0)
    elif kind == "PointShape":
        code, size = F.EVENT_REGION_POINT, (0, 0, 0)
    else:
        raise ValueError(f"region {r.entity_id}: shape {kind}")
    flat = [float(v) for a in (x, z) for v in (a[0], a[2])]
    return (int(r.entity_id), code, *coords.game_point_to_runtime(r.translate).tolist(), *flat, *map(float, size))


def travels(game: Path, map_id: str, msb, lines_at: list) -> list[tuple]:
    """Where cutscenes leave the player. The region lies in the map they end in, or in this one: both share the world's
    coordinates (Sen's Fortress names the landing of its way to Anor Londo)."""
    from soulstruct.darksouls1r.maps import MSB
    out, places = {}, {map_id: {int(r.entity_id): r for r in msb.regions}}
    for i in (i for lines in lines_at for i in lines if i.kind == TRAVEL):
        entity, area, block = i.int(8), i.args[12], i.args[13]
        target = f"m{area:02}_{block:02}_00_00"
        if target not in places:
            places[target] = {int(r.entity_id): r for r in MSB.from_path(game / map_file(target)).regions}
        r = places[target].get(entity) or places[map_id].get(entity)
        if r is not None:                      # a missing one keeps its event from running
            out[entity] = (entity, area * 100 + block, *coords.game_point_to_runtime(r.translate).tolist(),
                           float(coords.game_yaw_to_runtime(r.rotate[1])))
    return [out[e] for e in sorted(out)]


# Native 0x4CF4E0: what the button does at a corpse and at a chest.
TREASURE_PROMPTS = 10010101, 10010107
SIGN_TEXTS = 50000000, 140010       # the prompt at a white summon sign (0x4CABF0) and the notice after it is used
HEALTH_BAR, NAME_TEXT = (2003, 11), 1 << 28    # a bar's NPC_name text has its id plus NAME_TEXT among the messages
# Events of the common script: a flag -> item lots (970: a defeat, up to three; 911, 890, 910: a gift), a character's death
# with its flag -> an item lot, and the first state of every NPC.
FLAG_LOTS, DEATH_LOT, NPC_STATES = (970, 911, 890, 910), 960, 50
# ... and the covenants: an oath plays the player's clips and turns the flag a talk set for it off again, which that talk waits for
# (840); a flag per covenant while the player is in it, which the lists of the talks ask for (870); absolution (770), whether there
# is something to forgive (772), and the guardians of the forest killed, which the forest's covenant does not forgive (745).
OATH, MEMBER, SINS = 840, 870, (770, 772, 745)


def treasures(game: Path, msb, index: dict) -> list[tuple]:
    """MSB treasures of parts that exist: (entity, OBJC row, lots, place, where it shines, flags)."""
    from soulstruct.containers import Binder
    from ..character import _anim_id
    from ..flver_reader import read_flver
    from ..treasure_visuals import bind_point, object_point
    models, points, out = {}, {}, []
    for t in msb.treasures:
        part = t.treasure_part
        lots = [int(v) for v in (t.item_lot_1, t.item_lot_2, t.item_lot_3, t.item_lot_4, t.item_lot_5) if int(v) > 0]
        if part is None or type(part).__name__ != "MSBObject" or not lots:
            continue                           # MSBDummyObject parts are not placed by the game (KB 22)
        if len(lots) > 2:
            raise ValueError(f"treasure {part.name}: {len(lots)} lots")
        model, clip = part.model.name, int(part.default_animation)
        if model not in models:
            entries = Binder.from_path(game / "obj" / f"{model}.objbnd.dcx").entries
            flver = next(e.data for e in entries if e.name.lower().endswith(".flver"))
            anibnd = next((e.data for e in entries if e.name.lower().endswith(".anibnd")), None)
            models[model] = anibnd and Binder.from_bytes(anibnd), read_flver(flver, from_bytes=True)
        if (model, clip) not in points:
            # ObjShineTreasureSlot 0x318DD2: dummy 90 in the pose of the part.
            anibnd, flver = models[model]
            attached = any(d.reference_id == 90 and d.attach_bone_index >= 0 for d in flver.dummies)
            posed = anibnd and any(_anim_id(e.name) == clip and e.name.lower().endswith(".hkx") for e in anibnd.entries)
            points[model, clip] = object_point(anibnd, flver, clip, False) if attached and posed else bind_point(flver)
        at = coords.to_runtime_points(np.stack([np.zeros(3), points[model, clip]]),
                                      *coords.msb_matrix(part.translate, part.rotate, part.scale)).reshape(6)
        out.append((int(part.entity_id) if int(part.entity_id) > 0 else -1, index.get(part.name, -1), *(lots + [0])[:2],
                    *map(float, at), F.EVENT_TREASURE_HIDDEN * bool(t.is_hidden) | F.EVENT_TREASURE_CHEST * bool(t.is_in_chest)))
    return sorted(out)


def clip_facts(anibnd, wanted: set[int], bones: set[str] | None = None) -> dict[int, tuple[float, bool]]:
    """Clip id -> (seconds, its last pose leaves the reference pose the collision part was made in). `bones`: the ones
    that part follows, when the object also has moving parts of its own (lifts)."""
    import soulstruct.havok  # noqa: F401
    from soulstruct.havok.fromsoft.darksouls1r import AnimationHKX, SkeletonHKX
    from ..animated_objects import _angle_deg, _anim_id
    skeleton = next((e for e in anibnd.entries if "skeleton" in e.name.lower() and e.name.lower().endswith(".hkx")), None)
    if skeleton is None:
        return {}
    skel = skeleton.to_binary_file(SkeletonHKX).skeleton
    poses = skel.get_reference_poses()
    ref = [(list(p.translation), [p.rotation.x, p.rotation.y, p.rotation.z, p.rotation.w])
           for p in (poses[b.name] for b in skel.bones)]
    out = {}
    for e in anibnd.entries:
        name = e.name.lower()
        clip = _anim_id(e.name) if name.endswith(".hkx") and "skeleton" not in name else None
        if clip is None or clip not in wanted:
            continue
        ac = e.to_binary_file(AnimationHKX).animation_container
        last = (ac if ac.is_interleaved else ac.to_interleaved_container()).interleaved_data[-1]
        moved = False
        for track, bone in enumerate(ac.get_track_bone_indices()):
            if 0 <= bone < len(ref) and (bones is None or skel.bones[bone].name in bones):
                r = last[track].rotation
                moved |= _angle_deg([r.x, r.y, r.z, r.w], ref[bone][1]) >= OPENS_DEG
                moved |= float(np.linalg.norm(np.subtract(list(last[track].translation), ref[bone][0]))) >= OPENS_M
        out[clip] = (float(ac.hkx_animation.duration), moved)
    return out


def _cos(degrees: float) -> float:
    return math.cos(math.radians(degrees)) if 0 < degrees < 180 else -2.0


def shared_events(game: Path, events: dict, instances: list, said=(), entities=(), asked=()) -> tuple[dict, list]:
    """The map's script with what it needs of the common one, which the original runs on every map: the first state of
    every NPC (event 50, once a game), the item lots of a flag this map or a talk script of it sets (970: bosses, 911
    and 890: gifts) or of the death of one of its characters (960), and the covenants, where it sets a flag one of their
    events waits for or asks for a covenant. `said`, `asked`: the flags its talk scripts set and read. This port runs only
    the map's own script, so its first events do those: event 50 reads the states already. The rest of the common script
    (trophies, online play, New Game+) is not part of it.
    """
    common = V.load(Path(game) / "event" / "common.emevd.dcx")
    starts, (put, read) = V.instances(common), world_flags.used(events, instances)
    put, read = put | set(said), read | set(asked)
    words = lambda i: struct.unpack_from("<ii", i.args)
    # An oath ends the covenant the player was in, whichever it was: where one is taken, all their flags are kept.
    oaths, members = {words(i)[0] for i in starts if i.event == OATH}, {words(i)[1] for i in starts if i.event == MEMBER}
    own = [i for i in starts if i.event in (*FLAG_LOTS, OATH) and words(i)[0] in put or
           i.event == DEATH_LOT and words(i)[1] in entities or i.event == MEMBER and (put & oaths or read & members) or
           i.event in SINS and world_flags.used(common, [i])[1] & put]
    calls = tuple(V.Instruction(*V.RUN_EVENT, struct.pack("<ii", i.slot, i.event) + i.args) for i in own)
    first, taken = events[0], {i.event for i in own}
    if first.parameters or events.get(NPC_STATES, first).parameters or common[NPC_STATES].parameters or taken & set(events):
        raise ValueError("the script's first event cannot start the shared ones")
    events = {**events, **{e: common[e] for e in taken}, 0: V.Event(0, first.rest, calls + first.instructions, ())}
    earliest = events.get(NPC_STATES, events[0])
    events[earliest.id] = V.Event(earliest.id, earliest.rest, common[NPC_STATES].instructions + earliest.instructions, ())
    return events, V.instances(events)


def first_states(game: Path) -> set[int]:
    """The flags event 50 of the common script turns on in a new game: every NPC's first state."""
    common = V.load(Path(game) / "event" / "common.emevd.dcx")
    return {i.int(0) for i in common[NPC_STATES].instructions if i.kind == SET_FLAG and i.args[4]}


def residents_script(events: dict, residents: set[int], placed: set[int], said: set[int], asked: set[int], without=(), story=()) -> dict:
    """The part of a script that concerns `residents` (on a map whose module runs the rest): the events that name one of them,
    and those that name nobody and nothing `placed` on the map but share a flag with them or with their talk scripts. The
    first events start these alone and keep the instructions that name them or set a flag they read. `story`: more events."""
    names = lambda i: {i.int(at) for at, _ in V.ENTITIES.get(i.kind, ())}
    kept, others = [], []
    for inst in V.instances(events):
        if inst.event not in V.FIRST_EVENTS:
            named = set().union(*(names(i) for i in events[inst.event].resolved(inst.args)))
            if named & residents or inst.event in story:
                kept.append(inst)
            elif not named & placed and inst.event not in without:
                others.append(inst)
    put, read = world_flags.used(events, kept)
    put, read = put | said, read | asked
    for inst in others:
        sets, tests = world_flags.used(events, [inst])
        if (sets - {inst.event + inst.slot}) & read or tests & put:
            kept.append(inst)
    read |= world_flags.used(events, kept)[1]
    started = {(i.event, i.slot, i.args) for i in kept}

    def wanted(i) -> bool:
        if i.kind == V.RUN_EVENT:
            return (i.int(4), i.int(0), i.args[8:]) in started
        return bool(names(i) & residents) or i.kind == SET_FLAG and i.int(0) in read

    out = {e: events[e] for e in {i.event for i in kept}}
    for e in V.FIRST_EVENTS:
        if e not in events:
            continue
        lines = events[e].instructions
        if any(i.kind[0] < 1000 for i in lines):
            raise ValueError(f"event {e} waits for something: it cannot be cut")
        code = [None] * len(lines)
        for at in reversed(range(len(lines))):         # a skip counts what is left of the lines after it
            i = lines[at]
            if i.kind in SKIPS:
                count = sum(x is not None for x in code[at + 1:at + 1 + i.args[0]])
                code[at] = V.Instruction(*i.kind, bytes((count,)) + i.args[1:]) if count else None
            elif wanted(i):
                code[at] = i
        code = [i for i in code if i is not None]
        out[e] = V.Event(e, events[e].rest, tuple(code), events[e].parameters)
    return out


def residents_events(game: Path, map_id: str, src, npcs, msb, events: dict) -> tuple[dict, set[int], set[int], set[int]]:
    """(the people's part of the script of a map with a hand-written module, the people, flags their talks set, flags they read)"""
    rule = people.RESIDENTS[map_id]
    facts = {p["msb_part"]: p for p in N.character_placements(msb)}
    scripts = talk_scripts.people(src, map_id, facts.values())
    present = people.residents(game, map_id, facts, npcs, scripts)
    talks = rule.places | {p["talk_id"] for p in facts.values() if p["entity"] in present and p["talk_id"] in scripts}
    said, asked = world_flags.talk_flags(src, map_id, talks)
    places = {p["entity"] for p in facts.values() if p["talk_id"] in rule.places and p["entity"]}
    return residents_script(events, present | places, map_zones.entities(msb), said, asked, rule.without, rule.story), present, said, asked


def with_neighbours_events(game: Path, events: dict, other: str, started) -> dict:
    """The script and the events `started` of the map `other`, run from the first event as there."""
    theirs, first = V.load(V.script_path(game, other)), events[0]
    calls = tuple(V.Instruction(*V.RUN_EVENT, struct.pack("<ii", i.slot, i.event) + i.args)
                  for i in V.instances(theirs) if i.event in started)
    if not calls or set(started) & set(events):
        raise ValueError(f"{other}: events {sorted(started)} do not start there or are taken")
    return {**events, **{e: theirs[e] for e in started}, 0: V.Event(0, first.rest, first.instructions + calls, first.parameters)}


def gate(map_id: str) -> tuple[str, frozenset, frozenset] | None:
    """(the neighbour, its events, its objects): a wall of the neighbour's that stands in this map too (map_seams.GATES)."""
    from ..map_seams import GATES
    return next(((other, *what) for (other, name), what in GATES.items() if name == map_id), None)


def with_gate(game: Path, map_id: str, msb, events: dict) -> tuple[dict, SimpleNamespace]:
    """The script and the layout of a map with the wall of its neighbour, `gate`."""
    from soulstruct.darksouls1r.maps import MSB
    other, started, walls = gate(map_id)
    events, theirs = with_neighbours_events(game, events, other, started), MSB.from_path(game / map_file(other))
    named = {i.int(at) for inst in V.instances(events) if inst.event in started
             for i in events[inst.event].resolved(inst.args) for at, _ in V.ENTITIES.get(i.kind, ())}
    more = lambda what: [x for x in getattr(theirs, what) if int(x.entity_id) in named]
    return events, SimpleNamespace(regions=[*msb.regions, *more("regions")], vfx=[*msb.vfx, *more("vfx")],
                                   objects=[*msb.objects, *(o for o in theirs.objects if int(o.entity_id) in walls)],
                                   characters=msb.characters, treasures=msb.treasures, obj_acts=msb.obj_acts,
                                   collisions=msb.collisions, map_pieces=msb.map_pieces)


def story_layout(game: Path, map_id: str, msb, events: dict, neighbours: bool = True) -> tuple[dict, SimpleNamespace]:
    """The layout behind the script of a map with a hand-written module: the objects its story events change, and what of
    the neighbour's reaches into it (people.Residents). The module has every other object, the treasures and the doors."""
    from soulstruct.darksouls1r.maps import MSB
    rule = people.RESIDENTS[map_id]
    objects = list(msb.objects)
    own = {int(o.entity_id) for o in objects if int(o.entity_id) > 0}
    if rule.next_door and neighbours:
        other, started, borrowed = rule.next_door
        events = with_neighbours_events(game, events, other, started)
        lent = [o for o in MSB.from_path(game / map_file(other)).objects if int(o.entity_id) in borrowed]
        for o in lent:
            o.default_animation = -1             # its event poses it before anything else
        objects += lent
        own |= borrowed
    told = {e for e in events if e in rule.story or rule.next_door and e in rule.next_door[1]}
    named = {i.int(at) for inst in V.instances(events) if inst.event in told for i in events[inst.event].resolved(inst.args)
             for at, _ in V.ENTITIES.get(i.kind, ())}
    objects = [o for o in objects if int(o.entity_id) in named & own]
    names = {o.name for o in objects}
    return events, SimpleNamespace(regions=msb.regions, characters=msb.characters, objects=objects,
                                   vfx=[v for v in msb.vfx if int(v.entity_id) in named] if rule.story else [],
                                   treasures=[t for t in msb.treasures if t.treasure_part is not None and t.treasure_part.name in names],
                                   obj_acts=[a for a in msb.obj_acts if a.obj_act_part is not None and a.obj_act_part.name in names],
                                   collisions=msb.collisions if rule.story else [], map_pieces=msb.map_pieces if rule.story else [])


def object_uses(map_id: str, msb, instances, events: dict, act_rows: dict, obj_dir: Path) -> dict:
    """scripted_objects.uses, but a prop of the map's own table (people.Residents.props) stays that."""
    used = SO.uses(msb, instances, events, act_rows, obj_dir)
    props = people.RESIDENTS[map_id].props if map_id in people.RESIDENTS else ()
    for part in msb.objects:
        if int(getattr(part, "entity_id", -1)) in props:
            used.pop(part.name, None)
    return used


def script(game: Path, map_id: str, neighbours: bool = True) -> tuple[dict, list, SimpleNamespace, set[int]]:
    """What the port runs on a map: (events, every start of them, the layout they work on, the flags its talks ask for)."""
    from soulstruct.darksouls1r.maps import MSB
    from .sources import Sources
    from ..gameparam import scan_gameparam
    game, src = Path(game), Sources.open(game)
    events = V.load(V.script_path(game, map_id))
    msb = MSB.from_path(game / map_file(map_id))
    present = {int(c.entity_id) for c in msb.characters if int(c.entity_id) > 0}
    if map_id in people.RESIDENTS:
        events, present, said, asked = residents_events(game, map_id, src, scan_gameparam(game)[0]["NpcParam"].rows, msb, events)
        events, msb = story_layout(game, map_id, msb, events, neighbours)
    else:
        said, asked = world_flags.talk_flags(src, f"{map_id[:6]}_00_00", {int(c.talk_id) for c in msb.characters})
        if neighbours and gate(map_id):
            events, msb = with_gate(game, map_id, msb, events)
    for event in map_zones.ZONES[map_id].without if map_id in map_zones.ZONES else ():
        events[event] = V.Event(event, events[event].rest, (), ())      # it starts and is over
    own = map_zones.own_events(game, map_id, events, V.instances(events))
    return *shared_events(game, events, own, said, present, asked), msb, asked


def extract(game: Path, map_id: str, map_dir: Path | None = None) -> dict:
    """Every table of the file. `map_dir`: the converted map; its objs/ and collision.dsc say what can move there."""
    from .sources import Sources, fmg_tables
    from ..gameparam import scan_gameparam
    game = Path(game)
    events, instances, msb, asked = script(game, map_id)
    src, params = Sources.open(game), scan_gameparam(game)[0]
    act_rows, object_rows = params["ObjActParam"].rows, params["ObjectParam"].rows
    obj_dir = game / "obj"
    used = object_uses(map_id, msb, instances, events, act_rows, obj_dir)
    lent = people.RESIDENTS[map_id].next_door[2] if map_id in people.RESIDENTS and people.RESIDENTS[map_id].next_door else ()
    walls = gate(map_id)[2] if gate(map_id) else ()
    ids = sorted(events)
    row_of = {e: k for k, e in enumerate(ids)}

    named, lines_at = defaultdict(set), []
    for inst in instances:
        lines = events[inst.event].resolved(inst.args)
        lines_at.append(lines)
        for i in lines:
            for at, what in V.ENTITIES.get(i.kind, ()):
                named[what].add(i.int(at))
    anything = set().union(*named.values()) if named else set()

    regions = [region(r) for r in sorted(msb.regions, key=lambda r: int(r.entity_id)) if int(r.entity_id) in anything]
    actors = {p.stem for p in (map_dir / "objs").glob("*/*.dsa")} if map_dir else None
    solid = set()
    if map_dir:
        solid = {p[0].rstrip(b"\0").decode() for p in F.read_collision((map_dir / "collision.dsc").read_bytes())
                 .section("CPRT", F.COLL_PART)}

    objects, dummies, riders, clips, lifts, models, index, breaks, boxes = [], [], [], [], [], {}, {}, [], {}
    for part in msb.objects:
        u = used.get(part.name)
        if part.model is None or u is None and int(getattr(part, "entity_id", -1)) not in anything:
            continue
        model = part.model.name
        if model not in models:
            models[model] = _model(obj_dir, model, [used[p.name] for p in msb.objects if p.model is not None and
                                                    p.model.name == model and p.name in used])
        points, facts = models[model]
        wanted = sorted(d for d in (u.dummies if u else ()) if d in points)
        index[part.name] = len(objects)
        flags = F.EVENT_OBJECT_ACTOR * bool(u and u.scripted and (actors is None or model in actors))
        flags |= F.EVENT_OBJECT_CHEST * (model == "o0110")
        clip = int(getattr(part, "default_animation", -1))
        objects.append([int(part.entity_id) if int(part.entity_id) > 0 else -1, "~" * (int(part.entity_id) in walls) + part.name,
                        coords.game_point_to_runtime(part.translate).tolist(), SO.runtime_rotation(part),
                        clip if clip in facts else -1, model if u is not None and u.scripted and facts else None,
                        len(dummies), len(wanted), flags])
        moving = L.groups(obj_dir, model, u.clips)[0] if flags & F.EVENT_OBJECT_ACTOR else ()
        rides = {b: len(lifts) + k for k, g in enumerate(moving) if g.box is None for b in g.bodies}
        dummies += [(d, *points[d][0], *points[d][1], rides.get(points[d][2], -1)) for d in wanted]
        riders += [points[d][2] if flags & F.EVENT_OBJECT_ACTOR else "" for d in wanted]
        lifts += [(index[part.name], g.low, g.high, F.EVENT_LIFT_GATE * g.gate | F.EVENT_LIFT_BELT * g.belt |
                   F.EVENT_LIFT_TURNED * g.turned | F.EVENT_LIFT_SPINS * g.spins,
                   "~" * (int(part.entity_id) in lent) + L.part_name(part.name, k), g.bone)     # "~": map_seams brings it
                  for k, g in enumerate(moving) if g.box is None]     # the walls of a belt come last and stay
        row = object_rows.get(B.model_number(model))
        if flags & F.EVENT_OBJECT_ACTOR and row is not None and int(row["hp"]) >= 0:
            try:
                center, half = B.intact_box(obj_dir, model, boxes)
            except (B.BreakableError, UnsupportedShape):
                continue                       # no intact physics: nothing can hit it
            breaks.append((index[part.name], int(row["hp"]), min(int(row["defense"]), 255), B.object_flags(row), *center, *half))
    rows = sorted({o[5] for o in objects if o[5]})
    for o in objects:
        o[5] = rows.index(o[5]) if o[5] else -1
    for k, model in enumerate(rows):
        clips += [(k, c, s, F.EVENT_CLIP_OPENS * opens) for c, (s, opens) in sorted(models[model][1].items())]

    texts, acts = Counter(), []
    for act in msb.obj_acts:
        part = act.obj_act_part
        if part is None or part.name not in index:
            continue
        param, p = SO.act_param(act, act_rows)
        if p is None:
            continue
        kinds = int(p["spQualifiedType"]) | int(p["spQualifiedType2"]) << 4
        acts.append((int(act.obj_act_entity_id) if int(act.obj_act_entity_id) > 0 else 0, index[part.name],
                     max(0, int(act.obj_act_flag)), max(0, int(p["spQualifiedPassEventFlag"])),
                     int(p["spQualifiedId"]), int(p["spQualifiedId2"]), float(p["validDist"]) / 100.0,
                     _cos(float(p["validPlayerAngle"])), _cos(float(p["validObjAngle"])),
                     int(p["actionEnableMsgId"]), int(p["actionFailedMsgId"]), int(p["objAnimId"]), int(p["playerAnimId"]),
                     int(p["objDummyId"]), kinds, min(int(act.obj_act_state), SO.ACT_LOOP) | 4 * (int(p["chrSorbType"]) == 0),
                     param))  # eventKickTiming is an enum (always 1) of unknown meaning: no delay
        texts.update((int(p["actionEnableMsgId"]), int(p["actionFailedMsgId"])))
    ladders, vfx = [], []
    by_entity = {int(o.entity_id): o for o in msb.objects if int(getattr(o, "entity_id", -1)) > 0}
    for lines in lines_at:
        for i in lines:
            if i.kind == (2009, 0) and i.int(8) in by_entity:
                ladders.append((i.int(8), *coords.game_point_to_runtime(by_entity[i.int(8)].translate).tolist()))
            if i.kind in PROMPTS:
                texts[i.int(PROMPTS[i.kind])] += 1
            if i.kind == SUMMON_SIGN and i.int(0) == 0:
                texts.update(SIGN_TEXTS)
            if i.kind == HEALTH_BAR:
                texts[NAME_TEXT + struct.unpack_from("<h", i.args, 10)[0]] += 1
    for v in msb.vfx:
        if int(v.entity_id) > 0 and int(v.entity_id) in named["vfx"] and v.attached_region is not None:
            linear, _ = coords.msb_matrix((0, 0, 0), v.attached_region.rotate)
            z = linear[:, 2] * coords.MIRROR
            vfx.append((int(v.entity_id), int(v.vfx_id), *coords.game_point_to_runtime(v.attached_region.translate).tolist(),
                        float(z[0]), float(z[2])))
    parts = [(int(c.entity_id), c.name) for c in msb.collisions
             if int(c.entity_id) in named["collision"] and (map_dir is None or c.name in solid)]
    parts += [(int(p.entity_id), p.name) for p in msb.map_pieces if int(p.entity_id) in named["piece"]]
    fmgs = fmg_tables(src)[0]
    table = {**fmgs[EVENT_TEXT], **{NAME_TEXT + k: v for k, v in fmgs[NAME_FMG].items() if k > 0}}
    if msb.treasures:
        texts.update(TREASURE_PROMPTS)
    messages = {t: table[t].strip() for t in sorted(texts) if t > 0 and table.get(t, "").strip()}
    kept = sorted(f for f in world_flags.used(events, instances)[1] | asked if world_flags.temporary(f))
    started = [(inst.event, inst.slot, inst.args, inst.event in V.FIRST_EVENTS and inst.started_by == 0) for inst in instances]
    return dict(map=map_id, events=[events[e] for e in ids], starts=[(row_of[e], s, a, first) for e, s, a, first in
                                                                       sorted(started, key=lambda x: x[:3])],
                regions=regions, objects=objects, dummies=dummies, riders=riders, clips=clips, models=rows, acts=acts,
                breaks=breaks, lifts=lifts, ladders=sorted(set(ladders)), switches=sorted(set(parts)), vfx=sorted(vfx),
                travels=travels(game, map_id, msb, lines_at), treasures=treasures(game, msb, index), texts=messages, flags=kept,
                missing_texts=sorted(t for t in texts if t > 0 and t not in messages),
                solid=sorted(o[1] for o in objects if o[1] in solid))


def _model(obj_dir: Path, model: str, uses: list) -> tuple[dict, dict]:
    """(dummy id -> object-local position and forward, clip id -> facts) of what the map's parts of a model use."""
    from soulstruct.containers import Binder
    entries = {e.name.replace("\\", "/").split("/")[-1].lower(): e
               for e in Binder.from_path(obj_dir / f"{model}.objbnd.dcx").entries}
    wanted = {d for u in uses for d in u.dummies}
    played = {c for u in uses for c in u.clips}
    flver = entries.get(f"{model}.flver")
    points = SO.dummy_points(bytes(flver.data), wanted) if flver is not None and wanted else {}
    anibnd = next((e for n, e in entries.items() if n.endswith(".anibnd")), None)
    if anibnd is None or not played:
        return points, {}
    return points, clip_facts(Binder.from_bytes(anibnd.data), played, L.standing(obj_dir, model, played))


def calls(c):
    """((category, index), argument bytes) of every instruction of every start in a packed event file, its parameters
    filled in as the runtime does."""
    rows, lines = c.section("EVNT", F.EVENT_ROW), c.section("EINS", F.EVENT_INSTRUCTION)
    parameters, arguments = c.section("EPAR", F.EVENT_PARAMETER), c.section("EARG")[0]
    for row, size, _by_game, _slot, given in c.section("STRT", F.EVENT_START):
        for category, index, length, at, first, count, _pad in lines[rows[row][1]:rows[row][1] + rows[row][2]]:
            args = bytearray(arguments[at:at + length])
            for write, read, n, _ in parameters[first:first + count]:
                args[write:write + n] = arguments[given + read:given + read + n] if read + n <= size else bytes(n)
            yield (category, index), bytes(args)


def pack(d: dict) -> bytes:
    arguments, offsets = bytearray(), {}

    def block(data: bytes) -> int:
        if data not in offsets:
            arguments.extend(b"\0" * (-len(arguments) % 4))
            offsets[data] = len(arguments)
            arguments.extend(data)
        return offsets[data]

    rows, instructions, parameters = [], [], []
    for e in d["events"]:
        slots = condition_slots(e)
        if slots > 255:
            raise ValueError(f"event {e.id}: {slots} conditions")
        rows.append(F.EVENT_ROW.pack(e.id, len(instructions), len(e.instructions), e.rest, slots))
        by_line = defaultdict(list)
        for p in e.parameters:
            by_line[p.line].append(p)
        for line, i in enumerate(e.instructions):
            own = by_line[line]
            instructions.append(F.EVENT_INSTRUCTION.pack(i.category, i.index, len(i.args), block(i.args),
                                                         len(parameters) if own else 0, len(own), 0))
            parameters += [F.EVENT_PARAMETER.pack(p.write, p.read, p.size, 0) for p in own]
    starts = [F.EVENT_START.pack(row, len(args), first, slot, block(args)) for row, slot, args, first in d["starts"]]
    text, places = bytearray(), []
    for key, value in d["texts"].items():
        places.append(F.EVENT_TEXT.pack(key, len(text)))
        text += value.encode() + b"\0"
    arguments.extend(b"\0" * (-len(arguments) % 4))
    text += b"\0" * (-len(text) % 4)
    area, number = int(d["map"][1:3]), int(d["map"][4:6])
    w = F.ContainerWriter(F.EVENT_MAGIC, F.EVENT_VERSION)
    tables = (("INFO", [F.EVENT_INFO.pack(area * 100 + number, 0, 0, 0)]), ("EVNT", rows), ("EINS", instructions),
              ("EPAR", parameters), ("STRT", starts), ("REGN", [F.EVENT_REGION.pack(*r) for r in d["regions"]]),
              ("OBJC", [F.EVENT_OBJECT.pack(o[0], F.fixed_str(o[1], 16), *o[2], *o[3], *o[4:], 0) for o in d["objects"]]),
              ("DUMY", [F.EVENT_DUMMY.pack(*x) for x in d["dummies"]]),
              ("DBON", [F.fixed_str(x, F.EVENT_RIDER_BYTES) for x in d["riders"]]), ("OCLP", [F.EVENT_CLIP.pack(*x) for x in d["clips"]]),
              ("OACT", [F.EVENT_ACT.pack(*x[:14], x[14] | x[15] << 8, x[16]) for x in d["acts"]]),
              ("LADR", [F.EVENT_LADDER.pack(*x) for x in d["ladders"]]),
              ("COLS", [F.EVENT_SWITCH.pack(e, F.fixed_str(n, 16)) for e, n in d["switches"]]),
              ("VFXE", [F.EVENT_VFX.pack(*x) for x in d["vfx"]]), ("TEXT", places),
              ("TRVL", [F.EVENT_TRAVEL.pack(*x) for x in d["travels"]]),
              ("TRSR", [F.EVENT_TREASURE.pack(*x) for x in d["treasures"]]),
              ("LIFT", [F.EVENT_LIFT.pack(*x[:4], F.fixed_str(x[4], 16), F.fixed_str(x[5], 24)) for x in d["lifts"]]),
              ("OBRK", [F.EVENT_BREAKABLE.pack(*x) for x in d["breaks"]]),
              ("TFLG", [struct.pack("<I", f) for f in d["flags"]]))
    for tag, data in tables:
        w.add_section(tag, b"".join(data), len(data))
    w.add_section("EARG", bytes(arguments), len(arguments))
    w.add_section("TXTD", bytes(text), len(text))
    return w.build()


def sweep(map_dir: Path, map_id: str) -> None:
    """Rebuilds collision.bvh with the travel of the map's moving parts (the same bytes map_seams expects)."""
    from .. import breakable_pack as BP
    from ..bvh import build_bvh
    from ..map_seams import store
    collision = (map_dir / "collision.dsc").read_bytes()
    bvh = build_bvh(collision, BP.BVH_LEAF_SIZE.get(map_id, 4))[0]
    store(map_dir / "collision.bvh", BP.sweep_moving_parts(collision, bvh, map_dir)[0])


def summary(d: dict) -> dict:
    kinds = Counter(f"{i.category}[{i.index:02}]" for e in d["events"] for i in e.instructions)
    return dict(map=d["map"], events=len(d["events"]), starts=len(d["starts"]), instructions=sum(kinds.values()),
                kinds=dict(kinds.most_common()), regions=len(d["regions"]), objects=len(d["objects"]),
                actors=sum(bool(o[-1] & F.EVENT_OBJECT_ACTOR) for o in d["objects"]), solid=len(d["solid"]),
                clips=len(d["clips"]), acts=len(d["acts"]), breakable=len(d["breaks"]), lifts=len(d["lifts"]),
                ladders=len(d["ladders"]), switches=len(d["switches"]), vfx=len(d["vfx"]), travels=len(d["travels"]), treasures=len(d["treasures"]),
                texts=len(d["texts"]), flags=len(d["flags"]),
                missing_texts=d["missing_texts"])


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="events.dsq of one map")
    ap.add_argument("--game-dir", type=Path, required=True)
    ap.add_argument("--map", required=True)
    ap.add_argument("--map-dir", type=Path, required=True, help="converted map: maps/<map>")
    ap.add_argument("--report", type=Path)
    args = ap.parse_args(argv)
    d = extract(args.game_dir, args.map, args.map_dir)
    data = pack(d)
    (args.map_dir / "events.dsq").write_bytes(data)
    if d["lifts"]:
        sweep(args.map_dir, args.map)
    report = dict(summary(d), bytes=len(data))
    if args.report:
        args.report.write_text(json.dumps(report, indent=1) + "\n")
    print(json.dumps({k: v for k, v in report.items() if k != "kinds"}))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

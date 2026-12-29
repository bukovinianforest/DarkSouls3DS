"""Event scripts: the binary reader, the argument offsets, and what events.dsq keeps of a map."""
from pathlib import Path
import math
import re
import struct

import numpy as np
import pytest
from dsconv import emevd as V, fog_gates, formats as F, lifts as L
from dsconv.gameplay import map_actions, map_events as M, world_flags

SCRIPTED = ("m10_00_00_00", "m11_00_00_00", "m12_00_00_01", "m12_01_00_00", "m13_00_00_00", "m13_01_00_00", "m13_02_00_00",
            "m14_00_00_00", "m14_01_00_00", "m15_00_00_00", "m15_01_00_00", "m16_00_00_00", "m17_00_00_00", "m18_00_00_00")


def script(events: dict) -> bytes:
    """A script file from {event id: (rest, [(category, index, args)], [(line, write, read, size)])}."""
    rows, instructions, parameters, arguments = b"", b"", b"", b""
    for eid, (rest, lines, copies) in events.items():
        rows += struct.pack("<7i", eid, len(lines), len(instructions), len(copies), len(parameters), rest, 0)
        for category, index, args in lines:
            instructions += struct.pack("<6i", category, index, len(args), len(arguments), -1, 0)
            arguments += args
        for c in copies:
            parameters += struct.pack("<5i", *c, 0)
    at = [84]
    for block in (rows, instructions, parameters):
        at.append(at[-1] + len(block))
    head = struct.pack("<4s4x19i", b"EVD\0", 0xCC, at[-1] + len(arguments), len(events), at[0], len(instructions) // 24, at[1],
                       0, at[2], 0, at[2], len(parameters) // 20, at[2], 0, at[3], len(arguments), at[3], 0, at[3], 0)
    return head + rows + instructions + parameters + arguments


def test_the_people_of_a_hand_written_map_keep_their_part_of_the_script():
    flag = lambda number, on=1: (2003, 2, struct.pack("<iB3x", number, on))
    skip = lambda lines, number: (1003, 1, struct.pack("<BBBxi", lines, 1, 0, number))
    run = lambda event, slot=0: (2000, 0, struct.pack("<iI", slot, event))
    hide = lambda who: (2004, 5, struct.pack("<iB3x", who, 0))
    events = V.parse(script({
        0: (0, [run(900), run(901)], []),
        # Unless one of two flags is on, 6010 is away; between them stands an enemy's line that goes.
        50: (0, [skip(4, 700), (2004, 5, struct.pack("<iB3x", 1000100, 0)), skip(2, 701), flag(9), hide(6010), run(902), run(903)], []),
        900: (0, [(2004, 5, struct.pack("<iB3x", 1000100, 1))], []),          # an enemy
        901: (0, [flag(702)], []),                                            # nobody; the talk script asks for its flag
        902: (0, [(4, 0, struct.pack("<bxxxi", 0, 6010)), flag(703)], []),    # the person's death
        903: (0, [flag(704)], []),                                            # nobody's flag
    }))
    kept = M.residents_script(events, {6010}, {6010, 1000100}, said=set(), asked={702})
    assert set(kept) == {0, 50, 901, 902}
    assert [i.int(4) for i in kept[0].instructions] == [901]
    first = kept[50].instructions
    assert [i.kind for i in first] == [(1003, 1), (1003, 1), (2004, 5), V.RUN_EVENT]
    assert [i.args[0] for i in first[:2]] == [2, 1] and first[3].int(4) == 902



def run(slot, event, *args):
    return 2000, 0, struct.pack(f"<{2 + len(args)}i", slot, event, *args)


def test_started_events_carry_their_arguments():
    events = V.parse(script({0: (0, [run(0, 700, 11, 22), run(1, 700, 33, 44)], []),
                             700: (1, [(2005, 3, struct.pack("<ii", 0, 0))], [(0, 0, 4, 4)])}))
    found = V.instances(events)
    assert [(i.event, i.slot) for i in found] == [(0, 0), (700, 0), (700, 1)]
    assert [events[700].resolved(i.args)[0].int(0) for i in found[1:]] == [22, 44]
    with pytest.raises(ValueError):
        V.parse(script({0: (0, [run(0, 700)], [(0, 6, 0, 4)])}))   # writes past its instruction


def test_a_map_runs_the_covenant_events_it_has_a_part_in(tmp_path):
    """The common script's: an oath plays its clip and turns the talk's flag off again (840), the player's covenant as a flag
    (870), absolution (770), "there is something to forgive" (772), the guardians of the forest killed (745)."""
    from soulstruct.dcx import DCXType, compress
    flag = lambda number, on: (2003, 2, struct.pack("<iB3x", number, on))
    wait = lambda number, on=1: (3, 0, struct.pack("<bBBxi", 0, on, 0, number))
    common = script({
        0: (0, [run(0, 770), run(0, 772), run(3, 870, 3, 853), run(7, 870, 7, 857), run(0, 840, 840, 7905, 6370, -1),
                run(8, 840, 848, 7905, 6380, -1), run(0, 745), run(0, 777)], []),
        50: (0, [], []),
        745: (0, [wait(1604)], []), 770: (0, [wait(755), flag(1712, 0), flag(1710, 1)], []), 772: (0, [wait(1712), flag(744, 1)], []),
        777: (0, [wait(848), flag(744, 1)], []),                             # nothing the port runs
        840: (0, [flag(0, 0), wait(0), wait(840, 0), wait(848, 0)], [(0, 0, 0, 4), (1, 4, 0, 4)]),
        870: (0, [(4, 12, struct.pack("<bBBx", 0, 0, 0)), flag(0, 1)], [(0, 2, 0, 1), (1, 0, 4, 4)])})
    (tmp_path / "event").mkdir()
    (tmp_path / "event" / "common.emevd.dcx").write_bytes(compress(common, DCXType.DCX_DFLT_10000_24_9))

    def starts(*own, said=(), asked=()) -> list:
        events = V.parse(script({0: (0, [run(0, 11000500)], []), 11000500: (0, list(own), [])}))
        _, instances = M.shared_events(tmp_path, events, V.instances(events), set(said), (), set(asked))
        return [(i.event, i.slot) for i in instances if i.event < 1000 and i.event]
    member = [(870, 3), (870, 7)]
    assert starts() == []
    assert starts(said={848}) == [*member, (840, 8)]                         # the oath can end another covenant
    assert starts(asked={853}) == member
    assert starts(said={755}) == [(770, 0)] and starts(asked={1710}) == []   # nobody asks for absolution there
    assert starts(flag(1712, 1)) == [(772, 0)] and starts(flag(1604, 1)) == [(745, 0)]


def test_an_event_named_in_story_is_kept_with_its_instructions():
    flag = lambda number: (2003, 2, struct.pack("<iB3x", number, 1))
    events = V.parse(script({0: (0, [run(0, 901)], []), 901: (0, [flag(705)], [])}))   # nobody's, shares no flag
    assert set(M.residents_script(events, {6010}, {6010}, said=set(), asked=set())) == {0}
    assert set(M.residents_script(events, {6010}, {6010}, said=set(), asked=set(), story=(901,))) == {0, 901}


# Map -> the oaths its talks take, and what else of the covenants' events it has a part in.
COVENANTS = {"m10_00_00_00": ((), {772}), "m10_01_00_00": ((840, 841, 844), {770, 772, 870}), "m10_02_00_00": ((841, 842), {772, 870}),
             "m11_00_00_00": ((), {745, 772}), "m12_00_00_00": ((848,), {745, 772, 870}), "m12_00_00_01": ((848,), {745, 772, 870}),
             "m12_01_00_00": ((), {772}), "m13_00_00_00": ((), {772}), "m13_01_00_00": ((847,), {772, 870}),
             "m13_02_00_00": ((847,), {772, 870}), "m14_00_00_00": ((849,), {745, 772, 870}), "m14_01_00_00": ((), {772}),
             "m15_00_00_00": ((), {772}), "m15_01_00_00": ((844,), {772, 870}), "m16_00_00_00": ((845, 846), {772, 870}),
             "m17_00_00_00": ((), {772}), "m18_00_00_00": ((845, 846), {772, 870})}


@pytest.mark.parametrize("map_id", COVENANTS)
def test_covenants_of_every_map(game_dir, map_id):
    events, instances = M.script(game_dir, map_id)[:2]
    oaths = tuple(i.args and struct.unpack_from("<i", i.args)[0] for i in instances if i.event == 840)
    others = {i.event for i in instances} & {745, 770, 772, 870}
    assert (oaths, others) == COVENANTS[map_id]
    assert sum(i.event == 870 for i in instances) == 10 * (870 in others)


def test_the_players_clips_of_an_oath_come_with_the_map(game_dir):
    """Kneeling before Alvina, the altar of sunlight (with its kneel, wait and rise) and the dragon; nothing at Petrus but the oath
    and the lever of the lift, because the hand-written maps have their own levers and doors."""
    forest, dragon = map_actions.player_clips(game_dir, "m12_00_00_00"), map_actions.player_clips(game_dir, "m13_02_00_00")
    assert {7905, 7410} <= set(forest) and not {7898, 7913} & set(forest)
    assert {7910, 7911, 7912, 7913} <= set(dragon)
    assert map_actions.player_clips(game_dir, "m10_01_00_00") == [7112, 7410, 7895, 7896, 7897, 7898, 7905]
    assert map_actions.player_clips(game_dir, "m10_02_00_00") == [7112, 7905, 8000]


def test_only_the_white_signs_call_helpers():
    sign = lambda kind, who: (2003, 25, struct.pack("<5i", kind, who, 1002000, 11005032, 11005037))
    events = V.parse(script({0: (0, [run(0, 700, 6541), sign(1, 6562)], []), 700: (0, [sign(0, 0)], [(0, 4, 0, 4)])}))
    assert M.summon_signs(events, V.instances(events)) == {6541}


def test_multiplayer_walls_are_not_kept():
    off = lambda vfx: (2006, 1, struct.pack("<iB3x", vfx, 0))
    events = V.parse(script({0: (0, [(1003, 5, bytes((2, 1, 0, 0))), off(1), off(2),               # unless a guest
                                     (1003, 1, struct.pack("<BBBxi", 1, 0, 0, 9)), off(3),         # unless flag 9
                                     (1000, 3, bytes((1, 0, 0, 0))), off(4), off(5)], [])}))
    assert V.removed_effects(events) == {1, 2, 5}


def test_argument_offsets_are_those_of_the_instruction_definitions(game_dir):
    emedf = pytest.importorskip("soulstruct.darksouls1r.events.emevd.emedf")
    kinds = {(i.category, i.index): len(i.args) for m in world_flags.MAPS
             for e in V.load(V.script_path(game_dir, m)).values() for i in e.instructions}
    offsets = {}
    for kind, size in kinds.items():
        at, own = 0, set()
        for arg in emedf.EMEDF[kind].get("args", {}).values():
            width = struct.calcsize(arg["internal_type"].get_fmt())
            at = (at + width - 1) // width * width
            own.add(at)
            at += width
        offsets[kind] = own
        assert at <= size or kind == V.RUN_EVENT, kind
    for table in (V.ENTITIES, V.CLIPS, V.DUMMIES):
        for kind, use in table.items():
            if kind not in kinds:
                continue
            named = [o for o, _ in use] if table is V.ENTITIES else [use[0], *(use[1] if table is V.CLIPS else use[1:2])]
            assert set(named) <= offsets[kind], kind


def test_saved_flags_match_the_committed_table(game_dir):
    table = Path(__file__).parents[2] / "src/gameplay/progression/world_flag_table.h"
    assert world_flags.header(world_flags.extract(game_dir)) == table.read_text()


def test_provoked_people_of_the_burg_and_firelink_are_remembered(game_dir):
    """Events 11010510 and 11020510 hide a person whose flag of a quarrel is on without the event's own: both are saved,
    and an old save gets the second (keepQuarrels)."""
    cpp = (Path(__file__).parents[2] / "src/gameplay/progression/progression_state.cpp").read_text()
    table = {(int(q), int(own)) for q, _, own in re.findall(r"\{(\d+),(\d+),(\d+)\}", cpp[cpp.index("kQuarrels[]={"):cpp.index("kQuarrelsElsewhere")])}
    saved = {int(f) for f in re.findall(r"\b\d{8}\b", (Path(__file__).parents[2] / "src/gameplay/progression/world_flag_table.h").read_text())}
    starts = {}
    for m, event in (("m10_01_00_00", 11010510), ("m10_02_00_00", 11020510)):
        events = V.load(V.script_path(game_dir, m))
        starts |= {i.event + i.slot: struct.unpack_from("<ii", i.args) for i in V.instances(events) if i.event == event}
    assert len(starts) == 16
    # Left out: Solaire, whom the hand-written module keeps, and 6040, whom the game places in the lower Burg only.
    wanted = {(flag, own) for own, (who, flag) in starts.items() if who not in (6001, 6040)}
    assert wanted <= table and {own for _, own in table} <= saved


def test_depths_file(game_dir):
    d = M.extract(game_dir, "m10_00_00_00")
    c = F.read_container(M.pack(d), F.EVENT_MAGIC, F.EVENT_VERSION)
    objects = c.section("OBJC", F.EVENT_OBJECT)
    entities = [o[0] for o in objects]
    # The sewer shortcut door, the chest, the three animated props and the three barrels an ambush hides behind.
    assert {1001200, 1001650, 1001000, 1001001, 1001002, 1001100, 1001101, 1001102} <= set(entities)
    assert {entities[b[0]] for b in c.section("OBRK", F.EVENT_BREAKABLE)} == {1001100, 1001101, 1001102, 1001250}
    acts = c.section("OACT", F.EVENT_ACT)
    assert len(acts) == 3 and len(c.section("LADR", F.EVENT_LADDER)) == 1
    assert not d["missing_texts"] and all(world_flags.temporary(f) for f in d["flags"])
    assert set(M.SIGN_TEXTS) <= set(d["texts"]) and {1002000, 1002002} <= {r[0] for r in c.section("REGN", F.EVENT_REGION)}


def test_boxes_a_script_moves_what_lies_between(game_dir):
    """2003[35] takes the bloodstain out of Gwyndolin's endless hall (event 11510140): both boxes are only named there."""
    d = M.extract(game_dir, "m15_01_00_00")
    kinds = {r[0]: r[1] for r in d["regions"]}
    assert kinds[1512420] == kinds[1512421] == F.EVENT_REGION_BOX


def test_objects_a_script_lights_bring_the_dummy(game_dir):
    """2006[04] is (object, dummy, effect), whatever soulstruct calls them (KB 271)."""
    d = M.extract(game_dir, "m12_00_00_00")
    dummies = {o[0]: [x[0] for x in d["dummies"][o[6]:o[6] + o[7]]] for o in d["objects"]}
    assert 200 in dummies[1201000] and 200 in dummies[1201010]


def test_script_walls_agree_with_the_reviewed_ones(game_dir):
    assert set(fog_gates.script_bindings(game_dir, "m18_01_00_00")) == set(fog_gates.BINDINGS["m18_01_00_00"])
    assert set(fog_gates.script_bindings(game_dir, "m10_01_00_00")) > set(fog_gates.BINDINGS["m10_01_00_00"])
    assert all(1 <= len(fog_gates.script_bindings(game_dir, m)) <= fog_gates.MAX_GATES for m in SCRIPTED)


def test_moving_floors_and_gates(game_dir):
    """Which bodies ride up and down, which gates only close, and what is refused with a reason."""
    obj = game_dir / "obj"
    kept, reason = L.groups(obj, "o6200", {0, 1, 2, 3, 4, 5})
    assert kept and not reason and not any(g.gate for g in kept)      # a plain lift
    assert max(g.high - g.low for g in kept) > 15
    cage, _ = L.groups(obj, "o7240", range(20))
    assert [g.gate for g in cage] == sorted(g.gate for g in cage) and cage[0].gate is False and any(g.gate for g in cage)
    assert len({b for g in cage for b in g.bodies}) == sum(len(g.bodies) for g in cage)
    assert not L.standing(obj, "o7240", range(20)) & {b for g in cage for b in g.bodies}
    assert "turns the floor" in L.groups(obj, "o5611", range(20))[1]
    assert L.groups(obj, "o0110", range(20)) == ((), "")              # a chest lid is no lift
    stairs, why = L.groups(obj, "o7231", (0, 1, 2, 3))                # the turning stairs of the Duke's Archives
    assert not why and len(stairs) == 1 and stairs[0].spins and stairs[0].low == stairs[0].high == 0.0
    assert L.standing(obj, "o7231", (0, 1, 2, 3)) == set()
    assert L.groups(obj, "o7404", (0, 1, 2)) == ((), "")              # parts of it turn, the body they block with does not


def test_cutscene_travel_lands_in_the_map_it_names(game_dir):
    """Sen's Fortress keeps the landing in Anor Londo in its own file, the Kiln finds its two in the other maps."""
    sen = {t[0]: t for t in M.extract(game_dir, "m15_00_00_00")["travels"]}
    assert sen[1502501][1] == 1501 and all(math.isfinite(v) for v in sen[1502501][2:])
    kiln = {t[0]: t[1] for t in M.extract(game_dir, "m18_00_00_00")["travels"]}
    assert kiln == {1022110: 1002, 1602110: 1600}


def converted_object(game_dir, tmp_path, map_id: str, model: str) -> bytes:
    """The .dsa of a scripted object of a map, its textures left out."""
    from types import SimpleNamespace

    from soulstruct.darksouls1r.maps import MSB

    from dsconv import animated_objects as AO, character as CH, scripted_objects as SO
    from dsconv.gameparam import scan_gameparam
    from dsconv.pipeline import _draw_groups
    from dsconv.profiles import get_profile
    msb = MSB.from_path(game_dir / f"map/MapStudio/{map_id}.msb")
    used = SO.map_uses(game_dir, map_id, msb, scan_gameparam(game_dir)[0]["ObjActParam"].rows)
    plan = SO.plan(msb, game_dir / "obj", {n: u for n, u in used.items() if n.startswith(model)}, print)[0]
    binders, clips, parts = plan[model]
    textures = SimpleNamespace(convert_all=lambda jobs, _out: [
        SimpleNamespace(name=j.name, file=f"{j.name[:20]}.t3x", width=64, height=64, gpu_format=12, mip_levels=0,
                        has_alpha=False, kind=0, gpu_bytes=2048, edge_fill=None) for j in jobs])
    dds = bytearray(128) + bytes(64 * 64 // 2)  # a black DXT1 texture
    dds[:4], dds[84:88] = b"DDS ", b"DXT1"
    dds[12:20] = struct.pack("<II", 64, 64)
    CH.convert_character(None, model, [AO.instance(p, _draw_groups(p)) for p in parts], tmp_path, textures,
                         get_profile("low"), clips, binders=binders, texture_source=lambda _n: bytes(dds),
                         texel_scale=1.0, bind_pose_clip=not clips)
    return (tmp_path / f"{model}.dsa").read_bytes()


def test_a_wall_keeps_only_the_tracks_of_its_bones(game_dir, tmp_path):
    """The skeleton of an illusory wall also animates rubble its mesh lacks; the runtime refuses more tracks than bones."""
    from dsconv import formats as F
    from dsconv.validate import validate_character_bytes
    data = converted_object(game_dir, tmp_path, "m14_01_00_00", "o4510")
    info = F.read_container(data, F.CHAR_MAGIC, F.CHAR_VERSION).section("INFO", F.CHAR_INFO)[0]
    assert info[1:3] == (1, 1)
    assert not [e for e in validate_character_bytes(data, None)["errors"] if "track" in e]


@pytest.mark.parametrize("map_id, model", [
    ("m15_01_00_00", "o5610"),      # the turning bridge: its skeleton rests with the lever across the wheel
    ("m12_01_00_00", "o0200"),      # the bonfire: bones 1.2 times their size, no clip
    ("m13_00_00_00", "o3321"),      # scaled bones with children, in clips too
])
def test_an_object_rests_as_it_is_built(game_dir, tmp_path, map_id, model):
    """The points of its script lie in the FLVER's bind pose, and nothing may shrink on the way through the skeleton."""
    from dsconv import formats as F
    data = converted_object(game_dir, tmp_path, map_id, model)
    placed = []
    for parent, _track, *rest in F.read_container(data, F.CHAR_MAGIC, F.CHAR_VERSION).section("BONE", F.CHAR_BONE):
        x, y, z, w = rest[15:19]
        local = np.eye(4)
        local[:3, :3] = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                         [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                         [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
        local[:3, 3] = rest[12:15]
        placed.append(local if parent < 0 else placed[parent] @ local)
        back = np.eye(4)
        back[:3] = np.reshape(rest[:12], (3, 4))
        assert np.allclose(placed[-1] @ back, np.eye(4), atol=2e-3), rest[19]
    assert placed


def test_a_belt_carries_its_floors_round(game_dir):
    """Blighttown's wheel: twelve floors that sink upright on one side and climb upside down on the other."""
    kept, reason = L.groups(game_dir / "obj", "o4000", {1})
    floors, walls = [g for g in kept if g.box is None], [g for g in kept if g.box is not None]
    assert not reason and len(floors) == 24 and len(walls) == 2 and kept[-2:] == tuple(walls)
    assert all(g.belt and not g.gate and g.high - g.low > 28 for g in floors)
    up, down = [[g for g in floors if g.turned == side] for side in (True, False)]
    assert [g.bone for g in up] == [g.bone for g in down] and len({g.pose[1][2] for g in down}) <= 12
    assert all(g.pose[1][2] < -3.8 for g in up) and all(g.pose[1][2] > 3.5 for g in down)
    assert L.carries_round(game_dir / "obj", "o4000", 1) and not L.carries_round(game_dir / "obj", "o4200", 1)

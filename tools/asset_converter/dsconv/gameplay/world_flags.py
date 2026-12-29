"""Event flags the map scripts keep between visits: the ids behind `world_flag_table.h`.

The original stores every flag id as a bit. A save of this port holds only the bits somebody can ask about again: ids
a script (event or talk, or an ObjAct of the map) sets and a script reads, plus the MSB flag of every ObjAct, which says
that a door stays open, and the states of the NPCs (1000 to 1899). Left out are ids the port's own flag list already keeps:
the other global ones (below 10000: bosses), the bonfires and everything of the maps with hand-written events, except
what a talk script, a zone of theirs (dsconv.map_zones) or the events of their people use (map_events.residents_events).
The flags of the item lots (ItemLotParam: taken) are
here for every map.

    python -m dsconv.gameplay.world_flags --game-dir <DSR> --header src/gameplay/progression/world_flag_table.h

Flag ids (native 0x4F28D0): group = digit 8, area = digits 7-6, block = digit 5, section = digit 4, bit = the last
three. Bonfire rest clears group 1 sections 5 and 6 and group 0 section 5 (0x7C7220), loading a map also group 0
section 4: those are `temporary` and live as long as the map (events.dsq, section TFLG).
"""
from __future__ import annotations

import argparse
import re
from pathlib import Path

from .. import emevd as V, map_zones
from ..gamedir import map_file

HAND_WRITTEN = {"m10_01_00_00", "m10_02_00_00", "m18_01_00_00"}
MAPS = ("m10_00", "m10_01", "m10_02", "m11_00", "m12_00", "m12_01", "m13_00", "m13_01", "m13_02", "m14_00", "m14_01",
        "m15_00", "m15_01", "m16_00", "m17_00", "m18_00", "m18_01")
GLOBAL_BELOW = 10_000
NPC_STATES = range(1000, 1900)   # the common script's event 50 gives every NPC its first one
# (category, index) -> (flag type offset, first flag offset, last flag offset) of the tests on flags
_TESTS = {(3, 0): (2, 4, 4), (3, 1): (2, 4, 8), (3, 10): (1, 4, 8), (1003, 1): (2, 4, 4), (1003, 2): (2, 4, 4),
          (1003, 3): (2, 4, 8), (1003, 4): (2, 4, 8)}


def temporary(flag: int) -> bool:
    group, section = flag // 10**7 % 10, flag // 1000 % 10
    return group == 1 and section in (5, 6) or group == 0 and section in (4, 5)


def used(events: dict[int, V.Event], instances: list[V.Instance]) -> tuple[set[int], set[int]]:
    """(flags the events set, flags they read), arguments and relative ids resolved."""
    put, read = set(), set()
    for inst in instances:
        if inst.event > 98 and inst.slot >= 0:  # an event that ends or restarts sets its own id (native 0x7CFDD0)
            put.add(inst.event + inst.slot)
        for i in events[inst.event].resolved(inst.args):
            if i.kind in ((2003, 2), (2003, 33)):
                put.add(i.int(0))
            elif i.kind in ((2003, 17), (2003, 22)):
                put.update(range(i.int(0), i.int(4) + 1))
            elif i.kind == (2009, 0):
                put.update((i.int(0), i.int(4)))
            elif i.kind == (3, 12):
                read.update(range(i.int(4), i.int(4) + i.args[8]))
            elif i.kind in _TESTS:
                kind, first, last = _TESTS[i.kind]
                base = (inst.event if i.args[kind] else 0) + (inst.slot if i.args[kind] == 2 else 0)
                read.update(range(base + i.int(first), base + i.int(last) + 1))
    return {f for f in put if f > 0}, {f for f in read if f > 0}


def talk_flags(src, map_id: str, talks=None) -> tuple[set[int], set[int]]:
    """(flags the talk scripts of a map set, flags they read); `talks`: only these scripts."""
    from . import dialogue_data as D
    put, read = set(), set()
    for ident, script in D.load_talk_scripts(src, map_id).items():
        if talks is not None and ident not in talks:
            continue
        for state in script.states.values():
            for c in (*state.enter, *state.exit):
                v = [int(x) for x in c.args.values() if isinstance(x, (int, float))]
                if c.name == "SetFlagState":
                    put.add(v[0])
                elif c.name == "AddTalkListData":
                    read.add(v[2])
                elif c.name == "CombineMenuFlagAndEventFlag":
                    read.add(v[0])
            for t in state.transitions:
                read.update(int(x) for x in re.findall(r"GetFlagState\((\d+)\)", t.condition))
    return {f for f in put if f > 0}, {f for f in read if f > 0}


def extract(game: Path) -> list[int]:
    from soulstruct.darksouls1r.maps import MSB
    from . import map_events, people, world_bonfires
    from .item_catalog import lot_flags
    from .sources import Sources
    from ..gameparam import scan_gameparam
    common = V.load(Path(game) / "event" / "common.emevd.dcx")
    put, read = used(common, V.instances(common))
    objects, talk, src = set(), set(), Sources.open(game)
    for block in MAPS:
        events = V.load(V.script_path(game, block))
        p, r = used(events, V.instances(events))
        said, asked = talk_flags(src, f"{block}_00_00")
        put |= p | said
        read |= r | asked
        talk |= said | asked
        msb = MSB.from_path(Path(game) / map_file(f"{block}_00_00"))
        objects |= {int(a.obj_act_flag) for a in msb.obj_acts if int(a.obj_act_flag) > 0}
    zoned = set()
    for zone, cut in map_zones.ZONES.items():
        if cut.visit:                                   # the doors of a hand-written map's later visit are its script's
            msb = MSB.from_path(Path(game) / map_file(map_zones.base_map(zone)))
            zoned |= {int(a.obj_act_flag) for a in msb.obj_acts}
        events = V.load(V.script_path(game, map_zones.base_map(zone)))
        p, r = used(events, map_zones.own_events(game, zone, events, V.instances(events)))
        zoned |= p & r
    tables, _ = scan_gameparam(Path(game))
    for map_id in people.RESIDENTS:                     # the module runs the rest of the map's events
        msb = MSB.from_path(Path(game) / map_file(map_id))
        events, _, said, asked = map_events.residents_events(Path(game), map_id, src, tables["NpcParam"].rows, msb,
                                                             V.load(V.script_path(game, map_id)))
        p, r = used(events, V.instances(events))
        zoned |= (p | said) & (r | asked)
    # by area and block digits; the ObjAct flags of a map have their own group (6), so they are told by those too
    hand = {(int(m[1:3]), int(m[4:6])) for m in HAND_WRITTEN}
    bonfires = {int(r["flag"]) for r in world_bonfires.extract(game)}
    events = {f for f in (put & read) | objects if f >= GLOBAL_BELOW and not temporary(f) and f not in bonfires and
              (f in zoned or f in talk or (f // 10**5 % 100, f // 10**4 % 10) not in hand)}
    events |= {f for f in put & read if f in NPC_STATES}
    return sorted(events | {f for f in lot_flags(tables) if f >= GLOBAL_BELOW})


def header(flags: list[int]) -> str:
    lines = [", ".join(map(str, flags[i:i + 11])) for i in range(0, len(flags), 11)]
    return ("// Generated by dsconv.gameplay.world_flags; numeric source metadata only.\n"
            "// Event flags of the maps without hand-written events and of the other maps' people that outlive a visit, and those of every item lot, ascending.\n"
            "#pragma once\n#include <cstdint>\nnamespace ds::gameplay::world_flag_source {\n"
            "inline constexpr uint32_t kFlags[] = {\n    " + ",\n    ".join(lines) + "};\n"
            "} // namespace ds::gameplay::world_flag_source\n")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="persistent event flags of every map")
    ap.add_argument("--game-dir", type=Path, required=True)
    ap.add_argument("--header", type=Path, required=True)
    args = ap.parse_args(argv)
    flags = extract(args.game_dir)
    args.header.write_text(header(flags))
    print(f"{len(flags)} flags in {len({f // 32 for f in flags})} words")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

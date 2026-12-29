"""The player's clips of one map's ObjActs and events: `<map>/chars/c0000/wp_a99.dsa`.

c0000.dsa holds the clips every map uses. The levers, gates, oaths and scripted moves of one map name a few more; they go
into a clip-only pack (format and residency: weapon_packs, src/runtime/weapon_pack_residency.h) that the runtime pins while
the map is loaded. A map whose clips are all in c0000.dsa gets no file. A map with a hand-written module has only the
clips of its people's events here (map_events.script).

    python -m dsconv.gameplay.map_actions --game-dir <game> --map m10_00_00_00 --map-dir <converted>/maps/m10_00_00_00
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path

from .. import formats as F, scripted_objects as SO
from ..gamedir import map_file
from . import map_events, people

GROUP = 99          # no weapon motion group: src/runtime/maps/talk_module.cpp kActionPack
PLAYER = 10000      # EMEVD id of the player
FORCED = {(2003, 1): 4, (2003, 18): 4, (2003, 46): 4}      # ForceAnimation: offset of the clip id, the character is at 0


def wanted_clips(msb, instances, events, act_rows: dict) -> list[int]:
    """Clip ids the map's ObjActs and running events play on the player."""
    out = set()
    for act in msb.obj_acts:
        row = SO.act_param(act, act_rows)[1] if act.obj_act_part is not None else None
        if row is not None:
            out |= SO.act_player_clips(act, row)
    for inst in instances:
        for i in events[inst.event].resolved(inst.args):
            if i.kind in FORCED and i.int(0) == PLAYER:
                out.add(i.int(FORCED[i.kind]))
    return sorted(c for c in out if c > 0)


def player_clips(game: Path, map_id: str) -> list[int]:
    """The same for a map of the game."""
    from ..gameparam import scan_gameparam
    events, instances, msb, _ = map_events.script(game, map_id)
    rows = scan_gameparam(game)[0]["ObjActParam"].rows
    return sorted({*wanted_clips(msb, instances, events, rows), *(pull_clips(game, map_id, rows) if map_id in people.RESIDENTS else ())})


def pull_clips(game: Path, map_id: str, act_rows: dict) -> set[int]:
    """The clips that pull the doors of a map with a hand-written module: script() leaves its ObjActs out."""
    from soulstruct.darksouls1r.maps import MSB
    acts = MSB.from_path(game / map_file(map_id)).obj_acts
    return {int(SO.act_param(a, act_rows)[1]["playerAnimId"]) + 2 for a in acts
            if a.obj_act_part is not None and int(a.obj_act_state) == SO.ACT_DOOR and SO.act_param(a, act_rows)[1] is not None}


def base_clips(dsa: bytes) -> set[int]:
    return {row[0] for row in F.read_character(dsa).section("ANIM", F.CHAR_ANIM)}


def convert(game: Path, map_id: str, map_dir: Path, shared: Path | None = None) -> dict:
    """`shared`: the player's folder that serves every map (dsconv.shared_player), when the map has no player of its own."""
    from .. import weapon_packs as WP
    wanted = player_clips(game, map_id)
    player = map_dir / "chars" / "c0000"
    base = (player if shared is None else shared) / "c0000.dsa"
    player.mkdir(parents=True, exist_ok=True)
    target = player / f"wp_a{GROUP}.dsa"
    target.unlink(missing_ok=True)
    clips = [c for c in wanted if c not in base_clips(base.read_bytes())]
    report = dict(map=map_id, wanted=wanted, packed=clips, bytes=0, missing=[])
    if clips:
        report["missing"] = WP.convert_clip_pack(game, GROUP, clips, player, base_dsa=base)
        report["bytes"] = target.stat().st_size if target.exists() else 0
    return report


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="player clips of one map's ObjActs and events")
    ap.add_argument("--game-dir", type=Path, required=True)
    ap.add_argument("--map", required=True)
    ap.add_argument("--map-dir", type=Path, required=True, help="converted map with chars/c0000: maps/<map>")
    ap.add_argument("--player", type=Path, help="shared player folder (chars/c0000), when the map holds none")
    ap.add_argument("--report", type=Path)
    args = ap.parse_args(argv)
    report = convert(args.game_dir, args.map, args.map_dir, args.player)
    if args.report:
        args.report.write_text(json.dumps(report, indent=1) + "\n")
    print(json.dumps(report))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

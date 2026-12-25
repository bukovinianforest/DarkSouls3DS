"""The objects the event script of a hand-written map owns (people.Residents: its story, the lift of the map next door).

A map without a hand-written module gets them while it is converted (scripted_objects). Asylum, Firelink and the Burg are
converted for their modules instead, so this step gives them the few objects that the game's own events change there:

    objs/<model>/   every such object as an actor, with the clips its events and ObjActs play
    scene.dsm       their static draws hidden

Their collision is the map's own (the lever is a door of the first conversion) or comes with the border of the neighbour
(map_seams). `map_events` and `map_seams` read objs/ and run after this step.

    python -m dsconv.gameplay.story_objects --game-dir <DSR> --map m10_02_00_00 --map-dir <data>/maps/m10_02_00_00 \
        --cache <textures> --tex3ds <tex3ds>
"""
from __future__ import annotations

import argparse
import json
import struct
from pathlib import Path

from .. import animated_objects as AO
from .. import character as CH
from .. import formats as F
from .. import map_seams
from .. import scripted_objects as SO
from .. import textures
from ..gamedir import detect_game, find_map_sources
from ..gameparam import scan_gameparam
from ..pipeline import _draw_groups
from ..profiles import PROFILES
from ..validate import validate_character_bytes
from . import map_events, parish_gate, people


def static_draws(scene: bytes) -> set[str]:
    """The parts with a static draw."""
    c = F.read_container(scene, F.SCENE_MAGIC, F.SCENE_VERSION)
    parts = c.section("PART", F.PART)
    return {parts[chunk[19]][0].split(b"\0")[0].decode() for chunk in c.section("CHNK", F.CHUNK)}


def export(game: Path, map_id: str, map_dir: Path, cache: Path, tex3ds: Path) -> dict:
    game, map_dir = Path(game), Path(map_dir)
    rule = people.RESIDENTS.get(map_id)
    if rule is None or not (rule.story or rule.next_door):
        return {}
    events, instances, msb, _ = map_events.script(game, map_id)
    obj_dir, problems = game / "obj", []
    used = SO.uses(msb, instances, events, scan_gameparam(game)[0]["ObjActParam"].rows, obj_dir)
    actors, _, report = SO.plan(msb, obj_dir, used, problems.append)
    library = textures.TextureLibrary()
    for m in (map_id, *rule.next_door[:1]):
        sources = find_map_sources(detect_game(game), m)
        for path in sources.tpf_binders:
            library.add_binder(path)
        for path in sources.loose_tpfs:
            library.add_loose_tpf(path)

    def texture(stem):
        source = library.get(stem)
        return source.loader() if source else None

    converter = textures.Tex3dsConverter(Path(tex3ds), Path(cache), 4)
    borrowed = rule.next_door[2] if rule.next_door else frozenset()
    # What the neighbour lends stands in the room of this map's own object that answers for it: its lever.
    room = next((_draw_groups(a.obj_act_part) for a in msb.obj_acts), [0] * 4)
    for model, (binders, clips, parts) in sorted(actors.items()):
        placed = [AO.instance(p, room if int(p.entity_id) in borrowed else _draw_groups(p)) for p in parts]
        dest = map_dir / "objs" / model
        for old in dest.glob("*"):               # never written through a hard link of another bundle
            old.unlink()
        result = CH.convert_character(None, model, placed, dest, converter, PROFILES["low"], clips, binders=binders,
                                      texture_source=texture, texel_scale=1.0, bind_pose_clip=not clips)
        path = dest / f"{model}.dsa"
        reach = max([max(-m["travel"][0], m["travel"][1]) for rows in report[model].get("moving", {}).values() for m in rows],
                    default=0.0)
        if reach:  # drawn wherever its clips take it: the bounds are those of the bind pose
            path.write_bytes(CH.grow_radius(path.read_bytes(), reach))
        problems += validate_character_bytes(path.read_bytes(), dest)["errors"]
        problems += [f"{model}: meshes skipped: {m}" for m in result.stats["skipped_meshes"]]
        report[model]["bytes"] = path.stat().st_size
    if problems:
        raise ValueError(f"{map_id}: {problems}")
    scene = (map_dir / "scene.dsm").read_bytes()
    drawn = static_draws(scene)
    hidden = {p.name: int(p.entity_id) for _, _, parts in actors.values() for p in parts if p.name in drawn}
    if hidden:
        after = parish_gate.replace_static_draws(scene, hidden)
        files = {"scene.dsm": after}
        dbk = map_dir / "breakables.dbk"
        if dbk.is_file():                        # it names the scene it belongs to
            crc = [struct.pack("<I", F.FILE_HEADER.unpack_from(b, 0)[7]) for b in (scene, after)]
            data = dbk.read_bytes()
            if data.count(crc[0]) != 1:
                raise ValueError(f"{map_id}: breakables.dbk does not belong to this scene")
            files["breakables.dbk"] = data.replace(*crc)
        for name, data in files.items():
            map_seams.store(map_dir / name, data)
    return dict(map=map_id, objects=report, hidden=sorted(hidden))


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--game-dir", type=Path, required=True)
    ap.add_argument("--map", required=True)
    ap.add_argument("--map-dir", type=Path, required=True)
    ap.add_argument("--cache", type=Path, required=True)
    ap.add_argument("--tex3ds", type=Path, required=True)
    ap.add_argument("--report", type=Path)
    a = ap.parse_args(argv)
    report = export(a.game_dir, a.map, a.map_dir, a.cache, a.tex3ds)
    if a.report:
        a.report.write_text(json.dumps(report, indent=1) + "\n")
    print(json.dumps(report))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

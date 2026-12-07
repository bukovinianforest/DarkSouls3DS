"""Narrow source11010100 kick-down ladder resource conversion.

Existing player sections are preserved byte for byte except appended motion
tables. This does not reconvert any map geometry/collision or other equipment.
The caller builds a private immutable bundle from these explicit replacements.
"""
from pathlib import Path
import argparse
import hashlib
import json

from .. import animated_objects as A, character as C, formats as F, player as P, textures as T
from ..profiles import PROFILES
from ..gameparam import scan_gameparam
from ..pipeline import _draw_groups
from ..validate import validate_character_bytes
from .critical_resources import append_motions
from .sources import Sources
from .world_interactions import extract


def convert(game: Path, base: Path, output: Path, tex3ds: Path, cache: Path) -> dict:
    from soulstruct.darksouls1r.maps import MSB
    if output.exists():
        raise ValueError("conversion output must be fresh")
    output.mkdir(parents=True)
    facts = extract(game)
    src = Sources.open(game)
    for path in ("chr/c0000.anibnd.dcx", "chr/c0000.chrbnd.dcx", "chr/c0000.esd.dcx",
                 "obj/o1208.objbnd.dcx", "map/MapStudio/m10_01_00_00.msb"):
        src.path(path)
    tables, _ = scan_gameparam(game)
    converter = T.Tex3dsConverter(tex3ds, cache / "textures", 3)
    player = output / "player-motion"
    player.mkdir()
    result = P.convert_player(game, tables, P.DEFAULT_PLAYER, player, converter, PROFILES["low"], anim_ids=(8005,))
    if result.stats["missing_animations"]:
        raise ValueError("source player kick-down animation8005 missing")
    old_path = base / "maps/m10_01_00_00/chars/c0000/c0000.dsa"
    appended = append_motions(old_path.read_bytes(), (player / "c0000.dsa").read_bytes())
    target = output / "replacement/maps/m10_01_00_00/chars/c0000/c0000.dsa"
    target.parent.mkdir(parents=True)
    target.write_bytes(appended)
    validation = validate_character_bytes(appended, old_path.parent)
    if validation["errors"]:
        raise ValueError(validation)
    msb = MSB.from_path(game / "map/MapStudio/m10_01_00_00.msb")
    parts = [p for p in msb.objects if p.entity_id == 1011149]
    if len(parts) != 1 or parts[0].model.name != "o1208" or not A.yaw_only(parts[0]):
        raise ValueError("unreviewed shortcut instance")
    binders = A.load_object_binders(game / "obj", "o1208")
    _, clips = A.find_open_clip(binders.anibnd)
    if 0 not in clips or clips[0]["duration"] != 2.0 or clips[0]["move_m"] < 5:
        raise ValueError("source ladder motion changed")
    lib = T.TextureLibrary()
    for path in sorted((game / "map/m10").glob("*.tpfbhd")):
        src.path(str(path.relative_to(game)))
        src.path(str(path.with_suffix(".tpfbdt").relative_to(game)))
        lib.add_binder(path)
    for path in sorted((game / "map/m10").glob("*.tpf.dcx")):
        src.path(str(path.relative_to(game)))
        lib.add_loose_tpf(path)
    binders.game_root = game
    prop = output / "replacement/maps/m10_01_00_00/objs/o1208"
    converted = C.convert_character(None, "o1208", [A.instance(parts[0], _draw_groups(parts[0]))], prop,
        converter, PROFILES["low"], (0,), binders=binders,
        texture_source=lambda n: lib.get(n).loader() if lib.get(n) else None)
    valid = validate_character_bytes((prop / "o1208.dsa").read_bytes(), prop)
    if valid["errors"] or converted.stats["skipped_meshes"]:
        raise ValueError(valid)
    replacements = [dict(path=p.relative_to(output / "replacement").as_posix(), bytes=p.stat().st_size,
                         sha256=hashlib.sha256(p.read_bytes()).hexdigest())
                    for p in sorted((output / "replacement").rglob("*")) if p.is_file()]
    report = dict(source_bindings=facts["shortcut"], sources=src.manifest(),
                  added_player_motion_bytes=len(appended)-old_path.stat().st_size,
                  clips=clips, prop=converted.stats, validation=valid, replacements=replacements,
                  unchanged="All pre-existing player sections/clip bytes except appended motion tables; all map collision/nav/geometry unchanged")
    (output / "conversion-report.json").write_text(json.dumps(report, indent=2) + "\n")
    return report


def main():
    p = argparse.ArgumentParser()
    for name in ("game", "base", "output", "tex3ds", "cache"):
        p.add_argument("--" + name, type=Path, required=True)
    a = p.parse_args()
    print(json.dumps(convert(a.game, a.base, a.output, a.tex3ds, a.cache), indent=2))


if __name__ == "__main__":
    main()

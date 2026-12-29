#!/usr/bin/env python3
"""DarkSouls3DS asset converter: one command from an installed PC game to Old 3DS-ready map data.

    python tools/asset_converter/convert.py --game-dir "/path/to/DarkSoulsRemastered" \
        --map undead_asylum --target old3ds --quality low

The game installation is only read, never modified. Output goes to
assets/generated/<quality>/sdmc/3ds/DarkSouls3DS/maps/<map_id>/ (copy the `sdmc` folder to the SD
card root) and a report to assets/generated/<quality>/reports/.
"""
from __future__ import annotations

import argparse
import logging
import os
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(Path(__file__).resolve().parent))


def find_tex3ds() -> Path | None:
    name = "tex3ds.exe" if os.name == "nt" else "tex3ds"
    candidates = []
    if os.environ.get("DEVKITPRO"):
        candidates.append(Path(os.environ["DEVKITPRO"]) / "tools" / "bin" / name)
    candidates += [ROOT / "third_party" / "devkitpro" / "tools" / "bin" / name,
                   Path("/opt/devkitpro/tools/bin") / name]
    found = shutil.which("tex3ds")
    if found:
        candidates.insert(0, Path(found))
    return next((c for c in candidates if c.exists()), None)


def check_python_deps() -> list[str]:
    missing = []
    for mod, pkg in (("soulstruct", "soulstruct==2.6.0"), ("soulstruct.havok", "soulstruct-havok==1.5.0"),
                     ("numpy", "numpy"), ("PIL", "pillow"), ("texture2ddecoder", "texture2ddecoder"),
                     ("meshoptimizer", "meshoptimizer"), ("colorama", "colorama")):
        try:
            __import__(mod)
        except Exception:
            missing.append(pkg)
    return missing


def parse_anims_for(spec: str) -> tuple[str, tuple[int, ...]]:
    """'c2232=0,200,3000' -> ('c2232', (0, 200, 3000))."""
    model, sep, ids = spec.partition("=")
    if not sep or not model.strip():
        raise ValueError(f"--char-anims-for {spec!r}: expected MODEL=ID,ID,...")
    return model.strip(), tuple(int(a) for a in ids.split(",") if a.strip())


def parse_combat_variation(spec: str) -> tuple[str, int]:
    """'c2500=25000' -> ('c2500', 25000), exporting shared attack data without picking an NPC row."""
    model, sep, variation = spec.partition("=")
    if not sep or not model.strip() or not variation.strip():
        raise ValueError(f"--char-combat-variation {spec!r}: expected MODEL=VARIATION_ID")
    return model.strip(), int(variation)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--game-dir", required=True, type=Path, help="Dark Souls Remastered install directory")
    ap.add_argument("--map", default="undead_asylum", help="map alias or id (default: undead_asylum)")
    ap.add_argument("--target", default="old3ds", choices=["old3ds"], help="target platform")
    ap.add_argument("--quality", default="low", help="ultra_low | low | balanced | high")
    ap.add_argument("--out", type=Path, default=ROOT / "assets" / "generated", help="output root")
    ap.add_argument("--cache", type=Path, default=ROOT / "build" / "convert-cache", help="cache directory")
    ap.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) - 1), help="parallel tex3ds jobs")
    ap.add_argument("--force", action="store_true", help="rebuild even if inputs are unchanged")
    ap.add_argument('--texture-area',action='append',default=[],metavar='mNN',
                    help='explicit neighbouring texture library fallback; repeatable')
    ap.add_argument("--max-chunk-bytes", type=int, default=0, metavar="N",
                    help="cut streamed chunks larger than N bytes (0: keep them whole)")
    ap.add_argument("--gather-triangles", type=int, default=0, metavar="N",
                    help="draw fewer than N triangles of a material with a neighbouring chunk's (0: keep them apart)")
    ap.add_argument("--far-surface", action="store_true",
                    help="the far level keeps the surface of trunks and branches where that costs little")
    ap.add_argument("--near-scenery", action="store_true",
                    help="large pieces taken for background keep what lies near walkable ground in the world")
    ap.add_argument("--sharper-textures", action="store_true",
                    help="spend free video memory on the textures that cover the most surface")
    ap.add_argument("--collision-bank", choices=("h", "l"), default="h",
                    help="map collision resources: l is what the game moves characters on, h (default) has foot detail")
    ap.add_argument("--collision-body-transforms", action="store_true",
                    help="place map collision by the rigid bodies' own transforms too, as the game does")
    ap.add_argument("--look-strength", type=float, metavar="0..1",
                    help="light of the landscape: 0 = the port's earlier look, 1 = the game's formula "
                         "(default: the map's entry in dsconv.source_look.STRENGTH, else half)")
    ap.add_argument("--no-objects", action="store_true", help="skip MSB objects (doors, props)")
    ap.add_argument("--no-markers", action="store_true", help="skip debug markers for characters/player starts")
    ap.add_argument("--object-collision", action="store_true",
                    help="add MSB objects' physics (doors, gates, static props) as switchable collision parts")
    ap.add_argument("--only-objects", default="", metavar="NAMES", help="a scene of these MSB objects alone (dsconv.posed_bodies)")
    ap.add_argument("--posed-objects", action="store_true",
                    help="skinned objects that never move (corpses with an item) become geometry in their default pose")
    ap.add_argument("--scripted-objects", action="store_true",
                    help="objects the map's event script or an ObjAct changes become animated instances (objs/)")
    ap.add_argument("--characters", default="c2500",
                    help="comma-separated skinned character models to convert (empty: none)")
    ap.add_argument("--char-anims", default="", help="comma-separated animation ids (default: a curated set)")
    ap.add_argument("--char-anims-for", action="append", default=[], metavar="MODEL=IDS",
                    help="animation ids for one model (c2232=0,200,3000), replacing --char-anims for it; repeatable")
    ap.add_argument("--char-combat", default="",
                    help="comma-separated models that get combat data: attacks (BehaviorParam / AtkParam_Npc), "
                         "their dummies, ragdoll body volumes and the NpcParam row (optional DSA sections)")
    ap.add_argument("--char-combat-variation", action="append", default=[], metavar="MODEL=ID",
                    help="export source attack/dummy bindings for a shared BehaviorParam variation without an arbitrary NpcParam row")
    ap.add_argument("--sound", action="store_true",
                    help="sounds.dsb: the sounds the converted characters' and objects' animations play (needs soundfile)")
    ap.add_argument("--player", default="knight",
                    help="player model c0000: a starting class ('knight', 'class:<CharaInitParam row>') or "
                         "EquipParamProtector ids (comma-separated, no weapons)")
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args(argv)

    logging.basicConfig(level=logging.DEBUG if args.verbose else logging.INFO, format="%(levelname)s %(message)s")
    # Soulstruct logs an Oodle warning on non-Windows hosts; DSR uses zlib DCX so it does not matter.
    logging.getLogger("soulstruct").setLevel(logging.ERROR)
    log = logging.getLogger("dsconv")

    missing = check_python_deps()
    if missing:
        log.error("missing Python packages: %s (run scripts/setup_tools.sh)", ", ".join(missing))
        return 2
    tex3ds = find_tex3ds()
    if tex3ds is None:
        log.error("tex3ds not found: install devkitPro 3ds-dev (tex3ds) or set DEVKITPRO")
        return 2

    from dsconv.gamedir import GameDirError, resolve_map_id
    from dsconv.pipeline import Options, convert_map
    from dsconv.profiles import get_profile
    from dsconv.player import parse_player

    try:
        profile = get_profile(args.quality)
        map_id = resolve_map_id(args.map)
        opts = Options(args.game_dir.resolve(), map_id, args.target, profile, args.out.resolve(),
                       args.cache.resolve(), tex3ds, args.jobs, args.force,
                       include_objects=profile.include_objects and not args.no_objects,
                       include_markers=not args.no_markers,
                       characters=tuple(c.strip() for c in args.characters.split(",") if c.strip()),
                       char_anims=tuple(int(a) for a in args.char_anims.split(",") if a.strip()),
                       char_anims_for=tuple(parse_anims_for(x) for x in args.char_anims_for),
                       char_combat=tuple(c.strip() for c in args.char_combat.split(",") if c.strip()),
                       char_combat_variations=tuple(parse_combat_variation(x) for x in args.char_combat_variation),
                       object_collision=args.object_collision, scripted_objects=args.scripted_objects,
                       posed_objects=args.posed_objects,
                       only_objects=tuple(n for n in args.only_objects.split(",") if n), player=parse_player(args.player), sound=args.sound,
                       texture_areas=tuple(args.texture_area), max_chunk_bytes=args.max_chunk_bytes, gather_triangles=args.gather_triangles,
                       collision_bank=args.collision_bank, collision_body_transforms=args.collision_body_transforms,
                       far_surface=args.far_surface, near_scenery=args.near_scenery, sharper_textures=args.sharper_textures, look_strength=args.look_strength)
        if args.look_strength is not None and not 0 <= args.look_strength <= 1:
            raise ValueError("--look-strength takes 0 to 1")
        report = convert_map(opts)
    except (GameDirError, ValueError) as ex:
        log.error("%s", ex)
        return 1
    errors = report.get("validation", {}).get("errors", [])
    g = report.get("geometry", {})
    log.info("map %s: %s triangles (%s source), %s cells, %s textures, %d warnings, validation %s",
             report.get("map_id"), g.get("triangles"), g.get("source_triangles"), g.get("cells"),
             report.get("texture_totals", {}).get("count"), len(report.get("warnings", [])),
             "FAILED" if errors else "OK")
    log.info("output: %s", report.get("output_dir"))
    return 3 if errors else 0


if __name__ == "__main__":
    sys.exit(main())

"""Converts every map of the game with the one generic command line and tabulates the result.

    python tools/roadmap/convert_all.py --game-dir <DSR> --out <dir> [--maps m10_00_00_00 ...] [--jobs 5]
                                        [--finish <converted bundle> --tex3ds <tex3ds>]

Each map runs `convert.py` in its own process (geometry, collision, navigation, objects; no characters, player or
sound), so one failing map does not stop the others. The summary (`summary.json`, `summary.md`) holds ids, sizes and
counts only. `--finish` also makes each converted map loadable by the generic runtime path: one streaming cell per
chunk, source lighting, its fog walls, its events (events.dsq), its enemies (encounters.dse and their models), the
player's clips only it uses (wp_a99.dsa), its breakable props (breakables.dbk), its sounds
(sounds.dsb, ambience.dsb), its water (water.dsw) and the map-independent files (bomb effects, player) of a finished bundle, hard-linked. `--maps` also takes a zone (dsconv.map_zones): it is converted from a folder of links in --out. Exit 1 when a map failed to convert or its validation reported errors.
"""
from __future__ import annotations

import argparse
import json
import re
import shutil
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CONVERT = ROOT / "tools" / "asset_converter" / "convert.py"
sys.path.insert(0, str(CONVERT.parent))
from dsconv import map_zones  # noqa: E402
from dsconv.gamedir import playable_maps  # noqa: E402

SHARED_FROM = "m10_02_00_00"  # map-independent files come from this map of the finished bundle
HAND_WRITTEN = ("m10_01_00_00", "m10_02_00_00", "m18_01_00_00")  # their modules own their enemies (world_maps.h)
GATHER = 48  # triangles of one material below which they share a neighbouring chunk's draw call
BLOB_CAP = 1048576  # recipe step burg-cells: the largest streamed blob the runtime's heap is tested with

# Areas whose texture libraries a map also uses: its models name textures of a neighbour (m10_01_wall_... in Darkroot).
TEXTURE_AREAS = {"m10_01": ("m12", "m15"), "m12_00": ("m10",), "m12_01": ("m10",), "m15_01": ("m17",),
                 "m16_00": ("m12",), "m17_00": ("m15",)}


def chunk_blobs(scene: Path) -> list[int]:
    """Approximate LOD0 bytes of every chunk: its vertex groups and indices, unaligned."""
    from dsconv import formats as F
    c = F.read_container(scene.read_bytes(), F.SCENE_MAGIC, F.SCENE_VERSION)
    batches = c.section("BTCH", F.BATCH)
    sizes = []
    for ch in c.section("CHNK", F.CHUNK):
        groups, indices = {}, 0
        for b in batches[ch[17]:ch[17] + ch[18]]:
            groups[b[3]] = b[4] * F.VERTEX_STRIDE[b[1]]
            indices += b[6] * 2
        sizes.append(sum(groups.values()) + indices)
    return sizes


def warn_left_out_effects(map_id: str, map_dir: Path) -> None:
    """Names on the console what dsconv.map_effects had no room for; the log and its report hold everything it left out."""
    report = json.loads((map_dir / "effects_report.json").read_text())
    left, fields = report["left"], report.get("fields_over_the_limit", {})
    if any(fields.values()):
        print(f"warning: {map_id}: left out, over the limit: {fields['mist']} banks of mist, {fields['lights']} fields of small lights",
              file=sys.stderr, flush=True)
    over = {ident: row["placed"] for ident, row in left.items() if row["why"] == "over the limit"}
    if over:
        print(f"warning: {map_id}: {len(over)} kinds of effects at {sum(over.values())} places left out, over the limit: "
              + " ".join(over), file=sys.stderr, flush=True)


def finish(game: Path, map_id: str, map_dir: Path, bundle: Path, tex3ds: Path, work: Path, log) -> None:
    """Adds what the runtime requires of any map; every step is the converter module the recipe uses."""
    def module(name: str, *args: object) -> None:
        subprocess.run([sys.executable, "-m", f"dsconv.{name}", *map(str, args)], cwd=CONVERT.parent, check=True,
                       stdout=log, stderr=subprocess.STDOUT)
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True, exist_ok=True)
    module("streaming_cells", map_dir / "scene.dsm", work / "scene.dsm", "--max-blob-bytes", BLOB_CAP, "--per-chunk",
           "--report", work / "cells.json")
    shutil.move(work / "scene.dsm", map_dir / "scene.dsm")
    module("lighting_converter", "--game-dir", game, "--map", map_id, "--out", map_dir, "--scene", map_dir / "scene.dsm",
           "--collision", map_dir / "collision.dsc", "--bonfire-visuals", "--tex3ds", tex3ds,
           "--texture-cache", work / "cache")
    module("fog_gates", game, work / "fog", "--tex3ds", tex3ds, "--cache", work / "cache", "--map", map_id)
    for path in [work / "fog" / "fog_gates.fgx", *(work / "fog").glob("fog_*.t3x")]:
        shutil.copy(path, map_dir / path.name)
    source = bundle / "maps" / SHARED_FROM
    # A bundle with the shared player folder (dsconv.shared_player) serves every map: nothing to copy.
    shared = bundle / "chars" / "c0000"
    shared = shared if (shared / "c0000.dsa").is_file() else None
    if map_id not in HAND_WRITTEN:
        module("gameplay.map_events", "--game-dir", game, "--map", map_id, "--map-dir", map_dir,
               "--report", work / "events.json")
        module("gameplay.map_encounters", "--game-dir", game, "--map", map_id, "--map-dir", map_dir,
               *(("--player", shared) if shared else ()), "--cache", work / "cache", "--tex3ds", tex3ds,
               "--report", work / "encounters.json")
        module("music", "--game-dir", game, "--map", map_id, "--map-dir", map_dir, "--cache", work / "cache")
    player = [] if shared else (source / "chars" / "c0000").iterdir()
    for path in [source / "bombs.bfx", *source.glob("bomb_*.t3x"), *source.glob("treasure_*.t3x"), *player]:
        target = map_dir / path.relative_to(source)
        target.parent.mkdir(parents=True, exist_ok=True)
        target.unlink(missing_ok=True)
        target.hardlink_to(path)
    if map_id not in HAND_WRITTEN:
        module("gameplay.map_actions", "--game-dir", game, "--map", map_id, "--map-dir", map_dir,
               *(("--player", shared) if shared else ()), "--report", work / "actions.json")
        # The last step that rewrites the collision; only dsconv.map_seams follows, once for the whole bundle.
        module("breakable_pack", "--game-dir", game, "--map", map_id, "--map-dir", map_dir, "--out-map-dir", work / "props",
               "--tex3ds", tex3ds, "--cache", work / "cache", "--work-dir", work / "debris", "--report", work / "props.json")
        for path in filter(Path.is_file, (work / "props").rglob("*")):
            target = map_dir / path.relative_to(work / "props")
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.move(path, target)
        # The scenes the engine tells itself come later, once for the whole bundle: dsconv.story_all.
        # Water surfaces: the ordinary material path leaves them out, they have no colour texture.
        for name in ("water.dsw", "water_normal.t3x", "water_report.json"):
            (map_dir / name).unlink(missing_ok=True)
        module("water", "--game-dir", game, "--map", map_id, "--out", map_dir, "--collision", map_dir / "collision.dsc",
               "--tex3ds", tex3ds, "--cache", work / "cache")
        # Torches, candles, drips: the particle effects the map places, as looping cards.
        module("map_effects", "--game-dir", game, "--map", map_id, "--out", map_dir, "--tex3ds", tex3ds, "--cache", work / "cache")
        warn_left_out_effects(map_id, map_dir)
        # Blows that land: sparks, blood and dust of the hits, as cards with textures of their own.
        module("strike_effects", "--game-dir", game, "--map", map_id, "--map-dir", map_dir, "--tex3ds", tex3ds,
               "--cache", work / "cache", "--report")
        # The clips of a blow that bounces off a shield have sounds of their own.
        module("gameplay.bounce_clips", "--game-dir", game, "--map-dir", map_dir, "--tex3ds", tex3ds, "--cache", work / "cache")
        # Of everything above: the player, enemies, objects, scripts and props of the map name its sounds.
        module("map_sounds", "--game-dir", game, "--map", map_id, "--map-dir", map_dir, *(("--player", shared) if shared else ()),
               "--cache", work / "cache", "--report", work / "sounds.json")


def run(game: Path, map_id: str, out: Path, bundle: Path | None = None, tex3ds: Path | None = None) -> dict:
    t0 = time.perf_counter()
    log = out / "logs" / f"{map_id}.log"
    log.parent.mkdir(parents=True, exist_ok=True)
    map_dir = out / "low" / "sdmc" / "3ds" / "DarkSouls3DS" / "maps" / map_id
    (map_dir / "breakables.dbk").unlink(missing_ok=True)  # of an earlier run: it names that run's scene
    with log.open("w") as f:
        rc = subprocess.run([sys.executable, str(CONVERT), "--game-dir", str(game), "--map", map_id, "--quality", "low",
                             "--characters", "", "--player", "", "--object-collision", "--no-markers",
                             "--max-chunk-bytes", str(BLOB_CAP), "--collision-body-transforms",
                             "--collision-bank", "h" if map_id in HAND_WRITTEN else "l",
                             *(() if map_id in HAND_WRITTEN else ("--scripted-objects", "--posed-objects",
                                                                         "--gather-triangles", str(GATHER),
                                                                         "--near-scenery", "--far-surface", "--sharper-textures")),
                             *(x for area in TEXTURE_AREAS.get(map_zones.base_map(map_id)[:6], ()) for x in ("--texture-area", area)),
                             "--out", str(out), "--cache", str(out / "cache" / map_id), "--jobs", "4"],
                            stdout=f, stderr=subprocess.STDOUT).returncode
    row = {"map": map_id, "exit": rc, "seconds": round(time.perf_counter() - t0)}
    report = out / "low" / "reports" / f"{map_id}.report.json"
    if rc not in (0, 3) or not report.exists():
        tail = [x for x in log.read_text(errors="replace").splitlines() if x.strip()][-1:]
        return dict(row, error=tail[0][:300] if tail else "no output")
    r = json.loads(report.read_text())
    chunks = chunk_blobs(map_dir / "scene.dsm")
    if bundle:
        try:
            with log.open("a") as f:
                finish(game, map_id, map_dir, bundle, tex3ds, out / "work" / map_id, f)
            row["finish"] = "ok"
        except (OSError, subprocess.CalledProcessError) as error:
            row["finish"] = f"failed: {type(error).__name__}"
    enemies = out / "work" / map_id / "encounters.json"
    enemies = json.loads(enemies.read_text()) if bundle and enemies.exists() else {}
    missing = [w for w in r["warnings"] if "textures not found" in w]
    return dict(row, errors=len(r["validation"]["errors"]), warnings=len(r["warnings"]),
                triangles=r["geometry"]["triangles"], lod1_triangles=r["geometry"]["lod1_triangles"],
                scene_bytes=r["geometry"]["file_bytes"], collision_triangles=r["collision"]["triangles"],
                nav_triangles=r["collision"]["nav_triangles"], textures=r["texture_totals"]["count"],
                texture_bytes=r["texture_totals"]["gpu_bytes"], oversized_chunks=sum(s > BLOB_CAP for s in chunks),
                largest_chunk=max(chunks, default=0), enemies=enemies.get("enemies", 0),
                placed_enemies=enemies.get("placed", 0), enemy_models=len(enemies.get("models", ())),
                skipped_meshes=len(r["skipped_meshes"]),
                skipped_skinned_objects=sum(int(re.match(r"\d+", v)[0]) for v in r["skipped_objects"].values()),
                missing_textures=int(re.match(r"\d+", missing[0])[0]) if missing else 0)


def markdown(rows: list[dict]) -> str:
    keys = ("map", "exit", "errors", "triangles", "scene_bytes", "collision_triangles", "nav_triangles", "textures",
            "texture_bytes", "missing_textures", "oversized_chunks", "largest_chunk", "enemies", "placed_enemies",
            "enemy_models",
            "skipped_meshes",
            "skipped_skinned_objects", "finish", "seconds")
    lines = ["| " + " | ".join(keys) + " |", "|" + "---|" * len(keys)]
    lines += ["| " + " | ".join(str(r.get(k, r.get("error", "-") if k == "errors" else "-")) for k in keys) + " |"
              for r in rows]
    return "\n".join(lines) + "\n"


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--game-dir", required=True, type=Path)
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--maps", nargs="*")
    ap.add_argument("--jobs", type=int, default=5, help="maps converted at the same time (about 2.5 GB each)")
    ap.add_argument("--finish", type=Path, metavar="BUNDLE", help="data folder of a finished bundle (holds maps/)")
    ap.add_argument("--tex3ds", type=Path, help="needed with --finish")
    args = ap.parse_args(argv)
    if args.finish and not args.tex3ds:
        ap.error("--finish needs --tex3ds")
    maps = args.maps or playable_maps(args.game_dir)
    game = zone_game = args.game_dir.resolve()
    if any(m in map_zones.ZONES for m in maps):
        zone_game = (args.out / "zone-game").resolve()
        map_zones.overlay(game, zone_game, [m for m in maps if m in map_zones.ZONES])
    with ThreadPoolExecutor(args.jobs) as pool:
        rows = list(pool.map(lambda m: run(zone_game if m in map_zones.ZONES else game, m, args.out.resolve(),
                                              args.finish and args.finish.resolve(), args.tex3ds), maps))
    # A run over some maps updates their rows and keeps the others.
    summary = args.out / "summary.json"
    done = {r["map"]: r for r in (json.loads(summary.read_text()) if summary.exists() else [])}
    done.update((r["map"], r) for r in rows)
    rows, new = [done[m] for m in sorted(done)], rows
    summary.write_text(json.dumps(rows, indent=1) + "\n")
    (args.out / "summary.md").write_text(markdown(rows))
    print(markdown(rows))
    return int(any(r["exit"] or r.get("errors") or r.get("finish", "ok") != "ok" for r in new))


if __name__ == "__main__":
    sys.exit(main())

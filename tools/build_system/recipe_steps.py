"""The production recipe: which converter runs, with which arguments, in which order.

Arguments are the ones recorded for the production r4 bundle (cd7aa19fe2ffa360) where a record
exists. See docs/ASSET_RECIPE.md for the provenance of every step and the parts of the production
bundle that have no tracked producer yet.
"""
from __future__ import annotations

import hashlib
import json
import os
import shutil
import struct
import subprocess
from collections.abc import Callable
from pathlib import Path

from .asset_recipe import CONVERTER, ROOT, Step, StepBlocked, StepContext, same_file
from .platform_utils import BuildError, remove_tree

APP = "low/sdmc/3ds/DarkSouls3DS"
ASYLUM, BURG, FIRELINK = "m18_01_00_00", "m10_01_00_00", "m10_02_00_00"
MAPS = (ASYLUM, BURG, FIRELINK)
# The maps that run from the game's own data; m10_03 is the lower Undead Burg, a zone of m10_01, and
# m18_02 the second visit to the Asylum, a zone of m18_01 (dsconv.map_zones).
DATA_MAPS = ("m10_00_00_00", "m10_03_00_00", "m11_00_00_00", "m12_00_00_00", "m12_01_00_00", "m13_00_00_00",
             "m13_01_00_00", "m13_02_00_00", "m14_00_00_00", "m14_01_00_00", "m15_00_00_00", "m15_01_00_00",
             "m16_00_00_00", "m17_00_00_00", "m18_00_00_00", "m18_02_00_00")
CONVERT_ALL = ROOT / "tools" / "roadmap" / "convert_all.py"
SEAM_FILES = ("scene.dsm", "collision.dsc", "collision.bvh", "breakables.dbk")  # dsconv.map_seams reads or rewrites these
# What moves in a map (dsconv.breakable_pack.sweep_moving_parts): its travel is in collision.bvh, so map_seams needs it too.
SWEEP_FILES = ("events.dsq", "objs/o1201/o1201.dsa", "objs/o1460/o1460.dsa")


def _csv(values) -> str:  # noqa: ANN001
    return ",".join(str(v) for v in values)


# ------------------------------------------------------------------------------------ base maps
ASYLUM_CLIPS = (0, 200, 201, 202, 203, 500, 701, 702, 703, 2000, 2004, 2200, 3000, 3001, 3002, 3003, 3004,
                3005, 3006, 3007, 3008, 7000, 7001, 7110, 9000, 9005, 9006, 9008, 9010, 13000, 13001, 13002,
                13003, 13004, 13005, 13006, 23000, 23001, 10000, 10200, 10201, 10202, 10203, 10500, 10701,
                10702, 10703, 12000, 12004, 12200)
ASYLUM_CLIPS_FOR = {
    "c2550": (0, 200, 201, 202, 203, 500, 701, 702, 703, 2000, 2004, 2200, 3009, 3200, 3210, 3220, 9910, 13000,
              13001, 13002, 13003, 13004, 13005),
    "c2232": (0, 200, 201, 202, 203, 500, 602, 603, 604, 605, 701, 2200, 2250, 3000, 3001, 3002, 3003, 3004,
              3005, 3006, 3007, 3008, 3010, 3011, 3012, 3013, 3014, 3020, 3021, 3022, 3023, 9000, 9060),
}
BASE_ARGS = {
    # scripts/convert_gameplay_assets.sh (the Asylum gameplay set)
    ASYLUM: ["--object-collision", "--player", "knight", "--sound", "--characters", "c2232,c2500,c2550",
             "--char-combat", "c2232", "--char-combat-variation", "c2550=25500",
             "--char-combat-variation", "c2500=25000",
             *[x for model, clips in ASYLUM_CLIPS_FOR.items() for x in ("--char-anims-for", f"{model}={_csv(clips)}")],
             "--char-anims", _csv(ASYLUM_CLIPS)],
    # first Firelink conversion (milestone 6 REPRODUCE.md)
    FIRELINK: ["--object-collision", "--characters", "c2750", "--char-anims", "0,7000,7001,7002,7003",
               "--player", "", "--sound"],
    # first Undead Burg conversion (milestone 71 commands.md)
    BURG: ["--no-markers", "--characters", "", "--player", "", "--object-collision",
           "--texture-area", "m12", "--texture-area", "m15"],
}


# Production converted the Asylum and Firelink before commit a135a08 (2026-11-15) raised cutout textures
# (alpha-tested map materials) to Profile.cutout_min = 64 px; ports/convert_map.py keeps that rule for them.
CUTOUT_MIN = {ASYLUM: 0, FIRELINK: 0}
# Production's Asylum and Firelink scenes kept the far-LOD rule from before commit 991e798 (2026-11-22): its
# 2026-12-03 seam pass converted both with geometry._has_uv_seams forced to False. With the current rule
# LOD1 is ~87 % of LOD0 and the Asylum preload runs out of linear memory (Azahar run 2026-12-09).
FAR_LOD_WITHOUT_UV_SEAMS = {ASYLUM, FIRELINK}


def base_map(map_id: str) -> Step:
    cutout = CUTOUT_MIN.get(map_id)

    def run(ctx: StepContext) -> None:
        out = ctx.scratch("convert")
        args = ("--game-dir", ctx.game, "--map", map_id, "--quality", "low", *BASE_ARGS[map_id], "--out", out,
                "--cache", ctx.root.parent.parent / "cache" / map_id, "--jobs", ctx.jobs)
        if cutout is None:
            ctx.script(CONVERTER / "convert.py", *args, what=f"convert {map_id}")
        else:
            far = ("--far-lod-without-uv-seams",) if map_id in FAR_LOD_WITHOUT_UV_SEAMS else ()
            ctx.module("build_system.ports.convert_map", "--cutout-min", cutout, *far, *args, what=f"convert {map_id}")
        report = json.loads((out / "low" / "reports" / f"{map_id}.report.json").read_text(encoding="utf-8"))
        failed = [w for w in _warnings(report) if " failed: " in w]
        if failed:
            raise BuildError(f"convert {map_id}: part of the conversion failed:\n  " + "\n  ".join(failed[:10]))
        ctx.take_tree(out / APP / "maps" / map_id, f"maps/{map_id}")

    params = {"args": BASE_ARGS[map_id]}
    if cutout is not None:
        params.update(cutout_min=cutout, port=_file_digest(PORTS / "convert_map.py"),
                      far_lod_without_uv_seams=map_id in FAR_LOD_WITHOUT_UV_SEAMS)
    return Step(f"map-{map_id}", 5, run, params=params, group="base-maps", weight=4,
                description=f"convert.py {map_id} (geometry, textures, collision, objects, characters, sound)")


def _warnings(report: dict) -> list[str]:
    found = []

    def walk(node) -> None:  # noqa: ANN001
        if isinstance(node, dict):
            for key, value in node.items():
                if key == "warnings" and isinstance(value, list):
                    found.extend(str(v) for v in value)
                else:
                    walk(value)
        elif isinstance(node, list):
            for value in node:
                walk(value)

    walk(report)
    return found


# ------------------------------------------------------------------------------------ map companions
def asylum_lighting(ctx: StepContext) -> None:
    # milestone 64 (stage_final_assets.py): lighting_converter --bonfire-visuals for the Asylum and Firelink
    out = ctx.map_overlay(ASYLUM)
    ctx.module("dsconv.lighting_converter", "--game-dir", ctx.game, "--map", ASYLUM, "--out", out,
               "--scene", ctx.map_dataset(ASYLUM) / "scene.dsm", "--collision", ctx.map_dataset(ASYLUM) / "collision.dsc",
               "--bonfire-visuals", "--tex3ds", ctx.tex3ds, "--texture-cache", ctx.scratch("cache"))


def asylum_water(ctx: StepContext) -> None:
    ctx.module("dsconv.water", "--game-dir", ctx.game, "--map", ASYLUM, "--out", ctx.map_overlay(ASYLUM),
               "--tex3ds", ctx.tex3ds, "--cache", ctx.scratch("cache"))


def asylum_cutscene(ctx: StepContext) -> None:
    ctx.module("dsconv.cutscene_actor", "--game-dir", ctx.game, "--complete", "--out", ctx.map_overlay(ASYLUM))


def asylum_kick(ctx: StepContext) -> None:
    # The Asylum c2500/c2550 kick-receiving clips production appended in RC phase 2.2 (2026-11-19).
    _port_tree(ctx, "asylum_kick", "--game", ctx.game, "--bundle", ctx.dataset, "--cache", ctx.scratch("cache"),
               "--tex3ds", ctx.tex3ds)


def burg_lighting(ctx: StepContext) -> None:
    # milestone 71: lighting_converter --map m10_01_00_00 --bonfire-visuals
    data = ctx.map_dataset(BURG)
    ctx.module("dsconv.lighting_converter", "--game-dir", ctx.game, "--map", BURG, "--out", ctx.map_overlay(BURG),
               "--scene", data / "scene.dsm", "--collision", data / "collision.dsc", "--bonfire-visuals",
               "--tex3ds", ctx.tex3ds, "--texture-cache", ctx.scratch("cache"))


def firelink(ctx: StepContext) -> None:
    # milestone 6: gameplay.firelink --map-dir <m10_02> --asylum-map <m18> (edits the map in place)
    work = ctx.copy_of(f"maps/{FIRELINK}")
    ctx.module("dsconv.gameplay.firelink", "--game-dir", ctx.game, "--out", ctx.scratch("source"),
               "--header", ctx.headers / "firelink_source_tables.h", "--map-dir", work,
               "--asylum-map", ctx.map_dataset(ASYLUM), "--cache", ctx.scratch("cache"), "--tex3ds", ctx.tex3ds)
    ctx.take_changed(work, f"maps/{FIRELINK}")


def firelink_bonfire(ctx: StepContext) -> None:
    # milestone 64 (stage_final_assets.py) re-ran the lighting converter on the Firelink map with bonfire visuals
    data = ctx.map_dataset(FIRELINK)
    ctx.module("dsconv.lighting_converter", "--game-dir", ctx.game, "--map", FIRELINK, "--out", ctx.map_overlay(FIRELINK),
               "--scene", data / "scene.dsm", "--collision", data / "collision.dsc", "--bonfire-visuals",
               "--tex3ds", ctx.tex3ds, "--texture-cache", ctx.scratch("cache"))


def firelink_lift(ctx: StepContext) -> None:
    # The Firelink-Parish lift o1460 (dsconv.gameplay.firelink_lift): the animated object and its split collision
    # in m10_02, the posed copy in m10_01 (objs/o1460, no collision), the top doorway floor strips and rebuilt BVHs
    # in m10_02 and m10_01, and firelink_lift_source.h.
    # parish-gate re-sweeps the m10_01 BVH written here; breakables re-sweeps both after appending its parts.
    out = ctx.root / "lift"
    if out.exists():
        remove_tree(out)
    ctx.module("dsconv.gameplay.firelink_lift", "--game", ctx.game, "--bundle-maps", ctx.dataset / "maps",
               "--output", out / "maps", "--header", ctx.headers / "firelink_lift_source.h",
               "--report", ctx.root / "firelink_lift.json", "--cache", ctx.scratch("cache"), "--tex3ds", ctx.tex3ds)
    ctx.take_tree(out / "maps", "maps")


def bombs(ctx: StepContext) -> None:
    out = ctx.scratch("bombs")
    ctx.module("dsconv.bomb_visuals", ctx.game, out, "--tex3ds", ctx.tex3ds, "--cache", ctx.scratch("cache"))
    for map_id in MAPS:
        for path in [out / "bombs.bfx", *sorted(out.glob("bomb_*.t3x"))]:
            ctx.take(path, f"maps/{map_id}/{path.name}")


def fog_gates(map_id: str) -> Step:
    def run(ctx: StepContext) -> None:
        out = ctx.scratch("fog")
        ctx.module("dsconv.fog_gates", ctx.game, out, "--tex3ds", ctx.tex3ds, "--cache", ctx.scratch("cache"),
                   "--map", map_id)
        for path in [out / "fog_gates.fgx", *sorted(out.glob("fog_*.t3x"))]:
            ctx.take(path, f"maps/{map_id}/{path.name}")
        if map_id == ASYLUM and (out / "fog_veil_source_tables.h").is_file():
            ctx.headers.mkdir(parents=True, exist_ok=True)
            (ctx.headers / "fog_veil_source_tables.h").write_bytes((out / "fog_veil_source_tables.h").read_bytes())

    return Step(f"fog-gates-{map_id}", 5, run, params={"map": map_id}, group="fog", description=f"fog gates ({map_id})")


# ------------------------------------------------------------------------------------ Undead Burg and Parish
BUNDLE_TOPS = ("maps", "ui", "ai", "camera", "dialogue")


def take_bundle_files(ctx: StepContext, tree: Path) -> int:
    """Files a module wrote in bundle layout (maps/..., ui/...) next to its own reports and caches."""
    count = 0
    for top in BUNDLE_TOPS:
        if (tree / top).is_dir():
            count += ctx.take_tree(tree / top, top)
    if count == 0:
        raise BuildError(f"{ctx.step.name}: no bundle files under {tree}")
    return count


def burg_encounters(ctx: StepContext) -> None:
    work = ctx.copy_of(f"maps/{BURG}")
    ctx.module("dsconv.gameplay.burg_encounters", "--game-dir", ctx.game, "--out", ctx.scratch("source"),
               "--header", ctx.headers / "burg_encounter_tables.h", "--map-dir", work,
               "--cache", ctx.scratch("cache"), "--tex3ds", ctx.tex3ds)
    ctx.take_changed(work, f"maps/{BURG}")


def taurus(ctx: StepContext) -> None:
    work = ctx.copy_of(f"maps/{BURG}")
    ctx.module("dsconv.gameplay.taurus", "--game", ctx.game, "--out", ctx.scratch("source"),
               "--header", ctx.headers / "taurus_source_tables.h", "--map-dir", work,
               "--cache", ctx.scratch("cache"), "--tex3ds", ctx.tex3ds)
    ctx.take_changed(work, f"maps/{BURG}")


def burg_alley(ctx: StepContext) -> None:
    # milestone 74-c11 (converter_checks.sh): burg_alley --baseline-map-dir <Burg>. Production kept only the door
    # object o1318 from it; its surface textures are copied from the baseline map's own o1318.
    out = ctx.scratch("alley")
    ctx.module("dsconv.gameplay.burg_alley", "--game-dir", ctx.game, "--out", out, "--cache", ctx.scratch("cache"),
               "--tex3ds", ctx.tex3ds, "--header", ctx.headers / "burg_ambush_source_tables.h",
               "--baseline-map-dir", ctx.map_dataset(BURG))
    ctx.take_tree(out / f"maps/{BURG}/objs/o1318", f"maps/{BURG}/objs/o1318")


def solaire(ctx: StepContext) -> None:
    out = ctx.scratch("solaire")
    ctx.module("dsconv.gameplay.solaire", "--game-dir", ctx.game, "--out", out, "--cache", ctx.scratch("cache"),
               "--tex3ds", ctx.tex3ds)
    ctx.take_tree(out / "chars" / "n6001", f"maps/{BURG}/chars/n6001", skip=lambda p: p.suffix in (".h", ".json"))
    for name in ("solaire.odlg", "dialogue_voice.dsb"):
        ctx.take(out / name, f"maps/{BURG}/{name}")
    (ctx.headers / "solaire_source_tables.h").write_bytes((out / "solaire_source_tables.h").read_bytes())


def hellkite(ctx: StepContext) -> None:
    out = ctx.scratch("hellkite")
    ctx.module("dsconv.gameplay.hellkite", "--game", ctx.game, "--out", out, "--cache", ctx.scratch("cache"),
               "--tex3ds", ctx.tex3ds, "--baseline", ctx.dataset)
    # c1201 is the bridge model this module also converts (production took it from the same run).
    for model in ("c3430", "c2550", "c1201"):
        if (out / "chars" / model).is_dir():
            ctx.take_tree(out / "chars" / model, f"maps/{BURG}/chars/{model}",
                          skip=lambda p: p.suffix in (".h", ".json"))


BURG_CHUNK_CAP = 1 << 20


def burg_cells(ctx: StepContext) -> None:
    # docs/gameplay/BRIDGE_STREAMING_STABILITY.md: oversized non-background cells split at existing chunk
    # boundaries (bundle 0ed960687c84ec74 -> 6917875011c452dc, 749 -> 2151 cells in production).
    # Per chunk the cap only rejects; it never merges. Production used 920672 (its largest chunk); the
    # current conversion's largest (cell 629, chunk 1890) is 933136 bytes, which blocked the step and left
    # Burg with 819 cells up to 1.7 MB (out/geometry-holes-20261215). The output is the same for any cap
    # at or above the largest chunk.
    out = ctx.scratch("cells")
    try:
        ctx.module("dsconv.streaming_cells", ctx.map_dataset(BURG) / "scene.dsm", out / "scene.dsm",
                   "--max-blob-bytes", BURG_CHUNK_CAP, "--per-chunk", "--report", out / "report.json")
    except BuildError as error:
        # The repacker splits only at chunk boundaries and refuses a chunk larger than the cap.
        if "exceeds cap" not in str(error):
            raise
        raise StepBlocked(f"the Burg conversion has a chunk larger than the cap of {BURG_CHUNK_CAP} bytes "
                          "(" + str(error).rsplit("ValueError: ", 1)[-1].splitlines()[0] + ")") from None
    ctx.take(out / "scene.dsm", f"maps/{BURG}/scene.dsm")


def parish_garrison(parts: str) -> Callable[[StepContext], None]:
    def run(ctx: StepContext) -> None:
        # burg_encounters places the Parish instances itself since the church commit; production ran it
        # earlier and added them with this step. Instance names are null-padded INST rows of the DSA.
        first = {"garrison": b"c2500_0034\0", "church": b"c2500_0002\0"}[parts]
        if first in (ctx.map_dataset(BURG) / "chars" / "c2500" / "c2500.dsa").read_bytes():
            raise StepBlocked(f"burg-encounters already placed the Parish {parts} instances; this step's "
                              "animation additions have no producer in that case")
        out = ctx.root / "garrison"
        ctx.module("dsconv.gameplay.parish_garrison", "--game", ctx.game, "--base", ctx.dataset, "--out", out,
                   "--work", ctx.scratch("work"), "--tex3ds", ctx.tex3ds, "--parts", parts)
        take_bundle_files(ctx, out)

    return run


def parish_player(ctx: StepContext) -> None:
    out = ctx.root / "player"
    ctx.module("dsconv.gameplay.parish_player", "--game", ctx.game, "--base", ctx.dataset, "--output", out,
               "--tex3ds", ctx.tex3ds)
    take_bundle_files(ctx, out)


def parish_gate(ctx: StepContext) -> None:
    out = ctx.root / "gate"
    ctx.module("dsconv.gameplay.parish_gate", "--game", ctx.game, "--parent-map", ctx.map_dataset(BURG),
               "--output", out, "--cache", ctx.scratch("cache"), "--tex3ds", ctx.tex3ds)
    ctx.take_tree(out, f"maps/{BURG}", skip=lambda p: p.suffix in (".h", ".json"))


def parish_special(ctx: StepContext) -> None:
    out = ctx.scratch("special")
    ctx.module("dsconv.gameplay.parish_special", "--game", ctx.game, "--out", out,
               "--header", ctx.headers / "parish_special_tables.h", "--map-dir", ctx.scratch("map"),
               "--cache", ctx.scratch("cache"), "--tex3ds", ctx.tex3ds)
    for model in ("c2560", "c2570", "c2793", "c3460"):
        ctx.take_tree(ctx.root / "map" / "chars" / model, f"maps/{BURG}/chars/{model}",
                      skip=lambda p: p.suffix in (".h", ".json"))


def bell_gargoyles(ctx: StepContext) -> None:
    out = ctx.scratch("gargoyles")
    ctx.module("dsconv.gameplay.bell_gargoyles", "--game", ctx.game, "--out", out,
               "--header", ctx.headers / "bell_gargoyle_source_tables.h",
               "--fog-header", ctx.headers / "bell_gargoyle_fog_source.h",
               "--bell-header", ctx.headers / "parish_bell_source.h", "--map-dir", ctx.scratch("map"),
               "--bell-cutscene", ctx.scratch("bell-cutscene"),
               "--cache", ctx.scratch("cache"), "--tex3ds", ctx.tex3ds)
    # c5350 with the tail-cut clip 8000, and the cut tail c5352 (clip 8100 only; EMEVD 11015397).
    for model in ("c5350", "c5352"):
        ctx.take_tree(ctx.root / "map" / "chars" / model, f"maps/{BURG}/chars/{model}",
                      skip=lambda p: p.suffix in (".h", ".json"))
    # Cutscene 100100: camera, player/bell poses and the cinematic bell o1303 (CrowTransfer).
    ctx.take_tree(ctx.root / "bell-cutscene", f"maps/{BURG}", skip=lambda p: p.suffix in (".h", ".json"))


# ------------------------------------------------------------------------------------ player resources
PLAYER = tuple(f"maps/{m}/chars/c0000/c0000.dsa" for m in MAPS)
PORTS = Path(__file__).resolve().parent / "ports"
PLAYER_ORDER = PORTS / "player_clip_order.json"


# Cutscene 100100 (Bell of Awakening): its far cuts 30 and 35 as a pre-rendered DSV1 frame pack. It was
# rendered once in Azahar by the pre-render build (config dev_prerender=1, CMake DS_LINEAR_HEAP_MB=56) and
# packed by dsconv.cinematic_video (cuts 30,35, dup_pixels 96): 430 frames, 427 ETC1 images. Console run
# 2026-12-10: 429 frames shown, none held, blank or skipped. Without it the runtime draws the far cuts' fallback.
BELL_VIDEO = ROOT / "data" / "cinematics" / "s100100.dsv"
BELL_VIDEO_SHA256 = "50208e3fb1b62e8bbc21b5854313aff07bfe443af7ee0fad577ecb4d7b5e5b03"
# The far cuts of the crow's flight, pre-rendered by the maintainer (docs/ASSET_RECIPE.md). Not in the repository: without
# them the game draws those cuts itself, with the far land missing.
CROW_VIDEOS = {"s180125.dsv": ASYLUM, "s100225.dsv": FIRELINK}
BELL_VIDEO_HEADER = struct.Struct("<4sIII")  # magic, version, scene, fps (dsconv.cinematic_video.HEADER)


def bell_video(ctx: StepContext) -> None:
    data = BELL_VIDEO.read_bytes()
    if hashlib.sha256(data).hexdigest() != BELL_VIDEO_SHA256:
        raise BuildError(f"{ctx.step.name}: {BELL_VIDEO} is not the recorded cutscene 100100 pack")
    magic, version, scene, fps = BELL_VIDEO_HEADER.unpack_from(data)
    if (magic, version, scene, fps) != (b"DSV1", 1, 100100, 30):
        raise BuildError(f"{ctx.step.name}: unexpected DSV header {magic!r} v{version} scene {scene} {fps} fps")
    ctx.take(BELL_VIDEO, f"maps/{BURG}/cinematics/s100100.dsv")


def crow_videos(ctx: StepContext) -> None:
    for name, map_id in CROW_VIDEOS.items():
        path, scene = BELL_VIDEO.with_name(name), int(name[1:7])
        if not path.is_file():
            continue
        header = BELL_VIDEO_HEADER.unpack(path.read_bytes()[:BELL_VIDEO_HEADER.size])
        if header != (b"DSV1", 1, scene, 30):
            raise BuildError(f"{ctx.step.name}: unexpected DSV header {header} in {path}")
        ctx.take(path, f"maps/{map_id}/cinematics/{name}")


def _file_digest(path: Path) -> str:
    # Port modules live outside CODE_DIRS: their digest in the step's params keys that step alone.
    return hashlib.sha256(path.read_bytes()).hexdigest()[:16]


def player_base(ctx: StepContext) -> None:
    out = ctx.root / "player"
    if out.exists():
        remove_tree(out)
    ctx.module("build_system.ports.player_base", "--game", ctx.game, "--order", PLAYER_ORDER, "--out", out,
               "--tex3ds", ctx.tex3ds, "--cache", ctx.scratch("cache"), "--jobs", ctx.jobs)
    # Production copied the Asylum player into Firelink and the Burg: every map gets the same files.
    for map_id in MAPS:
        ctx.take_changed(out / map_id, f"maps/{map_id}/chars/c0000")


def single_bundle(out: Path) -> Path:
    """Bundle-assembly modules write <out>/<dataset id>/ (or <out>/assets/) next to their reports."""
    found = [d for d in sorted(out.iterdir()) if d.is_dir() and (d / "maps").is_dir()]
    if len(found) != 1:
        raise BuildError(f"expected one assembled bundle in {out}, found {[d.name for d in found]}")
    return found[0]


def trade_death(ctx: StepContext) -> None:
    out = ctx.root / "bundle"
    ctx.module("dsconv.trade_death", "--game-dir", ctx.game, "--base-bundle", ctx.dataset, "--out", out,
               "--cache", ctx.scratch("cache"))
    ctx.take_changed(out)


def homeward_icon(ctx: StepContext) -> None:
    # The Homeward Bone inventory icon that production's untracked status overlay appended (2026-12-04).
    out = ctx.root / "port"
    if out.exists():
        remove_tree(out)
    ctx.module("build_system.ports.homeward_icon", "--game", ctx.game, "--bundle", ctx.dataset, "--out", out)
    ctx.take(out / "ui" / "ui_original.dsu", "ui/ui_original.dsu")


def warrior(ctx: StepContext) -> None:
    out = ctx.root / "warrior"
    ctx.module("dsconv.gameplay.warrior_assembly", "--game-dir", ctx.game, "--base-bundle", ctx.dataset,
               "--out", out, "--tex3ds", ctx.tex3ds, "--body-header", ctx.headers / "player_body_source.h")
    ctx.take_changed(single_bundle(out))


def hellkite_repeat(ctx: StepContext) -> None:
    rel = f"maps/{BURG}/chars/c3430/c3430.dsa"
    out = ctx.root / "c3430.dsa"
    ctx.module("dsconv.gameplay.hellkite_repeat", "--game", ctx.game, "--out", ctx.scratch("source"),
               "--base", ctx.dataset / rel, "--asset", out, "--work", ctx.root / "work", "--tex3ds", ctx.tex3ds)
    ctx.take(out, rel)
    (ctx.headers / "hellkite_repeat_source.h").write_bytes((ctx.root / "source" / "hellkite_repeat_source.h").read_bytes())


def hellkite_battle(ctx: StepContext) -> None:
    # hellkite-ground 2026-12-04 (convert_assets.py): the battle clips appended to the repeat step's c3430,
    # plus the detached tail actor c3431, which shares the c3430 texture.
    out, work = ctx.scratch("source"), ctx.root / "work"
    if work.exists():
        remove_tree(work)
    ctx.module("dsconv.gameplay.hellkite_battle", "--game", ctx.game, "--out", out,
               "--base", ctx.map_dataset(BURG) / "chars/c3430/c3430.dsa", "--work", work, "--tex3ds", ctx.tex3ds)
    (ctx.headers / "hellkite_battle_source.h").write_bytes((out / "hellkite_battle_source.h").read_bytes())
    ctx.take(work / "c3430.dsa", f"maps/{BURG}/chars/c3430/c3430.dsa")
    ctx.take(work / "donor/c3430.t3x", f"maps/{BURG}/chars/c3430/c3430.t3x")
    ctx.take_tree(work / "tail", f"maps/{BURG}/chars/c3431")


def bundle_assembly(module: str, flag: str = "--base-bundle", game_flag: str = "--game-dir",
                    extra: tuple = ()) -> Callable[[StepContext], None]:
    def run(ctx: StepContext) -> None:
        out = ctx.root / "assembly"
        args = [game_flag, ctx.game, flag, ctx.dataset, "--out", out, "--tex3ds", ctx.tex3ds]
        for name, value in extra:
            args += [name, ctx.headers / value if value.endswith(".h") else ctx.root / value]
        ctx.module(module, *args)
        ctx.take_changed(single_bundle(out))

    return run


# ------------------------------------------------------------------------------------ shared resources
def original_ai(ctx: StepContext) -> None:
    out = ctx.scratch("original-ai")
    ctx.module("dsconv.ai_scripts", "--game", ctx.game, "--out", out)
    ctx.module("dsconv.ai_profiles", "--game", ctx.game, "--out", out)
    ctx.take(out / "original.dai", "ai/original.dai")
    ctx.take(out / "original.aip", "ai/original.aip")


def oscar_dialogue(ctx: StepContext) -> None:
    out = ctx.scratch("dialogue") / "oscar.odlg"
    ctx.module("dsconv.gameplay.oscar_dialogue", "--game-dir", ctx.game,
               "--dataset", ROOT / "data" / "gameplay" / "asylum" / "oscar.json", "--out", out)
    ctx.take(out, "dialogue/oscar.odlg")


def original_ui(ctx: StepContext) -> None:
    out = ctx.scratch("ui")
    ctx.module("dsconv.ui.ui_convert", "--game-dir", ctx.game, "--out", out, "--no-compare")
    ctx.take(out / "ui_original.dsu", "ui/ui_original.dsu")


def title(ctx: StepContext) -> None:
    out = ctx.scratch("title")
    ctx.module("dsconv.ui.title_convert", "--game-dir", ctx.game, "--out", out)
    for name in ("title.dsu", "title.dsb", "title_manifest.json"):
        ctx.take(out / name, f"ui/title/{name}")


def credits(ctx: StepContext) -> None:
    """Optional: the film is Bink, which not every ffmpeg reads. Without it the game goes from an ending to its title."""
    ffmpeg = os.environ.get("DS_FFMPEG") or shutil.which("ffmpeg")
    if not ffmpeg:
        ctx.log.info("no ffmpeg (DS_FFMPEG): the build has no closing credits")
        return
    listed = subprocess.run([ffmpeg, "-v", "quiet", "-decoders"], capture_output=True, text=True).stdout
    if "binkvideo" not in listed:
        ctx.log.info(f"{ffmpeg} has no Bink decoder: the build has no closing credits")
        return
    out = ctx.scratch("credits")
    ctx.module("dsconv.credits", "--game-dir", ctx.game, "--out", out, "--ffmpeg", ffmpeg)
    for name in ("credits.cst", "credits.dsb"):
        ctx.take(out / "ui/credits" / name, f"ui/credits/{name}")


# Production wrote both merchant camera files on 2026-11-28 (commit 4c89dc1) in collision format DSC1,
# hours before commit 1af9f55 raised the format to DSC2 (MSB hit filter in the part flags). The runtime
# compiles in their CRCs (src/runtime/maps/merchant_camera_source.h), so the recipe keeps DSC1 for them.
MERCHANT_CAMERA_COLLISION_VERSION = 1


def merchant_camera(ctx: StepContext) -> None:
    out = ctx.scratch("camera")
    ctx.module("dsconv.merchant_camera", "--game-dir", ctx.game, "--output", out,
               "--header", ctx.headers / "merchant_camera_source.h",
               "--collision-version", str(MERCHANT_CAMERA_COLLISION_VERSION))
    for path in sorted(out.glob("*.dsc")):
        ctx.take(path, f"camera/{path.name}")


TREASURE_HEADER = ROOT / "src/visuals/treasure_source_tables.h"


def treasure(ctx: StepContext) -> None:
    # gameplay-effects 2026-12-03: treasure_visuals with a scope file that was not kept; the port reads the
    # same scope back from the tracked header (build_system/ports/treasure_scope.py).
    scope = ctx.scratch("treasure-scope") / "scope.json"
    ctx.module("build_system.ports.treasure_scope", TREASURE_HEADER, scope)
    out = ctx.scratch("treasure")
    ctx.module("dsconv.treasure_visuals", ctx.game, out, "--tex3ds", ctx.tex3ds, "--cache", ctx.scratch("cache"),
               "--scope", scope, "--header", ctx.headers / "treasure_source_tables.h")
    for map_id in MAPS:
        ctx.take(out / "treasure_1036.t3x", f"maps/{map_id}/treasure_1036.t3x")


def crow_transfer(ctx: StepContext) -> None:
    out = ctx.root / "bundle"
    ctx.script(ROOT / "tools" / "export_crow_transfer.py", "--source", ctx.game, "--accepted-assets", ctx.dataset,
               "--output", out, "--cache", ctx.scratch("cache"), "--tex3ds", ctx.tex3ds,
               "--visibility-header", ctx.headers / "crow_transfer_source.h")
    ctx.take_changed(out)


SOUND_RECORD = PORTS / "sound_banks.json"


def _port_tree(ctx: StepContext, name: str, *args: object) -> None:
    """Run a port that writes <out>/maps/... in bundle layout and overlay those files."""
    out = ctx.root / "port"
    if out.exists():
        remove_tree(out)
    ctx.module(f"build_system.ports.{name}", *args, "--out", out)
    ctx.take_tree(out / "maps", "maps")


def burg_music(ctx: StepContext) -> None:
    # Undead Burg ambience and the Taurus Demon music (dsconv.ambience, dsconv.music, entity 1013802) and the gargoyle music (entity 1013800).
    _port_tree(ctx, "audio", "burg-music", "--game", ctx.game)


def sound_banks(ctx: StepContext) -> None:
    # milestone 74 and firelink-encounters rebuilt the Burg and Firelink banks from their characters' cues.
    _port_tree(ctx, "audio", "base-banks", "--game", ctx.game, "--record", SOUND_RECORD)


def crow_return(ctx: StepContext) -> None:
    _port_tree(ctx, "crow_return", "--game", ctx.game, "--bundle", ctx.dataset, "--cache", ctx.scratch("cache"),
               "--tex3ds", ctx.tex3ds, "--headers", ctx.headers)


def sound_additions(ctx: StepContext) -> None:
    _port_tree(ctx, "audio", "additions", "--game", ctx.game, "--record", SOUND_RECORD, "--bundle", ctx.dataset)


def gargoyle_sounds(ctx: StepContext) -> None:
    # gargoyle_sounds.dsb: the c5350/c5352 TAE cues of the exported clips, 535099999, 888888888 and the bell
    # 130300002 (inputs in ports/sound_banks.json "gargoyle"). Reads the c5350/c5352 .dsa of the bundle so far.
    out = ctx.scratch("gargoyle-sounds")
    ctx.module("dsconv.gameplay.gargoyle_sounds", "--game", ctx.game, "--map-dir", ctx.map_dataset(BURG),
               "--out", out / "gargoyle_sounds.dsb", "--report", ctx.root / "gargoyle_sounds.json")
    ctx.take(out / "gargoyle_sounds.dsb", f"maps/{BURG}/gargoyle_sounds.dsb")


ADJACENT_NAMES = PORTS / "adjacent_visuals.json"


def adjacent_visuals(ctx: StepContext) -> None:
    # world-visuals 2026-11-28 + D2 2026-12-04: the other m10 map's chunks, textures and light rows.
    _port_tree(ctx, "adjacent_visuals", "--bundle", ctx.dataset, "--record", ADJACENT_NAMES)


BURG_LINEAGE = PORTS / "burg_lineage.json"


def burg_lineage(ctx: StepContext) -> None:
    # The Burg c2500/c2540/c2550 that the Parish steps extend (burg-encounters places their instances itself).
    _port_tree(ctx, "burg_lineage", "--game", ctx.game, "--record", BURG_LINEAGE, "--cache", ctx.scratch("cache"),
               "--tex3ds", ctx.tex3ds)


CHARACTER_CHAINS = PORTS / "character_chains.json"


def optional_characters(ctx: StepContext) -> None:
    # c2792 (Burg, Asylum) and n6024: tracked conversions plus production's recorded clip appends.
    _port_tree(ctx, "optional_characters", "--game", ctx.game, "--record", CHARACTER_CHAINS,
               "--cache", ctx.scratch("cache"), "--tex3ds", ctx.tex3ds, "--headers", ctx.headers)


def firelink_characters(ctx: StepContext) -> None:
    # Firelink enemies, merchant and humans; each model folder replaces the one in the bundle.
    out = ctx.root / "port"
    if out.exists():
        remove_tree(out)
    ctx.module("build_system.ports.firelink_characters", "--game", ctx.game, "--record", CHARACTER_CHAINS,
               "--cache", ctx.scratch("cache"), "--tex3ds", ctx.tex3ds, "--headers", ctx.headers, "--out", out)
    for model in sorted((out / "maps" / FIRELINK / "chars").iterdir()):
        ctx.take_changed(model, f"maps/{FIRELINK}/chars/{model.name}")


def burg_ladder(ctx: StepContext) -> None:
    # The object half of gameplay.world_resources; player-base already has its player clip 8005.
    _port_tree(ctx, "burg_ladder", "--game", ctx.game, "--cache", ctx.scratch("cache"), "--tex3ds", ctx.tex3ds)


def breakables(ctx: StepContext) -> None:
    # Breakable props: breakables.dbk (runs bound to the final scene.dsm), collision parts appended to
    # collision.dsc/.bvh, and breakables/debris.dpk. After every step that writes a scene or a collision: the CRCs bind them.
    for name in (ASYLUM, BURG, FIRELINK):
        out = ctx.scratch(f"breakables-{name}")
        ctx.module("dsconv.breakable_pack", "--game-dir", ctx.game, "--map-dir", ctx.map_dataset(name),
                   "--out-map-dir", out / "map", "--map", name, "--work-dir", out / "work",
                   "--tex3ds", ctx.tex3ds, "--cache", ctx.scratch("cache"), "--report", out / "report.json")
        for rel in ("breakables.dbk", "collision.dsc", "collision.bvh", "breakables/debris.dpk"):
            ctx.take(out / "map" / rel, f"maps/{name}/{rel}")


def story_objects(ctx: StepContext) -> None:
    # The few objects the events of Firelink and the Burg change (lever, lift, burning barrel, ...) as actors: objs/, hidden static
    # draws in scene.dsm and the rebound breakables.dbk. After `breakables` (it rewrites that file), before `people` and
    # `map-seams` (both read objs/).
    for map_id in (FIRELINK, BURG):
        work = ctx.copy_of(f"maps/{map_id}")
        ctx.module("dsconv.gameplay.story_objects", "--game-dir", ctx.game, "--map", map_id, "--map-dir", work,
                   "--cache", ctx.scratch("cache"), "--tex3ds", ctx.tex3ds, "--report", ctx.root / f"{map_id}.story.json")
        if map_id == BURG:   # the soldiers its script brings join the models the map has anyway
            ctx.module("dsconv.gameplay.burg_guests", "--game-dir", ctx.game, "--map-dir", work, "--tex3ds", ctx.tex3ds,
                       "--cache", ctx.scratch("cache"))
        ctx.take_changed(work, f"maps/{map_id}")


def doors_and_bodies(ctx: StepContext) -> None:
    # The two doors of Firelink the map conversion leaves out (collision.dsc/.bvh and the rebound breakables.dbk) and the posed
    # corpses of the three hand-written maps, appended to scene.dsm. After `story_objects`, before `people` and `out_of_view`.
    for map_id in (FIRELINK, BURG, ASYLUM):
        work = ctx.copy_of(f"maps/{map_id}")
        if map_id == FIRELINK:
            ctx.module("dsconv.gameplay.map_doors", "--game-dir", ctx.game, "--map-dir", work, "--cache", ctx.scratch("cache"),
                       "--tex3ds", ctx.tex3ds)
        ctx.module("dsconv.posed_bodies", "--game-dir", ctx.game, "--map", map_id, "--map-dir", work,
                   "--work", ctx.scratch(f"bodies-{map_id}"), "--tex3ds", ctx.tex3ds)
        ctx.take_changed(work, f"maps/{map_id}")


def people(ctx: StepContext) -> None:
    # The people of the Burg and Firelink with their events, models, talks and voices, by the converters of the
    # data-driven maps. After `breakables`: the props are taken from the maps without events.dsq.
    for map_id in (BURG, FIRELINK):
        work = ctx.copy_of(f"maps/{map_id}")
        ctx.module("dsconv.gameplay.map_events", "--game-dir", ctx.game, "--map", map_id, "--map-dir", work,
                   "--report", ctx.root / f"{map_id}.events.json")
        ctx.module("dsconv.gameplay.map_encounters", "--game-dir", ctx.game, "--map", map_id, "--map-dir", work,
                   "--player", work / "chars" / "c0000", "--cache", ctx.scratch("cache"), "--tex3ds", ctx.tex3ds,
                   "--report", ctx.root / f"{map_id}.people.json")
        # The player's own clips in those events: the oaths and the kneeling.
        ctx.module("dsconv.gameplay.map_actions", "--game-dir", ctx.game, "--map", map_id, "--map-dir", work)
        ctx.take_changed(work, f"maps/{map_id}")


def bounce_clips(ctx: StepContext) -> None:
    # After every step that writes an enemy's file, before map_sounds: the clips have sounds of their own.
    works = {map_id: ctx.copy_of(f"maps/{map_id}/chars") for map_id in MAPS}
    ctx.module("dsconv.gameplay.bounce_clips", "--game-dir", ctx.game, "--tex3ds", ctx.tex3ds, "--cache", ctx.scratch("cache"),
               *(part for work in works.values() for part in ("--map-dir", work.parent)))
    for map_id, work in works.items():
        ctx.take_changed(work, f"maps/{map_id}/chars")


def map_sounds(ctx: StepContext) -> None:
    # After every step that writes a model, a prop or an event script: those name the sounds of a map. The recorded cues
    # of the banks above predate the weapon classes, the spells and the people.
    _port_tree(ctx, "audio", "map-sounds", "--game", ctx.game, "--bundle", ctx.dataset)


def items(ctx: StepContext) -> None:
    out = ctx.scratch("items")
    ctx.module("dsconv.gameplay.item_catalog", "--game-dir", ctx.game, "--out", out)
    for name in ("catalog.dsi", "details.dsi"):
        ctx.take(out / name, f"items/{name}")


def shared_player(ctx: StepContext) -> None:
    # chars/c0000: the player's files once for all maps. The class creator reads the armour packs only there. Last: the
    # steps before read and write the maps' own folders.
    folders = [f"maps/{map_id}/chars/c0000" for map_id in MAPS]
    for rel in folders:
        ctx.copy_of(rel)
    root = ctx.root / "inplace"
    ctx.module("dsconv.shared_player", root)
    ctx.take_tree(root / "chars", "chars")
    for rel in folders:
        ctx.take_changed(root / rel, rel)


def data_map(map_id: str) -> Step:
    """A map that runs from the game's own data (runtime/maps/scripted_map): one command line converts all of them."""
    def run(ctx: StepContext) -> None:
        out = ctx.scratch("convert")
        ctx.script(CONVERT_ALL, "--game-dir", ctx.game, "--out", out, "--maps", map_id, "--jobs", 1,
                   "--finish", ctx.dataset, "--tex3ds", ctx.tex3ds, what=f"{map_id} (log: {out / 'logs'})")
        ctx.take_tree(out / "low" / "sdmc" / "3ds" / "DarkSouls3DS" / "maps" / map_id, f"maps/{map_id}")
        remove_tree(out / "low")  # the overlay has it
    return Step(f"world-{map_id}", 7, run, params={"driver": _file_digest(CONVERT_ALL)}, reads_bundle=True, group="world",
                weight=4, requires=("chars/c0000/c0000.dsa", f"maps/{FIRELINK}/bombs.bfx"),
                description=f"{map_id}: geometry, light, events, enemies, objects, water, effects, sounds")


def map_seams(ctx: StepContext) -> None:
    # Where the floors of two maps meet, and the neighbour's walls around that place. It needs the final collision of
    # both sides, so it runs once for all maps, before a map that is not published is taken out again.
    source, maps, game = ctx.dataset / "maps", ctx.root / "inplace" / "maps", ctx.game
    ids = sorted(p.name for p in source.iterdir() if (p / "collision.dsc").is_file())
    for map_id in ids:
        (maps / map_id).mkdir(parents=True, exist_ok=True)
        for name in SEAM_FILES + SWEEP_FILES:
            if (source / map_id / name).is_file():
                (maps / map_id / name).parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(source / map_id / name, maps / map_id / name)
    if {"m10_03_00_00", "m18_02_00_00"} & set(ids):
        game = ctx.scratch("zone-game")
        ctx.module("dsconv.map_zones", "--game-dir", ctx.game, "--out", game)
    ctx.module("dsconv.map_seams", "--game-dir", game, "--maps-dir", maps, "--report", ctx.root / "seams.json")
    for map_id in ids:
        for path in sorted(p for p in (maps / map_id).iterdir() if p.is_file()):
            old = source / map_id / path.name
            if not old.is_file() or not same_file(old, path):
                ctx.take(path, f"maps/{map_id}/{path.name}")


def story_scenes(ctx: StepContext) -> None:
    # The game's scenes from data, for the maps written by hand too. The people and objects of a scene are models of its own map or
    # of another one, so it runs once for all maps, before a map that is not published is taken out again.
    out = ctx.scratch("story")
    ctx.module("dsconv.story_all", "--game-dir", ctx.game, "--maps-dir", ctx.dataset / "maps", "--player", ctx.dataset / "chars" / "c0000",
               "--tex3ds", ctx.tex3ds, "--cache", ctx.scratch("story-cache"), "--out", out, "--jobs", ctx.jobs, "--report", ctx.root / "story.json")
    ctx.take_tree(out, "maps")


def out_of_view(ctx: StepContext) -> None:
    # sight.dss and clusters.dct: walls nobody sees through, bounds of small runs of triangles. The game leaves out what
    # they rule out; both name the collision.dsc and scene.dsm they were made for, so no step after this one writes those.
    maps = ctx.root / "inplace"
    ids = sorted(p.parent.name for p in (ctx.dataset / "maps").glob("*/scene.dsm"))
    for map_id in ids:
        (maps / map_id).mkdir(parents=True, exist_ok=True)
        for name in ("scene.dsm", "collision.dsc"):
            shutil.copyfile(ctx.dataset / "maps" / map_id / name, maps / map_id / name)
    for module in ("dsconv.map_sight", "dsconv.map_clusters"):
        ctx.module(module, "--maps-dir", maps)
    for map_id in ids:
        ctx.take(maps / map_id / "sight.dss", f"maps/{map_id}/sight.dss")
        if (maps / map_id / "clusters.dct").is_file():  # no table where it would be too large: that map is drawn by batches
            ctx.take(maps / map_id / "clusters.dct", f"maps/{map_id}/clusters.dct")


def compact_keys(ctx: StepContext) -> None:
    # The last step: every character file keeps its animation keys without the values that never change (about half the
    # bytes to store and to read). The converters above read both forms, the game too.
    out = ctx.scratch("compact")
    ctx.module("dsconv.compact_keys", ctx.dataset, "--out", out, "--jobs", ctx.jobs)
    for path in sorted(p for p in out.rglob("*.dsa")):
        rel = path.relative_to(out)
        if not same_file(path, ctx.dataset / rel):
            ctx.take(path, rel.as_posix())
    remove_tree(out)


def unpublished(keep: tuple[str, ...]) -> Callable[[StepContext], None]:
    def run(ctx: StepContext) -> None:
        # Its neighbours keep the borrowed floor and walls at the border: the game closes the way there with a message.
        gone = sorted(p.relative_to(ctx.dataset).as_posix() for p in (ctx.dataset / "maps").rglob("*")
                      if p.is_file() and p.relative_to(ctx.dataset / "maps").parts[0] not in keep)
        (ctx.root / "removed.json").write_text(json.dumps(gone, indent=1) + "\n", encoding="utf-8")
    return run


# ------------------------------------------------------------------------------------ the recipe
def production_steps(maps: tuple[str, ...] = MAPS + DATA_MAPS) -> list[Step]:
    """`maps`: the maps of the bundle. The three hand-written ones are always in it."""
    unknown = sorted(set(maps) - set(MAPS + DATA_MAPS))
    if unknown:
        raise BuildError(f"no such map: {', '.join(unknown)}")
    keep = MAPS + tuple(m for m in DATA_MAPS if m in maps)
    videos = {n: _file_digest(BELL_VIDEO.with_name(n)) for n in CROW_VIDEOS if BELL_VIDEO.with_name(n).is_file()}
    steps = [
        base_map(ASYLUM), base_map(FIRELINK), base_map(BURG),
        Step("asylum-lighting", 5, asylum_lighting, reads_bundle=True, description="source lighting (m18)"),
        Step("asylum-water", 5, asylum_water, group="asylum-extras", description="water surface (m18)"),
        Step("asylum-cutscene", 5, asylum_cutscene, group="asylum-extras", description="opening cutscene companions"),
        Step("asylum-kick", 5, asylum_kick, reads_bundle=True,
             requires=tuple(f"maps/{ASYLUM}/chars/{m}/{m}.dsa" for m in ("c2500", "c2550")),
             params={"port": _file_digest(PORTS / "asylum_kick.py")},
             description="Asylum c2500/c2550 kick-receiving clips (port of the RC phase 2.2 append)"),
        Step("burg-lighting", 5, burg_lighting, reads_bundle=True, description="source lighting and bonfire (m10_01)"),
        Step("firelink", 5, firelink, reads_bundle=True,
             description="Firelink NPCs, lighting, sound, music and voices"),
        Step("firelink-bonfire", 5, firelink_bonfire, reads_bundle=True, description="Firelink bonfire flame"),
        Step("firelink-lift", 5, firelink_lift, reads_bundle=True, description="Firelink-Parish lift o1460"),
        Step("bombs", 5, bombs, group="effects", description="firebomb effects"),
        fog_gates(ASYLUM), fog_gates(BURG), fog_gates(FIRELINK),
        Step("original-ai", 6, original_ai, group="shared", description="original Lua AI and profiles"),
        Step("oscar-dialogue", 6, oscar_dialogue, group="shared", description="Oscar dialogue bank"),
        Step("original-ui", 6, original_ui, group="shared", description="original menu and HUD atlas"),
        Step("title", 6, title, group="shared", description="title screen"),
        Step("credits", 6, credits, group="shared", description="closing credits (needs an ffmpeg that reads Bink)"),
        Step("merchant-camera", 6, merchant_camera, group="shared", description="merchant camera collision",
             params={"collision_version": MERCHANT_CAMERA_COLLISION_VERSION}),
        Step("treasure", 6, treasure, group="shared", params={"port": _file_digest(PORTS / "treasure_scope.py"),
                                                              "header": _file_digest(TREASURE_HEADER)},
             description="treasure shine texture"),
        Step("crow-transfer", 6, crow_transfer, reads_bundle=True, description="crow transfer cutscenes"),
        Step("burg-music", 7, burg_music, params={"port": _file_digest(PORTS / "audio.py")},
             description="Burg ambience, boss music and gargoyle music"),
        Step("sound-banks", 7, sound_banks,
             params={"port": _file_digest(PORTS / "audio.py"), "record": _file_digest(SOUND_RECORD)},
             description="Burg and Firelink sound bank rebuilds"),
        Step("crow-return", 7, crow_return, reads_bundle=True, params={"port": _file_digest(PORTS / "crow_return.py")},
             description="return crow cutscenes, nest object and sounds"),
        Step("burg-encounters", 7, burg_encounters, reads_bundle=True, description="Burg enemies c2500/c2540/c2550"),
        Step("taurus", 7, taurus, reads_bundle=True, description="Taurus Demon"),
        Step("burg-alley", 7, burg_alley, reads_bundle=True, requires=(f"maps/{BURG}/objs/o1318/o1318.dsa",),
             description="Burg alley door o1318"),
        Step("solaire", 7, solaire, group="burg-npcs", description="Solaire (n6001), dialogue and voices"),
        Step("hellkite", 7, hellkite, reads_bundle=True, description="Hellkite (c3430) and bridge c2550"),
        Step("burg-cells", 7, burg_cells, reads_bundle=True, description="Burg streaming cells split per chunk"),
        Step("trade-death", 7, trade_death, reads_bundle=True, requires=("ui/ui_original.dsu",),
             description="merchant dialogue, death skin, voices"),
        Step("homeward-icon", 7, homeward_icon, reads_bundle=True, requires=("ui/ui_original.dsu",),
             params={"port": _file_digest(PORTS / "homeward_icon.py")},
             description="Homeward Bone inventory icon (port of the untracked status overlay)"),
        Step("warrior", 7, warrior, reads_bundle=True, requires=(*PLAYER, "ui/creator"),
             superseded_by="player-base", description="Knight/Warrior player geometry"),
        Step("hellkite-repeat", 7, hellkite_repeat, reads_bundle=True,
             requires=(f"maps/{BURG}/chars/c3430/c3430.dsa",), description="Hellkite repeat attacks"),
        Step("hellkite-battle", 7, hellkite_battle, reads_bundle=True,
             requires=(f"maps/{BURG}/chars/c3430/c3430.dsa",), description="Hellkite battle clips and tail actor"),
        Step("player-base", 7, player_base, reads_bundle=True, weight=3,
             params={"port": _file_digest(PORTS / "player_base.py"), "order": _file_digest(PLAYER_ORDER)},
             description="player c0000 before the Drake Sword (port of the untracked player steps)"),
        Step("drake-sword", 7, bundle_assembly("dsconv.gameplay.drake_sword_assembly"), reads_bundle=True,
             requires=PLAYER, description="Drake Sword (c0000, UI icon)"),
        Step("creator", 7, bundle_assembly("dsconv.gameplay.creator_resources", "--base", "--game",
                                           (("--body-out", "creator_body_source.h"),
                                            ("--motion-out", "creator_motion_source.h"))),
             reads_bundle=True, requires=PLAYER, description="character creation gear and faces"),
        Step("adjacent-visuals", 7, adjacent_visuals, reads_bundle=True,
             params={"port": _file_digest(PORTS / "adjacent_visuals.py"), "record": _file_digest(ADJACENT_NAMES)},
             description="Burg and Firelink adjacent-map chunks, textures and light rows"),
        Step("burg-lineage", 7, burg_lineage,
             params={"port": _file_digest(PORTS / "burg_lineage.py"), "record": _file_digest(BURG_LINEAGE)},
             description="Burg c2500/c2540/c2550 as production grew them before the Parish steps"),
        Step("parish-garrison", 7, parish_garrison("garrison"), params={"parts": "garrison"}, reads_bundle=True,
             requires=tuple(f"maps/{BURG}/chars/{m}/{m}.dsa" for m in ("c2500", "c2550")),
             description="Parish courtyard garrison instances"),
        Step("parish-player", 7, parish_player, reads_bundle=True, requires=(f"maps/{BURG}/chars/c0000/c0000.dsa",),
             description="Parish gate lever motion (c0000)"),
        Step("parish-gate", 7, parish_gate, reads_bundle=True, description="Parish gate objects"),
        Step("skull", 7, bundle_assembly("dsconv.gameplay.skull_motion_assembly"), reads_bundle=True,
             requires=PLAYER, description="Alluring Skull throw (c0000)"),
        Step("parish-church", 7, parish_garrison("church"), params={"parts": "church"}, reads_bundle=True,
             requires=tuple(f"maps/{BURG}/chars/{m}/{m}.dsa" for m in ("c2500", "c2550")),
             description="Parish church instances"),
        Step("parish-special", 7, parish_special, description="Parish boar, Balder and Berenike knights"),
        Step("bell-gargoyles", 7, bell_gargoyles, description="Bell Gargoyles (c5350, cut tail c5352) on the Parish roof, the first bell and cutscene 100100"),
        Step("bell-video", 7, bell_video, params={"video": BELL_VIDEO_SHA256[:16]},
             description="cutscene 100100 far cuts, pre-rendered (data/cinematics/s100100.dsv)"),
        Step("optional-characters", 7, optional_characters,
             params={"port": _file_digest(PORTS / "optional_characters.py"), "record": _file_digest(CHARACTER_CHAINS)},
             description="c2792 (Burg, Asylum) and Hollow Oscar n6024"),
        Step("firelink-characters", 7, firelink_characters, reads_bundle=True,
             params={"port": _file_digest(PORTS / "firelink_characters.py"), "record": _file_digest(CHARACTER_CHAINS)},
             description="Firelink enemies, merchant and humans"),
        Step("burg-ladder", 7, burg_ladder, params={"port": _file_digest(PORTS / "burg_ladder.py")},
             description="Burg kick-down ladder o1208"),
        Step("sound-additions", 7, sound_additions, reads_bundle=True,
             params={"port": _file_digest(PORTS / "audio.py"), "record": _file_digest(SOUND_RECORD)},
             description="bomb, resin and Homeward Bone sounds in every map bank"),
        Step("gargoyle-sounds", 7, gargoyle_sounds, reads_bundle=True,
             requires=(f"maps/{BURG}/chars/c5350/c5350.dsa",),
             params={"port": _file_digest(CONVERTER / "dsconv" / "gameplay" / "gargoyle_sounds.py"),
                     "record": _file_digest(SOUND_RECORD)},
             description="Bell Gargoyles sound bank gargoyle_sounds.dsb"),
        Step("breakables", 7, breakables, reads_bundle=True,
             requires=tuple(f"maps/{m}/{f}" for m in MAPS for f in ("scene.dsm", "collision.dsc")),
             description="breakable props: breakables.dbk, collision parts and debris pack (binds the final scene and collision)"),
        Step("story-objects", 7, story_objects, reads_bundle=True,
             requires=tuple(f"maps/{m}/{f}" for m in (FIRELINK, BURG) for f in ("scene.dsm", "breakables.dbk")) +
                      tuple(f"maps/{BURG}/chars/{c}/{c}.dsa" for c in ("c2500", "c2540", "c2550")),
             params={n: _file_digest(CONVERTER / "dsconv" / "gameplay" / f"{n}.py") for n in ("story_objects", "burg_guests")},
             description="the objects the events of Firelink and the Burg change, as actors, and the Burg's scripted soldiers"),
        Step("doors-and-bodies", 7, doors_and_bodies, reads_bundle=True, weight=2,
             requires=tuple(f"maps/{m}/{f}" for m in MAPS for f in ("scene.dsm", "collision.dsc", "breakables.dbk")),
             params={n: _file_digest(CONVERTER / "dsconv" / n) for n in ("posed_bodies.py", "gameplay/map_doors.py")},
             description="the doors of Firelink and the posed corpses of the three maps with hand-written modules"),
        Step("people", 7, people, reads_bundle=True, requires=PLAYER,
             description="the people of the Burg and Firelink: events, models, talks and voices"),
        Step("bounce-clips", 7, bounce_clips, reads_bundle=True,
             requires=tuple(f"maps/{m}/chars/c2500/c2500.dsa" for m in (ASYLUM, BURG)),
             description="an enemy's blow bounces off a shield: clips 3500 and 3501"),
        Step("map-sounds", 7, map_sounds, reads_bundle=True,
             requires=PLAYER + tuple(f"maps/{m}/{f}" for m in MAPS for f in ("sounds.dsb", "collision.dsc")),
             params={"port": _file_digest(PORTS / "audio.py"),
                     "rule": _file_digest(CONVERTER / "dsconv" / "map_sounds.py")},
             description="every sound that a map's player, people, enemies, objects, props and events ask for"),
        Step("items", 7, items, description="item catalogue and item lots of the whole game"),
        Step("shared-player", 7, shared_player, reads_bundle=True, requires=PLAYER,
             description="the player's files once for all maps (chars/c0000)"),
        # Every map, published or not: a border needs the collision of both sides.
        *(data_map(map_id) for map_id in DATA_MAPS),
        Step("map-seams", 7, map_seams, reads_bundle=True,
             requires=tuple(f"maps/{m}/{f}" for m in MAPS for f in SEAM_FILES),
             description="the borders between the maps: seams.dsw and the neighbour's floor and walls there"),
        Step("story-scenes", 7, story_scenes, reads_bundle=True, weight=4, requires=("chars/c0000/c0000.dsa",),
             params={n: _file_digest(CONVERTER / "dsconv" / n) for n in ("story_all.py", "story_scene.py", "story_props.py", "cutscene_camera.py", "cutscene_audio.py")},
             description="the game's scenes, told by the engine: cutscene_<id>.dst/.dcc/.dcs and the models only they show"),
        Step("unpublished-maps", 7, unpublished(keep), params={"keep": list(keep)}, reads_bundle=True,
             description="takes out the maps that are not published"),
        Step("out-of-view", 7, out_of_view, reads_bundle=True,
             requires=tuple(f"maps/{m}/{f}" for m in MAPS for f in ("scene.dsm", "collision.dsc")),
             params={n: _file_digest(CONVERTER / "dsconv" / n) for n in ("map_sight.py", "map_clusters.py")},
             description="what is out of view on every map: sight.dss, clusters.dct"),
        Step("crow-videos", 7, crow_videos, params=videos,
             description="the far cuts of the crow's flight, pre-rendered (local files of the maintainer)"),
        Step("compact-keys", 7, compact_keys, reads_bundle=True, weight=4,
             params={"compact_keys.py": _file_digest(CONVERTER / "dsconv" / "compact_keys.py")},
             description="animation keys without the values that never change"),
    ]
    empty = {"unpublished-maps": len(keep) == len(MAPS + DATA_MAPS), "crow-videos": not videos}
    return [s for s in steps if not empty.get(s.name)]


def describe(steps: list[Step]) -> list[dict]:
    return [{"step": i + 1, "name": s.name, "stage": s.stage, "description": s.description,
             "reads_bundle": s.reads_bundle, "params": s.params,
             **({"superseded_by": s.superseded_by} if s.superseded_by else {})} for i, s in enumerate(steps)]

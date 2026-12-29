"""Post-pass that adds the breakable objects to one converted map.

Reads a finished map folder (`scene.dsm`, `collision.dsc`) and the owner's game files, and writes into a
separate output folder (the source folder is never touched, `scene.dsm` is not rewritten):

  breakables.dbk         formats.pack_breakables: one record per breakable prop, the runs of its triangles in
                         the scene's batches, the debris models and pieces. `scene_meta_crc32` is the
                         `scene.dsm` header meta CRC, `collision_crc32` the one of the NEW collision.dsc.
  collision.dsc/.bvh     the input collision with one part per breakable prop appended (breakable_collision).
  breakables/debris.dpk  the debris pack of the map's models (breakable_debris; `debris.pack` in its scratch).
  <report>.json          counts and coverage for the build log.

Run it after every step that may rewrite `scene.dsm` or `collision.dsc`: the CRCs bind the final files. Only
`dsconv.map_seams` follows: it copies the neighbour's collision behind the props and keeps the checksum. The step may
run again on its own result; it then leaves out the props and the borrowed borders of the last run.

  python -m dsconv.breakable_pack --game-dir <game> --map-dir <converted map> --out-map-dir <out> \
      --tex3ds <tex3ds> --cache <dir> --report <report.json>
"""
from __future__ import annotations

import argparse
import hashlib
import json
import struct
import tempfile
import time
from pathlib import Path

from . import breakable_collision as BC
from . import breakable_debris as BD
from . import breakable_mask as BM
from . import breakables as B
from . import formats as F
from . import map_seams
from . import validate as V
from .gamedir import map_file

NO_COLLISION_PART = 0xFFFFFFFF   # BreakableRecord.coll_part of a prop without usable intact physics


class PackError(ValueError):
    pass

GATE_PART = b"o1201_1000"     # Parish gate collision part (Burg): its BVH leaves carry the sweep of the gate stroke
# Moving collision parts whose BVH leaves carry their travel (bvh_sweep): object model -> collision parts. The
# Parish gate o1201 (Burg) and the Firelink lift platforms o1460 (gameplay.firelink_lift: PA, PB).
MOVING_PARTS = {"o1201": (GATE_PART, b"o1201_1001"), "o1460": (b"o1460_0000_PA", b"o1460_0000_PB")}
# Triangles per BVH leaf of the packed collision (default 4). The Burg's normal heap is tight with the full roster:
# 6 frees 415 KiB against 4 (1419 KiB index) and wakes the same enemy groups as the build without breakables
# (Azahar cal40 arrival run, 2026-12-10), for about 0.4-0.6 ms more collision time there.
BVH_LEAF_SIZE = {"m10_01_00_00": 6}


def part_leaf_extent(collision_bytes: bytes, bvh_bytes: bytes) -> dict:
    """{part index: (lowest, highest) world y} over the BVH leaves that hold a triangle of the part."""
    coll = F.read_collision(collision_bytes)
    bvh = F.read_container(bvh_bytes, F.BVH_MAGIC, F.BVH_VERSION)
    header, = bvh.section("BVHH", F.BVH_HEADER)
    origin_y, step_y = header[1], header[4]
    owner = [tr[3] for tr in coll.section("CTRI", F.COLL_TRIANGLE)]
    indices = [v for (v,) in bvh.section("BVHT", struct.Struct("<I"))]
    extent: dict = {}
    for node in bvh.section("BVHN", F.BVH_NODE):
        if not node[6] & F.BVH_LEAF_BIT:
            continue
        first, count = node[6] & 0xFFFFFF, (node[6] >> 24) & 0x7F
        lo, hi = origin_y + node[1] * step_y, origin_y + node[4] * step_y
        for part in {owner[t] for t in indices[first:first + count]}:
            old = extent.get(part)
            extent[part] = (lo, hi) if old is None else (min(old[0], lo), max(old[1], hi))
    return extent


def _plain_extent(collision: bytes, bvh: bytes) -> dict:
    """part_leaf_extent of a plain build of `collision` with the leaf size and split `bvh` was built with: a
    bundle converted before the leaf-aligned split carries the median one, which the node count tells (post-passes
    only widen boxes)."""
    from .bvh import build_bvh
    header = F.read_container(bvh, F.BVH_MAGIC, F.BVH_VERSION).section("BVHH", F.BVH_HEADER)[0]
    nodes, leaf = header[6], header[9]
    plain, stats = build_bvh(collision, leaf)
    if stats["nodes"] != nodes:
        plain = build_bvh(collision, leaf, median=True)[0]
    return part_leaf_extent(collision, plain)


def check_bvh_coverage(old_collision: bytes, old_bvh: bytes, new_collision: bytes, new_bvh: bytes) -> None:
    """A BVH post-pass of the input (the Parish gate sweep widens leaf boxes) must survive the rebuild.

    Per part of the input collision: how far the input BVH's leaves holding the part's triangles reach below and
    above those of a plain build of the input (the post-pass) is compared with how far the new BVH's leaves reach
    beyond a plain build of the new collision; the new reach must be at least the input's. Comparing reaches, not
    absolute extents, keeps ordinary partition differences (which neighbours share a leaf: appended triangles, the
    split) from counting as losses or hiding them. Raises PackError naming the part."""
    old, new = F.read_collision(old_collision), F.read_collision(new_collision)
    old_tris, new_tris = old.section("CTRI", F.COLL_TRIANGLE), new.section("CTRI", F.COLL_TRIANGLE)
    names = [p[0].rstrip(b"\0").decode("ascii", "replace") for p in old.section("CPRT", F.COLL_PART)]
    new_names = [p[0].rstrip(b"\0").decode("ascii", "replace") for p in new.section("CPRT", F.COLL_PART)]
    if new_names[:len(names)] != names or [t[3] for t in new_tris[:len(old_tris)]] != [t[3] for t in old_tris]:
        raise PackError("the new collision does not keep the input parts and triangles at their indices")
    given, plain = part_leaf_extent(old_collision, old_bvh), _plain_extent(old_collision, old_bvh)
    rebuilt, plain_new = part_leaf_extent(new_collision, new_bvh), _plain_extent(new_collision, new_bvh)
    # two quantisation steps of either file: the files' bounds (and so their steps) may differ
    step = max(F.read_container(b, F.BVH_MAGIC, F.BVH_VERSION).section("BVHH", F.BVH_HEADER)[0][4]
               for b in (old_bvh, new_bvh))
    eps = max(1e-4, 2.0 * step)
    for part, (lo, hi) in sorted(given.items()):
        plain_lo, plain_hi = plain.get(part, (lo, hi))
        below, above = plain_lo - lo, hi - plain_hi          # the input's post-pass reach
        if below <= eps and above <= eps:
            continue
        got, base = rebuilt.get(part), plain_new.get(part)
        if got is None or base is None or (below > eps and base[0] - got[0] < below - eps) or \
                (above > eps and got[1] - base[1] < above - eps):
            raise PackError(f"collision part {names[part]}: the input BVH reached {below:.3f} below and {above:.3f} "
                            f"above a plain build, the new BVH {got} against its plain build {base}: a BVH post-pass "
                            f"was lost")


def sweep_moving_parts(collision: bytes, bvh: bytes, map_dir: Path) -> tuple:
    """-> (bvh, {part name: (lowest, highest)}): the travel sweep of every moving part (MOVING_PARTS) that the
    collision holds and whose object DSA the map dir has: the gates o1201_1000 and o1201_1001 (parish_gate.gate_stroke)
    and the lift platforms o1460_0000_PA/PB (firelink_lift.stroke). A model without its parts (the posed lift
    copy in the Burg) or parts without the model's DSA sweep nothing. The moving parts of a scripted map are the ones
    its events.dsq names (lifts)."""
    from . import bvh_sweep, lifts
    from .gameplay import firelink_lift as FL, parish_gate as PG
    strokes = {"o1201": PG.gate_stroke, "o1460": FL.stroke}
    parts = {p[0].rstrip(b"\0") for p in F.read_collision(collision).section("CPRT", F.COLL_PART)}
    travel = {}
    for model, names in MOVING_PARTS.items():
        dsa = Path(map_dir) / "objs" / model / f"{model}.dsa"
        names = [n for n in names if n in parts]
        if not names or not dsa.is_file():
            continue
        low, high = strokes[model](dsa.read_bytes())
        travel.update({name: (low, high) for name in names})
    events = Path(map_dir) / "events.dsq"
    if events.is_file():
        travel.update({name: reach for name, reach in lifts.travel(events.read_bytes()).items() if name in parts})
    if not travel:
        return bvh, {}
    names = [p[0].rstrip(b"\0") for p in F.read_collision(collision).section("CPRT", F.COLL_PART)]
    leaves = part_leaf_extent(collision, bvh)
    reach = [(leaves[i][0] + travel[name][0], leaves[i][1] + travel[name][1])
             for i, name in enumerate(names) if name in travel and i in leaves]
    if reach:
        margin = 2 * F.read_container(bvh, F.BVH_MAGIC, F.BVH_VERSION).section("BVHH", F.BVH_HEADER)[0][4]  # its rounding
        bvh = bvh_sweep.cover_height(bvh, min(r[0] for r in reach) - margin, max(r[1] for r in reach) + margin)
    return bvh_sweep.sweep_parts(collision, bvh, travel), {k.decode(): v for k, v in travel.items()}


def only_known_sweeps(collision: bytes, bvh: bytes, map_dir: Path, map_name: str) -> bool:
    """Whether the input BVH is a plain build with the travel of the map's moving parts, which this step builds again."""
    from .bvh import build_bvh
    return sweep_moving_parts(collision, build_bvh(collision, BVH_LEAF_SIZE.get(map_name, 4))[0], map_dir)[0] == bvh


def scripted_parts(map_dir: Path) -> frozenset:
    """The objects of the map's event script (events.dsq): drawn, moved and broken by it."""
    path = Path(map_dir) / "events.dsq"
    if not path.is_file():
        return frozenset()
    rows = F.read_container(path.read_bytes(), F.EVENT_MAGIC, F.EVENT_VERSION).section("OBJC", F.EVENT_OBJECT)
    return frozenset(r[1].rstrip(b"\0").decode() for r in rows if r[-2] & F.EVENT_OBJECT_ACTOR)


def rebind(props: bytes, *changed: tuple[bytes, bytes]) -> bytes:
    """breakables.dbk for a scene or a collision that changed without moving what the table names: (before, after) each."""
    for before, after in changed:
        crc = [struct.pack("<I", F.FILE_HEADER.unpack_from(b, 0)[7]) for b in (before, after)]
        if props.count(crc[0]) != 1:
            raise ValueError("breakables.dbk belongs to another scene or collision")
        props = props.replace(*crc)
    return props


def build_records(entries, part_index, debris_index) -> list:
    """BreakableRecord per entry. part_index: collision part per entry (-1: none); debris_index: debris model
    row per model number."""
    return [F.BreakableRecord(
        entity_id=e.entity_id, model=e.model, debris_model=debris_index.get(e.model, F.NO_DEBRIS_MODEL),
        coll_part=NO_COLLISION_PART if part_index[i] < 0 else part_index[i], sound_event=e.sound_event,
        hp=e.hp, defense=e.defense, flags=e.flags, position=tuple(e.position), rotation=tuple(e.rotation_q),
        box_center=tuple(e.box_center), box_half=tuple(e.box_half)) for i, e in enumerate(entries)]


def pack_map(game_dir: Path, map_dir: Path, out_map_dir: Path, map_name: str, tex_conv, work_dir: Path,
             profile=None) -> dict:
    """Write the three outputs of one map into out_map_dir; returns the report dict."""
    from soulstruct.darksouls1r.maps import MSB

    from .gameparam import scan_gameparam
    started = time.time()
    game_dir, map_dir, out_map_dir = Path(game_dir), Path(map_dir), Path(out_map_dir)
    if out_map_dir.resolve() == map_dir.resolve():
        raise PackError("--out-map-dir must differ from --map-dir (the source map is read only)")
    try:
        map_id = B.map_number(map_name)
    except ValueError as error:
        raise PackError(str(error)) from error
    obj_dir = game_dir / "obj"
    scene = (map_dir / "scene.dsm").read_bytes()
    collision = (map_dir / "collision.dsc").read_bytes()
    given, collision = collision, map_seams.plain(collision)
    msb = MSB.from_path(game_dir / map_file(map_name))
    params = scan_gameparam(game_dir)[0]["ObjectParam"].rows
    entries = B.breakable_table(msb, params, map_id, obj_dir=obj_dir, area_events=B.area_fev_events(game_dir, map_id),
                                scripted=scripted_parts(map_dir))
    if not entries:
        return dict(map=map_name, props=0)

    verts, tris = BM.placed_geometry(entries, msb, obj_dir)
    runs, mask_report = BM.find_runs(scene, entries, verts, tris)
    coverage = BM.summarise(entries, runs, mask_report, 0.0)
    coverage.pop("props")

    reasons: dict = {}
    new_collision, bvh, part_index = BC.append_breakable_parts(collision, entries, obj_dir, msb, reasons,
                                                               BVH_LEAF_SIZE.get(map_name, 4))
    bvh, sweeps = sweep_moving_parts(new_collision, bvh, map_dir)
    old_bvh = map_dir / "collision.bvh"
    if old_bvh.is_file() and collision is given and not only_known_sweeps(collision, old_bvh.read_bytes(), map_dir, map_name):
        check_bvh_coverage(collision, old_bvh.read_bytes(), new_collision, bvh)

    debris_report, exported = BD.export_models(entries, game_dir, map_name, work_dir / "debris", tex_conv, profile)
    pack, model_rows = BD.write_pack(exported)
    debris_index = {number: k for k, (number, _d, _t, _p) in enumerate(exported)}
    pieces = [row for _n, _d, _t, ps in exported for row in BD.piece_rows(ps)]

    records = build_records(entries, part_index, debris_index)
    dbk = F.pack_breakables(map_id, F.FILE_HEADER.unpack_from(scene, 0)[7],
                            F.FILE_HEADER.unpack_from(new_collision, 0)[7], records, runs, model_rows, pieces)
    verdict = V.validate_breakables_bytes(dbk, scene, new_collision)
    if verdict["errors"]:
        raise PackError(f"{map_name}: breakables.dbk fails validation: {verdict['errors'][:5]}")

    out_map_dir.mkdir(parents=True, exist_ok=True)
    (out_map_dir / "breakables").mkdir(exist_ok=True)
    (out_map_dir / "collision.dsc").write_bytes(new_collision)
    (out_map_dir / "collision.bvh").write_bytes(bvh)
    (out_map_dir / "breakables.dbk").write_bytes(dbk)
    (out_map_dir / "breakables" / "debris.dpk").write_bytes(pack)

    props_without_lod0 = [e.part_name for i, e in enumerate(entries) if not mask_report[i]["lod0_tris"]]
    models = debris_report["models"]
    return dict(
        map=map_name, props=len(entries), runs=len(runs), lod0_found=coverage["lod0_found"],
        lod1_found=coverage["lod1_found"], props_without_lod0_runs=props_without_lod0,
        limited_props=coverage["limited_props"], adjacent_props=coverage["adjacent_props"],
        runs_per_prop=coverage["runs_per_prop"],
        collision_parts_added=sum(i >= 0 for i in part_index), moving_part_sweeps=sweeps, no_camera_parts=sum(
            not e.flags & B.FLAG_CAM_HIT for i, e in enumerate(entries) if part_index[i] >= 0),
        props_without_collision_part={entries[i].part_name: r for i, r in reasons.items()},
        debris_models=len(exported), models_without_debris={m: v["reason"] for m, v in models.items() if not v["debris"]},
        props_without_debris=sum(r.debris_model == F.NO_DEBRIS_MODEL for r in records),
        pieces=len(pieces), debris_pack_bytes=len(pack),
        files=dict(dbk=len(dbk), collision_dsc=len(new_collision), collision_bvh=len(bvh), debris_dpk=len(pack)),
        scene_sha256=hashlib.sha256(scene).hexdigest(),
        scene_meta_crc32=F.FILE_HEADER.unpack_from(scene, 0)[7],
        collision_meta_crc32=F.FILE_HEADER.unpack_from(new_collision, 0)[7],
        validation=dict(checks=verdict["checks"], stats=verdict["stats"]), seconds=round(time.time() - started, 1))


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--game-dir", type=Path, required=True, help="original game root (map/MapStudio, obj, param)")
    ap.add_argument("--map-dir", type=Path, required=True, help="converted map folder (scene.dsm, collision.dsc); read only")
    ap.add_argument("--out-map-dir", type=Path, required=True, help="receives breakables.dbk, collision.*, breakables/")
    ap.add_argument("--map", help="map name (default: the --map-dir folder name)")
    ap.add_argument("--tex3ds", type=Path, required=True)
    ap.add_argument("--cache", type=Path, required=True, help="texture conversion cache")
    ap.add_argument("--work-dir", type=Path, help="scratch for the per-model debris exports (default: temporary)")
    ap.add_argument("--report", type=Path, help="JSON report")
    args = ap.parse_args(argv)
    from . import textures as T
    name = args.map or args.map_dir.resolve().name
    conv = T.Tex3dsConverter(args.tex3ds, args.cache / "textures", 4)
    with tempfile.TemporaryDirectory() as tmp:
        report = pack_map(args.game_dir, args.map_dir, args.out_map_dir, name, conv, args.work_dir or Path(tmp))
    if args.report:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(json.dumps(report, indent=1) + "\n")
    print(json.dumps({k: v for k, v in report.items() if k not in ("validation", "limited_props")}, indent=1))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

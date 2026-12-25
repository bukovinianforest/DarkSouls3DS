"""Index runs of every breakable prop inside the production scene blobs (scene.dsm stays unchanged).

A breakable prop is baked into the static scene chunks like any other object: its triangles sit in the
batches of the chunk(s) that cover it, mixed with other props of the same material (the vertex-cache
optimiser interleaves them). To hide a broken prop the engine needs the exact index ranges ("runs") of
the prop's triangles in each batch, in both LODs. This module finds them without rebuilding a chunk.

A triangle belongs to prop P when each of its three decoded vertices lies within half a quantisation step
(plus a small slack) of a vertex of P's placed LOD0 FLVER mesh and inside P's own mesh bounds (the oriented
box of the unplaced FLVER in object space, not the intact physics box, which is much smaller) grown by BOX_GROW_M. The scene simplifier (meshoptimizer) only rewrites the index buffer, so the vertices of every
kept LOD0/LOD1 triangle are source vertices.
"""
from __future__ import annotations

import argparse
import json
import time
from pathlib import Path
from typing import NamedTuple

import numpy as np
from scipy.spatial import cKDTree

from . import coords
from . import formats as F
from .gamedir import map_file
from .lod1_guard import batch_geometry

BOX_GROW_M = 0.05
TOLERANCE_SLACK_M = 1e-4
MAX_RUN_INDICES = 65535 // 3 * 3     # a run is whole triangles and fits a 16-bit count


class Run(NamedTuple):
    cell: int
    batch: int            # index into the scene's BTCH section (LOD is the batch's own lod field)
    first_index: int      # in indices, from the start of the batch's index data
    index_count: int
    breakable: int        # index into the entries list


def _rotation_matrix(q) -> np.ndarray:
    x, y, z, w = (float(v) for v in q)
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def placed_geometry(entries, msb, obj_dir) -> tuple[dict[int, np.ndarray], dict[int, int]]:
    """Per entry index: the prop's placed LOD0 FLVER vertices (runtime space, exactly the scene
    converter's arithmetic) and its source triangle count."""
    from soulstruct.containers import Binder
    from .flver_import import load_model
    from .flver_reader import read_flver

    parts = {p.name: p for p in msb.objects}
    models: dict[str, object] = {}
    verts: dict[int, np.ndarray] = {}
    tris: dict[int, int] = {}
    for i, entry in enumerate(entries):
        part = parts[entry.part_name]
        name = part.model.name
        if name not in models:
            binder = Binder.from_path(Path(obj_dir) / f"{name}.objbnd.dcx")
            flver = next(e for e in binder.entries if e.name.lower().endswith(".flver"))
            models[name] = load_model(read_flver(flver.data, from_bytes=True), name)
        linear, translate = coords.msb_matrix(part.translate, part.rotate, tuple(float(s) for s in part.scale))
        placed = [coords.to_runtime_points(m.positions, linear, translate).astype(np.float32).astype(np.float64)
                  for m in models[name].meshes]
        verts[i] = np.concatenate(placed)
        tris[i] = sum(len(m.triangles) for m in models[name].meshes)
    return verts, tris


def placed_vertices(entries, msb, obj_dir) -> dict[int, np.ndarray]:
    return placed_geometry(entries, msb, obj_dir)[0]


class _Prop:
    def __init__(self, entry, vertices: np.ndarray):
        self.vertices = np.asarray(vertices, np.float64)
        self.tree = cKDTree(self.vertices)
        self.rot = _rotation_matrix(entry.rotation_q)
        self.pos = np.array(entry.position, np.float64)
        local = (self.vertices - self.pos) @ self.rot      # object space of the unplaced mesh
        self.lo, self.hi = local.min(axis=0) - BOX_GROW_M, local.max(axis=0) + BOX_GROW_M
        corners = np.array([[x, y, z] for x in (self.lo[0], self.hi[0]) for y in (self.lo[1], self.hi[1])
                            for z in (self.lo[2], self.hi[2])])
        world = corners @ self.rot.T + self.pos
        self.aabb_lo, self.aabb_hi = world.min(0), world.max(0)      # chunk pre-filter

    def in_box(self, points: np.ndarray) -> np.ndarray:
        local = (points - self.pos) @ self.rot
        return np.all((local >= self.lo) & (local <= self.hi), axis=1)


def _split_runs(tris: np.ndarray) -> list[tuple[int, int]]:
    """Sorted triangle numbers -> (first triangle, triangle count) of consecutive stretches, capped."""
    if not len(tris):
        return []
    cut = np.flatnonzero(np.diff(tris) != 1) + 1
    out = []
    cap = MAX_RUN_INDICES // 3
    for seg in np.split(tris, cut):
        for k in range(0, len(seg), cap):
            part = seg[k:k + cap]
            out.append((int(part[0]), len(part)))
    return out


def _resolve_claims(pos: np.ndarray, idx: np.ndarray, claims: dict[int, np.ndarray], props, report) -> np.ndarray:
    """Owner prop per triangle (-1: none) from the per-prop vertex-criterion matches.

    A triangle claimed by one prop belongs to it. Props placed on top of each other (the same or a
    nested model at the same spot) claim the same triangles; the scene holds one copy of the triangle per
    prop that really has it. Copies of one geometric triangle are therefore dealt out to the claimants
    one each, the prop with the most source vertices (the superset model) first; leftover copies go to
    the first claimant. With fewer copies than claimants the first claimants get one each and the rest
    keep nothing of it (known limit, counted in `unresolved_tris`)."""
    owner = np.full(len(idx), -1, np.int64)
    count = np.zeros(len(idx), np.int64)
    for tri_ok in claims.values():
        count += tri_ok
    single = count == 1
    for pi, tri_ok in claims.items():
        owner[tri_ok & single] = pi
    shared = np.flatnonzero(count > 1)
    if not len(shared):
        return owner
    _, vid = np.unique(np.round(pos / 1e-4).astype(np.int64), axis=0, return_inverse=True)
    vhash = vid.reshape(-1)
    tkey = np.sort(vhash[idx[shared]], axis=1)
    _, group = np.unique(tkey, axis=0, return_inverse=True)
    group = group.reshape(-1)
    order = sorted(claims, key=lambda pi: (-len(props[pi].vertices), pi))
    for g in np.unique(group):
        copies = shared[group == g]                      # ascending triangle numbers
        claimants = [pi for pi in order if claims[pi][copies[0]]]
        for pi in claimants:
            report[pi]["shared_tris"] += 1
        for k, tri in enumerate(copies):
            owner[tri] = claimants[k if k < len(claimants) else 0]
        if len(copies) < len(claimants):
            for pi in claimants[len(copies):]:
                report[pi]["unresolved_tris"] += 1
    return owner


def find_runs(scene_bytes: bytes, entries, flver_vertices: dict[int, np.ndarray],
              source_tris: dict[int, int] | None = None, contexts=None) -> tuple[list[Run], dict]:
    """Runs of every entry in the scene's batches, plus a per-entry report (key: entry index).

    Masked: chunks native to the map (context bitset 0). Copies of a prop in adjacent-visual chunks are
    only counted (`adjacent_copies`, triangles of LOD0). contexts: per-chunk context bitsets, read from the
    scene's CCTX section when omitted (all zero if it has none)."""
    scene = F.read_container(scene_bytes, F.SCENE_MAGIC, F.SCENE_VERSION)
    cells = scene.section("CELL", F.CELL)
    chunks = scene.section("CHNK", F.CHUNK)
    batches = scene.section("BTCH", F.BATCH)
    if contexts is None:
        contexts = (np.frombuffer(scene.section("CCTX")[0], dtype="<u4") if "CCTX" in scene.sections
                    else np.zeros(len(chunks), np.uint32))
    props = [_Prop(e, flver_vertices[i]) for i, e in enumerate(entries)]
    report = {i: dict(part=e.part_name, model=e.model, lod0_tris=0, lod1_tris=0,
                      source_tris=int((source_tris or {}).get(i, 0)), adjacent_copies=0,
                      vertex_lod0_tris=0, vertex_lod1_tris=0, shared_tris=0, unresolved_tris=0)
              for i, e in enumerate(entries)}
    members: dict[tuple[int, int], list[np.ndarray]] = {}    # (prop, batch) -> triangle numbers
    cell_of_batch: dict[int, int] = {}
    seen_batches: set[int] = set()

    if props:
        p_lo = np.array([p.aabb_lo for p in props])
        p_hi = np.array([p.aabb_hi for p in props])
    for ci, ch in enumerate(chunks):
        if not props:
            break
        c_lo, c_hi = np.array(ch[0:3]), np.array(ch[3:6])
        near = np.flatnonzero(np.all((p_lo <= c_hi) & (p_hi >= c_lo), axis=1))
        if not len(near):
            continue
        native = int(contexts[ci]) == 0
        scale, offset = np.array(ch[6:9]), np.array(ch[9:12])
        tol = 0.5 * float(scale.max()) + TOLERANCE_SLACK_M
        cell = cells[ch[16]]
        for lod, (first, count) in enumerate(((ch[17], ch[18]), (ch[23], ch[24]))):
            for bi in range(first, first + count):
                if bi in seen_batches:
                    continue
                seen_batches.add(bi)
                pos, idx = batch_geometry(scene_bytes, cell[3 + lod], batches[bi], scale, offset)
                if not len(idx):
                    continue
                claims: dict[int, np.ndarray] = {}
                for pi in near:
                    prop = props[int(pi)]
                    near_v = np.flatnonzero(np.all((pos >= prop.aabb_lo - tol) & (pos <= prop.aabb_hi + tol), axis=1))
                    if not len(near_v):
                        continue
                    dist, _ = prop.tree.query(pos[near_v], k=1, p=np.inf, distance_upper_bound=tol)
                    matched = np.zeros(len(pos), bool)
                    matched[near_v] = np.isfinite(dist)
                    inbox = np.zeros(len(pos), bool)
                    inbox[near_v] = prop.in_box(pos[near_v])
                    tri_ok = (matched & inbox)[idx].all(axis=1)
                    if native:
                        report[int(pi)][f"vertex_lod{lod}_tris"] += int(matched[idx].all(axis=1).sum())
                    if tri_ok.any():
                        claims[int(pi)] = tri_ok
                if not claims:
                    continue
                if not native:
                    if lod == 0:
                        for pi, tri_ok in claims.items():
                            report[pi]["adjacent_copies"] += int(tri_ok.sum())
                    continue
                owner = _resolve_claims(pos, idx, claims, props, report)
                for pi in np.unique(owner[owner >= 0]):
                    report[int(pi)][f"lod{lod}_tris"] += int((owner == pi).sum())
                for pi in np.unique(owner[owner >= 0]):
                    members.setdefault((int(pi), bi), []).append(np.flatnonzero(owner == pi))
                    cell_of_batch[bi] = ch[16]
    runs = []
    for (pi, bi), lists in members.items():
        tris = np.unique(np.concatenate(lists))
        for first_tri, n in _split_runs(tris):
            runs.append(Run(cell_of_batch[bi], bi, first_tri * 3, n * 3, pi))
    runs.sort(key=lambda r: (r.breakable, r.cell, r.batch, r.first_index))
    for i, rep in report.items():
        mine = [r for r in runs if r.breakable == i]
        rep["runs"] = len(mine)
        rep["batches"] = len({r.batch for r in mine})
    return runs, report


# --- production scenes ----------------------------------------------------------------------------------

def analyse_map(game_root, maps_dir, map_name: str, object_params: dict):
    """(entries, runs, report) of one map: MSB + intact physics from the game, the scene blob from maps_dir."""
    from soulstruct.darksouls1r.maps import MSB

    from . import breakables as B

    game_root = Path(game_root)
    msb = MSB.from_path(game_root / map_file(map_name))
    map_id = B.map_number(map_name)
    entries = B.breakable_table(msb, object_params, map_id, obj_dir=game_root / "obj",
                                area_events=B.area_fev_events(game_root, map_id))
    verts, tris = placed_geometry(entries, msb, game_root / "obj")
    runs, report = find_runs((Path(maps_dir) / map_name / "scene.dsm").read_bytes(), entries, verts, tris)
    return entries, runs, report


def summarise(entries, runs, report, seconds: float) -> dict:
    """Coverage summary of one map. `limited_props` lists the props whose mask is known to be incomplete or
    empty (triangles shared with a coincident prop that the scene stores once, or no LOD1 triangles)."""
    per = np.array([r["runs"] for r in report.values()]) if report else np.zeros(1, int)
    limited = [dict(part=r["part"], model=r["model"], unresolved_tris=r["unresolved_tris"],
                    lod0_tris=r["lod0_tris"], lod1_tris=r["lod1_tris"])
               for r in report.values() if r["unresolved_tris"] or not r["lod0_tris"] or not r["lod1_tris"]]
    return dict(entries=len(entries), runs=len(runs), seconds=round(seconds, 1),
                lod0_found=sum(r["lod0_tris"] > 0 for r in report.values()),
                lod1_found=sum(r["lod1_tris"] > 0 for r in report.values()),
                adjacent_props=sum(r["adjacent_copies"] > 0 for r in report.values()),
                runs_per_prop=dict(median=float(np.median(per)), max=int(per.max())),
                limited_props=limited, props=report)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="Breakable mask coverage of production scene blobs")
    ap.add_argument("--game", required=True, help="original game root (map/MapStudio, obj, param)")
    ap.add_argument("--maps", required=True, help="folder holding <map>/scene.dsm")
    ap.add_argument("--out", required=True, help="coverage summary JSON")
    ap.add_argument("--map", action="append", help="map names (default: the three breakable maps)")
    args = ap.parse_args(argv)
    from . import breakables as B
    from .gameparam import scan_gameparam

    tables, _ = scan_gameparam(Path(args.game))
    result = {}
    for name in args.map or sorted(B.MAP_IDS):
        started = time.time()
        entries, runs, report = analyse_map(args.game, args.maps, name, tables["ObjectParam"].rows)
        result[name] = summarise(entries, runs, report, time.time() - started)
        print(f"{name}: {len(entries)} props, {len(runs)} runs, {len(result[name]['limited_props'])} limited")
    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(result, indent=1, sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

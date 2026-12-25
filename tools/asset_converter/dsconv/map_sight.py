"""Which collision triangles nobody can see through: maps/<map>/sight.dss.

The runtime does not draw a waiting enemy that stands behind walls. It asks the collision, and the collision also
closes barred windows, fences and gaps one can look through. This step compares it with the picture: a triangle blocks the view
when every sample ray through it meets an opaque surface of the map within REACH on either side.

Doors, breakable props, borrowed borders and the GroupSwitch planes never block it.
Run it last: the file names the collision.dsc it belongs to, and the runtime ignores one of another collision.

    python -m dsconv.map_sight --maps-dir <bundle>/maps [--map m10_00_00_00 ...]
"""
from __future__ import annotations

import argparse
import struct
from pathlib import Path

import numpy as np

from . import formats as F
from .map_seams import store

MAGIC, VERSION = b"DSST", 1
HEADER = struct.Struct("<4sIII")  # magic, version, FileHeader.meta_crc32 of collision.dsc, triangles; then a bit each
REACH = 0.5  # metres between a wall of the collision and its picture
SAMPLES_PER_M2, MIN_SAMPLES, MAX_SAMPLES = 25.0, 8, 512
EDGE = 0.04  # samples keep off the triangle's edges by this share
CELL, LONGEST, TILE = 1.0, 3.0, 24.0  # metres: the search grid, the longest edge put into it, one batch of work


def picture(scene: bytes) -> np.ndarray:
    """Opaque LOD0 triangles of a scene.dsm, (n, 3, 3)."""
    c = F.read_container(scene, F.SCENE_MAGIC, F.SCENE_VERSION)
    cells, chunks = c.section("CELL", F.CELL), c.section("CHNK", F.CHUNK)
    batches, materials = c.section("BTCH", F.BATCH), c.section("MATL", F.MATERIAL)
    out = []
    for ch in chunks:
        cell = cells[ch[16]]
        blob = memoryview(scene)[cell[3]:cell[3] + cell[5]]
        for mat, vf, lod, voff, vcount, ioff, icount, *_ in batches[ch[17]:ch[17] + ch[18]]:
            if lod or materials[mat][4] != F.BLEND_OPAQUE:
                continue
            index = np.frombuffer(blob, "<u2", icount, ioff).astype(int)
            half = F.VERTEX_STRIDE[vf] // 2
            q = np.frombuffer(blob, "<i2", vcount * half, voff).reshape(vcount, half)[:, :3]
            out.append((q * np.array(ch[6:9]) + np.array(ch[9:12]))[index].reshape(-1, 3, 3))
    return np.concatenate(out) if out else np.zeros((0, 3, 3))


def split(t: np.ndarray, longest: float) -> np.ndarray:
    """Halves the longest edge until none is longer than `longest`."""
    done = []
    while len(t):
        edge = np.linalg.norm(t[:, [1, 2, 0]] - t, axis=2)
        k = edge.argmax(1)
        big = edge.max(1) > longest
        done.append(t[~big])
        t, k = t[big], k[big]
        row = np.arange(len(t))
        a, b, c = t[row, k], t[row, (k + 1) % 3], t[row, (k + 2) % 3]
        m = (a + b) / 2
        t = np.concatenate([np.stack([a, m, c], 1), np.stack([m, b, c], 1)])
    return np.concatenate(done) if done else t


def samples(t: np.ndarray) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """(triangle of each sample, point, unit normal): an even sequence over every triangle, denser on none."""
    cross = np.cross(t[:, 1] - t[:, 0], t[:, 2] - t[:, 0])
    area = np.linalg.norm(cross, axis=1) / 2
    count = np.clip(np.ceil(area * SAMPLES_PER_M2), MIN_SAMPLES, MAX_SAMPLES).astype(int)
    owner = np.repeat(np.arange(len(t)), count)
    k = np.arange(len(owner)) - np.repeat(np.cumsum(count) - count, count)
    u, v = (.5 + k * .7548776662466927) % 1, (.5 + k * .5698402909980532) % 1
    flip = u + v > 1
    u, v = np.where(flip, 1 - u, u), np.where(flip, 1 - v, v)
    w = np.stack([1 - u - v, u, v], 1) * (1 - 3 * EDGE) + EDGE
    return owner, np.einsum("nk,nkd->nd", w, t[owner]), (cross / np.maximum(2 * area, 1e-12)[:, None])[owner]


def met(origin: np.ndarray, way: np.ndarray, t: np.ndarray) -> np.ndarray:
    """For each segment origin + way * [0, 1]: does it meet one of the triangles?"""
    a, e1, e2 = t[:, 0], t[:, 1] - t[:, 0], t[:, 2] - t[:, 0]
    p = np.cross(way[:, None], e2[None])
    det = (p * e1[None]).sum(2)
    det = np.where(np.abs(det) < 1e-9, np.inf, det)
    s = origin[:, None] - a[None]
    u = (s * p).sum(2) / det
    q = np.cross(s, e1[None])
    v = (way[:, None] * q).sum(2) / det
    d = (e2[None] * q).sum(2) / det
    return ((u >= -1e-4) & (v >= -1e-4) & (u + v <= 1.0001) & (d >= 0) & (d <= 1) & np.isfinite(det)).any(1)


def blocked(points: np.ndarray, normals: np.ndarray, visual: np.ndarray) -> np.ndarray:
    """For each sample: is there an opaque surface within REACH along the normal?"""
    base = np.floor(points.min(0) / CELL).astype(int) - 1
    size = np.floor(points.max(0) / CELL).astype(int) - base + 2

    def key(c):
        return (c[:, 0] * size[1] + c[:, 1]) * size[2] + c[:, 2]
    home = key(np.floor(points / CELL).astype(int) - base)
    order = np.argsort(home, kind="stable")
    keys, first, count = np.unique(home[order], return_index=True, return_counts=True)
    lo = np.clip(np.floor((visual.min(1) - REACH) / CELL).astype(int) - base, 0, size - 1)
    hi = np.clip(np.floor((visual.max(1) + REACH) / CELL).astype(int) - base, 0, size - 1)
    span = hi - lo + 1
    n = span.prod(1)
    tri = np.repeat(np.arange(len(visual)), n)
    k = np.arange(len(tri)) - np.repeat(np.cumsum(n) - n, n)
    sp = span[tri]
    cell = lo[tri] + np.stack([k // (sp[:, 1] * sp[:, 2]), k // sp[:, 2] % sp[:, 1], k % sp[:, 2]], 1)
    where = key(cell)
    slot = np.searchsorted(keys, where)
    use = (slot < len(keys)) & (keys[np.minimum(slot, len(keys) - 1)] == where)
    normal = np.cross(visual[:, 1] - visual[:, 0], visual[:, 2] - visual[:, 0])
    normal /= np.maximum(np.linalg.norm(normal, axis=1), 1e-12)[:, None]
    middle = (cell + base + .5) * CELL
    use &= np.abs(((middle - visual[tri, 0]) * normal[tri]).sum(1)) <= CELL * .87 + REACH  # the plane passes near the cell
    tri, slot = tri[use], slot[use]
    by = np.argsort(slot, kind="stable")
    tri, slot = tri[by], slot[by]
    starts = np.searchsorted(slot, np.arange(len(keys) + 1))
    out = np.zeros(len(points), bool)
    for i in range(len(keys)):
        near = tri[starts[i]:starts[i + 1]]
        if not len(near):
            continue
        mine = order[first[i]:first[i] + count[i]]
        for part in np.array_split(mine, max(1, len(mine) * len(near) // 200000)):
            out[part] = met(points[part] - normals[part] * REACH, normals[part] * (2 * REACH), visual[near])
    return out


def sight(scene: bytes, collision: bytes) -> np.ndarray:
    """One flag per collision triangle: nobody sees through it."""
    c = F.read_collision(collision)
    raw, _ = c.section("CVTX")
    rows = np.array(c.section("CTRI", F.COLL_TRIANGLE))
    flags = np.array([p[-1] for p in c.section("CPRT", F.COLL_PART)])
    moves = F.COLL_PART_OBJECT | F.COLL_PART_DOOR | F.COLL_PART_BREAKABLE | F.COLL_PART_ZONE_ONLY | F.COLL_PART_NEIGHBOUR
    still = np.flatnonzero(flags[rows[:, 3]] & moves == 0)
    out = np.zeros(len(rows), bool)
    triangles = np.frombuffer(raw, "<f4").reshape(-1, 3).astype(float)[rows[still, :3]]
    visual = picture(scene)
    low, high = visual.min(1) - REACH, visual.max(1) + REACH
    tile = np.floor(triangles.mean(1)[:, [0, 2]] / TILE).astype(int)
    for at in np.unique(tile, axis=0):  # a tile at a time: the whole of a large map does not fit into memory
        mine = np.flatnonzero((tile == at).all(1))
        own = triangles[mine]
        near = split(visual[((low <= own.max((0, 1))) & (high >= own.min((0, 1)))).all(1)], LONGEST)
        near = near[((near.min(1) - REACH <= own.max((0, 1))) & (near.max(1) + REACH >= own.min((0, 1)))).all(1)]
        if len(near):
            owner, points, normals = samples(own)
            out[still[mine]] = np.bincount(owner, ~blocked(points, normals, near), len(own)) == 0
    return out


def pack(flags: np.ndarray, collision: bytes) -> bytes:
    crc = F.FILE_HEADER.unpack_from(collision, 0)[7]
    return HEADER.pack(MAGIC, VERSION, crc, len(flags)) + np.packbits(flags, bitorder="little").tobytes()


def main(argv=None) -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--maps-dir", required=True, type=Path)
    ap.add_argument("--map", nargs="*")
    args = ap.parse_args(argv)
    for folder in sorted(args.maps_dir.iterdir()):
        if args.map and folder.name not in args.map or not (folder / "collision.dsc").is_file():
            continue
        collision = (folder / "collision.dsc").read_bytes()
        flags = sight((folder / "scene.dsm").read_bytes(), collision)
        store(folder / "sight.dss", pack(flags, collision))
        print(f"{folder.name}: {int(flags.sum())} of {len(flags)} collision triangles block the view", flush=True)


if __name__ == "__main__":
    main()

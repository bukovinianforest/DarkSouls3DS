#!/usr/bin/env python3
"""Offline replica of the runtime visibility for the benchmark tour, with a hardware-fitted cost model.

Reproduces Scene::buildDrawList (draw groups from the collision under the camera, distance, frustum,
LOD selection) for every benchmark waypoint and yaw, then predicts Old 3DS frame cost with the model
fitted to a console CSV (docs/REPORT.md):  gpu_ms = A + B * ktris,  submit_ms = C + D * draws.
Use it to compare parameter sets before spending a hardware run; confirm the winner on the console.

    python tools/validation/simulate_view.py MAP_DIR [--draw 80] [--lod1 24] [--compare out/hw/run2-low/bench_m18_01_00_00.csv]
"""
from __future__ import annotations

import argparse
import csv
import math
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "asset_converter"))
from dsconv import formats as F  # noqa: E402

GPU_A, GPU_B, SUB_C, SUB_D, OTHER_MS = 7.02, 0.140, 0.29, 0.0216, 2.4  # console run7 (sort=chunk)


def forward(yaw, pitch):
    cp = math.cos(pitch)
    return np.array([-math.sin(yaw) * cp, math.sin(pitch), -math.cos(yaw) * cp])


def frustum_planes(eye, yaw, pitch, fovy, aspect, znear, zfar):
    f = forward(yaw, pitch)
    r = np.cross(f, [0, 1, 0]); r /= np.linalg.norm(r)
    u = np.cross(r, f)
    th = math.tan(fovy / 2); tw = th * aspect
    def n(v): return v / np.linalg.norm(v)
    normals = [f, -f, n(np.cross(u, f + r * tw)), n(np.cross(f - r * tw, u)), n(np.cross(f + u * th, r)),
               n(np.cross(r, f - u * th))]
    d = [-f @ eye - znear, f @ eye + zfar] + [-(nn @ eye) for nn in normals[2:]]
    return np.array(normals), np.array(d)


class Collision:
    def __init__(self, data: bytes):
        c = F.read_collision(data)
        self.info = c.section("INFO", F.COLLISION_INFO)[0]
        raw, n = c.section("CVTX")
        self.v = np.frombuffer(raw, "<f4").reshape(n, 3)
        tri = np.frombuffer(c.section("CTRI")[0], dtype=[("v", "<u4", 3), ("part", "<u2"), ("m", "u1"), ("f", "u1")])
        self.tri, self.part = tri["v"], tri["part"]
        self.offsets = np.frombuffer(c.section("GRDO")[0], "<u4")
        self.indices = np.frombuffer(c.section("GRDI")[0], "<u4")
        self.parts = c.section("CPRT", F.COLL_PART)

    def part_below(self, p, max_t=80.0):
        ox, oz, cell, nx, nz = self.info[6], self.info[7], self.info[8], self.info[9], self.info[10]
        gx, gz = int((p[0] - ox) // cell), int((p[2] - oz) // cell)
        if not (0 <= gx < nx and 0 <= gz < nz):
            return -1
        c = gz * nx + gx
        ids = self.indices[self.offsets[c]:self.offsets[c + 1]]
        if len(ids) == 0:
            return -1
        a, b, cc = (self.v[self.tri[ids, k]] for k in range(3))
        d = np.array([0.0, -1.0, 0.0])
        e1, e2 = b - a, cc - a
        pv = np.cross(d, e2)
        det = (e1 * pv).sum(1)
        ok = np.abs(det) > 1e-9
        inv = np.where(ok, 1.0 / np.where(ok, det, 1), 0)
        s = p - a
        uu = (s * pv).sum(1) * inv
        q = np.cross(s, e1)
        vv = (q @ d) * inv
        t = (e2 * q).sum(1) * inv
        hit = ok & (uu >= 0) & (uu <= 1) & (vv >= 0) & (uu + vv <= 1) & (t >= 0) & (t <= max_t)
        if not hit.any():
            return -1
        return int(self.part[ids[np.argmin(np.where(hit, t, np.inf))]])


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("map_dir", type=Path)
    ap.add_argument("--draw", type=float, default=80.0)
    ap.add_argument("--lod1", type=float, default=-1.0)
    ap.add_argument("--fov", type=float, default=55.0)
    ap.add_argument("--steps", type=int, default=24, help="yaw samples per waypoint")
    ap.add_argument("--compare", type=Path, help="bench CSV from a console run with the same data")
    args = ap.parse_args()

    c = F.read_container((args.map_dir / "scene.dsm").read_bytes(), F.SCENE_MAGIC, F.SCENE_VERSION)
    info = c.section("INFO", F.MAP_INFO)[0]
    cells = c.section("CELL", F.CELL)
    chunks = c.section("CHNK", F.CHUNK)
    batches = c.section("BTCH", F.BATCH)
    materials = c.section("MATL", F.MATERIAL)
    ents = c.section("ENTS", F.ENTITY)
    coll = Collision((args.map_dir / "collision.dsc").read_bytes())
    lod1 = info[21] if args.lod1 < 0 else args.lod1
    lod0_radius = lod1 + 16.0

    ch_min = np.array([ch[0:3] for ch in chunks]); ch_max = np.array([ch[3:6] for ch in chunks])
    ch_groups = np.array([ch[12:16] for ch in chunks], dtype=np.uint64)
    ch_cat = np.array([ch[20] for ch in chunks]); ch_cell = np.array([ch[16] for ch in chunks])
    nb0 = np.array([ch[18] for ch in chunks]); nb1 = np.array([ch[24] for ch in chunks])
    tri0 = np.array([ch[22] for ch in chunks]); tri1 = np.array([ch[25] for ch in chunks])
    cell_min = np.array([cl[11:14] for cl in cells]); cell_max = np.array([cl[14:17] for cl in cells])
    always = np.array([bool(cl[2] & F.CELL_ALWAYS_LOADED) for cl in cells])

    points = [("start", np.array(info[9:12]), info[12], 0.0)]
    for e in ents:
        yaw = e[5]
        pos = np.array(e[2:5]) + forward(yaw, 0) * 4.0 + [0, 1.6, 0]
        points.append((e[0].split(b"\0")[0].decode(), pos, yaw + math.pi, -0.15))

    results = []
    last_part = -1
    for name, eye, yaw0, pitch in points:
        p = coll.part_below(eye + [0, 0.5, 0])
        if p >= 0:
            last_part = p
        groups = np.array(coll.parts[last_part][1:5], dtype=np.uint64) if last_part >= 0 else None
        # steady-state residency: blobs within their radius (XZ distance to cell bounds)
        gap = np.maximum(np.maximum(cell_min[:, [0, 2]] - eye[[0, 2]], eye[[0, 2]] - cell_max[:, [0, 2]]), 0)
        dxz = np.sqrt((gap ** 2).sum(1))
        has0 = always | (dxz <= lod0_radius)
        has1 = always | (dxz <= args.draw)
        tris_l, draws_l = [], []
        for k in range(args.steps):
            yaw = yaw0 + 2 * math.pi * k / args.steps
            nrm, d = frustum_planes(eye, yaw, pitch, math.radians(args.fov), 400 / 240, 0.15, args.draw)
            bg = ch_cat == F.CAT_BACKGROUND
            ok = has0[ch_cell] | has1[ch_cell]
            if groups is not None:
                ok &= bg | (ch_cat == F.CAT_MARKER) | ((ch_groups & groups).sum(1) > 0)
            dist2 = (np.maximum(np.maximum(ch_min - eye, eye - ch_max), 0) ** 2).sum(1)
            ok &= bg | (dist2 <= args.draw ** 2)
            px = np.where(nrm[None, :, :] >= 0, ch_max[:, None, :], ch_min[:, None, :])
            inside = ((px * nrm[None]).sum(2) + d[None] >= 0).all(1)
            ok &= bg | inside
            use0 = has0[ch_cell] & ((dist2 <= lod1 ** 2) | ~has1[ch_cell])
            nb = np.where(use0, nb0, np.where(has1[ch_cell], nb1, nb0))
            tr = np.where(use0, tri0, np.where(has1[ch_cell], tri1, tri0))
            tris_l.append(int(tr[ok].sum()))
            draws_l.append(int(nb[ok].sum()))
        t, dr = np.array(tris_l), np.array(draws_l)
        gpu = GPU_A + GPU_B * t / 1000
        sub = SUB_C + SUB_D * dr
        work = gpu + sub + OTHER_MS
        results.append((name, t.mean(), t.max(), dr.mean(), dr.max(), work.mean(), work.max(), (work > 33.3).mean()))

    hw = {}
    if args.compare and args.compare.exists():
        for r in csv.DictReader(open(args.compare)):
            hw[r["name"]] = r
    print(f"draw {args.draw} m, lod1 {lod1} m, lod0 radius {lod0_radius} m")
    print(f"{'point':14s} {'tris':>7s} {'max':>7s} {'draws':>6s} {'max':>5s} {'pred ms':>7s} {'max':>6s} {'>33':>5s}"
          + ("  | hw tris  hw draws hw fps" if hw else ""))
    for r in results:
        line = f"{r[0]:14s} {r[1]:7.0f} {r[2]:7d} {r[3]:6.0f} {r[4]:5d} {r[5]:7.1f} {r[6]:6.1f} {r[7]:5.0%}"
        if r[0] in hw:
            h = hw[r[0]]
            line += f"  | {float(h['mean_tris']):7.0f} {float(h['mean_draws']):8.1f} {float(h['mean_fps']):6.2f}"
        print(line)
    a = np.array([r[1:] for r in results], dtype=float)
    print(f"{'ALL':14s} {a[:,0].mean():7.0f} {a[:,1].max():7.0f} {a[:,2].mean():6.0f} {a[:,3].max():5.0f} "
          f"{a[:,4].mean():7.1f} {a[:,5].max():6.1f} {a[:,6].mean():5.0%}")


if __name__ == "__main__":
    main()

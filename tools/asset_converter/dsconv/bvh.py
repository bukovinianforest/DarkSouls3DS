"""Collision BVH sidecar (collision.bvh): built offline from collision.dsc, read by the runtime's
CollisionQuery as its broad phase. collision.dsc itself is not changed.

Build: binary tree, sorted by centroid along the longest axis of the centroid bounds (stable sort:
deterministic) and split leaf-aligned: the left child takes ceil(leaves / 2) full leaves, so the tree has
ceil(n / leaf_size) leaves, all full but the last, and 2 * leaves - 1 nodes (a median split left leaves
half full past a power of two: 761 KiB more heap on the Burg). Depth-first layout (left child follows
its parent). Node bounds are quantised to uint16 over the map bounds (1 cm margin), rounded
outwards plus one step, using the float32 origin and step the runtime reads: the runtime's float32
dequantisation always contains the triangles. tests/engine/collision_test_util.h mirrors this builder.
"""
from __future__ import annotations

import struct
from pathlib import Path

import numpy as np

from . import formats as F


def _collision_arrays(dsc: bytes):
    c = F.read_collision(dsc)
    o, s, n = c.sections["CVTX"]
    verts = np.frombuffer(dsc[o:o + s], "<f4").reshape(-1, 3).astype(np.float64)
    o, s, n = c.sections["CTRI"]
    tris = np.frombuffer(dsc[o:o + s], dtype=[("v", "<u4", 3), ("part", "<u2"), ("mat", "u1"), ("flags", "u1")])["v"]
    meta_crc = struct.unpack_from("<I", dsc, 24)[0]  # FileHeader.meta_crc32
    return verts, tris.astype(np.int64), meta_crc


def build_bvh(dsc: bytes, leaf_size: int = 4, median: bool = False) -> tuple[bytes, dict]:
    """median: the split before 2026-12-10 (half the triangles each side), to rebuild a BVH that an
    earlier bundle carries exactly (breakable_pack's coverage guard)."""
    verts, tris, meta_crc = _collision_arrays(dsc)
    n = len(tris)
    if n == 0:
        raise ValueError("collision has no triangles")
    tv = verts[tris]                      # (n, 3, 3)
    tmn, tmx = tv.min(1), tv.max(1)       # per-triangle bounds
    cen = (tmn + tmx) * 0.5
    origin = (tmn.min(0) - 0.01).astype(np.float32).astype(np.float64)
    extent = np.maximum(tmx.max(0) - origin + 0.01, 1e-3)
    step = (extent / 65535.0).astype(np.float32).astype(np.float64)
    order = np.arange(n)
    nodes: list[list] = []                # [mn(3), mx(3), data]

    def build(lo: int, hi: int) -> int:
        idx = order[lo:hi]
        mn, mx = tmn[idx].min(0), tmx[idx].max(0)
        node = len(nodes)
        nodes.append([mn, mx, 0])
        count = hi - lo
        if count <= leaf_size:
            nodes[node][2] = F.BVH_LEAF_BIT | (count << 24) | lo
            return node
        c = cen[idx]
        axis = int(np.argmax(c.max(0) - c.min(0)))
        order[lo:hi] = idx[np.argsort(c[:, axis], kind="stable")]
        mid = (lo + hi) // 2 if median else lo + (-(-count // leaf_size) + 1) // 2 * leaf_size  # leaf-aligned
        build(lo, mid)
        nodes[node][2] = build(mid, hi)
        return node

    build(0, n)
    if n >= (1 << 24):
        raise ValueError("too many triangles for the BVH leaf encoding")
    rec = bytearray()
    for mn, mx, data in nodes:
        qmn = np.clip(np.floor((mn - origin) / step) - 1, 0, 65535).astype(int)
        qmx = np.clip(np.ceil((mx - origin) / step) + 1, 0, 65535).astype(int)
        rec += F.BVH_NODE.pack(*qmn, *qmx, int(data))
    w = F.ContainerWriter(F.BVH_MAGIC, F.BVH_VERSION)
    w.add_section("BVHH", F.BVH_HEADER.pack(*origin.astype(np.float32), *step.astype(np.float32), len(nodes), n,
                                             meta_crc, leaf_size, 0, 0), 1)
    w.add_section("BVHN", bytes(rec), len(nodes))
    w.add_section("BVHT", order.astype("<u4").tobytes(), n)
    blob = w.build()
    # depth of the tree for the report
    depth, stack = 0, [(0, 1)]
    while stack:
        i, d = stack.pop()
        depth = max(depth, d)
        if not nodes[i][2] & F.BVH_LEAF_BIT:
            stack += [(i + 1, d + 1), (nodes[i][2], d + 1)]
    return blob, {"nodes": len(nodes), "triangles": n, "leaf_size": leaf_size, "depth": depth, "bytes": len(blob)}


def write_bvh(dsc_path: Path, leaf_size: int = 4) -> dict:
    blob, stats = build_bvh(dsc_path.read_bytes(), leaf_size)
    (dsc_path.parent / "collision.bvh").write_bytes(blob)
    return stats

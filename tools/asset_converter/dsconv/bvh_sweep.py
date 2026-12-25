"""Vertical travel of moving collision parts in collision.bvh.

The runtime moves a vertical part (CollisionWorld::bindVerticalPart / setVerticalOffset) by an offset in y and
keeps the BVH as built; CollisionWorld::coversVerticalTravel refuses to bind a part whose leaves do not contain
every vertex at the lowest and highest offset. This post-pass widens those leaves (and their ancestors) once,
offline. The Parish gate o1201 (parish_gate), the Firelink lift platforms o1460 (firelink_lift) and the moving floors
of a scripted map (lifts) use it.
"""
from __future__ import annotations

import math
import struct

import numpy as np

from . import formats as F
from .collision_roles import update_crc


def sweep_parts(collision: bytes, bvh: bytes, parts: dict[bytes, tuple[float, float]]) -> bytes:
    """`bvh` (built for `collision`) with every leaf that holds a triangle of a part in `parts` (part name ->
    (lowest, highest) y offset from the stored triangles) grown by that travel, in whole quantisation steps
    plus one each way, and every ancestor grown to contain its children. A leaf holding triangles of several
    parts takes the largest reach on each side. The stored position must stay covered (lowest <= 0 <= highest).
    Raises ValueError for an unknown part, a part without triangles, a BVH of another collision, or a box that
    leaves the uint16 range."""
    coll = F.read_collision(collision)
    tree = F.read_container(bvh, F.BVH_MAGIC, F.BVH_VERSION)
    header, = tree.section("BVHH", F.BVH_HEADER)
    if header[8] != struct.unpack_from("<I", collision, 24)[0]:
        raise ValueError("BVH does not belong to input collision")
    names = [p[0].rstrip(b"\0") for p in coll.section("CPRT", F.COLL_PART)]
    owner = np.array([tri[3] for tri in coll.section("CTRI", F.COLL_TRIANGLE)], np.uint16)   # (v0, v1, v2, part, ...)
    reach = {}                                   # part index -> (steps down, steps up)
    for name, (low, high) in parts.items():
        if names.count(name) != 1:
            raise ValueError(f"no collision part {name!r} (or more than one)")
        if not low <= 0.0 <= high:
            raise ValueError(f"{name!r}: travel {low}..{high} leaves the stored position uncovered")
        index = names.index(name)
        if not (owner == index).any():
            raise ValueError(f"{name!r} has no collision triangles")
        reach[index] = (math.ceil(-low / header[4]) + 1, math.ceil(high / header[4]) + 1)
    indices = np.frombuffer(tree.section("BVHT")[0], "<u4")
    nodes = [list(node) for node in tree.section("BVHN", F.BVH_NODE)]
    out = bytearray(bvh)
    for i in range(len(nodes) - 1, -1, -1):      # children follow their parent: they are final first
        row = nodes[i]
        link = row[6]
        if link & F.BVH_LEAF_BIT:
            first, count = link & 0xFFFFFF, (link >> 24) & 0x7F
            hits = [reach[p] for p in set(owner[indices[first:first + count]].tolist()) if p in reach]
            if not hits:
                continue
            row[1] -= max(down for down, _up in hits)
            row[4] += max(up for _down, up in hits)
            if row[1] < 0 or row[4] > 65535:
                raise ValueError("moving part travel leaves the BVH's uint16 quantisation range")
        else:
            lower = min(nodes[i + 1][1], nodes[link][1])
            upper = max(nodes[i + 1][4], nodes[link][4])
            if row[1] <= lower and row[4] >= upper:
                continue
            row[1] = min(lower, row[1])
            row[4] = max(upper, row[4])
        F.BVH_NODE.pack_into(out, tree.sections["BVHN"][0] + i * F.BVH_NODE.size, *row)
    update_crc(out)
    return bytes(out)


def cover_height(bvh: bytes, low: float, high: float) -> bytes:
    """`bvh` with a vertical quantisation range that holds low..high; the same bytes when it already does.

    The range of a build is that of the stored triangles, and a lift can leave it: its cage rises above the highest
    wall of the map. Every node's bounds are rounded outwards into the new steps, plus one, as the builder does."""
    header = list(F.read_container(bvh, F.BVH_MAGIC, F.BVH_VERSION).section("BVHH", F.BVH_HEADER)[0])
    origin, step = header[1], header[4]
    if origin <= low and high <= origin + 65535 * step:
        return bvh
    tree = F.read_container(bvh, F.BVH_MAGIC, F.BVH_VERSION)
    bottom = float(np.float32(min(origin, low) - 0.01))
    spacing = float(np.float32((max(origin + 65535 * step, high) + 0.01 - bottom) / 65532.0))
    out = bytearray(bvh)
    header[1], header[4] = bottom, spacing
    F.BVH_HEADER.pack_into(out, tree.sections["BVHH"][0], *header)
    for i, node in enumerate(tree.section("BVHN", F.BVH_NODE)):
        row = list(node)
        row[1] = max(0, math.floor((origin + row[1] * step - bottom) / spacing) - 1)
        row[4] = min(65535, math.ceil((origin + row[4] * step - bottom) / spacing) + 1)
        F.BVH_NODE.pack_into(out, tree.sections["BVHN"][0] + i * F.BVH_NODE.size, *row)
    update_crc(out)
    return bytes(out)

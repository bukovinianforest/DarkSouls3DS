"""Give chunks whose far LOD (LOD1) loses visible surface their LOD0 batches as LOD1.

The renderer draws LOD1 at any distance when a cell's LOD0 blob is not resident (scene.cpp: "otherwise
the far LOD"), and on the Old 3DS that is the common case near the player. The "low" profile builds
LOD1 with an unlocked-border sloppy reducer, which can drop whole wall and cliff sections; drawn close
up they read as missing triangles. This pass measures, per chunk, how much LOD0 surface lies farther
than GAP_M from the LOD1 surface and, past the thresholds, rebuilds the cell's LOD1 blob with the
chunk's LOD0 vertex/index bytes (the converter's own fallback when a chunk has no LOD1). LOD0 blobs,
chunk bounds, materials, texture references, contexts and every other section stay byte-identical.

Required-coverage cells are left alone: their LOD1 bytes are the activation floor of adjacent-map
visuals (Scene::requiredCoverageBytes) and that floor has little headroom.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import struct
import zlib
from pathlib import Path

import numpy as np
from scipy.spatial import cKDTree

from . import formats as F
from .validate import validate_scene_bytes

GUARD_VERSION = 1
GAP_M = 0.2               # LOD0 surface farther than this from LOD1 counts as lost
MIN_GAP_M2 = 0.25         # a chunk is guarded when its lost area reaches this ...
MIN_GAP_RATIO = 0.05      # ... and this share of its LOD0 area (0.01 doubles the bytes for 8% more area)
TARGET_SPACING_M = 0.07   # LOD1 surface sample spacing (distance error stays well below GAP_M)
QUERY_SPACING_M = 0.15    # LOD0 surface sample spacing
MAX_TARGET_SAMPLES = 3_000_000
MAX_QUERY_SAMPLES = 300_000
CELL_REQUIRED_COVERAGE = 2


def batch_geometry(data: bytes, base: int, batch, scale, offset) -> tuple[np.ndarray, np.ndarray]:
    """Decoded world-space vertex positions (n, 3) and triangle indices (m, 3) of one batch record."""
    stride = F.VERTEX_STRIDE[batch[1]]
    q = np.frombuffer(data, dtype="<i2", count=batch[4] * stride // 2, offset=base + batch[3]).reshape(batch[4], stride // 2)
    pos = q[:, :3].astype(np.float64) * scale + offset
    idx = np.frombuffer(data, dtype="<u2", count=batch[6], offset=base + batch[5]).reshape(-1, 3)
    return pos, idx


def chunk_triangles(data: bytes, cell, chunk, batches, lod: int) -> np.ndarray:
    """World-space triangles (m, 3, 3) of one chunk LOD."""
    first, count = (chunk[17], chunk[18]) if lod == 0 else (chunk[23], chunk[24])
    scale, offset = np.array(chunk[6:9]), np.array(chunk[9:12])
    base, out = cell[3 + lod], []
    for bi in range(first, first + count):
        pos, idx = batch_geometry(data, base, batches[bi], scale, offset)
        out.append(pos[idx])
    return np.concatenate(out) if out else np.zeros((0, 3, 3))


def triangle_areas(tris: np.ndarray) -> np.ndarray:
    return 0.5 * np.linalg.norm(np.cross(tris[:, 1] - tris[:, 0], tris[:, 2] - tris[:, 0]), axis=1)


def surface_samples(tris: np.ndarray, areas: np.ndarray, spacing: float, cap: int) -> np.ndarray:
    """Deterministic area-proportional samples: every centroid plus about area/spacing^2 per triangle."""
    total = float(areas.sum())
    if total > 0 and total / spacing ** 2 > cap:
        spacing = (total / cap) ** 0.5
    extra = np.floor(areas / spacing ** 2).astype(np.int64)
    rng = np.random.default_rng(0)
    owner = np.repeat(np.arange(len(tris)), extra)
    u, v = rng.random(len(owner)), rng.random(len(owner))
    flip = u + v > 1
    u[flip], v[flip] = 1 - u[flip], 1 - v[flip]
    t = tris[owner]
    random_points = t[:, 0] + u[:, None] * (t[:, 1] - t[:, 0]) + v[:, None] * (t[:, 2] - t[:, 0])
    return np.concatenate([tris.mean(axis=1), random_points])


def chunk_gap(data: bytes, cell, chunk, batches) -> dict:
    """LOD0 area (m^2) and the part of it farther than GAP_M from the LOD1 surface."""
    t0, t1 = chunk_triangles(data, cell, chunk, batches, 0), chunk_triangles(data, cell, chunk, batches, 1)
    a0 = triangle_areas(t0)
    area0 = float(a0.sum())
    if not len(t0) or area0 <= 0:
        return dict(area0=0.0, lost_m2=0.0)
    if not len(t1):
        return dict(area0=area0, lost_m2=area0)
    a1 = triangle_areas(t1)
    target = np.concatenate([surface_samples(t1, a1, TARGET_SPACING_M, MAX_TARGET_SAMPLES), t1.reshape(-1, 3)])
    query = surface_samples(t0, a0, QUERY_SPACING_M, MAX_QUERY_SAMPLES)
    dist, _ = cKDTree(target).query(query, k=1, distance_upper_bound=GAP_M)
    return dict(area0=area0, lost_m2=area0 * float(np.isinf(dist).mean()))


def measure(data: bytes) -> list[dict]:
    """Per chunk: LOD0 area, lost area and whether the guard would replace its LOD1."""
    scene = F.read_container(data, F.SCENE_MAGIC, F.SCENE_VERSION)
    cells = scene.section("CELL", F.CELL)
    chunks = scene.section("CHNK", F.CHUNK)
    batches = scene.section("BTCH", F.BATCH)
    rows = []
    for ci, ch in enumerate(chunks):
        cell = cells[ch[16]]
        row = dict(chunk=ci, cell=ch[16], part=ch[19], category=ch[20], tris0=ch[22], tris1=ch[25],
                   required=bool(cell[2] & CELL_REQUIRED_COVERAGE))
        if ch[20] == F.CAT_BACKGROUND or not ch[18] or ch[25] >= ch[22]:
            row.update(area0=None, lost_m2=0.0, guard=False)
        else:
            row.update(chunk_gap(data, cell, ch, batches))
            row["guard"] = (not row["required"] and row["lost_m2"] >= MIN_GAP_M2
                            and row["lost_m2"] >= MIN_GAP_RATIO * row["area0"])
        rows.append(row)
    return rows


def rewrite(data: bytes, guarded: set[int]) -> tuple[bytes, dict]:
    """The scene with each guarded chunk's LOD1 batches replaced by copies of its LOD0 batches."""
    scene = F.read_container(data, F.SCENE_MAGIC, F.SCENE_VERSION)
    if F.FILE_HEADER.unpack_from(data)[8]:
        raise ValueError("unsupported scene header flags")
    cells = [list(c) for c in scene.section("CELL", F.CELL)]
    chunks = [list(c) for c in scene.section("CHNK", F.CHUNK)]
    old_batches = scene.section("BTCH", F.BATCH)
    owner = {}
    for ci, ch in enumerate(chunks):
        for lod, (first, count) in enumerate((ch[17:19], ch[23:25])):
            for bi in range(first, first + count):
                if bi in owner:
                    raise ValueError("shared batch records cannot be relocated independently")
                owner[bi] = (ci, lod)
    if len(owner) != len(old_batches):
        raise ValueError("orphan batch records are not supported")
    for ci in guarded:
        if chunks[ci][20] == F.CAT_BACKGROUND or cells[chunks[ci][16]][2] & CELL_REQUIRED_COVERAGE:
            raise ValueError(f"chunk {ci}: background and required-coverage chunks are not guarded")

    # Batch table: a guarded chunk's LOD1 rows are replaced in place by LOD1 copies of its LOD0 rows,
    # so every other record keeps its relative order. A chunk without LOD1 rows (drawn as nothing when
    # its cell's LOD1 is the resident blob) gets its copies at the end.
    batches, new_index, lod1_range, source = [], {}, {}, []

    def copy_lod0(ci):
        lod1_range[ci] = (len(batches), chunks[ci][18])
        for src in range(chunks[ci][17], chunks[ci][17] + chunks[ci][18]):
            copy = list(old_batches[src])
            copy[2] = 1
            batches.append(copy)
            source.append((0, src))

    for bi, row in enumerate(old_batches):
        ci, lod = owner[bi]
        if lod == 1 and ci in guarded:
            if bi == chunks[ci][23]:
                copy_lod0(ci)
            continue
        new_index[bi] = len(batches)
        batches.append(list(row))
        source.append((lod, bi))
    for ci in sorted(guarded - lod1_range.keys()):
        copy_lod0(ci)
    for ci, ch in enumerate(chunks):
        if ch[18]:
            ch[17] = new_index[ch[17]]
        if ci in guarded:
            ch[23:25] = lod1_range[ci]
            ch[25] = ch[22]
        elif ch[24]:
            ch[23] = new_index[ch[23]]

    # LOD1 blobs of the touched cells: vertex arrays (deduplicated per source blob and offset), then indices.
    touched = sorted({chunks[ci][16] for ci in guarded})
    blobs = {(i, lod): data[c[3 + lod]:c[3 + lod] + c[5 + lod]] for i, c in enumerate(cells) for lod in (0, 1)}
    by_cell = {}
    for ci, ch in enumerate(chunks):
        by_cell.setdefault(ch[16], []).append(ci)
    cell_report = []
    for cell_id in touched:
        cell = cells[cell_id]
        ids = [bi for ci in by_cell[cell_id] for bi in range(chunks[ci][23], chunks[ci][23] + chunks[ci][24])]
        blob, groups = bytearray(), {}
        for bi in ids:
            src_lod, src = source[bi]
            b = batches[bi]
            key = (src_lod, old_batches[src][3])
            size = b[4] * F.VERTEX_STRIDE[b[1]]
            if key not in groups:
                blob.extend(bytes(F.align(len(blob), 16) - len(blob)))
                groups[key] = len(blob)
                start = old_batches[src][3]
                blob.extend(blobs[cell_id, src_lod][start:start + size])
            b[3] = groups[key]
        blob.extend(bytes(F.align(len(blob), 16) - len(blob)))
        vertex_bytes = len(blob)
        for bi in ids:
            src_lod, src = source[bi]
            b = batches[bi]
            start = old_batches[src][5]
            blob.extend(bytes(F.align(len(blob), 4) - len(blob)))
            b[5] = len(blob)
            blob.extend(blobs[cell_id, src_lod][start:start + b[6] * 2])
        blob.extend(bytes(F.align(len(blob), 16) - len(blob)))
        cell_report.append(dict(cell=cell_id, lod1_bytes_before=cell[6], lod1_bytes_after=len(blob)))
        blobs[cell_id, 1] = bytes(blob)
        cell[6], cell[8], cell[10] = len(blob), zlib.crc32(blob) & 0xFFFFFFFF, vertex_bytes

    # Same blob order on disk as the input (cell blob reads keep their locality).
    order = sorted(((c[3 + lod], i, lod) for i, c in enumerate(cells) for lod in (0, 1)))
    writer = F.ContainerWriter(F.SCENE_MAGIC, scene.version)
    replacements = {
        "CELL": (b"".join(F.CELL.pack(*c) for c in cells), len(cells)),
        "CHNK": (b"".join(F.CHUNK.pack(*c) for c in chunks), len(chunks)),
        "BTCH": (b"".join(F.BATCH.pack(*b) for b in batches), len(batches)),
    }
    for tag in scene.sections:
        payload, count = replacements.get(tag, scene.section(tag))
        writer.add_section(tag, payload, count)
    for _, i, lod in order:
        writer.add_blob(blobs[i, lod])
    offsets = writer.layout()[2]
    for (_, i, lod), off in zip(order, offsets):
        cells[i][3 + lod] = off
    next(s for s in writer.sections if s.tag == "CELL").payload = b"".join(F.CELL.pack(*c) for c in cells)
    result = writer.build()
    errors = validate_scene_bytes(result)["errors"]
    if errors:
        raise ValueError(f"invalid guarded scene: {errors[:3]}")
    return result, dict(cells=cell_report, batches_before=len(old_batches), batches_after=len(batches))


def guard_scene(data: bytes) -> tuple[bytes, dict]:
    rows = measure(data)
    guarded = {r["chunk"] for r in rows if r["guard"]}
    result, details = rewrite(data, guarded) if guarded else (data, dict(cells=[], batches_before=None,
                                                                         batches_after=None))
    def lod1_bytes(raw: bytes, required_only: bool) -> int:
        cells = F.read_container(raw, F.SCENE_MAGIC, F.SCENE_VERSION).section("CELL", F.CELL)
        return sum(c[6] for c in cells if not required_only or c[2] & CELL_REQUIRED_COVERAGE)

    measured = [r for r in rows if r["area0"] is not None]
    report = dict(
        guard_version=GUARD_VERSION,
        thresholds=dict(gap_m=GAP_M, min_gap_m2=MIN_GAP_M2, min_gap_ratio=MIN_GAP_RATIO,
                        target_spacing_m=TARGET_SPACING_M, query_spacing_m=QUERY_SPACING_M),
        input_sha256=hashlib.sha256(data).hexdigest(), output_sha256=hashlib.sha256(result).hexdigest(),
        input_bytes=len(data), output_bytes=len(result),
        lod1_bytes_before=lod1_bytes(data, False), lod1_bytes_after=lod1_bytes(result, False),
        required_coverage_bytes_before=lod1_bytes(data, True), required_coverage_bytes_after=lod1_bytes(result, True),
        chunks=len(rows), chunks_measured=len(measured), chunks_guarded=len(guarded),
        required_chunks_over_threshold=sum(1 for r in measured if r["required"] and r["lost_m2"] >= MIN_GAP_M2
                                           and r["lost_m2"] >= MIN_GAP_RATIO * r["area0"]),
        lost_m2_before=round(sum(r["lost_m2"] for r in measured), 2),
        lost_m2_after=round(sum(r["lost_m2"] for r in measured if not r["guard"]), 2),
        **details,
        guarded=[dict(r, area0=round(r["area0"], 3), lost_m2=round(r["lost_m2"], 3))
                 for r in sorted(measured, key=lambda r: -r["lost_m2"]) if r["guard"]],
    )
    return result, report


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n", 1)[0])
    ap.add_argument("scene", type=Path)
    ap.add_argument("output", type=Path)
    ap.add_argument("--report", type=Path, required=True)
    args = ap.parse_args()
    result, report = guard_scene(args.scene.read_bytes())
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(result)
    args.report.write_text(json.dumps(report, indent=1))
    print(json.dumps({k: v for k, v in report.items() if k not in ("guarded", "cells")}, indent=1))


if __name__ == "__main__":
    main()

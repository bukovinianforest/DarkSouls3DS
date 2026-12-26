"""Validate converted map files: structure, bounds, references, quantisation, textures."""
from __future__ import annotations

import math
import struct
import zlib
from pathlib import Path

import numpy as np

from . import formats as F, texture_flow


def material_motion_errors(value: int) -> list[str]:
    """The uint16 of a material that says what moves: the low byte its vertices in the wind, the high one its texture."""
    sway, flow = value & (1 << F.FLOW_SHIFT) - 1, value >> F.FLOW_SHIFT
    errors = []
    if sway & ~(F.SWAY_AXES - 1 | F.SWAY_MOVES | F.SWAY_VERTICAL) or (sway and not sway & F.SWAY_MOVES):
        errors.append(f"unknown sway {sway:#x}")
    if flow > len(texture_flow.SPEEDS):
        errors.append(f"unknown texture flow {flow}")
    return errors


def _cstr(b: bytes) -> str:
    return b.split(b"\0", 1)[0].decode("ascii", "replace")


def validate_scene_bytes(data: bytes, texture_dir: Path | None = None) -> dict:
    errors: list[str] = []
    checks: list[str] = []
    stats: dict = {}
    try:
        c = F.read_container(data, F.SCENE_MAGIC, F.SCENE_VERSION)
    except F.FormatError as ex:
        return {"errors": [f"container: {ex}"], "checks": checks, "stats": stats}
    checks.append("header, section table, metadata CRC")
    try:
        info = c.section("INFO", F.MAP_INFO)
        textures = c.section("TEXT", F.TEXTURE_ENTRY)
        materials = c.section("MATL", F.MATERIAL)
        envs = c.section("ENVL", F.ENV_LIGHT)
        cells = c.section("CELL", F.CELL)
        texrefs_raw, n_texrefs = c.section("TREF")
        chunks = c.section("CHNK", F.CHUNK)
        batches = c.section("BTCH", F.BATCH)
        parts = c.section("PART", F.PART)
        entities = c.section("ENTS", F.ENTITY)
    except F.FormatError as ex:
        return {"errors": [f"sections: {ex}"], "checks": checks, "stats": stats}
    if len(info) != 1:
        errors.append("INFO must have exactly one record")
    if len(texrefs_raw) != 2 * n_texrefs:
        errors.append("TREF size mismatch")
    texrefs = np.frombuffer(texrefs_raw, dtype="<u2")
    if not envs:
        errors.append("no environment lights")
    checks.append("section record sizes")

    contexts=[];context_bits=[0]*len(chunks)
    if c.version==3:
        try:
            contexts=c.section("VCTX",struct.Struct("<10I"))
            context_bits=[x[0]for x in c.section("CCTX",struct.Struct("<I"))]
            if not 1<=len(contexts)<=8 or len(context_bits)!=len(chunks):
                errors.append("invalid scene context dimensions")
            for ctx in contexts:
                if not any(ctx[:4]) or not any(ctx[4:8]) or ctx[8]>=len(envs) or not ctx[9]:
                    errors.append("invalid scene context reference")
            if any(bits & ~((1<<len(contexts))-1)for bits in context_bits):
                errors.append("invalid chunk context bits")
        except F.FormatError as ex:
            errors.append(f"context sections: {ex}")
    for i,cell in enumerate(cells):
        if cell[2]&~3:errors.append(f"cell {i}: unknown flags")
        if cell[2]&2 and (not contexts or not cell[6] or not cell[18] or
            any(not x for x in context_bits[cell[17]:cell[17]+cell[18]])):
            errors.append(f"cell {i}: invalid required coverage")
    checks.append("versioned scene contexts and required coverage")

    for i, t in enumerate(textures):
        w, h, fmt, mips = t[1], t[2], t[3], t[4]
        if w & (w - 1) or h & (h - 1) or not (8 <= w <= 1024 and 8 <= h <= 1024):
            errors.append(f"texture {i}: invalid size {w}x{h}")
        if fmt not in (F.GPU_ETC1, F.GPU_ETC1A4, F.GPU_RGBA8, F.GPU_RGB565, F.GPU_RGBA4, F.GPU_L8):
            errors.append(f"texture {i}: unexpected format {fmt}")
        if texture_dir is not None:
            p = texture_dir / f"{_cstr(t[0])}.t3x"
            if not p.exists():
                errors.append(f"texture {i}: missing file {p.name}")
            else:
                hdr = F.parse_t3x_header(p.read_bytes()[:16])
                if (hdr["width"], hdr["height"], hdr["format"]) != (w, h, fmt):
                    errors.append(f"texture {i}: t3x header {hdr} disagrees with table")
    checks.append("texture table (power-of-two sizes, formats, t3x headers)")

    for i, m in enumerate(materials):
        for slot in m[:3]:
            if slot != F.NO_TEXTURE and slot >= len(textures):
                errors.append(f"material {i}: texture index {slot} out of range")
        if m[3] > F.MAT_LIT or m[4] > F.BLEND_ADD or m[6] > F.PASS_TRANSPARENT:
            errors.append(f"material {i}: bad enum values")
        if m[3] in (F.MAT_LIGHTMAP, F.MAT_LIGHTMAP_BLEND2) and m[1] == F.NO_TEXTURE:
            errors.append(f"material {i}: lightmap type without lightmap")
        if m[3] == F.MAT_LIGHTMAP_BLEND2 and m[2] == F.NO_TEXTURE:
            errors.append(f"material {i}: blend2 type without second diffuse")
        errors += [f"material {i}: {e}" for e in material_motion_errors(m[7])]
    checks.append("material references")

    total_tris = 0
    vertices_checked = 0
    for ci, cell in enumerate(cells):
        flags = cell[2]
        fc, nc, ft, nt = cell[17:21]
        blobs, vbytes_l, bsize_l = [], [], []
        for lod in range(2):
            boff, bsize, bcrc, vb = cell[3 + lod], cell[5 + lod], cell[7 + lod], cell[9 + lod]
            if boff % 16 or boff < c.meta_end or boff + bsize > c.file_size:
                errors.append(f"cell {ci}: blob {lod} out of bounds")
                blobs.append(b"")
            else:
                blobs.append(data[boff:boff + bsize])
                if zlib.crc32(blobs[-1]) & 0xFFFFFFFF != bcrc:
                    errors.append(f"cell {ci}: blob {lod} CRC mismatch")
            if vb > bsize or vb % 16:
                errors.append(f"cell {ci}: blob {lod} vertex_bytes {vb} invalid")
            vbytes_l.append(vb)
            bsize_l.append(bsize)
        if fc + nc > len(chunks) or ft + nt > len(texrefs):
            errors.append(f"cell {ci}: chunk/texref range out of bounds")
            continue
        for t in texrefs[ft:ft + nt]:
            if t >= len(textures):
                errors.append(f"cell {ci}: texref {t} out of range")
        cell_tex = set(int(t) for t in texrefs[ft:ft + nt])
        for chi in range(fc, fc + nc):
            ch = chunks[chi]
            amin, amax = np.array(ch[0:3]), np.array(ch[3:6])
            scale, offset = np.array(ch[6:9]), np.array(ch[9:12])
            cell_idx = ch[16]
            if cell_idx != ci:
                errors.append(f"chunk {chi}: cell index {cell_idx} != {ci}")
            if np.any(amin > amax) or np.any(scale <= 0):
                errors.append(f"chunk {chi}: invalid bounds/scale")
            # LOD0 (first_batch, batch_count, triangle_count) and LOD1 ranges
            for lod, (fb, nb, expect) in enumerate(((ch[17], ch[18], ch[22]), (ch[23], ch[24], ch[25]))):
                if fb + nb > len(batches):
                    errors.append(f"chunk {chi}: LOD{lod} batch range out of bounds")
                    continue
                chunk_tris = 0
                for bi in range(fb, fb + nb):
                    mat, vf, blod, voff, vcount, ioff, icount = batches[bi][:7]
                    if blod != lod:
                        errors.append(f"batch {bi}: lod {blod} in LOD{lod} range")
                        continue
                    blob, vbytes, bsize = blobs[lod], vbytes_l[lod], bsize_l[lod]
                    if mat >= len(materials):
                        errors.append(f"batch {bi}: material out of range")
                        continue
                    for t in materials[mat][:3]:
                        if t != F.NO_TEXTURE and t not in cell_tex:
                            errors.append(f"batch {bi}: texture {t} not in cell texref list")
                    if vf not in F.VERTEX_STRIDE:
                        errors.append(f"batch {bi}: bad vertex format")
                        continue
                    stride = F.VERTEX_STRIDE[vf]
                    if voff % 16 or voff + vcount * stride > vbytes:
                        errors.append(f"batch {bi}: vertex range out of bounds")
                        continue
                    if ioff % 4 or ioff < vbytes or ioff + icount * 2 > bsize or icount % 3:
                        errors.append(f"batch {bi}: index range out of bounds")
                        continue
                    if vcount == 0 or vcount > 0xFFFF:
                        errors.append(f"batch {bi}: vertex count {vcount}")
                    idx = np.frombuffer(blob, dtype="<u2", count=icount, offset=ioff)
                    if icount and int(idx.max()) >= vcount:
                        errors.append(f"batch {bi}: index {int(idx.max())} >= vertex count {vcount}")
                    q = np.frombuffer(blob, dtype="<i2", count=vcount * stride // 2, offset=voff).reshape(vcount, stride // 2)
                    pos = q[:, :3].astype(np.float64) * scale + offset
                    tol = scale * 1.01 + 1e-4
                    if np.any(pos < amin - tol) or np.any(pos > amax + tol):
                        errors.append(f"batch {bi}: dequantised vertices outside chunk AABB")
                    if (lod or not materials[mat][7] & (1 << F.FLOW_SHIFT) - 1) and icount and int(idx.max()) < vcount and (q[idx, 5] >> 8).any():
                        errors.append(f"batch {bi}: sway of vertices that stand still")
                    vertices_checked += vcount
                    chunk_tris += icount // 3
                if chunk_tris != expect:
                    errors.append(f"chunk {chi}: LOD{lod} triangle count {expect} != batches {chunk_tris}")
                if lod == 0:
                    total_tris += chunk_tris
    checks.append("cells: blob bounds/CRC, batch ranges, 16-bit index ranges, quantised bounds")
    if info and total_tris != info[0][19]:
        errors.append(f"INFO total_triangles {info[0][19]} != sum {total_tris}")
    for i, ch in enumerate(chunks):
        if ch[19] >= len(parts):
            errors.append(f"chunk {i}: part {ch[19]} out of range")
    checks.append("part references")
    stats.update({"textures": len(textures), "materials": len(materials), "cells": len(cells),
                  "chunks": len(chunks), "batches": len(batches), "triangles": total_tris,
                  "vertices_checked": vertices_checked, "entities": len(entities), "env_lights": len(envs)})
    return {"errors": errors, "checks": checks, "stats": stats}


def validate_collision_bytes(data: bytes, env_count: int | None = None) -> dict:
    errors: list[str] = []
    try:
        c = F.read_collision(data)
        info = c.section("INFO", F.COLLISION_INFO)[0]
        vraw, nv = c.section("CVTX")
        tris = c.section("CTRI", F.COLL_TRIANGLE)
        parts = c.section("CPRT", F.COLL_PART)
        oraw, no = c.section("GRDO")
        iraw, ni = c.section("GRDI")
        nvraw, nnv = c.section("NVTX")
        ntris = c.section("NTRI", F.NAV_TRIANGLE)
    except (F.FormatError, IndexError) as ex:
        return {"errors": [f"collision container: {ex}"], "stats": {}}
    if len(vraw) != nv * 12 or len(oraw) != no * 4 or len(iraw) != ni * 4 or len(nvraw) != nnv * 12:
        errors.append("collision array section sizes")
    nx, nz = info[9], info[10]
    if no != nx * nz + 1:
        errors.append("grid offset count")
    offsets = np.frombuffer(oraw, dtype="<u4")
    indices = np.frombuffer(iraw, dtype="<u4")
    if len(offsets) and (offsets[0] != 0 or offsets[-1] != ni or np.any(np.diff(offsets.astype(np.int64)) < 0)):
        errors.append("grid offsets not monotonic")
    if ni and int(indices.max()) >= len(tris):
        errors.append("grid index out of range")
    tv = np.array([t[:3] for t in tris], dtype=np.int64).reshape(-1, 3)
    if len(tv) and int(tv.max()) >= nv:
        errors.append("collision triangle vertex index out of range")
    if any(t[3] >= len(parts) for t in tris):
        errors.append("collision triangle part out of range")
    if env_count is not None and any(p[9] >= env_count for p in parts):
        errors.append("collision part env index out of range")
    known = (F.COLL_PART_OBJECT | F.COLL_PART_DOOR | F.COLL_PART_BREAKABLE | F.COLL_PART_NO_CAMERA |
             F.COLL_PART_ZONE_ONLY)
    if c.version >= 2: known |= F.COLL_PART_SOURCE_FILTER | 0xff00 | F.COLL_PART_NEIGHBOUR | F.COLL_PART_OTHER_ZONE
    if any(p[-1] & ~known for p in parts):
        errors.append("collision part flags unknown")
    if any((p[-1] & F.COLL_PART_DOOR) and not (p[-1] & F.COLL_PART_OBJECT) for p in parts):
        errors.append("collision door part not flagged as object")
    if any((p[-1] & F.COLL_PART_BREAKABLE) and (not (p[-1] & F.COLL_PART_OBJECT) or (p[-1] & F.COLL_PART_DOOR))
           for p in parts):
        errors.append("collision breakable part must be a plain object part")
    if any((p[-1] & F.COLL_PART_NO_CAMERA) and not (p[-1] & F.COLL_PART_BREAKABLE) for p in parts):
        errors.append("collision no-camera flag without breakable")
    if any((p[-1] & F.COLL_PART_ZONE_ONLY) and (not (p[-1] & F.COLL_PART_SOURCE_FILTER) or
           (p[-1] >> F.COLL_PART_FILTER_SHIFT) & 0xff != F.ZONE_ONLY_FILTER) for p in parts):
        errors.append("collision zone-only needs source filter 17")
    if any((p[-1]&0xff00) and not(p[-1]&F.COLL_PART_SOURCE_FILTER) for p in parts):
        errors.append("collision source filter without marker")
    if any((p[-1]&F.COLL_PART_SOURCE_FILTER) and (p[-1]&F.COLL_PART_OBJECT) for p in parts):
        errors.append("object collision cannot own a map source filter")
    ntv = np.array([t[:3] for t in ntris], dtype=np.int64).reshape(-1, 3)
    if len(ntv) and int(ntv.max()) >= nnv:
        errors.append("navmesh vertex index out of range")
    if any(a >= len(ntris) for t in ntris for a in t[3:6]):
        errors.append("navmesh adjacency out of range")
    return {"errors": errors, "stats": {"triangles": len(tris), "vertices": nv, "parts": len(parts),
                                        "grid": [nx, nz], "nav_triangles": len(ntris)}}


def validate_bvh_bytes(data: bytes, dsc: bytes) -> dict:
    """collision.bvh against its collision.dsc: the runtime loader's rules (scene_file.cpp
    parseCollisionBvh) - binding, every triangle once, tree shape, leaf ranges, conservative bounds."""
    errors: list[str] = []
    try:
        c = F.read_container(data, F.BVH_MAGIC, F.BVH_VERSION)
        hdr = c.section("BVHH", F.BVH_HEADER)
        nodes = c.section("BVHN", F.BVH_NODE)
        traw, nt = c.section("BVHT")
        d = F.read_collision(dsc)
        vraw, nv = d.section("CVTX")
        tris = d.section("CTRI", F.COLL_TRIANGLE)
    except (F.FormatError, IndexError) as ex:
        return {"errors": [f"collision.bvh container: {ex}"], "stats": {}}
    if len(hdr) != 1:
        return {"errors": ["collision.bvh header count"], "stats": {}}
    h = hdr[0]
    origin, step = np.array(h[0:3], np.float32), np.array(h[3:6], np.float32)
    node_count, tri_count, meta_crc = h[6], h[7], h[8]
    if meta_crc != struct.unpack_from("<I", dsc, 24)[0] or tri_count != len(tris) or nt != len(tris) \
            or node_count != len(nodes) or not nodes:
        return {"errors": ["collision.bvh does not belong to this collision.dsc (re-run the converter)"], "stats": {}}
    if not (np.all(step > 0) and np.all(step < 1e3) and np.all(np.abs(origin) < 1e7)):
        errors.append("collision.bvh origin/step out of range")
    order = np.frombuffer(traw, "<u4")
    if len(order) != len(tris) or not np.array_equal(np.sort(order), np.arange(len(tris), dtype=np.uint32)):
        return {"errors": errors + ["collision.bvh triangle list is not a permutation"], "stats": {}}
    verts = np.frombuffer(vraw, "<f4").reshape(-1, 3)
    tv = verts[np.array([t[:3] for t in tris], dtype=np.int64)]  # (n, 3, 3) float32
    reached = np.zeros(len(nodes), bool)
    stack, leaf_tris, depth = [(0, 1)], 0, 0
    while stack and not errors:
        i, dep = stack.pop()
        depth = max(depth, dep)
        if reached[i]:
            errors.append(f"collision.bvh node {i} reached twice")
            break
        reached[i] = True
        mn, mx, data_ = np.array(nodes[i][0:3]), np.array(nodes[i][3:6]), nodes[i][6]
        if np.any(mn > mx):
            errors.append(f"collision.bvh node {i} has inverted bounds")
        if data_ & F.BVH_LEAF_BIT:
            count, first = (data_ >> 24) & 0x7F, data_ & 0xFFFFFF
            if count == 0 or first != leaf_tris or first + count > len(tris):
                errors.append(f"collision.bvh leaf {i} range")
                break
            leaf_tris += count
            pts = tv[order[first:first + count]].reshape(-1, 3)
            lo = origin + mn.astype(np.float32) * step
            hi = origin + mx.astype(np.float32) * step
            if np.any(pts < lo - 1e-4) or np.any(pts > hi + 1e-4):
                errors.append(f"collision.bvh leaf {i} does not contain its triangles")
        else:
            left, right = i + 1, data_
            if left >= len(nodes) or right <= left or right >= len(nodes) or len(stack) + 2 > 64:
                errors.append(f"collision.bvh node {i} children")
                break
            for k in (left, right):
                if np.any(np.array(nodes[k][0:3]) < mn) or np.any(np.array(nodes[k][3:6]) > mx):
                    errors.append(f"collision.bvh node {k} outside its parent")
            stack += [(right, dep + 1), (left, dep + 1)]
    if not errors and (not reached.all() or leaf_tris != len(tris)):
        errors.append("collision.bvh tree does not cover every node and triangle")
    return {"errors": errors, "stats": {"nodes": len(nodes), "depth": depth, "leaf_size": h[9], "bytes": len(data)}}


def validate_breakables_bytes(data: bytes, scene_bytes: bytes | None = None, collision_bytes: bytes | None = None) -> dict:
    """Same structural rules as the runtime loader (breakable_file.cpp); with the scene also the source
    CRCs and that every run addresses a real batch of a real cell inside the batch's index count."""
    errors: list[str] = []
    checks: list[str] = []
    stats: dict = {}
    hs = F.BREAKABLE_HEADER.size
    if len(data) < hs:
        return {"errors": ["file shorter than header"], "checks": checks, "stats": stats}
    (magic, version, map_id, n_rec, n_run, n_mod, n_pc, scene_crc, coll_crc, table_hash,
     payload_crc) = F.BREAKABLE_HEADER.unpack_from(data, 0)
    if magic != F.BREAKABLE_MAGIC:
        return {"errors": [f"bad magic {F.fourcc_str(magic)!r}"], "checks": checks, "stats": stats}
    if version != F.BREAKABLE_VERSION:
        return {"errors": [f"unsupported version {version}"], "checks": checks, "stats": stats}
    sizes = [n_rec * F.BREAKABLE_RECORD.size, n_run * F.BREAKABLE_RUN.size, n_mod * F.DEBRIS_MODEL.size,
             n_pc * F.DEBRIS_PIECE.size]
    if hs + sum(sizes) != len(data):
        return {"errors": [f"size {len(data)} != header + sections {hs + sum(sizes)}"], "checks": checks, "stats": stats}
    if zlib.crc32(data[hs:]) & 0xFFFFFFFF != payload_crc:
        return {"errors": ["payload CRC mismatch"], "checks": checks, "stats": stats}
    checks.append("header, section sizes, payload CRC")
    off = hs
    tables = []
    for rec, n in ((F.BREAKABLE_RECORD, n_rec), (F.BREAKABLE_RUN, n_run), (F.DEBRIS_MODEL, n_mod), (F.DEBRIS_PIECE, n_pc)):
        tables.append([rec.unpack_from(data, off + i * rec.size) for i in range(n)])
        off += rec.size * n
    records, runs, models, pieces = tables
    if n_rec > 0xFFFF:
        errors.append("record_count exceeds the 16-bit run owner")
    if F.breakable_table_hash([(r[0], r[1]) for r in records]) != table_hash:
        errors.append("table_hash does not match the records")
    nxt = 0
    for i, r in enumerate(records):
        first, count = r[8], r[9]
        if first != nxt or first + count > n_run:
            errors.append(f"record {i}: run range [{first}, {first + count}) is not the next slice of {n_run} runs")
        nxt += count
        if r[2] != F.NO_DEBRIS_MODEL and r[2] >= n_mod:
            errors.append(f"record {i}: debris model {r[2]} of {n_mod}")
        if r[7] & ~F.BREAKABLE_KNOWN_FLAGS:
            errors.append(f"record {i}: unknown flags {r[7]:#x}")
        if not all(math.isfinite(v) for v in r[10:]):
            errors.append(f"record {i}: non-finite float")
        for k in range(first, min(first + count, n_run)):
            if runs[k][4] != i:
                errors.append(f"record {i}: run {k} names record {runs[k][4]}")
    if nxt != n_run:
        errors.append(f"records cover {nxt} of {n_run} runs")
    prev = None
    for k, run in enumerate(runs):
        cell, batch, first_index, index_count, owner = run
        if owner >= n_rec:
            errors.append(f"run {k}: breakable {owner} of {n_rec}")
        if index_count == 0 or index_count % 3 or first_index % 3:
            errors.append(f"run {k}: not whole triangles ({first_index}, {index_count})")
        key = (owner, cell, batch, first_index)
        if prev is not None and key < prev:
            errors.append(f"run {k}: not sorted by (breakable, cell, batch, first_index)")
        prev = key
    for i, m in enumerate(models):
        if m[2] + m[1] > n_pc:
            errors.append(f"debris model {i}: pieces [{m[2]}, {m[2] + m[1]}) of {n_pc}")
        if m[3] + m[4] > 0xFFFFFFFF:
            errors.append(f"debris model {i}: pack range overflows")
    for i, p in enumerate(pieces):
        if not all(math.isfinite(v) for v in p[3:]):
            errors.append(f"debris piece {i}: non-finite float")
    checks.append("records, runs, debris models and pieces: ranges, ownership, order, finite floats")
    if scene_bytes is not None:
        try:
            scene = F.read_container(scene_bytes, F.SCENE_MAGIC, F.SCENE_VERSION)
            cells = scene.section("CELL", F.CELL)
            chunks = scene.section("CHNK", F.CHUNK)
            batches = scene.section("BTCH", F.BATCH)
        except F.FormatError as ex:
            errors.append(f"scene: {ex}")
        else:
            if _meta_crc(scene_bytes) != scene_crc:
                errors.append("scene_meta_crc32 does not match the scene")
            cell_of_batch: dict[int, set] = {}
            for ch in chunks:
                for first, count in ((ch[17], ch[18]), (ch[23], ch[24])):
                    for bi in range(first, first + count):
                        cell_of_batch.setdefault(bi, set()).add(ch[16])
            for k, (cell, batch, first_index, index_count, _owner) in enumerate(runs):
                if cell >= len(cells):
                    errors.append(f"run {k}: cell {cell} of {len(cells)}")
                elif batch >= len(batches):
                    errors.append(f"run {k}: batch {batch} of {len(batches)}")
                elif cell not in cell_of_batch.get(batch, ()):
                    errors.append(f"run {k}: batch {batch} is not in cell {cell}")
                elif first_index + index_count > batches[batch][6]:
                    errors.append(f"run {k}: indices [{first_index}, {first_index + index_count}) exceed the batch's {batches[batch][6]}")
            checks.append("scene: source CRC, runs address real cells and batches within their index count")
    if collision_bytes is not None:
        if len(collision_bytes) < F.FILE_HEADER.size:
            errors.append("collision shorter than header")
        elif _meta_crc(collision_bytes) != coll_crc:
            errors.append("collision_crc32 does not match the collision")
        else:
            checks.append("collision: source CRC")
    stats.update(map=map_id, records=n_rec, runs=n_run, models=n_mod, pieces=n_pc, bytes=len(data))
    return {"errors": errors, "checks": checks, "stats": stats}


def _meta_crc(container_bytes: bytes) -> int:
    """FileHeader.meta_crc32 of a scene.dsm / collision.dsc."""
    return F.FILE_HEADER.unpack_from(container_bytes, 0)[7]


def validate_map_dir(map_dir: Path) -> dict:
    scene = map_dir / "scene.dsm"
    coll = map_dir / "collision.dsc"
    out = {"errors": [], "checks": [], "scene": {}, "collision": {}}
    if not scene.exists():
        out["errors"].append("scene.dsm missing")
        return out
    s = validate_scene_bytes(scene.read_bytes(), map_dir / "textures")
    out["errors"] += s["errors"]
    out["checks"] += s["checks"]
    out["scene"] = s["stats"]
    if coll.exists():
        col = validate_collision_bytes(coll.read_bytes(), s["stats"].get("env_lights"))
        out["errors"] += col["errors"]
        out["checks"].append("collision: grid CSR, triangle/part/env/navmesh references")
        out["collision"] = col["stats"]
        bvh = map_dir / "collision.bvh"
        if bvh.exists():  # optional: without it the runtime uses the grid in collision.dsc
            b = validate_bvh_bytes(bvh.read_bytes(), coll.read_bytes())
            out["errors"] += b["errors"]
            out["checks"].append("collision.bvh: binding, permutation, tree shape, conservative bounds")
            out["collision"]["bvh"] = b["stats"]
    else:
        out["errors"].append("collision.dsc missing")
    dbk = map_dir / "breakables.dbk"
    if dbk.exists():  # optional: maps without breakables are unchanged
        b = validate_breakables_bytes(dbk.read_bytes(), scene.read_bytes(), coll.read_bytes() if coll.exists() else None)
        out["errors"] += [f"breakables.dbk: {e}" for e in b["errors"]]
        out["checks"] += [f"breakables.dbk: {c}" for c in b["checks"]]
        out["breakables"] = b["stats"]
    return out


def _validate_combat(c, nb: int) -> list[str]:
    """Optional combat data (CMB1, DMY1, ATK1, BDV1; see combat_data.py)."""
    errors = []

    def finite(vals, lim=200.0):  # character.cpp kMaxReach
        return all(math.isfinite(v) and abs(v) < lim for v in vals)

    try:
        cmb = c.section("CMB1", F.CHAR_COMBAT) if "CMB1" in c.sections else None
        dmy = c.section("DMY1", F.CHAR_DUMMY) if "DMY1" in c.sections else []
        atk = c.section("ATK1", F.CHAR_ATTACK) if "ATK1" in c.sections else []
        bdv = c.section("BDV1", F.CHAR_HIT_VOLUME) if "BDV1" in c.sections else []
    except (F.FormatError, KeyError) as ex:
        return [f"combat sections: {ex}"]
    if cmb is not None:
        if len(cmb) != 1:
            errors.append("combat info: not one record")
        else:
            _npc, _var, hp, _team, _w, turn, rad, height, yoff = cmb[0][:9]
            if not (hp > 0 and 0 < rad < 20 and 2 * rad <= height < 50 and finite((turn, yoff), 1e4) and turn >= 0):
                errors.append("combat info: hp / body capsule / turn speed out of range")
    for i, (_ref, bone, x, y, z) in enumerate(dmy):
        if bone >= nb or not finite((x, y, z)):
            errors.append(f"dummy {i}: bone / position out of range")
    judges = set()
    for i, a in enumerate(atk):
        judge, _rid, _ref, ref_type, nhit = a[:5]
        if judge in judges:
            errors.append(f"attack {i}: behaviorJudgeId {judge} repeated")
        judges.add(judge)
        if nhit > 4 or (ref_type != 0 and nhit):
            errors.append(f"attack {i}: hit count invalid")
        for k in range(4):
            da, db, r, _ht = a[10 + 4 * k: 14 + 4 * k]
            if k < nhit:
                if not (0 <= da < len(dmy) and -1 <= db < len(dmy) and 0 < r < 20 and math.isfinite(r)):
                    errors.append(f"attack {i} hit {k}: dummy / radius out of range")
            elif (da, db, r) != (-1, -1, 0.0):
                errors.append(f"attack {i} hit {k}: unused slot not cleared")
    for i, (bone, _fl, ax, ay, az, bx, by, bz, r, _n) in enumerate(bdv):
        if bone >= nb or not (0 < r < 20) or not finite((ax, ay, az, bx, by, bz)):
            errors.append(f"body volume {i}: bone / radius / points out of range")
    return errors


def _validate_levels(c, batches: list[tuple], vdat: bytes, vbytes: int, bones: int) -> list[str]:
    """The optional lighter surfaces (LOD1) and the spheres round what every bone carries (BSP1)."""
    errors, levels = [], c.section("LOD1", F.CHAR_LEVEL, required=False)
    if "LOD1" in c.sections and (not batches or len(levels) % len(batches)):
        return [f"{len(levels)} level records for {len(batches)} batches"]
    last = 0.0
    for i, (offset, count, stray) in enumerate(levels):
        if offset % 4 or offset < vbytes or offset + count * 2 > len(vdat) or count % 3:
            errors.append(f"level record {i}: range invalid")
        elif count and int(np.frombuffer(vdat, "<u2", count, offset).max()) >= batches[i % len(batches)][3]:
            errors.append(f"level record {i}: index out of range")
        first = i % len(batches) == 0
        if not np.isfinite(stray) or stray < last or not first and stray != last:
            errors.append(f"level record {i}: stray {stray}")
        last = stray
    spheres = c.section("BSP1", F.CHAR_BONE_SPHERE, required=False)
    if "BSP1" in c.sections and (len(spheres) != bones or not np.isfinite(np.array(spheres)).all()):
        errors.append("bone spheres: count or values")
    return errors


def validate_character_bytes(data: bytes, texture_dir: Path | None = None) -> dict:
    """Same rules as the runtime character loader, plus data sanity (weights, quaternions)."""
    errors: list[str] = []
    try:
        c = F.read_character(data)
        info = c.section("INFO", F.CHAR_INFO)
        bones = c.section("BONE", F.CHAR_BONE)
        textures = c.section("TEXT", F.TEXTURE_ENTRY)
        materials = c.section("MATL", F.MATERIAL)
        batches = c.section("SBAT", F.SKIN_BATCH)
        vdat, _ = c.section("VDAT")
        anims = c.section("ANIM", F.CHAR_ANIM)
        keys_raw, nkeys = c.section("KEYS")
        events = c.section("EVNT", F.TAE_EVENT)
        insts = c.section("INST", F.CHAR_INSTANCE)
    except (F.FormatError, IndexError) as ex:
        return {"errors": [f"container: {ex}"], "stats": {}}
    if len(info) != 1:
        return {"errors": ["INFO must have one record"], "stats": {}}
    info = info[0]
    nb, ntr, vbytes = info[1], info[2], info[16]
    if len(bones) != nb:
        errors.append("bone count mismatch")
    if ntr > nb:  # the runtime refuses the file (parseCharacter)
        errors.append(f"{ntr} tracks for {nb} bones")
    for i, b in enumerate(bones):
        if b[0] >= i:
            errors.append(f"bone {i}: parent {b[0]} does not precede it")
        if b[1] >= ntr:
            errors.append(f"bone {i}: track {b[1]} out of range")
        if abs(np.linalg.norm(b[17:21]) - 1) > 1e-3:
            errors.append(f"bone {i}: static rotation not normalised")
    for i, m in enumerate(materials):
        if m[7] > (32 if c.version==F.CHAR_VERSION else 64) or (c.version==F.CHAR_WEARABLE_VERSION and m[7]==32):
            errors.append(f"material {i}: display selector out of range")
        if m[0] >= len(textures):
            errors.append(f"material {i}: texture out of range")
        if not np.isfinite(m[8]) or m[8] < 0:
            errors.append(f"material {i}: invalid character diffuse gain")
    if texture_dir is not None:
        folders = [texture_dir]
        if texture_dir.name == "c0000" and len(texture_dir.parents) > 3 and texture_dir.parents[2].name == "maps":
            folders.append(texture_dir.parents[3] / "chars" / "c0000")     # shared_player: a map's c0000 wears these
        for i, t in enumerate(textures):
            name = f"{_cstr(t[0])}.t3x"
            if not any((folder / name).exists() for folder in folders):
                errors.append(f"texture {i}: missing {name}")
    if vbytes > len(vdat) or vbytes % 16:
        errors.append("vertex_bytes invalid")
    tris = 0
    for i, b in enumerate(batches):
        mat, npal, voff, vcount, ioff, icount = b[:6]
        pal = b[7:7 + F.MAX_PALETTE]
        if mat >= len(materials) or npal == 0 or npal > F.MAX_PALETTE:
            errors.append(f"batch {i}: material/palette invalid")
            continue
        if any(p >= nb for p in pal[:npal]):
            errors.append(f"batch {i}: palette bone out of range")
        if voff % 16 or voff + vcount * F.SKINNED_STRIDE > vbytes or ioff % 4 or ioff < vbytes or \
                ioff + icount * 2 > len(vdat) or icount % 3 or vcount == 0 or vcount > 0xFFFF:
            errors.append(f"batch {i}: ranges invalid")
            continue
        idx = np.frombuffer(vdat, "<u2", icount, ioff)
        if int(idx.max(initial=0)) >= vcount:
            errors.append(f"batch {i}: index out of range")
        v = np.frombuffer(vdat, dtype=[("pos", "<i2", 4), ("nrm", "i1", 4), ("bi", "u1", 4), ("bw", "u1", 4),
                                       ("uv", "<i2", 2)], count=vcount, offset=voff)
        if np.any(v["bi"] % 3) or np.any(v["bi"] // 3 >= npal):
            errors.append(f"batch {i}: vertex bone slot outside palette")
        if np.any(v["bw"].astype(int).sum(1) != 255):
            errors.append(f"batch {i}: weights do not sum to 255")
        tris += icount // 3
    try:
        errors.extend(_validate_levels(c, batches, vdat, vbytes, nb))
    except F.FormatError as ex:
        errors.append(f"levels: {ex}")
    if nkeys * F.ANIM_KEY.size != len(keys_raw):
        errors.append("KEYS size")
    keys = np.frombuffer(keys_raw, dtype=[("q", "<i2", 4), ("t", "<i2", 3), ("pad", "<i2")])
    for i, a in enumerate(anims):
        _id, nf, _fl, fps, dur, tscale, koff, ev0, evn = a[:9]
        if _fl & F.ANIM_EXTERNAL:  # its keys are c0000.dsa's
            if nf < 1 or ev0 + evn > len(events) or not (fps > 0 and dur >= 0 and tscale > 0):
                errors.append(f"anim {i}: external clip invalid")
            continue
        if nf < 1 or koff % F.ANIM_KEY.size or koff + nf * ntr * F.ANIM_KEY.size > len(keys_raw):
            errors.append(f"anim {i}: key range invalid")
            continue
        if not (fps > 0 and dur >= 0 and tscale > 0):
            errors.append(f"anim {i}: timing invalid")
        if ev0 + evn > len(events):
            errors.append(f"anim {i}: event range invalid")
        k = keys[koff // F.ANIM_KEY.size: koff // F.ANIM_KEY.size + nf * ntr]
        qn = np.linalg.norm(k["q"].astype(np.float64) / 32767.0, axis=1)
        if np.any(np.abs(qn - 1) > 0.01):
            errors.append(f"anim {i}: key quaternions not normalised")
    if "RMIX" in c.sections or "RMOT" in c.sections:  # optional root motion: both or neither
        try:
            rmix = c.section("RMIX", F.CHAR_ROOT_MOTION)
            rmot_raw, nrm = c.section("RMOT")
        except (F.FormatError, KeyError) as ex:
            errors.append(f"root motion sections: {ex}")
        else:
            if len(rmix) != len(anims) or nrm * F.ROOT_MOTION_SAMPLE.size != len(rmot_raw):
                errors.append("root motion section sizes")
            elif any(n == 1 or first + n > nrm for first, n in rmix):
                errors.append("root motion range invalid")
            elif not np.all(np.isfinite(np.frombuffer(rmot_raw, "<f4"))):
                errors.append("root motion samples not finite")
    if "HITV" in c.sections:  # optional hit volumes (blades of held weapons)
        try:
            hv = c.section("HITV", F.CHAR_HIT_VOLUME)
        except (F.FormatError, KeyError) as ex:
            errors.append(f"hit volume section: {ex}")
        else:
            for i, (bone, _fl, ax, ay, az, bx, by, bz, r, _n) in enumerate(hv):
                if bone >= nb or not (0 < r < 2) or not all(math.isfinite(v) and abs(v) < 100 for v in (ax, ay, az, bx, by, bz)):
                    errors.append(f"hit volume {i}: bone / radius / points out of range")
    errors += _validate_combat(c, nb)
    if "OACT" in c.sections:  # optional object action (doors)
        try:
            oact = c.section("OACT", F.CHAR_OBJ_ACTION)
        except (F.FormatError, KeyError) as ex:
            errors.append(f"object action section: {ex}")
        else:
            if len(oact) != 1:
                errors.append("object action: not one record")
            else:
                _, obj_anim, dist, pa, oa, px, py, pz, fx, fy, fz, _ = oact[0]
                if not (0 < dist < 100 and 0 <= pa <= 180 and 0 <= oa <= 180 and 0.5 < math.hypot(fx, fz) < 1.5
                        and all(math.isfinite(v) for v in (px, py, pz))):
                    errors.append("object action values out of range")
                elif obj_anim not in {a[0] for a in anims}:
                    errors.append(f"object action: clip {obj_anim} not in the file")
    return {"errors": errors, "stats": {"bones": nb, "tracks": ntr, "batches": len(batches), "triangles": tris,
                                        "animations": len(anims), "events": len(events), "instances": len(insts)}}


def validate_sound_bytes(data: bytes) -> dict:
    """sounds.dsb: section sizes, event order and references, sample ranges inside SDAT, ADPCM frames."""
    errors = []
    try:
        c = F.read_container(data, F.SOUND_MAGIC, F.SOUND_VERSION)
        info, = c.section("SINF", F.SOUND_INFO)
        events = c.section("SEVT", F.SOUND_EVENT)
        variants = c.section("SVAR", F.SOUND_VARIANT)
        samples = c.section("SSMP", F.SOUND_SAMPLE)
        sdat_off, sdat_size, _ = c.sections["SDAT"]
    except (F.FormatError, KeyError, ValueError) as ex:
        return {"errors": [f"sections: {ex}"], "stats": {}}
    if (info[0], info[1], info[2]) != (len(events), len(variants), len(samples)):
        errors.append("SINF counts differ from the sections")
    keys = [(e[0], e[3], e[2]) for e in events]
    if keys != sorted(keys) or len(set(keys)) != len(keys):
        errors.append("events not sorted by (type, id, material) or duplicated")
    for i, (t, _p, mat, sid, first, count, vol, mind, maxd) in enumerate(events):
        if count == 0 or first + count > len(variants):
            errors.append(f"event {i}: variant range")
        if not (0 <= vol <= 4 and 0 <= mind <= maxd <= 1_000_000_000):
            errors.append(f"event {i}: volume/distance out of range")
    if any(s >= len(samples) or w == 0 for s, w in variants):
        errors.append("variant references a missing sample or has weight 0")
    for i, smp in enumerate(samples):
        off, size, n, rate = smp[0], smp[1], smp[2], smp[3]
        if off % 8 or off + size > sdat_size or size != ((n + 13) // 14) * 8 or not 4000 <= rate <= 48000:
            errors.append(f"sample {i}: data range / size / rate")
        elif size and data[sdat_off + off] != smp[21]:
            errors.append(f"sample {i}: initial predictor differs from the first frame header")
    return {"errors": errors, "stats": {"events": len(events), "samples": len(samples), "bytes": sdat_size}}


def validate_ambience_bytes(data: bytes) -> dict:
    """ambience.dsb: counts, emitter shapes and references, stream block data inside the file after the
    metadata, each block's first predictor matching its context."""
    errors = []
    try:
        c = F.read_container(data, F.AMBIENCE_MAGIC, F.AMBIENCE_VERSION)
        info, = c.section("AINF", F.AMBIENCE_INFO)
        emitters = c.section("AEMT", F.AMBIENT_EMITTER)
        streams = c.section("ASTR", F.AMBIENT_STREAM)
        ctx = c.section("ACTX", F.AMBIENT_CONTEXT)
        entities = c.section("AENT", struct.Struct("<i"), required=False)
        places = c.section("APLC", F.AMBIENT_PLACE, required=False)
    except (F.FormatError, KeyError, ValueError) as ex:
        return {"errors": [f"sections: {ex}"], "stats": {}}
    n_em, n_st, block_frames, _rate, n_ctx = info[:5]
    if (n_em, n_st, n_ctx) != (len(emitters), len(streams), len(ctx)) or block_frames == 0:
        errors.append("AINF counts differ from the sections")
    if entities and len(entities) != len(emitters):
        errors.append("AENT does not name every emitter")
    for i, p in enumerate(places):
        if not (0 <= p[5] < 1000 and 0 < p[6] < 1000 and 0 <= p[7] <= 1 and all(abs(x) < 1e5 for x in p[2:5])):
            errors.append(f"place {i}: position / radius / distance / gain out of range")
    for i, e in enumerate(emitters):
        stream, shape = e[1], e[2]
        half, vol, mind, maxd = e[7:10], e[19], e[20], e[21]
        if stream >= len(streams) or shape > 2 or min(half) < 0 or not (0 <= vol <= 4 and 0 <= mind <= maxd < 1000):
            errors.append(f"emitter {i}: stream / shape / extents / volume out of range")
    for i, st in enumerate(streams):
        off, size, n, nb, ch, rate, _loop, first = st[:8]
        frames = (n + 13) // 14
        if ch not in (1, 2) or nb != (frames + block_frames - 1) // block_frames or size != frames * 8 * ch:
            errors.append(f"stream {i}: channels / blocks / size")
            continue
        if off < c.meta_end or off % 16 or off + size > len(data) or first + nb * ch > len(ctx):
            errors.append(f"stream {i}: data or contexts out of range")
            continue
        pos = off
        for b in range(nb):
            bf = min(block_frames, frames - b * block_frames)
            for k in range(ch):
                if data[pos] != ctx[first + b * ch + k][0]:
                    errors.append(f"stream {i} block {b}: predictor differs from its context")
                    break
                pos += bf * 8
    return {"errors": errors, "stats": {"emitters": len(emitters), "streams": len(streams)}}

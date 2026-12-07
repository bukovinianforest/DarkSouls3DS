"""Conservative PSX world assets over accepted DSM2 data; no runtime/physics changes.

Keep section IDs, cells/chunks, quantization, draw groups, lightmaps and LOD1.
Only simplify supported opaque static LOD0 batches, locking their boundaries.
Never prune a batch or simplify event-addressable objects and alpha surfaces.
"""
from __future__ import annotations

from collections import Counter
from dataclasses import asdict, dataclass
import ctypes
import hashlib
import json
import shutil
from pathlib import Path
import tempfile
import zlib

import meshoptimizer as mo
import numpy as np

from . import formats as F, geometry as G, textures as T
from .character_style import _ATTRIBUTES, _UINT_PTR, _FLOAT_PTR, _resized_textures
from .validate import validate_scene_bytes, validate_character_bytes


@dataclass(frozen=True)
class WorldStyle:
    ratio: float = 0.4
    error: float = 0.06
    texture_max: int = 64
    normal_weight: float = 0.1
    uv_weight: float = 0.015
    lightmap_weight: float = 0.02


def vertex_dtype(vf):
    dt = [("pos", "<i2", 4), ("nrm", "i1", 4), ("col", "u1", 4),
          ("tc0", "<i2", 2), ("tc1", "<i2", 2)]
    if vf == F.VF_BLEND2:
        dt.append(("tc2", "<i2", 2))
    elif vf != F.VF_LIGHTMAP:
        raise ValueError("unsupported world vertex format")
    return np.dtype(dt)


def component_extrema_locks(positions, indices):
    """Protect the extent of each connected piece, including thin gate bars.

    A small absolute error can otherwise collapse a narrow closed rod to a line
    while leaving the whole batch's AABB unchanged. This is topology driven;
    no map coordinates, model names or special-case door IDs are used.
    """
    parents = np.arange(len(positions),dtype=np.int32)
    def root(i):
        while parents[i] != i:
            parents[i] = parents[parents[i]]
            i = int(parents[i])
        return i
    for a,b,c in indices.reshape(-1,3):
        ra,rb,rc = root(int(a)),root(int(b)),root(int(c))
        r = min(ra,rb,rc)
        parents[ra] = parents[rb] = parents[rc] = r
    labels = np.array([root(i) for i in range(len(positions))],np.int32)
    unique, group = np.unique(labels,return_inverse=True)
    low = np.full((len(unique),3),32767,np.int32)
    high = np.full((len(unique),3),-32768,np.int32)
    for axis in range(3):
        np.minimum.at(low[:,axis],group,positions[:,axis])
        np.maximum.at(high[:,axis],group,positions[:,axis])
    bounds_low,bounds_high = low[group],high[group]
    return np.ascontiguousarray((((positions == bounds_low)|(positions == bounds_high)) &
                                (bounds_low != bounds_high)).any(1),dtype=np.uint8)


def _pack_cell(entries):
    """Pack already shared BatchOut groups, matching the ordinary scene writer."""
    parts, groups, records, voff = [], {}, {}, 0
    for bi, b in entries:
        group = b.group
        identity = id(group) if group else id(b)
        if identity not in groups:
            data = group.vertex_bytes if group else b.vertex_bytes
            voff = F.align(voff, 16)
            groups[identity] = voff
            parts.append((voff, data))
            voff += len(data)
        records[bi] = [b.material, b.vertex_format, 0, groups[identity], b.vertex_count, 0,
                       b.index_count, *b.uv_scale]
    vertex_bytes = F.align(voff, 16)
    ioff = vertex_bytes
    for bi, b in entries:
        ioff = F.align(ioff, 4)
        records[bi][5] = ioff
        parts.append((ioff, b.index_bytes))
        ioff += len(b.index_bytes)
    blob = bytearray(F.align(ioff, 16))
    for offset, data in parts:
        blob[offset:offset+len(data)] = data
    return bytes(blob), vertex_bytes, records


def rewrite_scene(c, replacements, blobs):
    """Rebuild metadata and relocated streamed blobs; preserve every other section."""
    cells = [list(r) for r in c.section("CELL", F.CELL)]
    w = F.ContainerWriter(c.magic, c.version)
    cell_section = None
    for tag in c.sections:
        if tag == "CELL":
            cell_section = len(w.sections)
        payload, count = replacements.get(tag, c.section(tag))
        w.add_section(tag, payload, count)
    for ci, (blob0, blob1, vb0) in enumerate(blobs):
        w.add_blob(blob0)
        w.add_blob(blob1)
        cells[ci][5:9] = [len(blob0), len(blob1), zlib.crc32(blob0)&0xFFFFFFFF, zlib.crc32(blob1)&0xFFFFFFFF]
        cells[ci][9] = vb0
    _, _, offsets, _ = w.layout()
    for ci, cell in enumerate(cells):
        cell[3:5] = offsets[ci*2:ci*2+2]
    w.sections[cell_section].payload = b"".join(F.CELL.pack(*r) for r in cells)
    return w.build()


def simplify_scene_bytes(data: bytes, style=WorldStyle()) -> tuple[bytes, dict]:
    errors = validate_scene_bytes(data)["errors"]
    if errors:
        raise ValueError("invalid source DSM: " + "; ".join(errors))
    values = (style.ratio, style.error, style.normal_weight, style.uv_weight, style.lightmap_weight)
    if not np.isfinite(values).all() or not 0 < style.ratio <= 1 or not 0 <= style.error <= 0.1 or \
            min(values[2:]) < 0 or max(values[2:]) > 10:
        raise ValueError("invalid conservative world style")
    c = F.read_container(data, F.SCENE_MAGIC, F.SCENE_VERSION)
    chunks = [list(r) for r in c.section("CHNK", F.CHUNK)]
    batches = [list(r) for r in c.section("BTCH", F.BATCH)]
    cells = c.section("CELL", F.CELL)
    materials, parts = c.section("MATL", F.MATERIAL), c.section("PART", F.PART)
    stats, skipped, output_blobs = [], Counter(), []
    source_triangles = sum(r[22] for r in chunks)
    for ci, cell in enumerate(cells):
        blob0 = data[cell[3]:cell[3]+cell[5]]
        blob1 = data[cell[4]:cell[4]+cell[6]]
        entries = []
        for chi in range(cell[17], cell[17]+cell[18]):
            ch = chunks[chi]
            scale, offset = np.array(ch[6:9]), np.array(ch[9:12])
            if not np.isfinite(scale).all() or not np.isfinite(offset).all():
                raise ValueError("non-finite world dequantization")
            entity = parts[ch[19]][8]
            per_chunk = []
            for bi in range(ch[17], ch[17]+ch[18]):
                b = batches[bi]
                mat, vf, lod, voff, nv, ioff, ni = b[:7]
                uv_scales = tuple(b[7:10])
                if not np.isfinite(uv_scales).all() or min(uv_scales) <= 0:
                    raise ValueError("invalid world UV scales")
                v = np.frombuffer(blob0, vertex_dtype(vf), nv, voff)
                source_idx = np.frombuffer(blob0, "<u2", ni, ioff)
                if not len(source_idx):
                    raise ValueError("empty LOD0 batch")
                used, inverse = np.unique(source_idx, return_inverse=True)
                v, idx = v[used], np.ascontiguousarray(inverse, dtype=np.uint32)
                reason = ""
                if ch[20] not in (F.CAT_MAP_PIECE, F.CAT_OBJECT): reason = "background_or_marker"
                elif ch[20] == F.CAT_OBJECT and entity >= 0: reason = "event_object"
                elif materials[mat][4] != F.BLEND_OPAQUE: reason = "alpha_surface"
                elif ni < 48: reason = "small_batch"
                elif style.error == 0: reason = "disabled"
                error = np.zeros(1, np.float32)
                lock_count = 0
                if not reason:
                    with np.errstate(over="ignore", invalid="ignore"):
                        pos = np.ascontiguousarray(v["pos"][:, :3]*scale+offset, dtype=np.float32)
                        uv = [v["tc0"]*uv_scales[0], v["tc1"]*uv_scales[1]]
                        weights = [style.uv_weight]*2 + [style.lightmap_weight]*2
                        if vf == F.VF_BLEND2:
                            uv.append(v["tc2"]*uv_scales[2])
                            weights += [style.uv_weight]*2
                        attrs = np.ascontiguousarray(np.column_stack((*uv, v["nrm"][:, :3]/127, v["col"]/255)), dtype=np.float32)
                        weights = np.array(weights+[style.normal_weight]*3+[.1,.1,.1,.2], np.float32)
                    if not np.isfinite(pos).all() or not np.isfinite(attrs).all():
                        raise ValueError("world attributes exceed float32 range")
                    dest = np.zeros_like(idx)
                    locks = component_extrema_locks(v["pos"][:, :3],idx)
                    lock_count = int(locks.sum())
                    target = max(3, int(len(idx)*style.ratio)//3*3)
                    n = _ATTRIBUTES(dest.ctypes.data_as(_UINT_PTR), idx.ctypes.data_as(_UINT_PTR), len(idx),
                        pos.ctypes.data_as(_FLOAT_PTR), len(v), pos.strides[0],
                        attrs.ctypes.data_as(_FLOAT_PTR), attrs.strides[0], weights.ctypes.data_as(_FLOAT_PTR), len(weights),
                        locks.ctypes.data_as(ctypes.POINTER(ctypes.c_ubyte)), target, style.error,
                        mo.SIMPLIFY_ERROR_ABSOLUTE|mo.SIMPLIFY_LOCK_BORDER,
                        error.ctypes.data_as(_FLOAT_PTR))
                    if n == 0: reason = "retain_nonempty_batch"
                    elif n < 3 or n % 3 or n > len(idx) or np.any(dest[:n] >= len(v)) or not np.isfinite(error).all():
                        raise ValueError("invalid world simplification output")
                    else: idx = dest[:n]
                if reason: skipped[reason] += 1
                removed = 0
                if not reason:
                    # The native simplifier may retain collinear triangles at a
                    # quantized planar boundary. They have no rendered area and
                    # must not become invalid/zero-normal faces in the output.
                    tri = idx.reshape(-1, 3)
                    points = (v["pos"][:, :3]*scale)[tri]
                    area = np.linalg.norm(np.cross(points[:,1]-points[:,0],points[:,2]-points[:,0]),axis=1)
                    keep = area > 1e-12
                    removed = int((~keep).sum())
                    if keep.any(): idx = np.ascontiguousarray(tri[keep].reshape(-1),dtype=np.uint32)
                    else:
                        idx = np.ascontiguousarray(inverse,dtype=np.uint32)
                        reason = "retain_nonempty_batch"
                        skipped[reason] += 1
                        removed = 0
                local, remap = G._optimise(idx.reshape(-1, 3), len(v))
                out = G.BatchOut(mat, vf, v[remap].tobytes(), local.astype("<u2").tobytes(),
                                 len(remap), local.size, uv_scales)
                per_chunk.append((bi, out))
                stats.append({"chunk": chi, "batch": bi, "part": ch[19], "entity": entity,
                              "source_triangles": ni//3, "triangles": local.size//3,
                              "attribute_error": float(error[0]), "skip": reason,
                              "degenerate_triangles_removed": removed,"locked_extrema": lock_count})
            # Preserve material/batch IDs while reusing the ordinary shared-VB packing.
            ordered = sorted(per_chunk, key=lambda p:p[1].vertex_format)
            shared = G.share_vertex_buffers([b for _, b in ordered])
            if len(shared) != len(ordered): raise ValueError("unexpected shared batch count")
            entries.extend((old[0], new) for old,new in zip(ordered, shared))
            ch[22] = sum(b.index_count//3 for b in shared)
        packed, vb, records = _pack_cell(entries)
        for bi, record in records.items(): batches[bi] = record
        output_blobs.append((packed, blob1, vb))
    info = list(c.section("INFO", F.MAP_INFO)[0])
    info[19] = sum(r[22] for r in chunks)
    replacements = {"INFO": (F.MAP_INFO.pack(*info),1),
                    "CHNK": (b"".join(F.CHUNK.pack(*r) for r in chunks),len(chunks)),
                    "BTCH": (b"".join(F.BATCH.pack(*r) for r in batches),len(batches))}
    output = rewrite_scene(c, replacements, output_blobs)
    errors = validate_scene_bytes(output)["errors"]
    if errors: raise ValueError("invalid styled DSM: " + "; ".join(errors))
    return output, {"profile": asdict(style), "source_triangles": source_triangles, "triangles": info[19],
                    "source_bytes": len(data), "bytes": len(output), "skipped": dict(skipped), "batches": stats}


def build_scene_bundle(source: Path, output: Path, tex3ds: Path, cache: Path, style=WorldStyle()):
    source, output, cache = source.resolve(), output.resolve(), cache.resolve()
    if output.exists() or source == output or source in output.parents or output in source.parents:
        raise ValueError("output must be new and isolated from source")
    if cache == output or output in cache.parents or cache == source or source in cache.parents:
        raise ValueError("cache must be isolated from bundles")
    if not list(source.glob("maps/*/scene.dsm")):
        raise ValueError("source bundle has no world scene")
    output.parent.mkdir(parents=True, exist_ok=True)
    # Publish only after conversion/validation succeeds, keeping prior bundles intact.
    with tempfile.TemporaryDirectory(prefix=".psx-scene-", dir=output.parent) as temporary:
        staging = Path(temporary)/"bundle"
        # Scene styling must not decimate/resample characters. Copy every model,
        # animation, skinning/normal attribute and texture exactly from Standard.
        shutil.copytree(source, staging)
        chars = {"mode": "original", "models": {}}
        for path in sorted(staging.glob("maps/*/chars/*/*.dsa")):
            raw = path.read_bytes()
            errors = validate_character_bytes(raw, path.parent)["errors"]
            if errors: raise ValueError("source character validation: " + "; ".join(errors))
            c = F.read_character(raw)
            count = sum(b[5]//3 for b in c.section("SBAT", F.SKIN_BATCH))
            digest = hashlib.sha256(raw).hexdigest()
            chars["models"][path.relative_to(staging).as_posix()] = {
                "source_triangles": count, "triangles": count,
                "source_sha256": digest, "sha256": digest}
        converter = T.Tex3dsConverter(tex3ds, cache/"world", 1)
        report = {"version": 4, "characters": chars, "scenes": {}}
        old_manifest = staging/"psx-manifest.json"
        if old_manifest.exists():
            report["source_palette_manifest_sha256"] = hashlib.sha256(old_manifest.read_bytes()).hexdigest()
            old_manifest.unlink() # The source manifest no longer describes the edited world.
        for p in sorted(staging.glob("maps/*/scene.dsm")):
            relative = p.relative_to(staging)
            original = (source/relative).read_bytes()
            styled, stats = simplify_scene_bytes(original, style)
            c = F.read_container(styled, F.SCENE_MAGIC, F.SCENE_VERSION)
            tex, textures = _resized_textures(c, (source/relative).parent/"textures", p.parent/"textures", converter, style.texture_max)
            cells = c.section("CELL", F.CELL)
            blobs = [(styled[r[3]:r[3]+r[5]],styled[r[4]:r[4]+r[6]],r[9]) for r in cells]
            styled = rewrite_scene(c, {"TEXT":(tex,len(textures))}, blobs)
            errors = validate_scene_bytes(styled,p.parent/"textures")["errors"]
            if errors: raise ValueError("world texture validation: "+"; ".join(errors))
            p.write_bytes(styled)
            stats.update(source_sha256=hashlib.sha256(original).hexdigest(),sha256=hashlib.sha256(styled).hexdigest(),textures=textures)
            report["scenes"][relative.as_posix()] = stats
        files = {p.relative_to(staging).as_posix():hashlib.sha256(p.read_bytes()).hexdigest()
                 for p in sorted(staging.rglob("*")) if p.is_file()}
        report["files"] = files
        report["bundle_sha256"] = hashlib.sha256(json.dumps(files,sort_keys=True).encode()).hexdigest()
        (staging/"scene-style-manifest.json").write_text(json.dumps(report,indent=2,sort_keys=True)+"\n")
        if output.exists(): raise ValueError("output appeared during conversion")
        staging.rename(output)
    return report

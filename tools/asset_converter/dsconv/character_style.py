"""Opt-in PSX character assets, using the existing DSA1 loader and GPU skinning.

Only render geometry/normals and texture metadata change. Skeletons, animation keys,
events, attachment/damage volumes and instance IDs are copied verbatim. Simplification
keeps original vertex positions/UVs/skin weights and locks shared batch seams. Budgets
are artistic targets, not asserted PS1 limits; protected topology can exceed them.
"""
from __future__ import annotations

from dataclasses import asdict, dataclass
import ctypes
import hashlib
import json
from pathlib import Path
import shutil

import meshoptimizer as mo
from meshoptimizer._loader import lib as meshopt_library
import numpy as np

from . import formats as F
from . import textures as T
from .psx_textures import decode_mip0, quantize, preserve_alpha
from .validate import validate_character_bytes

VERTEX = np.dtype([("pos", "<i2", 4), ("nrm", "i1", 4), ("bi", "u1", 4),
                   ("bw", "u1", 4), ("uv", "<i2", 2)])
VERSION = 5

# meshoptimizer==0.2.30a0 exposes simplify_with_attributes but omits its ctypes
# signature, so passing target_error raises ArgumentError before entering C.
# Bind the documented C ABI locally; do not patch the installed dependency or
# mutate the function object used by other converter paths.
# https://github.com/zeux/meshoptimizer/blob/v0.22/src/meshoptimizer.h
_UINT_PTR = ctypes.POINTER(ctypes.c_uint)
_FLOAT_PTR = ctypes.POINTER(ctypes.c_float)
_ATTRIBUTES = ctypes.CFUNCTYPE(ctypes.c_size_t, _UINT_PTR, _UINT_PTR, ctypes.c_size_t,
    _FLOAT_PTR, ctypes.c_size_t, ctypes.c_size_t, _FLOAT_PTR, ctypes.c_size_t,
    _FLOAT_PTR, ctypes.c_size_t, ctypes.POINTER(ctypes.c_ubyte), ctypes.c_size_t,
    ctypes.c_float, ctypes.c_uint, _FLOAT_PTR)(("meshopt_simplifyWithAttributes", meshopt_library))


@dataclass(frozen=True)
class CharacterStyle:
    triangles: int
    error: float
    texture_max: int = 128
    faceted: bool = True
    uv_weight: float = 0.03
    skin_weight: float = 1.0
    normal_weight: float = 0.5


# Requested solver counts are soft. A 0.05 absolute attribute/geometry error threshold and the
# normal metric prevent thin limbs collapsing to lines. The initial 1500/900
# artistic goals were rejected by host visual review; preserve shape first.
PSX_MODELS = {"c0000": CharacterStyle(1000, 0.05),
              # Keep smooth skin normals on the Hollow: splitting every organic
              # face increased its vertex-buffer size despite fewer triangles.
              "c2500": CharacterStyle(800, 0.05, faceted=False),
              # The boss is much larger than a Hollow. This is an artistic
              # error threshold, validated against its own posed silhouette.
              "c2232": CharacterStyle(3000, 0.15, faceted=False, normal_weight=0.3)}


def rebuild(c: F.Container, replacements: dict[str, tuple[bytes, int]]) -> bytes:
    """Preserve order and all unknown optional sections as well as known gameplay data."""
    w = F.ContainerWriter(c.magic, c.version)
    for tag in c.sections:
        payload, count = replacements.get(tag, c.section(tag))
        w.add_section(tag, payload, count)
    return w.build()


def allocate_triangles(counts: list[int], target: int) -> list[int]:
    """Deterministic proportional budget; retain at least one face in every batch."""
    if target < 1 or not counts or min(counts) < 1:
        raise ValueError("positive triangle counts and budget required")
    target = max(target, len(counts))
    if sum(counts) <= target:
        return counts.copy()
    left = target - len(counts)
    capacity = np.asarray(counts, dtype=np.int64) - 1
    shares = capacity * (left / int(capacity.sum()))
    floor = np.floor(shares).astype(np.int64)
    for i in sorted(range(len(counts)), key=lambda i: (-(shares[i] - floor[i]), i))[:left-int(floor.sum())]:
        floor[i] += 1
    return (floor + 1).tolist()


def _coalesce(batches, vdat, faceted):
    """Join compatible material batches before simplification, respecting the bone limit.

    All bone references are remapped exactly. Faceted output can weld vertices
    differing only in source smooth normals; positions, weights and UVs must agree.
    """
    groups = []
    for b in batches:
        palette = list(b[7:7+b[1]])
        group = next((g for g in groups if g["record"][0] == b[0] and g["record"][6] == b[6]
                      and len(set(g["palette"] + palette)) <= F.MAX_PALETTE
                      and g["count"] + b[3] <= 0xFFFF), None)
        if group is None:
            group = {"record": list(b), "palette": [], "vertices": [], "indices": [], "count": 0}
            groups.append(group)
        for bone in palette:
            if bone not in group["palette"]:
                group["palette"].append(bone)
        v = np.frombuffer(vdat, VERTEX, b[3], b[2]).copy()
        slots = np.array([group["palette"].index(bone)*3 for bone in palette], np.uint8)
        v["bi"] = slots[v["bi"] // 3]
        group["vertices"].append(v)
        group["indices"].append(np.frombuffer(vdat, "<u2", b[5], b[4]).astype(np.uint32) + group["count"])
        group["count"] += b[3]
    vertices, indices, records = [], [], []
    for g in groups:
        v, idx = np.concatenate(g["vertices"]), np.concatenate(g["indices"])
        weld = v.copy()
        if faceted:
            weld["nrm"] = 0
        _unique, used, remap = np.unique(weld.view(f"V{VERTEX.itemsize}"), return_index=True, return_inverse=True)
        vertices.append(v[used].tobytes())
        indices.append(remap[idx].astype("<u2").tobytes())
        r = g["record"]
        r[1], r[3], r[5] = len(g["palette"]), len(used), len(idx)
        r[7:] = g["palette"] + [0] * (F.MAX_PALETTE-len(g["palette"]))
        records.append(r)
    return _pack(records, vertices, indices)


def _pack(records, vertices, indices):
    blob = bytearray()
    for r, v in zip(records, vertices):
        blob.extend(b"\0" * (F.align(len(blob), 16) - len(blob)))
        r[2] = len(blob)
        blob.extend(v)
    blob.extend(b"\0" * (F.align(len(blob), 16) - len(blob)))
    vertex_bytes = len(blob)
    for r, idx in zip(records, indices):
        blob.extend(b"\0" * (F.align(len(blob), 4) - len(blob)))
        r[4] = len(blob)
        blob.extend(idx)
    blob.extend(b"\0" * (F.align(len(blob), 16) - len(blob)))
    return records, bytes(blob), vertex_bytes


def simplify_character_bytes(data: bytes, style: CharacterStyle) -> tuple[bytes, dict]:
    errors = validate_character_bytes(data)["errors"]
    if errors:
        raise ValueError("invalid source DSA: " + "; ".join(errors))
    if style.triangles < 1 or not np.isfinite(style.error) or style.error <= 0 or \
            not np.isfinite([style.uv_weight, style.skin_weight, style.normal_weight]).all() or \
            min(style.uv_weight, style.skin_weight, style.normal_weight) < 0:
        raise ValueError("invalid character style")
    c = F.read_character(data)
    info = list(c.section("INFO", F.CHAR_INFO)[0])
    if not np.isfinite(info[3:16]).all() or min(info[9:12]) <= 0:
        raise ValueError("non-finite or invalid source bounds/dequantization")
    original_batches = c.section("SBAT", F.SKIN_BATCH)
    vdat, _ = c.section("VDAT")
    source_geometry_bytes = len(vdat)
    batches, vdat, _ = _coalesce(original_batches, vdat, style.faceted)
    targets = allocate_triangles([b[5] // 3 for b in batches], style.triangles)
    vertex_data, index_data, records, stats = [], [], [], []
    scale, offset = np.array(info[9:12]), np.array(info[12:15])
    # Lock positions shared by separate palette/material batches, preventing a
    # simplification on one side of a seam from opening a crack on the other.
    # Genuine open borders can simplify along their own boundary.
    owners, shared = {}, set()
    for batch_id, b in enumerate(batches):
        vertices = np.frombuffer(vdat, VERTEX, b[3], b[2])
        for p in vertices["pos"][:, :3]:
            key = tuple(int(x) for x in p)
            if key in owners and owners[key] != batch_id:
                shared.add(key)
            owners[key] = batch_id
    for batch_id, (b, target) in enumerate(zip(batches, targets)):
        mat, npal, voff, nv, ioff, ni, uv_scale = b[:7]
        if not np.isfinite(uv_scale) or uv_scale <= 0:
            raise ValueError("invalid UV scale")
        v = np.frombuffer(vdat, VERTEX, nv, voff)
        idx = np.frombuffer(vdat, "<u2", ni, ioff).astype(np.uint32)
        with np.errstate(over="ignore", invalid="ignore"):
            pos = np.ascontiguousarray(v["pos"][:, :3] * scale + offset, dtype=np.float32)
        if not np.isfinite(pos).all():
            raise ValueError("source positions overflow the simplifier's float32 range")
        # At most 27 independent bone weights + 2 UVs + 3 normals = 32 attributes.
        # The last skin weight is redundant because source weights sum to one.
        # Dense weights are invariant to input influence order; numeric bone IDs
        # are never treated as a continuous attribute.
        skin = np.zeros((nv, npal), np.float32)
        for k in range(4):
            np.add.at(skin, (np.arange(nv), v["bi"][:, k] // 3), v["bw"][:, k] / 255.0)
        with np.errstate(over="ignore", invalid="ignore"):
            attributes = np.ascontiguousarray(np.column_stack((v["uv"] * uv_scale, skin[:, :-1], v["nrm"][:, :3]/127)), dtype=np.float32)
            weights = np.array([style.uv_weight] * 2 + [style.skin_weight] * (npal-1) + [style.normal_weight] * 3, np.float32)
        if not np.isfinite(attributes).all() or not np.isfinite(weights).all() or style.error > np.finfo(np.float32).max:
            raise ValueError("attributes/style overflow the simplifier's float32 range")
        dest = np.zeros_like(idx)
        error = np.zeros(1, np.float32)
        locks = np.array([tuple(int(x) for x in p) in shared for p in v["pos"][:, :3]], dtype=np.uint8)
        def simplify(options, output, result_error):
            return _ATTRIBUTES(output.ctypes.data_as(_UINT_PTR), idx.ctypes.data_as(_UINT_PTR), len(idx),
                    pos.ctypes.data_as(_FLOAT_PTR), nv, pos.strides[0],
                    attributes.ctypes.data_as(_FLOAT_PTR), attributes.strides[0],
                    weights.ctypes.data_as(_FLOAT_PTR), len(weights), locks.ctypes.data_as(ctypes.POINTER(ctypes.c_ubyte)),
                    target * 3, style.error, options, result_error.ctypes.data_as(_FLOAT_PTR))
        count = simplify(mo.SIMPLIFY_ERROR_ABSOLUTE, dest, error)
        if count < 3 or count % 3 or count > ni or np.any(dest[:count] >= nv) or not np.isfinite(error).all():
            raise ValueError("meshoptimizer returned invalid character indices")
        tris = dest[:count].reshape(-1, 3)
        if style.faceted:
            # Flat face normals need independent vertices. Original positions,
            # UVs and four skin influences remain exact, including weapon meshes.
            pts = pos[tris]
            normals = np.cross(pts[:, 1] - pts[:, 0], pts[:, 2] - pts[:, 0])
            length = np.linalg.norm(normals, axis=1)
            # Some source meshes contain degenerate faces; remove those explicitly.
            keep = length > 1e-10
            tris, normals, length = tris[keep], normals[keep], length[keep]
            if not len(tris):
                raise ValueError(f"batch {batch_id}: no non-degenerate faces")
            normals /= length[:, None]
            # Converted indices already have runtime winding; align lighting normals
            # with the source normal convention, independently of GPU cull mode.
            source_normals = v["nrm"][tris, :3].astype(np.float32).sum(axis=1)
            normals[np.sum(normals * source_normals, axis=1) < 0] *= -1
            vv = v[tris.reshape(-1)].copy()
            vv["nrm"][:, :3] = np.repeat(np.clip(np.rint(normals * 127), -127, 127).astype(np.int8), 3, axis=0)
            ii = np.arange(len(vv), dtype=np.uint32)
        else:
            used, inverse = np.unique(tris.reshape(-1), return_inverse=True)
            vv, ii = v[used].copy(), inverse.astype(np.uint32)
        # DSA uses 16-bit indices. A conservative run can retain >21845 faces;
        # split such a faceted batch instead of overflowing its vertex count.
        max_indices = (0xFFFF // 3) * 3 if style.faceted else len(ii)
        for first in range(0, len(ii), max_indices):
            sub = ii[first:first + max_indices]
            if style.faceted:
                raw_v = vv[first:first + len(sub)]
                # Reuse vertices when their complete packed representation and
                # flat normals agree (coplanar faces), retaining hard edges.
                _unique, used, inverse = np.unique(raw_v.view(f"V{VERTEX.itemsize}"), return_index=True, return_inverse=True)
                out_v, out_i = raw_v[used], inverse.astype("<u2")
            else:
                out_v, out_i = vv, sub.astype("<u2")
            vertex_data.append(out_v.tobytes())
            index_data.append(out_i.tobytes())
            record = list(b)
            record[3], record[5] = len(out_v), len(out_i)
            records.append(record)
        stats.append({"batch": batch_id, "material": mat, "source_triangles": ni // 3,
                      "target_triangles": target, "triangles": len(tris),
                      "locked_seam_vertices": int(locks.sum()), "attribute_error": float(error[0])})
    records, blob, info[16] = _pack(records, vertex_data, index_data)
    result = rebuild(c, {"INFO": (F.CHAR_INFO.pack(*info), 1),
                         "SBAT": (b"".join(F.SKIN_BATCH.pack(*r) for r in records), len(records)),
                         "VDAT": (bytes(blob), 1)})
    errors = validate_character_bytes(result)["errors"]
    if errors:
        raise ValueError("invalid simplified DSA: " + "; ".join(errors))
    actual = sum(r[5] // 3 for r in records)
    return result, {"profile": asdict(style), "source_triangles": sum(b[5] // 3 for b in batches),
                    "triangles": actual, "target_met": actual <= style.triangles,
                    "source_vertices": sum(b[3] for b in original_batches), "vertices": sum(r[3] for r in records),
                    "source_batches": len(original_batches), "output_batches": len(records),
                    "source_geometry_bytes": source_geometry_bytes, "geometry_bytes": len(blob),
                    "batches": stats, "preserved_sections": [t for t in c.sections if t not in ("INFO", "SBAT", "VDAT")]}


def _resized_textures(c, src: Path, dst: Path, converter, limit: int) -> tuple[bytes, list]:
    if limit not in (64, 128):
        raise ValueError("PSX texture cap must be 64 or 128")
    table, report = [], []
    for row in c.section("TEXT", F.TEXTURE_ENTRY):
        name = row[0].split(b"\0")[0].decode("ascii")
        if not name or Path(name).name != name or "\\" in name:
            raise ValueError("unsafe texture name")
        if row[6] != F.TEX_DIFFUSE:
            # Reused by scene conversion: lightmaps and builtins retain their
            # exact source bytes, dimensions and colour precision.
            table.append(F.TEXTURE_ENTRY.pack(*row))
            report.append({"name": name, "source": list(row[1:3]), "size": list(row[1:3]), "unchanged_kind": row[6]})
            continue
        source = src / f"{name}.t3x"
        rgba, h = decode_mip0(source.read_bytes())
        # Existing textures smaller than the cap stay small; never invent detail.
        width, height = h["width"], h["height"]
        while max(width, height) > limit:
            width, height = max(8, width // 2), max(8, height // 2)
        result_row = list(row)
        variants = [(None, 24, False), ("psx15", 15, False), ("psx15d", 15, True),
                    ("psx12", 12, False), ("psx12d", 12, True)]
        for variant, depth, dither in variants:
            directory = dst / variant if variant else dst
            if (width, height) == (h["width"], h["height"]) and variant is None:
                # The immutable bundle was copied already.
                continue
            # Resize first so dither is applied on the final texture grid.
            from PIL import Image
            image = np.array(Image.fromarray(rgba).resize((width, height), Image.Resampling.LANCZOS))
            image = quantize(image, depth, dither)
            key = hashlib.sha256(source.read_bytes() + f"char-style-{VERSION}-{width}-{height}-{depth}-{dither}".encode()).hexdigest()
            job = T.TextureJob(name, row[6], width, height, h["format"] == F.GPU_ETC1A4,
                               h["mip_levels"] > 1, "medium", image, key)
            r = converter.convert_all([job], directory)[0]
            # At a changed resolution alpha must be resampled too. At unchanged
            # resolution preserve the original ETC1A4 alpha blocks in all mips.
            if (width, height) == (h["width"], h["height"]):
                p = directory / f"{name}.t3x"
                p.write_bytes(preserve_alpha(source.read_bytes(), p.read_bytes()))
            if variant is None:
                result_row[1:5] = (r.width, r.height, r.gpu_format, r.mip_levels)
                result_row[7] = r.gpu_bytes
        table.append(F.TEXTURE_ENTRY.pack(*result_row))
        report.append({"name": name, "source": [h["width"], h["height"]], "size": [width, height]})
    return b"".join(table), report


def build_character_bundle(source: Path, output: Path, tex3ds: Path, cache: Path,
                           models=("c0000", "c2500")) -> dict:
    """Build an isolated complete bundle; existing input/output trees are never overwritten."""
    source, output, cache = source.resolve(), output.resolve(), cache.resolve()
    if source == output or source in output.parents or output in source.parents or output.exists():
        raise ValueError("output must be new and isolated from source")
    if cache == source or source in cache.parents or cache == output or output in cache.parents:
        raise ValueError("cache must be outside source and output")
    if not models or len(set(models)) != len(models) or any(m not in PSX_MODELS for m in models):
        raise ValueError("select supported unique models: " + ", ".join(PSX_MODELS))
    selected = {}
    for model in models:
        paths = list(source.glob(f"maps/*/chars/{model}/{model}.dsa"))
        if not paths:
            raise ValueError(f"missing source model {model}")
        for p in paths:
            raw = p.read_bytes()
            converted, stats = simplify_character_bytes(raw, PSX_MODELS[model])
            selected[p.relative_to(source)] = (raw, converted, stats, PSX_MODELS[model])
    # Validate before copying; failure leaves no plausible partial asset bundle.
    shutil.copytree(source, output, symlinks=False)
    converter = T.Tex3dsConverter(tex3ds, cache, 1)
    report = {"version": VERSION, "style": "psx_characters", "models": {}}
    for rel, (raw, converted, stats, style) in selected.items():
        target = output / rel
        c = F.read_character(converted)
        textures, texture_report = _resized_textures(c, (source / rel).parent, target.parent, converter, style.texture_max)
        converted = rebuild(c, {"TEXT": (textures, len(texture_report))})
        errors = validate_character_bytes(converted, target.parent)["errors"]
        if errors:
            raise ValueError("PSX asset validation failed: " + "; ".join(errors))
        target.write_bytes(converted)
        stats.update(source_sha256=hashlib.sha256(raw).hexdigest(), sha256=hashlib.sha256(converted).hexdigest(), textures=texture_report)
        # TEXT is the only extra section changed during texture conversion.
        stats["preserved_sections"].remove("TEXT")
        report["models"][rel.as_posix()] = stats
    # Palette-only manifest from the input no longer describes the edited characters.
    # Keep its source identity explicitly instead of publishing stale hashes.
    old_manifest = output / "psx-manifest.json"
    if old_manifest.exists():
        report["source_palette_manifest_sha256"] = hashlib.sha256(old_manifest.read_bytes()).hexdigest()
        old_manifest.unlink()
    files = {p.relative_to(output).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
             for p in sorted(output.rglob("*")) if p.is_file()}
    report["files"] = files
    report["bundle_sha256"] = hashlib.sha256(json.dumps(files, sort_keys=True).encode()).hexdigest()
    (output / "character-style-manifest.json").write_text(json.dumps(report, indent=2, sort_keys=True) + "\n")
    return report

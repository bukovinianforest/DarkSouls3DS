"""Repair metadata from exact source MTDs; preserve geometry and texture bytes.

Older conversions incorrectly downgraded explicit alpha surfaces with RGB
diffuse textures. This adapter avoids re-converting the complete world for that
single material contract. Unknown/truncated MTD names remain unchanged.
"""
import struct
import zlib
import numpy as np
from . import formats as F
from .validate import validate_scene_bytes


def restore_source_alpha(data: bytes, definitions: dict):
    errors = validate_scene_bytes(data)['errors']
    if errors:
        raise ValueError(f'invalid scene: {errors[:3]}')
    scene = F.read_container(data, F.SCENE_MAGIC, F.SCENE_VERSION)
    out = bytearray(data)
    offset = scene.sections['MATL'][0]
    changes = []
    for index, old in enumerate(scene.section('MATL', F.MATERIAL)):
        name = old[-1].split(b'\0', 1)[0].decode('ascii')
        definition = definitions.get(name.lower(), {})
        if definition.get('g_BlendMode') != 2 or old[4] != F.BLEND_OPAQUE:
            continue
        new = list(old)
        new[4] = F.BLEND_ALPHA
        if new[6] != F.PASS_BACKGROUND:
            new[6] = F.PASS_TRANSPARENT
        F.MATERIAL.pack_into(out, offset + index * F.MATERIAL.size, *new)
        changes.append(dict(material=index, mtd=name, before_blend=old[4], after_blend=new[4],
                            before_pass=old[6], after_pass=new[6]))
    if changes:
        struct.pack_into('<I', out, 24, zlib.crc32(out[F.FILE_HEADER.size:scene.meta_end]) & 0xffffffff)
    errors = validate_scene_bytes(out)['errors']
    if errors:
        raise ValueError(f'invalid repaired scene: {errors[:3]}')
    return bytes(out), changes


# Source alpha tests (g_BlendMode 1) test diffuse.a * vertex.a: DSR pixel programs discard when
# AlphaTestBuffer.y >= gSMP_0.w * COLOR0.w and the Phn/Ivy/Wind vertex programs pass the mesh
# COLOR0.w (evidence: out/graphics-quality-20261203/evidence/dxbc-alpha-contract.txt).
# Blend2 vertex alpha is a layer weight, never opacity.
COLOR_ALPHA_BYTE = 15  # int16 position[4], int8 normal[4], ubyte4 colour: both vertex formats


def mesh_vertex_opacity(meshes) -> set:
    """Material indices whose placed meshes reference a vertex alpha that quantizes below 255.

    Every mesh sharing the material key counts, through both LOD triangle sets, using the
    writer's rounding (rint(alpha * 255)).
    """
    result = set()
    for mesh in meshes:
        if mesh.material in result:
            continue
        lods = [mesh.triangles] + ([mesh.triangles_lod1] if mesh.triangles_lod1 is not None else [])
        used = np.unique(np.concatenate([np.asarray(t, dtype=np.int64).reshape(-1) for t in lods]))
        if len(used) and (np.rint(np.asarray(mesh.colors)[used, 3] * 255.0) < 255).any():
            result.add(mesh.material)
    return result


def alpha_test_drawn_opaque(blend: int, material_type: int, diffuse_alpha: bool, vertex_opacity: bool) -> bool:
    """A source alpha test may be drawn opaque only when it has no opacity source at all."""
    if blend != F.BLEND_ALPHATEST or diffuse_alpha:
        return False
    return material_type == F.MAT_LIGHTMAP_BLEND2 or not vertex_opacity


def scene_vertex_opacity(data: bytes, materials: set) -> set:
    """Subset of `materials` whose batches (both LODs, every chunk) reference a vertex alpha < 255."""
    scene = F.read_container(data, F.SCENE_MAGIC, F.SCENE_VERSION)
    cells = scene.section('CELL', F.CELL)
    batches = scene.section('BTCH', F.BATCH)
    found = set()
    for chunk in scene.section('CHNK', F.CHUNK):
        cell = cells[chunk[16]]
        for lod, (first, count) in enumerate(((chunk[17], chunk[18]), (chunk[23], chunk[24]))):
            base = cell[3 + lod]
            for b in batches[first:first + count]:
                if b[0] not in materials or b[0] in found or not b[6]:
                    continue
                stride = F.VERTEX_STRIDE[b[1]]
                vertices = np.frombuffer(data, np.uint8, stride * b[4], base + b[3]).reshape(b[4], stride)
                indices = np.frombuffer(data, '<u2', b[6], base + b[5])
                if (vertices[indices, COLOR_ALPHA_BYTE] < 255).any():
                    found.add(b[0])
    return found


def restore_vertex_opacity_alpha_test(data: bytes, definitions: dict):
    """Older conversions drew source alpha tests opaque whenever the diffuse had no alpha, although
    the vertex alpha is an opacity source. Only the MATL blend byte (and metadata CRC) changes."""
    errors = validate_scene_bytes(data)['errors']
    if errors:
        raise ValueError(f'invalid scene: {errors[:3]}')
    scene = F.read_container(data, F.SCENE_MAGIC, F.SCENE_VERSION)
    mats = scene.section('MATL', F.MATERIAL)
    textures = scene.section('TEXT', F.TEXTURE_ENTRY)
    names = [m[-1].split(b'\0', 1)[0].decode('ascii') for m in mats]
    candidates = set()
    for i, m in enumerate(mats):
        source = definitions.get(names[i].lower(), {}).get('g_BlendMode')
        diffuse_alpha = m[0] != F.NO_TEXTURE and bool(textures[m[0]][5] & F.TEX_HAS_ALPHA)
        if source == 1 and m[4] == F.BLEND_OPAQUE and m[3] != F.MAT_LIGHTMAP_BLEND2 and not diffuse_alpha:
            candidates.add(i)
    out = bytearray(data)
    offset = scene.sections['MATL'][0]
    changes = []
    for index in sorted(scene_vertex_opacity(data, candidates)):
        old = mats[index]
        new = list(old)
        new[4] = F.BLEND_ALPHATEST
        F.MATERIAL.pack_into(out, offset + index * F.MATERIAL.size, *new)
        changes.append(dict(material=index, mtd=names[index], type=old[3], before_blend=old[4],
                            after_blend=new[4], pass_=old[6]))
    if changes:
        struct.pack_into('<I', out, 24, zlib.crc32(out[F.FILE_HEADER.size:scene.meta_end]) & 0xffffffff)
    errors = validate_scene_bytes(out)['errors']
    if errors:
        raise ValueError(f'invalid repaired scene: {errors[:3]}')
    return bytes(out), changes

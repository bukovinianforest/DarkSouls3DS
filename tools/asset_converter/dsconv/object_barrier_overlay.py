"""Append the two source Taurus object barriers to an immutable Burg DSC.

Uses the existing Havok/object tessellator, grid builder and BVH writer. Every
existing vertex, triangle, part and navmesh record is retained byte for byte.
No visual asset is read or converted. The caller creates the child dataset.
"""
from pathlib import Path
import argparse
import hashlib
import json
import numpy as np
from . import collision as C, formats as F, object_collision as OC
from .bvh import build_bvh
from .validate import validate_collision_bytes


def append_barriers(data: bytes, objects, grow: bool = False) -> bytes:
    """`grow`: the objects may stand beyond the bounds of the collision, which then follow them."""
    container = F.read_collision(data)
    original_parts = container.section('CPRT', F.COLL_PART)
    names = [r[0].split(b'\0')[0].decode('ascii') for r in original_parts]
    if len({o.name for o in objects}) != len(objects) or any(o.name in names for o in objects):
        raise ValueError('barrier already present or duplicate; inspect the actual parent binding')
    collision = C.CollisionData()
    collision.vertices = np.frombuffer(container.section('CVTX')[0], '<f4').reshape(-1, 3)
    records = np.frombuffer(container.section('CTRI')[0], dtype=[('v', '<u4', 3), ('part', '<u2'), ('mat', 'u1'), ('flags', 'u1')])
    collision.triangles, collision.tri_part = records['v'], records['part']
    collision.tri_material, collision.tri_flags = records['mat'], records['flags']
    collision.parts = [C.CollisionPart(names[i], list(r[1:5]), list(r[5:9]), r[9],
        np.array(r[10:13]), np.array(r[13:16]), r[16]) for i, r in enumerate(original_parts)]
    info = container.section('INFO', F.COLLISION_INFO)[0]
    collision.grid_cell = info[8]
    C.add_object_parts(collision, objects)
    origin, cell, nx, nz, offsets, indices = C.build_grid(collision)
    if not grow and list(origin) != list(info[6:8]) or not grow and (cell, nx, nz) != tuple(info[8:11]):
        raise ValueError('barriers expand the map grid; parent provenance requires investigation')
    lo, hi = collision.bounds
    if not grow and (list(lo) != list(info[:3]) or list(hi) != list(info[3:6])):
        raise ValueError('barriers expand source map bounds')
    extra = collision.triangles[len(records):]
    tris = np.zeros(len(extra), dtype=records.dtype)
    tris['v'] = extra
    tris['part'] = collision.tri_part[len(records):]
    tris['mat'] = collision.tri_material[len(records):]
    tris['flags'] = collision.tri_flags[len(records):]
    added_parts = b''.join(F.COLL_PART.pack(F.fixed_str(p.name, 16), *p.display_groups,
        *p.navmesh_groups, -1, *p.aabb_min, *p.aabb_max, p.flags) for p in collision.parts[len(original_parts):])
    replacements = {
        'INFO': (F.COLLISION_INFO.pack(*lo, *hi, *origin, cell, nx, nz, *info[11:]), 1),
        'CVTX': (collision.vertices.astype('<f4').tobytes(), len(collision.vertices)),
        'CTRI': (container.section('CTRI')[0]+tris.tobytes(), len(collision.triangles)),
        'CPRT': (container.section('CPRT')[0]+added_parts, len(collision.parts)),
        'GRDO': (offsets.astype('<u4').tobytes(), len(offsets)),
        'GRDI': (indices.astype('<u4').tobytes(), len(indices)),
    }
    writer = F.ContainerWriter(container.magic, container.version)
    for tag in container.sections:
        payload, count = replacements.get(tag, container.section(tag))
        writer.add_section(tag, payload, count)
    result = writer.build()
    validation = validate_collision_bytes(result)
    if validation['errors']:
        raise ValueError(validation['errors'])
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game-dir', type=Path, required=True)
    parser.add_argument('--parent-map-dir', type=Path, required=True)
    parser.add_argument('--out-map-dir', type=Path, required=True)
    parser.add_argument('--event', type=int, default=11010901, help='removal event of the barriers to append')
    args = parser.parse_args()
    from soulstruct.darksouls1r.maps import MSB
    names = frozenset(name for entity, name, model, event in OC.EVENT_BARRIERS if event == args.event)
    msb = MSB.from_path(args.game_dir/'map/MapStudio/m10_01_00_00.msb')
    objects, decisions = OC.load_object_collision(msb, args.game_dir/'obj', print, part_names=names)
    if len(objects) != 2 or {o.name for o in objects} != names:
        raise ValueError(f'required source object collision unavailable: {decisions}')
    parent = (args.parent_map_dir/'collision.dsc').read_bytes()
    result = append_barriers(parent, objects)
    bvh, stats = build_bvh(result)
    args.out_map_dir.mkdir(parents=True, exist_ok=False)
    (args.out_map_dir/'collision.dsc').write_bytes(result)
    (args.out_map_dir/'collision.bvh').write_bytes(bvh)
    report = dict(parent_sha256=hashlib.sha256(parent).hexdigest(),
        collision_sha256=hashlib.sha256(result).hexdigest(), bvh_sha256=hashlib.sha256(bvh).hexdigest(),
        disk_delta=len(result)-len(parent)+len(bvh)-(args.parent_map_dir/'collision.bvh').stat().st_size,
        decisions=decisions, bvh=stats)
    (args.out_map_dir/'conversion.json').write_text(json.dumps(report, indent=2)+'\n')
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()

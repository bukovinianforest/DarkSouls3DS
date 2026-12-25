"""Bind reviewed Burg map-physics parts to their original DSR L resources.

The original bundle used H resources for map collision. The reviewed tower
parts obstruct the original NVM staircase with foot-IK detail. RC3.1 also binds
h1110B1 (missing upper approach) and h1050B1 (unsupported doorway seam); h1042B1 is the doorway
to Sen's Fortress; h1120B1 (a wall by the first room) stands some 20 m from its place in the H bank, whose
own body transform this map's conversion leaves out. The game moves characters on L resources only (collision.load_collision). Replace complete
source parts; preserve every other surface, object binding and navigation byte.
This is an incremental converter, not a runtime collision override or shortcut.
"""
from pathlib import Path
import argparse
import hashlib
import json
import copy
import numpy as np
from .. import collision as C, formats as F
from ..bvh import write_bvh
from .sources import Sources

MAP = 'm10_01_00_00'
PARTS = frozenset(('h1042B1', 'h1050B1', 'h1110B1', 'h1118B1', 'h1119B1', 'h1120B1'))
RATIONALE = {
    'h1042B1': "L map physics carries the doorway floor to the bridge of Sen's Fortress (m15_00 h0001B0); H foot-IK bank leaves a 1.3 m hole there",
    'h1050B1': 'L map physics closes the original doorway floor seam to h1100B1; H foot-IK bank leaves the capsule centre unsupported',
    'h1110B1': 'L map physics restores NVM-supported upper corridor; H foot-IK bank omits it',
    'h1118B1': 'L map physics follows original tower NVM staircase; H foot-IK detail obstructs it',
    'h1119B1': 'L map physics follows original tower NVM landing; H foot-IK detail obstructs it',
    'h1120B1': 'L map physics holds the wall at its place; the H resource has a transform of its own and stands in the first room without it',
}
UPPER_SUPPORT = ((18.4096, 104.6891, -15.7348),
                 (17.7952, 104.2441, -15.7355), (15.5, 103.3, -15.7377))
TRI_DTYPE = np.dtype([('v', '<u4', 3), ('part', '<u2'), ('mat', 'u1'), ('flags', 'u1')])


def _read(blob: bytes):
    container = F.read_collision(blob)
    data = C.CollisionData()
    raw, _ = container.section('CVTX')
    data.vertices = np.frombuffer(raw, dtype='<f4').reshape(-1, 3)
    raw, _ = container.section('CTRI')
    tris = np.frombuffer(raw, dtype=TRI_DTYPE)
    data.triangles, data.tri_part = tris['v'], tris['part']
    data.tri_material, data.tri_flags = tris['mat'], tris['flags']
    data.grid_cell = container.section('INFO', F.COLLISION_INFO)[0][8]
    env = {}
    for p in container.section('CPRT', F.COLL_PART):
        name = p[0].split(b'\0', 1)[0].decode()
        if p[9] >= 0:
            env[int(p[9])] = int(p[9])  # already converted scene environment index
        data.parts.append(C.CollisionPart(name, list(p[1:5]), list(p[5:9]),
            int(p[9]) if p[9] >= 0 else None, np.array(p[10:13]), np.array(p[13:16]), int(p[16])))
    raw, _ = container.section('NVTX')
    data.nav_vertices = np.frombuffer(raw, dtype='<f4').reshape(-1, 3)
    data.nav_triangles = [(r[:3], r[3:6], r[6], r[7]) for r in container.section('NTRI', F.NAV_TRIANGLE)]
    return data, env, container


def _surface(data, part):
    selected = data.tri_part == part
    return (data.vertices[data.triangles[selected]], data.tri_material[selected], data.tri_flags[selected])


def _same_surface(left, li, right, ri):
    return all(np.array_equal(a, b) for a, b in zip(_surface(left, li), _surface(right, ri)))


def replace_reviewed_parts(original, replacement):
    """Use complete original L parts, keeping logical identities and all other surfaces."""
    names = [p.name for p in original.parts]
    if any(names.count(name) != 1 for name in PARTS):
        raise ValueError("reviewed input tower part missing or ambiguous")
    changed = C.CollisionData()
    changed.grid_cell = original.grid_cell
    changed.nav_vertices, changed.nav_triangles = original.nav_vertices, original.nav_triangles
    vertices, triangles, parts, materials, flags = [], [], [], [], []
    vbase = 0
    ownership = []
    for pi, metadata in enumerate(original.parts):
        metadata = copy.copy(metadata)  # never mutate the borrowed input's bounds
        donor, di = original, pi
        if metadata.name in PARTS:
            donor = replacement
            di = next(i for i, p in enumerate(donor.parts) if p.name == metadata.name)
        selected = donor.tri_part == di
        source_triangles = donor.triangles[selected]
        used = np.unique(source_triangles.reshape(-1))
        v = donor.vertices[used].copy()
        t = np.searchsorted(used, source_triangles).astype(np.uint32)
        vertices.append(v)
        triangles.append(t + vbase)
        parts.append(np.full(len(t), pi, np.uint16))
        materials.append(donor.tri_material[selected].copy())
        flags.append(donor.tri_flags[selected].copy())
        vbase += len(v)
        if metadata.name in PARTS:
            metadata.aabb_min, metadata.aabb_max = v.min(axis=0), v.max(axis=0)
        changed.parts.append(metadata)
        ownership.append(dict(part=metadata.name, source_bank='l' if metadata.name in PARTS else 'unchanged input',
                              triangles=len(t), vertices=len(v), manual_triangle_removals=0,
                              rationale=RATIONALE.get(metadata.name)))
    changed.vertices, changed.triangles = np.concatenate(vertices), np.concatenate(triangles)
    changed.tri_part, changed.tri_material, changed.tri_flags = np.concatenate(parts), np.concatenate(materials), np.concatenate(flags)
    for pi, metadata in enumerate(changed.parts):
        donor, di = original, pi
        if metadata.name in PARTS:
            donor = replacement
            di = next(i for i, p in enumerate(donor.parts) if p.name == metadata.name)
        if not _same_surface(changed, pi, donor, di):
            raise ValueError(f'{metadata.name}: surface ownership preservation failed')
    return changed, ownership


def rebind(game: Path, baseline: Path, output: Path):
    from soulstruct.darksouls1r.maps import MSB
    if output.resolve() == baseline.parent.resolve():
        raise ValueError('refusing to overwrite the accepted baseline bundle')
    source = Sources.open(game)
    msb = MSB.from_path(source.path(f'map/MapStudio/{MAP}.msb'))
    bindings = [p for p in msb.collisions if p.name in PARTS]
    if {p.name for p in bindings} != PARTS or any(p.hit_filter_id != 8 for p in bindings):
        raise ValueError('reviewed tower map-physics identities/filters changed')
    banks = {}
    for bank in ('h', 'l'):
        bhd = source.path(f'map/{MAP}/{bank}10_01_00_00.hkxbhd')
        source.path(f'map/{MAP}/{bank}10_01_00_00.hkxbdt')
        banks[bank] = C.load_collision(msb, bhd, source_bank=bank, part_names=PARTS)
        if banks[bank].missing_models or len(banks[bank].parts) != len(PARTS):
            raise ValueError(f'missing original {bank} collision resources')
    original_blob = baseline.read_bytes()
    original, env, original_container = _read(original_blob)
    names = [p.name for p in original.parts]
    if any(names.count(name) != 1 for name in PARTS):
        raise ValueError('baseline tower part binding missing or ambiguous')
    input_banks = {}
    for name in PARTS:
        pi = names.index(name)
        matched = [bank for bank, data in banks.items()
                   if _same_surface(original, pi, data, next(i for i,p in enumerate(data.parts) if p.name == name))]
        if original.parts[pi].flags or not matched:
            raise ValueError(f'{name}: baseline differs from reviewed original H geometry')
        input_banks[name] = matched

    changed, ownership = replace_reviewed_parts(original, banks['l'])
    output.mkdir(parents=True, exist_ok=False)
    stats = C.write_collision(changed, env, output/'collision.dsc')
    stats['bvh'] = write_bvh(output/'collision.dsc')
    result = F.read_collision((output/'collision.dsc').read_bytes())
    for tag in ('NVTX', 'NTRI'):
        if result.section(tag) != original_container.section(tag):
            raise ValueError(f'{tag}: navigation bytes changed')
    before_parts = original_container.section('CPRT', F.COLL_PART)
    after_parts = result.section('CPRT', F.COLL_PART)
    for index, metadata in enumerate(changed.parts):
        if metadata.name not in PARTS and before_parts[index] != after_parts[index]:
            raise ValueError(f'{metadata.name}: unrelated part metadata changed')
    report = dict(map=MAP, parts=sorted(PARTS), source_manifest=source.manifest(),
                  baseline_sha256=hashlib.sha256(original_blob).hexdigest(),
                  output_sha256={name:hashlib.sha256((output/name).read_bytes()).hexdigest()
                                 for name in ('collision.dsc', 'collision.bvh')},
                  navigation_bytes_unchanged=True, other_surfaces_and_objects_unchanged=True,
                  manual_triangle_removals=0, ownership=ownership, stats=stats)
    report['original_source_banks'] = input_banks
    (output/'conversion-provenance.json').write_text(json.dumps(report, indent=2)+'\n')
    return report


def bind_pipeline_parts(msb, collision, low_path):
    """Reviewed map-only binding; unavailable L resources never fall back to H."""
    bound = [p for p in msb.collisions if p.name in PARTS]
    if {p.name for p in bound} != PARTS or any(p.hit_filter_id != 8 for p in bound):
        raise ValueError('reviewed tower MSB identities/filters changed')
    if low_path is None:
        raise ValueError('Burg tower requires original L map-physics resources')
    replacement = C.load_collision(msb, low_path, source_bank='l', part_names=PARTS)
    if replacement.missing_models or {p.name for p in replacement.parts} != PARTS:
        raise ValueError('missing original L tower map-physics resources')
    result, ownership = replace_reviewed_parts(collision, replacement)
    return result, [row for row in ownership if row['part'] in PARTS]


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--game', type=Path, required=True)
    p.add_argument('--baseline-dsc', type=Path, required=True)
    p.add_argument('--out', type=Path, required=True)
    a = p.parse_args()
    result = rebind(a.game, a.baseline_dsc, a.out)
    print(json.dumps({k:result[k] for k in ('map', 'parts', 'output_sha256', 'stats')}, indent=2))


if __name__ == '__main__':
    main()

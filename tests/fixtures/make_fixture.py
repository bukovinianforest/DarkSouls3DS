#!/usr/bin/env python3
"""Build a tiny synthetic scene.dsm + collision.dsc for infrastructure tests.

Test infrastructure only: it exercises the real converter writer (geometry.build_cells,
pipeline.write_scene, collision.write_collision) without game files. It is never used as a
substitute for converted Dark Souls data.

    python tests/fixtures/make_fixture.py OUT_DIR
"""
from __future__ import annotations

import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "asset_converter"))

from dsconv import collision as C  # noqa: E402
from dsconv.bvh import write_bvh  # noqa: E402
from dsconv import formats as F  # noqa: E402
from dsconv import geometry as G  # noqa: E402
from dsconv import textures as T  # noqa: E402
from dsconv.pipeline import write_scene  # noqa: E402


def box_mesh(center, size, material, part, draw_groups, vf=F.VF_LIGHTMAP, category=F.CAT_MAP_PIECE):
    v, n, c, t = G.make_marker_mesh(np.array(center, np.float32), size, (200, 180, 160))
    uv = [np.column_stack([v[:, 0], v[:, 2]]).astype(np.float32) * 0.5,
          np.column_stack([v[:, 0], v[:, 1]]).astype(np.float32) * 0.1,
          np.column_stack([v[:, 2], v[:, 1]]).astype(np.float32) * 0.5]
    return G.WorldMesh(v, n, c, uv, t.astype(np.int64), material, vf, part, category, draw_groups, None)


def build(out: Path) -> dict:
    out.mkdir(parents=True, exist_ok=True)
    tex = [T.TextureResult("wall", "wall", 64, 64, F.GPU_ETC1, 4, False, F.TEX_DIFFUSE, 2720, False),
           T.TextureResult("lm", "lm", 32, 32, F.GPU_ETC1, 3, False, F.TEX_LIGHTMAP, 680, False),
           T.TextureResult("moss", "moss", 64, 64, F.GPU_ETC1, 4, False, F.TEX_DIFFUSE, 2720, False)]
    materials = [
        (0, 1, F.NO_TEXTURE, F.MAT_LIGHTMAP, F.BLEND_OPAQUE, 0, F.PASS_OPAQUE, 1.0, "fixture_lm"),
        (0, 1, 2, F.MAT_LIGHTMAP_BLEND2, F.BLEND_OPAQUE, 0, F.PASS_OPAQUE, 1.0, "fixture_blend"),
        (2, F.NO_TEXTURE, F.NO_TEXTURE, F.MAT_UNLIT, F.BLEND_OPAQUE, 1, F.PASS_BACKGROUND, 1.0, "fixture_sky"),
    ]
    g_a = [1, 0, 0, 0]
    g_b = [2, 0, 0, 0]
    meshes = [
        box_mesh((0, 0, 0), (8, 0.5, 8), 0, 0, g_a),            # floor of room A
        box_mesh((0, 0.5, -4), (8, 3, 0.4), 0, 0, g_a),         # back wall A
        box_mesh((40, 0, 0), (8, 0.5, 8), 1, 1, g_b, F.VF_BLEND2),  # room B (two-layer material), other cell
        box_mesh((0, 0, -60), (20, 10, 1), 2, 2, g_a, category=F.CAT_BACKGROUND),
    ]
    for m in meshes:  # far LOD: drop every other triangle so LOD1 differs from LOD0
        m.triangles_lod1 = m.triangles[::2].copy()
    cells = G.build_cells(meshes, 16.0)

    coll = C.CollisionData()
    # floor (y=0.5) for room A and B + a ramp, walkable; one wall
    verts = np.array([[-4, 0.5, -4], [4, 0.5, -4], [4, 0.5, 4], [-4, 0.5, 4],
                      [36, 0.5, -4], [44, 0.5, -4], [44, 0.5, 4], [36, 0.5, 4],
                      [-4, 0.5, -4], [4, 0.5, -4], [4, 3.5, -4], [-4, 3.5, -4]], np.float32)
    tris = np.array([[0, 2, 1], [0, 3, 2], [4, 6, 5], [4, 7, 6], [8, 9, 10], [8, 10, 11]], np.uint32)
    coll.vertices = verts
    coll.triangles = tris
    coll.tri_part = np.array([0, 0, 1, 1, 0, 0], np.uint16)
    coll.tri_material = np.array([2, 2, 3, 3, 2, 2], np.uint8)
    a, b, c = (verts[tris[:, i]] for i in range(3))
    nrm = np.cross(b - a, c - a)
    nrm /= np.linalg.norm(nrm, axis=1, keepdims=True)
    coll.tri_flags = (nrm[:, 1] >= C.WALKABLE_COS).astype(np.uint8)
    coll.parts = [C.CollisionPart("h0000B0", g_a, [0] * 4, 10, verts[:4].min(0), verts[:4].max(0)),
                  C.CollisionPart("h0001B0", g_b, [0] * 4, 20, verts[4:8].min(0), verts[4:8].max(0))]
    coll.nav_vertices = verts[:4].copy()
    coll.nav_triangles = [((0, 2, 1), (1, -1, -1), 1, 0), ((0, 3, 2), (0, -1, -1), 1, 0)]

    env_ids = [10, 20]
    env_list = [np.array([[0, 0.2, 0, 0.3]] * 3), np.array([[0.1, 0.1, 0.1, 0.4]] * 3)]
    parts = [("m0000B0", F.PART_MAP_PIECE, (0, 0, 0), (0, 0, 0), -1),
             ("m0001B0", F.PART_MAP_PIECE, (40, 0, 0), (0, 0, 0), -1),
             ("m9000B0", F.PART_MAP_PIECE, (0, 0, -60), (0, 0, 0), -1)]
    entities = [("c0000_0000", F.ENT_PLAYER_START, np.array([0.0, 0.75, 0.0]), 0.0, -1, "")]
    stats = write_scene(out / "scene.dsm", "m99_00_00_00", "fixture", cells, materials, tex, env_ids, env_list,
                        parts, entities, coll, 16.0, 36, (0.4, 0.4, 0.45), 20.0)
    cstats = C.write_collision(coll, {10: 0, 20: 1}, out / "collision.dsc")
    cstats["bvh"] = write_bvh(out / "collision.dsc")
    return {"scene": stats, "collision": cstats}


if __name__ == "__main__":
    if len(sys.argv) > 2 or (len(sys.argv) == 2 and sys.argv[1].startswith("-")):
        # an option is not an output folder (`make_fixture.py --help` wrote a fixture into ./--help/)
        print(f"usage: {sys.argv[0]} [output_dir]  (default build/fixture)", file=sys.stderr)
        sys.exit(2)
    print(build(Path(sys.argv[1] if len(sys.argv) > 1 else "build/fixture")))

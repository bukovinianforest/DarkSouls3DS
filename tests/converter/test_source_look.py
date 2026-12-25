"""The game's surface light (dsconv/source_look.py) and its lightmaps (dsconv/lightmap_bake.py).

The expected numbers were calculated apart from the module, from the disassembled shader and the constants of the
executable (docs/LIGHTING_ARCHITECTURE.md, "The game's formula")."""
import re

import numpy as np
import pytest

from conftest import ROOT
from dsconv import bc6h, collision as C, coords, formats as F, lighting_converter as LC, source_look as S
from dsconv import geometry as G
from dsconv.flver_import import MeshData, ModelData
from dsconv.lightmap_bake import LOOKUP_SIZE, FloorTones, LightmapBake, rasterise, spread
from dsconv.materials import BLACK_LIGHTMAP, MaterialKey, MeshMaterialInfo

DARKROOT = dict(RayleighCoefficient=10, MieCoefficient=0.15, ScatteringDirection=0.6, DistanceMultiplier=300,
                ScatteringCoefficient=78, SurfaceReflectanceRed=245, SurfaceReflectanceGreen=255,
                SurfaceReflectanceBlue=245, SurfaceReflectanceAlpha=150, LightRed=100, LightGreen=100, LightBlue=130,
                LightAlpha=620, LightRotationX=30, LightRotationY=0)


def constant_cube(*rgb):
    return S.Cube([np.broadcast_to(np.array(rgb, np.float32), (4, 4, 3))] * 6)


def look(cube=(0.1, 0.2, 0.3), scatter=None, **light):
    src = LC.SourceLighting()
    row = dict(top=np.full(3, 0.4), bottom=np.full(3, 0.2), env_mul=2 * np.array([1.0, 0.8, 0.6]), env_tex=0)
    for i, extra in enumerate((light, dict(env_mul=np.full(3, 4.0)))):
        src.lights[i] = LC.LightRow(i, "", [], **{**row, **extra})
    src.tonemaps[0] = dict(gray_key=0.14, min_adapted=0.13, max_adapted=0.13)
    src.scatters[0] = S.CLEAR if scatter is None else scatter
    return S.Look(src, {0: constant_cube(*cube)})


# ------------------------------------------------------------------------------------------- the formula

def test_tone_curve_against_hand_calculation():
    shown = look().display(np.array([0.18, 1.0]) ** (1 / 2.2), 0)
    assert shown == pytest.approx([0.30716479511622075, 0.6841359893746545], abs=1e-9)
    src = look()
    src.source.tonemaps[3] = dict(gray_key=0.2, min_adapted=0.045, max_adapted=0.2)
    assert src.display(np.array([0.05]) ** (1 / 2.2), 3) == pytest.approx([0.3298316949677074], abs=1e-9)
    src.luminance[3] = 0.1  # the eye adapts between the row's limits
    assert src.exposure(3) == pytest.approx(0.2 / 0.1001)
    src.luminance[3] = 9.0
    assert src.exposure(3) == pytest.approx(0.2 / 0.2001)


@pytest.mark.parametrize("z,cos,through,added", [
    (0.0, 0.0, [1.344118, 1.39, 1.344118], [0, 0, 0]),
    (22.5, 0.0, [0.744273, 0.553167, 0.309177], [0.061933, 0.082642, 0.137594]),
    (22.5, 1.0, [0.744273, 0.553167, 0.309177], [0.172911, 0.217194, 0.33719]),
    (22.5, -1.0, [0.744273, 0.553167, 0.309177], [0.111047, 0.151717, 0.258984]),
])
def test_scattering_against_hand_calculation(z, cos, through, added):
    t, l = S.scatter_from_fields(DARKROOT.__getitem__).through(z, cos)
    assert t == pytest.approx(through, abs=1e-6)
    assert l == pytest.approx(added, abs=1e-6)


def test_scattering_direction_is_the_light_banks_convention():
    for rx, ry in ((90, 0), (0, 0), (0, 90), (35, -120)):
        row = S.scatter_from_fields({**DARKROOT, "LightRotationX": rx, "LightRotationY": ry}.__getitem__)
        assert row.towards_light == pytest.approx(LC.direction_to_light(rx, ry), abs=1e-12)


def test_surface_colour_against_hand_calculation():
    up_side_down = np.array([[0.0, 1, 0], [1, 0, 0], [0, -1, 0]])
    got = look().colour(0, up_side_down, S.MATTE, np.full(3, 0.5), np.full(3, 0.5))
    assert got == pytest.approx(np.array([[0.028078, 0.032616, 0.027574], [0.025016, 0.029554, 0.024512],
                                          [0.021954, 0.026492, 0.02145]]), abs=1e-6)
    # No lightmap: the environment comes undimmed, 1 / (1.5 * 0.5^2) of what the texel let through.
    hemisphere = look().hemisphere(0, up_side_down) * 0.18 * 0.5 ** 2.2
    bare = look().colour(0, up_side_down, S.MATTE, None, np.full(3, 0.5))
    assert (bare - hemisphere) * 0.375 == pytest.approx(got - hemisphere)


def test_characters_take_the_numbered_cube_once_not_three_times():
    n = np.array([[0.0, 1, 0]])
    here = look()
    area = here.colour(0, n) - 0.18 * here.hemisphere(0, n)
    own = here.colour(0, n, numbered=(constant_cube(0.1, 0.2, 0.3), None)) - 0.18 * here.hemisphere(0, n)
    assert own * 3 == pytest.approx(area)


def test_cube_faces_and_hemisphere_follow_runtime_axes():
    faces = [np.full((2, 2, 3), float(i)) for i in range(6)]                       # +X -X +Y -Y +Z -Z, game space
    directions = np.array([[1, 0, 0], [-1, 0, 0], [0, 1, 0], [0, -1, 0], [0, 0, -1], [0, 0, 1]], float)
    assert S.Cube(faces).at(directions)[:, 0].tolist() == [0, 1, 2, 3, 4, 5]
    texels = S.cube_directions(8)
    picture = S.Cube(texels.reshape(6, 8, 8, 3))
    assert picture.at(texels) == pytest.approx(texels, abs=1e-6)


def test_mirror_averages_the_split_sum_over_the_views():
    flat = S.Mirror([constant_cube(0.5, 1.0, 2.0)] * 5, np.broadcast_to([0.6, 0.1], (16, 16, 2)))
    scaled, constant = flat.split(0.42, np.array([[0.0, 1, 0], [0.6, 0, 0.8]]))
    assert scaled == pytest.approx(np.array([[0.3, 0.6, 1.2]] * 2)) and constant == pytest.approx(scaled / 6)
    here = look(spec_mul=np.full(3, 1.5), spec_tex=7)
    here.mirrors[7] = flat
    wet = S.Surface(np.full(3, 0.18), mirror=np.full(3, 0.04), roughness=0.42)
    n = np.array([[0.0, 1, 0]])
    extra = here.colour(0, n, wet, np.full(3, 0.5)) - here.colour(0, n, S.MATTE, np.full(3, 0.5))
    # 3 * specular colour ^2.2 * cube * (F0 * 0.6 + 0.1) * 1.5 * lightmap^2
    assert extra[0] == pytest.approx(3 * 1.5 ** 2.2 * np.array([0.5, 1, 2]) * (0.04 * 0.6 + 0.1) * 1.5 * 0.25)


def test_surface_from_textures():
    texels = np.zeros((4, 4, 4), np.uint8)
    texels[..., :3], texels[..., 3] = 128, 255
    texels[0, 0] = (255, 255, 255, 0)                          # cut away: not part of the colour
    specular = np.full((4, 4, 4), 255, np.uint8)
    specular[..., :3] = (128, 0, 51)                           # roughness, metalness, reflectance / 0.2
    grey = (128 / 255) ** 2.2
    s = S.surface_from(texels, specular)
    assert s.albedo == pytest.approx([grey] * 3) and s.mirror == pytest.approx([0.04] * 3)
    assert (s.scatter, s.occlusion, s.glow, s.roughness) == pytest.approx((1, 1, 0, 128 / 255))
    specular[..., 1] = 255
    metal = S.surface_from(texels, specular, metal_gain=1 / 0.6)     # its colour takes the specular factor
    assert metal.scatter == 0 and metal.mirror == pytest.approx([grey / 0.6 ** 2.2] * 3)
    specular[:, :, 1] = np.array([0, 0, 255, 255])                 # half the texture: neither value is of the mean
    half = S.surface_from(texels[1:], specular[1:], metal_gain=1 / 0.6)
    assert half.scatter == pytest.approx(0.5) and half.mirror == pytest.approx([0.02 + grey / 0.6 ** 2.2 / 2] * 3)
    specular[..., 1] = 255
    other = S.surface_from(texels, specular, workflow=1)       # colour = reflectance, alpha = roughness
    assert other.mirror == pytest.approx([grey, 1, 0.2 ** 2.2]) and other.roughness == 1 and other.scatter == 1
    assert not S.surface_from(texels, None).mirror.any()


# -------------------------------------------------------------------------------------------------- BC6H

def test_bc6h_agrees_with_the_library_below_one_and_keeps_what_is_above():
    import texture2ddecoder as t2d
    data = np.random.default_rng(3).integers(0, 256, 16 * 1024, dtype=np.uint8).tobytes()
    ours = bc6h.decode(data, 128, 128)
    theirs = np.frombuffer(t2d.decode_bc6(data, 128, 128), np.uint8).reshape(128, 128, 4)[..., [2, 1, 0]]
    same = np.abs(np.clip(np.nan_to_num(ours, nan=1, posinf=1), 0, 1) * 255 - theirs) <= 1
    # The library takes an endpoint of 1 << (bits - 1) for the largest one, which the format does not say.
    assert same.reshape(32, 4, 32, 4, 3).all((1, 3, 4)).mean() > 0.97
    assert ours.max() > 1000


def test_bc6h_block_of_one_colour():
    # Mode 00011: 10-bit endpoints, one subset; both endpoints the same.
    value = 480
    block = 0b00011 | value << 5 | value << 15 | value << 25 | value << 35 | value << 45 | value << 55
    half = np.array([(((value << 16) + 0x8000) >> 10) * 31 >> 6], np.uint16).view(np.float16)[0]
    assert (bc6h.decode_block(block.to_bytes(16, "little")).view(np.float16) == half).all()
    assert 0.5 < half < 1.0


# --------------------------------------------------------------------------------------------- lightmaps

def test_rasterise_interpolates_wraps_and_keeps_borders():
    uv = np.array([[0, 0], [1, 0], [1, 0.5], [0, 0.5]], float)
    tris = np.array([[0, 1, 2], [0, 2, 3]])
    out = rasterise(uv, tris, uv[:, :1], 16, 16)
    assert (out[:8, :, 1] > 0).all() and (out[9:15, :, 1] == 0).all()       # the lower half stays empty
    assert out[2:6, :, 0] / out[2:6, :, 1] == pytest.approx(np.tile((np.arange(16) + 0.5) / 16, (4, 1)), abs=1e-3)
    moved = rasterise(uv + [3, -2], tris, uv[:, :1], 16, 16)
    assert moved == pytest.approx(out)
    thin = np.array([[0.1, 0.1], [0.9, 0.1], [0.9, 0.1001]])
    sliver = rasterise(thin, np.array([[0, 1, 2]]), np.ones((3, 1)), 16, 16)
    assert (sliver[1, 2:14, 1] > 0).all()
    assert rasterise(np.array([[np.nan, 0], [1, 0], [1, 1]]), np.array([[0, 1, 2]]), np.ones((3, 1)), 8, 8).sum() == 0


def test_spread_fills_from_neighbours_then_with_the_mean():
    image, known = np.zeros((32, 32, 3)), np.zeros((32, 32), bool)
    image[4, 4], image[4, 5], known[4, 4:6] = 1.0, 3.0, True
    out = spread(image, known, rings=2)
    assert out[4, 3, 0] == 1 and out[4, 6, 0] == 3 and out[20, 20, 0] == 2


def wall(lightmap="wall_lit", diffuse="wall", normal=(0, 0, 1), vertex=0.5, uv=((0, 0), (1, 0), (1, 1), (0, 1))):
    """A square metre facing `normal` (game space) that fills its lightmap."""
    n = np.array(normal, np.float32)
    side = np.cross(n, [0, 1, 0]) if abs(n[1]) < 0.9 else np.array([1.0, 0, 0])
    corners = np.array([[0, 0], [1, 0], [1, 1], [0, 1]], float)
    positions = (corners[:, :1] * side + corners[:, 1:] * np.cross(side, n)).astype(np.float32)
    kind = F.MAT_LIGHTMAP_BLEND2 if lightmap == BLACK_LIGHTMAP else F.MAT_LIGHTMAP if lightmap else F.MAT_LIT
    key = MaterialKey(kind, F.BLEND_OPAQUE, 0, F.PASS_OPAQUE, diffuse, lightmap, "", "m.mtd")
    uv = np.array(uv, np.float32)
    mesh = MeshData(positions, np.tile(n, (4, 1)), np.full((4, 4), vertex, np.float32), uv, uv.copy(), uv,
                    np.array([[0, 1, 2], [0, 2, 3]], np.uint32), MeshMaterialInfo(key), 0)
    return ModelData(f"m{lightmap}", [mesh])


def baked(models, rows, here, strength=1.0, texel=128, albedo=(0.2, 0.15, 0.1)):
    surface = S.Surface(np.array(albedo), mirror=np.zeros(3))
    picture = np.full((16, 16, 4), texel, np.uint8)
    picture[8:] = texel // 2
    bake = LightmapBake(here, strength, lambda mesh: surface, lambda name: picture)
    instances = [G.Instance(i, F.CAT_MAP_PIECE, m, np.eye(3), np.zeros(3), [1]) for i, m in enumerate(models)]
    return bake, bake.prepare(instances, rows), surface, picture


def drawn(bake, inst, row, column, vertex=0.5):
    """The port's combiner without the texture: (lightmap + vertex colour * ambient(N)) * 2."""
    mesh = inst.model.meshes[0]
    n = coords.to_runtime_normals(mesh.normals[:1].astype(float), inst.linear)
    ambient = np.maximum(n @ bake.ambient[:, :3].T + bake.ambient[:, 3], 0)[0]
    return 2 * (bake.image(mesh.material.key.lightmap)[row, column, :3] / 255 + vertex * ambient)


@pytest.mark.parametrize("normal", [(0, 0, 1), (0, 1, 0), (0.6, -0.8, 0)])
@pytest.mark.parametrize("texel,albedo", [(128, (0.2, 0.15, 0.1)), (20, (0.03, 0.03, 0.02))])
def test_baked_wall_shows_the_formula(normal, texel, albedo):
    here = look(scatter=S.scatter_from_fields(DARKROOT.__getitem__))
    bake, (inst,), surface, picture = baked([wall(normal=normal)], [(0, 0, 0)], here, 1.0, texel, albedo)
    n = np.array([normal], float) * (1, 1, -1)
    for row in (3, 12):                                                             # the bright and the dark half
        colour = here.colour(0, n, surface, picture[row, 5, :3] / 255, np.full(3, 0.5))
        assert drawn(bake, inst, row, 5) == pytest.approx(here.factor(colour, 0, 0, surface)[0], abs=1.5 / 255)
    assert bake.ambient[:, 3].min() > 0.005  # the hemisphere light is in the ambient, not in the lightmap


def test_dark_materials_are_not_lifted_by_the_ambient_of_bright_ones():
    here = look()
    surfaces = {"soot": S.Surface(np.full(3, 0.012)), "plaster": S.Surface(np.full(3, 0.6))}
    night = np.full((16, 16, 4), 6, np.uint8)
    night[8:] = 0
    bake = LightmapBake(here, 1.0, lambda mesh: surfaces[mesh.material.key.diffuse], lambda name: night)
    instances = [G.Instance(0, F.CAT_MAP_PIECE, wall(f"{name}_lit", name), np.eye(3), np.zeros(3), [1])
                 for name in surfaces]
    for inst, surface in zip(bake.prepare(instances, [(0, 0, 0)] * 2), surfaces.values()):
        colour = here.colour(0, np.array([[0.0, 0, -1]]), surface, night[12, 5, :3] / 255, np.full(3, 0.5))
        assert drawn(bake, inst, 12, 5) == pytest.approx(here.factor(colour, 0, 0, surface)[0], abs=1.5 / 255)


def test_strength_goes_from_the_old_lightmap_to_the_formula():
    images = {s: baked([wall()], [(0, 0, 0)], look(), s)[0].image("wall_lit")[3, 5, 0] for s in (1e-9, 0.5, 1.0)}
    assert images[1e-9] == 64                                                       # 128 / 2, as before
    assert images[0.5] == pytest.approx((images[1e-9] + images[1.0]) / 2, abs=1)


def test_parts_with_other_light_rows_get_their_own_copy():
    models = [wall(), wall(), wall()]
    bake, out, surface, _ = baked(models, [(0, 0, 0), (1, 0, 0), (0, 0, 0)], look())
    names = [i.model.meshes[0].material.key.lightmap for i in out]
    assert names[0] == names[2] == "wall_lit" and names[1] == "wall_lit_k1"         # the larger area keeps the name
    assert bake.source(names[1]) == "wall_lit" and bake.source("other") == "other"
    assert models[1].meshes[0].material.key.lightmap == "wall_lit"                  # the source model is untouched
    assert drawn(bake, out[1], 3, 5)[2] > drawn(bake, out[0], 3, 5)[2]


def test_no_lightmap_becomes_a_table_of_light_by_normal():
    here = look()
    here.cubes[0] = S.Cube(0.2 + 0.15 * S.cube_directions(8)[:, [0]].reshape(6, 8, 8, 1) * np.ones(3))
    normals = [(0, 0, 1), (1, 0, 0), (-1, 0, 0), (0, 1, 0), (0, -1, 0), (0.6, 0.8, 0)]
    bake, out, surface, _ = baked([wall(BLACK_LIGHTMAP, normal=n) for n in normals], [(0, 0, 0)] * 6, here)
    name = out[0].model.meshes[0].material.key.lightmap
    assert name.startswith("lit_none") and bake.is_table(name) and bake.source(name) == ""
    for normal, inst in zip(normals, out):
        uv = inst.model.meshes[0].uv1[0]
        column, row = (int(v * LOOKUP_SIZE) for v in uv)
        n = np.array([normal], float) * (1, 1, -1)
        want = here.factor(here.colour(0, n, surface), 0, 0, surface)[0]
        assert drawn(bake, inst, row, column, vertex=1.0) == pytest.approx(want, rel=0.06)


def test_unlit_and_lit_materials_keep_their_keys_and_count_for_the_eye():
    lit = wall("")
    sky = wall("")
    sky.meshes[0].material.key = MaterialKey(F.MAT_UNLIT, 0, 0, 0, "sky", "", "", "sky.mtd")
    here = look()
    bake, out, surface, _ = baked([lit, sky], [(0, 0, 0), (0, 0, 0)], here)
    assert [i.model.meshes[0].material.key for i in out] == [lit.meshes[0].material.key, sky.meshes[0].material.key]
    n = np.array([[0.0, 0, -1]])
    shown = here.colour(0, n, surface, None, np.full(3, 0.5)) @ S.LUMINANCE
    assert here.luminance[0] == pytest.approx(float(shown[0]))
    assert bake.record().surface.albedo == pytest.approx(surface.albedo)


def test_far_scenery_does_not_count_for_the_eye():
    def at(x, surface_name):
        return G.Instance(0, F.CAT_MAP_PIECE, wall("", surface_name), 1000 * np.eye(3), np.array([x, 0.0, 0]), [1])

    def luminance(instances, places):
        here = look()
        surfaces = {"wall": S.Surface(np.full(3, 0.1)), "sky": S.Surface(np.full(3, 0.1), glow=10.0)}
        bake = LightmapBake(here, 1.0, lambda mesh: surfaces[mesh.material.key.diffuse], lambda name: None, places)
        bake.prepare(instances, [(0, 0, 0)] * len(instances))
        return here.luminance[0], bake.record().surface.glow

    near = G.Instance(0, F.CAT_MAP_PIECE, wall(""), np.eye(3), np.zeros(3), [1])
    alone = luminance([near], np.array([[5.0, 0, 0]]))
    assert luminance([near, at(5000.0, "sky")], np.array([[5.0, 0, 0]])) == pytest.approx(alone)
    assert luminance([near, at(5000.0, "sky")], np.zeros((0, 3)))[1] > 5             # nobody placed: all of it counts
    assert luminance([at(5000.0, "sky")], np.array([[5.0, 0, 0]]))[1] > 5            # nothing near: as well


def floors(*parts):
    """Collision of 8 m squares at the given heights and x; a wall stands at the first one's edge."""
    data = C.CollisionData()
    for k, (name, x, y) in enumerate(parts):
        at = np.array([(x, y, 0), (x, y, 8), (x + 8, y, 8), (x + 8, y, 0)], np.float32)
        side = np.array([(x, y - 9, 0), (x, y + 9, 0), (x, y, 8)], np.float32)
        data.triangles = np.concatenate([data.triangles, np.array([(0, 1, 2), (0, 2, 3), (4, 5, 6)], np.uint32) +
                                         len(data.vertices)])
        data.vertices = np.concatenate([data.vertices, at, side])
        data.tri_part = np.concatenate([data.tri_part, np.full(3, k, np.uint16)])
        data.tri_flags = np.concatenate([data.tri_flags, np.array([1, 1, 0], np.uint8)])
        data.parts.append(C.CollisionPart(name, [], [], None, np.zeros(3), np.zeros(3)))
    return data


def test_tone_row_is_the_one_of_the_floor_next_to_the_surface():
    here = FloorTones(floors(("h0", 0, 0), ("h1", 8, 0), ("h2", 0, 20), ("o_door", 20, 0)), {"h0": 2, "h1": 5, "h2": 3})
    assert [here.at(np.array([p], float)) for p in [(7, 3, 4), (9, 3, 4), (4, 12, 4), (25, 0, 4)]] == [2, 5, 3, 5]
    assert here.at(np.array([(1, 0, 1), (9, 0, 1), (9, 0, 2)], float), np.array([5.0, 1, 1])) == 2    # most of the area
    quad = wall()                                                                               # 1 m, at the origin
    assert here.of(G.Instance(0, F.CAT_MAP_PIECE, quad, np.eye(3), np.zeros(3), [1])) == 2
    assert here.of(G.Instance(0, F.CAT_MAP_PIECE, quad, np.eye(3), np.array([12.0, 0, -4]), [1])) == 5
    assert FloorTones(floors(), {}).at(np.zeros((1, 3))) is None


def test_owner_maps_keep_their_look():
    kept = ("m18_01_00_00", "m10_01_00_00", "m10_02_00_00", "m10_03_00_00", "m16_00_00_00")
    assert [S.strength(m) for m in kept] == [0.0] * 5
    assert S.strength("m14_00_00_00") == S.HALF and S.strength("m12_00_00_00") == S.strength("m15_01_00_00") == 0.25


def test_record_round_trip(tmp_path):
    assert S.Record.read(tmp_path).strength == 0.0
    surface = S.Surface(np.array([0.2, 0.15, 0.1]), 0.9, np.full(3, 0.04), 1.0, 0.7, 0.1)
    written = S.Record(0.75, surface, np.arange(12.0).reshape(3, 4), {0: 0.05, 3: 0.2}, {0: np.ones((5, 3)) * 0.1},
                       {"m0000B0": 3})
    written.write(tmp_path)
    back = S.Record.read(tmp_path)
    assert back.strength == 0.75 and back.luminance == written.luminance and back.tones == written.tones
    assert back.surface.albedo == pytest.approx(surface.albedo) and back.surface.glow == 0.1
    assert (back.ambient == written.ambient).all() and (back.shades[0] == written.shades[0]).all()


# ------------------------------------------------------------------------------------------- lighting.dsl

def zone(name="h0000B0", light=0, fog=0, tone=0, env=5, scatter=0):
    return LC.ZoneSource(name, light, fog, -1, tone, env, scatter_id=scatter)


def game_light(here, strength=1.0):
    surface = S.Surface(np.array([0.02, 0.02, 0.01]), mirror=np.full(3, 0.03), roughness=0.5)    # a dark wet wall
    here.shades = {0: np.array([[0.01], [0.03], [0.05], [0.1], [0.2]]) * np.ones(3)}
    record = S.Record(strength, surface, np.zeros((3, 4)), {}, here.shades)
    floors = {5: (constant_cube(0.9, 0.9, 0.9), None), 6: (constant_cube(0.1, 0.1, 0.1), None)}
    return LC.GameLight(record, here, floors)


ENVS = LC.EnvTable([5, 6], {5: np.tile([0, 0.1, 0, 0.5], (3, 1)), 6: np.tile([0, 0, 0, 0.2], (3, 1))},
                   {5: np.full(3, 0.5), 6: np.full(3, 0.2)}, 1.0)


def converted(here, zones, world=(), strength=1.0):
    for row in here.source.lights.values():
        row.dirs = [LC.DirLight(60, 0, np.full(3, 2.0))]
    return LC.convert("m12_00_00_00", here.source, zones, [], ENVS, 0.1, {0}, list(world), game_light(here, strength))


def test_character_records_are_complete_and_follow_the_floor():
    here = look()
    out = converted(here, [zone(), zone("h0001B0", env=6), zone("h0002B0")], [zone("m0000B0", env=None)])
    records = [z[1] for z in out.zones]
    assert records[0] == records[2] != records[1] and out.world_zones[0][1] not in records
    n = np.array([[0.0, 1, 0]])
    game = game_light(here)
    for index, own, surface in ((records[0], game.numbered[5], S.CHARACTER),        # not made of the map's stone
                                (out.world_zones[0][1], None, game.record.surface)):
        row, sh, env_scale, to_light, key = out.char_lights[index]
        assert row == 0 and not env_scale.any() and not key.any() and np.linalg.norm(to_light) == pytest.approx(1)
        shown = here.factor(here.colour(0, n, surface, numbered=own), 0, 0, surface)[0]
        assert 2 * (sh[:, :3] @ n[0] + sh[:, 3]) == pytest.approx(shown, rel=0.03)
    assert LC.read_file(LC.build_file(out))["info"][3] == 3


def test_a_second_set_changes_the_first_look_as_the_formula_does():
    """The lightmaps hold the first set, so a tint per part carries the second one; the records move by the same."""
    day, night, places = look(), look(), ([zone()], [zone("m0000B0", env=None)])
    night.source.lights[0].env_mul = day.source.lights[0].env_mul * np.array([0.4, 0.9, 1.1])
    first = LC.FirstSet.of(game_light(day, 0.25), converted(day, *places, strength=0.25))
    second = game_light(night, 0.25)
    out = LC.convert("m12_00_00_00", night.source, places[0], [], ENVS, 0.1, {0}, places[1], second, first)
    for world, z, record in ((False, places[0][0], out.zones[0]), (True, places[1][0], out.world_zones[0])):
        change = first.change(second, z, world)
        assert change[0] < change[1] < 1 < change[2]
        assert out.char_lights[record[1]][1] == pytest.approx(first.lights[z.name, world][1] * change[:, None])
    data = LC.read_file(LC.build_file(out))
    tint = [data["tints"][0] >> s & 255 for s in (0, 8, 16, 24)]
    change = first.change(second, places[1][0], True, 0.5)
    level = change @ S.LUMINANCE                                                  # all of the brightness, half the colour
    assert tint[:3] == pytest.approx(128 * np.sqrt(level * change), abs=0.51) and tint[3] == 255
    assert not LC.read_file(LC.build_file(converted(day, *places)))["tints"]


def test_character_records_at_half_strength_lie_between():
    old, half, new = (converted(look(), [zone(light=1)], strength=s).char_lights[-1] for s in (1e-9, 0.5, 1.0))
    assert half[1] == pytest.approx((old[1] + new[1]) / 2, abs=1e-6)
    assert half[4] == pytest.approx(old[4] / 2, abs=1e-6) and old[4].min() > 0
    # The old end is the old record with the scene's ENVL row of the floor folded in.
    here = look()
    here.source.lights[1].dirs = [LC.DirLight(60, 0, np.full(3, 2.0))]
    before = LC.convert("m12_00_00_00", here.source, [zone(light=1)], [], ENVS, 0.1).char_lights[0]
    assert old[1] == pytest.approx(before[1] + before[2][:, None] * 0.5 * ENVS.coeffs[5], abs=1e-6)


def test_haze_colour_is_what_the_game_shows_at_the_wall():
    here = look(scatter=S.scatter_from_fields(DARKROOT.__getitem__))
    here.source.fogs[0] = LC.FogRow(0, "", 0.0, 400.0, 0.0, np.full(3, 0.5))
    out = converted(here, [zone(), zone("h0001B0", light=1)], [zone("m0000B0", env=None)])
    assert len(out.fogs) == 1 and out.zones[0][3] == out.zones[0][2] == out.world_zones[0][2] == 0
    row, begin, end, density, rgb, flags = out.fogs[0]
    shades = here.shades[0]
    turn = np.arange(12) * np.pi / 6
    level = np.stack([np.sin(turn), 0 * turn, np.cos(turn)], 1)
    t, l = here.scatter(0).through(22.5, level @ here.scatter(0).towards_light)
    want = here.display(shades[:, None] ** (1 / 2.2) * t + l, 0).mean((0, 1))
    assert rgb == pytest.approx(want, abs=1e-9) and flags == LC.FOG_ACTIVE and end > begin and 0 < density <= 1


def test_haze_at_part_strength_starts_from_the_sky_of_the_map():
    """A zone without a fog record showed the scene's own fog colour, the mean of its sky, before."""
    def shown(strength, wall, piece_fogs={0}, fog=0):
        here = look()
        here.source.fogs[7] = LC.FogRow(7, "", 0.0, 100.0, 0.5, np.full(3, 0.3))
        light = game_light(here, strength)
        light.wall = wall
        out = LC.convert("m12_00_00_00", here.source, [zone(fog=fog)], [], ENVS, 0.1, piece_fogs, [], light)
        return out.fogs[out.zones[0][2]][4]
    snow, formula = (0.8, 0.8, 0.8), shown(1.0, (0.8, 0.8, 0.8))
    assert shown(0.25, snow) == pytest.approx(0.25 * formula + 0.75 * np.array(snow), abs=1e-6)
    # A record that no part of the map uses was the characters' only; one that a part uses was the world's.
    assert shown(1e-9, snow, {0}, 7) == pytest.approx(snow, abs=1e-6)
    assert shown(1e-9, snow, {7}, 7) != pytest.approx(snow, abs=0.1)


def test_haze_fit_beats_no_haze_and_clear_air_needs_none():
    clear = look()
    game_light(clear)
    assert S.fit_haze(clear, None, 0, 0).density == 0
    thick = look(scatter=S.scatter_from_fields(DARKROOT.__getitem__))
    game_light(thick)
    haze = S.fit_haze(thick, None, 0, 0)
    z = np.linspace(0, 12, 7)
    game = np.stack([S.hazed(thick, thick.shades[0], d, None, 0, 0) for d in z], 1)
    amount = haze.amount(z)[None, :, None]
    port = game[:, :1] * (1 - amount) + haze.colour * amount
    assert np.abs(port - game).mean() < 0.6 * np.abs(game[:, :1] - game).mean()
    # The plain fog alone: display of the colour ^2.2 where it is dense.
    fog = LC.FogRow(3, "", 0.0, 10.0, 1.0, np.full(3, 0.5))
    assert S.hazed(clear, clear.shades[0], 20.0, fog, 0, 0) == pytest.approx(
        np.tile(clear.display(np.full(3, 0.5 ** 2.2), 0), (5, 1)))


def test_haze_fit_keeps_fog_that_begins_behind_the_eye():
    here = look()
    game_light(here)
    fog = LC.FogRow(3, "", -30.0, 30.0, 0.8, np.full(3, 0.5))
    haze = S.fit_haze(here, fog, 0, 0)
    bare = S.hazed(here, here.shades[0], 0.0, None, 0, 0)       # what the lightmaps hold
    for z in (0.0, 4.0, 12.0):
        port = bare + (haze.colour - bare) * haze.amount(np.array([z]))
        assert port == pytest.approx(S.hazed(here, here.shades[0], z, fog, 0, 0), abs=0.03)


def test_wall_matches_the_renderer():
    curve = (ROOT / "src/engine/renderer/fog_curve.cpp").read_text()
    config = (ROOT / "src/app/app_config.h").read_text()
    clear = float(re.search(r"kClearDistance = ([\d.]+)f", curve)[1])
    share = float(re.search(r"fmin\(kClearDistance, ([\d.]+)f \* fog_far\)", curve)[1])
    draw = float(re.search(r"float draw_distance = ([\d.]+)f", config)[1])
    t = np.tan(np.radians(float(re.search(r"float fov = ([\d.]+)f", config)[1]) / 2))
    far = draw / np.sqrt(1 + t * t * (1 + (400 / 240) ** 2))
    assert S.WALL_END == pytest.approx(far, abs=0.1) and S.WALL_BEGIN == pytest.approx(min(clear, share * far), abs=0.1)


# ---------------------------------------------------------------------------------------------- real data

def test_darkroot_draw_parameters(game_dir):
    src = LC.load_draw_params(LC.draw_param_path(game_dir, "m12_00_00_00"))
    t, _ = src.scatters[0].through(22.5)
    assert t == pytest.approx([0.744273, 0.553167, 0.309177], abs=1e-6)
    here = S.load_look(game_dir, "m12_00_00_00", src)
    assert set(here.cubes) >= {src.lights[0].env_tex} and set(here.mirrors) >= {src.lights[0].spec_tex}
    assert 0.03 < float(here.cubes[0].faces.mean()) < 0.3


def test_darkroot_lighting_file_at_full_strength(game_dir, tmp_path):
    shades = np.array([[0.004], [0.006], [0.008], [0.012], [0.03]]) * np.ones(3)
    record = S.Record(1.0, S.Surface(np.full(3, 0.03)), np.zeros((3, 4)), {0: 0.008}, {0: shades}, {"m1330B0": 1})
    record.write(tmp_path)
    report = LC.convert_map(game_dir, "m12_00_00_00", tmp_path)
    out = LC.read_file((tmp_path / LC.LIGHTING_FILE).read_bytes())
    assert report["source_look"] == {"strength": 1.0}
    assert all(z[1] != LC.NO_RECORD and z[3] != LC.NO_RECORD for z in out["zones"])       # row 0 is a row of this map
    assert all(record[13:16] == (0, 0, 0) and record[19:22] == (0, 0, 0) for record in out["char_lights"])
    levels = [2 * float(np.array(record[1:13]).reshape(3, 4)[:, 3] @ S.LUMINANCE) for record in out["char_lights"]]
    assert 0.1 < min(levels) and max(levels) < 2
    assert all(0 < sum(fog[4:7]) < 1.5 and fog[2] > fog[1] for fog in out["fogs"])
    assert {z[7] for z in out["world_zones"] if z[0].rstrip(b"\0") == b"m1330B0"} == {1}  # not the MSB's


def test_blighttown_pieces_take_the_tone_rows_of_its_floors(game_dir):
    from soulstruct.darksouls1r.maps import MSB
    from dsconv import pipeline
    from dsconv.gamedir import detect_game, find_map_sources
    src = find_map_sources(detect_game(game_dir), "m14_00_00_00")
    msb = MSB.from_path(src.msb)
    floors = C.load_collision(msb, src.hkx_hi)
    tones = pipeline._frame_tones(msb, floors, [], [])
    assert {int(p.tone_map_id) for p in msb.map_pieces} == {0} and set(tones.values()) >= {1, 2, 3, 5}
    assert all(tones[p.name] for p in msb.map_pieces)


def test_pipeline_reads_the_materials_of_the_game(game_dir):
    from dsconv import pipeline
    model = wall()
    mesh = model.meshes[0]
    mesh.material.key = MaterialKey(F.MAT_LIGHTMAP, 0, 0, F.PASS_OPAQUE, "stone", "wall_lit", "",
                                    "M_4Stone[DSB][L].mtd")
    mesh.material.specular = "stone_s"
    grey, sheen = np.full((8, 8, 4), 128, np.uint8), np.full((8, 8, 4), 255, np.uint8)
    sheen[..., :3] = (128, 255, 0)
    grey[..., 3] = 255
    steps = np.tile(np.arange(8, dtype=np.uint8)[:, None, None] * 30, (1, 8, 4))
    texels = {"stone": grey, "stone_s": sheen, "wall_lit": steps}
    bake = pipeline._light_bake(game_dir, "m12_00_00_00", 1.0, [G.Instance(0, F.CAT_MAP_PIECE, model, np.eye(3),
                                np.zeros(3), [1])], {}, texels.get, np.zeros((1, 3)), decode=lambda source: source)
    metal = bake.surface(mesh)
    assert metal.scatter == 0 and metal.mirror.min() > (128 / 255) ** 2.2     # specular / diffuse factor > 1
    (inst,) = bake.prepare([G.Instance(0, F.CAT_MAP_PIECE, model, np.eye(3), np.zeros(3), [1])], [(0, 0, 0)])
    assert inst.model.meshes[0].material.key.lightmap == "wall_lit" and bake.image("wall_lit").shape == (8, 8, 4)

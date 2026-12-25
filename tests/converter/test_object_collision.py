"""Object collision (converter --object-collision): shapes to closed outward triangle meshes, the
door / static / skipped classification, transforms, and part flags in collision.dsc."""
import math
from types import SimpleNamespace

import numpy as np
import pytest

from dsconv import collision as C
from dsconv import formats as F
from dsconv import object_collision as OC
from dsconv.validate import validate_collision_bytes


def hk(name, **attrs):
    """Stand-in for a soulstruct Havok object: shape_triangles dispatches on the class name."""
    return type(name, (), attrs)()


def volume(v, f):
    a, b, c = v[f[:, 0]], v[f[:, 1]], v[f[:, 2]]
    return float(np.einsum("ij,ij->i", a, np.cross(b, c)).sum() / 6.0)


def closed(f):
    edges = {}
    for t in f:
        for i in range(3):
            e = (int(t[i]), int(t[(i + 1) % 3]))
            edges[e] = edges.get(e, 0) + 1
    return all(edges.get((b, a), 0) == 1 for (a, b) in edges)


def oriented(v, f):
    return v, OC._orient_outwards(v, f)


def test_box_is_closed_outward_with_its_volume():
    v, f = oriented(*OC._box(np.array([0.5, 1.0, 0.25])))
    assert len(v) == 8 and len(f) == 12 and closed(f)
    assert volume(v, f) == pytest.approx(1.0 * 2.0 * 0.5)


def test_cylinder_matches_the_polygon_prism():
    v, f = oriented(*OC._cylinder(np.array([0, 0, 0.0]), np.array([0, 2.0, 0]), 0.5))
    assert closed(f)
    n = OC.CYLINDER_SIDES
    assert volume(v, f) == pytest.approx(0.5 * n * 0.25 * math.sin(2 * math.pi / n) * 2.0, rel=1e-6)
    with pytest.raises(OC.UnsupportedShape):
        OC._cylinder(np.zeros(3), np.zeros(3), 0.5)


def test_sphere_is_a_closed_icosahedron():
    (v, f, convex), = OC.shape_triangles(hk("hkpSphereShape", radius=0.6))
    v, f = oriented(v, f)
    assert convex and closed(f) and len(v) == 12 and len(f) == 20
    assert np.linalg.norm(v, axis=1) == pytest.approx(0.6)


def test_convex_hull_and_flat_panel():
    rng = np.random.default_rng(1)
    pts = rng.normal(size=(40, 3))
    v, f = oriented(*OC._hull(pts, 0.0))
    assert closed(f) and volume(v, f) > 0
    flat = np.array([[0, 0, 0], [1, 0, 0], [1, 1, 0], [0, 1, 0], [0.5, 0.5, 0]], dtype=float)
    v, f = oriented(*OC._hull(flat, 0.03))
    assert closed(f)
    assert volume(v, f) == pytest.approx(1.0 * 0.06, rel=1e-6)  # extruded by the convex radius each side
    v, f = oriented(*OC._hull(flat, 0.0))
    assert volume(v, f) == pytest.approx(0.02, rel=1e-6)          # at least 1 cm each side


def test_convex_vertices_four_vector_layout():
    shape = hk("hkpConvexVerticesShape", numVertices=5, radius=0.0,
               rotatedVertices=[(0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1), (1, 9, 9, 9, 1, 9, 9, 9, 1, 9, 9, 9)])
    pts = OC._convex_vertices(shape)
    assert pts.tolist() == [[0, 0, 0], [1, 0, 0], [0, 1, 0], [0, 0, 1], [1, 1, 1]]


def test_extended_mesh_indices_with_padding():
    store = SimpleNamespace(vertices=[[0, 0, 0, 0], [1, 0, 0, 0], [0, 0, 1, 0], [1, 0, 1, 0]],
                            indices16=[0, 1, 2, 0, 1, 3, 2, 0], indices32=[], indices8=[])
    sub = SimpleNamespace(indexStriding=8, numTriangleShapes=2)
    mesh = hk("CustomParamStorageExtendedMeshShape", trianglesSubparts=[sub], meshstorage=[store])
    (v, f, convex), = OC.shape_triangles(hk("hkpMoppBvTreeShape", child=hk("hkpSingleShapeContainer", childShape=mesh)))
    assert not convex and f.tolist() == [[0, 1, 2], [1, 3, 2]] and len(v) == 4


def test_unknown_shape_is_reported():
    with pytest.raises(OC.UnsupportedShape, match="hkpPlaneShape"):
        OC.shape_triangles(hk("hkpPlaneShape", radius=1.0))


@pytest.mark.parametrize("names,shapes,expect", [
    (["o1.flver", "o1.hkx"], ["hkpBoxShape"], (F.COLL_PART_OBJECT, "static")),
    (["o1.flver", "o1.hkx", "o1.anibnd"], ["hkpBoxShape", "hkpBoxShape"], (F.COLL_PART_OBJECT | F.COLL_PART_DOOR, "door")),
    (["o1.flver", "o1.hkx", "o1.anibnd"], ["hkpPlaneShape"], (None, "animated, not boxes")),
    (["o1.flver", "o1_1.flver", "o1.hkx"], ["hkpBoxShape"], (None, "breakable")),
])
def test_classification(names, shapes, expect):
    assert OC.classify("o1", names, shapes) == expect


def test_invisible_objects_are_left_out():
    assert OC.classify("o1", ["o1.flver", "o1.hkx"], ["hkpBoxShape"], visible=False) == (None, "invisible (event barrier)")


def physics_with_box(half, body_translation, shape_translation):
    box = hk("hkpBoxShape", halfExtents=(*half, 0.0), radius=0.0)
    shape = hk("hkpConvexTranslateShape", translation=(*shape_translation, 0.0),
               childShape=hk("hkpSingleShapeContainer", childShape=box))
    transform = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, *body_translation, 1)
    body = SimpleNamespace(collidable=SimpleNamespace(shape=shape),
                           motion=SimpleNamespace(motionState=SimpleNamespace(transform=transform)))
    return SimpleNamespace(systems=[SimpleNamespace(rigidBodies=[body])])


def test_instance_transform_and_runtime_mirror():
    phys = physics_with_box((0.5, 1.0, 0.05), (0, 0, 0), (0.5, 1.0, 0.0))
    part = SimpleNamespace(translate=(10.0, 2.0, 20.0), rotate=(0.0, 0.0, 0.0), scale=(1.0, 1.0, 1.0))
    obj = OC.object_collision_from_physics("o9_0000", "o9", F.COLL_PART_OBJECT | F.COLL_PART_DOOR, phys, part)
    lo, hi = obj.vertices.min(0), obj.vertices.max(0)
    np.testing.assert_allclose(lo, [10.0, 2.0, -20.05], atol=1e-5)  # game z mirrored to runtime -z
    np.testing.assert_allclose(hi, [11.0, 4.0, -19.95], atol=1e-5)
    assert closed(obj.faces) and volume(obj.vertices.astype(np.float64), obj.faces) > 0  # outward after the mirror
    rotated = SimpleNamespace(translate=(0.0, 0.0, 0.0), rotate=(0.0, 90.0, 0.0), scale=(1.0, 1.0, 1.0))
    obj = OC.object_collision_from_physics("o9_0001", "o9", F.COLL_PART_OBJECT, phys, rotated)
    ext = obj.vertices.max(0) - obj.vertices.min(0)
    np.testing.assert_allclose(sorted([ext[0], ext[2]]), [0.1, 1.0], atol=1e-5)  # the panel turned by 90 degrees


def test_object_parts_in_collision_file(tmp_path):
    data = C.CollisionData()
    phys = physics_with_box((0.5, 1.0, 0.05), (0, 0, 0), (0, 1.0, 0))
    part = SimpleNamespace(translate=(0.0, 0.0, 0.0), rotate=(0.0, 0.0, 0.0))
    door = OC.object_collision_from_physics("o8540_0003", "o8540", F.COLL_PART_OBJECT | F.COLL_PART_DOOR, phys, part)
    prop = OC.object_collision_from_physics("o8402_0000", "o8402", F.COLL_PART_OBJECT, phys,
                                            SimpleNamespace(translate=(3.0, 0.0, 0.0), rotate=(0.0, 0.0, 0.0)))
    stats = C.add_object_parts(data, [door, prop])
    assert stats == {"parts": 2, "doors": 1, "triangles": 24}
    assert [p.flags for p in data.parts] == [F.COLL_PART_OBJECT | F.COLL_PART_DOOR, F.COLL_PART_OBJECT]
    assert data.tri_part.tolist() == [0] * 12 + [1] * 12
    assert data.tri_flags.sum() == 4  # the two box tops are walkable
    assert set(data.triangles[:12].ravel()).isdisjoint(set(data.triangles[12:].ravel()))  # own vertices
    path = tmp_path / "collision.dsc"
    C.write_collision(data, {}, path)
    blob = path.read_bytes()
    assert validate_collision_bytes(blob)["errors"] == []
    c = F.read_container(blob, F.COLLISION_MAGIC, F.COLLISION_VERSION)
    parts = c.section("CPRT", F.COLL_PART)
    assert [p[-1] for p in parts] == [3, 1]
    # unknown flag bits and a door that is not an object are reported
    data.parts[1].flags = 1 << 16  # bits 2..7 (source filter, breakable, no-camera, zone-only, neighbour, other zone) and the filter byte are known
    C.write_collision(data, {}, path)
    assert any("flags" in e for e in validate_collision_bytes(path.read_bytes())["errors"])
    data.parts[1].flags = F.COLL_PART_DOOR
    C.write_collision(data, {}, path)
    assert any("door" in e for e in validate_collision_bytes(path.read_bytes())["errors"])


def test_real_map_start_cell_door(game_dir):
    from soulstruct.darksouls1r.maps import MSB
    msb = MSB.from_path(next((game_dir / "map" / "MapStudio").glob("m18_01_00_00.msb*")))
    objs, decisions = OC.load_object_collision(msb, game_dir / "obj", lambda m: None)
    assert decisions["o8540"] == "door" and decisions["o8410"] == "breakable"
    # Only CP1 has an implemented source action and disable event. Other mesh-less barriers remain
    # unsupported (o8953 stands at the foot of the basement ladder).
    assert all(decisions[m] == "invisible (event barrier)" for m in ("o8531", "o8950", "o8953"))
    assert decisions["o8952"] == "event barrier (EMEVD 11810090)"
    assert not any(o.model == "o8953" for o in objs)
    barrier = next(o for o in objs if o.name == "o8952_0000")
    assert barrier.flags == F.COLL_PART_OBJECT
    barrier_lo, barrier_hi = barrier.vertices.min(0), barrier.vertices.max(0)
    # Original o8952 HKX is a solid box across the source action's two MSB anchors.
    assert barrier_lo[0] < 5.37 + 0.01 and barrier_hi[0] > 5.87 - 0.01
    assert barrier_lo[2] < -19.63 < barrier_hi[2]
    assert barrier_hi[1] - barrier_lo[1] > 5.0
    door = next(o for o in objs if o.name == "o8540_0003")
    lo, hi = door.vertices.min(0), door.vertices.max(0)
    # across the corridor the player walked along (x = -13.7, from the start at z 44.5 towards -z)
    assert lo[0] < -13.7 < hi[0] and lo[2] < 42.6 and hi[2] > 42.4 and hi[1] - lo[1] > 2.0


def test_asylum_initial_breakable_floor_uses_intact_collision(game_dir):
    from soulstruct.darksouls1r.maps import MSB

    msb = MSB.from_path(next((game_dir / "map" / "MapStudio").glob("m18_01_00_00.msb*")))
    objects, decisions = OC.load_object_collision(msb, game_dir / "obj", lambda m: None)

    # EMEVD 11810220 leaves entity 1811200 intact initially and disables the alternate 1811201.
    # The intact Havok mesh supplies the actual floor over the static-HKX gap.
    floor = [obj for obj in objects if obj.name == "o8510_0000"]
    assert len(floor) == 1
    assert not any(obj.name == "o8510_0001" for obj in objects)
    assert "EMEVD-controlled" in decisions["o8510"]

    # Runtime point (3.1, 23.0) is the converted EMEVD encounter-region center. Confirm the source
    # triangles cover it at the intact slab height; an AABB-only check would miss a central hole.
    v = floor[0].vertices[floor[0].faces]
    q = np.array([3.1, 23.0])
    a, b, c = (v[:, i, :][:, [0, 2]] for i in range(3))
    den = (b[:, 1] - c[:, 1]) * (a[:, 0] - c[:, 0]) + (c[:, 0] - b[:, 0]) * (a[:, 1] - c[:, 1])
    valid = np.abs(den) > 1e-8
    u = np.zeros(len(v)); w = np.zeros(len(v)); t = np.zeros(len(v))
    u[valid] = ((b[valid, 1] - c[valid, 1]) * (q[0] - c[valid, 0]) +
                (c[valid, 0] - b[valid, 0]) * (q[1] - c[valid, 1])) / den[valid]
    w[valid] = ((c[valid, 1] - a[valid, 1]) * (q[0] - c[valid, 0]) +
                (a[valid, 0] - c[valid, 0]) * (q[1] - c[valid, 1])) / den[valid]
    t[valid] = 1.0 - u[valid] - w[valid]
    inside = valid & (u >= -1e-6) & (w >= -1e-6) & (t >= -1e-6)
    heights = u[inside] * v[inside, 0, 1] + w[inside] * v[inside, 1, 1] + t[inside] * v[inside, 2, 1]
    assert len(heights) > 0
    assert np.max(heights) == pytest.approx(197.62, abs=0.03)

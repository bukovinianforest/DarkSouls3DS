"""Collision of MSB objects (doors, gates, static props) from their own physics (objbnd/<model>.hkx).

The map's HKX collision does not contain objects, so a cell door with bars was not solid. Imported:
objects that stay put (static props) and animated objects made of boxes (doors, gates: switchable at
runtime through COLL_PART_DOOR). Skipped: most breakable objects (they have a broken "_1" model and no
runtime event binding yet), animated objects of other shapes (rolling hazards), objects without physics.
The Asylum's initial arena slab is the source-backed exception: EMEVD 11810220 identifies its intact
MSB instance and the other object it disables when the floor collapses.

Shapes become triangles in runtime coordinates: boxes, cylinders (12 sides), convex vertex sets
(hull), extended meshes (as stored); spheres and unknown shapes skip the object with a reason.
Body transform (motion state) and the MSB part transform are applied, then the runtime mirror.
"""
from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path

import numpy as np

from . import coords
from . import formats as F

CYLINDER_SIDES = 12

# Exact MSB instances with implemented object lifetimes. This does not opt other
# instances of the same model into gameplay, nor infer collision from VFX quads.
EVENT_BARRIERS = (
    (1811700, "o8952_0000", "o8952", 11810090),
    (1011890, "o1405_0000", "o1405", 11010901),
    (1011892, "o1406_0000", "o1406", 11010901),
    # Bell Gargoyles: entry wall (ActionButton 11015390) and tower-door wall, both removed by 11010001.
    (1011990, "o1403_0000", "o1403", 11010001),
    (1011992, "o1404_0000", "o1404", 11010001),
    # The two walls of light on the way through the Burg, gone after the first crossing (event script, 11010090).
    (1011700, "o1419_0000", "o1419", 11010090),
    (1011702, "o1416_0000", "o1416", 11010090),
)


@dataclass
class ObjectCollision:
    name: str              # MSB part name, e.g. o8540_0003
    model: str
    flags: int             # F.COLL_PART_OBJECT | F.COLL_PART_DOOR
    vertices: np.ndarray   # (n, 3) float32, runtime coordinates
    faces: np.ndarray      # (m, 3) uint32


class UnsupportedShape(ValueError):
    pass


def _vec(v) -> np.ndarray:
    return np.array([float(v[0]), float(v[1]), float(v[2])], dtype=np.float64)


def _hk_transform(m) -> tuple[np.ndarray, np.ndarray]:
    """hkTransform as 16 floats: three rotation columns (x, y, z, pad) and the translation."""
    a = np.array([float(x) for x in m], dtype=np.float64).reshape(4, 4)
    return a[:3, :3].T, a[3, :3]


def _box(half: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    sx, sy, sz = half
    v = np.array([[x, y, z] for x in (-sx, sx) for y in (-sy, sy) for z in (-sz, sz)], dtype=np.float64)
    quads = [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)]
    f = [(a, b, c) for a, b, c, d in quads] + [(a, c, d) for a, b, c, d in quads]
    return v, np.array(f, dtype=np.int64)


def _cylinder(a: np.ndarray, b: np.ndarray, r: float) -> tuple[np.ndarray, np.ndarray]:
    axis = b - a
    length = np.linalg.norm(axis)
    if length < 1e-6 or r <= 0:
        raise UnsupportedShape("degenerate cylinder")
    u = axis / length
    p = np.cross(u, [1.0, 0, 0] if abs(u[0]) < 0.9 else [0, 1.0, 0])
    p /= np.linalg.norm(p)
    q = np.cross(u, p)
    ring = [p * np.cos(t) + q * np.sin(t) for t in np.linspace(0, 2 * np.pi, CYLINDER_SIDES, endpoint=False)]
    v = np.array([a + r * d for d in ring] + [b + r * d for d in ring] + [a, b], dtype=np.float64)
    n, ca, cb = CYLINDER_SIDES, 2 * CYLINDER_SIDES, 2 * CYLINDER_SIDES + 1
    f = []
    for i in range(n):
        j = (i + 1) % n
        f += [(i, j, n + j), (i, n + j, n + i), (ca, j, i), (cb, n + i, n + j)]
    return v, np.array(f, dtype=np.int64)


def _hull(points: np.ndarray, radius: float) -> tuple[np.ndarray, np.ndarray]:
    """Convex hull; a flat vertex set (a panel whose thickness is only Havok's convex radius) is
    extruded along its normal by the convex radius, at least 1 cm to each side."""
    from scipy.spatial import ConvexHull, QhullError
    if len(points) < 3:
        raise UnsupportedShape("convex shape with fewer than 3 vertices")
    centred = points - points.mean(0)
    _, sv, vt = np.linalg.svd(centred, full_matrices=False)
    if sv[-1] < 1e-4 * max(sv[0], 1e-9) or len(points) < 4:
        n = vt[-1]
        half = max(radius, 0.01)
        points = np.concatenate([points + n * half, points - n * half])
    try:
        h = ConvexHull(points)
    except QhullError as ex:
        raise UnsupportedShape(f"convex hull failed ({str(ex).splitlines()[0]})") from ex
    return points, h.simplices.astype(np.int64)


def _convex_vertices(shape) -> np.ndarray:
    """rotatedVertices: FourVectors (x0..x3, y0..y3, z0..z3) per entry; numVertices are used."""
    pts = []
    for fv in shape.rotatedVertices:
        a = np.array([float(x) for x in fv], dtype=np.float64).reshape(3, 4)
        pts += [a[:, k] for k in range(4)]
    return np.array(pts[:int(shape.numVertices)], dtype=np.float64)


def _mesh(shape) -> tuple[np.ndarray, np.ndarray]:
    vs, fs, base = [], [], 0
    for sub, store in zip(shape.trianglesSubparts, shape.meshstorage):
        v = np.array([[float(c) for c in row[:3]] for row in store.vertices], dtype=np.float64)
        if len(store.indices16):
            idx = np.array(store.indices16, dtype=np.int64)
        elif len(store.indices32):
            idx = np.array(store.indices32, dtype=np.int64)
        else:
            raise UnsupportedShape("extended mesh without indices")
        stride = max(3, int(sub.indexStriding) // (2 if len(store.indices16) else 4))
        tris = idx[: (len(idx) // stride) * stride].reshape(-1, stride)[:, :3][: int(sub.numTriangleShapes)]
        if len(v) == 0 or len(tris) == 0 or tris.max() >= len(v):
            raise UnsupportedShape("extended mesh with bad indices")
        vs.append(v)
        fs.append(tris + base)
        base += len(v)
    if not vs:
        raise UnsupportedShape("extended mesh without triangle subparts")
    return np.concatenate(vs), np.concatenate(fs)


def reduce_points(points: np.ndarray, cap: int) -> np.ndarray:
    """Deterministic farthest-point sampling down to `cap` points: start at the point farthest from the
    centroid, then repeatedly take the point farthest from the chosen set (first index wins ties)."""
    if len(points) <= cap:
        return points
    first = int(np.argmax(np.linalg.norm(points - points.mean(0), axis=1)))
    chosen = [first]
    dist = np.linalg.norm(points - points[first], axis=1)
    while len(chosen) < cap:
        k = int(np.argmax(dist))
        chosen.append(k)
        dist = np.minimum(dist, np.linalg.norm(points - points[k], axis=1))
    return points[sorted(chosen)]


def _sphere(radius: float) -> tuple[np.ndarray, np.ndarray]:
    """An icosahedron with its corners on the sphere."""
    g = (1 + 5 ** 0.5) / 2
    corners = np.array([p for a in (-1, 1) for b in (-g, g) for p in ((0, a, b), (a, b, 0), (b, 0, a))], float)
    return _hull(corners * (radius / np.linalg.norm(corners[0])), 0.0)


def shape_triangles(shape, hull_cap: int | None = None) -> list[tuple[np.ndarray, np.ndarray, bool]]:
    """(vertices, faces, convex) pieces in the shape's frame. Convex pieces get oriented later.
    hull_cap: convex vertex sets with more points are reduced to that many (reduce_points) before hulling."""
    name = type(shape).__name__
    if name == "hkpSingleShapeContainer":
        return shape_triangles(shape.childShape, hull_cap)
    if name == "hkpConvexTranslateShape":
        t = _vec(shape.translation)
        return [(v + t, f, c) for v, f, c in shape_triangles(shape.childShape, hull_cap)]
    if name == "hkpMoppBvTreeShape":
        return shape_triangles(shape.child, hull_cap)
    if name == "hkpListShape":
        return [p for ci in shape.childInfo for p in shape_triangles(ci.shape, hull_cap)]
    if name == "hkpBoxShape":
        v, f = _box(_vec(shape.halfExtents) + float(shape.radius))
        return [(v, f, True)]
    if name == "hkpCylinderShape":
        v, f = _cylinder(_vec(shape.vertexA), _vec(shape.vertexB), float(shape.cylRadius) + float(shape.radius))
        return [(v, f, True)]
    if name == "hkpSphereShape":
        v, f = _sphere(float(shape.radius))
        return [(v, f, True)]
    if name == "hkpConvexVerticesShape":
        points = _convex_vertices(shape)
        v, f = _hull(reduce_points(points, hull_cap) if hull_cap else points, float(shape.radius))
        return [(v, f, True)]
    if name.endswith("ExtendedMeshShape"):
        v, f = _mesh(shape)
        return [(v, f, False)]
    raise UnsupportedShape(name)


def leaf_shape_names(shape) -> list[str]:
    name = type(shape).__name__
    if name == "hkpSingleShapeContainer":
        return leaf_shape_names(shape.childShape)
    if name == "hkpConvexTranslateShape":
        return leaf_shape_names(shape.childShape)
    if name == "hkpMoppBvTreeShape":
        return leaf_shape_names(shape.child)
    if name == "hkpListShape":
        return [n for ci in shape.childInfo for n in leaf_shape_names(ci.shape)]
    return [name]


def _orient_outwards(v: np.ndarray, f: np.ndarray) -> np.ndarray:
    """Convex pieces: each face's normal (cross(b - a, c - a)) points away from the centroid."""
    c = v.mean(0)
    a, b, d = v[f[:, 0]], v[f[:, 1]], v[f[:, 2]]
    n = np.cross(b - a, d - a)
    flip = np.einsum("ij,ij->i", n, (a + b + d) / 3 - c) < 0
    f = f.copy()
    f[flip] = f[flip][:, [0, 2, 1]]
    return f


def classify(model: str, entry_names: list[str], shapes: list[str], visible: bool = True,
             allow_intact_breakable: bool = False, allow_event_barrier: bool = False) -> tuple[int | None, str]:
    """(flags or None to skip, reason). `visible`: False when the object's FLVER has no meshes, an
    invisible wall that the map's event scripts switch on and off (the asylum's four sit across walkable
    navmesh, one closing the foot of a ladder). Only a source-bound barrier with an implemented
    disabling action may be included."""
    names = [n.lower() for n in entry_names]
    if any(n.startswith(f"{model.lower()}_1") for n in names):
        if allow_intact_breakable:
            return F.COLL_PART_OBJECT, "breakable (intact MSB state; EMEVD-controlled)"
        return None, "breakable"
    if not visible and allow_event_barrier:
        return F.COLL_PART_OBJECT, "event barrier (EMEVD 11810090)"
    if not visible:
        return None, "invisible (event barrier)"
    if any(n.endswith(".anibnd") for n in names):
        if shapes and all(s == "hkpBoxShape" for s in shapes):
            return F.COLL_PART_OBJECT | F.COLL_PART_DOOR, "door"
        return None, "animated, not boxes"
    return F.COLL_PART_OBJECT, "static"


def object_collision_from_physics(part_name: str, model: str, flags: int, physics, msb_part,
                                  hull_cap: int | None = None, bodies=None, pose=None) -> ObjectCollision:
    """One MSB instance from its parsed hkpPhysicsData. hull_cap: see shape_triangles. `bodies`: only the rigid bodies
    whose name it accepts (all of them without it). `pose`: (3 x 3 rows, place) in the object's space instead of the
    bodies' own."""
    lin, trans = coords.msb_matrix(msb_part.translate, msb_part.rotate, getattr(msb_part, "scale", (1, 1, 1)))
    vs, fs, base = [], [], 0
    for system in physics.systems:
        for body in system.rigidBodies:
            if bodies is not None and not bodies(str(body.name)):
                continue
            rot, pos = _hk_transform(body.motion.motionState.transform) if pose is None else map(np.array, pose)
            for v, f, convex in shape_triangles(body.collidable.shape, hull_cap):
                model_space = v @ rot.T + pos
                world = coords.to_runtime_points(model_space, lin, trans)
                if convex:  # orientation decided in runtime space (the mirror flips winding)
                    f = _orient_outwards(world, f)
                vs.append(world.astype(np.float32))
                fs.append(f + base)
                base += len(v)
    if not vs:
        raise UnsupportedShape("no rigid bodies")
    return ObjectCollision(part_name, model, flags, np.concatenate(vs), np.concatenate(fs).astype(np.uint32))


def wall(part_name: str, model: str, flags: int, box, msb_part) -> ObjectCollision:
    """One MSB instance of a box ((lowest corner), (highest corner)) in the object's space."""
    lin, trans = coords.msb_matrix(msb_part.translate, msb_part.rotate, getattr(msb_part, "scale", (1, 1, 1)))
    lo, hi = np.array(box[0]), np.array(box[1])
    v, f = _box((hi - lo) / 2)
    world = coords.to_runtime_points(v + (lo + hi) / 2, lin, trans)
    return ObjectCollision(part_name, model, flags, world.astype(np.float32), _orient_outwards(world, f).astype(np.uint32))


def load_object_collision(msb, obj_dir: Path, warn, *, part_names: frozenset[str] | None = None,
                          scripted: dict[str, tuple] | None = None, free=()) -> tuple[list[ObjectCollision], dict[str, str]]:
    """Every MSB object instance that qualifies; also the decision per model (for the report). `scripted`: parts the
    map's events switch at runtime (scripted_objects.plan); they are exported whatever their model's decision is,
    in their intact, unanimated state. The bodies of their moving groups (lifts.Group) become parts of their own.
    `free`: parts that block nobody."""
    from soulstruct.containers import Binder
    from soulstruct.flver import FLVER
    from soulstruct.havok.core import HKX

    from .lifts import part_name

    scripted = scripted or {}
    decisions: dict[str, str] = {}
    physics: dict[str, tuple[int | None, object]] = {}
    out: list[ObjectCollision] = []
    for part in msb.objects:
        if part_names is not None and part.name not in part_names:
            continue
        if part.model is None or part.name in free:
            continue
        model = part.model.name
        # The first Asylum arena floor is a destructible object pair. EMEVD 11810220 starts with
        # entity 1811200 (o8510_0000) intact and disables alternate entity 1811201; the later event
        # replaces 1811200 with the destroyed variant. Include only that source-verified initial
        # instance here. The alternate MSB instance must not inherit the intact collision.
        asylum_intact_floor = (model == "o8510" and part.name == "o8510_0000" and
                               int(getattr(part, "entity_id", -1)) == 1811200)
        # The source ActionButton for 11810090 crosses this one invisible physics box and then
        # DisableObject(1811700) removes it. Other invisible event barriers still lack bindings.
        barrier_event = next((event for entity, name, source_model, event in EVENT_BARRIERS
                              if (entity, name, source_model) ==
                              (int(getattr(part, "entity_id", -1)), part.name, model)), None)
        if any(model == source[2] for source in EVENT_BARRIERS) and barrier_event is None:
            decisions.setdefault(model, "invisible (unbound event barrier instance)")
            continue
        if model == "o8510" and not asylum_intact_floor:
            decisions.setdefault(model, "breakable (only initial entity 1811200 is exported)")
            continue
        if model not in physics:
            path = obj_dir / f"{model}.objbnd.dcx"
            flags, data = None, None
            try:
                if not path.exists():
                    decisions[model] = "no objbnd"
                else:
                    binder = Binder.from_path(path)
                    names = [e.name.replace("\\", "/").split("/")[-1] for e in binder.entries]
                    hk = next((e for e, n in zip(binder.entries, names) if n.lower() == f"{model.lower()}.hkx"), None)
                    if hk is None:
                        decisions[model] = "no physics"
                    else:
                        data = HKX.from_bytes(hk.data).root.namedVariants[0].variant
                        shapes = [s for sy in data.systems for rb in sy.rigidBodies
                                  for s in leaf_shape_names(rb.collidable.shape)]
                        flvers = [e for e, n in zip(binder.entries, names) if n.lower().endswith(".flver")]
                        visible = not flvers or any(len(FLVER.from_bytes(e.data).meshes) for e in flvers)
                        flags, decisions[model] = classify(model, names, shapes, visible,
                                                           allow_intact_breakable=asylum_intact_floor,
                                                           allow_event_barrier=barrier_event is not None)
                        if flags is not None and not visible and barrier_event is not None:
                            decisions[model] = f"event barrier (EMEVD {barrier_event})"
            except Exception as ex:  # one broken object must not abort the map
                warn(f"object collision {model}: {type(ex).__name__}: {ex}")
                decisions[model] = f"error: {type(ex).__name__}"
                flags = None
            physics[model] = (flags, data)
        flags, data = physics[model]
        if flags is None and data is not None and part.name in scripted:
            flags = F.COLL_PART_OBJECT
        if flags is None:
            continue
        moving = scripted.get(part.name, ())
        apart = {b for g in moving for b in g.bodies}
        try:
            if not apart or any(str(b.name) not in apart for sy in data.systems for b in sy.rigidBodies):
                out.append(object_collision_from_physics(part.name, model, flags, data, part,
                                                         bodies=(lambda n: n not in apart) if apart else None))
            out += [object_collision_from_physics(part_name(part.name, k), model, F.COLL_PART_OBJECT | F.COLL_PART_DOOR,
                                                  data, part, bodies=set(g.bodies).__contains__, pose=g.pose)
                    if g.box is None else wall(part_name(part.name, k), model, F.COLL_PART_OBJECT, g.box, part)
                    for k, g in enumerate(moving)]
        except UnsupportedShape as ex:
            decisions[model] = f"skipped: {ex}"
            physics[model] = (None, None)
            warn(f"object collision {model}: unsupported ({ex})")
    return out, decisions

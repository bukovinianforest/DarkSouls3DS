"""Bodies without a mesh: the humanity phantoms of the Chasm (c4170, c4171, c4172).

The game draws them itself. Their models hold no mesh, but rings of six dummy points (reference 200) around the body from
its foot to its head, each with its bone and its normal, and the map's effects bring two pictures named after them (14170,
14171): a white edge with nothing between its sides. How the game puts those together is not recovered; here the rings are
a dark body with a white edge around it, a policy of the port. The edge is the same body a little wider seen from inside.
"""
import numpy as np

RING, POINTS = 200, 6
SIDES = 2                                    # corners per side of the hexagon: the points and their middles
EDGE = 0.13                                  # width of the edge, in shares of the widest ring's radius
DARK, WHITE = (10, 10, 12), (235, 238, 245)


def rings(flver) -> list[list]:
    points = sorted((d for d in flver.dummies if d.reference_id == RING), key=lambda d: float(d.translate.y))
    if len(points) < 2 * POINTS or len(points) % POINTS:
        return []
    return [sorted(points[i:i + POINTS], key=lambda d: np.arctan2(float(d.translate.z), float(d.translate.x)) % (2 * np.pi - 1e-3))
            for i in range(0, len(points), POINTS)]


def meshes(flver) -> list[dict]:
    """The body and its edge: positions and normals of the model's space, its bones, triangles that face outwards and inwards."""
    own = rings(flver)
    if not own:
        return []
    vector = lambda v: np.array([float(v.x), float(v.y), float(v.z)])
    pos, nrm, bones = [], [], []
    for ring in own:
        p, n = np.array([vector(d.translate) for d in ring]), np.array([vector(d.forward) for d in ring])
        n /= np.linalg.norm(n, axis=1, keepdims=True)
        middle = p.mean(axis=0)
        radius = np.linalg.norm((p - middle)[:, [0, 2]], axis=1).mean()
        for i in range(POINTS):
            j = (i + 1) % POINTS
            half, out = (p[i] + p[j]) / 2 - middle, n[i] + n[j]
            half[[0, 2]] *= radius / max(np.linalg.norm(half[[0, 2]]), 1e-6)       # on the circle through the points
            pos += [p[i], middle + half]
            nrm += [n[i], out / np.linalg.norm(out)]
            bones += [ring[i].attach_bone_index] * 2
    around, count = POINTS * SIDES, len(own)
    tris = []
    for r in range(count - 1):
        for k in range(around):
            a, b = r * around + k, r * around + (k + 1) % around
            tris += [(a, a + around, b), (b, a + around, b + around)]
    for r, up in ((0, -1.0), (count - 1, 1.0)):                                    # the two ends
        first = r * around
        pos.append(np.mean(pos[first:first + around], axis=0) + [0, up * 0.02, 0])
        nrm.append(np.array([0, up, 0]))
        bones.append(bones[first])
        end = len(pos) - 1
        tris += [(end, first + (k + 1) % around, first + k)[::1 if up > 0 else -1] for k in range(around)]
    pos, nrm, tris = np.array(pos), np.array(nrm), np.array(tris, dtype=np.int64)
    a, b, c = pos[tris[:, 0]], pos[tris[:, 1]], pos[tris[:, 2]]
    outward = np.einsum("ij,ij->i", np.cross(b - a, c - a), nrm[tris].sum(axis=1))
    tris[outward > 0] = tris[outward > 0][:, ::-1]          # the game's front faces turn that way
    # Two rings share a bend: a point leans on the bones of its own ring alone, as the game's dummies do.
    index = np.zeros((len(pos), 4), dtype=np.int64)
    index[:] = np.array(bones)[:, None]
    weights = np.tile([1.0, 0, 0, 0], (len(pos), 1))
    width = EDGE * max(np.linalg.norm(p[[0, 2]]) for p in pos)
    picture = lambda colour: np.tile(np.array([*colour, 255], dtype=np.uint8), (16, 16, 1))
    return [dict(name="ring_body", image=picture(DARK), gain=1.0, pos=pos, nrm=nrm, bones=index, w=weights, tris=tris),
            dict(name="ring_edge", image=picture(WHITE), gain=8.0, pos=pos + nrm * width, nrm=nrm, bones=index, w=weights,
                 tris=tris[:, ::-1])]

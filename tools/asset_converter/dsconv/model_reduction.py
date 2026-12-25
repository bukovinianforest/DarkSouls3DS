"""Fits a large character (a boss) into the console: fewer bones, triangles, draws and animation keys.

The game's bosses are built for one PC scene: the Gaping Dragon has 504 bones, 30,783 triangles and 26 MB of
keys. A `Reduction` runs with the character converter in two passes: the first captures the skinned meshes and
the full animation, the second converts the meshes with the bones that `decide` keeps.

- Bones: a bone whose vertices and points move almost like another bone's in every clip goes to that bone.
  Vertices, dummies and body volumes are in the bind pose's model space, so only their bone changes; a kept bone
  whose parent goes takes the nearest kept ancestor, with its tracks computed again.
- Mesh: the meshes of one material become one, reduced by geometry.simplify_mesh, and so is its surface for far off
  (character_levels), to FAR_SHARE of the triangles.
- Keys: every clip keeps the lowest frame rate whose interpolation stays within KEY_ERROR of its own frames.

Clip ids, durations, events, root motion, attacks and dummies are not touched.
"""
from __future__ import annotations

from collections import defaultdict
from types import SimpleNamespace

import numpy as np

from . import formats as F, geometry as G

KEY = np.dtype([("q", "<i2", 4), ("t", "<i2", 3), ("pad", "<i2")])
RATES = (10.0, 15.0, 20.0)   # frame rates tried, lowest first; a clip that needs more keeps its own
KEY_ERROR = 0.005            # how far a joint may move between thinned keys, as a part of the model's size
MESH_ERROR = 0.004           # the mesh reduction's error, likewise; twice that for the surface shown far off
FAR_SHARE = 0.35             # of the triangles allowed nearby
SAMPLES = 160                # poses the bone decision compares
POINTS = 8                   # vertices kept per bone for it


class Skeleton:
    """The bones of a converted character and the pose of any of its frames, in model space."""

    def __init__(self, dsa: bytes):
        c = F.read_character(dsa)
        self.info = c.section("INFO", F.CHAR_INFO)[0]
        rows = c.section("BONE", F.CHAR_BONE)
        self.rows, self.count, self.tracks = rows, len(rows), self.info[2]
        self.parent = [r[0] for r in rows]
        self.track = [r[1] for r in rows]
        self.inv_bind = np.array([r[2:14] for r in rows]).reshape(-1, 3, 4)
        self.t = np.array([r[14:17] for r in rows])
        self.q = np.array([r[17:21] for r in rows])
        self.names = [r[21].split(b"\0")[0].decode("ascii", "replace") for r in rows]
        self.anims = c.section("ANIM", F.CHAR_ANIM)
        self.keys = np.frombuffer(c.section("KEYS")[0], KEY)

    def clip(self, row) -> tuple[np.ndarray, np.ndarray]:
        """Local translations and rotations [frame, track]."""
        first = row[6] // KEY.itemsize
        k = self.keys[first:first + row[1] * self.tracks].reshape(row[1], self.tracks)
        q = k["q"].astype(np.float64)
        return k["t"] * float(row[5]), q / np.maximum(np.linalg.norm(q, axis=2, keepdims=True), 1e-9)

    def world(self, t: np.ndarray, q: np.ndarray, rest: bool = False) -> tuple[np.ndarray, np.ndarray]:
        """Places and rotations of every bone [bone, frame] for local poses, or for the bones' own one (`rest`)."""
        frames = len(t)
        wt, wq = np.zeros((self.count, frames, 3)), np.zeros((self.count, frames, 4))
        for b, (k, p) in enumerate(zip(self.track, self.parent)):
            fixed = rest or k < 0
            lt = t[:, k] if not fixed else np.tile(self.t[b], (frames, 1))
            lq = q[:, k] if not fixed else np.tile(self.q[b], (frames, 1))
            wt[b], wq[b] = (lt, lq) if p < 0 else (wt[p] + turn(wq[p], lt), product(wq[p], lq))
        return wt, wq

    def skin(self, t: np.ndarray, q: np.ndarray) -> np.ndarray:
        """Matrices that take bind-pose points to the pose [bone, frame, 3, 4]."""
        ib, r = self.inv_bind[:, None], rotation(q)
        return np.concatenate([r @ ib[..., :3], r @ ib[..., 3:] + t[..., None]], axis=-1)


def product(a: np.ndarray, b: np.ndarray) -> np.ndarray:
    v = a[..., 3:] * b[..., :3] + b[..., 3:] * a[..., :3] + np.cross(a[..., :3], b[..., :3])
    return np.concatenate([v, a[..., 3:] * b[..., 3:] - (a[..., :3] * b[..., :3]).sum(-1, keepdims=True)], axis=-1)


def turn(q: np.ndarray, v: np.ndarray) -> np.ndarray:
    c = 2 * np.cross(q[..., :3], v)
    return v + q[..., 3:] * c + np.cross(q[..., :3], c)


def rotation(q: np.ndarray) -> np.ndarray:
    x, y, z, w = np.moveaxis(q, -1, 0)
    return np.stack([np.stack([1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)], -1),
                     np.stack([2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)], -1),
                     np.stack([2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)], -1)], -2)


def spread_points(points: np.ndarray, count: int) -> np.ndarray:
    """At most `count` points that span a cloud: the farthest one from those already taken, repeatedly."""
    if len(points) <= count:
        return points
    taken = [int(np.argmax(np.linalg.norm(points - points.mean(0), axis=1)))]
    near = np.linalg.norm(points - points[taken[0]], axis=1)
    while len(taken) < count:
        taken.append(int(np.argmax(near)))
        near = np.minimum(near, np.linalg.norm(points - points[taken[-1]], axis=1))
    return points[taken]


def palette_order(tris: np.ndarray, bones: np.ndarray, weights: np.ndarray, limit: int) -> np.ndarray:
    """Triangles ordered so that consecutive ones share a palette of `limit` bones for as long as possible."""
    used = [frozenset(int(b) for b, w in zip(bones[v], weights[v]) if w > 0) for v in range(len(bones))]
    groups = defaultdict(list)
    for i, tri in enumerate(tris):
        groups[used[tri[0]] | used[tri[1]] | used[tri[2]]].append(i)
    left, order = dict(groups), []
    while left:
        # A new draw starts with the group that needs the most bones: the small ones fill the gaps.
        first = max(left, key=lambda s: (len(s), len(left[s]), sorted(s)))
        palette = set(first)
        order += left.pop(first)
        while left:
            best = min(left, key=lambda s: (len(s - palette), -len(s & palette), -len(left[s]), sorted(s)))
            if len(palette | best) > limit:
                fitting = [s for s in left if len(palette | s) <= limit]
                if not fitting:
                    break
                best = min(fitting, key=lambda s: (len(s - palette), -len(left[s]), sorted(s)))
            palette |= best
            order += left.pop(best)
    return tris[order]


class Reduction:
    def __init__(self, max_bones: int = 128, triangles: int = 9000):
        self.max_bones, self.triangles = max_bones, triangles
        self.meshes, self.target, self.report = [], None, {}

    # First pass -----------------------------------------------------------------------------------------
    def capture(self, meshes: list[dict]) -> list[dict]:
        self.meshes = meshes
        return meshes

    def clouds(self, c) -> dict[int, np.ndarray]:
        """What every bone carries: its outermost vertices, and the dummies and body volumes on it."""
        points = defaultdict(list)
        for m in self.meshes:
            for k in range(4):
                for b in np.unique(m["bones"][:, k][m["w"][:, k] > 0]):
                    sel = (m["bones"][:, k] == b) & (m["w"][:, k] > 0)
                    points[int(b)].append(np.column_stack([m["pos"][sel], m["w"][sel, k]]))
        out = {}
        for b, v in points.items():
            v = np.concatenate(v)
            out[b] = spread_points(v[v[:, 3] >= 0.6 * v[:, 3].max()], POINTS)  # those it moves the most
        for _ref, b, *p in c.section("DMY1", F.CHAR_DUMMY, required=False):
            out[b] = np.concatenate([out.get(b, np.zeros((0, 4))), [[*p, 1.0]]])
        for row in c.section("BDV1", F.CHAR_HIT_VOLUME, required=False):
            out[row[0]] = np.concatenate([out.get(row[0], np.zeros((0, 4))), [[*row[2:5], 1.0], [*row[5:8], 1.0]]])
        return out

    def decide(self, dsa: bytes) -> None:
        """Chooses the bones to keep: `target[bone]` is the kept bone that carries it."""
        s, cloud = Skeleton(dsa), self.clouds(F.read_character(dsa))
        step, poses = max(1, sum(a[1] for a in s.anims) // SAMPLES), []
        for a in s.anims:
            t, q = s.clip(a)
            poses.append(s.skin(*s.world(t[::step], q[::step])))
        skin = np.concatenate(poses, axis=1).astype(np.float32)  # [bone, pose, 3, 4]
        used = sorted(cloud)
        own = skin[used]
        # error[i, j]: how far the points of bone i go when bone j carries them.
        error = np.zeros((len(used), len(used)), np.float32)
        for i, b in enumerate(used):
            v, w = cloud[b][:, :3].astype(np.float32), cloud[b][:, 3].astype(np.float32)
            at = np.einsum("bpij,vj->bpvi", own[..., :3], v, optimize=True) + own[:, :, None, :, 3]
            d = (np.linalg.norm(at - at[i], axis=-1) * w).max(axis=-1)
            error[i] = np.quantile(d, 0.95, axis=1)
        alive, carrier, removed = np.ones(len(used), bool), np.arange(len(used)), []
        while alive.sum() > 1:
            masked = np.where(alive, error, np.inf)
            order = np.argpartition(masked, 1, axis=1)[:, :2]
            best = masked[np.arange(len(used))[:, None], order]
            swap = best[:, 0] > best[:, 1]
            order[swap], best[swap] = order[swap][:, ::-1], best[swap][:, ::-1]
            # Without its carrier a bone goes to the next best one; a carrier costs what its worst bone then loses.
            carrier, second = order[:, 0], best[:, 1]
            cost = np.full(len(used), np.inf)
            for j in np.flatnonzero(alive):
                cost[j] = second[carrier == j].max(initial=0.0)
            j = int(cost.argmin())
            if alive.sum() <= self.max_bones and cost[j] > 1e-3:
                break
            alive[j] = False
            removed.append(float(cost[j]))
        masked = np.where(alive, error, np.inf)
        carrier = masked.argmin(axis=1)
        self.target = [-1] * s.count
        for i, b in enumerate(used):
            self.target[b] = used[carrier[i]]
        off = masked[np.arange(len(used)), carrier]
        self.report.update(bones=[s.count, int(alive.sum())], bone_error=[round(float(x), 3) for x in np.quantile(off, (0.5, 0.9, 1))])

    # Second pass ----------------------------------------------------------------------------------------
    def apply(self, meshes: list[dict]) -> list[dict]:
        target, groups = np.array(self.target), defaultdict(list)
        for m in meshes:
            groups[m["mat"]].append(m)
        before, far_before = (sum(len(m[k]) for m in meshes) for k in ("tris", "far"))
        ratio, far_ratio = min(1.0, self.triangles / max(before, 1)), min(1.0, FAR_SHARE * self.triangles / max(far_before, 1))
        out = []
        size = float(np.ptp(np.concatenate([m["pos"] for m in meshes]), axis=0).max())
        for mat in sorted(groups):
            own = groups[mat]
            start = np.cumsum([0] + [len(m["pos"]) for m in own])
            pos, nrm, uv, w = (np.concatenate([m[k] for m in own]) for k in ("pos", "nrm", "uv", "w"))
            bones, w = merge_weights(target[np.concatenate([m["bones"] for m in own])], w)
            levels = {}
            for key, error, share in (("tris", MESH_ERROR, ratio), ("far", 2 * MESH_ERROR, far_ratio)):
                mesh = SimpleNamespace(triangles=np.concatenate([m[key] + o for m, o in zip(own, start)]), positions=pos,
                                       material=SimpleNamespace(key=None), alpha_cutout=False)
                levels[key] = G.simplify_mesh(mesh, error * size, share, lock_border=False)[0].astype(np.int64)
            out.append(dict(mat=mat, pos=pos, nrm=nrm, uv=uv, bones=bones, w=w, **levels))
        self.report["triangles"] = [before, sum(len(m["tris"]) for m in out)]
        return out

    def meshes_only(self, meshes: list[dict]) -> list[dict]:
        """One pass for a character whose skeleton must stay as it is."""
        self.target = list(range(1 + max(int(m["bones"].max()) for m in meshes)))
        return self.apply(meshes)

    def pieces_only(self, meshes: list[dict]) -> list[dict]:
        """meshes_only for a model nailed together from loose planks and ropes, which no edge collapse can reduce."""
        out = [{**m, **dict.fromkeys(("tris", "far"), loose_pieces(m["pos"], m["bones"][:, 0], m["tris"]))} for m in meshes]
        return self.meshes_only([m for m in out if len(m["tris"])])

    def finish(self, dsa: bytes) -> bytes:
        """Drops the bones nothing uses, one track per kept bone, and thins the keys of every clip."""
        s, c, target = Skeleton(dsa), F.read_character(dsa), self.target
        kept = sorted(set(target) - {-1})
        new = {b: i for i, b in enumerate(kept)}
        parent = []
        for b in kept:
            p = s.parent[b]
            while p >= 0 and p not in new:
                p = s.parent[p]
            parent.append(new.get(p, -1))
        size = float(np.max(np.array(s.info[6:9]) - np.array(s.info[3:6])))
        rest_t, rest_q = local(*(x[kept] for x in s.world(np.zeros((1, 0, 3)), np.zeros((1, 0, 4)), rest=True)), parent)
        bones = [F.CHAR_BONE.pack(parent[i], i, *s.rows[b][2:14], *rest_t[0, i], *rest_q[0, i], s.rows[b][21])
                 for i, b in enumerate(kept)]
        keys, anims, placed, rates = bytearray(), [], {}, {}
        for a in s.anims:
            row = list(a)
            if a[6] not in placed:
                t, q = local(*(x[kept] for x in s.world(*s.clip(a))), parent)
                t, q, rate = thin(t, q, parent, a[3], a[4], KEY_ERROR * size)
                scale = max(float(np.abs(t).max()) / 32767.0, 1e-6)
                data = np.zeros(t.shape[:2], KEY)
                data["q"], data["t"] = np.rint(q * 32767), np.rint(t / scale)
                placed[a[6]] = (len(keys), len(t), rate, scale)
                keys += data.tobytes()
            row[6], row[1], row[3], row[5] = placed[a[6]]
            rates[a[0]] = round(row[3], 1)
            anims.append(F.CHAR_ANIM.pack(*row))
        info = list(s.info)
        info[1] = info[2] = len(kept)
        batches = [F.SKIN_BATCH.pack(*r[:7], *(new[target[b]] if i < r[1] else 0 for i, b in enumerate(r[7:])))
                   for r in c.section("SBAT", F.SKIN_BATCH)]
        spheres = c.section("BSP1", F.CHAR_BONE_SPHERE, required=False)
        spheres = [F.CHAR_BONE_SPHERE.pack(*spheres[b]) for b in kept] if spheres else []
        moved = {"INFO": ([F.CHAR_INFO.pack(*info)], 1), "BONE": (bones, len(bones)), "SBAT": (batches, len(batches)),
                 "BSP1": (spheres, len(spheres)),
                 "ANIM": (anims, len(anims)), "KEYS": ([bytes(keys)], len(keys) // KEY.itemsize)}
        for tag, layout, at in (("DMY1", F.CHAR_DUMMY, 1), ("BDV1", F.CHAR_HIT_VOLUME, 0), ("HITV", F.CHAR_HIT_VOLUME, 0)):
            rows = c.section(tag, layout, required=False)
            if rows:
                moved[tag] = ([layout.pack(*r[:at], new[target[r[at]]], *r[at + 1:]) for r in rows], len(rows))
        w = F.ContainerWriter(F.CHAR_MAGIC, c.version)
        for tag in c.sections:
            data, count = moved.get(tag, ([c.section(tag)[0]], c.section(tag)[1]))
            w.add_section(tag, b"".join(data), count)
        out = w.build()
        self.report.update(bytes=[len(dsa), len(out)], key_bytes=[len(s.keys) * KEY.itemsize, len(keys)], batches=len(batches),
                           rates=rates)
        return out


def loose_pieces(pos: np.ndarray, bones: np.ndarray, tris: np.ndarray, least: float = 0.45, thin: float = 0.07) -> np.ndarray:
    """The triangles without the pieces nowhere longer than `least` metres and without the edges of `thin` planks."""
    at, piece = np.unique(np.column_stack([pos.round(3), bones]), axis=0, return_inverse=True)
    piece = piece.ravel()[tris]
    lead = np.arange(len(at))
    while True:                                      # the smallest vertex of every connected piece
        low = lead[piece].min(axis=1)
        after = lead.copy()
        np.minimum.at(after, piece.ravel(), np.repeat(low, 3))
        after = after[after]
        if np.array_equal(after, lead):
            break
        lead = after
    keep = np.zeros(len(tris), bool)
    own = lead[piece[:, 0]]
    for k in np.unique(own):
        sel = np.flatnonzero(own == k)
        points = np.unique(at[piece[sel]].reshape(-1, at.shape[1])[:, :3], axis=0)
        axes = np.linalg.svd(points - points.mean(0), full_matrices=False)[2]
        size = np.ptp(points @ axes.T, axis=0)
        if size.max() < least:
            continue
        a, b, c = (pos[tris[sel, i]] for i in range(3))
        n = np.cross(b - a, c - a)
        n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)
        keep[sel] = True if len(axes) < 3 or size[2] > thin or size[1] < 4 * size[2] else np.abs(n @ axes[2]) > 0.7
    return tris[keep]


def local(t: np.ndarray, q: np.ndarray, parent: list[int]) -> tuple[np.ndarray, np.ndarray]:
    """Poses [frame, bone] relative to `parent` from places and rotations [bone, frame] in the model."""
    lt, lq = t.copy(), q.copy()
    for b, p in enumerate(parent):
        if p >= 0:
            back = q[p] * [-1, -1, -1, 1]
            lt[b], lq[b] = turn(back, t[b] - t[p]), product(back, q[b])
    lt, lq = np.swapaxes(lt, 0, 1), np.swapaxes(lq, 0, 1)
    for i in range(1, len(lq)):  # keep the signs continuous for the interpolation
        lq[i, (lq[i] * lq[i - 1]).sum(1) < 0] *= -1
    return lt, lq / np.maximum(np.linalg.norm(lq, axis=2, keepdims=True), 1e-9)


def places(t: np.ndarray, q: np.ndarray, parent: list[int]) -> tuple[np.ndarray, np.ndarray]:
    """The inverse of `local`."""
    wt, wq = np.swapaxes(t, 0, 1).copy(), np.swapaxes(q, 0, 1).copy()
    for b, p in enumerate(parent):
        if p >= 0:
            wt[b], wq[b] = wt[p] + turn(wq[p], wt[b]), product(wq[p], wq[b])
    return wt, wq


def thin(t: np.ndarray, q: np.ndarray, parent: list[int], rate: float, length: float, most: float):
    """The keys of a clip at the lowest rate that keeps every joint within `most` of its own frames."""
    frames = len(t)
    if frames < 4 or length <= 0:
        return t, q, rate
    at_t, at_q = places(t, q, parent)
    for wanted in RATES:
        count = max(2, int(round(length * wanted)) + 1)
        if count >= frames:
            break
        few = sample(t, q, np.linspace(0, frames - 1, count))
        back_t, back_q = places(*sample(*few, np.linspace(0, count - 1, frames)), parent)
        # A joint's own turn moves what hangs on it: add the end of a half-metre lever.
        swing = np.sqrt(np.maximum(0, 1 - (back_q * at_q).sum(-1) ** 2)) * 2 * 0.5
        if np.quantile((np.linalg.norm(back_t - at_t, axis=-1) + swing).max(axis=0), 0.95) <= most:
            return *few, (count - 1) / length
    return t, q, rate


def sample(t: np.ndarray, q: np.ndarray, at: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    """Poses between frames as the runtime makes them: linear, rotations normalised, the short way round."""
    i = np.minimum(at.astype(np.int64), len(t) - 1)
    j, f = np.minimum(i + 1, len(t) - 1), (at - i)[:, None, None]
    b = np.where((q[i] * q[j]).sum(2, keepdims=True) < 0, -q[j], q[j])
    r = q[i] * (1 - f) + b * f
    return t[i] * (1 - f) + t[j] * f, r / np.maximum(np.linalg.norm(r, axis=2, keepdims=True), 1e-9)


def merge_weights(bones: np.ndarray, weights: np.ndarray, least: float = 0.04) -> tuple[np.ndarray, np.ndarray]:
    """One slot per bone; influences under `least` go to the others."""
    bones, weights = bones.copy(), weights.copy()
    for k in range(1, 4):
        for j in range(k):
            same = (bones[:, k] == bones[:, j]) & (weights[:, k] > 0)
            weights[same, j] += weights[same, k]
            weights[same, k] = 0
    small = weights < least
    small[np.arange(len(weights)), weights.argmax(1)] = False
    weights[small] = 0
    bones[weights <= 0] = 0
    # An unused slot names the vertex's main bone, so no palette carries a bone for it.
    main = bones[np.arange(len(bones)), weights.argmax(1)]
    bones = np.where(weights > 0, bones, main[:, None])
    return bones, weights / weights.sum(1, keepdims=True)

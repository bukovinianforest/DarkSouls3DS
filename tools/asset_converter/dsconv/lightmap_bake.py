"""Lightmaps that hold what the original shows (source_look), not what its lightmap textures store.

The port draws texture * (lightmap + vertex colour * ambient(N)) * 2. The original multiplies its lightmap by the
environment cube in the direction of the normal and by the vertex colour, and runs the sum through haze and tone curve.
All of that is constant per lightmap texel, so the converter does it: a mesh is drawn into its own lightmap to learn the
normal and the vertex colour of every texel. The ambient keeps what is left where the lightmap is black, the display of
the hemisphere light, which depends on the normal alone; the texel holds the rest.
"""
from __future__ import annotations

import logging
from collections import Counter
from dataclasses import dataclass, replace

import numpy as np
from scipy.spatial import cKDTree

from . import coords, formats as F, source_look
from .materials import BLACK_LIGHTMAP

_LOG = logging.getLogger(__name__)

LOOKUP_SIZE = 32    # a lightmap that is a table of light by normal

VIEW = 32.0         # m: what the player sees from a place; a sky dome is larger than the map in it
DARKEST = 0.05      # share of the map's surface that may be darker than the ambient alone
CHUNK = 2_000_000   # candidate texels rasterised at once
TOUCHED = 1e-4


def rasterise(uv: np.ndarray, triangles: np.ndarray, values: np.ndarray, width: int, height: int) -> np.ndarray:
    """(h, w, k + 1): the sum of `values` (n, k) interpolated over the texels each triangle covers, and the count.

    `uv` in texture units, v down (the image's row order), repeating. A texel whose centre is only within half a texel
    of the triangle counts TOUCHED: slivers and borders are not lost, but what really covers a texel decides.
    """
    out = np.zeros((height * width, values.shape[1] + 1))
    p = uv[triangles].astype(np.float64) * (width, height)                        # (m, 3, 2)
    keep = np.isfinite(p).all((1, 2))
    keep[keep] = np.ptp(p[keep], axis=1).max(1) <= 2 * max(width, height)
    p, triangles = p[keep], triangles[keep]
    lo = np.floor(p.min(1) - 0.5).astype(np.int64)
    size = np.ceil(p.max(1) + 0.5).astype(np.int64) - lo
    count = size.prod(1)
    start = 0
    while start < len(p):
        stop = max(start + 1, int(np.searchsorted(np.cumsum(count[start:]), CHUNK)) + start)
        n = count[start:stop]
        tri = np.repeat(np.arange(start, stop), n)
        k = np.arange(len(tri)) - np.repeat(np.cumsum(n) - n, n)
        cell = lo[tri] + np.stack([k % size[tri, 0], k // size[tri, 0]], 1)
        a, b, c = (p[tri, i] for i in range(3))
        q = cell + 0.5
        area = (b[:, 0] - a[:, 0]) * (c[:, 1] - a[:, 1]) - (c[:, 0] - a[:, 0]) * (b[:, 1] - a[:, 1])
        flat = np.abs(area) < 1e-9
        w = np.empty((len(tri), 3))
        inside, covered = np.ones(len(tri), bool), np.ones(len(tri), bool)
        for i, (s, e) in enumerate(((b, c), (c, a), (a, b))):                     # weight of the corner opposite s-e
            cross = (e[:, 0] - s[:, 0]) * (q[:, 1] - s[:, 1]) - (e[:, 1] - s[:, 1]) * (q[:, 0] - s[:, 0])
            w[:, i] = np.where(flat, 1 / 3, cross / np.where(flat, 1, area))
            reach = np.abs(e - s).sum(1) * 0.5                                    # half a texel across the edge
            inside &= flat | (cross * np.sign(area) >= -reach)
            covered &= ~flat & (cross * np.sign(area) >= 0)
        w = np.clip(w[inside], 0, None)
        w /= np.maximum(w.sum(1, keepdims=True), 1e-9)
        cell, tri = cell[inside], tri[inside]
        at = (cell[:, 1] % height) * width + cell[:, 0] % width
        amount = np.where(covered[inside], 1.0, TOUCHED)
        v = np.einsum("nk,nkj->nj", w, values[triangles[tri]]) * amount[:, None]
        for j in range(values.shape[1]):
            out[:, j] += np.bincount(at, v[:, j], len(out))
        out[:, -1] += np.bincount(at, amount, len(out))
        start = stop
    return out.reshape(height, width, -1)


def spread(image: np.ndarray, known: np.ndarray, rings: int = 8) -> np.ndarray:
    """Fills unknown texels from known 8-neighbours, ring by ring, the rest with the mean: filtering and mip levels read
    a little past the borders of a chart."""
    image, known = np.where(known[..., None], image, 0.0), known.copy()
    if not known.any():
        return image
    mean = image[known].mean(0)
    for _ in range(rings):
        if known.all():
            return image
        total, seen = np.zeros_like(image), np.zeros(known.shape)
        for dy in (-1, 0, 1):
            for dx in (-1, 0, 1):
                total += np.roll(image, (dy, dx), (0, 1))
                seen += np.roll(known, (dy, dx), (0, 1))
        new = ~known & (seen > 0)
        image[new] = total[new] / seen[new][:, None]
        known |= new
    image[~known] = mean
    return image


class FloorTones:
    """The frame's ToneMapBank row next to a surface. The game takes the row of the floor the player stands on and never
    the one of the part it draws (DarkSoulsRemastered.exe 0x24DDD0, 0x2D1E70), so a surface gets the nearest floor's."""

    STEP = 3.0      # m between the samples of a floor

    def __init__(self, floors, rows: dict[str, int]):
        """`floors`: collision.CollisionData; `rows`: MSB collision part -> its tone map row."""
        row = np.array([rows.get(p.name, -1) for p in floors.parts] or [-1])[floors.tri_part]
        walked = (row >= 0) & (floors.tri_flags & 1 > 0)
        corners, row = floors.vertices[floors.triangles[walked]].astype(np.float64), row[walked]
        longest = np.linalg.norm(corners - np.roll(corners, 1, 1), axis=2).max(1, initial=0)
        parts = np.clip(np.ceil(longest / self.STEP), 1, 16).astype(int)
        points, tones = [np.zeros((0, 3))], [np.zeros(0, int)]
        for n in np.unique(parts):
            i, j = (np.array([(i, j) for i in range(n) for j in range(n - i)]).T + 1 / 3) / n
            points.append((np.stack([i, j, 1 - i - j], 1) @ corners[parts == n]).reshape(-1, 3))
            tones.append(np.repeat(row[parts == n], len(i)))
        self.tones = np.concatenate(tones)
        self.tree = cKDTree(np.concatenate(points)) if len(self.tones) else None

    def at(self, points: np.ndarray, area: np.ndarray | None = None) -> int | None:
        """The row next to most of the `area` of the runtime `points`; None: the map has no floor."""
        if self.tree is None or not len(points):
            return None
        return int(np.bincount(self.tones[self.tree.query(points)[1]], area).argmax())

    def of(self, inst) -> int | None:
        triangles = [coords.to_runtime_points(m.positions, inst.linear, inst.translate)[m.triangles]
                     for m in inst.model.meshes if len(m.triangles)]
        if not triangles:
            return None
        corners = np.nan_to_num(np.concatenate(triangles))
        a, b, c = corners.transpose(1, 0, 2)
        return self.at(corners.mean(1), np.linalg.norm(np.cross(b - a, c - a), axis=1))


@dataclass
class _Use:
    mesh: object            # flver_import.MeshData
    normals: np.ndarray     # runtime space, unit length
    area: np.ndarray        # of each triangle, square metres
    near: np.ndarray        # the same, 0 where nobody stands within VIEW
    surface: source_look.Surface


class LightmapBake:
    """`instances` with `rows` ((light, tone map, scattering) of each) become the ones to convert: a lightmap
    that parts with different rows share gets a copy per set of rows. `surface(mesh)` gives a material's response,
    `lightmap(name)` a texture's RGBA8 texels or None. `places`: (n, 3) runtime positions of the map's characters and
    player starts; what is near them decides the light the eye adapts to and the map's mean material."""

    def __init__(self, look: source_look.Look, strength: float, surface, lightmap, places: np.ndarray | None = None):
        self.look, self.strength = look, float(strength)
        self.places = cKDTree(places) if places is not None and len(places) else None
        self.surface, self.lightmap = surface, lightmap
        self.uses: dict[tuple, list[_Use]] = {}             # (source lightmap, rows)
        self.names: dict[str, tuple] = {}                   # exported lightmap -> the same key
        self.across: dict[tuple, np.ndarray] = {}           # tables: the horizontal axis of their second coordinate
        self.images: dict[str, np.ndarray | None] = {}
        self.ambient = np.zeros((3, 4))                     # ENVL's layout and scale
        self.response = np.zeros((2, 11))                   # sum over the map's surfaces by area: near ones, all

    def prepare(self, instances: list, rows: list[tuple]) -> list:
        seen: dict[int, list] = {}                          # tone row -> [(colours, luminance, area, near) of a mesh]
        placed = []
        for inst, row in zip(instances, rows, strict=True):
            uses = []
            for mesh in inst.model.meshes:
                if mesh.material.key.type == F.MAT_UNLIT:
                    uses.append(None)
                    continue
                normals = coords.to_runtime_normals(mesh.normals.astype(np.float64), inst.linear)
                a, b, c = coords.to_runtime_points(mesh.positions, inst.linear, inst.translate)[mesh.triangles.T]
                area = 0.5 * np.linalg.norm(np.cross(b - a, c - a), axis=1)
                middle = np.nan_to_num((a + b + c) / 3)
                near = area if self.places is None else area * (
                    self.places.query(middle, distance_upper_bound=VIEW)[0] < np.inf)
                use = _Use(mesh, normals, area, near, self.surface(mesh))
                name = mesh.material.key.lightmap
                seen.setdefault(row[1], []).append(self._measure(use, name, row))
                if name:
                    self.uses.setdefault((name, row), []).append(use)
                uses.append((name, row) if name else None)
            placed.append(uses)
        for tone, meshes in seen.items():
            colours, bright, area, near = (np.concatenate(x) for x in zip(*meshes))
            area = near if near.sum() > 0 else area
            if area.sum() > 0:
                self.look.luminance[tone] = float(bright @ area / area.sum())
                order = np.argsort(bright)
                at = np.searchsorted(np.cumsum(area[order]) / area.sum(), source_look.SHADES)
                self.look.shades[tone] = colours[order[np.minimum(at, len(order) - 1)]]
        self._name()
        self._ambient()
        exported = {key: name for name, key in self.names.items()}
        return [self._variant(inst, uses, exported) for inst, uses in zip(instances, placed)]

    def _table(self, name: str) -> bool:
        """No picture in it: one value for every surface that uses it, whatever its texture coordinates."""
        if name not in self.images:
            image = self.images[name] = None if name == BLACK_LIGHTMAP else self.lightmap(name)
            if image is None and name != BLACK_LIGHTMAP:
                _LOG.warning("lightmap %s missing", name)
        image = self.images[name]
        return image is None or int(np.ptp(image[..., :3].reshape(-1, 3), axis=0).max()) <= 4

    def _constant(self, name: str) -> np.ndarray | None:
        """The one value of a table's source: None where the material has no lightmap, so nothing dims its light."""
        return None if self.images[name] is None else self.images[name][..., :3].reshape(-1, 3).mean(0) / 255

    def _measure(self, use: _Use, name: str, row: tuple) -> tuple[np.ndarray, ...]:
        middle = use.mesh.triangles
        normals = use.normals[middle].mean(1)
        normals /= np.maximum(np.linalg.norm(normals, axis=1, keepdims=True), 1e-9)
        value = None
        if name:
            if self._table(name):
                value = self._constant(name)
            else:
                image = self.images[name]
                at = np.nan_to_num(use.mesh.uv1[middle].mean(1)) % 1.0
                value = image[(at[:, 1] * image.shape[0]).astype(int) % image.shape[0],
                              (at[:, 0] * image.shape[1]).astype(int) % image.shape[1], :3] / 255.0
        colour = self.look.colour(row[0], normals, use.surface, value, use.mesh.colors[middle, :3].mean(1))
        seen = colour * self.look.scatter(row[2]).through(0.0)[0] ** source_look.GAMMA @ source_look.LUMINANCE
        s = use.surface
        response = np.array([*s.albedo, *s.mirror, s.scatter, s.occlusion, s.roughness, s.glow, 1])
        self.response += np.outer((use.near.sum(), use.area.sum()), response)
        return colour, seen, use.area, use.near

    def record(self) -> source_look.Record:
        total = self.response[0] if self.response[0, -1] > 0 else self.response[1]
        albedo, mirror, rest = np.split(total[:-1] / max(total[-1], 1e-9), [3, 6])
        surface = source_look.Surface(albedo, float(rest[0]), mirror, *map(float, rest[1:]))
        return source_look.Record(self.strength, surface, self.ambient, self.look.luminance, self.look.shades)

    def _name(self) -> None:
        taken = Counter()
        for key in sorted(self.uses, key=lambda k: (k[0], -sum(float(u.area.sum()) for u in self.uses[k]), k[1])):
            name, n = key[0], taken[key[0]]
            taken[name] += 1
            stem = "lit_none" if name == BLACK_LIGHTMAP else name
            self.names[stem if n == 0 and stem == name else f"{stem[:27]}_k{n}"] = key
        if len(self.names) != len(self.uses):
            raise ValueError("two lightmaps got one name")

    def _factor(self, row: tuple, surface, normals, lightmap, vertex=1.0) -> np.ndarray:
        colour = self.look.colour(row[0], normals, surface, lightmap, vertex)
        return self.look.factor(colour, row[1], row[2], surface)

    def _ambient(self) -> None:
        """One table of light by normal for the whole map: ENVL is chosen by the player's place, the original's light on
        a wall is not. It is what an unlit wall of the darkest twentieth of the map shows, so hardly a texel would have
        to take light away; the brighter materials have the difference in their lightmaps."""
        directions, dark = source_look.sphere(), {}
        for (_, row), uses in self.uses.items():
            for use in uses:
                key = (row, id(use.surface))
                if key not in dark:
                    dark[key] = [self._factor(row, replace(use.surface, glow=0.0), directions, np.zeros(3)), 0.0]
                dark[key][1] += float(use.near.sum())
        if dark:
            light, area = (np.array(x) for x in zip(*dark.values()))
            order = np.argsort((light @ source_look.LUMINANCE).mean(1))
            share = np.cumsum(area[order] + 1e-9)
            wanted = 0.5 * light[order[np.searchsorted(share, DARKEST * share[-1])]]
            fit = source_look.fit_sh(directions, wanted)
            fit[:, 3] -= np.max(directions @ fit[:, :3].T + fit[:, 3] - wanted, axis=0)        # nowhere above it
            self.ambient = fit

    def _variant(self, inst, uses: list, exported: dict):
        meshes = []
        for mesh, use in zip(inst.model.meshes, uses):
            if use is not None:
                material = replace(mesh.material, key=replace(mesh.material.key, lightmap=exported[use]))
                mesh = replace(mesh, material=material)
                if self._table(use[0]):
                    n = coords.to_runtime_normals(mesh.normals.astype(np.float64), inst.linear)
                    mesh.uv1 = self._table_uv(n, self._across(use))
            meshes.append(mesh)
        return replace(inst, model=replace(inst.model, meshes=meshes))

    def _across(self, key: tuple) -> np.ndarray:
        if key not in self.across:
            directions = source_look.sphere()
            fit = source_look.fit_sh(directions, self._factor(key[1], self.uses[key][0].surface, directions,
                                                              self._constant(key[0])))
            side = source_look.LUMINANCE @ fit[:, [0, 2]]
            length = float(np.linalg.norm(side))
            self.across[key] = side / length if length > 1e-6 else np.array([1.0, 0.0])
        return self.across[key]

    @staticmethod
    def _table_uv(normals: np.ndarray, across: np.ndarray) -> np.ndarray:
        """Up and the main horizontal direction of the light: both linear in the normal, so they interpolate."""
        inside = 1 - 1 / LOOKUP_SIZE
        return np.stack([0.5 + 0.5 * inside * normals[:, 1],
                         0.5 + 0.5 * inside * (normals[:, [0, 2]] @ across)], 1).astype(np.float32)

    def is_table(self, name: str) -> bool:
        return self._table(self.names[name][0])

    def source(self, name: str) -> str:
        """The game's texture an exported lightmap is made of; "" when it is calculated alone."""
        key = self.names.get(name)
        return name if key is None else "" if key[0] == BLACK_LIGHTMAP else key[0]

    def image(self, name: str) -> np.ndarray:
        """RGBA8 texels as the port's combiner takes them: half of light / 1.0."""
        key = self.names[name]
        table = self._table(key[0])
        light = self._table_image(key) if table else self._texels(key)
        old = 0.0 if self.images[key[0]] is None else (
            self._constant(key[0]) if table else self.images[key[0]][..., :3] / 255.0)
        out = np.full((*light.shape[:2], 4), 255, np.uint8)
        out[..., :3] = np.rint(255 * np.clip((1 - self.strength) * 0.5 * old + self.strength * light, 0, 1))
        return out

    def _under(self, normals: np.ndarray, vertex) -> np.ndarray:
        return vertex * np.maximum(normals @ self.ambient[:, :3].T + self.ambient[:, 3], 0.0)

    def _table_image(self, key: tuple) -> np.ndarray:
        size, across = LOOKUP_SIZE, self._across(key)
        at = ((np.arange(size) + 0.5) / size * 2 - 1) * size / (size - 1)
        side, up = np.meshgrid(at, at, indexing="ij")
        rest = np.sqrt(np.maximum(1 - up ** 2 - side ** 2, 0.0)).ravel()
        total = [float(u.area.sum()) for u in self.uses[key]]
        mean = np.average([u.surface.albedo for u in self.uses[key]], axis=0, weights=total)
        middle = min(self.uses[key], key=lambda u: float(np.abs(u.surface.albedo - mean).sum())).surface
        shown = 0.0
        for sign in (-1, 1):                                       # the horizontal direction the table does not know
            n = np.stack([side.ravel() * across[0] - sign * rest * across[1], up.ravel(),
                          side.ravel() * across[1] + sign * rest * across[0]], 1)
            n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9)
            shown = shown + 0.5 * (0.5 * self._factor(key[1], middle, n, self._constant(key[0])) - self._under(n, 1.0))
        return np.maximum(shown, 0.0).reshape(size, size, 3)

    def _texels(self, key: tuple) -> np.ndarray:
        texels = self.images[key[0]][..., :3] / 255.0
        height, width = texels.shape[:2]
        total, count = np.zeros((height, width, 3)), np.zeros((height, width))
        for use in self.uses[key]:
            sums = rasterise(use.mesh.uv1, use.mesh.triangles, np.column_stack([use.normals, use.mesh.colors[:, :3]]),
                             width, height)
            lit = sums[..., -1] > 0
            n = sums[lit]
            vertex = n[:, 3:6] / n[:, 6:]
            normals = n[:, :3] / np.maximum(np.linalg.norm(n[:, :3], axis=1, keepdims=True), 1e-9)
            shown = 0.5 * self._factor(key[1], use.surface, normals, texels[lit], vertex) - self._under(normals, vertex)
            total[lit] += np.maximum(shown, 0.0) * n[:, 6:]
            count[lit] += n[:, 6]
        return spread(total / np.maximum(count, 1e-9)[..., None], count > 0)

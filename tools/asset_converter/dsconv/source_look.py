"""What the original's shaders show of a surface: light, distance haze and tone curve, as a factor on the texture.

Everything is read from the executable (SHA-256 7316a495...) and its shader binders, statically; the knowledge base rows
are in docs/LIGHTING_ARCHITECTURE.md, "The game's formula". Per colour channel, before the frame filter:

    albedo   = (texture * g_DiffuseMapColor * vertex colour)^2.2
    colour   = albedo * (k * cube(N) * envDif) + mirror * (k * specular cube(R) * envSpc)    the environment
    colour  *= 1.5 * lightmap^2                                                              surfaces with a lightmap
    colour  += albedo * 1.5 * hemisphere(N) + glow
    shown    = colour^(1/2.2) * T(z) + L(z)                                                  LightScatteringBank
    display  = curve(shown^2.2 * key / clamp(adapted luminance)) ^ (1/2.2)                   ToneMapBank

The landscape and the objects take the area's own cube EnvDif_mNN_xxx (k = 3) that the part's LightBank row names, the
characters the numbered cube of the floor (GI_EnvDif_*, k = 1). LightBank colours are linearised: (rgb * percent)^2.2.
The row's three directional lights reach neither: this executable's surface shaders have none. Light and scattering rows
are the drawn part's, the tone map row is the frame's: the one of the floor the player stands on.

The port multiplies the texture by a light in display space (combiner: texture * light * 2), so what it needs is
display / texture for the material's mean colour: `Look.factor`. The mirror part depends on the eye; it is averaged over
the views of a surface (`Mirror`). Not included, because they are not constant: shadows, ambient occlusion of the
screen, bump maps and the frame's clustered point lights.
"""
from __future__ import annotations

import json
import logging
import re
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np

from . import bc6h
from .map_zones import base_map

_LOG = logging.getLogger(__name__)

SHADES = (0.1, 0.3, 0.5, 0.7, 0.9)    # by area

# How far a map goes from the port's earlier look (0) to the game's formula (1). The Asylum, the Burg and Firelink have
# the look their owner settled, and the lower Burg is one map of the game with the upper one, so the border would show.
# New Londo at the game's darkness was found unreadable. The formula alone leaves most maps darker than pictures of the
# game itself (the reason is not found): each map has the share whose mean brightness is nearest to those, 0, 1/4 or 1/2.
HALF = 0.5
STRENGTH = {"m18_01_00_00": 0.0, "m10_01_00_00": 0.0, "m10_02_00_00": 0.0, "m10_03_00_00": 0.0, "m16_00_00_00": 0.0,
            "m11_00_00_00": 0.25, "m12_00_00_00": 0.25, "m13_00_00_00": 0.25, "m13_02_00_00": 0.25, "m14_01_00_00": 0.25,
            "m13_01_00_00": 0.25, "m15_01_00_00": 0.25}


def strength(map_id: str) -> float:
    return STRENGTH.get(map_id, HALF)


LUMINANCE = np.array([0.212672904, 0.715152204, 0.0721750036])
LIGHTMAP_MUL, LIGHTMAP_POW, HEMISPHERE_MUL = 1.5, 2.0, 1.5     # RVA 0x1AC6104, 0x1AC6108, 0x1AC6120
AREA_CUBE, NUMBERED_CUBE = 3.0, 1.0                            # gFC_LightProbeParam.x: RVA 0x1E94F0, 0x1E9A30
GAMMA = 2.2
# Tone curve of FRPG_Fil_HDR_PBL, mode 0 (RVA 0x457580).
CURVE_A, CURVE_B, CURVE_C, CURVE_D, CURVE_E, CURVE_F, CURVE_WHITE = 0.1, 0.3, 0.1, 0.25, 0.02, 0.3, 4.0
ALBEDO = 0.18                                                  # of the matt surface `Look` calculates with by default
GLOW = 10.0                                                    # of 1 - g_Specular alpha: gFC_MaterialOverrideParams.w

# LightScatteringBank -> shader constants (RVA 0x55EAF0): per unit of lsBetaRay and of lsBetaMie.
RAY = np.array([0.0006971389520913363, 0.0011788902338594198, 0.002444546902552247])       # 0x1378FB0
MIE = np.array([0.00574059784412384, 0.007399687077850103, 0.01051431242376566])           # 0x1378FD0
RAY_DASH = np.array([4.160741445957683e-05, 7.035983435343951e-05, 0.0001458981423638761])  # 0x1378FA0
MIE_DASH = np.array([0.0013337875716388226, 0.001734457560814917, 0.002497619017958641])    # 0x1378FC0
FALL_OFF = 2.08136892                                          # exponent base 2, in the pixel shader


def curve(x):
    """0..1 linear, before the final ^(1/2.2)."""
    def f(v):
        return ((v * (CURVE_A * v + CURVE_C * CURVE_B) + CURVE_D * CURVE_E) /
                (v * (CURVE_A * v + CURVE_B) + CURVE_D * CURVE_F)) - CURVE_E / CURVE_F
    return np.clip(f(np.maximum(x, 0.0)) / f(CURVE_WHITE), 0.0, 1.0)


@dataclass(frozen=True)
class Scatter:
    """One LightScatteringBank row as the shader uses it. `towards_light` is a runtime-space unit vector."""
    beta: np.ndarray
    dash_ray: np.ndarray
    dash_mie: np.ndarray
    g: float
    distance: float
    reflectance: np.ndarray
    sun: np.ndarray
    blend: float
    towards_light: np.ndarray

    def through(self, z: float, cos=0.0) -> tuple[np.ndarray, np.ndarray]:
        """(factor on, addition to) a display-space colour `z` metres away; `cos` = view direction . light's travel
        direction reversed: 1 when the eye looks into the light."""
        cos = np.asarray(cos, np.float64)[..., None]
        fex = np.exp2(-self.beta * (z * self.distance * FALL_OFF))
        phase = (1 - self.g ** 2) * (1 + self.g - 2 * self.g * cos) ** -1.5
        light = (self.dash_ray * (1 + cos ** 2) + self.dash_mie * phase) * self.sun
        added = np.where(self.beta > 0, light * (1 - fex) / np.maximum(self.beta, 1e-12), 0.0)
        return 1 - self.blend + self.blend * fex * self.reflectance, self.blend * added


CLEAR = Scatter(np.zeros(3), np.zeros(3), np.zeros(3), 0.0, 0.0, np.ones(3), np.zeros(3), 0.0,
                np.array([0.0, 1.0, 0.0]))


def _rgb(r, g, b, percent) -> np.ndarray:
    return np.array([r, g, b], np.float64) / 255 * (float(percent) / 100)


def scatter_from_fields(f) -> Scatter:
    """`f(field) -> value` with Soulstruct's DS1 LIGHT_SCATTERING_BANK field names."""
    ray, mie = float(f("RayleighCoefficient")), float(f("MieCoefficient"))
    rx, ry = np.radians(float(f("LightRotationX"))), np.radians(float(f("LightRotationY")))
    # The constant is the direction the light travels in, game space; the view vector it meets points at the eye.
    towards = -np.array([np.sin(ry) * np.cos(rx), -np.sin(rx), np.cos(ry) * np.cos(rx)]) * (1, 1, -1)
    return Scatter(ray * RAY + mie * MIE, ray * RAY_DASH, mie * MIE_DASH, float(f("ScatteringDirection")),
                   float(f("DistanceMultiplier")) / 100,
                   _rgb(f("SurfaceReflectanceRed"), f("SurfaceReflectanceGreen"), f("SurfaceReflectanceBlue"),
                        f("SurfaceReflectanceAlpha")),
                   _rgb(f("LightRed"), f("LightGreen"), f("LightBlue"), f("LightAlpha")),
                   float(f("ScatteringCoefficient")) / 100, towards)


# ------------------------------------------------------------------------------------------------ cubes

class Cube:
    """Light by direction: the six faces of an environment cube, linear, above 1 included."""

    def __init__(self, faces):
        self.faces = np.stack(faces).astype(np.float32)            # +X -X +Y -Y +Z -Z, (6, n, n, 3)

    def at(self, directions: np.ndarray) -> np.ndarray:
        """`directions`: (n, 3) runtime space, any length."""
        x, y, z = d = directions.T * np.array([[1.0], [1.0], [-1.0]])
        axis = np.abs(d).argmax(0)
        major = d[axis, np.arange(d.shape[1])]
        face = axis * 2 + (major < 0)
        # The face axes of envlight._face_directions.
        across, down = np.choose(face, [-z, z, x, x, x, -x]), np.choose(face, [-y, -y, z, -z, -y, -y])
        n = self.faces.shape[1]
        column, row = (np.clip(((v / np.maximum(np.abs(major), 1e-9) + 1) * 0.5 * n).astype(int), 0, n - 1)
                       for v in (across, down))
        return self.faces[face, row, column].astype(np.float64)


def cube_directions(size: int) -> np.ndarray:
    """Runtime direction of every texel of a Cube, (6 * size * size, 3)."""
    from .envlight import _face_directions
    return np.concatenate([d.reshape(-1, 3) for d in _face_directions(size)]) * (1.0, 1.0, -1.0)


def sphere(count: int = 512) -> np.ndarray:
    """Even directions over the sphere (Fibonacci)."""
    i = np.arange(count) + 0.5
    y = 1 - 2 * i / count
    a = np.pi * (1 + 5 ** 0.5) * i
    r = np.sqrt(1 - y * y)
    return np.stack([r * np.cos(a), y, r * np.sin(a)], 1)


def fit_sh(directions: np.ndarray, values: np.ndarray) -> np.ndarray:
    """Least-squares a + b.n per channel: rows R, G, B as (bx, by, bz, a), the layout of ENVL and LCHR."""
    return np.linalg.lstsq(np.column_stack([directions, np.ones(len(directions))]), values, rcond=None)[0].T


class Mirror:
    """What a surface reflects of a specular cube, averaged over the directions it is seen from (weighted by the area it
    covers on the screen): `split` gives the parts F0 is multiplied with and the parts it is not, by normal."""
    ROUGHNESS = (0.2, 0.35, 0.5, 0.65, 0.8, 1.0)
    FIRST_MIP = 3                                                  # 32 pixels of 256; the shader's level is 5 at most
    SIZE = 8

    def __init__(self, mips: list[Cube], brdf: np.ndarray):
        self.mips, self.brdf, self.tables = mips, brdf, {}

    def _table(self, roughness: float) -> tuple[Cube, Cube]:
        if roughness not in self.tables:
            normals, eyes = cube_directions(self.SIZE), sphere(128)
            normals = normals / np.linalg.norm(normals, axis=1, keepdims=True)
            n, v = np.repeat(normals, len(eyes), 0), np.tile(eyes, (len(normals), 1))
            facing = (n * v).sum(1)
            weight = np.maximum(facing, 0.0)
            smooth = 1 - roughness
            bend = smooth * (np.sqrt(smooth) + roughness)
            level = len(self.mips) + self.FIRST_MIP - 3 + 1.2 * np.log2(roughness) - self.FIRST_MIP
            level = int(np.clip(round(level), 0, len(self.mips) - 1))
            seen = self.mips[level].at(n + bend * (2 * facing[:, None] * n - v - n))
            size = len(self.brdf)
            a, b = self.brdf[np.clip((weight * size).astype(int), 0, size - 1), min(int(roughness * size), size - 1)].T
            shape = (len(normals), len(eyes), -1)
            total = weight.reshape(shape[:2]).sum(1)[:, None]
            means = ((seen * (part * weight)[:, None]).reshape(shape).sum(1) / total for part in (a, b))
            self.tables[roughness] = tuple(Cube(m.reshape(6, self.SIZE, self.SIZE, 3)) for m in means)
        return self.tables[roughness]

    def split(self, roughness: float, normals: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
        at = float(np.interp(roughness, self.ROUGHNESS, range(len(self.ROUGHNESS))))
        low = min(int(at), len(self.ROUGHNESS) - 2)
        a, b = ([c.at(normals) for c in self._table(self.ROUGHNESS[i])] for i in (low, low + 1))
        return tuple(x + (y - x) * (at - low) for x, y in zip(a, b))


# ---------------------------------------------------------------------------------------------- surface

@dataclass(frozen=True)
class Surface:
    """A material's mean response, linear. `albedo` is the texture the port draws, (texture * MTD factor)^2.2."""
    albedo: np.ndarray
    scatter: float = 1.0        # of the albedo, for all light but the glow: (1 - metalness) * occlusion
    mirror: np.ndarray = field(default_factory=lambda: np.zeros(3))  # reflectance at a right angle, occlusion included
    occlusion: float = 1.0
    roughness: float = 1.0
    glow: float = 0.0           # of the albedo


MATTE = Surface(np.full(3, ALBEDO))
# What characters are made of: the median of `surface_from` over the materials of 125 of the game's enemies and NPCs, by
# area; 68 pieces of armour give nearly the same. Darker and far less of a mirror than the wet stone of some maps.
CHARACTER = Surface(np.array([0.081, 0.067, 0.051]), 0.96, np.array([0.056, 0.041, 0.037]), 1.0, 0.56)
MIN_ALBEDO = 0.01               # below it the port's factor on the texture would leave its range for any light


def surface_from(diffuse: np.ndarray, specular: np.ndarray | None, workflow: int = 0,
                 metal_gain: float = 1.0) -> Surface:
    """`diffuse`: texels the port draws, the MTD's diffuse factor in them; `specular`: g_Specular's; both (h, w, 4)
    uint8 RGBA. No g_Specular: matt, as the shaders without it (roughness 1, reflectance 0). `metal_gain`: the MTD's
    specular factor / its diffuse factor, which is what a metal's colour is multiplied with instead."""
    rgba = diffuse / 255.0
    solid = rgba[..., 3] > 0.5
    solid = solid if solid.any() else np.ones_like(solid)
    linear = rgba[..., :3][solid] ** GAMMA
    albedo = np.maximum(linear.mean(0), MIN_ALBEDO)
    if specular is None:
        return Surface(albedo)
    rows, columns = (np.arange(n) * m // n for n, m in zip(diffuse.shape, specular.shape[:2]))
    s = specular[np.ix_(rows, columns)][solid] / 255.0
    if workflow:        # g_Specular's colour is the reflectance, its alpha the roughness
        return Surface(albedo, 1.0, (s[:, :3] ** GAMMA).mean(0), 1.0, float(s[:, 3].mean()))
    metal, dielectric = s[:, 1:2], 0.2 * s[:, 2:3]
    colour = linear * (1 + (metal_gain - 1) * metal) ** GAMMA
    occlusion = float(np.median(s[:, 3]))                          # the median: a glowing window is not the whole wall
    matt = float((colour * (1 - metal)).mean(0) @ LUMINANCE / (linear.mean(0) @ LUMINANCE + 1e-9))
    return Surface(albedo, matt * occlusion, occlusion * (dielectric * (1 - metal) + colour * metal).mean(0), occlusion,
                   float(s[:, 0].mean()), GLOW * (1 - occlusion))


# ------------------------------------------------------------------------------------------------- look

@dataclass
class Look:
    """The draw parameters of one map, ready to evaluate."""
    source: object                                      # lighting_converter.SourceLighting
    cubes: dict[int, Cube]                              # EnvDif_<area>_<id>
    mirrors: dict[int, Mirror] = field(default_factory=dict)   # EnvSpc_<area>_<id>
    luminance: dict[int, float] = field(default_factory=dict)  # tone row -> mean linear luminance of its surfaces
    shades: dict[int, np.ndarray] = field(default_factory=dict)  # tone row -> SHADES of their colours, dark to bright

    def light(self, light_id: int):
        rows = self.source.lights
        return rows.get(light_id) or rows[min(rows)]

    def scatter(self, scatter_id: int) -> Scatter:
        return self.source.scatters.get(scatter_id, CLEAR)

    def tone(self, tone_id: int) -> dict:
        rows = self.source.tonemaps
        return rows.get(tone_id) or rows[min(rows)]

    def hemisphere(self, light_id: int, normals: np.ndarray) -> np.ndarray:
        row = self.light(light_id)
        top, bottom = row.top ** GAMMA, row.bottom ** GAMMA
        return HEMISPHERE_MUL * (bottom + (top - bottom) * (0.5 + 0.5 * normals[:, 1:2]))

    def colour(self, light_id: int, normals: np.ndarray, surface: Surface = MATTE, lightmap: np.ndarray | None = None,
               vertex: np.ndarray | float = 1.0, numbered: tuple | None = None) -> np.ndarray:
        """Linear colour of a surface before haze and tone curve, (n, 3). `lightmap`: the texture's 0..1 values, None:
        the material has none. `numbered`: (Cube, Mirror or None) of the floor, for characters; else the area's."""
        row = self.light(light_id)
        albedo = surface.albedo * vertex ** GAMMA
        cube, mirror = numbered or (self.cubes.get(row.env_tex), self.mirrors.get(row.spec_tex))
        env = np.zeros_like(normals)
        if cube is not None:
            env = albedo * surface.scatter * row.env_mul ** GAMMA * cube.at(normals)
        if mirror is not None and surface.mirror.any():
            scaled, constant = mirror.split(surface.roughness, normals)
            edge = min(50 * float(surface.mirror.mean()), 1.0)
            env = env + row.spec_mul ** GAMMA * (surface.mirror * scaled + edge * constant)
        env = env * surface.occlusion * (NUMBERED_CUBE if numbered else AREA_CUBE)
        if lightmap is not None:
            env = env * (LIGHTMAP_MUL * lightmap ** LIGHTMAP_POW)
        return env + albedo * (surface.scatter * self.hemisphere(light_id, normals) + surface.glow)

    def exposure(self, tone_id: int) -> float:
        tone = self.tone(tone_id)
        seen = self.luminance.get(tone_id, tone["min_adapted"])
        return tone["gray_key"] / (min(max(seen, tone["min_adapted"]), tone["max_adapted"]) + 1e-4)

    def display(self, colour: np.ndarray, tone_id: int) -> np.ndarray:
        """Screen colour of a display-space colour (after the haze) before the frame filter."""
        return curve(np.maximum(colour, 0.0) ** GAMMA * self.exposure(tone_id)) ** (1 / GAMMA)

    def factor(self, colour: np.ndarray, tone_id: int, scatter_id: int = -1, surface: Surface = MATTE) -> np.ndarray:
        """Screen colour / texture of a surface right before the eye, for its material's mean texture."""
        through, _ = self.scatter(scatter_id).through(0.0)
        return self.display(np.maximum(colour, 0.0) ** (1 / GAMMA) * through, tone_id) / surface.albedo ** (1 / GAMMA)


# ------------------------------------------------------------------------------------------------- haze

# The port's fog wall (engine/renderer/fog_curve.cpp): opaque at the draw distance of 32 m times fogEdgeDepthFactor of
# the 55 degree camera, rising from 60 % of that.
WALL_END = 22.5
WALL_BEGIN = 13.5


@dataclass(frozen=True)
class Haze:
    """One LFOG record: fog(z) = max(density * ramp(begin, end), the wall), in one display colour."""
    begin: float
    end: float
    density: float
    colour: np.ndarray
    error: float = 0.0          # rms of the display colour over the shades and distances of the fit

    def amount(self, z: np.ndarray) -> np.ndarray:
        own = self.density * np.clip((z - self.begin) / (self.end - self.begin), 0, 1)
        return np.maximum(own, np.clip((z - WALL_BEGIN) / (WALL_END - WALL_BEGIN), 0, 1))


def hazed(look: Look, colours: np.ndarray, z: float, fog, tone_id: int, scatter_id: int) -> np.ndarray:
    """Screen colours of surfaces (`colours`: linear, (n, 3)) `z` metres away, averaged over the compass. `fog`: a
    lighting_converter.FogRow or None. The plain fog comes before the scattering, its colour raised to 2.2."""
    shown = np.maximum(colours, 0.0) ** (1 / GAMMA)
    if fog is not None and fog.end > fog.begin:
        amount = np.clip(fog.strength, 0, 1) * np.clip((z - fog.begin) / (fog.end - fog.begin), 0, 1)
        shown = shown + (np.maximum(fog.rgb, 0.0) ** GAMMA - shown) * amount
    scatter = look.scatter(scatter_id)
    turn = np.arange(12) * (np.pi / 6)
    level = np.stack([np.sin(turn), np.zeros(12), np.cos(turn)], 1)
    through, added = scatter.through(z, level @ scatter.towards_light)
    return look.display(shown[:, None] * through + added, tone_id).mean(1)


def fit_haze(look: Look, fog, tone_id: int, scatter_id: int) -> Haze:
    """The port's fog that is nearest to the game's picture between the eye and the wall. Its colour is the mean of what
    the game shows at the distance where the wall is closed; begin, end and density are a search over that range."""
    shades = look.shades.get(tone_id)
    if shades is None:
        shades = np.concatenate(list(look.shades.values()) or [np.full((1, 3), ALBEDO)])
    z = np.linspace(0, WALL_END, 19)
    game = np.stack([hazed(look, shades, d, fog, tone_id, scatter_id) for d in z], 1)          # shade, distance, rgb
    colour = game[:, -1].mean(0)
    wall = np.clip((z - WALL_BEGIN) / (WALL_END - WALL_BEGIN), 0, 1)
    bare = hazed(look, shades, 0.0, None, tone_id, scatter_id)[:, None]        # what the lightmaps hold
    begin, end, density = (g.ravel() for g in np.meshgrid(                     # fog can begin behind the eye
        [-60.0, -30, -15, -7.5, *np.arange(0, 15, 1.5)], [15.0, 20, 25, 32, 40, 60, 90, 150], np.linspace(0, 1, 41),
        indexing="ij"))
    amount = np.maximum(density[:, None] * np.clip((z - begin[:, None]) / (end - begin)[:, None], 0, 1), wall)
    port = bare + (colour - bare) * amount[:, None, :, None]                                   # row, shade, distance
    error = ((port - game) ** 2).mean((1, 2, 3))
    best = int(np.argmin(error + 1e-9 * np.arange(len(error))))                                # the thinnest of equals
    return Haze(float(begin[best]), float(end[best]), float(density[best]), colour, float(np.sqrt(error[best])))


def _brdf(game_root: Path) -> np.ndarray:
    """The split-sum table, [n.v][roughness] -> (factor on F0, constant)."""
    from soulstruct.containers import TPF
    for tex in TPF.from_path(game_root / "other" / "envlight.tpf").textures:
        if tex.stem == "DFG_def_000":
            return np.frombuffer(bytes(tex.data)[128:], np.float16).reshape(256, 256, 2).astype(np.float64)
    raise ValueError("other/envlight.tpf has no DFG_def_000")


def load_numbered(game_root: Path, map_id: str) -> dict[int, tuple[Cube, Mirror | None]]:
    """The floors' own cubes, GI_EnvDif_<map>_<id> and GI_EnvSpc_<map>_<id>_0, by environment event id."""
    from soulstruct.containers import TPF, Binder
    base = base_map(map_id)
    path = game_root / "map" / base[:3] / f"GI_EnvM_{base[:3]}.tpfbhd"
    out: dict[int, tuple] = {}
    if not path.is_file():
        return out
    brdf, mirrors = _brdf(game_root), {}
    for entry in Binder.from_path(path).entries:
        for tex in TPF.from_bytes(entry.data).textures:
            m = re.fullmatch(rf"gi_env(dif|spc)_{base[:6]}_(\d{{4}})(_0)?", tex.stem.lower())
            if m is None:
                continue
            kind, number, data = m.group(1), int(m.group(2)), bytes(tex.data)
            if kind == "dif":
                out[number] = (Cube(bc6h.decode_cube(data)[0]), None)
            else:
                mirrors[number] = Mirror([Cube(f) for f in bc6h.decode_cube(data, Mirror.FIRST_MIP)], brdf)
    return {k: (cube, mirrors.get(k)) for k, (cube, _) in out.items()}


def load_look(game_root: Path, map_id: str, source) -> Look:
    """The cubes the map's LightBank rows name; the DLC map has its own file before the area's."""
    from soulstruct.containers import TPF
    area = base_map(map_id)[:3]
    look, brdf = Look(source, {}), _brdf(game_root)
    named = {f"envdif_{area}_{r.env_tex:03d}": (0, r.env_tex) for r in source.lights.values()}
    named |= {f"envspc_{area}_{r.spec_tex:03d}": (Mirror.FIRST_MIP, r.spec_tex) for r in source.lights.values()}
    for stem in [f"{area}dlc_9999"] * map_id.startswith("m12_01") + [f"{area}_9999"]:
        path = game_root / "map" / area / f"{stem}.tpf.dcx"
        for tex in TPF.from_path(path).textures if path.is_file() else ():
            mip, number = named.pop(tex.stem.lower(), (None, None))
            if number is None:
                continue
            levels = [Cube(faces) for faces in bc6h.decode_cube(bytes(tex.data), mip)]
            if mip:
                look.mirrors[number] = Mirror(levels, brdf)
            else:
                look.cubes[number] = levels[0]
    for name in sorted(named):
        _LOG.warning("%s: LightBank names %s, not in the area's textures", map_id, name)
    return look


# ----------------------------------------------------------------------------------------------- record

RECORD_FILE = "source_look.json"    # next to scene.dsm: how it was lit, for the lighting.dsl that has to match


@dataclass
class Record:
    strength: float = 0.0       # 0: converted without the game's light
    surface: Surface = MATTE    # mean of the map's materials, for parts without a lightmap
    ambient: np.ndarray = field(default_factory=lambda: np.zeros((3, 4)))  # what the scene's ENVL rows were blended to
    luminance: dict[int, float] = field(default_factory=dict)
    shades: dict[int, np.ndarray] = field(default_factory=dict)
    tones: dict[str, int] = field(default_factory=dict)     # map piece or object -> ToneMapBank row of the frame there

    def write(self, map_dir: Path) -> dict:
        def plain(v):
            return v.tolist() if isinstance(v, np.ndarray) else v
        data = {"strength": self.strength, "surface": {k: plain(v) for k, v in vars(self.surface).items()},
                "ambient": self.ambient.tolist(), "luminance": {str(k): v for k, v in sorted(self.luminance.items())},
                "shades": {str(k): plain(v) for k, v in sorted(self.shades.items())}, "tones": self.tones}
        map_dir.mkdir(parents=True, exist_ok=True)
        (map_dir / RECORD_FILE).write_text(json.dumps(data, indent=1) + "\n")
        return data

    @classmethod
    def read(cls, map_dir: Path) -> Record:
        path = map_dir / RECORD_FILE
        if not path.is_file():
            return cls()
        data = json.loads(path.read_text())
        surface = Surface(**{k: np.array(v) if isinstance(v, list) else v for k, v in data["surface"].items()})
        return cls(data["strength"], surface, np.array(data["ambient"]),
                   {int(k): v for k, v in data["luminance"].items()},
                   {int(k): np.array(v) for k, v in data["shades"].items()}, data["tones"])

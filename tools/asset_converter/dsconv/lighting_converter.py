"""Source lighting for characters and atmosphere -> maps/<map>/lighting.dsl (DSL1, optional file).

Inputs (all read-only):
  - param/DrawParam/aNN_DrawParam.parambnd.dcx, slot 0: LightBank, FogBank, PointLightBank, ToneMapBank;
  - map/MapStudio/<map>.msb: Light events (point light id + region position) and the draw-param ids of
    every collision part (ambient light, fog, point light, tone map);
  - map/mNN/GI_EnvM_mNN.tpfbhd: the same GI_EnvDif cube fits the scene converter uses (envlight.py).

Field semantics come from the game's own paramdef descriptions (soulstruct
param_field_japanese_descriptions.txt): colA = "RGB倍率[%]" (colour multiplier in percent), FOG degRotW =
"強度" (strength, "normally 100, 0 = no fog"), POINT_LIGHT dwindleBegin/End = attenuation start/end [m].
What is inferred or approximated on top of that is listed in `PROVENANCE` and written to the report;
docs/LIGHTING_ARCHITECTURE.md explains each choice.

Nothing here changes scene.dsm or collision.dsc. The runtime (src/lighting) reads lighting.dsl when
it exists; without it the renderer keeps its original SH-only path.
"""
from __future__ import annotations

import json
import logging
import re
import struct
import zlib
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np

from . import formats as F, source_look
from .gamedir import map_file

_LOG = logging.getLogger(__name__)

LIGHTING_MAGIC = F.fourcc("DSL1")
LIGHTING_VERSION = 1
LIGHTING_FILE = "lighting.dsl"
SECOND_LOOKS = {"m15_01_00_00": 1}     # DrawParam slot a map's script switches to: event 11510400, the dark Anor Londo
SECOND_FILE = "lighting_1.dsl"
TINT_COLOUR = 0.5

# map_id, exposure, env_gain, zone/char-light/fog/point counts, blend_seconds, default_light, default_fog,
# max_point_lights, fog_tail_fraction, flags, reserved[4]
LIGHT_INFO = struct.Struct("<16sffIIIIfIIIfI4I")
# collision part name, records (0xFFFF none): character light, character fog, world fog; source ids (light,
# fog, point, tone map), flags
LIGHT_ZONE = struct.Struct("<16sHHHhhhhH")
# source LightBank row, SH rows R,G,B (xyz linear, w constant; world/runtime space, runtime units), env scale RGB,
# key direction (unit, towards the light, runtime space), key colour (runtime units), reserved[2]
CHAR_LIGHT = struct.Struct("<i12f3f3f3f2I")
# source FogBank row, begin [m], end [m], density at end (0..1), colour (display 0..1), flags
FOG_RECORD = struct.Struct("<i3f3fI")
# MSB collision name, actual ToneCorrectBank row, brightness RGB, contrast RGB, saturation/hue/SFX.
TONE_BINDING = struct.Struct("<16si9f")
TONE_FIELDS = ("BrightnessRed", "BrightnessGreen", "BrightnessBlue",
               "ContrastRed", "ContrastGreen", "ContrastBlue", "SaturationCorrection", "HueCorrection", "SFXMultiplier")
assert TONE_BINDING.size == 56
# position (runtime), colour (runtime units), fade begin/end [m], PointLightBank row, MSB light index, flags, name
POINT_LIGHT = struct.Struct("<3f3fffiHH24s")
for _s, _n in ((LIGHT_INFO, 80), (LIGHT_ZONE, 32), (CHAR_LIGHT, 96), (FOG_RECORD, 32), (POINT_LIGHT, 64)):
    assert _s.size == _n, (_s.format, _s.size, _n)

NO_RECORD = 0xFFFF
NO_DEFAULT = 0xFFFFFFFF
FOG_ACTIVE = 1
ZONE_HAS_LIGHT, ZONE_HAS_FOG, ZONE_HAS_WORLD_FOG = 1, 2, 4

# Engine-side choices (not source data; documented in docs/LIGHTING_ARCHITECTURE.md).
BLEND_SECONDS = 1.0        # zone-to-zone interpolation time
MAX_POINT_LIGHTS = 4       # per character, strongest first
LAMP_ROW = 30              # Cast Light: the PointLightBank row of the caster's light is his floor's + 30 (native 0x3BB8F0)
# calibrate_exposure gives every map the same mean brightness, which lights up a map the game keeps dark (New Londo
# 0.739 instead of 0.383) and holds one back whose eye adaptation goes further (Depths 0.336 instead of 0.405). These maps
# take the game's tone map instead, scaled so that the Burg, Firelink and the Asylum (whose look is settled)
# keep their calibrated exposure on average.
TONE_MAP_EXPOSURE_MAPS = frozenset({"m10_00_00_00", "m16_00_00_00"})
TONE_MAP_DISPLAY = 0.219   # irradiance shown for a tone-mapped source irradiance of 1 (Burg, Firelink, Asylum: 0.207-0.235)
# The renderer's fog wall hides everything past the draw distance behind the plain fog colour. The game's fog never gets
# denser than the row's strength: at 40 % a dark hall shows 60 % of its far wall. Under a roof that wall is near black, so
# there the fog is stored as bright as the game lets it get. A row of strength 0 keeps its own (dark) colour for the wall
# and draws nothing nearer. Maps with a sky behind the fog keep the plain colour.
ENCLOSED_MAPS = frozenset({"m10_00_00_00"})
SURFACE_ALBEDO = 0.18      # assumed mean reflectance
LUMINANCE = np.array([0.212673, 0.715152, 0.072175])  # the weights of the same shader
FOG_COLOR = (0.06, 0.065, 0.08)  # pipeline.FOG_COLOR: what a zone without a record shows on a map without a sky picture
FOG_TAIL_FRACTION = 0.25   # the last quarter of the draw distance still fades out (hides the far plane)

PROVENANCE = {
    "LightBank colours/directions/hemisphere/envDif multipliers": "extracted (paramdef: RGB x colA %)",
    "collision ambient_light_id selects the character LightBank row": "inferred (rows are named "
        "'B1キャラ(最初の牢)' = character (first cell) etc. and only collisions reference them)",
    "directional angle convention": "inferred (Soulstruct Euler XYZ on +Z = travel direction; with it the "
        "500 % light comes from above; azimuth handedness not verified against the game)",
    "hemisphere = lerp(bottom, top, 0.5 + 0.5 n.y)": "inferred (paramdef: 'largest for upward surfaces, "
        "decreasing to sideways')",
    "secondary directionals and point lights folded into L1 SH": "approximate (least-squares L1 of the "
        "clamped cosine: 0.25 + 0.5 n.L); the strongest directional is evaluated per vertex",
    "point light attenuation linear from dwindleBegin to dwindleEnd": "inferred (paramdef names only)",
    "point lights evaluated once per character centre": "approximate",
    "envDif cube = GI_EnvDif of the collision's environment event": "approximate (LightBank envDif id "
        "500/510 does not resolve to a texture in the converted data; the scene's env choice is kept)",
    "exposure (source units -> runtime units)": "approximate calibration: one global constant so the mean "
        "character irradiance over all zones equals the existing pipeline's (no tone mapping on the PICA)",
    "fog begin/end/colour/strength": "extracted (paramdef); linear ramp and density = strength/100: inferred",
    "fog colour in display units = 2 x exposure x colour": "approximate (same calibration as characters)",
    "collision fog row is the characters' fog; it is the world's fog only if a map piece uses the same "
    "row": "inferred (row 35 'カラス降り場_character' is referenced by collisions only; map pieces carry "
        "their own fog ids, which the scene format does not keep per batch)",
    "zone blend time, light bound, fog tail": "engine choice (not in the source)",
    "ToneCorrectBank": "extracted per collision tone_correction_id; runtime LDR affine approximation, "
        "not original HDR shader equivalence; unsupported hue is diagnosed",
    "ToneMap/LightScattering/LensFlare/Shadow/DoF banks": "unsupported (no post-processing, "
        "no shadow maps on this renderer)",
    "specular (SpecularLight, SpecularBakedLight, envSpc)": "unsupported (no per-pixel lighting)",
}


class LightingError(RuntimeError):
    pass


# ---------------------------------------------------------------------------------------------- source

@dataclass
class DirLight:
    rot_x: float
    rot_y: float
    rgb: np.ndarray          # 0..1 * colA/100 (source units)


@dataclass
class LightRow:
    row: int
    name: str
    dirs: list[DirLight]
    top: np.ndarray
    bottom: np.ndarray
    env_mul: np.ndarray      # envDif colour * colA/100
    env_tex: int
    spec_mul: np.ndarray = field(default_factory=lambda: np.zeros(3))  # envSpc colour * colA/100
    spec_tex: int = 0


@dataclass
class FogRow:
    row: int
    name: str
    begin: float
    end: float
    strength: float          # degRotW / 100
    rgb: np.ndarray          # colour * colA/100 (source units)


@dataclass
class PointRow:
    row: int
    name: str
    fade_begin: float
    fade_end: float
    rgb: np.ndarray          # colour * colA/100


@dataclass
class SourceLighting:
    lights: dict[int, LightRow] = field(default_factory=dict)
    fogs: dict[int, FogRow] = field(default_factory=dict)
    points: dict[int, PointRow] = field(default_factory=dict)
    tonemaps: dict[int, dict] = field(default_factory=dict)
    tonecorrects: dict[int, tuple[float, ...]] = field(default_factory=dict)
    scatters: dict[int, source_look.Scatter] = field(default_factory=dict)


def _rgb(r, g, b, a) -> np.ndarray:
    return np.array([r, g, b], dtype=np.float64) / 255.0 * (float(a) / 100.0)


def light_row_from_fields(row: int, name: str, f) -> LightRow:
    """`f(field) -> value` with Soulstruct's DS1 LIGHT_BANK field names."""
    dirs = []
    for i in range(3):
        p = f"BakedLight{i}"
        dirs.append(DirLight(float(f(p + "RotationX")), float(f(p + "RotationY")),
                             _rgb(f(p + "Red"), f(p + "Green"), f(p + "Blue"), f(p + "Alpha"))))
    top = _rgb(f("TopDownLightRed"), f("TopDownLightGreen"), f("TopDownLightBlue"), f("TopDownLightAlpha"))
    bottom = _rgb(f("BottomUpLightRed"), f("BottomUpLightGreen"), f("BottomUpLightBlue"), f("BottomUpLightAlpha"))
    env = _rgb(f("DiffuseLightRed"), f("DiffuseLightGreen"), f("DiffuseLightBlue"), f("DiffuseLightAlpha"))
    spec = _rgb(f("SpecularLightRed"), f("SpecularLightGreen"), f("SpecularLightBlue"), f("SpecularLightAlpha"))
    return LightRow(row, name, dirs, top, bottom, env, int(f("DiffuseLightTextureID")), spec,
                    int(f("SpecularLightTextureID0")))


def fog_row_from_fields(row: int, name: str, f) -> FogRow:
    return FogRow(row, name, float(f("FogStartDistance")), float(f("FogEndDistance")),
                  float(f("RotationW")) / 100.0, _rgb(f("Red"), f("Green"), f("Blue"), f("Alpha")))


def point_row_from_fields(row: int, name: str, f) -> PointRow:
    return PointRow(row, name, float(f("FadeStartDistance")), float(f("FadeEndDistance")),
                    _rgb(f("PointLightRed"), f("PointLightGreen"), f("PointLightBlue"), f("PointLightAlpha")))


def draw_param_path(game_root: Path, map_id: str) -> Path:
    return game_root / "param" / "DrawParam" / f"a{map_id[1:3]}_DrawParam.parambnd.dcx"


def load_draw_params(path: Path, slot_index: int = 0) -> SourceLighting:
    """One slot (0 or 1) of the area's DrawParam binder. Soulstruct's entry-name regex expects bare names; DSR
    binders store full paths, so the prefix is made optional before loading (read-only use)."""
    if not path.exists():
        raise LightingError(f"DrawParam binder not found: {path}")
    import soulstruct.darksouls1ptde.params.draw_param.drawparambnd as dpb
    dpb._DRAW_PARAM_FILE_NAME_RE = re.compile(r"(?:.*\\)?([ms]\d\d|default)(_\d)?(_\w+)\.param")
    from soulstruct.darksouls1r.params.draw_param import DrawParamBND
    bnd = DrawParamBND.from_path(path)
    slot = bnd.draw_params_1 if slot_index else bnd.draw_params_0
    if not slot:
        raise LightingError(f"{path.name}: no DrawParam tables in slot {slot_index}")
    out = SourceLighting()

    def rows(bank):
        table = slot.get(bank)
        return {} if table is None else table.rows

    for rid, r in rows("LightBank").items():
        out.lights[int(rid)] = light_row_from_fields(int(rid), r.Name, lambda k, r=r: getattr(r, k))
    for rid, r in rows("LightScatteringBank").items():
        out.scatters[int(rid)] = source_look.scatter_from_fields(lambda k, r=r: getattr(r, k))
    for rid, r in rows("FogBank").items():
        out.fogs[int(rid)] = fog_row_from_fields(int(rid), r.Name, lambda k, r=r: getattr(r, k))
    for rid, r in rows("PointLightBank").items():
        out.points[int(rid)] = point_row_from_fields(int(rid), r.Name, lambda k, r=r: getattr(r, k))
    for rid, r in rows("ToneMapBank").items():
        out.tonemaps[int(rid)] = {"name": r.Name, "gray_key": float(r.OverallBrightness),
                                  "min_adapted": float(r.MinimumAdaptationBrightness),
                                  "max_adapted": float(r.MaximumAdaptationBrightness)}
    for rid, r in rows("ToneCorrectBank").items():
        out.tonecorrects[int(rid)] = tuple(float(getattr(r, k)) for k in TONE_FIELDS)
    return out


@dataclass
class ZoneSource:
    name: str                 # MSB collision part name
    light_id: int
    fog_id: int
    point_id: int
    tonemap_id: int
    env_id: int | None
    tonecorrect_id: int = -1  # distinct MSB field, never inferred from tone_map_id
    scatter_id: int = -1


@dataclass
class LightEvent:
    index: int
    name: str
    point_id: int
    pos: np.ndarray           # runtime space
    part: str | None


def load_msb_lighting(msb) -> tuple[list[ZoneSource], list[LightEvent]]:
    zones = []
    for p in msb.collisions:
        env = getattr(p, "environment_event", None)
        zones.append(ZoneSource(p.name, int(p.ambient_light_id), int(p.fog_id), int(p.point_light_id),
                                int(p.tone_map_id), int(env.entity_id) if env is not None else None,
                                int(p.tone_correction_id), int(getattr(p, "scattered_light_id", -1))))
    lights = []
    for i, e in enumerate(msb.lights):
        r = e.attached_region
        if r is None:
            continue
        t = r.translate
        lights.append(LightEvent(i, e.name, int(e.point_light_id), np.array([t.x, t.y, -t.z], np.float64),
                                 e.attached_part.name if e.attached_part is not None else None))
    return zones, lights


# ------------------------------------------------------------------------------------------ conversion

def direction_to_light(rot_x: float, rot_y: float) -> np.ndarray:
    """Unit vector towards the light in runtime space. The light travels along R(rx, ry, 0) * +Z (game
    space, Soulstruct's Euler convention, as MSB part rotations); runtime mirrors Z."""
    rx, ry = np.radians(rot_x), np.radians(rot_y)
    travel = np.array([np.cos(rx) * np.sin(ry), -np.sin(rx), np.cos(rx) * np.cos(ry)])
    to_light = -travel
    to_light[2] = -to_light[2]
    return to_light / np.linalg.norm(to_light)


def l1_add_directional(sh: np.ndarray, rgb: np.ndarray, to_light: np.ndarray):
    """Least-squares L1 projection of rgb * max(0, n.L): 0.25 rgb + 0.5 rgb (n.L)."""
    sh[:, :3] += 0.5 * np.outer(rgb, to_light)
    sh[:, 3] += 0.25 * rgb


def l1_add_hemisphere(sh: np.ndarray, top: np.ndarray, bottom: np.ndarray):
    """lerp(bottom, top, 0.5 + 0.5 n.y) is linear in n: exact in L1."""
    sh[:, 1] += 0.5 * (top - bottom)
    sh[:, 3] += 0.5 * (top + bottom)


def key_index(row: LightRow) -> int:
    """The directional light evaluated per vertex: the strongest one (ties: lowest index)."""
    strength = [float(d.rgb.max()) for d in row.dirs]
    return int(np.argmax(strength))


def source_mean(row: LightRow, cube_mean: np.ndarray) -> np.ndarray:
    """Mean irradiance over the sphere, per channel, in source units (no point lights)."""
    m = 0.5 * (row.top + row.bottom) + row.env_mul * cube_mean
    for d in row.dirs:
        m = m + 0.25 * d.rgb
    return m


@dataclass
class EnvTable:
    ids: list[int]                       # sorted env ids, index = scene ENVL index
    coeffs: dict[int, np.ndarray]        # cube fit (source units), (3, 4)
    mean: dict[int, np.ndarray]
    gain: float                          # the scene converter's gain

    def index(self, env_id: int | None) -> int:
        return self.ids.index(env_id) if env_id in self.ids else 0  # -1 -> MapInfo default_env (0)

    def mean_of(self, env_id: int | None) -> np.ndarray:
        if not self.ids:
            return np.full(3, 0.6)  # pipeline's flat fallback: 0.3 = 0.5 * gain * mean with gain 1
        return self.mean[self.ids[self.index(env_id)]]


def env_table_from(envs: dict, ambient_target: float) -> EnvTable:
    ids = sorted(envs)
    max_mean = max((float(envs[e].mean_rgb.mean()) for e in ids), default=1.0)
    gain = ambient_target / max(max_mean, 1e-3)  # identical to pipeline.py
    return EnvTable(ids, {e: envs[e].coeffs for e in ids}, {e: envs[e].mean_rgb for e in ids}, gain)


@dataclass
class GameLight:
    """What the scene next to the file was lit with (source_look.Record) and the means to calculate the rest of it."""
    record: source_look.Record
    look: source_look.Look
    numbered: dict[int, tuple]       # environment event id -> (Cube, Mirror)
    wall: tuple = FOG_COLOR          # the scene's own fog colour (the mean of its sky): a zone without a record shows it

    def shown(self, zone: ZoneSource, world: bool, lightmap: float | None = None) -> np.ndarray:
        """Display / texture by normal (source_look.sphere) of a character, or of the map's mean material (`world`)."""
        n = source_look.sphere()
        own, surface = None, self.record.surface
        if not world:
            own = self.numbered.get(zone.env_id) or self.numbered.get(min(self.numbered, default=None))
            surface = source_look.CHARACTER
        lm = None if lightmap is None else np.full((len(n), 1), lightmap)
        colour = self.look.colour(zone.light_id, n, surface, lm, numbered=own)
        return self.look.factor(colour, zone.tonemap_id, zone.scatter_id, surface)

    def light(self, zone: ZoneSource, world: bool) -> np.ndarray:
        """L1 fit by normal, in runtime units, of the light the game shows on a character, or on the map's mean material
        for the parts without a lightmap (`world`)."""
        return source_look.fit_sh(source_look.sphere(), 0.5 * self.shown(zone, world))


@dataclass
class FirstSet:
    """What a map's second set of lights starts from. The game puts it on the lightmaps, the characters and the objects
    alike; the port's lightmaps hold the first set. So everything keeps its first look, times the change the game's
    formula gives between the sets (the mean over the normals, by channel)."""
    game: GameLight
    lights: dict[tuple, tuple]       # (part, world) -> its LCHR record

    @classmethod
    def of(cls, game: GameLight, first: ConvertedLighting) -> FirstSet:
        return cls(game, {(r[0], world): first.char_lights[r[1]]
                          for world, records in ((False, first.zones), (True, first.world_zones)) for r in records})

    def change(self, second: GameLight, zone: ZoneSource, world: bool, lightmap: float | None = None) -> np.ndarray:
        was, now = (g.shown(zone, world, lightmap).mean(0) for g in (self.game, second))
        return now / np.maximum(was, 1e-3)

    def tint(self, second: GameLight, zone: ZoneSource) -> int:
        """LTNT: for the surfaces with a lightmap, 0xAABBGGRR with 128 = as they are. The port's lightmaps are less
        coloured than the formula's first set (source_look.STRENGTH), so they take the full change of the brightness and
        half (as an exponent) of the change of the colour; with all of it a grey hall turned deep blue."""
        change = self.change(second, zone, True, 0.5)
        level = float(change @ LUMINANCE)
        r, g, b = np.clip(np.rint(128 * level * (change / level) ** TINT_COLOUR), 0, 255).astype(int)
        return int(0xFF000000 | b << 16 | g << 8 | r)


@dataclass
class ConvertedLighting:
    map_id: str
    exposure: float
    env_gain: float
    zones: list[tuple]           # (name, light_rec, fog_rec, world_fog_rec, light_id, fog_id, point_id, tonemap_id, flags)
    char_lights: list[tuple]     # (row, sh(3,4), env_scale(3), key_dir(3), key_rgb(3))
    fogs: list[tuple]            # (row, begin, end, density, rgb(3), flags)
    points: list[tuple]          # (pos, rgb, fade_begin, fade_end, row, msb_index, flags, name)
    report: dict
    world_zones: list[tuple] = field(default_factory=list)  # optional LWRL; same record layout as LZON
    flames: list[tuple] = field(default_factory=list)  # optional LFLM; bounded visual emitter records
    tones: list[tuple] = field(default_factory=list)  # optional LTON, source ToneCorrectBank bindings
    lamps: list[tuple] = field(default_factory=list)  # optional LLMP: as points, Cast Light's per floor row
    tints: list[int] = field(default_factory=list)  # optional LTNT: one per world_zones record, second sets only


def tone_bindings(src: SourceLighting, zones: list[ZoneSource]) -> list[tuple]:
    records = []
    names = set()
    for z in zones:
        if z.tonecorrect_id < 0:
            continue
        if z.name in names or len(z.name.encode("ascii")) >= 16:
            raise LightingError(f"invalid/duplicate tone zone: {z.name}")
        names.add(z.name)
        values = src.tonecorrects.get(z.tonecorrect_id)
        if values is None:
            raise LightingError(f"{z.name}: required ToneCorrectBank {z.tonecorrect_id} missing")
        if len(values) != 9 or not np.isfinite(values).all():
            raise LightingError(f"{z.name}: invalid ToneCorrectBank {z.tonecorrect_id}")
        records.append((z.name, z.tonecorrect_id, *values))
    return records


def pack_tones(records: list[tuple]) -> bytes:
    return b"".join(TONE_BINDING.pack(F.fixed_str(n, 16), row, *v) for n, row, *v in records)


def add_source_tones(data: bytes, src: SourceLighting, zones: list[ZoneSource]) -> bytes:
    """Upgrade an existing DSL without recalibrating or changing any existing section payload.

    Used for a narrow private-bundle refresh; normal convert/build_file writes the same LTON.
    Refuse a mismatched MSB rather than attach a tone row to an unrelated collision.
    """
    container = F.read_container(data, LIGHTING_MAGIC, LIGHTING_VERSION)
    exported = {r[0].split(b"\0")[0].decode("ascii") for r in container.section("LZON", LIGHT_ZONE)}
    source = {z.name for z in zones}
    if exported != source:
        raise LightingError("MSB collision zones do not match existing lighting.dsl")
    tones = tone_bindings(src, zones)
    writer = F.ContainerWriter(LIGHTING_MAGIC, LIGHTING_VERSION)
    for tag in container.sections:
        if tag != "LTON":
            payload, count = container.section(tag)
            writer.add_section(tag, payload, count)
    if tones:
        writer.add_section("LTON", pack_tones(tones), len(tones))
    return writer.build()


def calibrate_exposure(zones: list[ZoneSource], src: SourceLighting, envs: EnvTable) -> tuple[float, dict]:
    """One global constant s (runtime units per source unit) with sum(old mean) == s * sum(new mean)
    over the collisions that select a LightBank row. 'old' is the existing pipeline's character
    ambient (0.5 * gain * cube mean), so the overall brightness stays where it was and only its
    distribution (direction, zone, colour, torches) follows the source."""
    old, new = [], []
    for z in zones:
        row = src.lights.get(z.light_id) if z.light_id > 0 else None
        if row is None:
            continue
        cube = envs.mean_of(z.env_id)
        old.append(float((0.5 * envs.gain * cube).mean()))
        new.append(float(source_mean(row, cube).mean()))
    if not new or sum(new) <= 0:
        raise LightingError("no collision references a LightBank row: nothing to calibrate against")
    s = sum(old) / sum(new)
    return s, {"collisions": len(new), "old_mean": sum(old) / len(old), "source_mean": sum(new) / len(new),
               "exposure": s}


def tone_map_exposure(zones: list[ZoneSource], src: SourceLighting, envs: EnvTable) -> float:
    """Exposure that gives the map the display brightness of the game's own tone map, relative to other maps.

    FRPG_Fil_HDR_PBL multiplies the linear colour by grayKeyValue / clamp(adapted luminance, minAdaptedLum,
    maxAdapredLum) of the collision's ToneMapBank row and writes pow 1/2.2; this renderer shows light without that
    gamma. The adapted luminance is the frame's; here it is the zone's mean irradiance on a SURFACE_ALBEDO surface.
    The shader's filmic curve is left out."""
    shown, light = [], []
    for z in zones:
        row = src.lights.get(z.light_id) if z.light_id > 0 else None
        tone = src.tonemaps.get(z.tonemap_id)
        if row is None or tone is None or not 0 < tone["min_adapted"] <= tone["max_adapted"]:
            continue
        mean = source_mean(row, envs.mean_of(z.env_id))
        adapted = min(max(SURFACE_ALBEDO * float(mean @ LUMINANCE), tone["min_adapted"]), tone["max_adapted"])
        light.append(float(mean.mean()))
        shown.append((tone["gray_key"] / adapted * light[-1]) ** (1 / 2.2))
    if sum(light) <= 0:
        raise LightingError("no collision has both a LightBank and a ToneMapBank row")
    return TONE_MAP_DISPLAY * sum(shown) / sum(light)


def convert(map_id: str, src: SourceLighting, zones: list[ZoneSource], events: list[LightEvent],
            envs: EnvTable, exposure: float | None = None,
            piece_fog_ids: set[int] | None = None,
            world_zones: list[ZoneSource] | None = None, game: GameLight | None = None,
            first: FirstSet | None = None) -> ConvertedLighting:
    """`piece_fog_ids`: FogBank rows used by map pieces (None: every collision fog row also fogs the world).
    `game`: the scene has the game's light; the records take the same share of it. `first`: this is a second set."""
    warnings: list[str] = []
    calib = {}
    if exposure is None:
        exposure, calib = calibrate_exposure(zones, src, envs)
        if map_id in TONE_MAP_EXPOSURE_MAPS:
            exposure = tone_map_exposure(zones, src, envs)
            calib = dict(calib, replaced_exposure=calib["exposure"], exposure=exposure)
    s = float(exposure)
    if not np.isfinite(s) or s <= 0:
        raise LightingError(f"invalid exposure {s}")

    char_index: dict = {}
    char_lights, char_report = [], []
    fog_index: dict = {}
    fogs, fog_report = [], []

    def char_record(light_id: int, world: bool = False) -> int:
        if light_id < 0 or (light_id == 0 and not world) or light_id not in src.lights:
            if light_id > 0:
                warnings.append(f"LightBank row {light_id} missing")
            return NO_RECORD
        if light_id in char_index:
            return char_index[light_id]
        row = src.lights[light_id]
        k = key_index(row)
        sh = np.zeros((3, 4))
        l1_add_hemisphere(sh, row.top, row.bottom)
        for i, d in enumerate(row.dirs):
            if i != k:
                l1_add_directional(sh, d.rgb, direction_to_light(d.rot_x, d.rot_y))
        key = row.dirs[k]
        rec = (light_id, sh * s, row.env_mul * s / (0.5 * envs.gain),
               direction_to_light(key.rot_x, key.rot_y), key.rgb * s)
        char_index[light_id] = len(char_lights)
        char_lights.append(rec)
        char_report.append({"row": light_id, "name": row.name, "key_light": k,
                            "key": {"rot": [key.rot_x, key.rot_y], "rgb_source": key.rgb.round(4).tolist()},
                            "env_tex_id": row.env_tex, "env_mul_source": row.env_mul.round(4).tolist(),
                            "top_source": row.top.round(4).tolist(), "bottom_source": row.bottom.round(4).tolist()})
        return char_index[light_id]

    def game_light(z: ZoneSource, world: bool) -> int:
        """A record that is complete by itself: the scene's ENVL rows no longer hold a floor's own cube, and the game
        has no directional light on any surface."""
        key = (z.light_id, z.tonemap_id, z.scatter_id, None if world else z.env_id, world)
        if key in char_index:
            return char_index[key]
        share = game.record.strength
        if first is not None:
            _, sh, _, to_light, key_rgb = first.lights[z.name, world]
            change = first.change(game, z, world)
            sh, key_rgb = sh * change[:, None], key_rgb * change
        else:
            sh, to_light, key_rgb = share * game.light(z, world), np.array([0.0, 1.0, 0.0]), np.zeros(3)
        if first is None and share < 1:
            before = char_record(z.light_id, world)
            env = 0.5 * envs.gain * envs.coeffs[envs.ids[envs.index(z.env_id)]] if envs.ids else np.zeros((3, 4))
            old, env_scale, old_key = np.zeros((3, 4)), np.ones(3), np.zeros(3)      # no record: the ENVL row alone
            if before != NO_RECORD:
                _, old, env_scale, to_light, old_key = char_lights[before]
            sh = sh + (1 - share) * (old + env_scale[:, None] * env)
            key_rgb = (1 - share) * old_key
        sh[:, 3] = np.maximum(sh[:, 3], 0.0)
        char_index[key] = len(char_lights)
        char_lights.append((z.light_id, sh, np.zeros(3), to_light, key_rgb))
        char_report.append({"row": z.light_id, "tone_map": z.tonemap_id, "scattering": z.scatter_id,
                            "env": z.env_id, "world": world, "mean": sh[:, 3].round(4).tolist()})
        return char_index[key]

    def game_fog(z: ZoneSource) -> int:
        key = (z.fog_id, z.tonemap_id, z.scatter_id)
        if key in fog_index:
            return fog_index[key]
        share, row = game.record.strength, src.fogs.get(z.fog_id)
        haze = source_look.fit_haze(game.look, row, z.tonemap_id, z.scatter_id)
        begin, end, density, rgb = haze.begin, haze.end, share * haze.density, np.clip(haze.colour, 0, 1)
        if share < 1:
            before = fog_record(z.fog_id)        # the port's earlier look: a record of the maps' own parts, else the scene's
            shown = before != NO_RECORD and fogs[before][5] & FOG_ACTIVE and (not piece_fog_ids or z.fog_id in piece_fog_ids)
            rgb = share * rgb + (1 - share) * (fogs[before][4] if shown else np.array(game.wall))
        fog_index[key] = len(fogs)
        fogs.append((z.fog_id, begin, end, density, rgb, FOG_ACTIVE))
        fog_report.append({"row": z.fog_id, "tone_map": z.tonemap_id, "scattering": z.scatter_id, "begin": begin,
                           "end": end, "density": density, "rgb_display": rgb.round(4).tolist(),
                           "rms_error": round(haze.error, 4), "active": True})
        return fog_index[key]

    def fog_record(fog_id: int) -> int:
        if fog_id <= 0 or fog_id not in src.fogs:
            if fog_id > 0:
                warnings.append(f"FogBank row {fog_id} missing")
            return NO_RECORD
        if fog_id in fog_index:
            return fog_index[fog_id]
        row = src.fogs[fog_id]
        density = float(np.clip(row.strength, 0.0, 1.0))
        active = density > 0 and row.end > row.begin
        rgb = np.clip(2.0 * s * row.rgb, 0.0, 1.0)
        if map_id in ENCLOSED_MAPS and row.end > row.begin:
            rgb, active = rgb * (density or 1.0), True
        fog_index[fog_id] = len(fogs)
        fogs.append((fog_id, row.begin, row.end, density, rgb, FOG_ACTIVE if active else 0))
        fog_report.append({"row": fog_id, "name": row.name, "begin": row.begin, "end": row.end,
                           "strength": row.strength, "rgb_source": row.rgb.round(4).tolist(),
                           "rgb_display": rgb.round(4).tolist(), "active": active})
        return fog_index[fog_id]

    zone_recs, zone_report = [], []
    for z in zones:
        lr, fr = (game_light(z, False), game_fog(z)) if game else (char_record(z.light_id), fog_record(z.fog_id))
        wr = fr if fr != NO_RECORD and (game or piece_fog_ids is None or z.fog_id in piece_fog_ids) else NO_RECORD
        flags = (ZONE_HAS_LIGHT if lr != NO_RECORD else 0) | (ZONE_HAS_FOG if fr != NO_RECORD else 0) | \
                (ZONE_HAS_WORLD_FOG if wr != NO_RECORD else 0)
        zone_recs.append((z.name, lr, fr, wr, z.light_id, z.fog_id, z.point_id, z.tonemap_id, flags))
        zone_report.append({"collision": z.name, "light": z.light_id, "fog": z.fog_id, "point": z.point_id,
                            "tone_map": z.tonemap_id, "env": z.env_id, "light_record": None if lr == NO_RECORD else lr,
                            "fog_record": None if fr == NO_RECORD else fr,
                            "world_fog_record": None if wr == NO_RECORD else wr})

    world_recs, world_report = [], []
    for z in world_zones or []:
        if len(z.name.encode('ascii')) >= 16:
            raise LightingError(f'world lighting part name does not fit DSL: {z.name}')
        lr, fr = (game_light(z, True), game_fog(z)) if game else (char_record(z.light_id, True), fog_record(z.fog_id))
        flags = (ZONE_HAS_LIGHT if lr != NO_RECORD else 0) | (ZONE_HAS_WORLD_FOG if fr != NO_RECORD else 0)
        world_recs.append((z.name, lr, fr, fr, z.light_id, z.fog_id, z.point_id, z.tonemap_id, flags))
        world_report.append({'part': z.name, 'light': z.light_id, 'fog': z.fog_id,
                             'light_record': lr, 'fog_record': fr})

    points, point_report = [], []
    for e in events:
        row = src.points.get(e.point_id)
        entry = {"msb_index": e.index, "name": e.name, "point_light": e.point_id,
                 "pos_runtime": e.pos.round(3).tolist(), "part": e.part}
        if e.point_id < 0:
            entry["skipped"] = "point light id < 0 (disabled in the MSB)"
        elif row is None:
            entry["skipped"] = "PointLightBank row missing"
            warnings.append(f"light event {e.name}: PointLightBank row {e.point_id} missing")
        elif not (0 < row.fade_end <= 1000 and row.fade_end >= row.fade_begin):  # the runtime's limits
            entry["skipped"] = f"bad fade range {row.fade_begin}..{row.fade_end}"
            warnings.append(f"light event {e.name}: {entry['skipped']}")
        else:
            points.append((e.pos, row.rgb * s, max(row.fade_begin, 0.0), row.fade_end, e.point_id, e.index, 0,
                           e.name))
            entry["rgb_source"] = row.rgb.round(4).tolist()
            entry["fade"] = [row.fade_begin, row.fade_end]
        point_report.append(entry)
    lamps = [(np.zeros(3), src.points[i].rgb * s, max(src.points[i].fade_begin, 0.0), src.points[i].fade_end, i, 0, 0, "lamp")
             for i in sorted({z.point_id + LAMP_ROW for z in zones if z.point_id >= 0})
             if i in src.points and 0 < src.points[i].fade_end <= 1000 and src.points[i].fade_end >= src.points[i].fade_begin]
    if len(points) > 0xFFFF or len(zone_recs) > 0xFFFF:
        raise LightingError("too many records")

    report = {"map_id": map_id, "exposure": s, "calibration": calib, "env_gain": envs.gain,
              "env_ids": envs.ids, "provenance": PROVENANCE, "char_lights": char_report, "fogs": fog_report,
              "zones": zone_report, "point_lights": point_report,
              "counts": {"zones": len(zone_recs), "char_lights": len(char_lights), "fogs": len(fogs),
                         "point_lights": len(points), "light_events": len(events)},
              "engine": {"blend_seconds": BLEND_SECONDS, "max_point_lights": MAX_POINT_LIGHTS,
                         "fog_tail_fraction": FOG_TAIL_FRACTION},
              "warnings": warnings}
    report['world_parts'] = world_report
    if world_recs:
        report['counts']['world_parts'] = len(world_recs)
    if game:
        report["source_look"] = {"strength": game.record.strength}
    report['display_lighting'] = 'legacy; gamma2 experiment withdrawn after visual rejection'
    tones = tone_bindings(src, zones)
    report["tone_bindings"] = [{"part": r[0], "source_row": r[1],
                               "fields": dict(zip(TONE_FIELDS, r[2:]))} for r in tones]
    report["counts"]["tone_bindings"] = len(tones)
    tints = [first.tint(game, z) for z in world_zones or []] if first else []
    return ConvertedLighting(map_id, s, envs.gain, zone_recs, char_lights, fogs, points, report, world_recs, tones=tones, lamps=lamps,
                             tints=tints)


# ---------------------------------------------------------------------------------------------- writer

def build_file(c: ConvertedLighting) -> bytes:
    w = F.ContainerWriter(LIGHTING_MAGIC, LIGHTING_VERSION)
    info = LIGHT_INFO.pack(F.fixed_str(c.map_id, 16), c.exposure, c.env_gain, len(c.zones), len(c.char_lights),
                           len(c.fogs), len(c.points), BLEND_SECONDS, NO_DEFAULT, NO_DEFAULT, MAX_POINT_LIGHTS,
                           FOG_TAIL_FRACTION, 0, 0, 0, 0, 0)
    w.add_section("LINF", info, 1)
    w.add_section("LZON", b"".join(LIGHT_ZONE.pack(F.fixed_str(n, 16), lr, fr, wr, li, fi, pi, ti, fl)
                                   for n, lr, fr, wr, li, fi, pi, ti, fl in c.zones), len(c.zones))
    if c.world_zones:
        w.add_section("LWRL", b"".join(LIGHT_ZONE.pack(F.fixed_str(n,16),lr,fr,wr,li,fi,pi,ti,fl)
                                      for n,lr,fr,wr,li,fi,pi,ti,fl in c.world_zones),len(c.world_zones))
    w.add_section("LCHR", b"".join(CHAR_LIGHT.pack(row, *sh.reshape(-1), *env, *kd, *kc, 0, 0)
                                   for row, sh, env, kd, kc in c.char_lights), len(c.char_lights))
    w.add_section("LFOG", b"".join(FOG_RECORD.pack(row, b, e, d, *rgb, fl) for row, b, e, d, rgb, fl in c.fogs),
                  len(c.fogs))
    for tag, lights in (("LPNT", c.points), ("LLMP", c.lamps)):
        if lights or tag == "LPNT":
            w.add_section(tag, b"".join(POINT_LIGHT.pack(*pos, *rgb, fb, fe, row, idx, fl, F.fixed_str(name, 24))
                                        for pos, rgb, fb, fe, row, idx, fl, name in lights), len(lights))
    if c.flames:
        from .bonfire_visuals import FLAME_RECORD
        w.add_section('LFLM',b''.join(FLAME_RECORD.pack(*r) for r in c.flames),len(c.flames))
    if c.tones:
        w.add_section("LTON", pack_tones(c.tones), len(c.tones))
    if c.tints:
        w.add_section("LTNT", struct.pack(f"<{len(c.tints)}I", *c.tints), len(c.tints))
    return w.build()


def read_file(data: bytes) -> dict:
    """Parse and validate lighting.dsl (tests and tools)."""
    if len(data) < F.FILE_HEADER.size:
        raise F.FormatError("truncated header")
    magic, version, hsize, fsize, nsec, table, meta_end, crc, _ = F.FILE_HEADER.unpack_from(data, 0)
    if magic != LIGHTING_MAGIC:
        raise F.FormatError("bad magic")
    if version != LIGHTING_VERSION:
        raise F.FormatError(f"unsupported version {version}")
    if fsize != len(data) or meta_end > len(data) or hsize != F.FILE_HEADER.size:
        raise F.FormatError("bad size")
    if zlib.crc32(data[hsize:meta_end]) & 0xFFFFFFFF != crc:
        raise F.FormatError("CRC mismatch")
    secs = {}
    for i in range(nsec):
        t, o, s, n = F.SECTION_ENTRY.unpack_from(data, table + i * F.SECTION_ENTRY.size)
        secs[F.fourcc_str(t)] = (o, s, n)

    def records(tag, rec):
        o, s, n = secs[tag]
        if rec.size * n != s:
            raise F.FormatError(f"{tag}: size mismatch")
        return [rec.unpack_from(data, o + i * rec.size) for i in range(n)]

    info = records("LINF", LIGHT_INFO)[0]
    if info[-5]!=0:
        raise F.FormatError('unsupported display-lighting experiment')
    from .bonfire_visuals import FLAME_RECORD
    return {"info": info, "zones": records("LZON", LIGHT_ZONE), "char_lights": records("LCHR", CHAR_LIGHT),
            "fogs": records("LFOG", FOG_RECORD), "points": records("LPNT", POINT_LIGHT),
            "world_zones": records("LWRL", LIGHT_ZONE) if 'LWRL' in secs else [],
            "flames": records('LFLM', FLAME_RECORD) if 'LFLM' in secs else [],
            "tones": records("LTON", TONE_BINDING) if "LTON" in secs else [],
            "lamps": records("LLMP", POINT_LIGHT) if "LLMP" in secs else [],
            "tints": [r[0] for r in records("LTNT", struct.Struct("<I"))] if "LTNT" in secs else []}


def scene_fog_colour(scene_path: Path) -> tuple[float, float, float]:
    """MAP_INFO's fog colour, the mean of the map's sky pictures (pipeline.convert_map)."""
    data = scene_path.read_bytes()
    _, _, _, _, nsec, table, _, _, _ = F.FILE_HEADER.unpack_from(data, 0)
    for i in range(nsec):
        t, o, _, _ = F.SECTION_ENTRY.unpack_from(data, table + i * F.SECTION_ENTRY.size)
        if F.fourcc_str(t) == "INFO":
            return F.MAP_INFO.unpack_from(data, o)[14:17]
    raise LightingError(f"{scene_path}: no INFO section")


def check_scene_envs(scene_path: Path, envs: EnvTable, tol: float = 2e-3,
                     record: source_look.Record = source_look.Record()) -> list[str]:
    """The scene's ENVL must be the cube fits * gain * 0.5 this converter assumes (else env_scale is off), blended with
    the ambient of the game's light as far as the scene was converted with it."""
    data = scene_path.read_bytes()
    _, _, hsize, _, nsec, table, _, _, _ = F.FILE_HEADER.unpack_from(data, 0)
    problems = []
    for i in range(nsec):
        t, o, s, n = F.SECTION_ENTRY.unpack_from(data, table + i * F.SECTION_ENTRY.size)
        if F.fourcc_str(t) != "ENVL":
            continue
        for k in range(n):
            rec = F.ENV_LIGHT.unpack_from(data, o + k * F.ENV_LIGHT.size)
            env_id, sh = rec[0], np.array(rec[1:13]).reshape(3, 4)
            if env_id not in envs.coeffs:
                problems.append(f"scene env {env_id} not in the GI_EnvM binder")
                continue
            want = (1 - record.strength) * envs.coeffs[env_id] * envs.gain * 0.5 + record.strength * record.ambient
            if np.abs(want - sh).max() > tol:
                problems.append(f"scene env {env_id} differs from cube fit * gain * 0.5 by {np.abs(want - sh).max():.4f}")
        return problems
    return ["scene has no ENVL section"]


def check_collision_names(collision_path: Path, zones: list[ZoneSource]) -> list[str]:
    data = collision_path.read_bytes()
    _, _, _, _, nsec, table, _, _, _ = F.FILE_HEADER.unpack_from(data, 0)
    for i in range(nsec):
        t, o, s, n = F.SECTION_ENTRY.unpack_from(data, table + i * F.SECTION_ENTRY.size)
        if F.fourcc_str(t) != "CPRT":
            continue
        names = {F.COLL_PART.unpack_from(data, o + k * F.COLL_PART.size)[0].split(b"\0")[0].decode()
                 for k in range(n)}
        msb = {z.name[:15] for z in zones}
        return [f"collision part {nm} has no MSB draw params" for nm in sorted(names - msb)
                if not nm.startswith("o")]  # object collisions (converter --object-collision) carry none
    return ["collision file has no CPRT section"]


def convert_map(game_root: Path, map_id: str, out_dir: Path, scene: Path | None = None,
                collision: Path | None = None, exposure: float | None = None,
                bonfire_visuals: bool = False, tex3ds: Path | None = None, texture_cache: Path | None = None,
                slot: int = 0) -> dict:
    from soulstruct.darksouls1r.maps import MSB
    from . import envlight
    from .pipeline import AMBIENT_TARGET, quiet_soulstruct
    quiet_soulstruct()
    src = load_draw_params(draw_param_path(game_root, map_id), slot)
    msb = MSB.from_path(game_root / map_file(map_id))
    zones, events = load_msb_lighting(msb)
    piece_fog_ids = {int(p.fog_id) for p in msb.map_pieces}
    env_binder = game_root / "map" / map_id[:3] / f"GI_EnvM_{map_id[:3]}.tpfbhd"
    envs = env_table_from(envlight.load_env_lights(env_binder if env_binder.exists() else None, map_id),
                          AMBIENT_TARGET)
    record = source_look.Record.read(scene.parent if scene is not None else out_dir)
    world_zones = [ZoneSource(p.name, int(p.ambient_light_id), int(p.fog_id), int(p.point_light_id),
                              record.tones.get(p.name, int(p.tone_map_id)), None, scatter_id=int(p.scattered_light_id))
                   for p in [*msb.map_pieces, *msb.objects]]
    game = first = None

    def game_with(source) -> GameLight:
        look = source_look.load_look(game_root, map_id, source)
        look.luminance, look.shades = record.luminance, record.shades
        return GameLight(record, look, source_look.load_numbered(game_root, map_id),
                         scene_fog_colour(scene) if scene is not None else FOG_COLOR)
    if record.strength > 0:
        game = game_with(src)
    if slot and game:
        day = load_draw_params(draw_param_path(game_root, map_id), 0)
        was = game_with(day)
        first = FirstSet.of(was, convert(map_id, day, zones, events, envs, exposure, piece_fog_ids, world_zones, was))
    conv = convert(map_id, src, zones, events, envs, exposure, piece_fog_ids, world_zones, game, first)
    conv.report["map_piece_fog_ids"] = sorted(piece_fog_ids)
    if scene is not None:
        conv.report["scene_env_check"] = check_scene_envs(scene, envs, record=record)
    if collision is not None:
        conv.report["collision_name_check"] = check_collision_names(collision, zones)
    out_dir.mkdir(parents=True, exist_ok=True)
    if bonfire_visuals:
        from .bonfire_visuals import convert as convert_flames
        if tex3ds is None or texture_cache is None:
            raise LightingError('bonfire visuals require explicit tex3ds and texture cache paths')
        conv.flames,conv.report['bonfire_visuals']=convert_flames(game_root,map_id,out_dir,tex3ds,texture_cache)
    blob = build_file(conv)
    if slot:
        (out_dir / SECOND_FILE).write_bytes(blob)
        return conv.report
    (out_dir / LIGHTING_FILE).write_bytes(blob)
    conv.report["file"] = {"name": LIGHTING_FILE, "bytes": len(blob), "version": LIGHTING_VERSION}
    (out_dir / "lighting_report.json").write_text(json.dumps(conv.report, indent=1, ensure_ascii=False))
    return conv.report


def main(argv=None) -> int:
    import argparse
    ap = argparse.ArgumentParser(description="Write maps/<map>/lighting.dsl from the game's DrawParam + MSB.")
    ap.add_argument("--game-dir", required=True, type=Path)
    ap.add_argument("--map", default="m18_01_00_00")
    ap.add_argument("--out", required=True, type=Path, help="the converted map directory (next to scene.dsm)")
    ap.add_argument("--scene", type=Path, help="scene.dsm to cross-check ENVL against (default: <out>/scene.dsm)")
    ap.add_argument("--collision", type=Path, help="collision.dsc to cross-check part names (default: <out>/collision.dsc)")
    ap.add_argument("--exposure", type=float, help="override the calibrated exposure (runtime units per source unit)")
    ap.add_argument('--bonfire-visuals',action='store_true',help='bounded source-atlas bonfire adaptation')
    ap.add_argument('--tex3ds',type=Path)
    ap.add_argument('--texture-cache',type=Path)
    a = ap.parse_args(argv)
    logging.basicConfig(level=logging.WARNING, format="%(levelname)s %(message)s")
    scene = a.scene or (a.out / "scene.dsm")
    coll = a.collision or (a.out / "collision.dsc")
    args = (a.game_dir, a.map, a.out, scene if scene.exists() else None, coll if coll.exists() else None)
    rep = convert_map(*args, a.exposure, a.bonfire_visuals, a.tex3ds, a.texture_cache)
    if a.map in SECOND_LOOKS:
        # At the exposure of the first: how much darker it is stays as in the game.
        convert_map(*args, rep["exposure"], a.bonfire_visuals, a.tex3ds, a.texture_cache, SECOND_LOOKS[a.map])
    c = rep["counts"]
    print(f"{a.out / LIGHTING_FILE}: {rep['file']['bytes']} bytes, exposure {rep['exposure']:.4f}, "
          f"{c['zones']} zones, {c['char_lights']} character lights, {c['fogs']} fogs, "
          f"{c['point_lights']}/{c['light_events']} point lights, {len(rep['warnings'])} warnings")
    for k in ("scene_env_check", "collision_name_check"):
        for p in rep.get(k, []):
            print(f"warning: {p}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

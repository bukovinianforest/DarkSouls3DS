"""End-to-end conversion of one map: game files -> scene.dsm + collision.dsc + textures/*.t3x."""
from __future__ import annotations

import hashlib
import json
import logging
import shutil
import time
from dataclasses import dataclass, field, replace
from pathlib import Path

import numpy as np

from . import collision as C
from . import coords
from . import envlight
from . import formats as F
from . import geometry as G
from . import source_look
from . import textures as T
from .flver_import import MeshData, ModelData, load_model
from .flver_reader import read_flver
from .gamedir import MapSources, detect_game, find_map_sources
from .materials import BLACK_LIGHTMAP, MaterialKey, MeshMaterialInfo
from .profiles import Profile
from .player import DEFAULT_PLAYER

_LOG = logging.getLogger("dsconv")
CONVERTER_VERSION = "1.0.19"
AMBIENT_TARGET = 0.85        # brightest environment's mean irradiance maps to this ambient level
LIGHTMAP_GAIN = 1.0          # lightmaps are stored at 0.5 * gain: the combiner computes (lm + ambient) * diffuse * 2
FOG_COLOR = (0.06, 0.065, 0.08)
FOG_NEAR, FOG_FAR = 25.0, 80.0
BUILTIN_WHITE = "__white"
BUILTIN_MISSING = "__missing"


@dataclass
class Options:
    game_dir: Path
    map_name: str
    target: str
    profile: Profile
    out_root: Path
    cache_root: Path
    tex3ds: Path
    jobs: int = 4
    force: bool = False
    include_objects: bool = True
    include_markers: bool = True
    object_collision: bool = False   # MSB objects' physics as switchable collision parts (doors, props)
    scripted_objects: bool = False   # objects the map's events change become objs/ instances (scripted_objects)
    posed_objects: bool = False      # skinned objects that never move (corpses) become geometry (posed_objects)
    only_objects: tuple = ()         # not empty: the scene holds nothing but these MSB objects (posed_bodies)
    characters: tuple = ("c2500",)   # skinned character models converted to chars/<model>/
    char_anims: tuple = ()           # animation ids (empty: character.DEFAULT_ANIMS)
    char_anims_for: tuple = ()       # ((model, animation ids), ...): replaces char_anims for that model
    char_combat: tuple = ()          # models that get the optional combat sections (see combat_data.py)
    char_combat_variations: tuple = ()  # ((model, variation id), ...): source combat bindings without a representative NpcParam
    player: tuple = DEFAULT_PLAYER   # default c0000 outfit: DSR Knight with Broadsword and Tower Kite Shield
    sound: bool = False              # sounds.dsb (the animations' sounds) and ambience.dsb (MSB ambient regions, streamed)
    max_chunk_bytes: int = 0         # > 0: cut larger streamed chunks (the runtime reads one chunk in one block)
    gather_triangles: int = 0        # > 0: fewer triangles of a material than this join a neighbouring chunk's draw
    near_scenery: bool = False       # background meshes leave their triangles near walkable ground in the world
    far_surface: bool = False        # the far level keeps the surface of trunks (geometry._keep_surface)
    sharper_textures: bool = False   # free video memory goes to the textures seen most (textures.sharpen)
    collision_bank: str = "h"  # map collision resources: h = foot detail, l = what characters move on (see load_collision)
    collision_body_transforms: bool = False  # apply the collision bodies' own transforms (see load_collision)
    texture_areas: tuple = ()        # explicit source dependencies for cross-area scenery textures
    look_strength: float | None = None  # light of the landscape: 0 = as before 2026-12-24, 1 = the game's formula
                                        # (None: source_look.STRENGTH of the map)


@dataclass
class Report:
    data: dict = field(default_factory=dict)
    timings: dict = field(default_factory=dict)
    warnings: list = field(default_factory=list)

    def stage(self, name: str, t0: float):
        self.timings[name] = round(time.perf_counter() - t0, 3)

    def warn(self, msg: str):
        _LOG.warning(msg)
        self.warnings.append(msg)


def quiet_soulstruct():
    """Soulstruct installs its own handlers and logs layout-repair chatter at INFO; keep only errors
    (the converter reports skipped meshes itself)."""
    import soulstruct.flver  # noqa: F401  (make sure the loggers exist)
    import soulstruct.havok  # noqa: F401
    for name, lg in list(logging.root.manager.loggerDict.items()):
        if name.startswith("soulstruct") and isinstance(lg, logging.Logger):
            lg.setLevel(logging.ERROR)
            for h in list(lg.handlers):
                lg.removeHandler(h)


def _spawn_point_entities(msb):
    """Convert source MSB SpawnPointEvents using their linked region transforms."""
    entities = []
    for event in msb.spawn_points:
        region = getattr(event, "spawn_point_region", None)
        entity_id = int(getattr(event, "entity_id", -1))
        if region is None or entity_id < 0:
            continue
        entities.append((f"spawn_{entity_id}", F.ENT_SPAWN_POINT,
                         coords.game_point_to_runtime(region.translate),
                         coords.game_yaw_to_runtime(region.rotate[1]), entity_id, ""))
    return entities


def _signature(src: MapSources, opts: Options) -> str:
    h = hashlib.blake2b(digest_size=16)
    if src.map_id == "m10_01_00_00":
        from .gameplay import burg_taurus_route
        h.update(Path(burg_taurus_route.__file__).read_bytes())
    for p in sorted(src.all_inputs()):
        st = p.stat()
        h.update(f"{p.name}|{st.st_size}|{st.st_mtime_ns}\n".encode())
    from .material_source import material_paths
    for p in material_paths(src.map_dir.parent.parent):
        h.update(p.name.encode());h.update(p.read_bytes())
    h.update(json.dumps(opts.profile.as_dict(), sort_keys=True).encode())
    h.update(f"{CONVERTER_VERSION}|{T.CONVERTER_TEXTURE_VERSION}|{opts.include_objects}|{opts.include_markers}".encode())
    h.update(f"{opts.characters}|{opts.char_anims}|{opts.object_collision}|{opts.player}|{opts.sound}".encode())
    if opts.scripted_objects:
        h.update(b"scripted_objects5")
    if opts.posed_objects:
        h.update(b"posed_objects1")
    if opts.only_objects:
        h.update(b"only_objects1" + repr(sorted(opts.only_objects)).encode())
    if opts.max_chunk_bytes:
        h.update(f"|max_chunk={opts.max_chunk_bytes}".encode())
    if opts.gather_triangles:
        h.update(f"|gather={opts.gather_triangles}".encode())
    if opts.far_surface:
        h.update(b"|far_surface")
    if opts.near_scenery:
        h.update(b"|near_scenery2")
    if opts.sharper_textures:
        h.update(b"|sharper_textures")
    if opts.collision_bank != "h":
        st = src.hkx_lo.stat() if src.hkx_lo else None
        h.update(f"|collision_bank={opts.collision_bank}|{st and (st.st_size, st.st_mtime_ns)}".encode())
    if opts.collision_body_transforms:
        h.update(b"|collision_body_transforms")
    if opts.look_strength is not None:
        h.update(f"|look={opts.look_strength}".encode())
    for area in opts.texture_areas:
        if len(area)!=3 or area[0]!='m' or not area[1:].isdigit():
            raise ValueError(f"invalid texture area: {area!r}")
        for p in sorted((opts.game_dir/'map'/area).glob('*.tpf*')):
            h.update(str(p.relative_to(opts.game_dir)).encode());h.update(p.read_bytes())
    if opts.char_anims_for or opts.char_combat or opts.char_combat_variations:  # only when used: other signatures stay as they were
        h.update(f"|{opts.char_anims_for}|{opts.char_combat}|{opts.char_combat_variations}".encode())
    if opts.player:
        for p in sorted(src.chr_dir.glob("c0000*")):
            st = p.stat()
            h.update(f"{p.name}|{st.st_size}|{st.st_mtime_ns}\n".encode())
    for model in opts.characters:
        for p in sorted(src.chr_dir.glob(f"{model}.*")):
            st = p.stat()
            h.update(f"{p.name}|{st.st_size}|{st.st_mtime_ns}\n".encode())
    for f in sorted(Path(__file__).parent.glob("*.py")):
        h.update(f.read_bytes())
    return h.hexdigest()


def _builtin_image(name: str) -> np.ndarray:
    if name in (BUILTIN_WHITE, BLACK_LIGHTMAP):
        return np.full((8, 8, 4), (255, 255, 255, 255) if name == BUILTIN_WHITE else (0, 0, 0, 255), np.uint8)
    img = np.zeros((16, 16, 4), np.uint8)
    yy, xx = np.mgrid[0:16, 0:16]
    check = ((xx // 4 + yy // 4) % 2).astype(bool)
    img[..., 0] = np.where(check, 255, 60)
    img[..., 1] = 0
    img[..., 2] = np.where(check, 255, 60)
    img[..., 3] = 255
    return img


def _load_objects(msb, src: MapSources, lib: T.TextureLibrary, report: Report) -> dict[str, ModelData]:
    from soulstruct.containers import Binder

    models: dict[str, ModelData] = {}
    for name in sorted({p.model.name for p in msb.objects if p.model is not None}):
        path = src.obj_dir / f"{name}.objbnd.dcx"
        if not path.exists():
            report.warn(f"object model {name}: {path.name} not found")
            continue
        try:
            binder = Binder.from_path(path)
            flver_entry = next((e for e in binder.entries if e.name.lower().endswith(".flver")), None)
            for e in binder.entries:
                if e.name.lower().endswith(".tpf"):
                    lib.add_tpf_bytes(e.data, f"{path.name}:{e.name}", "")
            if flver_entry is None:
                report.warn(f"object model {name}: no FLVER in binder")
                continue
            models[name] = load_model(read_flver(flver_entry.data, from_bytes=True), name)
        except Exception as ex:  # one broken object must not abort the map
            report.warn(f"object model {name} failed: {type(ex).__name__}: {ex}")
    return models


def edge_fill_textures(keys) -> set[str]:
    """Scope of the ETC1A4 edge colour: diffuse maps that every sampling material alpha-tests or
    alpha-blends. An opaque sampler shows the RGB under alpha 0, so a map it shares keeps the
    production encoding; lightmaps, second layers and builtins are never in scope."""
    users: dict[str, set] = {}
    for k in keys:
        for slot, t in (("diffuse", k.diffuse), ("lightmap", k.lightmap), ("diffuse2", k.diffuse2)):
            if t:
                users.setdefault(t, set()).add((slot, k.blend))
    return {t for t, u in users.items() if not t.startswith("__") and
            all(slot == "diffuse" and blend in (F.BLEND_ALPHATEST, F.BLEND_ALPHA) for slot, blend in u)}


def _draw_groups(part) -> list[int]:
    """Draw groups of a part: with those of the floor or room it names as its parent.

    Most parented parts have no groups of their own. The corpses of the Depths, in thirteen different rooms, all carry
    the same two groups, which only two other floors show: own groups alone would hide them (assumed; the native rule
    is not known)."""
    parent = getattr(part, "draw_parent", None)
    words = C.bitset_words(getattr(part, "draw_groups", None))
    if parent is None:
        return words
    return [a | b for a, b in zip(words, C.bitset_words(getattr(parent, "draw_groups", None)))]


def _marker_model(name: str, pos_runtime: np.ndarray, size, color, key: MaterialKey) -> ModelData:
    v, n, c, t = G.make_marker_mesh(np.zeros(3, np.float32), size, color)
    # Marker vertices are built in runtime space; mirror back to game space so the common placement
    # path applies (the double mirror keeps the CCW-outward winding).
    v_game = v * coords.MIRROR
    n_game = n * coords.MIRROR
    uv = np.zeros((len(v), 2), np.float32)
    mesh = MeshData(v_game.astype(np.float32), n_game.astype(np.float32), c.astype(np.float32), uv, uv, uv,
                    t.copy(), MeshMaterialInfo(key), 0)
    return ModelData(name, [mesh], [], len(t))


def main_bank_cues(map_id: str, tae: set, fevs: list) -> tuple[set, list]:
    """Cues and FEV list of the map's main sound bank. The Burg bank leaves out the Bell Gargoyles' own cues
    (535000000..535099999 of c5350/c5352 and the bell 130300002): they are in gargoyle_sounds.dsb."""
    if map_id != "m10_01_00_00":
        return tae, fevs
    cues = {(t, i) for t, i in tae if not 535000000 <= i <= 535099999 and i not in (130300002, 888888888)}
    return cues, [f for f in fevs if f not in ("frpg_c5350", "frpg_c5352")]


def _frame_tones(msb, floors: C.CollisionData, lit_parts: list, instances: list) -> dict[str, int]:
    """ToneMapBank row the game's frame has where each map piece and object is; `instances` are those of `lit_parts`."""
    from .lightmap_bake import FloorTones
    near = FloorTones(floors, {p.name: int(p.tone_map_id) for p in msb.collisions})
    tones = {p.name: near.at(coords.game_point_to_runtime(p.translate)[None]) for p in [*msb.map_pieces, *msb.objects]}
    own = {p.name: near.of(inst) for p, inst in zip(lit_parts, instances, strict=True)}
    tones |= {name: tone for name, tone in own.items() if tone is not None}
    return {name: tone or 0 for name, tone in tones.items()}


def _light_bake(game_root: Path, map_id: str, strength: float, instances: list, tints: dict, find, places: np.ndarray,
                decode=lambda source: T.decode_dds(source.loader())[0]):
    """`find(name)`: the texture library's source of a texture, or None. `places`: see LightmapBake."""
    from .lighting_converter import draw_param_path, load_draw_params
    from .lightmap_bake import LightmapBake
    from .material_source import load_material_params, tint_texture
    mtds = {mesh.material.key.mtd for inst in instances for mesh in inst.model.meshes}
    params = load_material_params(game_root, mtds)
    surfaces: dict[tuple, source_look.Surface] = {}

    def texels(name: str, step: int = 1) -> np.ndarray | None:
        tint = tints.get(name)
        source = find(tint["source"] if tint else name) if name else None
        try:
            image = decode(source)[::step, ::step] if source is not None else None
        except Exception as ex:
            _LOG.warning("light: texture %s not decoded: %s", name, ex)
            return None
        return tint_texture(image, tint["rgb"]) if tint and image is not None else image

    def surface(mesh) -> source_look.Surface:
        key = mesh.material.key
        mtd = params.get(key.mtd.lower(), {})
        workflow, factors = int(mtd.get("g_MaterialWorkflow", 0)), [
            float(np.mean(mtd.get(f"{n}Color", 1.0))) * float(mtd.get(f"{n}ColorPower", 1.0))
            for n in ("g_SpecularMap", "g_DiffuseMap")]
        gain = factors[0] / factors[1] if factors[1] > 0 else 1.0
        known = (key.diffuse, mesh.material.specular, workflow, gain)
        if known not in surfaces:
            diffuse = texels(key.diffuse, 4)
            surfaces[known] = source_look.MATTE if diffuse is None else source_look.surface_from(
                diffuse, texels(mesh.material.specular, 4), workflow, gain)
        return surfaces[known]

    look = source_look.load_look(game_root, map_id, load_draw_params(draw_param_path(game_root, map_id)))
    return LightmapBake(look, strength, surface, texels, places)


def convert_map(opts: Options) -> dict:
    report = Report()
    t_all = time.perf_counter()

    # 1-3. Inputs, game version, map files
    t0 = time.perf_counter()
    game = detect_game(opts.game_dir)
    map_id = opts.map_name
    src = find_map_sources(game, map_id)
    out_dir = opts.out_root / opts.profile.name / "sdmc" / "3ds" / "DarkSouls3DS" / "maps" / map_id
    report_dir = opts.out_root / opts.profile.name / "reports"
    sig = _signature(src, opts)
    sig_file = report_dir / f"{map_id}.signature"
    cutscene_path = game.root / "remo" / "scn180101.remobnd.dcx" if map_id == "m18_01_00_00" and not opts.only_objects else None
    need_cutscene_camera = cutscene_path is not None and cutscene_path.exists()
    if not opts.force and sig_file.exists() and sig_file.read_text().strip() == sig \
            and (out_dir / "scene.dsm").exists() and (out_dir / "collision.dsc").exists() \
            and (out_dir / "collision.bvh").exists() \
            and (not opts.sound or ((out_dir / "sounds.dsb").exists() and (out_dir / "ambience.dsb").exists() and
                                    (not need_cutscene_camera or (out_dir / "cutscene_180101.dcs").exists()))) \
            and (not need_cutscene_camera or ((out_dir / "cutscene_180101.dcc").exists() and
                                              (out_dir / "cutscene_180101.dca").exists() and
                                              all((out_dir / f"cutscene_180101_0010_{root}.dca").exists()
                                                  for root in ("c2500_0000", "c2500_0006", "c2500_0007")) and
                                              (out_dir / "cutscene_180101_player.dca").exists() and
                                              (out_dir / "cutscene_180101_c0000_0003.dca").exists())):
        _LOG.info("%s is up to date (inputs, profile and converter unchanged); use --force to rebuild", map_id)
        return json.loads((report_dir / f"{map_id}.report.json").read_text())
    report.data.update({
        "converter_version": CONVERTER_VERSION, "map_id": map_id, "target": opts.target,
        "quality": opts.profile.as_dict(), "game": {"edition": game.edition, "root": str(game.root),
                                                     "executable": game.executable.name},
        "missing_optional_inputs": src.missing,
    })
    for m in src.missing:
        report.warn(f"optional input missing: {m}")
    report.stage("inspect_inputs", t0)

    # 4-8. Read MSB, collision, navmesh, environment lighting
    from soulstruct.darksouls1r.maps import MSB
    quiet_soulstruct()
    t0 = time.perf_counter()
    msb = MSB.from_path(src.msb)
    low = opts.collision_bank == "l"
    if low and src.hkx_lo is None:
        raise ValueError(f"{map_id}: no l collision bank")
    coll = C.load_collision(msb, src.hkx_lo if low else src.hkx_hi, source_bank="l" if low else None,
                            body_transforms=opts.collision_body_transforms)
    if map_id == "m10_01_00_00":
        from .gameplay.burg_taurus_route import bind_pipeline_parts
        coll, report.data["tower_map_physics"] = bind_pipeline_parts(msb, coll, src.hkx_lo)
    door_plan: dict = {}
    animated_prop_plan: dict = {}
    scripted_plan: dict = {}
    scripted_collision: dict[str, tuple] = {}
    if opts.scripted_objects:
        from . import scripted_objects as SO
        from .gameparam import scan_gameparam
        used = SO.map_uses(game.root, map_id, msb, scan_gameparam(game.root)[0]["ObjActParam"].rows)
        scripted_plan, scripted_collision, report.data["scripted_objects"] = SO.plan(msb, src.obj_dir, used, report.warn)
    if opts.object_collision:
        from . import object_collision as OC
        free = {p: m for r in report.data.get("scripted_objects", {}).values() for p, m in r.get("free", {}).items()}
        objs, decisions = OC.load_object_collision(msb, src.obj_dir, report.warn, scripted=scripted_collision, free=free)
        report.data["object_collision"] = {**C.add_object_parts(coll, objs), "models": decisions}
        if opts.include_objects and not opts.scripted_objects:
            # Doors become animated objects (objs/<model>/) instead of static geometry.
            from . import animated_objects as AO
            door_plan, report.data["animated_doors"] = AO.plan_doors(msb, src.obj_dir, decisions, report.warn)
    if opts.include_objects and map_id == "m18_01_00_00":
        from . import animated_objects as AO
        animated_prop_plan, report.data["animated_props"] = AO.plan_animated_props(msb, src.obj_dir, report.warn)
    animated_parts = {p.name for _, _, parts in (*door_plan.values(), *animated_prop_plan.values(),
                                                 *scripted_plan.values()) for p in parts}
    C.load_navmesh(msb, src.nvmbnd, coll)
    for m in coll.missing_models:
        text = f"collision model {m} not found in the {opts.collision_bank} HKX binder"
        if src.msb.stem == map_id:
            report.warn(text)
        else:  # a part only the lent map file has: the game finds no shape for it either (KB 236, h0125B0)
            _LOG.info(text)
    envs = envlight.load_env_lights(src.env_binder, map_id)
    report.stage("read_msb_collision_env", t0)
    if len(coll.vertices) == 0:
        report.warn("no collision geometry: background classification and draw groups disabled")

    # Environment lights: sorted by id; gain normalises the brightest map to AMBIENT_TARGET.
    env_ids = sorted(envs)
    env_index = {eid: i for i, eid in enumerate(env_ids)}
    max_mean = max((float(envs[e].mean_rgb.mean()) for e in env_ids), default=1.0)
    gain = AMBIENT_TARGET / max(max_mean, 1e-3)
    env_list = [envlight.runtime_coeffs(envs[e], gain) for e in env_ids]
    if not env_list:
        report.warn("no GI_EnvDif cube maps found; using flat grey ambient")
        env_ids, env_list = [-1], [np.array([[0, 0, 0, 0.3]] * 3, dtype=np.float64)]

    # 9. Models: map pieces and objects
    t0 = time.perf_counter()
    lib = T.TextureLibrary()
    piece_models: dict[str, ModelData] = {}
    for model_name in sorted({p.model.name for p in msb.map_pieces if p.model is not None}):
        path = src.flvers.get(model_name)
        if path is None:
            report.warn(f"map piece model {model_name} missing")
            continue
        piece_models[model_name] = load_model(read_flver(path), model_name)
    object_models = _load_objects(msb, src, lib, report) if opts.include_objects else {}
    if opts.posed_objects:
        from .posed_objects import PosedObjects
        poses = PosedObjects(src.obj_dir)
        for part in msb.objects:
            model, clip = object_models.get(part.model.name if part.model else ""), int(part.default_animation)
            if model is None or not model.skinned or part.name in animated_parts:
                continue
            try:
                posed = poses.get(model.name, clip)
            except (ValueError, KeyError) as ex:
                report.warn(f"object {part.name} in clip {clip}: {ex}")
                continue
            if posed is not None:
                object_models[posed.name] = posed
    from .material_source import apply_material_sources, tint_texture
    report.data["source_materials"] = apply_material_sources(
        [*piece_models.values(), *object_models.values()], game.root)
    report.stage("read_models", t0)

    parts_out: list[tuple] = []
    instances: list[G.Instance] = []
    lit_parts: list = []  # the MSB parts of the same instances

    def add_part(part, kind: int, entity_id: int = -1) -> int:
        parts_out.append((part.name, kind, tuple(part.translate), tuple(part.rotate), entity_id))
        return len(parts_out) - 1

    for part in msb.map_pieces:
        model = piece_models.get(part.model.name if part.model else "")
        if model is None:
            continue
        lin, trans = coords.msb_matrix(part.translate, part.rotate, getattr(part, "scale", (1, 1, 1)))
        instances.append(G.Instance(add_part(part, F.PART_MAP_PIECE), F.CAT_MAP_PIECE, model, lin, trans,
                                    _draw_groups(part)))
        lit_parts.append(part)
    skipped_objects: dict[str, int] = {}
    for part in msb.objects if opts.include_objects else ():
        model = object_models.get(part.model.name if part.model else "")
        if model is None or not model.meshes or part.name in animated_parts:
            continue
        if model.skinned:
            model = object_models.get(f"{model.name}@{int(part.default_animation)}", model)
        if model.skinned:
            # Corpses and similar objects are skinned; without their animation pose they would
            # appear in T-pose, so they wait for the skeletal animation work.
            skipped_objects[model.name] = skipped_objects.get(model.name, 0) + 1
            continue
        lin, trans = coords.msb_matrix(part.translate, part.rotate, getattr(part, "scale", (1, 1, 1)))
        instances.append(G.Instance(add_part(part, F.PART_OBJECT, int(getattr(part, "entity_id", -1))),
                                    F.CAT_OBJECT, model, lin, trans, _draw_groups(part),
                                    independent_visibility=int(getattr(part,"entity_id",-1))>=0))
        lit_parts.append(part)

    if opts.only_objects:      # with the light and the textures the whole map gives them
        pairs = [(inst, part) for inst, part in zip(instances, lit_parts, strict=True) if part.name in opts.only_objects]
        instances, lit_parts = [i for i, _ in pairs], [p for _, p in pairs]

    # Entities (player starts, characters, treasures) and their debug markers.
    entities = []
    marker_key = MaterialKey(F.MAT_UNLIT, F.BLEND_OPAQUE, 0, F.PASS_OPAQUE, BUILTIN_WHITE, "", "", "marker")
    for part in msb.player_starts:
        entities.append((part.name, F.ENT_PLAYER_START, coords.game_point_to_runtime(part.translate),
                         coords.game_yaw_to_runtime(part.rotate[1]), int(getattr(part, "entity_id", -1)), ""))
    for part in msb.characters:
        entities.append((part.name, F.ENT_CHARACTER, coords.game_point_to_runtime(part.translate),
                         coords.game_yaw_to_runtime(part.rotate[1]), int(getattr(part, "entity_id", -1)),
                         part.model.name if part.model else ""))
    spawn_entities = _spawn_point_entities(msb)
    entities.extend(spawn_entities)
    if len(spawn_entities) != len(msb.spawn_points):
        report.warn(f"spawn points: exported {len(spawn_entities)} of {len(msb.spawn_points)} MSB SpawnPointEvents")
    char_models = {m for m in opts.characters if (src.chr_dir / f"{m}.chrbnd.dcx").exists()}
    for m in opts.characters:
        if m not in char_models:
            report.warn(f"character {m}: {m}.chrbnd.dcx not found")
    if opts.include_markers:
        for name, kind, pos, _yaw, eid, model in entities:
            if model in char_models:
                continue  # drawn as an animated character instead of a marker
            size, color = ((0.6, 1.8, 0.6), (200, 40, 40)) if kind == F.ENT_CHARACTER else ((0.4, 0.2, 0.4), (40, 200, 60))
            mm = _marker_model(f"marker_{name}", pos, size, color, marker_key)
            parts_out.append((name, F.PART_MARKER, tuple(coords.game_point_to_runtime(pos)), (0, 0, 0), eid))
            instances.append(G.Instance(len(parts_out) - 1, F.CAT_MARKER, mm, np.eye(3),
                                        coords.game_point_to_runtime(pos), [0xFFFFFFFF] * 4))

    # Resolve texture libraries before simplification: a source alpha-test MTD
    # with an opaque diffuse must retain the existing opaque geometry policy.
    t0 = time.perf_counter()
    for bhd in src.tpf_binders:
        lib.add_binder(bhd)
    for p in src.loose_tpfs:
        lib.add_loose_tpf(p)
    # Add explicit neighbouring-area libraries only as fallback; primary map and
    # object textures retain their lookup precedence. The caller audits this list.
    fallback_lib = T.TextureLibrary()
    fallback_inputs=[]
    for area in opts.texture_areas:
        directory=game.root/'map'/area
        for p in sorted(directory.glob('*.tpfbhd')):
            fallback_lib.add_binder(p);fallback_inputs.extend((p,p.with_suffix('.tpfbdt')))
        for p in sorted(directory.glob('*.tpf.dcx')):
            fallback_lib.add_loose_tpf(p);fallback_inputs.append(p)
    report.data['texture_dependencies']=[{'path':str(p.relative_to(game.root)),
        'sha256':hashlib.sha256(p.read_bytes()).hexdigest()} for p in fallback_inputs]
    cutout_alpha = {}
    texture_tints = report.data['source_materials']['texture_tints']
    for model in [*piece_models.values(), *object_models.values()]:
        for mesh in model.meshes:
            key = mesh.material.key
            if key is None or key.blend != F.BLEND_ALPHATEST:
                continue
            name = texture_tints.get(key.diffuse, {}).get('source', key.diffuse)
            if name not in cutout_alpha:
                source = lib.get(name) or fallback_lib.get(name)
                try:
                    cutout_alpha[name] = T.image_has_alpha(T.decode_dds(source.loader())[0]) if source else None
                except Exception as ex:
                    report.warn(f'cutout alpha {name}: {ex}; retaining source MTD borders')
                    cutout_alpha[name] = None
            mesh.alpha_cutout = cutout_alpha[name]
    report.data['cutout_geometry'] = {
        'alpha_textures': sum(v is True for v in cutout_alpha.values()),
        'opaque_diffuse': sum(v is False for v in cutout_alpha.values()),
        'unresolved': sorted(n for n,v in cutout_alpha.items() if v is None),
    }
    report.stage('read_texture_libraries', t0)

    # The game's light for lightmaps, and the ambient that goes with it
    strength = source_look.strength(map_id) if opts.look_strength is None else opts.look_strength
    bake = None
    if strength > 0:
        t0 = time.perf_counter()
        lit, rest = instances[:len(lit_parts)], instances[len(lit_parts):]
        tones = _frame_tones(msb, coll, lit_parts, lit)
        bake = _light_bake(game.root, map_id, strength, lit, texture_tints,
                           lambda name: lib.get(name) or fallback_lib.get(name),
                           np.array([e[2] for e in entities], np.float64).reshape(-1, 3))
        instances = [*bake.prepare(lit, [(int(p.ambient_light_id), tones[p.name], int(p.scattered_light_id))
                                         for p in lit_parts]), *rest]
        env_list = [(1 - strength) * rows + strength * bake.ambient for rows in env_list]
        report.data["source_look"] = replace(bake.record(), tones=tones).write(out_dir)
        report.stage("source_light", t0)
    else:
        (out_dir / source_look.RECORD_FILE).unlink(missing_ok=True)

    # 10. Geometry: simplify, place, classify, cells, batches
    t0 = time.perf_counter()
    reg = G.MaterialRegistry()
    simplify_stats: dict = {}
    simplify_guard: dict = {}
    world = G.place_instances(instances, reg, opts.profile.simplify_error_m, opts.profile.simplify_min_ratio,
                              opts.profile.simplify_lock_border, simplify_stats, opts.profile.lod1_error_m,
                              simplify_guard, opts.far_surface)
    if len(coll.vertices):
        G.classify_background(world, *coll.bounds)
    if opts.near_scenery:
        world = G.split_near_scenery(world, coll.nav_vertices, coll.nav_triangles,
                                     lambda material: f"{reg.keys[material].mtd} {reg.keys[material].diffuse}")
    cells = G.build_cells(world, opts.profile.cell_size_m, opts.max_chunk_bytes, opts.gather_triangles,
                          lambda material: reg.keys[material].blend in (F.BLEND_OPAQUE, F.BLEND_ALPHATEST))
    report.stage("geometry", t0)

    # 11. Textures
    t0 = time.perf_counter()
    tex_names = reg.textures()
    texture_index: dict[str, int] = {}
    jobs: list[T.TextureJob] = []
    tex_meta: dict[str, dict] = {}
    lightmap_uniform: dict[str, np.ndarray] = {}
    missing_textures, keys = [], []
    texture_tints = report.data['source_materials']['texture_tints']
    cutout_textures = {k.diffuse for k in reg.keys if k.blend == F.BLEND_ALPHATEST}
    edge_textures = edge_fill_textures(reg.keys)
    # Tint aliases must not change the established texel-density/resolution decision.
    # Recombine their UV usage by the original DDS name before sizing every variant.
    source_usage = {}
    for (name, uv_set), usage in reg.usage.items():
        source_name = texture_tints.get(name, {}).get('source', name)
        combined = source_usage.setdefault((source_name, uv_set), G.TexUsage())
        combined.world_area += usage.world_area
        combined.uv_area += usage.uv_area
    for name, kind in tex_names:
        tint = texture_tints.get(name)
        source_name = tint['source'] if tint else bake.source(name) if bake and kind == F.TEX_LIGHTMAP else name
        source = lib.get(source_name) if not name.startswith("__") else None
        if source is None and not name.startswith('__'):
            source = fallback_lib.get(source_name)
        baked = bake is not None and name in bake.names
        if baked:
            img, fmt = bake.image(name), "calculated"
        elif name.startswith("__"):
            img, fmt = _builtin_image(name), "builtin"
        elif source is None:
            missing_textures.append(name)
            continue
        else:
            try:
                img, fmt = T.decode_dds(source.loader())
            except Exception as ex:
                report.warn(f"texture {name} not decoded: {ex}")
                missing_textures.append(name)
                continue
        if tint:
            if kind != F.TEX_DIFFUSE:
                raise ValueError(f'diffuse tint variant used as non-diffuse texture: {name}')
            img = tint_texture(img, tint['rgb'])
        if kind == F.TEX_LIGHTMAP and not baked:
            uniform, mean = T.is_uniform(img)
            if uniform:
                lightmap_uniform[name] = mean
            img = img.copy()
            img[..., :3] = np.clip(img[..., :3].astype(np.float32) * (0.5 * LIGHTMAP_GAIN), 0, 255).astype(np.uint8)
        uv_set = 1 if kind == F.TEX_LIGHTMAP else 0
        usage = source_usage.get((source_name, uv_set)) or source_usage.get((source_name, 2)) or G.TexUsage()
        density = opts.profile.lightmap_px_per_m if kind == F.TEX_LIGHTMAP else opts.profile.diffuse_px_per_m
        px_per_uv = density * usage.metres_per_uv()
        h, w = img.shape[:2]
        has_alpha = kind != F.TEX_LIGHTMAP and T.image_has_alpha(img)
        tw, th = (w, h) if name.startswith("__") or (baked and bake.is_table(name)) else T.choose_size(w, h, px_per_uv, kind, opts.profile,
            alpha_test=has_alpha and name in cutout_textures)
        img_hash = hashlib.blake2b(img.tobytes(), digest_size=8).hexdigest() if source is None or baked else ""
        edge = has_alpha and kind == F.TEX_DIFFUSE and name in edge_textures
        job = T.TextureJob(name, F.TEX_BUILTIN if name.startswith("__") else kind, tw, th, has_alpha,
                           opts.profile.mipmaps, opts.profile.etc1_quality, img, edge_fill=edge)
        jobs.append(job)
        keys.append((job, None if baked else source, img_hash))
        tex_meta[name] = {"original": [w, h], "source_format": fmt, "metres_per_uv": round(usage.metres_per_uv(), 3),
                          "origin": source.origin if source else "builtin"}
        if has_alpha and name in cutout_textures:
            tex_meta[name]['cutout_min'] = opts.profile.cutout_min
        if tint:
            tex_meta[name]['diffuse_tint'] = tint
    if opts.sharper_textures:
        seen = {}
        for job in jobs:
            uses = [reg.usage[job.name, uv_set] for uv_set in (0, 2) if (job.name, uv_set) in reg.usage]
            if job.kind == F.TEX_DIFFUSE and uses:
                seen[job.name] = (sum(u.world_area for u in uses), max(u.metres_per_uv() for u in uses))
        for job in T.sharpen(jobs, seen, opts.profile):
            tex_meta[job.name]['sharpened'] = True
    for job, source, img_hash in keys:
        job.cache_key = T.make_cache_key(source, job.name, job.width, job.height, job.has_alpha, opts.profile.mipmaps,
                                         opts.profile.etc1_quality, img_hash, T.EDGE_FILL_POLICY if job.edge_fill else "")
        job.mipmaps = opts.profile.mipmaps and min(job.width, job.height) >= 16
    if missing_textures:
        report.warn(f"{len(missing_textures)} textures not found, using checker: {', '.join(missing_textures[:12])}")
        img = _builtin_image(BUILTIN_MISSING)
        jobs.append(T.TextureJob(BUILTIN_MISSING, F.TEX_BUILTIN, 16, 16, False, False, opts.profile.etc1_quality, img,
                                 T.make_cache_key(None, BUILTIN_MISSING, 16, 16, False, False, "m", "missing")))
        tex_meta[BUILTIN_MISSING] = {"original": [16, 16], "source_format": "builtin", "origin": "builtin"}
    # Fog/clear colour: average of the sky texture(s), so distance-culled geometry fades into the sky.
    sky_pixels = [j.image[..., :3].reshape(-1, 3).mean(0) for j in jobs
                  if any(k.diffuse == j.name and k.type == F.MAT_UNLIT and "sky" in k.mtd.lower() for k in reg.keys)]
    fog_color = tuple(float(c) / 255.0 for c in np.mean(sky_pixels, axis=0)) if sky_pixels else FOG_COLOR
    tex_out_dir = out_dir / "textures"
    if tex_out_dir.exists():
        shutil.rmtree(tex_out_dir)
    converter = T.Tex3dsConverter(opts.tex3ds, opts.cache_root / "textures", opts.jobs)
    tex_results = converter.convert_all(jobs, tex_out_dir)
    for i, r in enumerate(tex_results):
        texture_index[r.name] = i
    report.stage("textures", t0)

    # 12. Materials (fix-ups that need texture information)
    has_alpha = {r.name: r.has_alpha for r in tex_results}
    for r in tex_results:
        if r.edge_fill:
            tex_meta.setdefault(r.name, {})["edge_fill"] = {"policy": r.edge_fill,
                                                           "production_sha256": r.production_sha256}

    def tex_ref(name: str) -> int:
        if not name:
            return F.NO_TEXTURE
        if name in texture_index:
            return texture_index[name]
        return texture_index[BUILTIN_MISSING]

    materials = []
    material_notes = []
    from .vertex_alpha import alpha_test_drawn_opaque, mesh_vertex_opacity
    vertex_opacity = mesh_vertex_opacity(world)
    for mi, k in enumerate(reg.keys):
        mtype, blend, pass_ = k.type, k.blend, k.pass_
        lightmap, diffuse2 = k.lightmap, k.diffuse2
        if lightmap and (lightmap not in texture_index):
            mtype, lightmap, diffuse2 = F.MAT_LIT, "", ""
        elif mtype == F.MAT_LIGHTMAP and lightmap in lightmap_uniform and lightmap_uniform[lightmap].max() < 4:
            mtype, lightmap = F.MAT_LIT, ""  # black lightmap: ambient only, saves a texture unit
        # Alpha materials can fade with vertex RGBA even when diffuse is RGB.
        # Alpha tests use diffuse.a * vertex.a: only a test without either
        # opacity source (Blend2 alpha is a layer weight) can be drawn opaque.
        if alpha_test_drawn_opaque(blend, mtype, has_alpha.get(k.diffuse, False), mi in vertex_opacity):
            blend, pass_ = F.BLEND_OPAQUE, F.PASS_OPAQUE
        materials.append((tex_ref(k.diffuse), tex_ref(lightmap), tex_ref(diffuse2), mtype, blend, k.cull, pass_,
                          1.0, k.mtd, k.sway))
        material_notes.append({"mtd": k.mtd, "type": mtype, "blend": blend, "cull": k.cull, "diffuse": k.diffuse,
                               "lightmap": lightmap, "diffuse2": diffuse2, "sway": k.sway})
    # Background chunks are drawn first with depth writes disabled.
    bg_materials = {b.material for c in cells for ch in c.chunks if ch.category == F.CAT_BACKGROUND for b in ch.batches}
    fg_materials = {b.material for c in cells for ch in c.chunks if ch.category != F.CAT_BACKGROUND for b in ch.batches}
    remap_bg = {}
    for mi in sorted(bg_materials):
        m = list(materials[mi])
        m[6] = F.PASS_BACKGROUND
        if mi in fg_materials:
            remap_bg[mi] = len(materials)
            materials.append(tuple(m))
            material_notes.append(dict(material_notes[mi], pass_="background"))
        else:
            materials[mi] = tuple(m)
    for c in cells:
        for ch in c.chunks:
            if ch.category == F.CAT_BACKGROUND:
                for b in ch.batches:
                    b.material = remap_bg.get(b.material, b.material)

    # 13. Write scene file
    t0 = time.perf_counter()
    out_dir.mkdir(parents=True, exist_ok=True)
    scene_stats = write_scene(out_dir / "scene.dsm", map_id, opts.profile.name, cells, materials, tex_results,
                              env_ids, env_list, parts_out, entities, coll, opts.profile.cell_size_m,
                              sum(s["source"] for s in simplify_stats.values()), fog_color,
                              opts.profile.lod1_distance_m)
    coll_stats = C.write_collision(coll, env_index, out_dir / "collision.dsc")
    from .bvh import write_bvh
    coll_stats["bvh"] = write_bvh(out_dir / "collision.dsc")  # broad phase sidecar (collision.dsc unchanged)
    report.stage("write", t0)

    # 14. Validate
    from .validate import validate_map_dir
    t0 = time.perf_counter()
    validation = validate_map_dir(out_dir)
    report.stage("validate", t0)
    if validation["errors"]:
        for e in validation["errors"]:
            report.warn(f"validation: {e}")

    # 15. Skinned characters (chars/<model>/<model>.dsa + textures) and GameParam
    from . import character as CH
    from . import gameparam as GP
    t0 = time.perf_counter()
    char_stats = []
    npc_rows = {}
    gp_tables: dict = {}
    gameparam_report = {}
    try:
        gp_tables, gameparam_report = GP.scan_gameparam(game.root)
        npc_rows = gp_tables["NpcParam"].rows if "NpcParam" in gp_tables else {}
    except Exception as ex:
        report.warn(f"GameParam not read: {type(ex).__name__}: {ex}")
    report.stage("gameparam", t0)
    t0 = time.perf_counter()
    chars_root = out_dir / "chars"
    if chars_root.exists():
        shutil.rmtree(chars_root)
    for model in sorted(char_models):
        inst = []
        for part in msb.characters:
            if part.model is not None and part.model.name == model:
                row = npc_rows.get(int(getattr(part, "character_id", -1)))
                inst.append((part.name, tuple(coords.game_point_to_runtime(part.translate)),
                             coords.game_yaw_to_runtime(part.rotate[1]), _draw_groups(part),
                             int(getattr(part, "entity_id", -1)),
                             GP.npc_display_mask(row) if row is not None else None))
        try:
            combat = None
            if model in opts.char_combat:
                ids = sorted({int(getattr(p, "character_id", -1)) for p in msb.characters
                              if p.model is not None and p.model.name == model})
                if len(ids) != 1 or ids[0] not in npc_rows:
                    raise ValueError(f"combat data needs one NpcParam row for the model's instances, found {ids}")
                combat = {"npc_param_id": ids[0], "npc_row": npc_rows[ids[0]],
                          "behavior_rows": gp_tables["BehaviorParam"].rows,
                          "atk_rows": gp_tables["AtkParam_Npc"].rows}
            variation = dict(opts.char_combat_variations).get(model)
            if variation is not None:
                ids = sorted({int(getattr(p, "character_id", -1)) for p in msb.characters
                              if p.model is not None and p.model.name == model})
                observed = {int(npc_rows[n]["behaviorVariationId"]) for n in ids if n in npc_rows}
                if not ids or len(observed) != 1 or variation not in observed:
                    raise ValueError(f"combat variation {variation} for {model} does not match every instance: {sorted(observed)}")
                if combat is not None:
                    raise ValueError(f"{model}: choose either --char-combat or --char-combat-variation")
                combat = {"behavior_variation": variation,
                          "behavior_rows": gp_tables["BehaviorParam"].rows,
                          "atk_rows": gp_tables["AtkParam_Npc"].rows}
            from .gameplay.critical_attacks import receiver_motions
            motions=receiver_motions(model,dict(opts.char_anims_for).get(model) or tuple(opts.char_anims) or CH.DEFAULT_ANIMS)
            r = CH.convert_character(src.chr_dir, model, inst, chars_root / model, converter, opts.profile,
                                     motions,
                                     combat=combat)
            from .validate import validate_character_bytes
            r.stats["validation"] = validate_character_bytes((chars_root / model / f"{model}.dsa").read_bytes(),
                                                             chars_root / model)
            for e in r.stats["validation"]["errors"]:
                report.warn(f"character {model} validation: {e}")
            if r.stats.get("tae_error"):
                report.warn(f"character {model}: TAE not read: {r.stats['tae_error']}")
            r.stats["npc_params"] = {
                nm: {"npc_param": int(getattr(p, "character_id", -1)),
                     **({k: npc_rows[int(p.character_id)].get(k) for k in ("hp", "stamina", "getSoul", "behaviorVariationId")}
                        if int(getattr(p, "character_id", -1)) in npc_rows else {"missing": True}),
                     "disp_mask": bin(m) if m is not None else None}
                for (nm, _pos, _yaw, _dg, _eid, m), p in zip(inst, [p for p in msb.characters
                                                                    if p.model is not None and p.model.name == model])}
            char_stats.append(r.stats)
        except Exception as ex:
            report.warn(f"character {model} failed: {type(ex).__name__}: {ex}")
    if opts.player:
        from . import player as PL
        try:
            r = PL.convert_player(game.root, gp_tables, opts.player, chars_root / PL.MODEL, converter, opts.profile)
            from .validate import validate_character_bytes
            r.stats["validation"] = validate_character_bytes(
                (chars_root / PL.MODEL / f"{PL.MODEL}.dsa").read_bytes(), chars_root / PL.MODEL)
            for e in r.stats["validation"]["errors"]:
                report.warn(f"player {PL.MODEL} validation: {e}")
            if r.stats["skipped_meshes"]:
                report.warn(f"player {PL.MODEL}: meshes skipped: {r.stats['skipped_meshes']}")
            char_stats.append(r.stats)
        except Exception as ex:
            report.warn(f"player {PL.MODEL} failed: {type(ex).__name__}: {ex}")
            char_stats.append({"model": PL.MODEL, "error": str(ex), "validation": {"errors": [str(ex)]}})
        # Weapon-class packs next to c0000.dsa: the enabled classes' clips (and new weapon models)
        # that c0000 no longer holds (player.PLAYER_PACK_ANIMS). A slim c0000 without its packs cannot
        # attack, so a failed or invalid pack stops the conversion instead of becoming a warning.
        base_dsa = chars_root / PL.MODEL / f"{PL.MODEL}.dsa"
        if base_dsa.exists():
            from . import weapon_packs as WP
            from .validate import validate_character_bytes
            pack_stats = []
            for path in WP.convert_player_packs(game.root, gp_tables, base_dsa.parent, converter, opts.profile,
                                                 base_dsa=base_dsa):
                errors = validate_character_bytes(path.read_bytes(), path.parent)["errors"]
                if errors:
                    raise ValueError(f"weapon pack {path.name} validation: {errors}")
                pack_stats.append({"pack": path.name, "bytes": path.stat().st_size})
            from .weapon_rigs import convert_weapon_rigs
            for path in convert_weapon_rigs(game.root, base_dsa.parent, converter, opts.profile):
                errors = validate_character_bytes(path.read_bytes(), path.parent)["errors"]
                if errors:
                    raise ValueError(f"animated weapon {path.name} validation: {errors}")
                pack_stats.append({"pack": path.name, "bytes": path.stat().st_size})
            from .armor_packs import convert_armor_packs
            for path in convert_armor_packs(game.root, gp_tables, base_dsa.parent, converter, opts.profile,
                                            base_dsa=base_dsa):
                errors = validate_character_bytes(path.read_bytes(), path.parent)["errors"]
                if errors:
                    raise ValueError(f"armor pack {path.name} validation: {errors}")
                pack_stats.append({"pack": path.name, "bytes": path.stat().st_size})
            report.data["weapon_packs"] = pack_stats
    report.stage("characters", t0)

    # 15b. Animated objects (objs/<model>/<model>.dsa): door actions and source-bound scripted props.
    t0 = time.perf_counter()
    objs_root = out_dir / "objs"
    if objs_root.exists():
        shutil.rmtree(objs_root)
    obj_stats = []

    def map_texture(name: str):
        source = lib.get(name)
        return source.loader() if source is not None else None

    objact_rows = gp_tables["ObjActParam"].rows if "ObjActParam" in gp_tables else {}
    animated_object_plan = {**door_plan, **animated_prop_plan}
    for model, (binders, open_id, parts) in sorted(animated_object_plan.items()):
        try:
            action = None
            why = "source-driven animation; no ObjActParam interaction"
            if model in door_plan:
                action, why = AO.object_action(binders, objact_rows, open_id)
            r = CH.convert_character(None, model, [AO.instance(p, _draw_groups(p)) for p in parts], objs_root / model,
                                     converter, opts.profile, () if open_id is None else (open_id,), binders=binders,
                                     texture_source=map_texture, texel_scale=4.0 if model == "o0500" else 1.0,
                                     obj_action=action)
            if model in door_plan:
                r.stats["obj_action"] = list(action) if action else why
            else:
                r.stats["source_event"] = report.data["animated_props"][model]["source_event"]
            from .validate import validate_character_bytes
            r.stats["validation"] = validate_character_bytes((objs_root / model / f"{model}.dsa").read_bytes(),
                                                             objs_root / model)
            for e in r.stats["validation"]["errors"]:
                report.warn(f"door {model} validation: {e}")
            if r.stats["skipped_meshes"]:
                report.warn(f"door {model}: meshes skipped: {r.stats['skipped_meshes']}")
            obj_stats.append(r.stats)
        except Exception as ex:
            report.warn(f"door {model} failed (its instances are not drawn): {type(ex).__name__}: {ex}")
            obj_stats.append({"model": model, "error": str(ex), "validation": {"errors": [str(ex)]}})
    if scripted_plan:
        from . import animated_objects as AO
        from .validate import validate_character_bytes
    for model, (binders, clips, parts) in sorted(scripted_plan.items()):
        # Objects the map's events drive (scripted_objects): every clip the script or an ObjAct names, no door action.
        # A belt (lifts) is a whole building of loose planks with a key for every frame of its round.
        fit = None
        if any(g.belt for p in parts for g in scripted_collision.get(p.name, ())):
            from .model_reduction import Reduction
            fit = Reduction(triangles=6000)
        try:
            r = CH.convert_character(None, model, [AO.instance(p, _draw_groups(p)) for p in parts], objs_root / model,
                                     converter, opts.profile, clips, binders=binders, texture_source=map_texture,
                                     texel_scale=1.0, bind_pose_clip=not clips, skin_filter=fit.pieces_only if fit else None)
            dsa = objs_root / model / f"{model}.dsa"
            if fit:
                dsa.write_bytes(fit.finish(dsa.read_bytes()))
                r.stats["reduction"] = fit.report
            for name in SO.LEVEL_STONE.get(model, ()):
                dsa.write_bytes(CH.dim(dsa.read_bytes(), SO.LEVEL_SHARE, name))
            reach = max([max(-g.low, g.high) for p in parts for g in scripted_collision.get(p.name, ())]
                        + list(report.data["scripted_objects"][model].get("free", {}).values()), default=0.0)
            if reach:  # drawn wherever its clips take it: the bounds are those of the bind pose
                dsa.write_bytes(CH.grow_radius(dsa.read_bytes(), reach))
            r.stats["validation"] = validate_character_bytes((objs_root / model / f"{model}.dsa").read_bytes(),
                                                             objs_root / model)
            for e in r.stats["validation"]["errors"]:
                report.warn(f"scripted object {model} validation: {e}")
            if r.stats["skipped_meshes"]:
                report.warn(f"scripted object {model}: meshes skipped: {r.stats['skipped_meshes']}")
            obj_stats.append(r.stats)
        except Exception as ex:
            report.warn(f"scripted object {model} failed (its instances are not drawn): {type(ex).__name__}: {ex}")
            obj_stats.append({"model": model, "error": str(ex), "validation": {"errors": [str(ex)]}})
    report.stage("animated_objects", t0)

    # Finite source-resource presentation for the existing player bomb actions.
    # Optional when no player is exported; dependencies fail visibly in the report.
    if (chars_root/'c0000/c0000.dsa').exists():
        from .bomb_visuals import convert as convert_bomb_visuals
        report.data['bomb_presentation']=convert_bomb_visuals(game.root,out_dir,opts.tex3ds,opts.cache_root/'bombs')
        from .disguises import convert_disguise
        report.data['disguise']=convert_disguise(game.root,src.map_id,out_dir,converter,opts.profile,map_texture)

    # 15c. Sound bank (sounds.dsb): every PlaySound event of the converted characters and objects
    t0 = time.perf_counter()
    (out_dir / "sounds.dsb").unlink(missing_ok=True)
    cutscene_audio_data = None
    if opts.sound:
        from . import sound as SD
        try:
            tae = set()
            for p in sorted(list(chars_root.glob("*/*.dsa")) + list(objs_root.glob("*/*.dsa"))):
                tae |= SD.tae_sounds_of(p.read_bytes())
            if need_cutscene_camera:
                from .cutscene_audio import export_cues, read_remo_cues
                cues = read_remo_cues(cutscene_path)
                tae |= {(cue.sound_type, cue.sound_id) for cue in cues}
                cutscene_audio_data, cutscene_audio_report = export_cues(cutscene_path)
                report.data["cutscene_audio"] = cutscene_audio_report
            floors = {SD.floor_material(m) for m in np.unique(coll.tri_material)} if len(coll.tri_material) else {1}
            armor = next((c.get("armor_material", 0) for c in char_stats if c.get("model") == "c0000"), 0)
            fevs = [f"frpg_{map_id[:3]}"] + [f"frpg_{m}" for m in sorted(char_models)]
            if cutscene_audio_data is not None:
                fevs.append("frpg_p180101")
            # The Parish roof cues (c5350/c5352 and the bell, EMEVD 11015170) live in gargoyle_sounds.dsb.
            tae, fevs = main_bank_cues(map_id, tae, fevs)
            # Source bomb FXR sound is not a TAE cue; the hand swing is TAE128.
            if (chars_root/'c0000/c0000.dsa').exists():tae |= {(5,6900),(1,5300)}
            fevs.append("frpg_main")
            fevs = list(dict.fromkeys(fevs))
            report.data["sound"] = SD.build_sound_bank(game.root / "sound", fevs, tae, floors, armor,
                                                       out_dir / "sounds.dsb", opts.cache_root / "sound",
                                                       max_seconds=12.0 if cutscene_audio_data is not None else SD.MAX_SECONDS)
            report.data["sound"]["max_sample_seconds"] = 12.0 if cutscene_audio_data is not None else SD.MAX_SECONDS
            report.data["sound"]["tae_sounds"] = len(tae)
            if map_id == "m10_01_00_00" and (chars_root / "c5350" / "c5350.dsa").exists():
                from .gameplay import gargoyle_sounds
                report.data["gargoyle_sounds"] = gargoyle_sounds.build(
                    game.root, out_dir, out_dir / "gargoyle_sounds.dsb", opts.cache_root / "sound" / "gargoyle_sounds.json")
            from .validate import validate_sound_bytes
            errs = validate_sound_bytes((out_dir / "sounds.dsb").read_bytes())["errors"]
            report.data["sound"]["validation"] = errs
            for e in errs:
                report.warn(f"sound bank validation: {e}")
        except Exception as ex:
            report.warn(f"sound bank failed: {type(ex).__name__}: {ex}")
    report.stage("sound", t0)

    cutscene_audio_path = out_dir / "cutscene_180101.dcs"
    if opts.sound and cutscene_audio_data is not None:
        cutscene_audio_path.write_bytes(cutscene_audio_data)
    else:
        cutscene_audio_path.unlink(missing_ok=True)

    # 15d. Ambience (ambience.dsb): the MSB's ambient sound regions and their looping streams
    t0 = time.perf_counter()
    (out_dir / "ambience.dsb").unlink(missing_ok=True)
    if opts.sound:
        from . import ambience as AM
        try:
            fevs = [f"frpg_{map_id[:3]}", f"frpg_s{map_id[:3]}", "frpg_main"]
            report.data["ambience"] = AM.build_ambience(msb, game.root / "sound", fevs, out_dir / "ambience.dsb",
                                                        opts.cache_root / "sound")
            from .validate import validate_ambience_bytes
            errs = validate_ambience_bytes((out_dir / "ambience.dsb").read_bytes())["errors"]
            report.data["ambience"]["validation"] = errs
            for e in errs:
                report.warn(f"ambience validation: {e}")
        except Exception as ex:
            report.warn(f"ambience failed: {type(ex).__name__}: {ex}")
    report.stage("ambience", t0)

    # Scripted boss music, kept separate from spatial ambience and the short TAE sound bank.
    (out_dir / "boss_music.dsb").unlink(missing_ok=True)
    if opts.sound and map_id == "m18_01_00_00":
        from .music import build_music
        from .validate import validate_ambience_bytes
        report.data["boss_music"] = build_music(msb, game.root / "sound", fevs,
                                               out_dir / "boss_music.dsb", opts.cache_root / "sound")
        errors = validate_ambience_bytes((out_dir / "boss_music.dsb").read_bytes())["errors"]
        if errors:
            raise ValueError(f"boss music validation: {errors}")

    # 17. REMO camera and supported actor tracks. Actor roots and armature-space poses are kept in a
    # separate versioned sidecar; the ordinary DSA character format remains unchanged.
    cutscene_report = None
    if need_cutscene_camera:
        try:
            from .cutscene_camera import export_camera_binder, validate_camera_tracks
            camera_bytes, cutscene_report = export_camera_binder(cutscene_path)
            cutscene_report["validation"] = validate_camera_tracks(camera_bytes)
            (out_dir / "cutscene_180101.dcc").write_bytes(camera_bytes)
            from .cutscene_actor import export_actor_binder, validate_tracks
            actor_bytes, actor_report = export_actor_binder(cutscene_path)
            actor_report["validation"] = validate_tracks(actor_bytes)
            (out_dir / "cutscene_180101.dca").write_bytes(actor_bytes)
            actor_report["cut0010_additional"] = []
            for root_name in ("c2500_0000", "c2500_0006", "c2500_0007"):
                extra_bytes, extra_report = export_actor_binder(cutscene_path, only_cut=10, only_root=root_name)
                extra_report["validation"] = validate_tracks(extra_bytes)
                extra_path = out_dir / f"cutscene_180101_0010_{root_name}.dca"
                extra_path.write_bytes(extra_bytes)
                actor_report["cut0010_additional"].append({"file": extra_path.name, **extra_report})
            player_bytes, player_report = export_actor_binder(cutscene_path, only_root="c0000_0000")
            player_report["validation"] = validate_tracks(player_bytes)
            (out_dir / "cutscene_180101_player.dca").write_bytes(player_bytes)
            npc_bytes, npc_report = export_actor_binder(cutscene_path, only_root="c0000_0003")
            npc_report["validation"] = validate_tracks(npc_bytes)
            (out_dir / "cutscene_180101_c0000_0003.dca").write_bytes(npc_bytes)
            actor_report["player_root"] = {"file": "cutscene_180101_player.dca", **player_report}
            actor_report["c0000_entity_6024"] = {"file": "cutscene_180101_c0000_0003.dca", **npc_report}
            cutscene_report["actor_tracks"] = actor_report
        except Exception as ex:
            cutscene_report = {"error": f"{type(ex).__name__}: {ex}"}
            report.warn(f"cutscene REMO export failed: {cutscene_report['error']}")

    # 17. Report
    report.timings["total"] = round(time.perf_counter() - t_all, 3)
    skipped = [{"model": m.name, "mesh": i, "reason": r, "triangles": n}
               for m in list(piece_models.values()) + list(object_models.values()) for i, r, n in m.skipped]
    report.data.update({
        "inputs": {"msb": src.msb.name, "flver_models": len(piece_models), "object_models": len(object_models),
                   "texture_sources": len(lib.sources), "tpf_binders": [p.name for p in src.tpf_binders],
                   "env_maps": {str(e): envs[e].name for e in sorted(envs)}},
        "msb": {"map_pieces": len(msb.map_pieces), "objects": len(msb.objects), "collisions": len(msb.collisions),
                "characters": len(msb.characters), "player_starts": len(msb.player_starts),
                "navmeshes": len(msb.navmeshes)},
        "geometry": scene_stats,
        "simplification": simplify_stats,
        "simplification_guard": simplify_guard,
        "skipped_meshes": skipped,
        "skipped_objects": {k: f"{v} instance(s): skinned model, needs skeletal pose" for k, v in skipped_objects.items()},
        "collision": coll_stats,
        "materials": material_notes,
        "textures": [{"name": r.name, "kind": r.kind, "size": [r.width, r.height], "format": r.gpu_format,
                      "mips": r.mip_levels, "alpha": r.has_alpha, "gpu_bytes": r.gpu_bytes, "cache_hit": r.cached,
                      **tex_meta.get(r.name, {})} for r in tex_results],
        "texture_totals": {"count": len(tex_results), "gpu_bytes": sum(r.gpu_bytes for r in tex_results),
                           "cache_hits": sum(1 for r in tex_results if r.cached)},
        "environment": {"gain": gain, "env_ids": env_ids, "fog_color": fog_color},
        "validation": validation,
        "characters": char_stats,
        "animated_objects": obj_stats,
        "cutscene_camera": cutscene_report,
        "gameparam": gameparam_report,
        "timings_s": report.timings,
        "warnings": report.warnings,
        "output_dir": str(out_dir),
    })
    report_dir.mkdir(parents=True, exist_ok=True)
    (report_dir / f"{map_id}.report.json").write_text(json.dumps(report.data, indent=1, default=_json_default))
    (report_dir / f"{map_id}.report.md").write_text(render_markdown(report.data))
    cutscene_ok = cutscene_report is None or "error" not in cutscene_report
    if not validation["errors"] and not any(c["validation"]["errors"] for c in char_stats + obj_stats) and cutscene_ok:
        sig_file.write_text(sig)
    else:
        sig_file.unlink(missing_ok=True)
    return report.data


def _json_default(o):
    if isinstance(o, (np.integer,)):
        return int(o)
    if isinstance(o, (np.floating,)):
        return float(o)
    if isinstance(o, np.ndarray):
        return o.tolist()
    return str(o)


def write_scene(path: Path, map_id: str, quality: str, cells: list[G.CellOut], materials: list[tuple],
                textures: list[T.TextureResult], env_ids: list[int], env_list: list[np.ndarray], parts: list[tuple],
                entities: list[tuple], coll: C.CollisionData, cell_size: float, source_tris: int,
                fog_color=FOG_COLOR, lod1_distance: float = 1e9) -> dict:
    w = F.ContainerWriter(F.SCENE_MAGIC, F.SCENE_VERSION)
    chunks, batches, texrefs, cell_recs, blobs = [], [], [], [], []
    total_tris = 0
    all_min, all_max = np.full(3, np.inf), np.full(3, -np.inf)
    def pack_blob(entries: list) -> tuple[bytes, int]:
        """entries: [(batch record, BatchOut)]; vertices first (each shared vertex group once), then
        indices; fills the records' vertex/index offsets."""
        voff, parts, group_off = 0, [], {}
        for rec, b in entries:
            key = id(b.group) if b.group is not None else id(b)
            if key not in group_off:
                data = b.group.vertex_bytes if b.group is not None else b.vertex_bytes
                voff = F.align(voff, 16)
                group_off[key] = voff
                parts.append((voff, data))
                voff += len(data)
            rec[2] = group_off[key]
        vertex_bytes = F.align(voff, 16)
        ioff = vertex_bytes
        for rec, b in entries:
            ioff = F.align(ioff, 4)
            rec[4] = ioff
            parts.append((ioff, b.index_bytes))
            ioff += len(b.index_bytes)
        blob = bytearray(F.align(ioff, 16))
        for off, data in parts:
            blob[off:off + len(data)] = data
        return bytes(blob), vertex_bytes

    for ci, cell in enumerate(cells):
        cell_tex = set()
        first_chunk = len(chunks)
        cmin, cmax = np.full(3, np.inf), np.full(3, -np.inf)
        per_lod = ([], [])
        for ch in cell.chunks:
            ranges = []
            for lod, blist in enumerate((ch.batches, ch.lod1_batches)):
                first_batch = len(batches)
                for b in blist:
                    rec = [b.material, b.vertex_format, 0, b.vertex_count, 0, b.index_count, b.uv_scale, b, lod]
                    batches.append(rec)
                    per_lod[lod].append((rec, b))
                    for t in materials[b.material][:3]:
                        if t != F.NO_TEXTURE:
                            cell_tex.add(t)
                ranges.append((first_batch, len(blist)))
            chunks.append((ch, ranges[0][0], ranges[0][1], ranges[1][0], ranges[1][1]))
            total_tris += ch.triangles
            cmin, cmax = np.minimum(cmin, ch.aabb_min), np.maximum(cmax, ch.aabb_max)
        packed = [pack_blob(per_lod[0]), pack_blob(per_lod[1])]
        blobs.append((packed[0][0], packed[1][0]))
        cell_recs.append((cell, (packed[0][1], packed[1][1]), first_chunk, len(cell.chunks), len(texrefs),
                          sorted(cell_tex), cmin, cmax))
        texrefs.extend(sorted(cell_tex))
        if not (cell.flags & F.CELL_ALWAYS_LOADED):
            all_min, all_max = np.minimum(all_min, cmin), np.maximum(all_max, cmax)

    for b0, b1 in blobs:
        w.add_blob(b0)
        w.add_blob(b1)
    # Section payloads (cell blob offsets need the final layout, so sections are packed after a dry run).
    starts = [e for e in entities if e[1] == F.ENT_PLAYER_START]
    start = starts[0] if starts else ("", 0, (all_min + all_max) / 2, 0.0, -1, "")
    start_pos = np.asarray(start[2], dtype=np.float64) + [0.0, 1.7, 0.0]
    start_env = 0
    info = F.MAP_INFO.pack(F.fixed_str(map_id, 16), F.fixed_str(quality, 16), *all_min, *all_max, cell_size,
                           *start_pos, float(start[3]), start_env, *fog_color, FOG_NEAR, FOG_FAR, total_tris,
                           source_tris, float(lod1_distance), 0, 0, 0, 0)
    tex_payload = b"".join(F.TEXTURE_ENTRY.pack(F.fixed_str(t.file, 32), t.width, t.height, t.gpu_format,
                                                t.mip_levels, F.TEX_HAS_ALPHA if t.has_alpha else 0, t.kind,
                                                t.gpu_bytes, 0) for t in textures)
    mat_payload = b"".join(F.MATERIAL.pack(m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[9] if len(m) > 9 else 0, m[7],
                                             F.fixed_str(m[8], 32))
                           for m in materials)
    env_payload = b"".join(F.ENV_LIGHT.pack(eid, *np.asarray(sh, dtype=np.float64).reshape(-1), 0, 0, 0)
                           for eid, sh in zip(env_ids, env_list))
    chunk_payload = b"".join(F.CHUNK.pack(*ch.aabb_min, *ch.aabb_max, *ch.dq_scale, *ch.dq_offset, *ch.draw_groups,
                                          ch.cell, fb, nb, ch.part, ch.category, 0, ch.triangles, lfb, lnb,
                                          ch.lod1_triangles)
                             for ch, fb, nb, lfb, lnb in chunks)
    batch_payload = b"".join(F.BATCH.pack(b[0], b[1], b[8], b[2], b[3], b[4], b[5], *b[6]) for b in batches)
    texref_payload = np.asarray(texrefs, dtype="<u2").tobytes()
    part_payload = b"".join(F.PART.pack(F.fixed_str(p[0], 32), p[1], *[float(x) for x in p[2]],
                                        *[float(x) for x in p[3]], int(p[4])) for p in parts)
    ent_payload = b"".join(F.ENTITY.pack(F.fixed_str(e[0], 32), e[1], *[float(x) for x in e[2]], float(e[3]),
                                         int(e[4]), F.fixed_str(e[5], 8)) for e in entities)

    def cell_payload(blob_offsets):
        import zlib
        out = []
        for i, (c, vb, fc, nc, ft, tex, cmin, cmax) in enumerate(cell_recs):
            b0, b1 = blobs[i]
            o0, o1 = blob_offsets[2 * i], blob_offsets[2 * i + 1]
            out.append(F.CELL.pack(c.gx, c.gz, c.flags, o0, o1, len(b0), len(b1), zlib.crc32(b0) & 0xFFFFFFFF,
                                   zlib.crc32(b1) & 0xFFFFFFFF, vb[0], vb[1], *cmin, *cmax, fc, nc, ft, len(tex)))
        return b"".join(out)

    sections = [("INFO", info, 1), ("TEXT", tex_payload, len(textures)), ("MATL", mat_payload, len(materials)),
                ("ENVL", env_payload, len(env_ids)), ("CELL", cell_payload([0] * (2 * len(blobs))), len(cells)),
                ("TREF", texref_payload, len(texrefs)), ("CHNK", chunk_payload, len(chunks)),
                ("BTCH", batch_payload, len(batches)), ("PART", part_payload, len(parts)),
                ("ENTS", ent_payload, len(entities))]
    for tag, payload, count in sections:
        w.add_section(tag, payload, count)
    _, _, blob_offsets, _ = w.layout()
    w.sections[4].payload = cell_payload(blob_offsets)
    data = w.build()
    path.write_bytes(data)
    per_cat = {}
    for ch, *_ in chunks:
        per_cat[ch.category] = per_cat.get(ch.category, 0) + ch.triangles
    return {"cells": len(cells), "chunks": len(chunks), "batches": len(batches), "materials": len(materials),
            "triangles": total_tris, "source_triangles": source_tris,
            "lod1_triangles": sum(ch.lod1_triangles for ch, *_ in chunks), "lod1_distance_m": lod1_distance,
            "triangles_by_category": {["map_piece", "object", "marker", "background"][k]: v for k, v in per_cat.items()},
            "vertex_bytes": sum(len(g.vertex_bytes) for g in {id(b[7].group): b[7].group for b in batches
                                                               if b[7].group is not None}.values()),
            "vertex_groups": len({id(b[7].group) for b in batches if b[7].group is not None}),
            "index_bytes": sum(len(b[7].index_bytes) for b in batches),
            "largest_cell_bytes": max((len(b0) + len(b1) for b0, b1 in blobs), default=0),
            "lod0_blob_bytes": sum(len(b0) for b0, _ in blobs), "lod1_blob_bytes": sum(len(b1) for _, b1 in blobs),
            "file_bytes": len(data),
            "bounds": [all_min.tolist(), all_max.tolist()], "start": start_pos.tolist()}


def render_markdown(r: dict) -> str:
    g = r.get("geometry", {})
    tt = r.get("texture_totals", {})
    lines = [
        f"# Conversion report: {r['map_id']} ({r['quality']['name']})", "",
        f"- Game: {r['game']['edition']} ({r['game']['executable']})",
        f"- Converter: {r['converter_version']}, target {r['target']}",
        f"- Triangles: {g.get('triangles')} rendered / {g.get('source_triangles')} source",
        f"- Cells {g.get('cells')}, chunks {g.get('chunks')}, batches {g.get('batches')}, materials {g.get('materials')}",
        f"- Vertex data {g.get('vertex_bytes', 0) // 1024} KiB, index data {g.get('index_bytes', 0) // 1024} KiB, "
        f"largest cell {g.get('largest_cell_bytes', 0) // 1024} KiB",
        f"- Textures: {tt.get('count')} ({tt.get('gpu_bytes', 0) // 1024} KiB GPU), cache hits {tt.get('cache_hits')}",
        f"- Collision: {r['collision']['triangles']} triangles, {r['collision']['parts']} parts, "
        f"{r['collision']['nav_triangles']} navmesh triangles",
        f"- Validation: {'OK' if not r['validation']['errors'] else 'FAILED'} "
        f"({len(r['validation']['errors'])} errors, {len(r['validation'].get('checks', []))} checks)",
        "", "## Timings (s)", "",
    ]
    lines += [f"- {k}: {v}" for k, v in r["timings_s"].items()]
    lines += ["", "## Skipped meshes", ""]
    lines += [f"- {s['model']} mesh {s['mesh']}: {s['reason']} ({s['triangles']} tris)" for s in r["skipped_meshes"]] or ["- none"]
    lines += ["", "## Warnings", ""]
    lines += [f"- {w}" for w in r["warnings"]] or ["- none"]
    return "\n".join(lines) + "\n"

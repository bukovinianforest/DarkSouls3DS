"""Breakable map props: the per-map table and the committed source tables.

Source rule (researched, STATIC_VERIFIED): the ObjectParam row id is the number in the MSB object model
name (o1150 -> row 1150) and the object is breakable iff row.hp >= 0. Attack power against objects is
AtkParam.atkObj; an attack breaks an hp 1 object when atkObj > ObjectParam.defense. The player's roll is
TAE type 307 (PCBehavior, type 4) with BehaviorJudgeID 504 -> BehaviorParam_PC 504 -> AtkParam_Pc 304,
a sphere at c0000 FLVER dummy 8.

Breakable table: MSB object order (stable; the runtime keeps one save bit per entry). Piece tables
(rigid bodies of the broken <model>_1) are not part of this module.
"""
from __future__ import annotations

import re
import struct
from dataclasses import dataclass
from pathlib import Path

import numpy as np

from . import coords

FLAG_PLAYER_COLLIDE = 1   # ObjectParam.isBreakByPlayerCollide (kBrkPlayerCollide)
FLAG_CHR_HIT = 2          # ObjectParam.isChrHit             (kBrkChrHit)
FLAG_CAM_HIT = 4          # ObjectParam.isCamHit             (kBrkCamHit)

# Entities kept out of the table: the Blacksmith anvil (event-driven, EMEVD 11015090), the Asylum wall o8520
# (both instances, EMEVD 11810200 drives them) and the event-only Asylum floors o8510/o8511.
EXCLUDED_ENTITIES = {1011010, 1811210, 1811211}
# o0100/o0101 are the stone and crystal figures of other players, parked above the map (entities xx01900..07).
EXCLUDED_MODELS = {"o8510", "o8511", "o0100", "o0101"}

MAP_IDS = {"m10_01_00_00": 1001, "m10_02_00_00": 1002, "m18_01_00_00": 1801}  # the maps of the recipe

ROLL_JUDGE_ID = 504        # TAE type 307 BehaviorJudgeID of the player's roll
TAE_PC_BEHAVIOR = 307
PC_BEHAVIOR_TYPE_ATTACK = 4
ROLL_DUMMY = 8             # AtkParam_Pc 304 hit0_DmyPoly1
DMY1_CHECK = (17, 43, (-0.743, 1.299, 0.027))   # shipped c0000 DMY1 record used to prove the basis


@dataclass
class BreakableEntry:
    part_name: str
    entity_id: int
    model: int                 # number of the model name (o1150 -> 1150) = ObjectParam row id
    hp: int
    defense: int
    flags: int
    sound_event: int           # o<model>00000 as an integer (model * 100000), 0 if the area FEV lacks it
    position: list             # runtime basis, metres
    rotation_q: list           # runtime basis, (x, y, z, w)
    box_center: list           # object-local, runtime basis
    box_half: list


class BreakableError(ValueError):
    pass


def model_number(name: str) -> int:
    if len(name) < 2 or name[0] != "o" or not name[1:].isdigit():
        raise BreakableError(f"not an object model name: {name!r}")
    return int(name[1:])


def sound_event_name(model: int) -> str:
    return f"o{model * 100000:09d}"


def map_number(name: str) -> int:
    """World map id of a map name: m10_01_00_00 -> 1001; the second version of a map has the first one's."""
    if not re.fullmatch(r"m1[0-8]_[0-9]{2}_00_0[0-9]", name):
        raise ValueError(f"{name} is not a map of the game")
    return int(name[1:3]) * 100 + int(name[4:6])


def area_fev(map_id: int) -> str:
    """The FMOD event file of the map's area; Oolacile's is the expansion's."""
    return "fdlc_m12" if map_id == 1201 else f"frpg_m{map_id // 100}"


def area_fev_events(game_root: Path, map_id: int) -> frozenset:
    """Event names of the area FMOD event file (sound/frpg_m10.fev, frpg_m18.fev)."""
    from .sound import read_fev
    return frozenset(read_fev((Path(game_root) / "sound" / f"{area_fev(map_id)}.fev").read_bytes()).events)


def object_flags(row) -> int:
    return ((FLAG_PLAYER_COLLIDE if int(row["isBreakByPlayerCollide"]) else 0) |
            (FLAG_CHR_HIT if int(row["isChrHit"]) else 0) |
            (FLAG_CAM_HIT if int(row["isCamHit"]) else 0))


def rotation_quaternion(rotate_deg) -> list:
    """MSB Euler rotation as a runtime-basis quaternion (x, y, z, w): the game matrix conjugated by the
    Z mirror, as for the source-bound Firelink chests."""
    from .character import quat_from_matrix
    linear, _ = coords.msb_matrix((0, 0, 0), rotate_deg)
    mirror = np.diag(coords.MIRROR)
    q = quat_from_matrix(mirror @ linear @ mirror)
    return [float(v) for v in q]


def intact_box(obj_dir: Path, model: str, cache: dict) -> tuple | None:
    """(center, half) of the intact <model>.hkx rigid bodies, object-local, runtime basis; None without that file."""
    if model in cache:
        return cache[model]
    from soulstruct.containers import Binder
    from soulstruct.havok.core import HKX
    from .object_collision import _hk_transform, shape_triangles
    binder = Binder.from_path(Path(obj_dir) / f"{model}.objbnd.dcx")
    hk = next((e for e in binder.entries
               if e.name.replace("\\", "/").rsplit("/", 1)[-1].lower() == f"{model.lower()}.hkx"), None)
    if hk is None:
        cache[model] = None
        return None
    data = HKX.from_bytes(hk.data).root.namedVariants[0].variant
    points = []
    for system in data.systems:
        for body in system.rigidBodies:
            rot, pos = _hk_transform(body.motion.motionState.transform)
            for v, _f, _convex in shape_triangles(body.collidable.shape):
                points.append((v @ rot.T + pos) * coords.MIRROR)
    if not points:
        raise BreakableError(f"{model}: no intact shapes")
    p = np.concatenate(points)
    lo, hi = p.min(axis=0), p.max(axis=0)
    cache[model] = ([float(v) for v in (lo + hi) / 2], [float(v) for v in (hi - lo) / 2])
    return cache[model]


def breakable_table(msb, object_params: dict, map_id: int, *, obj_dir: Path,
                    area_events=None, scripted=frozenset()) -> list[BreakableEntry]:
    """Breakable MSB objects of one map in MSB object order, without the `scripted` parts: the map's event script draws
    those as objects of their own (events.dsq).

    object_params: ObjectParam rows {row id: fields}. obj_dir: the game's obj/ folder (intact physics for
    the box). area_events: event names of the area FEV (None: no sound events)."""
    cache: dict = {}
    out = []
    for part in msb.objects:
        if part.model is None or part.model.name in EXCLUDED_MODELS or part.name in scripted:
            continue
        entity = int(getattr(part, "entity_id", -1))
        if entity in EXCLUDED_ENTITIES:
            continue
        number = model_number(part.model.name)
        row = object_params.get(number)
        if row is None or int(row["hp"]) < 0:
            continue
        if any(abs(float(s) - 1.0) > 1e-4 for s in part.scale):
            raise BreakableError(f"{part.name}: scaled breakable")
        box = intact_box(obj_dir, part.model.name, cache)
        if box is None:     # no body: nothing can hit it
            continue
        center, half = box
        name = sound_event_name(number)
        out.append(BreakableEntry(
            part_name=part.name, entity_id=entity, model=number, hp=int(row["hp"]), defense=int(row["defense"]),
            flags=object_flags(row), sound_event=number * 100000 if area_events and name in area_events else 0,
            position=[float(v) for v in coords.game_point_to_runtime(part.translate)],
            rotation_q=rotation_quaternion(part.rotate), box_center=center, box_half=half))
    return out


# --- source tables -------------------------------------------------------------------------------------

def atk_obj_table(rows: dict) -> dict:
    """{row id: atkObj} of an AtkParam table; atkObj must fit uint8."""
    out = {int(r): int(v["atkObj"]) for r, v in rows.items()}
    if any(not 0 <= v <= 255 for v in out.values()):
        raise BreakableError("atkObj outside uint8")
    return out


def roll_windows(tae_by_group: dict) -> list:
    """[(animation id, start s, end s)] of TAE type-307 PCBehavior events (type 4) with BehaviorJudgeID
    504. tae_by_group: {tae group number: {anim id: [events]}}; the animation id is group * 10000 + id."""
    out = []
    for group, anims in sorted(tae_by_group.items()):
        for anim, events in sorted(anims.items()):
            for ev in events:
                if ev.type != TAE_PC_BEHAVIOR or len(ev.params) < 12:
                    continue
                _u0, _u2, kind, judge = struct.unpack_from("<hhii", ev.params)
                if kind == PC_BEHAVIOR_TYPE_ATTACK and judge == ROLL_JUDGE_ID:
                    out.append((group * 10000 + anim, float(ev.start), float(ev.end)))
    return out


def c0000_dummy(game_root: Path, reference: int) -> tuple:
    """(exported bone index, bind-pose position) of a c0000 FLVER dummy, with the exporter's skeleton
    order and the same basis as the DMY1 records (combat_data.combat_sections)."""
    from soulstruct.containers import Binder
    from soulstruct.flver import FLVER
    from soulstruct.havok.fromsoft.darksouls1r import SkeletonHKX
    import soulstruct.havok  # noqa: F401
    from .character import mat4
    chr_dir = Path(game_root) / "chr"
    name = lambda e: e.name.replace("\\", "/").rsplit("/", 1)[-1].lower()
    flver = FLVER.from_bytes(next(e for e in Binder.from_path(chr_dir / "c0000.chrbnd.dcx").entries
                                  if name(e) == "c0000.flver").data)
    skel_e = next(e for e in Binder.from_path(chr_dir / "c0000.anibnd.dcx").entries
                  if "skeleton" in name(e) and name(e).endswith(".hkx"))
    skel = skel_e.to_binary_file(SkeletonHKX).skeleton
    hk_names = [b.name for b in skel.bones]
    hk_index = {n: i for i, n in enumerate(hk_names)}
    hk_parent = [hk_index[b.parent.name] if b.parent is not None else -1 for b in skel.bones]
    fb = flver.bones
    fl_index = {b.name: i for i, b in enumerate(fb)}
    eff = []
    for i, b in enumerate(fb):                     # same effective parents as character.convert
        if b.name in hk_index:
            hp = hk_parent[hk_index[b.name]]
            eff.append(fl_index.get(hk_names[hp], -1) if hp >= 0 else -1)
        else:
            eff.append(b.parent_bone_index if b.parent_bone_index is not None else -1)
    order, placed = [], set()
    while len(order) < len(fb):
        before = len(order)
        for i in range(len(fb)):
            if i not in placed and (eff[i] < 0 or eff[i] in placed):
                order.append(i)
                placed.add(i)
        if len(order) == before:
            raise BreakableError("c0000 bone hierarchy has a cycle")
    new_of = {old: k for k, old in enumerate(order)}
    arma = flver.get_bone_tree().get_bone_armature_space_transforms()
    bind = [mat4(list(t), r[:, :], list(s)) for t, r, s in arma]
    found = [d for d in flver.dummies if int(d.reference_id) == reference]
    if len(found) != 1 or found[0].attach_bone_index < 0:
        raise BreakableError(f"c0000 dummy {reference} is missing, ambiguous or unattached")
    d = found[0]
    t = np.array([float(v) for v in d.translate][:3])
    p = d.parent_bone_index
    pos = (bind[p][:3, :3] @ t + bind[p][:3, 3]) if p >= 0 else t
    return new_of[d.attach_bone_index], [float(v) for v in pos * coords.MIRROR]


def source_data(game_root: Path) -> dict:
    """Everything write_source_tables needs, read from the local game files."""
    from soulstruct.containers import Binder
    from .character import parse_tae_ds1
    from .gameparam import scan_gameparam
    import re
    game_root = Path(game_root)
    tables, _ = scan_gameparam(game_root)
    atk_pc, atk_npc = atk_obj_table(tables["AtkParam_Pc"].rows), atk_obj_table(tables["AtkParam_Npc"].rows)
    roll_row = tables["BehaviorParam_PC"].rows[ROLL_JUDGE_ID]
    if (int(roll_row["refType"]), int(roll_row["refId"])) != (0, 304):
        raise BreakableError("BehaviorParam_PC 504 no longer names AtkParam_Pc 304")
    roll_atk = tables["AtkParam_Pc"].rows[304]
    if int(roll_atk["hit0_DmyPoly1"]) != ROLL_DUMMY or int(roll_atk["hit0_DmyPoly2"]) != -1:
        raise BreakableError("AtkParam_Pc 304 no longer hits at dummy 8")
    tae = {}
    for e in Binder.from_path(game_root / "chr" / "c0000.anibnd.dcx").entries:
        n = e.name.replace("\\", "/").rsplit("/", 1)[-1].lower()
        if re.fullmatch(r"a\d+\.tae", n):
            tae[int(n[1:-4])] = parse_tae_ds1(bytes(e.data))
    ref, bone, pos = DMY1_CHECK
    got_bone, got_pos = c0000_dummy(game_root, ref)
    if got_bone != bone or not np.allclose(got_pos, pos, atol=1e-3):
        raise BreakableError(f"c0000 dummy {ref} differs from the shipped DMY1 record: {got_bone} {got_pos}")
    return dict(atk_pc=atk_pc, atk_npc=atk_npc, roll_windows=roll_windows(tae),
                dummy8=c0000_dummy(game_root, ROLL_DUMMY), roll_radius=float(roll_atk["hit0_Radius"]))


def _f(x) -> str:
    return f"{float(x):.9f}f"


def source_tables_text(atk_pc: dict, atk_npc: dict, roll_windows, dummy8, roll_radius=None) -> str:
    bone, pos = dummy8
    ls = ["// Generated by dsconv.breakables from local DSR GameParam (AtkParam_Pc/Npc atkObj, BehaviorParam_PC 504,",
          "// AtkParam_Pc 304), c0000 a*.tae (type 307 BehaviorJudgeID 504) and c0000.flver dummy 8; numeric data only.",
          "#pragma once", "#include <cstdint>", "namespace ds::gameplay::breakable_source {",
          "struct AtkObjRow { uint32_t row; uint8_t atkObj; };",
          "struct RollWindow { uint32_t anim; float startS, endS; };",
          "// Same values as the converter flags (ObjectParam isBreakByPlayerCollide / isChrHit / isCamHit).",
          "constexpr uint8_t kPlayerCollide=1, kChrHit=2, kCamHit=4;"]
    for name, table in (("Pc", atk_pc), ("Npc", atk_npc)):
        ls.append(f"inline constexpr AtkObjRow kAtkObj{name}[]={{")
        rows = sorted(table.items())
        for i in range(0, len(rows), 8):
            ls.append(",".join("{%d,%d}" % r for r in rows[i:i + 8]) + ",")
        ls.append("};")
    ls.append("// Player roll: TAE type 307 PCBehavior, BehaviorJudgeID 504 (BehaviorParam_PC 504 -> AtkParam_Pc 304); seconds.")
    ls.append("constexpr RollWindow kRollWindows[]={")
    for anim, start, end in roll_windows:
        ls.append("{%d,%s,%s}," % (anim, _f(start), _f(end)))
    ls.append("};")
    ls.append("// c0000 FLVER dummy 8 (AtkParam_Pc 304 hit 0): exported bone index and bind-pose position, runtime basis.")
    ls.append(f"constexpr uint32_t kRollDummyBone={bone};")
    ls.append(f"constexpr float kRollDummyPosition[3]={{{','.join(_f(v) for v in pos)}}};")
    if roll_radius is not None:
        ls.append(f"constexpr float kRollRadius={_f(roll_radius)};")
    ls += [
        "inline uint8_t atkObjLookup(const AtkObjRow* rows, uint32_t count, uint32_t row) {",
        "    uint32_t lo=0, hi=count;",
        "    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2; if(rows[mid].row<row)lo=mid+1; else hi=mid;}",
        "    return (lo<count && rows[lo].row==row) ? rows[lo].atkObj : 0;",
        "}",
        "inline uint8_t atkObjPc(uint32_t row) { return atkObjLookup(kAtkObjPc, sizeof(kAtkObjPc)/sizeof(kAtkObjPc[0]), row); }",
        "inline uint8_t atkObjNpc(uint32_t row) { return atkObjLookup(kAtkObjNpc, sizeof(kAtkObjNpc)/sizeof(kAtkObjNpc[0]), row); }",
        "} // namespace ds::gameplay::breakable_source", ""]
    return "\n".join(ls)


def write_source_tables(out_path, atk_pc: dict, atk_npc: dict, roll_windows, dummy8, roll_radius=None) -> None:
    Path(out_path).write_text(source_tables_text(atk_pc, atk_npc, roll_windows, dummy8, roll_radius))

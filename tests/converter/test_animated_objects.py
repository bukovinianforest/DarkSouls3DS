"""Animated doors (converter --object-collision): opening-clip detection, which instances can be animated,
and that an exported door stands exactly where the static scene drew it."""
import math
import os
from pathlib import Path
from types import SimpleNamespace

import numpy as np
import pytest

from conftest import ROOT
from dsconv import animated_objects as AO
from dsconv import formats as F

GAMEPLAY_MAP = ROOT / "assets" / "generated" / "gameplay" / "low" / "sdmc" / "3ds" / "DarkSouls3DS" / "maps" / "m18_01_00_00"
GAMEPLAY_MAP = Path(os.environ.get("DS_ANIMATED_OBJECT_MAP", str(GAMEPLAY_MAP)))
IDENTITY = [0.0, 0.0, 0.0, 1.0]


def yaw_q(deg):
    h = math.radians(deg) / 2
    return [0.0, math.sin(h), 0.0, math.cos(h)]


def test_open_clip_rule():
    ref = [([0, 0, 0], IDENTITY), ([0, 1, 0], IDENTITY)]
    tracks = [0, 1]
    still = [[([0, 0, 0], IDENTITY), ([0, 1, 0], IDENTITY)]] * 2
    opens = [[([0, 0, 0], IDENTITY), ([0, 1, 0], IDENTITY)], [([0, 0, 0], IDENTITY), ([0, 1, 0], yaw_q(80))]]
    closes = [list(reversed(opens))[0], opens[0]]
    lifts = [[([0, 0, 0], IDENTITY), ([0, 1, 0], IDENTITY)], [([0, 0, 0], IDENTITY), ([0, 2.8, 0], IDENTITY)]]
    m = AO.clip_motion(opens, tracks, ref)
    assert m[0] == pytest.approx(0) and m[2] == pytest.approx(80, abs=1e-3) and AO.opens_from_reference(m)
    assert not AO.opens_from_reference(AO.clip_motion(still, tracks, ref))       # a static pose clip
    assert not AO.opens_from_reference(AO.clip_motion(closes, tracks, ref))      # starts open
    assert AO.opens_from_reference(AO.clip_motion(lifts, tracks, ref))           # a gate that lifts 1.8 m
    assert AO.clip_motion(opens, [0, 7], ref)[2] == 0                            # tracks without a bone ignored


def test_only_yaw_rotated_unscaled_instances_are_animated():
    part = SimpleNamespace(name="o1_0000", translate=(1.0, 2.0, 3.0), rotate=(0.0, 90.0, 0.0), scale=(1.0, 1.0, 1.0),
                           entity_id=1234)
    assert AO.yaw_only(part)
    name, pos, yaw, dg, eid, mask = AO.instance(part, [1, 2, 3, 4])
    assert (name, pos, eid, mask, dg) == ("o1_0000", (1.0, 2.0, -3.0), 1234, None, [1, 2, 3, 4])
    assert yaw == pytest.approx(-math.pi / 2)
    assert not AO.yaw_only(SimpleNamespace(rotate=(5.0, 90.0, 0.0), scale=(1.0, 1.0, 1.0)))
    assert not AO.yaw_only(SimpleNamespace(rotate=(0.0, 0.0, 0.0), scale=(1.2, 1.2, 1.2)))


def test_firelink_tilted_chests_match_original_msb_transform(game_dir):
    from soulstruct.darksouls1r.maps import MSB
    from dsconv import coords
    from dsconv.character import quat_to_matrix
    msb = MSB.from_path(game_dir / "map/MapStudio/m10_02_00_00.msb")
    plan, _ = AO.plan_doors(msb, game_dir / "obj", {"o0110": "door"}, lambda _: None)
    parts = plan["o0110"][2]
    assert {int(p.entity_id) for p in parts} == set(range(1021650, 1021654)) | {1021690}
    for part in parts:
        q = AO.source_chest_rotation(part)
        if part.entity_id == 1021690:
            assert AO.yaw_only(part) and q is None
            continue
        assert not AO.yaw_only(part) and q is not None
        source, _ = coords.msb_matrix((0, 0, 0), part.rotate)
        # Compare all axes, including pitch/roll, in the established mirrored frame.
        np.testing.assert_allclose(quat_to_matrix(q), np.diag(coords.MIRROR) @ source @ np.diag(coords.MIRROR), atol=1e-12)
        for change in ({"scale": (1, 1.1, 1)}, {"rotate": (float("nan"), 0, 0)},
                       {"entity_id": -1}, {"name": "unrelated"}, {"model": SimpleNamespace(name="o9999")}):
            original = dict(name=part.name, entity_id=part.entity_id, model=part.model,
                            rotate=part.rotate, scale=part.scale)
            original.update(change)
            assert AO.source_chest_rotation(SimpleNamespace(**original)) is None


def test_world_chest_binding_outputs_are_synchronized(game_dir):
    import json
    from dsconv.gameplay.world_interactions import extract, header
    source = extract(game_dir)
    assert (ROOT / "src/gameplay/progression/world_interaction_source_tables.h").read_text() == header(source)
    assert json.loads((ROOT / "data/gameplay/world-interactions.json").read_text()) == source


def test_real_door_open_clips(game_dir):
    # cell door: a00_0000 opens 80 degrees; double door and portcullis: a00_0000 is a closed pose
    for model, expect in (("o8540", 0), ("o8541", 1), ("o8542", 1)):
        open_id, clips = AO.find_open_clip(AO.load_object_binders(game_dir / "obj", model).anibnd)
        assert open_id == expect, (model, clips)
    assert clips[1]["move_m"] == pytest.approx(1.831, abs=1e-3)  # the portcullis lifts


def test_asylum_rolling_boulder_is_bound_to_source_entities(game_dir):
    """Event 11810211 animates 1811215 with clip 0, then swaps to 1811216."""
    from soulstruct.darksouls1r.maps import MSB
    msb = MSB.from_path(next((game_dir / "map" / "MapStudio").glob("m18_01_00_00.msb*")))
    plan, report = AO.plan_animated_props(msb, game_dir / "obj", lambda _message: None)
    assert report["o8530"]["animated"] is True
    binders, clip_id, parts = plan["o8530"]
    assert clip_id == 0
    assert {int(p.entity_id) for p in parts} == {1811215, 1811216}
    assert all(p.model.name == "o8530" for p in parts)
    assert report["o8530"]["source_event"] == 11810211
    assert report["o8530"]["duration"] == pytest.approx(4.33, abs=1e-2)


def test_asylum_rolling_boulder_clip_root_motion_reaches_oscar_wall_approach(game_dir):
    """The actual a00_0000 root track descends from 1811215 toward the 1811210 wall."""
    from soulstruct.havok.fromsoft.darksouls1r import AnimationHKX
    from dsconv import coords
    binders = AO.load_object_binders(game_dir / "obj", "o8530")
    entry = next(e for e in binders.anibnd.entries if "a00_0000.hkx" in e.name.lower())
    ac = entry.to_binary_file(AnimationHKX).animation_container
    ic = ac.to_interleaved_container() if not ac.is_interleaved else ac
    track_bones = list(ac.get_track_bone_indices())
    track = next(i for i, bone in enumerate(track_bones) if bone == 1)
    start = np.asarray(ic.interleaved_data[0][track].translation, dtype=np.float64)
    end = np.asarray(ic.interleaved_data[-1][track].translation, dtype=np.float64)
    # MSB yaw +90 converts to runtime yaw -90; HKX translations mirror Z like the DSA converter.
    delta = end - start
    runtime_delta = np.array([delta[0], delta[1], -delta[2]])
    cy, sy = math.cos(-math.pi / 2), math.sin(-math.pi / 2)
    runtime_delta = np.array([cy * runtime_delta[0] + sy * runtime_delta[2], runtime_delta[1],
                              -sy * runtime_delta[0] + cy * runtime_delta[2]])
    source_start = np.array([-7.958385, 209.007156, 0.487502])
    source_wall = np.array([-9.368402, 201.776993, -16.499784])
    endpoint = source_start + runtime_delta
    assert ac.hkx_animation.duration == pytest.approx(4.333333, abs=1e-4)
    assert endpoint[1] == pytest.approx(source_wall[1], abs=0.2)
    assert np.linalg.norm(endpoint[[0, 2]] - source_wall[[0, 2]]) < 4.0


def _placed_dsa_vertices(path, pos, yaw):
    data = path.read_bytes()
    c = F.read_container(data, F.CHAR_MAGIC, F.CHAR_VERSION)
    info = c.section("INFO", F.CHAR_INFO)[0]
    scale, offset = np.array(info[9:12]), np.array(info[12:15])
    vdat_off = c.sections["VDAT"][0]
    out = []
    for b in c.section("SBAT", F.SKIN_BATCH):
        voff, vcount = b[2], b[3]
        rec = np.frombuffer(data, dtype=[("pos", "<i2", 4), ("rest", "u1", 16)], count=vcount, offset=vdat_off + voff)
        out.append(rec["pos"][:, :3] * scale + offset)
    v = np.concatenate(out)
    cy, sy = math.cos(yaw), math.sin(yaw)
    rot = np.array([[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]])  # Renderer/CharacterWorld world matrix
    return v @ rot.T + np.array(pos)


@pytest.mark.parametrize("model,names", [("o8540", ("o8540_0003", "o8540_0002")), ("o8541", ("o8541_0001",)),
                                         ("o8544", ("o8544_0000",))])
def test_exported_door_matches_the_static_placement(game_dir, model, names):
    """The cell door o8540_0003 (yaw 0) and o8540_0002 (yaw -90), the double doors (one rigid mesh with
    both leaves, each vertex local to its own hinge bone): bind-pose vertices of the exported model at
    the instance transform cover the box the static scene's placement covers."""
    dsa = GAMEPLAY_MAP / "objs" / model / f"{model}.dsa"
    if not dsa.exists():
        pytest.skip("gameplay set not converted with --object-collision")
    from soulstruct.containers import Binder
    from soulstruct.darksouls1r.maps import MSB
    from soulstruct.flver import FLVER
    from dsconv import coords
    from dsconv.flver_import import load_model
    msb = MSB.from_path(next((game_dir / "map" / "MapStudio").glob("m18_01_00_00.msb*")))
    b = Binder.from_path(game_dir / "obj" / f"{model}.objbnd.dcx")
    flver = load_model(FLVER.from_bytes(next(e for e in b.entries if e.name.lower().endswith(".flver")).data), model)
    local = np.concatenate([m.positions for m in flver.meshes]).astype(np.float64)
    c = F.read_container(dsa.read_bytes(), F.CHAR_MAGIC, F.CHAR_VERSION)
    insts = {r[0].split(b"\0")[0].decode(): r for r in c.section("INST", F.CHAR_INSTANCE)}
    for name in names:
        part = next(p for p in msb.objects if p.name == name)
        lin, trans = coords.msb_matrix(part.translate, part.rotate, getattr(part, "scale", (1, 1, 1)))
        static = (local @ lin.T + trans) * coords.MIRROR
        inst = insts[name]
        animated = _placed_dsa_vertices(dsa, inst[1:4], inst[4])
        np.testing.assert_allclose(animated.min(0), static.min(0), atol=0.01)
        np.testing.assert_allclose(animated.max(0), static.max(0), atol=0.01)


def test_exported_doors_validate(game_dir):
    if not (GAMEPLAY_MAP / "objs").exists():
        pytest.skip("gameplay set not converted with --object-collision")
    from dsconv.validate import validate_character_bytes
    models = sorted(p.name for p in (GAMEPLAY_MAP / "objs").iterdir())
    # This directory also holds the starting corpse and the REMO-only grille.
    # Check the exact current source plan, rather than an obsolete five-prop fixture.
    from soulstruct.darksouls1r.maps import MSB
    msb=MSB.from_path(game_dir/'map/MapStudio/m18_01_00_00.msb')
    plan,_=AO.plan_animated_props(msb,game_dir/'obj',lambda message:None)
    for model in ('o8540','o8541','o8542','o8544'):
        binders=AO.load_object_binders(game_dir/'obj',model)
        clip,_=AO.find_open_clip(binders.anibnd)
        assert clip is not None
        plan[model]=(binders,clip,None)
    assert set(models)==set(plan)
    assert {'o8540','o8541','o8542','o8544'} <= set(plan)
    for m in models:
        data = (GAMEPLAY_MAP / "objs" / m / f"{m}.dsa").read_bytes()
        assert validate_character_bytes(data, GAMEPLAY_MAP / "objs" / m)["errors"] == []
        c = F.read_container(data, F.CHAR_MAGIC, F.CHAR_VERSION)
        animations=c.section('ANIM',F.CHAR_ANIM)
        clip=plan[m][1]
        assert len(animations)==(0 if clip is None else 1)
        if clip is not None: assert animations[0][0]==clip


def test_exported_door_actions():
    """ObjActParam rows (id = model number) become each door's OACT section: the player's push clip, the
    door clip it plays, the reach and the dummy the push is aligned to; the portcullis has no row."""
    if not (GAMEPLAY_MAP / "objs").exists():
        pytest.skip("gameplay set not converted with --object-collision")
    import struct
    import zlib
    from dsconv.validate import validate_character_bytes
    expect = {"o8540": (7110, 0, 0.6), "o8541": (7120, 1, 0.7), "o8544": (7120, 1, 0.7), "o8542": None}
    for model, want in expect.items():
        data = (GAMEPLAY_MAP / "objs" / model / f"{model}.dsa").read_bytes()
        c = F.read_container(data, F.CHAR_MAGIC, F.CHAR_VERSION)
        if want is None:
            assert "OACT" not in c.sections
            continue
        (player, obj, dist, pa, oa, px, py, pz, fx, fy, fz, _), = c.section("OACT", F.CHAR_OBJ_ACTION)
        assert (player, obj) == want[:2] and dist == pytest.approx(want[2]) and (pa, oa) == (60.0, 60.0)
        assert math.hypot(fx, fz) == pytest.approx(1.0) and fy == 0.0 and abs(py) < 0.05
    # the validator rejects a damaged record
    path = GAMEPLAY_MAP / "objs" / "o8540" / "o8540.dsa"
    data = bytearray(path.read_bytes())
    c = F.read_container(bytes(data), F.CHAR_MAGIC, F.CHAR_VERSION)
    off = c.sections["OACT"][0]
    struct.pack_into("<f", data, off + 12, 200.0)  # player angle
    hdr = list(F.FILE_HEADER.unpack_from(data, 0))
    hdr[7] = zlib.crc32(bytes(data[F.FILE_HEADER.size:hdr[6]])) & 0xFFFFFFFF
    F.FILE_HEADER.pack_into(data, 0, *hdr)
    assert any("object action" in e for e in validate_character_bytes(bytes(data), path.parent)["errors"])

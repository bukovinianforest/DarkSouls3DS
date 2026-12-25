"""Firelink Shrine <-> Undead Parish lift o1460 (m10_02): object export, collision split, static draw, travel BVH,
doorway strips, the generated header and the lift's sounds.

Needs your game files (DS_SOURCE_ROOT) and tex3ds (TEX3DS, default: $DEVKITPRO/tools/bin/tex3ds).
The collision and scene tests also need DS_LIFT_BASE, a converted bundle root with maps/<id>/.
"""
import json
import math
import os
import struct
from pathlib import Path

import numpy as np
import pytest

from conftest import ROOT
from dsconv import bvh_sweep, formats as F, sound
from dsconv.bvh import build_bvh
from dsconv.gameplay import firelink_lift as FL, parish_gate as PG
from dsconv.gameplay.burg_taurus_route import TRI_DTYPE as TRI
from dsconv.validate import validate_bvh_bytes, validate_collision_bytes
from test_breakable_pack import covers_vertical_travel

GAME = os.environ.get("DS_SOURCE_ROOT")
BASE = os.environ.get("DS_LIFT_BASE")
TEX3DS = Path(os.environ.get("TEX3DS", os.path.join(os.environ.get("DEVKITPRO", "/opt/devkitpro"), "tools/bin/tex3ds")))
KEY = np.dtype([("q", "<i2", 4), ("t", "<i2", 3), ("pad", "<i2")])
HEADER = ROOT / "src/gameplay/progression/firelink_lift_source.h"

needs_game = pytest.mark.skipif(not GAME, reason="DS_SOURCE_ROOT not set")
needs_base = pytest.mark.skipif(not (GAME and BASE), reason="DS_SOURCE_ROOT and DS_LIFT_BASE not set")
needs_maps = pytest.mark.skipif(not BASE, reason="DS_LIFT_BASE not set")


@pytest.fixture(scope="module")
def lift(tmp_path_factory):
    if not GAME:
        pytest.skip("DS_SOURCE_ROOT not set")
    if not TEX3DS.is_file():
        pytest.skip(f"tex3ds not found at {TEX3DS}")
    out = tmp_path_factory.mktemp("lift")
    report = FL.export_object(Path(GAME), out, out / "cache", TEX3DS)
    return out, (out / "objs/o1460/o1460.dsa").read_bytes(), report


def bones_by_name(dsa):
    return {b[21].split(b"\0")[0].decode(): b for b in F.read_character(dsa).section("BONE", F.CHAR_BONE)}


def track_translation(dsa, clip, bone):
    """(frames, 3) local translation of one bone over a clip (runtime space), and the clip's fps."""
    c = F.read_character(dsa)
    tracks = c.section("INFO", F.CHAR_INFO)[0][2]
    anim, = [a for a in c.section("ANIM", F.CHAR_ANIM) if a[0] == clip]
    keys = np.frombuffer(c.section("KEYS")[0], dtype=KEY)
    first = anim[6] // F.ANIM_KEY.size
    frames = keys[first:first + anim[1] * tracks].reshape(anim[1], tracks)
    return frames["t"][:, bones_by_name(dsa)[bone][1]].astype(np.float64) * anim[5], anim[3]


def sample(dsa, clip, bone, seconds):
    t, fps = track_translation(dsa, clip, bone)
    f = seconds * fps
    i = min(int(f), len(t) - 2)
    a = f - i
    return t[i] * (1.0 - a) + t[i + 1] * a


@needs_game
def test_export_has_clips_and_sounds(lift):
    _out, dsa, report = lift
    c = F.read_character(dsa)
    assert {a[0] for a in c.section("ANIM", F.CHAR_ANIM)} == {0, 1, 2, 11, 12, 21, 22}
    assert {(3, 146000000), (3, 120000004), (3, 146000001)} <= sound.tae_sounds_of(dsa)
    assert {d[0] for d in c.section("DMY1", F.CHAR_DUMMY)} == {100, 101, 102}
    inst, = c.section("INST", F.CHAR_INSTANCE)
    assert inst[0].split(b"\0")[0] == b"o1460_0000"
    assert np.allclose(inst[1:4], (-7.220003, -44.5354, -108.06747), atol=1e-4)
    assert inst[4] == pytest.approx(0.0, abs=1e-6)
    groups = {32 * w + b for w in range(4) for b in range(32) if inst[5 + w] >> b & 1}
    assert groups == {7, 10, 15, 16, 17, 99}
    assert inst[9] == 1021000
    assert report["skipped_meshes"] == [] and report["validation_errors"] == []


@needs_game
def test_reference_pose_is_flver_bind(lift):
    """BONE holds the FLVER bind pose (the HKX skeleton's reference pose puts the gates at x 1.1 / 1.2)."""
    bones = bones_by_name(lift[1])
    for name in ("_00", "_10"):
        assert bones[name][15] == pytest.approx(72.7553, abs=1e-3)
    for name, x, z in (("_01", 1.65, 2.7385), ("_02", 1.75, 2.7385), ("_11", 1.65, -1.2385), ("_12", 1.75, -1.9885)):
        assert bones[name][14] == pytest.approx(x, abs=1e-3)
        assert -bones[name][16] == pytest.approx(z, abs=1e-3)     # runtime z is mirrored


@needs_game
def test_clip_motion_survives(lift):
    dsa = lift[1]
    rise = sample(dsa, 1, "_00", 19.30)[1] - sample(dsa, 1, "_00", 2.07)[1]
    assert rise == pytest.approx(72.95, abs=0.02)
    # a gate bone is not a root track: the root lock must not drop its z slide
    slide = sample(dsa, 0, "_01", 1.7)[2] - sample(dsa, 0, "_01", 0.0)[2]
    assert abs(slide) == pytest.approx(1.5, abs=0.01)


@needs_game
def test_export_posed_copy_keywords(lift, tmp_path):
    """Ruling R2: a posed copy (Task 5) reuses export_object with its own clips and instance."""
    instance = ("o1460_0000", (-7.220003, -44.5354, -108.06747), 0.0, [1 << 24, 0, 0, 0], 1021000, None)
    FL.export_object(Path(GAME), tmp_path, lift[0] / "cache", TEX3DS, anim_ids=(11, 12), instance=instance)
    c = F.read_character((tmp_path / "objs/o1460/o1460.dsa").read_bytes())
    assert {a[0] for a in c.section("ANIM", F.CHAR_ANIM)} == {11, 12}
    inst, = c.section("INST", F.CHAR_INSTANCE)
    assert list(inst[5:9]) == [1 << 24, 0, 0, 0]


def _part_names(collision):
    return [p[0].split(b"\0")[0].decode() for p in F.read_collision(collision).section("CPRT", F.COLL_PART)]


def _vertex_count(dsa):
    return sum(r[3] for r in F.read_character(dsa).section("SBAT", F.SKIN_BATCH))


@pytest.fixture(scope="module")
def burg_copy(lift, tmp_path_factory):
    if not BASE:
        pytest.skip("DS_LIFT_BASE not set")
    out = tmp_path_factory.mktemp("burg_copy")
    burg = Path(BASE) / "maps" / FL.BURG
    reports = {drop: FL.export_burg_copy(Path(GAME), burg, out / str(drop), lift[0] / "cache", TEX3DS,
                                         drop_chains=drop) for drop in (False, True)}
    return out, reports


@needs_base
def test_burg_copy(burg_copy, lift):
    """The m10_01 copy: clips 11/12 only, the m10_02 placement, the lift room floor's display groups as its draw
    groups, no collision; drop_chains leaves out the chain mesh (FLVER mesh 3, 3088 vertices)."""
    out, reports = burg_copy
    burg = Path(BASE) / "maps" / FL.BURG
    rows = F.read_collision((burg / "collision.dsc").read_bytes()).section("CPRT", F.COLL_PART)
    room, = [r for r in rows if r[0].split(b"\0")[0] == b"h1024B1"]
    ref, = F.read_character(lift[1]).section("INST", F.CHAR_INSTANCE)
    dsas = {}
    for drop in (False, True):
        folder = out / str(drop)
        assert sorted(p.relative_to(folder).as_posix() for p in folder.rglob("*.dsa")) == ["objs/o1460/o1460.dsa"]
        assert not list(folder.rglob("collision.*"))
        dsas[drop] = (folder / "objs/o1460/o1460.dsa").read_bytes()
        c = F.read_character(dsas[drop])
        assert {a[0] for a in c.section("ANIM", F.CHAR_ANIM)} == {11, 12}
        inst, = c.section("INST", F.CHAR_INSTANCE)
        assert inst[:5] == ref[:5] and inst[9:] == ref[9:]          # name, position, yaw, entity, display mask
        assert list(inst[5:9]) == list(room[1:5]) and inst[5] >> 24 & 1
        assert reports[drop]["draw_groups"] == list(room[1:5])
    assert not [n for n in _part_names((burg / "collision.dsc").read_bytes()) if n.startswith("o1460")]
    dropped = _vertex_count(dsas[False]) - _vertex_count(dsas[True])
    assert dropped == pytest.approx(3088, rel=0.05)
    assert reports[True]["chains_dropped"] and not reports[False]["chains_dropped"]
    assert len(dsas[True]) < len(dsas[False])


def floor_top(vertices, triangles, flags):
    """y of the largest walkable triangle (the platform floor's top face)."""
    tri = vertices[triangles]
    area = 0.5 * np.linalg.norm(np.cross(tri[:, 1] - tri[:, 0], tri[:, 2] - tri[:, 0]), axis=1)
    area[(flags & 1) == 0] = 0.0
    return float(tri[int(np.argmax(area)), :, 1].mean())


@needs_base
def test_split_collision(lift):
    from soulstruct.darksouls1r.maps import MSB
    from dsconv.breakable_collision import intact_physics
    game, dsa = Path(GAME), lift[1]
    msb = MSB.from_path(game / "map/MapStudio" / (FL.MAP + ".msb"))
    part, = [p for p in msb.objects if p.name == FL.PART]
    source = (Path(BASE) / "maps" / FL.MAP / "collision.dsc").read_bytes()
    out = FL.split_collision(source, intact_physics(game / "obj", "o1460", {}), part, dsa)
    assert validate_collision_bytes(out)["errors"] == []

    before, after = F.read_collision(source), F.read_collision(out)
    old_parts, new_parts = before.section("CPRT", F.COLL_PART), after.section("CPRT", F.COLL_PART)
    names = [p[0].split(b"\0")[0].decode() for p in new_parts]
    lift_parts = [*FL.PLATFORM_BODIES, *FL.GATE_BODIES]
    assert FL.PART not in names and all(names.count(n) == 1 for n in lift_parts)
    assert all(new_parts[names.index(n)][-1] == 3 for n in lift_parts)
    # every other part keeps its record and its order
    kept_old = [F.COLL_PART.pack(*p) for p in old_parts if p[0].split(b"\0")[0].decode() != FL.PART]
    kept_new = [F.COLL_PART.pack(*p) for p, n in zip(new_parts, names) if n not in lift_parts]
    assert kept_old == kept_new

    vertices = np.frombuffer(after.section("CVTX")[0], "<f4").reshape(-1, 3).astype(np.float64)
    tris = np.frombuffer(after.section("CTRI")[0], dtype=TRI)
    for name in FL.PLATFORM_BODIES:
        mine = tris[tris["part"] == names.index(name)]
        assert floor_top(vertices, mine["v"], mine["flags"]) == pytest.approx(28.22, abs=0.01)

    inst_x, inst_z = -7.220003, -108.06747
    for name, (pair, clip) in FL.GATE_BODIES.items():
        mine = tris[tris["part"] == names.index(name)]
        v = vertices[np.unique(mine["v"])]
        # the pair's two gates stand at model x 1.65 and 1.75; split them at 1.70
        for bone, side in zip(pair, (v[:, 0] < inst_x + 1.70, v[:, 0] >= inst_x + 1.70)):
            closed = inst_z + track_translation(dsa, clip, bone)[0][-1][2]
            body = v[side]
            assert len(body) == 8
            assert 0.5 * (body[:, 2].min() + body[:, 2].max()) == pytest.approx(closed, abs=0.01)


@needs_base
def test_static_draw_hidden():
    scene = (Path(BASE) / "maps" / FL.MAP / "scene.dsm").read_bytes()
    out = FL.hide_static(scene)
    before = F.read_container(scene, F.SCENE_MAGIC, F.SCENE_VERSION)
    after = F.read_container(out, F.SCENE_MAGIC, F.SCENE_VERSION)
    parts = before.section("PART", F.PART)
    old_raw, new_raw = before.section("CHNK")[0], after.section("CHNK")[0]
    hidden = 0
    for i, (a, b) in enumerate(zip(before.section("CHNK", F.CHUNK), after.section("CHNK", F.CHUNK))):
        if parts[a[19]][0].split(b"\0")[0] == FL.PART.encode():
            assert a[18] and a[22]                                  # it was drawn
            assert (b[18], b[22], b[24], b[25]) == (0, 0, 0, 0)      # no batches, no triangles, both LODs
            hidden += 1
        else:
            span = slice(i * F.CHUNK.size, (i + 1) * F.CHUNK.size)
            assert old_raw[span] == new_raw[span]
    assert hidden >= 1
    assert all(before.section(tag)[0] == after.section(tag)[0] for tag in before.sections if tag != "CHNK")


@needs_game
def test_export_refuses_unbound_sound_dummy(lift, tmp_path, monkeypatch):
    """A TAE PlaySound event whose dummy cannot be bound stops the export instead of losing the sound."""
    monkeypatch.setattr(FL, "SOUND_DUMMIES", (100, 101))   # 102 is unattached and no longer bound fixed
    with pytest.raises(ValueError, match="102"):
        FL.export_object(Path(GAME), tmp_path, lift[0] / "cache", TEX3DS)


# --- travel BVH ----------------------------------------------------------------------------------------------

def _sweep_gate_bvh_before(collision, data, minimum, maximum):
    """parish_gate.sweep_gate_bvh as it was before it delegated to bvh_sweep.sweep_parts (the reference)."""
    coll = F.read_collision(collision)
    bvh = F.read_container(data, F.BVH_MAGIC, F.BVH_VERSION)
    header, = bvh.section('BVHH', F.BVH_HEADER)
    if header[8] != struct.unpack_from('<I', collision, 24)[0]:
        raise ValueError('BVH does not belong to input collision')
    part, = [i for i, p in enumerate(coll.section('CPRT', F.COLL_PART)) if p[0].rstrip(b'\0') == b'o1201_1000']
    affected = {i for i, tr in enumerate(coll.section('CTRI', F.COLL_TRIANGLE)) if tr[3] == part}
    indices = [v for (v,) in bvh.section('BVHT', struct.Struct('<I'))]
    nodes = [list(node) for node in bvh.section('BVHN', F.BVH_NODE)]
    out = bytearray(data)
    down = math.ceil(-minimum / header[4]) + 1
    up = math.ceil(maximum / header[4]) + 1
    for i in range(len(nodes)-1, -1, -1):
        row = nodes[i]
        link = row[6]
        if link & F.BVH_LEAF_BIT:
            first, count = link & 0xffffff, (link >> 24) & 0x7f
            if not affected.intersection(indices[first:first+count]):
                continue
            row[1] -= down
            row[4] += up
            if row[1] < 0 or row[4] > 65535:
                raise ValueError('gate motion below BVH quantization range')
        else:
            lower = min(nodes[i+1][1], nodes[link][1])
            upper = max(nodes[i+1][4], nodes[link][4])
            if row[1] <= lower and row[4] >= upper:
                continue
            row[1] = min(lower, row[1])
            row[4] = max(upper, row[4])
        F.BVH_NODE.pack_into(out, bvh.sections['BVHN'][0] + i * F.BVH_NODE.size, *row)
    return PG.seal(out, bvh)


@needs_maps
def test_sweep_parts_matches_gate():
    """Ruling R11: the generic sweep reproduces the Parish gate sweep byte for byte on the bundle's Burg files."""
    burg = Path(BASE) / "maps" / FL.BURG
    c, b = (burg / "collision.dsc").read_bytes(), (burg / "collision.bvh").read_bytes()
    lo, hi = PG.gate_stroke((burg / "objs/o1201/o1201.dsa").read_bytes())
    want = _sweep_gate_bvh_before(c, b, lo, hi)
    assert want != b
    assert bvh_sweep.sweep_parts(c, b, {b"o1201_1000": (lo, hi)}) == want
    assert PG.sweep_gate_bvh(c, b, lo, hi) == want


def _quads(tmp_path, quads):
    """A collision.dsc of horizontal walkable quads {part name: (x0, y, z0)}, 2 x 2 m each, one part per quad."""
    from dsconv import collision as C
    data = C.CollisionData()
    verts, tris = [], []
    for i, (x, y, z) in enumerate(quads.values()):
        verts += [(x, y, z), (x + 2, y, z), (x + 2, y, z + 2), (x, y, z + 2)]
        tris += [(4 * i, 2 + 4 * i, 1 + 4 * i), (4 * i, 3 + 4 * i, 2 + 4 * i)]
    data.vertices, data.triangles = np.array(verts, np.float32), np.array(tris, np.uint32)
    data.tri_part = np.repeat(np.arange(len(quads), dtype=np.uint16), 2)
    data.tri_material = np.zeros(len(tris), np.uint8)
    data.tri_flags = np.ones(len(tris), np.uint8)
    data.parts = [C.CollisionPart(name, [0] * 4, [0] * 4, None, data.vertices[4 * i:4 * i + 4].min(0),
                                  data.vertices[4 * i:4 * i + 4].max(0)) for i, name in enumerate(quads)]
    C.write_collision(data, {}, tmp_path / "collision.dsc")
    return (tmp_path / "collision.dsc").read_bytes()


def test_sweep_parts_rules(tmp_path):
    """Several parts in one call, the uint16 range, unknown parts and a stroke that leaves the stored pose."""
    # far apart in x, so a leaf-2 build gives every quad its own leaf
    coll = _quads(tmp_path, {"ground": (0, 0, 0), "pa": (100, 10, 0), "pb": (200, 10, 0), "roof": (300, 30, 0)})
    plain = build_bvh(coll, 2)[0]
    strokes = {b"pa": (-2.0, 1.0), b"pb": (-9.5, 0.25)}
    both = bvh_sweep.sweep_parts(coll, plain, strokes)
    one = bvh_sweep.sweep_parts(coll, bvh_sweep.sweep_parts(coll, plain, {b"pa": strokes[b"pa"]}),
                                {b"pb": strokes[b"pb"]})
    assert both == one                                     # no shared leaf: one call equals two
    assert validate_bvh_bytes(both, coll)["errors"] == []
    for part, (lo, hi) in zip((1, 2), strokes.values()):
        assert not covers_vertical_travel(coll, plain, part, lo, hi)
        assert covers_vertical_travel(coll, both, part, lo, hi)
    for part in (0, 3):                                    # unswept parts keep their leaves
        assert covers_vertical_travel(coll, both, part, 0.0, 0.0)
        assert not covers_vertical_travel(coll, both, part, -1.0, 0.0)
    with pytest.raises(ValueError, match="uint16"):
        bvh_sweep.sweep_parts(coll, plain, {b"pa": (-11.0, 0.0)})          # below the ground: below the range
    with pytest.raises(ValueError, match="uint16"):
        bvh_sweep.sweep_parts(coll, plain, {b"pa": (0.0, 21.0)})           # above the roof
    for low, high in ((-11.0, 0.0), (0.0, 21.0)):          # a wider range takes both, and keeps every part covered
        wide = bvh_sweep.cover_height(plain, 10 + low - .1, 10 + high + .1)
        assert wide != plain and validate_bvh_bytes(wide, coll)["errors"] == []
        assert all(covers_vertical_travel(coll, wide, part, 0.0, 0.0) for part in range(4))
        moved = bvh_sweep.sweep_parts(coll, wide, {b"pa": (low, high)})
        assert validate_bvh_bytes(moved, coll)["errors"] == [] and covers_vertical_travel(coll, moved, 1, low, high)
    assert bvh_sweep.cover_height(plain, 0.0, 30.0) == plain
    with pytest.raises(ValueError, match="no collision part"):
        bvh_sweep.sweep_parts(coll, plain, {b"missing": (-1.0, 0.0)})
    with pytest.raises(ValueError, match="stored"):
        bvh_sweep.sweep_parts(coll, plain, {b"pa": (0.1, 0.2)})
    (tmp_path / "other").mkdir()
    other = _quads(tmp_path / "other", {"pa": (100, 10, 0), "pb": (200, 10, 0), "roof": (300, 30, 0)})
    with pytest.raises(ValueError, match="belong"):
        bvh_sweep.sweep_parts(other, plain, strokes)


@needs_game
def test_stroke(lift):
    low, high = FL.stroke(lift[1])
    assert low == pytest.approx(-72.755, abs=0.01)
    assert high == pytest.approx(0.195, abs=0.01)


# --- doorway strips --------------------------------------------------------------------------------------------

def _tris(blob):
    c = F.read_collision(blob)
    names = [p[0].split(b"\0")[0].decode() for p in c.section("CPRT", F.COLL_PART)]
    vertices = np.frombuffer(c.section("CVTX")[0], "<f4").reshape(-1, 3).astype(np.float64)
    tris = np.frombuffer(c.section("CTRI")[0], dtype=TRI)
    return c, names, vertices, tris


@needs_maps
def test_doorway_strips():
    maps = Path(BASE) / "maps"
    burg, firelink = ((maps / m / "collision.dsc").read_bytes() for m in (FL.BURG, FL.MAP))
    new_burg, new_firelink = FL.doorway_strips(burg, firelink)
    eps = 1e-3
    for old, new, name, x, inside in ((burg, new_burg, "h0017B2_0000_L", (-5.72, -3.22), True),
                                      (firelink, new_firelink, "h1024B1_0000_L", (-3.34, -1.28), False)):
        assert validate_collision_bytes(new)["errors"] == []
        before, old_names, _, old_tris = _tris(old)
        after, names, vertices, tris = _tris(new)
        assert names[:-1] == old_names and names[-1] == name
        old_rows = [F.COLL_PART.pack(*p) for p in before.section("CPRT", F.COLL_PART)]
        new_rows = after.section("CPRT", F.COLL_PART)
        assert [F.COLL_PART.pack(*p) for p in new_rows[:-1]] == old_rows          # the original part records
        assert new_rows[-1][1:9] == (0,) * 8 and new_rows[-1][9] == -1 and new_rows[-1][-1] == 0
        assert np.array_equal(tris[:len(old_tris)], old_tris)
        assert all(after.section(tag)[0] == before.section(tag)[0] for tag in ("NVTX", "NTRI"))
        mine = tris[tris["part"] == len(names) - 1]
        assert len(mine) >= 2 and (mine["flags"] & 1).all()
        tri = vertices[mine["v"]]
        lo, hi = tri.min(1), tri.max(1)
        box_lo, box_hi = np.array([x[0], 28.2, -110.0]), np.array([x[1], 28.7, -106.1])
        if inside:
            assert (lo >= box_lo - eps).all() and (hi <= box_hi + eps).all()
        else:   # touching the band (copied whole), its floor inside the height band
            assert (hi >= box_lo - eps).all() and (lo <= box_hi + eps).all()
            assert (lo[:, 1] >= 28.2).all() and (hi[:, 1] <= 28.7).all()
        # the strip's own vertex block (never shared with another part)
        assert np.intersect1d(np.unique(mine["v"]), np.unique(tris[tris["part"] != len(names) - 1]["v"])).size == 0
    assert len(new_burg) > len(burg) and len(new_firelink) > len(firelink)


# --- the step: overlay, BVHs, pack ------------------------------------------------------------------------------

@pytest.fixture(scope="module")
def overlay(lift, tmp_path_factory):
    if not BASE:
        pytest.skip("DS_LIFT_BASE not set")
    out = tmp_path_factory.mktemp("overlay") / "maps"
    report = FL.export(Path(GAME), Path(BASE) / "maps", out, lift[0] / "cache", TEX3DS)
    return out, report


def _part(blob, name):
    names = [p[0].split(b"\0")[0].decode() for p in F.read_collision(blob).section("CPRT", F.COLL_PART)]
    assert names.count(name) == 1, name
    return names.index(name)


@needs_base
def test_export_overlay(overlay):
    out, report = overlay
    fl, burg = out / FL.MAP, out / FL.BURG
    assert sorted(p.name for p in fl.iterdir()) == ["collision.bvh", "collision.dsc", "objs", "scene.dsm"]
    assert sorted(p.name for p in burg.iterdir()) == ["collision.bvh", "collision.dsc", "objs"]
    assert (fl / "objs/o1460/o1460.dsa").is_file()
    # the posed copy in m10_01: clips 11/12, no collision part
    posed = F.read_character((burg / "objs/o1460/o1460.dsa").read_bytes())
    assert {a[0] for a in posed.section("ANIM", F.CHAR_ANIM)} == {11, 12}
    assert not [n for n in _part_names((burg / "collision.dsc").read_bytes()) if n.startswith("o1460")]
    assert report["burg_copy"]["dsa"] == "objs/o1460/o1460.dsa"
    for folder, leaf in ((fl, 4), (burg, 6)):
        c, b = (folder / "collision.dsc").read_bytes(), (folder / "collision.bvh").read_bytes()
        assert validate_collision_bytes(c)["errors"] == []
        assert validate_bvh_bytes(b, c)["errors"] == []
        assert F.read_container(b, F.BVH_MAGIC, F.BVH_VERSION).section("BVHH", F.BVH_HEADER)[0][9] == leaf
    coll = (fl / "collision.dsc").read_bytes()
    rows = F.read_collision(coll).section("CPRT", F.COLL_PART)
    zone = {r[0].split(b"\0")[0].decode() for r in rows if r[-1] & F.COLL_PART_ZONE_ONLY}
    assert zone == {"h0118B2_0000", "h7015B2_0000", "h7016B2_0000", "h7017B2_0000", "h7019B2_0000"}
    for name in (*FL.PLATFORM_BODIES, *FL.GATE_BODIES, "h1024B1_0000_L"):
        _part(coll, name)
    _part((burg / "collision.dsc").read_bytes(), "h0017B2_0000_L")
    # bundle19's Burg has the Parish gate: its sweep is kept on the rebuilt leaf-6 BVH (ruling R3)
    assert report[FL.BURG]["sweeps"].keys() == {"o1201_1000"}
    assert report[FL.MAP]["sweeps"].keys() == {"o1460_0000_PA", "o1460_0000_PB"}
    assert report["stroke"] == pytest.approx(FL.stroke((fl / "objs/o1460/o1460.dsa").read_bytes()))


@needs_base
def test_lift_bvh_covers_travel(overlay):
    fl = overlay[0] / FL.MAP
    coll, bvh = (fl / "collision.dsc").read_bytes(), (fl / "collision.bvh").read_bytes()
    low, high = FL.stroke((fl / "objs/o1460/o1460.dsa").read_bytes())
    plain = build_bvh(coll, 4)[0]
    for name in FL.PLATFORM_BODIES:
        part = _part(coll, name)
        assert covers_vertical_travel(coll, bvh, part, low, high), name
        assert not covers_vertical_travel(coll, plain, part, low, high), name
    burg = overlay[0] / FL.BURG
    coll, bvh = (burg / "collision.dsc").read_bytes(), (burg / "collision.bvh").read_bytes()
    gate = PG.gate_stroke((Path(BASE) / "maps" / FL.BURG / "objs/o1201/o1201.dsa").read_bytes())
    assert covers_vertical_travel(coll, bvh, _part(coll, "o1201_1000"), *gate)


@needs_base
def test_pack_keeps_lift_sweep(overlay, lift, tmp_path):
    from dsconv import breakable_pack as P, textures as T
    fl = overlay[0] / FL.MAP
    conv = T.Tex3dsConverter(TEX3DS, lift[0] / "cache" / "textures", 4)
    report = P.pack_map(Path(GAME), fl, tmp_path / "out", FL.MAP, conv, tmp_path / "work")
    coll, bvh = (tmp_path / "out/collision.dsc").read_bytes(), (tmp_path / "out/collision.bvh").read_bytes()
    low, high = FL.stroke((fl / "objs/o1460/o1460.dsa").read_bytes())
    for name in FL.PLATFORM_BODIES:
        assert covers_vertical_travel(coll, bvh, _part(coll, name), low, high), name
        assert report["moving_part_sweeps"][name] == pytest.approx((low, high))
    P.check_bvh_coverage((fl / "collision.dsc").read_bytes(), (fl / "collision.bvh").read_bytes(), coll, bvh)
    _part(coll, "h1024B1_0000_L")


# --- generated header ------------------------------------------------------------------------------------------

REGIONS = {  # Global Constraints table: game position -> runtime (x, y, -z), box 1.2 x 1.2 x 0.5, base-anchored
    1022000: (-7.22, -44.65, -106.79), 1022001: (-7.22, -44.65, -109.30),
    1022002: (-7.22, 28.25, -106.83), 1022003: (-7.23, 28.25, -109.30)}


@needs_game
def test_header_matches_data(lift):
    d = FL.extract(Path(GAME), lift[1])
    assert [r[0] for r in d["regions"]] == sorted(REGIONS)
    for rid, x, y, z, hx, hz, h in d["regions"]:
        assert (x, y, z) == pytest.approx(REGIONS[rid], abs=1e-3)
        assert (hx, hz, h) == pytest.approx((0.6, 0.6, 0.5), abs=1e-6)
    assert (d["entity"], d["flag_activated"], d["flag_a_bottom"]) == (1021000, 11020300, 11020302)
    assert d["clips"] == {"first_down": 0, "a_up": 1, "a_down": 2, "pose_s0": 11, "pose_s1": 12,
                          "plates_s0": 21, "plates_s1": 22}
    assert d["ride_duration"] == pytest.approx(21.6667, abs=1e-3)
    assert d["bind_y"] == pytest.approx(72.7553, abs=1e-4)
    assert d["stroke"] == pytest.approx(FL.stroke(lift[1]))
    assert d["footprint"] == pytest.approx((1.4, 1.088), abs=1e-3)
    assert d["platform_x"] == pytest.approx(-7.22, abs=1e-3)
    assert d["platform_z"] == pytest.approx((-109.306, -106.829), abs=1e-3)
    assert (d["closing_pair"], d["opening_pair"]) == ([0, 1, 0], [1, 0, 1])
    assert 0.03 < d["gate_close_mid"] < 1.67 and 20.03 < d["gate_open_mid"] < 21.67
    assert (d["seam_x"], d["seam_margin"], d["seam_z"], d["seam_y"], d["seam_y_band"]) == \
        (-3.28, 0.05, (-110.0, -106.1), 28.46, 0.75)
    assert d["sound_dummies"] == [100, 101, 102]
    assert set(d["sources"]) >= {"map/MapStudio/m10_02_00_00.msb", "obj/o1460.objbnd.dcx"}
    assert FL.header(d) == HEADER.read_text()


# --- sounds (ruling R7) ----------------------------------------------------------------------------------------

@needs_base
def test_lift_sounds_in_firelink_bank(lift, tmp_path):
    """The record's lift entry is the DSA's PlaySound cues; the additions port puts every one in the m10_02 bank."""
    import sys
    sys.path.insert(0, str(ROOT / "tools"))
    from build_system.ports import audio
    record = json.loads((ROOT / "tools/build_system/ports/sound_banks.json").read_text())
    entry, = [a for a in record["additions"] if a["name"] == "firelink-lift"]
    cues = sorted(sound.tae_sounds_of(lift[1]))
    assert entry["maps"] == [FL.MAP] and entry["fevs"] == ["frpg_m10"] and entry["floors"] == []
    assert [tuple(c) for c in entry["cues"]] == cues
    bundle = tmp_path / "bundle"
    for name in ("m18_01_00_00", FL.BURG, FL.MAP):
        (bundle / "maps" / name).mkdir(parents=True)
        (bundle / "maps" / name / "sounds.dsb").symlink_to(Path(BASE) / "maps" / name / "sounds.dsb")
    report = audio.additions(Path(GAME), record, bundle, tmp_path / "out")
    bank = F.read_container((tmp_path / "out/maps" / FL.MAP / "sounds.dsb").read_bytes(), F.SOUND_MAGIC,
                            F.SOUND_VERSION)
    have = {(r[0], r[3]) for r in bank.section("SEVT", F.SOUND_EVENT)}
    assert set(cues) <= have
    before, after = report[FL.MAP]["bytes"]
    assert 0 < after - before < 512 * 1024
    for other in ("m18_01_00_00", FL.BURG):   # the entry is limited to m10_02
        old = F.read_container((Path(BASE) / "maps" / other / "sounds.dsb").read_bytes(), F.SOUND_MAGIC,
                               F.SOUND_VERSION)
        new = F.read_container((tmp_path / "out/maps" / other / "sounds.dsb").read_bytes(), F.SOUND_MAGIC,
                               F.SOUND_VERSION)
        lift_ids = {c[1] for c in cues}
        assert not lift_ids & {r[3] for r in new.section("SEVT", F.SOUND_EVENT) if r[0] == 3} - \
            {r[3] for r in old.section("SEVT", F.SOUND_EVENT) if r[0] == 3}

"""Pack CLI: breakables.dbk + collision overlay + debris pack per map, bound to the final scene and collision."""
import hashlib
import json
import os
import sys
import zlib
from pathlib import Path

import pytest

import numpy as np

from conftest import ROOT
from dsconv.bvh import build_bvh
from dsconv.gameplay import parish_gate as PG
from dsconv import breakable_pack as P, breakables as B, formats as F, validate as V

TEX3DS = Path(os.environ.get("TEX3DS", os.path.join(os.environ.get("DEVKITPRO", "/opt/devkitpro"), "tools/bin/tex3ds")))
MAPS_DIR = os.environ.get("DS_BREAKABLE_MAPS")
EXPECTED = {  # props, runs (Tasks 2, 4, 5)
    "m10_02_00_00": (25, 102),
    "m18_01_00_00": (81, 372),
    "m10_01_00_00": (406, 1357),
}


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


# --- no game files needed ---------------------------------------------------------------------------------

def entry(model, flags=7):
    return B.BreakableEntry("o0001", 100 + model, model, 1, 0, flags, 0, [1.0, 2.0, 3.0], [0.0, 0.0, 0.0, 1.0],
                            [0.0, 0.5, 0.0], [0.5, 0.5, 0.5])


def test_build_records_maps_parts_and_debris():
    entries = [entry(1150), entry(1160), entry(1150, flags=3)]
    recs = P.build_records(entries, [7, -1, 9], {1150: 0})
    assert [r.coll_part for r in recs] == [7, P.NO_COLLISION_PART, 9]
    assert [r.debris_model for r in recs] == [0, F.NO_DEBRIS_MODEL, 0]
    assert [r.flags for r in recs] == [7, 7, 3] and recs[0].entity_id == 1250


def test_out_dir_must_differ_from_source(tmp_path):
    with pytest.raises(P.PackError):
        P.pack_map(tmp_path, tmp_path, tmp_path, "m10_01_00_00", None, tmp_path)
    with pytest.raises(P.PackError):
        P.pack_map(tmp_path, tmp_path, tmp_path / "out", "m99_00_00_00", None, tmp_path)


def test_validate_map_dir_checks_breakables_only_when_present(fixture_dir, tmp_path):
    """validate_map_dir picks breakables.dbk up when it exists and binds it to the folder's scene/collision."""
    for name in ("scene.dsm", "collision.dsc"):
        (tmp_path / name).write_bytes((fixture_dir / name).read_bytes())
    textures = fixture_dir / "textures"
    if textures.is_dir():
        (tmp_path / "textures").symlink_to(textures)
    base = V.validate_map_dir(tmp_path)
    assert "breakables" not in base and not any("breakables" in c for c in base["checks"])
    scene, coll = (tmp_path / "scene.dsm").read_bytes(), (tmp_path / "collision.dsc").read_bytes()
    good = F.pack_breakables(1001, V._meta_crc(scene), V._meta_crc(coll), [], [], [], [])
    (tmp_path / "breakables.dbk").write_bytes(good)
    ok = V.validate_map_dir(tmp_path)
    assert ok["errors"] == base["errors"]
    assert any(c.startswith("breakables.dbk:") for c in ok["checks"]) and ok["breakables"]["records"] == 0
    bad = F.pack_breakables(1001, V._meta_crc(scene) ^ 1, V._meta_crc(coll), [], [], [], [])
    (tmp_path / "breakables.dbk").write_bytes(bad)
    assert any("breakables.dbk" in e and "scene_meta_crc32" in e for e in V.validate_map_dir(tmp_path)["errors"])


GOLDEN_HEX = (
    "44424b310100e903020000000300000001000000020000004433221188776655cffa315b909ce091e80300007e040000"
    "07000000c0c2da061400010700000000020000000000803f00000040000040400000000000000000000000000000803f"
    "000000000000003f000000000000003f0000003f0000003fffffffff8804ffffffffffff00000000ffff000302000000"
    "01000000000080400000a0400000c0400000000000000000000000000000803f000000000000803e000000000000803f"
    "0000803f0000803f02000000050000000000000006000000050000000100000003000000090000000500000002000000"
    "00000000030001007e0402000000000000000000001000000100000003000000000000000000803f000000000000803e"
    "0000c03f04000100000000000000000000000000cdcccc3d0000003f"
)


def test_golden_bytes():
    """pack_breakables output pinned byte for byte; tests/engine/test_breakable_file.cpp parses the same bytes."""
    recs = [F.BreakableRecord(1000, 1150, 0, 7, 115000000, 20, 1, 7, (1.0, 2.0, 3.0), (0.0, 0.0, 0.0, 1.0),
                              (0.0, 0.5, 0.0), (0.5, 0.5, 0.5)),
            F.BreakableRecord(-1, 1160, F.NO_DEBRIS_MODEL, P.NO_COLLISION_PART, 0, -1, 0, 3, (4.0, 5.0, 6.0),
                              (0.0, 0.0, 0.0, 1.0), (0.0, 0.25, 0.0), (1.0, 1.0, 1.0))]
    runs = [(2, 5, 0, 6, 0), (5, 1, 3, 9, 0), (5, 2, 0, 3, 1)]
    data = F.pack_breakables(1001, 0x11223344, 0x55667788, recs, runs, [(1150, 2, 0, 0, 4096, 1)],
                             [(3, 0, 0, (0.0, 1.0, 0.0), 0.25, 1.5), (4, 1, 0, (0.0, 0.0, 0.0), 0.1, 0.5)])
    assert data.hex() == GOLDEN_HEX
    assert V.validate_breakables_bytes(data)["errors"] == []


# --- BVH coverage guard (the Parish gate sweep) --------------------------------------------------------------

def covers_vertical_travel(collision_bytes, bvh_bytes, part, low, high) -> bool:
    """Python twin of CollisionWorld::coversVerticalTravel (src/engine/collision/collision_world.cpp)."""
    coll = F.read_collision(collision_bytes)
    bvh = F.read_container(bvh_bytes, F.BVH_MAGIC, F.BVH_VERSION)
    header, = bvh.section("BVHH", F.BVH_HEADER)
    off, size, _n = coll.sections["CVTX"]
    verts = np.frombuffer(collision_bytes, dtype="<f4", count=_n * 3, offset=off).reshape(-1, 3)
    tris = coll.section("CTRI", F.COLL_TRIANGLE)
    order = [v for (v,) in bvh.section("BVHT", __import__("struct").Struct("<I"))]
    found = False
    for node in bvh.section("BVHN", F.BVH_NODE):
        if not node[6] & F.BVH_LEAF_BIT:
            continue
        first, count = node[6] & 0xFFFFFF, (node[6] >> 24) & 0x7F
        floor, ceil = header[1] + node[1] * header[4], header[1] + node[4] * header[4]
        for j in range(first, first + count):
            tri = tris[order[j]]
            if tri[3] != part:
                continue
            found = True
            for v in tri[:3]:
                y = float(verts[v][1])
                if y + low < floor or y + high > ceil:
                    return False
    return found


def widen(bvh_bytes, steps):
    """The BVH with every leaf box (and so every ancestor) taller by `steps` cells downward."""
    bvh = F.read_container(bvh_bytes, F.BVH_MAGIC, F.BVH_VERSION)
    out = bytearray(bvh_bytes)
    nodes = [list(n) for n in bvh.section("BVHN", F.BVH_NODE)]
    for i, row in enumerate(nodes):
        row[1] = max(0, row[1] - steps)
        F.BVH_NODE.pack_into(out, bvh.sections["BVHN"][0] + i * F.BVH_NODE.size, *row)
    return PG.seal(out, bvh)


def test_coverage_guard_synthetic(fixture_dir):
    coll = (fixture_dir / "collision.dsc").read_bytes()
    plain = build_bvh(coll)[0]
    P.check_bvh_coverage(coll, plain, coll, plain)                      # identical: fine
    P.check_bvh_coverage(coll, plain, coll, widen(plain, 4))            # a wider output is fine
    with pytest.raises(P.PackError, match="collision part .+ BVH post-pass was lost"):
        P.check_bvh_coverage(coll, widen(plain, 4), coll, plain)        # the sweep dropped by a rebuild
    name = F.read_collision(coll).section("CPRT", F.COLL_PART)[0][0].rstrip(b"\0").decode()
    with pytest.raises(P.PackError) as e:
        P.check_bvh_coverage(coll, widen(plain, 4), coll, plain)
    assert name in str(e.value) or "collision part" in str(e.value)


def test_coverage_guard_rejects_reordered_triangles(fixture_dir):
    coll = (fixture_dir / "collision.dsc").read_bytes()
    plain = build_bvh(coll)[0]
    other = bytearray(coll)
    c = F.read_collision(coll)
    off, size, n = c.sections["CTRI"]
    if n >= 2:   # swap the owners of the first two triangles that differ: the indices no longer match
        a, b = F.COLL_TRIANGLE.unpack_from(other, off), F.COLL_TRIANGLE.unpack_from(other, off + size * (n - 1))
        if a[3] != b[3]:
            F.COLL_TRIANGLE.pack_into(other, off, *a[:3], b[3], *a[4:])
            with pytest.raises(P.PackError, match="keep the input parts"):
                P.check_bvh_coverage(coll, plain, bytes(other), plain)


# --- production maps ---------------------------------------------------------------------------------------

@pytest.fixture(scope="module")
def packed(game_dir, tmp_path_factory):
    if not MAPS_DIR or not Path(MAPS_DIR).is_dir():
        pytest.skip("DS_BREAKABLE_MAPS (production maps folder) not set")
    if not TEX3DS.exists():
        pytest.skip("tex3ds not available (set TEX3DS)")
    cache = Path(os.environ.get("DS_BREAKABLE_CACHE") or tmp_path_factory.mktemp("cache"))
    out = {}
    for name in ("m10_02_00_00", "m18_01_00_00"):   # the Burg is covered by the recipe run (400 props, minutes)
        src, dst = Path(MAPS_DIR) / name, tmp_path_factory.mktemp(name)
        before = (sha(src / "scene.dsm"), sha(src / "collision.dsc"))
        report = dst / "report.json"
        args = ["--game-dir", str(game_dir), "--map-dir", str(src), "--out-map-dir", str(dst / "out"),
                "--tex3ds", str(TEX3DS), "--cache", str(cache), "--report", str(report)]
        assert P.main(args) == 0
        out[name] = (src, dst / "out", before, report)
    return out


@pytest.mark.parametrize("name", ["m10_02_00_00", "m18_01_00_00"])
def test_pack_cli(packed, name):
    src, out, before, report_path = packed[name]
    assert (sha(src / "scene.dsm"), sha(src / "collision.dsc")) == before   # source untouched
    assert not (out / "scene.dsm").exists()
    for rel in ("breakables.dbk", "collision.dsc", "collision.bvh", "breakables/debris.dpk"):
        assert (out / rel).stat().st_size > 0, rel
    assert sha(out / "collision.dsc") != before[1]                          # parts were appended
    bvh_header = F.read_container((out / "collision.bvh").read_bytes(), F.BVH_MAGIC,
                                  F.BVH_VERSION).section("BVHH", F.BVH_HEADER)[0]
    assert bvh_header[9] == P.BVH_LEAF_SIZE.get(name, 4) == 4               # 6 only for the Burg (its heap)
    scene, coll = (src / "scene.dsm").read_bytes(), (out / "collision.dsc").read_bytes()
    dbk = (out / "breakables.dbk").read_bytes()
    verdict = V.validate_breakables_bytes(dbk, scene, coll)
    assert verdict["errors"] == []
    hdr = [F.FILE_HEADER.unpack_from(b, 0)[7] for b in (scene, coll)]
    assert (verdict["stats"]["map"], verdict["stats"]["records"], verdict["stats"]["runs"]) == \
           (B.MAP_IDS[name], EXPECTED[name][0], EXPECTED[name][1])
    import json
    report = json.loads(report_path.read_text())
    assert (report["scene_meta_crc32"], report["collision_meta_crc32"]) == tuple(hdr)
    assert report["props_without_lod0_runs"] == []
    assert report["collision_parts_added"] == EXPECTED[name][0]
    assert report["scene_sha256"] == before[0]
    # the debris pack is exactly the models' blocks
    models = V.validate_breakables_bytes(dbk)["stats"]["models"]
    assert models == report["debris_models"] and report["files"]["debris_dpk"] == (out / "breakables/debris.dpk").stat().st_size
    # a folder with the final scene linked in validates as a whole
    full = out.parent / "full"
    full.mkdir()
    for f in ("scene.dsm",):
        (full / f).symlink_to(src / f)
    if (src / "textures").is_dir():
        (full / "textures").symlink_to(src / "textures")
    for f in ("collision.dsc", "collision.bvh", "breakables.dbk"):
        (full / f).symlink_to(out / f)
    whole = V.validate_map_dir(full)
    assert not [e for e in whole["errors"] if "breakables" in e]
    assert any(c.startswith("breakables.dbk:") for c in whole["checks"])
    # binding: the dbk is refused against the unpatched collision (CRC differs)
    old = V.validate_breakables_bytes(dbk, scene, (src / "collision.dsc").read_bytes())
    assert any("collision_crc32" in e for e in old["errors"])


GATE_STROKE = (-5.023195, 0.127562)   # parish_gate.h kLowestOffset / kHighestOffset


@pytest.fixture(scope="module")
def burg_collision(game_dir, tmp_path_factory):
    """Burg collision with the breakable parts appended and the stroke-less rebuilt BVH (no game render needed)."""
    if not MAPS_DIR or not Path(MAPS_DIR).is_dir():
        pytest.skip("DS_BREAKABLE_MAPS (production maps folder) not set")
    from soulstruct.darksouls1r.maps import MSB
    from dsconv import breakable_collision as BC
    from dsconv.gameparam import scan_gameparam
    src = Path(MAPS_DIR) / "m10_01_00_00"
    msb = MSB.from_path(game_dir / "map/MapStudio/m10_01_00_00.msb")
    entries = B.breakable_table(msb, scan_gameparam(game_dir)[0]["ObjectParam"].rows, B.MAP_IDS["m10_01_00_00"],
                                obj_dir=game_dir / "obj")
    old = (src / "collision.dsc").read_bytes()
    new, bvh, _ = BC.append_breakable_parts(old, entries, game_dir / "obj", msb, {})
    return src, old, new, bvh


def test_burg_gate_sweep_kept(burg_collision):
    src, old, new, rebuilt = burg_collision
    gate = F.read_collision(new).section("CPRT", F.COLL_PART)
    part = [p[0].rstrip(b"\0") for p in gate].index(b"o1201_1000")
    assert not covers_vertical_travel(new, rebuilt, part, *GATE_STROKE)       # a plain rebuild loses it (the defect)
    with pytest.raises(P.PackError, match="o1201_1000"):
        P.check_bvh_coverage(old, (src / "collision.bvh").read_bytes(), new, rebuilt)
    swept, ranges = P.sweep_moving_parts(new, rebuilt, src)
    assert ranges.keys() == {"o1201_1000"} and ranges["o1201_1000"] == pytest.approx(GATE_STROKE, abs=1e-3)
    assert covers_vertical_travel(new, swept, part, *GATE_STROKE)
    P.check_bvh_coverage(old, (src / "collision.bvh").read_bytes(), new, swept)
    # the gate's leaves reach as far beyond a plain build as the bundle's (absolute ranges differ with the split)
    mine, mine_plain = P.part_leaf_extent(new, swept)[part], P._plain_extent(new, swept)[part]
    theirs = P.part_leaf_extent(old, (src / "collision.bvh").read_bytes())[part]
    theirs_plain = P._plain_extent(old, (src / "collision.bvh").read_bytes())[part]
    assert mine_plain[0] - mine[0] >= theirs_plain[0] - theirs[0] - 0.01
    assert mine[1] - mine_plain[1] >= theirs[1] - theirs_plain[1] - 0.01
    # another leaf size: the guard rebuilds with the file's own leaf size
    wide = build_bvh(new, 6)[0]
    with pytest.raises(P.PackError, match="o1201_1000"):
        P.check_bvh_coverage(old, (src / "collision.bvh").read_bytes(), new, wide)
    P.check_bvh_coverage(old, (src / "collision.bvh").read_bytes(), new, P.sweep_moving_parts(new, wide, src)[0])


def test_sweep_moving_parts_skips_maps_without_them(fixture_dir, tmp_path):
    coll = (fixture_dir / "collision.dsc").read_bytes()
    plain = build_bvh(coll)[0]
    assert P.sweep_moving_parts(coll, plain, tmp_path) == (plain, {})
    # a model folder without its collision parts (the posed lift copy in the Burg) sweeps nothing either
    for model in ("o1201", "o1460"):
        (tmp_path / "objs" / model).mkdir(parents=True)
        (tmp_path / "objs" / model / f"{model}.dsa").write_bytes(b"not read")
    assert P.sweep_moving_parts(coll, plain, tmp_path) == (plain, {})


# --- break sounds in the map banks ---------------------------------------------------------------------------

@pytest.fixture(scope="module")
def banks(game_dir, tmp_path_factory):
    if not MAPS_DIR or not Path(MAPS_DIR).is_dir():
        pytest.skip("DS_BREAKABLE_MAPS (production maps folder) not set")
    sys.path.insert(0, str(ROOT / "tools"))
    from build_system.ports import audio
    record = json.loads((ROOT / "tools/build_system/ports/sound_banks.json").read_text())
    out = tmp_path_factory.mktemp("sound") / "out"
    audio.additions(game_dir, record, Path(MAPS_DIR).parent, out)
    return out


@pytest.mark.parametrize("name", list(EXPECTED))
def test_bank_holds_every_break_event(banks, game_dir, name):
    from soulstruct.darksouls1r.maps import MSB
    from dsconv.gameparam import scan_gameparam
    map_id = B.MAP_IDS[name]
    msb = MSB.from_path(game_dir / f"map/MapStudio/{name}.msb")
    entries = B.breakable_table(msb, scan_gameparam(game_dir)[0]["ObjectParam"].rows, map_id,
                                obj_dir=game_dir / "obj", area_events=B.area_fev_events(game_dir, map_id))
    wanted = {e.sound_event for e in entries}
    assert 0 not in wanted
    bank = F.read_container((banks / "maps" / name / "sounds.dsb").read_bytes(), F.SOUND_MAGIC, F.SOUND_VERSION)
    have = {r[3] for r in bank.section("SEVT", F.SOUND_EVENT) if r[0] == 3}
    assert wanted <= have
    old = F.read_container((Path(MAPS_DIR) / name / "sounds.dsb").read_bytes(), F.SOUND_MAGIC, F.SOUND_VERSION)
    assert not wanted & {r[3] for r in old.section("SEVT", F.SOUND_EVENT) if r[0] == 3}
    grown = (banks / "maps" / name / "sounds.dsb").stat().st_size - (Path(MAPS_DIR) / name / "sounds.dsb").stat().st_size
    assert 0 < grown < 256 * 1024

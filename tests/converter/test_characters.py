"""Characters, TAE and GameParam against the real game files (skipped when absent)."""
import numpy as np
import pytest

from conftest import CONVERTED, GAME_DIR
from dsconv import character as CH
from dsconv import formats as F


def test_quaternion_roundtrip_and_mirror():
    rng = np.random.default_rng(1)
    for _ in range(50):
        q = rng.normal(size=4)
        q /= np.linalg.norm(q)
        r = CH.quat_to_matrix(q)
        q2 = CH.quat_from_matrix(r)
        assert np.allclose(CH.quat_to_matrix(q2), r, atol=1e-9)
        s = np.diag([1.0, 1.0, -1.0])
        assert np.allclose(CH.quat_to_matrix(CH.mirror_q(q)), s @ r @ s, atol=1e-9)


def test_tae_rejects_other_versions():
    data = bytearray(b"TAE \0\0\0\0" + (0x1000C).to_bytes(4, "little") + (32).to_bytes(4, "little") + bytes(16))
    with pytest.raises(CH.TaeError):
        CH.parse_tae_ds1(bytes(data))


def test_tae_ds1_real(game_dir):
    from soulstruct.containers import Binder
    a = Binder.from_path(game_dir / "chr" / "c2500.anibnd.dcx")
    tae = CH.parse_tae_ds1(bytes(next(e for e in a.entries if e.name.lower().endswith(".tae")).data))
    assert len(tae) == 235
    assert [e.type for e in tae[0]] == [109, 16]
    assert all(ev.end >= ev.start >= 0 for evs in tae.values() for ev in evs)


def test_gameparam_all_tables(game_dir):
    from dsconv.gameparam import scan_gameparam
    tables, rep = scan_gameparam(game_dir)
    assert len(rep["tables"]) == 41
    assert all("error" not in t and t["stride_matches_paramdef"] for t in rep["tables"].values())
    sword = tables["EquipParamWeapon"].rows[200000]  # Shortsword
    assert (sword["attackBasePhysics"], sword["weight"], sword["properStrength"], sword["durability"]) == (78, 2.0, 8, 200)


def test_converted_character_validates():
    path = CONVERTED / "chars" / "c2500" / "c2500.dsa"
    if not path.exists():
        pytest.skip("no converted character")
    from dsconv.validate import validate_character_bytes
    r = validate_character_bytes(path.read_bytes(), path.parent)
    assert r["errors"] == []
    assert r["stats"]["batches"] >= 1 and r["stats"]["animations"] >= 1


def test_mesh_blade():
    """A weapon mesh one bone carries gives a segment along its main axis; shared or short meshes none."""
    rng = np.random.default_rng(2)
    pts = np.column_stack([rng.uniform(-0.03, 0.03, 200), rng.uniform(-0.01, 0.01, 200), rng.uniform(-0.7, 0.1, 200)])
    pts += [-0.76, 1.43, 0.0]
    bones = np.tile([5, 0, 0, 0], (200, 1))
    weights = np.tile([1.0, 0, 0, 0], (200, 1))
    bone, a, b = CH.mesh_blade(pts, bones, weights)
    assert bone == 5
    assert np.linalg.norm(b - a) == pytest.approx(0.8, abs=0.02)
    assert abs(a[0] - b[0]) < 0.02 and abs(a[1] - b[1]) < 0.02  # along z
    mixed = bones.copy()
    mixed[:60, 0] = 7  # 70 % on bone 5
    assert CH.mesh_blade(pts, mixed, weights) is None
    assert CH.mesh_blade(pts * [1, 1, 0.3], bones, weights) is None  # 0.24 m long


def test_npc_weapon_hit_volumes():
    """The gameplay set's Hollow: one hit volume per weapon mesh (#00# sword, #01# the longer one), on
    the sword bone, active with its display-mask bit; the bow (#02#, several bones) has none."""
    path = CONVERTED.parents[5] / "gameplay" / "low" / "sdmc" / "3ds" / "DarkSouls3DS" / "maps" / "m18_01_00_00" / \
        "chars" / "c2500" / "c2500.dsa"
    if not path.exists():
        pytest.skip("no gameplay set")
    c = F.read_container(path.read_bytes(), F.CHAR_MAGIC, F.CHAR_VERSION)
    if "HITV" not in c.sections:
        pytest.skip("gameplay set converted before NPC hit volumes")
    off, _size, count = c.sections["HITV"]
    vols = [F.CHAR_HIT_VOLUME.unpack_from(c.data, off + i * F.CHAR_HIT_VOLUME.size) for i in range(count)]
    off_b, _s, n_bones = c.sections["BONE"]
    names = [F.CHAR_BONE.unpack_from(c.data, off_b + i * F.CHAR_BONE.size)[-1].split(b"\0")[0].decode()
             for i in range(n_bones)]
    by_flags = {v[1]: v for v in vols}
    assert sorted(by_flags) == [1, 2]
    for flags, v in by_flags.items():
        assert names[v[0]] == "sword"
        length = float(np.linalg.norm(np.array(v[5:8]) - np.array(v[2:5])))
        assert 0.6 < length < 1.1, (flags, length)


@pytest.mark.parametrize("model, groups", [
    ("c2711", {0, 1}),        # the golem's two captives, each shown by its event (2004[26])
    ("c2900", {0, 1, 2, 3}),  # a skeleton holds what its NpcParam says, not all four weapons
])
def test_a_group_keeps_its_number_whatever_follows_it(game_dir, tmp_path, model, groups):
    """'#01#' and '#01# <description>' are the same optional part of an enemy: drawn with bit 1 of its display mask."""
    from types import SimpleNamespace

    from dsconv.profiles import get_profile
    textures = SimpleNamespace(convert_all=lambda jobs, _out: [
        SimpleNamespace(name=j.name, file=f"{j.name[:20]}.t3x", width=64, height=64, gpu_format=12, mip_levels=0,
                        has_alpha=False, kind=0, gpu_bytes=2048, edge_fill=None) for j in jobs])
    result = CH.convert_character(game_dir / "chr", model, [(model, (0, 0, 0), 0.0, (~0 & 0xFFFFFFFF,) * 4, 1, 1 << 31)], tmp_path,
                                  textures, get_profile("low"), ())
    assert not result.stats["skipped_meshes"]
    c = F.read_container((tmp_path / f"{model}.dsa").read_bytes(), F.CHAR_MAGIC, F.CHAR_VERSION)
    assert {m[7] - 1 for m in c.section("MATL", F.MATERIAL)} == groups | {-1}   # -1: always drawn


def test_root_motion_of_the_backstep(game_dir, tmp_path):
    """The extracted motion goes to the optional RMIX/RMOT sections, mirrored into runtime model space:
    the Hollow's backstep (701) moves 2.44 m backwards (-z, the bind pose faces +z) over its 1.67 s."""
    from soulstruct.containers import Binder
    from soulstruct.havok.fromsoft.darksouls1r import AnimationHKX
    a = Binder.from_path(game_dir / "chr" / "c2500.anibnd.dcx")
    entry = next(e for e in a.entries if CH._anim_id(e.name) == 701 and e.name.lower().endswith(".hkx"))
    m = CH._root_motion(entry.to_binary_file(AnimationHKX).animation_container)
    assert m is not None and m.shape[1] == 4 and np.all(m[0] == 0)
    assert m[-1, 2] == pytest.approx(-2.44, abs=0.02) and abs(m[-1, 0]) < 1e-3 and abs(m[-1, 3]) < 1e-6
    assert np.all(np.diff(-m[:, 2]) >= -1e-3)  # no step forward (the recording settles by < 0.5 mm per sample)


def test_root_motion_sections_validate():
    # The maintained gameplay bundle includes RMIX/RMOT; objcoll was an early standalone export.
    suffix = "low/sdmc/3ds/DarkSouls3DS/maps/m18_01_00_00/chars/c2500/c2500.dsa"
    path = CONVERTED.parents[5] / "gameplay" / suffix
    if not path.exists():
        path = CONVERTED.parents[5] / "objcoll" / suffix
    if not path.exists():
        pytest.skip("no character converted with root motion")
    import struct
    import zlib
    from dsconv.validate import validate_character_bytes
    data = path.read_bytes()
    assert validate_character_bytes(data, path.parent)["errors"] == []
    c = F.read_container(data, F.CHAR_MAGIC, F.CHAR_VERSION)
    assert len(c.section("RMIX", F.CHAR_ROOT_MOTION)) == len(c.section("ANIM", F.CHAR_ANIM))
    off = c.sections["RMIX"][0]
    bad = bytearray(data)
    struct.pack_into("<II", bad, off, 0, 1)  # a single sample
    hdr = list(F.FILE_HEADER.unpack_from(bad, 0))
    hdr[7] = zlib.crc32(bytes(bad[F.FILE_HEADER.size:hdr[6]])) & 0xFFFFFFFF
    F.FILE_HEADER.pack_into(bad, 0, *hdr)
    assert any("root motion" in e for e in validate_character_bytes(bytes(bad), path.parent)["errors"])

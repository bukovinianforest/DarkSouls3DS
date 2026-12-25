"""The lighter surfaces of skinned characters (dsconv.character_levels) and their sections in a .dsa file."""
from types import SimpleNamespace

import numpy as np
import pytest

from dsconv import character as CH, character_levels as L, formats as F
from dsconv.profiles import PROFILES
from dsconv.textures import Tex3dsConverter
from dsconv.validate import validate_character_bytes


def flver_mesh(**by_flags):
    return SimpleNamespace(can_use_0xffff_separators=False, face_sets=[
        SimpleNamespace(flags=int(flags[1:], 16), triangulate=lambda _, tris=tris: np.array(tris)) for flags, tris in by_flags.items()])


def ball(count=60, radius=0.5):
    """A closed surface with far more triangles than a screen of 240 lines shows."""
    a, b = np.meshgrid(np.linspace(0, 2 * np.pi, count, endpoint=False), np.linspace(0.05, np.pi - 0.05, count))
    pos = radius * np.stack([np.sin(b) * np.cos(a), np.cos(b), np.sin(b) * np.sin(a)], -1).reshape(-1, 3)
    at = np.arange(count * count).reshape(count, count)
    one, two, three, four = at[:-1], np.roll(at, -1, 1)[:-1], at[1:], np.roll(at, -1, 1)[1:]
    return pos, np.concatenate([np.stack(c, -1).reshape(-1, 3) for c in ((one, two, three), (two, four, three))])


def limb(count=40, joints=8):
    """The ball drawn out along y with `joints` bones, every vertex between two of them."""
    pos, tris = ball(count)
    pos[:, 1] *= 6
    along = (pos[:, 1] - pos[:, 1].min()) / np.ptp(pos[:, 1]) * (joints - 1)
    low = np.minimum(along.astype(int), joints - 2)
    bones, w = np.zeros((len(pos), 4), int), np.zeros((len(pos), 4))
    bones[:, 0], bones[:, 1], w[:, 1] = low, low + 1, along - low
    w[:, 0] = 1 - w[:, 1]
    return dict(part="", mat=0, pos=pos, nrm=pos, uv=np.zeros((len(pos), 2)), bones=bones, w=w, levels=[tris] * 3)


def test_levels_of_a_mesh():
    full, light, lightest, blurred = [[0, 1, 2]] * 4, [[0, 1, 2]] * 2, [[0, 1, 2]], [[2, 1, 0]] * 9
    assert [len(t) for t in L.surfaces(flver_mesh(f0=full, f1=light, f2=lightest, f80=blurred))] == [4, 2, 1]
    one, two, three = L.surfaces(flver_mesh(f0=full, f1=light))
    assert len(three) == 2 and three is two  # a level the mesh lacks is its next finer one
    assert [len(t) for t in L.surfaces(flver_mesh(f2=lightest))] == [0, 0, 1]  # a piece only the lightest level has


def test_stray_is_the_distance_between_two_surfaces():
    plate = np.array([[[0, 0, 0], [1, 0, 0], [0, 1, 0]], [[1, 0, 0], [1, 1, 0], [0, 1, 0]]], float)
    assert L.stray(plate, plate) == pytest.approx(0, abs=1e-9)
    assert L.stray(plate, plate + [0, 0, .01]) == pytest.approx(.01)
    # A limb that only one of them has counts, whichever comes first.
    both = np.concatenate([plate, plate * .4 + [0, 0, 3]])
    assert L.stray(both, plate) == L.stray(plate, both) == pytest.approx(3, abs=.01)
    assert L.stray(plate, plate[:0]) == np.inf and L.stray(plate[:0], plate[:0]) == 0


def test_what_is_shown_nearby_and_farther_off():
    for detail, near_share, far_share in (("full", (1, 1), (0, 0)), ("own", (1, 1), (.02, .5)), ("far", (.02, .5), (.001, .3))):
        mesh = limb(60)
        full = L.choose([mesh], detail)
        count = len(mesh["levels"][0])
        assert len(full) == count
        assert near_share[0] <= len(mesh["tris"]) / count <= near_share[1], detail
        assert far_share[0] <= len(mesh["far"]) / count <= far_share[1], detail
        assert L.stray(full, L.corners([mesh], lambda m: m["tris"])) <= L.NEAR_STRAY[0]


def test_a_level_that_loses_too_much_is_no_start():
    mesh = limb(60)
    kept = mesh["pos"][mesh["levels"][0]][:, :, 1].max(1) < 2  # the game's level 1 has lost one end
    mesh["levels"][1] = mesh["levels"][0][kept]
    L.choose([mesh], "far")
    assert mesh["pos"][np.unique(mesh["tris"])][:, 1].max() > 2.9


def test_a_face_keeps_its_features():
    left, strays = {}, {}
    for part in ("FG_A_0000", "HD_A_9550"):
        mesh = limb(60) | dict(part=part)
        full = L.choose([mesh], "far")
        left[part], strays[part] = len(mesh["tris"]), L.stray(full, L.corners([mesh], lambda m: m["tris"]))
    assert left["FG_A_0000"] > 1.3 * left["HD_A_9550"] and strays["FG_A_0000"] < .6 * strays["HD_A_9550"]


def test_the_game_s_lightest_surface_gives_way_when_it_loses_limbs():
    mesh = limb(60)
    count = len(mesh["levels"][0])
    kept = mesh["pos"][mesh["levels"][0]][:, :, 1].max(1) < 2
    mesh["levels"][2] = mesh["levels"][0][kept][::40]
    L.choose([mesh], "far")
    assert 0 < len(mesh["far"]) < count and mesh["pos"][np.unique(mesh["far"])][:, 1].max() > 2.8


@pytest.mark.parametrize("limit", [3, 4, 28])
def test_draws_hold_every_triangle_and_the_bones_of_both_levels(limit):
    mesh = limb(24)
    mesh["tris"], mesh["far"] = mesh["levels"][0], mesh["levels"][0][::7][:, [1, 2, 0]]
    draws = L.draws(mesh, limit)
    for level in ("tris", "far"):
        assert sorted(tuple(t) for d in draws for t in d[level]) == sorted(map(tuple, mesh[level]))
    for d in draws:
        assert len(d["pal"]) == len(set(d["pal"])) <= limit
        used = np.unique(np.concatenate([d["tris"].reshape(-1), d["far"].reshape(-1)]))
        assert set(mesh["bones"][used][mesh["w"][used] > 0]) == set(d["pal"])
    if limit == 28:
        assert len(draws) == 1
    with pytest.raises(ValueError, match="more than 1 bones"):
        L.draws(mesh, 1)


def test_both_levels_index_the_same_vertices():
    tris, far = np.array([[5, 6, 7], [7, 6, 9]]), np.array([[5, 9, 2], [2, 9, 11]])
    order, near, light = L.indices(tris, far, 20)
    assert sorted(order) == [2, 5, 6, 7, 9, 11] and set(order[-2:]) == {2, 11}  # those of the far level alone are last
    turned = lambda rows: sorted(tuple(np.roll(t, -int(np.argmin(t)))) for t in rows)  # same triangles, same facing
    assert turned(order[near]) == turned(tris) and turned(order[light]) == turned(far)
    order, near, light = L.indices(tris[:0], far, 20)
    assert near.size == 0 and turned(order[light]) == turned(far)
    assert L.indices(tris, far[:0], 20)[2].size == 0


def test_meshes_of_one_material_become_one():
    a, b, c = limb(12), {**limb(12), "mat": 1}, limb(12)
    for m in (a, b, c):
        m["tris"], m["far"] = m["levels"][0], m["levels"][0][:5]
    joined = list(L.by_material([a, b, c]))
    assert [m["mat"] for m in joined] == [0, 1] and len(joined[0]["pos"]) == 2 * len(a["pos"])
    corners = lambda ms, key: sorted(map(tuple, np.concatenate([m["pos"][m[key]].reshape(-1, 9) for m in ms])))
    for key in ("tris", "far"):
        assert corners(joined, key) == corners([a, b, c], key)


def test_a_posed_surface_stays_within_its_bones_spheres():
    """The runtime's test for "outside the view": a skinned vertex lies between the places its bones carry it to."""
    mesh, rng = limb(24), np.random.default_rng(5)
    mesh["tris"], mesh["far"] = mesh["levels"][0], L.NONE
    spheres = np.array(L.bone_spheres([mesh], 10))
    assert (spheres[:8, 3] > 0).all() and (spheres[8:, 3] == -1).all()  # bones without vertices are left out
    used = np.unique(mesh["tris"])
    for _ in range(20):
        turn = np.linalg.qr(rng.normal(size=(10, 3, 3)))[0]
        move = rng.normal(size=(10, 3))
        images = np.einsum("bij,vj->vbi", turn, mesh["pos"][used]) + move
        posed = sum(mesh["w"][used, k, None] * images[np.arange(len(used)), mesh["bones"][used, k]] for k in range(4))
        centres = np.einsum("bij,bj->bi", turn, spheres[:, :3]) + move
        for plane in rng.normal(size=(20, 3)):
            plane /= np.linalg.norm(plane)
            assert (posed @ plane).max() <= (centres[:8] @ plane + spheres[:8, 3]).max()


@pytest.fixture(scope="module")
def converted(game_dir, tmp_path_factory):
    import convert
    tex3ds = convert.find_tex3ds()
    if tex3ds is None:
        pytest.skip("tex3ds not available")
    out = tmp_path_factory.mktemp("levels")
    textures = Tex3dsConverter(tex3ds, out / "cache", 2)
    files = {}
    for detail in ("full", "own", "far"):
        CH.convert_character(game_dir / "chr", "c2500", [], out / detail, textures, PROFILES["low"], (0,), detail=detail)
        files[detail] = (out / detail / "c2500.dsa").read_bytes(), out / detail
    return files


def test_files_with_and_without_levels(converted):
    read = {k: F.read_character(data) for k, (data, _) in converted.items()}
    assert all(validate_character_bytes(*converted[k])["errors"] == [] for k in converted)
    assert {k: ("LOD1" in c.sections, "BSP1" in c.sections) for k, c in read.items()} == \
        {"full": (False, False), "own": (True, True), "far": (True, True)}
    batches = {k: c.section("SBAT", F.SKIN_BATCH) for k, c in read.items()}
    count = {k: sum(b[5] for b in rows) // 3 for k, rows in batches.items()}
    levels = {k: read[k].section("LOD1", F.CHAR_LEVEL) for k in ("own", "far")}
    lighter = {k: sum(n for _, n, _ in rows) // 3 for k, rows in levels.items()}
    # The player's own pieces: all triangles near the camera, farther off what an enemy shows from nearby.
    assert count["own"] == count["full"] and lighter["own"] == count["far"] < .6 * count["full"]
    assert lighter["far"] < .6 * count["far"] and levels["own"][0][2] < levels["far"][0][2]
    # The same materials with the same textures and display bits, each still drawn by every level.
    assert read["full"].section("MATL")[0] == read["own"].section("MATL")[0] == read["far"].section("MATL")[0]
    for k in read:
        assert {b[0] for b in batches[k]} == set(range(read[k].section("MATL")[1]))
    for k, rows in levels.items():
        assert {b[0] for b, (_, n, _) in zip(batches[k], rows) if n} == {b[0] for b in batches[k]}


def test_damaged_level_sections_are_found(converted):
    import struct
    import zlib
    data, textures = converted["far"]
    c = F.read_character(data)
    lod, bsp, batches = c.sections["LOD1"][0], c.sections["BSP1"][0], len(c.section("SBAT", F.SKIN_BATCH))

    def errors(at, fmt, *values):
        bad = bytearray(data)
        struct.pack_into(fmt, bad, at, *values)
        head = list(F.FILE_HEADER.unpack_from(bad, 0))
        head[7] = zlib.crc32(bytes(bad[F.FILE_HEADER.size:head[6]])) & 0xFFFFFFFF
        F.FILE_HEADER.pack_into(bad, 0, *head)
        return validate_character_bytes(bytes(bad), textures)["errors"]
    assert any("level record 0: range" in e for e in errors(lod, "<I", 4))
    assert any("level record 0: range" in e for e in errors(lod + 4, "<I", 0x7FFFFFFF))
    assert any("level record 1: stray" in e for e in errors(lod + F.CHAR_LEVEL.size + 8, "<f", .5)) or batches == 1
    assert any("bone spheres" in e for e in errors(bsp + 12, "<f", float("nan")))


def test_a_new_surface_for_a_finished_file(converted, game_dir, tmp_path):
    from dsconv.player_surface import SURFACE, resurface
    old, new = converted["far"][0], converted["full"][0]
    # The finished file has a clip more than the new conversion: its events, keys and everything else stay.
    from dsconv.animation_patch import remove_animations
    bare = remove_animations(new, [0])
    result = resurface(old, bare)
    assert validate_character_bytes(result, converted["full"][1])["errors"] == []
    a, b, c = F.read_character(old), F.read_character(new), F.read_character(result)
    assert list(c.sections) == [tag for tag in a.sections if tag not in ("LOD1", "BSP1")]
    for tag in c.sections:
        assert c.section(tag) == (b if tag in SURFACE else a).section(tag), tag
    assert resurface(result, bare) == result  # again changes nothing
    # The levels come along and go away with the conversion they belong to.
    own = resurface(result, converted["own"][0])
    assert {"LOD1", "BSP1"} <= set(F.read_character(own).sections)
    assert validate_character_bytes(own, converted["full"][1])["errors"] == []
    assert not {"LOD1", "BSP1"} & set(F.read_character(resurface(own, new)).sections)
    # Another skeleton, texture or material is no new surface of the same model.
    import convert
    textures = Tex3dsConverter(convert.find_tex3ds(), tmp_path / "cache", 2)
    CH.convert_character(game_dir / "chr", "c3090", [], tmp_path, textures, PROFILES["low"], (0,))
    with pytest.raises(ValueError, match="more than the surface"):
        resurface(old, (tmp_path / "c3090.dsa").read_bytes())


def test_the_same_materials_in_another_order_are_refused(converted):
    from dsconv.player_surface import resurface
    data = converted["own"][0]
    c = F.read_character(data)
    w = F.ContainerWriter(F.CHAR_MAGIC, c.version)
    for tag in c.sections:
        payload, count = c.section(tag)
        if tag == "MATL" and count > 1:
            size = F.MATERIAL.size
            payload = payload[size:2 * size] + payload[:size] + payload[2 * size:]
        w.add_section(tag, payload, count)
    if c.section("MATL")[1] > 1:
        with pytest.raises(ValueError, match="MATL"):
            resurface(converted["full"][0], w.build())


def cut_model(batches, levels, version):
    """The two-bone fixture as `batches` batches; with `levels` it has a lighter surface and its bones' spheres."""
    from dsa_fixture import fixture_dsa
    c = F.read_character(fixture_dsa())
    row = c.section("SBAT", F.SKIN_BATCH)[0]
    count = row[5] // (6 * batches) * 6
    rows = [(*row[:4], row[4] + 2 * count * i, count, *row[6:]) for i in range(batches)]
    w = F.ContainerWriter(F.CHAR_MAGIC, version)
    for tag in c.sections:
        w.add_section(tag, *((b"".join(F.SKIN_BATCH.pack(*r) for r in rows), batches) if tag == "SBAT" else c.section(tag)))
    if levels:
        w.add_section("LOD1", b"".join(F.CHAR_LEVEL.pack(r[4], 6, .01) for r in rows), batches)
        w.add_section("BSP1", F.CHAR_BONE_SPHERE.pack(0, 0, 0, batches) * 2, 2)
    w.add_section("HITV", b"", 0)
    data = w.build()
    assert validate_character_bytes(data)["errors"] == []
    return data


@pytest.mark.parametrize("module, function, versions", [("player_equipment_resources", "replace_geometry", (2, 2)),
                                                        ("warrior_assembly", "replace_geometry", (1, 2)),
                                                        ("character_creation", "appearance_geometry", (1, 1))])
def test_new_geometry_brings_its_own_levels(module, function, versions):
    """The steps that put new triangles under the clips of a finished file, with another number of batches each time."""
    from importlib import import_module
    swap = getattr(import_module(f"dsconv.gameplay.{module}"), function)
    for old, new in (((3, True), (5, True)), ((3, True), (4, False)), ((4, False), (3, True))):
        base, fresh = (cut_model(*model, version) for model, version in zip((old, new), versions))
        result = swap(base, fresh)
        assert validate_character_bytes(result)["errors"] == []
        a, b, c = map(F.read_character, (base, fresh, result))
        got, wanted = ({tag: m.section(tag) for tag in ("SBAT", "LOD1", "BSP1") if tag in m.sections} for m in (c, b))
        assert got == wanted and c.section("TEST") == a.section("TEST")
        # The order of the sections is the finished file's; what it lacked follows, the same in every run.
        assert list(c.sections) == [tag for tag in a.sections if tag in c.sections] + [tag for tag in got if tag not in a.sections]

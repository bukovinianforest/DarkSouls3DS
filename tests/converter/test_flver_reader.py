from types import SimpleNamespace

import numpy as np
import pytest

from dsconv.flver_reader import read_flver
from dsconv.flver_import import load_model
from soulstruct.flver import core, FLVER


def test_windows_name_normalized_only_during_layout_lookup(monkeypatch):
    path = r"N:\FRPG\mtd\map\Area18\A19_Division[D]_Alp.mtd"
    material = SimpleNamespace(mat_def_path=path)
    mesh = SimpleNamespace(material=material)
    calls = []

    def check(layouts, headers, meshes):
        calls.append(meshes[0].material.mat_def_path)

    def parse(source):
        core.check_ds1_layouts([], [], [mesh, mesh])
        assert material.mat_def_path == path
        return mesh

    monkeypatch.setattr(core, "check_ds1_layouts", check)
    monkeypatch.setattr(FLVER, "from_path", parse)
    assert read_flver("fixture") is mesh
    assert calls == ["A19_Division[D]_Alp.mtd"]
    assert core.check_ds1_layouts is check


def test_lookup_and_paths_restored_after_failure(monkeypatch):
    material = SimpleNamespace(mat_def_path=r"N:\mtd\known.mtd")
    mesh = SimpleNamespace(material=material)

    def check(*args):
        raise ValueError("invalid vertex size")

    def parse(source):
        core.check_ds1_layouts([], [], [mesh])

    monkeypatch.setattr(core, "check_ds1_layouts", check)
    monkeypatch.setattr(FLVER, "from_bytes", parse)
    with pytest.raises(ValueError, match="invalid vertex size"):
        read_flver(b"bad", from_bytes=True)
    assert material.mat_def_path == r"N:\mtd\known.mtd"
    assert core.check_ds1_layouts is check


def test_original_asylum_layouts_use_existing_repairs(game_dir):
    path = game_dir / "map/m18_01_00_00/m0001B1A18.flver.dcx"
    if not path.is_file():
        pytest.skip("original Asylum FLVER unavailable")
    flver = read_flver(path)
    for index, vertices in [(12, 4), (17, 1920), (18, 81)]:
        mesh = flver.meshes[index]
        assert not mesh.invalid_layout
        assert len(mesh.vertices) == vertices
        assert np.isfinite(mesh.vertices["position"]).all()
        assert "\\" in mesh.material.mat_def_path  # original path retained
    model = load_model(flver, "m0001B1")
    assert model.skipped == []
    assert sum(len(m.triangles) for m in model.meshes) == model.source_triangles == 9942


def test_a_single_moved_bone_moves_its_rigid_mesh():
    from dsconv.flver_import import _in_place
    from soulstruct.utilities.maths import Matrix3

    corners = np.zeros(3, dtype=[("position", "f4", 3), ("normal", "f4", 3), ("bone_indices", "u1", 4), ("uv_0", "f4", 2)])
    corners["position"] = [[1, 0, 0], [0, 2, 0], [0, 0, 3]]
    corners["normal"] = [0, 1, 0]
    faces = SimpleNamespace(flags=0, use_backface_culling=True, triangulate=lambda _: np.array([[0, 1, 2]]))
    material = SimpleNamespace(mat_def_path=r"N:\mtd\M[D].mtd", textures=[SimpleNamespace(texture_type="g_Diffuse", path="wood.tga")])

    def model(move, turn, size, dynamic=False):
        tree = SimpleNamespace(get_bone_armature_space_transforms=lambda: [(move, Matrix3(turn), size)])
        mesh = SimpleNamespace(is_dynamic=dynamic, bone_indices=[0], face_sets=[faces], vertices=corners, material=material,
                               invalid_layout=False, can_use_0xffff_separators=False)
        return load_model(SimpleNamespace(bones=[None], get_bone_tree=lambda: tree, meshes=[mesh]), "one").meshes[0]

    still, quarter = np.eye(3), np.array([[0.0, 0, 1], [0, 1, 0], [-1, 0, 0]])
    raw = corners["position"]
    assert np.array_equal(model([0, 0, 0], still, [1, 1, 1]).positions, raw)
    assert np.allclose(model([0, 0, 0], still, [1.5] * 3).positions, raw * 1.5)
    assert np.allclose(model([5, -1, 2], still, [1, 1, 1]).positions, raw + [5, -1, 2])
    assert np.allclose(model([0, 0, 0], quarter, [1, 1, 1]).positions, raw @ quarter.T)
    assert np.allclose(model([5, -1, 2], quarter, [1.5] * 3).positions, raw * 1.5 @ quarter.T + [5, -1, 2])
    assert np.array_equal(model([5, -1, 2], quarter, [1.5] * 3, dynamic=True).positions, raw)  # skinned: model space
    assert _in_place(np.zeros((1, 3)), np.eye(3)[None], np.ones((1, 3)))
    assert not _in_place(np.zeros((1, 3)), np.eye(3)[None], np.full((1, 3), 1.01))


@pytest.mark.parametrize("name", ["o1041", "o1049", "o1125", "o5652", "o8601"])
def test_objects_fit_their_own_physics_only_by_their_bone(game_dir, name):
    """The object's collision file is a second source for where the game shows the mesh: 1 cm with the bone, 8 cm to 87 cm off without."""
    from dsconv import object_collision as OC
    from soulstruct.containers import Binder
    from soulstruct.havok.core import HKX

    path = game_dir / "obj" / f"{name}.objbnd.dcx"
    if not path.is_file():
        pytest.skip("original object unavailable")
    entries = Binder.from_path(path).entries
    flver = read_flver(next(e.data for e in entries if e.name.lower().endswith(f"{name}.flver")), from_bytes=True)
    physics = HKX.from_bytes(next(e.data for e in entries if e.name.lower().endswith(f"{name}.hkx"))).root.namedVariants[0].variant
    solid = []
    for system in physics.systems:
        for body in system.rigidBodies:
            turn, move = OC._hk_transform(body.motion.motionState.transform)
            solid += [v @ turn.T + move for v, *_ in OC.shape_triangles(body.collidable.shape)]
    bounds = lambda v: np.concatenate([v.min(0), v.max(0)])
    raw = np.concatenate([np.asarray(m.vertices["position"], float)[:, :3] for m in flver.meshes])
    placed = np.concatenate([m.positions for m in load_model(flver, name).meshes])
    solid = bounds(np.concatenate(solid))
    assert len(flver.bones) == 1
    assert np.abs(bounds(placed) - solid).max() < 0.01
    assert np.abs(bounds(raw) - solid).max() > 0.07


def test_the_brazier_reaches_its_flame(game_dir):
    """o4404 is modelled 1.64 m high and its bone makes it 1.5 times larger; the map puts the flame 2.38 m above its foot."""
    from soulstruct.containers import Binder

    tops = {}
    for name in ("o4404", "o4405"):
        path = game_dir / "obj" / f"{name}.objbnd.dcx"
        if not path.is_file():
            pytest.skip("original object unavailable")
        data = next(e.data for e in Binder.from_path(path).entries if e.name.lower().endswith(f"{name}.flver"))
        tops[name] = max(m.positions[:, 1].max() for m in load_model(read_flver(data, from_bytes=True), name).meshes)
    assert tops["o4404"] == pytest.approx(2.46, abs=0.01)
    assert tops["o4404"] - 2.38 == pytest.approx(tops["o4405"] - 2.16, abs=0.03)

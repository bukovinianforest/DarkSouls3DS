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

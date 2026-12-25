"""Water of any map: which materials are water, what a floor can see of it, and the cells it is cut into."""
import shutil
import sys
from pathlib import Path

import numpy as np
import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "asset_converter"))
from dsconv import water as W  # noqa: E402


def sheet(cells: int, size: float):
    """A flat grid of `cells` x `cells` squares, `size` metres wide in all."""
    n = cells + 1
    x, z = np.meshgrid(np.linspace(0, size, n), np.linspace(0, size, n))
    position = np.column_stack([x.reshape(-1), np.zeros(n * n), z.reshape(-1)])
    corner = np.array([(r * n + c) for r in range(cells) for c in range(cells)])
    return position, np.concatenate([np.stack([corner, corner + n, corner + 1], 1), np.stack([corner + 1, corner + n, corner + n + 1], 1)])


def test_water_is_what_the_water_shader_draws(game_dir):
    """Darkroot's rivers have no "water" in their names (KB 225); the lava's shader is another one and no map uses it."""
    mtds = W.water_mtds(game_dir)
    normal = {"g_Bumpmap": "m12_water"}
    for name in ("A12_Water", "A12_Little River", "A12_River_No reflect", "a12_darkriver", "A10_01_Water[B]"):
        assert W.is_water(f"N:\\x\\{name}.mtd", normal, mtds), name
    for name in ("A06_Lava[We]", "A14_lava_m[DB]", "A12_waterfall[DSB]_Alp", "M[DB]"):
        assert not W.is_water(f"N:\\x\\{name}.mtd", normal, mtds), name
    assert not W.is_water("N:\\x\\A12_Water.mtd", {"g_Bumpmap": "a_n", "g_Diffuse": "a"}, mtds)


def test_the_rivers_of_darkroot(game_dir, tmp_path):
    """The rivers lie in the file, and Oolacile's fit the larger limit that visuals/water_file.h has too."""
    from conftest import ROOT
    limits = (ROOT / "src/visuals/water_file.h").read_text()
    assert f"kMaxWaterPatches={W.MAX_PATCHES},kMaxWaterVertices={W.MAX_VERTICES},kMaxWaterIndices={W.MAX_INDICES};" in limits
    bundle = ROOT / "out/batch2-20261223/data/maps"
    tex3ds = shutil.which("tex3ds")
    if not tex3ds or not bundle.is_dir():
        pytest.skip("no tex3ds or no converted bundle")
    for name, rivers in (("m12_00_00_00", {"m1640B0", "m9030B0"}), ("m12_01_00_00", {"m1740B1", "m1780B1", "m1790B1", "m3011B1",
                                                                                      "m3012B1", "m3013B1", "m9030B1"})):
        r = W.convert(game_dir, name, tmp_path / name, Path(tex3ds), tmp_path / "cache", bundle / name / "collision.dsc")
        assert rivers <= {p["model"] for p in r["patches"] if "iver" in p["mtd"]}
        assert r["vertices"] <= W.MAX_VERTICES and len(r["patches"]) <= W.MAX_PATCHES
    assert r["vertices"] > 4096


def test_only_what_a_floor_can_see_is_kept():
    from scipy.spatial import cKDTree
    position, triangles = sheet(40, 400.0)
    keep = W.seen(position, triangles, cKDTree(np.array([[0.0, 5.0, 0.0]])))
    far = np.linalg.norm(position[triangles], axis=2).min(1)
    assert keep[far < 50].all() and not keep[far > W.SEEN_FROM + 1].any()
    # One huge triangle is judged by its whole face, not by its corners.
    assert W.seen(np.array([[-900.0, 0, -900], [900, 0, -900], [0, 0, 1800]]), np.array([[0, 1, 2]]), cKDTree(np.array([[0.0, 5.0, 0.0]])))[0]


def test_cells_hold_every_triangle_once():
    position, triangles = sheet(40, 400.0)
    small = dict(position=position * 0.03, triangles=triangles)
    pieces = W.cut([dict(position=position, triangles=triangles), small], 64.0)
    assert sum(m is small for m, _ in pieces) == 1  # smaller than a cell: whole
    big = np.concatenate([t for m, t in pieces if m is not small])
    assert sorted(map(tuple, big)) == sorted(map(tuple, triangles))
    for m, t in pieces:
        assert np.ptp(m["position"][t].reshape(-1, 3), axis=0).max() <= 64 + 2 * 10

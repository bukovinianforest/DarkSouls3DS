"""Simplification guard: only defects the reducer adds count, repairs stay inside the map budget."""
import platform
import shutil

import meshoptimizer._loader as mo_loader
import numpy as np

from dsconv import geometry as G
from dsconv import simplify_guard as SG
from dsconv.flver_import import MeshData
from dsconv.materials import classify


def grid(n=9, size=4.0, back_sheet=False):
    """n x n vertex sheet in the source convention: cross(p1 - p0, p2 - p0) opposes the vertex normals."""
    xs = np.linspace(0.0, size, n)
    pos = np.array([(x, y, 0.0) for y in xs for x in xs], np.float32)
    nrm = np.tile([0.0, 0.0, -1.0], (len(pos), 1)).astype(np.float32)
    tris = []
    for y in range(n - 1):
        for x in range(n - 1):
            a, b, c, d = y * n + x, y * n + x + 1, (y + 1) * n + x + 1, (y + 1) * n + x
            tris += [(a, b, c), (a, c, d)]
    tris = np.array(tris, np.uint32)
    if back_sheet:  # authored two-sided sheet: coincident copy, reversed winding and normals
        k = len(pos)
        pos, nrm = np.concatenate([pos, pos]), np.concatenate([nrm, -nrm])
        tris = np.concatenate([tris, tris[:, ::-1] + k]).astype(np.uint32)
    uv = pos[:, :2] / size
    return MeshData(pos, nrm, np.ones((len(pos), 4), np.float32), uv, uv.copy(), uv.copy(), tris,
                    classify('M[DB][L].mtd', {'g_Diffuse': 'wall', 'g_Lightmap': 'light'}, True, 2), 0)


def test_source_flips_two_sided_sheets_and_degenerates_are_not_defects():
    mesh = grid(back_sheet=True)
    tris = np.concatenate([mesh.triangles, [[0, 1, 2]]]).astype(np.uint32)  # source degenerate: collinear row
    mesh = MeshData(mesh.positions, mesh.normals, mesh.colors, mesh.uv0, mesh.uv1, mesh.uv2, tris,
                    mesh.material, 0)
    facts = SG.SourceFacts(mesh)
    d = facts.defects(mesh.triangles)
    assert d["new_zero"] == 0 and d["new_flip_m2"] == 0.0 and d["new_uv_fold_m2"] == 0.0 and d["border_m"] == 0.0
    assert SG.violations(d, 0.06) == []
    kept, dropped = SG.strip_new_zero(facts, mesh.triangles)
    assert dropped == 0 and len(kept) == len(mesh.triangles)


def test_new_flip_fold_and_zero_area_are_detected():
    mesh = grid()
    facts = SG.SourceFacts(mesh)
    n = 9
    corner = np.array([[0, n - 1, n * n - 1], [0, n * n - 1, n * (n - 1)]], np.uint32)  # two big new triangles
    d = facts.defects(corner)
    assert d["new_flip_m2"] == 0.0 and d["new_uv_fold_m2"] == 0.0
    flipped = corner[:, ::-1].copy()
    d = facts.defects(flipped)
    assert abs(d["new_flip_m2"] - 16.0) < 1e-6 and abs(d["new_uv_fold_m2"] - 16.0) < 1e-6
    assert SG.violations(d, 0.06)[:2] == ["orientation", "uv_fold"]
    zero = np.concatenate([corner, [[0, 1, 2]]]).astype(np.uint32)  # new collinear triangle
    kept, dropped = SG.strip_new_zero(facts, zero)
    assert dropped == 1 and (kept == corner).all()


def test_all_degenerate_result_is_flagged_not_emptied():
    """A reduction made only of new zero-area triangles must not become an empty mesh (the scene writer and
    classify_background need LOD0 triangles); it is kept and violates new_zero_area, so a repair path is chosen."""
    mesh = grid()
    facts = SG.SourceFacts(mesh)
    degenerate = np.array([[0, 1, 2], [9, 10, 11]], np.uint32)  # collinear rows, not source triangles
    kept, dropped = SG.strip_new_zero(facts, degenerate)
    assert dropped == 0 and np.array_equal(kept, degenerate)
    assert "new_zero_area" in SG.violations(facts.defects(kept), 0.06)
    ev = SG.evaluate(facts, [("production", 0.06, lambda: degenerate), ("lock_border", 0.06, lambda: mesh.triangles)],
                     0.06)
    assert ev["production"]["violations"] and [o["path"] for o in ev["passing"]] == ["lock_border"]
    empty = np.zeros((0, 3), np.uint32)
    closed = [("production", 0.06, lambda: empty), ("lock_border", 0.06, lambda: mesh.triangles)]
    assert SG.evaluate(facts, closed, 0.06, allow_empty=False)["production"]["violations"][-1] == "empty"
    assert "empty" not in SG.evaluate(facts, closed, 0.06)["production"]["violations"]


def test_boundary_pull_is_measured_against_the_kept_boundary():
    mesh = grid()
    facts = SG.SourceFacts(mesh)
    n = 9
    # Drop the whole last column: the removed border vertices lie 0.5 m from the new border.
    keep = np.array([t for t in mesh.triangles if max(v % n for v in t) < n - 1], np.uint32)
    d = facts.defects(keep)
    assert abs(d["border_m"] - 0.5) < 1e-6
    assert "boundary" in SG.violations(d, 0.06) and "boundary" not in SG.violations(d, 0.3)


def test_evaluate_keeps_passing_production_and_ranks_repairs():
    mesh = grid()
    facts = SG.SourceFacts(mesh)
    n = 9
    corner = np.array([[0, n - 1, n * n - 1], [0, n * n - 1, n * (n - 1)]], np.uint32)
    calls = []

    def attempt(name, tris):
        return name, 0.06, lambda: (calls.append(name), tris)[1]
    ev = SG.evaluate(facts, [attempt("production", corner), attempt("lock_border", mesh.triangles)], 0.06)
    assert ev["production"]["path"] == "production" and calls == ["production"]
    calls.clear()
    ev = SG.evaluate(facts, [attempt("production", corner[:, ::-1].copy()), attempt("lock_border", mesh.triangles),
                             attempt("attributes", corner)], 0.06)
    assert calls == ["production", "lock_border", "attributes"]
    assert ev["production"]["violations"] and [o["path"] for o in ev["passing"]] == ["attributes", "lock_border"]


def _option(path, count, violations=(), defect=0.0, tris=None):
    tris = np.zeros((count, 3), np.uint32) if tris is None else tris
    return dict(path=path, tris=tris, error_m=0.06, violations=list(violations), dropped_zero=0, defect_m2=defect,
                border_m=0.0, bytes=SG.gpu_bytes(tris, 24))


def test_allocate_admits_best_repairs_within_budget_deterministically():
    uses = {("a", 0): [None, 1], ("b", 0): [None, 1], ("c", 0): [None, 3], ("d", 0): [None, 2]}
    evaluated = {
        ("a", 0): dict(production=_option("production", 10, ["orientation"], 1.0), passing=[_option("lock_border", 12)]),
        ("b", 0): dict(production=_option("production", 10, ["orientation"], 1.0), passing=[_option("error/2", 30)]),
        ("c", 0): dict(production=_option("production", 10, ["uv_fold"], 0.2), passing=[_option("attributes", 8)]),
        ("d", 0): dict(production=_option("production", 10), passing=[]),
    }
    source = {ck: _option("source", 40) for ck in uses}
    runs = [G._allocate(uses, evaluated, source, budget=(5, 10 ** 9)) for _ in range(2)]
    chosen, used = runs[0]
    assert [r["path"] for r in chosen.values()] == [r["path"] for r in runs[1][0].values()]
    assert chosen[("a", 0)]["path"] == "lock_border" and chosen[("a", 0)]["resolved"]
    assert chosen[("c", 0)]["path"] == "attributes"  # fewer triangles: always admitted, costs nothing
    assert chosen[("b", 0)]["path"] == "production" and not chosen[("b", 0)]["resolved"]
    assert "over the map budget" in chosen[("b", 0)]["reason"]
    assert chosen[("d", 0)]["path"] == "production" and chosen[("d", 0)]["resolved"]
    assert used == (2, 12)  # lock_border: +2 triangles, +12 index bytes (no new vertex)


def test_allocate_budget_counts_vertex_bytes():
    """A repair with the same triangle count can still bloat GPU bytes (e.g. an indexed reduction that keeps the
    UV-seam vertices a sloppy far LOD collapsed): the byte budget must bind, not only the triangle budget."""
    uses = {("a", 0): [None, 1]}
    prod = _option("production", 10, ["uv_fold"], 1.0)                        # 1 vertex: 24 + 60 bytes
    seams = _option("lock_border", 10, tris=np.arange(30, dtype=np.uint32).reshape(10, 3))  # 30 vertices: 780
    ev = {("a", 0): dict(production=prod, passing=[seams])}
    chosen, used = G._allocate(uses, ev, {("a", 0): _option("source", 40)}, budget=(100, 500))
    assert chosen[("a", 0)]["path"] == "production" and not chosen[("a", 0)]["resolved"]
    assert "+696 bytes" in chosen[("a", 0)]["reason"] and used == (0, 0)
    chosen, used = G._allocate(uses, ev, {("a", 0): _option("source", 40)}, budget=(100, 1000))
    assert chosen[("a", 0)]["path"] == "lock_border" and used == (0, 696)


def test_allocate_never_marks_a_violating_fallback_resolved():
    """LOD1 falls back to the chosen LOD0 only when that LOD0 passed; otherwise the fallback is the violating
    production itself, which must stay unresolved with a reason instead of being reported as repaired."""
    uses = {("a", 0): [None, 2]}
    prod = _option("production", 10, ["orientation"], 1.0)
    chosen, used = G._allocate(uses, {("a", 0): dict(production=prod, passing=[])}, {("a", 0): dict(prod)},
                               (100, 10 ** 6))
    assert chosen[("a", 0)]["path"] == "production" and not chosen[("a", 0)]["resolved"]
    assert "fallback is unresolved" in chosen[("a", 0)]["reason"] and used == (0, 0)


def test_guarded_simplification_is_deterministic_and_indices_stay_valid():
    meshes = {("wall", 0): [grid(17, 8.0), 2], ("sheet", 0): [grid(9, 4.0, back_sheet=True), 1]}
    first = G.guarded_simplification(meshes, 0.06, 0.08, False, 0.4)
    second = G.guarded_simplification(meshes, 0.06, 0.08, False, 0.4)
    for lod in (0, 1):
        for ck, (mesh, _n) in meshes.items():
            a, b = first[lod][ck], second[lod][ck]
            assert a["path"] == b["path"] and np.array_equal(a["tris"], b["tris"])
            assert a["tris"].size and a["tris"].max() < len(mesh.positions)
            if a["resolved"]:
                d = SG.SourceFacts(mesh).defects(a["tris"])
                assert SG.violations(d, 0.06 if lod == 0 else 0.4) == []
    report = first[2]
    for lod in (0, 1):
        assert report[f"added_lod{lod}_triangles"] <= SG.BUDGET_RATIO * report[f"production_lod{lod}_triangles"]
        assert report[f"added_lod{lod}_bytes"] <= SG.BUDGET_RATIO * report[f"production_lod{lod}_bytes"]


def test_attribute_aware_reducer_abi():
    mesh = grid(17, 8.0)
    tris = SG.simplify_attributes(mesh.positions, mesh.normals, mesh.triangles, 0.06, 0.08, True)
    assert tris.dtype == mesh.triangles.dtype and 0 < len(tris) <= len(mesh.triangles)
    assert tris.max() < len(mesh.positions)
    again = SG.simplify_attributes(mesh.positions, mesh.normals, mesh.triangles, 0.06, 0.08, True)
    assert np.array_equal(tris, again)


def test_attribute_metric_loads_the_windows_extension_module(tmp_path, monkeypatch):
    """On Windows the meshoptimizer extension is a .pyd, not a .so. This runs one through the real call: the
    installed library under its Windows name, in a package folder that holds nothing else."""
    package = tmp_path / "meshoptimizer"
    package.mkdir()
    shutil.copyfile(mo_loader.find_library(), package / "_meshoptimizer.cp313-win_amd64.pyd")
    monkeypatch.setattr(platform, "system", lambda: "Windows")
    monkeypatch.setattr(mo_loader, "__file__", str(package / "_loader.py"))
    monkeypatch.setattr(SG.mo, "__file__", str(package / "__init__.py"))
    monkeypatch.setattr(SG, "_simplify_attributes", None)
    mesh = grid()
    tris = SG.simplify_attributes(mesh.positions, mesh.normals, mesh.triangles, 0.06, 0.08, True)
    assert 0 < len(tris) < len(mesh.triangles)


def _post(positions, triangles):
    n = len(positions)
    return MeshData(np.asarray(positions, np.float32), np.tile([0.0, 0.0, -1.0], (n, 1)).astype(np.float32), np.ones((n, 4), np.float32),
                    *(np.zeros((n, 2), np.float32) for _ in range(3)), np.asarray(triangles, np.uint32),
                    classify('M[DB][L].mtd', {'g_Diffuse': 'bark', 'g_Lightmap': 'light'}, True, 2), 0)


def test_the_far_level_takes_back_lost_surface_while_it_is_cheap():
    """100 m2 of trunk for a few triangles come back; 2 m2 for 40 KB do not, nor a mesh that lost a tenth; the limit holds."""
    square = [(0, 0, 0), (10, 0, 0), (10, 10, 0), (0, 10, 0)]
    trunk = _post(square, [(0, 1, 2), (0, 2, 3)])
    twig = _post([(x * .1, 0, 0) for x in range(4)], [(0, 1, 2)])
    whole, half = _option("production", 2, tris=trunk.triangles), _option("production", 1, tris=trunk.triangles[:1])
    uses = {("trunk", 0): [trunk, 3], ("dear", 0): [trunk, 1], ("kept", 0): [trunk, 1], ("twig", 0): [twig, 1]}
    near = {("trunk", 0): dict(whole), ("dear", 0): dict(whole, bytes=60000), ("kept", 0): dict(whole),
            ("twig", 0): _option("production", 1, tris=twig.triangles)}
    far = {("trunk", 0): dict(half), ("dear", 0): dict(half), ("kept", 0): dict(whole), ("twig", 0): dict(near["twig", 0])}
    result = dict(far)
    kept = G._keep_surface(uses, near, result, 1000)
    assert result["trunk", 0]["path"] == "lod0_surface" and np.array_equal(result["trunk", 0]["tris"], trunk.triangles)
    assert all(result[k] is far[k] for k in (("dear", 0), ("kept", 0), ("twig", 0)))
    assert kept["meshes"] == 1 and kept["triangles"] == 3 and kept["surface_m2"] == 150.0 and kept["left"] == 0
    again = dict(far)
    assert G._keep_surface(uses, near, again, 40) == dict(meshes=0, surface_m2=0.0, triangles=0, bytes=0, left=1)
    assert again == far


def test_the_forest_keeps_its_trunks_in_the_distance(game_dir, monkeypatch):
    """Darkroot's largest tree group: with the repair budget alone its far level keeps two thirds of the wood."""
    from soulstruct.flver import FLVER

    from dsconv.flver_import import load_model
    model = load_model(FLVER.from_path(game_dir / "map/m12_00_00_00/m2633B0A12.flver.dcx"), "m2633B0")
    uses = {(model.name, m.mesh_index): [m, 1] for m in model.meshes}
    uses["ground", 0] = [_post([(0, 0, 0), (1, 0, 0), (0, 1, 0)], [(0, 1, 2)]), 700_000]  # the rest of the map, which sets the limit
    wood = [k for k, (m, _n) in uses.items() if "m12_00_wood" in m.material.key.diffuse and m.material.key.blend == G.F.BLEND_OPAQUE]

    def share(far_surface):
        lod0, lod1, report = G.guarded_simplification(uses, 0.06, 0.08, False, 0.4, far_surface=far_surface)
        return (sum(G._surface(uses[k][0], lod1[k]["tris"]) for k in wood) /
                sum(G._surface(uses[k][0], lod0[k]["tris"]) for k in wood)), report
    monkeypatch.setattr(SG, "BUDGET_RATIO", 0.0)
    before, report = share(False)
    assert before < 0.8 and "far_surface" not in report
    after, report = share(True)
    assert after > 0.95 and 0 < report["far_surface"]["triangles"] < 8000

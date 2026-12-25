"""Wind in plants: what the converter paints into the vertices and the materials."""
from types import SimpleNamespace

import numpy as np
import pytest
from scipy.sparse import coo_matrix
from scipy.sparse.csgraph import connected_components

from dsconv import foliage_sway
from dsconv import formats as F
from dsconv import geometry as G
from dsconv.flver_import import load_model
from dsconv.material_source import apply_definition

WIND = {"g_WindSpeed": 0.3, "g_WindStrength": 0.1, "g_WindVerticality": 0.4}
SCENE = dict(error_m=0.02, min_ratio=0.25, lock_border=True, stats={})


def _member(name):
    return type("VertexUV", (), {"format_enum": SimpleNamespace(name=name)})()


def _blade(mtd="M_2Foliage[DSB]_Edge.mtd", first="UV", turn=0.0, wind=(0.0, 0.0, 0.5, 1.0), tangent=(0, 0, 1, 0)):
    """An upright card of four vertices on one bone turned about the vertical: two at the foot, two at the tip."""
    from soulstruct.utilities.maths import Matrix3
    column = "uv_2" if first == "UVPair" else "uv_1"
    corners = np.zeros(4, dtype=[("position", "f4", 3), ("normal", "f4", 3), ("tangent_0", "f4", 4), ("bone_indices", "u1", 4),
                                 ("uv_0", "f4", 2), ("uv_1", "f4", 2), ("uv_2", "f4", 2)])
    corners["position"] = [[0, 0, 0], [1, 0, 0], [0, 1, 0], [1, 1, 0]]
    corners["normal"] = [0, 0, 1]
    corners["tangent_0"] = tangent
    corners[column][:, 0] = wind
    corners[column][:, 1] = 0.7                       # the phase, which the port leaves out
    faces = SimpleNamespace(flags=0, use_backface_culling=False, triangulate=lambda _: np.array([[0, 1, 2], [2, 1, 3]]))
    material = SimpleNamespace(mat_def_path="N:\\mtd\\" + mtd,
                               textures=[SimpleNamespace(texture_type="g_Diffuse", path="grass.tga")])
    layout = SimpleNamespace(read_types=[SimpleNamespace(), _member(first), _member("UVPair")])
    mesh = SimpleNamespace(is_dynamic=False, bone_indices=[0], face_sets=[faces], vertices=corners, material=material,
                           invalid_layout=False, can_use_0xffff_separators=False, vertex_arrays=[SimpleNamespace(layout=layout)])
    tree = SimpleNamespace(get_bone_armature_space_transforms=lambda: [((0, 0, 0), Matrix3.from_euler_angles_deg((0, turn, 0)),
                                                                       (1, 1, 1))])
    return load_model(SimpleNamespace(bones=[None], get_bone_tree=lambda: tree, meshes=[mesh]), "blade")


def _place(model, linear=np.eye(3), params=WIND):
    for mesh in model.meshes:
        apply_definition(mesh, params)
    reg = G.MaterialRegistry()
    out = G.place_instances([G.Instance(0, F.CAT_MAP_PIECE, model, linear, np.zeros(3), [1, 0, 0, 0])], reg, **SCENE)
    return out[0], reg.keys[out[0].material]


def _decode(chunk, batch):
    raw = batch.group.vertex_bytes if batch.group is not None else batch.vertex_bytes
    q = np.frombuffer(raw, "<i2").reshape(batch.vertex_count, -1)
    return q[:, :3] * chunk.dq_scale + chunk.dq_offset, np.frombuffer(raw, "i1").reshape(batch.vertex_count, -1)[:, 8:12]


@pytest.mark.parametrize("first", ["UV", "UVPair"])
def test_the_foot_stands_and_the_tip_moves(first):
    mesh, key = _place(_blade(first=first))
    assert key.sway == F.SWAY_MOVES | F.SWAY_VERTICAL            # along x
    np.testing.assert_allclose(np.abs(mesh.sway), [0, 0, 0.5, 1.0], atol=1e-6)
    chunk = G.build_cells([mesh], 24.0)[0].chunks[0]
    pos, nrm = _decode(chunk, chunk.batches[0])
    foot = pos[:, 1] < 0.5
    assert (nrm[foot, 3] == 0).all() and sorted(np.abs(nrm[~foot, 3])) == [64, 127]
    assert (nrm[:, 2] == -127).all()                             # the normal itself is untouched
    assert (_decode(chunk, chunk.lod1_batches[0])[1][:, 3] == 0).all()   # the far level stands still


@pytest.mark.parametrize("turn,linear,axis", [(0, np.eye(3), 0), (270, np.eye(3), 4), (180, np.eye(3), 0), (45, np.eye(3), 2),
                                              (0, np.array([[0, 0, 1.0], [0, 1, 0], [-1, 0, 0]]), 4)])
def test_the_axis_is_the_bones_own_x_where_the_piece_stands(turn, linear, axis):
    assert _place(_blade(turn=turn), linear)[1].sway & 15 == axis


def test_ivy_moves_along_its_tangents_and_never_up():
    mesh, key = _place(_blade("M_3Ivy[DSB]_edge.mtd", tangent=(0, 0.8, 0.6, 1)))
    assert key.sway == F.SWAY_MOVES | 4                          # along z
    np.testing.assert_allclose(np.abs(mesh.sway), [0, 0, 0.3, 0.6], atol=1e-6)


def test_other_materials_and_materials_without_wind_stand_still():
    for model, params in ((_blade("M_1Wood[DSB].mtd"), WIND), (_blade("M_3Ivy[DSB]_edge.mtd"), {}), (_blade(wind=(0, 0, 0, 0)), WIND),
                          (_blade(), dict(WIND, g_WindSpeed=3.0))):
        mesh, key = _place(model, params=params)
        assert key.sway == 0 and mesh.sway is None
        chunk = G.build_cells([mesh], 24.0)[0].chunks[0]
        assert (_decode(chunk, chunk.batches[0])[1][:, 3] == 0).all()


def test_junk_amounts_are_clipped():
    mesh, _ = _place(_blade(wind=(0, 0, 32.0, 1.0)))
    assert np.abs(mesh.sway).max() == 1.0


@pytest.fixture(scope="module")
def darkroot(game_dir):
    """Two pieces of grass of Darkroot Garden as the game's own files have them, placed once swaying and once not."""
    from dsconv.flver_reader import read_flver
    from dsconv.material_source import apply_material_sources
    paths = sorted((game_dir / "map/m12_00_00_00").glob("m*.flver.dcx"))
    placed, models = {}, []
    for path in paths:
        model = load_model(read_flver(path), path.name.split(".")[0])
        if any(m.sway is not None for m in model.meshes):
            models.append(model)
        if len(models) == 2:
            break
    if not models:
        pytest.skip("Darkroot Garden's pieces unavailable")
    apply_material_sources(models, game_dir)
    for name in ("sways", "still"):
        reg = G.MaterialRegistry()
        inst = [G.Instance(i, F.CAT_MAP_PIECE, m, np.eye(3), np.zeros(3), [1, 0, 0, 0]) for i, m in enumerate(models)]
        placed[name] = G.place_instances(inst, reg, 0.03, 0.25, True, {}, lod1_error_m=0.5), reg
        for model in models:
            for mesh in model.meshes:
                mesh.sway = None
    return placed


def test_real_plants_stay_where_they_are_fixed(darkroot):
    (sways, reg), (still, _) = darkroot["sways"], darkroot["still"]
    plants = [m for m in sways if m.sway is not None]
    assert plants and all(reg.keys[m.material].sway & F.SWAY_MOVES for m in plants)
    assert all(m.sway is not None or not reg.keys[m.material].sway for m in sways)
    # Nothing but the free byte: the same places, normals, textures and triangles as without wind.
    for a, b in zip(sways, still):
        for name in ("positions", "normals", "colors", "triangles", "triangles_lod1"):
            np.testing.assert_array_equal(getattr(a, name), getattr(b, name))
    # A plant hangs down from its branch or stands on the ground: either way each piece of it has an end that stays and one
    # that moves, also after the simplification.
    still_end, moving_end = [], []
    for m in plants:
        _, welded = np.unique(np.round(m.positions, 4), axis=0, return_inverse=True)
        a, b, c = welded.reshape(-1)[m.triangles].T
        n = len(m.positions)
        piece = connected_components(coo_matrix((np.ones(2 * len(a)), (np.r_[a, b], np.r_[b, c])), shape=(n, n)), directed=False)[1]
        amount, piece = np.abs(m.sway[m.triangles]).reshape(-1), piece[a].repeat(3)
        for rows in np.split(np.argsort(piece, kind="stable"), np.cumsum(np.bincount(piece))[:-1]):
            if len(rows) >= 6:
                still_end.append(amount[rows].min())
                moving_end.append(amount[rows].max())
    assert len(still_end) > 200
    assert np.mean(np.array(still_end) < 0.05) > 0.95 and np.mean(np.array(moving_end) > 0.3) > 0.8


def test_no_tear_between_cells(darkroot):
    """A vertex two chunks share moves the same way in both, and only a swaying material holds a moving vertex."""
    sways, reg = darkroot["sways"]
    seen, shared, words = {}, 0, set()
    for cell in G.build_cells(sways, 8.0, 65536):
        for chunk in cell.chunks:
            groups = {}
            for batch in chunk.batches:
                pos, nrm = groups.setdefault(id(batch.group), _decode(chunk, batch))
                rows = np.unique(np.frombuffer(batch.index_bytes, "<u2"))
                sway = reg.keys[batch.material].sway
                assert sway or not nrm[rows, 3].any()
                if not sway:
                    continue
                words.add(sway)
                for p, n in zip(np.rint(pos[rows] * 2048).astype(int), nrm[rows]):
                    before = seen.setdefault((batch.material, *p, *n[:3]), set())
                    before.add(int(n[3]))
            for batch in chunk.lod1_batches:
                rows = np.unique(np.frombuffer(batch.index_bytes, "<u2"))
                assert not _decode(chunk, batch)[1][rows, 3].any()
    assert words and len(seen) > 500
    # Blades of one mesh may cross in one point; a border between chunks holds every vertex twice with one amount.
    assert np.mean([len(v) == 1 for v in seen.values()]) > 0.98

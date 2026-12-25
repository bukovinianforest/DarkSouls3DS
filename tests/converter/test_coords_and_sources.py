"""Coordinate conversion and checks against the real game files (skipped when they are absent)."""
import math

import numpy as np
import pytest

from dsconv import coords


def test_msb_rotation_matches_soulstruct_xzy_convention():
    lin, t = coords.msb_matrix((1, 2, 3), (0, 90, 0))
    # Game-space yaw +90 deg (left-handed, Ry applied last) maps +Z to +X.
    assert np.allclose(lin @ [0, 0, 1], [1, 0, 0], atol=1e-9)
    assert np.allclose(t, [1, 2, 3])


def test_mirror_converts_handedness():
    p = coords.to_runtime_points(np.array([[1.0, 2.0, 3.0]]), np.eye(3), np.zeros(3))
    assert np.allclose(p, [[1, 2, -3]])
    n = coords.to_runtime_normals(np.array([[0.0, 0.0, 1.0]]), np.eye(3))
    assert np.allclose(n, [[0, 0, -1]])


def test_entity_yaw_conversion():
    # A game entity rotated +90 deg faces game +X = runtime +X; runtime forward(yaw) = (-sin, 0, -cos)
    yaw = coords.game_yaw_to_runtime(90.0)
    assert np.allclose([-math.sin(yaw), -math.cos(yaw)], [1, 0], atol=1e-9)


def test_winding_matches_authored_normals_on_real_map_piece(game_dir):
    """After the Z mirror, CCW front faces must agree with the FLVER's own vertex normals."""
    from soulstruct.flver import FLVER
    from dsconv.flver_import import load_model
    model = load_model(FLVER.from_path(game_dir / "map" / "m18_01_00_00" / "m0010B1A18.flver.dcx"), "m0010B1")
    agree = total = 0
    for mesh in model.meshes:
        p = coords.to_runtime_points(mesh.positions, np.eye(3), np.zeros(3))
        n = coords.to_runtime_normals(mesh.normals, np.eye(3))
        t = mesh.triangles
        geo = np.cross(p[t[:, 1]] - p[t[:, 0]], p[t[:, 2]] - p[t[:, 0]])
        ok = np.linalg.norm(geo, axis=1) > 1e-8
        avg = n[t[:, 0]] + n[t[:, 1]] + n[t[:, 2]]
        agree += int(((geo * avg).sum(1)[ok] > 0).sum())
        total += int(ok.sum())
    assert total > 1000
    assert agree / total > 0.95, f"only {agree / total:.1%} of triangles agree with authored normals"


def test_real_sources_parse(game_dir):
    from dsconv.gamedir import detect_game, find_map_sources
    game = detect_game(game_dir)
    assert game.edition == "DSR"
    src = find_map_sources(game, "m18_01_00_00")
    assert len(src.flvers) >= 40 and src.hkx_hi and src.nvmbnd and src.env_binder
    assert not src.missing


def test_real_spawnpoint_events_export_linked_region_transforms(game_dir):
    from soulstruct.darksouls1r.maps import MSB
    from dsconv import formats as F
    from dsconv.pipeline import _spawn_point_entities

    msb = MSB.from_path(game_dir / "map" / "MapStudio" / "m18_01_00_00.msb")
    entries = _spawn_point_entities(msb)
    assert len(entries) == len(msb.spawn_points) == 3
    by_id = {entry[4]: entry for entry in entries}
    assert set(by_id) == {1812900, 1812960, 1812961}
    for entity_id, runtime_pos, runtime_yaw in (
        (1812900, (-13.75, 184.75, 44.5), -math.pi),
        (1812960, (3.1, 195.96, -5.75), 0.0),
        (1812961, (33.9, 193.15, 25.2), math.radians(115.0)),
    ):
        entry = by_id[entity_id]
        assert entry[1] == F.ENT_SPAWN_POINT and entry[0] == f"spawn_{entity_id}"
        assert np.allclose(entry[2], runtime_pos, atol=1e-4)
        assert entry[3] == pytest.approx(runtime_yaw, abs=1e-5)


def test_collision_floor_under_player_start_faces_up(game_dir):
    """The floor triangle directly below each player start must face +Y by its winding."""
    from soulstruct.darksouls1r.maps import MSB
    from dsconv.collision import load_collision
    msb = MSB.from_path(game_dir / "map" / "MapStudio" / "m18_01_00_00.msb")
    data = load_collision(msb, game_dir / "map" / "m18_01_00_00" / "h18_01_00_00.hkxbhd")
    assert len(data.triangles) > 50000 and not data.missing_models
    v = data.vertices[data.triangles]
    for start in msb.player_starts:
        p = coords.game_point_to_runtime(start.translate)
        a, b, c = v[:, 0], v[:, 1], v[:, 2]

        def edge(p0, p1):  # 2D (x, z) edge function
            return (p1[:, 0] - p0[:, 0]) * (p[2] - p0[:, 2]) - (p1[:, 2] - p0[:, 2]) * (p[0] - p0[:, 0])

        e0, e1, e2 = edge(a, b), edge(b, c), edge(c, a)
        inside = ((e0 >= 0) & (e1 >= 0) & (e2 >= 0)) | ((e0 <= 0) & (e1 <= 0) & (e2 <= 0))
        below = inside & (v[:, :, 1].max(1) <= p[1] + 0.5)
        assert below.any(), f"no collision under {start.name}"
        idx = np.nonzero(below)[0]
        top = idx[np.argmax(v[idx, :, 1].mean(1))]
        n = np.cross(b[top] - a[top], c[top] - a[top])
        assert n[1] > 0, f"floor under {start.name} faces down"
        assert data.tri_flags[top] == 1, "floor must be flagged walkable"


def test_collision_body_transform_puts_the_floor_under_the_depths_start(game_dir):
    """h0007B0's rigid body carries its own transform; the game multiplies the MSB transform by it."""
    from soulstruct.darksouls1r.maps import MSB
    from dsconv.collision import load_collision
    msb = MSB.from_path(game_dir / "map" / "MapStudio" / "m10_00_00_00.msb")
    bank = game_dir / "map" / "m10_00_00_00" / "h10_00_00_00.hkxbhd"
    names = frozenset(("h0004B0", "h0007B0", "h0070B0"))
    plain = load_collision(msb, bank, part_names=names)
    data = load_collision(msb, bank, part_names=names, body_transforms=True)
    assert [p.name for p in data.parts] == [p.name for p in plain.parts]
    index = {p.name: i for i, p in enumerate(data.parts)}
    # A model whose body sits at the origin keeps its exact bytes.
    still = data.tri_part == index["h0004B0"]
    assert np.array_equal(data.vertices[data.triangles[still]], plain.vertices[plain.triangles[still]])

    def heights(d):
        p = coords.game_point_to_runtime(msb.player_starts[0].translate)
        v = d.vertices[d.triangles[d.tri_part == index["h0007B0"]]]
        near = (v[:, :, [0, 2]].min(1) <= p[[0, 2]]).all(1) & (v[:, :, [0, 2]].max(1) >= p[[0, 2]]).all(1)
        return np.abs(v[near][:, :, 1] - p[1]).max(1)

    assert not len(heights(plain))
    assert heights(data).min() < 0.02
    # The rotation is stored in columns: h0070B0 is turned by one degree, not mirrored.
    part = data.triangles[data.tri_part == index["h0070B0"]]
    a, b = plain.vertices[part].reshape(-1, 3), data.vertices[part].reshape(-1, 3)
    c, s = 0.99985, 0.01745
    turned = np.stack([a[:, 0] * c + a[:, 2] * s, a[:, 1], a[:, 2] * c - a[:, 0] * s], 1)
    assert np.abs(turned - b).max() < 0.02


def test_bare_convex_map_collision_becomes_its_hull(game_dir):
    from soulstruct.darksouls1r.maps import MSB
    from dsconv.collision import load_collision
    msb = MSB.from_path(game_dir / "map" / "MapStudio" / "m13_02_00_00.msb")
    names = frozenset(p.name for p in msb.collisions if p.model.name.startswith("h9200B2"))
    data = load_collision(msb, game_dir / "map" / "m13_02_00_00" / "h13_02_00_00.hkxbhd", part_names=names)
    assert len(data.parts) == len(names) > 0 and len(data.triangles) >= 4 * len(names)
    v = data.vertices[data.triangles]
    normal = np.cross(v[:, 1] - v[:, 0], v[:, 2] - v[:, 0])
    first = data.tri_part == 0
    assert (np.einsum("ij,ij->i", normal, v.mean(1) - v[first].mean((0, 1)))[first] > 0).all()


@pytest.mark.parametrize("map_id,model,mesh", [("m14_00_00_00", "m0302B0", 2), ("m14_01_00_00", "m0091B1", 0)])
def test_mesh_with_corrupted_positions_is_skipped(game_dir, map_id, model, mesh):
    from soulstruct.flver import FLVER
    from dsconv.flver_import import load_model
    loaded = load_model(FLVER.from_path(game_dir / "map" / map_id / f"{model}A14.flver.dcx"), model)
    assert (mesh, "vertex positions corrupted in the game file") in [s[:2] for s in loaded.skipped]
    assert all(np.abs(m.positions).max() < 1e4 for m in loaded.meshes)


def test_texture_size_choice():
    from dsconv import formats as F
    from dsconv.profiles import get_profile
    from dsconv.textures import choose_size
    low = get_profile("low")
    assert choose_size(1024, 1024, 0.0, F.TEX_DIFFUSE, low) == (16, 16)        # unused -> minimum
    assert choose_size(1024, 1024, 100.0, F.TEX_DIFFUSE, low) == (128, 128)   # density driven
    assert choose_size(1024, 1024, 5000.0, F.TEX_DIFFUSE, low) == (256, 256)  # profile cap
    assert choose_size(1024, 256, 5000.0, F.TEX_DIFFUSE, low) == (256, 64)    # aspect kept
    assert choose_size(64, 64, 5000.0, F.TEX_DIFFUSE, low) == (64, 64)        # never upscaled


def test_bc1_decode_solid_block():
    import struct
    from dsconv.textures import decode_dds
    hdr = bytearray(128)
    hdr[0:4] = b"DDS "
    struct.pack_into("<II", hdr, 12, 4, 4)
    hdr[84:88] = b"DXT1"
    block = struct.pack("<HHI", 0xF800, 0xF800, 0)  # pure red
    img, fmt = decode_dds(bytes(hdr) + block)
    assert fmt == "BC1" and img.shape == (4, 4, 4)
    assert np.all(img[..., 0] > 240) and np.all(img[..., 1] < 10) and np.all(img[..., 3] == 255)

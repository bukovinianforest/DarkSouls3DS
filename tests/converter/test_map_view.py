"""What of a map is out of view: the walls nobody sees through (map_sight) and the bounds of runs of triangles
(map_clusters)."""
import numpy as np
import pytest
from dsconv import formats as F, map_clusters as K, map_sight as M
from test_world_state import collision_file


def wall(x, y0, y1, z0, z1):
    a, b, c, d = (x, y0, z0), (x, y1, z0), (x, y1, z1), (x, y0, z1)
    return [[a, b, c], [a, c, d]]


@pytest.fixture
def picture(monkeypatch):
    def use(*quads):
        monkeypatch.setattr(M, "picture", lambda scene: np.array([t for q in quads for t in q], float))
    return use


def test_only_a_wall_with_a_picture_all_over_it_blocks_the_view(tmp_path, picture):
    behind_plaster, half_open, bare = wall(0, 0, 4, 0, 4), wall(10, 0, 4, 0, 4), wall(20, 0, 4, 0, 4)
    collision = collision_file(tmp_path, ("h0A", 0, behind_plaster + half_open + bare))
    picture(wall(.3, -1, 5, -1, 5), wall(10, -1, 5, -1, 2), wall(21, -1, 5, -1, 5))
    assert M.sight(b"", collision).tolist() == [True, True, False, False, False, False]


@pytest.mark.parametrize("flag", [F.COLL_PART_DOOR, F.COLL_PART_OBJECT, F.COLL_PART_BREAKABLE, F.COLL_PART_ZONE_ONLY,
                                  F.COLL_PART_NEIGHBOUR])
def test_what_moves_or_is_borrowed_never_blocks(tmp_path, picture, flag):
    collision = collision_file(tmp_path, ("h0A", flag, wall(0, 0, 4, 0, 4)))
    picture(wall(0, -1, 5, -1, 5))
    assert not M.sight(b"", collision).any()


def test_the_mask_names_its_collision(tmp_path, picture):
    collision = collision_file(tmp_path, ("h0A", 0, wall(0, 0, 4, 0, 4)))
    data = M.pack(np.array([True, False]), collision)
    assert M.HEADER.unpack_from(data) == (b"DSST", 1, F.FILE_HEADER.unpack_from(collision)[7], 2) and data[16:] == b"\1"


def runs(scene, data):
    """(chunk, triangles, box) of every run; the box in metres."""
    _, _, _, size, batches, count = K.HEADER.unpack_from(data)
    first = np.frombuffer(data, "<u4", batches + 1, K.HEADER.size)
    boxes = np.frombuffer(data, np.uint8, count * 6, K.HEADER.size + first.nbytes).reshape(-1, 6)
    c = F.read_container(scene, F.SCENE_MAGIC, F.SCENE_VERSION)
    cells, table = c.section("CELL", F.CELL), c.section("BTCH", F.BATCH)
    for ch in c.section("CHNK", F.CHUNK):
        lo, hi = np.array(ch[0:3]), np.array(ch[3:6])
        for b in [*range(ch[17], ch[17] + ch[18]), *range(ch[23], ch[23] + ch[24])]:
            _, vf, lod, voff, vcount, ioff, icount, *_ = table[b]
            blob = memoryview(scene)[cells[ch[16]][3 + lod]:][:cells[ch[16]][5 + lod]]
            half = F.VERTEX_STRIDE[vf] // 2
            q = np.frombuffer(blob, "<i2", vcount * half, voff).reshape(vcount, half)[:, :3]
            t = (q * np.array(ch[6:9]) + np.array(ch[9:12]))[np.frombuffer(blob, "<u2", icount, ioff)].reshape(-1, 3, 3)
            assert first[b + 1] - first[b] == -(-len(t) // size)
            for i, r in enumerate(range(first[b], first[b + 1])):
                yield ch, t[i * size:(i + 1) * size], lo + (hi - lo) * boxes[r].reshape(2, 3) / 255


@pytest.mark.parametrize("size", [2, 4, 64])
def test_every_run_lies_in_its_box(fixture_dir, monkeypatch, size):
    scene = (fixture_dir / "scene.dsm").read_bytes()
    monkeypatch.setattr(K, "RUNS", (size,))
    seen = 0
    for ch, triangles, box in runs(scene, K.table(scene)):
        step = (np.array(ch[3:6]) - np.array(ch[0:3])) / 255 + 1e-3
        points = triangles.reshape(-1, 3)
        assert (points >= box[0] - 1e-3).all() and (points <= box[1] + 1e-3).all()
        assert (points.min(0) <= box[0] + step).all() and (points.max(0) >= box[1] - step).all()
        seen += 1
    assert seen


def test_a_table_too_large_for_the_console_uses_longer_runs_or_none(fixture_dir, monkeypatch):
    scene = (fixture_dir / "scene.dsm").read_bytes()
    monkeypatch.setattr(K, "RUNS", (2, 64))
    small = len(K.table(scene))
    monkeypatch.setattr(K, "LARGEST", small - 1)
    assert K.HEADER.unpack_from(K.table(scene))[3] == 64
    monkeypatch.setattr(K, "LARGEST", 16)
    assert K.table(scene) is None

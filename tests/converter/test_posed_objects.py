"""Corpses with an item: skinned objects that never move are drawn in the pose of their default animation."""
import numpy as np
import pytest

from dsconv import posed_objects as P, treasure_visuals as T


@pytest.fixture(scope="module")
def corpse(game_dir):
    from soulstruct.containers import Binder
    entries = Binder.from_path(game_dir / "obj" / "o0500.objbnd.dcx").entries
    flver = next(e.data for e in entries if e.name.lower().endswith(".flver"))
    return flver, Binder.from_bytes(next(e.data for e in entries if e.name.lower().endswith(".anibnd")))


def test_a_corpse_lies_down_around_the_point_where_its_item_shines(corpse, game_dir):
    from dsconv.flver_reader import read_flver
    poses = P.PosedObjects(game_dir / "obj")
    lying = 0
    for clip in (10, 11, 20, 42, 50, 81):
        model = poses.get("o0500", clip)
        assert model.name == f"o0500@{clip}" and not model.skinned and poses.get("o0500", clip) is model
        points = np.concatenate([m.positions for m in model.meshes])
        size = np.ptp(points, axis=0)
        assert size.max() < 2.4 and (np.ptp(points, axis=0) > .1).all()          # a body, not an explosion
        lying += size[1] < 1.0
        shine = T.object_point(corpse[1], read_flver(corpse[0], from_bytes=True), clip, False)
        assert np.linalg.norm(points - shine, axis=1).min() < .45
        for m in model.meshes:                                                   # the skin does not turn inside out
            a, b, c = (m.positions[m.triangles[:, k]] for k in range(3))
            face = np.cross(b - a, c - a)
            agree = (face * m.normals[m.triangles].mean(1)).sum(1)
            assert abs(np.sign(agree[np.linalg.norm(face, axis=1) > 1e-6]).mean()) > .8
    assert lying >= 3


def test_the_bind_pose_stays_the_bind_pose(corpse):
    from dsconv.character import mat4
    from dsconv.flver_reader import read_flver
    flver = read_flver(corpse[0], from_bytes=True)
    before = [np.array(m.vertices["position"]) for m in flver.meshes]
    bind = {b.name: mat4(list(t), r[:, :], list(s))
            for b, (t, r, s) in zip(flver.bones, flver.get_bone_tree().get_bone_armature_space_transforms())}
    P.apply_pose(flver, bind)
    for m, old in zip(flver.meshes, before):
        assert np.abs(m.vertices["position"] - old).max() < 1e-4


def test_what_moves_or_has_no_clip_is_left_to_the_animated_objects(monkeypatch, game_dir):
    a, b = {"root": np.eye(4)}, {"root": np.eye(4) + .01}
    for poses, still in (([a], True), ([a, a], True), ([a, b], False), (None, False)):
        monkeypatch.setattr(P, "clip_poses", lambda *_: poses)
        assert (P.still_pose(None, 3) is not None) == still
    assert P.still_pose(None, -1) is None
    assert P.PosedObjects(game_dir / "obj").get("o0500", -1) is None

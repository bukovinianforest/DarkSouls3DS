from pathlib import Path

import pytest

from dsconv.cutscene_actor import (ActorBone, ActorFrame, ActorTrack, encode_tracks,
                                   export_actor_binder, validate_tracks)


def test_cut0030_hollow_export_is_source_bound_and_deterministic(game_dir):
    source = game_dir / "remo" / "scn180101.remobnd.dcx"
    a, report_a = export_actor_binder(source, only_cut=30)
    b, report_b = export_actor_binder(source, only_cut=30)
    assert a == b
    assert report_a == report_b
    assert validate_tracks(a) == {"actors": 1, "cuts": [30], "bytes": len(a)}
    assert report_a["entities"] == [1810105]
    assert report_a["roots"] == ["c2500_0004"]
    assert report_a["models"] == ["c2500"]
    assert report_a["samples"] == [66]
    assert report_a["bones"] == [51]


def test_actor_pose_keeps_root_and_armature_spaces_separate():
    bones = (ActorBone("Pelvis", "c2500_0004"), ActorBone("Spine", "Pelvis"))
    frame0 = ActorFrame(0.0, (1, 202, 3), (0, 0, 0, 1),
                        ((0, 0, 0, 0, 0, 0, 1, 1, 1, 1), (0, 0.12, 0, 0, 0, 0, 1, 1, 1, 1)))
    frame1 = ActorFrame(1 / 30, (2, 202, 3), (0, 0.1, 0, 0.9949874),
                        ((0, 0, 0, 0, 0, 0.1, 0.9949874, 1, 1, 1),
                         (0, 0.13, 0, 0, 0, 0.1, 0.9949874, 1, 1, 1)))
    track = ActorTrack(30, 1810105, 65, 66, "c2500_0004", "c2500", bones, (frame0, frame1))
    raw = encode_tracks([track])
    assert validate_tracks(raw)["cuts"] == [30]
    assert encode_tracks([track]) == raw
    player = ActorTrack(10, 0, 0, 1, "c0000_0000", "c0000",
                        (ActorBone("Pelvis", "c0000_0000"), ActorBone("Spine", "Pelvis")),
                        (frame0, frame1))
    player_raw = encode_tracks([player])
    assert validate_tracks(player_raw)["cuts"] == [10]
    invalid_zero = ActorTrack(10, 0, 0, 1, "c2500_0004", "c2500", bones, (frame0, frame1))
    with pytest.raises(ValueError, match="entity"):
        encode_tracks([invalid_zero])
    for corrupt in (raw[:-1], raw[:4] + b"BAD!" + raw[8:], raw[:40] + b"\xff" * 4 + raw[44:]):
        with pytest.raises(ValueError):
            validate_tracks(corrupt)


def test_actor_export_rejects_bad_bone_parent_and_nonfinite_pose():
    valid_root = (0, 0, 0, 1)
    frames = (ActorFrame(0.0, (0, 200, 0), valid_root,
                         ((0, 0, 0, *valid_root, 1, 1, 1),)),
              ActorFrame(1 / 30, (0, 200, 0), valid_root,
                         ((0, 0, 0, *valid_root, 1, 1, 1),)))
    bad_parent = ActorTrack(30, 1810105, 65, 66, "c2500_0004", "c2500",
                            (ActorBone("Pelvis", "Missing"),), frames)
    with pytest.raises(ValueError, match="parent"):
        encode_tracks([bad_parent])
    bad_frame = ActorFrame(0.0, (0, 200, 0), valid_root,
                           ((0, 0, 0, 0, 0, 0, 1, 1, 1, float("nan")),))
    bad_pose = ActorTrack(30, 1810105, 65, 66, "c2500_0004", "c2500",
                          (ActorBone("Pelvis", "c2500_0004"),), (bad_frame, frames[1]))
    with pytest.raises(ValueError, match="transform"):
        encode_tracks([bad_pose])

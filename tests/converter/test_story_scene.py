"""dsconv.story_scene on made-up parts, and on the two endings when the game is here."""
import math
import os
import re
import struct
from pathlib import Path
from types import SimpleNamespace as Obj

import numpy as np
import pytest

from dsconv import formats as F, story_scene as S


def pose(t=(0, 0, 0), q=(0, 0, 0, 1), s=(1, 1, 1)):
    return Obj(translation=t, rotation=Obj(x=q[0], y=q[1], z=q[2], w=q[3]), scale=s)


BONES = [("Root", -1, np.zeros(3), np.array([0, 0, 0, 1.0])), ("Neck", 0, np.array([1.0, 0, 0]), np.array([0, 0, 0, 1.0])),
         ("Hair", 1, np.array([.5, 0, 0]), np.array([0, 0, 0, 1.0]))]


def frames(count=5, stretch=lambda i: 1.0):
    """The root walks along x and rises; the neck goes away from it."""
    return [Obj(root_motion=pose((i, 0, 2)), bone_transforms={
        "Root": pose((0, i, 0)), "x_Neck": pose((1 + i, i, 3), s=(stretch(i), 1, 1))}) for i in range(count)]


def rows(row, data):
    size, stride = F.STORY_BONE.size, row[5]
    table = [F.STORY_BONE.unpack_from(data, b * size) for b in range(row[2])]
    roots = [struct.unpack_from("<3f4h", data, row[2] * size + 20 * f) for f in range(row[3])]
    at = row[2] * size + 20 * row[3]
    return table, roots, [data[at + f * stride:at + (f + 1) * stride] for f in range(row[3])]


def test_locals_marks_and_missing_bones():
    row, data, note = S.actor("x", "c9990", frames(), 2, BONES, 7)
    assert row[:4] == (b"c9990", 7, 3, 3) and row[4] == S.TICK_RATE / 2
    table, roots, moving = rows(row, data)
    assert len(data) == 3 * F.STORY_BONE.size + 3 * 20 + 3 * row[5]
    # z is turned over; the last source frame is always there.
    assert [r[:3] for r in roots] == [(0, 0, -2), (2, 0, -2), (4, 0, -2)]
    still = 0xFFFF
    assert [t[10:13] for t in table] == [(still, 0, still), (still, 12, still), (still, still, still)]
    # The neck in the space of its parent; the bone the scene does not have keeps the converted model's own place.
    assert struct.unpack_from("<3f", moving[2], 12) == pytest.approx((5, 0, -3))
    assert table[2][4:7] == pytest.approx((.5, 0, 0)) and note["absent"] == ["Hair"]


def test_stretch_is_apart_and_does_not_reach_the_children():
    row, data, _ = S.actor("x", "c9990", frames(stretch=lambda i: 1 + i), 2, BONES)
    table, _, moving = rows(row, data)
    grows = table[1][12]
    assert table[1][13] == 0                                # x alone: four bytes a row
    assert [struct.unpack_from("<f", m, grows)[0] for m in moving] == [1, 3, 5]
    assert table[2][4:8] == pytest.approx((.5, 0, 0, 1))


def test_scale_across_the_bone_is_kept_for_the_bones_that_need_it():
    wide = frames()
    for i, f in enumerate(wide):
        f.bone_transforms["x_Neck"].scale = (1, 1 + .5 * i, 1 - .1 * i)
    row, data, note = S.actor("x", "c9990", wide, 1, BONES)
    table, _, moving = rows(row, data)
    assert note["wide"] == 1 and table[1][13] == 1 and table[0][13] == 0 and table[2][13] == 0
    at = table[1][12]
    assert [v for m in moving for v in struct.unpack_from("<3f", m, at)] == pytest.approx([v for i in range(5) for v in (1, 1 + .5 * i, 1 - .1 * i)])
    # Constant and across the bone: in the table, no rows. The other bones are untouched.
    flat = frames()
    for f in flat:
        f.bone_transforms["x_Neck"].scale = (1, 2, 1)
    row, data, note = S.actor("x", "c9990", flat, 1, BONES)
    table, _, _ = rows(row, data)
    assert table[1][7:10] == pytest.approx((1, 2, 1)) and table[1][12] == 0xFFFF and table[1][13] == 0 and note["wide"] == 0
    assert table[0][7:10] == pytest.approx((1, 1, 1))


def test_refuses_what_it_cannot_show():
    with pytest.raises(ValueError, match="no bone"):
        S.actor("x", "c9990", [Obj(root_motion=pose(), bone_transforms={})] * 2, 1, BONES)


def test_a_part_that_stands_is_told_from_one_that_moves():
    still = [Obj(root_motion=pose((3, 0, 0)), bone_transforms={}) for _ in range(4)]
    _, _, note = S.actor("o1202", "o1202", still, 3)
    assert not note["root_moves"] and not note["bones_move"] and note["root_pose"][0] == 3
    swing = [Obj(root_motion=pose((3, 0, 0)), bone_transforms={"Line": pose((0, 0, 0), (0, 0, np.sin(.1 * i), np.cos(.1 * i)))}) for i in range(4)]
    assert S._bones_vary(swing) and not S._bones_vary(still)
    walk = [Obj(root_motion=pose((i, 0, 0)), bone_transforms={}) for i in range(4)]
    assert S.actor("o", "o", walk, 1)[2]["root_moves"]


def test_scenery_is_the_map_of_the_pieces():
    own = (14, 0)
    part = lambda kind, ab: (kind, [], "m2510B1", ab)
    assert S.scenery({"a": part("c", own)}, own)[0] == 0                     # no piece: where it is played
    assert S.scenery({"m1": part("m", own), "m2": part("m", (10, 1))}, own)[0] == 0   # some of its own: not elsewhere
    assert S.scenery({"m1": part("m", (10, 1)), "m2": part("m", (10, 1)), "m3": part("m", (15, 0))}, own)[0] == 1001
    assert S.scenery({"m1": part("m", (15, 1)), "o": part("o", own)}, own)[0] == 1501


def test_the_limits_are_the_runtimes():
    header = (Path(__file__).parents[2] / "src/gameplay/cutscene/story_scene.h").read_text()
    runtime = {k: int(v) for k, v in re.findall(r"\b(kMax\w+)=(\d+)u?", header)}
    assert (S.MAX_CUTS, S.MAX_ACTORS, S.MAX_MARKS, S.MAX_PROPS, S.MAX_BONES, S.MAX_MODELS) == tuple(
        runtime[k] for k in ("kMaxCuts", "kMaxActors", "kMaxMarks", "kMaxProps", "kMaxBones", "kMaxModels"))
    assert S.MAX_BYTES == runtime["kMaxBytes"] * 1024 * 1024 and F.STORY_VERSION == 2
    assert (F.STORY_HEADER.size, F.STORY_CUT.size, F.STORY_ACTOR.size, F.STORY_PROP.size, F.STORY_CUE.size, F.STORY_BONE.size) == (44, 40, 28, 52, 24, 48)


def test_every_single_player_scene_is_shown_in_one_map():
    listed = [s for scenes in S.SCENES.values() for s in scenes]
    assert len(listed) == len(set(listed)) and 120130 not in listed and 150010 not in listed
    for map_id, scenes in S.SCENES.items():       # a scene id is area, block, number: the map it is shown in
        assert all(map_id == f"m{s // 10000:02d}_{s // 100 % 100:02d}_00_00" for s in scenes), map_id
    assert len(listed) == 62 and {180000, 180001, 130120, 180040, 100250, 130021, 180041, 160050, 100105, 140015} <= set(listed)


def test_a_scene_between_two_maps_is_told_in_both():
    for scene, (lands, last, floor) in S.LANDS.items():
        begins = [m for m, scenes in S.SCENES.items() if scene in scenes]
        assert len(begins) == 1 and begins[0] != lands and last and floor[0] == 'h'
        assert scene in S.scenes_of(lands) and scene in S.scenes_of(begins[0]) and scene not in S.SCENES[lands]


def test_effect_keys_never_meet():
    for map_id in S.SCENES:
        scenes = S.scenes_of(map_id)
        assert len({s % 1000 for s in scenes}) == len(scenes), map_id       # the key holds the scene's last three digits
    keys = {S.effect_key(s, e, m) for s in S.SCENES["m18_00_00_00"] for e in range(41800, 41830) for m in S.MARKS}
    assert len(keys) == len(S.SCENES["m18_00_00_00"]) * 30 * len(S.MARKS) and all(k >> 31 for k in keys)


GAME = Path(os.environ.get("DS_SOURCE_ROOT", ""))


@pytest.mark.skipif(not (GAME / "remo").is_dir(), reason="needs the game's files (DS_SOURCE_ROOT)")
def test_the_two_endings():
    assert S.scene_sounds(GAME, "m18_00_00_00") and not S.scene_sounds(GAME, "m10_03_00_00")
    lit = S.scene_effects(GAME, "m18_00_00_00")
    assert lit and len({key for _, key in lit}) == len(lit)


def test_a_scene_of_one_building_is_turned_into_the_map():
    (x, y, z), turn = S.OWN_PLACE[170000]
    p = S._raw_turned(turn, (-92.2, -238.4, -262.9)) + (x, y, z)       # the door o7500, a little open in the first frame
    assert np.abs(p - (84.9, 134.6, 872.9)).max() < 4
    t, q = S.turned(90, (0., 0., -1.))                                   # raw (0, 0, 1) goes to raw (1, 0, 0)
    assert np.allclose(t, (1, 0, 0)) and np.allclose(abs(q[1]), math.sqrt(.5)) and np.allclose(abs(q[3]), math.sqrt(.5))

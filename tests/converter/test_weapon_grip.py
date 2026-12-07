"""DS1 right-part basis is independent of the current 1H/2H animation."""
from pathlib import Path
import os

import numpy as np
import pytest

from dsconv import character as C, formats as F, player as P


def test_physical_attachment_frame_not_inventory_slot():
    equipment = [dict(weapon=i, part=n, bone=b) for i, n, b in
                 [(202000, "sword", "R_Weapon"), (1452000, "shield", "L_Weapon"),
                  (1200000, "bow", "R_Weapon")]]
    rows = {202000: {"weaponCategory": 1}, 1452000: {"weaponCategory": 12},
            1200000: {"weaponCategory": 8}}
    attachments = [("sword", "R_Weapon"), ("shield", "L_Weapon"), ("bow", "L_Weapon")]
    result = P.held_part_rotations(attachments, equipment, rows)
    assert result == {"sword": ((-1, 0, 0), (0, -1, 0), (0, 0, 1)),
                      "shield": ((1, 0, 0), (0, -1, 0), (0, 0, -1))}
    assert attachments[-1] == ("bow", "L_Weapon") and equipment[-1]["bone"] == "R_Weapon"
    for rotation in result.values():
        r = np.asarray(rotation)
        assert np.array_equal(r.T @ r, np.eye(3)) and np.linalg.det(r) == 1


def test_reinforced_left_shield_uses_base_row():
    rotations = P.held_part_rotations([("shield", "L_Weapon")],
                                    [dict(weapon=1456005, part="shield")],
                                    {1456000: {"weaponCategory": 12}})
    assert rotations["shield"] == ((1, 0, 0), (0, -1, 0), (0, 0, -1))


def _pose(container, clip, frame=0):
    bones = container.section("BONE", F.CHAR_BONE)
    anim = next(a for a in container.section("ANIM", F.CHAR_ANIM) if a[0] == clip)
    tracks = container.section("INFO", F.CHAR_INFO)[0][2]
    offset = container.sections["KEYS"][0] + anim[6] + frame * tracks * F.ANIM_KEY.size
    models = []
    for bone in bones:
        if bone[1] >= 0:
            key = F.ANIM_KEY.unpack_from(container.data, offset + bone[1] * F.ANIM_KEY.size)
            q = np.asarray(key[:4], dtype=float) / 32767
            q /= np.linalg.norm(q)
            t = np.asarray(key[4:7]) * anim[5]
        else:
            t, q = bone[14:17], bone[17:21]
        local = C.mat4(t, C.quat_to_matrix(q), np.ones(3))
        models.append(local if bone[0] < 0 else models[bone[0]] @ local)
    return models


def test_converted_blade_follows_right_part_frame(game_dir):
    """Compare exported endpoints to the original FLVER, not a guessed visual angle."""
    from soulstruct.containers import Binder
    from soulstruct.flver import FLVER

    chars = os.environ.get("DS_PLAYER_CHARS")
    if not chars:
        pytest.skip("supply the immutable corrected player resource with DS_PLAYER_CHARS")
    c = F.read_container((Path(chars) / "c0000/c0000.dsa").read_bytes(), F.CHAR_MAGIC, F.CHAR_VERSION)
    bones = c.section("BONE", F.CHAR_BONE)
    part = Binder.from_path(game_dir / "parts/WP_A_0204.partsbnd.dcx")
    flver = FLVER.from_bytes(next(e.data for e in part.entries if e.name.lower().endswith("wp_a_0204.flver")))
    dummy = {d.reference_id: np.array(list(d.translate), dtype=float) for d in flver.dummies}
    rotation = np.diag([-1, -1, 1])
    volume = next(v for v in c.section("HITV", F.CHAR_HIT_VOLUME) if v[-1].split(b"\0")[0] == b"WP_A_0204")
    bone = bones[volume[0]]
    assert bone[-1].split(b"\0")[0] == b"R_Weapon"
    inverse = np.eye(4)
    inverse[:3] = np.asarray(bone[2:14]).reshape(3, 4)
    bind = np.linalg.inv(inverse)
    for ref, point in ((110, volume[2:5]), (100, volume[5:8])):
        expected = bind @ np.array([*(rotation @ dummy[ref] * [1, 1, -1]), 1])
        assert np.allclose(point, expected[:3], atol=2e-6)
    for clip in (0, 1, 200, 100000, 100200, 233000, 234000):
        model = _pose(c, clip)[volume[0]]
        hilt = (model @ inverse @ np.array([*volume[2:5], 1]))[:3]
        tip = (model @ inverse @ np.array([*volume[5:8], 1]))[:3]
        assert tip[1] > hilt[1]  # all selected source starting poses point up
        assert np.linalg.norm(tip - hilt) == pytest.approx(.67220785, abs=1e-5)


def test_visible_swords_use_same_frame_as_blade(game_dir):
    from soulstruct.containers import Binder
    from soulstruct.flver import FLVER

    chars = os.environ.get("DS_PLAYER_CHARS")
    if not chars:
        pytest.skip("supply the immutable corrected player resource with DS_PLAYER_CHARS")
    c = F.read_container((Path(chars) / "c0000/c0000.dsa").read_bytes(), F.CHAR_MAGIC, F.CHAR_VERSION)
    info = c.section("INFO", F.CHAR_INFO)[0]
    materials = c.section("MATL", F.MATERIAL)
    bones = c.section("BONE", F.CHAR_BONE)
    data = c.section("VDAT")[0]
    vertex = np.dtype([("pos", "<i2", 4), ("normal", "i1", 4),
                       ("bones", "u1", 4), ("weights", "u1", 4), ("uv", "<i2", 2)])
    for part, bit in (("WP_A_0204", 24), ("WP_A_0200", 26), ("WP_A_0201", 27)):
        binder = Binder.from_path(game_dir / f"parts/{part}.partsbnd.dcx")
        flver = FLVER.from_bytes(next(e.data for e in binder.entries if e.name.lower().endswith(part.lower() + ".flver")))
        source = np.concatenate([m.vertices["position"][:, :3] for m in flver.meshes]) * [-1, -1, -1]
        vertices = 0
        for batch in c.section("SBAT", F.SKIN_BATCH):
            if materials[batch[0]][7] != bit + 1:
                continue
            assert batch[1] == 1 and bones[batch[7]][-1].split(b"\0")[0] == b"R_Weapon"
            rec = np.frombuffer(data, dtype=vertex, count=batch[3], offset=batch[2])
            assert np.all(rec["weights"][:, 0] == 255) and np.all(rec["bones"][:, 0] == 0)
            position = rec["pos"][:, :3] * info[9:12] + info[12:15]
            inverse = np.asarray(bones[batch[7]][2:14]).reshape(3, 4)
            local = position @ inverse[:, :3].T + inverse[:, 3]
            distances = np.linalg.norm(local[:, None] - source[None, :], axis=2).min(axis=1)
            assert distances.max() < 6e-5  # only the existing int16 vertex quantization
            vertices += len(rec)
        assert vertices > 0

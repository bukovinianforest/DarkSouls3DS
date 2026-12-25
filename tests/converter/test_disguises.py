"""Chameleon's object per map: its model id, and the character file made of it."""
import pytest

from dsconv import disguises

MAPS = ("m10_00_00_00", "m10_01_00_00", "m10_02_00_00", "m11_00_00_00", "m12_00_00_00", "m12_01_00_00", "m13_00_00_00",
        "m13_01_00_00", "m13_02_00_00", "m14_00_00_00", "m14_01_00_00", "m15_00_00_00", "m15_01_00_00", "m16_00_00_00",
        "m17_00_00_00", "m18_00_00_00", "m18_01_00_00")


def test_model_ids():
    # effect 1001 + (area - 10) * 100 + block * 10 shows s0<3100 + (area - 10) * 10 + block>
    assert [disguises.model_id(m) for m in ("m10_00_00_00", "m10_02_00_00", "m12_01_00_00", "m18_01_00_00")] == [3100, 3102, 3121, 3181]
    assert disguises.model_id("m10_03_00_00") == 3101           # a zone of the upper town


def test_every_map_has_its_object(game_dir):
    assert all(disguises.source_model(game_dir, m) for m in MAPS)


def test_converted_object(game_dir, tmp_path):
    import convert as CONV
    from dsconv import formats as F
    tool = CONV.find_tex3ds()
    if tool is None:
        pytest.skip("tex3ds not available")
    assert disguises.main([str(game_dir), str(tmp_path), "m18_01_00_00", "--tex3ds", str(tool), "--cache", str(tmp_path / "cache")]) == 0
    data = F.read_character((tmp_path / "m18_01_00_00/disguise/disguise.dsa").read_bytes())
    assert len(data.section("BONE", F.CHAR_BONE)) <= 8 and len(data.section("ANIM", F.CHAR_ANIM)) == 1   # Actors::kDisguiseBones
    assert len(data.section("SBAT", F.SKIN_BATCH)) > 0

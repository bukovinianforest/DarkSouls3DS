from pathlib import Path

import pytest

from dsconv.cutscene_audio import SoundCue, encode_cues, export_cues, read_remo_cues, validate_cues
from dsconv.sound import _event_names


def sample_cues():
    return [SoundCue(10, 4, 180101100, 7.6, 7.7), SoundCue(30, 4, 180101999, 0.8667, 0.9667)]


def test_encode_validate_and_determinism():
    data = encode_cues(sample_cues())
    assert validate_cues(data) == {"cues": 2, "bytes": len(data), "cuts": [10, 30]}
    assert encode_cues(sample_cues()) == data


def test_invalid_order_and_crc_rejected():
    with pytest.raises(ValueError, match="unordered"):
        encode_cues(list(reversed(sample_cues())))
    data = bytearray(encode_cues(sample_cues()))
    data[-1] ^= 0x80
    with pytest.raises(ValueError, match="checksum"):
        validate_cues(bytes(data))


def test_cut_zero_cue_is_legal():
    cues = [SoundCue(0, 3, 110000154, 1.8333, 3.3333), SoundCue(20, 3, 110000155, 0.5, 0.6)]
    assert validate_cues(encode_cues(cues))["cuts"] == [0, 20]
    with pytest.raises(ValueError, match="invalid or unordered"):
        encode_cues([])        # a scene without a PlaySound event has no .dcs


def test_cutscene_player_sound_type_resolves_to_p_event_name():
    assert _event_names(4, 180101100, set(), 0) == [(0xFFFF, "p180101100")]


def test_original_source_has_expected_cutscene_cues_when_game_files_present():
    path = Path("content/Dark Souls Remastered/remo/scn180101.remobnd.dcx")
    if not path.is_file():
        pytest.skip("local Dark Souls Remastered files are not installed")
    data, report = export_cues(path)
    assert report["validation"]["cues"] == report["cues"]
    assert report["cuts"] == [10, 20, 24, 26, 30, 40, 50, 60]
    assert (4, 180101100) in {(cue.sound_type, cue.sound_id) for cue in read_remo_cues(path)}

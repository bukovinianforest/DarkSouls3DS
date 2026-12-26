import math
import struct
import zlib

import pytest

from dsconv.cutscene_camera import (_drop_inactive_invalid_fov, FOV, HEADER, TRACK, TRANSFORM, CameraTrack, encode_tracks,
                                    export_camera_binder, validate_camera_tracks)


def sample_track(track_id=10):
    return CameraTrack(track_id, 0, 10,
                       ((0, *([1.0] * 15)), (10, *([1.0] * 15))),
                       ((0, 1.0, 0.0, 0.0), (10, 1.2, 0.0, 0.0)))


def test_roundtrip_layout_and_counts():
    encoded = encode_tracks([sample_track(10), sample_track(20)])
    result = validate_camera_tracks(encoded)
    assert result == {"track_ids": [10, 20], "transform_keys": 4, "fov_keys": 4}
    assert encoded[:4] == b"DCC1"


@pytest.mark.parametrize("mutate, message", [
    (lambda b: b.__setitem__(0, ord("X")), "magic/version"),
    (lambda b: struct.pack_into("<H", b, 4, 77), "magic/version"),
    (lambda b: struct.pack_into("<I", b, 8, 999999), "header bounds"),
    (lambda b: struct.pack_into("<I", b, 12, 0xFFFFFFFF), "count exceeds"),
    (lambda b: b.__setitem__(-1, b[-1] ^ 0xFF), "checksum"),
])
def test_header_and_integrity_rejection(mutate, message):
    data = bytearray(encode_tracks([sample_track()]))
    mutate(data)
    with pytest.raises(ValueError, match=message):
        validate_camera_tracks(bytes(data))


def test_rejects_bad_track_ids_ranges_order_and_non_finite_values():
    with pytest.raises(ValueError, match="invalid camera track ID"):
        encode_tracks([sample_track(9999)])
    with pytest.raises(ValueError, match="ordered by ID"):
        encode_tracks([sample_track(20), sample_track(10)])
    with pytest.raises(ValueError, match="time range"):
        encode_tracks([CameraTrack(10, 4, 3, sample_track().transforms, ())])
    with pytest.raises(ValueError, match="unordered transform"):
        encode_tracks([CameraTrack(10, 0, 10, tuple(reversed(sample_track().transforms)), ())])
    bad = list(sample_track().transforms)
    bad[0] = (0, math.nan, *([0.0] * 14))
    with pytest.raises(ValueError, match="non-finite"):
        encode_tracks([CameraTrack(10, 0, 10, tuple(bad), ())])
    with pytest.raises(ValueError, match="invalid FOV"):
        encode_tracks([CameraTrack(10, 0, 10, sample_track().transforms, ((0, math.pi, 0.0, 0.0),))])


def test_rejects_out_of_bounds_arrays_and_overlaps():
    good = bytearray(encode_tracks([sample_track()]))
    # Corrupt the transform offset, then recompute CRC so the structural check is exercised.
    struct.pack_into("<I", good, HEADER.size + 20, len(good) - TRANSFORM.size + 1)
    struct.pack_into("<I", good, 16, zlib.crc32(good[HEADER.size:]) & 0xFFFFFFFF)
    with pytest.raises(ValueError, match="out of bounds"):
        validate_camera_tracks(bytes(good))

    good = bytearray(encode_tracks([sample_track()]))
    transform_offset = struct.unpack_from("<I", good, HEADER.size + 20)[0]
    fov_offset = struct.unpack_from("<I", good, HEADER.size + 24)[0]
    struct.pack_into("<I", good, HEADER.size + 24, transform_offset)
    struct.pack_into("<I", good, 16, zlib.crc32(good[HEADER.size:]) & 0xFFFFFFFF)
    with pytest.raises(ValueError, match="overlapping"):
        validate_camera_tracks(bytes(good))


def test_exports_original_cut_ids_without_world_transform(game_dir):
    source = game_dir / "remo" / "scn180101.remobnd.dcx"
    data, report = export_camera_binder(source)
    data_again, _ = export_camera_binder(source)
    assert data_again == data
    result = validate_camera_tracks(data)
    assert result["track_ids"] == [10, 20, 22, 24, 26, 30, 40, 50, 60]
    assert report["coordinate_space"] == "SIBCAM source; no global transform applied"
    assert report["tracks"] == 9 and result["transform_keys"] > 0
    assert [cut["cut_id"] for cut in report["source_timeline"]] == [10, 20, 22, 24, 26, 30, 40, 50, 60]
    assert all(cut["duration_match"] for cut in report["source_timeline"])
    assert abs(report["sequence_duration_seconds"] - 88.66667) < 0.01
    assert "c2500_0004" in next(cut for cut in report["source_timeline"] if cut["cut_id"] == 30)["hkx_root_names"]


def test_cut_zero_is_a_legal_track_id():
    data = encode_tracks([sample_track(0), sample_track(10)])
    assert validate_camera_tracks(data)["track_ids"] == [0, 10]


def test_inactive_invalid_fov_keys_before_the_clip_are_dropped_only_when_invalid():
    ok = ((0, 1.0, 0.0, 0.0), (10, 1.2, 0.0, 0.0))
    assert _drop_inactive_invalid_fov(ok, 5) == ok
    keys = ((-25, -0.05, 0.0, 0.0), (335, -0.4, 0.0, 0.0), (530, 0.35, 0.0, 0.0), (531, 0.4, 0.0, 0.0))
    assert _drop_inactive_invalid_fov(keys, 530) == keys[2:]
    # a negative key at or after the governing key stays and is still refused by the track validation
    bad = ((530, -0.1, 0.0, 0.0),)
    assert _drop_inactive_invalid_fov(bad, 530) == bad
    with pytest.raises(ValueError, match="invalid FOV"):
        encode_tracks([CameraTrack(10, 530, 600, sample_track().transforms, bad)])

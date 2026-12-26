"""Lossless-ish export of verified SIBCAM camera keys (source coordinate space only).

The export deliberately keeps SIBCAM cut-local timestamps and Euler transforms. It does not guess
the order/origin of cuts or transform their coordinates into the MSB/runtime world.
"""
from __future__ import annotations

import math
import re
import zlib
from dataclasses import dataclass
from pathlib import Path

from soulstruct.containers import Binder
from soulstruct.base.animations.sibcam import SIBCAM
from soulstruct.havok.fromsoft.darksouls1r.remobnd import RemoAnimationHKX, RemoTAE

from .formats import (CUTSCENE_CAMERA_FOV as FOV, CUTSCENE_CAMERA_HEADER as HEADER,
                      CUTSCENE_CAMERA_TRACK as TRACK, CUTSCENE_CAMERA_TRANSFORM as TRANSFORM,
                      CUTSCENE_CAMERA_MAGIC, CUTSCENE_CAMERA_VERSION)

MAGIC = CUTSCENE_CAMERA_MAGIC
VERSION = CUTSCENE_CAMERA_VERSION
MAX_TRACKS = 64
MAX_KEYS = 100_000
CUT_NAME = re.compile(r"(?:^|[/\\])cut(\d{4})[/\\].*\.sibcam$", re.IGNORECASE)


@dataclass(frozen=True)
class CameraTrack:
    track_id: int
    clip_start: int
    clip_end: int
    transforms: tuple[tuple, ...]
    fov_keys: tuple[tuple, ...]


def export_camera_binder(path: Path) -> tuple[bytes, dict]:
    binder = Binder.from_path(path)
    tracks = []
    source_timeline = []
    clip_starts = {int(SIBCAM.from_bytes(e.data).clip_start_t) for e in binder.entries if CUT_NAME.search(e.name)}
    tae_entry = next((entry for entry in binder.entries if entry.name.lower().endswith(".tae")), None)
    tae = RemoTAE.from_bytes(tae_entry.data) if tae_entry is not None else None
    for entry in binder.entries:
        match = CUT_NAME.search(entry.name)
        if not match:
            continue
        cut_id = int(match.group(1))
        if cut_id >= 9999:
            raise ValueError(f"invalid cut id in {entry.name!r}")
        sibcam = SIBCAM.from_bytes(entry.data)
        hkx_name = f"\\cut{cut_id:04d}\\hkxx64\\a{cut_id:04d}.hkx"
        hkx_entry = next((candidate for candidate in binder.entries if candidate.name.lower() == hkx_name.lower()), None)
        if hkx_entry is None:
            raise ValueError(f"cut {cut_id:04d} has no paired HKX animation")
        hkx = RemoAnimationHKX.from_bytes(hkx_entry.data)
        hkx_duration = float(hkx.animation_container.hkx_animation.duration)
        source_duration = float(sibcam.clip_end_t - sibcam.clip_start_t) / 30.0
        # The clip may be shorter than the paired HKX when the next cut of the timeline starts exactly where this clip
        # ends (170010 cut 0045: 65 vs 70 ticks, cut 0060: 120 vs 150 ticks; the next cut starts at the clip end and the
        # keys end there too): the following cut cuts it short. The clip is kept as is; duration_match says False.
        duration_match = math.isfinite(hkx_duration) and abs(source_duration - hkx_duration) <= 0.002
        cut_short = (math.isfinite(hkx_duration) and source_duration < hkx_duration
                     and int(sibcam.clip_end_t) in clip_starts)
        if not math.isfinite(hkx_duration) or not (duration_match or cut_short):
            raise ValueError(f"cut {cut_id:04d} SIBCAM active span {source_duration:.6f}s does not match "
                             f"HKX duration {hkx_duration:.6f}s")
        transform_records = []
        for key in sibcam.full_camera_animation:
            transform_records.append((
                int(key.t), *map(float, key.position), *map(float, key.position_diff_prev),
                *map(float, key.rotation), *map(float, key.rotation_diff_prev), *map(float, key.scale),
            ))
        fov_records = _drop_inactive_invalid_fov(tuple((int(k.fov_t), float(k.fov), float(k.tan_in), float(k.tan_out))
                                                       for k in sibcam.fov_keyframes), int(sibcam.clip_start_t))
        if not fov_records:                     # a lens that does not zoom: the header's own angle
            fov_records = ((int(sibcam.clip_start_t), float(sibcam.initial_fov), 0.0, 0.0),)
        tracks.append(CameraTrack(cut_id, int(sibcam.clip_start_t), int(sibcam.clip_end_t),
                                  tuple(transform_records), fov_records))
        tae_animation = tae.get_animation(cut_id) if tae is not None else None
        source_timeline.append({
            "cut_id": cut_id,
            "sequence_order": len(source_timeline),
            "sibcam_active_ticks": [int(sibcam.clip_start_t), int(sibcam.clip_end_t)],
            "sibcam_active_duration_seconds": source_duration,
            "hkx_duration_seconds": hkx_duration,
            "duration_match": duration_match,
            "hkx_root_names": sorted(hkx.get_root_bones_by_name()),
            "tae_event_count": len(tae_animation.events) if tae_animation else 0,
        })
    tracks.sort(key=lambda t: t.track_id)
    data = encode_tracks(tracks)
    return data, {"tracks": len(tracks), "cut_ids": [t.track_id for t in tracks],
                  "transform_keys": sum(len(t.transforms) for t in tracks),
                  "fov_keys": sum(len(t.fov_keys) for t in tracks),
                  "coordinate_space": "SIBCAM source; no global transform applied",
                  "sequence_order_source": "Soulstruct RemoBND defines cuts as continuous and stores them in cut-number order",
                  "sequence_duration_seconds": sum(cut["hkx_duration_seconds"] for cut in source_timeline),
                  "source_timeline": source_timeline}


def _drop_inactive_invalid_fov(keys: tuple[tuple, ...], clip_start: int) -> tuple[tuple, ...]:
    """Drop FOV keys that lie before the key governing the clip start and are not a valid FOV (180015 cuts 0050 and
    0080 carry negative leftovers at ticks -25..485 before their clip 530/790; the Hermite segment at the clip start
    only uses the last key at or before it and the next one). Tracks whose keys are all valid are returned unchanged."""
    if all(0.0 < k[1] < math.pi for k in keys):
        return keys
    governing = max((i for i, k in enumerate(keys) if k[0] <= clip_start), default=0)
    return keys[governing:]


def encode_tracks(tracks: list[CameraTrack] | tuple[CameraTrack, ...]) -> bytes:
    if not tracks:
        raise ValueError("camera track file must contain at least one track")
    if len(tracks) > MAX_TRACKS:
        raise ValueError("too many camera tracks")
    ordered = sorted(tracks, key=lambda t: t.track_id)
    if list(tracks) != ordered:
        raise ValueError("camera tracks must be ordered by ID")
    if len({t.track_id for t in tracks}) != len(tracks):
        raise ValueError("duplicate camera track ID")
    table_end = HEADER.size + TRACK.size * len(tracks)
    payload = bytearray()
    track_rows = []
    for t in tracks:
        _validate_track(t)
        transform_offset = table_end + len(payload) if t.transforms else 0
        for rec in t.transforms:
            payload += TRANSFORM.pack(*rec)
        fov_offset = table_end + len(payload) if t.fov_keys else 0
        for rec in t.fov_keys:
            payload += FOV.pack(*rec)
        track_rows.append(TRACK.pack(t.track_id, t.clip_start, t.clip_end, len(t.transforms), len(t.fov_keys),
                                     transform_offset, fov_offset, 0))
    file_size = table_end + len(payload)
    body = b"".join(track_rows) + payload
    header = HEADER.pack(MAGIC, VERSION, HEADER.size, file_size, len(tracks), zlib.crc32(body) & 0xFFFFFFFF, 0)
    result = header + body
    validate_camera_tracks(result)
    return result


def _validate_track(t: CameraTrack):
    if not 0 <= t.track_id <= 9998:
        raise ValueError(f"invalid camera track ID {t.track_id}")
    if t.clip_start > t.clip_end:
        raise ValueError(f"invalid time range for camera track {t.track_id}")
    if not t.transforms:
        raise ValueError(f"camera track {t.track_id} has no transform keys")
    if len(t.transforms) + len(t.fov_keys) > MAX_KEYS:
        raise ValueError(f"too many keys in camera track {t.track_id}")
    times = [int(r[0]) for r in t.transforms]
    if any(a > b for a, b in zip(times, times[1:])):
        raise ValueError(f"unordered transform keys in camera track {t.track_id}")
    fov_times = [int(r[0]) for r in t.fov_keys]
    if any(a > b for a, b in zip(fov_times, fov_times[1:])):
        raise ValueError(f"unordered FOV keys in camera track {t.track_id}")
    for rec in t.transforms:
        if len(rec) != 16 or not all(math.isfinite(float(x)) for x in rec[1:]):
            raise ValueError(f"non-finite or malformed transform in camera track {t.track_id}")
    for rec in t.fov_keys:
        if len(rec) != 4 or not all(math.isfinite(float(x)) for x in rec[1:]):
            raise ValueError(f"non-finite or malformed FOV key in camera track {t.track_id}")
        if not 0.0 < float(rec[1]) < math.pi:
            raise ValueError(f"invalid FOV in camera track {t.track_id}")


def validate_camera_tracks(data: bytes) -> dict:
    if len(data) < HEADER.size:
        raise ValueError("truncated camera track header")
    magic, version, header_size, file_size, count, crc, reserved = HEADER.unpack_from(data)
    if magic != MAGIC or version != VERSION:
        raise ValueError("camera track magic/version mismatch")
    if header_size != HEADER.size or file_size != len(data) or reserved != 0:
        raise ValueError("invalid camera track header bounds")
    if count > MAX_TRACKS:
        raise ValueError("camera track count exceeds limit")
    if count == 0:
        raise ValueError("camera track file has no tracks")
    table_end = HEADER.size + count * TRACK.size
    if table_end > len(data):
        raise ValueError("camera track table out of bounds")
    if zlib.crc32(data[HEADER.size:]) & 0xFFFFFFFF != crc:
        raise ValueError("camera track checksum mismatch")
    spans = []
    ids = []
    total_transform = total_fov = 0
    last_id = -1
    for i in range(count):
        track_id, start, end, n_transform, n_fov, transform_off, fov_off, flags = TRACK.unpack_from(
            data, HEADER.size + i * TRACK.size)
        if not 0 <= track_id <= 9998 or track_id <= last_id:
            raise ValueError("invalid or unordered camera track ID")
        last_id = track_id
        ids.append(track_id)
        if start > end or flags != 0 or n_transform == 0 or n_transform + n_fov > MAX_KEYS:
            raise ValueError(f"invalid camera track metadata for {track_id}")
        for offset, n, record, label in ((transform_off, n_transform, TRANSFORM, "transform"),
                                         (fov_off, n_fov, FOV, "FOV")):
            if n == 0:
                if offset != 0:
                    raise ValueError(f"empty {label} array has nonzero offset")
                continue
            size = n * record.size
            if offset < table_end or offset > len(data) or size > len(data) - offset:
                raise ValueError(f"{label} array out of bounds for track {track_id}")
            spans.append((offset, offset + size, track_id, label))
            prev = None
            for k in range(n):
                values = record.unpack_from(data, offset + k * record.size)
                if prev is not None and values[0] < prev:
                    raise ValueError(f"unordered {label} keys for track {track_id}")
                prev = values[0]
                floats = values[1:]
                if not all(math.isfinite(v) for v in floats):
                    raise ValueError(f"non-finite {label} value for track {track_id}")
                if label == "FOV" and not 0.0 < values[1] < math.pi:
                    raise ValueError(f"invalid FOV for track {track_id}")
        total_transform += n_transform
        total_fov += n_fov
    spans.sort()
    if any(a[1] > b[0] for a, b in zip(spans, spans[1:])):
        raise ValueError("overlapping camera track arrays")
    if spans and spans[-1][1] != len(data):
        raise ValueError("unexpected trailing bytes in camera track file")
    if not spans and table_end != len(data):
        raise ValueError("unexpected trailing bytes in empty camera track file")
    return {"track_ids": ids, "transform_keys": total_transform, "fov_keys": total_fov}

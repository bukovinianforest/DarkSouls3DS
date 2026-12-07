"""Export source REMO TAE PlaySound cues without interpreting other cutscene TAE payloads."""
from __future__ import annotations

import math
import struct
import zlib
from dataclasses import dataclass
from pathlib import Path

from soulstruct.containers import Binder
from soulstruct.havok.fromsoft.darksouls1r.remobnd import RemoTAE

from .formats import CUTSCENE_SOUND_MAGIC, CUTSCENE_SOUND_VERSION

MAGIC = CUTSCENE_SOUND_MAGIC
VERSION = CUTSCENE_SOUND_VERSION
HEADER = struct.Struct("<IHHIIII")
CUE = struct.Struct("<IHHIff")
MAX_CUES = 4096
MAX_BYTES = 256 * 1024


@dataclass(frozen=True)
class SoundCue:
    cut_id: int
    sound_type: int
    sound_id: int
    start: float
    end: float


def read_remo_cues(path: Path) -> tuple[SoundCue, ...]:
    binder = Binder.from_path(path)
    entry = next((e for e in binder.entries if e.name.lower().endswith(".tae")), None)
    if entry is None:
        raise ValueError("REMO binder has no TAE")
    tae = RemoTAE.from_bytes(entry.data)
    cues = []
    for animation in tae.animations:
        if animation.animation_id == 99999:
            continue  # terminal reset animation, not a camera cut
        for event in animation.events:
            if event.event_type != 128 or len(event.data) < 8:
                continue
            sound_type, sound_id = struct.unpack_from("<ii", event.data)
            if sound_type < 0 or sound_id < 0:
                continue
            if not math.isfinite(event.start_time) or not math.isfinite(event.end_time) or \
                    event.start_time < 0 or event.end_time < event.start_time:
                raise ValueError(f"invalid PlaySound time in cut {animation.animation_id}")
            cues.append(SoundCue(animation.animation_id, sound_type, sound_id,
                                 float(event.start_time), float(event.end_time)))
    cues.sort(key=lambda c: (c.cut_id, c.start, c.sound_type, c.sound_id))
    return tuple(cues)


def encode_cues(cues: tuple[SoundCue, ...] | list[SoundCue]) -> bytes:
    ordered = sorted(cues, key=lambda c: (c.cut_id, c.start, c.sound_type, c.sound_id))
    if list(cues) != ordered or not cues or len(cues) > MAX_CUES:
        raise ValueError("invalid or unordered REMO sound cues")
    payload = bytearray()
    previous = None
    for cue in cues:
        if not 1 <= cue.cut_id <= 9998 or cue.sound_type > 255 or cue.sound_id > 0xFFFFFFFF or \
                not math.isfinite(cue.start) or not math.isfinite(cue.end) or cue.start < 0 or cue.end < cue.start:
            raise ValueError("invalid REMO sound cue")
        key = (cue.cut_id, cue.start)
        if previous is not None and key < previous:
            raise ValueError("unordered REMO sound cue times")
        previous = key
        payload += CUE.pack(cue.cut_id, cue.sound_type, 0, cue.sound_id, cue.start, cue.end)
    size = HEADER.size + len(payload)
    if size > MAX_BYTES:
        raise ValueError("REMO sound cue file exceeds size limit")
    return HEADER.pack(MAGIC, VERSION, HEADER.size, size, len(cues), zlib.crc32(payload) & 0xFFFFFFFF, 0) + payload


def validate_cues(data: bytes) -> dict:
    if len(data) < HEADER.size or len(data) > MAX_BYTES:
        raise ValueError("truncated or oversized DCS file")
    magic, version, header_size, file_size, count, crc, reserved = HEADER.unpack_from(data)
    if magic != MAGIC or version != VERSION or header_size != HEADER.size or file_size != len(data) or reserved:
        raise ValueError("invalid DCS header")
    if count == 0 or count > MAX_CUES or HEADER.size + count * CUE.size != len(data):
        raise ValueError("invalid DCS cue count or bounds")
    payload = data[HEADER.size:]
    if zlib.crc32(payload) & 0xFFFFFFFF != crc:
        raise ValueError("DCS checksum mismatch")
    previous = None
    for i in range(count):
        cut, sound_type, pad, sound_id, start, end = CUE.unpack_from(payload, i * CUE.size)
        if cut < 1 or cut > 9998 or pad or not math.isfinite(start) or not math.isfinite(end) or start < 0 or end < start:
            raise ValueError("invalid DCS cue record")
        key = (cut, start)
        if previous is not None and key < previous:
            raise ValueError("unordered DCS cue records")
        previous = key
    return {"cues": count, "bytes": len(data), "cuts": sorted({CUE.unpack_from(payload, i * CUE.size)[0]
                                                                  for i in range(count)})}


def export_cues(path: Path) -> tuple[bytes, dict]:
    cues = read_remo_cues(path)
    data = encode_cues(cues)
    return data, {"cues": len(cues), "cuts": sorted({c.cut_id for c in cues}),
                  "types": sorted({c.sound_type for c in cues}),
                  "validation": validate_cues(data)}

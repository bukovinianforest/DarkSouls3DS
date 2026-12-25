"""Store the clips of character files (.dsa) as the runtime keeps them: without their constant tracks.

The runtime drops the tracks that do not move when it loads a character (src/engine/anim/character.cpp,
writeCompactClip). Doing it here instead saves the console the reading of the full rows and the work: a weapon pack
or a sleeping enemy loads about three times faster, and the files take less than half of the space.

It is the last step of a bundle (nothing here is lossy; `expand` gives the original keys back, and
formats.read_character does so for the tools that read a compacted file).

    python -m dsconv.compact_keys ROOT            rewrite every .dsa under ROOT in place
    python -m dsconv.compact_keys ROOT --out DIR  write the same tree of .dsa files to DIR
"""
from __future__ import annotations

import argparse
import json
import os
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np

from . import formats as F

CONSTANT = 0x8000  # a slot of a constant channel (kConstantKeySlot)


def _slot_bytes(tracks: int) -> int:
    return (4 * tracks + 7) & ~7


def pack_clip(rows: np.ndarray) -> tuple[bytes, int, int]:
    """(block, animated rotations, animated translations) of a clip's rows, int16 (frames, tracks, 8)."""
    frames, tracks = rows.shape[:2]
    rotation, translation = rows[:, :, :4], rows[:, :, 4:7]
    still_r = (rotation == rotation[:1]).all(axis=(0, 2))
    still_t = (translation == translation[:1]).all(axis=(0, 2))
    slots = np.zeros((2, tracks), np.uint16)
    for row, still in zip(slots, (still_r, still_t)):
        row[still] = CONSTANT | np.arange(int(still.sum()), dtype=np.uint16)
        row[~still] = np.arange(int((~still).sum()), dtype=np.uint16)
    head = slots.astype("<u2").tobytes().ljust(_slot_bytes(tracks), b"\0")
    parts = (rotation[0, still_r], rotation[:, ~still_r], translation[0, still_t], translation[:, ~still_t])
    return head + b"".join(p.astype("<i2").tobytes() for p in parts), int((~still_r).sum()), int((~still_t).sum())


def unpack_clip(block: bytes, frames: int, tracks: int, rot_animated: int, pos_animated: int) -> np.ndarray:
    slots = np.frombuffer(block, "<u2", 2 * tracks).reshape(2, tracks)
    values = np.frombuffer(block, "<i2", offset=_slot_bytes(tracks))
    rows = np.zeros((frames, tracks, 8), np.int16)
    at = 0
    for slot, animated, first, width in ((slots[0], rot_animated, 0, 4), (slots[1], pos_animated, 4, 3)):
        still = tracks - animated
        constants = values[at:at + still * width].reshape(still, width)
        at += still * width
        moving = values[at:at + frames * animated * width].reshape(frames, animated, width)
        at += frames * animated * width
        constant = (slot & CONSTANT) != 0
        index = slot & (CONSTANT - 1)
        rows[:, constant, first:first + width] = constants[index[constant]]
        rows[:, ~constant, first:first + width] = moving[:, index[~constant]]
    if at != len(values):
        raise F.FormatError("compact clip size")
    return rows


def _rebuild(container: F.Container, version: int, replaced: dict, dropped=()) -> bytes:
    writer = F.ContainerWriter(F.CHAR_MAGIC, version)
    for tag in container.sections:
        if tag not in dropped:
            writer.add_section(tag, *(replaced.get(tag) or container.section(tag)))
    for tag in replaced:
        if tag not in container.sections:
            writer.add_section(tag, *replaced[tag])
    return writer.build()


def _anims(records) -> tuple[bytes, int]:
    return b"".join(F.CHAR_ANIM.pack(*r) for r in records), len(records)


def compact(data: bytes) -> bytes:
    """The file with compact clips, or `data` itself when no clip gets smaller or it is compact already."""
    version = F.FILE_HEADER.unpack_from(data)[1]
    if version & F.CHAR_COMPACT_KEYS:
        return data
    source = F.read_character(data)
    tracks = source.section("INFO", F.CHAR_INFO)[0][2]
    records = [list(r) for r in source.section("ANIM", F.CHAR_ANIM)]
    keys = source.section("KEYS")[0]
    if not records or not keys or not tracks or tracks >= CONSTANT:
        return data
    out, channels, placed, smaller = bytearray(), [], {}, False
    for record in records:
        frames, flags, offset = record[1], record[2], record[6]
        if flags & F.ANIM_EXTERNAL:
            channels.append((0, 0))
            continue
        if (offset, frames) not in placed:
            size = frames * tracks * F.ANIM_KEY.size
            rows = np.frombuffer(keys, "<i2", size // 2, offset).reshape(frames, tracks, 8)
            block, rot, pos = pack_clip(rows)
            less = len(block) < size
            smaller |= less
            placed[offset, frames] = (len(out), F.ANIM_COMPACT if less else 0, (rot, pos) if less else (0, 0))
            out += block if less else keys[offset:offset + size]
            out += bytes(-len(out) % F.ANIM_KEY.size)
        record[6], flag, clip = placed[offset, frames]
        record[2] = flags | flag
        channels.append(clip)
    if not smaller:
        return data
    pairs = np.array(channels, "<u2").tobytes()
    return _rebuild(source, version | F.CHAR_COMPACT_KEYS, {
        "ANIM": _anims(records), "KEYS": (bytes(out), len(out) // F.ANIM_KEY.size), "CKYS": (pairs, len(channels))})


def expand(data: bytes) -> bytes:
    """The file with full rows again: the same keys, clip by clip, as before `compact`."""
    version = F.FILE_HEADER.unpack_from(data)[1]
    if not version & F.CHAR_COMPACT_KEYS:
        return data
    source = F.read_container(data, F.CHAR_MAGIC, version)
    tracks = source.section("INFO", F.CHAR_INFO)[0][2]
    records = [list(r) for r in source.section("ANIM", F.CHAR_ANIM)]
    channels = np.frombuffer(source.section("CKYS")[0], "<u2").reshape(-1, 2)
    keys = source.section("KEYS")[0]
    out, placed = bytearray(), {}
    for record, (rot, pos) in zip(records, channels.tolist(), strict=True):
        frames, flags, offset = record[1], record[2], record[6]
        if flags & F.ANIM_EXTERNAL:
            continue
        if (offset, frames) not in placed:
            placed[offset, frames] = len(out)
            if flags & F.ANIM_COMPACT:
                size = _slot_bytes(tracks) + 2 * (4 * (tracks - rot + frames * rot) + 3 * (tracks - pos + frames * pos))
                out += unpack_clip(keys[offset:offset + size], frames, tracks, rot, pos).astype("<i2").tobytes()
            else:
                out += keys[offset:offset + frames * tracks * F.ANIM_KEY.size]
        record[6], record[2] = placed[offset, frames], flags & ~F.ANIM_COMPACT
    return _rebuild(source, version & ~F.CHAR_COMPACT_KEYS, {
        "ANIM": _anims(records), "KEYS": (bytes(out), len(out) // F.ANIM_KEY.size)}, dropped=("CKYS",))


def _same(a: bytes, b: bytes) -> bool:
    """Every clip has the same keys in both files, and every other section is the same."""
    one, two = F.read_character(a), F.read_character(b)
    if one.version != two.version or list(one.sections) != list(two.sections):
        return False
    if any(one.section(t) != two.section(t) for t in one.sections if t not in ("ANIM", "KEYS")):
        return False
    tracks = one.section("INFO", F.CHAR_INFO)[0][2]
    x, y = one.section("KEYS")[0], two.section("KEYS")[0]
    for p, q in zip(one.section("ANIM", F.CHAR_ANIM), two.section("ANIM", F.CHAR_ANIM), strict=True):
        if p[:6] != q[:6] or p[7:] != q[7:]:
            return False
        if p[2] & F.ANIM_EXTERNAL:
            if p[6] != q[6]:
                return False
            continue
        size = p[1] * tracks * F.ANIM_KEY.size
        if x[p[6]:p[6] + size] != y[q[6]:q[6] + size]:
            return False
    return True


def _file(job: tuple[str, str]) -> tuple[int, int]:
    source, target = Path(job[0]), Path(job[1])
    data = source.read_bytes()
    packed = compact(data)
    if packed is not data and not _same(data, packed):
        raise F.FormatError(f"{source}: the compact clips do not give the original keys back")
    if packed is not data or source != target:
        target.parent.mkdir(parents=True, exist_ok=True)
        partial = target.with_name(target.name + ".part")
        partial.write_bytes(packed)
        os.replace(partial, target)  # a hard link of the old file elsewhere keeps its bytes
    return len(data), len(packed)


def compact_tree(root: Path, out: Path | None = None, jobs: int | None = None) -> dict:
    files = sorted(p for p in root.rglob("*.dsa") if p.is_file())
    work = [(str(p), str((out or root) / p.relative_to(root))) for p in files]
    with ProcessPoolExecutor(jobs) as pool:
        sizes = list(pool.map(_file, work, chunksize=4))
    return {"files": len(files), "bytes": [sum(s[0] for s in sizes), sum(s[1] for s in sizes)]}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("root", type=Path)
    parser.add_argument("--out", type=Path)
    parser.add_argument("--jobs", type=int)
    args = parser.parse_args()
    print(json.dumps(compact_tree(args.root, args.out, args.jobs)))


if __name__ == "__main__":
    main()

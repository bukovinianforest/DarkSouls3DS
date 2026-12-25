"""Bounds of small runs of triangles inside every draw batch: maps/<map>/clusters.dct.

A map piece is often tens of metres long and is drawn whole when any corner of its box is in view. With this table the runtime
draws only the runs of triangles in view (src/engine/scene/cluster_table.h). scene.dsm itself is not changed: a run is
RUNS consecutive triangles in the order they already have.

Run it after the last step that writes scene.dsm: the table names the scene it belongs to, and the runtime ignores one of
another scene.

    python -m dsconv.map_clusters --maps-dir <bundle>/maps [--map m10_00_00_00 ...]
"""
from __future__ import annotations

import argparse
import struct
from pathlib import Path

import numpy as np

from . import formats as F
from .map_seams import store

MAGIC, VERSION = b"DSCT", 1
HEADER = struct.Struct("<4s5I")  # magic, version, FileHeader.meta_crc32 of scene.dsm, triangles per run, batches, runs
RUNS = (64, 96, 128, 192, 256)  # triangles per run: the first that keeps the table within LARGEST
LARGEST = 256 * 1024  # bytes of the console's heap
MAX_RUNS = 4095  # of one batch (DrawItem's field)


def table(scene: bytes) -> bytes | None:
    """The file for a scene.dsm; None when even the longest runs need more than LARGEST."""
    c = F.read_container(scene, F.SCENE_MAGIC, F.SCENE_VERSION)
    cells, chunks, batches = c.section("CELL", F.CELL), c.section("CHNK", F.CHUNK), c.section("BTCH", F.BATCH)
    triangles = np.array([b[6] // 3 for b in batches], int)
    for run in RUNS:
        count = -(-triangles // run)
        if HEADER.size + (len(batches) + 1) * 4 + int(count.sum()) * 6 <= LARGEST and count.max(initial=0) <= MAX_RUNS:
            break
    else:
        return None
    first = np.concatenate([[0], np.cumsum(count)])
    bounds = np.zeros((first[-1], 6), np.uint8)
    for ch in chunks:
        lo, hi = np.array(ch[0:3], np.float32).astype(float), np.array(ch[3:6], np.float32).astype(float)
        size = np.maximum(hi - lo, 1e-9)
        cell = cells[ch[16]]
        for lod, begin, number in ((0, ch[17], ch[18]), (1, ch[23], ch[24])):
            blob = memoryview(scene)[cell[3 + lod]:cell[3 + lod] + cell[5 + lod]]
            for b in range(begin, begin + number):
                _, vf, at, voff, vcount, ioff, icount, *_ = batches[b]
                if at != lod:
                    raise ValueError(f"batch {b}: LOD {at} in the LOD {lod} range of its chunk")
                index = np.frombuffer(blob, "<u2", icount, ioff).astype(int)
                half = F.VERTEX_STRIDE[vf] // 2
                q = np.frombuffer(blob, "<i2", vcount * half, voff).reshape(vcount, half)[:, :3]
                p = (q * np.array(ch[6:9]) + np.array(ch[9:12]))[index].reshape(-1, 3, 3)
                starts = np.arange(0, len(p), run)
                low = (np.minimum.reduceat(p.min(1), starts) - lo) / size * 255
                high = (np.maximum.reduceat(p.max(1), starts) - lo) / size * 255
                bounds[first[b]:first[b + 1]] = np.concatenate(
                    [np.clip(np.floor(low), 0, 255), np.clip(np.ceil(high), 0, 255)], 1)
    crc = F.FILE_HEADER.unpack_from(scene, 0)[7]
    return HEADER.pack(MAGIC, VERSION, crc, run, len(batches), int(first[-1])) + first.astype("<u4").tobytes() + bounds.tobytes()


def main(argv=None) -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--maps-dir", type=Path, required=True)
    parser.add_argument("--map", nargs="*", help="only these maps (default: every folder with a scene.dsm)")
    args = parser.parse_args(argv)
    for folder in sorted(args.maps_dir.iterdir()):
        if not (folder / "scene.dsm").is_file() or (args.map and folder.name not in args.map):
            continue
        data = table((folder / "scene.dsm").read_bytes())
        if data is None:
            (folder / "clusters.dct").unlink(missing_ok=True)
            print(f"{folder.name}: no table, it would need more than {LARGEST // 1024} KiB")
            continue
        store(folder / "clusters.dct", data)
        run, _, runs = HEADER.unpack_from(data)[3:]
        print(f"{folder.name}: {runs} runs of {run} triangles, {len(data) // 1024} KiB")


if __name__ == "__main__":
    main()

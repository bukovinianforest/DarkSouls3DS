#!/usr/bin/env python3
"""Build collision.bvh next to an existing collision.dsc (the pipeline does this too):
    build_bvh.py assets/generated/low/sdmc/3ds/DarkSouls3DS/maps/m18_01_00_00 [--leaf 4]
"""
import argparse
import time
from pathlib import Path

from dsconv.bvh import write_bvh

ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument("map_dir", type=Path)
ap.add_argument("--leaf", type=int, default=4)
a = ap.parse_args()
t0 = time.time()
stats = write_bvh(a.map_dir / "collision.dsc", a.leaf)
print(f"collision.bvh: {stats['nodes']} nodes, depth {stats['depth']}, {stats['bytes'] // 1024} KiB ({time.time() - t0:.1f} s)")

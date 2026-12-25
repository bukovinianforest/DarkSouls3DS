"""convert.py with the cutout-texture and far-LOD rules production used for that map.

Commit a135a08 (2026-11-15) made map textures sampled by alpha-tested materials at least
Profile.cutout_min (64 px) on their longest side. Production converted the Undead Asylum and
Firelink before that commit and kept those smaller cutout textures. `--cutout-min N` runs the
map conversion with that profile field set to N.

Commit 991e798 (2026-11-22) gave meshes with UV seams an indexed far-LOD (LOD1) reduction in place of
the position-only (sloppy) one. Production's Asylum and Firelink scenes kept the earlier rule: their
last scene pass (the 2026-12-03 seam fix) converted both maps with geometry._has_uv_seams forced to
False. `--far-lod-without-uv-seams` repeats that, which keeps LOD1 at about a third (Asylum) and a half
(Firelink) of LOD0 instead of about 87 %; with the larger LOD1 the Asylum preload uses all linear memory
and the map is rejected. It also leaves out the later rule that keeps thin pieces in LOD1
(geometry.FAR_KEEPS_PIECES), for the same reason. Every other argument goes to convert.py unchanged.
"""
from __future__ import annotations

import argparse
import dataclasses
import sys


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0], add_help=False)
    parser.add_argument("--cutout-min", type=int, required=True)
    parser.add_argument("--far-lod-without-uv-seams", action="store_true")
    parser.add_argument("--quality", default="medium")
    own, rest = parser.parse_known_args(argv)
    from dsconv import geometry, profiles

    profiles.PROFILES[own.quality] = dataclasses.replace(profiles.get_profile(own.quality), cutout_min=own.cutout_min)
    if own.far_lod_without_uv_seams:
        geometry._has_uv_seams = lambda mesh: False
        geometry.FAR_KEEPS_PIECES = False
    import convert

    return convert.main([*rest, "--quality", own.quality])


if __name__ == "__main__":
    sys.exit(main())

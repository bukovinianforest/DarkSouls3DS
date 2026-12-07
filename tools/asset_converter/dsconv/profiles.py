"""Quality profiles for the Old 3DS target.

Texture sizes are derived from world-space texel density (pixels per metre) rather than a fixed
resolution; geometry is simplified to an absolute error in metres so large architecture keeps its
silhouette while flat, over-tessellated surfaces lose most of their triangles.
"""
from __future__ import annotations

from dataclasses import asdict, dataclass


@dataclass(frozen=True)
class Profile:
    name: str
    diffuse_px_per_m: float      # target texel density for diffuse textures
    diffuse_max: int             # hard cap per dimension
    diffuse_min: int
    lightmap_px_per_m: float
    lightmap_max: int
    lightmap_min: int
    mipmaps: bool
    etc1_quality: str            # tex3ds -q: low|medium|high
    simplify_error_m: float      # absolute geometric error for meshoptimizer (0 = keep original)
    simplify_min_ratio: float    # never drop below this fraction of the source triangles
    simplify_lock_border: bool   # keep mesh borders exact (no cracks) at the cost of less reduction
    cell_size_m: float           # streaming cell edge length (XZ)
    include_objects: bool
    lod1_error_m: float = 0.4    # far LOD geometric error
    lod1_distance_m: float = 24.0  # chunks farther than this (camera to bounds) draw LOD1
    cutout_min: int = 64         # longest side; preserve leaf/card silhouettes, bounded by diffuse_max

    def as_dict(self) -> dict:
        return asdict(self)


PROFILES = {
    "ultra_low": Profile("ultra_low", 12.0, 128, 16, 6.0, 64, 16, True, "medium", 0.12, 0.05, False, 16.0, True,
                         0.6, 16.0),
    "low": Profile("low", 24.0, 256, 16, 10.0, 128, 16, True, "medium", 0.06, 0.08, False, 16.0, True, 0.4, 24.0),
    "balanced": Profile("balanced", 40.0, 256, 32, 16.0, 256, 16, True, "medium", 0.03, 0.12, True, 16.0, True,
                        0.25, 32.0),
    "high": Profile("high", 96.0, 512, 32, 32.0, 512, 16, True, "high", 0.0, 1.0, True, 16.0, True, 0.12, 48.0),
}


def get_profile(name: str) -> Profile:
    try:
        return PROFILES[name]
    except KeyError:
        raise ValueError(f"unknown quality '{name}', choose from {', '.join(PROFILES)}") from None

"""Fit first-order spherical harmonics to the original diffuse environment cube maps (GI_EnvDif_*).

Dark Souls lights static geometry with lightmaps (direct light) plus an irradiance cube map chosen
by the environment event of the collision the player stands on. The cube map is reduced to
E(n) ~= a + b.n per colour channel (3 x vec4 uniforms), evaluated per vertex on the PICA200.

Known limitation: texture2ddecoder decodes BC6H to 8-bit, so HDR values above 1.0 are clipped
(about 20% of texels in m18). The fit is therefore biased low in the brightest directions.
"""
from __future__ import annotations

import logging
import re
from dataclasses import dataclass

import numpy as np
from soulstruct.containers import Binder, TPF

from .map_zones import base_map
from .textures import decode_bc6h_cubemap

_LOG = logging.getLogger(__name__)


@dataclass
class EnvSH:
    env_id: int
    name: str
    coeffs: np.ndarray      # (3, 4): rows R,G,B; xyz linear term (runtime space), w constant
    mean_rgb: np.ndarray


def _face_directions(size: int) -> list[np.ndarray]:
    """Texel directions for DirectX cube faces (+X,-X,+Y,-Y,+Z,-Z), game (left-handed) space."""
    c = (np.arange(size) + 0.5) / size * 2.0 - 1.0
    s, t = np.meshgrid(c, c)  # s: right, t: down
    one = np.ones_like(s)
    return [
        np.stack([one, -t, -s], -1), np.stack([-one, -t, s], -1),
        np.stack([s, one, t], -1), np.stack([s, -one, -t], -1),
        np.stack([s, -t, one], -1), np.stack([-s, -t, -one], -1),
    ]


def fit_l1(faces_bgra: list[np.ndarray]) -> tuple[np.ndarray, np.ndarray]:
    size = faces_bgra[0].shape[0]
    dirs, vals, weights = [], [], []
    for face, d in zip(faces_bgra, _face_directions(size)):
        rgb = face[..., [2, 1, 0]].astype(np.float64) / 255.0
        r2 = (d ** 2).sum(-1)
        weights.append((4.0 / size ** 2) / r2 ** 1.5)  # solid angle of each texel
        dirs.append(d / np.sqrt(r2)[..., None])
        vals.append(rgb)
    d = np.concatenate([x.reshape(-1, 3) for x in dirs])
    v = np.concatenate([x.reshape(-1, 3) for x in vals])
    w = np.concatenate([x.reshape(-1) for x in weights])
    w /= w.sum()
    mean = (v * w[:, None]).sum(0)
    lin = 3.0 * np.einsum("n,ni,nc->ci", w, d, v)  # (3 colours, 3 axes)
    lin[:, 2] *= -1.0  # mirror Z into runtime space
    return np.concatenate([lin, mean[:, None]], axis=1), mean


def load_env_lights(env_binder, map_id: str) -> dict[int, EnvSH]:
    """Return env_id -> SH for every GI_EnvDif_<map>_<id> texture in the area's GI_EnvM binder."""
    result: dict[int, EnvSH] = {}
    if env_binder is None:
        return result
    prefix = f"gi_envdif_{base_map(map_id)[:6]}_"   # e.g. gi_envdif_m18_01_
    binder = Binder.from_path(env_binder)
    for entry in binder.entries:
        for tex in TPF.from_bytes(entry.data).textures:
            stem = tex.stem.lower()
            if not stem.startswith(prefix):
                continue
            m = re.search(r"_(\d{4})$", stem)
            if not m:
                continue
            try:
                faces = decode_bc6h_cubemap(bytes(tex.data))
            except Exception as ex:  # keep converting; ambient falls back to the default env
                _LOG.warning("env map %s not decoded: %s", stem, ex)
                continue
            coeffs, mean = fit_l1(faces)
            result[int(m.group(1))] = EnvSH(int(m.group(1)), stem, coeffs, mean)
    return result


def runtime_coeffs(env: EnvSH, gain: float) -> np.ndarray:
    """Scale for the shader: x0.5 headroom for the combiner's x2 overbright stage."""
    return env.coeffs * gain * 0.5

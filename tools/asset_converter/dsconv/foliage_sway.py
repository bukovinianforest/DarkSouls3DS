"""Wind in plants.

DSR draws plants with vertex shaders of their own (material definitions M_2Foliage* and M_3Ivy* that carry g_WindSpeed,
g_WindStrength and g_WindVerticality). They shift a vertex in the space of its bone, before the bone and the placement:

    foliage   x += strength * u * cos p * cos 3p * cos 5p * cos 7p,   y += strength * verticality * u * (the same of p / 2)
    ivy       the same first length along (tangent.x, 0, tangent.z), and nothing upwards

(the sign is left out: the cosines take both). u is painted into the vertices: 0 at the foot of a blade, up to 1 at its
tip. p is speed * seconds plus an offset per place, which the port leaves out: one phase for the whole map.

The converter keeps per vertex how far it goes along one level axis per placed mesh, in the normal's free byte, and in the
material which axis that is. The runtime's engine/renderer/foliage_sway.h has the clock and the cosines.
"""
from __future__ import annotations

import math

import numpy as np

from . import formats as F

SPEED, STRENGTH, VERTICALITY = 0.3, 0.1, 0.4     # every material of the game that has them; also in foliage_sway.h


def moves(params: dict) -> bool:
    """Whether a material definition sways as the runtime can show it. Some M_3Ivy* have no wind at all."""
    if "g_WindStrength" not in params:
        return False
    return np.allclose([params.get(n, 0) for n in ("g_WindSpeed", "g_WindStrength", "g_WindVerticality")],
                       [SPEED, STRENGTH, VERTICALITY], rtol=0, atol=1e-6)


def _painted_wind(mesh) -> np.ndarray | None:
    """u: the first half of the second UV member of the vertex layout."""
    members = [t for t in mesh.vertex_arrays[0].layout.read_types if type(t).__name__ == "VertexUV"]
    if len(members) < 2:
        return None
    column = f"uv_{2 if members[0].format_enum.name == 'UVPair' else 1}"
    if column not in mesh.vertices.dtype.names:
        return None
    # A few vertices of the game hold up to +-32: junk, their neighbours are below 1.
    return np.clip(np.asarray(mesh.vertices[column], dtype=np.float64)[:, 0], -1.0, 1.0)


def bone_space_shift(mesh, mtd: str) -> tuple[np.ndarray, bool] | None:
    """(shift of every vertex in units of STRENGTH in the space of its bone, whether it also goes up and down) of a FLVER
    mesh with a plant's material; None when it has nothing painted."""
    ivy = "ivy" in mtd.lower()
    if not ivy and "foliage" not in mtd.lower():
        return None
    wind = _painted_wind(mesh)
    if wind is None or not wind.any():
        return None
    way = np.zeros((len(wind), 3))
    if not ivy:
        way[:, 0] = 1.0
    elif "tangent_0" in mesh.vertices.dtype.names:
        way[:, (0, 2)] = np.asarray(mesh.vertices["tangent_0"], dtype=np.float64)[:, (0, 2)]
    return way * wind[:, None], not ivy


def along_one_axis(shift: np.ndarray, vertical: bool) -> tuple[int, np.ndarray]:
    """(material word, amount per vertex in [-1, 1]) of a placed mesh's shifts in runtime space: the level axis most of
    the shifts follow, one of F.SWAY_AXES over half a turn, and how far each vertex goes along it."""
    level = shift[:, (0, 2)]
    spread = level.T @ level
    if spread.trace() < 1e-9:
        return 0, np.zeros(len(shift), np.float32)
    x, z = np.linalg.eigh(spread)[1][:, 1]
    axis = round(math.atan2(z, x) / math.pi * F.SWAY_AXES) % F.SWAY_AXES
    turn = axis * math.pi / F.SWAY_AXES
    amount = np.clip(level @ (math.cos(turn), math.sin(turn)), -1.0, 1.0).astype(np.float32)
    return F.SWAY_MOVES | (F.SWAY_VERTICAL if vertical else 0) | axis, amount

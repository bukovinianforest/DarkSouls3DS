"""Game -> runtime coordinate conversion.

Dark Souls uses a left-handed, Y-up space (metres) with clockwise front faces. The runtime uses a
right-handed, Y-up space (OpenGL/citro3d convention) with counter-clockwise front faces. Mirroring Z
converts both the handedness and the apparent winding, so triangle index order is kept as-is
(verified by tests/converter/test_coords.py: geometric normals agree with authored normals).

MSB part transforms are applied in game space first (T + R_xzy * (S * p), Soulstruct convention),
then the result is mirrored.
"""
from __future__ import annotations

import math

import numpy as np
from soulstruct.utilities.maths import Matrix3

MIRROR = np.array([1.0, 1.0, -1.0])


def msb_matrix(translate, rotate_deg, scale=(1.0, 1.0, 1.0)) -> tuple[np.ndarray, np.ndarray]:
    """Return (3x3 linear part incl. scale, translation) in game space."""
    r = np.array(Matrix3.from_euler_angles_deg(tuple(float(a) for a in rotate_deg))[:, :], dtype=np.float64)
    s = np.diag([float(v) for v in scale])
    return r @ s, np.array([float(v) for v in translate], dtype=np.float64)


def to_runtime_points(points: np.ndarray, linear: np.ndarray, translate: np.ndarray) -> np.ndarray:
    world = points.astype(np.float64) @ linear.T + translate
    return world * MIRROR


def to_runtime_normals(normals: np.ndarray, linear: np.ndarray) -> np.ndarray:
    # Inverse-transpose for non-uniform scale; MSB scales in DS1 are (almost always) uniform.
    inv_t = np.linalg.inv(linear).T
    n = normals.astype(np.float64) @ inv_t.T
    n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9)
    return n * MIRROR


def game_point_to_runtime(p) -> np.ndarray:
    return np.array([float(p[0]), float(p[1]), -float(p[2])])


def game_yaw_to_runtime(rotate_deg_y: float) -> float:
    """Yaw of an MSB entity (degrees about +Y, facing +Z in game space) as a runtime heading.

    Runtime heading 0 looks down -Z; a game entity with yaw 0 faces game +Z = runtime -Z.
    Mirroring flips the rotation direction.
    """
    return -math.radians(float(rotate_deg_y))

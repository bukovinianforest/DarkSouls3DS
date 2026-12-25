"""Reducing a model nailed together from planks (model_reduction.loose_pieces)."""
import numpy as np

from dsconv.model_reduction import loose_pieces
from dsconv.object_collision import _box


def test_planks_lose_their_edges_and_small_pieces_go():
    plank, beam, nail = (np.array(half) for half in ((1.5, 0.02, 0.15), (1.5, 0.15, 0.15), (0.1, 0.1, 0.1)))
    turn = np.array([[0.6, -0.8, 0.0], [0.8, 0.6, 0.0], [0.0, 0.0, 1.0]])       # planks lie at any angle
    points, tris, base = [], [], 0
    for k, half in enumerate((plank, beam, nail)):
        v, f = _box(half)
        points.append(v @ turn.T + [0, 5 * k, 0])
        tris.append(f + base)
        base += len(v)
    points, tris = np.concatenate(points), np.concatenate(tris)
    kept = loose_pieces(points, np.zeros(len(points), int), tris)
    of = [int(((kept[:, 0] >= 8 * k) & (kept[:, 0] < 8 * k + 8)).sum()) for k in range(3)]
    assert of == [4, 12, 0]

"""The pure steps that fit a boss model into the console (dsconv.model_reduction)."""
import numpy as np
import pytest
from dsconv import model_reduction as R


def axis_turn(axis, angle):
    q = np.zeros(4)
    q[axis], q[3] = np.sin(angle / 2), np.cos(angle / 2)
    return q


def test_local_and_places_are_inverse():
    rng, parent = np.random.default_rng(3), [-1, 0, 1, 1, -1]
    t = rng.normal(size=(5, 7, 3))
    q = rng.normal(size=(5, 7, 4))
    q /= np.linalg.norm(q, axis=2, keepdims=True)
    back_t, back_q = R.places(*R.local(t, q, parent), parent)
    assert np.allclose(back_t, t) and np.allclose(np.abs((back_q * q).sum(-1)), 1)


@pytest.mark.parametrize("turns, thinner", [(0.5, True), (20, False)], ids=["a slow swing", "a fast one keeps its frames"])
def test_keys_are_thinned_only_within_the_error(turns, thinner):
    frames, length = 61, 2.0
    t = np.zeros((frames, 2, 3))
    t[:, 1, 1] = 1
    q = np.zeros((frames, 2, 4))
    for i in range(frames):
        q[i, 0], q[i, 1] = axis_turn(2, np.sin(i / 60 * turns * 2 * np.pi)), axis_turn(0, 0)
    few_t, few_q, rate = R.thin(t, q, [-1, 0], 30.0, length, 0.02)
    assert (len(few_t) < frames) == thinner and rate == pytest.approx((len(few_t) - 1) / length)
    a, _ = R.places(*R.sample(few_t, few_q, np.linspace(0, len(few_t) - 1, frames)), [-1, 0])
    b, _ = R.places(t, q, [-1, 0])
    assert np.quantile(np.linalg.norm(a - b, axis=-1).max(0), 0.95) <= 0.02


def test_weights_of_joined_bones_add_up():
    bones, w = R.merge_weights(np.array([[4, 7, 4, 0], [1, 2, 3, 3]]), np.array([[.3, .4, .3, 0], [.95, .02, .03, 0]]))
    assert sorted(zip(bones[0][w[0] > 0], np.round(w[0][w[0] > 0], 6))) == [(4, .6), (7, .4)]
    assert w[1].max() == pytest.approx(1) and set(bones[1]) == {1}
    assert np.allclose(w.sum(1), 1)


def test_triangles_that_share_bones_come_together():
    # Two limbs of two bones each, their triangles alternating in the file.
    bones = np.array([[0, 1, 0, 0]] * 3 + [[2, 3, 0, 0]] * 3)
    weights = np.tile([.5, .5, 0, 0], (6, 1))
    tris = np.array([[0, 1, 2], [3, 4, 5]] * 4)
    order = R.palette_order(tris, bones, weights, 2)
    assert sorted(map(tuple, order)) == sorted(map(tuple, tris)) and (np.diff(order[:, 0]) != 0).sum() == 1


def test_spread_points_span_the_cloud():
    cloud = np.array([[x, 0, 0] for x in np.linspace(0, 1, 50)])
    few = R.spread_points(cloud, 3)
    assert len(few) == 3 and {0.0, 1.0} <= set(few[:, 0]) and R.spread_points(cloud[:2], 3) is not None

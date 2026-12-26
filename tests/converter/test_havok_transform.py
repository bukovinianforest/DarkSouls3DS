"""Bodies of a ragdoll: the stored transform is 3 x 4 numbers in 16 places."""
import numpy as np

from dsconv.combat_data import _hk_transform


def test_padding_of_a_transform_is_not_read():
    flat = [0, 1, 0, .699, -1, 0, 0, .012, 0, 0, 1, 7, 10, 20, 30, 1]
    matrix = _hk_transform(flat)
    assert matrix[3].tolist() == [0, 0, 0, 1]
    assert (matrix @ [1, 2, 3, 1]).tolist() == [8, 21, 33, 1]
    assert np.isclose(np.linalg.det(matrix), 1)

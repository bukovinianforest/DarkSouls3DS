import numpy as np
import pytest
from dsconv.character import quantize_skin_weights

def test_zero_first_influence_retains_rounding_remainder():
    weights=np.array([[0,.5,.5,0],[0,.333333333,.333333333,.333333334],[.25]*4])
    out=quantize_skin_weights(weights)
    assert (out.astype(int).sum(1)==255).all()
    assert (out[weights==0]==0).all()

def test_all_zero_slot_positions_and_random_normalized_rows():
    rng=np.random.default_rng(1022750)
    for slot in range(4):
        w=rng.random((1000,4));w[:,slot]=0;w/=w.sum(1,keepdims=True)
        out=quantize_skin_weights(w)
        assert (out.astype(int).sum(1)==255).all()
        assert (out[:,slot]==0).all()
        assert np.max(np.abs(out.astype(float)/255-w))<.007
        assert np.array_equal(out,quantize_skin_weights(w))

def test_invalid_inputs_rejected():
    for w in ([[0,0,0,0]], [[-1,1,1,0]], [[float('nan'),0,0,1]]):
        with pytest.raises(ValueError):quantize_skin_weights(np.array(w))

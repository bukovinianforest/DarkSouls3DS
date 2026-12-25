"""A fur the game blends keeps its cover as the cutout of a smaller picture."""
import numpy as np
from PIL import Image

from dsconv import textures as T


def picture(alpha):
    return np.dstack([np.full((*alpha.shape, 3), 120, np.uint8), alpha.astype(np.uint8)])


def drawn(image, size):
    return float((np.asarray(Image.fromarray(image[..., 3]).resize((size, size), Image.Resampling.BOX)) > 127).mean())


def test_fine_strands_do_not_go_bald():
    noise = np.random.default_rng(1).random((512, 512))
    fur = picture(np.where(noise < 0.35, 0, noise * 255 * 0.7))       # strands everywhere, none quite opaque
    assert drawn(fur, 64) < 0.05
    dense = T.dense_strands(fur, 64, 64)
    assert drawn(dense, 64) > 0.65 and drawn(dense, 16) > 0.65      # a layer draws at least the share with strands
    assert (dense[..., :3] == fur[..., :3]).all() and fur[..., 3].max() < 180   # the source stays as it was


def test_solid_cards_stay_as_they_are():
    card = np.zeros((256, 256))
    card[:, 40:200] = 255
    image = picture(card)
    assert T.dense_strands(image, 64, 64) is image

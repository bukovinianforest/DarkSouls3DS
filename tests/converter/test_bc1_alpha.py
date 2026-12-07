import struct
import numpy as np
import pytest
from dsconv.textures import decode_dds, image_has_alpha, TextureError

def dds(blocks, width=4, height=4, dx10=False):
    header = bytearray(148 if dx10 else 128)
    header[:4] = b'DDS '
    struct.pack_into('<I', header, 4, 124)
    struct.pack_into('<II', header, 12, height, width)
    struct.pack_into('<II', header, 76, 32, 4)
    header[84:88] = b'DX10' if dx10 else b'DXT1'
    if dx10:
        struct.pack_into('<5I', header, 128, 71, 3, 0, 1, 0)
    return bytes(header) + b''.join(struct.pack('<HHI', *b) for b in blocks)

@pytest.mark.parametrize('dx10', [False, True])
def test_bc1_punchthrough_comes_from_selectors_not_black_rgb(dx10):
    pixels, kind = decode_dds(dds([(0, 0, 3 << 2)], dx10=dx10))
    assert kind == 'BC1'
    assert pixels[0, 0, 3] == 255  # palette 0: opaque black
    assert pixels[0, 1, 3] == 0    # palette 3: source one-bit transparency
    assert np.count_nonzero(pixels[:, :, 3] == 0) == 1
    assert image_has_alpha(pixels)

def test_bc1_four_colour_selector_three_stays_opaque():
    pixels, _ = decode_dds(dds([(0xffff, 0, 0xffffffff)]))
    assert np.all(pixels[:, :, 3] == 255)
    assert not image_has_alpha(pixels)

def test_bc1_block_order_and_non_block_dimensions():
    pixels, _ = decode_dds(dds([(0, 0, 0xffffffff), (0, 0, 0),
                              (0, 0, 0), (0, 0, 0xffffffff)], 6, 5))
    assert pixels.shape == (5, 6, 4)
    assert np.all(pixels[:4, :4, 3] == 0)
    assert np.all(pixels[:4, 4:, 3] == 255)
    assert np.all(pixels[4:, :4, 3] == 255)
    assert np.all(pixels[4:, 4:, 3] == 0)

def test_truncated_bc1_is_rejected_before_native_decoder():
    with pytest.raises(TextureError, match='truncated BC1'):
        decode_dds(dds([(0, 0, 0)])[:-1])


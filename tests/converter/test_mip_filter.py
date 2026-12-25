"""tex3ds's sharp mip filter wraps a channel round where it overshoots; such a texture takes the plain filter."""
import os
import shutil
import sys
from pathlib import Path

import numpy as np
import pytest
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "asset_converter"))
from dsconv import textures as T  # noqa: E402

TEX3DS = shutil.which("tex3ds") or str(Path(os.environ.get("DEVKITPRO", "/opt/devkitpro")) / "tools" / "bin" / "tex3ds")


def test_untile_follows_the_console_order():
    # The first texel of a level is its top left one, the second its right neighbour, the third the one below.
    level = T.untile(np.arange(16 * 8), 16, 8)[..., 0]
    assert level.shape == (8, 16)
    assert (level[0, 0], level[0, 1], level[1, 0], level[1, 1], level[0, 8]) == (0, 1, 2, 3, 64)
    assert sorted(level.reshape(-1)) == list(range(16 * 8))


@pytest.mark.skipif(not Path(TEX3DS).exists(), reason="tex3ds not installed")
def test_a_wrapping_texture_takes_the_plain_filter(tmp_path):
    x = np.linspace(0, 255, 64)
    ramp = np.dstack([np.tile(x, (64, 1)), np.tile(x[:, None], (1, 64)), np.full((64, 64), 90.0), np.full((64, 64), 255.0)])
    blocks = np.random.default_rng(1).integers(0, 2, (16, 16, 1)).repeat(4, 0).repeat(4, 1) * 255.0
    blocks = np.dstack([blocks, blocks, blocks, np.full((64, 64), 255.0)])  # hard edges between black and white
    got = []
    for name, image in (("ramp", ramp), ("blocks", blocks)):
        img = Image.fromarray(np.rint(image).astype(np.uint8), "RGBA")
        png = tmp_path / f"{name}.png"
        img.save(png)
        got.append(T.mip_filter(Path(TEX3DS), png, img))
        assert not list(tmp_path.glob("*.t3x"))
    assert got == ["lanczos", "box"]

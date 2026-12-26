"""Moving textures: lava, waterfalls, sludge, clouds and shafts of light.

A material definition gives three speeds, g_TexScroll_0 to _2. The port draws one colour texture over a light map, so only the first
is kept, for the materials whose shader draws the texture once (the layered Snow and Water shaders mix three moving copies of it).
DarkSoulsRemastered.exe 7316a495... 0x291410 reads the four values; that they are turns of the texture a second, added to the
coordinates, is a reading of the data (a waterfall 0 -1, the flies of the painted world 0 2.02), not of the code.

A scene's material names its row of SPEEDS, plus one, in the high byte of Material.reserved. dsm_format.h has the same rows with v
turned over, as the runtime stores it (geometry.py), and engine/renderer/texture_flow.h has the clock.
"""
import numpy as np

from . import formats as F

LAYERED = ('snow', 'water')
# Thousandths of a turn a second, u then v as the game has them. Rows are only ever added at the end: scenes keep their number.
SPEEDS = (
    (-500, 1150), (-20, -15), (-10, -40), (-10, -7), (-10, -5), (0, -1700), (0, -1000), (0, -800), (0, -650),
    (0, -500), (0, -400), (0, -160), (0, -100), (0, -90), (0, -50), (0, -30), (0, -20), (0, -9), (0, 4), (0, 5),
    (0, 20), (0, 30), (0, 60), (0, 150), (0, 400), (0, 2020), (2, 0), (3, -300), (3, 1), (4, 0), (4, 1), (10, -10),
    (10, 10), (20, -9), (30, 0), (30, 20), (40, -10), (40, 0), (50, -30), (50, -20), (50, 150), (70, -50), (70, 0),
    (100, -50), (100, 0), (180, 110), (300, 300),
)


def moving(params: dict) -> tuple | None:
    """The speed of a definition's first texture in thousandths, None: it stands still or the runtime cannot show it."""
    if params.get('g_TexScrollType') != 1 or any(word in params.get('shader', '').lower() for word in LAYERED):
        return None
    speed = np.asarray(params.get('g_TexScroll_0', (0, 0)), dtype=np.float64) * 1000
    if speed.shape != (2,) or not np.isfinite(speed).all():
        return None
    speed = tuple(int(x) for x in np.rint(speed))
    return speed if any(speed) else None


def bits(params: dict) -> tuple[int, str]:
    """What Material.reserved gets, and a word for the report."""
    speed = moving(params)
    if speed is None:
        return 0, ''
    if speed not in SPEEDS:
        return 0, f'no row of texture_flow.SPEEDS for {speed}; the texture stands still'
    return (SPEEDS.index(speed) + 1) << F.FLOW_SHIFT, 'moving texture'

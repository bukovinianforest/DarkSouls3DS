"""Local source extraction and independent world-dummy transform controls."""
import math
import os
from pathlib import Path
import numpy as np
import pytest
from dsconv.gameplay.taurus_passage import extract, header

ROOT = Path(__file__).resolve().parents[2]
GAME = Path(os.environ.get('DS_SOURCE_ROOT', ROOT/'content/Dark Souls Remastered'))


@pytest.fixture(scope='module')
def source():
    if not (GAME/'DarkSoulsRemastered.exe').is_file():
        pytest.skip('requires owner local pinned original source')
    return extract(GAME)


def test_source_header_and_required_motion(source):
    assert header(source) == (ROOT/'src/gameplay/boss/taurus_passage_source.h').read_text()
    assert source['duration'] == 3 and source['root_samples'] == 91
    assert source['root_end'] == [0., 0., 2.1918649673461914, -0.]
    assert source['constants']['region_y'] == .25
    assert source['constants']['segment_distance'] == 1.5
    assert source['flags'][19] == source['flags'][27] == source['flags'][39]
    assert len(source['sources']) == 8


def test_region_basis_independent_rotation(source):
    a = math.radians(-10)
    # Source Y rotation, followed by runtime Z reflection, independently of coords.
    expected = [[math.cos(a), 0, math.sin(a)], [0, 1, 0], [math.sin(a), 0, -math.cos(a)]]
    np.testing.assert_allclose(np.array(source['basis']).reshape(3, 3), expected, atol=1e-12)
    assert source['minimum'] == [-.75, 0., -.75]
    assert source['maximum'] == [.75, 1., .75]
    a, b = np.array(source['line_a']), np.array(source['line_b'])
    assert a[1] == b[1]
    assert np.linalg.norm(a-b) == pytest.approx(1.448797, abs=1e-5)

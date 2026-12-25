from dataclasses import replace
import numpy as np
import pytest
from dsconv import formats as F
from dsconv import textures as T
from dsconv.profiles import get_profile
from dsconv.textures import choose_size


@pytest.mark.parametrize('kind', [F.TEX_DIFFUSE,F.TEX_LIGHTMAP])
def test_existing_opaque_and_lightmap_sizes_unchanged(kind):
    p=get_profile('low')
    assert choose_size(256,256,1,kind,p)==(16,16)
    if kind==F.TEX_LIGHTMAP:
        assert choose_size(256,256,1,kind,p,alpha_test=True)==(16,16)


@pytest.mark.parametrize('original,expected', [((256,256),(64,64)),
    ((512,256),(64,32)),((256,512),(32,64)),((32,32),(32,32)),((8,8),(8,8))])
def test_cutouts_keep_aspect_source_size_and_gpu_bounds(original,expected):
    assert choose_size(*original,1,F.TEX_DIFFUSE,get_profile('low'),alpha_test=True)==expected


def test_cutout_floor_is_bounded_and_does_not_reduce_density():
    p=get_profile('low')
    assert choose_size(256,256,200,F.TEX_DIFFUSE,p,alpha_test=True)==(256,256)
    p=replace(p,diffuse_max=32)
    assert choose_size(256,256,1,F.TEX_DIFFUSE,p,alpha_test=True)==(32,32)
    p=replace(p,cutout_min=0)
    assert choose_size(256,256,1,F.TEX_DIFFUSE,p,alpha_test=True)==(16,16)


def test_free_video_memory_goes_to_the_textures_seen_most(monkeypatch):
    """Twice the size first where a KB covers the most surface; never past the original, a texel per pixel or the map's sum."""
    def job(name, size, original, alpha=False, kind=F.TEX_DIFFUSE):
        return T.TextureJob(name, kind, *size, alpha, True, 'medium', np.zeros((original, original, 4), np.uint8))

    def run():
        jobs = [job('bark', (64, 64), 512), job('fern', (64, 64), 512, True), job('small', (64, 64), 64),
                job('nail', (64, 64), 512), job('near', (64, 64), 512), job('light', (128, 128), 512, kind=F.TEX_LIGHTMAP)]
        seen = {'bark': (20000., 1.5), 'fern': (3000., .9), 'small': (9000., 2.), 'nail': (1., 1.), 'near': (9000., .4)}
        changed = {j.name for j in T.sharpen(jobs, seen, get_profile('low'))}
        sizes = {j.name: (j.width, j.height) for j in jobs}
        assert changed == {n for n in seen if sizes[n] != (64, 64)} and sizes['light'] == (128, 128)
        return sizes, sum(T.t3x_gpu_bytes(j.width, j.height, F.GPU_ETC1A4 if j.has_alpha else F.GPU_ETC1,
                                          1 + (j.width // 8).bit_length() - 1) for j in jobs)
    sizes, total = run()
    assert sizes['bark'] == (256, 256) and sizes['fern'] == (128, 128)
    assert sizes['small'] == sizes['nail'] == sizes['near'] == (64, 64)
    monkeypatch.setattr(T, 'SHARP_TOTAL', total - 1)
    fewer, less = run()
    assert less < total and fewer['bark'] == (256, 256) and fewer['fern'] == (64, 64)

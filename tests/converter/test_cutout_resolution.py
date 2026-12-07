from dataclasses import replace
import pytest
from dsconv import formats as F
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

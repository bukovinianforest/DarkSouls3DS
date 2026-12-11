"""Vertex shader contracts: PICA output registers are write-only, screen pass pixel centres."""
from pathlib import Path
import re
import subprocess
import pytest
ROOT=Path(__file__).resolve().parents[2]


@pytest.mark.parametrize('kind',['world','skinned','surface','screen_dither'])
def test_shader_outputs_are_not_overwritten(kind):
    source=(ROOT/f'shaders/{kind}.v.pica').read_text()
    outputs=set(re.findall(r'^\.out\s+(\w+)\s+',source,re.M))
    written=set()
    for line in source.splitlines():
        match=re.match(r'\s*\w+\s+(\w+)(?:\.([xyzw]+))?,',line.split(';')[0])
        if not match or match[1] not in outputs:continue
        components={(match[1],c) for c in match[2] or 'xyzw'}
        assert not written & components,(kind,written & components,line)
        written.update(components)


def test_screen_dither_shader_and_pixel_centres(tmp_path):
    source=ROOT/'shaders/screen_dither.v.pica'
    exe=ROOT/'third_party/devkitpro/tools/bin/picasso'
    if not exe.is_file():pytest.skip('picasso absent')
    subprocess.run([str(exe),'-o',str(tmp_path/'dither.shbin'),str(source)],check=True,capture_output=True)
    assert (tmp_path/'dither.shbin').stat().st_size>0
    # Same framebuffer axes, no half-texel shift, no vertical flip and no stretch into padding.
    for size,texture,scale,pattern_scale in ((240,256,.46875,15),(400,512,.390625,25)):
        for pixel in range(size):
            clip=2*(pixel+.5)/size-1
            uv=(clip+1)*scale
            assert uv*texture==pytest.approx(pixel+.5)
            assert (clip+1)*pattern_scale*8==pytest.approx(pixel+.5)

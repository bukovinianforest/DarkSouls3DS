from pathlib import Path
import importlib.util
import re
import subprocess
import pytest
ROOT=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('psx_shader',ROOT/'tools/rendercheck/make_psx_shader.py')
module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)

@pytest.mark.parametrize('kind',['world','skinned'])
def test_generated_shader_contract_and_picasso(kind,tmp_path):
    original=(ROOT/f'shaders/{kind}.v.pica').read_text();skin=kind=='skinned'
    result=module.generate(original,skin)
    assert result==module.generate(original,skin)
    # PICA output components are write-only and must not be overwritten. The old
    # mov outpos.xyzw followed by mul outpos.xy produced native geometry spikes.
    position_writes=re.findall(r'^\s*\w+\s+outpos(?:\.[xyzw]+)?,',result,re.M)
    assert len(position_writes)==1 and position_writes[0].strip()=='mov outpos,'
    assert 'mov outpos, r8' in result and 'mul r8.xy' in result
    assert result.index('mul r8.xy') < result.index('mov outpos, r8')
    assert 'mul outpos.z' not in result and 'mul outpos.w' not in result
    assert result.index('cmp r8.wwww')<result.index('rcp r9.w')
    assert 'flr r9.xy' in result
    if skin:
        assert re.findall(r'^\.fvec.*$',result,re.M)==re.findall(r'^\.fvec.*$',original,re.M)
        # Full canonical skinning and lighting instructions stay in place.
        assert result[:result.index('; clip-space position')]==original[:original.index('; clip-space position')]
        assert result[result.index('mul r4.xy, uvScale'):]==original[original.index('mul r4.xy, uvScale'):]
    exe=ROOT/'third_party/devkitpro/tools/bin/picasso'
    if not exe.is_file():pytest.skip('picasso absent')
    source=tmp_path/f'{kind}.v.pica';source.write_text(result)
    subprocess.run([str(exe),'-o',str(tmp_path/f'{kind}.shbin'),str(source)],check=True,capture_output=True)
    assert (tmp_path/f'{kind}.shbin').stat().st_size>0

def test_generator_rejects_canonical_layout_change():
    with pytest.raises(ValueError):module.generate('.proc main\nend\n.end',False)


@pytest.mark.parametrize('kind',['world','skinned','surface','screen_dither','world_psx','skinned_psx'])
def test_shader_outputs_are_not_overwritten(kind):
    canonical=kind.removesuffix('_psx')
    source=(ROOT/f'shaders/{canonical}.v.pica').read_text()
    if kind.endswith('_psx'):source=module.generate(source,canonical=='skinned')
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

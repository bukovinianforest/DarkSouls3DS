"""Opt-in checks of the complete immutable Full bundle, not a replacement animation fixture.

DS_RENDER_ASSET_MAP=.../maps/m18_01_00_00
DS_RENDER_BASE_MAP=.../maps/m18_01_00_00
"""
import os
from pathlib import Path
import pytest
from dsconv import formats as F
from dsconv.validate import validate_character_bytes


@pytest.fixture(scope='module')
def asset_maps():
    if not os.environ.get('DS_RENDER_ASSET_MAP') or not os.environ.get('DS_RENDER_BASE_MAP'):
        pytest.skip('set DS_RENDER_ASSET_MAP and DS_RENDER_BASE_MAP for immutable bundle checks')
    paths=[Path(os.environ[k]) for k in ('DS_RENDER_ASSET_MAP','DS_RENDER_BASE_MAP')]
    assert all(p.is_dir() for p in paths)
    return paths


@pytest.mark.parametrize('model',['c0000','c2232'])
def test_character_material_update_preserves_accepted_data(asset_maps,model):
    newdir,olddir=[p/'chars'/model for p in asset_maps]
    data=(newdir/f'{model}.dsa').read_bytes()
    new=F.read_container(data,F.CHAR_MAGIC,F.CHAR_VERSION)
    old=F.read_container((olddir/f'{model}.dsa').read_bytes(),F.CHAR_MAGIC,F.CHAR_VERSION)
    assert new.sections.keys()==old.sections.keys()
    assert validate_character_bytes(data,newdir)['errors']==[]
    for tag in old.sections:
        if tag not in ('MATL','SBAT'):assert new.section(tag)==old.section(tag),tag
    for b,a in zip(old.section('SBAT',F.SKIN_BATCH),new.section('SBAT',F.SKIN_BATCH)):
        assert b[1:]==a[1:]  # geometry, index ranges, palette and UV scale
    before=old.section('MATL',F.MATERIAL);after=new.section('MATL',F.MATERIAL)
    assert len(after)>len(before)  # materials sharing textures but differing in gain must remain separate
    assert all(m[8]>=0 for m in after)
    assert any(m[8]==pytest.approx(.5) for m in after)
    assert any(m[8]==pytest.approx(.7) for m in after)
    if model=='c2232':assert any(m[8]==pytest.approx(1.1) for m in after)
    for texture in newdir.glob('*.t3x'):assert texture.read_bytes()==(olddir/texture.name).read_bytes()


@pytest.mark.parametrize('gain',[float('nan'),float('inf'),-1])
def test_converter_validation_rejects_invalid_character_gain(asset_maps,gain):
    root=asset_maps[0]/'chars/c0000'
    old=F.read_container((root/'c0000.dsa').read_bytes(),F.CHAR_MAGIC,F.CHAR_VERSION)
    mats=[list(m) for m in old.section('MATL',F.MATERIAL)];mats[0][8]=gain
    writer=F.ContainerWriter(F.CHAR_MAGIC,F.CHAR_VERSION)
    for tag in old.sections:
        payload,count=old.section(tag)
        if tag=='MATL':payload=b''.join(F.MATERIAL.pack(*m) for m in mats)
        writer.add_section(tag,payload,count)
    errors=validate_character_bytes(writer.build(),root)['errors']
    assert 'material 0: invalid character diffuse gain' in errors

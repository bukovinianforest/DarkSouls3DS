from pathlib import Path
import numpy as np
import pytest
from dsconv.psx_textures import quantize,decode_mip0,preserve_alpha,texture_payload
from dsconv import textures as T

def test_quantization_alpha_and_determinism():
    rng=np.random.default_rng(123);im=rng.integers(0,256,(32,32,4),dtype=np.uint8);before=im.copy()
    for depth in (12,15,24):
        for dither in (False,True):
            a=quantize(im,depth,dither)
            assert np.array_equal(a,quantize(im,depth,dither))
            assert np.array_equal(a[...,3],im[...,3]) and np.array_equal(im,before)
            if depth!=24:
                levels=(1<<(depth//3))-1
                allowed=np.floor(np.arange(levels+1)*255/levels+.5).astype(np.uint8)
                assert np.isin(a[...,:3],allowed).all()
            else:assert np.array_equal(a,im)

def test_bayer_is_stable_tile_and_small_error():
    im=np.full((16,16,4),119,np.uint8);im[...,3]=173
    a=quantize(im,15,True)
    assert np.array_equal(a[:4,:4],a[4:8,4:8])
    assert len(np.unique(a[...,0]))==2
    assert np.max(np.abs(a[...,:3].astype(int)-119))<=9
    assert (a[...,3]==173).all()

@pytest.mark.parametrize('data',[b'',b'12345',b'\x01\x00\x00\x0c\x00'+b'\0'*20])
def test_reject_malformed(data):
    with pytest.raises(ValueError):decode_mip0(data)

def test_real_encoder_orientation_alpha_and_metadata(tmp_path):
    exe=Path(__file__).resolve().parents[2]/'third_party/devkitpro/tools/bin/tex3ds'
    if not exe.is_file():pytest.skip('tex3ds not installed')
    im=np.zeros((32,32,4),np.uint8)
    im[:16,:,0]=240;im[16:,:,2]=240;im[...,1]=70
    im[...,3]=(np.indices((32,32))[0]%16)*17
    def encode(image,key,out):
        job=T.TextureJob('fixture',0,32,32,True,True,'medium',image,key)
        T.Tex3dsConverter(exe,tmp_path/'cache',1).convert_all([job],out)
        return (out/'fixture.t3x').read_bytes()
    raw=encode(im,'original',tmp_path/'source');decoded,h=decode_mip0(raw)
    assert h['mip_levels']>1
    assert np.array_equal(decoded[...,3],im[...,3])
    assert decoded[:16,:,0].mean()>decoded[:16,:,2].mean()+100
    assert decoded[16:,:,2].mean()>decoded[16:,:,0].mean()+100
    styled=quantize(decoded,15,True);raw2=encode(styled,'psx',tmp_path/'style')
    raw2=preserve_alpha(raw,raw2);got,h2=decode_mip0(raw2)
    assert h==h2 and len(raw2)==len(raw)
    assert np.array_equal(got[...,3],decoded[...,3])
    src,_,_=texture_payload(raw);dst,_,_=texture_payload(raw2)
    assert all(src[i:i+8]==dst[i:i+8] for i in range(0,len(src),16))
    assert got[:16,:,0].mean()>got[:16,:,2].mean()+100
    assert got[16:,:,2].mean()>got[16:,:,0].mean()+100
    with pytest.raises(ValueError):decode_mip0(raw2[:-1])

def test_bundle_isolated_and_deterministic(tmp_path):
    from dsconv import formats as F
    from dsconv.psx_textures import build_companions
    exe=Path(__file__).resolve().parents[2]/'third_party/devkitpro/tools/bin/tex3ds'
    if not exe.is_file():pytest.skip('tex3ds absent')
    source=tmp_path/'source';texdir=source/'maps/test/textures'
    im=np.full((16,16,4),120,np.uint8);im[...,3]=255
    job=T.TextureJob('stone',0,16,16,False,True,'medium',im,'bundle-fixture')
    T.Tex3dsConverter(exe,tmp_path/'cache',1).convert_all([job],texdir)
    w=F.ContainerWriter(F.SCENE_MAGIC,F.SCENE_VERSION)
    w.add_section('TEXT',F.TEXTURE_ENTRY.pack(b'stone',16,16,F.GPU_ETC1,2,0,F.TEX_DIFFUSE,160,0),1)
    (source/'maps/test/scene.dsm').write_bytes(w.build())
    (source/'ui').mkdir();(source/'ui/font.bin').write_bytes(b'unchanged font')
    old={p.relative_to(source):p.read_bytes() for p in source.rglob('*') if p.is_file()}
    a=tmp_path/'a';b=tmp_path/'b'
    report=build_companions(source,a,exe,tmp_path/'cache')
    assert len(report['records'])==4 and report['additional_gpu_bytes']==0
    build_companions(source,b,exe,tmp_path/'cache')
    assert {p.relative_to(a):p.read_bytes() for p in a.rglob('*') if p.is_file()}=={p.relative_to(b):p.read_bytes() for p in b.rglob('*') if p.is_file()}
    assert all((source/p).read_bytes()==data and (a/p).read_bytes()==data for p,data in old.items())
    with pytest.raises(ValueError):build_companions(source,source,exe,tmp_path/'cache')
    with pytest.raises(ValueError):build_companions(source,a,exe,tmp_path/'cache')
    with pytest.raises(ValueError):build_companions(source,tmp_path/'unsafe',exe,source/'cache')

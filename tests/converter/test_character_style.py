"""Optional PSX assets keep the accepted DSA skeleton/combat/animation contract."""
from pathlib import Path
from dataclasses import replace
import importlib.util

import numpy as np
import pytest

from dsconv import formats as F, textures as T
from dsconv.character_style import (VERTEX, PSX_MODELS, CharacterStyle, allocate_triangles,
                                    build_character_bundle, rebuild, simplify_character_bytes)
from dsconv.validate import validate_character_bytes

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / 'out/asset-bundles/asylum-psx-b43882a1cf6f946a/assets/DarkSouls3DS'
EXE = ROOT / 'third_party/devkitpro/tools/bin/tex3ds'


def fixture_dsa(n=18):
    y, x = np.mgrid[0:n, 0:n]
    p = np.column_stack((x.ravel(), y.ravel(), (x*y).ravel()/n))/n
    mn, mx = p.min(0), p.max(0)
    scale, offset = np.maximum((mx-mn)/65534, 1e-5), (mx+mn)/2
    v = np.zeros(len(p), VERTEX)
    v['pos'][:, :3] = np.rint((p-offset)/scale).astype(np.int16)
    v['nrm'][:, 2] = 127
    v['uv'] = np.column_stack((x.ravel(), y.ravel()))*256
    v['bi'][:, 1] = 3
    v['bw'][:, 0] = np.rint(x.ravel()/(n-1)*255).astype(np.uint8)
    v['bw'][:, 1] = 255-v['bw'][:, 0]
    tri = []
    for iy in range(n-1):
        for ix in range(n-1):
            a = iy*n+ix
            tri += [(a, a+1, a+n), (a+1, a+n+1, a+n)]
    idx = np.asarray(tri, '<u2').reshape(-1)
    blob = bytearray(v.tobytes());blob.extend(b'\0'*(F.align(len(blob),16)-len(blob)))
    vertex_bytes = len(blob);blob.extend(idx.tobytes())
    w = F.ContainerWriter(F.CHAR_MAGIC, F.CHAR_VERSION)
    w.add_section('INFO', F.CHAR_INFO.pack(b'c2500',2,0,*mn,*mx,*scale,*offset,2.0,vertex_bytes,0,0,0,0),1)
    bones = [F.CHAR_BONE.pack(i-1,-1,*np.eye(4)[:3].reshape(-1),0,0,0,0,0,0,1,f'b{i}'.encode()) for i in range(2)]
    w.add_section('BONE',b''.join(bones),2)
    w.add_section('TEXT',F.TEXTURE_ENTRY.pack(b'skin',256,128,F.GPU_ETC1A4,1,F.TEX_HAS_ALPHA,F.TEX_DIFFUSE,32768,0),1)
    w.add_section('MATL',F.MATERIAL.pack(0,F.NO_TEXTURE,F.NO_TEXTURE,F.MAT_LIT,F.BLEND_OPAQUE,1,F.PASS_OPAQUE,0,1,b'body'),1)
    w.add_section('SBAT',F.SKIN_BATCH.pack(0,2,0,len(v),vertex_bytes,len(idx),1/4096,*([0,1]+[0]*26)),1)
    w.add_section('VDAT',bytes(blob),1)
    for tag in ('ANIM','KEYS','EVNT','INST'):
        w.add_section(tag,b'',0)
    w.add_section('TEST',b'unknown optional section kept verbatim',1)
    raw=w.build()
    assert validate_character_bytes(raw)['errors']==[]
    return raw


def unpack(data):
    c=F.read_container(data,F.CHAR_MAGIC,F.CHAR_VERSION)
    blob=c.section('VDAT')[0]
    return c,[(b,np.frombuffer(blob,VERTEX,b[3],b[2]),np.frombuffer(blob,'<u2',b[5],b[4]).reshape(-1,3))
              for b in c.section('SBAT',F.SKIN_BATCH)]


def vertex_id(v,b):
    pairs=sorted((int(b[7+int(slot)//3]),int(weight)) for slot,weight in zip(v['bi'],v['bw']) if weight)
    # Duplicated influences on the same bone are not introduced by conversion.
    return tuple(v['pos'][:3]),tuple(pairs),tuple(float(x)*b[6] for x in v['uv'])


def check_contract(before,after,faceted=True):
    source,old=unpack(before);target,new=unpack(after)
    for tag in source.sections:
        if tag not in ('INFO','SBAT','VDAT'):
            assert source.section(tag)==target.section(tag),tag
    old_info=source.section('INFO',F.CHAR_INFO)[0];new_info=target.section('INFO',F.CHAR_INFO)[0]
    assert old_info[:16]==new_info[:16] and old_info[17:]==new_info[17:]
    by_material={}
    for b,v,idx in old:
        by_material.setdefault(b[0],set()).update(vertex_id(x,b) for x in v)
    for b,v,idx in new:
        assert idx.max()<len(v) and b[1]<=F.MAX_PALETTE
        assert all(vertex_id(x,b) in by_material[b[0]] for x in v)
        normals=v['nrm'][idx,:3]
        if faceted:
            assert np.array_equal(normals[:,0],normals[:,1])
            assert np.array_equal(normals[:,1],normals[:,2])
            assert np.allclose(np.linalg.norm(normals[:,0].astype(float)/127,axis=1),1,atol=.015)


def test_geometry_determinism_and_contract():
    raw=fixture_dsa();style=CharacterStyle(80,.15)
    output,stats=simplify_character_bytes(raw,style)
    assert simplify_character_bytes(raw,style)==(output,stats)
    assert stats['triangles']<stats['source_triangles']
    check_contract(raw,output)
    # The local ABI binding must not mutate another converter's library signature.
    from meshoptimizer._loader import lib
    assert lib.meshopt_simplifyWithAttributes.argtypes is None


def test_smooth_profile_and_one_triangle():
    raw=fixture_dsa(2)
    output,stats=simplify_character_bytes(raw,CharacterStyle(1,.1,faceted=False))
    assert validate_character_bytes(output)['errors']==[]
    assert stats['triangles']>=1


@pytest.mark.parametrize('counts,target',[([2,10,100],35),([1,1],1),([3,4],99)])
def test_budget_deterministic(counts,target):
    a=allocate_triangles(counts,target)
    assert a==allocate_triangles(counts,target)
    assert all(1<=x<=y for x,y in zip(a,counts))
    assert sum(a)==min(sum(counts),max(target,len(counts)))


@pytest.mark.parametrize('style',[CharacterStyle(0,.1),CharacterStyle(10,float('nan')),
                               CharacterStyle(10,float('inf')),CharacterStyle(10,.1,skin_weight=-1)])
def test_bad_profile(style):
    with pytest.raises(ValueError):simplify_character_bytes(fixture_dsa(),style)


@pytest.mark.parametrize('cut',[0,8,30,-5])
def test_bad_input(cut):
    with pytest.raises(ValueError):simplify_character_bytes(fixture_dsa()[:cut],PSX_MODELS['c2500'])


def test_nonfinite_metadata_rejected():
    raw=fixture_dsa();c=F.read_container(raw,F.CHAR_MAGIC,F.CHAR_VERSION)
    info=list(c.section('INFO',F.CHAR_INFO)[0]);info[9]=float('nan')
    with pytest.raises(ValueError):simplify_character_bytes(rebuild(c,{'INFO':(F.CHAR_INFO.pack(*info),1)}),PSX_MODELS['c2500'])


def test_finite_metadata_cannot_overflow_native_simplifier():
    raw=fixture_dsa();c=F.read_container(raw,F.CHAR_MAGIC,F.CHAR_VERSION)
    info=list(c.section('INFO',F.CHAR_INFO)[0]);info[9]=1e35
    with pytest.raises(ValueError,match='float32'):
        simplify_character_bytes(rebuild(c,{'INFO':(F.CHAR_INFO.pack(*info),1)}),PSX_MODELS['c2500'])


@pytest.mark.parametrize('model,limit',[('c0000',3000),('c2500',1200),('c2232',6500)])
def test_real_models(model,limit):
    p=SOURCE/f'maps/m18_01_00_00/chars/{model}/{model}.dsa'
    if not p.exists():pytest.skip('isolated source bundle absent')
    raw=p.read_bytes();after,stats=simplify_character_bytes(raw,PSX_MODELS[model])
    assert after==simplify_character_bytes(raw,PSX_MODELS[model])[0]
    assert 0<stats['triangles']<=limit
    assert stats['geometry_bytes']<stats['source_geometry_bytes']
    check_contract(raw,after,PSX_MODELS[model].faceted)


@pytest.mark.parametrize('model,clip',[('c0000',0),('c0000',233000),('c2500',0),('c2500',3001),('c2232',0),('c2232',3000)])
def test_real_posed_silhouette(tmp_path,model,clip):
    """Reject the thin-limb loss the original count-only test did not detect."""
    p=SOURCE/f'maps/m18_01_00_00/chars/{model}/{model}.dsa'
    pose=ROOT/f'out/psx-character-audit/poses/{model}-{clip}.bin'
    if not p.exists() or not pose.exists():pytest.skip('real assets / native-evaluator pose matrices absent')
    spec=importlib.util.spec_from_file_location('character_preview',ROOT/'tools/rendercheck/preview_character_style.py')
    preview=importlib.util.module_from_spec(spec);spec.loader.exec_module(preview)
    # Geometry-only comparison using identical textures and exact native skin matrices.
    target=tmp_path/f'{model}.dsa'
    target.write_bytes(simplify_character_bytes(p.read_bytes(),PSX_MODELS[model])[0])
    for f in p.parent.iterdir():
        if f.suffix=='.t3x':(tmp_path/f.name).symlink_to(f.resolve())
    before=preview.load(p,pose,'');after=preview.load(target,pose,'')
    points=np.concatenate([m[0] for m in before]);mn,mx=points.min(0),points.max(0)
    center=(mn+mx)/2;extent=max(mx[1]-mn[1],np.linalg.norm((mx-mn)[[0,2]]))*1.12
    _,original=preview.render(before,center,extent,clip!=0,return_mask=True)
    _,simplified=preview.render(after,center,extent,clip!=0,return_mask=True)
    coverage=(original&simplified).sum()/original.sum()
    assert coverage>=.90,coverage
    if model=='c2500' and clip==0:
        # Regression reproduction: animation and buffers were valid, but aggressive
        # geometry tolerance collapsed the arms/legs. This must not be accepted.
        target.write_bytes(simplify_character_bytes(p.read_bytes(),replace(PSX_MODELS[model],error=.16,normal_weight=.15))[0])
        aggressive=preview.load(target,pose,'')
        _,broken=preview.render(aggressive,center,extent,return_mask=True)
        assert (original&broken).sum()/original.sum()<.90


def test_bundle_textures_isolation_determinism(tmp_path,monkeypatch):
    if not EXE.is_file():pytest.skip('tex3ds absent')
    import dsconv.character_style as CS
    src=tmp_path/'src';dest=src/'maps/test/chars/c2500';dest.mkdir(parents=True)
    (dest/'c2500.dsa').write_bytes(fixture_dsa())
    rgba=np.zeros((128,256,4),np.uint8);rgba[:64,:,0]=240;rgba[64:,:,2]=240;rgba[...,3]=255;rgba[:,:32,3]=0
    job=T.TextureJob('skin',F.TEX_DIFFUSE,256,128,True,False,'medium',rgba,'character-fixture')
    T.Tex3dsConverter(EXE,tmp_path/'cache',1).convert_all([job],dest)
    (src/'other.bin').write_bytes(b'unchanged gameplay')
    before={p.relative_to(src):p.read_bytes() for p in src.rglob('*') if p.is_file()}
    monkeypatch.setitem(CS.PSX_MODELS,'c2500',replace(PSX_MODELS['c2500'],texture_max=64))
    reports=[]
    for name in ('one','two'):
        out=tmp_path/name
        report=build_character_bundle(src,out,EXE,tmp_path/'cache',('c2500',))
        reports.append(report)
        c=F.read_container((out/'maps/test/chars/c2500/c2500.dsa').read_bytes(),F.CHAR_MAGIC,F.CHAR_VERSION)
        assert c.section('TEXT',F.TEXTURE_ENTRY)[0][1:3]==(64,32)
        from dsconv.psx_textures import decode_mip0
        for variant in ('','psx15','psx15d','psx12','psx12d'):
            image,h=decode_mip0((out/'maps/test/chars/c2500'/variant/'skin.t3x').read_bytes())
            assert image.shape==(32,64,4)
            assert image[:16,:,0].mean()>image[:16,:,2].mean()+100
            assert image[16:,:,2].mean()>image[16:,:,0].mean()+100
            assert image[:,:6,3].max()<20
        assert (out/'other.bin').read_bytes()==b'unchanged gameplay'
        with pytest.raises(ValueError):build_character_bundle(src,out,EXE,tmp_path/'cache',('c2500',))
    assert reports[0]==reports[1]
    assert before=={p.relative_to(src):p.read_bytes() for p in src.rglob('*') if p.is_file()}
    for bad in (src,src/'inside'):
        with pytest.raises(ValueError):build_character_bundle(src,bad,EXE,tmp_path/'cache')


@pytest.mark.parametrize('models',[(),('c9999',),('c0000','c0000')])
def test_reject_unsupported_models(tmp_path,models):
    with pytest.raises(ValueError):build_character_bundle(tmp_path/'src',tmp_path/'out',EXE,tmp_path/'cache',models)

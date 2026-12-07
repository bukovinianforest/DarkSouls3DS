"""Conservative world style: streamed layout, surface continuity and gameplay identity."""
from pathlib import Path
from dataclasses import replace
import importlib.util
import numpy as np
import pytest

from dsconv import formats as F, geometry as G, textures as T
from dsconv.pipeline import write_scene
from dsconv.world_style import (WorldStyle, simplify_scene_bytes, rewrite_scene, vertex_dtype,
                               build_scene_bundle, component_extrema_locks)
from dsconv.validate import validate_scene_bytes
from test_geometry import _grid_mesh

ROOT=Path(__file__).resolve().parents[2]
MAP=ROOT/'out/asset-bundles/asylum-psx-b43882a1cf6f946a/assets/DarkSouls3DS/maps/m18_01_00_00'


def fixture_scene(tmp_path,category=F.CAT_MAP_PIECE,entity=-1,blend=F.BLEND_OPAQUE,vf=F.VF_LIGHTMAP):
    mesh=_grid_mesh(18,vf=vf);mesh.category=category;mesh.visibility_owner=0
    cells=G.build_cells([mesh],1000)
    textures=[T.TextureResult('wall','wall',128,128,F.GPU_ETC1,1,False,F.TEX_DIFFUSE,8192,False),
              T.TextureResult('lm','lm',64,64,F.GPU_ETC1,1,False,F.TEX_LIGHTMAP,2048,False)]
    material=(0,1,0 if vf==F.VF_BLEND2 else F.NO_TEXTURE,
              F.MAT_LIGHTMAP_BLEND2 if vf==F.VF_BLEND2 else F.MAT_LIGHTMAP,blend,0,F.PASS_OPAQUE,1.,'stone')
    path=tmp_path/'scene.dsm'
    write_scene(path,'test','low',cells,[material],textures,[0],[np.zeros((3,4))],
                [('floor',category,(0,0,0),(0,0,0),entity)],[],None,1000,len(mesh.triangles))
    assert validate_scene_bytes(path.read_bytes())['errors']==[]
    return path.read_bytes()


def containers(before,after):
    return [F.read_container(d,F.SCENE_MAGIC,F.SCENE_VERSION) for d in (before,after)]


def assert_contract(before,after):
    c0,c1=containers(before,after)
    for tag in c0.sections:
        if tag not in ('INFO','CELL','CHNK','BTCH'):
            assert c0.section(tag)==c1.section(tag),tag
    info0=c0.section('INFO',F.MAP_INFO)[0];info1=c1.section('INFO',F.MAP_INFO)[0]
    assert info0[:19]==info1[:19] and info0[20:]==info1[20:]
    cells0,cells1=c0.section('CELL',F.CELL),c1.section('CELL',F.CELL)
    batches0,batches1=c0.section('BTCH',F.BATCH),c1.section('BTCH',F.BATCH)
    for a,b in zip(cells0,cells1):
        assert a[:3]==b[:3] and a[10:]==b[10:]
        assert before[a[4]:a[4]+a[6]]==after[b[4]:b[4]+b[6]],'LOD1 must remain exact'
    for ch0,ch1 in zip(c0.section('CHNK',F.CHUNK),c1.section('CHNK',F.CHUNK)):
        assert ch0[:22]==ch1[:22] and ch0[23:]==ch1[23:]
        for bi in range(ch0[23],ch0[23]+ch0[24]):assert batches0[bi]==batches1[bi]
        cell0,cell1=cells0[ch0[16]],cells1[ch1[16]]
        blob0=before[cell0[3]:cell0[3]+cell0[5]];blob1=after[cell1[3]:cell1[3]+cell1[5]]
        for bi in range(ch0[17],ch0[17]+ch0[18]):
            a,b=batches0[bi],batches1[bi]
            assert a[:3]==b[:3] and a[7:]==b[7:]
            old=np.frombuffer(blob0,vertex_dtype(a[1]),a[4],a[3]);new=np.frombuffer(blob1,vertex_dtype(b[1]),b[4],b[3])
            oi=np.frombuffer(blob0,'<u2',a[6],a[5]);ni=np.frombuffer(blob1,'<u2',b[6],b[5])
            source={v.tobytes() for v in old[oi]}
            assert all(v.tobytes() in source for v in new[ni]),'all packed vertex attributes must come from the source'


@pytest.mark.parametrize('vf',[F.VF_LIGHTMAP,F.VF_BLEND2])
def test_grid_reduction_and_boundaries(tmp_path,vf):
    raw=fixture_scene(tmp_path,vf=vf)
    after,stats=simplify_scene_bytes(raw)
    assert after==simplify_scene_bytes(raw)[0]
    assert stats['triangles']<stats['source_triangles']
    assert_contract(raw,after)
    c=F.read_container(after,F.SCENE_MAGIC,F.SCENE_VERSION)
    cell=c.section('CELL',F.CELL)[0];b=c.section('BTCH',F.BATCH)[0];ch=c.section('CHNK',F.CHUNK)[0]
    blob=after[cell[3]:cell[3]+cell[5]];v=np.frombuffer(blob,vertex_dtype(vf),b[4],b[3]);idx=np.frombuffer(blob,'<u2',b[6],b[5])
    p=v['pos'][:,:3]*ch[6:9]+ch[9:12]
    points={tuple(np.round(x,3)) for x in p[idx]}
    # All four original open boundary runs survive; no new step/doorway gaps.
    for k in range(18):
        for point in ((0,0,k),(17,0,k),(k,0,0),(k,0,17)):assert point in points
    tris=p[idx.reshape(-1,3)];norm=np.cross(tris[:,1]-tris[:,0],tris[:,2]-tris[:,0])
    assert (norm[:,1]>0).all(),'winding survives simplification and cache reordering'


@pytest.mark.parametrize('category,entity,blend,reason',[
    (F.CAT_OBJECT,1811103,F.BLEND_OPAQUE,'event_object'),
    (F.CAT_OBJECT,1811210,F.BLEND_OPAQUE,'event_object'),
    (F.CAT_MAP_PIECE,-1,F.BLEND_ALPHATEST,'alpha_surface')])
def test_protected_geometry_not_simplified(tmp_path,category,entity,blend,reason):
    raw=fixture_scene(tmp_path,category,entity,blend)
    out,stats=simplify_scene_bytes(raw)
    assert stats['triangles']==stats['source_triangles']
    assert reason in stats['skipped']
    assert_contract(raw,out)


def test_disabled_geometry_preserves_counts(tmp_path):
    raw=fixture_scene(tmp_path);out,s=simplify_scene_bytes(raw,WorldStyle(error=0))
    assert s['triangles']==s['source_triangles'];assert_contract(raw,out)


def test_disconnected_thin_parts_keep_their_own_extents():
    # Two separate rectangular rods. Batch bounds alone would protect only the
    # outside rod faces, allowing the inside cross-sections to collapse.
    a=np.array([[x,y,z] for x in (0,2) for y in (0,100) for z in (0,2)],np.int16)
    b=a+[10,0,0];points=np.vstack((a,b))
    face=np.array([(0,1,3),(0,3,2),(4,6,7),(4,7,5),(0,4,5),(0,5,1),
                   (2,3,7),(2,7,6),(0,2,6),(0,6,4),(1,5,7),(1,7,3)],np.uint32)
    idx=np.vstack((face,face+8)).reshape(-1)
    assert component_extrema_locks(points,idx).all()
    grid=_grid_mesh(5);lock=component_extrema_locks(grid.positions.astype(np.int16),grid.triangles.reshape(-1))
    assert not lock[12] and lock[0] and lock[24]


@pytest.mark.parametrize('style',[WorldStyle(ratio=0),WorldStyle(ratio=2),WorldStyle(error=float('nan')),
                                WorldStyle(error=.2),WorldStyle(normal_weight=-1)])
def test_reject_bad_profile(tmp_path,style):
    with pytest.raises(ValueError):simplify_scene_bytes(fixture_scene(tmp_path),style)


def test_reject_corruption(tmp_path):
    raw=fixture_scene(tmp_path)
    for broken in (b'',raw[:-1],raw[:50]+b'bad'+raw[53:]):
        with pytest.raises(ValueError):simplify_scene_bytes(broken)
    c=F.read_container(raw,F.SCENE_MAGIC,F.SCENE_VERSION);cells=c.section('CELL',F.CELL)
    blob=bytearray(raw);blob[cells[0][3]]^=1
    with pytest.raises(ValueError,match='CRC'):simplify_scene_bytes(bytes(blob))


def test_real_world(tmp_path):
    p=MAP/'scene.dsm'
    if not p.exists():pytest.skip('isolated scene bundle absent')
    raw=p.read_bytes();out,s=simplify_scene_bytes(raw)
    assert out==simplify_scene_bytes(raw)[0]
    assert 0<s['triangles']<s['source_triangles'] and s['bytes']<s['source_bytes']
    assert_contract(raw,out)
    # Every explicitly protected source batch retains its original triangle count.
    assert all(b['triangles']==b['source_triangles'] for b in s['batches'] if b['skip'])
    (tmp_path/'scene.dsm').write_bytes(out)


def test_bundle_path_guards(tmp_path):
    for out in (MAP,MAP/'inside'):
        with pytest.raises(ValueError):build_scene_bundle(MAP,out,Path('tex3ds'),tmp_path/'cache')


def test_world_bundle_preserves_original_characters(tmp_path):
    from test_character_style import fixture_dsa
    exe=ROOT/'third_party/devkitpro/tools/bin/tex3ds'
    if not exe.is_file():pytest.skip('tex3ds absent')
    source=tmp_path/'source';map_dir=source/'maps/test';map_dir.mkdir(parents=True)
    (map_dir/'scene.dsm').write_bytes(fixture_scene(tmp_path))
    chars=map_dir/'chars/c2500';chars.mkdir(parents=True)
    (chars/'c2500.dsa').write_bytes(fixture_dsa(5))
    converter=T.Tex3dsConverter(exe,tmp_path/'source-cache',1)
    for directory,name,width,height,alpha,kind in [
        (map_dir/'textures','wall',128,128,False,F.TEX_DIFFUSE),
        (map_dir/'textures','lm',64,64,False,F.TEX_LIGHTMAP),
        (chars,'skin',256,128,True,F.TEX_DIFFUSE)]:
        rgba=np.full((height,width,4),255,np.uint8);rgba[::2,:,0]=80
        converter.convert_all([T.TextureJob(name,kind,width,height,alpha,False,'medium',rgba,
                                            'original-'+name)],directory)
    (source/'gameplay.bin').write_bytes(b'unchanged gameplay')
    (source/'psx-manifest.json').write_text('{"source":"palette-only"}')
    before={p.relative_to(source):p.read_bytes() for p in source.rglob('*') if p.is_file()}
    results=[]
    for name in ('one','two'):
        output=tmp_path/name
        report=build_scene_bundle(source,output,exe,tmp_path/'style-cache');results.append(report)
        assert report['version']==4 and report['characters']['mode']=='original'
        for relative,data in before.items():
            if 'chars' in relative.parts or relative.name=='gameplay.bin':
                assert (output/relative).read_bytes()==data,relative
        stats=report['characters']['models']['maps/test/chars/c2500/c2500.dsa']
        assert stats['source_triangles']==stats['triangles']==32
        assert stats['source_sha256']==stats['sha256']
        assert not (output/'psx-manifest.json').exists()
        assert report['scenes']['maps/test/scene.dsm']['triangles']<report['scenes']['maps/test/scene.dsm']['source_triangles']
    assert results[0]==results[1]
    assert before=={p.relative_to(source):p.read_bytes() for p in source.rglob('*') if p.is_file()}


def test_preview_bounds_match_brute_rays():
    if not (MAP/'scene.dsm').exists():pytest.skip('isolated scene bundle absent')
    spec=importlib.util.spec_from_file_location('world_preview',ROOT/'tools/rendercheck/preview_world_style.py')
    preview=importlib.util.module_from_spec(spec);spec.loader.exec_module(preview)
    eye,look=preview.VIEWS['corridor']
    a,d0,_=preview.render(MAP,eye,look,width=32,height=20,brute=True)
    b,d1,_=preview.render(MAP,eye,look,width=32,height=20)
    assert np.array_equal(np.isfinite(d0),np.isfinite(d1))
    assert np.allclose(d0,d1,atol=1e-6)
    assert np.abs(np.array(a).astype(int)-np.array(b).astype(int)).max()<=1

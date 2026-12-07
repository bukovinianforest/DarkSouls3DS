"""Real DSR H/L identities and incremental collision ownership, M7.5."""
from pathlib import Path
import os
import pytest
import numpy as np
from dsconv import collision as C, formats as F
from dsconv.gameplay import burg_taurus_route as R
from dsconv.validate import validate_collision_bytes, validate_bvh_bytes


@pytest.fixture(scope='module')
def source_case(tmp_path_factory):
    game=Path(os.environ.get('DS_SOURCE_ROOT',Path(__file__).resolve().parents[2]/'content/Dark Souls Remastered'))
    base=os.environ.get('DS_M75_BASE_BUNDLE')
    if not base:
        pytest.skip('M7.5 requires DS_M75_BASE_BUNDLE pointing to the accepted immutable bundle')
    root=tmp_path_factory.mktemp('burg-taurus-route')
    baseline=Path(base)/'maps/m10_01_00_00/collision.dsc'
    before=baseline.read_bytes()
    one=R.rebind(game,baseline,root/'first')
    two=R.rebind(game,baseline,root/'second')
    assert baseline.read_bytes()==before
    return dict(game=game,baseline=baseline,root=root,one=one,two=two)


def test_original_low_bank_binding(source_case):
    c=source_case
    from soulstruct.darksouls1r.maps import MSB
    msb=MSB.from_path(c['game']/'map/MapStudio/m10_01_00_00.msb')
    selected=[p for p in msb.collisions if p.name in R.PARTS]
    assert len(selected)==len(R.PARTS) and all(p.hit_filter_id==8 for p in selected)
    low=C.load_collision(msb,c['game']/'map/m10_01_00_00/l10_01_00_00.hkxbhd',source_bank='l',part_names=R.PARTS)
    changed,_,_=R._read((c['root']/'first/collision.dsc').read_bytes())
    assert not low.missing_models
    for name in R.PARTS:
        a=next(i for i,p in enumerate(changed.parts) if p.name==name)
        b=next(i for i,p in enumerate(low.parts) if p.name==name)
        assert R._same_surface(changed,a,low,b)
    assert c['one']['manual_triangle_removals']==0


def test_unchanged_other_surfaces_objects_and_navigation(source_case):
    c=source_case
    before,_,container=R._read(c['baseline'].read_bytes())
    after,_,new=R._read((c['root']/'first/collision.dsc').read_bytes())
    assert len(before.parts)==len(after.parts)
    for i,p in enumerate(before.parts):
        assert p.name==after.parts[i].name
        if p.name not in R.PARTS:
            assert R._same_surface(before,i,after,i)
            assert container.section('CPRT',F.COLL_PART)[i]==new.section('CPRT',F.COLL_PART)[i]
    for tag in ('NVTX','NTRI'):
        assert container.section(tag)==new.section(tag)


def test_deterministic_conversion_and_real_loader_contract(source_case):
    c=source_case
    for name in ('collision.dsc','collision.bvh'):
        assert (c['root']/'first'/name).read_bytes()==(c['root']/'second'/name).read_bytes()
    dsc=(c['root']/'first/collision.dsc').read_bytes()
    bvh=(c['root']/'first/collision.bvh').read_bytes()
    assert not validate_collision_bytes(dsc)['errors']
    assert not validate_bvh_bytes(bvh,dsc)['errors']


def test_owner_doorway_has_original_low_bank_walkable_support(source_case):
    data,_,_=R._read((source_case['root']/'first/collision.dsc').read_bytes())
    part=next(i for i,p in enumerate(data.parts) if p.name=='h1050B1')
    tri=data.vertices[data.triangles[data.tri_part==part]]
    # Independent vertical intersection at the preserved physical failure point.
    a,b,c=tri[:,0],tri[:,1],tri[:,2]
    e,f=b-a,c-a
    den=e[:,0]*f[:,2]-e[:,2]*f[:,0]
    usable=np.abs(den)>1e-8
    a,e,f,den=a[usable],e[usable],f[usable],den[usable]
    x,z=-39.5168,72.3249
    u=((x-a[:,0])*f[:,2]-(z-a[:,2])*f[:,0])/den
    v=(e[:,0]*(z-a[:,2])-e[:,2]*(x-a[:,0]))/den
    normal=np.cross(e,f)
    walk=normal[:,1]/np.linalg.norm(normal,axis=1)>.5
    hit=(u>=-1e-5)&(v>=-1e-5)&(u+v<=1.00001)&walk
    y=a[:,1]+u*e[:,1]+v*f[:,1]
    assert np.any(hit & (np.abs(y-(-19.8543224))<.001))


def test_refuse_changed_source_geometry(source_case,tmp_path):
    c=source_case;_,_,original=R._read(c['baseline'].read_bytes())
    data,_,_=R._read(c['baseline'].read_bytes())
    part=next(i for i,p in enumerate(data.parts) if p.name=='h1118B1')
    row=int(np.where(data.tri_part==part)[0][0])
    writer=F.ContainerWriter(F.COLLISION_MAGIC,F.COLLISION_VERSION)
    for tag in original.sections:
        payload,count=original.section(tag)
        if tag=='CTRI':
            payload=bytearray(payload);payload[row*R.TRI_DTYPE.itemsize+15]^=1
        writer.add_section(tag,bytes(payload),count)
    changed=tmp_path/'changed.dsc';changed.write_bytes(writer.build())
    with pytest.raises(ValueError,match='baseline differs'):
        R.rebind(c['game'],changed,tmp_path/'rejected')
    assert not (tmp_path/'rejected').exists()


def test_refuse_overwrite_and_unknown_bank(source_case):
    c=source_case
    with pytest.raises(ValueError,match='overwrite'):
        R.rebind(c['game'],c['baseline'],c['baseline'].parent)
    with pytest.raises(ValueError,match='source_bank'):
        C.load_collision(None,None,source_bank='unknown')


def test_missing_low_resource_has_no_high_fallback(source_case,tmp_path,monkeypatch):
    c=source_case;real=C.load_collision
    def missing(*args,**kwargs):
        if kwargs.get('source_bank')=='l':
            result=C.CollisionData();result.missing_models.append('l1119B1');return result
        return real(*args,**kwargs)
    monkeypatch.setattr(C,'load_collision',missing)
    with pytest.raises(ValueError,match='missing original l collision'):
        R.rebind(c['game'],c['baseline'],tmp_path/'missing')
    assert not (tmp_path/'missing').exists()


def test_normal_pipeline_uses_identical_complete_source_parts(source_case):
    c=source_case
    from soulstruct.darksouls1r.maps import MSB
    msb=MSB.from_path(c['game']/'map/MapStudio/m10_01_00_00.msb')
    original,_,_=R._read(c['baseline'].read_bytes())
    changed,owners=R.bind_pipeline_parts(msb,original,c['game']/'map/m10_01_00_00/l10_01_00_00.hkxbhd')
    canonical,_,_=R._read((c['root']/'first/collision.dsc').read_bytes())
    assert {row['part'] for row in owners}==R.PARTS
    for i in range(len(changed.parts)):
        assert R._same_surface(changed,i,canonical,i)
    with pytest.raises(ValueError,match='requires original L'):
        R.bind_pipeline_parts(msb,original,None)


def test_normal_cache_tracks_real_low_binder_and_keeps_other_maps_independent(source_case,tmp_path):
    from dataclasses import replace
    import shutil
    from dsconv.gamedir import detect_game,find_map_sources
    from dsconv.pipeline import Options,_signature
    from dsconv.profiles import get_profile
    c=source_case;real=find_map_sources(detect_game(c['game']),R.MAP)
    low=tmp_path/real.hkx_lo.name;bdt=low.with_suffix('.hkxbdt')
    shutil.copy2(real.hkx_lo,low);shutil.copy2(real.hkx_lo.with_suffix('.hkxbdt'),bdt)
    src=replace(real,hkx_lo=low)
    assert low in src.all_inputs() and bdt in src.all_inputs()
    other=replace(src,map_id='m10_02_00_00')
    assert low not in other.all_inputs() and bdt not in other.all_inputs()
    options=Options(c['game'],R.MAP,'sdmc:/',get_profile('low'),tmp_path,tmp_path,tmp_path,characters=())
    before=_signature(src,options);unchanged=_signature(other,options)
    with bdt.open('ab') as file:file.write(b'cache-mutation-in-isolated-copy-only')
    assert _signature(src,options)!=before
    assert _signature(other,options)==unchanged

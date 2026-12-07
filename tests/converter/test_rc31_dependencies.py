"""Reachable source dependencies, immutable old keys and full MSB identity coverage."""
from pathlib import Path
import json,os
import pytest
import numpy as np
from dsconv import formats as F
from dsconv.gameplay import burg_encounters as B,npc_animation_dependencies as D
from dsconv.gameplay import burg_taurus_route as R


@pytest.fixture(scope='module')
def source(game_dir,tmp_path_factory):
    return B.extract(game_dir,tmp_path_factory.mktemp('rc31-source'))


def test_model_local_source_locomotion(source):
    for actor in source['actors']:
        model=actor['model'];available=set(source['models'][model]['windows']['clips'])
        resolved=D.resolve(model,actor['offset'],available)
        if model == 'c1201':
            assert resolved == {} and 500 in available
            continue
        assert resolved['chase'] in available
        assert resolved['chase']%10000==500
        assert resolved['walk']%10000==200
    # Offset clips are selected only when that actual source model supplies them.
    assert D.resolve('c2500',10000,{0,200,201,202,203,500,10000,10200,10201,10202,10203,10500})['chase']==10500
    assert D.resolve('c2540',10000,{0,200,201,202,203,500})['chase']==500
    with pytest.raises(ValueError,match='required source chase'):
        D.resolve('c2550',10000,{0,200,201,202,203})


def test_source_population_and_crossbow_gate(source,game_dir):
    from soulstruct.darksouls1r.maps import MSB
    msb=MSB.from_path(game_dir/'map/MapStudio/m10_01_00_00.msb')
    original={p.name:p for p in msb.characters}
    for a in source['actors']:
        p=original[a['msb_part']]
        assert a['source_entity']==p.entity_id and a['model']==p.model.name
        assert a['npc_param']==p.character_id and a['think_param']==p.ai_id
        assert np.allclose(a['position_msb'],list(p.translate),atol=.00051,rtol=0)
    assert all(not (a['source_entity']>0 and 1010900<=a['source_entity']<=1010914) for a in source['actors'])
    assert source['activation']['event']==11015113 and source['activation']['region']==1012050
    bolt=source['crossbow']
    assert (bolt['bullet'],bolt['attack'],bolt['dummy'],bolt['judge'],bolt['behavior'])==(25500,25500,20,400,225500400)
    assert bolt['time']==pytest.approx(1.2333333492279053)
    for part in ('c2550_0008','c2550_0009','c2550_0040','c2550_0042'):
        a=next(a for a in source['actors'] if a['msb_part']==part)
        assert a['attacks']==[23000,23001,23002,23003]


@pytest.fixture(scope='module')
def bundles():
    base=os.environ.get('DS_RC31_BASE_BUNDLE');final=os.environ.get('DS_RC31_BUNDLE')
    if not base or not final:pytest.skip('set DS_RC31_BASE_BUNDLE and DS_RC31_BUNDLE for real bundle validation')
    return Path(base),Path(final)


def test_real_dsa_motion_events_old_keys_and_placements(source,bundles):
    base,final=bundles
    for model in ('c2500','c2540','c2550'):
        path=Path('maps')/B.MAP/'chars'/model/f'{model}.dsa'
        before=F.read_container((base/path).read_bytes(),F.CHAR_MAGIC,F.CHAR_VERSION)
        after=F.read_container((final/path).read_bytes(),F.CHAR_MAGIC,F.CHAR_VERSION)
        report=D.validate(source,model,(final/path).read_bytes())
        assert next(r for r in report if r['clip']==500)['changed_bones']>=10
        for tag in ('KEYS','EVNT','RMOT'):
            assert after.section(tag)[0].startswith(before.section(tag)[0])
        for tag in ('INFO','BONE','VDAT','TEXT','MATL','SBAT','HITV','BDV1'):
            assert before.section(tag)==after.section(tag)
        old=before.section('ANIM',F.CHAR_ANIM);new=after.section('ANIM',F.CHAR_ANIM)
        assert new[:len(old)]==old
        instances={r[0].split(b'\0')[0].decode():r for r in after.section('INST',F.CHAR_INSTANCE)}
        for a in source['actors']:
            if a['model']!=model:continue
            row=instances[a['msb_part']]
            assert row[9]==a['source_entity'] and row[10]==a['display_mask']|0x80000000
            assert np.allclose(row[1:4],a['position_runtime'],atol=1e-5,rtol=0)


def test_source_collision_surface_ownership_and_upper_points(bundles):
    base,final=bundles
    before,_,_=R._read((base/'maps'/B.MAP/'collision.dsc').read_bytes())
    after,_,_=R._read((final/'maps'/B.MAP/'collision.dsc').read_bytes())
    for i,p in enumerate(before.parts):
        if p.name!='h1110B1':assert R._same_surface(before,i,after,i)
    assert np.array_equal(before.nav_vertices,after.nav_vertices)
    assert before.nav_triangles==after.nav_triangles
    index=next(i for i,p in enumerate(after.parts) if p.name=='h1110B1')
    v=after.vertices[after.triangles[after.tri_part==index]]
    flags=after.tri_flags[after.tri_part==index]
    a,b,c=v[:,0],v[:,1],v[:,2]
    denominator=(b[:,2]-c[:,2])*(a[:,0]-c[:,0])+(c[:,0]-b[:,0])*(a[:,2]-c[:,2])
    safe=np.abs(denominator)>1e-8;denominator=np.where(safe,denominator,1)
    for x,z,y in R.UPPER_SUPPORT:
        u=((b[:,2]-c[:,2])*(x-c[:,0])+(c[:,0]-b[:,0])*(z-c[:,2]))/denominator
        w=((c[:,2]-a[:,2])*(x-c[:,0])+(a[:,0]-c[:,0])*(z-c[:,2]))/denominator
        accepted=safe&(u>=0)&(w>=0)&(u+w<=1)&((flags&1)!=0)
        heights=(u*a[:,1]+w*b[:,1]+(1-u-w)*c[:,1])[accepted]
        assert len(heights)>0 and min(abs(heights-y))<.0005


def test_complete_source_spawn_coverage_is_explicit(source,bundles,game_dir):
    from dsconv.gameplay import burg_population as P
    _,final=bundles
    coverage=P.inventory(game_dir,final,source,state_flags={11010901})
    assert coverage['source_placements']==174
    assert coverage['exported_placements']==34 and coverage['runtime_supported_placements']==34
    assert coverage['missing_required_dependencies']==17
    assert coverage['unsupported_placements']==8 and coverage['partially_supported_placements']==9
    assert coverage['source_disabled_placements']==13 # 12 placed conditional phantoms + defeated Taurus
    rows={r['msb_part']:r for r in coverage['placements']}
    assert rows['c2550_0042']['entity']==1010200
    assert rows['c2550_0008']['required_projectile']==25500
    assert rows['c2550_0008']['projectile_source_dependencies']==[dict(
        bullet=25500,sfx=dict(sfxId_Bullet=6001,sfxId_Hit=6002,sfxId_Flick=6003),homing_angle=5)]
    assert [r['bullet'] for r in rows['c2540_0011']['projectile_source_dependencies']]==[25400,25402]
    assert 500 in rows['c2550_0008']['required_animations']
    assert rows['c2550_0020']['classification']=='unsupported-required-source-event'
    assert rows['c2540_0007']['source_events']
    assert rows['c2792_0000']['state_disabled'] is False
    assert rows['c2250_0000']['respawn']=='permanent defeat via source boss flag11010901'

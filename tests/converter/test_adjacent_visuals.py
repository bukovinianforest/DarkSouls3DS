"""Addressed DSM3 export checks on immutable local payloads; no game data in git."""
import os
import struct
import zlib
from pathlib import Path
import numpy as np
import pytest
from dsconv import formats as F
from dsconv.adjacent_visuals import source_contexts,connected_contexts,coverage_bounds,intersect,group_words,MAPS,SOURCE_FLOORS,CONNECT_DISPLAY,EYE_REACH,JUMP_REACH,VIEW_DISTANCE
from dsconv.validate import validate_scene_bytes

@pytest.fixture(params=MAPS)
def scenes(request):
    if not os.environ.get('DS_ADJACENT_BASE') or not os.environ.get('DS_ADJACENT_FIXED'):
        pytest.skip('requires explicit isolated original/fixed bundles')
    base=Path(os.environ['DS_ADJACENT_BASE']);fixed=Path(os.environ['DS_ADJACENT_FIXED']);mid=request.param
    other=next(m for m in MAPS if m!=mid)
    def read(root,m):
        p=root/'maps'/m/'scene.dsm';raw=p.read_bytes()
        return raw,F.read_container(raw,F.SCENE_MAGIC,F.SCENE_VERSION)
    return base,fixed,mid,other,read(base,mid),read(base,other),read(fixed,mid)


def gains(fixed,base,mid,other):
    """(s_a/s_f, g_a/g_f) from the original inputs' LINF: exposure, env gain."""
    from dsconv import lighting_converter as L
    def info(m):
        c=F.read_container((base/'maps'/m/'lighting.dsl').read_bytes(),L.LIGHTING_MAGIC,L.LIGHTING_VERSION)
        return L.LIGHT_INFO.unpack(c.section('LINF')[0][:L.LIGHT_INFO.size])[1:3]
    (sa,ga),(sf,gf)=info(mid),info(other)
    return sa/sf,ga/gf


def test_format_and_lossless_source_payloads(scenes):
    base,fixed,mid,other,(old,a),(foreign,b),(new,c)=scenes
    report=validate_scene_bytes(new,fixed/'maps'/mid/'textures')
    assert not report['errors'],report['errors']
    # Existing gameplay entities and all old geometry blobs are unchanged.
    assert a.section('ENTS')==c.section('ENTS')
    ac=a.section('CELL',F.CELL);cc=c.section('CELL',F.CELL)
    for before,after in zip(ac,cc):
        for lod in (0,1):assert old[before[3+lod]:before[3+lod]+before[5+lod]]==new[after[3+lod]:after[3+lod]+after[5+lod]]
    ach=a.section('CHNK',F.CHUNK);bch=b.section('CHNK',F.CHUNK);cch=c.section('CHNK',F.CHUNK)
    bs=b.section('BTCH',F.BATCH);cs=c.section('BTCH',F.BATCH);bc=b.section('CELL',F.CELL)
    # Locate source by immutable transform, bounds, group mask and original part alias.
    bp=b.section('PART',F.PART);cp=c.section('PART',F.PART)
    for ch in cch[len(ach):]:
        name=cp[ch[19]][0].split(b'\0')[0][3:]
        matches=[x for x in bch if x[:16]==ch[:16] and bp[x[19]][0].split(b'\0')[0]==name and x[20:23]==ch[20:23]]
        assert len(matches)==1
        src=matches[0]
        for lod in (0,1):
            start,count=(17,18) if lod==0 else (23,24)
            slod=lod if src[count] else 0;sf,sn=(src[start],src[count])if src[count]else(src[17],src[18])
            assert sn==ch[count]
            for sb,cb in zip(bs[sf:sf+sn],cs[ch[start]:ch[start]+ch[count]]):
                assert sb[1]==cb[1] and sb[4]==cb[4] and sb[6:]==cb[6:]
                for off,size in ((3,sb[4]*F.VERTEX_STRIDE[sb[1]]),(5,sb[6]*2)):
                    x=bc[src[16]][3+slod]+sb[off];y=cc[ch[16]][3+lod]+cb[off]
                    assert foreign[x:x+size]==new[y:y+size]
                sm=b.section('MATL',F.MATERIAL)[sb[0]];cm=c.section('MATL',F.MATERIAL)[cb[0]]
                assert sm[3:]==cm[3:]
                for si,ci in zip(sm[:3],cm[:3]):
                    if si==65535:assert ci==65535;continue
                    st=b.section('TEXT',F.TEXTURE_ENTRY)[si];ct=c.section('TEXT',F.TEXTURE_ENTRY)[ci]
                    assert st[1:]==ct[1:]
                    path=lambda root,m,t:root/'maps'/m/'textures'/(t[0].split(b'\0')[0].decode()+'.t3x')
                    assert path(base,other,st).read_bytes()==path(fixed,mid,ct).read_bytes()


def test_source_coverage_and_context_rejection(scenes):
    base,fixed,mid,other,(_,a),(_,b),(raw,c)=scenes
    contexts=c.section('VCTX',struct.Struct('<10I'));bits=c.section('CCTX',struct.Struct('<I'))
    bounds=coverage_bounds(base,mid,source_contexts(base,mid));expected=[]
    for k,((sg,se),ctx)in enumerate(zip(connected_contexts(base,mid),contexts)):
        assert tuple(ctx[4:8])==tuple(sg)
        # One exposure per frame: the copied cube fit carries the active map's env gain.
        got=c.section('ENVL',F.ENV_LIGHT)[ctx[8]];src=b.section('ENVL',F.ENV_LIGHT)[se]
        assert got[0]==src[0] and got[13:]==src[13:]
        assert np.allclose(np.array(got[1:13]),np.array(src[1:13])*gains(fixed,base,mid,other)[1],rtol=1e-6,atol=0)
        lo,hi=bounds[k];reach=EYE_REACH+JUMP_REACH+VIEW_DISTANCE
        expected.append(sum(ch[20]==0 and intersect(ch[12:16],sg) and np.all(np.array(ch[3:6])>=lo-reach) and np.all(np.array(ch[:3])<=hi+reach) for ch in b.section('CHNK',F.CHUNK)))
        assert expected[-1]==sum(bool(x[0]&(1<<k))for x in bits)
    assert not any(x[0]for x in bits[:len(a.section('CHNK',F.CHUNK))])
    # A corrupted cross-map environment is rejected even with a valid outer CRC.
    data=bytearray(raw);struct.pack_into('<I',data,c.sections['VCTX'][0]+32,0xffffffff)
    struct.pack_into('<I',data,24,zlib.crc32(data[32:c.meta_end]))
    assert 'invalid scene context reference' in validate_scene_bytes(data)['errors']


def test_source_world_light_and_fog_aliases(scenes):
    from dsconv import lighting_converter as L
    base,fixed,mid,other,(_,a),(_,b),(raw,c)=scenes
    def lights(root,m):return F.read_container((root/'maps'/m/'lighting.dsl').read_bytes(),L.LIGHTING_MAGIC,L.LIGHTING_VERSION)
    old=lights(base,other);new=lights(fixed,mid);rs,rg=gains(fixed,base,mid,other)
    by={x[0].split(b'\0')[0]:x for x in old.section('LWRL',L.LIGHT_ZONE)}
    names={p[0].split(b'\0')[0]for p in c.section('PART',F.PART)[len(a.section('PART',F.PART)):]}
    found=set()
    for row in new.section('LWRL',L.LIGHT_ZONE):
        name=row[0].split(b'\0')[0]
        if name not in names:continue
        src=by[name[3:]];found.add(name)
        for index,tag,fmt in [(1,'LCHR',L.CHAR_LIGHT),(2,'LFOG',L.FOG_RECORD),(3,'LFOG',L.FOG_RECORD)]:
            if src[index]==65535:assert row[index]==65535;continue
            was=np.array(old.section(tag,fmt)[src[index]],dtype=float);got=np.array(new.section(tag,fmt)[row[index]],dtype=float)
            # Re-exposed to the active map: sh and key by s_a/s_f, env_scale by (s_a/s_f)/(g_a/g_f), fog colour by s_a/s_f.
            want=was.copy()
            if tag=='LCHR':want[1:13]*=rs;want[13:16]*=rs/rg;want[19:22]*=rs
            else:want[4:7]=np.minimum(1,want[4:7]*rs)
            assert got[0]==was[0] and np.allclose(got,want,rtol=1e-6,atol=0)
    assert found==names


def test_copied_lighting_rows_take_active_exposure():
    """Synthetic maps (no game data): copies are re-exposed once, never twice, and a clipped fog
    colour, whose source value is lost, is refused."""
    from dsconv import lighting_converter as L
    from dsconv.adjacent_visuals import merge_lighting,scale_env
    sh=np.arange(12,dtype=float).reshape(3,4)/10
    def dsl(mid,s,g,rgb,names):
        light=(7,sh*s,np.array([.5,.6,.7])*s/(.5*g),np.array([0,1.,0]),np.array([.2,.3,.4])*s)
        zones=[(n,0,0,0,7,9,-1,-1,0)for n in names]
        return L.build_file(L.ConvertedLighting(mid,s,g,[],[light],[(9,1.,20.,.5,np.array(rgb)*s,1)],[],{},world_zones=zones))
    active=dsl('m10_01_00_00',.25,1.5,[.4,.5,.6],['h1'])
    foreign=dsl('m10_02_00_00',.30,2.0,[.4,.5,.6],['p1'])
    out=F.read_container(merge_lighting(active,foreign,{'p1'},'b2_'),L.LIGHTING_MAGIC,L.LIGHTING_VERSION)
    zones={z[0].split(b'\0')[0]:z for z in out.section('LWRL',L.LIGHT_ZONE)}
    native=out.section('LCHR',L.CHAR_LIGHT)[zones[b'h1'][1]];copy=out.section('LCHR',L.CHAR_LIGHT)[zones[b'b2_p1'][1]]
    # Identical source rows become identical rows: the copy now matches its native twin.
    assert np.allclose(copy,native,rtol=1e-6,atol=0)
    fogs=out.section('LFOG',L.FOG_RECORD)
    assert np.allclose(fogs[zones[b'b2_p1'][2]],fogs[zones[b'h1'][2]],rtol=1e-6,atol=0)
    # env_scale * ENVL: a cube fit stored with the foreign gain lands on the active gain.
    env=(3,*(sh.reshape(-1)*.5*2.0),0.,0.,0.)
    assert np.allclose(scale_env(env,1.5/2.0)[1:13],sh.reshape(-1)*.5*1.5)
    with pytest.raises(ValueError,match='already holds adjacent copies'):
        merge_lighting(merge_lighting(active,foreign,{'p1'},'b2_'),foreign,{'p1'},'b2_')
    clipped=dsl('m10_02_00_00',.30,2.0,[4.,.5,.6],['p1'])
    with pytest.raises(ValueError,match='clipped colour'):
        merge_lighting(active,clipped,{'p1'},'b2_')


def test_connect_display_matches_source_msb():
    """CONNECT_DISPLAY is the original ConnectCollision of each aperture floor toward the other map."""
    root=Path(__file__).resolve().parents[2]
    game=Path(os.environ.get('DS_SOURCE_ROOT',root/'content/Dark Souls Remastered'))
    if not all((game/'map/MapStudio'/f'{m}.msb').exists()for m in MAPS):
        pytest.skip('original DSR source unavailable')
    from soulstruct.darksouls1r.maps import MSB
    for mid in MAPS:
        other=next(m for m in MAPS if m!=mid);msb=MSB.from_path(game/'map/MapStudio'/f'{mid}.msb')
        for floor,(name,bits) in zip(SOURCE_FLOORS[mid],CONNECT_DISPLAY[mid]):
            found=[c for c in msb.connect_collisions if c.collision is not None and c.collision.name==floor
                   and f'm{c.connected_map_id[0]:02d}_{c.connected_map_id[1]:02d}_00_00'==other]
            assert [(c.name,tuple(c.display_groups.to_sorted_bit_list()))for c in found]==[(name,bits)]


def test_connected_contexts_limit_source_groups(monkeypatch):
    """Synthetic floors (no game data): the source floor's groups are cut to the connection's groups and
    keep the source env; a floor the connection does not show is refused."""
    import dsconv.adjacent_visuals as A
    floors={MAPS[0]:[(group_words((30,)),16),(group_words((31,)),16)],MAPS[1]:[(group_words((70,90)),37),(group_words((127,)),55)]}
    monkeypatch.setattr(A,'source_contexts',lambda bundle,mid:floors[mid])
    assert A.connected_contexts(None,MAPS[0])==[(group_words((70,)),37),(group_words((127,)),55)]
    assert A.connected_contexts(None,MAPS[1])==[(group_words((30,)),16),(group_words((31,)),16)]
    floors[MAPS[1]][0]=(group_words((90,)),37)
    with pytest.raises(ValueError,match='outside the connection display groups'):
        A.connected_contexts(None,MAPS[0])

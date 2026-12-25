"""Addressed DSM3 export checks on immutable local payloads; no game data in git."""
import os
import struct
import zlib
from pathlib import Path
import numpy as np
import pytest
from dsconv import formats as F
from dsconv.adjacent_visuals import copy_name,source_contexts,connected_contexts,coverage_bounds,intersect,group_words,MAPS,SOURCE_FLOORS,CONNECT_DISPLAY,EYE_REACH,JUMP_REACH,VIEW_DISTANCE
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
        from dsconv.adjacent_visuals import VIEW_DISTANCES
        lo,hi=bounds[k];reach=EYE_REACH+JUMP_REACH+VIEW_DISTANCES[mid][k]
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


def test_paired_floors_show_their_connection():
    """PAIRED_FLOORS: each connection's paired floor in the other map displays a group the connection shows."""
    root=Path(__file__).resolve().parents[2]
    game=Path(os.environ.get('DS_SOURCE_ROOT',root/'content/Dark Souls Remastered'))
    if not all((game/'map/MapStudio'/f'{m}.msb').exists()for m in MAPS):
        pytest.skip('original DSR source unavailable')
    from soulstruct.darksouls1r.maps import MSB
    from dsconv.adjacent_visuals import PAIRED_FLOORS
    for mid in MAPS:
        other=next(m for m in MAPS if m!=mid);msb=MSB.from_path(game/'map/MapStudio'/f'{other}.msb')
        assert len(PAIRED_FLOORS[mid])==len(CONNECT_DISPLAY[mid])==len(SOURCE_FLOORS[mid])
        for floor,(name,bits) in zip(PAIRED_FLOORS[mid],CONNECT_DISPLAY[mid]):
            part,=[c for c in msb.collisions if c.name==floor]
            assert set(part.display_groups.to_sorted_bit_list())&set(bits),(mid,name,floor)


def test_connected_contexts_limit_source_groups(monkeypatch):
    """Synthetic floors (no game data): the source floor's groups are cut to the connection's groups and
    keep the source env; a floor the connection does not show is refused."""
    import dsconv.adjacent_visuals as A
    monkeypatch.setattr(A,'CONNECT_DISPLAY',{MAPS[0]:(('c0',(70,)),('c1',(70,127))),MAPS[1]:(('c2',(30,64)),('c3',(31,)))})
    monkeypatch.setattr(A,'PAIRED_FLOORS',{MAPS[0]:('f2','f3'),MAPS[1]:('f0','f1')})
    by_name={'f0':(group_words((30,)),16),'f1':(group_words((31,)),16),'f2':(group_words((70,90)),37),'f3':(group_words((127,)),55)}
    monkeypatch.setattr(A,'SOURCE_FLOORS',{MAPS[0]:('f0','f1'),MAPS[1]:('f2','f3')})
    monkeypatch.setattr(A,'VIEW_DISTANCES',{MAPS[0]:(80.,80.),MAPS[1]:(80.,80.)})
    monkeypatch.setattr(A,'source_contexts',lambda bundle,mid,names=None:[by_name[n]for n in(A.SOURCE_FLOORS[mid]if names is None else names)])
    assert A.connected_contexts(None,MAPS[0])==[(group_words((70,)),37),(group_words((127,)),55)]
    assert A.connected_contexts(None,MAPS[1])==[(group_words((30,)),16),(group_words((31,)),16)]
    by_name['f2']=(group_words((90,)),37)
    with pytest.raises(ValueError,match='outside the connection display groups'):
        A.connected_contexts(None,MAPS[0])


def test_select_uses_each_context_view_distance():
    """Synthetic chunks (no game data): a chunk 60 m past the zone is copied under an 80 m envelope, not under 45 m;
    one 40 m past it is copied under both. The default envelope stays VIEW_DISTANCE."""
    import dsconv.adjacent_visuals as A
    reach=A.JUMP_REACH+A.EYE_REACH
    def chunk(x):return (x,0.,0.,x+1,1.,1.,*[0]*6,*group_words((24,)),*[0]*4,F.CAT_MAP_PIECE)
    class Scene:
        def section(self,tag,fmt):return [chunk(1+reach+40),chunk(1+reach+60)]
    ctx=[(group_words((24,)),0)]*2;bounds=[(np.zeros(3),np.ones(3))]*2
    assert A.select(Scene(),ctx,bounds,(80.,45.))=={0:0b11,1:0b01}
    assert A.select(Scene(),ctx,bounds)=={0:0b11,1:0b11}
    assert A.VIEW_DISTANCE==80. and A.LIFT_VIEW_DISTANCE==0.
    assert A.VIEW_DISTANCES=={MAPS[0]:(80.,80.,0.,0.),MAPS[1]:(80.,80.)}


def test_copy_name_defaults_to_the_content_hash_and_pins_only_exact_content():
    sha='3b9b436219cf6bae68585d02304b06d58ce716d2609006906f3edc0140c6e7db'
    assert copy_name(sha)=='adj_3b9b436219cf6bae68585d02'
    pinned={sha:'adj_e8a87318ea6113619c856a7d'}
    assert copy_name(sha,pinned)=='adj_e8a87318ea6113619c856a7d'
    assert copy_name('0'*64,pinned)=='adj_'+'0'*24
    with pytest.raises(ValueError):copy_name(sha,{sha:'adj_'+'x'*28})


def test_lift_shaft_copies(tmp_path):
    """The lift (o1460): m10_02's GroupSwitch planes h7016B2/h7017B2 copy the m10_01 group-24 pieces around the upper
    shaft and the lift room. DS_LIFT_PREADJ is a bundle root whose two m10 maps are as the adjacent-visuals step reads
    them (before adjacent copies); the firelink-lift step runs on it first, as in the recipe."""
    preadj=os.environ.get('DS_LIFT_PREADJ');game=os.environ.get('DS_SOURCE_ROOT')
    tex3ds=Path(os.environ.get('TEX3DS', os.path.join(os.environ.get('DEVKITPRO', '/opt/devkitpro'), 'tools/bin/tex3ds')))
    if not preadj or not game or not tex3ds.is_file():
        pytest.skip('requires DS_LIFT_PREADJ, DS_SOURCE_ROOT and tex3ds')
    from dsconv import adjacent_visuals as AV
    from dsconv.gameplay import firelink_lift as FL
    preadj=Path(preadj);lift=tmp_path/'lift'/'maps';bundle=tmp_path/'bundle'
    FL.export(Path(game),preadj/'maps',lift,tmp_path/'cache',tex3ds)
    for mid in MAPS:
        d=bundle/'maps'/mid;d.mkdir(parents=True)
        for name in ('scene.dsm','lighting.dsl','collision.dsc'):
            src=lift/mid/name
            (d/name).symlink_to(src if src.is_file() else preadj/'maps'/mid/name)
        (d/'textures').symlink_to(preadj/'maps'/mid/'textures')
    report=AV.export(bundle,tmp_path/'out',FL.MAP)
    floors=[c['floor']for c in report['connections']]
    views=report['scope']['view_distances']
    assert views==[AV.VIEW_DISTANCE,AV.VIEW_DISTANCE,AV.LIFT_VIEW_DISTANCE,AV.LIFT_VIEW_DISTANCE]
    foreign=F.read_container((bundle/'maps'/FL.BURG/'scene.dsm').read_bytes(),F.SCENE_MAGIC,F.SCENE_VERSION)
    chunks=foreign.section('CHNK',F.CHUNK)
    box_lo,box_hi=np.array([-9.,10.,-116.]),np.array([5.,34.,-100.])
    for floor,active in (('h7016B2_0000',16),('h7017B2_0000',17)):
        k=floors.index(floor);ctx=report['contexts'][k]
        assert ctx[:4]==group_words((active,)) and ctx[4:8]==group_words((24,))
        mine=[r for r in report['records']if r['contexts']>>k&1]
        assert all(chunks[r['source_chunk']][12]>>24&1 for r in mine)
        assert any(np.all(np.array(chunks[r['source_chunk']][3:6])>=box_lo) and np.all(np.array(chunks[r['source_chunk']][:3])<=box_hi)
                   for r in mine)
        # the lift envelope (zone extent and the jump/eye reach, LIFT_VIEW_DISTANCE 0): nothing farther is copied
        lo,hi=(np.array(x) for x in report['scope']['source_zone_bounds'][k]);reach=AV.JUMP_REACH+AV.EYE_REACH+AV.LIFT_VIEW_DISTANCE
        assert all(np.all(np.array(chunks[r['source_chunk']][3:6])>=lo-reach) and np.all(np.array(chunks[r['source_chunk']][:3])<=hi+reach)
                   for r in mine)
    # the seam contexts keep the 80 m envelope: the same chunks as the old rule, recomputed here
    old_rule={}
    for k in (0,1):
        lo,hi=(np.array(x) for x in report['scope']['source_zone_bounds'][k]);reach=AV.JUMP_REACH+AV.EYE_REACH+80.
        groups=report['contexts'][k][4:8]
        for i,ch in enumerate(chunks):
            if ch[20]==F.CAT_MAP_PIECE and intersect(ch[12:16],groups) and np.all(np.array(ch[3:6])>=lo-reach) and np.all(np.array(ch[:3])<=hi+reach):
                old_rule[i]=old_rule.get(i,0)|1<<k
    assert {r['source_chunk']:r['contexts']&3 for r in report['records']if r['contexts']&3}==old_rule


@pytest.mark.parametrize('active,home,source,size,edge',[
    ('m10_01_00_00','m10_02_00_00','m10_cliff_01',256,False),
    ('m10_02_00_00','m10_01_00_00','m10_ivy_diteal_01',64,True)])
def test_pinned_copies_are_the_bytes_the_converter_writes(game_dir,tmp_path,active,home,source,size,edge):
    """The two copies whose production name is not their content's: encoded as the conversion of their home map does."""
    import hashlib,json
    from dsconv import textures as T
    from dsconv.gamedir import detect_game,find_map_sources
    from dsconv.material_source import tint_texture
    from dsconv.profiles import PROFILES
    root=Path(__file__).resolve().parents[2]
    tex3ds=Path(os.environ.get('DEVKITPRO','/opt/devkitpro'))/'tools/bin/tex3ds'
    if not tex3ds.is_file():pytest.skip('tex3ds not available')
    lib=T.TextureLibrary();files=find_map_sources(detect_game(game_dir),home)
    for path in files.tpf_binders:lib.add_binder(path)
    for path in files.loose_tpfs:lib.add_loose_tpf(path)
    image=tint_texture(T.decode_dds(lib.get(source).loader())[0],(.6000000238418579,)*3)
    assert T.image_has_alpha(image)==edge
    job=T.TextureJob('copy',F.TEX_DIFFUSE,size,size,edge,True,PROFILES['low'].etc1_quality,image,'copy',edge)
    result=T.Tex3dsConverter(tex3ds,tmp_path/'cache',1).convert_all([job],tmp_path)[0]
    sha=hashlib.sha256((tmp_path/f'{result.file}.t3x').read_bytes()).hexdigest()
    record=json.loads((root/'tools/build_system/ports/adjacent_visuals.json').read_text())['names'][active]
    contract=(root/'tools/build_system/asset_contract.json').read_text()
    assert f"maps/{active}/textures/{copy_name(sha,{r['sha256']:r['name'] for r in record})}.t3x" in contract

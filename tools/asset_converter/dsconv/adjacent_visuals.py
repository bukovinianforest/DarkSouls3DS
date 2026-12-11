"""Bounded visual-only source chunks in one DSM3 scene/streaming budget.

Copies existing verified vertex/index/texture bytes without simplifying or importing
NPCs, entities, collision, events or audio. Contexts keep both group namespaces and
source ENVL/LightBank/FogBank references separate. No second runtime scene owner.
Copied ENVL/LightBank/FogBank rows are re-exposed with the active map's LINF exposure and env
gain (one normalisation per frame); geometry, UV, normals and bindings stay byte copies.
"""
from pathlib import Path
import hashlib
import struct
import zlib
import numpy as np
from . import formats as F
from . import lighting_converter as L

CONTEXT=struct.Struct('<10I')
VERSION=3
REQUIRED=2
# Original source aperture floor edges (same numeric bindings as the player handoff).
APERTURES=(np.array([[-47.88339996,-33.58983612,9.44008446],[-46.67206573,-33.58985901,11.41604042]]),
           np.array([[-103.99468994,-33.70009613,41.30539703],[-105.00354004,-33.70009995,41.93579483]]))
# Camera 3.2m, probe .18m, focus lag1m, head1.5m: conservative feet/eye envelope.
EYE_REACH=3.2+.18+1+1.5
# Existing controller: vY=4.6, gravity=18, run=4.5. Cover retained zone during a jump.
JUMP_REACH=4.5*(2*4.6/18) + 4.6**2/(2*18)
VIEW_DISTANCE=80.
# The lift contexts' view: the zone extent plus the jump/eye reach only (no view envelope). A 45 m envelope (the
# game-wide draw distance) copied 133 chunks (5.43 MB LOD1) and Firelink's load preloaded 17.78 MiB of geometry,
# leaving 257 KiB linear: the bomb/gate presentation could not be allocated and the map refused to activate
# (Azahar, 2026-12-10, out/lift-20261210). The zone extent copies 25 chunks (1.85 MB).
LIFT_VIEW_DISTANCE=0.
MAPS=('m10_02_00_00','m10_01_00_00')
# m10_02 also has the lift o1460's GroupSwitch planes h7016B2/h7017B2 (the rider passes through them in the
# shaft): they show the m10_01 lift room and upper shaft (group 24). m10_01 gets no copies back from its lift
# room; it draws the posed o1460 instead (dsconv.gameplay.firelink_lift.export_burg_copy).
SOURCE_FLOORS={
 'm10_02_00_00':('h0030B2_0000','h0031B2_0000','h7016B2_0000','h7017B2_0000'),
 'm10_01_00_00':('h1070B1','h1127B1'),
}
# Original MSB ConnectCollision of each SOURCE_FLOORS entry: (name, display groups in the CONNECTED
# map's group namespace). What the source shows across a seam is bounded by this connection;
# tests/converter/test_adjacent_visuals.py checks the table against the local MSBs.
CONNECT_DISPLAY={
 'm10_02_00_00':(('h0030B2_0001',(70,)),('h0031B2_0001',(70,127)),('h7016B2_0001',(24,)),('h7017B2_0001',(24,))),
 'm10_01_00_00':(('h1070B1_0000',(30,64)),('h1127B1_0001',(31,))),
}
# View distance of each CONNECT_DISPLAY entry's copy envelope (select): the seam floors keep their 80 m.
VIEW_DISTANCES={
 'm10_02_00_00':(VIEW_DISTANCE,VIEW_DISTANCE,LIFT_VIEW_DISTANCE,LIFT_VIEW_DISTANCE),
 'm10_01_00_00':(VIEW_DISTANCE,VIEW_DISTANCE),
}
# The other map's floor each CONNECT_DISPLAY entry is seen through: its display groups (cut to the
# connection's) and env are the copied context. The seam floors pair with each other; the lift planes pair
# with the lift room floor h1024B1 (display group 24).
PAIRED_FLOORS={
 'm10_02_00_00':('h1070B1','h1127B1','h1024B1','h1024B1'),
 'm10_01_00_00':('h0030B2_0000','h0031B2_0000'),
}


def intersect(a,b):return any(x&y for x,y in zip(a,b))


def group_words(bits):
    out=[0]*4
    for b in bits:out[b//32]|=1<<(b%32)
    return tuple(out)


def source_contexts(bundle,mid,names=None):
    """(display groups, env) of mid's floors `names` (default SOURCE_FLOORS[mid]) from its collision.dsc."""
    c=F.read_collision((bundle/'maps'/mid/'collision.dsc').read_bytes());parts=c.section('CPRT',F.COLL_PART)
    result=[]
    for name in SOURCE_FLOORS[mid] if names is None else names:
        p=next((p for p in parts if p[0].split(b'\0')[0].decode()==name),None)
        if p is None or not any(p[1:5]) or p[9]<0:raise ValueError(f'missing source zone {mid}/{name}')
        result.append((p[1:5],p[9]))
    return result


def connected_contexts(bundle,mid):
    """Source-map contexts seen from mid's aperture floors: the paired source floor's display groups
    limited to the active floor's ConnectCollision display groups, with the source floor's env."""
    other=next(m for m in MAPS if m!=mid);result=[]
    if not len(SOURCE_FLOORS[mid])==len(CONNECT_DISPLAY[mid])==len(PAIRED_FLOORS[mid])==len(VIEW_DISTANCES[mid]):raise ValueError(f'{mid}: floor tables differ in length')
    for (groups,env),(name,bits) in zip(source_contexts(bundle,other,PAIRED_FLOORS[mid]),CONNECT_DISPLAY[mid]):
        shown=tuple(x&y for x,y in zip(groups,group_words(bits)))
        if not any(shown):raise ValueError(f'{mid}/{name}: paired source floor outside the connection display groups')
        result.append((shown,env))
    return result


def coverage_bounds(bundle, mid, contexts):
    parts=F.read_collision((bundle/'maps'/mid/'collision.dsc').read_bytes()).section('CPRT',F.COLL_PART)
    result=[]
    for groups,_ in contexts:
        rows=[p for p in parts if intersect(p[1:5],groups)]
        if not rows:raise ValueError('no source display-zone extent')
        result.append((np.min([p[10:13]for p in rows],axis=0),np.max([p[13:16]for p in rows],axis=0)))
    return result


def select(scene,contexts,bounds,views=None):
    """{chunk: context bits}; `views` is each context's view distance (default VIEW_DISTANCE for all)."""
    chunks=scene.section('CHNK',F.CHUNK);out={};views=views or (VIEW_DISTANCE,)*len(contexts)
    for i,ch in enumerate(chunks):
        if ch[20]!=F.CAT_MAP_PIECE:continue
        for k,(groups,env) in enumerate(contexts):
            if not intersect(ch[12:16],groups):continue
            # AABB Minkowski envelope covers any view ray from the certified
            # feet neighbourhood, all orbit directions and the context's far plane.
            lo=bounds[k][0]-(JUMP_REACH+EYE_REACH+views[k])
            hi=bounds[k][1]+(JUMP_REACH+EYE_REACH+views[k])
            if np.all(np.array(ch[3:6])>=lo) and np.all(np.array(ch[:3])<=hi):out[i]=out.get(i,0)|(1<<k)
    return out


def repack(scene,sections,blobs,version):
    w=F.ContainerWriter(F.SCENE_MAGIC,version)
    for tag,(raw,count) in sections.items():w.add_section(tag,raw,count)
    for pair in blobs:
        for raw in pair:w.add_blob(raw)
    _,_,offsets,_=w.layout();cells=[list(x)for x in scene]
    for i,c in enumerate(cells):c[3:5]=offsets[2*i:2*i+2]
    next(x for x in w.sections if x.tag=='CELL').payload=b''.join(F.CELL.pack(*x)for x in cells)
    return w.build()


def exposure(lighting):
    """(exposure s, env gain g) of one map's lighting.dsl: LCHR rows and LFOG colours are s * source,
    the scene's ENVL rows are 0.5 * g * cube fit and LCHR env_scale is env_mul * s / (0.5 * g)."""
    info=L.LIGHT_INFO.unpack(F.read_container(lighting,L.LIGHTING_MAGIC,L.LIGHTING_VERSION).section('LINF')[0][:L.LIGHT_INFO.size])
    if not all(np.isfinite(v) and v>0 for v in info[1:3]):raise ValueError(f'invalid map exposure {info[1:3]}')
    return info[1],info[2]


# One exposure per frame: a copied row is re-expressed in the active map's units, so a
# context copy and its native neighbours share the frame's normalisation.
def foreign_scale(active,foreign):
    (sa,ga),(sf,gf)=exposure(active),exposure(foreign);return sa/sf,ga/gf


def scale_env(row,rg):return (row[0],*(v*rg for v in row[1:13]),*row[13:])


def scale_char(row,rs,rg):return (row[0],*(v*rs for v in row[1:13]),*(v*rs/rg for v in row[13:16]),*row[16:19],*(v*rs for v in row[19:22]),*row[22:])


def scale_fog(row,rs):
    if any(v>=1 for v in row[4:7]):raise ValueError(f'FogBank row {row[0]}: clipped colour cannot be re-exposed')
    return (*row[:4],*(min(1.,v*rs)for v in row[4:7]),row[7])


def merge_lighting(active,foreign,part_names,prefix):
    a=F.read_container(active,L.LIGHTING_MAGIC,L.LIGHTING_VERSION);b=F.read_container(foreign,L.LIGHTING_MAGIC,L.LIGHTING_VERSION)
    secs={t:a.section(t)for t in a.sections};lights=list(a.section('LCHR',L.CHAR_LIGHT));fogs=list(a.section('LFOG',L.FOG_RECORD));zones=list(a.section('LWRL',L.LIGHT_ZONE))
    if any(z[0].startswith(prefix.encode())for z in zones):raise ValueError('active lighting already holds adjacent copies; use the original inputs')
    rs,rg=foreign_scale(active,foreign)
    def remap(rows,dest,index,fix):
        if index==65535:return index
        row=fix(rows[index])
        if row not in dest:dest.append(row)
        return dest.index(row)
    src_lights=b.section('LCHR',L.CHAR_LIGHT);src_fogs=b.section('LFOG',L.FOG_RECORD);found=set()
    light=lambda r:scale_char(r,rs,rg);fog=lambda r:scale_fog(r,rs)
    for z in b.section('LWRL',L.LIGHT_ZONE):
        name=z[0].split(b'\0')[0].decode()
        if name not in part_names:continue
        row=list(z);row[0]=F.fixed_str(prefix+name,16)
        row[1]=remap(src_lights,lights,z[1],light);row[2]=remap(src_fogs,fogs,z[2],fog);row[3]=remap(src_fogs,fogs,z[3],fog);zones.append(row);found.add(name)
    if found!=part_names:raise ValueError(f'missing source world-light bindings: {part_names-found}')
    info=list(a.section('LINF',L.LIGHT_INFO)[0]);info[4]=len(lights);info[5]=len(fogs);secs['LINF']=(L.LIGHT_INFO.pack(*info),1)
    for tag,fmt,rows in [('LCHR',L.CHAR_LIGHT,lights),('LFOG',L.FOG_RECORD,fogs),('LWRL',L.LIGHT_ZONE,zones)]:secs[tag]=(b''.join(fmt.pack(*r)for r in rows),len(rows))
    w=F.ContainerWriter(L.LIGHTING_MAGIC,L.LIGHTING_VERSION)
    for tag,(data,n)in secs.items():w.add_section(tag,data,n)
    return w.build()


def copy_name(sha:str,names:dict|None=None)->str:
    """Name of a copied texture whose name the active map already uses.

    The default is adj_ + the first 24 hex digits of the copied content's sha256. `names` maps a full
    content sha256 to a fixed name instead (an earlier bundle named the copy after content that a later
    pass rewrote); it applies only to exactly those bytes.
    """
    name=(names or {}).get(sha) or 'adj_'+sha[:24]
    if len(name.encode('ascii'))>=32:raise ValueError(f'texture name too long: {name}')
    return name


def export(bundle:Path,output:Path,mid:str,names:dict|None=None):
    other=next(m for m in MAPS if m!=mid);a_dir=bundle/'maps'/mid;b_dir=bundle/'maps'/other;out=output/'maps'/mid;out.mkdir(parents=True,exist_ok=True)
    raw=(a_dir/'scene.dsm').read_bytes();foreign=(b_dir/'scene.dsm').read_bytes();a=F.read_container(raw,F.SCENE_MAGIC,F.SCENE_VERSION);b=F.read_container(foreign,F.SCENE_MAGIC,F.SCENE_VERSION)
    if a.version!=2 or b.version!=2:raise ValueError('adjacent export requires original DSM2 inputs; do not append twice')
    active_ctx=source_contexts(bundle,mid);source_ctx=connected_contexts(bundle,mid);bounds=coverage_bounds(bundle,mid,active_ctx);selected=select(b,source_ctx,bounds,VIEW_DISTANCES[mid])
    a_light=(a_dir/'lighting.dsl').read_bytes();b_light=(b_dir/'lighting.dsl').read_bytes();_,env_ratio=foreign_scale(a_light,b_light)
    textures=list(a.section('TEXT',F.TEXTURE_ENTRY));materials=list(a.section('MATL',F.MATERIAL));parts=list(a.section('PART',F.PART));env=list(a.section('ENVL',F.ENV_LIGHT));chunks=list(a.section('CHNK',F.CHUNK));batches=list(a.section('BTCH',F.BATCH));cells=[list(x)for x in a.section('CELL',F.CELL)];texrefs=list(struct.unpack('<'+'H'*a.section('TREF')[1],a.section('TREF')[0]));contexts=[]
    prefix='b1_'if other==MAPS[1]else'b2_';bits=[0]*len(chunks);blobs=[tuple(raw[c[3+l]:c[3+l]+c[5+l]]for l in [0,1])for c in cells];texmap={};matmap={};partmap={};copies=[];source_parts=set();records=[]
    for k,((ag,_),(sg,e))in enumerate(zip(active_ctx,source_ctx)):
        source_env=scale_env(b.section('ENVL',F.ENV_LIGHT)[e],env_ratio);ei=len(env);env.append(source_env);contexts.append((*ag,*sg,ei,1001 if other==MAPS[1]else 1002))
    def texture(t):
        if t==65535:return t
        if t in texmap:return texmap[t]
        row=list(b.section('TEXT',F.TEXTURE_ENTRY)[t]);name=row[0].split(b'\0')[0].decode();p=b_dir/'textures'/f'{name}.t3x';content=p.read_bytes();sha=hashlib.sha256(content).hexdigest();newname=name
        for i,existing in enumerate(textures):
            if existing[0]==row[0] and tuple(existing)==tuple(row) and (a_dir/'textures'/f'{name}.t3x').is_file() and hashlib.sha256((a_dir/'textures'/f'{name}.t3x').read_bytes()).hexdigest()==sha:texmap[t]=i;return i
        if any(x[0]==row[0]for x in textures):newname=copy_name(sha,names);row[0]=F.fixed_str(newname,32)
        dest=out/'textures'/f'{newname}.t3x';dest.parent.mkdir(exist_ok=True);dest.write_bytes(content);copies.append(dict(source=str(p),file=str(dest.relative_to(output)),sha256=sha,bytes=len(content)));texmap[t]=len(textures);textures.append(tuple(row));return texmap[t]
    def material(i):
        if i not in matmap:
            row=list(b.section('MATL',F.MATERIAL)[i]);row[:3]=[texture(t)for t in row[:3]];row=tuple(row)
            if row not in materials:materials.append(row)
            matmap[i]=materials.index(row)
        return matmap[i]
    def part(i):
        if i not in partmap:
            row=list(b.section('PART',F.PART)[i]);name=row[0].split(b'\0')[0].decode();alias=prefix+name
            if len(alias)>=16:raise ValueError(f'world-light name overflow: {alias}')
            source_parts.add(name);row[0]=F.fixed_str(alias,32);partmap[i]=len(parts);parts.append(tuple(row))
        return partmap[i]
    source_chunks=b.section('CHNK',F.CHUNK);source_cells=b.section('CELL',F.CELL);source_batches=b.section('BTCH',F.BATCH)
    # One source chunk per new cell prevents unrelated geometry from being staged.
    for ci,context_bits in selected.items():
        ch=list(source_chunks[ci]);sc=source_cells[ch[16]];cb=[];vb=[];texture_refs=set();ranges=[];old_ranges=(ch[17:19],ch[23:25]);byte_records=[]
        for lod in [0,1]:
            first,count=old_ranges[lod];source_lod=lod
            if not count:first,count=old_ranges[0];source_lod=0
            records_lod=[];blob=bytearray();seen={};first_new=len(batches)
            for bi in range(first,first+count):
                row=list(source_batches[bi]);key=(row[3],row[4],row[1]);stride=F.VERTEX_STRIDE[row[1]]
                if key not in seen:
                    blob+=bytes(F.align(len(blob),16)-len(blob));seen[key]=len(blob);start=sc[3+source_lod]+row[3];blob+=foreign[start:start+row[4]*stride]
                rec=row[:];rec[0]=material(row[0]);rec[2]=lod;rec[3]=seen[key];texture_refs.update(t for t in materials[rec[0]][:3]if t!=65535);records_lod.append((row,rec))
            blob+=bytes(F.align(len(blob),16)-len(blob));vb.append(len(blob))
            for old,rec in records_lod:
                blob+=bytes(F.align(len(blob),4)-len(blob));rec[5]=len(blob);start=sc[3+source_lod]+old[5];blob+=foreign[start:start+old[6]*2];batches.append(tuple(rec))
            blob+=bytes(F.align(len(blob),16)-len(blob));cb.append(bytes(blob));ranges.append((first_new,len(records_lod)));byte_records.append(dict(source_lod=source_lod,bytes=len(blob)))
        ch[16]=len(cells);ch[17:19]=ranges[0];ch[19]=part(ch[19]);ch[23:25]=ranges[1];ch[25]=sum(batches[i][6]//3 for i in range(*[ranges[1][0],sum(ranges[1])]))
        refs=sorted(texture_refs);fc=len(chunks);chunks.append(tuple(ch));bits.append(context_bits);firsttex=len(texrefs);texrefs+=refs
        cells.append([sc[0],sc[1],REQUIRED,0,0,len(cb[0]),len(cb[1]),zlib.crc32(cb[0]),zlib.crc32(cb[1]),*vb,*ch[:6],fc,1,firsttex,len(refs)]);blobs.append(tuple(cb));records.append(dict(source_chunk=ci,new_chunk=fc,new_cell=len(cells)-1,contexts=context_bits,lods=byte_records))
    if len(textures)>65535 or len(materials)>65535 or len(parts)>65535:raise ValueError('DSM reference capacity')
    sections={t:a.section(t)for t in a.sections}
    info=list(a.section('INFO',F.MAP_INFO)[0]);info[19]=sum(ch[22]for ch in chunks)
    # Original source triangle count is unavailable per converted chunk: retain its
    # active-map value as provenance, not an invented adjacent unsimplified count.
    sections['INFO']=(F.MAP_INFO.pack(*info),1)
    for tag,fmt,rows in [('TEXT',F.TEXTURE_ENTRY,textures),('MATL',F.MATERIAL,materials),('ENVL',F.ENV_LIGHT,env),('CELL',F.CELL,cells),('CHNK',F.CHUNK,chunks),('BTCH',F.BATCH,batches),('PART',F.PART,parts)]:sections[tag]=(b''.join(fmt.pack(*x)for x in rows),len(rows))
    sections['TREF']=(struct.pack('<'+'H'*len(texrefs),*texrefs),len(texrefs));sections['VCTX']=(b''.join(CONTEXT.pack(*x)for x in contexts),len(contexts));sections['CCTX']=(struct.pack('<'+'I'*len(bits),*bits),len(bits))
    result=repack(cells,sections,blobs,VERSION);(out/'scene.dsm').write_bytes(result)
    lighting=merge_lighting(a_light,b_light,source_parts,prefix);(out/'lighting.dsl').write_bytes(lighting)
    return dict(map=mid,source_map=other,exposure=dict(active=exposure(a_light),foreign=exposure(b_light)),base_scene_sha256=hashlib.sha256(raw).hexdigest(),foreign_scene_sha256=hashlib.sha256(foreign).hexdigest(),scene_sha256=hashlib.sha256(result).hexdigest(),disk_delta=len(result)-len(raw),contexts=contexts,records=records,texture_copies=copies,required_geometry=sum(x['lods'][1]['bytes']for x in records),new_metadata=F.FILE_HEADER.unpack_from(result)[6]-a.meta_end,source_parts=sorted(source_parts),connections=[dict(floor=f,connect=n,display=list(d))for f,(n,d)in zip(SOURCE_FLOORS[mid],CONNECT_DISPLAY[mid])],scope=dict(source_zone_bounds=[[lo.tolist(),hi.tolist()]for lo,hi in bounds],jump_reach=JUMP_REACH,eye_reach=EYE_REACH,view_distance=VIEW_DISTANCE,view_distances=list(VIEW_DISTANCES[mid]),apertures=[x.tolist()for x in APERTURES]))

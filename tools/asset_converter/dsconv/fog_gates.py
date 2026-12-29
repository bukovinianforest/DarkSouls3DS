"""Shared finite fog profile and map-local source instances (FGX2).

Original FXR71 backing/smoke and FXR70 two-texture veil, using the first (near) FXR2117 LOD only.
No interpreter, progression changes or replacement art. See emitted limitations.
"""
from pathlib import Path
import hashlib,json,math,struct,zlib
import numpy as np
from .bomb_fxr import Reader,value
from .gamedir import map_file
from .map_zones import base_map

# Action70 is the main two-texture veil, NOT a distortion action. Layout:
# SoulsFormatsNEXT e25d1a5, ClusterAppearanceMultiTexBillboardActionData70.
class FogReader(Reader):
    def action(self,c):
        at=c['data']
        if not at or self.read('i',at)[0]!=70:return super().action(c)
        kind,size=self.read('ii',at)
        if self.integer(at+32)!=c['at'] or at+size>len(self.data):raise ValueError('invalid veil action')
        names=('Scale1X Scale1Y Scale2X Scale2Y RotX RotY RotZ RotSpeedX RotSpeedY RotSpeedZ '
               'Tex1UVOffsetX Tex1UVOffsetY Tex1UVScrollX Tex1UVScrollY '
               'Tex2UVOffsetX Tex2UVOffsetY Tex2UVScrollX Tex2UVScrollY '
               'Tex3UVOffsetX Tex3UVOffsetY Tex3UVScrollX Tex3UVScrollY '
               'Color1R Color1G Color1B Color1A Color2R Color2G Color2B Color2A').split()
        layout=('Duration:f DurationMult:f LifetimeVariance:f AttachedBool:i RenderDepth:f _:i '
                'TextureID1:i TextureID2:i TextureID3:i OrientationMode:i BlendMode:i Unk8:i').split()
        layout += [n+':F' for n in names]
        layout += ('Unk10:i _:i _:i _:i _:i _:i _:i _:i _:i Unk11:i Unk12:i Unk13:i '
                   'Unk14:f AlphaMode:i Saturation:f Unk17:i').split()
        fields={};pos=at+40
        for token in layout:
            name,typ=token.split(':');v=self.field(pos) if typ=='F' else self.read(typ,pos)[0]
            if name!='_':fields[name]=v
            pos+=16 if typ=='F' else 4
        if pos>at+size:raise ValueError('veil fields exceed record')
        return dict(kind=kind,at=at,fields=fields)

# Only bindings with an existing single-player runtime owner are exported.
# EMEVD11810090/11815390/16 and11015380/11010901; multiplayer is unsupported.
BINDINGS={
    'm18_01_00_00':((1811991,81802),(1811701,81805)),
    'm10_02_00_00':(),
    # Taurus entry/exit, then the Bell Gargoyle entry (11015390) and tower-door walls (both 11010001).
    'm10_01_00_00':((1011891,81005),(1011893,81006),(1011991,81003),(1011993,81004),
                    (1011701,81019),(1011703,81016)),  # the walls of light on the way (11010090)
}
FOG_WALLS=range(81000,82000) # FXR ids of the maps' own fog walls
REFERENCE=81802 # reviewed wall that lends its finer values to a wall outside the family (maps without reviewed gates)
UNREVIEWED=(81016,81019) # the Burg's walls of light: near enough to REFERENCE, like the walls of the other maps
MAX_GATES=12 # bounded records per active map; GPU pool uses actual count
PROFILE=struct.Struct('<2I5f') # local id, supported family, veil parameters
GATE=struct.Struct('<2I38fI') # FGX1 source fields followed by profile reference
HEADER=struct.Struct('<4s5I')

def script_bindings(game:Path,map_name):
    """(entity, FXR) of the fog walls a map without hand-written events shows a single player: its script switches them,
    and its constructor has not already removed them (the multiplayer walls)."""
    from soulstruct.darksouls1r.maps import MSB
    from . import emevd as V
    events=V.load(V.script_path(game,map_name));named=set()
    for inst in V.instances(events):
        named|={i.int(0) for i in events[inst.event].resolved(inst.args) if i.kind in ((2006,1),(2006,2))}
    named-=V.removed_effects(events)
    msb=MSB.from_path(game/map_file(map_name))
    return tuple((int(v.entity_id),int(v.vfx_id)) for v in msb.vfx if int(v.entity_id) in named and int(v.vfx_id) in FOG_WALLS)

def lent_bindings(game:Path,map_name):
    """The same for the wall of a neighbour that stands in this map too (map_seams.GATES): (the neighbour, its bindings)."""
    from .gameplay.map_events import gate
    from . import emevd as V
    lent=gate(map_name)
    if lent is None:return None,()
    other,started,_=lent;events=V.load(V.script_path(game,other))
    named={i.int(0) for inst in V.instances(events) if inst.event in started for i in events[inst.event].resolved(inst.args) if i.kind in ((2006,1),(2006,2))}
    return other,tuple(b for b in script_bindings(game,other) if b[0] in named)

def write_container(path,profiles,records):
    if len(records)>MAX_GATES or len(profiles)>MAX_GATES:raise ValueError('fog capacity exceeded')
    if bool(records)!=bool(profiles):raise ValueError('empty fog set must have no profiles')
    if any(len(p)!=PROFILE.size for p in profiles) or any(len(g)!=GATE.size for g in records):raise ValueError('invalid fog record size')
    ids=[PROFILE.unpack(p)[0] for p in profiles];keys=[GATE.unpack(g)[0] for g in records]
    if len(set(ids))!=len(ids) or len(set(keys))!=len(keys) or 0 in ids or 0 in keys:raise ValueError('duplicate/zero fog key')
    if any(GATE.unpack(g)[-1] not in ids for g in records):raise ValueError('invalid fog profile reference')
    payload=b''.join(profiles)+b''.join(records)
    path.write_bytes(HEADER.pack(b'FGX2',2,len(records),len(profiles),len(payload),zlib.crc32(payload))+payload)

def near_layers(r):
    result=[];seen=set()
    def transform(c,index):
        at=c['nodes'][index]
        if r.integer(at)!=38:raise ValueError('expected placement action')
        ident=r.integer(at+8)
        if ident==0:return np.zeros(3)
        child=r.container(r.integer(at+16))
        if ident!=35 or len(child['nodes'])!=6:raise ValueError('unsupported fog transform')
        v=[]
        for n in child['nodes']:
            if r.integer(n)!=7:raise ValueError('fog placement must be constant')
            v.append(r.read('f',n+8)[0])
        if any(v[3:]):raise ValueError('rotated nested fog layer unsupported')
        return np.array(v[:3])
    def walk(c,position):
        if c['at'] in seen:return
        seen.add(c['at'])
        for at in c['nodes']:
            kind=r.integer(at)
            if kind not in (37,38):continue
            ident=r.integer(at+8);child=r.container(r.integer(at+16));p=position
            if kind==37 and ident==2117:
                # Its first five EffectCall nodes are alternative distance LODs.
                first=r.container(r.integer(child['nodes'][0]+16));walk(first,p);continue
            if kind==37 and ident==2101:p=p+transform(child,5)
            if kind==37 and ident==2023:
                p=p+transform(child,14)
                action=r.action(r.node(child['nodes'][11]))
                if action and action['kind'] in (70,71):
                    if action['kind']==71:layer=next(x for x in r.layers() if x['action']['at']==action['at'])
                    else:
                        mod=child['modifier'];assert r.read('i',mod)[0]==2
                        duration,life,count,interval=r.read('ffif',mod+4)
                        layer=dict(action=action,interval=interval,cap=r.node(child['nodes'][10]))
                    result.append((layer,p.tolist()))
                continue
            if kind==37 and ident==2024:continue # local light child
            walk(child,p)
    rt=r.integer(8);walk(r.container(rt+120),np.zeros(3))
    return result

def source_layers(r):
    result=near_layers(r)
    if [x[0]['action']['kind'] for x in result]!=[71,70,71]:raise ValueError('unexpected near fog subset')
    return result

def gate_look(layers):
    """(veil parameters, instance values after position and yaw) of a wall whose three layers are the reviewed family;
    raises when any value lies outside what the runtime draws."""
    (sheet,sp),(veil,vp),(smoke,mp)=layers;sf=sheet['action']['fields'];mf=smoke['action']['fields'];ef=smoke['emitter']['fields']
    # Cluster action71 maps modes1 and2 to source-over in the original
    # resource callback (DSR 0x140ff1951). Simple action59 differs.
    if (sf['BlendMode'],mf['BlendMode'])!=(1,2):raise ValueError('fog blend outside verified action71 mapping')
    if (sf['OrientationMode'],mf['OrientationMode'])!=(2,1):raise ValueError('fog orientation outside finite adapter')
    frames=mf['AnimFrameTimeline']
    if (mf['AnimFrameSliceCountPerRow'],mf['AnimFrameTotalCount'])!=(8,64) or mf['AnimFrameInitial']['kind']!=28 or frames!={'kind':16,'times':(0.0,5.0),'values':(0.0,63.0)}:
        raise ValueError('fog atlas outside verified timeline')
    v=lambda f,k,default=0:value(f.get(k,{'kind':28}),default=default)
    if (sp[0],sp[2])!=(mp[0],mp[2]):raise ValueError('fog offset outside finite adapter')
    for f in [sf,mf]:
        if f['Duration']!=5 or f['DurationMult']!=1 or f['LifetimeVariance']!=0:raise ValueError('fog lifetime changed')
    if sheet['interval']!=1 or abs(smoke['interval']-1/12)>1e-7:raise ValueError('fog source intervals changed')
    a=sf['Color2A'];growth=mf['Scale2X'];alpha=mf['Color2A']
    if a['kind']!=4 or len(a['values'])!=4 or growth['kind']!=4 or len(growth['values'])!=2:raise ValueError('unsupported fog curves')
    if len(alpha['times'])!=2 or alpha['values']!=(0.0,1.0):raise ValueError('unsupported smoke opacity')
    def rand(f,key):
        field=f[key]
        if field['kind']!=25:raise ValueError('unsupported source random field')
        return field['values']
    vf=veil['action']['fields']
    if (vf['TextureID1'],vf['TextureID2'],vf['TextureID3'],vf['OrientationMode'],vf['BlendMode'])!=(20032,20032,0,2,4):raise ValueError('veil resources changed')
    if vf['Duration']!=6 or vf['DurationMult']!=1 or vf['LifetimeVariance']!=0 or veil['cap']!=5:raise ValueError('veil lifetime changed')
    if abs(veil['interval']-1.2)>1e-6 or vf['AttachedBool']!=1 or vf['RenderDepth']!=np.float32(-.1):raise ValueError('veil placement policy changed')
    if vp!=sp or v(vf,'Scale1X')!=v(sf,'Scale1X') or v(vf,'Scale1Y')!=v(sf,'Scale1Y'):raise ValueError('veil/backing shape mismatch')
    for key in ('Scale2X','Scale2Y','Color1R','Color1G','Color1B','Color1A'):
        if v(vf,key)!=1:raise ValueError('veil multiplier changed')
    for key in ('RotX','RotY','RotZ','RotSpeedX','RotSpeedY','RotSpeedZ','Tex1UVOffsetY','Tex2UVOffsetY','Tex1UVScrollX','Tex2UVScrollX'):
        if vf[key]['kind']!=28:raise ValueError('unexpected veil motion')
    if vf['Color2A']!={'kind':4,'times':(0.,3.,6.),'values':(0.,1.,0.)}:raise ValueError('veil alpha changed')
    if any(vf['Color2'+c]['values']!=(np.float32(200/255),)*3 for c in 'RGB'):raise ValueError('veil colour changed')
    for n in (1,2):
        if vf[f'Tex{n}UVOffsetX']!={'kind':25,'values':(1.,0.,2.)}:raise ValueError('veil phase changed')
    veil_params=[vf['Duration'],veil['interval'],v(vf,'Color2R'),v(vf,'Tex1UVScrollY'),v(vf,'Tex2UVScrollY')]
    if (sf['TextureID'],mf['TextureID'])!=(917,20035):raise ValueError('unsupported fog texture family')
    vals=[sp[1],v(sf,'Scale1X'),v(sf,'Scale1Y'),5,1,v(sf,'Color2R')]+list(a['times'])+list(a['values'])
    vals += [mp[1]]+[v(ef,'EmitterSize'+c) for c in 'XYZ']+[v(mf,'Scale1X'),5,smoke['interval']]+list(growth['values'])
    vals += list(rand(ef,'EmitterSpeed'))+list(rand(mf,'RotZ'))+list(rand(mf,'RotSpeedZ'))+[v(mf,'Color2R'),alpha['times'][1]]
    return veil_params,vals

def approximate_look(reader,reference):
    """A wall outside the reviewed family: its own offsets and sizes with the finer values of `reference`."""
    veil,vals=gate_look(source_layers(reference));vals=list(vals)
    layers=near_layers(reader)
    # Two walls (81401, 81510) back the fog with texture 313 instead of the uniform white 917.
    sheet=next((x for x in layers if x[0]['action']['kind']==71 and x[0]['action']['fields']['TextureID'] in (917,313)),None)
    smoke=next((x for x in layers if x[0]['action']['kind']==71 and x[0]['action']['fields']['TextureID']==20035),None)
    if not sheet:raise ValueError('fog wall without its backing sheet')
    size=lambda x,k:value(x[0]['action']['fields'].get(k,{'kind':28}),default=0)
    ratio=size(sheet,'Scale1X')/vals[1]
    vals[0],vals[1],vals[2]=sheet[1][1],size(sheet,'Scale1X'),size(sheet,'Scale1Y')
    vals[15]*=ratio                          # the smoke's emitter spans the wall
    if smoke:vals[14],vals[18]=smoke[1][1],size(smoke,'Scale1X')
    return veil,vals,sheet[1]

def convert(game:Path,out:Path,tex3ds:Path,cache:Path,map_name="m18_01_00_00"):
    from soulstruct.containers import Binder,TPF
    from soulstruct.darksouls1r.maps import MSB
    from PIL import Image
    from . import textures as T
    out.mkdir(parents=True,exist_ok=True);cache.mkdir(parents=True,exist_ok=True)
    bindings=BINDINGS[map_name] if map_name in BINDINGS else script_bindings(game,map_name)
    other,lent=lent_bindings(game,map_name);bindings+=lent
    used={};entries={}
    # An effect of the map wins over one of its block and over the common one; m18_01 holds REFERENCE.
    banks=[map_name[:6],'CommonEffects','m18_01'] if map_name in BINDINGS else [base_map(map_name)[:6],map_name[:3],'CommonEffects','m18_01']
    if lent:banks[2:2]=[base_map(other)[:6],other[:3]]
    for bank in (banks if bindings else []):
        path=game/f'sfx/FRPG_SfxBnd_{bank}.ffxbnd.dcx'
        if not path.exists():continue
        used[str(path)]=hashlib.sha256(path.read_bytes()).hexdigest()
        for e in Binder.from_path(path).entries:entries.setdefault(Path(e.name.replace('\\','/')).name,e.data)
    def read(name):
        b=entries[name];used[name]=hashlib.sha256(b).hexdigest();return b
    msb_path=game/map_file(map_name);msb=MSB.from_path(msb_path)
    used[str(msb_path)]=hashlib.sha256(msb_path.read_bytes()).hexdigest()
    placed=[*msb.vfx,*(MSB.from_path(game/map_file(other)).vfx if lent else ())]
    records=[];details=[];veils=[]
    for entity,fxr in bindings:
        event=next(x for x in placed if x.entity_id==entity)
        if event.vfx_id!=fxr:raise ValueError('source gate binding changed')
        region=event.attached_region
        reader=FogReader(read(f'f{fxr:07}.ffx'));why=None
        try:layers=source_layers(reader);(veil_params,look),offset=gate_look(layers),layers[0][1]
        except ValueError as e:
            if map_name in BINDINGS and fxr not in UNREVIEWED:raise
            why=str(e);layers=near_layers(reader)
            veil_params,look,offset=approximate_look(reader,FogReader(read(f'f{REFERENCE:07}.ffx')))
        if veil_params not in veils:veils.append(veil_params)
        profile=veils.index(veil_params)+1
        yaw=-math.radians(region.rotate.y)
        x,z=offset[0],-offset[2]
        pos=[region.translate.x+math.cos(yaw)*x+math.sin(yaw)*z,region.translate.y,-region.translate.z-math.sin(yaw)*x+math.cos(yaw)*z]
        vals=pos+[yaw]+look
        assert len(vals)==38 and all(math.isfinite(x) for x in vals)
        records.append(GATE.pack(entity,fxr,*vals,profile));details.append(dict(entity=entity,fxr=fxr,profile=profile,region=region.name,position=pos,yaw=yaw,layers=layers,approximated=why))
    write_container(out/'fog_gates.fgx',[PROFILE.pack(i+1,1,*p) for i,p in enumerate(veils)],records)
    jobs=[]
    # 917 is exactly uniform white RGBA; represent it with vertex colour.
    if bindings:
        white=TPF.from_bytes(read('s00917.tpf')).textures[0];wp,_=T.decode_dds(white.data)
        if not np.all(wp==255):raise ValueError('917 is no longer a constant white backing')
    for ident,size in ([(20032,128),(20035,256)] if bindings else []):
        t=TPF.from_bytes(read(f's{ident:05}.tpf')).textures[0];pixels,_=T.decode_dds(t.data)
        pixels=np.asarray(Image.fromarray(pixels).resize((size,size),Image.Resampling.LANCZOS))
        job=T.TextureJob(f'fog_{ident}',0,size,size,True,False,'medium',pixels)
        job.cache_key=hashlib.sha256(t.data+b'fog-fgx1').hexdigest();jobs.append(job)
    textures=T.Tex3dsConverter(tex3ds,cache/'textures',1).convert_all(jobs,out)
    header=['// Generated by dsconv.fog_gates: FGX2 supported near-LOD action70 profile.', '#pragma once',
        'namespace ds::visuals::fog_source {',
        'constexpr unsigned kFamily=1, kVeilTexture=20032, kSmokeTexture=20035;',
        'struct Veil { float life,interval,shade,scroll1,scroll2; };',
        '} // namespace ds::visuals::fog_source']
    (out/'fog_veil_source_tables.h').write_text('\n'.join(header)+'\n')
    report=dict(map=map_name,sources=used,gates=details,profiles=veils,
        bytes=(out/'fog_gates.fgx').stat().st_size,gpu_textures=sum(x.gpu_bytes for x in textures),
        format='FGX2 version2; FGX1 rejected, regenerate map-local payload',
        limitations=['Supported family only: near LOD backing917, action70 veil20032 sampled twice, smoke20035; light43 omitted',
          'PICA finite two-texture product; original named shader/HDR/gamma/lighting/soft-depth parity OPEN',
          'Uniform917 backing collapsed with 1-product(1-alpha); smoke deterministic cone/linear motion and floor atlas',
          'Unbound CP, multiplayer, Capra and basement instances are source inventory only'])
    (out/'fog-gates-manifest.json').write_text(json.dumps(report,indent=2));return report

if __name__=='__main__':
    import argparse
    p=argparse.ArgumentParser();p.add_argument('game',type=Path);p.add_argument('output',type=Path);p.add_argument('--tex3ds',required=True,type=Path);p.add_argument('--cache',required=True,type=Path)
    p.add_argument('--map',dest='map_name',default='m18_01_00_00')
    a=p.parse_args();report=convert(a.game,a.output,a.tex3ds,a.cache,a.map_name);print(json.dumps({k:v for k,v in report.items() if k!='gates'},indent=2))

"""Narrow native crow-return additions to an immutable accepted asset bundle.

Original mesh/material/old animation sections are preserved when adding the three
common nest motions. No asset format or unrelated conversion is changed.
"""
from pathlib import Path
from .. import formats as F
from ..validate import validate_character_bytes


def audit_source(game: Path) -> dict:
    from .sources import Sources
    from . import event_data as E
    from soulstruct.darksouls1r.maps import MSB
    from ..coords import game_point_to_runtime, game_yaw_to_runtime
    sources=Sources.open(game)
    result={'maps':{}}
    for name,events,region_id,destination in (
            ('m10_02_00_00',(11020020,11020021),1022120,1022121),
            ('m18_01_00_00',(11810150,),1812001,1812110)):
        script=E.load_script(sources,'event/'+name+'.emevd.dcx',name)
        msb=MSB.from_path(sources.path('map/MapStudio/'+name+'.msb'))
        def region(ident):
            r=next(x for x in msb.regions if x.entity_id==ident)
            if any(abs(float(v))>0.00001 for v in r.rotate):
                if ident==region_id:raise ValueError('nest region is no longer axis aligned')
            return dict(entity=ident,position=list(game_point_to_runtime(r.translate)),
                        yaw=game_yaw_to_runtime(r.rotate[1]),width=r.shape.width,
                        height=r.shape.height,depth=r.shape.depth)
        result['maps'][name]=dict(nest=region(region_id),destination=region(destination),
                                 events={str(i):[c.to_dict() for c in script.event(i).calls] for i in events})
    f=result['maps']['m10_02_00_00']['events'];a=result['maps']['m18_01_00_00']['events']
    def require(calls,name,**args):
        if not any(c['name']==name and all(c['args'].get(k)==v for k,v in args.items()) for c in calls):
            raise ValueError(f'crow source contract changed: {name} {args}')
    for calls in [f['11020020'],a['11810150']]:
        require(calls,'ForceAnimation',animation_id=7815,wait_for_completion=True)
        require(calls,'SetStandbyAnimationSettings',standby_animation=7816)
        require(calls,'ForceAnimation',animation_id=7817,wait_for_completion=True)
    require(f['11020020'],'WaitFrames',frames=3)
    require(f['11020021'],'Wait',seconds=20.0)
    require(f['11020021'],'PlayCutscene',cutscene_id=100230,move_to_region=1812110,game_map='UNDEAD_ASYLUM')
    require(f['11020021'],'PlayCutscene',cutscene_id=180130)
    require(f['11020021'],'EnableFlag',flag=11020000)
    require(a['11810150'],'PlayCutscene',cutscene_id=180126,move_to_region=1022121,game_map='FIRELINK_SHRINE')
    require(a['11810150'],'PlayCutscene',cutscene_id=100226)
    result['sources']=sources.manifest()
    return result


def source_header(data: dict) -> str:
    def f(x):return f'{float(x):.9f}f'
    text='#pragma once\n#include <cstdint>\n// Generated from original MSB and EMEVD by dsconv.gameplay.crow_return.\nnamespace ds::gameplay::crow_return_source {\n'
    text+='struct Region { uint32_t map,entity; float x,y,z,yaw,width,height,depth; };\n'
    for field,name in [('nest','kNests'),('destination','kDestinations')]:
        text+='inline constexpr Region '+name+'[]={\n'
        for mapname,mapid in [('m10_02_00_00',1002),('m18_01_00_00',1801)]:
            r=data['maps'][mapname][field]
            text+='    {%d,%d,%s},\n'%(mapid,r['entity'],','.join(f(x) for x in [*r['position'],r['yaw'],r['width'],r['height'],r['depth']]))
        text+='};\n'
    return text+'}\n'


def append_nest_motions(original: bytes, extra: bytes) -> bytes:
    old=F.read_container(original,F.CHAR_MAGIC,F.CHAR_VERSION)
    new=F.read_container(extra,F.CHAR_MAGIC,F.CHAR_VERSION)
    if old.section('INFO')[0]!=new.section('INFO')[0] or old.section('BONE')[0]!=new.section('BONE')[0]:
        raise ValueError('nest motions require the exact accepted player skeleton/quantization')
    added=new.section('ANIM',F.CHAR_ANIM)
    if {a[0] for a in added}!={7815,7816,7817} or len(added)!=3:
        raise ValueError('source nest motions must be exactly 7815/7816/7817')
    original_anims=old.section('ANIM',F.CHAR_ANIM)
    if any(a[0] in (7815,7816,7817) for a in original_anims):
        raise ValueError('nest motions already present; do not append twice')
    keys,kcount=old.section('KEYS');nk,nkc=new.section('KEYS')
    events,ecount=old.section('EVNT');ne,nec=new.section('EVNT')
    anims=original_anims+[(*a[:6],a[6]+len(keys),a[7]+ecount,*a[8:]) for a in added]
    rm=old.section('RMIX',F.CHAR_ROOT_MOTION,required=False) or [(0,0)]*len(original_anims)
    nrm=new.section('RMIX',F.CHAR_ROOT_MOTION,required=False) or [(0,0)]*len(added)
    motion,mc=old.section('RMOT',required=False) or (b'',0)
    nm,nmc=new.section('RMOT',required=False) or (b'',0)
    replacements={'ANIM':(b''.join(F.CHAR_ANIM.pack(*a) for a in anims),len(anims)),
                  'KEYS':(keys+nk,kcount+nkc),'EVNT':(events+ne,ecount+nec),
                  'RMIX':(b''.join(F.CHAR_ROOT_MOTION.pack(*a) for a in rm+[(a+mc,n) if n else (0,0) for a,n in nrm]),len(anims)),
                  'RMOT':(motion+nm,mc+nmc)}
    writer=F.ContainerWriter(F.CHAR_MAGIC,F.CHAR_VERSION)
    for tag in old.sections:
        payload,count=replacements.pop(tag,old.section(tag))
        writer.add_section(tag,payload,count)
    for tag,(payload,count) in replacements.items():
        if count:writer.add_section(tag,payload,count)
    result=writer.build()
    errors=validate_character_bytes(result)['errors']
    if errors:raise ValueError(errors)
    return result

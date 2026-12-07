"""Source-bound 11010111 actor and o1318 animation extension; no map-wide reconversion."""
from pathlib import Path
import argparse,json
from . import burg_encounters as B
from .. import character as C,animated_objects as A,textures as T
from ..profiles import PROFILES
from ..gameparam import scan_gameparam
from ..validate import validate_character_bytes

def extract(game: Path,out: Path):
    d=B.extract(game,out,parts=('c2550_0010',),treasure_parts=(),source_goals={'c2550':(255001,)})
    a=d['actors'][0]
    if (a['entity'],a['npc_param'],a['think_param'],a['goal'])!=(1010130,255001,255020,255001):raise ValueError('ambush source identity changed')
    a['spawn_policy']='EMEVD11010111: initial AI disabled; player attacked or region1012170; source7000/obj2'
    from .sources import Sources
    from . import event_data as E
    from soulstruct.darksouls1r.maps import MSB
    from .. import coords
    src=Sources.open(game);msb=MSB.from_path(src.path('map/MapStudio/m10_01_00_00.msb'))
    script=E.load_script(src,'event/m10_01_00_00.emevd.dcx','m10_01_00_00');event=script.event(11010111)
    calls=[c.to_dict() for c in event.calls]
    force=[c['args'] for c in calls if c['name']=='ForceAnimation']
    waits=[c['args'] for c in calls if c['name']=='Wait']
    if event.rest!='RestartOnRest' or [x['animation_id'] for x in force]!=[7000,2] or [x['entity'] for x in force]!=[1010130,1011318]:raise ValueError('source ambush animation/event binding changed')
    if [x['seconds'] for x in waits]!=[0.20000000298023224,4.0]:raise ValueError('source waits changed')
    anchor=next(r for r in msb.regions if r.entity_id==1012171)
    d['ambush_event']=dict(id=11010111,rest=event.rest,calls=calls,anchor_position=list(coords.game_point_to_runtime(anchor.translate)),anchor_yaw=coords.game_yaw_to_runtime(anchor.rotate.y))
    (out/'burg-alley-source.json').write_text(json.dumps(d,indent=2)+'\n')
    return d

def header(d):
    event=d['ambush_event']
    return B.header(d,'burg_ambush_source')+('namespace ds::gameplay::burg_ambush_source {\n'
        'constexpr uint32_t kEvent=11010111,kActor=1010130,kObject=1011318,kTrigger=1012170,kAnchor=1012171,kObjectState=61010518;\n'
        'constexpr float kDoorDelay=0.20000000298023224f,kObjActDelay=4.f;\n'
        f'constexpr float kAnchorYaw={event["anchor_yaw"]:.9f}f;\n'
        '}\n')

def preserve_object_surface(baseline:Path,converted:Path):
    """Extend source animations without changing accepted mesh/material/texture bytes."""
    from .. import formats as F
    import shutil
    old=(baseline/'o1318.dsa').read_bytes();new=(converted/'o1318.dsa').read_bytes()
    a=F.read_container(old,F.CHAR_MAGIC,F.CHAR_VERSION);b=F.read_container(new,F.CHAR_MAGIC,F.CHAR_VERSION)
    for tag in ('INFO','BONE','MATL','SBAT','VDAT','OACT','INST'):
        if a.section(tag)!=b.section(tag):raise ValueError(f'o1318 baseline geometry/binding changed: {tag}')
    writer=F.ContainerWriter(F.CHAR_MAGIC,F.CHAR_VERSION)
    for tag in b.sections:
        data,count=(a if tag=='TEXT' else b).section(tag);writer.add_section(tag,data,count)
    (converted/'o1318.dsa').write_bytes(writer.build())
    for row in a.section('TEXT',F.TEXTURE_ENTRY):
        name=row[0].split(b'\0',1)[0].decode()+'.t3x';shutil.copy2(baseline/name,converted/name)

def convert(game:Path,out:Path,cache:Path,tex3ds:Path,baseline:Path|None=None):
    d=extract(game,out/'source');tables,_=scan_gameparam(game);a=d['actors'][0]
    conv=T.Tex3dsConverter(tex3ds,cache/'textures',4)
    ids={0,200,201,202,203,2000,2004,2200,2250,9910,701,702,703,7000,3200,3210,3220}
    ids.update(a['offset']+c for c in (0,200,201,202,203,2000,2004,2200,2250,701,702,703));ids.update(a['attacks'])
    ids &= set(d['models']['c2550']['windows']['clips'])
    from .npc_animation_dependencies import required_clips,validate
    ids.update(required_clips(d,'c2550'))
    if 7000 not in ids:raise ValueError('source ambush animation missing')
    args=dict(behavior_variation=int(tables['NpcParam'].rows[a['npc_param']]['behaviorVariationId']),behavior_rows=tables['BehaviorParam'].rows,atk_rows=tables['AtkParam_Npc'].rows)
    inst=[(a['msb_part'],a['position_runtime'],a['yaw_runtime_rad'],tuple(a['draw_groups']),a['source_entity'],a['display_mask'])]
    char=out/'maps/m10_01_00_00/chars/c2550';r=C.convert_character(game/'chr','c2550',inst,char,conv,PROFILES['low'],tuple(sorted(ids)),combat=args)
    # Keep both original instances. Only this model's requested clips are extended;
    # source0 keeps its existing first-index contract, source2 is the ambush kick.
    from soulstruct.darksouls1r.maps import MSB
    m=MSB.from_path(game/'map/MapStudio/m10_01_00_00.msb');obj=A.load_object_binders(game/'obj','o1318');action,why=A.object_action(obj,tables['ObjActParam'].rows,0)
    if not action:raise ValueError(why)
    instances=[A.instance(p,[sum(1<<(b%32) for b in p.draw_groups.enabled_bits if b//32==i) for i in range(4)]) for p in m.objects if p.model.name=='o1318']
    from ..gamedir import detect_game,find_map_sources
    sources=find_map_sources(detect_game(game),'m10_01_00_00');lib=T.TextureLibrary()
    for path in sources.tpf_binders:lib.add_binder(path)
    for path in sources.loose_tpfs:lib.add_loose_tpf(path)
    def texture(name):
        s=lib.get(name);return s.loader() if s else None
    od=out/'maps/m10_01_00_00/objs/o1318';door=C.convert_character(None,'o1318',instances,od,conv,PROFILES['low'],(0,1,2),binders=obj,texture_source=texture,texel_scale=.25,obj_action=action)
    if baseline:preserve_object_surface(baseline/'objs/o1318',od)
    validations=[validate_character_bytes((p/f'{p.name}.dsa').read_bytes(),p) for p in (char,od)]
    if any(v['errors'] for v in validations):raise ValueError(validations)
    validate(d,'c2550',(char/'c2550.dsa').read_bytes())
    (out/'conversion.json').write_text(json.dumps(dict(actor=r.stats,door=door.stats,validation=validations),indent=2,default=str)+'\n')
    return d

def main():
    p=argparse.ArgumentParser();p.add_argument('--game-dir',type=Path,required=True);p.add_argument('--out',type=Path,required=True);p.add_argument('--cache',type=Path);p.add_argument('--tex3ds',type=Path);p.add_argument('--header',type=Path);p.add_argument('--baseline-map-dir',type=Path);a=p.parse_args()
    a.out.mkdir(parents=True,exist_ok=True);d=convert(a.game_dir,a.out,a.cache,a.tex3ds,a.baseline_map_dir) if a.tex3ds else extract(a.game_dir,a.out)
    if a.header:a.header.write_text(header(d))
if __name__=='__main__':main()

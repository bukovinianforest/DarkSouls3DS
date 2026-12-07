"""Explicit map-local source/export coverage, including unimplemented placements.

The supported slice is the existing upper Burg route. This inventory does not
enable later map content or turn a missing dependency into a substitute actor.
Owner flags are optional observation input and never change generated spawns.
"""
from pathlib import Path
from collections import Counter
from .. import formats as F
from . import burg_encounters as B
from . import npc_animation_dependencies as D
from . import npc_data as N, event_data as E
from .sources import Sources
from ..gameparam import scan_gameparam

EXISTING={'c2550_0010': 'EMEVD11010111/61010518 source door ambush',
          'c2792_0000': 'source Black Knight; permanent defeat11010861',
          'c2250_0000': 'source Taurus; permanent defeat11010901'}
UNSUPPORTED={
    'c2540_0007': 'EMEVD11015110 requires object1011103 destruction observation and source3000 startup',
    'c2550_0020': 'EMEVD11010120 requires rolling barrel1011102, source3006, VFX and hazard5020',
    **{p: 'EMEVD11015250 requires source9013/9060 standby lifecycle, gravity and distance-to-source-actor trigger'
       for p in ('c2500_0001','c2500_0008','c2500_0021','c2500_0025','c2500_0026','c2500_0027')},
}


def exported_instances(bundle):
    rows={}
    for path in sorted((bundle/'maps'/B.MAP/'chars').glob('*/*.dsa')):
        container=F.read_character(path.read_bytes())
        for row in container.section('INST',F.CHAR_INSTANCE):
            name=row[0].split(b'\0',1)[0].decode()
            if name in rows:raise ValueError(f'duplicate MSB character instance {name}')
            rows[name]=dict(model=path.stem,entity=row[9],position=list(row[1:4]),yaw=row[4],mask=row[10],
                            clip_ids={a[0] for a in container.section('ANIM',F.CHAR_ANIM)})
    return rows


def inventory(game, bundle, supported, *, state_flags=None):
    from soulstruct.darksouls1r.maps import MSB
    src=Sources.open(game);msb=MSB.from_path(src.path(f'map/MapStudio/{B.MAP}.msb'))
    tables,_=scan_gameparam(game);script=E.load_script(src,f'event/{B.MAP}.emevd.dcx',B.MAP)
    # Keep full event calls and guards, not a guessed entity-to-enable flag.
    bindings={}
    for p in msb.characters:
        found=[];entity=int(p.entity_id)
        if entity>0:
            for inst in script.instances:
                calls=script.resolved(inst)
                if any(entity==v for c in calls for v in c.args.values()):
                    found.append(dict(event=inst.event_id,slot=inst.slot,args=inst.args,calls=[c.to_dict() for c in calls]))
            for eid,event in script.events.items():
                if any(entity==v for c in event.calls for v in c.args.values()):
                    found.append(dict(event=eid,rest=event.rest,calls=[c.to_dict() for c in event.calls]))
        bindings[p.name]=found
    exported=exported_instances(bundle);actors={a['msb_part']:a for a in supported['actors']}
    source={p.name:p for p in msb.characters};facts={a['msb_part']:a for a in N.character_placements(msb)}
    unknown=set(exported)-set(source)
    if unknown:raise ValueError(f'exported characters without original MSB placement: {sorted(unknown)}')
    rows=[]
    for name,p in source.items():
        row=dict(facts[name]);entity=int(p.entity_id);model=p.model.name
        row.update(entity=entity,position_msb_exact=list(p.translate),rotation_msb_degrees_exact=list(p.rotate),
                   position_runtime_exact=[float(p.translate.x),float(p.translate.y),-float(p.translate.z)])
        npc=tables['NpcParam'].rows.get(p.character_id,{});think=tables['NpcThinkParam'].rows.get(p.ai_id,{})
        row.update(goal=think.get('battleGoalID'),animation_offset=npc.get('animIdOffset'),
                   npc_facts=N.npc_facts(tables,p.character_id),think_facts=N.think_facts(tables,p.ai_id),
                   equipment=N.chara_init_facts(tables,row['chara_init']) if row['chara_init'] else
                       'original FLVER display-mask equipment; no CharaInit override',
                   respawn='permanent' if npc.get('disableRespawn') else 'ordinary rest reset',
                   exported=name in exported,runtime_supported=name in actors or name in EXISTING,
                   required_animations=sorted(set(actors[name]['attacks'])|
                       set(D.resolve(model,actors[name]['offset'],set(supported['models'][model]['windows']['clips'])).values())) if name in actors else [],
                   required_projectile=25500 if name in actors and actors[name]['offset']==20000 else
                       25400 if name in actors and actors[name]['goal']==254002 else None,
                   source_events=bindings[name])
        if name=='c2250_0000':row['respawn']='permanent defeat via source boss flag11010901'
        if name in actors or name in EXISTING:
            row.update(classification='runtime-supported',reason=EXISTING.get(name,'source MSB placement and supported GOAL/animation dependencies'))
            if name in actors and not row['exported']:raise ValueError(f'missing required supported source placement {name}')
            if name in actors:
                a=actors[name];converted=exported[name]
                if converted['entity']!=entity or converted['model']!=model or converted['mask']!=(a['display_mask']|0x80000000):
                    raise ValueError(f'changed source identity/equipment {name}')
        elif name in UNSUPPORTED:
            row.update(classification='unsupported-required-source-event',reason=UNSUPPORTED[name])
        elif 1010900<=entity<=1010912:
            row.update(classification='source-conditional',reason='EMEVD11015070 disables until11010050; 11015071 kills on11015075/735')
        else:
            row.update(classification='outside-reviewed-route',reason='full m10_01 includes lower Burg, later encounters and special/quest actors; not admitted by this upper-route change')
        row['unsupported_dependencies']=[]
        if name in UNSUPPORTED:row['unsupported_dependencies'].append(UNSUPPORTED[name])
        row['projectile_source_dependencies']=[]
        if row['required_projectile'] is not None:
            bullet_id=row['required_projectile']
            while bullet_id!=-1:
                bullet=tables['Bullet'].rows[bullet_id]
                row['projectile_source_dependencies'].append(dict(
                    bullet=bullet_id,sfx={k:int(bullet[k]) for k in ('sfxId_Bullet','sfxId_Hit','sfxId_Flick')},
                    homing_angle=int(bullet['homingAngle'])))
                child=int(bullet['HitBulletID'])
                if child in {r['bullet'] for r in row['projectile_source_dependencies']}:
                    raise ValueError(f'{name}: cyclic source projectile dependency')
                bullet_id=child
            row['unsupported_dependencies'].append(
                'Original projectile SFX and native homing parameters are not bound by the existing port; '
                'ProjectilePool ballistic/combat contacts use the inherited generic projectile proxy. '
                'See projectile_source_dependencies for exact Bullet/SFX/homing identities.')
        if name in ('c2550_0008','c2550_0009'):
            if row['goal']!=255002:raise ValueError('tower crossbow source GOAL changed; re-audit close action')
            required={3010,3011,*range(13000,13006),*range(23000,23004)}
            row['required_animations']=sorted(set(row['required_animations'])|required)
            missing=sorted(required-exported.get(name,{}).get('clip_ids',set()))
            row['weapon_mode_action']=dict(source='3011 imports HKX3010, retaining local TAE66/233; effects5401/5402',
                adapter='NpcVariantAction on existing animation clock and OriginalHollow executor',
                missing_clips=missing,acceptance='asset inventory does not imply native gameplay acceptance')
            if missing:row['unsupported_dependencies'].append(f'Source weapon-mode clips missing: {missing}; append dsconv.gameplay.crossbow_variant before runtime admission.')
            row['unsupported_dependencies'].append('GOAL255002 low-HP heal3200 is a separate ESD action; weapon-mode capability does not bind it.')
        row['state_disabled']=None
        if state_flags is not None:
            flags=set(state_flags)
            if row['classification']=='source-conditional':row['state_disabled']=11015070 not in flags and 11010050 not in flags
            if name=='c2250_0000':row['state_disabled']=11010901 in flags
            if name=='c2792_0000':row['state_disabled']=11010861 in flags
        rows.append(row)
    counts=Counter(r['classification'] for r in rows)
    return dict(map=B.MAP,source_placements=len(rows),exported_placements=len(exported),
                runtime_supported_placements=sum(r['runtime_supported'] for r in rows),
                source_disabled_placements=sum(r['state_disabled'] is True for r in rows) if state_flags is not None else None,
                unsupported_placements=sum(r['classification']=='unsupported-required-source-event' for r in rows),
                partially_supported_placements=sum(r['runtime_supported'] and bool(r['unsupported_dependencies']) for r in rows),
                missing_required_dependencies=sum(bool(r['unsupported_dependencies']) for r in rows),
                classification_counts=dict(counts),placements=rows,sources=src.manifest())

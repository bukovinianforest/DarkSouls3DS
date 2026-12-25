"""Burg, Hellkite bridge and Parish garrison. Identity is MSB part plus optional Entity ID.

Anonymous parts get a deterministic *save key*, never an invented source Entity ID.
No Lua bytecode, source attack probability or combat normalization is changed here.
"""
from __future__ import annotations
import argparse, json, struct, zlib
from pathlib import Path
from .sources import Sources, binder_entry_name
from . import npc_data as N, item_data as I, event_data as E
from .melee_equipment import defense
from .. import coords
from ..gameparam import scan_gameparam, npc_display_mask

MAP='m10_01_00_00'
# Upper Burg route through Taurus, including the source tower and BK approaches.
# Conditional 1010900..14, the lower passage/church and unimplemented object-event
# actors remain separate source audit entries, never generic replacement NPCs.
PARISH_GARRISON = ('c2500_0034', 'c2500_0038', 'c2500_0039',
                  'c2550_0016', 'c2550_0030', 'c2550_0032', 'c2550_0033',
                  'c2550_0034', 'c2550_0035', 'c2550_0036', 'c2550_0037')
# Lower Parish passage, the road to the church and the church's upper floor: the first-visit
# placements only. Conditional 1010901..1010905 (EMEVD 11015070) and the church's Berenike,
# Balder and Channeler models stay out of this slice.
PARISH_CHURCH = ('c2500_0002', 'c2500_0003', 'c2500_0004', 'c2500_0005', 'c2500_0006',
                 'c2500_0007', 'c2500_0028', 'c2500_0029',
                 'c2550_0031', 'c2550_0045', 'c2550_0046', 'c2550_0047', 'c2550_0048',
                 'c2500_0040', 'c2500_0041', 'c2500_0042', 'c2500_0043', 'c2500_0044',
                 'c2500_0045', 'c2500_0047', 'c2500_0048', 'c2500_0049', 'c2500_0050')
BRIDGE_PARTS = ('c2550_0011', 'c2550_0012', 'c2550_0013', 'c2550_0014', 'c2550_0015',
                'c2550_0043', 'c2550_0044', 'c1201_0000', 'c1201_0001', 'c1201_0002')
PARTS=('c2540_0012','c2540_0015','c2540_0034',
       'c2540_0001','c2540_0002','c2540_0010','c2500_0020','c2500_0022','c2540_0000',
       'c2500_0000','c2500_0023','c2500_0046',
       'c2540_0003','c2540_0004','c2540_0005','c2540_0006','c2540_0008',
       'c2540_0011','c2540_0013','c2540_0023','c2540_0024','c2540_0025',
       'c2550_0001','c2550_0002','c2550_0003','c2550_0006',
       'c2550_0008','c2550_0009','c2550_0040','c2550_0041','c2550_0042') + BRIDGE_PARTS + PARISH_GARRISON + PARISH_CHURCH
# Parish corpses after the Alluring Skull, in route order: basement (Mystery Key, Large Soul), courtyard
# ledge (Knight Shield), Parish gate (Basement Key), church (Halberd, upper-floor Large Soul) and the
# altar (Fire Keeper Soul). o0500_0004 (Humanity, lot 1010040) stays out: EMEVD 11010400 slot 2 keeps it
# disabled inside jar object 1011502 until the jar is destroyed, and the jar is static scenery here.
PARISH_TREASURES=('o0500_0000','o0502_0012','o0502_0013','o0500_0011','o0500_0005','o0500_0033','o0504_0000')
TREASURES=('o0500_0029','o0500_0006','o0500_0024','o0500_0013','o0502_0010')+PARISH_TREASURES


def save_key(part: str, map_id: str = MAP) -> int:
    return 0x40000000 | (zlib.crc32((map_id+'/'+part).encode()) & 0x1fffffff)


def extract(game: Path, out: Path, *, map_id: str = MAP, parts=PARTS,
            treasure_parts=TREASURES, source_goals=None, local_attack_ranges=None) -> dict:
    from soulstruct.darksouls1r.maps import MSB
    from soulstruct.containers import Binder
    from ..character import parse_tae_ds1
    src=Sources.open(game)
    tables,_=scan_gameparam(src.root)
    src.path('paramdef/paramdef.paramdefbnd.dcx');src.path('param/GameParam/GameParam.parambnd.dcx')
    msb=MSB.from_path(src.path(f'map/MapStudio/{map_id}.msb'))
    event=E.load_script(src,f'event/{map_id}.emevd.dcx',map_id)
    source={p.name:p for p in msb.characters};facts={p['msb_part']:p for p in N.character_placements(msb)}
    models={};actors=[];variations=set();keys=set()
    for name in parts:
        p=source[name];f=facts[name];npc=tables['NpcParam'].rows[p.character_id];think=tables['NpcThinkParam'].rows[p.ai_id]
        model=p.model.name
        allowed=source_goals if source_goals is not None else {'c2500':(250000,250004), 'c2540':(254000,254001,254002),
                                                            'c2550':(255000,255001,255002,255006),
                                                            'c1201':(120100,)}
        if model not in allowed or think['battleGoalID'] not in allowed[model]:raise ValueError(f'{name}: unreviewed source goal')
        if source_goals is None:
            expected_entity = {'c2550_0042':1010200, 'c2550_0016':6010, 'c2500_0006':1010111}.get(name, -1)
            if p.entity_id != expected_entity:
                raise ValueError(f'{name}: source identity changed; re-audit event gates')
        key=int(p.entity_id) if p.entity_id>0 else save_key(name,map_id)
        if key in keys:raise ValueError('save key collision')
        keys.add(key);variation=npc['behaviorVariationId'];variations.add(variation)
        if model not in models:
            src.path(f'chr/{model}.chrbnd.dcx');src.path(f'chr/{model}.anibnd.dcx')
            windows=N.tae_attack_windows(src,model,tables,variation)
            tae=parse_tae_ds1(next(e.data for e in Binder.from_path(src.path(f'chr/{model}.anibnd.dcx')).entries if binder_entry_name(e).endswith('.tae')))
            guard=[e for e in tae.get(9910,[]) if e.type==0 and len(e.params)>=12 and struct.unpack_from('<3i',e.params)==(3,0,500)]
            models[model]=dict(windows=windows,guard_start=guard[0].start if guard else 0,guard_end=guard[0].end if guard else 0)
            from .npc_animation_dependencies import resolve
            required={clip for off in {int(tables['NpcParam'].rows[source[n].character_id]['animIdOffset'])
                                      for n in parts if source[n].model.name==model}
                      for clip in resolve(model,off,set(windows['clips'])).values()}
            models[model]['locomotion_events']={str(clip):[dict(type=e.type,start=e.start,end=e.end,params=e.params.hex())
                                                         for e in tae.get(clip,[])] for clip in sorted(required)}
        offset=int(npc['animIdOffset'])
        lo,hi=(local_attack_ranges or {}).get(model,(offset+3000,offset+3010))
        attacks=sorted(int(a) for a,v in models[model]['windows']['attack_windows'].items() if lo<=int(a)<=hi and any(e['ref_type']==0 for e in v))
        if model=='c2550' and offset==20000:
            # Crossbow uses TAE2/BehaviorParam projectile releases, not TAE1 blade windows.
            attack_tae=parse_tae_ds1(next(e.data for e in Binder.from_path(src.path('chr/c2550.anibnd.dcx')).entries if binder_entry_name(e).endswith('.tae')))
            attacks=sorted(clip for clip,events in attack_tae.items() if 23000<=clip<=23003 and
                           clip in models[model]['windows']['clips'] and any(e.type==2 and len(e.params)>=12 and
                           struct.unpack_from('<3i',e.params)[2]==400 for e in events))
            if attacks!=[23000,23001,23002,23003]:raise ValueError('source crossbow animation/TAE family changed')
        if model=='c2540':attacks.append(3008)  # common throw clip; source has no13008 HKX/TAE
        if not attacks or len(attacks)>15:raise ValueError(f'{name}: attack count exceeds existing bounded group')
        loot=[I.read_lot(tables,i).to_dict() for i in N.npc_facts(tables,p.character_id)['item_lots']]
        actors.append(dict(**f,save_key=key,source_entity=int(p.entity_id),display_mask=npc_display_mask(npc),souls=int(npc['getSoul']),
            hp=int(npc['hp']),offset=offset,goal=int(think['battleGoalID']),defense=defense(npc,True),eye=think['eye_dist'],fov=think['eye_angY'],
            stamina=npc['stamina'],stamina_regen=npc['staminaRecoverBaseVel'],guard=npc['physGuardCutRate'],guard_stability=npc['staminaGuardDef'],
            admirer=bool(think['thinkAttr_doAdmirer']),poise=npc['superArmorDurability'],poise_recovery=npc['superArmorRecoverCorrection'],
            no_respawn=bool(npc['disableRespawn']),radius=npc['hitRadius'],height=npc['hitHeight'],attacks=attacks,lots=loot,
            draw_groups=[sum(1<<(b%32) for b in p.draw_groups.enabled_bits if b//32==i) for i in range(4)],status='source identified; runtime acceptance pending',spawn_policy=('source 11010860 slot 6 permanently suppresses a defeated gatekeeper' if key==6010 else 'MSB placement')))
    attacks={}
    for row in tables['BehaviorParam'].rows.values():
        if row['variationId'] not in variations or row['refType']!=0:continue
        aid=int(row['refId']);a=tables['AtkParam_Npc'].rows.get(aid)
        if a:attacks[aid]=dict(id=aid,physical=a['atkPhys'],stamina=a['atkStam'],unblockable=bool(a['disableGuard']),magic=a['atkMag'],fire=a['atkFire'],lightning=a['atkThun'],attribute=a['atkAttribute'],poise=a['atkSuperArmor'],damage_level=a['dmgLevel'])
    # Source firebomb is a carrier -> expanding child, not an arrow or melee hit.
    bullet=tables['Bullet'].rows[25400];child=tables['Bullet'].rows[int(bullet['HitBulletID'])]
    attack_id=int(child['atkId_Bullet']);a=tables['AtkParam_Npc'].rows[attack_id]
    attacks[attack_id]=dict(id=attack_id,physical=a['atkPhys'],stamina=a['atkStam'],unblockable=bool(a['disableGuard']),magic=a['atkMag'],fire=a['atkFire'],lightning=a['atkThun'],attribute=a['atkAttribute'],poise=a['atkSuperArmor'],damage_level=a['dmgLevel'])
    crossbow=None
    if any(a['model']=='c2550' and a['offset']==20000 for a in actors):
        source_tae=parse_tae_ds1(next(e.data for e in Binder.from_path(src.path('chr/c2550.anibnd.dcx')).entries if binder_entry_name(e).endswith('.tae')))
        releases=[e for e in source_tae[23000] if e.type==2 and len(e.params)>=12]
        if len(releases)!=1:raise ValueError('source crossbow release changed')
        e=releases[0];dummy,_,judge=struct.unpack_from('<3i',e.params)
        rows=[(rid,r) for rid,r in tables['BehaviorParam'].rows.items() if r['variationId']==25500 and r['behaviorJudgeId']==judge and r['refType']==1]
        if len(rows)!=1 or rows[0][1]['refId']!=25500:raise ValueError('source crossbow BehaviorParam changed')
        bolt=tables['Bullet'].rows[25500]
        if bolt['numShoot']!=1 or bolt['HitBulletID']!=-1 or bolt['isPenetrate'] or bolt['isPenetrateMap']:
            raise ValueError('unsupported source crossbow projectile chain')
        aid=int(bolt['atkId_Bullet']);a=tables['AtkParam_Npc'].rows[aid]
        attacks[aid]=dict(id=aid,physical=a['atkPhys'],stamina=a['atkStam'],unblockable=bool(a['disableGuard']),magic=a['atkMag'],fire=a['atkFire'],lightning=a['atkThun'],attribute=a['atkAttribute'],poise=a['atkSuperArmor'],damage_level=a['dmgLevel'])
        crossbow=dict(clip=23000,time=e.start,dummy=dummy,judge=judge,behavior=rows[0][0],bullet=25500,attack=aid,
                      speed=bolt['initVellocity'],acceleration=bolt['accelInRange'],max_speed=bolt['maxVellocity'],
                      gravity=bolt['gravityInRange'],range=bolt['dist'],far_acceleration=bolt['accelOutRange'],
                      far_gravity=bolt['gravityOutRange'],lifetime=bolt['life'],radius=bolt['hitRadius'])
        vertical={int(tables['NpcThinkParam'].rows[a['think_param']]['eye_angX']) for a in actors
                  if a['model']=='c2550' and a['offset']==20000}
        if len(vertical)!=1:raise ValueError('mixed source crossbow vertical eye cones')
        crossbow['vertical_fov']=vertical.pop()
    tae=parse_tae_ds1(next(e.data for e in Binder.from_path(src.path('chr/c2540.anibnd.dcx')).entries if binder_entry_name(e).endswith('.tae')))
    releases=[e for e in tae[3008] if e.type==2 and len(e.params)>=12]
    if len(releases)!=1:raise ValueError('source throw release changed')
    release=releases[0];dummy,_,judge=struct.unpack_from('<3i',release.params)
    rows=[(rid,r) for rid,r in tables['BehaviorParam'].rows.items() if r['variationId']==25400 and r['behaviorJudgeId']==judge and r['refType']==1]
    if len(rows)!=1 or rows[0][1]['refId']!=25400 or bullet['numShoot']!=1 or child['HitBulletID']!=-1:raise ValueError('unsupported projectile chain')
    firebomb=dict(clip=3008,time=release.start,dummy=dummy,judge=judge,behavior=rows[0][0],bullet=25400,child=int(bullet['HitBulletID']),attack=attack_id,
        speed=bullet['initVellocity'],acceleration=bullet['accelInRange'],max_speed=bullet['maxVellocity'],gravity=bullet['gravityInRange'],range=bullet['dist'],
        far_acceleration=bullet['accelOutRange'],far_gravity=bullet['gravityOutRange'],lifetime=bullet['life'],radius=bullet['hitRadius'],
        launch_angle=bullet['shootAngleXZ'],blast_radius=child['hitRadius'],blast_max_radius=child['hitRadiusMax'],blast_spread=child['spreadTime'],blast_lifetime=child['life'])
    treasures=[]
    for name in treasure_parts:
        p=next(p for p in msb.objects if p.name==name);t=next(t for t in msb.treasures if t.treasure_part==p)
        ids=[getattr(t,f'item_lot_{i}') for i in range(1,6) if getattr(t,f'item_lot_{i}')>0]
        if len(ids)!=1 or t.is_hidden or t.is_in_chest:raise ValueError('unsupported treasure interaction')
        lot=I.read_lot(tables,ids[0]);slots=[s for s in lot.slots if s.base_point>0]
        if not lot.flag>0 or len(slots)!=1 or slots[0].item_id<=0 or slots[0].category not in I.PARAM_OF:raise ValueError('non-deterministic treasure')
        item=slots[0]
        treasures.append(dict(part=name,entity=int(p.entity_id),position=list(coords.game_point_to_runtime(p.translate)),lot=lot.lot_id,flag=lot.flag,item=item.item_id,count=item.count,category=('weapon','protector','accessory','goods').index(item.category),source_lot=lot.to_dict()))
    data=dict(map=map_id,actors=actors,models=models,firebomb=firebomb,attacks=list(attacks.values()),treasures=treasures,scripts=N.ai_scripts(src,map_id),sources=src.manifest(),
        excluded=['Conditional 1010900..1010914: EMEVD 11015070/11015071','c2550 firebomb/axe variants: outside selected slice','Later map/boss/merchant encounters','o0500_0023 references absent ItemLot 1010110; no fabricated reward'],
        save_key_policy='0x40000000 | (CRC32(map/part) & 0x1fffffff); source Entity ID stays -1; explicit numeric internal keys serialized in existing defeated/loot fields')
    if crossbow:data['crossbow']=crossbow
    if 'c2550_0042' in parts and map_id==MAP:
        gate=event.event(11015113)
        expected=[('DisableAI',{'character':1010200}),('EnableAI',{'character':1010200})]
        if gate.rest!='RestartOnRest' or any(not any(c.name==n and c.args==args for c in gate.calls) for n,args in expected):
            raise ValueError('source 11015113 activation ownership changed')
        region=next(c.args['region'] for c in gate.calls if c.name=='CharacterInsideRegion')
        distance=next(c.args['radius'] for c in gate.calls if c.name=='EntityWithinDistance')
        if region!=1012050 or distance!=5:raise ValueError('source 11015113 activation conditions changed')
        data['activation']=dict(entity=1010200,event=11015113,region=region,distance=distance,
                                calls=[c.to_dict() for c in gate.calls])
        data['excluded']=['Conditional 1010900..1010912: EMEVD 11015070/11015071',
                          'c2540_0007: EMEVD11015110 destructible object1011103/ForceAnimation dependency',
                          'c2550_0020: EMEVD11010120 object1011102 hazard/VFX dependency',
                          'Hanging entry Hollows: source9013/activation-event dependency',
                          'Church c2560/c2570/c2370 and Lautrec/Rhea/Oswald: models and quest events outside this slice',
                          'Lower Burg, subsequent map sections and quest actors outside supported upper route']
    if 'c2500_0006' in parts and map_id==MAP:
        # Passage ambush: the exact source call order is the runtime's state machine.
        expected=[('ThisEventFlagEnabled',{}),('<return>',{'value':None}),('DisableAI',{'character':1010111}),
                  ('Attacked',{'attacked_entity':1010111,'attacker':'PLAYER'}),
                  ('CharacterInsideRegion',{'character':'PLAYER','region':1012122}),
                  ('CharacterInsideRegion',{'character':'PLAYER','region':1012121}),
                  ('EnableAI',{'character':1010111}),('LastResult',{'condition_group':'AND_1'}),('<return>',{'value':None}),
                  ('SetNest',{'character':1010111,'region':1012120}),
                  ('AICommand',{'character':1010111,'command_id':10,'command_slot':0}),('ReplanAI',{'character':1010111}),
                  ('CharacterInsideRegion',{'character':'PLAYER','region':1012122}),
                  ('Attacked',{'attacked_entity':1010111,'attacker':'PLAYER'}),
                  ('AICommand',{'character':1010111,'command_id':-1,'command_slot':0}),('ReplanAI',{'character':1010111})]
        ambush=event.event(11015112)
        if ambush.rest!='RestartOnRest' or [(c.name,c.args) for c in ambush.calls]!=expected:
            raise ValueError('source 11015112 passage ambush changed')
        data['ambush']=dict(entity=1010111,event=11015112,wake_region=1012122,nest_trigger=1012121,
                            nest_region=1012120,command=10,calls=[c.to_dict() for c in ambush.calls])
    out.mkdir(parents=True,exist_ok=True);(out/'burg-encounters.json').write_text(json.dumps(data,indent=2)+'\n');return data


def header(d: dict, namespace: str = 'burg_encounter') -> str:
    f=lambda values:','.join(f'{float(x):.9f}f' for x in values)
    b=lambda x:'true' if x else 'false'
    lines=['// Generated by dsconv.gameplay.burg_encounters; source part identity and explicit save keys.', '#pragma once','#include "gameplay/combat/equipment_source_tables.h"','#include "asylum_source_tables.h"','#include <cstring>','namespace ds::gameplay::burg_encounter {',
      'struct Npc { const char* part; const char* model; int32_t entity; uint32_t key,mask,souls; combat_source::NpcVariant profile; uint8_t count; uint32_t clips[15]; float radius,height,guard_start,guard_end; };','inline constexpr Npc kNpcs[]={']
    for a in d['actors']:
        v=[a[k] for k in ('save_key','npc_param','think_param','goal','offset')]
        profile='{'+','.join(str(x) for x in v)+','+f([a['hp']])+',{'+f(a['defense'])+'},'+f([a['eye'],a['fov']])+','+b(a['no_respawn'])+','+f([a['stamina'],a['stamina_regen'],a['guard'],a['guard_stability']])+','+b(a['admirer'])+','+str(a['default_animation'] or 0)+','+f([a['poise'],a['poise_recovery']])+'}'
        m=d['models'][a['model']]
        lines.append('{"%s","%s",%d,%du,%d,%d,%s,%d,{%s},%s},'%(a['msb_part'],a['model'],a['source_entity'],a['save_key'],a['display_mask'],a['souls'],profile,len(a['attacks']),','.join(str(x) for x in a['attacks']),f([a['radius'],a['height'],m['guard_start'],m['guard_end']])))
    fields=('time','speed','acceleration','max_speed','gravity','range','far_acceleration','far_gravity','lifetime','radius','launch_angle','blast_radius','blast_max_radius','blast_spread','blast_lifetime')
    ints=('clip','dummy','judge','behavior','bullet','child','attack')
    lines+=['};','struct Firebomb { uint32_t '+','.join(ints)+'; float '+','.join(fields)+'; };',
        'constexpr Firebomb kFirebomb={'+','.join(str(d['firebomb'][k]) for k in ints)+','+f([d['firebomb'][k] for k in fields])+'};']
    if d.get('crossbow'):
        cb=d['crossbow'];ci=('clip','dummy','judge','behavior','bullet','attack');cf=('time','speed','acceleration','max_speed','gravity','range','far_acceleration','far_gravity','lifetime','radius','vertical_fov')
        lines+=['struct Crossbow { uint32_t '+','.join(ci)+'; float '+','.join(cf)+'; };',
                'constexpr Crossbow kCrossbow={'+','.join(str(cb[k]) for k in ci)+','+f([cb[k] for k in cf])+'};']
    if d.get('activation'):
        gate=d['activation']
        lines+=['struct Activation { uint32_t entity,event,region; float distance; };',
                'constexpr Activation kActivation={%d,%d,%d,%s};'%(gate['entity'],gate['event'],gate['region'],f([gate['distance']]))]
    if d.get('ambush'):
        am=d['ambush']
        lines+=['struct Ambush { uint32_t entity,event,wake_region,nest_trigger,nest_region; int32_t command; };',
                'constexpr Ambush kPassageAmbush={%d,%d,%d,%d,%d,%d};'%tuple(am[k] for k in ('entity','event','wake_region','nest_trigger','nest_region','command'))]
    lines+=['inline const Npc* byPart(const char* part) { if(part)for(const auto& n:kNpcs)if(!std::strcmp(n.part,part))return &n;return nullptr; }','inline const Npc* byKey(uint32_t key) { for(const auto& n:kNpcs)if(n.key==key)return &n;return nullptr; }']
    if namespace == 'burg_encounter':
        by_part = {row['msb_part']: row for row in d['actors']}
        for parts, name in ((BRIDGE_PARTS, 'kBridgeKeys'), (PARISH_GARRISON, 'kParishKeys'),
                            (PARISH_CHURCH, 'kChurchKeys')):
            if all(part in by_part for part in parts):
                keys = ','.join(f"{by_part[part]['save_key']}u" for part in parts)
                lines.append('constexpr uint32_t ' + name + '[]={' + keys + '};')
    lines.append('inline constexpr combat_source::NpcAttack kAttacks[]={')
    for a in d['attacks']:lines.append('{%d,%s,%s,%s,%d,%s,%d},'%(a['id'],f([a['physical'],a['stamina']]),b(a['unblockable']),f([a['magic'],a['fire'],a['lightning']]),a['attribute'],f([a['poise']]),a['damage_level']))
    lines+=['};','constexpr asylum_source::EnemyLootSlot kLootSlots[]={']
    cats={'none':0,'weapon':0,'protector':1,'accessory':2,'goods':3};rows=[];idx=0
    for a in d['actors']:
        for lot in a['lots']:
            slots=lot['slots'];rows.append((a['save_key'],lot['lot'],lot['get_item_flag'] or 0,idx,len(slots)))
            for s in slots:lines.append('{asylum_source::LootCategory(%d),%d,%d,%d,%d},'%(cats[s['category']],s['item'] or 0,s['count'],s['base_point'],s['slot_flag'] or 0))
            idx+=len(slots)
    lines+=['};','constexpr asylum_source::EnemyLootRow kLootRows[]={']+[('{%du,%d,%d,%d,%d},'%r) for r in rows]+['};','struct Treasure { const char* part; int32_t entity; float x,y,z; uint32_t lot,flag,item,count; uint8_t category; };','constexpr Treasure kTreasures[]={']
    for t in d['treasures']:lines.append('{"%s",%d,%s,%d,%d,%d,%d,%d},'%(t['part'],t['entity'],f(t['position']),t['lot'],t['flag'],t['item'],t['count'],t['category']))
    result='\n'.join(lines+['};','} // namespace ds::gameplay::burg_encounter',''])
    if namespace != 'burg_encounter':
        declaration='struct Npc { const char* part; const char* model; int32_t entity; uint32_t key,mask,souls; combat_source::NpcVariant profile; uint8_t count; uint32_t clips[15]; float radius,height,guard_start,guard_end; };'
        result=result.replace(declaration,'using Npc = burg_encounter::Npc;')
        result=result.replace('#include <cstring>','#include "burg_encounter_tables.h"\n#include <cstring>')
        result=result.replace('namespace ds::gameplay::burg_encounter','namespace ds::gameplay::'+namespace)
    return result


def convert_assets(game: Path,map_dir: Path,cache: Path,tex3ds: Path,d: dict,models: tuple[str,...]=('c2540','c2500','c2550')) -> dict:
    from .. import character as C, textures as T
    from ..profiles import PROFILES
    from ..validate import validate_character_bytes
    tables,_=scan_gameparam(game);converter=T.Tex3dsConverter(tex3ds,cache/'textures',4);report={}
    for model in models:
        if model not in d['models']:raise ValueError(f'unknown encounter model {model}')
        actors=[a for a in d['actors'] if a['model']==model]
        instances=[(a['msb_part'],a['position_runtime'],a['yaw_runtime_rad'],tuple(a['draw_groups']),a['source_entity'],a['display_mask']) for a in actors]
        available=set(d['models'][model]['windows']['clips']);clips={0,200,201,202,203,2000,2004,2200,2250,9910,701,702,703}
        if model in ('c1201','c2792'):clips.add(500)
        from .npc_animation_dependencies import required_clips, validate
        clips.update(required_clips(d,model))
        source_poses = {a['default_animation'] for a in actors if a.get('default_animation') is not None}
        if any(a['source_entity'] == 6010 for a in actors):
            source_poses.add(7100)
        if not source_poses.issubset(available):
            raise ValueError(f'{model}: missing source placement/lever animation {source_poses - available}')
        clips.update(source_poses)
        if model=='c2550':clips.update((3200,3210,3220))
        clips.update(c for a in actors for c in a['attacks'])
        # Source ESD reactions and locomotion, including offset lookup fallback.
        for a in actors:
            clips.update(a['offset']+c for c in (0,200,201,202,203,2000,2004,2200,2250,701,702,703) if a['offset']+c in available)
        clips={c for c in clips if c in available}
        variation={int(tables['NpcParam'].rows[a['npc_param']]['behaviorVariationId']) for a in actors}
        if len(variation)!=1:raise ValueError('mixed combat variation')
        combat=dict(behavior_variation=variation.pop(),behavior_rows=tables['BehaviorParam'].rows,atk_rows=tables['AtkParam_Npc'].rows)
        if model in ('c1201','c2792'):
            # Retain the source NpcParam body capsule. These ragdoll mappers do not
            # reconstruct the rat clavicle / Black Knight Ragdoll_R_Hand01.
            # Weapon TAE/dummy hit volumes are still exported and validated.
            combat['export_ragdoll']=False
        out=map_dir/'chars'/model
        result=C.convert_character(game/'chr',model,instances,out,converter,PROFILES['low'],tuple(sorted(clips)),combat=combat)
        validation=validate_character_bytes((out/f'{model}.dsa').read_bytes(),out)
        if validation['errors']:raise ValueError(validation)
        dependency=validate(d,model,(out/f'{model}.dsa').read_bytes()) if model in ('c2500','c2540','c2550') else []
        report[model]=dict(stats=result.stats,validation=validation,animation_dependencies=dependency,requested_clips=sorted(clips),instances=[a['msb_part'] for a in actors])
    return report


def main():
    p=argparse.ArgumentParser();p.add_argument('--game-dir',required=True,type=Path);p.add_argument('--out',required=True,type=Path);p.add_argument('--header',type=Path);p.add_argument('--map-dir',type=Path);p.add_argument('--cache',type=Path);p.add_argument('--tex3ds',type=Path);a=p.parse_args()
    d=extract(a.game_dir,a.out)
    if a.header:a.header.write_text(header(d))
    if a.map_dir:
        if not(a.cache and a.tex3ds):p.error('--map-dir requires --cache and --tex3ds')
        r=convert_assets(a.game_dir,a.map_dir,a.cache,a.tex3ds,d);(a.out/'npc-conversion.json').write_text(json.dumps(r,indent=2,default=str)+'\n')
if __name__=='__main__':main()

"""Offline source facts for supported Hollow variants and Knight physical combat.

No runtime format changes: the small typed tables are compiled into gameplay.
Damage normalization and native AI-goal approximations belong to gameplay, not these facts.
"""
from pathlib import Path
import argparse
import json
import struct
import hashlib
import ast
from .sources import Sources
from ..gameparam import scan_gameparam
from ..character import parse_tae_ds1, tae_full_imports_ds1
from .native_damage import extract as native_damage


def graph_value(row, value):
    """CalcCorrectGraph piecewise power interpolation; only used offline."""
    caps=[float(row[f'stageMaxVal{i}']) for i in range(5)]
    growth=[float(row[f'stageMaxGrowVal{i}']) for i in range(5)]
    if value<=caps[0]:return growth[0]
    if value>=caps[-1]:return growth[-1]
    for i in range(4):
        if value<=caps[i+1]:
            t=(value-caps[i])/(caps[i+1]-caps[i]);power=float(row[f'adjPt_maxGrowVal{i}'])
            v=t**power if power>0 else 1-(1-t)**abs(power)
            return growth[i]+(growth[i+1]-growth[i])*v
    raise ValueError('invalid graph')


def defense(row, npc=False):
    if npc:
        base=row['def_phys']
        return [base,base+row['def_blow'],base+row['def_slash'],base+row['def_thrust'],row['def_mag'],row['def_fire'],row['def_thunder']]
    base=row['defensePhysics']
    return [base,base*(1+row['defenseBlow']/100),base*(1+row['defenseSlash']/100),base*(1+row['defenseThrust']/100),row['defenseMagic'],row['defenseFire'],row['defenseThunder']]


def guard_resources(src):
    """ESD guard reaction selector/clip expressions, verified without dumping the whole script."""
    from soulstruct.darksouls1r.ezstate.esd import ChrESD
    from soulstruct.base.ezstate.esd.ezl_parser import decompile
    from soulstruct.base.ezstate.esd.esd_type import ESDType
    esd=ChrESD.from_path(src.path('chr/c0000.esd.dcx'))
    result=[]
    for state_id,action,base in ((83,1,140),(84,3,141),(85,4,142)):
        state=esd.state_machines[1][state_id]
        expressions=[]
        for command in state.enter_commands:
            command.args=[bytes(a) for a in command.args]
            expression=ast.parse(command.to_esp(ESDType.CHR).strip(),mode='exec').body[0].value
            if isinstance(expression,ast.Call) and isinstance(expression.func,ast.Name) and expression.func.id=='ChangeGeneralAnimCategorized':
                expressions.append(expression)
        if len(expressions)!=1:raise ValueError('source guard reaction animation command changed')
        kwargs={k.arg:k.value for k in expressions[0].keywords}
        expected=ast.parse(f'{base}+GetGuardMotionCategory(0)*5',mode='eval').body
        if ast.dump(kwargs.get('anim_id'))!=ast.dump(expected) or ast.literal_eval(kwargs['layer_index'])!=4:
            raise ValueError('source guard reaction motion/category changed')
        pending=list(esd.state_machines[1][76].conditions);found=False
        while pending:
            condition=pending.pop();pending.extend(condition.subconditions)
            if condition.next_state_id!=state_id:continue
            expression=ast.parse(decompile(bytes(condition.test_ezl),ESDType.CHR),mode='eval').body
            expected=ast.parse(f'GetGuardLevelAction()=={action}',mode='eval').body
            found|=ast.dump(expression)==ast.dump(expected)
        if not found:raise ValueError('source guard action/ESD state mapping changed')
        result.append(dict(esd_machine=1,state=state_id,action=action,base_clip=base,motion_category_multiplier=5))
    return result


# SpEffectParam fields that may differ from the neutral row 0 of a supported resident weapon
# effect: presentation, targeting and stacking metadata, neutral rates, and additive defense.
RESIDENT_DEFENSE={'physicsDiffence':0,'magicDiffence':4,'fireDiffence':5,'thunderDiffence':6}
RESIDENT_NEUTRAL={'iconId','spCategory','wepParamChange','conditionHp','effectEndurance','replaceSpEffectId',
                  'cycleOccurrenceSpEffectId','atkOccurrenceSpEffectId','addBehaviorJudgeId_condition',
                  'rayCastPassedTime','bloodDamageRate'}


def resident_defense(effect, neutral):
    """Defense offsets of a weapon's resident SpEffect; anything else must be inert."""
    result={}
    for field,value in effect.items():
        if value==neutral.get(field):continue
        if field in RESIDENT_DEFENSE:result[RESIDENT_DEFENSE[field]]=float(value);continue
        if field.startswith(('effectTarget','vowType')) or field in RESIDENT_NEUTRAL:continue
        if isinstance(value,float) and field.endswith('Rate') and value==1.0:continue
        raise ValueError(f'unsupported resident SpEffect field {field}={value}')
    if effect['bloodDamageRate'] not in (neutral['bloodDamageRate'],100):raise ValueError('resident bleed rate changed')
    return result


def bullet_chain(tables, first):
    """Bullet rows linked through HitBulletID. Only the reviewed straight, non-homing,
    constant-speed, single-shot ChainBullet shape is accepted."""
    result=[];bid=first;seen=set()
    while bid>0:
        if bid in seen:raise ValueError('cyclic bullet chain')
        seen.add(bid);b=tables['Bullet'].rows[bid];child=int(b['HitBulletID'])
        if not (b['initVellocity']==b['maxVellocity']==b['minVellocity']>0 and b['accelInRange']==b['accelOutRange']==0 and
                b['numShoot']==1 and b['shootAngle']==0 and b['homingAngle']==0 and b['FollowType']==0 and
                b['hitRadiusMax']<0 and b['expDelay']==0 and not b['isPenetrateMap'] and not b['isEndlessHit'] and
                b['isUseSharedHitList'] and b['EmittePosType']==(2 if result else 0) and
                b['launchConditionType']==(255 if child>0 else 0) and 0<b['life']<=5 and 0<b['hitRadius']<=1):
            raise ValueError(f'unsupported Bullet {bid} shape')
        result.append(dict(id=bid,attack=int(b['atkId_Bullet']),speed=b['initVellocity'],range=b['dist'],
                           gravity=b['gravityInRange'],far_gravity=b['gravityOutRange'],life=b['life'],
                           radius=b['hitRadius'],elevation=b['shootAngleXZ'],penetrate=bool(b['isPenetrate'])))
        bid=child
        if len(result)>32:raise ValueError('bullet chain too long')
    return result


def extract(game):
    from soulstruct.containers import Binder
    from soulstruct.darksouls1r.maps import MSB
    src=Sources.open(game)
    damage=native_damage(src.path('DarkSoulsRemastered.exe'))
    guard_reactions=guard_resources(src)
    src.path('paramdef/paramdef.paramdefbnd.dcx');src.path('param/GameParam/GameParam.parambnd.dcx')
    tables,_=scan_gameparam(src.root)
    msb=MSB.from_path(src.path('map/MapStudio/m18_01_00_00.msb'))
    goal_chunks=[]
    for binder in ('script/m18_01_00_00.luabnd.dcx','script/aiCommon.luabnd.dcx'):
        for e in Binder.from_path(src.path(binder)).entries:
            name=e.path.replace('\\','/').rsplit('/',1)[-1]
            if name in ('250000_battle.lua','250001_battle.lua','250004_battle.lua','255001_battle.lua','common_battle_func.lua','common_func2.lua'):
                goal_chunks.append(dict(binder=binder,name=name,sha256=hashlib.sha256(e.data).hexdigest()))
    for model in ('c2500','c2550'):
        src.path(f'chr/{model}.chrbnd.dcx');src.path(f'chr/{model}.anibnd.dcx')
    initial=tables['CharaInitParam'].rows[3001]
    equipment=[]
    from ..player import PLAYER_EQUIPMENT
    for wid,bone,bit in PLAYER_EQUIPMENT:
        r=tables['EquipParamWeapon'].rows[wid]
        if bone=='L_Weapon' and r['enableGuard'] and (r['properMagic'] or r['properFaith']):
            raise ValueError('supported guard requirements need unbound magic/faith fields')
        resident=[0.0]*7
        for field in ('residentSpEffectId','residentSpEffectId1','residentSpEffectId2'):
            if r[field]<0:continue
            effect=tables['SpEffectParam'].rows[r[field]]
            if effect['equipWeightChangeRate']!=1 or effect['allItemWeightChangeRate']!=1:
                raise ValueError('supported weapon needs unbound equipment-weight effects')
            for index,value in resident_defense(effect,tables['SpEffectParam'].rows[0]).items():resident[index]+=value
        equipment.append(dict(id=wid,base_physical=r['attackBasePhysics'],physical_block=r['physGuardCutRate'],
                              base_stamina=r['attackBaseStamina'],weapon_weight_rate=r['weaponWeightRate'],weight=r['weight'],
                              stability=r['staminaGuardDef'],enable_guard=r['enableGuard'],variation=r['behaviorVariationId'],
                              guard=[r[k] for k in ('physGuardCutRate','magGuardCutRate','fireGuardCutRate','thunGuardCutRate')],
                              strength_scaling=r['correctStrength'],dexterity_scaling=r['correctAgility'],
                              required_strength=r['properStrength'],required_dexterity=r['properAgility'],graph=r['correctType'],
                              model=int(r['equipModelId']),display_bit=bit,left=bone=='L_Weapon',
                              motion=int(r['wepmotionCategory']),special=int(r['spAtkcategory']),
                              guard_level=r['guardLevel'],guard_motion=r['guardmotionCategory'],
                              base_poise=r['saWeaponDamage'],resident_defense=resident))
    bnd=Binder.from_path(src.path('chr/c0000.anibnd.dcx'))
    tae_groups={}
    imports={}
    for group in (20,23,28,53,58,72):
        entry=next(e for e in bnd.entries if e.path.replace('\\','/').endswith(f'/a{group:02d}.tae'))
        tae_groups[group]=parse_tae_ds1(entry.data)
        imports.update({group*10000+k:v for k,v in tae_full_imports_ds1(entry.data).items()})
    motion_binder=Binder.from_path(src.path('chr/c0000_a5x.anibnd.dcx'))
    if not any(e.name.replace('\\','/').rsplit('/',1)[-1]=='a53_3300.hkx' for e in motion_binder.entries):
        raise ValueError('Broadsword source motion a53_3300.hkx absent')
    if imports.get(533301)!=533300:
        raise ValueError('Broadsword heavy continuation no longer imports 533300')
    if not any(e.name.replace('\\','/').rsplit('/',1)[-1]=='a58_4300.hkx' for e in motion_binder.entries):
        raise ValueError('Drake Sword source motion a58_4300.hkx absent')
    if any(imports.get(580000+clip)!=584300 for clip in (4301,4310)):
        raise ValueError('Drake Sword two-handed heavy continuations no longer import 584300')

    def resolved_motion(group, clip):
        aid=group*10000+clip
        seen=set()
        while True:
            g=aid//10000
            if g not in tae_groups:
                entry=next(e for e in bnd.entries if e.path.replace('\\','/').endswith(f'/a{g:02d}.tae'))
                tae_groups[g]=parse_tae_ds1(entry.data)
                imports.update({g*10000+k:v for k,v in tae_full_imports_ds1(entry.data).items()})
            if aid not in imports:break
            if aid in seen:raise ValueError('cyclic TAE animation import')
            seen.add(aid);aid=imports[aid]
        if aid//10000 not in tae_groups or aid%10000 not in tae_groups[aid//10000]:
            raise ValueError(f'unresolved source motion {aid}')
        return aid,tae_groups[aid//10000][aid%10000]
    armor=[]
    for slot in ('equip_Helm','equip_Armer','equip_Gaunt','equip_Leg'):
        rid=int(initial[slot]);a=tables['EquipParamProtector'].rows[rid]
        armor.append(dict(id=rid,defense=defense(a),weight=a['weight'],
                          poise=a['saDurability'],poise_recovery=a['corectSARecover']))
        for field in ('residentSpEffectId','residentSpEffectId2','residentSpEffectId3'):
            if a[field]<0:continue
            effect=tables['SpEffectParam'].rows[a[field]]
            if effect['equipWeightChangeRate']!=1 or effect['allItemWeightChangeRate']!=1:
                raise ValueError('Knight outfit needs unsupported equipment-weight effects')
    stats={k:int(initial[k]) for k in ('baseVit','baseWil','baseEnd','baseStr','baseDex','baseMag','baseFai','baseLuc')}
    graph=tables['CalcCorrectGraph'].rows[equipment[0]['graph']]
    knight=dict(stats=stats,source_hp=int(graph_value(tables['CalcCorrectGraph'].rows[100],stats['baseVit'])),
                strength_correction=graph_value(graph,stats['baseStr'])/100,
                dexterity_correction=graph_value(graph,stats['baseDex'])/100,
                natural_defense=graph_value(tables['CalcCorrectGraph'].rows[102],sum(stats.values())),
                armor_weight=sum(a['weight'] for a in armor),
                poise=sum(a['poise'] for a in armor),
                max_equipment_weight=damage['action_gradient']['equipment_load']['constants']['base']+
                    stats['baseEnd']*damage['action_gradient']['equipment_load']['constants']['per_endurance'])
    f32=lambda value:struct.unpack('<f',struct.pack('<f',value))[0]
    recovery=1.0
    for a in armor:recovery=f32(recovery*f32(1+a['poise_recovery']))
    knight['poise_recovery']=f32(damage['resources']['poise']['base_recovery_seconds']*recovery)
    graphs={str(i):{k:float(v) for k,v in tables['CalcCorrectGraph'].rows[i].items() if isinstance(v,(int,float))}
            for i in (equipment[0]['graph'],100,102)}
    player=[];bullets=[];links=[]
    for weapon in equipment:
        if weapon['left'] or weapon['motion'] not in (20,23,28):continue
        if weapon['graph']!=equipment[0]['graph']:raise ValueError('weapon requires a different scaling graph')
        behaviors={int(r['behaviorJudgeId']):(rid,r) for rid,r in tables['BehaviorParam_PC'].rows.items()
                   if r['variationId']==weapon['variation']}
        for clip in (3000,3001,3002,3300,3301,3800,3801,3810,3500,3600,3900,
                     3100,4000,4001,4002,4300,4301,4310,4100,4500,4600,4800,4801,4810,4900):
            group=(weapon['special'] or weapon['motion']) if clip in (3300,3301,4300,4301,4310) else weapon['motion']
            if group not in tae_groups:raise ValueError(f'unsupported special attack category {group}')
            motion_id,source_events=resolved_motion(group,clip)
            body_kick=clip in (3100,4100) and weapon['motion']!=28
            events=[e for e in source_events if e.type==(307 if body_kick else 1) and len(e.params)>=12]
            if body_kick and any(struct.unpack_from('<3i',e.params)[1:]!=(8,410 if clip==3100 else 420) for e in events):
                raise ValueError('unreviewed kick TAE307 dispatch')
            judges={struct.unpack_from('<3i',e.params)[2] for e in events}
            if len(judges)!=1:raise ValueError(f'unsupported multi-behavior player clip {clip}')
            judge=judges.pop();bid,b=behaviors[judge]
            if b['refType']!=0:raise ValueError('Knight motion must use AtkParam_Pc')
            aid=int(b['refId']);a=tables['AtkParam_Pc'].rows[aid]
            player.append(dict(weapon=weapon['id'],logical_clip=clip,requested_clip=group*10000+clip,
                               clip=motion_id if weapon['motion']==23 else group*10000+clip,judge=judge,behavior=bid,attack=aid,stamina=b['stamina'],
                               hit_windows=[[e.start,e.end] for e in events],
                               stamina_correction=a['atkStamCorrection'],unblockable=bool(a['disableGuard']),
                               physical_correction=a['atkPhysCorrection'],physical_add=a['atkPhys'],attribute=a['atkAttribute'],
                               poise_correction=a['atkSuperArmorCorrection'],damage_level=a['dmgLevel']))
            for e in source_events:
                if e.type!=2:continue
                dummy,_,judge=struct.unpack_from('<3i',e.params)
                bid,b=behaviors[judge]
                if b['refType']!=1:raise ValueError('player TAE2 must invoke a Bullet behavior')
                chain=bullet_chain(tables,int(b['refId']))
                attack={x['attack'] for x in chain}
                if len(attack)!=1:raise ValueError('bullet chain with several attacks')
                aid=attack.pop();a=tables['AtkParam_Pc'].rows[aid]
                first=next((i for i,x in enumerate(links) if x['id']==chain[0]['id']),None)
                if first is None:first=len(links);links.extend(chain)
                bullets.append(dict(weapon=weapon['id'],logical_clip=clip,clip=motion_id,time=e.start,dummy=dummy,
                                    judge=judge,behavior=bid,bullet=int(b['refId']),attack=aid,durability=b['mp'],
                                    link_first=first,link_count=len(chain),
                                    stamina_correction=a['atkStamCorrection'],unblockable=bool(a['disableGuard']),
                                    physical_correction=a['atkPhysCorrection'],physical_add=a['atkPhys'],attribute=a['atkAttribute'],
                                    poise_correction=a['atkSuperArmorCorrection'],damage_level=a['dmgLevel']))
    variants=[];variations=set()
    for part in msb.characters:
        if not part.model or part.model.name not in ('c2500','c2232','c2550'):continue
        npc=tables['NpcParam'].rows[int(part.character_id)];variations.add(int(npc['behaviorVariationId']))
        if part.entity_id>0:
            think=tables['NpcThinkParam'].rows[int(part.ai_id)]
            variants.append(dict(entity=part.entity_id,npc=int(part.character_id),model=part.model.name,think=int(part.ai_id),goal=think['battleGoalID'],
                                 offset=npc['animIdOffset'],idle_clip=max(0,int(part.default_animation)),hp=npc['hp'],no_respawn=bool(npc['disableRespawn']),
                                 defense=defense(npc,True),eye=think['eye_dist'],fov=think['eye_angY'],
                                 admirer=bool(think['thinkAttr_doAdmirer']),stamina=npc['stamina'],stamina_regen=npc['staminaRecoverBaseVel'],guard=npc['physGuardCutRate'],
                                 poise=npc['superArmorDurability'],poise_recovery=npc['superArmorRecoverCorrection']))
            variants[-1]['guard_stability']=npc['staminaGuardDef']
    c2550_tae=parse_tae_ds1(next(e.data for e in Binder.from_path(src.path('chr/c2550.anibnd.dcx')).entries if e.name.lower().endswith('.tae')))
    guards=[e for e in c2550_tae[9910] if e.type==0 and len(e.params)>=12 and struct.unpack_from('<3i',e.params)==(3,0,500)]
    if len(guards)!=1:raise ValueError('c2550 guard binding changed')
    guard=guards[0]
    attacks={}
    for b in tables['BehaviorParam'].rows.values():
        if b['variationId'] not in variations:continue
        if b['refType']==0:aid=int(b['refId'])
        elif b['refType']==1:
            bullet=tables['Bullet'].rows.get(int(b['refId']))
            if not bullet:continue
            aid=int(bullet['atkId_Bullet'])
        else:continue
        a=tables['AtkParam_Npc'].rows.get(aid)
        if not a:continue
        attacks[aid]=dict(id=aid,physical=a['atkPhys'],magic=a['atkMag'],fire=a['atkFire'],lightning=a['atkThun'],
                          attribute=a['atkAttribute'],stamina=a['atkStam'],unblockable=bool(a['disableGuard']),
                          poise=a['atkSuperArmor'],damage_level=a['dmgLevel'])
    a=tables['AtkParam_Npc'].rows[5110]
    attacks[5110]=dict(id=5110,physical=a['atkPhys'],magic=a['atkMag'],fire=a['atkFire'],lightning=a['atkThun'],
                       attribute=a['atkAttribute'],stamina=a['atkStam'],unblockable=bool(a['disableGuard']),
                       poise=a['atkSuperArmor'],damage_level=a['dmgLevel'])
    roll_classes=[]
    for cls in damage['resources']['movement']['supported_classes']:
        row=damage['resources']['movement']['class_rows'][cls]
        move=tables['MoveParam'].rows[row]
        roll_classes.append(dict(weight_class=cls,move_param=row,
            clips=[int(move[k]) for k in ('escapeF','escapeB','escapeL','escapeR')]))
    return dict(sources=src.manifest(),native_damage=damage,guard_reactions=guard_reactions,roll_classes=roll_classes,npc_guard=dict(clip=9910,judge=500,start=guard.start,end=guard.end),knight_init=3001,arrow_attack=int(tables['Bullet'].rows[25000]['atkId_Bullet']),equipment=equipment,armor=armor,knight=knight,graphs=graphs,goal_chunks=goal_chunks,player_motions=player,
                player_bullets=bullets,bullet_links=links,
                npc_variants=sorted(variants,key=lambda v:v['entity']),npc_attacks=[attacks[i] for i in sorted(attacks)])


def header(data):
    lines=['// GENERATED by dsconv.gameplay.melee_equipment. Source IDs, not gameplay normalization.',
           '#pragma once','#include <cstdint>','namespace ds::gameplay::combat_source {',
           f'constexpr uint32_t kArrowAttack = {data["arrow_attack"]};',
           'struct Equipment { uint32_t id; float physical, block, stability; bool can_guard; float guard[4], strength_scaling,dexterity_scaling; uint8_t required_strength,required_dexterity; float base_stamina; uint16_t model; uint8_t display_bit; bool left; uint8_t motion,special; float weapon_weight_rate,weight; uint8_t guard_level,guard_motion; float base_poise; float resident_defense[7]; };',
           'constexpr Equipment kEquipment[] = {']
    def floats(values):return ','.join(f'{float(v):.9f}f' for v in values)
    for r in data['equipment']:
        lines.append('    {%d, %.9ff, %.9ff, %.9ff, %s, {%s},%.9ff,%.9ff,%d,%d,%.9ff,%d,%d,%s,%d,%d,%.9ff,%.9ff,%d,%d,%.9ff,{%s}},'%(r['id'],r['base_physical'],r['physical_block'],r['stability'],'true' if r['enable_guard'] else 'false',floats(r['guard']),r['strength_scaling'],r['dexterity_scaling'],r['required_strength'],r['required_dexterity'],r['base_stamina'],r['model'],r['display_bit'],'true' if r['left'] else 'false',r['motion'],r['special'],r['weapon_weight_rate'],r['weight'],r['guard_level'],r['guard_motion'],r['base_poise'],floats(r['resident_defense'])))
    k=data['knight']
    lines+=['};','inline const Equipment* equipment(uint32_t id) { for(const auto& r:kEquipment)if(r.id==id)return &r; return nullptr; }',f'constexpr float kKnightSourceHp={k["source_hp"]}.0f;',
            f'constexpr uint8_t kKnightStrength={k["stats"]["baseStr"]}, kKnightDexterity={k["stats"]["baseDex"]};',
            f'constexpr float kKnightStrengthCorrection={k["strength_correction"]:.9f}f, kKnightDexterityCorrection={k["dexterity_correction"]:.9f}f;',
            f'constexpr float kKnightNaturalDefense={k["natural_defense"]:.9f}f;',
            f'constexpr float kKnightPoiseRecovery={k["poise_recovery"]:.9f}f;',
            f'constexpr float kKnightArmorWeight={k["armor_weight"]:.9f}f,kKnightMaxEquipmentWeight={k["max_equipment_weight"]:.9f}f;',
            'constexpr float '+','.join(f'kEquipLoad{label}={data["native_damage"]["action_gradient"]["equipment_load"]["constants"][key]:.9f}f'
                for label,key in (('Light','light'),('Medium','medium'),('Limit','limit')))+';',
            'struct Armor { uint32_t id; float defense[7],poise,poise_recovery; };','constexpr Armor kKnightArmor[] = {']
    for r in data['armor']:lines.append('    {%d,{%s},%.9ff,%.9ff},'%(r['id'],floats(r['defense']),r['poise'],r['poise_recovery']))
    lines+=['};','struct PlayerMotion { uint32_t clip, judge, behavior, attack; float stamina, physical_correction, physical_add; uint8_t attribute; float stamina_correction; bool unblockable; uint32_t weapon, logical_clip; float poise_correction; uint8_t damage_level; };','constexpr PlayerMotion kPlayerMotions[] = {']
    for r in data['player_motions']:lines.append('    {%d,%d,%d,%d,%.9ff,%.9ff,%.9ff,%d,%.9ff,%s,%d,%d,%.9ff,%d},'%(r['clip'],r['judge'],r['behavior'],r['attack'],r['stamina'],r['physical_correction'],r['physical_add'],r['attribute'],r['stamina_correction'],'true' if r['unblockable'] else 'false',r['weapon'],r['logical_clip'],r['poise_correction'],r['damage_level']))
    lines+=['};','// TAE2 InvokeBulletBehavior on a player clip: a ChainBullet whose links are kBulletLinks[link_first..+link_count).',
            'struct PlayerBullet { uint32_t weapon, logical_clip, clip, judge, behavior, bullet, attack; float time; uint16_t dummy; uint8_t link_first, link_count; float physical_correction, physical_add; uint8_t attribute; float stamina_correction; bool unblockable; float poise_correction; uint8_t damage_level; };',
            'constexpr PlayerBullet kPlayerBullets[] = {']
    for r in data['player_bullets']:lines.append('    {%d,%d,%d,%d,%d,%d,%d,%.9ff,%d,%d,%d,%.9ff,%.9ff,%d,%.9ff,%s,%.9ff,%d},'%(r['weapon'],r['logical_clip'],r['clip'],r['judge'],r['behavior'],r['bullet'],r['attack'],r['time'],r['dummy'],r['link_first'],r['link_count'],r['physical_correction'],r['physical_add'],r['attribute'],r['stamina_correction'],'true' if r['unblockable'] else 'false',r['poise_correction'],r['damage_level']))
    lines+=['};','// BulletParam kinematics; elevation is shootAngleXZ in degrees (negative = down).',
            'struct BulletLink { uint32_t id; float speed, range, gravity, far_gravity, life, radius, elevation; bool penetrate; };',
            'constexpr BulletLink kBulletLinks[] = {']
    for r in data['bullet_links']:lines.append('    {%d,%.9ff,%.9ff,%.9ff,%.9ff,%.9ff,%.9ff,%.9ff,%s},'%(r['id'],r['speed'],r['range'],r['gravity'],r['far_gravity'],r['life'],r['radius'],r['elevation'],'true' if r['penetrate'] else 'false'))
    lines+=['};','struct NpcVariant { uint32_t entity,npc,think,goal,offset; float hp,defense[7],eye,fov; bool no_respawn; float stamina,stamina_regen,guard,guard_stability; bool admirer; uint32_t idle_clip; float poise,poise_recovery; };','constexpr NpcVariant kNpcVariants[] = {']
    for r in data['npc_variants']:lines.append('    {%d,%d,%d,%d,%d,%.9ff,{%s},%.9ff,%.9ff,%s,%.9ff,%.9ff,%.9ff,%.9ff,%s,%d,%.9ff,%.9ff},'%(r['entity'],r['npc'],r['think'],r['goal'],r['offset'],r['hp'],floats(r['defense']),r['eye'],r['fov'],'true' if r['no_respawn'] else 'false',r['stamina'],r['stamina_regen'],r['guard'],r['guard_stability'],'true' if r['admirer'] else 'false',r['idle_clip'],r['poise'],r['poise_recovery']))
    lines+=['};','struct NpcAttack { uint32_t id; float physical, stamina; bool unblockable; float magic,fire,lightning; uint8_t attribute; float poise; uint8_t damage_level; };','constexpr NpcAttack kNpcAttacks[] = {']
    for r in data['npc_attacks']:lines.append('    {%d,%.9ff,%.9ff,%s,%.9ff,%.9ff,%.9ff,%d,%.9ff,%d},'%(r['id'],r['physical'],r['stamina'],'true' if r['unblockable'] else 'false',r['magic'],r['fire'],r['lightning'],r['attribute'],r['poise'],r['damage_level']))
    g=data['npc_guard'];n=data['native_damage']
    lines+=['};',f'constexpr uint32_t kNpcGuardClip={g["clip"]};',f'constexpr float kNpcGuardStart={g["start"]:.9f}f,kNpcGuardEnd={g["end"]:.9f}f;',
            'constexpr float kDamageRatio[4]={'+floats(n['ratio'])+'};',
            'constexpr float kDamageReduction[4]={'+floats(n['reduction_percent'])+'};',
            'inline const NpcAttack* npcAttack(uint32_t id) { for(const auto& r:kNpcAttacks)if(r.id==id)return &r; return nullptr; }',
            'inline const NpcVariant* npcVariant(uint32_t id) { for(const auto& r:kNpcVariants)if(r.entity==id)return &r; return nullptr; }',
            ]
    resources=n['resources'];sp=resources['stamina']
    lines += ['constexpr int kStaminaMinimum=%d;'%sp['minimum'],
              'constexpr float kSprintExhaustionSeconds=%.9ff;'%sp['locomotion_exhaustion_seconds'],
              'constexpr float kNativeStaminaRegen=%.9ff,kHeavyStaminaRegen=%.9ff,kOverloadStaminaRegen=%.9ff;'%(sp['base_regen'],sp['heavy_multiplier'],sp['overloaded_multiplier']),
              'constexpr float kPoiseRecoverySeconds=%.9ff;'%resources['poise']['base_recovery_seconds'],
              'constexpr uint32_t kRollMoveRows[]={'+','.join(str(i) for i in resources['movement']['class_rows'])+'};',
              'struct RollClass { uint8_t weight_class; uint32_t move_param,clips[4]; };',
              'constexpr RollClass kRollClasses[]={']
    lines += ['    {%d,%d,{%s}},'%(r['weight_class'],r['move_param'],','.join(str(i) for i in r['clips'])) for r in data['roll_classes']]
    lines += ['};','constexpr uint8_t kGuardActions[5][12]={']
    lines += ['    {'+','.join(str(i) for i in row)+'},' for row in resources['guard']['actions']]
    lines += ['};','} // namespace ds::gameplay::combat_source','']
    return '\n'.join(lines)


def main():
    ap=argparse.ArgumentParser();ap.add_argument('--game-dir',type=Path,required=True)
    ap.add_argument('--out',type=Path,default=Path('data/gameplay/asylum/melee_equipment.json'))
    ap.add_argument('--header',type=Path,default=Path('src/gameplay/combat/equipment_source_tables.h'))
    a=ap.parse_args();data=extract(a.game_dir)
    a.out.write_text(json.dumps(data,indent=2,sort_keys=True)+'\n');a.header.write_text(header(data))

if __name__=='__main__':main()

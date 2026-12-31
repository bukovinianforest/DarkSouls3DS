"""Offline source facts for supported Hollow variants and Knight physical combat.

No runtime format changes: the small typed tables are compiled into gameplay.
Player equipment rows: the pre-stage-1 items (player.PLAYER_EQUIPMENT, rows unchanged) plus every weapon
of the enabled weapon classes (weapon_class_source.ENABLED_GROUPS), see stage_one_items().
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
from .weapon_class_source import (CLASS_GROUPS, ENABLED_GROUPS, PARRY_CLIP_IS_ATTACK, RANGED_GROUPS, SHIELD_GROUPS, WHIP_GROUP, class_weapons,
                                  LEFT_HAND_JUDGE, LEFT_HAND_SELECTOR, MOTION_ROW_CLIPS, WEAPONS, pack_id,
                                  resolve_import, source_clip)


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


# Other channels a held weapon's resident effect may have. The poison rate and the stamina recovery are
# rows the runtime applies; the port has no toxic, bleed or curse build-up and no health drain, so those
# are named here and reported by resident_gaps().
RESIDENT_RATES={'registPoizonChangeRate':'poison_rate','staminaRecoverChangeSpeed':'stamina_recovery'}
RESIDENT_GAPS={'registIllnessChangeRate','registBloodChangeRate','registCurseChangeRate','changeHpPoint',
               'motionInterval','stateInfo','useSpEffectEffect'}


def resident_gaps(effect, neutral):
    """{field: value} of the resident channels the runtime does not apply."""
    return {f:effect[f] for f in sorted(RESIDENT_GAPS) if f not in ('motionInterval','stateInfo','useSpEffectEffect')
            and effect[f]!=neutral[f] and effect[f]!=1.0}


def resident_defense(effect, neutral):
    """Defense offsets of a weapon's resident SpEffect; anything else must be inert."""
    result={}
    for field,value in effect.items():
        if value==neutral.get(field):continue
        if field in RESIDENT_DEFENSE:result[RESIDENT_DEFENSE[field]]=float(value);continue
        if field in RESIDENT_RATES or field in RESIDENT_GAPS:continue
        if field.startswith(('effectTarget','vowType')) or field in RESIDENT_NEUTRAL:continue
        if isinstance(value,float) and field.endswith('Rate') and value==1.0:continue
        raise ValueError(f'unsupported resident SpEffect field {field}={value}')
    if effect['bloodDamageRate'] not in (neutral['bloodDamageRate'],100):raise ValueError('resident bleed rate changed')
    return result


def _single_shot(b):
    return (b['numShoot']==1 and b['shootAngle']==0 and b['homingAngle']==0 and b['FollowType']==0 and b['expDelay']==0 and
            not b['isEndlessHit'] and b['gravityInRange']==0 and 0<b['life']<=5)


def bullet_sphere(b):
    """A Bullet that is a standing damage sphere: no travel (speed 0, or an initial speed the 0 maximum
    clamps away), radius hitRadius growing to hitRadiusMax over spreadTime, for `life` seconds."""
    return _single_shot(b) and b['maxVellocity']==0 and b['accelInRange']==0 and b['HitBulletID']<0 and b['atkId_Bullet']>0 and \
        all(b[f'spEffectId{i}']<=0 for i in range(5)) and 0<b['hitRadius']<=5


def bullet_chain(tables, first):
    """(kind, links) of the Bullet a player clip launches, linked through HitBulletID. Reviewed shapes:
    'chain'  - a straight, non-homing, constant-speed, single-shot ChainBullet (Drake Sword);
    'beam'   - one straight shot that accelerates to maxVellocity without gravity, damaging on contact
               (own AtkParam) or, with atkId 0, through the sphere its HitBulletID leaves;
    'sphere' - bullet_sphere() at the launching dummy.
    Anything else raises."""
    b=tables['Bullet'].rows[first]
    def link(bid,b):
        return dict(id=bid,attack=int(b['atkId_Bullet']),speed=b['initVellocity'],range=b['dist'],
                    gravity=b['gravityInRange'],far_gravity=b['gravityOutRange'],life=b['life'],
                    radius=b['hitRadius'],elevation=b['shootAngleXZ'],penetrate=bool(b['isPenetrate']))
    def sphere(b):
        return dict(blast_radius=b['hitRadius'],blast_max_radius=max(b['hitRadius'],b['hitRadiusMax']),
                    blast_spread=b['spreadTime'] if b['hitRadiusMax']>0 else 0.0,blast_life=b['life'])
    if bullet_sphere(b):
        return 'sphere',[dict(link(first,b),speed=0.0,**sphere(b))]
    if _single_shot(b) and b['accelInRange']>0 and 0<b['initVellocity']<b['maxVellocity'] and b['hitRadius']<=1 and \
            b['shootAngleXZ']==0 and not b['isPenetrate'] and not b['isPenetrateMap']:
        beam=dict(link(first,b),acceleration=b['accelInRange'],max_speed=b['maxVellocity'])
        child=int(b['HitBulletID'])
        if child<0 and beam['attack']>0:return 'beam',[beam]
        if child>0 and beam['attack']==0 and bullet_sphere(tables['Bullet'].rows[child]):
            c=tables['Bullet'].rows[child]
            return 'beam',[dict(beam,attack=int(c['atkId_Bullet']),hit_bullet=child,**sphere(c))]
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
        result.append(link(bid,b))
        bid=child
        if len(result)>32:raise ValueError('bullet chain too long')
    return 'chain',result


NO_DISPLAY_BIT = 0xFF              # Equipment.display_bit of a weapon with no c0000 mesh (drawn from its pack)
NO_PACK_BIT = 0xFF                 # Equipment.pack_bit of a weapon baked into c0000 (player.PLAYER_EQUIPMENT)
MELEE_GROUPS = frozenset(CLASS_GROUPS) - frozenset(SHIELD_GROUPS) - frozenset(RANGED_GROUPS)
FIST_GROUP = 42                    # its left-hand strikes are TAE307 PCBehavior type 128, not 2
# Row order of the pre-stage-1 generator; every weapon keeps it (kPlayerMotions is searched, not indexed).
MOTION_ROW_ORDER = (3000, 3001, 3002, 3300, 3301, 3800, 3801, 3810, 3500, 3600, 3900,
                    3100, 4000, 4001, 4002, 4300, 4301, 4310, 4100, 4500, 4600, 4800, 4801, 4810, 4900)
assert sorted(MOTION_ROW_ORDER) == sorted(MOTION_ROW_CLIPS)
LEGACY_TAE_GROUPS = (20, 23, 28, 53, 58, 72)   # groups the pre-stage-1 rows were read from
SPECIAL_OVERRIDE_CLIPS = (3300, 3301, 4300, 4301, 4310)   # pre-stage-1 rule: special group only for heavies


def _legacy_weapons():
    from ..player import PLAYER_EQUIPMENT
    return frozenset(wid for wid, _, _ in PLAYER_EQUIPMENT)


# The first pack weapons and shields; their rows keep their place behind PLAYER_EQUIPMENT.
FIRST_PACK_ITEMS = (100000, 310000, 350000, 355000, 601000, 700000, 701000, 751000, 800000, 801000, 802000, 809000,
                    852000, 1000000, 1001000, 1100000, 1400000, 1402000, 1403000, 1405000, 1409000, 1451000, 1460000,
                    1462000, 1474000, 1478000)


def stage_one_items(enabled=ENABLED_GROUPS):
    """(weapon id, left hand, c0000 display bit) of every kEquipment row, in emission order: the items
    that existed before the packs (player.PLAYER_EQUIPMENT: swords, bow, shields; rows unchanged), then
    FIRST_PACK_ITEMS, then every other weapon of the `enabled` motion groups, ascending id.
    Pack items have no c0000 mesh (NO_DISPLAY_BIT); the hand follows the class (shields left)."""
    from ..player import PLAYER_EQUIPMENT
    items = [(wid, bone == 'L_Weapon', bit) for wid, bone, bit in PLAYER_EQUIPMENT]
    known = {wid for wid, _, _ in items}
    new = {w for group in enabled for w in class_weapons(group)} - known
    new = [w for w in FIRST_PACK_ITEMS if w in new] + sorted(new - set(FIRST_PACK_ITEMS))
    return items + [(w, WEAPONS[w].motion in SHIELD_GROUPS, NO_DISPLAY_BIT) for w in new]


def pack_fields(wid):
    """(pack_group, pack_bit) of a kEquipment row: the pack the runtime must hold for the item, and
    the item's material display bit inside it (weapon_packs.pack_part_bits), NO_PACK_BIT for an item
    whose mesh is baked into c0000. pack_group is weapon_class_source.pack_id: the class pack or the
    weapon family's own pack, which holds its clips (and its mesh when not baked). A baked shield needs
    no pack (0). Items outside the weapon classes (the bow) get 0."""
    from ..weapon_packs import pack_part_bits
    facts = WEAPONS.get(wid)
    if facts is None:
        return 0, NO_PACK_BIT
    pack = pack_id(wid)
    bit = pack_part_bits(pack).get(wid, NO_PACK_BIT)
    return (0 if facts.motion in SHIELD_GROUPS and bit == NO_PACK_BIT else pack), bit


def equipment_row(tables, wid, left, display_bit):
    """One kEquipment row from EquipParamWeapon (+ resident SpEffects); refuses unsupported fields."""
    r=tables['EquipParamWeapon'].rows[wid]
    resident=[0.0]*7;rates=dict(poison_rate=1.0,stamina_recovery=0.0);gaps={}
    neutral=tables['SpEffectParam'].rows[0]
    for field in ('residentSpEffectId','residentSpEffectId1','residentSpEffectId2'):
        if r[field]<0:continue
        effect=tables['SpEffectParam'].rows[r[field]]
        if effect['equipWeightChangeRate']!=1 or effect['allItemWeightChangeRate']!=1:
            raise ValueError('supported weapon needs unbound equipment-weight effects')
        for index,value in resident_defense(effect,neutral).items():resident[index]+=value
        rates['poison_rate']*=float(effect['registPoizonChangeRate'])
        rates['stamina_recovery']+=float(effect['staminaRecoverChangeSpeed'])
        gaps.update(resident_gaps(effect,neutral))
    if r['correctType'] not in (0,1):raise ValueError(f'{wid}: scaling graph {r["correctType"]} is not in the runtime')
    pack_group,pack_bit=pack_fields(wid)
    return dict(id=wid,base_physical=r['attackBasePhysics'],physical_block=r['physGuardCutRate'],
                base_stamina=r['attackBaseStamina'],weapon_weight_rate=r['weaponWeightRate'],weight=r['weight'],
                stability=r['staminaGuardDef'],enable_guard=r['enableGuard'],variation=r['behaviorVariationId'],
                guard=[r[k] for k in ('physGuardCutRate','magGuardCutRate','fireGuardCutRate','thunGuardCutRate')],
                strength_scaling=r['correctStrength'],dexterity_scaling=r['correctAgility'],
                required_strength=r['properStrength'],required_dexterity=r['properAgility'],graph=r['correctType'],
                model=int(r['equipModelId']),display_bit=display_bit,left=left,
                motion=int(r['wepmotionCategory']),special=int(r['spAtkcategory']),
                guard_level=r['guardLevel'],guard_motion=r['guardmotionCategory'],
                base_poise=r['saWeaponDamage'],resident_defense=resident,
                pack_group=pack_group,pack_bit=pack_bit,
                base_element=[r[k] for k in ('attackBaseMagic','attackBaseFire','attackBaseThunder')],
                magic_scaling=r['correctMagic'],faith_scaling=r['correctFaith'],
                required_intelligence=r['properMagic'],required_faith=r['properFaith'],
                humanity=bool(r['isLuckCorrect']),resident_gaps=gaps,**rates)


class PlayerTae:
    """The player's c0000.anibnd TAE groups (loaded on demand) and their type-1 full imports."""
    def __init__(self, bnd):
        self.bnd=bnd;self.groups={};self.imports={}

    @classmethod
    def open(cls, game):
        from soulstruct.containers import Binder
        return cls(Binder.from_path(Sources.open(game).path('chr/c0000.anibnd.dcx')))

    def load(self, group):
        if group not in self.groups:
            entry=next(e for e in self.bnd.entries if e.path.replace('\\','/').endswith(f'/a{group:02d}.tae'))
            self.groups[group]=parse_tae_ds1(entry.data)
            self.imports.update({group*10000+k:v for k,v in tae_full_imports_ds1(entry.data).items()})
        return self.groups[group]

    def resolved(self, group, clip):
        """(clip id whose motion and events play, its TAE events), following full imports."""
        aid=group*10000+clip
        seen=set()
        while True:
            self.load(aid//10000)
            if aid not in self.imports:break
            if aid in seen:raise ValueError('cyclic TAE animation import')
            seen.add(aid);aid=self.imports[aid]
        if aid%10000 not in self.groups[aid//10000]:
            raise ValueError(f'unresolved source motion {aid}')
        return aid,self.groups[aid//10000][aid%10000]


# AtkParam_Pc fields that give an attack's hit volumes (hit0..hit3 dummy pairs and radii, their source).
HIT_SHAPE_FIELDS = ('hitSourceType',) + tuple(f'hit{i}_{k}' for i in range(4) for k in ('DmyPoly1', 'DmyPoly2', 'Radius'))
# HP and stamina damage channels of an AtkParam_Pc row (flat and correction).
DAMAGE_FIELDS = ('atkPhys', 'atkPhysCorrection', 'atkMag', 'atkMagCorrection', 'atkFire', 'atkFireCorrection',
                 'atkThun', 'atkThunCorrection', 'atkStam', 'atkStamCorrection')
# A reviewed area hit "without HP damage" has every DAMAGE_FIELDS channel and every field below at 0
# (no flat poise or guard damage, no throw, no hit SpEffect)...
AREA_ZERO_FIELDS = DAMAGE_FIELDS + ('atkSuperArmor', 'guardAtkRate', 'throwFlag', 'hitStopTime') + \
    tuple(f'spEffectId{i}' for i in range(5))
# ...and may carry only these non-HP channels, which its gap names per weapon (AtkParam_Pc 2600001,
# a26: poise correction 100, guard 500, knockback 0.8; 3200101/3200301/3500101/3500301, a32/a35:
# poise correction 0, guard 500, knockback 1.0; all guard break 100, throw escape 100, dmgLevel 2,
# atkObj 10). Forms: 'poise-carrying sphere' (atkSuperArmorCorrection > 0) or 'sphere without poise'.
AREA_CHANNELS = {'poise_correction': 'atkSuperArmorCorrection', 'guard_correction': 'guardAtkRateCorrection',
                 'guard_break_correction': 'guardBreakCorrection', 'throw_escape_correction': 'atkThrowEscapeCorrection',
                 'knockback': 'knockbackDist', 'damage_level': 'dmgLevel', 'atk_obj': 'atkObj'}


def area_hit(attack):
    """(form, {channel: value}) of a reviewed one-sphere AtkParam_Pc hit without HP or stamina damage,
    or None if `attack` is not that reviewed form."""
    if not (attack['hitSourceType']==0 and attack['hit0_DmyPoly1']>=0 and attack['hit0_DmyPoly2']==-1 and
            all(attack[f'hit{i}_DmyPoly1']==-1 for i in (1,2,3))):
        return None
    if any(attack[k] for k in AREA_ZERO_FIELDS):return None
    channels={name:attack[field] for name,field in AREA_CHANNELS.items()}
    return ('poise-carrying sphere' if channels['poise_correction']>0 else 'sphere without poise'),channels


def _dummies(attack):
    return {attack[f'hit{i}_DmyPoly{k}'] for i in range(4) for k in (1,2)} - {-1}


def motion_hits(tables, behaviors, events):
    """Split one clip's attack events (TAE1, or the TAE307 kick) by BehaviorJudgeID into hits.

    Returns ([(judge, events) of every shipped hit in time order], area) where area is None or the
    (judge, events) of an unshipped second hit. One judge: one hit, as every row before task 10b.
    Two judges (the reviewed multi-hit heavies of a26/a32/a35/a38; c0000.anibnd TAE1 AttackBehavior):
    all events of the first judge end at or before the second judge's first start, and the second
    hit's AtkParam_Pc is either
      - a blade hit: volumes on the same weapon dummies as hit 0 (all or some of them; the runtime
        sweeps one blade for both) and nonzero damage (a38_4300 judges 300/301, a65_3300 100/101,
        a67_3500 520/521): a second row, hit 1, with its own window;
      - an area hit (area_hit): one sphere (hit0_DmyPoly2 -1, hit1-3 unused) with no HP or stamina
        damage, carrying only the AREA_CHANNELS non-HP channels (a26/a32/a35 judges 1/101/301, radius
        1.6/1.2 around dummy 100). It is not inert: a26's 2600001 carries poise (atkSuperArmorCorrection
        100), and all of them guard (guardAtkRateCorrection 500), knockback and dmgLevel 2 (KB
        gameplay_semantics 72, which corrects 68). Returned as `area`, a recorded gap (stage-1 ruling):
        the runtime has no player sphere volume and drops zero-HP contacts (actor_combat.cpp applyHits),
        so neither its poise nor its guard/knockback channels apply; never swept with the blade.
    Anything else raises: an unreviewed shape is never a silent gap."""
    by_judge={}
    for e in events:by_judge.setdefault(struct.unpack_from('<3i',e.params)[2],[]).append(e)   # TAE order kept
    order=sorted(by_judge.items(),key=lambda item:min(e.start for e in item[1]))
    if len(order)<=1:return order,None
    if len(order)!=2:raise ValueError(f'unreviewed multi-hit clip: judges {[j for j,_ in order]}')
    (j0,e0),(j1,e1)=order
    # a132_4310 returns to judge 310 after 311: its third strike is not a row (FOLLOW_UP_GAP).
    late=[e for e in e0 if e.start>=max(x.end for x in e1)]
    e0=[e for e in e0 if e not in late]
    if max(e.end for e in e0)>min(e.start for e in e1):raise ValueError('unreviewed multi-hit clip: overlapping hits')
    order=[(j0,e0),(j1,e1)]
    a0=tables['AtkParam_Pc'].rows[int(behaviors[j0][1]['refId'])]
    a1=tables['AtkParam_Pc'].rows[int(behaviors[j1][1]['refId'])]
    if a0['hitSourceType']==a1['hitSourceType'] and _dummies(a1)<=_dummies(a0) and any(a1[k] for k in DAMAGE_FIELDS):return order,None
    if area_hit(a1):return order[:1],order[1]
    raise ValueError(f'unreviewed multi-hit clip: second hit {j1} shape/damage')


def motion_values(tables, bid, b, aid):
    """The BehaviorParam_PC/AtkParam_Pc numbers of a row. One correction serves all four damage channels:
    every row a player weapon uses has the same atkPhys/Mag/Fire/ThunCorrection and no flat elemental
    part, checked here."""
    a=tables['AtkParam_Pc'].rows[aid]
    corrections={a[f'atk{c}Correction'] for c in ('Phys','Mag','Fire','Thun')}
    if len(corrections)!=1 or any(a[f'atk{c}'] for c in ('Mag','Fire','Thun')):
        raise ValueError(f'AtkParam_Pc {aid}: damage channels differ {sorted(corrections)}')
    return dict(behavior=bid,attack=aid,stamina=b['stamina'],
                stamina_correction=a['atkStamCorrection'],unblockable=bool(a['disableGuard']),
                physical_correction=a['atkPhysCorrection'],physical_add=a['atkPhys'],attribute=a['atkAttribute'],
                poise_correction=a['atkSuperArmorCorrection'],damage_level=a['dmgLevel'])


def row_values(tables, bid, b, aid):
    """motion_values of a bullet-only clip: the swing itself deals nothing."""
    return dict(motion_values(tables,bid,b,aid),stamina_correction=0,physical_correction=0,physical_add=0,poise_correction=0)


def weapon_motions(tables, tae, weapon, links):
    """kPlayerMotions and kPlayerBullets rows of one right-hand melee weapon (an equipment_row) and
    the logical clips that get no row (gaps). Bullet chains are appended to `links` (shared).

    Weapons that existed before stage 1 keep the old rule byte for byte: the special group only for
    the heavies (SPECIAL_OVERRIDE_CLIPS), the import-resolved clip id for motion 23 and the requested
    id for 20/28, kicks on 3100/4100 except for motion 28. Every other weapon follows
    weapon_class_source: the row stores source_clip() (special group first, the requested id; the
    class pack holds it with the imported motion and events, weapon_packs.pack_clip_ids), damage and
    windows come from the import-resolved clip, and a clip is a body kick only when it has no TAE1
    attack but the reviewed TAE307 kick dispatch. The requested id is what the runtime plays: it
    builds kick, jump, plunge, rolling and running attacks as motion*10000+logical
    (actor_combat.cpp startPlayerAttack) and looks the row up by that id; for every stage-1 weapon
    outside PLAYER_EQUIPMENT the requested id equals it, the resolved id does not (e.g. a20_3800 ->
    a23_3800). A clip with no source (a27 plunges) gets no row and is reported as a gap. A clip with
    two attack behaviours (task 10b) gets one row per shipped hit, keyed (weapon, clip, hit), hit 0
    directly before hit 1; an unshipped area hit is a gap entry with its hit index (motion_hits)."""
    legacy=weapon['id'] in _legacy_weapons()
    behaviors={int(r['behaviorJudgeId']):(rid,r) for rid,r in tables['BehaviorParam_PC'].rows.items()
               if r['variationId']==weapon['variation']}
    player=[];bullets=[];gaps=[]
    def row(clip,requested,row_clip,judge,hit,windows):
        bid,b=behaviors[judge]
        if b['refType']!=0:raise ValueError('Knight motion must use AtkParam_Pc')
        return dict(motion_values(tables,bid,b,int(b['refId'])),weapon=weapon['id'],logical_clip=clip,requested_clip=requested,
                    clip=row_clip,judge=judge,hit_windows=windows,hit=hit)
    for clip in MOTION_ROW_ORDER:
        if legacy:
            group=(weapon['special'] or weapon['motion']) if clip in SPECIAL_OVERRIDE_CLIPS else weapon['motion']
            if group not in LEGACY_TAE_GROUPS:raise ValueError(f'unsupported special attack category {group}')
            requested=group*10000+clip
            motion_id,source_events=tae.resolved(group,clip)
            row_clip=motion_id if weapon['motion']==23 else requested
            body_kick=clip in (3100,4100) and weapon['motion']!=28
            events=[e for e in source_events if e.type==(307 if body_kick else 1) and len(e.params)>=12]
        else:
            requested=source_clip(weapon['id'],clip)
            if requested is None:
                gaps.append(dict(weapon=weapon['id'],logical_clip=clip,reason='no source clip'));continue
            motion_id,source_events=tae.resolved(requested//10000,requested%10000)
            if motion_id!=resolve_import(requested):
                raise ValueError(f'{requested}: TAE import chain differs from weapon_class_source')
            row_clip=requested
            attacks=[e for e in source_events if e.type==1 and len(e.params)>=12]
            if not attacks:   # fists, claws and a119_3300 strike with TAE307 PCBehavior type 16
                attacks=[e for e in source_events if e.type==307 and struct.unpack_from('<2i',e.params)==(0,16)]
            kicks=[e for e in source_events if e.type==307 and len(e.params)>=12]
            body_kick=not attacks and bool(kicks) and clip in (3100,4100)
            events=kicks if body_kick else attacks
        if body_kick and any(struct.unpack_from('<3i',e.params)[1:]!=(8,410 if clip==3100 else 420) for e in events):
            raise ValueError('unreviewed kick TAE307 dispatch')
        judges={struct.unpack_from('<3i',e.params)[2] for e in events}
        if len(judges)!=1 and legacy:raise ValueError(f'unsupported multi-behavior player clip {clip}')
        hits,area=motion_hits(tables,behaviors,events)
        for hit,(judge,hit_events) in enumerate(hits):
            player.append(row(clip,requested,row_clip,judge,hit,[[e.start,e.end] for e in hit_events]))
        shipped=sum(len(h) for _,h in hits)+(len(area[1]) if area else 0)
        if shipped<len(events):
            gaps.append(dict(weapon=weapon['id'],logical_clip=clip,clip=row_clip,
                             reason=f'{len(events)-shipped} later strike(s) of the first judge after the second hit'))
        if area:
            judge,hit_events=area;bid,b=behaviors[judge];a=tables['AtkParam_Pc'].rows[int(b['refId'])]
            form,channels=area_hit(a)
            named=', '.join(f'{k} {v:g}' for k,v in channels.items())
            gaps.append(dict(weapon=weapon['id'],logical_clip=clip,clip=row_clip,hit=len(hits),judge=judge,
                             behavior=bid,attack=int(b['refId']),form=form,channels=channels,
                             window=[min(e.start for e in hit_events),max(e.end for e in hit_events)],
                             reason=f"area hit: {form} without HP or stamina damage (AtkParam_Pc {int(b['refId'])}, "
                                    f"hit0 dummy {a['hit0_DmyPoly1']}, radius {a['hit0_Radius']:.2f}; {named}); "
                                    f"no player sphere volume, and zero-HP contacts are dropped, so its non-HP "
                                    f"channels cannot apply in the runtime"))
        launched=False
        for e in source_events:
            if e.type!=2:continue
            dummy,_,judge=struct.unpack_from('<3i',e.params)
            bid,b=behaviors[judge]
            if b['refType']!=1:raise ValueError('player TAE2 must invoke a Bullet behavior')
            try:kind,chain=bullet_chain(tables,int(b['refId']))
            except ValueError as error:
                if legacy:raise
                gaps.append(dict(weapon=weapon['id'],logical_clip=clip,clip=row_clip,judge=judge,behavior=bid,
                                 bullet=int(b['refId']),reason=f'TAE2 bullet not launched: {error}'))
                continue
            attack={x['attack'] for x in chain}
            if len(attack)!=1:raise ValueError('bullet chain with several attacks')
            aid=attack.pop()
            first=next((i for i,x in enumerate(links) if x['id']==chain[0]['id']),None)
            if first is None:first=len(links);links.extend(chain)
            # Keyed by the clip the runtime plays (playerBullet(weapon, clip)): the row clip; pre-stage-1
            # items keep the resolved id their rows always had (byte for byte).
            values=motion_values(tables,bid,b,aid)
            values.pop('stamina')
            bullets.append(dict(values,weapon=weapon['id'],logical_clip=clip,clip=motion_id if legacy else row_clip,time=e.start,dummy=dummy,
                                judge=judge,bullet=int(b['refId']),durability=b['mp'],kind=kind,
                                link_first=first,link_count=len(chain)))
            if not events and not launched:
                # A clip whose only attack is the bullet: a row without a strike (no TAE1 window) carries
                # its stamina cost; the damage is the bullet's.
                player.append(dict(row_values(tables,bid,b,aid),weapon=weapon['id'],logical_clip=clip,requested_clip=requested,
                                   clip=row_clip,judge=judge,hit_windows=[],hit=0))
            launched=True
        if not events and not launched:
            gaps.append(dict(weapon=weapon['id'],logical_clip=clip,clip=row_clip,reason='no strike the runtime can play; the attack is refused'))
    return player,bullets,gaps


def left_hand_motions(tables, tae, weapon):
    """kPlayerMotions rows of one weapon held in the left hand, and the offsets that get no row (gaps).

    ESD chr/c0000 machine 1 state 55 plays 5000 + GetEquipWeaponCategory(2); one-handed that is the
    right active weapon's wepmotionOneHandId (0, 2 or 3; native 0x3571B0, KB gameplay_semantics 65),
    so every offset of LEFT_HAND_SELECTOR gets a row and the runtime picks one by the right weapon.
    The row stores the requested source clip (the class pack holds it with the imported motion and
    events), like every row of a weapon new in stage 1; its hit window is the single TAE307
    PCBehavior (0, 2, LEFT_HAND_JUDGE) of the import-resolved clip, its damage the (variation, 400)
    BehaviorParam_PC row on AtkParam_Pc."""
    behaviors={int(r['behaviorJudgeId']):(rid,r) for rid,r in tables['BehaviorParam_PC'].rows.items()
               if r['variationId']==weapon['variation']}
    rows=[];gaps=[]
    for logical in LEFT_HAND_SELECTOR:
        requested=source_clip(weapon['id'],logical)
        if requested is None:
            gaps.append(dict(weapon=weapon['id'],logical_clip=logical,reason='no source clip'));continue
        motion_id,source_events=tae.resolved(requested//10000,requested%10000)
        if motion_id!=resolve_import(requested):
            raise ValueError(f'{requested}: TAE import chain differs from weapon_class_source')
        # Type 2 is the left weapon; the fists' own left strike is type 128. Two events of one judge
        # (a132_5000) are one row: the runtime strikes a target once per swing.
        hand=128 if weapon['motion']==FIST_GROUP else 2
        events=[e for e in source_events if e.type==307 and len(e.params)>=12 and
                struct.unpack_from('<3i',e.params)[:2]==(0,hand)]
        judges={struct.unpack_from('<3i',e.params)[2] for e in events}
        if not events or judges!={LEFT_HAND_JUDGE} or any(e.type==1 for e in source_events):
            gaps.append(dict(weapon=weapon['id'],logical_clip=logical,clip=requested,judges=sorted(judges),
                             reason='no TAE307 (0, 2, 400) left-hand behaviour'))
            continue
        bid,b=behaviors[LEFT_HAND_JUDGE]
        if b['refType']!=0:raise ValueError('left-hand motion must use AtkParam_Pc')
        rows.append(dict(motion_values(tables,bid,b,int(b['refId'])),weapon=weapon['id'],logical_clip=logical,
                         requested_clip=requested,clip=requested,judge=LEFT_HAND_JUDGE,
                         hit_windows=[[e.start,e.end] for e in events],hit=0))
    return rows,gaps


def whip_strikes(tables, player):
    """The hit volumes of every whip attack in `player`: 1 to 4 spheres or capsules between dummies of the whip.

    AtkParam_Pc hit0..hit3. A rigid weapon's volume is its HITV; a whip bends, so its volumes run between dummies
    of its own skeleton (weapon_rigs.WHIP_DUMMIES). The kick strikes with a body dummy (hitSourceType 1)."""
    from ..weapon_rigs import WHIP_DUMMIES
    strikes = []
    for attack in sorted({row['attack'] for row in player if row['clip'] // 10000 == WHIP_GROUP}):
        a = tables['AtkParam_Pc'].rows[attack]
        volumes = [dict(a=a[f'hit{k}_DmyPoly1'], b=a[f'hit{k}_DmyPoly2'], radius=round(float(a[f'hit{k}_Radius']), 6))
                   for k in range(4) if a[f'hit{k}_Radius'] > 0]
        if a['hitSourceType'] == 1:
            continue
        if not volumes or any(v['a'] not in WHIP_DUMMIES or v['b'] not in WHIP_DUMMIES + (-1,) for v in volumes):
            raise ValueError(f'AtkParam_Pc {attack}: whip volumes {volumes} do not follow its dummies')
        strikes.append(dict(attack=attack, volumes=volumes))
    return strikes


def hand_rule(tables, wid):
    """EquipParamWeapon hand facts the runtime needs for a left-hand weapon (kHandRules)."""
    r=tables['EquipParamWeapon'].rows[wid]
    return dict(id=wid,left_hand=bool(r['leftHandEquipable']),parry=bool(r['enableParry']) and wid not in PARRY_CLIP_IS_ATTACK,
                two_hand=bool(r['bothHandEquipable']),
                one_hand_motion=int(r['wepmotionOneHandId']),two_hand_stance=int(r['wepmotionBothHandId']))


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
    equipment=[equipment_row(tables,wid,left,bit) for wid,left,bit in stage_one_items()]
    tae=PlayerTae(Binder.from_path(src.path('chr/c0000.anibnd.dcx')))
    for group in LEGACY_TAE_GROUPS:tae.load(group)
    imports=tae.imports
    motion_binder=Binder.from_path(src.path('chr/c0000_a5x.anibnd.dcx'))
    if not any(e.name.replace('\\','/').rsplit('/',1)[-1]=='a53_3300.hkx' for e in motion_binder.entries):
        raise ValueError('Broadsword source motion a53_3300.hkx absent')
    if imports.get(533301)!=533300:
        raise ValueError('Broadsword heavy continuation no longer imports 533300')
    if not any(e.name.replace('\\','/').rsplit('/',1)[-1]=='a58_4300.hkx' for e in motion_binder.entries):
        raise ValueError('Drake Sword source motion a58_4300.hkx absent')
    if any(imports.get(580000+clip)!=584300 for clip in (4301,4310)):
        raise ValueError('Drake Sword two-handed heavy continuations no longer import 584300')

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
    player=[];bullets=[];links=[];gaps=[];left_gaps=[];sets={}
    for weapon in equipment:
        weapon['motion_set']=0
        if weapon['left'] or weapon['motion'] not in MELEE_GROUPS:continue
        rows,shots,missing=weapon_motions(tables,tae,weapon,links)
        bullets+=shots;gaps+=missing
        if tables['EquipParamWeapon'].rows[weapon['id']]['leftHandEquipable']:
            left_rows,missing=left_hand_motions(tables,tae,weapon)
            rows+=left_rows;left_gaps+=missing
        # Weapons whose rows are equal in everything but the weapon id share one set, named by the first.
        key=json.dumps([{k:v for k,v in row.items() if k!='weapon'} for row in rows],sort_keys=True,default=str)
        if key not in sets:sets[key]=weapon['id'];player+=rows
        weapon['motion_set']=sets[key]
    hand_rules=[hand_rule(tables,r['id']) for r in equipment]
    strikes=whip_strikes(tables,player)
    unarmed=int(tables['EquipParamWeapon'].rows[900000]['wepmotionOneHandId'])   # Fists: the empty right hand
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
    return dict(sources=src.manifest(),native_damage=damage,guard_reactions=guard_reactions,roll_classes=roll_classes,npc_guard=dict(clip=9910,judge=500,start=guard.start,end=guard.end),knight_init=3001,arrow_attack=int(tables['Bullet'].rows[25000]['atkId_Bullet']),equipment=equipment,armor=armor,knight=knight,graphs=graphs,goal_chunks=goal_chunks,player_motions=player,motion_gaps=gaps,left_gaps=left_gaps,
                hand_rules=hand_rules,whip_strikes=strikes,unarmed_one_hand_motion=unarmed,
                player_bullets=bullets,bullet_links=links,
                npc_variants=sorted(variants,key=lambda v:v['entity']),npc_attacks=[attacks[i] for i in sorted(attacks)])


def header(data):
    lines=['// GENERATED by dsconv.gameplay.melee_equipment. Source IDs, not gameplay normalization.',
           '#pragma once','#include <cstdint>','namespace ds::gameplay::combat_source {',
           f'constexpr uint32_t kArrowAttack = {data["arrow_attack"]};',
           'struct Equipment { uint32_t id; float physical, block, stability; bool can_guard; float guard[4], strength_scaling,dexterity_scaling; uint8_t required_strength,required_dexterity; float base_stamina; uint16_t model; uint8_t display_bit; bool left; uint8_t motion,special; float weapon_weight_rate,weight; uint8_t guard_level,guard_motion; float base_poise; float resident_defense[7]; uint8_t pack_group, pack_bit; uint16_t motion_first; uint8_t motion_count, graph; float element[3], magic_scaling,faith_scaling; uint8_t required_intelligence,required_faith; bool humanity; float poison_rate,stamina_recovery; };',
           '// motion_first, motion_count: the weapon\'s rows in kPlayerMotions (weapons with equal rows share them). graph: CalcCorrectGraph',
           '// (correctType). element: magic, fire, lightning base. humanity: isLuckCorrect. poison_rate, stamina_recovery: resident SpEffects.',
           '// display_bit kNoDisplayBit: no c0000 mesh (drawn from its class pack). pack_group: wp_aNN.dsa holding the clips (0: c0000). pack_bit: material bit in that pack, kNoPackBit when baked into c0000.',
           f'constexpr uint8_t kNoDisplayBit = {NO_DISPLAY_BIT}, kNoPackBit = {NO_PACK_BIT};',
           'inline constexpr Equipment kEquipment[] = {']
    def floats(values):return ','.join(f'{float(v):.9f}f' for v in values)
    motion_range={0:(0,0)}
    for i,r in enumerate(data['player_motions']):
        first,count=motion_range.get(r['weapon'],(i,0))
        if first+count!=i:raise ValueError('motion rows of a set are not contiguous')
        motion_range[r['weapon']]=(first,count+1)
    order=sorted(range(len(data['equipment'])),key=lambda i:data['equipment'][i]['id'])
    if len(order)>255 or any(c>255 for _,c in motion_range.values()):raise ValueError('equipment index overflow')
    for r in data['equipment']:
        lines.append('    {%d, %.9ff, %.9ff, %.9ff, %s, {%s},%.9ff,%.9ff,%d,%d,%.9ff,%d,%d,%s,%d,%d,%.9ff,%.9ff,%d,%d,%.9ff,{%s},%d,%d,%d,%d,%d,{%s},%.9ff,%.9ff,%d,%d,%s,%.9ff,%.9ff},'%(r['id'],r['base_physical'],r['physical_block'],r['stability'],'true' if r['enable_guard'] else 'false',floats(r['guard']),r['strength_scaling'],r['dexterity_scaling'],r['required_strength'],r['required_dexterity'],r['base_stamina'],r['model'],r['display_bit'],'true' if r['left'] else 'false',r['motion'],r['special'],r['weapon_weight_rate'],r['weight'],r['guard_level'],r['guard_motion'],r['base_poise'],floats(r['resident_defense']),r['pack_group'],r['pack_bit'],
                     *motion_range[r['motion_set']],r['graph'],floats(r['base_element']),r['magic_scaling'],r['faith_scaling'],r['required_intelligence'],r['required_faith'],
                     'true' if r['humanity'] else 'false',r['poison_rate'],r['stamina_recovery']))
    k=data['knight']
    lines+=['};','// kEquipment positions by ascending id.','inline constexpr uint8_t kEquipmentOrder[] = {']
    for i in range(0,len(order),24):lines.append('    '+','.join(str(x) for x in order[i:i+24])+',')
    lines+=['};','// The row of a base weapon id (no upgrade level, no infusion); equipment_resolve.h resolves the others.',
            'inline const Equipment* equipment(uint32_t id) {',
            '    unsigned lo=0,hi=sizeof(kEquipmentOrder);',
            '    while(lo<hi) { const unsigned mid=(lo+hi)/2; const auto& r=kEquipment[kEquipmentOrder[mid]]; if(r.id==id)return &r; if(r.id<id)lo=mid+1; else hi=mid; }',
            '    return nullptr;','}',f'constexpr float kKnightSourceHp={k["source_hp"]}.0f;',
            f'constexpr uint8_t kKnightStrength={k["stats"]["baseStr"]}, kKnightDexterity={k["stats"]["baseDex"]};',
            f'constexpr float kKnightStrengthCorrection={k["strength_correction"]:.9f}f, kKnightDexterityCorrection={k["dexterity_correction"]:.9f}f;',
            f'constexpr float kKnightNaturalDefense={k["natural_defense"]:.9f}f;',
            f'constexpr float kKnightPoiseRecovery={k["poise_recovery"]:.9f}f;',
            f'constexpr float kKnightArmorWeight={k["armor_weight"]:.9f}f,kKnightMaxEquipmentWeight={k["max_equipment_weight"]:.9f}f;',
            'constexpr float '+','.join(f'kEquipLoad{label}={data["native_damage"]["action_gradient"]["equipment_load"]["constants"][key]:.9f}f'
                for label,key in (('Light','light'),('Medium','medium'),('Limit','limit')))+';',
            'struct Armor { uint32_t id; float defense[7],poise,poise_recovery; };','constexpr Armor kKnightArmor[] = {']
    for r in data['armor']:lines.append('    {%d,{%s},%.9ff,%.9ff},'%(r['id'],floats(r['defense']),r['poise'],r['poise_recovery']))
    lines+=['};','// hit: index of the attack behaviour on the clip (0 = the first or only TAE1 BehaviorJudgeID; 1 = the second of a',
            '// multi-hit heavy, row right after hit 0). judge: that hit\'s TAE1 BehaviorJudgeID, which selects its events.',
            'struct PlayerMotion { uint32_t clip, behavior, attack; uint16_t judge, logical_clip, physical_correction, physical_add, stamina_correction, poise_correction; uint8_t stamina, attribute, damage_level, hit; bool unblockable; };','inline constexpr PlayerMotion kPlayerMotions[] = {']
    def whole(value):
        if float(value)!=int(value) or not 0<=value<65536:raise ValueError(f'motion value {value} is not a 16-bit integer')
        return int(value)
    for r in data['player_motions']:
        if not r['hit']:lines.append(f"    // {r['weapon']}") if r is data['player_motions'][motion_range[r['weapon']][0]] else None
        lines.append('    {%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%s},'%(r['clip'],r['behavior'],r['attack'],r['judge'],r['logical_clip'],whole(r['physical_correction']),whole(r['physical_add']),whole(r['stamina_correction']),whole(r['poise_correction']),whole(r['stamina']),r['attribute'],r['damage_level'],r['hit'],'true' if r['unblockable'] else 'false'))
    lines+=['};','// The rows of one weapon; empty for an item without attacks.',
            'struct PlayerMotions { const PlayerMotion *first,*last; const PlayerMotion* begin() const {return first;} const PlayerMotion* end() const {return last;} };',
            'inline PlayerMotions playerMotions(const Equipment* e) { const auto* f=kPlayerMotions+(e?e->motion_first:0); return {f,f+(e?e->motion_count:0)}; }',
            '// TAE2 InvokeBulletBehavior on a player clip, kBulletLinks[link_first..+link_count). Chain: a ChainBullet of link_count links.',
            '// Beam: one accelerating shot (its sphere on impact when blast_radius is set). Sphere: a standing blast at the dummy.',
            'enum class BulletKind : uint8_t { Chain, Beam, Sphere };',
            'struct PlayerBullet { uint32_t weapon, logical_clip, clip, judge, behavior, bullet, attack; float time; uint16_t dummy; uint8_t link_first, link_count; float physical_correction, physical_add; uint8_t attribute; float stamina_correction; bool unblockable; float poise_correction; uint8_t damage_level; BulletKind kind; };',
            'inline constexpr PlayerBullet kPlayerBullets[] = {']
    for r in data['player_bullets']:lines.append('    {%d,%d,%d,%d,%d,%d,%d,%.9ff,%d,%d,%d,%.9ff,%.9ff,%d,%.9ff,%s,%.9ff,%d,BulletKind::%s},'%(r['weapon'],r['logical_clip'],r['clip'],r['judge'],r['behavior'],r['bullet'],r['attack'],r['time'],r['dummy'],r['link_first'],r['link_count'],r['physical_correction'],r['physical_add'],r['attribute'],r['stamina_correction'],'true' if r['unblockable'] else 'false',r['poise_correction'],r['damage_level'],r['kind'].title()))
    lines+=['};','// BulletParam kinematics; elevation is shootAngleXZ in degrees (negative = down). A beam accelerates to max_speed;',
            '// blast_*: the damage sphere (radius, final radius, growth time, life).',
            'struct BulletLink { uint32_t id; float speed, range, gravity, far_gravity, life, radius, elevation; bool penetrate; float acceleration, max_speed, blast_radius, blast_max_radius, blast_spread, blast_life; };',
            'inline constexpr BulletLink kBulletLinks[] = {']
    for r in data['bullet_links']:lines.append('    {%d,%.9ff,%.9ff,%.9ff,%.9ff,%.9ff,%.9ff,%.9ff,%s,%s},'%(r['id'],r['speed'],r['range'],r['gravity'],r['far_gravity'],r['life'],r['radius'],r['elevation'],'true' if r['penetrate'] else 'false',floats(r.get(k,0) for k in ('acceleration','max_speed','blast_radius','blast_max_radius','blast_spread','blast_life'))))
    lines+=['};','struct NpcVariant { uint32_t entity,npc,think,goal,offset; float hp,defense[7],eye,fov; bool no_respawn; float stamina,stamina_regen,guard,guard_stability; bool admirer; uint32_t idle_clip; float poise,poise_recovery; };','inline constexpr NpcVariant kNpcVariants[] = {']
    for r in data['npc_variants']:lines.append('    {%d,%d,%d,%d,%d,%.9ff,{%s},%.9ff,%.9ff,%s,%.9ff,%.9ff,%.9ff,%.9ff,%s,%d,%.9ff,%.9ff},'%(r['entity'],r['npc'],r['think'],r['goal'],r['offset'],r['hp'],floats(r['defense']),r['eye'],r['fov'],'true' if r['no_respawn'] else 'false',r['stamina'],r['stamina_regen'],r['guard'],r['guard_stability'],'true' if r['admirer'] else 'false',r['idle_clip'],r['poise'],r['poise_recovery']))
    lines+=['};','struct NpcAttack { uint32_t id; float physical, stamina; bool unblockable; float magic,fire,lightning; uint8_t attribute; float poise; uint8_t damage_level; bool undodged=false; };','inline constexpr NpcAttack kNpcAttacks[] = {']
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
    lines += ['};',
              '// EquipParamWeapon hand facts: leftHandEquipable, enableParry, wepmotionOneHandId (the left-hand clip offset',
              '// 5000 + GetEquipWeaponCategory(2) takes from the RIGHT active weapon when one-handed; Fists for an empty hand).',
              '// bothHandEquipable, wepmotionBothHandId (the clip family of the stance with both hands). Rows in kEquipment order.',
              'struct HandRule { uint32_t id; bool left_hand, parry; uint8_t one_hand_motion; bool two_hand; uint8_t two_hand_stance; };',
              'constexpr uint8_t kUnarmedOneHandMotion = %d;'%data['unarmed_one_hand_motion'],
              'inline constexpr HandRule kHandRules[] = {']
    lines += ['    {%d,%s,%s,%d,%s,%d},'%(r['id'],'true' if r['left_hand'] else 'false','true' if r['parry'] else 'false',r['one_hand_motion'],'true' if r['two_hand'] else 'false',r['two_hand_stance'])
              for r in data['hand_rules']]
    lines += ['};','inline const HandRule* handRule(uint32_t id) { const auto* e=equipment(id); return e?&kHandRules[e-kEquipment]:nullptr; }',
              '// A whip bends: its attack strikes with up to four capsules between dummies of its own skeleton (b -1: a sphere).',
              f'constexpr uint8_t kWhipMotion = {WHIP_GROUP};','struct WhipVolume { int16_t a, b; float radius; };',
              'struct WhipStrike { uint32_t attack; uint8_t count; WhipVolume volumes[4]; };',
              'inline constexpr WhipStrike kWhipStrikes[] = {']
    lines += ['    {%d,%d,{%s}},'%(r['attack'],len(r['volumes']),','.join('{%d,%d,%.9ff}'%(v['a'],v['b'],v['radius']) for v in r['volumes']))
              for r in data['whip_strikes']]
    lines += ['};','inline const WhipStrike* whipStrike(uint32_t attack) { for(const auto& r:kWhipStrikes)if(r.attack==attack)return &r; return nullptr; }',
              '} // namespace ds::gameplay::combat_source','']
    return '\n'.join(lines)


def main():
    ap=argparse.ArgumentParser();ap.add_argument('--game-dir',type=Path,required=True)
    ap.add_argument('--out',type=Path,default=Path('data/gameplay/asylum/melee_equipment.json'))
    ap.add_argument('--header',type=Path,default=Path('src/gameplay/combat/equipment_source_tables.h'))
    a=ap.parse_args();data=extract(a.game_dir)
    a.out.write_text(json.dumps(data,indent=2,sort_keys=True)+'\n');a.header.write_text(header(data))

if __name__=='__main__':main()

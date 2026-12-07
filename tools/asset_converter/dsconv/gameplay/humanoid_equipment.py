"""Source PC equipment profile for the reviewed Oscar binding, not player rules.

The supported EXE is pinned by native_damage. Missing reinforcement rows use
the same null-row branch as the native PC AR calculation, never a +5 clamp.
"""
import hashlib
import struct
from .melee_equipment import graph_value, defense
from .native_damage import extract as native_damage


def f32(x):
    return struct.unpack('<f', struct.pack('<f', x))[0]


def extract(src, tables, bindings, *, init_id=6021):
    native = native_damage(src.path('DarkSoulsRemastered.exe'))
    data = src.path('DarkSoulsRemastered.exe').read_bytes()
    nt = struct.unpack_from('<I',data,0x3c)[0]
    count = struct.unpack_from('<H',data,nt+6)[0]
    opt = struct.unpack_from('<H',data,nt+20)[0]
    sections = [struct.unpack_from('<4I',data,nt+24+opt+i*40+8) for i in range(count)]
    def raw(rva,size):
        for _,start,length,offset in sections:
            if start<=rva and rva+size<=start+length:return data[offset+rva-start:offset+rva-start+size]
        raise ValueError(f'non-file-backed native equipment RVA {rva:x}')
    proof = [dict(name=name,rva=start,end_rva=end,sha256=hashlib.sha256(raw(start,end-start)).hexdigest())
             for name,start,end in (
                 ('PC_weapon_channels_and_scaling',0x2d81b0,0x2d8acb),
                 ('requirements',0x2d91d0,0x2d92e6),
                 ('weapon_reinforcement_lookup',0x5304a0,0x5305b2),
                 ('physical_armor_getter',0x63cf60,0x63cffc),
                 ('effect_stamina_add',0x402b20,0x402b63),
                 ('humanoid_stamina_regen',0x35f640,0x35f680))]
    if init_id not in (6021,6270,6000):
        raise ValueError('unreviewed humanoid equipment profile')
    init = tables['CharaInitParam'].rows[init_id]
    weapon_id,shield_id = init['equip_Wep_Right'],init['equip_Wep_Left']
    expected={6021:(209008,1456005),6270:(201010,1450010),6000:(206003,1472003)}[init_id]
    if (weapon_id,shield_id)!=expected:raise ValueError('unreviewed humanoid equipment')
    def equipment(table,rid,reinforce):
        base=tables[table].rows[rid-rid%100]
        reinforcement_id=int(base['reinforceTypeId'])+rid%100
        row=tables[reinforce].rows.get(reinforcement_id)
        return base,row,reinforcement_id
    weapon,reinf,reinf_id=equipment('EquipParamWeapon',weapon_id,'ReinforceParamWeapon')
    shield,sreinf,sreinf_id=equipment('EquipParamWeapon',shield_id,'ReinforceParamWeapon')
    graph=tables['CalcCorrectGraph'].rows[weapon['correctType']]
    # This profile's requirements are met in both modes. Do not export an
    # approximate penalty for another NPC/weapon binding.
    attrs=('baseStr','baseDex','baseMag','baseFai')
    required=('properStrength','properAgility','properMagic','properFaith')
    if any(init[a]<weapon[r] for a,r in zip(attrs,required)):
        raise ValueError('Oscar needs unbound unmet-requirement path')
    coeff=('correctStrength','correctAgility','correctMagic','correctFaith')
    rates=('correctStrengthRate','correctAgilityRate','correctMagicRate','correctFaithRate')
    def scaling(index,two):
        level=int(init[attrs[index]]*(native['requirement_curve']['two_hand_strength'] if two and index==0 else 1))
        value=f32(weapon[coeff[index]]*(reinf[rates[index]] if reinf else 1))
        return f32(1+f32(value*f32(graph_value(graph,level)/10000)))
    def ar(two):
        factors=[scaling(i,two) for i in range(4)]
        physical=f32(f32(factors[0]-1)+f32(factors[1]-1)+1)
        magical=f32(f32(factors[2]-1)+f32(factors[3]-1)+1)
        bases=[f32(weapon[k]*(reinf[r] if reinf else 1)) for k,r in zip(
            ('attackBasePhysics','attackBaseMagic','attackBaseFire','attackBaseThunder'),
            ('physicsAtkRate','magicAtkRate','fireAtkRate','thunderAtkRate'))]
        return [f32(bases[0]*physical),f32(bases[1]*magical),bases[2],bases[3]]
    armor=[]
    for field in ('equip_Helm','equip_Armer','equip_Gaunt','equip_Leg'):
        rid=init[field]
        if rid<0:continue
        base,row,reid=equipment('EquipParamProtector',rid,'ReinforceParamProtector')
        # This exact source set has missing7206; a future data change must be
        # reviewed before accepting new reinforcement/poise semantics.
        if row is not None and init_id==6021:raise ValueError('unreviewed Oscar armor reinforcement row')
        values=defense(base)
        if row is not None:
            # Pinned native getter63cf60 multiplies the physical base by the
            # reinforcement's first float. This reviewed Chain+8 row uses the
            # identical rate for all channels and unit subtype multipliers.
            armor_rates=[row[k] for k in ('physicsDefRate','magicDefRate','fireDefRate','thunderDefRate')]
            if len(set(armor_rates))!=1 or any(row[k]!=1 for k in ('slashDefRate','blowDefRate','thrustDefRate')):
                raise ValueError('unreviewed humanoid armor reinforcement channels')
            values=[f32(v*armor_rates[0]) for v in values]
        armor.append(dict(id=rid,reinforcement_id=reid,reinforcement_present=row is not None,
                          defense=values,poise=base['saDurability'],
                          recovery=base['corectSARecover'],weight=base['weight']))
    effect_ids=(5446,6300) if init_id==6021 else tuple(int(tables['NpcParam'].rows[init_id][f'spEffectID{i}']) for i in range(8) if tables['NpcParam'].rows[init_id][f'spEffectID{i}']>0)
    effects={i:tables['SpEffectParam'].rows[i] for i in effect_ids}
    if init_id==6021 and effects[5446]['staminaRecoverChangeSpeed']!=20:raise ValueError('Oscar regen effect changed')
    attacks={}
    costs={}
    for binding in bindings:
        aid=binding['attack'];row=binding['attack_row'];two=binding['clip']%10000>=4000
        rating=ar(two)
        channels=[f32(f32(rating[i]*row[correction]/100)+row[add]) for i,(correction,add) in enumerate(zip(
            ('atkPhysCorrection','atkMagCorrection','atkFireCorrection','atkThunCorrection'),
            ('atkPhys','atkMag','atkFire','atkThun')))]
        attack=dict(id=aid,channels=channels,attribute=row['atkAttribute'],unblockable=bool(row['disableGuard']),
                    stamina=f32(weapon['attackBaseStamina']*row['atkStamCorrection']/100),
                    poise=f32(weapon['saWeaponDamage']*row['atkSuperArmorCorrection']/100),damage_level=row['dmgLevel'])
        if aid in attacks and attacks[aid]!=attack:raise ValueError('mode-dependent PC attack collision')
        attacks[aid]=attack;costs[binding['clip']]=binding['stamina']
    return dict(init=dict(init),weapon=weapon_id,shield=shield_id,weapon_reinforcement=reinf_id,
                weapon_reinforcement_present=reinf is not None,shield_reinforcement=sreinf_id,
                shield_stability=f32(shield['staminaGuardDef']*(sreinf['staminaGuardDefRate'] if sreinf else 1)),
                shield_guard=[shield[k] for k in ('physGuardCutRate','magGuardCutRate','fireGuardCutRate','thunGuardCutRate')],
                sword_guard=[weapon[k] for k in ('physGuardCutRate','magGuardCutRate','fireGuardCutRate','thunGuardCutRate')],
                sword_stability=weapon['staminaGuardDef'],armor=armor,ar_one=ar(False),ar_two=ar(True),
                attacks=list(attacks.values()),costs=costs,
                stamina=int(graph_value(tables['CalcCorrectGraph'].rows[101],init['baseEnd'])),
                regen_add=sum(e['staminaRecoverChangeSpeed'] for e in effects.values()),effects=effects,
                native_proof=proof,native_executable_sha256=native['executable_sha256'])


def header(data, *, entity=6024):
    def floats(values):return ','.join(f'{float(v):.9f}f' for v in values)
    init=data['init'];attributes=[init[k] for k in ('baseVit','baseWil','baseEnd','baseStr','baseDex','baseDurability','baseMag','baseFai')]
    actor={6024:'Oscar',6270:'Crestfallen',6001:'Solaire'}[entity]
    namespace={6024:'humanoid_source',6270:'crestfallen_source',6001:'solaire_source'}[entity]
    lines=['// Generated by dsconv.gameplay.humanoid_equipment from pinned local DSR sources.',
           '#pragma once','#include "equipment_source_tables.h"','#include "../progression/character_stats.h"',
           f'namespace ds::gameplay::{namespace} {{',
           f'inline constexpr uint32_t k{actor}={entity},kSword={data["weapon"]},kShield={data["shield"]};',
           f'inline constexpr CharacterStats k{actor}Stats='+'{{'+','.join(map(str,attributes))+'},'+str(init['soulLv'])+'};',
           f'inline constexpr unsigned kHumanity={init["baseLuc"]},kStamina={data["stamina"]};',
           f'inline constexpr float kRegenAdd={float(data["regen_add"]):.9f}f;',
           'inline constexpr float kSwordArOne[4]={'+floats(data['ar_one'])+'},kSwordArTwo[4]={'+floats(data['ar_two'])+'};',
           'inline constexpr float kShieldGuard[4]={'+floats(data['shield_guard'])+'},kSwordGuard[4]={'+floats(data['sword_guard'])+'};',
           f'inline constexpr float kShieldStability={data["shield_stability"]:.9f}f,kSwordStability={data["sword_stability"]:.9f}f;',
           'inline constexpr combat_source::Armor kArmor[]={']
    for a in data['armor']:lines.append('    {%d,{%s},%.9ff,%.9ff},'%(a['id'],floats(a['defense']),a['poise'],a['recovery']))
    lines+=['};','inline constexpr combat_source::NpcAttack kAttacks[]={']
    for a in data['attacks']:
        p,m,f,l=a['channels']
        lines.append('    {%d,%.9ff,%.9ff,%s,%.9ff,%.9ff,%.9ff,%d,%.9ff,%d},'%(
            a['id'],p,a['stamina'],'true' if a['unblockable'] else 'false',m,f,l,a['attribute'],a['poise'],a['damage_level']))
    lines+=['};','struct MotionCost { uint32_t clip;float stamina; };','inline constexpr MotionCost kCosts[]={']
    for clip,cost in sorted(data['costs'].items()):lines.append('    {%d,%.9ff},'%(int(clip),cost))
    lines+=['};',f'}} // namespace ds::gameplay::{namespace}','']
    return '\n'.join(lines)

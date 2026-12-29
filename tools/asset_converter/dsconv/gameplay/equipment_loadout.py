"""Bounded player loadout data from the local DSR params; no invented item effects."""
from pathlib import Path
import json
import re
from ..gameparam import scan_gameparam
from .sources import Sources, fmg_tables
from .melee_equipment import defense

from ..player import PLAYER_ARMOR, PLAYER_PACK_ARMOR
from ..weapon_packs import ROLL_PACK
# The c0000 armor, then the pack armor (player.PLAYER_PACK_ARMOR, chars/c0000/ar_<id>.dsa).
ARMOR = tuple(ident for ident, _ in PLAYER_ARMOR) + PLAYER_PACK_ARMOR
# EquipParamProtector.equipModelCategory -> EquipmentSlot (Head 4, Chest 5, Hands 6, Legs 7)
ARMOR_SLOT = {5: 4, 2: 5, 1: 6, 6: 7}
# Rings whose whole effect the port applies. The other rows are wearable and say so with supported = false.
SUPPORTED_RINGS = (100, 101, 104, 105, 106, 107, 108, 109, 110, 111, 113, 114, 115, 116, 117, 120, 121, 122, 123, 124, 125, 126, 127, 128, 137, 139,
                   119, 138, 142, 145, 143, 146, 147, 148, 149, 150)
# Rings whose rule is a stateInfo and lives in ProgressionState: item discovery (itemDiscovery), the two rings that
# break at death (resolveDeath; native 0x401DD0 and 0x362160 treat states 159 and 160 alike, 160 also under a curse).
STATE_RINGS = {121: (2100, 66), 126: (2130, 159), 127: (2131, 160)}
# Rings whose whole effect another table or a rule of the runtime holds: 123 hearingSearchEnemyCut (hearing_tables,
# equippedNoise), 124 the sight cut (Ring.sight, equippedSight), 125 the priority that keeps the water's penalty off
# (ailments.kDryRings, GameRuntime::bindPlayerLocomotion), 138 nothing but its effect id, which the scripts of m16 ask for,
# 145 maxDurability 10 (SpEffect 2270): the wear counter's limit is 10 + that (durability.h kThriftyRing, native 0x74BA80, kb 305).
# 137 a condition the talk scripts ask for, 139 the lava's burn under its shield (ailments.kBurnRing).
# The row of 139 (2210) also names a fire attack of 80; what applies it was not found, so it does nothing here.
RULE_ELSEWHERE = (123, 124, 125, 137, 138, 139, 145)
UNEXPLAINED_FIELDS = {2210: {"fireAttackPower", "spAttribute"}}
# Rings with a native rule about one field: the ring's SpEffect, the field and its value.
# 116 (0x2D94A0): a cast takes 2 of the 3 units one use is counted in; the catalyst 1306000 (state 203) 6, both 3.
# 117 (0x3AD3F0, 0x3AD560, 0x387E30): backstab and riposte use the ThrowParam rows + 100000, whose clips put CRITICAL_EFFECT
# on the attacker during every blow. 128 (0x2DFF10): below a quarter of the load the MoveParam row is 16.
# 119 (0x402D80, 0x4296C0, 0x2E05E0): the shooter's bowDistRate adds to the weapon's: Bullet.dist x ((weapon rate + 100) / 100 + ring rate / 100).
# 142 (0x32D6F0): a death processed while the player lives and state 199 is on him puts SpEffect 2241 (changeHpPoint -30 = +30 HP)
# on him; the weapon effects EYE_DRAIN_STATE carry state 199 too and last their endurance after the hit that applied them.
EYE_RING, EYE_EFFECT, EYE_STATE = 142, 2241, 199
RULE_FIELDS = {142: (2240, "stateInfo", 199), 119: (2080, "stateInfo", 168), 116: (2060, "stateInfo", 194), 117: (36, "throwCondition", 5), 128: (2121, "stateInfo", 115)}
CRITICAL_EFFECT = 38
USE_UNITS, CAST_COST, CHEAP_CAST_COST, DEAR_CAST_COST = 3, 3, 2, 6
DEAR_CATALYST = 1306000
NIMBLE_MOVE = 16                                    # MoveParam: the walks and runs of row 0, rolls and backstep of its own
NIMBLE_ROLLS = (735, 736, 737, 738)                 # in the clip pack weapon_packs.ROLL_PACK
# Why a ring does nothing yet (its SpEffectParam field or stateInfo -> the missing system).
RING_GAPS = {
    102: "covenant state 190", 103: "covenant state 188",
    130: "covenant state 169", 141: "state 193 not recovered",
    144: "physicsAttackRate under state 197 not recovered"}
NEUTRAL_EFFECT = 2320   # a covenant ring: every rate 1, every value 0 (stateInfo aside)
CHANNELS = ("physics", "magic", "fire", "thunder")
RESISTANCES = tuple(f"regist{k}ChangeRate" for k in ("Poizon", "Illness", "Blood", "Curse"))
# SpEffectParam fields the Effect row carries.
EFFECT_FIELDS = {"maxHpRate", "maxStaminaRate", "equipWeightChangeRate", "soulRate", "staminaRecoverChangeSpeed",
                 "changeSuperArmorPoint", "changeMagicSlot", "conditionHp", *RESISTANCES,
                 *(c + "AttackPowerRate" for c in CHANNELS), *(c + "DiffenceRate" for c in CHANNELS),
                 *(c + "Diffence" for c in CHANNELS),
                 *(c + "DamageCutRate" for c in ("slash", "blow", "thrust", "neutral", "magic", "fire", "thunder"))}
# Fields without a rule of their own: icons, targets, visuals, priorities, and which attack the rates belong to.
DESCRIPTIVE = re.compile(r"effectTarget|vowType|iconId|spCategory|categoryPriority|vfx|stateInfo|useSpEffectEffect|"
                         r"(wep|mag|miracle)ParamChange|bCurrHPIndependeMaxHP|dmgLv_")
# The hearing cut: hearing_tables.py; the sight cut: Ring.sight; throwCondition: RULE_FIELDS.
ELSEWHERE_FIELDS = ("hearingSearchEnemyCut", "sightSearchEnemyCut", "throwCondition", "bowDistRate", "atkOccurrenceSpEffectId", "maxDurability")
# Armor residents the port does not apply: contact damage of 200000-203000 (states 123-126), and 570000's soul rate,
# whose cyclic HP loss (cycleOccurrenceSpEffectId 6961) has no system; the bonus alone would be wrong.
ARMOR_GAPS = {6310: "state 123", 6320: "state 124", 6330: "state 125", 6340: "state 126", 6960: "cyclic HP loss 6961"}


def check_armor(rows):
    from ..player import ARMOR_SETS, UNOBTAINABLE_ARMOR_SETS
    known = {i for i in rows if 10000 <= i < 900000}
    left_out = {i for i in known if i // 10000 in UNOBTAINABLE_ARMOR_SETS}
    if set(ARMOR) != known - left_out or any(i % 1000 for i in known):
        raise ValueError(f"player armor list differs from EquipParamProtector: {sorted(set(ARMOR) ^ (known - left_out))}")


def worn_effect(rows, ident, *, complete):
    """The Effect values of a resident SpEffectParam row, None when it changes nothing the port knows.
    complete: refuse a row with a rule outside EFFECT_FIELDS."""
    effect, neutral = rows[ident], rows[NEUTRAL_EFFECT]
    other = [k for k, v in effect.items() if v != neutral[k] and k not in EFFECT_FIELDS and k not in ELSEWHERE_FIELDS
             and not DESCRIPTIVE.search(k) and k not in UNEXPLAINED_FIELDS.get(ident, ())]
    if other and complete:
        raise ValueError(f"SpEffectParam {ident}: unreviewed {other}")
    cuts = {effect[c + "DamageCutRate"] for c in ("slash", "blow", "thrust", "neutral", "magic", "fire", "thunder")}
    rates = {effect[c + "AttackPowerRate"] for c in CHANNELS}
    if len(cuts) != 1 or len(rates) != 1:
        raise ValueError(f"SpEffectParam {ident}: rates differ by channel")
    rate = rates.pop()
    # wepParamChange 3: the rates do not touch weapon attacks; magParamChange / miracleParamChange: they touch those spells.
    result = dict(id=ident, hp=effect["maxHpRate"], stamina=effect["maxStaminaRate"], load=effect["equipWeightChangeRate"],
                  souls=effect["soulRate"], taken=cuts.pop(), attack=1.0 if effect["wepParamChange"] == 3 else rate,
                  sorcery=rate if effect["magParamChange"] else 1.0, miracle=rate if effect["miracleParamChange"] else 1.0,
                  defense=[effect[c + "DiffenceRate"] for c in CHANNELS],
                  resist=[effect[k] for k in RESISTANCES], condition=effect["conditionHp"],
                  defense_add=[effect[c + "Diffence"] for c in CHANNELS], regen=effect["staminaRecoverChangeSpeed"],
                  poise=effect["changeSuperArmorPoint"], slots=effect["changeMagicSlot"], state=effect["stateInfo"])
    plain = dict(result, id=0, state=0, condition=-1.0)
    neutral_values = dict(plain, hp=1.0, stamina=1.0, load=1.0, souls=1.0, taken=1.0, attack=1.0, sorcery=1.0, miracle=1.0,
                          defense=[1.0] * 4, resist=[1.0] * 4, defense_add=[0] * 4, regen=0, poise=0, slots=0)
    return None if plain == neutral_values else result


def extract(game_dir):
    src = Sources.open(Path(game_dir))
    tables, report = scan_gameparam(src.root)
    text, _ = fmg_tables(src)
    check_armor(tables["EquipParamProtector"].rows)
    effects = tables["SpEffectParam"].rows
    armor = []
    for ident in ARMOR:
        row = tables["EquipParamProtector"].rows[ident]
        residents = [int(row[k]) for k in ("residentSpEffectId", "residentSpEffectId2", "residentSpEffectId3") if row[k] > 0]
        worn = []
        for resident in residents:
            if resident in ARMOR_GAPS:
                continue
            effect = worn_effect(effects, resident, complete=True)
            if effect:
                worn.append(effect)
        if len(worn) > 1:
            raise ValueError(f"armor {ident}: two resident effects")
        armor.append(dict(id=ident, slot=ARMOR_SLOT[int(row["equipModelCategory"])], weight=row["weight"],
                          defense=defense(row), poise=row["saDurability"],
                          recovery=row["corectSARecover"],
                          hides=[n for n in range(48) if row.get(f"invisibleFlag{n:02d}")],
                          durability=row["durabilityMax"], model=row["equipModelId"],
                          category=row["equipModelCategory"], worn=worn[0] if worn else None,
                          gaps=[ARMOR_GAPS[r] for r in residents if r in ARMOR_GAPS]))
    rings = []
    accessories = tables["EquipParamAccessory"].rows
    ring_ids = sorted(i for i in accessories if 100 <= i < 200)
    if set(ring_ids) != set(SUPPORTED_RINGS) | set(RING_GAPS):
        raise ValueError("EquipParamAccessory rings changed")
    for ident in ring_ids:
        row = accessories[ident]
        effect = effects[int(row["refId"])]
        supported = ident in SUPPORTED_RINGS
        if ident in STATE_RINGS and ((row["refId"], effect["stateInfo"]) != STATE_RINGS[ident] or row["isEquipOutBrake"]):
            raise ValueError(f"ring {ident}: its rule belongs to effect and state {STATE_RINGS[ident]}")
        if ident in RULE_FIELDS:
            effect_id, field, value = RULE_FIELDS[ident]
            if row["refId"] != effect_id or effect[field] != value:
                raise ValueError(f"ring {ident}: its rule belongs to effect {effect_id} with {field} {value}")
        elif supported and effect["throwCondition"]:
            raise ValueError(f"ring {ident}: throwCondition without a rule")
        worn = worn_effect(effects, int(row["refId"]), complete=supported) if supported else None
        if supported and worn is None and not any(ident in rules for rules in (STATE_RINGS, RULE_ELSEWHERE, RULE_FIELDS)):
            raise ValueError(f"ring {ident}: supported without an effect")
        rings.append(dict(id=ident, name=text["Accessory_name"][ident], effect=row["refId"], weight=row["weight"],
                          worn=worn, independent_hp=bool(effect["bCurrHPIndependeMaxHP"]),
                          break_on_remove=bool(row["isEquipOutBrake"]), state=effect["stateInfo"],
                          supported=supported, gap=RING_GAPS.get(ident), sight=effect["sightSearchEnemyCut"]))
    move, light = tables["MoveParam"].rows[NIMBLE_MOVE], tables["MoveParam"].rows[0]
    if tuple(move["escape" + d] for d in "FBLR") != NIMBLE_ROLLS or any(
            move[k] != light[k] for k in ("superDash", *(a + d for a in ("walk", "dash") for d in "FBLR"))):
        raise ValueError(f"MoveParam {NIMBLE_MOVE} changed")
    blow = {effects[CRITICAL_EFFECT][c + "AttackRate"] for c in CHANNELS}
    if len(blow) != 1:
        raise ValueError(f"effect {CRITICAL_EFFECT}: attack rate differs between channels")
    if effects[2240]["atkOccurrenceSpEffectId"] != EYE_EFFECT or effects[EYE_EFFECT]["changeHpPoint"] >= 0:
        raise ValueError("effect 2240 / 2241 changed")
    drains = {}
    for ident, row in sorted(tables["EquipParamWeapon"].rows.items()):
        for k in ("spEffectBehaviorId0", "spEffectBehaviorId1", "spEffectBehaviorId2"):
            e = effects.get(row[k]) if row[k] > 0 else None
            if e and e["stateInfo"] == EYE_STATE and e["changeHpPoint"] < 0:
                if ident % 1000 == 0:
                    drains[ident] = dict(weapon=ident, effect=int(row[k]), heal=-e["changeHpPoint"], seconds=e["effectEndurance"])
                elif ident // 1000 * 1000 not in drains:
                    raise ValueError(f"weapon {ident}: drain effect without its base weapon")
    if effects[2270]["maxDurability"] != 10:
        raise ValueError("effect 2270: maxDurability changed (durability.h kThriftyUses)")
    bow_rate = effects[RULE_FIELDS[119][0]]["bowDistRate"]
    if not 0 < bow_rate <= 999:
        raise ValueError(f"effect 2080: bowDistRate {bow_rate}")
    return dict(armor=armor, rings=rings, bow_range_rate=bow_rate / 100, eye_heal=-effects[EYE_EFFECT]["changeHpPoint"],
                eye_drains=list(drains.values()), critical_rate=blow.pop(), source_manifest=src.manifest(), param_report=report)


def header(data):
    def f(x):
        s = format(float(x), '.9g')
        return s + ('' if '.' in s or 'e' in s else '.0') + 'f'
    join = lambda values: ','.join(map(f, values))
    worn = {e['id']: e for e in [r['worn'] for r in data['armor'] + data['rings']] if e}
    index = {ident: i + 1 for i, ident in enumerate(sorted(worn))}
    lines = [
        '// GENERATED by dsconv.gameplay.equipment_loadout from local DSR GameParam.', '#pragma once', '#include <cstdint>',
        'namespace ds::gameplay::loadout_source {',
        '// What a worn piece or ring does (its resident SpEffectParam row). Rates: maximum HP, stamina and load, souls,',
        '// damage taken, weapon attack, sorcery and miracle attack, the four defenses (physical, magic, fire, lightning),',
        '// poison, toxic, bleed and curse resistance. Added: defenses, stamina recovery per second, poise, attunement slots. condition: only at or',
        '// below this percentage of the maximum HP, -1 for always.',
        'struct Effect { uint32_t id; float hp,stamina,load,souls,taken,attack,sorcery,miracle,defense[4],resist[4],condition; '
        'int16_t defense_add[4]; int8_t regen,poise,slots; };',
        'inline constexpr Effect kEffects[] = {',
        '    {0,1.0f,1.0f,1.0f,1.0f,1.0f,1.0f,1.0f,1.0f,{1.0f,1.0f,1.0f,1.0f},{1.0f,1.0f,1.0f,1.0f},-1.0f,{0,0,0,0},0,0,0},']
    for ident in sorted(worn):
        e = worn[ident]
        lines.append('    {%d,%s,{%s},{%s},%s,{%s},%d,%d,%d},' % (
            ident, join(e[k] for k in ('hp', 'stamina', 'load', 'souls', 'taken', 'attack', 'sorcery', 'miracle')),
            join(e['defense']), join(e['resist']), f(e['condition']), ','.join(str(int(v)) for v in e['defense_add']),
            e['regen'], e['poise'], e['slots']))
    lines += ['};', '// defense: physical, strike, slash, thrust, magic, fire, lightning. worn: kEffects index, 0 for none.',
              'struct Armor { uint32_t id; uint8_t slot; float weight,defense[7],poise,recovery; uint16_t durability; uint8_t worn; };',
              'inline constexpr Armor kArmor[] = {']
    for a in sorted(data['armor'], key=lambda a: a['id']):
        lines.append('    {%d,%d,%s,{%s},%s,%d,%d},' % (a['id'], a['slot'], f(a['weight']), join(a['defense']),
                     join((a['poise'], a['recovery'])), a['durability'], index[a['worn']['id']] if a['worn'] else 0))
    lines += ['};', 'inline const Armor* armor(uint32_t id) {', '    unsigned lo=0,hi=sizeof(kArmor)/sizeof(kArmor[0]);',
              '    while(lo<hi) {const unsigned mid=(lo+hi)/2;if(kArmor[mid].id==id)return &kArmor[mid];if(kArmor[mid].id<id)lo=mid+1;else hi=mid;}',
              '    return nullptr;', '}',
              '// supported: false when the ring can be worn but the port has no rule for its effect yet (equipment_loadout.RING_GAPS).',
              '// independent_hp: current HP stays when the maximum changes. break_on_remove: isEquipOutBrake.',
              "// sight: percent taken from every enemy's eye distance (SpEffectParam.sightSearchEnemyCut).",
              'struct Ring { uint32_t id,effect; float weight; uint8_t worn; bool independent_hp,break_on_remove,supported; uint8_t sight; };',
              'inline constexpr Ring kRings[] = {']
    b = lambda value: str(bool(value)).lower()
    for r in data['rings']:
        lines.append('    {%d,%d,%s,%d,%s,%s,%s,%d},' % (r['id'], r['effect'], f(r['weight']), index[r['worn']['id']] if r['worn'] else 0,
                     b(r['independent_hp']), b(r['break_on_remove']), b(r['supported']), r['sight']))
    lines += ['};', 'inline const Ring* ring(uint32_t id) { for(const auto& r:kRings)if(r.id==id)return &r;return nullptr; }',
              '// Rings with a native rule: more casts of every spell, stronger backstabs and ripostes, the nimble roll.',
              'constexpr uint32_t kManyCastsRing=116,kCriticalRing=117,kNimbleRing=128;',
              f'constexpr uint32_t kBowRangeRing=119; constexpr float kBowRangeRate={f(data["bow_range_rate"])}; // SpEffectParam 2080 bowDistRate: added to the launcher range factor',
              f'constexpr uint32_t kEvilEyeRing={EYE_RING},kEvilEyeEffect={EYE_EFFECT}; constexpr float kEvilEyeHeal={f(data["eye_heal"])}; // SpEffect 2241: HP given to the player by every death while state 199 is on him',
              '// Weapons whose hit puts a state-199 drain effect on the wielder: HP given at once, and the seconds the state lasts.',
              'struct EyeDrain { uint32_t weapon,effect; float heal,seconds; };',
              'inline constexpr EyeDrain kEyeDrains[] = {', *('    {%d,%d,%s,%s},' % (d['weapon'], d['effect'], f(d['heal']), f(d['seconds'])) for d in data['eye_drains']), '};',
              'inline const EyeDrain* eyeDrain(uint32_t weapon_base) { for(const auto& d:kEyeDrains)if(d.weapon==weapon_base)return &d;return nullptr; }',
              f'constexpr float kCriticalRate={f(data["critical_rate"])}; // SpEffectParam {CRITICAL_EFFECT}, every channel of every blow',
              f'constexpr uint32_t kNimbleMove={NIMBLE_MOVE},kNimbleRolls[]={{{",".join(map(str, NIMBLE_ROLLS))}}},kNimblePack={ROLL_PACK};',
              '// A use of a spell is counted in kUseUnits; a cast takes kCastCost of them, with the ring or the crystal catalyst',
              '// kDearCatalyst (worn on either hand) other numbers, with both the plain one.',
              f'constexpr uint8_t kUseUnits={USE_UNITS},kCastCost={CAST_COST},kCheapCastCost={CHEAP_CAST_COST},kDearCastCost={DEAR_CAST_COST};',
              f'constexpr uint32_t kDearCatalyst={DEAR_CATALYST};',
              '} // namespace ds::gameplay::loadout_source', '']
    return '\n'.join(lines)


if __name__=='__main__':
    import argparse
    p=argparse.ArgumentParser();p.add_argument('game');p.add_argument('--header',type=Path,required=True);p.add_argument('--json',type=Path,required=True);a=p.parse_args()
    data=extract(a.game);a.header.write_text(header(data));a.json.write_text(json.dumps(data,indent=2,default=str)+'\n')

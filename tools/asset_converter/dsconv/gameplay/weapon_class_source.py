"""Original per-class player moveset facts for the weapon-class packs (stage 1).

Numeric tables only (ids, flags, numbers); no game text. Weapon names in comments are the
community (Paramdex) English names. Consumers: the class pack builder (Task 2), the slimmed player
file (Task 3) and the equipment row generator (Task 8). They iterate ENABLED_GROUPS, never
CLASS_GROUPS directly.

Provenance (research index `extracted/gamedata.sqlite` under the shared research root, built from
the owner's DSR install; executable SHA-256 7316a495...dc71a):
- EquipParamWeapon rows (wepmotionCategory, spAtkcategory, behaviorVariationId, requirements,
  base damage, enableGuard/enableParry, throwAtkRate) -> WEAPONS.
- c0000.anibnd a<group>.tae animation lists and their imports (`tae_animations`: type-1 full
  imports `imports_all_from`, HKX-only imports `imports_hkx_from`) -> GROUP_CLIPS, FULL_IMPORTS,
  HKX_IMPORTS. Player clip ids are `group * 10000 + id`.
- chr/c0000 ESD machine 1: state 55 plays the left-hand attack `ChangeGeneralAnimCategorized(
  anim_category=0, anim_id=5000 + GetEquipWeaponCategory(2))`, state 86 the parry
  `5100 + GetEquipWeaponCategory(2)`, state 57 the broken-weapon left attack 5005 + same (no
  durability in stage 1). Every melee and shield group has 5000/5002/5003 and its resolved clip
  carries TAE307 PCBehavior type 2, judge 400 (BehaviorParam_PC row variation*1000+400 exists for
  every weapon here). Parry clips carry TAE1 AttackType 64 (Parry), judge 450.
- Criticals: ThrowParam atkAnimId 3400 (backstab) and 3201 (riposte), TAE304 judges 500/501 and
  510/511, resolved in the wepmotionCategory group (as dsconv.gameplay.critical_attacks does).

Override rule (knowledge base gameplay_semantics, topic weapon.motion.special_category, status
HYPOTHESIS): a weapon plays `spAtkcategory*10000+id` when its special group has that id, else
`wepmotionCategory*10000+id`. Supported by data: special groups are partial sets, Drake Sword
variation 2305 has the only judge-320 row, used only by a58_4300, and its own judge-580 attack
(a58_4900 -> a53_4900); a variation's own AtkParam rows (variation*1000+judge) cover exactly the ids
its special group holds (Hand Axe 3001: light, heavy and left; Tail Axe 3004: heavy only); the
Halberd's a108 holds only light attacks, dead data under a heavy-only rule. No native code read;
the selection function is not identified.

Gaps (recorded in the knowledge base and the local research notes, never substituted):
- a27 (Rapier) has no 3800/3801/3810/4800/4801/4810: the original's plunge source for it is unknown.
- GetEquipWeaponCategory(2) (left clip offset 0/2/3) is not identified natively; the values match
  wepmotionOneHandId (0, 2 great weapons, 3 spears/halberds), probably the right-hand weapon's.
- Which input starts a left-hand attack vs guard vs parry (IsNewLeftHandAtkFromStay is native).
- Multi-judge criticals (500+501, 510+511) for groups 26/30/32/33/35 exceed the reviewed
  single-TAE304 critical generator.
"""
from __future__ import annotations

from typing import NamedTuple


class WeaponFacts(NamedTuple):
    """EquipParamWeapon fields used by the pack builder and the equipment generator."""
    motion: int               # wepmotionCategory (player TAE group)
    special: int              # spAtkcategory (override group, 0 = none)
    variation: int            # behaviorVariationId (BehaviorParam_PC = 100000000 + variation*1000 + judge)
    model: int                # equipModelId (parts/WP_A_<model>)
    strength: int             # properStrength
    dexterity: int            # properAgility
    intelligence: int         # properMagic
    faith: int                # properFaith
    physical: int             # attackBasePhysics
    magic: int                # attackBaseMagic
    fire: int                 # attackBaseFire
    lightning: int            # attackBaseThunder
    strength_scaling: float   # correctStrength
    dexterity_scaling: float  # correctAgility
    graph: int                # correctType (CalcCorrectGraph row)
    guard: int                # enableGuard
    parry: int                # enableParry
    left_hand: int            # leftHandEquipable
    two_hand: int             # bothHandEquipable
    one_hand_motion: int      # wepmotionOneHandId
    critical_rate: int        # throwAtkRate


class Critical(NamedTuple):
    """A backstab (3400) or riposte (3201): resolved clip, TAE304 judges, BehaviorParam_PC and
    AtkParam_Pc rows (refType 0, throwFlag 2), one per judge."""
    logical: int
    clip: int
    judges: tuple[int, ...]
    behaviors: tuple[int, ...]
    attacks: tuple[int, ...]


# Motion group -> stage-1 weapon ids (spec table plus the weapons already in kEquipment).
# Bow (44) stays in the player file; no greatshield (47) is in reach.
CLASS_GROUPS: dict[int, tuple[int, ...]] = {
    20: (100000, 103000),                                   # Dagger, Bandit's Knife
    23: (200000, 201000, 202000, 203000, 206000, 211000),   # straight swords incl. Drake Sword
    25: (310000,),                                          # Black Knight Sword
    26: (350000, 355000),                                   # Zweihander, Black Knight Greatsword
    27: (601000,),                                          # Rapier
    28: (400000,),                                          # Scimitar
    30: (700000, 701000, 705000),                           # Hand Axe, Battle Axe, Gargoyle Tail Axe
    32: (751000,),                                          # Demon's Greataxe
    33: (800000, 801000, 802000, 809000),                   # Club, Mace, Morning Star, Reinforced Club
    35: (852000,),                                          # Demon's Great Hammer
    36: (1000000, 1001000),                                 # Spear, Winged Spear
    38: (1100000, 1103000),                                 # Halberd, Gargoyle's Halberd
    48: (1400000, 1401000, 1402000, 1403000, 1404000, 1405000, 1406000, 1408000, 1409000, 1410000,
         1450000, 1451000, 1452000, 1454000, 1456000, 1460000, 1462000, 1472000, 1474000, 1478000),
}
# Classes that get packs and equipment rows now; Task 11 extends it.
ENABLED_GROUPS: tuple[int, ...] = (20, 23, 25, 26, 27, 28, 30, 32, 33, 35, 36, 38, 48)
# Stage-1 weapons kept out of the enabled classes (no row, no mesh, no clip in the pack): their
# EquipParamWeapon data changes a stat the demake models but the generator cannot carry (knowledge
# base gameplay_semantics 73). Player poison resistance is modelled (gameplay/progression/
# player_status.h equippedPoisonResistance), the resident multiplier is not.
DEFERRED_WEAPONS: dict[int, str] = {
    705000: "residentSpEffectId 6840: registPoizonChangeRate 2.0 (poison resistance x2; toxic/bleed x2)",
    1103000: "residentSpEffectId 6880: registPoizonChangeRate 1.25 (poison resistance x1.25; toxic/bleed x1.25)",
}

# kPlayerMotions logical ids (melee_equipment.py), unchanged.
MOTION_ROW_CLIPS: tuple[int, ...] = (
    3000, 3001, 3002, 3100, 3300, 3301, 3500, 3600, 3800, 3801, 3810, 3900,
    4000, 4001, 4002, 4100, 4300, 4301, 4310, 4500, 4600, 4800, 4801, 4810, 4900)
LEFT_HAND_JUDGE = 400   # TAE307 PCBehavior type 2 on every left-hand attack clip
PARRY_JUDGE = 450       # TAE1 AttackType 64 on every parry clip
LEFT_HAND_SELECTOR = (5000, 5002, 5003)   # 5000 + GetEquipWeaponCategory(2)
LOGICAL_CLIPS: tuple[int, ...] = tuple(sorted(MOTION_ROW_CLIPS + LEFT_HAND_SELECTOR))
LEFT_HAND_CLIPS: dict[int, tuple[int, ...]] = {group: LEFT_HAND_SELECTOR for group in CLASS_GROUPS}
PARRY_CLIPS: tuple[int, ...] = (5100, 5102, 5103)
CRITICAL_CLIPS: dict[int, int] = {3400: 500, 3201: 510}   # logical -> first TAE304 judge
# Everything a class pack must hold (logical ids); parry clips matter only for PARRY_WEAPONS.
PACK_CLIPS: tuple[int, ...] = tuple(sorted(set(LOGICAL_CLIPS) | set(CRITICAL_CLIPS) | set(PARRY_CLIPS)))

# Existing kPlayerMotions clips that differ from resolved_clip(): the generator overrides the
# special group only for 3300/3301/4300/4301/4310, so 4900 plays a23_4900 although a53_4900
# (Broadsword) and a58_4900 -> a53_4900 (Drake Sword) exist. Same judge 580, so the damage rows
# agree; only the animation differs. Kept for the owner's "swords fight exactly as before" rule.
DEMAKE_MOTION_DIVERGENCES: dict[tuple[int, int], int] = {(202000, 4900): 234900, (211000, 4900): 234900}

GROUP_CLIPS: dict[int, tuple[int, ...]] = {
    20: (
        3000, 3001, 3002, 3030, 3100, 3150, 3200, 3201, 3203, 3300, 3301, 3310, 3400, 3401, 3402, 3500,
        3600, 3800, 3801, 3810, 3900, 4000, 4001, 4002, 4030, 4100, 4150, 4200, 4300, 4301, 4310, 4400,
        4401, 4402, 4500, 4600, 4800, 4801, 4810, 4900, 5000, 5002, 5003, 5030, 5100, 5102, 5103, 5130,
        5150, 5200,
    ),
    23: (
        3000, 3001, 3002, 3030, 3100, 3101, 3150, 3200, 3201, 3202, 3203, 3300, 3301, 3310, 3400, 3401,
        3402, 3500, 3600, 3800, 3801, 3802, 3810, 3820, 3822, 3824, 3826, 3900, 3980, 4000, 4001, 4002,
        4030, 4100, 4150, 4200, 4300, 4301, 4310, 4400, 4401, 4402, 4500, 4600, 4800, 4801, 4810, 4900,
        5000, 5002, 5003, 5030, 5050, 5052, 5053, 5100, 5102, 5103, 5150, 5200,
    ),
    25: (
        3000, 3001, 3002, 3030, 3100, 3150, 3200, 3201, 3202, 3203, 3300, 3301, 3310, 3311, 3312, 3400,
        3401, 3402, 3500, 3600, 3800, 3801, 3802, 3810, 3900, 4000, 4001, 4002, 4030, 4100, 4150, 4200,
        4300, 4301, 4310, 4311, 4312, 4400, 4401, 4402, 4500, 4600, 4800, 4801, 4810, 4900, 5000, 5002,
        5003, 5030, 5050, 5052, 5053, 5150, 5200,
    ),
    26: (
        3000, 3001, 3002, 3030, 3100, 3150, 3200, 3201, 3202, 3203, 3300, 3301, 3310, 3400, 3401, 3402,
        3500, 3600, 3800, 3801, 3802, 3810, 3900, 4000, 4001, 4002, 4030, 4100, 4150, 4200, 4300, 4301,
        4310, 4400, 4401, 4402, 4500, 4600, 4800, 4801, 4810, 4900, 5000, 5002, 5003, 5030, 5050, 5052,
        5053, 5150, 5200,
    ),
    27: (
        3000, 3001, 3002, 3010, 3011, 3012, 3030, 3100, 3150, 3200, 3201, 3202, 3203, 3300, 3301, 3310,
        3400, 3401, 3402, 3500, 3600, 3900, 4000, 4001, 4002, 4030, 4100, 4150, 4200, 4300, 4301, 4310,
        4400, 4401, 4402, 4500, 4600, 4900, 5000, 5002, 5003, 5030, 5100, 5102, 5103, 5130, 5150, 5200,
    ),
    28: (
        3000, 3001, 3002, 3030, 3100, 3150, 3200, 3201, 3300, 3301, 3310, 3400, 3500, 3600, 3800, 3801,
        3810, 3900, 4000, 4001, 4002, 4030, 4100, 4150, 4200, 4300, 4301, 4310, 4400, 4500, 4600, 4800,
        4801, 4810, 4900, 5000, 5002, 5003, 5030, 5100, 5102, 5103, 5130, 5150, 5200,
    ),
    30: (
        3000, 3001, 3002, 3030, 3040, 3041, 3042, 3100, 3150, 3200, 3201, 3202, 3203, 3300, 3301, 3310,
        3340, 3341, 3350, 3400, 3401, 3402, 3500, 3540, 3600, 3640, 3800, 3801, 3810, 3900, 3940, 4000,
        4001, 4002, 4030, 4040, 4041, 4042, 4100, 4150, 4200, 4300, 4301, 4310, 4340, 4341, 4350, 4400,
        4401, 4402, 4500, 4540, 4600, 4640, 4800, 4801, 4810, 4900, 4940, 5000, 5002, 5003, 5030, 5040,
        5042, 5043, 5150, 5200,
    ),
    32: (
        3000, 3001, 3002, 3030, 3100, 3150, 3200, 3201, 3202, 3203, 3300, 3301, 3310, 3400, 3401, 3402,
        3500, 3600, 3800, 3801, 3810, 3900, 4000, 4001, 4002, 4030, 4100, 4150, 4200, 4300, 4301, 4310,
        4400, 4401, 4402, 4500, 4600, 4800, 4801, 4810, 4900, 5000, 5002, 5003, 5030, 5150, 5200,
    ),
    33: (
        3000, 3001, 3002, 3030, 3040, 3041, 3042, 3100, 3150, 3200, 3201, 3202, 3203, 3300, 3301, 3310,
        3340, 3341, 3350, 3400, 3401, 3402, 3500, 3540, 3600, 3640, 3800, 3801, 3810, 3900, 3940, 4000,
        4001, 4002, 4030, 4040, 4041, 4042, 4100, 4150, 4200, 4300, 4301, 4310, 4340, 4341, 4350, 4400,
        4401, 4402, 4500, 4540, 4600, 4640, 4800, 4801, 4810, 4900, 4940, 5000, 5002, 5003, 5030, 5040,
        5042, 5043, 5050, 5052, 5053, 5090, 5092, 5093, 5150, 5200,
    ),
    35: (
        3000, 3001, 3002, 3030, 3100, 3150, 3200, 3201, 3202, 3203, 3300, 3301, 3310, 3400, 3401, 3402,
        3500, 3600, 3800, 3801, 3810, 3900, 4000, 4001, 4002, 4030, 4100, 4150, 4200, 4300, 4301, 4310,
        4400, 4401, 4402, 4500, 4600, 4800, 4801, 4810, 4900, 5000, 5002, 5003, 5030, 5150, 5200,
    ),
    36: (
        3000, 3001, 3002, 3010, 3011, 3012, 3030, 3100, 3150, 3200, 3201, 3202, 3203, 3300, 3301, 3310,
        3400, 3401, 3402, 3500, 3600, 3800, 3801, 3810, 3900, 4000, 4001, 4002, 4030, 4100, 4150, 4200,
        4300, 4301, 4310, 4400, 4401, 4402, 4500, 4600, 4800, 4801, 4810, 4900, 5000, 5002, 5003, 5030,
        5150, 5200,
    ),
    38: (
        3000, 3001, 3002, 3030, 3040, 3041, 3042, 3100, 3150, 3200, 3201, 3202, 3203, 3300, 3301, 3310,
        3340, 3341, 3350, 3400, 3401, 3402, 3500, 3501, 3502, 3540, 3600, 3640, 3800, 3801, 3810, 3900,
        3940, 4000, 4001, 4002, 4030, 4040, 4041, 4042, 4100, 4150, 4200, 4300, 4301, 4310, 4340, 4341,
        4350, 4400, 4401, 4402, 4500, 4501, 4502, 4540, 4600, 4640, 4800, 4801, 4810, 4900, 4940, 5000,
        5002, 5003, 5030, 5040, 5042, 5043, 5150, 5200,
    ),
    48: (
        3000, 3001, 3002, 3030, 3100, 3150, 3200, 3201, 3300, 3301, 3310, 3400, 3500, 3600, 3800, 3801,
        3810, 3900, 4000, 4001, 4002, 4030, 4100, 4150, 4200, 4300, 4301, 4310, 4400, 4500, 4600, 4800,
        4801, 4810, 4900, 5000, 5002, 5003, 5030, 5100, 5102, 5103, 5130, 5150, 5200,
    ),
    53: (
        3300, 3301, 3310, 4300, 4301, 4310, 4900,
    ),
    58: (
        3300, 3301, 3310, 4300, 4301, 4305, 4306, 4310, 4315, 4900,
    ),
    59: (
        3300, 3301, 3310, 3340, 3341, 3350, 4300, 4301, 4310, 4340, 4341, 4350,
    ),
    72: (
        3300, 3301, 3310, 4300, 4301, 4310,
    ),
    80: (
        3300, 3301, 3310, 4300, 4301, 4310,
    ),
    91: (
        5100, 5102, 5103,
    ),
    102: (
        3000, 3001, 3002, 3300, 3301, 3310, 3340, 3341, 3350, 4000, 4001, 4002, 4300, 4301, 4310, 4340,
        4341, 4350, 5000, 5002, 5003,
    ),
    105: (
        3300, 3301, 3310, 4300, 4301, 4310,
    ),
    108: (
        3000, 3001, 3002, 3040, 3041, 3042, 4000, 4001, 4002, 4040, 4041, 4042,
    ),
    125: (
        3300, 3301, 3310, 4300, 4301, 4310,
    ),
    128: (
        3300, 3301, 3310, 4300, 4301, 4310,
    ),
}
FULL_IMPORTS: dict[int, int] = {
    203150: 233150, 203200: 233200, 203401: 233401, 203600: 273600, 203800: 233800, 203801: 233801,
    203810: 233810, 204150: 234150, 204200: 234200, 204301: 204300, 204310: 204300, 204401: 234401,
    204600: 274600, 204800: 234800, 204801: 234801, 204810: 234810, 205150: 235150, 205200: 235200,
    235000: 235050, 235002: 235052, 235003: 235053, 235100: 110, 235102: 110, 235103: 110, 255000:
    255050, 255002: 255052, 255003: 255053, 263030: 253030, 263150: 253150, 263200: 253200, 263301:
    263300, 263800: 253800, 263801: 253801, 263802: 253802, 263810: 253810, 264030: 254030, 264150:
    254150, 264200: 254200, 264301: 264300, 264800: 254800, 264801: 254801, 264810: 254810, 265000:
    265050, 265002: 265052, 265003: 265053, 265030: 255030, 265150: 255150, 265200: 255200, 273030:
    203030, 273150: 233150, 273200: 233200, 273201: 233201, 273202: 233202, 273203: 233203, 273301:
    273300, 273400: 233400, 273401: 233401, 273402: 233402, 274030: 204030, 274150: 234150, 274200:
    234200, 274301: 274300, 274310: 274300, 274400: 234400, 274401: 234401, 274402: 234402, 275030:
    205030, 275130: 205130, 275150: 235150, 275200: 235200, 283030: 233030, 283150: 233150, 283200:
    233200, 283201: 233201, 283400: 233400, 283800: 383800, 283801: 383801, 284030: 234030, 284150:
    234150, 284200: 234200, 284400: 234400, 285030: 235030, 285150: 235150, 285200: 235200, 303002:
    303001, 303030: 233030, 303042: 303041, 303100: 333100, 303150: 233150, 303200: 233200, 303201:
    333201, 303202: 333202, 303203: 333203, 303301: 303300, 303341: 303340, 303400: 333400, 303401:
    333401, 303402: 333402, 303600: 333600, 303640: 333640, 303800: 333800, 303801: 333801, 303810:
    333810, 304002: 304001, 304030: 234030, 304042: 304041, 304100: 334100, 304150: 234150, 304200:
    234200, 304301: 304300, 304341: 304340, 304400: 334400, 304401: 334401, 304402: 334402, 304600:
    334600, 304640: 334640, 304800: 334800, 304801: 334801, 304810: 334810, 305030: 235030, 305150:
    235150, 305200: 235200, 323002: 323001, 323030: 253030, 323100: 353100, 323150: 253150, 323200:
    253200, 323201: 263201, 323202: 263202, 323203: 263203, 323301: 323300, 323310: 323300, 323400:
    263400, 323401: 263401, 323402: 263402, 323500: 353500, 323600: 253600, 323800: 253800, 323801:
    253801, 323810: 253810, 323900: 353900, 324002: 324001, 324030: 254030, 324100: 354100, 324150:
    254150, 324200: 254200, 324301: 324300, 324310: 324300, 324400: 264400, 324401: 264401, 324402:
    264402, 324500: 354500, 324600: 254600, 324800: 254800, 324801: 254801, 324810: 254810, 325030:
    255030, 325150: 255150, 325200: 255200, 333030: 233030, 333150: 233150, 333200: 233200, 333300:
    333600, 333301: 333600, 333340: 333640, 333341: 333640, 334030: 234030, 334150: 234150, 334200:
    234200, 334300: 334600, 334301: 334600, 334340: 334640, 334341: 334640, 335000: 335050, 335002:
    335052, 335003: 335053, 335030: 235030, 335040: 335090, 335042: 335092, 335043: 335093, 335150:
    235150, 335200: 235200, 353002: 353001, 353030: 253030, 353150: 253150, 353200: 253200, 353201:
    263201, 353202: 263202, 353203: 263203, 353310: 353300, 353400: 263400, 353401: 263401, 353402:
    263402, 353600: 253600, 353800: 253800, 353801: 253801, 353810: 253810, 354002: 354001, 354030:
    254030, 354150: 254150, 354200: 254200, 354310: 354300, 354400: 264400, 354401: 264401, 354402:
    264402, 354600: 254600, 354800: 254800, 354801: 254801, 354810: 254810, 355030: 255030, 355150:
    255150, 355200: 255200, 363100: 383100, 363301: 363300, 363310: 363300, 363800: 233800, 363801:
    233801, 363810: 233810, 364301: 364300, 364310: 364300, 364800: 234800, 364801: 234801, 364810:
    234810, 383030: 363030, 383150: 363150, 383200: 363200, 383201: 363201, 383202: 363202, 383203:
    363203, 383341: 383340, 383400: 363400, 383401: 363401, 383402: 363402, 384030: 364030, 384150:
    364150, 384200: 364200, 384301: 384300, 384310: 384300, 384341: 384340, 384350: 384340, 384400:
    364400, 384401: 364401, 384402: 364402, 385030: 365030, 385150: 365150, 385200: 365200, 483301:
    483300, 484001: 484000, 484002: 484000, 484301: 484300, 533301: 533300, 534300: 234300, 534301:
    234301, 534310: 234310, 583300: 533300, 583301: 533301, 583310: 533310, 584301: 584300, 584306:
    584305, 584310: 584300, 584315: 584305, 584900: 534900, 593301: 593300, 593341: 593340, 594301:
    594300, 594341: 594340, 803301: 803300, 803310: 803300, 804301: 804300, 804310: 804300, 1053301:
    1053300, 1054301: 1054300, 1054310: 1054300, 1083002: 1083001, 1083042: 1083041, 1084002: 1084001,
    1084042: 1084041, 1253301: 1253300, 1253310: 1253300, 1254301: 1254300, 1254310: 1254300, 1283301:
    1283300, 1283310: 1283300, 1284310: 1284300,
}
HKX_IMPORTS: dict[int, int] = {
    203203: 203201, 203402: 203400, 204402: 204400, 233203: 233201, 233402: 233400, 234402: 234400,
    234800: 233800, 234801: 233801, 253203: 253201, 253402: 253400, 254402: 254400, 263203: 263201,
    263402: 263400, 264402: 264400, 284800: 383800, 284801: 383801, 333203: 333201, 333402: 333400,
    334402: 334400, 334800: 333800, 334801: 333801, 334810: 333810, 363203: 363201, 363402: 363400,
    364402: 364400, 584305: 584300, 1023300: 303000, 1023301: 303000, 1023310: 303001, 1023340: 303040,
    1023341: 303040, 1023350: 303041, 1024300: 304000, 1024301: 304000, 1024310: 304001, 1024340:
    304040, 1024341: 304040, 1024350: 304041,
}
WEAPONS: dict[int, WeaponFacts] = {
    100000: WeaponFacts(20, 0, 2000, 100, 5, 8, 0, 0, 56, 0, 0, 0, 13, 85, 0, 0, 1, 1, 1, 0, 31),  # Dagger
    103000: WeaponFacts(20, 72, 2001, 101, 6, 12, 0, 0, 56, 0, 0, 0, 13, 85, 0, 0, 1, 1, 1, 0, 47),  # Bandit's Knife
    200000: WeaponFacts(23, 0, 2300, 207, 8, 10, 0, 0, 78, 0, 0, 0, 51, 51, 0, 1, 0, 1, 1, 0, 0),  # Shortsword
    201000: WeaponFacts(23, 0, 2300, 201, 10, 10, 0, 0, 80, 0, 0, 0, 51, 51, 0, 1, 0, 1, 1, 0, 0),  # Longsword
    202000: WeaponFacts(23, 53, 2301, 204, 10, 10, 0, 0, 82, 0, 0, 0, 51, 51, 0, 1, 0, 1, 1, 0, 0),  # Broadsword
    203000: WeaponFacts(23, 0, 2300, 200, 8, 8, 0, 0, 40, 0, 0, 0, 38, 50, 0, 1, 0, 1, 1, 0, 0),  # Broken Straight Sword
    206000: WeaponFacts(23, 0, 2300, 231, 12, 12, 0, 0, 82, 0, 0, 0, 51, 51, 0, 1, 0, 1, 1, 0, 0),  # Sunlight Straight Sword
    211000: WeaponFacts(23, 58, 2305, 291, 16, 10, 0, 0, 200, 0, 0, 0, 0, 0, 0, 1, 0, 1, 1, 0, 0),  # Drake Sword
    310000: WeaponFacts(25, 80, 2501, 259, 20, 18, 0, 0, 220, 0, 0, 0, 58, 7, 0, 1, 0, 1, 1, 2, 0),  # Black Knight Sword
    350000: WeaponFacts(26, 0, 2600, 208, 24, 10, 0, 0, 130, 0, 0, 0, 60, 26, 0, 1, 0, 1, 1, 2, 0),  # Zweihander
    355000: WeaponFacts(26, 128, 2604, 221, 32, 18, 0, 0, 220, 0, 0, 0, 90, 5, 0, 1, 0, 1, 1, 2, 0),  # Black Knight Greatsword
    400000: WeaponFacts(28, 0, 2800, 400, 7, 13, 0, 0, 80, 0, 0, 0, 13, 85, 0, 0, 1, 1, 1, 0, 0),  # Scimitar
    601000: WeaponFacts(27, 0, 2700, 300, 7, 12, 0, 0, 73, 0, 0, 0, 22, 70, 0, 0, 1, 1, 1, 0, 10),  # Rapier
    700000: WeaponFacts(30, 102, 3001, 502, 8, 8, 0, 0, 80, 0, 0, 0, 60, 30, 0, 1, 0, 1, 1, 0, 0),  # Hand Axe
    701000: WeaponFacts(30, 0, 3000, 505, 12, 8, 0, 0, 95, 0, 0, 0, 60, 30, 0, 1, 0, 1, 1, 0, 0),  # Battle Axe
    705000: WeaponFacts(30, 125, 3004, 509, 14, 14, 0, 0, 93, 0, 0, 0, 22, 70, 0, 1, 0, 1, 1, 0, 0),  # Gargoyle Tail Axe
    751000: WeaponFacts(32, 105, 3202, 651, 46, 0, 0, 0, 114, 0, 0, 0, 125, 0, 0, 1, 0, 1, 1, 2, 0),  # Demon's Greataxe
    800000: WeaponFacts(33, 0, 3302, 600, 10, 0, 0, 0, 87, 0, 0, 0, 110, 0, 0, 1, 0, 1, 1, 0, 0),  # Club
    801000: WeaponFacts(33, 59, 3300, 606, 12, 0, 0, 0, 91, 0, 0, 0, 88, 0, 0, 1, 0, 1, 1, 0, 0),  # Mace
    802000: WeaponFacts(33, 59, 3300, 603, 11, 0, 0, 0, 83, 0, 0, 0, 75, 0, 0, 1, 0, 1, 1, 0, 0),  # Morning Star
    809000: WeaponFacts(33, 0, 3302, 602, 12, 0, 0, 0, 97, 0, 0, 0, 75, 0, 0, 1, 0, 1, 1, 0, 0),  # Reinforced Club
    852000: WeaponFacts(35, 0, 3500, 654, 46, 0, 0, 0, 138, 0, 0, 0, 81, 0, 0, 1, 0, 1, 1, 2, 0),  # Demon's Great Hammer
    1000000: WeaponFacts(36, 0, 3600, 700, 11, 10, 0, 0, 80, 0, 0, 0, 22, 70, 0, 1, 0, 1, 1, 3, 0),  # Spear
    1001000: WeaponFacts(36, 0, 3600, 702, 13, 15, 0, 0, 86, 0, 0, 0, 15, 72, 0, 1, 0, 1, 1, 3, 0),  # Winged Spear
    1100000: WeaponFacts(38, 108, 3800, 804, 16, 12, 0, 0, 110, 0, 0, 0, 38, 50, 0, 1, 0, 1, 1, 3, 0),  # Halberd
    1103000: WeaponFacts(38, 0, 3800, 811, 16, 12, 0, 0, 115, 0, 0, 0, 39, 40, 0, 1, 0, 1, 1, 3, 0),  # Gargoyle's Halberd
    1400000: WeaponFacts(48, 0, 4800, 1521, 6, 0, 0, 0, 52, 0, 0, 0, 31, 0, 0, 1, 1, 1, 1, 0, 0),  # East-West Shield
    1401000: WeaponFacts(48, 0, 4800, 1522, 7, 0, 0, 0, 54, 0, 0, 0, 31, 0, 0, 1, 1, 1, 1, 0, 0),  # Wooden Shield
    1402000: WeaponFacts(48, 0, 4800, 1524, 7, 0, 0, 0, 46, 0, 0, 0, 31, 0, 0, 1, 1, 1, 1, 0, 0),  # Large Leather Shield
    1403000: WeaponFacts(48, 0, 4801, 1525, 5, 0, 0, 0, 40, 0, 0, 0, 31, 0, 0, 1, 1, 1, 1, 0, 0),  # Small Leather Shield
    1404000: WeaponFacts(48, 91, 4801, 1501, 8, 11, 0, 0, 56, 0, 0, 0, 31, 0, 0, 1, 1, 1, 1, 0, 0),  # Target Shield
    1405000: WeaponFacts(48, 91, 4801, 1528, 7, 13, 0, 0, 55, 0, 0, 0, 31, 0, 0, 1, 1, 1, 1, 0, 0),  # Buckler
    1406000: WeaponFacts(48, 0, 4801, 1503, 6, 0, 0, 0, 46, 0, 0, 0, 31, 0, 0, 1, 1, 1, 1, 0, 0),  # Cracked Round Shield
    1408000: WeaponFacts(48, 0, 4801, 1526, 6, 0, 0, 0, 42, 0, 0, 0, 31, 0, 0, 1, 1, 1, 1, 0, 0),  # Leather Shield
    1409000: WeaponFacts(48, 0, 4801, 1523, 7, 0, 0, 0, 52, 0, 0, 0, 31, 0, 0, 1, 1, 1, 1, 0, 0),  # Plank Shield
    1410000: WeaponFacts(48, 0, 4801, 1538, 6, 0, 0, 0, 50, 0, 0, 0, 31, 0, 0, 1, 1, 1, 1, 0, 0),  # Caduceus Round Shield
    1450000: WeaponFacts(48, 0, 4800, 1515, 8, 0, 0, 0, 60, 0, 0, 0, 31, 0, 0, 1, 1, 1, 1, 0, 0),  # Heater Shield
    1451000: WeaponFacts(48, 0, 4800, 1516, 10, 0, 0, 0, 68, 0, 0, 0, 31, 0, 0, 1, 1, 1, 1, 0, 0),  # Knight Shield
    1452000: WeaponFacts(48, 0, 4800, 1513, 10, 0, 0, 0, 64, 0, 0, 0, 31, 0, 0, 1, 1, 1, 1, 0, 0),  # Tower Kite Shield
    1454000: WeaponFacts(48, 0, 4800, 1502, 11, 0, 0, 0, 66, 0, 0, 0, 31, 0, 0, 1, 1, 1, 1, 0, 0),  # Hollow Soldier Shield
    1456000: WeaponFacts(48, 0, 4800, 1535, 10, 0, 0, 0, 62, 0, 0, 0, 34, 0, 0, 1, 1, 1, 1, 0, 0),  # Crest Shield
    1460000: WeaponFacts(48, 0, 4801, 1536, 6, 0, 0, 0, 50, 0, 0, 0, 31, 0, 0, 1, 1, 1, 1, 0, 0),  # Warrior's Round Shield
    1462000: WeaponFacts(48, 0, 4800, 1520, 10, 0, 0, 0, 62, 0, 0, 0, 31, 0, 0, 1, 1, 1, 1, 0, 0),  # Spider Shield
    1472000: WeaponFacts(48, 0, 4800, 1511, 12, 0, 0, 0, 64, 0, 0, 0, 31, 0, 0, 1, 1, 1, 1, 0, 0),  # Sunlight Shield
    1474000: WeaponFacts(48, 0, 4800, 1514, 16, 0, 0, 0, 68, 0, 0, 0, 34, 0, 0, 1, 1, 1, 1, 0, 0),  # Black Knight Shield
    1478000: WeaponFacts(48, 0, 4800, 1539, 12, 0, 0, 0, 62, 0, 0, 0, 31, 0, 0, 1, 1, 1, 1, 0, 0),  # Gargoyle's Shield
}
CRITICALS: dict[int, tuple[Critical, ...]] = {
    100000: (Critical(3400, 203400, (500,), (102000500,), (2000500,)),
             Critical(3201, 203201, (510,), (102000510,), (2000510,))),
    103000: (Critical(3400, 203400, (500,), (102001500,), (2000500,)),
             Critical(3201, 203201, (510,), (102001510,), (2000510,))),
    200000: (Critical(3400, 233400, (500,), (102300500,), (2300500,)),
             Critical(3201, 233201, (510,), (102300510,), (2300510,))),
    201000: (Critical(3400, 233400, (500,), (102300500,), (2300500,)),
             Critical(3201, 233201, (510,), (102300510,), (2300510,))),
    202000: (Critical(3400, 233400, (500,), (102301500,), (2301500,)),
             Critical(3201, 233201, (510,), (102301510,), (2301510,))),
    203000: (Critical(3400, 233400, (500,), (102300500,), (2300500,)),
             Critical(3201, 233201, (510,), (102300510,), (2300510,))),
    206000: (Critical(3400, 233400, (500,), (102300500,), (2300500,)),
             Critical(3201, 233201, (510,), (102300510,), (2300510,))),
    211000: (Critical(3400, 233400, (500,), (102305500,), (2301500,)),
             Critical(3201, 233201, (510,), (102305510,), (2301510,))),
    310000: (Critical(3400, 253400, (500,), (102501500,), (2500500,)),
             Critical(3201, 253201, (510,), (102501510,), (2500510,))),
    350000: (Critical(3400, 263400, (500, 501), (102600500, 102600501), (2600500, 2600501)),
             Critical(3201, 263201, (510, 511), (102600510, 102600511), (2600510, 2600511))),
    355000: (Critical(3400, 263400, (500, 501), (102604500, 102604501), (2600500, 2600501)),
             Critical(3201, 263201, (510, 511), (102604510, 102604511), (2600510, 2600511))),
    400000: (Critical(3400, 233400, (500,), (102800500,), (2800500,)),
             Critical(3201, 233201, (510,), (102800510,), (2800510,))),
    601000: (Critical(3400, 233400, (500,), (102700500,), (2700500,)),
             Critical(3201, 233201, (510,), (102700510,), (2700510,))),
    700000: (Critical(3400, 333400, (500, 501), (103001500, 103001501), (3000500, 3000501)),
             Critical(3201, 333201, (510, 511), (103001510, 103001511), (3000510, 3000511))),
    701000: (Critical(3400, 333400, (500, 501), (103000500, 103000501), (3000500, 3000501)),
             Critical(3201, 333201, (510, 511), (103000510, 103000511), (3000510, 3000511))),
    705000: (Critical(3400, 333400, (500, 501), (103004500, 103004501), (3000500, 3000501)),
             Critical(3201, 333201, (510, 511), (103004510, 103004511), (3000510, 3000511))),
    751000: (Critical(3400, 263400, (500, 501), (103202500, 103202501), (3200500, 3200501)),
             Critical(3201, 263201, (510, 511), (103202510, 103202511), (3200510, 3200511))),
    800000: (Critical(3400, 333400, (500, 501), (103302500, 103302501), (3302500, 3302501)),
             Critical(3201, 333201, (510, 511), (103302510, 103302511), (3302510, 3302511))),
    801000: (Critical(3400, 333400, (500, 501), (103300500, 103300501), (3300500, 3300501)),
             Critical(3201, 333201, (510, 511), (103300510, 103300511), (3300510, 3300511))),
    802000: (Critical(3400, 333400, (500, 501), (103300500, 103300501), (3300500, 3300501)),
             Critical(3201, 333201, (510, 511), (103300510, 103300511), (3300510, 3300511))),
    809000: (Critical(3400, 333400, (500, 501), (103302500, 103302501), (3302500, 3302501)),
             Critical(3201, 333201, (510, 511), (103302510, 103302511), (3302510, 3302511))),
    852000: (Critical(3400, 263400, (500, 501), (103500500, 103500501), (3500500, 3500501)),
             Critical(3201, 263201, (510, 511), (103500510, 103500511), (3500510, 3500511))),
    1000000: (Critical(3400, 363400, (500,), (103600500,), (3600500,)),
              Critical(3201, 363201, (510,), (103600510,), (3600510,))),
    1001000: (Critical(3400, 363400, (500,), (103600500,), (3600500,)),
              Critical(3201, 363201, (510,), (103600510,), (3600510,))),
    1100000: (Critical(3400, 363400, (500,), (103800500,), (3800500,)),
              Critical(3201, 363201, (510,), (103800510,), (3800510,))),
    1103000: (Critical(3400, 363400, (500,), (103800500,), (3800500,)),
              Critical(3201, 363201, (510,), (103800510,), (3800510,))),
}

PARRY_WEAPONS: frozenset[int] = frozenset(w for w, facts in WEAPONS.items() if facts.parry)

_GROUP_SETS = {group: frozenset(clips) for group, clips in GROUP_CLIPS.items()}


def source_clip(weapon_id: int, logical: int) -> int | None:
    """Requested clip `group*10000+logical`: the special group if it has the id, else the
    motion group; None when neither has it."""
    facts = WEAPONS[weapon_id]
    for group in ((facts.special,) if facts.special else ()) + (facts.motion,):
        if logical in _GROUP_SETS[group]:
            return group * 10000 + logical
    return None


def resolve_import(clip: int) -> int:
    """Follow type-1 (whole TAE + HKX) imports to the clip whose events and motion play."""
    seen = set()
    while clip in FULL_IMPORTS:
        if clip in seen:
            raise ValueError(f'cyclic TAE import at {clip}')
        seen.add(clip)
        clip = FULL_IMPORTS[clip]
    return clip


def resolved_clip(weapon_id: int, logical: int) -> int | None:
    clip = source_clip(weapon_id, logical)
    return None if clip is None else resolve_import(clip)


def class_weapons(group: int) -> tuple[int, ...]:
    """CLASS_GROUPS[group] without DEFERRED_WEAPONS: the weapons a class ships with."""
    return tuple(w for w in CLASS_GROUPS[group] if w not in DEFERRED_WEAPONS)


def pack_groups(group: int) -> tuple[int, ...]:
    """The motion group, then the special groups of its shipped stage-1 weapons (ascending)."""
    specials = {WEAPONS[w].special for w in class_weapons(group) if WEAPONS[w].special}
    return (group,) + tuple(sorted(specials))

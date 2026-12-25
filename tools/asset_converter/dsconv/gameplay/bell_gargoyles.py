"""Bell Gargoyles (m10_01 Undead Parish roof): source facts, generated header and the c5350 model.

Every binding is read from the local MSB, EMEVD and GameParam and checked against the reviewed source
chain (KB gameplay semantics 23): 11010000 statue swap, 11015390 boss fog walk, 11015392 AI and bar,
11015393 battle start, 11015396 second gargoyle at HealthRatio(1010800) <= 0.6, 11010001 victory
(flag 3, KillBoss GameAreaParam 1010800, both fog walls removed). Original motion and AI stay original:
the Lua battle goal 535000 runs from ai/original.dai; this module only exports numbers.
"""
import argparse
import json
import math
from pathlib import Path

from .. import ambience, coords
from ..gameparam import scan_gameparam, npc_display_mask
from . import event_data as E, item_data as I, npc_data as N
from .leveling import f32
from .map_encounters import standing_rates
from .melee_equipment import defense
from .sources import Sources, binder_entry_name

MAP = 'm10_01_00_00'
FIRST, SECOND, STATUE = 1010800, 1010801, 1010802
PARTS = {FIRST: ('c5350_0000', 535000), SECOND: ('c5350_0001', 535001), STATUE: ('c5350_0002', 535000)}
GOAL = 535000
GAME_AREA = 1010800
ENTRY_FOG, EXIT_FOG = (1011990, 'o1403', 1011991, 81003), (1011992, 'o1404', 1011993, 81004)
REGIONS = (1012999, 1012990, 1012996, 1012998, 1012997, 1012650, 1012790, 1012791, 1012792, 1012793)
# Source clips kept for the fight: locomotion, steps and jump-steps, falls, damage, deaths, every
# TAE-reviewed 30xx attack, the statue standby 7000, the second gargoyle's join 7001 and the tail-cut
# reaction 8000 (EMEVD 11015397 ForceAnimation on 1010800). The 4000/4100 families and
# 2430-2433/3500/3501 (role unknown) are not exported.
CLIPS = (0, 200, 201, 202, 203, 500, 602, 603, 604, 605, 700, 701, 702, 703, 711, 712, 713, 1500, 1750,
         2004, 2005, 2006, 2007, 2200, 2202, 2207, 2209, 2250,
         3000, 3001, 3003, 3004, 3005, 3006, 3008, 3009, 3010, 3011, 3012, 3014, 3015, 3016, 3017, 3018,
         3020, 3022, 3026, 3027, 3029, 7000, 7001, 8000)
# Tail cut (EMEVD 11015397 slot 0: character 1010800, NPC part 5350, tail chr 1010810): CreateNPCPart, then on
# part HP <= 0 (gargoyle alive) Move c5352 to the dummy of 1010800, ForceAnimation 8000 / 8100,
# SetCollisionMask(bit 1, Off), AwardItemLot 53520000. EMEVD 11015398 (1010801) turns its bits 1 and 2 off on
# backread and keeps its tail 1010811 disabled. Bits index the RagdollParam partsHitMaskNo of the HKXPWV bodies.
TAIL_EVENT, SECOND_TAIL_EVENT, TAIL_MODEL, TAIL_NPC = 11015397, 11015398, 'c5352', 535200
# TAE type 193 (SetOpacityKeyframe: opacity at start, at end) of c5352 clip 8100.
OPACITY_EVENT = 193
# Fire breath (TAE type 2 on dummy 20 -> BehaviorParam variation 53500 -> Bullet; research 2026-12-11 s1).
BREATH_CLIPS, BREATH_DUMMY = (3011, 3026), 20
# Item lots: EMEVD 11010750 (m10_01, per gargoyle death) rolls 53500000 / 53500100 and their consecutive rows
# (INFERRED chain rule, item_data.lot_chain); common event 970 slot 3 awards 9020 five seconds after flag 3;
# EMEVD 11015397 awards 53520000 on the tail cut. Roll flags are the slot flags of 11010750 (DERIVED rule).
DEATH_LOTS, VICTORY_LOT, VICTORY_LOT_DELAY, TAIL_LOT = (53500000, 53500100), 9020, 5.0, 53520000
LOT_CHAINS = ((53500000, 53500001, 53500002), (53500100, 53500101), (VICTORY_LOT,), (TAIL_LOT,))
DEATH_EVENT = 11010750
SOUND_REGION, SOUND_WAKE, SOUND_SLEEP = 1012990, 55.0, 70.0
ROOF_WIND_ENTITY = 1013801
# ItemCategory of asylum_source_tables.h (Weapon, Protector, Accessory, Goods) as uint8_t.
LOT_CATEGORY_CODE = {'weapon': 0, 'protector': 1, 'accessory': 2, 'goods': 3}
# SpEffect 5490 on NpcParam 535001 only: one-shot changeHpRate 52 (removes 52 % of max HP at spawn).
SECOND_HP_EFFECT = 5490
# First Bell of Awakening (KB gameplay semantics 24): lever o1202 1011110 (ObjAct 11010700, ObjActParam
# 1202 by model) at the tower top; EMEVD 11010700 rings it, 11015170 plays the bell o1303 1011111.
BELL_LEVER, BELL_OBJECT, BELL_OBJACT, BELL_PARAM, BELL_DUMMY = 1011110, 1011111, 11010700, 1202, 191
BELL_MULTIPLAYER_EVENT, BELL_SOUND_EVENT = 10010, 11015170
BELL_CUTSCENE, BELL_CUTSCENE_BOTH, SECOND_BELL, BOTH_BELLS = 100100, 100105, 11400200, 11500200
# EMEVD sounds the runtime plays from this map's sound bank (type 3 = 'o' object events).
SOUNDS = frozenset({(3, 130300002)})
# Cutscene 100100 (EMEVD 11010700 PlayCutscene), REMO scn100100: cuts 20/30/35 animate the player
# c0000_0000 (cuts 20, 30) and the bell o1303 (all three: bones kane and Line swing). The lever o1202
# is a cut-20 root too, but holds one pose (identity bone, fixed root): its static part stays drawn.
# The TAE has no PlaySound event and frpg_p100100 holds only the 'blank' event p100100999: what is
# heard is EMEVD 11015170 (SOUNDS above), started by multiplayer event 10010 just before PlayCutscene.
# The roots are CrowTransfer pose slots 0..1; REMO coordinates equal runtime ones on m10 (no Y origin).
CUTSCENE_CUTS = (20, 30, 35)
CUTSCENE_ROOTS = ('c0000_0000', 'o1303')
CUTSCENE_ENTITIES = (0, BELL_OBJECT)
CUTSCENE_POSES = {20: 0b11, 30: 0b11, 35: 0b10}
CUTSCENE_STILL = ('o1202', BELL_LEVER, 20)


def _require(script, event, call_name, **args):
    for call in script.event(event).calls:
        if call.name == call_name and all(call.args.get(k) == v for k, v in args.items()):
            return call
    raise ValueError(f'Bell Gargoyle source binding changed: event {event} has no {call_name} {args}')


def _groups(part):
    bits = part.draw_groups.enabled_bits
    if not bits and part.draw_parent is not None:
        bits = part.draw_parent.draw_groups.enabled_bits
    return [sum(1 << (b % 32) for b in bits if b // 32 == i) for i in range(4)]


def _breath(src, tables, variation) -> list[dict]:
    """The two breath windows: TAE type 2 (dummy 20) of clips 3011/3026 joined to Bullet and AtkParam_Npc."""
    found = N.tae_bullet_windows(src, 'c5350', tables, variation)
    out = []
    for clip in BREATH_CLIPS:
        events = [e for e in found.get(clip, ()) if e['dummy'] == BREATH_DUMMY]
        if len(events) != 1 or events[0]['ref_type'] != 1:
            raise ValueError(f'Bell Gargoyle breath binding changed: clip {clip}')
        e = events[0]
        b = tables['Bullet'].rows[e['ref_id']]
        atk = tables['AtkParam_Npc'].rows[int(b['atkId_Bullet'])]
        if int(b['numShoot']) != 1:
            raise ValueError(f'Bullet {e["ref_id"]} numShoot changed')
        out.append(dict(clip=clip, bullet=e['ref_id'], judge=e['behavior_judge'], behavior_param=e['behavior_param'],
                        start=e['start_s'], end=e['end_s'], dummy=e['dummy'], interval=float(b['shootInterval']),
                        life=float(b['life']), speed=float(b['initVellocity']), radius0=float(b['hitRadius']),
                        radius1=float(b['hitRadiusMax']), spread=float(b['spreadTime']),
                        angle_deg=float(b['shootAngleXZ']), hit_record=float(b['dmgHitRecordLifeTime']),
                        attack_id=int(b['atkId_Bullet']),
                        attack={f: v for f, v in atk.items() if not isinstance(v, bytes)}))
    return out


def _lots(tables) -> dict:
    """ItemLotParam rows of the fight: weights of the nothing and item shares (lotItemBasePoint), the single
    item, the receipt flag (getItemFlagId, 0 none) and the next row of the (INFERRED) chain. The cumulate
    fields are data only: their native semantics are unknown."""
    out = {}
    for chain in LOT_CHAINS:
        for i, lot_id in enumerate(chain):
            lot = I.read_lot(tables, lot_id)
            if lot is None:
                raise ValueError(f'ItemLotParam {lot_id} missing')
            items = lot.items()
            if len(items) != 1:
                raise ValueError(f'ItemLotParam {lot_id}: expected one item slot')
            slot = items[0]
            row = tables['ItemLotParam'].rows[lot_id]
            none = sum(s.base_point for s in lot.slots if s.item_id == 0)
            out[lot_id] = dict(weights=[none, slot.base_point], category=slot.category, item=slot.item_id,
                               count=slot.count, flag=lot.flag if lot.flag > 0 else 0, get_item_flag=lot.flag,
                               next=chain[i + 1] if i + 1 < len(chain) else 0,
                               cumulate=dict(point=int(row[f'cumulateLotPoint0{slot.slot}']),
                                             flag=int(row['cumulateNumFlagId']), maximum=int(row['cumulateNumMax']),
                                             reset=int(row[f'cumulateReset0{slot.slot}'])))
    return out


def _mask_bits(calls, character) -> list[int]:
    """SetCollisionMask(bit, Off) bits of one character, in source order."""
    return [int(c.args['bit_index']) for c in calls if c.name == 'SetCollisionMask' and
            c.args.get('character') == character and str(c.args.get('switch_type')).endswith('Off')]


def _tail(src, script, msb, tables) -> dict:
    """Tail-cut binding: EMEVD 11015397/11015398, the c5350 part volumes and the c5352 clip 8100 hide time."""
    import struct
    from soulstruct.containers import Binder
    from ..character import parse_tae_ds1
    from .part_volumes import part_volumes, volume_bits
    instances = script.instances_of(TAIL_EVENT)
    if len(instances) != 1 or instances[0].args.get('character') != FIRST:
        raise ValueError('tail event 11015397 instance changed')
    calls = script.resolved(instances[0])
    parts = [c for c in calls if c.name == 'CreateNPCPart' and c.args.get('character') == FIRST]
    moves = [c for c in calls if c.name == 'Move' and c.args.get('destination') == FIRST]
    lots = [int(c.args['item_lot']) for c in calls if c.name == 'AwardItemLot']
    if len(parts) != 1 or len(moves) != 1 or lots != [TAIL_LOT]:
        raise ValueError('tail event 11015397 binding changed')
    chr_id, dummy = int(moves[0].args['character']), int(moves[0].args['dummy_id'])
    anims = {c.args['entity']: int(c.args['animation_id']) for c in calls if c.name == 'ForceAnimation'}
    if set(anims) != {FIRST, chr_id}:
        raise ValueError('tail event 11015397 animations changed')
    cut_bits = _mask_bits(calls, FIRST)
    second_calls = script.resolved(script.instance(SECOND_TAIL_EVENT, 0))
    second_bits = _mask_bits(second_calls, SECOND)
    if cut_bits != [1, 1] or sorted(second_bits) != [1, 2]:   # 11015397: re-apply branch + cut branch
        raise ValueError('tail collision masks changed')
    tail_part = next(p for p in msb.characters if p.entity_id == chr_id)
    if (tail_part.model.name, tail_part.character_id) != (TAIL_MODEL, TAIL_NPC):
        raise ValueError(f'tail character {chr_id} changed')
    # soulstruct omits CreateNPCPart arguments left at their default (1.0); the raw EMEVD row shows them.
    part = {k: parts[0].args.get(k, 1.0) for k in ('part_health', 'damage_correction', 'body_damage_correction')}
    chrbnd = Binder.from_path(src.path('chr/c5350.chrbnd.dcx'))
    volumes = part_volumes(chrbnd, 'c5350.hkx', tables['RagdollParam'])
    masks = {v['index']: v['collision_mask'] for v in volumes}
    binder = Binder.from_path(src.path(f'chr/{TAIL_MODEL}.anibnd.dcx'))
    tae = parse_tae_ds1(next(e.data for e in binder.entries if binder_entry_name(e).endswith('.tae')))
    fades = sorted((e.start, e.end, struct.unpack_from('<2f', e.params)) for e in tae[anims[chr_id]]
                   if e.type == OPACITY_EVENT)
    hidden = [end for _start, end, (_a, b) in fades if b == 0.0]
    if not hidden:
        raise ValueError(f'{TAIL_MODEL} clip {anims[chr_id]} no longer fades out')
    return dict(event=TAIL_EVENT, chr=chr_id, npc=TAIL_NPC, dummy=dummy, cut_clip=anims[FIRST],
                tail_clip=anims[chr_id], lot=TAIL_LOT, part=part, hide=float(hidden[0]),
                fades=[dict(start=a, end=b, opacity=list(o)) for a, b, o in fades],
                cut_bits=sorted(set(cut_bits)), second_bits=sorted(second_bits),
                volumes=[v for v in volumes if v['collision_mask']],
                tail_volumes=volume_bits(masks, *set(cut_bits)), second_masked=volume_bits(masks, *second_bits))


def extract(game: Path) -> dict:
    from soulstruct.containers import Binder
    from soulstruct.darksouls1r.maps import MSB
    import soulstruct.havok  # noqa: F401
    from soulstruct.havok.fromsoft.darksouls1r import AnimationHKX
    from ..character import _root_motion

    src = Sources.open(game)
    tables, _ = scan_gameparam(game)
    for f in ('param/GameParam/GameParam.parambnd.dcx', 'paramdef/paramdef.paramdefbnd.dcx',
              'chr/c5350.chrbnd.dcx', 'chr/c5350.chrtpfbdt'):
        src.path(f)
    msb = MSB.from_path(src.path(f'map/MapStudio/{MAP}.msb'))
    script = E.load_script(src, f'event/{MAP}.emevd.dcx', MAP)
    # MSB sound 1013801, type 0: the roof wind (sound 100100001); EMEVD 11015395 enables it at flag 3.
    wind = next(e for e in msb.sounds if int(e.entity_id) == ROOF_WIND_ENTITY)
    if int(wind.sound_type) != 0 or int(wind.sound_id) != 100100001:
        raise ValueError('roof wind sound event changed')
    roof_wind = dict(sound=int(wind.sound_id), name=ambience.stored_name(wind.name))

    parts = {}
    for entity, (name, npc_id) in PARTS.items():
        part = next(p for p in msb.characters if p.entity_id == entity)
        think = tables['NpcThinkParam'].rows[part.ai_id]
        if (part.name, part.model.name, part.character_id, think['battleGoalID']) != (name, 'c5350', npc_id, GOAL):
            raise ValueError(f'Bell Gargoyle identity changed: {entity}')
        if part.ai_id not in (535000, 535001):
            raise ValueError(f'Bell Gargoyle think changed: {entity}')
        npc = tables['NpcParam'].rows[npc_id]
        parts[entity] = dict(entity=entity, part=part.name, npc=npc_id, think=part.ai_id,
                             position=[float(x) for x in coords.game_point_to_runtime(part.translate)],
                             yaw=float(coords.game_yaw_to_runtime(part.rotate.y)), draw_groups=_groups(part),
                             mask=npc_display_mask(npc))
    npcs = {i: dict(tables['NpcParam'].rows[i]) for i in (535000, 535001)}
    for key in ('hp', 'hitRadius', 'hitHeight', 'turnVellocity', 'behaviorVariationId'):
        if npcs[535000][key] != npcs[535001][key]:
            raise ValueError(f'Bell Gargoyle NpcParam {key} differs between the pair')
    effects = [npcs[535001][f'spEffectID{i}'] for i in range(8)]
    if SECOND_HP_EFFECT not in effects or SECOND_HP_EFFECT in [npcs[535000][f'spEffectID{i}'] for i in range(8)]:
        raise ValueError('second gargoyle HP effect binding changed')
    effect = tables['SpEffectParam'].rows[SECOND_HP_EFFECT]
    if (effect['effectEndurance'], effect['changeHpRate']) != (0, 52):
        raise ValueError('second gargoyle HP effect changed')
    thinks = {i: dict(tables['NpcThinkParam'].rows[i]) for i in (535000, 535001)}
    area = tables['GameAreaParam'].rows[GAME_AREA]

    # EMEVD chain (KB 23). Values the runtime relies on are asserted, not inferred.
    join = _require(script, 11015396, 'HealthRatio', character=FIRST, compare='<=')
    _require(script, 11015396, 'Move', character=SECOND, destination=1012650, short_move=True)
    _require(script, 11015396, 'ForceAnimation', entity=SECOND, animation_id=7001, wait_for_completion=True)
    _require(script, 11015396, 'SetStandbyAnimationSettings', character=SECOND, standby_animation=7000)
    _require(script, 11015396, 'EnableBossHealthBar', character=SECOND, name=5350, bar_slot=1)
    _require(script, 11015392, 'EnableBossHealthBar', character=FIRST, name=5350)
    _require(script, 11015392, 'CharacterInsideRegion', character='PLAYER', region=1012990)
    _require(script, 11015392, 'FlagEnabled', flag=11015393)
    _require(script, 11015393, 'CharacterInsideRegion', character='PLAYER', region=1012996)
    _require(script, 11010000, 'FlagEnabled', flag=11015390)
    _require(script, 11010000, 'CharacterInsideRegion', character='PLAYER', region=1012999)
    _require(script, 11010000, 'SetStandbyAnimationSettings', character=STATUE, standby_animation=7000)
    _require(script, 11010000, 'DisableCharacter', character=STATUE)
    _require(script, 11010000, 'EnableCharacter', character=FIRST)
    _require(script, 11010001, 'EnableFlag', flag=3)
    _require(script, 11010001, 'KillBoss', game_area_param_id=GAME_AREA)
    for obj, _, vfx, _ in (ENTRY_FOG, EXIT_FOG):
        _require(script, 11010001, 'DisableObject', obj=obj)
        _require(script, 11010001, 'DeleteVFX', vfx_id=vfx)
    fog = _require(script, 11015390, 'ActionButton', prompt_text=10010403, anchor_entity=1012998)
    _require(script, 11015390, 'FaceEntity', character='PLAYER', target_entity=1012997)
    _require(script, 11015390, 'ForceAnimation', entity='PLAYER', animation_id=7410)
    ratio = float(join.args['value'])
    if abs(ratio - 0.6) > 1e-6:
        raise ValueError('second gargoyle threshold changed')

    fogs = []
    for obj, model, vfx_entity, vfx_id in (ENTRY_FOG, EXIT_FOG):
        part = next(p for p in msb.objects if p.entity_id == obj)
        vfx = next(v for v in msb.vfx if v.entity_id == vfx_entity)
        if part.model.name != model or vfx.vfx_id != vfx_id:
            raise ValueError(f'Bell Gargoyle fog binding changed: {obj}')
        fogs.append(dict(entity=obj, part=part.name, model=model, vfx_entity=vfx_entity, vfx=vfx_id,
                         position=[float(x) for x in coords.game_point_to_runtime(part.translate)]))
    regions = []
    for r in msb.regions:
        if r.entity_id in REGIONS:
            shape = r.shape
            regions.append(dict(entity=r.entity_id, name=r.name, shape=type(shape).__name__,
                                position=[float(x) for x in coords.game_point_to_runtime(r.translate)],
                                rotation=[float(x) for x in r.rotate],
                                dimensions={k: float(getattr(shape, k)) for k in ('width', 'depth', 'height', 'radius')
                                            if hasattr(shape, k)}))
    if sorted(r['entity'] for r in regions) != sorted(REGIONS):
        raise ValueError('Bell Gargoyle regions changed')

    windows = N.tae_attack_windows(src, 'c5350', tables, npcs[535000]['behaviorVariationId'])
    if not set(CLIPS) <= set(windows['clips']):
        raise ValueError(f'missing source clips {set(CLIPS) - set(windows["clips"])}')
    attacks, bullets = {}, {}
    for anim, events in windows['attack_windows'].items():
        if anim not in CLIPS:
            continue
        for e in events:
            if e['ref_type'] == 0:
                attacks[e['ref_id']] = dict(tables['AtkParam_Npc'].rows[e['ref_id']])
            elif e['ref_type'] == 1:
                bullets.setdefault(e['ref_id'], set()).add(anim)

    breath = _breath(src, tables, npcs[535000]['behaviorVariationId'])
    lots = _lots(tables)
    tail = _tail(src, script, msb, tables)
    if tail['cut_clip'] not in CLIPS:
        raise ValueError('tail-cut clip not exported')
    _require(script, DEATH_EVENT, 'AwardItemLot', host_only=True)

    # The join landing: ShortMove to 1012650 (its own MSB placement), then 7001's root track.
    binder = Binder.from_path(src.path('chr/c5350.anibnd.dcx'))
    hkx = next(e for e in binder.entries if binder_entry_name(e) == 'a00_7001.hkx').to_binary_file(AnimationHKX)
    root = _root_motion(hkx.animation_container)
    if root is None:
        raise ValueError('7001 root motion missing')
    x, y, z, _ = root[-1]
    home, yaw = parts[SECOND]['position'], parts[SECOND]['yaw']
    landing = [home[0] + math.cos(yaw) * x + math.sin(yaw) * z, home[1] + y,
               home[2] - math.sin(yaw) * x + math.cos(yaw) * z]
    # The effect takes its share of the maximum, which the area's strength has raised (gameplay/combat/area_strength.h).
    whole = int(f32(npcs[535001]['hp'] * standing_rates(npcs[535001], tables['SpEffectParam'].rows)['health'][0]))
    return dict(map=MAP, goal=GOAL, parts=parts, npcs={k: {f: v for f, v in r.items() if not isinstance(v, bytes)}
                                                       for k, r in npcs.items()},
                thinks={k: {f: v for f, v in r.items() if not isinstance(v, bytes)} for k, r in thinks.items()},
                defense={k: defense(r, True) for k, r in npcs.items()}, souls=int(area['bonusSoul_single']),
                join_ratio=ratio, second_start_hp=whole - int(whole * effect['changeHpRate'] // 100),
                fog_prompt=fog.args['prompt_text'], fogs=fogs, regions=regions, landing=landing,
                attacks={k: {f: v for f, v in r.items() if not isinstance(v, bytes)} for k, r in attacks.items()},
                bullets={k: sorted(v) for k, v in bullets.items()}, breath=breath, lots=lots,
                death_lots=list(DEATH_LOTS), death_rolled=[E.slot_flag(DEATH_EVENT, i) for i in range(2)],
                victory_lot=VICTORY_LOT, victory_lot_delay=VICTORY_LOT_DELAY,
                roof_wind=roof_wind,
                sound=dict(centre=next(r['position'] for r in regions if r['entity'] == SOUND_REGION),
                           wake=SOUND_WAKE, sleep=SOUND_SLEEP),
                tail=tail, clips=list(CLIPS), sources=src.manifest())


def attack_row(aid, r) -> str:
    f = lambda x: f'{float(x):.9f}f'
    return '{%d,%s,%s,%s,%s,%s,%s,%d,%s,%d}' % (aid, f(r['atkPhys']), f(r['atkStam']), str(bool(r['disableGuard'])).lower(),
                                               f(r['atkMag']), f(r['atkFire']), f(r['atkThun']), r['atkAttribute'],
                                               f(r['atkSuperArmor']), r['dmgLevel'])


def header(d: dict) -> str:
    f = lambda x: f'{float(x):.9f}f'
    a, b = d['parts'][FIRST], d['parts'][SECOND]
    n, cut = d['npcs'][535000], d['tail']
    ls = ['// Generated from local DSR MSB, EMEVD and GameParam by dsconv.gameplay.bell_gargoyles.',
          '#pragma once', '#include "gameplay/combat/equipment_source_tables.h"', '#include "gameplay/combat/part_damage.h"',
          'namespace ds::gameplay::bell_gargoyle_source {',
          f'constexpr uint32_t kFirst={FIRST},kSecond={SECOND},kStatue={STATUE},kGoal={GOAL};',
          '// EMEVD event flags: 3 victory, 11010000 statue swap (cutscene 100110), 11015390 fog walked,',
          '// 11015392 first AI and bar, 11015393 battle start, 11015396 second gargoyle joined.',
          'constexpr uint32_t kDefeated=3,kSwap=11010000,kFogWalked=11015390,kFirstAi=11015392,kBattle=11015393,kJoined=11015396;',
          'constexpr uint32_t kSwapRegion=1012999,kArena=1012990,kBattleRegion=1012996,kFogAnchor=1012998,kFogTarget=1012997,kJoinRegion=1012650;',
          f'constexpr uint32_t kEntryFog={ENTRY_FOG[0]},kEntryFogVfx={ENTRY_FOG[2]},kExitFog={EXIT_FOG[0]},kExitFogVfx={EXIT_FOG[2]},kFogPrompt={d["fog_prompt"]};',
          f'constexpr uint32_t kGameArea={GAME_AREA},kSouls={d["souls"]},kStandbyClip=7000,kJoinClip=7001,kBarName=5350;',
          f'constexpr float kJoinRatio={f(d["join_ratio"])};',
          f'constexpr float kHp={f(n["hp"])},kRadius={f(n["hitRadius"])},kHeight={f(n["hitHeight"])},kTurnRate={f(n["turnVellocity"] * math.pi / 180)};',
          f'// NpcParam 535001 SpEffect {SECOND_HP_EFFECT}: one-shot changeHpRate 52 of the raised maximum (rounding not native-verified).',
          f'constexpr float kSecondStartHp={f(d["second_start_hp"])};',
          'constexpr float kFirstHome[3]={' + ','.join(map(f, a['position'])) + f'}},kFirstYaw={f(a["yaw"])};',
          'constexpr float kSecondHome[3]={' + ','.join(map(f, b['position'])) + f'}},kSecondYaw={f(b["yaw"])};',
          'constexpr float kStatueHome[3]={' + ','.join(map(f, d['parts'][STATUE]['position'])) + f'}},kStatueYaw={f(d["parts"][STATUE]["yaw"])};',
          '// 7001 root track end from kSecondHome (ShortMove to 1012650 is the same placement).',
          'constexpr float kSecondLanding[3]={' + ','.join(map(f, d['landing'])) + '};']
    profiles = []
    for entity in (FIRST, SECOND):
        p = d['parts'][entity]
        r, t = d['npcs'][p['npc']], d['thinks'][p['think']]
        profiles.append('{%d,%d,%d,%d,0,%s,{%s},%s,%s,true,%s,false,0,%s,%s}' % (
            entity, p['npc'], p['think'], GOAL, f(r['hp']), ','.join(map(f, d['defense'][p['npc']])), f(t['eye_dist']),
            f(t['eye_angY']), ','.join(f(r[k]) for k in ('stamina', 'staminaRecoverBaseVel', 'physGuardCutRate', 'staminaGuardDef')),
            f(r['superArmorDurability']), f(r['superArmorRecoverCorrection'])))
    ls.append('constexpr combat_source::NpcVariant kProfiles[2]={' + ','.join(profiles) + '};')
    ls.append('constexpr combat_source::NpcAttack kAttacks[]={')
    for aid, r in sorted(d['attacks'].items()):
        ls.append(attack_row(aid, r) + ',')
    ls += ['};',
           '// Fire breath: TAE type 2 on dummy 20 (c5350 clips 3011/3026) -> BehaviorParam 253500400/253500330 ->',
           '// Bullet 53501/53500; attack = AtkParam_Npc of atkId_Bullet, unscaled like kAttacks. Times in seconds,',
           '// speed = initVellocity (m/s), radius0/radius1 = hitRadius/hitRadiusMax (m) over spread = spreadTime,',
           '// interval = shootInterval, life, hit_record = dmgHitRecordLifeTime. angle = shootAngleXZ in radians,',
           '// positive up (HYPOTHESIS on the sign: native bullet code not recovered).',
           'struct BreathWindow{uint32_t clip; float start,end; uint32_t dummy,bullet; float interval,life,speed,radius0,radius1,spread,angle,hit_record; combat_source::NpcAttack attack;};',
           'constexpr BreathWindow kBreath[2]={']
    for b in d['breath']:
        ls.append('{%d,%s,%s,%d,%d,%s,%s,%s,%s,%s,%s,%s,%s,%s},' % (
            b['clip'], f(b['start']), f(b['end']), b['dummy'], b['bullet'], f(b['interval']), f(b['life']), f(b['speed']),
            f(b['radius0']), f(b['radius1']), f(b['spread']), f(math.radians(b['angle_deg'])), f(b['hit_record']),
            attack_row(b['attack_id'], b['attack'])))
    ls += ['};',
           '// ItemLotParam rows (EMEVD 11010750 per death, common event 970 slot 3, EMEVD 11015397). category uses',
           '// ItemCategory of asylum_source_tables.h: 0 Weapon, 1 Protector, 2 Accessory, 3 Goods. weight_none and',
           '// weight_item are the lotItemBasePoint of the nothing and item slots; flag = getItemFlagId (0 none, -1/-2',
           '// are no receipt flag); next = following row of the chain (INFERRED lot_chain rule). The cumulate',
           '// fields (pity counters, semantics unknown) are not ported and appear only in the comments.',
           'struct LotRow{uint32_t lot, flag, next; uint32_t weight_none, weight_item; uint8_t category; uint32_t item, count;};',
           'constexpr LotRow kLots[]={']
    for lot_id, r in d['lots'].items():
        c = r['cumulate']
        ls.append('{%d,%d,%d,%d,%d,%d,%d,%d}, // %s cumulate point %d flag %d max %d reset %d' % (
            lot_id, r['flag'], r['next'], r['weights'][0], r['weights'][1], LOT_CATEGORY_CODE[r['category']], r['item'],
            r['count'], r['category'], c['point'], c['flag'], c['maximum'], c['reset']))
    ls += ['};',
           '// Gargoyle death lots (EMEVD 11010750 slots 0/1 with the roll flags of the slot), the 5 s lot of common event',
           '// 970 slot 3 after flag 3 (a reload inside the delay loses it).',
           'constexpr uint32_t kDeathLot[2]={%d,%d}, kDeathRolled[2]={%d,%d}, kVictoryLot=%d;' % (
               *d['death_lots'], *d['death_rolled'], d['victory_lot']),
           f'constexpr float kVictoryLotDelay={f(d["victory_lot_delay"])};',
           '// Sound bank wake/sleep ranges around the centre of region 1012990 (runtime coordinates).',
           'constexpr float kSoundCentre[3]={' + ','.join(map(f, d['sound']['centre'])) + '};',
           f'constexpr float kSoundWake={f(d["sound"]["wake"])},kSoundSleep={f(d["sound"]["sleep"])};',
           '// Roof wind: MSB m10_01_00_00 sound 1013801 (type 0, sound 100100001); EMEVD 11015395 enables it at flag 3.',
           '// The six other type-0 events with this sound id (entity -1) are never toggled. kRoofWindName is the event',
           '// name as ambience.dsb stores it (AmbientEmitter.name, ASCII, 15 bytes); "?" is escaped against trigraphs.',
           f'constexpr uint32_t kRoofWindSound={d["roof_wind"]["sound"]};',
           'constexpr char kRoofWindName[]="%s";' % d['roof_wind']['name'].replace('?', '\\?'),
           '// Tail cut, EMEVD 11015397 slot 0 (its own flag): CreateNPCPart(1010800) part_health, damage_correction,',
           '// body_damage_correction; on part HP <= 0 with the gargoyle alive, Move c5352 1010810 to dummy 130 of',
           '// 1010800, ForceAnimation 8000 (1010800) / 8100 (1010810), AwardItemLot 53520000. kTailHide = end of the',
           '// c5352 clip 8100 TAE 193 opacity key that reaches 0 (the tail is not drawn after it).',
           'constexpr uint32_t kTailCut=%d, kTailLot=%d, kTailChr=%d, kTailDummy=%d, kCutClip=%d, kTailClip=%d;' % (
               cut['event'], cut['lot'], cut['chr'], cut['dummy'], cut['cut_clip'], cut['tail_clip']),
           f'constexpr float kTailHide={f(cut["hide"])};',
           'constexpr PartDamageProfile kTailPart{' + ','.join(
               f(cut['part'][k]) for k in ('part_health', 'damage_correction', 'body_damage_correction')) + '};',
           '// c5350 ragdoll bodies (chrbnd HKXPWV x RagdollParam partsHitMaskNo) as bits of the body index.',
           '// kTailVolumes: mask 1 (Ragdoll_Tail01..05), off after the cut (SetCollisionMask bit 1).',
           '// kSecondMasked: masks 1 and 2, off on 1010801 from backread (EMEVD 11015398).',
           'constexpr uint64_t kTailVolumes=UINT64_C(%d),kSecondMasked=UINT64_C(%d);' % (
               cut['tail_volumes'], cut['second_masked']),
           'inline const combat_source::NpcVariant* profile(uint32_t entity) {',
           '    for(const auto& p:kProfiles)if(p.entity==entity)return &p;', '    return nullptr;', '}',
           'inline const combat_source::NpcAttack* attack(uint32_t id) {',
           '    for(const auto& a:kAttacks)if(a.id==id)return &a;', '    return nullptr;', '}',
           '} // namespace ds::gameplay::bell_gargoyle_source', '']
    return '\n'.join(ls)


def fog_header(game: Path, out: Path) -> str:
    """Entry fog line action (taurus_passage geometry, EMEVD 11015390) and both barrier bindings, from the
    same object tessellation that object_collision bakes into collision.dsc (EVENT_BARRIERS 11010001)."""
    from soulstruct.darksouls1r.maps import MSB
    from . import taurus_passage as P
    from .. import object_collision as OC
    passage = P.extract(game, P.GARGOYLE)
    names = frozenset(name for _, name, _, event in OC.EVENT_BARRIERS if event == 11010001)
    msb = MSB.from_path(game / f'map/MapStudio/{MAP}.msb')
    objects, decisions = OC.load_object_collision(msb, game / 'obj', print, part_names=names)
    by_name = {o.name: o for o in objects}
    if set(by_name) != names:
        raise ValueError(f'Bell Gargoyle barrier collision unavailable: {decisions}')
    (out / 'bell_gargoyle_passage.json').write_text(json.dumps(passage, indent=2) + '\n')
    f = lambda x: f'{float(x):.9f}f'
    rows = []
    for entity, name, _, _ in (b for b in OC.EVENT_BARRIERS if b[3] == 11010001):
        o = by_name[name]
        lo, hi = o.vertices.min(axis=0), o.vertices.max(axis=0)
        rows.append('    {%d, "%s", {%s}, {%s}, %d},' % (entity, name, ','.join(map(f, lo)), ','.join(map(f, hi)), len(o.faces)))
    lines = P.header(passage, 'dsconv.gameplay.bell_gargoyles (entry fog 11015390, taurus_passage geometry)').splitlines()
    lines.insert(lines.index('#include "gameplay/core/line_action.h"') + 1, '#include "gameplay/core/object_barriers.h"')
    close = lines.pop()
    lines += ['// MSB objects o1403/o1404 (object_collision.EVENT_BARRIERS), removed by EMEVD 11010001.',
              'constexpr ObjectBarrierSource kBarriers[] = {', *rows, '};', close]
    return '\n'.join(lines) + '\n'


def bell_extract(game: Path) -> dict:
    """Lever stand frame (object dummy 191 through the MSB placement, runtime coordinates), ObjActParam
    1202 limits and the EMEVD 11010700/11015170 chain, failing closed on any source change."""
    import numpy as np
    from soulstruct.darksouls1r.maps import MSB
    from ..animated_objects import load_object_binders, dummy_frame
    src = Sources.open(game)
    tables, _ = scan_gameparam(game)
    msb = MSB.from_path(src.path(f'map/MapStudio/{MAP}.msb'))
    acts = [a for a in msb.obj_acts if a.obj_act_part and a.obj_act_part.entity_id == BELL_LEVER]
    if (len(acts) != 1 or int(acts[0].obj_act_entity_id) != BELL_OBJACT or
            int(acts[0].obj_act_param_id) not in (-1, BELL_PARAM) or acts[0].obj_act_part.model.name != 'o1202'):
        raise ValueError('bell lever ObjAct binding changed')
    lever = acts[0].obj_act_part
    bells = [p for p in msb.objects if p.entity_id == BELL_OBJECT]
    if len(bells) != 1 or bells[0].model.name != 'o1303':
        raise ValueError('bell object o1303 1011111 changed')
    row = tables['ObjActParam'].rows[BELL_PARAM]
    if (int(row['objDummyId']) != BELL_DUMMY or int(row['chrSorbType']) != 0 or int(row['eventKickTiming']) != 0 or
            int(row['spQualifiedType']) != 0 or int(row['spQualifiedType2']) != 0):
        raise ValueError('ObjActParam 1202 changed')
    ev = E.load_script(src, f'event/{MAP}.emevd.dcx', MAP)
    calls = ev.event(BELL_OBJACT).calls
    if (not E.find(calls, 'ObjectActivated', obj_act_id=BELL_OBJACT) or
            not E.find(calls, 'DisableObjectActivation', obj=BELL_LEVER) or
            not E.find(calls, 'TriggerMultiplayerEvent', event_id=BELL_MULTIPLAYER_EVENT) or
            not E.find(calls, 'PlayCutscene', cutscene_id=BELL_CUTSCENE) or
            not E.find(calls, 'PlayCutscene', cutscene_id=BELL_CUTSCENE_BOTH) or
            not E.find(calls, 'FlagDisabled', flag=SECOND_BELL) or not E.find(calls, 'EnableFlag', flag=BOTH_BELLS)):
        raise ValueError('EMEVD 11010700 changed')
    sound = ev.event(BELL_SOUND_EVENT).calls
    plays = E.find(sound, 'PlaySoundEffect', anchor_entity=BELL_OBJECT)
    waits = E.find(sound, 'WaitRandomSeconds')
    if (not E.find(sound, 'MultiplayerEvent', event_id=BELL_MULTIPLAYER_EVENT) or len(plays) != 3 or len(waits) != 2 or
            {(3, int(c.args['sound_id'])) for c in plays} != set(SOUNDS) or
            {(c.args['min_seconds'], c.args['max_seconds']) for c in waits} != {(0.5, 2.0)}):
        raise ValueError('EMEVD 11015170 changed')
    local, forward = dummy_frame(load_object_binders(src.path('obj/o1202.objbnd.dcx').parent, 'o1202'), BELL_DUMMY)
    lin, trans = coords.msb_matrix(lever.translate, lever.rotate, getattr(lever, 'scale', (1, 1, 1)))
    mirror = np.array(coords.MIRROR, dtype=np.float64)
    stand = (lin @ (np.array(local) * mirror) + trans) * mirror
    facing = (lin @ (np.array(forward) * mirror)) * mirror
    facing[1] = 0
    facing /= np.linalg.norm(facing)
    bell = np.array([float(v) for v in bells[0].translate]) * mirror
    return dict(lever=BELL_LEVER, objact=BELL_OBJACT, param=BELL_PARAM, dummy=BELL_DUMMY,
                lever_position=(np.array([float(v) for v in lever.translate]) * mirror).tolist(),
                stand=stand.tolist(), facing=facing.tolist(),
                valid_distance=int(row['validDist']) / 100.0, player_angle=int(row['validPlayerAngle']),
                object_angle=int(row['validObjAngle']), player_clip=int(row['playerAnimId']),
                object_clip=int(row['objAnimId']), bell=BELL_OBJECT, bell_position=bell.tolist(),
                sound=sorted(SOUNDS)[0], sound_repeats=len(plays), sound_wait=(0.5, 2.0),
                cutscene=BELL_CUTSCENE, cutscene_both=BELL_CUTSCENE_BOTH, second_bell=SECOND_BELL, both_bells=BOTH_BELLS)


def bell_cutscene_extract(game: Path) -> dict:
    """REMO scn100100: camera binder, the poses each cut animates and the display groups each cut
    draws. Fails closed if the cuts, roots, entities or the cutscene's silent sound bank change."""
    import hashlib
    from ..cutscene_actor import extract_actor_tracks
    from ..cutscene_audio import read_remo_cues
    from ..cutscene_camera import export_camera_binder
    from ..sound import read_fev
    path = game / 'remo' / f'scn{BELL_CUTSCENE}.remobnd.dcx'
    camera, camera_report = export_camera_binder(path)
    if tuple(camera_report['cut_ids']) != CUTSCENE_CUTS:
        raise ValueError(f'scn{BELL_CUTSCENE}: source cuts changed')
    if read_remo_cues(path):
        raise ValueError(f'scn{BELL_CUTSCENE} gained REMO sound cues; export them')
    fev = read_fev((game / 'sound' / f'frpg_p{BELL_CUTSCENE}.fev').read_bytes())
    blank = f'p{BELL_CUTSCENE}999'
    if set(fev.events) != {blank} or [fev.defs[d][0] for d in fev.events[blank].defs] != ['blank']:
        raise ValueError(f'frpg_p{BELL_CUTSCENE} is no longer silent')
    tracks, report = extract_actor_tracks(path, only_root=CUTSCENE_ROOTS + CUTSCENE_STILL[:1], world_y_offset=0.0)
    still = [t for t in tracks if t.root_name == CUTSCENE_STILL[0]]
    if (len(still) != 1 or (still[0].entity_id, still[0].cut_id) != CUTSCENE_STILL[1:] or
            any(f.root_position != still[0].frames[0].root_position or f.root_rotation != still[0].frames[0].root_rotation or
                any(max(abs(a - b) for a, b in zip(q, q0)) > 1e-6 for q, q0 in zip(f.poses, still[0].frames[0].poses))
                for f in still[0].frames)):
        raise ValueError(f'scn{BELL_CUTSCENE}: the lever o1202 now moves; export it as a cinematic object')
    tracks = [t for t in tracks if t.root_name != CUTSCENE_STILL[0]]
    poses = {cut: 0 for cut in CUTSCENE_CUTS}
    for t in tracks:
        i = CUTSCENE_ROOTS.index(t.root_name)
        if t.entity_id != CUTSCENE_ENTITIES[i]:
            raise ValueError(f'scn{BELL_CUTSCENE} {t.root_name}: entity {t.entity_id} changed')
        poses[t.cut_id] |= 1 << i
    if poses != CUTSCENE_POSES:
        raise ValueError(f'scn{BELL_CUTSCENE}: animated roots per cut changed: {poses}')
    groups = {int(k): [int(g) for g in v] for k, v in report['collision_display_groups'].items()}
    if sorted(groups) != list(CUTSCENE_CUTS) or not all(any(g) for g in groups.values()):
        raise ValueError(f'scn{BELL_CUTSCENE}: cut display groups missing')
    return dict(camera=camera, cuts=list(CUTSCENE_CUTS), poses=[poses[c] for c in CUTSCENE_CUTS],
                groups=[groups[c] for c in CUTSCENE_CUTS], tracks=tracks,
                samples=[len(t.frames) for t in tracks], roots=[t.root_name for t in tracks],
                source_sha256=hashlib.sha256(path.read_bytes()).hexdigest())


def export_bell_cutscene(game: Path, map_dir: Path, cache: Path, tex3ds: Path, c: dict | None = None) -> dict:
    """Bundle files for the CrowTransfer player, in map layout under map_dir: cutscene_100100.dcc, one
    DCA per cut and root, and the bell as a cinematic skinned object (cinematics/o1303) with this map's
    textures. No .dcs: the scene has no cues (bell_cutscene_extract)."""
    import hashlib
    from .. import character as C, textures as T
    from ..animated_objects import load_remo_only_binders
    from ..cutscene_actor import compact_constant_frames, encode_tracks, validate_tracks, OBJECT_VERSION, VERSION
    from ..gamedir import detect_game, find_map_sources
    from ..profiles import get_profile
    c = c or bell_cutscene_extract(game)
    map_dir.mkdir(parents=True, exist_ok=True)
    files = {}
    (map_dir / f'cutscene_{BELL_CUTSCENE}.dcc').write_bytes(c['camera'])
    for t in c['tracks']:
        name = f'cutscene_{BELL_CUTSCENE}_{t.cut_id:04d}_{t.root_name}.dca'
        data = encode_tracks([compact_constant_frames(t)], version=OBJECT_VERSION if not t.bones else VERSION)
        validate_tracks(data)
        (map_dir / name).write_bytes(data)
        files[name] = dict(bytes=len(data), sha256=hashlib.sha256(data).hexdigest())
    library = T.TextureLibrary()
    sources = find_map_sources(detect_game(game), MAP)
    for binder in sources.tpf_binders:
        library.add_binder(binder)
    for tpf in sources.loose_tpfs:
        library.add_loose_tpf(tpf)
    models = {}
    for model in ('o1303',):
        binders = load_remo_only_binders(game / 'obj', model)
        binders.game_root = game
        dest = map_dir / 'cinematics' / model
        dest.mkdir(parents=True, exist_ok=True)
        C.convert_character(None, model, [], dest, T.Tex3dsConverter(tex3ds, cache / 'textures', jobs=2),
                            get_profile('low'), anim_ids=(), binders=binders,
                            texture_source=lambda n: library.get(n).loader() if library.get(n) else None)
        models[model] = sorted(p.name for p in dest.iterdir())
    return dict(files=files, models=models, poses=c['poses'], groups=c['groups'], source_sha256=c['source_sha256'])


def bell_header(b: dict, c: dict) -> str:
    f = lambda x: f'{float(x):.9f}f'
    v = lambda xs: '{' + ','.join(map(f, xs)) + '}'
    u = lambda xs: '{' + ','.join(f'{int(x)}u' for x in xs) + '}'
    groups = '{' + ','.join('{' + ','.join(f'{g:#x}u' for g in row) + '}' for row in c['groups']) + '}'
    return '\n'.join([
        '// Generated by dsconv.gameplay.bell_gargoyles (MSB o1202/o1303, ObjActParam 1202, EMEVD 11010700/11015170,',
        '// REMO scn100100).',
        '#pragma once',
        '#include <cstdint>',
        'namespace ds::gameplay::parish_bell_source {',
        f'constexpr uint32_t kLever = {b["lever"]}, kObjAct = {b["objact"]}, kParam = {b["param"]}, kDummy = {b["dummy"]};',
        '// EMEVD 11010700: its own event flag is the rung state (DisableObjectActivation when set).',
        f'constexpr uint32_t kRung = {b["objact"]};',
        f'constexpr uint32_t kPlayerClip = {b["player_clip"]}, kObjectClip = {b["object_clip"]};',
        '// Runtime coordinates: the lever root, and the ObjAct stand point/facing (dummy through the MSB placement).',
        f'constexpr float kLeverPosition[3] = {v(b["lever_position"])};',
        f'constexpr float kStand[3] = {v(b["stand"])};',
        f'constexpr float kFacing[3] = {v(b["facing"])};',
        f'constexpr float kValidDistance = {f(b["valid_distance"])};',
        f'constexpr float kPlayerAngleDeg = {f(b["player_angle"])}, kObjectAngleDeg = {f(b["object_angle"])};',
        '// EMEVD 11015170 (multiplayer event 10010): three object sounds at the bell, 0.5-2.0 s apart.',
        f'constexpr uint32_t kBell = {b["bell"]};',
        f'constexpr float kBellPosition[3] = {v(b["bell_position"])};',
        f'constexpr uint8_t kSoundType = {b["sound"][0]};',
        f'constexpr uint32_t kSound = {b["sound"][1]};',
        f'constexpr unsigned kSoundRepeats = {b["sound_repeats"]};',
        f'constexpr float kSoundWaitMin = {f(b["sound_wait"][0])}, kSoundWaitMax = {f(b["sound_wait"][1])};',
        f'constexpr uint32_t kCutscene = {b["cutscene"]}, kCutsceneBothBells = {b["cutscene_both"]};',
        f'constexpr uint32_t kSecondBell = {b["second_bell"]}, kBothBells = {b["both_bells"]};',
        '// Cutscene 100100: its cuts, the poses each cut animates (bit 0 player c0000_0000, bit 1 bell o1303; the',
        '// lever o1202 holds still) and the collision display groups each cut draws. Its own bank is silent.',
        f'constexpr uint32_t kCutsceneCuts[{len(c["cuts"])}] = {u(c["cuts"])};',
        f'constexpr uint8_t kCutscenePoses[{len(c["poses"])}] = {u(c["poses"])};',
        f'constexpr uint32_t kCutsceneGroups[{len(c["groups"])}][4] = {groups};',
        '} // namespace ds::gameplay::parish_bell_source',
        ''])


def convert(game: Path, map_dir: Path, cache: Path, tex3ds: Path, d: dict) -> dict:
    from .. import character as C, textures as T
    from ..profiles import PROFILES
    from ..validate import validate_character_bytes
    tables, _ = scan_gameparam(game)
    npc = tables['NpcParam'].rows[535000]
    # Dummy 130 anchors the cut tail c5352 (EMEVD 11015397 MoveAndCopyDrawParent dummy_id); no TAE event names
    # it, so it is kept explicitly (as hellkite_battle keeps dummy 66 for c3431).
    combat = dict(npc_param_id=535000, npc_row=npc, behavior_rows=tables['BehaviorParam'].rows,
                  atk_rows=tables['AtkParam_Npc'].rows, extra_dummy_refs={int(d['tail']['dummy'])})
    instances = [(p['part'], p['position'], p['yaw'], tuple(p['draw_groups']), p['entity'], p['mask'])
                 for p in (d['parts'][FIRST], d['parts'][SECOND], d['parts'][STATUE])]
    dest = map_dir / 'chars/c5350'
    textures = T.Tex3dsConverter(tex3ds, cache / 'textures', 4)
    r = C.convert_character(game / 'chr', 'c5350', instances, dest, textures,
                            PROFILES['low'], tuple(sorted(d['clips'])), combat=combat)
    v = validate_character_bytes((dest / 'c5350.dsa').read_bytes(), dest)
    if v['errors']:
        raise ValueError(v)
    # The cut tail c5352 (EMEVD 11015397): its own skeleton and clip 8100 only. Its TPF is empty; the
    # converter finds the c5350 textures it names by source name (as c3431 does with c3430's).
    cut = d['tail']
    tail_dest = map_dir / 'chars' / TAIL_MODEL
    rt = C.convert_character(game / 'chr', TAIL_MODEL, [], tail_dest, textures, PROFILES['low'], [cut['tail_clip']])
    vt = validate_character_bytes((tail_dest / f'{TAIL_MODEL}.dsa').read_bytes(), tail_dest)
    if vt['errors']:
        raise ValueError(vt)
    return dict(stats=r.stats, validation=v, bytes=(dest / 'c5350.dsa').stat().st_size,
                tail=dict(stats=rt.stats, validation=vt, files={p.name: p.stat().st_size for p in sorted(tail_dest.iterdir())}),
                sizes=sizes(map_dir, cut['cut_clip']))


def sizes(map_dir: Path, clip: int) -> dict:
    """Linear-memory inputs of the tail cut: the c5352 files and clip `clip`'s share of c5350.dsa (keys =
    frames x tracks x ANIM_KEY, TAE events, root-motion samples)."""
    from .. import formats as F
    c = F.read_character((map_dir / 'chars/c5350/c5350.dsa').read_bytes())
    tracks = c.section('INFO', F.CHAR_INFO)[0][2]
    anims = list(c.section('ANIM', F.CHAR_ANIM))
    i, row = next((i, a) for i, a in enumerate(anims) if a[0] == clip)
    roots = c.section('RMIX', F.CHAR_ROOT_MOTION) if 'RMIX' in c.sections else [(0, 0)] * len(anims)
    keys, events, motion = row[1] * tracks * F.ANIM_KEY.size, row[8] * F.TAE_EVENT.size, roots[i][1] * F.ROOT_MOTION_SAMPLE.size
    tail = {p.name: p.stat().st_size for p in sorted((map_dir / 'chars' / TAIL_MODEL).iterdir())}
    return dict(clip=clip, frames=row[1], tracks=tracks, key_bytes=keys, event_bytes=events, root_motion_bytes=motion,
                tail_files=tail, tail_bytes=sum(tail.values()), c5350_dsa_bytes=(map_dir / 'chars/c5350/c5350.dsa').stat().st_size)


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--game', type=Path, required=True)
    p.add_argument('--out', type=Path, required=True)
    p.add_argument('--header', type=Path)
    p.add_argument('--fog-header', type=Path)
    p.add_argument('--bell-header', type=Path)
    p.add_argument('--bell-cutscene', type=Path, help='write cutscene 100100 files here, in map layout')
    p.add_argument('--map-dir', type=Path)
    p.add_argument('--cache', type=Path)
    p.add_argument('--tex3ds', type=Path)
    a = p.parse_args()
    d = extract(a.game)
    a.out.mkdir(parents=True, exist_ok=True)
    (a.out / 'bell_gargoyles.json').write_text(json.dumps(d, indent=2, default=str) + '\n')
    if a.header:
        a.header.parent.mkdir(parents=True, exist_ok=True)
        a.header.write_text(header(d))
    if a.fog_header:
        a.fog_header.write_text(fog_header(a.game, a.out))
    c = bell_cutscene_extract(a.game) if a.bell_header or a.bell_cutscene else None
    if a.bell_header:
        b = bell_extract(a.game)
        (a.out / 'parish_bell.json').write_text(json.dumps(b, indent=2) + '\n')
        a.bell_header.write_text(bell_header(b, c))
    if a.bell_cutscene:
        r = export_bell_cutscene(a.game, a.bell_cutscene, a.cache, a.tex3ds, c)
        (a.out / 'parish_bell_cutscene.json').write_text(json.dumps(r, indent=2) + '\n')
    if a.map_dir:
        r = convert(a.game, a.map_dir, a.cache, a.tex3ds, d)
        (a.out / 'conversion.json').write_text(json.dumps(r, indent=2, default=str) + '\n')
        d['sizes'] = r['sizes']
        (a.out / 'bell_gargoyles.json').write_text(json.dumps(d, indent=2, default=str) + '\n')


if __name__ == '__main__':
    main()

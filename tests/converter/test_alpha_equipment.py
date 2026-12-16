"""Finite source equipment, mask and preserved-motion contract; no world reconversion."""
import json
import os
from pathlib import Path
import pytest
from dsconv import formats as F
from dsconv.player import PLAYER_EQUIPMENT, validate_display_allocation
from dsconv.gameparam import scan_gameparam
from dsconv.validate import validate_character_bytes

NEW = (206000, 1472000, 1401000, 200000, 1406000, 1410000)


def test_display_masks_admit_six_and_reject_future_overlap():
    groups = [dict(bit=i) for i in range(4, 16)]
    validate_display_allocation(PLAYER_EQUIPMENT, groups, 4)
    assert {bit for wid, _, bit in PLAYER_EQUIPMENT if wid in NEW} == set(range(16, 22))
    with pytest.raises(ValueError, match='collision'):
        validate_display_allocation(PLAYER_EQUIPMENT, groups + [dict(bit=16)], 4)
    with pytest.raises(ValueError, match='out-of-range'):
        validate_display_allocation([(206000, 'R_Weapon', 31)], [], 0)
    with pytest.raises(ValueError, match='collision'):
        validate_display_allocation([(206000, 'R_Weapon', 16), (200000, 'R_Weapon', 16)], [], 0)


def test_real_rows_keep_each_items_parameters(game_dir):
    tables, _ = scan_gameparam(game_dir)
    root = Path(__file__).resolve().parents[2]
    data = json.loads((root / 'data/gameplay/asylum/melee_equipment.json').read_text())
    rows = {r['id']: r for r in data['equipment']}
    for wid in NEW:
        raw = tables['EquipParamWeapon'].rows[wid]
        row = rows[wid]
        for key, source in [('base_physical','attackBasePhysics'), ('weight','weight'),
                            ('stability','staminaGuardDef'), ('required_strength','properStrength'),
                            ('required_dexterity','properAgility'), ('base_poise','saWeaponDamage'),
                            ('base_stamina','attackBaseStamina'), ('guard_motion','guardmotionCategory')]:
            assert row[key] == raw[source]
        assert row['model'] == raw['equipModelId']
        assert row['motion'] == (48 if row['left'] else 23)
    resources = json.loads((root / 'data/gameplay/asylum/player_resources.json').read_text())
    items = resources['additional_soul_items']
    # 401: Firelink/Burg corpses; 403: Parish church upper-floor corpse (lot 1010500).
    assert [(i['goods'], i['effect'], i['souls']) for i in items] == [(401, 3271, 400), (403, 3273, 1000)]
    for item in items:
        goods = tables['EquipParamGoods'].rows[item['goods']]
        effect = tables['SpEffectParam'].rows[goods['refId']]
        assert goods['goodsUseAnim'] == 9 and goods['refId'] == item['effect']
        assert item['souls'] == effect['soul']
        assert item['clip'] == 7501 and abs(item['consume_time'] - 57/30) < 1e-6


def test_real_assemblies_bind_meshes_and_preserve_every_old_motion(game_dir):
    if not os.environ.get('DS_ALPHA_BUNDLE') or not os.environ.get('DS_ALPHA_BASE_BUNDLE'):
        pytest.skip('requires explicit immutable candidate and baseline bundles')
    new, old = Path(os.environ['DS_ALPHA_BUNDLE']), Path(os.environ['DS_ALPHA_BASE_BUNDLE'])
    tables, _ = scan_gameparam(game_dir)
    for source in sorted((old / 'maps').glob('*/chars/c0000/c0000.dsa')):
        target = new / source.relative_to(old)
        before, after = [F.read_container(p.read_bytes(), F.CHAR_MAGIC, F.CHAR_VERSION) for p in (source, target)]
        assert not validate_character_bytes(target.read_bytes(), target.parent)['errors']
        for tag in before.sections:
            if tag not in ('INFO','TEXT','MATL','SBAT','VDAT','HITV'):
                assert before.section(tag) == after.section(tag), tag
        bones = after.section('BONE', F.CHAR_BONE)
        materials = after.section('MATL', F.MATERIAL)
        batches = after.section('SBAT', F.SKIN_BATCH)
        volumes = after.section('HITV', F.CHAR_HIT_VOLUME)
        for wid, hand, bit in PLAYER_EQUIPMENT:
            if wid not in NEW:
                continue
            bone, = [i for i, b in enumerate(bones) if b[-1].split(b'\0')[0].decode() == hand]
            selected = [b for b in batches if materials[b[0]][7] == bit + 1]
            assert selected and all(b[1] == 1 and b[7] == bone for b in selected)
            if hand == 'R_Weapon':
                name = f"WP_A_{tables['EquipParamWeapon'].rows[wid]['equipModelId']:04d}"
                volume, = [v for v in volumes if v[-1].split(b'\0')[0].decode() == name]
                assert volume[0] == bone


# --- Stage-1 weapon classes (Task 8): generated rows follow weapon_class_source.ENABLED_GROUPS. ---
import hashlib
import re

from dsconv.gameplay import melee_equipment as ME
from dsconv.gameplay import weapon_class_source as WCS
from dsconv.weapon_packs import pack_part_bits

ROOT = Path(__file__).resolve().parents[2]
EQUIPMENT_HEADER = ROOT / 'src/gameplay/combat/equipment_source_tables.h'
CRITICAL_HEADER = ROOT / 'src/gameplay/combat/critical_source_tables.h'
CONTEXT_HEADER = ROOT / 'src/gameplay/combat/context_source_tables.h'
LEGACY = tuple(wid for wid, _, _ in PLAYER_EQUIPMENT)
# SHA-256 of each table body (rows of the items that existed before stage 1) at 6ec58d6, before the
# weapon-class rows. kEquipment rows are hashed without the two stage-1 fields pack_group, pack_bit.
LEGACY_BODIES = {
    (EQUIPMENT_HEADER, 'kEquipment'): (19, 'cc586250e06346bbf86830d1f3cfe9610152b4165bb862a49b99374f60746420'),
    (EQUIPMENT_HEADER, 'kPlayerMotions'): (200, '77ab5530f4778380046f18a7c18ab344ab790f84a93990007f95995e88f306df'),
    (EQUIPMENT_HEADER, 'kPlayerBullets'): (3, 'bce1ca976415fd38479d51303d02a1a8925f8246252b4a1a03a7a696c098e200'),
    (EQUIPMENT_HEADER, 'kBulletLinks'): (16, '581d6c4707d01d42ef1de4bf1ad23430909665b5039d167604a53897747c36ea'),
    (CRITICAL_HEADER, 'kMotions'): (6, '466123f42ece90808155c0dc449c1ac3f3aaa36eee86831578e6dd3857fd150b'),
    (CRITICAL_HEADER, 'kRiposteMotions'): (6, '6e3ff63f5adc89ae927cc9693ea64e34aa63a871bff152a5f12f1988d7100d2d'),
    (CONTEXT_HEADER, 'kParryShields'): (9, '0b1a197c3d1689b6d0647c181842f85eb725f1e61e42eabb71e5d83e395fdae5'),
}
TASK9_LEFT_PARRY = {103000, 400000}     # Bandit's Knife, Scimitar: left-hand parry rows (task 9)
HIT_FIELD_ARRAYS = {'kPlayerMotions', 'kMotions', 'kRiposteMotions'}   # trailing hit index (task 10b)
WEAPON_FIELD = {'kEquipment': 0, 'kPlayerMotions': 10, 'kPlayerBullets': 0, 'kMotions': 0,
                'kRiposteMotions': 0, 'kParryShields': 0}


def _body_lines(path, array):
    m = re.search(rf"\b{re.escape(array)}\s*\[\]\s*=\s*\{{\n(.*?)\n\}};", path.read_text(), re.S)
    assert m, array
    return m.group(1).split('\n')


def test_existing_rows_byte_identical_to_pre_stage_one():
    """Existing swords, bow and shields keep every generated row; only kEquipment gains the two
    trailing pack fields. Rows after them belong to new weapons of the enabled groups only."""
    new = {w for g in WCS.ENABLED_GROUPS for w in WCS.CLASS_GROUPS[g]} - set(LEGACY)
    for (path, array), (count, digest) in LEGACY_BODIES.items():
        lines = _body_lines(path, array)
        old = lines[:count]
        if array == 'kEquipment':
            stripped = [re.sub(r',\d+,\d+\},$', '},', line) for line in old]
            assert all(s != line for s, line in zip(stripped, old)), 'pack fields missing'
            old = stripped
        if array in HIT_FIELD_ARRAYS:
            # Task 10b pin extension (explicit, not a re-hash): PlayerMotion and critical Motion gained a
            # trailing uint8_t hit; every pinned row is hit 0, so its line ends in ",0}," and is
            # otherwise the 6ec58d6 line.
            stripped = [re.sub(r',0\},$', '},', line) for line in old]
            assert all(s != line for s, line in zip(stripped, old)), 'hit field missing or nonzero'
            old = stripped
        assert hashlib.sha256('\n'.join(old).encode()).hexdigest() == digest, array
        if array in WEAPON_FIELD:
            fields = [re.sub(r'\{[^{}]*\}', 'x', line.strip()[1:-2]).split(',') for line in lines[count:]]
            # Task 9 pin extension (explicit): left-hand rows of any left-equippable weapon
            # (kPlayerMotions logical 5000/5002/5003, after every right-hand row) and the left-hand
            # parry rows of the pre-stage-1 Bandit's Knife and Scimitar (after the Dagger's).
            # The pinned rows above them stay byte-identical.
            if array == 'kPlayerMotions':
                fields = [f for f in fields if int(f[11]) not in WCS.LEFT_HAND_SELECTOR]
            allowed = new | (TASK9_LEFT_PARRY if array == 'kParryShields' else set())
            extra = {int(f[WEAPON_FIELD[array]]) for f in fields}
            assert extra <= allowed, (array, extra - allowed)


def test_stage_one_items_follow_enabled_groups():
    items = ME.stage_one_items()
    assert [w for w, _, _ in items[:len(LEGACY)]] == list(LEGACY)
    # New items: every weapon of the enabled classes that is not a pre-stage-1 item, ascending id
    # (task 11 enables the classes one by one; with a20/a23/a28 only the Dagger was new).
    enabled_new = sorted({w for g in WCS.ENABLED_GROUPS for w in WCS.class_weapons(g)} - set(LEGACY))
    assert [w for w, _, _ in items[len(LEGACY):]] == enabled_new
    assert 100000 in enabled_new
    assert (100000, False, ME.NO_DISPLAY_BIT) in items
    more = [w for w, _, _ in ME.stage_one_items((20, 23, 28, 30, 48))][len(LEGACY):]
    # Deferred weapons (WCS.DEFERRED_WEAPONS, e.g. Gargoyle Tail Axe 705000) get no row.
    assert more == sorted({100000, 700000, 701000} | (set(WCS.CLASS_GROUPS[48]) - set(LEGACY)))
    assert not set(ME.stage_one_items(tuple(WCS.CLASS_GROUPS))) & {(w, False, ME.NO_DISPLAY_BIT) for w in WCS.DEFERRED_WEAPONS}
    assert all(left == (WCS.WEAPONS[w].motion == 48)
               for w, left, _ in ME.stage_one_items(tuple(WCS.CLASS_GROUPS))[len(LEGACY):])


def test_pack_fields():
    assert ME.pack_fields(202000) == (23, ME.NO_PACK_BIT)     # baked into c0000, clips in a23
    assert ME.pack_fields(103000) == (20, ME.NO_PACK_BIT)
    assert ME.pack_fields(400000) == (28, ME.NO_PACK_BIT)
    assert ME.pack_fields(1452000) == (0, ME.NO_PACK_BIT)     # baked shield: mesh and clips in c0000
    assert ME.pack_fields(1200000) == (0, ME.NO_PACK_BIT)     # bow
    assert ME.pack_fields(100000) == (20, pack_part_bits(20)[100000])
    assert ME.pack_fields(701000) == (30, pack_part_bits(30)[701000])
    # Shields not baked into c0000: the mesh lives in the mesh-only shield pack wp_a48 (clips stay in c0000).
    assert ME.pack_fields(1405000) == (48, pack_part_bits(48)[1405000])   # Buckler
    assert ME.pack_fields(1460000) == (48, pack_part_bits(48)[1460000])   # Warrior's Round Shield


def test_pack_fields_agree_with_the_pack_writer():
    """Every row the generator emits with group 48 enabled names a pack and a bit that the pack writer
    (weapon_packs) gives that weapon, and no row names a pack for a baked mesh."""
    from dsconv import weapon_packs as WP
    items = ME.stage_one_items(WCS.ENABLED_GROUPS + (48,))
    shields = [w for w, left, _ in items if left and WCS.WEAPONS[w].motion == 48]
    assert {1405000, 1460000} <= set(shields)
    for w, left, display_bit in items:
        group, bit = ME.pack_fields(w)
        if bit == ME.NO_PACK_BIT:
            assert display_bit != ME.NO_DISPLAY_BIT, w          # baked: drawn from c0000
            assert group == (0 if left or WCS.WEAPONS.get(w) is None else WCS.WEAPONS[w].motion), w
            continue
        assert display_bit == ME.NO_DISPLAY_BIT, w
        assert group == WCS.WEAPONS[w].motion and WP.pack_part_bits(group)[w] == bit, w
        assert (group == WP.SHIELD_GROUP) == left, w
    assert WP.pack_clip_ids(WP.SHIELD_GROUP) == []          # mesh only: shield clips stay in c0000


def test_unbaked_shield_row(game_dir):
    tables, _ = scan_gameparam(game_dir)
    row = ME.equipment_row(tables, 1405000, True, ME.NO_DISPLAY_BIT)
    assert row['left'] and row['motion'] == 48
    assert (row['pack_group'], row['pack_bit']) == (48, pack_part_bits(48)[1405000])


class _Event:
    def __init__(self, kind, start, end, *params):
        import struct
        self.type, self.start, self.end, self.params = kind, start, end, struct.pack('<3i', *params)


class _Tae:
    """resolved(group, clip) of a weapon whose a20_3800 fully imports a23_3800 (the Dagger's import)."""
    def resolved(self, group, clip):
        motion = WCS.resolve_import(group * 10000 + clip)
        events = [_Event(1, .2, .3, 0, 0, 10)]
        if clip == 3800:
            events.append(_Event(2, .25, .3, 1, 0, 20))            # TAE2 bullet from dummy 1
        if clip in (3100, 4100):                                    # the reviewed kick dispatch
            events.append(_Event(307, .2, .3, 0, 8, 410 if clip == 3100 else 420))
        return motion, events


def _bullet_tables():
    class T:
        def __init__(self, rows):
            self.rows = rows
    attack = dict(atkStamCorrection=100, disableGuard=0, atkPhysCorrection=100, atkPhys=0, atkAttribute=0,
                  atkSuperArmorCorrection=100, dmgLevel=1)
    behavior = dict(variationId=7, refType=0, refId=500, stamina=10, mp=0)
    bullet = dict(initVellocity=10, maxVellocity=10, minVellocity=10, accelInRange=0, accelOutRange=0, numShoot=1,
                  shootAngle=0, homingAngle=0, FollowType=0, hitRadiusMax=-1, expDelay=0, isPenetrateMap=False,
                  isEndlessHit=False, isUseSharedHitList=True, EmittePosType=0, launchConditionType=0, life=1,
                  hitRadius=.5, HitBulletID=0, atkId_Bullet=501, dist=10, gravityInRange=0, gravityOutRange=0,
                  shootAngleXZ=0, isPenetrate=False)
    return {'BehaviorParam_PC': T({1: dict(behavior, behaviorJudgeId=10), 2: dict(behavior, behaviorJudgeId=20, refType=1, refId=900),
                                   3: dict(behavior, behaviorJudgeId=410), 4: dict(behavior, behaviorJudgeId=420)}),
            'AtkParam_Pc': T({500: attack, 501: attack}), 'Bullet': T({900: bullet})}


def test_new_weapon_bullets_keyed_by_the_played_clip():
    """playerBullet(weapon, clip) is looked up with the clip the runtime plays: for a weapon outside
    PLAYER_EQUIPMENT that is the stored (requested) row clip, not the import-resolved id."""
    weapon = dict(id=100000, variation=7, motion=20, special=0)
    rows, bullets, gaps = ME.weapon_motions(_bullet_tables(), _Tae(), weapon, [])
    assert not gaps and len(bullets) == 1
    played = {r['logical_clip']: r['clip'] for r in rows}
    assert played[3800] == 203800 and WCS.resolve_import(203800) == 233800
    assert bullets[0]['logical_clip'] == 3800 and bullets[0]['clip'] == played[3800] == 203800


def test_legacy_weapon_bullets_keep_the_resolved_clip():
    """Items that existed before stage 1 keep their rows byte for byte (Broadsword: motion 23 stores the
    resolved id in both tables)."""
    weapon = dict(id=202000, variation=7, motion=23, special=53)
    rows, bullets, _ = ME.weapon_motions(_bullet_tables(), _Tae(), weapon, [])
    assert bullets and all(b['clip'] == WCS.resolve_import(b['clip']) for b in bullets)


def test_battle_axe_row(game_dir):
    tables, _ = scan_gameparam(game_dir)
    row = ME.equipment_row(tables, 701000, False, ME.NO_DISPLAY_BIT)
    assert row['base_physical'] == 95
    assert (row['required_strength'], row['required_dexterity']) == (12, 8)
    assert row['motion'] == 30 and row['special'] == 0 and not row['left']
    assert (row['pack_group'], row['pack_bit']) == (30, 1)
    assert row['display_bit'] == ME.NO_DISPLAY_BIT


def test_zweihander_row(game_dir):
    tables, _ = scan_gameparam(game_dir)
    row = ME.equipment_row(tables, 350000, False, ME.NO_DISPLAY_BIT)
    assert row['base_physical'] == 130
    assert (row['required_strength'], row['required_dexterity']) == (24, 10)
    assert row['motion'] == 26 and (row['pack_group'], row['pack_bit']) == (26, 0)
    tae = ME.PlayerTae.open(game_dir)
    motions, _, gaps = ME.weapon_motions(tables, tae, row, [])
    by_logical = {m['logical_clip']: m for m in motions}
    # Two-judge heavies (a26_3300: judges 100 then 1): the blade hit ships; the area hit (no HP damage,
    # but poise/guard/knockback channels) is a recorded gap (task 10b, test_zweihander_heavy_two_hits).
    assert {g['logical_clip'] for g in gaps} == {3300, 3301, 3500, 4300, 4301, 4310, 4500}
    assert all(g['hit'] == 1 for g in gaps)
    assert by_logical[3300]['hit'] == 0 and by_logical[3000]['clip'] == WCS.resolved_clip(350000, 3000)


def test_halberd_special_group(game_dir):
    tables, _ = scan_gameparam(game_dir)
    row = ME.equipment_row(tables, 1100000, False, ME.NO_DISPLAY_BIT)
    tae = ME.PlayerTae.open(game_dir)
    motions, _, _ = ME.weapon_motions(tables, tae, row, [])
    light = {m['logical_clip']: m for m in motions if m['logical_clip'] in (3000, 3001, 3002)}
    assert sorted(light) == [3000, 3001, 3002]
    for logical, m in light.items():
        assert WCS.source_clip(1100000, logical) // 10000 == 108     # a108 overrides a38 light ids
        assert m['clip'] == m['requested_clip'] == WCS.source_clip(1100000, logical)
        assert m['behavior'] == 100000000 + 3800 * 1000 + m['judge']


def test_dagger_rows_requested_and_complete(game_dir):
    tables, _ = scan_gameparam(game_dir)
    tae = ME.PlayerTae.open(game_dir)
    motions, bullets, gaps = ME.weapon_motions(tables, tae, ME.equipment_row(tables, 100000, False, ME.NO_DISPLAY_BIT), [])
    assert not gaps and not bullets
    assert sorted(m['logical_clip'] for m in motions) == sorted(WCS.MOTION_ROW_CLIPS)
    for m in motions:
        assert m['clip'] == WCS.source_clip(100000, m['logical_clip'])
    by_logical = {m['logical_clip']: m for m in motions}
    # a20_3800 fully imports a23_3800: the row keeps the played id 203800, the damage of a23_3800's judge.
    assert by_logical[3800]['clip'] == 203800 and by_logical[3800]['judge'] == 40


def test_new_weapon_contextual_ids_match_runtime_family():
    """startPlayerAttack builds kick/jump/plunge/rolling/running ids as motion*10000+logical and then
    needs a kPlayerMotions row with that clip. Every stage-1 weapon outside PLAYER_EQUIPMENT whose
    source clip exists satisfies it with the stored (requested) id."""
    contextual = (3100, 3500, 3600, 3800, 3801, 3810, 3900, 4100, 4500, 4600, 4800, 4801, 4810, 4900)
    for group, weapons in WCS.CLASS_GROUPS.items():
        if group == 48:
            continue
        for weapon in set(weapons) - set(LEGACY):
            for logical in contextual:
                clip = WCS.source_clip(weapon, logical)
                assert clip in (None, WCS.WEAPONS[weapon].motion * 10000 + logical), (weapon, logical, clip)


def test_regenerated_headers_match_committed(game_dir):
    """Generator output equals the committed tables (existing rows pinned above)."""
    from dsconv.gameplay import critical_attacks, context_actions
    assert ME.header(ME.extract(game_dir)) == EQUIPMENT_HEADER.read_text()
    assert critical_attacks.header(critical_attacks.extract(game_dir)) == CRITICAL_HEADER.read_text()
    assert context_actions.header(context_actions.extract(game_dir)) == CONTEXT_HEADER.read_text()


def test_new_weapon_criticals_and_parry(game_dir):
    from dsconv.gameplay import critical_attacks, context_actions
    data = critical_attacks.extract(game_dir)
    stab = {m['weapon']: m for m in data['motions']}
    rip = {m['weapon']: m for m in data['riposte_motions']}
    assert list(stab)[:6] == [201000, 202000, 203000, 103000, 400000, 211000]
    assert (stab[100000]['clip'], stab[100000]['behavior'], stab[100000]['attack']) == (203400, 102000500, 2000500)
    assert (rip[100000]['clip'], rip[100000]['behavior'], rip[100000]['attack']) == (203201, 102000510, 2000510)
    # Two-hit criticals (TAE304 judges 500+501) give one row per hit (task 10b, test_axe_backstab_two_hits).
    tables, _ = scan_gameparam(game_dir)
    assert [r['hit'] for r in critical_attacks.weapon_critical(tables, critical_attacks.player_anibnd(game_dir),
                                                               701000, 3400, 500)] == [0, 1]
    parry = {r['shield']: r for r in context_actions.extract(game_dir)['parry']['bindings']}
    assert list(parry)[:9] == [1452000, 1454000, 1456000, 1401000, 1406000, 1410000, 1450000, 1408000, 1404000]
    assert (parry[100000]['clip'], parry[100000]['behavior']) == (205100, 102000450)
    assert set(parry) - set(LEGACY) <= WCS.PARRY_WEAPONS


# --- Task 9: left-hand weapon attacks and the parry rows of left-hand weapons. ---
# ESD chr/c0000 1:55 plays 5000 + GetEquipWeaponCategory(2); one-handed that is the RIGHT active
# weapon's wepmotionOneHandId (native 0x3571B0 writes ChrIns+0x198 [3], KB gameplay_semantics 65).
LEFT_WEAPONS = (201000, 202000, 103000, 400000, 100000)


def test_left_hand_motion_rows(game_dir):
    """Every left-hand-equippable weapon of the enabled classes gets one kPlayerMotions row per offset
    (5000/5002/5003): the requested source clip, the single TAE307 (0, 2, 400) PCBehavior of its
    resolved clip and the (variation, 400) BehaviorParam_PC row. The rows follow every right-hand row,
    so the pre-stage-1 rows keep their place."""
    data = ME.extract(game_dir)
    motions = data['player_motions']
    first_left = next(i for i, m in enumerate(motions) if m['logical_clip'] in WCS.LEFT_HAND_SELECTOR)
    assert all(m['logical_clip'] not in WCS.LEFT_HAND_SELECTOR for m in motions[:first_left])
    assert all(m['logical_clip'] in WCS.LEFT_HAND_SELECTOR for m in motions[first_left:])
    left = {(m['weapon'], m['logical_clip']): m for m in motions[first_left:]}
    variation = {r['id']: r['variation'] for r in data['equipment']}
    for weapon in LEFT_WEAPONS:
        for logical in WCS.LEFT_HAND_SELECTOR:
            m = left[weapon, logical]
            assert m['clip'] == WCS.source_clip(weapon, logical)
            assert m['judge'] == WCS.LEFT_HAND_JUDGE == 400
            assert m['behavior'] == 100000000 + variation[weapon] * 1000 + 400
            assert len(m['hit_windows']) == 1 and m['hit_windows'][0][1] > m['hit_windows'][0][0]
    assert left[100000, 5000]['clip'] == 205000 and left[201000, 5000]['clip'] == 235000
    assert left[400000, 5003]['clip'] == 285003
    assert not data['left_gaps']


def test_hand_rules(game_dir):
    """kHandRules: EquipParamWeapon leftHandEquipable, enableParry and wepmotionOneHandId per item."""
    data = ME.extract(game_dir)
    rules = {r['id']: r for r in data['hand_rules']}
    assert [r['id'] for r in data['hand_rules']] == [r['id'] for r in data['equipment']]
    assert (rules[100000]['left_hand'], rules[100000]['parry'], rules[100000]['one_hand_motion']) == (True, True, 0)
    assert (rules[201000]['left_hand'], rules[201000]['parry'], rules[201000]['one_hand_motion']) == (True, False, 0)
    assert (rules[400000]['left_hand'], rules[400000]['parry']) == (True, True)
    assert data['unarmed_one_hand_motion'] == 0          # Fists 900000: the empty right hand
    tables, _ = scan_gameparam(game_dir)
    for wid, rule in rules.items():
        raw = tables['EquipParamWeapon'].rows[wid]
        assert rule['left_hand'] == bool(raw['leftHandEquipable'])
        assert rule['parry'] == bool(raw['enableParry'])
        assert rule['one_hand_motion'] == raw['wepmotionOneHandId']


def test_left_weapon_parry_rows(game_dir):
    """Bandit's Knife and Scimitar (PARRY_WEAPONS, pre-stage-1 items) parry from the left hand with
    their own 5100 clip; their rows follow the Dagger's, so the existing rows keep their place."""
    from dsconv.gameplay import context_actions
    bindings = context_actions.extract(game_dir)['parry']['bindings']
    assert [r['shield'] for r in bindings][:10] == [1452000, 1454000, 1456000, 1401000, 1406000, 1410000,
                                                    1450000, 1408000, 1404000, 100000]
    parry = {r['shield']: r for r in bindings}
    assert (parry[103000]['clip'], parry[103000]['behavior']) == (205100, 102001450)
    assert (parry[400000]['clip'], parry[400000]['behavior']) == (285100, 102800450)
    assert [r['shield'] for r in bindings][-2:] == [103000, 400000]


# --- Task 10b: multi-hit motion rows, two-hit criticals and class kicks (generator output). ---
# a26/a32/a35 heavies and a38 two-handed heavies carry two TAE1 AttackBehavior events with different
# BehaviorJudgeIDs (c0000.anibnd; community template field names AttackType/AttackIndex/BehaviorJudgeID).
# kPlayerMotions is keyed (weapon, clip, hit): hit 0 = the row a single-hit clip has always had.
def _class_weapon(wid):
    """weapon_motions input from WCS.WEAPONS, so weapons equipment_row refuses (resident SpEffects of
    the Gargoyle Tail Axe / Gargoyle's Halberd) still have their motion rows generated and tested."""
    f = WCS.WEAPONS[wid]
    return dict(id=wid, variation=f.variation, motion=f.motion, special=f.special)


def test_zweihander_heavy_two_hits(game_dir):
    """a26_3300: TAE1 (0,0,100) at frames 28-32, then (0,0,1) at 33-35. Hit 0 is the blade
    (BehaviorParam_PC 102600100 -> AtkParam_Pc 2600100, dummies 100-110). Hit 1 (102600001 ->
    2600001) is an area sphere around dummy 100, radius 1.6, with no HP or stamina damage (every
    atk*/atk*Correction damage channel 0) but NOT inert: it carries poise (atkSuperArmorCorrection
    100), guard (guardAtkRateCorrection 500), guard break 100, throw escape 100, knockback 0.8,
    dmgLevel 2 and atkObj 10 (a 'poise-carrying sphere'). The runtime has neither a sphere volume for
    player hits nor any effect for a zero-HP contact, so the stage-1 ruling records it as a gap that
    names those channels; never swept with the blade."""
    tables, _ = scan_gameparam(game_dir)
    tae = ME.PlayerTae.open(game_dir)
    motions, _, gaps = ME.weapon_motions(tables, tae, ME.equipment_row(tables, 350000, False, ME.NO_DISPLAY_BIT), [])
    heavy = [m for m in motions if m['logical_clip'] == 3300]
    assert [(m['hit'], m['judge'], m['behavior'], m['attack'], m['stamina']) for m in heavy] == \
        [(0, 100, 102600100, 2600100, 70)]
    assert heavy[0]['hit_windows'] == [[pytest.approx(28 / 30), pytest.approx(32 / 30)]]
    area, = [g for g in gaps if g['logical_clip'] == 3300]
    assert (area['hit'], area['judge'], area['behavior'], area['attack'], area['clip']) == (1, 1, 102600001, 2600001, 263300)
    assert area['window'] == [pytest.approx(33 / 30), pytest.approx(35 / 30)]
    assert area['form'] == 'poise-carrying sphere'
    assert area['channels'] == dict(poise_correction=100, guard_correction=500, guard_break_correction=100,
                                    throw_escape_correction=100, knockback=pytest.approx(.8), damage_level=2, atk_obj=10)
    assert area['reason'].startswith('area hit: poise-carrying sphere without HP or stamina damage')
    assert 'poise_correction 100' in area['reason'] and 'guard_correction 500' in area['reason']
    a = tables['AtkParam_Pc'].rows[2600001]
    assert (a['hit0_DmyPoly1'], a['hit0_DmyPoly2'], a['atkPhys'], a['atkPhysCorrection'], a['dmgLevel']) == (100, -1, 0, 0, 2)


# The unshipped area second hits per weapon (generator output): AtkParam_Pc row, form and the non-HP
# channels its gap names (KB gameplay_semantics 72).
AREA_HITS = {
    350000: (2600001, 'poise-carrying sphere', 100, .8), 355000: (2600001, 'poise-carrying sphere', 100, .8),
    751000: ({3200101, 3200301}, 'sphere without poise', 0, 1.), 852000: ({3500101, 3500301}, 'sphere without poise', 0, 1.),
}


def test_area_hit_channels_per_weapon(game_dir):
    tables, _ = scan_gameparam(game_dir)
    tae = ME.PlayerTae.open(game_dir)
    for wid, (attacks, form, poise, knockback) in AREA_HITS.items():
        _, _, gaps = ME.weapon_motions(tables, tae, _class_weapon(wid), [])
        area = [g for g in gaps if g.get('hit') == 1]
        assert area and {g['attack'] for g in area} == (attacks if isinstance(attacks, set) else {attacks}), wid
        for g in area:
            assert g['form'] == form and g['channels']['poise_correction'] == poise, wid
            assert g['channels']['knockback'] == pytest.approx(knockback) and g['channels']['guard_correction'] == 500
            assert (g['channels']['damage_level'], g['channels']['atk_obj']) == (2, 10)
            row = tables['AtkParam_Pc'].rows[g['attack']]
            assert not any(row[k] for k in ME.AREA_ZERO_FIELDS)


def test_halberd_heavy_two_hits(game_dir):
    """a38_4300 (4301/4310 import it): TAE1 (0,0,300) at frames 25-36, then (0,1,301) at 36-42 (the
    second AttackIndex is 1). Both are damaging blade hits on the same AtkParam_Pc shape (dummies
    100-120 radius 0.25 + 120 radius 0.3): two rows, hit 0 and hit 1, each with its own judge,
    behaviour, attack and window. Hit 1's BehaviorParam stamina is 0."""
    tables, _ = scan_gameparam(game_dir)
    tae = ME.PlayerTae.open(game_dir)
    for wid in (1100000, 1103000):
        motions, _, gaps = ME.weapon_motions(tables, tae, _class_weapon(wid), [])
        assert not gaps, wid
        for logical in (4300, 4301, 4310):
            rows = [m for m in motions if m['logical_clip'] == logical]
            assert [(m['hit'], m['judge'], m['behavior'], m['attack'], m['stamina']) for m in rows] == \
                [(0, 300, 103800300, 3800300, 90), (1, 301, 103800301, 3800301, 0)], (wid, logical)
            assert rows[0]['clip'] == rows[1]['clip'] == 380000 + logical
            assert rows[0]['hit_windows'] == [[pytest.approx(25 / 30), pytest.approx(36 / 30)]]
            assert rows[1]['hit_windows'] == [[pytest.approx(36 / 30), pytest.approx(42 / 30)]]
            assert (rows[0]['physical_correction'], rows[1]['physical_correction']) == (80, 115)
            assert (rows[0]['damage_level'], rows[1]['damage_level']) == (8, 3)
        # Every other clip stays single-hit.
        assert {m['logical_clip'] for m in motions if m['hit'] == 1} == {4300, 4301, 4310}
        # Hit 0 row directly precedes its hit 1 row (runtime lookups find hit 0 first).
        order = [(m['logical_clip'], m['hit']) for m in motions]
        for logical in (4300, 4301, 4310):
            assert order.index((logical, 1)) == order.index((logical, 0)) + 1


# The two-behaviour clips of every stage-1 class: (weapon, logical) -> 'blade' (two rows) or 'area'
# (hit 0 row + hit-1 gap). Generator output, data from c0000.anibnd + BehaviorParam_PC + AtkParam_Pc.
MULTI_HIT = {
    **{(w, c): 'area' for w in (350000,) for c in (3300, 3301, 3500, 4300, 4301, 4310, 4500)},
    **{(355000, c): 'area' for c in (3500, 4500)},
    **{(751000, c): 'area' for c in (3500, 4300, 4301, 4310, 4500)},
    **{(852000, c): 'area' for c in (3300, 3301, 3500, 4300, 4301, 4310, 4500)},
    **{(w, c): 'blade' for w in (1100000, 1103000) for c in (4300, 4301, 4310)},
}


def test_multi_hit_coverage_every_class_weapon(game_dir):
    """Generator output for every stage-1 melee weapon of CLASS_GROUPS (not only ENABLED_GROUPS):
    exactly the reviewed two-behaviour clips are split by hit, the Rapier's plunges stay 'no source
    clip' gaps (never substituted), every other logical clip has one hit-0 row."""
    tables, _ = scan_gameparam(game_dir)
    tae = ME.PlayerTae.open(game_dir)
    for group, weapons in WCS.CLASS_GROUPS.items():
        if group == ME.SHIELD_GROUP:
            continue
        for wid in weapons:
            motions, _, gaps = ME.weapon_motions(tables, tae, _class_weapon(wid), [])
            hits = {}
            for m in motions:
                hits.setdefault(m['logical_clip'], []).append(m['hit'])
            for (w, logical), kind in MULTI_HIT.items():
                if w == wid:
                    assert hits[logical] == ([0, 1] if kind == 'blade' else [0]), (wid, logical)
            # No clip outside MULTI_HIT gets a hit-1 row (or any hit index but 0).
            assert all(h == [0] for c, h in hits.items() if (wid, c) not in MULTI_HIT), wid
            area = {g['logical_clip'] for g in gaps if g.get('hit') == 1}
            assert area == {c for (w, c), kind in MULTI_HIT.items() if w == wid and kind == 'area'}, wid
            missing = {g['logical_clip'] for g in gaps if g['reason'] == 'no source clip'}
            assert missing == ({3800, 3801, 3810, 4800, 4801, 4810} if wid == 601000 else set()), wid
            assert set(hits) | missing == set(WCS.MOTION_ROW_CLIPS), wid


class _MultiTae:
    """resolved() of a new a38 weapon whose clip 4300 carries the given TAE1 events (others: one hit)."""
    def __init__(self, events):
        self.events = events

    def resolved(self, group, clip):
        motion = WCS.resolve_import(group * 10000 + clip)
        if clip == 4300:
            return motion, [_Event(1, s, e, 0, index, judge) for s, e, index, judge in self.events]
        if clip in (3100, 4100):
            return motion, [_Event(307, .2, .3, 0, 8, 410 if clip == 3100 else 420)]
        return motion, [_Event(1, .2, .3, 0, 0, 10)]


def _multi_tables(second):
    class T:
        def __init__(self, rows):
            self.rows = rows
    shape = dict(hitSourceType=0, hit0_DmyPoly1=100, hit0_DmyPoly2=120, hit0_Radius=.25, hit1_DmyPoly1=120,
                 hit1_DmyPoly2=-1, hit1_Radius=.3, hit2_DmyPoly1=-1, hit2_DmyPoly2=-1, hit2_Radius=0,
                 hit3_DmyPoly1=-1, hit3_DmyPoly2=-1, hit3_Radius=0)
    attack = dict(shape, atkStamCorrection=100, disableGuard=0, atkPhysCorrection=100, atkPhys=0, atkAttribute=0,
                  atkSuperArmorCorrection=100, dmgLevel=1, atkMag=0, atkFire=0, atkThun=0, atkMagCorrection=0,
                  atkFireCorrection=0, atkThunCorrection=0, atkStam=0, atkSuperArmor=0, guardAtkRate=0, throwFlag=0,
                  hitStopTime=0., guardAtkRateCorrection=100, guardBreakCorrection=100, atkThrowEscapeCorrection=100,
                  knockbackDist=1., atkObj=0, **{f'spEffectId{i}': 0 for i in range(5)})
    behavior = dict(variationId=7, refType=0, stamina=10, mp=0)
    rows = {judge: dict(behavior, behaviorJudgeId=judge, refId=500 + judge) for judge in (10, 11, 12, 410, 420)}
    return {'BehaviorParam_PC': T(rows),
            'AtkParam_Pc': T({500 + j: dict(attack, **(second if j in (11, 12) else {})) for j in (10, 11, 12, 410, 420)})}


def test_multi_hit_shapes_reviewed_only():
    """Synthetic TAE/params: the generator accepts exactly two judges in time order whose second hit is
    either the same damaging blade shape (two rows) or a reviewed area sphere without HP or stamina
    damage that carries only AREA_CHANNELS (gap naming them); anything else raises instead of becoming
    a silent gap."""
    weapon = dict(id=1100000, variation=7, motion=38, special=0)
    blade = [(.8, 1.2, 0, 10), (1.2, 1.4, 1, 11)]
    rows, _, gaps = ME.weapon_motions(_multi_tables({}), _MultiTae(blade), weapon, [])
    assert [(m['hit'], m['judge']) for m in rows if m['logical_clip'] == 4300] == [(0, 10), (1, 11)] and not gaps
    # Event order in the TAE does not decide the hit order; time does.
    rows, _, _ = ME.weapon_motions(_multi_tables({}), _MultiTae(blade[::-1]), weapon, [])
    assert [(m['hit'], m['judge']) for m in rows if m['logical_clip'] == 4300] == [(0, 10), (1, 11)]
    area = dict(hit0_DmyPoly2=-1, hit0_Radius=1.6, hit1_DmyPoly1=-1, hit1_Radius=0, atkPhysCorrection=0,
                atkStamCorrection=0, dmgLevel=2, atkSuperArmorCorrection=100, guardAtkRateCorrection=500)
    rows, _, gaps = ME.weapon_motions(_multi_tables(area), _MultiTae(blade), weapon, [])
    assert [(m['hit'], m['judge']) for m in rows if m['logical_clip'] == 4300] == [(0, 10)]
    assert [(g['logical_clip'], g['hit'], g['judge'], g['form']) for g in gaps] == [(4300, 1, 11, 'poise-carrying sphere')]
    _, _, gaps = ME.weapon_motions(_multi_tables(dict(area, atkSuperArmorCorrection=0)), _MultiTae(blade), weapon, [])
    assert [g['form'] for g in gaps] == ['sphere without poise']
    # A sphere with any HP, stamina, flat poise/guard, throw, hit-stop or SpEffect channel is unreviewed.
    for channel in ('atkPhysCorrection', 'atkMagCorrection', 'atkFire', 'atkStam', 'atkStamCorrection',
                    'atkSuperArmor', 'guardAtkRate', 'throwFlag', 'hitStopTime', 'spEffectId0'):
        with pytest.raises(ValueError, match='multi-hit'):
            ME.weapon_motions(_multi_tables(dict(area, **{channel: 50})), _MultiTae(blade), weapon, [])
    with pytest.raises(ValueError, match='multi-hit'):          # three behaviours
        ME.weapon_motions(_multi_tables({}), _MultiTae(blade + [(1.4, 1.5, 2, 12)]), weapon, [])
    with pytest.raises(ValueError, match='multi-hit'):          # overlapping windows
        ME.weapon_motions(_multi_tables({}), _MultiTae([(.8, 1.3, 0, 10), (1.2, 1.4, 1, 11)]), weapon, [])
    with pytest.raises(ValueError, match='multi-hit'):          # interleaved: hit 0 again after hit 1
        ME.weapon_motions(_multi_tables({}), _MultiTae(blade + [(1.5, 1.6, 0, 10)]), weapon, [])
    with pytest.raises(ValueError, match='multi-hit'):          # a different blade shape
        ME.weapon_motions(_multi_tables(dict(hit0_Radius=.5)), _MultiTae(blade), weapon, [])
    # Pre-stage-1 items keep the old rule: a multi-behaviour clip is an error, never a gap.
    with pytest.raises(ValueError):
        ME.weapon_motions(_multi_tables({}), _MultiTae(blade), dict(id=202000, variation=7, motion=23, special=53), [])


def test_class_kick_rows(game_dir):
    """Controller ruling 4: moveset_source::kick is keyed by clip, so every stage-1 class clip that is a
    body kick (no TAE1, TAE307 (0, 8, 410/420)) gets a row, and every weapon sharing the clip must
    agree on what the runtime reads from it (dummy, radius, window). The committed header keeps its four
    rows (a23 from the Broadsword's variation, a20 from the Bandit's Knife's). The Dagger plays a20_3100
    with its own BehaviorParam_PC 102000410, which names the same AtkParam_Pc 2000410: no separate row."""
    from dsconv.gameplay import player_moveset as PM
    tables, _ = scan_gameparam(game_dir)
    tae = ME.PlayerTae.open(game_dir)
    groups = tuple(g for g in WCS.CLASS_GROUPS if g != ME.SHIELD_GROUP)
    rows = PM.kick_rows(tables, tae, groups)
    clips = [r['clip'] for r in rows]
    # Pre-stage-1 order first (a23 then a20, the header's), then the other groups ascending.
    assert clips[:4] == [233100, 234100, 203100, 204100] and clips[4:] == sorted(clips[4:])
    expected = {g * 10000 + logical for g in groups if g not in (27, 28) for logical in (3100, 4100)}
    assert set(clips) == expected                               # a27/a28 3100/4100 are TAE1 attacks
    for r in rows:
        assert (r['dummy'], r['radius'], r['damage_level']) == (5, .5, 5)
        assert r['start'] == pytest.approx(13 / 30) and r['end'] == pytest.approx(17 / 30)
        assert r['knockback'] == pytest.approx(1.47)
        assert r['judge'] == (410 if r['clip'] % 10000 == 3100 else 420)
        assert set(r['weapons']) == set(WCS.class_weapons(r['clip'] // 10000))
    by_clip = {r['clip']: r for r in rows}
    assert by_clip[203100]['behavior'] == 102001410 and by_clip[203100]['attack'] == 2000410     # Bandit's Knife row
    assert by_clip[203100]['weapons'][100000] == (102000410, 2000410)                          # Dagger: same attack
    assert by_clip[233100]['behavior'] == 102301410                                             # Broadsword row
    assert by_clip[363100]['resolved'] == 383100                                                # spears import a38
    # The header rows: the four pre-stage-1 rows first, unchanged, then the enabled groups' rows (task 11).
    data = PM.extract(game_dir)
    header = [(k['clip'], k['behavior']) for k in data['kicks']]
    assert header[:4] == [(233100, 102301410), (234100, 102301420), (203100, 102001410), (204100, 102001420)]
    enabled = [g for g in WCS.ENABLED_GROUPS if g not in (20, 23, 28, ME.SHIELD_GROUP)]
    assert header[4:] == [(by_clip[g * 10000 + lg]['clip'], by_clip[g * 10000 + lg]['behavior'])
                          for g in enabled for lg in (3100, 4100) if g * 10000 + lg in by_clip]

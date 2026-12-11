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

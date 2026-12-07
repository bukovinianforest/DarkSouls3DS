"""Scoped ordinary-poison facts; original assets and disassembly remain local."""
from pathlib import Path
import argparse
import hashlib
import json
import struct
from .sources import Sources
from .native_damage import read_supported, SUPPORTED_SHA256
from .leveling import graph, f32
from .equipment_loadout import ARMOR, SUPPORTED_RINGS
from .npc_data import tae_attack_windows
from ..gameparam import scan_gameparam
from ..character import parse_tae_ds1


def extract(game_dir):
    from soulstruct.containers import Binder
    from ..player import PLAYER_EQUIPMENT
    src = Sources.open(Path(game_dir))
    _, _, raw = read_supported(src.path('DarkSoulsRemastered.exe'))
    src.path('param/GameParam/GameParam.parambnd.dcx')
    src.path('paramdef/paramdef.paramdefbnd.dcx')
    tables, _ = scan_gameparam(src.root)
    effect = tables['SpEffectParam'].rows[5251]
    expected = dict(effectEndurance=180.0, motionInterval=0.9272729754447937,
                    poizonAttackPower=45, changeHpPoint=9, changeHpRate=0.0,
                    stateInfo=2, spCategory=10004, disablePoison=0)
    if any(effect[k] != v for k, v in expected.items()):
        raise ValueError('unreviewed rat poison profile')
    npc = tables['NpcParam'].rows[120101]
    windows = tae_attack_windows(src, 'c1201', tables, npc['behaviorVariationId'])
    attacks = []
    for clip in range(3000, 3004):
        events = windows['attack_windows'][clip]
        if len(events) != 1 or events[0]['ref_type'] != 0 or clip not in windows['clips']:
            raise ValueError('rat poison requires one source TAE1 attack per supported clip')
        event = events[0]
        attack = tables['AtkParam_Npc'].rows[event['ref_id']]
        if attack['disableHitSpEffect'] or attack['isDisableNoDamage'] or attack['disableGuard'] or attack['isArrowAtk'] or \
                [attack[f'spEffectId{i}'] for i in range(5)] != [5251, 0, 0, 0, 0]:
            raise ValueError('rat attack no longer has the reviewed poison binding')
        attacks.append(dict(clip=clip, **event, effect=5251))
    goods = tables['EquipParamGoods'].rows[271]
    if (goods['goodsUseAnim'], goods['refCategory'], goods['refId'], goods['isConsume']) != (0, 1, 180, 1):
        raise ValueError('unreviewed moss goods binding')
    bullets = [tables['Bullet'].rows[i] for i in (180, 181)]
    if [(b['spEffectIDForShooter'], b['HitBulletID']) for b in bullets] != [(3060, 181), (3061, -1)]:
        raise ValueError('unreviewed moss shooter-effect chain')
    cure, clear = [tables['SpEffectParam'].rows[i] for i in (3060, 3061)]
    if cure['stateInfo'] != 10 or clear['stateInfo'] != 2 or clear['poizonAttackPower'] != -99999:
        raise ValueError('unreviewed moss cure/buildup effects')
    binder = Binder.from_path(src.path('chr/c0000.anibnd.dcx'))
    entry = next(e for e in binder.entries if e.name.replace('\\', '/').rsplit('/', 1)[-1] == 'a00.tae')
    tae = parse_tae_ds1(entry.data)
    commits = [e for e in tae[7500] if e.type == 65]
    if len(commits) != 1 or struct.unpack_from('<I', commits[0].params)[0] != 1:
        raise ValueError('moss requires one source TAE65 item commit')
    # Native 2dc2d0 kind0 -> graph110 at RES+0x88; +0.5 then truncation.
    natural = [int(f32(graph(tables['CalcCorrectGraph'].rows[110], i) + .5)) for i in range(100)]
    armor = []
    for ident in ARMOR:
        row = tables['EquipParamProtector'].rows[ident]
        # PlayerIns+2b0 returns -1 for a non-arrow hit with partsDmgType0;
        # received-damage keeps its initial parts multiplier1 in that case.
        if row['partsDmgType'] != 0:
            raise ValueError('supported armor needs a new poison hit-part policy')
        reinforce = tables['ReinforceParamProtector'].rows[row['reinforceTypeId']]
        armor.append(dict(id=ident, poison=f32(row['resistPoison'] * reinforce['resistPoisonRate'])))
    guards = []
    for ident, _, _ in PLAYER_EQUIPMENT:
        row = tables['EquipParamWeapon'].rows[ident]
        reinforce = tables['ReinforceParamWeapon'].rows[row['reinforceTypeId']]
        guards.append(dict(id=ident, poison=f32(row['poisonGuardResist'] * reinforce['poisonGuardResistRate'])))
    for ident in SUPPORTED_RINGS:
        accessory = tables['EquipParamAccessory'].rows[ident]
        ring = tables['SpEffectParam'].rows[accessory['refId']]
        if ring['registPoizonChangeRate'] != 1 or ring['disablePoison']:
            raise ValueError('supported ring needs a new poison policy')
    recovery = struct.unpack('<i', raw(0x1ac7c50, 4))[0]
    if recovery != 5:
        raise ValueError('unreviewed native tolerance recovery')
    if struct.unpack('<f', raw(0x16b2274, 4))[0] != 1.0 or \
            struct.unpack('<f', raw(0x16b2290, 4))[0] != -1.0:
        raise ValueError('unreviewed EnemyIns status scale or PlayerIns parts fallback')
    spans = [('resistance', 0x2dc2d0, 0x2dcba1), ('capacity_recompute', 0x31f580, 0x31f5e5),
             ('tolerance_recovery', 0x31dbf4, 0x31dc52), ('tolerance_set', 0x320fb0, 0x320ff7),
             ('guard_cut', 0x35f180, 0x35f358), ('effect_clock', 0x4081f0, 0x4082b3),
             ('effect_existing', 0x4069d0, 0x406a7e), ('effect_same_state', 0x408b10, 0x408b61),
             ('effect_replace_categories', 0x408bd0, 0x408c95), ('cure_dispatch', 0x405a60, 0x405ac7),
             ('tae_flag_dispatch', 0x33e390, 0x33e3dd), ('tae8_hurt_gate', 0x33e47b, 0x33e48f),
             ('attack_hurt_bypass_copy', 0x526ef2, 0x526f0f), ('hurt_admission', 0x325920, 0x325a4c),
             ('status_scale_dispatch', 0x2dcc90, 0x2dcd03), ('enemy_status_scale', 0x337ca0, 0x337ca9),
             ('player_parts_scale', 0x3600c0, 0x360186)]
    return dict(schema=1, exe_sha256=SUPPORTED_SHA256, effect=dict(id=5251, **expected),
                attacks=attacks, natural=natural, armor=armor, guards=guards, recovery=recovery,
                moss=dict(goods=271, clip=7500, commit=commits[0].start, cure=3060, clear=3061),
                native=[dict(name=n, rva=a, end_rva=b, sha256=hashlib.sha256(raw(a, b-a)).hexdigest()) for n, a, b in spans],
                admission=dict(hurt_flag=8, action_mask=16, bypass_field='isDisableNoDamage', bypass=0,
                               predicate_rva=0x325920, melee_caller_rva=0x31b4cd,
                               guarded_hit_offset=0x104, guard_break_clears_rva=0x3271e2,
                               effect_dispatch_rva=0x3278e0, status_apply_rva=0x321000),
                contact_scale=dict(enemy=1.0, parts=1.0, rat_is_arrow=0, supported_armor_parts_type=0),
                scope='ordinary rat poison5251; neutral supported armor/rings at current full durability; source hurt gate before effect dispatch and post-break guarded-hit cut',
                sources=src.manifest())


def header(data):
    def f(value):
        s = format(float(value), '.9g')
        return s + ('.0' if '.' not in s and 'e' not in s else '') + 'f'
    effect, moss = data['effect'], data['moss']
    lines = ['// Generated by dsconv.gameplay.player_status; source values must not be edited by hand.',
             '#pragma once', '#include <cstdint>', 'namespace ds::gameplay::status_source {',
             f'inline constexpr uint32_t kPoisonEffect={effect["id"]}, kMossGoods={moss["goods"]}, kMossClip={moss["clip"]};',
             f'inline constexpr int kPoisonPower={effect["poizonAttackPower"]}, kPoisonHp={effect["changeHpPoint"]}, kRecovery={data["recovery"]};',
             f'inline constexpr float kDuration={f(effect["effectEndurance"])}, kInterval={f(effect["motionInterval"])}, kMossCommit={f(moss["commit"])};',
             'inline constexpr uint16_t kNatural[] = {']
    for i in range(0, 100, 10):
        lines.append('    ' + ','.join(map(str, data['natural'][i:i+10])) + ',')
    lines += ['};', 'struct Resistance { uint32_t id; float value; };']
    for key, name in [('armor', 'kArmor'), ('guards', 'kGuard')]:
        lines.append(f'inline constexpr Resistance {name}[] = {{')
        lines.extend(f'    {{{r["id"]},{f(r["poison"])}}},' for r in data[key])
        lines.append('};')
    lines += ['inline constexpr uint32_t kPoisonAttacks[] = {' + ','.join(str(a['ref_id']) for a in data['attacks']) + '};',
              '} // namespace ds::gameplay::status_source', '']
    return '\n'.join(lines)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game', type=Path, required=True)
    parser.add_argument('--header', type=Path, required=True)
    parser.add_argument('--audit', type=Path, required=True)
    args = parser.parse_args()
    result = extract(args.game)
    args.header.write_text(header(result))
    args.audit.write_text(json.dumps(result, indent=2) + '\n')

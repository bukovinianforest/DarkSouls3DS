"""Finite right-weapon resin bindings from the owner's pinned DS1R install.

This exports numeric gameplay facts. Original scripts, FXR and executable bytes
remain local. The native witnesses describe the supported ordinary resin path,
not arbitrary spells, weapon upgrades or a general SpEffect interpreter.
"""
from pathlib import Path
import argparse
import hashlib
import json
import re
import struct
from .sources import Sources
from .native_damage import read_supported, SUPPORTED_SHA256
from ..gameparam import scan_gameparam
from ..character import parse_tae_ds1


def extract(game):
    from soulstruct.containers import Binder
    from ..player import PLAYER_EQUIPMENT
    src = Sources.open(Path(game))
    _, _, raw = read_supported(src.path('DarkSoulsRemastered.exe'))
    src.path('param/GameParam/GameParam.parambnd.dcx')
    src.path('paramdef/paramdef.paramdefbnd.dcx')
    tables, _ = scan_gameparam(src.root)
    rows = []
    for goods, effect, state, fire, lightning, fxr, sound in (
            (310, 3160, 62, 80, 0, 22723, 193),
            (311, 3170, 151, 0, 150, 22724, 195)):
        g = tables['EquipParamGoods'].rows[goods]
        e = tables['SpEffectParam'].rows[effect]
        v = tables['SpEffectVfxParam'].rows[state]
        expected_goods = dict(refId=effect, refCategory=2, goodsUseAnim=1,
                              isConsume=1, isEnhance=1, isDisableHand=1,
                              useLimitCategory=1, disable_offline=0)
        expected_effect = dict(effectEndurance=60.0, spCategory=10000,
                               wepParamChange=1, stateInfo=state, saveCategory=-1,
                               fireAttackPower=fire, thunderAttackPower=lightning,
                               physicsAttackPower=0, magicAttackPower=0,
                               replaceSpEffectId=-1, cycleOccurrenceSpEffectId=-1,
                               atkOccurrenceSpEffectId=-1, isExtendSpEffectLife=0,
                               useSpEffectEffect=1)
        expected_vfx = dict(midstSfxId=fxr, midstSeId=sound, midstDmyId=206,
                            initSfxId=-1, finishSfxId=-1, effectType=1)
        for actual, expected in ((g, expected_goods), (e, expected_effect), (v, expected_vfx)):
            if any(actual[k] != x for k, x in expected.items()):
                raise ValueError(f'unreviewed resin binding {goods}')
        for channel in ('physics', 'magic', 'fire', 'thunder'):
            if e[channel+'AttackPowerRate'] != 1 or e[channel+'AttackRate'] != 1:
                raise ValueError('resin needs an additional damage multiplier')
        rows.append(dict(goods=goods, effect=effect, state=state, duration=e['effectEndurance'],
                         fire=fire, lightning=lightning, fxr=fxr, sound=sound, dummy=206))
    weapons = []
    for ident, bone, _ in PLAYER_EQUIPMENT:
        r = tables['EquipParamWeapon'].rows[ident]
        if not r['isEnhance']:
            continue
        if bone != 'R_Weapon' or r['wepmotionCategory'] != 23 or not r['rightHandEquipable']:
            raise ValueError('new buffable weapon requires a reviewed action/attachment')
        weapons.append(ident)
    binder = Binder.from_path(src.path('chr/c0000.anibnd.dcx'))
    tae = parse_tae_ds1(next(e.data for e in binder.entries
                            if e.name.replace('\\', '/').endswith('/a00.tae')))
    commits = [e for e in tae[7530] if e.type == 65]
    if len(commits) != 1 or struct.unpack_from('<i', commits[0].params)[0] != 1:
        raise ValueError('resin requires exactly one source item commit')
    # Nonhumanoid guard data is separate from equipped humanoid shield/sword data.
    root = Path(__file__).resolve().parents[4]
    behaviors=[]
    for name in ('equipment_source_tables.h','critical_source_tables.h'):
        for a,b,c,d in re.findall(r'\{\s*(\d+),\s*(\d+),\s*(\d+),\s*(\d+),',
                                 (root/'src/gameplay/combat'/name).read_text()):
            ident=int(c)
            if not ident or ident not in tables['BehaviorParam_PC'].rows:continue
            row=tables['BehaviorParam_PC'].rows[ident]
            kick=name=='equipment_source_tables.h' and int(a) in (233100,234100)
            if (row['category'],row['refType'],row['refId'])!=(9 if kick else 1,0,int(d)):
                raise ValueError('unreviewed coating attack category')
            behaviors.append(dict(table=name,behavior=ident,attack=int(d),category=row['category'],coating=not kick))
    npc_ids = set()
    for path in (root/'src/gameplay').rglob('*tables.h'):
        npc_ids.update(int(x) for x in re.findall(
            r'\{\s*\d+,\s*(\d+),\s*\d+,\s*\d+,\s*\d+,\s*[\d.]+f,\s*\{', path.read_text()))
    guards = [dict(npc=i, fire=tables['NpcParam'].rows[i]['fireGuardCutRate'],
                   lightning=tables['NpcParam'].rows[i]['thunGuardCutRate']) for i in sorted(npc_ids)]
    if struct.unpack('<I', raw(0x133b5ac, 4))[0] != 4:
        raise ValueError('native resin use-limit mask changed')
    spans = [('item_policy', 0x2deae0, 0x2deff8),
             ('effect_item_admission', 0x404100, 0x4041d1),
             ('right_weapon_cleanup', 0x402340, 0x40238c),
             ('equipment_change_cleanup', 0x3572f2, 0x357444),
             ('effect_save_filter', 0x405080, 0x4050c6),
             ('effect_clock', 0x4081f0, 0x4082b3),
             ('effect_fire_add', 0x4090e0, 0x40910c),
             ('effect_lightning_add', 0x409120, 0x40914c),
             ('attack_effect_apply', 0x4045d0, 0x404a9f),
             ('post_motion_fire_add', 0x2d8870, 0x2d88a7),
             ('post_motion_lightning_add', 0x2d8a22, 0x2d8a78),
             ('vfx_state_lookup', 0x32e6f0, 0x32e764),
             ('vfx_right_bind', 0x32e838, 0x32e877),
             ('vfx_weapon_dummy', 0x3c3e03, 0x3c3e2d),
             ('owned_sound_mean_start_move_stop', 0x3c40fb, 0x3c41d3)]
    return dict(schema=1, exe_sha256=SUPPORTED_SHA256, clip=7530,
                commit=commits[0].start, items=rows, weapons=weapons, guards=guards,behaviors=behaviors,
                native=[dict(name=n, rva=a, end_rva=b,
                             sha256=hashlib.sha256(raw(a, b-a)).hexdigest()) for n, a, b in spans],
                scope='supported unreinforced right-hand swords; additive fire/lightning after weapon motion calculation; separate channel defense; saveCategory -1 is not serialized',
                sources=src.manifest())


def header(data):
    def f(x):
        s = format(float(x), '.9g')
        return s + ('.0' if '.' not in s and 'e' not in s else '') + 'f'
    lines = ['// Generated by dsconv.gameplay.weapon_coating; do not hand-edit source values.',
             '#pragma once', '#include <cstdint>', 'namespace ds::gameplay::coating_source {',
             f'inline constexpr uint32_t kClip={data["clip"]};',
             f'inline constexpr float kCommit={f(data["commit"])};',
             'struct Item {uint32_t goods,effect,state;float duration,fire,lightning;uint32_t fxr,sound,dummy;};',
             'inline constexpr Item kItems[]={']
    for r in data['items']:
        lines.append('    {'+','.join(str(r[k]) for k in ('goods', 'effect', 'state'))+','+
                     ','.join(f(r[k]) for k in ('duration', 'fire', 'lightning'))+','+
                     ','.join(str(r[k]) for k in ('fxr', 'sound', 'dummy'))+'},')
    lines += ['};', 'inline const Item* item(uint32_t goods){for(const auto& x:kItems)if(x.goods==goods)return &x;return nullptr;}',
              'inline constexpr uint32_t kWeapons[]={'+','.join(map(str, data['weapons']))+'};',
              'inline bool buffable(uint32_t id){for(uint32_t w:kWeapons)if(w==id)return true;return false;}',
              'struct Guard {uint32_t npc;float fire,lightning;};', 'inline constexpr Guard kGuards[]={']
    lines.extend('    {'+str(r['npc'])+','+f(r['fire'])+','+f(r['lightning'])+'},' for r in data['guards'])
    lines += ['};', 'inline const Guard* guard(uint32_t npc){for(const auto& x:kGuards)if(x.npc==npc)return &x;return nullptr;}',
              '} // namespace ds::gameplay::coating_source', '']
    return '\n'.join(lines)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--game', type=Path, required=True)
    p.add_argument('--header', type=Path, required=True)
    p.add_argument('--audit', type=Path, required=True)
    args = p.parse_args()
    data = extract(args.game)
    args.header.write_text(header(data))
    args.audit.write_text(json.dumps(data, indent=2)+'\n')

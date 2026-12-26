"""Finite right-weapon coatings (resins and the weapon-buff spells) from the owner's pinned DS1R install.

This exports numeric gameplay facts. Original scripts, FXR and executable bytes
remain local. The native witnesses describe the ordinary resin path; a spell puts the same kind of effect
(spCategory 10000, wepParamChange 1) on the weapon, scaled by its catalyst (bAdjustMagicAblity and
bAdjustFaithAblity). Not a general SpEffect interpreter.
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

# goods, SpEffect, SpEffectVfx state, magic, fire, lightning, FXR, sound
RESINS = ((310, 3160, 62, 0, 80, 0, 22723, 193), (311, 3170, 151, 0, 0, 150, 22724, 195), (313, 3190, 152, 0, 0, 0, 22726, 0))
# A resin whose blows build poison up instead of adding damage: goods -> the SpEffect the coated weapon's hit carries (ailments.COATING_POISON).
POISON = {313: 3191}
# Magic, SpEffect, SpEffectVfx state, magic, fire, lightning, FXR (no loop sound)
SPELLS = ((3100, 1000, 28, 80, 0, 0, 20278), (3110, 1010, 60, 110, 0, 0, 20279), (3120, 1020, 61, 140, 0, 0, 20284),
          (3400, 1060, 184, 0, 0, 0, 20209), (5900, 1070, 153, 0, 0, 180, 20255), (5910, 1080, 64, 180, 0, 0, 20257))


def coated_weapons(tables, equipment):
    """The supported right-hand weapons a coating sticks to: isEnhance of the base row, without the bows."""
    return [e['id'] for e in equipment
            if not e['left'] and tables['EquipParamWeapon'].rows[e['id']]['isEnhance']
            and tables['EquipParamWeapon'].rows[e['id']]['rightHandEquipable']]


def extract(game):
    from soulstruct.containers import Binder
    src = Sources.open(Path(game))
    _, _, raw = read_supported(src.path('DarkSoulsRemastered.exe'))
    src.path('param/GameParam/GameParam.parambnd.dcx')
    src.path('paramdef/paramdef.paramdefbnd.dcx')
    tables, _ = scan_gameparam(src.root)
    rows = []
    for goods, effect, state, magic, fire, lightning, fxr, sound in (*RESINS, *((*s, -1) for s in SPELLS)):
        spell = sound < 0
        g = tables['Magic' if spell else 'EquipParamGoods'].rows[goods]
        e = tables['SpEffectParam'].rows[effect]
        v = tables['SpEffectVfxParam'].rows[state]
        expected_goods = dict(refId=effect, refCategory=2, goodsUseAnim=1,
                              isConsume=1, isEnhance=1, isDisableHand=1,
                              useLimitCategory=1, disable_offline=0)
        if spell:
            expected_goods = dict(refId=effect, refCategory=2, useLimitCategory=1)
        expected_effect = dict(effectEndurance=60.0, spCategory=10000,
                               wepParamChange=1, stateInfo=state, saveCategory=-1,
                               fireAttackPower=fire, thunderAttackPower=lightning,
                               physicsAttackPower=0, magicAttackPower=magic,
                               bAdjustMagicAblity=int(spell and goods != 3400), bAdjustFaithAblity=int(spell and goods != 3400),
                               replaceSpEffectId=-1, cycleOccurrenceSpEffectId=-1,
                               atkOccurrenceSpEffectId=POISON.get(goods, -1), isExtendSpEffectLife=int(3000 <= goods < 4000),  # a ring extends a sorcery's life (not carried over)
                               useSpEffectEffect=1)
        expected_vfx = dict(midstSfxId=fxr, midstSeId=sound if goods not in POISON else -1, midstDmyId=206,
                            initSfxId=-1, finishSfxId=fxr if goods == 3400 else -1, effectType=1, isInvisibleWeapon=int(goods == 3400))
        for actual, expected in ((g, expected_goods), (e, expected_effect), (v, expected_vfx)):
            wrong = {k: actual[k] for k, x in expected.items() if actual[k] != x}
            if wrong:
                raise ValueError(f'unreviewed coating binding {goods}: {wrong}')
        for channel in ('physics', 'magic', 'fire', 'thunder'):
            if e[channel+'AttackPowerRate'] != 1 or e[channel+'AttackRate'] != 1:
                raise ValueError('resin needs an additional damage multiplier')
        rows.append(dict(goods=goods, effect=effect, state=state, duration=e['effectEndurance'], magic=magic,
                         fire=fire, lightning=lightning, fxr=fxr, sound=max(sound, 0), dummy=206, spell=spell,
                         hidden=bool(v['isInvisibleWeapon']), poison=POISON.get(goods, 0)))
    root = Path(__file__).resolve().parents[4]
    melee = json.loads((root/'data/gameplay/asylum/melee_equipment.json').read_text())
    weapons = coated_weapons(tables, melee['equipment'])
    binder = Binder.from_path(src.path('chr/c0000.anibnd.dcx'))
    tae = parse_tae_ds1(next(e.data for e in binder.entries
                            if e.name.replace('\\', '/').endswith('/a00.tae')))
    commits = [e for e in tae[7530] if e.type == 65]
    if len(commits) != 1 or struct.unpack_from('<i', commits[0].params)[0] != 1:
        raise ValueError('resin requires exactly one source item commit')
    # Nonhumanoid guard data is separate from equipped humanoid shield/sword data.
    # The attacks of the weapons a resin can coat: the right hand's blade behaviours
    # (category 1) take the coating, the kick (9) and the left hand (2) do not.
    motions = melee['player_motions']
    attacks = [('melee_equipment.json', r['behavior'], r['attack'],
                9 if r['logical_clip'] in (3100, 4100) else 2 if r['logical_clip'] >= 5000 else 1)
               for r in motions if r['weapon'] in weapons]
    attacks += [('critical_source_tables.h', int(c), int(d), 1) for a, b, c, d in re.findall(
        r'\{\s*(\d+),\s*(\d+),\s*(\d+),\s*(\d+),',
        (root/'src/gameplay/combat/critical_source_tables.h').read_text())
        if int(a) in weapons and int(c) in tables['BehaviorParam_PC'].rows]
    behaviors = []
    for name, ident, attack, category in attacks:
        row = tables['BehaviorParam_PC'].rows[ident]
        # A few weapons give their kick (3100/4100) or left-hand rows category 1; the runtime coats neither.
        if row['category'] not in (category, 1) or (row['refType'], row['refId']) != (0, attack):
            raise ValueError('unreviewed coating attack category')
        behaviors.append(dict(table=name, behavior=ident, attack=attack, category=category, coating=category == 1))
    # Every NPC with an elemental guard cut (an absent row cuts nothing).
    guards = [dict(npc=i, magic=r['magGuardCutRate'], fire=r['fireGuardCutRate'], lightning=r['thunGuardCutRate'])
              for i, r in sorted(tables['NpcParam'].rows.items())
              if r['magGuardCutRate'] or r['fireGuardCutRate'] or r['thunGuardCutRate']]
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
                scope='supported right-hand weapons with isEnhance; additive fire/lightning after weapon motion calculation; separate channel defense; saveCategory -1 is not serialized',
                sources=src.manifest())


def header(data):
    def f(x):
        s = format(float(x), '.9g')
        return s + ('.0' if '.' not in s and 'e' not in s else '') + 'f'
    lines = ['// Generated by dsconv.gameplay.weapon_coating; do not hand-edit source values.',
             '#pragma once', '#include <cstdint>', 'namespace ds::gameplay::coating_source {',
             f'inline constexpr uint32_t kClip={data["clip"]};',
             f'inline constexpr float kCommit={f(data["commit"])};',
             '// poison: a SpEffect of ailment_source that every blow of the coated weapon builds up on the enemy (Rotten Pine Resin).',
             '// goods: the resin, or the Magic id of a weapon-buff spell (spell: its attack grows with the catalyst).',
             '// sound 0: the effect has no loop sound. hidden: SpEffectVfxParam.isInvisibleWeapon, the weapon is not drawn.',
             'struct Item {uint32_t goods,effect,state;float duration,magic,fire,lightning;uint32_t fxr,sound,dummy;bool spell,hidden; uint32_t poison=0;};',
             'inline constexpr Item kItems[]={']
    for r in data['items']:
        lines.append('    {'+','.join(str(r[k]) for k in ('goods', 'effect', 'state'))+','+
                     ','.join(f(r[k]) for k in ('duration', 'magic', 'fire', 'lightning'))+','+
                     ','.join(str(r[k]) for k in ('fxr', 'sound', 'dummy'))+''.join(',true' if r[k] else ',false' for k in ('spell', 'hidden'))+(',%d' % r['poison'] if r['poison'] else '')+'},')
    lines += ['};', 'inline const Item* item(uint32_t goods){for(const auto& x:kItems)if(x.goods==goods)return &x;return nullptr;}',
              '// The coating a consumable of the inventory puts on: a resin, never a spell.',
              'inline const Item* resin(uint32_t goods){const auto* x=item(goods);return x && !x->spell?x:nullptr;}',
              'inline constexpr uint32_t kWeapons[]={'+','.join(map(str, data['weapons']))+'};',
              'inline bool buffable(uint32_t id){for(uint32_t w:kWeapons)if(w==id)return true;return false;}',
              '// NpcParam elemental guard cuts in percent, by row id; an NPC without a row cuts none.',
              'struct Guard {uint32_t npc;uint8_t magic,fire,lightning;};', 'inline constexpr Guard kGuards[]={']
    for r in data['guards']:
        if any(r[k] != int(r[k]) or not 0 <= r[k] <= 100 for k in ('magic', 'fire', 'lightning')):
            raise ValueError(f"NpcParam {r['npc']}: guard cut outside whole percents")
        lines.append(f"    {{{r['npc']},{int(r['magic'])},{int(r['fire'])},{int(r['lightning'])}}},")
    lines += ['};', 'inline const Guard* guard(uint32_t npc) {',
              '    unsigned lo=0,hi=sizeof(kGuards)/sizeof(kGuards[0]);',
              '    while(lo<hi) {', '        const unsigned mid=(lo+hi)/2;',
              '        if(kGuards[mid].npc==npc)return &kGuards[mid];',
              '        if(kGuards[mid].npc<npc)lo=mid+1; else hi=mid;', '    }', '    return nullptr;', '}',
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

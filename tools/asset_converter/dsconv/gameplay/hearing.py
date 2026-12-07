"""Pinned, partial hearing source contract. This does not enable a runtime adapter.

Reuse the existing native reader, PARAMDEF reader and TAE parser. The supported
numeric export deliberately excludes untraced action cadence and search policy.
"""
from pathlib import Path
import argparse
import hashlib
import json
import math
import struct

from ..character import parse_tae_ds1
from ..gameparam import load_paramdefs, scan_gameparam
from .native_damage import read_supported, SUPPORTED_SHA256
from .sources import Sources, binder_entry_name

TAE_TYPE = 229
CLIPS = (0, 1, 200, 201, 202, 203, 500, 700, 701, 702, 703,
         710, 711, 712, 713, 720, 721, 722, 723, 730, 731, 732, 733,
         2000, 7060, 7061, 7062)
THINK_IDS = (120100, 250000)
THINK_FIELDS = ('ear_dist', 'ear_soundcut_dist', 'ear_angX', 'ear_angY', 'SoundTargetForgetTime')
OPEN_CONTRACTS = (
    'TAE229 active interval dispatch cadence and manager simulation clock',
    'TargetSearchSys scheduling, target replacement and original Lua search admission',
    'Listener type/SpEffect overrides for concrete runtime actor states',
    'Generic angular geometry outside the reviewed 90/180 degree profiles',
    'Non-TAE229 producers, attack/contact noise and exact interruption ordering',
)
SPANS = (
    ('tae_dispatch', 0x33dba0, 0x33dbf1),
    ('tae229_case', 0x33de79, 0x33de86),
    ('tae229_handler', 0x341260, 0x3412a0),
    ('player_coefficient_call', 0x3138c85, 0x3138c96),
    ('producer_coefficients', 0x25b0100, 0x25b0110),
    ('producer_scale', 0x34037e7, 0x34037fc),
    ('producer_dispatch', 0x358c310, 0x358c33b),
    ('effect_coefficient', 0x402fb0, 0x403067),
    ('armor_rate', 0x622630, 0x622667),
    ('material_rate', 0x6226e0, 0x622721),
    ('param_material_name', 0x52f7c4, 0x52f7d2),
    ('param_material_slot', 0x52f846, 0x52f850),
    ('packet_constructor', 0x620e50, 0x620ecd),
    ('packet_tick', 0x620ee0, 0x620f01),
    ('packet_writer', 0x62c730, 0x62c7cd),
    ('receiver', 0x621230, 0x621405),
    ('receiver_geometry', 0x621410, 0x62195b),
    ('knowledge_set', 0x617fa0, 0x617fad),
    ('knowledge_clear', 0x617fc0, 0x617fcc),
    ('forget_conversion', 0x52c260, 0x52c281),
    ('knowledge_life_set', 0x6168d0, 0x6168e3),
    ('knowledge_life_reset', 0x6168f0, 0x6168fc),
    ('knowledge_expiry', 0x616920, 0x616997),
    ('heard_knowledge_store', 0x61ef70, 0x61f148),
)


def native_source(path):
    _, _, raw = read_supported(path)
    def f(rva):
        return struct.unpack('<f', raw(rva, 4))[0]
    index = raw(0x33e140 + TAE_TYPE, 1)[0]
    case = struct.unpack('<I', raw(0x33e080 + index*4, 4))[0]
    virtual = struct.unpack('<Q', raw(0x13218d8 + 0x418, 8))[0]
    if case != 0x33de79 or virtual != 0x140359e10:
        raise ValueError('unreviewed hearing TAE229 dispatch')
    types = [dict(id=i, base_range=r, life=t)
             for i, r, t in struct.iter_unpack('<Iff', raw(0x1acde40, 120))]
    if [r['id'] for r in types] != [0, 1, 2, 3, 4, 5, 7, 8, 9, 10]:
        raise ValueError('unreviewed hearing type table')
    constants = dict(ear_divisor=f(0x12ae314), radians_per_degree=f(0x16b225c),
                     half_pi=f(0x16b2278), pi=f(0x16b2280),
                     range_decay_per_manager_tick=f(0x1308b18),
                     forget_frame_multiplier=f(0x12d8ff0),
                     effect_percent=f(0x12d84fc), armor_rate=f(0x12bddc8))
    if constants['ear_divisor'] != 100 or constants['range_decay_per_manager_tick'] != 0.9900000095367432:
        raise ValueError('unreviewed hearing units or decay')
    # Source switch has 41 entries for defenseMaterial 50..90; other values return 1.
    cases = raw(0x622670, 41)
    armor_materials = [50+i for i, v in enumerate(cases) if v == 0]
    return dict(executable_sha256=SUPPORTED_SHA256, tae_type=TAE_TYPE,
                handler_rva=0x341260, player_virtual_offset=0x418,
                constants=constants, types=types, armor_materials=armor_materials,
                native=[dict(name=n, rva=a, end_rva=b, sha256=hashlib.sha256(raw(a, b-a)).hexdigest())
                        for n, a, b in SPANS])


def _byte_field(definition, key, expected):
    offset = 0
    for name, field in definition.fields.items():
        if field.bit_count is not None and field.bit_count > 0:
            break
        if name == key:
            if offset != expected:
                raise ValueError(f'unreviewed hearing field offset: {key}')
            return
        offset += field.size
    raise ValueError(f'unreviewed hearing field: {key}')


def events(tae, types):
    rows = []
    known = {row['id'] for row in types}
    for clip in CLIPS:
        if clip not in tae:
            raise ValueError(f'missing hearing source clip: {clip}')
        values = []
        for index, event in enumerate(tae[clip]):
            if event.type != TAE_TYPE:
                continue
            if len(event.params) < 4 or not (math.isfinite(event.start) and math.isfinite(event.end)) or event.start < 0 or event.end <= event.start:
                raise ValueError(f'invalid hearing event in clip: {clip}')
            stimulus = struct.unpack_from('<i', event.params)[0]
            if stimulus not in known:
                raise ValueError(f'unreviewed hearing stimulus: {stimulus}')
            values.append(dict(event_index=index, start=event.start, end=event.end, stimulus=stimulus))
        rows.append(dict(clip=clip, events=values))
    return rows


def extract(game):
    from soulstruct.containers import Binder
    src = Sources.open(game)
    native = native_source(src.path('DarkSoulsRemastered.exe'))
    src.path('paramdef/paramdef.paramdefbnd.dcx')
    src.path('param/GameParam/GameParam.parambnd.dcx')
    definitions = load_paramdefs(src.root)
    for definition, fields in (
        ('NPC_THINK_PARAM_ST', dict(zip(THINK_FIELDS, (0x32, 0x34, 0x53, 0x54, 0x46)))),
        ('SP_EFFECT_PARAM_ST', {'hearingSearchEnemyCut':0x100, 'stateInfo':0x156}),
        ('EQUIP_PARAM_PROTECTOR_ST', {'defenseMaterial':0xd3}),
        ('HIT_MTRL_PARAM_ST', {'aiVolumeRate':0}),
    ):
        for field, offset in fields.items():
            _byte_field(definitions[definition], field, offset)
    tables, _ = scan_gameparam(src.root)
    profiles = [dict(think=i, **{k:tables['NpcThinkParam'].rows[i][k] for k in THINK_FIELDS})
                for i in THINK_IDS]
    if any(p['ear_angX'] != 90 or p['ear_angY'] != 180 for p in profiles):
        raise ValueError('unreviewed hearing angular profile')
    bind = Binder.from_path(src.path('chr/c0000.anibnd.dcx'))
    matches = [e for e in bind.entries if binder_entry_name(e) == 'a00.tae']
    if len(matches) != 1:
        raise ValueError('hearing a00 TAE must be unique')
    tae_data = bytes(matches[0].data)
    actions = events(parse_tae_ds1(tae_data), native['types'])
    materials = [dict(id=i, ai_volume_rate=r['aiVolumeRate'])
                 for i, r in sorted(tables['HitMtrlParam'].rows.items())]
    return dict(schema=1, status='PARTIAL_SOURCE_CONTRACT_RUNTIME_NOT_ADMITTED',
                native=native, profiles=profiles, materials=materials,
                tae_entry='a00.tae', tae_sha256=hashlib.sha256(tae_data).hexdigest(),
                actions=actions, open=list(OPEN_CONTRACTS), sources=src.manifest())


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('game', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    data = extract(args.game)
    args.output.write_text(json.dumps(data, indent=2)+'\n')
    print(data['status'], len(data['actions']), 'source clips')

"""Supported Asylum bonfire actions, extracted from t181000/t181001 and English FMG.

This is an adapter for two existing actions, not a general ESD interpreter.
The native OfferHumanity/refill implementation is outside the talk script.
"""
from pathlib import Path
import argparse
import hashlib
import json
import struct
from .sources import Sources, fmg_tables
from .dialogue_data import load_talk_scripts
from .event_data import load_script


def event_common(src):
    """Version-bound facts from the original Lua 5.0 chunk, not a replacement script.

    tests/original_ai/bonfire_lua_probe.cpp executes these exact original chunks
    with a recording proxy. Unknown source revisions fail closed for review.
    """
    from soulstruct.containers import Binder
    expected = {0: 'fc398d6ba358c4e8bef38c6c8002a9861fc8582371e7b70684d60ef57b7cfd37',
                1: '88ccaf0039dbdeb5a8089bff1e2a507274cff40f97c3bbb2ec5fc0efb55ca51e'}
    entries = {e.entry_id: e for e in Binder.from_path(src.path('script/eventCommon.luabnd.dcx')).entries}
    for entry, digest in expected.items():
        if entry not in entries or hashlib.sha256(bytes(entries[entry].data)).hexdigest() != digest:
            raise ValueError('unreviewed original eventCommon Lua chunk')
    from ..character import parse_tae_ds1
    binder = Binder.from_path(src.path('chr/c0000.anibnd.dcx'))
    tae = bytes(next(e for e in binder.entries if e.path.replace('\\', '/').endswith('/a00.tae')).data)
    messages = [e for e in parse_tae_ds1(tae)[7699]
                if e.type == 231 and len(e.params) >= 4 and struct.unpack_from('<i', e.params)[0] == 10]
    if len(messages) != 1 or abs(messages[0].start - 110 / 30) > 1e-6:
        raise ValueError('Kindle TAE231 request timing changed')
    return dict(source='eventCommon/global_event Lua_BonfireInjectAnim + a00 TAE7699 event231',
                chunk_sha256=expected, animation=7699, seated=7701, leave=7702,
                request=10, commit_time=messages[0].start, confidence='VERIFIED',
                callback='OnEvent_BonfireLvUp -> Util_RequestLevelUp',
                note='Source resets randomAnimOffset to 0 on Kindle. Other seated variants and FootIK are not emulated.')


def extract(game):
    src = Sources.open(game)
    scripts = load_talk_scripts(src, 'm18_01_00_00')
    script = scripts[181000]
    if script.esp != scripts[181001].esp.replace('181001', '181000'):
        raise ValueError('Asylum bonfires no longer share the same actions')
    menu = {c.args['menu_index']: c.args for c in script.states[4].enter if c.name == 'AddTalkListData'}
    for index, text in ((8, 15000170), (11, 15000270)):
        if menu[index] != dict(menu_index=index, menu_text_id=text, required_flag=11810000):
            raise ValueError('Asylum source bonfire menu gate changed')
    required = {32: ('GetPlayerChrType() == 8', 'GetStatus(10) <= 1',
                     'CompareBonfireLevel(0, 4) == 1',
                     'CompareBonfireLevel(0, 2) == 1 and GetFlagState(257) == 0'),
                51: ('GetFlagState(751) == 1', 'GetPlayerChrType() == 0', 'GetStatus(10) <= 1')}
    for state, conditions in required.items():
        actual = {t.condition for t in script.states[state].transitions}
        if not set(conditions) <= actual:
            raise ValueError(f'bonfire source preconditions changed in state {state}')
    # Stat 10 / ChangePlayerStats(10,1,1), not consumption of goods 500/501.
    if not any(c.name == 'ChangePlayerStats' and c.args == dict(unk1=10, unk2=1, unk3=1)
               for c in script.states[54].enter):
        raise ValueError('Reverse Hollowing no longer uses the expected resource command')
    texts, _ = fmg_tables(src)
    common=load_script(src,'event/common.emevd.dcx','common')
    calls=common.events[763].calls
    force=[c.args for c in calls if c.name=='ForceAnimation']
    waits=[float(c.args['seconds']) for c in calls if c.name=='Wait']
    if force!=[dict(entity='PLAYER',animation_id=7697),dict(entity='PLAYER',animation_id=7701,loop=True)] or len(waits)!=2:
        raise ValueError('common event 763 ritual sequence changed')
    if waits[0]!=3.5 or abs(waits[1]-2.8)>1e-6:
        raise ValueError('common event 763 ritual timing changed')
    ids = (15000170, 15000270, 10010730, 10010731, 10010732,
           10010741, 10010722, 10010723, 10010724, 10010725, 10010736)
    kindle = event_common(src)
    return dict(sources=src.manifest(), talk=181000, completion_gate=11810000,
                rite_flag=257, curse_flag=751, max_level=4, normal_max_level=2,
                text={str(i): texts['Event_text'][i] for i in ids},
                reverse_ritual=dict(source='common EMEVD763 + t181000 states66/54',
                    animation=force[0]['animation_id'],seated=force[1]['animation_id'],
                    commit_time=waits[0],seated_time=sum(waits),confidence='VERIFIED'),
                kindle_ritual=kindle,
                policy=dict(humanity_cost=1, charges_per_level=5, label='INFERRED',
                    note='Explicit port rule: one counter Humanity and five charges per level. Reverse cost follows ChangePlayerStats; native Kindle/refill implementation has not been recovered.'))


def header(data):
    lines=['// Generated by dsconv.gameplay.bonfire_actions. See data/gameplay/asylum/bonfire_actions.json.',
           '#pragma once', '#include <cstdint>', 'namespace ds::gameplay::bonfire_source {',
           f'constexpr uint32_t kMenuGate={data["completion_gate"]}, kRiteFlag={data["rite_flag"]}, kCurseFlag={data["curse_flag"]};',
           f'constexpr uint8_t kMaxLevel={data["max_level"]}, kNormalMaxLevel={data["normal_max_level"]};',
           f'constexpr uint32_t kReverseClip={data["reverse_ritual"]["animation"]}, kSeatedClip={data["reverse_ritual"]["seated"]};',
           f'constexpr float kReverseCommit={data["reverse_ritual"]["commit_time"]:.9f}f, kReverseSeated={data["reverse_ritual"]["seated_time"]:.9f}f;',
           f'constexpr uint32_t kKindleClip={data["kindle_ritual"]["animation"]}, kLeaveClip={data["kindle_ritual"]["leave"]};',
           f'constexpr float kKindleCommit={data["kindle_ritual"]["commit_time"]:.9f}f;',
           '// Isolated port rule: native Kindle/refill implementation is not in the talk ESD.',
           f'constexpr uint8_t kHumanityCost={data["policy"]["humanity_cost"]}, kChargesPerLevel={data["policy"]["charges_per_level"]};',
           'struct Text { uint32_t id; const char* text; };', 'constexpr Text kText[] = {']
    for key, value in data['text'].items():
        lines.append(f'    {{{key},{json.dumps(value, ensure_ascii=True)}}},')
    lines += ['};', 'inline const char* text(uint32_t id) { for(const auto& t:kText)if(t.id==id)return t.text; return ""; }',
              '} // namespace ds::gameplay::bonfire_source', '']
    return '\n'.join(lines)


def main():
    ap=argparse.ArgumentParser()
    ap.add_argument('--game-dir',type=Path,required=True)
    ap.add_argument('--out',type=Path,default=Path('data/gameplay/asylum/bonfire_actions.json'))
    ap.add_argument('--header',type=Path,default=Path('src/gameplay/progression/bonfire_source_tables.h'))
    args=ap.parse_args(); data=extract(args.game_dir)
    args.out.write_text(json.dumps(data,sort_keys=True,indent=2)+'\n')
    args.header.write_text(header(data))


if __name__ == '__main__': main()

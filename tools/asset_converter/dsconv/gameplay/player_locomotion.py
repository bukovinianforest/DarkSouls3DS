"""Finite MoveParam locomotion for the existing Knight controls (no new moveset)."""
from pathlib import Path
from .native_damage import extract as native
from ..gameparam import scan_gameparam

DEEP_WATER = 10
WALK_ONLY = 20
BASE_CLIPS = tuple(range(200,204))+tuple(range(300,304))+tuple(range(310,314))+tuple(range(500,504))+tuple(range(550,554))+tuple(range(560,564))+(510,760,770)
REQUIRED_CLIPS = BASE_CLIPS+tuple(100000+i for i in BASE_CLIPS)


def extract(game_root: Path):
    facts=native(game_root/'DarkSoulsRemastered.exe')['resources']
    tables,_=scan_gameparam(game_root)
    families=[]
    rows=facts['movement']['class_rows'][1:]
    # Deep water (SpEffectParam.moveType 4) is classes 11-14, rows 40-55, a disguise (moveType 3) rows 20-35:
    # DarkSoulsRemastered.exe 0x403710, 0x35792A, 0x381F10.
    for weight,row in [*enumerate(rows,1),*((DEEP_WATER+w,40+r) for w,r in enumerate(rows,1)),
                       *((WALK_ONLY+w,20+r) for w,r in enumerate(rows,1))]:
        p=tables['MoveParam'].rows[row]
        families.append(dict(weight=weight,row=row,walk=[p['walk'+d] for d in 'FBLR'],
                             dash=[p['dash'+d] for d in 'FBLR'],sprint=p['superDash']))
    required=sorted({c+stance for f in families for c in f['walk']+f['dash']+[f['sprint']] if c>=0 for stance in (0,100000)})
    if required!=sorted(REQUIRED_CLIPS):raise ValueError('reviewed MoveParam locomotion dependencies changed')
    return dict(families=families,resources=facts)


def header(facts):
    movement=facts['resources']['movement'];stamina=facts['resources']['stamina']
    lines=['// Generated from original MoveParam and pinned native_resources. Do not edit.',
           '#pragma once','#include <cstdint>','namespace ds::gameplay::locomotion_source {',
           '// weight: the class of the load, plus kDeepWater while wading, plus kWalkOnly in a disguise. -1: no such movement.',
           'constexpr unsigned kDeepWater=10,kWalkOnly=20;',
           'struct Family { unsigned weight,row; int walk[4],dash[4],sprint; };','constexpr Family kFamilies[]={']
    for f in facts['families']:
        values=lambda x:','.join(str(v) for v in x)
        lines.append('    {%d,%d,{%s},{%s},%d},'%(f['weight'],f['row'],values(f['walk']),values(f['dash']),f['sprint']))
    lines+=['};',f"constexpr float kDashThreshold={movement['dash_threshold']:.9f}f;",
            f"constexpr float kDashHysteresis={movement['dash_hysteresis']:.9f}f;",
            f"constexpr float kSprintInterval={stamina['locomotion_interval']:.9f}f;",
            'constexpr uint32_t kRequiredClips[]={'+','.join(str(v) for v in REQUIRED_CLIPS)+'};',
            'inline bool additionalClip(uint32_t id) {',
            '    const auto local=id%100000u;',
            '    if((local>=200 && local<=203) || local==500)return false;',
            '    for(auto clip:kRequiredClips)if(id==clip)return true;',
            '    return false;','}','} // namespace ds::gameplay::locomotion_source','']
    return '\n'.join(lines)

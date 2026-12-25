"""The finite Knight gait family, not every unused source animation."""
import os,struct
from pathlib import Path
import numpy as np
import pytest
from dsconv import formats as F
from dsconv.player import PLAYER_ANIMS,PLAYER_ANIBNDS
from dsconv.character import _anim_id,_root_motion,parse_tae_ds1
from dsconv.gameplay.player_locomotion import REQUIRED_CLIPS,extract,header
ROOT=Path(__file__).resolve().parents[2]

@pytest.fixture(scope='module')
def game():
    root=Path(os.environ.get('DSR_GAME_DIR',ROOT/'content/Dark Souls Remastered'))
    if not (root/'DarkSoulsRemastered.exe').exists():pytest.skip('private source not supplied')
    return root

def test_source_moveparam_contract(game):
    facts=extract(game)
    assert set(REQUIRED_CLIPS)<=set(PLAYER_ANIMS)
    assert len(REQUIRED_CLIPS)==54 and len(set(REQUIRED_CLIPS))==54
    assert [f['sprint']for f in facts['families']]==[510,760,770,-1,550,560,560,-1]+[-1]*4
    assert all(f['dash']==[-1]*4 for f in facts['families'][4:])   # no run in deep water nor in a disguise
    assert facts['resources']['movement']['dash_threshold']==pytest.approx(.97)
    assert facts['resources']['movement']['dash_hysteresis']==pytest.approx(.01)
    assert 'active MoveParam.superDash' in facts['resources']['stamina']['locomotion_debit_scope']
    assert header(facts)==(ROOT/'src/gameplay/character/locomotion_source_tables.h').read_text()

def test_exported_gaits_match_original(game):
    source=os.environ.get('DS_LOCOMOTION_CONVERTED')
    if not source:pytest.skip('pass the focused conversion DSA in DS_LOCOMOTION_CONVERTED')
    from soulstruct.containers import Binder
    from soulstruct.havok.fromsoft.darksouls1r import AnimationHKX
    entries={};taes={}
    for name in PLAYER_ANIBNDS:
        for e in Binder.from_path(game/'chr'/name).entries:
            n=e.name.replace('\\','/').rsplit('/',1)[-1].lower()
            if n.endswith('.hkx'):entries[_anim_id(n)]=e
            if n in ('a00.tae','a10.tae'):taes[int(n[1:-4])]=parse_tae_ds1(e.data)
    c=F.read_container(Path(source).read_bytes(),F.CHAR_MAGIC,F.CHAR_VERSION)
    anims=c.section('ANIM',F.CHAR_ANIM);events=c.section('EVNT',F.TAE_EVENT);rmix=c.section('RMIX',F.CHAR_ROOT_MOTION);motion=c.section('RMOT',F.ROOT_MOTION_SAMPLE)
    # This file contains only the44 new clips. Existing clips are kept byte-for-byte
    # by animation_patch; the final combined asset is separately exercised on HOST.
    for i,a in enumerate(anims):
        ident=a[0];assert ident in REQUIRED_CLIPS
        hkx=entries[ident].to_binary_file(AnimationHKX).animation_container
        original=hkx if hkx.is_interleaved else hkx.to_interleaved_container()
        assert a[1]==len(original.interleaved_data)
        assert a[4]==pytest.approx(hkx.hkx_animation.duration,abs=1e-6)
        assert a[2]==F.ANIM_LOOPING|F.ANIM_ROOT_LOCKED
        first,count=rmix[i]
        assert np.asarray(motion[first:first+count])==pytest.approx(_root_motion(hkx),abs=1e-6)
        expected=taes[ident//10000][ident%10000]
        assert a[8]==len(expected)
        for exported,raw in zip(events[a[7]:a[7]+a[8]],expected):
            assert exported[0]==raw.type
            assert exported[1:3]==pytest.approx((raw.start,raw.end),abs=1e-7)
            assert exported[3]==len(raw.params)
            assert exported[5]==raw.params[:16].ljust(16,b'\0')
        movement=[e for e in expected if e.type==229]
        # Source a10_0550..0553 deliberately tags movement1, although
        # MoveParam5 calls this family dash. Preserve that source exception.
        kind=1 if 100550<=ident<=100553 else 3 if ident%100000 in (510,760,770) else 2 if ident%100000>=500 else 1
        assert any(struct.unpack_from('<i',e.params)[0]==kind for e in movement)

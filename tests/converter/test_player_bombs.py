from pathlib import Path
from dsconv.gameplay.player_bombs import extract, header, REQUIRED_CLIPS, REQUIRED_DUMMIES
from dsconv.player import PLAYER_ANIMS
from dsconv import formats as F
import os

def test_source_bindings(game_dir):
    facts=extract(game_dir)
    generated=Path(__file__).resolve().parents[2]/"src/gameplay/character/bomb_source_tables.h"
    assert header(facts)==generated.read_text()
    assert set(REQUIRED_CLIPS)<=set(PLAYER_ANIMS)
    assert facts["cue"]==1.1666666269302368 and facts["dummy"]==17
    assert [(r["goods"],r["attack"],r["fire"]) for r in facts["items"]]==[(292,1052,180),(297,1054,250),(294,0,0),(293,0,0),(296,0,0),(290,1050,0),(291,1051,0)]
    assert [(s["clip"],s["dummy"]) for s in facts["styles"]]==[(7550,17),(7540,1)]
    knives=facts["items"][5:7]
    assert [(k["physical"],k["attribute"],k["child"],k["style"],k["range"],k["homing"]) for k in knives]==[(100,3,0,1,7.0,10),(60,3,0,1,7.0,10)]
    skull=facts["items"][2]
    assert (skull["style"],skull["lure"],skull["child"],skull["lifetime"])==(1,5.0,121,4.0)

def test_bounded_asset_append():
    import pytest
    if not os.environ.get("DS_BOMB_BASE") or not os.environ.get("DS_BOMB_RESULT"):pytest.skip("private converted pair required")
    old=F.read_container(Path(os.environ["DS_BOMB_BASE"]).read_bytes(),F.CHAR_MAGIC,F.CHAR_VERSION)
    new=F.read_container(Path(os.environ["DS_BOMB_RESULT"]).read_bytes(),F.CHAR_MAGIC,F.CHAR_VERSION)
    for tag in old.sections:
        if tag not in ("ANIM","KEYS","EVNT","RMIX","RMOT","DMY1"):assert old.section(tag)==new.section(tag)
        else:assert new.section(tag)[0].startswith(old.section(tag)[0])
    assert len(new.section("ANIM",F.CHAR_ANIM))==len(old.section("ANIM",F.CHAR_ANIM))+1
    a=new.section("ANIM",F.CHAR_ANIM)[-1];assert a[0]==7550
    assert {r[0]for r in new.section("DMY1",F.CHAR_DUMMY)}-{r[0]for r in old.section("DMY1",F.CHAR_DUMMY)}==set(REQUIRED_DUMMIES)
    tracks=new.section("INFO",F.CHAR_INFO)[0][2];keys=new.section("KEYS")[0];stride=tracks*F.ANIM_KEY.size
    assert any(keys[a[6]+k*stride:a[6]+(k+1)*stride]!=keys[a[6]:a[6]+stride] for k in range(1,a[1]))

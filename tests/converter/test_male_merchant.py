from pathlib import Path
import pytest
from dsconv.gameplay import male_merchant as M
from dsconv.gameplay.oscar_dialogue import HEADER
from dsconv.dialogue_voice import voice_ids


@pytest.fixture(scope='module')
def source(game_dir,tmp_path_factory):
    out=tmp_path_factory.mktemp('male-merchant')
    return M.extract(game_dir,out),out


def test_source_profile_and_exact_generated_header(source):
    data,_=source
    assert (data['actor']['entity'],data['actor']['npc_param'],data['actor']['think_param'])==(6230,251001,251000)
    assert data['actor']['position_runtime']==[-38.02,-19.8,66.5]
    assert len(data['shop'])==34 and 1109 not in [r['row'] for r in data['shop']]
    assert data['shop'][0]==dict(row=1100,item=106,category=3,price=100,quantity=1,flag=11017020,maximum=1)
    assert sum(r['category']==1 for r in data['shop'])==4
    assert {r['quantity'] for r in data['shop']}=={-1,1}
    root=Path(__file__).resolve().parents[2]
    assert (root/'src/gameplay/progression/male_merchant_source_tables.h').read_text()==M.header(data)


def test_ordered_branches_completion_and_stock_isolation(source):
    data,_=source
    assert [r['state'] for r in data['greeting']]==[38,43,41,15,29]
    assert [r['state'] for r in data['talk']]==[73,57,55,35,16,71,59]
    endings={r['state']:r for r in data['endings']}
    assert endings[43]['flags']==[(71010072,1),(11016100,1)]
    assert endings[57]['flags']==[(71010086,1),(11016101,1)]
    assert not endings[29]['close'] and endings[31]['close']
    keys={0x6f000000+r['row']*8+i for r in data['shop'] for i in range(8)}
    female={0x6f000000+r*8+i for r in range(1200,1221) for i in range(8)}
    assert len(keys)==34*8 and not keys.intersection(female)


def test_text_shards_and_all_source_voices(source):
    data,out=source
    assert len(data['talk_banks'])==25
    shards=[(out/f'merchant-talk-{i}.odlg').read_bytes() for i in range(2)]
    assert [HEADER.unpack_from(b)[2] for b in shards]==[64,10]
    assert len(set(voice_ids(shards[0]))|set(voice_ids(shards[1])))==72
    items=(out/'merchant-items.odlg').read_bytes()
    assert HEADER.unpack_from(items)[2]==34 and voice_ids(items)==[]


def test_changed_program_refuses_export(game_dir,tmp_path,monkeypatch):
    monkeypatch.setattr(M,'ESP_SHA256','0'*64)
    with pytest.raises(ValueError,match='program changed'):M.extract(game_dir,tmp_path)

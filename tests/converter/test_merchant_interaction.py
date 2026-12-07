from pathlib import Path
from types import SimpleNamespace
import pytest
from dsconv.gameplay import merchant_interaction as M


def test_source_range_profiles_and_generated_contract(game_dir):
    data=M.extract(game_dir)
    male,female=data['profiles']
    assert [male[k] for k in ('start','speech','menu','shop')]==[2,5,3,3]
    assert [female[k] for k in ('start','speech','menu','shop')]==[3,5,5,3]
    assert all(r['start_metric']==45 and r['stop_metric']==120 for r in data['profiles'])
    assert data['native']['metric_scale']==57.295780181884766
    root=Path(__file__).resolve().parents[2]
    assert (root/'src/gameplay/progression/talk_geometry_source.h').read_text()==M.header(data)


def test_changed_native_witness_refuses_export(game_dir,monkeypatch):
    first=M.WITNESSES[0]
    monkeypatch.setattr(M,'WITNESSES',((first[0],first[1],first[2],'0'*64),))
    with pytest.raises(ValueError,match='unreviewed merchant query witness'):
        M.native_source(game_dir/'DarkSoulsRemastered.exe')


def test_different_or_missing_stage_guard_is_not_silently_merged():
    def state(distance):
        return SimpleNamespace(transitions=[SimpleNamespace(condition=f'GetDistanceToPlayer() > {distance} or GetRelativeAngleBetweenPlayerAndSelf() > 120')])
    script=SimpleNamespace(states={1:state(3),2:state(5),3:SimpleNamespace(transitions=[])})
    with pytest.raises(ValueError,match='different range guards'):M.bound(script,[1,2],'>')
    with pytest.raises(ValueError,match='unreviewed merchant guard'):M.bound(script,[3],'>')

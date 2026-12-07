from pathlib import Path
import pytest
from dsconv.gameplay import hellkite_repeat as H


@pytest.fixture(scope='module')
def source(game_dir):
    return H.extract(game_dir)


def test_perch_event_partitions_and_durations(source):
    assert source['tickets']==20 and source['ground_wait']==20
    for condition in range(11015350,11015355):
        rows=[r for r in source['choices'] if r['condition']==condition]
        assert sorted(i for r in rows for i in range(r['first'],r['last']+1))==list(range(20))
    assert {a['clip']:a['frames'] for a in source['actions']}=={7004:190,7008:200,7009:180,7011:192}
    assert source['idle_frames']==90
    assert source['events'][11015302]['rest']=='ContinueOnRest'
    assert all(r['clip']==7010 for r in source['choices'] if r['event']==11010800)


def test_tae_native_setup_receiving_and_generated_header(source):
    assert [(a['clip'],a['signal'],a['front'],a['back'],a['direct_id']) for a in source['actions']]==[
        (7004,60,40,0,343030),(7008,80,55,0,343010),(7009,90,75,20,343020),(7011,100,100,15,343040)]
    for action in source['actions']:
        assert action['trigger']>0 and action['trigger']<action['frames']/30
        assert action['fire']['atkFire']==287.5 and action['direct']['atkFire']==287.5
        assert not action['fire']['disableGuard'] and action['fire']['hit0_Radius']==1.5
        assert len([e for e in action['events'] if e['type']==1])==1
    header=Path(__file__).resolve().parents[2]/'src/gameplay/boss/hellkite_repeat_source.h'
    assert H.header(source)==header.read_text()

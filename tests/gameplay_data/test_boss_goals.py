"""The generated boss policy keeps source decisions and unsupported native semantics explicit."""
import json
import pytest
from conftest import DATA_DIR, ROOT
from dsconv.gameplay.boss_ai import extract, header


def test_extended_boss_goals():
    data=json.loads((DATA_DIR/'boss_ai.json').read_text())
    assert header(data)==(ROOT/'src/gameplay/boss/boss_source_tables.h').read_text()
    acts={a['act']:a for a in data['actions']}
    assert {a:acts[a]['clips'] for a in (6,12,13,14,15)}=={
        6:[3014],12:[3020],13:[3021],14:[3022],15:[3023]}
    assert all(not acts[a]['adjust_space'] for a in (6,12,13,14,15))
    assert all(acts[a]['adjust_space'] for a in (1,2,3,4,5,7,8,9,11))
    assert data['goals']['step_percent']==5 and data['goals']['item_percent']==15
    assert data['goals']['after_no_move_percent']==80
    regions={r['id']:r['box'] for r in data['regions']}
    assert regions[1812351]==[-1,205,31.5,2,2,2]
    assert regions[1812352]==[7,205,31.5,2,2,2]
    assert any('POINT_INITIAL' in v for v in data['omitted'])
    assert 'existing 1.25s recovery retained' not in data['approximations']


def test_source_extraction_and_changed_source_rejection():
    # Actual decompilation is an offline artifact; no proprietary Lua is stored in the repository.
    path=ROOT/'out/boss-goals-source/223200_battle.dec.lua'
    if not path.exists(): pytest.skip('run dsconv.gameplay.boss_ai with the local original data')
    text=path.read_text()
    data=json.loads((DATA_DIR/'boss_ai.json').read_text())
    fresh=json.loads(json.dumps(extract(text))) # JSON object keys are strings
    assert all(fresh[k]==data[k] for k in fresh)
    with pytest.raises(ValueError,match='unrecognized boss goal policy'):
        extract(text.replace('local superStepPer = 5','local superStepPer = 99'))
    with pytest.raises(ValueError):
        extract(text.replace('elseif 11.5 <= targetDist then','elseif 12 <= targetDist then'))

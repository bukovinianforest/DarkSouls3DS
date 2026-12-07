"""Source contracts; these tests do not stand in for ARM/HID acceptance."""
import os
from pathlib import Path
import pytest
from dsconv.gameplay.player_moveset import extract, header
from dsconv.gameplay.melee_equipment import extract as equipment

@pytest.fixture(scope='module')
def source():
    game=os.environ.get('DS_SOURCE_ROOT')
    if not game:pytest.skip('local original DSR resources not configured')
    return Path(game)

@pytest.fixture(scope='module')
def bindings(source):return extract(source)

def test_stance_commit_commands_and_generated_identity(bindings):
    assert 'SwitchEquippedWeapon(3)' in bindings['states'][199]
    assert 'SwitchEquippedWeapon(1)' in bindings['states'][188]
    assert not any('SwitchEquippedWeapon' in x for x in bindings['states'][185])
    assert not any('SwitchEquippedWeapon' in x for x in bindings['states'][203])
    path=Path(__file__).parents[2]/'src/gameplay/combat/moveset_source_tables.h'
    assert header(bindings)==path.read_text()

def test_body_kick_is_not_a_sword_or_hp_multiplier(bindings):
    assert len(bindings['kicks'])==2
    for k,clip,judge,attack in zip(bindings['kicks'],[233100,234100],[410,420],[2300410,2300420]):
        assert (k['clip'],k['judge'],k['attack'],k['dummy'],k['damage_level'])==(clip,judge,attack,5,5)
        assert k['stamina']==10 and k['radius']==.5
        assert k['start']==pytest.approx(13/30) and k['end']==pytest.approx(17/30)
        assert k['knockback']==pytest.approx(1.47)

def test_strength_namespace_and_base_families(bindings):
    assert bindings['requirement_curve']['two_hand_strength']==1.5
    assert [w['id'] for w in bindings['weapons']]==[202000,201000,203000]
    assert all((w['one_hand_base'],w['two_hand_base'],w['motion'])==(0,10,23) for w in bindings['weapons'])

def test_all_two_hand_rows_keep_distinct_source_attacks(source):
    data=equipment(source)
    # Check the actual extractor schema rather than fabricating an attack from
    # a one-hand multiplier. Broadsword uses the2301 behavior variation.
    weapon=next(w for w in data['equipment'] if w['id']==202000)
    assert weapon['motion']==23
    motions={m['clip']:m for m in data['player_motions'] if m['weapon']==202000}
    for logical in (4000,4001,4002,4300,4301,4310,4100,4500,4600,4900):
        m=motions[230000+logical]
        assert m['behavior']//1000==102301 and m['stamina']>0
        assert m['attack']!=motions[233000]['attack']

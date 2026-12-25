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
    kicks=bindings['kicks']
    # One 3100/4100 pair per class family in the generator's order (fists and claws have no 4100; the whip comes last), then
    # the special categories that carry their own body kick.
    classes=[g*10000+l for g in (23,20,25,26,29,30,32,33,35,36,38) for l in (3100,4100)]+[423100,433100,434100]
    special=[1303100,1304100,513100,1163100,514100,1164100,1183100,1184100,503100,504100]
    assert [k['clip'] for k in kicks]==classes+special
    for k,clip,judge,attack in zip(kicks[:4],[233100,234100,203100,204100],[410,420,410,420],
                                   [2300410,2300420,2000410,2000420]):
        assert (k['clip'],k['judge'],k['attack'])==(clip,judge,attack)
    for k in kicks:
        assert (k['dummy'],k['damage_level'])==(5,5)
        assert k['stamina']==10 and k['radius']==.5
        assert k['start']==pytest.approx(13/30) and k['end']==pytest.approx(17/30)
        assert k['knockback']==pytest.approx(1.47)
    # Import-resolved TAE clips (melee_equipment.PlayerTae): the rest resolve to themselves.
    imported={k['clip']:k['resolved'] for k in kicks if k['resolved']!=k['clip']}
    assert imported=={293100:233100,294100:234100,303100:333100,304100:334100,323100:353100,324100:354100,
                      363100:383100,433100:233100,434100:234100,513100:253100,514100:254100,1163100:253100,1164100:254100,
                      1183100:333100,1184100:334100,503100:233100,504100:364100}

def test_strength_namespace_and_base_families(bindings):
    assert bindings['requirement_curve']['two_hand_strength']==1.5
    weapons=bindings['weapons']
    assert [(w['id'],w['motion']) for w in weapons]==[(202000,23),(201000,23),(203000,23),(103000,20),(400000,28)]
    assert all((w['one_hand_base'],w['two_hand_base'])==(0,10) for w in weapons)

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

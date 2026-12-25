"""Original local resource contracts, separate from native acceptance."""
import os
from pathlib import Path
import pytest
from dsconv.gameplay.context_actions import extract,header
from dsconv.gameplay.critical_attacks import extract as critical_extract

@pytest.fixture(scope='module')
def source():
    game=os.environ.get('DS_SOURCE_ROOT')
    if not game:pytest.skip('local DSR resources not configured')
    return Path(game)

def test_reviewed_shield_parry_source(source):
    data=extract(source);p=data['parry']
    assert (p['clip'],p['behavior'],p['attack'],p['stamina'],p['dummy'])==(485100,104800450,4800450,15,131)
    assert p['start']==0 and p['end']==pytest.approx(7/30)
    assert p['radius']==pytest.approx(.55)
    # The first six are the reviewed shields; the others follow the same rows.
    assert p['shields'][:6]==[1452000,1454000,1456000,1401000,1406000,1410000]
    assert {r['shield']:(r['behavior'],r['stamina']) for r in p['bindings'] if r['shield'] in p['shields'][:6]}=={
        1452000:(104800450,15),1454000:(104800450,15),1456000:(104800450,15),
        1401000:(104800450,15),1406000:(104801450,14),1410000:(104801450,14)}
    assert [r['clip'] for r in data['backsteps']]==[680,690,695,696,697]
    expected=Path(__file__).parents[2]/'src/gameplay/combat/context_source_tables.h'
    assert header(data)==expected.read_text()

def test_riposte_does_not_reuse_backstab_rows(source):
    data=critical_extract(source)
    assert {r['throwType'] for r in data['ripostes']}=={8}
    assert {r['throwType'] for r in data['throws']}=={0}
    assert [r['id'] for r in data['ripostes']]==[2]+[20000+r['DefChrId'] for r in data['ripostes'][1:]]
    assert all(r['clip']%10000==3201 and r['judge']==510+r['hit'] for r in data['riposte_motions'])
    straight=[r for r in data['riposte_motions'] if r['weapon'] in (201000,202000,203000)]
    assert straight and all(r['physical_correction']==250 and r['stamina']==20 for r in straight)
    assert all(r['clip']%10000==3400 and r['judge']==500+r['hit'] for r in data['motions'])
    from dsconv.gameplay.critical_attacks import header as critical_header
    assert critical_header(data)==(Path(__file__).parents[2]/'src/gameplay/combat/critical_source_tables.h').read_text()

def test_native_npc_attack_qualification(source):
    from soulstruct.containers import Binder
    from dsconv.gameplay.sources import binder_entry_name
    from dsconv.character import parse_tae_ds1
    import struct
    for model,attack in [('c2540',3003),('c2792',3000)]:
        binder=Binder.from_path(source/'chr'/f'{model}.anibnd.dcx')
        entry=next(e for e in binder.entries if binder_entry_name(e).endswith('.tae'))
        tae=parse_tae_ds1(entry.data)
        flags=lambda clip:[(e.start,e.end) for e in tae[clip] if e.type==0 and struct.unpack_from('<i',e.params)[0]==5]
        assert flags(attack)
        if model=='c2792':assert not flags(3006)  # source guard-break is not parryable

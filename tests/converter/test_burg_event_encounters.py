import copy
from types import SimpleNamespace

import pytest

from dsconv.gameplay import burg_event_encounters as C


@pytest.fixture(scope='module')
def source(game_dir, tmp_path_factory):
    return C.extract(game_dir, tmp_path_factory.mktemp('burg-source-events'))


def test_all_eight_source_identities_without_runtime_admission(source):
    assert {p['part']: p['entity'] for p in source['placements']} == C.PARTS
    assert not source['runtime_enabled']
    assert len({p['entity'] for p in source['placements']}) == 8
    assert [(r['entity'], r['target'], r['radius']) for r in source['hanging']] == [
        (1010250, 1010250, 5), (1010251, 1010250, 5.5),
        (1010260, 1010260, 5), (1010261, 1010260, 4),
        (1010262, 1010260, 3), (1010263, 1010260, 3)]
    assert all(r['delay'] == 0 and r['standby'] == 9013 and r['cancel'] == 9060
               for r in source['hanging'])


def test_hanging_has_vertical_cancel_motion_and_separate_source_flags(source):
    clips = {r['clip']: r for r in source['clips'] if r['model'] == 'c2500'}
    assert clips[9013]['root'] is None
    motion = clips[9060]['root']
    assert len(motion) == 101
    assert motion[-1] == pytest.approx([0, .9279310107, .8110389709, 0])
    assert max(r[1] for r in motion) == pytest.approx(1.8609609604)
    flags = {r['flag']: r for r in clips[9060]['action_flags']}
    assert flags[19]['end'] == flags[27]['end'] == pytest.approx(82 / 30)
    assert flags[39]['end'] > clips[9060]['duration']


def test_barrel_source_damage_is_delayed_and_bone_attached(source):
    assert source['vfx'] == dict(object=1011102, dummy=1, effect=100100)
    h = source['hazard']
    assert (h['obj'], h['dummy_id'], h['behavior_param_id']) == (1011102, 1, 5020)
    assert (h['radius'], h['life'], h['repetition_time']) == pytest.approx((.6, 3, 0))
    assert (h['attack']['atkPhys'], h['attack']['atkFire'], h['attack']['disableGuard']) == (250, 100, 1)
    calls = source['programs'][11010120]['calls']
    names = [c['name'] for c in calls]
    hazard = names.index('CreateHazard')
    vfx = names.index('CreateObjectVFX')
    assert names[vfx + 1:hazard] == ['ForceAnimation', 'Wait', 'EnableAI']
    assert calls[vfx - 1]['args'] == {'seconds': .5}
    assert calls[vfx + 2]['args'] == {'seconds': .5}
    assert names[hazard + 1:] == ['Wait', 'DeleteObjectVFX']
    assert calls[hazard + 1]['args'] == {'seconds': 3.0}


@pytest.mark.parametrize('change', ['radius', 'slot_target', 'branch', 'order'])
def test_changed_event_semantics_refused(source, change):
    event = 11015250 if change in ('radius', 'slot_target') else 11015110
    p = copy.deepcopy(source['programs'][event])
    if change == 'radius':
        p['instances'][0]['args']['radius'] = 50
    elif change == 'slot_target':
        p['instances'][1]['args']['other_entity'] = 1010251
    elif change == 'branch':
        c = next(c for c in p['calls'] if c['name'] == 'ForceAnimation')
        c['guards'] = []
    else:
        p['calls'][-1], p['calls'][-2] = p['calls'][-2], p['calls'][-1]
    with pytest.raises(ValueError, match='unreviewed Burg event'):
        C.require_program(event, p)


def test_binary_vfx_argument_order_is_not_decompiler_keyword_order():
    def instruction(args):
        return SimpleNamespace(category=2006, index=4, args_list=args)
    assert C.barrel_vfx([instruction([1011102, 1, 100100])])['dummy'] == 1
    with pytest.raises(ValueError, match='VFX/dummy'):
        C.barrel_vfx([instruction([1011102, 100100, 1])])
    with pytest.raises(ValueError, match='VFX/dummy'):
        C.barrel_vfx([])


def test_event_restart_does_not_make_barrel_completion_transient(source):
    policies = {r['flag']: r for r in source['completions']}
    assert len(policies) == 8
    assert all(r['restart_program_on_rest'] for r in policies.values())
    barrel = policies.pop(11010120)
    assert barrel['persist_completion']
    assert not barrel['reset_on_rest'] and not barrel['reset_on_map_reload']
    assert all(r['reset_on_rest'] and r['reset_on_map_reload'] and not r['persist_completion']
               for r in policies.values())
    assert source['native_reset']['rest_clears_sections'] == [5, 6]
    assert source['native_reset']['map_reset_clears_sections'] == [5, 6]
    assert source['native_reset']['group_table_owner_offset'] == 0x40
    assert source['native_reset']['group0'] == dict(owner_offset=0x28,rest_clears_sections=[5],map_reset_clears_sections=[4,5])


def test_hanging_damage_uses_ordinary_reaction_without_reentering_consumed_standby(source):
    assert all(p['damage_animation'] == -1 for p in source['placements'])
    contract = source['native_standby']
    assert contract['acknowledgment_command'] == dict(bank=1, command=121, value=0)
    assert contract['settings_offsets'] == dict(standby=0, damage=4, cancel=8, death=12, transition=16, changed=20)
    assert contract['query_targets'][252] != contract['query_targets'][255]
    # EMEVD replaces settings on activation: cancel9060, no standby/damage/death.
    event = source['programs'][11015250]
    call = next(c for c in event['calls'] if c['name'] == 'SetStandbyAnimationSettings')
    assert call['args']['cancel_animation'] == 9060


@pytest.mark.parametrize('flag', [11015249, 11015256, 11010121, 11010111, 21015250])
def test_unreviewed_flag_policy_is_not_guessed(flag):
    with pytest.raises(ValueError, match='unreviewed Burg completion'):
        C.completion_policy(flag)


def test_changed_native_reset_code_is_refused(game_dir, monkeypatch):
    read = C.native_damage.read_supported

    def changed(path):
        data, sections, raw = read(path)

        def altered(rva, size):
            value = raw(rva, size)
            return bytes([value[0] ^ 1]) + value[1:] if rva == 0x4f1270 else value

        return data, sections, altered

    monkeypatch.setattr(C.native_damage, 'read_supported', changed)
    with pytest.raises(ValueError, match='reset witness: clear_rest'):
        C.native_reset_source(game_dir / 'DarkSoulsRemastered.exe')

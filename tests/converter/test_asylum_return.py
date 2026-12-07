from pathlib import Path
import copy
import math
import pytest
from dsconv.gameplay import asylum_return as A
from dsconv import formats as F


def test_return_source_profiles_and_events(game_dir, tmp_path):
    d = A.extract(game_dir, tmp_path)
    assert [n['entity'] for n in d['actors']] == [1810200, 1810213]
    assert [n['defeat_flag'] for n in d['actors']] == [11810850, 11810851]
    for n in d['actors']:
        assert (n['npc_param'], n['think_param'], n['goal'], n['hp'], n['stamina'], n['souls']) == (279070, 279000, 279000, 745, 272, 1200)
        assert n['no_respawn'] and n['display_mask'] == 1
        assert n['defense'] == pytest.approx([314.88]*4+[209.1, 233.7, 260.76])
        rare, chunk = n['lots']
        assert [(s['item'], s['base_point']) for s in rare['slots']] == [(None, 75), (310000, 20), (1474000, 5)]
        assert (rare['lot'], chunk['lot']) == (27907000, 27907001)
        assert [(s['item'], s['count'], s['base_point']) for s in chunk['slots']] == [(1060, 1, 100)]
    first = next(a for a in d['attacks'] if a['id'] == 279000)
    assert first['physical'] == 380
    assert first['stamina'] == pytest.approx(92.4)
    assert A.header(d) == (Path(__file__).parents[2]/'src/gameplay/progression/asylum_return_source_tables.h').read_text()
    assert 'Firebomb' not in A.header(d)
    malformed = copy.deepcopy(d['source_effects']['7010'])
    malformed['maxHpRate'] = math.nan
    with pytest.raises(ValueError, match='starting NPC rate'):
        A.starting_profile(d['actors'][0], [malformed])


def test_instance_overlay_preserves_all_model_sections(game_dir, tmp_path):
    # The caller supplies the immutable reviewed asset, not a fresh broad conversion.
    import os
    source = os.environ.get('DS_RETURN_BK_MODEL')
    if not source:
        pytest.skip('DS_RETURN_BK_MODEL is required for exact existing-asset reuse')
    d = A.extract(game_dir, tmp_path/'source')
    parent = Path(source)
    target = tmp_path/'chars/c2792/c2792.dsa'
    result = A.reuse_character(d, parent, target)
    before, after = F.read_character(parent.read_bytes()), F.read_character(target.read_bytes())
    assert set(before.sections) == set(after.sections)
    for tag in before.sections:
        if tag != 'INST':
            assert before.section(tag) == after.section(tag)
    instances = after.section('INST', F.CHAR_INSTANCE)
    assert [(r[0].split(b'\0')[0], r[-2], r[-1]) for r in instances] == [
        (b'c2792_0000', 1810200, 0x80000001), (b'c2792_0001', 1810213, 0x80000001)]
    assert result['changed_sections'] == ['INST'] and not result['validation']['errors']
    assert target.stat().st_size - parent.stat().st_size == F.CHAR_INSTANCE.size
    with pytest.raises(ValueError, match='new destination'):
        A.reuse_character(d, parent, target)

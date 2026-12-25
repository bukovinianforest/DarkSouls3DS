from pathlib import Path
from dsconv.gameplay import player_status
from dsconv.gameplay.native_damage import extract as native_damage
import json
import os


def test_poison_and_moss_source_bindings(game_dir):
    data = player_status.extract(game_dir)
    assert [(x['clip'], x['ref_id'], x['effect']) for x in data['attacks']] == [
        (3000, 120100, 5251), (3001, 120101, 5251), (3002, 120102, 5251), (3003, 120103, 5251)]
    assert data['moss'] == dict(goods=271, clip=7500, commit=1.0333333015441895, cure=3060, clear=3061)
    assert [data['natural'][i] for i in (1, 10, 15, 30, 99)] == [10, 30, 60, 100, 150]
    armor = {x['id']: x['poison'] for x in data['armor']}
    assert sum(armor[i] for i in (390000, 391000, 392000, 393000)) == 36
    assert sum(armor[i] for i in (210000, 211000, 212000, 213000)) == 52
    assert data['contact_scale'] == dict(enemy=1.0, parts=1.0, rat_is_arrow=0, supported_armor_parts_type=0)
    assert player_status.header(data) == (Path(__file__).parents[2]/'src/gameplay/progression/status_source_tables.h').read_text()


def test_existing_native_resource_export_unchanged(game_dir):
    baseline = os.environ.get('DS_NATIVE_RESOURCE_BASELINE')
    if not baseline:
        import pytest
        pytest.skip('pre-refactor native export witness not supplied')
    assert native_damage(game_dir/'DarkSoulsRemastered.exe') == json.loads(Path(baseline).read_text())


def test_existing_resources_preserved():
    import pytest
    import numpy as np
    from dsconv import formats as F
    from dsconv.animation_patch import append_animations
    from dsconv.ui.ui_convert import SKIN_MAGIC, SKIN_VERSION, PAGE, SPRT, FONT, ICON, PLAC, COLR
    from dsconv.ui.ui_atlas import untile
    location = os.environ.get('DS_STATUS_OVERLAY')
    if not location:
        pytest.skip('source-generated status overlay not supplied')
    folder = Path(location)
    manifest = json.loads((folder/'resources.json').read_text())
    parent = Path(manifest['parent'])
    for entry in manifest['files']:
        rel = entry['path']
        before = (parent/rel).read_bytes()
        after = (folder/'replacement'/rel).read_bytes()
        if rel.endswith('.dsa'):
            old, new = F.read_character(before), F.read_character(after)
            assert old.version == new.version == 2
            for tag in old.sections:
                if tag in ('ANIM', 'KEYS', 'EVNT', 'RMIX', 'RMOT'):
                    assert new.section(tag)[0].startswith(old.section(tag)[0])
                else:
                    assert new.section(tag) == old.section(tag)
            assert new.section('ANIM', F.CHAR_ANIM)[-1][0] == 7500
            with pytest.raises(ValueError, match='unique'):
                append_animations(after, after, (7500,))
            continue
        old = F.read_container(before, SKIN_MAGIC, SKIN_VERSION)
        new = F.read_container(after, SKIN_MAGIC, SKIN_VERSION)
        report = json.loads((folder/'ui-report.json').read_text())
        for tag in old.sections:
            if tag in ('SPRT', 'ICON', 'PLAC', 'COLR'):
                assert new.section(tag)[0].startswith(old.section(tag)[0])
            elif tag != 'PAGE':
                assert new.section(tag) == old.section(tag)
        old_pages, new_pages = old.section('PAGE', PAGE), new.section('PAGE', PAGE)
        assert len(old_pages) == len(new_pages)
        assert report['added_gpu_bytes'] == 0
        for i, (a, b) in enumerate(zip(old_pages, new_pages)):
            assert a[:5] == b[:5] and a[6] == b[6]
            raw_a, raw_b = before[a[5]:a[5]+a[6]], after[b[5]:b[5]+b[6]]
            if i != report['page']:
                assert raw_a == raw_b
            else:
                pixels_a = untile(np.frombuffer(raw_a, dtype='<u2'), a[0], a[1])
                pixels_b = untile(np.frombuffer(raw_b, dtype='<u2'), b[0], b[1])
                left = report['free_strip_left']
                assert np.array_equal(pixels_a[:, :left], pixels_b[:, :left])
                assert not np.any(pixels_a[:, left:])
                for sprite in old.section('SPRT', SPRT):
                    if sprite[1] == i:
                        assert sprite[3]+sprite[5]+2 <= left
                assert all(font[2] != i for font in old.section('FONT', FONT))

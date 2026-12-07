"""Real local source and immutable before/after bundles; not synthetic success constants."""
import os
from pathlib import Path
import pytest
from dsconv import formats as F
from dsconv.crow_transfer import RETURN_SCENES
from dsconv.cutscene_actor import validate_tracks
from dsconv.gameplay.crow_return import audit_source,source_header,append_nest_motions

@pytest.fixture(scope='module')
def bundles():
    if not os.environ.get('DS_CROW_ASSETS'):
        pytest.skip('requires explicit immutable crow-return acceptance bundles')
    return Path(os.environ['DS_CROW_BASE']),Path(os.environ['DS_CROW_ASSETS']),Path(os.environ['DS_CROW_EXTRA'])


def test_native_source_conditions_and_destination_transforms(game_dir):
    audit=audit_source(game_dir)
    maps=audit['maps'];calls=maps['m10_02_00_00']['events']['11020021']
    assert [c['args']['cutscene_id'] for c in calls if c['name']=='PlayCutscene']==[100230,180130]
    assert maps['m18_01_00_00']['destination']['entity']==1812110
    assert maps['m10_02_00_00']['destination']['entity']==1022121
    generated=Path(__file__).resolve().parents[2]/'src/gameplay/progression/crow_return_source.h'
    assert source_header(audit)==generated.read_text()


def test_player_old_sections_and_animation_payloads_preserved(bundles):
    base,current,extra=bundles
    for mid in ['m10_01_00_00','m10_02_00_00','m18_01_00_00']:
        rel=Path('maps')/mid/'chars/c0000/c0000.dsa';before=(base/rel).read_bytes();after=(current/rel).read_bytes()
        assert append_nest_motions(before,extra.read_bytes())==after
        old=F.read_container(before,F.CHAR_MAGIC,F.CHAR_VERSION);new=F.read_container(after,F.CHAR_MAGIC,F.CHAR_VERSION)
        for tag in old.sections:
            if tag not in ['ANIM','KEYS','EVNT','RMIX','RMOT']:assert old.section(tag)==new.section(tag)
            else:assert new.section(tag)[0].startswith(old.section(tag)[0])
        original=old.section('ANIM',F.CHAR_ANIM);animations=new.section('ANIM',F.CHAR_ANIM)
        assert animations[:len(original)]==original
        assert [a[0] for a in animations[len(original):]]==[7815,7816,7817]
        with pytest.raises(ValueError,match='already present'):append_nest_motions(after,extra.read_bytes())


def test_real_return_root_only_source_object(bundles):
    _,current,_=bundles
    p=current/'maps/m18_01_00_00/cutscene_180130_0010_o8550.dca'
    report=validate_tracks(p.read_bytes())
    assert report['actors']==1


def test_original_scene_files_unchanged_and_new_scene_bindings(bundles):
    base,current,_=bundles
    for root in [base/'maps/m18_01_00_00',base/'maps/m10_02_00_00']:
        for p in root.glob('cutscene_*'):
            assert p.read_bytes()==(current/p.relative_to(base)).read_bytes()
    for scene,map_id,_,cuts in RETURN_SCENES:
        directory=current/'maps'/map_id
        from dsconv.cutscene_camera import validate_camera_tracks
        report=validate_camera_tracks((directory/f'cutscene_{scene}.dcc').read_bytes())
        assert tuple(report['track_ids'])==cuts
        assert (directory/f'cutscene_{scene}.dcs').stat().st_size>0
        assert list(directory.glob(f'cutscene_{scene}_*.dca'))


def test_source_sound_additions_preserve_all_old_bindings(bundles):
    base,current,_=bundles
    for mid in ['m18_01_00_00','m10_02_00_00']:
        rel=Path('maps')/mid/'sounds.dsb'
        old=F.read_container((base/rel).read_bytes(),F.SOUND_MAGIC,F.SOUND_VERSION)
        new=F.read_container((current/rel).read_bytes(),F.SOUND_MAGIC,F.SOUND_VERSION)
        events={e[:4]:e for e in new.section('SEVT',F.SOUND_EVENT)}
        assert all(events[e[:4]]==e for e in old.section('SEVT',F.SOUND_EVENT))
        for tag in ['SVAR','SSMP','SDAT']:assert new.section(tag)[0].startswith(old.section(tag)[0])
    # Native p100225's playable6003 and source crow351004000 were omitted by
    # the old normal character bank. They are restored from original projects.
    assert (1,0,65535,6003) in events
    assert (1,0,65535,351004000) in events

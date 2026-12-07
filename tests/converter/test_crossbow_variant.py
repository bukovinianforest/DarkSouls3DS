"""Source import/event contract and immutable animation overlay checks."""
import os,struct
from pathlib import Path
import pytest
from dsconv import formats as F
from dsconv.animation_patch import append_hkx_alias
from dsconv.gameplay.crossbow_variant import extract
from dsconv.gameplay.sources import Sources
from dsconv.validate import validate_character_bytes

def test_source_modes(game_dir):
    facts,_=extract(Sources.open(game_dir))
    assert facts['hkx_imports']=={3011:3010}
    assert [(m['effect'],m['offset'],m['mask']) for m in facts['modes']]==[(5401,10000,4),(5402,20000,8)]

def test_alias_keys_and_local_events(game_dir):
    name=os.environ.get('DS_CROSSBOW_DSA')
    if not name:pytest.skip('set DS_CROSSBOW_DSA to the immutable child DSA')
    blob=Path(name).read_bytes();c=F.read_character(blob);facts,source=extract(Sources.open(game_dir))
    assert not validate_character_bytes(blob)['errors']
    rows={a[0]:(i,a) for i,a in enumerate(c.section('ANIM',F.CHAR_ANIM))}
    first,second=rows[3010],rows[3011]
    assert first[1][1:7]==second[1][1:7]
    assert c.section('RMIX',F.CHAR_ROOT_MOTION)[first[0]]==c.section('RMIX',F.CHAR_ROOT_MOTION)[second[0]]
    events=c.section('EVNT',F.TAE_EVENT)
    for mode in facts['modes']:
        row=rows[mode['clip']][1];actual=events[row[7]:row[7]+row[8]]
        assert len(actual)==len(source[mode['clip']])
        for new,old in zip(actual,source[mode['clip']]):
            assert new[:4]==(old.type,old.start,old.end,len(old.params))
            assert new[5]==old.params[:16].ljust(16,b'\0')
    with pytest.raises(ValueError,match='unique alias'):append_hkx_alias(blob,3011,3010,source[3011])
    with pytest.raises(ValueError,match='motion source'):append_hkx_alias(blob,99,999999,source[3011])

def test_character_texture_validation_without_scene_context(tmp_path):
    # Regression: scene CELL/CCTX variables were copied into character validation.
    from test_character_style import fixture_dsa
    blob=fixture_dsa(2)
    assert not validate_character_bytes(blob)['errors']
    assert validate_character_bytes(blob,tmp_path)['errors']==['texture 0: missing skin.t3x']
    (tmp_path/'skin.t3x').touch()
    assert not validate_character_bytes(blob,tmp_path)['errors']

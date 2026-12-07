"""Original title pack: real source provenance, deterministic output, no new asset format."""
import hashlib
import json
from pathlib import Path
import numpy as np
import pytest
from dsconv.ui import title_convert as title, ui_atlas as atlas
from dsconv.sound import read_fev, _event_names

@pytest.fixture(scope='module')
def pack(game_dir,tmp_path_factory):
    out=tmp_path_factory.mktemp('title-first')
    built,manifest=title.convert(game_dir,out)
    return game_dir,out,built,manifest

def test_original_logo_and_alpha(pack):
    game,out,built,m=pack
    from dsconv.ui.ui_textures import TextureSet
    original=TextureSet(game,(title.LOGO_SOURCE,)).get('Title')
    assert original.rgba.shape==(512,2048,4)
    assert original.rgba[:,:,3].min()<255  # real DXT5 has non-opaque texels; RGB565 would lose them
    x0,y0,x1,y1=title.LOGO_CROP
    assert y1<322  # REMASTERED subtitle begins in the next occupied band
    w,h=title.LOGO_SIZE
    assert abs((w/h)/((x1-x0)/(y1-y0))-1)<0.005
    page,x,y,sw,sh=built.sprite_rects['title.logo']
    logo=built.page_images[built.pages[page]['name']][y:y+sh,x:x+sw]
    assert np.any(logo[:,:,3]<255)
    assert np.array_equal(logo,atlas.resample(original.rgba[y0:y1,x0:x1],title.LOGO_SIZE))

def test_provenance(pack):
    game,out,built,m=pack
    assert m['sha256']==hashlib.sha256(built.data).hexdigest()
    dds=next(r for r in m['resources'] if r['asset_id']=='Title')
    assert dds['sha256']=='689814a9eb0ce16b60e99366a72d33fbfae4603ca1ecadbde8b5aaadda6e9730'
    assert dds['format']=='DXT5' and dds['entry_index']==5
    assert m['cursor']['drb']=='cursor05/cursor_ink_0_0'
    assert {e['id'] for e in m['labels']}=={130001,130005,9}
    for r in m['resources']:
        if r['asset_id']=='archive':assert hashlib.sha256((game/r['source']).read_bytes()).hexdigest()==r['sha256']

def test_pica_limits(pack):
    _,_,b,m=pack
    assert len(b.pages)==2
    assert sum(p['bytes'] for p in b.pages)<256*1024
    for p in b.pages:
        assert 8<=p['width']<=512 and not p['width']&(p['width']-1)
        assert 8<=p['height']<=512 and not p['height']&(p['height']-1)
        image=b.page_images[p['name']]
        assert len(atlas.texture_bytes(image,p['format']))==p['bytes']
    assert m['pages'][0]['format']=='RGBA4' and m['pages'][1]['format']=='RGBA4'

def test_title_audio_source(pack):
    game,out,_,m=pack
    original=read_fev((game/'sound/frpg_main.fev').read_bytes())
    assert m['audio']['report']['events']==3
    assert m['audio']['report']['missing_count']==0
    for e in m['audio']['events']:
        source=original.events[e['event']]
        assert original.defs[source.defs[0]][0]==e['definition']
        assert e['namespace']==ord('f')
        assert e['id']==int(e['event'][1:])
    assert hashlib.sha256((out/'title.dsb').read_bytes()).hexdigest()==m['audio']['sha256']
    # The new explicit namespace must not change ordinary TAE resolution.
    assert _event_names(1,123,set(),0)==[(65535,'c000000123')]

def test_determinism(pack,tmp_path):
    game,first,b,m=pack
    b2,m2=title.convert(game,tmp_path)
    assert b.data==b2.data and m==m2
    for name in ['title.dsu','title.dsb','title_manifest.json','alpha.png','logo.png']:
        assert (first/name).read_bytes()==(tmp_path/name).read_bytes()

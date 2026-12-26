from pathlib import Path
from dsconv.gameplay import weapon_coating
from dsconv import weapon_coating_visuals
import json
import os
import pytest


def test_source_coating_contract(game_dir):
    d=weapon_coating.extract(game_dir)
    assert [(r['goods'],r['effect'],r['duration'],r['magic'],r['fire'],r['lightning'])for r in d['items']]==[
        (310,3160,60,0,80,0),(311,3170,60,0,0,150),(313,3190,60,0,0,0),
        (3100,1000,60,80,0,0),(3110,1010,60,110,0,0),(3120,1020,60,140,0,0),(3400,1060,60,0,0,0),(5900,1070,60,0,0,180),(5910,1080,60,180,0,0)]
    assert d['clip']==7530 and abs(d['commit']-.7)<1e-7
    # Rotten Pine Resin: no added damage, its coated blows carry SpEffect 3191 (poison build-up 30, 180 s)
    assert [(r['goods'],r['poison'],r['state'],r['fxr']) for r in d['items'] if r['poison']]==[(313,3191,152,22726)]
    # every right-hand weapon with isEnhance, the whips too; a catalyst, a bow, a crossbow and the Drake Sword are none of them
    assert {202000,203000,201000,206000,200000}<=set(d['weapons']) and len(set(d['weapons']))==len(d['weapons'])==71
    assert {1600000,1601000,9019000}<=set(d['weapons']) and not {1300000,1330000,1200000,1250000}&set(d['weapons'])
    critical=[r for r in d['behaviors']if r['table']=='critical_source_tables.h']
    assert critical and all(r['category']==1 and r['coating']for r in critical)
    kicks=[r for r in d['behaviors']if r['category']==9]
    assert kicks and not any(r['coating']for r in kicks)
    assert weapon_coating.header(d)==(Path(__file__).parents[2]/'src/gameplay/progression/coating_source_tables.h').read_text()


def test_connected_core_and_weapon_attachments(game_dir):
    d=weapon_coating_visuals.extract(game_dir)
    assert [(c['goods'],c['fxr'])for c in d['cores']]==[
        (310,22723),(311,22724),(3100,20278),(3110,20279),(3120,20284),(5900,20255),(5910,20257)]
    assert all((c['width'],c['height'])==(.625,.625) for c in d['cores'])
    assert d['cores'][0]['path'][0]==dict(root=120)
    assert d['cores'][1]['path'][0]==dict(state=0,action=0,kind=14)
    assert len(d['anchors'])==68 and not {1600000,1601000,9019000}&{a['weapon'] for a in d['anchors']}  # whips bend: no rigid anchor
    assert all(1<=len(a['points'])<=weapon_coating_visuals.MAX_POINTS for a in d['anchors'])
    assert all(a['bone']=='R_Weapon' and a['dummy']==206 for a in d['anchors'])
    assert weapon_coating_visuals.header(d)==(Path(__file__).parents[2]/'src/visuals/weapon_coating_source_tables.h').read_text()


def test_resin_overlay_preserves_existing_payloads():
    from dsconv import formats as F
    from dsconv.ui.ui_convert import SKIN_MAGIC,SKIN_VERSION,PAGE,SPRT,ICON
    from dsconv.animation_patch import append_animations
    location=os.environ.get('DS_COATING_OVERLAY')
    if not location:pytest.skip('source resin overlay not supplied')
    folder=Path(location);manifest=json.loads((folder/'resources.json').read_text());parent=Path(manifest['parent'])
    assert len(manifest['files'])==10
    for entry in manifest['files']:
        rel=entry['path'];before=(parent/rel).read_bytes();after=(folder/'replacement'/rel).read_bytes()
        if rel.endswith('.dsa'):
            old,new=F.read_character(before),F.read_character(after)
            for tag in old.sections:
                if tag in ('ANIM','KEYS','EVNT','RMIX','RMOT'):assert new.section(tag)[0].startswith(old.section(tag)[0])
                else:assert new.section(tag)==old.section(tag)
            clip=new.section('ANIM',F.CHAR_ANIM)[-1];assert clip[0]==7530
            assert new.section('RMIX',F.CHAR_ROOT_MOTION)[-1][1]==0
            events=new.section('EVNT',F.TAE_EVENT)[clip[7]:clip[7]+clip[8]]
            commits=[r for r in events if r[0]==65];assert len(commits)==1 and abs(commits[0][1]-.7)<1e-7
            with pytest.raises(ValueError,match='unique'):append_animations(after,after,(7530,))
        elif rel.endswith('.dsu'):
            old,new=[F.read_container(x,SKIN_MAGIC,SKIN_VERSION)for x in (before,after)]
            pages_a,pages_b=old.section('PAGE',PAGE),new.section('PAGE',PAGE)
            assert len(pages_b)==len(pages_a)+1<=8
            for a,b in zip(pages_a,pages_b):
                assert a[:5]==b[:5] and a[6:]==b[6:]
                assert before[a[5]:a[5]+a[6]]==after[b[5]:b[5]+b[6]]
            for tag in old.sections:
                if tag=='PAGE':continue
                assert new.section(tag)[0].startswith(old.section(tag)[0])
            assert sum(p[6]for p in pages_b)-sum(p[6]for p in pages_a)==32768
            icons=new.section('ICON',ICON)
            for goods in (310,311):assert len([r for r in icons if r[3]==goods])==3
            sprites=new.section('SPRT',SPRT)
            for r in sprites[len(old.section('SPRT',SPRT)):]:assert r[1]==len(pages_a)
        else:
            old,new=[F.read_container(x,F.SOUND_MAGIC,F.SOUND_VERSION)for x in (before,after)]
            for tag in ('SDAT','SSMP','SVAR'):assert new.section(tag)[0].startswith(old.section(tag)[0])
            events={tuple(r[:4]):r for r in new.section('SEVT',F.SOUND_EVENT)}
            for r in old.section('SEVT',F.SOUND_EVENT):assert events[tuple(r[:4])]==r
            for sound in (193,195,7300):assert any(r[0]==5 and r[3]==sound for r in events.values())

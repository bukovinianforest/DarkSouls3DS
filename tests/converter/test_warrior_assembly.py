"""Only the added class, selector contract, and targeted geometry delta."""
import json, os, struct
from pathlib import Path
import pytest
from dsconv import formats as F
from dsconv.player import PLAYER_ARMOR,PLAYER_EQUIPMENT,validate_display_allocation
from dsconv.gameplay.character_creation import source_rows
from dsconv.gameplay.warrior_assembly import GEOMETRY
from dsconv.gameparam import scan_gameparam

def test_source_profiles_and_equipment(game_dir):
    t,_=scan_gameparam(game_dir);p=source_rows(t)['classes']['warrior']
    assert p['row']==3000 and p['level']==4 and p['stats']==[11,8,12,13,13,11,9,9]
    assert p['hands']==[201000,1450000] and p['armor']==[210000,211000,212000,213000]
    assert len({x[1] for x in PLAYER_ARMOR})==16
    assert next(x for x in PLAYER_EQUIPMENT if x[0]==1450000)[2]==36

def test_selection_bounds_and_collision():
    validate_display_allocation([(1,'R_Weapon',63)],[],0)
    for bit in (-1,31,64):
        with pytest.raises(ValueError):validate_display_allocation([(1,'R_Weapon',bit)],[],0)
    with pytest.raises(ValueError):validate_display_allocation([(1,'R_Weapon',32)],[],8)
    with pytest.raises(ValueError):validate_display_allocation([(1,'R_Weapon',36)], [dict(bit=36)],0)

def test_real_bundle_delta():
    root=os.environ.get('DS_WARRIOR_OUTPUT');base=os.environ.get('DS_WARRIOR_BASE')
    if not root or not base:pytest.skip('targeted conversion required')
    root=Path(root);base=Path(base);manifest=json.loads((root/'asset-manifest.json').read_text());bundle=root/manifest['dataset']
    changed={r['path'] for r in manifest['delta']}
    for r in manifest['files']:
        path=r['path'];old=base/path
        if path not in changed:assert old.read_bytes()==(bundle/path).read_bytes()
    for hair in (0,1):
        data=json.loads((root/f'conversion-{hair}-0/c0000-visibility.json').read_text())
        for g in data['groups']:assert g['bit']!=31 and 0<=g['bit']<64
        # Each naked body region has a source-derived OR of two corresponding armor IDs.
        for row in data['meshes']:
            if row['part'].startswith('HD_'):assert row['hidden_by']&((1<<32)|1)==((1<<32)|1)
        if hair==1:
            hairrows=[r for r in data['meshes'] if r['part'].startswith('HR_') and r['source_flag'] in (6,9)]
            assert hairrows and all(r['bit'] in (37,38) and r['hidden_by']==1 for r in hairrows)
        for mapid in ('m18_01_00_00','m10_02_00_00','m10_01_00_00'):
            path=f'maps/{mapid}/chars/c0000/'+('c0000_h1.dsa' if hair else 'c0000.dsa')
            a=F.read_character((base/path).read_bytes());b=F.read_character((bundle/path).read_bytes())
            from dsconv.sound import tae_sounds_of
            from dsconv.gameplay.player_equipment_resources import replace_geometry
            assert tae_sounds_of((base/path).read_bytes())==tae_sounds_of((bundle/path).read_bytes())
            # The existing geometry writer preserves v2 rather than downgrading its selectors.
            assert F.read_character(replace_geometry((bundle/path).read_bytes(),(bundle/path).read_bytes())).version==2
            assert a.version==1 and b.version==2
            for tag in a.sections:
                if tag not in GEOMETRY:assert a.section(tag)==b.section(tag),tag
            parts={r[7]-1 for r in b.section('MATL',F.MATERIAL)}
            assert {0,1,2,3,24,25,27,32,33,34,35,36}<=parts
            with pytest.raises(F.FormatError):F.read_container((bundle/path).read_bytes(),F.CHAR_MAGIC,1)
        preview=F.read_character((bundle/f'ui/creator/hair{hair}/c0000.dsa').read_bytes())
        assert [r[0] for r in preview.section('ANIM',F.CHAR_ANIM)]==[0]
        assert {r[7]-1 for r in preview.section('MATL',F.MATERIAL)}&{16,17,18,19,20,21,22,26,28,29}==set()

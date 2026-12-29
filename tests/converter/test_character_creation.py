"""Focused source/appearance contract; no unrelated world reconversion."""
import os
from pathlib import Path
import pytest
from dsconv import formats as F
from dsconv.gameplay.character_creation import source_rows,appearance_geometry
from dsconv.gameparam import scan_gameparam

def test_creation_source_rows():
    game=os.environ.get('DS_CREATION_SOURCE')
    if not game:pytest.skip('local original DSR required')
    tables,_=scan_gameparam(Path(game));rows=source_rows(tables)
    assert rows['classes']['knight']['row']==3001
    assert [r['row']for r in rows['gifts']]==list(range(2400,2409))

def test_creation_geometry_and_preview():
    output=os.environ.get('DS_CREATION_OUTPUT')
    if not output:pytest.skip('local converted creation resources required')
    out=Path(output);import json
    new=out/'assets'/json.loads((out/'asset-manifest.json').read_text())['dataset']
    for path in new.glob('maps/*/chars/c0000/c0000.dsa'):
        a=F.read_container(path.read_bytes(),F.CHAR_MAGIC,F.CHAR_VERSION)
        b=F.read_container(path.with_name('c0000_h1.dsa').read_bytes(),F.CHAR_MAGIC,F.CHAR_VERSION)
        for tag in a.sections:
            if tag not in ('INFO','TEXT','MATL','SBAT','VDAT'):assert a.section(tag)==b.section(tag)
        assert a.section('VDAT')!=b.section('VDAT')
    for hair in (0,1):
        c=F.read_container((new/f'ui/creator/hair{hair}/c0000.dsa').read_bytes(),F.CHAR_MAGIC,F.CHAR_VERSION)
        assert [r[0]for r in c.section('ANIM',F.CHAR_ANIM)]==[0]
        # No other weapon or Hollow variants resident in the human preview.
        mats=c.section('MATL',F.MATERIAL)
        assert {m[7]-1 for m in mats} <= {0,1,2,3,4,5,6,7,8,9,24,25}

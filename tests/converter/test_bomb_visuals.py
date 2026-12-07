import os
from pathlib import Path
import pytest
from dsconv.bomb_fxr import Reader,value
from dsconv.bomb_visuals import bake,RECORD,FRAMES


def test_unknown_spline_is_not_silently_linear():
    with pytest.raises(ValueError,match='tangent'):
        value(dict(kind=8,times=[0,1],values=[0,1],tangents=[0,0,0,0]),.5)
    with pytest.raises(ValueError):Reader(b'FXR\0'+b'\0'*200)


def test_source_layers_have_motion_and_bounded_lifetime():
    game=os.environ.get('DS_GAME_ROOT')
    if not game:pytest.skip('local source required')
    from soulstruct.containers import Binder
    b=Binder.from_path(Path(game)/'sfx/FRPG_SfxBnd_CommonEffects.ffxbnd.dcx')
    for variant,ident in enumerate((22819,22859)):
        source=next(e.data for e in b.entries if e.name.endswith(f'f{ident:07}.ffx'))
        frames,report=bake(Reader(source),variant)
        assert len(frames)==FRAMES and not frames[-1]
        records=[RECORD.unpack(r) for f in frames for r in f]
        assert max(abs(r[0])+abs(r[1])+abs(r[2])for r in records)>.5
        assert any(r[-3]==1 for r in records) # actual source debris mesh instances
        assert {r[-6] for r in records}>={1,2,3,4,5,6}
        assert any(0<r[12]<255 for r in records) # source fade, not a solid proxy
        assert report['unsupported'][0]['texture']==1036
        assert bake(Reader(source),variant)==(frames,report)

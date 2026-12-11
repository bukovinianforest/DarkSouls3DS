"""Real-source numeric identity and deterministic export. No fabricated map IDs."""
import os
from pathlib import Path
import pytest
from dsconv.gameplay.undead_burg import extract, write_header


def test_source_first_bonfire_and_shared_seam(tmp_path):
    game=Path(os.environ.get('DS_SOURCE_ROOT',Path(__file__).resolve().parents[2]/'content/Dark Souls Remastered'))
    if not (game/'map/MapStudio/m10_01_00_00.msb').exists():
        pytest.skip('set DS_SOURCE_ROOT to the original DSR source')
    data=extract(game,tmp_path/'first')
    again=extract(game,tmp_path/'repeat')
    assert data==again
    assert data['entry']['entity']==1012960
    assert data['checkpoint']['entity']==1012962
    assert data['bonfire']['object']==1011962
    assert data['bonfire']['proxy']==1010962
    assert data['bonfire']['event']==11010008
    assert data['bonfire']['flag']==11010976
    parish=data['parish_bonfire']
    assert (parish['object'],parish['proxy'],parish['flag'],parish['event'])==(1011964,1010964,11010960,11010008)
    assert parish['checkpoint']['entity']==1012964
    assert data['counts']['characters']==174
    assert len(data['placements'])==174
    assert all(not row['supported'] for row in data['treasures'])
    write_header(data,tmp_path/'source.h')
    assert (tmp_path/'source.h').read_bytes()==(Path(__file__).resolve().parents[2]/'src/gameplay/progression/burg_source_tables.h').read_bytes()
    for row in data['fall_triggers']:assert row['hit_filter'] in (13,14,15)
    a,b=data['seam']['a'],data['seam']['b']
    assert 5.1<sum((x-y)**2 for x,y in zip(a,b))<5.6
    assert abs(a[1]-b[1])<.1
    assert data["seam"]["floor_join_gap"]<.2
    assert data["seam"]["floor_step"]<.15

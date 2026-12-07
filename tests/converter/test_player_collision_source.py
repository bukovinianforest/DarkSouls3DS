from pathlib import Path
from types import SimpleNamespace
import os
import pytest
from dsconv.player_collision_source import export_header, npc_only_parts


def test_only_source_npc_barriers_pass_player():
    msb = SimpleNamespace(collisions=[SimpleNamespace(name=f'h{i:02}', hit_filter_id=i) for i in range(24)])
    assert npc_only_parts(msb) == [('h11', 11), ('h19', 19)]


def test_actual_map_layer_header_is_deterministic():
    root = Path(__file__).resolve().parents[2]
    source = Path(os.environ.get('DS_SOURCE_ROOT', root / 'content/Dark Souls Remastered'))
    if not (source / 'map/MapStudio/m10_02_00_00.msb').is_file():
        pytest.skip('DSR source absent')
    text = export_header(source)
    assert text == export_header(source)
    assert text == (root / 'src/gameplay/core/player_collision_source.h').read_text()
    assert '{1002,"h7500B0_0000",11}' in text
    assert '{1001,"h7500B1",11}' in text

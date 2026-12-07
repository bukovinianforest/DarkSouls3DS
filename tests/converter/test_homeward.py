from pathlib import Path
import pytest
from dsconv.gameplay import homeward


def test_source_homeward(game_dir):
    data = homeward.extract(game_dir)
    assert (data['goods'], data['effect'], data['state'], data['clip']) == (330, 3220, 16, 7570)
    assert data['commit'] == pytest.approx(53 / 30)
    assert data['confirmation'] == 10010710 and not data['clear_souls']
    assert data['fallback']['entity'] == 1020980 and data['fallback']['map'] == 1002
    assert homeward.header(data) == (Path(__file__).parents[2] / 'src/gameplay/progression/homeward_source_tables.h').read_text()


def test_unknown_executable_refused(tmp_path):
    (tmp_path / 'DarkSoulsRemastered.exe').write_bytes(b'unreviewed')
    with pytest.raises(ValueError, match='unreviewed DSR executable'):
        homeward.extract(tmp_path)

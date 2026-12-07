from pathlib import Path
from dsconv.gameplay import fall_damage


def test_native_fall_bindings(game_dir):
    data = fall_damage.extract(game_dir)
    assert data['safe'] == 5 and data['lethal'] == 20
    assert data['divisor'] == 20 and data['exponent'] == 2
    assert data['weight_x'] == [1, 10, 30, 50, 100]
    assert data['weight_y'] == [1, 1, 0.949999988079071, 0.8999999761581421, 0.699999988079071]
    assert data['hurt_flag'] == 8 and data['fall_control_state'] == 47
    assert fall_damage.header(data) == (Path(__file__).parents[2]/'src/gameplay/combat/fall_source_tables.h').read_text()


def test_unknown_executable_refused(tmp_path):
    import pytest
    (tmp_path/'DarkSoulsRemastered.exe').write_bytes(b'not the reviewed executable')
    with pytest.raises(ValueError, match='unreviewed DSR executable'):
        fall_damage.extract(tmp_path)

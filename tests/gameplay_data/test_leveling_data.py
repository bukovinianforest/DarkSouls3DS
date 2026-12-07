"""Leveling tables are reproducible from the pinned local executable and GameParam."""
from pathlib import Path
from dsconv.gameplay import leveling


def test_native_leveling_tables(game_dir, tmp_path):
    data = leveling.extract(game_dir)
    assert data['knight'] == [14, 10, 10, 11, 11, 10, 9, 11]
    assert data['level'] == 5 and data['maximum_level'] == 711
    assert [data['cost'][n] for n in (6, 12, 13, 412, 700, 711)] == [741, 847, 1039, 1960719, 8432425, 8809590]
    assert len(data['cost_exceptions']) == 26
    assert all(a < b for a,b in zip(data['cost'][5:],data['cost'][6:]))
    assert sum(data['cost'][6:]) < 2**32
    assert [data['stamina'][n] for n in (10,11,22,40,99)] == [91,93,115,160,160]
    assert [data['hp'][n] for n in (14,15,30,50,99)] == [659,682,1100,1500,1900]
    assert data['equip_base'] == 40 and data['equip_per_end'] == 1
    assert data['defense_weights'][9] > data['defense_weights'][0]
    assert data['defense_weights'][29] > data['defense_weights'][20]
    output=tmp_path/'tables.h';leveling.write(data,output)
    expected=Path(__file__).resolve().parents[2]/'src/gameplay/progression/leveling_source_tables.h'
    assert output.read_bytes() == expected.read_bytes()

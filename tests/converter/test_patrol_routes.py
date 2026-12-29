"""The table of walking routes matches the map files, and the skeletons that roll carry the clip of their roll."""
from pathlib import Path

from dsconv.gameplay import map_encounters as M, patrol_routes as P

ROOT = Path(__file__).resolve().parents[2]


def test_the_committed_table_is_what_the_maps_say(game_dir, tmp_path, monkeypatch):
    out = tmp_path / "patrol.h"
    monkeypatch.setattr("sys.argv", ["patrol_routes", str(game_dir), str(out)])
    P.main()
    assert out.read_text() == (ROOT / "src/gameplay/ai/patrol_source_tables.h").read_text()


def test_skeletons_roll_into_a_strike(game_dir):
    tower = M.extract(game_dir, "m13_01_00_00")
    rolling = {a["model"] for a in tower["actors"] if any(c % 10000 == M.ROLL for c in a["attacks"])}
    assert rolling == {"c2900"}

"""Weapon-versus table: generated from the game, equal to the committed header."""
from pathlib import Path

from dsconv.gameplay import weapon_versus as WV

HEADER = Path(__file__).resolve().parents[2] / "src/gameplay/combat/weapon_versus_tables.h"


def test_header_is_up_to_date(game_dir):
    assert WV.header(WV.extract(game_dir)) == HEADER.read_text()


def test_weapons(game_dir):
    rows = {w[0]: w for w in WV.extract(game_dir)["weapons"]}
    assert abs(rows[100600][2] - 1.1) < 1e-6 and not rows[100600][5]
    assert rows[102000][5] and rows[403000][5]
    assert list(rows) == sorted(rows)


def test_npcs(game_dir):
    rows = dict(WV.extract(game_dir)["npcs"])
    assert rows[267000] == WV.GHOST
    assert rows[290020] == WV.SAINT | WV.UNDYING

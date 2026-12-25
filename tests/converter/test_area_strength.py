"""The strength of an area on the hand-written maps: the factors of the game's own effects, each row raised once."""
from pathlib import Path
import os
import pytest
from dsconv.gameplay import area_strength as A

ROOT = Path(__file__).resolve().parents[2]


@pytest.fixture(scope="module")
def rows():
    game = Path(os.environ.get("DS_SOURCE_ROOT", ROOT / "content/Dark Souls Remastered"))
    if not (game / "param/GameParam/GameParam.parambnd.dcx").exists():
        pytest.skip("original DSR source unavailable")
    return A.extract(game, ROOT / "src/gameplay")


def test_header_is_what_the_game_says(rows):
    assert A.header(rows) == (ROOT / "src/gameplay/combat/area_strength_source_tables.h").read_text()


def test_areas(rows):
    by = {r["npc"]: r for r in rows}
    rate = lambda npc: (round(by[npc]["health"][0], 3), round(by[npc]["attack"][0], 3), round(by[npc]["defense"][0], 3))
    assert rate(254010) == rate(225000) == (1, 1.125, 1)           # the Burg and its demon
    assert rate(250050) == rate(535000) == (1.2, 1.25, 1.27)       # the Parish and the gargoyles on its roof
    assert rate(250023) == (1.7, 1.7, 2.06)                        # the Asylum's return visit
    assert not by.keys() & {250020, 250021, 250022, 223200}        # its first visit is the bare row


def test_nobody_is_raised_twice(tmp_path):
    for name in (*A.BARE, *A.RAISED):
        (tmp_path / name).parent.mkdir(parents=True, exist_ok=True)
        (tmp_path / name).write_text((ROOT / "src/gameplay" / name).read_text())
    assert not A.variants(tmp_path, A.BARE).keys() & A.variants(tmp_path, A.RAISED).keys()
    assert {279000, 256000, 257001, 346000, 279070} <= A.variants(tmp_path, A.RAISED).keys()

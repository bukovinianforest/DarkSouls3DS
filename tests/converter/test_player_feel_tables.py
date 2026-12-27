"""Generated numbers of the player's feel: clip blends, the clips of a fall, the part of a blade that a wall stops."""
import os
import re
from pathlib import Path
from types import SimpleNamespace

import pytest

from dsconv import weapon_packs as W
from dsconv.gameplay import player_blend as B
from dsconv.gameplay import wall_contact as C

SRC = Path(__file__).resolve().parents[2] / "src/gameplay"
GAME = Path(os.environ.get("DS_SOURCE_ROOT", "/nonexistent"))
needs_game = pytest.mark.skipif(not (GAME / "chr").exists(), reason="DS_SOURCE_ROOT: the installed game")


def test_the_reaction_pack_holds_the_clips_of_a_fall():
    text = (SRC / "character/fall_landing.h").read_text()
    named = {int(v) for v in re.findall(r"k(?:Fall|Land)\w+=(\d{4})", text)}
    assert named == set(W.FALL_CLIPS) and named <= set(W.REACTION_CLIPS)


def test_blend_is_the_first_event_16_of_a_clip():
    event = lambda kind, start, end: SimpleNamespace(type=kind, start=start, end=end)
    taes = {0: {700: [event(0, 0, 1), event(16, 0, .0667)], 7110: [event(16, 0, .1)], 1: [event(16, 0, .2)], 5: []},
            23: {3000: [event(16, 0, .2)], 3300: [event(16, 0, .3)]}}
    assert B.blends(taes) == {700: 2, 7110: 3, 1: 6, 233000: 6, 233300: 9}
    assert B.rows({700: 2, 1: 6, 233300: 9}) == [(700, 2), (233300, 9)]       # the usual length is left out
    with pytest.raises(ValueError):
        B.blends({0: {1: [event(16, .5, 1)]}})


def test_root_volumes_of_an_attack():
    row = dict(mapHitType=0, hitSourceType=0)
    for i in range(4):
        row |= {f"hit{i}_hitType": 0, f"hit{i}_Radius": 0, f"hit{i}_DmyPoly1": -1, f"hit{i}_DmyPoly2": -1}
    blade = row | dict(hit0_Radius=.4, hit0_DmyPoly1=100, hit0_DmyPoly2=110)
    root = blade | dict(hit1_hitType=2, hit1_Radius=.2, hit1_DmyPoly1=120)
    assert C.roots(blade) == []
    assert C.roots(root) == [(120, 120, 20)]
    assert C.roots(root | dict(mapHitType=2)) == []                            # such an attack never meets the map
    with pytest.raises(ValueError):
        C.roots(root | dict(hit1_DmyPoly2=140))


def test_points_are_mirrored_like_the_converted_models():
    assert C.millimetres((.001, -.5, .003)) == (1, -500, -3)


@needs_game
def test_the_tables_are_what_the_game_says(tmp_path):
    for module, name in ((B, "character/blend_source_tables.h"), (C, "combat/wall_source_tables.h")):
        out = tmp_path / Path(name).name
        assert module.main(["--game-dir", str(GAME), "--output", str(out)]) == 0
        assert out.read_bytes() == (SRC / name).read_bytes()

"""Darkroot's map file is the one of stage 1, its models and shapes are those of stage 0 (KB 222, 236)."""
import re

import pytest

from conftest import ROOT
from dsconv import gamedir as D

FOREST, CASTLE = "m12_00_00_00", "m12_01_00_00"


def test_darkroot_mixes_two_folders(game_dir):
    s = D.find_map_sources(D.detect_game(game_dir), FOREST)
    assert (s.map_id, s.msb.stem, s.nvmbnd.parent.name) == (FOREST, "m12_00_00_01", "m12_00_00_01")
    assert s.hkx_hi.parent.name == s.hkx_lo.parent.name == FOREST and {p.parent.name for p in s.flvers.values()} == {FOREST}
    assert s.missing == []
    from soulstruct.darksouls1r.maps import MSB
    pieces = {p.model.name for p in MSB.from_path(s.msb).map_pieces}
    assert len(pieces) > 100 and pieces <= s.flvers.keys()
    other = D.find_map_sources(D.detect_game(game_dir), CASTLE)
    assert other.msb.stem == other.nvmbnd.name.split(".")[0] == CASTLE


# These read the map file of a hand-written map, which has no other stage.
HAND = {"merchant_camera.py", "player_collision_source.py", "talkers.py", "optional_humanoid.py", "crow_return.py", "treasure_visuals.py",
        "world_interactions.py", "burg_encounters.py", "firelink_lift.py", "cutscene_actor.py"}


def test_every_step_opens_the_same_map_file():
    """A step that made the path from the map's id itself would read a map file the game never opens."""
    files = [*(ROOT / "tools/asset_converter/dsconv").rglob("*.py"), *(ROOT / "tools/roadmap").glob("*.py")]
    from_an_id = re.compile(r"MapStudio.*(\{(?!B?\.?MAP\}|BURG\}|FIRELINK\})|/ ?\((?!MAP ))")
    assert [f"{p.name}:{n}" for p in files if p.name not in HAND | {"gamedir.py"}
            for n, line in enumerate(p.read_text(encoding="utf-8").splitlines(), 1) if from_an_id.search(line)] == []


def test_events_and_borders_come_from_it(game_dir):
    from dsconv import map_seams as S
    from dsconv.gameplay import map_events as E
    assert 1202008 in {r[0] for r in E.extract(game_dir, FOREST)["regions"]}    # the portal: event 11200006 waits in it
    links = S.connections(game_dir)
    assert "h0017B0" in links[FOREST, CASTLE] and not any("m12_00_00_01" in pair for pair in links)


def test_the_variant_is_no_map_of_its_own(game_dir):
    maps = D.playable_maps(game_dir)
    assert FOREST in maps and "m12_00_00_01" not in maps and len(maps) == 17

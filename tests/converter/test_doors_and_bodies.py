"""The doors of Firelink the map conversion leaves out and the posed corpses of the hand-written maps, from the owner's files."""
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "asset_converter"))

from dsconv import posed_bodies as PB  # noqa: E402
from dsconv.gamedir import map_file  # noqa: E402
from dsconv.gameplay import map_doors as MD  # noqa: E402


def layout(game_dir, map_id):
    from soulstruct.darksouls1r.maps import MSB
    return MSB.from_path(Path(game_dir) / map_file(map_id))


@pytest.mark.parametrize("map_id, count", [("m10_01_00_00", 25), ("m10_02_00_00", 16), ("m18_01_00_00", 5)])
def test_every_posed_corpse_is_named_once(game_dir, map_id, count):
    names = PB.bodies(layout(game_dir, map_id), map_id)
    assert len(names) == len(set(names)) == count and all(n[:5] in ("o0500", "o0502", "o0504") for n in names)


def test_the_doors_stand_in_the_files_the_step_reads(game_dir):
    for map_id, (name, entity, _) in ((MD.FIRELINK, MD.LIFT_ROOM), (MD.BURG, MD.AQUEDUCT)):
        part, = [o for o in layout(game_dir, map_id).objects if o.name == name and o.entity_id == entity]
        assert part.model.name == name[:5]


def test_a_corpse_is_not_appended_twice(game_dir):
    from dsconv import formats as F
    scenes = sorted((ROOT / "out").glob("*/w/maps/m10_02_00_00/scene.dsm"))
    if not scenes:
        pytest.skip("no converted map at hand")
    data = scenes[-1].read_bytes()
    a = F.read_container(data, F.SCENE_MAGIC, F.SCENE_VERSION)
    body = next(n for n in (p[0].split(b"\0")[0].decode() for p in a.section("PART", F.PART)) if n.startswith("o0500"))
    with pytest.raises(ValueError, match="in the scene already"):
        PB.append(data, data, [body])

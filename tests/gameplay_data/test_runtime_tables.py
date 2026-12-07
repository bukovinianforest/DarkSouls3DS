"""The generated C++ tables (src/gameplay/progression/asylum_source_tables.h) match the committed datasets."""
import pytest
import json

from conftest import DATA_DIR, ROOT
from dsconv.gameplay import runtime_tables as T


@pytest.fixture(scope="module")
def loaded():
    return T.load(DATA_DIR)


def test_header_is_up_to_date(loaded):
    header = ROOT / "src" / "gameplay" / "progression" / "asylum_source_tables.h"
    assert header.read_text(encoding="utf-8") == T.render(*loaded), \
        "regenerate with: cd tools/asset_converter && python -m dsconv.gameplay.runtime_tables"


def test_player_resources_source_snapshot():
    from dsconv.gameplay.player_resources import header
    data = json.loads((DATA_DIR / "player_resources.json").read_text())
    assert (ROOT / "src/gameplay/progression/player_source_tables.h").read_text() == header(data)
    assert data["knight"]["slots"]["equip_Wep_Right"] == 202000
    assert data["knight"]["slots"]["equip_Wep_Left"] == 1452000
    assert data["arrow"]["bullet_id"] == 25000
    assert data["arrow"]["bullet"]["atkId_Bullet"] == 25000
    assert data["arrow"]["attack"]["isArrowAtk"] == 1
    for clip in ("23000", "23001"):
        event, = data["arrow"]["clips"][clip]
        assert event["time"] == pytest.approx(53 / 30)
        assert event["parameters"][:3] == [30, 0, 300]


def test_regions_use_base_anchoring_inputs(loaded):
    data, _ = loaded
    regions = {r["entity"]: r for r in T.regions(data)}
    exit_region = regions[1812000]
    # MSB box 5 x 10 x 5 at y 210; the runtime keeps the translate as the box base.
    assert (exit_region["y"], exit_region["height"], exit_region["hx"], exit_region["hz"]) == (210.0, 5.0, 2.5, 5.0)
    assert regions[1812400]["shape"] == "Sphere" and regions[1812400]["radius"] == 2.5
    # 90-degree anchors swap width and depth; both are 1 m cubes.
    assert regions[1812600]["hx"] == regions[1812600]["hz"] == 0.5


def test_rotated_volume_is_rejected(loaded):
    data, _ = loaded
    import copy
    broken = copy.deepcopy(data)
    for rec in T._walk(broken["level_exit"]):
        if rec.get("entity") == 1812000 and rec.get("msb_type") == "Region":
            rec["rotation_msb"] = [0.0, 30.0, 0.0]
    with pytest.raises(T.TableError):
        T.regions(broken)


def test_lot_rows_cover_the_route(loaded):
    data, _ = loaded
    rows = {r["lot"]: r for r in T.lot_rows(data)}
    assert rows[1080]["next"] == 1081 and rows[1081]["next"] == 1082 and rows[1082]["next"] == 0
    assert rows[2660]["next"] == 2661 and rows[2661]["items"] == [("weapon", 852000, 1)]
    assert rows[1810000]["items"] == [("goods", 2010, 1)] and rows[1810000]["flag"] == 51810000
    assert rows[9000]["flag"] == 0
    # MSB treasure 1811613 holds lots 1810220 and 1810221 (one getItemFlagId).
    assert rows[1810220]["next"] == 1810221 and rows[1810221]["flag"] == rows[1810220]["flag"]


def test_doors_and_bonfires(loaded):
    data, _ = loaded
    doors = {d["object"]: d for d in T.doors(data)}
    assert doors[1811103]["kind"] == "Goods" and doors[1811103]["id"] == 2010
    assert doors[1811110]["obj_act"] == 11810110 and doors[1811110]["id"] == 2011
    assert doors[1811110]["dialog"] == 10010870
    assert all(doors[o]["constructor_disables"] for o in (1811100, 1811101, 1811102))
    assert {(b["object"], b["flag"], b["spawn"]) for b in T.bonfires(data)} == {
        (1811960, 11810992, 1812960), (1811961, 11810984, 1812961)}


def test_boss_source_policy():
    from dsconv.gameplay.boss_ai import header
    data=json.loads((DATA_DIR/'boss_ai.json').read_text())
    assert (ROOT/'src/gameplay/boss/boss_source_tables.h').read_text()==header(data)
    assert [b['minimum_distance'] for b in data['bands']]==[11.5,7,4.2,1.5,0]
    assert all(sum(b['weights'].values())==100 for b in data['bands'])
    assert {a['act']:a['clips'] for a in data['actions']}[2]==[3002,3011,3012]

"""Source chain for the one supported Asylum consumable soul; no runtime state injection."""
import hashlib
import json

from conftest import ROOT
from dsconv.gameplay.player_resources import extract, header


def test_player_resource_header_matches_snapshot():
    data = json.loads((ROOT / "data/gameplay/asylum/player_resources.json").read_text())
    assert header(data) == (ROOT / "src/gameplay/progression/player_source_tables.h").read_text()
    assert data["estus"] == {"goods":201,"effect":3020,"changeHpPoint":-300,"source_heal":300,
                             "changeHpRate":0.0,"effectEndurance":0.0}
    assert data['roll'] == {'esd_machine':1,'states':[32,33,35,34],'move_param':0,
                            'clips':[700,701,702,703],'cost':30,'minimum_stamina':10,'minimum_exclusive':True,
                            'negative_stamina_esd_machine':0,'negative_stamina_states':[0]}
    assert data["soul_item"] == {
        "goods": 400, "name": "Soul of a Lost Undead", "goods_use_anim": 9,
        "effect": 3270, "souls": 200, "clip": 7501, "consume_time": 1.899999976158142,
        "esd_machine": 1, "esd_state": 15,
    }
    assert data["map_treasures"] == [{
        "part":"o0500_0007", "entity":-1, "lot":1810070, "flag":51810070, "goods":400, "count":1, "after":0,
        "position_msb":[12.75,199.22999572753906,-58.95000076293945],
        "position_runtime":[12.75,199.22999572753906,58.95000076293945],
    }, {   # the Peculiar Doll: it lies there from the second visit on
        "part":"o0500_0008", "entity":1811650, "lot":1810080, "flag":51810080, "goods":384, "count":1, "after":11810000,
        "position_msb":[-13.649999618530273,184.94000244140625,-47.2599983215332],
        "position_runtime":[-13.649999618530273,184.94000244140625,47.2599983215332],
    }]


def test_soul_source_chain_and_determinism(game_dir):
    data = extract(game_dir)
    assert data == extract(game_dir)
    snapshot = json.loads((ROOT / "data/gameplay/asylum/player_resources.json").read_text())
    assert data == snapshot
    for source in data["source_files"]:
        assert hashlib.sha256((game_dir / source["file"]).read_bytes()).hexdigest() == source["sha256"]

"""The committed Asylum datasets: structure (always) and agreement with the game files (when present)."""
import json

import pytest

from conftest import DATASETS
from dsconv.gameplay import LABELS, SCHEMA
from dsconv.gameplay.extract import dump
from dsconv.gameplay.validate import shortest_route, validate


def walk(data, path=""):
    if isinstance(data, dict):
        yield path, data
        for k, v in data.items():
            yield from walk(v, f"{path}.{k}")
    elif isinstance(data, list):
        for i, v in enumerate(data):
            yield from walk(v, f"{path}[{i}]")


# --- without game files ---------------------------------------------------------------------

def test_headers(committed):
    for name, d in committed.items():
        assert d["schema"] == SCHEMA and d["dataset"] == name and d["map"] == "m18_01_00_00"
        assert d["sources"] and all(len(s["sha256"]) == 64 for s in d["sources"])
        assert {"generator", "soulstruct"} <= d["generator"].keys()


def test_every_provenance_is_labelled_and_sourced(committed):
    n = 0
    for name, d in committed.items():
        for path, node in walk(d):
            p = node.get("provenance")
            if isinstance(p, dict):
                n += 1
                assert p["label"] in LABELS, (name, path)
                assert isinstance(p["sources"], list), (name, path)
                if p["label"] != "UNKNOWN":
                    assert p["sources"], (name, path)
                for s in p["sources"]:
                    assert s["file"] and s["record"], (name, path)
                rules = [p["rule"]] if isinstance(p.get("rule"), str) else p.get("rule", [])
                for r in rules:
                    assert r in d["rules"], (name, path, r)
                    # a record is never stronger than a rule it depends on
                    assert STRENGTH[p["label"]] <= STRENGTH[d["rules"][r].split(":")[0].split()[0]], (name, path, r)
    assert n > 300


STRENGTH = {"CONFIRMED": 3, "DERIVED": 2, "INFERRED": 1, "UNKNOWN": 0}


def test_no_game_text_in_committed_data(committed):
    for name, d in committed.items():
        text = json.dumps(d, ensure_ascii=False)
        assert text.isascii(), name
        for path, node in walk(d):
            assert "message" not in node.get("args", {}), (name, path)    # talk debug labels stay local
    oscar = committed["oscar"]["talk"]
    assert all("condition" not in t for s in oscar["states"] for t in s["transitions"])


def test_validator_passes(committed):
    r = validate(committed["progression"])
    assert r["ok"], r["errors"]
    assert r["stats"]["dead_end_states"] == 0 and not r["stats"]["truncated"]
    main = r["stats"]["shortest_path_through_all_required"]
    for step in ("pick_dungeon_cell_key", "open_cell_door", "first_encounter", "escape_first_encounter",
                 "pass_light_wall_cp1", "open_f2_east_door", "defeat_asylum_demon", "open_exit_door", "exit_to_firelink"):
        assert step in main
    assert main.index("first_encounter") < main.index("escape_first_encounter") < main.index("defeat_asylum_demon")


OSCAR_NODES = {"oscar_first_talk", "oscar_accept", "oscar_second_gift", "oscar_farewell", "oscar_refuse",
               "kill_oscar", "loot_oscar_corpse"}


def test_oscar_keys_without_reloads(committed):
    """The routing documented in OSCAR_ENCOUNTER.md: without dying or resting the exit needs Oscar (his gift
    or his corpse); the only route around him dies before the escape, which depends on object states after a
    reload that the files do not encode."""
    prog = committed["progression"]
    assert validate(prog)["stats"]["shortest_path_without_reload"] is not None
    assert shortest_route(prog, skip=OSCAR_NODES, reloads=False) is None
    around = shortest_route(prog, skip=OSCAR_NODES)
    assert around is not None and around.index("death") < around.index("escape_first_encounter")


def test_preserved_ids(committed):
    items = committed["items"]
    key = next(t for t in items["treasures"] if t["part_entity"] == 1811600)
    assert key["lots"][0]["lot"] == 1810000 and key["lots"][0]["get_item_flag"] == 51810000
    assert key["lots"][0]["slots"][0]["item"] == 2010
    door = next(d for d in items["doors"] if d["object"]["entity"] == 1811103)
    assert door["opened_flag"] == 11810103 and door["requirement"] == {"kind": "goods", "id": 2010}


def test_boss_ids(committed):
    b = committed["asylum_demon_events"]
    v = b["verified_ids"]
    assert all(x["ok"] for x in v.values())
    assert b["boss"]["model"] == "c2232" and b["boss"]["npc"]["hp"] == 813
    assert v["death_2200"]["label"] == "INFERRED" and v["dead_pose_2250"]["label"] == "INFERRED"
    assert b["tae"]["attack_windows"]["3000"][0]["start_s"] == 1.7
    assert b["boss"]["game_area_param"]["bonusSoul_single"] == 2000


def test_oscar_is_not_an_encounter(committed):
    o = committed["oscar"]
    assert o["combat"]["hostile_event_started"] is False
    assert [g["lot"]["lot"] for g in o["gifts"]] == [1082, 1080]
    missing = [c for c in o["talk"]["conversations"] if not c["exists"]]
    assert [c["talk_param"] for c in missing] == [12000009]
    assert missing[0]["provenance"]["label"] == "UNKNOWN"


def test_unknowns_stay_null(committed):
    assert committed["oscar"]["combat"]["ai_behaviour"] is None
    assert committed["bonfires"]["death"]["bloodstain_and_soul_loss"] is None


# --- with game files ------------------------------------------------------------------------

def test_regenerated_equals_committed(regenerated, committed):
    for name in DATASETS:
        assert dump(regenerated[name]) == dump(committed[name]), name


def test_claims_hold_against_the_files(context):
    """Spot checks read straight from the decoded files, independent of the dataset builders."""
    from dsconv.gameplay import event_data as E
    ev = context.ev
    assert E.find(ev.event(11810001).calls, "EnableFlag", flag=16)
    assert E.find(ev.event(11810310).calls, "SetStandbyAnimationSettings", standby_animation=9000)
    assert E.find(ev.resolved(ev.instance(11810100, 3)), "EnableFlag", flag=11810103)
    assert not ev.instances_of(11810510)                       # the hostile-turn event is never started
    assert context.row("NpcParam", 223200)["hp"] == 813
    assert context.row("ItemLotParam", 1810000)["lotItemId01"] == 2010
    assert 12000009 not in context.tables["TalkParam"].rows

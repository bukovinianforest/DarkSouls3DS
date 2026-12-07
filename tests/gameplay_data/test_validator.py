"""Progression validator on small hand-made graphs (no game files): one test per rule."""
import copy

from dsconv.gameplay.validate import validate


def graph():
    """cell -(door, needs key)-> hall -> exit. The key is a pickup in the cell."""
    return {
        "start_area": "cell", "goal": "exit",
        "initial": {"area": "cell", "flags_on": [], "items": []},
        "areas": [{"id": "cell"}, {"id": "hall"}, {"id": "out"}],
        "edges": [
            {"id": "door", "from": "cell", "to": "hall", "two_way": True, "requires": {"flags_on": [100]}},
            {"id": "gate", "from": "hall", "to": "out", "two_way": True, "requires": {}},
        ],
        "lots": {"10": {"chain": [{"lot": 10, "flag": 500, "items": [["goods", 1, 1]]}]}},
        "nodes": [
            {"id": "key", "area": "cell", "reward_lots": [10], "required": True},
            {"id": "open", "area": "cell", "requires": {"items": [["goods", 1]]}, "sets": [100], "once_flag": 100,
             "required": True},
            {"id": "exit", "area": "out", "forced": True, "goal": True, "sets": [999], "once_flag": 999},
        ],
    }


def codes(report, kind="errors"):
    return [e["code"] for e in report[kind]]


def node(g, nid):
    return next(n for n in g["nodes"] if n["id"] == nid)


def test_valid_graph():
    r = validate(graph())
    assert r["ok"], r["errors"]
    assert r["stats"]["shortest_path_to_goal"] == ["key", "open", "exit"]
    assert r["stats"]["dead_end_states"] == 0


def test_duplicate_ids():
    g = graph()
    g["nodes"].append(copy.deepcopy(g["nodes"][0]))
    g["areas"].append({"id": "hall"})
    assert codes(validate(g)).count("duplicate_id") == 2


def test_dangling_references():
    g = graph()
    g["edges"].append({"id": "x", "from": "hall", "to": "nowhere", "requires": {}})
    node(g, "key")["reward_lots"] = [11]
    g["nodes"].append({"id": "y", "area": "attic"})
    g["nodes"].append({"id": "z", "requires": {"nodes": ["ghost"]}})
    assert codes(validate(g)).count("dangling_reference") == 4


def test_missing_flag_writer_and_item_source():
    g = graph()
    node(g, "open")["requires"] = {"items": [["goods", 2]], "flags_on": [123]}
    c = codes(validate(g))
    assert c.count("missing_reference") == 2


def test_contradictory_conditions():
    g = graph()
    node(g, "open")["requires"] = {"items": [["goods", 1]], "flags_on": [500], "flags_off": [500]}
    node(g, "key")["requires_any"] = [{"flags_on": [100], "flags_off": [100]}]
    node(g, "exit")["requires"] = {"flags_on": [999]}          # its own once_flag
    c = codes(validate(g))
    assert c.count("contradictory_condition") == 3


def test_contradictory_effect():
    g = graph()
    node(g, "open")["clears"] = [100]
    assert "contradictory_effect" in codes(validate(g))


def test_unreachable_required_and_optional():
    g = graph()
    g["nodes"].append({"id": "lever", "area": "hall", "requires": {"flags_on": [500], "flags_off": [500]}})
    node(g, "open")["requires"] = {"items": [["goods", 1]], "flags_off": [500]}   # the key sets 500
    r = validate(g)
    assert "unreachable_required" in codes(r)          # open, then exit, can never fire
    assert "goal_unreachable" in codes(r)
    g2 = graph()
    g2["areas"].append({"id": "attic"})
    g2["nodes"].append({"id": "chest", "area": "attic"})
    assert "unreachable_optional" in codes(validate(g2), "warnings")


def test_dead_end():
    """Breaking the door before it is opened makes the goal unreachable."""
    g = graph()
    g["edges"][0]["requires"] = {"flags_on": [100], "flags_off": [200]}
    g["nodes"].append({"id": "break_door", "area": "cell", "sets": [200], "once_flag": 200})
    r = validate(g)
    assert "dead_end" in codes(r)
    assert r["stats"]["dead_end_states"] > 0
    assert any("break_door" in e.get("path", []) for e in r["errors"] if e["code"] == "dead_end")


def test_conflicting_object_state():
    g = graph()
    g["nodes"] += [
        {"id": "lever_up", "area": "hall", "repeatable": True, "objects": [{"entity": 7, "aspect": "animation", "value": 1}]},
        {"id": "lever_down", "area": "hall", "repeatable": True, "objects": [{"entity": 7, "aspect": "animation", "value": 3}]},
        {"id": "other_aspect", "area": "hall", "repeatable": True, "objects": [{"entity": 7, "aspect": "enabled", "value": False}]},
    ]
    r = validate(g)
    conflicts = [e for e in r["errors"] if e["code"] == "conflicting_object_state"]
    assert len(conflicts) == 1 and sorted(conflicts[0]["nodes"]) == ["lever_down", "lever_up"]


def test_order_fixed_by_flags_is_not_a_conflict():
    g = graph()
    g["nodes"] += [
        {"id": "close", "area": "hall", "requires": {"flags_off": [300]}, "repeatable": True,
         "objects": [{"entity": 7, "aspect": "animation", "value": 3}]},
        {"id": "boss", "area": "hall", "requires": {"flags_off": [300]}, "sets": [300], "once_flag": 300,
         "objects": [{"entity": 7, "aspect": "animation", "value": 1}]},
    ]
    assert "conflicting_object_state" not in codes(validate(g))


def test_repeatable_reward_without_flag():
    g = graph()
    g["lots"]["20"] = {"chain": [{"lot": 20, "flag": None, "items": [["goods", 9, 1]]}]}
    g["nodes"].append({"id": "shrine", "area": "hall", "repeatable": True, "reward_lots": [20]})
    assert "repeatable_reward" in codes(validate(g))
    g["lots"]["20"]["chain"][0]["flag"] = 600
    assert "repeatable_reward" not in codes(validate(g))


def test_lot_chain_rows_skip_on_their_flag():
    """Like 11810300: a pre-set item flag makes the chain skip that row and give the next."""
    g = graph()
    g["lots"]["10"]["chain"] = [{"lot": 10, "flag": 500, "items": [["goods", 5, 1]]},
                                {"lot": 11, "flag": 501, "items": [["goods", 1, 1]]}]
    g["initial"]["flags_on"] = [500]
    assert validate(g)["ok"]                 # goods 1 comes from the second row
    g["initial"]["flags_on"] = [500, 501]
    r = validate(g)
    assert "goal_unreachable" in codes(r)


def test_forced_trigger_and_death_respawn():
    """Entering the hall fires a forced trap that drops the player into a pit; dying returns to the
    respawn point and the map_load node re-arms the trap."""
    g = graph()
    g["areas"].append({"id": "pit"})
    g["edges"].append({"id": "climb", "from": "pit", "to": "hall", "requires": {"flags_on": [701]}})
    g["nodes"] += [
        {"id": "trap", "area": "hall", "forced": True, "requires": {"flags_off": [700]}, "sets": [700], "repeatable": True},
        {"id": "reload", "kind": "map_load", "requires": {"flags_on": [700]}, "clears": [700], "repeatable": True},
        {"id": "rope", "area": "cell", "sets": [701], "once_flag": 701},
    ]
    r = validate(g)
    assert r["ok"], r["errors"]
    assert "trap" in r["stats"]["shortest_path_to_goal"]


def test_rest_moves_respawn():
    g = graph()
    g["nodes"].append({"id": "rest", "kind": "rest", "area": "hall", "repeatable": True, "respawn_at": "hall"})
    r = validate(g)
    assert r["ok"], r["errors"]


def test_independent_nodes_are_skipped_but_checked():
    g = graph()
    g["nodes"].append({"id": "flavour", "area": "hall", "sets": [800], "once_flag": 800})
    r = validate(g)
    assert "flavour" in r["stats"]["independent_nodes"]
    assert "unreachable_optional" not in codes(r, "warnings")

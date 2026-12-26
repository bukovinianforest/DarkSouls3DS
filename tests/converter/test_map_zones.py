"""Parts of a map that load by themselves: what a zone keeps, whose events it runs and where its floors end."""
from types import SimpleNamespace

import numpy as np
import pytest
from dsconv import emevd as V, formats as F, map_seams as S, map_zones as Z
from dsconv.collision import source_filter_flags
from test_world_state import collision_file, quad

LOWER = "m10_03_00_00"


def collision(*parts):
    """CollisionData-like object from (name, hit filter, triangles)."""
    v = np.array([p for _, _, t in parts for tri in t for p in tri], float)
    return SimpleNamespace(vertices=v, triangles=np.arange(len(v)).reshape(-1, 3),
                           tri_part=np.concatenate([np.full(len(t), i) for i, (_, _, t) in enumerate(parts)]),
                           parts=[SimpleNamespace(name=n, flags=source_filter_flags(f)) for n, f, _ in parts])


def test_a_part_belongs_to_the_highest_solid_floor_under_it():
    floors = Z._Floors(collision(("low", 8, quad(0, 10, 0, 10, 0)), ("high", 8, quad(0, 10, 0, 10, 4)),
                                 ("kill plane", 9, quad(0, 10, 0, 10, 5.5)), ("wall", 8, [[(0, 0, 0), (0, 9, 0), (0, 0, 9)]])))
    assert floors.at(np.array([5, 5, 5])) == "high" and floors.at(np.array([5, 2.5, 5])) == "low"
    assert floors.at(np.array([5, 3.5, 5])) == "high"          # a step up
    assert floors.at(np.array([11, 0.5, 5])) == "low"          # beside its edge, like a door in a wall
    assert floors.at(np.array([20, 0, 5])) is None
    assert floors.around(frozenset({"low"})) == {"low", "wall"} and floors.around(frozenset({"high"})) == {"high", "kill plane", "wall", "low"}


def test_the_other_sides_floors_are_flagged_in_both_files(tmp_path, monkeypatch):
    monkeypatch.setitem(Z.ZONES, "m99_01_00_00", Z.Zone("m99_00_00_00", frozenset({"low"}), frozenset({"low"}), frozenset({"up"}), (0, 0, 0, 0)))
    hit = source_filter_flags(8)
    data = collision_file(tmp_path, ("up", hit, quad(-6, 0, -1, 1, 0)), ("low", hit, quad(0, 6, -1, 1, 0)),
                          ("crate", F.COLL_PART_OBJECT, quad(1, 2, -1, 1, 1)), ("~old", hit | F.COLL_PART_NEIGHBOUR, quad(6, 7, 0, 1, 0)))

    def other(blob):
        return {p[0].rstrip(b"\0").decode() for p in F.read_collision(blob).section("CPRT", F.COLL_PART) if p[-1] & F.COLL_PART_OTHER_ZONE}
    whole, zone = Z.mark(data, "m99_00_00_00"), Z.mark(data, "m99_01_00_00")
    assert other(whole) == {"low"} and other(zone) == {"up"} and other(Z.mark(data, "m10_02_00_00")) == set()
    assert Z.mark(Z.mark(whole, "m99_01_00_00"), "m99_00_00_00") == whole   # repeats, and follows the name
    # One border each way between them, although both files hold both floors.
    a, b = S.floors(whole), S.floors(zone)
    to_zone, = S.meet(a, b, {"up"}, {"low"})
    to_whole, = S.meet(b, a, {"low"}, {"up"})
    assert np.array(to_zone["triangles"])[..., 0].max() == 6 and np.array(to_whole["triangles"])[..., 0].min() == -6


@pytest.fixture(scope="module")
def lower(game_dir):
    return Z.layout(game_dir, LOWER)


def test_the_lower_burg_has_its_own_roster(lower, tmp_path):
    msb, kept = lower
    models = [c.model.name for c in msb.characters]
    assert (models.count("c2520"), models.count("c3340"), models.count("c2240"), models.count("c2500")) == (10, 9, 1, 8)
    assert not {"c2540", "c2250", "c5350", "c3430"} & set(models)            # the upper streets, Taurus, the church, the dragon
    entities = {int(o.entity_id) for o in msb.objects}
    assert {1011790, 1011306, 1011317, *range(1011250, 1011256)} <= entities and 1011148 not in entities
    assert kept["collisions"][0] < kept["collisions"][1] and kept["map_pieces"][0] < kept["map_pieces"][1]
    assert {c.name for c in msb.collisions} > Z.ZONES[LOWER].floors
    assert kept["map_pieces"][0] < 60                                        # only what its floors see (draw groups)
    start, = msb.player_starts                                               # a game left here goes on at the stairs
    assert tuple(start.translate) == Z.ZONES[LOWER].start[:3]
    assert len(msb.navmeshes) == 16
    msb.write(tmp_path / "zone.msb")                                         # no reference to a part that went
    from soulstruct.darksouls1r.maps import MSB
    assert [c.name for c in MSB.from_path(tmp_path / "zone.msb").characters] == [c.name for c in msb.characters]


def test_a_zone_runs_the_events_that_happen_in_it(game_dir):
    events = V.load(V.script_path(game_dir, Z.base_map(LOWER)))
    every = V.instances(events)
    own = {(i.event, i.slot) for i in Z.own_events(game_dir, LOWER, events, every)}
    assert {(0, 0), (11015370, 0), (11015372, 0), (11010902, 0), *((11010130, k) for k in range(6))} <= own
    assert (11010901, 0) in {(i.event, i.slot) for i in every} - own         # the Taurus Demon
    assert Z.own_events(game_dir, "m10_00_00_00", events, every) is every


def test_connections_of_a_zone(game_dir):
    links = S.connections(game_dir)
    assert links[LOWER, "m10_00_00_00"] == links["m10_01_00_00", "m10_00_00_00"]
    assert links[LOWER, "m10_01_00_00"] == {"h1104B1"} and "h1067B1" in links["m10_01_00_00", LOWER]


VISIT = "m18_02_00_00"


def test_a_visit_keeps_the_whole_layout_but_the_characters_that_are_gone(game_dir):
    zone = Z.ZONES[VISIT]
    assert zone.visit and Z.base_map(VISIT) == "m18_01_00_00" and not zone.floors and not zone.border and not zone.beyond
    msb, kept = Z.layout(game_dir, VISIT)
    from soulstruct.darksouls1r.maps import MSB
    whole = MSB.from_path(game_dir / Z.map_file("m18_01_00_00"))
    before = {int(c.entity_id) for c in whole.characters}
    after = {int(c.entity_id) for c in msb.characters}
    assert zone.left <= before and before - after == zone.left and not after & zone.left
    assert kept == dict(characters=[len(msb.characters), len(whole.characters)])
    for name in ("objects", "collisions", "map_pieces", "regions", "navmeshes"):
        assert [p.name for p in getattr(msb, name)] == [p.name for p in getattr(whole, name)]
    start, = list(msb.player_starts)[:1]
    assert tuple(start.translate) == zone.start[:3]


def test_a_visit_runs_without_the_events_the_runtime_has_code_for(game_dir, tmp_path):
    from dsconv.gameplay import map_events as M
    game = tmp_path / "game"
    Z.overlay(game_dir, game, [VISIT])
    events, instances, _, _ = M.script(game, VISIT)
    for event in Z.ZONES[VISIT].without:
        assert event in events and not events[event].instructions
    assert any(i.event not in Z.ZONES[VISIT].without for i in instances)


def test_the_flags_of_the_second_visit_are_in_the_world(game_dir):
    from dsconv.gameplay import world_flags
    flags = set(world_flags.extract(game_dir))
    assert {11810900, 61810104} <= flags

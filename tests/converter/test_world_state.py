"""Bonfires of every map and the walkable borders between maps."""
import dataclasses
from pathlib import Path
import struct

import numpy as np
import pytest
from dsconv import formats as F, map_seams as S
from dsconv.gameplay import burg_taurus_route, firelink_lift, world_bonfires


def test_world_bonfires_match_the_committed_table(game_dir):
    data = world_bonfires.extract(game_dir)
    table = Path(__file__).parents[2] / "src/gameplay/progression/world_bonfire_tables.h"
    assert world_bonfires.header(data) == table.read_text()


def quad(x0, x1, z0, z1, y):
    a, b, c, d = (x0, y, z0), (x1, y, z0), (x1, y, z1), (x0, y, z1)
    return [[a, b, c], [a, c, d]]


def floor_map(*quads, name="h0"):
    t = np.array([t for q in quads for t in q], float)
    return dict(triangles=t, part=np.zeros(len(t), int), names=[name], floor=np.ones(len(t), bool))


def test_floors_that_meet_make_one_border_in_each_direction():
    a, b = floor_map(quad(-6, 0, -1, 1, 0)), floor_map(quad(0.05, 6, -1, 1, 0.1))
    to_b, = S.meet(a, b, {"h0"}, {"h0"})
    to_a, = S.meet(b, a, {"h0"}, {"h0"})
    assert to_b["contact"][0][0] > 0 > to_a["contact"][1][0] - 0.2
    for s, x in ((to_b, 0.3), (to_a, -0.3)):
        assert (s["lo"] <= (x, 0, 0)).all() and (s["hi"] >= (x, 0, 0)).all() and len(s["triangles"]) == 2


@pytest.mark.parametrize("other", [quad(2, 6, -1, 1, 0), quad(0.05, 6, -1, 1, 1.2), quad(-6, 0, -1, 1, 0.1)],
                         ids=["2 m away", "1.2 m higher", "the same floor in both maps"])
def test_floors_that_do_not_meet_make_no_border(other):
    assert not S.meet(floor_map(quad(-6, 0, -1, 1, 0)), floor_map(other), {"h0"}, {"h0"})


def test_seam_file_layout():
    s = dict(map=1400, lo=np.array([-1, -2, -3.]), hi=np.array([1, 2, 3.]), triangles=np.array(quad(0, 1, 0, 1, 5), float))
    c = F.read_container(S.pack([s, s]), F.SEAM_MAGIC, F.SEAM_VERSION)
    rows = c.section("SEAM", F.MAP_SEAM)
    assert rows == [(1400, -1, -2, -3, 1, 2, 3, 0, 2), (1400, -1, -2, -3, 1, 2, 3, 2, 2)]
    assert len(c.section("TRIS", F.SEAM_TRIANGLE)) == 4 and struct.calcsize(F.MAP_SEAM.format) == 36


def test_connections_name_both_sides(game_dir):
    links = S.connections(game_dir)
    assert "h0054B0" in {n[:7] for n in links["m10_00_00_00", "m14_00_00_00"]}
    assert ("m14_00_00_00", "m10_00_00_00") in links and ("m10_01_00_00", "m15_00_00_00") in links


def collision_file(tmp_path, *parts):
    """collision.dsc bytes from (name, flags, triangles) parts."""
    from dsconv import collision as C
    data = C.CollisionData()
    for i, (name, flags, triangles) in enumerate(parts):
        v = np.array(triangles, np.float32).reshape(-1, 3)
        data.triangles = np.concatenate([data.triangles, np.arange(len(v), dtype=np.uint32).reshape(-1, 3) + len(data.vertices)])
        data.vertices = np.concatenate([data.vertices, v])
        n = len(v) // 3
        data.tri_part = np.concatenate([data.tri_part, np.full(n, i, np.uint16)])
        data.tri_material = np.concatenate([data.tri_material, np.zeros(n, np.uint8)])
        data.tri_flags = np.concatenate([data.tri_flags, np.ones(n, np.uint8)])
        data.parts.append(C.CollisionPart(name, [1, 0, 0, 0], [0] * 4, None, v.min(0), v.max(0), flags))
    C.write_collision(data, {}, tmp_path / "c.dsc")
    return (tmp_path / "c.dsc").read_bytes()


def test_a_border_borrows_the_neighbours_walls_and_floor(tmp_path):
    def hit(f):
        return F.COLL_PART_SOURCE_FILTER | f << F.COLL_PART_FILTER_SHIFT
    shared, wall = quad(-1, 0, -1, 1, 0), [[(0, 0, 1), (9, 0, 1), (0, 3, 1)]]
    own = collision_file(tmp_path, ("h0A", hit(8), quad(-20, -1, -1, 1, 0) + shared))
    other = collision_file(
        tmp_path, ("h0B", hit(8), shared + quad(0, 5, -1, 1, 0) + wall), ("h1B", hit(8), quad(30, 40, -1, 1, 0)),
        ("h2B", hit(9), quad(0, 5, -1, 1, 1)), ("door", F.COLL_PART_OBJECT | F.COLL_PART_DOOR, wall))
    seam = dict(contact=(np.zeros(3), np.zeros(3)))
    args = [(other, [seam])], 4, lambda _collision, bvh: bvh
    out, bvh, added = S.borrow(own, *args)
    c = F.read_collision(out)
    parts = c.section("CPRT", F.COLL_PART)
    # The floor and the wall; not the floor both maps have, the far part, the water or the door.
    assert added == 3 and [p[0].rstrip(b"\0") for p in parts] == [b"h0A", b"~h0B"]
    assert parts[1][-1] == hit(8) | F.COLL_PART_NEIGHBOUR and not any(parts[1][1:9]) and parts[1][9] == -1
    assert S.borrow(out, *args) == (out, bvh, 3)          # repeating the step changes nothing
    assert not S.floors(out)["solid"][4:].any()           # and a borrowed floor never makes a border
    assert S.plain(out) != out and S.plain(own) == own
    kept = F.read_collision(S.plain(out))                 # the props' step starts from the map's own parts
    assert [p[0].rstrip(b"\0") for p in kept.section("CPRT", F.COLL_PART)] == [b"h0A"]


def test_a_wall_the_neighbours_events_remove_stays_there(tmp_path):
    wall = F.COLL_PART_OBJECT
    own = collision_file(tmp_path, ("h0A", 0, quad(-20, -1, -1, 1, 0)))
    other = collision_file(tmp_path, ("h0B", 0, quad(0, 5, -1, 1, 0)), ("fog", wall, quad(0, 1, -1, 1, 1)), ("post", wall, quad(1, 2, -1, 1, 1)))
    seams, moving = [dict(contact=(np.zeros(3), np.zeros(3)))], lambda _collision, bvh: bvh
    names = lambda c: [p[0].rstrip(b"\0") for p in F.read_collision(c).section("CPRT", F.COLL_PART)]
    out, *_ = S.borrow(own, [(other, seams, None, {"fog"})], 4, moving)
    assert names(out) == [b"h0A", b"~h0B", b"~post"]
    # A step that comes later may have put a part of its own behind the copies: only they go.
    data, env, container = burg_taurus_route._read(S.borrow(own, [(other, seams)], 4, moving)[0])
    assert [p.name for p in data.parts] == ["h0A", "~h0B", "~fog", "~post"]
    data.parts = [data.parts[i] for i in (0, 1, 2)] + [dataclasses.replace(data.parts[3], name="door", flags=wall)]
    late = firelink_lift._collision_bytes(data, env, container, "map", "test")
    again, *_ = S.borrow(late, [(other, seams, None, {"fog"})], 4, moving)
    assert names(again) == [b"h0A", b"door", b"~h0B"]     # the post is there already, as the door
    assert names(S.plain(late)) == [b"h0A", b"door"]


@pytest.mark.parametrize("name,parts", [("m12_00_00_00", ("o2901_0000", "o2902_0000", "o2903_0000")), ("m15_00_00_00", ("o5151_0000",)),
                                        ("m14_00_00_00", ("o4952_0000", "o4954_0000")), ("m17_00_00_00", ("o7907_0000",))])
def test_the_fog_of_online_play_is_no_wall_to_lend(game_dir, name, parts):
    gone = S.removed(game_dir, name)
    assert set(parts) <= set(gone)
    lent = {e for (own, _), (_, walls) in S.GATES.items() if own == name for e in walls}
    assert {gone[p] for p in parts} & lent == ({1701710} if name == "m17_00_00_00" else set())


def test_the_golden_fog_stands_on_both_sides_until_the_lordvessel(game_dir):
    from dsconv import fog_gates
    from dsconv.gameplay import map_events
    events, starts, layout, _ = map_events.script(game_dir, "m15_01_00_00")
    assert 11700085 in events and [i.event for i in starts].count(11700085) == 1
    assert [o.name for o in layout.objects if int(o.entity_id) == 1701710] == ["o7907_0000"]
    assert fog_gates.lent_bindings(game_dir, "m15_01_00_00") == ("m17_00_00_00", ((1701711, 81707),))
    assert fog_gates.lent_bindings(game_dir, "m17_00_00_00") == (None, ())


def test_a_lift_row_lends_the_whole_platform_lowered_and_as_a_door(tmp_path):
    (name, other), (platform, height) = next(iter(S.LIFTS.items()))
    own = collision_file(tmp_path, ("h0A", 0, quad(-20, -1, -1, 1, 0)))
    # One triangle of the platform stands at the seam; the other far away still comes along with it.
    lift = collision_file(tmp_path, (platform, F.COLL_PART_OBJECT | F.COLL_PART_DOOR,
                                     quad(0, 1, -1, 1, 0) + quad(30, 31, -1, 1, 0)))
    met = S.meeting(lift, name, other)                       # where it meets the other map the lift is a raised floor
    assert S.meeting(lift, other, name) == lift
    assert S.floors(met)["solid"].all() and not S.floors(lift)["solid"].any()
    seam = dict(contact=(np.array([0.5, height, 0]), np.array([0.5, height, 0])))
    out, _, added = S.borrow(own, [(met, [seam], (platform, height))], 4, lambda _c, bvh: bvh)
    c = F.read_collision(out)
    part = c.section("CPRT", F.COLL_PART)[1]
    assert added == 4 and part[0].rstrip(b"\0") == b"~" + platform.encode()
    assert part[-1] & F.COLL_PART_DOOR and part[-1] & F.COLL_PART_NEIGHBOUR
    assert {round(float(v), 3) for v in np.frombuffer(c.section("CVTX")[0], "<f4").reshape(-1, 3)[4:, 1]} == {0.0}


def test_a_collision_without_props_and_borders_is_plain(tmp_path):
    prop = F.COLL_PART_OBJECT | F.COLL_PART_BREAKABLE
    own = collision_file(tmp_path, ("h0A", 0, quad(-1, 0, -1, 1, 0)), ("o1000_0000", prop, quad(0, 1, 0, 1, 0)),
                         ("~h0B", F.COLL_PART_NEIGHBOUR, quad(2, 3, 0, 1, 0)))
    kept = F.read_collision(S.plain(own))
    assert [p[0].rstrip(b"\0") for p in kept.section("CPRT", F.COLL_PART)] == [b"h0A"]
    assert len(kept.section("CTRI", F.COLL_TRIANGLE)) == 2
    late = collision_file(tmp_path, ("o1000_0000", prop, quad(0, 1, 0, 1, 0)), ("h0A", 0, quad(-1, 0, -1, 1, 0)))
    kept = F.read_collision(S.plain(late))               # a part a later step wrote behind them moves up
    assert [p[0].rstrip(b"\0") for p in kept.section("CPRT", F.COLL_PART)] == [b"h0A"]
    assert len(kept.section("CTRI", F.COLL_TRIANGLE)) == 2

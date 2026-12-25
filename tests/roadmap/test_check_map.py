"""check_map: splitting a tour's profile by point, the summary row and the item catalogue (synthetic inputs)."""
from roadmap import check_map as C

COLUMNS = ("point", "phase", "frame_ms", "chars_visible", "linear_free_kb", *C.PHASES)


def write_run(folder, frames, log, cells=None):
    """`cells`: (cells in view, cells drawn) of every frame; without it a profile as they were before those columns."""
    logs = folder / "logs" / "r1"
    logs.mkdir(parents=True)
    lines = [",".join(COLUMNS + (("visible_cells", "resident_cells") if cells else ()))]
    lines += [",".join(str(v) for v in (point, phase, ms, 3, 2000 - point, 1, 1, 1, 1, 1, 1, *(cells or {}).get(point, ())))
              for point, phase, ms in frames]
    (logs / "profile_m10_00_00_00.csv").write_text("\n".join(lines) + "\n2,2,33")  # cut by a stopped emulator
    (logs / "ds3ds.log").write_text(log)
    return folder


def test_tour_splits_frames_by_point(tmp_path):
    frames = [(0, 0, 900)] + [(1, 1, 120)] + [(1, 2, 33.4)] * 20 + [(2, 1, 40)] + [(2, 2, 66.8)] * 10
    log = ("map tour: ready points=2 seconds=6.0\n"
           "map tour: point 1/2 measuring at=1.00,2.00,3.00 moved=0.00 grounded=1 settle_s=2.1 linear_free=1 heap_used=1\n"
           "map tour: point 2/2 measuring at=4.00,5.00,6.00 moved=9.00 grounded=1 settle_s=3.0 linear_free=1 heap_used=1\n"
           "map tour: point 2 player died\nmap tour: finished 2 points\n"
           "map encounters: placed=5 actors=4 controllers=3 withdrawn=1\n")
    row = C.tour(write_run(tmp_path / "run", frames, log))
    assert row["tour"] == "finished" and row["planned"] == 2 and row["full_speed"] == 1
    assert (row["worst"], row["worst_at"]) == (66.8, "4.00,5.00,6.00")
    assert row["longest_arrival"] == 120 and row["linear_free_kb"] == 1998  # the load itself (point 0) is not counted
    assert row["fell"] == 1 and row["died"] == 1 and row["enemies_with_ai"] == 3
    assert [p["frames"] for p in row["points"]] == [20, 10]


def test_full_speed_is_the_mean_frame(tmp_path):
    log = ("map tour: ready points=1 seconds=6.0\nmap tour: finished 1 points\n"
           "map tour: point 1/1 measuring at=1.00,2.00,3.00 moved=0.00 grounded=1 settle_s=2.0 linear_free=1 heap_used=1\n")
    row = C.tour(write_run(tmp_path / "run", [(1, 2, 33.4)] * 6 + [(1, 2, 66.8)] * 4, log))
    assert row["points"][0]["p50"] == 33.4 and row["worst"] == 46.8 and row["full_speed"] == 0


def test_a_place_with_holes_is_not_at_full_speed(tmp_path):
    # Anor Londo, 25 December 2026: 4 of 25 cells drawn at 30 frames a second counted as done.
    log = "map tour: ready points=2 seconds=6.0\nmap tour: finished 2 points\n"
    row = C.tour(write_run(tmp_path / "run", [(1, 2, 33.4)] * 5 + [(2, 2, 33.4)] * 5, log, {1: (25, 4), 2: (25, 25)}))
    assert (row["full_speed"], row["holes"], row["drawn_least"]) == (1, 1, 0.16)
    assert "holes" in C.markdown([{"map": "m15_01_00_00", **row}])


def test_a_neighbour_map_is_not_mixed_in(tmp_path):
    point = "map tour: point 1/2 measuring at=%s moved=0.00 grounded=1 settle_s=2.0 linear_free=1 heap_used=1\n"
    log = ("scene: m10_02_00_00 quality=low\nmap tour: ready points=2 seconds=6.0\n" + point % "1.00,2.00,3.00" +
           "scene: m10_01_00_00 quality=low\nmap tour: ready points=2 seconds=6.0\nout of memory\n" +
           point % "7.00,8.00,9.00" + "map tour: finished 2 points\n")
    row = C.tour(write_run(tmp_path / "run", [(1, 2, 33.4)] * 5, log))
    assert row["tour"] == "left the map" and row["worst_at"] == "1.00,2.00,3.00" and row["out_of_memory"] == 0


def test_missing_and_cut_runs(tmp_path):
    assert C.tour(tmp_path / "none") == {"tour": "no run"}
    row = C.tour(write_run(tmp_path / "cut", [], "map tour: ready points=3 seconds=6.0\nOut of memory\n"))
    assert row["tour"] == "stopped early" and row["out_of_memory"] == 1 and "worst" not in row
    assert "| -" in C.markdown([{"map": "m10_00_00_00", **row}])


def test_catalogue_reads_the_port_items():
    known = C.catalogue((C.ROOT / "src/ui/ui_catalog.cpp").read_text())
    assert 202000 in known["weapon"] and 390000 in known["protector"] and 3000 in known["goods"] and known["accessory"]


def test_events_left_out_are_listed():
    log = ("event script: event=700 slot=0 instruction line=1 kind=4[08]\n"
           "event script: event=700 slot=1 instruction line=1 kind=4[08]\n"
           "event script: event=701 slot=0 entity line=2 kind=3[02]\n"
           "event script: event=702 slot=0 partial line=2 kind=3[02]\n"
           "event script: map=1000 events=4 starts=9 refused=3 partial=1 objects=1 regions=1 file=1 state=1 bytes\n")
    row = C.script(log)
    assert (row["event_starts"], row["starts_left_out"], row["starts_in_part"]) == (9, 3, 1)
    assert row["left_out"] == {"4[08]": {700: 2}, "3[02] entity": {701: 1}}
    assert C.script("no script") == {}

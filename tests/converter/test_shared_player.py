"""dsconv.shared_player: the player's common files are kept once, a map keeps what differs there."""
from dsconv import shared_player as SP


def _tree(root):
    files = {
        "m10_00": {"c0000.dsa": b"base", "wp_a23.dsa": b"pack", "wp_a99.dsa": b"act"},
        "m10_01": {"c0000.dsa": b"parish", "wp_a23.dsa": b"pack", "wp_a99.dsa": b"act"},
        "m10_02": {"c0000.dsa": b"base", "wp_a23.dsa": b"pack", "odd.t3x": b"1"},
        "m11_00": {"c0000.dsa": b"base", "odd.t3x": b"2"},
    }
    for map_id, content in files.items():
        folder = root / "maps" / map_id / SP.PLAYER
        folder.mkdir(parents=True)
        for name, data in content.items():
            (folder / name).write_bytes(data)
    return files


def _seen(root, map_id, name):
    """The runtime's lookup (player_files.h): the map's folder first, then the shared one."""
    own, shared = root / "maps" / map_id / SP.PLAYER / name, root / SP.PLAYER / name
    return own.read_bytes() if own.is_file() else shared.read_bytes()


def test_every_map_reads_the_same_bytes_after(tmp_path):
    files = _tree(tmp_path)
    assert SP.apply(tmp_path)["shared"] == 2
    for map_id, content in files.items():
        for name, data in content.items():
            assert _seen(tmp_path, map_id, name) == data, (map_id, name)
    assert sorted(p.name for p in (tmp_path / SP.PLAYER).iterdir()) == ["c0000.dsa", "wp_a23.dsa"]
    left = sorted(p.relative_to(tmp_path / "maps").as_posix() for p in (tmp_path / "maps").rglob("*") if p.is_file())
    assert left == ["m10_00/chars/c0000/wp_a99.dsa", "m10_01/chars/c0000/c0000.dsa", "m10_01/chars/c0000/wp_a99.dsa",
                    "m10_02/chars/c0000/odd.t3x", "m11_00/chars/c0000/odd.t3x"]


def test_second_run_and_check_change_nothing(tmp_path):
    _tree(tmp_path)
    before = sorted(p for p in tmp_path.rglob("*"))
    share, remove, _ = SP.plan(tmp_path)
    assert share and remove and before == sorted(p for p in tmp_path.rglob("*"))
    SP.apply(tmp_path)
    after = sorted(p for p in tmp_path.rglob("*"))
    result = SP.apply(tmp_path)
    assert result["shared"] == result["removed"] == 0 and after == sorted(p for p in tmp_path.rglob("*"))


def test_a_later_map_joins_the_shared_folder(tmp_path):
    _tree(tmp_path)
    SP.apply(tmp_path)
    folder = tmp_path / "maps" / "m12_00" / SP.PLAYER
    folder.mkdir(parents=True)
    (folder / "c0000.dsa").write_bytes(b"base")
    (folder / "wp_a23.dsa").write_bytes(b"other")
    SP.apply(tmp_path)
    assert [p.name for p in folder.iterdir()] == ["wp_a23.dsa"]      # the shared copy is never replaced
    assert (tmp_path / SP.PLAYER / "wp_a23.dsa").read_bytes() == b"pack"

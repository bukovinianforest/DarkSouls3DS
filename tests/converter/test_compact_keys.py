"""dsconv.compact_keys: clips stored without their constant tracks. Synthetic data only."""
import os

import numpy as np
import pytest

from dsa_fixture import fixture_dsa
from dsconv import compact_keys as C
from dsconv import formats as F

TRACKS = 6


def _rows(frames, moving_r=(), moving_t=(), seed=1, tracks=TRACKS):
    """int16 rows (frames, tracks, 8): still except the listed rotation/translation tracks."""
    rng = np.random.default_rng(seed)
    rows = np.zeros((frames, tracks, 8), np.int16)
    rows[:, :, :4] = rng.integers(-3000, 3000, (1, tracks, 4))
    rows[:, :, 4:7] = rng.integers(-3000, 3000, (1, tracks, 3))
    for t in moving_r:
        rows[:, t, :4] = rng.integers(-3000, 3000, (frames, 4))
    for t in moving_t:
        rows[:, t, 4:7] = rng.integers(-3000, 3000, (frames, 3))
    return rows


def make(clips, tracks=TRACKS):
    """clips: [(id, flags, rows, key_offset or None)]. rows are appended to KEYS; None offset = own range."""
    base = F.read_character(fixture_dsa())
    keys, anims = bytearray(), []
    for ident, flags, rows, offset in clips:
        if offset is None:
            offset = len(keys)
            keys += rows.astype("<i2").tobytes()
        frames = 1 if rows is None else rows.shape[0]
        anims.append((ident, frames, flags, 30.0, frames / 30.0, 1.0, offset, 0, 0, b"clip"))
    info = list(base.section("INFO", F.CHAR_INFO)[0])
    info[2] = tracks
    replace = {
        "INFO": (F.CHAR_INFO.pack(*info), 1),
        "ANIM": (b"".join(F.CHAR_ANIM.pack(*a) for a in anims), len(anims)),
        "KEYS": (bytes(keys), len(keys) // F.ANIM_KEY.size),
    }
    w = F.ContainerWriter(F.CHAR_MAGIC, base.version)
    for tag in base.sections:
        w.add_section(tag, *replace.get(tag, base.section(tag)))
    return w.build()


def clip_keys(data):
    """[(anim row, key bytes)] of every non-external clip, read through read_character."""
    c = F.read_character(data)
    tracks = c.section("INFO", F.CHAR_INFO)[0][2]
    keys = c.section("KEYS")[0]
    out = []
    for a in c.section("ANIM", F.CHAR_ANIM):
        if not a[2] & F.ANIM_EXTERNAL:
            n = a[1] * tracks * F.ANIM_KEY.size
            out.append((a[0], keys[a[6]:a[6] + n]))
    return out


def sample():
    still = _rows(10, seed=2)
    mixed = _rows(8, moving_r=(1, 4), moving_t=(2,), seed=3)
    return make([(1, 0, still, None), (2, 0, mixed, None)])


# --- pack_clip / unpack_clip -----------------------------------------------------------------

@pytest.mark.parametrize("name,rows", [
    ("still", _rows(7, seed=4)),
    ("moving", _rows(7, range(TRACKS), range(TRACKS), seed=5)),
    ("mixed", _rows(7, (0, 3), (1, 5), seed=6)),
    ("one frame", _rows(1, range(TRACKS), range(TRACKS), seed=7)),
    ("one track", _rows(5, (0,), (0,), seed=8, tracks=1)),
])
def test_pack_unpack_round_trip(name, rows):
    assert (rows[:, :, 7] == 0).all()
    block, rot, pos = C.pack_clip(rows)
    back = C.unpack_clip(block, rows.shape[0], rows.shape[1], rot, pos)
    assert np.array_equal(back, rows)


# --- compact / expand ------------------------------------------------------------------------

def test_compact_shrinks_and_expands_back():
    data = sample()
    packed = C.compact(data)
    assert packed is not data and len(packed) < len(data)
    version = F.FILE_HEADER.unpack_from(packed)[1]
    assert version & F.CHAR_COMPACT_KEYS
    raw = F.read_container(packed, F.CHAR_MAGIC, version)
    assert "CKYS" in raw.sections
    assert len(raw.section("KEYS")[0]) % F.ANIM_KEY.size == 0
    for a in raw.section("ANIM", F.CHAR_ANIM):
        assert a[6] % F.ANIM_KEY.size == 0
    # the mostly still clips are flagged compact
    assert all(a[2] & F.ANIM_COMPACT for a in raw.section("ANIM", F.CHAR_ANIM))
    full = C.expand(packed)
    assert F.FILE_HEADER.unpack_from(full)[1] == F.FILE_HEADER.unpack_from(data)[1]
    assert clip_keys(full) == clip_keys(data) == clip_keys(packed)
    one, two = F.read_character(data), F.read_character(full)
    assert list(one.sections) == list(two.sections)
    for tag in one.sections:
        if tag not in ("ANIM", "KEYS"):
            assert one.section(tag) == two.section(tag)
    assert C._same(data, packed)


def test_compact_is_idempotent():
    packed = C.compact(sample())
    assert C.compact(packed) is packed


def test_all_moving_file_is_unchanged():
    # Dropping the unused 8th int16 saves 2 of 16 bytes per key, so only a tiny clip gets no smaller:
    # one track, two frames: 32 bytes full against 8 + 28 compact.
    data = make([(1, 0, _rows(2, (0,), (0,), seed=9, tracks=1), None)], tracks=1)
    assert C.compact(data) is data


def test_shared_key_range_stays_shared():
    rows = _rows(9, (2,), seed=10)
    data = make([(1, 0, rows, None), (2, 0, None, 0), (3, 0, _rows(4, seed=11), None)])
    # clip 2 reads the same frames (9) from the same offset as clip 1
    c = F.read_character(data)
    anims = [list(a) for a in c.section("ANIM", F.CHAR_ANIM)]
    anims[1][1] = 9
    w = F.ContainerWriter(F.CHAR_MAGIC, c.version)
    for tag in c.sections:
        w.add_section(tag, *((b"".join(F.CHAR_ANIM.pack(*a) for a in anims), 3) if tag == "ANIM" else c.section(tag)))
    data = w.build()
    packed = C.compact(data)
    raw = F.read_container(packed, F.CHAR_MAGIC, F.FILE_HEADER.unpack_from(packed)[1])
    a = raw.section("ANIM", F.CHAR_ANIM)
    assert a[0][6] == a[1][6] and a[2][6] != a[0][6]
    assert clip_keys(packed) == clip_keys(data)
    expanded = F.read_character(C.expand(packed)).section("ANIM", F.CHAR_ANIM)
    assert expanded[0][6] == expanded[1][6]


def test_external_clip_keeps_key_offset():
    crc = 0xDEADBEE0
    data = make([(1, 0, _rows(6, seed=12), None), (2, F.ANIM_EXTERNAL, None, crc)])
    packed = C.compact(data)
    assert packed is not data
    raw = F.read_container(packed, F.CHAR_MAGIC, F.FILE_HEADER.unpack_from(packed)[1])
    a = raw.section("ANIM", F.CHAR_ANIM)
    assert a[1][6] == crc and a[1][2] == F.ANIM_EXTERNAL
    assert a[0][2] & F.ANIM_COMPACT
    assert F.read_character(C.expand(packed)).section("ANIM", F.CHAR_ANIM)[1][6] == crc


def test_read_character_gives_full_rows():
    data = sample()
    packed = C.compact(data)
    assert packed is not data
    assert clip_keys(packed) == clip_keys(data)
    assert F.read_character(packed).section("KEYS")[0] == F.read_character(data).section("KEYS")[0]


# --- compact_tree ----------------------------------------------------------------------------

def test_compact_tree_in_place_keeps_hard_links(tmp_path):
    data = sample()
    root = tmp_path / "root"
    (root / "chars").mkdir(parents=True)
    f = root / "chars" / "a.dsa"
    f.write_bytes(data)
    link = tmp_path / "link.dsa"
    os.link(f, link)
    report = C.compact_tree(root, jobs=1)
    assert report["files"] == 1
    assert report["bytes"][0] == len(data) and report["bytes"][1] < len(data)
    assert f.read_bytes() == C.compact(data)
    assert link.read_bytes() == data


def test_compact_tree_out_leaves_originals(tmp_path):
    data = sample()
    root, out = tmp_path / "root", tmp_path / "out"
    root.mkdir()
    (root / "a.dsa").write_bytes(data)
    report = C.compact_tree(root, out, jobs=1)
    assert report["bytes"][1] < report["bytes"][0]
    assert (root / "a.dsa").read_bytes() == data
    assert (out / "a.dsa").read_bytes() == C.compact(data)

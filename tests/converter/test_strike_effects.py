"""Strike effects (DFA1): which animation events become cards, what one life looks like, the file and its order."""
import struct
import zlib
from types import SimpleNamespace

import numpy as np
import pytest

from dsconv import strike_effects as S
from test_map_effects import emitter


def event_params(ident, dummy, slot=1, typ=96):
    if typ in (119, 121):
        return struct.pack('<ihhi', ident, dummy, 0, 1)
    return struct.pack('<3i', ident, dummy, slot) + b'\0' * 4


def test_spawn_reads_the_types_it_knows():
    assert S.spawn(96, 12, event_params(15014, 7)) == (15014, 7)
    assert S.spawn(119, 12, event_params(5000, 24, typ=119)) == (5000, 24)
    assert S.spawn(109, 12, event_params(11030, 100, typ=109)) == (11030, 100)
    assert S.spawn(96, 12, event_params(0, 7)) is None            # no effect
    assert S.spawn(96, 4, event_params(5, 7)) is None             # too short
    for typ in (2, 101, 110, 112, 114, 115, 116, 118, 120):
        assert S.spawn(typ, 12, event_params(5, 7)) is None


def test_every_type_left_out_says_why_and_none_is_both():
    assert set(S.OUT_OF_SCOPE).isdisjoint(S.SPAWN)
    assert S.SPAWN[96][0] == S.ONE_SHOT and S.SPAWN[119][0] == S.SUSTAINED
    assert all(S.SPAWN[t][2] in ('medium', 'low') for t in S.SPAWN)


def test_one_life_does_not_repeat_and_ends():
    rows, total = S.schedule_once([emitter(life=0.6, interval=0.2, limit=-1, many=2)], 7)
    assert rows and S.SECONDS[0] <= total <= S.SECONDS[1]
    assert all(p['born'] >= 0 and p['born'] + p['life'] <= total + 1e-6 for p in rows)
    from dsconv import map_effects as M
    counts = [len(M.cards(rows, total, i * total / 16)) for i in range(16)]
    assert max(counts) > 0 and counts[-1] < max(counts)           # the last frame is what is left, not a new loop


def test_a_burst_without_interval_is_born_at_once():
    rows, total = S.schedule_once([dict(emitter(life=0.8, interval=0.0, limit=-1, many=5))], 3)
    assert {p['born'] for p in rows} == {0.0}
    assert total == pytest.approx(0.8, abs=0.05) or total >= S.SECONDS[0]


def test_the_life_is_bounded():
    rows, total = S.schedule_once([emitter(life=33333.0, interval=1 / 30, limit=-1, many=3)], 100001)
    assert total <= S.SECONDS[1] and all(p['born'] + p['life'] <= total + 1e-6 for p in rows)


def fake_book(ident, pixels=32, size=1.0, seed=0, bright=0.5):
    image = np.full((4 * pixels, 4 * pixels, 4), seed, np.uint8)
    return dict(record=(ident, size, size, -0.1, 1.0, bright, 16, 4, 4, pixels), image=image, blend=0, note={})


def test_equal_bakes_are_one_book_and_the_rest_is_capped(monkeypatch):
    baked = {(i, False): fake_book(i, seed=100 + (i % 3 if i < 6 else i)) for i in range(1, 60)}
    want = {k: dict(events=60 - k[0], boss=k[0] % 2 == 0) for k in baked}
    monkeypatch.setattr(S, 'bake', lambda bank, ident, loop, small=False: (fake_book(ident, 32, seed=ident + 100), None))
    kept, index, out, used = S.select(None, want, baked)
    assert len(kept) <= S.MAX_BOOKS and used <= S.MAX_BYTES
    assert index[(1, False)] == index[(4, False)] and index[(2, False)] == index[(5, False)]     # the same picture
    assert set(index).isdisjoint(out) and set(index) | set(out) == set(baked)
    assert all(why.startswith('over the') for why in out.values())
    assert any(want[k]['boss'] for k in kept[0]['keys'])           # a boss's effect is ranked first


def test_the_big_books_come_first(monkeypatch):
    baked = {(i, False): fake_book(i, 64, size=12 - i, seed=100 + i) for i in range(1, 12)}
    want = {k: dict(events=1, boss=True) for k in baked}
    monkeypatch.setattr(S, 'bake', lambda bank, ident, loop, small=False: (fake_book(ident, 32, seed=ident + 100), None))
    kept, _, _, used = S.select(None, want, baked)
    assert [b['record'][-1] for b in kept][:S.BIG] == [64] * S.BIG and all(b['record'][-1] == 32 for b in kept[S.BIG:])
    assert used == sum((4 * b['record'][-1]) ** 2 for b in kept) and used <= S.MAX_BYTES


def test_bullets_are_sorted_and_the_file_reads_back(tmp_path):
    shots = {50: dict(flight=1, hit=-1, stands=True), 40: dict(flight=-1, hit=1, stands=True), 41: dict(flight=77, hit=-1, stands=True),
             60: dict(flight=1, hit=-1, stands=False)}
    bullets = S.pack_bullets(shots, {(1, False): 0, (2, False): 1, (1, True): 1})
    assert [S.BULLET.unpack(b)[:3] for b in bullets] == [(40, -1, 0), (50, 1, -1), (60, 0, -1)]      # 41 has no baked look; 60 is a blast
    books = [dict(fake_book(i + 1), loop=0, keys=[]) for i in range(2)]
    path = tmp_path / 'strikes.dfa'
    S.write(path, books, bullets)
    data = path.read_bytes()
    magic, version, nb, nu, crc = S.HEADER.unpack_from(data)
    assert (magic, version, nb, nu) == (b'DFA1', 1, 2, 3)
    assert len(data) == S.HEADER.size + nb * S.BOOK.size + nu * S.BULLET.size and crc == zlib.crc32(data[S.HEADER.size:])
    assert S.BOOK.unpack_from(data, S.HEADER.size)[0] == 1


def test_sizes_match_the_runtime_header():
    assert (S.HEADER.size, S.BOOK.size, S.BULLET.size) == (16, 36, 12)


def test_a_faint_book_is_seen_less_than_a_bright_one():
    dark, bright = fake_book(1, 32), fake_book(2, 32)
    dark['image'] = np.zeros_like(dark['image'])
    bright['image'] = np.full_like(bright['image'], 255)
    assert S.seen(dark) == 0 and S.seen(bright) > .3

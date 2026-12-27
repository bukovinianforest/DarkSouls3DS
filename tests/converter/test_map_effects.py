"""Placed effects (DFX1): the file, the endless loop and the colours of the flip books."""
import re
import shutil
import struct
import os
import zlib
from pathlib import Path
from types import SimpleNamespace

import numpy as np
import pytest

from dsconv import coords, map_effects as M

ROOT = Path(__file__).resolve().parents[2]
TEX3DS = shutil.which("tex3ds") or str(Path(os.environ.get("DEVKITPRO", "/opt/devkitpro")) / "tools" / "bin" / "tex3ds")


def key(value):
    return dict(kind=24, values=(value,))


def keys(*pairs):
    return dict(kind=4, times=[p[0] for p in pairs], values=[p[1] for p in pairs])


def ranged(base, least, extent):
    return dict(kind=25, values=(base, least, extent))


def field(kind=71, sides=(20.0, 2.0, 10.0), size=4.0, births=4, many=3, life=1e6, **more):
    """An emitter that fills a box: standing mist as the game places it in Darkroot."""
    row = emitter(blend=more.pop('blend', 6), life=life, interval=1 / 60, limit=more.pop('limit', 30), many=many, size=size,
                  **dict(dict(Color2A=keys((0, 0), (1.667, 1))), **more))
    row['action']['kind'] = kind
    shape = dict(zip(('EmitterSizeX', 'EmitterSizeY', 'EmitterSizeZ'), map(key, sides)), EmitterDegree=key(30), EmitterSpeed=ranged(0.2, 0.3, 1.4))
    return dict(row, births=births, emitter=dict(kind=32, fields=shape))


def plain(height=0.0, slope=0.0, half=100.0):
    """A square floor that rises along x."""
    corner = lambda x, z: (x, height + slope * x, z)
    a, b, c, d = corner(-half, -half), corner(half, -half), corner(half, half), corner(-half, half)
    return M.Ground(np.array([(a, d, c), (a, c, b)], float))


HERE = (np.zeros(3), np.eye(3), (1, 0, 0, 0))


def emitter(blend=4, texture=1, life=1.0, interval=0.25, limit=8, many=1, size=0.4, speed=0.5, gravity=0.0, tint=(1, 1, 1, 1), **more):
    fields = dict(Duration=life, DurationMult=1.0, LifetimeVariance=0.0, BlendMode=blend, TextureID=texture,
                  Scale1X=key(size), Scale1Y=key(size), **{'Color1' + c: key(v) for c, v in zip('RGBA', tint)},
                  Color2A=keys((0, 0), (life / 2, 1), (life, 0)))
    return dict(action=dict(kind=71, fields=dict(fields, **more)), interval=interval, limit=limit, many=many,
                emitter=dict(kind=28, fields=dict(EmitterDegree=key(10), EmitterSpeed=key(speed), EmitterDirectionMode=1)),
                movement=dict(kind=46, fields=dict(Gravity=key(gravity))))


class Bank:
    """One soft round texture, whatever is asked for."""
    entries = {'s00001.tpf': b'', 's00002.tpf': b''}

    def __init__(self, found):
        self.found = found

    def effect(self, ident):
        return b'effect'

    def cell(self, texture, frame, columns):
        line = (np.arange(64) + 0.5) / 32 - 1
        round_ = np.clip(1 - np.hypot(line[None, :], line[:, None]), 0, 1).astype(np.float32)
        return np.dstack([np.ones((64, 64, 3), np.float32), round_])


def baked(monkeypatch, *found, ident=7):
    monkeypatch.setattr(M, 'Effect', lambda data: SimpleNamespace(emitters=lambda: (list(found), [])))
    return M.bake(Bank(found), ident)


def test_layout_and_limits_match_the_runtime(tmp_path):
    header = (ROOT / 'src/visuals/map_effects_file.h').read_text()
    assert [int(x) for x in re.search(r'kMaxEffectBooks=(\d+),kMaxPlacedEffects=(\d+)', header).groups()] == [M.MAX_EFFECTS, M.MAX_PLACED]
    assert [int(x) for x in re.search(r'kMaxMistCards=(\d+),kMaxLightFields=(\d+),kMaxFieldLights=(\d+)', header).groups()] == [M.MAX_MIST, M.MAX_FIELDS, M.MAX_LIGHTS]
    assert [int(x) for x in re.search(r'sizeof\(MistCard\)==(\d+) && sizeof\(LightField\)==(\d+)', header).groups()] == [M.MIST.size, M.LIGHTS.size]
    sizes = re.search(r'sizeof\(EffectsHeader\)==(\d+) && sizeof\(EffectBook\)==(\d+) && sizeof\(PlacedEffect\)==(\d+)', header).groups()
    assert [int(x) for x in sizes] == [M.HEADER.size, M.EFFECT.size, M.PLACED.size]
    book = (530, 1.0, 2.0, -0.5, 1.6, 0.9, 16, 4, 4, 64)
    placed = (1.0, 2.0, -3.0, 0, 0, 77, 1, 2, 4, 8)
    path = tmp_path / 'effects.dfx'
    M.write(path, [book], [placed, placed])
    data = path.read_bytes()
    assert len(data) == 20 + 32 + 2 * 36
    magic, version, books, count, crc, reserved = M.HEADER.unpack_from(data)
    assert (magic, version, books, count, reserved) == (b'DFX1', 1, 1, 2, 0) and crc == zlib.crc32(data[20:])
    assert struct.unpack_from('<I', data, 20)[0] == 530 and M.PLACED.unpack_from(data, 52) == placed
    # Mist and lights stand behind them in version 2; a map without either keeps the file it had.
    mist, lights = (*(0.0,) * 6, 1, 2, 3, 4, 5, -6, 0, 1, 2, 4, 8), (*(0.5,) * 22, 1, 2, 3, 4, 60, 0, 1, 2, 4, 8)
    M.write(path, [], [], [mist] * 3, [lights])
    data = path.read_bytes()
    assert M.HEADER.unpack_from(data)[:4] == (b'DFX1', 2, 0, 0) and M.HEADER.unpack_from(data)[5] == 3 | 1 << 16
    assert len(data) == 20 + 3 * 48 + 112 and M.LIGHTS.unpack_from(data, 20 + 3 * 48) == lights
    for mist_, lights_ in (([mist] * (M.MAX_MIST + 1), []), ([], [lights] * (M.MAX_FIELDS + 1))):
        with pytest.raises(ValueError):
            M.write(path, [], [], mist_, lights_)
    with pytest.raises(ValueError):
        M.write(path, [book] * (M.MAX_EFFECTS + 1), [placed])
    with pytest.raises(ValueError):
        M.write(path, [book], [placed] * (M.MAX_PLACED + 1))


def test_loop_repeats_exactly_and_without_a_jump():
    rows, loop = M.particles([emitter(), emitter(blend=2, life=2.0, interval=0.3, limit=6, speed=1.0, gravity=-0.4)], 530)
    first, last = M.cards(rows, loop, 0.0), M.cards(rows, loop, loop)
    assert len(first) == len(last) > 4
    for a, b in zip(first, last):
        assert np.allclose(a[0], b[0]) and np.allclose(a[1], b[1]) and np.allclose(a[3], b[3]) and a[4:] == b[4:]
    # Between the last and the first picture nothing moves or lights up more than between any other two.
    def light(t):
        return np.array([sum(c[3][3] * c[1][0] for c in M.cards(rows, loop, t)), sum(c[3][3] * c[0][1] for c in M.cards(rows, loop, t))])
    samples = [light(i * loop / 64) for i in range(65)]
    steps = [np.abs(b - a).max() for a, b in zip(samples, samples[1:])]
    assert steps[-1] <= 1.5 * max(steps[:-1])


def test_a_shorter_life_still_fades_out():
    rows, loop = M.particles([emitter(DurationMult=0.5, LifetimeVariance=0.5, interval=0.1)], 1)
    assert len({round(r['life'], 4) for r in rows}) > 4 and all(0.5 <= r['life'] <= 1.0 for r in rows)
    for r in rows:
        shown = [c for c in M.cards([dict(r, born=0.0)], 100.0, r['life'] * 0.97)]
        assert all(c[3][3] < 0.1 for c in shown)


def test_an_endless_particle_does_not_explode(monkeypatch):
    rows, loop = M.particles([emitter(life=33333.0, interval=1 / 30, limit=-1, many=3)], 100001)
    assert len(rows) == 3 and loop <= 3.2 and all(r['life'] == loop for r in rows)
    # It has long faded in, stands still, and all of its births are there: every picture is the same.
    rows, loop = M.particles([dict(emitter(life=33333.0, interval=1 / 30, limit=32, many=4, Color2A=keys((0, 0), (1.667, 1)), RotSpeedZ=key(1.0)), births=8)], 120002)
    first, later = M.cards(rows, loop, 0.0), M.cards(rows, loop, loop * 0.7)
    assert len(first) == len(later) == 32 and all(c[3][3] == 1 for c in first)
    assert all((a[0] == b[0]).all() and a[2] == b[2] for a, b in zip(first, later))
    rows, _ = M.particles([emitter(life=1.0, interval=0.0001, limit=-1, many=40)], 1)
    assert len(rows) <= 240
    book, why = baked(monkeypatch, emitter(life=33333.0, interval=1 / 30, limit=-1, Color2A=key(1.0)))
    assert why is None and book['note']['particles'] == 1


def test_a_pulse_that_stands_still_closes_its_circle():
    lamp = dict(action=dict(kind=59, fields=dict(BlendMode=4, TextureID=1, ScaleX=key(1.0), ColorA=dict(keys((0, 0.7), (1, 1), (2, 0.7)), kind=16))),
                interval=0, limit=1, many=1, emitter=None, movement=None)
    rows, loop = M.particles([lamp, emitter()], 1)
    assert loop == 2.0
    glow = [M.cards(rows[:1], loop, t)[0][3][3] for t in (0.0, 1.0, 2.0)]
    assert glow == pytest.approx([0.7, 1.0, 0.7])


def test_gravity_pulls_down_and_a_negative_one_lifts():
    for gravity, sign in ((2.0, -1), (-2.0, 1)):
        rows, loop = M.particles([emitter(speed=0.0, gravity=gravity, many=1, interval=1.6, life=1.5)], 1)
        heights = [c[0][1] for r in rows for c in M.cards([dict(r, born=0.0)], loop, 1.0)]
        assert heights and all(np.sign(h) == sign and abs(h) == pytest.approx(1.0) for h in heights)


def test_light_adds_and_smoke_covers():
    texture = np.ones((8, 8, 4), np.float32)
    cell = lambda *_: texture
    where, box = np.zeros(3), (-0.5, -0.5, 0.5, 0.5)
    lamp = (where, (1.0, 1.0), 0.0, np.array([0.5, 0.25, 0.0, 0.5]), 1, 0, False)
    light, clear = M.draw([lamp], box, 8, cell)
    assert np.allclose(clear, 1) and np.allclose(light[4, 4], [0.5 ** 2.2 * 0.5, 0.25 ** 2.2 * 0.5, 0], atol=1e-6)
    twice, _ = M.draw([lamp, lamp], box, 8, cell)
    assert np.allclose(twice, 2 * light)
    smoke = (where, (1.0, 1.0), 0.0, np.array([1.0, 1.0, 1.0, 0.25]), 1, 0, True)
    light, clear = M.draw([smoke, smoke], box, 8, cell)
    assert np.allclose(clear, 0.75 ** 2) and np.allclose(light, 1 - 0.75 ** 2)
    both, _ = M.draw([lamp, smoke], box, 8, cell)          # the smoke is drawn first, whatever the order
    assert np.allclose(both[4, 4], 0.25 + np.array([0.5 ** 2.2 * 0.5, 0.25 ** 2.2 * 0.5, 0]), atol=1e-6)


def test_blend_gives_back_the_picture_on_the_wall_it_was_matched_on():
    rng = np.random.default_rng(3)
    clear = rng.uniform(0.2, 1, (16, 16)).astype(np.float32)
    light = (rng.uniform(0, 0.4, (16, 16, 3)) * (rng.random((16, 16, 1)) > 0.3)).astype(np.float32)
    colour, cover = M.blended(light, clear)
    seen = colour + (1 - cover[..., None]) * M.BEHIND
    wanted = np.clip((light + clear[..., None] * M.BEHIND ** 2.2) ** (1 / 2.2), 0, 1 + M.BEHIND)
    lit = light.max(axis=2) > 0.001
    assert np.abs(seen - wanted)[lit].max() < 0.02
    assert (cover[lit] >= 1 / 15 - 1e-6).all()              # tex3ds would drop the colour of a texel without cover
    assert np.allclose(cover * 15, np.rint(cover * 15), atol=1e-5)
    nothing = M.blended(np.zeros((2, 2, 3), np.float32), np.ones((2, 2), np.float32))
    assert not nothing[0].any() and not nothing[1].any()


def test_bake_is_deterministic_and_ends_softly(monkeypatch):
    found = emitter(tint=(1, 0.5, 0.2, 1)), emitter(blend=2, texture=2, life=2.0, limit=6, gravity=-0.35, size=0.6)
    a, b = baked(monkeypatch, *found)[0], baked(monkeypatch, *found)[0]
    assert a['record'] == b['record'] and a['image'].tobytes() == b['image'].tobytes()
    ident, width, height, bottom, seconds, bright, frames, columns, rows, pixels = a['record']
    assert (ident, frames, columns, rows, pixels) == (7, 16, 4, 4, 64) and a['image'].shape == (256, 256, 4)
    assert bottom < 0 < bottom + height and 0 < width < 4 and 1.6 <= seconds <= 3.2 and 0 < bright <= 1
    assert a['image'].max() == 255
    for i in range(16):
        y, x = i // 4 * 64, i % 4 * 64
        cell = a['image'][y:y + 64, x:x + 64]
        assert cell[16:48, 16:48].any() and not (cell[[0, -1]].any() or cell[:, [0, -1]].any())


def test_what_cannot_be_shown_is_named(monkeypatch):
    assert baked(monkeypatch)[1].startswith('nothing a card can show')
    assert baked(monkeypatch, emitter(texture=9))[1] == 'textures [9] missing'
    assert baked(monkeypatch, emitter(tint=(1, 1, 1, 0)))[1] == 'shows nothing'
    mist = dict(emitter(), emitter=dict(kind=32, fields=dict(EmitterSizeX=key(5.0), EmitterSizeY=key(3.0), EmitterSizeZ=key(35.0))))
    assert baked(monkeypatch, mist)[1] == 'spread over 35 m'
    book, why = baked(monkeypatch, mist, emitter())               # what stands at the point itself is still shown
    assert why is None and book['note']['emitters'] == 1 and book['record'][1] < 2
    bank = Bank([])
    bank.effect = lambda ident: None
    assert M.bake(bank, 1) == (None, 'no effect file')


def test_additive_haze_is_one_faint_bright_card_a_place():
    haze = field(blend=7, life=2.5, many=20, limit=60)
    assert M.is_haze(haze) and M.is_mist(haze) and not M.is_mist(field(blend=7, life=1.5)) and not M.is_haze(field())
    cards, lost = M.banks(haze, [HERE, HERE], plain(), [], 1, 0.9)
    assert len(cards) + lost == 2 and cards            # not the dozens of cards that standing mist of this size would get
    assert all(M.HAZE_COVER[0] <= c['cover'] <= M.HAZE_COVER[1] for c in cards)
    assert 1 <= M.mist_record(dict(cards[0], texture=1, effect=1))[9] < 128    # (byte of the cover): little of what is behind is hidden


def test_veil_action_70_reads_as_an_ordinary_card_with_its_first_texture():
    layout = M.Effect.layouts[M.VEIL].split()
    assert layout[6:9] == ['TextureID1:i', 'TextureID2:i', 'TextureID3:i'] and 'BlendMode:i' in layout and layout[-1] == 'Color2A:F'
    assert sum(16 if t.endswith(':F') else 4 for t in layout) == 4 * 12 + 16 * 30     # the layout of fog_gates.FogReader up to Color2A


def test_books_over_the_first_kept_ones_are_small_and_the_memory_is_bounded(monkeypatch):
    ids = list(range(1, M.MAX_EFFECTS + 6))
    big = lambda bank, ident, floor=None, small=False: (dict(record=(ident, 1.0, 1.0, 0, 1, 1, 16, 4, 4, 32 if small else 64)), None)
    monkeypatch.setattr(M, 'bake', big)
    chosen = M.choose(None, {i: [0] * (100 - i) for i in ids}, set())
    kept = [i for i in ids if chosen[i][0] and chosen[i][1] is None]
    assert kept == ids[:44]                          # 12 books of 64 KB and 32 of 16 KB fill the 1280 KB
    sizes = [chosen[i][0]['record'][-1] for i in kept]
    assert sizes[:M.KEPT_BIG] == [64] * M.KEPT_BIG and set(sizes[M.KEPT_BIG:]) == {32}
    assert sum(M.book_bytes(chosen[i][0]) for i in kept) <= M.MAX_BOOK_BYTES
    assert all(chosen[i] == (None, 'over the memory limit') for i in ids[44:])


def test_mist_stands_on_the_ground_of_its_box():
    row = field()
    assert M.is_mist(row) and M.alive(row) == 12 and not M.is_mist(field(sides=(2, 2, 2))) and not M.is_mist(field(blend=3))
    assert not M.is_mist(field(size=0.5)) and not M.is_mist(field(life=1.0)) and not M.is_light_field(row)
    cards, lost = M.banks(row, [HERE], plain(-0.5), [], 1, 0.07)
    assert len(cards) == 2 and lost == 0                     # 12 particles of 16 m2 in cards of 8 m by 6, two thick
    for c in cards:
        assert c['at'][1] == pytest.approx(-0.5) and abs(c['at'][0]) <= 10 and abs(c['at'][2]) <= 5
        assert (c['width'], c['height'], c['slope'], c['groups']) == (8.0, 3.0, (0.0, 0.0), (1, 0, 0, 0))
        assert c['cover'] == pytest.approx(1 - 0.93 ** 2)    # all the mist of the box, no more
    assert np.linalg.norm(cards[0]['at'] - cards[1]['at']) >= 4
    # More mist: more cards of the same thickness. The same seed: the same places.
    dense, _ = M.banks(field(births=16), [HERE], plain(), [], 1, 0.07)
    assert len(dense) > 4 and dense[0]['cover'] == pytest.approx(cards[0]['cover'])
    again, _ = M.banks(row, [HERE], plain(-0.5), [], 1, 0.07)
    assert all((a['at'] == b['at']).all() for a, b in zip(cards, again))
    # The box turns with its place, and a slope is kept.
    turned = (np.zeros(3), np.array([[0, 0, 1], [0, 1, 0], [-1, 0, 0]], float), (0, 0, 0, 0))
    long_, _ = M.banks(field(sides=(1.0, 2.0, 60.0), births=20), [turned], plain(slope=0.1), [], 1, 0.07)
    assert max(abs(c['at'][0]) for c in long_) > 10 and max(abs(c['at'][2]) for c in long_) < 1
    assert all(c['slope'] == pytest.approx((0.1, 0)) for c in long_)
    # No floor in reach, or mist enough there already: no card.
    assert M.banks(row, [HERE], plain(-9), [], 1, 0.07) == ([], 2)
    assert M.banks(row, [HERE], plain(), [np.array([x, 0.0, z]) for x in range(-12, 13, 2) for z in range(-6, 7, 2)], 1, 0.07) == ([], 2)
    # What is born and dies shows its mean over a life; the turn keeps the size the game gives it.
    fading, _ = M.banks(field(life=6.0, births=-1, Color2A=keys((0, 0), (3, 1), (6, 0)), RotSpeedZ=key(0.07)), [HERE], plain(), [], 1, 0.07)
    assert fading[0]['cover'] < 0.6 * (1 - 0.93 ** 3) and all(abs(c['turn']) == pytest.approx(0.07) for c in fading)


def test_a_floor_is_found_under_a_point():
    ground = M.Ground(np.concatenate([plain(0).t, plain(5).t, [[(0, 9, 0), (1, 9, 0), (0, 0, 0.1)]]]))   # and a wall, which is none
    assert len(ground.t) == 4 and ground.under(3, 1, 4, 2)[0] == 0 and ground.under(3, 4, 4, 2)[0] == 5
    assert ground.under(3, -3, 4, 2) is None and ground.under(300, 0, 4, 2) is None
    assert plain(slope=0.25).under(8, 2, 0, 1) == pytest.approx((2.0, 0.25, 0.0))


def test_mist_covers_a_dark_screen_as_it_covers_light():
    for cover in (0.0, 0.05, 0.2, 0.6, 1.0):
        shown = M.veil(cover, 0.6)
        assert shown == pytest.approx(cover, abs=1e-6) if cover in (0.0, 1.0) else cover < shown < 1
    record = M.mist_record(dict(at=np.array([1.0, 2.0, 3.0]), width=8.0, height=3.0, turn=0.07, slope=(0.5, -3.0), groups=(1, 2, 3, 4),
                                colour=np.array([0.5, 1.0, 0.25]), cover=1e-5))
    assert record == (1.0, 2.0, 3.0, 8.0, 3.0, 0.07, 128, 255, 64, 1, 32, -127, 0, 1, 2, 3, 4) and M.MIST.pack(*record)
    picture = M.mist_picture(np.full((64, 64, 4), 0.07, np.float32))
    r = np.hypot(*np.meshgrid((np.arange(64) + 0.5) / 32 - 1, (np.arange(64) + 0.5) / 32 - 1))
    assert picture.max() == 255 and (picture[..., :1] == picture).all() and not picture[r > 0.97].any() and (picture[r < 0.6] == 255).all()


def test_small_lights_keep_the_numbers_of_the_game(game_dir):
    """Action 27, FXClusterAppearance_PointSprite: its record as FUN_14117E720 builds it (KB 260)."""
    bank = M.Bank(game_dir, 'm12_00_00_00')
    (alone,), skipped = M.Effect(bank.effect(120008)).emitters()
    f = alone['action']['fields']
    assert alone['action']['kind'] == M.POINTS and not skipped and (f['TextureID'], f['BlendMode']) == (12, 0) and f['Scale2Y'] is f['Scale2X']
    assert f['Duration'] == pytest.approx(10 / 3) and M.girth(alone) == pytest.approx(0.12) and M.one_card(alone)
    book, why = M.bake(bank, 120008)                      # those around one point are a flip book like any other
    assert why is None and book['record'][1] < 1 and book['image'][..., 2].max() == 255
    mist, lights = M.Effect(bank.effect(120002)).emitters()[0]
    assert M.is_mist(mist) and M.alive(mist) == 32 and M.is_light_field(lights) and M.alive(lights) == 100
    assert M.bake(bank, 120002)[1] == 'spread over 35 m'
    l = M.light_field(lights, np.array([1.0, 2.0, 3.0]), np.eye(3), (1, 0, 0, 0))
    assert l['axes'].tolist() == [[5, 0, 0], [0, 2.5, 0], [0, 0, 15]] and l['count'] == 100
    assert l['size'] == pytest.approx([0.08, 0.04]) and l['life'] == pytest.approx(10 / 3) and l['pace'] == pytest.approx((0.5, 1.0))
    assert l['speed'] == pytest.approx((0.06, 0.28)) and l['fade'] == pytest.approx([0.1, 0.1], abs=1e-3) and l['cone'] == pytest.approx(0.577, abs=1e-3)
    assert l['colour'][:3] == pytest.approx([0.706, 0.784, 1.0], abs=1e-3)
    record = M.light_record(l, 0.5)
    assert record[-9:] == (90, 100, 128, 106, 100, 0, 1, 0, 0, 0)[-9:] and len(M.LIGHTS.pack(*record)) == M.LIGHTS.size
    picture, bright = M.light_picture(bank.cell(12, 0, 1))
    assert picture.max() == 255 and 0 < bright <= 1 and not picture[0].any() and not picture[:, -1].any()


@pytest.mark.skipif(not os.environ.get('DS_BUNDLE_MAPS') or not Path(TEX3DS).is_file(), reason='needs a converted map (DS_BUNDLE_MAPS) and tex3ds')
def test_real_forest_gets_its_mist_and_its_lights(game_dir, tmp_path):
    maps = Path(os.environ['DS_BUNDLE_MAPS'])
    shutil.copy(maps / 'm12_00_00_00' / 'collision.dsc', tmp_path)
    report = M.convert(game_dir, 'm12_00_00_00', tmp_path, Path(TEX3DS), tmp_path / 'cache')
    assert set(report['left']) == {41202, 41203, 41206, 41220}        # no card can show them, or the reader does not know them
    assert {k: v['placed'] for k, v in report['fields'].items()} == {120001: 4, 120002: 13, 120003: 10, 120004: 7}
    data = (tmp_path / 'effects.dfx').read_bytes()
    _, version, books, placed, _, both = M.HEADER.unpack_from(data)
    mist, lights = both & 0xffff, both >> 16
    assert (version, books, placed, lights) == (2, 18, 61, 34) and 60 < mist <= M.MAX_MIST
    ground = M.Ground.read(tmp_path / 'collision.dsc')
    at = 20 + books * M.EFFECT.size + placed * M.PLACED.size
    rows = [M.MIST.unpack_from(data, at + i * M.MIST.size) for i in range(mist)]
    assert all(ground.under(*r[:3], 0.01) is not None and any(r[-4:]) and 5 < r[9] < 128 for r in rows)
    assert {(r[3], r[4]) for r in rows} == {(8.0, 3.0), (8.0, 4.0), (7.0, 3.25)}
    assert (tmp_path / 'mist.t3x').is_file() and (tmp_path / 'lights.t3x').is_file()


def test_real_torch_and_candle(game_dir):
    bank = M.Bank(game_dir, 'm14_00_00_00')
    found, skipped = M.Effect(bank.effect(530)).emitters()
    assert [(e['action']['fields']['BlendMode'], e['action']['fields']['TextureID']) for e in found] == [(2, 20035), (4, 20018), (4, 20030), (4, 1037), (4, 14)]
    assert [round(e['interval'], 3) for e in found][:4] == [0.333, 0.15, 0.75, 0.333] and not skipped
    with_sparks, without = M.particles(found, 530), M.particles(found[:4], 530)       # the sparks change nothing of the flame
    assert found[4]['action']['kind'] == M.POINTS and with_sparks[1] == without[1]
    assert all((a['origin'] == b['origin']).all() and a['chance'] == b['chance'] for a, b in zip(with_sparks[0], without[0]))
    torch, why = M.bake(bank, 530)
    assert why is None
    ident, width, height, bottom, seconds, bright, frames, columns, rows, pixels = torch['record']
    assert (ident, frames, pixels) == (530, 16, 64) and 0.8 < width < 1.6 and 1.4 < height < 2.6 and -0.8 < bottom < -0.3
    pictures = [torch['image'][i // 4 * 64:i // 4 * 64 + 64, i % 4 * 64:i % 4 * 64 + 64].astype(float) for i in range(16)]
    mean = np.mean(pictures, axis=0)
    row = lambda metres: int((bottom + height - metres) / height * 64)
    flame, smoke = mean[row(0.1), 32], mean[row(1.0), 32]
    assert flame[0] > 1.4 * flame[2] and flame[0] > 120         # orange at the wick
    assert abs(smoke[0] - smoke[2]) < 0.15 * smoke[0] and smoke[3] > 40   # grey a metre above it
    candle, why = M.bake(M.Bank(game_dir, 'm17_00_00_00'), 511)
    assert why is None and candle['record'][1] == pytest.approx(1.6, abs=0.2) == candle['record'][2]
    first = candle['image'][:64, :64, :3].max(axis=2).astype(float)
    assert 2 <= (first > 0.6 * first.max()).sum() < 40           # a flame of a few centimetres in a wide faint glow
    glow = candle['image'][32, 16].astype(int)
    assert glow[0] > glow[1] > glow[2] > 0 and glow[0] < 0.5 * first.max()


@pytest.mark.skipif(not Path(TEX3DS).is_file(), reason='tex3ds not available')
def test_real_map_keeps_the_places_of_the_game(game_dir, tmp_path):
    from soulstruct.darksouls1r.maps import MSB
    from dsconv.gamedir import detect_game, find_map_sources
    out = tmp_path / 'map'
    out.mkdir()
    (out / 'effect_5.t3x').write_bytes(b'left over')
    report = M.convert(game_dir, 'm14_00_00_00', out, Path(TEX3DS), tmp_path / 'cache')
    assert sorted(p.name for p in out.iterdir()) == [*(f'effect_{i}.t3x' for i in range(4)), 'effects.dfx', 'effects_report.json']
    data = (out / 'effects.dfx').read_bytes()
    _, _, books, count, crc, _ = M.HEADER.unpack_from(data)
    assert (books, count, report['placed'], report['gpu_bytes']) == (4, 104, 104, 4 * 65536) and crc == zlib.crc32(data[20:])
    kinds = [struct.unpack_from('<I', data, 20 + 32 * i)[0] for i in range(books)]
    placed = [p for p in (M.PLACED.unpack_from(data, 20 + 32 * books + 36 * i) for i in range(count)) if kinds[p[3]] == 530]
    points = [e for e in MSB.from_path(find_map_sources(detect_game(game_dir), 'm14_00_00_00').msb).vfx if e.vfx_id == 530]
    wanted = sorted(tuple(np.float32(coords.game_point_to_runtime(e.attached_region.translate)).tolist()) for e in points)
    assert len(placed) == 99 and sorted(p[:3] for p in placed) == wanted


@pytest.mark.skipif(not Path(TEX3DS).is_file(), reason='tex3ds not available')
def test_what_a_script_lights_on_an_object_is_placed_there(game_dir, tmp_path):
    """Darkroot's seal doors: event 11200100 lights the dummies 200 of o2110 and o2111."""
    from soulstruct.darksouls1r.maps import MSB
    out = tmp_path / 'map'
    out.mkdir()
    report = M.convert(game_dir, 'm12_00_00_00', out, Path(TEX3DS), tmp_path / 'cache')
    data = (out / 'effects.dfx').read_bytes()
    _, _, books, count, *_ = M.HEADER.unpack_from(data)
    kinds = [struct.unpack_from('<I', data, 20 + 32 * i)[0] for i in range(books)]
    placed = [M.PLACED.unpack_from(data, 20 + 32 * books + 36 * i) for i in range(count)]
    assert kinds == [120010, 120009, 120008, 100, 120011, 120014, 120012, 120013, 120020, 120021, 120027,
                     41200, 41201, 41204, 41207, 41208, 41236, 41237]
    lit = {p[5]: (kinds[p[3]], p[4], p[:3], p[6:]) for p in placed if p[4]}
    doors = {int(o.entity_id): o for o in MSB.from_path(game_dir / 'map/MapStudio/m12_00_00_00.msb').objects if int(o.entity_id) in (1201000, 1201010)}
    assert {e: v[:2] for e, v in lit.items()} == {1201000: (120020, 200), 1201010: (120021, 200)}
    for entity, (_, _, at, groups) in lit.items():
        assert at == tuple(np.float32(coords.game_point_to_runtime(doors[entity].translate)).tolist()) and any(groups)
    assert sorted(p[5] for p in placed if kinds[p[3]] == 100) == [1203100, 1203101, 1203102, 1203103]     # Dusk's signs


def test_over_the_limit_cues_stay_then_the_most_placed_then_the_largest(tmp_path, monkeypatch):
    from soulstruct.darksouls1r.maps import MSB
    monkeypatch.setattr(M, 'MAX_EFFECTS', 4)
    monkeypatch.setattr(M, 'find_map_sources', lambda *_: SimpleNamespace(msb=tmp_path / 'msb'))
    monkeypatch.setattr(M, 'detect_game', lambda game: game)
    monkeypatch.setattr(M, 'Bank', lambda *_: None)
    monkeypatch.setattr(M, 'write', lambda path, effects, placed, *_: written.extend((effects, placed)))
    monkeypatch.setattr(M.T, 'Tex3dsConverter', lambda *_: SimpleNamespace(convert_all=lambda jobs, out: []))
    size = {1: 0.5, 2: 1.0, 3: 9.0, 4: 0.1, 5: 1.0}
    monkeypatch.setattr(M, 'bake', lambda bank, i, floor=None: (dict(record=(i, size[i], size[i]), image=np.zeros((4, 4, 4), np.uint8), note={}), None))
    (tmp_path / 'msb').write_bytes(b'')
    where = SimpleNamespace(translate=(0, 0, 0))
    point = lambda i, entity=0, dummy=0: SimpleNamespace(vfx_id=i, attached_region=where, attached_part=None, entity_id=entity, dummy=dummy)
    monkeypatch.setattr(MSB, 'from_path', lambda path: SimpleNamespace(vfx=[point(1)] * 9 + [point(2)] * 3 + [point(3), point(4, 40)]))
    monkeypatch.setattr(M, 'script_effects', lambda *_: ({4}, [point(5, 50, 7)]))
    monkeypatch.setattr(M.story_scene, 'scene_effects', lambda *_: [])
    written = []
    left = M.convert(tmp_path, 'm12_01_00_00', tmp_path, None, tmp_path)['left']
    # Of the three placed once the cue stays, however small it is, and then the larger one.
    assert [e[0] for e in written[0]] == [1, 2, 3, 4] and {k: v['why'] for k, v in left.items()} == {5: 'over the limit'}
    assert written[1][-1] == (0.0, 0.0, 0.0, 3, 0, 40, 0, 0, 0, 0)
    monkeypatch.setattr(M, 'MAX_EFFECTS', 5)
    written.clear()
    assert not M.convert(tmp_path, 'm12_01_00_00', tmp_path, None, tmp_path)['left']
    assert [e[0] for e in written[0]] == [1, 2, 3, 4, 5] and written[1][-1] == (0.0, 0.0, 0.0, 4, 7, 50, 0, 0, 0, 0)


def test_cues_are_what_an_event_with_an_action_button_switches(game_dir):
    from soulstruct.darksouls1r.maps import MSB
    def found(map_id):
        cues, lit = M.script_effects(game_dir, map_id, MSB.from_path(game_dir / f'map/MapStudio/{map_id}.msb'))
        return cues, [(e.vfx_id, e.entity_id, e.dummy) for e in lit]
    assert found('m12_00_00_00') == ({100, 120020, 120021}, [(120020, 1201000, 200), (120021, 1201010, 200)])
    assert found('m10_00_00_00') == (set(), [(100013, 1001400, 10)])                # a lamp of the Depths: scenery


def test_a_glow_ends_softly_at_the_floor_it_stands_on(monkeypatch):
    flat = lambda height: M.Ground(np.array([[[-50, height, -50], [0, height, 50], [50, height, -50]]], float))
    assert M.standing([(0, 1.1, 0), (1, 1.0, 1), (2, 3.0, 2)], flat(1)) == pytest.approx(-0.05, abs=0.06)
    assert M.standing([(0, 1.1, 0), (1, 3.0, 1)], flat(1)) is None              # half of them hang
    found = [emitter(size=1.6)]
    monkeypatch.setattr(M, 'Effect', lambda data: SimpleNamespace(emitters=lambda: (found, [])))
    whole, cut = M.bake(Bank(found), 7)[0], M.bake(Bank(found), 7, 0.0)[0]
    _, wide, tall, bottom = whole['record'][:4]
    assert bottom < -0.2 and cut['record'][:4] == (7, wide, pytest.approx(tall + bottom), 0)
    n = cut['record'][-1]
    rows = cut['image'][:n, :n].sum(axis=2).max(axis=1)
    assert rows[-1] < 0.2 * rows.max() < rows[n // 2]                               # clear at the floor, whole above it
    assert M.bake(Bank(found), 7, bottom + tall * 0.9)[0]['record'] == whole['record']    # what falls from a ledge stays


def test_a_zone_opens_the_effect_bank_of_its_whole_map(game_dir):
    """The lower Burg is a part of m10_01: its column of smoke lies in that map's own bank."""
    book, why = M.bake(M.Bank(game_dir, 'm10_03_00_00'), 100101)
    assert why is None and 5 < book['record'][1] < 8 and 20 < book['record'][2] < 28


def test_converting_all_maps_names_the_effects_over_the_limit(tmp_path, monkeypatch, capsys):
    import json
    monkeypatch.syspath_prepend(ROOT / 'tools' / 'roadmap')
    import convert_all as C
    bundle, map_dir, work = tmp_path / 'bundle', tmp_path / 'map', tmp_path / 'work'
    for path in (bundle / 'chars' / 'c0000' / 'c0000.dsa', bundle / 'maps' / C.SHARED_FROM / 'bombs.bfx', map_dir / 'scene.dsm'):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b'')
    left = {'5': dict(placed=1, why='no effect file')}

    def step(command, **_):
        if 'dsconv.streaming_cells' in command:
            (work / 'scene.dsm').write_bytes(b'')
        elif 'dsconv.fog_gates' in command:
            (work / 'fog').mkdir()
            (work / 'fog' / 'fog_gates.fgx').write_bytes(b'')
        elif 'dsconv.map_effects' in command:
            (map_dir / 'effects_report.json').write_text(json.dumps(dict(left=left)))
    monkeypatch.setattr(C.subprocess, 'run', step)
    C.finish(tmp_path, 'm12_01_00_00', map_dir, bundle, tmp_path / 'tex3ds', work, None)
    assert capsys.readouterr().err == ''
    monkeypatch.setattr(M, 'MAX_EFFECTS', 0)                   # the reason as the converter words it
    monkeypatch.setattr(M.story_scene, 'scene_effects', lambda *_: [])
    monkeypatch.setattr(M, 'find_map_sources', lambda *_: SimpleNamespace(msb=tmp_path / 'msb'))
    monkeypatch.setattr(M, 'detect_game', lambda game: game)
    monkeypatch.setattr(M, 'Bank', lambda *_: None)
    monkeypatch.setattr(M, 'bake', lambda bank, i, floor=None: (dict(record=(i, 1, 1)), None))
    monkeypatch.setattr(M, 'script_effects', lambda *_: (set(), []))
    (tmp_path / 'msb').write_bytes(b'')
    from soulstruct.darksouls1r.maps import MSB
    events = [SimpleNamespace(vfx_id=i, attached_region=0) for i in (120010, 120010, 120011)]
    monkeypatch.setattr(MSB, 'from_path', lambda path: SimpleNamespace(vfx=events))
    left.update(M.convert(tmp_path, 'm12_01_00_00', map_dir, None, None)['left'])
    C.finish(tmp_path, 'm12_01_00_00', map_dir, bundle, tmp_path / 'tex3ds', work, None)
    line = capsys.readouterr().err
    assert line.startswith('warning: m12_01_00_00: 2 kinds of effects at 3 places') and line.endswith(' 120010 120011\n')


def test_endless_particles_are_born_once():
    """Effect 100001 of the Depths: 12 particles that live for nine hours, "every" sixtieth of a second. Not 24 million of them."""
    row = dict(action=dict(kind=71, fields=dict(Duration=33333.33, DurationMult=1.0)), many=12, interval=1 / 60, limit=-1)
    assert M.alive(row) == 12 and M.alive(dict(row, births=3)) == 36


def test_an_effect_too_large_for_one_card_leaves_the_others_their_file(monkeypatch):
    # The scene effect 41820 of m18_00 is 225 m high: with it the game refused every fire of the map.
    size = {1: (1.0, 2.0, -0.5), 2: (6.2, 225.0, -109.4), 3: (1.0, 2.0, -200.5), 4: (200.0, 200.0, -200.0)}
    monkeypatch.setattr(M, 'bake', lambda bank, i, floor=None, small=False: (dict(record=(i, *size[i], 1.6, 1.0, 16, 4, 4, 32)), None))
    chosen = M.choose(None, {i: [0] for i in size}, set())
    assert {i for i in size if chosen[i][0]} == {1, 4}
    assert {chosen[i][1] for i in (2, 3)} == {'too large for one card'}

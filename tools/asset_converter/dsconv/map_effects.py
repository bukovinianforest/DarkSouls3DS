"""Effects a map places (torches, candles, drips, steam) as looping billboards.

The MSB puts FXR1 particle effects at points. Hundreds of particles per torch are out of reach of the 3DS, so each
effect is simulated here once, made periodic and drawn from the side into a flip book: the runtime draws one card per
placed effect. DFX1 keeps the placement, draw groups and entity of the MSB and the emitters' own textures, sizes,
colours, rates and lifetimes; what the map's script lights on an object (2006[04]) is placed with that object's entity
and dummy. Port policies: a fixed random seed, straight curves between spline keys, no drag, one side view for every
direction, child emitters run once and not once per parent particle.

An emitter that fills a whole field has no side to draw it from. Two kinds of them are kept another way (DFX1 version 2):
standing mist becomes a few soft cards on the ground of its box, which hold as much mist as its particles do together, and
small lights stay lights, which the runtime lets come and go by the emitter's own numbers. Wide additive haze is one faint mist card a place (ONE, ONE_MINUS_SRC_ALPHA, so it tints more than it adds). The
others (dust and spray that rushes) are left out and named in the report.
"""
from pathlib import Path
from types import SimpleNamespace
import argparse
import hashlib
import json
import math
import random
import struct
import zlib
import numpy as np
from . import coords, formats as F, story_scene, textures as T
from .bomb_fxr import LAYOUTS, Reader, value
from .fog_gates import FOG_WALLS
from .gamedir import detect_game, find_map_sources
from .map_zones import base_map
from .pipeline import _draw_groups

HEADER = struct.Struct('<4sHHIII')                       # magic, version, effects, placements, CRC, reserved
EFFECT = struct.Struct('<I5f4H')                         # FXR id, width, height, bottom, seconds, brightness; frames, columns, rows, pixels
PLACED = struct.Struct('<3fHHI4I')                       # position, effect, dummy of the object or 0, entity, draw groups
MIST = struct.Struct('<3f3f4B2bH4I')                     # ground, width, height, turn; colour, cover; slope, zero, draw groups
LIGHTS = struct.Struct('<3f9f2ff2f2ff2f4BHH4I')          # place, half axes, size, life, pace, speed, cone, fade; colour, count, zero, draw groups
MAX_EFFECTS, MAX_PLACED = 48, 256                        # visuals/map_effects_file.h
KEPT_BIG = 12                                            # books ranked above this are baked at 32 px (16 KB, not 64 KB)
MAX_BOOK_BYTES = 1280 * 1024                             # linear memory of one map's flip books (m12_01 needs about 1.2 MB of its 42)
MAX_MIST, MAX_FIELDS, MAX_LIGHTS = 256, 64, 128
LARGEST_CARD = 200.0                                     # metres; the game refuses the whole file for one larger card (loadEffects)
FRAMES, COLUMNS = 16, 4
OVER, ADD = (2, 6), (0, 4, 7)                            # blend modes; the others need what is behind them
LODS = (2116, 2117)
PARALLEL = 50                                            # emitters of one effect
ENDLESS = 20.0                                           # seconds: a longer life is one that never ends
WIDEST = 8.0                                             # metres: no card can stand for what is born all over a wood or a lava lake
SPRAY = (12.0, 3.0)                                      # unless particles a third as wide fill it: the foot of a waterfall
POINTS = 27                                              # the action of small round lights (KB 260)
VEIL = 70                                                # the action of a billboard with up to three textures (fog_gates.FogReader)
STANDS = 4.0                                             # seconds a particle lives in what is mist and not spray, dust or steam
HAZE = 2.0                                               # the same for additive haze, which lives shorter than mist
HAZE_COVER = (0.08, 0.15)                                # least and most cover of haze: the mist card also darkens what is behind it; fainter is left out
MIST_SIZE = 2.0                                          # metres: smaller particles are leaves and sparks
LAYERS = 2.0                                             # how many particles thick a bank of mist is about to be
SIDE = 64                                                # pixels of the mist's picture
WALLS = (0.05, 0.15, 0.25, 0.35)                         # display values of what stands behind mist
GAMMA = 2.2                                              # the shader's own exponent
BEHIND = 0.25                                            # display value of the wall an effect is matched on
ON_FLOOR = 0.3                                           # metres between an effect's point and the floor it stands on
SUNK = (0.1, 0.6)                                        # metres and share of a card under the floor: more is what falls from a ledge
SOFT_FLOOR = 0.35                                        # the soft end over the floor, in shares of what was cut off
BUTTONS = {(3, 5), (3, 18), (3, 19)}                     # conditions of an event script: an action button


def veil_layout():
    """FXR action 70 as fog_gates.FogReader reads it (SoulsFormatsNEXT ClusterAppearanceMultiTexBillboardActionData70), to Color2A."""
    scalars = 'Duration:f DurationMult:f LifetimeVariance:f AttachedBool:i RenderDepth:f _:i TextureID1:i TextureID2:i TextureID3:i OrientationMode:i BlendMode:i Unk8:i'
    names = ('Scale1X Scale1Y Scale2X Scale2Y RotX RotY RotZ RotSpeedX RotSpeedY RotSpeedZ Tex1UVOffsetX Tex1UVOffsetY Tex1UVScrollX Tex1UVScrollY '
             'Tex2UVOffsetX Tex2UVOffsetY Tex2UVScrollX Tex2UVScrollY Tex3UVOffsetX Tex3UVOffsetY Tex3UVScrollX Tex3UVScrollY '
             'Color1R Color1G Color1B Color1A Color2R Color2G Color2B Color2A').split()
    return scalars + ' ' + ' '.join(n + ':F' for n in names)


class Effect(Reader):
    """The emitters of an effect's nearest level of detail, whatever holds them."""
    layouts = {**LAYOUTS, POINTS: 'Duration:f DurationMult:f LifetimeVariance:f _:i RenderDepth:f _:i TextureID:i BlendMode:i _:v '
               'Scale1X:F Scale2X:F Color1R:F Color1G:F Color1B:F Color1A:F Color2R:F Color2G:F Color2B:F Color2A:F', VEIL: veil_layout()}

    def pair(self, at):
        kind = self.integer(at)
        if kind == 85:
            return self.read('ff', at + 8)
        if kind == 79:
            return self.read('ii', at + 8)
        v = self.node(at)
        return v, v

    def emitters(self):
        root = self.integer(8)
        if self.integer(root) != 133:
            raise ValueError('missing FXR root')
        found, skipped, seen = [], [], set()

        def billboard(at, **row):
            if self.integer(at) != 38:
                return
            action = self.action(self.node(at))
            if not action:
                return
            fields = action.get('fields', {})
            if action['kind'] == POINTS:                 # one size for both sides
                fields['Scale2Y'] = fields['Scale2X']
            if action['kind'] == VEIL:                   # drawn as an ordinary card with its first texture; the others are not known to matter
                fields['TextureID'] = fields['TextureID1']
            if action['kind'] in (POINTS, 59, 71, VEIL) and fields['BlendMode'] in OVER + ADD and len(found) < PARALLEL:
                found.append(dict(row, action=action))
            else:
                skipped.append(dict(action=action['kind'], blend=fields.get('BlendMode'), model=fields.get('ModelID')))

        def motion(at):
            return self.action(self.node(at)) if self.integer(at) == 38 else None

        def walk(c):
            if not c['at'] or c['at'] in seen:
                return
            seen.add(c['at'])
            for at in c['nodes']:
                if self.integer(at) not in (37, 38):
                    continue
                ident, child = self.integer(at + 8), self.container(self.integer(at + 16))
                n = child['nodes']
                if ident in LODS and n:
                    walk(dict(at=-child['at'], nodes=n[:1]))
                    continue
                if ident == 2023 and len(n) > 13:
                    billboard(n[11], emitter=motion(n[12]), movement=motion(n[13]), many=self.node(n[6]),
                              births=self.node(n[7]), interval=self.node(n[8]), limit=self.node(n[10]))
                elif ident in (2032, 2034) and len(n) > 9:
                    count, interval = self.pair(n[7]), self.pair(n[9])
                    billboard(n[0], emitter=motion(n[1]), movement=motion(n[2]), limit=self.node(n[14]),
                              many=max(1, round(sum(count) / 2)), interval=sum(interval) / 2)
                elif ident == 2101 and len(n) > 4:
                    billboard(n[4], emitter=None, movement=None, many=1, interval=0, limit=1)
                walk(child)
        walk(self.container(root + 80))
        walk(self.container(root + 120))
        if self.integer(root + 168):                     # what the first state of the effect does
            state = self.integer(root + 160)
            at, count = self.integer(state + 8), self.read('ii', state + 16)[1]
            for i in range(count):
                walk(self.container(at + 48 * i + 8))
        found.sort(key=lambda row: row['action']['kind'] == POINTS)   # last, so that the chances of the others stay theirs
        return found, skipped


def curve(field, time=0.0, chance=0.5, default=0.0):
    if field is None:
        return default
    if field['kind'] == 8:                               # spline keys: the tangents are not known, so straight between them
        field = dict(field, kind=4)
    return value(field, time, chance, default)


def spread(row):
    """How wide the field is that an emitter gives birth over."""
    shape = (row['emitter'] or {}).get('fields', {})
    return max(curve(shape.get('EmitterSizeX')), curve(shape.get('EmitterSizeZ')), 2 * curve(shape.get('EmitterRadius')))


def pace(f, chance=0.5):
    """How long a particle lives, of its full life: least + extent * random, as every ranged field here."""
    return max(f.get('DurationMult', 1) + f.get('LifetimeVariance', 0) * chance, 0)


def girth(row, chance=0.5):
    """How wide a particle is once it has grown."""
    f = row['action']['fields']
    return curve(f.get('Scale1X'), 0, chance, 1.0) * max(curve(f.get('Scale2X'), t, chance, 1.0) for t in (0.0, 0.5, 1.0, f.get('Duration', 0)))


def one_card(row):
    """Whether a flip book can show what an emitter gives birth to."""
    return spread(row) <= WIDEST or (row['action']['kind'] == 71 and spread(row) <= min(SPRAY[0], SPRAY[1] * girth(row)))


def particles(emitters, seed):
    """(particles, seconds of the loop): every emitter's births are spread over a loop it repeats exactly."""
    rows = [e for e in emitters if e['action']['kind'] == 59 or e['action']['fields'].get('Duration', 0) * pace(e['action']['fields']) > 0]
    slowest = max([e['interval'] for e in rows if e['action']['kind'] != 59] + [0])
    loop = min(max(1.6, slowest), 3.2)
    pulse = max([v['times'][-1] for e in rows if e['action']['kind'] == 59 for v in e['action']['fields'].values()
                 if isinstance(v, dict) and v['kind'] in (16, 17)] + [0])
    if 0.4 <= pulse <= 3.2:                              # what stands still and pulses closes its own circle
        loop = pulse * max(1, round(loop / pulse))
    rng, out = random.Random(seed), []
    for e in rows:
        f = e['action']['fields']
        if e['action']['kind'] == 59:                    # stands still for as long as the effect lives
            out.append(dict(fields=f, still=True, born=0.0, life=loop, clock=1.0, since=0.0, chance=0.5, origin=np.zeros(3), speed=np.zeros(3), fall=0.0))
            continue
        lasts = f['Duration'] * pace(f)
        interval = max(e['interval'], 1 / 30)
        if e['limit'] > 0:                               # so many are alive at once
            interval = max(interval, lasts * e['many'] / max(e['limit'], e['many']))
        endless = lasts > ENDLESS                        # born once, all of them; then they only stand there
        births = max(1, e.get('births', 1)) if endless else max(1, round(loop / interval))
        settled = max([v['times'][-1] for v in f.values() if isinstance(v, dict) and v['kind'] in (4, 5, 8)] + [0.0])
        ef = (e['emitter'] or {}).get('fields', {})
        mf = (e['movement'] or {}).get('fields', {})
        for i in range(min(births * e['many'], 240)):
            chance = rng.random()
            polar = math.acos(1 - rng.random() * (1 - math.cos(math.radians(min(180, abs(curve(ef.get('EmitterDegree'), 0, chance)))))))
            around = rng.uniform(0, 2 * math.pi)
            out_ = np.array([math.sin(polar) * math.cos(around), math.cos(polar), math.sin(polar) * math.sin(around)])
            way = ef.get('EmitterDirectionMode', ef.get('EmitterMovementMode', 1))
            if way in (2, 5):
                out_[1] = -out_[1]
            elif way == 0 and (e['emitter'] or {}).get('kind') == 28:
                out_ = out_[[0, 2, 1]]                   # ahead of the effect
            origin = np.zeros(3)
            if (e['emitter'] or {}).get('kind') == 32:
                origin = np.array([rng.uniform(-0.5, 0.5) * curve(ef.get('EmitterSize' + c), 0, chance) for c in 'XYZ'])
            elif (e['emitter'] or {}).get('kind') == 31:
                origin = out_ * curve(ef.get('EmitterRadius'), 0, chance) * rng.random() ** (1 / 3)
            own = pace(f, chance)                        # a shorter life runs through its curves faster and so still fades out
            if endless:
                out.append(dict(fields=f, still=False, born=0.0, chance=chance, origin=origin, life=loop, clock=0.0, since=settled,
                                speed=np.zeros(3), fall=0.0))
            else:
                out.append(dict(fields=f, still=False, born=(i // e['many']) * loop / births, chance=chance, origin=origin,
                                life=f['Duration'] * own, clock=1 / max(own, 1e-3), since=0.0,
                                speed=out_ * curve(ef.get('EmitterSpeed'), 0, chance), fall=curve(mf.get('Gravity'), 0, chance)))
    return out, loop


def cards(rows, loop, time):
    """What stands in the air at `time`: (centre, half size, turn, colour, texture, frame, over)."""
    out = []
    for p in rows:
        f, chance = p['fields'], p['chance']
        age = (time - p['born']) % loop
        while age < p['life'] - 1e-9 or p['still']:
            at = p['since'] + age * p['clock']           # on the curves
            scale2 = (lambda c, d: curve(f.get('Scale2' + c), at, chance, d)) if not p['still'] else (lambda c, d: 1.0)
            name = 'Scale' if p['still'] else 'Scale1'
            wide = curve(f.get(name + 'X'), age if p['still'] else 0, chance, 1.0)
            high = curve(f.get(name + 'Y'), age if p['still'] else 0, chance, wide)
            size = (wide * scale2('X', 1.0) / 2, high * scale2('Y', 1.0) / 2)
            where = p['origin'] + p['speed'] * age - np.array([0, p['fall'] * age * age / 2, 0])
            turn = curve(f.get('RotZ'), 0, chance) + curve(f.get('RotSpeedZ'), 0, chance) * age * (p['clock'] > 0)
            if p['still']:
                colour = [curve(f.get('Color' + c), age, chance, 1.0) for c in 'RGBA']
            else:
                colour = [curve(f.get('Color1' + c), 0, chance, 1.0) * curve(f.get('Color2' + c), at, chance, 1.0) for c in 'RGBA']
            total = max(1, f.get('AnimFrameTotalCount', 1))
            frame = int(curve(f.get('AnimFrameInitial'), 0, chance) + curve(f.get('AnimFrameTimeline'), at, chance)) % total
            if colour[3] > 0.004 and min(map(abs, size)) > 0.002:
                out.append((where, size, turn, np.clip(colour, 0, 4), f['TextureID'], frame, f['BlendMode'] in OVER))
            if p['still']:
                break
            age += loop
    return out


def draw(items, box, pixels, cell):
    """One frame in linear light: what the effect adds, and the share of the background it lets through.

    As the game's billboard shader (FRPG_Sfx_SimpleSpriteType0.fpo): (texture * tint) ^ 2.2, weighted by the alpha."""
    x0, y0, x1, y1 = box
    light, clear = np.zeros((pixels, pixels, 3), np.float32), np.ones((pixels, pixels), np.float32)
    xs = x0 + (np.arange(pixels) + 0.5) * (x1 - x0) / pixels
    ys = y1 - (np.arange(pixels) + 0.5) * (y1 - y0) / pixels
    for where, half, turn, tint, texture, frame, over in sorted(items, key=lambda i: not i[6]):   # smoke behind the light
        c, s, reach = math.cos(turn), math.sin(turn), math.hypot(*half)
        ix = np.nonzero(np.abs(xs - where[0]) < reach)[0]
        iy = np.nonzero(np.abs(ys - where[1]) < reach)[0]
        if not len(ix) or not len(iy):
            continue
        dx, dy = np.meshgrid(xs[ix] - where[0], ys[iy] - where[1])
        image = cell(texture, frame)
        n = image.shape[0]
        u = ((dx * c + dy * s) / (2 * half[0]) + 0.5) * n - 0.5
        v = (0.5 - (dy * c - dx * s) / (2 * half[1])) * n - 0.5
        inside = (u > -0.5) & (u < n - 0.5) & (v > -0.5) & (v < n - 0.5)
        u, v = np.clip(u, 0, n - 1.001), np.clip(v, 0, n - 1.001)
        iu, iv = u.astype(int), v.astype(int)
        fu, fv = (u - iu)[..., None], (v - iv)[..., None]
        texel = ((image[iv, iu] * (1 - fu) + image[iv, iu + 1] * fu) * (1 - fv) +
                 (image[iv + 1, iu] * (1 - fu) + image[iv + 1, iu + 1] * fu) * fv)
        alpha = np.clip(texel[..., 3] * tint[3], 0, 1) * inside
        shown = (texel[..., :3] * tint[:3]) ** GAMMA * alpha[..., None]
        at = np.ix_(iy, ix)
        if over:
            light[at] = light[at] * (1 - alpha[..., None])
            clear[at] = clear[at] * (1 - alpha)
        light[at] += shown
    return light, clear


def blended(light, clear, scale=1.0):
    """(colour, cover) for ONE, ONE_MINUS_SRC_ALPHA on a screen that holds display values and not light.

    Light adds up before the display curve, so it lifts a bright wall less than a dark one: part of it becomes cover.
    Exact for a background as bright as BEHIND, close for the others. The cover keeps the 4 bits ETC1A4 has, the colour
    makes up for them; no cover at all would lose the colour as well (tex3ds)."""
    alone = light ** (1 / GAMMA)
    over = (light + clear[..., None] * BEHIND ** GAMMA) ** (1 / GAMMA)
    cover = np.clip(1 - (over - alone).mean(axis=-1) / BEHIND, 0, 1)
    steps = np.rint(cover / scale * 15)
    cover = np.where(alone.max(axis=-1) > 1 / 255, np.clip(steps, 1, 15), steps) / 15 * scale
    return np.clip(over - (1 - cover[..., None]) * BEHIND, 0, 1), cover


class Bank:
    """Effects and textures of one map: its own files, its block's, then the ones every map has."""

    def __init__(self, game, map_id):
        self.entries, self.cells, self.sheets = {}, {}, {}
        names = [base_map(map_id)[:6], map_id[:3], 'CommonEffects']
        self.game = game
        for name in names:
            self.add(name)

    def add(self, name):
        from soulstruct.containers import Binder
        path = self.game / f'sfx/FRPG_SfxBnd_{name}.ffxbnd.dcx'
        if path.is_file():
            for e in Binder.from_path(path).entries:
                self.entries.setdefault(Path(e.name.replace('\\', '/')).name.lower(), e.data)

    def effect(self, ident):
        return self.entries.get(f'f{ident:07d}.ffx')

    def cell(self, texture, frame, columns):
        from PIL import Image, ImageFilter
        from soulstruct.containers import TPF
        key = (texture, frame, columns)
        if key not in self.cells:
            if texture not in self.sheets:
                self.sheets[texture] = T.decode_dds(TPF.from_bytes(self.entries[f's{texture:05d}.tpf']).textures[0].data)[0]
            sheet = self.sheets[texture]
            size = sheet.shape[1] // max(1, columns)
            y, x = (frame // columns) * size, (frame % columns) * size
            if y + size > sheet.shape[0]:
                y = 0
            image = Image.fromarray(sheet[y:y + size, x:x + size]).resize((64, 64), Image.Resampling.BOX)
            if columns == 1:                             # a glow drawn large shows the steps of its compressed blocks
                image = Image.fromarray(np.dstack([np.asarray(c.filter(ImageFilter.GaussianBlur(1.5))) for c in image.split()]))
            self.cells[key] = np.asarray(image, np.float32) / 255
        return self.cells[key]


def standing(places, ground):
    """How high over an effect's own point the floor is, when the effect stands on it nearly everywhere, else None."""
    floors = [ground.under(*at, 1.0) for at in places]
    over = sorted(f[0] - at[1] for f, at in zip(floors, places) if f is not None)
    if sum(abs(x) <= ON_FLOOR for x in over) * 3 < len(places) * 2 or not over:
        return None
    return over[len(over) // 2]


def bake(bank, ident, floor=None, small=False, schedule=None):
    """The flip book of one effect, or why there is none. What lies under `floor` is not drawn, and the picture ends softly
    there: the depth test would cut a glow in a hard line along the ground. `small`: at most 32 pixels, for the books of the
    tail of a map's ranking."""
    data = bank.effect(ident)
    if data is None:
        return None, 'no effect file'
    found, skipped = Effect(data).emitters()
    if not found:
        return None, f'nothing a card can show ({len(skipped)} other layers)'
    wide = max(map(spread, found))
    found = [e for e in found if one_card(e)]
    if not found:
        return None, f'spread over {wide:.0f} m'
    columns = {e['action']['fields']['TextureID']: max(1, e['action']['fields'].get('AnimFrameSliceCountPerRow', 1)) for e in found}
    missing = [t for t in columns if f's{t:05d}.tpf' not in bank.entries]
    if missing:
        return None, f'textures {missing} missing'
    rows, loop = (schedule or particles)(found, ident)   # `schedule`: strike_effects.py bakes one life, not a loop
    frames = [cards(rows, loop, i * loop / FRAMES) for i in range(FRAMES)]
    every = [i for f in frames for i in f]
    if not every:
        return None, 'shows nothing'
    reach = [(w[0] - math.hypot(*h), w[1] - math.hypot(*h), w[0] + math.hypot(*h), w[1] + math.hypot(*h)) for w, h, *_ in every]
    whole = [min(r[0] for r in reach), min(r[1] for r in reach), max(r[2] for r in reach), max(r[3] for r in reach)]
    cell = lambda texture, frame: bank.cell(texture, frame, columns[texture])
    # Only what can be seen: a wide faint glow must not take the pixels of the flame inside it.
    first = np.zeros((96, 96), np.float32)
    for f in frames:
        colour, cover = blended(*draw(f, whole, 96, cell))
        first = np.maximum(first, np.abs(colour - cover[..., None] * BEHIND).max(axis=2))
    if first.max() < 0.02:
        return None, 'shows nothing'
    on = first > max(0.08 * first.max(), 0.02)
    ys, xs = np.nonzero(on.any(1))[0], np.nonzero(on.any(0))[0]
    w, h = (whole[2] - whole[0]) / 96, (whole[3] - whole[1]) / 96
    side = max(-(whole[0] + xs[0] * w), whole[0] + (xs[-1] + 1) * w, 0.02)   # the card turns about the effect's own point
    box = (-side, whole[3] - (ys[-1] + 1) * h, side, whole[3] - ys[0] * h)
    sunk = 0.0 if floor is None else floor - box[1]
    if not SUNK[0] < sunk < SUNK[1] * (box[3] - box[1]):
        sunk = 0.0
    middle, tall = (box[1] + box[3]) / 2, (box[3] - box[1]) / 2
    if sunk:
        box = (box[0], floor, box[2], box[3])
    pixels = 64 if max(2 * side, box[3] - box[1]) > 0.5 and not small else 32
    line = (np.arange(2 * pixels) + 0.5) / pixels - 1
    height = box[3] - (np.arange(2 * pixels) + 0.5) * (box[3] - box[1]) / (2 * pixels)
    smooth = lambda x: np.clip(x, 0, 1) ** 2 * (3 - 2 * np.clip(x, 0, 1))
    fade = smooth((0.97 - np.hypot(line[None, :], ((height - middle) / tall)[:, None])) / 0.45)    # what was cut off ends softly, not in a square
    if sunk:
        fade = fade * smooth((height - floor) / (SOFT_FLOOR * sunk))[:, None]
    half = lambda x: x.reshape(pixels, 2, pixels, 2, -1).mean((1, 3))
    pictures = []
    for f in frames:
        light, clear = draw(f, box, pixels * 2, cell)
        pictures.append((half(light * fade[..., None]), half(1 - (1 - clear) * fade)[..., 0]))
    bright = max(max(float(x.max()) for x in blended(*p)) for p in pictures)
    sheet = np.zeros((FRAMES // COLUMNS * pixels, COLUMNS * pixels, 4), np.float32)
    for i, p in enumerate(pictures):
        y, x = (i // COLUMNS) * pixels, (i % COLUMNS) * pixels
        sheet[y:y + pixels, x:x + pixels] = np.dstack(blended(*p, bright))
    note = dict(effect=ident, emitters=len(found), skipped=skipped, widest=round(wide, 1), particles=len(rows), seconds=loop, box=[round(float(x), 3) for x in box],
                pixels=pixels, alive=max(map(len, frames)), textures=sorted(columns))
    image = np.rint(np.clip(sheet / bright, 0, 1) * 255).astype(np.uint8)
    return dict(record=(ident, 2 * side, box[3] - box[1], box[1], loop, bright, FRAMES, COLUMNS, FRAMES // COLUMNS, pixels),
                image=image, note=note), None


class Ground:
    """The floors of a converted collision.dsc: how high the ground is under a point, and how it slopes there."""

    def __init__(self, triangles):
        n = np.cross(triangles[:, 1] - triangles[:, 0], triangles[:, 2] - triangles[:, 0])
        up = n[:, 1] > 0.3 * np.maximum(np.linalg.norm(n, axis=1), 1e-9)
        self.t, self.n = triangles[up], n[up]
        flat = self.t[:, :, [0, 2]]
        self.low, self.high, self.squares = flat.min(1), flat.max(1), {}

    @classmethod
    def read(cls, path):
        c = F.read_collision(path.read_bytes())
        vertices = np.frombuffer(c.section('CVTX')[0], '<f4').reshape(-1, 3).astype(float)
        return cls(vertices[np.array([row[:3] for row in c.section('CTRI', F.COLL_TRIANGLE)], int)])

    def under(self, x, y, z, reach):
        """(height, slope along x, slope along z) of the floor nearest to y, or None when none is within `reach`."""
        p = np.array([x, z])
        square = (math.floor(x / 4), math.floor(z / 4))     # a field of cards asks for thousands of places close together
        if square not in self.squares:
            low = np.array(square) * 4.0
            self.squares[square] = np.nonzero((self.low <= low + 4).all(1) & (self.high >= low).all(1))[0]
        near = self.squares[square]
        near = near[(self.low[near] <= p).all(1) & (self.high[near] >= p).all(1)]
        a, b, c = (self.t[near, k][:, [0, 2]] for k in range(3))
        cross = lambda u, v: u[..., 0] * v[..., 1] - u[..., 1] * v[..., 0]
        area = cross(b - a, c - a)
        whole = np.where(area == 0, 1, area)
        v, w = cross(p - a, c - a) / whole, cross(b - a, p - a) / whole
        inside = (area != 0) & (v >= -1e-6) & (w >= -1e-6) & (v + w <= 1 + 1e-6)
        height = (self.t[near, 0, 1] + v * (self.t[near, 1, 1] - self.t[near, 0, 1]) + w * (self.t[near, 2, 1] - self.t[near, 0, 1]))[inside]
        if not len(height) or abs(height - y).min() > reach:
            return None
        k = abs(height - y).argmin()
        n = self.n[near][inside][k]
        return float(height[k]), float(-n[0] / n[1]), float(-n[2] / n[1])


def draw_groups(event):
    """The draw groups of the part an effect hangs on, zeroes without one: then it is always there."""
    part = event.attached_part
    return _draw_groups(part) if part is not None and hasattr(part, 'draw_groups') else (0, 0, 0, 0)


def alive(row):
    """How many particles of an emitter there are at one time."""
    f = row['action']['fields']
    births = row.get('births', -1)
    if f['Duration'] * pace(f) > ENDLESS:                 # born once (as in particles), whatever the interval: 100001 of the Depths
        return max(births, 1) * row['many']
    count = row['many'] * f['Duration'] * pace(f) / max(row['interval'], 1 / 60)
    return min(count, row['limit']) if row['limit'] > 0 else count


def is_haze(row):
    """Wide additive puffs (the haze over lava): a mist card shows them, as it blends ONE, ONE_MINUS_SRC_ALPHA (map_effects.cpp drawBatch)."""
    return row['action'].get('fields', {}).get('BlendMode') in ADD


def is_mist(row):
    f = row['action'].get('fields', {})
    return (row['action']['kind'] in (71, VEIL) and f['BlendMode'] in OVER + ADD and not one_card(row) and girth(row) >= MIST_SIZE and
            f['Duration'] * pace(f) >= (HAZE if is_haze(row) else STANDS))


def is_light_field(row):
    return row['action']['kind'] == POINTS and row['action']['fields']['BlendMode'] in ADD and not one_card(row)


def veil(cover, colour):
    """The cover that shows on a screen of display values what `cover` shows in linear light, over walls of WALLS."""
    wall = np.array(WALLS)
    shown = (wall ** GAMMA * (1 - cover) + colour ** GAMMA * cover) ** (1 / GAMMA)
    return float(np.mean(np.clip((shown - wall) / np.maximum(colour - wall, 0.05), 0, 1)))


def axes(place):
    """The three axes of an effect's place in the runtime's space, as rows."""
    linear, _ = coords.msb_matrix((0, 0, 0), tuple(place.rotate))
    return linear.T * coords.MIRROR


def box(row):
    f = (row['emitter'] or {}).get('fields', {})
    round_ = 2 * curve(f.get('EmitterRadius'))
    return np.array([max(curve(f.get('EmitterSize' + c)), round_) for c in 'XYZ'])


def banks(row, places, ground, taken, seed, thickest):
    """The cards of one emitter of mist: [(record, place)], and how many of them found no ground.

    `places`: (position, axes, draw groups) of the effect, `taken`: where cards stand already, `thickest`: the largest
    alpha of the texture. A card has about LAYERS particles behind each other; so many cards hold the mist of all."""
    f, size, number = row['action']['fields'], girth(row), alive(row)
    sides = box(row)
    width, high = min(2 * size, WIDEST), (sides[1] + size) / 2
    height = min(high, width / 2)
    whole = number * size * size * height / high         # what of the particles is that near to the ground, in square metres
    cards_ = 1 if is_haze(row) else max(1, math.ceil(whole / (LAYERS * width * 2 * height)))   # a field of haze has hundreds of places: one card each
    layers = whole / (cards_ * width * 2 * height)
    times = np.linspace(0, f['Duration'] if f['Duration'] * pace(f) <= ENDLESS else 0, 33)
    alpha = lambda t: curve(f.get('Color1A'), 0, 0.5, 1.0) * curve(f.get('Color2A'), t, 0.5, 1.0)
    settled = max([v['times'][-1] for v in f.values() if isinstance(v, dict) and v['kind'] in (4, 5, 8)] + [0.0])
    faint = np.mean([alpha(t) for t in times]) if times[-1] else alpha(settled)
    colour = np.clip([curve(f.get('Color1' + c), 0, 0.5, 1.0) * curve(f.get('Color2' + c), settled, 0.5, 1.0) for c in 'RGB'], 0, 1)
    if is_haze(row) and thickest * faint < HAZE_COVER[0]:
        return [], 0                                     # too faint to show over what a card hides
    rng, out, lost = random.Random(seed), [], 0
    for place, turned, groups in places:
        for _ in range(cards_):
            best = None
            for _ in range(24):                          # spread out: the one of some that is farthest from the others
                at = place + (np.array([rng.uniform(-0.5, 0.5) for _ in range(3)]) * sides) @ turned
                floor = ground.under(*at, size / 2)
                if floor is None:
                    continue
                spot = np.array([at[0], floor[0], at[2]])
                room = min([float(np.linalg.norm(spot - t)) for t in taken], default=1e9)
                if best is None or room > best[0]:
                    best = room, spot, floor[1:]
            if best is None or best[0] < width / 2:      # nothing to stand on, or mist enough there
                lost += 1
                continue
            taken.append(best[1])
            turn = curve(f.get('RotSpeedZ'), 0, rng.random()) * rng.choice((-1, 1))
            out.append(dict(at=best[1], width=width, height=height, turn=turn, slope=best[2], groups=groups, colour=colour,
                            cover=min(HAZE_COVER[1], max(HAZE_COVER[0], thickest * faint)) if is_haze(row) else   # little cover, bright colour: it adds light
                            1 - (1 - min(1.0, thickest * faint)) ** layers))
    return out, lost


def light_field(row, place, turned, groups):
    """The numbers the runtime lets an emitter's lights come and go by."""
    f = row['action']['fields']
    e = (row['emitter'] or {}).get('fields', {})
    least = lambda field, default=0.0: (curve(field, 0, 0.0, default), curve(field, 0, 1.0, default) - curve(field, 0, 0.0, default))
    size, speed = least(f.get('Scale1X'), 1.0), least(e.get('EmitterSpeed'))
    grown = max(curve(f.get('Scale2X'), t, 0.5, 1.0) for t in (0.0, 0.5 * f['Duration'], f['Duration']))
    glow = f.get('Color2A')
    when, much = (glow['times'], glow['values']) if glow and 'times' in glow else ((0.0, f['Duration']), (1.0, 1.0))
    full = [t for t, v in zip(when, much) if v >= 0.99 * max(much)]
    fade = [min(max(t / f['Duration'], 0), 1) for t in (full[0], full[-1])]
    colour = [curve(f.get('Color1' + c), 0, 0.5, 1.0) * curve(f.get('Color2' + c), full[0], 0.5, 1.0) for c in 'RGBA']
    return dict(at=place, axes=(turned.T * np.maximum(box(row), 0.02) / 2).T, size=[max(0.0, x * grown) for x in size], life=f['Duration'],
                pace=(f['DurationMult'], f['LifetimeVariance']), speed=speed, cone=math.tan(math.radians(min(80, abs(curve(e.get('EmitterDegree')))))),
                fade=fade, colour=np.clip(colour, 0, 1), count=max(1, min(MAX_LIGHTS, round(alive(row)))), groups=groups, texture=f['TextureID'])


def fields(bank, points, ground):
    """(mist cards, light fields, note) of a map: what its effects spread over more than a card can show."""
    mist, lights, note, taken = [], [], {}, []
    for ident in sorted(points):
        data = bank.effect(ident)
        if data is None:
            continue
        found, _ = Effect(data).emitters()
        places = [(coords.game_point_to_runtime(e.attached_region.translate), axes(e.attached_region), draw_groups(e)) for e in points[ident]]
        for row in found:
            texture = row['action']['fields'].get('TextureID')
            if not (is_mist(row) or is_light_field(row)) or f's{texture:05d}.tpf' not in bank.entries:
                continue
            own = note.setdefault(ident, dict(placed=len(places)))
            if not places:
                own['why'] = 'only a scene moves it'
            elif any(int(e.entity_id) > 0 for e in points[ident]):
                own['why'] = 'a script switches it'      # a field has no entity in the file
            elif is_light_field(row):
                rows = [light_field(row, *p) for p in places]
                lights += rows
                own['lights'] = dict(alive=round(alive(row)), kept=rows[0]['count'])
            elif ground is None:
                own['why'] = 'no collision to stand on'
            else:
                cell = bank.cell(texture, 0, max(1, row['action']['fields'].get('AnimFrameSliceCountPerRow', 1)))
                rows, lost = banks(row, places, ground, taken, ident, float(cell[..., 3].max()))
                mist += [dict(m, texture=texture, effect=ident) for m in rows]
                own['mist'] = dict(cards=len(rows), no_room_or_ground=lost, particles=round(alive(row)), size=round(girth(row), 2),
                                   box=[round(float(x), 2) for x in box(row)], cover=round(float(rows[0]['cover']), 3) if rows else 0)
    return mist, lights, note


def most_used(rows):
    names = [r['texture'] for r in rows]
    return max(sorted(set(names)), key=names.count)


def mist_picture(cell):
    """The shape of a bank, white and as thick as it gets: its texture's alpha, gone at the circle it turns in."""
    alpha = cell[..., 3] / max(float(cell[..., 3].max()), 1e-6)
    line = (np.arange(SIDE) + 0.5) * 2 / SIDE - 1
    edge = np.clip((0.97 - np.hypot(line[None, :], line[:, None])) / 0.35, 0, 1)
    alpha = alpha * edge * edge * (3 - 2 * edge)
    return np.rint(np.repeat(alpha[..., None], 4, axis=2) * 255).astype(np.uint8)


def light_picture(cell):
    """(one light as white as its texture has it, brightness): added to the picture, so without a cover of its own."""
    half = lambda x: x.reshape(32, 2, 32, 2, -1).mean((1, 3))
    light = half(cell[..., :3] ** GAMMA * cell[..., 3:])
    colour, cover = blended(light, np.ones((32, 32), np.float32))
    bright = max(float(colour.max()), float(cover.max()), 1e-3)
    colour, cover = blended(light, np.ones((32, 32), np.float32), bright)
    ring = np.ones((32, 32), bool)
    ring[1:-1, 1:-1] = False                             # the runtime draws past the edge and repeats it there
    colour[ring], cover[ring] = 0, 0
    return np.rint(np.clip(np.dstack([colour, cover]) / bright, 0, 1) * 255).astype(np.uint8), bright


def mist_record(m):
    lum = float(np.dot(m['colour'], (0.2126, 0.7152, 0.0722)))
    byte = lambda v, low=0: max(low, min(255, round(float(v) * 255)))
    return (*m['at'].tolist(), m['width'], m['height'], m['turn'], *map(byte, m['colour']), byte(veil(m['cover'], lum), 1),
            *(max(-127, min(127, round(s * 64))) for s in m['slope']), 0, *m['groups'])


def light_record(l, bright):
    colour = [max(0, min(255, round(float(c * l['colour'][3] * bright) * 255))) for c in l['colour'][:3]]
    return (*l['at'].tolist(), *l['axes'].ravel().tolist(), *l['size'], l['life'], *l['pace'], *l['speed'], l['cone'], *l['fade'],
            *colour, round(sum(colour) / 3), l['count'], 0, *l['groups'])


def write(path, effects, placed, mist=(), lights=()):
    if len(effects) > MAX_EFFECTS or len(placed) > MAX_PLACED or len(mist) > MAX_MIST or len(lights) > MAX_FIELDS:
        raise ValueError('too many placed effects')
    payload = b''.join([EFFECT.pack(*e) for e in effects] + [PLACED.pack(*p) for p in placed] + [MIST.pack(*m) for m in mist] +
                       [LIGHTS.pack(*l) for l in lights])
    path.write_bytes(HEADER.pack(b'DFX1', 2 if mist or lights else 1, len(effects), len(placed), zlib.crc32(payload), len(mist) | len(lights) << 16) + payload)


def script_effects(game_dir, map_id, msb):
    """What the map's script does with effects: (the kinds switched by an event that offers an action button: they show
    the player where to act, the ones it lights on objects as placements)."""
    from .gameplay import map_events
    events, instances, *_ = map_events.script(game_dir, map_id)
    kinds = {int(v.entity_id): int(v.vfx_id) for v in msb.vfx if int(v.entity_id) > 0}
    objects = {int(o.entity_id): o for o in msb.objects if int(o.entity_id) > 0}
    cues, lit = set(), set()
    for inst in instances:
        lines = events[inst.event].resolved(inst.args)
        here = {(i.int(8), i.int(0), i.int(4)) for i in lines if i.kind == (2006, 4) and i.int(0) in objects and i.int(4) > 0}
        lit |= here
        if any(i.kind in BUTTONS for i in lines):
            cues |= {effect for effect, *_ in here} | {kinds[i.int(0)] for i in lines if i.kind in ((2006, 1), (2006, 2)) and i.int(0) in kinds}
    return cues - set(FOG_WALLS), [SimpleNamespace(vfx_id=effect, entity_id=entity, dummy=dummy, attached_region=objects[entity],
                                                   attached_part=objects[entity]) for effect, entity, dummy in sorted(lit)]


def book_bytes(book):
    """Linear memory of a baked book: its sheet is 4 x 4 cells of ETC1A4 (one byte a pixel), without mip levels."""
    return (4 * book['record'][-1]) ** 2


UNREAD = 'not read: '


def choose(bank, points, cues, floors={}):
    """Effect -> (its flip book, None) or (None, why not). Over the limit the cues stay, then the most placed, of equals the
    largest. The first KEPT_BIG of them keep their pixels, the others are baked again at 32 px; what would take a map's books
    past MAX_BOOK_BYTES is left out too."""
    baked = {}
    for i in points:
        try:
            baked[i] = bake(bank, i, floors.get(i))
        except (ValueError, IndexError) as why:        # an effect made of what the reader does not know: named in the report
            baked[i] = (None, UNREAD + str(why))
    area = lambda i: baked[i][0]['record'][1] * baked[i][0]['record'][2]
    ranked = sorted((i for i in points if baked[i][0]), key=lambda i: (i not in cues, -len(points[i]), -area(i), i))
    kept, used, left = {}, 0, {}
    for n, i in enumerate(ranked):
        book = baked[i][0]
        if n >= KEPT_BIG and book['record'][-1] > 32:
            book = bake(bank, i, floors.get(i), True)[0] or book
        if max(map(abs, book['record'][1:4])) > LARGEST_CARD:
            left[i] = (None, 'too large for one card')
        elif len(kept) == MAX_EFFECTS:
            left[i] = (None, 'over the limit')
        elif used + book_bytes(book) > MAX_BOOK_BYTES:
            left[i] = (None, 'over the memory limit')
        else:
            kept[i], used = (book, None), used + book_bytes(book)
    return {**baked, **left, **kept}


def convert(game_dir, map_id, output, tex3ds, cache):
    from soulstruct.darksouls1r.maps import MSB
    source = find_map_sources(detect_game(game_dir), map_id)
    msb, points = MSB.from_path(source.msb), {}
    cues, on_objects = script_effects(game_dir, map_id, msb)
    in_scenes = {}                          # the fires of the map's scenes: hidden until a scene moves them (story_scene.py)
    for ident, key in story_scene.scene_effects(game_dir, map_id):
        in_scenes.setdefault(ident, []).append(key)
        points.setdefault(ident, [])
        cues.add(ident)
    for e in [*msb.vfx, *on_objects]:
        if e.attached_region is not None and int(e.vfx_id) not in FOG_WALLS:
            points.setdefault(int(e.vfx_id), []).append(e)
    bank, books, notes, left = Bank(game_dir, map_id), [], [], {}
    collision = output / 'collision.dsc'
    ground = Ground.read(collision) if collision.is_file() else None
    place = lambda e: coords.game_point_to_runtime(e.attached_region.translate).tolist()
    chosen = choose(bank, points, cues, {i: standing(list(map(place, own)), ground) for i, own in points.items() if own} if ground else {})
    for ident in sorted(points, key=lambda i: (-len(points[i]), i)):
        book, why = chosen[ident]
        if book:
            books.append(book)
            notes.append(dict(book['note'], placed=len(points[ident])))
        else:
            left[ident] = dict(placed=len(points[ident]), why=why)
    mist, lights, wide = fields(bank, {i: own for i, own in points.items() if not (chosen[i][1] or '').startswith(UNREAD)}, ground) if bank else ([], [], {})
    for ident, own in wide.items():
        if ident in left and (own.get('mist', {}).get('cards') or 'lights' in own):
            left.pop(ident)
    over = dict(mist=max(0, len(mist) - MAX_MIST), lights=max(0, len(lights) - MAX_FIELDS))
    mist, lights = mist[:MAX_MIST], lights[:MAX_FIELDS]
    for old in [output / 'effects.dfx', output / 'effects_report.json', output / 'mist.t3x', output / 'lights.t3x', *output.glob('effect_*.t3x')]:
        old.unlink(missing_ok=True)
    report = dict(map=map_id, effects=notes, left=left, msb_sha256=hashlib.sha256(source.msb.read_bytes()).hexdigest())
    if wide:
        report.update(fields=wide, fields_over_the_limit=over)
    if books or mist or lights:
        placed = []
        for n, book in enumerate(books):
            for e in points[book['record'][0]]:
                placed.append((*place(e), n, getattr(e, 'dummy', 0),
                               max(int(e.entity_id), 0), *draw_groups(e)))
            placed += [(0., 0., 0., n, 0, key, 0, 0, 0, 0) for key in in_scenes.get(book['record'][0], ())]
        pictures, bright = [(f'effect_{n}', book['image']) for n, book in enumerate(books)], 1.0
        if mist:
            pictures.append(('mist', mist_picture(bank.cell(most_used(mist), 0, 1))))
        if lights:
            image, bright = light_picture(bank.cell(most_used(lights), 0, 1))
            pictures.append(('lights', image))
        write(output / 'effects.dfx', [b['record'] for b in books], placed[:MAX_PLACED], [mist_record(m) for m in mist],
              [light_record(l, bright) for l in lights])
        jobs = []
        for name, image in pictures:
            h, w = image.shape[:2]
            job = T.TextureJob(name, 0, w, h, True, False, 'medium', image)
            job.cache_key = hashlib.sha256(image.tobytes() + b'map-effect-1').hexdigest()
            jobs.append(job)
        report['gpu_bytes'] = sum(r.gpu_bytes for r in T.Tex3dsConverter(tex3ds, cache / 'textures', 1).convert_all(jobs, output))
        report['placed'] = len(placed)
    (output / 'effects_report.json').write_text(json.dumps(report, indent=2, sort_keys=True) + '\n')
    return report


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--game-dir', type=Path, required=True)
    p.add_argument('--map', required=True)
    p.add_argument('--out', type=Path, required=True)
    p.add_argument('--tex3ds', type=Path, required=True)
    p.add_argument('--cache', type=Path, required=True)
    a = p.parse_args()
    r = convert(a.game_dir, a.map, a.out, a.tex3ds, a.cache)
    print(f"effects: {len(r['effects'])} kinds, {r.get('placed', 0)} placed, left out {[(k, v['why']) for k, v in r['left'].items()]}")
    for ident, own in r.get('fields', {}).items():
        print(f'field {ident}: {own}')


if __name__ == '__main__':
    main()

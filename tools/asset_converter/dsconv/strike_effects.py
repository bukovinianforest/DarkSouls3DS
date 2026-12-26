"""What attacks look like: the effects a map's enemy clips spawn and the looks of their bullets, as flip-book cards.

    python -m dsconv.strike_effects --game-dir <DSR> --map m12_01_00_00 --map-dir <converted map> --tex3ds <tex3ds> --cache <dir> [--report]

`strikes.dfa` (DFA1, see visuals/strike_effects_file.h) holds books (the layout of map_effects.py's EffectBook plus a
loop flag and the blend) and bullet rows (the effect in flight and the one at the hit); the events that spawn an effect stay
in the clips. `strike_<n>.t3x` are the books' pictures. Baking is map_effects.bake:
an effect that goes once is baked over its one life (`once`), one that stands for the length of its event or flies is baked
as a loop. Weapon trails (event 118, models) and effects that depend on the player's equipment are not baked.

TAE event types (names: GameData tae_event_types, the soulstruct templates; nothing is decompiled from the executable):
  96 SpawnOneShotFFX      FFXID, DummyPolyID, SlotID: one-shot, follows the dummy (name; the dummy id is the attach point).
  99, 100, 108, 109, 104  the same three fields, names say nothing: taken as 96. LOW confidence.
  121                     FFXID, DummyPolyID (s16), two flags: taken as 96. LOW confidence.
  119 Body_ForEventDuration  FFXID, DummyPolyID, RepeatType: sustained until the event ends (name), follows.
Left out: 101/110 (FFXID 0..8, a table index, not an effect), 112 (by floor material), 114/115 (goods, magic: the player's),
116 (id plus a short read from memory), 118 (weapon blade trail), 120 (by the character's type).
"""
from __future__ import annotations

import argparse
import hashlib
import json
import math
import struct
import zlib
from collections import defaultdict
from pathlib import Path

import numpy as np

from . import formats as F, map_effects as M, textures as T

MAGIC, VERSION = b'DFA1', 1
HEADER = struct.Struct('<4sHHII')                  # magic, version, books, bullets, crc
BOOK = struct.Struct('<I5f4HBBH')                  # EffectBook (map_effects.EFFECT), flags (1 = loop), blend (0 = ONE/ONE_MINUS_SRC_ALPHA, 1 = all layers additive), zero
BULLET = struct.Struct('<ihhf')                    # bullet id, book in flight (-1), book at the hit (-1), size factor
SUSTAINED, ONE_SHOT = 1, 2                         # what an event's effect does: stands until the event ends, or runs once
MAX_BOOKS, BIG, MAX_BYTES = 32, 2, 384 * 1024
SECONDS = (0.3, 5.0)                               # least and most of one life
FAINT = 0.012                                      # a book that changes less of its card than this is not worth its pixels
BLAST = 4.0                                        # seconds: a hit's bullet that lives longer lies on the ground (Shot::pool)
ONCE_WINDOW = 2.0                                  # seconds over which an emitter that keeps giving birth does so
SPAWN = {96: (ONE_SHOT, 'SpawnOneShotFFX', 'medium'), 99: (ONE_SHOT, 'SpawnFFX_99', 'low'), 100: (ONE_SHOT, 'SpawnFFX_100', 'low'),
         104: (ONE_SHOT, 'SpawnFFX_Unk104', 'low'), 108: (ONE_SHOT, 'SpawnFFX_108', 'low'), 109: (ONE_SHOT, 'SpawnFFX_109', 'low'),
         121: (ONE_SHOT, 'SpawnFFX_121', 'low'), 119: (SUSTAINED, 'SpawnFFX_Body_ForEventDuration', 'medium')}
OUT_OF_SCOPE = {101: 'FFXID is 0..8, a table index', 110: 'FFXID is 0..8, a table index', 112: 'depends on the floor material',
                114: 'a good or spell of the player', 115: 'a good or spell of the player', 116: 'id plus a short read from memory',
                118: 'weapon trail (model)', 120: 'depends on the character type'}


def once(emitters, seed):
    """(particles, seconds): every particle is born once over its emitter's window and lives its life, nothing repeats.

    map_effects.particles spreads the births of one emitter over a loop; here that loop is stretched or squeezed to the
    emitter's own window (its particles' life, at most ONCE_WINDOW; one birth at 0 for an emitter without an interval)."""
    rows = []
    for e in emitters:
        got, loop = M.particles([e], seed)
        f = e['action']['fields']
        window = 0.0 if e['interval'] <= 0 else min(max(f.get('Duration', 0) * M.pace(f), 0.2), ONCE_WINDOW)
        for p in got:
            p = dict(p, born=p['born'] * window / loop)
            p['life'] = min(p['life'], SECONDS[1] - 0.3)
            rows.append(p)
    total = max([p['born'] + p['life'] for p in rows] + [SECONDS[0]])
    return rows, min(max(total, SECONDS[0]), SECONDS[1])


def schedule_once(found, ident):
    rows, total = once(found, ident)
    rows = [p for p in rows if p['born'] < total]
    for p in rows:
        p['life'] = min(p['life'], total - p['born'])
    return rows, total


def clip_events(data: bytes):
    """(clip, event type, start, end, params) of a converted .dsa."""
    c = F.read_character(data)
    events = c.section('EVNT', F.TAE_EVENT)
    for a in c.section('ANIM', F.CHAR_ANIM):
        for typ, start, end, size, _r, params in events[a[7]:a[7] + a[8]]:
            yield int(a[0]), typ, start, end, size, params


def spawn(typ, size, params):
    """(effect id, dummy id) of an effect-spawning event, or None."""
    if typ not in SPAWN or size < 8:
        return None
    ident = struct.unpack_from('<i', params, 0)[0]
    dummy = struct.unpack_from('<h' if typ in (119, 121) else '<i', params, 4)[0]
    return (ident, dummy) if ident > 0 else None


def models_of(map_dir: Path):
    return sorted(p.parent for p in map_dir.glob('chars/*/*.dsa') if p.stem == p.parent.name and p.stem != 'c0000')


def gather(game_dir: Path, map_id: str, map_dir: Path):
    """(clip events, bullet chains, bosses, left out) of a map's enemies."""
    from soulstruct.darksouls1r.maps import MSB
    from .gamedir import detect_game, find_map_sources
    from .gameparam import scan_gameparam
    from .gameplay.sources import Sources
    tables, _ = scan_gameparam(Sources.open(game_dir).root)
    npcs, bullets = tables['NpcParam'].rows, tables['Bullet'].rows
    behaviors = defaultdict(dict)
    for rid, r in tables['BehaviorParam'].rows.items():
        behaviors[int(r['variationId'])][int(r['behaviorJudgeId'])] = r
    msb = MSB.from_path(find_map_sources(detect_game(game_dir), map_id).msb)
    variations, bosses = defaultdict(set), set()
    for p in msb.characters:
        n = npcs.get(int(p.character_id))
        if n:
            variations[p.model.name].add(int(n['behaviorVariationId']))
            if int(n['npcType']) == 1:
                bosses.add(p.model.name)
    events, shots, left = [], defaultdict(lambda: dict(events=0, boss=False, child=False)), defaultdict(int)
    for folder in models_of(map_dir):
        model = folder.name
        for clip, typ, start, end, size, params in clip_events((folder / f'{model}.dsa').read_bytes()):
            if typ == 2 and size >= 12:
                judge = struct.unpack_from('<i', params, 8)[0]
                for v in variations.get(model, ()):
                    row = behaviors[v].get(judge)
                    if row is not None and int(row['refType']) == 1:
                        cur, seen = int(row['refId']), set()
                        while cur > 0 and cur in bullets and cur not in seen:
                            seen.add(cur)
                            shots[cur]['events'] += 1
                            shots[cur]['boss'] |= model in bosses
                            shots[cur]['child'] |= len(seen) > 1
                            cur = int(bullets[cur]['HitBulletID'])
                        break
                continue
            if typ in OUT_OF_SCOPE:
                left[f'event {typ}: {OUT_OF_SCOPE[typ]}'] += 1
                continue
            got = spawn(typ, size, params)
            if got:
                events.append(dict(model=model, clip=clip, type=typ, start=start, end=end, ffx=got[0], dummy=got[1], boss=model in bosses))
    # What a hit leaves for a moment (a blast) goes once; what flies, or lies on the ground for long, stands.
    shots = {k: dict(v, flight=int(bullets[k]['sfxId_Bullet']), hit=int(bullets[k]['sfxId_Hit']),
                     stands=not (v['child'] and 0 <= float(bullets[k]['life']) <= BLAST)) for k, v in shots.items()}
    return events, shots, bosses, dict(left)


def kind_of(typ):
    return SPAWN[typ][0]


def effect_blend(data):
    found, _ = M.Effect(data).emitters()
    return int(all(e['action']['fields']['BlendMode'] in M.ADD for e in found)) if found else 0


def digest(book):
    """What makes two bakes alike: the picture and every number but the effect's own id."""
    return hashlib.sha256(book['image'].tobytes() + struct.pack('<5f4H', *book['record'][1:])).hexdigest()


def bake(bank, ident, loop, small=False):
    """map_effects.bake of one effect; an effect file the FXR reader cannot read is a reason, not a failure."""
    try:
        return M.bake(bank, ident, None, small, None if loop else schedule_once)
    except (ValueError, KeyError, IndexError, struct.error) as error:
        return None, f'unreadable FXR ({error})'


def plan(bank, events, shots, limit_tries=140):
    """(candidates, baked, left): effects wanted as (id, loop) with their use, then baked in the order of their worth."""
    want = defaultdict(lambda: dict(events=0, boss=False))
    for e in events:
        w = want[(e['ffx'], kind_of(e['type']) == SUSTAINED)]
        w['events'] += 1
        w['boss'] |= e['boss']
    for s in shots.values():
        for ident, loop in ((s['flight'], s['stands']), (s['hit'], False)):
            if ident > 0:
                w = want[(ident, loop)]
                w['events'] += s['events']
                w['boss'] |= s['boss']
    order = sorted(want, key=lambda k: (not want[k]['boss'], -want[k]['events'], k))
    baked, left = {}, {}
    for n, key in enumerate(order):
        if n >= limit_tries:
            left[key] = 'over the baking limit'
            continue
        book, why = bake(bank, key[0], key[1])
        if book is None:
            left[key] = why
            continue
        if seen(book) < FAINT:
            left[key] = 'too faint to see'
            continue
        data = bank.effect(key[0])
        book['blend'] = effect_blend(data)
        baked[key] = book
    return want, baked, left


def seen(book):
    """How much of its card a book fills on the screen, 0..1: the mean over the frames of what it changes on the wall behind."""
    image = book['image'].astype(np.float32) / 255 * book['record'][5]
    shown = np.clip(image[..., :3] + (1 - np.clip(image[..., 3:], 0, 1)) * M.BEHIND, 0, 1)
    return float(np.abs(shown - M.BEHIND).max(axis=2).mean())


def worth(book, uses):
    """Bosses first, then by the light a book throws, the size of its card and how often it is spawned (both damped: a hundred
    footsteps are not a hundred times a blast)."""
    r = book['record']
    return (not uses['boss'], -(seen(book) * math.sqrt(r[1] * r[2]) * math.sqrt(uses['events'])))


def select(bank, want, baked):
    """(books kept in order, key -> index, why the others are out). Equal bakes are one book; the first BIG are 64 px at most,
    the others 32 px; the number and bytes of the books are capped."""
    groups = defaultdict(list)
    for key, book in baked.items():
        groups[digest(book)].append(key)
    ranked = sorted(groups.values(), key=lambda keys: worth(baked[keys[0]], dict(boss=any(want[k]['boss'] for k in keys), events=sum(want[k]['events'] for k in keys))))
    kept, index, out, used = [], {}, {}, 0
    for keys in ranked:
        key = keys[0]
        book = baked[key]
        if len(kept) >= BIG and book['record'][-1] > 32:
            small = bake(bank, key[0], key[1], True)[0]
            if small:
                small['blend'] = book['blend']
                book = small
        size = M.book_bytes(book)
        if len(kept) >= MAX_BOOKS:
            why = 'over the limit of 32 books'
        elif used + size > MAX_BYTES:
            why = 'over the 384 KB of a map'
        else:
            for k in keys:
                index[k] = len(kept)
            kept.append(dict(book, loop=int(key[1]), keys=keys))
            used += size
            continue
        for k in keys:
            out[k] = why
    return kept, index, out, used


def pack_bullets(shots, index):
    rows = []
    for ident in sorted(shots):
        s = shots[ident]
        flight, hit = index.get((s['flight'], s['stands']), -1), index.get((s['hit'], False), -1)
        if flight >= 0 or hit >= 0:
            rows.append(BULLET.pack(ident, flight, hit, 1.0))
    return rows


def write(path: Path, books, bullets):
    payload = b''.join([BOOK.pack(b['record'][0], *b['record'][1:6], *b['record'][6:], b['loop'], b['blend'], 0) for b in books] + bullets)
    path.write_bytes(HEADER.pack(MAGIC, VERSION, len(books), len(bullets), zlib.crc32(payload)) + payload)


def contact_sheet(books, path: Path, cell=192, columns=6):
    """A picture of the books as the screen shows them: colour + (1 - cover) * the wall they are matched on, 4 x 4 frames each."""
    from PIL import Image, ImageDraw
    rows = (len(books) + columns - 1) // columns
    sheet = Image.new('RGB', (columns * cell, max(1, rows) * (cell + 14)), (64, 64, 64))
    for n, b in enumerate(books):
        image = b['image'].astype(np.float32) / 255 * b['record'][5]
        shown = np.clip(image[..., :3] + (1 - np.clip(image[..., 3:], 0, 1)) * M.BEHIND, 0, 1)
        tile = Image.fromarray(np.rint(shown * 255).astype(np.uint8)).resize((cell, cell), Image.Resampling.BOX)
        x, y = (n % columns) * cell, (n // columns) * (cell + 14)
        sheet.paste(tile, (x, y + 14))
        ImageDraw.Draw(sheet).text((x + 2, y + 1), f"{b['record'][0]} {'loop' if b['loop'] else 'once'} {b['record'][-1]}px {b['record'][4]:.1f}s", fill=(255, 255, 0))
    sheet.save(path)


def convert(game_dir: Path, map_id: str, map_dir: Path, tex3ds: Path, cache: Path, sheet: Path | None = None) -> dict:
    events, shots, bosses, left_kinds = gather(game_dir, map_id, map_dir)
    bank = M.Bank(game_dir, map_id)
    for folder in models_of(map_dir):                  # an enemy's own effects (c3471, c4100, c4500, c4510 have a file)
        bank.add(folder.name)
    want, baked, left = plan(bank, events, shots)
    kept, index, over, used = select(bank, want, baked)
    left.update(over)
    for old in [map_dir / 'strikes.dfa', *map_dir.glob('strike_*.t3x')]:
        old.unlink(missing_ok=True)
    bullets = pack_bullets(shots, index)
    shown = sum((e['ffx'], kind_of(e['type']) == SUSTAINED) in index for e in events)
    report = dict(map=map_id, bosses=sorted(bosses), events=len(events), shown=shown, bullets=len(bullets), shots=len(shots), books=len(kept),
                  kib=used // 1024, left_event_kinds=left_kinds,
                  left={f'{k[0]}{"/loop" if k[1] else ""}': dict(why=why, events=want[k]['events'], boss=want[k]['boss']) for k, why in sorted(left.items())},
                  merged={str(b['keys'][0][0]): [k[0] for k in b['keys'][1:]] for b in kept if len(b['keys']) > 1},
                  book_list=[dict(effect=b['record'][0], loop=b['loop'], blend=b['blend'], pixels=b['record'][-1], seconds=round(b['record'][4], 2),
                                  width=round(b['record'][1], 2), height=round(b['record'][2], 2)) for b in kept])
    if kept and sheet:
        contact_sheet(kept, sheet)
    if kept:
        write(map_dir / 'strikes.dfa', kept, bullets)
        jobs = []
        for n, b in enumerate(kept):
            h, w = b['image'].shape[:2]
            job = T.TextureJob(f'strike_{n}', 0, w, h, True, False, 'medium', b['image'])
            job.cache_key = hashlib.sha256(b['image'].tobytes() + b'strike-1').hexdigest()
            jobs.append(job)
        report['gpu_bytes'] = sum(r.gpu_bytes for r in T.Tex3dsConverter(tex3ds, cache / 'textures', 1).convert_all(jobs, map_dir))
    return report


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--game-dir', type=Path, required=True)
    ap.add_argument('--map', required=True)
    ap.add_argument('--map-dir', type=Path, required=True)
    ap.add_argument('--tex3ds', type=Path, required=True)
    ap.add_argument('--cache', type=Path, required=True)
    ap.add_argument('--sheet', type=Path, help='also write a contact sheet PNG of the books')
    ap.add_argument('--report', action='store_true', help='write strikes_report.json and print what is left out')
    a = ap.parse_args(argv)
    r = convert(a.game_dir, a.map, a.map_dir, a.tex3ds, a.cache, a.sheet)
    if a.report:
        (a.map_dir / 'strikes_report.json').write_text(json.dumps(r, indent=1, sort_keys=True) + '\n')
        for k, v in r['left'].items():
            print(f"left out {k}: {v['why']} ({v['events']} uses{', boss' if v['boss'] else ''})")
        for k, v in r['left_event_kinds'].items():
            print(f'left out {k}: {v} events')
    print(f"{r['map']}: {r['books']} books ({r['kib']} KB), {r['shown']} of {r['events']} events, {r['bullets']} bullet rows, {len(r['left'])} effects left out")
    return 0


if __name__ == '__main__':
    raise SystemExit(main())

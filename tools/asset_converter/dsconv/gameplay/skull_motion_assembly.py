"""Alluring Skull throw motion on an accepted bundle.

Appends c0000 clip 7540 (ESD goods animation type 2, Throw; TAE65 releases at dummy 1) to
every in-map c0000 model: the base, hair and face variants. Dummy 1 must already be bound
(Drake Sword assembly). Every other section and every other file of the base stays
byte-identical. The creator previews (ui/creator) play no actions and are not touched.
"""
from pathlib import Path
import argparse
import hashlib
import json
import shutil

from .. import formats as F, player as P, textures as T
from ..gameparam import scan_gameparam
from ..profiles import PROFILES
from ..validate import validate_character_bytes
from .critical_resources import append_motions

CLIP = 7540
DUMMY = 1


def merge(base_bytes, fresh_bytes):
    merged = append_motions(base_bytes, fresh_bytes, extra_dummies=(DUMMY,))
    before, after = F.read_character(base_bytes), F.read_character(merged)
    if [a[0] for a in after.section('ANIM', F.CHAR_ANIM)] != [a[0] for a in before.section('ANIM', F.CHAR_ANIM)] + [CLIP]:
        raise ValueError('skull assembly must append exactly clip 7540')
    if after.section('DMY1', F.CHAR_DUMMY) != before.section('DMY1', F.CHAR_DUMMY):
        raise ValueError('skull assembly needs an existing, identical dummy 1 binding')
    # INFO.radius bounds every converted pose; keep the larger of the base and the new clip.
    info = list(before.section('INFO', F.CHAR_INFO)[0])
    fresh_radius = F.read_character(fresh_bytes).section('INFO', F.CHAR_INFO)[0][15]
    if fresh_radius > info[15]:
        info[15] = fresh_radius
        writer = F.ContainerWriter(F.CHAR_MAGIC, after.version)
        for tag in after.sections:
            writer.add_section(tag, *((F.CHAR_INFO.pack(*info), 1) if tag == 'INFO' else after.section(tag)))
        merged = writer.build()
    return merged


def assemble(game, base, out, tex3ds):
    if out.exists():
        raise ValueError('output must be new; preserve failed conversion evidence')
    out.mkdir(parents=True)
    tables, _ = scan_gameparam(game)
    tex = T.Tex3dsConverter(tex3ds, out / 'texture-cache', 4)
    fresh = {}
    for hair in (0, 1):
        dest = out / f'conversion-{hair}'
        dest.mkdir()
        result = P.convert_player(game, tables, P.DEFAULT_PLAYER, dest, tex, PROFILES['low'], anim_ids=(CLIP,), hair=hair)
        (dest / 'stats.json').write_text(json.dumps(result.stats, indent=2, default=str))
        if result.stats['missing_animations']:
            raise ValueError(f'skull conversion incomplete: {result.stats["missing_animations"]}')
        fresh[hair] = (dest / 'c0000.dsa').read_bytes()
    stage = out / 'staging'
    shutil.copytree(base, stage)
    models = []
    for folder in sorted(stage.glob('maps/*/chars/c0000')):
        for file in sorted(folder.glob('c0000*.dsa')):
            # c0000.dsa / c0000_f<face>_h0.dsa: hair 0; c0000_h1.dsa / c0000_f<face>_h1.dsa: hair 1.
            hair = 1 if file.stem.endswith('_h1') else 0
            merged = merge(file.read_bytes(), fresh[hair])
            valid = validate_character_bytes(merged, folder)
            if valid['errors']:
                raise ValueError(f'{file}: {valid["errors"]}')
            file.write_bytes(merged)
            models.append(str(file.relative_to(stage)))
    rows, delta = [], []
    for file in sorted(stage.rglob('*')):
        if not file.is_file():
            continue
        raw = file.read_bytes()
        path = str(file.relative_to(stage))
        old = base / path
        row = dict(path=path, bytes=len(raw), sha1=hashlib.sha1(raw).hexdigest(), sha256=hashlib.sha256(raw).hexdigest())
        rows.append(row)
        if not old.exists() or old.read_bytes() != raw:
            delta.append(dict(**row, old_bytes=old.stat().st_size if old.exists() else 0))
    if sorted(r['path'] for r in delta) != sorted(models):
        raise ValueError('skull assembly changed a file other than an in-map c0000 model')
    digest = hashlib.sha1(''.join(r['path'] + ' ' + r['sha1'] + '\n' for r in rows).encode()).hexdigest()
    stage.rename(out / digest[:16])
    (out / 'asset-manifest.json').write_text(json.dumps(dict(dataset=digest[:16], sha1=digest, base=base.name,
                                                             files=rows, delta=delta), indent=2))
    return digest[:16], delta


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--game-dir', type=Path, required=True)
    p.add_argument('--base-bundle', type=Path, required=True)
    p.add_argument('--out', type=Path, required=True)
    p.add_argument('--tex3ds', type=Path, required=True)
    a = p.parse_args()
    dataset, delta = assemble(a.game_dir, a.base_bundle, a.out, a.tex3ds)
    print('bundle', dataset, 'delta files', len(delta), 'bytes', sum(r['bytes'] - r['old_bytes'] for r in delta), flush=True)


if __name__ == '__main__':
    main()

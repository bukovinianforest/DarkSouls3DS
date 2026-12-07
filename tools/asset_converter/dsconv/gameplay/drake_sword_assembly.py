"""Drake Sword player resources on an accepted bundle.

Adds the WP_A_0291 attachment (display bit 53, its HITV blade), c0000 dummy 1 (the TAE2
bullet origin on R_Weapon) and clip a58_4300 to every in-map c0000 model, and the weapon
icon (EquIcon_<iconId>, three sizes) to ui/ui_original.dsu in unused pixels of an existing
page. Every other section and every non-player payload of the base stays byte-identical.
The creator previews show only the starting loadout and are not touched.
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
from .player_equipment_resources import replace_geometry
from ..psx_textures import decode_mip0, quantize, preserve_alpha
from ..ui import ui_extract as UX
from ..ui.ui_append import append_subset
from ..ui import ui_convert as UC

CLIP = 584300
DUMMY = 1
PART = 'WP_A_0291'
WEAPON = 211000


def merge(base_bytes, fresh_bytes):
    merged = append_motions(replace_geometry(base_bytes, fresh_bytes), fresh_bytes, extra_dummies=(DUMMY,))
    before, after = F.read_character(base_bytes), F.read_character(merged)
    if [a[0] for a in after.section('ANIM', F.CHAR_ANIM)] != [a[0] for a in before.section('ANIM', F.CHAR_ANIM)] + [CLIP]:
        raise ValueError('Drake Sword assembly must append exactly a58_4300')
    if after.section('DMY1', F.CHAR_DUMMY)[:-1] != before.section('DMY1', F.CHAR_DUMMY):
        raise ValueError('Drake Sword assembly changed an existing dummy binding')
    # INFO.radius bounds every converted pose; the fresh conversion saw only a58_4300.
    info = list(after.section('INFO', F.CHAR_INFO)[0])
    base_radius = before.section('INFO', F.CHAR_INFO)[0][15]
    if info[15] < base_radius:
        info[15] = base_radius
        writer = F.ContainerWriter(F.CHAR_MAGIC, after.version)
        for tag in after.sections:
            writer.add_section(tag, *((F.CHAR_INFO.pack(*info), 1) if tag == 'INFO' else after.section(tag)))
        merged = writer.build()
    return merged


def psx_companions(texture, folder, tex, records, rel):
    """The bundle's texture-space colour variants for a new diffuse texture (psx_textures)."""
    image, header = decode_mip0(texture.read_bytes())
    for depth, dither in ((15, True), (15, False), (12, True), (12, False)):
        variant = f'psx{depth}' + ('d' if dither else '')
        if not (folder / variant).is_dir():
            continue
        key = hashlib.sha256(texture.read_bytes() + f'psx-v1-{depth}-{dither}'.encode()).hexdigest()
        job = T.TextureJob(texture.stem, F.TEX_DIFFUSE, header['width'], header['height'],
                           header['format'] == F.GPU_ETC1A4, header['mip_levels'] > 1, 'medium',
                           quantize(image, depth, dither), key)
        tex.convert_all([job], folder / variant)
        out = folder / variant / texture.name
        out.write_bytes(preserve_alpha(texture.read_bytes(), out.read_bytes()))
        if decode_mip0(out.read_bytes())[1] != header:
            raise ValueError(f'companion metadata differs: {out}')
        records.append({'input': rel, 'variant': variant, 'source_sha256': hashlib.sha256(texture.read_bytes()).hexdigest(),
                        'output_sha256': hashlib.sha256(out.read_bytes()).hexdigest(), 'bytes': out.stat().st_size})


def append_icon(game, skin):
    """Adds the manifest's Drake Sword icon to an accepted skin without GPU growth."""
    manifest = UX.load_manifest()
    items = [i for i in manifest['icons']['items'] if i['space'] == 'weapon' and i.get('id') == WEAPON]
    subset = UX.Extracted()
    UX.Extractor(game, dict(manifest, icons=dict(manifest['icons'], items=items))).icons(subset, True)
    data, info = append_subset(skin.read_bytes(), subset)
    added = [r for r in F.read_container(data, UC.SKIN_MAGIC, UC.SKIN_VERSION).section('ICON', UC.ICON) if r[3] == WEAPON]
    if len(items) != 1 or len(added) != len(manifest['icons']['sizes']) or info['added_gpu_bytes']:
        raise ValueError(f'Drake Sword icon not appended: {added} {info["packing"]}')
    skin.write_bytes(data)
    return dict(info, icons=[dict(space=r[0], size=chr(r[1]), sprite=r[2], id=r[3], icon_id=r[4]) for r in added])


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
        if result.stats['missing_animations'] or PART not in {r['part'] for r in result.stats['weapons']}:
            raise ValueError(f'Drake Sword conversion incomplete: {result.stats["missing_animations"]}')
        fresh[hair] = dest
    stage = out / 'staging'
    shutil.copytree(base, stage)
    manifest_path = stage / 'psx-manifest.json'
    manifest = json.loads(manifest_path.read_text()) if manifest_path.is_file() else None
    for folder in sorted(stage.glob('maps/*/chars/c0000')):
        for hair in (0, 1):
            file = folder / ('c0000_h1.dsa' if hair else 'c0000.dsa')
            merged = merge(file.read_bytes(), (fresh[hair] / 'c0000.dsa').read_bytes())
            valid = validate_character_bytes(merged, fresh[hair])
            if valid['errors']:
                raise ValueError(valid)
            file.write_bytes(merged)
            for texture in sorted(fresh[hair].glob('*.t3x')):
                dest = folder / texture.name
                if dest.exists():
                    if dest.read_bytes() != texture.read_bytes():
                        raise ValueError('existing texture changed: ' + str(dest))
                    continue
                shutil.copy2(texture, dest)
                if manifest is not None:
                    psx_companions(dest, folder, tex, manifest['records'], str(dest.relative_to(stage)))
    if manifest is not None:
        manifest['records'].sort(key=lambda r: (r['input'], r['variant']))
        manifest_path.write_text(json.dumps(manifest, sort_keys=True, indent=2) + '\n')
    icon = append_icon(game, stage / 'ui' / 'ui_original.dsu')
    (out / 'ui-icon.json').write_text(json.dumps(icon, indent=2))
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

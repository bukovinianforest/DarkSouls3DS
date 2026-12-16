"""Drake Sword player resources on an accepted bundle.

Adds the WP_A_0291 attachment (display bit 53, its HITV blade) and c0000 dummy 1 (the TAE2
bullet origin on R_Weapon) to every in-map c0000 model, and the weapon icon (EquIcon_<iconId>,
three sizes) to ui/ui_original.dsu in unused pixels of an existing page. Every other non-player
payload of the base stays byte-identical. The creator previews show only the starting loadout
and are not touched.

Weapon-class packs (stage 1): the Drake Sword's clip a58_4300 is a class clip of the a23 pack
(chars/c0000/wp_a23.dsa, weapon_packs), never a c0000 clip. merge() therefore adds no clip and
drops every pack clip a fat base still holds (weapon_packs.strip_pack_clips); the other clips
stay byte-identical.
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
from .player_equipment_resources import replace_geometry
from ..weapon_packs import strip_pack_clips
from ..ui import ui_extract as UX
from ..ui.ui_append import append_subset
from ..ui import ui_convert as UC

CLIP = 584300   # in the a23 pack, not in c0000
DUMMY = 1
PART = 'WP_A_0291'
WEAPON = 211000


def with_dummy(base_bytes, fresh_bytes, ident):
    """base with the fresh conversion's DMY1 row `ident` appended (unchanged when already bound
    identically)."""
    base, fresh = F.read_character(base_bytes), F.read_character(fresh_bytes)
    old = base.section('DMY1', F.CHAR_DUMMY) if 'DMY1' in base.sections else []
    rows = [r for r in fresh.section('DMY1', F.CHAR_DUMMY)] if 'DMY1' in fresh.sections else []
    rows = [r for r in rows if r[0] == ident]
    if len(rows) != 1:
        raise ValueError(f'Drake Sword dummy {ident} is not uniquely bound')
    existing = [r for r in old if r[0] == ident]
    if existing:
        if existing != rows:
            raise ValueError('Drake Sword assembly would change an existing dummy binding')
        return base_bytes
    dummies = old + rows
    writer = F.ContainerWriter(F.CHAR_MAGIC, base.version)
    for tag in base.sections:
        writer.add_section(tag, *((b''.join(F.CHAR_DUMMY.pack(*r) for r in dummies), len(dummies)) if tag == 'DMY1'
                                  else base.section(tag)))
    if 'DMY1' not in base.sections:
        writer.add_section('DMY1', b''.join(F.CHAR_DUMMY.pack(*r) for r in dummies), len(dummies))
    return writer.build()


def merge(base_bytes, fresh_bytes):
    merged = strip_pack_clips(with_dummy(replace_geometry(base_bytes, fresh_bytes), fresh_bytes, DUMMY))
    before, after = F.read_character(base_bytes), F.read_character(merged)
    kept = [a[0] for a in before.section('ANIM', F.CHAR_ANIM) if not P.is_pack_clip(a[0])]
    if [a[0] for a in after.section('ANIM', F.CHAR_ANIM)] != kept:
        raise ValueError('Drake Sword assembly must keep exactly the base clips outside the class packs')
    old_dummies = before.section('DMY1', F.CHAR_DUMMY) if 'DMY1' in before.sections else []
    if after.section('DMY1', F.CHAR_DUMMY)[:len(old_dummies)] != old_dummies:
        raise ValueError('Drake Sword assembly changed an existing dummy binding')
    # INFO.radius bounds every converted pose; the fresh conversion saw none.
    info = list(after.section('INFO', F.CHAR_INFO)[0])
    base_radius = before.section('INFO', F.CHAR_INFO)[0][15]
    if info[15] < base_radius:
        info[15] = base_radius
        writer = F.ContainerWriter(F.CHAR_MAGIC, after.version)
        for tag in after.sections:
            writer.add_section(tag, *((F.CHAR_INFO.pack(*info), 1) if tag == 'INFO' else after.section(tag)))
        merged = writer.build()
    return merged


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
        # Geometry and dummy 1 only: the clip is converted into the a23 pack (weapon_packs).
        result = P.convert_player(game, tables, P.DEFAULT_PLAYER, dest, tex, PROFILES['low'], anim_ids=(), hair=hair)
        (dest / 'stats.json').write_text(json.dumps(result.stats, indent=2, default=str))
        if result.stats['missing_animations'] or PART not in {r['part'] for r in result.stats['weapons']}:
            raise ValueError(f'Drake Sword conversion incomplete: {result.stats["missing_animations"]}')
        fresh[hair] = dest
    stage = out / 'staging'
    shutil.copytree(base, stage)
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

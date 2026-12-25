"""Source player attachment assembly, retaining the baseline's complete motion/instance contract.

Reuses convert_player and the existing DSA1 sections. No world conversion or renderer changes.
"""
from pathlib import Path
import argparse
import hashlib
import json

from .. import formats as F, player as P, textures as T
from ..gameparam import scan_gameparam
from ..profiles import PROFILES
from ..player_body import NAKED_PARTS, header as body_header
from ..player_surface import SURFACE
from ..validate import validate_character_bytes
from .sources import Sources

GEOMETRY = (*SURFACE, 'HITV')
OPTIONAL = {'LOD1', 'BSP1'}     # of the triangles they come with: the new model's, or none


def replace_geometry(base_bytes, assembly_bytes):
    base = F.read_character(base_bytes)
    assembly = F.read_character(assembly_bytes)
    if (base.section('BONE') != assembly.section('BONE') or
        F.CHAR_INFO.unpack(base.section('INFO')[0])[:3] != F.CHAR_INFO.unpack(assembly.section('INFO')[0])[:3]):
        raise ValueError('equipment assembly must preserve the exact skeleton and animation tracks')
    if not set(GEOMETRY) - OPTIONAL <= set(assembly.sections):
        raise ValueError('equipment assembly lacks required geometry/contact sections')
    writer = F.ContainerWriter(F.CHAR_MAGIC, max(base.version, assembly.version))
    for tag in dict.fromkeys((*base.sections, *GEOMETRY)):
        source = assembly if tag in GEOMETRY else base
        if tag in source.sections:
            writer.add_section(tag, *source.section(tag))
    result = writer.build()
    check = F.read_character(result)
    for tag in base.sections:
        if tag not in GEOMETRY and check.section(tag) != base.section(tag):
            raise ValueError(f'equipment assembly changed unrelated section {tag}')
    return result


def convert(game, base, output, tex3ds, cache):
    if output.exists():
        raise ValueError('conversion output must be fresh')
    output.mkdir(parents=True)
    src = Sources.open(game)
    tables, _ = scan_gameparam(game)
    assembly = output / 'assembly'
    assembly.mkdir()
    tex = T.Tex3dsConverter(tex3ds, cache / 'textures', 3)
    converted = P.convert_player(game, tables, P.DEFAULT_PLAYER, assembly, tex, PROFILES['low'], anim_ids=())
    (output / 'assembly-report.json').write_text(json.dumps(converted.stats, indent=2) + '\n')
    # The original FaceGen binders each contain the same unsupported layout
    # placeholder at mesh2. convert_player already rejects any missing naked
    # body mesh. Do not relabel the inherited placeholders as missing weapons.
    inherited = {(name + ':2', 'invalid layout') for name in ('FG_A_0000', 'FG_A_0000_M')}
    unexpected = set(map(tuple, converted.stats['skipped_meshes'])) - inherited
    if unexpected or converted.stats['missing_animations']:
        raise ValueError(f"required equipment/body resource skipped: {unexpected}; missing={converted.stats['missing_animations']}")
    visibility = json.loads((assembly / 'c0000-visibility.json').read_text())
    (output / 'player_body_source_tables.h').write_text(body_header(visibility))
    fresh = (assembly / 'c0000.dsa').read_bytes()
    replacements = []
    sha = lambda b: hashlib.sha256(b).hexdigest()
    for old in sorted((base / 'maps').glob('*/chars/c0000/c0000.dsa')):
        rel = old.relative_to(base)
        merged = replace_geometry(old.read_bytes(), fresh)
        valid = validate_character_bytes(merged, assembly)
        if valid['errors']:
            raise ValueError(valid)
        target = output / 'replacement' / rel
        target.parent.mkdir(parents=True)
        target.write_bytes(merged)
        replacements.append(dict(path=rel.as_posix(), bytes=len(merged), sha256=sha(merged),
                                 before_bytes=old.stat().st_size, before_sha256=sha(old.read_bytes())))
        for texture in sorted(assembly.glob('*.t3x')):
            data = texture.read_bytes()
            before = old.parent / texture.name
            if before.is_file() and before.read_bytes() == data:
                continue
            dest = target.parent / texture.name
            dest.write_bytes(data)
            replacements.append(dict(path=dest.relative_to(output / 'replacement').as_posix(),
                                     bytes=len(data), sha256=sha(data)))
    if not replacements:
        raise ValueError('baseline has no supported player assembly')
    for name in ('param/GameParam/GameParam.parambnd.dcx', 'paramdef/paramdef.paramdefbnd.dcx',
                 'chr/c0000.chrbnd.dcx', *('chr/' + n for n in P.PLAYER_ANIBNDS), 'facegen/FaceGen.fgbnd'):
        src.path(name)
    for directory in ('parts',):
        for row in converted.stats['armor'] + converted.stats['weapons']:
            src.path(f"{directory}/{row['part']}.partsbnd.dcx")
    for name in (*P.BASE_PARTS, *P.HOLLOW_BASE_PARTS, *NAKED_PARTS, *(n + '_M' for n in NAKED_PARTS)):
        path = game / 'parts' / (name + '.partsbnd.dcx')
        if path.is_file():
            src.path(str(path.relative_to(game)))
    for name in ('Common_Body.tpf', 'Common_Body_M.tpf'):
        if (game / 'parts' / name).is_file():
            src.path('parts/' + name)
    report = dict(sources=src.manifest(), assembly=converted.stats, replacements=replacements,
                  preserved='All non-geometry DSA sections byte-identical, including BONE/ANIM/KEYS/EVNT/RMIX/RMOT/DMY1/INST; all non-player payloads unchanged')
    (output / 'conversion-report.json').write_text(json.dumps(report, indent=2) + '\n')
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('game', 'base', 'output', 'tex3ds', 'cache'):
        parser.add_argument('--' + name, required=True, type=Path)
    args = parser.parse_args()
    convert(args.game, args.base, args.output, args.tex3ds, args.cache)


if __name__ == '__main__':
    main()

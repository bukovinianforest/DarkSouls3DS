"""Extend the private Burg DSA files with the Parish MSB instances and altar poses.

`--parts church` adds the lower passage and church slice to a bundle that already holds the
courtyard garrison."""
import argparse
from pathlib import Path

from .. import character, coords, formats as F, textures
from ..profiles import PROFILES
from ..animation_patch import append_animations
from ..gameparam import npc_display_mask, scan_gameparam
from ..validate import validate_character_bytes
from .burg_encounters import MAP, PARISH_CHURCH, PARISH_GARRISON

GROUPS = {'garrison': PARISH_GARRISON, 'church': PARISH_CHURCH}


def export(game: Path, bundle: Path, output: Path, work: Path, tex3ds: Path, parts=PARISH_GARRISON):
    from soulstruct.darksouls1r.maps import MSB

    if any(p.resolve().is_relative_to(bundle.resolve()) for p in (output, work)):
        raise ValueError("use a separate overlay directory")
    msb = MSB.from_path(game / 'map/MapStudio' / (MAP + '.msb'))
    npcs = scan_gameparam(game)[0]['NpcParam'].rows
    source = {part.name: part for part in msb.characters}
    for model in ('c2500', 'c2550'):
        rel = Path('maps') / MAP / 'chars' / model / (model + '.dsa')
        blob = (bundle / rel).read_bytes()
        base = F.read_character(blob)
        existing = {row[0].split(b'\0')[0].decode() for row in base.section('INST', F.CHAR_INSTANCE)}
        actors = [source[name] for name in parts if source[name].model.name == model]
        records = []
        for part in actors:
            if part.name in existing:
                raise ValueError(f'{part.name} already present in base')
            groups = [sum(1 << (b % 32) for b in part.draw_groups.enabled_bits if b // 32 == i)
                      for i in range(4)]
            records.append(F.CHAR_INSTANCE.pack(F.fixed_str(part.name, 32),
                           *coords.game_point_to_runtime(part.translate),
                           coords.game_yaw_to_runtime(part.rotate.y), *groups, part.entity_id,
                           npc_display_mask(npcs[part.character_id]) | 0x80000000))

        present = {row[0] for row in base.section('ANIM', F.CHAR_ANIM)}
        missing = {part.default_animation for part in actors if part.default_animation >= 0} - present
        if model == 'c2550' and 7100 not in present:
            # The Parish lever's ObjAct uses the guard's own 7100.
            texture_converter = textures.Tex3dsConverter(tex3ds, work / 'textures', 2)
            converted = work / 'guard'
            character.convert_character(game / 'chr', model, [], converted, texture_converter,
                                        PROFILES['low'], (7100,))
            blob = append_animations(blob, (converted / rel.name).read_bytes(), (7100,))
        if missing:
            donor = bundle / 'maps/m18_01_00_00/chars' / model / rel.name
            blob = append_animations(blob, donor.read_bytes(), tuple(sorted(missing)))
        container = F.read_character(blob)
        writer = F.ContainerWriter(F.CHAR_MAGIC, container.version)
        for tag in container.sections:
            payload, count = container.section(tag)
            if tag == 'INST':
                payload += b''.join(records)
                count += len(records)
            writer.add_section(tag, payload, count)
        blob = writer.build()
        errors = validate_character_bytes(blob, (bundle / rel).parent)['errors']
        if errors:
            raise ValueError(errors)
        dest = output / rel
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(blob)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('game', 'base', 'out', 'work', 'tex3ds'):
        parser.add_argument('--' + option, type=Path, required=True)
    parser.add_argument('--parts', choices=sorted(GROUPS), default='garrison')
    args = parser.parse_args()
    export(args.game, args.base, args.out, args.work, args.tex3ds, GROUPS[args.parts])

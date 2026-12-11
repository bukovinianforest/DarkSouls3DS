"""Pinned Taurus line-action geometry and full-span 7410 flags; no proprietary output in headers."""
from pathlib import Path
import argparse
import hashlib
import json
import struct
import numpy as np
from .sources import Sources, binder_entry_name
from .native_damage import read_supported, SUPPORTED_SHA256
from .. import coords
from ..animated_objects import ObjectBinders, dummy_frame
from ..character import parse_tae_ds1, _root_motion


# Boss fog walks of m10_01 with the reviewed IfActionButtonBossLineIntersect -> FaceEntity -> 7410 shape.
TAURUS = dict(event=11015380, flag=11010901, entity=1011890, part='o1405_0000', model='o1405', region=1012898,
              face=1012897, namespace='taurus_fog_source', name='Taurus')
GARGOYLE = dict(event=11015390, flag=3, entity=1011990, part='o1403_0000', model='o1403', region=1012998,
                face=1012997, namespace='bell_gargoyle_source', name='Bell Gargoyle')


def extract(game, spec=TAURUS):
    from soulstruct.containers import Binder
    from soulstruct.darksouls1r.maps import MSB
    from soulstruct.darksouls1r.events import EMEVD
    from soulstruct.havok.fromsoft.darksouls1r import AnimationHKX
    src = Sources.open(Path(game))
    _, _, raw = read_supported(src.path('DarkSoulsRemastered.exe'))
    ev = EMEVD.from_path(src.path('event/m10_01_00_00.emevd.dcx')).events[spec['event']]
    instructions = [(i.category, i.index, i.args_list) for i in ev.instructions]
    if instructions != [
        (3, 0, [1, 0, 0, spec['flag']]),
        (3, 19, [1, 1, spec['region'], 0., -1, 0., 10010403, 48, 0, spec['entity']]),
        (0, 0, [0, 1, 1]), (2004, 14, [10000, spec['face']]),
        (2003, 18, [10000, 7410, 0, 0, 0]), (1000, 4, [1]),
    ]:
        raise ValueError(f"unreviewed {spec['name']} entry event")
    msb = MSB.from_path(src.path('map/MapStudio/m10_01_00_00.msb'))
    obj = next(p for p in msb.objects if p.entity_id == spec['entity'])
    region = next(r for r in msb.regions if r.entity_id == spec['region'])
    face = next(r for r in msb.regions if r.entity_id == spec['face'])
    if obj.name != spec['part'] or type(region.shape).__name__ != 'BoxShape':
        raise ValueError(f"unreviewed {spec['name']} entry shape")
    linear, translate = coords.msb_matrix(region.translate, region.rotate, (1, 1, 1))
    basis = (linear * coords.MIRROR[:, None]).T.flatten().tolist()
    origin = coords.game_point_to_runtime(region.translate)
    shape = region.shape
    lo = [-shape.width / 2, 0., -shape.depth / 2]
    hi = [shape.width / 2, shape.height, shape.depth / 2]
    binder = Binder.from_path(src.path(f"obj/{spec['model']}.objbnd.dcx"))
    flver = next(e.data for e in binder.entries if binder_entry_name(e).lower().endswith('.flver'))
    linear, translate = coords.msb_matrix(obj.translate, obj.rotate, obj.scale)
    line = []
    for ident in (201, 202):
        pos, _ = dummy_frame(ObjectBinders(spec['model'], flver, None), ident)
        line.append(coords.to_runtime_points(np.array([pos]) * coords.MIRROR, linear, translate)[0].tolist())
    constants = {name: struct.unpack('<f', raw(rva, 4))[0] for name, rva in (
        ('region_y', 0x12d99e0), ('endpoint_angle', 0x13f7364),
        ('endpoint_distance_squared', 0x13f7368), ('segment_distance', 0x12bddc8),
        ('parallel_epsilon', 0x12e3920), ('outside_facing_angle', 0x1329060))}
    motions = Binder.from_path(src.path('chr/c0000.anibnd.dcx'))
    tae = parse_tae_ds1(next(e.data for e in motions.entries if binder_entry_name(e) == 'a00.tae'))
    flags = {}
    for flag in (8, 19, 27, 39):
        spans = [(e.start, e.end) for e in tae[7410] if e.type == 0 and struct.unpack_from('<i', e.params)[0] == flag]
        if len(spans) != 1 or spans[0] != (0., 3.3333332538604736):
            raise ValueError('unreviewed 7410 action flags')
        flags[flag] = spans[0]
    entries = []
    for level in ('lo', 'md', 'hi'):
        part = Binder.from_path(src.path(f'chr/c0000_a00_{level}.anibnd.dcx'))
        entries += [e for e in part.entries if binder_entry_name(e) == 'a00_7410.hkx']
    if len(entries) != 1:
        raise ValueError('7410 needs one source HKX')
    motion = entries[0].to_binary_file(AnimationHKX)
    root = _root_motion(motion.animation_container)
    if root is None or any(float(row[i]) != 0 for row in root for i in (0, 1, 3)):
        raise ValueError('7410 no longer fits the existing forward-root adapter')
    witnesses = [(start, end, hashlib.sha256(raw(start, end-start)).hexdigest()) for start, end in (
        (0x7cbe1b, 0x7cbe98), (0x7d3a80, 0x7d3bda), (0x7d3f40, 0x7d43cd),
        (0x3f0ad0, 0x3f0d11), (0x4e6870, 0x4e69b0), (0x3877a0, 0x387820),
        (0x3887f0, 0x388950), (0xe56f10, 0xe56f2e), (0xe5a450, 0xe5a49b),
        (0x33e5ce, 0x33e5da), (0x33e723, 0x33e73a), (0x33e81b, 0x33e827),
        (0x37d063, 0x37d0b2), (0x32da80, 0x32dadb))]
    return dict(entity=spec['entity'], region=spec['region'], face_entity=spec['face'], clip=7410,
                namespace=spec['namespace'],
                origin=list(origin), basis=basis, minimum=lo, maximum=hi,
                line_a=line[0], line_b=line[1], face=list(coords.game_point_to_runtime(face.translate)),
                constants=constants, flags=flags, duration=float(motion.animation_container.hkx_animation.duration),
                root_samples=len(root), root_end=list(map(float, root[-1])),
                exe_sha256=SUPPORTED_SHA256, witnesses=witnesses, sources=src.manifest())


def header(d, generator='dsconv.gameplay.taurus_passage; see docs/TAURUS_PASSAGE.md'):
    f = lambda value: f'{float(value):.12g}' + ('.0f' if float(value).is_integer() else 'f')
    vector = lambda values: '{' + ','.join(f(x) for x in values) + '}'
    namespace = d.get('namespace', 'taurus_fog_source')
    lines = [f'// Generated by {generator}.',
             '#pragma once', '#include "gameplay/core/line_action.h"',
             f'namespace ds::gameplay::{namespace} {{',
             'constexpr LineActionSource kEntry = {',
             f"    {d['entity']},{d['region']},{d['face_entity']},{d['clip']},"]
    lines += ['    ' + vector(d[key]) + ',' for key in ('origin', 'basis', 'minimum', 'maximum', 'line_a', 'line_b', 'face')]
    lines += ['    ' + ','.join(f(v) for v in d['constants'].values()) + ',',
              '    ' + ','.join(f(v) for flag in (19, 27, 39) for v in d['flags'][flag]) + ',',
              '};', f'}} // namespace ds::gameplay::{namespace}', '']
    return '\n'.join(lines)


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--game', type=Path, required=True)
    p.add_argument('--out', type=Path, required=True)
    p.add_argument('--header', type=Path, required=True)
    a = p.parse_args()
    d = extract(a.game)
    a.out.write_text(json.dumps(d, indent=2) + '\n')
    a.header.write_text(header(d))
    print(json.dumps(dict(source=a.out.as_posix(), header=a.header.as_posix(), root_samples=d['root_samples'])))


if __name__ == '__main__':
    main()

"""Promote two static Parish objects to their original animated instances in a private map overlay."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import zlib

from .. import animated_objects as objects, character, formats as F, textures
from ..gamedir import detect_game, find_map_sources
from ..gameparam import scan_gameparam
from ..pipeline import _draw_groups
from ..profiles import PROFILES
from ..validate import validate_character_bytes

MAP = 'm10_01_00_00'
OBJECTS = {'o1200_1000': 1011100, 'o1201_1000': 1011101}


def source_clips(tae):
    """DS1 standard animation mini-header's UTF16 motion file name (object event IDs differ)."""
    character.parse_tae_ds1(tae)
    count, table = struct.unpack_from('<II', tae, 0x54)
    clips = {}
    for i in range(count):
        aid, record = struct.unpack_from('<II', tae, table + i * 8)
        header, = struct.unpack_from('<I', tae, record + 24)
        kind, inner = struct.unpack_from('<II', tae, header)
        if kind != 0:
            raise ValueError(f'unsupported object mini-header {kind} for clip {aid}')
        pointer, = struct.unpack_from('<I', tae, inner)
        end = next(j for j in range(pointer, len(tae) - 1, 2) if tae[j:j+2] == b'\0\0')
        filename = tae[pointer:end].decode('utf-16le')
        motion = character._anim_id(filename)
        if motion is None or aid in clips:
            raise ValueError(f'invalid object HKX reference {filename} for {aid}')
        clips[aid] = motion
    return clips


def seal(data, container):
    struct.pack_into('<I', data, 24, zlib.crc32(memoryview(data)[F.FILE_HEADER.size:container.meta_end]))
    return bytes(data)


def replace_static_draws(data):
    scene = F.read_container(data, F.SCENE_MAGIC, F.SCENE_VERSION)
    parts = scene.section('PART', F.PART)
    out = bytearray(data)
    hits = {name: 0 for name in OBJECTS}
    for i, chunk in enumerate(scene.section('CHNK', F.CHUNK)):
        part = parts[chunk[19]]
        name = part[0].split(b'\0')[0].decode()
        if name not in hits:
            continue
        if part[-1] != OBJECTS[name] or chunk[20] != F.CAT_OBJECT:
            raise ValueError(f'wrong static object {name}')
        hits[name] += 1
        fields = list(chunk)
        # Keep the cell's chunk indices and streamed blob offsets stable in both LODs.
        for field in (18, 22, 24, 25):
            fields[field] = 0
        F.CHUNK.pack_into(out, scene.sections['CHNK'][0] + i * F.CHUNK.size, *fields)
    if not all(hits.values()):
        raise ValueError(f'missing static gate or lever in map: {hits}')
    return seal(out, scene)


def sweep_gate_bvh(collision, data, minimum, maximum):
    """Enlarge the existing leaf and ancestor boxes for the gate's downward travel."""
    coll = F.read_collision(collision)
    bvh = F.read_container(data, F.BVH_MAGIC, F.BVH_VERSION)
    header, = bvh.section('BVHH', F.BVH_HEADER)
    if header[8] != struct.unpack_from('<I', collision, 24)[0]:
        raise ValueError('BVH does not belong to input collision')
    part, = [i for i, p in enumerate(coll.section('CPRT', F.COLL_PART)) if p[0].rstrip(b'\0') == b'o1201_1000']
    affected = {i for i, tr in enumerate(coll.section('CTRI', F.COLL_TRIANGLE)) if tr[3] == part}
    if not affected:
        raise ValueError('no gate collision triangles')
    indices = [v for (v,) in bvh.section('BVHT', struct.Struct('<I'))]
    nodes = [list(node) for node in bvh.section('BVHN', F.BVH_NODE)]
    out = bytearray(data)
    import math
    down = math.ceil(-minimum / header[4]) + 1
    up = math.ceil(maximum / header[4]) + 1
    for i in range(len(nodes)-1, -1, -1):
        row = nodes[i]
        link = row[6]
        if link & F.BVH_LEAF_BIT:
            first, count = link & 0xffffff, (link >> 24) & 0x7f
            if not affected.intersection(indices[first:first+count]):
                continue
            row[1] -= down
            row[4] += up
            if row[1] < 0 or row[4] > 65535:
                raise ValueError('gate motion below BVH quantization range')
        else:
            lower = min(nodes[i+1][1], nodes[link][1])
            upper = max(nodes[i+1][4], nodes[link][4])
            if row[1] <= lower and row[4] >= upper:
                continue
            row[1] = min(lower, row[1])
            row[4] = max(upper, row[4])
        F.BVH_NODE.pack_into(out, bvh.sections['BVHN'][0] + i * F.BVH_NODE.size, *row)
    return seal(out, bvh)


def export(game, parent_map, output, cache, tex3ds):
    from soulstruct.darksouls1r.maps import MSB
    from soulstruct.havok.fromsoft.darksouls1r import AnimationHKX
    import numpy as np
    msb = MSB.from_path(game / 'map/MapStudio' / (MAP + '.msb'))
    sources = find_map_sources(detect_game(game), MAP)
    library = textures.TextureLibrary()
    for path in sources.tpf_binders:
        library.add_binder(path)
    for path in sources.loose_tpfs:
        library.add_loose_tpf(path)
    tables, _ = scan_gameparam(game)
    converter = textures.Tex3dsConverter(tex3ds, cache, 4)
    output.mkdir(parents=True, exist_ok=True)
    for name, entity in OBJECTS.items():
        part, = [p for p in msb.objects if p.name == name and p.entity_id == entity and objects.yaw_only(p)]
        model = part.model.name
        binder = objects.load_object_binders(game / 'obj', model)
        # These two DSR binders spell the only skeleton basename 'skelton.hkx'.
        skel, = [e for e in binder.anibnd.entries if e.name.lower().endswith('skelton.hkx')]
        skel.path = skel.path.replace('skelton', 'skeleton')
        tae, = [e for e in binder.anibnd.entries if e.name.endswith('.tae')]
        clips = source_clips(tae.data)
        binder.animation_sources = clips
        action = None
        if model == 'o1200':
            action, reason = objects.object_action(binder, tables['ObjActParam'].rows, 1)
            if action is None:
                raise ValueError(reason)
        else:
            # Verify the clips really are vertical translations of the same gate mesh.
            motions = {character._anim_id(e.name): e for e in binder.anibnd.entries if e.name.endswith('.hkx')}
            lowered = motions[clips[2]].to_binary_file(AnimationHKX).animation_container.to_interleaved_container()
            travel = max(f.translation.y - e.translation.y for f, e in
                         zip(lowered.interleaved_data[0], lowered.interleaved_data[-1]))
            if not np.isclose(travel, 5.0, atol=.001):
                raise ValueError(f'gate travel changed: {travel}')
        def texture(stem):
            source = library.get(stem)
            return source.loader() if source else None
        dest = output / 'objs' / model
        result = character.convert_character(None, model, [objects.instance(part, _draw_groups(part))],
                                             dest, converter, PROFILES['low'], tuple(sorted(clips)),
                                             binders=binder, texture_source=texture, texel_scale=1.0, obj_action=action)
        report = validate_character_bytes((dest / (model + '.dsa')).read_bytes(), dest)
        if report['errors'] or result.stats['skipped_meshes']:
            raise ValueError(f'{model}: {report["errors"]} {result.stats["skipped_meshes"]}')
    (output / 'scene.dsm').write_bytes(replace_static_draws((parent_map / 'scene.dsm').read_bytes()))
    gate = F.read_character((output / 'objs/o1201/o1201.dsa').read_bytes())
    keys = gate.section('KEYS', F.ANIM_KEY)
    heights = []
    for clip in gate.section('ANIM', F.CHAR_ANIM):
        first = clip[6] // F.ANIM_KEY.size
        heights.extend(keys[first + 2*f + 1][5] * clip[5] - travel for f in range(clip[1]))
    swept = sweep_gate_bvh((parent_map / 'collision.dsc').read_bytes(), (parent_map / 'collision.bvh').read_bytes(),
                           min(heights), max(heights))
    (output / 'collision.bvh').write_bytes(swept)
    return [{'path': str(p.relative_to(output)), 'bytes': p.stat().st_size,
             'sha256': hashlib.sha256(p.read_bytes()).hexdigest()} for p in sorted(output.rglob('*')) if p.is_file()]


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    for name in ('game', 'parent-map', 'output', 'cache', 'tex3ds'):
        ap.add_argument('--' + name, type=Path, required=True)
    a = ap.parse_args()
    print(json.dumps(export(a.game, a.parent_map, a.output, a.cache, a.tex3ds), indent=2))

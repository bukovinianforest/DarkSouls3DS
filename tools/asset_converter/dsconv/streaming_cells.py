"""Repack oversized streaming cells along existing chunk boundaries.

No mesh simplification, triangle reordering, format or runtime allocator changes.
Always-loaded background cells are retained: they allocate before streaming starts.
A chunk larger than the requested cap is rejected rather than silently degraded.

The final Burg scene carries steps that ran after the production split: VCTX/CCTX context sections
(indexed by chunk, whose order never changes here), required-coverage cells (adjacent-map visuals,
kept whole), and the batch records of a chunk that parish-gate detached (owned by no chunk, kept
verbatim so batch indices stay put). `rebind_breakables` moves a breakables.dbk to the split scene.
"""
from __future__ import annotations
import argparse
from pathlib import Path
import struct
import zlib
from . import formats as F
from .validate import validate_breakables_bytes, validate_scene_bytes

CELL_REQUIRED_COVERAGE = 2
# parish-gate zeroes a chunk's triangles after the converter wrote INFO; the split changes no
# triangle, so INFO is carried over as it is.
_TOLERATED_INPUT_ERRORS = ('INFO total_triangles',)


def split_streaming_cells(data: bytes, max_blob_bytes: int, *, per_chunk: bool = False) -> tuple[bytes, dict]:
    if max_blob_bytes < 16 or max_blob_bytes % 16:
        raise ValueError("blob cap must be positive and 16-byte aligned")
    validation = validate_scene_bytes(data)
    validation['errors'] = [e for e in validation['errors'] if not e.startswith(_TOLERATED_INPUT_ERRORS)]
    if validation['errors']:
        raise ValueError(f"invalid input scene: {validation['errors'][:3]}")
    scene = F.read_container(data, F.SCENE_MAGIC, F.SCENE_VERSION)
    base_sections = {'INFO', 'TEXT', 'MATL', 'ENVL', 'CELL', 'TREF', 'CHNK', 'BTCH', 'PART', 'ENTS'}
    if not base_sections <= set(scene.sections) <= base_sections | {'VCTX', 'CCTX'}:
        raise ValueError('unsupported scene sections: cannot safely relocate unknown references')
    if F.FILE_HEADER.unpack_from(data)[8]:
        raise ValueError('unsupported scene header flags')
    cells = scene.section('CELL', F.CELL)
    chunks = [list(c) for c in scene.section('CHNK', F.CHUNK)]
    batches = [list(b) for b in scene.section('BTCH', F.BATCH)]
    materials = scene.section('MATL', F.MATERIAL)
    split_ranges = []

    def batch_ids(first, end, lod):
        for chunk in chunks[first:end]:
            start, count = chunk[17:19] if lod == 0 else chunk[23:25]
            yield from range(start, start + count)

    def payload_size(first, end, lod):
        groups = {}
        ids = list(batch_ids(first, end, lod))
        for i in ids:
            b = batches[i]
            key = b[3]
            size = b[4] * F.VERTEX_STRIDE[b[1]]
            if key in groups and groups[key] != size:
                raise ValueError('inconsistent shared vertex group')
            groups[key] = size
        voff = 0
        for size in groups.values():
            voff = F.align(voff, 16) + size
        ioff = F.align(voff, 16)
        for i in ids:
            ioff = F.align(ioff, 4) + batches[i][6] * 2
        return F.align(ioff, 16)

    owned_batches = set()
    for ch in chunks:
        for first, count in (ch[17:19], ch[23:25]):
            for bi in range(first, first + count):
                if bi in owned_batches:
                    raise ValueError('shared batch records cannot be relocated independently')
                owned_batches.add(bi)
    orphan_batches = len(batches) - len(owned_batches)

    for old_id, cell in enumerate(cells):
        first, count = cell[17:19]
        end = first + count
        if cell[2] & (F.CELL_ALWAYS_LOADED | CELL_REQUIRED_COVERAGE) or (max(cell[5:7]) <= max_blob_bytes and not per_chunk):
            split_ranges.append((old_id, first, end))
            continue
        start = first
        for ci in range(first, end):
            if max(payload_size(ci, ci + 1, lod) for lod in (0, 1)) > max_blob_bytes:
                raise ValueError(f'cell {old_id} chunk {ci} exceeds cap; no geometry was changed')
            if (per_chunk and ci>start) or max(payload_size(start, ci + 1, lod) for lod in (0, 1)) > max_blob_bytes:
                split_ranges.append((old_id, start, ci))
                start = ci
        split_ranges.append((old_id, start, end))
    if len(split_ranges) == len(cells):
        return data, dict(before_cells=len(cells), after_cells=len(cells), changed=False)

    new_cells, blobs, refs, mapping = [], [], [], []
    for new_id, (old_id, first, end) in enumerate(split_ranges):
        old = cells[old_id]
        cell = list(old)
        cell[17:19] = first, end - first
        texture_ids = set()
        for ci in range(first, end):
            chunks[ci][16] = new_id
        for lod in (0, 1):
            ids = list(batch_ids(first, end, lod))
            # Vertex/index bytes are copied verbatim; offsets alone change.
            blob = bytearray()
            group_offsets = {}
            original = data[old[3 + lod]:old[3 + lod] + old[5 + lod]]
            for i in ids:
                b = batches[i]
                old_offset = b[3]
                size = b[4] * F.VERTEX_STRIDE[b[1]]
                if old_offset not in group_offsets:
                    blob.extend(bytes(F.align(len(blob), 16) - len(blob)))
                    group_offsets[old_offset] = len(blob)
                    blob.extend(original[old_offset:old_offset + size])
                b[3] = group_offsets[old_offset]
                texture_ids.update(t for t in materials[b[0]][:3] if t != F.NO_TEXTURE)
            blob.extend(bytes(F.align(len(blob), 16) - len(blob)))
            cell[9 + lod] = len(blob)
            for i in ids:
                b = batches[i]
                indices = original[b[5]:b[5] + b[6] * 2]
                blob.extend(bytes(F.align(len(blob), 4) - len(blob)))
                b[5] = len(blob)
                blob.extend(indices)
            blob.extend(bytes(F.align(len(blob), 16) - len(blob)))
            cell[5 + lod] = len(blob)
            cell[7 + lod] = zlib.crc32(blob) & 0xffffffff
            blobs.append(bytes(blob))
        # Keep the old bounds/flags/grid coordinates so stream-distance semantics
        # do not shrink. Chunk bounds and every draw/visibility owner are unchanged.
        cell[19:21] = len(refs), len(texture_ids)
        refs.extend(sorted(texture_ids))
        new_cells.append(cell)
        mapping.append(dict(old=old_id, new=new_id, first_chunk=first, chunks=end-first,
                            bytes=cell[5:7], always_loaded=bool(cell[2] & F.CELL_ALWAYS_LOADED)))
    writer = F.ContainerWriter(F.SCENE_MAGIC, scene.version)
    replacements = {
        'CELL': (b''.join(F.CELL.pack(*c) for c in new_cells), len(new_cells)),
        'CHNK': (b''.join(F.CHUNK.pack(*c) for c in chunks), len(chunks)),
        'BTCH': (b''.join(F.BATCH.pack(*b) for b in batches), len(batches)),
        'TREF': (struct.pack(f'<{len(refs)}H', *refs), len(refs)),
    }
    for tag in scene.sections:
        payload, count = replacements.get(tag, scene.section(tag))
        writer.add_section(tag, payload, count)
    for blob in blobs:
        writer.add_blob(blob)
    offsets = writer.layout()[2]
    for i, cell in enumerate(new_cells):
        cell[3:5] = offsets[i*2:i*2+2]
    cell_section = next(s for s in writer.sections if s.tag == 'CELL')
    cell_section.payload = b''.join(F.CELL.pack(*c) for c in new_cells)
    result = writer.build()
    errors = [e for e in validate_scene_bytes(result)['errors'] if not e.startswith(_TOLERATED_INPUT_ERRORS)]
    if errors:
        raise ValueError(f'invalid repacked scene: {errors[:3]}')
    return result, dict(before_cells=len(cells), after_cells=len(new_cells), changed=True,
                       cap=max_blob_bytes, per_chunk=per_chunk, orphan_batches=orphan_batches,
                       original_bytes=len(data), repacked_bytes=len(result), cells=mapping)


def rebind_breakables(dbk: bytes, scene: bytes, collision: bytes | None = None) -> bytes:
    """breakables.dbk with every run's cell set to the cell that owns its batch in `scene`, and the
    header bound to that scene. Batch indices, index ranges and every other byte stay the same."""
    if validate_breakables_bytes(dbk)['errors']:
        raise ValueError('invalid input breakables')
    s = F.read_container(scene, F.SCENE_MAGIC, F.SCENE_VERSION)
    owner = {}
    for ch in s.section('CHNK', F.CHUNK):
        for first, count in (ch[17:19], ch[23:25]):
            for bi in range(first, first + count):
                owner[bi] = ch[16]
    header = list(F.BREAKABLE_HEADER.unpack_from(dbk, 0))
    hs, n_rec, n_run = F.BREAKABLE_HEADER.size, header[3], header[4]
    out = bytearray(dbk)
    base = hs + n_rec * F.BREAKABLE_RECORD.size
    for i in range(n_run):
        off = base + i * F.BREAKABLE_RUN.size
        run = list(F.BREAKABLE_RUN.unpack_from(out, off))
        if run[1] not in owner:
            raise ValueError(f'breakable run {i}: batch {run[1]} is owned by no chunk')
        run[0] = owner[run[1]]
        F.BREAKABLE_RUN.pack_into(out, off, *run)
    header[7] = F.FILE_HEADER.unpack_from(scene, 0)[7]
    header[10] = zlib.crc32(out[hs:]) & 0xffffffff
    F.BREAKABLE_HEADER.pack_into(out, 0, *header)
    errors = validate_breakables_bytes(bytes(out), scene, collision)['errors']
    if errors:
        raise ValueError(f'invalid rebound breakables: {errors[:3]}')
    return bytes(out)


def main():
    import json
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--max-blob-bytes', type=int, required=True)
    parser.add_argument('--per-chunk', action='store_true', help='one existing chunk per visibility/admission owner; background unchanged')
    parser.add_argument('--report', type=Path, required=True)
    parser.add_argument('--breakables', type=Path, nargs=2, metavar=('IN', 'OUT'),
                        help='also rebind this breakables.dbk to the split scene')
    parser.add_argument('--collision', type=Path, help='collision.dsc the breakables were built against (checked)')
    args = parser.parse_args()
    outputs = [args.output, args.report] + ([args.breakables[1]] if args.breakables else [])
    if any(p.exists() for p in outputs):
        parser.error('an output already exists; preserve immutable inputs')
    result, report = split_streaming_cells(args.source.read_bytes(), args.max_blob_bytes,per_chunk=args.per_chunk)
    dbk = None
    if args.breakables:
        dbk = rebind_breakables(args.breakables[0].read_bytes(), result,
                                args.collision.read_bytes() if args.collision else None)
    args.output.write_bytes(result)
    if dbk is not None:
        args.breakables[1].write_bytes(dbk)
    args.report.write_text(json.dumps(report, indent=2) + '\n')


if __name__ == '__main__':
    main()

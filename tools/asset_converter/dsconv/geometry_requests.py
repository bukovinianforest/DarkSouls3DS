"""Bound an oversized geometry request without changing any rendered triangle.

Spatially partition both LODs at the same planes. Preserve quantized vertex bytes,
triangle winding/order inside each partition, material, source part, draw groups,
and DSM3 context masks. This is offline packing, not geometry simplification.
"""
from __future__ import annotations
import struct
import zlib
from . import formats as F
from .adjacent_visuals import repack
from .validate import validate_scene_bytes


def split_geometry_requests(data: bytes, cap: int, selected_cells: set[int]):
    if cap < 1024 or cap % 16:
        raise ValueError('request cap must be >=1024 and 16-byte aligned')
    errors = validate_scene_bytes(data)['errors']
    if errors:
        raise ValueError(f'invalid scene: {errors[:3]}')
    s = F.read_container(data, F.SCENE_MAGIC, F.SCENE_VERSION)
    allowed = {'INFO', 'TEXT', 'MATL', 'ENVL', 'CELL', 'TREF', 'CHNK', 'BTCH', 'PART', 'ENTS', 'VCTX', 'CCTX'}
    if set(s.sections) - allowed:
        raise ValueError('unknown scene section references')
    old_cells = s.section('CELL', F.CELL)
    if any(i < 0 or i >= len(old_cells) for i in selected_cells):
        raise ValueError('selected cell outside scene')
    old_chunks = s.section('CHNK', F.CHUNK)
    old_batches = s.section('BTCH', F.BATCH)
    materials = s.section('MATL', F.MATERIAL)
    old_contexts = s.section('CCTX', struct.Struct('<I'), required=False)
    cells, chunks, batches, blobs, refs, contexts, mapping = [], [], [], [], [], [], []

    def source_rows(cell, chunk, lod):
        first, count = chunk[17:19] if lod == 0 else chunk[23:25]
        base = cell[3 + lod]
        result = []
        for index in range(first, first + count):
            b = old_batches[index]
            stride = F.VERTEX_STRIDE[b[1]]
            vertices = data[base+b[3]:base+b[3]+stride*b[4]]
            indices = struct.unpack_from(f'<{b[6]}H', data, base+b[5])
            result.append((b, vertices, [indices[i:i+3] for i in range(0, len(indices), 3)]))
        return result

    def compact(rows):
        # Material batches remain ordered. First-use indexing only renumbers
        # identical vertex bytes; neither interpolation nor winding changes.
        result = []
        for batch, vertices, triangles in rows:
            if not triangles:
                continue
            stride = F.VERTEX_STRIDE[batch[1]]
            remap, packed, indices = {}, bytearray(), []
            for tri in triangles:
                for v in tri:
                    if v not in remap:
                        remap[v] = len(remap)
                        packed.extend(vertices[v*stride:(v+1)*stride])
                    indices.append(remap[v])
            if len(remap) > 65535:
                raise ValueError('partition exceeds existing uint16 vertex contract')
            b = list(batch);b[4] = len(remap);b[6] = len(indices)
            result.append((b, bytes(packed), struct.pack(f'<{len(indices)}H', *indices)))
        return result

    def pack(rows):
        blob = bytearray();local = []
        for batch, vertices, indices in compact(rows):
            blob.extend(bytes(F.align(len(blob), 16)-len(blob)))
            batch[3] = len(blob);blob.extend(vertices);local.append((batch, indices))
        blob.extend(bytes(F.align(len(blob), 16)-len(blob)));vertex_end = len(blob)
        for batch, indices in local:
            blob.extend(bytes(F.align(len(blob), 4)-len(blob)))
            batch[5] = len(blob);blob.extend(indices)
        blob.extend(bytes(F.align(len(blob), 16)-len(blob)))
        return bytes(blob), [b for b, _ in local], vertex_end

    def leaves(pair, chunk, depth=0):
        packed = [pack(rows) for rows in pair]
        if max(len(p[0]) for p in packed) <= cap:
            return [packed]
        if depth >= 24:
            raise ValueError('cannot spatially partition request without changing geometry')
        centres = []
        for rows in pair:
            per_lod = []
            for batch, vertices, triangles in rows:
                stride = F.VERTEX_STRIDE[batch[1]]
                per_lod.append([tuple(sum(struct.unpack_from('<3h', vertices, v*stride)[a] for v in tri)/3 * chunk[6+a] + chunk[9+a] for a in range(3)) for tri in triangles])
            centres.append(per_lod)
        flat = [p for lod in centres for batch in lod for p in batch]
        axis = max(range(3), key=lambda a:max(p[a] for p in flat)-min(p[a] for p in flat))
        coordinates = sorted(set(p[axis] for p in flat))
        if len(coordinates) < 2:
            raise ValueError('coincident oversized triangles cannot be spatially partitioned')
        cut = coordinates[len(coordinates)//2]
        children = []
        for right in (False, True):
            child = []
            for rows, points in zip(pair, centres):
                child.append([(b, v, [t for t, p in zip(ts, ps) if (p[axis]>=cut)==right]) for (b,v,ts),ps in zip(rows,points)])
            children.extend(leaves(child, chunk, depth+1))
        return children

    changed = False
    for old_id, old in enumerate(old_cells):
        selected = old_id in selected_cells and max(old[5:7]) > cap
        if selected and old[2] & F.CELL_ALWAYS_LOADED:
            raise ValueError('always-loaded allocation is outside streaming request scope')
        if not selected:
            cell = list(old);cell[17] = len(chunks)
            for ci in range(old[17], old[17]+old[18]):
                ch = list(old_chunks[ci]);ch[16] = len(cells)
                for lod in (0,1):
                    slot = 17 if lod==0 else 23;first,count=ch[slot:slot+2]
                    ch[slot] = len(batches);batches.extend(list(b) for b in old_batches[first:first+count])
                chunks.append(ch)
                if old_contexts:contexts.append(old_contexts[ci][0])
            cell[19] = len(refs);old_refs = s.section('TREF',struct.Struct('<H'))
            refs.extend(r[0] for r in old_refs[old[19]:old[19]+old[20]])
            cells.append(cell);blobs.append([data[old[3+l]:old[3+l]+old[5+l]] for l in (0,1)])
            continue
        changed = True
        for ci in range(old[17], old[17]+old[18]):
            original = old_chunks[ci]
            partition = leaves([source_rows(old,original,l) for l in (0,1)],original)
            for pair in partition:
                cell = list(old);ch = list(original);cell[17:19] = len(chunks),1;ch[16] = len(cells)
                texture_ids = set()
                for lod,(blob,local,end) in enumerate(pair):
                    slot = 17 if lod==0 else 23
                    ch[slot:slot+2] = len(batches),len(local)
                    ch[22 if lod==0 else 25] = sum(b[6]//3 for b in local)
                    batches.extend(local);cell[5+lod] = len(blob);cell[7+lod] = zlib.crc32(blob)&0xffffffff;cell[9+lod] = end
                    for b in local:texture_ids.update(t for t in materials[b[0]][:3] if t!=F.NO_TEXTURE)
                cell[19:21] = len(refs),len(texture_ids);refs.extend(sorted(texture_ids))
                mapping.append(dict(old_cell=old_id,old_chunk=ci,new_cell=len(cells),new_chunk=len(chunks),bytes=cell[5:7]))
                chunks.append(ch);cells.append(cell);blobs.append([p[0] for p in pair])
                if old_contexts:contexts.append(old_contexts[ci][0])
    if not changed:
        return data, dict(changed=False,cap=cap)
    sections = {t:s.section(t) for t in s.sections}
    for tag,rows,fmt in [('CELL',cells,F.CELL),('CHNK',chunks,F.CHUNK),('BTCH',batches,F.BATCH)]:
        sections[tag] = b''.join(fmt.pack(*r) for r in rows),len(rows)
    sections['TREF'] = struct.pack(f'<{len(refs)}H',*refs),len(refs)
    if old_contexts:sections['CCTX'] = struct.pack(f'<{len(contexts)}I',*contexts),len(contexts)
    output = repack(cells,sections,blobs,s.version)
    errors = validate_scene_bytes(output)['errors']
    if errors:raise ValueError(f'invalid packed scene: {errors[:3]}')
    return output, dict(changed=True,cap=cap,partitions=mapping,before_cells=len(old_cells),after_cells=len(cells),before_chunks=len(old_chunks),after_chunks=len(chunks),before_bytes=len(data),after_bytes=len(output))

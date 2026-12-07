"""Metadata-only DSC2 upgrade from the original MSB. Geometry/grid/navigation remain byte-identical."""
import struct
import zlib
from . import formats as F
from .collision import bitset_words, source_filter_flags


def update_crc(data):
    end=F.FILE_HEADER.unpack_from(data)[6]
    struct.pack_into('<I',data,24,zlib.crc32(data[32:end])&0xffffffff)


def upgrade(data: bytes, msb) -> bytes:
    c=F.read_collision(data);out=bytearray(data);by_name={p.name:p for p in msb.collisions}
    off,_,_=c.sections['CPRT']
    for i,row in enumerate(c.section('CPRT',F.COLL_PART)):
        if row[-1]&F.COLL_PART_OBJECT:
            continue
        name=row[0].split(b'\0')[0].decode('ascii');p=by_name.get(name)
        if p is None or bitset_words(p.display_groups)!=list(row[1:5]):
            raise ValueError(f'collision/MSB identity mismatch: {name}')
        flags=source_filter_flags(int(p.hit_filter_id))
        struct.pack_into('<I',out,off+i*F.COLL_PART.size+76,flags)
    struct.pack_into('<H',out,4,F.COLLISION_VERSION);update_crc(out)
    return bytes(out)


def rebind_bvh(data: bytes, old_dsc: bytes, new_dsc: bytes) -> bytes:
    old=F.read_collision(old_dsc);new=F.read_collision(new_dsc)
    for tag in ('CVTX','CTRI','GRDO','GRDI','NVTX','NTRI'):
        if old.section(tag)!=new.section(tag):raise ValueError('geometry changed; rebuild BVH')
    c=F.read_container(data,F.BVH_MAGIC,F.BVH_VERSION)
    # Existing BVH nodes/indices are still valid; only the bound DSC metadata CRC changes.
    tag=next(t for t in c.sections if c.sections[t][1]==F.BVH_HEADER.size and c.sections[t][2]==1)
    off=c.sections[tag][0];h=list(F.BVH_HEADER.unpack_from(data,off))
    if h[8]!=F.FILE_HEADER.unpack_from(old_dsc)[7]:raise ValueError('stale original BVH')
    h[8]=F.FILE_HEADER.unpack_from(new_dsc)[7];out=bytearray(data);F.BVH_HEADER.pack_into(out,off,*h);update_crc(out)
    return bytes(out)

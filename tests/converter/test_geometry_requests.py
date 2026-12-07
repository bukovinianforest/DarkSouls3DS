"""Actual review-bundle request: preserve full source draw semantics, not sizes alone."""
from collections import Counter
import os
from pathlib import Path
import struct
import pytest
from dsconv import formats as F
from dsconv.geometry_requests import split_geometry_requests

@pytest.fixture(scope='module')
def source():
    path=os.environ.get('DS_BURG_SCENE')
    if not path:pytest.skip('requires immutable owner-playtest Burg scene')
    return Path(path).read_bytes()


def triangles(data):
    s=F.read_container(data,F.SCENE_MAGIC,F.SCENE_VERSION)
    cs=s.section('CELL',F.CELL);bs=s.section('BTCH',F.BATCH)
    masks=s.section('CCTX',struct.Struct('<I'),required=False)
    result=Counter()
    for ci,ch in enumerate(s.section('CHNK',F.CHUNK)):
        owner=(ch[:16],ch[19:22],masks[ci] if masks else ())
        cell=cs[ch[16]]
        for lod in (0,1):
            first,count=ch[17:19] if lod==0 else ch[23:25]
            for b in bs[first:first+count]:
                base=cell[3+lod];stride=F.VERTEX_STRIDE[b[1]]
                ids=struct.unpack_from(f'<{b[6]}H',data,base+b[5])
                for i in range(0,len(ids),3):
                    vertices=tuple(data[base+b[3]+v*stride:base+b[3]+(v+1)*stride] for v in ids[i:i+3])
                    result[(owner,lod,b[:3],b[7:],vertices)]+=1
    return result


def test_owner_request_exact_triangles_material_context_and_cap(source):
    result,report=split_geometry_requests(source,128*1024,{112})
    assert report['changed'] and report['after_cells']>report['before_cells']
    assert all(max(p['bytes'])<=128*1024 for p in report['partitions'])
    assert triangles(result)==triangles(source)
    a,b=[F.read_container(x,F.SCENE_MAGIC,F.SCENE_VERSION) for x in (source,result)]
    assert a.version==b.version==3
    for tag in ('INFO','TEXT','MATL','ENVL','PART','ENTS','VCTX'):assert a.section(tag)==b.section(tag)
    # Every unrelated allocation payload is byte-identical, including padding.
    split={p['new_cell'] for p in report['partitions']}
    old=a.section('CELL',F.CELL);new=b.section('CELL',F.CELL)
    unchanged=[c for i,c in enumerate(new) if i not in split]
    for c,d in zip([c for i,c in enumerate(old) if i!=112],unchanged):
        for lod in (0,1):assert source[c[3+lod]:c[3+lod]+c[5+lod]]==result[d[3+lod]:d[3+lod]+d[5+lod]]
    assert split_geometry_requests(source,128*1024,{112})==(result,report)
    assert split_geometry_requests(result,128*1024,split)[0]==result


def test_no_change_and_invalid_scope(source):
    assert split_geometry_requests(source,1<<30,{112})[0]==source
    with pytest.raises(ValueError):split_geometry_requests(source,17,{112})
    with pytest.raises(ValueError):split_geometry_requests(source,128*1024,{-1})

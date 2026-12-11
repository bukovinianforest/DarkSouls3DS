"""A small skinned character DSA (two bones, one batch) for converter tests."""
import numpy as np

from dsconv import formats as F
from dsconv.validate import validate_character_bytes

# The skinned vertex of DSA1 (24 bytes, formats.SKINNED_STRIDE).
VERTEX = np.dtype([("pos", "<i2", 4), ("nrm", "i1", 4), ("bi", "u1", 4),
                   ("bw", "u1", 4), ("uv", "<i2", 2)])


def fixture_dsa(n=18, bind_pose_clip=False):
    """bind_pose_clip: one one-frame clip (id 0, zero tracks), the minimum the runtime loader accepts."""
    y, x = np.mgrid[0:n, 0:n]
    p = np.column_stack((x.ravel(), y.ravel(), (x*y).ravel()/n))/n
    mn, mx = p.min(0), p.max(0)
    scale, offset = np.maximum((mx-mn)/65534, 1e-5), (mx+mn)/2
    v = np.zeros(len(p), VERTEX)
    v['pos'][:, :3] = np.rint((p-offset)/scale).astype(np.int16)
    v['nrm'][:, 2] = 127
    v['uv'] = np.column_stack((x.ravel(), y.ravel()))*256
    v['bi'][:, 1] = 3
    v['bw'][:, 0] = np.rint(x.ravel()/(n-1)*255).astype(np.uint8)
    v['bw'][:, 1] = 255-v['bw'][:, 0]
    tri = []
    for iy in range(n-1):
        for ix in range(n-1):
            a = iy*n+ix
            tri += [(a, a+1, a+n), (a+1, a+n+1, a+n)]
    idx = np.asarray(tri, '<u2').reshape(-1)
    blob = bytearray(v.tobytes());blob.extend(b'\0'*(F.align(len(blob),16)-len(blob)))
    vertex_bytes = len(blob);blob.extend(idx.tobytes())
    w = F.ContainerWriter(F.CHAR_MAGIC, F.CHAR_VERSION)
    w.add_section('INFO', F.CHAR_INFO.pack(b'c2500',2,0,*mn,*mx,*scale,*offset,2.0,vertex_bytes,0,0,0,0),1)
    bones = [F.CHAR_BONE.pack(i-1,-1,*np.eye(4)[:3].reshape(-1),0,0,0,0,0,0,1,f'b{i}'.encode()) for i in range(2)]
    w.add_section('BONE',b''.join(bones),2)
    w.add_section('TEXT',F.TEXTURE_ENTRY.pack(b'skin',256,128,F.GPU_ETC1A4,1,F.TEX_HAS_ALPHA,F.TEX_DIFFUSE,32768,0),1)
    w.add_section('MATL',F.MATERIAL.pack(0,F.NO_TEXTURE,F.NO_TEXTURE,F.MAT_LIT,F.BLEND_OPAQUE,1,F.PASS_OPAQUE,0,1,b'body'),1)
    w.add_section('SBAT',F.SKIN_BATCH.pack(0,2,0,len(v),vertex_bytes,len(idx),1/4096,*([0,1]+[0]*26)),1)
    w.add_section('VDAT',bytes(blob),1)
    if bind_pose_clip:
        w.add_section('ANIM',F.CHAR_ANIM.pack(0,1,F.ANIM_LOOPING,30.0,0.0,1e-6,0,0,0,b'bind_pose'),1)
    else:
        w.add_section('ANIM',b'',0)
    for tag in ('KEYS','EVNT','INST'):
        w.add_section(tag,b'',0)
    w.add_section('TEST',b'unknown optional section kept verbatim',1)
    raw=w.build()
    assert validate_character_bytes(raw)['errors']==[]
    return raw

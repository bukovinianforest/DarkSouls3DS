"""Offline DS1 male FaceGen presets, using original PCA modes and vertex bindings.

Format specification: https://facegen.com/dl/sdk/doc/manual/fileformats.html
DSR byte decoding: pinned native RVA76e510..76e63b (geometry and texture).
Only the existing male head is assembled. No invented origin-specific stats,
body proportions, hair colour shader or free-form FaceGen controls.
"""
from pathlib import Path
import hashlib,io,struct
import numpy as np
from PIL import Image
from .gameplay.native_damage import read_supported

PRESETS = tuple(range(1000,1010))


def source_contract(game):
    _,_,raw=read_supported(Path(game)/'DarkSoulsRemastered.exe')
    digest=hashlib.sha256(raw(0x76e510,0x12b)).hexdigest()
    if digest!='658314e432ab94eb6563e0fa310eba5399425bdef738b0d97facd2236462e131':
        raise ValueError('unreviewed FaceGen coefficient decoder')
    values=tuple(struct.unpack('<f',raw(r,4))[0] for r in (0x12bddcc,0x16b2288,0x12ae308))
    if values!=(20.,255.,10.):raise ValueError('FaceGen coefficient constants changed')
    return dict(rva=0x76e510,end_rva=0x76e63b,sha256=digest,scale=20,divisor=255,offset=10)


def coefficients(row, prefix):
    values=np.array([row[f'{prefix}{i:02}'] for i in range(50)],dtype=np.float32)
    if np.any(values<0) or np.any(values>255):raise ValueError('FaceGen coefficient outside byte range')
    return values*np.float32(20)/np.float32(255)-np.float32(10)


def shape_delta(data, coeff):
    if data[:8]!=b'FREGM002':raise ValueError('unsupported EGM')
    n,s,a,basis=struct.unpack_from('<4I',data,8)
    if s!=len(coeff) or len(data)!=64+(s+a)*(4+6*n):raise ValueError('EGM dimensions')
    delta=np.zeros((n,3),dtype=np.float32)
    for i,c in enumerate(coeff):
        at=64+i*(4+6*n);scale=struct.unpack_from('<f',data,at)[0]
        mode=np.frombuffer(data,dtype='<i2',count=n*3,offset=at+4).reshape(n,3)
        delta+=mode.astype(np.float32)*np.float32(scale)*c
    if not np.isfinite(delta).all():raise ValueError('nonfinite EGM deformation')
    return delta


def face_texture(mean,data,coeff):
    if data[:8]!=b'FREGT003':raise ValueError('unsupported EGT')
    h,w,s,a,basis=struct.unpack_from('<5I',data,8)
    if s!=len(coeff) or a or len(data)!=64+s*(4+w*h*3):raise ValueError('EGT dimensions')
    with Image.open(io.BytesIO(mean)) as image:out=np.array(image.convert('RGB'),dtype=np.float32)
    if out.shape!=(h,w,3):raise ValueError('EGT mean image mismatch')
    for i,c in enumerate(coeff):
        at=64+i*(4+3*w*h);scale=struct.unpack_from('<f',data,at)[0]
        mode=np.frombuffer(data,dtype=np.int8,count=w*h*3,offset=at+4).reshape(3,h,w).transpose(1,2,0)
        out+=mode.astype(np.float32)*np.float32(scale)*c
    rgba=np.full((h,w,4),255,dtype=np.uint8);rgba[:,:,:3]=np.clip(np.rint(out),0,255).astype(np.uint8)
    return rgba


def bind_preset(binders, game, tables, ident, *, any_row=False):
    if ident not in PRESETS and not any_row:raise ValueError('unsupported male FaceGen preset')
    from soulstruct.containers import Binder
    from soulstruct.flver import FLVER
    source_contract(game)
    binder=Binder.from_path(Path(game)/'facegen/FaceGen.fgbnd')
    files={e.name.replace('\\','/').rsplit('/',1)[-1]:e.data for e in binder.entries}
    row=tables['FaceGenParam'].rows[ident]
    delta=shape_delta(files['face.egm'],coefficients(row,'faceGeoData'))
    mapping=files['face.flver2tri'];tri=files['face.tri']
    if mapping[:4]!=b'F2TR' or struct.unpack_from('<HH',mapping,12)!=(4,12):raise ValueError('source face mapping changed')
    if tri[:8]!=b'FRTRI003':raise ValueError('unsupported TRI')
    n,t,q=struct.unpack_from('<3I',tri,8)
    base=np.frombuffer(tri,dtype='<f4',count=n*3,offset=64).reshape(n,3)
    if delta.shape!=base.shape:raise ValueError('TRI/EGM mismatch')
    triangles=np.frombuffer(tri,dtype='<i4',count=t*3,offset=64+n*12).reshape(t,3)
    quads=np.frombuffer(tri,dtype='<i4',count=q*4,offset=64+n*12+t*12).reshape(q,4)
    faces=np.concatenate((triangles,quads[:,[0,1,2]],quads[:,[0,2,3]]))
    xyz=(base+delta)*np.array([1,1,-1],dtype=np.float32)
    normals=np.zeros_like(xyz);fn=np.cross(xyz[faces[:,1]]-xyz[faces[:,0]],xyz[faces[:,2]]-xyz[faces[:,0]])
    for k in range(3):np.add.at(normals,faces[:,k],fn)
    lengths=np.linalg.norm(normals,axis=1);normals/=np.maximum(lengths[:,None],1e-20)
    overrides={}
    for name,raw,attach in binders.parts:
        if name not in ('FG_A_0000','FG_A_0000_M'):continue
        fl=FLVER.from_bytes(raw)
        for i in (0,1,3):
            _,off,count=struct.unpack_from('<III',mapping,16+12*i)
            ids=np.frombuffer(mapping,dtype='<u2',count=count,offset=off)
            vertices=fl.meshes[i].vertex_arrays[0].array
            if count!=len(vertices) or np.any(ids>=n):raise ValueError('FLVER/FaceGen mapping mismatch')
            # Original FLVER/TRI are the same mean face with mirrored Z. Keep
            # the source Hollow surface and tiny eyelid offsets, applying deltas.
            if i in (0,1) and name=='FG_A_0000' and np.max(np.abs(vertices['position']-base[ids]*[1,1,-1]))>1e-5:
                raise ValueError('source face coordinate frame changed')
            vertices['position']+=delta[ids]*[1,1,-1]
            if i in (0,1):
                nn=normals[ids].copy()
                if np.sum(nn*vertices['normal'][:,:3])<0:nn=-nn
                vertices['normal'][:,:3]=nn
        overrides[name]=fl
    if not overrides:raise ValueError('FaceGen part missing from assembly')
    binders.part_flver_overrides=overrides
    alias=f'fg_p{ident}_face'
    binders.texture_images={**getattr(binders,'texture_images',{}),alias:face_texture(files['face.bmp'],files['face.egt'],coefficients(row,'faceTexData'))}
    binders.part_diffuse_overrides={**getattr(binders,'part_diffuse_overrides',{}),'FG_A_0000':{'fg_m_face_org_d':alias}}
    return dict(preset=ident,geometry_coefficients=coefficients(row,'faceGeoData').tolist(),max_vertex_delta=float(np.max(np.linalg.norm(delta,axis=1))),
                scope='original male face geometry and PCA face texture; inherited static eye mesh, body/hair shader colour and body proportions unchanged')

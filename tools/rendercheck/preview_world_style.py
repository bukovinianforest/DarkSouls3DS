#!/usr/bin/env python3
"""CPU asset raycasts for matched world-style comparisons, NOT native screenshots.

Uses actual DSM LOD0 vertices/materials and collision draw groups. Background and
alpha batches are excluded from both images/depth comparisons. Lighting is a fixed
diagnostic approximation, not PICA200/Soulstruct game playback. No gameplay runs.
"""
import argparse
import json
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'asset_converter'))
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'validation'))
from dsconv import formats as F
from dsconv.world_style import vertex_dtype
from dsconv.psx_textures import decode_mip0
from simulate_view import Collision

# Same camera positions as the established native lighting preview, plus the
# recorded stair candidate. Camera selection does not change any runtime state.
VIEWS={'corridor':((-13.7,187.2,40.6),(-14.,186.2,29.)),
       'courtyard':((-1.,198.2,-13.),(3.,196.8,-4.)),
       'arena':((-1.5,200.8,9.),(3.,201.,29.5)),
       'stairs':((-13.82,187.48,13.96),(-13.9159,187.0024,10.4949))}


def render(root,eye,look,variant='',width=200,height=120,brute=False):
    data=(root/'scene.dsm').read_bytes()
    c=F.read_container(data,F.SCENE_MAGIC,F.SCENE_VERSION)
    chunks,bs,cs=c.section('CHNK',F.CHUNK),c.section('BTCH',F.BATCH),c.section('CELL',F.CELL)
    mats,tex=c.section('MATL',F.MATERIAL),c.section('TEXT',F.TEXTURE_ENTRY)
    eye=np.array(eye,np.float32);forward=np.array(look,np.float32)-eye;forward/=np.linalg.norm(forward)
    right=np.cross(forward,[0,1,0]);right/=np.linalg.norm(right);up=np.cross(right,forward)
    coll=Collision((root/'collision.dsc').read_bytes());cp=coll.part_below(eye+[0,.5,0])
    groups=np.array(coll.parts[cp][1:5],np.uint64) if cp>=0 else np.full(4,0xFFFFFFFF,np.uint64)
    vertices,uvs,colors,normals,material_ids=[],[],[],[],[]
    for ch in chunks:
        if ch[20]==F.CAT_BACKGROUND:continue
        if not (np.array(ch[12:16],np.uint64)&groups).any():continue
        if np.linalg.norm(np.maximum(np.maximum(np.array(ch[:3])-eye,eye-np.array(ch[3:6])),0))>60:continue
        cell=cs[ch[16]];blob=memoryview(data)[cell[3]:cell[3]+cell[5]]
        for bi in range(ch[17],ch[17]+ch[18]):
            b=bs[bi];mat=mats[b[0]]
            if mat[4]!=F.BLEND_OPAQUE:continue
            v=np.frombuffer(blob,vertex_dtype(b[1]),b[4],b[3]);idx=np.frombuffer(blob,'<u2',b[6],b[5]).reshape(-1,3)
            pos=(v['pos'][:,:3]*ch[6:9]+ch[9:12])[idx]
            vertices.append(pos)
            uv0=v['tc0']*b[7];uv1=v['tc1']*b[8]
            uv2=v['tc2']*b[9] if b[1]==F.VF_BLEND2 else uv0
            uvs.append(np.stack([uv0[idx],uv1[idx],uv2[idx]],axis=2))
            colors.append(v['col'][idx]/255.);normals.append(v['nrm'][idx,:3]/127.)
            material_ids.extend([b[0]]*len(idx))
    v=np.concatenate(vertices).astype(np.float32);uv=np.concatenate(uvs).astype(np.float32)
    col=np.concatenate(colors).astype(np.float32);normal=np.concatenate(normals).astype(np.float32)
    m=np.array(material_ids);rel=v-eye;z=rel@forward;x=rel@right;y=rel@up
    th=math.tan(math.radians(55)/2);tw=th*(width/height)
    keep=np.ones(len(v),bool)
    for distance in (z-.15,60-z,z*tw-x,z*tw+x,z*th-y,z*th+y):keep &= ~(distance<0).all(1)
    face=np.cross(v[:,1]-v[:,0],v[:,2]-v[:,0]);front=(face*(eye-v[:,0])).sum(1)>0
    keep &= front | np.array([mats[i][5]!=0 for i in m])
    v,uv,col,normal,m=v[keep],uv[keep],col[keep],normal[keep],m[keep]
    if not len(v):raise ValueError('empty diagnostic view')
    a=v[:,0];e1=v[:,1]-a;e2=v[:,2]-a;tvec=eye-a;qvec=np.cross(tvec,e1);numer=(e2*qvec).sum(1)
    # Conservative screen bounds accelerate this host diagnostic only. Triangles
    # crossing the near plane get full-screen bounds; none can be clipped away.
    rel=v-eye;z=rel@forward;x=rel@right;y=rel@up
    safe=np.where(z>.15,z,1)
    sx=x/(safe*tw);sy=y/(safe*th)
    bounds=np.column_stack((sx.min(1),sx.max(1),sy.min(1),sy.max(1)))
    bounds[(z<=.15).any(1)]=[-np.inf,np.inf,-np.inf,np.inf]
    xx,yy=np.meshgrid((np.arange(width)+.5)/width*2-1,1-(np.arange(height)+.5)/height*2)
    dirs=(forward+xx[...,None]*right*tw+yy[...,None]*up*th).reshape(-1,3).astype(np.float32)
    culled=np.array([mats[i][5]==0 for i in m]);depth=np.full(len(dirs),np.inf);chosen=np.full(len(dirs),-1)
    ou,ov=np.zeros(len(dirs)),np.zeros(len(dirs))
    for start in range(0,len(dirs),32):
        d=dirs[start:start+32];pixel=np.arange(start,start+len(d))
        px=(pixel%width+.5)/width*2-1;py=1-(pixel//width+.5)/height*2
        candidate=np.arange(len(v)) if brute else np.flatnonzero((bounds[:,1]>=px.min()-1e-5)&(bounds[:,0]<=px.max()+1e-5)&
                    (bounds[:,3]>=py.min()-1e-5)&(bounds[:,2]<=py.max()+1e-5))
        if not len(candidate):continue
        pv=np.cross(d[:,None,:],e2[None,candidate,:]);det=np.einsum('tj,rtj->rt',e1[candidate],pv)
        valid=(np.abs(det)>1e-8)&((det>0)|~culled[candidate]);inv=np.where(valid,1/np.where(valid,det,1),0)
        u=np.einsum('tj,rtj->rt',tvec[candidate],pv)*inv;vv=(d@qvec[candidate].T)*inv;dd=numer[candidate]*inv
        good=valid&(u>=0)&(vv>=0)&(u+vv<=1)&(dd>.15)&(dd<60)
        hit=np.where(good,dd,np.inf);ix=hit.argmin(1);row=np.arange(len(d))
        dist=hit[row,ix];depth[start:start+len(d)]=dist
        chosen[start:start+len(d)]=np.where(np.isfinite(dist),candidate[ix],-1)
        ou[start:start+len(d)]=u[row,ix];ov[start:start+len(d)]=vv[row,ix]
    image=np.full((len(dirs),3),[70,78,90],np.uint8);textures={}
    def sample(tid,coord):
        if tid==F.NO_TEXTURE:return np.ones((len(coord),3),np.float32)
        if tid not in textures:
            name=tex[tid][0].split(b'\0')[0].decode();directory=root/'textures'
            if variant and tex[tid][6]==F.TEX_DIFFUSE:directory/=variant
            textures[tid]=decode_mip0((directory/f'{name}.t3x').read_bytes())[0]
        pixels=textures[tid];x=np.floor(coord[:,0]*pixels.shape[1]).astype(int)%pixels.shape[1]
        y=np.floor((1-coord[:,1])*pixels.shape[0]).astype(int)%pixels.shape[0]
        return pixels[y,x,:3]/255.
    light=np.array([.6,.8,1.]);light/=np.linalg.norm(light)
    for mi in np.unique(m):
        mask=(chosen>=0)&(m[np.maximum(chosen,0)]==mi)
        if not mask.any():continue
        tri=chosen[mask];u=ou[mask,None];vv=ov[mask,None];w=1-u-vv;mat=mats[mi]
        coord=uv[tri,0]*w[:,:,None]+uv[tri,1]*u[:,:,None]+uv[tri,2]*vv[:,:,None]
        vc=col[tri,0]*w+col[tri,1]*u+col[tri,2]*vv
        n=normal[tri,0]*w+normal[tri,1]*u+normal[tri,2]*vv;n/=np.maximum(np.linalg.norm(n,axis=1,keepdims=True),1e-10)
        diffuse=sample(mat[0],coord[:,0])
        if mat[3]==F.MAT_LIGHTMAP_BLEND2:
            second=sample(mat[2],coord[:,2]);diffuse=second*(1-vc[:,3:4])+diffuse*vc[:,3:4]
        ambient=(.35+.3*np.maximum(0,n@light))[:,None]
        shading=sample(mat[1],coord[:,1])*1.25+ambient if mat[1]!=F.NO_TEXTURE else ambient
        image[mask]=np.clip(diffuse*vc[:,:3]*shading*255,0,255).astype(np.uint8)
    return Image.fromarray(image.reshape(height,width,3)),depth.reshape(height,width),len(v)


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('source',type=Path);ap.add_argument('styled',type=Path);ap.add_argument('out',type=Path)
    a=ap.parse_args();a.out.mkdir(parents=True,exist_ok=True);report={}
    for view,(eye,look) in VIEWS.items():
        before,d0,n0=render(a.source,eye,look)
        after,d1,n1=render(a.styled,eye,look,'psx12d')
        valid=np.isfinite(d0)&np.isfinite(d1);delta=np.abs(d1[valid]-d0[valid])
        missing=int((np.isfinite(d0)&~np.isfinite(d1)).sum())
        report[view]={'source_triangles':n0,'triangles':n1,'source_hit_pixels':int(np.isfinite(d0).sum()),
                      'new_missing_pixels':missing,'depth_delta_p95':float(np.percentile(delta,95)),
                      'depth_delta_p99':float(np.percentile(delta,99)),
                      'depth_delta_max':float(delta.max()),'pixels_depth_delta_over_10cm':int((delta>.1).sum()),
                      'eye':eye,'look':look}
        canvas=Image.new('RGB',(800,264),(22,22,22))
        canvas.paste(before.resize((400,240),Image.Resampling.NEAREST),(0,24))
        canvas.paste(after.resize((400,240),Image.Resampling.NEAREST),(400,24))
        draw=ImageDraw.Draw(canvas);draw.text((8,7),f'{view}: baseline',fill='white');draw.text((408,7),'PSX scene / 64px diffuse',fill='white')
        canvas.save(a.out/f'{view}-comparison.png')
        print(view,report[view],flush=True)
    (a.out/'comparison.json').write_text(json.dumps(report,indent=2)+'\n')


if __name__=='__main__':main()

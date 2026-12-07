#!/usr/bin/env python3
"""Static CPU asset comparison, NOT emulator/PICA200 or hardware visual acceptance.

Skin matrices come from the real C++ evaluatePose via character_style_check.
This small orthographic rasterizer only makes silhouette/texture/facet differences
reviewable; it does not reproduce native lighting, filtering, culling or fog.
"""
import argparse
import json
from pathlib import Path
import sys

import numpy as np
from PIL import Image, ImageDraw

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/'asset_converter'))
from dsconv import formats as F
from dsconv.character_style import VERTEX
from dsconv.psx_textures import decode_mip0


def load(path, pose, variant):
    c=F.read_container(path.read_bytes(),F.CHAR_MAGIC,F.CHAR_VERSION)
    info=c.section('INFO',F.CHAR_INFO)[0]
    skin=np.fromfile(pose,dtype='<f4').reshape(info[1],3,4)
    blob=c.section('VDAT')[0]
    mats=c.section('MATL',F.MATERIAL)
    textures=[]
    for row in c.section('TEXT',F.TEXTURE_ENTRY):
        name=row[0].split(b'\0')[0].decode()
        textures.append(decode_mip0((path.parent/variant/f'{name}.t3x').read_bytes())[0])
    meshes=[]
    for b in c.section('SBAT',F.SKIN_BATCH):
        mat=mats[b[0]]
        # Body + first Hollow sword, both Knight weapon attachment slots.
        mask=(1<<24)|(1<<25)|1
        if mat[7] and not (mask & (1<<(mat[7]-1))):continue
        v=np.frombuffer(blob,VERTEX,b[3],b[2]);indices=np.frombuffer(blob,'<u2',b[5],b[4]).reshape(-1,3)
        pos=v['pos'][:,:3]*info[9:12]+info[12:15]
        nrm=v['nrm'][:,:3]/127
        skinned=np.zeros_like(pos);normals=np.zeros_like(pos)
        palette=np.array(b[7:7+b[1]])
        for k in range(4):
            matrix=skin[palette[v['bi'][:,k]//3]]
            weight=v['bw'][:,k,None]/255
            skinned+=(np.einsum('nij,nj->ni',matrix[:,:,:3],pos)+matrix[:,:,3])*weight
            normals+=np.einsum('nij,nj->ni',matrix[:,:,:3],nrm)*weight
        normals/=np.maximum(np.linalg.norm(normals,axis=1,keepdims=True),1e-12)
        meshes.append((skinned,normals,v['uv']*b[6],indices,textures[mat[0]],mat[4]))
    return meshes


def render(meshes,center,extent,side=False,size=440,return_mask=False):
    image=np.full((size,size,3),22,np.uint8);depth=np.full((size,size),np.inf)
    forward=np.array([-3.,-.1,-.65] if side else [-.65,-.1,-3.]);forward/=np.linalg.norm(forward)
    right=np.cross(forward,[0,1,0]);right/=np.linalg.norm(right)
    up=np.cross(right,forward)
    light=np.array([.6,.8,1.]);light/=np.linalg.norm(light)
    scale=(size-30)/extent
    for points,normals,uv,triangles,texture,blend in meshes:
        p=points-center
        screen=np.column_stack((p@right*scale+size/2,-p@up*scale+size/2,p@forward))
        lighting=.28+.72*np.maximum(0,normals@light)
        for tri in triangles:
            xyz=screen[tri];a,b,c=xyz[:,:2]
            x0,y0=np.maximum(0,np.floor(xyz[:,:2].min(0)).astype(int));x1,y1=np.minimum(size-1,np.ceil(xyz[:,:2].max(0)).astype(int))
            if x1<x0 or y1<y0:continue
            den=(b[1]-c[1])*(a[0]-c[0])+(c[0]-b[0])*(a[1]-c[1])
            if abs(den)<1e-8:continue
            yy,xx=np.mgrid[y0:y1+1,x0:x1+1];xx=xx+.5;yy=yy+.5
            w0=((b[1]-c[1])*(xx-c[0])+(c[0]-b[0])*(yy-c[1]))/den
            w1=((c[1]-a[1])*(xx-c[0])+(a[0]-c[0])*(yy-c[1]))/den;w2=1-w0-w1
            z=w0*xyz[0,2]+w1*xyz[1,2]+w2*xyz[2,2]
            region=depth[y0:y1+1,x0:x1+1]
            mask=(w0>=0)&(w1>=0)&(w2>=0)&(z<region)
            if not mask.any():continue
            tuv=w0[...,None]*uv[tri[0]]+w1[...,None]*uv[tri[1]]+w2[...,None]*uv[tri[2]]
            tx=(np.floor(tuv[...,0]*texture.shape[1]).astype(int)%texture.shape[1])
            # DSA UVs already contain the converter's vertical flip.
            ty=(np.floor((1-tuv[...,1])*texture.shape[0]).astype(int)%texture.shape[0])
            rgba=texture[ty,tx]
            if blend != F.BLEND_OPAQUE:mask &= rgba[...,3]>=100
            shade=w0*lighting[tri[0]]+w1*lighting[tri[1]]+w2*lighting[tri[2]]
            rgb=np.clip(rgba[...,:3]*shade[...,None],0,255).astype(np.uint8)
            image[y0:y1+1,x0:x1+1][mask]=rgb[mask];region[mask]=z[mask]
    result=Image.fromarray(image)
    return (result,np.isfinite(depth)) if return_mask else result


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('source',type=Path);ap.add_argument('styled',type=Path)
    ap.add_argument('poses',type=Path);ap.add_argument('out',type=Path)
    args=ap.parse_args();args.out.mkdir(parents=True,exist_ok=True)
    metrics={}
    for model,attack in [('c0000',233000),('c2500',3001),('c2232',3000)]:
        canvas=Image.new('RGB',(880,940),(22,22,22));draw=ImageDraw.Draw(canvas)
        for row,clip in enumerate((0,attack)):
            path=Path(f'maps/m18_01_00_00/chars/{model}/{model}.dsa')
            pose=args.poses/f'{model}-{clip}.bin'
            before=load(args.source/path,pose,'');after=load(args.styled/path,pose,'psx12d')
            all_points=np.concatenate([m[0] for m in before])
            mn,mx=all_points.min(0),all_points.max(0);center=(mn+mx)/2
            extent=max(mx[1]-mn[1],np.linalg.norm((mx-mn)[[0,2]]))*1.12
            original,old_mask=render(before,center,extent,row==1,return_mask=True)
            styled,new_mask=render(after,center,extent,row==1,return_mask=True)
            metrics[f'{model}-{clip}']={'source_coverage':float((old_mask&new_mask).sum()/old_mask.sum()),
                                       'intersection_over_union':float((old_mask&new_mask).sum()/(old_mask|new_mask).sum())}
            canvas.paste(original,(0,row*470+30))
            canvas.paste(styled,(440,row*470+30))
            draw.text((10,row*470+10),f'{model} clip {clip} midpoint: baseline',fill='white')
            draw.text((450,row*470+10),'PSX geometry / low-res textures',fill='white')
        canvas.save(args.out/f'{model}-comparison.png')
        print(args.out/f'{model}-comparison.png',flush=True)
    (args.out/'coverage.json').write_text(json.dumps(metrics,indent=2)+'\n')
    print(json.dumps(metrics,indent=2),flush=True)


if __name__=='__main__':main()

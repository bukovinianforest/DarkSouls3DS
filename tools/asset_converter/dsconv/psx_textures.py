"""Optional texture-space colour/dither companions. No source/baseline assets are overwritten.

Reuse the tested 3DS ETC decoder and tex3ds encoder. This is quantization before ETC
compression/mip generation, not 15-bit framebuffer output or screen-space dithering.
"""
from pathlib import Path
import argparse
import hashlib
import json
import shutil
import struct
import numpy as np
from . import formats as F
from . import textures as T
from .ui.ui_convert import decode_3ds_etc1

BAYER=np.array([[0,8,2,10],[12,4,14,6],[3,11,1,9],[15,7,13,5]],np.float32)

def quantize(image:np.ndarray,depth:int,dither:bool)->np.ndarray:
    if depth not in (12,15,24) or image.dtype!=np.uint8 or image.ndim!=3 or image.shape[2]!=4:
        raise ValueError('expected RGBA8 and depth 12/15/24')
    out=image.copy()
    if depth==24:return out
    levels=(1<<(depth//3))-1
    rgb=out[...,:3].astype(np.float32)*(levels/255)
    if dither:
        y,x=np.indices(image.shape[:2]);amplitude=.85 if depth==12 else .35
        rgb+=((BAYER[y%4,x%4]+.5)/16-.5)[...,None]*amplitude
    out[...,:3]=np.floor(np.clip(np.floor(rgb+.5),0,levels)*(255/levels)+.5).astype(np.uint8)
    return out

def texture_payload(data:bytes)->tuple[bytes,dict,int]:
    h=F.parse_t3x_header(data)
    if h['cube'] or h['subtextures']!=1 or h['format'] not in (F.GPU_ETC1,F.GPU_ETC1A4):
        raise ValueError('only single-image ETC1/ETC1A4 companions are supported')
    if h['mip_levels']>int(np.log2(min(h['width'],h['height'])/8))+1:
        raise ValueError('invalid GPU mip range')
    off=5+12*h['subtextures']
    if len(data)<off+4:raise ValueError('truncated texture')
    size=int.from_bytes(data[off+1:off+4],'little');marker=data[off]
    if marker==0x80:
        if len(data)<off+8:raise ValueError('truncated extended size')
        size=int.from_bytes(data[off+4:off+8],'little');off+=8
    elif marker==0:off+=4
    else:raise ValueError('compressed T3X is unsupported; use existing uncompressed tex3ds bundle')
    expected=T.t3x_gpu_bytes(h['width'],h['height'],h['format'],h['mip_levels'])
    if size!=expected or len(data)-off!=size:raise ValueError('texture payload size mismatch')
    return data[off:],h,off

def decode_mip0(data:bytes)->tuple[np.ndarray,dict]:
    payload,h,_=texture_payload(data)
    alpha=h['format']==F.GPU_ETC1A4
    return decode_3ds_etc1(payload,h['width'],h['height'],alpha),h

def preserve_alpha(original:bytes,converted:bytes)->bytes:
    src,h,_=texture_payload(original);dst,h2,off=texture_payload(converted)
    if h!=h2:raise ValueError('companion metadata differs')
    if h['format']!=F.GPU_ETC1A4:return converted
    result=bytearray(converted)
    # ETC1A4 stores an unchanged 8-byte alpha block before each 8-byte RGB block.
    # Restore every mip's source alpha, avoiding a second mip filtering/quantization of masks.
    for i in range(0,len(src),16):result[off+i:off+i+8]=src[i:i+8]
    return bytes(result)

def build_companions(source:Path,output:Path,tex3ds:Path,cache:Path,variants=None)->dict:
    source=source.resolve();output=output.resolve()
    cache=cache.resolve()
    if source==output or source in output.parents or output in source.parents:
        raise ValueError('output must be isolated from the source bundle')
    if cache==source or source in cache.parents:
        raise ValueError('cache must be outside the source bundle')
    if output.exists():raise ValueError('immutable output already exists')
    output.mkdir(parents=True)
    # Copy the whole bundle; the accepted baseline data remains byte-identical.
    for p in sorted(source.rglob('*')):
        if p.is_file():
            q=output/p.relative_to(source);q.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(p,q)
    variants=variants or [(15,True),(15,False),(12,True),(12,False)]
    converter=T.Tex3dsConverter(tex3ds,cache,4)
    selected={}
    for table in sorted(source.rglob('*.dsm'))+sorted(source.rglob('*.dsa')):
        magic,version=(F.SCENE_MAGIC,F.SCENE_VERSION) if table.suffix=='.dsm' else (F.CHAR_MAGIC,F.CHAR_VERSION)
        c=F.read_container(table.read_bytes(),magic,version)
        for row in c.section('TEXT',F.TEXTURE_ENTRY):
            name=row[0].split(b'\0')[0].decode();kind=row[6]
            if kind==F.TEX_DIFFUSE:
                p=(table.parent/'textures' if table.suffix=='.dsm' else table.parent)/f'{name}.t3x'
                if not p.is_file():raise ValueError(f'missing input {p}')
                selected[p.relative_to(source)]=p
    records=[]
    for rel,p in sorted(selected.items()):
        image,header=decode_mip0(p.read_bytes())
        for depth,dither in variants:
            variant=f'psx{depth}'+('d' if dither else '')
            rgba=quantize(image,depth,dither)
            # Existing tex3ds encode/decode round trip preserves row orientation (regression tested).
            png=rgba
            key=hashlib.sha256(p.read_bytes()+f'psx-v1-{depth}-{dither}'.encode()).hexdigest()
            job=T.TextureJob(p.stem,F.TEX_DIFFUSE,header['width'],header['height'],
                header['format']==F.GPU_ETC1A4,header['mip_levels']>1,'medium',png,key)
            dest=output/rel.parent/variant
            converter.convert_all([job],dest)
            q=dest/p.name
            q.write_bytes(preserve_alpha(p.read_bytes(),q.read_bytes()))
            _,actual=decode_mip0(q.read_bytes())
            if actual!=header:raise ValueError(f'companion metadata differs: {rel}')
            records.append({'input':str(rel),'variant':variant,'source_sha256':hashlib.sha256(p.read_bytes()).hexdigest(),
                'output_sha256':hashlib.sha256(q.read_bytes()).hexdigest(),'bytes':q.stat().st_size})
    manifest={'version':1,'scope':'world/character diffuse only; texture-space quantization before ETC/mips; alpha preserved; UI/lightmaps excluded',
              'records':records,'additional_gpu_bytes':0}
    (output/'psx-manifest.json').write_text(json.dumps(manifest,sort_keys=True,indent=2)+'\n')
    return manifest

def main():
    p=argparse.ArgumentParser();p.add_argument('--source',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    p.add_argument('--tex3ds',type=Path,required=True);p.add_argument('--cache',type=Path,required=True);a=p.parse_args()
    m=build_companions(a.source,a.output,a.tex3ds,a.cache);print(len(m['records']),'PSX companions, UI and originals preserved')
if __name__=='__main__':main()

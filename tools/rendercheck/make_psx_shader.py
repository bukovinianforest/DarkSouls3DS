#!/usr/bin/env python3
"""Generate PSX variants from the canonical shaders; Standard sources are untouched."""
from pathlib import Path
import argparse

def generate(source: str, skinned: bool) -> str:
    # Preserve depth/W exactly. Reuse registers whose old values are dead after the MVP.
    pos='r6' if skinned else 'r0'
    for i,axis in enumerate('xyzw'):
        old=f'dp4 outpos.{axis}, mvp[{i}], {pos}'
        if source.count(old)!=1:raise ValueError('canonical MVP layout changed')
        source=source.replace(old,f'dp4 r8.{axis}, mvp[{i}], {pos}')
    gx='dqScale.wwww' if skinned else 'psxSnap.xxxx'
    gy='dqOffset.wwww' if skinned else 'psxSnap.yyyy'
    half='keyColor.wwww' if skinned else 'psxSnap.wwww'
    threshold='inv255' if skinned else 'psxSnap.zzzz'
    snap=f'''
    mov r10.z, {threshold}
    cmp r8.wwww, gt, gt, r10.zzzz
    ifc cmp.x
        rcp r9.w, r8.wwww
        mul r9.xy, r8, r9.wwww
        mul r9.x, {gx}, r9.xxxx
        mul r9.y, {gy}, r9.yyyy
        add r9.x, {gx}, r9.xxxx
        add r9.y, {gy}, r9.yyyy
        add r9.xy, {half}, r9
        flr r9.xy, r9
        add r9.x, -{gx}, r9.xxxx
        add r9.y, -{gy}, r9.yyyy
        rcp r10.x, {gx}
        rcp r10.y, {gy}
        mul r9.xy, r10, r9
        mul r8.xy, r8.wwww, r9
    .end
    ; PICA output components must be written only once. Finish the position in
    ; a temporary before emitting it (including the unsnapped/behind-eye path).
    mov outpos, r8
'''
    source=source.replace(f'dp4 r8.w, mvp[3], {pos}',f'dp4 r8.w, mvp[3], {pos}\n'+snap)
    if not skinned:source=source.replace('.fvec uvScale','.fvec psxSnap\n.fvec uvScale')
    return source

def main():
    p=argparse.ArgumentParser();p.add_argument('source',type=Path);p.add_argument('output',type=Path);p.add_argument('--skinned',action='store_true');a=p.parse_args()
    a.output.parent.mkdir(parents=True,exist_ok=True);a.output.write_text(generate(a.source.read_text(),a.skinned))
if __name__=='__main__':main()

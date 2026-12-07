#!/usr/bin/env python3
"""Host composition of ACTUAL TitleScreen UiDrawLists, not a console/emulator capture.
Usage: preview.py <title-pack directory> <host test output directory>
"""
import json
import sys
from pathlib import Path
from PIL import Image
import numpy as np

def color(n):return tuple((n>>i)&255 for i in (0,8,16,24))
def render(data,which,pages):
    canvas=Image.new('RGBA',(400 if which==0 else 320,240),(0,0,0,255))
    def blit(page,rect,xy,size,tint):
        x,y,w,h=rect
        if not w or not h:return
        img=pages[page].crop((x,y,x+w,y+h))
        if img.size!=tuple(size):img=img.resize(size,Image.Resampling.BILINEAR)
        a=np.asarray(img).astype(np.uint16);a=(a*np.array(tint,dtype=np.uint16)//255).astype(np.uint8)
        canvas.alpha_composite(Image.fromarray(a),xy)
    for c in data['screens'][which]:
        tint=color(c['color']);pos=(c['x'],c['y'])
        if c['op']==0:canvas.alpha_composite(Image.new('RGBA',(c['w'],c['h']),tint),pos)
        elif c['op']==4:
            page,x,y,w,h=data['sprites'][c['sprite']]
            blit(page,(x,y,w,h),pos,(c['w'],c['h']),tint)
        elif c['op']==5:
            font=data['fonts'][c['font']];pen=0
            for letter in c['text']:
                g=font['glyphs'].get(str(ord(letter)),font['glyphs'].get('63'))
                if g:
                    x,y,w,h,left,adv=g
                    blit(font['page'],(x,y,w,h),(pos[0]+((pen+8)>>4)+left,pos[1]),(w,h),tint);pen+=adv
    return canvas.convert('RGB')
def main():
    pack,out=map(Path,sys.argv[1:]);pages=[Image.open(pack/'alpha.png').convert('RGBA'),Image.open(pack/'logo.png').convert('RGBA')]
    for path in sorted(out.glob('*.json')):
        d=json.loads(path.read_text())
        if 'screens' not in d:continue
        top,bottom=[render(d,i,pages) for i in (0,1)]
        top.save(out/(path.stem+'-top.png'));bottom.save(out/(path.stem+'-bottom.png'))
        joined=Image.new('RGB',(400,480));joined.paste(top,(0,0));joined.paste(bottom,(40,240));joined.save(out/(path.stem+'-dual.png'))
    (out/'PREVIEWS.txt').write_text('HOST COMPOSITIONS of actual C++ TitleScreen draw commands and converted PICA texture colours.\nNot framebuffer screenshots; GPU, display, filtering and screen transfer remain unverified.\n')
if __name__=='__main__':main()

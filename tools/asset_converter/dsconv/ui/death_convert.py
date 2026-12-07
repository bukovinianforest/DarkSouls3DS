"""Append source F23 death artwork to an existing DSU without re-encoding its pages."""
from pathlib import Path
import hashlib
import json
import zlib
import numpy as np
from PIL import Image
from .. import formats as F
from .ui_extract import Extractor
from .ui_atlas import resample, texture_bytes
from .ui_convert import SKIN_MAGIC, SKIN_VERSION, PAGE, SPRT, name24

def append_death_skin(game: Path, source: Path, out: Path) -> dict:
    old=F.read_container(source.read_bytes(),SKIN_MAGIC,SKIN_VERSION)
    pages=old.section('PAGE',PAGE)
    if len(pages)>=4: raise ValueError('no free existing UI page slot')
    records,count=old.section('SPRT')
    if any(r[0].rstrip(b'\0').startswith(b'death.') for r in old.section('SPRT',SPRT)):
        raise ValueError('death skin already appended')
    ex=Extractor(game);atlas=np.zeros((128,512,4),dtype=np.uint8);evidence=[]
    for i,(name,dialog) in enumerate([('death.banner','F23_YouDied'),('death.sacrifice','F23_RingRevived')]):
        canvas=Image.new('RGBA',(1280,720),(0,0,0,0))
        ex.r.draw_dialog(canvas,ex.d.dialog(dialog),0,0,0,False)
        if ex.r.missing:raise ValueError(ex.r.missing)
        # Source band: top gradient283..327, bar327..431, bottom gradient431..475.
        image=resample(np.asarray(canvas.crop((0,283,1280,475))),(400,60))
        y=2+i*64;atlas[y:y+60,2:402]=image
        records+=SPRT.pack(name24(name),len(pages),0,2,y,400,60,0,0xffffffff)
        evidence.append(dict(name=name,dialog=dialog,crop=[0,283,1280,475],adapted=[400,60]))
        out.parent.mkdir(parents=True,exist_ok=True)
    blob=texture_bytes(atlas,'RGBA4')
    cw=F.ContainerWriter(SKIN_MAGIC,SKIN_VERSION)
    blobs=[old.data[p[5]:p[5]+p[6]] for p in pages]+[blob]
    for b in blobs:cw.add_blob(b)
    for tag in old.sections:
        data,n=old.section(tag)
        if tag=='PAGE':data=b'\0'*(PAGE.size*(len(pages)+1));n=len(pages)+1
        if tag=='SPRT':data=records;n=count+2
        cw.add_section(tag,data,n)
    offsets=cw.layout()[2]
    pp=[]
    for i,p in enumerate(pages):
        row=list(p);row[5]=offsets[i];pp.append(PAGE.pack(*row))
    pp.append(PAGE.pack(512,128,4,2,0,offsets[-1],len(blob),zlib.crc32(blob)&0xffffffff))
    next(s for s in cw.sections if s.tag=='PAGE').payload=b''.join(pp)
    out.write_bytes(cw.build())
    return dict(source_sha256=hashlib.sha256(source.read_bytes()).hexdigest(),
        output_sha256=hashlib.sha256(out.read_bytes()).hexdigest(),added_gpu_bytes=len(blob),
        original_pages_byte_identical=True,sprites=evidence,
        sources={str(p.relative_to(game)):hashlib.sha256(p.read_bytes()).hexdigest()
                 for p in [game/'menu/menu.drb',game/'menu/ENGLISH/menu_local.tpf.dcx',game/'menu/menu_4.tpf.dcx',game/'menu/menu_5.tpf.dcx']})

"""Source c2550 mode transitions; append only two clips to an existing owner bundle."""
from pathlib import Path
import argparse,hashlib,json,struct
from .sources import Sources,binder_entry_name
from ..character import parse_tae_ds1,tae_hkx_imports_ds1
from ..gameparam import scan_gameparam,npc_display_mask
from .. import formats as F

def extract(src):
    from soulstruct.containers import Binder
    binder=Binder.from_path(src.path('chr/c2550.anibnd.dcx'))
    entry=next(e for e in binder.entries if binder_entry_name(e)=='c2550.tae')
    events=parse_tae_ds1(bytes(entry.data));imports=tae_hkx_imports_ds1(bytes(entry.data))
    if imports.get(3011)!=3010 or 3010 in imports:raise ValueError('source HKX-only import changed')
    tables,_=scan_gameparam(src.root)
    for rel in ('param/GameParam/GameParam.parambnd.dcx','paramdef/paramdef.paramdefbnd.dcx'):src.path(rel)
    npc=tables['NpcParam'].rows[255002]
    if npc['animIdOffset']!=20000 or npc_display_mask(npc)!=8:raise ValueError('initial crossbow variant changed')
    modes=[]
    for clip,effect,offset,mask in ((3011,5401,10000,4),(3010,5402,20000,8)):
        ev=events[clip];commits=[e for e in ev if e.type==66];draw=[e for e in ev if e.type==233]
        if len(commits)!=1 or len(draw)!=1 or any(e.type in (1,2) for e in ev):raise ValueError('transition event contract changed')
        if struct.unpack_from('<I',commits[0].params)[0]!=effect:raise ValueError('effect changed')
        if len(draw[0].params)<8 or any(v>1 for v in draw[0].params[:8]):raise ValueError('mask contract changed')
        if sum(v<<i for i,v in enumerate(draw[0].params[:8]))!=mask:raise ValueError('mask changed')
        if commits[0].start!=draw[0].start or commits[0].start!=struct.unpack('<f',bytes.fromhex('8988883e'))[0]:raise ValueError('commit changed')
        row=tables['SpEffectParam'].rows[effect]
        if row['animIdOffset']!=offset or row['effectEndurance']!=-1 or row['spCategory']!=100:raise ValueError('mode effect contract changed')
        modes.append(dict(clip=clip,effect=effect,offset=offset,mask=mask,commit=commits[0].start,
                          end=commits[0].end,events=[dict(type=e.type,start=e.start,end=e.end,params=e.params.hex()) for e in ev]))
    return dict(model='c2550',npc=255002,initial_offset=20000,initial_mask=8,hkx_imports={3011:3010},
                modes=modes,sources=src.manifest()),events

def build(game,base,out,work,tex3ds):
    from .. import character as C,textures as T
    from ..profiles import PROFILES
    from ..animation_patch import append_animations,append_hkx_alias
    from ..validate import validate_character_bytes
    if out.exists() or work.exists():raise ValueError('output/work must be new paths')
    src=Sources.open(game);facts,events=extract(src);src.path('chr/c2550.chrbnd.dcx')
    work.mkdir(parents=True);out.parent.mkdir(parents=True,exist_ok=True)
    before=base.read_bytes();b=F.read_character(before)
    for clip in (3010,3011):
        if any(a[0]==clip for a in b.section('ANIM',F.CHAR_ANIM)):raise ValueError('transition already present')
    textures=T.Tex3dsConverter(tex3ds,work/'textures',2)
    result=C.convert_character(game/'chr','c2550',[],work/'converted',textures,PROFILES['low'],(3010,))
    motion=(work/'converted/c2550.dsa').read_bytes()
    child=append_hkx_alias(append_animations(before,motion,(3010,)),3011,3010,events[3011])
    validation=validate_character_bytes(child)
    if validation['errors']:raise ValueError(validation)
    a=F.read_character(child)
    # Existing sections and clips must retain their exact bytes; changed
    # append-only payloads are checked by prefix, not a file-level size guess.
    appended={'ANIM','EVNT','RMIX','RMOT','KEYS'}
    for tag in b.sections:
        old=b.section(tag)[0];new=a.section(tag)[0]
        preserved=new.startswith(old) if tag in appended else new==old
        if not preserved:raise ValueError(f'changed base section {tag}')
    rows={r[0]:r for r in a.section('ANIM',F.CHAR_ANIM)}
    if rows[3010][6]!=rows[3011][6]:raise ValueError('HKX alias duplicated keys')
    facts.update(base=str(base),parent_sha256=hashlib.sha256(before).hexdigest(),output_sha256=hashlib.sha256(child).hexdigest(),
                 before_bytes=len(before),after_bytes=len(child),added_disk_bytes=len(child)-len(before),
                 preserved_sections=sorted(b.sections),validation=validation,conversion=result.stats,sources=src.manifest())
    out.write_bytes(child);(work/'manifest.json').write_text(json.dumps(facts,indent=2)+'\n')
    return facts

def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('game','base','out','work','tex3ds'):p.add_argument('--'+name,type=Path,required=True)
    a=p.parse_args();facts=build(a.game,a.base,a.out,a.work,a.tex3ds)
    print(json.dumps({k:facts[k] for k in ('parent_sha256','output_sha256','added_disk_bytes')}))
if __name__=='__main__':main()

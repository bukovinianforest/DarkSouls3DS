"""Targeted Knight/Warrior geometry expansion; retain accepted player animation sections."""
from pathlib import Path
import argparse, hashlib, json, shutil
from .. import formats as F
from ..player_surface import SURFACE as GEOMETRY

def replace_geometry(base_bytes, geometry_bytes):
    base=F.read_container(base_bytes,F.CHAR_MAGIC,F.CHAR_VERSION)
    extra=F.read_container(geometry_bytes,F.CHAR_MAGIC,F.CHAR_WEARABLE_VERSION)
    if base.section('BONE')!=extra.section('BONE'):raise ValueError('Warrior changed the animation skeleton')
    # No animation/key/root/event/dummy/combat section changes are permitted here.
    writer=F.ContainerWriter(F.CHAR_MAGIC,F.CHAR_WEARABLE_VERSION)
    for tag in dict.fromkeys((*base.sections,*GEOMETRY)):
        source=extra if tag in GEOMETRY else base
        if tag in source.sections:writer.add_section(tag,*source.section(tag))
    return writer.build()

def main():
    from ..player import convert_player,DEFAULT_PLAYER
    from ..player_body import header
    from ..gameparam import scan_gameparam
    from ..profiles import get_profile
    from ..textures import Tex3dsConverter
    from .character_creation import source_rows
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--game-dir',type=Path,required=True);p.add_argument('--base-bundle',type=Path,required=True)
    p.add_argument('--out',type=Path,required=True);p.add_argument('--tex3ds',type=Path,required=True)
    p.add_argument('--body-header',type=Path,required=True);a=p.parse_args()
    if a.out.exists():p.error('output must be new; preserve failed conversion evidence')
    a.out.mkdir(parents=True)
    tables,_=scan_gameparam(a.game_dir);(a.out/'source-rows.json').write_text(json.dumps(source_rows(tables),indent=2))
    tex=Tex3dsConverter(a.tex3ds,a.out/'texture-cache',4);converted={};groups=None
    for hair,preview in ((0,False),(1,False),(0,True),(1,True)):
        dest=a.out/f'conversion-{hair}-{int(preview)}';dest.mkdir()
        result=convert_player(a.game_dir,tables,DEFAULT_PLAYER,dest,tex,get_profile('low'),anim_ids=(0,),hair=hair,preview_only=preview)
        (dest/'stats.json').write_text(json.dumps(result.stats,indent=2,default=str));converted[hair,preview]=dest
        current=json.loads((dest/'c0000-visibility.json').read_text())['groups']
        if groups is not None and groups!=current:raise ValueError('hair/preview changed visibility contract')
        groups=current
        print('converted',hair,preview,flush=True)
    a.body_header.write_text(header(json.loads((converted[0,False]/'c0000-visibility.json').read_text())))
    stage=a.out/'staging';shutil.copytree(a.base_bundle,stage)
    for folder in sorted(stage.glob('maps/*/chars/c0000')):
        for hair in (0,1):
            file=folder/('c0000_h1.dsa' if hair else 'c0000.dsa')
            file.write_bytes(replace_geometry(file.read_bytes(),(converted[hair,False]/'c0000.dsa').read_bytes()))
            for texture in converted[hair,False].glob('*.t3x'):
                dest=folder/texture.name
                if dest.exists() and dest.read_bytes()!=texture.read_bytes():raise ValueError('existing texture changed: '+str(dest))
                if not dest.exists():shutil.copy2(texture,dest)
    for hair in (0,1):
        dest=stage/'ui/creator'/f'hair{hair}'
        for file in converted[hair,True].iterdir():
            if file.suffix in ('.dsa','.t3x'):shutil.copy2(file,dest/file.name)
    rows=[];delta=[]
    for file in sorted(stage.rglob('*')):
        if not file.is_file():continue
        raw=file.read_bytes();path=str(file.relative_to(stage));old=a.base_bundle/path
        row=dict(path=path,bytes=len(raw),sha1=hashlib.sha1(raw).hexdigest(),sha256=hashlib.sha256(raw).hexdigest());rows.append(row)
        if not old.exists() or old.read_bytes()!=raw:delta.append(dict(**row,old_bytes=old.stat().st_size if old.exists() else 0))
    digest=hashlib.sha1(''.join(r['path']+' '+r['sha1']+'\n' for r in rows).encode()).hexdigest()
    stage.rename(a.out/digest[:16]);(a.out/'asset-manifest.json').write_text(json.dumps(dict(dataset=digest[:16],sha1=digest,base=a.base_bundle.name,files=rows,delta=delta),indent=2))
    print('bundle',digest[:16],'delta files',len(delta),'bytes',sum(r['bytes']-r['old_bytes'] for r in delta),flush=True)
if __name__=='__main__':main()

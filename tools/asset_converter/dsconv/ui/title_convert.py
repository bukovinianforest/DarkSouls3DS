"""Local-only DSR title pack. Reuses DSU1, original font extraction and PICA tiling.
python -m dsconv.ui.title_convert --game-dir <DSR> --out <bundle>/ui/title
No game data is embedded in the executable or source repository.
"""
from __future__ import annotations
import argparse
import hashlib
import json
from pathlib import Path
import numpy as np
from PIL import Image
from soulstruct.containers import Binder
from soulstruct.containers.tpf import TPF
from .ui_extract import Extractor, Extracted, Sprite
from .ui_convert import build
from .ui_atlas import resample, encode, decode
from .ui_textures import TextureSet, MENU_DRB, FONT_CCM, FONT_TPF

LOGO_SOURCE = 'menu/ENGLISH/menu_local.tpf.dcx'
# The English replacement is a single image, unlike menu.drb's legacy three-piece logo.
# Preserve the original DARK SOULS and ornament band, omit only the REMASTERED subtitle.
LOGO_CROP = (0, 32, 2048, 300)
LOGO_SIZE = (368, 48)  # < 0.4% aspect rounding error
CONFIG = {'version': 1, 'virtual_screen': [1280, 720],
          'pages': [{'name':'alpha','format':'RGBA4','max':[512,512],'padding':2},
                    {'name':'logo','format':'RGBA4','max':[512,512],'padding':2}],
          'fonts': [{'id':i,'name':name,'line_height':size,'chars':[32,126],'shadow':[1,1,0.65]}
                    for i,name,size in [(0,'small',12),(1,'body',17)]]}

def sha(data): return hashlib.sha256(data).hexdigest()

def convert(game_dir: Path, out: Path):
    game_dir, out = Path(game_dir), Path(out)
    source = TextureSet(game_dir,(LOGO_SOURCE,)).get('Title')
    if (source.width,source.height,source.fourcc)!=(2048,512,'DXT5'):
        raise ValueError('Unexpected English Title resource; inspect source before changing crop')
    logo = source.rgba[LOGO_CROP[1]:LOGO_CROP[3],LOGO_CROP[0]:LOGO_CROP[2]]
    ex = Extractor(game_dir, CONFIG)
    extracted = Extracted()
    extracted.sprites.append(Sprite('util.white', np.full((2,2,4),255,np.uint8),'alpha'))
    extracted.sprites.append(Sprite('title.logo',resample(logo,LOGO_SIZE),'logo'))
    cursor = ex.sprite({'id':'title.cursor','drb':'cursor05/cursor_ink_0_0',
                        'size':[260,28],'page':'alpha'})
    extracted.sprites.append(cursor)
    ex.fonts(extracted)
    built = build(extracted,CONFIG)
    files = [LOGO_SOURCE,MENU_DRB,'menu/fade.drb',FONT_CCM,FONT_TPF,'menu/title.menuesdbnd.dcx',
             'msg/ENGLISH/menu.msgbnd.dcx','sound/frpg_smain.fev','sound/frpg_smain.fsb',
             'movww/frpg_title.bik']
    files += ['sound/frpg_main.fev','sound/frpg_main.fsb']
    resources=[]
    for rel in files:
        p=game_dir/rel
        if p.is_file(): resources.append({'source':rel,'asset_id':'archive','format':'.'.join(p.name.split('.')[1:]).upper(),
                                         'size':p.stat().st_size,'sha256':sha(p.read_bytes())})
    # Record actual DDS identifiers, including the source atlas that owns the cursor.
    for tex, role in [(source,'logo'),(ex.textures.get(ex.d.texture_name(26)),'cursor atlas')]:
        tpf=TPF.from_path(game_dir/tex.tpf)
        embedded=next((i,t) for i,t in enumerate(tpf.textures) if t.stem==tex.name)
        resources.append({'source':tex.tpf,'asset_id':tex.name,'entry_index':embedded[0],
                          'format':tex.fourcc,'resolution':[tex.width,tex.height],
                          'sha256':sha(embedded[1].data),'role':role})
    for i,tex in enumerate(TPF.from_path(game_dir/FONT_TPF).textures):
        from .ui_textures import dds_info
        info=dds_info(tex.data)
        resources.append({'source':FONT_TPF,'asset_id':tex.stem,'entry_index':i,
                          'format':info.fourcc,'resolution':[info.width,info.height],'sha256':sha(tex.data)})
    for entry in Binder.from_path(game_dir/'menu/title.menuesdbnd.dcx').entries:
        resources.append({'source':'menu/title.menuesdbnd.dcx','asset_id':entry.name,
                          'entry_id':entry.entry_id,'format':'ESD','sha256':sha(entry.data)})
    from .drb import load as load_drb
    black=load_drb(game_dir/'menu/fade.drb').dialog('black').shape
    if black.type!='MonoRect' or black.color!=(0,0,0,255):
        raise ValueError('Original black title backing no longer matches fade.drb')
    resources.append({'source':'menu/fade.drb','asset_id':'black','format':'DRB MonoRect',
                      'resolution':[black.width,black.height],'color':list(black.color),'sha256':sha(black.raw)})
    from ..gameplay.sources import Sources, fmg_tables
    tables,_=fmg_tables(Sources.open(game_dir))
    labels=[('Menu_others',130001,'NEW GAME'),('Menu_others',130005,'OPTIONS'),
            ('System_message_win32',9,'CONTINUE')]
    for table,tid,expected in labels:
        if tables[table][tid]!=expected: raise ValueError(f'Unexpected original label {table}[{tid}]')
    binder=Binder.from_path(game_dir/'msg/ENGLISH/menu.msgbnd.dcx')
    for entry in binder.entries:
        if any(entry.name.replace('\\','/').split('/')[-1].startswith(t) for t,_,_ in labels):
            resources.append({'source':'msg/ENGLISH/menu.msgbnd.dcx','asset_id':entry.name,
                              'entry_id':entry.entry_id,'format':'FMG','sha256':sha(entry.data)})
    # The original FEV definition names identify the function and exact FSB sample.
    # 'f' is a pack-local namespace preserving the FEV prefix, not an invented TAE sound type.
    from ..sound import read_fev, build_sound_bank
    audio_source=read_fev((game_dir/'sound/frpg_main.fev').read_bytes())
    menu_audio=[]
    for sid,definition,role in [(100,'CURSOL_OK','confirm'),(200,'CURSOL_CANCEL','back'),(400,'CURSOL_MOVE','navigate')]:
        name=f'f{sid:09d}'
        event=audio_source.events[name]
        definitions=[audio_source.defs[i] for i in event.defs]
        if len(definitions)!=1 or definitions[0][0]!=definition:
            raise ValueError(f'Unexpected source mapping for {name}')
        menu_audio.append({'role':role,'event':name,'id':sid,'namespace':ord('f'),
                           'definition':definition,'volume':event.volume,
                           'waves':[vars(w) for w in definitions[0][1]]})
    sound_report=build_sound_bank(game_dir/'sound',['frpg_main'],
        {(ord('f'),e['id']) for e in menu_audio},set(),0,out/'title.dsb',
        explicit_names={(ord('f'),e['id']):e['event'] for e in menu_audio})
    if sound_report['missing_count'] or sound_report['events']!=3:
        raise ValueError(f'Title sound conversion incomplete: {sound_report}')
    manifest={'format':'dsconv-original-title','version':1,'pack':'title.dsu','sha256':sha(built.data),
              'resources':resources,'pages':built.pages,
              'logo':{'asset_id':'Title','crop':list(LOGO_CROP),'size':list(LOGO_SIZE),
                      'alpha':'original alpha resampled premultiplied and quantized to RGBA4; no chroma key',
                      'adaptation':'REMASTERED band excluded; DEMAKE uses original DSFont24'},
              'cursor':cursor.source,'labels':[{'table':t,'id':i,'text':s} for t,i,s in labels],
              'adapted_text':['DEMAKE','CREDITS','save confirmation and options/help'],
              'background':{'source':'menu/fade.drb/black','esd_entry_id':7,
                            'evidence':'bg.esd state 0 command (1,18) names black and menu:/fade.drb',
                            'adaptation':'static source MonoRect on both screens; native fades/movie not played'},
              'audio':{'status':'source FEV verified; title usage adapted from definition names',
                       'events':menu_audio,'report':sound_report,'sha256':sha((out/'title.dsb').read_bytes()),
                       'ambience':'native title background/audio not reproduced'},
              'animation':'static source composition; DRB animation curves and title movie not played',
              'copyright':'Derived proprietary game data: local use only, do not distribute'}
    out.mkdir(parents=True,exist_ok=True)
    (out/'title.dsu').write_bytes(built.data)
    (out/'title_manifest.json').write_text(json.dumps(manifest,indent=2,ensure_ascii=False)+'\n')
    for cfg in CONFIG['pages']:
        Image.fromarray(decode(encode(built.page_images[cfg['name']],cfg['format']),cfg['format'])).save(out/(cfg['name']+'.png'))
    return built, manifest

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--game-dir',type=Path,required=True);p.add_argument('--out',type=Path,required=True)
    a=p.parse_args();built,manifest=convert(a.game_dir,a.out)
    print(f"title.dsu: {len(built.data)} bytes sha256={manifest['sha256']}")
if __name__=='__main__':main()

"""Addressed private-bundle augmentation; no model, geometry or unrelated re-conversion.

python -m dsconv.trade_death --game-dir DSR --base-bundle BUNDLE --out NEW_DIRECTORY
The output must be new. Existing source/bundle trees are read-only.
"""
from pathlib import Path
import argparse
import hashlib
import json
import shutil
from .gameplay.sources import Sources,fmg_tables
from .gameplay.dialogue_data import load_talk_scripts
from .gameplay.firelink_encounters import write_merchant_dialogue
from .gameparam import scan_gameparam
from .dialogue_voice import build_voices
from .ui.death_convert import append_death_skin
from .validate import validate_ambience_bytes

def augment(game: Path, base: Path, out: Path, cache: Path | None = None):
    if out.exists():raise ValueError('output already exists')
    shutil.copytree(base,out)
    src=Sources.open(game);tables,_=scan_gameparam(game);fmg,_=fmg_tables(src)
    script=load_talk_scripts(src,'m10_02_00_00')[102624]
    stock=[dict(row=i,item=r['equipId'],category=r['equipType'],price=r['value'],
                quantity=r['sellQuantity'],flag=max(0,r['eventFlag']))
           for i,r in sorted(tables['ShopLineupParam'].rows.items()) if 1200<=i<=1299]
    write_merchant_dialogue(tables,script,fmg,stock,out/'maps/m10_02_00_00')
    report={'ui':append_death_skin(game,base/'ui/ui_original.dsu',out/'ui/ui_original.dsu'),'voices':{}}
    for mapid,dialogue,projects in [('m10_02_00_00','firelink.odlg',['frpg_sm10']),
                                   ('m10_01_00_00','solaire.odlg',['frpg_sm10']),('m18_01_00_00',None,[])]:
        m=out/'maps'/mapid
        extras=(m/'merchant.odlg',) if mapid=='m10_02_00_00' else ()
        report['voices'][mapid]=build_voices(m/dialogue if dialogue else None,game/'sound',projects,
            m/'dialogue_voice.dsb',cache,extra_odlgs=extras,death_cue=True)
        errors=validate_ambience_bytes((m/'dialogue_voice.dsb').read_bytes())['errors']
        if errors:raise ValueError(errors)
    sha=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()
    report['files']=[dict(path=str(p.relative_to(out)),bytes=p.stat().st_size,sha256=sha(p))
                     for p in sorted(out.rglob('*')) if p.is_file()]
    report['source_manifest']=src.manifest()
    return report

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--game-dir',type=Path,required=True);p.add_argument('--base-bundle',type=Path,required=True)
    p.add_argument('--out',type=Path,required=True);p.add_argument('--cache',type=Path)
    a=p.parse_args();report=augment(a.game_dir,a.base_bundle,a.out,a.cache)
    a.out.with_suffix('.conversion.json').write_text(json.dumps(report,indent=2)+'\n')
if __name__=='__main__':main()

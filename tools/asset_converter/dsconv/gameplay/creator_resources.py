"""Extend the existing player bundle with source creation gear, moves and face presets.

Only c0000 and ui/creator are replaced. Original world, NPC and streaming assets
are copied unchanged. Reuses the standard assembler and append-only motion patch.

Weapon-class packs (stage 1): every in-map c0000*.dsa variant is written without the enabled classes'
clips (player.is_pack_clip, also when the base bundle still holds them), and the same wp_aNN.dsa set
(weapon_packs.convert_player_packs: the class packs and the catalyst pack wp_a41, with their weapons'
textures) is installed next to it, with the armor packs ar_<id>.dsa (armor_packs: the caster classes'
armor, kept out of c0000). The creator previews (ui/creator) hold only the preview clip; they get the
armor packs, never a weapon pack.
"""
from pathlib import Path
import argparse,hashlib,json,shutil
from .. import formats as F
from ..animation_patch import append_animations
from ..player import convert_player,DEFAULT_PLAYER,is_pack_clip
from ..weapon_packs import convert_player_packs,strip_pack_clips
from ..weapon_rigs import convert_weapon_rigs
from ..armor_packs import convert_armor_packs
from ..player_body import header as body_header
from ..profiles import get_profile
from ..textures import Tex3dsConverter
from ..gameparam import scan_gameparam
from ..facegen import PRESETS,source_contract
from .player_equipment_resources import replace_geometry
from .character_creation import source_rows


def motion_header(clips):
    ids=tuple(sorted(set(clips)))
    return ('#pragma once\n#include <cstdint>\n'
        '// Source-resolved dagger, curved-sword and Target Shield clips.\n'
        '// Numeric resource admission only: all original frames/events remain in the DSA.\n'
        'namespace ds::gameplay::creation_motion_source {\ninline constexpr uint32_t kAdditionalClips[]={\n'+
        ''.join('    '+','.join(map(str,ids[i:i+8]))+',\n' for i in range(0,len(ids),8))+
        '};\ninline constexpr bool additionalClip(uint32_t id) {\n'
        '    for(auto clip:kAdditionalClips)if(id==clip)return true;\n'
        '    return false;\n}\n}\n')


def extend_player(base, assembly, motion):
    # Class clips live in the packs: drop them from the base and never take them from the donor.
    result=strip_pack_clips(replace_geometry(base,assembly))
    current=F.read_character(result);donor=F.read_character(motion)
    have={a[0] for a in current.section('ANIM',F.CHAR_ANIM)}
    added=tuple(a[0] for a in donor.section('ANIM',F.CHAR_ANIM) if a[0] not in have and not is_pack_clip(a[0]))
    # Geometry quantization belongs to the selected appearance; all donors use
    # the same c0000 animation skeleton/tracks. INFO's quantization is not used
    # by KEYS, but append_animations conservatively requires identical INFO.
    writer=F.ContainerWriter(F.CHAR_MAGIC,donor.version)
    for tag in donor.sections:writer.add_section(tag,*(current.section(tag) if tag=='INFO' else donor.section(tag)))
    return append_animations(result,writer.build(),added) if added else result


def install_packs(folder, packs):
    """Copy every pack (wp_a*.dsa, ar_*.dsa) of `packs` and its textures into a c0000 folder. A pack
    texture never replaces a different existing texture."""
    for source in sorted(packs.iterdir()):
        if not source.is_file():continue
        dest=folder/source.name
        if source.suffix=='.t3x':
            if dest.exists() and dest.read_bytes()!=source.read_bytes():raise ValueError(f'pack texture would change: {dest}')
            if not dest.exists():shutil.copy2(source,dest)
        elif source.name.startswith(('wp_a','we_','ar_')) and source.suffix=='.dsa':
            dest.write_bytes(source.read_bytes())


def build(game,base,out,tex3ds,prepared=None,body_out=None,motion_out=None):
    if (out/'assets').exists():raise ValueError('preserve existing bundle evidence; choose a fresh output')
    out.mkdir(parents=True,exist_ok=True)
    tables,_=scan_gameparam(game)
    (out/'source-rows.json').write_text(json.dumps(source_rows(tables),indent=2))
    (out/'facegen-source.json').write_text(json.dumps(source_contract(game),indent=2))
    tex=Tex3dsConverter(tex3ds,out/'texture-cache',4)
    # Existing source extractors own the admitted player attack identities.
    from .melee_equipment import extract
    motions=extract(game)['player_motions']
    clips=tuple(sorted({m['clip'] for m in motions if m['weapon'] in (103000,400000)} | {203201,203400,915100}))
    # The admission header keeps its runtime contract; the donor converts only clips that stay in c0000.
    if motion_out:motion_out.write_text(motion_header(clips))
    donor_clips=tuple(c for c in clips if not is_pack_clip(c))
    legacy={}
    for hair,preview in ((0,False),(1,False),(0,True),(1,True)):
        dest=(prepared or out)/f'conversion-{hair}-{int(preview)}'
        if not prepared:
            dest.mkdir()
            result=convert_player(game,tables,DEFAULT_PLAYER,dest,tex,get_profile('low'),anim_ids=donor_clips if not hair and not preview else (0,),hair=hair,preview_only=preview)
            (dest/'stats.json').write_text(json.dumps(result.stats,indent=2,default=str))
        stats=json.loads((dest/'stats.json').read_text())
        if stats['missing_animations']:raise ValueError('missing source class animation')
        legacy[hair,preview]=dest
    visibility=json.loads((legacy[0,False]/'c0000-visibility.json').read_text());groups=visibility['groups']
    if body_out:body_out.write_text(body_header(visibility))
    motion=(legacy[0,False]/'c0000.dsa').read_bytes()
    packs=out/'packs'
    convert_player_packs(game,tables,packs,tex,get_profile('low'),base_dsa=legacy[0,False]/'c0000.dsa')
    convert_weapon_rigs(game,packs,tex,get_profile('low'))
    armor=out/'armor'
    convert_armor_packs(game,tables,armor,tex,get_profile('low'),base_dsa=legacy[0,False]/'c0000.dsa')
    stage=out/'assets';shutil.copytree(base,stage)
    maps=list(stage.glob('maps/*/chars/c0000'))
    baselines={folder:(folder/'c0000.dsa').read_bytes() for folder in maps}
    report=[]
    def install(src,hair,face,preview):
        blob=(src/'c0000.dsa').read_bytes()
        if json.loads((src/'c0000-visibility.json').read_text())['groups']!=groups:raise ValueError('appearance visibility drift')
        filename=f'c0000_f{face}_h{hair}' if face else ('c0000_h1' if hair else 'c0000')
        folders=[stage/'ui/creator'/f'hair{hair}'] if preview else maps
        for folder in folders:
            folder.mkdir(parents=True,exist_ok=True)
            data=blob if preview else extend_player(baselines[folder],blob,motion)
            # Preview directories already select hair, retaining the legacy filename.
            name=f'c0000_f{face}_h0' if preview and face else 'c0000' if preview else filename
            (folder/(name+'.dsa')).write_bytes(data)
            if not preview:install_packs(folder,packs)
            install_packs(folder,armor)
            for texture in src.glob('*.t3x'):
                dest=folder/texture.name
                if dest.exists() and dest.read_bytes()!=texture.read_bytes():raise ValueError(f'unrelated texture changed: {dest}')
                if not dest.exists():shutil.copy2(texture,dest)
        report.append(dict(hair=hair,face=face,preview=preview,bytes=len(data)))
    for (hair,preview),src in legacy.items():install(src,hair,0,preview)
    for face in PRESETS:
        for hair,preview in ((0,False),(1,False),(0,True),(1,True)):
            dest=out/f'face-{face}-{hair}-{int(preview)}';dest.mkdir()
            result=convert_player(game,tables,DEFAULT_PLAYER,dest,tex,get_profile('low'),anim_ids=(0,) if preview else (),hair=hair,preview_only=preview,face=face)
            (dest/'stats.json').write_text(json.dumps(result.stats,indent=2,default=str))
            install(dest,hair,face,preview)
        print('face prepared',face,flush=True)
    (out/'resources.json').write_text(json.dumps(report,indent=2))
    rows=[]
    for f in sorted(stage.rglob('*')):
        if f.is_file():
            data=f.read_bytes();rows.append(dict(path=str(f.relative_to(stage)),bytes=len(data),sha256=hashlib.sha256(data).hexdigest(),sha1=hashlib.sha1(data).hexdigest()))
    digest=hashlib.sha1(''.join(r['path']+' '+r['sha1']+'\n' for r in rows).encode()).hexdigest()
    stage.rename(out/digest[:16]);(out/'asset-manifest.json').write_text(json.dumps(dict(dataset=digest[:16],base=str(base),files=rows),indent=2))
    print('bundle',digest[:16],flush=True)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('game','base','out','tex3ds'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--prepared',type=Path);p.add_argument('--body-out',type=Path);p.add_argument('--motion-out',type=Path)
    a=p.parse_args();build(a.game,a.base,a.out,a.tex3ds,a.prepared,a.body_out,a.motion_out)
if __name__=='__main__':main()

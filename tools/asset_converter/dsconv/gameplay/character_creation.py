"""Bounded original Knight creation resources; keeps unrelated gameplay payloads exact."""
from pathlib import Path
from .. import formats as F
from ..player_surface import SURFACE


def source_rows(tables):
    classes = {}
    for name, ident in (("warrior", 3000), ("knight", 3001), ("wanderer", 3002), ("thief", 3003), ("bandit", 3004),
                        ("hunter", 3005), ("deprived", 3009), ("sorcerer", 3006), ("pyromancer", 3007), ("cleric", 3008)):
        row = tables["CharaInitParam"].rows[ident]
        classes[name] = dict(row=ident, level=row['soulLv'],
            stats=[row[k] for k in ('baseVit','baseWil','baseEnd','baseStr','baseDex','baseDurability','baseMag','baseFai')],
            armor=[row[k] for k in ('equip_Helm','equip_Armer','equip_Gaunt','equip_Leg')],
            hands=[row[k] for k in ('equip_Wep_Right','equip_Wep_Left')],
            catalyst=row['equip_Subwep_Right'], spell=row['equip_Spell_01'],
            goods=[(row[f'item_{i:02}'],row[f'itemNum_{i:02}']) for i in range(1,11) if row[f'item_{i:02}']>0])
    warrior=classes['warrior']
    assert warrior==dict(row=3000,level=4,stats=[11,8,12,13,13,11,9,9],armor=[210000,211000,212000,213000],hands=[201000,1450000],catalyst=-1,spell=-1,goods=[(103,1),(117,1)])
    knight=classes['knight']
    assert knight['level']==5 and knight['stats']==[14,10,10,11,11,10,9,11]
    assert knight['armor']==[390000,391000,392000,393000] and knight['hands']==[202000,1452000]
    assert knight['goods']==[(103,1),(117,1)]
    assert classes['wanderer']==dict(row=3002,level=3,stats=[10,11,10,10,14,12,11,8],armor=[360000,361000,362000,363000],hands=[400000,1408000],catalyst=-1,spell=-1,goods=[(103,1),(117,1)])
    assert classes['thief']==dict(row=3003,level=5,stats=[9,11,9,9,15,10,12,11],armor=[300000,301000,302000,303000],hands=[103000,1404000],catalyst=-1,spell=-1,goods=[(2100,1),(103,1),(117,1)])
    # Caster classes (creation_source_tables.h, kPackArmor outfits; 900000 is the bare-head placeholder).
    assert classes['sorcerer']==dict(row=3006,level=3,stats=[8,15,8,9,11,8,15,8],armor=[220000,221000,222000,223000],hands=[100000,1403000],catalyst=1300000,spell=3000,goods=[(3000,1),(103,1),(117,1)])
    assert classes['pyromancer']==dict(row=3007,level=1,stats=[10,12,11,12,9,12,10,8],armor=[230000,231000,232000,233000],hands=[700000,1406000],catalyst=1330000,spell=4000,goods=[(4000,1),(103,1),(117,1)])
    assert classes['cleric']==dict(row=3008,level=2,stats=[11,11,9,12,8,11,8,14],armor=[900000,311000,312000,313000],hands=[801000,1400000],catalyst=1361000,spell=5000,goods=[(5000,1),(103,1),(117,1)])
    assert classes['bandit']==dict(row=3004,level=4,stats=[12,8,14,14,9,11,8,10],armor=[50000,51000,52000,53000],hands=[701000,1462000],catalyst=-1,spell=-1,goods=[(103,1),(117,1)])
    assert classes['hunter']==dict(row=3005,level=4,stats=[11,9,11,12,14,11,9,9],armor=[900000,241000,242000,243000],hands=[200000,1402000],catalyst=1200000,spell=-1,goods=[(103,1),(117,1)])
    assert classes['deprived']==dict(row=3009,level=6,stats=[11]*8,armor=[900000,901000,902000,903000],hands=[800000,1409000],catalyst=-1,spell=-1,goods=[(103,1),(117,1)])
    hunter=tables['CharaInitParam'].rows[3005]
    assert (hunter['equip_Arrow'],hunter['arrowNum'])==(2000000,30)
    gifts=[]
    for ident,goods,count,ring in ((2400,0,0,0),(2401,240,3,0),(2402,297,10,0),(2403,501,1,0),(2404,371,1,0),(2405,376,1,0),(2406,2100,1,0),(2407,0,0,111),(2408,0,0,137)):
        r=tables['CharaInitParam'].rows[ident]
        assert r['item_01']==goods and r['itemNum_01']==count
        assert r['equip_Accessory01']==ring
        gifts.append(dict(row=ident,goods=goods,count=count,ring=ring))
    return dict(classes=classes,gifts=gifts)


def appearance_geometry(base_bytes, converted_bytes):
    """Replace only the source assembled geometry, retaining every runtime animation/event/key.

    The selected hair must preserve the skeleton and body visibility groups; caller checks
    c0000-visibility.json against the original Knight contract before installing the result.
    """
    base=F.read_container(base_bytes,F.CHAR_MAGIC,F.CHAR_VERSION)
    extra=F.read_container(converted_bytes,F.CHAR_MAGIC,F.CHAR_VERSION)
    if base.section('BONE')!=extra.section('BONE'):
        raise ValueError('appearance changed the animation skeleton')
    tags=('INFO','TEXT','MATL','SBAT','VDAT')
    # Discover format tags from the existing character writer, never omit a geometry section.
    for tag in tags:
        if tag not in base.sections or tag not in extra.sections:raise ValueError(f'missing geometry {tag}')
    writer=F.ContainerWriter(F.CHAR_MAGIC,F.CHAR_VERSION)
    for tag in dict.fromkeys((*base.sections,*SURFACE)):
        source=extra if tag in SURFACE else base
        if tag in source.sections:writer.add_section(tag,*source.section(tag))
    return writer.build()


def main():
    import argparse, hashlib, json, shutil
    from ..player import convert_player, DEFAULT_PLAYER
    from ..gameparam import scan_gameparam
    from ..profiles import get_profile
    from ..textures import Tex3dsConverter
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--game-dir',type=Path,required=True);p.add_argument('--base-bundle',type=Path,required=True)
    p.add_argument('--out',type=Path,required=True);p.add_argument('--tex3ds',type=Path,required=True)
    args=p.parse_args()
    if args.out.exists():p.error('output must be a new directory; existing evidence is preserved')
    args.out.mkdir(parents=True)
    tables,_=scan_gameparam(args.game_dir)
    (args.out/'source-rows.json').write_text(json.dumps(source_rows(tables),indent=2))
    tex=Tex3dsConverter(args.tex3ds,args.out/'texture-cache',4)
    converted={}
    for hair,preview in ((0,False),(1,False),(0,True),(1,True)):
        dest=args.out/f'conversion-{hair}-{int(preview)}';dest.mkdir()
        result=convert_player(args.game_dir,tables,DEFAULT_PLAYER,dest,tex,get_profile('low'),anim_ids=(0,),hair=hair,preview_only=preview)
        (dest/'stats.json').write_text(json.dumps(result.stats,indent=2,default=str));converted[hair,preview]=dest
    zero=json.loads((converted[0,False]/'c0000-visibility.json').read_text())
    one=json.loads((converted[1,False]/'c0000-visibility.json').read_text())
    if zero['groups']!=one['groups']:raise ValueError('hair changes compiled body visibility predicates')
    stage=args.out/'assets';shutil.copytree(args.base_bundle,stage)
    for folder in sorted(stage.glob('maps/*/chars/c0000')):
        base=(folder/'c0000.dsa').read_bytes()
        # Ensure the baseline converter matches all accepted non-appearance geometry first.
        old=F.read_container(base,F.CHAR_MAGIC,F.CHAR_VERSION)
        normal=F.read_container((converted[0,False]/'c0000.dsa').read_bytes(),F.CHAR_MAGIC,F.CHAR_VERSION)
        for tag in ('INFO','BONE','TEXT','MATL','SBAT','VDAT'):
            if old.section(tag)!=normal.section(tag):raise ValueError(f'unrelated converter geometry changed: {tag}')
        (folder/'c0000_h1.dsa').write_bytes(appearance_geometry(base,(converted[1,False]/'c0000.dsa').read_bytes()))
        for texture in converted[1,False].glob('*.t3x'):
            dest=folder/texture.name
            if dest.exists():
                if dest.read_bytes()!=texture.read_bytes():raise ValueError('appearance would overwrite an existing texture')
            else:shutil.copy2(texture,dest)
    for hair in (0,1):
        dest=stage/'ui/creator'/f'hair{hair}';dest.mkdir(parents=True)
        for f in converted[hair,True].iterdir():
            if f.suffix in ('.dsa','.t3x'):shutil.copy2(f,dest/f.name)
    rows=[]
    for f in sorted(stage.rglob('*')):
        if f.is_file():
            data=f.read_bytes();rows.append(dict(path=str(f.relative_to(stage)),bytes=len(data),sha1=hashlib.sha1(data).hexdigest(),sha256=hashlib.sha256(data).hexdigest()))
    digest=hashlib.sha1(''.join(r['path']+' '+r['sha1']+'\n' for r in rows).encode()).hexdigest()
    stage.rename(args.out/digest[:16]);(args.out/'asset-manifest.json').write_text(json.dumps(dict(dataset=digest[:16],sha1=digest,base=args.base_bundle.name,files=rows),indent=2))
    print(digest[:16])

if __name__=='__main__':main()

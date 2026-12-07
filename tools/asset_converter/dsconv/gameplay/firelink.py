"""Source audit and bounded initial Firelink interactions; game text stays in local ODLG banks.

Uses the existing PARAMDEF/MSB/EMEVD/ESD parsers and dialogue encoding. The selected ESD states
are an explicit supported subset, not a general ESD interpreter. Run with --game-dir and --out.
"""
from __future__ import annotations
import argparse,json
from pathlib import Path
from .sources import Sources,fmg_tables
from . import event_data as E,dialogue_data as D,npc_data as N,item_data as I
from .oscar_dialogue import encode
from ..gameparam import scan_gameparam
from .. import coords

MAP='m10_02_00_00'
NPCS=((6270,102627,(27,31,33)),(6070,102607,(27,37)),(6060,102606,()))

def talk_placement(placements, talk_id):
    """ESD runs on the MSB talk owner, which need not be the visible actor."""
    owners=[p for p in placements if p['talk_id']==talk_id]
    if len(owners)!=1:
        raise ValueError(f't{talk_id}: expected one MSB talk owner, got {len(owners)}')
    return owners[0]

def extract(game_dir:Path,out:Path):
    from soulstruct.darksouls1r.maps import MSB
    src=Sources.open(game_dir)
    for p in ('param/GameParam/GameParam.parambnd.dcx','paramdef/paramdef.paramdefbnd.dcx'):src.path(p)
    tables,_=scan_gameparam(src.root);fmg,_=fmg_tables(src)
    msb=MSB.from_path(src.path(f'map/MapStudio/{MAP}.msb'))
    ev=E.load_script(src,f'event/{MAP}.emevd.dcx',MAP)
    asylum=E.load_script(src,'event/m18_01_00_00.emevd.dcx','m18_01_00_00')
    talks=D.load_talk_scripts(src,MAP);out.mkdir(parents=True,exist_ok=True)
    placements=N.character_placements(msb); npcs=[]
    for entity,tid,states in NPCS:
        placement=next(p for p in placements if p['entity']==entity)
        conversations=[]; branches=[]
        for sid in states:
            s=talks[tid].states[sid];call=next(c for c in s.enter if c.name=='TalkToPlayer')
            start=call.args['talk_param_id']; rows=D.conversation_rows(tables['TalkParam'].rows,start)
            if not rows:raise ValueError(f'missing TalkParam {start}')
            conversations.append({'state':sid,'talk_param':start,'exists':True,'rows':[
                {'row':r.row,'msg':{'id':r.msg_id},'voice_id':r.voice_id} for r in rows]})
            transition=next((x for x in s.transitions if x.condition=='HasTalkEnded() == 1'),None)
            commands=[] if transition is None else [c.to_dict() for c in talks[tid].states[transition.target].enter if c.name=='SetFlagState']
            branches.append({'state':sid,'talk_param':start,'on_complete_state':transition.target if transition else None,'on_complete':commands})
        if states:
            (out/f't{tid}.odlg').write_bytes(encode({'talk':{'conversations':conversations}},fmg['Conversation']))
        else:
            # Anastacia's initial silent interaction is source Event_text, not spoken dialogue.
            from .oscar_dialogue import HEADER,RECORD,fnv1a
            c=next(c for c in talks[tid].states[185].enter if c.name=='OpenGenericDialog')
            msg=c.args['text_id']; raw=fmg['Event_text'][msg].encode('utf8')
            body=RECORD.pack(185,0,msg,0,len(raw))+raw
            (out/f't{tid}.odlg').write_bytes(HEADER.pack(b'ODLG',1,1,len(body),fnv1a(body))+body)
            branches=[{'state':185,'event_text':msg,'on_enter':[c.to_dict() for c in talks[tid].states[185].enter if c.name=='SetFlagState']}]
        npcs.append({'placement':placement,'interaction':talk_placement(placements,tid),
                     'talk':tid,'branches':branches})
    points={int(r.entity_id):r for r in msb.regions if r.entity_id>0}
    arrival=points[1022100];spawn=next(x for x in msb.spawn_points if x.entity_id==1022960).spawn_point_region
    anchor=lambda r: {'position':list(map(float,coords.game_point_to_runtime(r.translate))), 'yaw':coords.game_yaw_to_runtime(r.rotate.y)}
    treasures=[]; skipped=[]
    for t in msb.treasures:
        part=t.treasure_part
        lots=[i for i in (t.item_lot_1,t.item_lot_2,t.item_lot_3,t.item_lot_4,t.item_lot_5) if i>0]
        if not part or t.is_hidden or not lots:continue
        # Quest-conditional crow/lift rewards and unopened chests are not free pickups.
        if t.is_in_chest or part.entity_id==1021300:
            skipped.append({'part':part.name,'lots':lots,'reason':'requires chest/quest event adapter'});continue
        rows=[]
        for lot in lots:
            for lid in I.lot_chain(tables,lot):
                r=I.read_lot(tables,lid); items=r.items()
                if len(items)!=1 or items[0].base_point<=0 or any(s.base_point>0 and s.item_id<=0 for s in r.slots) or r.flag<=0:
                    raise ValueError(f'treasure {lid}: nondeterministic/flagless lot needs explicit policy')
                rows.append(r.to_dict())
        treasures.append({'part':part.name,'entity':max(0,part.entity_id),**anchor(part),'lots':rows})
    bonfires=[c.to_dict() for c in ev.event(0).calls if c.name=='RegisterBonfire']
    exits=[c.to_dict() for c in asylum.event(11810000).calls]
    connections=[]
    for c in msb.connect_collisions:
        connections.append({'part':c.name,'map':list(c.connected_map_id),'collision':c.collision.name if c.collision else None})
    music=next(e for e in msb.sounds if e.entity_id==1023800 and e.sound_type==6)
    data={'music':{'entity':1023800,'sound':int(music.sound_id),'gate_event':11020001},'map':MAP,'arrival':{'region':1022100,**anchor(arrival)},'checkpoint':{'entity':1022960,**anchor(spawn)},'bonfires':bonfires,'npcs':npcs,'treasures':treasures,'unsupported_treasures':skipped,'connections':connections,'asylum_exit':exits,'sources':src.manifest()}
    # These HKX surfaces are triggers, not support floors. Keep the original MSB
    # identity separate from DSC geometry; no collision format change is needed.
    from soulstruct.darksouls1ptde.maps.parts import CollisionHitFilter
    triggers=(CollisionHitFilter.DeathCam,CollisionHitFilter.LethalFall,CollisionHitFilter.KillPlane)
    disable=ev.event(11020352)
    gate=next(c.args['flag'] for c in disable.calls if c.name=='FlagEnabled')
    disabled={c.args['collision'] for c in disable.calls if c.name=='DisableMapCollision'}
    data['fall_triggers']=[{'name':p.name,'hit_filter':int(p.hit_filter_id),
                           'disable_flag':gate if p.entity_id in disabled else 0}
                           for p in msb.collisions if p.hit_filter_id in triggers]
    (out/'firelink.json').write_text(json.dumps(data,indent=2)+'\n')
    return data

def write_header(data, path):
    # Only numeric source metadata in tracked code. FMG lines remain local ODLG assets.
    lines=['// Generated by dsconv.gameplay.firelink; do not hand edit.', '#pragma once',
           '#include <cstdint>', 'namespace ds::gameplay::firelink_source {',
           'struct Point { float x,y,z,yaw; };']
    lines.append(f'constexpr uint32_t kMusicSound={data["music"]["sound"]};')
    fmt=lambda v: f'{float(v):.8f}f'
    for key in ('arrival','checkpoint'):
        a=data[key];lines.append('constexpr Point k'+key.title()+' = {'+','.join(fmt(v) for v in a['position']+[a['yaw']])+'};')
    lines+=['struct Npc { uint32_t entity,talk,idle; Point point,interaction; const char* name; };','constexpr Npc kNpcs[] = {']
    for n,name in zip(data['npcs'],('Crestfallen Warrior','Petrus of Thorolund','Anastacia of Astora')):
        p=n['placement'];vals=','.join(fmt(v) for v in p['position_runtime']+[p['yaw_runtime_rad']])
        owner=n['interaction'];anchor=','.join(fmt(v) for v in owner['position_runtime']+[owner['yaw_runtime_rad']])
        lines.append('{%d,%d,%d,{%s},{%s},"%s"},'%(p['entity'],n['talk'],p['default_animation'] or 0,vals,anchor,name))
    lines+=['};','struct Treasure { const char* part; Point point; uint32_t lot,flag,item,count; uint8_t category; };','constexpr Treasure kTreasures[] = {']
    for t in data['treasures']:
        for lot in t['lots']:
            slot=next(x for x in lot['slots'] if x['item']);vals=','.join(fmt(v) for v in t['position']+[t['yaw']])
            category=('weapon','protector','accessory','goods').index(slot['category'])
            lines.append('{"%s",{%s},%d,%d,%d,%d,%d},'%(t['part'],vals,lot['lot'],lot['get_item_flag'],slot['item'],slot['count'],category))
    lines+=['};','struct Connection { const char* collision; uint32_t map; bool supported; };','constexpr Connection kConnections[] = {']
    for c in data['connections']:
        a,b,*_=c['map'];lines.append('{"%s",%d,false},'%(c['collision'],a*100+b))
    lines+=['};','struct FallPart { const char* name; uint8_t hit_filter; uint32_t disable_flag; };',
            'constexpr FallPart kFallParts[] = {']
    for part in data['fall_triggers']:
        lines.append('{"%s",%d,%d},'%(part['name'],part['hit_filter'],part['disable_flag']))
    lines+=['};','} // namespace ds::gameplay::firelink_source','']
    path.parent.mkdir(parents=True,exist_ok=True);path.write_text('\n'.join(lines))

def combined_dialogue(out):
    # Namespace local state keys by NPC slot, retaining original state in metadata/logs.
    from .oscar_dialogue import HEADER,RECORD,fnv1a,MAX_RECORDS
    body=bytearray();count=0
    for index,(_,tid,_) in enumerate(NPCS):
        data=(out/f't{tid}.odlg').read_bytes();_,_,num,size,_=HEADER.unpack_from(data);at=HEADER.size
        for _ in range(num):
            state,row,msg,voice,n=RECORD.unpack_from(data,at);at+=RECORD.size
            body+=RECORD.pack(index*256+state,row,msg,voice,n)+data[at:at+n];at+=n;count+=1
        if at!=len(data):raise ValueError('dialogue length mismatch')
    if count>MAX_RECORDS:raise ValueError('initial Firelink dialogue exceeds existing bank capacity')
    (out/'firelink.odlg').write_bytes(HEADER.pack(b'ODLG',1,count,len(body),fnv1a(body))+body)

def convert_assets(game_dir: Path,map_dir: Path,asylum_map: Path,cache: Path,tex3ds: Path,data: dict):
    import shutil
    from .. import player as P,character as C,textures as T,sound as SD,formats as F,npc_appearance as NA
    from ..profiles import PROFILES
    from ..validate import validate_character_bytes,validate_sound_bytes,validate_ambience_bytes
    from ..lighting_converter import convert_map as convert_lighting
    from ..music import build_music
    from ..dialogue_voice import build_voices
    from soulstruct.darksouls1r.maps import MSB
    root=game_dir.resolve();tables,_=scan_gameparam(root)
    converter=T.Tex3dsConverter(tex3ds,cache/'textures',4);reports=[]
    if not (asylum_map/'chars/c0000/c0000.dsa').is_file():raise ValueError('accepted Knight asset required')
    shutil.copytree(asylum_map/'chars/c0000',map_dir/'chars/c0000',dirs_exist_ok=True)
    for n in data['npcs']:
        p=n['placement'];entity=p['entity'];model=f'n{entity}' if p['model']=='c0000' else p['model']
        binders=None;hidden=set();equipment={}
        if p['model']=='c0000':
            armor,weapons=P.resolve_equipment(tables,('class',entity))
            # Reinforcement suffix has no separate FLVER (same EquipModelId as base).
            armor=tuple(a if a in tables['EquipParamProtector'].rows else a-a%100 for a in armor)
            names,hidden,armor_report=P.armor_parts(tables['EquipParamProtector'].rows,armor,root/'parts')
            held,weapon_report=P.weapon_parts(tables['EquipParamWeapon'].rows,weapons,root/'parts')
            hair=NA.hair_part(tables,entity,root/'parts')
            names.append(hair['part'])
            binders=P.load_player_binders(root/'chr',root/'parts',names,held);binders.game_root=root
            hair['textures']=NA.bind_hair_colour(binders,hair)
            binders.part_local_rotations={q['part']:((1,0,0),(0,-1,0),(0,0,-1)) for q in weapon_report
                if q['bone']=='L_Weapon' and tables['EquipParamWeapon'].rows[q['weapon']-q['weapon']%100]['weaponCategory']==12}
            equipment={'armor':armor_report,'weapons':weapon_report,'hair':hair,
                       'face':'existing base male FaceGen, NPC-specific morph not reconstructed'}
        clips=(p['default_animation'] or 0,)
        instance=(p['msb_part'],p['position_runtime'],p['yaw_runtime_rad'],(0xffffffff,)*4,entity,0xffffffff)
        target=map_dir/'chars'/model
        result=C.convert_character(root/'chr',model,[instance],target,converter,PROFILES['low'],clips,
                                  binders=binders,hidden_parts=hidden,min_texture_px=64)
        validation=validate_character_bytes((target/f'{model}.dsa').read_bytes(),target)
        if validation['errors']:raise ValueError(validation)
        reports.append({'entity':entity,'model':model,'validation':validation,'equipment':equipment,'stats':result.stats})
    lighting=convert_lighting(root,MAP,map_dir,map_dir/'scene.dsm',map_dir/'collision.dsc')
    tae=set()
    for path in sorted(list((map_dir/'chars').glob('*/*.dsa'))+list((map_dir/'objs').glob('*/*.dsa'))):
        tae|=SD.tae_sounds_of(path.read_bytes())
    # Include all source material variants found in the converted map and Knight armor material.
    collision=F.read_collision((map_dir/'collision.dsc').read_bytes())
    floors={SD.floor_material(row[3]) for row in collision.section('CTRI',F.COLL_TRIANGLE)}
    armor=P.resolve_equipment(tables,P.DEFAULT_PLAYER)[0]
    body=next(a for a in armor if tables['EquipParamProtector'].rows[a]['equipModelCategory']==2)
    armor_material=int(tables['EquipParamProtector'].rows[body]['defenseMaterial'])
    sound=SD.build_sound_bank(root/'sound',['frpg_m10','frpg_c2750','frpg_c0000','frpg_main'],tae,floors,armor_material,
                              map_dir/'sounds.dsb',cache/'sound')
    if validate_sound_bytes((map_dir/'sounds.dsb').read_bytes())['errors']:raise ValueError('sound validation failed')
    msb=MSB.from_path(root/f'map/MapStudio/{MAP}.msb')
    music=build_music(msb,root/'sound',['frpg_sm10','frpg_m10','frpg_main'],map_dir/'map_music.dsb',cache/'sound',1023800)
    if validate_ambience_bytes((map_dir/'map_music.dsb').read_bytes())['errors']:raise ValueError('music validation failed')
    # combined_dialogue is generated before conversion; keep all speech out of the resident SFX bank.
    dialogue=map_dir/'firelink.odlg'
    voices=build_voices(dialogue,root/'sound',['frpg_sm10'],map_dir/'dialogue_voice.dsb',cache/'sound')
    if validate_ambience_bytes((map_dir/'dialogue_voice.dsb').read_bytes())['errors']:raise ValueError('voice validation failed')
    report={'npcs':reports,'lighting':lighting,'sound':sound,'music':music,'voices':voices}
    (map_dir/'firelink_assets.json').write_text(json.dumps(report,indent=2,default=str)+'\n')
    return report

def main():
    p=argparse.ArgumentParser();p.add_argument('--game-dir',type=Path,required=True);p.add_argument('--out',type=Path,required=True)
    p.add_argument('--header',type=Path)
    p.add_argument('--map-dir',type=Path);p.add_argument('--asylum-map',type=Path)
    p.add_argument('--cache',type=Path);p.add_argument('--tex3ds',type=Path)
    a=p.parse_args();d=extract(a.game_dir,a.out);combined_dialogue(a.out)
    if a.header:write_header(d,a.header)
    if a.map_dir:
        if not all((a.asylum_map,a.cache,a.tex3ds)):p.error("asset conversion requires --asylum-map --cache --tex3ds")
        import shutil
        shutil.copy2(a.out/"firelink.odlg",a.map_dir/"firelink.odlg")
        convert_assets(a.game_dir,a.map_dir,a.asylum_map,a.cache,a.tex3ds,d)
    print(f"Firelink: {len(d['npcs'])} initial NPCs, {len(d['treasures'])} ordinary treasures, {len(d['connections'])} connections")
if __name__=='__main__':main()

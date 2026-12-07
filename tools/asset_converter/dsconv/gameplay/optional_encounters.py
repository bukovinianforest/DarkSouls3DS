"""Source-bound optional encounters. No modified Lua, fabricated stats or new save format."""
from pathlib import Path
import argparse, json
from . import burg_encounters as B, item_data as I, event_data as E, npc_data as N
from .sources import Sources
from ..gameparam import scan_gameparam
from .leveling import f32


def oscar_source(src, tables):
    from soulstruct.darksouls1r.maps import MSB
    from .leveling import graph
    msb=MSB.from_path(src.path('map/MapStudio/m18_01_00_00.msb'))
    actor=next(p for p in N.character_placements(msb) if p['entity']==6024)
    if (actor['msb_part'],actor['model'],actor['npc_param'],actor['think_param'],actor['chara_init'])!=('c0000_0003','c0000',6021,6020,6021):
        raise ValueError('Hollow Oscar source identity changed')
    npc=tables['NpcParam'].rows[6021];init=tables['CharaInitParam'].rows[6021]
    event=E.load_script(src,'event/m18_01_00_00.emevd.dcx','m18_01_00_00')
    for eid,name,field,value in ((11810531,'EnableFlag','flag',1061),(11810532,'EnableFlag','flag',1062)):
        calls=event.resolved(event.instance(eid,0))
        if not any(c.name==name and c.args.get(field)==value for c in calls):raise ValueError('Oscar event binding changed')
    equipment={k:int(init[k]) for k in ('equip_Wep_Right','equip_Wep_Left','equip_Helm','equip_Armer','equip_Gaunt','equip_Leg')}
    gaps=[]
    for slot,ident in equipment.items():
        kind='Weapon' if slot.startswith('equip_Wep') else 'Protector'
        base=tables['EquipParam'+kind].rows[ident-ident%100]
        rid=base['reinforceTypeId']+ident%100
        if rid not in tables['ReinforceParam'+kind].rows:gaps.append(dict(slot=slot,item=ident,table='ReinforceParam'+kind,row=rid))
    return dict(placement=actor,equipment=equipment,init=dict(init),hp=int(graph(tables['CalcCorrectGraph'].rows[100],init['baseVit'])),
                souls=npc['getSoul'],lot=I.read_lot(tables,npc['itemLotId_1']).to_dict(),
                missing_reinforcement=gaps,status='combat executor pending; missing native reinforcement lookup semantics must not be guessed')


def extract(game: Path, out: Path) -> dict:
    d=B.extract(game,out,parts=('c2792_0000',),treasure_parts=('o0500_0013',),
                source_goals={'c2792':(279000,)})
    src=Sources.open(game);tables,_=scan_gameparam(game)
    events=E.load_script(src,'event/m10_01_00_00.emevd.dcx','m10_01_00_00')
    inst=events.instance(11010860,1)
    calls=events.resolved(inst)
    if inst.args!={'character':1010350,'left':1,'item_lot':27900000}:
        raise ValueError('Black Knight event binding changed')
    if not any(c.name=='AwardItemLot' and c.args['item_lot']==27900000 for c in calls):
        raise ValueError('missing source death reward')
    a=d['actors'][0];npc=tables['NpcParam'].rows[a['npc_param']]
    effects=[tables['SpEffectParam'].rows[npc[f'spEffectID{i}']] for i in range(8) if npc[f'spEffectID{i}']>0]
    a['base_hp']=a['hp'];hp=float(a['hp'])
    for effect in effects:hp=f32(hp*effect['maxHpRate'])
    a['hp']=int(hp)
    # The source effects use power rates for NPC attacks. Keep channel mapping explicit.
    rates=[__import__('math').prod(e[k] for e in effects) for k in
           ('physicsAttackPowerRate','magicAttackPowerRate','fireAttackPowerRate','thunderAttackPowerRate','staminaAttackRate')]
    for attack in d['attacks']:
        if not 279000<=attack['id']<=279099:continue
        for k,r in zip(('physical','magic','fire','lightning','stamina'),rates):attack[k]*=r
    a['lots']=[]
    for lotid in (27900000,27900001):
        lot=I.read_lot(tables,lotid)
        if not lot:raise ValueError('source BK reward chain missing')
        a['lots'].append(lot.to_dict())
    a['defeat_flag']=11010861
    a['spawn_policy']='ordinary MSB placement, suppressed by source event11010860 slot1 flag11010861'
    a['status']='source audited; runtime acceptance pending'
    d['source_effects']={str(npc[f'spEffectID{i}']):dict(tables['SpEffectParam'].rows[npc[f'spEffectID{i}']]) for i in range(8) if npc[f'spEffectID{i}']>0}
    d['sources']+=src.manifest()
    d['oscar']=oscar_source(src,tables)
    d['sources']+=src.manifest()
    # Ignore the common converter's unrelated firebomb row; its source table remains unchanged.
    d['attacks']=[r for r in d['attacks'] if 279000<=r['id']<=279099]
    (out/'optional-encounters.json').write_text(json.dumps(d,indent=2,default=lambda v:v.hex() if isinstance(v,bytes) else str(v))+'\n')
    return d


def header(d):
    result=B.header(d,namespace='optional_encounter')
    # Oscar uses the same persistent ground-loot representation as other NPCs.
    # Keep him out of kNpcs until the humanoid executor is verified; no Hollow fallback.
    slot=d['oscar']['lot']['slots'][0];lot=d['oscar']['lot']
    at=result.index('};',result.index('constexpr asylum_source::EnemyLootSlot kLootSlots[]='))
    first=sum(len(l['slots']) for a in d['actors'] for l in a['lots'])
    result=result[:at]+f'{{asylum_source::LootCategory::Weapon,{slot["item"]},{slot["count"]},{slot["base_point"]},0}},\n'+result[at:]
    at=result.index('};',result.index('constexpr asylum_source::EnemyLootRow kLootRows[]='))
    result=result[:at]+f'{{6024u,{lot["lot"]},{lot["get_item_flag"]},{first},1}},\n'+result[at:]
    return result.replace('} // namespace ds::gameplay::optional_encounter',
        'constexpr uint32_t kBlackKnight=1010350,kBlackKnightDefeated=11010861;\n'
        'constexpr float kBlackKnightHome[3]={'+','.join(f'{float(x):.9f}f' for x in d['actors'][0]['position_runtime'])+'};\n'
        'constexpr uint32_t kHollowOscar=6024,kOscarHollow=1061,kOscarDefeated=1062,kOscarDeathEvent=11810532;\n'
        f'constexpr uint32_t kOscarSouls={d["oscar"]["souls"]},kOscarHp={d["oscar"]["hp"]},kCrestShield={slot["item"]};\n'
        'constexpr float kOscarHome[3]={'+','.join(f'{float(x):.9f}f' for x in d['oscar']['placement']['position_runtime'])+'};\n'
        '} // namespace ds::gameplay::optional_encounter')


def main():
    p=argparse.ArgumentParser();p.add_argument('--game-dir',type=Path,required=True);p.add_argument('--out',type=Path,required=True)
    p.add_argument('--header',type=Path,required=True);p.add_argument('--map-dir',type=Path);p.add_argument('--cache',type=Path);p.add_argument('--tex3ds',type=Path)
    a=p.parse_args();d=extract(a.game_dir,a.out);a.header.write_text(header(d))
    if a.map_dir:
        if not(a.cache and a.tex3ds):p.error('conversion requires cache and tex3ds')
        report=B.convert_assets(a.game_dir,a.map_dir,a.cache,a.tex3ds,d,models=('c2792',))
        (a.out/'optional-conversion.json').write_text(json.dumps(report,indent=2,default=str)+'\n')
if __name__=='__main__':main()

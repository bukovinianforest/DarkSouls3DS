"""Pinned t101623 shop/dialogue profile; local ODLG shards retain the64-record cap."""
from pathlib import Path
import argparse
import hashlib
import json
from . import dialogue_data as D, npc_data as N
from .sources import Sources, fmg_tables
from .oscar_dialogue import encode, HEADER, RECORD, fnv1a
from ..gameparam import scan_gameparam

MAP = 'm10_01_00_00'
ESP_SHA256 = '8989951c8260cbddd069ff4a0542d3860ab4fb3bbe4ff9569d67278fbf0f3bee'


def rules(script, state, targets=None):
    result=[]
    for t in script.states[state].transitions:
        if targets is not None and t.target not in targets:
            continue
        if len(t.flags)>3 or any(value not in (0,1) for _,value in t.flags):
            raise ValueError('unsupported merchant flag predicate')
        result.append(dict(state=t.target,flags=t.flags))
    return result


def completion(script, state):
    target=next(t.target for t in script.states[state].transitions if t.condition=='HasTalkEnded() == 1')
    writes=[];seen=set()
    while target not in (6,19,39):
        if target in seen:raise ValueError('merchant completion cycle')
        seen.add(target)
        s=script.states[target]
        for c in s.enter:
            if c.name=='SetFlagState':writes.append((c.args['flag'],c.args['state']))
            elif c.name not in ('DebugEvent','ClearTalkActionState','ClearTalkDisabledState','RemoveMyAggro'):
                raise ValueError(f'unhandled merchant completion command {c.name}')
        if len(s.transitions)!=1 or s.transitions[0].condition!='always':
            raise ValueError('unhandled merchant completion branch')
        target=s.transitions[0].target
    if len(writes)>2:raise ValueError('merchant completion flag capacity')
    return dict(state=state,close=target!=6,flags=writes)


def extract(game: Path,out: Path):
    from soulstruct.darksouls1r.maps import MSB
    src=Sources.open(game)
    msb=MSB.from_path(src.path(f'map/MapStudio/{MAP}.msb'))
    actor=next(p for p in N.character_placements(msb) if p['entity']==6230)
    if (actor['msb_part'],actor['model'],actor['talk_id'],actor['default_animation'],actor['damage_animation']) != ('c2510_0000','c2510',101623,9000,None):
        raise ValueError('male merchant placement/standby changed')
    script=D.load_talk_scripts(src,MAP)[101623]
    if hashlib.sha256(script.esp.encode()).hexdigest()!=ESP_SHA256:
        raise ValueError('t101623 program changed; review guards/order before exporting')
    shop=next(c for c in script.states[4].enter if c.name=='OpenRegularShop')
    if shop.args!={'_0':1100,'_1':1199}:raise ValueError('male shop range changed')
    tables,_=scan_gameparam(src.root)
    for path in ('param/GameParam/GameParam.parambnd.dcx','paramdef/paramdef.paramdefbnd.dcx'):src.path(path)
    stock=[]
    for row,r in sorted(tables['ShopLineupParam'].rows.items()):
        if not 1100<=row<=1199:continue
        if r['shopType']!=0 or r['mtrlId']!=-1 or r['qwcId']!=-1 or r['equipType'] not in (0,1,3):
            raise ValueError('unsupported merchant shop condition')
        if not -1<=r['sellQuantity']<=8 or not 0<=r['value']<=0xffffffff:
            raise ValueError('merchant stock ledger/price bounds')
        maximum=tables['EquipParamGoods'].rows[r['equipId']]['maxNum'] if r['equipType']==3 else 0xffffffff
        if not 0<maximum<=0xffffffff:raise ValueError('merchant stack bound')
        stock.append(dict(row=row,item=r['equipId'],category=r['equipType'],price=r['value'],
                          quantity=r['sellQuantity'],flag=max(0,r['eventFlag']),maximum=maximum))
    fmg,_=fmg_tables(src);out.mkdir(parents=True,exist_ok=True)
    conversations=[]
    for sid,s in script.states.items():
        for c in s.enter:
            if c.name!='TalkToPlayer':continue
            rows=D.conversation_rows(tables['TalkParam'].rows,c.args['talk_param_id'])
            conversations.append(dict(state=sid,talk_param=c.args['talk_param_id'],exists=True,
                rows=[dict(row=r.row,msg=dict(id=r.msg_id),voice_id=r.voice_id) for r in rows]))
    # Whole conversations stay in one shard. Only the current shard occupies the
    # existing fixed OscarDialogueBank; no global text-capacity increase.
    groups=[[]];count=0;banks=[]
    for conv in conversations:
        if count+len(conv['rows'])>64:groups.append([]);count=0
        groups[-1].append(conv);count+=len(conv['rows'])
        banks.append(dict(state=conv['state'],bank=len(groups)-1,lines=len(conv['rows'])))
    for bank,group in enumerate(groups):
        (out/f'merchant-talk-{bank}.odlg').write_bytes(encode({'talk':{'conversations':group}},fmg['Conversation']))
    body=bytearray()
    for index,item in enumerate(stock):
        table={0:'Weapon_name',1:'Armor_name',3:'Item_name'}[item['category']]
        text=fmg[table][item['item']].encode('ascii')
        if not 0<len(text)<=512:raise ValueError('merchant item label length')
        body+=RECORD.pack(1000,index,item['item'],0,len(text))+text
    if not 0<len(stock)<=64:raise ValueError('merchant item ODLG capacity')
    (out/'merchant-items.odlg').write_bytes(HEADER.pack(b'ODLG',1,len(stock),len(body),fnv1a(body))+body)
    data=dict(schema=1,actor=actor,shop=stock,program_sha256=ESP_SHA256,
        greeting=rules(script,19,{38,43,41,15,29}),talk=rules(script,34),
        paid_leave=rules(script,45),unpaid_leave=rules(script,46),
        endings=[completion(script,c['state']) for c in conversations],talk_banks=banks,
        source_manifest=src.manifest(),runtime_admitted=False,
        equipment_quantity_policy='Retained port ownership bound; UI buys one equipment unit per confirm')
    (out/'male-merchant.json').write_text(json.dumps(data,indent=2)+'\n')
    return data


def header(data):
    text='// Generated by dsconv.gameplay.male_merchant. Numeric source profile only.\n#pragma once\n#include "merchant_profile.h"\n#include "world_maps.h"\nnamespace ds::gameplay::male_merchant_source {\n'
    text+='constexpr MerchantShopItem kShop[]={\n'
    for r in data['shop']:
        text+='{%d,%d,%d,%d,%d,%d},\n'%tuple(r[k] for k in ('row','item','price','flag','quantity','category'))
    text+='};\nconstexpr uint32_t kMaximumOwned[]={'+','.join(str(r['maximum'])+'u' for r in data['shop'])+'};\n'
    def flags(rows):return '{'+','.join('{%d,%s}'%(f,'true' if v else 'false') for f,v in rows)+'}'
    names=('greeting','talk','paid_leave','unpaid_leave')
    for name in names:
        text+=f'constexpr MerchantDialogueRule k_{name}[]={{\n'
        for r in data[name]:text+='{%d,%s},\n'%(r['state'],flags(r['flags']))
        text+='};\n'
    text+='constexpr MerchantDialogueEnd kEndings[]={\n'
    for r in data['endings']:text+='{%d,%s,%s},\n'%(r['state'],'true' if r['close'] else 'false',flags(r['flags']))
    text+='};\nstruct TalkBank {uint16_t state;uint8_t bank,lines;};\nconstexpr TalkBank kTalkBanks[]={\n'
    for r in data['talk_banks']:text+='{%d,%d,%d},\n'%(r['state'],r['bank'],r['lines'])
    text+='};\n'
    text+='constexpr MerchantTextAsset kTextAssets[]={\n'
    for r in data['talk_banks']:text+='{%d,"merchant-talk-%d.odlg"},\n'%(r['state'],r['bank'])
    text+='{1000,"merchant-items.odlg"}};\n'
    a=data['actor'];text+='constexpr float kPosition[3]={'+','.join(f'{v:.9f}f' for v in a['position_runtime'])+'};\n'
    text+=f"constexpr float kYaw={a['yaw_runtime_rad']:.9f}f;\n"
    text+='constexpr MerchantProfile kProfile={world_maps::Burg,6230,1401,1402,"Undead Merchant",kShop,'+str(len(data['shop']))+',kMaximumOwned,\n'
    text+=','.join('k_'+n for n in names)+','+','.join(str(len(data[n])) for n in names)+',kEndings,'+str(len(data['endings']))+',kTextAssets,'+str(len(data['talk_banks'])+1)+',&talk_geometry_source::kMale};\n}\n'
    return text


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--game-dir',type=Path,required=True);p.add_argument('--out',type=Path,required=True)
    p.add_argument('--header',type=Path,required=True);a=p.parse_args()
    data=extract(a.game_dir,a.out);a.header.write_text(header(data))
    print('Male merchant:',len(data['shop']),'shop rows,',len(data['endings']),'dialogue states; runtime not admitted')


if __name__=='__main__':main()

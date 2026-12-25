"""Firelink aqueduct encounters and Undead Female Merchant, from local DSR data.

Shares the existing encounter converter; no geometry, collision or AI bytecode changes.
Dialogue and item names stay in the local ODLG, never in the generated source table.
"""
from pathlib import Path
import argparse
import json
from . import burg_encounters as B, npc_data as N, dialogue_data as D
from .sources import Sources, fmg_tables
from .oscar_dialogue import encode
from ..gameparam import scan_gameparam

MAP = 'm10_02_00_00'
PARTS = ('c2540_0000', 'c2540_0001', 'c2540_0003', 'c2540_0006',
         'c2540_0007', 'c2550_0000', 'c1201_0002')


def extract(game: Path, out: Path) -> dict:
    from soulstruct.darksouls1r.maps import MSB
    src = Sources.open(game)
    data = B.extract(game, out, map_id=MAP, parts=PARTS, treasure_parts=(),
                     source_goals={'c2540': (254000, 254001, 254002),
                                   'c2550': (255001,), 'c1201': (120100,)})
    data['excluded'] = ['Conditional quest actors and subsequent maps; the graveyard skeletons are in encounters.dse (dsconv.gameplay.people)']
    msb = MSB.from_path(src.path(f'map/MapStudio/{MAP}.msb'))
    merchant = next(p for p in N.character_placements(msb) if p['entity'] == 6240)
    tables, _ = scan_gameparam(src.root)
    talks = D.load_talk_scripts(src, MAP)
    script = talks[merchant['talk_id']]
    shop = next(c for c in script.states[3].enter if c.name == 'OpenRegularShop')
    lo, hi = shop.args['_0'], shop.args['_1']
    if (lo, hi) != (1200, 1299):
        raise ValueError('merchant shop binding changed; re-audit ESD')
    stock = []
    for row, r in sorted(tables['ShopLineupParam'].rows.items()):
        if not lo <= row <= hi:
            continue
        if r['shopType'] != 0 or r['mtrlId'] != -1 or r['qwcId'] != -1 or r['equipType'] not in (0, 3):
            raise ValueError(f'unsupported source shop conditions at {row}')
        stock.append(dict(row=row, item=r['equipId'], category=r['equipType'], price=r['value'],
                          quantity=r['sellQuantity'], flag=max(0, r['eventFlag'])))
    fmg, _ = fmg_tables(src)
    write_merchant_dialogue(tables,script,fmg,stock,out)
    data['merchant'] = merchant
    data['shop'] = stock
    data['merchant_sources'] = src.manifest()
    (out / 'firelink-encounters.json').write_text(json.dumps(data, indent=2) + '\n')
    return data


def write_merchant_dialogue(tables, script, fmg, stock, out: Path):
    # Source states: initial/repeat/Talk and current male first-meeting farewell cycle.
    # Goods maxNum is source99 for every already exported merchant good.
    for item in stock:
        if item['category']==3 and tables['EquipParamGoods'].rows[item['item']]['maxNum']!=99:
            raise ValueError('merchant goods stack cap changed; re-audit runtime contract')
    conversations = []
    # Initial greeting/repeat/Talk branches only; later quest lines stay unsupported.
    for sid in (14, 27, 52, 39, 40, 43, 44, 45):
        state = script.states[sid]
        call = next(c for c in state.enter if c.name == 'TalkToPlayer')
        rows = D.conversation_rows(tables['TalkParam'].rows, call.args['talk_param_id'])
        conversations.append({'state': sid, 'talk_param': call.args['talk_param_id'], 'exists': True, 'rows': [
            {'row': r.row, 'msg': {'id': r.msg_id}, 'voice_id': r.voice_id} for r in rows]})
    raw = encode({'talk': {'conversations': conversations}}, fmg['Conversation'])
    # Append read-only item labels under a separate ODLG state; voices remain zero.
    from .oscar_dialogue import HEADER, RECORD, fnv1a
    _, _, count, _, _ = HEADER.unpack_from(raw)
    if count + len(stock) > 64:
        raise ValueError('merchant exceeds existing ODLG capacity')
    body = bytearray(raw[HEADER.size:])
    for index, item in enumerate(stock):
        text = fmg['Item_name' if item['category'] == 3 else 'Weapon_name'][item['item']].encode('utf8')
        body += RECORD.pack(1000, index, item['item'], 0, len(text)) + text
    (out / 'merchant.odlg').write_bytes(HEADER.pack(b'ODLG', 1, count + len(stock), len(body), fnv1a(body)) + body)

def header(data: dict) -> str:
    result = B.header(data, namespace='firelink_encounter')
    m = data['merchant']
    values = ','.join(f'{float(v):.9f}f' for v in m['position_runtime'] + [m['yaw_runtime_rad']])
    extra = 'struct Merchant { uint32_t entity; float x,y,z,yaw; };\n'
    extra += f'constexpr Merchant kMerchant={{6240,{values}}};\n'
    extra += 'struct ShopItem { uint32_t row,item,price,flag; int16_t quantity; uint8_t category; };\nconstexpr ShopItem kShop[]={\n'
    for i in data['shop']:
        extra += '{%d,%d,%d,%d,%d,%d},\n' % tuple(i[k] for k in ('row','item','price','flag','quantity','category'))
    extra += '};\n'
    return result.replace('} // namespace ds::gameplay::firelink_encounter', extra + '} // namespace ds::gameplay::firelink_encounter')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--game-dir', type=Path, required=True)
    p.add_argument('--out', type=Path, required=True)
    p.add_argument('--header', type=Path, required=True)
    a = p.parse_args()
    data = extract(a.game_dir, a.out)
    a.header.write_text(header(data))
    print(f"Firelink source: {len(data['actors'])} enemies, merchant6240, {len(data['shop'])} shop rows")


if __name__ == '__main__':
    main()

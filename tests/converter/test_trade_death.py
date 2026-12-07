from pathlib import Path
from dsconv import formats as F
from dsconv.dialogue_voice import voice_ids,resolve_voices
from dsconv.gameparam import scan_gameparam
from dsconv.gameplay.sources import Sources,fmg_tables
from dsconv.gameplay.dialogue_data import load_talk_scripts
from dsconv.gameplay.firelink_encounters import write_merchant_dialogue
from dsconv.ui.drb import load
from dsconv.sound import read_fev,read_fsb4

def test_source_merchant_and_death_bindings(game_dir,tmp_path):
    tables,_=scan_gameparam(game_dir)
    src=Sources.open(game_dir);script=load_talk_scripts(src,'m10_02_00_00')[102624]
    stock=[dict(row=i,item=r['equipId'],category=r['equipType'],price=r['value'],quantity=r['sellQuantity'],flag=max(0,r['eventFlag']))
           for i,r in sorted(tables['ShopLineupParam'].rows.items()) if 1200<=i<=1299]
    assert len(stock)==21
    fmg,_=fmg_tables(src);write_merchant_dialogue(tables,script,fmg,stock,tmp_path)
    ids=voice_ids((tmp_path/'merchant.odlg').read_bytes())
    rows,_=resolve_voices(game_dir/'sound',['frpg_sm10'],ids)
    assert len(rows)==len(ids) and 34000300 in ids and 34000320 in ids
    assert all(r[2].name.startswith('v034') for r in rows)
    d=load(game_dir/'menu/menu.drb')
    sprite=d.dialog('F23_YouDied').object('main_text_youdied').shape
    assert d.texture_name(sprite.texture)=='Menu14' and sprite.tex==(-1,496,1023,596)
    assert d.dialog('F23_RingRevived').object('main_text_revive').shape.type=='Sprite'
    project=read_fev((game_dir/'sound/frpg_main.fev').read_bytes())
    event=project.events['s000007800'];definition=project.defs[event.defs[0]]
    assert definition[0]=='dead' and len(definition[1])==1
    sample=read_fsb4((game_dir/'sound/frpg_main.fsb').read_bytes())[definition[1][0].index]
    assert sample.name=='dead.wav' and sample.channels==1 and sample.length==168192 and sample.freq==44100

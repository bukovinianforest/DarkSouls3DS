"""Local DSR identities, effects and reward routing; no distributed game resources."""
from pathlib import Path
from dsconv.gameplay.optional_encounters import extract, header


def test_crest_shield_equipment_binding(game_dir):
    from dsconv.gameparam import scan_gameparam
    from dsconv.player import PLAYER_EQUIPMENT, HUMAN_DISPLAY_BIT, HOLLOW_DISPLAY_BIT, weapon_parts
    tables, _ = scan_gameparam(game_dir)
    row = tables['EquipParamWeapon'].rows[1456000]
    assert row['equipModelId'] == 1535 and row['weaponCategory'] == 12
    assert [row[k] for k in ('physGuardCutRate', 'magGuardCutRate', 'fireGuardCutRate', 'thunGuardCutRate')] == [100, 80, 55, 45]
    assert (row['staminaGuardDef'], row['guardLevel'], row['guardmotionCategory']) == (55, 4, 0)
    assert row['properStrength'] == 10 and row['properMagic'] == row['properFaith'] == 0
    parts, report = weapon_parts(tables['EquipParamWeapon'].rows, [(1456000, 'L_Weapon')], game_dir/'parts')
    assert parts == [('WP_A_1535', 'L_Weapon')] and report[0]['weapon'] == 1456000
    bits = [bit for _, _, bit in PLAYER_EQUIPMENT]
    assert len(bits) == len(set(bits))
    assert not set(bits) & {HUMAN_DISPLAY_BIT, HOLLOW_DISPLAY_BIT, 31}


def test_optional_source(game_dir,tmp_path):
    d=extract(game_dir,tmp_path/'a');again=extract(game_dir,tmp_path/'b')
    assert d==again
    assert header(d).encode()==(Path(__file__).resolve().parents[2]/'src/gameplay/progression/optional_encounter_tables.h').read_bytes()
    n,=d['actors'];assert (n['msb_part'],n['source_entity'],n['npc_param'],n['goal'])==('c2792_0000',1010350,279000,279000)
    assert n['base_hp']==355 and n['hp']==497 and n['souls']==800 and n['no_respawn']
    assert n['attacks']==list(range(3000,3008));assert n['position_runtime']==[7.7,-15.733,100]
    assert n['defeat_flag']==11010861
    rare,chunk=n['lots'];assert rare['lot']==27900000 and chunk['lot']==27900001
    assert [(s['item'],s['base_point']) for s in rare['slots']]==[(None,75),(310000,20),(1474000,5)]
    assert [(s['item'],s['count'],s['base_point']) for s in chunk['slots']]==[(1030,1,100)]
    ring,=d['treasures'];assert (ring['part'],ring['lot'],ring['item'],ring['flag'])==('o0500_0013',1010160,147,51010160)
    o=d['oscar'];assert (o['placement']['entity'],o['placement']['chara_init'],o['hp'],o['souls'])==(6024,6021,793,1000)
    assert o['equipment']['equip_Wep_Right']==209008 and o['equipment']['equip_Wep_Left']==1456005
    assert o['lot']['lot']==7020 and o['lot']['get_item_flag']==50007020
    assert o['lot']['slots'][0]['item']==1456000 and o['lot']['slots'][0]['base_point']==100
    # Missing source rows are explicit blockers, never silently downgraded to another upgrade level.
    assert any(g['item']==209008 and g['row']==1208 for g in o['missing_reinforcement'])


def test_oscar_source_motions(game_dir):
    from dsconv.gameparam import scan_gameparam
    from dsconv.gameplay.sources import Sources
    from dsconv.gameplay.optional_humanoid import action_resources, MOTION_CLIPS
    tables,_=scan_gameparam(game_dir)
    data=action_resources(Sources.open(game_dir),tables)
    assert {s['anim_id'] for s in data['states']} == {3000,3001,3002,3300,3301,4000,4001,4002,4300,4301}
    assert all(s['layer_index']==6 and s['is_loop']==0 for s in data['states'])
    assert [c['id'] for c in data['clips']]==[230000+c for c in MOTION_CLIPS]
    assert all(c['attack_windows'] for c in data['clips'])
    assert [(t['origin'],t['target']) for t in data['transitions']]==[
        (46,48),(48,49),(49,48),(89,48),(88,48),(107,109),(109,110),(110,109),(114,109),(115,109)]
    assert all(any('IsChainAtkRequest(0)' in p for p in t['predicates']) for t in data['transitions'])
    # Source decisions use NPC_ATK tokens, distinct from either ESD local clips
    # or absolute a23 DSA IDs. The resource exporter must not claim an executor.
    assert 'not implied' in data['status']
    assert [(s['state'],s['clip'],s['commit']) for s in data['switches']]==[
        (185,40,None),(188,86,1),(199,91,3),(203,30,None)]


def test_oscar_native_pc_equipment_profile(game_dir):
    import pytest
    from dsconv.gameparam import scan_gameparam
    from dsconv.gameplay.sources import Sources
    from dsconv.gameplay.optional_humanoid import action_resources, combat_resources
    from dsconv.gameplay.humanoid_equipment import extract as equipment, header as equipment_header
    tables,_=scan_gameparam(game_dir);src=Sources.open(game_dir)
    _,binding=combat_resources(tables,action_resources(src,tables))
    data=equipment(src,tables,binding['bindings'])
    assert equipment_header(data).encode()==(Path(__file__).resolve().parents[2]/'src/gameplay/combat/humanoid_source_tables.h').read_bytes()
    assert data['weapon_reinforcement']==1208 and not data['weapon_reinforcement_present']
    assert all(a['reinforcement_id']==7206 and not a['reinforcement_present'] for a in data['armor'])
    # Verified full PC getter uses the null-row branch plus STR/DEX and INT/FTH
    # scaling, rather than treating raw atkPhys or the missing row as total AR.
    assert data['ar_one'][:2]==pytest.approx([124.574005127,90.607994080],abs=1e-6)
    assert data['ar_two'][:2]==pytest.approx([136.507995605,90.607994080],abs=1e-6)
    assert data['stamina']==109 and data['shield_stability']==66
    assert sum(a['poise'] for a in data['armor'])==46
    assert data['regen_add']==data['effects'][5446]['staminaRecoverChangeSpeed']==20
    assert data['effects'][6300]['dmgLv_BlowM']==data['effects'][6300]['dmgLv_BlowS']==data['effects'][6300]['dmgLv_BlowLL']==5
    assert {p['name'] for p in data['native_proof']} >= {'PC_weapon_channels_and_scaling','requirements','effect_stamina_add'}
    attacks={a['id']:a for a in data['attacks']}
    for b in binding['bindings']:
        a=attacks[b['attack']];row=b['attack_row'];two=b['clip']%10000>=4000
        ar=data['ar_two'] if two else data['ar_one']
        assert a['channels'][0]==pytest.approx(ar[0]*row['atkPhysCorrection']/100+row['atkPhys'],abs=2e-5)
        assert a['channels'][1]==pytest.approx(ar[1]*row['atkMagCorrection']/100+row['atkMag'],abs=2e-5)
        assert data['costs'][b['clip']]==tables['BehaviorParam_PC'].rows[b['behavior']]['stamina']


def test_oscar_source_equipment_meshes(game_dir):
    from dsconv.gameparam import scan_gameparam
    from dsconv.player import resolve_equipment,armor_parts,weapon_parts
    tables,_=scan_gameparam(game_dir)
    armor,weapons=resolve_equipment(tables,('class',6021))
    assert armor==(2350006,2351006,2352006,2353006)
    assert weapons==[(209008,'R_Weapon'),(1456005,'L_Weapon')]
    names,hidden,report=armor_parts(tables['EquipParamProtector'].rows,tuple(a-a%100 for a in armor),game_dir/'parts')
    assert len(set(names))==4 and hidden
    held,report=weapon_parts(tables['EquipParamWeapon'].rows,weapons,game_dir/'parts')
    assert held[0][1]=='R_Weapon' and held[1]==('WP_A_1535','L_Weapon')
    assert [r['weapon'] for r in report]==[209008,1456005]


def test_oscar_pc_attacks_use_attached_weapon_dummies(game_dir):
    import numpy as np
    import pytest
    from soulstruct.flver import FLVER
    from dsconv import combat_data as CD, character as C, formats as F
    from dsconv.gameparam import scan_gameparam
    from dsconv.gameplay.sources import Sources
    from dsconv.gameplay.optional_humanoid import action_resources, combat_resources
    from dsconv.player import load_player_binders
    tables,_=scan_gameparam(game_dir)
    combat,report=combat_resources(tables,action_resources(Sources.open(game_dir),tables))
    assert report['behavior_table']=='BehaviorParam_PC' and report['attack_table']=='AtkParam_Pc'
    assert report['weapon']==209008 and report['behavior_variation']==2300
    assert len(report['bindings'])==12 and len(combat['behavior_rows'])==10
    # No fabricated CMB1 HP/capsule from the humanoid NpcParam's zero fields.
    assert 'npc_row' not in combat
    b=load_player_binders(game_dir/'chr',game_dir/'parts',[],[('WP_A_0271','R_Weapon')])
    base=FLVER.from_bytes(b.flver)
    part=FLVER.from_bytes(next(p[1] for p in b.parts if p[0]=='WP_A_0271'))
    index={bone.name:i for i,bone in enumerate(base.bones)}
    bind=[C.mat4(list(t),r[:,:],list(s)) for t,r,s in base.get_bone_tree().get_bone_armature_space_transforms()]
    bone=index['R_Weapon']
    source=CD.attached_dummy_source(part,bone,bind[bone])
    sections,stats=CD.combat_sections('n6024',None,source,index,bind,{i:i for i in range(len(bind))},combat)
    assert set(sections)=={'ATK1','DMY1'} and stats['dummies']==[100,110,120,130]
    own=[C.mat4(list(t),r[:,:],list(s)) for t,r,s in part.get_bone_tree().get_bone_armature_space_transforms()]
    raw={d.reference_id:d for d in part.dummies}
    for i,ref in enumerate(stats['dummies']):
        record=F.CHAR_DUMMY.unpack_from(sections['DMY1'][0],i*F.CHAR_DUMMY.size)
        d=raw[ref]
        point=np.array([*d.translate,1.0])
        if d.parent_bone_index>=0:point=own[d.parent_bone_index]@point
        expected=(bind[bone]@point)[:3]*[1,1,-1]
        assert record[:2]==(ref,bone) and record[2:]==pytest.approx(expected,abs=1e-7)
    attacks={a[0]:a for a in (F.CHAR_ATTACK.unpack_from(sections['ATK1'][0],i*F.CHAR_ATTACK.size)
                             for i in range(sections['ATK1'][1]))}
    for binding in report['bindings']:
        attack=attacks[binding['judge']]
        row=binding['attack_row']
        assert attack[1:4]==(binding['behavior'],binding['attack'],0)
        assert attack[5]==row['dmgLevel'] and attack[7]==row['atkPhys']
        slots=[h for h in range(4) if row[f'hit{h}_Radius']>0 and row[f'hit{h}_DmyPoly1']>=0]
        assert attack[4]==len(slots)
        for j,h in enumerate(slots):
            a,bb,radius,kind=attack[10+4*j:14+4*j]
            assert stats['dummies'][a]==row[f'hit{h}_DmyPoly1']
            assert (stats['dummies'][bb] if bb>=0 else -1)==row[f'hit{h}_DmyPoly2']
            assert radius==row[f'hit{h}_Radius'] and kind==row[f'hit{h}_hitType']


def test_oscar_pc_attack_export_fails_closed(game_dir):
    import copy
    import pytest
    from dsconv.gameparam import scan_gameparam
    from dsconv.gameplay.sources import Sources
    from dsconv.gameplay.optional_humanoid import action_resources, combat_resources
    tables,_=scan_gameparam(game_dir)
    motions=action_resources(Sources.open(game_dir),tables)
    invalid=copy.deepcopy(motions)
    invalid['clips'][0]['attack_windows'][0]['params']='010000000000000000000000'
    with pytest.raises(ValueError,match='unreviewed TAE1'):combat_resources(tables,invalid)
    row=tables['BehaviorParam_PC'].rows[102300000]
    aid=row['refId']
    old=tables['AtkParam_Pc'].rows.pop(aid)
    try:
        with pytest.raises(ValueError,match='must name AtkParam_Pc'):combat_resources(tables,motions)
    finally:tables['AtkParam_Pc'].rows[aid]=old

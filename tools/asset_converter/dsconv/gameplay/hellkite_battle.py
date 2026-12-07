"""Private source binding for Hellkite's ground/tail/death continuation.

No source scripts or converted game assets are emitted into tracked directories.
HKXPWV DS1 layout: Smithbox d57405b2e7beb74c5f08c430747eae3ad88275a4.
"""
from pathlib import Path
import argparse, hashlib, json, math, struct
from .sources import Sources, binder_entry_name
from .hellkite import clean
from . import event_data as E
from ..gameparam import scan_gameparam
from .melee_equipment import defense
from .native_damage import read_supported

CLIPS=(0,200,2200,2250,*range(3000,3011),7007,7010,7016,8000,8010)
# Native dispatch3b7c80: clip -> setup, front/back constant RVAs, propagation row.
SETUPS={3000:(0x3ba0c0,0x132d6ac,None,5130),3001:(0x3ba100,0x12ada08,None,5140),
        3002:(0x3ba140,0x12ada08,0x12d9d3c,5150),3009:(0x3ba180,0x12b5978,None,5160),
        3010:(0x3ba1c0,0x12bddcc,0x12bddcc,5170)}

def extract(game):
    from soulstruct.containers import Binder
    from soulstruct.havok.core import HKX
    from ..character import parse_tae_ds1,tae_hkx_imports_ds1
    from .sources import fmg_tables
    src=Sources.open(game);tables,_=scan_gameparam(game)
    for p in ('param/GameParam/GameParam.parambnd.dcx','paramdef/paramdef.paramdefbnd.dcx'):src.path(p)
    script=E.load_script(src,'event/m10_01_00_00.emevd.dcx','m10_01_00_00')
    cb=Binder.from_path(src.path('chr/c3430.chrbnd.dcx'))
    ab=Binder.from_path(src.path('chr/c3430.anibnd.dcx'))
    tb=next(e.data for e in ab.entries if binder_entry_name(e).endswith('.tae'));tae=parse_tae_ds1(tb)
    pwv=next(e.data for e in cb.entries if binder_entry_name(e).endswith('.hkxpwv'))
    version,zero,maps,anims,bodies=struct.unpack_from('<I4H',pwv)
    if version!=1 or zero or len(pwv)!=32+maps*4+anims*8+bodies*8:raise ValueError('unreviewed DS1 HKXPWV layout')
    hk=HKX.from_bytes(next(e.data for e in cb.entries if binder_entry_name(e)=='c3430.hkx'))
    rag=next(v.variant for v in hk.root.namedVariants if type(v.variant).__name__=='hkaRagdollInstance')
    if bodies!=len(rag.skeleton.bones):raise ValueError('ragdoll/PWV identities disagree')
    parts=[]
    for i,bone in enumerate(rag.skeleton.bones):
        param,reaction,group,unknown,pad=struct.unpack_from('<hhBBH',pwv,32+maps*4+anims*8+8*i)
        if unknown or pad:raise ValueError('unreviewed part flags')
        mask=tables['RagdollParam'].rows[param]['partsHitMaskNo'] if param>=0 else 0
        parts.append(dict(index=i,bone=bone.name,ragdoll_param=param,group=group,collision_mask=mask))
    npc=tables['NpcParam'].rows[343000];effects=[tables['SpEffectParam'].rows[v]for k,v in npc.items()if k.startswith('spEffectID')and v>0]
    hp=int(npc['hp']*math.prod(e['maxHpRate']for e in effects))
    defs=defense(npc,True)
    for i in range(7):defs[i]*=math.prod(e[['physicsDiffenceRate','magicDiffenceRate','fireDiffenceRate','thunderDiffenceRate'][0 if i<4 else i-3]]for e in effects)
    def attack(row):
        a=dict(tables['AtkParam_Npc'].rows[row]);a['id']=row
        for f,r in [('atkPhys','physicsAttackPowerRate'),('atkMag','magicAttackPowerRate'),('atkFire','fireAttackPowerRate'),('atkThun','thunderAttackPowerRate'),('atkStam','staminaAttackRate')]:a[f]*=math.prod(e[r]for e in effects)
        return clean(a)
    judges={struct.unpack_from('<3i',e.params)[2]for clip in CLIPS for e in tae.get(clip,[])if e.type==1}
    behaviors={i:r for i,r in tables['BehaviorParam'].rows.items()if r['variationId']==34300 and r['behaviorJudgeId']in judges}
    attacks={r['refId']:attack(r['refId'])for r in behaviors.values()if r['refType']==0}
    _,_,raw=read_supported(src.path('DarkSoulsRemastered.exe'))
    radial_constants=[struct.unpack("<f",raw(r,4))[0]for r in (0x12bddcc,0x12d9d3c,0x12ada00)]
    fires=[]
    for clip,(rva,front,back,row)in SETUPS.items():
        signals=[e for e in tae[clip]if e.type==231 and struct.unpack_from('<I',e.params)[0]<100]
        if len(signals)!=1:raise ValueError('unbound ground fire signal')
        fires.append(dict(clip=clip,trigger=signals[0].start,front=struct.unpack('<f',raw(front,4))[0],back=struct.unpack('<f',raw(back,4))[0]if back else 0,attack=attack(row),setup_rva=rva,setup_sha256=hashlib.sha256(raw(rva,0x2b)).hexdigest(),radial=radial_constants if clip==3010 else []))
    events={i:dict(rest=script.event(i).rest,calls=[c.to_dict()for c in script.event(i).calls])for i in [11010800,11015301,11015307,11015308,11010900,11010784,11010850]}
    names,_=fmg_tables(src)
    lot=tables['ItemLotParam'].rows[34310000]
    if (lot['lotItemId01'],lot['lotItemCategory01'],lot['lotItemNum01'],lot['lotItemBasePoint01'],lot['getItemFlagId'])!=(211000,0,1,100,51010980):raise ValueError('tail reward binding changed')
    if tae_hkx_imports_ds1(tb).get(3011)!=0:raise ValueError('return GOAL motion alias changed')
    d=dict(hp=hp,npc=clean(npc),defense=defs,parts=parts,attacks=attacks,fires=fires,events=events,
           lot=clean(lot),death_lot=clean(tables['ItemLotParam'].rows[34300000]),reward_name=names['Weapon_name'][211000],
           clips={clip:[dict(type=e.type,start=e.start,end=e.end,params=e.params[:16].hex())for e in tae.get(clip,[])]for clip in (*CLIPS,3011)},sources=src.manifest())
    return d

def header(d):
    f=lambda v:f'{float(v):.9f}f'
    def a(r):return '{%d,%s,%s,%s,%s,%s,%s,%d,%s,%d}'%(r['id'],f(r['atkPhys']),f(r['atkStam']),str(bool(r['disableGuard'])).lower(),f(r['atkMag']),f(r['atkFire']),f(r['atkThun']),r['atkAttribute'],f(r['atkSuperArmor']),r['dmgLevel'])
    npc=d['npc'];tail=[p['index']for p in d['parts']if p['collision_mask']==1]
    part=next(c for c in d['events'][11015301]['calls']if c['name']=='CreateNPCPart')['args']
    lines=['// Generated by dsconv.gameplay.hellkite_battle from pinned local source.','#pragma once',
      '#include "hellkite_repeat_source.h"','#include "gameplay/combat/part_damage.h"','#include "gameplay/progression/asylum_source_tables.h"','namespace ds::gameplay::hellkite_source {',
      'constexpr uint32_t kTailSevered=11015301,kTailLot=34310000,kTailReceipt=51010980,kSword=211000,kGroundFlag=11015311;',
      f'constexpr uint32_t kSouls={npc["getSoul"]};',f'constexpr float kHp={f(d["hp"])},kTurnRate={f(math.radians(npc["turnVellocity"]))},kBodyRadius={f(npc["hitRadius"])},kBodyHeight={f(npc["hitHeight"])};',
      'constexpr float kDefeatRatio=0.10000000149011612f,kDescentSeconds=111.f/30.f,kReturnSeconds=110.f/30.f;',
      'constexpr PartDamageProfile kTailPart{'+','.join(f(part.get(k,1))for k in ['part_health','damage_correction','body_damage_correction'])+'};',
      f'constexpr uint64_t kTailVolumes=UINT64_C({sum(1<<i for i in tail)});',
      'constexpr float kPartMultipliers[]={'+','.join(f(npc.get('partsDamageRate'+str(p['group']),1))for p in d['parts'])+'};',
      'constexpr combat_source::NpcVariant kBattleProfile={1010300,343000,343000,343000,0,'+f(d['hp'])+',{' +','.join(map(f,d['defense']))+'},'+f(0)+','+f(0)+',true};',
      'constexpr asylum_source::LotItem kTailItems[]={{asylum_source::ItemCategory::Weapon,211000,1}};',
      'constexpr asylum_source::LotRow kTailLotRow{34310000,51010980,0,0,1};',
      'constexpr combat_source::NpcAttack kGroundAttacks[]={']
    lines += [a(r)+','for r in d['attacks'].values()]
    lines += ['};','constexpr Breath kGroundBreaths[]={']
    lines += ['{%d,%s,%s,%s,%s,%s%s},'%(b['clip'],f(b['trigger']),f(b['front']),f(b['back']),f(b['attack']['hit0_Radius']),a(b['attack']),(','+','.join(map(f,b['radial'])))if b['radial']else '')for b in d['fires']]
    lines += ['};','inline const Breath* groundBreath(uint32_t clip){for(const auto& b:kGroundBreaths)if(b.clip==clip)return &b;return breath(clip);}',
       'inline const combat_source::NpcAttack* groundAttack(uint32_t id){for(const auto& a:kGroundAttacks)if(a.id==id)return &a;for(const auto& b:kGroundBreaths)if(b.attack.id==id)return &b.attack;return attack(id);}',
       '}','']
    return '\n'.join(lines)

def extend(game,base,work,tex3ds):
    """Append only required source motions and bind original defensive parts."""
    from pathlib import Path
    import json,struct,hashlib
    from soulstruct.containers import Binder
    from soulstruct.flver import FLVER
    from dsconv import character as C,formats as F,textures as T
    from dsconv.profiles import PROFILES
    from dsconv.gameparam import scan_gameparam
    from dsconv.gameplay.sources import binder_entry_name
    from dsconv.animation_patch import append_animations,append_hkx_alias
    from dsconv.validate import validate_character_bytes
    G=game;work.mkdir(parents=True,exist_ok=True)
    tables,_=scan_gameparam(G);b=Binder.from_path(G/'chr/c3430.anibnd.dcx');tae=C.parse_tae_ds1(next(e.data for e in b.entries if binder_entry_name(e).endswith('.tae')))
    old=F.read_character(base.read_bytes());judges={r[0]for r in old.section('ATK1',F.CHAR_ATTACK)}|{struct.unpack_from('<3I',e.params)[2]for c in CLIPS for e in tae.get(c,[])if e.type==1}
    beh={i:r for i,r in tables['BehaviorParam'].rows.items()if r['variationId']==34300 and r['behaviorJudgeId']in judges}
    cb=Binder.from_path(G/'chr/c3430.chrbnd.dcx');fl=FLVER.from_bytes(next(e.data for e in cb.entries if binder_entry_name(e).endswith('.flver')))
    fixed={d.reference_id:d.parent_bone_index for d in fl.dummies if d.attach_bone_index<0}
    combat=dict(npc_param_id=343000,npc_row=tables['NpcParam'].rows[343000],behavior_rows=beh,atk_rows=tables['AtkParam_Npc'].rows,extra_dummy_refs={10,66,100,101,102},fixed_dummy_bones=fixed)
    tex=tex3ds;t=T.Tex3dsConverter(tex,work/'textures',2)
    r=C.convert_character(G/'chr','c3430',[],work/'donor',t,PROFILES['low'],CLIPS,combat=combat)
    donor=F.read_character((work/'donor/c3430.dsa').read_bytes());ext=F.read_character(append_hkx_alias(append_animations(base.read_bytes(),(work/'donor/c3430.dsa').read_bytes(),CLIPS),3011,0,tae[3011]))
    bones=list(donor.section('BONE',F.CHAR_BONE))
    for d in donor.section('DMY1',F.CHAR_DUMMY):
     if d[0]in fixed and (bones[d[1]][0]!=-1 or bones[d[1]][1]!=-1):raise ValueError('fixed dummy parent is animated')
    w=F.ContainerWriter(F.CHAR_MAGIC,F.CHAR_VERSION)
    for tag in ext.sections:
     payload,count=(donor if tag in ['DMY1','ATK1']else ext).section(tag);w.add_section(tag,payload,count)
    if 'BDV1' not in ext.sections:
     payload,count=donor.section('BDV1');w.add_section('BDV1',payload,count)
    blob=w.build();
    from dsconv.gameplay.burg_restoration import _semantics
    for judge,value in _semantics(old).items():
     if _semantics(donor).get(judge)!=value:raise ValueError('previous attack binding changed')
    for tag in old.sections:
     if tag not in {'ANIM','EVNT','KEYS','RMIX','RMOT','DMY1','ATK1'} and old.section(tag)!=F.read_character(blob).section(tag):raise ValueError('unrelated section changed: '+tag)
    (work/'c3430.dsa').write_bytes(blob);validation=validate_character_bytes(blob)
    if validation['errors']:raise ValueError(validation)
    # The original detached actor has its own skeleton and short sever motion; the
    # existing converter discovers the shared c3430 diffuse textures by source name.
    r_tail=C.convert_character(G/'chr','c3431',[],work/'tail',t,PROFILES['low'],[8100])
    report=dict(parent_sha256=hashlib.sha256(base.read_bytes()).hexdigest(),main=dict(bytes=len(blob),sha256=hashlib.sha256(blob).hexdigest(),stats=r.stats,validation=validation),tail=r_tail.stats)
    (work/'manifest.json').write_text(json.dumps(report,indent=2,default=str)+'\n')
    return report


def main():
    p=argparse.ArgumentParser();p.add_argument('--game',type=Path,required=True);p.add_argument('--out',type=Path,required=True)
    for name in ('base','work','tex3ds'):p.add_argument('--'+name,type=Path)
    a=p.parse_args();d=extract(a.game);a.out.mkdir(parents=True,exist_ok=True)
    (a.out/'source.json').write_text(json.dumps(d,indent=2)+'\n');(a.out/'hellkite_battle_source.h').write_text(header(d))
    print(json.dumps(dict(hp=d['hp'],tail=[p for p in d['parts']if p['collision_mask']==1],reward=d['reward_name'],fires=[(b['clip'],b['front'],b['back'])for b in d['fires']]),indent=2))
    if a.base:
        if not a.work or not a.tex3ds:p.error('--base requires --work and --tex3ds')
        extend(a.game,a.base,a.work,a.tex3ds)
if __name__=='__main__':main()

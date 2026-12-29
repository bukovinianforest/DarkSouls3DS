"""Finite player thrown-goods bindings: original Goods/Bullet/AtkParam/SpEffect and c0000 TAE.

Firebomb/Black Firebomb (goods animation type 3, Lob), Alluring Skull and the throwing knives (type 2, Throw).
The poison of the Poison Throwing Knife (its Bullet's SpEffect) has no receiver on enemies yet: the knife only cuts.
c0000 ESD machine 1 selects state 4 (clip 7550) for type 3 and state 3 (clip 7540) for type 2.
The existing converter owns geometry, dummy transforms, HKX keys and events.
No item placements or source payloads are generated here.
"""
import struct
import re
from pathlib import Path
from ..gameparam import scan_gameparam
from ..character import parse_tae_ds1

REQUIRED_CLIPS = (7550, 7540)
REQUIRED_DUMMIES = (17, 1)
# goodsUseAnim -> (style index, c0000 clip, TAE65 dummy)
STYLES = {3: (0, 7550, 17), 2: (1, 7540, 1)}
TALISMAN = (3150, 3151)  # Bullet 161: a mimic's sleep, no Estus
NO_ESTUS_STATE = 154
LURE_STATE = 176  # SpEffectParam.stateInfo of the Alluring Skull child effect

def extract(game):
    from soulstruct.containers import Binder
    tables, _ = scan_gameparam(game)
    tae = next(e for e in Binder.from_path(game / "chr/c0000.anibnd.dcx").entries
               if e.name.replace("\\", "/").endswith("/a00.tae"))
    taes = parse_tae_ds1(tae.data)
    styles = []
    for anim, (index, clip, dummy) in sorted(STYLES.items(), key=lambda x: x[1][0]):
        cues = [e for e in taes[clip] if e.type == 65]
        if len(cues) != 1 or struct.unpack_from("<i", cues[0].params)[0] != dummy:
            raise ValueError(f"goods animation {anim} release no longer has one source TAE65 dummy{dummy}")
        styles.append(dict(anim=anim, clip=clip, dummy=dummy, cue=cues[0].start))
    rows = []
    for goods, carrier, child, attack in ((292, 110, 111, 1052), (297, 115, 116, 1054)):
        g = tables["EquipParamGoods"].rows[goods]
        b = tables["Bullet"].rows[carrier]; c = tables["Bullet"].rows[child]
        a = tables["AtkParam_Pc"].rows[attack]
        if (g["goodsUseAnim"] != 3 or g["refCategory"] != 1 or g["refId"] != carrier or
            not g["isConsume"] or b["HitBulletID"] != child or c["atkId_Bullet"] != attack or
            b["isPenetrate"] or b["isPenetrateMap"] or b["numShoot"] != 1 or
            c["isHitBothTeam"] or c["isEndlessHit"] or a["atkPhys"] or a["atkMag"] or a["atkThun"]):
            raise ValueError("Unreviewed player Firebomb dependency")
        rows.append(dict(goods=goods,bullet=carrier,child=child,attack=attack,
            speed=b["initVellocity"],minimum=b["minVellocity"],maximum=b["maxVellocity"],
            acceleration=b["accelOutRange"],gravity=b["gravityOutRange"],range=b["dist"],
            lifetime=b["life"],radius=b["hitRadius"],pitch=b["shootAngleXZ"],
            blast=c["hitRadius"],blast_max=c["hitRadiusMax"],spread=c["spreadTime"],life=c["life"],
            fire=a["atkFire"],stamina=a["atkStam"],poise=a["atkSuperArmor"],level=a["dmgLevel"],
            unblockable=a["disableGuard"],style=0,lure=0.0))
    # Alluring Skull: an unarmed carrier that passes through bodies (launchConditionType 255:
    # the child starts where the carrier ends on the map or its life) and a static unarmed
    # child whose only effect is SpEffect 3130 (stateInfo 176, the lure) for its life.
    g = tables["EquipParamGoods"].rows[294]
    b = tables["Bullet"].rows[120]; c = tables["Bullet"].rows[121]
    e = tables["SpEffectParam"].rows[c["spEffectId0"]]
    if (g["goodsUseAnim"] != 2 or g["refCategory"] != 1 or g["refId"] != 120 or not g["isConsume"] or
        b["HitBulletID"] != 121 or b["launchConditionType"] != 255 or b["atkId_Bullet"] or not b["isPenetrate"] or
        b["isPenetrateMap"] or b["numShoot"] != 1 or c["atkId_Bullet"] or c["HitBulletID"] != -1 or
        c["initVellocity"] or c["spEffectId0"] != 3130 or e["stateInfo"] != LURE_STATE or
        e["effectEndurance"] != c["life"]):
        raise ValueError("Unreviewed player Alluring Skull dependency")
    rows.append(dict(goods=294,bullet=120,child=121,attack=0,
        speed=b["initVellocity"],minimum=b["minVellocity"],maximum=b["maxVellocity"],
        acceleration=b["accelOutRange"],gravity=b["gravityOutRange"],range=b["dist"],
        lifetime=b["life"],radius=b["hitRadius"],pitch=b["shootAngleXZ"],
        blast=0.0,blast_max=0.0,spread=0.0,life=c["life"],fire=0.0,stamina=0.0,poise=0.0,level=0,
        unblockable=False,style=1,lure=c["life"]))
    # Dung Pie: a thrown (goodsUseAnim 2) bullet whose child blast has no attack row and only SpEffect 3120 (toxic build-up,
    # Bullet 151 spEffectId0); the carrier's spEffectIDForShooter 3121 builds toxic up on the thrower (ailments.py SHOOTER_TOXIC).
    g = tables["EquipParamGoods"].rows[293]
    b = tables["Bullet"].rows[150]; c = tables["Bullet"].rows[151]
    if (g["goodsUseAnim"] != 2 or g["refCategory"] != 1 or g["refId"] != 150 or not g["isConsume"] or
        b["HitBulletID"] != 151 or b["atkId_Bullet"] or b["isPenetrate"] or b["isPenetrateMap"] or b["numShoot"] != 1 or
        b["spEffectIDForShooter"] != 3121 or c["atkId_Bullet"] or c["HitBulletID"] != -1 or c["spEffectId0"] != 3120 or
        any(c[f"spEffectId{k}"] for k in range(1, 5)) or c["isEndlessHit"] or c["isHitBothTeam"]):
        raise ValueError("Unreviewed player Dung Pie dependency")
    rows.append(dict(goods=293,bullet=150,child=151,attack=0,
        speed=b["initVellocity"],minimum=b["minVellocity"],maximum=b["maxVellocity"],
        acceleration=b["accelOutRange"],gravity=b["gravityOutRange"],range=b["dist"],
        lifetime=b["life"],radius=b["hitRadius"],pitch=b["shootAngleXZ"],
        blast=c["hitRadius"],blast_max=c["hitRadiusMax"],spread=c["spreadTime"],life=c["life"],fire=0.0,stamina=0.0,poise=0.0,level=0,
        unblockable=False,style=1,lure=0.0))
    # Lloyd's Talisman: a lobbed (goodsUseAnim 3) bullet whose child cloud has no attack row, only SpEffects 3150 (a mimic's
    # sleep) and 3151 (no Estus: stateInfo 154), both for 25 s.
    g = tables["EquipParamGoods"].rows[296]
    b = tables["Bullet"].rows[160]; c = tables["Bullet"].rows[161]
    sleep, dry = (tables["SpEffectParam"].rows[c[f"spEffectId{k}"]] for k in (0, 1))
    if (g["goodsUseAnim"] != 3 or g["refCategory"] != 1 or g["refId"] != 160 or not g["isConsume"] or
        b["HitBulletID"] != 161 or b["atkId_Bullet"] or b["isPenetrate"] or b["isPenetrateMap"] or b["numShoot"] != 1 or
        c["atkId_Bullet"] or c["HitBulletID"] != -1 or (c["spEffectId0"], c["spEffectId1"]) != TALISMAN or
        dry["stateInfo"] != NO_ESTUS_STATE or sleep["effectEndurance"] != dry["effectEndurance"]):
        raise ValueError("Unreviewed player Lloyd's Talisman dependency")
    talisman = dry["effectEndurance"]
    rows.append(dict(goods=296,bullet=160,child=161,attack=0,
        speed=b["initVellocity"],minimum=b["minVellocity"],maximum=b["maxVellocity"],
        acceleration=b["accelOutRange"],gravity=b["gravityOutRange"],range=b["dist"],
        lifetime=b["life"],radius=b["hitRadius"],pitch=b["shootAngleXZ"],
        blast=c["hitRadius"],blast_max=c["hitRadiusMax"],spread=c["spreadTime"],life=c["life"],fire=0.0,stamina=0.0,poise=0.0,level=0,
        unblockable=False,style=0,lure=0.0))
    for goods in (290, 291):
        g = tables["EquipParamGoods"].rows[goods]
        b = tables["Bullet"].rows[g["refId"]]
        a = tables["AtkParam_Pc"].rows[b["atkId_Bullet"]]
        if (g["goodsUseAnim"] != 2 or g["refCategory"] != 1 or not g["isConsume"] or b["HitBulletID"] != -1 or
            b["isPenetrate"] or b["isPenetrateMap"] or b["numShoot"] != 1 or a["atkPhys"] <= 0 or
            a["atkMag"] or a["atkFire"] or a["atkThun"]):
            raise ValueError("Unreviewed player throwing knife dependency")
        rows.append(dict(goods=goods,bullet=g["refId"],child=0,attack=b["atkId_Bullet"],
            speed=b["initVellocity"],minimum=b["minVellocity"],maximum=b["maxVellocity"],
            acceleration=b["accelOutRange"],gravity=b["gravityOutRange"],range=b["dist"],
            lifetime=b["life"],radius=b["hitRadius"],pitch=b["shootAngleXZ"],
            blast=0.0,blast_max=0.0,spread=0.0,life=0.0,fire=0.0,stamina=a["atkStam"],poise=a["atkSuperArmor"],
            level=a["dmgLevel"],unblockable=a["disableGuard"],style=1,lure=0.0,
            physical=a["atkPhys"],attribute=a["atkAttribute"] if a["atkAttribute"] != 253 else b["atkAttribute"],
            near_acceleration=b["accelInRange"],near_gravity=b["gravityInRange"],homing=b["homingAngle"],
            homing_begin=b["homingBeginDist"],homing_stop=b["hormingStopRange"]))
    root=Path(__file__).resolve().parents[4]
    ids=set()
    for path in (root/"src/gameplay").rglob("*tables.h"):
        ids.update(int(n) for n in re.findall(r"\{\s*\d+,\s*(\d+),\s*\d+,\s*\d+,\s*\d+,\s*[\d.]+f,\s*\{",path.read_text()))
    return dict(clip=7550,dummy=17,cue=styles[0]["cue"],styles=styles,items=rows,talisman=talisman,
                guards=[dict(npc=i,cut=tables["NpcParam"].rows[i]["fireGuardCutRate"]) for i in sorted(ids)])

def header(data):
    lines = ["// Generated from local DSR by dsconv.gameplay.player_bombs.", "#pragma once", "#include <cstdint>",
             "namespace ds::gameplay::bomb_source {", "constexpr uint32_t kClip=7550,kDummy=17;",
             f"constexpr float kRelease={data['cue']:.9f}f;",
             "// Goods animation type 3 (Lob) and 2 (Throw): c0000 ESD machine 1 states 4/3.",
             "struct Style { uint32_t clip,dummy; float release; };",
             "constexpr Style kStyles[]={"]
    lines += [f"{{{s['clip']},{s['dummy']},{s['cue']:.9f}f}}," for s in data['styles']]
    lines += ["};",
             "// physical and below: a throwing knife, a shot of its own with no child; near_*: Bullet accel/gravityInRange;",
             "// homing: degrees per second toward the locked target.",
             "// lure: life of an unarmed child whose SpEffect is the lure (stateInfo 176); 0 = none.",
             "struct Item { uint32_t goods,bullet,child,attack; float speed,minimum,maximum,acceleration,gravity,range,lifetime,radius,pitch,blast,blast_max,spread,life,fire,stamina,poise; uint8_t level; bool unblockable; uint8_t style; float lure;",
             "    float physical=0; uint8_t attribute=4; float near_acceleration=0,near_gravity=0,homing=0,homing_begin=0,homing_stop=0; };",
             "constexpr Item kItems[]={"]
    for r in data['items']:
        keys=('speed','minimum','maximum','acceleration','gravity','range','lifetime','radius','pitch','blast','blast_max','spread','life','fire','stamina','poise')
        lines.append("{"+','.join(str(r[k]) for k in ('goods','bullet','child','attack'))+','+','.join(f"{r[k]:.9f}f" for k in keys)+f",{r['level']},{'true' if r['unblockable'] else 'false'},{r['style']},{r['lure']:.9f}f"+
                     (f",{r['physical']:.9f}f,{r['attribute']},"+','.join(f"{r[k]:.9f}f" for k in ('near_acceleration','near_gravity','homing','homing_begin','homing_stop')) if 'physical' in r else '')+"},")
    lines += ["};", "// Dung Pie: Bullet 150 spEffectIDForShooter builds toxic up on the thrower (SpEffectParam 3121).", "constexpr uint32_t kDungPie=293,kDungPieShooter=3121;",
              "// Lloyd's Talisman: the cloud (Bullet 161) puts a mimic to sleep and keeps whoever it reaches from drinking Estus.",
              f"constexpr uint32_t kTalisman=296,kTalismanSleep={TALISMAN[0]},kTalismanDry={TALISMAN[1]};",
              f"constexpr float kTalismanSeconds={data['talisman']:.9f}f;", "inline const Item* item(uint32_t id) { for(const auto& x:kItems)if(x.goods==id)return &x;return nullptr; }",
              "struct Guard { uint32_t npc; float cut; };", "constexpr Guard kGuards[]={"]
    lines += [f"{{{x['npc']},{x['cut']:.9f}f}}," for x in data['guards']]
    lines += ["};", "inline float fireGuard(uint32_t npc) { for(const auto& x:kGuards)if(x.npc==npc)return x.cut;return -1; }", "}"]
    return "\n".join(lines)+"\n"

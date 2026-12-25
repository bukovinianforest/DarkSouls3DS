// Generated from local DSR MSB, EMEVD and GameParam by dsconv.gameplay.bell_gargoyles.
#pragma once
#include "gameplay/combat/equipment_source_tables.h"
#include "gameplay/combat/part_damage.h"
namespace ds::gameplay::bell_gargoyle_source {
constexpr uint32_t kFirst=1010800,kSecond=1010801,kStatue=1010802,kGoal=535000;
// EMEVD event flags: 3 victory, 11010000 statue swap (cutscene 100110), 11015390 fog walked,
// 11015392 first AI and bar, 11015393 battle start, 11015396 second gargoyle joined.
constexpr uint32_t kDefeated=3,kSwap=11010000,kFogWalked=11015390,kFirstAi=11015392,kBattle=11015393,kJoined=11015396;
constexpr uint32_t kSwapRegion=1012999,kArena=1012990,kBattleRegion=1012996,kFogAnchor=1012998,kFogTarget=1012997,kJoinRegion=1012650;
constexpr uint32_t kEntryFog=1011990,kEntryFogVfx=1011991,kExitFog=1011992,kExitFogVfx=1011993,kFogPrompt=10010403;
constexpr uint32_t kGameArea=1010800,kSouls=10000,kStandbyClip=7000,kJoinClip=7001,kBarName=5350;
constexpr float kJoinRatio=0.600000024f;
constexpr float kHp=833.000000000f,kRadius=1.299999952f,kHeight=2.609999895f,kTurnRate=2.094395102f;
// NpcParam 535001 SpEffect 5490: one-shot changeHpRate 52 of the raised maximum (rounding not native-verified).
constexpr float kSecondStartHp=480.000000000f;
constexpr float kFirstHome[3]={11.000000000f,48.880001068f,-105.000000000f},kFirstYaw=-0.000000000f;
constexpr float kSecondHome[3]={15.039999962f,69.760002136f,-132.100006104f},kSecondYaw=0.785398163f;
constexpr float kStatueHome[3]={6.139999866f,69.760002136f,-132.400024414f},kStatueYaw=-0.785398163f;
// 7001 root track end from kSecondHome (ShortMove to 1012650 is the same placement).
constexpr float kSecondLanding[3]={10.651608223f,48.946720123f,-123.936239603f};
constexpr combat_source::NpcVariant kProfiles[2]={{1010800,535000,535000,535000,0,833.000000000f,{105.000000000f,105.000000000f,105.000000000f,105.000000000f,81.000000000f,77.000000000f,82.000000000f},100.000000000f,120.000000000f,true,100.000000000f,40.000000000f,0.000000000f,0.000000000f,false,0,80.000000000f,0.000000000f},{1010801,535001,535001,535000,0,833.000000000f,{105.000000000f,105.000000000f,105.000000000f,105.000000000f,81.000000000f,77.000000000f,82.000000000f},100.000000000f,120.000000000f,true,100.000000000f,40.000000000f,0.000000000f,0.000000000f,false,0,80.000000000f,0.000000000f}};
constexpr combat_source::NpcAttack kAttacks[]={
{535000,177.000000000f,60.000000000f,false,0.000000000f,0.000000000f,0.000000000f,4,45.000000000f,2},
{535003,181.000000000f,60.000000000f,false,0.000000000f,0.000000000f,0.000000000f,4,45.000000000f,2},
{535007,204.000000000f,100.000000000f,false,0.000000000f,0.000000000f,0.000000000f,4,45.000000000f,3},
{535008,177.000000000f,60.000000000f,false,0.000000000f,0.000000000f,0.000000000f,4,45.000000000f,2},
{535011,181.000000000f,60.000000000f,false,0.000000000f,0.000000000f,0.000000000f,4,45.000000000f,2},
{535014,220.000000000f,120.000000000f,false,0.000000000f,0.000000000f,0.000000000f,4,60.000000000f,6},
{535016,250.000000000f,160.000000000f,false,0.000000000f,0.000000000f,0.000000000f,4,60.000000000f,7},
{535020,230.000000000f,120.000000000f,false,0.000000000f,0.000000000f,0.000000000f,4,60.000000000f,6},
{535022,172.000000000f,120.000000000f,false,0.000000000f,0.000000000f,0.000000000f,4,50.000000000f,5},
{535023,177.000000000f,60.000000000f,false,0.000000000f,0.000000000f,0.000000000f,4,45.000000000f,2},
{535027,170.000000000f,60.000000000f,false,0.000000000f,0.000000000f,0.000000000f,4,45.000000000f,3},
{535028,240.000000000f,120.000000000f,false,0.000000000f,0.000000000f,0.000000000f,4,60.000000000f,6},
{535030,225.000000000f,120.000000000f,false,0.000000000f,0.000000000f,0.000000000f,4,60.000000000f,6},
{535032,180.000000000f,60.000000000f,false,0.000000000f,0.000000000f,0.000000000f,4,60.000000000f,7},
{535035,274.000000000f,120.000000000f,false,0.000000000f,0.000000000f,0.000000000f,4,60.000000000f,6},
{535037,264.000000000f,100.000000000f,false,0.000000000f,0.000000000f,0.000000000f,4,45.000000000f,2},
{535038,255.000000000f,120.000000000f,false,0.000000000f,0.000000000f,0.000000000f,4,60.000000000f,9},
{535039,292.000000000f,120.000000000f,false,0.000000000f,0.000000000f,0.000000000f,4,60.000000000f,7},
};
// Fire breath: TAE type 2 on dummy 20 (c5350 clips 3011/3026) -> BehaviorParam 253500400/253500330 ->
// Bullet 53501/53500; attack = AtkParam_Npc of atkId_Bullet, unscaled like kAttacks. Times in seconds,
// speed = initVellocity (m/s), radius0/radius1 = hitRadius/hitRadiusMax (m) over spread = spreadTime,
// interval = shootInterval, life, hit_record = dmgHitRecordLifeTime. angle = shootAngleXZ in radians,
// positive up (HYPOTHESIS on the sign: native bullet code not recovered).
struct BreathWindow{uint32_t clip; float start,end; uint32_t dummy,bullet; float interval,life,speed,radius0,radius1,spread,angle,hit_record; combat_source::NpcAttack attack;};
constexpr BreathWindow kBreath[2]={
{3011,1.733300000f,3.866700000f,20,53501,0.039999999f,1.200000048f,10.000000000f,0.300000012f,1.200000048f,0.699999988f,0.349065850f,1.500000000f,{53501,0.000000000f,60.000000000f,false,0.000000000f,225.000000000f,0.000000000f,0,45.000000000f,3}},
{3026,1.500000000f,4.333300000f,20,53500,0.039999999f,1.200000048f,9.000000000f,0.300000012f,1.200000048f,0.699999988f,-0.122173048f,1.500000000f,{53500,0.000000000f,60.000000000f,false,0.000000000f,225.000000000f,0.000000000f,0,45.000000000f,3}},
};
// ItemLotParam rows (EMEVD 11010750 per death, common event 970 slot 3, EMEVD 11015397). category uses
// ItemCategory of asylum_source_tables.h: 0 Weapon, 1 Protector, 2 Accessory, 3 Goods. weight_none and
// weight_item are the lotItemBasePoint of the nothing and item slots; flag = getItemFlagId (0 none, -1/-2
// are no receipt flag); next = following row of the chain (INFERRED lot_chain rule). The cumulate
// fields (pity counters, semantics unknown) are not ported and appear only in the comments.
struct LotRow{uint32_t lot, flag, next; uint32_t weight_none, weight_item; uint8_t category; uint32_t item, count;};
constexpr LotRow kLots[]={
{53500000,0,53500001,97,3,0,1103000,1}, // weapon cumulate point 10 flag 9132 max 3 reset 1
{53500001,0,53500002,97,3,0,1478000,1}, // weapon cumulate point 10 flag 9140 max 2 reset 1
{53500002,0,0,97,3,1,630000,1}, // protector cumulate point 100 flag 9148 max 3 reset 1
{53500100,0,53500101,97,3,0,1103000,1}, // weapon cumulate point 10 flag 9132 max 3 reset 1
{53500101,0,0,97,3,1,630000,1}, // protector cumulate point 100 flag 9148 max 3 reset 1
{9020,0,0,0,100,3,501,1}, // goods cumulate point 0 flag -1 max 0 reset 0
{53520000,51010970,0,0,100,0,705000,1}, // weapon cumulate point 0 flag -1 max 0 reset 0
};
// Gargoyle death lots (EMEVD 11010750 slots 0/1 with the roll flags of the slot), the 5 s lot of common event
// 970 slot 3 after flag 3 (a reload inside the delay loses it).
constexpr uint32_t kDeathLot[2]={53500000,53500100}, kDeathRolled[2]={11010750,11010751}, kVictoryLot=9020;
constexpr float kVictoryLotDelay=5.000000000f;
// Sound bank wake/sleep ranges around the centre of region 1012990 (runtime coordinates).
constexpr float kSoundCentre[3]={9.409999847f,45.000000000f,-107.900001526f};
constexpr float kSoundWake=55.000000000f,kSoundSleep=70.000000000f;
// Roof wind: MSB m10_01_00_00 sound 1013801 (type 0, sound 100100001); EMEVD 11015395 enables it at flag 3.
// The six other type-0 events with this sound id (entity -1) are never toggled. kRoofWindName is the event
// name as ambience.dsb stores it (AmbientEmitter.name, ASCII, 15 bytes); "?" is escaped against trigraphs.
constexpr uint32_t kRoofWindSound=100100001;
constexpr char kRoofWindName[]="sound \?\?\?\?";
// Tail cut, EMEVD 11015397 slot 0 (its own flag): CreateNPCPart(1010800) part_health, damage_correction,
// body_damage_correction; on part HP <= 0 with the gargoyle alive, Move c5352 1010810 to dummy 130 of
// 1010800, ForceAnimation 8000 (1010800) / 8100 (1010810), AwardItemLot 53520000. kTailHide = end of the
// c5352 clip 8100 TAE 193 opacity key that reaches 0 (the tail is not drawn after it).
constexpr uint32_t kTailCut=11015397, kTailLot=53520000, kTailChr=1010810, kTailDummy=130, kCutClip=8000, kTailClip=8100;
constexpr float kTailHide=3.833333254f;
constexpr PartDamageProfile kTailPart{65.000000000f,1.000000000f,1.000000000f};
// c5350 ragdoll bodies (chrbnd HKXPWV x RagdollParam partsHitMaskNo) as bits of the body index.
// kTailVolumes: mask 1 (Ragdoll_Tail01..05), off after the cut (SetCollisionMask bit 1).
// kSecondMasked: masks 1 and 2, off on 1010801 from backread (EMEVD 11015398).
constexpr uint64_t kTailVolumes=UINT64_C(67375376),kSecondMasked=UINT64_C(7494821078110480);
inline const combat_source::NpcVariant* profile(uint32_t entity) {
    for(const auto& p:kProfiles)if(p.entity==entity)return &p;
    return nullptr;
}
inline const combat_source::NpcAttack* attack(uint32_t id) {
    for(const auto& a:kAttacks)if(a.id==id)return &a;
    return nullptr;
}
} // namespace ds::gameplay::bell_gargoyle_source

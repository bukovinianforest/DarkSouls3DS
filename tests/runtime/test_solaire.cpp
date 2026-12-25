#include "gameplay/progression/solaire_state.h"
#include "gameplay/progression/oscar_dialogue.h"
#include "gameplay/combat/humanoid_combat.h"
#include "gameplay/progression/npc_loot_source.h"
#include "engine/anim/animation.h"
#include <cassert>
#include <cstdio>
#include <vector>
#include <cstring>
using namespace ds;using namespace ds::gameplay;

static void finish(SolaireDialogue& d,ProgressionState& p,const OscarDialogueBank& bank) {
    const auto state=d.state();const unsigned count=bank.lineCount(state);assert(count);
    for(unsigned i=d.line();i<count;++i)assert(d.advance(p,count));
}
static ProgressionState fresh() {ProgressionState p;p.newGame(37);assert(p.enterMap(world_maps::Burg));return p;}
static ProgressionState reloadState(const ProgressionState& p) {
    AsylumSaveData saved,decoded;saved.progression=p.snapshot();
    std::vector<uint8_t> bytes(AsylumSaveCodec::kMaxEncodedBytes);
    const auto n=AsylumSaveCodec::encode(saved,bytes.data(),bytes.size());assert(n);
    assert(AsylumSaveCodec::decode(bytes.data(),n,&decoded));
    ProgressionState result;assert(result.restore(decoded.progression));return result;
}
static void combatPersistence(float hp) {
    assert(SolaireState::deathClip(0,false)==6000 && SolaireState::deathClip(1,true)==6011);
    assert(SolaireState::deathClip(2,false)==6030 && SolaireState::deathClip(3,false)==6020);
    assert(SolaireState::deathHold(6021)==6121 && SolaireState::deathHold(6065)==0);
    assert(SolaireState::deathClip(0,false,6)==6055 && SolaireState::deathHold(6055)==6155);
    auto p=fresh();assert(SolaireState::initialize(p));
    const auto serial=p.revision();
    assert(SolaireState::playerHit(900.001f,1000,p)==SolaireState::Hit::Neutral && p.revision()==serial);
    assert(SolaireState::playerHit(900,1000,p)==SolaireState::Hit::Hostile);
    assert(SolaireState::playerHit(NAN,1000,p)==SolaireState::Hit::Rejected);
    p=reloadState(p);p.resetEnemyDefeats();assert(SolaireState::initialize(p));
    assert(p.flag(1004)&&p.flag(11010510)&&SolaireState::present(p)&&!SolaireState::canTalk(p));
    const Vec3 floor(-34.51f,4.08f,124.17f);
    assert(SolaireState::playerHit(0,hp,p,&floor)==SolaireState::Hit::Dead);
    assert(p.souls()==1000 && p.enemyLootCount()==9 && !p.flag(50006000));
    for(unsigned i=0;i<9;++i)assert(std::fabs(p.enemyLoot(i)->position.y-floor.y)<.00001f);
    p.resetEnemyDefeats();p=reloadState(p);assert(p.enemyDefeated(6001)&&!SolaireState::present(p));
    assert(p.ensureSolaireTreasure()&&p.enemyLootCount()==9 && p.defeatEnemy(6001)==0);
    auto full=p;while(full.add(900000u+full.snapshot().goods_count,1)){}
    const auto revision=full.revision();assert(!full.collectEnemyLoot(4));
    assert(full.revision()==revision&&full.enemyLootCount()==9&&!full.flag(50006000));
    assert(full.quantity(ItemKind::Protector,160000)==0);full=reloadState(full);
    assert(full.enemyLootCount()==9&&!full.flag(50006001));
    assert(p.collectEnemyLoot(4)&&p.enemyLootCount()==0);
    for(const auto& item:solaire_loot::kSlots)
        assert(p.quantity(ItemKind(uint8_t(item.category)),item.item)==item.count);
    for(unsigned f:{50006000u,50006001u,50006002u,50000000u})assert(p.flag(f));
    p.resetEnemyDefeats();p=reloadState(p);assert(p.ensureSolaireTreasure());
    assert(p.enemyLootCount()==0 && p.souls()==1000 && p.defeatEnemy(6001)==0);
    // The existing gift flag excludes only the soapstone row, not the armor/weapons.
    auto gifted=fresh();assert(SolaireState::initialize(gifted));assert(gifted.add(100,1)&&gifted.setFlag(50000000));
    assert(SolaireState::playerHit(0,hp,gifted)==SolaireState::Hit::Dead&&gifted.enemyLootCount()==8);
    assert(gifted.collectEnemyLoot(0)&&gifted.quantity(100)==1);
    // EMEVD mandatory treasure restores an earlier checkpoint's unclaimed corpse,
    // without a second death/reward. Shared collected groups remain absent.
    auto prior=fresh();assert(prior.setFlag(1005)&&prior.setFlag(11010520));
    assert(prior.setFlag(50006000)&&prior.setFlag(50000000));
    assert(prior.ensureSolaireTreasure()&&prior.enemyLootCount()==4&&prior.souls()==0);
    auto flags=fresh();assert(SolaireState::initialize(flags));
    while(flags.setFlag(900000u+flags.snapshot().flags_count)){}
    const auto before=flags.revision();assert(SolaireState::playerHit(0,hp,flags)==SolaireState::Hit::Rejected);
    assert(flags.revision()==before&&!flags.flag(1005)&&!flags.enemyLootCount()&&!flags.souls());
    // Full ground-loot storage delays the source mandatory corpse, never death.
    auto crowded=fresh();assert(SolaireState::initialize(crowded));auto snapshot=crowded.snapshot();
    for(unsigned ri=0;ri<sourceLootRowCount() && snapshot.loot_count<ProgressionState::kMaxEnemyLoot;++ri) {
        const auto& row=sourceLootRow(ri);if(row.entity==6001 || !crowded.enemySoulReward(row.entity))continue;
        bool duplicate=false;for(unsigned i=0;i<snapshot.loot_count;++i)
            duplicate|=snapshot.loot[i].entity==row.entity&&snapshot.loot[i].lot==row.lot;
        if(duplicate)continue;
        for(unsigned si=0;si<row.count;++si) {
            const auto& item=sourceLootSlot(row,si);if(!item.item||!item.weight)continue;
            snapshot.loot[snapshot.loot_count++]={row.entity,row.lot,inventoryKey(ItemKind(uint8_t(item.category)),item.item),item.count,floor};
            bool known=false;for(unsigned i=0;i<snapshot.defeated_count;++i)known|=snapshot.defeated[i]==row.entity;
            if(!known)snapshot.defeated[snapshot.defeated_count++]=row.entity;
            break;
        }
    }
    assert(snapshot.loot_count==ProgressionState::kMaxEnemyLoot&&crowded.restore(snapshot));
    assert(SolaireState::playerHit(0,hp,crowded)==SolaireState::Hit::Dead&&crowded.flag(1005)&&crowded.souls()==1000);
    assert(crowded.enemyLootCount()==ProgressionState::kMaxEnemyLoot);crowded=reloadState(crowded);
    crowded.resetEnemyDefeats();assert(crowded.ensureSolaireTreasure());
    unsigned restored=0;for(unsigned i=0;i<crowded.enemyLootCount();++i)restored+=crowded.enemyLoot(i)->entity==6001;
    assert(restored==9&&crowded.souls()==1000&&!SolaireState::present(crowded));
}
int main(int argc,char**argv) {
    assert(argc==3);CharacterData data;assert(loadCharacter(argv[1],&data)==LoadError::None);
    assert(SolaireState::facing(0,{0,0,-1})>.999f && SolaireState::facing(0,{0,0,1})<-.999f);
    assert(SolaireState::facing(3.141592654f,{0,0,1})>.999f);
    assert(sourceHumanoidResourceReady(data,6001));
    assert(data.instance_count==1 && data.instances[0].entity_id==6001 && !strcmp(data.instances[0].name,"c0000_0002"));
    assert(std::fabs(data.instances[0].pos[0]+34.5089988708f)<.00001f);
    const auto* encounter=sourceHumanoidEncounter(6001);assert(encounter->profile.npc==6000 && encounter->profile.goal==6000);
    assert(humanoidProfile(6001)->sword_model==231);
    AnimationSystem anim;assert(anim.init());const int model=anim.registerModel(&data);assert(model>=0);
    const int clip=anim.findClip(model,7845);assert(clip>=0);auto h=anim.create(model);assert(h);
    AnimPlayParams play;play.loop=AnimLoop::Loop;assert(anim.play(h,clip,play));
    std::vector<Mat34> first(data.bone_count),skin(data.bone_count),last(data.bone_count);
    evaluatePose(data,clip,0,first.data(),skin.data());evaluatePose(data,clip,.7f,last.data(),skin.data());
    float motion=0;for(unsigned i=0;i<data.bone_count;++i)for(unsigned r=0;r<3;++r)for(unsigned c=0;c<4;++c)
        motion=std::fmax(motion,std::fabs(first[i].m[r][c]-last[i].m[r][c]));
    assert(motion>.00001f);anim.shutdown();
    OscarDialogueBank bank;assert(bank.loadFile(argv[2]) && bank.count()==46);
    ProgressionState p=fresh();assert(SolaireState::initialize(p)&&p.flag(1000)&&SolaireState::canTalk(p));
    auto revision=p.revision();assert(SolaireState::initialize(p)&&p.revision()==revision);
    SolaireDialogue d;assert(d.interact(p)&&d.state()==14);d.cancel();assert(!p.flag(71010050));
    assert(d.interact(p));finish(d,p,bank);assert(p.flag(71010050)&&!d.active());
    assert(d.interact(p)&&d.state()==17);finish(d,p,bank);assert(d.choice()&&d.state()==30);
    assert(d.choose(false,p)&&p.flag(71010054)&&d.state()==32);finish(d,p,bank);
    assert(d.interact(p)&&d.state()==23);finish(d,p,bank);assert(d.choose(true,p));
    assert(d.state()==31&&p.flag(71010052));finish(d,p,bank);assert(d.state()==36);
    assert(d.choose(false,p)&&d.state()==40);finish(d,p,bank);
    assert(d.interact(p)&&d.state()==38);finish(d,p,bank);assert(d.choose(true,p)&&d.state()==37);
    assert(!p.has(100));finish(d,p,bank);assert(d.state()==19&&p.quantity(100)==1&&p.flag(11010591)&&p.flag(50000000));
    assert(p.flag(1001)&&!p.flag(1000));finish(d,p,bank);assert(!d.active()&&p.flag(71010056)&&p.flag(11010590));
    // Repeat talk, re-entry and rest preserve the one gift.
    AsylumSaveData save;save.progression=p.snapshot();std::vector<uint8_t> bytes(AsylumSaveCodec::kMaxEncodedBytes);
    const auto count=AsylumSaveCodec::encode(save,bytes.data(),bytes.size());assert(count&&bytes[4]==AsylumSaveCodec::kVersion);
    AsylumSaveData decoded;assert(AsylumSaveCodec::decode(bytes.data(),count,&decoded));ProgressionState reload;
    assert(reload.restore(decoded.progression)&&reload.snapshot().version==ProgressionState::Snapshot{}.version);
    assert(SolaireState::initialize(reload));reload.resetEnemyDefeats();assert(reload.quantity(100)==1&&SolaireState::canTalk(reload));
    assert(d.interact(reload)&&d.state()==21);finish(d,reload,bank);assert(reload.quantity(100)==1);
    // Existing state/range and source absences are never overwritten by common50.
    for(unsigned state:{1002u,1005u,1006u,1010u,1029u}) {
        auto absent=fresh();assert(absent.setFlag(state));assert(SolaireState::initialize(absent));
        assert(absent.flag(state)&&!absent.flag(1000)&&!SolaireState::present(absent));
    }
    auto no_init=fresh();assert(no_init.setFlag(909)&&SolaireState::initialize(no_init)&&!no_init.flag(1000));
    for(unsigned flag:{11015100u,11015900u,11015102u}) {
        auto absent=p;assert(absent.setFlag(flag));assert(!SolaireState::present(absent));
    }
    auto relocated=fresh();assert(relocated.setFlag(1008)&&relocated.setFlag(11510594));
    assert(SolaireState::initialize(relocated)&&relocated.flag(1007)&&!SolaireState::canTalk(relocated));
    auto hostile=fresh();assert(SolaireState::initialize(hostile));
    const float hp=sourceHumanoidEncounter(6001)->profile.hp;
    combatPersistence(hp);
    assert(SolaireState::playerHit(hp,hp,hostile)==SolaireState::Hit::Neutral);
    assert(SolaireState::playerHit(hp*.8f,hp,hostile)==SolaireState::Hit::Hostile);
    assert(hostile.flag(1004)&&hostile.flag(11010510)&&!SolaireState::canTalk(hostile));
    assert(SolaireState::playerHit(0,hp,hostile)==SolaireState::Hit::Dead);
    assert(hostile.flag(1005)&&hostile.flag(11010520)&&hostile.souls()==1000);
    hostile.resetEnemyDefeats();assert(hostile.enemyDefeated(6001)&&!SolaireState::present(hostile));
    assert(hostile.defeatEnemy(6001)==0&&hostile.souls()==1000);
    // Full inventory/flag storage cannot partially award the gift or progress.
    auto full=fresh();assert(SolaireState::initialize(full));SolaireDialogue pending;
    assert(full.setFlag(71010050)&&full.setFlag(71010053));assert(pending.interact(full)&&pending.state()==37);
    while(full.add(900000u+full.snapshot().goods_count,1)){}
    revision=full.revision();assert(!pending.advance(full,1)&&pending.state()==37&&full.revision()==revision&&!full.flag(11010591)&&!full.has(100));
    freeCharacter(&data);
    printf("Solaire source appearance/7845 motion=%.8f, presence/absence, yes/no/repeat, atomic gift, death, codec10/12/rest/reload PASS\n",motion);
}

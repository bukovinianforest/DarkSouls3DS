#include "gameplay/progression/level_up_service.h"
#include "fixtures/leveling_legacy_save.h"
#include "gameplay/progression/bonfire_menu.h"
#include "gameplay/combat/equipment_combat.h"
static void leveling_regression() {
    ProgressionState state;state.newGame();state.initializeKnightEquipment();state.setFlag(kAsylumCompletionFlag);
    BonfireController().interact(1811960,state);state.addSouls(1000000);
    const auto original=state.stats();CHECK(original.valid() && original.level==5);
    CHECK(original.sourceHp()==659 && original.maxStamina()==91 && original.maxEquipLoad()==50);
    CHECK(original.attunementSlots()==1 && original.naturalDefense()==20);
    auto res=original;res.values[5]=40;res.level+=30;
    CHECK(res.naturalDefense()>original.naturalDefense());
    CHECK(res.naturalDefense(2)>original.naturalDefense(2));
    CHECK(original.naturalDefense(0,20)>original.naturalDefense());
    auto att=original;att.values[1]=50;att.level+=40;CHECK(att.attunementSlots()==10);
    ProgressionState poor;poor.newGame();poor.setFlag(kAsylumCompletionFlag);BonfireController().interact(1811960,poor);
    LevelUpService noFunds;CHECK(noFunds.begin(poor,1811960));noFunds.adjust(Attribute::Vitality,1);
    CHECK(noFunds.commit(poor)==LevelUpService::Result::InsufficientSouls && poor.stats()==original && poor.souls()==0);
    LevelUpService level;CHECK(!level.begin(state,123));CHECK(level.begin(state,1811960));
    CHECK(level.commit(state)==LevelUpService::Result::NoChanges);
    CHECK(level.adjust(Attribute::Endurance,1)==LevelUpService::Result::Ready);
    CHECK(level.cost()==741 && state.stats()==original && level.preview().maxStamina()==93);
    CHECK(level.preview().maxEquipLoad()==51);
    const auto souls=state.souls();CHECK(level.commit(state)==LevelUpService::Result::Applied);
    CHECK(state.souls()==souls-741 && state.stats().level==6 && state.stats().values[2]==11);
    CHECK(level.commit(state)==LevelUpService::Result::Closed && state.souls()==souls-741);
    CHECK(level.begin(state,1811960));level.adjust(Attribute::Vitality,1);level.cancel();CHECK(state.stats().values[0]==14);
    CHECK(level.begin(state,1811960));level.adjust(Attribute::Vitality,1);state.addSouls(1);
    CHECK(level.commit(state)==LevelUpService::Result::Stale && state.stats().values[0]==14);
    CHECK(level.begin(state,1811960));level.adjust(Attribute::Endurance,1);level.adjust(Attribute::Strength,1);
    const auto cost=level.cost();CHECK(cost==leveling_source::kLevelCost[7]+leveling_source::kLevelCost[8]);
    level.adjust(Attribute::Endurance,-1);CHECK(level.cost()==leveling_source::kLevelCost[7]);
    CHECK(level.adjust(Attribute::Endurance,-1)==LevelUpService::Result::Limit);level.cancel();
    CHECK(level.begin(state,1811960));
    for(unsigned i=state.stats().values[2];i<22;++i)CHECK(level.adjust(Attribute::Endurance,1)==LevelUpService::Result::Ready);
    CHECK(equippedWeightClass(201000,1452000,original)==3);
    CHECK(equippedWeightClass(201000,1452000,level.preview())==2);
    CHECK(level.commit(state)==LevelUpService::Result::Applied);
    TestWorld w;w.floor();w.bind();CharacterController player;player.setStart({0,0,0},0,w.col());
    CHECK(player.setResourceMaximums(original.maxHealth(),float(original.maxStamina())));
    player.damage(20);const auto beforeHp=player.health();
    CharacterStats stronger=state.stats();++stronger.values[0];++stronger.level;
    CHECK(player.setResourceMaximums(stronger.maxHealth(),float(stronger.maxStamina())));
    CHECK(std::fabs(player.health()-(beforeHp+stronger.maxHealth()-original.maxHealth()))<1e-4f);
    player.heal(1000);CHECK(player.health()==stronger.maxHealth() && player.maxHealth()>100);
    CHECK(player.maxStamina()==stronger.maxStamina());
    CharacterController dead;dead.setStart({},0,w.col());dead.damage(1000);
    CHECK(dead.setResourceMaximums(stronger.maxHealth(),float(stronger.maxStamina())) && dead.health()==0);
    CombatSettings combat;applyKnightResources(state.weapon(),state.shield(),&combat,state.stats());player.setCombatSettings(combat);
    player.setStart({0,0,0},0,w.col()); // damage test left a stagger; actions must not bypass it
    CharacterController::ActionClip debit;debit.clip_id=1;debit.duration=1;debit.stamina_cost=30;debit.source_stamina=true;
    const float sp=player.stamina();CHECK(player.startAction(debit,player.position(),player.yaw()));CHECK(player.stamina()==sp-30);player.cancelAction(1);
    const auto baseAttack=equippedKnightAttack(201000,233000,original);
    auto str=original;++str.values[3];++str.level;CHECK(equippedKnightAttack(201000,233000,str).damage>baseAttack.damage);
    auto dex=original;++dex.values[4];++dex.level;CHECK(equippedKnightArrow(1200000,2000000,dex).damage>equippedKnightArrow(1200000,2000000,original).damage);
    AsylumSaveData save;save.progression=state.snapshot();uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];
    const auto size=AsylumSaveCodec::encode(save,bytes,sizeof(bytes));CHECK(size>0);
    AsylumSaveData decoded;CHECK(AsylumSaveCodec::decode(bytes,size,&decoded));CHECK(decoded.progression.stats==state.stats());
    ProgressionState restored;CHECK(restored.restore(decoded.progression));CHECK(restored.stats()==state.stats() && restored.souls()==state.souls());
    // The transaction remains committed when a persistence attempt fails; retry does not charge twice.
    const auto committedSouls=state.souls();
    CHECK(!AsylumSaveCodec::saveFile("/dev/null/leveling-save.bin",save));
    CHECK(state.souls()==committedSouls && state.stats()==save.progression.stats);
    char savePath[]="/tmp/ds3ds-leveling-XXXXXX";const int fd=mkstemp(savePath);CHECK(fd>=0);
    if(fd>=0){close(fd);std::remove(savePath);CHECK(AsylumSaveCodec::saveFile(savePath,save));
        CHECK(AsylumSaveCodec::loadFile(savePath,&decoded));CHECK(decoded.progression.stats==state.stats());
        CHECK(decoded.progression.souls==committedSouls);std::remove(savePath);}
    auto invalid=state.snapshot();invalid.stats.level++;CHECK(!restored.restore(invalid));invalid=state.snapshot();invalid.stats.values[2]=100;CHECK(!restored.restore(invalid));
    CHECK(AsylumSaveCodec::decode(kLevelingLegacyV7,sizeof(kLevelingLegacyV7),&decoded));
    CHECK(restored.restore(decoded.progression) && restored.stats()==original);
    auto legacy=state.snapshot();legacy.version=9;legacy.stats=stronger;legacy.consumable=201;CHECK(restored.restore(legacy));CHECK(restored.stats()==original);
    for(unsigned n=0;n<size;++n)CHECK(!AsylumSaveCodec::decode(bytes,n,&decoded));
    // Seated lifecycle across many loops: no transient idle, input leak or forced movement.
    CharacterController::ActionClip enter,seated,reverse,kindle,leave;
    enter.clip_id=7700;enter.duration=.5f;seated.clip_id=7701;seated.duration=.25f;
    reverse.clip_id=7697;reverse.duration=7;kindle.clip_id=7699;kindle.duration=7;leave.clip_id=7702;leave.duration=.5f;
    BonfireMenu menu;CHECK(menu.configure(reverse,seated,kindle,leave));CHECK(menu.configureEnter(enter));
    CHECK(menu.open(1811960,state,player));CHECK(player.actionClipId()==7700 && menu.stage()==BonfireMenu::Stage::Entering);
    PlayerInput input{};
    for(unsigned i=0;i<40;++i){player.update(input,0,1.f/60,w.col());menu.update(1.f/60,player,state);}
    CHECK(menu.stage()==BonfireMenu::Stage::Actions && player.actionClipId()==7701);
    const auto position=player.position();menu.choose(2,state,&player);CHECK(menu.stage()==BonfireMenu::Stage::Leveling);
    for(unsigned i=0;i<900;++i){player.update(input,0,1.f/60,w.col());menu.update(1.f/60,player,state);CHECK(player.actionClipId()==7701);CHECK(player.actionClipTime()>=0 && player.actionClipTime()<1);}
    CHECK(length(player.position()-position)<.001f);menu.back(&player);CHECK(menu.stage()==BonfireMenu::Stage::Actions);
    menu.back(&player);CHECK(player.actionClipId()==7702 && menu.stage()==BonfireMenu::Stage::Leaving);
    for(unsigned i=0;i<40;++i){player.update(input,0,1.f/60,w.col());menu.update(1.f/60,player,state);}
    CHECK(!menu.active() && player.state()==CharacterState::Idle);
    CHECK(menu.open(1811960,state,player));menu.interrupt(player);CHECK(!menu.active() && player.actionClipId()==0);
    // Complete bounded range, exact marginal cost and stat caps; no wraparound.
    CHECK(level.begin(state,1811960));
    uint64_t total=0;for(unsigned i=state.stats().level+1;i<=leveling_source::kMaxLevel;++i)total+=leveling_source::kLevelCost[i];
    for(unsigned i=0;i<8;++i)while(level.preview().values[i]<99)CHECK(level.adjust(Attribute(i),1)==LevelUpService::Result::Ready);
    CHECK(level.cost()==total && level.preview().valid() && level.preview().maxStamina()==160);
    CHECK(level.adjust(Attribute::Vitality,1)==LevelUpService::Result::Limit);
    CHECK(level.commit(state)==LevelUpService::Result::InsufficientSouls);level.cancel();
}

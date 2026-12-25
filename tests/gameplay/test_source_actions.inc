#include "fixtures/legacy_ammo_save.h"
// New source-window/ritual/ammo checks; reuses this executable's flat World fixture.
static void sourceGradients(const CharacterData& data) {
    float load=-1;
    for(float ratio:{0.f,.125f,.25f,.375f,.5f,.75f,1.f,1.01f}) {
        const float expected=ratio>1?0:ratio>.5f?(ratio-.5f)/.5f:ratio>.25f?(ratio-.25f)/.25f:ratio/.25f;
        CHECK(compressedEquipmentLoad(ratio,1,&load) && load==expected);
    }
    CHECK(compressedEquipmentLoad(std::nextafter(.25f,1.f),1,&load)&&load<.000001f);
    CHECK(compressedEquipmentLoad(std::nextafter(.5f,1.f),1,&load)&&load<.000001f);
    CHECK(!compressedEquipmentLoad(-1,1,&load)&&!compressedEquipmentLoad(1,0,&load));
    CHECK(!compressedEquipmentLoad(1,1,nullptr)&&!compressedEquipmentLoad(INFINITY,1,&load));
    const auto knight=equippedActionInputs(202000,1452000);
    CHECK((knight.known&2) && std::fabs(knight.values[1]-.24f)<1e-6f);
    CHECK(std::fabs(equippedActionInputs(202000,1454000).values[1]-.26f)<1e-6f);
    CHECK(!(equippedActionInputs(123456,1452000).known&2));
    CHECK(!(equippedActionInputs(202000,123456).known&2));
    // Every cached action rebuilt on an equipment change must remain bindable.
    for(uint32_t shield:{0u,1452000u,1454000u,1456000u}) {
        const auto current=equippedActionInputs(202000,shield);
        for(uint32_t id:{700u,701u,702u,703u,110u,2000u,7585u,7586u,7587u,233000u,533300u}) {
            const int i=clipIndex(data,id);CHECK(i>=0);if(i<0)continue;
            CharacterController::ActionClip action;action.duration=data.anims[i].duration;
            CHECK(sourceActionWindows(data,unsigned(i),&action,current,true));
            if(id==700) {
                float begin=100;
                for(unsigned j=0;j<action.window_count;++j)if(action.windows[j].gate==action.Attack)
                    begin=std::fmin(begin,action.windows[j].start);
                CHECK(std::fabs(begin-(.7f+.1f*current.values[1]))<1e-6f);
            }
        }
    }
    SourceActionInputs unknown,inputs=equippedActionInputs(202000);
    CHECK((inputs.known&4) && inputs.values[2]==0);
    CHECK(!inputs.set(6,0) && !inputs.set(1,std::numeric_limits<float>::quiet_NaN()));
    dsf::TaeEvent event{};event.type=300;event.start=1;event.end=2;event.param_size=16;
    auto params=[&](int16_t type,float from,float to) {
        const int16_t output=4;std::memcpy(event.params,&output,2);std::memcpy(event.params+2,&type,2);
        std::memcpy(event.params+4,&from,4);std::memcpy(event.params+8,&to,4);
    };
    CharacterController::ActionClip::Window w;
    params(2,0,1);CHECK(sourceGradientWindow(event,unknown,1,&w) && !w.gate);
    CHECK(sourceGradientWindow(event,inputs,1,&w) && w.gate==1 && w.start==1 && w.end==2 && w.start_exclusive);
    CHECK(inputs.set(2,.5f));CHECK(sourceGradientWindow(event,inputs,1,&w) && w.start==1.5f && w.start_exclusive);
    CHECK(inputs.set(2,1));CHECK(sourceGradientWindow(event,inputs,1,&w) && !w.gate);
    params(2,1,0);CHECK(inputs.set(2,.25f));
    CHECK(sourceGradientWindow(event,inputs,1,&w) && w.start==1 && w.end==1.75f && !w.start_exclusive);
    params(2,.5f,.5f);CHECK(sourceGradientWindow(event,inputs,1,&w) && w.start==1 && w.end==2);
    CHECK(inputs.set(2,.5f));CHECK(sourceGradientWindow(event,inputs,1,&w) && !w.gate);
    params(2,0,std::numeric_limits<float>::infinity());CHECK(!sourceGradientWindow(event,inputs,1,&w));
    params(2,0,1);event.end=event.start;CHECK(!sourceGradientWindow(event,inputs,1,&w));event.end=2;
    event.param_size=8;CHECK(!sourceGradientWindow(event,inputs,1,&w));event.param_size=16;
    params(3,0,1);CHECK(sourceGradientWindow(event,inputs,1,&w) && !w.gate);
    params(1,0,1);CHECK(sourceGradientWindow(event,knight,1,&w) && w.gate==1 &&
                       std::fabs(w.start-1.24f)<1e-6f && w.start_exclusive);
    params(0,0,1);CHECK(sourceGradientWindow(event,inputs,1,&w) && w.start==1 && w.start_exclusive);
    World world;CharacterController player;player.setStart({},0,&world.collision);
    CharacterController::ActionClip clip;clip.clip_id=233000;const int index=clipIndex(data,233000);CHECK(index>=0);
    clip.duration=data.anims[index].duration;
    CHECK(sourceActionWindows(data,unsigned(index),&clip,equippedActionInputs(202000)));
    CHECK(player.startAction(clip,{},0));
    for(unsigned i=0;i<39;++i)player.update({},0,1.f/60,&world.collision);
    CHECK(!player.canChain());
    for(unsigned i=0;i<3;++i)player.update({},0,1.f/60,&world.collision);
    CHECK(player.canChain() && !player.canTransition(clip.Guard) && !player.canTransition(clip.Move));
    CHECK(player.cancelAction(clip.clip_id));
}
static void sourceActions(const CharacterData& data) {
    sourceGradients(data);
    World world(true);CharacterController p;p.setStart({},0,&world.collision);
    CharacterController::ActionClip clip;
    int index=clipIndex(data,233000);CHECK(index>=0);
    clip.clip_id=233000;clip.duration=data.anims[index].duration;
    CHECK(sourceActionWindows(data,unsigned(index),&clip));
    CHECK(clip.source_windows && clip.window_count>0);
    CHECK(p.startAction(clip,p.position(),0));
    CHECK(!p.canTransition(clip.Attack) && !p.canTransition(clip.Move));
    for(int i=0;i<48;++i)p.update({},0,1.0f/60,&world.collision);
    CHECK(p.canTransition(clip.Attack) && !p.canTransition(clip.Move));
    CHECK(!p.canTransition(clip.Guard) && !p.canTransition(clip.Evade));
    PlayerInput move;move.move_z=1;p.update(move,0,1.0f/60,&world.collision);
    CHECK(p.state()==CharacterState::Acting);
    CHECK(p.cancelAction(233000));CHECK(!p.cancelAction(233000));
    p.setStart({},0,&world.collision);CHECK(p.startAction(clip,p.position(),0));
    for(int i=0;i<61;++i)p.update({},0,1.0f/60,&world.collision);
    CHECK(p.canTransition(clip.Guard) && !p.canTransition(clip.Move));
    PlayerInput guard;guard.guard=true;p.update(guard,0,1.0f/60,&world.collision);
    CHECK(p.state()==CharacterState::Idle && p.guarding());
    auto invalid=clip;invalid.windows[0].end=clip.duration+1;
    CHECK(!p.startAction(invalid,p.position(),0));
    auto state=inventory();CHECK(!state.selectAmmo(2001000));
    CHECK(state.add(inventoryKey(ItemKind::Weapon,2001000),5));CHECK(state.selectAmmo(2001000));
    CHECK(state.ammo()==2001000 && state.cycleAmmo(bow_source::AmmoKind::Arrow) && state.ammo()==2000000);
    CHECK(!state.selectAmmo(2005000));
    CHECK(state.selectAmmo(2001000));
    CHECK(equippedKnightArrow(state.weapon(),state.ammo()).source_physical!=equippedKnightArrow(state.weapon(),2000000).source_physical);
    AsylumSaveData save;save.progression=state.snapshot();uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];
    const auto count=AsylumSaveCodec::encode(save,bytes,sizeof(bytes));CHECK(count>0);
    AsylumSaveData loaded;CHECK(AsylumSaveCodec::decode(bytes,count,&loaded));
    ProgressionState restored;CHECK(restored.restore(loaded.progression));CHECK(restored.ammo()==2001000);
    // Immutable historical bytes: generating "old" saves by truncating the latest
    // encoder became invalid when Firelink added map IDs and a third bonfire.
    CHECK(AsylumSaveCodec::decode(kLegacyAmmoV5,sizeof(kLegacyAmmoV5),&loaded));
    CHECK(restored.restore(loaded.progression) && restored.ammo()==2000000);
    CHECK(restored.currentMap()==1801 && restored.quantity(inventoryKey(ItemKind::Weapon,2001000))==5);
    CHECK(restored.snapshot().recovery_map==1801 && restored.snapshot().kindling[2]==0);
    CHECK(AsylumSaveCodec::decode(kLegacyAmmoV6,sizeof(kLegacyAmmoV6),&loaded));
    CHECK(restored.restore(loaded.progression) && restored.ammo()==2001000);
    CHECK(restored.currentMap()==1801 && restored.quantity(inventoryKey(ItemKind::Weapon,2000000))==3);
    bytes[count-1]^=1;CHECK(!AsylumSaveCodec::decode(bytes,count,&loaded));
    auto legacy=state.snapshot();legacy.version=7;legacy.ammo=123;legacy.consumable=201;
    CHECK(restored.restore(legacy));CHECK(restored.ammo()==2000000);
    CHECK(state.add(500,3));CHECK(state.consumeResourceItem(500).consumed);
    CHECK(state.humanity()==1);CHECK(state.setFlag(kAsylumCompletionFlag));CHECK(state.add(201,5));
    CHECK(BonfireController().interact(1811960,state)==BonfireController::Result::Rested);
    CharacterController::ActionClip reverse,seated,kindle,leave;
    index=clipIndex(data,bonfire_source::kReverseClip);CHECK(index>=0);
    reverse.clip_id=bonfire_source::kReverseClip;reverse.duration=data.anims[index].duration;
    CHECK(sourceActionWindows(data,unsigned(index),&reverse));
    index=clipIndex(data,bonfire_source::kSeatedClip);CHECK(index>=0);
    seated.clip_id=bonfire_source::kSeatedClip;seated.duration=data.anims[index].duration;
    index=clipIndex(data,bonfire_source::kKindleClip);CHECK(index>=0);
    kindle.clip_id=bonfire_source::kKindleClip;kindle.duration=data.anims[index].duration;
    CHECK(sourceActionWindows(data,unsigned(index),&kindle));
    index=clipIndex(data,bonfire_source::kLeaveClip);CHECK(index>=0);
    leave.clip_id=bonfire_source::kLeaveClip;leave.duration=data.anims[index].duration;
    CHECK(sourceActionWindows(data,unsigned(index),&leave));
    BonfireMenu menu;CHECK(menu.configure(reverse,seated,kindle,leave));
    p.setStart({},0,&world.collision);CHECK(menu.open(1811960,state));
    CHECK(menu.choose(0,state,&p)==BonfireMenu::Result::Ready);
    CHECK(menu.choose(0,state,&p)==BonfireMenu::Result::Ready);
    CHECK(menu.stage()==BonfireMenu::Stage::Performing && !state.human());
    for(unsigned i=0;i<100;++i){p.update({},0,1.0f/60,&world.collision);menu.update(1.0f/60,p,state);}
    CHECK(p.invulnerable());menu.interrupt(p);CHECK(state.humanity()==1 && !state.human());
    CHECK(p.state()==CharacterState::Idle);
    CHECK(menu.open(1811960,state));menu.choose(0,state,&p);menu.choose(0,state,&p);
    for(unsigned i=0;i<209;++i){p.update({},0,1.0f/60,&world.collision);menu.update(1.0f/60,p,state);}
    CHECK(!state.human());
    for(unsigned i=0;i<3;++i){p.update({},0,1.0f/60,&world.collision);menu.update(1.0f/60,p,state);}
    CHECK(state.human() && state.humanity()==0);
    for(unsigned i=0;i<190;++i){p.update({},0,1.0f/60,&world.collision);menu.update(1.0f/60,p,state);}
    CHECK(menu.stage()==BonfireMenu::Stage::Notice && p.actionClipId()==7701);
    const auto revision=state.revision();menu.choose(0,state,&p);CHECK(state.revision()==revision);
    CHECK(p.actionClipId()==7701); // menu navigation preserves the seated loop
    CHECK(state.consumeResourceItem(500).consumed);CHECK(state.humanity()==1);
    menu.choose(1,state,&p);menu.choose(0,state,&p);
    CHECK(menu.stage()==BonfireMenu::Stage::Performing && p.actionClipId()==7699);
    CHECK(menu.choose(0,state,&p)==BonfireMenu::Result::Locked); // rapid input cannot spend
    menu.back(&p);CHECK(menu.stage()==BonfireMenu::Stage::Performing);
    for(unsigned i=0;i<219;++i){p.update({},0,1.0f/60,&world.collision);menu.update(1.0f/60,p,state);}
    CHECK(state.humanity()==1 && state.bonfireLevel(1811960)==1 && state.quantity(201)==5);
    // External interruption before the source message spends nothing.
    menu.interrupt(p);CHECK(state.humanity()==1 && p.state()==CharacterState::Idle);
    CHECK(menu.open(1811960,state));menu.choose(1,state,&p);menu.choose(0,state,&p);
    for(unsigned i=0;i<221;++i){p.update({},0,1.0f/60,&world.collision);menu.update(1.0f/60,p,state);}
    CHECK(state.humanity()==0 && state.bonfireLevel(1811960)==2 && state.quantity(201)==10 && state.estusCapacity()==10);
    const auto kindle_revision=state.revision();
    for(unsigned i=0;i<190;++i){p.update({},0,1.0f/60,&world.collision);menu.update(1.0f/60,p,state);}
    CHECK(state.revision()==kindle_revision && menu.result()==BonfireMenu::Result::Kindled);
    CHECK(menu.stage()==BonfireMenu::Stage::Notice && p.actionClipId()==7701);
    menu.back(&p);menu.back(&p);
    CHECK(menu.stage()==BonfireMenu::Stage::Leaving && p.actionClipId()==7702);
    CHECK(menu.choose(1,state,&p)==BonfireMenu::Result::Locked);
    for(unsigned i=0;i<170;++i){p.update({},0,1.0f/60,&world.collision);menu.update(1.0f/60,p,state);}
    CHECK(!menu.active() && p.state()==CharacterState::Idle && state.revision()==kindle_revision);
    CHECK(!state.flag(4079) && !state.flag(4083) && !state.flag(4084));
    // Interruption after commit cannot refund/reapply the completed action.
    auto extra=state.snapshot();extra.kindling[0]=extra.kindling[1]=0;
    CHECK(state.restore(extra));CHECK(state.consumeResourceItem(500).consumed);
    CHECK(menu.open(1811960,state));menu.choose(1,state,&p);menu.choose(0,state,&p);
    for(unsigned i=0;i<221;++i){p.update({},0,1.0f/60,&world.collision);menu.update(1.0f/60,p,state);}
    const auto after=state.snapshot();menu.interrupt(p);
    CHECK(!menu.active() && state.humanity()==0 && state.bonfireLevel(1811960)==2);
    CHECK(after.humanity==state.humanity());
    // New seated entry uses the actual converted clip length and the same action clock.
    CharacterController::ActionClip enter;index=clipIndex(data,7700);CHECK(index>=0);
    if(index>=0){enter.clip_id=7700;enter.duration=data.anims[index].duration;
        CHECK(menu.configureEnter(enter));p.setStart({},0,&world.collision);
        CHECK(menu.open(1811960,state,p));
        for(unsigned i=0;i<180;++i){p.update({},0,1.f/60,&world.collision);menu.update(1.f/60,p,state);}
        CHECK(menu.stage()==BonfireMenu::Stage::Actions && p.actionClipId()==7701);menu.interrupt(p);}
    BowAim aim;CHECK(aim.update(true,true,{},0,0,0,0,1.0f/30,world.query));
    CHECK(std::isfinite(aim.eye().x) && aim.target().z>=-3.001f); // wall clips sight ray
    const auto yaw=aim.yaw();CHECK(aim.update(true,true,{},0,0,1,1,1.0f/30,world.query));
    CHECK(aim.yaw()<yaw && aim.pitch()>0);
    CHECK(!aim.update(false,true,{},0,0,0,0,1.0f/30,world.query) && !aim.active());
}

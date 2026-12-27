// Combat fixtures spend stamina through the real action API, never by mutation.
static void commitmentRepro() {
    World w;CharacterController p;p.setStart({},0,&w.collision);
    using Clip=CharacterController::ActionClip;
    Clip attack;attack.clip_id=233000;attack.duration=2;attack.stamina_cost=90;
    attack.source_windows=true;attack.window_count=1;attack.windows[0]={0,2,Clip::Evade};
    CHECK(p.startAction(attack,{},0));CHECK(p.stamina()==10);
    PlayerInput roll;roll.roll=true;
    p.update(roll,0,1.f/60,&w.collision);
    CHECK(p.state()==CharacterState::Acting && p.actionClipId()==233000 && p.stamina()==10);
    PlayerInput jump;jump.jump=true;
    p.update(jump,0,1.f/60,&w.collision);
    CHECK(p.state()==CharacterState::Acting); // no run history, no free cancel
    p.setStart({},0,&w.collision);
    PlayerInput guard;guard.guard=true;
    for(int i=0;i<12;++i)p.update(guard,0,1.f/60,&w.collision);
    CHECK(p.guardUp());attack.stamina_cost=0;
    CHECK(p.startAction(attack,{},0));CHECK(!p.guarding());
    CHECK(p.hit({10,{0,0,-1}})==HitResult::Staggered);
    // Admission and execution must use the same age AFTER this fixed tick.
    // At the run-history boundary, rounding must never release Acting for free.
    for(int delay=18;delay<=24;++delay) {
        p.setStart({},0,&w.collision);
        PlayerInput run;run.run=true;run.move_z=1;
        p.update(run,0,1.f/60,&w.collision);p.update(run,0,1.f/60,&w.collision);
        CHECK(p.startAction(attack,p.position(),0));
        for(int i=0;i<delay;++i)p.update({},0,1.f/60,&w.collision);
        const float stamina=p.stamina();p.update(jump,0,1.f/60,&w.collision);
        CHECK(p.state()==CharacterState::Acting || p.state()==CharacterState::Jumping);
        CHECK(p.state()==CharacterState::Acting || p.stamina()==stamina-p.settings().jump_cost);
    }
}

static void sourceRolls(const CharacterData& c) {
    using Clip=CharacterController::ActionClip;
    for(uint32_t id:{700u,701u,702u,703u}) {
        World w;CharacterController p;p.setStart({},0,&w.collision);
        const int index=clipIndex(c,id);CHECK(index>=0);if(index<0)continue;
        Clip gates;gates.duration=c.anims[index].duration;
        CHECK(sourceActionWindows(c,index,&gates));
        CharacterController::EvadeClip e;e.clip_id=id;e.duration=gates.duration;e.count=2;
        e.distance[1]=1;e.source_windows=true;e.window_count=gates.window_count;
        for(unsigned i=0;i<e.window_count;++i)e.windows[i]=gates.windows[i];
        CHECK(p.setEvadeClips(&e,1)==1);
        PlayerInput roll;roll.roll=true;p.update(roll,0,1.f/60,&w.collision);
        CHECK(p.state()==CharacterState::Rolling && p.stamina()==75 && p.invulnerable());
        const float hp=p.health();CHECK(p.hit({10,{0,0,-1}})==HitResult::Ignored && p.health()==hp);
        for(int i=0;i<21;++i)p.update({},0,1.f/60,&w.collision);
        CHECK(p.invulnerable());p.update({},0,1.f/60,&w.collision);
        CHECK(!p.invulnerable());CHECK(!p.canChain());
        Clip attack;attack.clip_id=233000;attack.duration=2;attack.stamina_cost=15;
        CHECK(!p.startAction(attack,p.position(),0));
        PlayerInput move;move.move_z=1;
        while(p.stateTime()<.75f)p.update(move,0,1.f/60,&w.collision);
        CHECK(p.state()==CharacterState::Rolling); // no 98%-motion early recovery
        while(p.stateTime()<.82f)p.update({},0,1.f/60,&w.collision);
        CHECK(p.canChain() && p.canTransition(Clip::Guard) && p.canTransition(Clip::Evade));
        CHECK(p.startAction(attack,p.position(),0));CHECK(p.stamina()==60);
        e.distance[0]=NAN;CHECK(p.setEvadeClips(&e,1)==0);
    }
}

static void sourceGuardBreak(const CharacterData& c) {
    using Clip=CharacterController::ActionClip;
    World w;CharacterController p;p.setStart({},0,&w.collision);
    Clip reaction;reaction.clip_id=110;const int a=clipIndex(c,110);CHECK(a>=0);if(a<0)return;
    reaction.duration=c.anims[a].duration;
    CHECK(sourceActionWindows(c,a,&reaction));CHECK(p.setReactionClip(HitResult::GuardBroken,reaction));
    CHECK(!p.setReactionClip(HitResult::Killed,reaction));
    PlayerInput guard;guard.guard=true;for(int i=0;i<12;++i)p.update(guard,0,1.f/60,&w.collision);
    CHECK(p.hit({1,{0,0,-1},false,150})==HitResult::GuardBroken);
    CHECK(!p.guardUp() && p.stamina()==0 && !p.invulnerable());
    Clip attack;attack.duration=1;attack.clip_id=233000;
    CHECK(!p.startAction(attack,p.position(),0));
    for(int i=0;i<33;++i)p.update({},0,1.f/60,&w.collision);
    CHECK(!p.canTransition(Clip::Attack));
    for(int i=0;i<3;++i)p.update({},0,1.f/60,&w.collision);
    CHECK(p.canTransition(Clip::Attack) && !p.canTransition(Clip::Guard));
    CHECK(p.startAction(attack,p.position(),0));
}

static void bufferedCommitment() {
    using Command=CombatInputBuffer::Command;using Clip=CharacterController::ActionClip;
    unsigned starts[3]{};
    for(int batch=1;batch<=3;++batch) { // 60/30/20 Hz render batches, same 60 Hz controller
        World w;CharacterController p;p.setStart({},0,&w.collision);
        Clip action;action.clip_id=233000;action.duration=1;action.source_windows=true;
        action.window_count=1;action.windows[0]={.3f,1,Clip::Attack};
        CHECK(p.startAction(action,{},0));CombatInputBuffer input;
        input.submit(Command::Light);input.submit(Command::Heavy); // replaces, never adds a second command
        unsigned ticks=0;
        for(unsigned frame=0;frame<60/unsigned(batch);++frame)for(int step=0;step<batch;++step) {
            if(input.command()!=Command::None && p.startAction(action,p.position(),0)) {
                CHECK(input.command()==Command::Heavy);input.clear();starts[batch-1]=ticks;
            }
            p.update({},0,1.f/60,&w.collision);input.advance(1.f/60);++ticks;
        }
        CHECK(input.command()==Command::None && starts[batch-1]>0 && starts[batch-1]<24);
        input.submit(Command::Roll);for(int i=0;i<24;++i)input.advance(1.f/60);
        CHECK(input.command()==Command::None);
        input.submit(Command::Item,201);CHECK(input.item()==201);input.clear();
        CHECK(input.command()==Command::None && input.item()==0);
        input.submit(Command::Light);input.advance(NAN);CHECK(input.command()==Command::None);
        CHECK(p.hit({1000,{0,0,-1},true})==HitResult::Killed);
        CHECK(!p.startAction(action,p.position(),0));
    }
    CHECK(starts[0]==starts[1] && starts[1]==starts[2]);
}

// TAE0 flag 1 (right hand attack key input) of the roll opens at 0.2 s, its cancel (flag 4) at 0.7 s or later: a press
// between them waits for the cancel, one before the window keeps only the port's 0.4 s.
static void rollKeepsAttackPress(const CharacterData& c) {
    using Command=CombatInputBuffer::Command;using Clip=CharacterController::ActionClip;
    for(uint32_t id:{700u,710u,720u}) {
        const int i=clipIndex(c,id);if(i<0)continue;
        Clip gates;gates.duration=c.anims[i].duration;CHECK(sourceActionWindows(c,i,&gates));
        for(const float pressed:{.05f,.25f,.35f}) {
            World w;CharacterController p;p.setStart({},0,&w.collision);
            CharacterController::EvadeClip evade;evade.clip_id=id;evade.duration=gates.duration;evade.count=2;evade.distance[1]=1;
            evade.source_windows=true;evade.window_count=gates.window_count;
            for(unsigned k=0;k<evade.window_count;++k)evade.windows[k]=gates.windows[k];
            CHECK(p.setEvadeClips(&evade,1)==1);
            Clip attack;attack.clip_id=233500;attack.duration=1;attack.source_windows=true;
            CombatInputBuffer input;float started=-1;PlayerInput roll;roll.roll=true;
            const float opens=id==720?1/3.f:.2f;
            for(int tick=0;tick<150 && started<0;++tick) {
                if(tick==int(pressed*60))input.submit(Command::Light);
                const float t=p.stateTime();
                if(input.command()==Command::Light && p.state()==CharacterState::Rolling && p.startAction(attack,p.position(),0)){started=t;input.clear();}
                else {p.update(tick?PlayerInput():roll,0,1.f/60,&w.collision);input.advance(1.f/60,keepsPress(p,input.command()));}
            }
            CHECK(pressed>opens ? started>=.7f-1e-3f && started<1.8f : started<0);
        }
    }
    // An action that ends without the cancel lets the press go; the attack never waits for longer than its action.
    CombatInputBuffer input;input.submit(Command::Light);
    for(int i=0;i<90;++i)input.advance(1.f/60,true);
    CHECK(input.command()==Command::Light);
    for(int i=0;i<24;++i)input.advance(1.f/60,false);
    CHECK(input.command()==Command::None);
}

static void estusCommitment(const CharacterData& c) {
    using Clip=CharacterController::ActionClip;
    Clip phases[3];float consume=-1;
    for(unsigned i=0;i<3;++i) {
        const int a=clipIndex(c,7585+i);CHECK(a>=0);if(a<0)return;
        phases[i].clip_id=7585+i;phases[i].duration=c.anims[a].duration;
        CHECK(sourceActionWindows(c,a,&phases[i],{},true));
        if(i==1)for(unsigned k=0;k<c.anims[a].event_count;++k) {
            const auto& e=characterClipEvents(c,uint32_t(a))[k];if(e.type==65)consume=e.start;
        }
    }
    CHECK(phases[0].source_windows && phases[0].window_count==0 && consume>0);
    World w;CharacterController p;p.setStart({},0,&w.collision);
    ProgressionState state;state.newGame();CHECK(state.add(201,5));
    const float heal=player_source::kEstusSourceHeal*kNpcPhysicalScale;
    CHECK(player_source::kEstusSourceHeal==300);
    EstusUse use;CHECK(use.configure(phases,consume,heal));CHECK(!use.begin(p,state));
    CHECK(p.damage(80));for(int i=0;i<40;++i)p.update({},0,1.f/60,&w.collision);
    CHECK(use.begin(p,state));CHECK(!use.begin(p,state));CHECK(!p.invulnerable());
    Clip attack;attack.clip_id=233000;attack.duration=1;
    CHECK(!p.startAction(attack,p.position(),0));CHECK(p.health()==20 && state.quantity(201)==5);
    auto tick=[&](PlayerInput input=PlayerInput{}) {p.update(input,0,1.f/60,&w.collision);return use.update(1.f/60,p,state);};
    for(int i=0;i<400 && p.actionClipId()!=7586;++i)tick();
    CHECK(p.actionClipId()==7586 && state.quantity(201)==5);
    CHECK(p.hit({1,{0,0,-1},true})==HitResult::Staggered);tick();
    CHECK(!use.active() && state.quantity(201)==5 && p.health()==19);
    for(int i=0;i<40;++i)p.update({},0,1.f/60,&w.collision);
    CHECK(use.begin(p,state));float healed=0;
    for(int i=0;i<600 && p.actionClipId()!=7587;++i)healed+=tick();
    CHECK(p.actionClipId()==7587 && state.quantity(201)==4 && std::fabs(healed-heal)<.0001f && std::fabs(p.health()-19-heal)<.0001f);
    CHECK(!p.startAction(attack,p.position(),0));
    for(int i=0;i<28;++i)tick();
    CHECK(p.canTransition(Clip::Attack) && p.canTransition(Clip::Evade) && !p.canTransition(Clip::Move));
    CHECK(p.startAction(attack,p.position(),0));tick();
    CHECK(!use.active() && state.quantity(201)==4 && std::fabs(p.health()-19-heal)<.0001f);
    // Death before a healing event cancels it, even if later updates repeat.
    p.setStart({},0,&w.collision);CHECK(p.damage(1));for(int i=0;i<40;++i)p.update({},0,1.f/60,&w.collision);
    CHECK(use.begin(p,state));CHECK(p.damage(1000));
    for(int i=0;i<400;++i)CHECK(tick()==0);
    CHECK(!use.active() && state.quantity(201)==4 && p.health()==0);
}

static void meleeIntervals(const CharacterData& c) {
    const int index=clipIndex(c,233000);CHECK(index>=0);if(index<0 || !c.hit_volume_count)return;
    int blade=-1;for(unsigned i=0;i<c.hit_volume_count;++i)if(c.hit_volumes[i].radius>0){blade=int(i);break;}
    CHECK(blade>=0);if(blade<0)return;
    std::vector<Mat34> model(c.bone_count),skin(c.bone_count);
    // Keep original pose/volume data; use synthetic short/disjoint windows solely
    // to expose render-time skipping and bridging. Never export altered source.
    CharacterData sample=sword_pack;const int own=clipIndex(sample,233000);CHECK(own>=0);if(own<0)return;
    sample.hit_volumes=c.hit_volumes;sample.hit_volume_count=c.hit_volume_count;dsf::CharAnim anim=sample.anims[own];
    dsf::TaeEvent events[2]{};events[0].type=events[1].type=1;
    events[0].start=.211f;events[0].end=.219f;events[1].start=.245f;events[1].end=.249f;
    anim.first_event=0;anim.event_count=2;sample.anims=&anim;sample.anim_count=1;sample.events=events;sample.event_count=2;
    for(int hz:{20,30,60}) {
        CombatWorld combat;CHECK(combat.init());const int actor=combat.add({.35f,1.7f,0},{});
        const int target=combat.add({10,20,1},{0,-10,0});CHECK(target>=0);const int swing=combat.beginSwing(actor);
        unsigned poses=0,hits=0;float time=0;
        for(int frame=1;frame<=hz;++frame) {
            const float next=float(frame)/hz;
            const auto s=sweepPlayerMeleeFrame(combat,swing,sample,0,blade,{time,{},0},{next,{},0},model.data(),skin.data());
            poses+=s.poses;hits+=s.hits;
            if(time>=.219f && next<.245f)CHECK(s.poses==0);
            time=next;
        }
        CHECK(poses>=4 && hits==1);HitEvent hit[2];CHECK(combat.takeHits(hit,2)==1);
        CHECK(hit[0].target==target);combat.endSwing(swing);
        CHECK(sweepPlayerMeleeFrame(combat,swing,sample,0,blade,{.20f,{},0},{.25f,{},0},model.data(),skin.data()).poses==0);
    }
}

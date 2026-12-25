// Real source DSA and the production controller. Direct debits/hits below are
// deterministic unit-test inputs, not gameplay/hardware acceptance shortcuts.
static CombatSettings nativeSettings() {
    ProgressionState state;state.newGame();CHECK(state.initializeKnightEquipment());
    CombatSettings s;applyKnightArmor(state,&s);applyKnightGuard(state.shield(),&s);
    applyKnightResources(state.weapon(),state.shield(),&s);return s;
}
static CharacterController::ActionClip nativeClip(const CharacterData& c,uint32_t id) {
    CharacterController::ActionClip clip;const int i=clipIndex(c,id);CHECK(i>=0);
    if(i<0)return clip;
    clip.clip_id=id;clip.duration=c.anims[i].duration;
    CHECK(sourceActionWindows(c,unsigned(i),&clip,equippedActionInputs(202000,1452000),true));
    Vec3 total;
    if(rootMotionDelta(c,unsigned(i),0,clip.duration,&total) && std::fabs(total.z)>.05f) {
        clip.count=clip.kMaxSamples;
        for(int k=0;k<clip.count;++k) {
            Vec3 d;CHECK(rootMotionDelta(c,unsigned(i),0,clip.duration*float(k)/float(clip.count-1),&d));
            clip.distance[k]=d.z;
        }
    }
    return clip;
}
static void nativeBindReactions(const CharacterData& c,CharacterController& p) {
    CHECK(p.setReactionClip(HitResult::Staggered,nativeClip(c,2000)));
    CHECK(p.setReactionClip(HitResult::GuardBroken,nativeClip(c,110)));
    for(unsigned action:{1u,3u,4u})CHECK(p.setGuardReactionClip(action,nativeClip(c,action==1?140:action==3?141:142)));
    CHECK(p.setGuardStaminaClips(nativeClip(c,100),nativeClip(c,1)));
}
static void nativeDebit(CharacterController& p,float cost) {
    CharacterController::ActionClip action;action.clip_id=999;action.duration=1;
    action.stamina_cost=cost;action.source_stamina=true;
    CHECK(p.startAction(action,p.position(),p.yaw()));CHECK(p.cancelAction(999));
}
// Component integration: actual source roll windows, production controller and
// geometric contact kernel. Synthetic blade placement is explicit HOST-only;
// native acceptance uses independent recorded source blade/capsule witnesses.
static void nativeRollContactBoundaries(const CharacterData& data) {
    for(const auto& cls:combat_source::kRollClasses)for(unsigned schedule=0;schedule<7;++schedule) {
        unsigned ignored=0,damaged=0;
        for(unsigned boundary:{0u,1u,2u,21u,23u,30u,60u}) {
            World world;CharacterController p;const auto settings=nativeSettings();
            p.setCombatSettings(settings);p.setStart({},0,&world.collision);
            const auto source=nativeClip(data,cls.clips[0]);
            CharacterController::EvadeClip roll;roll.clip_id=source.clip_id;roll.duration=source.duration;
            roll.count=2;roll.distance[1]=1;roll.source_windows=true;roll.source_stamina=true;
            roll.stamina_cost=30;roll.minimum_stamina=10;roll.stamina=source.stamina;
            roll.window_count=source.window_count;for(unsigned i=0;i<roll.window_count;++i)roll.windows[i]=source.windows[i];
            CHECK(p.setEvadeClips(&roll,1)==1);FixedStep clock;unsigned tick=0,frame=0;
            while(tick<boundary) {
                const float mixed[]={1.f/60,1.f/30,1.f/20};
                float dt=schedule<3?1.f/float(schedule==0?60:schedule==1?30:20):mixed[frame%3];
                if(schedule>=4 && frame==2)dt=schedule==4?.1f:schedule==5?.2f:.8f;
                for(int n=clock.advance(dt);n>0 && tick<boundary;--n,++tick){PlayerInput in;in.roll=tick==0;p.update(in,0,FixedStep::kStep,&world.collision);}
                ++frame;
            }
            const bool immune=p.invulnerable();
            if(boundary==0 || boundary>=23 || cls.weight_class==4)CHECK(!immune);
            else CHECK(immune);
            CombatWorld combat;CHECK(combat.init(2,2));
            const int enemy=combat.add({.35f,1.7f,1},p.position()+Vec3(0,0,1));
            const int target=combat.add({.32f,1.65f,0},p.position());
            const int swing=combat.beginSwing(enemy);const Vec3 blade=p.position()+Vec3(.2f,1,0);
            CHECK(combat.sweep(swing,blade,blade,blade,blade,.1f)==1);
            HitEvent h;CHECK(combat.takeHits(&h,1)==1 && h.target==target && h.swing==swing);
            const float hp=p.health();const auto hit=sourceNpcHit(223201,p.position()+Vec3(0,0,1),kNpcPhysicalScale,&settings);
            CHECK(hit.damage>0);const auto result=p.hit(hit);
            if(immune){CHECK(result==HitResult::Ignored && p.health()==hp);++ignored;}
            else{CHECK(result!=HitResult::Ignored && p.health()<hp);++damaged;}
            CHECK(combat.sweep(swing,blade,blade,blade,blade,.1f)==0);
        }
        CHECK(ignored==(cls.weight_class==4?0u:3u) && damaged==(cls.weight_class==4?7u:4u));
        std::printf("source roll contact class=%u schedule=%u real_overlaps=7 ignored=%u damaged=%u scope=HOST-component-not-native\n",cls.weight_class,schedule,ignored,damaged);
    }
}

static void nativeResourceTests(const CharacterData& c) {
    nativeRollContactBoundaries(c);
    using C=CharacterController;
    World world;C p;auto s=nativeSettings();
    CHECK(s.native_stamina && s.native_regen==45 && s.stamina_floor==-50);
    CHECK(s.source_poise && s.poise_max==46 && std::fabs(s.poise_recovery-3.2805f)<1e-5f);
    CHECK(s.poise_recovery==combat_source::kKnightPoiseRecovery);
    CHECK(std::fabs(s.load_regen_scale-.8f)<1e-6f && s.source_guard_level==4 && s.source_guard_motion==0);
    CHECK(equippedWeightClass(202000,1452000)==3);
    for(auto pair:{std::pair<float,unsigned>{0,1},{12.5f,1},{25,2},{50,3},{51,4}})
        CHECK(equipmentWeightClass(pair.first,50)==pair.second);
    CHECK(equipmentWeightClass(std::nextafter(12.5f,100.f),50)==2);
    CHECK(equipmentWeightClass(std::nextafter(25.f,100.f),50)==3);
    CHECK(equipmentWeightClass(std::nextafter(50.f,100.f),50)==4);
    CHECK(equipmentWeightClass(-1,50)==0 && equipmentWeightClass(1,0)==0 && equippedWeightClass(999,0)==0);
    p.setCombatSettings(s);p.setStart({},0,&world.collision);nativeDebit(p,80.9f);
    CHECK(p.stamina()==20 && p.staminaCarry()==0); // truncates the debit, not the remaining SP
    float expected=20,carry=0;
    for(unsigned i=0;i<100;++i) {
        const float scale=(100.f/100.f)*s.load_regen_scale;
        const float delta=(s.native_regen*scale)*FixedStep::kStep+carry;
        const float whole=std::trunc(delta);carry=delta-whole;expected=std::fmin(100.f,expected+whole);
        p.update({},0,FixedStep::kStep,&world.collision);
        CHECK(p.stamina()==expected && p.staminaCarry()==carry && std::trunc(p.stamina())==p.stamina());
    }
    // No arbitrary 0.65s delay survives in the native profile; fractional carry
    // is preserved even at the cap and across short-move, and reset by respawn.
    CHECK(p.stamina()>20 && p.staminaCarry()>=0 && p.staminaCarry()<1);
    const float before=p.stamina(),fraction=p.staminaCarry();
    CHECK(p.shortMove({1,0,1},0,&world.collision));
    CHECK(p.stamina()==before && p.staminaCarry()==fraction);
    p.setStart({},0,&world.collision);nativeDebit(p,151);CHECK(p.stamina()==-50);
    auto denied=nativeClip(c,233000);denied.stamina_cost=20;denied.source_stamina=true;
    CHECK(!p.startAction(denied,p.position(),0) && p.stamina()==-50);
    p.setStart({},0,&world.collision);CHECK(p.stamina()==100 && p.staminaCarry()==0 && p.poise()==46);
    for(float multiplier:{1.f,combat_source::kHeavyStaminaRegen,combat_source::kOverloadStaminaRegen}) {
        auto profile=s;profile.load_regen_scale=multiplier;p.setCombatSettings(profile);p.setStart({},0,&world.collision);
        nativeDebit(p,80);float sp=20,fractional=0;
        for(unsigned i=0;i<60;++i) {
            const float delta=45*multiplier*FixedStep::kStep+fractional;
            sp+=std::trunc(delta);fractional=delta-std::trunc(delta);
            p.update({},0,FixedStep::kStep,&world.collision);
        }
        CHECK(p.stamina()==sp && p.staminaCarry()==fractional);
    }
    p.setCombatSettings(s);p.setStart({},0,&world.collision);

    nativeBindReactions(c,p);
    const auto raise=nativeClip(c,100),loop=nativeClip(c,1);
    CHECK(raise.stamina.percent(0)==20 && loop.stamina.percent(0)==20);
    nativeDebit(p,80);PlayerInput guard;guard.guard=true;carry=0;expected=20;
    for(unsigned i=0;i<60;++i) {
        const float scale=(20.f/100.f)*s.load_regen_scale;
        const float delta=(s.native_regen*scale)*FixedStep::kStep+carry;
        const float whole=std::trunc(delta);carry=delta-whole;expected+=whole;
        p.update(guard,0,FixedStep::kStep,&world.collision);
    }
    CHECK(p.guardUp() && p.stamina()==expected && p.staminaCarry()==carry && std::fabs(p.stamina()-27)<=1);
    // 225 windows reject overlap, invalid times and overflowing bounded storage.
    auto invalid=loop;invalid.stamina.windows[0].end=invalid.duration+1;
    CHECK(!p.setGuardStaminaClips(raise,invalid));
    StaminaTrack track;track.count=2;track.windows[0]={0,.5f,0};track.windows[1]={.5f,1,20};
    CHECK(track.valid(1) && track.percent(.499f)==0 && track.percent(.5f)==20 && track.percent(1)==100);
    track.windows[1].start=.4f;CHECK(!track.valid(1));track.count=9;CHECK(!track.valid(1));

    // Every native class uses its own original root curve, TAE225 and cancel
    // windows. The overload stumble has no flag8 invulnerability.
    for(const auto& cls:combat_source::kRollClasses) {
        CHECK(cls.weight_class>=1 && cls.weight_class<=4);
        for(uint32_t id:cls.clips) {
            p.setStart({},0,&world.collision);const auto source=nativeClip(c,id);
            C::EvadeClip e;e.clip_id=id;e.duration=source.duration;e.count=2;e.distance[1]=1;
            e.source_windows=true;e.source_stamina=true;e.stamina_cost=30;e.minimum_stamina=10;
            e.window_count=source.window_count;e.stamina=source.stamina;
            for(unsigned k=0;k<source.window_count;++k)e.windows[k]=source.windows[k];
            CHECK(p.setEvadeClips(&e,1)==1);PlayerInput roll;roll.roll=true;
            p.update(roll,0,FixedStep::kStep,&world.collision);
            CHECK(p.evadeClipId()==id && p.stamina()==70);
            CHECK(p.invulnerable()==(cls.weight_class!=4));
            CHECK(e.stamina.percent(0)==0);
            const int i=clipIndex(c,id);Vec3 motion;
            CHECK(rootMotionDelta(c,unsigned(i),0,source.duration,&motion));
            // Genuine overload stumble curves may move very little. The runtime
            // must bind them instead of substituting a constant-speed fast roll.
            CHECK(std::isfinite(motion.x) && std::isfinite(motion.z));
            const float distance=std::sqrt(motion.x*motion.x+motion.z*motion.z);
            std::printf("native roll%u root distance=%.5f duration=%.6f gates=%u\n",unsigned(id),distance,source.duration,unsigned(source.window_count));
            CHECK(distance>.05f); // same admission as the production binder, real source curve
            for(unsigned tick=0;tick<24;++tick)p.update({},0,FixedStep::kStep,&world.collision);
            CHECK(p.stamina()==70 && !p.invulnerable());
        }
    }
    // Poise absorbs reaction only; HP and a committed attack/item clock continue.
    p.setStart({},0,&world.collision);nativeBindReactions(c,p);
    auto attack=nativeClip(c,233000);attack.stamina_cost=20;attack.source_stamina=true;
    CHECK(p.startAction(attack,p.position(),0));
    HitInfo light;light.damage=1;light.from={0,0,-1};light.unblockable=true;light.poise_damage=10;
    for(unsigned i=0;i<4;++i)CHECK(p.hit(light)==HitResult::Damaged && p.actionClipId()==233000);
    CHECK(p.health()==96 && p.poise()==6);
    CHECK(p.hit(light)==HitResult::Staggered && p.poise()==0 && p.actionClipId()==0);
    p.update({},0,FixedStep::kStep,&world.collision);
    const bool hold=sourceActionFlag(c,unsigned(clipIndex(c,2000)),0,71);
    CHECK(p.poise()==(hold?0:46));
    p.setStart({},0,&world.collision);CHECK(p.hit(light)==HitResult::Damaged);
    CHECK(p.poise()==36 && p.health()==99);
    for(unsigned i=0;i<190;++i)p.update({},0,FixedStep::kStep,&world.collision);
    CHECK(p.poise()==36);
    for(unsigned i=0;i<10;++i)p.update({},0,FixedStep::kStep,&world.collision);
    CHECK(p.poise()==46);
    light.poise_damage=46;CHECK(p.hit(light)==HitResult::Staggered && p.poise()==0); // equality breaks
    light.damage=1000;CHECK(p.hit(light)==HitResult::Killed);p.update({},0,FixedStep::kStep,&world.collision);
    CHECK(p.state()==CharacterState::Dead);
    p.setStart({},0,&world.collision);CHECK(p.poise()==46);
    // An armored drinker can sustain a weak hit; a poise break interrupts the
    // startup through the existing item lifecycle, without spending/refunding.
    C::ActionClip estus[3];float consume=-1;
    for(unsigned i=0;i<3;++i) {
        estus[i]=nativeClip(c,7585+i);const auto& a=c.anims[clipIndex(c,7585+i)];
        if(i==1)for(unsigned e=0;e<a.event_count;++e) {
            const auto& event=characterClipEvents(c,uint32_t(&a-c.anims))[e];if(event.type==65)consume=event.start;
        }
    }
    ProgressionState items;items.newGame();CHECK(items.add(201,5));
    EstusUse use;CHECK(use.configure(estus,consume,player_source::kEstusSourceHeal*kNpcPhysicalScale));
    light.damage=10;light.poise_damage=10;CHECK(p.hit(light)==HitResult::Damaged);
    CHECK(use.begin(p,items));CHECK(p.hit(light)==HitResult::Damaged && p.actionClipId()==7585);
    CHECK(use.update(FixedStep::kStep,p,items)==0 && use.active() && items.quantity(201)==5);
    light.poise_damage=46;CHECK(p.hit(light)==HitResult::Staggered);
    CHECK(use.update(FixedStep::kStep,p,items)==0 && !use.active() && items.quantity(201)==5);

    // Native GetGuardLevelAction table, not a stamina-cost threshold heuristic.
    const unsigned levels[3]={1,4,10},actions[3]={1,3,4},ids[3]={140,141,142};
    for(unsigned n=0;n<3;++n) {
        CHECK(sourceGuardAction(levels[n],4)==actions[n]);
        p.setStart({},0,&world.collision);nativeBindReactions(c,p);
        for(unsigned k=0;k<12;++k)p.update(guard,0,FixedStep::kStep,&world.collision);
        HitInfo h;h.damage=1;h.from={0,0,-1};h.stamina_damage=10.9f;h.blocked_damage=0;
        h.poise_damage=100;h.guard_action=int8_t(sourceGuardAction(levels[n],4));
        const float sp=p.stamina();CHECK(p.hit(h)==HitResult::Blocked);
        CHECK(p.guardHitClipId()==ids[n] && p.stamina()==sp-4 && p.health()==100 && p.poise()==46);
        AnimationState anim;anim.update(p,0);
        CHECK(anim.request().id==ids[n] && anim.request().normalized && anim.layer().weight==0);
        CHECK(!p.startAction(attack,p.position(),0));
        if(n==2)CHECK(p.invulnerable() && p.hit(h)==HitResult::Ignored);
        for(unsigned k=0;k<140 && p.guardHitClipId();++k)p.update(guard,0,FixedStep::kStep,&world.collision);
        CHECK(!p.guardHitClipId() && !p.recoiling() && p.guardUp());
    }
    CHECK(sourceGuardAction(12,4)==0 && sourceGuardAction(1,5)==0 && sourceGuardAction(10,0)==0);
    CHECK(sourceGuardAction(2,1)==3 && sourceGuardAction(2,4)==1); // weak vs strong guard
    p.setStart({},0,&world.collision);auto exact=s;exact.block_stamina_per_damage=1;p.setCombatSettings(exact);
    for(unsigned k=0;k<12;++k)p.update(guard,0,FixedStep::kStep,&world.collision);
    CHECK(p.hit({1,{0,0,-1},false,100,0})==HitResult::GuardBroken && p.stamina()==0);
    CHECK(!p.guardHitClipId() && p.health()==100);
    // The supported source guard-break HP policy is unchanged; debt is retained.
    p.setStart({},0,&world.collision);nativeDebit(p,99);
    for(unsigned k=0;k<12;++k)p.update(guard,0,FixedStep::kStep,&world.collision);
    CHECK(p.hit({1,{0,0,-1},false,200,0})==HitResult::GuardBroken && p.stamina()==-50);
    // A source reaction's recorded retreat still goes through player collision.
    World wall(true);p.setStart({0,0,-2.5f},3.14159265f,&wall.collision);p.setCombatSettings(s);
    auto retreat=nativeClip(c,140);retreat.count=2;retreat.distance[0]=0;retreat.distance[1]=-1;
    retreat.window_count=0;CHECK(p.setGuardReactionClip(1,retreat));
    for(unsigned k=0;k<12;++k)p.update(guard,0,FixedStep::kStep,&wall.collision);
    HitInfo blocked;blocked.damage=1;blocked.from=p.position()+Vec3(0,0,1);blocked.stamina_damage=1;
    blocked.blocked_damage=0;blocked.guard_action=1;
    CHECK(p.hit(blocked)==HitResult::Blocked);
    for(unsigned k=0;k<35;++k)p.update({},0,FixedStep::kStep,&wall.collision);
    CHECK(p.position().z>-2.70f && p.position().z<-2.55f && p.health()==100);
    // Native integer SP retains the existing sprint cost policy, including
    // fractional debits across rapid press/release ticks (never free running).
    p.setStart({},0,&world.collision);nativeDebit(p,20);
    PlayerInput sprint;sprint.run=true;sprint.move_z=1;
    for(unsigned i=0;i<60;++i)p.update(sprint,0,FixedStep::kStep,&world.collision);
    CHECK(p.stamina()>=59 && p.stamina()<=60 && std::trunc(p.stamina())==p.stamina());
    std::printf("native resources: regen=45 load=.8 poise=46 recovery=%.6f guard=140/141/142 classes=4\n",s.poise_recovery);
}

static void nativeResourceSchedules(const CharacterData& c) {
    uint64_t reference=0;
    for(unsigned schedule=0;schedule<5;++schedule) {
        World w;CharacterController p;const auto settings=nativeSettings();
        p.setCombatSettings(settings);p.setStart({},0,&w.collision);nativeBindReactions(c,p);
        auto clip=nativeClip(c,720);CharacterController::EvadeClip roll;
        roll.clip_id=720;roll.duration=clip.duration;roll.count=2;roll.distance[1]=1;
        roll.source_windows=true;roll.window_count=clip.window_count;roll.stamina=clip.stamina;
        roll.source_stamina=true;roll.stamina_cost=30;roll.minimum_stamina=10;
        for(unsigned i=0;i<clip.window_count;++i)roll.windows[i]=clip.windows[i];
        CHECK(p.setEvadeClips(&roll,1)==1);
        FixedStep step;unsigned tick=0,frame=0,rolls=0,blocks=0,poise_hits=0,breaks=0;
        uint64_t hash=1469598103934665603ull;
        while(tick<600) {
            const float mixed[]={1.f/30,1.f/20,1.f/25,1.f/24};
            float dt=schedule==0?1.f/60:schedule==1?1.f/30:schedule==2?1.f/20:mixed[frame%4];
            if(schedule==4 && frame==40)dt=.5f;
            for(int n=step.advance(dt);n>0 && tick<600;--n,++tick) {
                PlayerInput input;
                if(tick==0 || tick==140)input.roll=true;
                input.guard=tick>=320 && tick<430;
                if(tick==350) {
                    const auto hit=sourceNpcHit(223201,p.position()+forwardFromAngles(p.yaw(),0),kNpcPhysicalScale,&settings);
                    blocks+=p.hit(hit)==HitResult::Blocked;
                }
                if(tick==470 || tick==480 || tick==490 || tick==500 || tick==510) {
                    HitInfo hit;hit.damage=.1f;hit.unblockable=true;hit.poise_damage=10;
                    const auto r=p.hit(hit);poise_hits+=r==HitResult::Damaged;breaks+=r==HitResult::Staggered;
                }
                const auto old=p.state();const float old_time=p.stateTime();
                p.update(input,0,FixedStep::kStep,&w.collision);
                rolls+=p.state()==CharacterState::Rolling && (old!=CharacterState::Rolling || p.stateTime()<old_time);
                const int values[]={int(p.stamina()),int(p.staminaCarry()*1000000),int(p.poise()*1000),
                    int(p.state()),int(p.evadeClipId()),int(p.guardHitClipId()),int(p.invulnerable())};
                for(int value:values){hash^=uint32_t(value);hash*=1099511628211ull;}
            }
            ++frame;
        }
        CHECK(rolls==2 && blocks==1 && poise_hits==4 && breaks==1);
        if(!schedule)reference=hash;else CHECK(hash==reference);
        std::printf("native resource schedule%u ticks%u rolls%u blocks%u poise_hits%u breaks%u hash%llu\n",
                    schedule,tick,rolls,blocks,poise_hits,breaks,(unsigned long long)hash);
    }
}

// Resource-pressure fixture: maximal roll requests and a controlled vector of
// original boss guard impacts. This is not the boss's source attack cadence.
static void nativeDefensivePressure(const CharacterData& c) {
    World world;CharacterController p;const auto settings=nativeSettings();
    p.setCombatSettings(settings);p.setStart({},0,&world.collision);nativeBindReactions(c,p);
    const auto source=nativeClip(c,720);CharacterController::EvadeClip roll;
    roll.clip_id=720;roll.duration=source.duration;roll.count=2;roll.distance[1]=1;
    roll.source_windows=true;roll.source_stamina=true;roll.stamina_cost=30;roll.minimum_stamina=10;
    roll.window_count=source.window_count;roll.stamina=source.stamina;
    for(unsigned i=0;i<source.window_count;++i)roll.windows[i]=source.windows[i];
    CHECK(p.setEvadeClips(&roll,1)==1);
    unsigned starts=0,exposed=0,debt_ticks=0;float minimum=100;
    PlayerInput input;input.roll=true;
    for(unsigned tick=0;tick<900;++tick) {
        const auto before=p.state();const float clock=p.stateTime(),sp=p.stamina();
        p.update(input,0,FixedStep::kStep,&world.collision);
        const bool began=p.state()==CharacterState::Rolling && (before!=CharacterState::Rolling || p.stateTime()<clock);
        if(began){++starts;CHECK(sp>10);}
        if(!p.invulnerable())++exposed;
        if(p.stamina()<=10)++debt_ticks;
        minimum=std::fmin(minimum,p.stamina());CHECK(p.stamina()>=-50 && p.stamina()<=100);
    }
    CHECK(starts>0 && exposed>0 && debt_ticks>0 && minimum<0);
    p.setStart({},0,&world.collision);PlayerInput guard;guard.guard=true;
    for(unsigned tick=0;tick<12;++tick)p.update(guard,0,FixedStep::kStep,&world.collision);
    unsigned blocks=0,breaks=0;
    for(unsigned impact=0;impact<6;++impact) {
        const auto hit=sourceNpcHit(223201,p.position()+Vec3(0,0,-1),kNpcPhysicalScale,&settings);
        const float sp=p.stamina();const auto result=p.hit(hit);
        if(result==HitResult::Blocked) {
            ++blocks;CHECK(p.stamina()==sp-std::trunc(hit.stamina_damage*settings.block_stamina_per_damage));
        }
        if(result==HitResult::GuardBroken){++breaks;CHECK(!p.guardUp() && p.stamina()<=0);break;}
        for(unsigned tick=0;tick<15;++tick)p.update(guard,0,FixedStep::kStep,&world.collision);
    }
    CHECK(blocks>0 && breaks==1);
    std::printf("defensive pressure: spam_rolls=%u exposed_ticks=%u debt_ticks=%u min_SP=%.0f guard_blocks=%u guard_breaks=%u\n",
                starts,exposed,debt_ticks,minimum,blocks,breaks);
}

// Identical simulation-time inputs under 60/30/20 Hz, mixed and one stalled render schedule.
// Uses the production FixedStep, source gates, item lifecycle, guard and input buffer.
static void sourceRollStamina() {
    using C=CharacterController;using Clip=C::ActionClip;
    World world;C p;C::EvadeClip e;
    e.clip_id=700;e.duration=1;e.count=2;e.distance[1]=1;e.source_stamina=true;
    e.stamina_cost=player_source::kRollStaminaCost;e.minimum_stamina=player_source::kRollMinimumStamina;
    PlayerInput roll;roll.roll=true;roll.move_z=1;
    auto begin=[&](float remaining) {
        p.setStart({},0,&world.collision);CHECK(p.setEvadeClips(&e,1)==1);
        Clip spend;spend.duration=.001f;spend.stamina_cost=100-remaining;
        CHECK(p.startAction(spend,{},0));p.update({},0,FixedStep::kStep,&world.collision);
    };
    begin(100);p.update(roll,0,FixedStep::kStep,&world.collision);
    CHECK(p.state()==CharacterState::Rolling && p.stamina()==70);
    p.update(roll,0,FixedStep::kStep,&world.collision);CHECK(p.stamina()==70);
    for(float remaining:{10.f,0.f,9.99f,10.01f,20.f,30.f}) {
        begin(remaining);const float before=p.stamina();p.update(roll,0,FixedStep::kStep,&world.collision);
        CHECK((p.state()==CharacterState::Rolling)==(before>10));
        CHECK(std::fabs(p.stamina()-(before>10?before-30:before))<1e-5f);
    }
    // Affordability must be checked before releasing an existing action.
    for(float remaining:{10.f,10.01f}) {
        begin(remaining);Clip action;action.duration=1;action.source_windows=true;
        action.window_count=1;action.windows[0]={0,1,Clip::Evade};
        CHECK(p.startAction(action,{},0));p.update(roll,0,FixedStep::kStep,&world.collision);
        CHECK((p.state()==CharacterState::Rolling)==(remaining>10));
        CHECK((p.state()==CharacterState::Acting)==(remaining<=10));
    }
    e.stamina_cost=std::numeric_limits<float>::quiet_NaN();CHECK(p.setEvadeClips(&e,1)==0);
    e.stamina_cost=30;e.minimum_stamina=-1;CHECK(p.setEvadeClips(&e,1)==0);
    // Source action debit shares the authoritative meter. Running, guard break,
    // another attack or relocation cannot turn an unpaid cost into free stamina.
    p.setStart({},0,&world.collision);Clip action;action.duration=.001f;action.stamina_cost=99;
    CHECK(p.startAction(action,{},0));p.update({},0,FixedStep::kStep,&world.collision);
    action.stamina_cost=20;action.source_stamina=true;CHECK(p.startAction(action,{},0));
    CHECK(p.stamina()==-19);p.update({},0,FixedStep::kStep,&world.collision);
    CHECK(!p.startAction(action,{},0));
    PlayerInput run;run.run=true;run.move_z=1;p.update(run,0,FixedStep::kStep,&world.collision);
    CHECK(p.stamina()==-19 && !p.running());
    CHECK(p.shortMove(p.position(),p.yaw(),&world.collision) && p.stamina()==-19);
    PlayerInput guard;guard.guard=true;for(unsigned i=0;i<12;++i)p.update(guard,0,FixedStep::kStep,&world.collision);
    const float debt=p.stamina();CHECK(debt<0 && p.guardUp());
    CHECK(p.hit({10,{0,0,-1},false,10})==HitResult::GuardBroken && p.stamina()==debt);
    CHECK(p.damage(100));p.setStart({},0,&world.collision);CHECK(p.stamina()==100);
}

static void sourceDebtSchedules() {
    uint64_t expected=0;
    for(unsigned schedule=0;schedule<5;++schedule) {
        World world;CharacterController p;p.setStart({},0,&world.collision);
        CharacterController::ActionClip spend;spend.duration=.001f;spend.stamina_cost=82;
        CHECK(p.startAction(spend,{},0));p.update({},0,FixedStep::kStep,&world.collision);
        CharacterController::EvadeClip evade;evade.clip_id=700;evade.duration=1;evade.count=2;evade.distance[1]=.1f;
        evade.source_stamina=true;evade.stamina_cost=player_source::kRollStaminaCost;
        evade.minimum_stamina=player_source::kRollMinimumStamina;CHECK(p.setEvadeClips(&evade,1)==1);
        FixedStep clock;unsigned tick=0,paid=0;float charged=0,minimum=100;uint64_t hash=1469598103934665603ull;
        for(unsigned frame=0;tick<300 && frame<1000;++frame) {
            double dt=schedule==0?1./60:schedule==1?1./30:schedule==2?1./20:(frame%2?1./20:1./30);
            if(schedule==4 && frame==20)dt=.25;
            const int steps=clock.advance(dt);CHECK(steps<=4);
            for(int step=0;step<steps && tick<300;++step,++tick) {
                PlayerInput input;input.roll=tick==0 || tick==110 || tick==180;
                const float before=p.stamina();p.update(input,0,FixedStep::kStep,&world.collision);
                if(input.roll && p.stamina()<before){++paid;charged+=before-p.stamina();}
                minimum=std::fmin(minimum,p.stamina());uint32_t bits=0;const float value=p.stamina();
                std::memcpy(&bits,&value,4);hash=(hash^bits)*1099511628211ull;
            }
        }
        CHECK(tick==300 && paid==2 && charged==60 && minimum==-12 && p.stamina()>0);
        if(!schedule)expected=hash;else CHECK(hash==expected);
        std::printf("source debt schedule%u min%.3f paid%u charged%.3f hash%llu\n",schedule,minimum,paid,charged,(unsigned long long)hash);
    }
}

static void guardImpactFeedback(const CharacterData& data) {
    World world;CharacterController player;player.setStart({},0,&world.collision);
    AnimationClips clips;clips.guard=1;clips.guard_start=100;clips.guard_hit=140;
    const int impact=clipIndex(data,140);CHECK(impact>=0);if(impact<0)return;
    clips.guard_hit_seconds=data.anims[impact].duration;
    AnimationState pose;pose.setClips(clips);PlayerInput input;input.guard=true;
    for(int tick=0;tick<60;++tick){player.update(input,0,1.f/60,&world.collision);pose.update(player,1.f/60);}
    CHECK(player.guardUp()&&pose.layer().id==1);
    HitInfo hit;hit.damage=10;hit.stamina_damage=5;hit.from={0,0,-1};
    CHECK(player.hit(hit)==HitResult::Blocked);const uint32_t serial=player.blockedHitSerial();
    pose.update(player,1.f/60);CHECK(pose.layer().id==140&&pose.layer().time==0);
    for(int tick=0;tick<12;++tick){player.update(input,0,1.f/60,&world.collision);pose.update(player,1.f/60);}
    CHECK(pose.layer().id==140&&pose.layer().time>.19f&&pose.layer().time<.21f);
    CHECK(player.blockedHitSerial()==serial);
    CHECK(player.hit(hit)==HitResult::Blocked&&player.blockedHitSerial()==serial+1);
    pose.update(player,1.f/60);CHECK(pose.layer().id==140&&pose.layer().time==0);
    for(int tick=0;tick<100;++tick){player.update(input,0,1.f/60,&world.collision);pose.update(player,1.f/60);}
    CHECK(pose.layer().id==1&&player.guardUp());
    hit.unblockable=true;CHECK(player.hit(hit)==HitResult::Staggered);
    pose.update(player,1.f/60);CHECK(pose.request().id==2000&&pose.layer().weight==0);
    hit.damage=1000;CHECK(player.hit(hit)==HitResult::Killed);
    pose.update(player,1.f/60);CHECK(pose.layer().weight==0);
    player.setStart({},0,&world.collision);pose.reset();pose.update(player,1.f/60);
    CHECK(player.blockedHitSerial()==0&&pose.layer().weight==0);
    std::printf("guard feedback: source140 progresses once per accepted block; hit/death removes shield layer\n");
}

static void combatSchedules(const CharacterData& c) {
    using Clip=CharacterController::ActionClip;using Command=CombatInputBuffer::Command;
    const int roll_index=clipIndex(c,700),light_index=clipIndex(c,233000),heavy_index=clipIndex(c,533300);
    CHECK(roll_index>=0 && light_index>=0 && heavy_index>=0);if(roll_index<0||light_index<0||heavy_index<0)return;
    Clip roll_gates;roll_gates.duration=c.anims[roll_index].duration;CHECK(sourceActionWindows(c,roll_index,&roll_gates));
    float iframe_end=0;
    for(unsigned i=0;i<roll_gates.window_count;++i)if(roll_gates.windows[i].gate==Clip::Invulnerable)iframe_end=roll_gates.windows[i].end;
    CHECK(iframe_end==.36666667461395264f);
    for(uint32_t id:{700u,701u,702u,703u}) {
        const int i=clipIndex(c,id);CHECK(i>=0);if(i<0)continue;
        CHECK(sourceActionFlag(c,i,0,8));CHECK(sourceActionFlag(c,i,std::nextafter(iframe_end,0.f),8));
        CHECK(!sourceActionFlag(c,i,iframe_end,8));CHECK(!sourceActionFlag(c,i,std::nextafter(iframe_end,1.f),8));
    }
    Clip attack[2];const int indices[]={light_index,heavy_index};
    for(unsigned i=0;i<2;++i) {
        attack[i].clip_id=c.anims[indices[i]].id;attack[i].duration=c.anims[indices[i]].duration;
        attack[i].stamina_cost=equippedKnightAttack(player_source::kKnightWeapon,attack[i].clip_id).stamina;
        attack[i].source_stamina=true;
        CHECK(sourceActionWindows(c,indices[i],&attack[i]));
    }
    Clip phases[3];float consume=0;
    for(unsigned i=0;i<3;++i) {
        const int index=clipIndex(c,7585+i);CHECK(index>=0);if(index<0)return;
        phases[i].clip_id=7585+i;phases[i].duration=c.anims[index].duration;
        CHECK(sourceActionWindows(c,index,&phases[i],{},true));
        if(i==1)for(unsigned k=0;k<c.anims[index].event_count;++k) {
            const auto& e=characterClipEvents(c,uint32_t(index))[k];if(e.type==65)consume=e.start;
        }
    }
    uint64_t hashes[5]{};
    for(unsigned schedule=0;schedule<5;++schedule) {
        World w;CharacterController p;ProgressionState inventory;inventory.newGame();CHECK(inventory.initializeKnightEquipment());CHECK(inventory.add(201,5));
        CombatSettings settings;applyKnightGuard(inventory.shield(),&settings);applyKnightArmor(inventory,&settings);p.setCombatSettings(settings);
        p.setStart({},0,&w.collision);CHECK(p.damage(80));
        CharacterController::EvadeClip evade;evade.clip_id=700;evade.duration=roll_gates.duration;evade.count=2;evade.distance[1]=1;
        evade.source_stamina=true;evade.stamina_cost=player_source::kRollStaminaCost;
        evade.minimum_stamina=player_source::kRollMinimumStamina;
        evade.source_windows=true;evade.window_count=roll_gates.window_count;
        for(unsigned i=0;i<evade.window_count;++i)evade.windows[i]=roll_gates.windows[i];
        CHECK(p.setEvadeClips(&evade,1)==1);
        EstusUse estus;CHECK(estus.configure(phases,consume,player_source::kEstusSourceHeal*kNpcPhysicalScale));
        CombatInputBuffer buffer;FixedStep clock;unsigned tick=0,heals=0,starts=0,avoided=0,damaged=0;float healed=0;double dropped=0;
        uint64_t hash=1469598103934665603ull;
        for(unsigned frame=0;tick<600 && frame<1200;++frame) {
            double dt=schedule==0?1./60:schedule==1?1./30:schedule==2?1./20:(frame%2?1./20:1./30);
            if(schedule==4 && frame==20)dt=.25;
            const int steps=clock.advance(dt);CHECK(steps<=4);dropped+=clock.droppedSeconds();
            for(int step=0;step<steps && tick<600;++step,++tick) {
                if(tick==40){CHECK(estus.begin(p,inventory));CHECK(!estus.begin(p,inventory));}
                if(tick==350 || tick==390)buffer.submit(tick==350?Command::Light:Command::Heavy);
                if(buffer.command()==Command::Light || buffer.command()==Command::Heavy) {
                    if(p.startAction(attack[buffer.command()==Command::Heavy],p.position(),p.yaw())){++starts;buffer.clear();}
                }
                PlayerInput input;input.guard=tick>=240 && tick<281;input.roll=tick==281 || tick==510;
                p.update(input,0,FixedStep::kStep,&w.collision);buffer.advance(FixedStep::kStep);
                const float value=estus.update(FixedStep::kStep,p,inventory);if(value>0){++heals;healed+=value;}
                if(tick==210){CHECK(p.hit({1,{0,0,-1},true})==HitResult::Staggered);buffer.clear();}
                if(tick==250)CHECK(p.hit({10,{0,0,-1},false,20,0})==HitResult::Blocked);
                if(tick==281 || tick==302 || tick==303) {
                    const auto hit=p.hit({1,{0,0,-1},true});avoided+=hit==HitResult::Ignored;damaged+=hit==HitResult::Staggered;
                    if(hit!=HitResult::Ignored)buffer.clear();
                }
                if(tick==500){CHECK(p.damage(1000));buffer.clear();estus.cancel();}
                if(tick>500){CHECK(p.state()==CharacterState::Dead && !p.invulnerable());CHECK(!p.startAction(attack[0],p.position(),0));}
                for(float value:{p.health(),p.stamina(),p.stateTime(),float(p.state()),float(inventory.quantity(201)),float(buffer.command())}) {
                    uint32_t bits;memcpy(&bits,&value,4);hash=(hash^bits)*1099511628211ull;
                }
            }
        }
        CHECK(tick==600 && heals==1 && inventory.quantity(201)==4 && std::fabs(healed-300.f*100.f/659.f)<1e-4f);
        CHECK(avoided==2 && damaged==1 && starts==2 && !estus.active() && buffer.command()==Command::None);
        CHECK(schedule==4 ? std::fabs(dropped-(.25-4./60))<1e-6 : dropped==0);
        hashes[schedule]=hash;CHECK(hashes[schedule]==hashes[0]);
        std::printf("combat schedule%u ticks%u heals%u amount%.6f charges%u iframe rejected%u accepted%u attacks%u dropped%.6f hash%llu\n",
            schedule,tick,heals,healed,inventory.quantity(201),avoided,damaged,starts,dropped,(unsigned long long)hash);
    }
    // Zero stamina cannot pay a positive guard impact, including after a fully paid action.
    World w;CharacterController p;p.setStart({},0,&w.collision);Clip drain;drain.duration=.001f;drain.stamina_cost=100;
    CHECK(p.startAction(drain,p.position(),0));p.update({},0,FixedStep::kStep,&w.collision);
    PlayerInput guard;guard.guard=true;for(unsigned i=0;i<12;++i)p.update(guard,0,FixedStep::kStep,&w.collision);
    CHECK(p.stamina()==0 && p.guardUp());CHECK(p.hit({10,{0,0,-1},false,1})==HitResult::GuardBroken);
    CHECK(p.health()==100 && p.stamina()==0 && !p.guardUp()); // documented breaking-hit HP policy
}

static void sourceGuardFairness() {
    World world;ProgressionState inventory;inventory.newGame();CHECK(inventory.initializeKnightEquipment());
    CombatSettings settings;applyKnightGuard(inventory.shield(),&settings);applyKnightArmor(inventory,&settings);
    CHECK(std::fabs(settings.block_stamina_per_damage-.42f)<1e-6f);
    CHECK(settings.source_guard[0]==1 && settings.source_guard[1]==.3f && settings.source_guard[2]==.7f && settings.source_guard[3]==.5f);
    for(unsigned direction=0;direction<3;++direction) {
        CharacterController p;p.setCombatSettings(settings);p.setStart({},0,&world.collision);
        PlayerInput guard;guard.guard=true;for(unsigned i=0;i<12;++i)p.update(guard,0,FixedStep::kStep,&world.collision);
        const Vec3 from=direction==0?Vec3(0,0,-1):direction==1?Vec3(1,0,0):Vec3(0,0,1);
        const auto hit=sourceNpcHit(223201,from,kNpcPhysicalScale,&settings);
        CHECK(!hit.unblockable && hit.stamina_damage==60 && hit.blocked_damage==0);
        CHECK(std::fabs(hit.damage-damageAfterDefense(125,settings.source_defense[1])*kNpcPhysicalScale)<1e-5f);
        const auto result=p.hit(hit);
        if(direction==0)CHECK(result==HitResult::Blocked && p.health()==100 && std::fabs(p.stamina()-74.8f)<1e-4f);
        else CHECK(result==HitResult::Staggered && p.health()<100 && p.stamina()==100 && !p.guardUp());
    }
    CharacterController p;p.setCombatSettings(settings);p.setStart({},0,&world.collision);
    PlayerInput guard;guard.guard=true;for(unsigned i=0;i<12;++i)p.update(guard,0,FixedStep::kStep,&world.collision);
    const auto unblockable=sourceNpcHit(223200,{0,0,-1},kNpcPhysicalScale,&settings);
    CHECK(unblockable.unblockable && p.guardUp());CHECK(p.hit(unblockable)==HitResult::Staggered && p.stamina()==100 && p.health()<100);
    // Synthetic channel mix verifies the controller's precomputed shield-chip contract, not a
    // fabricated source NPC attack: 4 physical, 2 magic, 2 fire, 2 lightning -> 3HP chip.
    p.setStart({},0,&world.collision);for(unsigned i=0;i<12;++i)p.update(guard,0,FixedStep::kStep,&world.collision);
    HitInfo mix{10,{0,0,-1},false,10,4*(1-settings.source_guard[0])+2*(1-settings.source_guard[1])+2*(1-settings.source_guard[2])+2*(1-settings.source_guard[3])};
    CHECK(p.hit(mix)==HitResult::Blocked && std::fabs(p.health()-97)<1e-5f && std::fabs(p.stamina()-95.8f)<1e-4f);
    // Exact affordability: the paid hit may reach zero, the next positive impact must break guard.
    p.setCombatSettings({});p.setStart({},0,&world.collision);
    CharacterController::ActionClip spend;spend.duration=.001f;spend.stamina_cost=75;CHECK(p.startAction(spend,{},0));
    p.update({},0,FixedStep::kStep,&world.collision);for(unsigned i=0;i<12;++i)p.update(guard,0,FixedStep::kStep,&world.collision);
    CHECK(p.stamina()==25 && p.hit({1,{0,0,-1},false,25,0})==HitResult::Blocked && p.stamina()==0);
    CHECK(p.hit({1,{0,0,-1},false,1,0})==HitResult::GuardBroken && p.health()==100 && !p.guardUp());
}

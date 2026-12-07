// Original TAE0/3 is the active guard, distinct from TAE0/22 (cancel to guard).
// These tests exercise the existing binding API and the actual source DSA.
static void nativeGuardAdmission(const CharacterData& c) {
    World world;CharacterController p;p.setCombatSettings(nativeSettings());
    p.setStart({},0,&world.collision);nativeBindReactions(c,p);
    CHECK(!p.guardUp());
    PlayerInput input;input.guard=true;
    p.update(input,0,FixedStep::kStep,&world.collision);
    CHECK(p.guardTime()==0 && sourceActionFlag(c,unsigned(clipIndex(c,100)),0,3));
    CHECK(p.guardUp()); // no invented .12s delay after the source guard starts
    const HitInfo hit=sourceNpcHit(250000,{0,0,-1},kNpcPhysicalScale,&p.combatSettings());
    CHECK(p.hit(hit)==HitResult::Blocked && p.health()==100);
    p.setStart({},0,&world.collision);
    for(unsigned i=0;i<180;++i) {
        p.update(input,0,FixedStep::kStep,&world.collision);
        CHECK(p.guarding() && p.guardUp()); // raise -> looping hold has no unguarded frame
    }
    input.guard=false;p.update(input,0,FixedStep::kStep,&world.collision);
    CHECK(!p.guarding() && !p.guardUp());
    // A gameplay action still owns its commitment; held L alone cannot raise guard.
    auto attack=nativeClip(c,233000);CHECK(p.startAction(attack,p.position(),0));
    input.guard=true;p.update(input,0,FixedStep::kStep,&world.collision);
    CHECK(p.state()==CharacterState::Acting && !p.guardUp());
    CHECK(p.damage(1000));p.update(input,0,FixedStep::kStep,&world.collision);
    CHECK(p.state()==CharacterState::Dead && !p.guardUp());
}

static void nativeGuardBreakingDamage(const CharacterData& c) {
    World world;CharacterController p;p.setCombatSettings(nativeSettings());
    PlayerInput guard;guard.guard=true;
    auto prepare=[&]() {
        p.setStart({},0,&world.collision);nativeBindReactions(c,p);nativeDebit(p,99);
        for(unsigned i=0;i<12;++i)p.update(guard,0,FixedStep::kStep,&world.collision);
        CHECK(p.guardUp() && p.stamina()<10);
    };
    // Exact native thresholds: strict comparison at both sides, all categories.
    for(unsigned motion:{47u,48u,23u})for(unsigned level=0;level<12;++level) {
        const int threshold=level==4?(motion==47?130:motion==48?140:200):
            (level==6||level==7)?(motion==47?115:motion==48?125:155):-1000;
        CHECK(sourceGuardBreakRemovesGuard(level,motion,threshold-1,true));
        CHECK(!sourceGuardBreakRemovesGuard(level,motion,threshold,true));
        CHECK(!sourceGuardBreakRemovesGuard(level,motion,threshold+1,true));
        CHECK(sourceGuardBreakRemovesGuard(level,motion,threshold+1,false));
    }
    // A physical level1 swing exhausts SP but retains the shield's 100% physical cut.
    prepare();auto hit=sourceNpcHit(250000,{0,0,-1},kNpcPhysicalScale,&p.combatSettings());
    CHECK(p.hit(hit)==HitResult::GuardBroken && p.health()==100 && p.stamina()<0);
    // The same breaking impact must still apply source fire chip, exactly once.
    prepare();hit=sourceNpcHit(250009,{0,0,-1},kNpcPhysicalScale,&p.combatSettings());
    CHECK(hit.blocked_damage>0 && hit.blocked_damage<hit.damage);
    CHECK(p.hit(hit)==HitResult::GuardBroken);
    CHECK(std::fabs(p.health()-(100-hit.blocked_damage))<1e-5f);
    CHECK(!p.guardUp() && p.state()==CharacterState::Staggered);
    // Native level7/medium-shield failure at low SP removes guard for this impact.
    prepare();hit=sourceNpcHit(223250,{0,0,-1},kNpcPhysicalScale,&p.combatSettings());
    CHECK(!hit.unblockable && hit.damage>0 && hit.blocked_damage==0);
    CHECK(p.hit(hit)==HitResult::GuardBroken);
    CHECK(std::fabs(p.health()-(100-hit.damage))<1e-5f && p.stamina()<0);
    // Death takes precedence over guard-break animation and stops the held guard.
    prepare();CHECK(p.hit({99,{0,0,1},true,-1,-1,0})==HitResult::Damaged);
    CHECK(p.health()==1 && p.guardUp());
    CHECK(p.hit(hit)==HitResult::Killed && p.health()==0 && !p.guardUp());
}

static void nativeGuardBoundaries(const CharacterData& c) {
    World world;CharacterController p;p.setCombatSettings(nativeSettings());
    auto raise=nativeClip(c,100),loop=nativeClip(c,1);
    // Explicit half-open source intervals, not another gameplay raise constant.
    raise.duration=.5f;raise.stamina={};raise.source_windows=true;raise.window_count=1;
    raise.windows[0]={.125f,.25f,CharacterController::ActionClip::GuardActive};
    loop.duration=.5f;loop.stamina={};loop.source_windows=true;loop.window_count=1;
    loop.windows[0]={0,.25f,CharacterController::ActionClip::GuardActive};
    CHECK(p.setGuardStaminaClips(raise,loop));
    p.setStart({},0,&world.collision);PlayerInput guard;guard.guard=true;
    p.update(guard,0,1.f/60,&world.collision);CHECK(!p.guardUp());
    for(unsigned tick=0;tick<16;++tick)p.update(guard,0,.0078125f,&world.collision);
    CHECK(p.guardTime()==.125f && p.guardUp());
    for(unsigned tick=0;tick<16;++tick)p.update(guard,0,.0078125f,&world.collision);
    CHECK(p.guardTime()==.25f && !p.guardUp());
    for(unsigned tick=0;tick<32;++tick)p.update(guard,0,.0078125f,&world.collision);
    CHECK(p.guardTime()==.5f && p.guardUp()); // first loop sample
    for(unsigned tick=0;tick<32;++tick)p.update(guard,0,.0078125f,&world.collision);
    CHECK(p.guardTime()==.75f && !p.guardUp());
    for(unsigned tick=0;tick<32;++tick)p.update(guard,0,.0078125f,&world.collision);
    CHECK(p.guardTime()==1 && p.guardUp()); // loop wraps without restarting raise
    auto invalid=loop;invalid.window_count=33;
    CHECK(!p.setGuardStaminaClips(raise,invalid));
    invalid=loop;invalid.windows[0].end=2;
    CHECK(!p.setGuardStaminaClips(raise,invalid));
    guard.guard=false;p.update(guard,0,1.f/60,&world.collision);CHECK(!p.guardUp());
    guard.guard=true;p.update(guard,0,1.f/60,&world.collision);
    CHECK(p.guardTime()==0 && !p.guardUp()); // re-raise owns a fresh clock
}

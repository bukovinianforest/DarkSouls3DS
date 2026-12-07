// Synthetic observations test input lifecycle only; physical acceptance needs real runtime logs.
static void route_resume_scenario() {
    using T=RouteResumeTest;using P=T::Phase;
    const char* assets="sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/assets/hash";
    CHECK(T::isolated(assets,"sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/saves/m4-route-test"));
    CHECK(!T::isolated(nullptr,nullptr));
    CHECK(!T::isolated(assets,"sdmc:/3ds/DarkSouls3DS/saves"));
    CHECK(!T::isolated(assets,"sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/saves/m4-route-../production"));
    T::View v;v.feet={33.9f,193.15f,25.2f};v.hp=100;v.boss_hp=813;v.checkpoint=1812961;
    v.alive=v.grounded=v.intro=v.escaped=v.rested=true;
    const auto initial=v;
    T t;CHECK(t.begin(v,true));CHECK(!t.tick(0.1f,v).exit && t.phase()==P::Route);
    v.feet={3.2f,198,30};v.final_arena=v.boss_active=true;v.capacity=v.estus=5;
    t.tick(0.1f,v);CHECK(t.waitForDeath());
    v.alive=false;v.hp=0;v.deaths=1;v.hits=8;
    t.tick(0.1f,v);CHECK(t.phase()==P::AwaitRespawn);
    v.feet=initial.feet;v.alive=v.grounded=true;v.hp=100;v.boss_active=v.final_arena=false;
    CHECK(t.tick(0.1f,v).restart_route && t.phase()==P::RetryRoute);
    CHECK(!t.tick(0.1f,v).restart_route); // navigation cursors reset exactly once
    v.feet={3.2f,198,30};v.final_arena=v.boss_active=true;
    t.tick(0.1f,v);CHECK(t.phase()==P::Fight && !t.waitForDeath());
    v.boss_hp=750;t.tick(0.1f,v);v.boss_hp=0;v.defeated=true;v.key=1;
    t.tick(0.1f,v);CHECK(t.exiting());
    v.feet={3.186f,198,31.8f};const auto door=t.tick(0.1f,v);
    CHECK(door.interact && door.direction.z>0 && !door.exit);
    v.exit_open=true;
    for(Vec3 p : {Vec3(3.186f,198,31.8f),Vec3(3.186f,198,37),Vec3(3.5f,198,48),
                  Vec3(3.5f,204,65),Vec3(3.5f,209,80),Vec3(3.5f,212,96)}) {
        v.feet=p;auto in=t.tick(0.1f,v);CHECK(!in.exit && length(in.direction)<=1.001f);
    }
    v.complete=true;CHECK(t.tick(0.1f,v).exit && t.phase()==P::Done);
    CHECK(t.tick(0.1f,v).exit);

    T rejected;auto bad=initial;bad.complete=true;CHECK(!rejected.begin(bad,true));
    bad=initial;bad.defeated=true;CHECK(!rejected.begin(bad,true));
    bad=initial;bad.key=1;CHECK(!rejected.begin(bad,true));
    bad=initial;bad.boss_hp=0;CHECK(!rejected.begin(bad,true));
    bad=initial;bad.feet.y=NAN;CHECK(!rejected.begin(bad,true));
    bad=initial;bad.checkpoint=0;CHECK(!rejected.begin(bad,true));
    CHECK(rejected.begin(initial,true));CHECK(rejected.tick(NAN,initial).exit);
    CHECK(rejected.begin(initial,true));
    for(int i=0;i<181;++i)rejected.tick(1,initial);
    CHECK(rejected.phase()==P::Failed); // bounded missing route progress
    CHECK(rejected.begin(initial,true));bad=initial;bad.deaths=1;bad.alive=false;
    CHECK(rejected.tick(0.1f,bad).exit); // a fall/enemy death before the boss is a failure
    CHECK(rejected.begin(initial,true));bad=initial;bad.final_arena=bad.boss_active=true;
    rejected.tick(0.1f,bad);bad.deaths=1;bad.hp=0;bad.alive=false;
    CHECK(rejected.tick(0.1f,bad).exit); // no CombatWorld hits -> not a verified boss death
    CHECK(rejected.begin(initial,true));bad=initial;bad.final_arena=bad.boss_active=true;
    rejected.tick(0.1f,bad);bad.deaths=1;bad.hits=1;bad.hp=0;bad.alive=false;
    rejected.tick(0.1f,bad);bad=initial;bad.deaths=bad.hits=1;bad.boss_hp=700;bad.estus=bad.capacity=5;
    CHECK(rejected.tick(0.1f,bad).exit); // retry must reset to source 813, not merely remain alive
    CHECK(rejected.begin(initial,false));bad=initial;bad.final_arena=bad.boss_active=true;
    rejected.tick(0.1f,bad);CHECK(rejected.phase()==P::Fight);
    bad.boss_hp=0;bad.key=1;bad.defeated=true;
    CHECK(rejected.tick(0.1f,bad).exit && rejected.phase()==P::Failed); // no ordinary damage observed
}

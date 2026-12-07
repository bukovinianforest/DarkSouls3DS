// Synthetic telemetry validates the acceptance driver; it is not runtime gameplay evidence.
static void recovery_input_scenario() {
    using Test=RecoveryInputTest;
    using Phase=Test::Phase;
    Test::View v;
    v.feet={33.9f,193.15f,25.2f};v.souls=2040;v.checkpoint=1812961;
    v.estus=4;v.capacity=5;v.alive=v.grounded=v.target_present=true;
    const auto initial=v;
    CHECK(Test::isolated("sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/assets/hash",
                         "sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/saves/m4-recovery-test"));
    CHECK(!Test::isolated("sdmc:/3ds/DarkSouls3DS","sdmc:/3ds/DarkSouls3DS/saves"));
    CHECK(!Test::isolated("sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/assets/hash",
                          "sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/saves/m4-recovery-test/../../production"));
    CHECK(!Test::isolated(nullptr,nullptr));
    Test t;CHECK(t.begin(v));
    const auto rest=t.tick(0.1f,v);CHECK(rest.interact && !rest.exit && length(rest.direction)==0);
    v.target_alive=true;v.estus=5;t.tick(0.1f,v);CHECK(t.phase()==Phase::Approach);
    auto walk=[&](Phase phase){
        for(unsigned n=0;n<180 && t.phase()==phase;++n){
            const auto input=t.tick(0.1f,v);
            CHECK(!input.exit && !input.interact && length(input.direction)<=1.001f);
            v.feet=v.feet+input.direction*0.3f;
        }
    };
    walk(Phase::Approach);CHECK(t.phase()==Phase::FirstDeath);
    v.alive=false;v.deaths=1;v.hits_taken=6;v.souls=0;v.recoverable=2040;v.recovery=v.feet;
    t.tick(0.1f,v);CHECK(t.phase()==Phase::FirstRespawn);
    v.alive=true;v.feet=initial.feet;t.tick(0.1f,v);CHECK(t.phase()==Phase::Recover);
    bool pressed=false;
    for(unsigned n=0;n<180 && !pressed;++n){
        const Vec3 delta=v.recovery-v.feet;
        v.recover_ready=length(delta)<1.5f;
        const auto input=t.tick(0.1f,v);CHECK(!input.exit);
        pressed=input.interact;
        v.feet=v.feet+input.direction*0.3f;
    }
    CHECK(pressed && v.souls==0 && v.recoverable==2040); // driver never changes telemetry
    v.souls=2040;v.recoverable=0;v.recover_ready=false;t.tick(0.1f,v);
    CHECK(t.phase()==Phase::VerifyRecovery);
    CHECK(t.tick(0.1f,v).interact); // repeated A must not award again
    t.tick(0.5f,v);t.tick(0.5f,v);CHECK(t.phase()==Phase::SecondDeath);
    v.alive=false;v.deaths=2;v.hits_taken=12;v.souls=0;v.recoverable=2040;
    t.tick(0.1f,v);CHECK(t.phase()==Phase::SecondRespawn);
    v.alive=true;v.feet=initial.feet;t.tick(0.1f,v);CHECK(t.phase()==Phase::ApproachAgain);
    walk(Phase::ApproachAgain);CHECK(t.phase()==Phase::ThirdDeath);
    v.alive=false;v.deaths=3;v.hits_taken=18;v.recoverable=0;
    t.tick(0.1f,v);CHECK(t.phase()==Phase::ThirdRespawn);
    v.alive=true;v.feet=initial.feet;CHECK(t.tick(0.1f,v).exit && t.phase()==Phase::Done);
    CHECK(t.tick(0.1f,v).exit); // completion remains bounded

    Test rejected;auto bad=initial;bad.souls=0;
    CHECK(!rejected.begin(bad) && rejected.tick(0.1f,bad).exit);
    bad=initial;bad.checkpoint=1812900;CHECK(!rejected.begin(bad));
    bad=initial;bad.target_alive=true;CHECK(!rejected.begin(bad));
    bad=initial;bad.estus=5;CHECK(!rejected.begin(bad));
    bad=initial;bad.feet.x=NAN;CHECK(!rejected.begin(bad));
    CHECK(rejected.begin(initial));CHECK(rejected.tick(NAN,initial).exit);
    CHECK(rejected.phase()==Phase::Failed);
    CHECK(rejected.begin(initial));
    for(unsigned n=0;n<14;++n)rejected.tick(1.0f,initial);
    CHECK(rejected.phase()==Phase::Failed && rejected.tick(0.1f,initial).exit);
    // A fabricated fall/death without any CombatWorld hit is not accepted.
    CHECK(rejected.begin(initial));bad=initial;bad.target_alive=true;bad.estus=5;
    rejected.tick(0.1f,bad);
    bad.feet={39,193.15f,3};
    // Visit the source lane waypoints in order using synthetic observations.
    for(Vec3 p : {Vec3(34.411f,193.15f,22.155f),Vec3(39,193.15f,20.65f),
                  Vec3(39,193.15f,19),Vec3(39,193.15f,3)}) {bad.feet=p;rejected.tick(0.1f,bad);}
    bad.alive=false;bad.deaths=1;bad.souls=0;bad.recoverable=2040;
    CHECK(rejected.tick(0.1f,bad).exit && rejected.phase()==Phase::Failed);

    Test save_active;v=initial;CHECK(save_active.begin(v,Test::Mode::SaveActive));
    v.target_alive=true;v.estus=5;save_active.tick(0.1f,v);
    for(Vec3 p : {Vec3(34.411f,193.15f,22.155f),Vec3(39,193.15f,20.65f),
                  Vec3(39,193.15f,19),Vec3(39,193.15f,3)}) {v.feet=p;save_active.tick(0.1f,v);}
    v.alive=false;v.deaths=1;v.hits_taken=12;v.souls=0;v.recoverable=2040;v.recovery=v.feet;
    save_active.tick(0.1f,v);CHECK(save_active.phase()==Phase::FirstRespawn);
    v.alive=true;v.feet=initial.feet;
    CHECK(save_active.tick(0.1f,v).exit && save_active.phase()==Phase::Done && v.recoverable==2040);
    Test resumed;CHECK(resumed.begin(v,Test::Mode::ResumeActive) && resumed.phase()==Phase::Recover);
    CHECK(resumed.expectedSouls()==2040);
    v.feet=v.recovery;v.recover_ready=true;CHECK(resumed.tick(0.1f,v).interact);
    v.souls=2040;v.recoverable=0;resumed.tick(0.1f,v);CHECK(resumed.phase()==Phase::VerifyRecovery);
    resumed.tick(0.5f,v);resumed.tick(0.6f,v);CHECK(resumed.phase()==Phase::ApproachAgain);
    for(Vec3 p : {Vec3(34.411f,193.15f,22.155f),Vec3(39,193.15f,20.65f),
                  Vec3(39,193.15f,19),Vec3(39,193.15f,3)}) {v.feet=p;resumed.tick(0.1f,v);}
    CHECK(resumed.phase()==Phase::VerifyStand);
    resumed.tick(1.0f,v);CHECK(resumed.tick(1.1f,v).exit && resumed.phase()==Phase::Done);
    CHECK(!resumed.begin(v,Test::Mode::ResumeActive)); // no marker cannot fake a resume
    CHECK(!resumed.begin(initial,Test::Mode(99)));
}

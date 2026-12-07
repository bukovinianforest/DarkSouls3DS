// Original MSB/AIP c2500_0002 (1810103) and c2500_0018 (1810207) have
// identical transforms. Hiding only the latter's mesh still produces two hits.
static void visitCombatPresence() {
    CombatWorld world;CHECK(world.init(3));
    const Vec3 feet(-7.76f,208.43f,5);
    const int player=world.add(CombatantDesc{.35f,1.7f,0},feet-Vec3(0,0,1.6f));
    const int first=world.add(CombatantDesc{.4f,1.5f,1},feet);
    const int returning=world.add(CombatantDesc{.4f,1.5f,1},feet);
    CHECK(player>=0&&first>=0&&returning>=0);
    auto hit=[&](int expected,unsigned count) {
        const int swing=world.beginSwing(player);CHECK(swing>=0);
        const Vec3 a=feet+Vec3(0,.5f,0),b=feet+Vec3(0,1,0);
        CHECK(world.sweep(swing,a,b,a,b,.1f)==count);
        HitEvent events[4];CHECK(world.takeHits(events,4)==count);
        if(count==1)CHECK(events[0].target==expected);
        world.endSwing(swing);
    };
    hit(-1,2); // reproduced visibility-only defect, before the runtime presence fix
    for(bool return_visit:{false,true}) {
        auto presence=[&]() {
            world.setEnabled(first,asylumCharacterEnabledForVisit(1810103,return_visit));
            world.setEnabled(returning,asylumCharacterEnabledForVisit(1810207,return_visit));
        };
        const int live=return_visit?returning:first,absent=return_visit?first:returning;
        presence();CHECK(world.enabled(live)&&!world.enabled(absent));hit(live,1);
        world.setEnabled(live,false);hit(-1,0); // death does not activate its hidden counterpart
        presence();CHECK(world.enabled(live)&&!world.enabled(absent));hit(live,1); // eligible respawn only
        hit(live,1); // a later swing must still never contact the absent actor
    }
}

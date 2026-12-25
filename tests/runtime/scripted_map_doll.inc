    // The Peculiar Doll (goods 384) lies in the first cell only on the second visit (flag 11810000).
    static void doll(const char* root) {
        constexpr uint32_t kSecond=11810000,kDoll=384;
        const Vec3 at(-13.65f,184.94f,47.26f);
        const auto stand=[&](Boot& b) {
            auto& r=*b.r;
            r.player.setStart(at+Vec3(0,.1f,0),0,&r.gameplayCollision());
            for(int i=0;i<30;++i){r.player.heal(r.player.maxHealth());frame(r);}
            const Vec3 q=r.player.position();
            std::printf("doll: player (%.2f %.2f %.2f) grounded=%d state=%d hint=%d\n",q.x,q.y,q.z,int(r.player.grounded()),int(r.player.state()),r.map_.actors.map_treasure_hint);
        };
        const auto use=[&](Boot& b) {
            for(int i=0;i<3;++i){b.r->player.heal(b.r->player.maxHealth());frame(*b.r,KEY_B);}
            for(int i=0;i<150;++i){b.r->player.heal(b.r->player.maxHealth());frame(*b.r);}
        };
        const auto held=[&](Boot& b){return b.persistent.progression.quantity(kDoll);};
        // 1. first visit: not offered, nothing given.
        auto b=boot(root,"m18_01_00_00",nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
        REQUIRE(!b->persistent.progression.flag(kSecond));
        stand(*b);
        REQUIRE(b->r->map_.actors.map_treasure_hint<0);
        use(*b);
        REQUIRE(held(*b)==0);
        b.reset();
        // 2. second visit: offered, one doll.
        b=boot(root,"m18_01_00_00",nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());p.setFlag(kSecond);});
        stand(*b);
        REQUIRE(b->r->player.grounded() && b->r->map_.actors.map_treasure_hint>=0);
        REQUIRE(held(*b)==0);
        use(*b);
        std::printf("doll: held after pick-up %u\n",unsigned(held(*b)));
        REQUIRE(held(*b)==1);
        // 3. restored into a new boot: not offered, still one.
        const auto kept=b->persistent.progression.snapshot();b.reset();
        b=boot(root,"m18_01_00_00",nullptr,[&](ProgressionState& p){REQUIRE(p.restore(kept));});
        REQUIRE(held(*b)==1);
        stand(*b);
        REQUIRE(b->r->map_.actors.map_treasure_hint<0);
        use(*b);
        REQUIRE(held(*b)==1);
        std::puts("doll: PASS");
    }

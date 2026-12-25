    // Skeletons of a living necromancer (m13_00) and the ghosts of New Londo (m16_00): part of RuntimeInputHarness in
    // test_scripted_map.cpp. KB gameplay_semantics 356, 357, 359, 362.
    static int slotOf(Boot& b,int32_t entity) {
        const auto& A=b.r->map_.actors;
        for(int i=0;i<A.actor_count;++i)if(A.actors[i].entity_id==entity)return i;
        return -1;
    }
    // Blows with the right hand until `done`; the seconds it took.
    template<class Done> static float fight(Boot& b,int32_t entity,float seconds,Done done) {
        auto& r=*b.r;float t=0;
        while(t<seconds && !done()) {
            if(int(t*30)%36==0) {
                r.player.heal(r.player.maxHealth());
                if(visit(b,entity,1.1f,false)){frame(r,KEY_R);frame(r,0,KEY_R);t+=2.f/30;}
            }
            r.player.heal(r.player.maxHealth());frame(r);t+=1.f/30;
        }
        return t;
    }
    static void skeletons(const char* root) {
        constexpr int32_t kNecromancer=1300100,kSkeleton=1300101,kOther=1300102;
        auto b=boot(root,"m13_00_00_00",nullptr,[](ProgressionState& p){seasoned(p);});
        auto& r=*b->r;auto& A=r.map_.actors;auto& p=b->persistent.progression;
        const auto live=[&](float seconds,auto done){float t=0;for(;t<seconds && !done();t+=1.f/30){r.player.heal(r.player.maxHealth());frame(r);}return t;};
        frames(r,30);
        Actor& a=A.actors[slotOf(*b,kSkeleton)];Actor& master=A.actors[slotOf(*b,kNecromancer)];
        using R=Actor::Revival;
        REQUIRE(a.undying() && !master.dead && a.revival==R::None);
        const uint32_t souls=p.souls();
        const float felled=fight(*b,kSkeleton,60,[&]{return a.revival!=R::None;});
        std::printf("skeletons: falls apart after %.1f s of blows, hp %.0f of %.0f\n",felled,a.health,a.max_health);
        REQUIRE(a.revival==R::Falls && a.health==1 && !a.dead && p.souls()==souls);
        const float down=live(6,[&]{return a.revival==R::Lies;});
        REQUIRE(a.revival==R::Lies && a.shut && !A.combat.enabled(a.combat) && !actorActive(&A,int(&a-A.actors)));
        const float lies=live(10,[&]{return a.revival==R::Rises;}),rises=live(10,[&]{return a.revival==R::None;});
        std::printf("skeletons: down %.2f s, lies %.2f s, rises %.2f s, hp %.0f\n",down,lies,rises,a.health);
        REQUIRE(std::fabs(down-2.67f)<.1f && std::fabs(lies-5)<.1f && std::fabs(rises-4.07f)<.1f);
        REQUIRE(a.health==a.max_health && !a.shut && A.combat.enabled(a.combat) && p.souls()==souls);
        live(2,[]{return false;});
        REQUIRE(!a.dead && a.react<=0);
        // A divine weapon ends it.
        REQUIRE(p.add(inventoryKey(ItemKind::Weapon,202600),1) && p.equip(EquipmentSlot::RightHand1,202600));
        frames(r,60);
        REQUIRE(p.weapon()/100==2026);
        fight(*b,kSkeleton,60,[&]{return a.dead || a.revival!=R::None;});
        std::printf("skeletons: a divine blade: dead=%d souls +%u\n",a.dead,unsigned(p.souls()-souls));
        REQUIRE(a.dead && p.souls()>souls);
        // Its necromancer's death ends one that lies, and the others die like anybody.
        Actor& other=A.actors[slotOf(*b,kOther)];
        receiveNpcBlow(&A,slotOf(*b,kOther),1e6f,NpcFlinch::None,p,r.gameplayCollision());
        REQUIRE(!other.dead && other.health==1);
        live(10,[&]{return other.revival==R::Lies;});
        REQUIRE(other.revival==R::Lies);
        receiveNpcBlow(&A,slotOf(*b,kNecromancer),1e6f,NpcFlinch::None,p,r.gameplayCollision());
        REQUIRE(master.dead);
        const float perished=live(4,[&]{return other.dead;});
        std::printf("skeletons: the necromancer is dead, the lying one perishes after %.1f s\n",perished);
        REQUIRE(other.dead);
        int bound=0;for(int32_t e=1300101;e<=1300114;++e)if(const int i=slotOf(*b,e);i>=0)bound+=A.actors[i].undying();
        REQUIRE(bound==0);
        // Rest: the necromancer stays dead (disableRespawn or not, its event decides), the skeletons are whole again.
        die(*b);frames(r,30);
        std::printf("skeletons: after a rest: necromancer dead=%d, skeleton dead=%d undying=%d hp %.0f\n",master.dead,a.dead,a.undying(),a.health);
        REQUIRE(!a.dead && a.health==a.max_health && a.revival==R::None && !a.shut && a.undying()==!master.dead);
        std::puts("skeletons: PASS");
    }
    static void ghosts(const char* root) {
        auto b=boot(root,"m16_00_00_00",nullptr,[](ProgressionState& p){seasoned(p);});
        auto& r=*b->r;auto& A=r.map_.actors;auto& p=b->persistent.progression;auto& e=b->persistent.player_.effects();
        frames(r,30);
        int who=-1;
        for(int i=0;i<A.actor_count && who<0;++i) {
            const Actor& a=A.actors[i];
            if(std::strcmp(A.models[a.model].name,"c2670") || !a.aliveForGameplay() || a.entity_id<=0)continue;
            if(visit(*b,a.entity_id,1.1f,false))who=i;
        }
        REQUIRE(who>=0);
        Actor& a=A.actors[who];const float whole=a.health;
        std::printf("ghosts: %ld hp %.0f nature %u\n",long(a.entity_id),whole,a.nature);
        REQUIRE(a.nature&gameplay::weapon_versus::Ghost);
        fight(*b,a.entity_id,10,[]{return false;});
        REQUIRE(a.health==whole && !a.attacked_by_player);
        // Its blows go through a guard.
        float worst=0;
        for(int f=0;f<30*40 && worst==0;++f) {
            if(f%150==0)visit(*b,a.entity_id,1.6f,false);
            const float before=r.player.health();frame(r,f?0:KEY_L);
            worst=std::max(worst,before-r.player.health());r.player.heal(r.player.maxHealth());
        }
        frame(r,0,KEY_L);
        std::printf("ghosts: through the guard: %.0f\n",worst);
        REQUIRE(worst>0);
        // Among the ghosts: goods 312.
        REQUIRE(p.add(312,1) && consumeEffectGoods(p,e,r.player,312));
        const float t=fight(*b,a.entity_id,30,[&]{return a.health<whole;});
        std::printf("ghosts: cursed for a time: hp %.0f after %.1f s\n",a.health,t);
        REQUIRE(a.health<whole);
        std::puts("ghosts: PASS");
    }

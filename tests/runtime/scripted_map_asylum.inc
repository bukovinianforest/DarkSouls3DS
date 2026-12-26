    // The Asylum's second visit (m18_02 of the data): what waits there once the crow has brought the player back.
    static constexpr const char* kAsylumAgain="m18_02_00_00";
    static void returned(ProgressionState& p) {
        seasoned(p);for(uint32_t f:{16u,11810000u,11810001u,11810002u,11020001u})REQUIRE(p.setFlag(f));
    }
    static bool who(Boot& b,int32_t entity) {
        const auto& a=b.r->map_.actors;for(int i=0;i<a.actor_count;++i)if(a.actors[i].entity_id==entity)return true;
        return false;
    }
    // The floor of the hall gives way, under it the Stray Demon, and a ladder up when it is dead.
    static void stray(const char* root) {
        constexpr int32_t kFight=1810810,kFloor=1811200,kLadder=1811141;constexpr uint32_t kWon=11810900;
        auto b=boot(root,kAsylumAgain,nullptr,returned);auto& r=*b->r;auto& d=boss(*b,kFight);
        frames(r,1);REQUIRE(!d.ai_on && d.bar<0 && b->script().object(kFloor)->present);
        for(int32_t e:{1810101,1810113,1810800})REQUIRE(!who(*b,e));
        for(int32_t e:{1810200,1810201,1810212,1810213})REQUIRE(who(*b,e));
        // It breaks under the player's own feet; the fall is the way down.
        const Vec3 hall=region(*b,1812400);place(r,hall+Vec3(0,1,0));
        REQUIRE(until(*b,3,[&]{return !b->script().object(kFloor)->present;}));
        const bool down=until(*b,8,[&]{return r.player.grounded() && r.player.position().y<hall.y-10;});
        const Vec3 at=r.player.position();
        std::printf("STRAY fell=%d to (%.1f %.1f %.1f) health %.0f\n",down,at.x,at.y,at.z,r.player.health());
        REQUIRE(down && r.player.health()>0);whole(r);
        if(!until(*b,2,[&]{return d.ai_on;}))place(r,region(*b,1812896)+Vec3(0,1,0));
        REQUIRE(until(*b,8,[&]{return d.placed() && d.ai_on && d.bar>=0;}));
        comes(*b,d,"STRAY",40);brawl(*b,d,"STRAY",60,6);
        victory(*b,d,"STRAY",kWon,20000);
        stand(r,2);
        std::printf("STRAY slab=%d ladder=%d music=%d\n",held(*b,1070),b->script().object(kLadder)!=nullptr,int(r.map_.script_music));
        std::puts("STRAY PASS");
    }

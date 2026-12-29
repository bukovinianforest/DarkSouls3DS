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
    // The crow's nest (events 11810641 and 11815110): a thing left there is gone, its present lies there, once per kind.
    static void nest(const char* root) {
        constexpr uint32_t kRubbish=380,kTraded=11810611,kTaken=51810900,kLot=3100;
        auto b=boot(root,kAsylumAgain,nullptr,returned);auto& r=*b->r;auto& p=b->persistent.progression;
        REQUIRE(r.ui.initialize());r.ui_ready=true;REQUIRE(p.add(kRubbish,2));
        const auto pick=[&](uint32_t want) {   // the list shows a page: down to the row, then use it
            gameplay::SpareItem all[64];const unsigned n=std::min(64u,gameplay::spareItems(p,0,all,64));
            for(unsigned i=0;i<n;++i) {
                if(all[i].key==want){act(*b,ui::UIActionType::ServicePick,int(r.ui.model().service.cursor));return true;}
                act(*b,ui::UIActionType::ServiceMove,ui::kServiceDown);
            }
            return false;
        };
        const auto leave=[&] {
            place(r,region(*b,1812200)+Vec3(0,.5f,0));frames(r,.5f);
            REQUIRE(press(*b) && r.ui.model().service.active);
            REQUIRE(pick(gameplay::inventoryKey(gameplay::ItemKind::Goods,kRubbish)));
            frames(r,2);REQUIRE(!r.ui.model().service.active);
        };
        leave();
        std::printf("NEST left: rubbish=%u traded=%d\n",p.quantity(kRubbish),p.flag(kTraded));
        REQUIRE(p.quantity(kRubbish)==1 && p.flag(kTraded) && !p.flag(kTaken));
        // Event 11815110 brings it as the map loads: it lies there once the player has come back.
        const ProgressionState::Snapshot traded=p.snapshot();
        b.reset();   // one map at a time: the tables of its enemies are shared
        auto c=boot(root,kAsylumAgain,nullptr,[&](ProgressionState& q){returned(q);REQUIRE(q.restore(traded));});
        auto& back=*c->r;auto& q=c->persistent.progression;
        place(back,region(*c,1812201)+Vec3(0,.5f,0));frames(back,2);
        std::printf("NEST back: traded=%d taken=%d\n",q.flag(kTraded),q.flag(kTaken));
        REQUIRE(until(*c,6,[&]{if(hint(*c))press(*c);return q.flag(kTaken);}));
        std::printf("NEST present lot %u taken, traded=%d\n",kLot,q.flag(kTraded));
        // The same kind a second time stays the player's.
        const unsigned kept=q.quantity(kRubbish);
        REQUIRE(back.ui.initialize());back.ui_ready=true;
        place(back,region(*c,1812200)+Vec3(0,.5f,0));frames(back,.5f);
        if(press(*c) && back.ui.model().service.active) {
            gameplay::SpareItem all[64];const unsigned n=std::min(64u,gameplay::spareItems(q,0,all,64));
            for(unsigned k=0;k<n;++k) {
                if(all[k].key==gameplay::inventoryKey(gameplay::ItemKind::Goods,kRubbish)){act(*c,ui::UIActionType::ServicePick,int(back.ui.model().service.cursor));break;}
                act(*c,ui::UIActionType::ServiceMove,ui::kServiceDown);
            }
            frames(back,2);
        }
        REQUIRE(q.quantity(kRubbish)==kept);
        std::puts("NEST PASS");
    }

    // Pinwheel (m13_00): part of RuntimeInputHarness in test_scripted_map.cpp.
    static void pinwheel(const char* root) {
        constexpr int32_t kBoss=1300800,kFirst=1300801,kClones=14;constexpr uint32_t kWon=6;
        runtime_host::allow_cinematic_frames=true;
        auto b=boot(root,"m13_00_00_00",nullptr,[](ProgressionState& p){seasoned(p);});
        auto& r=*b->r;auto& p=b->persistent.progression;
        const auto live=[&](float seconds,auto done) {
            float t=0;
            for(;t<seconds && !done();t+=1.f/30){r.player.heal(r.player.maxHealth());frame(r);}
            return t;
        };
        const auto cloneUp=[&]{int n=0;for(int32_t e=kFirst;e<kFirst+kClones;++e){SourceBoss& c=boss(*b,e);n+=c.placed() && !c.dead && !c.gone;}return n;};
        SourceBoss& pin=boss(*b,kBoss);
        // (1)
        live(2,[]{return false;});
        std::printf("pinwheel 1: bar=%d ai_on=%d clones=%d flag6=%d\n",pin.bar,int(pin.ai_on),cloneUp(),int(p.flag(kWon)));
        REQUIRE(pin.bar<0 && !pin.ai_on && cloneUp()==0 && !p.flag(kWon));
        // (2)
        r.player.setStart(region(*b,1302999)+Vec3(0,.2f,0),0,&r.gameplayCollision());
        const float w=live(20,[&]{return pin.bar>=0;});
        live(1,[]{return false;});
        std::printf("pinwheel 2: bar=%d after %.1f s, ai_on=%d, hp %.0f/%.0f\n",pin.bar,w,int(pin.ai_on),pin.controller.hp(),pin.controller.maxHp());
        REQUIRE(pin.bar>=0 && pin.ai_on && pin.controller.hp()==pin.controller.maxHp());
        // (3)
        const uint32_t d0=pin.ai.decisions();Vec3 last=pin.actor.feet();float maxJump=0;int seenClones=0,maxClones=0;bool wasUp[kClones]={};
        int appeared=0,vanished=0;
        for(int f=0;f<30*60;++f) {
            r.player.heal(r.player.maxHealth());frame(r);
            const Vec3 at=pin.actor.feet();maxJump=std::max(maxJump,std::sqrt((at.x-last.x)*(at.x-last.x)+(at.y-last.y)*(at.y-last.y)+(at.z-last.z)*(at.z-last.z)));last=at;
            for(int i=0;i<kClones;++i){SourceBoss& c=boss(*b,kFirst+i);const bool up=c.placed() && !c.dead && !c.gone;
                if(up && !wasUp[i])++appeared;if(!up && wasUp[i])++vanished;wasUp[i]=up;}
            maxClones=std::max(maxClones,cloneUp());
        }
        (void)seenClones;
        std::printf("pinwheel 3: decisions +%u, biggest foot jump %.1f m, clones appeared %d vanished %d max at once %d, hp %.0f\n",
            unsigned(pin.ai.decisions()-d0),maxJump,appeared,vanished,maxClones,pin.controller.hp());
        REQUIRE(pin.ai.decisions()>d0);
        REQUIRE(appeared>=1);
        // He steps back from who comes near, and vanishes when there is no room behind him or a blow hurt him (clip 3008, event 11305396).
        maxJump=0;
        for(int f=0;f<30*60 && maxJump<3;++f) {
            const Vec3 was=pin.actor.feet();
            if(f%30==0 && pin.placed()){const Vec3 way=r.player.position()-was;const float far=length(way);if(far>3)r.player.setStart(was+way*(2.5f/far)+Vec3(0,.3f,0),0,&r.gameplayCollision());}
            if(f%120==60)pin.hurt(5,-1);
            r.player.heal(r.player.maxHealth());frame(r);
            maxJump=std::max(maxJump,length(pin.actor.feet()-was));
        }
        std::printf("pinwheel 3: beside him: foot jump %.1f m, hp %.0f\n",maxJump,pin.controller.hp());
        REQUIRE(maxJump>3);
        // Below 30 % of his health the clones vanish (events 11305398, 11305330: clip 3009) and he calls new ones.
        pin.hurt(pin.controller.hp()-pin.controller.maxHp()*.25f,-1);
        const float gone=live(60,[&]{return cloneUp()==0;}),back=live(60,[&]{return cloneUp()>0;});
        std::printf("pinwheel 3: weak: clones gone after %.1f s, new ones after %.1f s\n",gone,back);
        REQUIRE(gone<60 && back<60);
        // (4)
        SourceBoss* clone=nullptr;
        for(int i=0;i<kClones && !clone;++i){SourceBoss& c=boss(*b,kFirst+i);if(c.placed() && !c.dead && !c.gone)clone=&c;}
        if(!clone)live(30,[&]{return cloneUp()>0;});
        for(int i=0;i<kClones && !clone;++i){SourceBoss& c=boss(*b,kFirst+i);if(c.placed() && !c.dead && !c.gone)clone=&c;}
        std::printf("pinwheel 4: clone %s\n",clone?"found":"none alive");
        REQUIRE(clone);
        const float mine=pin.controller.hp();const bool killed=clone->hurt(clone->controller.maxHp()*10,-1);
        live(2,[]{return false;});
        std::printf("pinwheel 4: clone hit, boss hp %.0f -> %.0f, bar=%d, flag6=%d, clone dead=%d killed=%d\n",mine,pin.controller.hp(),pin.bar,int(p.flag(kWon)),int(clone->dead),int(killed));
        REQUIRE(pin.bar>=0 && !p.flag(kWon) && pin.controller.hp()==mine && !pin.dead);
        // (5)
        const uint32_t souls=p.souls();
        pin.hurt(pin.controller.maxHp()*10,-1);
        const float won=live(30,[&]{return p.flag(kWon);});
        live(5,[]{return false;});
        const bool fog=gateShown(*b,1301990);
        std::printf("pinwheel 5: won after %.1f s flag6=%d souls +%u (row %u) clones=%d bar=%d dead=%d fog gate shown=%d ladder obj present=%d\n",won,int(p.flag(kWon)),
            unsigned(p.souls()-souls),unsigned(pin.row->souls),cloneUp(),pin.bar,int(pin.dead),int(fog),int(b->script().object(1301143)->present));
        REQUIRE(p.flag(kWon) && p.souls()-souls==pin.row->souls && cloneUp()==0 && pin.bar<0 && !fog);
        live(5,[]{return false;});
        REQUIRE(p.souls()-souls==pin.row->souls);
        // (6)
        const auto kept=p.snapshot();b.reset();
        auto again=boot(root,"m13_00_00_00",nullptr,[&](ProgressionState& q){REQUIRE(q.restore(kept));});
        auto& r2=*again->r;
        r2.player.setStart(region(*again,1302999)+Vec3(0,.2f,0),0,&r2.gameplayCollision());
        for(int i=0;i<30*10;++i){r2.player.heal(r2.player.maxHealth());frame(r2);}
        int alive=0;for(int32_t e=kBoss;e<kFirst+kClones;++e){SourceBoss& c=boss(*again,e);alive+=c.placed() && !c.dead && !c.gone;}
        std::printf("pinwheel 6: second boot, alive=%d bar=%d\n",alive,boss(*again,kBoss).bar);
        REQUIRE(alive==0 && boss(*again,kBoss).bar<0);
        std::puts("pinwheel: PASS");
    }

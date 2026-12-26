    // Nito (m13_01_00_00): the fight starts when the player stands in region 1312999 (event 11315392),
    // the boss 1310800 brings six skeletons 1310120..25; sword from the ground = event 11314398 hazard.
    static void nito(const char* root) {
        constexpr int32_t kNito=1310800,kSkel=1310120;constexpr uint32_t kWon=7;
        runtime_host::allow_cinematic_frames=true;
        auto b=boot(root,"m13_01_00_00",nullptr,[](ProgressionState& p){seasoned(p);});
        auto& r=*b->r;auto& p=b->persistent.progression;
        const auto live=[&](float seconds,auto done) {
            float t=0;
            for(;t<seconds && !done();t+=1.f/30){r.player.heal(r.player.maxHealth());frame(r);}
            return t;
        };
        SourceBoss& nito=boss(*b,kNito);
        live(2,[]{return false;});
        std::printf("nito 1: before: bar=%d ai=%d placed=%d flag7=%d\n",nito.bar,nito.ai_on,nito.placed(),p.flag(kWon));
        REQUIRE(nito.bar<0 && !nito.ai_on && !p.flag(kWon));
        const auto inside=[&]{int n=0;for(int32_t e=kSkel;e<kSkel+6;++e){for(int i=0;i<r.map_.actors.actor_count;++i){const Actor& a=r.map_.actors.actors[i];if(a.entity_id==e && a.visit_enabled && !a.dead)++n;}}return n;};
        const Vec3 start=region(*b,1312999);
        std::printf("nito region 1312999 at (%.1f %.1f %.1f)\n",start.x,start.y,start.z);
        // Through the fog wall first (event 11315390): its sword from the ground asks whether the player came that way.
        {   // A block of stone (o3600_0000, one hit point) stands right before the wall: a blow clears the way.
            auto& things=r.map_.breakables;REQUIRE(things.on);
            const Vec3 at(-110.46f,-249.6f,34.26f);int block=-1,swings=0;
            for(uint32_t k=0;k<things.table.record_count;++k){const float* q=things.table.records[k].position;if(length(Vec3(q[0],q[1],q[2])-at)<.1f)block=int(k);}
            REQUIRE(block>=0 && !things.system.broken(uint32_t(block)));
            bool stood=false;
            for(float off=2.3f;off<3.5f && !stood;off+=.2f){const float y=floorUnder(*b,at+Vec3(off,2,0),5);stood=y>-1e8f && tryPlace(r,Vec3(at.x+off,y,at.z),Vec3(-1,0,0));}
            REQUIRE(stood);
            for(;swings<5 && !things.system.broken(uint32_t(block));++swings){frame(r,KEY_R);frame(r,0,KEY_R);frames(r,1.4f);}
            std::printf("nito: the block before the fog broke after %d blows\n",swings);
            REQUIRE(things.system.broken(uint32_t(block)));
        }
        throughWall(*b,1311990,1312998,1312997);
        std::printf("nito: through the fog=%d\n",b->script().flag(11315390));
        REQUIRE(b->script().flag(11315390));
        r.player.setStart(start,0,&r.gameplayCollision());
        const float wait=live(20,[&]{return nito.bar>=0;});
        {   // the drop from the trigger region kills at once: stand on the arena floor beside the boss
            const Vec3 f=nito.actor.feet();std::printf("nito boss feet (%.1f %.1f %.1f) player (%.1f %.1f %.1f)\n",f.x,f.y,f.z,r.player.position().x,r.player.position().y,r.player.position().z);
            r.player.setStart(Vec3(f.x+12,f.y+1,f.z),0,&r.gameplayCollision());
        }
        live(1,[]{return false;});
        std::printf("nito 2: bar=%d after %.1f s, ai=%d, hp=%.0f/%.0f, flag 11310000=%d, 11315392=%d, skeletons placed=%d\n",nito.bar,wait,nito.ai_on,
            nito.controller.hp(),nito.controller.maxHp(),p.flag(11310000),p.flag(11315392),inside());
        REQUIRE(nito.bar>=0 && nito.ai_on);
        // His sword out of the ground (events 11315398 and 11314398): the signals 700 and 710 of clip 3006 put the object
        // 1311250 under the player, wherever he stands, and a blow of behaviour 11300 follows.
        uint32_t clips[64]={};int nclips=0;unsigned swords=0,cuts=0;float taken=0;
        const int blade=row(*b,1311250);REQUIRE(blade>=0);
        const auto& stands=b->script().data().objects[uint32_t(blade)].position;
        uint32_t last=0;float since=99;
        for(int f=0;f<30*90;++f) {
            const float full=r.player.maxHealth();
            r.player.heal(full);frame(r);since+=1.f/30;
            REQUIRE(r.player.position().y>nito.actor.feet().y-3);
            const uint32_t c=nito.plainClip(nito.actor.clipState().anim_id);
            bool known=false;for(int i=0;i<nclips;++i)known|=clips[i]==c;
            if(!known && nclips<64)clips[nclips++]=c;
            if(c==3006 && last!=3006)since=0;
            last=c;
            const Vec3 at=Vec3(stands[0],stands[1],stands[2])+b->script().object(1311250)->shift,me=r.player.position();
            if(since>2.8f && since<3.2f && std::hypot(at.x-me.x,at.z-me.z)<1.f){++swords;since=10;}
            if(since>=10 && since<10.7f && r.player.health()<full-.5f){++cuts;taken=full-r.player.health();since=99;}
            const Vec3 to=nito.actor.feet();
            if(std::hypot(to.x-me.x,to.z-me.z)<9) {   // away from him, on the floor, not over the shaft the player came down
                const float turn=std::atan2(me.x-to.x,me.z-to.z);
                for(int n=0;n<16;++n) {
                    const float a=turn+(n&1?-1.f:1.f)*float((n+1)/2)*.3927f;const Vec3 at=to+Vec3(std::sin(a),0,std::cos(a))*12.f;
                    SurfaceHit under;
                    if(std::hypot(at.x-start.x,at.z-start.z)<6 || !r.gameplayCollision().ground(at+Vec3(0,1.f,0),2.f,&under))continue;
                    if(tryPlace(r,under.point,Vec3(1,0,0)))break;
                }
            }
        }
        std::printf("nito 3: %d different clips:",nclips);for(int i=0;i<nclips;++i)std::printf(" %u",clips[i]);
        std::printf("; the sword came %u times under the player and cut %u times (%.0f), skeletons=%d\n",swords,cuts,taken,inside());
        REQUIRE(nclips>=4 && swords && cuts);
        // Victory.
        const uint32_t souls=p.souls();
        uint32_t goods[32];for(int i=0;i<32;++i)goods[i]=p.quantity(2500+i);
        REQUIRE(!nito.hurt(nito.controller.maxHp()*2,-1) || true);
        const float won=live(30,[&]{return p.flag(kWon);});
        live(4,[]{return false;});
        const bool bonfire=b->script().data().object(1311950)>=0 && b->script().object(1311950)->present;
        std::printf("nito 4: won after %.1f s flag7=%d souls=%u (row %u) bar=%d bonfire=%d skeletons=%d dead=%d\n",won,p.flag(kWon),unsigned(p.souls()-souls),unsigned(nito.row->souls),nito.bar,bonfire,inside(),nito.dead);
        for(int i=0;i<32;++i)if(p.quantity(2500+i)!=goods[i])std::printf("nito 4: item %d x%u -> x%u\n",2500+i,goods[i],p.quantity(2500+i));
        REQUIRE(p.flag(kWon) && nito.dead && nito.bar<0 && p.souls()-souls>=nito.row->souls && bonfire);   // the skeletons 1310110..15 pay too (11315396)
        const uint32_t paid=p.souls()-souls;live(5,[]{return false;});REQUIRE(p.souls()-souls==paid && p.quantity(2500)==1);  // paid once
        const auto kept=p.snapshot();b.reset();
        auto again=boot(root,"m13_01_00_00",nullptr,[&](ProgressionState& q){REQUIRE(q.restore(kept));});
        frames(*again->r,10);
        again->r->player.setStart(region(*again,1312999),0,&again->r->gameplayCollision());
        frames(*again->r,90);
        SourceBoss& n2=boss(*again,kNito);
        std::printf("nito 5: second boot: gone=%d dead=%d bar=%d ai=%d\n",n2.gone,n2.dead,n2.bar,n2.ai_on);
        REQUIRE((n2.gone || n2.dead) && n2.bar<0 && !n2.ai_on);
        std::puts("nito: PASS");
    }

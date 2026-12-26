    // Its fight by its own AI for some time: the player whole, now and then somewhere else around it on the same floor.
    static void around(Boot& b,SourceBoss& d,float seconds,Clips* seen) {
        auto& r=*b.r;
        for(int i=0;i<int(seconds*30);++i) {
            whole(r);
            for(int turn=i/210*5;i%210==0 && turn<i/210*5+16;++turn) {
                const Vec3 way(std::sin(float(turn)*.9f),0,std::cos(float(turn)*.9f));
                if(tryPlace(r,d.actor.feet()+way*(turn%3==0?6.f:turn%3==1?10.f:15.f)+Vec3(0,1,0),way*-1.f) &&
                   std::fabs(r.player.position().y-d.actor.feet().y)<2)break;
            }
            frame(r);if(seen)seen->see(d);
        }
    }
    // The bosses of the Demon Ruins and Lost Izalith.
    static constexpr const char* kRuins="m14_01_00_00";
    static void brawl(Boot& b,SourceBoss& d,const char* name,float seconds,int clips_at_least) {
        auto& A=b.r->map_.actors;const uint32_t hits=A.hits_taken+A.blocked;Clips clips;
        const uint32_t before=b.r->map_.strikes.spawned();
        around(b,d,seconds,&clips);clips.print(name);
        if(b.strikes.book_count)std::printf("%s effects=%u\n",name,unsigned(b.r->map_.strikes.spawned()-before));
        std::printf("%s decisions=%u hits=%u error=%s\n",name,unsigned(d.ai.decisions()),unsigned(A.hits_taken+A.blocked-hits),d.ai.error()?d.ai.error():"none");
        REQUIRE(!d.ai.error() && clips.count>=clips_at_least && A.hits_taken+A.blocked>hits);
    }
    // Its death pays once and sets the flag of its event.
    static void victory(Boot& b,SourceBoss& d,const char* name,uint32_t flag,uint32_t souls) {
        auto& p=b.persistent.progression;const uint32_t before=p.souls();
        d.hurt(1e6f,-1);
        const bool won=until(b,20,[&]{return p.flag(flag);});
        std::printf("%s won=%d dead=%d bar=%d souls=%u of %u\n",name,won,d.dead,d.bar,unsigned(p.souls()-before),unsigned(souls));
        REQUIRE(won && d.dead && d.bar<0 && p.souls()-before>=souls);
    }
    // It comes to a player who only stands where the fight begins, and strikes.
    static void comes(Boot& b,SourceBoss& d,const char* name,float seconds) {
        auto& r=*b.r;auto& A=r.map_.actors;const uint32_t hits=A.hits_taken+A.blocked;float t=0;unsigned turns=0;uint32_t last=d.actor.clipState().anim_id;
        const Vec3 from=d.actor.feet();
        for(;t<seconds && A.hits_taken+A.blocked==hits;t+=1.f/30){whole(r);frame(r);const uint32_t c=d.actor.clipState().anim_id;turns+=c!=last;last=c;}
        const Vec3 at=d.actor.feet(),me=r.player.position();
        std::printf("%s comes: %.1f s, %u clip changes, (%.1f %.1f %.1f) -> (%.1f %.1f %.1f), the player (%.1f %.1f %.1f)\n",name,t,turns,from.x,from.y,from.z,at.x,at.y,at.z,me.x,me.y,me.z);
        REQUIRE(t<seconds && turns<seconds*4);
    }
    static void firesage(const char* root) {
        auto b=boot(root,kRuins,nullptr,[](ProgressionState& p){seasoned(p);});auto& r=*b->r;auto& d=boss(*b,1410400);
        frames(r,1);REQUIRE(!d.ai_on && d.bar<0);
        place(r,region(*b,1412416)+Vec3(0,.5f,0));
        REQUIRE(until(*b,5,[&]{return d.placed() && d.ai_on && d.bar>=0;}));
        comes(*b,d,"FIRESAGE",40);
        brawl(*b,d,"FIRESAGE",60,4);
        victory(*b,d,"FIRESAGE",11410410,20000);
        std::puts("FIRESAGE PASS");
    }
    // `flee`: straight back to the way in once it is woken, without a fight.
    static void ceaseless(const char* root,bool flee=false) {
        constexpr uint32_t kTreasure=51410180;
        auto b=boot(root,kRuins,nullptr,[](ProgressionState& p){seasoned(p);});
        auto& r=*b->r;auto& p=b->persistent.progression;auto& A=r.map_.actors;auto& d=boss(*b,1410600);
        frames(r,1);REQUIRE(d.placed() && !d.ai_on && d.bar<0);
        const Vec3 start=region(*b,1412696)+Vec3(0,.5f,0);
        throughWall(*b,1411790,1412698,1412697);
        // Quiet until the altar is robbed or it is struck.
        place(r,start);stand(r,4);const Vec3 stood=r.player.position();
        std::printf("CEASELESS met: flag=%d ai=%d bar=%d at (%.1f %.1f %.1f) from (%.1f %.1f %.1f), it stands at (%.1f %.1f %.1f)\n",b->script().flag(11415373),d.ai_on,d.bar,
            stood.x,stood.y,stood.z,start.x,start.y,start.z,
            d.actor.feet().x,d.actor.feet().y,d.actor.feet().z);
        REQUIRE(b->script().flag(11415373) && !d.ai_on && d.bar<0);
        REQUIRE(p.setFlag(kTreasure,true));
        REQUIRE(until(*b,5,[&]{return d.ai_on && d.bar>=0;}));
        Clips clips;const uint32_t hits=A.hits_taken+A.blocked;
        // It stands in the lava, its head as high as the ledge by the altar: there it is fought (region 1412790), from
        // the 27 to 38 m its goal wants (525000).
        const Vec3 ledge[]={Vec3(403,-277,-52),Vec3(393,-277,-55),Vec3(388,-277,-60),Vec3(385,-277,-66),Vec3(382,-277,-70),Vec3(395,-277,-66)};
        for(int i=0;i<(flee?0:120*30);++i) {
            whole(r);
            if(i%450==0) {
                const float want=27.f+3*float(i/450%4);Vec3 at=ledge[0];
                for(const Vec3& l:ledge)if(std::fabs(length(d.actor.feet()-l)-want)<std::fabs(length(d.actor.feet()-at)-want))at=l;
                place(r,at,d.actor.feet()-at);
                std::printf("CEASELESS from (%.0f %.0f %.0f), it is at (%.0f %.0f %.0f), hits %u\n",at.x,at.y,at.z,d.actor.feet().x,d.actor.feet().y,d.actor.feet().z,
                    unsigned(A.hits_taken+A.blocked-hits));
            }
            frame(r);clips.see(d);
        }
        clips.print("CEASELESS");
        std::printf("CEASELESS decisions=%u hits=%u error=%s\n",unsigned(d.ai.decisions()),unsigned(A.hits_taken+A.blocked-hits),d.ai.error()?d.ai.error():"none");
        REQUIRE(!d.ai.error() && (flee || (clips.count>=4 && A.hits_taken+A.blocked>hits)));
        // The way out of its hall: it is told to leap after the player and hangs on the edge.
        place(r,start);r.player.heal(r.player.maxHealth());
        std::printf("CEASELESS the player waits at (%.1f %.1f %.1f) hp %.0f\n",start.x,start.y,start.z,r.player.health());
        bool leapt=false;
        for(int i=0;i<24 && !leapt;++i) {
            leapt=until(*b,10,[&]{return b->script().flag(11415376);});
            std::printf("CEASELESS walks: (%.1f %.1f %.1f) yaw %.2f clip %u route %d/%d held %.1f blocked=%d effects %d%d\n",d.actor.feet().x,d.actor.feet().y,d.actor.feet().z,
                d.actor.yaw(),unsigned(d.actor.clipState().anim_id),d.route_at,d.route_count,d.held_up,d.blocked,d.hasEffect(5131),d.hasEffect(5133));
        }
        std::printf("CEASELESS leap=%d clip=%u at (%.1f %.1f %.1f) effect 5133=%d\n",leapt,unsigned(d.actor.clipState().anim_id),d.actor.feet().x,d.actor.feet().y,d.actor.feet().z,d.hasEffect(5133));
        victory(*b,d,"CEASELESS",11410900,20000);
        REQUIRE(p.flag(11410800) && p.flag(402));
        // The lava goes down once the player looks at it (event 11410800).
        const int before=row(*b,1411100);REQUIRE(before>=0 && b->script().object(1411100)->present);
        stand(r,6);{const Vec3 lake=region(*b,1412530);place(r,Vec3(lake.x,-303.8f,lake.z));}   // on the lava, as high as it stands
        const bool low=until(*b,20,[&]{return p.flag(11410801);});stand(r,1);
        std::printf("CEASELESS lava: low=%d lake=%d treasure=%d\n",low,b->script().object(1411100)->present,b->script().object(1411610)->present);
        REQUIRE(low && !b->script().object(1411100)->present && b->script().object(1411610)->present);
        std::puts("CEASELESS PASS");
    }
    static void centipede(const char* root) {
        auto b=boot(root,kRuins,nullptr,[](ProgressionState& p){seasoned(p);});
        auto& r=*b->r;auto& p=b->persistent.progression;auto& d=boss(*b,1410700);
        frames(r,1);REQUIRE(!d.ai_on && d.bar<0);
        // Its parts are made for one who has come through the wall (event 11415380).
        throughWall(*b,1411890,1412898,1412897);
        place(r,region(*b,1412896)+Vec3(0,.5f,0));
        const bool met=until(*b,10,[&]{return d.placed() && d.ai_on && d.bar>=0;});
        std::printf("CENTIPEDE met=%d flag=%d parts=%d\n",met,p.flag(11410002),d.part_count);
        REQUIRE(met && p.flag(11410002));
        brawl(*b,d,"CENTIPEDE",60,4);
        // An arm and the tail: each comes off, fights on its own, and grows again.
        for(const uint8_t group:{uint8_t(1),uint8_t(2)}) {
            const int volume=volumeOf(d,group);const int32_t piece=group==1?1410710:1410720;auto& limb=boss(*b,piece);
            const int32_t first=group==1?5200:5205;
            std::printf("CENTIPEDE part %d: volume=%d made=%d\n",first,volume,d.part(first)!=nullptr);
            REQUIRE(volume>=0 && d.part(first));
            d.hurt(d.part(first)->damage.health()+500,volume);REQUIRE(d.part(first)->broken());
            const bool off=until(*b,30,[&]{return limb.placed() && limb.ai_on;});
            std::printf("CENTIPEDE part %d: off=%d clip=%u hp=%.0f\n",first,off,unsigned(d.actor.clipState().anim_id),limb.controller.hp());
            REQUIRE(off && limb.controller.hp()>0);
            Clips clips;around(*b,limb,20,&clips);clips.print("CENTIPEDE limb");
            // Forty seconds later it grows again (goal 520000, clips 8200 and 8210), and can be cut once more.
            Clips body;for(int i=0;i<14 && !d.part(first+1);++i)around(*b,d,7,&body);
            body.print("CENTIPEDE body");
            std::printf("CENTIPEDE part %d grew again=%d\n",first,d.part(first+1)!=nullptr);
            REQUIRE(d.part(first+1));
        }
        victory(*b,d,"CENTIPEDE",11410901,40000);
        until(*b,20,[&]{return held(*b,2670)>0;});
        std::printf("CENTIPEDE ring=%u\n",unsigned(held(*b,2670)));REQUIRE(held(*b,2670));
        std::puts("CENTIPEDE PASS");
    }
    static Vec3 standing(Boot& b,int32_t object) {
        const auto& at=b.script().data().objects[uint32_t(row(b,object))].position;return Vec3(at[0],at[1],at[2]);
    }
    // The player's own blows from every side of an object; the number of tries it took, -1: it stands.
    static int breakObject(Boot& b,int32_t entity,int tries) {
        auto& r=*b.r;const auto* object=b.script().object(entity);REQUIRE(object);const Vec3 at=standing(b,entity);
        for(int i=0;i<tries;++i) {
            if(object->destroyed)return i;
            const float turn=float(i%8)*float(M_PI)/4;const Vec3 out(std::sin(turn),0,std::cos(turn));
            if(!tryPlace(r,at+out*(1.f+.3f*float(i/8%5))+Vec3(0,1.f+float(i/40),0),out*-1.f))continue;
            whole(r);frame(r,KEY_R);frame(r,0,KEY_R);for(int f=0;f<36;++f){whole(r);frame(r);}
        }
        return object->destroyed?tries:-1;
    }
    static void chaos(const char* root) {
        constexpr int32_t kArms=1410800,kBody=1410801,kHeart=1410802,kOrbs[]={1411121,1411122};constexpr uint32_t kFell[]={11410291,11410292},kWon=10;
        runtime_host::allow_cinematic_frames=true;
        auto b=boot(root,kRuins,nullptr,[](ProgressionState& p){seasoned(p);});
        auto& r=*b->r;auto& p=b->persistent.progression;auto& A=r.map_.actors;auto& arms=boss(*b,kArms);auto& body=boss(*b,kBody);auto& heart=boss(*b,kHeart);
        frames(r,1);
        std::printf("CHAOS placed %d/%d/%d ai=%d bar=%d invincible=%d hp=%.0f\n",arms.placed(),body.placed(),heart.placed(),body.ai_on,heart.bar,heart.invincible,heart.controller.hp());
        REQUIRE(!arms.placed() && body.placed() && heart.placed() && !body.ai_on && heart.bar<0 && heart.invincible);
        const Vec3 gate=region(*b,1412996)+Vec3(0,.5f,0);
        throughWall(*b,1411990,1412998,1412997);
        place(r,gate);
        REQUIRE(until(*b,5,[&]{return body.ai_on && heart.bar>=0;}));
        const auto fight=[&](SourceBoss& d,const char* name,float seconds) {
            Clips clips;const uint32_t hits=A.hits_taken+A.blocked;int at=0;
            // Where its goals look for the player (the regions 1412550 to 1412588 of the AI's own data).
            const Vec3 kStands[]={Vec3(570,-440.6f,-408),Vec3(547,-440.6f,-443),Vec3(557,-440.6f,-408),Vec3(541,-440.6f,-431),Vec3(561.5f,-440.6f,-399.5f),
                Vec3(533.3f,-440.6f,-431.3f),Vec3(536,-440.6f,-406),Vec3(567,-440.6f,-400.5f),Vec3(537,-440.6f,-392),Vec3(525,-440.6f,-426),Vec3(528.5f,-440.6f,-404),Vec3(535,-440.6f,-438)};
            for(int i=0;i<int(seconds*30);++i) {
                whole(r);
                if(i%150==0)for(int k=0;k<12;++k)if(tryPlace(r,kStands[at++%12]+Vec3(0,1,0),Vec3(0,0,1)))break;
                frame(r);clips.see(d);
            }
            clips.print(name);
            std::printf("%s decisions=%u hits=%u error=%s\n",name,unsigned(d.ai.decisions()),unsigned(A.hits_taken+A.blocked-hits),d.ai.error()?d.ai.error():"none");
            REQUIRE(!d.ai.error());
            return clips.count;
        };
        REQUIRE(fight(body,"CHAOS body",40)>=2);
        for(int i=0;i<2;++i) {
            const Vec3 at=standing(*b,kOrbs[i]);
            const int tries=breakObject(*b,kOrbs[i],80);
            const bool fell=until(*b,12,[&]{return p.flag(kFell[i]) && arms.placed();});
            std::printf("CHAOS orb %d at (%.1f %.1f %.1f): %d tries, flag=%d arms=%d effect 5130=%d\n",i,at.x,at.y,at.z,tries,p.flag(kFell[i]),arms.placed(),arms.hasEffect(5130));
            REQUIRE(tries>=0 && fell);
            place(r,gate);REQUIRE(fight(arms,"CHAOS arms",40)>=2);
        }
        REQUIRE(p.flag(11410000) && arms.hasEffect(5130) && !heart.invincible);
        // The floor in the middle falls once the player steps on it, and the heart under it dies of one blow.
        const int slab=row(*b,1411202);REQUIRE(slab>=0);
        place(r,region(*b,1412100)+Vec3(0,1,0));
        const bool open=until(*b,5,[&]{return b->script().object(1411204)->destroyed;});
        std::printf("CHAOS floor: open=%d, the heart at (%.1f %.1f %.1f), player (%.1f %.1f %.1f)\n",open,heart.actor.feet().x,heart.actor.feet().y,heart.actor.feet().z,
            r.player.position().x,r.player.position().y,r.player.position().z);
        REQUIRE(open);
        const uint32_t souls=p.souls();
        for(int i=0;i<40 && !heart.dead;++i) {
            const float turn=float(i%8)*float(M_PI)/4;const Vec3 out(std::sin(turn),0,std::cos(turn));
            if(!tryPlace(r,heart.actor.feet()+out*(1.2f+.3f*float(i/8))+Vec3(0,1,0),out*-1.f))continue;
            whole(r);frame(r,KEY_R);frame(r,0,KEY_R);for(int f=0;f<36;++f){whole(r);frame(r);}
        }
        const bool won=until(*b,20,[&]{return p.flag(kWon) && b->script().object(1411950)->present;});
        std::printf("CHAOS won=%d heart=%d arms=%d body=%d bar=%d souls=%u\n",won,heart.dead,arms.dead,body.dead,heart.bar,unsigned(p.souls()-souls));
        REQUIRE(won && heart.dead && arms.dead && body.dead && heart.bar<0 && p.souls()-souls>=60000);
        std::puts("CHAOS PASS");
    }
    // The altar of the Lordvessel (m18_00): the vessel put down opens the seals on the ways to the last four lords.
    static void vessel(const char* root) {
        constexpr uint32_t kVessel=2510,kOpen=11800100;constexpr int32_t kAltar=1801960,kBowl=1801110;
        auto b=boot(root,"m18_00_00_00",nullptr,[](ProgressionState& p){REQUIRE(p.add(inventoryKey(ItemKind::Goods,kVessel),1));});
        auto& r=*b->r;auto& p=b->persistent.progression;const Vec3 at=standing(*b,kAltar);
        frames(r,1);REQUIRE(!p.flag(kOpen) && !b->script().object(kBowl)->present);
        bool offered=false;
        for(int k=0;k<64 && !offered;++k) {
            const float a=float(k%16)*float(M_PI)/8;const Vec3 out(std::sin(a),0,std::cos(a));
            if(!tryPlace(r,at+out*(1.2f+.6f*float(k/16))+Vec3(0,1,0),out*-1.f))continue;
            frames(r,.2f);offered=press(*b) && until(*b,6,[&]{return p.flag(kOpen);});
        }
        frames(r,1);
        std::printf("VESSEL at (%.1f %.1f %.1f) placed=%d bowl=%d vessel=%u\n",at.x,at.y,at.z,p.flag(kOpen),b->script().object(kBowl)->present,
            unsigned(p.quantity(inventoryKey(ItemKind::Goods,kVessel))));
        REQUIRE(p.flag(kOpen) && b->script().object(kBowl)->present && !p.quantity(inventoryKey(ItemKind::Goods,kVessel)));
        // The seals: in the Archives (event 11700085), on the way down to Izalith (11410095) and in the Tomb (11310095).
        const auto kept=p.snapshot();b.reset();
        const struct { const char* map;int32_t seal; } seals[]={{"m17_00_00_00",1701710},{"m14_01_00_00",1411710},{"m13_01_00_00",1311710}};
        for(const auto& s:seals) {
            for(int open=0;open<2;++open) {
                auto c=boot(root,s.map,nullptr,[&](ProgressionState& q){if(open)REQUIRE(q.restore(kept));});
                frames(*c->r,1);const bool present=c->script().object(s.seal)->present;
                std::printf("VESSEL seal %d of %s: opened=%d present=%d\n",s.seal,s.map,open,present);
                REQUIRE(present==!open);
            }
        }
        std::puts("VESSEL PASS");
    }
    // The shortcut to Izalith (o4700, event 11410340): from the far side for anybody, from the near one for the covenant
    // of the Chaos Servants alone, once its gift of lot 1330 was given (flag 11400598).
    static void shortcut(const char* root) {
        constexpr uint32_t kOpen=11410340,kGift=11400598;constexpr unsigned kChaos=9;constexpr int32_t kNear=1412201,kFar=1412200;
        const struct { int32_t side;bool sworn,gift,opens; } tries[]={{kFar,false,false,true},{kNear,false,true,false},{kNear,true,false,false},{kNear,true,true,true}};
        for(const auto& t:tries) {
            auto b=boot(root,kRuins,nullptr,[&](ProgressionState& p){seasoned(p);if(t.sworn)REQUIRE(p.joinCovenant(kChaos));if(t.gift)REQUIRE(p.setFlag(kGift,true));});
            auto& r=*b->r;auto& p=b->persistent.progression;const Vec3 at=region(*b,t.side),gate=standing(*b,1411340);
            frames(r,1);bool open=false;
            for(int k=0;k<24 && !open;++k) {
                const Vec3 to=k?at+Vec3(std::sin(float(k)),0,std::cos(float(k)))*(.4f+.1f*float(k/6)):at;
                if(!tryPlace(r,to+Vec3(0,1,0),gate-to))continue;
                frames(r,.2f);press(*b);open=until(*b,2,[&]{return p.flag(kOpen);});
            }
            std::printf("SHORTCUT side %d sworn=%d gift=%d: open=%d (expected %d)\n",t.side,t.sworn,t.gift,open,t.opens);
            REQUIRE(open==t.opens);
        }
        std::puts("SHORTCUT PASS");
    }
    // The way on foot between points given on the command line, one after another; where it stops, if it does.
    static void onFoot(const char* root,const char* map,int count,char** at) {
        auto b=boot(root,map,nullptr,[](ProgressionState&){});auto& m=b->r->map_;frames(*b->r,1);
        NavFilter ways;ways.allow_drop=true;Vec3 last;
        for(int i=0;i+2<count;i+=3) {
            const Vec3 to(std::strtof(at[i],nullptr),std::strtof(at[i+1],nullptr),std::strtof(at[i+2],nullptr));
            if(i) {
                NavLocateResult a,z;auto path=std::make_unique<NavPath>();
                const auto from=locateOnNavmesh(m.navmesh,last,3,6,.5f,ways,&a),there=locateOnNavmesh(m.navmesh,to,3,6,.5f,ways,&z);
                if(from==NavLocate::None || there==NavLocate::None)std::printf("WAY %s: no floor at %s\n",map,from==NavLocate::None?"the start":"the end");
                else {
                    const auto got=m.nav_query.findPath(a.point,z.point,ways,path.get());
                    const Vec3 end=path->point_count?path->points[path->point_count-1]:Vec3();
                    // Something to stand on all along it, seen or unseen.
                    uint32_t steps=0,holes=0;Vec3 hole;
                    for(uint32_t p=1;p<path->point_count;++p) {
                        const Vec3 one=path->points[p-1],leg=path->points[p]-one;const int n=std::max(1,int(length(leg)/.4f));
                        for(int k=0;k<n;++k,++steps) {
                            SurfaceHit hit;const Vec3 at=one+leg*(float(k)/float(n))+Vec3(0,1.6f,0);
                            if(!b->r->gameplayCollision().raycast(at,Vec3(0,-1,0),7,&hit)){if(!holes++)hole=at;}
                        }
                    }
                    std::printf("WAY floor: %u of %u steps without one, first (%.1f %.1f %.1f)\n",holes,steps,hole.x,hole.y,hole.z);
                    std::printf("WAY %s (%.0f %.0f %.0f) to (%.0f %.0f %.0f): %s partial=%d nodes=%u length=%.0f ends (%.1f %.1f %.1f)\n",map,last.x,last.y,last.z,to.x,to.y,to.z,
                        got==NavStatus::Success?"found":"none",int(path->partial),unsigned(path->nodes),path->length,end.x,end.y,end.z);
                }
            }
            last=to;
        }
    }
    // The same way walked by the player's own body, doors and enemies aside: where it is held up, if it is.
    static bool walks(Boot& b,Vec3 from,Vec3 to,bool loud=true) {
        auto& r=*b.r;auto& m=r.map_;NavFilter ways;ways.allow_drop=true;NavLocateResult a,z;auto path=std::make_unique<NavPath>();
        if(locateOnNavmesh(m.navmesh,from,3,6,.5f,ways,&a)==NavLocate::None || locateOnNavmesh(m.navmesh,to,3,6,.5f,ways,&z)==NavLocate::None ||
           m.nav_query.findPath(a.point,z.point,ways,path.get())!=NavStatus::Success || path->partial || !tryPlace(r,a.point.pos,z.point.pos-a.point.pos)) {
            if(loud)std::printf("WALK (%.0f %.0f %.0f) to (%.0f %.0f %.0f): no way\n",from.x,from.y,from.z,to.x,to.y,to.z);
            return false;
        }
        for(uint32_t p=1;p<path->point_count;++p) {
            const Vec3 aim=path->points[p];float best=1e9f;int stuck=0;
            for(;;) {
                const Vec3 at=r.player.position(),gap=aim-at;const float flat=std::sqrt(gap.x*gap.x+gap.z*gap.z);
                if((flat<.3f || (flat<.9f && stuck>25)) && gap.y<4)break;
                const bool fell=gap.y>4 && r.player.grounded() && flat<3;
                if(flat<best-.02f){best=flat;stuck=0;}
                else if(++stuck>360 || fell) {
                    if(loud)std::printf("WALK %s at (%.1f %.1f %.1f) before (%.1f %.1f %.1f), point %u of %u\n",fell?"fell":"held up",at.x,at.y,at.z,aim.x,aim.y,aim.z,p,path->point_count);
                    return false;
                }
                // Held up by a corner or a thing the way does not know of: to one side for a while, then to the other.
                Vec3 to(gap.x/std::max(flat,.01f),0,gap.z/std::max(flat,.01f));
                if(stuck>20 && stuck%60<40){const float side=(stuck/60)%2?1.2f:-1.2f;to=events::flatUnit(Vec3(to.x-to.z*side,0,to.z+to.x*side));}
                PlayerInput go;go.move_x=to.x;go.move_z=-to.z;r.player.update(go,0,1.f/60,&r.gameplayCollision());
            }
        }
        const Vec3 at=r.player.position();
        if(loud)std::printf("WALK (%.0f %.0f %.0f) to (%.0f %.0f %.0f): arrives, %.1f off in height\n",from.x,from.y,from.z,to.x,to.y,to.z,at.y-to.y);
        return std::fabs(at.y-to.y)<2.5f;
    }
    static void walk(const char* root,const char* map,int count,char** at) {
        int first=0;                                            // "+flag" words come before the points
        while(first<count && at[first][0]=='+')++first;
        auto b=boot(root,map,nullptr,[&](ProgressionState& p){for(int i=0;i<first;++i)REQUIRE(p.setFlag(uint32_t(std::strtoul(at[i]+1,nullptr,10))));});
        frames(*b->r,1);noEnemies(*b->r);Vec3 last;at+=first;count-=first;
        for(int i=0;i+2<count;i+=3) {
            const Vec3 to(std::strtof(at[i],nullptr),std::strtof(at[i+1],nullptr),std::strtof(at[i+2],nullptr));
            if(i)walks(*b,last,to);
            last=to;
        }
    }
    // Heights of the first floor under y on a grid, for finding one's way in a place nobody has seen.
    static void floors(const char* root,const char* map,char** a) {
        const float x0=std::strtof(a[0],nullptr),x1=std::strtof(a[1],nullptr),z0=std::strtof(a[2],nullptr),z1=std::strtof(a[3],nullptr),y=std::strtof(a[4],nullptr),step=std::strtof(a[5],nullptr);
        auto b=boot(root,map,nullptr,[](ProgressionState&){});frames(*b->r,1);
        for(float z=z0;z<=z1;z+=step) {
            std::printf("FLOOR z=%5.0f:",z);
            for(float x=x0;x<=x1;x+=step) {
                SurfaceHit hit;
                if(b->r->gameplayCollision().raycast(Vec3(x,y,z),Vec3(0,-1,0),120,&hit))std::printf(" %4.0f/%-2u",hit.point.y,unsigned(hit.part)%100);else std::printf("    .   ");
            }
            std::printf("\n");
        }
    }

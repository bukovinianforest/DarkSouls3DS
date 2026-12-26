    // Seath in the Archives (nobody can win there), the prison his victim wakes up in, and Seath in the crystal cave.
    static void seath(const char* root) {
        constexpr const char* kArchives="m17_00_00_00";
        constexpr int32_t kFirst=1700700,kSecond=1700800,kTail=1700801,kCrystal=1701800;constexpr uint32_t kWon=14;
        runtime_host::allow_cinematic_frames=true;
        {
            auto b=boot(root,kArchives,nullptr,[](ProgressionState& p){seasoned(p);});
            auto& r=*b->r;auto& A=r.map_.actors;auto& d=boss(*b,kFirst);
            frames(r,1);
            std::printf("SEATH 1 before: placed=%d ai=%d bar=%d immortal=%d hp=%.0f\n",d.placed(),d.ai_on,d.bar,d.immortal,d.controller.maxHp());
            REQUIRE(d.placed() && !d.ai_on && d.bar<0 && d.immortal);
            place(r,region(*b,1702896)+Vec3(0,.5f,0),d.actor.feet()-region(*b,1702896));
            REQUIRE(until(*b,5,[&]{return d.ai_on && d.bar>=0;}));
            const uint32_t hits=A.hits_taken+A.blocked;Clips clips;around(*b,d,60,&clips);clips.print("SEATH 1");
            std::printf("SEATH 1 decisions=%u hits=%u error=%s\n",unsigned(d.ai.decisions()),unsigned(A.hits_taken+A.blocked-hits),d.ai.error()?d.ai.error():"none");
            REQUIRE(!d.ai.error() && clips.count>=4 && A.hits_taken+A.blocked>hits);
            REQUIRE(!d.hurt(1e6f,-1) && d.controller.hp()>=1 && !d.dead);     // whatever is done to it
            // Its victim wakes up in the prison (events 11705100 and SetRespawnPoint).
            r.player.drainHealth(1e6f);
            for(int i=0;i<30*4 && r.active_respawn_entity!=1702900;++i)frame(r);
            const Vec3 bed=r.active_respawn_position;
            std::printf("SEATH 1 respawn point %u at (%.1f %.1f %.1f)\n",unsigned(r.active_respawn_entity),bed.x,bed.y,bed.z);
            REQUIRE(r.active_respawn_entity==1702900);
        }
        {
            // The cave. The scene of the first meeting carries the player over; the crystal keeps him from harm.
            auto b=boot(root,kArchives,nullptr,[](ProgressionState& p){seasoned(p);});
            auto& r=*b->r;auto& A=r.map_.actors;auto& p=b->persistent.progression;auto& d=boss(*b,kSecond);auto& tail=boss(*b,kTail);
            frames(r,1);
            REQUIRE(!d.placed() && !tail.placed() && d.bar<0);
            place(r,region(*b,1702999)+Vec3(0,.5f,0));
            const Vec3 arena=region(*b,1702801);
            const bool met=until(*b,10,[&]{return d.placed() && d.ai_on && d.bar>=0 && length(r.player.position()-arena)<3;});
            const Vec3 at=r.player.position();
            std::printf("SEATH 2 met=%d placed=%d ai=%d bar=%d flag=%d player (%.1f %.1f %.1f), scene ends at (%.1f %.1f %.1f)\n",met,d.placed(),d.ai_on,d.bar,
                p.flag(11700000),at.x,at.y,at.z,arena.x,arena.y,arena.z);
            REQUIRE(met && p.flag(11700000) && d.immortal);
            Clips clips;const uint32_t hits=A.hits_taken+A.blocked;around(*b,d,90,&clips);clips.print("SEATH 2");
            std::printf("SEATH 2 decisions=%u hits=%u error=%s\n",unsigned(d.ai.decisions()),unsigned(A.hits_taken+A.blocked-hits),d.ai.error()?d.ai.error():"none");
            REQUIRE(!d.ai.error() && clips.count>=5 && A.hits_taken+A.blocked>hits);
            REQUIRE(!d.hurt(1e6f,-1) && d.controller.hp()>=1);
            // The crystal: the player's own blows from beside it.
            const auto* crystal=b->script().object(kCrystal);REQUIRE(crystal && !crystal->destroyed);
            const auto& stands=b->script().data().objects[uint32_t(row(*b,kCrystal))].position;const Vec3 stone(stands[0],stands[1],stands[2]);
            int swings=0;
            for(;swings<24 && !crystal->destroyed;++swings) {
                const float turn=float(swings%8)*float(M_PI)/4;const Vec3 out(std::sin(turn),0,std::cos(turn));
                if(!tryPlace(r,stone+out*(1.f+.25f*float(swings/8))+Vec3(0,1,0),out*-1.f))continue;
                whole(r);frame(r,KEY_R);frame(r,0,KEY_R);frames(r,1.2f);
            }
            std::printf("SEATH 2 crystal at (%.1f %.1f %.1f) destroyed=%d after %d tries\n",stone.x,stone.y,stone.z,crystal->destroyed,swings);
            REQUIRE(crystal->destroyed);
            const bool mortal=until(*b,20,[&]{return !d.immortal;});
            std::printf("SEATH 2 mortal=%d clip=%u hp=%.0f\n",mortal,unsigned(d.actor.clipState().anim_id),d.controller.hp());
            REQUIRE(mortal && !d.hasEffect(5440));
            // Whole again after the clip; then the tail, with its sword, and the end.
            whole(r);d.controller.heal(1e6f);
            const auto* part=d.part(5290);const int volume=volumeOf(d,1);
            std::printf("SEATH 2 part=%d volume=%d health=%.0f\n",part!=nullptr,volume,part?part->damage.health():0.f);
            REQUIRE(part && volume>=0 && !held(*b,52910000));
            d.hurt(part->damage.health()+200,volume);REQUIRE(part->broken());
            const bool cut=until(*b,30,[&]{return tail.placed();});stand(r,1);
            std::printf("SEATH 2 tail=%d clip=%u hp=%.0f\n",cut,unsigned(tail.actor.clipState().anim_id),d.controller.hp());
            REQUIRE(cut && held(*b,52910000)==1);
            around(*b,d,20,nullptr);
            victory(*b,d,"SEATH 2",kWon,60000);
            const bool fire=until(*b,5,[&]{return b->script().object(1701950)->present;});
            REQUIRE(fire);
        }
        std::puts("SEATH PASS");
    }
    // Out of the prison: its keeper sleeps in reach behind the bars and has the key of the cell; outside the alarm goes off.
    static void prison(const char* root) {
        constexpr int32_t kKeeper=1700100,kCell=1701500,kGate=1701300;constexpr uint32_t kKeyTaken=51700990;
        const uint32_t cell=inventoryKey(ItemKind::Goods,2004),gate=inventoryKey(ItemKind::Goods,2005);
        const Vec3 bed(377.4f,269.8f,-553.6f);           // where Seath's victim wakes up (checked by seath())
        runtime_host::allow_cinematic_frames=true;
        auto b=boot(root,"m17_00_00_00",nullptr,[](ProgressionState& p){seasoned(p);});
        auto& r=*b->r;auto& p=b->persistent.progression;
        place(r,bed);frames(r,1);
        std::printf("PRISON keeper %.1f m from the bed, asleep=%d\n",length(feet(*b,kKeeper)-bed),!actor(*b,kKeeper).can_attack);
        const auto turnKey=[&](int32_t door,Vec3 inside,const char* name) {
            const Vec3 at=standing(*b,door);bool on=false;
            for(int k=0;k<48 && !on;++k) {
                const float a=float(k%16)*float(M_PI)/8;const Vec3 out(std::sin(a),0,std::cos(a));
                if(dot(out,inside-at)<=0 || !tryPlace(r,at+out*(.8f+.4f*float(k/16))+Vec3(0,.3f,0),out*-1.f))continue;
                frames(r,.2f);on=press(*b);
            }
            std::printf("PRISON %s: offered=%d\n",name,on);
            return on;
        };
        const int part=b->script().object(kCell)->part;
        REQUIRE(blocks(*b,part));
        // From inside the cell, through the bars.
        auto& keeper=actor(*b,kKeeper);
        for(int k=0;k<40 && !keeper.dead;++k) {
            const Vec3 to=feet(*b,kKeeper);const float a=float(k%8-4)*.12f;Vec3 way=events::flatUnit(bed-to);
            way=Vec3(way.x*std::cos(a)-way.z*std::sin(a),0,way.x*std::sin(a)+way.z*std::cos(a));
            if(!tryPlace(r,to+way*(1.4f+.2f*float(k/8))+Vec3(0,.4f,0),way*-1.f))continue;
            whole(r);frame(r,KEY_R);frame(r,0,KEY_R);frames(r,1.2f);
        }
        REQUIRE(keeper.dead);
        until(*b,20,[&]{return p.quantity(cell)>0;});
        if(!p.quantity(cell)) {   // it lies on the ground
            for(int k=0;k<8 && !p.quantity(cell);++k) {
                const float a=float(k)*float(M_PI)/4;
                if(tryPlace(r,feet(*b,kKeeper)+Vec3(std::sin(a),.4f,std::cos(a)),Vec3(0,0,1))){frames(r,.3f);press(*b);frames(r,2);}
            }
        }
        std::printf("PRISON key=%u flag=%d\n",unsigned(p.quantity(cell)),b->script().flag(kKeyTaken));
        REQUIRE(p.quantity(cell) && b->script().flag(kKeyTaken));
        REQUIRE(turnKey(kCell,bed,"cell"));
        for(int i=0;i<30*9;++i){whole(r);frame(r);if(i>60)press(*b);}
        std::printf("PRISON cell open=%d\n",!blocks(*b,part));
        REQUIRE(!blocks(*b,part));
        // Down in the tower the alarm rings and lets the basilisks' warden go.
        const Vec3 yard=region(*b,1702100);bool below=false;
        for(int k=0;k<16*8*4 && !below;++k) {
            const float a=float(k%16)*float(M_PI)/8,off=float(k/16%8)*3.5f;
            below=tryPlace(r,yard+Vec3(std::sin(a)*off,.5f+float(k/128)*4,std::cos(a)*off),Vec3(0,0,1));
            if(below){frames(r,.5f);below=r.player.position().y>yard.y && r.player.health()>0;}
        }
        std::printf("PRISON yard=%d at (%.1f %.1f %.1f)\n",below,r.player.position().x,r.player.position().y,r.player.position().z);
        const bool alarm=below && until(*b,20,[&]{return b->script().flag(11700002) && b->script().flag(61700105);});
        std::printf("PRISON alarm=%d\n",alarm);REQUIRE(alarm);
        REQUIRE(p.add(gate,1));frames(r,8);
        const int wall=b->script().object(kGate)->part;const bool shut=blocks(*b,wall);
        REQUIRE(shut);
        const Vec3 at=standing(*b,kGate);bool out=false;
        for(int side=0;side<2 && !out;++side)out=turnKey(kGate,at+Vec3(side?-1.f:1.f,0,side?1.f:-1.f),"gate");
        const bool open=out && until(*b,12,[&]{return b->script().flag(11700140);});frames(r,6);
        std::printf("PRISON gate open=%d blocks=%d\n",open,blocks(*b,wall));
        REQUIRE(open && !blocks(*b,wall));
        std::puts("PRISON PASS");
    }
    // Everywhere one can walk to from a place without a jump: floors half a metre apart that differ by a step at most, with
    // nothing between them at the height of the chest.
    static std::set<std::tuple<int,int,int>> walkable(Boot& b,const Vec3& from,size_t limit=60000) {
        std::set<std::tuple<int,int,int>> seen;std::vector<Vec3> open{from};
        const auto key=[](const Vec3& p){return std::make_tuple(int(std::lround(p.x*2)),int(std::lround(p.z*2)),int(std::floor(p.y/1.5f)));};
        seen.insert(key(from));
        while(!open.empty() && seen.size()<limit) {
            const Vec3 at=open.back();open.pop_back();
            for(int k=0;k<4;++k) {
                const Vec3 to=at+Vec3(k==0?.5f:k==1?-.5f:0,0,k==2?.5f:k==3?-.5f:0);
                const float y=floorUnder(b,to+Vec3(0,.7f,0),1.4f);SurfaceHit hit;
                if(y<-1e8f || b.r->gameplayCollision().raycast(at+Vec3(0,1,0),(to-at)*2.f,.5f,&hit))continue;
                const Vec3 next(to.x,y,to.z);if(seen.insert(key(next)).second)open.push_back(next);
            }
        }
        return seen;
    }
    static bool near(const std::set<std::tuple<int,int,int>>& all,const Vec3& p) {
        for(const auto& [x,z,y]:all)if(std::hypot(x*.5f-p.x,z*.5f-p.z)<1.5f && std::fabs(y*1.5f+.75f-p.y)<2)return true;
        return false;
    }
    // The turning stairs of the great hall (events 11705150 and 11700200): each of the two has a lever that turns both, and
    // the way from the prison's door down to the hall's bonfire leads over them in one of the two positions.
    static void stairs(const char* root) {
        constexpr uint32_t kTurned=11700205;constexpr int32_t kStairs[2]={1701200,1701210};
        const struct { int32_t before,after; } floors[2]={{1703200,1703201},{1703210,1703211}};
        const struct { const char* name;Vec3 at; } places[]={{"hall",Vec3(286,277.5f,-520)},{"hall's bonfire",Vec3(350,277.6f,-591)},
            {"prison's door",Vec3(360.3f,292.7f,-581.7f)},{"prison's bonfire",Vec3(378.4f,269.8f,-549.7f)},{"lift",Vec3(303,277.5f,-543)}};
        runtime_host::allow_cinematic_frames=true;
        for(int which=0;which<2;++which) {
            auto b=boot(root,"m17_00_00_00",nullptr,[](ProgressionState& p){seasoned(p);});
            auto& r=*b->r;auto& m=r.map_;const auto& d=b->script().data();frames(r,1);noEnemies(r);
            // A map collision the script turns on and off: 1 on, 0 off, -1 not on this map.
            const auto on=[&](int32_t entity) {
                int found=-1;const auto& coll=*m.world.data();
                for(const auto& row:d.switches)for(uint32_t k=0;row.entity==entity && k<coll.part_count;++k)
                    if(!std::strncmp(coll.parts[k].name,row.part,sizeof(row.part)))found=blocks(*b,int(k));
                return found;
            };
            for(int turn=0;turn<=2;++turn) {
                if(turn) {
                    int object=-1;for(uint32_t i=0;i<d.objects.count;++i)if(d.objects[i].entity==kStairs[which])object=int(i);
                    REQUIRE(object>=0);const auto* at=d.dummy(d.objects[uint32_t(object)],192);REQUIRE(at);
                    const bool was=b->script().flag(kTurned);bool offered=false;
                    for(int k=0;k<32 && !offered;++k) {
                        Vec3 where,look;b->script().posedPoint(uint32_t(object),*at,&where,&look);look=events::flatUnit(look);
                        const Vec3 spot=where+look*(.3f*float(k/2%8));const float y=floorUnder(*b,spot+Vec3(0,.6f,0),3);
                        if(y<-1e8f || !tryPlace(r,Vec3(spot.x,y,spot.z),look*(k%2?1.f:-1.f)))continue;
                        frames(r,.5f);offered=press(*b);
                    }
                    std::printf("STAIRS %d turn %d: offered=%d\n",kStairs[which],turn,offered);
                    float air=0,low=1e9f;const bool done=offered && until(*b,20,[&]{
                        air+=!r.player.grounded();low=std::fmin(low,r.player.position().y);return b->script().flag(kTurned)!=was;});
                    std::printf("STAIRS %d turn %d: done=%d in the air %.0f frames, lowest %.1f, at (%.1f %.1f %.1f) hp=%.0f\n",kStairs[which],turn,done,air,low,
                        r.player.position().x,r.player.position().y,r.player.position().z,r.player.health());
                    REQUIRE(done);
                    frames(r,3);
                    REQUIRE(r.player.health()>0 && r.player.grounded());
                }
                const bool turned=b->script().flag(kTurned);
                std::printf("STAIRS %d turn %d: turned=%d player y=%.1f floors",kStairs[which],turn,turned,r.player.position().y);
                for(const auto& f:floors) {
                    std::printf(" %d/%d",on(f.before),on(f.after));
                    REQUIRE(on(f.before)==!turned && on(f.after)==turned);
                }
                std::printf("\n");
                if(turn) {
                    const auto all=walkable(*b,r.player.position());
                    float lo=1e9f,hi=-1e9f;for(const auto& [x,z,y]:all){lo=std::fmin(lo,y*1.5f);hi=std::fmax(hi,y*1.5f+1.5f);}
                    std::printf("STAIRS %d turn %d: %zu places in reach, height %.0f..%.0f:",kStairs[which],turn,all.size(),lo,hi);
                    for(const auto& p:places)std::printf(" %s=%d",p.name,near(all,p.at));
                    std::printf("\n");
                    // One of the two joins the gallery of the prison's door and the hall's bonfire, whichever way they stand.
                    REQUIRE(near(all,places[1].at)==(turned==(which==1)) && near(all,places[2].at)==(turned==(which==1)));
                }
            }
        }
        std::puts("STAIRS PASS");
    }

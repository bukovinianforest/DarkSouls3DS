    // Oolacile (m12_01): the four fights of the script, from the wall of fog to what is left after them.
    static constexpr const char* kOolacile="m12_01_00_00";
    static void guardian(const char* root) {
        constexpr int32_t kFight=1210800,kTail=1210810,kFog=1211790;constexpr uint32_t kWon=11210000;
        auto b=boot(root,kOolacile,nullptr,[](ProgressionState& p){seasoned(p);});auto& r=*b->r;auto& d=boss(*b,kFight);auto& tail=boss(*b,kTail);
        frames(r,1);REQUIRE(!d.ai_on && d.bar<0 && !tail.placed());
        throughWall(*b,kFog,1212888,1212887);
        place(r,region(*b,1212886)+Vec3(0,1,0));
        REQUIRE(until(*b,8,[&]{return d.placed() && d.ai_on && d.bar>=0 && r.map_.script_music==1213800;}));
        comes(*b,d,"GUARDIAN",40);brawl(*b,d,"GUARDIAN",60,6);
        const auto* part=d.part(3471);const int volume=volumeOf(d,1);
        std::printf("GUARDIAN part=%d volume=%d health=%.0f\n",part!=nullptr,volume,part?part->damage.health():0.f);
        REQUIRE(part && volume>=0 && !held(*b,34720000));
        whole(r);d.controller.heal(1e6f);d.hurt(part->damage.health()+200,volume);REQUIRE(part->broken());
        REQUIRE(until(*b,20,[&]{return tail.placed();}));stand(r,1);REQUIRE(held(*b,34720000)==1);
        around(*b,d,20,nullptr);
        victory(*b,d,"GUARDIAN",kWon,30000);
        REQUIRE(until(*b,5,[&]{return !blocks(*b,b->script().object(kFog)->part) && !r.map_.script_music;}));
        std::puts("GUARDIAN PASS");
    }
    static void artorias(const char* root) {
        constexpr int32_t kFight=1210820,kFog=1211890;constexpr uint32_t kWon=11210001;
        const auto ready=[](ProgressionState& p){seasoned(p);REQUIRE(p.setFlag(11210000));};
        runtime_host::allow_cinematic_frames=true;
        auto b=boot(root,kOolacile,nullptr,ready);auto& r=*b->r;auto& d=boss(*b,kFight);
        frames(r,1);REQUIRE(!d.placed() && !d.ai_on && d.bar<0);
        throughWall(*b,kFog,1212898,1212897);
        place(r,region(*b,1212896)+Vec3(0,1,0));
        REQUIRE(until(*b,8,[&]{return d.placed() && d.ai_on && d.bar>=0 && r.map_.script_music==1213801;}));
        comes(*b,d,"ARTORIAS",40);brawl(*b,d,"ARTORIAS",90,8);
        victory(*b,d,"ARTORIAS",kWon,50000);
        REQUIRE(until(*b,5,[&]{return !blocks(*b,b->script().object(kFog)->part) && !r.map_.script_music;}));
        // The two lesser guardians stand in the sanctuary from now on.
        REQUIRE(until(*b,25,[&]{return boss(*b,1210801).placed() && boss(*b,1210802).placed();}));
        std::puts("ARTORIAS PASS");
    }
    static void manus(const char* root) {
        constexpr int32_t kFight=1210840,kFog=1211990,kFire=1211950;constexpr uint32_t kWon=11210002;
        const auto ready=[](ProgressionState& p){seasoned(p);for(uint32_t f:{11210000u,11210001u})REQUIRE(p.setFlag(f));};
        runtime_host::allow_cinematic_frames=true;
        auto b=boot(root,kOolacile,nullptr,ready);auto& r=*b->r;auto& p=b->persistent.progression;auto& d=boss(*b,kFight);
        frames(r,1);REQUIRE(!d.ai_on && d.bar<0 && !b->script().object(kFire)->present);
        // Behind the fog a hand takes the player down (event 11215027).
        const Vec3 from=region(*b,1212998);REQUIRE(tryPlace(r,from+Vec3(0,1,0),region(*b,1212997)-from) && press(*b));
        const Vec3 landing=region(*b,1212022);
        const bool met=until(*b,12,[&]{return d.placed() && d.ai_on && d.bar>=0 && r.map_.script_music==1213802;});
        const Vec3 at=r.player.position();
        std::printf("MANUS met=%d placed=%d ai=%d bar=%d player (%.1f %.1f %.1f), carried to (%.1f %.1f %.1f)\n",met,d.placed(),d.ai_on,d.bar,at.x,at.y,at.z,landing.x,landing.y,landing.z);
        REQUIRE(met && length(at-landing)<3);
        comes(*b,d,"MANUS",40);brawl(*b,d,"MANUS",90,8);
        victory(*b,d,"MANUS",kWon,60000);
        REQUIRE(p.flag(17) && until(*b,10,[&]{return b->script().object(kFire)->present && !r.map_.script_music;}));
        std::puts("MANUS PASS");
    }
    static void kalameet(const char* root) {
        constexpr int32_t kFight=1210401,kTail=1210410,kFlies=1210402,kFog=1211690;constexpr uint32_t kWon=11210004;
        const auto ready=[](ProgressionState& p){seasoned(p);for(uint32_t f:{11210000u,11210001u,1821u,11210592u})REQUIRE(p.setFlag(f));};
        runtime_host::allow_cinematic_frames=true;
        auto b=boot(root,kOolacile,nullptr,ready);auto& r=*b->r;auto& p=b->persistent.progression;auto& d=boss(*b,kFight);auto& tail=boss(*b,kTail);
        REQUIRE(until(*b,3,[&]{return p.flag(11210539);}));
        REQUIRE(!d.ai_on && d.bar<0 && !boss(*b,kFlies).placed());
        throughWall(*b,kFog,1212908,1212907);
        place(r,region(*b,1212909)+Vec3(0,1,0));frames(r,1);
        place(r,region(*b,1212906)+Vec3(0,1,0));
        const bool met=until(*b,12,[&]{return d.placed() && d.ai_on && d.bar>=0 && r.map_.script_music==1213803;});
        const Vec3 at=r.player.position(),it=d.actor.feet();
        std::printf("KALAMEET met=%d placed=%d ai=%d bar=%d player (%.1f %.1f %.1f) it (%.1f %.1f %.1f)\n",met,d.placed(),d.ai_on,d.bar,at.x,at.y,at.z,it.x,it.y,it.z);
        REQUIRE(met);
        comes(*b,d,"KALAMEET",60);brawl(*b,d,"KALAMEET",120,8);
        const auto* part=d.part(4510);const int volume=volumeOf(d,1);
        std::printf("KALAMEET part=%d volume=%d health=%.0f\n",part!=nullptr,volume,part?part->damage.health():0.f);
        REQUIRE(part && volume>=0 && !held(*b,45110000));
        whole(r);d.controller.heal(1e6f);
        // Its script gives the tail its health back while it flies (flag 11215053): on the ground the cut counts.
        REQUIRE(until(*b,60,[&]{whole(r);return !b->script().flag(11215053);}));
        d.hurt(part->damage.health()+200,volume);
        REQUIRE(until(*b,30,[&]{whole(r);return tail.placed();}));stand(r,1);REQUIRE(held(*b,45110000)==1);
        around(*b,d,20,nullptr);
        victory(*b,d,"KALAMEET",kWon,60000);
        std::puts("KALAMEET PASS");
    }
    // Sif among the phantoms of the Chasm: once the six are gone the wolf leaves something and later answers at Manus.
    static void phantoms(const char* root) {
        constexpr int32_t kWolf=1210502,kHelper=1210500,kCaller=1210501,kFight=1210840;constexpr uint32_t kSaved=11210021;
        {
            auto b=boot(root,kOolacile,nullptr,[](ProgressionState& p){seasoned(p);});auto& r=*b->r;auto& p=b->persistent.progression;
            Actor& wolf=actor(*b,kWolf);
            place(r,region(*b,1212300)+Vec3(0,1,0));
            place(r,actorFeet(&r.map_.actors,int(&wolf-r.map_.actors.actors))+Vec3(3,1,0));frames(r,3);
            const float health=wolf.health;
            REQUIRE(wolf.visit_enabled && !wolf.dead && !actor(*b,kHelper).visit_enabled && !actor(*b,kCaller).visit_enabled);
            for(int32_t e=1210300;e<=1210305;++e) {
                Actor& ghost=actor(*b,e);const auto& data=r.map_.actors.models[ghost.model].data;
                REQUIRE(ghost.visit_enabled && !p.flag(uint32_t(e-1210300+11210310)));
                if(e==1210300)std::printf("PHANTOM %s hp=%.0f clips=%u\n",r.map_.actors.models[ghost.model].name,ghost.health,unsigned(data.anim_count));
                ghost.health=0;ghost.dead=true;frames(r,2);REQUIRE(!shown(*b,ghost.ch));
                REQUIRE(until(*b,3,[&]{return p.flag(uint32_t(e-1210300+11210310));}));
            }
            const bool saved=until(*b,20,[&]{whole(r);return p.flag(kSaved) && !wolf.visit_enabled;});
            std::printf("SIF saved=%d here=%d health %.0f -> %.0f\n",saved,wolf.visit_enabled,health,wolf.health);
            REQUIRE(saved && wolf.health==health);
        }
        const auto ready=[](ProgressionState& p){
            seasoned(p);for(uint32_t f:{11210000u,11210001u,kSaved})REQUIRE(p.setFlag(f));
            for(uint32_t f=11210310;f<=11210315;++f)REQUIRE(p.setFlag(f));
            REQUIRE(p.setFlag(11210330) && p.add(inventoryKey(ItemKind::Goods,500),3));becomeHuman(p);
        };
        runtime_host::allow_cinematic_frames=true;
        auto b=boot(root,kOolacile,nullptr,ready);auto& r=*b->r;auto& A=r.map_.actors;auto& d=boss(*b,kFight);
        Actor& helper=actor(*b,kHelper);Actor& caller=actor(*b,kCaller);
        frames(r,2);REQUIRE(!actor(*b,kWolf).visit_enabled && !helper.visit_enabled);
        const Vec3 from=region(*b,1212998);REQUIRE(tryPlace(r,from+Vec3(0,1,0),region(*b,1212997)-from) && press(*b));
        REQUIRE(until(*b,12,[&]{return d.placed() && d.ai_on && d.bar>=0;}));
        const Vec3 sign=region(*b,1212300);place(r,sign+Vec3(0,1,0));
        REQUIRE(until(*b,5,[&]{whole(r);return caller.visit_enabled;}));
        bool called=false;
        for(int i=0;i<150 && !called;++i){whole(r);place(r,sign+Vec3(0,1,0));press(*b);for(int k=0;k<40 && !called;++k){whole(r);frame(r);called=b->script().flag(11215042);}}
        const bool came=until(*b,20,[&]{whole(r);return helper.aliveForGameplay() && shown(*b,helper.ch) && !caller.visit_enabled;});
        const float before=d.controller.hp();float least=before;int took=0;const int id=int(&helper-A.actors);
        while(came && took++<30*90 && least>before-1){whole(r);frame(r);least=std::min(least,float(d.controller.hp()));}
        std::printf("SIF called=%d came=%d ally=%d: Manus lost %.0f after %.1f s, %.1f m away\n",called,came,helper.ally(),before-least,float(took)/30,length(actorFeet(&A,id)-d.actor.feet()));
        REQUIRE(called && came && helper.ally() && least<before);
        std::puts("SIF PASS");
    }
    // The cat of the Chasm goes before the player: from three places in turn, and the wall it stands at opens.
    static void alvina(const char* root) {
        constexpr int32_t kCat=6760;
        auto b=boot(root,kOolacile,nullptr,[](ProgressionState& p){seasoned(p);});auto& r=*b->r;auto& p=b->persistent.progression;
        noEnemies(r,kCat);Actor& cat=actor(*b,kCat);const int id=int(&cat-r.map_.actors.actors);
        const auto feetOf=[&]{return actorFeet(&r.map_.actors,id);};
        for(const uint32_t step:{11210340u,11210341u,11210345u}) {
            const Vec3 was=feetOf();REQUIRE(cat.visit_enabled && !p.flag(step));
            bool stood=false;
            for(int k=0;k<16 && !stood;++k)stood=tryPlace(r,was+Vec3(5*std::sin(float(k)*.3927f),1,5*std::cos(float(k)*.3927f)),Vec3(0,0,-1)) && length(r.player.position()-was)<7;
            const bool gone=stood && until(*b,15,[&]{whole(r);return p.flag(step);});
            std::printf("ALVINA flag %lu stood=%d gone=%d from (%.1f %.1f %.1f) to (%.1f %.1f %.1f) here=%d\n",(unsigned long)step,stood,gone,was.x,was.y,was.z,feetOf().x,feetOf().y,feetOf().z,cat.visit_enabled);
            REQUIRE(gone);
            frames(r,.2f);
            if(step!=11210345u)REQUIRE(cat.visit_enabled && length(feetOf()-region(*b,step==11210340u?1212331:1212332))<1);
            else REQUIRE(!cat.visit_enabled);
        }
        place(r,region(*b,1212336)+Vec3(0,1,0));
        REQUIRE(until(*b,5,[&]{return !b->script().object(1211250)->present || b->script().object(1211250)->destroyed;}));
        std::puts("ALVINA PASS");
    }
    // The way in: Darkroot Basin, after Dusk's talk and with the pendant; without either there is no button.
    static void portal(const char* root) {
        struct Way final : MapHost {
            char to[16]="";
            bool available(const MapRequest&) override { return true; }
            void suspend() override {}
            void unload() override {}
            bool load(const MapRequest& m) override { std::snprintf(to,sizeof(to),"%s",m.id);return true; }
            bool activate(const MapRequest&) override { return true; }
        } host;
        runtime_host::allow_cinematic_frames=true;
        for(int with=0;with<3;++with) {
            auto b=boot(root,"m12_00_00_00",nullptr,[&](ProgressionState& p){
                seasoned(p);if(with>0)REQUIRE(p.setFlag(1125));if(with!=1)REQUIRE(p.add(inventoryKey(ItemKind::Goods,2520),1));});
            auto& r=*b->r;noEnemies(r);MapManager maps;REQUIRE(maps.request("m12_00_00_00") && maps.process(host)==MapChange::Ready);r.maps_=&maps;
            frames(r,3);
            const Vec3 at=region(*b,1202008);bool offered=false;
            for(float off=.3f;off<3 && !offered;off+=.4f)for(int k=0;k<16 && !offered;++k) {
                const Vec3 out(std::sin(float(k)*.3927f),0,std::cos(float(k)*.3927f));const float y=floorUnder(*b,at+out*off+Vec3(0,1.5f,0),5);
                if(y>-1e8f && tryPlace(r,Vec3(at.x+out.x*off,y,at.z+out.z*off),out*-1.f))offered=press(*b);
            }
            for(int i=0;i<300 && offered && !maps.pending();++i){whole(r);frame(r);}
            std::printf("PORTAL talk=%d pendant=%d offered=%d pending=%d\n",with>0,with!=1,offered,maps.pending());
            REQUIRE(offered==(with==2) && maps.pending()==(with==2));
            if(with==2){REQUIRE(maps.process(host)==MapChange::Ready);REQUIRE(!std::strcmp(host.to,kOolacile));std::printf("PORTAL respawn=%u\n",unsigned(r.active_respawn_entity));}
            r.maps_=nullptr;
        }
        std::puts("PORTAL PASS");
    }
    // Gough behind the locked door: the key, the talk about the dragon, and the shot that brings it down.
    static void gough(const char* root) {
        constexpr int32_t kGiant=6720;
        runtime_host::allow_cinematic_frames=true;
        auto b=boot(root,kOolacile,nullptr,[](ProgressionState& p){seasoned(p);for(uint32_t f:{11210000u,11210001u})REQUIRE(p.setFlag(f));});
        auto& r=*b->r;auto& p=b->persistent.progression;noEnemies(r,kGiant);frames(r,1);
        const auto flags=[&](const char* when){
            std::printf("GOUGH %s:",when);for(uint32_t f:{1820u,1821u,1822u,11210051u,11210300u,11210592u,11210535u,71210061u,71210067u,71210070u,71210074u})std::printf(" %lu=%d",(unsigned long)f,b->script().flag(f));std::puts("");};
        flags("new");
        place(r,region(*b,1212052)+Vec3(0,1,0));REQUIRE(until(*b,30,[&]{whole(r);return p.flag(11210051);}));   // it flies over
        REQUIRE(p.setFlag(11210300));REQUIRE(until(*b,3,[&]{return p.flag(1821);}));flags("door");
        const int who=approach(*b,kGiant);const auto& talk=r.map_.npc_talk.machine(unsigned(who));
        agree(*b,who,[&]{whole(r);});flags("met");
        // He speaks of the dragon when one leaves his list and turns to him again.
        REQUIRE(talk.window()==events::TalkMachine::Window::List);act(*b,ui::UIActionType::ServiceBack);
        const bool left=until(*b,20,[&]{whole(r);if(talk.line())act(*b,ui::UIActionType::DialogueAdvance);return !talk.engaged() && r.map_.npc_talk.offered()==who;});
        if(!left)std::printf("GOUGH held: state %u, window %d, line %d, offered %d\n",talk.state(),int(talk.window()),int(talk.line()!=nullptr),r.map_.npc_talk.offered());
        REQUIRE(left);r.map_.npc_talk.talkTo(who);frame(r);
        for(int n=0;n<30*90 && !p.flag(11210592);++n) {
            if(talk.line())act(*b,ui::UIActionType::DialogueAdvance);
            else if(talk.window()==events::TalkMachine::Window::Dialog)act(*b,ui::UIActionType::DialogueChoice,0);
            whole(r);frame(r);
        }
        flags("asked");
        REQUIRE(p.flag(11210592));
        REQUIRE(until(*b,10,[&]{whole(r);return p.flag(11210539);}));
        std::puts("GOUGH PASS");
    }
    static void oolacile(const char* root) { guardian(root);phantoms(root);artorias(root);manus(root);kalameet(root);alvina(root);portal(root);gough(root);std::puts("OOLACILE PASS"); }

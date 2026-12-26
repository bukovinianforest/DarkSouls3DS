    // The Kiln of the First Flame (m18_00): the four lord souls laid on the altar open the way down, the way itself,
    // the wall of fog, Gwyn, and what is left standing after him.
    static constexpr const char* kKiln="m18_00_00_00";
    static void withVessel(ProgressionState& p) { seasoned(p);REQUIRE(p.setFlag(11800100)); }
    static ScriptedMap& told(Boot& b) { return const_cast<ScriptedMap&>(b.script()); }
    static constexpr int32_t kFire=1801950;constexpr static uint32_t kGwynDead=15,kKindled=180000,kLeft=180001;
    // A scene of the map on its own models: every cut can be shown, and what it shows stands in one place with its camera.
    static void scene(Boot& b,uint32_t id,unsigned cuts,unsigned most_people,const char* root) {
        auto& m=b.r->map_;StoryScene story;char path[512];
        std::snprintf(path,sizeof(path),"%s/maps/%s/cutscene_%u.dst",root,kKiln,unsigned(id));
        if(!story.load(path,id))std::printf("SCENE %u: %s\n",unsigned(id),story.error());
        REQUIRE(story.loaded() && story.cutCount()==cuts);
        CharacterData own[StoryScene::kMaxModels]{};
        for(uint32_t i=0;i<story.modelCount();++i) {
            const char* name=story.modelName(i);const CharacterData* model=&m.actors.models[m.actors.player_model].data;
            if(std::strcmp(name,"c0000")) {
                LoadError found=LoadError::FileNotFound;         // where the runtime looks: GameRuntime::storyModel
                for(const char* folder:{"cinematics","chars","objs"})if(found!=LoadError::None) {
                    std::snprintf(path,sizeof(path),"%s/maps/%s/%s/%s/%s.dsa",root,kKiln,folder,name,name);
                    found=loadCharacter(path,&own[i]);
                }
                REQUIRE(found==LoadError::None);model=&own[i];
            }
            REQUIRE(story.bind(i,model));
        }
        CutsceneCameraDiagnostic camera;
        std::snprintf(path,sizeof(path),"%s/maps/%s/cutscene_%u.dcc",root,kKiln,unsigned(id));
        REQUIRE(story.ready() && camera.load(path,CameraPositionHypothesis::ZMirrorNoYOffset,CameraOrientationHypothesis::XzyWorldAndLocalMirror));
        unsigned people=0,lines=0;float dark=0;
        for(uint32_t c=0;c<cuts;++c) {
            const auto& cut=story.cut(c);const char* said=nullptr;float reach=0,far=0,necks=0;
            for(float t=0;t<=cut.duration;t+=1.f/15) {
                REQUIRE(story.sample(c,t));people=std::max(people,unsigned(story.people()));dark=std::max(dark,story.darkness(c,t));
                for(uint32_t i=0;i<story.people();++i) {
                    const auto& one=story.person(i);const Mat34 at=transformMatrix(one.root);
                    // Every bone where a body has one: nothing thrown out by a wrong parent.
                    for(uint32_t k=0;k<one.model->bone_count;++k) {
                        const float* m=one.model->bones[k].inv_bind;      // its joint in the bind pose: -R'T
                        const Vec3 joint(-(m[0]*m[3]+m[4]*m[7]+m[8]*m[11]),-(m[1]*m[3]+m[5]*m[7]+m[9]*m[11]),-(m[2]*m[3]+m[6]*m[7]+m[10]*m[11]));
                        const Mat34 g=mul34(at,one.skin[k]);const auto row=[&](int n){return g.m[n][0]*joint.x+g.m[n][1]*joint.y+g.m[n][2]*joint.z+g.m[n][3];};
                        const Vec3 posed(row(0),row(1),row(2));
                        REQUIRE(isFinite(posed.x) && isFinite(posed.y) && isFinite(posed.z));
                        const float off=length(posed-one.root.position);
                        if(i)necks=std::max(necks,off);else reach=std::max(reach,off);
                        if(!(off<(i?90.f:3.f)))std::printf("SCENE %u cut %u at %.2f s: person %u (%u bones) bone %s is %.1f m away\n",unsigned(id),unsigned(cut.id),t,i,
                            unsigned(one.model->bone_count),one.model->bones[k].name,off);
                        REQUIRE(off<(i?90.f:3.f));
                    }
                    if(i==0) {
                        CutsceneCameraPose shot;
                        if(camera.sampleTrack(c,t,&shot))far=std::max(far,length(shot.position-one.root.position));
                    }
                }
                const char* now=story.line(c,t);if(now && now!=said)++lines;
                said=now;
            }
            const Vec3 stands=story.person(0).root.position;
            std::printf("SCENE %u cut %u: %.1f s, people %u, the player at (%.1f %.1f %.1f), reach %.2f, a serpent's %.1f, camera within %.1f m, groups %08x\n",unsigned(id),unsigned(cut.id),
                cut.duration,unsigned(story.people()),stands.x,stands.y,stands.z,reach,necks,far,unsigned(cut.groups[0]));
        }
        std::printf("SCENE %u: %u people at most, %u lines, darkest %.2f, %zu bytes\n",unsigned(id),people,lines,dark,story.residentBytes());
        REQUIRE(people==most_people && dark>.99f);
        story.shutdown();for(auto& o:own)freeCharacter(&o);
    }
    static void gwyn(const char* root) {
        constexpr int32_t kGwyn=1800800,kFog=1801990,kArena=1802996,kMusic=1803800;constexpr uint32_t kSpawn=1802130;
        const auto ready=[](ProgressionState& p){withVessel(p);for(uint32_t f=11800201;f<=11800204;++f)REQUIRE(p.setFlag(f));REQUIRE(p.setFlag(11800210) && p.setFlag(11800211));};
        runtime_host::allow_cinematic_frames=true;
        ProgressionState::Snapshot won;Vec3 back;
        {
            auto b=boot(root,kKiln,nullptr,ready);auto& r=*b->r;auto& p=b->persistent.progression;auto& d=boss(*b,kGwyn);
            frames(r,1);REQUIRE(!d.ai_on && d.bar<0 && !b->script().object(kFire)->present);
            throughWall(*b,kFog,1802998,1802997);
            place(r,region(*b,kArena)+Vec3(0,1,0));
            REQUIRE(until(*b,8,[&]{return d.placed() && d.ai_on && d.bar>=0 && r.map_.script_music==kMusic;}));
            comes(*b,d,"GWYN",40);brawl(*b,d,"GWYN",60,6);
            const bool lot=held(*b,2650)>0;victory(*b,d,"GWYN",kGwynDead,70000);
            REQUIRE(until(*b,10,[&]{return b->script().object(kFire)->present && r.active_respawn_entity==kSpawn && !r.map_.script_music;}));
            std::printf("GWYN lot before=%d after=%u, fog left=%d\n",lot,unsigned(held(*b,2650)),blocks(*b,b->script().object(kFog)->part));
            REQUIRE(!lot && held(*b,2650)==1 && !blocks(*b,b->script().object(kFog)->part));
            stand(r,1);REQUIRE(!told(*b).storyEnded() && !told(*b).takeScene());
            won=p.snapshot();back=r.active_respawn_position;
            // The hall's floor is all inside the region whose outside is the other end of the story.
            const auto& hall=*b->script().data().region(1802990);unsigned floor=0,out=0;const Vec3 mid(hall.position[0],hall.position[1],hall.position[2]);
            for(float x=-hall.size[0];x<=hall.size[0];x+=.5f)for(float z=-hall.size[0];z<=hall.size[0];z+=.5f) {
                if(std::hypot(x,z)>hall.size[0]-.5f)continue;
                const float y=floorUnder(*b,mid+Vec3(x,3,z),4);if(y<-1e8f)continue;
                ++floor;
                if(!events::inside(hall,Vec3(mid.x+x,y,mid.z+z))){++out;std::printf("GWYN low floor %.2f at %.1f %.1f, %.1f m from the middle\n",y-mid.y,x,z,std::hypot(x,z));}
            }
            std::printf("GWYN hall radius %.1f: %u places, %u under it\n",hall.size[0],floor,out);REQUIRE(floor>500 && !out);
        }
        // The fire is kindled: the scene and the end of the game at one press. Or the way out of the round hall: the other one.
        for(int leave=0;leave<2;++leave) {
            auto b=boot(root,kKiln,&back,[&](ProgressionState& q){REQUIRE(q.restore(won));});auto& r=*b->r;auto& p=b->persistent.progression;
            r.setRespawnPoint(kSpawn);frames(r,2);
            for(const auto& a:r.map_.actors.actors)if(a.entity_id>=1800200 && a.entity_id<=1800204)REQUIRE(!a.aliveForGameplay());
            const uint32_t early=told(*b).takeScene();const auto* hall=b->script().data().region(1802990);const Vec3 me=r.player.position();
            std::printf("KILN back at (%.1f %.1f %.1f) fire=%d ended=%d scene=%u, hall shape %d at (%.1f %.1f %.1f) inside=%d\n",me.x,me.y,me.z,b->script().object(kFire)->present,
                told(*b).storyEnded(),unsigned(early),int(hall->shape),hall->position[0],hall->position[1],hall->position[2],events::inside(*hall,me));
            REQUIRE(b->script().object(kFire)->present && !told(*b).storyEnded() && !early);
            if(leave)place(r,region(*b,1802998)+Vec3(0,1,0));
            else {
                const Vec3 fire=standing(*b,kFire);bool stood=false;
                for(int k=0;k<16 && !stood;++k){const Vec3 out(std::sin(float(k)*.3927f),0,std::cos(float(k)*.3927f));stood=tryPlace(r,fire+out*1.3f+Vec3(0,.6f,0),out*-1.f) && press(*b);}
                REQUIRE(stood);
            }
            // The script runs on in the test while the runtime would show the scene; the game ends after it.
            uint32_t shown=0;REQUIRE(until(*b,5,[&]{if(const uint32_t s=told(*b).takeScene())shown=s;return shown && told(*b).storyEnded();}));
            std::printf("ENDING %d scene %u\n",leave,unsigned(shown));
            REQUIRE(shown==(leave?kLeft:kKindled));
            r.map_module_.get().afterGameplayFrame(r,r.player.position());
            REQUIRE(b->persistent.storyEnded() && !p.flag(20) && !p.flag(21) && p.flag(kGwynDead) && r.active_respawn_entity==kSpawn);
            if(!leave){scene(*b,kKindled,2,1,root);scene(*b,kLeft,8,11,root);}
        }
        std::puts("GWYN PASS");
    }
    // The black knights of the stairs, and the one who may be called to the last fight.
    static void kilnPeople(const char* root) {
        constexpr int32_t kSolaire=6544,kGwyn=1800800,kFog=1801990;
        const auto ready=[](ProgressionState& p){withVessel(p);for(uint32_t f=11800201;f<=11800204;++f)REQUIRE(p.setFlag(f));REQUIRE(p.setFlag(11800210) && p.setFlag(11800211));};
        for(int k=1800200;k<=1800204;++k) {
            auto b=boot(root,kKiln,nullptr,ready);auto& r=*b->r;auto& A=r.map_.actors;Actor& knight=actor(*b,k);const int id=int(&knight-A.actors);
            frames(r,1);REQUIRE(knight.aliveForGameplay() && shown(*b,knight.ch));
            const Vec3 home=actorFeet(&A,id),way=facing(*b,k);bool stood=false;
            for(float off=6;off>1.5f && !stood;off-=.5f)stood=tryPlace(r,home+way*off+Vec3(0,1,0),way*-1.f) && std::fabs(r.player.position().y-home.y)<2.5f;
            REQUIRE(stood);
            // It comes and strikes a player who stands there.
            const float whole=r.player.health();float worst=whole;int took=0;
            while(took++<30*25 && worst==whole){frame(r);worst=std::min(worst,r.player.health());
                if(took%90==0){const int e=enemyAiForActor(&A,id);const Vec3 f=actorFeet(&A,id);std::printf("  knight at %.1f m (%.1f %.1f %.1f) clip=%d ai=%d alive=%d\n",length(f-r.player.position()),f.x,f.y,f.z,A.anim.clip(A.world.animation(knight.ch)),e,knight.aliveForGameplay());}}
            std::printf("KNIGHT %d %s hp=%.0f: struck for %.0f after %.1f s\n",k,A.models[knight.model].name,knight.health,whole-worst,float(took)/30);
            REQUIRE(worst<whole);
        }
        auto b=boot(root,kKiln,nullptr,[&](ProgressionState& p){ready(p);REQUIRE(p.setFlag(1012));REQUIRE(p.add(inventoryKey(ItemKind::Goods,500),3));becomeHuman(p);});
        auto& r=*b->r;auto& A=r.map_.actors;const auto& script=b->script();Actor& ghost=actor(*b,kSolaire);const int id=int(&ghost-A.actors);
        noEnemies(r);
        place(r,region(*b,1802050)+Vec3(1.5f,1,0));
        const ScriptedMap::Sign* sign=nullptr;
        REQUIRE(until(*b,5,[&]{for(int i=0;i<ScriptedMap::kMaxSigns;++i)if(script.sign(i).entity==kSolaire && script.sign(i).placed)sign=&script.sign(i);return sign!=nullptr;}));
        bool called=false;
        for(int i=0;i<16 && !called;++i){const float a=float(i)*.3927f;const Vec3 out(std::sin(a),0,std::cos(a));called=tryPlace(r,sign->at+out*.9f+Vec3(0,.6f,0),out*-1.f) && press(*b);}
        REQUIRE(called && script.flag(11805031) && until(*b,6,[&]{return ghost.aliveForGameplay() && shown(*b,ghost.ch);}));
        // The player goes through the fog; the helper follows through it and fights Gwyn.
        throughWall(*b,kFog,1802998,1802997);
        auto& d=boss(*b,kGwyn);const Vec3 fog=standing(*b,kFog);const float before=length(actorFeet(&A,id)-fog);
        place(r,region(*b,1802996)+Vec3(0,1,0));
        REQUIRE(until(*b,10,[&]{return d.ai_on && d.bar>=0;}));
        const float whole=d.controller.hp();float least=whole;int took=0;
        while(took++<30*90 && least>whole-1){r.player.heal(r.player.maxHealth());frame(r);least=std::min(least,float(d.controller.hp()));}
        std::printf("SOLAIRE %.1f m from the fog -> %.1f m, Gwyn lost %.0f after %.1f s\n",before,length(actorFeet(&A,id)-fog),whole-least,float(took)/30);
        REQUIRE(least<whole);
    }
    static void kiln(const char* root) {
        constexpr uint32_t kAltar=1801960,kFirst=2500,kGiven=11800201,kOpen=11800210,kAsked=756;constexpr int32_t kDoor=1801101;
        using Menu=BonfireMenu;using Entry=Menu::Entry;using Stage=Menu::Stage;
        {
            auto b=boot(root,kKiln,nullptr,withVessel);
            auto& r=*b->r;auto& p=b->persistent.progression;auto& menu=r.map_.bonfire_menu;const auto& script=b->script();
            const int door=script.object(kDoor)->part;const Vec3 at=standing(*b,int32_t(kAltar));
            REQUIRE(r.initializeSessionDiagnostics());     // the menu's clips
            frames(r,1);REQUIRE(blocks(*b,door) && !p.flag(kOpen));
            for(int k=0;k<16;++k){const float a=float(k)*.3927f;const Vec3 out(std::sin(a),0,std::cos(a));if(tryPlace(r,at+out*1.5f+Vec3(0,1,0),out*-1.f))break;}
            REQUIRE(p.setFlag(11810000) && BonfireController().interact(kAltar,p)==BonfireController::Result::Rested);
            REQUIRE(menu.open(kAltar,p,r.player));
            REQUIRE(until(*b,6,[&]{return menu.stage()==Stage::Actions;}));
            Entry rows[Menu::kMaxEntries];
            REQUIRE(Menu::entries(p,rows,kAltar)>=2 && rows[0]==Entry::OfferSouls && Menu::entries(p,rows,1020960)>=1 && rows[0]!=Entry::OfferSouls);
            // Without a lord soul there is only a notice.
            menu.setCursor(0);menu.pick(p,&r.player);REQUIRE(menu.stage()==Stage::Notice && menu.soulless() && !script.flag(kAsked));
            menu.pick(p,&r.player);menu.choose(0,p,&r.player);if(menu.stage()==Stage::Notice)menu.back(&r.player);
            REQUIRE(menu.stage()==Stage::Actions);
            // Every soul the player has goes at once (event 11800200); here they come one by one, the last two together.
            for(uint32_t i=0;i<3;++i) {
                REQUIRE(p.add(inventoryKey(ItemKind::Goods,kFirst+i),1) && (i<2 || p.add(inventoryKey(ItemKind::Goods,kFirst+3),1)));
                menu.setCursor(0);menu.pick(p,&r.player);REQUIRE(menu.offering());
                std::set<uint32_t> clips;int took=0;
                while(menu.offering() && took++<30*20){frame(r);if(r.player.state()==CharacterState::Acting)clips.insert(r.player.actionClipId());}
                std::printf("KILN soul %u: given=%d left=%u in %.1f s, stage=%d knelt=%d door open=%d\n",unsigned(kFirst+i),p.flag(kGiven+i),
                    unsigned(p.quantity(inventoryKey(ItemKind::Goods,kFirst+i))),float(took)/30,int(menu.stage()),int(clips.count(7697)),p.flag(kOpen));
                REQUIRE(p.flag(kGiven+i) && !p.quantity(inventoryKey(ItemKind::Goods,kFirst+i)) && clips.count(7697));
                REQUIRE(i==2?!menu.active():menu.stage()==Stage::Actions);
                REQUIRE(blocks(*b,door) || i==2);
            }
            REQUIRE(p.flag(kGiven+3) && !p.quantity(inventoryKey(ItemKind::Goods,kFirst+3)));
            REQUIRE(until(*b,20,[&]{return p.flag(kOpen) && !blocks(*b,door);}));
            REQUIRE(Menu::entries(p,rows,kAltar)>=1 && rows[0]!=Entry::OfferSouls && p.bonfireLevel(kAltar)==4);
            REQUIRE(until(*b,5,[&]{return r.player.state()==CharacterState::Idle;}));
            // The way on foot: from the altar to the wall of fog.
            const auto kept=p.snapshot();b.reset();
            auto c=boot(root,kKiln,nullptr,[&](ProgressionState& q){REQUIRE(q.restore(kept));});frames(*c->r,1);
            REQUIRE(!blocks(*c,c->script().object(kDoor)->part));
            noEnemies(*c->r);
            const auto way=walkable(*c,c->r->player.position()+Vec3(0,.2f,0),900000);
            std::printf("KILN floor from the altar: %u cells, fog=%d\n",unsigned(way.size()),near(way,region(*c,1802998)));
            REQUIRE(near(way,region(*c,1802998)));
        }
        kilnPeople(root);
        gwyn(root);
        std::puts("KILN PASS");
    }

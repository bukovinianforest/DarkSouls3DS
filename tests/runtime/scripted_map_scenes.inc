// Every scene of a map (cutscene_<id>.dst) from its first frame to its last, with the actors the map has loaded.
    static void scenes(const char* root,const char* map,uint32_t only=0) {
        std::vector<uint32_t> ids;const std::string folder=std::string(root)+"/maps/"+map;
        for(const auto& file:std::filesystem::directory_iterator(folder)) {
            unsigned long id=0;char end[8]{};
            if(std::sscanf(file.path().filename().c_str(),"cutscene_%lu.%7s",&id,end)==2 && !std::strcmp(end,"dst") && (!only || only==id))ids.push_back(uint32_t(id));
        }
        std::sort(ids.begin(),ids.end());REQUIRE(!ids.empty());
        auto b=boot(root,map,nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});auto& r=*b->r;
        frames(r,1);
        runtime_host::allow_cinematic_frames=true;
        auto& show=r.map_.crow_transfer;auto& story=show.story();int bad=0;
        const Vec3 stood=r.player.position();
        for(uint32_t id:ids) {
            if(!r.beginStoryScene(id)){std::printf("SCENE %lu REFUSED %s / %s\n",(unsigned long)id,show.error(),story.error());++bad;continue;}
            REQUIRE(show.telling() && show.active());unsigned seen=0;
            unsigned pieces=0,held=0,drawn=0,lost=0,cuts=0,frames_seen=0,passed=0;float far=0,least=1e9f;std::set<std::string> gone;
            for(uint32_t c=0;c<story.cutCount();++c) {
                passed+=story.elsewhere(c);
                for(uint32_t i=0;i<story.propCount(c);++i) {
                    const auto* prop=story.prop(c,i,0,false);REQUIRE(prop);
                    char name[8];r.storyPropModel(prop->name,name);
                    if(prop->kind==StoryScene::PropKind::Piece)++pieces;
                    else if(r.map_.actors.world.valid(r.map_module_.get().objectNamed(r,prop->name)))++held;
                    else {
                        bool own=false;for(uint32_t m=0;m<r.map_.story_stage.model_count;++m)own|=!std::strcmp(r.map_.story_stage.models[m].name,name);
                        for(int m=0;m<r.map_.actors.model_count;++m)own|=!std::strcmp(r.map_.actors.models[m].name,name) && r.map_.actors.models[m].data.data;
                        if(own)++drawn;else {++lost;gone.insert(prop->name);}
                    }
                }
            }
            const uint32_t own=r.map_.story_stage.model_count,moved=r.map_.story_stage.moved_count;
            const size_t bytes=show.residentBytes();
            uint32_t last=~0u;
            for(;show.active();++frames_seen) {
                REQUIRE(frames_seen<30*400);
                show.update(1.f/30,r.map_.cameras,nullptr);
                if(!show.active())break;
                r.poseStoryProps();
                if(show.cut()!=last){++cuts;last=show.cut();}
                Vec3 eye;REQUIRE(r.map_.cameras.position(show.camera(),&eye) && isFinite(eye.x+eye.y+eye.z));
                seen+=story.people()>0;
                for(uint32_t p=0;p<story.people();++p) {
                    const Vec3 at=story.person(p).root.position;REQUIRE(isFinite(at.x+at.y+at.z));
                    const float d=length(at-eye);far=std::max(far,d);least=std::min(least,d);
                }
            }
            float reach[2]={};unsigned far_cuts=0;   // how far the cuts look: the two farthest; those past the wall of fog
            for(unsigned c=0;c<show.cutCount();++c){const float at=show.shot(c).reach;far_cuts+=at>26;if(at>reach[0]){reach[1]=reach[0];reach[0]=at;}else if(at>reach[1])reach[1]=at;}
            std::printf("REACH %lu %.0f %.0f m, %u of %u cuts far\n",(unsigned long)id,reach[0],reach[1],far_cuts,unsigned(show.cutCount()));
            const bool ended=show.state()==CrowTransfer::State::Finished;
            std::printf("SCENE %lu %s cuts=%u/%lu passed=%u seconds=%.1f bytes=%lu own=%lu moved=%lu people %u%% %.1f..%.1f m, props held=%u own=%u lost=%u pieces=%u",
                (unsigned long)id,ended?"ok":show.error(),cuts,(unsigned long)story.cutCount(),passed,frames_seen/30.f,(unsigned long)bytes,(unsigned long)own,(unsigned long)moved,
                frames_seen?100*seen/frames_seen:0,least<1e8f?least:0,far,held,drawn,lost,pieces);
            for(const auto& name:gone)std::printf(" -%s",name.c_str());
            std::puts("");bad+=!ended;
            r.finishCrowTransfer();REQUIRE(!show.active() && !r.map_.story_stage.model_count && !r.map_.story_stage.moved_count);
            REQUIRE(length(r.player.position()-stood)<1);
            frames(r,.5f);
        }
        std::printf("SCENES %s %zu, refused or broken %d: %s\n",map,ids.size(),bad,bad?"FAIL":"PASS");REQUIRE(!bad);
    }
    // A serpent carries the player: one scene before the journey, another where it ends; the journey waits for the first.
    static void journeys(const char* root) {
        static constexpr struct { const char* map;uint32_t serpent,asked,before,to,after; } kRows[]={
            {"m10_02_00_00",1643,820,100240,1800,180040},{"m16_00_00_00",1672,821,160040,1800,180041},
            {"m18_00_00_00",1643,824,180050,1002,100250},{"m18_00_00_00",1672,825,180051,1600,160050}};
        for(const auto& row:kRows) {
            auto b=boot(root,row.map,nullptr,[&](ProgressionState& p){REQUIRE(p.initializeKnightEquipment() && p.setFlag(row.serpent));});
            auto& r=*b->r;auto* script=const_cast<ScriptedMap*>(static_cast<TalkModule&>(r.map_module_.get()).script());REQUIRE(script);
            script->setFlag(row.asked,true);
            ScriptedMap::Travel travel;uint32_t scene=0;int waited=0;
            for(int i=0;i<90 && !scene;++i) {
                script->update(1.f/30,false,false);
                REQUIRE(!script->takeTravel(&travel));
                scene=script->takeScene();
            }
            REQUIRE(scene==row.before && script->leaving());
            for(;waited<30 && !script->takeTravel(&travel);++waited){script->update(1.f/30,false,false);REQUIRE(!script->takeScene());}
            std::printf("JOURNEY %s: %lu, then map %lu with %lu after %d frames\n",row.map,(unsigned long)scene,(unsigned long)travel.map,(unsigned long)travel.scene,waited);
            REQUIRE(travel.map==row.to && travel.scene==row.after);
        }
        // A flight told in both maps (150000, 150130 and their later forms): the same scene goes on where it lands.
        static constexpr struct { const char* map;bool later;uint32_t scene,to;Vec3 at; } kFlights[]={
            {"m15_00_00_00",false,150000,1501,{107.4f,83.3f,-255.f}},{"m15_00_00_00",true,150002,1501,{107.4f,83.3f,-255.f}}};
        for(const auto& row:kFlights) {
            auto b=boot(root,row.map,nullptr,[&](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});
            auto& r=*b->r;auto* script=const_cast<ScriptedMap*>(static_cast<TalkModule&>(r.map_module_.get()).script());REQUIRE(script);
            script->setFlag(11,true);if(row.later)script->setFlag(11510400,true);
            REQUIRE(r.player.shortMove(row.at,0,&r.gameplayCollision(),true));
            ScriptedMap::Travel travel;uint32_t scene=0;
            for(int i=0;i<400 && !scene;++i){script->update(1.f/30,i>160 && i%20==0,false);scene=script->takeScene();}
            REQUIRE(scene==row.scene && script->leaving());
            for(int i=0;i<30 && !script->takeTravel(&travel);++i)script->update(1.f/30,false,false);
            std::printf("FLIGHT %s: %lu, then map %lu with %lu\n",row.map,(unsigned long)scene,(unsigned long)travel.map,(unsigned long)travel.scene);
            REQUIRE(travel.map==row.to && travel.scene==row.scene);
        }
        std::puts("journeys: PASS");
    }

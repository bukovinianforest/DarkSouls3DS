    // New Londo (m16_00) before the Kings: part of RuntimeInputHarness in test_scripted_map.cpp. Ingward (6180) speaks of the
    // seal once the Lordvessel is there (flag 710 -> 1311) and gives the key (goods 2013: flag 11600592 -> common event 911,
    // lot 1100); it opens the door 1601111 before the lever 1601101, which drains the water (flag 11600100, events 11600100
    // and 11600150).
    static uint32_t solidParts(Boot& b,uint8_t* on) {
        uint32_t n=0;const auto& r=*b.r;
        for(uint32_t i=0;i<r.map_.coll.part_count && i<512;++i){on[i]=r.map_.world.partEnabled(i);n+=on[i];}
        return n;
    }
    static bool before(Boot& b,int32_t object,int dummy) {
        const int o=row(b,object);const auto& d=b.script().data();const auto* at=d.dummy(d.objects[uint32_t(o)],dummy);
        if(!at)return false;
        const auto& ob=d.objects[uint32_t(o)];const Vec3 f=events::flatUnit(world(ob,at->forward,false));
        for(float off:{1.f,.8f,1.2f,.5f})for(float side:{1.f,-1.f})
            if(tryPlace(*b.r,world(ob,at->position,true)+f*(off*side),f*-side) && press(b))return true;
        return false;
    }
    static void newLondo(const char* root) {
        constexpr int32_t kIngward=6180,kDoor=1601111,kLever=1601101,kWater=1601120;constexpr uint32_t kKey=2013,kDrained=11600100;
        runtime_host::allow_cinematic_frames=true;
        ProgressionState::Snapshot kept;static uint8_t wet[512],dry[512],later[512];
        const auto keys=[](Boot& b){return b.persistent.progression.quantity(ItemKind::Goods,kKey);};
        {   // Without the Lordvessel he has no key to give, and the door stays shut.
            auto b=boot(root,"m16_00_00_00",nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment());});auto& r=*b->r;
            noEnemies(r,kIngward);frames(r,2);
            REQUIRE(here(*b,kIngward) && b->script().flag(1310) && !b->script().flag(1311) && !b->script().flag(kDrained));
            const bool offered=before(*b,kDoor,100);frames(r,4);
            std::printf("newlondo: the door without the key: offered=%d open=%d\n",offered,b->script().flag(11600110));
            REQUIRE(!b->script().flag(11600110) && !keys(*b));
        }
        {
            auto b=boot(root,"m16_00_00_00",nullptr,[](ProgressionState& p){REQUIRE(p.initializeKnightEquipment() && p.setFlag(710,true));});
            auto& r=*b->r;auto& talk=r.map_.npc_talk;
            noEnemies(r,kIngward);frames(r,2);
            REQUIRE(here(*b,kIngward) && b->script().flag(1311));
            const int who=speaker(*b,kIngward);unsigned lines=0;
            using Window=events::TalkMachine::Window;const auto& m=talk.machine(unsigned(who));
            for(int n=0;n<4 && !keys(*b);++n) {
                visit(*b,kIngward,1.2f);frames(r,.5f);talk.talkTo(who);frames(r,.3f);lines+=listen(*b,who);
                for(unsigned e=0;e<m.entryCount() && m.window()==Window::List && !keys(*b);++e) {
                    pick(*b,e);lines+=listen(*b,who);
                    if(m.window()==Window::Dialog)act(*b,ui::UIActionType::DialogueChoice,1);
                    else if(m.window()!=Window::List && m.window()!=Window::None)act(*b,ui::UIActionType::ServiceBack);
                    lines+=listen(*b,who);frames(r,.5f);
                }
                if(talk.active())talk.close(r.ui);
                frames(r,3);
            }
            std::printf("newlondo: Ingward said %u lines, 11600592=%d key=%d\n",lines,b->script().flag(11600592),int(keys(*b)));
            REQUIRE(keys(*b)==1);
            if(talk.active())talk.close(r.ui);
            frames(r,2);
            REQUIRE(before(*b,kDoor,100));
            frames(r,6);
            std::printf("newlondo: the door with the key: open=%d\n",b->script().flag(11600110));
            REQUIRE(b->script().flag(11600110));
            solidParts(*b,wet);
            REQUIRE(b->script().object(kWater)->present && before(*b,kLever,104));
            float t=0;for(;t<60 && !b->script().flag(kDrained);t+=1.f/30)frame(r);
            frames(r,3);
            const uint32_t n=solidParts(*b,dry);
            unsigned on=0,off=0;for(int i=0;i<512;++i){on+=dry[i]&&!wet[i];off+=wet[i]&&!dry[i];}
            std::printf("newlondo: drained after %.1f s, water=%d, %u parts solid: %u more, %u fewer\n",t,b->script().object(kWater)->present,n,on,off);
            REQUIRE(b->script().flag(kDrained) && !b->script().object(kWater)->present && on && off);
            kept=b->persistent.progression.snapshot();
        }
        {   // The next visit finds it drained.
            auto b=boot(root,"m16_00_00_00",nullptr,[&](ProgressionState& p){REQUIRE(p.restore(kept));});
            noEnemies(*b->r,kIngward);frames(*b->r,3);
            const uint32_t n=solidParts(*b,later);unsigned differ=0;for(int i=0;i<512;++i)differ+=later[i]!=dry[i];
            std::printf("newlondo: the next visit: drained=%d water=%d %u parts solid, %u differ\n",b->script().flag(kDrained),b->script().object(kWater)->present,n,differ);
            REQUIRE(b->script().flag(kDrained) && !b->script().object(kWater)->present && !differ && b->script().flag(11600110));
        }
        std::puts("newlondo: PASS");
    }

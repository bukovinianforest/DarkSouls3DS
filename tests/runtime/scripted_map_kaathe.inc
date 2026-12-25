    // Kaathe (6340) in New Londo (m16_00) after the Four Kings: part of RuntimeInputHarness in test_scripted_map.cpp.
    // Event 11600537 (slot flag 1671): 1670 on (common event 50), 11800100 off, 13 on -> he stands there.
    static void kaathe(const char* root) {
        constexpr int32_t kK=6340;
        runtime_host::allow_cinematic_frames=true;
        const auto stand=[&](bool kings,bool placed) {
            auto b=boot(root,"m16_00_00_00",nullptr,[&](ProgressionState& p){
                REQUIRE(p.initializeKnightEquipment());if(kings)REQUIRE(p.setFlag(13,true));if(placed)REQUIRE(p.setFlag(11800100,true));});
            noEnemies(*b->r,kK);frames(*b->r,3);
            std::printf("kaathe: kings=%d placed=%d: here=%d 1670=%d 1671=%d 1672=%d 1673=%d 1677=%d\n",kings,placed,here(*b,kK),b->script().flag(1670),
                        b->script().flag(1671),b->script().flag(1672),b->script().flag(1673),b->script().flag(1677));
            return b;
        };
        {
            auto b=stand(true,false);auto& r=*b->r;auto& talk=r.map_.npc_talk;
            REQUIRE(here(*b,kK));
            float rise=3;for(;rise<30 && !b->script().flag(1671);rise+=.1f)frames(r,.1f);   // he comes up with clip 9060
            std::printf("kaathe: 1671 after %.1f s\n",rise);
            REQUIRE(b->script().flag(1671));
            const int who=speaker(*b,kK);unsigned lines=0;
            using Window=events::TalkMachine::Window;const auto& m=talk.machine(unsigned(who));
            const uint32_t flags[]={831,845,71600000,71600001,71600002,71600003,71600004,11600590,1672,1673,1674,1675,1676,1677,1678,820,821,822,823,824,710};
            bool before[sizeof(flags)/4];for(size_t i=0;i<sizeof(flags)/4;++i)before[i]=b->script().flag(flags[i]);
            unsigned windows=0;
            for(int n=0;n<3;++n) {
                REQUIRE(visit(*b,kK,1.2f));frames(r,.5f);talk.talkTo(who);frames(r,.3f);lines+=listen(*b,who);
                for(unsigned e=0;e<m.entryCount() && m.window()==Window::List;++e) {
                    ++windows;pick(*b,e);lines+=listen(*b,who);
                    if(m.window()==Window::Dialog)act(*b,ui::UIActionType::DialogueChoice,1);
                    else if(m.window()!=Window::List && m.window()!=Window::None)act(*b,ui::UIActionType::ServiceBack);
                    lines+=listen(*b,who);frames(r,.5f);
                }
                if(talk.active())talk.close(r.ui);
                frames(r,3);
            }
            std::printf("kaathe: lines=%u list picks=%u entries=%u changed:",lines,windows,m.entryCount());
            for(size_t i=0;i<sizeof(flags)/4;++i)if(b->script().flag(flags[i])!=before[i])std::printf(" %u=%d",flags[i],int(b->script().flag(flags[i])));
            std::puts("");
            REQUIRE(lines>0);
        }
        {auto b=stand(false,false);REQUIRE(!here(*b,kK));}
        {auto b=stand(true,true);REQUIRE(!here(*b,kK));}
        std::puts("kaathe: PASS");
    }
